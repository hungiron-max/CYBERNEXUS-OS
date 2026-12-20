#pragma once

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"

#ifdef CPPHTTPLIB_OPENSSL_SUPPORT
#include <openssl/bn.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>
#include <openssl/sha.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>
#endif

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#else
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#endif

namespace SaleApp::MasterSsl {

struct LocalSslPaths {
    std::string caCertPath;
    std::string caKeyPath;
    std::string serverCertPath;
    std::string serverKeyPath;
    std::string primaryLanIp;
    std::vector<std::string> lanIps;
    std::string caFingerprint;
    int httpsPort = 8443;
    bool ready = false;
    std::string error;
};

class LocalSslManager {
public:
    static std::vector<std::string> detectLocalIpv4Addresses() {
        std::vector<std::string> result;
        std::set<std::string> seen;

        auto addIp = [&](const std::string& ip) {
            if (ip.empty() || ip == "0.0.0.0") return;
            if (ip.rfind("169.254.", 0) == 0) return; // skip APIPA link-local
            if (seen.insert(ip).second) result.push_back(ip);
        };

#ifdef _WIN32
        ULONG bufLen = 16384;
        std::vector<char> buf(bufLen);
        PIP_ADAPTER_ADDRESSES addrs = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data());
        ULONG ret = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, addrs, &bufLen);
        if (ret == ERROR_BUFFER_OVERFLOW) {
            buf.resize(bufLen);
            addrs = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data());
            ret = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, addrs, &bufLen);
        }
        if (ret == NO_ERROR) {
            for (PIP_ADAPTER_ADDRESSES a = addrs; a != nullptr; a = a->Next) {
                if (a->OperStatus != IfOperStatusUp) continue;
                for (PIP_ADAPTER_UNICAST_ADDRESS u = a->FirstUnicastAddress; u != nullptr; u = u->Next) {
                    if (u->Address.lpSockaddr && u->Address.lpSockaddr->sa_family == AF_INET) {
                        char ipStr[INET_ADDRSTRLEN] = {0};
                        auto* sin = reinterpret_cast<sockaddr_in*>(u->Address.lpSockaddr);
                        if (inet_ntop(AF_INET, &sin->sin_addr, ipStr, sizeof(ipStr))) {
                            addIp(ipStr);
                        }
                    }
                }
            }
        }
#else
        struct ifaddrs* ifaddr = nullptr;
        if (getifaddrs(&ifaddr) == 0 && ifaddr) {
            for (struct ifaddrs* ifa = ifaddr; ifa != nullptr; ifa = ifa->ifa_next) {
                if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) continue;
                char ipStr[INET_ADDRSTRLEN] = {0};
                auto* sin = reinterpret_cast<sockaddr_in*>(ifa->ifa_addr);
                if (inet_ntop(AF_INET, &sin->sin_addr, ipStr, sizeof(ipStr))) {
                    addIp(ipStr);
                }
            }
            freeifaddrs(ifaddr);
        }
#endif
        addIp("127.0.0.1");
        // Sort so real LAN/WiFi IPs come first (deprioritize VirtualBox 192.168.56.* and loopback 127.0.0.1)
        auto scoreIp = [](const std::string& ip) -> int {
            if (ip == "127.0.0.1") return 100;
            if (ip.rfind("192.168.56.", 0) == 0 || ip.rfind("192.168.99.", 0) == 0) return 80;
            if (ip.rfind("10.", 0) == 0) return 1;
            if (ip.rfind("192.168.", 0) == 0) return 2;
            if (ip.rfind("172.", 0) == 0) return 3;
            return 50;
        };
        std::stable_sort(result.begin(), result.end(), [&](const std::string& a, const std::string& b) {
            return scoreIp(a) < scoreIp(b);
        });
        return result;
    }

    static std::string readFileText(const std::string& path) {
        std::ifstream ifs(path, std::ios::binary);
        if (!ifs) return "";
        std::ostringstream oss;
        oss << ifs.rdbuf();
        return oss.str();
    }

    static std::string base64Encode(const std::vector<unsigned char>& data) {
        static const char kTbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string out;
        out.reserve(((data.size() + 2) / 3) * 4);
        size_t i = 0;
        while (i + 2 < data.size()) {
            uint32_t v = (uint32_t(data[i]) << 16) | (uint32_t(data[i + 1]) << 8) | uint32_t(data[i + 2]);
            out.push_back(kTbl[(v >> 18) & 63]);
            out.push_back(kTbl[(v >> 12) & 63]);
            out.push_back(kTbl[(v >> 6) & 63]);
            out.push_back(kTbl[v & 63]);
            i += 3;
        }
        if (i < data.size()) {
            uint32_t v = uint32_t(data[i]) << 16;
            if (i + 1 < data.size()) v |= uint32_t(data[i + 1]) << 8;
            out.push_back(kTbl[(v >> 18) & 63]);
            out.push_back(kTbl[(v >> 12) & 63]);
            out.push_back((i + 1 < data.size()) ? kTbl[(v >> 6) & 63] : '=');
            out.push_back('=');
        }
        return out;
    }

    static std::string xmlEscape(const std::string& s) {
        std::string out;
        out.reserve(s.size());
        for (char c : s) {
            if (c == '&') out += "&amp;";
            else if (c == '<') out += "&lt;";
            else if (c == '>') out += "&gt;";
            else if (c == '"') out += "&quot;";
            else out.push_back(c);
        }
        return out;
    }

#ifdef CPPHTTPLIB_OPENSSL_SUPPORT
    static bool addExt(X509* cert, X509* issuer, int nid, const char* value) {
        X509V3_CTX ctx;
        X509V3_set_ctx_nodb(&ctx);
        X509V3_set_ctx(&ctx, issuer, cert, nullptr, nullptr, 0);
        X509_EXTENSION* ex = X509V3_EXT_conf_nid(nullptr, &ctx, nid, value);
        if (!ex) return false;
        int ok = X509_add_ext(cert, ex, -1);
        X509_EXTENSION_free(ex);
        return ok == 1;
    }

    static EVP_PKEY* generateRsa2048Key() {
        EVP_PKEY_CTX* pctx = EVP_PKEY_CTX_new_id(EVP_PKEY_RSA, nullptr);
        if (!pctx) return nullptr;
        EVP_PKEY* pkey = nullptr;
        if (EVP_PKEY_keygen_init(pctx) <= 0 ||
            EVP_PKEY_CTX_set_rsa_keygen_bits(pctx, 2048) <= 0 ||
            EVP_PKEY_keygen(pctx, &pkey) <= 0) {
            EVP_PKEY_CTX_free(pctx);
            return nullptr;
        }
        EVP_PKEY_CTX_free(pctx);
        return pkey;
    }

    static bool writeKeyPem(const std::string& path, EVP_PKEY* pkey) {
        FILE* f = std::fopen(path.c_str(), "wb");
        if (!f) return false;
        bool ok = PEM_write_PrivateKey(f, pkey, nullptr, nullptr, 0, nullptr, nullptr) == 1;
        std::fclose(f);
        return ok;
    }

    static bool writeCertPem(const std::string& path, X509* cert) {
        FILE* f = std::fopen(path.c_str(), "wb");
        if (!f) return false;
        bool ok = PEM_write_X509(f, cert) == 1;
        std::fclose(f);
        return ok;
    }

    static std::string computeCertSha256Fingerprint(X509* cert) {
        unsigned char md[EVP_MAX_MD_SIZE];
        unsigned int mdLen = 0;
        if (!cert || X509_digest(cert, EVP_sha256(), md, &mdLen) != 1) return "";
        std::ostringstream oss;
        for (unsigned int i = 0; i < mdLen; ++i) {
            if (i > 0) oss << ":";
            char hex[4];
            std::snprintf(hex, sizeof(hex), "%02X", md[i]);
            oss << hex;
        }
        return oss.str();
    }

    static std::vector<unsigned char> certToDer(const std::string& pemPath) {
        std::vector<unsigned char> der;
        FILE* f = std::fopen(pemPath.c_str(), "rb");
        if (!f) return der;
        X509* cert = PEM_read_X509(f, nullptr, nullptr, nullptr);
        std::fclose(f);
        if (!cert) return der;
        int len = i2d_X509(cert, nullptr);
        if (len > 0) {
            der.resize(static_cast<size_t>(len));
            unsigned char* p = der.data();
            i2d_X509(cert, &p);
        }
        X509_free(cert);
        return der;
    }

    static bool ensureRootCa(const std::string& caCertPath, const std::string& caKeyPath,
                             X509** outCaCert, EVP_PKEY** outCaKey, std::string& errOut) {
        if (std::filesystem::exists(caCertPath) && std::filesystem::exists(caKeyPath)) {
            FILE* fc = std::fopen(caCertPath.c_str(), "rb");
            FILE* fk = std::fopen(caKeyPath.c_str(), "rb");
            X509* c = fc ? PEM_read_X509(fc, nullptr, nullptr, nullptr) : nullptr;
            EVP_PKEY* k = fk ? PEM_read_PrivateKey(fk, nullptr, nullptr, nullptr) : nullptr;
            if (fc) std::fclose(fc);
            if (fk) std::fclose(fk);
            if (c && k) {
                *outCaCert = c;
                *outCaKey = k;
                return true;
            }
            if (c) X509_free(c);
            if (k) EVP_PKEY_free(k);
        }

        EVP_PKEY* caKey = generateRsa2048Key();
        if (!caKey) {
            errOut = "Khong tao duoc RSA key cho Local Root CA";
            return false;
        }
        X509* caCert = X509_new();
        X509_set_version(caCert, 2); // X509v3
        ASN1_INTEGER_set(X509_get_serialNumber(caCert), static_cast<long>(std::time(nullptr)));
        X509_gmtime_adj(X509_get_notBefore(caCert), -86400L);
        X509_gmtime_adj(X509_get_notAfter(caCert), 3650L * 86400L); // 10 years
        X509_set_pubkey(caCert, caKey);

        X509_NAME* name = X509_get_subject_name(caCert);
        X509_NAME_add_entry_by_txt(name, "C", MBSTRING_ASC, reinterpret_cast<const unsigned char*>("VN"), -1, -1, 0);
        X509_NAME_add_entry_by_txt(name, "O", MBSTRING_ASC, reinterpret_cast<const unsigned char*>("CyberNexus OS"), -1, -1, 0);
        X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC, reinterpret_cast<const unsigned char*>("CyberNexus Master Local Root CA"), -1, -1, 0);
        X509_set_issuer_name(caCert, name);

        addExt(caCert, caCert, NID_basic_constraints, "critical,CA:TRUE,pathlen:0");
        addExt(caCert, caCert, NID_key_usage, "critical,keyCertSign,cRLSign");
        addExt(caCert, caCert, NID_subject_key_identifier, "hash");

        if (X509_sign(caCert, caKey, EVP_sha256()) == 0) {
            X509_free(caCert);
            EVP_PKEY_free(caKey);
            errOut = "Loi ky Local Root CA";
            return false;
        }
        if (!writeCertPem(caCertPath, caCert) || !writeKeyPem(caKeyPath, caKey)) {
            X509_free(caCert);
            EVP_PKEY_free(caKey);
            errOut = "Loi ghi file Local Root CA";
            return false;
        }
        *outCaCert = caCert;
        *outCaKey = caKey;
        return true;
    }

    static bool generateServerCert(const std::string& srvCertPath, const std::string& srvKeyPath,
                                   X509* caCert, EVP_PKEY* caKey,
                                   const std::vector<std::string>& lanIps, std::string& errOut) {
        EVP_PKEY* srvKey = generateRsa2048Key();
        if (!srvKey) {
            errOut = "Khong tao duoc RSA key cho Server Cert";
            return false;
        }
        X509* cert = X509_new();
        X509_set_version(cert, 2); // X509v3
        ASN1_INTEGER_set(X509_get_serialNumber(cert), static_cast<long>(std::time(nullptr)) + 7);
        X509_gmtime_adj(X509_get_notBefore(cert), -86400L);
        X509_gmtime_adj(X509_get_notAfter(cert), 365L * 86400L); // 365 days (Apple iOS HT211025 strictly requires <= 398 days!)
        X509_set_pubkey(cert, srvKey);

        std::string primaryIp = lanIps.empty() ? "127.0.0.1" : lanIps[0];
        X509_NAME* subj = X509_get_subject_name(cert);
        X509_NAME_add_entry_by_txt(subj, "C", MBSTRING_ASC, reinterpret_cast<const unsigned char*>("VN"), -1, -1, 0);
        X509_NAME_add_entry_by_txt(subj, "O", MBSTRING_ASC, reinterpret_cast<const unsigned char*>("CyberNexus OS Store"), -1, -1, 0);
        X509_NAME_add_entry_by_txt(subj, "CN", MBSTRING_ASC, reinterpret_cast<const unsigned char*>(primaryIp.c_str()), -1, -1, 0);
        X509_set_issuer_name(cert, X509_get_subject_name(caCert));

        std::ostringstream san;
        san << "DNS:localhost";
        for (const auto& ip : lanIps) {
            san << ",IP:" << ip;
        }
        std::string sanStr = san.str();

        addExt(cert, caCert, NID_basic_constraints, "critical,CA:FALSE");
        addExt(cert, caCert, NID_key_usage, "critical,digitalSignature,keyEncipherment");
        addExt(cert, caCert, NID_ext_key_usage, "serverAuth");
        addExt(cert, caCert, NID_subject_alt_name, sanStr.c_str());
        addExt(cert, caCert, NID_subject_key_identifier, "hash");
        addExt(cert, caCert, NID_authority_key_identifier, "keyid:always");

        if (X509_sign(cert, caKey, EVP_sha256()) == 0) {
            X509_free(cert);
            EVP_PKEY_free(srvKey);
            errOut = "Loi ky Server Cert";
            return false;
        }
        bool ok = writeCertPem(srvCertPath, cert) && writeKeyPem(srvKeyPath, srvKey);
        if (ok) {
            // Append Root CA cert so TLS handshake always presents full chain (leaf + CA)
            FILE* fa = std::fopen(srvCertPath.c_str(), "ab");
            if (fa) {
                PEM_write_X509(fa, caCert);
                std::fclose(fa);
            }
        }
        X509_free(cert);
        EVP_PKEY_free(srvKey);
        if (!ok) errOut = "Loi ghi Server Cert";
        return ok;
    }

    static LocalSslPaths ensureReady(const std::filesystem::path& dataDir, int httpsPort = 8443, bool forceRegenerateServer = false) {
        LocalSslPaths out;
        out.httpsPort = httpsPort;
        std::filesystem::path sslDir = dataDir / "ssl";
        try { std::filesystem::create_directories(sslDir); } catch (...) {}

        out.caCertPath = (sslDir / "ca.crt").string();
        out.caKeyPath = (sslDir / "ca.key").string();
        out.serverCertPath = (sslDir / "server.crt").string();
        out.serverKeyPath = (sslDir / "server.key").string();
        out.lanIps = detectLocalIpv4Addresses();
        out.primaryLanIp = out.lanIps.empty() ? "127.0.0.1" : out.lanIps[0];

        X509* caCert = nullptr;
        EVP_PKEY* caKey = nullptr;
        if (!ensureRootCa(out.caCertPath, out.caKeyPath, &caCert, &caKey, out.error)) {
            return out;
        }
        out.caFingerprint = computeCertSha256Fingerprint(caCert);

        std::ostringstream ipKey;
        for (const auto& ip : out.lanIps) ipKey << ip << ",";
        std::string sanSig = ipKey.str();
        std::string sanFile = (sslDir / "san_ips.txt").string();
        std::string prevSig = readFileText(sanFile);

        bool needServer = forceRegenerateServer ||
            !std::filesystem::exists(out.serverCertPath) ||
            !std::filesystem::exists(out.serverKeyPath) ||
            (prevSig != sanSig);

        if (needServer) {
            if (!generateServerCert(out.serverCertPath, out.serverKeyPath, caCert, caKey, out.lanIps, out.error)) {
                X509_free(caCert);
                EVP_PKEY_free(caKey);
                return out;
            }
            std::ofstream sf(sanFile, std::ios::binary);
            sf << sanSig;
        }

        X509_free(caCert);
        EVP_PKEY_free(caKey);
        out.ready = true;
        return out;
    }

    static std::string buildIosMobileConfig(const std::string& caCertPemPath, const std::string& storeName) {
        auto der = certToDer(caCertPemPath);
        if (der.empty()) return "";
        std::string b64 = base64Encode(der);
        std::string safeStore = xmlEscape(storeName.empty() ? "CyberNexus OS" : storeName);
        std::ostringstream xml;
        xml << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            << "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
            << "<plist version=\"1.0\">\n<dict>\n"
            << "  <key>PayloadContent</key>\n  <array>\n    <dict>\n"
            << "      <key>PayloadCertificateFileName</key>\n      <string>CyberNexus-Master-Local-CA.cer</string>\n"
            << "      <key>PayloadContent</key>\n      <data>" << b64 << "</data>\n"
            << "      <key>PayloadDescription</key>\n      <string>Chung chi SSL noi bo CyberNexus Master Local cho " << safeStore << "</string>\n"
            << "      <key>PayloadDisplayName</key>\n      <string>CyberNexus Master Local Root CA</string>\n"
            << "      <key>PayloadIdentifier</key>\n      <string>cloud.cybernexus.master.local.ca.cert</string>\n"
            << "      <key>PayloadType</key>\n      <string>com.apple.security.root</string>\n"
            << "      <key>PayloadUUID</key>\n      <string>A1B2C3D4-E5F6-4789-9A01-112233445566</string>\n"
            << "      <key>PayloadVersion</key>\n      <integer>1</integer>\n"
            << "    </dict>\n  </array>\n"
            << "  <key>PayloadDescription</key>\n  <string>Cai dat 1 lan duy nhat de dung Dung CyberNexus Master Local HTTPS toan man hinh tren iPhone.</string>\n"
            << "  <key>PayloadDisplayName</key>\n  <string>CyberNexus Master Local SSL (" << safeStore << ")</string>\n"
            << "  <key>PayloadIdentifier</key>\n  <string>cloud.cybernexus.master.local.ca.profile</string>\n"
            << "  <key>PayloadOrganization</key>\n  <string>CyberNexus OS</string>\n"
            << "  <key>PayloadRemovalDisallowed</key>\n  <false/>\n"
            << "  <key>PayloadType</key>\n  <string>Configuration</string>\n"
            << "  <key>PayloadUUID</key>\n  <string>B2C3D4E5-F6A7-4890-AB12-665544332211</string>\n"
            << "  <key>PayloadVersion</key>\n  <integer>1</integer>\n"
            << "</dict>\n</plist>\n";
        return xml.str();
    }
#endif
};

} // namespace SaleApp::MasterSsl
