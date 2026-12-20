#include "slave_handler_ctx.hpp"
#include "body_parser.hpp"
#include "slave_mobile_staff.hpp"
#include "auth.hpp"
#include "pos_bcrypt.h"
#include "ConfigManager.hpp"
#include "gemini_client.hpp"
#include "pin_vault.hpp"
#include "upload_guard.hpp"
#include "hikvision_isapi.hpp"
#include <iostream>
#include <sstream>
#include <iomanip>
#include <ctime>
#include <fstream>
#include <filesystem>
#include <algorithm>
#include <cmath>

namespace SaleApp::Backend {
using namespace SaleApp::Backend::Detail;

static std::string normalizeMaterialKey(const std::string& input) {
    static const std::pair<const char*, char> foldMap[] = {
        {"á",'a'},{"à",'a'},{"ả",'a'},{"ã",'a'},{"ạ",'a'},{"ă",'a'},{"ắ",'a'},{"ằ",'a'},{"ẳ",'a'},{"ẵ",'a'},{"ặ",'a'},
        {"â",'a'},{"ấ",'a'},{"ầ",'a'},{"ẩ",'a'},{"ẫ",'a'},{"ậ",'a'},
        {"Á",'a'},{"À",'a'},{"Ả",'a'},{"Ã",'a'},{"Ạ",'a'},{"Ă",'a'},{"Ắ",'a'},{"Ằ",'a'},{"Ẳ",'a'},{"Ẵ",'a'},{"Ặ",'a'},
        {"Â",'a'},{"Ấ",'a'},{"Ầ",'a'},{"Ẩ",'a'},{"Ẫ",'a'},{"Ậ",'a'},
        {"đ",'d'},{"Đ",'d'},
        {"é",'e'},{"è",'e'},{"ẻ",'e'},{"ẽ",'e'},{"ẹ",'e'},{"ê",'e'},{"ế",'e'},{"ề",'e'},{"ể",'e'},{"ễ",'e'},{"ệ",'e'},
        {"É",'e'},{"È",'e'},{"Ẻ",'e'},{"Ẽ",'e'},{"Ẹ",'e'},{"Ê",'e'},{"Ế",'e'},{"Ề",'e'},{"Ể",'e'},{"Ễ",'e'},{"Ệ",'e'},
        {"í",'i'},{"ì",'i'},{"ỉ",'i'},{"ĩ",'i'},{"ị",'i'},{"Í",'i'},{"Ì",'i'},{"Ỉ",'i'},{"Ĩ",'i'},{"Ị",'i'},
        {"ó",'o'},{"ò",'o'},{"ỏ",'o'},{"õ",'o'},{"ọ",'o'},{"ô",'o'},{"ố",'o'},{"ồ",'o'},{"ổ",'o'},{"ỗ",'o'},{"ộ",'o'},
        {"ơ",'o'},{"ớ",'o'},{"ờ",'o'},{"ở",'o'},{"ỡ",'o'},{"ợ",'o'},
        {"Ó",'o'},{"Ò",'o'},{"Ỏ",'o'},{"Õ",'o'},{"Ọ",'o'},{"Ô",'o'},{"Ố",'o'},{"Ồ",'o'},{"Ổ",'o'},{"Ỗ",'o'},{"Ộ",'o'},
        {"Ơ",'o'},{"Ớ",'o'},{"Ờ",'o'},{"Ở",'o'},{"Ỡ",'o'},{"Ợ",'o'},
        {"ú",'u'},{"ù",'u'},{"ủ",'u'},{"ũ",'u'},{"ụ",'u'},{"ư",'u'},{"ứ",'u'},{"ừ",'u'},{"ử",'u'},{"ữ",'u'},{"ự",'u'},
        {"Ú",'u'},{"Ù",'u'},{"Ủ",'u'},{"Ũ",'u'},{"Ụ",'u'},{"Ư",'u'},{"Ứ",'u'},{"Ừ",'u'},{"Ử",'u'},{"Ữ",'u'},{"Ự",'u'},
        {"ý",'y'},{"ỳ",'y'},{"ỷ",'y'},{"ỹ",'y'},{"ỵ",'y'},{"Ý",'y'},{"Ỳ",'y'},{"Ỷ",'y'},{"Ỹ",'y'},{"Ỵ",'y'}
    };
    std::string out;
    out.reserve(input.size());
    bool lastSpace = true;
    for (size_t i = 0; i < input.size();) {
        unsigned char uc = static_cast<unsigned char>(input[i]);
        if (uc < 0x80) {
            if (std::isspace(uc)) {
                if (!lastSpace) { out.push_back(' '); lastSpace = true; }
            } else {
                out.push_back(static_cast<char>(std::tolower(uc)));
                lastSpace = false;
            }
            ++i;
            continue;
        }
        bool matched = false;
        for (const auto& kv : foldMap) {
            size_t len = std::strlen(kv.first);
            if (i + len <= input.size() && input.compare(i, len, kv.first) == 0) {
                out.push_back(kv.second);
                lastSpace = false;
                i += len;
                matched = true;
                break;
            }
        }
        if (!matched) {
            out.push_back(input[i]);
            lastSpace = false;
            ++i;
        }
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

static std::string generateUniqueMaterialCode(Database& db) {
    int64_t nextNum = 1;
    try {
        json codes = db.query("SELECT code FROM materials WHERE code LIKE 'NVL%'");
        for (const auto& row : codes) {
            std::string c = row.value("code", "");
            if (c.size() > 3) {
                try { nextNum = std::max(nextNum, std::stoll(c.substr(3)) + 1); } catch (...) {}
            }
        }
    } catch (...) {}
    while (true) {
        char buf[32];
        snprintf(buf, sizeof(buf), "NVL%03lld", static_cast<long long>(nextNum));
        auto ex = db.queryRow("SELECT id FROM materials WHERE UPPER(code) = UPPER(:c) LIMIT 1", {{":c", std::string(buf)}});
        if (ex.is_null()) return std::string(buf);
        ++nextNum;
    }
}

static json findDuplicateMaterial(Database& db, const std::string& name, int64_t excludeId = 0) {
    std::string targetKey = normalizeMaterialKey(name);
    if (targetKey.empty()) return nullptr;
    json rows = db.query("SELECT id, code, name, unit, quantity, cost_price FROM materials WHERE status = 'active' ORDER BY id ASC");
    for (const auto& r : rows) {
        int64_t rid = r.value("id", int64_t(0));
        if (rid <= 0 || rid == excludeId) continue;
        if (normalizeMaterialKey(r.value("name", "")) == targetKey) return r;
    }
    return nullptr;
}

void ApiHandlers::handleOperations(const httplib::Request& req, httplib::Response& res) {
    auto& db = Database::instance();
    json body = parseBody(req);
    std::string action = getAction(req, body);
    if (Dot6Handlers::handleDot6Operations(action, req, res, db, body)) return;

    if (action == "admin_alerts") {
        ensureInventoryRecipeSchema(db);
        json alerts = db.query("SELECT id, type, order_id, table_code, title, message, created_at FROM app_notifications WHERE COALESCE(is_read_admin, 0) = 0 AND type LIKE 'ADMIN_%' ORDER BY id DESC LIMIT 20");
        json expSoon = db.query(R"(
            SELECT mb.id, mb.material_id, m.name as material_name, mb.batch_code, mb.expiry_date, mb.remaining_qty, m.unit
            FROM material_batches mb JOIN materials m ON m.id = mb.material_id
            WHERE mb.remaining_qty > 0 AND mb.expiry_date != '' AND date(mb.expiry_date) <= date('now', '+2 days', 'localtime')
            ORDER BY mb.expiry_date ASC LIMIT 20
        )");
        sendJson(res, {{"success", true}, {"alerts", alerts}, {"expiring_batches", expSoon}});
        return;
    }
    if (action == "ack_admin_alert") {
        ensureInventoryRecipeSchema(db);
        int64_t nid = 0;
        try { nid = std::stoll(BodyParser::getParam(req, body, "notification_id", "0")); } catch (...) {}
        if (nid > 0) db.execute("UPDATE app_notifications SET is_read_admin = 1 WHERE id = :id", {{":id", nid}});
        else db.execute("UPDATE app_notifications SET is_read_admin = 1 WHERE type LIKE 'ADMIN_%'");
        sendJson(res, {{"success", true}});
        return;
    }
    if (action == "customer_crm") {
        ensureInventoryRecipeSchema(db);
        std::string phone = BodyParser::getParam(req, body, "phone", "");
        if (!phone.empty()) {
            auto cRow = db.queryRow("SELECT * FROM customers WHERE phone = :p LIMIT 1", {{":p", phone}});
            sendJson(res, {{"success", true}, {"customer", cRow.is_null() ? json(nullptr) : cRow}});
            return;
        }
        json list = db.query("SELECT * FROM customers ORDER BY total_spent DESC, id DESC LIMIT 100");
        sendJson(res, {{"success", true}, {"data", list}});
        return;
    }

    // INV-02: Read-only BOM & recipe queries work on both GET and POST
    if (action == "get_bom_matrix") {
        if (!requireModule(res, "inventory_recipes", "Quản Lý Kho & Định Lượng")) return;
        ensureInventoryRecipeSchema(db);
        json prods = db.query("SELECT p.id, p.name, p.price, COALESCE(c.name, 'Khác') as category_name FROM products p LEFT JOIN categories c ON c.id = p.category_id WHERE p.status = 'active' ORDER BY c.name ASC, p.name ASC");
        json recs = db.query("SELECT pr.product_id, pr.material_id, pr.quantity_per_unit, m.name as material_name, m.unit, COALESCE(m.cost_price, 0) as cost_price, COALESCE(m.cost_class, 'direct_bom') as cost_class FROM product_recipes pr JOIN materials m ON m.id = pr.material_id ORDER BY m.name ASC");
        std::map<int64_t, json> recMap;
        for (const auto& r : recs) {
            int64_t pid = r.value("product_id", int64_t(0));
            if (!recMap.count(pid)) recMap[pid] = json::array();
            recMap[pid].push_back(r);
        }
        json out = json::array();
        for (auto& p : prods) {
            int64_t pid = p.value("id", int64_t(0));
            double price = getDouble(p, "price", 0.0);
            json rList = recMap.count(pid) ? recMap[pid] : json::array();
            double bomCost = 0.0;
            for (const auto& r : rList) {
                bomCost += getDouble(r, "quantity_per_unit", 0.0) * getDouble(r, "cost_price", 0.0);
            }
            double marginVnd = price - bomCost;
            double marginPct = (price > 0.0 && !rList.empty()) ? std::round(((marginVnd / price) * 1000.0)) / 10.0 : -1.0;
            p["recipes"] = rList;
            p["recipe_count"] = rList.size();
            p["bom_cost"] = std::round(bomCost);
            p["margin_vnd"] = std::round(marginVnd);
            p["margin_pct"] = marginPct;
            out.push_back(p);
        }
        sendJson(res, {{"success", true}, {"data", out}});
        return;
    }

    if (req.method == "GET") {
        if (action == "materials" || action.empty()) {
            if (!requireModule(res, "inventory_recipes", "Quản Lý Kho & Định Lượng")) return;
            json mats = db.query("SELECT *, COALESCE(NULLIF(code, ''), 'NVL' || printf('%03d', id)) AS code FROM materials WHERE status = 'active' ORDER BY id ASC");
            sendJson(res, {{"success", true}, {"data", mats}});
            return;
        }
        if (action == "transactions") {
            if (!requireModule(res, "inventory_recipes", "Quản Lý Kho & Định Lượng")) return;
            json tx = db.query("SELECT * FROM material_transactions ORDER BY id DESC LIMIT 50");
            sendJson(res, {{"success", true}, {"data", tx}});
            return;
        }
        if (action == "attendances") {
            if (!requireModule(res, "staff_shifts", "Nhân Viên, Phân Ca & Chấm Công")) return;
            json att = db.query("SELECT * FROM attendances ORDER BY id DESC LIMIT 50");
            sendJson(res, {{"success", true}, {"data", att}});
            return;
        }
        if (action == "get_realtime_staff") {
            if (!requireModule(res, "staff_shifts", "Nhân Viên, Phân Ca & Chấm Công")) return;
            ensureHrPayrollSchema(db);
            autoProcessShifts(db);
            std::string nowTs = getCurrentTimestamp();
            std::time_t nowSec = parseTimestampLocal(nowTs);
            std::string serverTime = (nowTs.size() >= 19) ? nowTs.substr(11, 8) : nowTs;

            json rows = db.query(R"(
                SELECT a.id AS attendance_id, a.user_id, a.check_in_time, a.device_info,
                       a.hourly_rate AS att_rate,
                       COALESCE(a.last_heartbeat_at, '') AS last_heartbeat_at,
                       COALESCE(a.shift_type, 'regular') AS shift_type,
                       COALESCE(a.is_overtime_approved, 0) AS is_overtime_approved,
                       COALESCE(a.overtime_multiplier, 1.0) AS overtime_multiplier,
                       COALESCE(a.source, 'auto_login') AS source,
                       COALESCE(a.device_name, '') AS device_name,
                       COALESCE(a.verify_mode, '') AS verify_mode,
                       COALESCE(a.photo_path, '') AS photo_path,
                       u.username, u.fullname, u.user_code, u.role,
                       u.hourly_rate AS user_rate, u.last_active_at
                FROM attendances a
                JOIN users u ON a.user_id = u.id
                WHERE a.status = 'working'
                ORDER BY a.check_in_time DESC
            )");

            int cashier = 0, kitchen = 0, waiter = 0, admin = 0;
            json staffList = json::array();
            for (const auto& r : rows) {
                std::string role = r.value("role", "");
                if (role == "cashier") cashier++;
                else if (role == "kitchen") kitchen++;
                else if (role == "waiter") waiter++;
                else if (role == "admin") admin++;

                std::string checkIn = r.value("check_in_time", "");
                std::string checkInDisp = (checkIn.size() >= 16) ? checkIn.substr(11, 5) : checkIn;
                double attRate = r.value("att_rate", 0.0);
                double userRate = r.value("user_rate", 0.0);
                double rate = (attRate > 0.0) ? attRate : userRate;

                std::string hbAt = r.value("last_heartbeat_at", "");
                std::string lastActive = !hbAt.empty() ? hbAt : r.value("last_active_at", "");
                std::time_t activeSec = parseTimestampLocal(lastActive);
                bool recentlyActive = (activeSec > 0 && nowSec >= activeSec && (nowSec - activeSec) <= 120);

                staffList.push_back({
                    {"attendance_id", r.value("attendance_id", int64_t(0))},
                    {"user_id", r.value("user_id", int64_t(0))},
                    {"username", r.value("username", "")},
                    {"fullname", r.value("fullname", "")},
                    {"user_code", r.value("user_code", "")},
                    {"role", role},
                    {"check_in_display", checkInDisp},
                    {"elapsed_display", formatElapsedHMS(checkIn, nowTs)},
                    {"hourly_rate", rate},
                    {"is_recently_active", recentlyActive},
                    {"last_heartbeat_at", lastActive},
                    {"shift_type", r.value("shift_type", "regular")},
                    {"is_overtime_approved", r.value("is_overtime_approved", 0) == 1},
                    {"overtime_multiplier", r.value("overtime_multiplier", 1.0)},
                    {"source", r.value("source", "auto_login")},
                    {"device_name", r.value("device_name", "")},
                    {"verify_mode", r.value("verify_mode", "")},
                    {"photo_path", r.value("photo_path", "")},
                    {"device_info", r.value("device_info", "")}
                });
            }

            sendJson(res, {
                {"success", true},
                {"server_time", serverTime},
                {"summary", {
                    {"cashier", cashier},
                    {"kitchen", kitchen},
                    {"waiter", waiter},
                    {"admin", admin},
                    {"total_working", static_cast<int>(staffList.size())}
                }},
                {"staff_list", staffList}
            });
            return;
        }
        if (action == "get_payroll") {
            if (!requireModule(res, "staff_shifts", "Nhân Viên, Phân Ca & Chấm Công")) return;
            ensureHrPayrollSchema(db);
            autoProcessShifts(db);
            ShiftCfg cfg = loadShiftCfg(db);
            std::string nowTs = getCurrentTimestamp();
            std::string month = req.has_param("month") ? req.get_param_value("month") : getCurrentDate().substr(0, 7);
            if (month.empty()) month = getCurrentDate().substr(0, 7);
            std::string monthPrefix = month + "%";

            // [HR-04] Include inactive/former staff who still have attendance records in the selected month
            json users = db.query(
                "SELECT id, user_code, fullname, username, role, hourly_rate, status FROM users "
                "WHERE status = 'active' OR id IN (SELECT DISTINCT user_id FROM attendances WHERE work_date LIKE :mp) "
                "ORDER BY id ASC",
                {{":mp", monthPrefix}}
            );
            json monthAtts = db.query(
                "SELECT id, user_id, work_date, check_in_time, check_out_time, work_hours, "
                "COALESCE(regular_hours, 0) as regular_hours, COALESCE(overtime_hours, 0) as overtime_hours, "
                "COALESCE(overtime_multiplier, 1.0) as overtime_multiplier, COALESCE(overtime_pay, 0) as overtime_pay, "
                "COALESCE(is_overtime_approved, 0) as is_overtime_approved, COALESCE(shift_type, 'regular') as shift_type, "
                "hourly_rate, total_pay, status "
                "FROM attendances WHERE work_date LIKE :mp ORDER BY id DESC",
                {{":mp", monthPrefix}}
            );

            std::map<int64_t, int> kpiScoreMap;
            try {
                json kRows = db.query("SELECT user_id, COALESCE(SUM(points_delta), 0) as pts FROM kpi_logs WHERE substr(created_at, 1, 7) = :m GROUP BY user_id", {{":m", month}});
                for (const auto& kr : kRows) {
                    kpiScoreMap[kr.value("user_id", int64_t(0))] = kr.value("pts", 0);
                }
            } catch (...) {}

            struct UserAgg {
                double regularHours = 0.0;
                double overtimeHours = 0.0;
                double totalHours = 0.0;
                double basePay = 0.0;
                double overtimePay = 0.0;
                double totalSalary = 0.0;
                std::map<std::string, int> shiftsPerDay;
            };
            std::map<int64_t, UserAgg> aggMap;

            for (const auto& a : monthAtts) {
                int64_t uid = a.value("user_id", int64_t(0));
                std::string wdate = a.value("work_date", "");
                std::string status = a.value("status", "");
                double rate = a.value("hourly_rate", 0.0);
                double hrs = a.value("work_hours", 0.0);
                double regH = a.value("regular_hours", 0.0);
                double otH = a.value("overtime_hours", 0.0);
                double otPay = a.value("overtime_pay", 0.0);
                double pay = a.value("total_pay", 0.0);
                if (status == "working") {
                    bool isOt = (a.value("is_overtime_approved", 0) == 1) || (a.value("shift_type", "regular") == "overtime");
                    double multOut = 1.0;
                    computeAttendancePay(cfg, a.value("check_in_time", ""), nowTs, rate, isOt, a.value("overtime_multiplier", 1.0), hrs, regH, otH, multOut, otPay, pay);
                } else if (regH <= 0.0 && otH <= 0.0 && hrs > 0.0) {
                    regH = hrs;
                }
                auto& ag = aggMap[uid];
                ag.regularHours += regH;
                ag.overtimeHours += otH;
                ag.totalHours += hrs;
                ag.overtimePay += otPay;
                ag.basePay += std::max(0.0, pay - otPay);
                ag.totalSalary += pay;
                if (!wdate.empty()) ag.shiftsPerDay[wdate]++;
            }

            json cycleRow = db.queryRow("SELECT * FROM payroll_cycles WHERE month_key = :m LIMIT 1", {{":m", month}});
            json savedItems = db.query("SELECT * FROM payroll_items WHERE month_key = :m ORDER BY user_id ASC", {{":m", month}});
            std::map<int64_t, json> savedItemMap;
            for (const auto& si : savedItems) {
                savedItemMap[si.value("user_id", int64_t(0))] = si;
            }

            double totalCompanyHours = 0.0;
            double totalCompanyOtHours = 0.0;
            double totalCompanySalary = 0.0;
            json payrollSummary = json::array();
            for (const auto& u : users) {
                int64_t uid = u.value("id", int64_t(0));
                std::string fullname = u.value("fullname", "");
                if (fullname.empty()) fullname = u.value("username", "");
                double rate = u.value("hourly_rate", 0.0);
                const auto& ag = aggMap[uid];
                int totalShifts = 0;
                for (const auto& kv : ag.shiftsPerDay) {
                    totalShifts += std::min(kv.second, 2);
                }
                double regRounded = std::round(ag.regularHours * 100.0) / 100.0;
                double otRounded = std::round(ag.overtimeHours * 100.0) / 100.0;
                double hrsRounded = std::round(ag.totalHours * 100.0) / 100.0;
                double baseRounded = std::round(ag.basePay);
                double otPayRounded = std::round(ag.overtimePay);
                double salRounded = std::round(ag.totalSalary);
                int kpiScore = kpiScoreMap.count(uid) ? kpiScoreMap[uid] : 0;

                double kpiBonus = 0.0, allowance = 0.0, advDed = 0.0, penalty = 0.0, netPay = salRounded;
                int isPaid = 0;
                std::string itemNote;
                if (savedItemMap.count(uid)) {
                    const auto& si = savedItemMap[uid];
                    kpiBonus = si.value("kpi_bonus", 0.0);
                    allowance = si.value("allowance", 0.0);
                    advDed = si.value("advance_deduction", 0.0);
                    penalty = si.value("penalty", 0.0);
                    isPaid = si.value("is_paid", 0);
                    itemNote = si.value("note", "");
                    if (!cycleRow.is_null() && cycleRow.value("status", "draft") != "draft") {
                        netPay = si.value("net_pay", salRounded);
                    } else {
                        netPay = std::max(0.0, std::round(salRounded + kpiBonus + allowance - advDed - penalty));
                    }
                } else {
                    kpiBonus = (kpiScore > 0) ? std::round(kpiScore * cfg.kpiPointValueVnd) : 0.0;
                    netPay = std::max(0.0, std::round(salRounded + kpiBonus));
                }

                totalCompanyHours += hrsRounded;
                totalCompanyOtHours += otRounded;
                totalCompanySalary += netPay;

                payrollSummary.push_back({
                    {"user_id", uid},
                    {"user_code", u.value("user_code", "")},
                    {"fullname", fullname},
                    {"role", u.value("role", "")},
                    {"user_status", u.value("status", "active")},
                    {"hourly_rate", rate},
                    {"total_shifts", totalShifts},
                    {"regular_hours", regRounded},
                    {"overtime_hours", otRounded},
                    {"total_hours", hrsRounded},
                    {"base_pay", baseRounded},
                    {"overtime_pay", otPayRounded},
                    {"total_salary", salRounded},
                    {"kpi_score", kpiScore},
                    {"kpi_bonus", kpiBonus},
                    {"allowance", allowance},
                    {"advance_deduction", advDed},
                    {"penalty", penalty},
                    {"net_pay", netPay},
                    {"is_paid", isPaid == 1},
                    {"note", itemNote}
                });
            }

            std::string filterUid = req.has_param("user_id") ? req.get_param_value("user_id") : "";
            std::string filterSearch = req.has_param("search") ? req.get_param_value("search") : "";
            std::string filterFrom = req.has_param("from_date") ? req.get_param_value("from_date") : "";
            std::string filterTo = req.has_param("to_date") ? req.get_param_value("to_date") : "";
            std::string filterStatus = req.has_param("status") ? req.get_param_value("status") : "";

            std::string whereSql = "WHERE 1=1";
            std::vector<std::pair<std::string, json>> params;
            if (!filterFrom.empty() || !filterTo.empty()) {
                if (!filterFrom.empty()) {
                    whereSql += " AND work_date >= :from_d";
                    params.emplace_back(":from_d", filterFrom);
                }
                if (!filterTo.empty()) {
                    whereSql += " AND work_date <= :to_d";
                    params.emplace_back(":to_d", filterTo);
                }
            } else {
                whereSql += " AND work_date LIKE :mp";
                params.emplace_back(":mp", monthPrefix);
            }
            if (!filterUid.empty() && filterUid != "all") {
                whereSql += " AND user_id = :fuid";
                try { params.emplace_back(":fuid", static_cast<int64_t>(std::stoll(filterUid))); } catch (...) { params.emplace_back(":fuid", int64_t(0)); }
            }
            if (!filterStatus.empty() && filterStatus != "all") {
                whereSql += " AND status = :fstatus";
                params.emplace_back(":fstatus", filterStatus);
            }
            if (!filterSearch.empty()) {
                whereSql += " AND (LOWER(user_name) LIKE :fsearch OR LOWER(user_code) LIKE :fsearch)";
                std::string sLower = filterSearch;
                std::transform(sLower.begin(), sLower.end(), sLower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                params.emplace_back(":fsearch", "%" + sLower + "%");
            }

            // [HR-04] Server-side pagination (or full export when limit=all) instead of hardcoded LIMIT 200 truncation
            std::string limitParam = req.has_param("limit") ? req.get_param_value("limit") : "";
            int page = 1;
            int pageSize = 50;
            try { if (req.has_param("page")) page = std::max(1, std::stoi(req.get_param_value("page"))); } catch (...) {}
            try { if (req.has_param("page_size")) pageSize = std::max(10, std::min(500, std::stoi(req.get_param_value("page_size")))); } catch (...) {}
            bool fetchAll = (limitParam == "all");
            int64_t totalRecords = db.queryScalar("SELECT COUNT(*) FROM attendances " + whereSql, params).get<int64_t>();
            std::string limitClause = fetchAll ? " LIMIT 5000" : (" LIMIT " + std::to_string(pageSize) + " OFFSET " + std::to_string((page - 1) * pageSize));

            json records = db.query(
                "SELECT id, user_id, user_name, user_code, user_role, work_date, check_in_time, check_out_time, "
                "work_hours, COALESCE(regular_hours, 0) as regular_hours, COALESCE(overtime_hours, 0) as overtime_hours, "
                "COALESCE(overtime_multiplier, 1.0) as overtime_multiplier, COALESCE(overtime_pay, 0) as overtime_pay, "
                "COALESCE(is_overtime_approved, 0) as is_overtime_approved, COALESCE(shift_type, 'regular') as shift_type, "
                "COALESCE(last_heartbeat_at, '') as last_heartbeat_at, "
                "COALESCE(source, 'auto_login') as source, COALESCE(device_name, '') as device_name, "
                "COALESCE(verify_mode, '') as verify_mode, COALESCE(photo_path, '') as photo_path, "
                "hourly_rate, total_pay, status, device_info, note "
                "FROM attendances " + whereSql + " ORDER BY id DESC" + limitClause,
                params
            );
            for (auto& rec : records) {
                if (rec.value("status", "") == "working") {
                    bool isOt = (rec.value("is_overtime_approved", 0) == 1) || (rec.value("shift_type", "regular") == "overtime");
                    double hrs = 0.0, rh = 0.0, oh = 0.0, om = 1.0, op = 0.0, pay = 0.0;
                    computeAttendancePay(cfg, rec.value("check_in_time", ""), nowTs, rec.value("hourly_rate", 0.0), isOt, rec.value("overtime_multiplier", 1.0), hrs, rh, oh, om, op, pay);
                    rec["work_hours"] = hrs;
                    rec["regular_hours"] = rh;
                    rec["overtime_hours"] = oh;
                    rec["overtime_multiplier"] = om;
                    rec["overtime_pay"] = op;
                    rec["total_pay"] = pay;
                }
            }

            sendJson(res, {
                {"success", true},
                {"month", month},
                {"total_company_hours", std::round(totalCompanyHours * 100.0) / 100.0},
                {"total_company_ot_hours", std::round(totalCompanyOtHours * 100.0) / 100.0},
                {"total_company_salary", std::round(totalCompanySalary)},
                {"payroll_summary", payrollSummary},
                {"attendance_records", records},
                {"total_records", totalRecords},
                {"page", fetchAll ? 1 : page},
                {"page_size", fetchAll ? static_cast<int>(totalRecords) : pageSize},
                {"cycle", cycleRow.is_null() ? json(nullptr) : cycleRow}
            });
            return;
        }
        if (action == "get_shift_settings") {
            if (!requireModule(res, "staff_shifts", "Nhân Viên, Phân Ca & Chấm Công")) return;
            ShiftCfg cfg = loadShiftCfg(db);
            sendJson(res, {
                {"success", true},
                {"data", {
                    {"shift1_name", cfg.s1Name},
                    {"shift1_start", cfg.s1Start},
                    {"shift1_end", cfg.s1End},
                    {"shift2_name", cfg.s2Name},
                    {"shift2_start", cfg.s2Start},
                    {"shift2_end", cfg.s2End},
                    {"shift_grace_minutes", cfg.graceMinutes},
                    {"shift_autoclose_enabled", cfg.autoClose ? 1 : 0},
                    {"shift_disconnect_timeout_minutes", cfg.disconnectTimeoutMinutes},
                    {"overtime_enabled", cfg.overtimeEnabled ? 1 : 0},
                    {"ot_weekday_rate", cfg.otWeekdayRate},
                    {"ot_weekend_rate", cfg.otWeekendRate},
                    {"ot_holiday_rate", cfg.otHolidayRate},
                    {"night_shift_bonus_pct", cfg.nightBonusPct},
                    {"standard_daily_hours", cfg.standardDailyHours},
                    {"allow_overnight_shift", cfg.allowOvernightShift ? 1 : 0},
                    {"pos_blind_handover", cfg.posBlindHandover ? 1 : 0},
                    {"kpi_point_value_vnd", cfg.kpiPointValueVnd}
                }}
            });
            return;
        }
    }

    if (req.method == "POST") {
        if (action == "add_transaction") {
            if (!requireModule(res, "inventory_recipes", "Quản Lý Kho & Định Lượng")) return;
            int64_t matId = body.value("material_id", 0);
            std::string type = body.value("trans_type", "in"); // in, out, loss
            std::string dbType = (type == "in") ? "import" : type;
            double qty = body.value("quantity", 0.0);
            double price = body.value("unit_price", 0.0);
            std::string note = body.value("note", "");

            auto mat = db.queryRow("SELECT name, unit, quantity FROM materials WHERE id = :id", {{":id", matId}});
            if (mat.is_null()) {
                sendError(res, "Nguyên vật liệu không tồn tại!");
                return;
            }

            std::string matName = mat.value("name", "");
            std::string unit = mat.value("unit", "kg");
            double currentQty = mat.value("quantity", 0.0);
            double newQty = (type == "in" || type == "import") ? (currentQty + qty) : (currentQty - qty);

            db.beginTransaction();
            db.execute(R"(
                INSERT INTO material_transactions (material_id, material_name, trans_type, quantity, unit, unit_price, total_cost, note)
                VALUES (:id, :name, :type, :qty, :unit, :price, :cost, :note)
            )", {
                {":id", matId}, {":name", matName}, {":type", dbType},
                {":qty", qty}, {":unit", unit}, {":price", price},
                {":cost", qty * price}, {":note", note}
            });

            db.execute("UPDATE materials SET quantity = :q WHERE id = :id", {{":q", newQty}, {":id", matId}});
            std::string expDate = body.value("expiry_date", "");
            if (dbType == "import" && qty > 0.0) {
                std::string bCode = "LOT-" + getCurrentDate() + "-" + std::to_string(matId);
                db.execute("INSERT INTO material_batches (material_id, batch_code, expiry_date, remaining_qty, unit_cost) VALUES (:mid, :bc, :ed, :rq, :uc)",
                           {{":mid", matId}, {":bc", bCode}, {":ed", expDate}, {":rq", qty}, {":uc", price}});
            } else if (dbType == "loss" && qty > 0.0) {
                // FEFO batch deduction on loss
                double remLoss = qty;
                json batches = db.query("SELECT id, remaining_qty FROM material_batches WHERE material_id = :mid AND remaining_qty > 0 ORDER BY CASE WHEN expiry_date IS NULL OR expiry_date = '' THEN 1 ELSE 0 END, expiry_date ASC, id ASC", {{":mid", matId}});
                for (const auto& b : batches) {
                    if (remLoss <= 0.0001) break;
                    double bQty = b.value("remaining_qty", 0.0);
                    double take = std::min(remLoss, bQty);
                    db.execute("UPDATE material_batches SET remaining_qty = MAX(0, remaining_qty - :t) WHERE id = :bid", {{":t", take}, {":bid", b.value("id", int64_t(0))}});
                    remLoss -= take;
                }
                double lossCost = qty * price;
                if (lossCost > 0.0) {
                    db.execute(R"(
                        INSERT INTO finance_expenses (expense_date, category, description, supplier, amount, vat_amount, source, created_by, created_at)
                        VALUES (:d, 'Hao hụt / Hủy nguyên liệu', :desc, 'Kho nội bộ', :amt, 0, 'inventory_loss', 'Hệ thống Kho', :ca)
                    )", {{":d", getCurrentDate()}, {":desc", "[Xuất hủy] " + matName + " (" + formatQty1(qty) + " " + unit + ")" + (note.empty() ? "" : (" - " + note))}, {":amt", lossCost}, {":ca", getCurrentTimestamp()}});
                }
                try {
                    db.execute("INSERT INTO app_notifications (type, order_id, table_code, title, message, is_read_waiter, is_read_cashier, is_read_admin, created_at) VALUES ('ADMIN_INVENTORY_LOSS', 0, 'KHO', :t, :m, 1, 1, 0, :ca)",
                               {{":t", "Xuất hủy nguyên liệu: " + matName}, {":m", "Đã xuất hủy " + formatQty1(qty) + " " + unit + " (" + std::to_string(static_cast<int64_t>(std::round(lossCost))) + "đ) và hạch toán vào chi phí hao hụt."}, {":ca", getCurrentTimestamp()}});
                } catch (...) {}
            }
            db.commit();

            sendJson(res, {{"success", true}, {"message", "Ghi nhận phiếu kho thành công!"}, {"new_quantity", newQty}});
            return;
        }
        if (action == "clone_recipes") {
            if (!requireModule(res, "inventory_recipes", "Quản Lý Kho & Định Lượng")) return;
            auto userOpt = AuthService::instance().authenticate(req);
            if (!userOpt || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
                sendError(res, "Chỉ Chủ quán (Admin) mới được nhân bản định mức!", userOpt ? 403 : 401);
                return;
            }
            ensureInventoryRecipeSchema(db);
            int64_t fromId = body.value("from_product_id", int64_t(0));
            int64_t toId = body.value("to_product_id", int64_t(0));
            double scale = getDouble(body, "scale", 1.0);
            if (scale <= 0.0 || scale > 10.0) scale = 1.0;
            if (fromId <= 0 || toId <= 0 || fromId == toId) {
                sendError(res, "Vui lòng chọn 2 món khác nhau để nhân bản công thức!", 400);
                return;
            }
            auto srcRows = db.query("SELECT material_id, quantity_per_unit FROM product_recipes WHERE product_id = :fid", {{":fid", fromId}});
            db.beginTransaction();
            db.execute("DELETE FROM product_recipes WHERE product_id = :tid", {{":tid", toId}});
            for (const auto& sr : srcRows) {
                int64_t mid = sr.value("material_id", int64_t(0));
                double q = getDouble(sr, "quantity_per_unit", 0.0) * scale;
                if (mid > 0 && q > 0.0) {
                    db.execute("INSERT INTO product_recipes (product_id, material_id, quantity_per_unit) VALUES (:pid, :mid, :q)",
                               {{":pid", toId}, {":mid", mid}, {":q", q}});
                }
            }
            db.commit();
            sendJson(res, {{"success", true}, {"copied_count", srcRows.size()}, {"message", "Đã nhân bản " + std::to_string(srcRows.size()) + " dòng nguyên liệu thành công!"}});
            return;
        }
        if (action == "get_recipes") {
            ensureInventoryRecipeSchema(db);
            int64_t prodId = 0;
            try { prodId = std::stoll(BodyParser::getParam(req, body, "product_id", "0")); } catch (...) {}
            if (prodId <= 0) {
                auto all = db.query("SELECT pr.*, m.name as material_name, m.unit FROM product_recipes pr JOIN materials m ON m.id = pr.material_id ORDER BY pr.product_id ASC");
                sendJson(res, {{"success", true}, {"data", all}});
                return;
            }
            auto rows = db.query("SELECT pr.*, m.name as material_name, m.unit FROM product_recipes pr JOIN materials m ON m.id = pr.material_id WHERE pr.product_id = :pid ORDER BY m.name ASC", {{":pid", prodId}});
            sendJson(res, {{"success", true}, {"data", rows}});
            return;
        }
        if (action == "save_recipes") {
            if (!requireModule(res, "inventory_recipes", "Quản Lý Kho & Định Lượng")) return;
            auto userOpt = AuthService::instance().authenticate(req);
            if (!userOpt || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
                sendError(res, "Chỉ Chủ quán (Admin) mới được thiết lập định mức nguyên liệu!", userOpt ? 403 : 401);
                return;
            }
            ensureInventoryRecipeSchema(db);
            int64_t prodId = body.value("product_id", int64_t(0));
            if (prodId <= 0) { sendError(res, "Thiếu product_id!"); return; }
            db.beginTransaction();
            db.execute("DELETE FROM product_recipes WHERE product_id = :pid", {{":pid", prodId}});
            if (body.contains("items") && body["items"].is_array()) {
                for (const auto& it : body["items"]) {
                    int64_t matId = it.value("material_id", int64_t(0));
                    double qtyPerUnit = it.value("quantity_per_unit", 0.0);
                    if (matId > 0 && qtyPerUnit > 0.0) {
                        db.execute("INSERT INTO product_recipes (product_id, material_id, quantity_per_unit) VALUES (:pid, :mid, :q)",
                                   {{":pid", prodId}, {":mid", matId}, {":q", qtyPerUnit}});
                    }
                }
            }
            db.commit();
            sendJson(res, {{"success", true}, {"message", "Đã lưu định lượng công thức cho món!"}});
            return;
        }
        if (action == "manual_checkout") {
            if (!requireModule(res, "staff_shifts", "Nhân Viên, Phân Ca & Chấm Công")) return;
            int64_t attId = body.value("attendance_id", int64_t(0));
            int64_t userId = body.value("user_id", int64_t(0));
            std::string nowTs = getCurrentTimestamp();

            if (attId > 0) {
                auto row = db.queryRow("SELECT user_id FROM attendances WHERE id = :id", {{":id", attId}});
                if (!row.is_null() && userId <= 0) {
                    userId = row.value("user_id", int64_t(0));
                }
                closeStaffAttendance(db, attId, nowTs, "Quản lý chốt ca thủ công");
            } else if (userId > 0) {
                json openRows = db.query("SELECT id FROM attendances WHERE user_id = :uid AND status = 'working'", {{":uid", userId}});
                for (const auto& r : openRows) {
                    closeStaffAttendance(db, r.value("id", int64_t(0)), nowTs, "Quản lý chốt ca thủ công");
                }
            } else {
                sendError(res, "Thiếu thông tin ca làm việc!");
                return;
            }

            if (userId > 0) {
                auto rem = db.queryRow("SELECT COUNT(*) AS cnt FROM attendances WHERE user_id = :uid AND status = 'working'", {{":uid", userId}});
                if (rem.is_null() || rem.value("cnt", 0) == 0) {
                    db.execute("UPDATE users SET is_online = 0 WHERE id = :uid", {{":uid", userId}});
                }
            }
            sendJson(res, {{"success", true}, {"message", "Đã chốt ca thành công!"}});
            return;
        }
        if (action == "update_hourly_rate") {
            if (!requireModule(res, "staff_shifts", "Nhân Viên, Phân Ca & Chấm Công")) return;
            int64_t userId = body.value("user_id", int64_t(0));
            double rate = body.value("hourly_rate", 0.0);
            if (userId <= 0 || rate < 0) {
                sendError(res, "Thông tin mức lương không hợp lệ!");
                return;
            }
            db.execute("UPDATE users SET hourly_rate = :r WHERE id = :uid", {{":r", rate}, {":uid", userId}});
            db.execute("UPDATE attendances SET hourly_rate = :r WHERE user_id = :uid AND status = 'working'", {{":r", rate}, {":uid", userId}});
            sendJson(res, {{"success", true}, {"message", "Đã cập nhật mức lương/giờ!"}});
            return;
        }
        if (action == "save_shift_settings") {
            if (!requireModule(res, "staff_shifts", "Nhân Viên, Phân Ca & Chấm Công")) return;
            auto upsert = [&](const std::string& k, const std::string& v) {
                db.execute(
                    "INSERT OR REPLACE INTO store_settings (setting_key, setting_value) VALUES (:k, :v)",
                    {{":k", k}, {":v", v}}
                );
            };
            auto boolFlag = [&](const char* key, int defVal) -> int {
                if (!body.contains(key)) return defVal;
                if (body[key].is_boolean()) return body[key].get<bool>() ? 1 : 0;
                if (body[key].is_number()) return (body[key].get<int>() != 0) ? 1 : 0;
                return (body.value(key, std::string(defVal ? "1" : "0")) != "0") ? 1 : 0;
            };
            db.beginTransaction();
            upsert("shift1_name", body.value("shift1_name", std::string("Ca 1 (Ca Sáng)")));
            upsert("shift1_start", body.value("shift1_start", std::string("06:30")));
            upsert("shift1_end", body.value("shift1_end", std::string("12:30")));
            upsert("shift2_name", body.value("shift2_name", std::string("Ca 2 (Ca Chiều / Tối)")));
            upsert("shift2_start", body.value("shift2_start", std::string("12:30")));
            upsert("shift2_end", body.value("shift2_end", std::string("22:30")));
            upsert("shift_grace_minutes", std::to_string(std::max(0, body.value("shift_grace_minutes", 15))));
            upsert("shift_autoclose_enabled", std::to_string(boolFlag("shift_autoclose_enabled", 1)));
            upsert("shift_disconnect_timeout_minutes", std::to_string(std::max(5, body.value("shift_disconnect_timeout_minutes", 30))));
            upsert("overtime_enabled", std::to_string(boolFlag("overtime_enabled", 1)));
            upsert("ot_weekday_rate", std::to_string(std::max(1.0, body.value("ot_weekday_rate", 1.5))));
            upsert("ot_weekend_rate", std::to_string(std::max(1.0, body.value("ot_weekend_rate", 2.0))));
            upsert("ot_holiday_rate", std::to_string(std::max(1.0, body.value("ot_holiday_rate", 3.0))));
            upsert("night_shift_bonus_pct", std::to_string(std::max(0.0, body.value("night_shift_bonus_pct", 0.3))));
            upsert("standard_daily_hours", std::to_string(std::max(1.0, body.value("standard_daily_hours", 8.0))));
            upsert("allow_overnight_shift", std::to_string(boolFlag("allow_overnight_shift", 0)));
            upsert("pos_blind_handover", std::to_string(boolFlag("pos_blind_handover", 0)));
            upsert("kpi_point_value_vnd", std::to_string(std::max(0.0, body.value("kpi_point_value_vnd", 5000.0))));
            db.commit();
            sendJson(res, {{"success", true}, {"message", "Đã lưu cấu hình ca làm việc, Tăng Ca (OT) & Blind Handover!"}});
            return;
        }
        if (action == "approve_overtime") {
            if (!requireModule(res, "staff_shifts", "Nhân Viên, Phân Ca & Chấm Công")) return;
            ensureHrPayrollSchema(db);
            auto userOpt = AuthService::instance().authenticate(req);
            if (!userOpt || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
                sendError(res, "Chỉ Chủ quán (Admin) mới được duyệt Tăng Ca (OT)!", 403);
                return;
            }
            int64_t attId = body.value("attendance_id", int64_t(0));
            bool approved = body.value("approved", true);
            ShiftCfg cfg = loadShiftCfg(db);
            double mult = body.value("overtime_multiplier", 0.0);
            if (mult < 1.0) mult = cfg.otWeekdayRate;
            if (!approved) mult = 1.0;

            auto row = db.queryRow("SELECT * FROM attendances WHERE id = :id", {{":id", attId}});
            if (row.is_null()) { sendError(res, "Không tìm thấy lượt chấm công!", 404); return; }
            std::string monthKey = row.value("work_date", "").substr(0, 7);
            auto cyc = db.queryRow("SELECT status FROM payroll_cycles WHERE month_key = :m", {{":m", monthKey}});
            if (!cyc.is_null() && cyc.value("status", "draft") != "draft") {
                sendError(res, "Kỳ lương tháng " + monthKey + " đã khóa sổ/chi trả, không thể thay đổi OT!", 400);
                return;
            }

            db.execute(
                "UPDATE attendances SET is_overtime_approved = :app, shift_type = :st, overtime_multiplier = :om, approved_by = :ab WHERE id = :id",
                {{":app", approved ? 1 : 0}, {":st", approved ? "overtime" : "regular"}, {":om", mult}, {":ab", approved ? userOpt->fullname : ""}, {":id", attId}}
            );
            if (row.value("status", "") == "completed") {
                closeStaffAttendance(db, attId, row.value("check_out_time", ""), row.value("note", ""));
            }
            try {
                db.execute(R"(
                    INSERT INTO audit_logs (action_code, action_label, severity, order_id, order_code, table_code, amount_impact, reason, user_id, user_name, user_role, details, created_at)
                    VALUES ('OVERTIME_APPROVE', :albl, 'INFO', :oid, :unm, 'NHÂN SỰ OT', :mult, :rsn, :uid, :uname, :urole, :dtl, :cat)
                )", {
                    {":albl", approved ? "Duyệt Tăng Ca (OT)" : "Hủy duyệt Tăng Ca (OT)"},
                    {":oid", attId}, {":unm", row.value("user_name", "")}, {":mult", mult},
                    {":rsn", approved ? ("Hệ số OT x" + std::to_string(mult)) : "Chuyển về ca thường"},
                    {":uid", userOpt->id}, {":uname", userOpt->fullname}, {":urole", userOpt->role},
                    {":dtl", "Attendance ID #" + std::to_string(attId)}, {":cat", getCurrentTimestamp()}
                });
            } catch (...) {}
            sendJson(res, {{"success", true}, {"message", approved ? "Đã bật duyệt Tăng Ca (OT) cho nhân viên!" : "Đã tắt chế độ OT, trở về ca thường!"}});
            return;
        }
        if (action == "save_attendance_record") {
            if (!requireModule(res, "staff_shifts", "Nhân Viên, Phân Ca & Chấm Công")) return;
            ensureHrPayrollSchema(db);
            auto userOpt = AuthService::instance().authenticate(req);
            if (!userOpt || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
                sendError(res, "Chỉ Chủ quán (Admin) mới được sửa/thêm công!", 403);
                return;
            }
            int64_t attId = body.value("id", int64_t(0));
            int64_t uid = body.value("user_id", int64_t(0));
            std::string workDate = body.value("work_date", "");
            std::string checkIn = body.value("check_in_time", "");
            std::string checkOut = body.value("check_out_time", "");
            std::string reason = body.value("edit_reason", body.value("note", ""));
            bool isOtApproved = body.value("is_overtime_approved", false);
            double otMult = body.value("overtime_multiplier", 1.5);
            if (reason.empty()) {
                sendError(res, "Vui lòng nhập lý do chỉnh sửa/bổ sung công (bắt buộc cho Audit Log)!", 400);
                return;
            }
            if (checkIn.empty() || workDate.size() < 7) {
                sendError(res, "Thiếu Ngày làm hoặc Giờ vào hợp lệ!", 400);
                return;
            }
            if (!checkOut.empty() && parseTimestampLocal(checkOut) < parseTimestampLocal(checkIn)) {
                sendError(res, "Giờ ra (Check-out) phải sau Giờ vào (Check-in)!", 400);
                return;
            }

            std::string monthKey = workDate.substr(0, 7);
            auto cyc = db.queryRow("SELECT status FROM payroll_cycles WHERE month_key = :m", {{":m", monthKey}});
            if (!cyc.is_null() && cyc.value("status", "draft") != "draft") {
                sendError(res, "Kỳ lương tháng " + monthKey + " đã khóa sổ/chi trả, không được sửa công!", 400);
                return;
            }

            ShiftCfg cfg = loadShiftCfg(db);
            double rate = body.value("hourly_rate", 0.0);
            std::string stype = isOtApproved ? "overtime" : "regular";
            if (!isOtApproved) otMult = 1.0;

            if (attId > 0) {
                auto oldRow = db.queryRow("SELECT * FROM attendances WHERE id = :id", {{":id", attId}});
                if (oldRow.is_null()) { sendError(res, "Không tìm thấy bản ghi công!", 404); return; }
                std::string oldMonth = oldRow.value("work_date", "").substr(0, 7);
                auto oldCyc = db.queryRow("SELECT status FROM payroll_cycles WHERE month_key = :m", {{":m", oldMonth}});
                if (!oldCyc.is_null() && oldCyc.value("status", "draft") != "draft") {
                    sendError(res, "Kỳ lương tháng " + oldMonth + " đã khóa sổ, không được sửa công!", 400);
                    return;
                }
                if (rate <= 0.0) rate = oldRow.value("hourly_rate", 25000.0);

                double hrs = 0.0, rh = 0.0, oh = 0.0, om = otMult, op = 0.0, pay = 0.0;
                std::string st = checkOut.empty() ? "working" : "completed";
                if (!checkOut.empty()) {
                    computeAttendancePay(cfg, checkIn, checkOut, rate, isOtApproved, otMult, hrs, rh, oh, om, op, pay);
                }
                db.execute(R"(
                    UPDATE attendances SET work_date = :wd, check_in_time = :cin, check_out_time = :cout,
                        hourly_rate = :rate, work_hours = :hrs, regular_hours = :rh, overtime_hours = :oh,
                        overtime_multiplier = :om, overtime_pay = :op, total_pay = :pay, status = :st,
                        shift_type = :stype, is_overtime_approved = :otapp, note = :nt
                    WHERE id = :id
                )", {
                    {":wd", workDate}, {":cin", checkIn}, {":cout", checkOut.empty() ? json(nullptr) : json(checkOut)},
                    {":rate", rate}, {":hrs", hrs}, {":rh", rh}, {":oh", oh}, {":om", om}, {":op", op},
                    {":pay", pay}, {":st", st}, {":stype", stype}, {":otapp", isOtApproved ? 1 : 0},
                    {":nt", reason}, {":id", attId}
                });
                try {
                    db.execute(R"(
                        INSERT INTO audit_logs (action_code, action_label, severity, order_id, order_code, table_code, amount_impact, reason, user_id, user_name, user_role, details, created_at)
                        VALUES ('ATTENDANCE_EDIT', 'Sửa giờ chấm công nhân viên', 'WARN', :oid, :unm, 'BẢNG CÔNG', :pay, :rsn, :uid, :uname, :urole, :dtl, :cat)
                    )", {
                        {":oid", attId}, {":unm", oldRow.value("user_name", "")}, {":pay", pay}, {":rsn", reason},
                        {":uid", userOpt->id}, {":uname", userOpt->fullname}, {":urole", userOpt->role},
                        {":dtl", "Cũ: " + oldRow.value("check_in_time", "") + " -> " + oldRow.value("check_out_time", "---") + " | Mới: " + checkIn + " -> " + (checkOut.empty() ? "---" : checkOut)},
                        {":cat", getCurrentTimestamp()}
                    });
                } catch (...) {}
                sendJson(res, {{"success", true}, {"message", "Đã cập nhật lượt chấm công & ghi Audit Log!"}});
            } else {
                auto u = db.queryRow("SELECT id, username, fullname, user_code, role, COALESCE(hourly_rate, 25000) as hourly_rate FROM users WHERE id = :id", {{":id", uid}});
                if (u.is_null()) { sendError(res, "Vui lòng chọn nhân viên hợp lệ!", 400); return; }
                if (rate <= 0.0) rate = u.value("hourly_rate", 25000.0);
                double hrs = 0.0, rh = 0.0, oh = 0.0, om = otMult, op = 0.0, pay = 0.0;
                std::string st = checkOut.empty() ? "working" : "completed";
                if (!checkOut.empty()) {
                    computeAttendancePay(cfg, checkIn, checkOut, rate, isOtApproved, otMult, hrs, rh, oh, om, op, pay);
                }
                int64_t newAttId = db.execute(R"(
                    INSERT INTO attendances (user_id, user_name, user_code, user_role, work_date, check_in_time, check_out_time,
                        hourly_rate, work_hours, regular_hours, overtime_hours, overtime_multiplier, overtime_pay, total_pay,
                        status, device_info, last_heartbeat_at, shift_type, is_overtime_approved, approved_by, note)
                    VALUES (:uid, :uname, :ucode, :urole, :wd, :cin, :cout, :rate, :hrs, :rh, :oh, :om, :op, :pay, :st, 'Admin Manual', :hb, :stype, :otapp, :ab, :nt)
                )", {
                    {":uid", uid}, {":uname", u.value("fullname", u.value("username", ""))},
                    {":ucode", u.value("user_code", "")}, {":urole", u.value("role", "cashier")},
                    {":wd", workDate}, {":cin", checkIn}, {":cout", checkOut.empty() ? json(nullptr) : json(checkOut)},
                    {":rate", rate}, {":hrs", hrs}, {":rh", rh}, {":oh", oh}, {":om", om}, {":op", op},
                    {":pay", pay}, {":st", st}, {":hb", checkIn}, {":stype", stype},
                    {":otapp", isOtApproved ? 1 : 0}, {":ab", userOpt->fullname}, {":nt", reason}
                });
                try {
                    db.execute(R"(
                        INSERT INTO audit_logs (action_code, action_label, severity, order_id, order_code, table_code, amount_impact, reason, user_id, user_name, user_role, details, created_at)
                        VALUES ('ATTENDANCE_ADD', 'Bổ sung công thủ công', 'WARN', :oid, :unm, 'BẢNG CÔNG', :pay, :rsn, :uid, :uname, :urole, :dtl, :cat)
                    )", {
                        {":oid", newAttId}, {":unm", u.value("fullname", u.value("username", ""))}, {":pay", pay}, {":rsn", reason},
                        {":uid", userOpt->id}, {":uname", userOpt->fullname}, {":urole", userOpt->role},
                        {":dtl", workDate + " " + checkIn + " -> " + (checkOut.empty() ? "---" : checkOut)},
                        {":cat", getCurrentTimestamp()}
                    });
                } catch (...) {}
                sendJson(res, {{"success", true}, {"id", newAttId}, {"message", "Đã thêm công bổ sung & ghi Audit Log!"}});
            }
            return;
        }
        if (action == "delete_attendance_record") {
            if (!requireModule(res, "staff_shifts", "Nhân Viên, Phân Ca & Chấm Công")) return;
            ensureHrPayrollSchema(db);
            auto userOpt = AuthService::instance().authenticate(req);
            if (!userOpt || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
                sendError(res, "Chỉ Chủ quán (Admin) mới được xóa lượt chấm công!", 403);
                return;
            }
            int64_t attId = body.value("id", int64_t(0));
            std::string reason = body.value("edit_reason", body.value("reason", ""));
            if (reason.empty()) {
                sendError(res, "Vui lòng nhập lý do xóa lượt công!", 400);
                return;
            }
            auto row = db.queryRow("SELECT * FROM attendances WHERE id = :id", {{":id", attId}});
            if (row.is_null()) { sendError(res, "Không tìm thấy bản ghi công!", 404); return; }
            std::string monthKey = row.value("work_date", "").substr(0, 7);
            auto cyc = db.queryRow("SELECT status FROM payroll_cycles WHERE month_key = :m", {{":m", monthKey}});
            if (!cyc.is_null() && cyc.value("status", "draft") != "draft") {
                sendError(res, "Kỳ lương tháng " + monthKey + " đã khóa sổ, không được xóa công!", 400);
                return;
            }
            db.execute("DELETE FROM attendances WHERE id = :id", {{":id", attId}});
            try {
                db.execute(R"(
                    INSERT INTO audit_logs (action_code, action_label, severity, order_id, order_code, table_code, amount_impact, reason, user_id, user_name, user_role, details, created_at)
                    VALUES ('ATTENDANCE_DELETE', 'Xóa lượt chấm công', 'CRITICAL', :oid, :unm, 'BẢNG CÔNG', :pay, :rsn, :uid, :uname, :urole, :dtl, :cat)
                )", {
                    {":oid", attId}, {":unm", row.value("user_name", "")}, {":pay", row.value("total_pay", 0.0)}, {":rsn", reason},
                    {":uid", userOpt->id}, {":uname", userOpt->fullname}, {":urole", userOpt->role},
                    {":dtl", row.value("work_date", "") + " " + row.value("check_in_time", "") + " -> " + row.value("check_out_time", "")},
                    {":cat", getCurrentTimestamp()}
                });
            } catch (...) {}
            sendJson(res, {{"success", true}, {"message", "Đã xóa lượt công & ghi Audit Log!"}});
            return;
        }
        if (action == "save_payroll_cycle") {
            if (!requireModule(res, "staff_shifts", "Nhân Viên, Phân Ca & Chấm Công")) return;
            ensureHrPayrollSchema(db);
            auto userOpt = AuthService::instance().authenticate(req);
            if (!userOpt || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
                sendError(res, "Chỉ Chủ quán (Admin) mới được quản lý kỳ lương!", 403);
                return;
            }
            std::string month = body.value("month", getCurrentDate().substr(0, 7));
            if (month.size() < 7) month = getCurrentDate().substr(0, 7);
            month = month.substr(0, 7);
            std::string monthPrefix = month + "%";

            auto existingCyc = db.queryRow("SELECT * FROM payroll_cycles WHERE month_key = :m", {{":m", month}});
            if (!existingCyc.is_null() && existingCyc.value("status", "draft") != "draft") {
                sendError(res, "Kỳ lương tháng " + month + " đã khóa sổ/thanh toán!", 400);
                return;
            }

            if (existingCyc.is_null()) {
                db.execute("INSERT INTO payroll_cycles (month_key, status, note) VALUES (:m, 'draft', :nt)",
                           {{":m", month}, {":nt", body.value("note", "")}});
                existingCyc = db.queryRow("SELECT * FROM payroll_cycles WHERE month_key = :m", {{":m", month}});
            }
            int64_t cycleId = existingCyc.value("id", int64_t(0));
            ShiftCfg cfg = loadShiftCfg(db);

            // Optional direct per-user adjustment
            int64_t editUid = body.value("user_id", int64_t(0));
            if (editUid > 0) {
                auto exIt = db.queryRow("SELECT * FROM payroll_items WHERE month_key = :m AND user_id = :u", {{":m", month}, {":u", editUid}});
                double kpiBonus = body.value("kpi_bonus", exIt.is_null() ? 0.0 : exIt.value("kpi_bonus", 0.0));
                double allowance = body.value("allowance", exIt.is_null() ? 0.0 : exIt.value("allowance", 0.0));
                double advDed = body.value("advance_deduction", exIt.is_null() ? 0.0 : exIt.value("advance_deduction", 0.0));
                double penalty = body.value("penalty", exIt.is_null() ? 0.0 : exIt.value("penalty", 0.0));
                std::string itNote = body.value("note", exIt.is_null() ? "" : exIt.value("note", ""));
                if (exIt.is_null()) {
                    auto uRow = db.queryRow("SELECT user_code, fullname, username, role, COALESCE(hourly_rate, 25000) as hourly_rate FROM users WHERE id = :u", {{":u", editUid}});
                    std::string uname = uRow.is_null() ? "" : (uRow.value("fullname", "").empty() ? uRow.value("username", "") : uRow.value("fullname", ""));
                    db.execute(R"(
                        INSERT INTO payroll_items (cycle_id, month_key, user_id, user_code, user_name, user_role, hourly_rate, kpi_bonus, allowance, advance_deduction, penalty, net_pay, note)
                        VALUES (:cid, :m, :u, :uc, :un, :ur, :hr, :kb, :al, :ad, :pn, 0, :nt)
                    )", {
                        {":cid", cycleId}, {":m", month}, {":u", editUid},
                        {":uc", uRow.is_null() ? "" : uRow.value("user_code", "")}, {":un", uname},
                        {":ur", uRow.is_null() ? "" : uRow.value("role", "")},
                        {":hr", uRow.is_null() ? 25000.0 : uRow.value("hourly_rate", 25000.0)},
                        {":kb", kpiBonus}, {":al", allowance}, {":ad", advDed}, {":pn", penalty}, {":nt", itNote}
                    });
                } else {
                    db.execute("UPDATE payroll_items SET kpi_bonus = :kb, allowance = :al, advance_deduction = :ad, penalty = :pn, note = :nt WHERE month_key = :m AND user_id = :u",
                               {{":kb", kpiBonus}, {":al", allowance}, {":ad", advDed}, {":pn", penalty}, {":nt", itNote}, {":m", month}, {":u", editUid}});
                }
            }

            // Recompute payroll_items from live attendances + kpi_logs
            std::string nowTs = getCurrentTimestamp();
            json users = db.query(
                "SELECT id, user_code, fullname, username, role, hourly_rate FROM users "
                "WHERE status = 'active' OR id IN (SELECT DISTINCT user_id FROM attendances WHERE work_date LIKE :mp) ORDER BY id ASC",
                {{":mp", monthPrefix}}
            );
            json monthAtts = db.query(
                "SELECT user_id, work_date, check_in_time, work_hours, COALESCE(regular_hours, 0) as regular_hours, COALESCE(overtime_hours, 0) as overtime_hours, "
                "COALESCE(overtime_multiplier, 1.0) as overtime_multiplier, COALESCE(overtime_pay, 0) as overtime_pay, "
                "COALESCE(is_overtime_approved, 0) as is_overtime_approved, COALESCE(shift_type, 'regular') as shift_type, hourly_rate, total_pay, status "
                "FROM attendances WHERE work_date LIKE :mp",
                {{":mp", monthPrefix}}
            );
            std::map<int64_t, int> kpiMap;
            try {
                json kRows = db.query("SELECT user_id, COALESCE(SUM(points_delta), 0) as pts FROM kpi_logs WHERE substr(created_at, 1, 7) = :m GROUP BY user_id", {{":m", month}});
                for (const auto& kr : kRows) kpiMap[kr.value("user_id", int64_t(0))] = kr.value("pts", 0);
            } catch (...) {}

            struct SyncAgg { double regH = 0, otH = 0, baseP = 0, otP = 0, totP = 0; std::map<std::string, int> dCnt; };
            std::map<int64_t, SyncAgg> aggM;
            for (const auto& a : monthAtts) {
                int64_t uid = a.value("user_id", int64_t(0));
                double hrs = a.value("work_hours", 0.0), regH = a.value("regular_hours", 0.0), otH = a.value("overtime_hours", 0.0), otP = a.value("overtime_pay", 0.0), pay = a.value("total_pay", 0.0);
                if (a.value("status", "") == "working") {
                    bool isOt = (a.value("is_overtime_approved", 0) == 1) || (a.value("shift_type", "regular") == "overtime");
                    double om = 1.0;
                    computeAttendancePay(cfg, a.value("check_in_time", ""), nowTs, a.value("hourly_rate", 0.0), isOt, a.value("overtime_multiplier", 1.0), hrs, regH, otH, om, otP, pay);
                } else if (regH <= 0.0 && otH <= 0.0 && hrs > 0.0) {
                    regH = hrs;
                }
                auto& ag = aggM[uid];
                ag.regH += regH; ag.otH += otH; ag.otP += otP; ag.baseP += std::max(0.0, pay - otP); ag.totP += pay;
                std::string wd = a.value("work_date", "");
                if (!wd.empty()) ag.dCnt[wd]++;
            }

            double totHours = 0, totOtHours = 0, totGross = 0, totNet = 0;
            int staffCnt = 0;
            db.beginTransaction();
            for (const auto& u : users) {
                int64_t uid = u.value("id", int64_t(0));
                std::string fullname = u.value("fullname", "").empty() ? u.value("username", "") : u.value("fullname", "");
                const auto& ag = aggM[uid];
                int shifts = 0;
                for (const auto& kv : ag.dCnt) shifts += std::min(kv.second, 2);
                double regH = std::round(ag.regH * 100.0) / 100.0;
                double otH = std::round(ag.otH * 100.0) / 100.0;
                double baseP = std::round(ag.baseP);
                double otP = std::round(ag.otP);
                int kpiPts = kpiMap.count(uid) ? kpiMap[uid] : 0;

                auto exIt = db.queryRow("SELECT * FROM payroll_items WHERE month_key = :m AND user_id = :u", {{":m", month}, {":u", uid}});
                double kpiBonus = exIt.is_null() ? ((kpiPts > 0) ? std::round(kpiPts * cfg.kpiPointValueVnd) : 0.0) : exIt.value("kpi_bonus", 0.0);
                double allowance = exIt.is_null() ? 0.0 : exIt.value("allowance", 0.0);
                double advDed = exIt.is_null() ? 0.0 : exIt.value("advance_deduction", 0.0);
                double penalty = exIt.is_null() ? 0.0 : exIt.value("penalty", 0.0);
                std::string itNote = exIt.is_null() ? "" : exIt.value("note", "");
                double netP = std::max(0.0, std::round(baseP + otP + kpiBonus + allowance - advDed - penalty));

                db.execute(R"(
                    INSERT INTO payroll_items (cycle_id, month_key, user_id, user_code, user_name, user_role, hourly_rate, total_shifts, regular_hours, overtime_hours, base_pay, overtime_pay, kpi_score, kpi_bonus, allowance, advance_deduction, penalty, net_pay, note)
                    VALUES (:cid, :m, :u, :uc, :un, :ur, :hr, :ts, :rh, :oh, :bp, :op, :ks, :kb, :al, :ad, :pn, :np, :nt)
                    ON CONFLICT(month_key, user_id) DO UPDATE SET
                        cycle_id = excluded.cycle_id, user_code = excluded.user_code, user_name = excluded.user_name,
                        user_role = excluded.user_role, hourly_rate = excluded.hourly_rate, total_shifts = excluded.total_shifts,
                        regular_hours = excluded.regular_hours, overtime_hours = excluded.overtime_hours,
                        base_pay = excluded.base_pay, overtime_pay = excluded.overtime_pay, kpi_score = excluded.kpi_score,
                        kpi_bonus = excluded.kpi_bonus, allowance = excluded.allowance, advance_deduction = excluded.advance_deduction,
                        penalty = excluded.penalty, net_pay = excluded.net_pay, note = excluded.note
                )", {
                    {":cid", cycleId}, {":m", month}, {":u", uid}, {":uc", u.value("user_code", "")},
                    {":un", fullname}, {":ur", u.value("role", "")}, {":hr", u.value("hourly_rate", 0.0)},
                    {":ts", shifts}, {":rh", regH}, {":oh", otH}, {":bp", baseP}, {":op", otP},
                    {":ks", kpiPts}, {":kb", kpiBonus}, {":al", allowance}, {":ad", advDed}, {":pn", penalty},
                    {":np", netP}, {":nt", itNote}
                });

                staffCnt++;
                totHours += regH + otH;
                totOtHours += otH;
                totGross += baseP + otP;
                totNet += netP;
            }
            db.execute(R"(
                UPDATE payroll_cycles SET total_staff = :ts, total_hours = :th, total_overtime_hours = :toh,
                    total_gross = :tg, total_net = :tn, updated_at = :ua WHERE month_key = :m
            )", {
                {":ts", staffCnt}, {":th", std::round(totHours * 100.0) / 100.0},
                {":toh", std::round(totOtHours * 100.0) / 100.0},
                {":tg", std::round(totGross)}, {":tn", std::round(totNet)},
                {":ua", nowTs}, {":m", month}
            });
            db.commit();
            sendJson(res, {{"success", true}, {"message", "Đã chốt/cập nhật bảng lương nháp tháng " + month + "!"}, {"total_net", std::round(totNet)}});
            return;
        }
        if (action == "lock_payroll_cycle") {
            if (!requireModule(res, "staff_shifts", "Nhân Viên, Phân Ca & Chấm Công")) return;
            ensureHrPayrollSchema(db);
            auto userOpt = AuthService::instance().authenticate(req);
            if (!userOpt || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
                sendError(res, "Chỉ Chủ quán (Admin) mới được khóa sổ kỳ lương!", 403);
                return;
            }
            std::string month = body.value("month", getCurrentDate().substr(0, 7)).substr(0, 7);
            auto cyc = db.queryRow("SELECT * FROM payroll_cycles WHERE month_key = :m", {{":m", month}});
            if (cyc.is_null()) {
                sendError(res, "Vui lòng bấm Chốt / Cập nhật kỳ lương nháp trước khi khóa sổ!", 400);
                return;
            }
            if (cyc.value("status", "draft") == "paid") {
                sendError(res, "Kỳ lương tháng " + month + " đã xác nhận chi trả!", 400);
                return;
            }
            std::string nowTs = getCurrentTimestamp();
            db.execute("UPDATE payroll_cycles SET status = 'locked', locked_by = :lb, locked_at = :la, updated_at = :la WHERE month_key = :m",
                       {{":lb", userOpt->fullname}, {":la", nowTs}, {":m", month}});
            try {
                db.execute(R"(
                    INSERT INTO audit_logs (action_code, action_label, severity, order_id, order_code, table_code, amount_impact, reason, user_id, user_name, user_role, details, created_at)
                    VALUES ('PAYROLL_LOCK', 'Khóa sổ kỳ lương tháng', 'INFO', 0, :m, 'BẢNG LƯƠNG', :tn, 'Khóa sổ công & lương', :uid, :uname, :urole, :dtl, :cat)
                )", {
                    {":m", month}, {":tn", cyc.value("total_net", 0.0)}, {":uid", userOpt->id},
                    {":uname", userOpt->fullname}, {":urole", userOpt->role},
                    {":dtl", "Khóa kỳ " + month + " (" + std::to_string(cyc.value("total_staff", 0)) + " NV)"},
                    {":cat", nowTs}
                });
            } catch (...) {}
            sendJson(res, {{"success", true}, {"message", "Đã khóa sổ kỳ lương tháng " + month + "!"}});
            return;
        }
        if (action == "unlock_payroll_cycle") {
            if (!requireModule(res, "staff_shifts", "Nhân Viên, Phân Ca & Chấm Công")) return;
            ensureHrPayrollSchema(db);
            auto userOpt = AuthService::instance().authenticate(req);
            if (!userOpt || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
                sendError(res, "Chỉ Chủ quán (Admin) mới được mở khóa kỳ lương!", 403);
                return;
            }
            std::string month = body.value("month", getCurrentDate().substr(0, 7)).substr(0, 7);
            auto cyc = db.queryRow("SELECT * FROM payroll_cycles WHERE month_key = :m", {{":m", month}});
            if (cyc.is_null() || cyc.value("status", "draft") == "paid") {
                sendError(res, "Không thể mở khóa kỳ lương đã chi trả hoặc chưa tồn tại!", 400);
                return;
            }
            db.execute("UPDATE payroll_cycles SET status = 'draft', updated_at = :ua WHERE month_key = :m",
                       {{":ua", getCurrentTimestamp()}, {":m", month}});
            sendJson(res, {{"success", true}, {"message", "Đã mở khóa kỳ lương tháng " + month + " về trạng thái Nháp!"}});
            return;
        }
        if (action == "mark_payroll_paid") {
            if (!requireModule(res, "staff_shifts", "Nhân Viên, Phân Ca & Chấm Công")) return;
            ensureHrPayrollSchema(db);
            auto userOpt = AuthService::instance().authenticate(req);
            if (!userOpt || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
                sendError(res, "Chỉ Chủ quán (Admin) mới được xác nhận chi lương!", 403);
                return;
            }
            std::string month = body.value("month", getCurrentDate().substr(0, 7)).substr(0, 7);
            std::string paidMethod = body.value("paid_method", "banking");
            auto cyc = db.queryRow("SELECT * FROM payroll_cycles WHERE month_key = :m", {{":m", month}});
            if (cyc.is_null()) {
                sendError(res, "Chưa có dữ liệu kỳ lương tháng " + month + " để chi trả!", 400);
                return;
            }
            if (cyc.value("status", "draft") == "paid") {
                sendError(res, "Kỳ lương tháng " + month + " đã được xác nhận chi trả trước đó!", 400);
                return;
            }
            double totalNet = cyc.value("total_net", 0.0);
            std::string nowTs = getCurrentTimestamp();
            db.beginTransaction();
            db.execute("UPDATE payroll_cycles SET status = 'paid', paid_by = :pb, paid_at = :pa, locked_by = CASE WHEN locked_by = '' THEN :pb ELSE locked_by END, locked_at = CASE WHEN locked_at = '' THEN :pa ELSE locked_at END, updated_at = :pa WHERE month_key = :m",
                       {{":pb", userOpt->fullname}, {":pa", nowTs}, {":m", month}});
            db.execute("UPDATE payroll_items SET is_paid = 1, paid_at = :pa, paid_method = :pm WHERE month_key = :m",
                       {{":pa", nowTs}, {":pm", paidMethod}, {":m", month}});
            if (totalNet > 0.0) {
                db.execute(R"(
                    INSERT INTO finance_expenses (expense_date, category, description, supplier, amount, vat_amount, payment_status, source, created_by, created_at)
                    VALUES (:d, 'Lương', :desc, 'Bảng lương tháng', :amt, 0, 'paid', 'payroll_payout', :cb, :ca)
                )", {
                    {":d", getCurrentDate()}, {":desc", "Chi trả kỳ lương tháng " + month},
                    {":amt", totalNet}, {":cb", userOpt->fullname}, {":ca", nowTs}
                });
            }
            try {
                db.execute(R"(
                    INSERT INTO audit_logs (action_code, action_label, severity, order_id, order_code, table_code, amount_impact, reason, user_id, user_name, user_role, details, created_at)
                    VALUES ('PAYROLL_PAID', 'Xác nhận chi trả lương tháng', 'INFO', 0, :m, 'SỔ QUỸ LƯƠNG', :amt, :pm, :uid, :uname, :urole, :dtl, :cat)
                )", {
                    {":m", month}, {":amt", totalNet}, {":pm", "Phương thức: " + paidMethod},
                    {":uid", userOpt->id}, {":uname", userOpt->fullname}, {":urole", userOpt->role},
                    {":dtl", "Chi trả kỳ " + month + " (" + std::to_string(cyc.value("total_staff", 0)) + " NV)"},
                    {":cat", nowTs}
                });
            } catch (...) {}
            db.commit();
            sendJson(res, {{"success", true}, {"message", "Đã xác nhận chi trả kỳ lương tháng " + month + " & ghi sổ quỹ (source=payroll_payout)!"}, {"total_net", totalNet}});
            return;
        }
        if (action == "ai_parse_invoice") {
            if (!requireModule(res, "ai_invoice_ocr", "AI OCR Hóa Đơn & Giấy Viết Tay")) return;
            std::string imgB64Raw = body.value("image_base64", "");
            std::string passedKey = body.value("gemini_api_key", "");
            if (imgB64Raw.empty()) {
                sendError(res, "Thiếu dữ liệu ảnh hóa đơn!", 400);
                return;
            }

            std::string mime, pureB64;
            SaleApp::AI::parseDataUriImage(imgB64Raw, mime, pureB64);
            std::string rawBytes = SaleApp::AI::base64Decode(pureB64);
            std::string invoiceImageUrl = "";
            if (!rawBytes.empty()) {
                std::string ext = (mime.find("png") != std::string::npos) ? ".png" : ".jpg";
                auto nowMs = std::chrono::system_clock::now().time_since_epoch().count();
                std::string saveName = "inv_" + AuthService::sha256(pureB64.substr(0, 64) + std::to_string(nowMs)).substr(0, 20) + ext;
                namespace fs = std::filesystem;
                fs::path invDir = SaleApp::Config::AppConfig::instance().getUploadsDir() / "invoices";
                fs::create_directories(invDir);
                std::ofstream ofs(invDir / saveName, std::ios::binary);
                if (ofs) {
                    ofs.write(rawBytes.data(), rawBytes.size());
                    ofs.close();
                    invoiceImageUrl = "uploads/invoices/" + saveName;
                }
            }

            json existingMats = db.query("SELECT id, code, name, unit, COALESCE(cost_price, 0) as cost_price FROM materials WHERE status = 'active'");
            std::string catalogHint;
            int hintCount = 0;
            for (const auto& m : existingMats) {
                std::string mn = m.value("name", "");
                std::string mu = m.value("unit", "");
                if (mn.empty()) continue;
                if (!catalogHint.empty()) catalogHint += ", ";
                catalogHint += mn + (mu.empty() ? "" : (" (" + mu + ")"));
                if (++hintCount >= 40) break;
            }

            json parsed;
            std::string modelUsed, err;
            std::string localKey = resolveGeminiApiKey(db, passedKey);
            if (!localKey.empty()) {
                std::string prompt;
                json schema;
                SaleApp::AI::buildInvoiceOcrPromptAndSchema(catalogHint, prompt, schema);
                json contents = json::array({
                    {{"parts", json::array({
                        {{"text", prompt}},
                        {{"inlineData", {{"mimeType", mime}, {"data", pureB64}}}}
                    })}}
                });
                std::string textOut;
                if (!SaleApp::AI::geminiGenerateContentText(localKey, contents, true, textOut, modelUsed, err, schema, true)) {
                    sendError(res, "Lỗi phân tích AI OCR: " + err, 502);
                    return;
                }
                try { parsed = json::parse(textOut); } catch (...) {
                    sendError(res, "AI trả về định dạng không phải JSON hợp lệ.", 502);
                    return;
                }
            } else {
                json proxyResp;
                if (!callMasterAiProxy({{"action", "parse_invoice"}, {"mime_type", mime}, {"image_base64", pureB64}, {"catalog_hint", catalogHint}}, proxyResp, err)) {
                    sendError(res, err, 502);
                    return;
                }
                parsed = proxyResp.value("parsed", json::object());
                modelUsed = proxyResp.value("ai_engine", "CyberNexus Master AI");
            }

            auto toLower = [](std::string s) {
                std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                return s;
            };

            json itemsOut = json::array();
            if (parsed.contains("items") && parsed["items"].is_array()) {
                for (const auto& it : parsed["items"]) {
                    std::string rawName = it.value("raw_name", it.value("name", ""));
                    double qty = it.value("quantity", 1.0);
                    if (qty <= 0.0) qty = 1.0;
                    std::string unit = it.value("unit", "kg");
                    double unitPrice = it.value("unit_price", 0.0);
                    double totalCost = it.value("total_cost", 0.0);
                    if (totalCost <= 0.0) totalCost = it.value("total_price", 0.0);
                    // Chốt công thức kế toán theo chứng từ: có Thành tiền -> Đơn giá = Thành tiền / Số lượng
                    if (totalCost > 0.0) {
                        unitPrice = std::round(totalCost / qty);
                    } else if (unitPrice > 0.0) {
                        totalCost = std::round(qty * unitPrice);
                    }

                    bool matched = false;
                    int64_t matId = 0;
                    std::string matCode;
                    double prevCost = 0.0;
                    std::string rawLow = toLower(rawName);
                    for (const auto& m : existingMats) {
                        std::string mLow = toLower(m.value("name", ""));
                        if (!mLow.empty() && !rawLow.empty() && (rawLow.find(mLow) != std::string::npos || mLow.find(rawLow) != std::string::npos)) {
                            matched = true;
                            matId = m.value("id", int64_t(0));
                            matCode = m.value("code", "");
                            prevCost = m.value("cost_price", 0.0);
                            if (unit.empty()) unit = m.value("unit", "kg");
                            break;
                        }
                    }

                    bool priceWarning = false;
                    if (matched && prevCost > 0.0 && unitPrice > 0.0) {
                        double ratio = unitPrice / prevCost;
                        if (ratio >= 2.5 || ratio <= 0.4) priceWarning = true;
                    }

                    itemsOut.push_back({
                        {"is_new", !matched},
                        {"material_id", matId},
                        {"material_code", matCode},
                        {"raw_name", rawName},
                        {"quantity", qty},
                        {"unit", unit},
                        {"unit_price", unitPrice},
                        {"total_cost", totalCost},
                        {"prev_cost_price", prevCost},
                        {"price_warning", priceWarning}
                    });
                }
            }

            sendJson(res, {
                {"success", true},
                {"supplier", parsed.value("supplier", "")},
                {"invoice_no", parsed.value("invoice_no", "")},
                {"invoice_image_url", invoiceImageUrl},
                {"ai_engine", modelUsed},
                {"items", itemsOut}
            });
            return;
        }
    }

    // KPI & SLA Peak/Off-Peak Management
    if (action == "get_kpi_dashboard") {
        ActiveSlaConfig slaCfg = getActiveSlaConfig(db);
        std::string month = BodyParser::getParam(req, body, "month", getCurrentDate().substr(0, 7));
        if (month.empty() && req.has_param("month")) month = req.get_param_value("month");
        if (month.size() < 7) month = getCurrentDate().substr(0, 7);

        json slots = db.query("SELECT * FROM sla_time_slots ORDER BY start_time ASC, id ASC");
        int baseScore = slaCfg.settings.value("kpi_base_score", 100);

        json staffKpi = db.query(R"(
            SELECT 
                u.id as user_id,
                u.fullname,
                u.username,
                u.role,
                COALESCE(SUM(CASE WHEN substr(kl.created_at, 1, 7) = :m THEN kl.points_delta ELSE 0 END), 0) as delta_points,
                COALESCE(SUM(CASE WHEN substr(kl.created_at, 1, 7) = :m AND kl.event_type IN ('kitchen_ontime', 'waiter_ontime') THEN 1 ELSE 0 END), 0) as ontime_count,
                COALESCE(SUM(CASE WHEN substr(kl.created_at, 1, 7) = :m AND kl.event_type = 'kitchen_rushed' THEN 1 ELSE 0 END), 0) as rushed_count,
                COALESCE(SUM(CASE WHEN substr(kl.created_at, 1, 7) = :m AND kl.event_type = 'waiter_reminded' THEN 1 ELSE 0 END), 0) as reminded_count,
                COALESCE(SUM(CASE WHEN substr(kl.created_at, 1, 7) = :m AND kl.event_type = 'customer_rating' THEN 1 ELSE 0 END), 0) as review_count,
                (SELECT COUNT(*) FROM orders o WHERE (o.user_id = u.id OR o.served_user_id = u.id OR o.kitchen_user_id = u.id) AND substr(o.created_at, 1, 7) = :m AND o.status != 'cancelled') as orders_count
            FROM users u
            LEFT JOIN kpi_logs kl ON kl.user_id = u.id
            WHERE u.status = 'active'
            GROUP BY u.id
            ORDER BY delta_points DESC, orders_count DESC
        )", {{":m", month}});

        for (auto& s : staffKpi) {
            s["base_score"] = baseScore;
            s["kpi_score"] = std::max(0, baseScore + s.value("delta_points", 0));
        }

        json recentLogs = db.query("SELECT * FROM kpi_logs WHERE substr(created_at, 1, 7) = :m ORDER BY id DESC LIMIT 60", {{":m", month}});
        json recentReviews = db.query("SELECT * FROM order_reviews WHERE substr(created_at, 1, 7) = :m ORDER BY id DESC LIMIT 40", {{":m", month}});
        auto revStats = db.queryRow("SELECT COUNT(*) as total_reviews, COALESCE(ROUND(AVG(rating), 2), 0) as avg_rating FROM order_reviews WHERE substr(created_at, 1, 7) = :m", {{":m", month}});

        sendJson(res, {
            {"success", true},
            {"month", month},
            {"settings", slaCfg.settings},
            {"sla_slots", slots},
            {"active_sla", {
                {"kitchen_sla_minutes", slaCfg.kitchenSla},
                {"waiter_sla_minutes", slaCfg.waiterSla},
                {"label", slaCfg.label},
                {"is_peak", slaCfg.isPeak}
            }},
            {"staff_kpi", staffKpi},
            {"recent_logs", recentLogs},
            {"recent_reviews", recentReviews},
            {"review_summary", revStats.is_null() ? json({{"total_reviews", 0}, {"avg_rating", 0}}) : revStats}
        });
        return;
    }

    if (action == "save_kpi_sla_settings") {
        auto userOpt = AuthService::instance().authenticate(req);
        if (!userOpt || userOpt->role != "admin") {
            sendError(res, "Chỉ Chủ quán (Admin) mới được chỉnh cấu hình SLA & KPI!", 403);
            return;
        }
        ensureOrderWorkflowSchema(db);
        auto getIntParam = [&](const std::string& key, int defVal) -> int {
            try { return std::stoi(BodyParser::getParam(req, body, key, std::to_string(defVal))); } catch (...) { return defVal; }
        };
        db.execute(R"(
            UPDATE kpi_sla_settings SET
                default_kitchen_sla = :dks,
                default_waiter_sla = :dws,
                kpi_base_score = :base,
                kpi_kitchen_ontime_pts = :ko,
                kpi_kitchen_rush_penalty = :kr,
                kpi_waiter_ontime_pts = :wo,
                kpi_waiter_remind_penalty = :wr,
                kpi_star_5_pts = :s5,
                kpi_star_4_pts = :s4,
                kpi_star_3_pts = :s3,
                kpi_star_2_pts = :s2,
                kpi_star_1_pts = :s1,
                updated_at = :uat
            WHERE id = 1
        )", {
            {":dks", std::max(1, getIntParam("default_kitchen_sla", 10))},
            {":dws", std::max(1, getIntParam("default_waiter_sla", 3))},
            {":base", std::max(0, getIntParam("kpi_base_score", 100))},
            {":ko", getIntParam("kpi_kitchen_ontime_pts", 2)},
            {":kr", std::abs(getIntParam("kpi_kitchen_rush_penalty", 5))},
            {":wo", getIntParam("kpi_waiter_ontime_pts", 2)},
            {":wr", std::abs(getIntParam("kpi_waiter_remind_penalty", 3))},
            {":s5", getIntParam("kpi_star_5_pts", 5)},
            {":s4", getIntParam("kpi_star_4_pts", 2)},
            {":s3", getIntParam("kpi_star_3_pts", 0)},
            {":s2", getIntParam("kpi_star_2_pts", -3)},
            {":s1", getIntParam("kpi_star_1_pts", -5)},
            {":uat", getCurrentTimestamp()}
        });
        sendJson(res, {{"success", true}, {"message", "Đã lưu cấu hình SLA & KPI thành công!"}});
        return;
    }

    if (action == "save_sla_slot") {
        auto userOpt = AuthService::instance().authenticate(req);
        if (!userOpt || userOpt->role != "admin") {
            sendError(res, "Chỉ Chủ quán (Admin) mới được chỉnh khung giờ SLA!", 403);
            return;
        }
        ensureOrderWorkflowSchema(db);
        int64_t slotId = 0;
        try { slotId = std::stoll(BodyParser::getParam(req, body, "id", "0")); } catch (...) {}
        std::string name = BodyParser::getParam(req, body, "name", "");
        std::string slotType = BodyParser::getParam(req, body, "slot_type", "peak");
        std::string startTime = BodyParser::getParam(req, body, "start_time", "");
        std::string endTime = BodyParser::getParam(req, body, "end_time", "");
        int kSla = 15, wSla = 5, isActive = 1;
        try { kSla = std::max(1, std::stoi(BodyParser::getParam(req, body, "kitchen_sla_minutes", "15"))); } catch (...) {}
        try { wSla = std::max(1, std::stoi(BodyParser::getParam(req, body, "waiter_sla_minutes", "5"))); } catch (...) {}
        try { isActive = std::stoi(BodyParser::getParam(req, body, "is_active", "1")) != 0 ? 1 : 0; } catch (...) {}

        if (name.empty() || startTime.size() != 5 || endTime.size() != 5) {
            sendError(res, "Vui lòng nhập đầy đủ Tên khung giờ và Giờ bắt đầu / kết thúc (HH:MM)!", 400);
            return;
        }
        if (slotId > 0) {
            db.execute(
                "UPDATE sla_time_slots SET name = :n, slot_type = :st, start_time = :s, end_time = :e, kitchen_sla_minutes = :ks, waiter_sla_minutes = :ws, is_active = :act WHERE id = :id",
                {{":n", name}, {":st", slotType}, {":s", startTime}, {":e", endTime}, {":ks", kSla}, {":ws", wSla}, {":act", isActive}, {":id", slotId}}
            );
        } else {
            db.execute(
                "INSERT INTO sla_time_slots (name, slot_type, start_time, end_time, kitchen_sla_minutes, waiter_sla_minutes, is_active) VALUES (:n, :st, :s, :e, :ks, :ws, :act)",
                {{":n", name}, {":st", slotType}, {":s", startTime}, {":e", endTime}, {":ks", kSla}, {":ws", wSla}, {":act", isActive}}
            );
        }
        sendJson(res, {{"success", true}, {"message", "Đã lưu khung giờ SLA!"}});
        return;
    }

    if (action == "delete_sla_slot") {
        auto userOpt = AuthService::instance().authenticate(req);
        if (!userOpt || userOpt->role != "admin") {
            sendError(res, "Chỉ Chủ quán (Admin) mới được xóa khung giờ SLA!", 403);
            return;
        }
        int64_t slotId = 0;
        try { slotId = std::stoll(BodyParser::getParam(req, body, "id", "0")); } catch (...) {}
        if (slotId <= 0) {
            sendError(res, "Thiếu ID khung giờ!", 400);
            return;
        }
        db.execute("DELETE FROM sla_time_slots WHERE id = :id", {{":id", slotId}});
        sendJson(res, {{"success", true}, {"message", "Đã xóa khung giờ SLA!"}});
        return;
    }

    auto ensureSupplierDebtTables = [](Database& dbRef) {
        static bool ensured = false;
        if (ensured) return;
        ensured = true;
        dbRef.execute(R"(
            CREATE TABLE IF NOT EXISTS suppliers (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                name VARCHAR(150) NOT NULL,
                contact_name VARCHAR(120) DEFAULT '',
                phone VARCHAR(40) DEFAULT '',
                email VARCHAR(120) DEFAULT '',
                address TEXT DEFAULT '',
                note TEXT DEFAULT '',
                status VARCHAR(20) DEFAULT 'active',
                created_at DATETIME DEFAULT CURRENT_TIMESTAMP,
                updated_at DATETIME DEFAULT CURRENT_TIMESTAMP
            )
        )");
        dbRef.execute(R"(
            CREATE TABLE IF NOT EXISTS supplier_invoices (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                invoice_code VARCHAR(50) UNIQUE,
                supplier_id INTEGER DEFAULT 0,
                supplier_name VARCHAR(150) DEFAULT '',
                invoice_no VARCHAR(80) DEFAULT '',
                invoice_image VARCHAR(255) DEFAULT '',
                total_amount DECIMAL(14,2) DEFAULT 0,
                paid_amount DECIMAL(14,2) DEFAULT 0,
                due_date VARCHAR(20) DEFAULT '',
                note TEXT DEFAULT '',
                created_by INTEGER DEFAULT 0,
                created_by_name VARCHAR(100) DEFAULT '',
                created_at DATETIME DEFAULT CURRENT_TIMESTAMP
            )
        )");
        dbRef.execute(R"(
            CREATE TABLE IF NOT EXISTS supplier_invoice_items (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                invoice_id INTEGER NOT NULL,
                material_transaction_id INTEGER DEFAULT 0,
                material_id INTEGER DEFAULT 0,
                material_name VARCHAR(150) DEFAULT '',
                quantity DECIMAL(12,2) DEFAULT 0,
                unit VARCHAR(30) DEFAULT '',
                unit_price DECIMAL(12,2) DEFAULT 0,
                total_cost DECIMAL(14,2) DEFAULT 0
            )
        )");
        dbRef.execute(R"(
            CREATE TABLE IF NOT EXISTS supplier_payments (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                invoice_id INTEGER NOT NULL,
                amount DECIMAL(14,2) DEFAULT 0,
                payment_method VARCHAR(30) DEFAULT 'cash',
                reference VARCHAR(120) DEFAULT '',
                note TEXT DEFAULT '',
                paid_by INTEGER DEFAULT 0,
                paid_by_name VARCHAR(100) DEFAULT '',
                paid_at DATETIME DEFAULT CURRENT_TIMESTAMP
            )
        )");
    };

    auto findOrCreateSupplier = [&](Database& dbRef, const std::string& supName) -> int64_t {
        std::string trimmed = supName;
        while (!trimmed.empty() && trimmed.front() == ' ') trimmed.erase(trimmed.begin());
        while (!trimmed.empty() && trimmed.back() == ' ') trimmed.pop_back();
        if (trimmed.empty()) return 0;
        auto existing = dbRef.queryRow("SELECT id FROM suppliers WHERE LOWER(TRIM(name)) = LOWER(:n) LIMIT 1", {{":n", trimmed}});
        if (!existing.is_null()) return existing.value("id", int64_t(0));
        dbRef.execute("INSERT INTO suppliers (name) VALUES (:n)", {{":n", trimmed}});
        return dbRef.queryScalar("SELECT last_insert_rowid()").get<int64_t>();
    };

    auto jStr = [](const json& j, const char* k, const std::string& def = "") -> std::string {
        if (!j.contains(k) || j[k].is_null()) return def;
        return j[k].is_string() ? j[k].get<std::string>() : def;
    };
    auto jNum = [](const json& j, const char* k, double def = 0.0) -> double {
        if (!j.contains(k) || j[k].is_null()) return def;
        if (j[k].is_number()) return j[k].get<double>();
        if (j[k].is_string()) { try { return std::stod(j[k].get<std::string>()); } catch (...) {} }
        return def;
    };
    auto jInt = [](const json& j, const char* k, int64_t def = 0) -> int64_t {
        if (!j.contains(k) || j[k].is_null()) return def;
        if (j[k].is_number()) return j[k].get<int64_t>();
        if (j[k].is_string()) { try { return std::stoll(j[k].get<std::string>()); } catch (...) {} }
        return def;
    };
    auto jBool = [](const json& j, const char* k, bool def = false) -> bool {
        if (!j.contains(k) || j[k].is_null()) return def;
        if (j[k].is_boolean()) return j[k].get<bool>();
        if (j[k].is_number()) return j[k].get<int>() != 0;
        return def;
    };

    if (action == "get_materials") {
        if (!requireModule(res, "inventory_recipes", "Kho Nguyên Vật Liệu")) return;
        std::string search = BodyParser::getParam(req, body, "search");
        std::string cat = BodyParser::getParam(req, body, "category", "all");
        std::string sql = "SELECT * FROM materials WHERE status = 'active'";
        std::vector<std::pair<std::string, json>> params;
        if (!search.empty()) {
            sql += " AND (LOWER(name) LIKE LOWER(:q) OR LOWER(code) LIKE LOWER(:q) OR LOWER(COALESCE(supplier,'')) LIKE LOWER(:q))";
            params.emplace_back(":q", "%" + search + "%");
        }
        if (!cat.empty() && cat != "all") {
            sql += " AND category = :cat";
            params.emplace_back(":cat", cat);
        }
        sql += " ORDER BY id DESC";
        json mats = db.query(sql, params);
        double totalStockVal = 0.0;
        int lowStockCount = 0;
        for (auto& m : mats) {
            if (jStr(m, "code").empty()) {
                int mid = jInt(m, "id", 0);
                char buf[32];
                snprintf(buf, sizeof(buf), "NVL%03d", mid);
                m["code"] = std::string(buf);
            }
            double q = jNum(m, "quantity", 0.0);
            double mq = jNum(m, "min_quantity", 0.0);
            double cp = jNum(m, "cost_price", 0.0);
            if (q > 0 && cp > 0) totalStockVal += q * cp;
            if (q <= mq) lowStockCount++;
        }
        json catRows = db.query("SELECT DISTINCT category FROM materials WHERE status = 'active' AND COALESCE(category,'') != '' ORDER BY category ASC");
        json cats = json::array();
        for (const auto& c : catRows) {
            std::string cv = jStr(c, "category");
            if (!cv.empty()) cats.push_back(cv);
        }
        sendJson(res, {
            {"success", true},
            {"materials", mats},
            {"categories", cats},
            {"summary", {
                {"total_items", static_cast<int>(mats.size())},
                {"total_stock_value", static_cast<int64_t>(std::round(totalStockVal))},
                {"low_stock_count", lowStockCount}
            }}
        });
        return;
    }

    // Ensure INV-01 extended F&B columns (base_unit, cost_class, expiry, waste, UOM presets)
    static std::atomic<bool> s_inv01Migrated{false};
    if (!s_inv01Migrated.exchange(true)) {
        auto addColSafe = [&](const std::string& tbl, const std::string& colDef) {
            try { db.execute("ALTER TABLE " + tbl + " ADD COLUMN " + colDef); } catch (...) {}
        };
        addColSafe("materials", "cost_class TEXT DEFAULT 'direct_bom'");
        addColSafe("materials", "track_expiry INTEGER DEFAULT 0");
        addColSafe("materials", "default_shelf_days INTEGER DEFAULT 0");
        addColSafe("materials", "waste_pct REAL DEFAULT 0.0");
        addColSafe("material_transactions", "purchase_unit TEXT DEFAULT ''");
        addColSafe("material_transactions", "purchase_qty REAL DEFAULT 0.0");
        addColSafe("material_transactions", "conversion_factor REAL DEFAULT 1.0");
        addColSafe("material_transactions", "expiry_date TEXT DEFAULT ''");
        addColSafe("material_transactions", "waste_reason TEXT DEFAULT ''");
        try {
            db.execute(R"(
                CREATE TABLE IF NOT EXISTS material_uom_presets (
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    material_id INTEGER NOT NULL,
                    unit_name TEXT NOT NULL,
                    factor_to_base REAL NOT NULL,
                    UNIQUE(material_id, unit_name)
                )
            )");
        } catch (...) {}
    }

    if (action == "get_uom_presets") {
        int64_t mid = jInt(body, "material_id", 0);
        if (mid <= 0 && req.has_param("material_id")) {
            try { mid = std::stoll(req.get_param_value("material_id")); } catch (...) {}
        }
        json rows = (mid > 0)
            ? db.query("SELECT * FROM material_uom_presets WHERE material_id = :mid ORDER BY unit_name ASC", {{":mid", mid}})
            : db.query("SELECT * FROM material_uom_presets ORDER BY material_id ASC, unit_name ASC");
        sendJson(res, {{"success", true}, {"presets", rows}});
        return;
    }

    if (action == "save_material") {
        if (!requireModule(res, "inventory_recipes", "Kho Nguyên Vật Liệu")) return;
        auto userOpt = AuthService::instance().authenticate(req);
        if (!userOpt || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
            sendError(res, "Chỉ Chủ quán (Admin) mới được thêm/sửa nguyên vật liệu!", userOpt ? 403 : 401);
            return;
        }
        int64_t id = jInt(body, "id", 0);
        std::string code = jStr(body, "code");
        std::string name = jStr(body, "name");
        std::string category = jStr(body, "category", "Nguyên liệu");
        std::string unit = jStr(body, "unit", "ml");
        std::string costClass = jStr(body, "cost_class", "direct_bom");
        if (costClass != "direct_bom" && costClass != "packaging_consumable" && costClass != "operating_supply") {
            costClass = "direct_bom";
        }
        int trackExpiry = static_cast<int>(jInt(body, "track_expiry", 0)) != 0 ? 1 : 0;
        int shelfDays = std::max(0, static_cast<int>(jInt(body, "default_shelf_days", 0)));
        double wastePct = std::max(0.0, std::min(95.0, jNum(body, "waste_pct", 0.0)));
        double qty = jNum(body, "quantity", 0.0);
        double minQty = jNum(body, "min_quantity", 5.0);
        double costPrice = jNum(body, "cost_price", 0.0);
        std::string supplier = jStr(body, "supplier");
        std::string note = jStr(body, "note");
        if (name.empty()) {
            sendError(res, "Vui lòng nhập tên nguyên vật liệu!", 400);
            return;
        }
        bool allowDup = jBool(body, "allow_duplicate", false);
        if (!allowDup) {
            json dup = findDuplicateMaterial(db, name, id);
            if (!dup.is_null()) {
                sendJson(res, {
                    {"success", false},
                    {"duplicate", true},
                    {"existing_material", dup},
                    {"message", "Nguyên liệu \"" + dup.value("name", name) + "\" (" + dup.value("code", "") + ") đã có trong kho!"}
                }, 409);
                return;
            }
        }
        if (!code.empty()) {
            json dupCode = db.queryRow(
                "SELECT id, name FROM materials WHERE UPPER(code) = UPPER(:c) AND id != :id LIMIT 1",
                {{":c", code}, {":id", id}}
            );
            if (!dupCode.is_null()) {
                sendError(res, "Mã nguyên liệu \"" + code + "\" đã được dùng cho \"" + dupCode.value("name", "") + "\"!", 409);
                return;
            }
        }
        if (id > 0) {
            db.execute(
                "UPDATE materials SET code = CASE WHEN :c != '' THEN :c ELSE COALESCE(NULLIF(code, ''), :fc) END, name = :n, category = :cat, unit = :u, "
                "cost_class = :cc, track_expiry = :te, default_shelf_days = :sd, waste_pct = :wp, "
                "min_quantity = :mq, cost_price = :cp, supplier = :s, note = :nt, updated_at = CURRENT_TIMESTAMP WHERE id = :id",
                {{":c", code}, {":fc", generateUniqueMaterialCode(db)}, {":n", name}, {":cat", category}, {":u", unit}, {":cc", costClass}, {":te", trackExpiry},
                 {":sd", shelfDays}, {":wp", wastePct}, {":mq", minQty}, {":cp", costPrice}, {":s", supplier}, {":nt", note}, {":id", id}}
            );
            sendJson(res, {{"success", true}, {"message", "Đã cập nhật nguyên vật liệu!"}});
        } else {
            if (code.empty()) {
                code = generateUniqueMaterialCode(db);
            }
            db.execute(
                "INSERT INTO materials (code, name, category, unit, cost_class, track_expiry, default_shelf_days, waste_pct, quantity, min_quantity, cost_price, supplier, note) "
                "VALUES (:c, :n, :cat, :u, :cc, :te, :sd, :wp, :q, :mq, :cp, :s, :nt)",
                {{":c", code}, {":n", name}, {":cat", category}, {":u", unit}, {":cc", costClass}, {":te", trackExpiry},
                 {":sd", shelfDays}, {":wp", wastePct}, {":q", qty}, {":mq", minQty}, {":cp", costPrice}, {":s", supplier}, {":nt", note}}
            );
            sendJson(res, {{"success", true}, {"message", "Đã thêm nguyên vật liệu mới!"}});
        }
        return;
    }

    if (action == "delete_material") {
        if (!requireModule(res, "inventory_recipes", "Kho Nguyên Vật Liệu")) return;
        int64_t id = jInt(body, "id", 0);
        if (id <= 0) { sendError(res, "Thiếu ID nguyên vật liệu!", 400); return; }
        db.execute("UPDATE materials SET status = 'inactive', updated_at = CURRENT_TIMESTAMP WHERE id = :id", {{":id", id}});
        sendJson(res, {{"success", true}, {"message", "Đã xóa nguyên vật liệu!"}});
        return;
    }

    if (action == "merge_duplicate_materials") {
        if (!requireModule(res, "inventory_recipes", "Kho Nguyên Vật Liệu")) return;
        auto userOpt = AuthService::instance().authenticate(req);
        if (!userOpt || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
            sendError(res, "Chỉ Chủ quán (Admin) mới được gộp nguyên liệu trùng!", userOpt ? 403 : 401);
            return;
        }
        db.beginTransaction();
        try {
            // 1. Backfill missing/NULL codes
            json missingCode = db.query("SELECT id FROM materials WHERE COALESCE(TRIM(code), '') = '' ORDER BY id ASC");
            int codesFixed = 0;
            for (const auto& mc : missingCode) {
                int64_t mid = mc.value("id", int64_t(0));
                if (mid > 0) {
                    db.execute("UPDATE materials SET code = :c WHERE id = :id", {{":c", generateUniqueMaterialCode(db)}, {":id", mid}});
                    ++codesFixed;
                }
            }
            // 2. Group active materials by normalized name and merge duplicates into earliest id
            json allActive = db.query("SELECT id, code, name, quantity, cost_price, supplier FROM materials WHERE status = 'active' ORDER BY id ASC");
            std::unordered_map<std::string, json> groups;
            for (const auto& r : allActive) {
                std::string k = normalizeMaterialKey(r.value("name", ""));
                if (k.empty()) continue;
                if (!groups.count(k)) groups[k] = json::array();
                groups[k].push_back(r);
            }
            int mergedCount = 0;
            for (const auto& kv : groups) {
                const json& arr = kv.second;
                if (arr.size() < 2) continue;
                int64_t keepId = arr[0].value("id", int64_t(0));
                double sumQty = arr[0].value("quantity", 0.0);
                double bestCost = arr[0].value("cost_price", 0.0);
                std::string keepName = arr[0].value("name", "");
                for (size_t i = 1; i < arr.size(); ++i) {
                    int64_t dupId = arr[i].value("id", int64_t(0));
                    if (dupId <= 0 || dupId == keepId) continue;
                    sumQty += arr[i].value("quantity", 0.0);
                    double c = arr[i].value("cost_price", 0.0);
                    if (c > 0.0) bestCost = c;
                    db.execute("UPDATE material_transactions SET material_id = :k, material_name = :kn WHERE material_id = :d", {{":k", keepId}, {":kn", keepName}, {":d", dupId}});
                    db.execute("UPDATE supplier_invoice_items SET material_id = :k WHERE material_id = :d", {{":k", keepId}, {":d", dupId}});
                    db.execute("UPDATE material_uom_presets SET material_id = :k WHERE material_id = :d", {{":k", keepId}, {":d", dupId}});
                    db.execute("UPDATE material_batches SET material_id = :k WHERE material_id = :d", {{":k", keepId}, {":d", dupId}});
                    db.execute("INSERT OR IGNORE INTO product_recipes (product_id, material_id, quantity_per_unit) SELECT product_id, :k, quantity_per_unit FROM product_recipes WHERE material_id = :d", {{":k", keepId}, {":d", dupId}});
                    db.execute("DELETE FROM product_recipes WHERE material_id = :d", {{":d", dupId}});
                    db.execute("UPDATE materials SET status = 'inactive', note = COALESCE(note, '') || ' [Đã gộp vào ' || :k || ']', updated_at = CURRENT_TIMESTAMP WHERE id = :d", {{":k", keepId}, {":d", dupId}});
                    ++mergedCount;
                }
                db.execute("UPDATE materials SET quantity = :q, cost_price = :cp, updated_at = CURRENT_TIMESTAMP WHERE id = :k",
                    {{":q", sumQty}, {":cp", bestCost}, {":k", keepId}});
            }
            db.commit();
            sendJson(res, {
                {"success", true},
                {"merged_count", mergedCount},
                {"codes_fixed", codesFixed},
                {"message", mergedCount > 0 ? ("Đã gộp " + std::to_string(mergedCount) + " mục trùng và chuẩn hóa mã kho!") : ("Đã chuẩn hóa " + std::to_string(codesFixed) + " mã kho.")}
            });
        } catch (const std::exception& e) {
            db.rollback();
            sendError(res, std::string("Lỗi gộp nguyên liệu: ") + e.what(), 500);
        }
        return;
    }

    if (action == "create_material_transaction") {
        if (!requireModule(res, "inventory_recipes", "Nhập Xuất Kho Nguyên Vật Liệu")) return;
        auto userOpt = AuthService::instance().authenticate(req);
        if (!userOpt) { sendError(res, "Vui lòng đăng nhập!", 401); return; }
        ensureSupplierDebtTables(db);

        int64_t matId = jInt(body, "material_id", 0);
        std::string transType = jStr(body, "trans_type", "import");
        double rawQty = jNum(body, "quantity", 0.0);
        double purchaseQty = jNum(body, "purchase_qty", 0.0);
        double convFactor = jNum(body, "conversion_factor", 1.0);
        if (convFactor <= 0.0) convFactor = 1.0;
        std::string purchaseUnit = jStr(body, "purchase_unit");
        std::string expiryDate = jStr(body, "expiry_date");
        std::string wasteReason = jStr(body, "waste_reason");
        double unitPrice = jNum(body, "unit_price", 0.0);
        std::string supplier = jStr(body, "supplier");
        std::string note = jStr(body, "note");
        std::string invoiceNo = jStr(body, "invoice_no");
        double paidAmount = std::max(0.0, jNum(body, "paid_amount", 0.0));
        std::string dueDate = jStr(body, "due_date");
        std::string payMethod = jStr(body, "payment_method", "cash");

        // Dynamic UOM conversion on import (e.g., 2 x Chai 1.5L (1500ml) -> +3000 ml, unitPrice per chai -> per ml)
        double qty = rawQty;
        double baseUnitPrice = unitPrice;
        double totalCost = 0.0;
        if (transType == "import") {
            if (purchaseQty > 0.0 && convFactor > 0.0) {
                qty = purchaseQty * convFactor;
                totalCost = std::round(purchaseQty * unitPrice);
                baseUnitPrice = (qty > 0.0) ? (totalCost / qty) : unitPrice;
            } else {
                totalCost = std::round(qty * unitPrice);
                baseUnitPrice = unitPrice;
            }
        }

        if (matId <= 0 || (transType != "stocktake" && qty <= 0.0) || (transType == "stocktake" && qty < 0.0)) {
            sendError(res, "Vui lòng chọn vật liệu và số lượng hợp lệ!", 400);
            return;
        }
        auto mat = db.queryRow("SELECT * FROM materials WHERE id = :id LIMIT 1", {{":id", matId}});
        if (mat.is_null()) {
            sendError(res, "Không tìm thấy nguyên vật liệu!", 404);
            return;
        }
        double curStock = jNum(mat, "quantity", 0.0);
        double oldCost = jNum(mat, "cost_price", 0.0);
        std::string costClass = jStr(mat, "cost_class", "direct_bom");
        double newStock = curStock;
        double newAvgCost = oldCost;
        std::string matName = jStr(mat, "name");
        std::string matUnit = jStr(mat, "unit", "ml");
        if (supplier.empty()) supplier = jStr(mat, "supplier");

        double wasteLossVnd = 0.0;
        if (transType == "import") {
            newStock = curStock + qty;
            // Moving Average Cost (MAC) per base_unit
            if (baseUnitPrice > 0.0 && newStock > 0.0) {
                double oldVal = std::max(0.0, curStock) * std::max(0.0, oldCost);
                newAvgCost = (oldVal + totalCost) / newStock;
            }
        } else if (transType == "export" || transType == "waste") {
            if (curStock < qty) {
                sendError(res, "Số lượng xuất vượt quá tồn kho hiện tại (" + formatQty1(curStock) + " " + matUnit + ")!", 400);
                return;
            }
            newStock = curStock - qty;
            if (transType == "waste") {
                wasteLossVnd = std::round(qty * std::max(0.0, oldCost));
            }
        } else if (transType == "stocktake") {
            newStock = qty;
            if (qty < curStock) {
                wasteLossVnd = std::round((curStock - qty) * std::max(0.0, oldCost));
            }
        } else {
            newStock = qty;
        }

        if (transType == "import" && paidAmount > totalCost) {
            sendError(res, "Số tiền đã thanh toán không được vượt quá tổng tiền phiếu nhập!", 400);
            return;
        }

        auto nowSec = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        std::string prefix = (transType == "import") ? "PNK" : ((transType == "waste") ? "PHH" : ((transType == "stocktake") ? "PKK" : ((transType == "export") ? "PXK" : "PDC")));
        std::string transCode = prefix + "-" + std::to_string(nowSec);

        try {
            db.execute("BEGIN TRANSACTION");
            db.execute(
                "INSERT INTO material_transactions (trans_code, material_id, material_name, trans_type, quantity, unit, unit_price, total_cost, supplier, user_id, user_name, note, purchase_unit, purchase_qty, conversion_factor, expiry_date, waste_reason) "
                "VALUES (:tc, :mid, :mn, :tt, :q, :u, :p, :cost, :sup, :uid, :uname, :nt, :pu, :pq, :cf, :exp, :wr)",
                {{":tc", transCode}, {":mid", matId}, {":mn", matName}, {":tt", transType}, {":q", qty}, {":u", matUnit},
                 {":p", baseUnitPrice}, {":cost", (transType == "waste" || transType == "stocktake") ? wasteLossVnd : totalCost},
                 {":sup", supplier}, {":uid", userOpt->id}, {":uname", userOpt->fullname}, {":nt", note},
                 {":pu", purchaseUnit}, {":pq", purchaseQty}, {":cf", convFactor}, {":exp", expiryDate}, {":wr", wasteReason}}
            );
            int64_t txId = db.queryScalar("SELECT last_insert_rowid()").get<int64_t>();
            db.execute(
                "UPDATE materials SET quantity = :nq, cost_price = CASE WHEN :tt = 'import' AND :p > 0 THEN :p ELSE cost_price END, "
                "supplier = CASE WHEN :tt = 'import' AND :sup != '' THEN :sup ELSE supplier END, updated_at = CURRENT_TIMESTAMP WHERE id = :id",
                {{":nq", newStock}, {":tt", transType}, {":p", newAvgCost}, {":sup", supplier}, {":id", matId}}
            );
            if (transType == "import" && !purchaseUnit.empty() && convFactor > 0.0) {
                db.execute(
                    "INSERT INTO material_uom_presets (material_id, unit_name, factor_to_base) VALUES (:mid, :un, :cf) "
                    "ON CONFLICT(material_id, unit_name) DO UPDATE SET factor_to_base = :cf",
                    {{":mid", matId}, {":un", purchaseUnit}, {":cf", convFactor}}
                );
            }
            // Auto-record waste/spoilage or stocktake shortage into finance_expenses (separate from COGS)
            if ((transType == "waste" || transType == "stocktake") && wasteLossVnd > 0.0) {
                std::string expCat = (transType == "waste") ? "Hao hụt & Hủy hàng" : "Hao hụt kiểm kê";
                std::string expDesc = "[" + transCode + "] " + matName + " (" + (wasteReason.empty() ? note : wasteReason) + ")";
                db.execute(
                    "INSERT INTO finance_expenses (expense_date, category, description, supplier, amount, vat_amount, payment_status, source, created_by, created_at) "
                    "VALUES (date('now','localtime'), :c, :d, :s, :a, 0, 'paid', 'inventory_waste', :u, datetime('now'))",
                    {{":c", expCat}, {":d", expDesc}, {":s", supplier}, {":a", wasteLossVnd}, {":u", userOpt->fullname}}
                );
            }
            // Auto-record operating_supply (nước rửa chén, lau sàn, giẻ lau...) into OPEX finance_expenses
            if (transType == "import" && costClass == "operating_supply" && totalCost > 0.0) {
                std::string expDesc = "[" + transCode + "] Vật tư vận hành: " + matName;
                db.execute(
                    "INSERT INTO finance_expenses (expense_date, category, description, supplier, amount, vat_amount, payment_status, source, created_by, created_at) "
                    "VALUES (date('now','localtime'), 'Vật tư vận hành (OPEX)', :d, :s, :a, 0, 'paid', 'operating_supply', :u, datetime('now'))",
                    {{":d", expDesc}, {":s", supplier}, {":a", totalCost}, {":u", userOpt->fullname}}
                );
            }
            if (transType == "import" && totalCost > 0.0) {
                int64_t supId = findOrCreateSupplier(db, supplier);
                std::string invCode = "MHD-" + std::to_string(nowSec);
                db.execute(
                    "INSERT INTO supplier_invoices (invoice_code, supplier_id, supplier_name, invoice_no, total_amount, paid_amount, due_date, note, created_by, created_by_name) "
                    "VALUES (:ic, :sid, :sn, :ino, :tot, :paid, :dd, :nt, :uid, :uname)",
                    {{":ic", invCode}, {":sid", supId}, {":sn", supplier}, {":ino", invoiceNo}, {":tot", totalCost},
                     {":paid", paidAmount}, {":dd", dueDate}, {":nt", note}, {":uid", userOpt->id}, {":uname", userOpt->fullname}}
                );
                int64_t invId = db.queryScalar("SELECT last_insert_rowid()").get<int64_t>();
                db.execute(
                    "INSERT INTO supplier_invoice_items (invoice_id, material_transaction_id, material_id, material_name, quantity, unit, unit_price, total_cost) "
                    "VALUES (:iid, :tid, :mid, :mn, :q, :u, :p, :cost)",
                    {{":iid", invId}, {":tid", txId}, {":mid", matId}, {":mn", matName}, {":q", qty}, {":u", matUnit}, {":p", unitPrice}, {":cost", totalCost}}
                );
                if (paidAmount > 0.0) {
                    db.execute(
                        "INSERT INTO supplier_payments (invoice_id, amount, payment_method, note, paid_by, paid_by_name) VALUES (:iid, :amt, :pm, :nt, :uid, :uname)",
                        {{":iid", invId}, {":amt", paidAmount}, {":pm", payMethod}, {":nt", "Tạm ứng khi nhập kho"}, {":uid", userOpt->id}, {":uname", userOpt->fullname}}
                    );
                }
            }
            db.execute("COMMIT");
        } catch (const std::exception& e) {
            try { db.execute("ROLLBACK"); } catch (...) {}
            sendError(res, std::string("Lỗi lưu phiếu kho: ") + e.what(), 500);
            return;
        }
        sendJson(res, {{"success", true}, {"message", transType == "export" ? "Đã xuất kho thành công!" : "Đã lưu phiếu kho thành công!"}});
        return;
    }

    if (action == "get_transactions") {
        if (!requireModule(res, "inventory_recipes", "Lịch Sử Kho")) return;
        std::string period = BodyParser::getParam(req, body, "period", "month");
        std::string type = BodyParser::getParam(req, body, "type", "all");
        int64_t matId = 0;
        try { matId = std::stoll(BodyParser::getParam(req, body, "material_id", "0")); } catch (...) {}

        std::string sql = "SELECT * FROM material_transactions WHERE 1=1";
        std::vector<std::pair<std::string, json>> params;
        if (type == "import" || type == "export" || type == "adjustment" || type == "loss") {
            sql += " AND trans_type = :tt";
            params.emplace_back(":tt", type);
        }
        if (matId > 0) {
            sql += " AND material_id = :mid";
            params.emplace_back(":mid", matId);
        }
        if (period == "today") sql += " AND DATE(created_at) = DATE('now', 'localtime')";
        else if (period == "7d") sql += " AND DATE(created_at) >= DATE('now', 'localtime', '-7 days')";
        else if (period == "month") sql += " AND strftime('%Y-%m', created_at) = strftime('%Y-%m', 'now', 'localtime')";
        sql += " ORDER BY id DESC LIMIT 200";

        json txs = db.query(sql, params);
        double totalExpense = 0.0;
        for (const auto& t : txs) {
            if (jStr(t, "trans_type") == "import") totalExpense += jNum(t, "total_cost", 0.0);
        }
        sendJson(res, {
            {"success", true},
            {"transactions", txs},
            {"total_expense", static_cast<int64_t>(std::round(totalExpense))},
            {"count", static_cast<int>(txs.size())}
        });
        return;
    }

    if (action == "get_supplier_finance") {
        if (!requireModule(res, "inventory_recipes", "Nhà Cung Cấp & Công Nợ")) return;
        ensureSupplierDebtTables(db);
        json suppliers = db.query(R"(
            SELECT s.*,
                   (SELECT COALESCE(SUM(CASE WHEN i.total_amount > i.paid_amount THEN i.total_amount - i.paid_amount ELSE 0 END), 0)
                    FROM supplier_invoices i WHERE i.supplier_id = s.id) AS outstanding_balance,
                   (SELECT COUNT(*) FROM supplier_invoices i WHERE i.supplier_id = s.id) AS invoice_count
            FROM suppliers s
            ORDER BY s.status ASC, s.name ASC
        )");
        json invoices = db.query(R"(
            SELECT i.*, COALESCE(NULLIF(s.name, ''), i.supplier_name, '') AS supplier_display_name,
                   CASE WHEN i.paid_amount <= 0 THEN 'unpaid'
                        WHEN i.paid_amount >= i.total_amount THEN 'paid'
                        ELSE 'partial' END AS payment_status,
                   CASE WHEN i.total_amount > i.paid_amount THEN i.total_amount - i.paid_amount ELSE 0 END AS remaining_amount
            FROM supplier_invoices i
            LEFT JOIN suppliers s ON s.id = i.supplier_id
            ORDER BY i.created_at DESC, i.id DESC
            LIMIT 200
        )");
        json payments = db.query(R"(
            SELECT p.*, i.invoice_code, i.invoice_no, COALESCE(NULLIF(s.name, ''), i.supplier_name, '') AS supplier_name
            FROM supplier_payments p
            JOIN supplier_invoices i ON i.id = p.invoice_id
            LEFT JOIN suppliers s ON s.id = i.supplier_id
            ORDER BY p.paid_at DESC, p.id DESC
            LIMIT 100
        )");
        json summary = db.queryRow(R"(
            SELECT COALESCE(SUM(total_amount), 0) AS total_purchases,
                   COALESCE(SUM(paid_amount), 0) AS total_paid,
                   COALESCE(SUM(CASE WHEN total_amount > paid_amount THEN total_amount - paid_amount ELSE 0 END), 0) AS total_outstanding
            FROM supplier_invoices
        )");
        sendJson(res, {
            {"success", true},
            {"suppliers", suppliers},
            {"invoices", invoices},
            {"payments", payments},
            {"summary", summary.is_null() ? json({{"total_purchases", 0}, {"total_paid", 0}, {"total_outstanding", 0}}) : summary}
        });
        return;
    }

    if (action == "save_supplier") {
        if (!requireModule(res, "inventory_recipes", "Nhà Cung Cấp")) return;
        ensureSupplierDebtTables(db);
        int64_t id = jInt(body, "id", 0);
        std::string name = jStr(body, "name");
        if (name.empty()) { sendError(res, "Vui lòng nhập tên nhà cung cấp.", 400); return; }
        std::string contact = jStr(body, "contact_name");
        std::string phone = jStr(body, "phone");
        std::string email = jStr(body, "email");
        std::string address = jStr(body, "address");
        std::string note = jStr(body, "note");
        if (id > 0) {
            db.execute(
                "UPDATE suppliers SET name = :n, contact_name = :cn, phone = :ph, email = :em, address = :ad, note = :nt, updated_at = CURRENT_TIMESTAMP WHERE id = :id",
                {{":n", name}, {":cn", contact}, {":ph", phone}, {":em", email}, {":ad", address}, {":nt", note}, {":id", id}}
            );
            sendJson(res, {{"success", true}, {"message", "Đã cập nhật nhà cung cấp."}});
        } else {
            db.execute(
                "INSERT INTO suppliers (name, contact_name, phone, email, address, note) VALUES (:n, :cn, :ph, :em, :ad, :nt)",
                {{":n", name}, {":cn", contact}, {":ph", phone}, {":em", email}, {":ad", address}, {":nt", note}}
            );
            sendJson(res, {{"success", true}, {"message", "Đã thêm nhà cung cấp."}, {"supplier_id", db.queryScalar("SELECT last_insert_rowid()").get<int64_t>()}});
        }
        return;
    }

    if (action == "record_supplier_payment") {
        if (!requireModule(res, "inventory_recipes", "Thanh Toán Công Nợ")) return;
        auto userOpt = AuthService::instance().authenticate(req);
        if (!userOpt) { sendError(res, "Vui lòng đăng nhập!", 401); return; }
        ensureSupplierDebtTables(db);
        int64_t invId = jInt(body, "invoice_id", 0);
        double amount = std::round(jNum(body, "amount", 0.0));
        std::string payMethod = jStr(body, "payment_method", "cash");
        std::string ref = jStr(body, "reference");
        std::string note = jStr(body, "note");
        if (invId <= 0 || amount <= 0.0) { sendError(res, "Vui lòng nhập hóa đơn và số tiền thanh toán hợp lệ.", 400); return; }
        auto inv = db.queryRow("SELECT * FROM supplier_invoices WHERE id = :id LIMIT 1", {{":id", invId}});
        if (inv.is_null()) { sendError(res, "Không tìm thấy hóa đơn công nợ.", 404); return; }
        double remaining = std::round(jNum(inv, "total_amount", 0.0) - jNum(inv, "paid_amount", 0.0));
        if (amount > remaining) { sendError(res, "Số tiền thanh toán vượt quá công nợ còn lại!", 400); return; }
        try {
            db.execute("BEGIN TRANSACTION");
            db.execute("UPDATE supplier_invoices SET paid_amount = paid_amount + :amt WHERE id = :id", {{":amt", amount}, {":id", invId}});
            db.execute(
                "INSERT INTO supplier_payments (invoice_id, amount, payment_method, reference, note, paid_by, paid_by_name) "
                "VALUES (:iid, :amt, :pm, :ref, :nt, :uid, :uname)",
                {{":iid", invId}, {":amt", amount}, {":pm", payMethod}, {":ref", ref}, {":nt", note}, {":uid", userOpt->id}, {":uname", userOpt->fullname}}
            );
            db.execute("COMMIT");
        } catch (const std::exception& e) {
            try { db.execute("ROLLBACK"); } catch (...) {}
            sendError(res, std::string("Lỗi thanh toán: ") + e.what(), 500);
            return;
        }
        sendJson(res, {{"success", true}, {"message", "Đã ghi nhận thanh toán."}, {"remaining_amount", std::max(0.0, remaining - amount)}});
        return;
    }

    if (action == "batch_import_materials") {
        if (!requireModule(res, "inventory_recipes", "Nhập Kho Nguyên Vật Liệu")) return;
        auto userOpt = AuthService::instance().authenticate(req);
        if (!userOpt) {
            sendError(res, "Vui lòng đăng nhập để nhập kho!", 401);
            return;
        }
        if (!body.contains("items") || !body["items"].is_array() || body["items"].empty()) {
            sendError(res, "Không có danh sách mặt hàng để nhập kho!", 400);
            return;
        }
        ensureSupplierDebtTables(db);

        std::string supplier = jStr(body, "supplier");
        std::string invoiceNo = jStr(body, "invoice_no");
        std::string invoiceImg = jStr(body, "invoice_image");
        std::string note = jStr(body, "note");
        double paidAmount = std::max(0.0, jNum(body, "paid_amount", 0.0));
        std::string payMethod = jStr(body, "payment_method", "cash");
        std::string dueDate = jStr(body, "due_date");
        if (note.empty()) {
            note = "Nhập kho theo chứng từ: " + (invoiceNo.empty() ? "Hóa đơn mua hàng" : invoiceNo);
        }

        int importedCount = 0;
        double totalBatchCost = 0.0;
        auto nowSec = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();

        try {
            db.execute("BEGIN TRANSACTION");
            int64_t supId = findOrCreateSupplier(db, supplier);
            std::string invCode = "MHD-" + std::to_string(nowSec);
            db.execute(
                "INSERT INTO supplier_invoices (invoice_code, supplier_id, supplier_name, invoice_no, invoice_image, total_amount, paid_amount, due_date, note, created_by, created_by_name) "
                "VALUES (:ic, :sid, :sn, :ino, :img, 0, 0, :dd, :nt, :uid, :uname)",
                {{":ic", invCode}, {":sid", supId}, {":sn", supplier}, {":ino", invoiceNo}, {":img", invoiceImg},
                 {":dd", dueDate}, {":nt", note}, {":uid", userOpt->id}, {":uname", userOpt->fullname}}
            );
            int64_t invId = db.queryScalar("SELECT last_insert_rowid()").get<int64_t>();

            int idx = 1;
            for (const auto& item : body["items"]) {
                std::string name = jStr(item, "name");
                double qty = jNum(item, "quantity", 0.0);
                double unitPrice = jNum(item, "unit_price", 0.0);
                if (name.empty() || qty <= 0.0 || unitPrice < 0.0) continue;

                std::string unit = jStr(item, "unit", "kg");
                if (unit.empty()) unit = "kg";
                std::string category = jStr(item, "category", "Nguyên liệu");
                bool isNew = jBool(item, "is_new", false);
                int64_t matId = jInt(item, "material_id", 0);
                double lineCost = std::round(qty * unitPrice);

                if (isNew || matId <= 0) {
                    json existingMat = findDuplicateMaterial(db, name, 0);
                    if (!existingMat.is_null()) {
                        matId = existingMat.value("id", int64_t(0));
                        name = existingMat.value("name", name);
                        db.execute(
                            "UPDATE materials SET quantity = quantity + :q, "
                            "cost_price = CASE WHEN :p > 0 THEN :p ELSE cost_price END, "
                            "supplier = CASE WHEN :s != '' THEN :s ELSE supplier END, "
                            "updated_at = CURRENT_TIMESTAMP WHERE id = :id",
                            {{":q", qty}, {":p", unitPrice}, {":s", supplier}, {":id", matId}}
                        );
                    } else {
                        std::string matCode = jStr(item, "code");
                        if (matCode.empty() || !db.queryRow("SELECT id FROM materials WHERE UPPER(code) = UPPER(:c) LIMIT 1", {{":c", matCode}}).is_null()) {
                            matCode = generateUniqueMaterialCode(db);
                        }
                        db.execute(
                            "INSERT INTO materials (code, name, category, unit, quantity, min_quantity, cost_price, supplier, note) "
                            "VALUES (:c, :n, :cat, :u, :q, 5, :p, :s, :nt)",
                            {{":c", matCode}, {":n", name}, {":cat", category}, {":u", unit}, {":q", qty}, {":p", unitPrice},
                             {":s", supplier}, {":nt", "Khởi tạo tự động từ phiếu nhập kho thông minh"}}
                        );
                        matId = db.queryScalar("SELECT last_insert_rowid()").get<int64_t>();
                    }
                } else {
                    db.execute(
                        "UPDATE materials SET quantity = quantity + :q, "
                        "cost_price = CASE WHEN :p > 0 THEN :p ELSE cost_price END, "
                        "supplier = CASE WHEN :s != '' THEN :s ELSE supplier END, "
                        "updated_at = CURRENT_TIMESTAMP WHERE id = :id",
                        {{":q", qty}, {":p", unitPrice}, {":s", supplier}, {":id", matId}}
                    );
                }

                std::string transCode = "PNK-" + std::to_string(nowSec) + "-" + std::to_string(idx++);
                db.execute(
                    "INSERT INTO material_transactions (trans_code, material_id, material_name, trans_type, quantity, unit, unit_price, total_cost, supplier, user_id, user_name, invoice_image, note) "
                    "VALUES (:tc, :mid, :mn, 'import', :q, :u, :p, :cost, :sup, :uid, :uname, :img, :nt)",
                    {{":tc", transCode}, {":mid", matId}, {":mn", name}, {":q", qty}, {":u", unit},
                     {":p", unitPrice}, {":cost", lineCost}, {":sup", supplier},
                     {":uid", userOpt->id}, {":uname", userOpt->fullname}, {":img", invoiceImg}, {":nt", note}}
                );
                int64_t txId = db.queryScalar("SELECT last_insert_rowid()").get<int64_t>();
                db.execute(
                    "INSERT INTO supplier_invoice_items (invoice_id, material_transaction_id, material_id, material_name, quantity, unit, unit_price, total_cost) "
                    "VALUES (:iid, :tid, :mid, :mn, :q, :u, :p, :cost)",
                    {{":iid", invId}, {":tid", txId}, {":mid", matId}, {":mn", name}, {":q", qty}, {":u", unit}, {":p", unitPrice}, {":cost", lineCost}}
                );

                importedCount++;
                totalBatchCost += lineCost;
            }
            if (importedCount == 0) {
                db.execute("ROLLBACK");
                sendError(res, "Cần ít nhất một mặt hàng có số lượng và đơn giá hợp lệ!", 400);
                return;
            }
            if (paidAmount > totalBatchCost) {
                db.execute("ROLLBACK");
                sendError(res, "Số tiền đã trả không được lớn hơn tổng hóa đơn!", 400);
                return;
            }
            db.execute("UPDATE supplier_invoices SET total_amount = :tot, paid_amount = :paid WHERE id = :id",
                       {{":tot", totalBatchCost}, {":paid", paidAmount}, {":id", invId}});
            if (paidAmount > 0.0) {
                db.execute(
                    "INSERT INTO supplier_payments (invoice_id, amount, payment_method, note, paid_by, paid_by_name) VALUES (:iid, :amt, :pm, :nt, :uid, :uname)",
                    {{":iid", invId}, {":amt", paidAmount}, {":pm", payMethod}, {":nt", "Tạm ứng khi nhập kho"}, {":uid", userOpt->id}, {":uname", userOpt->fullname}}
                );
            }
            db.execute("COMMIT");
        } catch (const std::exception& e) {
            try { db.execute("ROLLBACK"); } catch (...) {}
            sendError(res, std::string("Lỗi nhập kho: ") + e.what(), 500);
            return;
        }

        sendJson(res, {
            {"success", true},
            {"imported_count", importedCount},
            {"total_cost", static_cast<int64_t>(std::round(totalBatchCost))},
            {"message", "Đã nhập kho thành công " + std::to_string(importedCount) + " mặt hàng!"}
        });
        return;
    }

    sendError(res, "Invalid operations request");
}

// 11 & 12: License handlers moved to slave_license_handlers.cpp

// ==========================================
// ADVERTISING & SLIDES HANDLER (Customer Ad Carousel)
// ==========================================

} // namespace SaleApp::Backend
