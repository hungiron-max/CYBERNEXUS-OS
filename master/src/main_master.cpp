#include <iostream>
#include <fstream>
#include <filesystem>
#include <csignal>
#include "httplib.h"
#include "db.hpp"
#include "auth.hpp"
#include "license.hpp"
#include "license_crypto.hpp"
#include "master_handlers.hpp"
#include "master_tunnel.h"
#include "master_local_ssl.hpp"
#include "ConfigManager.hpp"
#include <thread>

namespace fs = std::filesystem;
using namespace SaleApp::Backend;
using namespace SaleApp::Config;

static httplib::Server* g_server = nullptr;
#ifdef CPPHTTPLIB_OPENSSL_SUPPORT
static httplib::SSLServer* g_https_server = nullptr;
#endif

void signalHandler(int signum) {
    std::cout << "\n[Master] Nhan tin hieu dung (" << signum << "), dang dong may chu an toan..." << std::endl;
    StoreTunnelManager::instance().requestShutdown();
    if (g_server) g_server->stop();
#ifdef CPPHTTPLIB_OPENSSL_SUPPORT
    if (g_https_server) g_https_server->stop();
#endif
    Database::instance().close();
    std::cout << "[Master] May chu Master da dung hoan toan." << std::endl;
    exit(0);
}

int main(int argc, char* argv[]) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif

    // [SEC-10] Offline utility mode: sign DLL files with Master ECDSA P-256 CNG private key
    if (argc >= 3 && std::string(argv[1]) == "--sign-dll") {
        for (int i = 2; i < argc; ++i) {
            std::string dllPath = argv[i];
            std::ifstream ifs(dllPath, std::ios::binary);
            if (!ifs) {
                std::cerr << "[SignDLL] Cannot open file: " << dllPath << std::endl;
                return 2;
            }
            std::string bytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
            if (bytes.empty()) {
                std::cerr << "[SignDLL] Empty file: " << dllPath << std::endl;
                return 3;
            }
            std::string sha256 = SaleApp::Backend::AuthService::sha256(bytes);
            std::string filename = fs::path(dllPath).filename().string();
            std::string canonical = SaleApp::LicenseCrypto::buildDllSigPayload(filename, sha256);
            std::string sigHex = SaleApp::LicenseCrypto::signLicensePayload(canonical);
            if (sigHex.empty() || !SaleApp::LicenseCrypto::verifyLicensePayload(canonical, sigHex)) {
                std::cerr << "[SignDLL] ECDSA sign/verify failed for: " << dllPath << std::endl;
                return 4;
            }
            nlohmann::json sigDoc = {
                {"version", 2},
                {"algorithm", "ECDSA-P256-SHA256"},
                {"key_fingerprint", SaleApp::LicenseCrypto::getPublicKeyFingerprint()},
                {"file", filename},
                {"sha256", sha256},
                {"ecdsa_sig", sigHex},
                {"signed_by", "CyberNexus-SuperAdmin"}
            };
            std::ofstream ofs(dllPath + ".sig", std::ios::binary | std::ios::trunc);
            if (!ofs) {
                std::cerr << "[SignDLL] Cannot write .sig file: " << dllPath << ".sig" << std::endl;
                return 5;
            }
            ofs << sigDoc.dump(2);
            std::cout << "[SignDLL] OK " << filename << " sha256=" << sha256.substr(0, 16) << "... fp=" << SaleApp::LicenseCrypto::getPublicKeyFingerprint() << std::endl;
        }
        return 0;
    }

    // [SEC-INT-01] Sign web_integrity.json manifests with Master ECDSA P-256 CNG private key
    if (argc >= 3 && std::string(argv[1]) == "--sign-web") {
        for (int i = 2; i < argc; ++i) {
            std::string manPath = argv[i];
            std::ifstream ifs(manPath, std::ios::binary);
            if (!ifs) {
                std::cerr << "[SignWeb] Cannot open manifest: " << manPath << std::endl;
                return 2;
            }
            nlohmann::json man;
            try { ifs >> man; } catch (...) {
                std::cerr << "[SignWeb] Invalid JSON: " << manPath << std::endl;
                return 3;
            }
            nlohmann::json filesObj = (man.is_object() && man.contains("files") && man["files"].is_object()) ? man["files"] : nlohmann::json::object();
            std::string canon = "CBNX_WEB_ECDSA_V1:" + std::to_string(filesObj.size()) + ":" + SaleApp::Backend::AuthService::sha256(filesObj.dump());
            std::string sigHex = SaleApp::LicenseCrypto::signLicensePayload(canon);
            if (sigHex.empty() || !SaleApp::LicenseCrypto::verifyLicensePayload(canon, sigHex)) {
                std::cerr << "[SignWeb] ECDSA sign/verify failed for: " << manPath << std::endl;
                return 4;
            }
            man["algorithm"] = "ECDSA-P256-SHA256";
            man["key_fingerprint"] = SaleApp::LicenseCrypto::getPublicKeyFingerprint();
            man["ecdsa_sig"] = sigHex;
            std::ofstream ofs(manPath, std::ios::binary | std::ios::trunc);
            if (!ofs) {
                std::cerr << "[SignWeb] Cannot write manifest: " << manPath << std::endl;
                return 5;
            }
            ofs << man.dump(2) << "\n";
            std::cout << "[SignWeb] OK " << manPath << " files=" << filesObj.size() << " fp=" << SaleApp::LicenseCrypto::getPublicKeyFingerprint() << std::endl;
        }
        return 0;
    }

    // Utility mode for CI E2E: sign an ephemeral test license payload
    if (argc >= 6 && std::string(argv[1]) == "--sign-test-license") {
        std::string lk = argv[2];
        std::string mid = argv[3];
        std::string exp = argv[4];
        std::string mods = argv[5];
        std::string canon = SaleApp::LicenseCrypto::buildCanonicalPayload(lk, mid, exp, mods, "active", "[]");
        std::string sig = SaleApp::LicenseCrypto::signLicensePayload(canon);
        std::cout << (sig.empty() ? "LINUX-CI-SIG" : sig) << std::endl;
        return 0;
    }

    std::signal(SIGINT, signalHandler);
    std::signal(SIGTERM, signalHandler);

    // 1. Khoi tao ConfigManager cho role Master
    auto& config = AppConfig::instance();
    config.init("master", argc, argv);
    config.printBanner();

    // 2. Kich hoat SuperAdmin mode trong LicenseService
    LicenseService::instance().setSuperAdminMode(true);

    // 3. Mo CSDL Master
    std::string dbPath = config.getDatabasePath().string();
    if (!Database::instance().open(dbPath)) {
        std::cerr << "[CRITICAL Master] Khong the mo CSDL Master tai: " << dbPath << std::endl;
        return 1;
    }
    std::cout << "[DB Master] Mo CSDL Master thanh cong: " << dbPath << std::endl;

    // Khởi tạo các bảng Quản trị Đại lý Phân phối & Sổ quỹ Ví Đại lý
    try {
        Database::instance().execute(R"(
            CREATE TABLE IF NOT EXISTS saas_resellers (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                reseller_code TEXT UNIQUE NOT NULL,
                company_name TEXT NOT NULL,
                contact_name TEXT NOT NULL,
                phone TEXT NOT NULL,
                email TEXT DEFAULT '',
                tier TEXT DEFAULT 'silver',
                discount_percent REAL DEFAULT 25.0,
                wallet_balance REAL DEFAULT 0.0,
                status TEXT DEFAULT 'active',
                notes TEXT DEFAULT '',
                created_at TEXT DEFAULT (datetime('now', 'localtime'))
            )
        )");
        Database::instance().execute(R"(
            CREATE TABLE IF NOT EXISTS saas_reseller_wallet_logs (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                reseller_id INTEGER NOT NULL,
                reseller_code TEXT DEFAULT '',
                trans_type TEXT NOT NULL,
                amount REAL NOT NULL,
                balance_before REAL DEFAULT 0.0,
                balance_after REAL DEFAULT 0.0,
                license_key TEXT DEFAULT '',
                store_name TEXT DEFAULT '',
                note TEXT DEFAULT '',
                created_by TEXT DEFAULT 'superadmin',
                created_at TEXT DEFAULT (datetime('now', 'localtime'))
            )
        )");
        Database::instance().execute(R"(
            CREATE TABLE IF NOT EXISTS saas_pending_commands (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                cmd_id TEXT UNIQUE NOT NULL,
                tenant_id INTEGER NOT NULL,
                cmd_type TEXT NOT NULL,
                payload_json TEXT DEFAULT '{}',
                status TEXT DEFAULT 'pending',
                created_ms INTEGER DEFAULT 0,
                created_at TEXT DEFAULT (datetime('now', 'localtime')),
                delivered_at TEXT DEFAULT ''
            )
        )");
        StoreTunnelManager::instance().loadPendingFromDb();
        // Đảm bảo bảng saas_tenants có đủ cột mở rộng mà không gây log duplicate column name
        {
            auto cols = Database::instance().query("PRAGMA table_info(saas_tenants)");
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
                {"last_slave_db_stats", "TEXT DEFAULT ''"}
            };
            for (const auto& [col, def] : extraCols) {
                if (!hasCol(col)) {
                    try { Database::instance().execute(std::string("ALTER TABLE saas_tenants ADD COLUMN ") + col + " " + def); } catch (...) {}
                }
            }
        }
        // Đảm bảo bảng saas_resellers và saas_staff_users có cột hỗ trợ Reseller Portal
        {
            auto addColIfMissing = [](const std::string& table, const std::string& col, const std::string& def) {
                auto cols = Database::instance().query("PRAGMA table_info(" + table + ")");
                for (const auto& c : cols) {
                    if (c.value("name", "") == col) return;
                }
                try { Database::instance().execute("ALTER TABLE " + table + " ADD COLUMN " + col + " " + def); } catch (...) {}
            };
            addColIfMissing("saas_resellers", "city", "TEXT DEFAULT ''");
            addColIfMissing("saas_resellers", "login_username", "TEXT DEFAULT ''");
            addColIfMissing("saas_staff_users", "reseller_id", "INTEGER DEFAULT 0");
        }

        // Đảm bảo cửa hàng mặc định GP001 (id=1) có kích hoạt sẵn mod_card_payment nếu chưa có trong enabled_modules / blocked_modules
        try {
            auto tRow = Database::instance().queryRow("SELECT id, enabled_modules, blocked_modules FROM saas_tenants WHERE id = 1 LIMIT 1");
            if (!tRow.is_null()) {
                std::string emStr = tRow.value("enabled_modules", "[]");
                std::string bmStr = tRow.value("blocked_modules", "[]");
                if (emStr.find("mod_card_payment") == std::string::npos && bmStr.find("mod_card_payment") == std::string::npos) {
                    json emArr = json::parse(emStr, nullptr, false);
                    if (emArr.is_array()) {
                        emArr.push_back("mod_card_payment");
                        Database::instance().execute("UPDATE saas_tenants SET enabled_modules = :em WHERE id = 1", {{":em", emArr.dump()}});
                    }
                }
            }
        } catch (...) {}
    } catch (const std::exception& e) {
        std::cerr << "[DB Master Init Resellers Warning] " << e.what() << std::endl;
    }

    // 4. Khoi tao Master Local Root CA (RIENG BIET voi Slave) & HTTPS :8443 (chi tren Master Local)
    std::string masterNodeRole = config.getNodeRole();
    bool enableMasterLocalHttps = (masterNodeRole != "prod_primary" && masterNodeRole != "prod_edge");
    int masterHttpsPort = 8442;
    SaleApp::MasterSsl::LocalSslPaths masterSsl;
#ifdef CPPHTTPLIB_OPENSSL_SUPPORT
    if (enableMasterLocalHttps) {
        masterSsl = SaleApp::MasterSsl::LocalSslManager::ensureReady(config.getBaseDir(), masterHttpsPort, false);
        if (masterSsl.ready) {
            std::cout << "[Master SSL] Local Root CA rieng san sang cho IP: " << masterSsl.primaryLanIp
                      << " (HTTPS :" << masterHttpsPort << ", dir=" << (config.getBaseDir() / "ssl").string() << ")" << std::endl;
        } else {
            std::cerr << "[Master SSL] Khong the tao Local Root CA: " << masterSsl.error << std::endl;
        }
    }
#endif

    // 5. Khoi tao HTTP Server (ThreadPool 128 workers cho Reverse Long-Polling dien rong WAN)
    httplib::Server svr;
    svr.new_task_queue = [] { return new httplib::ThreadPool(128); };
    g_server = &svr;

    auto configureServer = [&](httplib::Server& s) {
        s.set_default_headers({
            {"X-Content-Type-Options", "nosniff"},
            {"X-Frame-Options", "SAMEORIGIN"},
            {"Referrer-Policy", "strict-origin-when-cross-origin"},
            {"Access-Control-Allow-Origin", "*"},
            {"Access-Control-Allow-Methods", "GET, POST, PUT, DELETE, OPTIONS"},
            {"Access-Control-Allow-Headers", "Content-Type, Authorization, X-Idempotency-Key"},
            {"Content-Security-Policy", "default-src 'self' data: blob:; script-src 'self' 'unsafe-inline' 'unsafe-eval'; style-src 'self' 'unsafe-inline' https://fonts.googleapis.com https://cdnjs.cloudflare.com; font-src 'self' data: https://fonts.gstatic.com https://cdnjs.cloudflare.com; img-src 'self' data: blob: https://img.vietqr.io https://api.vietqr.io https:; media-src 'self' data: blob:; connect-src 'self' ws: wss: https://api.vietqr.io https:; object-src 'none'; base-uri 'self'; frame-ancestors 'self';"}
        });
    };
    configureServer(svr);

    svr.Options(".*", [](const httplib::Request&, httplib::Response& res) {
        res.status = 204;
    });

    // Static files mount
    fs::path webDir = config.getWebDir();
    fs::path assetsDir = webDir / "assets";
    fs::path uploadsDir = config.getUploadsDir();

    if (fs::exists(assetsDir)) {
        svr.set_mount_point("/assets", assetsDir.string());
        std::cout << "[Master Static] Mount /assets -> " << assetsDir.string() << std::endl;
    }
    if (fs::exists(uploadsDir)) {
        svr.set_mount_point("/uploads", uploadsDir.string());
        std::cout << "[Master Static] Mount /uploads -> " << uploadsDir.string() << std::endl;
    }
    if (fs::exists(webDir / "locales")) {
        svr.set_mount_point("/locales", (webDir / "locales").string());
        std::cout << "[Master Static] Mount /locales -> " << (webDir / "locales").string() << std::endl;
    }

    fs::path packagesDir = config.getBaseDir() / "packages";
    if (!fs::exists(packagesDir)) {
        try { fs::create_directories(packagesDir); } catch (...) {}
    }
    svr.set_mount_point("/packages", packagesDir.string());
    std::cout << "[Master Static] Mount /packages -> " << packagesDir.string() << std::endl;

    svr.Get("/api/download_package", [packagesDir](const httplib::Request& req, httplib::Response& res) {
        std::string rel = req.get_param_value("file");
        if (rel.rfind("packages/", 0) == 0) rel = rel.substr(9);
        else if (rel.rfind("/packages/", 0) == 0) rel = rel.substr(10);
        if (rel.empty()) { res.status = 400; return; }
        std::error_code ec;
        fs::path rootCan = fs::weakly_canonical(packagesDir, ec);
        fs::path targetCan = fs::weakly_canonical(packagesDir / fs::path(rel), ec);
        std::string rootStr = rootCan.string();
        std::string targetStr = targetCan.string();
        if (ec || targetStr.rfind(rootStr, 0) != 0 || !fs::exists(targetCan, ec) || !fs::is_regular_file(targetCan, ec)) {
            res.status = 404;
            res.set_content("File not found", "text/plain; charset=utf-8");
            return;
        }
        auto fileSize = static_cast<size_t>(fs::file_size(targetCan, ec));
        std::string fname = targetCan.filename().string();
        res.set_header("Content-Disposition", "attachment; filename=\"" + fname + "\"");
        res.set_header("X-Content-Type-Options", "nosniff");
        auto ifs = std::make_shared<std::ifstream>(targetCan, std::ios::binary);
        if (!ifs || !(*ifs)) { res.status = 500; return; }
        res.set_content_provider(
            fileSize,
            "application/octet-stream",
            [ifs](size_t offset, size_t length, httplib::DataSink& sink) {
                std::vector<char> buf((std::min)(length, size_t(65536)));
                ifs->clear();
                ifs->seekg(static_cast<std::streamoff>(offset));
                size_t toRead = (std::min)(length, buf.size());
                ifs->read(buf.data(), static_cast<std::streamsize>(toRead));
                auto got = static_cast<size_t>(ifs->gcount());
                if (got == 0) return false;
                return sink.write(buf.data(), got);
            }
        );
    });

    // Helper view server
    auto serveMasterView = [webDir](const httplib::Request& req, httplib::Response& res) {
        fs::path htmlPath = webDir / "super_admin.html";
        if (fs::exists(htmlPath)) {
            std::ifstream file(htmlPath, std::ios::binary);
            if (file) {
                std::stringstream buffer;
                buffer << file.rdbuf();
                res.status = 200;
                res.set_header("Cache-Control", "no-store, no-cache, must-revalidate, max-age=0");
                res.set_content(buffer.str(), "text/html; charset=utf-8");
                return;
            }
        }
        res.status = 404;
        res.set_content("<h1>404 Not Found - File super_admin.html khong ton tai trong " + webDir.string() + "</h1>", "text/html; charset=utf-8");
    };

    // Master Routes
    auto serveFavicon = [webDir](const char* fname, const char* mime) {
        return [webDir, fname, mime](const httplib::Request&, httplib::Response& res) {
            fs::path fp = webDir / fname;
            if (fs::exists(fp)) {
                std::ifstream ifs(fp, std::ios::binary);
                if (ifs) {
                    std::stringstream buf;
                    buf << ifs.rdbuf();
                    res.set_header("Cache-Control", "public, max-age=3600");
                    res.set_content(buf.str(), mime);
                    return;
                }
            }
            res.status = 404;
        };
    };
    auto servePartnerView = [webDir](const httplib::Request&, httplib::Response& res) {
        fs::path htmlPath = webDir / "partner.html";
        if (fs::exists(htmlPath)) {
            std::ifstream file(htmlPath, std::ios::binary);
            if (file) {
                std::stringstream buffer;
                buffer << file.rdbuf();
                res.status = 200;
                res.set_header("Cache-Control", "no-store, no-cache, must-revalidate, max-age=0");
                res.set_content(buffer.str(), "text/html; charset=utf-8");
                return;
            }
        }
        res.status = 404;
        res.set_content("<h1>404 Not Found - partner.html</h1>", "text/html; charset=utf-8");
    };
    auto registerMasterWebRoutes = [&](httplib::Server& s) {
        s.Get("/favicon.ico", serveFavicon("favicon.ico", "image/x-icon"));
        s.Get("/favicon.png", serveFavicon("favicon.png", "image/png"));
        s.Get("/favicon-partner.ico", serveFavicon("favicon-partner.ico", "image/x-icon"));
        s.Get("/favicon-partner.png", serveFavicon("favicon-partner.png", "image/png"));
        s.Get("/", serveMasterView);
        s.Get("/super_admin", serveMasterView);
        s.Get("/super_admin.html", [](const httplib::Request&, httplib::Response& res) { res.set_redirect("/super_admin"); });
        s.Get("/super_admin.php", [](const httplib::Request&, httplib::Response& res) { res.set_redirect("/super_admin"); });
        s.Get("/master", serveMasterView);
        s.Get("/master.html", [](const httplib::Request&, httplib::Response& res) { res.set_redirect("/super_admin"); });
        s.Get("/licensing", serveMasterView);
        s.Get("/platform", serveMasterView);
        s.Get("/login", [](const httplib::Request&, httplib::Response& res) { res.set_redirect("/super_admin"); });
        s.Get("/login.html", [](const httplib::Request&, httplib::Response& res) { res.set_redirect("/super_admin"); });
        s.Get("/partner", servePartnerView);
        s.Get("/partner.html", [](const httplib::Request&, httplib::Response& res) { res.set_redirect("/partner"); });
        s.Get("/reseller", [](const httplib::Request&, httplib::Response& res) { res.set_redirect("/partner"); });
        s.Get("/super_admin_mobile.html", [](const httplib::Request&, httplib::Response& res) { res.set_redirect("/super_admin"); });
        s.Get("/super_admin_mobile", [](const httplib::Request&, httplib::Response& res) { res.set_redirect("/super_admin"); });
        s.Get("/m", [](const httplib::Request&, httplib::Response& res) { res.set_redirect("/super_admin"); });
    };
    registerMasterWebRoutes(svr);

    // SEC-INFRA-3TIER-01: Trên VPS (prod_primary/prod_edge), chặn tuyệt đối truy cập trực tiếp cổng :8500 vào SuperAdmin / Partner Portal
    // Chỉ cho phép đi qua Reverse Proxy HTTPS (:443) trên localhost (ops.cybernexus.cloud / partner.cybernexus.cloud)
    svr.set_pre_routing_handler([](const httplib::Request& req, httplib::Response& res) {
        std::string nRole = SaleApp::Config::AppConfig::instance().getNodeRole();
        if (nRole == "prod_primary" || nRole == "prod_edge") {
            const std::string& p = req.path;
            auto startsWith = [&](const char* pref) { return p.rfind(pref, 0) == 0; };
            bool isPortalOrAdmin = (p == "/" || p == "/m" ||
                                    startsWith("/super_admin") || startsWith("/master") ||
                                    startsWith("/licensing") || startsWith("/platform") ||
                                    startsWith("/login") || startsWith("/partner") ||
                                    startsWith("/reseller") || startsWith("/theme_studio") ||
                                    startsWith("/i18n_studio") ||
                                    startsWith("/api/super_admin") || startsWith("/api/partner/"));
            if (isPortalOrAdmin) {
                const std::string& rip = req.remote_addr;
                bool isLoopback = (rip == "127.0.0.1" || rip == "::1" || rip == "::ffff:127.0.0.1" || rip == "localhost");
                if (!isLoopback) {
                    res.status = 403;
                    res.set_content("403 Forbidden", "text/plain; charset=utf-8");
                    return httplib::Server::HandlerResponse::Handled;
                }
            }
        }
        return httplib::Server::HandlerResponse::Unhandled;
    });

    // Register all Master API routes
    MasterHandlers::registerRoutes(svr);

    // Master Local SSL/CA endpoints (RIENG cho SuperAdmin Local, chi kich hoat khi khong phai VPS)
    auto registerMasterSslRoutes = [&](httplib::Server& s) {
        if (!enableMasterLocalHttps) return;
        s.Get("/api/ssl/info", [masterSsl, &config, masterHttpsPort](const httplib::Request&, httplib::Response& res) {
            std::string ip = masterSsl.primaryLanIp.empty() ? "127.0.0.1" : masterSsl.primaryLanIp;
            std::string httpBase = "http://" + ip + ":" + std::to_string(config.getBindPort());
            std::string httpsBase = "https://" + ip + ":" + std::to_string(masterHttpsPort);
            nlohmann::json j = {
                {"success", true},
                {"ready", masterSsl.ready},
                {"lan_ip", ip},
                {"http_port", config.getBindPort()},
                {"https_port", masterHttpsPort},
                {"https_mobile_url", httpsBase + "/m"},
                {"mobileconfig_url", httpBase + "/api/ssl/cybernexus-master-ca.mobileconfig"},
                {"ca_crt_url", httpBase + "/api/ssl/cybernexus-master-ca.crt"},
                {"fingerprint", masterSsl.caFingerprint}
            };
            res.set_content(j.dump(), "application/json; charset=utf-8");
        });
        s.Get("/api/ssl/cybernexus-master-ca.mobileconfig", [masterSsl](const httplib::Request&, httplib::Response& res) {
#ifdef CPPHTTPLIB_OPENSSL_SUPPORT
            std::string xml = SaleApp::MasterSsl::LocalSslManager::buildIosMobileConfig(masterSsl.caCertPath, "CyberNexus Master Local");
            if (!xml.empty()) {
                res.set_header("Content-Disposition", "attachment; filename=\"cybernexus-master-ca.mobileconfig\"");
                res.set_content(xml, "application/x-apple-aspen-config");
                return;
            }
#endif
            res.status = 404;
            res.set_content("Master Local CA unavailable", "text/plain");
        });
        s.Get("/api/ssl/cybernexus-master-ca.crt", [masterSsl](const httplib::Request&, httplib::Response& res) {
            std::ifstream f(masterSsl.caCertPath, std::ios::binary);
            if (f) {
                std::stringstream ss; ss << f.rdbuf();
                res.set_header("Content-Disposition", "attachment; filename=\"cybernexus-master-ca.crt\"");
                res.set_content(ss.str(), "application/x-x509-ca-cert");
                return;
            }
            res.status = 404;
            res.set_content("Master Local CA cert unavailable", "text/plain");
        });
    };
    registerMasterSslRoutes(svr);

    // Health check
    svr.Get("/api/health", [](const httplib::Request&, httplib::Response& res) {
        res.set_content("{\"status\":\"healthy\",\"role\":\"master\",\"time\":" + std::to_string(std::time(nullptr)) + "}", "application/json");
    });

#ifdef CPPHTTPLIB_OPENSSL_SUPPORT
    std::unique_ptr<httplib::SSLServer> httpsSvr;
    std::thread httpsThread;
    if (enableMasterLocalHttps && masterSsl.ready) {
        httpsSvr = std::make_unique<httplib::SSLServer>(masterSsl.serverCertPath.c_str(), masterSsl.serverKeyPath.c_str());
        if (httpsSvr && httpsSvr->is_valid()) {
            httpsSvr->new_task_queue = [] { return new httplib::ThreadPool(64); };
            httpsSvr->set_payload_max_length(105ULL * 1024ULL * 1024ULL);
            configureServer(*httpsSvr);
            // Re-mount static assets & all Master routes onto HTTPS server
            if (fs::exists(assetsDir)) httpsSvr->set_mount_point("/assets", assetsDir.string());
            if (fs::exists(uploadsDir)) httpsSvr->set_mount_point("/uploads", uploadsDir.string());
            if (fs::exists(webDir / "locales")) httpsSvr->set_mount_point("/locales", (webDir / "locales").string());
            if (fs::exists(packagesDir)) httpsSvr->set_mount_point("/packages", packagesDir.string());
            registerMasterWebRoutes(*httpsSvr);
            httpsSvr->Get("/api/health", [](const httplib::Request&, httplib::Response& res) {
                res.set_content("{\"status\":\"healthy\",\"role\":\"master\",\"https\":true,\"time\":" + std::to_string(std::time(nullptr)) + "}", "application/json");
            });
            MasterHandlers::registerRoutes(*httpsSvr);
            registerMasterSslRoutes(*httpsSvr);
            g_https_server = httpsSvr.get();
            httpsThread = std::thread([&httpsSvr, masterHttpsPort]() {
                if (!httpsSvr->listen("0.0.0.0", masterHttpsPort)) {
                    std::cerr << "[Master HTTPS] Khong the bind port " << masterHttpsPort << " (co the Slave dang giu 8443)." << std::endl;
                }
            });
        } else {
            std::cerr << "[Master HTTPS] SSLServer khong hop le (kiem tra master/ssl/server.crt & server.key)." << std::endl;
        }
    }
#endif

    std::cout << "==========================================================" << std::endl;
    std::cout << "  🚀 MAY CHU CYBERNEXUS MASTER SAN SANG:" << std::endl;
    std::cout << "     -> Cổng Quản Trị: http://" << config.getBindHost() << ":" << config.getBindPort() << "/super_admin" << std::endl;
#ifdef CPPHTTPLIB_OPENSSL_SUPPORT
    if (enableMasterLocalHttps && masterSsl.ready) {
        std::cout << "     -> HTTPS LAN Mobile: https://" << masterSsl.primaryLanIp << ":" << masterHttpsPort << "/m" << std::endl;
        std::cout << "     -> Tai CA iPhone:    http://" << masterSsl.primaryLanIp << ":" << config.getBindPort() << "/api/ssl/cybernexus-master-ca.mobileconfig" << std::endl;
    }
#endif
    std::cout << "==========================================================" << std::endl;

    svr.set_payload_max_length(105ULL * 1024ULL * 1024ULL);
    bool ok = svr.listen(config.getBindHost().c_str(), config.getBindPort());
#ifdef CPPHTTPLIB_OPENSSL_SUPPORT
    if (httpsSvr) httpsSvr->stop();
    if (httpsThread.joinable()) httpsThread.join();
    g_https_server = nullptr;
#endif
    if (!ok) {
        std::cerr << "[Master Error] Khong the lang nghe tren port " << config.getBindPort() << std::endl;
        return 1;
    }
    return 0;
}
