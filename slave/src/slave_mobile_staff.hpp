#pragma once

#include <algorithm>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "httplib.h"
#include "nlohmann/json.hpp"
#include "db.hpp"
#include "auth.hpp"
#include "rate_limiter.hpp"
#include "slave_local_ssl.hpp"
#include "slave_dot6_handlers.hpp"

namespace SaleApp::Backend {

class SlaveMobileStaff {
public:
    static void ensureSchema(Database& db) {
        try {
            db.execute(R"(
                CREATE TABLE IF NOT EXISTS staff_face_profiles (
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    user_id INTEGER UNIQUE NOT NULL,
                    descriptor_json TEXT NOT NULL,
                    photo_path TEXT DEFAULT '',
                    enrolled_by TEXT DEFAULT '',
                    allow_pin_fallback INTEGER DEFAULT 0,
                    model_version TEXT DEFAULT 'ai128',
                    updated_at TEXT DEFAULT (datetime('now','localtime'))
                )
            )");
            try { db.execute("ALTER TABLE staff_face_profiles ADD COLUMN allow_pin_fallback INTEGER DEFAULT 0"); } catch (...) {}
            try { db.execute("ALTER TABLE staff_face_profiles ADD COLUMN model_version TEXT DEFAULT 'legacy'"); } catch (...) {}
            db.execute(R"(
                CREATE TABLE IF NOT EXISTS staff_push_subscriptions (
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    user_id INTEGER NOT NULL,
                    endpoint TEXT UNIQUE NOT NULL,
                    p256dh TEXT DEFAULT '',
                    auth_key TEXT DEFAULT '',
                    user_agent TEXT DEFAULT '',
                    updated_at TEXT DEFAULT (datetime('now','localtime'))
                )
            )");
            db.execute(R"(
                CREATE TABLE IF NOT EXISTS staff_devices (
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    user_id INTEGER NOT NULL,
                    device_uuid TEXT NOT NULL,
                    device_label TEXT DEFAULT '',
                    status TEXT DEFAULT 'trusted',
                    last_ip TEXT DEFAULT '',
                    last_seen_at TEXT DEFAULT (datetime('now','localtime')),
                    created_at TEXT DEFAULT (datetime('now','localtime')),
                    UNIQUE(user_id, device_uuid)
                )
            )");
            try { db.execute("ALTER TABLE users ADD COLUMN max_devices INTEGER DEFAULT 1"); } catch (...) {}
        } catch (...) {}
    }

    static bool verifyOrBindStaffDevice(Database& db, int64_t userId, const std::string& deviceUuid,
                                        const std::string& deviceLabel, const std::string& clientIp,
                                        std::string& outMsg) {
        if (deviceUuid.empty()) return true;
        ensureSchema(db);
        try {
            auto uRow = db.queryRow("SELECT COALESCE(max_devices, 1) AS md, LOWER(COALESCE(role,'')) AS r FROM users WHERE id = :uid LIMIT 1", {{":uid", std::to_string(userId)}});
            std::string uRole = (!uRow.is_null() && uRow.contains("r") && !uRow["r"].is_null()) ? uRow.value("r", std::string("")) : "";
            bool isOwner = (uRole == "admin" || uRole == "super_admin");
            if (isOwner) {
                db.execute(
                    "INSERT INTO staff_devices (user_id, device_uuid, device_label, status, last_ip, last_seen_at) "
                    "VALUES (:uid, :duuid, :lbl, 'trusted', :ip, datetime('now','localtime')) "
                    "ON CONFLICT(user_id, device_uuid) DO UPDATE SET status='trusted', last_ip=excluded.last_ip, last_seen_at=excluded.last_seen_at",
                    {{":uid", std::to_string(userId)}, {":duuid", deviceUuid}, {":lbl", deviceLabel.empty() ? "Thiết bị Chủ quán" : deviceLabel}, {":ip", clientIp}}
                );
                return true;
            }

            auto row = db.queryRow(
                "SELECT id, COALESCE(status,'trusted') AS status FROM staff_devices WHERE user_id = :uid AND device_uuid = :duuid LIMIT 1",
                {{":uid", std::to_string(userId)}, {":duuid", deviceUuid}}
            );
            if (!row.is_null() && row.contains("id") && !row["id"].is_null()) {
                std::string st = row.value("status", std::string("trusted"));
                if (st == "trusted") {
                    db.execute(
                        "UPDATE staff_devices SET last_ip = :ip, last_seen_at = datetime('now','localtime'), "
                        "device_label = CASE WHEN :lbl != '' THEN :lbl ELSE device_label END WHERE id = :id",
                        {{":ip", clientIp}, {":lbl", deviceLabel}, {":id", std::to_string(row["id"].get<int64_t>())}}
                    );
                    return true;
                }
                if (st == "revoked") {
                    outMsg = "Thiết bị này đã bị Quản lý thu hồi quyền truy cập!";
                    return false;
                }
                outMsg = "Thiết bị đang chờ Quản lý phê duyệt trong mục Quản lý Nhân sự!";
                return false;
            }

            int maxDevices = 1;
            if (!uRow.is_null() && uRow.contains("md") && !uRow["md"].is_null()) {
                maxDevices = std::max(1, uRow.value("md", 1));
            }
            auto cRow = db.queryRow("SELECT COUNT(*) AS cnt FROM staff_devices WHERE user_id = :uid AND status = 'trusted'", {{":uid", std::to_string(userId)}});
            int trustedCnt = (!cRow.is_null() && cRow.contains("cnt")) ? cRow.value("cnt", 0) : 0;

            if (trustedCnt < maxDevices) {
                db.execute(
                    "INSERT INTO staff_devices (user_id, device_uuid, device_label, status, last_ip, last_seen_at) "
                    "VALUES (:uid, :duuid, :lbl, 'trusted', :ip, datetime('now','localtime'))",
                    {{":uid", std::to_string(userId)}, {":duuid", deviceUuid}, {":lbl", deviceLabel.empty() ? "Mobile Staff" : deviceLabel}, {":ip", clientIp}}
                );
                return true;
            }
            db.execute(
                "INSERT OR IGNORE INTO staff_devices (user_id, device_uuid, device_label, status, last_ip, last_seen_at) "
                "VALUES (:uid, :duuid, :lbl, 'pending', :ip, datetime('now','localtime'))",
                {{":uid", std::to_string(userId)}, {":duuid", deviceUuid}, {":lbl", deviceLabel.empty() ? "Thiết bị lạ" : deviceLabel}, {":ip", clientIp}}
            );
            outMsg = "Phát hiện đăng nhập từ thiết bị lạ! Yêu cầu đã gửi Quản lý phê duyệt.";
            return false;
        } catch (...) {
            return true;
        }
    }

    static std::vector<unsigned char> base64Decode(const std::string& input) {
        static const int T[256] = {
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,
            52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-1,-1,-1,
            -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,
            15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
            -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,
            41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1
        };
        std::vector<unsigned char> out;
        int val = 0, valb = -8;
        for (unsigned char c : input) {
            if (T[c] == -1) continue;
            val = (val << 6) + T[c];
            valb += 6;
            if (valb >= 0) {
                out.push_back(static_cast<unsigned char>((val >> valb) & 0xFF));
                valb -= 8;
            }
        }
        return out;
    }

    static std::string saveBase64Photo(const std::filesystem::path& uploadsDir, const std::string& subDir,
                                       const std::string& fileName, const std::string& dataUrl) {
        if (dataUrl.empty()) return "";
        std::string b64 = dataUrl;
        auto comma = b64.find(',');
        if (comma != std::string::npos) b64 = b64.substr(comma + 1);
        auto bytes = base64Decode(b64);
        if (bytes.size() < 200 || bytes.size() > 3 * 1024 * 1024) return "";
        std::filesystem::path dir = uploadsDir / subDir;
        try { std::filesystem::create_directories(dir); } catch (...) {}
        std::filesystem::path fp = dir / fileName;
        std::ofstream ofs(fp, std::ios::binary);
        if (!ofs) return "";
        ofs.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        ofs.close();
        return "/uploads/" + subDir + "/" + fileName;
    }

    static double cosineSimilarity(const std::vector<double>& a, const std::vector<double>& b) {
        if (a.empty() || a.size() != b.size()) return 0.0;
        double dot = 0.0, na = 0.0, nb = 0.0;
        for (size_t i = 0; i < a.size(); ++i) {
            dot += a[i] * b[i];
            na += a[i] * a[i];
            nb += b[i] * b[i];
        }
        if (na <= 1e-12 || nb <= 1e-12) return 0.0;
        return dot / (std::sqrt(na) * std::sqrt(nb));
    }

    static double euclideanDistance(const std::vector<double>& a, const std::vector<double>& b) {
        if (a.empty() || a.size() != b.size()) return 99.0;
        double sum = 0.0;
        for (size_t i = 0; i < a.size(); ++i) {
            double d = a[i] - b[i];
            sum += d * d;
        }
        return std::sqrt(sum);
    }

    // Hỗ trợ cả mẫu 1 vector [f1..f128] lẫn mẫu 3 góc [[...], [...], [...]]
    static double matchFaceDescriptors(const nlohmann::json& storedJson, const std::vector<double>& vLive,
                                       const std::string& storedModel, const std::string& liveModel) {
        auto parseVec = [](const nlohmann::json& arr) {
            std::vector<double> v;
            if (!arr.is_array()) return v;
            v.reserve(arr.size());
            for (const auto& x : arr) if (x.is_number()) v.push_back(x.get<double>());
            return v;
        };
        std::vector<std::vector<double>> storedList;
        if (storedJson.is_array() && !storedJson.empty()) {
            if (storedJson[0].is_array()) {
                for (const auto& sub : storedJson) {
                    auto v = parseVec(sub);
                    if (v.size() >= 16) storedList.push_back(std::move(v));
                }
            } else {
                auto v = parseVec(storedJson);
                if (v.size() >= 16) storedList.push_back(std::move(v));
            }
        }
        if (storedList.empty() || vLive.empty()) return 0.0;

        bool bothAi128 = (storedModel == "ai128" && liveModel == "ai128");
        if (bothAi128) {
            double bestDist = 99.0;
            for (const auto& sv : storedList) {
                if (sv.size() != vLive.size()) continue;
                double d = euclideanDistance(sv, vLive);
                if (d < bestDist) bestDist = d;
            }
            // Quy đổi khoảng cách Euclidean ResNet 128D sang thang điểm [0..1]
            // dist <= 0.45 -> ~0.88..0.98 (rất giống), dist == 0.50 -> 0.80 (ngưỡng chuẩn)
            if (bestDist >= 1.5) return 0.0;
            double score = 1.0 - (bestDist * 0.40);
            if (bestDist > 0.52) score = std::min(score, 0.72);
            return std::max(0.0, std::min(1.0, score));
        }

        // Legacy 8x8 grid (chống lệch vị trí ±1 ô khi cầm điện thoại hơi lệch trái/phải/lên/xuống)
        if (storedModel != liveModel) return 0.0;
        double bestCos = 0.0;
        for (const auto& sv : storedList) {
            double s0 = cosineSimilarity(sv, vLive);
            if (s0 > bestCos) bestCos = s0;
            if (sv.size() == 128 && vLive.size() == 128) {
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (dx == 0 && dy == 0) continue;
                        double dot = 0.0, na = 0.0, nb = 0.0;
                        for (int half = 0; half < 128; half += 64) {
                            for (int y = 0; y < 8; ++y) {
                                int sy = y + dy;
                                if (sy < 0 || sy >= 8) continue;
                                for (int x = 0; x < 8; ++x) {
                                    int sx = x + dx;
                                    if (sx < 0 || sx >= 8) continue;
                                    double a = sv[half + y * 8 + x];
                                    double b = vLive[half + sy * 8 + sx];
                                    dot += a * b;
                                    na += a * a;
                                    nb += b * b;
                                }
                            }
                        }
                        if (na > 1e-9 && nb > 1e-9) {
                            double shifted = (dot / (std::sqrt(na) * std::sqrt(nb))) * 0.97;
                            if (shifted > bestCos) bestCos = shifted;
                        }
                    }
                }
            }
        }
        return bestCos;
    }

    static std::string base64UrlEncode(const unsigned char* data, size_t len) {
        std::vector<unsigned char> v(data, data + len);
        std::string b64 = LocalSslManager::base64Encode(v);
        std::string out;
        out.reserve(b64.size());
        for (char c : b64) {
            if (c == '+') out.push_back('-');
            else if (c == '/') out.push_back('_');
            else if (c != '=') out.push_back(c);
        }
        return out;
    }

    static bool getOrCreateVapidKeys(Database& db, std::string& pubOut, std::string& privPemOut) {
        try {
            auto rPub = db.queryRow("SELECT setting_value FROM store_settings WHERE setting_key = 'staff_vapid_pub' LIMIT 1");
            auto rPriv = db.queryRow("SELECT setting_value FROM store_settings WHERE setting_key = 'staff_vapid_priv_pem' LIMIT 1");
            if (!rPub.is_null() && rPub.contains("setting_value") && !rPub["setting_value"].is_null() &&
                !rPriv.is_null() && rPriv.contains("setting_value") && !rPriv["setting_value"].is_null()) {
                pubOut = rPub["setting_value"].get<std::string>();
                privPemOut = rPriv["setting_value"].get<std::string>();
                if (pubOut.size() >= 60 && privPemOut.find("BEGIN") != std::string::npos) return true;
            }
        } catch (...) {}
#ifdef CPPHTTPLIB_OPENSSL_SUPPORT
        EVP_PKEY* pkey = EVP_EC_gen("P-256");
        if (pkey) {
            unsigned char pubBuf[128] = {0};
            size_t pubLen = sizeof(pubBuf);
            if (EVP_PKEY_get_octet_string_param(pkey, "pub", pubBuf, pubLen, &pubLen) == 1 && pubLen == 65) {
                pubOut = base64UrlEncode(pubBuf, pubLen);
                BIO* bio = BIO_new(BIO_s_mem());
                if (bio && PEM_write_bio_PrivateKey(bio, pkey, nullptr, nullptr, 0, nullptr, nullptr) == 1) {
                    char* pemData = nullptr;
                    long pemLen = BIO_get_mem_data(bio, &pemData);
                    if (pemData && pemLen > 0) privPemOut.assign(pemData, static_cast<size_t>(pemLen));
                }
                if (bio) BIO_free(bio);
                if (!pubOut.empty() && !privPemOut.empty()) {
                    try {
                        db.execute("DELETE FROM store_settings WHERE setting_key IN ('staff_vapid_pub','staff_vapid_priv_pem')");
                        db.execute("INSERT INTO store_settings (setting_key, setting_value) VALUES ('staff_vapid_pub', :v)", {{":v", pubOut}});
                        db.execute("INSERT INTO store_settings (setting_key, setting_value) VALUES ('staff_vapid_priv_pem', :v)", {{":v", privPemOut}});
                    } catch (...) {}
                    EVP_PKEY_free(pkey);
                    return true;
                }
            }
            EVP_PKEY_free(pkey);
        }
#endif
        return false;
    }

    static std::string getOrCreateVapidPublicKey(Database& db) {
        std::string pub, priv;
        getOrCreateVapidKeys(db, pub, priv);
        return pub;
    }

    static void dispatchWebPushToWorkingStaffAsync(const std::string& title, const std::string& body,
                                                   const std::string& url = "/staff", int64_t onlyUserId = 0) {
        std::string pub, privPem;
        auto& db = Database::instance();
        ensureSchema(db);
        if (!getOrCreateVapidKeys(db, pub, privPem)) return;

        nlohmann::json subs = nlohmann::json::array();
        try {
            nlohmann::json rows;
            if (onlyUserId > 0) {
                rows = db.query("SELECT endpoint, p256dh, auth_key FROM staff_push_subscriptions WHERE user_id = :uid",
                                {{":uid", std::to_string(onlyUserId)}});
            } else {
                // CHỈ gửi đẩy tới nhân viên đang trực ca (status = 'working') hoặc Admin!
                rows = db.query(R"(
                    SELECT DISTINCT s.endpoint, s.p256dh, s.auth_key
                    FROM staff_push_subscriptions s
                    JOIN users u ON u.id = s.user_id
                    LEFT JOIN attendances a ON a.user_id = s.user_id AND a.status = 'working'
                    WHERE a.id IS NOT NULL OR LOWER(COALESCE(u.role,'')) = 'admin'
                )");
            }
            for (const auto& r : rows) {
                std::string ep = r.value("endpoint", std::string(""));
                std::string p256 = r.value("p256dh", std::string(""));
                std::string au = r.value("auth_key", std::string(""));
                if (!ep.empty() && !p256.empty() && !au.empty()) {
                    subs.push_back(nlohmann::json({{"endpoint", ep}, {"p256dh", p256}, {"auth", au}}));
                }
            }
        } catch (...) {}

        if (subs.empty()) return;

        nlohmann::json job = {
            {"pubKey", pub},
            {"privKeyPem", privPem},
            {"subscriptions", subs},
            {"payload", {{"title", title}, {"body", body}, {"url", url}, {"tag", "cn-staff-" + std::to_string(std::time(nullptr))}}}
        };
        std::string jobStr = job.dump();

        std::thread([jobStr]() {
            try {
                std::filesystem::path tmpFile = std::filesystem::temp_directory_path() / ("cn_push_" + std::to_string(std::time(nullptr)) + ".json");
                {
                    std::ofstream ofs(tmpFile, std::ios::binary);
                    ofs << jobStr;
                }
                std::string cmd = "node \"tools/send_web_push.js\" < \"" + tmpFile.string() + "\" > NUL 2>&1";
                std::system(cmd.c_str());
                std::error_code ec;
                std::filesystem::remove(tmpFile, ec);
            } catch (...) {}
        }).detach();
    }

    static std::string getStoreNameSafe() {
        try {
            auto row = Database::instance().queryRow("SELECT setting_value FROM store_settings WHERE setting_key = 'store_name' LIMIT 1");
            if (!row.is_null() && row.contains("setting_value") && !row["setting_value"].is_null()) {
                std::string s = row["setting_value"].get<std::string>();
                if (!s.empty()) return s;
            }
        } catch (...) {}
        return "CyberNexus POS";
    }

    static void registerRoutes(httplib::Server& svr,
                               const std::filesystem::path& webDir,
                               const std::filesystem::path& uploadsDir,
                               const LocalSslPaths& sslInfo,
                               int httpPort) {
        // 1. Dedicated Mobile Staff App routes (/staff, /staff-manifest.json, /staff-sw.js)
        auto serveWebFile = [webDir](const std::string& fileName, const std::string& mime, bool noCache, bool swScope = false) {
            return [webDir, fileName, mime, noCache, swScope](const httplib::Request&, httplib::Response& res) {
                if (noCache) {
                    res.set_header("Cache-Control", "no-store, no-cache, must-revalidate, max-age=0");
                    res.set_header("Pragma", "no-cache");
                    res.set_header("Expires", "0");
                }
                if (swScope) {
                    res.set_header("Service-Worker-Allowed", "/");
                }
                std::filesystem::path fp = webDir / fileName;
                if (std::filesystem::exists(fp)) {
                    std::ifstream ifs(fp, std::ios::binary);
                    if (ifs) {
                        std::ostringstream buf;
                        buf << ifs.rdbuf();
                        res.status = 200;
                        res.set_content(buf.str(), mime);
                        return;
                    }
                }
                res.status = 404;
                res.set_content("Not Found", "text/plain");
            };
        };

        svr.Get("/staff", serveWebFile("staff_mobile.html", "text/html; charset=utf-8", true));
        svr.Get("/staff.html", serveWebFile("staff_mobile.html", "text/html; charset=utf-8", true));
        svr.Get("/staff-manifest.json", serveWebFile("staff-manifest.json", "application/manifest+json; charset=utf-8", true));
        svr.Get("/staff-sw.js", serveWebFile("staff-sw.js", "application/javascript; charset=utf-8", true, true));

        // 2. Local SSL & Root CA download endpoints (for 1-tap iPhone QR setup)
        svr.Get("/api/ssl/info", [sslInfo, httpPort](const httplib::Request&, httplib::Response& res) {
            std::string ip = sslInfo.primaryLanIp.empty() ? "127.0.0.1" : sslInfo.primaryLanIp;
            nlohmann::json j = {
                {"success", true},
                {"ca_ready", sslInfo.ready},
                {"https_port", sslInfo.httpsPort},
                {"http_port", httpPort},
                {"primary_ip", ip},
                {"lan_ips", sslInfo.lanIps},
                {"ca_fingerprint", sslInfo.caFingerprint},
                {"ca_crt_url", "http://" + ip + ":" + std::to_string(httpPort) + "/api/ssl/ca.crt"},
                {"mobileconfig_url", "http://" + ip + ":" + std::to_string(httpPort) + "/api/ssl/cybernexus-ca.mobileconfig"},
                {"staff_https_url", "https://" + ip + ":" + std::to_string(sslInfo.httpsPort) + "/staff"},
                {"staff_http_url", "http://" + ip + ":" + std::to_string(httpPort) + "/staff"},
                {"error", sslInfo.error}
            };
            res.set_content(j.dump(), "application/json; charset=utf-8");
        });

        svr.Get("/api/ssl/ca.crt", [sslInfo](const httplib::Request&, httplib::Response& res) {
            std::string pem = LocalSslManager::readFileText(sslInfo.caCertPath);
            if (pem.empty()) {
                res.status = 404;
                res.set_content("CA certificate not ready", "text/plain");
                return;
            }
            res.set_header("Content-Disposition", "attachment; filename=\"CyberNexus-Local-CA.crt\"");
            res.set_header("Cache-Control", "no-store");
            res.set_content(pem, "application/x-x509-ca-cert");
        });

#ifdef CPPHTTPLIB_OPENSSL_SUPPORT
        svr.Get("/api/ssl/cybernexus-ca.mobileconfig", [sslInfo](const httplib::Request&, httplib::Response& res) {
            std::string xml = LocalSslManager::buildIosMobileConfig(sslInfo.caCertPath, getStoreNameSafe());
            if (xml.empty()) {
                res.status = 404;
                res.set_content("CA profile not ready", "text/plain");
                return;
            }
            res.set_header("Cache-Control", "no-store");
            res.set_content(xml, "application/x-apple-aspen-config");
        });
#endif

        // 3. Mobile FaceID Attendance & 1:N FaceID Login APIs
        svr.Post("/api/mobile_faceid/login", [uploadsDir](const httplib::Request& req, httplib::Response& res) {
            auto body = nlohmann::json::parse(req.body, nullptr, false);
            if (!body.is_object() || !body.contains("descriptor") || !body["descriptor"].is_array() || body["descriptor"].size() < 16) {
                res.status = 400;
                res.set_content("{\"success\":false,\"message\":\"Không nhận được dữ liệu khuôn mặt.\"}", "application/json; charset=utf-8");
                return;
            }
            if (!body.value("liveness_passed", false)) {
                res.status = 400;
                res.set_content("{\"success\":false,\"message\":\"Vui lòng cử động nhẹ đầu hoặc chớp mắt trước camera để xác nhận người thật.\"}", "application/json; charset=utf-8");
                return;
            }
            std::string clientIp = req.get_header_value("X-Forwarded-For");
            if (clientIp.empty()) clientIp = req.remote_addr;
            if (clientIp.empty()) clientIp = "127.0.0.1";
            std::string deviceUuid = body.value("device_uuid", std::string(""));
            std::string deviceLabel = body.value("device_label", std::string(""));
            std::string rateKey = clientIp + ":" + deviceUuid;
            int retryAfter = 0;
            if (SaleApp::Security::RateLimiter::instance().isLocked("mobile_faceid", rateKey, retryAfter)) {
                res.status = 429;
                res.set_content(nlohmann::json({
                    {"success", false},
                    {"code", "FACEID_RATE_LIMITED"},
                    {"retry_after", retryAfter},
                    {"message", "Quét FaceID sai quá nhiều lần. Vui lòng thử lại sau " + std::to_string(retryAfter) + " giây."}
                }).dump(), "application/json; charset=utf-8");
                return;
            }

            std::vector<double> vLive;
            for (const auto& x : body["descriptor"]) if (x.is_number()) vLive.push_back(x.get<double>());
            std::string liveModel = body.value("model_version", std::string("legacy"));

            auto& db = Database::instance();
            ensureSchema(db);
            auto candidates = db.query(R"(
                SELECT u.id, COALESCE(u.user_code, '') AS user_code, u.username,
                       COALESCE(u.fullname, u.username) AS fullname,
                       COALESCE(u.role, 'waiter') AS role,
                       p.descriptor_json,
                       COALESCE(p.model_version, 'legacy') AS model_version
                FROM staff_face_profiles p
                JOIN users u ON u.id = p.user_id
                WHERE COALESCE(u.status, 'active') = 'active'
                  AND LOWER(COALESCE(u.role, '')) != 'customer'
            )");

            double bestSim = 0.0;
            double secondSim = 0.0;
            nlohmann::json bestUser = nullptr;
            for (const auto& row : candidates) {
                auto storedJson = nlohmann::json::parse(row.value("descriptor_json", std::string("")), nullptr, false);
                if (!storedJson.is_array()) continue;
                std::string storedModel = row.value("model_version", std::string("legacy"));
                double sim = matchFaceDescriptors(storedJson, vLive, storedModel, liveModel);
                if (sim > bestSim) {
                    secondSim = bestSim;
                    bestSim = sim;
                    bestUser = row;
                } else if (sim > secondSim) {
                    secondSim = sim;
                }
            }

            double minThreshold = (liveModel == "ai128") ? 0.78 : 0.65;
            bool marginOk = (candidates.size() <= 1) || ((bestSim - secondSim) >= 0.04);
            if (bestUser.is_null() || bestSim < minThreshold || !marginOk) {
                SaleApp::Security::RateLimiter::instance().recordFailure("mobile_faceid", rateKey, 6, 180, 180);
                int pctShow = static_cast<int>(std::round(bestSim * 100.0));
                nlohmann::json fail = {
                    {"success", false},
                    {"similarity", std::round(bestSim * 1000.0) / 10.0},
                    {"message", "Chưa khớp mẫu FaceID (Độ khớp: " + std::to_string(pctShow) + "%). Giữ thẳng mặt nơi đủ sáng hoặc nhờ Admin mở khóa PIN tạm!"}
                };
                res.status = 401;
                res.set_content(fail.dump(), "application/json; charset=utf-8");
                return;
            }

            int64_t matchedUid = bestUser["id"].get<int64_t>();
            std::string devMsg;
            if (!verifyOrBindStaffDevice(db, matchedUid, deviceUuid, deviceLabel, clientIp, devMsg)) {
                res.status = 403;
                res.set_content(nlohmann::json({
                    {"success", false},
                    {"code", "DEVICE_PENDING_APPROVAL"},
                    {"message", devMsg}
                }).dump(), "application/json; charset=utf-8");
                return;
            }
            SaleApp::Security::RateLimiter::instance().clearFailures("mobile_faceid", rateKey);

            SessionUser sUser;
            sUser.id = bestUser["id"].get<int64_t>();
            sUser.user_code = bestUser.value("user_code", std::string(""));
            sUser.username = bestUser.value("username", std::string(""));
            sUser.fullname = bestUser.value("fullname", sUser.username);
            sUser.role = bestUser.value("role", std::string("waiter"));
            sUser.is_super_admin = (sUser.role == "super_admin");
            std::string token = AuthService::instance().createSession(sUser);

            res.headers.emplace("Set-Cookie", AuthService::formatCookie("pos_token", token));
            res.headers.emplace("Set-Cookie", AuthService::formatCookie("PHPSESSID", token));

            std::string tsStr = std::to_string(std::time(nullptr));
            std::string photoRel = saveBase64Photo(
                uploadsDir, "attendance",
                "face_login_" + std::to_string(sUser.id) + "_" + tsStr + ".jpg",
                body.value("photo_base64", "")
            );
            int pct = static_cast<int>(std::round(bestSim * 100.0));

            // Tự động chấm công Vào ca (hoặc giữ nguyên ca đang mở)
            auto openRow = db.queryRow(R"(
                SELECT id, check_in_time, COALESCE(source, 'auto_login') AS source
                FROM attendances
                WHERE user_id = :uid AND status = 'working' AND work_date = date('now','localtime')
                ORDER BY id DESC LIMIT 1
            )", {{":uid", std::to_string(sUser.id)}});

            std::string attMsg;
            if (!openRow.is_null() && openRow.contains("id") && !openRow["id"].is_null()) {
                db.execute(R"(
                    UPDATE attendances
                    SET source = 'mobile_faceid',
                        verify_mode = 'face',
                        device_name = 'Mobile FaceID Login',
                        photo_path = CASE WHEN :photo != '' THEN :photo ELSE photo_path END,
                        confidence = :conf,
                        last_heartbeat_at = datetime('now','localtime')
                    WHERE id = :id
                )", {{":photo", photoRel}, {":conf", bestSim}, {":id", openRow["id"]}});
                attMsg = "Đang trong ca từ " + openRow.value("check_in_time", std::string(""));
            } else {
                nlohmann::json punchResult;
                std::string punchErr;
                int httpCode = 200;
                Dot6Handlers::processUnifiedAttendancePunch(
                    db, sUser.id, "checkin", "mobile_faceid", "face",
                    0, "Mobile FaceID Login", photoRel,
                    "mfacelogin_" + std::to_string(sUser.id) + "_" + tsStr,
                    "", "Đăng nhập & Chấm công FaceID (Độ khớp " + std::to_string(pct) + "%)",
                    5, punchResult, punchErr, httpCode
                );
                attMsg = "Đã chấm công Vào ca";
            }

            db.execute("UPDATE users SET is_online = 1, last_active_at = datetime('now','localtime') WHERE id = :uid",
                       {{":uid", std::to_string(sUser.id)}});

            nlohmann::json okResp = {
                {"success", true},
                {"authenticated", true},
                {"token", token},
                {"similarity", std::round(bestSim * 1000.0) / 10.0},
                {"user", {
                    {"id", sUser.id},
                    {"user_code", sUser.user_code},
                    {"username", sUser.username},
                    {"fullname", sUser.fullname},
                    {"full_name", sUser.fullname},
                    {"role", sUser.role}
                }},
                {"message", "Xin chào " + sUser.fullname + " — " + attMsg + " (" + std::to_string(pct) + "%)!"}
            };
            res.set_content(okResp.dump(), "application/json; charset=utf-8");
        });

        svr.Get("/api/mobile_faceid/status", [](const httplib::Request& req, httplib::Response& res) {
            auto userOpt = AuthService::instance().authenticate(req);
            if (!userOpt.has_value()) {
                res.status = 401;
                res.set_content("{\"success\":false,\"message\":\"Chưa đăng nhập!\"}", "application/json; charset=utf-8");
                return;
            }
            auto& db = Database::instance();
            ensureSchema(db);
            const auto& u = userOpt.value();

            auto prof = db.queryRow("SELECT id, photo_path, enrolled_by, updated_at FROM staff_face_profiles WHERE user_id = :uid LIMIT 1",
                                    {{":uid", std::to_string(u.id)}});
            bool enrolled = !prof.is_null() && prof.contains("id") && !prof["id"].is_null();

            auto att = db.queryRow(R"(
                SELECT id, check_in_time AS check_in, check_out_time AS check_out,
                       status, live_status, late_minutes, source, verify_mode
                FROM attendances
                WHERE user_id = :uid AND (status = 'working' OR work_date = date('now','localtime'))
                ORDER BY CASE WHEN status = 'working' THEN 0 ELSE 1 END, id DESC LIMIT 1
            )", {{":uid", std::to_string(u.id)}});

            nlohmann::json todayAtt = nullptr;
            if (!att.is_null() && att.contains("id") && !att["id"].is_null()) {
                todayAtt = att;
            }

            nlohmann::json resp = {
                {"success", true},
                {"user", {{"id", u.id}, {"username", u.username}, {"full_name", u.fullname}, {"role", u.role}}},
                {"enrolled", enrolled},
                {"photo_path", enrolled ? prof.value("photo_path", "") : ""},
                {"updated_at", enrolled ? prof.value("updated_at", "") : ""},
                {"today_attendance", todayAtt}
            };
            res.set_content(resp.dump(), "application/json; charset=utf-8");
        });

        svr.Post("/api/mobile_faceid/enroll", [uploadsDir](const httplib::Request& req, httplib::Response& res) {
            auto userOpt = AuthService::instance().authenticate(req);
            if (!userOpt.has_value()) {
                res.status = 401;
                res.set_content("{\"success\":false,\"message\":\"Chưa đăng nhập!\"}", "application/json; charset=utf-8");
                return;
            }
            auto body = nlohmann::json::parse(req.body, nullptr, false);
            bool hasMulti = body.is_object() && body.contains("descriptors") && body["descriptors"].is_array() && !body["descriptors"].empty();
            bool hasSingle = body.is_object() && body.contains("descriptor") && body["descriptor"].is_array() && body["descriptor"].size() >= 16;
            if (!hasMulti && !hasSingle) {
                res.status = 400;
                res.set_content("{\"success\":false,\"message\":\"Dữ liệu khuôn mặt không hợp lệ.\"}", "application/json; charset=utf-8");
                return;
            }
            nlohmann::json payloadDesc = hasMulti ? body["descriptors"] : body["descriptor"];
            std::string modelVer = body.value("model_version", std::string("legacy"));

            const auto& u = userOpt.value();
            int64_t targetUserId = u.id;
            if (body.contains("user_id") && body["user_id"].is_number_integer() && (u.role == "admin" || u.is_super_admin)) {
                targetUserId = body["user_id"].get<int64_t>();
            }

            std::string photoRel = saveBase64Photo(
                uploadsDir, "faces",
                "user_" + std::to_string(targetUserId) + ".jpg",
                body.value("photo_base64", "")
            );

            auto& db = Database::instance();
            ensureSchema(db);
            db.execute(R"(
                INSERT INTO staff_face_profiles (user_id, descriptor_json, photo_path, enrolled_by, model_version, updated_at)
                VALUES (:uid, :desc, :photo, :by, :mv, datetime('now','localtime'))
                ON CONFLICT(user_id) DO UPDATE SET
                    descriptor_json = excluded.descriptor_json,
                    photo_path = CASE WHEN excluded.photo_path != '' THEN excluded.photo_path ELSE staff_face_profiles.photo_path END,
                    enrolled_by = excluded.enrolled_by,
                    model_version = excluded.model_version,
                    updated_at = datetime('now','localtime')
            )", {
                {":uid", std::to_string(targetUserId)},
                {":desc", payloadDesc.dump()},
                {":photo", photoRel},
                {":by", u.username},
                {":mv", modelVer}
            });

            nlohmann::json resp = {
                {"success", true},
                {"message", "Đã lưu mẫu khuôn mặt FaceID thành công!"},
                {"user_id", targetUserId},
                {"photo_path", photoRel}
            };
            res.set_content(resp.dump(), "application/json; charset=utf-8");
        });

        svr.Post("/api/mobile_faceid/punch", [uploadsDir](const httplib::Request& req, httplib::Response& res) {
            auto userOpt = AuthService::instance().authenticate(req);
            if (!userOpt.has_value()) {
                res.status = 401;
                res.set_content("{\"success\":false,\"message\":\"Chưa đăng nhập!\"}", "application/json; charset=utf-8");
                return;
            }
            auto body = nlohmann::json::parse(req.body, nullptr, false);
            if (!body.is_object() || !body.contains("descriptor") || !body["descriptor"].is_array() || body["descriptor"].size() < 16) {
                res.status = 400;
                res.set_content("{\"success\":false,\"message\":\"Không nhận được dữ liệu khuôn mặt.\"}", "application/json; charset=utf-8");
                return;
            }
            if (!body.value("liveness_passed", false)) {
                res.status = 400;
                res.set_content("{\"success\":false,\"message\":\"Chưa vượt qua kiểm tra người thật (vui lòng cử động nhẹ trước camera).\"}", "application/json; charset=utf-8");
                return;
            }

            const auto& u = userOpt.value();
            auto& db = Database::instance();
            ensureSchema(db);

            auto prof = db.queryRow("SELECT descriptor_json, COALESCE(model_version, 'legacy') AS model_version FROM staff_face_profiles WHERE user_id = :uid LIMIT 1",
                                    {{":uid", std::to_string(u.id)}});
            if (prof.is_null() || !prof.contains("descriptor_json") || prof["descriptor_json"].is_null()) {
                res.status = 400;
                res.set_content("{\"success\":false,\"need_enroll\":true,\"message\":\"Bạn chưa đăng ký khuôn mặt mẫu FaceID. Vui lòng đăng ký trước!\"}", "application/json; charset=utf-8");
                return;
            }

            auto storedJson = nlohmann::json::parse(prof["descriptor_json"].get<std::string>(), nullptr, false);
            if (!storedJson.is_array()) {
                res.status = 500;
                res.set_content("{\"success\":false,\"message\":\"Dữ liệu mẫu khuôn mặt bị lỗi.\"}", "application/json; charset=utf-8");
                return;
            }

            std::vector<double> vLive;
            for (const auto& x : body["descriptor"]) if (x.is_number()) vLive.push_back(x.get<double>());
            std::string storedModel = prof.value("model_version", std::string("legacy"));
            std::string liveModel = body.value("model_version", std::string("legacy"));

            double sim = matchFaceDescriptors(storedJson, vLive, storedModel, liveModel);
            double minPunchSim = (liveModel == "ai128") ? 0.72 : 0.55;
            if (sim < minPunchSim) {
                std::string extraHint = (storedModel != liveModel) ? " (Mẫu cũ chưa nâng cấp AI — vui lòng cập nhật lại mẫu khuôn mặt ở mục Tài khoản!)" : "";
                nlohmann::json fail = {
                    {"success", false},
                    {"need_reenroll", storedModel != liveModel},
                    {"similarity", std::round(sim * 1000.0) / 10.0},
                    {"message", "Khuôn mặt không khớp mẫu đã đăng ký (Độ khớp: " + std::to_string(static_cast<int>(std::round(sim * 100.0))) + "%)." + extraHint}
                };
                res.status = 403;
                res.set_content(fail.dump(), "application/json; charset=utf-8");
                return;
            }

            std::string tsStr = std::to_string(std::time(nullptr));
            std::string photoRel = saveBase64Photo(
                uploadsDir, "attendance",
                "face_" + std::to_string(u.id) + "_" + tsStr + ".jpg",
                body.value("photo_base64", "")
            );

            std::string mode = body.value("mode", "auto");
            if (mode != "checkin" && mode != "checkout" && mode != "auto") mode = "auto";
            std::string extId = "mface_" + std::to_string(u.id) + "_" + tsStr;

            // Nếu đang có ca mở do auto_login (chưa xác thực FaceID) và nhân viên bấm Vào ca (hoặc auto),
            // nâng cấp trực tiếp ca đang mở thành mobile_faceid (giữ nguyên giờ check_in_time, KHÔNG checkout nhầm!)
            auto openAuto = db.queryRow(R"(
                SELECT id, check_in_time, COALESCE(source, 'auto_login') AS source
                FROM attendances
                WHERE user_id = :uid AND status = 'working' AND work_date = date('now','localtime')
                ORDER BY id DESC LIMIT 1
            )", {{":uid", std::to_string(u.id)}});
            if (!openAuto.is_null() && openAuto.contains("id") && !openAuto["id"].is_null() &&
                openAuto.value("source", std::string("auto_login")) == "auto_login" && mode != "checkout") {
                int64_t attId = openAuto["id"].get<int64_t>();
                db.execute(R"(
                    UPDATE attendances
                    SET source = 'mobile_faceid',
                        verify_mode = 'face',
                        device_name = 'Mobile FaceID HTTPS',
                        photo_path = :photo,
                        confidence = :conf,
                        note = 'Xác thực vào ca bằng FaceID điện thoại (Độ khớp ' || :pct || '%)'
                    WHERE id = :id
                )", {
                    {":photo", photoRel},
                    {":conf", sim},
                    {":pct", std::to_string(static_cast<int>(std::round(sim * 100.0)))},
                    {":id", attId}
                });
                nlohmann::json okResp = {
                    {"success", true},
                    {"action", "checkin"},
                    {"similarity", std::round(sim * 1000.0) / 10.0},
                    {"photo_path", photoRel},
                    {"message", "Đã xác nhận Vào ca bằng FaceID (giữ giờ vào " + openAuto.value("check_in_time", std::string("")) + ")!"}
                };
                res.set_content(okResp.dump(), "application/json; charset=utf-8");
                return;
            }

            nlohmann::json punchResult;
            std::string punchErr;
            int httpCode = 200;
            bool ok = Dot6Handlers::processUnifiedAttendancePunch(
                db,
                u.id,
                mode,
                "mobile_faceid",
                "face",
                0,
                "Mobile FaceID HTTPS",
                photoRel,
                extId,
                "",
                "Chấm công FaceID điện thoại (Độ khớp " + std::to_string(static_cast<int>(std::round(sim * 100.0))) + "%)",
                30,
                punchResult,
                punchErr,
                httpCode
            );

            if (!ok) {
                res.status = (httpCode >= 400 ? httpCode : 400);
                nlohmann::json errResp = {{"success", false}, {"message", punchErr.empty() ? "Không thể chấm công lúc này." : punchErr}};
                res.set_content(errResp.dump(), "application/json; charset=utf-8");
                return;
            }

            bool isCheckoutDone = (mode == "checkout") ||
                (punchResult.is_object() && (punchResult.value("action", std::string("")) == "checkout" || punchResult.value("mode", std::string("")) == "checkout"));

            if (isCheckoutDone) {
                // Nhân viên bấm Checkout hết ca -> chốt ca + hủy Push + lệnh đăng xuất phiên tài khoản
                db.execute("UPDATE users SET is_online = 0 WHERE id = :uid", {{":uid", std::to_string(u.id)}});
                db.execute("DELETE FROM staff_push_subscriptions WHERE user_id = :uid", {{":uid", std::to_string(u.id)}});
                res.headers.emplace("Set-Cookie", AuthService::formatClearCookie("pos_token"));
                res.headers.emplace("Set-Cookie", AuthService::formatClearCookie("PHPSESSID"));
                res.headers.emplace("Set-Cookie", AuthService::formatClearCookie("pos_remember"));
            }

            nlohmann::json okResp = {
                {"success", true},
                {"action", isCheckoutDone ? "checkout" : "checkin"},
                {"force_logout", isCheckoutDone},
                {"similarity", std::round(sim * 1000.0) / 10.0},
                {"photo_path", photoRel},
                {"data", punchResult},
                {"message", isCheckoutDone ? "Đã chấm công Tan ca & Chốt ca thành công! Đang đăng xuất..." : punchResult.value("message", "Chấm công FaceID thành công!")}
            };
            res.set_content(okResp.dump(), "application/json; charset=utf-8");
        });

        svr.Get("/api/mobile_faceid/profiles", [](const httplib::Request& req, httplib::Response& res) {
            auto userOpt = AuthService::instance().authenticate(req);
            if (!userOpt.has_value() || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
                res.status = 403;
                res.set_content("{\"success\":false,\"message\":\"Chỉ quản trị viên mới có quyền xem!\"}", "application/json; charset=utf-8");
                return;
            }
            auto& db = Database::instance();
            ensureSchema(db);
            auto rows = db.query(R"(
                SELECT u.id, u.username, u.fullname AS full_name, u.role,
                       CASE WHEN p.id IS NOT NULL THEN 1 ELSE 0 END AS enrolled,
                       COALESCE(p.photo_path, '') AS photo_path,
                       COALESCE(p.allow_pin_fallback, 0) AS allow_pin_fallback,
                       COALESCE(p.model_version, '') AS model_version,
                       COALESCE(p.updated_at, '') AS updated_at
                FROM users u
                LEFT JOIN staff_face_profiles p ON p.user_id = u.id
                WHERE COALESCE(u.status, 'active') = 'active'
                  AND LOWER(COALESCE(u.role, '')) != 'customer'
                ORDER BY u.id ASC
            )");
            nlohmann::json resp = {{"success", true}, {"data", rows}};
            res.set_content(resp.dump(), "application/json; charset=utf-8");
        });

        svr.Post("/api/mobile_faceid/pin_policy", [](const httplib::Request& req, httplib::Response& res) {
            auto userOpt = AuthService::instance().authenticate(req);
            if (!userOpt.has_value() || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
                res.status = 403;
                res.set_content("{\"success\":false,\"message\":\"Chỉ Admin mới có quyền thay đổi chính sách PIN!\"}", "application/json; charset=utf-8");
                return;
            }
            auto body = nlohmann::json::parse(req.body, nullptr, false);
            int64_t uid = body.is_object() ? body.value("user_id", int64_t(0)) : 0;
            int allowPin = body.is_object() ? (body.value("allow_pin_fallback", 0) ? 1 : 0) : 0;
            if (uid <= 0) {
                res.status = 400;
                res.set_content("{\"success\":false,\"message\":\"Thiếu user_id\"}", "application/json; charset=utf-8");
                return;
            }
            auto& db = Database::instance();
            ensureSchema(db);
            db.execute("UPDATE staff_face_profiles SET allow_pin_fallback = :ap WHERE user_id = :uid",
                       {{":ap", std::to_string(allowPin)}, {":uid", std::to_string(uid)}});
            res.set_content(nlohmann::json({{"success", true}, {"allow_pin_fallback", allowPin}, {"message", allowPin ? "Đã mở khóa dùng PIN tạm cho nhân viên." : "Đã bật bắt buộc FaceID cho nhân viên."}}).dump(), "application/json; charset=utf-8");
        });

        // ===== MOBILE CASHIER OVERVIEW (THU NGÂN TRÊN ĐIỆN THOẠI) =====
        svr.Get("/api/staff_mobile/cashier_overview", [](const httplib::Request& req, httplib::Response& res) {
            auto userOpt = AuthService::instance().authenticate(req);
            if (!userOpt.has_value() || (userOpt->role != "cashier" && userOpt->role != "admin" && !userOpt->is_super_admin)) {
                res.status = 403;
                res.set_content("{\"success\":false,\"message\":\"Chỉ Thu ngân hoặc Admin mới có quyền xem!\"}", "application/json; charset=utf-8");
                return;
            }
            auto& db = Database::instance();
            auto openOrders = db.query(R"(
                SELECT o.id, o.order_code, COALESCE(o.table_code, 'Mang về') AS table_code,
                       o.table_id, o.guest_count, o.subtotal, o.discount_amount, o.total_amount,
                       o.status, COALESCE(o.payment_status, 'unpaid') AS payment_status,
                       COALESCE(o.kitchen_status, 'pending') AS kitchen_status,
                       COALESCE(o.order_type, 'dine_in') AS order_type,
                       o.created_at,
                       (SELECT COUNT(*) FROM order_items oi WHERE oi.order_id = o.id AND COALESCE(oi.cancel_status,'none') NOT IN ('approved','out_of_stock')) AS item_count
                FROM orders o
                WHERE o.status IN ('pending','preparing','ready','active')
                   OR (o.status = 'completed' AND COALESCE(o.payment_status,'unpaid') != 'paid' AND date(o.created_at) = date('now','localtime'))
                ORDER BY CASE WHEN COALESCE(o.payment_status,'unpaid') != 'paid' THEN 0 ELSE 1 END, o.id DESC
                LIMIT 50
            )");
            for (auto& o : openOrders) {
                int64_t oid = o.value("id", int64_t(0));
                o["items"] = db.query(R"(
                    SELECT id, product_name, quantity, price, subtotal, COALESCE(note,'') AS note
                    FROM order_items
                    WHERE order_id = :oid AND COALESCE(cancel_status,'none') NOT IN ('approved','out_of_stock')
                    ORDER BY id ASC
                )", {{":oid", std::to_string(oid)}});
            }
            auto summary = db.queryRow(R"(
                SELECT
                    COALESCE(SUM(CASE WHEN COALESCE(payment_status,'') = 'paid' THEN total_amount ELSE 0 END), 0) AS paid_total,
                    COALESCE(SUM(CASE WHEN COALESCE(payment_status,'') = 'paid' AND payment_method = 'cash' THEN total_amount ELSE 0 END), 0) AS cash_total,
                    COALESCE(SUM(CASE WHEN COALESCE(payment_status,'') = 'paid' AND payment_method != 'cash' THEN total_amount ELSE 0 END), 0) AS transfer_total,
                    COALESCE(SUM(CASE WHEN COALESCE(payment_status,'') = 'paid' THEN 1 ELSE 0 END), 0) AS paid_count
                FROM orders
                WHERE date(created_at) = date('now','localtime') AND status != 'cancelled'
            )");
            nlohmann::json resp = {{"success", true}, {"orders", openOrders}, {"summary", summary}};
            res.set_content(resp.dump(), "application/json; charset=utf-8");
        });

        // ===== MOBILE KITCHEN 86-MENU (BẾP GẠT TẮT/MỞ HẾT MÓN 1 CHẠM) =====
        svr.Get("/api/staff_mobile/menu_availability", [](const httplib::Request& req, httplib::Response& res) {
            auto userOpt = AuthService::instance().authenticate(req);
            if (!userOpt.has_value() || (userOpt->role != "kitchen" && userOpt->role != "admin" && userOpt->role != "cashier" && !userOpt->is_super_admin)) {
                res.status = 403;
                res.set_content("{\"success\":false,\"message\":\"Không có quyền truy cập!\"}", "application/json; charset=utf-8");
                return;
            }
            auto& db = Database::instance();
            auto rows = db.query(R"(
                SELECT p.id, p.name, p.sale_price, COALESCE(p.status, 'active') AS status,
                       COALESCE(c.name, 'Khác') AS category_name
                FROM products p
                LEFT JOIN categories c ON c.id = p.category_id
                WHERE COALESCE(p.is_topping, 0) = 0
                ORDER BY COALESCE(c.sort_order, 999) ASC, p.name ASC
            )");
            res.set_content(nlohmann::json({{"success", true}, {"data", rows}}).dump(), "application/json; charset=utf-8");
        });

        svr.Post("/api/staff_mobile/toggle_soldout", [](const httplib::Request& req, httplib::Response& res) {
            auto userOpt = AuthService::instance().authenticate(req);
            if (!userOpt.has_value() || (userOpt->role != "kitchen" && userOpt->role != "admin" && userOpt->role != "cashier" && !userOpt->is_super_admin)) {
                res.status = 403;
                res.set_content("{\"success\":false,\"message\":\"Không có quyền cập nhật trạng thái món!\"}", "application/json; charset=utf-8");
                return;
            }
            auto body = nlohmann::json::parse(req.body, nullptr, false);
            int64_t pid = body.is_object() ? body.value("product_id", int64_t(0)) : 0;
            bool avail = body.is_object() ? body.value("available", true) : true;
            if (pid <= 0) {
                res.status = 400;
                res.set_content("{\"success\":false,\"message\":\"Thiếu product_id\"}", "application/json; charset=utf-8");
                return;
            }
            auto& db = Database::instance();
            std::string newSt = avail ? "active" : "out_of_stock";
            db.execute("UPDATE products SET status = :st WHERE id = :id", {{":st", newSt}, {":id", std::to_string(pid)}});
            res.set_content(nlohmann::json({{"success", true}, {"status", newSt}, {"message", avail ? "Đã mở bán lại món." : "Đã báo HẾT MÓN trên toàn hệ thống."}}).dump(), "application/json; charset=utf-8");
        });

        // Giám sát ca trực & mất kết nối > 15 phút cho Admin (duyệt lý do / chốt ca thủ công)
        svr.Get("/api/mobile_faceid/active_shifts", [](const httplib::Request& req, httplib::Response& res) {
            auto userOpt = AuthService::instance().authenticate(req);
            if (!userOpt.has_value() || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
                res.status = 403;
                res.set_content("{\"success\":false,\"message\":\"Chỉ Admin mới có quyền xem!\"}", "application/json; charset=utf-8");
                return;
            }
            auto& db = Database::instance();
            auto rows = db.query(R"(
                SELECT a.id, a.user_id, a.user_name, a.user_role, a.work_date,
                       a.check_in_time, COALESCE(a.last_heartbeat_at, a.check_in_time) AS last_signal,
                       COALESCE(a.source, 'auto_login') AS source,
                       COALESCE(a.live_status, 'working') AS live_status,
                       COALESCE(a.pending_manager_review, 0) AS pending_manager_review,
                       COALESCE(a.note, '') AS note,
                       CAST((julianday(datetime('now','localtime')) - julianday(COALESCE(a.last_heartbeat_at, a.check_in_time))) * 1440 AS INTEGER) AS offline_minutes
                FROM attendances a
                WHERE a.status = 'working'
                ORDER BY offline_minutes DESC, a.id DESC
            )");
            nlohmann::json resp = {{"success", true}, {"data", rows}};
            res.set_content(resp.dump(), "application/json; charset=utf-8");
        });

        svr.Post("/api/mobile_faceid/shift_reason", [](const httplib::Request& req, httplib::Response& res) {
            auto userOpt = AuthService::instance().authenticate(req);
            if (!userOpt.has_value() || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
                res.status = 403;
                res.set_content("{\"success\":false,\"message\":\"Chỉ Admin mới có quyền cập nhật!\"}", "application/json; charset=utf-8");
                return;
            }
            auto body = nlohmann::json::parse(req.body, nullptr, false);
            int64_t attId = body.is_object() ? body.value("attendance_id", int64_t(0)) : 0;
            std::string reasonCode = body.is_object() ? body.value("reason_code", std::string("working")) : "working";
            std::string customNote = body.is_object() ? body.value("note", std::string("")) : "";
            if (attId <= 0) {
                res.status = 400;
                res.set_content("{\"success\":false,\"message\":\"Thiếu attendance_id\"}", "application/json; charset=utf-8");
                return;
            }
            std::string label = "Đang làm việc";
            if (reasonCode == "delivering") label = "Admin xác nhận: Đang đi giao hàng";
            else if (reasonCode == "errand") label = "Admin xác nhận: Đi mua đồ cho quán";
            else if (reasonCode == "break") label = "Admin xác nhận: Nghỉ giải lao";
            if (!customNote.empty()) label += " (" + customNote + ")";

            auto& db = Database::instance();
            db.execute(R"(
                UPDATE attendances
                SET live_status = :ls,
                    pending_manager_review = 0,
                    last_heartbeat_at = datetime('now','localtime'),
                    note = :nt
                WHERE id = :id AND status = 'working'
            )", {{":ls", reasonCode}, {":nt", label}, {":id", std::to_string(attId)}});

            res.set_content(nlohmann::json({{"success", true}, {"message", "Đã cập nhật trạng thái ca: " + label}}).dump(), "application/json; charset=utf-8");
        });

        svr.Post("/api/mobile_faceid/admin_close_shift", [](const httplib::Request& req, httplib::Response& res) {
            auto userOpt = AuthService::instance().authenticate(req);
            if (!userOpt.has_value() || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
                res.status = 403;
                res.set_content("{\"success\":false,\"message\":\"Chỉ Admin mới có quyền chốt ca thủ công!\"}", "application/json; charset=utf-8");
                return;
            }
            auto body = nlohmann::json::parse(req.body, nullptr, false);
            int64_t attId = body.is_object() ? body.value("attendance_id", int64_t(0)) : 0;
            std::string reason = body.is_object() ? body.value("reason", std::string("")) : "";
            if (attId <= 0) {
                res.status = 400;
                res.set_content("{\"success\":false,\"message\":\"Thiếu attendance_id\"}", "application/json; charset=utf-8");
                return;
            }
            auto& db = Database::instance();
            auto row = db.queryRow("SELECT id, user_id, check_in_time, COALESCE(hourly_rate, 25000) AS hourly_rate FROM attendances WHERE id = :id AND status = 'working' LIMIT 1",
                                   {{":id", std::to_string(attId)}});
            if (row.is_null() || !row.contains("id") || row["id"].is_null()) {
                res.status = 404;
                res.set_content("{\"success\":false,\"message\":\"Ca làm việc không tồn tại hoặc đã chốt.\"}", "application/json; charset=utf-8");
                return;
            }
            int64_t uid = row["user_id"].get<int64_t>();
            std::string noteTxt = "Admin chốt ca thủ công (" + userOpt->username + ")";
            if (!reason.empty()) noteTxt += ": " + reason;

            db.execute(R"(
                UPDATE attendances
                SET status = 'completed',
                    check_out_time = datetime('now','localtime'),
                    work_hours = ROUND(MAX(0, (julianday(datetime('now','localtime')) - julianday(check_in_time)) * 24.0), 2),
                    regular_hours = ROUND(MAX(0, (julianday(datetime('now','localtime')) - julianday(check_in_time)) * 24.0), 2),
                    total_pay = ROUND(MAX(0, (julianday(datetime('now','localtime')) - julianday(check_in_time)) * 24.0) * COALESCE(hourly_rate, 25000), 0),
                    pending_manager_review = 0,
                    live_status = 'completed',
                    note = :nt
                WHERE id = :id
            )", {{":nt", noteTxt}, {":id", std::to_string(attId)}});
            db.execute("UPDATE users SET is_online = 0 WHERE id = :uid", {{":uid", std::to_string(uid)}});

            res.set_content("{\"success\":true,\"message\":\"Đã chốt ca thủ công và ngắt trạng thái trực tuyến của nhân viên.\"}", "application/json; charset=utf-8");
        });

        svr.Delete("/api/mobile_faceid/profiles", [](const httplib::Request& req, httplib::Response& res) {
            auto userOpt = AuthService::instance().authenticate(req);
            if (!userOpt.has_value() || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
                res.status = 403;
                res.set_content("{\"success\":false,\"message\":\"Chỉ quản trị viên mới có quyền xóa mẫu khuôn mặt!\"}", "application/json; charset=utf-8");
                return;
            }
            std::string uid = req.has_param("user_id") ? req.get_param_value("user_id") : "";
            if (uid.empty()) {
                res.status = 400;
                res.set_content("{\"success\":false,\"message\":\"Thiếu user_id\"}", "application/json; charset=utf-8");
                return;
            }
            auto& db = Database::instance();
            ensureSchema(db);
            db.execute("DELETE FROM staff_face_profiles WHERE user_id = :uid", {{":uid", uid}});
            res.set_content("{\"success\":true,\"message\":\"Đã xóa mẫu khuôn mặt FaceID.\"}", "application/json; charset=utf-8");
        });

        // 4. Mobile Staff Real-time Bell Alerts & Push Subscription
        svr.Get("/api/staff_mobile/vapid_key", [](const httplib::Request&, httplib::Response& res) {
            auto& db = Database::instance();
            std::string pub = getOrCreateVapidPublicKey(db);
            nlohmann::json resp = {{"success", !pub.empty()}, {"publicKey", pub}};
            res.set_content(resp.dump(), "application/json; charset=utf-8");
        });

        svr.Post("/api/staff_mobile/push_unsubscribe", [](const httplib::Request& req, httplib::Response& res) {
            auto userOpt = AuthService::instance().authenticate(req);
            if (!userOpt.has_value()) {
                res.status = 401;
                res.set_content("{\"success\":false}", "application/json");
                return;
            }
            auto body = nlohmann::json::parse(req.body, nullptr, false);
            std::string ep = body.is_object() ? body.value("endpoint", "") : "";
            auto& db = Database::instance();
            ensureSchema(db);
            if (!ep.empty()) {
                db.execute("DELETE FROM staff_push_subscriptions WHERE endpoint = :ep", {{":ep", ep}});
            } else {
                db.execute("DELETE FROM staff_push_subscriptions WHERE user_id = :uid", {{":uid", std::to_string(userOpt->id)}});
            }
            res.set_content("{\"success\":true}", "application/json");
        });

        svr.Post("/api/staff_mobile/push_test", [](const httplib::Request& req, httplib::Response& res) {
            auto userOpt = AuthService::instance().authenticate(req);
            if (!userOpt.has_value()) {
                res.status = 401;
                res.set_content("{\"success\":false}", "application/json");
                return;
            }
            dispatchWebPushToWorkingStaffAsync(
                "🔔 CyberNexus Phục Vụ",
                "Thông báo đẩy Apple iOS từ Bếp đã kết nối thành công!",
                "/staff",
                userOpt->id
            );
            res.set_content("{\"success\":true,\"message\":\"Đã gửi tín hiệu Web Push tới điện thoại của bạn!\"}", "application/json; charset=utf-8");
        });

        svr.Get("/api/staff_mobile/alerts", [](const httplib::Request& req, httplib::Response& res) {
            auto userOpt = AuthService::instance().authenticate(req);
            if (!userOpt.has_value()) {
                res.status = 401;
                res.set_content("{\"success\":false,\"force_logout\":true,\"message\":\"Chưa đăng nhập!\"}", "application/json; charset=utf-8");
                return;
            }
            auto& db = Database::instance();
            // Nếu nhân viên (không phải Admin) đã Tan ca hoặc bị Admin Chốt ca hộ -> buộc đăng xuất ngay, ngừng mọi thông báo bếp!
            if (userOpt->role != "admin" && !userOpt->is_super_admin) {
                auto activeShift = db.queryRow("SELECT id FROM attendances WHERE user_id = :uid AND status = 'working' LIMIT 1",
                                               {{":uid", std::to_string(userOpt->id)}});
                if (activeShift.is_null() || !activeShift.contains("id") || activeShift["id"].is_null()) {
                    db.execute("DELETE FROM staff_push_subscriptions WHERE user_id = :uid", {{":uid", std::to_string(userOpt->id)}});
                    res.headers.emplace("Set-Cookie", AuthService::formatClearCookie("pos_token"));
                    res.headers.emplace("Set-Cookie", AuthService::formatClearCookie("PHPSESSID"));
                    res.headers.emplace("Set-Cookie", AuthService::formatClearCookie("pos_remember"));
                    res.status = 401;
                    res.set_content("{\"success\":false,\"force_logout\":true,\"message\":\"Ca làm việc đã kết thúc — tự động đăng xuất.\"}", "application/json; charset=utf-8");
                    return;
                }
            }
            nlohmann::json alerts = nlohmann::json::array();
            try {
                // Ready kitchen orders OR orders with at least 1 ready item (waiter needs to serve)
                auto readyRows = db.query(R"(
                    SELECT o.id AS order_id, o.order_code, COALESCE(o.table_code, 'Bàn') AS table_code,
                           o.kitchen_status, COALESCE(o.kitchen_ready_at, o.created_at, '') AS updated_at,
                           COALESCE((
                               SELECT GROUP_CONCAT(oi.quantity || 'x ' || oi.product_name, ', ')
                               FROM order_items oi
                               WHERE oi.order_id = o.id
                                 AND COALESCE(oi.item_status, '') = 'ready'
                                 AND COALESCE(oi.cancel_status, 'none') NOT IN ('approved', 'out_of_stock')
                           ), '') AS ready_items_text,
                           COALESCE((
                               SELECT COUNT(*)
                               FROM order_items oi
                               WHERE oi.order_id = o.id
                                 AND COALESCE(oi.item_status, '') = 'ready'
                                 AND COALESCE(oi.cancel_status, 'none') NOT IN ('approved', 'out_of_stock')
                           ), 0) AS ready_item_count
                    FROM orders o
                    WHERE o.status IN ('pending','preparing','ready','active')
                      AND (
                          o.kitchen_status = 'ready'
                          OR EXISTS (
                              SELECT 1 FROM order_items oi
                              WHERE oi.order_id = o.id
                                AND COALESCE(oi.item_status, '') = 'ready'
                                AND COALESCE(oi.cancel_status, 'none') NOT IN ('approved', 'out_of_stock')
                          )
                      )
                    ORDER BY o.id DESC LIMIT 20
                )");
                for (const auto& r : readyRows) {
                    std::string tbl = r.value("table_code", std::string(""));
                    std::string ocode = r.value("order_code", std::string(""));
                    std::string upd = r.value("updated_at", std::string(""));
                    std::string ks = r.value("kitchen_status", std::string(""));
                    std::string readyTxt = r.value("ready_items_text", std::string(""));
                    int readyCnt = r.value("ready_item_count", 0);
                    int64_t oid = r.value("order_id", int64_t(0));
                    std::string alertId = (ks == "ready")
                        ? ("ready_" + std::to_string(oid))
                        : ("ready_" + std::to_string(oid) + "_n" + std::to_string(readyCnt));
                    std::string bodyTxt = readyTxt.empty()
                        ? ("Đơn " + ocode + " đã sẵn sàng bưng ra.")
                        : ("Xong: " + readyTxt);
                    alerts.push_back(nlohmann::json({
                        {"id", alertId},
                        {"order_id", oid},
                        {"order_code", ocode},
                        {"type", "kitchen_ready"},
                        {"title", "🔔 " + tbl + " có món xong"},
                        {"body", bodyTxt},
                        {"table_code", tbl},
                        {"time", upd}
                    }));
                }
            } catch (...) {}

            nlohmann::json resp = {
                {"success", true},
                {"count", alerts.size()},
                {"alerts", alerts},
                {"server_time", std::time(nullptr)}
            };
            res.set_content(resp.dump(), "application/json; charset=utf-8");
        });

        svr.Post("/api/staff_mobile/push_subscribe", [](const httplib::Request& req, httplib::Response& res) {
            auto userOpt = AuthService::instance().authenticate(req);
            if (!userOpt.has_value()) {
                res.status = 401;
                res.set_content("{\"success\":false}", "application/json");
                return;
            }
            auto body = nlohmann::json::parse(req.body, nullptr, false);
            std::string ep = body.is_object() ? body.value("endpoint", "") : "";
            if (ep.empty()) {
                res.status = 400;
                res.set_content("{\"success\":false,\"message\":\"Thiếu endpoint\"}", "application/json");
                return;
            }
            auto& db = Database::instance();
            ensureSchema(db);
            db.execute(R"(
                INSERT INTO staff_push_subscriptions (user_id, endpoint, p256dh, auth_key, user_agent, updated_at)
                VALUES (:uid, :ep, :p256, :auth, :ua, datetime('now','localtime'))
                ON CONFLICT(endpoint) DO UPDATE SET
                    user_id = excluded.user_id,
                    p256dh = excluded.p256dh,
                    auth_key = excluded.auth_key,
                    updated_at = datetime('now','localtime')
            )", {
                {":uid", std::to_string(userOpt->id)},
                {":ep", ep},
                {":p256", body.value("p256dh", "")},
                {":auth", body.value("auth", "")},
                {":ua", req.get_header_value("User-Agent")}
            });
            res.set_content("{\"success\":true}", "application/json");
        });

        svr.Get("/api/staff/devices", [](const httplib::Request& req, httplib::Response& res) {
            auto userOpt = AuthService::instance().authenticate(req);
            if (!userOpt.has_value() || (userOpt->role != "admin" && userOpt->role != "manager" && !userOpt->is_super_admin)) {
                res.status = 403;
                res.set_content("{\"success\":false,\"message\":\"Chỉ Quản lý mới có quyền xem thiết bị nhân viên.\"}", "application/json; charset=utf-8");
                return;
            }
            auto& db = Database::instance();
            ensureSchema(db);
            auto rows = db.query(R"(
                SELECT d.id, d.user_id, d.device_uuid, COALESCE(d.device_label,'') AS device_label,
                       COALESCE(d.status,'trusted') AS status, COALESCE(d.last_ip,'') AS last_ip,
                       COALESCE(d.last_seen_at,'') AS last_seen_at, COALESCE(d.created_at,'') AS created_at,
                       COALESCE(u.fullname, u.username, '') AS fullname, COALESCE(u.role, '') AS role
                FROM staff_devices d
                LEFT JOIN users u ON u.id = d.user_id
                ORDER BY CASE d.status WHEN 'pending' THEN 0 WHEN 'trusted' THEN 1 ELSE 2 END, d.last_seen_at DESC
            )");
            res.set_content(nlohmann::json({{"success", true}, {"data", rows}}).dump(), "application/json; charset=utf-8");
        });

        svr.Post("/api/staff/devices/action", [](const httplib::Request& req, httplib::Response& res) {
            auto userOpt = AuthService::instance().authenticate(req);
            if (!userOpt.has_value() || (userOpt->role != "admin" && userOpt->role != "manager" && !userOpt->is_super_admin)) {
                res.status = 403;
                res.set_content("{\"success\":false,\"message\":\"Không có quyền thao tác thiết bị.\"}", "application/json; charset=utf-8");
                return;
            }
            auto body = nlohmann::json::parse(req.body, nullptr, false);
            int64_t devId = body.is_object() ? body.value("id", int64_t(0)) : 0;
            std::string act = body.is_object() ? body.value("action", std::string("")) : "";
            if (devId <= 0 || (act != "approve" && act != "revoke" && act != "delete")) {
                res.status = 400;
                res.set_content("{\"success\":false,\"message\":\"Tham số không hợp lệ\"}", "application/json; charset=utf-8");
                return;
            }
            auto& db = Database::instance();
            ensureSchema(db);
            if (act == "delete") {
                db.execute("DELETE FROM staff_devices WHERE id = :id", {{":id", std::to_string(devId)}});
            } else {
                std::string newSt = (act == "approve") ? "trusted" : "revoked";
                db.execute("UPDATE staff_devices SET status = :st WHERE id = :id", {{":st", newSt}, {":id", std::to_string(devId)}});
            }
            res.set_content("{\"success\":true}", "application/json; charset=utf-8");
        });
    }
};

} // namespace SaleApp::Backend
