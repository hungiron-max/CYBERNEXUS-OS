#pragma once

#include "handlers.hpp"
#include "db.hpp"
#include <ctime>
#include <string>

namespace SaleApp::Backend::Detail {

struct ActiveSlaConfig {
    int kitchenSla = 10;
    int waiterSla = 3;
    std::string label = "Thấp điểm (Mặc định)";
    bool isPeak = false;
    json settings;
};

struct ShiftCfg {
    std::string s1Name = "Ca 1 (Ca Sáng)";
    std::string s1Start = "06:30";
    std::string s1End = "12:30";
    std::string s2Name = "Ca 2 (Ca Chiều / Tối)";
    std::string s2Start = "12:30";
    std::string s2End = "22:30";
    int graceMinutes = 15;
    bool autoClose = true;
    int disconnectTimeoutMinutes = 30;
    bool overtimeEnabled = true;
    double otWeekdayRate = 1.5;
    double otWeekendRate = 2.0;
    double otHolidayRate = 3.0;
    double nightBonusPct = 0.3;
    double standardDailyHours = 8.0;
    bool allowOvernightShift = false;
    bool posBlindHandover = false;
    double kpiPointValueVnd = 5000.0;
};

std::string formatQty1(double v);
bool requireModule(httplib::Response& res, const std::string& modCode, const std::string& label);
std::string resolveGeminiApiKey(Database& db, const std::string& passedKey = "");
bool callMasterAiProxy(const json& payload, json& respJsonOut, std::string& errOut, bool* outTransportError = nullptr);
std::string getCurrentTimestamp();
std::string getCurrentDate();
std::time_t parseTimestampLocal(const std::string& ts);
std::string formatElapsedHMS(const std::string& startTs, const std::string& nowTs);
void ensureOrderWorkflowSchema(Database& db);
void ensurePromotionSchema(Database& db);
ActiveSlaConfig getActiveSlaConfig(Database& db);
void ensureInventoryRecipeSchema(Database& db);
void ensureHrPayrollSchema(Database& db);
ShiftCfg loadShiftCfg(Database& db);
void computeAttendancePay(const ShiftCfg& cfg, const std::string& inTs, const std::string& outTs,
                          double rate, bool isOtApproved, double customMult,
                          double& outTotalHrs, double& outRegHrs, double& outOtHrs,
                          double& outMult, double& outOtPay, double& outTotalPay);
void closeStaffAttendance(Database& db, int64_t attId, const std::string& checkOutTs, const std::string& reason);
void ensureStaffCheckIn(Database& db, int64_t userId, const std::string& userAgent, bool isHeartbeat = false, const std::string& clientIp = "");
void autoProcessShifts(Database& db);
std::string getAction(const httplib::Request& req, const json& body);
double getDouble(const json& j, const std::string& key, double def = 0.0);
int64_t getInt(const json& j, const std::string& key, int64_t def = 0);
std::string getString(const json& j, const std::string& key, const std::string& def = "");
int computeElapsedMinutesSql(Database& db, int64_t orderId, const std::string& colExpr);
double computePromoDiscount(const json& promo, double subtotal);
void createOrderAlert(Database& db, int64_t orderId, const std::string& orderCode,
                      int64_t tableId, const std::string& tableCode,
                      const std::string& alertType, const std::string& title,
                      const std::string& message, const std::string& targetRole = "all",
                      const std::string& titleKey = "", const std::string& msgKey = "",
                      const json& msgParams = json::object());
void deductInventoryForOrder(Database& db, int64_t orderId);
void ensureNotifI18nSchema(Database& db);
std::string ensureOrderJukeboxQrToken(Database& db, int64_t orderId);
json findBestAutoPromotion(Database& db, double subtotal);
json getStoreInfo(Database& db);
bool isPromoEligibleNow(Database& db, const json& promo, double subtotal, std::string& reasonOut);
json recalculateOrderTotalsAndSettlement(Database& db, int64_t orderId);
void recordKpiEvent(Database& db, int64_t userId, const std::string& userName, const std::string& roleType,
                    int64_t orderId, const std::string& orderCode, const std::string& tableCode,
                    const std::string& eventType, int pointsDelta, const std::string& note);
void restoreInventoryForItem(Database& db, int64_t orderId, int64_t itemId, const std::string& reason = "");
void restoreInventoryForOrder(Database& db, int64_t orderId, const std::string& reason = "");
void syncOrderStatus(Database& db, int64_t orderId);

} // namespace SaleApp::Backend::Detail
