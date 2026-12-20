#pragma once

#include "master_handlers.hpp"
#include "db.hpp"
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>

namespace SaleApp::Backend::MasterDetail {

struct ResellerPeriodPricing {
    std::string period;
    std::string cycle;
    double msrp = 0.0;
    int days = 365;
};

extern std::mutex g_partnerSessionMtx;
extern std::unordered_map<std::string, json> g_partnerSessions;
extern std::unordered_map<std::string, std::string> g_partnerKickedReasons;

json getSaSessionUser(const httplib::Request& req);
json getPartnerSessionUser(const httplib::Request& req);
bool isRealSuperAdmin(const httplib::Request& req);
void ensurePartnerSchemaColumns(Database& db);
void pushResellerToVps(Database& db, int64_t rId);
void pushTenantPolicyToVps(Database& db, int64_t tid);
json autoProvisionMysqlForTenant(Database& db, int64_t tid, const std::string& tCode, const std::string& pin6);

std::string extractPartnerToken(const httplib::Request& req);
std::string consumePartnerKickedReason(const httplib::Request& req);
void ensurePartnerSessionTable(Database& db);
void ensurePartnerPushTable(Database& db);
std::string getRealClientIp(const httplib::Request& req);
void updateResellerPresence(Database& db, int64_t resellerId, const std::string& ip);
void recordAuditLog(Database& db, int64_t staffId, const std::string& username, const std::string& role,
                    const std::string& action, const std::string& targetTenant,
                    const std::string& description, const std::string& metaJson,
                    const std::string& ipAddress);
bool handle2faAction(Database& db, int64_t staffId, const std::string& username,
                     const std::string& action, const json& body, httplib::Response& res);
bool verifyTotpOrRecovery(Database& db, int64_t staffId, const std::string& secretB32,
                          const std::string& recJsonStr, const std::string& inputCode);
std::string hashSaBcrypt(const std::string& password);
bool isTrialPlanRow(const json& pRow);
ResellerPeriodPricing resolveResellerPeriodPricing(const std::string& reqPeriod, const json& pRow, bool allowTrialFixed);
bool isTwoUpperLetters(const std::string& s);
std::string nextTwoDigitCode(Database& db, const std::string& table, const std::string& col, const std::string& prefix);
std::string normalizeResellerCode2Digit(const std::string& raw);
std::string normalizeSaRole(std::string role);
std::string generateRandomLicenseKey(const std::string& prefix, const char* charset, size_t charsetLen);
bool runCurlPipe(const std::string& cmd, std::string& out);
void generateTenantLegalForms(Database& db, const std::filesystem::path& baseDir, int64_t tenantId, const std::filesystem::path* extraCopyDir = nullptr);
void loadMysqlCfgStatic(Database& db, std::string& host, std::string& port, std::string& user, std::string& pass);
json runMysqlWorkerStatic(const std::vector<std::string>& args);
void setVpsOnlineCached(std::string tc, bool online);

void registerMasterHaasRoutes(httplib::Server& svr);
void registerMasterPartnerRoutes(httplib::Server& svr);
void registerMasterClusterRoutes(httplib::Server& svr, const std::function<bool(const httplib::Request&)>& isClusterSa);

} // namespace SaleApp::Backend::MasterDetail
