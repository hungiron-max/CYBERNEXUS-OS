#pragma once

#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>
#include "httplib.h"
#include "db.hpp"
#include "auth.hpp"
#include "license_crypto.hpp"
#include "ConfigManager.hpp"
#include "master_tunnel.h"

namespace SaleApp::Backend::MasterCluster {

namespace fs = std::filesystem;
using json = nlohmann::json;

inline std::recursive_mutex& clusterMutex() {
    static std::recursive_mutex mtx;
    return mtx;
}

inline std::string& lastSyncAtRef() {
    static std::string s;
    return s;
}

inline std::string& lastSyncSummaryRef() {
    static std::string s;
    return s;
}

inline std::string nowLocalTimestamp() {
    std::time_t t = std::time(nullptr);
    std::tm tmBuf{};
#ifdef _WIN32
    localtime_s(&tmBuf, &t);
#else
    localtime_r(&t, &tmBuf);
#endif
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d",
                  tmBuf.tm_year + 1900, tmBuf.tm_mon + 1, tmBuf.tm_mday,
                  tmBuf.tm_hour, tmBuf.tm_min, tmBuf.tm_sec);
    return std::string(buf);
}

inline bool isWriteBlockedByDrStandby() {
    auto& cfg = SaleApp::Config::AppConfig::instance();
    return cfg.getActiveDbProfile() == "dr_vault" && !cfg.isEmergencyTakeover();
}

inline std::string fileSha256(const fs::path& p) {
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs) return "";
    std::string bytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    return AuthService::sha256(bytes);
}

inline void ensureMasterDbSchema(Database& db) {
    try {
        auto cols = db.query("PRAGMA table_info(saas_tenants)");
        auto hasCol = [&](const std::string& name) {
            for (const auto& c : cols) {
                if (c.value("name", "") == name) return true;
            }
            return false;
        };
        const std::pair<const char*, const char*> extraCols[] = {
            {"reseller_id", "INTEGER DEFAULT 0"},
            {"price_charged", "REAL DEFAULT 0.0"},
            {"blocked_modules", "TEXT DEFAULT '[]'"},
            {"card_fee_percent", "REAL DEFAULT 0.0"},
            {"lan_ip", "TEXT DEFAULT ''"},
            {"wan_ip", "TEXT DEFAULT ''"},
            {"geo_lat", "REAL DEFAULT 0"},
            {"geo_lng", "REAL DEFAULT 0"},
            {"geo_label", "TEXT DEFAULT ''"},
            {"geo_source", "TEXT DEFAULT 'ip'"},
            {"default_pin_sha256", "TEXT DEFAULT ''"},
            {"default_pin_enc", "TEXT DEFAULT ''"},
            {"pin_reset_pending", "INTEGER DEFAULT 0"},
            {"legal_entity_name", "TEXT DEFAULT ''"},
            {"tax_id_or_cccd", "TEXT DEFAULT ''"},
            {"representative_role", "TEXT DEFAULT 'Chủ hộ kinh doanh'"},
            {"billing_address", "TEXT DEFAULT ''"},
            {"workflow_stage", "TEXT DEFAULT 'pending_contract'"},
            {"payment_confirmed", "INTEGER DEFAULT 0"},
            {"payment_confirmed_by", "TEXT DEFAULT ''"},
            {"payment_confirmed_at", "TEXT DEFAULT ''"},
            {"trial_started_at", "TEXT DEFAULT ''"},
            {"handover_at", "TEXT DEFAULT ''"},
            {"warranty_until", "TEXT DEFAULT ''"},
            {"workflow_override", "INTEGER DEFAULT 0"},
            {"deleted_at", "TEXT DEFAULT ''"},
            {"deleted_reason", "TEXT DEFAULT ''"},
            {"mysql_backup_enabled", "INTEGER DEFAULT 0"},
            {"mysql_schema", "TEXT DEFAULT ''"},
            {"mysql_user", "TEXT DEFAULT ''"},
            {"last_mysql_sync_at", "TEXT DEFAULT ''"},
            {"last_mysql_sync_status", "TEXT DEFAULT ''"},
            {"last_mysql_sync_summary", "TEXT DEFAULT ''"},
            {"last_slave_db_stats", "TEXT DEFAULT ''"},
            {"hardware_factors_json", "TEXT DEFAULT '[]'"},
            {"machine_reset_pending", "INTEGER DEFAULT 0"},
            {"policy_rev", "INTEGER DEFAULT 1"},
            {"approval_status", "TEXT DEFAULT 'approved'"},
            {"env_tag", "TEXT DEFAULT 'production'"}
        };
        for (const auto& [col, def] : extraCols) {
            if (!hasCol(col)) {
                try { db.execute(std::string("ALTER TABLE saas_tenants ADD COLUMN ") + col + " " + def); } catch (...) {}
            }
        }
        try {
            db.execute(R"(
                CREATE TABLE IF NOT EXISTS cluster_outbox (
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    tenant_code TEXT NOT NULL,
                    endpoint TEXT NOT NULL,
                    payload_json TEXT NOT NULL,
                    status TEXT DEFAULT 'pending',
                    attempts INTEGER DEFAULT 0,
                    last_error TEXT DEFAULT '',
                    created_at TEXT DEFAULT (datetime('now','localtime')),
                    sent_at TEXT DEFAULT ''
                )
            )");
            db.execute("UPDATE saas_tenants SET env_tag = 'demo' WHERE UPPER(tenant_code) = 'GP001' AND (env_tag IS NULL OR env_tag = '' OR env_tag = 'production')");
        } catch (...) {}
    } catch (...) {}
}

inline httplib::Headers buildSignedHeaders(const std::string& method, const std::string& path, const std::string& body) {
    std::string ts = std::to_string(static_cast<int64_t>(std::time(nullptr)));
    std::string bodyHash = AuthService::sha256(body);
    std::string canon = "CBNX_CLUSTER_V1|" + method + "|" + path + "|" + ts + "|" + bodyHash;
    std::string sig = SaleApp::LicenseCrypto::signLicensePayload(canon);
    return {
        {"X-Cluster-Ts", ts},
        {"X-Cluster-Body-Sha256", bodyHash},
        {"X-Cluster-Sig", sig}
    };
}

inline bool verifySignedHeaders(const httplib::Request& req, const std::string& path) {
    if (!req.has_header("X-Cluster-Ts") || !req.has_header("X-Cluster-Sig")) return false;
    std::string tsStr = req.get_header_value("X-Cluster-Ts");
    std::string sig = req.get_header_value("X-Cluster-Sig");
    int64_t ts = 0;
    try { ts = std::stoll(tsStr); } catch (...) { return false; }
    int64_t nowT = static_cast<int64_t>(std::time(nullptr));
    if (std::llabs(nowT - ts) > 300) return false;
    std::string bodyHash = AuthService::sha256(req.body);
    std::string canon = "CBNX_CLUSTER_V1|" + req.method + "|" + path + "|" + tsStr + "|" + bodyHash;
    return SaleApp::LicenseCrypto::verifyLicensePayload(canon, sig);
}

inline void readOtaMeta(const fs::path& baseDir, std::string& outVer, std::string& outZipSha, size_t& outZipSize, bool& outHasRollback) {
    outVer = "—";
    outZipSha = "";
    outZipSize = 0;
    outHasRollback = false;
    std::error_code ec;
    fs::path updDir = baseDir / "updates";
    fs::path manPath = updDir / "manifest.json";
    fs::path zipPath = updDir / "patch_latest.zip";
    if (fs::exists(manPath, ec)) {
        std::ifstream ifs(manPath, std::ios::binary);
        json m = json::parse(ifs, nullptr, false);
        if (m.is_object()) {
            outVer = m.value("version", m.value("latest_version", "—"));
        }
    }
    if (fs::exists(zipPath, ec)) {
        outZipSize = static_cast<size_t>(fs::file_size(zipPath, ec));
        outZipSha = fileSha256(zipPath);
    }
    outHasRollback = fs::exists(updDir / "archive" / "rollback_latest" / "patch_latest.zip", ec)
                  && fs::exists(updDir / "archive" / "rollback_latest" / "manifest.json", ec);
}

inline size_t countFilesRecursive(const fs::path& dir) {
    std::error_code ec;
    if (!fs::exists(dir, ec)) return 0;
    size_t cnt = 0;
    for (const auto& entry : fs::recursive_directory_iterator(dir, ec)) {
        if (entry.is_regular_file(ec)) cnt++;
    }
    return cnt;
}

inline json buildNodeStatusJson() {
    auto& cfg = SaleApp::Config::AppConfig::instance();
    auto& db = Database::instance();
    fs::path baseDir = cfg.getBaseDir();
    std::error_code ec;

    int64_t tenantCount = 0;
    try {
        auto sc = db.queryScalar("SELECT COUNT(*) FROM saas_tenants WHERE subscription_status != 'deleted'");
        if (sc.is_number()) tenantCount = sc.get<int64_t>();
    } catch (...) {}

    int64_t onlineStores = 0;
    try {
        auto list = db.query("SELECT id FROM saas_tenants WHERE subscription_status != 'deleted'");
        for (const auto& row : list) {
            int64_t tid = row.value("id", int64_t(0));
            if (tid > 0 && StoreTunnelManager::instance().isStoreOnline(tid)) {
                onlineStores++;
            }
        }
    } catch (...) {}

    size_t dbSize = fs::exists(cfg.getDatabasePath(), ec) ? static_cast<size_t>(fs::file_size(cfg.getDatabasePath(), ec)) : 0;
    std::string otaVer, otaSha;
    size_t otaSize = 0;
    bool hasRollback = false;
    readOtaMeta(baseDir, otaVer, otaSha, otaSize, hasRollback);

    size_t backupFiles = countFilesRecursive(baseDir / "backups") + countFilesRecursive(baseDir / "dr_backups");
    size_t pkgFiles = countFilesRecursive(baseDir / "packages") + countFilesRecursive(baseDir / "dr_packages");

    int64_t outboxPending = 0, pendingApprovals = 0;
    try {
        auto ob = db.queryScalar("SELECT COUNT(*) FROM cluster_outbox WHERE status = 'pending'");
        if (ob.is_number()) outboxPending = ob.get<int64_t>();
    } catch (...) {}
    try {
        auto pa = db.queryScalar("SELECT COUNT(*) FROM saas_tenants WHERE approval_status = 'pending_approval' AND subscription_status != 'deleted'");
        if (pa.is_number()) pendingApprovals = pa.get<int64_t>();
    } catch (...) {}

    std::lock_guard<std::recursive_mutex> lk(clusterMutex());
    return {
        {"node_role", cfg.getNodeRole()},
        {"is_sandbox_lab", cfg.isSandboxLab()},
        {"bind_host", cfg.getBindHost()},
        {"bind_port", cfg.getBindPort()},
        {"active_db_profile", cfg.getActiveDbProfile()},
        {"emergency_takeover", cfg.isEmergencyTakeover()},
        {"write_blocked", isWriteBlockedByDrStandby()},
        {"db_path", cfg.getDatabasePath().filename().string()},
        {"db_size_bytes", dbSize},
        {"tenant_count", tenantCount},
        {"online_stores", onlineStores},
        {"outbox_pending_count", outboxPending},
        {"pending_approval_count", pendingApprovals},
        {"ota_version", otaVer},
        {"ota_sha256", otaSha},
        {"ota_size_bytes", otaSize},
        {"has_rollback", hasRollback},
        {"backup_files_count", backupFiles},
        {"package_files_count", pkgFiles},
        {"vps_master_url", cfg.getVpsMasterUrl()},
        {"cluster_auto_sync", cfg.isClusterAutoSync()},
        {"last_sync_at", lastSyncAtRef()},
        {"last_sync_summary", lastSyncSummaryRef()},
        {"server_time", static_cast<int64_t>(std::time(nullptr))}
    };
}

inline bool isSafeRelativeSubpath(const std::string& rel) {
    if (rel.empty() || rel.find("..") != std::string::npos) return false;
    if (rel.front() == '/' || rel.front() == '\\' || rel.find(':') != std::string::npos) return false;
    for (const char* prefix : {"backups/", "packages/", "uploads/"}) {
        if (rel.rfind(prefix, 0) == 0) return true;
    }
    return false;
}

inline void registerClusterRoutes(httplib::Server& svr, const std::function<bool(const httplib::Request&)>& isSaAuthorized) {
    auto replyJson = [](httplib::Response& res, const json& j, int status = 200) {
        res.status = status;
        res.set_content(j.dump(), "application/json; charset=utf-8");
    };

    // 1. Local Dashboard status (+ optional live probe of remote VPS node)
    svr.Get("/api/cluster/status", [isSaAuthorized, replyJson](const httplib::Request& req, httplib::Response& res) {
        if (!isSaAuthorized(req)) { replyJson(res, {{"success", false}, {"message", "Unauthorized"}}, 401); return; }
        json localSt = buildNodeStatusJson();
        json out = {{"success", true}, {"local", localSt}, {"vps", nullptr}};

        std::string vpsUrl = SaleApp::Config::AppConfig::instance().getVpsMasterUrl();
        bool queryVps = req.has_param("query_vps") && req.get_param_value("query_vps") == "1";
        if (queryVps && !vpsUrl.empty()) {
            try {
                auto t0 = std::chrono::steady_clock::now();
                httplib::Client cli(vpsUrl);
                cli.set_connection_timeout(3, 0);
                cli.set_read_timeout(5, 0);
                auto hdrs = buildSignedHeaders("GET", "/api/cluster/remote_status", "");
                auto r = cli.Get("/api/cluster/remote_status", hdrs);
                auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
                if (r && r->status == 200) {
                    json rj = json::parse(r->body, nullptr, false);
                    if (rj.is_object() && rj.value("success", false)) {
                        json vpsNode = rj.value("node", json::object());
                        vpsNode["online"] = true;
                        vpsNode["latency_ms"] = ms;
                        out["vps"] = vpsNode;
                    } else {
                        out["vps"] = {{"online", false}, {"error", "Invalid remote response"}, {"latency_ms", ms}};
                    }
                } else {
                    out["vps"] = {{"online", false}, {"error", r ? ("HTTP " + std::to_string(r->status)) : "Unreachable"}, {"latency_ms", ms}};
                }
            } catch (const std::exception& e) {
                out["vps"] = {{"online", false}, {"error", e.what()}};
            }
        }
        replyJson(res, out);
    });

    // 2. Remote node health probe (ECDSA Cluster Auth OR SuperAdmin)
    svr.Get("/api/cluster/remote_status", [isSaAuthorized, replyJson](const httplib::Request& req, httplib::Response& res) {
        if (!verifySignedHeaders(req, "/api/cluster/remote_status") && !isSaAuthorized(req)) {
            replyJson(res, {{"success", false}, {"message", "Cluster ECDSA auth failed"}}, 403);
            return;
        }
        replyJson(res, {{"success", true}, {"node", buildNodeStatusJson()}});
    });

    // 3. Save Cluster configuration (VPS URL, role, auto-sync, emergency takeover)
    svr.Post("/api/cluster/config", [isSaAuthorized, replyJson](const httplib::Request& req, httplib::Response& res) {
        if (!isSaAuthorized(req)) { replyJson(res, {{"success", false}, {"message", "Unauthorized"}}, 401); return; }
        json body = json::parse(req.body, nullptr, false);
        if (!body.is_object()) { replyJson(res, {{"success", false}, {"message", "Invalid JSON"}}, 400); return; }

        auto& cfg = SaleApp::Config::AppConfig::instance();
        std::string vpsUrl = body.contains("vps_master_url") && body["vps_master_url"].is_string()
            ? body["vps_master_url"].get<std::string>() : cfg.getVpsMasterUrl();
        while (!vpsUrl.empty() && vpsUrl.back() == '/') vpsUrl.pop_back();
        std::string role = body.value("node_role", cfg.getNodeRole());
        bool autoSync = body.value("cluster_auto_sync", cfg.isClusterAutoSync());
        bool takeover = body.value("emergency_takeover", cfg.isEmergencyTakeover());

        if (!cfg.persistClusterConfig(role, cfg.getActiveDbProfile(), vpsUrl, autoSync, takeover)) {
            replyJson(res, {{"success", false}, {"message", "Không lưu được config.json"}}, 500);
            return;
        }
        replyJson(res, {{"success", true}, {"message", "Đã lưu cấu hình cụm Dual-Master!"}, {"local", buildNodeStatusJson()}});
    });

    // 4. Switch Local Database Profile live (tech_lab <-> dr_vault <-> prod_live)
    svr.Post("/api/cluster/switch_profile", [isSaAuthorized, replyJson](const httplib::Request& req, httplib::Response& res) {
        if (!isSaAuthorized(req)) { replyJson(res, {{"success", false}, {"message", "Unauthorized"}}, 401); return; }
        json body = json::parse(req.body, nullptr, false);
        std::string target = body.is_object() ? body.value("profile", "") : "";
        if (target != "tech_lab" && target != "dr_vault" && target != "prod_live") {
            replyJson(res, {{"success", false}, {"message", "Profile DB không hợp lệ (chọn tech_lab, dr_vault hoặc prod_live)"}}, 400);
            return;
        }

        auto& cfg = SaleApp::Config::AppConfig::instance();
        fs::path newDb = cfg.getProfileDbPath(target);
        std::error_code ec;
        if (!fs::exists(newDb, ec)) {
            fs::path seed = cfg.getProfileDbPath("prod_live");
            if (fs::exists(seed, ec)) {
                fs::copy_file(seed, newDb, ec);
            }
        }

        std::lock_guard<std::recursive_mutex> lk(clusterMutex());
        Database::instance().close();
        if (!Database::instance().open(newDb.string())) {
            Database::instance().open(cfg.getDatabasePath().string());
            replyJson(res, {{"success", false}, {"message", "Không thể mở tệp DB mới: " + newDb.string()}}, 500);
            return;
        }
        cfg.setDbPath(newDb);
        ensureMasterDbSchema(Database::instance());
        bool takeover = (target == "dr_vault") ? cfg.isEmergencyTakeover() : false;
        cfg.persistClusterConfig(cfg.getNodeRole(), target, cfg.getVpsMasterUrl(), cfg.isClusterAutoSync(), takeover);

        replyJson(res, {
            {"success", true},
            {"message", "Đã chuyển sang DB Profile [" + target + "] thành công (" + newDb.filename().string() + ")!"},
            {"local", buildNodeStatusJson()}
        });
    });

    // 5. Export consistent SQLite snapshot (ECDSA Cluster Auth)
    svr.Post("/api/cluster/export_snapshot", [isSaAuthorized, replyJson](const httplib::Request& req, httplib::Response& res) {
        if (!verifySignedHeaders(req, "/api/cluster/export_snapshot") && !isSaAuthorized(req)) {
            replyJson(res, {{"success", false}, {"message", "Cluster ECDSA auth failed"}}, 403);
            return;
        }
        auto& cfg = SaleApp::Config::AppConfig::instance();
        fs::path tmpSnap = cfg.getBaseDir() / "database" / ("cluster_snap_" + std::to_string(std::time(nullptr)) + ".db");
        std::error_code ec;
        fs::remove(tmpSnap, ec);

        sqlite3* srcDb = Database::instance().getHandle();
        sqlite3* dstDb = nullptr;
        if (!srcDb || sqlite3_open(tmpSnap.string().c_str(), &dstDb) != SQLITE_OK) {
            if (dstDb) sqlite3_close(dstDb);
            replyJson(res, {{"success", false}, {"message", "Không thể tạo snapshot SQLite"}}, 500);
            return;
        }
        sqlite3_backup* bkp = sqlite3_backup_init(dstDb, "main", srcDb, "main");
        if (!bkp) {
            sqlite3_close(dstDb);
            fs::remove(tmpSnap, ec);
            replyJson(res, {{"success", false}, {"message", "sqlite3_backup_init thất bại"}}, 500);
            return;
        }
        sqlite3_backup_step(bkp, -1);
        sqlite3_backup_finish(bkp);
        sqlite3_close(dstDb);

        std::ifstream ifs(tmpSnap, std::ios::binary);
        std::string payload((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        ifs.close();
        fs::remove(tmpSnap, ec);

        res.set_header("X-Snapshot-Sha256", AuthService::sha256(payload));
        res.status = 200;
        res.set_content(payload, "application/octet-stream");
    });

    // 6. List incremental files (backups/, packages/, uploads/) for 100% DR sync
    svr.Get("/api/cluster/manifest_files", [isSaAuthorized, replyJson](const httplib::Request& req, httplib::Response& res) {
        if (!verifySignedHeaders(req, "/api/cluster/manifest_files") && !isSaAuthorized(req)) {
            replyJson(res, {{"success", false}, {"message", "Cluster ECDSA auth failed"}}, 403);
            return;
        }
        fs::path baseDir = SaleApp::Config::AppConfig::instance().getBaseDir();
        json files = json::array();
        std::error_code ec;
        for (const char* folder : {"backups", "packages", "uploads"}) {
            fs::path root = baseDir / folder;
            if (!fs::exists(root, ec)) continue;
            for (const auto& entry : fs::recursive_directory_iterator(root, ec)) {
                if (!entry.is_regular_file(ec)) continue;
                std::string rel = fs::relative(entry.path(), baseDir, ec).generic_string();
                if (!isSafeRelativeSubpath(rel)) continue;
                files.push_back({
                    {"rel", rel},
                    {"size", static_cast<size_t>(entry.file_size(ec))},
                    {"sha256", fileSha256(entry.path())}
                });
            }
        }
        replyJson(res, {{"success", true}, {"files", files}});
    });

    // 7. Download one file from backups/packages/uploads
    svr.Get("/api/cluster/file", [isSaAuthorized, replyJson](const httplib::Request& req, httplib::Response& res) {
        if (!verifySignedHeaders(req, "/api/cluster/file") && !isSaAuthorized(req)) {
            replyJson(res, {{"success", false}, {"message", "Cluster ECDSA auth failed"}}, 403);
            return;
        }
        std::string rel = req.has_param("rel") ? req.get_param_value("rel") : "";
        if (!isSafeRelativeSubpath(rel)) { replyJson(res, {{"success", false}, {"message", "Invalid path"}}, 400); return; }
        fs::path baseDir = SaleApp::Config::AppConfig::instance().getBaseDir();
        std::error_code ec;
        fs::path full = fs::weakly_canonical(baseDir / fs::u8path(rel), ec);
        fs::path baseCan = fs::weakly_canonical(baseDir, ec);
        if (ec || full.string().rfind(baseCan.string(), 0) != 0 || !fs::exists(full, ec)) {
            replyJson(res, {{"success", false}, {"message", "Not found"}}, 404);
            return;
        }
        std::ifstream ifs(full, std::ios::binary);
        std::string bytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        res.status = 200;
        res.set_content(bytes, "application/octet-stream");
    });

    // 8. Pull 100% DR Backup (DB -> master_dr_vault.db + incremental backups/packages/uploads) from VPS
    svr.Post("/api/cluster/pull_backup", [isSaAuthorized, replyJson](const httplib::Request& req, httplib::Response& res) {
        if (!isSaAuthorized(req)) { replyJson(res, {{"success", false}, {"message", "Unauthorized"}}, 401); return; }
        auto& cfg = SaleApp::Config::AppConfig::instance();
        std::string vpsUrl = cfg.getVpsMasterUrl();
        if (vpsUrl.empty()) {
            replyJson(res, {{"success", false}, {"message", "Chưa cấu hình địa chỉ VPS Master URL!"}}, 400);
            return;
        }

        try {
            httplib::Client cli(vpsUrl);
            cli.set_connection_timeout(5, 0);
            cli.set_read_timeout(60, 0);

            auto snapHdrs = buildSignedHeaders("POST", "/api/cluster/export_snapshot", "");
            auto snapRes = cli.Post("/api/cluster/export_snapshot", snapHdrs, "", "application/json");
            if (!snapRes || snapRes->status != 200 || snapRes->body.empty()) {
                replyJson(res, {{"success", false}, {"message", "Không tải được snapshot DB từ VPS (" + (snapRes ? std::to_string(snapRes->status) : "TIMEOUT") + ")"}}, 502);
                return;
            }
            std::string expSha = snapRes->get_header_value("X-Snapshot-Sha256");
            if (!expSha.empty() && AuthService::sha256(snapRes->body) != expSha) {
                replyJson(res, {{"success", false}, {"message", "Checksum snapshot DB từ VPS không khớp!"}}, 502);
                return;
            }

            fs::path drDb = cfg.getProfileDbPath("dr_vault");
            fs::path drTmp = drDb.string() + ".tmp";
            {
                std::ofstream ofs(drTmp, std::ios::binary | std::ios::trunc);
                ofs.write(snapRes->body.data(), static_cast<std::streamsize>(snapRes->body.size()));
            }

            {
                std::lock_guard<std::recursive_mutex> lk(clusterMutex());
                bool isDrActive = (cfg.getActiveDbProfile() == "dr_vault");
                if (isDrActive) Database::instance().close();
                std::error_code ec;
                fs::remove(drDb.string() + "-wal", ec);
                fs::remove(drDb.string() + "-shm", ec);
                fs::rename(drTmp, drDb, ec);
                if (ec) {
                    fs::copy_file(drTmp, drDb, fs::copy_options::overwrite_existing, ec);
                    fs::remove(drTmp, ec);
                }
                if (isDrActive) {
                    Database::instance().open(drDb.string());
                    ensureMasterDbSchema(Database::instance());
                }
            }

            // Incremental file sync for backups/, packages/, uploads/
            int pulledFiles = 0, skippedFiles = 0;
            auto manHdrs = buildSignedHeaders("GET", "/api/cluster/manifest_files", "");
            auto manRes = cli.Get("/api/cluster/manifest_files", manHdrs);
            if (manRes && manRes->status == 200) {
                json mj = json::parse(manRes->body, nullptr, false);
                if (mj.is_object() && mj.contains("files") && mj["files"].is_array()) {
                    fs::path baseDir = cfg.getBaseDir();
                    std::error_code ec;
                    for (const auto& f : mj["files"]) {
                        std::string rel = f.value("rel", "");
                        std::string rSha = f.value("sha256", "");
                        if (!isSafeRelativeSubpath(rel)) continue;
                        std::string drRel = "dr_" + rel; // dr_backups/..., dr_packages/..., dr_uploads/...
                        fs::path dstPath = baseDir / fs::u8path(drRel);
                        if (fs::exists(dstPath, ec) && !rSha.empty() && fileSha256(dstPath) == rSha) {
                            skippedFiles++;
                            continue;
                        }
                        fs::create_directories(dstPath.parent_path(), ec);
                        auto fHdrs = buildSignedHeaders("GET", "/api/cluster/file", "");
                        std::string qPath = "/api/cluster/file?rel=" + httplib::detail::encode_url(rel);
                        auto fr = cli.Get(qPath.c_str(), fHdrs);
                        if (fr && fr->status == 200) {
                            std::ofstream fofs(dstPath, std::ios::binary | std::ios::trunc);
                            fofs.write(fr->body.data(), static_cast<std::streamsize>(fr->body.size()));
                            pulledFiles++;
                        }
                    }
                }
            }

            std::string summary = "DB (" + std::to_string(snapRes->body.size() / 1024) + " KB) + "
                                + std::to_string(pulledFiles) + " tệp mới (" + std::to_string(skippedFiles) + " tệp giữ nguyên)";
            {
                std::lock_guard<std::recursive_mutex> lk(clusterMutex());
                lastSyncAtRef() = nowLocalTimestamp();
                lastSyncSummaryRef() = summary;
            }
            replyJson(res, {{"success", true}, {"message", "Đã đồng bộ Backup 100% từ VPS về Local DR Vault: " + summary}, {"local", buildNodeStatusJson()}});
        } catch (const std::exception& e) {
            replyJson(res, {{"success", false}, {"message", std::string("Lỗi đồng bộ VPS: ") + e.what()}}, 500);
        }
    });

    // 9. Receive signed OTA package on VPS (ECDSA Cluster Auth)
    svr.Post("/api/cluster/receive_ota", [isSaAuthorized, replyJson](const httplib::Request& req, httplib::Response& res) {
        if (!verifySignedHeaders(req, "/api/cluster/receive_ota") && !isSaAuthorized(req)) {
            replyJson(res, {{"success", false}, {"message", "Cluster ECDSA auth failed"}}, 403);
            return;
        }
        std::string ver = req.has_header("X-Ota-Version") ? req.get_header_value("X-Ota-Version") : "";
        std::string zipSha = req.has_header("X-Ota-Zip-Sha256") ? req.get_header_value("X-Ota-Zip-Sha256") : "";
        std::string manB64 = req.has_header("X-Ota-Manifest-Json") ? req.get_header_value("X-Ota-Manifest-Json") : "";
        if (req.body.empty() || zipSha.empty() || manB64.empty() || AuthService::sha256(req.body) != zipSha) {
            replyJson(res, {{"success", false}, {"message", "Gói OTA không hợp lệ hoặc sai SHA-256!"}}, 400);
            return;
        }
        json manCheck = json::parse(manB64, nullptr, false);
        if (!manCheck.is_object()) {
            replyJson(res, {{"success", false}, {"message", "manifest.json không hợp lệ!"}}, 400);
            return;
        }

        fs::path updDir = SaleApp::Config::AppConfig::instance().getBaseDir() / "updates";
        fs::path rbDir = updDir / "archive" / "rollback_latest";
        std::error_code ec;
        fs::create_directories(updDir, ec);
        fs::create_directories(rbDir, ec);

        // Save previous version for 1-Click Rollback
        if (fs::exists(updDir / "patch_latest.zip", ec)) {
            fs::copy_file(updDir / "patch_latest.zip", rbDir / "patch_latest.zip", fs::copy_options::overwrite_existing, ec);
        }
        if (fs::exists(updDir / "manifest.json", ec)) {
            fs::copy_file(updDir / "manifest.json", rbDir / "manifest.json", fs::copy_options::overwrite_existing, ec);
        }

        {
            std::ofstream zf(updDir / "patch_latest.zip", std::ios::binary | std::ios::trunc);
            zf.write(req.body.data(), static_cast<std::streamsize>(req.body.size()));
        }
        {
            std::ofstream mf(updDir / "manifest.json", std::ios::binary | std::ios::trunc);
            mf << manCheck.dump(2) << "\n";
        }

        replyJson(res, {{"success", true}, {"message", "VPS đã nhận & kích hoạt bản phát hành OTA v" + ver + " (đã sao lưu bản cũ để Rollback)."}, {"node", buildNodeStatusJson()}});
    });

    // 10. Push local updates/ OTA package to VPS (1-Click Release)
    svr.Post("/api/cluster/push_ota", [isSaAuthorized, replyJson](const httplib::Request& req, httplib::Response& res) {
        if (!isSaAuthorized(req)) { replyJson(res, {{"success", false}, {"message", "Unauthorized"}}, 401); return; }
        auto& cfg = SaleApp::Config::AppConfig::instance();
        std::string vpsUrl = cfg.getVpsMasterUrl();
        if (vpsUrl.empty()) {
            replyJson(res, {{"success", false}, {"message", "Chưa cấu hình địa chỉ VPS Master URL!"}}, 400);
            return;
        }
        fs::path updDir = cfg.getBaseDir() / "updates";
        fs::path manPath = updDir / "manifest.json";
        fs::path zipPath = updDir / "patch_latest.zip";
        std::error_code ec;
        if (!fs::exists(manPath, ec) || !fs::exists(zipPath, ec)) {
            replyJson(res, {{"success", false}, {"message", "Không tìm thấy updates/manifest.json hoặc updates/patch_latest.zip trên Local!"}}, 404);
            return;
        }
        std::ifstream mfs(manPath, std::ios::binary);
        json man = json::parse(mfs, nullptr, false);
        if (!man.is_object()) { replyJson(res, {{"success", false}, {"message", "manifest.json trên Local bị lỗi!"}}, 400); return; }
        std::string ver = man.value("version", man.value("latest_version", "unknown"));

        std::ifstream zfs(zipPath, std::ios::binary);
        std::string zipBytes((std::istreambuf_iterator<char>(zfs)), std::istreambuf_iterator<char>());
        std::string zipSha = AuthService::sha256(zipBytes);

        httplib::Headers hdrs = buildSignedHeaders("POST", "/api/cluster/receive_ota", zipBytes);
        hdrs.emplace("X-Ota-Version", ver);
        hdrs.emplace("X-Ota-Zip-Sha256", zipSha);
        hdrs.emplace("X-Ota-Manifest-Json", man.dump());

        httplib::Client cli(vpsUrl);
        cli.set_connection_timeout(5, 0);
        cli.set_read_timeout(120, 0);
        auto r = cli.Post("/api/cluster/receive_ota", hdrs, zipBytes, "application/octet-stream");
        if (!r || r->status != 200) {
            std::string errMsg = r ? r->body : "Không kết nối được VPS";
            replyJson(res, {{"success", false}, {"message", "Đẩy OTA lên VPS thất bại: " + errMsg}}, 502);
            return;
        }
        json rj = json::parse(r->body, nullptr, false);
        replyJson(res, rj.is_object() ? rj : json({{"success", true}, {"message", "Đã đẩy OTA lên VPS!"}}));
    });

    // 11. Rollback OTA on current node (or proxy to VPS if remote=1)
    svr.Post("/api/cluster/rollback_ota", [isSaAuthorized, replyJson](const httplib::Request& req, httplib::Response& res) {
        bool clusterAuth = verifySignedHeaders(req, "/api/cluster/rollback_ota");
        if (!clusterAuth && !isSaAuthorized(req)) {
            replyJson(res, {{"success", false}, {"message", "Unauthorized"}}, 401);
            return;
        }
        json body = json::parse(req.body, nullptr, false);
        if (!clusterAuth && body.is_object() && body.value("remote", false)) {
            std::string vpsUrl = SaleApp::Config::AppConfig::instance().getVpsMasterUrl();
            if (vpsUrl.empty()) { replyJson(res, {{"success", false}, {"message", "Chưa cấu hình VPS URL!"}}, 400); return; }
            httplib::Client cli(vpsUrl);
            cli.set_connection_timeout(5, 0);
            cli.set_read_timeout(20, 0);
            auto hdrs = buildSignedHeaders("POST", "/api/cluster/rollback_ota", "{}");
            auto r = cli.Post("/api/cluster/rollback_ota", hdrs, "{}", "application/json");
            if (!r || r->status != 200) {
                replyJson(res, {{"success", false}, {"message", "Rollback VPS thất bại"}}, 502);
                return;
            }
            json rj = json::parse(r->body, nullptr, false);
            replyJson(res, rj.is_object() ? rj : json({{"success", true}}));
            return;
        }

        fs::path updDir = SaleApp::Config::AppConfig::instance().getBaseDir() / "updates";
        fs::path rbDir = updDir / "archive" / "rollback_latest";
        std::error_code ec;
        if (!fs::exists(rbDir / "patch_latest.zip", ec) || !fs::exists(rbDir / "manifest.json", ec)) {
            replyJson(res, {{"success", false}, {"message", "Chưa có bản OTA lưu trữ trước đó để Rollback!"}}, 404);
            return;
        }
        fs::copy_file(rbDir / "patch_latest.zip", updDir / "patch_latest.zip", fs::copy_options::overwrite_existing, ec);
        fs::copy_file(rbDir / "manifest.json", updDir / "manifest.json", fs::copy_options::overwrite_existing, ec);
        replyJson(res, {{"success", true}, {"message", "Đã Rollback bản vá OTA về phiên bản trước đó!"}, {"node", buildNodeStatusJson()}});
    });
}

} // namespace SaleApp::Backend::MasterCluster
