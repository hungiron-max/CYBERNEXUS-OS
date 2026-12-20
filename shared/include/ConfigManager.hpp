#pragma once

#include <string>
#include <filesystem>
#include <iostream>
#include <fstream>
#include <cstdlib>
#include <mutex>
#include "nlohmann/json.hpp"

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#include <limits.h>
#endif

namespace SaleApp::Config {

namespace fs = std::filesystem;
using json = nlohmann::json;

class AppConfig {
public:
    static AppConfig& instance() {
        static AppConfig inst;
        return inst;
    }

    // Initialize paths from exe location and optional config.json
    void init(const std::string& appRole, int argc = 0, char* argv[] = nullptr) {
        m_appRole = appRole;
        m_exeDir = detectExecutableDir();

        // 1. Set default base directory as the directory containing the exe
        m_baseDir = m_exeDir;

        // If running from build/ inside repo, try to locate project directory
        if (fs::exists(m_exeDir / "web") || fs::exists(m_exeDir / "database")) {
            m_baseDir = m_exeDir;
        } else if (fs::exists(m_exeDir / ".." / "web") || fs::exists(m_exeDir / ".." / "database")) {
            m_baseDir = fs::canonical(m_exeDir / "..");
        } else if (fs::exists(m_exeDir / ".." / ".." / appRole / "web")) {
            m_baseDir = fs::canonical(m_exeDir / ".." / ".." / appRole);
        }

        // 2. Default Ports & Bind Addresses
        m_bindHost = "0.0.0.0";
        m_bindPort = (appRole == "master") ? 8500 : 8501;

        // 2.5 Check explicit --config or CYBERNEXUS_CONFIG_PATH before loading config.json
        if (const char* envCfg = std::getenv("CYBERNEXUS_CONFIG_PATH")) {
            if (envCfg[0] != '\0') m_explicitConfigPath = envCfg;
        }
        if (argv && argc > 1) {
            for (int i = 1; i < argc; ++i) {
                std::string a = argv[i];
                if ((a == "-c" || a == "--config") && i + 1 < argc) {
                    m_explicitConfigPath = argv[++i];
                }
            }
        }
        if (!m_explicitConfigPath.empty()) {
            fs::path cp(m_explicitConfigPath);
            if (fs::exists(cp) && cp.has_parent_path()) {
                m_baseDir = fs::canonical(cp.parent_path());
            }
        }

        // 3. Load from config.json if exists in exeDir or baseDir
        loadConfigFile();

        // 4. Override with Environment Variables (Support WAN / LAN / Containers)
        loadEnvironmentVariables();

        // 5. Override with Command Line Arguments
        parseCommandLine(argc, argv);

        // 5.5 Hard-lock Sandbox LAB isolation (CLU-AUTH-03): localhost only, zero VPS link
        if (m_nodeRole == "sandbox_lab") {
            m_bindHost = "127.0.0.1";
            m_vpsMasterUrl.clear();
            m_clusterAutoSync = false;
        }

        // 6. Ensure default paths are absolute and directories exist
        resolvePaths();
    }

    // Getters
    const std::string& getRole() const { return m_appRole; }
    const std::string& getBindHost() const { return m_bindHost; }
    int getBindPort() const { return m_bindPort; }
    const fs::path& getBaseDir() const { return m_baseDir; }
    const fs::path& getWebDir() const { return m_webDir; }
    const fs::path& getUploadsDir() const { return m_uploadsDir; }
    const fs::path& getDatabasePath() const { return m_dbPath; }
    std::string getMasterServerUrl() const {
        std::lock_guard<std::mutex> lk(m_cfgMutex);
        return m_masterServerUrl;
    }
    void setMasterServerUrl(const std::string& url) {
        std::lock_guard<std::mutex> lk(m_cfgMutex);
        m_masterServerUrl = url;
    }
    std::string getMasterFallbackUrl() const {
        std::lock_guard<std::mutex> lk(m_cfgMutex);
        return m_masterFallbackUrl;
    }
    void setMasterFallbackUrl(const std::string& url) {
        std::lock_guard<std::mutex> lk(m_cfgMutex);
        m_masterFallbackUrl = url;
    }
    bool persistMasterUrls(const std::string& primaryUrl, const std::string& fallbackUrl) {
        setMasterServerUrl(primaryUrl);
        setMasterFallbackUrl(fallbackUrl);
        fs::path cfgPath = m_baseDir / "config.json";
        try {
            nlohmann::json j = nlohmann::json::object();
            if (fs::exists(cfgPath)) {
                std::ifstream in(cfgPath);
                if (in.is_open()) {
                    try { in >> j; } catch (...) { j = nlohmann::json::object(); }
                }
            }
            if (!j.is_object()) j = nlohmann::json::object();
            j["master_server_url"] = primaryUrl;
            j["master_fallback_url"] = fallbackUrl;
            std::ofstream out(cfgPath);
            if (!out.is_open()) return false;
            out << j.dump(2) << std::endl;
            return true;
        } catch (...) {
            return false;
        }
    }
    bool persistMasterServerUrl(const std::string& url) {
        return persistMasterUrls(url, getMasterFallbackUrl());
    }
    const std::string& getTenantCode() const { return m_tenantCode; }

    std::string getNodeRole() const {
        std::lock_guard<std::mutex> lk(m_cfgMutex);
        return m_nodeRole;
    }
    bool isSandboxLab() const {
        std::lock_guard<std::mutex> lk(m_cfgMutex);
        return m_nodeRole == "sandbox_lab";
    }
    std::string getMysqlSchemaPrefix() const {
        return isSandboxLab() ? "cn_lab_" : "cn_store_";
    }
    std::string getActiveDbProfile() const {
        std::lock_guard<std::mutex> lk(m_cfgMutex);
        return m_activeDbProfile;
    }
    std::string getVpsMasterUrl() const {
        std::lock_guard<std::mutex> lk(m_cfgMutex);
        return m_vpsMasterUrl;
    }
    bool isClusterAutoSync() const {
        std::lock_guard<std::mutex> lk(m_cfgMutex);
        return m_clusterAutoSync;
    }
    bool isEmergencyTakeover() const {
        std::lock_guard<std::mutex> lk(m_cfgMutex);
        return m_emergencyTakeover;
    }
    void setDbPath(const fs::path& p) {
        std::lock_guard<std::mutex> lk(m_cfgMutex);
        m_dbPath = p;
    }
    fs::path getProfileDbPath(const std::string& profile) const {
        fs::path dbFolder = m_baseDir / "database";
        if (profile == "tech_lab") return dbFolder / "master_tech_lab.db";
        if (profile == "dr_vault") return dbFolder / "master_dr_vault.db";
        return dbFolder / "cybernexus_master.db";
    }
    bool persistClusterConfig(const std::string& nodeRole,
                              const std::string& activeProfile,
                              const std::string& vpsUrl,
                              bool autoSync,
                              bool emergencyTakeover) {
        {
            std::lock_guard<std::mutex> lk(m_cfgMutex);
            if (!nodeRole.empty()) m_nodeRole = nodeRole;
            if (!activeProfile.empty()) m_activeDbProfile = activeProfile;
            m_vpsMasterUrl = vpsUrl;
            m_clusterAutoSync = autoSync;
            m_emergencyTakeover = emergencyTakeover;
        }
        fs::path cfgPath = m_baseDir / "config.json";
        try {
            nlohmann::json j = nlohmann::json::object();
            if (fs::exists(cfgPath)) {
                std::ifstream in(cfgPath);
                if (in.is_open()) {
                    try { in >> j; } catch (...) { j = nlohmann::json::object(); }
                }
            }
            if (!j.is_object()) j = nlohmann::json::object();
            j["node_role"] = m_nodeRole;
            j["active_db_profile"] = m_activeDbProfile;
            j["vps_master_url"] = m_vpsMasterUrl;
            j["cluster_auto_sync"] = m_clusterAutoSync;
            j["emergency_takeover"] = m_emergencyTakeover;
            std::ofstream out(cfgPath);
            if (!out.is_open()) return false;
            out << j.dump(2) << std::endl;
            return true;
        } catch (...) {
            return false;
        }
    }

    void printBanner() const {
        std::cout << "==========================================================" << std::endl;
        std::cout << "  CYBERNEXUS OS — " << (m_appRole == "master" ? "MASTER SAAS PLATFORM" : "SLAVE STORE EDGE NODE") << std::endl;
        std::cout << "==========================================================" << std::endl;
        std::cout << "  [Config] Executable Dir: " << m_exeDir.string() << std::endl;
        std::cout << "  [Config] Base Dir:       " << m_baseDir.string() << std::endl;
        std::cout << "  [Config] Web Root Dir:   " << m_webDir.string() << std::endl;
        std::cout << "  [Config] Uploads Dir:    " << m_uploadsDir.string() << std::endl;
        std::cout << "  [Config] Database:       " << m_dbPath.string() << std::endl;
        std::cout << "  [Config] Listening On:   http://" << m_bindHost << ":" << m_bindPort << std::endl;
        if (m_appRole == "slave") {
            std::cout << "  [Config] Master URL:     " << m_masterServerUrl << std::endl;
            std::cout << "  [Config] Store Tenant:   " << m_tenantCode << std::endl;
        }
        std::cout << "==========================================================" << std::endl;
    }

private:
    AppConfig() = default;

    fs::path detectExecutableDir() {
#ifdef _WIN32
        char buffer[MAX_PATH];
        GetModuleFileNameA(NULL, buffer, MAX_PATH);
        return fs::path(buffer).parent_path();
#else
        char buffer[PATH_MAX];
        ssize_t len = readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
        if (len != -1) {
            buffer[len] = '\0';
            return fs::path(buffer).parent_path();
        }
        return fs::current_path();
#endif
    }

    void loadConfigFile() {
        std::vector<fs::path> candidateConfigs;
        if (!m_explicitConfigPath.empty()) {
            candidateConfigs.push_back(fs::path(m_explicitConfigPath));
        }
        candidateConfigs.push_back(m_exeDir / "config.json");
        candidateConfigs.push_back(m_baseDir / "config.json");
        candidateConfigs.push_back(fs::current_path() / "config.json");

        for (const auto& p : candidateConfigs) {
            if (fs::exists(p)) {
                try {
                    std::ifstream ifs(p);
                    if (ifs) {
                        json j = json::parse(ifs);
                        if (j.contains("bind_host") && j["bind_host"].is_string()) m_bindHost = j["bind_host"].get<std::string>();
                        if (j.contains("port") && j["port"].is_number()) m_bindPort = j["port"].get<int>();
                        if (j.contains("web_dir") && j["web_dir"].is_string()) m_customWebDir = j["web_dir"].get<std::string>();
                        if (j.contains("uploads_dir") && j["uploads_dir"].is_string()) m_customUploadsDir = j["uploads_dir"].get<std::string>();
                        if (j.contains("database_path") && j["database_path"].is_string()) m_customDbPath = j["database_path"].get<std::string>();
                        if (j.contains("master_server_url") && j["master_server_url"].is_string()) m_masterServerUrl = j["master_server_url"].get<std::string>();
                        if (j.contains("master_fallback_url") && j["master_fallback_url"].is_string()) m_masterFallbackUrl = j["master_fallback_url"].get<std::string>();
                        if (j.contains("tenant_code") && j["tenant_code"].is_string()) m_tenantCode = j["tenant_code"].get<std::string>();
                        if (j.contains("node_role") && j["node_role"].is_string()) m_nodeRole = j["node_role"].get<std::string>();
                        if (j.contains("active_db_profile") && j["active_db_profile"].is_string()) m_activeDbProfile = j["active_db_profile"].get<std::string>();
                        if (j.contains("vps_master_url") && j["vps_master_url"].is_string()) m_vpsMasterUrl = j["vps_master_url"].get<std::string>();
                        if (j.contains("cluster_auto_sync") && j["cluster_auto_sync"].is_boolean()) m_clusterAutoSync = j["cluster_auto_sync"].get<bool>();
                        if (j.contains("emergency_takeover") && j["emergency_takeover"].is_boolean()) m_emergencyTakeover = j["emergency_takeover"].get<bool>();
                        std::cout << "[Config] Loaded configuration from: " << p.string() << std::endl;
                        return;
                    }
                } catch (const std::exception& e) {
                    std::cerr << "[Config Warning] Failed to parse " << p.string() << ": " << e.what() << std::endl;
                }
            }
        }
    }

    void loadEnvironmentVariables() {
        if (const char* envHost = std::getenv("CYBERNEXUS_HOST")) m_bindHost = envHost;
        if (const char* envPort = std::getenv("CYBERNEXUS_PORT")) {
            try { m_bindPort = std::stoi(envPort); } catch (...) {}
        }
        if (const char* envWeb = std::getenv("CYBERNEXUS_WEB_DIR")) m_customWebDir = envWeb;
        if (const char* envUpload = std::getenv("CYBERNEXUS_UPLOADS_DIR")) m_customUploadsDir = envUpload;
        if (const char* envDb = std::getenv("CYBERNEXUS_DB_PATH")) m_customDbPath = envDb;
        if (const char* envMaster = std::getenv("CYBERNEXUS_MASTER_URL")) m_masterServerUrl = envMaster;
        if (const char* envTenant = std::getenv("CYBERNEXUS_TENANT_CODE")) m_tenantCode = envTenant;
    }

    void parseCommandLine(int argc, char* argv[]) {
        if (!argv || argc <= 1) return;
        for (int i = 1; i < argc; ++i) {
            std::string arg = argv[i];
            if ((arg == "-p" || arg == "--port") && i + 1 < argc) {
                try { m_bindPort = std::stoi(argv[++i]); } catch (...) {}
            } else if ((arg == "-h" || arg == "--host") && i + 1 < argc) {
                m_bindHost = argv[++i];
            } else if ((arg == "-d" || arg == "--database") && i + 1 < argc) {
                m_customDbPath = argv[++i];
            } else if ((arg == "-w" || arg == "--web") && i + 1 < argc) {
                m_customWebDir = argv[++i];
            } else if ((arg == "-u" || arg == "--uploads") && i + 1 < argc) {
                m_customUploadsDir = argv[++i];
            } else if ((arg == "-m" || arg == "--master") && i + 1 < argc) {
                m_masterServerUrl = argv[++i];
            }
        }
    }

    // Helper to resolve a path relative to baseDir if it's relative
    fs::path resolveRelativeToBase(const std::string& pathStr) {
        fs::path p(pathStr);
        if (p.is_absolute()) return p;
        return m_baseDir / p;
    }

    void resolvePaths() {
        // Resolve Web Directory
        if (!m_customWebDir.empty()) {
            m_webDir = resolveRelativeToBase(m_customWebDir);
        } else if (fs::exists(m_baseDir / "web")) {
            m_webDir = m_baseDir / "web";
        } else if (fs::exists(m_exeDir / "web")) {
            m_webDir = m_exeDir / "web";
        } else {
            m_webDir = m_baseDir / "web";
        }

        // Resolve Uploads Directory
        if (!m_customUploadsDir.empty()) {
            m_uploadsDir = resolveRelativeToBase(m_customUploadsDir);
        } else if (fs::exists(m_baseDir / "uploads")) {
            m_uploadsDir = m_baseDir / "uploads";
        } else {
            m_uploadsDir = m_baseDir / "uploads";
        }
        try { fs::create_directories(m_uploadsDir); } catch (...) {}

        // Resolve Database Path
        if (!m_customDbPath.empty()) {
            m_dbPath = resolveRelativeToBase(m_customDbPath);
        } else {
            std::string defaultDbName = "store_local.db";
            if (m_appRole == "master") {
                if (m_activeDbProfile == "tech_lab") defaultDbName = "master_tech_lab.db";
                else if (m_activeDbProfile == "dr_vault") defaultDbName = "master_dr_vault.db";
                else defaultDbName = "cybernexus_master.db";
            }
            fs::path dbFolder = m_baseDir / "database";
            try { fs::create_directories(dbFolder); } catch (...) {}
            m_dbPath = dbFolder / defaultDbName;

            if (!fs::exists(m_dbPath) && m_appRole == "master") {
                fs::path seedDb = dbFolder / "cybernexus_master.db";
                if ((m_activeDbProfile == "tech_lab" || m_activeDbProfile == "dr_vault") && fs::exists(seedDb)) {
                    std::error_code ec;
                    fs::copy_file(seedDb, m_dbPath, ec);
                }
            }

            // Fallback: check if existing database exists in candidate locations
            if (!fs::exists(m_dbPath)) {
                if (m_appRole == "master") {
                    if (fs::exists(m_baseDir / "database" / "cybernexus.db")) {
                        m_dbPath = m_baseDir / "database" / "cybernexus.db";
                    }
                } else {
                    if (fs::exists(m_baseDir / "database" / "pos_database.sqlite")) {
                        m_dbPath = m_baseDir / "database" / "pos_database.sqlite";
                    }
                }
            }
        }

        if (m_masterServerUrl.empty()) {
            m_masterServerUrl = "http://127.0.0.1:8500";
        }
        // CLEAN-DEMO-01: Không hard-code IP LAN cũ hay mã quán mẫu GP001
    }

    std::string m_appRole = "slave";
    std::string m_bindHost = "0.0.0.0";
    int m_bindPort = 8501;
    fs::path m_exeDir;
    fs::path m_baseDir;
    fs::path m_webDir;
    fs::path m_uploadsDir;
    fs::path m_dbPath;
    std::string m_customWebDir;
    std::string m_customUploadsDir;
    std::string m_customDbPath;
    std::string m_explicitConfigPath;
    std::string m_masterServerUrl;
    std::string m_masterFallbackUrl;
    std::string m_tenantCode;
#ifdef _WIN32
    std::string m_nodeRole = "tech_hub";
#else
    std::string m_nodeRole = "prod_primary";
#endif
    std::string m_activeDbProfile = "prod_live";
    std::string m_vpsMasterUrl;
    bool m_clusterAutoSync = false;
    bool m_emergencyTakeover = false;
    mutable std::mutex m_cfgMutex;
};

} // namespace SaleApp::Config
