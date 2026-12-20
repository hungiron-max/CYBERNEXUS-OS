#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <map>
#include <sstream>
#include <string>
#include <vector>
#include "nlohmann/json.hpp"
#include "auth.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>
#endif

namespace SaleApp::PayOS {

using json = nlohmann::json;

inline std::vector<uint8_t> hexToBytes(const std::string& hex) {
    std::vector<uint8_t> out;
    out.reserve(hex.size() / 2);
    for (size_t i = 0; i + 1 < hex.size(); i += 2) {
        unsigned int v = 0;
        if (std::sscanf(hex.substr(i, 2).c_str(), "%02x", &v) == 1) {
            out.push_back(static_cast<uint8_t>(v & 0xFF));
        }
    }
    return out;
}

// Self-contained RFC 2104 HMAC-SHA256 (lowercase hex) using AuthService::sha256
inline std::string hmacSha256Hex(const std::string& key, const std::string& message) {
    constexpr size_t BLOCK_SIZE = 64;
    std::string k = key;
    if (k.size() > BLOCK_SIZE) {
        auto kh = hexToBytes(SaleApp::Backend::AuthService::sha256(k));
        k.assign(reinterpret_cast<const char*>(kh.data()), kh.size());
    }
    if (k.size() < BLOCK_SIZE) {
        k.append(BLOCK_SIZE - k.size(), '\0');
    }
    std::string oPad(BLOCK_SIZE, '\0');
    std::string iPad(BLOCK_SIZE, '\0');
    for (size_t i = 0; i < BLOCK_SIZE; ++i) {
        oPad[i] = static_cast<char>(static_cast<unsigned char>(k[i]) ^ 0x5c);
        iPad[i] = static_cast<char>(static_cast<unsigned char>(k[i]) ^ 0x36);
    }
    std::string innerHex = SaleApp::Backend::AuthService::sha256(iPad + message);
    auto innerBytes = hexToBytes(innerHex);
    std::string innerRaw(reinterpret_cast<const char*>(innerBytes.data()), innerBytes.size());
    std::string outerHex = SaleApp::Backend::AuthService::sha256(oPad + innerRaw);
    std::transform(outerHex.begin(), outerHex.end(), outerHex.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return outerHex;
}

inline std::string buildCreateSignature(int64_t amount,
                                        const std::string& cancelUrl,
                                        const std::string& description,
                                        int64_t orderCode,
                                        const std::string& returnUrl,
                                        const std::string& checksumKey) {
    std::ostringstream oss;
    oss << "amount=" << amount
        << "&cancelUrl=" << cancelUrl
        << "&description=" << description
        << "&orderCode=" << orderCode
        << "&returnUrl=" << returnUrl;
    return hmacSha256Hex(checksumKey, oss.str());
}

inline std::string jsonValueToPayosStr(const json& v) {
    if (v.is_null()) return "";
    if (v.is_string()) {
        std::string s = v.get<std::string>();
        if (s == "null" || s == "undefined") return "";
        return s;
    }
    if (v.is_boolean()) return v.get<bool>() ? "true" : "false";
    if (v.is_number_integer()) return std::to_string(v.get<int64_t>());
    if (v.is_number_unsigned()) return std::to_string(v.get<uint64_t>());
    if (v.is_number_float()) {
        double d = v.get<double>();
        if (d == static_cast<double>(static_cast<int64_t>(d))) {
            return std::to_string(static_cast<int64_t>(d));
        }
        return v.dump();
    }
    return v.dump();
}

inline bool verifyWebhookSignature(const json& dataObj,
                                   const std::string& gotSignature,
                                   const std::string& checksumKey) {
    if (!dataObj.is_object() || gotSignature.empty() || checksumKey.empty()) return false;
    std::map<std::string, std::string> sorted;
    for (auto it = dataObj.begin(); it != dataObj.end(); ++it) {
        sorted[it.key()] = jsonValueToPayosStr(it.value());
    }
    std::ostringstream oss;
    bool first = true;
    for (const auto& kv : sorted) {
        if (!first) oss << '&';
        first = false;
        oss << kv.first << '=' << kv.second;
    }
    std::string expected = hmacSha256Hex(checksumKey, oss.str());
    std::string gotLower = gotSignature;
    std::transform(gotLower.begin(), gotLower.end(), gotLower.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return expected == gotLower;
}

inline bool httpsRequest(const std::string& method,
                         const std::string& path,
                         const std::string& bodyUtf8,
                         const std::string& clientId,
                         const std::string& apiKey,
                         int& statusOut,
                         std::string& respOut,
                         std::string& errOut) {
#ifdef _WIN32
    statusOut = 0;
    respOut.clear();
    errOut.clear();
    auto toWide = [](const std::string& s) -> std::wstring {
        if (s.empty()) return L"";
        int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
        std::wstring ws(static_cast<size_t>(len), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), &ws[0], len);
        return ws;
    };

    HINTERNET hSession = WinHttpOpen(L"CyberNexus-POS-PayOS/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) { errOut = "WinHttpOpen failed"; return false; }
    WinHttpSetTimeouts(hSession, 5000, 6000, 10000, 12000);

    HINTERNET hConnect = WinHttpConnect(hSession, L"api-merchant.payos.vn", INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConnect) {
        errOut = "WinHttpConnect failed";
        WinHttpCloseHandle(hSession);
        return false;
    }

    std::wstring wMethod = toWide(method);
    std::wstring wPath = toWide(path);
    HINTERNET hReq = WinHttpOpenRequest(hConnect, wMethod.c_str(), wPath.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!hReq) {
        errOut = "WinHttpOpenRequest failed";
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    std::wstring hdrs = L"Content-Type: application/json; charset=utf-8\r\n";
    hdrs += L"x-client-id: " + toWide(clientId) + L"\r\n";
    hdrs += L"x-api-key: " + toWide(apiKey) + L"\r\n";

    BOOL sent = WinHttpSendRequest(
        hReq,
        hdrs.c_str(),
        static_cast<DWORD>(hdrs.size()),
        bodyUtf8.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(bodyUtf8.data()),
        static_cast<DWORD>(bodyUtf8.size()),
        static_cast<DWORD>(bodyUtf8.size()),
        0);
    if (!sent) {
        errOut = "WinHttpSendRequest failed (" + std::to_string(GetLastError()) + ")";
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }
    if (!WinHttpReceiveResponse(hReq, nullptr)) {
        errOut = "WinHttpReceiveResponse failed (" + std::to_string(GetLastError()) + ")";
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    DWORD statusCode = 0;
    DWORD statusSize = sizeof(statusCode);
    WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);
    statusOut = static_cast<int>(statusCode);

    DWORD dwSize = 0;
    do {
        dwSize = 0;
        if (!WinHttpQueryDataAvailable(hReq, &dwSize) || dwSize == 0) break;
        std::vector<char> buf(dwSize);
        DWORD dwRead = 0;
        if (WinHttpReadData(hReq, buf.data(), dwSize, &dwRead) && dwRead > 0) {
            respOut.append(buf.data(), dwRead);
        }
    } while (dwSize > 0);

    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return true;
#else
    (void)method; (void)path; (void)bodyUtf8; (void)clientId; (void)apiKey;
    statusOut = 0;
    respOut.clear();
    errOut = "PayOS direct HTTPS client is Windows-only on Slave Edge Node";
    return false;
#endif
}

inline bool createPaymentLink(const std::string& clientId,
                              const std::string& apiKey,
                              const std::string& checksumKey,
                              int64_t payosOrderCode,
                              int64_t amount,
                              const std::string& description,
                              const std::string& returnUrl,
                              const std::string& cancelUrl,
                              int64_t expiredAtUnix,
                              json& outResp,
                              std::string& outErr) {
    // PayOS description max 25 chars for non-linked bank compatibility
    std::string desc = description.size() > 25 ? description.substr(0, 25) : description;
    std::string sig = buildCreateSignature(amount, cancelUrl, desc, payosOrderCode, returnUrl, checksumKey);
    json payload = {
        {"orderCode", payosOrderCode},
        {"amount", amount},
        {"description", desc},
        {"cancelUrl", cancelUrl},
        {"returnUrl", returnUrl},
        {"signature", sig}
    };
    if (expiredAtUnix > 0) payload["expiredAt"] = expiredAtUnix;

    int st = 0;
    std::string raw;
    if (!httpsRequest("POST", "/v2/payment-requests", payload.dump(), clientId, apiKey, st, raw, outErr)) {
        return false;
    }
    outResp = json::parse(raw, nullptr, false);
    if (!outResp.is_object()) {
        outErr = "PayOS invalid JSON (HTTP " + std::to_string(st) + ")";
        return false;
    }
    if (st != 200 || outResp.value("code", "") != "00") {
        outErr = outResp.value("desc", "PayOS HTTP " + std::to_string(st));
        return false;
    }
    return true;
}

inline bool getPaymentStatus(const std::string& clientId,
                             const std::string& apiKey,
                             int64_t payosOrderCode,
                             json& outResp,
                             std::string& outErr) {
    int st = 0;
    std::string raw;
    if (!httpsRequest("GET", "/v2/payment-requests/" + std::to_string(payosOrderCode), "", clientId, apiKey, st, raw, outErr)) {
        return false;
    }
    outResp = json::parse(raw, nullptr, false);
    if (!outResp.is_object()) {
        outErr = "PayOS invalid JSON (HTTP " + std::to_string(st) + ")";
        return false;
    }
    if (st != 200 || outResp.value("code", "") != "00") {
        outErr = outResp.value("desc", "PayOS HTTP " + std::to_string(st));
        return false;
    }
    return true;
}

inline bool cancelPaymentLink(const std::string& clientId,
                              const std::string& apiKey,
                              int64_t payosOrderCode,
                              const std::string& reason,
                              json& outResp,
                              std::string& outErr) {
    json payload = {{"cancellationReason", reason.empty() ? "POS cancelled" : reason}};
    int st = 0;
    std::string raw;
    if (!httpsRequest("POST", "/v2/payment-requests/" + std::to_string(payosOrderCode) + "/cancel", payload.dump(), clientId, apiKey, st, raw, outErr)) {
        return false;
    }
    outResp = json::parse(raw, nullptr, false);
    return (st == 200 && outResp.is_object() && outResp.value("code", "") == "00");
}

} // namespace SaleApp::PayOS
