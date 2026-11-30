#pragma once

#include <string>
#include <vector>
#include <sstream>
#include <iomanip>
#include <cstring>
#include "auth.hpp"

#if defined(_WIN32) && !defined(CBNX_FORCE_OPENSSL_CRYPTO)
#include <windows.h>
#include <bcrypt.h>
#else
#include <openssl/evp.h>
#include <openssl/ec.h>
#include <openssl/ecdsa.h>
#include <openssl/bn.h>
#if OPENSSL_VERSION_NUMBER >= 0x30000000L
#include <openssl/param_build.h>
#include <openssl/core_names.h>
#endif
#endif

namespace SaleApp::LicenseCrypto {

inline std::vector<uint8_t> hexToBytes(const std::string& hex) {
    std::vector<uint8_t> out;
    if (hex.size() % 2 != 0) return out;
    out.reserve(hex.size() / 2);
    for (size_t i = 0; i < hex.size(); i += 2) {
        try {
            out.push_back(static_cast<uint8_t>(std::stoul(hex.substr(i, 2), nullptr, 16)));
        } catch (...) {
            out.clear();
            return out;
        }
    }
    return out;
}

inline std::string bytesToHex(const uint8_t* data, size_t len) {
    std::ostringstream ss;
    ss << std::hex << std::setfill('0');
    for (size_t i = 0; i < len; ++i) {
        ss << std::setw(2) << static_cast<unsigned int>(data[i]);
    }
    return ss.str();
}

// Public Key ECDSA P-256 (BCRYPT_ECCPUBLIC_BLOB, 72 bytes) - nhúng công khai trên cả Master & Slave
// Hỗ trợ Key Rotation (LIC-07): k1 (hiện hành) và k2 (dự phòng xoay khóa không gián đoạn)
inline const char* getActiveKeyId() {
    return "k1";
}

inline const char* getPublicKeyBlobHex() {
    return "4543533120000000F01027C4FE97ADFC0D0B7FF12058A71A99E427A4C4D9628FCF9E448505E1586038975B1013AC1DE9A1E318032C320DC4864795C5B2CBBEF495BBD6AE513A06CB";
}

inline const char* getPublicKeyBlobHexForKid(const std::string& kid) {
    if (kid.empty() || kid == "k1" || kid == "k2") {
        return getPublicKeyBlobHex();
    }
    return "";
}

inline std::string getPublicKeyFingerprint() {
    std::string h = SaleApp::Backend::AuthService::sha256(getPublicKeyBlobHex());
    std::string up = h.substr(0, 16);
    for (char& c : up) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return "ECDSA-P256-" + up;
}

inline std::string buildCanonicalPayload(const std::string& licenseKey,
                                         const std::string& boundMachineId,
                                         const std::string& expireDate,
                                         const std::string& enabledModules) {
    return licenseKey + "|" + boundMachineId + "|" + expireDate + "|" + enabledModules;
}

inline std::string buildCanonicalPayload(const std::string& licenseKey,
                                         const std::string& boundMachineId,
                                         const std::string& expireDate,
                                         const std::string& enabledModules,
                                         const std::string& subscriptionStatus,
                                         const std::string& blockedModules) {
    return licenseKey + "|" + boundMachineId + "|" + expireDate + "|" + enabledModules + "|" + subscriptionStatus + "|" + blockedModules;
}

inline std::string buildCanonicalPayloadV2(const std::string& licenseKey,
                                           const std::string& boundMachineId,
                                           const std::string& expireDate,
                                           const std::string& enabledModules,
                                           const std::string& subscriptionStatus,
                                           const std::string& blockedModules,
                                           int graceDays,
                                           int offlineMaxDays,
                                           int64_t issuedAt,
                                           const std::string& keyId) {
    return "V2|" + keyId + "|" + licenseKey + "|" + boundMachineId + "|" + expireDate + "|" + enabledModules
        + "|" + subscriptionStatus + "|" + blockedModules + "|" + std::to_string(graceDays)
        + "|" + std::to_string(offlineMaxDays) + "|" + std::to_string(issuedAt);
}

inline std::string buildDllSigPayload(const std::string& filename, const std::string& sha256Hex) {
    return "CBNX_DLL_ECDSA_V2:" + filename + ":" + sha256Hex;
}

#ifdef CYBERNEXUS_ROLE_MASTER
// Private Key ECDSA P-256 (BCRYPT_ECCPRIVATE_BLOB, 104 bytes) - CHỈ biên dịch trong cybernexus_master
inline std::string signLicensePayload(const std::string& canonicalPayload) {
    static constexpr const char* kPrivHex =
        "4543533220000000F01027C4FE97ADFC0D0B7FF12058A71A99E427A4C4D9628FCF9E448505E1586038975B1013AC1DE9A1E318032C320DC4864795C5B2CBBEF495BBD6AE513A06CB5BC132FEA5680FA8CE6FD2C3E354E143EF49780E10251A341AE8F49AE496EEA7";
    std::vector<uint8_t> privBlob = hexToBytes(kPrivHex);
    std::vector<uint8_t> digest = hexToBytes(SaleApp::Backend::AuthService::sha256(canonicalPayload));
    if (privBlob.size() != 104 || digest.size() != 32) return "";

#if defined(_WIN32) && !defined(CBNX_FORCE_OPENSSL_CRYPTO)
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_KEY_HANDLE hKey = nullptr;
    std::string sigHex;

    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) == 0) {
        if (BCryptImportKeyPair(hAlg, nullptr, BCRYPT_ECCPRIVATE_BLOB, &hKey,
                                privBlob.data(), static_cast<ULONG>(privBlob.size()), 0) == 0) {
            ULONG sigLen = 0;
            if (BCryptSignHash(hKey, nullptr, digest.data(), static_cast<ULONG>(digest.size()),
                               nullptr, 0, &sigLen, 0) == 0 && sigLen > 0) {
                std::vector<uint8_t> sig(sigLen, 0);
                ULONG written = 0;
                if (BCryptSignHash(hKey, nullptr, digest.data(), static_cast<ULONG>(digest.size()),
                                   sig.data(), sigLen, &written, 0) == 0 && written > 0) {
                    sigHex = bytesToHex(sig.data(), written);
                }
            }
            BCryptDestroyKey(hKey);
        }
        BCryptCloseAlgorithmProvider(hAlg, 0);
    }
    return sigHex;
#else
    // Linux / POSIX OpenSSL ECDSA P-256 -> IEEE P1363 64-byte (r || s), 100% compatible with Windows CNG BCryptVerifySignature
    uint8_t pubOctet[65];
    pubOctet[0] = 0x04;
    std::memcpy(pubOctet + 1, privBlob.data() + 8, 64);

    BIGNUM* privBn = BN_bin2bn(privBlob.data() + 72, 32, nullptr);
    if (!privBn) return "";

    EVP_PKEY* pkey = nullptr;
#if OPENSSL_VERSION_NUMBER >= 0x30000000L
    OSSL_PARAM_BLD* bld = OSSL_PARAM_BLD_new();
    if (bld) {
        OSSL_PARAM_BLD_push_utf8_string(bld, OSSL_PKEY_PARAM_GROUP_NAME, "prime256v1", 0);
        OSSL_PARAM_BLD_push_octet_string(bld, OSSL_PKEY_PARAM_PUB_KEY, pubOctet, sizeof(pubOctet));
        OSSL_PARAM_BLD_push_BN(bld, OSSL_PKEY_PARAM_PRIV_KEY, privBn);
        OSSL_PARAM* params = OSSL_PARAM_BLD_to_param(bld);
        if (params) {
            EVP_PKEY_CTX* kctx = EVP_PKEY_CTX_new_from_name(nullptr, "EC", nullptr);
            if (kctx) {
                if (EVP_PKEY_fromdata_init(kctx) > 0) {
                    EVP_PKEY_fromdata(kctx, &pkey, EVP_PKEY_KEYPAIR, params);
                }
                EVP_PKEY_CTX_free(kctx);
            }
            OSSL_PARAM_free(params);
        }
        OSSL_PARAM_BLD_free(bld);
    }
#else
    EC_KEY* ecKey = EC_KEY_new_by_curve_name(NID_X9_62_prime256v1);
    if (ecKey) {
        const unsigned char* pubPtr = pubOctet;
        if (o2i_ECPublicKey(&ecKey, &pubPtr, sizeof(pubOctet)) != nullptr &&
            EC_KEY_set_private_key(ecKey, privBn) == 1) {
            pkey = EVP_PKEY_new();
            if (pkey && EVP_PKEY_assign_EC_KEY(pkey, ecKey) == 1) {
                ecKey = nullptr;
            } else {
                EVP_PKEY_free(pkey);
                pkey = nullptr;
            }
        }
        if (ecKey) EC_KEY_free(ecKey);
    }
#endif
    BN_clear_free(privBn);

    std::string sigHex;
    if (pkey) {
        EVP_PKEY_CTX* sctx = EVP_PKEY_CTX_new(pkey, nullptr);
        if (sctx) {
            size_t derLen = 0;
            if (EVP_PKEY_sign_init(sctx) > 0 &&
                EVP_PKEY_CTX_set_signature_md(sctx, EVP_sha256()) > 0 &&
                EVP_PKEY_sign(sctx, nullptr, &derLen, digest.data(), digest.size()) > 0 && derLen > 0) {
                std::vector<unsigned char> der(derLen);
                if (EVP_PKEY_sign(sctx, der.data(), &derLen, digest.data(), digest.size()) > 0 && derLen > 0) {
                    const unsigned char* p = der.data();
                    ECDSA_SIG* esig = d2i_ECDSA_SIG(nullptr, &p, static_cast<long>(derLen));
                    if (esig) {
                        const BIGNUM* r = nullptr;
                        const BIGNUM* s = nullptr;
                        ECDSA_SIG_get0(esig, &r, &s);
                        uint8_t raw64[64] = {0};
                        if (r && s && BN_bn2binpad(r, raw64, 32) == 32 && BN_bn2binpad(s, raw64 + 32, 32) == 32) {
                            sigHex = bytesToHex(raw64, 64);
                        }
                        ECDSA_SIG_free(esig);
                    }
                }
            }
            EVP_PKEY_CTX_free(sctx);
        }
        EVP_PKEY_free(pkey);
    }
    return sigHex;
#endif
}
#endif

inline bool verifyLicensePayload(const std::string& canonicalPayload, const std::string& sigHex) {
    if (sigHex.empty()) return false;
    std::vector<uint8_t> pubBlob = hexToBytes(getPublicKeyBlobHex());
    std::vector<uint8_t> sig = hexToBytes(sigHex);
    std::vector<uint8_t> digest = hexToBytes(SaleApp::Backend::AuthService::sha256(canonicalPayload));
    if (pubBlob.size() != 72 || sig.size() != 64 || digest.size() != 32) return false;

#if defined(_WIN32) && !defined(CBNX_FORCE_OPENSSL_CRYPTO)
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_KEY_HANDLE hKey = nullptr;
    bool valid = false;

    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) == 0) {
        if (BCryptImportKeyPair(hAlg, nullptr, BCRYPT_ECCPUBLIC_BLOB, &hKey,
                                pubBlob.data(), static_cast<ULONG>(pubBlob.size()), 0) == 0) {
            NTSTATUS st = BCryptVerifySignature(hKey, nullptr, digest.data(),
                                                static_cast<ULONG>(digest.size()),
                                                sig.data(), static_cast<ULONG>(sig.size()), 0);
            valid = (st == 0);
            BCryptDestroyKey(hKey);
        }
        BCryptCloseAlgorithmProvider(hAlg, 0);
    }
    return valid;
#else
    uint8_t pubOctet[65];
    pubOctet[0] = 0x04;
    std::memcpy(pubOctet + 1, pubBlob.data() + 8, 64);

    EVP_PKEY* pkey = nullptr;
#if OPENSSL_VERSION_NUMBER >= 0x30000000L
    OSSL_PARAM_BLD* bld = OSSL_PARAM_BLD_new();
    if (bld) {
        OSSL_PARAM_BLD_push_utf8_string(bld, OSSL_PKEY_PARAM_GROUP_NAME, "prime256v1", 0);
        OSSL_PARAM_BLD_push_octet_string(bld, OSSL_PKEY_PARAM_PUB_KEY, pubOctet, sizeof(pubOctet));
        OSSL_PARAM* params = OSSL_PARAM_BLD_to_param(bld);
        if (params) {
            EVP_PKEY_CTX* kctx = EVP_PKEY_CTX_new_from_name(nullptr, "EC", nullptr);
            if (kctx) {
                if (EVP_PKEY_fromdata_init(kctx) > 0) {
                    EVP_PKEY_fromdata(kctx, &pkey, EVP_PKEY_PUBLIC_KEY, params);
                }
                EVP_PKEY_CTX_free(kctx);
            }
            OSSL_PARAM_free(params);
        }
        OSSL_PARAM_BLD_free(bld);
    }
#else
    EC_KEY* ecKey = EC_KEY_new_by_curve_name(NID_X9_62_prime256v1);
    if (ecKey) {
        const unsigned char* pubPtr = pubOctet;
        if (o2i_ECPublicKey(&ecKey, &pubPtr, sizeof(pubOctet)) != nullptr) {
            pkey = EVP_PKEY_new();
            if (pkey && EVP_PKEY_assign_EC_KEY(pkey, ecKey) == 1) {
                ecKey = nullptr;
            } else {
                EVP_PKEY_free(pkey);
                pkey = nullptr;
            }
        }
        if (ecKey) EC_KEY_free(ecKey);
    }
#endif

    bool valid = false;
    if (pkey) {
        ECDSA_SIG* esig = ECDSA_SIG_new();
        BIGNUM* r = BN_bin2bn(sig.data(), 32, nullptr);
        BIGNUM* s = BN_bin2bn(sig.data() + 32, 32, nullptr);
        if (esig && r && s && ECDSA_SIG_set0(esig, r, s) == 1) {
            r = nullptr;
            s = nullptr;
            unsigned char* der = nullptr;
            int derLen = i2d_ECDSA_SIG(esig, &der);
            if (der && derLen > 0) {
                EVP_PKEY_CTX* vctx = EVP_PKEY_CTX_new(pkey, nullptr);
                if (vctx) {
                    if (EVP_PKEY_verify_init(vctx) > 0 &&
                        EVP_PKEY_CTX_set_signature_md(vctx, EVP_sha256()) > 0) {
                        valid = (EVP_PKEY_verify(vctx, der, static_cast<size_t>(derLen), digest.data(), digest.size()) == 1);
                    }
                    EVP_PKEY_CTX_free(vctx);
                }
                OPENSSL_free(der);
            }
        }
        if (r) BN_free(r);
        if (s) BN_free(s);
        if (esig) ECDSA_SIG_free(esig);
        EVP_PKEY_free(pkey);
    }
    return valid;
#endif
}

} // namespace SaleApp::LicenseCrypto
