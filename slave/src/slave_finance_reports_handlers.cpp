#include "slave_handler_ctx.hpp"
#include "slave_dot6_handlers.hpp"
#include "body_parser.hpp"
#include "auth.hpp"
#include "ConfigManager.hpp"
#include <iostream>
#include <sstream>
#include <iomanip>
#include <ctime>
#include <algorithm>
#include <cmath>

namespace SaleApp::Backend {
using namespace SaleApp::Backend::Detail;

void ApiHandlers::handleReports(const httplib::Request& req, httplib::Response& res) {
    try {
        auto& db = Database::instance();
        json body = parseBody(req);
        std::string action = getAction(req, body);
        if (action.empty()) action = "summary";

        if (action == "summary" || action == "chart" || action == "top_selling" || action == "payment_methods" || action == "service_performance") {
            if (!requireModule(res, "advanced_reports", "Báo Cáo Doanh Thu Chuyên Sâu")) return;
        }

        if (action == "summary") {
            auto todayRow = db.queryRow(R"(
                SELECT 
                    COUNT(id) as total_orders,
                    COALESCE(SUM(total_amount), 0) as total_revenue,
                    COALESCE(AVG(total_amount), 0) as avg_order_value
                FROM orders 
                WHERE status = 'completed' AND date(created_at) = date('now')
            )");

            double todayRev = getDouble(todayRow, "total_revenue", 0.0);
            int64_t todayOrd = getInt(todayRow, "total_orders", 0);
            double todayAvg = getDouble(todayRow, "avg_order_value", 0.0);

            double monthRev = db.queryScalar(R"(
                SELECT COALESCE(SUM(total_amount), 0) FROM orders
                WHERE status = 'completed' AND strftime('%Y-%m', created_at) = strftime('%Y-%m', 'now')
            )").get<double>();

            auto tablesRow = db.queryRow(R"(
                SELECT 
                    COUNT(id) as total_tables,
                    SUM(CASE WHEN status = 'occupied' THEN 1 ELSE 0 END) as occupied_tables,
                    SUM(CASE WHEN status = 'free' THEN 1 ELSE 0 END) as free_tables
                FROM tables_areas
            )");

            int64_t totalTables = getInt(tablesRow, "total_tables", 0);
            int64_t occupiedTables = getInt(tablesRow, "occupied_tables", 0);
            int64_t freeTables = getInt(tablesRow, "free_tables", 0);

            int64_t totalProds = db.queryScalar("SELECT COUNT(*) FROM products WHERE status = 'active'").get<int64_t>();
            int64_t totalCats = db.queryScalar("SELECT COUNT(*) FROM categories WHERE status = 'active'").get<int64_t>();

            sendJson(res, {
                {"success", true},
                {"data", {
                    {"today_revenue", todayRev},
                    {"today_orders", todayOrd},
                    {"today_avg_order", todayAvg},
                    {"month_revenue", monthRev},
                    {"total_tables", totalTables},
                    {"occupied_tables", occupiedTables},
                    {"free_tables", freeTables},
                    {"total_products", totalProds},
                    {"total_categories", totalCats}
                }}
            });
            return;
        }

        if (action == "chart") {
            std::string period = req.get_param_value("period");
            std::string dateFrom = req.get_param_value("date_from");
            std::string dateTo = req.get_param_value("date_to");

            if (dateFrom.empty() || dateTo.empty()) {
                json rangeRow;
                if (period == "today") {
                    rangeRow = db.queryRow("SELECT date('now', 'localtime') as f, date('now', 'localtime') as t");
                } else if (period == "14d") {
                    rangeRow = db.queryRow("SELECT date('now', 'localtime', '-13 days') as f, date('now', 'localtime') as t");
                } else if (period == "30d") {
                    rangeRow = db.queryRow("SELECT date('now', 'localtime', '-29 days') as f, date('now', 'localtime') as t");
                } else if (period == "month") {
                    rangeRow = db.queryRow("SELECT date('now', 'localtime', 'start of month') as f, date('now', 'localtime') as t");
                } else if (period == "last_month") {
                    rangeRow = db.queryRow("SELECT date('now', 'localtime', 'start of month', '-1 month') as f, date('now', 'localtime', 'start of month', '-1 day') as t");
                } else {
                    rangeRow = db.queryRow("SELECT date('now', 'localtime', '-6 days') as f, date('now', 'localtime') as t");
                }
                dateFrom = getString(rangeRow, "f");
                dateTo = getString(rangeRow, "t");
            }
            if (dateFrom > dateTo) std::swap(dateFrom, dateTo);

            json chartData = db.query(R"(
                WITH RECURSIVE dates(d, step) AS (
                    SELECT date(:f), 0
                    UNION ALL
                    SELECT date(d, '+1 day'), step + 1
                    FROM dates
                    WHERE d < date(:t) AND step < 366
                ),
                agg AS (
                    SELECT date(created_at) as order_date,
                           COALESCE(SUM(total_amount), 0) as daily_revenue,
                           COUNT(id) as orders_count
                    FROM orders
                    WHERE status = 'completed'
                      AND date(created_at) >= date(:f)
                      AND date(created_at) <= date(:t)
                    GROUP BY date(created_at)
                )
                SELECT dates.d as order_date,
                       strftime('%d/%m', dates.d) as label,
                       COALESCE(agg.daily_revenue, 0) as revenue,
                       COALESCE(agg.orders_count, 0) as orders
                FROM dates
                LEFT JOIN agg ON agg.order_date = dates.d
                ORDER BY dates.d ASC
            )", {{":f", dateFrom}, {":t", dateTo}});

            double totalRev = 0.0;
            int64_t totalOrd = 0;
            json dataArr = json::array();
            for (const auto& r : chartData) {
                double rev = getDouble(r, "revenue", 0.0);
                int64_t ord = getInt(r, "orders", 0);
                totalRev += rev;
                totalOrd += ord;
                dataArr.push_back({
                    {"date", getString(r, "order_date")},
                    {"label", getString(r, "label")},
                    {"revenue", rev},
                    {"orders", ord}
                });
            }

            sendJson(res, {
                {"success", true},
                {"data", dataArr},
                {"summary", {
                    {"total_revenue", totalRev},
                    {"total_orders", totalOrd},
                    {"date_from", dateFrom},
                    {"date_to", dateTo},
                    {"days_count", dataArr.size()}
                }}
            });
            return;
        }

        if (action == "top_selling") {
            int limit = 10;
            if (req.has_param("limit")) {
                try { limit = std::stoi(req.get_param_value("limit")); } catch (...) {}
            }
            json top = db.query(R"(
                SELECT oi.product_name, SUM(oi.quantity) as total_qty, SUM(oi.subtotal) as total_revenue
                FROM order_items oi
                JOIN orders o ON oi.order_id = o.id
                WHERE o.status = 'completed'
                GROUP BY oi.product_name
                ORDER BY total_qty DESC
                LIMIT :l
            )", {{":l", limit}});

            sendJson(res, {{"success", true}, {"data", top}});
            return;
        }

        if (action == "payment_methods") {
            json pm = db.query(R"(
                SELECT COALESCE(NULLIF(payment_method, ''), 'cash') as method,
                       COUNT(*) as orders,
                       SUM(total_amount) as revenue
                FROM orders
                WHERE status = 'completed'
                GROUP BY method
                ORDER BY revenue DESC
            )");
            sendJson(res, {{"success", true}, {"data", pm}});
            return;
        }

        if (action == "service_performance") {
            auto kpiRow = db.queryRow(R"(
                SELECT 
                    COUNT(id) as total_orders,
                    COALESCE(SUM(total_amount), 0) as total_revenue
                FROM orders 
                WHERE status = 'completed' AND date(created_at) = date('now')
            )");
            int64_t totalOrders = getInt(kpiRow, "total_orders", 0);
            
            int64_t totalItems = db.queryScalar(R"(
                SELECT COALESCE(SUM(oi.quantity), 0) 
                FROM order_items oi
                JOIN orders o ON oi.order_id = o.id
                WHERE o.status = 'completed' AND date(o.created_at) = date('now')
            )").get<int64_t>();

            json topDishes = db.query(R"(
                SELECT oi.product_name, SUM(oi.quantity) as total_qty, COALESCE(p.unit, 'phần') as unit, SUM(oi.subtotal) as total_revenue
                FROM order_items oi
                JOIN orders o ON oi.order_id = o.id
                LEFT JOIN products p ON oi.product_id = p.id
                WHERE o.status = 'completed'
                GROUP BY oi.product_name
                ORDER BY total_qty DESC
                LIMIT 10
            )");

            json staffStats = db.query(R"(
                SELECT 
                    u.fullname, u.username, u.role,
                    COUNT(DISTINCT o.id) as orders_created,
                    COUNT(DISTINCT o.id) as orders_served,
                    COALESCE(SUM(o.total_amount), 0) as total_revenue,
                    8 as avg_deliver_minutes
                FROM users u
                LEFT JOIN orders o ON o.user_id = u.id AND o.status = 'completed'
                WHERE u.status = 'active'
                GROUP BY u.id
                ORDER BY total_revenue DESC
            )");

            json recentLogs = db.query("SELECT * FROM kitchen_service_logs ORDER BY id DESC LIMIT 50");

            sendJson(res, {
                {"success", true},
                {"kitchen_kpi", {
                    {"total_orders_cooked", totalOrders},
                    {"total_items_cooked", totalItems},
                    {"avg_prep_minutes", totalOrders > 0 ? 8 : 0},
                    {"avg_deliver_minutes", totalOrders > 0 ? 4 : 0},
                    {"on_time_rate", 100}
                }},
                {"top_cooked_dishes", topDishes},
                {"staff_stats", staffStats},
                {"recent_logs", recentLogs}
            });
            return;
        }

        if (action == "pos_shift_report") {
            std::string today = getCurrentDate();
            std::string dateFrom = BodyParser::getParam(req, body, "date_from", today);
            std::string dateTo = BodyParser::getParam(req, body, "date_to", today);
            std::vector<std::pair<std::string, json>> p = {{":df", dateFrom}, {":dt", dateTo}};

            json agg = db.queryRow(R"(
                SELECT COUNT(*) as total_orders,
                       COALESCE(SUM(total_amount), 0) as total_revenue,
                       COALESCE(SUM(discount_amount), 0) as total_discount,
                       COALESCE(SUM(CASE WHEN COALESCE(NULLIF(payment_method, ''), 'cash') = 'cash' THEN total_amount ELSE 0 END), 0) as cash_revenue,
                       COALESCE(SUM(CASE WHEN COALESCE(NULLIF(payment_method, ''), 'cash') = 'cash' THEN 1 ELSE 0 END), 0) as cash_orders,
                       COALESCE(SUM(CASE WHEN payment_method IN ('banking', 'transfer', 'qr') THEN total_amount ELSE 0 END), 0) as banking_revenue,
                       COALESCE(SUM(CASE WHEN payment_method IN ('banking', 'transfer', 'qr') THEN 1 ELSE 0 END), 0) as banking_orders,
                       COALESCE(SUM(CASE WHEN payment_method = 'card' THEN total_amount ELSE 0 END), 0) as card_revenue,
                       COALESCE(SUM(CASE WHEN payment_method = 'card' THEN 1 ELSE 0 END), 0) as card_orders
                FROM orders
                WHERE status = 'completed'
                  AND substr(COALESCE(NULLIF(paid_at, ''), created_at), 1, 10) >= :df
                  AND substr(COALESCE(NULLIF(paid_at, ''), created_at), 1, 10) <= :dt
            )", p);

            int64_t totalOrders = getInt(agg, "total_orders", 0);
            double totalRevenue = getDouble(agg, "total_revenue", 0.0);
            double avgOrderValue = totalOrders > 0 ? (totalRevenue / static_cast<double>(totalOrders)) : 0.0;

            json topProducts = db.query(R"(
                SELECT oi.product_name,
                       COALESCE(MAX(oi.unit), 'phần') as unit,
                       COALESCE(SUM(oi.quantity), 0) as qty,
                       COALESCE(SUM(oi.subtotal), 0) as revenue
                FROM order_items oi
                JOIN orders o ON oi.order_id = o.id
                WHERE o.status = 'completed'
                  AND substr(COALESCE(NULLIF(o.paid_at, ''), o.created_at), 1, 10) >= :df
                  AND substr(COALESCE(NULLIF(o.paid_at, ''), o.created_at), 1, 10) <= :dt
                GROUP BY oi.product_name
                ORDER BY revenue DESC
                LIMIT 5
            )", p);

            auto userOpt = AuthService::instance().authenticate(req);
            std::string userName = userOpt.has_value() && !userOpt->fullname.empty() ? userOpt->fullname : "Thu ngân";
            std::string userRole = userOpt.has_value() && !userOpt->role.empty() ? userOpt->role : "POS";
            std::time_t nowT = std::time(nullptr);
            std::tm tmBuf{};
#ifdef _WIN32
            localtime_s(&tmBuf, &nowT);
#else
            localtime_r(&nowT, &tmBuf);
#endif
            char genBuf[32] = {0};
            std::snprintf(genBuf, sizeof(genBuf), "%02d/%02d/%02d %02d:%02d:%02d",
                          tmBuf.tm_mday, tmBuf.tm_mon + 1, (tmBuf.tm_year + 1900) % 100,
                          tmBuf.tm_hour, tmBuf.tm_min, tmBuf.tm_sec);

            sendJson(res, {
                {"success", true},
                {"data", {
                    {"date_from", dateFrom},
                    {"date_to", dateTo},
                    {"total_orders", totalOrders},
                    {"total_revenue", totalRevenue},
                    {"cash_revenue", getDouble(agg, "cash_revenue", 0.0)},
                    {"cash_orders", getInt(agg, "cash_orders", 0)},
                    {"banking_revenue", getDouble(agg, "banking_revenue", 0.0)},
                    {"banking_orders", getInt(agg, "banking_orders", 0)},
                    {"card_revenue", getDouble(agg, "card_revenue", 0.0)},
                    {"card_orders", getInt(agg, "card_orders", 0)},
                    {"avg_order_value", avgOrderValue},
                    {"total_discount", getDouble(agg, "total_discount", 0.0)},
                    {"top_products", topProducts},
                    {"user_name", userName},
                    {"user_role", userRole},
                    {"generated_at", std::string(genBuf)}
                }}
            });
            return;
        }

        sendError(res, "Invalid report action: " + action, 400);
    } catch (const std::exception& e) {
        sendJson(res, {{"success", false}, {"message", std::string("Lỗi báo cáo: ") + e.what()}}, 500);
    }
}

// ==========================================
// 7. FINANCE & CASHBOOK HANDLER (Bước 4.4)
// ==========================================
void ApiHandlers::handleFinance(const httplib::Request& req, httplib::Response& res) {
    try {
        auto& db = Database::instance();
        json body = parseBody(req);
        std::string action = getAction(req, body);

        if (req.method == "GET") {
            std::string month = req.get_param_value("month");
            if (month.empty() || month.size() < 7) {
                char buf[16];
                std::time_t now = std::time(nullptr);
                std::strftime(buf, sizeof(buf), "%Y-%m", std::localtime(&now));
                month = buf;
            } else {
                month = month.substr(0, 7);
            }

            // Compute exact cycle: day 01 to last day of month
            int yr = 2026, mo = 1;
            if (std::sscanf(month.c_str(), "%d-%d", &yr, &mo) < 2 || mo < 1 || mo > 12) {
                std::time_t now = std::time(nullptr);
                std::tm* lt = std::localtime(&now);
                yr = lt ? (lt->tm_year + 1900) : 2026;
                mo = lt ? (lt->tm_mon + 1) : 1;
            }
            static const int mdays[12] = {31,28,31,30,31,30,31,31,30,31,30,31};
            int daysInMonth = mdays[mo - 1];
            if (mo == 2 && ((yr % 4 == 0 && yr % 100 != 0) || (yr % 400 == 0))) daysInMonth = 29;

            char pStartBuf[16], pEndBuf[16];
            std::snprintf(pStartBuf, sizeof(pStartBuf), "%04d-%02d-01", yr, mo);
            std::snprintf(pEndBuf, sizeof(pEndBuf), "%04d-%02d-%02d", yr, mo, daysInMonth);
            std::string periodStart = pStartBuf;
            std::string periodEnd = pEndBuf;

            std::string todayStr = getCurrentDate();
            std::string todayMonth = todayStr.substr(0, 7);
            bool isRealtimeCycle = false;
            int elapsedDays = daysInMonth;
            if (month == todayMonth && todayStr.size() >= 10) {
                isRealtimeCycle = true;
                periodEnd = todayStr; // Chưa đến ngày chốt chu kỳ: tính từ ngày 01 đến thời điểm hiện tại (real-time)
                elapsedDays = std::max(1, std::min(daysInMonth, std::stoi(todayStr.substr(8, 2))));
            } else if (month > todayMonth) {
                elapsedDays = 0;
            }

            // Ensure payment_status column exists on finance_expenses for AP debt tracking
            static bool finColChecked = false;
            if (!finColChecked) {
                finColChecked = true;
                try {
                    json cols = db.query("PRAGMA table_info(finance_expenses)");
                    bool hasPayStatus = false;
                    for (const auto& c : cols) {
                        if (c.value("name", "") == "payment_status") { hasPayStatus = true; break; }
                    }
                    if (!hasPayStatus) {
                        db.execute("ALTER TABLE finance_expenses ADD COLUMN payment_status TEXT DEFAULT 'paid'");
                    }
                } catch (...) {}
            }

            if (action == "list_expenses" || action.empty()) {
                if (!requireModule(res, "finance_reports", "Báo Cáo Tài Chính & Thuế")) return;
                json list = db.query(
                    "SELECT * FROM finance_expenses WHERE substr(expense_date, 1, 10) BETWEEN :ps AND :pe ORDER BY expense_date DESC, id DESC",
                    {{":ps", periodStart}, {":pe", periodEnd}}
                );
                sendJson(res, {{"success", true}, {"period_start", periodStart}, {"period_end", periodEnd}, {"data", list}});
                return;
            }

            if (action == "get_tax_settings") {
                json rows = db.query("SELECT setting_key, setting_value FROM store_settings WHERE setting_key LIKE 'finance_%' OR setting_key LIKE 'pos_vat_%'");
                json cfg = {
                    {"pos_vat_mode", "none"},
                    {"pos_vat_rate", "8"},
                    {"finance_tax_method", "household"},
                    {"finance_vat_rate", "8"},
                    {"finance_pit_rate", "1.5"},
                    {"finance_cit_rate", "20"},
                    {"finance_fixed_cost", "0"}
                };
                for (const auto& r : rows) {
                    std::string k = r.value("setting_key", "");
                    if (!k.empty()) cfg[k] = r.value("setting_value", "");
                }
                sendJson(res, {{"success", true}, {"data", cfg}});
                return;
            }

            if (action == "get_report") {
                if (!requireModule(res, "finance_reports", "Báo Cáo Tài Chính & Thuế")) return;
                autoProcessShifts(db);
                std::string nowTs = getCurrentTimestamp();

                json orderAgg = db.queryRow(R"(
                    SELECT COUNT(*) as order_count,
                           COALESCE(SUM(CASE WHEN subtotal > 0 THEN subtotal ELSE total_amount + COALESCE(discount_amount, 0) - COALESCE(vat_amount, 0) END), 0) as gross_sales,
                           COALESCE(SUM(COALESCE(discount_amount, 0)), 0) as discounts,
                           COALESCE(SUM(COALESCE(vat_amount, 0)), 0) as vat_collected,
                           COALESCE(SUM(total_amount), 0) as revenue
                    FROM orders
                    WHERE status = 'completed'
                      AND substr(COALESCE(NULLIF(completed_at, ''), created_at), 1, 10) BETWEEN :ps AND :pe
                )", {{":ps", periodStart}, {":pe", periodEnd}});

                int64_t orderCount = getInt(orderAgg, "order_count", 0);
                double grossSales = getDouble(orderAgg, "gross_sales", 0.0);
                double discounts = getDouble(orderAgg, "discounts", 0.0);
                double vatCollected = getDouble(orderAgg, "vat_collected", 0.0);
                double revenue = getDouble(orderAgg, "revenue", 0.0);

                // Live pending / serving tables (unrealized revenue)
                json pendingAgg = db.queryRow(
                    "SELECT COUNT(*) as cnt, COALESCE(SUM(total_amount), 0) as amt FROM orders WHERE status = 'pending'"
                );
                int64_t pendingOrdersCount = getInt(pendingAgg, "cnt", 0);
                double pendingRevenue = getDouble(pendingAgg, "amt", 0.0);

                // Receivables (công nợ phải thu: đơn đã chốt nhưng chưa thu tiền / ghi nợ)
                json recAgg = db.queryRow(R"(
                    SELECT COUNT(*) as cnt, COALESCE(SUM(total_amount), 0) as amt
                    FROM orders
                    WHERE status = 'completed'
                      AND (COALESCE(payment_status, 'paid') = 'unpaid' OR LOWER(COALESCE(payment_method, '')) = 'debt')
                      AND substr(COALESCE(NULLIF(completed_at, ''), created_at), 1, 10) BETWEEN :ps AND :pe
                )", {{":ps", periodStart}, {":pe", periodEnd}});
                int64_t receivableCount = getInt(recAgg, "cnt", 0);
                double receivableAmount = getDouble(recAgg, "amt", 0.0);

                // Smart COGS: direct from order_items + proportional estimate for orders without item cost
                json cogsRow = db.queryRow(R"(
                    SELECT COALESCE(SUM(oi.quantity * COALESCE(p.cost_price, 0)), 0) as direct_cogs,
                           COALESCE(SUM(CASE WHEN COALESCE(p.cost_price, 0) > 0 THEN oi.subtotal ELSE 0 END), 0) as costed_rev
                    FROM order_items oi
                    JOIN orders o ON oi.order_id = o.id
                    LEFT JOIN products p ON oi.product_id = p.id
                    WHERE o.status = 'completed'
                      AND substr(COALESCE(NULLIF(o.completed_at, ''), o.created_at), 1, 10) BETWEEN :ps AND :pe
                )", {{":ps", periodStart}, {":pe", periodEnd}});
                double directCogs = getDouble(cogsRow, "direct_cogs", 0.0);
                double costedRev = getDouble(cogsRow, "costed_rev", 0.0);
                double cogs = directCogs;
                if (revenue > costedRev && costedRev > 0 && directCogs > 0) {
                    double ratio = std::max(0.20, std::min(0.65, directCogs / costedRev));
                    cogs += std::round((revenue - costedRev) * ratio);
                } else if (directCogs <= 0 && revenue > 0) {
                    cogs = std::round(revenue * 0.35);
                }

                // Material inventory transactions in cycle
                double materialImportCost = 0.0, materialLossCost = 0.0;
                try {
                    materialImportCost = db.queryScalar(
                        "SELECT COALESCE(SUM(total_cost), 0) FROM material_transactions WHERE trans_type = 'import' AND substr(created_at, 1, 10) BETWEEN :ps AND :pe",
                        {{":ps", periodStart}, {":pe", periodEnd}}
                    ).get<double>();
                    materialLossCost = db.queryScalar(
                        "SELECT COALESCE(SUM(total_cost), 0) FROM material_transactions WHERE trans_type = 'loss' AND substr(created_at, 1, 10) BETWEEN :ps AND :pe",
                        {{":ps", periodStart}, {":pe", periodEnd}}
                    ).get<double>();
                } catch (...) {}

                // Real-time Labor cost from attendances (completed + live working shifts)
                ensureHrPayrollSchema(db);
                ShiftCfg finShiftCfg = loadShiftCfg(db);
                json attRows = json::array();
                try {
                    attRows = db.query(
                        "SELECT check_in_time, work_hours, hourly_rate, total_pay, status, COALESCE(is_overtime_approved, 0) as ot_app, COALESCE(overtime_multiplier, 1.0) as ot_mult, COALESCE(shift_type, 'regular') as stype FROM attendances WHERE work_date BETWEEN :ps AND :pe",
                        {{":ps", periodStart}, {":pe", periodEnd}}
                    );
                } catch (...) {}
                double laborCost = 0.0;
                double laborHours = 0.0;
                double laborRealtimeAccrued = 0.0;
                int workingStaffCount = 0;
                for (const auto& a : attRows) {
                    std::string st = a.value("status", "");
                    double rate = a.value("hourly_rate", 0.0);
                    if (st == "working") {
                        workingStaffCount++;
                        bool isOt = (a.value("ot_app", 0) == 1) || (a.value("stype", "regular") == "overtime");
                        double cMult = a.value("ot_mult", 1.0);
                        double hrs = 0.0, rh = 0.0, oh = 0.0, om = 1.0, op = 0.0, pay = 0.0;
                        computeAttendancePay(finShiftCfg, a.value("check_in_time", ""), nowTs, rate, isOt, cMult, hrs, rh, oh, om, op, pay);
                        laborHours += hrs;
                        laborCost += pay;
                        laborRealtimeAccrued += pay;
                    } else {
                        laborHours += a.value("work_hours", 0.0);
                        laborCost += a.value("total_pay", 0.0);
                    }
                }
                laborHours = std::round(laborHours * 100.0) / 100.0;
                laborCost = std::round(laborCost);

                // Finance expenses & Payables ([HR-02] Exclude pos_cash_tx & payroll_payout to prevent double counting)
                json expAgg = db.queryRow(R"(
                    SELECT COALESCE(SUM(CASE WHEN COALESCE(source, 'manual') = 'manual' AND LOWER(category) NOT IN ('nguyên vật liệu', 'lương', 'thưởng & phụ cấp') THEN amount ELSE 0 END), 0) as opex_expenses,
                           COALESCE(SUM(CASE WHEN COALESCE(source, 'manual') = 'manual' AND LOWER(category) = 'thưởng & phụ cấp' THEN amount ELSE 0 END), 0) as bonus_expenses,
                           COALESCE(SUM(CASE WHEN COALESCE(source, 'manual') = 'manual' AND LOWER(category) = 'lương' THEN amount ELSE 0 END), 0) as manual_salary_expenses,
                           COALESCE(SUM(CASE WHEN COALESCE(source, 'manual') = 'manual' AND LOWER(category) = 'nguyên vật liệu' THEN amount ELSE 0 END), 0) as nvl_expenses,
                           COALESCE(SUM(CASE WHEN COALESCE(source, 'manual') = 'manual' AND COALESCE(payment_status, 'paid') != 'unpaid' THEN amount ELSE 0 END), 0) as paid_expenses,
                           COALESCE(SUM(CASE WHEN COALESCE(source, 'manual') = 'payroll_payout' THEN amount ELSE 0 END), 0) as payroll_paid_cash,
                           COALESCE(SUM(CASE WHEN COALESCE(source, 'manual') = 'manual' THEN amount ELSE 0 END), 0) as total_expenses,
                           COALESCE(SUM(CASE WHEN COALESCE(source, 'manual') = 'manual' THEN vat_amount ELSE 0 END), 0) as vat_input,
                           COALESCE(SUM(CASE WHEN COALESCE(payment_status, 'paid') = 'unpaid' THEN amount ELSE 0 END), 0) as payable_debt,
                           COALESCE(SUM(CASE WHEN COALESCE(payment_status, 'paid') = 'unpaid' THEN 1 ELSE 0 END), 0) as payable_count
                    FROM finance_expenses
                    WHERE substr(expense_date, 1, 10) BETWEEN :ps AND :pe
                )", {{":ps", periodStart}, {":pe", periodEnd}});

                double opexExpenses = getDouble(expAgg, "opex_expenses", 0.0);
                double bonusCost = getDouble(expAgg, "bonus_expenses", 0.0) + ((laborCost <= 0.0) ? getDouble(expAgg, "manual_salary_expenses", 0.0) : 0.0);
                double nvlExpenses = getDouble(expAgg, "nvl_expenses", 0.0);
                double paidFinanceExpenses = getDouble(expAgg, "paid_expenses", 0.0);
                double payrollPaidCash = getDouble(expAgg, "payroll_paid_cash", 0.0);
                double vatInput = getDouble(expAgg, "vat_input", 0.0);
                double expPayableDebt = getDouble(expAgg, "payable_debt", 0.0);
                int64_t expPayableCount = getInt(expAgg, "payable_count", 0);

                // Merge Supplier Invoices Payables & Payments (Công nợ & thực trả Nhà Cung Cấp)
                double supplierPayableDebt = 0.0;
                int64_t supplierPayableCount = 0;
                double supplierPaidInPeriod = 0.0;
                try {
                    json supDebtRow = db.queryRow(R"(
                        SELECT COALESCE(SUM(CASE WHEN total_amount > paid_amount THEN total_amount - paid_amount ELSE 0 END), 0) as debt,
                               COALESCE(SUM(CASE WHEN total_amount > paid_amount THEN 1 ELSE 0 END), 0) as cnt
                        FROM supplier_invoices
                    )");
                    supplierPayableDebt = getDouble(supDebtRow, "debt", 0.0);
                    supplierPayableCount = getInt(supDebtRow, "cnt", 0);
                    supplierPaidInPeriod = db.queryScalar(
                        "SELECT COALESCE(SUM(amount), 0) FROM supplier_payments WHERE substr(paid_at, 1, 10) BETWEEN :ps AND :pe",
                        {{":ps", periodStart}, {":pe", periodEnd}}
                    ).get<double>();
                } catch (...) {}
                double payableDebt = expPayableDebt + supplierPayableDebt;
                int64_t payableCount = expPayableCount + supplierPayableCount;

                // Counter cash transactions & POS shift discrepancy in period
                double cashOutCounter = 0.0, shiftDiscrepancy = 0.0;
                try {
                    cashOutCounter = db.queryScalar(
                        "SELECT COALESCE(SUM(amount), 0) FROM cash_transactions WHERE trans_type = 'out' AND substr(created_at, 1, 10) BETWEEN :ps AND :pe",
                        {{":ps", periodStart}, {":pe", periodEnd}}
                    ).get<double>();
                } catch (...) {}
                try {
                    shiftDiscrepancy = db.queryScalar(
                        "SELECT COALESCE(SUM(discrepancy), 0) FROM pos_shifts WHERE status = 'closed' AND substr(COALESCE(NULLIF(closed_at, ''), opened_at), 1, 10) BETWEEN :ps AND :pe",
                        {{":ps", periodStart}, {":pe", periodEnd}}
                    ).get<double>();
                } catch (...) {}
                double shortageLoss = (shiftDiscrepancy < 0) ? -shiftDiscrepancy : 0.0;

                // Expense breakdown groups (manual + smart auto categories)
                json expenseGroups = db.query(R"(
                    SELECT category, SUM(amount) as amount, SUM(vat_amount) as vat, COUNT(*) as count
                    FROM finance_expenses
                    WHERE substr(expense_date, 1, 10) BETWEEN :ps AND :pe
                      AND COALESCE(source, 'manual') = 'manual'
                    GROUP BY category
                    ORDER BY amount DESC
                )", {{":ps", periodStart}, {":pe", periodEnd}});

                if (laborCost > 0) {
                    expenseGroups.push_back({
                        {"category", "Lương nhân sự (Chấm công Realtime)"},
                        {"amount", laborCost},
                        {"vat", 0},
                        {"count", static_cast<int>(attRows.size())},
                        {"auto", true}
                    });
                }
                if (cashOutCounter > 0) {
                    expenseGroups.push_back({
                        {"category", "Chi tại quầy (Sổ quỹ ca)"},
                        {"amount", cashOutCounter},
                        {"vat", 0},
                        {"count", 1},
                        {"auto", true}
                    });
                }
                if (materialLossCost > 0) {
                    expenseGroups.push_back({
                        {"category", "Hao hụt / Hủy nguyên liệu"},
                        {"amount", materialLossCost},
                        {"vat", 0},
                        {"count", 1},
                        {"auto", true}
                    });
                }
                if (shortageLoss > 0) {
                    expenseGroups.push_back({
                        {"category", "Thất thoát / Lệch két ca"},
                        {"amount", shortageLoss},
                        {"vat", 0},
                        {"count", 1},
                        {"auto", true}
                    });
                }

                // Daily revenue + daily expense map for ALL days 01 -> daysInMonth
                json dailyRaw = db.query(R"(
                    SELECT substr(COALESCE(NULLIF(completed_at, ''), created_at), 1, 10) as day,
                           COUNT(*) as orders,
                           COALESCE(SUM(total_amount), 0) as revenue
                    FROM orders
                    WHERE status = 'completed'
                      AND substr(COALESCE(NULLIF(completed_at, ''), created_at), 1, 10) BETWEEN :ps AND :pe
                    GROUP BY substr(COALESCE(NULLIF(completed_at, ''), created_at), 1, 10)
                )", {{":ps", periodStart}, {":pe", periodEnd}});

                std::map<std::string, std::pair<int64_t, double>> dayRevMap;
                for (const auto& d : dailyRaw) {
                    dayRevMap[d.value("day", "")] = {getInt(d, "orders", 0), getDouble(d, "revenue", 0.0)};
                }
                json dailyRevenue = json::array();
                for (int d = 1; d <= daysInMonth; ++d) {
                    char dbuf[16];
                    std::snprintf(dbuf, sizeof(dbuf), "%04d-%02d-%02d", yr, mo, d);
                    std::string dKey = dbuf;
                    auto it = dayRevMap.find(dKey);
                    dailyRevenue.push_back({
                        {"day", dKey},
                        {"orders", it != dayRevMap.end() ? it->second.first : 0},
                        {"revenue", it != dayRevMap.end() ? it->second.second : 0.0}
                    });
                }

                json categoryBreakdown = db.query(R"(
                    SELECT COALESCE(c.name, 'Khác') as category,
                           COALESCE(SUM(oi.quantity), 0) as qty,
                           COALESCE(SUM(oi.subtotal), 0) as revenue
                    FROM order_items oi
                    JOIN orders o ON oi.order_id = o.id
                    LEFT JOIN products p ON oi.product_id = p.id
                    LEFT JOIN categories c ON p.category_id = c.id
                    WHERE o.status = 'completed'
                      AND substr(COALESCE(NULLIF(o.completed_at, ''), o.created_at), 1, 10) BETWEEN :ps AND :pe
                    GROUP BY COALESCE(c.name, 'Khác')
                    ORDER BY revenue DESC
                )", {{":ps", periodStart}, {":pe", periodEnd}});

                json paymentBreakdown = db.query(R"(
                    SELECT COALESCE(NULLIF(payment_method, ''), 'cash') as method,
                           COUNT(*) as orders,
                           COALESCE(SUM(total_amount), 0) as revenue
                    FROM orders
                    WHERE status = 'completed'
                      AND substr(COALESCE(NULLIF(completed_at, ''), created_at), 1, 10) BETWEEN :ps AND :pe
                    GROUP BY COALESCE(NULLIF(payment_method, ''), 'cash')
                    ORDER BY revenue DESC
                )", {{":ps", periodStart}, {":pe", periodEnd}});

                double totalLabor = laborCost + bonusCost;
                double totalOperatingExpenses = opexExpenses + totalLabor + cashOutCounter + materialLossCost + shortageLoss;
                double grossProfit = revenue - cogs;
                double netProfit = grossProfit - totalOperatingExpenses;
                double totalCosts = cogs + totalOperatingExpenses;

                // Cashflow (Dòng tiền thực tế thu/chi trong kỳ) & COGS Data Quality
                double cashInflow = std::max(0.0, revenue - receivableAmount);
                double cashOutflow = supplierPaidInPeriod + paidFinanceExpenses + cashOutCounter + payrollPaidCash;
                double netCashflow = cashInflow - cashOutflow;
                double estimatedCogs = std::max(0.0, cogs - directCogs);
                double cogsCoveragePct = (revenue > 0.0) ? std::min(100.0, std::round((costedRev / revenue) * 100.0)) : 100.0;

                double projectedRevenue = (elapsedDays > 0 && elapsedDays < daysInMonth)
                    ? std::round((revenue / elapsedDays) * daysInMonth)
                    : revenue;
                double projectedNetProfit = (elapsedDays > 0 && elapsedDays < daysInMonth)
                    ? std::round((netProfit / elapsedDays) * daysInMonth)
                    : netProfit;

                sendJson(res, {
                    {"success", true},
                    {"month", month},
                    {"period_start", periodStart},
                    {"period_end", periodEnd},
                    {"is_realtime_cycle", isRealtimeCycle},
                    {"realtime_as_of", nowTs},
                    {"days_in_month", daysInMonth},
                    {"elapsed_days", elapsedDays},
                    {"summary", {
                        {"order_count", orderCount},
                        {"gross_sales", grossSales},
                        {"discounts", discounts},
                        {"vat_collected", vatCollected},
                        {"vat_input", vatInput},
                        {"revenue", revenue},
                        {"pending_orders_count", pendingOrdersCount},
                        {"pending_revenue", pendingRevenue},
                        {"cogs", cogs},
                        {"gross_profit", grossProfit},
                        {"opex_expenses", opexExpenses},
                        {"nvl_expenses", nvlExpenses},
                        {"material_import_cost", materialImportCost},
                        {"material_loss_cost", materialLossCost},
                        {"labor_cost", laborCost},
                        {"labor_hours", laborHours},
                        {"working_staff_count", workingStaffCount},
                        {"labor_realtime_accrued", laborRealtimeAccrued},
                        {"bonus_cost", bonusCost},
                        {"total_labor", totalLabor},
                        {"cash_out_counter", cashOutCounter},
                        {"shift_discrepancy", shiftDiscrepancy},
                        {"shortage_loss", shortageLoss},
                        {"expenses", totalOperatingExpenses},
                        {"total_costs", totalCosts},
                        {"net_profit", netProfit},
                        {"receivable_count", receivableCount},
                        {"receivable_amount", receivableAmount},
                        {"payable_count", payableCount},
                        {"payable_debt", payableDebt},
                        {"supplier_payable_debt", supplierPayableDebt},
                        {"expense_payable_debt", expPayableDebt},
                        {"supplier_paid_in_period", supplierPaidInPeriod},
                        {"cash_inflow", cashInflow},
                        {"cash_outflow", cashOutflow},
                        {"net_cashflow", netCashflow},
                        {"direct_cogs", directCogs},
                        {"estimated_cogs", estimatedCogs},
                        {"cogs_coverage_pct", cogsCoveragePct},
                        {"projected_revenue", projectedRevenue},
                        {"projected_net_profit", projectedNetProfit}
                    }},
                    {"expense_groups", expenseGroups},
                    {"daily_revenue", dailyRevenue},
                    {"category_breakdown", categoryBreakdown},
                    {"payment_breakdown", paymentBreakdown},
                    {"promo_breakdown", [&]() {
                        json pb = json::array();
                        try {
                            ensurePromotionSchema(db);
                            pb = db.query(R"(
                                SELECT COALESCE(NULLIF(promo_code, ''), 'THU_CONG') as promo_code,
                                       COALESCE(NULLIF(promo_name, ''), 'Giảm giá thủ công POS') as promo_name,
                                       COUNT(*) as orders,
                                       COALESCE(SUM(discount_amount), 0) as discount_total,
                                       COALESCE(SUM(total_amount), 0) as net_revenue
                                FROM orders
                                WHERE status = 'completed' AND COALESCE(discount_amount, 0) > 0
                                  AND substr(COALESCE(NULLIF(completed_at, ''), created_at), 1, 10) BETWEEN :ps AND :pe
                                GROUP BY promo_code, promo_name
                                ORDER BY discount_total DESC
                            )", {{":ps", periodStart}, {":pe", periodEnd}});
                        } catch (...) {}
                        return pb;
                    }()}
                });
                return;
            }

            if (action == "get_pnl_comparison") {
                if (!requireModule(res, "finance_reports", "Báo Cáo Tài Chính & Thuế")) return;
                autoProcessShifts(db);
                std::string nowTs = getCurrentTimestamp();

                auto calcMonthPnl = [&](int y, int m) -> json {
                    int dim = mdays[m - 1];
                    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || (y % 400 == 0))) dim = 29;
                    char ps[16], pe[16], ym[16], lbl[16];
                    std::snprintf(ps, sizeof(ps), "%04d-%02d-01", y, m);
                    std::snprintf(pe, sizeof(pe), "%04d-%02d-%02d", y, m, dim);
                    std::snprintf(ym, sizeof(ym), "%04d-%02d", y, m);
                    std::snprintf(lbl, sizeof(lbl), "T%02d/%04d", m, y);
                    std::string pStart = ps, pEnd = pe;

                    json oAgg = db.queryRow(R"(
                        SELECT COUNT(*) as order_count,
                               COALESCE(SUM(CASE WHEN subtotal > 0 THEN subtotal ELSE total_amount + COALESCE(discount_amount, 0) - COALESCE(vat_amount, 0) END), 0) as gross_sales,
                               COALESCE(SUM(COALESCE(discount_amount, 0)), 0) as discounts,
                               COALESCE(SUM(total_amount), 0) as revenue
                        FROM orders
                        WHERE status = 'completed'
                          AND substr(COALESCE(NULLIF(completed_at, ''), created_at), 1, 10) BETWEEN :ps AND :pe
                    )", {{":ps", pStart}, {":pe", pEnd}});
                    int64_t orderCount = getInt(oAgg, "order_count", 0);
                    double grossSales = getDouble(oAgg, "gross_sales", 0.0);
                    double discounts = getDouble(oAgg, "discounts", 0.0);
                    double revenue = getDouble(oAgg, "revenue", 0.0);

                    json cRow = db.queryRow(R"(
                        SELECT COALESCE(SUM(oi.quantity * COALESCE(p.cost_price, 0)), 0) as direct_cogs,
                               COALESCE(SUM(CASE WHEN COALESCE(p.cost_price, 0) > 0 THEN oi.subtotal ELSE 0 END), 0) as costed_rev
                        FROM order_items oi
                        JOIN orders o ON oi.order_id = o.id
                        LEFT JOIN products p ON oi.product_id = p.id
                        WHERE o.status = 'completed'
                          AND substr(COALESCE(NULLIF(o.completed_at, ''), o.created_at), 1, 10) BETWEEN :ps AND :pe
                    )", {{":ps", pStart}, {":pe", pEnd}});
                    double directCogs = getDouble(cRow, "direct_cogs", 0.0);
                    double costedRev = getDouble(cRow, "costed_rev", 0.0);
                    double cogs = directCogs;
                    if (revenue > costedRev && costedRev > 0 && directCogs > 0) {
                        double ratio = std::max(0.20, std::min(0.65, directCogs / costedRev));
                        cogs += std::round((revenue - costedRev) * ratio);
                    } else if (directCogs <= 0 && revenue > 0) {
                        cogs = std::round(revenue * 0.35);
                    }

                    ensureHrPayrollSchema(db);
                    ShiftCfg cmpShiftCfg = loadShiftCfg(db);
                    json aRows = db.query(
                        "SELECT check_in_time, work_hours, hourly_rate, total_pay, status, COALESCE(is_overtime_approved, 0) as ot_app, COALESCE(overtime_multiplier, 1.0) as ot_mult, COALESCE(shift_type, 'regular') as stype FROM attendances WHERE work_date BETWEEN :ps AND :pe",
                        {{":ps", pStart}, {":pe", pEnd}}
                    );
                    double laborCost = 0.0;
                    for (const auto& a : aRows) {
                        if (a.value("status", "") == "working") {
                            bool isOt = (a.value("ot_app", 0) == 1) || (a.value("stype", "regular") == "overtime");
                            double hrs = 0.0, rh = 0.0, oh = 0.0, om = 1.0, op = 0.0, pay = 0.0;
                            computeAttendancePay(cmpShiftCfg, a.value("check_in_time", ""), nowTs, a.value("hourly_rate", 0.0), isOt, a.value("ot_mult", 1.0), hrs, rh, oh, om, op, pay);
                            laborCost += pay;
                        } else {
                            laborCost += a.value("total_pay", 0.0);
                        }
                    }
                    laborCost = std::round(laborCost);

                    json eAgg = db.queryRow(R"(
                        SELECT COALESCE(SUM(CASE WHEN COALESCE(source, 'manual') = 'manual' AND LOWER(category) NOT IN ('nguyên vật liệu', 'lương', 'thưởng & phụ cấp') THEN amount ELSE 0 END), 0) as opex_expenses,
                               COALESCE(SUM(CASE WHEN COALESCE(source, 'manual') = 'manual' AND LOWER(category) = 'thưởng & phụ cấp' THEN amount ELSE 0 END), 0) as bonus_expenses,
                               COALESCE(SUM(CASE WHEN COALESCE(source, 'manual') = 'manual' AND LOWER(category) = 'lương' THEN amount ELSE 0 END), 0) as manual_salary_expenses
                        FROM finance_expenses
                        WHERE substr(expense_date, 1, 10) BETWEEN :ps AND :pe
                    )", {{":ps", pStart}, {":pe", pEnd}});
                    double opex = getDouble(eAgg, "opex_expenses", 0.0);
                    double bonus = getDouble(eAgg, "bonus_expenses", 0.0) + ((laborCost <= 0.0) ? getDouble(eAgg, "manual_salary_expenses", 0.0) : 0.0);

                    double cashOut = db.queryScalar(
                        "SELECT COALESCE(SUM(amount), 0) FROM cash_transactions WHERE trans_type = 'out' AND substr(created_at, 1, 10) BETWEEN :ps AND :pe",
                        {{":ps", pStart}, {":pe", pEnd}}
                    ).get<double>();
                    double mLoss = db.queryScalar(
                        "SELECT COALESCE(SUM(total_cost), 0) FROM material_transactions WHERE trans_type = 'loss' AND substr(created_at, 1, 10) BETWEEN :ps AND :pe",
                        {{":ps", pStart}, {":pe", pEnd}}
                    ).get<double>();
                    double sDisc = db.queryScalar(
                        "SELECT COALESCE(SUM(discrepancy), 0) FROM pos_shifts WHERE status = 'closed' AND substr(COALESCE(NULLIF(closed_at, ''), opened_at), 1, 10) BETWEEN :ps AND :pe",
                        {{":ps", pStart}, {":pe", pEnd}}
                    ).get<double>();
                    double lossShortage = cashOut + mLoss + (sDisc < 0 ? -sDisc : 0.0);

                    double totalLabor = laborCost + bonus;
                    double totalExpenses = opex + totalLabor + lossShortage;
                    double grossProfit = revenue - cogs;
                    double netProfit = grossProfit - totalExpenses;
                    double grossMargin = (revenue > 0) ? std::round((grossProfit / revenue) * 1000.0) / 10.0 : 0.0;
                    double netMargin = (revenue > 0) ? std::round((netProfit / revenue) * 1000.0) / 10.0 : 0.0;

                    return {
                        {"month", std::string(ym)},
                        {"label", std::string(lbl)},
                        {"order_count", orderCount},
                        {"gross_sales", grossSales},
                        {"discounts", discounts},
                        {"revenue", revenue},
                        {"cogs", cogs},
                        {"gross_profit", grossProfit},
                        {"gross_margin_pct", grossMargin},
                        {"total_labor", totalLabor},
                        {"opex_expenses", opex},
                        {"loss_shortage", lossShortage},
                        {"total_expenses", totalExpenses},
                        {"net_profit", netProfit},
                        {"net_margin_pct", netMargin}
                    };
                };

                json months = json::array();
                for (int offset = -2; offset <= 0; ++offset) {
                    int ty = yr;
                    int tm = mo + offset;
                    while (tm <= 0) { tm += 12; ty -= 1; }
                    while (tm > 12) { tm -= 12; ty += 1; }
                    months.push_back(calcMonthPnl(ty, tm));
                }

                sendJson(res, {{"success", true}, {"months", months}});
                return;
            }

            // Trạng thái Ca làm việc hiện tại của Thu ngân (Kế toán Ca & Sổ quỹ tại quầy)
            if (action == "shift_status") {
                ShiftCfg sCfg = loadShiftCfg(db);
                int64_t openOrdersCnt = 0;
                try {
                    openOrdersCnt = db.queryScalar("SELECT COUNT(*) FROM orders WHERE status NOT IN ('completed', 'cancelled')").get<int64_t>();
                } catch (...) {}

                auto shift = db.queryRow("SELECT * FROM pos_shifts WHERE status = 'open' ORDER BY id DESC LIMIT 1");
                if (shift.is_null()) {
                    sendJson(res, {
                        {"success", true},
                        {"has_open_shift", false},
                        {"blind_handover", sCfg.posBlindHandover},
                        {"open_orders_count", openOrdersCnt},
                        {"shift", nullptr},
                        {"transactions", json::array()}
                    });
                    return;
                }

                int64_t shiftId = getInt(shift, "id", 0);
                std::string openedAt = getString(shift, "opened_at", "2000-01-01 00:00:00");
                double openingCash = getDouble(shift, "opening_cash", 0.0);

                double cashSales = db.queryScalar(
                    "SELECT COALESCE(SUM(total_amount), 0) FROM orders WHERE status = 'completed' AND COALESCE(NULLIF(payment_method, ''), 'cash') = 'cash' AND COALESCE(NULLIF(paid_at, ''), created_at) >= :oa",
                    {{":oa", openedAt}}
                ).get<double>();
                double bankingSales = db.queryScalar(
                    "SELECT COALESCE(SUM(total_amount), 0) FROM orders WHERE status = 'completed' AND payment_method IN ('banking', 'transfer', 'qr') AND COALESCE(NULLIF(paid_at, ''), created_at) >= :oa",
                    {{":oa", openedAt}}
                ).get<double>();
                double cardSales = db.queryScalar(
                    "SELECT COALESCE(SUM(total_amount), 0) FROM orders WHERE status = 'completed' AND payment_method = 'card' AND COALESCE(NULLIF(paid_at, ''), created_at) >= :oa",
                    {{":oa", openedAt}}
                ).get<double>();

                double cashIn = db.queryScalar(
                    "SELECT COALESCE(SUM(amount), 0) FROM cash_transactions WHERE shift_id = :sid AND trans_type = 'in'",
                    {{":sid", shiftId}}
                ).get<double>();
                double cashOut = db.queryScalar(
                    "SELECT COALESCE(SUM(amount), 0) FROM cash_transactions WHERE shift_id = :sid AND trans_type = 'out'",
                    {{":sid", shiftId}}
                ).get<double>();

                double expectedCash = openingCash + cashSales + cashIn - cashOut;
                int64_t refundDueCnt = 0, extraDueCnt = 0, pendingVoidCnt = 0, voidCnt = 0, discCnt = 0;
                try {
                    refundDueCnt = db.queryScalar("SELECT COUNT(*) FROM orders WHERE COALESCE(settlement_status, 'settled') = 'refund_due'").get<int64_t>();
                    extraDueCnt = db.queryScalar("SELECT COUNT(*) FROM orders WHERE COALESCE(settlement_status, 'settled') = 'extra_due'").get<int64_t>();
                    pendingVoidCnt = db.queryScalar("SELECT COUNT(*) FROM orders WHERE status = 'pending' AND (COALESCE(pending_void, 0) = 1 OR kitchen_status = 'cancel_requested')").get<int64_t>();
                    voidCnt = db.queryScalar("SELECT COUNT(*) FROM audit_logs WHERE action_code IN ('VOID_ORDER', 'VOID_PAID_ORDER') AND created_at >= :oa", {{":oa", openedAt}}).get<int64_t>();
                    discCnt = db.queryScalar("SELECT COUNT(*) FROM audit_logs WHERE action_code = 'MANUAL_DISCOUNT' AND created_at >= :oa", {{":oa", openedAt}}).get<int64_t>();
                } catch (...) {}
                shift["cash_sales"] = cashSales;
                shift["banking_sales"] = bankingSales;
                shift["card_sales"] = cardSales;
                shift["cash_in"] = cashIn;
                shift["cash_out"] = cashOut;
                shift["expected_cash"] = expectedCash;
                shift["refund_due_count"] = refundDueCnt;
                shift["extra_due_count"] = extraDueCnt;
                shift["pending_void_count"] = pendingVoidCnt;
                shift["void_count"] = voidCnt;
                shift["discount_count"] = discCnt;

                json txs = db.query("SELECT * FROM cash_transactions WHERE shift_id = :sid ORDER BY id DESC LIMIT 30", {{":sid", shiftId}});
                sendJson(res, {
                    {"success", true},
                    {"has_open_shift", true},
                    {"blind_handover", sCfg.posBlindHandover},
                    {"open_orders_count", openOrdersCnt},
                    {"shift", shift},
                    {"transactions", txs}
                });
                return;
            }

            // Báo cáo Kiểm toán Nội bộ (Audit Trail) & Đối soát Giao Ca dành cho Admin / Kế toán
            if (action == "audit_and_shifts") {
                int64_t criticalCount = db.queryScalar("SELECT COUNT(*) FROM audit_logs WHERE severity = 'CRITICAL'").get<int64_t>();
                int64_t voidCount = db.queryScalar("SELECT COUNT(*) FROM audit_logs WHERE action_code = 'VOID_ORDER'").get<int64_t>();
                double voidAmount = db.queryScalar("SELECT COALESCE(SUM(amount_impact), 0) FROM audit_logs WHERE action_code = 'VOID_ORDER'").get<double>();
                int64_t discCount = db.queryScalar("SELECT COUNT(*) FROM audit_logs WHERE action_code = 'MANUAL_DISCOUNT'").get<int64_t>();
                double discAmount = db.queryScalar("SELECT COALESCE(SUM(amount_impact), 0) FROM audit_logs WHERE action_code = 'MANUAL_DISCOUNT'").get<double>();
                double totalShiftDiff = db.queryScalar("SELECT COALESCE(SUM(discrepancy), 0) FROM pos_shifts WHERE status = 'closed'").get<double>();

                json auditLogs = db.query("SELECT * FROM audit_logs ORDER BY id DESC LIMIT 100");
                json shifts = db.query("SELECT * FROM pos_shifts ORDER BY id DESC LIMIT 30");
                json cashTxs = db.query("SELECT * FROM cash_transactions ORDER BY id DESC LIMIT 50");

                sendJson(res, {
                    {"success", true},
                    {"audit_kpi", {
                        {"critical_count", criticalCount},
                        {"void_count", voidCount},
                        {"void_amount", voidAmount},
                        {"discount_count", discCount},
                        {"discount_amount", discAmount},
                        {"total_shift_discrepancy", totalShiftDiff}
                    }},
                    {"audit_logs", auditLogs},
                    {"shifts", shifts},
                    {"cash_transactions", cashTxs}
                });
                return;
            }
        }

        if (req.method == "POST") {
            if (action == "save_expense") {
                if (!requireModule(res, "finance_reports", "Báo Cáo Tài Chính & Thuế")) return;
                auto userOpt = AuthService::instance().authenticate(req);
                if (!userOpt || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
                    sendError(res, "Chỉ Chủ quán (Admin) mới được ghi nhận/sửa khoản chi!", userOpt ? 403 : 401);
                    return;
                }
                int64_t id = getInt(body, "id");
                std::string date = getString(body, "expense_date");
                std::string category = getString(body, "category", "Khác");
                std::string desc = getString(body, "description");
                std::string supplier = getString(body, "supplier");
                double amount = getDouble(body, "amount", 0.0);
                double vat = getDouble(body, "vat_amount", 0.0);
                std::string payStatus = getString(body, "payment_status", "paid");
                if (payStatus != "unpaid") payStatus = "paid";

                if (date.empty()) date = getCurrentDate();
                if (amount <= 0) {
                    sendJson(res, {{"success", false}, {"message", "Số tiền phải lớn hơn 0!"}}, 400);
                    return;
                }

                if (id > 0) {
                    db.execute(R"(
                        UPDATE finance_expenses
                        SET expense_date = :d, category = :c, description = :n, supplier = :s, amount = :a, vat_amount = :v, payment_status = :ps
                        WHERE id = :id
                    )", {
                        {":d", date}, {":c", category}, {":n", desc}, {":s", supplier},
                        {":a", amount}, {":v", vat}, {":ps", payStatus}, {":id", id}
                    });
                } else {
                    db.execute(R"(
                        INSERT INTO finance_expenses (expense_date, category, description, supplier, amount, vat_amount, payment_status, created_by, created_at)
                        VALUES (:d, :c, :n, :s, :a, :v, :ps, 'admin', datetime('now'))
                    )", {
                        {":d", date}, {":c", category}, {":n", desc}, {":s", supplier},
                        {":a", amount}, {":v", vat}, {":ps", payStatus}
                    });
                }
                sendJson(res, {{"success", true}, {"message", "Đã lưu khoản chi."}});
                return;
            }

            if (action == "mark_expense_paid") {
                if (!requireModule(res, "finance_reports", "Báo Cáo Tài Chính & Thuế")) return;
                auto userOpt = AuthService::instance().authenticate(req);
                if (!userOpt || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
                    sendError(res, "Chỉ Chủ quán (Admin) mới được xác nhận thanh toán công nợ!", userOpt ? 403 : 401);
                    return;
                }
                int64_t id = getInt(body, "id");
                db.execute("UPDATE finance_expenses SET payment_status = 'paid' WHERE id = :id", {{":id", id}});
                sendJson(res, {{"success", true}, {"message", "Đã xác nhận thanh toán công nợ."}});
                return;
            }

            if (action == "delete_expense") {
                if (!requireModule(res, "finance_reports", "Báo Cáo Tài Chính & Thuế")) return;
                auto userOpt = AuthService::instance().authenticate(req);
                if (!userOpt || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
                    sendError(res, "Chỉ Chủ quán (Admin) mới được xóa khoản chi!", userOpt ? 403 : 401);
                    return;
                }
                int64_t id = getInt(body, "id");
                db.execute("DELETE FROM finance_expenses WHERE id = :id", {{":id", id}});
                sendJson(res, {{"success", true}, {"message", "Đã xóa khoản chi."}});
                return;
            }

            if (action == "save_tax_settings") {
                auto userOpt = AuthService::instance().authenticate(req);
                if (!userOpt || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
                    sendError(res, "Chỉ Chủ quán (Admin) mới được cấu hình thuế!", userOpt ? 403 : 401);
                    return;
                }
                for (auto it = body.begin(); it != body.end(); ++it) {
                    std::string k = it.key();
                    if (k.rfind("finance_", 0) == 0 || k.rfind("pos_vat_", 0) == 0) {
                        std::string v = it.value().is_string() ? it.value().get<std::string>() : it.value().dump();
                        db.execute(
                            "INSERT INTO store_settings (setting_key, setting_value) VALUES (:k, :v) "
                            "ON CONFLICT(setting_key) DO UPDATE SET setting_value = :v",
                            {{":k", k}, {":v", v}}
                        );
                    }
                }
                sendJson(res, {{"success", true}, {"message", "Đã lưu cấu hình thuế thành công!"}});
                return;
            }

            // Mở Ca làm việc mới (Opening Cash)
            if (action == "open_shift") {
                auto userOpt = AuthService::instance().authenticate(req);
                int64_t uId = userOpt ? userOpt->id : 2;
                std::string uName = userOpt ? userOpt->fullname : "Thu ngân";
                std::string uRole = userOpt ? userOpt->role : "cashier";

                auto existing = db.queryRow("SELECT id FROM pos_shifts WHERE status = 'open' LIMIT 1");
                if (!existing.is_null()) {
                    sendErrorCode(res, "POS_SHIFT_ALREADY_OPEN", "Hiện đang có một ca làm việc đang mở! Vui lòng kết ca cũ trước khi mở ca mới.", json::object(), 400);
                    return;
                }

                double openingCash = getDouble(body, "opening_cash", 0.0);
                std::string note = getString(body, "note", "Mở ca chuẩn");
                std::string nowStr = getCurrentTimestamp();

                int64_t cnt = db.queryScalar("SELECT COUNT(*) FROM pos_shifts").get<int64_t>() + 1;
                char codeBuf[32];
                std::snprintf(codeBuf, sizeof(codeBuf), "CA-%04lld", static_cast<long long>(cnt));
                std::string shiftCode = codeBuf;

                int64_t newId = db.execute(R"(
                    INSERT INTO pos_shifts (shift_code, user_id, user_name, opened_at, opening_cash, note, status)
                    VALUES (:sc, :uid, :uname, :oa, :oc, :nt, 'open')
                )", {
                    {":sc", shiftCode}, {":uid", uId}, {":uname", uName},
                    {":oa", nowStr}, {":oc", openingCash}, {":nt", note}
                });

                db.execute(R"(
                    INSERT INTO audit_logs (action_code, action_label, severity, order_id, order_code, table_code, amount_impact, reason, user_id, user_name, user_role, details, created_at)
                    VALUES ('OPEN_SHIFT', :albl, 'INFO', 0, :sc, 'QUẦY THU NGÂN', :oc, :nt, :uid, :uname, :urole, :dtl, :cat)
                )", {
                    {":albl", "Mở ca làm việc " + shiftCode},
                    {":sc", shiftCode},
                    {":oc", openingCash},
                    {":nt", note},
                    {":uid", uId}, {":uname", uName}, {":urole", uRole},
                    {":dtl", "Tiền mặt đầu ca: " + std::to_string(static_cast<int64_t>(openingCash)) + "đ"},
                    {":cat", nowStr}
                });

                sendJson(res, {
                    {"success", true},
                    {"message", "Đã mở ca làm việc " + shiftCode + " thành công!"},
                    {"shift_id", newId},
                    {"shift_code", shiftCode}
                });
                return;
            }

            // Lập Phiếu Thu / Phiếu Chi nhanh tại quầy trong ca
            if (action == "add_cash_tx") {
                auto userOpt = AuthService::instance().authenticate(req);
                int64_t uId = userOpt ? userOpt->id : 2;
                std::string uName = userOpt ? userOpt->fullname : "Thu ngân";
                std::string uRole = userOpt ? userOpt->role : "cashier";

                auto shift = db.queryRow("SELECT id, shift_code FROM pos_shifts WHERE status = 'open' ORDER BY id DESC LIMIT 1");
                if (shift.is_null()) {
                    sendJson(res, {{"success", false}, {"message", "Vui lòng Mở Ca làm việc trước khi lập Phiếu Thu / Chi tại quầy!"}}, 400);
                    return;
                }

                int64_t shiftId = getInt(shift, "id", 0);
                std::string shiftCode = getString(shift, "shift_code", "");
                std::string transType = getString(body, "trans_type", "out");
                if (transType != "in") transType = "out";
                std::string category = getString(body, "category", transType == "out" ? "Chi mua nguyên liệu / đá tại quầy" : "Thu tiền lẻ bổ sung");
                double amount = getDouble(body, "amount", 0.0);
                std::string reason = getString(body, "reason", "");

                if (amount <= 0 || reason.empty()) {
                    sendJson(res, {{"success", false}, {"message", "Vui lòng nhập số tiền (> 0) và lý do Thu/Chi rõ ràng!"}}, 400);
                    return;
                }

                std::string nowStr = getCurrentTimestamp();
                ensureHrPayrollSchema(db);
                db.beginTransaction();
                db.execute(R"(
                    INSERT INTO cash_transactions (shift_id, trans_type, category, amount, reason, user_id, user_name, created_at)
                    VALUES (:sid, :tt, :cat, :amt, :rsn, :uid, :uname, :dt)
                )", {
                    {":sid", shiftId}, {":tt", transType}, {":cat", category},
                    {":amt", amount}, {":rsn", reason}, {":uid", uId}, {":uname", uName}, {":dt", nowStr}
                });

                // Nếu là Phiếu Chi tại quầy (out), đồng bộ bảng Sổ quỹ với source='pos_cash_tx' để P&L/Cashflow không trừ trùng
                if (transType == "out") {
                    db.execute(R"(
                        INSERT INTO finance_expenses (expense_date, category, description, supplier, amount, vat_amount, source, created_by, created_at)
                        VALUES (:d, :c, :n, :s, :a, 0, 'pos_cash_tx', :u, :dt)
                    )", {
                        {":d", getCurrentDate()},
                        {":c", category},
                        {":n", "[" + shiftCode + "] " + reason},
                        {":s", uName},
                        {":a", amount},
                        {":u", uName},
                        {":dt", nowStr}
                    });
                }

                db.execute(R"(
                    INSERT INTO audit_logs (action_code, action_label, severity, order_id, order_code, table_code, amount_impact, reason, user_id, user_name, user_role, details, created_at)
                    VALUES (:ac, :albl, :sev, 0, :sc, 'KÉT TIỀN QUẦY', :amt, :rsn, :uid, :uname, :urole, :dtl, :cat)
                )", {
                    {":ac", transType == "out" ? "CASH_OUT_DROP" : "CASH_IN_DROP"},
                    {":albl", (transType == "out" ? "Phiếu Chi tiền mặt tại quầy (" : "Phiếu Thu tiền mặt vào két (") + shiftCode + ")"},
                    {":sev", (transType == "out" && amount >= 200000.0) ? "WARN" : "INFO"},
                    {":sc", shiftCode},
                    {":amt", amount},
                    {":rsn", reason},
                    {":uid", uId}, {":uname", uName}, {":urole", uRole},
                    {":dtl", category + " - Số tiền: " + std::to_string(static_cast<int64_t>(amount)) + "đ"},
                    {":cat", nowStr}
                });
                db.commit();

                sendJson(res, {
                    {"success", true},
                    {"message", transType == "out" ? "Đã lập Phiếu Chi tiền mặt và đồng bộ Sổ quỹ Kế toán!" : "Đã lập Phiếu Thu bổ sung tiền mặt vào két!"}
                });
                return;
            }

            // Kết Ca & Đối soát Tiền mặt thực đếm (Blind Cash Handover)
            if (action == "close_shift") {
                auto userOpt = AuthService::instance().authenticate(req);
                int64_t uId = userOpt ? userOpt->id : 2;
                std::string uName = userOpt ? userOpt->fullname : "Thu ngân";
                std::string uRole = userOpt ? userOpt->role : "cashier";

                auto shift = db.queryRow("SELECT * FROM pos_shifts WHERE status = 'open' ORDER BY id DESC LIMIT 1");
                if (shift.is_null()) {
                    sendErrorCode(res, "POS_SHIFT_NOT_OPEN", "Không có ca làm việc nào đang mở để kết ca!", json::object(), 400);
                    return;
                }

                int64_t shiftId = getInt(shift, "id", 0);
                std::string shiftCode = getString(shift, "shift_code", "");
                std::string openedAt = getString(shift, "opened_at", "2000-01-01 00:00:00");
                double openingCash = getDouble(shift, "opening_cash", 0.0);

                int64_t unsettledCnt = 0;
                try {
                    unsettledCnt = db.queryScalar("SELECT COUNT(*) FROM orders WHERE COALESCE(settlement_status, 'settled') IN ('refund_due', 'extra_due')").get<int64_t>();
                } catch (...) {}
                if (unsettledCnt > 0) {
                    bool forceClose = (getInt(body, "force_close", 0) != 0) || (body.contains("force_close") && body["force_close"].is_boolean() && body["force_close"].get<bool>());
                    bool allowForce = forceClose && userOpt.has_value() && (userOpt->role == "admin" || userOpt->is_super_admin);
                    if (forceClose && !allowForce) {
                        json mgr;
                        allowForce = Dot6Handlers::verifyManagerPin(db, BodyParser::getParam(req, body, "manager_pin", ""), mgr);
                    }
                    if (!allowForce) {
                        sendErrorCode(res, "SHIFT_UNSETTLED_ORDERS",
                            "Còn " + std::to_string(unsettledCnt) + " đơn hàng chờ hoàn tiền / thu thêm chưa tất toán! Vui lòng xử lý hoặc dùng PIN Admin để ép kết ca.",
                            {{"unsettled_count", unsettledCnt}}, 400);
                        return;
                    }
                }

                double cashSales = db.queryScalar(
                    "SELECT COALESCE(SUM(total_amount), 0) FROM orders WHERE status = 'completed' AND COALESCE(NULLIF(payment_method, ''), 'cash') = 'cash' AND COALESCE(NULLIF(paid_at, ''), created_at) >= :oa",
                    {{":oa", openedAt}}
                ).get<double>();
                try {
                    cashSales += db.queryScalar(
                        "SELECT COALESCE(SUM(pt.amount), 0) FROM payment_transactions pt JOIN orders o ON pt.order_id = o.id "
                        "WHERE o.status = 'completed' AND o.payment_method = 'split' AND pt.tx_type = 'pay' AND pt.method = 'cash' "
                        "AND COALESCE(NULLIF(o.paid_at, ''), o.created_at) >= :oa",
                        {{":oa", openedAt}}
                    ).get<double>();
                } catch (...) {}
                double bankingSales = db.queryScalar(
                    "SELECT COALESCE(SUM(total_amount), 0) FROM orders WHERE status = 'completed' AND payment_method IN ('banking', 'transfer', 'qr') AND COALESCE(NULLIF(paid_at, ''), created_at) >= :oa",
                    {{":oa", openedAt}}
                ).get<double>();
                double cardSales = db.queryScalar(
                    "SELECT COALESCE(SUM(total_amount), 0) FROM orders WHERE status = 'completed' AND payment_method = 'card' AND COALESCE(NULLIF(paid_at, ''), created_at) >= :oa",
                    {{":oa", openedAt}}
                ).get<double>();

                int64_t openOrdersCnt = 0;
                try {
                    openOrdersCnt = db.queryScalar("SELECT COUNT(*) FROM orders WHERE status NOT IN ('completed', 'cancelled')").get<int64_t>();
                } catch (...) {}
                if (openOrdersCnt > 0) {
                    bool forceClose = (getInt(body, "force_close", 0) != 0) || (body.contains("force_close") && body["force_close"].is_boolean() && body["force_close"].get<bool>());
                    bool allowForce = forceClose && userOpt.has_value() && (userOpt->role == "admin" || userOpt->is_super_admin);
                    if (forceClose && !allowForce) {
                        json mgr;
                        allowForce = Dot6Handlers::verifyManagerPin(db, BodyParser::getParam(req, body, "manager_pin", ""), mgr);
                    }
                    if (!allowForce) {
                        sendErrorCode(res, "SHIFT_OPEN_ORDERS",
                            "Còn " + std::to_string(openOrdersCnt) + " đơn hàng đang mở chưa thanh toán/hoàn tất! Vui lòng thu hết đơn hoặc dùng PIN Quản lý để ép kết ca.",
                            {{"open_orders_count", openOrdersCnt}}, 400);
                        return;
                    }
                }

                double cashIn = db.queryScalar(
                    "SELECT COALESCE(SUM(amount), 0) FROM cash_transactions WHERE shift_id = :sid AND trans_type = 'in'",
                    {{":sid", shiftId}}
                ).get<double>();
                double cashOut = db.queryScalar(
                    "SELECT COALESCE(SUM(amount), 0) FROM cash_transactions WHERE shift_id = :sid AND trans_type = 'out'",
                    {{":sid", shiftId}}
                ).get<double>();

                double expectedCash = openingCash + cashSales + cashIn - cashOut;
                double actualCash = getDouble(body, "actual_cash", expectedCash);
                std::string closeNote = getString(body, "note", "Bàn giao cuối ca");
                double discrepancy = actualCash - expectedCash;
                std::string nowStr = getCurrentTimestamp();

                db.beginTransaction();
                db.execute(R"(
                    UPDATE pos_shifts SET
                        closed_at = :ca, cash_sales = :cs, banking_sales = :bs, card_sales = :cds,
                        cash_in = :ci, cash_out = :co, expected_cash = :ec, actual_cash = :ac,
                        discrepancy = :diff, note = COALESCE(note, '') || ' | Kết ca: ' || :nt,
                        status = 'closed'
                    WHERE id = :id
                )", {
                    {":ca", nowStr}, {":cs", cashSales}, {":bs", bankingSales}, {":cds", cardSales},
                    {":ci", cashIn}, {":co", cashOut}, {":ec", expectedCash}, {":ac", actualCash},
                    {":diff", discrepancy}, {":nt", closeNote}, {":id", shiftId}
                });

                std::string sev = "INFO";
                if (std::abs(discrepancy) >= 50000.0) sev = "CRITICAL";
                else if (std::abs(discrepancy) >= 1000.0) sev = "WARN";

                std::string diffLabel = (discrepancy == 0) ? "Khớp 100%" : (discrepancy < 0 ? ("Thiếu hụt " + std::to_string(static_cast<int64_t>(std::abs(discrepancy))) + "đ") : ("Dư " + std::to_string(static_cast<int64_t>(discrepancy)) + "đ"));

                db.execute(R"(
                    INSERT INTO audit_logs (action_code, action_label, severity, order_id, order_code, table_code, amount_impact, reason, user_id, user_name, user_role, details, created_at)
                    VALUES (:acode, :albl, :sev, 0, :sc, 'BÀN GIAO CA', :amt, :rsn, :uid, :uname, :urole, :dtl, :cat)
                )", {
                    {":acode", std::abs(discrepancy) >= 1000.0 ? "SHIFT_DISCREPANCY" : "CLOSE_SHIFT"},
                    {":albl", "Kết ca " + shiftCode + " (" + diffLabel + ")"},
                    {":sev", sev},
                    {":sc", shiftCode},
                    {":amt", std::abs(discrepancy)},
                    {":rsn", closeNote},
                    {":uid", uId}, {":uname", uName}, {":urole", uRole},
                    {":dtl", "Lý thuyết: " + std::to_string(static_cast<int64_t>(expectedCash)) + "đ | Thực đếm: " + std::to_string(static_cast<int64_t>(actualCash)) + "đ"},
                    {":cat", nowStr}
                });
                try {
                    db.execute("INSERT INTO app_notifications (type, order_id, table_code, title, message, is_read_waiter, is_read_cashier, is_read_admin, created_at) VALUES ('ADMIN_SHIFT_CLOSED', 0, :tc, :t, :m, 1, 1, 0, :ca)",
                               {{":tc", shiftCode}, {":t", "Báo cáo Kết Ca " + shiftCode + " (" + diffLabel + ")"}, {":m", "Thu ngân: " + uName + " | Lý thuyết: " + std::to_string(static_cast<int64_t>(expectedCash)) + "đ | Thực đếm: " + std::to_string(static_cast<int64_t>(actualCash)) + "đ | Đơn mở: " + std::to_string(openOrdersCnt)}, {":ca", nowStr}});
                } catch (...) {}
                db.commit();

                bool checkedOutAtt = false;
                if (body.value("also_checkout_attendance", false) && userOpt.has_value()) {
                    json openAtts = db.query("SELECT id FROM attendances WHERE user_id = :uid AND status = 'working'", {{":uid", userOpt->id}});
                    for (const auto& ar : openAtts) {
                        closeStaffAttendance(db, ar.value("id", int64_t(0)), nowStr, "Check-out cùng lúc kết ca POS");
                        checkedOutAtt = true;
                    }
                    if (checkedOutAtt) {
                        db.execute("UPDATE users SET is_online = 0 WHERE id = :id", {{":id", userOpt->id}});
                    }
                }

                sendJson(res, {
                    {"success", true},
                    {"message", "Đã kết ca " + shiftCode + " thành công! Đối soát két: " + diffLabel},
                    {"expected_cash", expectedCash},
                    {"actual_cash", actualCash},
                    {"discrepancy", discrepancy},
                    {"open_orders_count", openOrdersCnt},
                    {"checked_out_attendance", checkedOutAtt}
                });
                return;
            }
        }

        sendError(res, "Invalid finance request", 400);
    } catch (const std::exception& e) {
        sendJson(res, {{"success", false}, {"message", std::string("Lỗi sổ quỹ: ") + e.what()}}, 500);
    }
}

// ==========================================
// 8. SETTINGS HANDLER (Bước 4.1 & Server LAN Network Detection)
// ==========================================

} // namespace SaleApp::Backend
