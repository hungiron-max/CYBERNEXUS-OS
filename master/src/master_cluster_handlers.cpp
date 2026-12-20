#include "master_handler_ctx.hpp"
#include "master_cluster.hpp"
#include "master_tunnel.h"
#include "ConfigManager.hpp"
#include "gemini_client.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <vector>

namespace SaleApp::Backend::MasterDetail {

namespace fs = std::filesystem;
inline void sendJson(httplib::Response& res, const json& data, int statusCode = 200) {
    MasterHandlers::sendJson(res, data, statusCode);
}
static auto& parseBody = MasterHandlers::parseBody;
inline int64_t getInt(const json& j, const std::string& key, int64_t def = 0) {
    return MasterHandlers::getInt(j, key, def);
}
inline std::string getString(const json& j, const std::string& key, const std::string& def = "") {
    return MasterHandlers::getString(j, key, def);
}

void registerMasterClusterRoutes(httplib::Server& svr, const std::function<bool(const httplib::Request&)>& isClusterSa) {
    svr.Post("/api/cluster/trigger_store_backup", [isClusterSa](const httplib::Request& req, httplib::Response& res) {
        if (!MasterCluster::verifySignedHeaders(req, "/api/cluster/trigger_store_backup") && !isClusterSa(req)) {
            sendJson(res, {{"success", false}, {"message", "Cluster ECDSA auth failed"}}, 403);
            return;
        }
        json body = parseBody(req);
        std::string tCode = body.value("tenant_code", "");
        if (tCode.empty()) { sendJson(res, {{"success", false}, {"message", "Thiếu tenant_code"}}, 400); return; }
        auto& db = Database::instance();
        auto row = db.queryRow("SELECT id, tenant_code FROM saas_tenants WHERE LOWER(tenant_code) = LOWER(:tc) LIMIT 1", {{":tc", tCode}});
        if (row.is_null()) { sendJson(res, {{"success", false}, {"message", "Không tìm thấy quán " + tCode + " trên Master này"}}, 404); return; }
        int64_t tid = row.value("id", int64_t(0));
        std::string codeLower = tCode;
        std::transform(codeLower.begin(), codeLower.end(), codeLower.begin(), [](unsigned char c) { return (char)std::tolower(c); });
        StoreTunnelManager::instance().enqueueCommand(tid, "SYNC_DB_BACKUP", {{"schema", "cn_store_" + codeLower}}, true);
        sendJson(res, {{"success", true}, {"tenant_id", tid}, {"tenant_code", tCode}, {"message", "Đã đẩy lệnh SYNC_DB_BACKUP xuống quán " + tCode}});
    });

    // Cluster MySQL Relay 2 (on Local Master): provision schema/user on local MySQL when requested by VPS
    svr.Post("/api/cluster/provision_store_mysql", [isClusterSa](const httplib::Request& req, httplib::Response& res) {
        if (!MasterCluster::verifySignedHeaders(req, "/api/cluster/provision_store_mysql") && !isClusterSa(req)) {
            sendJson(res, {{"success", false}, {"message", "Cluster ECDSA auth failed"}}, 403);
            return;
        }
        json body = parseBody(req);
        std::string tCode = body.value("tenant_code", "");
        std::string storePass = body.value("store_pass", "123456");
        if (tCode.empty()) { sendJson(res, {{"success", false}, {"message", "Thiếu tenant_code"}}, 400); return; }
        auto& db = Database::instance();
        std::string host, port, user, pass;
        loadMysqlCfgStatic(db, host, port, user, pass);
        std::string codeLower = tCode;
        std::transform(codeLower.begin(), codeLower.end(), codeLower.begin(), [](unsigned char c) { return (char)std::tolower(c); });
        std::string schemaName = "cn_store_" + codeLower;
        json prov = runMysqlWorkerStatic({"provision", "--host", host, "--port", port, "--user", user, "--password", pass, "--schema", schemaName, "--store-user", codeLower, "--store-pass", storePass});
        if (prov.value("success", false)) {
            db.execute("UPDATE saas_tenants SET mysql_backup_enabled = 1, mysql_schema = :sc, mysql_user = :su WHERE LOWER(tenant_code) = LOWER(:tc)",
                {{":sc", prov.value("schema", schemaName)}, {":su", prov.value("mysql_user", codeLower + "@localhost")}, {":tc", tCode}});
        }
        sendJson(res, prov, prov.value("success", false) ? 200 : 400);
    });

    // Cluster MySQL Relay 3 (on Local Master): receive SQLite snapshot forwarded by VPS and import into local MySQL
    svr.Post("/api/cluster/import_store_mysql", [isClusterSa](const httplib::Request& req, httplib::Response& res) {
        if (!MasterCluster::verifySignedHeaders(req, "/api/cluster/import_store_mysql") && !isClusterSa(req)) {
            sendJson(res, {{"success", false}, {"message", "Cluster ECDSA auth failed"}}, 403);
            return;
        }
        std::string tCode = req.has_header("X-Tenant-Code") ? req.get_header_value("X-Tenant-Code") : "";
        std::string expSha = req.has_header("X-Snapshot-Sha256") ? req.get_header_value("X-Snapshot-Sha256") : "";
        if (tCode.empty() || req.body.empty()) {
            sendJson(res, {{"success", false}, {"message", "Thiếu X-Tenant-Code hoặc dữ liệu snapshot"}}, 400);
            return;
        }
        if (!expSha.empty() && AuthService::sha256(req.body) != expSha) {
            sendJson(res, {{"success", false}, {"message", "Checksum snapshot không khớp"}}, 400);
            return;
        }
        std::string codeLower = tCode;
        std::transform(codeLower.begin(), codeLower.end(), codeLower.begin(), [](unsigned char c) { return (char)std::tolower(c); });
        std::string schemaName = "cn_store_" + codeLower;
        fs::path dstDir = SaleApp::Config::AppConfig::instance().getBaseDir() / "dr_backups" / tCode;
        std::error_code ec;
        fs::create_directories(dstDir, ec);
        std::time_t now = std::time(nullptr);
        std::tm tmBuf{};
#ifdef _WIN32
        localtime_s(&tmBuf, &now);
#else
        localtime_r(&now, &tmBuf);
#endif
        char ts[32];
        std::strftime(ts, sizeof(ts), "%Y%m%d_%H%M%S", &tmBuf);
        fs::path outPath = dstDir / (std::string("store_local_") + ts + ".db");
        {
            std::ofstream ofs(outPath, std::ios::binary | std::ios::trunc);
            ofs.write(req.body.data(), static_cast<std::streamsize>(req.body.size()));
        }
        auto& db = Database::instance();
        std::string host, port, user, pass;
        loadMysqlCfgStatic(db, host, port, user, pass);
        json imp = runMysqlWorkerStatic({"import", "--host", host, "--port", port, "--user", user, "--password", pass, "--schema", schemaName, "--sqlite", outPath.string()});
        bool ok = imp.value("success", false);
        std::string msg = std::string("[Relay từ VPS] ") + imp.value("message", "");
        db.execute("UPDATE saas_tenants SET last_mysql_sync_at = datetime('now','localtime'), last_mysql_sync_status = :st, last_mysql_sync_summary = :sm WHERE LOWER(tenant_code) = LOWER(:tc)",
            {{":st", ok ? "ok" : "error"}, {":sm", msg}, {":tc", tCode}});
        sendJson(res, {{"success", ok}, {"message", msg}, {"schema", schemaName}}, ok ? 200 : 500);
    });

    // Đồng bộ Đại lý + Tài khoản đăng nhập (/partner) từ Master Local lên VPS
    svr.Post("/api/cluster/push_reseller", [isClusterSa](const httplib::Request& req, httplib::Response& res) {
        if (!MasterCluster::verifySignedHeaders(req, "/api/cluster/push_reseller") && !isClusterSa(req)) {
            sendJson(res, {{"success", false}, {"message", "Cluster ECDSA auth failed"}}, 403);
            return;
        }
        json body = parseBody(req);
        if (!body.is_object() || !body.contains("reseller") || !body["reseller"].is_object()) {
            sendJson(res, {{"success", false}, {"message", "Payload thiếu reseller"}}, 400);
            return;
        }
        auto& db = Database::instance();
        ensurePartnerSchemaColumns(db);
        const json& rr = body["reseller"];
        std::string rCode = rr.value("reseller_code", "");
        if (rCode.empty()) { sendJson(res, {{"success", false}, {"message", "Thiếu reseller_code"}}, 400); return; }
        std::string compName = rr.value("company_name", "");
        std::string contact = rr.value("contact_name", "");
        std::string phone = rr.value("phone", "");
        std::string email = rr.value("email", "");
        std::string city = rr.value("city", "");
        std::string tier = rr.value("tier", "gold");
        double disc = rr.contains("discount_percent") && rr["discount_percent"].is_number() ? rr["discount_percent"].get<double>() : 40.0;
        double bal = rr.contains("wallet_balance") && rr["wallet_balance"].is_number() ? rr["wallet_balance"].get<double>() : 0.0;
        std::string st = rr.value("status", "active");
        std::string notes = rr.value("notes", "");
        std::string luser = rr.value("login_username", "");
        int allowHaas = rr.contains("allow_haas_quote") && rr["allow_haas_quote"].is_number() ? rr["allow_haas_quote"].get<int>() : 0;

        auto ex = db.queryRow("SELECT id FROM saas_resellers WHERE LOWER(reseller_code) = LOWER(:rc) LIMIT 1", {{":rc", rCode}});
        if ((ex.is_null() || !ex.is_object()) && !luser.empty()) {
            ex = db.queryRow("SELECT id FROM saas_resellers WHERE LOWER(login_username) = LOWER(:lu) LIMIT 1", {{":lu", luser}});
        }
        int64_t localRid = 0;
        if (!ex.is_null() && ex.is_object()) {
            localRid = ex.value("id", int64_t(0));
            db.execute(
                "UPDATE saas_resellers SET reseller_code=:rc, company_name=:cn, contact_name=:ct, phone=:ph, email=:em, city=:cty, "
                "tier=:tr, discount_percent=:dc, wallet_balance=:wb, status=:st, notes=:nt, login_username=:lu, allow_haas_quote=:ahq WHERE id=:id",
                {{":rc", rCode}, {":cn", compName}, {":ct", contact}, {":ph", phone}, {":em", email}, {":cty", city},
                 {":tr", tier}, {":dc", disc}, {":wb", bal}, {":st", st}, {":nt", notes}, {":lu", luser}, {":ahq", allowHaas}, {":id", localRid}});
        } else {
            localRid = db.execute(
                "INSERT INTO saas_resellers (reseller_code, company_name, contact_name, phone, email, city, tier, discount_percent, wallet_balance, status, notes, login_username, allow_haas_quote) "
                "VALUES (:rc, :cn, :ct, :ph, :em, :cty, :tr, :dc, :wb, :st, :nt, :lu, :ahq)",
                {{":rc", rCode}, {":cn", compName}, {":ct", contact}, {":ph", phone}, {":em", email}, {":cty", city},
                 {":tr", tier}, {":dc", disc}, {":wb", bal}, {":st", st}, {":nt", notes}, {":lu", luser}, {":ahq", allowHaas}});
        }

        if (localRid > 0 && body.contains("staff") && body["staff"].is_object()) {
            const json& sr = body["staff"];
            std::string un = sr.value("username", luser);
            std::string pw = sr.value("password_hash", "");
            std::string fn = sr.value("fullname", compName);
            std::string em = sr.value("email", email);
            std::string ph = sr.value("phone", phone);
            std::string dp = sr.value("department", "Đại Lý: " + compName);
            std::string pm = sr.value("permissions", "[]");
            std::string sst = sr.value("status", "active");
            std::string tsec = sr.value("totp_secret", "");
            int ten = sr.value("totp_enabled", 0);
            std::string trec = sr.value("totp_recovery_codes", "[]");
            if (!un.empty()) {
                db.execute("DELETE FROM saas_staff_users WHERE LOWER(username) = LOWER(:un) AND role = 'reseller' AND reseller_id != :rid",
                    {{":un", un}, {":rid", localRid}});
                auto exS = db.queryRow("SELECT id FROM saas_staff_users WHERE reseller_id = :rid AND role = 'reseller' LIMIT 1", {{":rid", localRid}});
                if (!exS.is_null() && exS.is_object()) {
                    int64_t sid = exS.value("id", int64_t(0));
                    db.execute(
                        "UPDATE saas_staff_users SET username=:un, password_hash=CASE WHEN :pw!='' THEN :pw ELSE password_hash END, "
                        "fullname=:fn, email=:em, phone=:ph, department=:dp, permissions=:pm, status=:st, "
                        "totp_secret=:ts, totp_enabled=:te, totp_recovery_codes=:trc, updated_at=datetime('now') WHERE id=:id",
                        {{":un", un}, {":pw", pw}, {":fn", fn}, {":em", em}, {":ph", ph}, {":dp", dp}, {":pm", pm},
                         {":st", sst}, {":ts", tsec}, {":te", ten}, {":trc", trec}, {":id", sid}});
                } else {
                    db.execute(
                        "INSERT INTO saas_staff_users (username, password_hash, fullname, email, phone, role, department, permissions, status, reseller_id, totp_secret, totp_enabled, totp_recovery_codes) "
                        "VALUES (:un, :pw, :fn, :em, :ph, 'reseller', :dp, :pm, :st, :rid, :ts, :te, :trc)",
                        {{":un", un}, {":pw", pw}, {":fn", fn}, {":em", em}, {":ph", ph}, {":dp", dp}, {":pm", pm},
                         {":st", sst}, {":rid", localRid}, {":ts", tsec}, {":te", ten}, {":trc", trec}});
                }
            }
        }
        sendJson(res, {{"success", true}, {"reseller_code", rCode}, {"local_id", localRid}});
    });

    // CLU-AUTH-01: Receive authoritative policy push from Master Local -> update VPS DB & push SYNC_LICENSE to store
    svr.Post("/api/cluster/push_tenant_policy", [isClusterSa](const httplib::Request& req, httplib::Response& res) {
        if (!MasterCluster::verifySignedHeaders(req, "/api/cluster/push_tenant_policy") && !isClusterSa(req)) {
            sendJson(res, {{"success", false}, {"message", "Cluster ECDSA auth failed"}}, 403);
            return;
        }
        json body = parseBody(req);
        std::string tCode = body.value("tenant_code", "");
        if (tCode.empty()) { sendJson(res, {{"success", false}, {"message", "Thiếu tenant_code"}}, 400); return; }
        auto& db = Database::instance();
        auto& cfgPush = SaleApp::Config::AppConfig::instance();
        int64_t newRev = body.value("policy_rev", int64_t(1));
        std::string logoPath = body.contains("logo_path") && body["logo_path"].is_string() ? body["logo_path"].get<std::string>() : "";
        if (!logoPath.empty() && logoPath.rfind("uploads/tenant-logos/", 0) == 0 && logoPath.find("..") == std::string::npos) {
            if (body.contains("logo_b64") && body["logo_b64"].is_string()) {
                std::string b64 = body["logo_b64"].get<std::string>();
                if (!b64.empty() && b64.size() <= 2 * 1024 * 1024) {
                    std::string raw = SaleApp::AI::base64Decode(b64);
                    if (!raw.empty()) {
                        std::error_code ec;
                        fs::path dstLogo = cfgPush.getBaseDir() / logoPath;
                        fs::create_directories(dstLogo.parent_path(), ec);
                        std::ofstream lofs(dstLogo, std::ios::binary | std::ios::trunc);
                        if (lofs) { lofs.write(raw.data(), static_cast<std::streamsize>(raw.size())); lofs.close(); }
                    }
                }
            }
        }
        if (body.contains("legal_zip_b64") && body["legal_zip_b64"].is_string()) {
            std::string b64 = body.value("legal_zip_b64", "");
            if (!b64.empty() && b64.size() <= 8 * 1024 * 1024) {
                std::string raw = SaleApp::AI::base64Decode(b64);
                if (!raw.empty()) {
                    std::error_code ec;
                    fs::path dstZip = SaleApp::Config::AppConfig::instance().getBaseDir() / "packages" / tCode / "legal" / ("Ho_So_Phap_Ly_" + tCode + ".zip");
                    fs::create_directories(dstZip.parent_path(), ec);
                    std::ofstream zofs(dstZip, std::ios::binary | std::ios::trunc);
                    if (zofs) { zofs.write(raw.data(), static_cast<std::streamsize>(raw.size())); zofs.close(); }
                }
            }
        }
        auto ex = db.queryRow("SELECT id, COALESCE(policy_rev, 0) AS rev FROM saas_tenants WHERE LOWER(tenant_code) = LOWER(:tc) LIMIT 1", {{":tc", tCode}});
        int64_t tid = 0;
        int64_t syncRid = body.contains("reseller_id") && body["reseller_id"].is_number() ? body["reseller_id"].get<int64_t>() : -1;
        std::string syncRcode = body.value("reseller_code", "");
        if (!syncRcode.empty()) {
            auto rEx = db.queryRow("SELECT id FROM saas_resellers WHERE LOWER(reseller_code) = LOWER(:rc) LIMIT 1", {{":rc", syncRcode}});
            if (!rEx.is_null() && rEx.is_object()) syncRid = rEx.value("id", syncRid);
        }
        if (!ex.is_null() && ex.is_object()) {
            tid = ex.value("id", int64_t(0));
            if (syncRid >= 0) {
                db.execute("UPDATE saas_tenants SET reseller_id = :rid WHERE id = :id", {{":rid", syncRid}, {":id", tid}});
            }
            db.execute(
                "UPDATE saas_tenants SET store_name = :sn, owner_name = :on, representative_role = :rep, "
                "legal_entity_name = :leg, tax_id_or_cccd = :tax, phone = :ph, email = :em, address = :ad, "
                "billing_address = :bad, logo_path = CASE WHEN :logo != '' THEN :logo ELSE logo_path END, "
                "plan_id = :pid, plan_name = :pn, billing_cycle = :bc, subscription_status = :sub, approval_status = :ap, "
                "env_tag = :et, expire_date = :ed, enabled_modules = :emods, blocked_modules = :bmods, "
                "card_fee_percent = :cfp, ai_monthly_quota = :aiq, license_key = :lk, policy_rev = :pr, "
                "note = :nt, workflow_stage = CASE WHEN :wfs != '' THEN :wfs ELSE workflow_stage END, "
                "payment_confirmed = :pc, trial_started_at = CASE WHEN :tsa != '' THEN :tsa ELSE trial_started_at END, "
                "handover_at = CASE WHEN :hoa != '' THEN :hoa ELSE handover_at END, "
                "warranty_until = CASE WHEN :wu != '' THEN :wu ELSE warranty_until END, "
                "workflow_override = :wfo, theme_json = CASE WHEN :thm != '' THEN :thm ELSE theme_json END, "
                "default_pin_sha256 = CASE WHEN :psha != '' THEN :psha ELSE default_pin_sha256 END, "
                "default_pin_enc = CASE WHEN :penc != '' THEN :penc ELSE default_pin_enc END, "
                "package_download_url = CASE WHEN :pdurl != '' THEN :pdurl ELSE package_download_url END, "
                "package_sha256 = CASE WHEN :psha256 != '' THEN :psha256 ELSE package_sha256 END, "
                "legal_package_url = CASE WHEN :lpurl != '' THEN :lpurl ELSE legal_package_url END, "
                "legal_package_sha256 = CASE WHEN :lpsha != '' THEN :lpsha ELSE legal_package_sha256 END, "
                "updated_at = datetime('now') WHERE id = :id",
                {
                    {":sn", body.value("store_name", tCode)}, {":on", body.value("owner_name", "")},
                    {":rep", body.value("representative_role", "Chủ hộ kinh doanh")}, {":leg", body.value("legal_entity_name", "")},
                    {":tax", body.value("tax_id_or_cccd", "")}, {":ph", body.value("phone", "")},
                    {":em", body.value("email", "")}, {":ad", body.value("address", "")},
                    {":bad", body.value("billing_address", "")}, {":logo", logoPath},
                    {":pid", body.value("plan_id", int64_t(1))}, {":pn", body.value("plan_name", "")},
                    {":bc", body.value("billing_cycle", "yearly")}, {":sub", body.value("subscription_status", "active")},
                    {":ap", body.value("approval_status", "approved")}, {":et", body.value("env_tag", "production")},
                    {":ed", body.value("expire_date", "")}, {":emods", body.value("enabled_modules", "[]")},
                    {":bmods", body.value("blocked_modules", "[]")}, {":cfp", body.value("card_fee_percent", 0.0)},
                    {":aiq", body.value("ai_monthly_quota", int64_t(0))}, {":lk", body.value("license_key", "")},
                    {":pr", newRev}, {":nt", body.value("note", "")},
                    {":wfs", body.value("workflow_stage", "")}, {":pc", body.value("payment_confirmed", int64_t(0))},
                    {":tsa", body.value("trial_started_at", "")}, {":hoa", body.value("handover_at", "")},
                    {":wu", body.value("warranty_until", "")}, {":wfo", body.value("workflow_override", int64_t(0))},
                    {":thm", body.value("theme_json", "")}, {":psha", body.value("default_pin_sha256", "")},
                    {":penc", body.value("default_pin_enc", "")},
                    {":pdurl", body.value("package_download_url", "")},
                    {":psha256", body.value("package_sha256", "")},
                    {":lpurl", body.value("legal_package_url", "")},
                    {":lpsha", body.value("legal_package_sha256", "")}, {":id", tid}
                });
        } else {
            db.execute(
                "INSERT INTO saas_tenants (tenant_code, store_name, owner_name, representative_role, legal_entity_name, tax_id_or_cccd, "
                "phone, email, address, billing_address, logo_path, plan_id, plan_name, "
                "billing_cycle, subscription_status, approval_status, env_tag, start_date, expire_date, enabled_modules, "
                "blocked_modules, card_fee_percent, ai_monthly_quota, license_key, policy_rev, default_pin_sha256, default_pin_enc, note, "
                "workflow_stage, payment_confirmed, trial_started_at, handover_at, warranty_until, workflow_override, theme_json) "
                "VALUES (:tc, :sn, :on, :rep, :leg, :tax, :ph, :em, :ad, :bad, :logo, :pid, :pn, :bc, :sub, :ap, :et, COALESCE(NULLIF(:sd,''), date('now')), :ed, "
                ":emods, :bmods, :cfp, :aiq, :lk, :pr, :psha, :penc, :nt, :wfs, :pc, :tsa, :hoa, :wu, :wfo, :thm)",
                {
                    {":tc", tCode}, {":sn", body.value("store_name", tCode)}, {":on", body.value("owner_name", "")},
                    {":rep", body.value("representative_role", "Chủ hộ kinh doanh")}, {":leg", body.value("legal_entity_name", "")},
                    {":tax", body.value("tax_id_or_cccd", "")}, {":ph", body.value("phone", "")},
                    {":em", body.value("email", "")}, {":ad", body.value("address", "")},
                    {":bad", body.value("billing_address", "")}, {":logo", logoPath},
                    {":pid", body.value("plan_id", int64_t(1))}, {":pn", body.value("plan_name", "")},
                    {":bc", body.value("billing_cycle", "yearly")}, {":sub", body.value("subscription_status", "active")},
                    {":ap", body.value("approval_status", "approved")}, {":et", body.value("env_tag", "production")},
                    {":sd", body.value("start_date", "")}, {":ed", body.value("expire_date", "")},
                    {":emods", body.value("enabled_modules", "[]")}, {":bmods", body.value("blocked_modules", "[]")},
                    {":cfp", body.value("card_fee_percent", 0.0)}, {":aiq", body.value("ai_monthly_quota", int64_t(0))},
                    {":lk", body.value("license_key", "")}, {":pr", newRev},
                    {":psha", body.value("default_pin_sha256", "")}, {":penc", body.value("default_pin_enc", "")},
                    {":nt", body.value("note", "")}, {":wfs", body.value("workflow_stage", "pending_contract")},
                    {":pc", body.value("payment_confirmed", int64_t(0))}, {":tsa", body.value("trial_started_at", "")},
                    {":hoa", body.value("handover_at", "")}, {":wu", body.value("warranty_until", "")},
                    {":wfo", body.value("workflow_override", int64_t(0))}, {":thm", body.value("theme_json", "")}
                });
            auto insRow = db.queryRow("SELECT id FROM saas_tenants WHERE LOWER(tenant_code) = LOWER(:tc) LIMIT 1", {{":tc", tCode}});
            tid = insRow.is_null() ? 0 : insRow.value("id", int64_t(0));
        }
        if (tid > 0) {
            StoreTunnelManager::instance().enqueueCommand(tid, "SYNC_LICENSE", {{"reason", "authority_policy_push"}, {"policy_rev", newRev}}, true);
        }
        sendJson(res, {{"success", true}, {"tenant_id", tid}, {"tenant_code", tCode}, {"policy_rev", newRev}, {"message", "Đã đồng bộ Policy từ Master Local & đẩy SYNC_LICENSE xuống quán!"}});
    });

    // CLU-AUTH-01: Flush pending cluster_outbox items from Local -> VPS
    svr.Post("/api/cluster/flush_outbox", [isClusterSa](const httplib::Request& req, httplib::Response& res) {
        if (!isClusterSa(req)) { sendJson(res, {{"success", false}, {"message", "Unauthorized"}}, 401); return; }
        auto& cfg = SaleApp::Config::AppConfig::instance();
        if (cfg.isSandboxLab()) { sendJson(res, {{"success", false}, {"message", "Sandbox LAB không được phép đẩy sang VPS!"}}, 403); return; }
        std::string vpsUrl = cfg.getVpsMasterUrl();
        if (vpsUrl.empty()) { sendJson(res, {{"success", false}, {"message", "Chưa cấu hình VPS Master URL"}}, 400); return; }
        auto& db = Database::instance();
        auto items = db.query("SELECT id, tenant_code, endpoint, payload_json FROM cluster_outbox WHERE status = 'pending' ORDER BY id ASC LIMIT 50");
        int sent = 0, failed = 0;
        httplib::Client cli(vpsUrl);
        cli.set_connection_timeout(6, 0);
        cli.set_read_timeout(12, 0);
        for (const auto& it : items) {
            int64_t oid = it.value("id", int64_t(0));
            std::string ep = it.value("endpoint", "/api/cluster/push_tenant_policy");
            std::string pl = it.value("payload_json", "{}");
            auto hdrs = MasterCluster::buildSignedHeaders("POST", ep, pl);
            auto r = cli.Post(ep.c_str(), hdrs, pl, "application/json");
            if (r && r->status == 200) {
                db.execute("UPDATE cluster_outbox SET status = 'sent', sent_at = datetime('now','localtime'), attempts = attempts + 1 WHERE id = :id", {{":id", oid}});
                sent++;
            } else {
                std::string err = r ? ("HTTP " + std::to_string(r->status)) : "TIMEOUT";
                db.execute("UPDATE cluster_outbox SET attempts = attempts + 1, last_error = :e WHERE id = :id", {{":e", err}, {":id", oid}});
                failed++;
            }
        }
        sendJson(res, {{"success", true}, {"sent", sent}, {"failed", failed}, {"message", "Đã đẩy bù " + std::to_string(sent) + " lệnh outbox (lỗi: " + std::to_string(failed) + ")."}});
    });

    // CLU-AUTH-02: VPS returns pending_approval tenants for Master Local to review & approve
    svr.Get("/api/cluster/pending_tenants", [isClusterSa](const httplib::Request& req, httplib::Response& res) {
        if (!MasterCluster::verifySignedHeaders(req, "/api/cluster/pending_tenants") && !isClusterSa(req)) {
            sendJson(res, {{"success", false}, {"message", "Cluster ECDSA auth failed"}}, 403);
            return;
        }
        auto rows = Database::instance().query(
            "SELECT id, tenant_code, store_name, owner_name, representative_role, legal_entity_name, tax_id_or_cccd, "
            "phone, email, address, billing_address, logo_path, plan_id, plan_name, billing_cycle, "
            "subscription_status, approval_status, start_date, expire_date, enabled_modules, license_key, note, created_at, updated_at "
            "FROM saas_tenants WHERE approval_status = 'pending_approval' AND subscription_status != 'deleted' ORDER BY id DESC");
        sendJson(res, {{"success", true}, {"tenants", rows}});
    });

    // Helper: Dynamic schema-driven upsert using PRAGMA table_info (NEVER hardcodes columns)
    auto dynamicUpsertRow = [](Database& db, const std::string& table, const json& row, const std::string& conflictCol,
                               const std::unordered_set<std::string>& skipCols = {}) -> bool {
        if (!row.is_object() || table.empty() || conflictCol.empty()) return false;
        auto tblCols = db.query("SELECT name FROM pragma_table_info('" + table + "')");
        if (tblCols.empty()) return false;
        std::vector<std::string> cols;
        std::vector<std::pair<std::string, json>> params;
        for (const auto& c : tblCols) {
            std::string cn = c.value("name", "");
            if (cn.empty() || skipCols.count(cn) || !row.contains(cn) || row[cn].is_null()) continue;
            cols.push_back(cn);
            params.push_back({":c_" + cn, row[cn]});
        }
        if (cols.empty()) return false;
        std::string colList, valList, updList;
        for (size_t i = 0; i < cols.size(); ++i) {
            if (i > 0) { colList += ","; valList += ","; }
            colList += "\"" + cols[i] + "\"";
            valList += ":c_" + cols[i];
            if (cols[i] != conflictCol) {
                if (!updList.empty()) updList += ",";
                updList += "\"" + cols[i] + "\"=excluded.\"" + cols[i] + "\"";
            }
        }
        std::string sql = "INSERT INTO \"" + table + "\" (" + colList + ") VALUES (" + valList + ")";
        if (!updList.empty()) sql += " ON CONFLICT(\"" + conflictCol + "\") DO UPDATE SET " + updList;
        else sql += " ON CONFLICT(\"" + conflictCol + "\") DO NOTHING";
        try { db.execute(sql, params); return true; } catch (...) { return false; }
    };

    // CLU-MIRROR-01 / SYNC-PARITY-04: Dynamic 100% SaaS Admin & Licensing Mirror (ZERO store POS business tables)
    svr.Get("/api/cluster/all_tenants_mirror", [isClusterSa](const httplib::Request& req, httplib::Response& res) {
        if (!MasterCluster::verifySignedHeaders(req, "/api/cluster/all_tenants_mirror") && !isClusterSa(req)) {
            sendJson(res, {{"success", false}, {"message", "Cluster ECDSA auth failed"}}, 403);
            return;
        }
        auto& db = Database::instance();
        ensurePartnerSchemaColumns(db);
        fs::path baseDir = SaleApp::Config::AppConfig::instance().getBaseDir();
        auto rows = db.query("SELECT t.*, COALESCE(r.reseller_code, '') AS reseller_code FROM saas_tenants t LEFT JOIN saas_resellers r ON r.id = t.reseller_id WHERE t.subscription_status != 'deleted' ORDER BY t.id ASC");
        std::error_code ec;
        for (auto& r : rows) {
            std::string lp = r.contains("logo_path") && r["logo_path"].is_string() ? r["logo_path"].get<std::string>() : "";
            int64_t lsize = 0;
            if (!lp.empty() && lp.rfind("uploads/tenant-logos/", 0) == 0 && lp.find("..") == std::string::npos) {
                fs::path fp = baseDir / lp;
                if (fs::exists(fp, ec) && fs::is_regular_file(fp, ec)) {
                    lsize = static_cast<int64_t>(fs::file_size(fp, ec));
                }
            }
            r["logo_size"] = lsize;
            int64_t rtid = r.contains("id") && r["id"].is_number() ? r["id"].get<int64_t>() : 0;
            r["is_tunnel_online"] = (rtid > 0) ? StoreTunnelManager::instance().isStoreOnline(rtid) : false;
        }
        auto safeQuery = [&db](const std::string& q) -> json {
            try { return db.query(q); } catch (...) { return json::array(); }
        };
        sendJson(res, {
            {"success", true},
            {"tenants", rows},
            {"plans", safeQuery("SELECT * FROM saas_plans ORDER BY sort_order ASC, id ASC")},
            {"resellers", safeQuery("SELECT * FROM saas_resellers ORDER BY id ASC")},
            {"wallet_logs", safeQuery("SELECT * FROM saas_reseller_wallet_logs ORDER BY id ASC")},
            {"staff_users", safeQuery("SELECT * FROM saas_staff_users ORDER BY id ASC")},
            {"chains", safeQuery("SELECT * FROM saas_chains ORDER BY id ASC")},
            {"billing_orders", safeQuery("SELECT * FROM saas_billing_orders ORDER BY id ASC")},
            {"ota_releases", safeQuery("SELECT * FROM ota_releases ORDER BY created_at ASC")},
            {"ota_store_rollouts", safeQuery("SELECT * FROM ota_store_rollouts ORDER BY id ASC")},
            {"ai_key_history", safeQuery("SELECT * FROM master_ai_key_history ORDER BY id ASC")},
            {"haas_devices", safeQuery("SELECT * FROM saas_haas_devices ORDER BY sort_order ASC, id ASC")},
            {"haas_quotes", safeQuery("SELECT * FROM saas_haas_quotes ORDER BY id ASC")},
            {"cs_leads", safeQuery("SELECT * FROM cs_contact_leads ORDER BY id ASC")},
            {"cms_blocks", safeQuery("SELECT * FROM saas_cms_blocks ORDER BY block_key ASC")},
            {"server_time", MasterCluster::nowLocalTimestamp()}
        });
    });

    // CLU-MIRROR-01: Shared Full-Mirror Engine (VPS -> Local) + Auto-Sync Config
    auto saveMirrorSetting = [](Database& db, const std::string& key, const std::string& val) {
        db.execute(
            "INSERT INTO saas_settings (setting_key, setting_value) VALUES (:k, :v) "
            "ON CONFLICT(setting_key) DO UPDATE SET setting_value = excluded.setting_value",
            {{":k", key}, {":v", val}});
    };

    auto loadMirrorConfig = []() -> json {
        auto& db = Database::instance();
        bool enabled = false;
        int intervalSec = 300;
        std::string lastAt;
        std::string lastSummary;
        try {
            auto rows = db.query(
                "SELECT setting_key, setting_value FROM saas_settings "
                "WHERE setting_key IN ('cluster_auto_mirror_enabled','cluster_auto_mirror_interval_sec','cluster_last_mirror_at','cluster_last_mirror_summary')");
            for (const auto& r : rows) {
                std::string k = r.value("setting_key", "");
                std::string v = r.value("setting_value", "");
                if (k == "cluster_auto_mirror_enabled") enabled = (v == "1" || v == "true");
                else if (k == "cluster_auto_mirror_interval_sec") {
                    try { intervalSec = std::stoi(v); } catch (...) {}
                } else if (k == "cluster_last_mirror_at") lastAt = v;
                else if (k == "cluster_last_mirror_summary") lastSummary = v;
            }
        } catch (...) {}
        if (intervalSec < 60) intervalSec = 60;
        if (intervalSec > 86400) intervalSec = 86400;
        return {
            {"enabled", enabled},
            {"interval_sec", intervalSec},
            {"last_mirror_at", lastAt},
            {"last_mirror_summary", lastSummary}
        };
    };

    static std::mutex g_mirrorSyncMtx;
    auto runMirrorFromVps = [saveMirrorSetting, dynamicUpsertRow](bool isAuto) -> json {
        auto& cfg = SaleApp::Config::AppConfig::instance();
        if (cfg.isSandboxLab()) return {{"success", false}, {"status_code", 403}, {"message", "Sandbox LAB cô lập khỏi VPS!"}};
        std::string role = cfg.getNodeRole();
        if (role == "prod_primary" || role == "prod_edge") {
            return {{"success", false}, {"status_code", 400}, {"message", "Node VPS không tự kéo từ chính mình."}};
        }
        std::string vpsUrl = cfg.getVpsMasterUrl();
        if (vpsUrl.empty()) return {{"success", false}, {"status_code", 400}, {"message", "Chưa cấu hình VPS Master URL"}};

        std::unique_lock<std::mutex> lk(g_mirrorSyncMtx, std::try_to_lock);
        if (!lk.owns_lock()) {
            return {{"success", false}, {"status_code", 409}, {"message", "Đang có tiến trình đồng bộ VPS → Local đang chạy, vui lòng đợi vài giây..."}};
        }

        httplib::Client cli(vpsUrl);
        cli.set_connection_timeout(6, 0);
        cli.set_read_timeout(20, 0);
        if (!isAuto) {
            try {
                auto& ldb = Database::instance();
                auto localResellers = ldb.query("SELECT * FROM saas_resellers ORDER BY id ASC");
                for (const auto& rr : localResellers) {
                    int64_t rid = rr.value("id", int64_t(0));
                    if (rid <= 0) continue;
                    auto sr = ldb.queryRow(
                        "SELECT username, password_hash, fullname, email, phone, department, permissions, status, "
                        "COALESCE(totp_secret,'') AS totp_secret, COALESCE(totp_enabled,0) AS totp_enabled, "
                        "COALESCE(totp_recovery_codes,'[]') AS totp_recovery_codes "
                        "FROM saas_staff_users WHERE reseller_id = :rid AND role = 'reseller' LIMIT 1",
                        {{":rid", rid}});
                    json p = {{"reseller", rr}, {"staff", sr.is_null() ? json() : sr}};
                    std::string ps = p.dump();
                    auto ph = MasterCluster::buildSignedHeaders("POST", "/api/cluster/push_reseller", ps);
                    cli.Post("/api/cluster/push_reseller", ph, ps, "application/json");
                }
            } catch (...) {}
        }
        auto hdrs = MasterCluster::buildSignedHeaders("GET", "/api/cluster/all_tenants_mirror", "");
        auto r = cli.Get("/api/cluster/all_tenants_mirror", hdrs);
        if (!r || r->status != 200) {
            return {{"success", false}, {"status_code", 502}, {"message", "Không thể kết nối lấy dữ liệu gương từ VPS (" + (r ? ("HTTP " + std::to_string(r->status)) : "TIMEOUT") + ")"}};
        }
        json j = json::parse(r->body, nullptr, false);
        if (!j.is_object() || !j.value("success", false)) {
            return {{"success", false}, {"status_code", 502}, {"message", "Phản hồi mirror từ VPS không hợp lệ"}};
        }

        auto& db = Database::instance();
        fs::path baseDir = cfg.getBaseDir();
        int imported = 0, updated = 0, pushedToVps = 0, logosDownloaded = 0, plansSynced = 0;
        std::set<std::string> vpsTenantCodes;

        // 1. Mirror saas_plans (UPSERT by plan_code)
        if (j.contains("plans") && j["plans"].is_array()) {
            for (const auto& p : j["plans"]) {
                std::string pcode = p.contains("plan_code") && p["plan_code"].is_string() ? p["plan_code"].get<std::string>() : "";
                if (pcode.empty()) continue;
                auto exP = db.queryRow("SELECT id FROM saas_plans WHERE plan_code = :pc LIMIT 1", {{":pc", pcode}});
                if (exP.is_null()) {
                    db.execute(
                        "INSERT INTO saas_plans (plan_code, name, price_month, price_year, description, badge_color, default_modules, sort_order, is_active) "
                        "VALUES (:pc, :nm, :pm, :py, :ds, :bc, :dm, :so, :ia)",
                        {
                            {":pc", pcode}, {":nm", p.value("name", pcode)},
                            {":pm", p.value("price_month", 0.0)}, {":py", p.value("price_year", 0.0)},
                            {":ds", p.value("description", "")}, {":bc", p.value("badge_color", "#3b82f6")},
                            {":dm", p.value("default_modules", "[]")}, {":so", p.value("sort_order", int64_t(0))},
                            {":ia", p.value("is_active", int64_t(1))}
                        });
                    plansSynced++;
                }
            }
        }

        // 1b. Mirror cs_contact_leads (UPSERT by lead_code, newest updated_at wins)
        if (j.contains("cs_leads") && j["cs_leads"].is_array()) {
            try {
                db.execute(
                    "CREATE TABLE IF NOT EXISTS cs_contact_leads ("
                    "id INTEGER PRIMARY KEY AUTOINCREMENT, lead_code TEXT UNIQUE NOT NULL, customer_name TEXT NOT NULL, "
                    "phone TEXT NOT NULL, email TEXT DEFAULT '', store_type TEXT DEFAULT '', need_note TEXT DEFAULT '', "
                    "source TEXT DEFAULT 'web_contact', status TEXT DEFAULT 'new', priority TEXT DEFAULT 'normal', "
                    "assigned_role TEXT DEFAULT '', assigned_target_id INTEGER DEFAULT 0, assigned_target_name TEXT DEFAULT '', "
                    "assigned_by TEXT DEFAULT '', assigned_note TEXT DEFAULT '', assigned_at TEXT DEFAULT '', "
                    "is_read_by_assignee INTEGER DEFAULT 0, created_at TEXT NOT NULL DEFAULT (datetime('now','localtime')), "
                    "updated_at TEXT NOT NULL DEFAULT (datetime('now','localtime')))"
                );
                for (const auto& l : j["cs_leads"]) {
                    std::string lc = l.value("lead_code", "");
                    if (lc.empty()) continue;
                    db.execute(
                        "INSERT INTO cs_contact_leads (lead_code, customer_name, phone, email, store_type, need_note, source, status, priority, "
                        "assigned_role, assigned_target_id, assigned_target_name, assigned_by, assigned_note, assigned_at, is_read_by_assignee, created_at, updated_at) "
                        "VALUES (:lc, :cn, :ph, :em, :st, :nn, :sr, :stu, :pr, :ar, :atid, :atnm, :aby, :ant, :aat, :ird, :cat, :uat) "
                        "ON CONFLICT(lead_code) DO UPDATE SET customer_name=excluded.customer_name, phone=excluded.phone, email=excluded.email, "
                        "store_type=excluded.store_type, need_note=excluded.need_note, status=excluded.status, priority=excluded.priority, "
                        "assigned_role=excluded.assigned_role, assigned_target_id=excluded.assigned_target_id, assigned_target_name=excluded.assigned_target_name, "
                        "assigned_by=excluded.assigned_by, assigned_note=excluded.assigned_note, assigned_at=excluded.assigned_at, "
                        "is_read_by_assignee=excluded.is_read_by_assignee, updated_at=excluded.updated_at "
                        "WHERE excluded.updated_at >= COALESCE(cs_contact_leads.updated_at, '')",
                        {
                            {":lc", lc}, {":cn", l.value("customer_name", "")}, {":ph", l.value("phone", "")},
                            {":em", l.value("email", "")}, {":st", l.value("store_type", "")}, {":nn", l.value("need_note", "")},
                            {":sr", l.value("source", "web_contact")}, {":stu", l.value("status", "new")}, {":pr", l.value("priority", "normal")},
                            {":ar", l.value("assigned_role", "")}, {":atid", l.value("assigned_target_id", int64_t(0))},
                            {":atnm", l.value("assigned_target_name", "")}, {":aby", l.value("assigned_by", "")},
                            {":ant", l.value("assigned_note", "")}, {":aat", l.value("assigned_at", "")},
                            {":ird", l.value("is_read_by_assignee", int64_t(0))},
                            {":cat", l.value("created_at", "")}, {":uat", l.value("updated_at", "")}
                        }
                    );
                }
            } catch (...) {}
        }

        // 1c. Mirror saas_haas_quotes (UPSERT by quote_code)
        if (j.contains("haas_quotes") && j["haas_quotes"].is_array()) {
            try {
                for (const auto& q : j["haas_quotes"]) {
                    std::string qc = q.value("quote_code", "");
                    if (qc.empty()) continue;
                    db.execute(
                        "INSERT INTO saas_haas_quotes (quote_code, created_by_role, reseller_id, created_by_name, customer_name, customer_phone, store_name, package_tier, payback_months, margin_pct, discount_pct, deposit_months, software_fee_vnd, total_cost_vnd, total_rent_vnd, items_json, notes, created_at) "
                        "VALUES (:qc, :cbr, :rid, :cbn, :cn, :cp, :sn, :pt, :pm, :mp, :dp, :dm, :sf, :tc, :tr, :ij, :nt, :cat) "
                        "ON CONFLICT(quote_code) DO UPDATE SET customer_name=excluded.customer_name, customer_phone=excluded.customer_phone, store_name=excluded.store_name, "
                        "package_tier=excluded.package_tier, payback_months=excluded.payback_months, margin_pct=excluded.margin_pct, discount_pct=excluded.discount_pct, deposit_months=excluded.deposit_months, "
                        "software_fee_vnd=excluded.software_fee_vnd, total_cost_vnd=excluded.total_cost_vnd, total_rent_vnd=excluded.total_rent_vnd, items_json=excluded.items_json, notes=excluded.notes",
                        {
                            {":qc", qc}, {":cbr", q.value("created_by_role", "reseller")},
                            {":rid", q.value("reseller_id", int64_t(0))}, {":cbn", q.value("created_by_name", "")},
                            {":cn", q.value("customer_name", "")}, {":cp", q.value("customer_phone", "")},
                            {":sn", q.value("store_name", "")}, {":pt", q.value("package_tier", "custom")},
                            {":pm", q.value("payback_months", 6.0)}, {":mp", q.value("margin_pct", 15.0)},
                            {":dp", q.value("discount_pct", 0.0)}, {":dm", q.value("deposit_months", 2.0)},
                            {":sf", q.value("software_fee_vnd", 0.0)}, {":tc", q.value("total_cost_vnd", 0.0)},
                            {":tr", q.value("total_rent_vnd", 0.0)}, {":ij", q.value("items_json", "[]")},
                            {":nt", q.value("notes", "")}, {":cat", q.value("created_at", "")}
                        }
                    );
                }
            } catch (...) {}
        }

        // 1d. Mirror saas_cms_blocks (UPSERT by block_key, newest updated_at wins)
        if (j.contains("cms_blocks") && j["cms_blocks"].is_array()) {
            try {
                for (const auto& b : j["cms_blocks"]) {
                    std::string bk = b.value("block_key", "");
                    if (bk.empty()) continue;
                    db.execute(
                        "INSERT INTO saas_cms_blocks (block_key, title, payload_json, updated_by, updated_at) "
                        "VALUES (:bk, :ti, :pj, :ub, :ua) "
                        "ON CONFLICT(block_key) DO UPDATE SET title=excluded.title, payload_json=excluded.payload_json, "
                        "updated_by=excluded.updated_by, updated_at=excluded.updated_at "
                        "WHERE excluded.updated_at >= COALESCE(saas_cms_blocks.updated_at, '')",
                        {
                            {":bk", bk}, {":ti", b.value("title", "")},
                            {":pj", b.value("payload_json", "{}")}, {":ub", b.value("updated_by", "")},
                            {":ua", b.value("updated_at", "")}
                        }
                    );
                }
            } catch (...) {}
        }

        // 2. Mirror ALL saas_tenants + logos
        if (j.contains("tenants") && j["tenants"].is_array()) {
            for (const auto& t : j["tenants"]) {
                std::string tc = t.contains("tenant_code") && t["tenant_code"].is_string() ? t["tenant_code"].get<std::string>() : "";
                if (tc.empty()) continue;
                std::string tcLower = tc;
                std::transform(tcLower.begin(), tcLower.end(), tcLower.begin(), [](unsigned char c){ return static_cast<char>(std::tolower(c)); });
                vpsTenantCodes.insert(tcLower);

                auto sVal = [&](const char* k, const std::string& def = "") -> std::string {
                    return (t.contains(k) && t[k].is_string()) ? t[k].get<std::string>() : def;
                };
                auto iVal = [&](const char* k, int64_t def = 0) -> int64_t {
                    return (t.contains(k) && t[k].is_number()) ? t[k].get<int64_t>() : def;
                };
                auto dVal = [&](const char* k, double def = 0.0) -> double {
                    return (t.contains(k) && t[k].is_number()) ? t[k].get<double>() : def;
                };

                // Download tenant logo if missing or file size differs
                std::string logoPath = sVal("logo_path");
                int64_t vpsLogoSize = iVal("logo_size", 0);
                if (!logoPath.empty() && logoPath.rfind("uploads/tenant-logos/", 0) == 0 && logoPath.find("..") == std::string::npos) {
                    std::error_code ec;
                    fs::path localLogo = baseDir / logoPath;
                    bool needDownload = !fs::exists(localLogo, ec) ||
                                        (vpsLogoSize > 0 && static_cast<int64_t>(fs::file_size(localLogo, ec)) != vpsLogoSize);
                    if (needDownload) {
                        auto lr = cli.Get("/" + logoPath);
                        if (lr && lr->status == 200 && !lr->body.empty()) {
                            fs::create_directories(localLogo.parent_path(), ec);
                            std::ofstream lofs(localLogo, std::ios::binary | std::ios::trunc);
                            if (lofs) {
                                lofs.write(lr->body.data(), static_cast<std::streamsize>(lr->body.size()));
                                lofs.close();
                                logosDownloaded++;
                            }
                        }
                    }
                }

                auto ex = db.queryRow(
                    "SELECT id, COALESCE(approval_status,'approved') AS approval_status, COALESCE(subscription_status,'active') AS subscription_status, "
                    "COALESCE(expire_date,'') AS expire_date, COALESCE(workflow_stage,'') AS workflow_stage, "
                    "COALESCE(policy_rev,1) AS policy_rev, COALESCE(updated_at,'') AS updated_at, COALESCE(logo_path,'') AS logo_path, "
                    "COALESCE(mysql_schema,'') AS mysql_schema "
                    "FROM saas_tenants WHERE LOWER(tenant_code) = LOWER(:tc) LIMIT 1",
                    {{":tc", tc}});

                if (ex.is_null()) {
                    db.execute(
                        "INSERT INTO saas_tenants (tenant_code, store_name, owner_name, representative_role, legal_entity_name, tax_id_or_cccd, "
                        "phone, email, address, billing_address, logo_path, plan_id, plan_name, billing_cycle, "
                        "subscription_status, approval_status, env_tag, start_date, expire_date, enabled_modules, blocked_modules, "
                        "card_fee_percent, ai_monthly_quota, license_key, policy_rev, default_pin_sha256, default_pin_enc, note, "
                        "lan_ip, wan_ip, geo_lat, geo_lng, geo_label, geo_source, last_check_at, last_check_ip, last_app_version, "
                        "machine_id, machine_name, machine_bound_at, workflow_stage, payment_confirmed, trial_started_at, handover_at, "
                        "warranty_until, workflow_override, theme_json) "
                        "VALUES (:tc, :sn, :on, :rep, :leg, :tax, :ph, :em, :ad, :bad, :logo, :pid, :pn, :bc, "
                        ":sub, :ap, :et, :sd, :ed, :emods, :bmods, :cfp, :aiq, :lk, :pr, :psha, :penc, :nt, "
                        ":lip, :wip, :glat, :glng, :glbl, :gsrc, :lca, :lci, :lav, :mid, :mnm, :mba, :wfs, :pc, :tsa, :hoa, :wu, :wfo, :thm)",
                        {
                            {":tc", tc}, {":sn", sVal("store_name", tc)}, {":on", sVal("owner_name")},
                            {":rep", sVal("representative_role", "Chủ hộ kinh doanh")}, {":leg", sVal("legal_entity_name")},
                            {":tax", sVal("tax_id_or_cccd")}, {":ph", sVal("phone")}, {":em", sVal("email")},
                            {":ad", sVal("address")}, {":bad", sVal("billing_address")}, {":logo", logoPath},
                            {":pid", iVal("plan_id", 1)}, {":pn", sVal("plan_name")}, {":bc", sVal("billing_cycle", "yearly")},
                            {":sub", sVal("subscription_status", "pending_approval")}, {":ap", sVal("approval_status", "pending_approval")},
                            {":et", sVal("env_tag", "production")}, {":sd", sVal("start_date")}, {":ed", sVal("expire_date")},
                            {":emods", sVal("enabled_modules", "[]")}, {":bmods", sVal("blocked_modules", "[]")},
                            {":cfp", dVal("card_fee_percent", 0.0)}, {":aiq", iVal("ai_monthly_quota", 0)},
                            {":lk", sVal("license_key")}, {":pr", iVal("policy_rev", 1)},
                            {":psha", sVal("default_pin_sha256")}, {":penc", sVal("default_pin_enc")}, {":nt", sVal("note")},
                            {":lip", sVal("lan_ip")}, {":wip", sVal("wan_ip")},
                            {":lca", sVal("last_check_at")}, {":lci", sVal("last_check_ip")}, {":lav", sVal("last_app_version")},
                            {":mid", sVal("machine_id")}, {":mnm", sVal("machine_name")}, {":mba", sVal("machine_bound_at")},
                            {":wfs", sVal("workflow_stage", "pending_contract")}, {":pc", iVal("payment_confirmed", 0)},
                            {":tsa", sVal("trial_started_at")}, {":hoa", sVal("handover_at")},
                            {":wu", sVal("warranty_until")}, {":wfo", iVal("workflow_override", 0)},
                            {":thm", sVal("theme_json")}
                        });
                    auto newRow = db.queryRow("SELECT id FROM saas_tenants WHERE LOWER(tenant_code) = LOWER(:tc) LIMIT 1", {{":tc", tc}});
                    int64_t newId = newRow.is_null() ? 0 : newRow.value("id", int64_t(0));
                    if (newId > 0) {
                        int64_t mappedRid = iVal("reseller_id", 0);
                        std::string vpsRcode = sVal("reseller_code");
                        if (!vpsRcode.empty()) {
                            auto rMap = db.queryRow("SELECT id FROM saas_resellers WHERE LOWER(reseller_code) = LOWER(:rc) LIMIT 1", {{":rc", vpsRcode}});
                            if (!rMap.is_null() && rMap.is_object()) mappedRid = rMap.value("id", mappedRid);
                        } else if (mappedRid > 0) {
                            auto rChk = db.queryRow("SELECT id FROM saas_resellers WHERE id = :id LIMIT 1", {{":id", mappedRid}});
                            if (rChk.is_null()) mappedRid = 0;
                        }
                        db.execute(
                            "UPDATE saas_tenants SET reseller_id=:rid, price_charged=:pch, chain_id=:chid, package_download_url=:purl, package_sha256=:psha WHERE id=:id",
                            {{":rid", mappedRid}, {":pch", dVal("price_charged", 0.0)}, {":chid", iVal("chain_id", 0)},
                             {":purl", sVal("package_download_url")}, {":psha", sVal("package_sha256")}, {":id", newId}});
                        generateTenantLegalForms(db, baseDir, newId);
                        try { autoProvisionMysqlForTenant(db, newId, tc, ""); } catch (...) {}
                    }
                    imported++;
                } else {
                    int64_t exId = ex.value("id", int64_t(0));
                    if (exId > 0 && ex.value("mysql_schema", "").empty()) {
                        try { autoProvisionMysqlForTenant(db, exId, tc, ""); } catch (...) {}
                    }
                    std::string localAp = ex.value("approval_status", "approved");
                    std::string localSub = ex.value("subscription_status", "active");
                    std::string localExp = ex.value("expire_date", "");
                    std::string localWf = ex.value("workflow_stage", "");
                    int64_t localRev = ex.value("policy_rev", int64_t(1));
                    std::string localUpd = ex.value("updated_at", "");
                    std::string localLogo = ex.value("logo_path", "");

                    std::string vpsAp = sVal("approval_status", "approved");
                    std::string vpsSub = sVal("subscription_status", "active");
                    std::string vpsExp = sVal("expire_date");
                    std::string vpsWf = sVal("workflow_stage");
                    int64_t vpsRev = iVal("policy_rev", 1);
                    std::string vpsUpd = sVal("updated_at");

                    bool vpsMissingLogo = (!localLogo.empty() && (logoPath.empty() || vpsLogoSize == 0));
                    bool localPolicyDiff = (localRev > vpsRev) || (localAp == "approved" && vpsAp != "approved") ||
                                           (localSub != vpsSub) || (localExp != vpsExp) || (localWf != vpsWf) || vpsMissingLogo;
                    bool vpsProfileNewer = (localAp == "pending_approval") || (!vpsUpd.empty() && vpsUpd >= localUpd) || (localLogo.empty() && !logoPath.empty());
                    bool syncPolicyFromVps = (vpsRev >= localRev) && !(localAp == "approved" && vpsAp == "pending_approval") && !localPolicyDiff;

                    // Update in-memory VPS online presence cache (supports both live tunnel flag from VPS and recent UTC heartbeat <= 5 min)
                    bool vpsOnlineFlag = t.value("is_tunnel_online", false);
                    if (!vpsOnlineFlag) {
                        std::string lcaUtc = sVal("last_check_at");
                        if (lcaUtc.size() >= 19) {
                            std::tm tmUtc{};
                            if (std::sscanf(lcaUtc.c_str(), "%d-%d-%d %d:%d:%d",
                                            &tmUtc.tm_year, &tmUtc.tm_mon, &tmUtc.tm_mday,
                                            &tmUtc.tm_hour, &tmUtc.tm_min, &tmUtc.tm_sec) == 6) {
                                tmUtc.tm_year -= 1900;
                                tmUtc.tm_mon -= 1;
#ifdef _WIN32
                                std::time_t lcaEpoch = _mkgmtime(&tmUtc);
#else
                                std::time_t lcaEpoch = timegm(&tmUtc);
#endif
                                std::time_t nowEpoch = std::time(nullptr);
                                if (lcaEpoch > 0 && std::llabs(static_cast<long long>(nowEpoch - lcaEpoch)) <= 300) {
                                    vpsOnlineFlag = true;
                                }
                            }
                        }
                    }
                    setVpsOnlineCached(tc, vpsOnlineFlag);

                    // Always merge live telemetry, machine binding, reseller link, chain & drive link from VPS
                    int64_t mappedRid = 0;
                    std::string vpsRcode = sVal("reseller_code");
                    if (!vpsRcode.empty()) {
                        auto rMap = db.queryRow("SELECT id FROM saas_resellers WHERE LOWER(reseller_code) = LOWER(:rc) LIMIT 1", {{":rc", vpsRcode}});
                        if (!rMap.is_null() && rMap.is_object()) mappedRid = rMap.value("id", int64_t(0));
                    } else if (iVal("reseller_id", 0) > 0) {
                        int64_t rawRid = iVal("reseller_id", 0);
                        auto rChk = db.queryRow("SELECT id FROM saas_resellers WHERE id = :id LIMIT 1", {{":id", rawRid}});
                        if (!rChk.is_null()) mappedRid = rawRid;
                    }
                    db.execute(
                        "UPDATE saas_tenants SET "
                        "reseller_id = CASE WHEN :rid > 0 THEN :rid ELSE reseller_id END, "
                        "price_charged = CASE WHEN :pch > 0 THEN :pch ELSE price_charged END, "
                        "chain_id = CASE WHEN :chid > 0 THEN :chid ELSE chain_id END, "
                        "package_download_url = CASE WHEN :purl != '' THEN :purl ELSE package_download_url END, "
                        "package_sha256 = CASE WHEN :psha != '' THEN :psha ELSE package_sha256 END, "
                        "lan_ip = CASE WHEN :lip != '' THEN :lip ELSE lan_ip END, "
                        "wan_ip = CASE WHEN :wip != '' THEN :wip ELSE wan_ip END, "
                        "geo_lat = CASE WHEN :glat != 0 THEN :glat ELSE geo_lat END, "
                        "geo_lng = CASE WHEN :glng != 0 THEN :glng ELSE geo_lng END, "
                        "geo_label = CASE WHEN :glbl != '' THEN :glbl ELSE geo_label END, "
                        "geo_source = CASE WHEN :gsrc != '' THEN :gsrc ELSE geo_source END, "
                        "last_check_at = CASE WHEN :lca != '' THEN :lca ELSE last_check_at END, "
                        "last_check_ip = CASE WHEN :lci != '' THEN :lci ELSE last_check_ip END, "
                        "last_app_version = CASE WHEN :lav != '' THEN :lav ELSE last_app_version END, "
                        "machine_id = CASE WHEN :mid != '' THEN :mid ELSE machine_id END, "
                        "machine_name = CASE WHEN :mnm != '' THEN :mnm ELSE machine_name END, "
                        "machine_bound_at = CASE WHEN :mba != '' THEN :mba ELSE machine_bound_at END "
                        "WHERE id = :id",
                        {
                            {":rid", mappedRid},
                            {":pch", dVal("price_charged", 0.0)},
                            {":chid", iVal("chain_id", 0)},
                            {":purl", sVal("package_download_url")},
                            {":psha", sVal("package_sha256")},
                            {":lip", sVal("lan_ip")},
                            {":wip", sVal("wan_ip")},
                            {":glat", dVal("geo_lat", 0.0)},
                            {":glng", dVal("geo_lng", 0.0)},
                            {":glbl", sVal("geo_label")},
                            {":gsrc", sVal("geo_source", "ip")},
                            {":lca", sVal("last_check_at")},
                            {":lci", sVal("last_check_ip")},
                            {":lav", sVal("last_app_version")},
                            {":mid", sVal("machine_id")},
                            {":mnm", sVal("machine_name")},
                            {":mba", sVal("machine_bound_at")},
                            {":id", exId}
                        }
                    );
                    if (syncPolicyFromVps) {
                        db.execute(
                            "UPDATE saas_tenants SET subscription_status=:sub, approval_status=:ap, expire_date=:ed, "
                            "workflow_stage=:wfs, policy_rev=:pr, updated_at=datetime('now','localtime') WHERE id=:id",
                            {{":sub", vpsSub}, {":ap", vpsAp}, {":ed", vpsExp}, {":wfs", vpsWf}, {":pr", vpsRev}, {":id", exId}}
                        );
                    } else if (vpsProfileNewer && !logoPath.empty() && localLogo.empty()) {
                        db.execute("UPDATE saas_tenants SET logo_path=:lp WHERE id=:id", {{":lp", logoPath}, {":id", exId}});
                    }
                    if (localPolicyDiff) {
                        pushTenantPolicyToVps(db, exId);
                        pushedToVps++;
                    }
                    updated++;
                }
            }
        }
        std::string summary = "Mới " + std::to_string(imported) + ", Cập nhật " + std::to_string(updated) +
                              ", Đẩy VPS " + std::to_string(pushedToVps) + ", Logo " + std::to_string(logosDownloaded) +
                              ", Gói " + std::to_string(plansSynced);
        saveMirrorSetting(db, "cluster_last_mirror_summary", summary);
        return {
            {"success", true},
            {"imported", imported},
            {"updated", updated},
            {"pushed_to_vps", pushedToVps},
            {"logos_downloaded", logosDownloaded},
            {"plans_synced", plansSynced},
            {"last_mirror_summary", summary},
            {"message", "Đồng bộ 2 chiều Local ↔ VPS hoàn tất (" + summary + ")!"}
        };
    };

    // CLU-MIRROR-01: Manual full-mirror trigger (VPS -> Local)
    svr.Post("/api/cluster/mirror_from_vps", [isClusterSa, runMirrorFromVps](const httplib::Request& req, httplib::Response& res) {
        if (!isClusterSa(req)) { sendJson(res, {{"success", false}, {"message", "Unauthorized"}}, 401); return; }
        json out = runMirrorFromVps(false);
        try {
            auto rRows = Database::instance().query("SELECT id FROM saas_resellers");
            for (const auto& rr : rRows) {
                int64_t rid = rr.contains("id") && rr["id"].is_number() ? rr["id"].get<int64_t>() : 0;
                if (rid > 0) pushResellerToVps(Database::instance(), rid);
            }
        } catch (...) {}
        int code = out.value("status_code", out.value("success", false) ? 200 : 500);
        sendJson(res, out, code);
    });

    // CLU-MIRROR-01: Get/Save Auto-Mirror Config (enabled + interval_sec + last_mirror_at)
    svr.Get("/api/cluster/mirror_config", [isClusterSa, loadMirrorConfig](const httplib::Request& req, httplib::Response& res) {
        if (!isClusterSa(req)) { sendJson(res, {{"success", false}, {"message", "Unauthorized"}}, 401); return; }
        json cfg = loadMirrorConfig();
        cfg["success"] = true;
        sendJson(res, cfg);
    });

    svr.Post("/api/cluster/mirror_config", [isClusterSa, loadMirrorConfig, saveMirrorSetting](const httplib::Request& req, httplib::Response& res) {
        if (!isClusterSa(req)) { sendJson(res, {{"success", false}, {"message", "Unauthorized"}}, 401); return; }
        auto& appCfg = SaleApp::Config::AppConfig::instance();
        if (appCfg.isSandboxLab()) { sendJson(res, {{"success", false}, {"message", "Sandbox LAB cô lập khỏi VPS!"}}, 403); return; }
        json body = parseBody(req);
        auto& db = Database::instance();
        if (body.contains("enabled") && body["enabled"].is_boolean()) {
            saveMirrorSetting(db, "auto_mirror_enabled", body["enabled"].get<bool>() ? "1" : "0");
        }
        if (body.contains("interval_sec") && body["interval_sec"].is_number()) {
            int iv = std::max(30, std::min(3600, body["interval_sec"].get<int>()));
            saveMirrorSetting(db, "auto_mirror_interval_sec", std::to_string(iv));
        }
        json cfg = loadMirrorConfig();
        cfg["success"] = true;
        sendJson(res, cfg);
    });

    svr.Post("/api/cluster/sync_pending_from_vps", [isClusterSa, runMirrorFromVps](const httplib::Request& req, httplib::Response& res) {
        if (!isClusterSa(req)) { sendJson(res, {{"success", false}, {"message", "Unauthorized"}}, 401); return; }
        json out = runMirrorFromVps(false);
        int code = out.value("status_code", out.value("success", false) ? 200 : 500);
        sendJson(res, out, code);
    });

    // CLU-MIRROR-01: Start background Auto-Mirror thread on Master Local PROD
    {
        static std::atomic<bool> s_autoMirrorStarted{false};
        auto& cfgInit = SaleApp::Config::AppConfig::instance();
        std::string rInit = cfgInit.getNodeRole();
        if (!cfgInit.isSandboxLab() && rInit != "prod_primary" && rInit != "prod_edge" && !s_autoMirrorStarted.exchange(true)) {
            std::thread([loadMirrorConfig, runMirrorFromVps]() {
                auto lastRun = std::chrono::steady_clock::now();
                while (true) {
                    std::this_thread::sleep_for(std::chrono::seconds(5));
                    try {
                        json mc = loadMirrorConfig();
                        if (!mc.value("enabled", false)) {
                            lastRun = std::chrono::steady_clock::now();
                            continue;
                        }
                        int ivSec = mc.value("interval_sec", 300);
                        auto now = std::chrono::steady_clock::now();
                        auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - lastRun).count();
                        if (elapsed >= ivSec) {
                            lastRun = now;
                            runMirrorFromVps(true);
                        }
                    } catch (...) {}
                }
            }).detach();
        }
    }

    // CLU-AUTH-02: Master Local approves a pending tenant after payment & pushes signed policy to VPS
    svr.Post("/api/cluster/approve_tenant", [isClusterSa](const httplib::Request& req, httplib::Response& res) {
        if (!isClusterSa(req)) { sendJson(res, {{"success", false}, {"message", "Unauthorized"}}, 401); return; }
        auto& db = Database::instance();
        json body = parseBody(req);
        int64_t tid = body.contains("tenant_id") && body["tenant_id"].is_number() ? body["tenant_id"].get<int64_t>() : 0;
        if (tid <= 0) { sendJson(res, {{"success", false}, {"message", "Thiếu tenant_id"}}, 400); return; }
        auto tRow = db.queryRow("SELECT id, tenant_code, store_name, subscription_status FROM saas_tenants WHERE id = :id LIMIT 1", {{":id", tid}});
        if (tRow.is_null()) { sendJson(res, {{"success", false}, {"message", "Không tìm thấy cửa hàng!"}}, 404); return; }
        db.execute(
            "UPDATE saas_tenants SET approval_status = 'approved', subscription_status = 'active', payment_confirmed = 1, "
            "workflow_stage = 'active', updated_at = datetime('now') WHERE id = :id",
            {{":id", tid}}
        );
        pushTenantPolicyToVps(db, tid);
        sendJson(res, {{"success", true}, {"message", "Đã duyệt cửa hàng và đồng bộ Policy lên VPS!"}});
    });

    // =========================================================================
    // PARTNER PORTAL AUTHENTICATION (/api/partner/auth)
    // =========================================================================
}

} // namespace SaleApp::Backend::MasterDetail
