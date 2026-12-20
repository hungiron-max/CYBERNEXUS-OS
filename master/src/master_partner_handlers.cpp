#include "master_handler_ctx.hpp"
#include "master_tunnel.h"
#include "ConfigManager.hpp"
#include "pos_bcrypt.h"
#include "rate_limiter.hpp"
#include "pin_vault.hpp"
#include "license.hpp"
#include <algorithm>
#include <chrono>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>
#include <vector>

namespace SaleApp::Backend::MasterDetail {

namespace fs = std::filesystem;
inline void sendJson(httplib::Response& res, const json& data, int statusCode = 200) {
    MasterHandlers::sendJson(res, data, statusCode);
}
static auto& parseBody = MasterHandlers::parseBody;
static auto& getAction = MasterHandlers::getAction;
inline int64_t getInt(const json& j, const std::string& key, int64_t def = 0) {
    return MasterHandlers::getInt(j, key, def);
}
inline std::string getString(const json& j, const std::string& key, const std::string& def = "") {
    return MasterHandlers::getString(j, key, def);
}

void registerMasterPartnerRoutes(httplib::Server& svr) {
    auto resolvePartnerTokenFromDb = [](Database& db, const std::string& tok) -> json {
        if (tok.empty()) return json();
        {
            std::lock_guard<std::mutex> lk(g_partnerSessionMtx);
            auto it = g_partnerSessions.find(tok);
            if (it != g_partnerSessions.end()) return it->second;
        }
        try {
            ensurePartnerSessionTable(db);
            auto row = db.queryRow("SELECT user_json FROM partner_sessions WHERE token = :t LIMIT 1", {{":t", tok}});
            if (!row.is_null() && row.contains("user_json")) {
                json u = json::parse(row.value("user_json", "{}"), nullptr, false);
                if (u.is_object() && u.value("reseller_id", int64_t(0)) > 0) {
                    std::lock_guard<std::mutex> lk(g_partnerSessionMtx);
                    g_partnerSessions[tok] = u;
                    return u;
                }
            }
        } catch (...) {}
        return json();
    };

    svr.Get("/api/partner/auth", [resolvePartnerTokenFromDb](const httplib::Request& req, httplib::Response& res) {
        auto& db = Database::instance();
        ensurePartnerSchemaColumns(db);
        std::string action = req.has_param("action") ? req.get_param_value("action") : "check";
        if (action == "check" || action == "session_check") {
            json pu = getPartnerSessionUser(req);
            if ((!pu.is_object() || pu.value("role", "") != "reseller") && req.has_param("token")) {
                pu = resolvePartnerTokenFromDb(db, req.get_param_value("token"));
            }
            if (pu.is_object() && pu.value("role", "") == "reseller") {
                sendJson(res, {{"success", true}, {"authenticated", true}, {"user", pu}});
            } else {
                std::string kickedMsg = consumePartnerKickedReason(req);
                if (!kickedMsg.empty()) {
                    res.set_header("Set-Cookie", "cn_partner_token=; Path=/; Max-Age=0; HttpOnly; SameSite=Lax");
                    sendJson(res, {{"success", false}, {"authenticated", false}, {"kicked", true}, {"code", "SESSION_KICKED"}, {"message", kickedMsg}}, 401);
                } else {
                    sendJson(res, {{"success", false}, {"authenticated", false}}, 401);
                }
            }
            return;
        }
        sendJson(res, {{"success", false}, {"message", "Action không hợp lệ"}}, 400);
    });

    svr.Post("/api/partner/auth", [resolvePartnerTokenFromDb](const httplib::Request& req, httplib::Response& res) {
        auto& db = Database::instance();
        ensurePartnerSchemaColumns(db);
        json body = parseBody(req);
        std::string action = req.has_param("action") ? req.get_param_value("action") : getString(body, "action", "login");
        if (action == "check" || action == "session_check") {
            json pu = getPartnerSessionUser(req);
            if ((!pu.is_object() || pu.value("role", "") != "reseller") && body.is_object()) {
                pu = resolvePartnerTokenFromDb(db, getString(body, "token"));
            }
            if (pu.is_object() && pu.value("role", "") == "reseller") {
                sendJson(res, {{"success", true}, {"authenticated", true}, {"user", pu}});
            } else {
                std::string kickedMsg = consumePartnerKickedReason(req);
                if (!kickedMsg.empty()) {
                    res.set_header("Set-Cookie", "cn_partner_token=; Path=/; Max-Age=0; HttpOnly; SameSite=Lax");
                    sendJson(res, {{"success", false}, {"authenticated", false}, {"kicked", true}, {"code", "SESSION_KICKED"}, {"message", kickedMsg}}, 401);
                } else {
                    sendJson(res, {{"success", false}, {"authenticated", false}}, 401);
                }
            }
            return;
        }
        if (action == "logout") {
            std::string tok = extractPartnerToken(req);
            if (!tok.empty()) {
                {
                    std::lock_guard<std::mutex> lk(g_partnerSessionMtx);
                    g_partnerSessions.erase(tok);
                }
                try {
                    ensurePartnerSessionTable(db);
                    db.execute("DELETE FROM partner_sessions WHERE token = :t", {{":t", tok}});
                } catch (...) {}
            }
            res.set_header("Set-Cookie", "cn_partner_token=; Path=/; Max-Age=0; HttpOnly; SameSite=Lax");
            sendJson(res, {{"success", true}, {"message", "Đã đăng xuất Partner Portal!"}});
            return;
        }
        if (action == "login") {
            std::string user = getString(body, "username");
            std::string pass = getString(body, "password");
            if (user.empty() || pass.empty()) {
                sendJson(res, {{"success", false}, {"message", "Vui lòng nhập tên đăng nhập và mật khẩu!"}}, 400);
                return;
            }
            std::string clientIp = req.get_header_value("X-Forwarded-For");
            if (clientIp.empty()) clientIp = req.remote_addr;
            if (clientIp.empty()) clientIp = "127.0.0.1";
            std::string lowerU = user;
            std::transform(lowerU.begin(), lowerU.end(), lowerU.begin(), ::tolower);
            std::string rlKey = clientIp + ":" + lowerU;
            int retryAfter = 0;
            if (SaleApp::Security::RateLimiter::instance().isLocked("partner_auth", rlKey, retryAfter)) {
                sendJson(res, {
                    {"success", false},
                    {"code", "AUTH_RATE_LIMITED"},
                    {"retry_after", retryAfter},
                    {"message", "Tài khoản tạm khóa do nhập sai quá 5 lần. Vui lòng thử lại sau " + std::to_string(retryAfter) + " giây."}
                }, 429);
                return;
            }
            auto staffRow = db.queryRow("SELECT * FROM saas_staff_users WHERE LOWER(username) = LOWER(:u) AND status = 'active' LIMIT 1", {{":u", user}});
            if (!staffRow.is_null()) {
                std::string storedPass = getString(staffRow, "password_hash");
                bool valid = !storedPass.empty() && ((pass == storedPass) || (pos_bcrypt_checkpw(pass.c_str(), storedPass.c_str()) == 0));
                if (valid) {
                    std::string sRole = normalizeSaRole(getString(staffRow, "role", ""));
                    if (sRole != "reseller") {
                        sendJson(res, {{"success", false}, {"message", "Tên đăng nhập hoặc mật khẩu không chính xác!"}}, 401);
                        return;
                    }
                    int64_t rId = getInt(staffRow, "reseller_id", 0);
                    auto rRow = db.queryRow("SELECT id, reseller_code, company_name, status FROM saas_resellers WHERE id = :id LIMIT 1", {{":id", rId}});
                    if (rRow.is_null() || getString(rRow, "status", "") != "active") {
                        sendJson(res, {{"success", false}, {"message", "Hồ sơ đại lý đã tạm ngưng hoạt động!"}}, 403);
                        return;
                    }
                    SaleApp::Security::RateLimiter::instance().clearFailures("partner_auth", rlKey);
                    int64_t sId = getInt(staffRow, "id", 0);
                    int totpEnabled = static_cast<int>(getInt(staffRow, "totp_enabled", 0));
                    std::string totpSecret = getString(staffRow, "totp_secret", "");
                    if (totpEnabled == 1 && !totpSecret.empty()) {
                        std::string totpCode = getString(body, "totp_code");
                        if (totpCode.empty()) {
                            sendJson(res, {{"success", true}, {"requires_2fa", true}, {"message", "Vui lòng nhập mã 6 số từ Microsoft Authenticator!"}});
                            return;
                        }
                        if (!verifyTotpOrRecovery(db, sId, totpSecret, getString(staffRow, "totp_recovery_codes", "[]"), totpCode)) {
                            SaleApp::Security::RateLimiter::instance().recordFailure("partner_auth", rlKey, 5, 300, 300);
                            sendJson(res, {{"success", false}, {"requires_2fa", true}, {"message", "Mã 2FA không đúng hoặc đã hết hạn!"}}, 401);
                            return;
                        }
                    }
                    std::string sUser = getString(staffRow, "username", user);
                    std::string sFull = getString(staffRow, "fullname", rRow.value("company_name", sUser));
                    db.execute("UPDATE saas_staff_users SET last_login_at = datetime('now') WHERE id = :id", {{":id", sId}});
                    recordAuditLog(db, sId, sUser, "reseller", "PARTNER_LOGIN", rRow.value("reseller_code", ""),
                        "Đăng nhập thành công vào Partner Portal (" + sUser + ")", "{}", req.remote_addr);

                    std::string realIp = getRealClientIp(req);
                    std::string deviceId = getString(body, "device_id");
                    if (deviceId.empty()) deviceId = req.get_header_value("X-Device-Id");
                    std::string token = "cn_partner_sess_" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
                    res.set_header("Set-Cookie", "cn_partner_token=" + token + "; Path=/; Max-Age=2592000; HttpOnly; SameSite=Lax");
                    json userObj = {
                        {"id", sId},
                        {"reseller_id", rId},
                        {"reseller_code", rRow.value("reseller_code", "")},
                        {"company_name", rRow.value("company_name", "")},
                        {"username", sUser},
                        {"fullname", sFull},
                        {"login_ip", realIp},
                        {"device_id", deviceId},
                        {"role", "reseller"}
                    };
                    std::vector<std::string> kickedIps;
                    ensurePartnerSessionTable(db);
                    try {
                        auto oldRows = db.query(
                            "SELECT token, login_ip, COALESCE(device_id, '') AS device_id FROM partner_sessions WHERE reseller_id = :rid ORDER BY last_seen_at DESC, created_at DESC",
                            {{":rid", rId}}
                        );
                        bool sameDevice = false;
                        if (!deviceId.empty()) {
                            for (const auto& row : oldRows) {
                                if (row.value("device_id", "") == deviceId) {
                                    sameDevice = true;
                                    break;
                                }
                            }
                        }
                        if (sameDevice) {
                            // Same device re-authenticating: refresh only its own old token(s), never kick
                            for (const auto& row : oldRows) {
                                if (row.value("device_id", "") == deviceId) {
                                    std::string oldTok = row.value("token", "");
                                    if (!oldTok.empty()) {
                                        db.execute("DELETE FROM partner_sessions WHERE token = :t", {{":t", oldTok}});
                                        std::lock_guard<std::mutex> lk(g_partnerSessionMtx);
                                        g_partnerSessions.erase(oldTok);
                                    }
                                }
                            }
                        } else if (!oldRows.empty()) {
                            // Different device logging in: kick the immediately preceding session(s)
                            for (const auto& row : oldRows) {
                                std::string oldTok = row.value("token", "");
                                std::string prevIp = row.value("login_ip", "");
                                if (!prevIp.empty()) kickedIps.push_back(prevIp);
                                if (!oldTok.empty()) {
                                    db.execute("DELETE FROM partner_sessions WHERE token = :t", {{":t", oldTok}});
                                    std::lock_guard<std::mutex> lk(g_partnerSessionMtx);
                                    g_partnerKickedReasons[oldTok] =
                                        "Tài khoản đã đăng nhập trên thiết bị khác (IP " + realIp + "). Phiên trước đó đã tự động đăng xuất!";
                                    if (g_partnerKickedReasons.size() > 500) g_partnerKickedReasons.clear();
                                    g_partnerSessions.erase(oldTok);
                                }
                            }
                        }
                        db.execute(
                            "INSERT OR REPLACE INTO partner_sessions (token, reseller_id, staff_id, user_json, login_ip, device_id, created_at, last_seen_at) "
                            "VALUES (:t, :rid, :sid, :uj, :ip, :did, datetime('now','localtime'), datetime('now','localtime'))",
                            {{":t", token}, {":rid", rId}, {":sid", sId}, {":uj", userObj.dump()}, {":ip", realIp}, {":did", deviceId}}
                        );
                    } catch (...) {}
                    {
                        std::lock_guard<std::mutex> lk(g_partnerSessionMtx);
                        g_partnerSessions[token] = userObj;
                    }
                    if (!kickedIps.empty()) {
                        recordAuditLog(db, sId, sUser, "reseller", "PARTNER_SESSION_KICKED", rRow.value("reseller_code", ""),
                            "Đăng nhập mới từ IP " + realIp + " đã tự động đăng xuất phiên cũ (" + kickedIps.front() + ")", "{}", realIp);
                    }
                    updateResellerPresence(db, rId, realIp);
                    sendJson(res, {{"success", true}, {"message", "Đăng nhập Partner Portal thành công!"}, {"token", token}, {"user", userObj}, {"kicked_previous", !kickedIps.empty()}});
                    return;
                }
            }
            SaleApp::Security::RateLimiter::instance().recordFailure("partner_auth", rlKey, 5, 300, 300);
            sendJson(res, {{"success", false}, {"message", "Tên đăng nhập hoặc mật khẩu không chính xác!"}}, 401);
            return;
        }
        if (action == "forgot_password_2fa") {
            std::string user = getString(body, "username");
            std::string totpCode = getString(body, "totp_code");
            std::string newPass = getString(body, "new_password");
            std::string rlKey = req.remote_addr + ":fg:" + user;
            int retrySec = 0;
            if (!SaleApp::Security::RateLimiter::instance().allow("partner_forgot_2fa", rlKey, 5, 300, retrySec)) {
                sendJson(res, {{"success", false}, {"message", "Bạn thử sai quá nhiều lần! Vui lòng đợi " + std::to_string(std::max(1, retrySec)) + " giây."}}, 429);
                return;
            }
            if (user.empty() || totpCode.empty() || newPass.size() < 6) {
                sendJson(res, {{"success", false}, {"message", "Vui lòng nhập tài khoản, mã 2FA và mật khẩu mới (tối thiểu 6 ký tự)!"}}, 400);
                return;
            }
            auto staffRow = db.queryRow("SELECT * FROM saas_staff_users WHERE LOWER(username) = LOWER(:u) AND status = 'active' LIMIT 1", {{":u", user}});
            if (staffRow.is_null() || normalizeSaRole(getString(staffRow, "role", "")) != "reseller") {
                SaleApp::Security::RateLimiter::instance().recordFailure("partner_forgot_2fa", rlKey, 5, 300, 300);
                sendJson(res, {{"success", false}, {"message", "Thông tin tài khoản hoặc mã 2FA không hợp lệ!"}}, 401);
                return;
            }
            int64_t rId = getInt(staffRow, "reseller_id", 0);
            auto rRow = db.queryRow("SELECT id, reseller_code, status FROM saas_resellers WHERE id = :id LIMIT 1", {{":id", rId}});
            if (rRow.is_null() || getString(rRow, "status", "") != "active") {
                sendJson(res, {{"success", false}, {"message", "Hồ sơ đại lý đã tạm ngưng hoạt động!"}}, 403);
                return;
            }
            int64_t sId = getInt(staffRow, "id", 0);
            int totpEnabled = static_cast<int>(getInt(staffRow, "totp_enabled", 0));
            std::string totpSecret = getString(staffRow, "totp_secret", "");
            if (totpEnabled != 1 || totpSecret.empty()) {
                sendJson(res, {{"success", false}, {"message", "Tài khoản chưa bật 2FA. Vui lòng liên hệ quản trị viên để cấp lại mật khẩu!"}}, 400);
                return;
            }
            if (!verifyTotpOrRecovery(db, sId, totpSecret, getString(staffRow, "totp_recovery_codes", "[]"), totpCode)) {
                SaleApp::Security::RateLimiter::instance().recordFailure("partner_forgot_2fa", rlKey, 5, 300, 300);
                sendJson(res, {{"success", false}, {"message", "Mã 2FA không đúng hoặc đã hết hạn!"}}, 401);
                return;
            }
            SaleApp::Security::RateLimiter::instance().clearFailures("partner_forgot_2fa", rlKey);
            std::string hashed = hashSaBcrypt(newPass);
            db.execute("UPDATE saas_staff_users SET password_hash = :ph WHERE id = :id", {{":ph", hashed}, {":id", sId}});
            std::string sUser = getString(staffRow, "username", user);
            recordAuditLog(db, sId, sUser, "reseller", "PARTNER_FORGOT_PW_2FA", rRow.value("reseller_code", ""),
                "Đại lý tự đặt lại mật khẩu qua 2FA (" + sUser + ")", "{}", req.remote_addr);
            pushResellerToVps(db, rId);
            sendJson(res, {{"success", true}, {"message", "Đặt lại mật khẩu thành công! Vui lòng đăng nhập với mật khẩu mới."}});
            return;
        }
        sendJson(res, {{"success", false}, {"message", "Action không hợp lệ"}}, 400);
    });

    auto handlePartnerPortal = [](const httplib::Request& req, httplib::Response& res) {
        auto& db = Database::instance();
        ensurePartnerSchemaColumns(db);
        json pu = getPartnerSessionUser(req);
        if (pu.is_null() || !pu.is_object() || pu.value("role", "") != "reseller") {
            std::string kickedMsg = consumePartnerKickedReason(req);
            if (!kickedMsg.empty()) {
                res.set_header("Set-Cookie", "cn_partner_token=; Path=/; Max-Age=0; HttpOnly; SameSite=Lax");
                sendJson(res, {{"success", false}, {"kicked", true}, {"code", "SESSION_KICKED"}, {"message", kickedMsg}}, 401);
            } else {
                sendJson(res, {{"success", false}, {"message", "Phiên đăng nhập Partner Portal đã hết hạn!"}}, 401);
            }
            return;
        }
        int64_t sessRid = pu.value("reseller_id", int64_t(0));
        if (sessRid <= 0) {
            sendJson(res, {{"success", false}, {"message", "Tài khoản chưa liên kết mã đại lý!"}}, 403);
            return;
        }
        json body = parseBody(req);
        std::string action = getAction(req, body);
        if (handle2faAction(db, pu.value("id", int64_t(0)), pu.value("username", ""), action, body, res)) {
            return;
        }

        auto getVal = [&](const std::string& key, const std::string& def = "") -> std::string {
            if (req.has_param(key)) return req.get_param_value(key);
            if (body.is_object() && body.contains(key) && !body[key].is_null()) {
                if (body[key].is_string()) return body[key].get<std::string>();
                if (body[key].is_number()) return std::to_string(body[key].get<int64_t>());
                return body[key].dump();
            }
            return def;
        };
        auto getValInt = [&](const std::string& key, int64_t def = 0) -> int64_t {
            if (req.has_param(key)) { try { return std::stoll(req.get_param_value(key)); } catch (...) {} }
            if (body.is_object() && body.contains(key) && !body[key].is_null()) {
                if (body[key].is_number()) return body[key].get<int64_t>();
                if (body[key].is_string()) { try { return std::stoll(body[key].get<std::string>()); } catch (...) {} }
            }
            return def;
        };

        if (action == "get_profile") {
            auto rRow = db.queryRow(R"(
                SELECT r.id, r.reseller_code, r.company_name, r.tier, r.discount_percent, r.wallet_balance, r.contact_name, r.phone, r.email, r.city, r.status,
                       COALESCE(r.allow_haas_quote, 0) as allow_haas_quote,
                       COALESCE(r.allow_theme_studio, 0) as allow_theme_studio,
                       (SELECT COUNT(*) FROM saas_tenants t WHERE t.reseller_id = r.id AND t.subscription_status != 'deleted') as total_tenants,
                       (SELECT COALESCE(SUM(l.amount), 0) FROM saas_reseller_wallet_logs l WHERE l.reseller_id = r.id AND l.trans_type IN ('license_deduct','module_unlock','renew_license')) as total_spent
                FROM saas_resellers r WHERE r.id = :rid LIMIT 1
            )", {{":rid", sessRid}});
            if (rRow.is_null()) { sendJson(res, {{"success", false}, {"message", "Không tìm thấy hồ sơ đại lý"}}, 404); return; }
            sendJson(res, {{"success", true}, {"profile", rRow}});
            return;
        }

        if (action == "get_wallet_logs") {
            json logs = db.query("SELECT * FROM saas_reseller_wallet_logs WHERE reseller_id = :rid ORDER BY id DESC LIMIT 150", {{":rid", sessRid}});
            sendJson(res, {{"success", true}, {"data", logs}});
            return;
        }

        if (action == "get_plans") {
            json plans = db.query("SELECT * FROM saas_plans ORDER BY sort_order ASC, id ASC");
            for (auto& p : plans) {
                json mods = json::array();
                try { mods = json::parse(p.value("default_modules", "[]")); } catch (...) {}
                p["modules"] = mods;
                p["module_count"] = mods.is_array() ? mods.size() : 0;
            }
            sendJson(res, {{"success", true}, {"data", plans}});
            return;
        }

        if (action == "get_module_catalog") {
            json arr = json::array();
            for (const auto& m : LicenseService::instance().getCatalog()) {
                double pm = (m.price_month > 0) ? m.price_month : (m.required ? 0.0 : 99000.0);
                arr.push_back({
                    {"code", m.code}, {"name", m.name}, {"desc", m.desc},
                    {"category", m.category}, {"required", m.required}, {"addon", m.addon},
                    {"price_month", pm}, {"price_year", pm * 10.0}
                });
            }
            sendJson(res, {{"success", true}, {"data", arr}});
            return;
        }

        if (action == "heartbeat") {
            updateResellerPresence(db, sessRid, getRealClientIp(req));
            try {
                ensurePartnerSessionTable(db);
                db.execute("UPDATE partner_sessions SET last_seen_at = datetime('now','localtime') WHERE token = :t",
                           {{":t", extractPartnerToken(req)}});
            } catch (...) {}
            sendJson(res, {{"success", true}});
            return;
        }

        if (action == "push_subscribe") {
            std::string ep = getVal("endpoint");
            std::string p256 = getVal("p256dh");
            std::string pauth = getVal("auth");
            std::string dev = getVal("device_label", "Mobile/Browser");
            if (ep.rfind("https://", 0) != 0 || p256.empty() || pauth.empty()) {
                sendJson(res, {{"success", false}, {"message", "Push subscription không hợp lệ!"}}, 400);
                return;
            }
            ensurePartnerPushTable(db);
            db.execute(
                "INSERT INTO partner_push_subs (reseller_id, staff_id, endpoint, p256dh, auth, device_label) "
                "VALUES (:rid, :sid, :ep, :p, :a, :dv) "
                "ON CONFLICT(endpoint) DO UPDATE SET reseller_id = excluded.reseller_id, staff_id = excluded.staff_id, "
                "p256dh = excluded.p256dh, auth = excluded.auth, device_label = excluded.device_label",
                {{":rid", sessRid}, {":sid", pu.value("id", int64_t(0))}, {":ep", ep}, {":p", p256}, {":a", pauth}, {":dv", dev}}
            );
            sendJson(res, {{"success", true}, {"message", "Đã bật thông báo đẩy trên thiết bị này!"}});
            return;
        }

        if (action == "push_unsubscribe") {
            std::string ep = getVal("endpoint");
            ensurePartnerPushTable(db);
            if (!ep.empty()) {
                db.execute("DELETE FROM partner_push_subs WHERE endpoint = :ep AND reseller_id = :rid", {{":ep", ep}, {":rid", sessRid}});
            }
            sendJson(res, {{"success", true}});
            return;
        }

        if (action == "get_tenants") {
            updateResellerPresence(db, sessRid, getRealClientIp(req));
            std::string kw = getVal("kw", "");
            std::string sql = R"(
                SELECT id, tenant_code, store_name, owner_name, phone, email, address,
                       plan_id, plan_name, billing_cycle, subscription_status, start_date, expire_date,
                       workflow_stage, enabled_modules, license_key, machine_id, machine_name,
                       COALESCE(package_download_url,'') as package_download_url,
                       COALESCE(package_sha256,'') as package_sha256,
                       COALESCE(legal_package_url,'') as legal_package_url,
                       COALESCE(legal_package_sha256,'') as legal_package_sha256,
                       last_check_at, created_at, updated_at,
                       CAST((julianday(expire_date) - julianday('now')) AS INTEGER) as days_left
                FROM saas_tenants
                WHERE reseller_id = :rid AND subscription_status != 'deleted'
            )";
            std::vector<std::pair<std::string, json>> params = {{":rid", sessRid}};
            if (!kw.empty()) {
                sql += " AND (store_name LIKE :kw OR tenant_code LIKE :kw OR phone LIKE :kw)";
                params.push_back({":kw", "%" + kw + "%"});
            }
            sql += " ORDER BY id DESC";
            json rows = db.query(sql, params);
            for (auto& t : rows) {
                int cnt = 0;
                json em = json::array();
                try { em = json::parse(t.value("enabled_modules", "[]")); if (em.is_array()) cnt = em.size(); } catch (...) {}
                t["enabled_modules_list"] = em;
                t["active_module_count"] = cnt;
                t["has_release_package"] = !t.value("package_download_url", "").empty();
                std::string tcVal = t.value("tenant_code", "");
                t["has_legal_package"] = !t.value("legal_package_url", "").empty() ||
                    (!tcVal.empty() && fs::exists(SaleApp::Config::AppConfig::instance().getBaseDir() / "packages" / tcVal / "legal" / ("Ho_So_Phap_Ly_" + tcVal + ".zip")));
                int64_t tid = getInt(t, "id", 0);
                t["is_tunnel_online"] = StoreTunnelManager::instance().isStoreOnline(tid);
                t["last_ping_latency_ms"] = StoreTunnelManager::instance().getLastLatencyMs(tid);
            }
            sendJson(res, {{"success", true}, {"data", rows}});
            return;
        }

        if (req.method == "POST" && action == "issue_license") {
            std::string storeName = getVal("store_name");
            std::string ownerName = getVal("owner_name");
            if (ownerName.empty()) ownerName = "Chủ Quán";
            std::string ownerPhone = getVal("owner_phone");
            std::string ownerEmail = getVal("owner_email");
            std::string storeAddress = getVal("store_address");
            int64_t planId = getValInt("plan_id", 0);
            std::string planCode = getVal("plan_code", "");
            std::string period = getVal("period", "1y");
            if (storeName.empty() || ownerPhone.empty()) {
                sendJson(res, {{"success", false}, {"message", "Vui lòng nhập Tên quán và SĐT chủ quán!"}}, 400);
                return;
            }
            auto rRow = db.queryRow("SELECT * FROM saas_resellers WHERE id = :id AND status = 'active'", {{":id", sessRid}});
            if (rRow.is_null()) { sendJson(res, {{"success", false}, {"message", "Đại lý không hoạt động!"}}, 403); return; }
            double curBal = rRow.contains("wallet_balance") && rRow["wallet_balance"].is_number() ? rRow["wallet_balance"].get<double>() : 0.0;
            double discount = rRow.contains("discount_percent") && rRow["discount_percent"].is_number() ? rRow["discount_percent"].get<double>() : 25.0;

            json pRow = (planId > 0)
                ? db.queryRow("SELECT id, plan_code, name, price_month, price_year, default_modules FROM saas_plans WHERE id = :pid LIMIT 1", {{":pid", planId}})
                : db.queryRow("SELECT id, plan_code, name, price_month, price_year, default_modules FROM saas_plans WHERE LOWER(plan_code) = LOWER(:pc) OR LOWER(name) = LOWER(:pc) LIMIT 1", {{":pc", planCode}});
            if (pRow.is_null()) pRow = db.queryRow("SELECT id, plan_code, name, price_month, price_year, default_modules FROM saas_plans ORDER BY sort_order ASC, id ASC LIMIT 1");

            if (period == "lifetime") {
                sendJson(res, {{"success", false}, {"message", "Gói Trọn Đời đã ngừng áp dụng. Vui lòng chọn 1 tháng, 3 tháng, 6 tháng hoặc 1 năm!"}}, 400);
                return;
            }
            int64_t realPlanId = !pRow.is_null() ? getInt(pRow, "id", 1) : 1;
            auto pr = resolveResellerPeriodPricing(period, pRow, true);
            period = pr.period;
            double msrp = pr.msrp;
            double actualPrice = (msrp * (100.0 - discount)) / 100.0;
            if (curBal < actualPrice) {
                sendJson(res, {{"success", false}, {"message", "Số dư ví không đủ (" + std::to_string(static_cast<int64_t>(curBal)) + "đ < " + std::to_string(static_cast<int64_t>(actualPrice)) + "đ)!"}}, 400);
                return;
            }
            time_t tExp = time(nullptr) + (pr.days * 86400);
            char b[32]; strftime(b, sizeof(b), "%Y-%m-%d", localtime(&tExp));
            std::string expireDate = b;
            static constexpr char kAlnumChars[] = "0123456789ABCDEFGHJKLMNPQRSTUVWXYZ";
            std::string newKey = generateRandomLicenseKey("CBNX", kAlnumChars, sizeof(kAlnumChars) - 1);
            std::string rCode = getString(rRow, "reseller_code", "");
            std::string chainPrefix = getVal("chain_prefix", "");
            std::transform(chainPrefix.begin(), chainPrefix.end(), chainPrefix.begin(), [](unsigned char c) { return (char)std::toupper(c); });
            std::string tCode;
            if (!chainPrefix.empty()) {
                if (!isTwoUpperLetters(chainPrefix)) {
                    sendJson(res, {{"success", false}, {"message", "Mã chuỗi AA phải gồm đúng 2 chữ cái IN HOA (A-Z)!"}}, 400);
                    return;
                }
                tCode = nextTwoDigitCode(db, "saas_tenants", "tenant_code", "DL" + chainPrefix + "-");
            } else {
                tCode = nextTwoDigitCode(db, "saas_tenants", "tenant_code", normalizeResellerCode2Digit(rCode) + "-");
            }
            if (tCode.empty()) {
                sendJson(res, {{"success", false}, {"message", "Đã hết dải số 01-99 cho đại lý/chuỗi này!"}}, 400);
                return;
            }
            std::string compName = getString(rRow, "company_name", "");
            std::string planName = !pRow.is_null() ? pRow.value("name", "Gói Tiêu Chuẩn") : "Gói Tiêu Chuẩn";
            std::string emods = !pRow.is_null() ? pRow.value("default_modules", "[]") : "[]";
            try {
                json emArr = json::parse(emods);
                if (emArr.is_array()) {
                    json filtered = json::array();
                    for (const auto& m : emArr) {
                        if (m.is_string() && m.get<std::string>() == "cloud_sync_backup") continue;
                        filtered.push_back(m);
                    }
                    emods = filtered.dump();
                }
            } catch (...) {}
            std::string cycle = pr.cycle;
            double newBal = curBal - actualPrice;

            db.beginTransaction();
            db.execute("UPDATE saas_resellers SET wallet_balance = :nb WHERE id = :id", {{":nb", newBal}, {":id", sessRid}});
            db.execute("INSERT INTO saas_reseller_wallet_logs (reseller_id, reseller_code, trans_type, amount, balance_before, balance_after, license_key, store_name, note, created_by) VALUES (:rid, :rc, 'license_deduct', :am, :bb, :ba, :lk, :sn, :nt, :cb)",
                {{":rid", sessRid}, {":rc", rCode}, {":am", actualPrice}, {":bb", curBal}, {":ba", newBal}, {":lk", newKey}, {":sn", storeName}, {":nt", "Cấp bản quyền " + planName + " (" + period + ") cho quán " + storeName}, {":cb", compName}});
            int64_t newTid = db.execute(
                "INSERT INTO saas_tenants (tenant_code, store_name, owner_name, phone, email, address, plan_id, plan_name, billing_cycle, subscription_status, start_date, expire_date, workflow_stage, payment_confirmed, payment_confirmed_by, payment_confirmed_at, approval_status, enabled_modules, license_key, note, logo_path, reseller_id, price_charged, created_at, updated_at) "
                "VALUES (:tc, :sn, :on, :ph, :em, :ad, :pid, :pn, :cy, 'active', date('now'), :ed, 'pending_package', 1, :pcb, datetime('now'), 'approved', :emods, :lk, :nt, '', :rid, :pcost, datetime('now'), datetime('now'))",
                {{":tc", tCode}, {":sn", storeName}, {":on", ownerName}, {":ph", ownerPhone}, {":em", ownerEmail}, {":ad", storeAddress}, {":pid", realPlanId}, {":pn", planName}, {":cy", cycle}, {":ed", expireDate}, {":pcb", compName + " (" + rCode + ")"}, {":emods", emods}, {":lk", newKey}, {":nt", "Đại lý " + compName + " (" + rCode + ") cấp bản quyền"}, {":rid", sessRid}, {":pcost", actualPrice}});
            recordAuditLog(db, 0, compName, "reseller", "ISSUE_LICENSE", tCode, "Đại lý cấp bản quyền " + newKey + " cho quán " + storeName, "{}", req.remote_addr);
            db.commit();
            autoProvisionMysqlForTenant(db, newTid, tCode, "");
            {
                json notifyBody = {
                    {"tenant_code", tCode},
                    {"store_name", storeName},
                    {"owner_name", ownerName},
                    {"owner_phone", ownerPhone},
                    {"plan_name", planName},
                    {"period", period},
                    {"reseller_code", rCode},
                    {"reseller_name", compName}
                };
                std::string payloadStr = notifyBody.dump();
                std::thread([payloadStr, tCode]() {
                    std::error_code ec;
                    fs::path tmpF = fs::temp_directory_path() / ("cn_cs_ps_" + tCode + ".json");
                    {
                        std::ofstream ofs(tmpF, std::ios::binary | std::ios::trunc);
                        ofs << payloadStr;
                    }
                    std::string resp;
                    std::string cmd = "curl -sS -m 8 -X POST -H \"Content-Type: application/json\" "
                                      "-H \"X-CS-Notify-Secret: CnPartnerNotify#2026!Secret\" "
                                      "--data-binary \"@" + tmpF.string() + "\" "
                                      "\"https://cybernexus.cloud/api/cs/internal/partner-store\"";
                    runCurlPipe(cmd, resp);
                    fs::remove(tmpF, ec);
                }).detach();
            }
            sendJson(res, {{"success", true}, {"message", "Đã cấp bản quyền thành công cho quán " + storeName + "!"}, {"tenant_id", newTid}, {"tenant_code", tCode}, {"license_key", newKey}, {"expire_date", expireDate}, {"price_charged", actualPrice}, {"wallet_balance", newBal}});
            return;
        }

        if (req.method == "POST" && action == "unlock_modules") {
            int64_t tid = getValInt("tenant_id", 0);
            if (tid <= 0 || !body.contains("modules") || !body["modules"].is_array() || body["modules"].empty()) {
                sendJson(res, {{"success", false}, {"message", "Vui lòng chọn ít nhất 1 module cần mở!"}}, 400);
                return;
            }
            auto tenant = db.queryRow("SELECT * FROM saas_tenants WHERE id = :id AND reseller_id = :rid LIMIT 1", {{":id", tid}, {":rid", sessRid}});
            if (tenant.is_null()) { sendJson(res, {{"success", false}, {"message", "Không tìm thấy cửa hàng thuộc đại lý!"}}, 404); return; }
            auto rRow = db.queryRow("SELECT * FROM saas_resellers WHERE id = :id AND status = 'active'", {{":id", sessRid}});
            if (rRow.is_null()) { sendJson(res, {{"success", false}, {"message", "Đại lý không hoạt động!"}}, 403); return; }

            json curMods = json::array();
            try { curMods = json::parse(tenant.value("enabled_modules", "[]")); } catch (...) {}
            if (!curMods.is_array()) curMods = json::array();
            std::unordered_set<std::string> modSet;
            for (const auto& m : curMods) if (m.is_string()) modSet.insert(m.get<std::string>());

            std::string bCycle = tenant.value("billing_cycle", "yearly");
            double cycleMult = 10.0;
            if (bCycle == "monthly" || bCycle == "1m" || bCycle == "trial" || bCycle == "14d") cycleMult = 1.0;
            else if (bCycle == "quarterly" || bCycle == "3m") cycleMult = 3.0;
            else if (bCycle == "semiannual" || bCycle == "6m") cycleMult = 6.0;

            const auto& catalog = LicenseService::instance().getCatalog();
            std::vector<std::string> newlyAdded;
            double totalMsrp = 0.0;
            for (const auto& reqM : body["modules"]) {
                if (!reqM.is_string()) continue;
                std::string mc = reqM.get<std::string>();
                if (mc == "cloud_sync_backup") {
                    sendJson(res, {{"success", false}, {"message", "Module Sao Lưu Đám Mây (cloud_sync_backup) chỉ duy nhất SuperAdmin mới có quyền mở!"}}, 403);
                    return;
                }
                if (modSet.count(mc)) continue;
                for (const auto& cm : catalog) {
                    if (cm.code == mc) {
                        double pm = (cm.price_month > 0) ? cm.price_month : (cm.required ? 0.0 : 99000.0);
                        totalMsrp += pm * cycleMult;
                        newlyAdded.push_back(mc);
                        modSet.insert(mc);
                        break;
                    }
                }
            }
            if (newlyAdded.empty()) { sendJson(res, {{"success", false}, {"message", "Các module chọn đã được bật sẵn hoặc không hợp lệ!"}}, 400); return; }
            double curBal = rRow.contains("wallet_balance") && rRow["wallet_balance"].is_number() ? rRow["wallet_balance"].get<double>() : 0.0;
            double discount = rRow.contains("discount_percent") && rRow["discount_percent"].is_number() ? rRow["discount_percent"].get<double>() : 25.0;
            double actualPrice = (totalMsrp * (100.0 - discount)) / 100.0;
            if (curBal < actualPrice) {
                sendJson(res, {{"success", false}, {"message", "Số dư ví không đủ để mở module (" + std::to_string(static_cast<int64_t>(curBal)) + "đ < " + std::to_string(static_cast<int64_t>(actualPrice)) + "đ)!"}}, 400);
                return;
            }
            json merged = json::array();
            for (const auto& s : modSet) merged.push_back(s);
            double newBal = curBal - actualPrice;
            std::string rCode = rRow.value("reseller_code", "");
            std::string compName = rRow.value("company_name", "");
            std::string tCode = tenant.value("tenant_code", "");
            std::string storeName = tenant.value("store_name", "");

            db.beginTransaction();
            db.execute("UPDATE saas_resellers SET wallet_balance = :nb WHERE id = :id", {{":nb", newBal}, {":id", sessRid}});
            db.execute("INSERT INTO saas_reseller_wallet_logs (reseller_id, reseller_code, trans_type, amount, balance_before, balance_after, license_key, store_name, note, created_by) VALUES (:rid, :rc, 'module_unlock', :am, :bb, :ba, :lk, :sn, :nt, :cb)",
                {{":rid", sessRid}, {":rc", rCode}, {":am", actualPrice}, {":bb", curBal}, {":ba", newBal}, {":lk", tenant.value("license_key", "")}, {":sn", storeName}, {":nt", "Mở " + std::to_string(newlyAdded.size()) + " module cho quán " + tCode}, {":cb", compName}});
            db.execute("UPDATE saas_tenants SET enabled_modules = :em, policy_rev = COALESCE(policy_rev,1)+1, updated_at = datetime('now') WHERE id = :id",
                {{":em", merged.dump()}, {":id", tid}});
            recordAuditLog(db, 0, compName, "reseller", "UNLOCK_MODULES", tCode, "Mở " + std::to_string(newlyAdded.size()) + " module cho quán " + storeName + " (Trừ ví: " + std::to_string(static_cast<int64_t>(actualPrice)) + "đ)", "{}", req.remote_addr);
            db.commit();
            pushTenantPolicyToVps(db, tid);
            sendJson(res, {{"success", true}, {"message", "Đã mở thêm " + std::to_string(newlyAdded.size()) + " module cho quán " + storeName + "!"}, {"wallet_balance", newBal}, {"price_charged", actualPrice}});
            return;
        }

        if (req.method == "POST" && action == "renew_license") {
            int64_t tid = getValInt("tenant_id", 0);
            std::string period = getVal("period", "1y");
            auto tenant = db.queryRow("SELECT * FROM saas_tenants WHERE id = :id AND reseller_id = :rid LIMIT 1", {{":id", tid}, {":rid", sessRid}});
            if (tenant.is_null()) { sendJson(res, {{"success", false}, {"message", "Không tìm thấy cửa hàng thuộc đại lý!"}}, 404); return; }
            auto rRow = db.queryRow("SELECT * FROM saas_resellers WHERE id = :id AND status = 'active'", {{":id", sessRid}});
            if (rRow.is_null()) { sendJson(res, {{"success", false}, {"message", "Đại lý không hoạt động!"}}, 403); return; }

            if (period == "lifetime") {
                sendJson(res, {{"success", false}, {"message", "Gói Trọn Đời đã ngừng áp dụng. Vui lòng chọn 1 tháng, 3 tháng, 6 tháng hoặc 1 năm!"}}, 400);
                return;
            }
            int64_t planId = getInt(tenant, "plan_id", 1);
            int64_t reqPlanId = getValInt("plan_id", 0);
            auto pRow = db.queryRow("SELECT id, plan_code, name, price_month, price_year FROM saas_plans WHERE id = :pid LIMIT 1", {{":pid", planId}});
            bool upgradedFromTrial = false;
            if (isTrialPlanRow(pRow)) {
                json officialPlan;
                if (reqPlanId > 0) {
                    officialPlan = db.queryRow("SELECT id, plan_code, name, price_month, price_year FROM saas_plans WHERE id = :pid LIMIT 1", {{":pid", reqPlanId}});
                    if (officialPlan.is_null() || isTrialPlanRow(officialPlan)) {
                        sendJson(res, {{"success", false}, {"message", "Gói Trial không được gia hạn trực tiếp. Vui lòng chọn gói chính thức!"}}, 400);
                        return;
                    }
                } else {
                    officialPlan = db.queryRow("SELECT id, plan_code, name, price_month, price_year FROM saas_plans WHERE LOWER(plan_code) NOT LIKE '%trial%' AND LOWER(name) NOT LIKE '%trial%' AND LOWER(name) NOT LIKE '%trải nghiệm%' ORDER BY sort_order ASC, id ASC LIMIT 1");
                }
                if (!officialPlan.is_null()) {
                    pRow = officialPlan;
                    planId = getInt(officialPlan, "id", planId);
                    upgradedFromTrial = true;
                }
            }
            auto pr = resolveResellerPeriodPricing(period, pRow, false);
            period = pr.period;
            double msrp = pr.msrp;
            double curBal = rRow.contains("wallet_balance") && rRow["wallet_balance"].is_number() ? rRow["wallet_balance"].get<double>() : 0.0;
            double discount = rRow.contains("discount_percent") && rRow["discount_percent"].is_number() ? rRow["discount_percent"].get<double>() : 25.0;
            double actualPrice = (msrp * (100.0 - discount)) / 100.0;
            if (curBal < actualPrice) {
                sendJson(res, {{"success", false}, {"message", "Số dư ví không đủ để gia hạn!"}}, 400);
                return;
            }
            std::string newExpireSql = "date(CASE WHEN date(expire_date) > date('now') THEN expire_date ELSE date('now') END, '+" + std::to_string(pr.days) + " days')";
            double newBal = curBal - actualPrice;
            std::string rCode = rRow.value("reseller_code", "");
            std::string compName = rRow.value("company_name", "");
            std::string tCode = tenant.value("tenant_code", "");
            std::string storeName = tenant.value("store_name", "");
            std::string newPlanName = !pRow.is_null() ? pRow.value("name", tenant.value("plan_name", "")) : tenant.value("plan_name", "");

            db.beginTransaction();
            db.execute("UPDATE saas_resellers SET wallet_balance = :nb WHERE id = :id", {{":nb", newBal}, {":id", sessRid}});
            db.execute("INSERT INTO saas_reseller_wallet_logs (reseller_id, reseller_code, trans_type, amount, balance_before, balance_after, license_key, store_name, note, created_by) VALUES (:rid, :rc, 'renew_license', :am, :bb, :ba, :lk, :sn, :nt, :cb)",
                {{":rid", sessRid}, {":rc", rCode}, {":am", actualPrice}, {":bb", curBal}, {":ba", newBal}, {":lk", tenant.value("license_key", "")}, {":sn", storeName}, {":nt", (upgradedFromTrial ? "Nâng cấp từ Trial lên " + newPlanName + " & gia hạn " : "Gia hạn ") + period + " cho quán " + tCode}, {":cb", compName}});
            db.execute("UPDATE saas_tenants SET plan_id = :pid, plan_name = :pn, billing_cycle = :cy, subscription_status = 'active', expire_date = " + newExpireSql + ", policy_rev = COALESCE(policy_rev,1)+1, updated_at = datetime('now') WHERE id = :id",
                {{":pid", planId}, {":pn", newPlanName}, {":cy", pr.cycle}, {":id", tid}});
            recordAuditLog(db, 0, compName, "reseller", "RENEW_LICENSE", tCode, "Gia hạn gói (" + period + ") cho quán " + storeName, "{}", req.remote_addr);
            db.commit();
            auto upd = db.queryRow("SELECT expire_date FROM saas_tenants WHERE id = :id", {{":id", tid}});
            pushTenantPolicyToVps(db, tid);
            sendJson(res, {{"success", true}, {"message", "Gia hạn thành công cho quán " + storeName + "!"}, {"expire_date", upd.value("expire_date", "")}, {"wallet_balance", newBal}, {"price_charged", actualPrice}});
            return;
        }

        if (req.method == "POST" && action == "reissue_key") {
            int64_t tid = getValInt("tenant_id", 0);
            auto tenant = db.queryRow("SELECT id, tenant_code, store_name FROM saas_tenants WHERE id = :id AND reseller_id = :rid LIMIT 1", {{":id", tid}, {":rid", sessRid}});
            if (tenant.is_null()) { sendJson(res, {{"success", false}, {"message", "Không tìm thấy cửa hàng thuộc đại lý!"}}, 404); return; }
            static constexpr char kAlnumChars[] = "0123456789ABCDEFGHJKLMNPQRSTUVWXYZ";
            std::string newKey = generateRandomLicenseKey("CBNX", kAlnumChars, sizeof(kAlnumChars) - 1);
            std::string tCode = tenant.value("tenant_code", "");
            std::string storeName = tenant.value("store_name", "");
            db.execute("UPDATE saas_tenants SET license_key = :lk, machine_id = '', machine_name = '', machine_reset_pending = 1, policy_rev = COALESCE(policy_rev,1)+1, updated_at = datetime('now') WHERE id = :id",
                {{":lk", newKey}, {":id", tid}});
            recordAuditLog(db, 0, pu.value("company_name", "Reseller"), "reseller", "REISSUE_KEY", tCode, "Tái cấp License Key mới cho quán " + storeName, "{}", req.remote_addr);
            pushTenantPolicyToVps(db, tid);
            sendJson(res, {{"success", true}, {"message", "Đã tái cấp License Key mới & mở khóa máy cho quán " + storeName + "!"}, {"license_key", newKey}});
            return;
        }

        if (req.method == "POST" && action == "reset_hardware_lock") {
            int64_t tid = getValInt("tenant_id", 0);
            auto tenant = db.queryRow("SELECT id, tenant_code, store_name FROM saas_tenants WHERE id = :id AND reseller_id = :rid LIMIT 1", {{":id", tid}, {":rid", sessRid}});
            if (tenant.is_null()) { sendJson(res, {{"success", false}, {"message", "Không tìm thấy cửa hàng thuộc đại lý!"}}, 404); return; }
            db.execute("UPDATE saas_tenants SET machine_id = '', machine_name = '', machine_reset_pending = 1, updated_at = datetime('now') WHERE id = :id", {{":id", tid}});
            recordAuditLog(db, 0, pu.value("company_name", "Reseller"), "reseller", "RESET_HW_LOCK", tenant.value("tenant_code", ""), "Đại lý mở khóa phần cứng cho quán " + tenant.value("store_name", ""), "{}", req.remote_addr);
            sendJson(res, {{"success", true}, {"message", "Đã mở khóa phần cứng thành công! Quán có thể kích hoạt lại trên máy mới."}});
            return;
        }

        if (req.method == "POST" && action == "change_password") {
            int64_t staffId = pu.value("id", int64_t(0));
            std::string curPass = getVal("current_password");
            std::string newPass = getVal("new_password");
            std::string totpCode = getVal("totp_code");
            if (curPass.empty() || newPass.size() < 8) {
                sendJson(res, {{"success", false}, {"message", "Mật khẩu mới phải có ít nhất 8 ký tự!"}}, 400);
                return;
            }
            auto sRow = db.queryRow("SELECT id, username, password_hash, COALESCE(totp_enabled,0) AS en, COALESCE(totp_secret,'') AS sec, COALESCE(totp_recovery_codes,'[]') AS rec FROM saas_staff_users WHERE id = :id LIMIT 1", {{":id", staffId}});
            if (sRow.is_null()) { sendJson(res, {{"success", false}, {"message", "Không tìm thấy tài khoản!"}}, 404); return; }
            std::string stored = getString(sRow, "password_hash", "");
            bool okCur = !stored.empty() && ((curPass == stored) || (pos_bcrypt_checkpw(curPass.c_str(), stored.c_str()) == 0));
            if (!okCur) {
                sendJson(res, {{"success", false}, {"message", "Mật khẩu hiện tại không đúng!"}}, 401);
                return;
            }
            if (getInt(sRow, "en", 0) == 1 && !getString(sRow, "sec", "").empty()) {
                if (!verifyTotpOrRecovery(db, staffId, getString(sRow, "sec", ""), getString(sRow, "rec", "[]"), totpCode)) {
                    sendJson(res, {{"success", false}, {"requires_2fa", true}, {"message", "Vui lòng nhập đúng mã 2FA (Microsoft Authenticator)!"}}, 401);
                    return;
                }
            }
            std::string hashed = AuthService::hashPassword(newPass);
            db.execute("UPDATE saas_staff_users SET password_hash = :ph WHERE id = :id", {{":ph", hashed}, {":id", staffId}});
            recordAuditLog(db, staffId, pu.value("username", ""), "reseller", "PARTNER_CHANGE_PASSWORD", pu.value("reseller_code", ""), "Đại lý tự đổi mật khẩu đăng nhập", "{}", req.remote_addr);
            sendJson(res, {{"success", true}, {"message", "Đã đổi mật khẩu thành công!"}});
            return;
        }

        if (req.method == "POST" && action == "reset_owner_pin") {
            int64_t tid = getValInt("tenant_id", 0);
            auto tenant = db.queryRow("SELECT id, tenant_code, store_name FROM saas_tenants WHERE id = :id AND reseller_id = :rid LIMIT 1", {{":id", tid}, {":rid", sessRid}});
            if (tenant.is_null()) { sendJson(res, {{"success", false}, {"message", "Không tìm thấy cửa hàng thuộc đại lý!"}}, 404); return; }
            static constexpr char kPinDigits[] = "0123456789";
            std::string newPin6 = generateRandomLicenseKey("", kPinDigits, 10);
            if (newPin6.size() > 6) newPin6 = newPin6.substr(0, 6);
            while (newPin6.size() < 6) newPin6 += "0";
            std::string pinSha = AuthService::sha256(newPin6);
            db.execute("UPDATE saas_tenants SET default_pin_sha256 = :sha, updated_at = datetime('now') WHERE id = :id", {{":sha", pinSha}, {":id", tid}});
            recordAuditLog(db, 0, pu.value("company_name", "Reseller"), "reseller", "RESET_OWNER_PIN", tenant.value("tenant_code", ""), "Đại lý reset PIN 6 số chủ quán", "{}", req.remote_addr);
            sendJson(res, {{"success", true}, {"message", "Đã cấp lại mã PIN 6 số mới thành công!"}, {"new_pin", newPin6}});
            return;
        }

        // THEME-PARTNER-47: Partner Theme Studio (strict allow_theme_studio + reseller ownership guard)
        if (action == "get_tenant_theme" || action == "save_tenant_theme") {
            auto permRow = db.queryRow("SELECT COALESCE(allow_theme_studio, 0) AS allow_ts, company_name FROM saas_resellers WHERE id = :rid LIMIT 1", {{":rid", sessRid}});
            if (permRow.is_null() || getInt(permRow, "allow_ts", 0) != 1) {
                sendJson(res, {{"success", false}, {"message", "Đại lý chưa được SuperAdmin cấp quyền sử dụng Theme Studio!"}}, 403);
                return;
            }
            int64_t tid = getValInt("tenant_id", 0);
            std::string tc = getString(body, "tenant_code", "");
            if (tc.empty() && req.has_param("tenant_code")) tc = req.get_param_value("tenant_code");
            json tenant;
            if (tid > 0) {
                tenant = db.queryRow("SELECT id, reseller_id, tenant_code, store_name, COALESCE(theme_json,'') AS theme_json FROM saas_tenants WHERE id = :id AND subscription_status != 'deleted' LIMIT 1", {{":id", tid}});
            } else if (!tc.empty()) {
                tenant = db.queryRow("SELECT id, reseller_id, tenant_code, store_name, COALESCE(theme_json,'') AS theme_json FROM saas_tenants WHERE tenant_code = :tc AND subscription_status != 'deleted' LIMIT 1", {{":tc", tc}});
            } else {
                sendJson(res, {{"success", false}, {"message", "Thiếu mã quán hoặc ID quán!"}}, 400);
                return;
            }
            if (tenant.is_null()) { sendJson(res, {{"success", false}, {"message", "Không tìm thấy cửa hàng!"}}, 404); return; }
            if (getInt(tenant, "reseller_id", 0) != sessRid) {
                sendJson(res, {{"success", false}, {"message", "Bạn không có quyền chỉnh sửa giao diện của quán thuộc đại lý khác!"}}, 403);
                return;
            }
            int64_t targetTid = getInt(tenant, "id", 0);
            std::string targetTc = getString(tenant, "tenant_code", "");
            std::string storeName = getString(tenant, "store_name", targetTc);
            if (action == "get_tenant_theme") {
                sendJson(res, {{"success", true}, {"tenant_id", targetTid}, {"tenant_code", targetTc}, {"store_name", storeName}, {"theme_json", getString(tenant, "theme_json", "")}});
                return;
            }
            if (req.method != "POST") { sendJson(res, {{"success", false}, {"message", "Method not allowed"}}, 405); return; }
            bool isReset = body.contains("reset") && body["reset"].is_boolean() && body["reset"].get<bool>();
            std::string tj = (!isReset && body.contains("theme_json"))
                ? (body["theme_json"].is_string() ? body["theme_json"].get<std::string>() : body["theme_json"].dump())
                : "";
            if (!isReset && tj.empty()) { sendJson(res, {{"success", false}, {"message", "Thiếu dữ liệu theme_json!"}}, 400); return; }
            db.execute("UPDATE saas_tenants SET theme_json = :tj WHERE id = :id", {{":tj", tj}, {":id", targetTid}});
            bool pushed = StoreTunnelManager::instance().enqueueCommand(targetTid, "SYNC_THEME", {{"theme_json", tj}}, true);
            recordAuditLog(db, 0, getString(permRow, "company_name", "Reseller"), "reseller", "SYNC_THEME", targetTc,
                (isReset ? "Đại lý khôi phục giao diện mặc định cho " : "Đại lý cập nhật giao diện Theme cho ") + storeName, "{}", req.remote_addr);
            sendJson(res, {
                {"success", true},
                {"online_delivered", pushed},
                {"message", isReset
                    ? (pushed ? ("Đã khôi phục mặc định và đẩy xuống quán " + storeName + "!") : ("Đã khôi phục mặc định cho " + storeName + "."))
                    : (pushed ? ("Đã áp dụng & đẩy giao diện xuống quán " + storeName + "!") : ("Đã lưu giao diện cho " + storeName + " (tự đồng bộ khi quán Online)."))}
            });
            return;
        }

        sendJson(res, {{"success", false}, {"message", "Action không được hỗ trợ trên Partner Portal"}}, 400);
    };
    svr.Get("/api/partner/portal", handlePartnerPortal);
    svr.Post("/api/partner/portal", handlePartnerPortal);


    svr.Get("/api/partner/plans_catalog", [](const httplib::Request& req, httplib::Response& res) {
        json su = getSaSessionUser(req);
        json pu = getPartnerSessionUser(req);
        if ((!su.is_object() || su.value("id", int64_t(0)) <= 0) &&
            (!pu.is_object() || pu.value("reseller_id", int64_t(0)) <= 0)) {
            sendJson(res, {{"success", false}, {"message", "Unauthorized"}}, 401);
            return;
        }
        auto& db = Database::instance();
        auto plans = db.query("SELECT id, plan_code, name, price_month, price_year, description FROM saas_plans WHERE is_active = 1 ORDER BY sort_order ASC, id ASC");
        sendJson(res, {{"success", true}, {"plans", plans}});
    });

    // CMS-PUB-31: Public Posters & Guides content (STRICTLY NO PRICES)
    svr.Get("/api/public/content", [](const httplib::Request& req, httplib::Response& res) {
        auto& db = Database::instance();
        ensurePartnerSchemaColumns(db);
        json out = json::object();
        try {
            auto rows = db.query("SELECT block_key, title, payload_json, updated_at FROM saas_cms_blocks ORDER BY block_key ASC");
            for (const auto& r : rows) {
                std::string k = r.value("block_key", "");
                if (k.empty()) continue;
                json payload = json::parse(r.value("payload_json", "{}"), nullptr, false);
                if (!payload.is_object()) payload = json::object();
                out[k] = {
                    {"title", r.value("title", "")},
                    {"payload", payload},
                    {"updated_at", r.value("updated_at", "")}
                };
            }
        } catch (...) {}
        sendJson(res, {{"success", true}, {"blocks", out}});
    });

}

} // namespace SaleApp::Backend::MasterDetail
