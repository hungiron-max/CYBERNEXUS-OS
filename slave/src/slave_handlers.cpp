#include "handlers.hpp"
#include "slave_handler_ctx.hpp"
#include "slave_dot6_handlers.hpp"
#include "slave_mobile_staff.hpp"
#include "slave_tunnel.h"
#include "slave_net_info.h"
#include "slave_updater.h"
#include "db.hpp"
#include "auth.hpp"
#include "body_parser.hpp"
#include "license.hpp"
#include "pos_bcrypt.h"
#include "ConfigManager.hpp"
#include "PluginManager.hpp"
#include "gemini_client.hpp"
#include "pin_vault.hpp"
#include "rate_limiter.hpp"
#include "upload_guard.hpp"
#include "printer_bridge.hpp"
#include "hikvision_isapi.hpp"
#include "vietqr_emvco.hpp"
#include <iostream>
#include <sstream>
#include <iomanip>
#include <ctime>
#include <fstream>
#include <filesystem>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#ifdef _WIN32
#include <iphlpapi.h>
#include <winhttp.h>
#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "winhttp.lib")
#endif

namespace SaleApp::Backend {
using namespace SaleApp::Backend::Detail;

std::string Detail::formatQty1(double v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.1f", v);
    return std::string(buf);
}

void ApiHandlers::sendJson(httplib::Response& res, const json& data, int statusCode) {
    res.status = statusCode;
    res.set_header("Cache-Control", "no-store, no-cache, must-revalidate, max-age=0");
    res.set_header("Pragma", "no-cache");
    res.set_header("Expires", "0");
    res.set_content(data.dump(), "application/json; charset=utf-8");
}

std::string ApiHandlers::inferErrorCode(const std::string& message) {
    if (message.find("Chủ quán (Admin)") != std::string::npos) return "ADMIN_REQUIRED";
    if (message.find("lý do") != std::string::npos) return "ATTENDANCE_REASON_REQUIRED";
    if (message.find("khóa sổ") != std::string::npos || message.find("đã xác nhận chi trả") != std::string::npos) return "PAYROLL_CYCLE_LOCKED";
    if (message.find("Giờ ra (Check-out) phải sau") != std::string::npos) return "ATTENDANCE_INVALID_TIME";
    if (message.find("Chưa có ca làm việc") != std::string::npos || message.find("Không có ca làm việc nào đang mở") != std::string::npos) return "POS_SHIFT_NOT_OPEN";
    if (message.find("một ca làm việc đang mở") != std::string::npos) return "POS_SHIFT_ALREADY_OPEN";
    if (message.find("Giỏ hàng") != std::string::npos || message.find("chưa có sản phẩm") != std::string::npos) return "POS_ORDER_EMPTY";
    if (message.find("Không tìm thấy đơn hàng") != std::string::npos) return "ORDER_NOT_FOUND";
    if (message.find("Không tìm thấy bàn") != std::string::npos || message.find("Bàn đã chọn không tồn tại") != std::string::npos) return "POS_TABLE_NOT_FOUND";
    if (message.find("mức lương") != std::string::npos) return "HR_INVALID_RATE";
    if (message.find("tồn kho") != std::string::npos) return "INVENTORY_INSUFFICIENT";
    if (message.find("Chưa đăng nhập") != std::string::npos) return "AUTH_REQUIRED";
    return "API_ERROR";
}

void ApiHandlers::sendErrorCode(httplib::Response& res, const std::string& code, const std::string& message, const json& params, int statusCode) {
    json err = {
        {"success", false},
        {"code", code.empty() ? inferErrorCode(message) : code},
        {"params", params.is_object() ? params : json::object()},
        {"message", message}
    };
    sendJson(res, err, statusCode);
}

void ApiHandlers::sendError(httplib::Response& res, const std::string& message, int statusCode) {
    sendErrorCode(res, inferErrorCode(message), message, json::object(), statusCode);
}

bool Detail::requireModule(httplib::Response& res, const std::string& modCode, const std::string& label) {
    if (LicenseService::instance().isModuleEnabled(modCode)) return true;
    ApiHandlers::sendJson(res, {
        {"success", false},
        {"locked", true},
        {"code", "MODULE_LOCKED"},
        {"params", {{"module", label}, {"module_code", modCode}}},
        {"module_code", modCode},
        {"message", "Module [" + label + "] chưa được cấp phép hoặc đã bị Master tắt/khóa!"}
    }, 403);
    return false;
}

json ApiHandlers::parseBody(const httplib::Request& req) {
    return BodyParser::parseBody(req);
}

std::string Detail::resolveGeminiApiKey(Database& db, const std::string& passedKey) {
    if (!passedKey.empty() && passedKey.find("•••") == std::string::npos && passedKey.find("***") == std::string::npos) {
        return passedKey;
    }
    auto row = db.queryRow("SELECT setting_value FROM store_settings WHERE setting_key = 'gemini_api_key'");
    if (!row.is_null()) {
        return row.value("setting_value", "");
    }
    return "";
}

static std::string resolveRawLicenseKey() {
    try {
        auto row = Database::instance().queryRow("SELECT license_key FROM local_license_cache WHERE id = 1");
        if (!row.is_null() && row.contains("license_key") && row["license_key"].is_string()) {
            std::string k = row["license_key"].get<std::string>();
            if (!k.empty()) return k;
        }
    } catch (...) {}
    json licInfo = LicenseService::instance().getLicenseStatus();
    return licInfo.value("license_key", "");
}

bool Detail::callMasterAiProxy(const json& payload, json& respJsonOut, std::string& errOut, bool* outMasterUnreachable) {
    if (outMasterUnreachable) *outMasterUnreachable = false;
    auto trimSlash = [](std::string u) {
        while (!u.empty() && u.back() == '/') u.pop_back();
        return u;
    };
    std::string primaryUrl = trimSlash(SaleApp::Config::AppConfig::instance().getMasterServerUrl());
    if (primaryUrl.empty()) primaryUrl = "http://127.0.0.1:8500";
    std::string fbUrl = trimSlash(SaleApp::Config::AppConfig::instance().getMasterFallbackUrl());

    std::vector<std::string> targets = {primaryUrl};
    if (!fbUrl.empty() && fbUrl != primaryUrl) targets.push_back(fbUrl);

    json reqJson = payload;
    reqJson["license_key"] = resolveRawLicenseKey();
    reqJson["machine_id"] = LicenseService::instance().getMachineId();
    const std::string reqBody = reqJson.dump();

    std::vector<std::string> connErrors;
    for (const auto& mUrl : targets) {
        int st = 0;
        std::string rawResp, connErr;
        if (!SaleApp::AI::winHttpUrlPostJson(mUrl + "/api/ai/proxy", reqBody, st, rawResp, connErr)) {
            connErrors.push_back(mUrl + ": " + connErr);
            continue;
        }
        try {
            respJsonOut = json::parse(rawResp);
        } catch (...) {
            errOut = "Phản hồi không hợp lệ từ Master AI Proxy (HTTP " + std::to_string(st) + ")";
            return false;
        }
        if (st < 200 || st >= 300 || !respJsonOut.value("success", false)) {
            errOut = respJsonOut.value("message", "Master AI Proxy từ chối yêu cầu (HTTP " + std::to_string(st) + ")");
            return false;
        }
        return true;
    }

    if (outMasterUnreachable) *outMasterUnreachable = true;
    errOut = "Không thể kết nối tới Master AI Proxy (";
    for (size_t i = 0; i < connErrors.size(); ++i) {
        if (i > 0) errOut += " | ";
        errOut += connErrors[i];
    }
    errOut += ")";
    return false;
}

static bool fetchMasterAiQuota(json& quotaOut) {
    std::string masterUrl = SaleApp::Config::AppConfig::instance().getMasterServerUrl();
    if (masterUrl.empty()) masterUrl = "http://127.0.0.1:8500";
    while (!masterUrl.empty() && masterUrl.back() == '/') masterUrl.pop_back();
    std::string licKey = resolveRawLicenseKey();
    if (licKey.empty()) return false;
    json reqJson = {
        {"license_key", licKey},
        {"machine_id", LicenseService::instance().getMachineId()}
    };
    int st = 0;
    std::string rawResp, errOut;
    if (!SaleApp::AI::winHttpUrlPostJson(masterUrl + "/api/ai/quota", reqJson.dump(), st, rawResp, errOut)) {
        return false;
    }
    try {
        json j = json::parse(rawResp);
        if (st >= 200 && st < 300 && j.value("success", false)) {
            quotaOut = j;
            return true;
        }
    } catch (...) {}
    return false;
}

std::string Detail::getCurrentTimestamp() {
    std::time_t now = std::time(nullptr);
    char buf[64];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", std::localtime(&now));
    return std::string(buf);
}

std::string Detail::getCurrentDate() {
    std::time_t now = std::time(nullptr);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d", std::localtime(&now));
    return std::string(buf);
}

void Detail::ensureOrderWorkflowSchema(Database& db) {
    Dot6Handlers::ensureDot6Schema(db);
    static bool migrated = false;
    if (migrated) return;
    migrated = true;

    auto addMissingCols = [&](const std::string& table, const std::vector<std::pair<std::string, std::string>>& cols) {
        std::vector<std::string> existing;
        try {
            json info = db.query("PRAGMA table_info(" + table + ")");
            for (const auto& c : info) {
                existing.push_back(c.value("name", ""));
            }
        } catch (...) {}
        for (const auto& kv : cols) {
            if (std::find(existing.begin(), existing.end(), kv.first) == existing.end()) {
                try { db.execute("ALTER TABLE " + table + " ADD COLUMN " + kv.first + " " + kv.second); } catch (...) {}
            }
        }
    };

    addMissingCols("orders", {
        {"order_type", "TEXT DEFAULT 'pos'"},
        {"paid_amount", "REAL DEFAULT 0"},
        {"settlement_status", "TEXT DEFAULT 'settled'"},
        {"payment_verified_by", "TEXT DEFAULT ''"},
        {"bank_ref", "TEXT DEFAULT ''"},
        {"cancel_request_reason", "TEXT DEFAULT ''"},
        {"cancel_requested_by", "TEXT DEFAULT ''"},
        {"cancel_requested_at", "TEXT DEFAULT ''"},
        {"kitchen_sent_at", "TEXT DEFAULT ''"},
        {"rush_count", "INTEGER DEFAULT 0"},
        {"last_rushed_at", "TEXT DEFAULT ''"},
        {"last_rushed_by", "TEXT DEFAULT ''"},
        {"remind_count", "INTEGER DEFAULT 0"},
        {"last_reminded_at", "TEXT DEFAULT ''"},
        {"customer_rating", "INTEGER DEFAULT 0"},
        {"customer_review_note", "TEXT DEFAULT ''"},
        {"customer_reviewed_at", "TEXT DEFAULT ''"}
    });

    addMissingCols("order_items", {
        {"cancel_status", "TEXT DEFAULT 'none'"},
        {"cancel_reason", "TEXT DEFAULT ''"},
        {"cancel_requested_by", "TEXT DEFAULT ''"},
        {"cancel_requested_at", "TEXT DEFAULT ''"},
        {"cancel_resolved_by", "TEXT DEFAULT ''"},
        {"cancel_resolved_at", "TEXT DEFAULT ''"}
    });

    db.execute(R"(
        CREATE TABLE IF NOT EXISTS payment_transactions (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            order_id INTEGER NOT NULL,
            order_code TEXT DEFAULT '',
            tx_type TEXT DEFAULT 'pay',
            method TEXT DEFAULT 'cash',
            amount REAL DEFAULT 0,
            bank_ref TEXT DEFAULT '',
            verified_by TEXT DEFAULT '',
            note TEXT DEFAULT '',
            created_at TEXT DEFAULT (datetime('now', 'localtime'))
        )
    )");

    db.execute(R"(
        CREATE TABLE IF NOT EXISTS order_alerts (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            order_id INTEGER DEFAULT 0,
            order_code TEXT DEFAULT '',
            table_id INTEGER DEFAULT 0,
            table_code TEXT DEFAULT '',
            alert_type TEXT DEFAULT 'info',
            title TEXT DEFAULT '',
            message TEXT DEFAULT '',
            target_role TEXT DEFAULT 'all',
            is_ack INTEGER DEFAULT 0,
            ack_by TEXT DEFAULT '',
            ack_at TEXT DEFAULT '',
            created_at TEXT DEFAULT (datetime('now', 'localtime'))
        )
    )");

    db.execute(R"(
        CREATE TABLE IF NOT EXISTS sla_time_slots (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            name TEXT NOT NULL,
            slot_type TEXT DEFAULT 'peak',
            start_time TEXT NOT NULL,
            end_time TEXT NOT NULL,
            kitchen_sla_minutes INTEGER DEFAULT 15,
            waiter_sla_minutes INTEGER DEFAULT 5,
            is_active INTEGER DEFAULT 1,
            created_at TEXT DEFAULT (datetime('now', 'localtime'))
        )
    )");
    try {
        auto cntSlot = db.queryScalar("SELECT COUNT(*) FROM sla_time_slots");
        if (cntSlot.is_number() && cntSlot.get<int64_t>() == 0) {
            db.execute("INSERT INTO sla_time_slots (name, slot_type, start_time, end_time, kitchen_sla_minutes, waiter_sla_minutes, is_active) VALUES ('Cao điểm Sáng', 'peak', '07:00', '09:30', 15, 5, 1)");
            db.execute("INSERT INTO sla_time_slots (name, slot_type, start_time, end_time, kitchen_sla_minutes, waiter_sla_minutes, is_active) VALUES ('Cao điểm Trưa', 'peak', '11:00', '13:30', 15, 5, 1)");
            db.execute("INSERT INTO sla_time_slots (name, slot_type, start_time, end_time, kitchen_sla_minutes, waiter_sla_minutes, is_active) VALUES ('Cao điểm Tối', 'peak', '18:00', '21:00', 15, 5, 1)");
        }
    } catch (...) {}

    db.execute(R"(
        CREATE TABLE IF NOT EXISTS kpi_sla_settings (
            id INTEGER PRIMARY KEY CHECK (id = 1),
            default_kitchen_sla INTEGER DEFAULT 10,
            default_waiter_sla INTEGER DEFAULT 3,
            kpi_base_score INTEGER DEFAULT 100,
            kpi_kitchen_ontime_pts INTEGER DEFAULT 2,
            kpi_kitchen_rush_penalty INTEGER DEFAULT 5,
            kpi_waiter_ontime_pts INTEGER DEFAULT 2,
            kpi_waiter_remind_penalty INTEGER DEFAULT 3,
            kpi_star_5_pts INTEGER DEFAULT 5,
            kpi_star_4_pts INTEGER DEFAULT 2,
            kpi_star_3_pts INTEGER DEFAULT 0,
            kpi_star_2_pts INTEGER DEFAULT -3,
            kpi_star_1_pts INTEGER DEFAULT -5,
            updated_at TEXT DEFAULT (datetime('now', 'localtime'))
        )
    )");
    try { db.execute("INSERT OR IGNORE INTO kpi_sla_settings (id) VALUES (1)"); } catch (...) {}

    db.execute(R"(
        CREATE TABLE IF NOT EXISTS kpi_logs (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            user_id INTEGER DEFAULT 0,
            user_name TEXT DEFAULT '',
            role_type TEXT DEFAULT 'waiter',
            order_id INTEGER DEFAULT 0,
            order_code TEXT DEFAULT '',
            table_code TEXT DEFAULT '',
            event_type TEXT DEFAULT '',
            points_delta INTEGER DEFAULT 0,
            note TEXT DEFAULT '',
            created_at TEXT DEFAULT (datetime('now', 'localtime'))
        )
    )");

    db.execute(R"(
        CREATE TABLE IF NOT EXISTS order_reviews (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            order_id INTEGER UNIQUE NOT NULL,
            order_code TEXT DEFAULT '',
            table_code TEXT DEFAULT '',
            rating INTEGER NOT NULL,
            comment TEXT DEFAULT '',
            created_at TEXT DEFAULT (datetime('now', 'localtime'))
        )
    )");

    // Backfill paid_amount for legacy paid orders & ensure jukebox_qr_token column exists
    try {
        db.execute("UPDATE orders SET paid_amount = total_amount WHERE payment_status = 'paid' AND COALESCE(paid_amount, 0) = 0 AND total_amount > 0");
        if (db.queryRow("SELECT 1 FROM pragma_table_info('orders') WHERE name='jukebox_qr_token' LIMIT 1").is_null()) {
            db.execute("ALTER TABLE orders ADD COLUMN jukebox_qr_token TEXT DEFAULT ''");
        }
    } catch (...) {}
}

std::string Detail::ensureOrderJukeboxQrToken(Database& db, int64_t orderId) {
    if (orderId <= 0) return "";
    try {
        auto row = db.queryRow("SELECT payment_status, COALESCE(jukebox_qr_token, '') AS qt FROM orders WHERE id = :id LIMIT 1", {{":id", orderId}});
        if (row.is_null()) return "";
        if (row.value("payment_status", "") != "paid") return "";
        std::string qt = row.value("qt", "");
        if (!qt.empty()) return qt;
        std::random_device rd;
        std::mt19937_64 gen(rd());
        static constexpr char kHex[] = "0123456789abcdef";
        std::string tok = "jk_";
        for (int i = 0; i < 16; ++i) tok.push_back(kHex[gen() & 0xF]);
        db.execute("UPDATE orders SET jukebox_qr_token = :qt WHERE id = :id", {{":qt", tok}, {":id", orderId}});
        return tok;
    } catch (...) {
        return "";
    }
}

ActiveSlaConfig Detail::getActiveSlaConfig(Database& db) {
    ensureOrderWorkflowSchema(db);
    ActiveSlaConfig cfg;
    auto sRow = db.queryRow("SELECT * FROM kpi_sla_settings WHERE id = 1");
    if (!sRow.is_null()) {
        cfg.settings = sRow;
        cfg.kitchenSla = std::max(1, sRow.value("default_kitchen_sla", 10));
        cfg.waiterSla = std::max(1, sRow.value("default_waiter_sla", 3));
    } else {
        cfg.settings = json::object();
    }
    std::string nowTs = getCurrentTimestamp();
    std::string hhmm = (nowTs.size() >= 16) ? nowTs.substr(11, 5) : "00:00";
    try {
        auto slots = db.query("SELECT * FROM sla_time_slots WHERE is_active = 1 ORDER BY id ASC");
        for (const auto& sl : slots) {
            std::string st = sl.value("start_time", "");
            std::string en = sl.value("end_time", "");
            if (st.size() == 5 && en.size() == 5) {
                bool inRange = (st <= en) ? (hhmm >= st && hhmm <= en) : (hhmm >= st || hhmm <= en);
                if (inRange) {
                    cfg.kitchenSla = std::max(1, sl.value("kitchen_sla_minutes", cfg.kitchenSla));
                    cfg.waiterSla = std::max(1, sl.value("waiter_sla_minutes", cfg.waiterSla));
                    cfg.label = sl.value("name", "Cao điểm");
                    cfg.isPeak = (sl.value("slot_type", "peak") == "peak");
                    break;
                }
            }
        }
    } catch (...) {}
    return cfg;
}

void Detail::recordKpiEvent(
    Database& db, int64_t userId, const std::string& userName, const std::string& roleType,
    int64_t orderId, const std::string& orderCode, const std::string& tableCode,
    const std::string& eventType, int pointsDelta, const std::string& note
) {
    try {
        db.execute(R"(
            INSERT INTO kpi_logs (user_id, user_name, role_type, order_id, order_code, table_code, event_type, points_delta, note, created_at)
            VALUES (:uid, :uname, :rtype, :oid, :ocode, :tcode, :etype, :pts, :note, :cat)
        )", {
            {":uid", userId}, {":uname", userName}, {":rtype", roleType},
            {":oid", orderId}, {":ocode", orderCode}, {":tcode", tableCode},
            {":etype", eventType}, {":pts", pointsDelta}, {":note", note},
            {":cat", getCurrentTimestamp()}
        });
    } catch (...) {}
}

int Detail::computeElapsedMinutesSql(Database& db, int64_t orderId, const std::string& colExpr) {
    try {
        auto r = db.queryScalar(
            "SELECT MAX(0, CAST((strftime('%s', 'now', 'localtime') - strftime('%s', " + colExpr + ")) / 60 AS INTEGER)) FROM orders WHERE id = :id",
            {{":id", orderId}}
        );
        if (r.is_number()) return r.get<int>();
    } catch (...) {}
    return 0;
}

void Detail::ensurePromotionSchema(Database& db) {
    static bool promoMigrated = false;
    if (promoMigrated) return;
    promoMigrated = true;

    db.execute(R"(
        CREATE TABLE IF NOT EXISTS promotions (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            code TEXT UNIQUE NOT NULL,
            name TEXT NOT NULL,
            promo_mode TEXT DEFAULT 'voucher',
            discount_type TEXT DEFAULT 'percent',
            discount_value REAL DEFAULT 0,
            max_discount_amount REAL DEFAULT 0,
            min_order_amount REAL DEFAULT 0,
            start_date TEXT DEFAULT '',
            end_date TEXT DEFAULT '',
            start_time TEXT DEFAULT '',
            end_time TEXT DEFAULT '',
            usage_limit INTEGER DEFAULT 0,
            is_active INTEGER DEFAULT 1,
            created_at TEXT DEFAULT (datetime('now', 'localtime'))
        )
    )");
    auto orderCols = db.query("PRAGMA table_info(orders)");
    auto hasOrderCol = [&](const std::string& col) {
        for (const auto& c : orderCols) {
            if (c.value("name", "") == col) return true;
        }
        return false;
    };
    if (!hasOrderCol("promo_id")) try { db.execute("ALTER TABLE orders ADD COLUMN promo_id INTEGER DEFAULT 0"); } catch (...) {}
    if (!hasOrderCol("promo_code")) try { db.execute("ALTER TABLE orders ADD COLUMN promo_code TEXT DEFAULT ''"); } catch (...) {}
    if (!hasOrderCol("promo_name")) try { db.execute("ALTER TABLE orders ADD COLUMN promo_name TEXT DEFAULT ''"); } catch (...) {}
}

double Detail::computePromoDiscount(const json& promo, double subtotal) {
    if (subtotal <= 0) return 0.0;
    std::string dType = promo.contains("discount_type") && promo["discount_type"].is_string()
        ? promo["discount_type"].get<std::string>() : "percent";
    double dVal = promo.contains("discount_value") && promo["discount_value"].is_number()
        ? promo["discount_value"].get<double>() : 0.0;
    double maxCap = promo.contains("max_discount_amount") && promo["max_discount_amount"].is_number()
        ? promo["max_discount_amount"].get<double>() : 0.0;
    double disc = 0.0;
    if (dType == "percent") {
        disc = std::round((subtotal * std::min(100.0, std::max(0.0, dVal))) / 100.0);
        if (maxCap > 0.0 && disc > maxCap) disc = maxCap;
    } else {
        disc = std::min(subtotal, std::max(0.0, dVal));
    }
    return std::min(subtotal, std::max(0.0, disc));
}

bool Detail::isPromoEligibleNow(Database& db, const json& promo, double subtotal, std::string& reasonOut) {
    if ((promo.contains("is_active") && promo["is_active"].is_number() ? promo["is_active"].get<int>() : 1) != 1) {
        reasonOut = "Chương trình khuyến mãi đang tạm tắt.";
        return false;
    }
    double minAmt = promo.contains("min_order_amount") && promo["min_order_amount"].is_number()
        ? promo["min_order_amount"].get<double>() : 0.0;
    if (subtotal + 0.5 < minAmt) {
        reasonOut = "Đơn chưa đạt tối thiểu " + std::to_string(static_cast<int64_t>(minAmt)) + "đ.";
        return false;
    }
    std::string nowTs = getCurrentTimestamp();
    std::string today = nowTs.substr(0, 10);
    std::string hhmm = (nowTs.size() >= 16) ? nowTs.substr(11, 5) : "00:00";

    std::string sDate = promo.contains("start_date") && promo["start_date"].is_string() ? promo["start_date"].get<std::string>() : "";
    std::string eDate = promo.contains("end_date") && promo["end_date"].is_string() ? promo["end_date"].get<std::string>() : "";
    if (!sDate.empty() && today < sDate) { reasonOut = "Chương trình chưa tới ngày bắt đầu."; return false; }
    if (!eDate.empty() && today > eDate) { reasonOut = "Chương trình đã hết hạn."; return false; }

    std::string sTime = promo.contains("start_time") && promo["start_time"].is_string() ? promo["start_time"].get<std::string>() : "";
    std::string eTime = promo.contains("end_time") && promo["end_time"].is_string() ? promo["end_time"].get<std::string>() : "";
    if (!sTime.empty() && hhmm < sTime) { reasonOut = "Chưa tới khung giờ vàng (" + sTime + " - " + eTime + ")."; return false; }
    if (!eTime.empty() && hhmm > eTime) { reasonOut = "Đã qua khung giờ vàng (" + sTime + " - " + eTime + ")."; return false; }

    int64_t limit = promo.contains("usage_limit") && promo["usage_limit"].is_number() ? promo["usage_limit"].get<int64_t>() : 0;
    if (limit > 0) {
        int64_t pid = promo.contains("id") && promo["id"].is_number() ? promo["id"].get<int64_t>() : 0;
        int64_t used = db.queryScalar("SELECT COUNT(*) FROM orders WHERE promo_id = :pid AND status != 'cancelled'", {{":pid", pid}}).get<int64_t>();
        if (used >= limit) {
            reasonOut = "Mã khuyến mãi đã hết lượt sử dụng (" + std::to_string(used) + "/" + std::to_string(limit) + ").";
            return false;
        }
    }
    return true;
}

void Detail::ensureInventoryRecipeSchema(Database& db) {
    static std::atomic<bool> s_recipeInit{false};
    if (s_recipeInit.load()) return;
    try {
        db.execute(R"(
            CREATE TABLE IF NOT EXISTS product_recipes (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                product_id INTEGER NOT NULL,
                material_id INTEGER NOT NULL,
                quantity_per_unit REAL NOT NULL DEFAULT 0,
                UNIQUE(product_id, material_id)
            )
        )");
        try { db.execute("ALTER TABLE orders ADD COLUMN stock_deducted INTEGER DEFAULT 0"); } catch (...) {}
        try { db.execute("ALTER TABLE order_items ADD COLUMN item_stock_deducted INTEGER DEFAULT 0"); } catch (...) {}
        db.execute(R"(
            CREATE TABLE IF NOT EXISTS material_batches (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                material_id INTEGER NOT NULL,
                batch_code TEXT DEFAULT '',
                expiry_date TEXT DEFAULT '',
                remaining_qty REAL DEFAULT 0,
                unit_cost REAL DEFAULT 0,
                created_at DATETIME DEFAULT CURRENT_TIMESTAMP
            )
        )");
        db.execute(R"(
            CREATE TABLE IF NOT EXISTS customers (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                phone TEXT UNIQUE NOT NULL,
                fullname TEXT DEFAULT '',
                total_orders INTEGER DEFAULT 0,
                total_spent REAL DEFAULT 0,
                points INTEGER DEFAULT 0,
                tier TEXT DEFAULT 'regular',
                last_order_at DATETIME,
                created_at DATETIME DEFAULT CURRENT_TIMESTAMP
            )
        )");
        try { db.execute("ALTER TABLE orders ADD COLUMN customer_phone TEXT DEFAULT ''"); } catch (...) {}
        try { db.execute("ALTER TABLE app_notifications ADD COLUMN is_read_admin INTEGER DEFAULT 0"); } catch (...) {}
        s_recipeInit.store(true);
    } catch (...) {}
}

void Detail::deductInventoryForOrder(Database& db, int64_t orderId) {
    if (orderId <= 0) return;
    ensureInventoryRecipeSchema(db);
    auto ord = db.queryRow("SELECT id, order_code, COALESCE(stock_deducted, 0) as stock_deducted FROM orders WHERE id = :id", {{":id", orderId}});
    if (ord.is_null()) return;

    auto rows = db.query(R"(
        SELECT pr.material_id, m.name as material_name, m.unit, COALESCE(m.cost_price, 0) as cost_price,
               SUM(oi.quantity * pr.quantity_per_unit) as deduct_qty
        FROM order_items oi
        JOIN product_recipes pr ON pr.product_id = oi.product_id
        JOIN materials m ON m.id = pr.material_id
        WHERE oi.order_id = :oid
          AND COALESCE(oi.item_stock_deducted, 0) = 0
          AND COALESCE(oi.cancel_status, 'none') NOT IN ('approved', 'out_of_stock')
          AND pr.quantity_per_unit > 0
        GROUP BY pr.material_id
    )", {{":oid", orderId}});

    std::string oCode = ord.value("order_code", std::to_string(orderId));
    for (const auto& r : rows) {
        int64_t matId = r.value("material_id", int64_t(0));
        double dQty = r.value("deduct_qty", 0.0);
        if (matId <= 0 || dQty <= 0.0) continue;
        std::string matName = r.value("material_name", "");
        std::string unit = r.value("unit", "kg");
        double unitPrice = r.value("cost_price", 0.0);
        db.execute("UPDATE materials SET quantity = MAX(0, COALESCE(quantity, 0) - :q) WHERE id = :id",
                   {{":q", dQty}, {":id", matId}});
        db.execute(R"(
            INSERT INTO material_transactions (material_id, material_name, trans_type, quantity, unit, unit_price, total_cost, note)
            VALUES (:id, :name, 'sale_deduct', :qty, :unit, :price, :cost, :note)
        )", {
            {":id", matId}, {":name", matName}, {":qty", dQty}, {":unit", unit},
            {":price", unitPrice}, {":cost", dQty * unitPrice},
            {":note", "Tự động trừ kho theo định lượng đơn #" + oCode}
        });
    }
    db.execute("UPDATE order_items SET item_stock_deducted = 1 WHERE order_id = :oid AND COALESCE(item_stock_deducted, 0) = 0 AND COALESCE(cancel_status, 'none') NOT IN ('approved', 'out_of_stock')",
               {{":oid", orderId}});
    db.execute("UPDATE orders SET stock_deducted = 1 WHERE id = :id", {{":id", orderId}});
    // UPG-ORD-01: Tự động cập nhật CRM Khách hàng & hạng VIP theo Số điện thoại
    try {
        auto oInfo = db.queryRow("SELECT COALESCE(customer_phone, '') as customer_phone, COALESCE(customer_name, '') as customer_name, total_amount FROM orders WHERE id = :id", {{":id", orderId}});
        if (!oInfo.is_null()) {
            std::string cPhone = oInfo.value("customer_phone", "");
            std::string cName = oInfo.value("customer_name", "");
            if (cPhone.empty()) {
                auto lp = cName.rfind('(');
                auto rp = cName.rfind(')');
                if (lp != std::string::npos && rp != std::string::npos && rp > lp + 7) {
                    std::string cand = cName.substr(lp + 1, rp - lp - 1);
                    if (std::all_of(cand.begin(), cand.end(), [](unsigned char ch){ return std::isdigit(ch) || ch == '+'; })) {
                        cPhone = cand;
                    }
                }
            }
            double oTot = oInfo.value("total_amount", 0.0);
            if (!cPhone.empty() && cPhone.size() >= 8) {
                db.execute(R"(
                    INSERT INTO customers (phone, fullname, total_orders, total_spent, points, tier, last_order_at)
                    VALUES (:p, :n, 1, :s, :pts, 'regular', CURRENT_TIMESTAMP)
                    ON CONFLICT(phone) DO UPDATE SET
                        fullname = CASE WHEN excluded.fullname != '' THEN excluded.fullname ELSE customers.fullname END,
                        total_orders = customers.total_orders + 1,
                        total_spent = customers.total_spent + excluded.total_spent,
                        points = customers.points + excluded.points,
                        last_order_at = CURRENT_TIMESTAMP
                )", {{":p", cPhone}, {":n", cName}, {":s", oTot}, {":pts", static_cast<int64_t>(oTot / 10000.0)}});
                db.execute(R"(
                    UPDATE customers SET tier = CASE
                        WHEN total_spent >= 2000000 THEN 'vip'
                        WHEN total_spent >= 1000000 THEN 'gold'
                        WHEN total_spent >= 500000 THEN 'silver'
                        ELSE 'regular'
                    END WHERE phone = :p
                )", {{":p", cPhone}});
            }
        }
    } catch (...) {}
}

void Detail::restoreInventoryForItem(Database& db, int64_t orderId, int64_t itemId, const std::string& reason) {
    if (orderId <= 0 || itemId <= 0) return;
    ensureInventoryRecipeSchema(db);
    auto itRow = db.queryRow("SELECT id, COALESCE(item_stock_deducted, 0) as item_stock_deducted, COALESCE(item_status, '') as item_status FROM order_items WHERE id = :iid AND order_id = :oid",
                             {{":iid", itemId}, {":oid", orderId}});
    if (itRow.is_null() || itRow.value("item_stock_deducted", int64_t(0)) == 0) return;
    std::string itSt = itRow.value("item_status", "");
    bool alreadyPrepared = (itSt == "preparing" || itSt == "ready" || itSt == "served");
    auto ord = db.queryRow("SELECT order_code FROM orders WHERE id = :id", {{":id", orderId}});
    std::string oCode = ord.is_null() ? std::to_string(orderId) : ord.value("order_code", std::to_string(orderId));

    auto rows = db.query(R"(
        SELECT pr.material_id, m.name as material_name, m.unit, COALESCE(m.cost_price, 0) as cost_price,
               SUM(oi.quantity * pr.quantity_per_unit) as restore_qty
        FROM order_items oi
        JOIN product_recipes pr ON pr.product_id = oi.product_id
        JOIN materials m ON m.id = pr.material_id
        WHERE oi.id = :iid AND oi.order_id = :oid AND pr.quantity_per_unit > 0
        GROUP BY pr.material_id
    )", {{":iid", itemId}, {":oid", orderId}});

    double totalWasteCost = 0.0;
    for (const auto& r : rows) {
        int64_t matId = r.value("material_id", int64_t(0));
        double rQty = r.value("restore_qty", 0.0);
        if (matId <= 0 || rQty <= 0.0) continue;
        std::string matName = r.value("material_name", "");
        std::string unit = r.value("unit", "kg");
        double unitPrice = r.value("cost_price", 0.0);
        if (alreadyPrepared) {
            // UPG-INV-02: Món đã chế biến khi hủy không hoàn kho sạch mà ghi nhận waste_on_cancel
            double wCost = rQty * unitPrice;
            totalWasteCost += wCost;
            db.execute(R"(
                INSERT INTO material_transactions (material_id, material_name, trans_type, quantity, unit, unit_price, total_cost, note)
                VALUES (:id, :name, 'waste', :qty, :unit, :price, :cost, :note)
            )", {
                {":id", matId}, {":name", matName}, {":qty", rQty}, {":unit", unit},
                {":price", unitPrice}, {":cost", wCost},
                {":note", "waste_on_cancel: Hủy món đã chế biến đơn #" + oCode + (reason.empty() ? "" : (" (" + reason + ")"))}
            });
        } else {
            db.execute("UPDATE materials SET quantity = COALESCE(quantity, 0) + :q WHERE id = :id",
                       {{":q", rQty}, {":id", matId}});
            db.execute(R"(
                INSERT INTO material_transactions (material_id, material_name, trans_type, quantity, unit, unit_price, total_cost, note)
                VALUES (:id, :name, 'sale_restore', :qty, :unit, :price, :cost, :note)
            )", {
                {":id", matId}, {":name", matName}, {":qty", rQty}, {":unit", unit},
                {":price", unitPrice}, {":cost", rQty * unitPrice},
                {":note", "Hoàn kho hủy món đơn #" + oCode + (reason.empty() ? "" : (" (" + reason + ")"))}
            });
        }
    }
    if (alreadyPrepared && totalWasteCost > 0.0) {
        try {
            db.execute("INSERT INTO finance_expenses (category, amount, description, created_at) VALUES ('Hao hụt / Hủy món đã chế biến', :amt, :desc, datetime('now','localtime'))",
                       {{":amt", totalWasteCost}, {":desc", "waste_on_cancel đơn #" + oCode}});
        } catch (...) {}
    }
    if (!alreadyPrepared) {
        db.execute("UPDATE order_items SET item_stock_deducted = 0 WHERE id = :iid", {{":iid", itemId}});
    }
}

void Detail::restoreInventoryForOrder(Database& db, int64_t orderId, const std::string& reason) {
    if (orderId <= 0) return;
    ensureInventoryRecipeSchema(db);
    auto ord = db.queryRow("SELECT id, order_code, COALESCE(stock_deducted, 0) as stock_deducted FROM orders WHERE id = :id", {{":id", orderId}});
    if (ord.is_null() || ord.value("stock_deducted", int64_t(0)) == 0) return;

    auto rows = db.query(R"(
        SELECT pr.material_id, m.name as material_name, m.unit, COALESCE(m.cost_price, 0) as cost_price,
               SUM(oi.quantity * pr.quantity_per_unit) as restore_qty
        FROM order_items oi
        JOIN product_recipes pr ON pr.product_id = oi.product_id
        JOIN materials m ON m.id = pr.material_id
        WHERE oi.order_id = :oid
          AND COALESCE(oi.cancel_status, 'none') NOT IN ('approved', 'out_of_stock')
          AND pr.quantity_per_unit > 0
        GROUP BY pr.material_id
    )", {{":oid", orderId}});

    std::string oCode = ord.value("order_code", std::to_string(orderId));
    for (const auto& r : rows) {
        int64_t matId = r.value("material_id", int64_t(0));
        double rQty = r.value("restore_qty", 0.0);
        if (matId <= 0 || rQty <= 0.0) continue;
        std::string matName = r.value("material_name", "");
        std::string unit = r.value("unit", "kg");
        double unitPrice = r.value("cost_price", 0.0);
        db.execute("UPDATE materials SET quantity = COALESCE(quantity, 0) + :q WHERE id = :id",
                   {{":q", rQty}, {":id", matId}});
        db.execute(R"(
            INSERT INTO material_transactions (material_id, material_name, trans_type, quantity, unit, unit_price, total_cost, note)
            VALUES (:id, :name, 'sale_restore', :qty, :unit, :price, :cost, :note)
        )", {
            {":id", matId}, {":name", matName}, {":qty", rQty}, {":unit", unit},
            {":price", unitPrice}, {":cost", rQty * unitPrice},
            {":note", "Hoàn kho hủy đơn #" + oCode + (reason.empty() ? "" : (" (" + reason + ")"))}
        });
    }
    db.execute("UPDATE order_items SET item_stock_deducted = 0 WHERE order_id = :oid", {{":oid", orderId}});
    db.execute("UPDATE orders SET stock_deducted = 0 WHERE id = :id", {{":id", orderId}});
}

json Detail::findBestAutoPromotion(Database& db, double subtotal) {
    ensurePromotionSchema(db);
    auto rows = db.query("SELECT * FROM promotions WHERE is_active = 1 AND promo_mode = 'auto' ORDER BY id DESC");
    json best = nullptr;
    double bestDisc = 0.0;
    for (const auto& p : rows) {
        std::string pErr;
        if (!isPromoEligibleNow(db, p, subtotal, pErr)) continue;
        double d = computePromoDiscount(p, subtotal);
        if (d > bestDisc) {
            bestDisc = d;
            best = p;
        }
    }
    return best;
}

void Detail::ensureNotifI18nSchema(Database& db) {
    static std::mutex s_notifSchemaMtx;
    static bool s_checked = false;
    std::lock_guard<std::mutex> lk(s_notifSchemaMtx);
    if (s_checked) return;
    auto addCols = [&](const char* tbl) {
        try {
            json cols = db.query(std::string("PRAGMA table_info(") + tbl + ")");
            auto has = [&](const char* cName) {
                for (const auto& c : cols) if (c.value("name", "") == cName) return true;
                return false;
            };
            if (!has("title_key")) db.execute(std::string("ALTER TABLE ") + tbl + " ADD COLUMN title_key TEXT DEFAULT ''");
            if (!has("msg_key")) db.execute(std::string("ALTER TABLE ") + tbl + " ADD COLUMN msg_key TEXT DEFAULT ''");
            if (!has("msg_params_json")) db.execute(std::string("ALTER TABLE ") + tbl + " ADD COLUMN msg_params_json TEXT DEFAULT '{}'");
        } catch (...) {}
    };
    addCols("app_notifications");
    addCols("order_alerts");
    s_checked = true;
}

void Detail::createOrderAlert(Database& db, int64_t orderId, const std::string& orderCode,
                             int64_t tableId, const std::string& tableCode,
                             const std::string& alertType, const std::string& title,
                             const std::string& message, const std::string& targetRole,
                             const std::string& titleKey, const std::string& msgKey,
                             const json& msgParams) {
    ensureOrderWorkflowSchema(db);
    ensureNotifI18nSchema(db);
    std::string tk = titleKey.empty() ? ("notif.alert_" + alertType + "_title") : titleKey;
    std::string mk = msgKey.empty() ? ("notif.alert_" + alertType + "_msg") : msgKey;
    json p = msgParams.is_object() ? msgParams : json::object();
    if (!p.contains("table")) p["table"] = tableCode;
    if (!p.contains("order_code")) p["order_code"] = orderCode;
    if (!p.contains("title")) p["title"] = title;
    if (!p.contains("message")) p["message"] = message;
    db.execute(R"(
        INSERT INTO order_alerts (order_id, order_code, table_id, table_code, alert_type, title, message, title_key, msg_key, msg_params_json, target_role, created_at)
        VALUES (:oid, :oc, :tid, :tc, :at, :ttl, :msg, :tk, :mk, :mp, :tr, :cat)
    )", {
        {":oid", orderId}, {":oc", orderCode}, {":tid", tableId}, {":tc", tableCode},
        {":at", alertType}, {":ttl", title}, {":msg", message},
        {":tk", tk}, {":mk", mk}, {":mp", p.dump()},
        {":tr", targetRole}, {":cat", getCurrentTimestamp()}
    });
}

json Detail::recalculateOrderTotalsAndSettlement(Database& db, int64_t orderId) {
    ensureOrderWorkflowSchema(db);
    auto ord = db.queryRow("SELECT * FROM orders WHERE id = :id", {{":id", orderId}});
    if (ord.is_null()) return json::object();

    json activeRow = db.queryRow(R"(
        SELECT COALESCE(SUM(subtotal), 0) as sub, COUNT(*) as cnt
        FROM order_items
        WHERE order_id = :oid
          AND COALESCE(cancel_status, 'none') NOT IN ('approved', 'out_of_stock')
    )", {{":oid", orderId}});

    double newSub = activeRow.value("sub", 0.0);
    int64_t activeCount = activeRow.value("cnt", int64_t(0));

    std::string dType = ord.contains("discount_type") && ord["discount_type"].is_string() ? ord["discount_type"].get<std::string>() : "amount";
    double dVal = ord.contains("discount_value") && ord["discount_value"].is_number() ? ord["discount_value"].get<double>() : 0.0;
    double vatPct = ord.contains("vat_percent") && ord["vat_percent"].is_number() ? ord["vat_percent"].get<double>() : 0.0;
    double paidAmt = ord.contains("paid_amount") && ord["paid_amount"].is_number() ? ord["paid_amount"].get<double>() : 0.0;
    std::string payStatus = ord.contains("payment_status") && ord["payment_status"].is_string() ? ord["payment_status"].get<std::string>() : "unpaid";

    double dAmt = (dType == "percent") ? (newSub * std::min(100.0, std::max(0.0, dVal)) / 100.0) : std::min(newSub, std::max(0.0, dVal));
    int64_t promoId = ord.contains("promo_id") && ord["promo_id"].is_number() ? ord["promo_id"].get<int64_t>() : 0;
    if (promoId > 0 && dType == "percent") {
        auto pRow = db.queryRow("SELECT max_discount_amount FROM promotions WHERE id = :pid LIMIT 1", {{":pid", promoId}});
        double maxDisc = (!pRow.is_null() && pRow.contains("max_discount_amount") && pRow["max_discount_amount"].is_number()) ? pRow["max_discount_amount"].get<double>() : 0.0;
        if (maxDisc > 0.0 && dAmt > maxDisc) dAmt = maxDisc;
    }
    dAmt = std::min(newSub, std::max(0.0, dAmt));
    double afterDisc = std::max(0.0, newSub - dAmt);
    double vatAmt = afterDisc * std::max(0.0, vatPct) / 100.0;
    double newTot = afterDisc + vatAmt;

    std::string settleStatus = "settled";
    if (paidAmt > newTot + 0.5) {
        settleStatus = "refund_due";
    } else if (paidAmt > 0.5 && newTot > paidAmt + 0.5) {
        settleStatus = "extra_due";
    } else if (payStatus == "paid" && newTot > paidAmt + 0.5) {
        settleStatus = "extra_due";
    }

    db.execute(R"(
        UPDATE orders SET
            subtotal = :sub,
            discount_amount = :da,
            vat_amount = :va,
            total_amount = :tot,
            settlement_status = :ss
        WHERE id = :id
    )", {
        {":sub", newSub}, {":da", dAmt}, {":va", vatAmt}, {":tot", newTot},
        {":ss", settleStatus}, {":id", orderId}
    });

    return {
        {"subtotal", newSub},
        {"total_amount", newTot},
        {"paid_amount", paidAmt},
        {"settlement_status", settleStatus},
        {"delta_amount", newTot - paidAmt},
        {"active_items", activeCount}
    };
}

static std::string formatLocalTimestamp(std::time_t t) {
    if (t <= 0) return "";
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

void Detail::ensureHrPayrollSchema(Database& db) {
    Dot6Handlers::ensureDot6Schema(db);
    static std::mutex s_hrSchemaMutex;
    static bool s_hrSchemaInit = false;
    std::lock_guard<std::mutex> lock(s_hrSchemaMutex);
    if (s_hrSchemaInit) return;
    s_hrSchemaInit = true;

    const char* attAlterCols[] = {
        "ALTER TABLE attendances ADD COLUMN last_heartbeat_at TEXT DEFAULT ''",
        "ALTER TABLE attendances ADD COLUMN shift_type TEXT DEFAULT 'regular'",
        "ALTER TABLE attendances ADD COLUMN regular_hours REAL DEFAULT 0",
        "ALTER TABLE attendances ADD COLUMN overtime_hours REAL DEFAULT 0",
        "ALTER TABLE attendances ADD COLUMN overtime_multiplier REAL DEFAULT 1.0",
        "ALTER TABLE attendances ADD COLUMN overtime_pay REAL DEFAULT 0",
        "ALTER TABLE attendances ADD COLUMN is_overtime_approved INTEGER DEFAULT 0",
        "ALTER TABLE attendances ADD COLUMN approved_by TEXT DEFAULT ''"
    };
    for (const char* sql : attAlterCols) {
        try { db.execute(sql); } catch (...) {}
    }

    try {
        db.execute("ALTER TABLE finance_expenses ADD COLUMN source TEXT DEFAULT 'manual'");
    } catch (...) {}
    try {
        db.execute("UPDATE finance_expenses SET source = 'pos_cash_tx' WHERE COALESCE(source, 'manual') = 'manual' AND description LIKE '[CA-%]%'");
    } catch (...) {}

    try {
        db.execute(R"(
            CREATE TABLE IF NOT EXISTS payroll_cycles (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                month_key TEXT NOT NULL UNIQUE,
                status TEXT DEFAULT 'draft',
                total_staff INTEGER DEFAULT 0,
                total_hours REAL DEFAULT 0,
                total_overtime_hours REAL DEFAULT 0,
                total_gross REAL DEFAULT 0,
                total_net REAL DEFAULT 0,
                locked_by TEXT DEFAULT '',
                locked_at TEXT DEFAULT '',
                paid_by TEXT DEFAULT '',
                paid_at TEXT DEFAULT '',
                note TEXT DEFAULT '',
                updated_at TEXT DEFAULT (datetime('now', 'localtime'))
            )
        )");
        db.execute(R"(
            CREATE TABLE IF NOT EXISTS payroll_items (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                cycle_id INTEGER DEFAULT 0,
                month_key TEXT NOT NULL,
                user_id INTEGER NOT NULL,
                user_code TEXT DEFAULT '',
                user_name TEXT DEFAULT '',
                user_role TEXT DEFAULT '',
                hourly_rate REAL DEFAULT 0,
                total_shifts INTEGER DEFAULT 0,
                regular_hours REAL DEFAULT 0,
                overtime_hours REAL DEFAULT 0,
                base_pay REAL DEFAULT 0,
                overtime_pay REAL DEFAULT 0,
                kpi_score INTEGER DEFAULT 0,
                kpi_bonus REAL DEFAULT 0,
                allowance REAL DEFAULT 0,
                advance_deduction REAL DEFAULT 0,
                penalty REAL DEFAULT 0,
                net_pay REAL DEFAULT 0,
                is_paid INTEGER DEFAULT 0,
                paid_at TEXT DEFAULT '',
                paid_method TEXT DEFAULT 'cash',
                note TEXT DEFAULT '',
                UNIQUE(month_key, user_id)
            )
        )");
    } catch (...) {}
}

static int parseHHMMToMinutes(const std::string& hhmm, int fallbackMin) {
    int h = 0, m = 0;
    if (std::sscanf(hhmm.c_str(), "%d:%d", &h, &m) >= 2) {
        return std::max(0, std::min(1439, h * 60 + m));
    }
    return fallbackMin;
}

std::time_t Detail::parseTimestampLocal(const std::string& ts) {
    if (ts.size() < 16) return 0;
    std::tm tmVal{};
    int sec = 0;
    int parsed = std::sscanf(ts.c_str(), "%d-%d-%d %d:%d:%d",
                             &tmVal.tm_year, &tmVal.tm_mon, &tmVal.tm_mday,
                             &tmVal.tm_hour, &tmVal.tm_min, &sec);
    if (parsed < 5) return 0;
    tmVal.tm_year -= 1900;
    tmVal.tm_mon -= 1;
    tmVal.tm_sec = (parsed >= 6) ? sec : 0;
    tmVal.tm_isdst = -1;
    return std::mktime(&tmVal);
}

static double calcHoursBetween(const std::string& startTs, const std::string& endTs) {
    std::time_t t1 = parseTimestampLocal(startTs);
    std::time_t t2 = parseTimestampLocal(endTs);
    if (t1 <= 0 || t2 <= 0 || t2 <= t1) return 0.0;
    double hrs = static_cast<double>(t2 - t1) / 3600.0;
    return std::round(hrs * 100.0) / 100.0;
}

std::string Detail::formatElapsedHMS(const std::string& startTs, const std::string& nowTs) {
    std::time_t t1 = parseTimestampLocal(startTs);
    std::time_t t2 = parseTimestampLocal(nowTs);
    int64_t diff = (t1 > 0 && t2 > t1) ? static_cast<int64_t>(t2 - t1) : 0;
    int64_t h = diff / 3600;
    int64_t m = (diff % 3600) / 60;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%02lldh %02lldm", static_cast<long long>(h), static_cast<long long>(m));
    return std::string(buf);
}

ShiftCfg Detail::loadShiftCfg(Database& db) {
    ShiftCfg cfg;
    json rows = db.query(R"(
        SELECT setting_key, setting_value FROM store_settings
        WHERE setting_key LIKE 'shift%'
           OR setting_key LIKE 'ot_%'
           OR setting_key IN ('overtime_enabled', 'night_shift_bonus_pct', 'standard_daily_hours', 'allow_overnight_shift', 'pos_blind_handover', 'kpi_point_value_vnd')
    )");
    for (const auto& r : rows) {
        std::string k = r.value("setting_key", "");
        std::string v = r.value("setting_value", "");
        if (v.empty()) continue;
        try {
            if (k == "shift1_name") cfg.s1Name = v;
            else if (k == "shift1_start") cfg.s1Start = v;
            else if (k == "shift1_end") cfg.s1End = v;
            else if (k == "shift2_name") cfg.s2Name = v;
            else if (k == "shift2_start") cfg.s2Start = v;
            else if (k == "shift2_end") cfg.s2End = v;
            else if (k == "shift_grace_minutes") cfg.graceMinutes = std::max(0, std::stoi(v));
            else if (k == "shift_autoclose_enabled") cfg.autoClose = (v == "1" || v == "true");
            else if (k == "shift_disconnect_timeout_minutes") cfg.disconnectTimeoutMinutes = std::max(5, std::stoi(v));
            else if (k == "overtime_enabled") cfg.overtimeEnabled = (v == "1" || v == "true");
            else if (k == "ot_weekday_rate") cfg.otWeekdayRate = std::max(1.0, std::stod(v));
            else if (k == "ot_weekend_rate") cfg.otWeekendRate = std::max(1.0, std::stod(v));
            else if (k == "ot_holiday_rate") cfg.otHolidayRate = std::max(1.0, std::stod(v));
            else if (k == "night_shift_bonus_pct") cfg.nightBonusPct = std::max(0.0, std::stod(v));
            else if (k == "standard_daily_hours") cfg.standardDailyHours = std::max(1.0, std::stod(v));
            else if (k == "allow_overnight_shift") cfg.allowOvernightShift = (v == "1" || v == "true");
            else if (k == "pos_blind_handover") cfg.posBlindHandover = (v == "1" || v == "true");
            else if (k == "kpi_point_value_vnd") cfg.kpiPointValueVnd = std::max(0.0, std::stod(v));
        } catch (...) {}
    }
    return cfg;
}

void Detail::computeAttendancePay(const ShiftCfg& cfg, const std::string& inTs, const std::string& outTs,
                                 double rate, bool isOtApproved, double customMult,
                                 double& outTotalHrs, double& outRegHrs, double& outOtHrs,
                                 double& outMult, double& outOtPay, double& outTotalPay) {
    outTotalHrs = 0.0; outRegHrs = 0.0; outOtHrs = 0.0;
    outMult = (customMult > 1.0) ? customMult : 1.0;
    outOtPay = 0.0; outTotalPay = 0.0;

    std::time_t t1 = parseTimestampLocal(inTs);
    std::time_t t2 = parseTimestampLocal(outTs);
    if (t1 <= 0 || t2 <= t1) return;

    outTotalHrs = std::round((static_cast<double>(t2 - t1) / 3600.0) * 100.0) / 100.0;
    if (outTotalHrs <= 0.0) return;

    std::tm inTm{};
#ifdef _WIN32
    localtime_s(&inTm, &t1);
#else
    localtime_r(&t1, &inTm);
#endif
    int s2StartMin = parseHHMMToMinutes(cfg.s2Start, 12 * 60 + 30);
    int s2EndMin = parseHHMMToMinutes(cfg.s2End, 22 * 60 + 30);
    std::tm s2EndTm = inTm;
    s2EndTm.tm_hour = s2EndMin / 60;
    s2EndTm.tm_min = s2EndMin % 60;
    s2EndTm.tm_sec = 0;
    s2EndTm.tm_isdst = -1;
    std::time_t s2EndT = std::mktime(&s2EndTm);
    if (cfg.allowOvernightShift && s2EndMin < s2StartMin) {
        s2EndT += 24 * 3600;
    }

    if (cfg.overtimeEnabled && (isOtApproved || customMult > 1.0)) {
        if (s2EndT > 0 && !(cfg.allowOvernightShift && s2EndMin < s2StartMin)) {
            if (t1 >= s2EndT) {
                outOtHrs = outTotalHrs;
                outRegHrs = 0.0;
            } else if (t2 > s2EndT) {
                outRegHrs = std::round((static_cast<double>(s2EndT - t1) / 3600.0) * 100.0) / 100.0;
                outOtHrs = std::max(0.0, std::round((outTotalHrs - outRegHrs) * 100.0) / 100.0);
            } else {
                outRegHrs = outTotalHrs;
            }
        } else {
            outRegHrs = outTotalHrs;
        }
        if (outRegHrs > cfg.standardDailyHours) {
            outOtHrs = std::round((outOtHrs + (outRegHrs - cfg.standardDailyHours)) * 100.0) / 100.0;
            outRegHrs = cfg.standardDailyHours;
        }
        if (customMult > 1.0) {
            outMult = customMult;
        } else {
            bool isWeekend = (inTm.tm_wday == 0 || inTm.tm_wday == 6);
            outMult = isWeekend ? cfg.otWeekendRate : cfg.otWeekdayRate;
        }
    } else {
        outRegHrs = outTotalHrs;
        outOtHrs = 0.0;
        outMult = 1.0;
    }

    double nightBonusPay = 0.0;
    if (cfg.nightBonusPct > 0.0 && (isOtApproved || cfg.allowOvernightShift)) {
        double nightSec = 0.0;
        std::tm dayBase = inTm;
        dayBase.tm_hour = 0; dayBase.tm_min = 0; dayBase.tm_sec = 0; dayBase.tm_isdst = -1;
        std::time_t day0 = std::mktime(&dayBase);
        for (int dOffset = -1; dOffset <= 1; ++dOffset) {
            std::time_t wStart = day0 + dOffset * 86400 + 22 * 3600;
            std::time_t wEnd = day0 + (dOffset + 1) * 86400 + 6 * 3600;
            std::time_t ovStart = std::max(t1, wStart);
            std::time_t ovEnd = std::min(t2, wEnd);
            if (ovEnd > ovStart) nightSec += static_cast<double>(ovEnd - ovStart);
        }
        double nightHrs = std::round((nightSec / 3600.0) * 100.0) / 100.0;
        nightBonusPay = std::round(nightHrs * rate * cfg.nightBonusPct);
    }

    outOtPay = std::round(outOtHrs * rate * outMult) + nightBonusPay;
    outTotalPay = std::round(outRegHrs * rate) + outOtPay;
}

static std::string shortDeviceLabel(const std::string& ua) {
    if (ua.empty()) return "POS / Web";
    if (ua.find("iPhone") != std::string::npos || ua.find("iPad") != std::string::npos) return "iPhone / iPad";
    if (ua.find("Android") != std::string::npos) return "Android Mobile";
    if (ua.find("Windows") != std::string::npos) return "Windows PC";
    if (ua.find("Macintosh") != std::string::npos) return "MacOS";
    return ua.substr(0, std::min<size_t>(40, ua.size()));
}

void Detail::closeStaffAttendance(Database& db, int64_t attId, const std::string& checkOutTs, const std::string& note) {
    ensureHrPayrollSchema(db);
    auto row = db.queryRow("SELECT check_in_time, hourly_rate, COALESCE(is_overtime_approved, 0) as ot_app, COALESCE(overtime_multiplier, 1.0) as ot_mult, COALESCE(shift_type, 'regular') as stype FROM attendances WHERE id = :id", {{":id", attId}});
    if (row.is_null()) return;
    std::string inTs = row.value("check_in_time", "");
    std::string safeOutTs = checkOutTs;
    std::time_t tIn = parseTimestampLocal(inTs);
    std::time_t tOut = parseTimestampLocal(checkOutTs);
    if (tIn > 0 && tOut > 0 && tOut < tIn) {
        safeOutTs = inTs;
    }

    double rate = 25000.0;
    try { if (row.contains("hourly_rate") && row["hourly_rate"].is_number()) rate = row["hourly_rate"].get<double>(); } catch (...) {}
    bool isOt = (row.value("ot_app", 0) == 1) || (row.value("stype", "regular") == "overtime");
    double multIn = 1.0;
    try { if (row.contains("ot_mult") && row["ot_mult"].is_number()) multIn = row["ot_mult"].get<double>(); } catch (...) {}

    ShiftCfg cfg = loadShiftCfg(db);
    double hrs = 0.0, regHrs = 0.0, otHrs = 0.0, multOut = 1.0, otPay = 0.0, totalPay = 0.0;
    computeAttendancePay(cfg, inTs, safeOutTs, rate, isOt, multIn, hrs, regHrs, otHrs, multOut, otPay, totalPay);

    db.execute(R"(
        UPDATE attendances
        SET check_out_time = :out, work_hours = :hrs, regular_hours = :rh, overtime_hours = :oh,
            overtime_multiplier = :om, overtime_pay = :op, total_pay = :pay, status = 'completed',
            note = CASE WHEN :note != '' THEN :note ELSE note END
        WHERE id = :id
    )", {
        {":out", safeOutTs}, {":hrs", hrs}, {":rh", regHrs}, {":oh", otHrs},
        {":om", multOut}, {":op", otPay}, {":pay", totalPay}, {":note", note}, {":id", attId}
    });
}

void Detail::ensureStaffCheckIn(Database& db, int64_t userId, const std::string& userAgent, bool isHeartbeat, const std::string& clientIp) {
    if (userId <= 0) return;
    ensureHrPayrollSchema(db);
    auto u = db.queryRow("SELECT id, username, fullname, user_code, role, COALESCE(hourly_rate, 25000) as hourly_rate FROM users WHERE id = :id", {{":id", userId}});
    if (u.is_null()) return;
    std::string role = u.value("role", "cashier");
    if (role == "customer") return;

    std::string today = getCurrentDate();
    std::string nowTs = getCurrentTimestamp();
    std::string dev = shortDeviceLabel(userAgent);
    if (!clientIp.empty()) dev += " (" + clientIp + ")";
    ShiftCfg cfg = loadShiftCfg(db);

    db.execute("UPDATE users SET is_online = 1, last_active_at = :now WHERE id = :id", {{":now", nowTs}, {":id", userId}});

    auto openRow = db.queryRow(R"(
        SELECT id, work_date, COALESCE(is_overtime_approved, 0) as ot_app, COALESCE(shift_type, 'regular') as stype,
               COALESCE(source, 'auto_login') as source
        FROM attendances
        WHERE user_id = :uid AND status = 'working'
          AND (work_date = :wd OR COALESCE(is_overtime_approved, 0) = 1 OR COALESCE(shift_type, 'regular') = 'overtime' OR :ov = 1)
        ORDER BY id DESC LIMIT 1
    )", {{":uid", userId}, {":wd", today}, {":ov", cfg.allowOvernightShift ? 1 : 0}});
    if (!openRow.is_null()) {
        std::string srcType = getString(openRow, "source", "auto_login");
        if (!userAgent.empty() && srcType == "auto_login") {
            db.execute("UPDATE attendances SET last_heartbeat_at = :hb, device_info = :dev, pending_manager_review = 0, live_status = CASE WHEN COALESCE(live_status,'') = 'disconnected_15m' THEN 'working' ELSE live_status END WHERE id = :id",
                       {{":hb", nowTs}, {":dev", dev}, {":id", openRow["id"]}});
        } else {
            db.execute("UPDATE attendances SET last_heartbeat_at = :hb, pending_manager_review = 0, live_status = CASE WHEN COALESCE(live_status,'') = 'disconnected_15m' THEN 'working' ELSE live_status END WHERE id = :id",
                       {{":hb", nowTs}, {":id", openRow["id"]}});
        }
        return;
    }

    // [HR-FIX-DISCONNECT] Nếu ca hôm nay vừa bị tự động chốt giả do mất tín hiệu tạm thời,
    // khôi phục lại ĐÚNG ca đó để giữ nguyên giờ check_in_time gốc (không tạo ca mới sai giờ!)
    auto ghostClosed = db.queryRow(R"(
        SELECT id, check_in_time, COALESCE(note, '') AS note
        FROM attendances
        WHERE user_id = :uid AND work_date = :wd AND status = 'completed'
          AND (note LIKE '%mất tín hiệu%' OR note LIKE '%Khôi phục ca%')
        ORDER BY id DESC LIMIT 1
    )", {{":uid", userId}, {":wd", today}});
    if (!ghostClosed.is_null() && ghostClosed.contains("id") && !ghostClosed["id"].is_null()) {
        db.execute(R"(
            UPDATE attendances
            SET status = 'working',
                check_out_time = NULL,
                work_hours = 0,
                regular_hours = 0,
                overtime_hours = 0,
                total_pay = 0,
                overtime_pay = 0,
                last_heartbeat_at = :hb,
                note = 'Khôi phục ca sau mất kết nối tạm'
            WHERE id = :id
        )", {{":hb", nowTs}, {":id", ghostClosed["id"]}});
        return;
    }

    // [HR-FIX-GHOST] Heartbeat TUYỆT ĐỐI không được tự tạo ca check-in mới sau khi nhân viên đã checkout thật!
    if (isHeartbeat) {
        return;
    }

    std::time_t nowT = std::time(nullptr);
    std::tm nowTm{};
#ifdef _WIN32
    localtime_s(&nowTm, &nowT);
#else
    localtime_r(&nowT, &nowTm);
#endif
    int nowMin = nowTm.tm_hour * 60 + nowTm.tm_min;
    int s2StartMin = parseHHMMToMinutes(cfg.s2Start, 12 * 60 + 30);
    int s2EndMin = parseHHMMToMinutes(cfg.s2End, 22 * 60 + 30);
    bool pastAutoCloseEnd = cfg.autoClose && !cfg.allowOvernightShift && (s2EndMin >= s2StartMin) && (nowMin > s2EndMin + cfg.graceMinutes);

    // [HR-01] Never auto-create 0.0h ghost shifts on periodic heartbeat after shift2_end + grace
    if (pastAutoCloseEnd && isHeartbeat) {
        return;
    }
    std::string shiftType = "regular";
    if (pastAutoCloseEnd) {
        if (!cfg.overtimeEnabled) return;
        shiftType = "overtime";
    }

    std::string fullname = u.value("fullname", u.value("username", "Nhân viên"));
    std::string userCode = u.value("user_code", "");
    double rate = 25000.0;
    try { if (u.contains("hourly_rate") && u["hourly_rate"].is_number()) rate = u["hourly_rate"].get<double>(); } catch (...) {}
    std::string cinNote = (shiftType == "overtime") ? "Đăng nhập ngoài giờ (chờ duyệt OT)" : "Tự động check-in khi đăng nhập";

    db.execute(R"(
        INSERT INTO attendances (user_id, user_name, user_code, user_role, work_date, check_in_time, hourly_rate, status, device_info, last_heartbeat_at, shift_type, is_overtime_approved, overtime_multiplier, note)
        VALUES (:uid, :uname, :ucode, :urole, :wd, :cin, :rate, 'working', :dev, :hb, :stype, 0, 1.0, :nt)
    )", {
        {":uid", userId}, {":uname", fullname}, {":ucode", userCode}, {":urole", role},
        {":wd", today}, {":cin", nowTs}, {":rate", rate}, {":dev", dev}, {":hb", nowTs},
        {":stype", shiftType}, {":nt", cinNote}
    });
}

void Detail::autoProcessShifts(Database& db) {
    static std::mutex s_shiftAutoMutex;
    std::lock_guard<std::mutex> lock(s_shiftAutoMutex);
    ensureHrPayrollSchema(db);

    ShiftCfg cfg = loadShiftCfg(db);
    std::string today = getCurrentDate();
    std::string nowTs = getCurrentTimestamp();
    std::time_t nowT = std::time(nullptr);
    std::tm nowTm{};
#ifdef _WIN32
    localtime_s(&nowTm, &nowT);
#else
    localtime_r(&nowT, &nowTm);
#endif
    int nowMin = nowTm.tm_hour * 60 + nowTm.tm_min;
    int s1EndMin = parseHHMMToMinutes(cfg.s1End, 12 * 60 + 30);
    int s2StartMin = parseHHMMToMinutes(cfg.s2Start, 12 * 60 + 30);
    int s2EndMin = parseHHMMToMinutes(cfg.s2End, 22 * 60 + 30);

    json openRows = db.query(R"(
        SELECT a.id, a.user_id, a.user_name, a.user_code, a.user_role, a.work_date, a.check_in_time,
               a.hourly_rate, a.device_info, COALESCE(a.last_heartbeat_at, '') as last_heartbeat_at,
               COALESCE(a.shift_type, 'regular') as shift_type, COALESCE(a.is_overtime_approved, 0) as is_overtime_approved,
               COALESCE(a.source, 'auto_login') as source,
               COALESCE(u.last_active_at, '') as last_active_at
        FROM attendances a
        LEFT JOIN users u ON u.id = a.user_id
        WHERE a.status = 'working'
    )");

    for (const auto& r : openRows) {
        int64_t attId = getInt(r, "id", 0);
        int64_t uid = getInt(r, "user_id", 0);
        std::string wd = getString(r, "work_date", "");
        std::string cin = getString(r, "check_in_time", "");
        std::string hbAt = getString(r, "last_heartbeat_at", "");
        std::string lastAct = getString(r, "last_active_at", "");
        std::string shiftType = getString(r, "shift_type", "regular");
        bool isOtApproved = (getInt(r, "is_overtime_approved", 0) == 1);
        std::string attSource = getString(r, "source", "auto_login");
        bool isBiometricOrManual = (attSource == "hikvision_device" || attSource == "kiosk_pin" || attSource == "web_personal" || attSource == "mobile_faceid");

        std::time_t inT = parseTimestampLocal(cin);
        std::string lastSigTs = !hbAt.empty() ? hbAt : (!lastAct.empty() ? lastAct : cin);
        std::time_t lastSigT = parseTimestampLocal(lastSigTs);
        if (lastSigT <= 0) lastSigT = inT;

        // Approved OT or explicit overtime session: never force-close at shift2_end; only guard extended inactivity (>45m) or >16h
        if (isOtApproved || shiftType == "overtime") {
            int otTimeoutSec = std::max(cfg.disconnectTimeoutMinutes, 45) * 60;
            bool inactiveLong = (lastSigT > 0 && nowT > lastSigT && (nowT - lastSigT) > otTimeoutSec);
            bool maxDuration = (inT > 0 && nowT > inT && (nowT - inT) > 16 * 3600);
            if (inactiveLong || maxDuration) {
                std::time_t capT = std::min(nowT, std::max(inT, lastSigT + cfg.graceMinutes * 60));
                closeStaffAttendance(db, attId, formatLocalTimestamp(capT), "Tự động chốt ca tăng ca");
            }
            continue;
        }

        // Compute shift2_end timestamp relative to row's work_date
        std::time_t s2EndT = parseTimestampLocal(wd + " " + cfg.s2End + ":00");
        bool isOvernightSchedule = cfg.allowOvernightShift && (s2EndMin < s2StartMin);
        if (s2EndT > 0 && isOvernightSchedule) {
            s2EndT += 24 * 3600;
        }

        // Previous date open shift handling (supporting overnight when configured)
        if (wd < today) {
            if (isOvernightSchedule && s2EndT > 0 && nowT <= s2EndT + cfg.graceMinutes * 60) {
                if (lastSigT > 0 && (nowT - lastSigT) > 15 * 60) {
                    db.execute("UPDATE attendances SET pending_manager_review = 1, live_status = CASE WHEN COALESCE(live_status,'working') IN ('working','') THEN 'disconnected_15m' ELSE live_status END WHERE id = :id", {{":id", attId}});
                }
                continue;
            }
            // Ca qua ngày vẫn còn mở -> đánh dấu chờ Admin chốt ca thủ công (không tự checkout giả)
            db.execute("UPDATE attendances SET pending_manager_review = 1, live_status = 'overdue_review' WHERE id = :id", {{":id", attId}});
            continue;
        }

        if (!cfg.autoClose || wd != today) continue;

        std::string cinHHMM = (cin.size() >= 16) ? cin.substr(11, 5) : "00:00";
        int inMin = parseHHMMToMinutes(cinHHMM, 0);

        // Checked in during Ca 1 and past Ca 1 end + grace
        if (inMin < s1EndMin && nowMin > s1EndMin + cfg.graceMinutes) {
            std::string s1CloseTs = today + " " + cfg.s1End + ":00";
            std::time_t s1CloseT = parseTimestampLocal(s1CloseTs);
            // Tighter 10-minute signal threshold avoids granting an unearned full Ca 2 if staff left early without logout
            bool stillActive = (lastSigT > 0 && nowT >= lastSigT && (nowT - lastSigT) <= 10 * 60);
            std::time_t c1EndT = stillActive
                ? s1CloseT
                : std::min(s1CloseT, std::max(inT, lastSigT + cfg.graceMinutes * 60));
            if (c1EndT < inT) c1EndT = inT;
            closeStaffAttendance(db, attId, formatLocalTimestamp(c1EndT), stillActive ? "Tự động tách ca hết Ca 1" : "Tự động chốt hết Ca 1");

            if (stillActive && (isOvernightSchedule || nowMin <= s2EndMin + cfg.graceMinutes)) {
                // Respect configured shift2_start if there is a lunch break gap between Ca 1 and Ca 2
                std::string nextInTs = (s2StartMin > s1EndMin) ? (today + " " + cfg.s2Start + ":00") : s1CloseTs;
                std::time_t nextInT = parseTimestampLocal(nextInTs);
                if (nowT >= nextInT) {
                    double rate = 25000.0;
                    try { if (r.contains("hourly_rate") && r["hourly_rate"].is_number()) rate = r["hourly_rate"].get<double>(); } catch (...) {}
                    db.execute(R"(
                        INSERT INTO attendances (user_id, user_name, user_code, user_role, work_date, check_in_time, hourly_rate, status, device_info, last_heartbeat_at, shift_type, is_overtime_approved, overtime_multiplier, note)
                        VALUES (:uid, :uname, :ucode, :urole, :wd, :cin, :rate, 'working', :dev, :hb, 'regular', 0, 1.0, 'Tự động tách sang Ca 2')
                    )", {
                        {":uid", uid},
                        {":uname", r.value("user_name", "")},
                        {":ucode", r.value("user_code", "")},
                        {":urole", r.value("user_role", "cashier")},
                        {":wd", today},
                        {":cin", nextInTs},
                        {":rate", rate},
                        {":dev", r.value("device_info", "POS / Web")},
                        {":hb", nowTs}
                    });
                }
            }
        } else if (!isOvernightSchedule && (nowMin > s2EndMin + cfg.graceMinutes)) {
            std::time_t closeT = (s2EndT > inT)
                ? std::min(s2EndT, std::max(inT, lastSigT + cfg.graceMinutes * 60))
                : std::max(inT, lastSigT + cfg.graceMinutes * 60);
            closeT = std::min(nowT, closeT);
            if (closeT < inT) closeT = inT;
            closeStaffAttendance(db, attId, formatLocalTimestamp(closeT), "Tự động chốt hết Ca 2");
        } else if (lastSigT > 0 && nowT > lastSigT && (nowT - lastSigT) > 15 * 60) {
            // [HR-POLICY] Mất kết nối > 15 phút: KHÔNG tự checkout giả!
            // Đánh dấu chờ Admin kiểm tra lý do (giao hàng, đi mua đồ cho quán...) hoặc chốt ca thủ công.
            db.execute(R"(
                UPDATE attendances
                SET pending_manager_review = CASE
                        WHEN COALESCE(live_status, 'working') IN ('delivering', 'errand', 'break') THEN 0
                        ELSE 1
                    END,
                    live_status = CASE
                        WHEN COALESCE(live_status, 'working') IN ('working', '') THEN 'disconnected_15m'
                        ELSE live_status
                    END
                WHERE id = :id
            )", {{":id", attId}});
        }
    }
}

std::string Detail::getAction(const httplib::Request& req, const json& body) {
    return BodyParser::getAction(req, body);
}

double Detail::getDouble(const json& j, const std::string& key, double def) {
    if (!j.is_object() || !j.contains(key) || j[key].is_null()) return def;
    const auto& v = j[key];
    if (v.is_number()) return v.get<double>();
    if (v.is_string()) {
        try { return std::stod(v.get<std::string>()); } catch (...) {}
    }
    return def;
}

int64_t Detail::getInt(const json& j, const std::string& key, int64_t def) {
    if (!j.is_object() || !j.contains(key) || j[key].is_null()) return def;
    const auto& v = j[key];
    if (v.is_number()) return v.get<int64_t>();
    if (v.is_string()) {
        try { return std::stoll(v.get<std::string>()); } catch (...) {}
    }
    return def;
}

std::string Detail::getString(const json& j, const std::string& key, const std::string& def) {
    if (!j.is_object() || !j.contains(key) || j[key].is_null()) return def;
    const auto& v = j[key];
    if (v.is_string()) return v.get<std::string>();
    if (v.is_number_integer()) return std::to_string(v.get<int64_t>());
    if (v.is_number_float()) return std::to_string(v.get<double>());
    if (v.is_boolean()) return v.get<bool>() ? "1" : "0";
    return def;
}

// Lấy thông tin cấu hình quán từ bảng store_settings (hỗ trợ in hóa đơn & VietQR)
json Detail::getStoreInfo(Database& db) {
    auto getVal = [&](const std::string& key, const std::string& def) -> std::string {
        auto r = db.queryRow("SELECT setting_value FROM store_settings WHERE setting_key = :k LIMIT 1", {{":k", key}});
        if (r.is_null()) return def;
        return r.value("setting_value", def);
    };

    return {
        {"name", getVal("store_name", "CyberNexus POS")},
        {"hotline", getVal("store_hotline", "")},
        {"address", getVal("store_address", "")},
        {"wifi", getVal("store_wifi", "")},
        {"header_note", getVal("print_header_note", "Hân hạnh được phục vụ Quý khách!")},
        {"footer_note", getVal("print_footer_note", "Cảm ơn Quý khách - Hẹn gặp lại!")},
        {"bank_id", getVal("bank_id", "")},
        {"bank_account_no", getVal("bank_account_no", "")},
        {"bank_account_name", getVal("bank_account_name", "NGUYEN CHI HUNG")}
    };
}

// Đồng bộ trạng thái hóa đơn:
// - Khi BẬT kitchen_kds (Nâng Cao): Bếp xong + Bưng ra + Thanh toán -> Hoàn thành & Dọn bàn
// - Khi TẮT kitchen_kds (Gói Cơ Bản): Thanh toán xong -> Tự động hoàn thành & Giải phóng bàn ngay (không cần Bếp xác nhận)
void Detail::syncOrderStatus(Database& db, int64_t orderId) {
    if (orderId <= 0) return;
    auto order = db.queryRow("SELECT * FROM orders WHERE id = :id", {{":id", orderId}});
    if (order.is_null()) return;

    std::string status = order.value("status", "pending");
    if (status == "cancelled") return;

    std::string payStatus = order.value("payment_status", "unpaid");
    bool isPaid = (payStatus == "paid" || (!order["paid_at"].is_null() && !order["paid_at"].get<std::string>().empty()));
    bool kdsEnabled = LicenseService::instance().isModuleEnabled("kitchen_kds");
    std::string kStatus = order.value("kitchen_status", "pending");
    bool isCooked = (kStatus == "ready" || kStatus == "served" || (!order["kitchen_ready_at"].is_null() && !order["kitchen_ready_at"].get<std::string>().empty()));
    bool isServed = (kStatus == "served" || (!order["served_at"].is_null() && !order["served_at"].get<std::string>().empty()));

    if (!kdsEnabled && isPaid) {
        std::string nowStr = getCurrentTimestamp();
        db.execute(R"(
            UPDATE orders
            SET kitchen_status = 'served',
                kitchen_ready_at = COALESCE(kitchen_ready_at, :now),
                served_at = COALESCE(served_at, :now)
            WHERE id = :id AND status != 'cancelled'
        )", {{":now", nowStr}, {":id", orderId}});
        isCooked = true;
        isServed = true;
    }

    if (isCooked && isServed && isPaid) {
        db.execute(R"(
            UPDATE orders 
            SET status = 'completed', completed_at = COALESCE(completed_at, datetime('now'))
            WHERE id = :id
        )", {{":id", orderId}});
        deductInventoryForOrder(db, orderId);

        // Release table
        if (!order["table_id"].is_null()) {
            int64_t tableId = order["table_id"].get<int64_t>();
            db.execute("UPDATE tables_areas SET status = 'free', active_order_id = NULL WHERE id = :tid AND active_order_id = :oid",
                       {{":tid", tableId}, {":oid", orderId}});
        }
    } else {
        db.execute("UPDATE orders SET status = 'pending', completed_at = NULL WHERE id = :id", {{":id", orderId}});
        if (!order["table_id"].is_null()) {
            int64_t tableId = order["table_id"].get<int64_t>();
            db.execute("UPDATE tables_areas SET status = 'occupied', active_order_id = :oid WHERE id = :tid",
                       {{":oid", orderId}, {":tid", tableId}});
        }
    }
}

// ==========================================
// 1. AUTH HANDLER (GIAI ĐOẠN 1 HOÀN CHỈNH)
// ==========================================
struct PendingQrLogin {
    std::string token;
    std::chrono::system_clock::time_point createdAt;
    bool approved = false;
    SessionUser user;
};
static std::mutex s_qrLoginMutex;
static std::unordered_map<std::string, PendingQrLogin> s_pendingQrLogins;

void ApiHandlers::handleAuth(const httplib::Request& req, httplib::Response& res) {
    json body = parseBody(req);
    std::string action = getAction(req, body);
    auto& auth = AuthService::instance();
    auto& db = Database::instance();

    // 1.1 Action: check (hoặc mặc định GET không truyền action)
    if (action.empty() || action == "check") {
        auto userOpt = auth.authenticate(req);

        // Đọc cấu hình thông tin quán
        auto storeRow = db.queryRow("SELECT * FROM store_settings WHERE id = 1 LIMIT 1");
        std::string storeName = storeRow.is_null() ? "Góc Phố Coffee & Tea" : storeRow.value("store_name", "Góc Phố Coffee & Tea");
        std::string hotline = storeRow.is_null() ? "0903100001" : storeRow.value("hotline", "");
        std::string address = storeRow.is_null() ? "" : storeRow.value("address", "");

        json systemObj = {
            {"app_name", "CyberNexus OS"},
            {"version", "v2.5"},
            {"db_driver", "local-storage"},
            {"store_name", storeName},
            {"hotline", hotline},
            {"address", address}
        };

        if (userOpt.has_value()) {
            const auto& u = userOpt.value();
            json resp = {
                {"success", true},
                {"authenticated", true},
                {"user", {
                    {"id", u.id},
                    {"user_code", u.user_code},
                    {"username", u.username},
                    {"fullname", u.fullname},
                    {"role", u.role},
                    {"is_super_admin", u.is_super_admin}
                }},
                {"system", systemObj}
            };
            sendJson(res, resp);
        } else {
            json resp = {
                {"success", true},
                {"authenticated", false},
                {"system", systemObj}
            };
            sendJson(res, resp);
        }
        return;
    }

    // 1.2 Action: login (bằng username hoặc user_code + mật khẩu Bcrypt)
    if (action == "login") {
        std::string username = BodyParser::getParam(req, body, "username");
        if (username.empty()) username = BodyParser::getParam(req, body, "user_code");
        std::string password = BodyParser::getParam(req, body, "password");

        if (username.empty() || password.empty()) {
            sendErrorCode(res, "AUTH_MISSING_CREDENTIALS", "Vui lòng nhập tên đăng nhập và mật khẩu!", json::object(), 400);
            return;
        }

        std::string clientIp = req.get_header_value("X-Forwarded-For");
        if (clientIp.empty()) clientIp = req.remote_addr;
        if (clientIp.empty()) clientIp = "127.0.0.1";
        std::string lowerU = username;
        std::transform(lowerU.begin(), lowerU.end(), lowerU.begin(), ::tolower);
        std::string rlKey = clientIp + ":" + lowerU;
        int retryAfter = 0;
        if (SaleApp::Security::RateLimiter::instance().isLocked("slave_auth", rlKey, retryAfter)) {
            sendJson(res, {
                {"success", false},
                {"code", "AUTH_RATE_LIMITED"},
                {"retry_after", retryAfter},
                {"message", "Đăng nhập sai quá 5 lần. Vui lòng thử lại sau " + std::to_string(retryAfter) + " giây."}
            }, 429);
            return;
        }

        auto result = auth.login(username, password);
        if (result.value("success", false)) {
            SaleApp::Security::RateLimiter::instance().clearFailures("slave_auth", rlKey);
            if (result.contains("user") && result["user"].contains("id")) {
                ensureStaffCheckIn(db, result["user"]["id"].get<int64_t>(), req.get_header_value("User-Agent"), false, req.remote_addr);
            }
            std::string token = result.value("token", "");
            res.headers.emplace("Set-Cookie", AuthService::formatCookie("pos_token", token));
            res.headers.emplace("Set-Cookie", AuthService::formatCookie("PHPSESSID", token));
            sendJson(res, result);
        } else {
            SaleApp::Security::RateLimiter::instance().recordFailure("slave_auth", rlKey, 5, 300, 300);
            if (!result.contains("code")) result["code"] = "AUTH_INVALID_CREDENTIALS";
            sendJson(res, result, 401);
        }
        return;
    }

    if (action == "change_my_pin") {
        auto userOpt = auth.authenticate(req);
        if (!userOpt.has_value()) {
            sendErrorCode(res, "AUTH_REQUIRED", "Chưa đăng nhập!", json::object(), 401);
            return;
        }
        std::string newPin = BodyParser::getParam(req, body, "new_pin");
        if (!CyberNexus::PinVault::isValidPin6(newPin)) {
            sendErrorCode(res, "AUTH_INVALID_PIN6", "Mã PIN mới phải gồm đúng 6 chữ số!", json::object(), 400);
            return;
        }
        auto uRow = db.queryRow("SELECT default_pin_sha256 FROM users WHERE id = :id", {{":id", userOpt->id}});
        std::string defSha = uRow.is_null() ? "" : uRow.value("default_pin_sha256", "");
        if (!defSha.empty() && AuthService::sha256(newPin) == defSha) {
            sendErrorCode(res, "AUTH_PIN_SAME_AS_DEFAULT", "Không được phép đặt mã PIN mới trùng với PIN mặc định 6 số ban đầu!", json::object(), 400);
            return;
        }
        db.execute("UPDATE users SET pin_code = :p, pin_must_change = 0 WHERE id = :id",
                   {{":p", newPin}, {":id", userOpt->id}});
        sendJson(res, {{"success", true}, {"code", "AUTH_PIN_UPDATED"}, {"message", "Đã cập nhật mã PIN 6 số mới thành công!"}});
        return;
    }

    // 1.3 Action: pin_login (hoặc login_pin cho thu ngân / nhân viên phục vụ)
    if (action == "pin_login" || action == "login_pin") {
        std::string pin = BodyParser::getParam(req, body, "pin_code");
        if (pin.empty()) pin = BodyParser::getParam(req, body, "pin");

        if (!CyberNexus::PinVault::isValidPin6(pin)) {
            sendErrorCode(res, "AUTH_INVALID_PIN6", "Vui lòng nhập đúng mã PIN 6 chữ số!", json::object(), 400);
            return;
        }

        std::string clientIp = req.get_header_value("X-Forwarded-For");
        if (clientIp.empty()) clientIp = req.remote_addr;
        if (clientIp.empty()) clientIp = "127.0.0.1";
        std::string deviceUuid = BodyParser::getParam(req, body, "device_uuid");
        std::string deviceLabel = BodyParser::getParam(req, body, "device_label");
        int retryAfter = 0;
        if (SaleApp::Security::RateLimiter::instance().isLocked("slave_pin", clientIp, retryAfter) ||
            (!deviceUuid.empty() && SaleApp::Security::RateLimiter::instance().isLocked("slave_pin_dev", deviceUuid, retryAfter))) {
            sendJson(res, {
                {"success", false},
                {"code", "AUTH_RATE_LIMITED"},
                {"retry_after", retryAfter},
                {"message", "Nhập sai PIN quá 5 lần. Vui lòng thử lại sau " + std::to_string(retryAfter) + " giây."}
            }, 429);
            return;
        }

        auto result = auth.loginPin(pin);
        if (result.value("success", false)) {
            // [FACEID-APP-08] Bắt buộc dùng FaceID trên App Mobile (/staff) nếu nhân viên đã có mẫu FaceID (trừ khi Admin bật allow_pin_fallback)
            bool isMobileStaff = (BodyParser::getParam(req, body, "mobile_staff") == "1");
            if (result.contains("user") && result["user"].contains("id")) {
                int64_t uid = result["user"]["id"].get<int64_t>();
                if (isMobileStaff) {
                    try {
                        auto fp = db.queryRow("SELECT id, COALESCE(allow_pin_fallback, 0) AS allow_pin FROM staff_face_profiles WHERE user_id = :uid LIMIT 1", {{":uid", uid}});
                        if (!fp.is_null() && fp.contains("id") && !fp["id"].is_null() && fp.value("allow_pin", 0) == 0) {
                            sendJson(res, {
                                {"success", false},
                                {"code", "FACEID_REQUIRED"},
                                {"message", "Tài khoản này đã đăng ký FaceID — bắt buộc đăng nhập bằng FaceID! (Liên hệ Admin mở khóa tạm nếu hỏng camera)"}
                            }, 403);
                            return;
                        }
                    } catch (...) {}
                }
                if (!deviceUuid.empty()) {
                    std::string devMsg;
                    if (!SaleApp::Backend::SlaveMobileStaff::verifyOrBindStaffDevice(db, uid, deviceUuid, deviceLabel, clientIp, devMsg)) {
                        sendJson(res, {
                            {"success", false},
                            {"code", "DEVICE_PENDING_APPROVAL"},
                            {"message", devMsg}
                        }, 403);
                        return;
                    }
                }
            }
            SaleApp::Security::RateLimiter::instance().clearFailures("slave_pin", clientIp);
            if (!deviceUuid.empty()) SaleApp::Security::RateLimiter::instance().clearFailures("slave_pin_dev", deviceUuid);
            if (result.contains("user") && result["user"].contains("id")) {
                ensureStaffCheckIn(db, result["user"]["id"].get<int64_t>(), req.get_header_value("User-Agent"), false, req.remote_addr);
            }
            std::string token = result.value("token", "");
            res.headers.emplace("Set-Cookie", AuthService::formatCookie("pos_token", token));
            res.headers.emplace("Set-Cookie", AuthService::formatCookie("PHPSESSID", token));
            sendJson(res, result);
        } else {
            SaleApp::Security::RateLimiter::instance().recordFailure("slave_pin", clientIp, 5, 300, 300);
            if (!deviceUuid.empty()) SaleApp::Security::RateLimiter::instance().recordFailure("slave_pin_dev", deviceUuid, 5, 300, 300);
            sendJson(res, result, 401);
        }
        return;
    }

    if (action == "change_my_pin") {
        auto userOpt = auth.authenticate(req);
        if (!userOpt.has_value()) {
            sendJson(res, {{"success", false}, {"message", "Chưa đăng nhập!"}}, 401);
            return;
        }
        std::string newPin = BodyParser::getParam(req, body, "new_pin");
        if (!CyberNexus::PinVault::isValidPin6(newPin)) {
            sendJson(res, {{"success", false}, {"message", "Mã PIN mới phải gồm đúng 6 chữ số!"}}, 400);
            return;
        }
        auto uRow = db.queryRow("SELECT default_pin_sha256 FROM users WHERE id = :id", {{":id", userOpt->id}});
        std::string defSha = uRow.is_null() ? "" : uRow.value("default_pin_sha256", "");
        if (!defSha.empty() && AuthService::sha256(newPin) == defSha) {
            sendJson(res, {{"success", false}, {"message", "Không được phép đặt mã PIN mới trùng với PIN mặc định 6 số ban đầu!"}}, 400);
            return;
        }
        db.execute("UPDATE users SET pin_code = :p, pin_must_change = 0 WHERE id = :id",
                   {{":p", newPin}, {":id", userOpt->id}});
        sendJson(res, {{"success", true}, {"message", "Đã cập nhật mã PIN 6 số mới thành công!"}});
        return;
    }

    // 1.4 Action: heartbeat (duy trì trạng thái online & tính giờ làm việc)
    if (action == "heartbeat") {
        auto userOpt = auth.authenticate(req);
        if (!userOpt.has_value()) {
            sendJson(res, {{"success", false}, {"authenticated", false}, {"message", "Chưa đăng nhập hoặc phiên đã hết hạn!"}}, 401);
            return;
        }

        std::string token = auth.extractToken(req);
        auth.touchSession(token);
        autoProcessShifts(db);
        ensureStaffCheckIn(db, userOpt->id, req.get_header_value("User-Agent"), true, req.remote_addr);

        sendJson(res, {
            {"success", true},
            {"online", true},
            {"timestamp", getCurrentTimestamp()},
            {"user_id", userOpt->id}
        });
        return;
    }

    // 1.5 Action: logout (hủy phiên & xóa cookie + chốt checkout ca đang mở)
    if (action == "logout") {
        auto userOpt = auth.authenticate(req);
        if (userOpt.has_value()) {
            std::string nowTs = getCurrentTimestamp();
            json openRows = db.query("SELECT id FROM attendances WHERE user_id = :uid AND status = 'working'", {{":uid", userOpt->id}});
            for (const auto& r : openRows) {
                closeStaffAttendance(db, r.value("id", static_cast<int64_t>(0)), nowTs, "Check-out khi đăng xuất");
            }
            db.execute("UPDATE users SET is_online = 0 WHERE id = :id", {{":id", userOpt->id}});
        }
        std::string token = auth.extractToken(req);
        auth.destroySession(token);

        res.set_header("Set-Cookie", AuthService::formatClearCookie("pos_token"));
        res.set_header("Set-Cookie", AuthService::formatClearCookie("PHPSESSID"));
        res.set_header("Set-Cookie", AuthService::formatClearCookie("pos_remember"));

        sendJson(res, {{"success", true}, {"message", "Đã đăng xuất thành công!"}});
        return;
    }

    // 1.6 Action: create_owner_qr (Khởi tạo mã QR đăng nhập cho Chủ Quán)
    if (action == "create_owner_qr") {
        auto now = std::chrono::system_clock::now();
        int64_t ts = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
        std::string raw = std::to_string(ts) + "-" + std::to_string(std::rand());
        std::string qrToken = "OWNER-QR-" + AuthService::sha256(raw).substr(0, 16);

        {
            std::lock_guard<std::mutex> lock(s_qrLoginMutex);
            // Dọn dẹp token quá hạn (> 3 phút)
            for (auto it = s_pendingQrLogins.begin(); it != s_pendingQrLogins.end(); ) {
                auto diff = std::chrono::duration_cast<std::chrono::seconds>(now - it->second.createdAt).count();
                if (diff > 180) it = s_pendingQrLogins.erase(it);
                else ++it;
            }
            s_pendingQrLogins[qrToken] = {qrToken, now, false, {}};
        }

        sendJson(res, {
            {"success", true},
            {"qr_token", qrToken},
            {"expires_in", 120},
            {"message", "Đã tạo mã QR đăng nhập Chủ Quán"}
        });
        return;
    }

    // 1.7 Action: check_owner_qr (Kiểm tra xem Chủ Quán đã duyệt trên App/Điện thoại chưa)
    if (action == "check_owner_qr") {
        std::string qrToken = BodyParser::getParam(req, body, "qr_token");
        if (qrToken.empty()) {
            sendError(res, "Thiếu tham số qr_token", 400);
            return;
        }

        std::lock_guard<std::mutex> lock(s_qrLoginMutex);
        auto it = s_pendingQrLogins.find(qrToken);
        if (it == s_pendingQrLogins.end()) {
            sendJson(res, {{"success", false}, {"expired", true}, {"message", "Mã QR không tồn tại hoặc đã hết hạn"}}, 404);
            return;
        }

        auto now = std::chrono::system_clock::now();
        auto diff = std::chrono::duration_cast<std::chrono::seconds>(now - it->second.createdAt).count();
        if (diff > 120) {
            s_pendingQrLogins.erase(it);
            sendJson(res, {{"success", false}, {"expired", true}, {"message", "Mã QR đã hết hạn, vui lòng lấy mã mới"}}, 410);
            return;
        }

        if (it->second.approved) {
            // Đã được duyệt thành công bởi Chủ Quán
            SessionUser u = it->second.user;
            s_pendingQrLogins.erase(it);

            std::string sessionToken = auth.createSession(u);
            res.set_header("Set-Cookie", AuthService::formatCookie("pos_token", sessionToken));
            res.set_header("Set-Cookie", AuthService::formatCookie("PHPSESSID", sessionToken));

            sendJson(res, {
                {"success", true},
                {"approved", true},
                {"token", sessionToken},
                {"user", {
                    {"id", u.id},
                    {"username", u.username},
                    {"fullname", u.fullname},
                    {"role", u.role},
                    {"is_super_admin", u.is_super_admin}
                }},
                {"message", "Xác thực Chủ Quán thành công!"}
            });
            return;
        }

        sendJson(res, {
            {"success", true},
            {"approved", false},
            {"remaining_seconds", 120 - diff},
            {"message", "Đang chờ Chủ Quán phê duyệt từ App"}
        });
        return;
    }

    // 1.8 Action: approve_owner_qr (Chủ Quán bấm phê duyệt trên App / Điện thoại hoặc nhập PIN bảo mật)
    if (action == "approve_owner_qr") {
        std::string qrToken = BodyParser::getParam(req, body, "qr_token");
        std::string pin = BodyParser::getParam(req, body, "pin");

        // Xác thực Chủ Quán: hoặc qua Session hiện tại (đã login trên App/Mobile), hoặc qua PIN 9999
        bool isAuthorized = false;
        SessionUser approvedUser;

        auto callerOpt = auth.authenticate(req);
        if (callerOpt.has_value() && (callerOpt->role == "admin" || callerOpt->is_super_admin)) {
            isAuthorized = true;
            approvedUser = *callerOpt;
        } else if (pin == "9999") {
            auto ownerRow = db.queryRow("SELECT * FROM users WHERE role = 'admin' LIMIT 1");
            if (!ownerRow.is_null()) {
                approvedUser.id = ownerRow.value("id", 1);
                approvedUser.username = ownerRow.value("username", "admin");
                approvedUser.fullname = ownerRow.value("fullname", "Chủ Quán");
                approvedUser.role = "admin";
                approvedUser.is_super_admin = true;
                isAuthorized = true;
            } else {
                approvedUser.id = 1;
                approvedUser.username = "admin";
                approvedUser.fullname = "Chủ Quán";
                approvedUser.role = "admin";
                approvedUser.is_super_admin = true;
                isAuthorized = true;
            }
        }

        if (!isAuthorized) {
            sendError(res, "Chỉ Chủ Quán (Mã PIN 9999 hoặc App Quản Trị) mới có quyền duyệt!", 403);
            return;
        }

        std::lock_guard<std::mutex> lock(s_qrLoginMutex);
        auto it = s_pendingQrLogins.find(qrToken);
        if (it == s_pendingQrLogins.end()) {
            sendError(res, "Mã QR đã hết hạn hoặc không tồn tại", 404);
            return;
        }

        it->second.approved = true;
        it->second.user = approvedUser;

        sendJson(res, {
            {"success", true},
            {"message", "Đã phê duyệt đăng nhập Chủ Quán thành công!"}
        });
        return;
    }

    sendError(res, "Hành động (Action) không hợp lệ: " + action, 400);
}

// ==========================================
// 2. CATEGORIES HANDLER (GIAI ĐOẠN 2 - BƯỚC 2.1)
// ==========================================
void ApiHandlers::handleCategories(const httplib::Request& req, httplib::Response& res) {
    auto& db = Database::instance();
    Dot6Handlers::ensureDot6Schema(db);
    json body = parseBody(req);
    std::string action = getAction(req, body);

    // 1. GET: List all categories with product_count
    if (req.method == "GET" && action.empty()) {
        std::string sql = R"(
            SELECT c.*, COUNT(p.id) as product_count 
            FROM categories c 
            LEFT JOIN products p ON c.id = p.category_id AND p.status = 'active'
            WHERE c.status = 'active'
            GROUP BY c.id 
            ORDER BY c.sort_order ASC, c.id ASC
        )";
        json list = db.query(sql);
        sendJson(res, {{"success", true}, {"data", list}});
        return;
    }

    // Check auth for write actions (Admin required)
    auto userOpt = AuthService::instance().authenticate(req);
    if (!userOpt.has_value() || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
        sendJson(res, {{"success", false}, {"message", "Bạn không có quyền thực hiện thao tác này (yêu cầu Admin)!"}}, 403);
        return;
    }

    // 2. POST: Add Category
    if (action.empty() || action == "add") {
        std::string name = BodyParser::getParam(req, body, "name");
        std::string icon = BodyParser::getParam(req, body, "icon", "coffee");
        int sortOrder = 0;
        try {
            std::string soStr = BodyParser::getParam(req, body, "sort_order", "0");
            sortOrder = std::stoi(soStr);
        } catch (...) {}

        if (name.empty()) {
            sendJson(res, {{"success", false}, {"message", "Tên nhóm hàng không được để trống!"}}, 400);
            return;
        }

        int64_t id = db.execute(
            "INSERT INTO categories (name, icon, sort_order, status) VALUES (:name, :icon, :sort_order, 'active')",
            {{":name", name}, {":icon", icon}, {":sort_order", sortOrder}}
        );

        sendJson(res, {{"success", true}, {"message", "Thêm nhóm hàng thành công!"}, {"id", id}});
        return;
    }

    // 3. POST / PUT: Update Category
    if (action == "update") {
        int64_t id = 0;
        try { id = std::stoll(BodyParser::getParam(req, body, "id", "0")); } catch (...) {}
        std::string name = BodyParser::getParam(req, body, "name");
        std::string icon = BodyParser::getParam(req, body, "icon", "coffee");
        int sortOrder = 0;
        try { sortOrder = std::stoi(BodyParser::getParam(req, body, "sort_order", "0")); } catch (...) {}

        if (id <= 0 || name.empty()) {
            sendJson(res, {{"success", false}, {"message", "Dữ liệu cập nhật nhóm hàng không hợp lệ!"}}, 400);
            return;
        }

        db.execute(
            "UPDATE categories SET name = :name, icon = :icon, sort_order = :sort_order WHERE id = :id",
            {{":name", name}, {":icon", icon}, {":sort_order", sortOrder}, {":id", id}}
        );

        sendJson(res, {{"success", true}, {"message", "Cập nhật nhóm hàng thành công!"}});
        return;
    }

    // 4. POST / DELETE: Delete Category
    if (action == "delete") {
        int64_t id = 0;
        try { id = std::stoll(BodyParser::getParam(req, body, "id", "0")); } catch (...) {}
        if (id <= 0) {
            sendJson(res, {{"success", false}, {"message", "Mã nhóm hàng không hợp lệ!"}}, 400);
            return;
        }

        // Check if there are active products
        auto checkVal = db.queryScalar(
            "SELECT COUNT(*) FROM products WHERE category_id = :id AND status = 'active'",
            {{":id", id}}
        );
        int64_t activeCount = checkVal.is_number() ? checkVal.get<int64_t>() : 0;
        if (activeCount > 0) {
            sendJson(res, {{"success", false}, {"message", "Không thể xóa nhóm hàng đang có món ăn/sản phẩm!"}}, 400);
            return;
        }

        db.execute("DELETE FROM categories WHERE id = :id", {{":id", id}});
        sendJson(res, {{"success", true}, {"message", "Đã xóa nhóm hàng!"}});
        return;
    }

    sendJson(res, {{"success", false}, {"message", "Yêu cầu không hợp lệ!"}}, 400);
}

// ==========================================
// 3. PRODUCTS HANDLER (GIAI ĐOẠN 2 - BƯỚC 2.2 & 2.3)
// ==========================================
void ApiHandlers::handleProducts(const httplib::Request& req, httplib::Response& res) {
    auto& db = Database::instance();
    Dot6Handlers::ensureDot6Schema(db);
    json body = parseBody(req);
    std::string action = getAction(req, body);

    // 1. GET: Fetch Products with filters (Bước 2.2)
    if (req.method == "GET" && action.empty()) {
        std::string sql = R"(
            SELECT p.*, c.name as category_name 
            FROM products p
            LEFT JOIN categories c ON p.category_id = c.id
            WHERE 1=1
        )";
        std::vector<std::pair<std::string, json>> params;

        if (BodyParser::hasParam(req, body, "category_id")) {
            try {
                int catId = std::stoi(BodyParser::getParam(req, body, "category_id"));
                if (catId > 0) {
                    sql += " AND p.category_id = :category_id";
                    params.push_back({":category_id", catId});
                }
            } catch (...) {}
        }

        std::string search = BodyParser::getParam(req, body, "q");
        if (search.empty()) search = BodyParser::getParam(req, body, "search");
        if (!search.empty()) {
            sql += " AND (p.name LIKE :search OR p.code LIKE :search)";
            params.push_back({":search", "%" + search + "%"});
        }

        if (BodyParser::hasParam(req, body, "is_topping")) {
            try {
                int isTop = std::stoi(BodyParser::getParam(req, body, "is_topping"));
                sql += " AND p.is_topping = :is_topping";
                params.push_back({":is_topping", isTop});
            } catch (...) {}
        }

        std::string status = BodyParser::getParam(req, body, "status");
        if (!status.empty()) {
            sql += " AND p.status = :status";
            params.push_back({":status", status});
        }

        sql += " ORDER BY p.id ASC";

        json products = db.query(sql, params);

        // Security: Giấu cost_price nếu người gọi không phải Admin
        auto userOpt = AuthService::instance().authenticate(req);
        bool isAdmin = userOpt.has_value() && (userOpt->role == "admin" || userOpt->is_super_admin);
        if (!isAdmin) {
            for (auto& item : products) {
                if (item.contains("cost_price")) {
                    item.erase("cost_price");
                }
            }
        }

        sendJson(res, {{"success", true}, {"data", products}});
        return;
    }

    // Step 2.3: Toggle Status (active <-> locked) - Cho phép Admin, Bếp và Thu ngân
    if (action == "toggle_status" || action == "toggle_lock") {
        auto userOpt = AuthService::instance().authenticate(req);
        std::string uName = userOpt.has_value() ? userOpt->fullname : "Nhân viên";
        std::string uRole = userOpt.has_value() ? userOpt->role : "kitchen";
        int64_t uId = userOpt.has_value() ? userOpt->id : 1;

        int64_t id = 0;
        try { id = std::stoll(BodyParser::getParam(req, body, "id", "0")); } catch (...) {}
        if (id <= 0) {
            sendJson(res, {{"success", false}, {"message", "Mã mặt hàng không hợp lệ!"}}, 400);
            return;
        }

        auto prodRow = db.queryRow("SELECT * FROM products WHERE id = :id", {{":id", id}});
        if (prodRow.is_null()) {
            sendJson(res, {{"success", false}, {"message", "Mặt hàng không tồn tại!"}}, 404);
            return;
        }

        std::string prodName = prodRow.value("name", "");
        std::string prodCode = prodRow.value("code", "");
        std::string curStatus = prodRow.value("status", "active");

        std::string forceStatus = BodyParser::getParam(req, body, "status");
        std::string newStatus;
        if (forceStatus == "active" || forceStatus == "locked") {
            newStatus = forceStatus;
        } else {
            newStatus = (curStatus == "active") ? "locked" : "active";
        }

        db.execute("UPDATE products SET status = :st WHERE id = :id", {{":st", newStatus}, {":id", id}});

        bool isLocked = (newStatus == "locked");
        std::string notifTitle = isLocked ? ("TẠM KHÓA MÓN: " + prodName) : ("MỞ BÁN LẠI: " + prodName);
        std::string notifMsg = isLocked 
            ? ("Món '" + prodName + "' (" + prodCode + ") đã bị TẠM KHÓA trên thực đơn (Báo hết hàng bởi " + uName + ").")
            : ("Món '" + prodName + "' (" + prodCode + ") đã được MỞ BÁN LẠI trên thực đơn bởi " + uName + ".");

        // Thông báo chuông cho nhân viên quầy và phục vụ (kèm key/params i18n)
        ensureNotifI18nSchema(db);
        std::string nTitleKey = isLocked ? "notif.product_locked_title" : "notif.product_unlocked_title";
        std::string nMsgKey = isLocked ? "notif.product_locked_msg" : "notif.product_unlocked_msg";
        json nParams = {{"product", prodName}, {"code", prodCode}, {"user", uName}};
        db.execute(R"(
            INSERT INTO app_notifications (type, order_id, table_code, title, message, title_key, msg_key, msg_params_json, is_read_waiter, is_read_cashier, created_at)
            VALUES (:type, 0, 'THỰC ĐƠN', :title, :message, :tk, :mk, :mp, 0, 0, datetime('now'))
        )", {
            {":type", isLocked ? "product_locked" : "product_unlocked"},
            {":title", notifTitle},
            {":message", notifMsg},
            {":tk", nTitleKey},
            {":mk", nMsgKey},
            {":mp", nParams.dump()}
        });

        // Ghi nhật ký bếp (kitchen_service_logs)
        db.execute(R"(
            INSERT INTO kitchen_service_logs (order_id, order_code, table_code, action, action_label, user_id, user_name, user_role, note, created_at)
            VALUES (0, 'MENU', 'THỰC ĐƠN', :action, :label, :uid, :uname, :urole, :note, datetime('now'))
        )", {
            {":action", isLocked ? "lock_product" : "unlock_product"},
            {":label", isLocked ? "Tạm khóa món (Hết hàng)" : "Mở bán lại món"},
            {":uid", uId},
            {":uname", uName},
            {":urole", uRole},
            {":note", notifMsg}
        });

        // Ghi nhật ký Kiểm toán nội bộ (audit_logs)
        try {
            db.execute(R"(
                INSERT INTO audit_logs (action_code, action_label, severity, order_id, order_code, table_code, amount_impact, reason, user_id, user_name, user_role, details, created_at)
                VALUES (:acode, :albl, 'INFO', 0, :pcode, 'THỰC ĐƠN', 0, :rsn, :uid, :uname, :urole, :dtl, :cat)
            )", {
                {":acode", isLocked ? "LOCK_PRODUCT_86" : "UNLOCK_PRODUCT_86"},
                {":albl", isLocked ? ("Báo hết món (86): " + prodName) : ("Mở bán lại món: " + prodName)},
                {":pcode", prodCode},
                {":rsn", isLocked ? "Bếp/Quầy báo tạm hết nguyên liệu" : "Bếp/Quầy mở bán trở lại"},
                {":uid", uId},
                {":uname", uName},
                {":urole", uRole},
                {":dtl", notifMsg},
                {":cat", getCurrentTimestamp()}
            });
        } catch (...) {}

        sendJson(res, {
            {"success", true},
            {"message", isLocked ? ("Đã tạm khóa món '" + prodName + "' (Báo hết hàng)!") : ("Đã mở bán lại món '" + prodName + "'!")},
            {"product_id", id},
            {"product_name", prodName},
            {"status", newStatus}
        });
        return;
    }

    // Check Admin cho CRUD món ăn
    auto userOpt = AuthService::instance().authenticate(req);
    if (!userOpt.has_value() || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
        sendJson(res, {{"success", false}, {"message", "Bạn không có quyền thực hiện thao tác này (yêu cầu Admin)!"}}, 403);
        return;
    }

    auto saveDishImageToUploads = [&](const std::string& rawB64OrDataUri, const std::string& nameHint,
                                      const std::string& mimeHint, int64_t prodId,
                                      std::string& webUrlOut, std::string& errOut) -> bool {
        std::string mime = mimeHint.empty() ? "image/jpeg" : mimeHint;
        std::string pureB64 = rawB64OrDataUri;
        if (rawB64OrDataUri.rfind("data:", 0) == 0) {
            SaleApp::AI::parseDataUriImage(rawB64OrDataUri, mime, pureB64);
        }
        std::string imgBytes = SaleApp::AI::base64Decode(pureB64);
        if (imgBytes.empty()) {
            errOut = "Dữ liệu ảnh không hợp lệ!";
            return false;
        }
        std::string extHint = (mime.find("jpeg") != std::string::npos || mime.find("jpg") != std::string::npos) ? ".jpg" : ((mime.find("webp") != std::string::npos) ? ".webp" : ".png");
        auto vImg = SaleApp::Security::UploadGuard::validate(imgBytes, "dish" + extHint, SaleApp::Security::UploadKind::Image);
        if (!vImg.ok) {
            errOut = vImg.error;
            return false;
        }
        std::string saveName = SaleApp::Security::UploadGuard::makeRandomUuidName("dish", vImg.ext);
        namespace fs = std::filesystem;
        fs::path targetDir = SaleApp::Config::AppConfig::instance().getUploadsDir() / "products";
        fs::path fullPath;
        if (!SaleApp::Security::UploadGuard::writeSafeFile(targetDir, saveName, imgBytes, fullPath, errOut)) {
            return false;
        }
        webUrlOut = "uploads/products/" + saveName;
        if (prodId > 0) {
            db.execute("UPDATE products SET image = :img WHERE id = :id", {{":img", webUrlOut}, {":id", prodId}});
        }
        return true;
    };

    // 1.5 AI Tạo Ảnh Món Ăn Tự Động (ai_dish_studio) — ưu tiên Master AI Proxy bảo mật
    if (action == "ai_generate_dish_image") {
        if (!requireModule(res, "ai_dish_studio", "AI Tạo Ảnh Món Ăn Tự Động")) return;
        std::string name = BodyParser::getParam(req, body, "name");
        std::string catName = BodyParser::getParam(req, body, "category_name");
        std::string styleTone = BodyParser::getParam(req, body, "style_tone", "bright");
        std::string passedKey = BodyParser::getParam(req, body, "gemini_api_key");
        int64_t id = 0;
        try { id = std::stoll(BodyParser::getParam(req, body, "id", "0")); } catch (...) {}
        if (name.empty()) {
            sendError(res, "Vui lòng nhập tên món ăn!", 400);
            return;
        }

        std::string imgB64, mime, modelUsed, err, localErr;
        std::string localKey = resolveGeminiApiKey(db, passedKey);
        bool generatedLocally = false;
        if (!localKey.empty()) {
            std::string prompt = SaleApp::AI::buildDishImagePrompt(name, catName, styleTone);
            generatedLocally = SaleApp::AI::geminiGenerateImageBase64(localKey, prompt, imgB64, mime, modelUsed, localErr);
        }
        if (!generatedLocally) {
            json proxyResp;
            if (!callMasterAiProxy({{"action", "generate_dish_image"}, {"name", name}, {"category_name", catName}, {"style_tone", styleTone}}, proxyResp, err)) {
                sendError(res, localErr.empty() ? err : (err + " (" + localErr + ")"), 502);
                return;
            }
            imgB64 = proxyResp.value("image_base64", "");
            mime = proxyResp.value("mime_type", "image/png");
            modelUsed = proxyResp.value("ai_engine", "CyberNexus Master AI");
        }

        std::string webUrl, saveErr;
        if (!saveDishImageToUploads(imgB64, name, mime, id, webUrl, saveErr)) {
            sendError(res, saveErr, 500);
            return;
        }
        sendJson(res, {
            {"success", true},
            {"image_url", webUrl},
            {"ai_engine", modelUsed},
            {"message", "AI (" + modelUsed + ") đã tạo ảnh món ăn thành công!"}
        });
        return;
    }

    if (action == "upload_image") {
        std::string b64 = BodyParser::getParam(req, body, "image_base64");
        int64_t prodId = 0;
        try { prodId = std::stoll(BodyParser::getParam(req, body, "product_id", "0")); } catch (...) {}
        if (b64.empty()) {
            sendError(res, "Thiếu dữ liệu ảnh upload!", 400);
            return;
        }
        std::string webUrl, saveErr;
        if (!saveDishImageToUploads(b64, "upload_" + std::to_string(prodId), "image/jpeg", prodId, webUrl, saveErr)) {
            sendError(res, saveErr, 400);
            return;
        }
        sendJson(res, {
            {"success", true},
            {"image_url", webUrl},
            {"message", "Đã lưu và đồng bộ ảnh món ăn chuẩn 4:3 thành công!"}
        });
        return;
    }

    if (action == "search_dish_images") {
        std::string name = BodyParser::getParam(req, body, "name");
        std::string catName = BodyParser::getParam(req, body, "category_name");
        std::string styleTone = BodyParser::getParam(req, body, "style_tone", "bright");
        std::string customQuery = BodyParser::getParam(req, body, "custom_query");
        int page = 0;
        try { page = std::stoi(BodyParser::getParam(req, body, "page", "0")); } catch (...) {}
        if (name.empty() && customQuery.empty()) {
            sendError(res, "Vui lòng nhập tên món ăn để tìm ảnh!", 400);
            return;
        }
        json proxyResp;
        std::string err;
        bool masterUnreachable = false;
        if (!callMasterAiProxy({{"action", "search_dish_images"}, {"name", name}, {"category_name", catName}, {"style_tone", styleTone}, {"page", page}, {"custom_query", customQuery}}, proxyResp, err, &masterUnreachable)) {
            if (masterUnreachable) {
                std::vector<SaleApp::AI::FoodImageCandidate> candidates;
                std::string directErr;
                if (SaleApp::AI::searchFoodImagesBing(name, catName, styleTone, candidates, directErr, page, customQuery)) {
                    json arr = json::array();
                    for (const auto& c : candidates) {
                        arr.push_back({{"thumb_url", c.thumbUrl}, {"full_url", c.fullUrl}});
                    }
                    sendJson(res, {{"success", true}, {"candidates", arr}, {"source", "slave_direct"}});
                    return;
                }
                sendError(res, "Master ngoại tuyến & tìm ảnh trực tiếp thất bại: " + directErr, 502);
                return;
            }
            sendError(res, err, 502);
            return;
        }
        sendJson(res, proxyResp);
        return;
    }

    if (action == "fetch_dish_image") {
        std::string fullUrl = BodyParser::getParam(req, body, "full_url");
        std::string thumbUrl = BodyParser::getParam(req, body, "thumb_url");
        std::string ssrfReason;
        if (!fullUrl.empty() && SaleApp::Security::isPrivateOrLocalUrl(fullUrl, &ssrfReason)) {
            sendError(res, "Từ chối URL nội bộ (SSRF): " + ssrfReason, 400);
            return;
        }
        if (!thumbUrl.empty() && SaleApp::Security::isPrivateOrLocalUrl(thumbUrl, &ssrfReason)) {
            sendError(res, "Từ chối Thumbnail URL nội bộ (SSRF): " + ssrfReason, 400);
            return;
        }
        json proxyResp;
        std::string err;
        bool masterUnreachable = false;
        if (!callMasterAiProxy({{"action", "fetch_dish_image"}, {"full_url", fullUrl}, {"thumb_url", thumbUrl}}, proxyResp, err, &masterUnreachable)) {
            if (masterUnreachable) {
                std::string imgB64, mime, directErr;
                bool ok = (!fullUrl.empty() && SaleApp::AI::fetchImageAsBase64(fullUrl, imgB64, mime, directErr));
                if (!ok && !thumbUrl.empty() && thumbUrl != fullUrl) {
                    ok = SaleApp::AI::fetchImageAsBase64(thumbUrl, imgB64, mime, directErr);
                }
                if (ok && !imgB64.empty()) {
                    sendJson(res, {
                        {"success", true},
                        {"data_url", "data:" + mime + ";base64," + imgB64},
                        {"source", "slave_direct"}
                    });
                    return;
                }
                sendError(res, "Master ngoại tuyến & tải ảnh trực tiếp thất bại: " + (directErr.empty() ? err : directErr), 502);
                return;
            }
            sendError(res, err, 502);
            return;
        }
        std::string b64 = proxyResp.value("image_base64", "");
        std::string mime = proxyResp.value("mime_type", "image/jpeg");
        sendJson(res, {
            {"success", !b64.empty()},
            {"data_url", "data:" + mime + ";base64," + b64}
        });
        return;
    }

    // 2. POST: Add Product
    if (action.empty() || action == "add") {
        std::string code = BodyParser::getParam(req, body, "code");
        std::string name = BodyParser::getParam(req, body, "name");
        int64_t category_id = 1;
        try { category_id = std::stoll(BodyParser::getParam(req, body, "category_id", "1")); } catch (...) {}
        double sale_price = 0.0;
        try {
            std::string pStr = BodyParser::getParam(req, body, "sale_price");
            if (pStr.empty()) pStr = BodyParser::getParam(req, body, "price", "0");
            sale_price = std::stod(pStr);
        } catch (...) {}
        double cost_price = 0.0;
        try { cost_price = std::stod(BodyParser::getParam(req, body, "cost_price", "0")); } catch (...) {}
        std::string unit = BodyParser::getParam(req, body, "unit", "ly");
        int is_topping = 0;
        try { is_topping = std::stoi(BodyParser::getParam(req, body, "is_topping", "0")); } catch (...) {}
        std::string image = BodyParser::getParam(req, body, "image");
        if (image.empty()) image = BodyParser::getParam(req, body, "image_url");
        std::string description = BodyParser::getParam(req, body, "description");

        if (name.empty()) {
            sendJson(res, {{"success", false}, {"message", "Tên món không được để trống!"}}, 400);
            return;
        }

        if (code.empty()) {
            auto countVal = db.queryScalar("SELECT COUNT(*) FROM products");
            int count = (countVal.is_number() ? countVal.get<int>() : 0) + 1;
            std::stringstream ss;
            ss << "SP" << std::setw(3) << std::setfill('0') << count;
            code = ss.str();
        }

        int64_t id = db.execute(R"(
            INSERT INTO products (code, name, category_id, sale_price, cost_price, unit, is_topping, image, description, status)
            VALUES (:code, :name, :cid, :price, :cost, :unit, :is_top, :img, :desc, 'active')
        )", {
            {":code", code}, {":name", name}, {":cid", category_id},
            {":price", sale_price}, {":cost", cost_price}, {":unit", unit},
            {":is_top", is_topping}, {":img", image}, {":desc", description}
        });

        sendJson(res, {{"success", true}, {"message", "Thêm món thành công!"}, {"id", id}});
        return;
    }

    // 3. POST: Update Product
    if (action == "update") {
        int64_t id = 0;
        try { id = std::stoll(BodyParser::getParam(req, body, "id", "0")); } catch (...) {}
        std::string name = BodyParser::getParam(req, body, "name");
        int64_t category_id = 1;
        try { category_id = std::stoll(BodyParser::getParam(req, body, "category_id", "1")); } catch (...) {}
        double sale_price = 0.0;
        try {
            std::string pStr = BodyParser::getParam(req, body, "sale_price");
            if (pStr.empty()) pStr = BodyParser::getParam(req, body, "price", "0");
            sale_price = std::stod(pStr);
        } catch (...) {}
        double cost_price = 0.0;
        try { cost_price = std::stod(BodyParser::getParam(req, body, "cost_price", "0")); } catch (...) {}
        std::string unit = BodyParser::getParam(req, body, "unit", "ly");
        std::string image = BodyParser::getParam(req, body, "image");
        if (image.empty()) image = BodyParser::getParam(req, body, "image_url");
        std::string description = BodyParser::getParam(req, body, "description");

        if (id <= 0 || name.empty()) {
            sendJson(res, {{"success", false}, {"message", "Dữ liệu cập nhật món không hợp lệ!"}}, 400);
            return;
        }

        db.execute(R"(
            UPDATE products 
            SET name = :name, category_id = :cid, sale_price = :price, cost_price = :cost, 
                unit = :unit, image = :img, description = :desc
            WHERE id = :id
        )", {
            {":id", id}, {":name", name}, {":cid", category_id},
            {":price", sale_price}, {":cost", cost_price}, {":unit", unit},
            {":img", image}, {":desc", description}
        });

        sendJson(res, {{"success", true}, {"message", "Cập nhật món thành công!"}});
        return;
    }

    // 4. POST: Delete Product
    if (action == "delete") {
        int64_t id = 0;
        try { id = std::stoll(BodyParser::getParam(req, body, "id", "0")); } catch (...) {}
        if (id <= 0) {
            sendJson(res, {{"success", false}, {"message", "Mã mặt hàng không hợp lệ!"}}, 400);
            return;
        }
        db.execute("UPDATE products SET status = 'deleted' WHERE id = :id", {{":id", id}});
        sendJson(res, {{"success", true}, {"message", "Đã xóa món ăn!"}});
        return;
    }

    sendJson(res, {{"success", false}, {"message", "Yêu cầu không hợp lệ!"}}, 400);
}

// ==========================================
// 4. TABLES & AREAS HANDLER (GIAI ĐOẠN 2 - BƯỚC 2.4)
// ==========================================
void ApiHandlers::handleTables(const httplib::Request& req, httplib::Response& res) {
    auto& db = Database::instance();
    ensureOrderWorkflowSchema(db);
    json body = parseBody(req);
    std::string action = getAction(req, body);
    if (Dot6Handlers::handleDot6Tables(action, req, res, db, body)) return;

    if (req.method == "GET" && action == "public_tables") {
        json rows = db.query(R"(
            SELECT t.id, t.code, t.name, t.area_type, COALESCE(t.i18n_json, '{}') as i18n_json,
                   CASE WHEN o.id IS NOT NULL THEN 'occupied' ELSE 'free' END as status
            FROM tables_areas t
            LEFT JOIN orders o ON o.id = COALESCE(
                (SELECT active_order.id FROM orders active_order WHERE active_order.id = t.active_order_id AND active_order.status = 'pending' LIMIT 1),
                (SELECT MAX(pending_order.id) FROM orders pending_order WHERE pending_order.table_id = t.id AND pending_order.status = 'pending')
            )
            ORDER BY t.sort_order ASC, t.id ASC
        )");
        sendJson(res, {{"success", true}, {"data", rows}});
        return;
    }

    // 1. GET: Fetch all tables with real-time active order info (Bước 2.4)
    if (req.method == "GET" && action.empty()) {
        // 1a. Auto-complete any order that meets all 3 factors (Cooking, Serving, Payment) and has no pending settlement delta
        db.execute(R"(
            UPDATE orders 
            SET status = 'completed', 
                completed_at = COALESCE(completed_at, paid_at, served_at, datetime('now'))
            WHERE status = 'pending' 
              AND (payment_status = 'paid' OR paid_at IS NOT NULL) 
              AND (kitchen_status = 'served' OR served_at IS NOT NULL)
              AND COALESCE(settlement_status, 'settled') = 'settled'
        )");

        // 1b. Auto-free tables that have no active pending order
        db.execute(R"(
            UPDATE tables_areas 
            SET status = 'free', active_order_id = NULL 
            WHERE id NOT IN (SELECT table_id FROM orders WHERE status = 'pending' AND table_id IS NOT NULL)
        )");

        // 1c. Fetch tables list
        std::string sql = R"(
            SELECT 
                t.id,
                t.code,
                t.name,
                t.area_type,
                COALESCE(t.i18n_json, '{}') as i18n_json,
                CASE WHEN o.id IS NOT NULL THEN 'occupied' ELSE 'free' END as status,
                o.id as active_order_id,
                COALESCE(o.guest_count, t.guest_count, 1) as guest_count,
                t.sort_order,
                t.created_at,
                o.id as order_id,
                o.order_code,
                o.customer_name,
                CASE WHEN o.kitchen_status = 'awaiting_waiter' THEN 1 ELSE 0 END as customer_order_pending,
                o.total_amount,
                o.subtotal,
                COALESCE(o.paid_amount, 0) as paid_amount,
                COALESCE(o.settlement_status, 'settled') as settlement_status,
                COALESCE(o.order_type, 'pos') as order_type,
                COALESCE(o.cancel_request_reason, '') as cancel_request_reason,
                o.kitchen_status,
                o.kitchen_ready_at,
                COALESCE(o.kitchen_sent_at, '') as kitchen_sent_at,
                COALESCE(o.rush_count, 0) as rush_count,
                COALESCE(o.last_rushed_at, '') as last_rushed_at,
                COALESCE(o.last_rushed_by, '') as last_rushed_by,
                COALESCE(o.remind_count, 0) as remind_count,
                CASE WHEN o.id IS NOT NULL THEN MAX(0, CAST((strftime('%s', 'now', 'localtime') - strftime('%s', COALESCE(NULLIF(o.kitchen_sent_at, ''), o.created_at))) / 60 AS INTEGER)) ELSE 0 END as kitchen_elapsed_minutes,
                CASE WHEN o.id IS NOT NULL AND o.kitchen_ready_at IS NOT NULL AND o.kitchen_ready_at != '' THEN MAX(0, CAST((strftime('%s', 'now', 'localtime') - strftime('%s', o.kitchen_ready_at)) / 60 AS INTEGER)) ELSE 0 END as waiter_elapsed_minutes,
                o.served_at,
                o.payment_status,
                o.paid_at,
                o.created_at as order_created_at,
                (SELECT COUNT(*) FROM order_items oi WHERE oi.order_id = o.id AND COALESCE(oi.cancel_status, 'none') NOT IN ('approved', 'out_of_stock')) as item_count,
                (SELECT COUNT(*) FROM order_items oi WHERE oi.order_id = o.id AND COALESCE(oi.cancel_status, 'none') = 'pending_kitchen') as pending_cancel_count,
                (SELECT COUNT(*) FROM order_alerts oa WHERE oa.order_id = o.id AND oa.is_ack = 0) as unread_alerts_count,
                (SELECT COUNT(*) FROM orders pending_orders WHERE pending_orders.table_id = t.id AND pending_orders.status = 'pending') as open_order_count
            FROM tables_areas t
            LEFT JOIN orders o ON o.id = COALESCE(
                (SELECT active_order.id FROM orders active_order WHERE active_order.id = t.active_order_id AND active_order.status = 'pending' LIMIT 1),
                (SELECT MAX(pending_order.id) FROM orders pending_order WHERE pending_order.table_id = t.id AND pending_order.status = 'pending')
            )
            ORDER BY t.sort_order ASC, t.id ASC
        )";

        ActiveSlaConfig slaCfg = getActiveSlaConfig(db);
        json tables = db.query(sql);

        // Group by area_type: 'MANG_VE' and 'TAI_QUAN'
        json grouped = {
            {"MANG_VE", json::array()},
            {"TAI_QUAN", json::array()}
        };

        for (auto& t : tables) {
            t["kitchen_sla_minutes"] = slaCfg.kitchenSla;
            t["waiter_sla_minutes"] = slaCfg.waiterSla;
            t["active_sla_label"] = slaCfg.label;
            t["is_peak_sla"] = slaCfg.isPeak;
            std::string area = t.value("area_type", "TAI_QUAN");
            if (!grouped.contains(area)) {
                grouped[area] = json::array();
            }
            grouped[area].push_back(t);
        }

        sendJson(res, {
            {"success", true},
            {"data", tables},
            {"grouped", grouped},
            {"active_sla", {
                {"kitchen_sla_minutes", slaCfg.kitchenSla},
                {"waiter_sla_minutes", slaCfg.waiterSla},
                {"label", slaCfg.label},
                {"is_peak", slaCfg.isPeak}
            }},
            {"qr_error", nullptr}
        });
        return;
    }

    // 2. POST: Switch Table (Chuyển bàn)
    if (action == "switch_table") {
        auto userOpt = AuthService::instance().authenticate(req);
        if (!userOpt.has_value()) {
            sendJson(res, {{"success", false}, {"message", "Chưa đăng nhập!"}}, 401);
            return;
        }

        int64_t fromTableId = 0, toTableId = 0;
        try { fromTableId = std::stoll(BodyParser::getParam(req, body, "from_table_id", "0")); } catch (...) {}
        try { toTableId = std::stoll(BodyParser::getParam(req, body, "to_table_id", "0")); } catch (...) {}

        if (fromTableId <= 0) {
            std::string fromCode = BodyParser::getParam(req, body, "from_table");
            if (!fromCode.empty()) {
                auto r = db.queryRow("SELECT id FROM tables_areas WHERE code = :c", {{":c", fromCode}});
                if (!r.is_null()) fromTableId = r.value("id", 0LL);
            }
        }
        if (toTableId <= 0) {
            std::string toCode = BodyParser::getParam(req, body, "to_table");
            if (!toCode.empty()) {
                auto r = db.queryRow("SELECT id FROM tables_areas WHERE code = :c", {{":c", toCode}});
                if (!r.is_null()) toTableId = r.value("id", 0LL);
            }
        }

        if (fromTableId <= 0 || toTableId <= 0 || fromTableId == toTableId) {
            sendJson(res, {{"success", false}, {"message", "Bàn nguồn và bàn đích không hợp lệ!"}}, 400);
            return;
        }

        auto fromTable = db.queryRow("SELECT * FROM tables_areas WHERE id = :id", {{":id", fromTableId}});
        if (fromTable.is_null() || fromTable.value("active_order_id", 0LL) <= 0) {
            sendJson(res, {{"success", false}, {"message", "Bàn nguồn không có hóa đơn đang mở!"}}, 400);
            return;
        }

        auto toTable = db.queryRow("SELECT * FROM tables_areas WHERE id = :id", {{":id", toTableId}});
        if (toTable.is_null()) {
            sendJson(res, {{"success", false}, {"message", "Bàn đích không tồn tại!"}}, 400);
            return;
        }

        if (toTable.value("status", "free") == "occupied" && toTable.value("active_order_id", 0LL) > 0) {
            sendJson(res, {{"success", false}, {"message", "Bàn đích đang có khách! Hãy dùng chức năng Gộp bàn."}}, 400);
            return;
        }

        int64_t orderId = fromTable.value("active_order_id", 0LL);
        std::string fromCode = fromTable.value("code", "");
        std::string toCode = toTable.value("code", "");

        db.beginTransaction();
        db.execute("UPDATE orders SET table_id = :table_id, table_code = :table_code WHERE id = :order_id", {
            {":table_id", toTableId},
            {":table_code", toCode},
            {":order_id", orderId}
        });
        db.execute("UPDATE tables_areas SET status = 'free', active_order_id = NULL WHERE id = :id", {{":id", fromTableId}});
        db.execute("UPDATE tables_areas SET status = 'occupied', active_order_id = :order_id WHERE id = :id", {
            {":order_id", orderId},
            {":id", toTableId}
        });
        db.commit();

        sendJson(res, {{"success", true}, {"message", "Đã chuyển từ " + fromCode + " sang " + toCode + " thành công!"}});
        return;
    }

    // 3. POST: Merge Table (Gộp bàn)
    if (action == "merge_table") {
        auto userOpt = AuthService::instance().authenticate(req);
        if (!userOpt.has_value()) {
            sendJson(res, {{"success", false}, {"message", "Chưa đăng nhập!"}}, 401);
            return;
        }

        int64_t fromTableId = 0, toTableId = 0;
        try { fromTableId = std::stoll(BodyParser::getParam(req, body, "from_table_id", "0")); } catch (...) {}
        try { toTableId = std::stoll(BodyParser::getParam(req, body, "to_table_id", "0")); } catch (...) {}

        if (fromTableId <= 0) {
            std::string sourceCode = BodyParser::getParam(req, body, "source_table");
            if (!sourceCode.empty()) {
                auto r = db.queryRow("SELECT id FROM tables_areas WHERE code = :c", {{":c", sourceCode}});
                if (!r.is_null()) fromTableId = r.value("id", 0LL);
            }
        }
        if (toTableId <= 0) {
            std::string targetCode = BodyParser::getParam(req, body, "target_table");
            if (!targetCode.empty()) {
                auto r = db.queryRow("SELECT id FROM tables_areas WHERE code = :c", {{":c", targetCode}});
                if (!r.is_null()) toTableId = r.value("id", 0LL);
            }
        }

        if (fromTableId <= 0 || toTableId <= 0 || fromTableId == toTableId) {
            sendJson(res, {{"success", false}, {"message", "Bàn ghép và bàn nhận không hợp lệ!"}}, 400);
            return;
        }

        auto fromTable = db.queryRow("SELECT * FROM tables_areas WHERE id = :id", {{":id", fromTableId}});
        auto toTable = db.queryRow("SELECT * FROM tables_areas WHERE id = :id", {{":id", toTableId}});

        if (fromTable.is_null() || fromTable.value("active_order_id", 0LL) <= 0 ||
            toTable.is_null() || toTable.value("active_order_id", 0LL) <= 0) {
            sendJson(res, {{"success", false}, {"message", "Cả 2 bàn đều phải có hóa đơn đang mở để thực hiện gộp!"}}, 400);
            return;
        }

        int64_t fromOrderId = fromTable.value("active_order_id", 0LL);
        int64_t toOrderId = toTable.value("active_order_id", 0LL);
        std::string fromCode = fromTable.value("code", "");
        std::string toCode = toTable.value("code", "");

        auto fromOrder = db.queryRow("SELECT * FROM orders WHERE id = :id", {{":id", fromOrderId}});
        auto toOrder = db.queryRow("SELECT * FROM orders WHERE id = :id", {{":id", toOrderId}});

        auto getOrderPaid = [](const json& ord) -> double {
            if (!ord.is_object()) return 0.0;
            double pa = (ord.contains("paid_amount") && ord["paid_amount"].is_number()) ? ord["paid_amount"].get<double>() : 0.0;
            std::string pst = (ord.contains("payment_status") && ord["payment_status"].is_string()) ? ord["payment_status"].get<std::string>() : "unpaid";
            if (pst == "paid" && pa <= 0.5) {
                pa = (ord.contains("total_amount") && ord["total_amount"].is_number()) ? ord["total_amount"].get<double>() : 0.0;
            }
            return std::max(0.0, pa);
        };

        double paidFrom = getOrderPaid(fromOrder);
        double paidTo = getOrderPaid(toOrder);
        double mergedPaid = paidFrom + paidTo;
        int64_t guestsFrom = (fromOrder.is_object() && fromOrder.contains("guest_count") && fromOrder["guest_count"].is_number()) ? fromOrder["guest_count"].get<int64_t>() : 1;
        int64_t guestsTo = (toOrder.is_object() && toOrder.contains("guest_count") && toOrder["guest_count"].is_number()) ? toOrder["guest_count"].get<int64_t>() : 1;

        auto movedCntVal = db.queryScalar("SELECT COUNT(*) FROM order_items WHERE order_id = :from_id", {{":from_id", fromOrderId}});
        int64_t movedCount = movedCntVal.is_number() ? movedCntVal.get<int64_t>() : 0;
        std::string toOrderCode = (toOrder.is_object() && toOrder.contains("order_code") && toOrder["order_code"].is_string()) ? toOrder["order_code"].get<std::string>() : "";
        std::string toOrderNote = (toOrder.is_object() && toOrder.contains("note") && toOrder["note"].is_string()) ? toOrder["note"].get<std::string>() : "";
        std::string mergeTag = "[Gộp từ " + fromCode + " -> " + toCode + "]";
        std::string newToNote = toOrderNote.empty() ? mergeTag : (toOrderNote.find(mergeTag) != std::string::npos ? toOrderNote : (toOrderNote + " | " + mergeTag));

        db.beginTransaction();
        db.execute(R"(
            UPDATE order_items
            SET order_id = :to_id,
                note = CASE
                    WHEN COALESCE(note, '') = '' THEN '[Gộp từ ' || :fc || ']'
                    WHEN instr(note, '[Gộp từ ') > 0 THEN note
                    ELSE '[Gộp từ ' || :fc || '] ' || note
                END
            WHERE order_id = :from_id
        )", {
            {":to_id", toOrderId},
            {":fc", fromCode},
            {":from_id", fromOrderId}
        });

        // Transfer combined paid_amount, guest_count & merge history note to target order before recalculating
        db.execute("UPDATE orders SET paid_amount = :pa, guest_count = :gc, note = :nt WHERE id = :id", {
            {":pa", mergedPaid},
            {":gc", std::max<int64_t>(1, guestsFrom + guestsTo)},
            {":nt", newToNote},
            {":id", toOrderId}
        });

        json calc = recalculateOrderTotalsAndSettlement(db, toOrderId);
        double newTot = calc.value("total_amount", 0.0);
        std::string newSettle = calc.value("settlement_status", "settled");
        std::string newPayStatus = "unpaid";
        if (mergedPaid >= newTot - 0.5 && newTot > 0.0) {
            newPayStatus = "paid";
        } else if (mergedPaid > 0.5) {
            newPayStatus = "partial";
            newSettle = "extra_due";
        }

        db.execute("UPDATE orders SET payment_status = :ps, settlement_status = :ss, status = 'pending' WHERE id = :id", {
            {":ps", newPayStatus},
            {":ss", newSettle},
            {":id", toOrderId}
        });

        // Zero out paid_amount on cancelled source order so revenue/shift totals never double-count
        db.execute("UPDATE orders SET status = 'cancelled', paid_amount = 0, settlement_status = 'settled', note = :note WHERE id = :id", {
            {":note", "Đã gộp vào hóa đơn bàn " + toCode},
            {":id", fromOrderId}
        });

        db.execute("UPDATE tables_areas SET status = 'free', active_order_id = NULL WHERE id = :id", {{":id", fromTableId}});
        db.commit();

        // Notify Kitchen (KDS), Waiter & POS in real time so staff serve merged items to the right target table
        try {
            createOrderAlert(
                db, toOrderId, toOrderCode, toTableId, toCode,
                "table_merged",
                "🔗 Gộp bàn " + fromCode + " → " + toCode,
                "Đã gộp " + std::to_string(movedCount) + " món từ " + fromCode + " sang " + toCode + ". Bếp & Phục vụ bưng món ra bàn " + toCode + "!",
                "all"
            );
        } catch (...) {}

        std::string msg = "Đã gộp " + fromCode + " vào " + toCode + " thành công!";
        if (newSettle == "extra_due" && newTot > mergedPaid + 0.5) {
            int64_t delta = static_cast<int64_t>(std::llround(newTot - mergedPaid));
            int64_t paidInt = static_cast<int64_t>(std::llround(mergedPaid));
            msg += " (Đã thu: " + std::to_string(paidInt) + "đ — Cần thu thêm: " + std::to_string(delta) + "đ)";
        }
        sendJson(res, {
            {"success", true},
            {"message", msg},
            {"total_amount", newTot},
            {"paid_amount", mergedPaid},
            {"payment_status", newPayStatus},
            {"settlement_status", newSettle},
            {"delta_amount", std::max(0.0, newTot - mergedPaid)}
        });
        return;
    }

    // 4. Admin CRUD for tables
    if (action == "add_table" || action == "update_table" || action == "delete_table" || action == "batch_add_tables") {
        auto userOpt = AuthService::instance().authenticate(req);
        if (!userOpt.has_value() || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
            sendJson(res, {{"success", false}, {"message", "Bạn không có quyền thực hiện thao tác này (yêu cầu Admin)!"}}, 403);
            return;
        }

        if (action == "add_table") {
            std::string code = BodyParser::getParam(req, body, "code");
            std::string name = BodyParser::getParam(req, body, "name");
            std::string areaType = BodyParser::getParam(req, body, "area_type", "TAI_QUAN");
            int sortOrder = 0;
            try { sortOrder = std::stoi(BodyParser::getParam(req, body, "sort_order", "0")); } catch (...) {}

            if (code.empty() || name.empty()) {
                sendJson(res, {{"success", false}, {"message", "Mã bàn và tên bàn không được để trống!"}}, 400);
                return;
            }

            int64_t id = db.execute(R"(
                INSERT INTO tables_areas (code, name, area_type, sort_order, status)
                VALUES (:code, :name, :area_type, :sort_order, 'free')
            )", {
                {":code", code}, {":name", name}, {":area_type", areaType}, {":sort_order", sortOrder}
            });

            sendJson(res, {{"success", true}, {"message", "Thêm bàn thành công!"}, {"table_id", id}});
            return;
        }

        if (action == "batch_add_tables") {
            std::string prefix = BodyParser::getParam(req, body, "prefix", "B");
            std::string areaType = BodyParser::getParam(req, body, "area_type", "TAI_QUAN");
            int fromNum = 1, toNum = 10, guestCount = 4;
            try { fromNum = std::stoi(BodyParser::getParam(req, body, "from_num", "1")); } catch (...) {}
            try { toNum = std::stoi(BodyParser::getParam(req, body, "to_num", "10")); } catch (...) {}
            try { guestCount = std::stoi(BodyParser::getParam(req, body, "guest_count", "4")); } catch (...) {}
            if (fromNum < 1) fromNum = 1;
            if (toNum < fromNum) toNum = fromNum;
            if (toNum - fromNum > 100) toNum = fromNum + 100; // safety limit

            db.beginTransaction();
            int created = 0;
            for (int i = fromNum; i <= toNum; ++i) {
                std::string numStr = (i < 10 ? "0" : "") + std::to_string(i);
                std::string code = prefix + numStr;
                std::string name = (areaType == "MANG_VE" ? "Mang Về " : "Bàn ") + numStr;
                auto check = db.queryRow("SELECT id FROM tables_areas WHERE code = :c", {{":c", code}});
                if (check.is_null()) {
                    db.execute(R"(
                        INSERT INTO tables_areas (code, name, area_type, guest_count, sort_order, status)
                        VALUES (:code, :name, :area_type, :guest_count, :sort_order, 'free')
                    )", {
                        {":code", code}, {":name", name}, {":area_type", areaType},
                        {":guest_count", guestCount}, {":sort_order", i}
                    });
                    created++;
                }
            }
            db.commit();

            sendJson(res, {{"success", true}, {"message", "Đã tạo thành công " + std::to_string(created) + " bàn mới!"}, {"created_count", created}});
            return;
        }

        if (action == "update_table") {
            int64_t id = 0;
            try { id = std::stoll(BodyParser::getParam(req, body, "id", "0")); } catch (...) {}
            std::string code = BodyParser::getParam(req, body, "code");
            std::string name = BodyParser::getParam(req, body, "name");
            std::string areaType = BodyParser::getParam(req, body, "area_type", "TAI_QUAN");
            int sortOrder = 0;
            try { sortOrder = std::stoi(BodyParser::getParam(req, body, "sort_order", "0")); } catch (...) {}

            if (id <= 0 || code.empty() || name.empty()) {
                sendJson(res, {{"success", false}, {"message", "Dữ liệu cập nhật bàn không hợp lệ!"}}, 400);
                return;
            }

            db.execute(R"(
                UPDATE tables_areas 
                SET code = :code, name = :name, area_type = :area_type, sort_order = :sort_order 
                WHERE id = :id
            )", {
                {":code", code}, {":name", name}, {":area_type", areaType}, {":sort_order", sortOrder}, {":id", id}
            });

            sendJson(res, {{"success", true}, {"message", "Cập nhật bàn thành công!"}});
            return;
        }

        if (action == "delete_table") {
            int64_t id = 0;
            try { id = std::stoll(BodyParser::getParam(req, body, "id", "0")); } catch (...) {}
            db.execute("DELETE FROM tables_areas WHERE id = :id AND status = 'free'", {{":id", id}});
            sendJson(res, {{"success", true}, {"message", "Đã xóa bàn thành công!"}});
            return;
        }
    }

    sendJson(res, {{"success", false}, {"message", "Hành động không hợp lệ!"}}, 400);
}

// ==========================================
// 5. ORDERS & CHECKOUT HANDLER (GIAI ĐOẠN 3 - BƯỚC 3.1 ĐẾN 3.5)
// ==========================================
struct LanAdapterInfo {
    std::string ip;
    std::string adapterName;
    std::string description;
    bool isVirtual = false;
    bool isPrimary = false;
};

static std::vector<LanAdapterInfo> getDetectedLanIps() {
    std::vector<LanAdapterInfo> list;
#ifdef _WIN32
    ULONG bufLen = 15000;
    PIP_ADAPTER_ADDRESSES pAddresses = (IP_ADAPTER_ADDRESSES*)malloc(bufLen);
    if (!pAddresses) return list;

    DWORD ret = GetAdaptersAddresses(AF_INET, GAA_FLAG_INCLUDE_PREFIX, NULL, pAddresses, &bufLen);
    if (ret == ERROR_BUFFER_OVERFLOW) {
        free(pAddresses);
        pAddresses = (IP_ADAPTER_ADDRESSES*)malloc(bufLen);
        if (!pAddresses) return list;
        ret = GetAdaptersAddresses(AF_INET, GAA_FLAG_INCLUDE_PREFIX, NULL, pAddresses, &bufLen);
    }

    if (ret == NO_ERROR) {
        for (PIP_ADAPTER_ADDRESSES pCurr = pAddresses; pCurr; pCurr = pCurr->Next) {
            if (pCurr->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
            if (pCurr->OperStatus != IfOperStatusUp) continue;

            std::wstring wFriendly(pCurr->FriendlyName ? pCurr->FriendlyName : L"");
            std::string friendlyName(wFriendly.begin(), wFriendly.end());

            std::wstring wDesc(pCurr->Description ? pCurr->Description : L"");
            std::string desc(wDesc.begin(), wDesc.end());

            std::string dLower = desc;
            for (auto& c : dLower) c = (char)::tolower(c);
            std::string nLower = friendlyName;
            for (auto& c : nLower) c = (char)::tolower(c);

            bool isVirt = (dLower.find("virtual") != std::string::npos ||
                           dLower.find("vmware") != std::string::npos ||
                           dLower.find("hyper-v") != std::string::npos ||
                           dLower.find("vethernet") != std::string::npos ||
                           dLower.find("loopback") != std::string::npos ||
                           dLower.find("wsl") != std::string::npos ||
                           dLower.find("tap") != std::string::npos ||
                           dLower.find("radmin") != std::string::npos ||
                           dLower.find("zerotier") != std::string::npos ||
                           dLower.find("tailscale") != std::string::npos ||
                           dLower.find("wireguard") != std::string::npos ||
                           dLower.find("bluetooth") != std::string::npos ||
                           nLower.find("wsl") != std::string::npos);

            for (PIP_ADAPTER_UNICAST_ADDRESS pUnicast = pCurr->FirstUnicastAddress; pUnicast; pUnicast = pUnicast->Next) {
                if (pUnicast->Address.lpSockaddr && pUnicast->Address.lpSockaddr->sa_family == AF_INET) {
                    sockaddr_in* sa_in = (sockaddr_in*)pUnicast->Address.lpSockaddr;
                    char ipStr[INET_ADDRSTRLEN] = {0};
                    inet_ntop(AF_INET, &(sa_in->sin_addr), ipStr, INET_ADDRSTRLEN);
                    std::string ip(ipStr);
                    if (!ip.empty() && ip != "127.0.0.1" && ip.find("169.254.") != 0) {
                        LanAdapterInfo info;
                        info.ip = ip;
                        info.adapterName = friendlyName.empty() ? "LAN Adapter" : friendlyName;
                        info.description = desc;
                        info.isVirtual = isVirt;
                        list.push_back(info);
                    }
                }
            }
        }
    }
    if (pAddresses) free(pAddresses);

    if (list.empty()) {
        char host[256] = {0};
        if (gethostname(host, sizeof(host)) == 0) {
            struct addrinfo hints = {0}, *res = nullptr;
            hints.ai_family = AF_INET;
            hints.ai_socktype = SOCK_STREAM;
            if (getaddrinfo(host, nullptr, &hints, &res) == 0 && res) {
                for (struct addrinfo* ptr = res; ptr != nullptr; ptr = ptr->ai_next) {
                    sockaddr_in* s = (sockaddr_in*)ptr->ai_addr;
                    char ipStr[INET_ADDRSTRLEN] = {0};
                    inet_ntop(AF_INET, &(s->sin_addr), ipStr, INET_ADDRSTRLEN);
                    std::string ip(ipStr);
                    if (!ip.empty() && ip != "127.0.0.1" && ip.find("169.254.") != 0) {
                        LanAdapterInfo info;
                        info.ip = ip;
                        info.adapterName = "Local Network";
                        info.isVirtual = false;
                        list.push_back(info);
                    }
                }
                freeaddrinfo(res);
            }
        }
    }
#endif
    // Sort so physical adapters (isVirtual == false) come first
    std::stable_sort(list.begin(), list.end(), [](const LanAdapterInfo& a, const LanAdapterInfo& b) {
        return (!a.isVirtual && b.isVirtual);
    });

    if (!list.empty()) {
        list[0].isPrimary = true;
    }
    return list;
}

void ApiHandlers::handleSettings(const httplib::Request& req, httplib::Response& res) {
    try {
        auto& db = Database::instance();
        json body = parseBody(req);

        if (req.method == "GET") {
            json rows = db.query("SELECT setting_key, setting_value FROM store_settings");
            json map = {
                {"store_name", "CyberNexus POS"},
                {"store_hotline", ""},
                {"store_address", ""},
                {"store_wifi", ""},
                {"store_wifi_ssid", ""},
                {"bank_id", ""},
                {"bank_account_no", ""},
                {"bank_account_name", ""},
                {"server_port", "8501"},
                {"app_version", "v2.2"},
                {"db_driver", "sqlite"}
            };
            bool hasGemini = false;
            for (const auto& r : rows) {
                std::string k = r.value("setting_key", "");
                std::string v = r.value("setting_value", "");
                if (k == "gemini_api_key") {
                    if (!v.empty()) hasGemini = true;
                    continue; // Never expose raw Gemini API key
                }
                map[k] = v;
            }
            map["has_gemini_key"] = hasGemini;
            if (req.has_param("include_quota") && req.get_param_value("include_quota") == "1") {
                json qSnap;
                if (fetchMasterAiQuota(qSnap)) {
                    map["ai_quota"] = qSnap.value("ai_quota", json::object());
                    map["master_has_ai_key"] = qSnap.value("master_has_key", false);
                }
            }

            // Detect Local LAN IPs
            auto detected = getDetectedLanIps();
            json ipArr = json::array();
            std::string primaryIp = "";
            for (const auto& item : detected) {
                if (primaryIp.empty() || item.isPrimary) {
                    primaryIp = item.ip;
                }
                ipArr.push_back({
                    {"ip", item.ip},
                    {"adapter", item.adapterName},
                    {"description", item.description},
                    {"is_primary", item.isPrimary}
                });
            }
            map["detected_ips"] = ipArr;
            map["primary_lan_ip"] = primaryIp;

            // If store_settings does not have server_ip yet, default to primary detected IP
            if (!map.contains("server_ip") || map["server_ip"].get<std::string>().empty()) {
                map["server_ip"] = primaryIp;
            }
            std::string finalServerIp = map["server_ip"].get<std::string>();
            std::string finalServerPort = map.value("server_port", "8501");
            if (finalServerPort.empty()) finalServerPort = "8501";
            map["server_base_url"] = "http://" + (finalServerIp.empty() ? "localhost" : finalServerIp) + ":" + finalServerPort + "/";

            sendJson(res, {{"success", true}, {"data", map}});
            return;
        }

        if (req.method == "POST") {
            auto userOpt = AuthService::instance().authenticate(req);
            if (!userOpt.has_value() || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
                sendJson(res, {{"success", false}, {"message", "Bạn không có quyền thay đổi cấu hình quán (yêu cầu Admin)!"}}, 403);
                return;
            }
            if (body.empty()) {
                sendJson(res, {{"success", false}, {"message", "Không có dữ liệu gửi lên!"}}, 400);
                return;
            }

            for (auto it = body.begin(); it != body.end(); ++it) {
                std::string k = it.key();
                std::string v = it.value().is_string() ? it.value().get<std::string>() : it.value().dump();

                if (k == "gemini_api_key") {
                    if (v.empty() || v.find("•••") != std::string::npos || v.find("***") != std::string::npos) {
                        continue;
                    }
                    if (v == "__DELETE__") {
                        db.execute("DELETE FROM store_settings WHERE setting_key = 'gemini_api_key'");
                        continue;
                    }
                }

                db.execute(
                    "INSERT INTO store_settings (setting_key, setting_value) VALUES (:k, :v) "
                    "ON CONFLICT(setting_key) DO UPDATE SET setting_value = :v",
                    {{":k", k}, {":v", v}}
                );
            }
            sendJson(res, {{"success", true}, {"message", "Đã lưu cài đặt cửa hàng!"}});
            return;
        }

        sendError(res, "Invalid settings request", 400);
    } catch (const std::exception& e) {
        sendJson(res, {{"success", false}, {"message", std::string("Lỗi cài đặt: ") + e.what()}}, 500);
    }
}

// ==========================================
// 9. USERS / STAFF HANDLER (Bước 4.2)
// ==========================================
void ApiHandlers::handleUsers(const httplib::Request& req, httplib::Response& res) {
    try {
        auto& db = Database::instance();
        json body = parseBody(req);
        std::string action = getAction(req, body);

        if (req.method == "GET" && action.empty()) {
            json list = db.query(
                "SELECT id, user_code, username, fullname, role, phone, pin_code, status, is_online, created_at "
                "FROM users WHERE status != 'deleted' ORDER BY id ASC"
            );
            sendJson(res, {{"success", true}, {"data", list}});
            return;
        }

        if (req.method == "POST" || req.method == "PUT") {
            if (action == "add" || action.empty()) {
                std::string username = getString(body, "username");
                std::string fullname = getString(body, "fullname");
                std::string role = getString(body, "role", "waiter");
                std::string phone = getString(body, "phone");
                std::string pin = getString(body, "pin_code");
                std::string pass = getString(body, "password");
                std::string userCode = getString(body, "user_code");

                if (username.empty() || fullname.empty()) {
                    sendJson(res, {{"success", false}, {"message", "Vui lòng nhập tên tài khoản và họ tên!"}}, 400);
                    return;
                }

                // Check duplicate username
                auto existingUser = db.queryRow("SELECT id FROM users WHERE LOWER(username) = LOWER(:u)", {{":u", username}});
                if (!existingUser.is_null()) {
                    sendJson(res, {{"success", false}, {"message", "Tên tài khoản này đã tồn tại!"}}, 400);
                    return;
                }

                // Generate user_code if empty
                if (userCode.empty()) {
                    std::string prefix = "STF";
                    if (role == "admin") prefix = "ADM";
                    else if (role == "cashier") prefix = "ACC";
                    else if (role == "kitchen") prefix = "KIT";
                    else if (role == "customer") prefix = "USR";

                    json codes = db.query("SELECT user_code FROM users WHERE user_code LIKE :p ORDER BY id DESC",
                                         {{":p", prefix + "%"}});
                    int maxNum = 0;
                    for (const auto& c : codes) {
                        std::string s = c.value("user_code", "");
                        if (s.rfind(prefix, 0) == 0 && s.length() > prefix.length()) {
                            try {
                                int n = std::stoi(s.substr(prefix.length()));
                                if (n > maxNum) maxNum = n;
                            } catch (...) {}
                        }
                    }
                    char codeBuf[32];
                    std::snprintf(codeBuf, sizeof(codeBuf), "%s%03d", prefix.c_str(), maxNum + 1);
                    userCode = codeBuf;
                } else {
                    auto chk = db.queryRow("SELECT id FROM users WHERE UPPER(user_code) = UPPER(:c)", {{":c", userCode}});
                    if (!chk.is_null()) {
                        sendJson(res, {{"success", false}, {"message", "Mã người dùng [" + userCode + "] đã tồn tại!"}}, 400);
                        return;
                    }
                }

                if (pass.empty()) {
                    pass = "123456";
                }
                if (pin.empty()) {
                    pin = "1234";
                }

                std::string hashedPass = AuthService::hashPassword(pass);

                int64_t newId = db.execute(R"(
                    INSERT INTO users (user_code, username, password, fullname, role, phone, pin_code, status, created_at)
                    VALUES (:c, :u, :p, :f, :r, :ph, :pin, 'active', datetime('now'))
                )", {
                    {":c", userCode},
                    {":u", username},
                    {":p", hashedPass},
                    {":f", fullname},
                    {":r", role},
                    {":ph", phone},
                    {":pin", pin}
                });

                sendJson(res, {
                    {"success", true},
                    {"message", "Thêm người dùng " + fullname + " (" + userCode + ") thành công!"},
                    {"id", newId},
                    {"user_code", userCode}
                });
                return;
            }

            if (action == "update") {
                int64_t id = getInt(body, "id");
                std::string fullname = getString(body, "fullname");
                std::string role = getString(body, "role", "waiter");
                std::string phone = getString(body, "phone");
                std::string pin = getString(body, "pin_code");
                std::string status = getString(body, "status", "active");
                std::string userCode = getString(body, "user_code");

                if (id <= 0 || fullname.empty()) {
                    sendJson(res, {{"success", false}, {"message", "Thông tin cập nhật không hợp lệ!"}}, 400);
                    return;
                }

                if (!userCode.empty()) {
                    auto chk = db.queryRow("SELECT id FROM users WHERE UPPER(user_code) = UPPER(:c) AND id != :id",
                                          {{":c", userCode}, {":id", id}});
                    if (!chk.is_null()) {
                        sendJson(res, {{"success", false}, {"message", "Mã người dùng [" + userCode + "] đã được tài khoản khác sử dụng!"}}, 400);
                        return;
                    }
                }

                db.execute(R"(
                    UPDATE users
                    SET user_code = COALESCE(NULLIF(:c, ''), user_code),
                        fullname = :f,
                        role = :r,
                        phone = :ph,
                        pin_code = COALESCE(NULLIF(:pin, ''), pin_code),
                        status = :s
                    WHERE id = :id
                )", {
                    {":c", userCode},
                    {":f", fullname},
                    {":r", role},
                    {":ph", phone},
                    {":pin", pin},
                    {":s", status},
                    {":id", id}
                });

                sendJson(res, {{"success", true}, {"message", "Cập nhật thông tin người dùng thành công!"}});
                return;
            }

            if (action == "reset_password") {
                int64_t id = getInt(body, "id");
                std::string newPass = getString(body, "new_password");
                std::string newPin = getString(body, "new_pin");

                if (id <= 0) {
                    sendJson(res, {{"success", false}, {"message", "Mã nhân viên không hợp lệ!"}}, 400);
                    return;
                }

                if (!newPass.empty()) {
                    if (newPass.length() < 6) {
                        sendJson(res, {{"success", false}, {"message", "Mật khẩu mới phải có ít nhất 6 ký tự!"}}, 400);
                        return;
                    }
                    std::string hashed = AuthService::hashPassword(newPass);
                    db.execute("UPDATE users SET password = :p WHERE id = :id", {{":p", hashed}, {":id", id}});
                }

                if (!newPin.empty()) {
                    if (!CyberNexus::PinVault::isValidPin6(newPin)) {
                        sendJson(res, {{"success", false}, {"message", "Mã PIN phải gồm đúng 6 chữ số!"}}, 400);
                        return;
                    }
                    auto uRow = db.queryRow("SELECT default_pin_sha256 FROM users WHERE id = :id", {{":id", id}});
                    std::string defSha = uRow.is_null() ? "" : uRow.value("default_pin_sha256", "");
                    if (!defSha.empty() && AuthService::sha256(newPin) == defSha) {
                        sendJson(res, {{"success", false}, {"message", "Không được phép đặt mã PIN mới trùng với PIN mặc định 6 số ban đầu!"}}, 400);
                        return;
                    }
                    db.execute("UPDATE users SET pin_code = :p, pin_must_change = 0 WHERE id = :id", {{":p", newPin}, {":id", id}});
                }

                sendJson(res, {{"success", true}, {"message", "Đặt lại mật khẩu/mã PIN thành công!"}});
                return;
            }

            if (action == "delete") {
                int64_t id = getInt(body, "id");
                db.execute("UPDATE users SET status = 'deleted' WHERE id = :id", {{":id", id}});
                sendJson(res, {{"success", true}, {"message", "Đã xóa người dùng!"}});
                return;
            }
        }

        sendError(res, "Invalid users request", 400);
    } catch (const std::exception& e) {
        sendJson(res, {{"success", false}, {"message", std::string("Lỗi người dùng: ") + e.what()}}, 500);
    }
}


// ==========================================
// 10. OPERATIONS & MATERIALS HANDLER
// ==========================================
void ApiHandlers::handleAdvertising(const httplib::Request& req, httplib::Response& res) {
    try {
        auto& db = Database::instance();
        json body = parseBody(req);
        std::string action = getAction(req, body);

        if (req.method == "POST") {
            if (!requireModule(res, "advertising_promotions", "Quảng Cáo & Khuyến Mãi")) return;
        }

        // Upload media (image or video) - Admin Auth + UploadGuard (SEC-17)
        if (action == "upload_media" || req.has_file("media")) {
            auto userOpt = AuthService::instance().authenticate(req);
            if (!userOpt || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
                sendError(res, "Chỉ Chủ quán (Admin) mới được tải lên media quảng cáo!", userOpt ? 403 : 401);
                return;
            }
            if (req.has_file("media")) {
                const auto& file = req.get_file_value("media");
                auto v = SaleApp::Security::UploadGuard::validate(file.content, file.filename, SaleApp::Security::UploadKind::MediaImageOrVideo);
                if (!v.ok) {
                    sendError(res, v.error, 400);
                    return;
                }
                std::string saveName = SaleApp::Security::UploadGuard::makeRandomUuidName("ad", v.ext);
                namespace fs = std::filesystem;
                fs::path targetDir = SaleApp::Config::AppConfig::instance().getUploadsDir() / "advertisements";
                fs::path targetPath;
                std::string wErr;
                if (!SaleApp::Security::UploadGuard::writeSafeFile(targetDir, saveName, file.content, targetPath, wErr)) {
                    sendError(res, wErr, 400);
                    return;
                }
                std::string webPath = "uploads/advertisements/" + saveName;
                sendJson(res, {
                    {"success", true},
                    {"media", {
                        {"path", webPath},
                        {"type", v.isVideo ? "video" : "image"}
                    }}
                });
                return;
            }
            sendJson(res, {{"success", false}, {"message", "Không có tệp hợp lệ để tải lên."}}, 400);
            return;
        }

        if (action == "ai_generate_slide") {
            std::string topic = BodyParser::getParam(req, body, "topic");
            if (topic.empty()) topic = BodyParser::getParam(req, body, "title", "Khuyến mãi đặc biệt hôm nay tại quán cà phê");
            std::string passedKey = BodyParser::getParam(req, body, "gemini_api_key");
            std::string localKey = resolveGeminiApiKey(db, passedKey);

            std::string slideTitle, slideDesc, imgB64, mime, engineUsed, err;
            if (!localKey.empty()) {
                std::string copyPrompt =
                    "Bạn là chuyên gia marketing F&B. Hãy viết nội dung cho 1 slide quảng cáo màn hình khách hàng dựa trên chủ đề: \"" + topic + "\". "
                    "Trả về đúng 1 JSON object: {\"title\": \"Tiêu đề ngắn gọn hấp dẫn tối đa 60 ký tự tiếng Việt\", "
                    "\"description\": \"Mô tả ngắn gọn 1-2 câu tối đa 160 ký tự tiếng Việt\", "
                    "\"image_prompt\": \"Detailed English prompt for widescreen 16:9 commercial cafe/food promotional background photography, warm lighting, vibrant, no text, no watermark\"}.";
                json contents = json::array({{{"parts", json::array({{{"text", copyPrompt}}})}}});
                std::string textOut, textModel;
                if (!SaleApp::AI::geminiGenerateContentText(localKey, contents, true, textOut, textModel, err)) {
                    sendError(res, "Lỗi AI viết nội dung slide: " + err, 502);
                    return;
                }
                json copyJson;
                try { copyJson = json::parse(textOut); } catch (...) { copyJson = json::object(); }
                slideTitle = copyJson.value("title", topic);
                slideDesc = copyJson.value("description", "Ưu đãi hấp dẫn dành riêng cho quý khách hôm nay.");
                std::string imgPrompt = copyJson.value("image_prompt", "Widescreen 16:9 commercial cafe beverage and pastry promotional photography, warm moody lighting, photorealistic, no text");

                std::string imgModel, imgErr;
                if (!SaleApp::AI::geminiGenerateImageBase64(localKey, imgPrompt, imgB64, mime, imgModel, imgErr)) {
                    sendError(res, "AI đã viết nội dung nhưng không thể tạo ảnh slide: " + imgErr, 502);
                    return;
                }
                engineUsed = textModel + " + " + imgModel;
            } else {
                json proxyResp;
                if (!callMasterAiProxy({{"action", "generate_slide"}, {"topic", topic}}, proxyResp, err)) {
                    sendError(res, err, 502);
                    return;
                }
                slideTitle = proxyResp.value("title", topic);
                slideDesc = proxyResp.value("description", "Ưu đãi hấp dẫn dành riêng cho quý khách hôm nay.");
                imgB64 = proxyResp.value("image_base64", "");
                mime = proxyResp.value("mime_type", "image/png");
                engineUsed = proxyResp.value("ai_engine", "CyberNexus Master AI");
            }

            std::string imgBytes = SaleApp::AI::base64Decode(imgB64);
            if (imgBytes.empty()) {
                sendError(res, "Dữ liệu ảnh slide không hợp lệ!", 502);
                return;
            }
            std::string ext = (mime.find("jpeg") != std::string::npos || mime.find("jpg") != std::string::npos) ? ".jpg" : ".png";
            auto nowMs = std::chrono::system_clock::now().time_since_epoch().count();
            std::string saveName = "slide_" + AuthService::sha256(topic + std::to_string(nowMs)).substr(0, 20) + ext;
            namespace fs = std::filesystem;
            fs::path targetDir = SaleApp::Config::AppConfig::instance().getUploadsDir() / "advertisements";
            fs::create_directories(targetDir);
            std::ofstream ofs(targetDir / saveName, std::ios::binary);
            if (!ofs) {
                sendError(res, "Không thể lưu file ảnh slide!", 500);
                return;
            }
            ofs.write(imgBytes.data(), imgBytes.size());
            ofs.close();

            sendJson(res, {
                {"success", true},
                {"title", slideTitle},
                {"description", slideDesc},
                {"media_path", "uploads/advertisements/" + saveName},
                {"media_type", "image"},
                {"ai_engine", engineUsed},
                {"message", "AI đã tạo nội dung và ảnh slide thành công!"}
            });
            return;
        }

        // Save slides
        if (action == "save_slides" || (req.method == "POST" && action.empty())) {
            json slides = json::array();
            if (body.contains("slides") && body["slides"].is_array()) {
                slides = body["slides"];
            }
            std::string slidesJson = slides.dump();
            db.execute(
                "INSERT INTO store_settings (setting_key, setting_value) VALUES ('customer_ad_slides', :v) "
                "ON CONFLICT(setting_key) DO UPDATE SET setting_value = :v",
                {{":v", slidesJson}}
            );
            sendJson(res, {
                {"success", true},
                {"message", "Đã lưu và xuất bản trình chiếu thành công!"},
                {"slides", slides}
            });
            return;
        }

        // Get slides
        auto row = db.queryRow("SELECT setting_value FROM store_settings WHERE setting_key = 'customer_ad_slides'");
        json slides = json::array();
        if (!row.is_null()) {
            std::string val = row.value("setting_value", "[]");
            try {
                slides = json::parse(val);
            } catch (...) {
                slides = json::array();
            }
        }
        sendJson(res, {
            {"success", true},
            {"slides", slides}
        });
    } catch (const std::exception& e) {
        sendJson(res, {{"success", false}, {"message", std::string("Lỗi quảng cáo: ") + e.what()}}, 500);
    }
}

void ApiHandlers::handlePromotions(const httplib::Request& req, httplib::Response& res) {
    try {
        if (!requireModule(res, "promo_voucher_engine", "Khuyến Mãi & Voucher Tự Động (Full)")) return;
        auto& db = Database::instance();
        ensurePromotionSchema(db);
        json body = parseBody(req);
        std::string action = getAction(req, body);
        if (action.empty()) action = (req.method == "GET") ? "list" : "validate";

        if (req.method == "GET" && action == "active") {
            double subtotal = 0.0;
            try { subtotal = std::stod(BodyParser::getParam(req, body, "subtotal", "0")); } catch (...) {}
            json rows = db.query("SELECT * FROM promotions WHERE is_active = 1 ORDER BY id DESC");
            json eligibleAuto = json::array();
            json allActive = json::array();
            for (auto& r : rows) {
                std::string dummyErr;
                bool okNow = isPromoEligibleNow(db, r, subtotal > 0 ? subtotal : getDouble(r, "min_order_amount", 0.0), dummyErr);
                r["eligible_now"] = okNow;
                r["ineligible_reason"] = okNow ? "" : dummyErr;
                allActive.push_back(r);
                if (okNow && getString(r, "promo_mode", "voucher") == "auto") {
                    eligibleAuto.push_back(r);
                }
            }
            sendJson(res, {{"success", true}, {"auto_promotions", eligibleAuto}, {"data", allActive}});
            return;
        }

        if (action == "validate") {
            std::string code = BodyParser::getParam(req, body, "promo_code", BodyParser::getParam(req, body, "code", ""));
            double subtotal = 0.0;
            try { subtotal = std::stod(BodyParser::getParam(req, body, "subtotal", "0")); } catch (...) {}
            std::string upCode = code;
            std::transform(upCode.begin(), upCode.end(), upCode.begin(), ::toupper);

            if (upCode.empty()) {
                sendError(res, "Vui lòng nhập mã khuyến mãi!", 400);
                return;
            }
            auto pRow = db.queryRow("SELECT * FROM promotions WHERE UPPER(code) = :c LIMIT 1", {{":c", upCode}});
            if (pRow.is_null()) {
                sendError(res, "Mã khuyến mãi [" + upCode + "] không tồn tại!", 404);
                return;
            }
            std::string errReason;
            if (!isPromoEligibleNow(db, pRow, subtotal, errReason)) {
                sendError(res, errReason, 400);
                return;
            }
            double discAmt = computePromoDiscount(pRow, subtotal);
            sendJson(res, {
                {"success", true},
                {"promo", pRow},
                {"discount_amount", discAmt},
                {"message", "Áp dụng thành công mã " + getString(pRow, "code") + " (-" + std::to_string(static_cast<int64_t>(discAmt)) + "đ)!"}
            });
            return;
        }

        if (req.method == "GET" && action == "list") {
            json rows = db.query(R"(
                SELECT p.*,
                       (SELECT COUNT(*) FROM orders o WHERE o.promo_id = p.id AND o.status != 'cancelled') as used_count,
                       (SELECT COUNT(*) FROM orders o WHERE o.promo_id = p.id AND o.status = 'completed') as completed_orders,
                       (SELECT COALESCE(SUM(o.discount_amount), 0) FROM orders o WHERE o.promo_id = p.id AND o.status = 'completed') as total_discount_given,
                       (SELECT COALESCE(SUM(o.total_amount), 0) FROM orders o WHERE o.promo_id = p.id AND o.status = 'completed') as net_revenue_generated
                FROM promotions p
                ORDER BY p.is_active DESC, p.id DESC
            )");
            sendJson(res, {{"success", true}, {"data", rows}});
            return;
        }

        if (action == "save") {
            int64_t pid = 0;
            try { pid = std::stoll(BodyParser::getParam(req, body, "id", "0")); } catch (...) {}
            std::string code = BodyParser::getParam(req, body, "code", "");
            std::transform(code.begin(), code.end(), code.begin(), ::toupper);
            std::string name = BodyParser::getParam(req, body, "name", "");
            std::string promoMode = BodyParser::getParam(req, body, "promo_mode", "voucher");
            if (promoMode != "auto") promoMode = "voucher";
            std::string dType = BodyParser::getParam(req, body, "discount_type", "percent");
            if (dType != "amount") dType = "percent";
            double dVal = 0, maxCap = 0, minAmt = 0;
            int64_t uLimit = 0;
            try { dVal = std::stod(BodyParser::getParam(req, body, "discount_value", "0")); } catch (...) {}
            try { maxCap = std::stod(BodyParser::getParam(req, body, "max_discount_amount", "0")); } catch (...) {}
            try { minAmt = std::stod(BodyParser::getParam(req, body, "min_order_amount", "0")); } catch (...) {}
            try { uLimit = std::stoll(BodyParser::getParam(req, body, "usage_limit", "0")); } catch (...) {}
            std::string sDate = BodyParser::getParam(req, body, "start_date", "");
            std::string eDate = BodyParser::getParam(req, body, "end_date", "");
            std::string sTime = BodyParser::getParam(req, body, "start_time", "");
            std::string eTime = BodyParser::getParam(req, body, "end_time", "");
            int isActive = (BodyParser::getParam(req, body, "is_active", "1") != "0") ? 1 : 0;

            if (code.empty() || name.empty() || dVal <= 0) {
                sendError(res, "Vui lòng nhập Mã KM, Tên chương trình và Giá trị giảm > 0!", 400);
                return;
            }
            if (pid > 0) {
                db.execute(R"(
                    UPDATE promotions SET
                        code = :c, name = :n, promo_mode = :pm, discount_type = :dt, discount_value = :dv,
                        max_discount_amount = :mc, min_order_amount = :ma,
                        start_date = :sd, end_date = :ed, start_time = :st, end_time = :et,
                        usage_limit = :ul, is_active = :ia
                    WHERE id = :id
                )", {
                    {":c", code}, {":n", name}, {":pm", promoMode}, {":dt", dType}, {":dv", dVal},
                    {":mc", maxCap}, {":ma", minAmt}, {":sd", sDate}, {":ed", eDate}, {":st", sTime}, {":et", eTime},
                    {":ul", uLimit}, {":ia", isActive}, {":id", pid}
                });
            } else {
                db.execute(R"(
                    INSERT INTO promotions (
                        code, name, promo_mode, discount_type, discount_value, max_discount_amount, min_order_amount,
                        start_date, end_date, start_time, end_time, usage_limit, is_active
                    ) VALUES (:c, :n, :pm, :dt, :dv, :mc, :ma, :sd, :ed, :st, :et, :ul, :ia)
                )", {
                    {":c", code}, {":n", name}, {":pm", promoMode}, {":dt", dType}, {":dv", dVal},
                    {":mc", maxCap}, {":ma", minAmt}, {":sd", sDate}, {":ed", eDate}, {":st", sTime}, {":et", eTime},
                    {":ul", uLimit}, {":ia", isActive}
                });
            }
            sendJson(res, {{"success", true}, {"message", "Đã lưu chương trình khuyến mãi [" + code + "]!"}});
            return;
        }

        if (action == "toggle") {
            int64_t pid = 0;
            try { pid = std::stoll(BodyParser::getParam(req, body, "id", "0")); } catch (...) {}
            db.execute("UPDATE promotions SET is_active = CASE WHEN is_active = 1 THEN 0 ELSE 1 END WHERE id = :id", {{":id", pid}});
            sendJson(res, {{"success", true}, {"message", "Đã đổi trạng thái khuyến mãi."}});
            return;
        }

        if (action == "delete") {
            int64_t pid = 0;
            try { pid = std::stoll(BodyParser::getParam(req, body, "id", "0")); } catch (...) {}
            db.execute("DELETE FROM promotions WHERE id = :id", {{":id", pid}});
            sendJson(res, {{"success", true}, {"message", "Đã xóa chương trình khuyến mãi."}});
            return;
        }

        sendError(res, "Yêu cầu khuyến mãi không hợp lệ", 400);
    } catch (const std::exception& e) {
        sendJson(res, {{"success", false}, {"message", std::string("Lỗi khuyến mãi: ") + e.what()}}, 500);
    }
}

// ==========================================
// MEDIA TRACKS & JUKEBOX LIBRARY HANDLER
// ==========================================
static std::string decodeId3Text(const unsigned char* data, size_t len) {
    if (!data || len == 0) return "";
    unsigned char enc = data[0];
    const unsigned char* p = data + 1;
    size_t n = len - 1;
    auto trimNulls = [](std::string s) {
        while (!s.empty() && (s.back() == '\0' || s.back() == ' ')) s.pop_back();
        size_t i = 0;
        while (i < s.size() && (s[i] == '\0' || s[i] == ' ')) ++i;
        return s.substr(i);
    };
    if (enc == 3) { // UTF-8
        return trimNulls(std::string(reinterpret_cast<const char*>(p), n));
    }
    if (enc == 0) { // ISO-8859-1 -> UTF-8
        std::string out;
        for (size_t i = 0; i < n; ++i) {
            unsigned char c = p[i];
            if (c == 0) break;
            if (c < 0x80) out.push_back(static_cast<char>(c));
            else { out.push_back(static_cast<char>(0xC0 | (c >> 6))); out.push_back(static_cast<char>(0x80 | (c & 0x3F))); }
        }
        return trimNulls(out);
    }
    if ((enc == 1 || enc == 2) && n >= 2) { // UTF-16
        bool le = (enc == 1 && p[0] == 0xFF && p[1] == 0xFE);
        bool be = (enc == 2) || (enc == 1 && p[0] == 0xFE && p[1] == 0xFF);
        size_t start = (enc == 1 && (le || be)) ? 2 : 0;
        if (!le && !be) le = true;
        std::string out;
        for (size_t i = start; i + 1 < n; i += 2) {
            uint16_t ch = le ? (p[i] | (p[i + 1] << 8)) : ((p[i] << 8) | p[i + 1]);
            if (ch == 0) break;
            if (ch < 0x80) out.push_back(static_cast<char>(ch));
            else if (ch < 0x800) {
                out.push_back(static_cast<char>(0xC0 | (ch >> 6)));
                out.push_back(static_cast<char>(0x80 | (ch & 0x3F)));
            } else {
                out.push_back(static_cast<char>(0xE0 | (ch >> 12)));
                out.push_back(static_cast<char>(0x80 | ((ch >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (ch & 0x3F)));
            }
        }
        return trimNulls(out);
    }
    return "";
}

static std::string cleanMediaText(std::string s) {
    for (char& c : s) {
        if (c == '_') c = ' ';
    }
    // Strip common download/lyric spam suffixes
    static const std::regex spamRe(
        R"(\s*(?:-?\s*320\s*lyrics.*|upload\s*b[oở]i.*|\(Official\s*(?:Music\s*)?Video\)|\(Lyrics?\)|\[Lyrics?\]).*$)",
        std::regex_constants::icase
    );
    s = std::regex_replace(s, spamRe, "");
    s = std::regex_replace(s, std::regex(R"(\s{2,})"), " ");
    while (!s.empty() && (s.front() == ' ' || s.front() == '-')) s.erase(s.begin());
    while (!s.empty() && (s.back() == ' ' || s.back() == '-')) s.pop_back();
    return s;
}

static void extractMp3Metadata(const std::filesystem::path& fpath, std::string& outTitle, std::string& outArtist, std::string& outGenre, int64_t& outDurSec) {
    outTitle.clear();
    outArtist.clear();
    outGenre.clear();
    outDurSec = 210;
    std::ifstream ifs(fpath, std::ios::binary);
    if (!ifs.is_open()) return;
    ifs.seekg(0, std::ios::end);
    size_t fsize = static_cast<size_t>(ifs.tellg());
    ifs.seekg(0, std::ios::beg);

    size_t audioStart = 0;
    unsigned char hdr[10]{};
    if (fsize >= 10 && ifs.read(reinterpret_cast<char*>(hdr), 10) && hdr[0] == 'I' && hdr[1] == 'D' && hdr[2] == '3') {
        uint8_t ver = hdr[3];
        size_t tagSize = ((hdr[6] & 0x7F) << 21) | ((hdr[7] & 0x7F) << 14) | ((hdr[8] & 0x7F) << 7) | (hdr[9] & 0x7F);
        audioStart = std::min(fsize, 10 + tagSize);
        size_t readLen = std::min<size_t>(tagSize, 65536);
        std::vector<unsigned char> buf(readLen);
        if (readLen > 0 && ifs.read(reinterpret_cast<char*>(buf.data()), readLen)) {
            size_t pos = 0;
            while (pos + 10 <= readLen && ver >= 3) {
                if (buf[pos] == 0) break;
                std::string fid(reinterpret_cast<const char*>(&buf[pos]), 4);
                size_t fsz = (ver == 4)
                    ? (((buf[pos + 4] & 0x7F) << 21) | ((buf[pos + 5] & 0x7F) << 14) | ((buf[pos + 6] & 0x7F) << 7) | (buf[pos + 7] & 0x7F))
                    : ((buf[pos + 4] << 24) | (buf[pos + 5] << 16) | (buf[pos + 6] << 8) | buf[pos + 7]);
                pos += 10;
                if (fsz == 0 || pos + fsz > readLen) break;
                if (fid == "TIT2" && outTitle.empty()) outTitle = decodeId3Text(&buf[pos], fsz);
                else if (fid == "TPE1" && outArtist.empty()) outArtist = decodeId3Text(&buf[pos], fsz);
                else if (fid == "TCON" && outGenre.empty()) outGenre = decodeId3Text(&buf[pos], fsz);
                pos += fsz;
            }
        }
    }

    // Fallback ID3v1 at last 128 bytes
    if ((outTitle.empty() || outArtist.empty()) && fsize >= 128) {
        ifs.clear();
        ifs.seekg(static_cast<std::streamoff>(fsize - 128), std::ios::beg);
        char tag[128]{};
        if (ifs.read(tag, 128) && tag[0] == 'T' && tag[1] == 'A' && tag[2] == 'G') {
            auto read30 = [](const char* p) {
                std::string s(p, 30);
                while (!s.empty() && (s.back() == '\0' || s.back() == ' ')) s.pop_back();
                return s;
            };
            if (outTitle.empty()) outTitle = read30(tag + 3);
            if (outArtist.empty()) outArtist = read30(tag + 33);
        }
    }

    // Estimate MP3 duration from first MPEG1 Layer III frame bitrate
    ifs.clear();
    ifs.seekg(static_cast<std::streamoff>(audioStart), std::ios::beg);
    std::vector<unsigned char> scan(std::min<size_t>(fsize - audioStart, 8192));
    if (scan.size() >= 4 && ifs.read(reinterpret_cast<char*>(scan.data()), scan.size())) {
        static const int brTable[16] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0};
        for (size_t i = 0; i + 3 < scan.size(); ++i) {
            if (scan[i] == 0xFF && (scan[i + 1] & 0xE0) == 0xE0) {
                int verBits = (scan[i + 1] >> 3) & 0x03;
                int brIdx = (scan[i + 2] >> 4) & 0x0F;
                int kbps = (verBits == 3) ? brTable[brIdx] : (brIdx > 0 && brIdx < 15 ? 64 : 0);
                if (kbps > 0 && fsize > audioStart) {
                    outDurSec = std::max<int64_t>(10, static_cast<int64_t>(((fsize - audioStart) * 8.0) / (kbps * 1000.0)));
                    break;
                }
            }
        }
    }
}

static std::string makeSafeMediaFilename(const std::string& title, const std::string& artist, const std::string& ext,
                                         const std::filesystem::path& mediaDir, const std::string& currentFilename = "") {
    std::string base = title;
    if (!artist.empty() && artist != "Various Artists" && artist != "CyberNexus Artist" && artist != "Chưa rõ") {
        base += " - " + artist;
    }
    std::string clean;
    for (unsigned char c : base) {
        if (c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') {
            clean.push_back('-');
        } else if (c < 32) {
            continue;
        } else {
            clean.push_back(static_cast<char>(c));
        }
    }
    clean = std::regex_replace(clean, std::regex(R"(\s{2,})"), " ");
    while (!clean.empty() && (clean.front() == ' ' || clean.front() == '.')) clean.erase(clean.begin());
    while (!clean.empty() && (clean.back() == ' ' || clean.back() == '.')) clean.pop_back();
    if (clean.empty()) clean = "track";
    if (clean.size() > 110) clean = clean.substr(0, 110);

    std::string dotExt = (!ext.empty() && ext[0] == '.') ? ext : ("." + (ext.empty() ? "mp3" : ext));
    std::string candidate = clean + dotExt;
    int seq = 2;
    std::error_code ec;
    while (candidate != currentFilename && std::filesystem::exists(mediaDir / std::filesystem::u8path(candidate), ec)) {
        candidate = clean + " (" + std::to_string(seq++) + ")" + dotExt;
    }
    return candidate;
}

static void removeMediaFilesByRelPath(const std::string& relPathRaw) {
    if (relPathRaw.empty()) return;
    std::string fp = relPathRaw;
    while (!fp.empty() && fp.front() == '/') fp.erase(fp.begin());
    if (fp.rfind("assets/media/", 0) != 0 && fp.rfind("uploads/", 0) != 0) return;
    if (fp.find("..") != std::string::npos) return;
    auto& cfg = SaleApp::Config::AppConfig::instance();
    std::error_code ec;
    std::filesystem::path p1 = cfg.getBaseDir() / std::filesystem::u8path(fp);
    std::filesystem::path p2 = cfg.getWebDir() / std::filesystem::u8path(fp);
    if (std::filesystem::exists(p1, ec)) std::filesystem::remove(p1, ec);
    if (std::filesystem::exists(p2, ec)) std::filesystem::remove(p2, ec);
}

static std::string classifyMusicGenre(const std::string& title, const std::string& artist, const std::string& filePath) {
    std::string combined = title + " " + artist + " " + filePath;
    std::string lower = combined;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);

    auto hasAny = [&](const std::vector<std::string>& kws) {
        for (const auto& k : kws) {
            if (lower.find(k) != std::string::npos) return true;
        }
        return false;
    };

    if (hasAny({"edm", "remix", "vinahouse", "club", "dance", "house", "bass", "dj", "party", "nonstop", "trap", "hiphop", "rap", "rock", "soi dong", "sôi động", "night", "tiktok", "mashup", "kuduro", "empyre", "bad boys"})) {
        return "Sôi động / EDM";
    }
    if (hasAny({"lofi", "chill", "acoustic", "piano", "guitar", "jazz", "relax", "cafe", "morning", "instrumental", "ambient", "smooth", "em diu", "êm dịu", "nhe nhang", "nhẹ nhàng"})) {
        return "Êm dịu / Acoustic";
    }
    if (hasAny({"ballad", "bolero", "tru tinh", "trữ tình", "slow", "buon", "buồn", "tinh", "tình", "mua", "mưa", "thuong", "thương", "nho", "nhớ", "trinh", "trịnh", "my tam", "mỹ tâm", "ha anh tuan", "hà anh tuấn"})) {
        return "Ballad";
    }
    if (hasAny({"pop", "vpop", "kpop", "usuk", "hit", "top", "son tung", "sơn tùng", "mono", "erik", "amee", "hieuthuhai", "hoang thuy linh"})) {
        return "Pop";
    }
    if (hasAny({"beat", "cover", "coffee", "tea"})) {
        return "Êm dịu / Acoustic";
    }
    return "Pop";
}

static void ensureMediaScheduleSchema(Database& db) {
    static bool schedMigrated = false;
    if (schedMigrated) return;
    schedMigrated = true;

    db.execute(R"(
        CREATE TABLE IF NOT EXISTS media_time_schedules (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            name TEXT NOT NULL,
            start_time TEXT NOT NULL,
            end_time TEXT NOT NULL,
            genre TEXT NOT NULL,
            eq_preset_name TEXT DEFAULT '',
            is_active INTEGER DEFAULT 1,
            created_at TEXT DEFAULT (datetime('now', 'localtime'))
        )
    )");
    try {
        auto cnt = db.queryScalar("SELECT COUNT(*) FROM media_time_schedules");
        if (cnt.is_number() && cnt.get<int64_t>() == 0) {
            db.execute("INSERT INTO media_time_schedules (name, start_time, end_time, genre, eq_preset_name, is_active) VALUES ('Sáng Thư Giãn', '06:00', '10:30', 'Êm dịu / Acoustic', 'Morning Acoustic', 1)");
            db.execute("INSERT INTO media_time_schedules (name, start_time, end_time, genre, eq_preset_name, is_active) VALUES ('Trưa Cân Bằng', '10:31', '14:00', 'Pop', 'Lunch Lounge', 1)");
            db.execute("INSERT INTO media_time_schedules (name, start_time, end_time, genre, eq_preset_name, is_active) VALUES ('Chiều Sâu Lắng', '14:01', '18:00', 'Ballad', 'Vocal Focus', 1)");
            db.execute("INSERT INTO media_time_schedules (name, start_time, end_time, genre, eq_preset_name, is_active) VALUES ('Tối Sôi Động', '18:01', '22:00', 'Sôi động / EDM', 'Cyber Night Club', 1)");
            db.execute("INSERT INTO media_time_schedules (name, start_time, end_time, genre, eq_preset_name, is_active) VALUES ('Đêm Muộn Êm Ái', '22:01', '05:59', 'Êm dịu / Acoustic', 'Morning Acoustic', 1)");
        }
    } catch (...) {}
}

void ApiHandlers::handleMediaTracks(const httplib::Request& req, httplib::Response& res) {
    try {
        if (!requireModule(res, "mod_media_stream", "Máy Chủ Media Streaming & Smart Jukebox")) return;
        auto& db = Database::instance();
        std::string action = "";
        if (req.has_param("action")) {
            action = req.get_param_value("action");
        }
        if (action.empty()) {
            if (req.path.find("/delete") != std::string::npos) action = "delete";
            else if (req.path.find("/upload") != std::string::npos) action = "upload";
            else if (req.path.find("/rescan") != std::string::npos) action = "rescan";
            else if (req.path.find("/save") != std::string::npos) action = "save";
        }

        json body = json::object();
        std::string contentType = req.get_header_value("Content-Type");
        if (contentType.find("multipart") == std::string::npos && !req.body.empty()) {
            body = parseBody(req);
        }
        if (action.empty()) {
            action = BodyParser::getAction(req, body);
        }

        // 1. Upload audio file(s) (MP3, WAV, FLAC, OGG) - Admin Auth + UploadGuard (SEC-17)
        if (action == "upload" || !req.files.empty()) {
            auto userOpt = AuthService::instance().authenticate(req);
            if (!userOpt || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
                sendError(res, "Chỉ Chủ quán (Admin) mới được tải lên tệp nhạc Jukebox!", userOpt ? 403 : 401);
                return;
            }
            namespace fs = std::filesystem;
            fs::path mediaDir = SaleApp::Config::AppConfig::instance().getBaseDir() / "assets" / "media";
            try { fs::create_directories(mediaDir); } catch (...) {}

            int uploadedCount = 0;
            std::string lastPath = "";
            int64_t lastId = 0;
            std::string lastRejectErr;

            for (const auto& item : req.files) {
                const auto& file = item.second;
                std::string filename = fs::path(file.filename).filename().string();
                if (filename.empty()) continue;

                auto vAud = SaleApp::Security::UploadGuard::validate(file.content, filename, SaleApp::Security::UploadKind::Audio);
                if (!vAud.ok) {
                    lastRejectErr = vAud.error;
                    continue;
                }

                size_t dotPos = filename.find_last_of('.');
                std::string cleanName = cleanMediaText((dotPos != std::string::npos) ? filename.substr(0, dotPos) : filename);
                std::string parsedArtist = "Various Artists";
                std::string parsedTitle = cleanName;
                size_t dashPos = cleanName.find(" - ");
                if (dashPos != std::string::npos && dashPos > 1 && dashPos + 3 < cleanName.size()) {
                    parsedArtist = cleanName.substr(0, dashPos);
                    parsedTitle = cleanName.substr(dashPos + 3);
                }

                // Write temp file first to inspect ID3 tag + duration, then rename to clean safe filename
                std::string tmpName = SaleApp::Security::UploadGuard::makeRandomUuidName("tmp", vAud.ext);
                fs::path tmpPath;
                std::string wErr;
                if (!SaleApp::Security::UploadGuard::writeSafeFile(mediaDir, tmpName, file.content, tmpPath, wErr)) {
                    lastRejectErr = wErr;
                    continue;
                }

                std::string id3Title, id3Artist, id3Genre;
                int64_t duration = 210;
                extractMp3Metadata(tmpPath, id3Title, id3Artist, id3Genre, duration);

                std::string title = req.has_param("title") && !req.get_param_value("title").empty()
                    ? req.get_param_value("title")
                    : (!id3Title.empty() ? cleanMediaText(id3Title) : parsedTitle);
                std::string artist = req.has_param("artist") && !req.get_param_value("artist").empty()
                    ? req.get_param_value("artist")
                    : (!id3Artist.empty() ? cleanMediaText(id3Artist) : parsedArtist);
                std::string genre = req.has_param("genre") ? req.get_param_value("genre") : "";
                if (genre.empty() || genre == "Lossless" || genre == "auto") {
                    if (!id3Genre.empty() && id3Genre != "Other" && id3Genre != "Unknown") {
                        genre = classifyMusicGenre(id3Genre, "", "");
                        if (genre == "Pop" && id3Genre.find("Pop") == std::string::npos && id3Genre.find("pop") == std::string::npos) {
                            genre = id3Genre;
                        }
                    } else {
                        genre = classifyMusicGenre(title, artist, cleanName);
                    }
                }

                std::string saveFile = makeSafeMediaFilename(title, artist, vAud.ext, mediaDir);
                std::error_code ecRen;
                fs::rename(tmpPath, mediaDir / fs::u8path(saveFile), ecRen);
                if (ecRen) saveFile = tmpName;

                std::string relPath = "assets/media/" + saveFile;

                // Check if already in DB
                auto check = db.queryRow("SELECT id FROM media_tracks WHERE file_path = :fp LIMIT 1", {{":fp", relPath}});
                if (check.is_null()) {
                    lastId = db.execute(R"(
                        INSERT INTO media_tracks (title, artist, album, genre, duration_sec, file_path, bitrate, is_active, created_at)
                        VALUES (:ti, :ar, 'Cyber Lounge', :ge, :du, :fp, 320, 1, datetime('now'))
                    )", {
                        {":ti", title}, {":ar", artist}, {":ge", genre}, {":du", duration}, {":fp", relPath}
                    });
                } else {
                    lastId = check.value("id", 0LL);
                }
                lastPath = relPath;
                uploadedCount++;
            }

            if (uploadedCount > 0) {
                sendJson(res, {
                    {"success", true},
                    {"message", "Đã nạp thành công " + std::to_string(uploadedCount) + " bài hát vào kho nhạc!"},
                    {"uploaded_count", uploadedCount},
                    {"track_id", lastId},
                    {"file_path", lastPath}
                });
                return;
            }
            sendError(res, lastRejectErr.empty() ? "Không có tệp âm thanh hợp lệ!" : lastRejectErr, 400);
            return;
        }

        // 2. Save / Edit track
        if (action == "save" || action == "update" || action == "create") {
            int64_t id = 0;
            try { id = std::stoll(BodyParser::getParam(req, body, "id", "0")); } catch (...) {}

            std::string title = BodyParser::getParam(req, body, "title", "");
            std::string artist = BodyParser::getParam(req, body, "artist", "Various Artists");
            std::string album = BodyParser::getParam(req, body, "album", "Cyber Lounge");
            std::string genre = BodyParser::getParam(req, body, "genre", "Acoustic");
            int64_t duration = 180;
            try { duration = std::stoll(BodyParser::getParam(req, body, "duration_sec", "180")); } catch (...) {}
            std::string filePath = BodyParser::getParam(req, body, "file_path", "");
            int64_t isActive = 1;
            try { isActive = std::stoll(BodyParser::getParam(req, body, "is_active", "1")); } catch (...) {}

            if (title.empty()) {
                sendError(res, "Tên bài hát không được để trống!", 400);
                return;
            }

            if (id > 0) {
                auto oldRow = db.queryRow("SELECT file_path, COALESCE(source_type, 'local') as source_type FROM media_tracks WHERE id = :id LIMIT 1", {{":id", id}});
                std::string oldPath = oldRow.is_null() ? "" : oldRow.value("file_path", "");
                std::string srcType = oldRow.is_null() ? "local" : oldRow.value("source_type", "local");
                if (filePath.empty()) filePath = oldPath;

                // Rename physical local audio file when title/artist changes
                if (srcType != "youtube" && !oldPath.empty() && oldPath.rfind("assets/media/", 0) == 0 && oldPath.find("..") == std::string::npos) {
                    namespace fs = std::filesystem;
                    fs::path mediaDir = SaleApp::Config::AppConfig::instance().getBaseDir() / "assets" / "media";
                    fs::path webMediaDir = SaleApp::Config::AppConfig::instance().getWebDir() / "assets" / "media";
                    std::string oldFn = fs::u8path(oldPath).filename().string();
                    std::string ext = fs::u8path(oldPath).extension().string();
                    std::string newFn = makeSafeMediaFilename(title, artist, ext, mediaDir, oldFn);
                    if (newFn != oldFn) {
                        std::error_code ec;
                        fs::path pOld = mediaDir / fs::u8path(oldFn);
                        fs::path pNew = mediaDir / fs::u8path(newFn);
                        if (fs::exists(pOld, ec)) {
                            fs::rename(pOld, pNew, ec);
                            if (!ec) {
                                filePath = "assets/media/" + newFn;
                                fs::path wOld = webMediaDir / fs::u8path(oldFn);
                                if (fs::exists(wOld, ec)) fs::remove(wOld, ec);
                            }
                        }
                    }
                }

                db.execute(R"(
                    UPDATE media_tracks 
                    SET title = :ti, artist = :ar, album = :al, genre = :ge, duration_sec = :du, file_path = :fp, is_active = :ac
                    WHERE id = :id
                )", {
                    {":ti", title}, {":ar", artist}, {":al", album}, {":ge", genre},
                    {":du", duration}, {":fp", filePath}, {":ac", isActive}, {":id", id}
                });
                db.execute("UPDATE media_tracks SET title = :ti WHERE id = :id", {{":ti", title}, {":id", id}});
                db.execute("UPDATE media_jukebox_queue SET track_title = :ti, track_artist = :ar WHERE track_id = :id",
                    {{":ti", title}, {":ar", artist}, {":id", id}});
                sendJson(res, {{"success", true}, {"file_path", filePath}, {"message", "Đã cập nhật bài hát & tên file!"}});
            } else {
                int64_t newId = db.execute(R"(
                    INSERT INTO media_tracks (title, artist, album, genre, duration_sec, file_path, bitrate, is_active, created_at)
                    VALUES (:ti, :ar, :al, :ge, :du, :fp, 320, :ac, datetime('now'))
                )", {
                    {":ti", title}, {":ar", artist}, {":al", album}, {":ge", genre},
                    {":du", duration}, {":fp", filePath}, {":ac", isActive}
                });
                sendJson(res, {{"success", true}, {"message", "Đã thêm bài hát mới vào kho nhạc!", {"track_id", newId}}});
            }
            return;
        }

        // 3. Delete track
        if (action == "delete") {
            int64_t id = 0;
            if (req.has_param("id")) {
                try { id = std::stoll(req.get_param_value("id")); } catch (...) {}
            }
            if (id == 0 && body.is_object() && body.contains("id")) {
                if (body["id"].is_number()) {
                    id = body["id"].get<int64_t>();
                } else if (body["id"].is_string()) {
                    try { id = std::stoll(body["id"].get<std::string>()); } catch (...) {}
                }
            }
            if (id > 0) {
                auto row = db.queryRow("SELECT file_path, COALESCE(source_type, 'local') as source_type FROM media_tracks WHERE id = :id LIMIT 1", {{":id", id}});
                std::string fp = row.is_null() ? "" : row.value("file_path", "");
                std::string st = row.is_null() ? "local" : row.value("source_type", "local");
                db.execute("DELETE FROM media_jukebox_queue WHERE track_id = :id", {{":id", id}});
                db.execute("DELETE FROM media_tracks WHERE id = :id", {{":id", id}});
                if (st != "youtube" && !fp.empty()) {
                    auto other = db.queryRow("SELECT id FROM media_tracks WHERE file_path = :fp LIMIT 1", {{":fp", fp}});
                    if (other.is_null()) removeMediaFilesByRelPath(fp);
                }
                sendJson(res, {{"success", true}, {"message", "Đã xóa bài hát & file khỏi máy chủ!"}});
                return;
            }
            sendError(res, "Thiếu ID bài hát cần xóa!", 400);
            return;
        }

        // 4. Rescan media folder
        if (action == "rescan") {
            namespace fs = std::filesystem;
            fs::path mediaDir = SaleApp::Config::AppConfig::instance().getBaseDir() / "assets" / "media";
            int countAdded = 0;
            if (fs::exists(mediaDir)) {
                for (const auto& entry : fs::directory_iterator(mediaDir)) {
                    if (entry.is_regular_file()) {
                        std::string ext = entry.path().extension().string();
                        std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
                        if (ext == ".mp3" || ext == ".wav" || ext == ".flac" || ext == ".ogg") {
                            std::string stem = entry.path().stem().string();
                            std::string relPath = "assets/media/" + entry.path().filename().string();
                            auto existing = db.queryRow("SELECT id FROM media_tracks WHERE file_path = :fp LIMIT 1", {{":fp", relPath}});
                            if (existing.is_null()) {
                                std::string id3Title, id3Artist, id3Genre;
                                int64_t durSec = 210;
                                extractMp3Metadata(entry.path(), id3Title, id3Artist, id3Genre, durSec);
                                // Skip orphaned random trk_* files that have no ID3 title
                                if (stem.rfind("trk_", 0) == 0 && id3Title.empty()) continue;

                                std::string cleaned = cleanMediaText(stem);
                                std::string parsedTitle = !id3Title.empty() ? cleanMediaText(id3Title) : cleaned;
                                std::string parsedArtist = !id3Artist.empty() ? cleanMediaText(id3Artist) : "Various Artists";
                                if (id3Title.empty()) {
                                    size_t dPos = cleaned.find(" - ");
                                    if (dPos != std::string::npos && dPos > 1 && dPos + 3 < cleaned.size()) {
                                        parsedTitle = cleaned.substr(0, dPos);
                                        if (id3Artist.empty()) parsedArtist = cleaned.substr(dPos + 3);
                                    }
                                }
                                std::string autoGenre = (!id3Genre.empty() && id3Genre != "Other" && id3Genre != "Unknown")
                                    ? classifyMusicGenre(id3Genre, parsedTitle, parsedArtist)
                                    : classifyMusicGenre(parsedTitle, parsedArtist, relPath);
                                db.execute(R"(
                                    INSERT INTO media_tracks (title, artist, album, genre, duration_sec, file_path, bitrate, is_active, created_at)
                                    VALUES (:ti, :ar, 'Local Media Store', :ge, :du, :fp, 320, 1, datetime('now'))
                                )", {{":ti", parsedTitle}, {":ar", parsedArtist}, {":ge", autoGenre}, {":du", durSec}, {":fp", relPath}});
                                countAdded++;
                            }
                        }
                    }
                }
            }
            // MED-01: Prune ghost local tracks whose files no longer exist on disk
            int countRemoved = 0;
            json existingLocal = db.query("SELECT id, file_path, COALESCE(source_type, 'local') as source_type FROM media_tracks");
            for (const auto& et : existingLocal) {
                if (et.value("source_type", "local") == "youtube") continue;
                std::string fp = et.value("file_path", "");
                if (fp.rfind("http://", 0) == 0 || fp.rfind("https://", 0) == 0) continue;
                while (!fp.empty() && fp[0] == '/') fp.erase(fp.begin());
                fs::path pBase = SaleApp::Config::AppConfig::instance().getBaseDir() / fp;
                fs::path pWeb = SaleApp::Config::AppConfig::instance().getWebDir() / fp;
                std::error_code ec1, ec2;
                if (fp.empty() || (!fs::exists(pBase, ec1) && !fs::exists(pWeb, ec2))) {
                    int64_t tid = et.value("id", int64_t(0));
                    if (tid > 0) {
                        db.execute("DELETE FROM media_jukebox_queue WHERE track_id = :id", {{":id", tid}});
                        db.execute("DELETE FROM media_tracks WHERE id = :id", {{":id", tid}});
                        countRemoved++;
                    }
                }
            }
            sendJson(res, {
                {"success", true},
                {"message", "Đã quét xong thư mục nhạc! Nạp thêm " + std::to_string(countAdded) + " bài, dọn " + std::to_string(countRemoved) + " bài mất file."},
                {"added_count", countAdded},
                {"removed_count", countRemoved}
            });
            return;
        }

        // 4.5. Auto-classify genres for all tracks
        if (action == "auto_classify" || req.path == "/api/media/tracks/auto_classify") {
            bool overwrite = (BodyParser::getParam(req, body, "overwrite", "1") != "0");
            json allTracks = db.query("SELECT id, title, artist, file_path, genre FROM media_tracks");
            int updated = 0;
            for (const auto& t : allTracks) {
                int64_t tid = t.value("id", int64_t(0));
                std::string curG = t.value("genre", "");
                if (!overwrite && !curG.empty() && curG != "Lossless" && curG != "Khác") continue;
                std::string newG = classifyMusicGenre(t.value("title", ""), t.value("artist", ""), t.value("file_path", ""));
                if (newG != curG) {
                    db.execute("UPDATE media_tracks SET genre = :g WHERE id = :id", {{":g", newG}, {":id", tid}});
                    updated++;
                }
            }
            sendJson(res, {{"success", true}, {"updated_count", updated}, {"message", "Đã tự động phân loại " + std::to_string(updated) + " bài hát theo thể loại!"}});
            return;
        }

        // 5. Default: Query all tracks
        std::string kw = req.has_param("kw") ? req.get_param_value("kw") : "";
        std::string genre = req.has_param("genre") ? req.get_param_value("genre") : "";

        std::string sql = "SELECT * FROM media_tracks WHERE 1=1";
        std::vector<std::pair<std::string, json>> params;
        if (!kw.empty()) {
            sql += " AND (title LIKE :kw OR artist LIKE :kw)";
            params.push_back({":kw", "%" + kw + "%"});
        }
        if (!genre.empty() && genre != "all") {
            sql += " AND genre = :ge";
            params.push_back({":ge", genre});
        }
        sql += " ORDER BY id ASC";

        auto rows = db.query(sql, params);
        sendJson(res, {
            {"success", true},
            {"count", rows.size()},
            {"tracks", rows}
        });
    } catch (const std::exception& e) {
        sendError(res, std::string("Lỗi kho nhạc: ") + e.what(), 500);
    }
}

// ==========================================
// ROUTE REGISTRATION (Supports both clean & .php)
// ==========================================
void ApiHandlers::registerRoutes(httplib::Server& svr) {
    // POS-CFD-01: In-memory RAM buffer for Dual-Screen & Wireless LAN Tablet Customer Facing Display (Zero SQLite writes)
    static std::mutex g_cfdMtx;
    static json g_cfdState = {{"mode", "idle"}, {"rev", 0}, {"updated_ms", 0}, {"items", json::array()}};
    static uint64_t g_cfdRev = 0;

    svr.Post("/api/pos/cfd_state", [](const httplib::Request& req, httplib::Response& res) {
        try {
            json body = parseBody(req);
            if (!body.is_object()) { sendError(res, "Invalid CFD payload", 400); return; }
            auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            uint64_t newRev = 0;
            {
                std::lock_guard<std::mutex> lk(g_cfdMtx);
                g_cfdRev++;
                newRev = g_cfdRev;
                body["rev"] = newRev;
                body["updated_ms"] = nowMs;
                g_cfdState = std::move(body);
            }
            sendJson(res, {{"success", true}, {"rev", newRev}, {"updated_ms", nowMs}});
        } catch (const std::exception& e) {
            sendError(res, e.what(), 500);
        }
    });

    svr.Get("/api/pos/cfd_state", [](const httplib::Request& req, httplib::Response& res) {
        uint64_t sinceRev = 0;
        if (req.has_param("since")) {
            try { sinceRev = std::stoull(req.get_param_value("since")); } catch (...) {}
        }
        std::lock_guard<std::mutex> lk(g_cfdMtx);
        if (sinceRev > 0 && sinceRev == g_cfdRev) {
            sendJson(res, {{"success", true}, {"unchanged", true}, {"rev", g_cfdRev}});
            return;
        }
        sendJson(res, {{"success", true}, {"unchanged", false}, {"rev", g_cfdRev}, {"state", g_cfdState}});
    });

    // Media Tracks API
    svr.Get("/api/media/tracks", handleMediaTracks);
    svr.Post("/api/media/tracks", handleMediaTracks);
    svr.Post("/api/media/tracks/save", handleMediaTracks);
    svr.Post("/api/media/tracks/delete", handleMediaTracks);
    svr.Post("/api/media/tracks/rescan", handleMediaTracks);
    svr.Post("/api/media/tracks/upload", handleMediaTracks);
    svr.Post("/api/media/tracks/auto_classify", handleMediaTracks);

    // PERF-SLAVE-IDM-01: Endpoint phát âm thanh bọc nhị phân (chống IDM bắt link .mp3/.wav/.flac)
    svr.Get("/api/media/play", [](const httplib::Request& req, httplib::Response& res) {
        if (!req.has_header("X-CNX-Player") || req.get_header_value("X-CNX-Player") != "1") {
            sendJson(res, {{"success", false}, {"code", "PLAYER_HEADER_REQUIRED"}, {"message", "Yêu cầu header trình phát nội bộ hợp lệ."}}, 403);
            return;
        }
        std::string rawPath = req.has_param("path") ? req.get_param_value("path") : "";
        while (!rawPath.empty() && rawPath.front() == '/') rawPath.erase(rawPath.begin());
        if (rawPath.empty() || rawPath.find("..") != std::string::npos || rawPath.find('\\') != std::string::npos || rawPath.find('\0') != std::string::npos) {
            sendJson(res, {{"success", false}, {"message", "Đường dẫn media không hợp lệ."}}, 400);
            return;
        }

        auto& cfg = SaleApp::Config::AppConfig::instance();
        fs::path target;
        if (rawPath.rfind("uploads/", 0) == 0) {
            target = cfg.getUploadsDir() / fs::u8path(rawPath.substr(8));
        } else if (rawPath.rfind("assets/media/", 0) == 0) {
            target = (cfg.getBaseDir() / "assets" / "media") / fs::u8path(rawPath.substr(13));
        } else if (rawPath.rfind("assets/audio/", 0) == 0) {
            target = (cfg.getWebDir() / "assets" / "audio") / fs::u8path(rawPath.substr(13));
        } else {
            sendJson(res, {{"success", false}, {"message", "Thư mục media không được phép."}}, 403);
            return;
        }

        std::error_code ec;
        if (!fs::exists(target, ec) || !fs::is_regular_file(target, ec)) {
            res.status = 404;
            return;
        }
        std::ifstream ifs(target, std::ios::binary);
        if (!ifs.is_open()) {
            res.status = 404;
            return;
        }
        std::string bytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        res.set_header("Cache-Control", "private, max-age=3600");
        res.set_header("X-Content-Type-Options", "nosniff");
        res.set_content(bytes, "application/octet-stream");
    });

    // Media Time-Slot Schedules (Tự động chọn thể loại nhạc theo khung giờ - Gộp chung gói mod_media_stream)
    svr.Get("/api/media/schedules", [](const httplib::Request&, httplib::Response& res) {
        if (!requireModule(res, "mod_media_stream", "Máy Chủ Media Streaming & Smart Jukebox")) return;
        auto& db = Database::instance();
        ensureMediaScheduleSchema(db);
        json schedules = db.query("SELECT * FROM media_time_schedules ORDER BY start_time ASC, id ASC");
        std::string nowTs = getCurrentTimestamp();
        std::string hhmm = (nowTs.size() >= 16) ? nowTs.substr(11, 5) : "12:00";
        json activeSlot = nullptr;
        for (const auto& sl : schedules) {
            if (sl.value("is_active", 1) != 1) continue;
            std::string st = sl.value("start_time", "");
            std::string en = sl.value("end_time", "");
            if (st.size() == 5 && en.size() == 5) {
                bool inRange = (st <= en) ? (hhmm >= st && hhmm <= en) : (hhmm >= st || hhmm <= en);
                if (inRange) { activeSlot = sl; break; }
            }
        }
        std::string activeGenre = (!activeSlot.is_null()) ? activeSlot.value("genre", "Pop") : "Pop";
        auto mRow = db.queryRow("SELECT setting_value FROM store_settings WHERE setting_key = 'jukebox_schedule_enabled' LIMIT 1");
        bool masterEnabled = (mRow.is_null() || getString(mRow, "setting_value", "1") != "0");
        sendJson(res, {
            {"success", true},
            {"master_enabled", masterEnabled},
            {"current_time", hhmm},
            {"active_genre", masterEnabled ? activeGenre : "Tự do"},
            {"active_schedule", masterEnabled ? activeSlot : json(nullptr)},
            {"schedules", schedules}
        });
    });

    svr.Post("/api/media/schedules/toggle_master", [](const httplib::Request& req, httplib::Response& res) {
        if (!requireModule(res, "mod_media_stream", "Máy Chủ Media Streaming & Smart Jukebox")) return;
        auto userOpt = AuthService::instance().authenticate(req);
        if (!userOpt || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
            sendError(res, "Chỉ Chủ quán (Admin) mới được bật/tắt công tắc tổng lịch phát nhạc!", userOpt ? 403 : 401);
            return;
        }
        auto& db = Database::instance();
        json body = parseBody(req);
        std::string en = (BodyParser::getParam(req, body, "enabled", "1") == "0") ? "0" : "1";
        db.execute(
            "INSERT INTO store_settings (setting_key, setting_value) VALUES ('jukebox_schedule_enabled', :v) "
            "ON CONFLICT(setting_key) DO UPDATE SET setting_value = :v",
            {{":v", en}}
        );
        sendJson(res, {
            {"success", true},
            {"master_enabled", en == "1"},
            {"message", en == "1" ? "Đã BẬT chế độ phát & khóa thể loại theo khung giờ!" : "Đã TẮT lịch khung giờ — chuyển sang chế độ chọn nhạc tự do!"}
        });
    });

    svr.Post("/api/media/schedules/save", [](const httplib::Request& req, httplib::Response& res) {
        if (!requireModule(res, "mod_media_stream", "Máy Chủ Media Streaming & Smart Jukebox")) return;
        auto userOpt = AuthService::instance().authenticate(req);
        if (!userOpt || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
            sendError(res, "Chỉ Chủ quán (Admin) mới được thiết lập khung giờ phát nhạc!", 403);
            return;
        }
        auto& db = Database::instance();
        ensureMediaScheduleSchema(db);
        json body = parseBody(req);
        int64_t sid = 0;
        try { sid = std::stoll(BodyParser::getParam(req, body, "id", "0")); } catch (...) {}
        std::string name = BodyParser::getParam(req, body, "name", "");
        std::string startTime = BodyParser::getParam(req, body, "start_time", "");
        std::string endTime = BodyParser::getParam(req, body, "end_time", "");
        std::string genre = BodyParser::getParam(req, body, "genre", "Pop");
        std::string eqPreset = BodyParser::getParam(req, body, "eq_preset_name", "");
        int isActive = 1;
        try { isActive = std::stoi(BodyParser::getParam(req, body, "is_active", "1")) != 0 ? 1 : 0; } catch (...) {}

        if (name.empty() || startTime.size() != 5 || endTime.size() != 5 || genre.empty()) {
            sendError(res, "Vui lòng nhập đầy đủ Tên khung giờ, Giờ bắt đầu/kết thúc (HH:MM) và Thể loại nhạc!", 400);
            return;
        }
        if (sid > 0) {
            db.execute(
                "UPDATE media_time_schedules SET name = :n, start_time = :s, end_time = :e, genre = :g, eq_preset_name = :eq, is_active = :act WHERE id = :id",
                {{":n", name}, {":s", startTime}, {":e", endTime}, {":g", genre}, {":eq", eqPreset}, {":act", isActive}, {":id", sid}}
            );
        } else {
            db.execute(
                "INSERT INTO media_time_schedules (name, start_time, end_time, genre, eq_preset_name, is_active) VALUES (:n, :s, :e, :g, :eq, :act)",
                {{":n", name}, {":s", startTime}, {":e", endTime}, {":g", genre}, {":eq", eqPreset}, {":act", isActive}}
            );
        }
        sendJson(res, {{"success", true}, {"message", "Đã lưu khung giờ phát nhạc!"}});
    });

    svr.Post("/api/media/schedules/delete", [](const httplib::Request& req, httplib::Response& res) {
        if (!requireModule(res, "mod_media_stream", "Máy Chủ Media Streaming & Smart Jukebox")) return;
        auto userOpt = AuthService::instance().authenticate(req);
        if (!userOpt || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
            sendError(res, "Chỉ Chủ quán (Admin) mới được xóa khung giờ phát nhạc!", 403);
            return;
        }
        auto& db = Database::instance();
        ensureMediaScheduleSchema(db);
        json body = parseBody(req);
        int64_t sid = 0;
        try { sid = std::stoll(BodyParser::getParam(req, body, "id", "0")); } catch (...) {}
        if (sid <= 0) {
            sendError(res, "Thiếu ID khung giờ!", 400);
            return;
        }
        db.execute("DELETE FROM media_time_schedules WHERE id = :id", {{":id", sid}});
        sendJson(res, {{"success", true}, {"message", "Đã xóa khung giờ phát nhạc!"}});
    });
    // Auth
    svr.Get("/api/auth", handleAuth);
    svr.Post("/api/auth", handleAuth);

    // Categories
    svr.Get("/api/categories", handleCategories);
    svr.Post("/api/categories", handleCategories);

    // Products
    svr.Get("/api/products", handleProducts);
    svr.Post("/api/products", handleProducts);

    // Tables
    svr.Get("/api/tables", handleTables);
    svr.Post("/api/tables", handleTables);

    // Orders
    svr.Get("/api/orders", handleOrders);
    svr.Post("/api/orders", handleOrders);
    svr.Post("/api/payment/webhook", [](const httplib::Request& req, httplib::Response& res) {
        try {
            auto& db = Database::instance();
            ensureOrderWorkflowSchema(db);
            json body = parseBody(req);

            auto secRow = db.queryRow("SELECT setting_value FROM store_settings WHERE setting_key = 'payment_webhook_secret'");
            std::string cfgSecret = (!secRow.is_null()) ? secRow.value("setting_value", "") : "";
            if (!cfgSecret.empty()) {
                std::string gotSec = req.get_header_value("Authorization");
                if (gotSec.rfind("Apikey ", 0) == 0) gotSec = gotSec.substr(7);
                if (gotSec.rfind("Bearer ", 0) == 0) gotSec = gotSec.substr(7);
                if (gotSec.empty()) gotSec = BodyParser::getParam(req, body, "secret", "");
                std::string xSig = req.get_header_value("X-Signature");
                std::string expectedSig = Dot6Handlers::hmacSha256Hex(cfgSecret, req.body);
                bool sigValid = (!xSig.empty() && xSig == expectedSig);
                if (gotSec != cfgSecret && !sigValid) {
                    sendError(res, "Webhook secret hoặc chữ ký X-Signature không hợp lệ!", 401);
                    return;
                }
            }

            std::string content = BodyParser::getParam(req, body, "content", BodyParser::getParam(req, body, "description", BodyParser::getParam(req, body, "order_code", "")));
            double amount = 0.0;
            try {
                if (body.contains("transferAmount") && body["transferAmount"].is_number()) amount = body["transferAmount"].get<double>();
                else if (body.contains("amount") && body["amount"].is_number()) amount = body["amount"].get<double>();
                else amount = std::stod(BodyParser::getParam(req, body, "amount", "0"));
            } catch (...) {}
            std::string bankRef = BodyParser::getParam(req, body, "referenceCode", BodyParser::getParam(req, body, "id", ""));

            // Match pending unpaid/verifying/partial order whose order_code appears in content (case-insensitive)
            std::string upperContent = content;
            std::transform(upperContent.begin(), upperContent.end(), upperContent.begin(), ::toupper);
            json candidates = db.query("SELECT * FROM orders WHERE status = 'pending' AND payment_status IN ('unpaid', 'verifying', 'partial') ORDER BY id DESC LIMIT 100");
            json matchedOrd;
            for (const auto& c : candidates) {
                std::string oc = getString(c, "order_code", "");
                std::string ocNoDash = oc;
                ocNoDash.erase(std::remove(ocNoDash.begin(), ocNoDash.end(), '-'), ocNoDash.end());
                if ((!oc.empty() && upperContent.find(oc) != std::string::npos) ||
                    (!ocNoDash.empty() && upperContent.find(ocNoDash) != std::string::npos)) {
                    matchedOrd = c;
                    break;
                }
            }
            if (matchedOrd.is_null()) {
                sendJson(res, {{"success", false}, {"message", "Không tìm thấy đơn chờ thanh toán khớp nội dung CK: " + content}}, 404);
                return;
            }

            int64_t oid = getInt(matchedOrd, "id", 0);
            std::string oCode = getString(matchedOrd, "order_code", "");
            std::string tCode = getString(matchedOrd, "table_code", "");
            int64_t tId = getInt(matchedOrd, "table_id", 0);
            double totAmt = getDouble(matchedOrd, "total_amount", 0.0);
            std::string nowStr = getCurrentTimestamp();

            if (amount + 0.5 < totAmt) {
                db.beginTransaction();
                db.execute("UPDATE orders SET payment_status = 'partial', paid_amount = COALESCE(paid_amount, 0) + :amt, bank_ref = :br WHERE id = :id",
                    {{":amt", amount}, {":br", bankRef}, {":id", oid}});
                createOrderAlert(db, oid, oCode, tId, tCode, "payment_partial",
                    "Chuyển khoản THIẾU tiền " + oCode,
                    "Nhận " + std::to_string(static_cast<int64_t>(amount)) + "đ / " + std::to_string(static_cast<int64_t>(totAmt)) + "đ cho đơn " + oCode + ". Chưa chuyển Bếp!",
                    "cashier");
                db.commit();
                sendJson(res, {{"success", true}, {"partial", true}, {"message", "Đã ghi nhận chuyển thiếu tiền; chưa mở khóa Bếp."}});
                return;
            }

            auto autoRow = db.queryRow("SELECT setting_value FROM store_settings WHERE setting_key = 'auto_kitchen_after_qr'");
            bool autoPush = (!autoRow.is_null() && autoRow.value("setting_value", "0") == "1");

            db.beginTransaction();
            db.execute(R"(
                UPDATE orders SET
                    payment_status = 'paid', payment_method = 'banking', paid_amount = :amt,
                    settlement_status = 'settled', payment_verified_by = 'AUTO_WEBHOOK',
                    bank_ref = :br, paid_at = COALESCE(paid_at, :pat)
                WHERE id = :id
            )", {{":amt", amount}, {":br", bankRef}, {":pat", nowStr}, {":id", oid}});
            if (autoPush) {
                db.execute("UPDATE orders SET kitchen_status = 'pending' WHERE id = :id AND COALESCE(kitchen_status, 'pending') IN ('awaiting_payment', 'awaiting_waiter', 'awaiting_kitchen_push')",
                    {{":id", oid}});
            }
            db.execute(R"(
                INSERT INTO payment_transactions (order_id, order_code, tx_type, method, amount, bank_ref, verified_by, note, created_at)
                VALUES (:oid, :oc, 'pay', 'banking', :amt, :br, 'AUTO_WEBHOOK', 'Tự động xác nhận qua Webhook ngân hàng', :cat)
            )", {{":oid", oid}, {":oc", oCode}, {":amt", amount}, {":br", bankRef}, {":cat", nowStr}});
            db.execute("UPDATE order_alerts SET is_ack = 1, ack_by = 'AUTO_WEBHOOK', ack_at = :at WHERE order_id = :oid AND alert_type IN ('qr_payment_pending', 'payment_verifying')",
                {{":at", nowStr}, {":oid", oid}});
            createOrderAlert(db, oid, oCode, tId, tCode, "payment_auto_paid",
                "Đã nhận CK tự động: " + oCode,
                "Webhook ngân hàng xác nhận đủ " + std::to_string(static_cast<int64_t>(amount)) + "đ (" + (autoPush ? "Đã tự chuyển Bếp" : "Sẵn sàng bấm Chuyển Bếp") + ").",
                "cashier");
            db.commit();

            sendJson(res, {{"success", true}, {"order_code", oCode}, {"auto_pushed_kitchen", autoPush}});
        } catch (const std::exception& e) {
            sendError(res, std::string("Webhook error: ") + e.what(), 500);
        }
    });

    // Reports
    svr.Get("/api/reports", handleReports);

    // Finance
    svr.Get("/api/finance", handleFinance);
    svr.Post("/api/finance", handleFinance);

    // Settings (+ backward-compatible /api/settings.php for legacy Control Center OTA healthcheck)
    svr.Get("/api/settings", handleSettings);
    svr.Get("/api/settings.php", handleSettings);
    svr.Post("/api/settings", handleSettings);

    // Users
    svr.Get("/api/users", handleUsers);
    svr.Post("/api/users", handleUsers);

    // Operations
    svr.Get("/api/operations", handleOperations);
    svr.Post("/api/operations", handleOperations);

    // License & SaaS (Giai đoạn 5)
    svr.Get("/api/license", handleLicense);
    svr.Post("/api/license", handleLicense);

    svr.Get("/api/license_client", handleLicenseClient);
    svr.Post("/api/license_client", handleLicenseClient);


    // Advertising & Smart Slides
    svr.Get("/api/advertising", handleAdvertising);
    svr.Post("/api/advertising", handleAdvertising);
    svr.Get("/api/promotions", handlePromotions);
    svr.Post("/api/promotions", handlePromotions);

    // WAN Reverse Long-Polling Tunnel Status & Configuration
    auto handleWanTunnel = [](const httplib::Request& req, httplib::Response& res) {
        auto& auth = AuthService::instance();
        auto userOpt = auth.authenticate(req);
        if (!userOpt.has_value() || userOpt->role != "admin") {
            sendJson(res, {{"success", false}, {"message", "Chỉ Chủ quán (Admin) mới có quyền cấu hình kết nối Master!"}}, 403);
            return;
        }
        if (req.method == "GET") {
            std::string url = SaleApp::Config::AppConfig::instance().getMasterServerUrl();
            json d = SlaveTunnelStatus::instance().toJson(url);
            d["master_fallback_url"] = SaleApp::Config::AppConfig::instance().getMasterFallbackUrl();
            d["net_geo"] = SlaveNetInfoService::instance().toJson();
            sendJson(res, {{"success", true}, {"data", d}});
            return;
        }
        json body = parseBody(req);
        std::string action = body.value("action", "save");
        if (action == "save_location") {
            double lat = body.value("geo_lat", 0.0);
            double lng = body.value("geo_lng", 0.0);
            std::string lbl = body.value("geo_label", "");
            if (lat == 0.0 || lng == 0.0) {
                sendJson(res, {{"success", false}, {"message", "Tọa độ Google Maps không hợp lệ!"}}, 400);
                return;
            }
            SlaveNetInfoService::instance().savePinnedLocation(lat, lng, lbl, "gps");
            SlaveTunnelStatus::instance().requestReconnect();
            std::string url = SaleApp::Config::AppConfig::instance().getMasterServerUrl();
            json d = SlaveTunnelStatus::instance().toJson(url);
            d["net_geo"] = SlaveNetInfoService::instance().toJson();
            sendJson(res, {{"success", true}, {"message", "Đã ghim tọa độ Google Maps chính xác và gửi lên Master!"}, {"data", d}});
            return;
        }
        if (action == "reconnect") {
            SlaveTunnelStatus::instance().requestReconnect();
            std::string url = SaleApp::Config::AppConfig::instance().getMasterServerUrl();
            json d = SlaveTunnelStatus::instance().toJson(url);
            d["net_geo"] = SlaveNetInfoService::instance().toJson();
            sendJson(res, {{"success", true}, {"message", "Đã gửi yêu cầu kết nối lại kênh Master!"}, {"data", d}});
            return;
        }
        std::string newUrl = body.value("master_server_url", "");
        std::string newFallback = body.contains("master_fallback_url") && body["master_fallback_url"].is_string()
            ? body["master_fallback_url"].get<std::string>()
            : SaleApp::Config::AppConfig::instance().getMasterFallbackUrl();
        bool enabled = body.value("enabled", true);
        while (!newUrl.empty() && newUrl.back() == '/') newUrl.pop_back();
        while (!newFallback.empty() && newFallback.back() == '/') newFallback.pop_back();
        std::string finalPrimary = newUrl.empty() ? SaleApp::Config::AppConfig::instance().getMasterServerUrl() : newUrl;
        SaleApp::Config::AppConfig::instance().persistMasterUrls(finalPrimary, newFallback);
        SlaveTunnelStatus::instance().setEnabled(enabled);
        SlaveTunnelStatus::instance().requestReconnect();
        json d = SlaveTunnelStatus::instance().toJson(finalPrimary);
        d["master_fallback_url"] = newFallback;
        sendJson(res, {{"success", true}, {"message", "Đã lưu cấu hình kết nối Master và kết nối lại!"}, {"data", d}});
    };
    svr.Get("/api/wan_tunnel", handleWanTunnel);
    svr.Post("/api/wan_tunnel", handleWanTunnel);

    // Cloud Sync & SQLite Backup (Master Cloud Backup + Local Snapshot)
    auto handleCloudBackup = [](const httplib::Request& req, httplib::Response& res) {
        auto userOpt = AuthService::instance().authenticate(req);
        if (!userOpt.has_value() || userOpt->role != "admin") {
            sendJson(res, {{"success", false}, {"message", "Chỉ Chủ quán (Admin) mới có quyền sao lưu & đồng bộ Cloud!"}}, 403);
            return;
        }
        auto& db = Database::instance();
        json body = parseBody(req);
        std::string action = BodyParser::getParam(req, body, "action", "get_config");
        std::string masterUrl = SaleApp::Config::AppConfig::instance().getMasterServerUrl();
        if (masterUrl.empty()) masterUrl = "http://127.0.0.1:8500";
        std::string fbUrl = SaleApp::Config::AppConfig::instance().getMasterFallbackUrl();

        if (action == "get_config") {
            auto lastRow = db.queryRow("SELECT setting_value FROM store_settings WHERE setting_key = 'last_cloud_backup_at' LIMIT 1");
            std::string lastAt = lastRow.is_null() ? "" : lastRow.value("setting_value", "");
            sendJson(res, {
                {"success", true},
                {"data", {
                    {"master_url", masterUrl},
                    {"master_fallback_url", fbUrl},
                    {"last_backup_at", lastAt},
                    {"host", masterUrl},
                    {"mode", "sqlite_master_cloud"}
                }}
            });
            return;
        }

        if (action == "test_connection") {
            auto tryPing = [](const std::string& url) {
                httplib::Client cli(url);
                cli.set_connection_timeout(3, 0);
                cli.set_read_timeout(4, 0);
                auto r = cli.Get("/api/license/ping");
                return (r && r->status == 200);
            };
            bool ok = tryPing(masterUrl);
            std::string used = masterUrl;
            if (!ok && !fbUrl.empty() && fbUrl != masterUrl) {
                ok = tryPing(fbUrl);
                if (ok) used = fbUrl;
            }
            sendJson(res, {
                {"success", ok},
                {"message", ok ? ("Kết nối Master Cloud Backup thành công (" + used + ")!") : ("Không thể kết nối tới Master Server (" + masterUrl + ").")},
                {"master_url", used}
            }, ok ? 200 : 502);
            return;
        }

        if (action == "sync_data" || action == "backup_now") {
            if (!requireModule(res, "cloud_sync_backup", "Sao Lưu & Đồng Bộ Đám Mây")) return;
            fs::path dbPath = SaleApp::Config::AppConfig::instance().getDatabasePath();
            fs::path backupDir = SaleApp::Config::AppConfig::instance().getBaseDir() / "backups";
            std::error_code ec;
            fs::create_directories(backupDir, ec);
            std::string ts = getCurrentTimestamp();
            for (char& c : ts) if (c == ':' || c == ' ' || c == '-') c = '_';
            fs::path localSnap = backupDir / ("store_local_" + ts + ".db");
            try {
                db.execute("VACUUM INTO '" + localSnap.string() + "'");
            } catch (...) {
                fs::copy_file(dbPath, localSnap, fs::copy_options::overwrite_existing, ec);
            }
            if (!fs::exists(localSnap)) {
                sendError(res, "Không thể tạo bản sao lưu dữ liệu cục bộ!", 500);
                return;
            }
            std::ifstream ifs(localSnap, std::ios::binary);
            std::string payload((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
            ifs.close();

            std::string licKey = resolveRawLicenseKey();
            std::string mid = LicenseService::instance().getMachineId();
            auto uploadSnap = [&](const std::string& url) {
                httplib::Client cli(url);
                cli.set_connection_timeout(5, 0);
                cli.set_read_timeout(30, 0);
                httplib::Headers hdrs = {{"X-License-Key", licKey}, {"X-Machine-Id", mid}};
                return cli.Post("/api/slave/backup", hdrs, payload, "application/octet-stream");
            };
            auto upRes = uploadSnap(masterUrl);
            if ((!upRes || upRes->status != 200) && !fbUrl.empty() && fbUrl != masterUrl) {
                upRes = uploadSnap(fbUrl);
            }
            bool cloudOk = (upRes && upRes->status == 200);
            if (cloudOk) {
                db.execute(
                    "INSERT INTO store_settings (setting_key, setting_value) VALUES ('last_cloud_backup_at', :v) "
                    "ON CONFLICT(setting_key) DO UPDATE SET setting_value = :v",
                    {{":v", getCurrentTimestamp()}}
                );
            }
            sendJson(res, {
                {"success", true},
                {"cloud_uploaded", cloudOk},
                {"local_backup", localSnap.filename().string()},
                {"size_bytes", payload.size()},
                {"message", cloudOk ? "Đã sao lưu dữ liệu cục bộ và đồng bộ đám mây CyberNexus OS thành công!" : "Đã lưu bản sao lưu dữ liệu cục bộ (đám mây đang ngoại tuyến)."}
            });
            return;
        }
        sendError(res, "Invalid cloud backup action", 400);
    };
    svr.Get("/api/cloud_backup", handleCloudBackup);
    svr.Post("/api/cloud_backup", handleCloudBackup);

    // =========================================================================
    // BKP-LOC-05: Local Store Backup & 1-Click Restore (Admin Only, Offline-Safe)
    // =========================================================================
    auto isSafeBackupFilename = [](const std::string& fn) -> bool {
        if (fn.empty() || fn.size() > 120) return false;
        if (fn.find("..") != std::string::npos || fn.find('/') != std::string::npos || fn.find('\\') != std::string::npos) return false;
        if (fn.size() < 4 || fn.substr(fn.size() - 3) != ".db") return false;
        for (unsigned char c : fn) {
            if (!std::isalnum(c) && c != '_' && c != '-' && c != '.') return false;
        }
        return true;
    };

    auto verifySqliteBackupCandidate = [](const std::filesystem::path& candPath, std::string& errOut) -> bool {
        namespace fs = std::filesystem;
        std::error_code ec;
        if (!fs::exists(candPath, ec) || !fs::is_regular_file(candPath, ec)) {
            errOut = "File sao lưu không tồn tại.";
            return false;
        }
        auto fsz = fs::file_size(candPath, ec);
        if (ec || fsz < 4096) {
            errOut = "File sao lưu quá nhỏ hoặc bị hỏng.";
            return false;
        }
        std::ifstream ifs(candPath, std::ios::binary);
        char hdr[16] = {0};
        ifs.read(hdr, 16);
        if (ifs.gcount() < 16 || std::memcmp(hdr, "SQLite format 3\0", 16) != 0) {
            errOut = "File không đúng định dạng cơ sở dữ liệu SQLite (.db).";
            return false;
        }
        ifs.close();
        sqlite3* testDb = nullptr;
        if (sqlite3_open_v2(candPath.string().c_str(), &testDb, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK || !testDb) {
            if (testDb) sqlite3_close(testDb);
            errOut = "Không thể mở file SQLite (file có thể bị hỏng).";
            return false;
        }
        bool integrityOk = false;
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(testDb, "PRAGMA quick_check;", -1, &st, nullptr) == SQLITE_OK && st) {
            if (sqlite3_step(st) == SQLITE_ROW) {
                const unsigned char* txt = sqlite3_column_text(st, 0);
                if (txt && std::string(reinterpret_cast<const char*>(txt)) == "ok") integrityOk = true;
            }
            sqlite3_finalize(st);
        }
        bool hasCoreTable = false;
        if (integrityOk && sqlite3_prepare_v2(testDb, "SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name IN ('users','store_settings','products','orders');", -1, &st, nullptr) == SQLITE_OK && st) {
            if (sqlite3_step(st) == SQLITE_ROW && sqlite3_column_int(st, 0) >= 2) hasCoreTable = true;
            sqlite3_finalize(st);
        }
        sqlite3_close(testDb);
        if (!integrityOk) {
            errOut = "Kiểm tra toàn vẹn SQLite (PRAGMA quick_check) thất bại — file đã bị lỗi.";
            return false;
        }
        if (!hasCoreTable) {
            errOut = "File SQLite này không phải cơ sở dữ liệu của quán CyberNexus OS.";
            return false;
        }
        return true;
    };

    svr.Get("/api/local_backups", [](const httplib::Request& req, httplib::Response& res) {
        auto userOpt = AuthService::instance().authenticate(req);
        if (!userOpt.has_value() || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
            sendError(res, "Chỉ Chủ quán (Admin) mới có quyền xem danh sách sao lưu cục bộ!", 403);
            return;
        }
        namespace fs = std::filesystem;
        fs::path backupDir = SaleApp::Config::AppConfig::instance().getBaseDir() / "backups";
        fs::path curDbPath = SaleApp::Config::AppConfig::instance().getDatabasePath();
        std::error_code ec;
        fs::create_directories(backupDir, ec);

        struct BkpEntry {
            std::string filename;
            uintmax_t sizeBytes;
            std::time_t mtime;
            std::string modifiedAt;
            std::string category;
        };
        std::vector<BkpEntry> items;
        for (const auto& entry : fs::directory_iterator(backupDir, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            std::string fn = entry.path().filename().string();
            if (fn.size() < 4 || fn.substr(fn.size() - 3) != ".db") continue;
            if (fn.rfind("restore_upload_", 0) == 0 || fn.rfind("clone_src_", 0) == 0) continue;
            uintmax_t sz = entry.file_size(ec);
            auto ftime = entry.last_write_time(ec);
            auto sctp = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
                ftime - fs::file_time_type::clock::now() + std::chrono::system_clock::now()
            );
            std::time_t tt = std::chrono::system_clock::to_time_t(sctp);
            std::tm tmBuf{};
#ifdef _WIN32
            localtime_s(&tmBuf, &tt);
#else
            localtime_r(&tt, &tmBuf);
#endif
            char tstr[32];
            std::strftime(tstr, sizeof(tstr), "%Y-%m-%d %H:%M:%S", &tmBuf);
            std::string cat = "other";
            if (fn.rfind("auto_", 0) == 0) cat = "auto";
            else if (fn.rfind("manual_", 0) == 0 || fn.rfind("store_local_", 0) == 0) cat = "manual";
            else if (fn.rfind("pre_", 0) == 0) cat = "pre_restore";
            items.push_back({fn, sz, tt, std::string(tstr), cat});
        }
        std::sort(items.begin(), items.end(), [](const BkpEntry& a, const BkpEntry& b) {
            if (a.mtime != b.mtime) return a.mtime > b.mtime;
            return a.filename > b.filename;
        });

        json arr = json::array();
        for (const auto& it : items) {
            arr.push_back({
                {"filename", it.filename},
                {"size_bytes", it.sizeBytes},
                {"modified_at", it.modifiedAt},
                {"category", it.category}
            });
        }
        uintmax_t curDbSize = fs::exists(curDbPath, ec) ? fs::file_size(curDbPath, ec) : 0;
        sendJson(res, {
            {"success", true},
            {"backup_dir", backupDir.string()},
            {"current_db_size", curDbSize},
            {"backups", arr}
        });
    });

    svr.Post("/api/local_backups/create", [](const httplib::Request& req, httplib::Response& res) {
        auto userOpt = AuthService::instance().authenticate(req);
        if (!userOpt.has_value() || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
            sendError(res, "Chỉ Chủ quán (Admin) mới có quyền tạo bản sao lưu cục bộ!", 403);
            return;
        }
        namespace fs = std::filesystem;
        fs::path dbPath = SaleApp::Config::AppConfig::instance().getDatabasePath();
        fs::path backupDir = SaleApp::Config::AppConfig::instance().getBaseDir() / "backups";
        std::error_code ec;
        fs::create_directories(backupDir, ec);

        std::time_t now = std::time(nullptr);
        std::tm tmBuf{};
#ifdef _WIN32
        localtime_s(&tmBuf, &now);
#else
        localtime_r(&now, &tmBuf);
#endif
        char ts[32];
        std::strftime(ts, sizeof(ts), "%Y%m%d_%H%M%S", &tmBuf);
        fs::path snapPath = backupDir / (std::string("manual_") + ts + ".db");
        std::string escPath = snapPath.string();
        size_t pos = 0;
        while ((pos = escPath.find("'", pos)) != std::string::npos) { escPath.replace(pos, 1, "''"); pos += 2; }
        bool snapOk = Database::instance().execute("VACUUM INTO '" + escPath + "'");
        if (!snapOk || !fs::exists(snapPath, ec)) {
            fs::copy_file(dbPath, snapPath, fs::copy_options::overwrite_existing, ec);
        }
        if (!fs::exists(snapPath, ec)) {
            sendError(res, "Không thể tạo bản sao lưu cục bộ!", 500);
            return;
        }
        uintmax_t sz = fs::file_size(snapPath, ec);

        // Rotate manual_*.db keeping newest 15 files
        std::vector<fs::path> manuals;
        for (const auto& entry : fs::directory_iterator(backupDir, ec)) {
            std::string fn = entry.path().filename().string();
            if (fn.rfind("manual_", 0) == 0 && fn.size() > 3 && fn.substr(fn.size() - 3) == ".db") {
                manuals.push_back(entry.path());
            }
        }
        std::sort(manuals.begin(), manuals.end());
        while (manuals.size() > 15) {
            fs::remove(manuals.front(), ec);
            manuals.erase(manuals.begin());
        }

        sendJson(res, {
            {"success", true},
            {"filename", snapPath.filename().string()},
            {"size_bytes", sz},
            {"message", "Đã tạo bản sao lưu cục bộ thành công: " + snapPath.filename().string()}
        });
    });

    svr.Get("/api/local_backups/download", [isSafeBackupFilename](const httplib::Request& req, httplib::Response& res) {
        auto userOpt = AuthService::instance().authenticate(req);
        if (!userOpt.has_value() || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
            sendError(res, "Chỉ Chủ quán (Admin) mới có quyền tải bản sao lưu!", 403);
            return;
        }
        std::string fn = req.has_param("file") ? req.get_param_value("file") : "";
        if (!isSafeBackupFilename(fn)) {
            sendError(res, "Tên file sao lưu không hợp lệ!", 400);
            return;
        }
        namespace fs = std::filesystem;
        fs::path fpath = SaleApp::Config::AppConfig::instance().getBaseDir() / "backups" / fn;
        std::error_code ec;
        if (!fs::exists(fpath, ec) || !fs::is_regular_file(fpath, ec)) {
            sendError(res, "Không tìm thấy file sao lưu!", 404);
            return;
        }
        std::ifstream ifs(fpath, std::ios::binary);
        std::string data((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        res.set_header("Content-Disposition", "attachment; filename=\"" + fn + "\"");
        res.set_content(data, "application/octet-stream");
    });

    svr.Post("/api/local_backups/restore", [isSafeBackupFilename, verifySqliteBackupCandidate](const httplib::Request& req, httplib::Response& res) {
        auto userOpt = AuthService::instance().authenticate(req);
        if (!userOpt.has_value() || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
            sendError(res, "Chỉ Chủ quán (Admin) mới có quyền khôi phục dữ liệu!", 403);
            return;
        }
        namespace fs = std::filesystem;
        fs::path backupDir = SaleApp::Config::AppConfig::instance().getBaseDir() / "backups";
        std::error_code ec;
        fs::create_directories(backupDir, ec);

        std::time_t now = std::time(nullptr);
        std::tm tmBuf{};
#ifdef _WIN32
        localtime_s(&tmBuf, &now);
#else
        localtime_r(&now, &tmBuf);
#endif
        char ts[32];
        std::strftime(ts, sizeof(ts), "%Y%m%d_%H%M%S", &tmBuf);

        fs::path sourcePath;
        bool removeSourceAfter = false;
        std::string sourceLabel;

        if (req.has_file("file")) {
            auto uploaded = req.get_file_value("file");
            if (uploaded.content.size() < 4096 || uploaded.content.size() > 500ULL * 1024 * 1024) {
                sendError(res, "Kích thước file tải lên không hợp lệ (4KB - 500MB).", 400);
                return;
            }
            sourcePath = backupDir / (std::string("restore_upload_") + ts + ".db");
            removeSourceAfter = true;
            sourceLabel = uploaded.filename.empty() ? "uploaded.db" : uploaded.filename;
            std::ofstream ofs(sourcePath, std::ios::binary | std::ios::trunc);
            ofs.write(uploaded.content.data(), static_cast<std::streamsize>(uploaded.content.size()));
            ofs.close();
        } else {
            json body = parseBody(req);
            std::string fn = body.value("filename", "");
            if (!isSafeBackupFilename(fn)) {
                sendError(res, "Vui lòng chọn file sao lưu hợp lệ!", 400);
                return;
            }
            sourcePath = backupDir / fn;
            sourceLabel = fn;
        }

        std::string errMsg;
        if (!verifySqliteBackupCandidate(sourcePath, errMsg)) {
            if (removeSourceAfter) fs::remove(sourcePath, ec);
            sendError(res, errMsg, 400);
            return;
        }

        // 1. Always take an automatic pre-restore safety snapshot of the current DB
        fs::path preSnap = backupDir / (std::string("pre_restore_") + ts + ".db");
        std::string escPre = preSnap.string();
        size_t p1 = 0;
        while ((p1 = escPre.find("'", p1)) != std::string::npos) { escPre.replace(p1, 1, "''"); p1 += 2; }
        Database::instance().execute("VACUUM INTO '" + escPre + "'");

        // 2. Read validated backup bytes into memory before closing DB
        std::ifstream ifs(sourcePath, std::ios::binary);
        std::string dbBytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        ifs.close();
        if (removeSourceAfter) fs::remove(sourcePath, ec);

        if (dbBytes.size() < 4096) {
            sendError(res, "Không đọc được nội dung file sao lưu.", 500);
            return;
        }

        // 3. Atomically replace live DB and re-open
        std::string curDbPath = SaleApp::Config::AppConfig::instance().getDatabasePath().string();
        Database::instance().close();
        fs::remove(curDbPath + "-wal", ec);
        fs::remove(curDbPath + "-shm", ec);
        bool writeOk = false;
        {
            std::ofstream ofs(curDbPath, std::ios::binary | std::ios::trunc);
            if (ofs.is_open()) {
                ofs.write(dbBytes.data(), static_cast<std::streamsize>(dbBytes.size()));
                ofs.flush();
                writeOk = ofs.good();
            }
        }
        bool reopened = Database::instance().open(curDbPath);
        if (!writeOk || !reopened) {
            // Emergency rollback to pre_restore snapshot
            if (fs::exists(preSnap, ec)) {
                Database::instance().close();
                fs::copy_file(preSnap, curDbPath, fs::copy_options::overwrite_existing, ec);
                Database::instance().open(curDbPath);
            }
            sendError(res, "Khôi phục thất bại, hệ thống đã tự động hoàn tác về dữ liệu trước đó!", 500);
            return;
        }

        sendJson(res, {
            {"success", true},
            {"restored_from", sourceLabel},
            {"pre_backup", preSnap.filename().string()},
            {"message", "Đã khôi phục dữ liệu thành công từ [" + sourceLabel + "]! Bản dự phòng an toàn trước khi khôi phục: " + preSnap.filename().string()}
        });
    });

    svr.Delete("/api/local_backups", [isSafeBackupFilename](const httplib::Request& req, httplib::Response& res) {
        auto userOpt = AuthService::instance().authenticate(req);
        if (!userOpt.has_value() || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
            sendError(res, "Chỉ Chủ quán (Admin) mới có quyền xóa file sao lưu!", 403);
            return;
        }
        std::string fn = req.has_param("file") ? req.get_param_value("file") : "";
        if (fn.empty()) {
            json body = parseBody(req);
            fn = body.value("filename", "");
        }
        if (!isSafeBackupFilename(fn)) {
            sendError(res, "Tên file sao lưu không hợp lệ!", 400);
            return;
        }
        namespace fs = std::filesystem;
        fs::path fpath = SaleApp::Config::AppConfig::instance().getBaseDir() / "backups" / fn;
        std::error_code ec;
        if (!fs::exists(fpath, ec)) {
            sendError(res, "Không tìm thấy file sao lưu!", 404);
            return;
        }
        fs::remove(fpath, ec);
        if (ec) {
            sendError(res, "Không thể xóa file sao lưu!", 500);
            return;
        }
        sendJson(res, {{"success", true}, {"message", "Đã xóa file sao lưu " + fn}});
    });

    // AI Key Verification & Secure Auto-Save
    svr.Post("/api/ai/test", [](const httplib::Request& req, httplib::Response& res) {
        auto userOpt = AuthService::instance().authenticate(req);
        if (!userOpt.has_value() || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
            sendError(res, "Chỉ Chủ quán (Admin) mới có quyền kiểm tra & lưu API Key!", 403);
            return;
        }
        auto& db = Database::instance();
        json body = parseBody(req);
        std::string passedKey = body.value("gemini_api_key", "");
        bool saveOnSuccess = body.value("save_on_success", true);
        std::string apiKey = resolveGeminiApiKey(db, passedKey);
        if (apiKey.empty()) {
            sendError(res, "Vui lòng dán mã Gemini API Key để kiểm tra!", 400);
            return;
        }
        int modelCount = 0;
        std::vector<std::string> samples;
        std::string err;
        if (!SaleApp::AI::geminiVerifyKey(apiKey, modelCount, samples, err)) {
            sendError(res, "API Key không hợp lệ hoặc bị từ chối: " + err, 400);
            return;
        }
        bool saved = false;
        if (saveOnSuccess && !passedKey.empty() && passedKey.find("•••") == std::string::npos && passedKey.find("***") == std::string::npos) {
            db.execute(
                "INSERT INTO store_settings (setting_key, setting_value) VALUES ('gemini_api_key', :v) "
                "ON CONFLICT(setting_key) DO UPDATE SET setting_value = :v",
                {{":v", passedKey}}
            );
            saved = true;
        }
        sendJson(res, {
            {"success", true},
            {"saved", saved},
            {"model_count", modelCount},
            {"sample_models", samples},
            {"message", "Kết nối Gemini thành công (" + std::to_string(modelCount) + " models khả dụng)! Key đã được lưu & ẩn bảo mật."}
        });
    });

    // AI Copilot Q&A (Tính phí AI Credit qua Master Proxy khi dùng Gemini; fallback offline miễn phí)
    auto buildCopilotSummary = [](Database& db, const std::string& question, bool allowPaidAi) -> json {
        std::string today = getCurrentDate();
        auto revRow = db.queryRow("SELECT COUNT(*) as cnt, COALESCE(SUM(total_amount), 0) as rev FROM orders WHERE status = 'completed' AND date(created_at) = :d", {{":d", today}});
        int64_t ordCnt = revRow.is_null() ? 0 : revRow.value("cnt", int64_t(0));
        double rev = revRow.is_null() ? 0.0 : revRow.value("rev", 0.0);
        json topDishes = db.query(
            "SELECT oi.product_name, SUM(oi.quantity) as qty FROM order_items oi "
            "JOIN orders o ON oi.order_id = o.id WHERE o.status = 'completed' AND date(o.created_at) = :d "
            "GROUP BY oi.product_name ORDER BY qty DESC LIMIT 5", {{":d", today}}
        );
        auto lowMats = db.query("SELECT name, quantity, min_quantity, unit FROM materials WHERE quantity <= min_quantity LIMIT 5");
        auto voidRow = db.queryScalar("SELECT COUNT(*) FROM orders WHERE status = 'cancelled' AND date(created_at) = :d", {{":d", today}});
        int64_t voidCnt = voidRow.is_number() ? voidRow.get<int64_t>() : 0;
        auto rushRow = db.queryScalar("SELECT COALESCE(SUM(rush_count), 0) FROM orders WHERE date(created_at) = :d", {{":d", today}});
        int64_t rushCnt = rushRow.is_number() ? rushRow.get<int64_t>() : 0;

        std::ostringstream ctxSs;
        ctxSs << "Ngay " << today << ": Doanh thu=" << static_cast<int64_t>(rev) << " VND, Don hoan tat=" << ordCnt
              << ", Don huy=" << voidCnt << ", Luot hoi Bep=" << rushCnt
              << ". Top mon=" << topDishes.dump() << ". Nguyen lieu sap het=" << lowMats.dump();

        std::string answer;
        std::string engine = "offline_analytics";
        int64_t creditsCharged = 0;
        json aiQuota = nullptr;

        if (allowPaidAi) {
            std::string prompt = "Bạn là CyberNexus AI Copilot trợ lý chủ quán F&B. Dựa vào dữ liệu thật sau: " + ctxSs.str()
                + "\nHãy trả lời ngắn gọn, súc tích bằng tiếng Việt cho câu hỏi: " + question;
            std::string apiKey = resolveGeminiApiKey(db, "");
            if (!apiKey.empty()) {
                json contents = json::array({{{"parts", json::array({{{"text", prompt}}})}}});
                std::string modelUsed, err;
                if (SaleApp::AI::geminiGenerateContentText(apiKey, contents, false, answer, modelUsed, err) && !answer.empty()) {
                    engine = "local_gemini (" + modelUsed + ")";
                }
            } else {
                json proxyResp;
                std::string pErr;
                if (callMasterAiProxy({{"action", "copilot_chat"}, {"prompt", prompt}}, proxyResp, pErr) && proxyResp.value("success", false)) {
                    answer = proxyResp.value("answer", "");
                    engine = "master_ai_proxy (" + proxyResp.value("ai_engine", "gemini") + ")";
                    creditsCharged = proxyResp.value("credits_charged", int64_t(1));
                    if (proxyResp.contains("ai_quota")) aiQuota = proxyResp["ai_quota"];
                }
            }
        }

        if (answer.empty()) {
            std::ostringstream off;
            off << "📊 Báo cáo nhanh hôm nay (" << today << "):\n"
                << "• Doanh thu: " << static_cast<int64_t>(rev) << " đ (" << ordCnt << " đơn hoàn tất)\n"
                << "• Đơn hủy: " << voidCnt << " | Lượt hối Bếp: " << rushCnt << "\n";
            if (!topDishes.empty()) {
                off << "• Món bán chạy: " << topDishes[0].value("product_name", "") << " (" << topDishes[0].value("qty", 0) << ")\n";
            }
            if (!lowMats.empty()) {
                off << "⚠️ Nguyên liệu sắp hết (" << lowMats.size() << "): ";
                for (size_t i = 0; i < lowMats.size(); ++i) {
                    if (i > 0) off << ", ";
                    off << lowMats[i].value("name", "") << " (" << lowMats[i].value("stock_qty", 0.0) << " " << lowMats[i].value("unit", "") << ")";
                }
            } else {
                off << "✅ Tồn kho nguyên liệu đang ổn định.";
            }
            answer = off.str();
        }
        return {
            {"success", true},
            {"engine", engine},
            {"credits_charged", creditsCharged},
            {"ai_quota", aiQuota},
            {"answer", answer},
            {"snapshot", {{"revenue", rev}, {"orders", ordCnt}, {"voids", voidCnt}, {"rushes", rushCnt}}}
        };
    };

    svr.Post("/api/ai/copilot", [buildCopilotSummary](const httplib::Request& req, httplib::Response& res) {
        auto userOpt = AuthService::instance().authenticate(req);
        if (!userOpt.has_value() || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
            sendError(res, "Chỉ Chủ quán (Admin) mới được sử dụng AI Copilot!", 403);
            return;
        }
        auto& db = Database::instance();
        json body = parseBody(req);
        std::string question = getString(body, "question", "Tóm tắt tình hình kinh doanh hôm nay");
        bool useAi = body.value("use_ai", true);
        sendJson(res, buildCopilotSummary(db, question, useAi));
    });

    // Telegram Bot Test & Webhook (Cảnh báo & Hỏi đáp nhanh cho Chủ quán)
    auto sendTelegramText = [](const std::string& botToken, const std::string& chatId, const std::string& text, std::string& errOut) -> bool {
        if (botToken.empty() || chatId.empty()) { errOut = "Thiếu Telegram Bot Token hoặc Chat ID"; return false; }
        std::string url = "https://api.telegram.org/bot" + botToken + "/sendMessage";
        json payload = {{"chat_id", chatId}, {"text", text}};
        int st = 0;
        std::string rawResp;
        return SaleApp::AI::winHttpUrlPostJson(url, payload.dump(), st, rawResp, errOut) && st >= 200 && st < 300;
    };

    svr.Post("/api/telegram/test", [sendTelegramText, buildCopilotSummary](const httplib::Request& req, httplib::Response& res) {
        auto userOpt = AuthService::instance().authenticate(req);
        if (!userOpt || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
            sendError(res, "Chỉ Chủ quán (Admin) mới được cấu hình Telegram Bot!", 403);
            return;
        }
        auto& db = Database::instance();
        json body = parseBody(req);
        std::string token = getString(body, "telegram_bot_token");
        std::string chatId = getString(body, "telegram_chat_id");
        if (!token.empty()) {
            db.execute("INSERT INTO store_settings (setting_key, setting_value) VALUES ('telegram_bot_token', :v) ON CONFLICT(setting_key) DO UPDATE SET setting_value = :v", {{":v", token}});
        } else {
            auto r = db.queryRow("SELECT setting_value FROM store_settings WHERE setting_key = 'telegram_bot_token'");
            if (!r.is_null()) token = r.value("setting_value", "");
        }
        if (!chatId.empty()) {
            db.execute("INSERT INTO store_settings (setting_key, setting_value) VALUES ('telegram_chat_id', :v) ON CONFLICT(setting_key) DO UPDATE SET setting_value = :v", {{":v", chatId}});
        } else {
            auto r = db.queryRow("SELECT setting_value FROM store_settings WHERE setting_key = 'telegram_chat_id'");
            if (!r.is_null()) chatId = r.value("setting_value", "");
        }
        json snap = buildCopilotSummary(db, "Tóm tắt hôm nay", false);
        std::string err;
        if (!sendTelegramText(token, chatId, "🤖 [CyberNexus AI Copilot]\nKết nối Telegram thành công!\n\n" + snap.value("answer", ""), err)) {
            sendError(res, "Không gửi được tin nhắn Telegram: " + err, 400);
            return;
        }
        sendJson(res, {{"success", true}, {"message", "Đã lưu cấu hình và gửi báo cáo thử qua Telegram thành công!"}});
    });

    svr.Post("/api/telegram/webhook", [sendTelegramText, buildCopilotSummary](const httplib::Request& req, httplib::Response& res) {
        try {
            json body = parseBody(req);
            if (!body.contains("message")) { sendJson(res, {{"ok", true}}); return; }
            std::string text = body["message"].value("text", "");
            int64_t chatIdNum = body["message"]["chat"].value("id", int64_t(0));
            std::string chatId = std::to_string(chatIdNum);
            auto& db = Database::instance();
            auto tkRow = db.queryRow("SELECT setting_value FROM store_settings WHERE setting_key = 'telegram_bot_token'");
            std::string token = tkRow.is_null() ? "" : tkRow.value("setting_value", "");
            if (token.empty() || text.empty()) { sendJson(res, {{"ok", true}}); return; }

            bool usePaidAi = !(text == "/doanhthu" || text == "/tonkho" || text == "/audit" || text == "/kpi");
            std::string q = (text == "/doanhthu") ? "Tóm tắt doanh thu hôm nay"
                : ((text == "/tonkho") ? "Kiểm tra nguyên liệu sắp hết"
                : ((text == "/audit" || text == "/kpi") ? "Tóm tắt đơn hủy và lượt hối bếp hôm nay" : text));
            json ans = buildCopilotSummary(db, q, usePaidAi);
            std::string err;
            sendTelegramText(token, chatId, ans.value("answer", ""), err);
            sendJson(res, {{"ok", true}});
        } catch (...) {
            sendJson(res, {{"ok", true}});
        }
    });

    // AI Smart Ambient & Jukebox Lyric Moderation (Gộp chung gói mod_media_stream)
    svr.Post("/api/media/moderate_song", [](const httplib::Request& req, httplib::Response& res) {
        if (!requireModule(res, "mod_media_stream", "Máy Chủ Media Streaming & Smart Jukebox")) return;
        json body = parseBody(req);
        std::string title = getString(body, "title", "");
        std::string artist = getString(body, "artist", "");
        std::string combined = title + " " + artist;
        std::string lower = combined;
        std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);

        static const std::vector<std::string> blocked = {"xxx", "porn", "sex", "chửi thề", "bạo lực", "ma túy"};
        for (const auto& kw : blocked) {
            if (lower.find(kw) != std::string::npos) {
                sendJson(res, {{"success", false}, {"allowed", false}, {"reason", "Nội dung bài hát không phù hợp không gian quán."}}, 400);
                return;
            }
        }
        std::string nowTs = getCurrentTimestamp();
        int hour = 12;
        try { if (nowTs.size() >= 13) hour = std::stoi(nowTs.substr(11, 2)); } catch (...) {}
        std::string recommendedPreset = (hour < 11) ? "Morning Acoustic" : (hour < 18 ? "Lunch Lounge" : "Cyber Night Bass");
        sendJson(res, {{"success", true}, {"allowed", true}, {"recommended_eq_preset", recommendedPreset}});
    });

    // WiFi Marketing Captive Portal (Lấy slide quảng cáo & mở khóa WiFi VIP theo hóa đơn)
    auto ensureWifiLeadsSchema = [](Database& db) {
        db.execute(R"(
            CREATE TABLE IF NOT EXISTS wifi_marketing_leads (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                customer_name TEXT DEFAULT '',
                phone TEXT DEFAULT '',
                client_ip TEXT DEFAULT '',
                unlock_type TEXT DEFAULT 'free_basic',
                order_code TEXT DEFAULT '',
                created_at TEXT DEFAULT (datetime('now', 'localtime'))
            )
        )");
    };

    auto readWifiPolicy = []() -> json {
        json pol = {
            {"free_minutes", 10},
            {"vip_minutes", 180},
            {"max_devices_per_order", 2},
            {"peak_mode_enabled", true},
            {"throttle_after_70_pct", true}
        };
        try {
            if (fs::exists("config/router_qos.json")) {
                std::ifstream f("config/router_qos.json");
                json cfg;
                f >> cfg;
                if (cfg.is_object()) {
                    pol["free_minutes"] = std::max(1, cfg.value("free_minutes", 10));
                    pol["vip_minutes"] = std::max(5, cfg.value("vip_minutes", 180));
                    pol["max_devices_per_order"] = std::max(1, cfg.value("max_devices_per_order", 2));
                    pol["peak_mode_enabled"] = cfg.value("peak_mode_enabled", true);
                    pol["throttle_after_70_pct"] = cfg.value("throttle_after_70_pct", true);
                }
            }
        } catch (...) {}
        return pol;
    };

    svr.Get("/api/wifi/portal_info", [readWifiPolicy](const httplib::Request& req, httplib::Response& res) {
        auto& db = Database::instance();
        std::string storeName = "CYBERNEXUS COFFEE & TEA";
        std::string wifiSsid = "";
        auto snRow = db.queryRow("SELECT setting_value FROM store_settings WHERE setting_key = 'store_name'");
        if (!snRow.is_null() && !snRow.value("setting_value", "").empty()) storeName = snRow.value("setting_value", "");
        auto ssRow = db.queryRow("SELECT setting_value FROM store_settings WHERE setting_key = 'store_wifi_ssid'");
        if (!ssRow.is_null() && !ssRow.value("setting_value", "").empty()) wifiSsid = ssRow.value("setting_value", "");
        json slides = json::array();
        auto tblAd = db.queryRow("SELECT name FROM sqlite_master WHERE type='table' AND name='ad_slides'");
        if (!tblAd.is_null()) {
            try {
                slides = db.query("SELECT id, title, subtitle, badge_text, image_url FROM ad_slides WHERE is_active = 1 ORDER BY sort_order ASC, id ASC LIMIT 6");
            } catch (...) {}
        }
        json pol = readWifiPolicy();
        sendJson(res, {
            {"success", true},
            {"store_name", storeName},
            {"store_wifi_ssid", wifiSsid},
            {"client_ip", req.remote_addr},
            {"free_minutes", pol["free_minutes"]},
            {"vip_minutes", pol["vip_minutes"]},
            {"slides", slides}
        });
    });

    svr.Post("/api/wifi/unlock", [ensureWifiLeadsSchema, readWifiPolicy](const httplib::Request& req, httplib::Response& res) {
        auto& db = Database::instance();
        ensureWifiLeadsSchema(db);
        json body = parseBody(req);
        std::string mode = getString(body, "mode", "free");
        std::string phone = getString(body, "phone", "");
        std::string cname = getString(body, "customer_name", "");
        std::string orderCode = getString(body, "order_code", "");
        std::string mac = getString(body, "mac", "");
        std::string clientIp = req.remote_addr.empty() ? getString(body, "client_ip", "127.0.0.1") : req.remote_addr;
        // ANTISPAM-07: Rate limit chống spam mở WiFi & chống dò mã hóa đơn VIP (tối đa 5 lần / 5 phút / IP)
        int retryWifi = 0;
        if (!SaleApp::Security::RateLimiter::instance().allow("wifi_unlock", clientIp, 5, 300, retryWifi)) {
            res.status = 429;
            sendJson(res, {{"success", false}, {"message", "Bạn thao tác quá nhanh! Vui lòng đợi " + std::to_string(std::max(1, retryWifi)) + " giây rồi thử lại."}}, 429);
            return;
        }
        json pol = readWifiPolicy();
        int freeMins = pol.value("free_minutes", 10);
        int vipMins = pol.value("vip_minutes", 180);
        int maxDev = pol.value("max_devices_per_order", 2);

        if (mode == "vip") {
            std::string qrToken = getString(body, "qr_token", "");
            if (orderCode.empty() && qrToken.empty()) {
                sendError(res, "Vui lòng quét mã QR trên hóa đơn hoặc nhập Mã hóa đơn để kích hoạt!", 400);
                return;
            }
            json ord = nullptr;
            if (!qrToken.empty()) {
                ord = db.queryRow(
                    "SELECT id, order_code, payment_status, status, kitchen_status, table_id, table_code, "
                    "CAST((julianday('now', 'localtime') - julianday(created_at)) * 1440 AS INTEGER) AS age_mins "
                    "FROM orders WHERE jukebox_qr_token = :qt AND jukebox_qr_token != '' AND date(created_at) = date('now', 'localtime') LIMIT 1",
                    {{":qt", qrToken}}
                );
            } else {
                ord = db.queryRow(
                    "SELECT id, order_code, payment_status, status, kitchen_status, table_id, table_code, "
                    "CAST((julianday('now', 'localtime') - julianday(created_at)) * 1440 AS INTEGER) AS age_mins "
                    "FROM orders WHERE UPPER(order_code) = UPPER(:oc) AND date(created_at) = date('now', 'localtime') LIMIT 1",
                    {{":oc", orderCode}}
                );
            }
            if (ord.is_null() || ord.value("status", "") == "cancelled") {
                sendError(res, "Mã hóa đơn không tồn tại trong hôm nay hoặc đã bị hủy!", 400);
                return;
            }
            if (ord.value("payment_status", "") != "paid") {
                sendError(res, "Hóa đơn chưa thanh toán! Chỉ hóa đơn đã thanh toán mới được kích hoạt WiFi VIP & Jukebox.", 400);
                return;
            }
            int ageMins = ord.value("age_mins", 0);
            if (ageMins > vipMins) {
                sendError(res, "Mã WiFi VIP / Jukebox của đơn này đã hết hạn quá 3 giờ (180 phút)!", 400);
                return;
            }
            int64_t ordId = ord.value("id", int64_t(0));
            std::string realCode = ord.value("order_code", orderCode);
            std::string deviceId = getString(body, "device_id", "");
            std::string clientKey = deviceId.empty() ? clientIp : deviceId;

            // UPG-WIFI-01: 1 món (ăn hoặc uống) = 1 suất client VIP
            int itemQuota = 0;
            try {
                itemQuota = db.queryScalar(
                    "SELECT COALESCE(SUM(quantity), 0) FROM order_items WHERE order_id = :oid AND COALESCE(cancel_status, 'none') NOT IN ('approved', 'out_of_stock')",
                    {{":oid", ordId}}
                ).get<int>();
            } catch (...) {}
            int effectiveMax = std::max(1, itemQuota);

            auto existingSelf = db.queryRow(
                "SELECT id FROM wifi_marketing_leads WHERE UPPER(order_code) = UPPER(:oc) AND unlock_type = 'vip_order' AND (client_ip = :ip OR (:ck != '' AND customer_name LIKE :ckp)) LIMIT 1",
                {{":oc", realCode}, {":ip", clientIp}, {":ck", clientKey}, {":ckp", "%" + clientKey + "%"}}
            );
            if (existingSelf.is_null()) {
                auto cntRow = db.queryRow(
                    "SELECT COUNT(DISTINCT client_ip) AS c FROM wifi_marketing_leads WHERE UPPER(order_code) = UPPER(:oc) AND unlock_type = 'vip_order' AND client_ip != :ip",
                    {{":oc", realCode}, {":ip", clientIp}}
                );
                int usedOtherDevices = cntRow.is_null() ? 0 : cntRow.value("c", 0);
                if (usedOtherDevices >= effectiveMax) {
                    sendError(res, "Đơn này có " + std::to_string(effectiveMax) + " món (tối đa " + std::to_string(effectiveMax) + " thiết bị VIP) và đã hết suất!", 400);
                    return;
                }
                db.execute(
                    "INSERT INTO wifi_marketing_leads (customer_name, phone, client_ip, unlock_type, order_code) VALUES (:cn, :ph, :ip, 'vip_order', :oc)",
                    {{":cn", cname.empty() ? clientKey : cname}, {":ph", phone}, {":ip", clientIp}, {":oc", realCode}}
                );
            }
            int remMins = std::max(1, vipMins - std::max(0, ageMins));
            CyberNexus::PluginManager::instance().dispatchEvent("WIFI_UNLOCK_SESSION", {
                {"mode", "vip"},
                {"order_code", realCode},
                {"client_ip", clientIp},
                {"mac", mac},
                {"minutes", remMins}
            });
            sendJson(res, {
                {"success", true},
                {"tier", "vip"},
                {"minutes", remMins},
                {"vip_quota", effectiveMax},
                {"client_ip", clientIp},
                {"order_code", realCode},
                {"message", "Đã kích hoạt WiFi VIP thành công (" + std::to_string(remMins) + " phút)!"}
            });
            return;
        }

        // ANTISPAM-07: Giới hạn WiFi dùng thử Free tối đa 2 lượt / thiết bị / ngày (chống bấm mở Free vô hạn & xả rác DB)
        auto freeCntRow = db.queryRow(
            "SELECT COUNT(*) AS c FROM wifi_marketing_leads WHERE client_ip = :ip AND unlock_type = 'free_basic' AND date(created_at) = date('now', 'localtime')",
            {{":ip", clientIp}}
        );
        if (!freeCntRow.is_null() && freeCntRow.value("c", 0) >= 2) {
            sendError(res, "Thiết bị của bạn đã hết 2 lượt dùng thử WiFi miễn phí hôm nay. Vui lòng nhập mã hóa đơn để kích hoạt WiFi VIP!", 429);
            return;
        }
        db.execute(
            "INSERT INTO wifi_marketing_leads (customer_name, phone, client_ip, unlock_type, order_code) VALUES (:cn, :ph, :ip, 'free_basic', '')",
            {{":cn", cname}, {":ph", phone}, {":ip", clientIp}}
        );
        CyberNexus::PluginManager::instance().dispatchEvent("WIFI_UNLOCK_SESSION", {
            {"mode", "free"},
            {"client_ip", clientIp},
            {"mac", mac},
            {"minutes", freeMins}
        });
        sendJson(res, {
            {"success", true},
            {"tier", "free"},
            {"minutes", freeMins},
            {"client_ip", clientIp},
            {"message", "Đã kết nối WiFi tốc độ cao (" + std::to_string(freeMins) + " phút)! Chúc quý khách vui vẻ."}
        });
    });

    svr.Get("/api/wifi/vip_status", [ensureWifiLeadsSchema, readWifiPolicy](const httplib::Request& req, httplib::Response& res) {
        auto& db = Database::instance();
        ensureWifiLeadsSchema(db);
        std::string clientIp = req.remote_addr.empty() ? "127.0.0.1" : req.remote_addr;
        json pol = readWifiPolicy();
        int vipMins = pol.value("vip_minutes", 180);
        auto row = db.queryRow(
            "SELECT w.order_code, o.status as order_status, o.payment_status, o.table_id, "
            "CAST((julianday('now', 'localtime') - julianday(o.created_at)) * 1440 AS INTEGER) AS age_mins "
            "FROM wifi_marketing_leads w "
            "JOIN orders o ON UPPER(o.order_code) = UPPER(w.order_code) "
            "WHERE w.unlock_type = 'vip_order' AND w.client_ip = :ip "
            "AND date(o.created_at) = date('now', 'localtime') AND o.status != 'cancelled' AND o.payment_status = 'paid' "
            "ORDER BY w.id DESC LIMIT 1",
            {{":ip", clientIp}}
        );
        bool vipActive = false;
        std::string activeCode = "";
        int remMins = 0;
        if (!row.is_null()) {
            int age = row.value("age_mins", 0);
            if (age <= vipMins) {
                vipActive = true;
                activeCode = row.value("order_code", "");
                remMins = std::max(1, vipMins - std::max(0, age));
            }
        }
        sendJson(res, {{"success", true}, {"vip_active", vipActive}, {"order_code", activeCode}, {"remaining_minutes", remMins}});
    });

    svr.Get("/api/wifi/leads", [ensureWifiLeadsSchema](const httplib::Request& req, httplib::Response& res) {
        auto userOpt = AuthService::instance().authenticate(req);
        if (!userOpt || (userOpt->role != "admin" && !userOpt->is_super_admin)) {
            sendError(res, "Unauthorized", 403);
            return;
        }
        auto& db = Database::instance();
        ensureWifiLeadsSchema(db);
        json rows = db.query("SELECT * FROM wifi_marketing_leads ORDER BY id DESC LIMIT 100");
        sendJson(res, {{"success", true}, {"data", rows}});
    });

    // Store OTA Update & System Notification Endpoints
    svr.Get("/api/system/updates", [](const httplib::Request&, httplib::Response& res) {
        sendJson(res, SlaveUpdateManager::instance().getStatus());
    });
    svr.Post("/api/system/updates", [](const httplib::Request& req, httplib::Response& res) {
        json body = parseBody(req);
        std::string action = getAction(req, body);
        std::string masterUrl = SaleApp::Config::AppConfig::instance().getMasterServerUrl();
        if (masterUrl.empty()) masterUrl = "http://127.0.0.1:8500";

        if (action == "check") {
            sendJson(res, SlaveUpdateManager::instance().checkMasterPatch(masterUrl));
            return;
        }
        if (action == "apply") {
            std::string dlPath = getString(body, "download_path", "");
            if (dlPath.empty() || dlPath == "/api/updates/download") {
                dlPath = SlaveUpdateManager::instance().getPendingDownloadPath();
            }
            sendJson(res, SlaveUpdateManager::instance().applyPatchFromMaster(masterUrl, dlPath));
            return;
        }
        if (action == "dismiss") {
            int64_t nid = 0;
            try { nid = body.value("id", 0LL); } catch (...) {}
            auto& db = Database::instance();
            if (nid > 0) {
                db.execute("UPDATE app_notifications SET is_read_cashier = 1 WHERE id = :id", {{":id", nid}});
            } else {
                db.execute("UPDATE app_notifications SET is_read_cashier = 1 WHERE type IN ('SYSTEM_NOTIFY', 'SYSTEM_UPDATE')");
            }
            sendJson(res, {{"success", true}});
            return;
        }
        sendError(res, "Invalid update action", 400);
    });

    Dot6Handlers::registerDot6Routes(svr);
}

void ApiHandlers::runPeriodicShiftMaintenance() {
    autoProcessShifts(Database::instance());
    Dot6Handlers::runDot6PeriodicMaintenance();
}

} // namespace SaleApp::Backend

