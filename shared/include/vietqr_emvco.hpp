#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <iomanip>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace SaleApp::VietQr {

inline std::string sanitizeAscii(const std::string& s, size_t maxLen = 50) {
    std::string out;
    out.reserve((std::min)(s.size(), maxLen));
    for (unsigned char c : s) {
        if (c >= 32 && c <= 126 && c != '<' && c != '>' && c != '"' && c != '\'') {
            out.push_back(static_cast<char>(c));
            if (out.size() >= maxLen) break;
        }
    }
    return out;
}

inline std::string bankIdToBin(std::string bankId) {
    std::string up;
    for (unsigned char c : bankId) {
        if (std::isalnum(c)) up.push_back(static_cast<char>(std::toupper(c)));
    }
    if (up.size() == 6 && std::all_of(up.begin(), up.end(), ::isdigit)) {
        return up;
    }
    static const std::unordered_map<std::string, std::string> kBins = {
        {"OCB", "970448"}, {"ORIBANK", "970448"},
        {"MB", "970422"}, {"MBBANK", "970422"},
        {"VCB", "970436"}, {"VIETCOMBANK", "970436"},
        {"TCB", "970407"}, {"TECHCOMBANK", "970407"},
        {"ACB", "970416"},
        {"BIDV", "970418"},
        {"CTG", "970415"}, {"ICB", "970415"}, {"VIETINBANK", "970415"},
        {"VPB", "970432"}, {"VPBANK", "970432"},
        {"TPB", "970423"}, {"TPBANK", "970423"},
        {"STB", "970403"}, {"SACOMBANK", "970403"},
        {"HDB", "970437"}, {"HDBANK", "970437"},
        {"VIB", "970441"},
        {"SHB", "970443"},
        {"MSB", "970426"},
        {"EIB", "970431"}, {"EXIMBANK", "970431"},
        {"LPB", "970449"}, {"LPBANK", "970449"},
        {"ABB", "970425"}, {"ABBANK", "970425"},
        {"BAB", "970409"}, {"BACABANK", "970409"},
        {"NAB", "970428"}, {"NAMABANK", "970428"},
        {"PGB", "970430"}, {"PGBANK", "970430"},
        {"SEAB", "970440"}, {"SEABANK", "970440"},
        {"VCCB", "970454"}, {"BVBANK", "970454"},
        {"KLB", "970452"}, {"KIENLONGBANK", "970452"},
        {"VBA", "970405"}, {"AGRIBANK", "970405"}
    };
    auto it = kBins.find(up);
    return (it != kBins.end()) ? it->second : "970448";
}

inline std::string tlv(const std::string& tag, const std::string& val) {
    char lenBuf[8];
    std::snprintf(lenBuf, sizeof(lenBuf), "%02zu", val.size());
    return tag + std::string(lenBuf) + val;
}

inline std::string crc16CcittHex(const std::string& data) {
    uint16_t crc = 0xFFFF;
    for (unsigned char b : data) {
        crc ^= static_cast<uint16_t>(b) << 8;
        for (int i = 0; i < 8; ++i) {
            if (crc & 0x8000) crc = static_cast<uint16_t>((crc << 1) ^ 0x1021);
            else crc = static_cast<uint16_t>(crc << 1);
        }
    }
    char hexBuf[8];
    std::snprintf(hexBuf, sizeof(hexBuf), "%04X", static_cast<unsigned int>(crc & 0xFFFF));
    return std::string(hexBuf);
}

// Chuẩn EMVCo Merchant-Presented QR / Napas247 VietQR (ARCH-05 Offline 100%)
inline std::string buildEmvCoPayload(const std::string& bankId,
                                     const std::string& accountNo,
                                     int64_t amountVnd,
                                     const std::string& addInfo,
                                     const std::string& accountName = "") {
    std::string bin = bankIdToBin(bankId);
    std::string acc = sanitizeAscii(accountNo, 24);
    std::string note = sanitizeAscii(addInfo, 50);
    std::string name = sanitizeAscii(accountName, 25);

    std::string benef = tlv("00", bin) + tlv("01", acc);
    std::string tag38 = tlv("00", "A000000727") + tlv("01", benef) + tlv("02", "QRIBFTTA");

    std::string payload;
    payload += tlv("00", "01");
    payload += tlv("01", amountVnd > 0 ? "12" : "11");
    payload += tlv("38", tag38);
    payload += tlv("53", "704");
    if (amountVnd > 0) {
        payload += tlv("54", std::to_string(amountVnd));
    }
    payload += tlv("58", "VN");
    if (!name.empty()) {
        payload += tlv("59", name);
    }
    if (!note.empty()) {
        payload += tlv("62", tlv("08", note));
    }
    payload += "6304";
    payload += crc16CcittHex(payload);
    return payload;
}

// ============================================================================
// Pure C++ ISO/IEC 18004 QR Code Encoder (Versions 1..10, ECC Level M, Byte)
// 100% real scannable QR Code for Vietnamese Banking Apps (VietQR NAPAS247)
// ============================================================================
namespace QrIso18004 {

struct VersionSpecM {
    int version;
    int size;
    int dataCodewords;
    int eccPerBlock;
    int g1Blocks;
    int g1Data;
    int g2Blocks;
    int g2Data;
    int alignCount;
    int align[3];
};

static constexpr VersionSpecM kSpecsM[10] = {
    {1,  21,  16, 10, 1, 16, 0,  0, 0, {0,  0,  0}},
    {2,  25,  28, 16, 1, 28, 0,  0, 2, {6, 18,  0}},
    {3,  29,  44, 26, 1, 44, 0,  0, 2, {6, 22,  0}},
    {4,  33,  64, 18, 2, 32, 0,  0, 2, {6, 26,  0}},
    {5,  37,  86, 24, 2, 43, 0,  0, 2, {6, 30,  0}},
    {6,  41, 108, 16, 4, 27, 0,  0, 2, {6, 34,  0}},
    {7,  45, 124, 18, 4, 31, 0,  0, 3, {6, 22, 38}},
    {8,  49, 154, 22, 2, 38, 2, 39, 3, {6, 24, 42}},
    {9,  53, 182, 22, 3, 36, 2, 37, 3, {6, 26, 46}},
    {10, 57, 216, 26, 4, 43, 1, 44, 3, {6, 28, 50}},
};

inline uint8_t gfMul(uint8_t x, uint8_t y) {
    uint8_t z = 0;
    for (int i = 7; i >= 0; --i) {
        z = static_cast<uint8_t>((z << 1) ^ ((z >> 7) * 0x11D));
        z ^= static_cast<uint8_t>(((y >> i) & 1) * x);
    }
    return z;
}

inline std::vector<uint8_t> rsDivisor(int degree) {
    std::vector<uint8_t> result(static_cast<size_t>(degree), 0);
    result[static_cast<size_t>(degree - 1)] = 1;
    uint8_t root = 1;
    for (int i = 0; i < degree; ++i) {
        for (int j = 0; j < degree; ++j) {
            result[static_cast<size_t>(j)] = gfMul(result[static_cast<size_t>(j)], root);
            if (j + 1 < degree) {
                result[static_cast<size_t>(j)] ^= result[static_cast<size_t>(j + 1)];
            }
        }
        root = gfMul(root, 0x02);
    }
    return result;
}

inline std::vector<uint8_t> rsRemainder(const std::vector<uint8_t>& data, const std::vector<uint8_t>& divisor) {
    std::vector<uint8_t> result(divisor.size(), 0);
    for (uint8_t b : data) {
        uint8_t factor = b ^ result[0];
        result.erase(result.begin());
        result.push_back(0);
        for (size_t i = 0; i < divisor.size(); ++i) {
            result[i] ^= gfMul(divisor[i], factor);
        }
    }
    return result;
}

inline void appendBits(std::vector<bool>& bb, uint32_t val, int len) {
    for (int i = len - 1; i >= 0; --i) {
        bb.push_back(((val >> i) & 1u) != 0);
    }
}

struct QrMatrix {
    int size = 0;
    std::vector<uint8_t> modules; // 0 = light, 1 = dark
    std::vector<uint8_t> isFunc;  // 1 = function module (not masked)

    bool get(int x, int y) const { return modules[static_cast<size_t>(y * size + x)] != 0; }
    void setFunc(int x, int y, bool dark) {
        size_t idx = static_cast<size_t>(y * size + x);
        modules[idx] = dark ? 1 : 0;
        isFunc[idx] = 1;
    }
    void setData(int x, int y, bool dark) {
        modules[static_cast<size_t>(y * size + x)] = dark ? 1 : 0;
    }
};

inline void drawFinder(QrMatrix& q, int cx, int cy) {
    for (int dy = -4; dy <= 4; ++dy) {
        for (int dx = -4; dx <= 4; ++dx) {
            int xx = cx + dx, yy = cy + dy;
            if (xx < 0 || xx >= q.size || yy < 0 || yy >= q.size) continue;
            int dist = (std::max)(std::abs(dx), std::abs(dy));
            q.setFunc(xx, yy, dist != 2 && dist != 4);
        }
    }
}

inline void drawAlignment(QrMatrix& q, int cx, int cy) {
    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
            int dist = (std::max)(std::abs(dx), std::abs(dy));
            q.setFunc(cx + dx, cy + dy, dist != 1);
        }
    }
}

inline void drawFormatBits(QrMatrix& q, int mask) {
    // ECC Level M = 0b00
    int data = (0 << 3) | (mask & 7);
    int rem = data;
    for (int i = 0; i < 10; ++i) {
        rem = (rem << 1) ^ ((rem >> 9) * 0x537);
    }
    int bits = ((data << 10) | rem) ^ 0x5412;

    for (int i = 0; i <= 5; ++i) q.setFunc(8, i, ((bits >> i) & 1) != 0);
    q.setFunc(8, 7, ((bits >> 6) & 1) != 0);
    q.setFunc(8, 8, ((bits >> 7) & 1) != 0);
    q.setFunc(7, 8, ((bits >> 8) & 1) != 0);
    for (int i = 9; i < 15; ++i) q.setFunc(14 - i, 8, ((bits >> i) & 1) != 0);

    for (int i = 0; i < 8; ++i) q.setFunc(q.size - 1 - i, 8, ((bits >> i) & 1) != 0);
    for (int i = 8; i < 15; ++i) q.setFunc(8, q.size - 15 + i, ((bits >> i) & 1) != 0);
    q.setFunc(8, q.size - 8, true); // Dark module
}

inline void drawVersionBits(QrMatrix& q, int version) {
    if (version < 7) return;
    int rem = version;
    for (int i = 0; i < 12; ++i) {
        rem = (rem << 1) ^ ((rem >> 11) * 0x1F25);
    }
    int bits = (version << 12) | rem;
    for (int i = 0; i < 18; ++i) {
        bool bit = ((bits >> i) & 1) != 0;
        int a = q.size - 11 + (i % 3);
        int b = i / 3;
        q.setFunc(a, b, bit);
        q.setFunc(b, a, bit);
    }
}

inline void applyMask(QrMatrix& q, int mask) {
    for (int y = 0; y < q.size; ++y) {
        for (int x = 0; x < q.size; ++x) {
            size_t idx = static_cast<size_t>(y * q.size + x);
            if (q.isFunc[idx]) continue;
            bool inv = false;
            switch (mask) {
                case 0: inv = ((x + y) % 2 == 0); break;
                case 1: inv = (y % 2 == 0); break;
                case 2: inv = (x % 3 == 0); break;
                case 3: inv = ((x + y) % 3 == 0); break;
                case 4: inv = (((x / 3) + (y / 2)) % 2 == 0); break;
                case 5: inv = ((x * y) % 2 + (x * y) % 3 == 0); break;
                case 6: inv = (((x * y) % 2 + (x * y) % 3) % 2 == 0); break;
                case 7: inv = (((x + y) % 2 + (x * y) % 3) % 2 == 0); break;
            }
            if (inv) q.modules[idx] ^= 1u;
        }
    }
}

inline int penaltyScore(const QrMatrix& q) {
    int score = 0;
    // Rule 1: runs of 5+ same color
    for (int y = 0; y < q.size; ++y) {
        int run = 1;
        for (int x = 1; x < q.size; ++x) {
            if (q.get(x, y) == q.get(x - 1, y)) {
                run++;
                if (run == 5) score += 3;
                else if (run > 5) score += 1;
            } else {
                run = 1;
            }
        }
    }
    for (int x = 0; x < q.size; ++x) {
        int run = 1;
        for (int y = 1; y < q.size; ++y) {
            if (q.get(x, y) == q.get(x, y - 1)) {
                run++;
                if (run == 5) score += 3;
                else if (run > 5) score += 1;
            } else {
                run = 1;
            }
        }
    }
    // Rule 2: 2x2 blocks
    for (int y = 0; y < q.size - 1; ++y) {
        for (int x = 0; x < q.size - 1; ++x) {
            bool c = q.get(x, y);
            if (c == q.get(x + 1, y) && c == q.get(x, y + 1) && c == q.get(x + 1, y + 1)) {
                score += 3;
            }
        }
    }
    // Rule 4: dark/light balance
    int dark = 0;
    for (uint8_t m : q.modules) dark += (m != 0);
    int total = q.size * q.size;
    int k = std::abs(dark * 20 - total * 10) / total;
    score += k * 10;
    return score;
}

inline QrMatrix encodeByteM(const std::string& text) {
    // 1. Pick smallest version (1..10) that fits Byte mode payload at ECC Level M
    const VersionSpecM* spec = nullptr;
    for (int i = 0; i < 10; ++i) {
        int ccBits = (kSpecsM[i].version <= 9) ? 8 : 16;
        int neededBits = 4 + ccBits + static_cast<int>(text.size()) * 8;
        if (neededBits <= kSpecsM[i].dataCodewords * 8) {
            spec = &kSpecsM[i];
            break;
        }
    }
    if (!spec) spec = &kSpecsM[9];

    // 2. Build data bitstream (Byte mode = 0b0100)
    std::vector<bool> bb;
    int ccBits = (spec->version <= 9) ? 8 : 16;
    size_t maxBytes = static_cast<size_t>((spec->dataCodewords * 8 - 4 - ccBits) / 8);
    size_t nBytes = (std::min)(text.size(), maxBytes);
    appendBits(bb, 0x4u, 4);
    appendBits(bb, static_cast<uint32_t>(nBytes), ccBits);
    for (size_t i = 0; i < nBytes; ++i) {
        appendBits(bb, static_cast<unsigned char>(text[i]), 8);
    }
    int capBits = spec->dataCodewords * 8;
    int termLen = (std::min)(4, capBits - static_cast<int>(bb.size()));
    appendBits(bb, 0u, termLen);
    while (bb.size() % 8 != 0) bb.push_back(false);

    std::vector<uint8_t> dataCw;
    dataCw.reserve(static_cast<size_t>(spec->dataCodewords));
    for (size_t i = 0; i < bb.size(); i += 8) {
        uint8_t byteVal = 0;
        for (int b = 0; b < 8; ++b) {
            byteVal = static_cast<uint8_t>((byteVal << 1) | (bb[i + static_cast<size_t>(b)] ? 1u : 0u));
        }
        dataCw.push_back(byteVal);
    }
    uint8_t padBytes[2] = {0xEC, 0x11};
    int padIdx = 0;
    while (static_cast<int>(dataCw.size()) < spec->dataCodewords) {
        dataCw.push_back(padBytes[padIdx & 1]);
        padIdx++;
    }

    // 3. Split into RS blocks & compute ECC codewords
    std::vector<uint8_t> div = rsDivisor(spec->eccPerBlock);
    std::vector<std::vector<uint8_t>> dataBlocks;
    std::vector<std::vector<uint8_t>> eccBlocks;
    size_t offset = 0;
    for (int i = 0; i < spec->g1Blocks; ++i) {
        std::vector<uint8_t> blk(dataCw.begin() + static_cast<ptrdiff_t>(offset),
                                 dataCw.begin() + static_cast<ptrdiff_t>(offset + static_cast<size_t>(spec->g1Data)));
        offset += static_cast<size_t>(spec->g1Data);
        eccBlocks.push_back(rsRemainder(blk, div));
        dataBlocks.push_back(std::move(blk));
    }
    for (int i = 0; i < spec->g2Blocks; ++i) {
        std::vector<uint8_t> blk(dataCw.begin() + static_cast<ptrdiff_t>(offset),
                                 dataCw.begin() + static_cast<ptrdiff_t>(offset + static_cast<size_t>(spec->g2Data)));
        offset += static_cast<size_t>(spec->g2Data);
        eccBlocks.push_back(rsRemainder(blk, div));
        dataBlocks.push_back(std::move(blk));
    }

    // 4. Interleave data & ECC codewords
    std::vector<uint8_t> finalCw;
    int maxDataLen = (std::max)(spec->g1Data, spec->g2Data);
    for (int i = 0; i < maxDataLen; ++i) {
        for (const auto& blk : dataBlocks) {
            if (i < static_cast<int>(blk.size())) finalCw.push_back(blk[static_cast<size_t>(i)]);
        }
    }
    for (int i = 0; i < spec->eccPerBlock; ++i) {
        for (const auto& eblk : eccBlocks) {
            finalCw.push_back(eblk[static_cast<size_t>(i)]);
        }
    }

    // 5. Place function patterns
    QrMatrix q;
    q.size = spec->size;
    q.modules.assign(static_cast<size_t>(q.size * q.size), 0);
    q.isFunc.assign(static_cast<size_t>(q.size * q.size), 0);

    for (int i = 0; i < q.size; ++i) {
        q.setFunc(6, i, i % 2 == 0);
        q.setFunc(i, 6, i % 2 == 0);
    }
    drawFinder(q, 3, 3);
    drawFinder(q, q.size - 4, 3);
    drawFinder(q, 3, q.size - 4);
    for (int i = 0; i < spec->alignCount; ++i) {
        for (int j = 0; j < spec->alignCount; ++j) {
            bool topL = (i == 0 && j == 0);
            bool topR = (i == 0 && j == spec->alignCount - 1);
            bool botL = (i == spec->alignCount - 1 && j == 0);
            if (!topL && !topR && !botL) {
                drawAlignment(q, spec->align[i], spec->align[j]);
            }
        }
    }
    drawFormatBits(q, 0);
    drawVersionBits(q, spec->version);

    // 6. Place data bits in zigzag columns
    size_t bitIdx = 0;
    size_t totalBits = finalCw.size() * 8;
    for (int right = q.size - 1; right >= 1; right -= 2) {
        if (right == 6) right = 5;
        for (int vert = 0; vert < q.size; ++vert) {
            for (int j = 0; j < 2; ++j) {
                int x = right - j;
                bool upward = (((right + 1) & 2) == 0);
                int y = upward ? (q.size - 1 - vert) : vert;
                if (!q.isFunc[static_cast<size_t>(y * q.size + x)] && bitIdx < totalBits) {
                    bool bit = ((finalCw[bitIdx >> 3] >> (7 - (bitIdx & 7))) & 1u) != 0;
                    q.setData(x, y, bit);
                    bitIdx++;
                }
            }
        }
    }

    // 7. Select optimal mask (0..7)
    int bestMask = 0;
    int bestScore = 1000000000;
    for (int m = 0; m < 8; ++m) {
        applyMask(q, m);
        drawFormatBits(q, m);
        int sc = penaltyScore(q);
        if (sc < bestScore) {
            bestScore = sc;
            bestMask = m;
        }
        applyMask(q, m); // revert
    }
    applyMask(q, bestMask);
    drawFormatBits(q, bestMask);
    return q;
}

} // namespace QrIso18004

inline std::string buildOfflineVietQrSvg(const std::string& bankId,
                                         const std::string& accountNo,
                                         const std::string& accountName,
                                         int64_t amountVnd,
                                         const std::string& addInfo,
                                         const std::string& emvPayload) {
    std::string b = sanitizeAscii(bankId, 16);
    std::string a = sanitizeAscii(accountNo, 24);
    std::string n = sanitizeAscii(accountName, 28);
    std::string info = sanitizeAscii(addInfo, 32);

    QrIso18004::QrMatrix qr = QrIso18004::encodeByteM(emvPayload);
    const int quiet = 4;
    const int modPx = 5;
    const int qrPx = (qr.size + quiet * 2) * modPx;
    const int padTop = 26;
    const int padBot = 50;
    const int totalW = qrPx;
    const int totalH = padTop + qrPx + padBot;
    const int cx = totalW / 2;

    std::ostringstream pathData;
    for (int y = 0; y < qr.size; ++y) {
        for (int x = 0; x < qr.size; ++x) {
            if (qr.get(x, y)) {
                int px = (x + quiet) * modPx;
                int py = padTop + (y + quiet) * modPx;
                pathData << "M" << px << "," << py << "h" << modPx << "v" << modPx << "h-" << modPx << "z";
            }
        }
    }

    std::ostringstream svg;
    svg << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 " << totalW << " " << totalH
        << "\" width=\"" << totalW << "\" height=\"" << totalH << "\" shape-rendering=\"crispEdges\">"
        << "<rect width=\"" << totalW << "\" height=\"" << totalH << "\" rx=\"14\" fill=\"#ffffff\" stroke=\"#cbd5e1\" stroke-width=\"2\"/>"
        << "<text x=\"" << cx << "\" y=\"20\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"12\" font-weight=\"bold\" fill=\"#0284c7\">VIETQR NAPAS247</text>"
        << "<path d=\"" << pathData.str() << "\" fill=\"#000000\"/>"
        << "<text x=\"" << cx << "\" y=\"" << (padTop + qrPx + 14) << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"11\" font-weight=\"bold\" fill=\"#0f172a\">" << b << " - " << a << "</text>"
        << "<text x=\"" << cx << "\" y=\"" << (padTop + qrPx + 29) << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"10\" fill=\"#334155\">" << n << " (" << amountVnd << " VND)</text>"
        << "<text x=\"" << cx << "\" y=\"" << (padTop + qrPx + 43) << "\" text-anchor=\"middle\" font-family=\"monospace\" font-size=\"9.5\" fill=\"#0369a1\">" << info << "</text>"
        << "</svg>";
    return svg.str();
}

} // namespace SaleApp::VietQr
