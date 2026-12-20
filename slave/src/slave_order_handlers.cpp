#include "slave_handler_ctx.hpp"
#include "slave_dot6_handlers.hpp"
#include "slave_mobile_staff.hpp"
#include "rate_limiter.hpp"
#include "upload_guard.hpp"
#include "license.hpp"
#include "body_parser.hpp"
#include "auth.hpp"
#include "ConfigManager.hpp"
#include "PluginManager.hpp"
#include "printer_bridge.hpp"
#include "vietqr_emvco.hpp"
#include <iostream>
#include <sstream>
#include <iomanip>
#include <ctime>
#include <algorithm>
#include <cmath>

namespace SaleApp::Backend {
using namespace SaleApp::Backend::Detail;

void ApiHandlers::handleOrders(const httplib::Request& req, httplib::Response& res) {
    try {
        auto& db = Database::instance();
        ensureOrderWorkflowSchema(db);
        json body = parseBody(req);
        std::string action = getAction(req, body);

        static const std::vector<std::string> kPublicOrderActions = {
            "vietqr", "preview_quote", "customer_status", "check_payment", "customer_order", "customer_mark_transfer", "submit_review", "table_live_order", "customer_call_service"
        };
        bool isPublicOrderAction = (std::find(kPublicOrderActions.begin(), kPublicOrderActions.end(), action) != kPublicOrderActions.end());
        auto authUserOpt = AuthService::instance().authenticate(req);
        if (!isPublicOrderAction) {
            if (!authUserOpt.has_value()) {
                sendErrorCode(res, "AUTH_REQUIRED", "Vui lòng đăng nhập để thao tác hóa đơn!", json::object(), 401);
                return;
            }
            if (authUserOpt->role == "customer") {
                sendError(res, "Tài khoản khách hàng không có quyền thao tác hệ thống POS!", 403);
                return;
            }
            bool isAdminOrCashier = (authUserOpt->role == "admin" || authUserOpt->role == "cashier" || authUserOpt->is_super_admin);
            bool isKitchenAllowed = isAdminOrCashier || (authUserOpt->role == "kitchen");
            if (action == "checkout" || action == "pay_order" || action == "confirm_payment" ||
                action == "settle_delta" || action == "cancel_order" || action == "change_payment_method" ||
                action == "online_order_delivered") {
                if (!isAdminOrCashier) {
                    sendError(res, "Chỉ Thu ngân hoặc Chủ quán mới có quyền thực hiện thao tác thanh toán/hủy đơn!", 403);
                    return;
                }
            } else if (action == "kitchen_ready" || action == "kitchen_cancel_item" || action == "kitchen_reject_cancel_item" ||
                       action == "kitchen_resolve_cancel_item" || action == "kitchen_out_of_stock" ||
                       action == "kitchen_request_cancel_order" || action == "kitchen_reopen" || action == "kitchen_archive") {
                if (!isKitchenAllowed) {
                    sendError(res, "Chỉ Bếp / Thu ngân / Admin mới có quyền cập nhật trạng thái bếp!", 403);
                    return;
                }
            }
        }
        if (req.method == "POST") {
            if (Dot6Handlers::handleDot6Orders(action, req, res, db, body)) return;
        }

        // Acknowledge notification (Hỗ trợ cả GET và POST)
        if (action == "ack_notification") {
            std::string role = BodyParser::getParam(req, body, "role", "cashier");
            std::string col = (role == "waiter") ? "is_read_waiter" : "is_read_cashier";
            int64_t nid = 0;
            try { nid = std::stoll(BodyParser::getParam(req, body, "notification_id", "0")); } catch (...) {}
            try {
                if (nid > 0) db.execute("UPDATE app_notifications SET " + col + " = 1 WHERE id = :id", {{":id", nid}});
                else db.execute("UPDATE app_notifications SET " + col + " = 1 WHERE type NOT IN ('SYSTEM_NOTIFY', 'SYSTEM_UPDATE')");
            } catch (...) {}
            sendJson(res, {{"success", true}});
            return;
        }

        // VietQR (Bước 3.4) - Hỗ trợ cả GET và POST
        if (action == "vietqr") {
            if (!requireModule(res, "vietqr_payment", "Thanh Toán VietQR Tự Động")) return;
            int64_t orderId = 0, tableId = 0;
            try { orderId = std::stoll(BodyParser::getParam(req, body, "order_id", "0")); } catch (...) {}
            try { tableId = std::stoll(BodyParser::getParam(req, body, "table_id", "0")); } catch (...) {}
            double amount = 0.0;
            try { amount = std::stod(BodyParser::getParam(req, body, "amount", "0")); } catch (...) {}
            std::string orderCode = BodyParser::getParam(req, body, "order_code");

            if (orderId > 0) {
                auto ord = db.queryRow("SELECT total_amount, order_code FROM orders WHERE id = :id", {{":id", orderId}});
                if (!ord.is_null()) {
                    amount = getDouble(ord, "total_amount", 0.0);
                    orderCode = getString(ord, "order_code", "");
                }
            } else if (tableId > 0) {
                auto tbl = db.queryRow("SELECT active_order_id, code FROM tables_areas WHERE id = :id", {{":id", tableId}});
                if (!tbl.is_null() && getInt(tbl, "active_order_id", 0) > 0) {
                    auto ord = db.queryRow("SELECT total_amount, order_code FROM orders WHERE id = :id", {{":id", tbl["active_order_id"]}});
                    if (!ord.is_null()) {
                        amount = getDouble(ord, "total_amount", 0.0);
                        orderCode = getString(ord, "order_code", "");
                    }
                }
                if (orderCode.empty() && !tbl.is_null()) {
                    orderCode = getString(tbl, "code", "");
                }
            }

            if (orderCode.empty()) {
                orderCode = "POS-" + getCurrentTimestamp().substr(11, 2) + getCurrentTimestamp().substr(14, 2) + getCurrentTimestamp().substr(17, 2);
            }

            json store = getStoreInfo(db);
            std::string bankId = store.value("bank_id", "OCB");
            std::string accNo = store.value("bank_account_no", "0918608073");
            std::string accName = store.value("bank_account_name", "NGUYEN CHI HUNG");
            std::string transferNote = "TT " + orderCode;

            int64_t amtInt = static_cast<int64_t>(std::llround(amount));
            std::string emvPayload = SaleApp::VietQr::buildEmvCoPayload(bankId, accNo, amtInt, transferNote, accName);
            std::string localSvgUrl = "/api/payment/vietqr_svg?bank_id=" + bankId + "&account_no=" + accNo +
                                      "&amount=" + std::to_string(amtInt) + "&order_code=" + orderCode;

            sendJson(res, {
                {"success", true},
                {"vietqr_url", localSvgUrl},
                {"vietqr_payload", emvPayload},
                {"vietqr_bin", SaleApp::VietQr::bankIdToBin(bankId)},
                {"bank_id", bankId},
                {"account_no", accNo},
                {"account_name", accName},
                {"amount", amount},
                {"note", transferNote}
            });
            return;
        }

        // ------------------------------------------
        // A. GET REQUESTS
        // ------------------------------------------
        if (req.method == "GET") {
            ensureOrderWorkflowSchema(db);
            // Step 3.2: Kitchen Tickets (Đơn chế biến màn hình Bếp KDS)
            if (action == "kitchen_tickets") {
                if (!requireModule(res, "kitchen_kds", "Màn Hình Bếp & Pha Chế (KDS)")) return;
                std::string filterStatus = BodyParser::getParam(req, body, "status", "active");
                std::string todayDate = getCurrentDate();

                // Auto-complete any order that meets all 3 factors and has no pending settlement delta
                db.execute(R"(
                    UPDATE orders 
                    SET status = 'completed', 
                        completed_at = COALESCE(completed_at, paid_at, served_at, datetime('now'))
                    WHERE status = 'pending' 
                      AND (payment_status = 'paid' OR paid_at IS NOT NULL) 
                      AND kitchen_status = 'served'
                      AND COALESCE(settlement_status, 'settled') = 'settled'
                )");

                std::string sql;
                if (filterStatus == "history") {
                    sql = R"(
                        SELECT o.*, t.name as table_name, t.area_type
                        FROM orders o
                        LEFT JOIN tables_areas t ON o.table_id = t.id
                        WHERE DATE(o.created_at) = ')" + todayDate + R"('
                          AND (o.status = 'completed' OR o.kitchen_status = 'archived')
                        ORDER BY o.id DESC LIMIT 100
                    )";
                } else {
                    sql = R"(
                        SELECT o.*, t.name as table_name, t.area_type
                        FROM orders o
                        LEFT JOIN tables_areas t ON o.table_id = t.id
                        WHERE o.status != 'cancelled'
                          AND COALESCE(o.kitchen_status, 'pending') NOT IN ('awaiting_waiter', 'awaiting_payment', 'awaiting_kitchen_push')
                    )";

                    if (filterStatus == "active") {
                        sql += " AND o.status = 'pending' AND (o.kitchen_status IN ('pending', 'preparing', 'ready', 'cancel_requested') OR o.kitchen_status IS NULL)";
                    } else if (filterStatus == "served") {
                        sql += " AND o.status = 'pending' AND o.kitchen_status = 'served'";
                    } else {
                        sql += " AND o.status = 'pending'";
                    }

                    sql += R"(
                        ORDER BY 
                        CASE 
                            WHEN o.kitchen_status = 'ready' THEN 1
                            WHEN o.kitchen_status = 'pending' OR o.kitchen_status IS NULL THEN 2
                            WHEN o.kitchen_status = 'served' THEN 3
                            ELSE 4
                        END, o.id ASC
                    )";
                }

                ActiveSlaConfig slaCfg = getActiveSlaConfig(db);
                json orders = db.query(sql);
                for (auto& o : orders) {
                    int64_t oid = getInt(o, "id", 0);
                    o["kitchen_sla_minutes"] = slaCfg.kitchenSla;
                    o["waiter_sla_minutes"] = slaCfg.waiterSla;
                    o["active_sla_label"] = slaCfg.label;
                    o["kitchen_elapsed_minutes"] = computeElapsedMinutesSql(db, oid, "COALESCE(NULLIF(kitchen_sent_at, ''), created_at)");
                    std::string kReadyAt = getString(o, "kitchen_ready_at", "");
                    o["waiter_elapsed_minutes"] = kReadyAt.empty() ? 0 : computeElapsedMinutesSql(db, oid, "kitchen_ready_at");
                    json items = db.query("SELECT * FROM order_items WHERE order_id = :oid ORDER BY id ASC", {{":oid", oid}});
                    for (auto& it : items) {
                        if (it.contains("toppings_json") && !it["toppings_json"].is_null() && it["toppings_json"].is_string()) {
                            try {
                                it["toppings"] = json::parse(it["toppings_json"].get<std::string>());
                            } catch (...) {
                                it["toppings"] = json::array();
                            }
                        } else {
                            it["toppings"] = json::array();
                        }
                    }
                    o["items"] = items;
                }

                auto cActive = db.queryScalar("SELECT COUNT(*) FROM orders WHERE status = 'pending' AND (kitchen_status IN ('pending', 'preparing', 'ready', 'cancel_requested') OR kitchen_status IS NULL)");
                auto cServed = db.queryScalar("SELECT COUNT(*) FROM orders WHERE status = 'pending' AND kitchen_status = 'served'");
                auto cHistory = db.queryScalar("SELECT COUNT(*) FROM orders WHERE DATE(created_at) = '" + todayDate + "' AND (status = 'completed' OR kitchen_status = 'archived')");
                auto cAll = db.queryScalar("SELECT COUNT(*) FROM orders WHERE status = 'pending' AND COALESCE(kitchen_status, 'pending') NOT IN ('awaiting_waiter', 'awaiting_payment', 'awaiting_kitchen_push')");

                json counts = {
                    {"active", cActive.is_number() ? cActive.get<int>() : 0},
                    {"served", cServed.is_number() ? cServed.get<int>() : 0},
                    {"history", cHistory.is_number() ? cHistory.get<int>() : 0},
                    {"all", cAll.is_number() ? cAll.get<int>() : 0}
                };

                sendJson(res, {{"success", true}, {"data", orders}, {"counts", counts}});
                return;
            }

            // Customer Order Status (Trang khách tra cứu đơn hàng)
            if (action == "customer_status") {
                std::string token = BodyParser::getParam(req, body, "token", BodyParser::getParam(req, body, "code", ""));
                if (token.empty() && req.has_param("token")) token = req.get_param_value("token");
                std::string accessTok = BodyParser::getParam(req, body, "access_token", "");
                if (accessTok.empty()) accessTok = req.get_header_value("X-Order-Token");
                auto ord = db.queryRow("SELECT * FROM orders WHERE order_code = :c OR id = :c LIMIT 1", {{":c", token}});
                if (ord.is_null()) {
                    sendJson(res, {{"success", false}, {"message", "Không tìm thấy đơn hàng!"}}, 404);
                    return;
                }
                std::string dbAccess = ord.contains("access_token") && ord["access_token"].is_string() ? ord["access_token"].get<std::string>() : "";
                if (!dbAccess.empty() && accessTok != dbAccess && !AuthService::instance().authenticate(req).has_value()) {
                    sendJson(res, {{"success", false}, {"code", "ORDER_ACCESS_DENIED"}, {"message", "Thiếu hoặc sai mã truy cập đơn hàng (access_token)!"}}, 403);
                    return;
                }
                if (ord.contains("access_token")) ord.erase("access_token");
                try { db.execute("ALTER TABLE order_items ADD COLUMN item_status TEXT DEFAULT ''"); } catch (...) {}
                int64_t ordId = getInt(ord, "id", 0);
                std::string ordKStatus = getString(ord, "kitchen_status", "pending");
                json itemRows = db.query(R"(
                    SELECT id, product_id, product_name, quantity, unit, price, price as unit_price, subtotal,
                           COALESCE(note, '') as note, COALESCE(cancel_status, 'none') as cancel_status,
                           COALESCE(NULLIF(item_status, ''), :ks) as item_status
                    FROM order_items
                    WHERE order_id = :oid AND COALESCE(cancel_status, 'none') NOT IN ('approved', 'out_of_stock')
                    ORDER BY id ASC
                )", {{":oid", ordId}, {":ks", ordKStatus}});
                sendJson(res, {
                    {"success", true},
                    {"order", ord},
                    {"items", itemRows}
                });
                return;
            }

            if (action == "table_live_order") {
                try { db.execute("ALTER TABLE order_items ADD COLUMN item_status TEXT DEFAULT ''"); } catch (...) {}
                std::string tCode = BodyParser::getParam(req, body, "table_code", BodyParser::getParam(req, body, "table", ""));
                int64_t tIdParam = 0;
                try { tIdParam = std::stoll(BodyParser::getParam(req, body, "table_id", "0")); } catch (...) {}
                if (tCode.empty() && tIdParam <= 0) {
                    sendJson(res, {{"success", false}, {"message", "Thiếu mã bàn!"}}, 400);
                    return;
                }
                auto tblRow = (tIdParam > 0)
                    ? db.queryRow("SELECT id, code, name, area_type, active_order_id FROM tables_areas WHERE id = :id LIMIT 1", {{":id", tIdParam}})
                    : db.queryRow("SELECT id, code, name, area_type, active_order_id FROM tables_areas WHERE UPPER(code) = UPPER(:c) LIMIT 1", {{":c", tCode}});
                if (tblRow.is_null()) {
                    sendJson(res, {{"success", false}, {"message", "Không tìm thấy bàn!"}}, 404);
                    return;
                }
                std::string realCode = getString(tblRow, "code", tCode);
                std::string areaType = getString(tblRow, "area_type", "");
                if (areaType == "MANG_VE" || areaType == "takeaway" || realCode.rfind("MV", 0) == 0) {
                    sendJson(res, {{"success", false}, {"message", "Theo dõi bàn chỉ áp dụng cho khách ngồi Tại Quán!"}}, 400);
                    return;
                }
                std::string tableSig = BodyParser::getParam(req, body, "table_sig", BodyParser::getParam(req, body, "sig", ""));
                auto strictRow = db.queryRow("SELECT setting_value FROM store_settings WHERE setting_key = 'qr_strict_signature' LIMIT 1");
                bool strictSig = (!strictRow.is_null() && getString(strictRow, "setting_value", "0") == "1");
                if (!tableSig.empty() || strictSig) {
                    std::string expectedSig = Dot6Handlers::hmacSha256Hex(Dot6Handlers::getOrCreateStoreSecret(db, "qr_hmac_secret"), realCode).substr(0, 24);
                    if (tableSig != expectedSig && !authUserOpt.has_value()) {
                        sendJson(res, {{"success", false}, {"code", "QR_INVALID_SIGNATURE"}, {"message", "Chữ ký QR bàn không hợp lệ!"}}, 403);
                        return;
                    }
                }
                int64_t tid = getInt(tblRow, "id", 0);
                int64_t activeOid = getInt(tblRow, "active_order_id", 0);
                json ord = db.queryRow(R"(
                    SELECT id, order_code, table_id, table_code, status, payment_status, kitchen_status,
                           subtotal, discount_amount, vat_amount, total_amount, paid_amount, created_at, kitchen_ready_at, served_at
                    FROM orders
                    WHERE (id = :oid OR table_id = :tid) AND status = 'pending'
                    ORDER BY id DESC LIMIT 1
                )", {{":oid", activeOid}, {":tid", tid}});
                if (ord.is_null()) {
                    sendJson(res, {
                        {"success", true},
                        {"has_order", false},
                        {"table_id", tid},
                        {"table_code", realCode},
                        {"table_name", getString(tblRow, "name", realCode)},
                        {"order", nullptr},
                        {"items", json::array()}
                    });
                    return;
                }
                int64_t oid = getInt(ord, "id", 0);
                std::string kSt = getString(ord, "kitchen_status", "pending");
                json itemRows = db.query(R"(
                    SELECT id, product_id, product_name, quantity, unit, price, price as unit_price, subtotal,
                           COALESCE(note, '') as note, COALESCE(cancel_status, 'none') as cancel_status,
                           COALESCE(NULLIF(item_status, ''), :ks) as item_status
                    FROM order_items
                    WHERE order_id = :oid AND COALESCE(cancel_status, 'none') NOT IN ('approved', 'out_of_stock')
                    ORDER BY id ASC
                )", {{":oid", oid}, {":ks", kSt}});
                sendJson(res, {
                    {"success", true},
                    {"has_order", true},
                    {"table_id", tid},
                    {"table_code", realCode},
                    {"table_name", getString(tblRow, "name", realCode)},
                    {"order", ord},
                    {"items", itemRows}
                });
                return;
            }

            if (action == "customer_call_service") {
                std::string tCode = BodyParser::getParam(req, body, "table_code", BodyParser::getParam(req, body, "table", ""));
                std::string sType = BodyParser::getParam(req, body, "service_type", "staff_help");
                std::string customNote = BodyParser::getParam(req, body, "note", "");
                if (tCode.empty()) {
                    sendJson(res, {{"success", false}, {"message", "Chỉ hỗ trợ gọi nhân viên khi ngồi tại bàn!"}}, 400);
                    return;
                }
                std::string tableSig = BodyParser::getParam(req, body, "table_sig", BodyParser::getParam(req, body, "sig", ""));
                auto strictRow = db.queryRow("SELECT setting_value FROM store_settings WHERE setting_key = 'qr_strict_signature' LIMIT 1");
                bool strictSig = (!strictRow.is_null() && getString(strictRow, "setting_value", "0") == "1");
                if (!tableSig.empty() || strictSig) {
                    std::string expectedSig = Dot6Handlers::hmacSha256Hex(Dot6Handlers::getOrCreateStoreSecret(db, "qr_hmac_secret"), tCode).substr(0, 24);
                    if (tableSig != expectedSig && !authUserOpt.has_value()) {
                        sendJson(res, {{"success", false}, {"code", "QR_INVALID_SIGNATURE"}, {"message", "Chữ ký QR bàn không hợp lệ!"}}, 403);
                        return;
                    }
                }
                std::string cIp = req.remote_addr.empty() ? "127.0.0.1" : req.remote_addr;
                int retrySec = 0;
                if (!SaleApp::Security::RateLimiter::instance().allow("qr_service_call", cIp, 1, 20, retrySec)) {
                    sendJson(res, {{"success", false}, {"retry_after", retrySec}, {"message", "Bạn vừa gửi yêu cầu, vui lòng đợi " + std::to_string(retrySec) + " giây."}}, 429);
                    return;
                }
                std::string label = "Cần nhân viên hỗ trợ";
                if (sType == "ice_water") label = "Xin thêm đá / nước lọc";
                else if (sType == "bill_cash") label = "Yêu cầu tính tiền mặt tại bàn";
                else if (sType == "bill_qr") label = "Yêu cầu thanh toán VietQR tại bàn";
                if (!customNote.empty()) label += " (" + customNote + ")";
                ensureNotifI18nSchema(db);
                std::string nowCall = getCurrentTimestamp();
                db.execute(R"(
                    INSERT INTO app_notifications (type, order_id, table_code, title, message, is_read_cashier, is_read_waiter, created_at)
                    VALUES ('table_service_call', 0, :tc, :ttl, :msg, 0, 0, :cat)
                )", {
                    {":tc", tCode},
                    {":ttl", "🔔 Bàn " + tCode + " gọi hỗ trợ"},
                    {":msg", "Bàn " + tCode + ": " + label},
                    {":cat", nowCall}
                });
                sendJson(res, {{"success", true}, {"message", "Đã gửi yêu cầu tới nhân viên phục vụ bàn " + tCode + "!"}});
                return;
            }

            if (action == "check_notifications") {
                ensureNotifI18nSchema(db);
                std::string role = BodyParser::getParam(req, body, "role", "cashier");
                std::string col = (role == "waiter") ? "is_read_waiter" : "is_read_cashier";
                json cancellations = json::array();
                json readyAlerts = json::array();
                json readyOrders = json::array();
                json onlineOrders = json::array();
                try {
                    auto rows = db.query(
                        "SELECT id, type, order_id, table_code, title, message, "
                        "COALESCE(title_key, '') as title_key, COALESCE(msg_key, '') as msg_key, "
                        "COALESCE(msg_params_json, '{}') as msg_params_json, created_at "
                        "FROM app_notifications WHERE COALESCE(" + col + ", 0) = 0 AND type NOT IN ('SYSTEM_NOTIFY', 'SYSTEM_UPDATE') ORDER BY id DESC LIMIT 30"
                    );
                    for (const auto& r : rows) {
                        std::string tp = r.value("type", "");
                        if (tp == "kitchen_ready" || tp == "KITCHEN_READY") readyAlerts.push_back(r);
                        else cancellations.push_back(r);
                    }
                } catch (...) {}
                try {
                    auto olRows = db.query(R"(
                        SELECT o.id, o.order_code, COALESCE(o.table_code, 'ONLINE') as table_code,
                               COALESCE(o.order_type, 'online') as order_type,
                               COALESCE(o.customer_name, '') as customer_name,
                               COALESCE(o.customer_phone, '') as customer_phone,
                               COALESCE(o.total_amount, 0) as total_amount,
                               COALESCE(o.payment_status, 'unpaid') as payment_status,
                               COALESCE(o.kitchen_status, 'pending') as kitchen_status,
                               COALESCE(o.status, 'pending') as status,
                               COALESCE(o.kitchen_ready_at, '') as kitchen_ready_at,
                               COALESCE(o.created_at, '') as created_at,
                               COALESCE((
                                   SELECT GROUP_CONCAT(oi.quantity || 'x ' || oi.product_name, ', ')
                                   FROM order_items oi
                                   WHERE oi.order_id = o.id AND COALESCE(oi.cancel_status, 'none') NOT IN ('approved', 'out_of_stock')
                               ), '') as items_summary,
                               COALESCE((
                                   SELECT SUM(oi.quantity)
                                   FROM order_items oi
                                   WHERE oi.order_id = o.id AND COALESCE(oi.cancel_status, 'none') NOT IN ('approved', 'out_of_stock')
                               ), 0) as item_count
                        FROM orders o
                        WHERE (o.table_code = 'ONLINE' OR COALESCE(o.order_type, '') IN ('online', 'delivery'))
                          AND COALESCE(o.status, 'pending') NOT IN ('completed', 'cancelled')
                          AND COALESCE(o.kitchen_status, '') != 'served'
                        ORDER BY CASE WHEN o.kitchen_status = 'ready' THEN 0 ELSE 1 END, o.id DESC
                        LIMIT 40
                    )");
                    for (const auto& ol : olRows) {
                        onlineOrders.push_back(ol);
                        if (ol.value("kitchen_status", "") == "ready") {
                            readyOrders.push_back(ol);
                        }
                    }
                } catch (...) {}
                sendJson(res, {{"success", true}, {"cancellations", cancellations}, {"ready_alerts", readyAlerts}, {"ready_orders", readyOrders}, {"online_orders", onlineOrders}});
                return;
            }

            if (action == "check_payment") {
                std::string code = BodyParser::getParam(req, body, "order_code", BodyParser::getParam(req, body, "code", ""));
                if (code.empty() && req.has_param("order_code")) code = req.get_param_value("order_code");
                std::string accessTok = BodyParser::getParam(req, body, "access_token", "");
                if (accessTok.empty()) accessTok = req.get_header_value("X-Order-Token");
                auto ord = db.queryRow(
                    "SELECT id, order_code, table_code, total_amount, COALESCE(paid_amount, 0) as paid_amount, "
                    "payment_status, kitchen_status, status, COALESCE(settlement_status, 'settled') as settlement_status, "
                    "COALESCE(payment_verified_by, '') as payment_verified_by, COALESCE(access_token, '') as access_token "
                    "FROM orders WHERE order_code = :c OR id = :c LIMIT 1",
                    {{":c", code}}
                );
                if (ord.is_null()) {
                    sendError(res, "Không tìm thấy đơn hàng!", 404);
                    return;
                }
                std::string dbAccess = ord.value("access_token", "");
                if (!dbAccess.empty() && accessTok != dbAccess && !AuthService::instance().authenticate(req).has_value()) {
                    sendErrorCode(res, "ORDER_ACCESS_DENIED", "Thiếu hoặc sai mã truy cập đơn hàng (access_token)!", json::object(), 403);
                    return;
                }
                ord.erase("access_token");
                sendJson(res, {{"success", true}, {"data", ord}});
                return;
            }

            if (action == "alerts") {
                std::string nowAck = getCurrentTimestamp();
                db.execute(R"(
                    UPDATE order_alerts SET is_ack = 1, ack_by = 'AUTO_SYNC', ack_at = :at
                    WHERE is_ack = 0 AND (
                        order_id IN (SELECT id FROM orders WHERE status IN ('completed', 'cancelled'))
                        OR (order_id > 0 AND order_id NOT IN (SELECT id FROM orders))
                    )
                )", {{":at", nowAck}});
                db.execute(R"(
                    UPDATE order_alerts SET is_ack = 1, ack_by = 'AUTO_SYNC', ack_at = :at
                    WHERE is_ack = 0 AND alert_type IN ('qr_payment_pending', 'payment_verifying')
                      AND order_id IN (SELECT id FROM orders WHERE payment_status = 'paid')
                )", {{":at", nowAck}});

                std::string roleFilter = BodyParser::getParam(req, body, "target_role", "all");
                json alerts;
                if (roleFilter == "all" || roleFilter.empty()) {
                    alerts = db.query(
                        "SELECT a.* FROM order_alerts a LEFT JOIN orders o ON a.order_id = o.id "
                        "WHERE a.is_ack = 0 AND (a.order_id IS NULL OR o.id IS NULL OR o.status NOT IN ('completed', 'cancelled')) "
                        "ORDER BY a.id DESC LIMIT 50"
                    );
                } else {
                    alerts = db.query(
                        "SELECT a.* FROM order_alerts a LEFT JOIN orders o ON a.order_id = o.id "
                        "WHERE a.is_ack = 0 AND (a.target_role = 'all' OR a.target_role = :r) "
                        "AND (a.order_id IS NULL OR o.id IS NULL OR o.status NOT IN ('completed', 'cancelled')) "
                        "ORDER BY a.id DESC LIMIT 50",
                        {{":r", roleFilter}}
                    );
                }
                json pendingDeltas = db.query(R"(
                    SELECT id, order_code, table_id, table_code, total_amount, COALESCE(paid_amount, 0) as paid_amount,
                           COALESCE(settlement_status, 'settled') as settlement_status,
                           COALESCE(kitchen_status, 'pending') as kitchen_status,
                           COALESCE(cancel_request_reason, '') as cancel_request_reason,
                           status, payment_status
                    FROM orders
                    WHERE COALESCE(settlement_status, 'settled') IN ('extra_due', 'refund_due')
                       OR (status = 'pending' AND kitchen_status IN ('cancel_requested', 'awaiting_payment', 'awaiting_waiter', 'awaiting_kitchen_push'))
                    ORDER BY id DESC LIMIT 30
                )");
                sendJson(res, {
                    {"success", true},
                    {"alerts", alerts},
                    {"pending_deltas", pendingDeltas}
                });
                return;
            }

            // Online & Takeaway Orders (Màn hình xử lý Đơn Online / Mang Về)
            if (action == "online_orders") {
                std::string filterStatus = BodyParser::getParam(req, body, "status", "active");
                std::string todayDate = getCurrentDate();

                std::string sql = R"(
                    SELECT o.*, t.name as table_name, t.area_type
                    FROM orders o
                    LEFT JOIN tables_areas t ON o.table_id = t.id
                    WHERE (
                        COALESCE(o.order_type, 'pos') IN ('online', 'delivery', 'takeaway')
                        OR o.table_code = 'ONLINE'
                        OR o.order_code LIKE 'ONL%'
                    )
                      AND COALESCE(o.order_type, 'pos') != 'pos'
                      AND o.status != 'cancelled'
                )";

                if (filterStatus == "active") {
                    sql += " AND o.status = 'pending'";
                } else {
                    sql += " AND (DATE(o.created_at) = '" + todayDate + "' OR o.status = 'pending')";
                }
                sql += " ORDER BY CASE WHEN o.status = 'pending' THEN 0 ELSE 1 END, o.id DESC LIMIT 100";

                ActiveSlaConfig slaCfg = getActiveSlaConfig(db);
                json orders = db.query(sql);
                for (auto& o : orders) {
                    int64_t oid = getInt(o, "id", 0);
                    o["kitchen_sla_minutes"] = slaCfg.kitchenSla;
                    o["waiter_sla_minutes"] = slaCfg.waiterSla;
                    o["active_sla_label"] = slaCfg.label;
                    o["kitchen_elapsed_minutes"] = computeElapsedMinutesSql(db, oid, "COALESCE(NULLIF(kitchen_sent_at, ''), created_at)");
                    std::string kReadyAt = getString(o, "kitchen_ready_at", "");
                    o["waiter_elapsed_minutes"] = kReadyAt.empty() ? 0 : computeElapsedMinutesSql(db, oid, "kitchen_ready_at");
                    json items = db.query("SELECT * FROM order_items WHERE order_id = :oid ORDER BY id ASC", {{":oid", oid}});
                    std::string summary;
                    for (size_t i = 0; i < items.size(); ++i) {
                        if (i > 0) summary += ", ";
                        summary += std::to_string(getInt(items[i], "quantity", 1)) + "x " + getString(items[i], "product_name", "Món");
                    }
                    o["items"] = items;
                    o["items_summary"] = summary.empty() ? "Chưa có chi tiết món" : summary;

                    std::string cname = getString(o, "customer_name", "");
                    std::string cphone = getString(o, "customer_phone", "");
                    if (cphone.empty()) {
                        size_t lp = cname.find('(');
                        size_t rp = cname.find(')', lp == std::string::npos ? 0 : lp);
                        if (lp != std::string::npos && rp != std::string::npos && rp > lp + 1) {
                            cphone = cname.substr(lp + 1, rp - lp - 1);
                        }
                    }
                    o["customer_phone"] = cphone;
                }

                sendJson(res, {{"success", true}, {"data", orders}});
                return;
            }

            // History
            if (action == "history") {
                std::string today = getCurrentDate();
                std::string dateFrom = BodyParser::getParam(req, body, "date_from", "");
                std::string dateTo = BodyParser::getParam(req, body, "date_to", "");
                std::string statusFilter = BodyParser::getParam(req, body, "status", "");
                std::string search = BodyParser::getParam(req, body, "search", "");
                std::string allDates = BodyParser::getParam(req, body, "all_dates", "");

                if (dateFrom.empty() && dateTo.empty() && allDates != "1" && search.empty()) {
                    dateFrom = today;
                    dateTo = today;
                }

                std::string sql = R"(
                    SELECT o.*,
                           COALESCE(u.role, '') as created_by_role,
                           (SELECT COALESCE(SUM(oi.quantity), 0) FROM order_items oi WHERE oi.order_id = o.id) as items_count,
                           (SELECT GROUP_CONCAT(oi.product_name || ' x' || oi.quantity, ', ') FROM order_items oi WHERE oi.order_id = o.id) as items_summary
                    FROM orders o
                    LEFT JOIN users u ON o.user_id = u.id
                    WHERE 1=1
                )";
                std::vector<std::pair<std::string, json>> params;
                if (!dateFrom.empty()) {
                    sql += " AND substr(o.created_at, 1, 10) >= :df";
                    params.emplace_back(":df", dateFrom);
                }
                if (!dateTo.empty()) {
                    sql += " AND substr(o.created_at, 1, 10) <= :dt";
                    params.emplace_back(":dt", dateTo);
                }
                if (!statusFilter.empty() && statusFilter != "all") {
                    sql += " AND o.status = :st";
                    params.emplace_back(":st", statusFilter);
                }
                if (!search.empty()) {
                    sql += " AND (o.order_code LIKE :q OR o.table_code LIKE :q OR o.user_name LIKE :q OR o.customer_name LIKE :q)";
                    params.emplace_back(":q", "%" + search + "%");
                }
                sql += " ORDER BY o.id DESC LIMIT 500";
                sendJson(res, {{"success", true}, {"data", db.query(sql, params)}});
                return;
            }

            // Step 3.5: Detail / Reprint Bill (In hóa đơn K80/K58)
            if (action.empty() || action == "detail" || action == "reprint") {
                int64_t orderId = 0, tableId = 0;
                try { orderId = std::stoll(BodyParser::getParam(req, body, "order_id", BodyParser::getParam(req, body, "id", "0"))); } catch (...) {}
                try { tableId = std::stoll(BodyParser::getParam(req, body, "table_id", "0")); } catch (...) {}

                if (orderId <= 0 && tableId > 0) {
                    auto tbl = db.queryRow("SELECT active_order_id FROM tables_areas WHERE id = :id", {{":id", tableId}});
                    if (!tbl.is_null()) orderId = getInt(tbl, "active_order_id", 0);
                }

                if (orderId <= 0) {
                    std::string sql = "SELECT * FROM orders ORDER BY id DESC LIMIT 50";
                    sendJson(res, {{"success", true}, {"data", db.query(sql)}});
                    return;
                }

                ensureOrderJukeboxQrToken(db, orderId);
                auto order = db.queryRow("SELECT * FROM orders WHERE id = :id", {{":id", orderId}});
                if (order.is_null()) {
                    sendError(res, "Không tìm thấy hóa đơn!", 404);
                    return;
                }

                json items = db.query("SELECT * FROM order_items WHERE order_id = :id ORDER BY id ASC", {{":id", orderId}});
                for (auto& it : items) {
                    if (it.contains("toppings_json") && !it["toppings_json"].is_null() && it["toppings_json"].is_string()) {
                        try {
                            it["toppings"] = json::parse(it["toppings_json"].get<std::string>());
                        } catch (...) {
                            it["toppings"] = json::array();
                        }
                    } else {
                        it["toppings"] = json::array();
                    }
                }

                sendJson(res, {
                    {"success", true},
                    {"order", order},
                    {"items", items},
                    {"store", getStoreInfo(db)}
                });
                return;
            }
        }

        // ------------------------------------------
        // B. POST REQUESTS
        // ------------------------------------------
        if (req.method == "POST") {
            ensureOrderWorkflowSchema(db);
            // Step 3.1: Save / Update Draft Order (Tạo đơn bán / cập nhật giỏ hàng / đặt hàng online)
            if (action == "save_order" || action == "save" || action == "customer_order") {
                bool isCustomerQr = (action == "customer_order");
                std::string orderMode = BodyParser::getParam(req, body, "order_mode", "");
                std::string clientIp = req.get_header_value("X-Forwarded-For");
                if (!clientIp.empty()) {
                    size_t cm = clientIp.find(',');
                    if (cm != std::string::npos) clientIp = clientIp.substr(0, cm);
                    while (!clientIp.empty() && clientIp.front() == ' ') clientIp.erase(clientIp.begin());
                }
                if (clientIp.empty()) clientIp = req.remote_addr;
                if (clientIp == "::1" || clientIp == "::ffff:127.0.0.1") clientIp = "127.0.0.1";
                else if (clientIp.rfind("::ffff:", 0) == 0) clientIp = clientIp.substr(7);
                if (clientIp.empty()) clientIp = "127.0.0.1";
                if (isCustomerQr) {
                    if (!requireModule(res, "qr_customer_order", "Thực Đơn QR Khách Hàng")) return;
                    std::string prePhone = BodyParser::getParam(req, body, "customer_phone", "");
                    std::string blReason;
                    if (Dot6Handlers::isQrClientBlacklisted(db, clientIp, prePhone, blReason)) {
                        sendJson(res, {{"success", false}, {"code", "QR_CLIENT_BLACKLISTED"}, {"message", blReason}}, 403);
                        return;
                    }
                    int retryQr = 0;
                    if (!SaleApp::Security::RateLimiter::instance().allow("qr_order", clientIp, 3, 600, retryQr)) {
                        sendJson(res, {{"success", false}, {"code", "QR_RATE_LIMITED"}, {"retry_after", retryQr}, {"message", "Đặt món QR quá nhanh! Vui lòng đợi " + std::to_string(retryQr) + " giây."}}, 429);
                        return;
                    }
                }
                int64_t tableId = 0;
                try { tableId = std::stoll(BodyParser::getParam(req, body, "table_id", "0")); } catch (...) {}
                if (isCustomerQr && (orderMode == "dine_in" || tableId > 0)) {
                    if (!requireModule(res, "qr_table_order", "Đặt Món QR Theo Bàn")) return;
                }
                std::string tableCode = BodyParser::getParam(req, body, "table_code", "MANG VỀ");
                std::string orderType = isCustomerQr ? (orderMode.empty() ? (tableId > 0 ? "dine_in" : "delivery") : orderMode) : (orderMode == "delivery" ? "delivery" : "pos");
                std::string initialKitchenStatus = "pending";

                if (isCustomerQr) {
                    if (orderType == "dine_in") {
                        if (tableId <= 0) {
                            sendErrorCode(res, "POS_TABLE_REQUIRED", "Vui lòng chọn đúng bàn đang trống trên sơ đồ quán!", json::object(), 400);
                            return;
                        }
                        auto tblCheck = db.queryRow("SELECT id, code, area_type FROM tables_areas WHERE id = :id LIMIT 1", {{":id", tableId}});
                        if (tblCheck.is_null()) {
                            sendErrorCode(res, "POS_TABLE_NOT_FOUND", "Bàn đã chọn không tồn tại!", json::object(), 400);
                            return;
                        }
                        tableCode = getString(tblCheck, "code", tableCode);
                        auto busyRow = db.queryRow("SELECT id FROM orders WHERE table_id = :tid AND status = 'pending' LIMIT 1", {{":tid", tableId}});
                        bool wantAppend = (body.contains("append") && ((body["append"].is_boolean() && body["append"].get<bool>()) || (body["append"].is_number() && body["append"].get<int>() != 0))) || BodyParser::getParam(req, body, "mode") == "append";
                        if (!busyRow.is_null() && !wantAppend) {
                            auto dupEarly = db.queryRow(R"(
                                SELECT id, order_code, table_id, table_code, kitchen_status, COALESCE(access_token, '') AS access_token
                                FROM orders
                                WHERE id = :bid AND status = 'pending' AND payment_status = 'unpaid'
                                  AND client_ip = :ip
                                  AND datetime(created_at) >= datetime('now', 'localtime', '-60 seconds')
                                LIMIT 1
                            )", {{":bid", getInt(busyRow, "id", 0)}, {":ip", clientIp}});
                            if (!dupEarly.is_null()) {
                                sendJson(res, {
                                    {"success", true},
                                    {"dedup_reused", true},
                                    {"message", "Đơn hàng vừa được tiếp nhận trước đó!"},
                                    {"order_id", getInt(dupEarly, "id", 0)},
                                    {"order_code", getString(dupEarly, "order_code", "")},
                                    {"tracking_token", getString(dupEarly, "order_code", "")},
                                    {"access_token", getString(dupEarly, "access_token", "")},
                                    {"table_id", getInt(dupEarly, "table_id", 0)},
                                    {"table_code", getString(dupEarly, "table_code", "")},
                                    {"kitchen_status", getString(dupEarly, "kitchen_status", "awaiting_waiter")},
                                    {"payment_status", "unpaid"}
                                });
                                return;
                            }
                            sendJson(res, {{"success", false}, {"code", "POS_TABLE_CONFLICT"}, {"params", {{"table", tableCode}}}, {"table_conflict", true}, {"message", "Bàn " + tableCode + " vừa có khách đặt trước. Vui lòng chọn bàn trống khác hoặc nhờ nhân viên hỗ trợ!"}}, 409);
                            return;
                        }
                        initialKitchenStatus = "awaiting_waiter";
                    } else if (orderType == "takeaway") {
                        sendJson(res, {{"success", false}, {"code", "MV_STAFF_ONLY"}, {"message", "Mã Mang Về (MV) chỉ do nhân viên quán tạo tại quầy. Vui lòng chọn Đặt Online Giao Ship hoặc Ngồi Tại Bàn!"}}, 400);
                        return;
                    } else {
                        orderType = "delivery";
                        tableId = 0;
                        tableCode = "ONLINE";
                        initialKitchenStatus = "awaiting_payment";
                    }
                }
                std::string customerName = BodyParser::getParam(req, body, "customer_name", "Khách vãng lai");
                std::string customerPhone = BodyParser::getParam(req, body, "customer_phone");
                if (!customerPhone.empty() && customerName.find(customerPhone) == std::string::npos) {
                    if (customerName.empty() || customerName == "Khách vãng lai") {
                        customerName = "Khách online (" + customerPhone + ")";
                    } else {
                        customerName += " (" + customerPhone + ")";
                    }
                }
                int guestCount = 1;
                try { guestCount = std::max(1, std::stoi(BodyParser::getParam(req, body, "guest_count", "1"))); } catch (...) {}

                double discountValue = 0.0;
                try { discountValue = std::stod(BodyParser::getParam(req, body, "discount_value", "0")); } catch (...) {}
                std::string discountType = BodyParser::getParam(req, body, "discount_type", "amount");
                if (discountType != "percent") discountType = "amount";

                double vatPercent = 0.0;
                try { vatPercent = std::stod(BodyParser::getParam(req, body, "vat_percent", "0")); } catch (...) {}
                std::string note = BodyParser::getParam(req, body, "note");

                json items = json::array();
                if (body.contains("items") && body["items"].is_array()) {
                    items = body["items"];
                }

                if (items.empty()) {
                    sendErrorCode(res, "POS_ORDER_EMPTY", "Giỏ hàng không có sản phẩm nào!", json::object(), 400);
                    return;
                }

                if (isCustomerQr) {
                    std::string tableSig = BodyParser::getParam(req, body, "table_sig", "");
                    auto strictRow = db.queryRow("SELECT setting_value FROM store_settings WHERE setting_key = 'qr_strict_signature' LIMIT 1");
                    bool strictSig = (!strictRow.is_null() && getString(strictRow, "setting_value", "0") == "1");
                    if ((!tableSig.empty()) || (strictSig && orderType == "dine_in")) {
                        std::string expectedSig = Dot6Handlers::hmacSha256Hex(Dot6Handlers::getOrCreateStoreSecret(db, "qr_hmac_secret"), tableCode).substr(0, 24);
                        if (tableSig != expectedSig) {
                            sendJson(res, {{"success", false}, {"code", "QR_INVALID_SIGNATURE"}, {"message", "Chữ ký QR bàn không hợp lệ hoặc đã bị giả mạo!"}}, 403);
                            return;
                        }
                    }
                    if (items.size() > 30) {
                        sendJson(res, {{"success", false}, {"code", "QR_LIMIT_EXCEEDED"}, {"message", "Đơn QR tối đa 30 dòng món!"}}, 400);
                        return;
                    }
                    int64_t totalQtyCap = 0;
                    for (const auto& itCheck : items) {
                        int64_t q = getInt(itCheck, "quantity", 1);
                        if (q < 1 || q > 20) {
                            sendJson(res, {{"success", false}, {"code", "QR_LIMIT_EXCEEDED"}, {"message", "Số lượng mỗi món trên đơn QR chỉ từ 1 đến 20!"}}, 400);
                            return;
                        }
                        totalQtyCap += q;
                    }
                    if (totalQtyCap > 50) {
                        sendJson(res, {{"success", false}, {"code", "QR_LIMIT_EXCEEDED"}, {"message", "Tổng số lượng món mỗi đơn QR tối đa 50 phần!"}}, 400);
                        return;
                    }
                }

                // Server-authoritative DB pricing (PAY-02): overwrite item prices from DB catalog
                for (auto& item : items) {
                    int64_t pid = getInt(item, "id", getInt(item, "product_id", 0));
                    if (pid <= 0 && isCustomerQr) {
                        sendJson(res, {{"success", false}, {"code", "INVALID_PRODUCT"}, {"message", "Món đặt QR không có mã sản phẩm hợp lệ!"}}, 400);
                        return;
                    }
                    if (pid > 0) {
                        auto pRow = db.queryRow("SELECT id, code, name, sale_price as price, unit FROM products WHERE id = :id", {{":id", pid}});
                        if (pRow.is_null()) {
                            sendJson(res, {{"success", false}, {"code", "INVALID_PRODUCT"}, {"message", "Sản phẩm ID " + std::to_string(pid) + " không tồn tại!"}}, 400);
                            return;
                        }
                        if (getString(item, "code", "").empty()) item["code"] = getString(pRow, "code", "");
                        if (getString(item, "name", "").empty()) item["name"] = getString(pRow, "name", "");
                        if (getString(item, "unit", "").empty()) item["unit"] = getString(pRow, "unit", "phần");
                        double basePrice = std::max(0.0, getDouble(pRow, "price", 0.0));
                        double topExtra = 0.0;
                        if (item.contains("toppings") && item["toppings"].is_array()) {
                            for (const auto& tp : item["toppings"]) {
                                int64_t tpid = getInt(tp, "id", 0);
                                if (tpid > 0) {
                                    auto tpRow = db.queryRow("SELECT sale_price FROM products WHERE id = :tid", {{":tid", tpid}});
                                    if (!tpRow.is_null()) topExtra += std::max(0.0, getDouble(tpRow, "sale_price", 0.0));
                                } else if (!isCustomerQr) {
                                    topExtra += std::max(0.0, getDouble(tp, "price", 0.0));
                                }
                            }
                        }
                        item["price"] = basePrice + topExtra;
                    }
                }

                auto userOpt = authUserOpt;
                int64_t userId = userOpt.has_value() ? userOpt->id : 1;
                std::string userName = userOpt.has_value() ? userOpt->fullname : "Thu ngân";
                std::string userRole = userOpt.has_value() ? userOpt->role : "cashier";

                bool isAppendMode = false;
                if (body.contains("append")) {
                    if (body["append"].is_boolean()) isAppendMode = body["append"].get<bool>();
                    else if (body["append"].is_number()) isAppendMode = (body["append"].get<int>() != 0);
                }
                if (BodyParser::getParam(req, body, "mode") == "append") isAppendMode = true;

                // Find existing active order on table or explicit order_id (for table_id == 0 Online orders)
                int64_t orderId = 0;
                try { orderId = std::stoll(BodyParser::getParam(req, body, "order_id", "0")); } catch (...) {}
                if (tableId > 0) {
                    auto tCheck = db.queryRow("SELECT active_order_id, code FROM tables_areas WHERE id = :id", {{":id", tableId}});
                    if (!tCheck.is_null()) {
                        int64_t tblOid = getInt(tCheck, "active_order_id", 0);
                        if (tblOid > 0) orderId = tblOid;
                        tableCode = getString(tCheck, "code", tableCode);
                    }
                }

                // Calculate subtotal from items
                double subtotal = 0.0;
                for (const auto& item : items) {
                    int64_t qty = std::max<int64_t>(1, getInt(item, "quantity", 1));
                    double price = getDouble(item, "price", 0.0);
                    subtotal += (qty * price);
                }

                ensurePromotionSchema(db);
                int64_t promoId = 0;
                try {
                    std::string pidStr = BodyParser::getParam(req, body, "promo_id");
                    if (!pidStr.empty()) promoId = std::stoll(pidStr);
                } catch (...) {}
                std::string promoCode = BodyParser::getParam(req, body, "promo_code", "");
                std::string promoName = BodyParser::getParam(req, body, "promo_name", "");

                double discountAmount = 0.0;
                if (!promoCode.empty()) {
                    std::string upCode = promoCode;
                    std::transform(upCode.begin(), upCode.end(), upCode.begin(), ::toupper);
                    auto pRow = db.queryRow("SELECT * FROM promotions WHERE UPPER(code) = :c LIMIT 1", {{":c", upCode}});
                    std::string pErr;
                    if (pRow.is_null() || !isPromoEligibleNow(db, pRow, subtotal, pErr)) {
                        sendErrorCode(res, "PROMO_INVALID", pErr.empty() ? ("Mã khuyến mãi [" + upCode + "] không tồn tại hoặc chưa đủ điều kiện áp dụng!") : pErr, json::object(), 400);
                        return;
                    }
                    promoId = getInt(pRow, "id", 0);
                    promoCode = getString(pRow, "code", upCode);
                    promoName = getString(pRow, "name", "");
                    discountType = getString(pRow, "discount_type", "percent");
                    discountValue = getDouble(pRow, "discount_value", 0.0);
                    discountAmount = computePromoDiscount(pRow, subtotal);
                } else if (discountValue <= 0.0) {
                    auto autoP = findBestAutoPromotion(db, subtotal);
                    if (!autoP.is_null()) {
                        promoId = getInt(autoP, "id", 0);
                        promoCode = getString(autoP, "code", "");
                        promoName = getString(autoP, "name", "");
                        discountType = getString(autoP, "discount_type", "percent");
                        discountValue = getDouble(autoP, "discount_value", 0.0);
                        discountAmount = computePromoDiscount(autoP, subtotal);
                    }
                } else if (discountType == "percent") {
                    discountAmount = (subtotal * std::min(100.0, std::max(0.0, discountValue))) / 100.0;
                } else {
                    discountAmount = std::min(subtotal, std::max(0.0, discountValue));
                }

                if (promoId <= 0 && discountAmount > 0.5) {
                    bool isHighDisc = (discountAmount >= 50000.0) || (discountType == "percent" && discountValue >= 20.0) || (subtotal > 0.0 && (discountAmount / subtotal) >= 0.20);
                    if (isHighDisc && (!userOpt.has_value() || (userOpt->role != "admin" && !userOpt->is_super_admin))) {
                        std::string mgrPin = BodyParser::getParam(req, body, "manager_pin", "");
                        json mgr;
                        if (!Dot6Handlers::verifyManagerPin(db, mgrPin, mgr)) {
                            sendErrorCode(res, "MANAGER_PIN_REQUIRED", "Chiết khấu >= 20% hoặc >= 50.000đ yêu cầu mã PIN Chủ quán (Admin)!", json::object(), 403);
                            return;
                        }
                    }
                }

                if (isCustomerQr) {
                    auto dupOrd = db.queryRow(R"(
                        SELECT o.id, o.order_code, o.table_id, o.table_code, o.kitchen_status, o.total_amount,
                               COALESCE(o.access_token, '') as access_token,
                               (SELECT COUNT(*) FROM order_items oi WHERE oi.order_id = o.id) as icnt
                        FROM orders o
                        WHERE o.status = 'pending' AND o.payment_status = 'unpaid'
                          AND o.client_ip = :ip AND o.table_code = :tc
                          AND ABS(o.subtotal - :sub) < 1.0
                          AND datetime(o.created_at) >= datetime('now', 'localtime', '-60 seconds')
                        ORDER BY o.id DESC LIMIT 1
                    )", {{":ip", clientIp}, {":tc", tableCode}, {":sub", subtotal}});
                    if (!dupOrd.is_null() && getInt(dupOrd, "icnt", 0) == static_cast<int64_t>(items.size())) {
                        sendJson(res, {
                            {"success", true},
                            {"dedup_reused", true},
                            {"message", "Đơn hàng vừa được tiếp nhận trước đó!"},
                            {"order_id", getInt(dupOrd, "id", 0)},
                            {"order_code", getString(dupOrd, "order_code", "")},
                            {"tracking_token", getString(dupOrd, "order_code", "")},
                            {"access_token", getString(dupOrd, "access_token", "")},
                            {"table_id", getInt(dupOrd, "table_id", 0)},
                            {"table_code", getString(dupOrd, "table_code", "")},
                            {"kitchen_status", getString(dupOrd, "kitchen_status", "awaiting_waiter")},
                            {"payment_status", "unpaid"},
                            {"total_amount", getDouble(dupOrd, "total_amount", subtotal)}
                        });
                        return;
                    }
                    if (!isAppendMode) {
                        int64_t pendingByIp = db.queryScalar(
                            "SELECT COUNT(*) FROM orders WHERE status = 'pending' AND payment_status = 'unpaid' AND client_ip = :ip AND order_type IN ('dine_in', 'takeaway', 'delivery', 'qr', 'online')",
                            {{":ip", clientIp}}
                        ).get<int64_t>();
                        if (pendingByIp >= 2) {
                            sendJson(res, {{"success", false}, {"code", "QR_PENDING_LIMIT"}, {"message", "Thiết bị của bạn đã có 2 đơn QR chưa thanh toán đang chờ xử lý!"}}, 429);
                            return;
                        }
                    }
                }

                std::string qrAccessToken = isCustomerQr ? SaleApp::Security::UploadGuard::makeRandomUuidName("q", "").substr(2) : "";

                double afterDiscount = std::max(0.0, subtotal - discountAmount);
                std::string vatMode = "none";
                double cfgVatRate = 0.0;
                {
                    auto mRow = db.queryRow("SELECT setting_value FROM store_settings WHERE setting_key = 'pos_vat_mode' LIMIT 1");
                    if (!mRow.is_null()) vatMode = getString(mRow, "setting_value", "none");
                    auto rRow = db.queryRow("SELECT setting_value FROM store_settings WHERE setting_key = 'pos_vat_rate' LIMIT 1");
                    if (!rRow.is_null()) { try { cfgVatRate = std::stod(getString(rRow, "setting_value", "0")); } catch (...) {} }
                    std::string reqMode = BodyParser::getParam(req, body, "vat_mode", "");
                    if (reqMode == "none" || reqMode == "exclusive" || reqMode == "inclusive") vatMode = reqMode;
                    if (vatPercent <= 0.0 && (vatMode == "exclusive" || vatMode == "inclusive") && cfgVatRate > 0.0) {
                        vatPercent = cfgVatRate;
                    }
                    if (vatMode == "none" && vatPercent > 0.0) vatMode = "exclusive";
                }
                double vatAmount = 0.0;
                double totalAmount = afterDiscount;
                if (vatMode == "inclusive" && vatPercent > 0.0) {
                    vatAmount = std::round(afterDiscount - (afterDiscount / (1.0 + vatPercent / 100.0)));
                    totalAmount = afterDiscount;
                } else if (vatPercent > 0.0) {
                    vatAmount = std::round((afterDiscount * vatPercent) / 100.0);
                    totalAmount = afterDiscount + vatAmount;
                }

                std::string nowStr = getCurrentTimestamp();
                std::string orderCode;

                db.beginTransaction();
                if (orderId > 0) {
                    auto existingOrder = db.queryRow("SELECT * FROM orders WHERE id = :id AND status = 'pending'", {{":id", orderId}});
                    if (existingOrder.is_null()) {
                        db.rollback();
                        sendJson(res, {{"success", false}, {"message", "Hóa đơn không tồn tại hoặc đã thanh toán trước đó!"}}, 400);
                        return;
                    }

                    orderCode = getString(existingOrder, "order_code", "");

                    if (isAppendMode) {
                        try { db.execute("ALTER TABLE order_items ADD COLUMN item_status TEXT DEFAULT ''"); } catch (...) {}
                        std::string prevKs = getString(existingOrder, "kitchen_status", "pending");
                        if (prevKs == "served" || prevKs == "ready" || prevKs == "preparing" || prevKs == "pending" || prevKs == "awaiting_waiter") {
                            db.execute("UPDATE order_items SET item_status = :pks WHERE order_id = :oid AND COALESCE(item_status, '') = ''",
                                {{":pks", prevKs}, {":oid", orderId}});
                        }
                        double oldSub = getDouble(existingOrder, "subtotal", 0.0);
                        double newSub = oldSub + subtotal;
                        double discVal = getDouble(existingOrder, "discount_value", 0.0);
                        std::string discT = getString(existingOrder, "discount_type", "amount");
                        double newDiscAmt = getDouble(existingOrder, "discount_amount", 0.0);
                        if (discT == "percent" && discVal > 0) {
                            newDiscAmt = (newSub * std::min(100.0, discVal)) / 100.0;
                        }
                        double vatPct = getDouble(existingOrder, "vat_percent", 0.0);
                        double newVatAmt = std::max(0.0, newSub - newDiscAmt) * (vatPct / 100.0);
                        double newTot = std::max(0.0, newSub - newDiscAmt) + newVatAmt;

                        std::string kSentNow = getCurrentTimestamp();
                        db.execute(R"(
                            UPDATE orders SET
                                subtotal = :sub, discount_amount = :disc, vat_amount = :vat,
                                total_amount = :tot, status = 'pending', completed_at = NULL,
                                kitchen_status = 'pending', kitchen_ready_at = NULL,
                                served_at = NULL, kitchen_sent_at = :ksent, prep_time_minutes = 0
                            WHERE id = :id AND status = 'pending'
                        )", {
                            {":sub", newSub}, {":disc", newDiscAmt}, {":vat", newVatAmt},
                            {":tot", newTot}, {":ksent", kSentNow}, {":id", orderId}
                        });
                        totalAmount = newTot;
                    } else {
                        // Replace mode: audit quantity drops/removals (PAY-02)
                        try {
                            json oldItRows = db.query("SELECT product_name, quantity, subtotal FROM order_items WHERE order_id = :id", {{":id", orderId}});
                            int64_t oldQtySum = 0;
                            double oldSubVal = 0.0;
                            for (const auto& oir : oldItRows) {
                                oldQtySum += getInt(oir, "quantity", 0);
                                oldSubVal += getDouble(oir, "subtotal", 0.0);
                            }
                            int64_t newQtySum = 0;
                            for (const auto& nir : items) newQtySum += std::max<int64_t>(1, getInt(nir, "quantity", 1));
                            if (newQtySum < oldQtySum || subtotal + 0.5 < oldSubVal) {
                                db.execute(R"(
                                    INSERT INTO audit_logs (action_code, action_label, severity, order_id, order_code, table_code, amount_impact, reason, user_id, user_name, user_role, details, created_at)
                                    VALUES ('ORDER_ITEM_MODIFIED', :lbl, 'WARN', :oid, :oc, :tc, :amt, 'Chỉnh sửa/giảm món ở chế độ Replace', :uid, :un, :ur, :dtl, :cat)
                                )", {
                                    {":lbl", "Sửa/giảm món bàn " + tableCode},
                                    {":oid", orderId}, {":oc", orderCode}, {":tc", tableCode},
                                    {":amt", std::max(0.0, oldSubVal - subtotal)},
                                    {":uid", userId}, {":un", userName}, {":ur", userRole},
                                    {":dtl", "SL cũ: " + std::to_string(oldQtySum) + " -> SL mới: " + std::to_string(newQtySum)},
                                    {":cat", nowStr}
                                });
                            }
                        } catch (...) {}

                        // Replace mode
                        db.execute(R"(
                            UPDATE orders SET
                                customer_name = :cname, guest_count = :gc, subtotal = :sub,
                                discount_type = :dt, discount_value = :dv, discount_amount = :da,
                                vat_percent = :vp, vat_amount = :va, total_amount = :tot,
                                user_id = :uid, user_name = :uname, note = :note,
                                kitchen_status = 'pending'
                            WHERE id = :id AND status = 'pending'
                        )", {
                            {":cname", customerName}, {":gc", guestCount}, {":sub", subtotal},
                            {":dt", discountType}, {":dv", discountValue}, {":da", discountAmount},
                            {":vp", vatPercent}, {":va", vatAmount}, {":tot", totalAmount},
                            {":uid", userId}, {":uname", userName}, {":note", note}, {":id", orderId}
                        });

                        db.execute("DELETE FROM order_items WHERE order_id = :id", {{":id", orderId}});
                    }
                } else {
                    // New Order
                    std::string today = getCurrentDate();
                    std::string dateCompact = today.substr(2, 2) + today.substr(5, 2) + today.substr(8, 2);
                    std::string orderChannel = BodyParser::getParam(req, body, "order_channel", "");
                    std::string chPrefix = "HD";
                    if (isCustomerQr) {
                        chPrefix = (orderType == "dine_in") ? "QR" : "ON";
                    } else if (orderType == "delivery" || tableCode == "ONLINE") {
                        if (orderChannel == "grab" || customerName.find("[GrabFood]") != std::string::npos) chPrefix = "GR";
                        else if (orderChannel == "shopee" || customerName.find("[ShopeeFood]") != std::string::npos) chPrefix = "SP";
                        else if (orderChannel == "be" || customerName.find("[BeFood]") != std::string::npos) chPrefix = "BE";
                        else chPrefix = "ON";
                    } else if (tableCode.rfind("MV", 0) == 0) {
                        chPrefix = "MV";
                    } else if (userRole == "waiter") {
                        chPrefix = "PV";
                    }
                    std::string prefix = chPrefix + dateCompact + "-";
                    auto maxVal = db.queryScalar("SELECT MAX(order_code) FROM orders WHERE order_code LIKE '" + prefix + "%'");
                    int64_t nextSeq = 1;
                    if (!maxVal.is_null() && maxVal.is_string()) {
                        std::string maxCode = maxVal.get<std::string>();
                        auto dashPos = maxCode.rfind('-');
                        if (dashPos != std::string::npos && dashPos + 1 < maxCode.length()) {
                            try {
                                nextSeq = std::stoll(maxCode.substr(dashPos + 1)) + 1;
                            } catch (...) {
                                nextSeq = 1;
                            }
                        }
                    }
                    while (true) {
                        std::stringstream ss;
                        ss << prefix << std::setw(4) << std::setfill('0') << nextSeq;
                        orderCode = ss.str();
                        auto existRow = db.queryScalar("SELECT id FROM orders WHERE order_code = '" + orderCode + "'");
                        if (existRow.is_null()) break;
                        nextSeq++;
                    }

                    std::string initialKitchenSentAt = (initialKitchenStatus == "pending") ? nowStr : "";
                    orderId = db.execute(R"(
                        INSERT INTO orders (
                            order_code, table_id, table_code, customer_name, guest_count,
                            subtotal, discount_type, discount_value, discount_amount, vat_percent, vat_amount,
                            total_amount, status, payment_status, kitchen_status, kitchen_sent_at, order_type, promo_id, promo_code, promo_name, user_id, user_name, note, access_token, client_ip, created_at
                        ) VALUES (
                            :code, :tid, :tcode, :cname, :gc,
                            :sub, :dt, :dv, :da, :vp, :va,
                            :tot, 'pending', 'unpaid', :kstat, :ksent, :otype, :pid, :pcode, :pname, :uid, :uname, :note, :atok, :cip, :created
                        )
                    )", {
                        {":code", orderCode}, {":tid", tableId > 0 ? json(tableId) : json(nullptr)},
                        {":tcode", tableCode}, {":cname", customerName}, {":gc", guestCount},
                        {":sub", subtotal}, {":dt", discountType}, {":dv", discountValue}, {":da", discountAmount},
                        {":vp", vatPercent}, {":va", vatAmount}, {":tot", totalAmount},
                        {":kstat", initialKitchenStatus}, {":ksent", initialKitchenSentAt}, {":otype", orderType},
                        {":pid", promoId}, {":pcode", promoCode}, {":pname", promoName},
                        {":uid", userId}, {":uname", userName}, {":note", note}, {":atok", qrAccessToken}, {":cip", clientIp}, {":created", nowStr}
                    });

                    if (orderId <= 0) {
                        db.rollback();
                        sendError(res, "Lỗi tạo hóa đơn (không thể lưu vào CSDL)!", 500);
                        return;
                    }

                    if (tableId > 0) {
                        db.execute("UPDATE tables_areas SET status = 'occupied', active_order_id = :oid, guest_count = :gc WHERE id = :id", {
                            {":oid", orderId}, {":gc", guestCount}, {":id", tableId}
                        });
                    }
                }

                // Insert order items
                for (const auto& item : items) {
                    int64_t pid = getInt(item, "id", getInt(item, "product_id", 0));
                    std::string pCode = getString(item, "code", getString(item, "product_code", ""));
                    std::string pName = getString(item, "name", getString(item, "product_name", ""));
                    std::string pUnit = getString(item, "unit", "ly");
                    int64_t qty = std::max<int64_t>(1, getInt(item, "quantity", 1));
                    double price = getDouble(item, "price", 0.0);
                    double lineTotal = qty * price;
                    std::string itemNote = getString(item, "note", "");
                    std::string tops = item.contains("toppings") ? item["toppings"].dump() : "";

                    db.execute(R"(
                        INSERT INTO order_items (
                            order_id, product_id, product_code, product_name, unit,
                            quantity, price, subtotal, note, toppings_json, cancel_status
                        ) VALUES (
                            :oid, :pid, :pcode, :pname, :unit,
                            :qty, :price, :sub, :note, :tops, 'none'
                        )
                    )", {
                        {":oid", orderId}, {":pid", pid}, {":pcode", pCode}, {":pname", pName}, {":unit", pUnit},
                        {":qty", qty}, {":price", price}, {":sub", lineTotal}, {":note", itemNote}, {":tops", tops}
                    });
                }

                if (isAppendMode) {
                    json recalc = recalculateOrderTotalsAndSettlement(db, orderId);
                    if (recalc.contains("total_amount")) totalAmount = recalc["total_amount"].get<double>();
                    if (recalc.value("settlement_status", "settled") == "extra_due") {
                        double diff = recalc.value("delta_amount", 0.0);
                        createOrderAlert(db, orderId, orderCode, tableId, tableCode, "extra_due",
                            "Cần thu thêm tiền " + tableCode,
                            "Khách gọi thêm món trên đơn đã thanh toán. Cần thu thêm " + std::to_string(static_cast<int64_t>(diff)) + "đ.",
                            "cashier");
                    }
                }

                if (isCustomerQr) {
                    std::string alertTitle = (orderType == "dine_in")
                        ? ("Khách QR đặt tại bàn " + tableCode)
                        : ((orderType == "takeaway") ? ("Đơn QR Mang Về " + tableCode) : ("Đơn QR Online mới " + orderCode));
                    std::string alertMsg = (orderType == "dine_in")
                        ? ("Khách " + customerName + " đặt " + std::to_string(items.size()) + " món tại bàn " + tableCode + ". Chờ duyệt gửi Bếp.")
                        : ("Đơn " + orderCode + " (" + std::to_string(static_cast<int64_t>(totalAmount)) + "đ) đang chờ xác nhận thanh toán trước khi chuyển Bếp.");
                    createOrderAlert(db, orderId, orderCode, tableId, tableCode,
                        (orderType == "dine_in" ? "qr_table_pending" : "qr_payment_pending"),
                        alertTitle, alertMsg, "all");
                }

                // Kitchen Service Log
                std::string logAction = isAppendMode ? "add_items" : "order_created";
                std::string logLabel = isAppendMode ? "Gọi thêm món" : "Nhận order món";
                std::string logNote = "Order bàn " + tableCode + " (" + std::to_string(items.size()) + " món, " + std::to_string(static_cast<int64_t>(totalAmount)) + "đ)";

                db.execute(R"(
                    INSERT INTO kitchen_service_logs (
                        order_id, order_code, table_code, action, action_label, user_id, user_name, user_role, duration_seconds, note, created_at
                    ) VALUES (
                        :oid, :code, :tcode, :act, :lbl, :uid, :uname, :urole, 0, :note, :cat
                    )
                )", {
                    {":oid", orderId}, {":code", orderCode}, {":tcode", tableCode},
                    {":act", logAction}, {":lbl", logLabel}, {":uid", userId}, {":uname", userName},
                    {":urole", userRole}, {":note", logNote}, {":cat", nowStr}
                });

                db.commit();

                json store = getStoreInfo(db);
                std::string bankId = store.value("bank_id", "OCB");
                std::string accNo = store.value("bank_account_no", "");
                std::string accName = store.value("bank_account_name", "");
                std::string vietQrUrl;
                if (!accNo.empty()) {
                    std::stringstream vss;
                    vss << "/api/payment/vietqr_svg?amount=" << static_cast<int64_t>(totalAmount)
                        << "&info=" << httplib::detail::encode_url("THANH TOAN " + orderCode);
                    vietQrUrl = vss.str();
                }

                sendJson(res, {
                    {"success", true},
                    {"message", "Lưu đơn hàng thành công!"},
                    {"order_id", orderId},
                    {"order_code", orderCode},
                    {"tracking_token", orderCode},
                    {"access_token", qrAccessToken},
                    {"table_id", tableId},
                    {"table_code", tableCode},
                    {"order_type", orderType},
                    {"kitchen_status", initialKitchenStatus},
                    {"payment_status", "unpaid"},
                    {"total_amount", totalAmount},
                    {"vietqr_url", vietQrUrl}
                });
                return;
            }

            // Step 3.3: Kitchen Marks Ready (Bếp báo xong món)
            if (action == "kitchen_ready") {
                int64_t orderId = 0, tableId = 0;
                try { orderId = std::stoll(BodyParser::getParam(req, body, "order_id", "0")); } catch (...) {}
                try { tableId = std::stoll(BodyParser::getParam(req, body, "table_id", "0")); } catch (...) {}

                if (orderId <= 0 && tableId > 0) {
                    auto tbl = db.queryRow("SELECT active_order_id FROM tables_areas WHERE id = :id", {{":id", tableId}});
                    if (!tbl.is_null()) orderId = getInt(tbl, "active_order_id", 0);
                }

                if (orderId <= 0) {
                    sendJson(res, {{"success", false}, {"message", "Không tìm thấy hóa đơn cần báo hoàn thành!"}}, 400);
                    return;
                }

                auto ord = db.queryRow("SELECT order_code, table_code, created_at, kitchen_status, user_id, user_name, COALESCE(remind_count, 0) as remind_count FROM orders WHERE id = :id", {{":id", orderId}});
                if (ord.is_null()) {
                    sendJson(res, {{"success", false}, {"message", "Hóa đơn không tồn tại!"}}, 404);
                    return;
                }

                auto userOpt = AuthService::instance().authenticate(req);
                int64_t kUserId = userOpt.has_value() ? userOpt->id : 5;
                std::string kUserName = userOpt.has_value() ? userOpt->fullname : "Tổ Pha Chế & Bếp";
                std::string kRole = userOpt.has_value() ? userOpt->role : "kitchen";

                std::string nowStr = getCurrentTimestamp();
                std::string prevKStatus = getString(ord, "kitchen_status", "pending");
                bool wasAlreadyReady = (prevKStatus == "ready");
                ActiveSlaConfig slaCfg = getActiveSlaConfig(db);
                int prepMinutes = computeElapsedMinutesSql(db, orderId, "COALESCE(NULLIF(kitchen_sent_at, ''), created_at)");
                std::string tCode = getString(ord, "table_code", "Bàn");
                std::string oCode = getString(ord, "order_code", "");

                db.beginTransaction();
                if (wasAlreadyReady) {
                    int nextRemind = static_cast<int>(getInt(ord, "remind_count", 0)) + 1;
                    db.execute(R"(
                        UPDATE orders SET 
                            kitchen_ready_at = :kat,
                            remind_count = :rc,
                            last_reminded_at = :rat
                        WHERE id = :id AND status = 'pending'
                    )", {
                        {":kat", nowStr}, {":rc", nextRemind}, {":rat", nowStr}, {":id", orderId}
                    });
                    int penalty = std::abs(slaCfg.settings.value("kpi_waiter_remind_penalty", 3));
                    if (penalty > 0) {
                        int64_t wUid = getInt(ord, "user_id", 0);
                        std::string wUname = getString(ord, "user_name", "Phục vụ");
                        recordKpiEvent(db, wUid, wUname, "waiter", orderId, oCode, tCode, "waiter_reminded", -penalty,
                            "Bếp bấm Báo lại lần " + std::to_string(nextRemind) + " để nhắc bưng món bàn " + tCode);
                    }
                } else {
                    db.execute(R"(
                        UPDATE orders SET 
                            kitchen_status = 'ready', kitchen_ready_at = :kat,
                            kitchen_user_id = :kuid, kitchen_user_name = :kuname,
                            prep_time_minutes = :prep
                        WHERE id = :id AND status = 'pending'
                    )", {
                        {":kat", nowStr}, {":kuid", kUserId}, {":kuname", kUserName},
                        {":prep", prepMinutes}, {":id", orderId}
                    });
                    if (prepMinutes <= slaCfg.kitchenSla) {
                        int bonus = slaCfg.settings.value("kpi_kitchen_ontime_pts", 2);
                        if (bonus != 0) {
                            recordKpiEvent(db, kUserId, kUserName, "kitchen", orderId, oCode, tCode, "kitchen_ontime", bonus,
                                "Bếp hoàn thành trong " + std::to_string(prepMinutes) + "p (SLA " + std::to_string(slaCfg.kitchenSla) + "p)");
                        }
                    }
                }

                syncOrderStatus(db, orderId);

                // Ghi nhật ký bếp
                db.execute(R"(
                    INSERT INTO kitchen_service_logs (
                        order_id, order_code, table_code, action, action_label, user_id, user_name, user_role, duration_seconds, note, created_at
                    ) VALUES (
                        :oid, :code, :tcode, 'kitchen_ready', 'Bếp báo xong món', :uid, :uname, :urole, 60, :note, :cat
                    )
                )", {
                    {":oid", orderId}, {":code", oCode}, {":tcode", tCode},
                    {":uid", kUserId}, {":uname", kUserName}, {":urole", kRole},
                    {":note", "Bếp hoàn thành chế biến sau " + std::to_string(prepMinutes) + " phút"},
                    {":cat", nowStr}
                });

                // Gửi chuông thông báo phục vụ (kèm key/params i18n)
                ensureNotifI18nSchema(db);
                json krParams = {{"table", tCode}, {"order_code", oCode}, {"prep_minutes", prepMinutes}};
                db.execute(R"(
                    INSERT INTO app_notifications (
                        type, order_id, table_code, title, message, title_key, msg_key, msg_params_json, is_read_waiter, is_read_cashier, created_at
                    ) VALUES (
                        'kitchen_ready', :oid, :tcode, :title, :msg, 'notif.kitchen_ready_title', 'notif.kitchen_ready_msg', :mp, 0, 0, :cat
                    )
                )", {
                    {":oid", orderId}, {":tcode", tCode},
                    {":title", "🔔 Bếp báo xong món: " + tCode},
                    {":msg", "Món ăn bàn " + tCode + " đã chế biến xong, vui lòng bưng ra!"},
                    {":mp", krParams.dump()},
                    {":cat", nowStr}
                });
                db.commit();

                // Đẩy thông báo Apple/Android Web Push ngay lập tức cho Phục vụ đang trực ca
                SaleApp::Backend::SlaveMobileStaff::dispatchWebPushToWorkingStaffAsync(
                    "🔔 Bếp báo xong món: " + tCode,
                    "Món ăn bàn " + tCode + " đã chế biến xong, vui lòng bưng ra!",
                    "/staff",
                    0
                );

                sendJson(res, {
                    {"success", true},
                    {"code", "KDS_READY_SENT"},
                    {"params", krParams},
                    {"message", "Đã thông báo xong món cho bàn " + tCode + " đến phục vụ!"},
                    {"table_code", tCode}
                });
                return;
            }

            // Step 3.3: Waiter Served (Phục vụ đã mang ra bàn / bàn giao đơn Online)
            if (action == "waiter_served" || action == "kitchen_archive" || action == "mark_served") {
                int64_t orderId = 0, tableId = 0;
                try { orderId = std::stoll(BodyParser::getParam(req, body, "order_id", "0")); } catch (...) {}
                try { tableId = std::stoll(BodyParser::getParam(req, body, "table_id", "0")); } catch (...) {}

                if (orderId <= 0 && tableId > 0) {
                    auto tbl = db.queryRow("SELECT active_order_id FROM tables_areas WHERE id = :id", {{":id", tableId}});
                    if (!tbl.is_null()) orderId = getInt(tbl, "active_order_id", 0);
                }

                if (orderId <= 0) {
                    sendJson(res, {{"success", false}, {"message", "Không tìm thấy đơn hàng!"}}, 400);
                    return;
                }

                auto ord = db.queryRow("SELECT order_code, table_code, kitchen_ready_at, kitchen_status FROM orders WHERE id = :id", {{":id", orderId}});
                if (ord.is_null()) {
                    sendJson(res, {{"success", false}, {"message", "Đơn hàng không tồn tại!"}}, 404);
                    return;
                }

                auto userOpt = AuthService::instance().authenticate(req);
                int64_t wUserId = userOpt.has_value() ? userOpt->id : 3;
                std::string wUserName = userOpt.has_value() ? userOpt->fullname : "Nhân viên phục vụ";
                std::string wRole = userOpt.has_value() ? userOpt->role : "waiter";

                std::string nowStr = getCurrentTimestamp();
                ActiveSlaConfig slaCfg = getActiveSlaConfig(db);
                std::string kReadyAt = getString(ord, "kitchen_ready_at", "");
                int deliverMinutes = kReadyAt.empty() ? 1 : computeElapsedMinutesSql(db, orderId, "kitchen_ready_at");
                std::string tCode = getString(ord, "table_code", "Bàn");
                std::string oCode = getString(ord, "order_code", "");

                db.beginTransaction();
                db.execute(R"(
                    UPDATE orders SET 
                        kitchen_status = 'served', served_at = :sat,
                        served_user_id = :suid, served_user_name = :suname,
                        deliver_time_minutes = :deliv
                    WHERE id = :id AND COALESCE(status, 'pending') != 'cancelled'
                )", {
                    {":sat", nowStr}, {":suid", wUserId}, {":suname", wUserName},
                    {":deliv", deliverMinutes}, {":id", orderId}
                });

                if (deliverMinutes <= slaCfg.waiterSla) {
                    int bonus = slaCfg.settings.value("kpi_waiter_ontime_pts", 2);
                    if (bonus != 0) {
                        recordKpiEvent(db, wUserId, wUserName, "waiter", orderId, oCode, tCode, "waiter_ontime", bonus,
                            "Phục vụ bưng ra trong " + std::to_string(deliverMinutes) + "p (SLA " + std::to_string(slaCfg.waiterSla) + "p)");
                    }
                }

                syncOrderStatus(db, orderId);

                db.execute(R"(
                    INSERT INTO kitchen_service_logs (
                        order_id, order_code, table_code, action, action_label, user_id, user_name, user_role, duration_seconds, note, created_at
                    ) VALUES (
                        :oid, :code, :tcode, 'waiter_served', 'Phục vụ đã bưng ra bàn', :uid, :uname, :urole, 60, :note, :cat
                    )
                )", {
                    {":oid", orderId}, {":code", oCode}, {":tcode", tCode},
                    {":uid", wUserId}, {":uname", wUserName}, {":urole", wRole},
                    {":note", "Đã bưng ra bàn sau " + std::to_string(deliverMinutes) + " phút"},
                    {":cat", nowStr}
                });
                db.commit();

                sendJson(res, {
                    {"success", true},
                    {"message", "Đã ghi nhận bưng món ra bàn " + tCode + " thành công!"},
                    {"table_code", tCode}
                });
                return;
            }

            if (action == "kitchen_reopen") {
                int64_t orderId = 0;
                try { orderId = std::stoll(BodyParser::getParam(req, body, "order_id", "0")); } catch (...) {}
                if (orderId <= 0) { sendError(res, "Thiếu order_id!"); return; }
                db.execute("UPDATE orders SET kitchen_status = 'preparing', status = 'pending', completed_at = NULL WHERE id = :id AND status != 'cancelled'", {{":id", orderId}});
                sendJson(res, {{"success", true}, {"message", "Đã mở lại phiếu bếp!"}});
                return;
            }

            // Step 3.4: Checkout & Payment (Thanh toán hóa đơn)
            if (action == "checkout" || action == "pay_order") {
                std::string idempKey = req.get_header_value("X-Idempotency-Key");
                if (idempKey.empty()) idempKey = BodyParser::getParam(req, body, "idempotency_key", "");
                if (!idempKey.empty()) {
                    auto prevPaid = db.queryRow("SELECT * FROM orders WHERE idempotency_key = :ik AND payment_status = 'paid' LIMIT 1", {{":ik", idempKey}});
                    if (!prevPaid.is_null()) {
                        json prevItems = db.query("SELECT * FROM order_items WHERE order_id = :id ORDER BY id ASC", {{":id", getInt(prevPaid, "id", 0)}});
                        sendJson(res, {
                            {"success", true},
                            {"idempotent_replay", true},
                            {"message", "Đơn đã được thanh toán trước đó (Idempotent)."},
                            {"order", prevPaid},
                            {"items", prevItems},
                            {"store", getStoreInfo(db)}
                        });
                        return;
                    }
                }

                int64_t orderId = 0, tableId = 0;
                try { orderId = std::stoll(BodyParser::getParam(req, body, "order_id", "0")); } catch (...) {}
                try { tableId = std::stoll(BodyParser::getParam(req, body, "table_id", "0")); } catch (...) {}

                if (orderId <= 0 && tableId > 0) {
                    auto tbl = db.queryRow("SELECT active_order_id FROM tables_areas WHERE id = :id", {{":id", tableId}});
                    if (!tbl.is_null()) orderId = getInt(tbl, "active_order_id", 0);
                }

                if (orderId <= 0) {
                    sendJson(res, {{"success", false}, {"message", "Không tìm thấy hóa đơn cần thanh toán!"}}, 400);
                    return;
                }

                auto ord = db.queryRow("SELECT * FROM orders WHERE id = :id AND status = 'pending'", {{":id", orderId}});
                if (ord.is_null()) {
                    sendJson(res, {{"success", false}, {"message", "Hóa đơn không tồn tại hoặc đã được thanh toán trước đó!"}}, 400);
                    return;
                }

                int64_t pendingVoidCnt = db.queryScalar(
                    "SELECT COUNT(*) FROM order_items WHERE order_id = :oid AND COALESCE(cancel_status, 'none') = 'pending_kitchen'",
                    {{":oid", orderId}}
                ).get<int64_t>();
                if (pendingVoidCnt > 0 || getInt(ord, "pending_void", 0) == 1 || getString(ord, "kitchen_status", "") == "cancel_requested") {
                    sendJson(res, {{"success", false}, {"code", "ORDER_PENDING_VOID"}, {"pending_void", true}, {"message", "Đơn này đang có yêu cầu hủy/món chờ Bếp duyệt hủy. Vui lòng xử lý trước khi thanh toán!"}}, 409);
                    return;
                }

                std::string paymentMethod = BodyParser::getParam(req, body, "payment_method", "cash");
                if (paymentMethod != "banking" && paymentMethod != "card" && paymentMethod != "split") paymentMethod = "cash";
                std::string cardTxRef = BodyParser::getParam(req, body, "card_tx_ref", "");

                double subtotal = getDouble(ord, "subtotal", 0.0);
                double discountValue = getDouble(ord, "discount_value", 0.0);
                try {
                    std::string dvStr = BodyParser::getParam(req, body, "discount_value");
                    if (!dvStr.empty()) discountValue = std::stod(dvStr);
                } catch (...) {}

                std::string discountType = BodyParser::getParam(req, body, "discount_type", getString(ord, "discount_type", "amount"));
                if (discountType != "percent") discountType = "amount";

                double vatPercent = getDouble(ord, "vat_percent", 0.0);
                try {
                    std::string vpStr = BodyParser::getParam(req, body, "vat_percent");
                    if (!vpStr.empty()) vatPercent = std::stod(vpStr);
                } catch (...) {}

                ensurePromotionSchema(db);
                int64_t promoId = 0;
                try {
                    std::string pidStr = BodyParser::getParam(req, body, "promo_id");
                    if (!pidStr.empty()) promoId = std::stoll(pidStr);
                } catch (...) {}
                std::string promoCode = BodyParser::getParam(req, body, "promo_code", "");
                std::string promoName = BodyParser::getParam(req, body, "promo_name", "");

                double discountAmount = 0.0;
                if (!promoCode.empty()) {
                    std::string upCode = promoCode;
                    std::transform(upCode.begin(), upCode.end(), upCode.begin(), ::toupper);
                    auto pRow = db.queryRow("SELECT * FROM promotions WHERE UPPER(code) = :c LIMIT 1", {{":c", upCode}});
                    std::string pErr;
                    if (pRow.is_null() || !isPromoEligibleNow(db, pRow, subtotal, pErr)) {
                        sendErrorCode(res, "PROMO_INVALID", pErr.empty() ? ("Mã khuyến mãi [" + upCode + "] không tồn tại hoặc không hợp lệ!") : pErr, json::object(), 400);
                        return;
                    }
                    promoId = getInt(pRow, "id", 0);
                    promoCode = getString(pRow, "code", upCode);
                    promoName = getString(pRow, "name", "");
                    discountType = getString(pRow, "discount_type", "percent");
                    discountValue = getDouble(pRow, "discount_value", 0.0);
                    discountAmount = computePromoDiscount(pRow, subtotal);
                } else if (discountValue <= 0.0) {
                    auto autoP = findBestAutoPromotion(db, subtotal);
                    if (!autoP.is_null()) {
                        promoId = getInt(autoP, "id", 0);
                        promoCode = getString(autoP, "code", "");
                        promoName = getString(autoP, "name", "");
                        discountType = getString(autoP, "discount_type", "percent");
                        discountValue = getDouble(autoP, "discount_value", 0.0);
                        discountAmount = computePromoDiscount(autoP, subtotal);
                    }
                } else if (discountType == "percent") {
                    discountAmount = (subtotal * std::min(100.0, std::max(0.0, discountValue))) / 100.0;
                } else {
                    discountAmount = std::min(subtotal, std::max(0.0, discountValue));
                }

                auto userOpt = authUserOpt;
                int64_t cUserId = userOpt.has_value() ? userOpt->id : 1;
                std::string cUserName = userOpt.has_value() ? userOpt->fullname : "Thu ngân";
                std::string cRole = userOpt.has_value() ? userOpt->role : "cashier";

                if (promoId <= 0 && discountAmount > 0.5) {
                    bool isHighDisc = (discountAmount >= 50000.0) || (discountType == "percent" && discountValue >= 20.0) || (subtotal > 0.0 && (discountAmount / subtotal) >= 0.20);
                    if (isHighDisc && (!userOpt.has_value() || (userOpt->role != "admin" && !userOpt->is_super_admin))) {
                        std::string mgrPin = BodyParser::getParam(req, body, "manager_pin", "");
                        json mgr;
                        if (!Dot6Handlers::verifyManagerPin(db, mgrPin, mgr)) {
                            sendErrorCode(res, "MANAGER_PIN_REQUIRED", "Chiết khấu >= 20% hoặc >= 50.000đ yêu cầu mã PIN Chủ quán (Admin)!", json::object(), 403);
                            return;
                        }
                    }
                }

                double afterDiscount = std::max(0.0, subtotal - discountAmount);
                std::string vatMode = "none";
                double cfgVatRate = 0.0;
                {
                    auto mRow = db.queryRow("SELECT setting_value FROM store_settings WHERE setting_key = 'pos_vat_mode' LIMIT 1");
                    if (!mRow.is_null()) vatMode = getString(mRow, "setting_value", "none");
                    auto rRow = db.queryRow("SELECT setting_value FROM store_settings WHERE setting_key = 'pos_vat_rate' LIMIT 1");
                    if (!rRow.is_null()) { try { cfgVatRate = std::stod(getString(rRow, "setting_value", "0")); } catch (...) {} }
                    std::string reqMode = BodyParser::getParam(req, body, "vat_mode", "");
                    if (reqMode == "none" || reqMode == "exclusive" || reqMode == "inclusive") vatMode = reqMode;
                    if (vatPercent <= 0.0 && (vatMode == "exclusive" || vatMode == "inclusive") && cfgVatRate > 0.0) {
                        vatPercent = cfgVatRate;
                    }
                    if (vatMode == "none" && vatPercent > 0.0) vatMode = "exclusive";
                }
                double vatAmount = 0.0;
                double totalAmount = afterDiscount;
                if (vatMode == "inclusive" && vatPercent > 0.0) {
                    vatAmount = std::round(afterDiscount - (afterDiscount / (1.0 + vatPercent / 100.0)));
                    totalAmount = afterDiscount;
                } else if (vatPercent > 0.0) {
                    vatAmount = std::round((afterDiscount * vatPercent) / 100.0);
                    totalAmount = afterDiscount + vatAmount;
                }

                double cashReceived = totalAmount;
                try {
                    std::string crStr = BodyParser::getParam(req, body, "cash_received");
                    if (!crStr.empty()) cashReceived = std::stod(crStr);
                } catch (...) {}

                double sCash = std::max(0.0, getDouble(body, "split_cash", 0.0));
                double sBank = std::max(0.0, getDouble(body, "split_banking", 0.0));
                double sCard = std::max(0.0, getDouble(body, "split_card", 0.0));
                std::string breakdownJsonStr = "";

                double changeAmount = 0.0;
                if (paymentMethod == "split") {
                    double splitSum = sCash + sBank + sCard;
                    if (splitSum + 1.0 < totalAmount) {
                        sendErrorCode(res, "SPLIT_UNDERPAID", "Tổng tiền tách thanh toán chưa đủ tổng hóa đơn!", json::object(), 400);
                        return;
                    }
                    cashReceived = sCash;
                    changeAmount = std::max(0.0, splitSum - totalAmount);
                    breakdownJsonStr = json({{"cash", sCash}, {"banking", sBank}, {"card", sCard}}).dump();
                } else if (paymentMethod == "cash") {
                    if (cashReceived < totalAmount) cashReceived = totalAmount;
                    changeAmount = std::max(0.0, cashReceived - totalAmount);
                } else {
                    cashReceived = totalAmount;
                    changeAmount = 0.0;
                }

                std::string nowStr = getCurrentTimestamp();

                db.beginTransaction();
                db.execute(R"(
                    UPDATE orders SET
                        discount_type = :dt, discount_value = :dv, discount_amount = :da,
                        promo_id = :pid, promo_code = :pcode, promo_name = :pname,
                        vat_percent = :vp, vat_amount = :va, total_amount = :tot,
                        paid_amount = :tot, settlement_status = 'settled',
                        payment_method = :pm, cash_received = :cr, change_amount = :ca,
                        payment_status = 'paid', payment_verified_by = :vby, paid_at = :pat,
                        card_tx_ref = :cref, idempotency_key = :ikey, payment_breakdown_json = :pbrk
                    WHERE id = :id
                )", {
                    {":dt", discountType}, {":dv", discountValue}, {":da", discountAmount},
                    {":pid", promoId}, {":pcode", promoCode}, {":pname", promoName},
                    {":vp", vatPercent}, {":va", vatAmount}, {":tot", totalAmount},
                    {":pm", paymentMethod}, {":cr", cashReceived}, {":ca", changeAmount},
                    {":vby", cUserName}, {":pat", nowStr}, {":cref", cardTxRef},
                    {":ikey", idempKey}, {":pbrk", breakdownJsonStr}, {":id", orderId}
                });
                if (paymentMethod == "split") {
                    auto insertLeg = [&](const std::string& m, double amt, const std::string& ref) {
                        if (amt <= 0.5) return;
                        db.execute(R"(
                            INSERT INTO payment_transactions (order_id, order_code, tx_type, method, amount, bank_ref, verified_by, note, created_at)
                            VALUES (:oid, :oc, 'pay', :pm, :amt, :bref, :vby, 'Thanh toán tách phương thức (Split)', :cat)
                        )", {
                            {":oid", orderId}, {":oc", getString(ord, "order_code", "")},
                            {":pm", m}, {":amt", amt}, {":bref", ref}, {":vby", cUserName}, {":cat", nowStr}
                        });
                    };
                    insertLeg("cash", std::max(0.0, sCash - changeAmount), "");
                    insertLeg("banking", sBank, "");
                    insertLeg("card", sCard, cardTxRef);
                } else {
                    db.execute(R"(
                        INSERT INTO payment_transactions (order_id, order_code, tx_type, method, amount, bank_ref, verified_by, note, created_at)
                        VALUES (:oid, :oc, 'pay', :pm, :amt, :bref, :vby, 'Thanh toán tại quầy POS', :cat)
                    )", {
                        {":oid", orderId}, {":oc", getString(ord, "order_code", "")},
                        {":pm", paymentMethod}, {":amt", totalAmount}, {":bref", cardTxRef}, {":vby", cUserName}, {":cat", nowStr}
                    });
                }

                // Evaluate 3 factors (Single ORDER_PAID emitted strictly post-commit below)
                syncOrderStatus(db, orderId);
                ensureOrderJukeboxQrToken(db, orderId);

                // Fetch completed order & items
                auto completedOrder = db.queryRow("SELECT * FROM orders WHERE id = :id", {{":id", orderId}});
                json items = db.query("SELECT * FROM order_items WHERE order_id = :id ORDER BY id ASC", {{":id", orderId}});

                // Log checkout
                db.execute(R"(
                    INSERT INTO kitchen_service_logs (
                        order_id, order_code, table_code, action, action_label, user_id, user_name, user_role, duration_seconds, note, created_at
                    ) VALUES (
                        :oid, :code, :tcode, 'checkout', 'Thanh toán hoàn tất', :uid, :uname, :urole, 0, :note, :cat
                    )
                )", {
                    {":oid", orderId}, {":code", getString(completedOrder, "order_code", "")}, {":tcode", getString(completedOrder, "table_code", "")},
                    {":uid", cUserId}, {":uname", cUserName}, {":urole", cRole},
                    {":note", "Đã thanh toán " + std::to_string(static_cast<int64_t>(totalAmount)) + "đ (" + paymentMethod + ")"},
                    {":cat", nowStr}
                });

                // Kiểm toán nội bộ: Nếu hóa đơn có áp dụng Giảm giá thủ công, tự động ghi vào audit_logs
                if (discountAmount > 0) {
                    std::string discReason = BodyParser::getParam(req, body, "discount_reason", getString(ord, "note", "Áp dụng chiết khấu tại quầy"));
                    if (discReason.empty()) discReason = "Áp dụng chiết khấu tại quầy";
                    bool isHighDisc = (discountAmount >= 50000.0) || (discountType == "percent" && discountValue >= 20.0);
                    db.execute(R"(
                        INSERT INTO audit_logs (
                            action_code, action_label, severity, order_id, order_code, table_code,
                            amount_impact, reason, user_id, user_name, user_role, details, created_at
                        ) VALUES (
                            'MANUAL_DISCOUNT', :albl, :sev, :oid, :ocode, :tcode,
                            :amt, :rsn, :uid, :uname, :urole, :dtl, :cat
                        )
                    )", {
                        {":albl", "Giảm giá hóa đơn bàn " + getString(completedOrder, "table_code", "")},
                        {":sev", isHighDisc ? "CRITICAL" : "WARN"},
                        {":oid", orderId},
                        {":ocode", getString(completedOrder, "order_code", "")},
                        {":tcode", getString(completedOrder, "table_code", "")},
                        {":amt", discountAmount},
                        {":rsn", discReason},
                        {":uid", cUserId},
                        {":uname", cUserName},
                        {":urole", cRole},
                        {":dtl", "Giảm " + std::to_string(static_cast<int64_t>(discountAmount)) + "đ trên tổng " + std::to_string(static_cast<int64_t>(subtotal)) + "đ"},
                        {":cat", nowStr}
                    });
                }
                db.commit();

                // [Cross-Module Orchestration]: Phát sự kiện toàn cục ORDER_PAID cho các Module Plugin (Media Stream & Network QoS)
                try {
                    json orderPaidEvt = {
                        {"order_id", orderId},
                        {"order_code", getString(completedOrder, "order_code", "")},
                        {"table_code", getString(completedOrder, "table_code", "")},
                        {"table_name", getString(completedOrder, "table_code", "")},
                        {"total_amount", totalAmount},
                        {"payment_method", paymentMethod}
                    };
                    CyberNexus::PluginManager::instance().dispatchEvent("ORDER_PAID", orderPaidEvt);
                } catch (...) {}

                json store = getStoreInfo(db);
                json vietQrUrl = nullptr;
                json vietQrPayload = nullptr;
                if (paymentMethod == "banking" || paymentMethod == "split") {
                    std::string bId = store.value("bank_id", "OCB");
                    std::string aNo = store.value("bank_account_no", "0918608073");
                    std::string aNm = store.value("bank_account_name", "NGUYEN CHI HUNG");
                    std::string oCd = getString(completedOrder, "order_code", "");
                    int64_t amtInt = static_cast<int64_t>(std::llround(totalAmount));
                    vietQrPayload = SaleApp::VietQr::buildEmvCoPayload(bId, aNo, amtInt, "TT " + oCd, aNm);
                    vietQrUrl = "/api/payment/vietqr_svg?bank_id=" + bId + "&account_no=" + aNo +
                                "&amount=" + std::to_string(amtInt) + "&order_code=" + oCd;
                }

                sendJson(res, {
                    {"success", true},
                    {"message", "Thanh toán hóa đơn thành công!"},
                    {"order", completedOrder},
                    {"items", items},
                    {"store", store},
                    {"vietqr_url", vietQrUrl},
                    {"vietqr_payload", vietQrPayload}
                });
                return;
            }

            // Confirm Online / Takeaway Order Delivered
            if (action == "online_order_delivered") {
                int64_t orderId = 0;
                try { orderId = std::stoll(BodyParser::getParam(req, body, "order_id", "0")); } catch (...) {}
                ensureOrderJukeboxQrToken(db, orderId);
                auto order = db.queryRow("SELECT * FROM orders WHERE id = :id", {{":id", orderId}});
                if (order.is_null()) {
                    sendError(res, "Hóa đơn không tồn tại!", 404);
                    return;
                }

                std::string nowStr = getCurrentTimestamp();
                auto userOpt = AuthService::instance().authenticate(req);
                int64_t uId = userOpt ? userOpt->id : 1;
                std::string uName = userOpt ? userOpt->fullname : "Nhân viên";
                std::string uRole = userOpt ? userOpt->role : "cashier";

                db.beginTransaction();
                db.execute("UPDATE orders SET kitchen_status = 'served', served_at = COALESCE(served_at, :sat) WHERE id = :id",
                           {{":sat", nowStr}, {":id", orderId}});
                syncOrderStatus(db, orderId);

                db.execute(R"(
                    INSERT INTO kitchen_service_logs (
                        order_id, order_code, table_code, action, action_label, user_id, user_name, user_role, duration_seconds, note, created_at
                    ) VALUES (
                        :oid, :code, :tcode, 'online_delivered', 'Bàn giao đơn online/mang về', :uid, :uname, :urole, 0, 'Đã bàn giao thực tế cho khách', :cat
                    )
                )", {
                    {":oid", orderId},
                    {":code", getString(order, "order_code", "")},
                    {":tcode", getString(order, "table_code", "MV")},
                    {":uid", uId},
                    {":uname", uName},
                    {":urole", uRole},
                    {":cat", nowStr}
                });
                db.commit();

                sendJson(res, {{"success", true}, {"message", "Đã xác nhận bàn giao đơn cho khách!"}});
                return;
            }

            // Khách báo đã chuyển khoản VietQR (chuyển sang chờ đối soát, KHÔNG tự động paid)
            if (action == "customer_mark_transfer") {
                std::string clientIpT = req.remote_addr.empty() ? "127.0.0.1" : req.remote_addr;
                int retryT = 0;
                if (!SaleApp::Security::RateLimiter::instance().allow("qr_transfer", clientIpT, 5, 300, retryT)) {
                    sendJson(res, {{"success", false}, {"code", "QR_RATE_LIMITED"}, {"message", "Thao tác báo chuyển khoản quá nhanh!"}}, 429);
                    return;
                }
                std::string oCode = BodyParser::getParam(req, body, "order_code", "");
                std::string accTok = BodyParser::getParam(req, body, "access_token", "");
                auto ord = db.queryRow("SELECT * FROM orders WHERE order_code = :oc LIMIT 1", {{":oc", oCode}});
                if (ord.is_null()) {
                    sendError(res, "Không tìm thấy đơn hàng!", 404);
                    return;
                }
                std::string dbTok = getString(ord, "access_token", "");
                if (!dbTok.empty() && accTok != dbTok && !authUserOpt.has_value()) {
                    sendErrorCode(res, "ORDER_ACCESS_DENIED", "Thiếu hoặc sai mã truy cập đơn hàng!", json::object(), 403);
                    return;
                }
                if (getString(ord, "payment_status", "unpaid") != "paid") {
                    db.execute("UPDATE orders SET payment_status = 'verifying', payment_method = 'banking' WHERE id = :id", {{":id", getInt(ord, "id", 0)}});
                    createOrderAlert(db, getInt(ord, "id", 0), oCode, getInt(ord, "table_id", 0), getString(ord, "table_code", ""),
                        "payment_verifying", "Khách báo đã CK " + oCode,
                        "Khách báo đã chuyển khoản " + std::to_string(static_cast<int64_t>(getDouble(ord, "total_amount", 0.0))) + "đ cho đơn " + oCode + ". Vui lòng kiểm tra số dư và xác nhận!",
                        "cashier");
                }
                sendJson(res, {{"success", true}, {"payment_status", "verifying"}, {"message", "Đã gửi thông báo chờ Thu ngân đối soát chuyển khoản!"}});
                return;
            }

            // Thu ngân xác nhận thanh toán thủ công (Tiền mặt / CK / Duyệt Ship COD)
            if (action == "confirm_payment") {
                int64_t orderId = 0;
                try { orderId = std::stoll(BodyParser::getParam(req, body, "order_id", "0")); } catch (...) {}
                auto ord = db.queryRow("SELECT * FROM orders WHERE id = :id LIMIT 1", {{":id", orderId}});
                if (ord.is_null()) {
                    sendError(res, "Không tìm thấy đơn hàng!", 404);
                    return;
                }
                auto userOpt = AuthService::instance().authenticate(req);
                std::string uName = userOpt ? userOpt->fullname : "Thu ngân";
                std::string mode = BodyParser::getParam(req, body, "mode", "paid"); // paid | cod_approved
                std::string method = BodyParser::getParam(req, body, "payment_method", "banking");
                std::string bankRef = BodyParser::getParam(req, body, "bank_ref", "");
                bool pushToKitchen = (BodyParser::getParam(req, body, "push_to_kitchen", "0") == "1" || (body.contains("push_to_kitchen") && body["push_to_kitchen"].is_boolean() && body["push_to_kitchen"].get<bool>()));
                std::string nowStr = getCurrentTimestamp();
                double totAmt = getDouble(ord, "total_amount", 0.0);

                db.beginTransaction();
                if (mode == "cod_approved") {
                    db.execute("UPDATE orders SET payment_status = 'cod_approved', payment_method = 'cod', payment_verified_by = :vby WHERE id = :id",
                        {{":vby", uName}, {":id", orderId}});
                } else {
                    db.execute(R"(
                        UPDATE orders SET
                            payment_status = 'paid', payment_method = :pm, paid_amount = :tot,
                            settlement_status = 'settled', payment_verified_by = :vby,
                            bank_ref = :bref, paid_at = COALESCE(paid_at, :pat)
                        WHERE id = :id
                    )", {
                        {":pm", method}, {":tot", totAmt}, {":vby", uName}, {":bref", bankRef}, {":pat", nowStr}, {":id", orderId}
                    });
                    db.execute(R"(
                        INSERT INTO payment_transactions (order_id, order_code, tx_type, method, amount, bank_ref, verified_by, note, created_at)
                        VALUES (:oid, :oc, 'pay', :pm, :amt, :bref, :vby, 'Thu ngân xác nhận thanh toán đơn QR/Online', :cat)
                    )", {
                        {":oid", orderId}, {":oc", getString(ord, "order_code", "")}, {":pm", method},
                        {":amt", totAmt}, {":bref", bankRef}, {":vby", uName}, {":cat", nowStr}
                    });
                }
                bool kdsEnabled = LicenseService::instance().isModuleEnabled("kitchen_kds");
                if (!kdsEnabled && mode != "cod_approved") {
                    syncOrderStatus(db, orderId);
                } else if (pushToKitchen) {
                    db.execute("UPDATE orders SET kitchen_status = 'pending' WHERE id = :id AND COALESCE(kitchen_status, 'pending') IN ('awaiting_payment', 'awaiting_waiter', 'awaiting_kitchen_push')",
                        {{":id", orderId}});
                }
                db.execute("UPDATE order_alerts SET is_ack = 1, ack_by = :by, ack_at = :at WHERE order_id = :oid AND alert_type IN ('qr_payment_pending', 'payment_verifying')",
                    {{":by", uName}, {":at", nowStr}, {":oid", orderId}});
                db.commit();
                CyberNexus::PluginManager::instance().dispatchEvent("ORDER_PAID", {
                    {"order_id", orderId},
                    {"client_ip", getString(body, "client_ip", req.remote_addr)}
                });

                sendJson(res, {
                    {"success", true},
                    {"message", mode == "cod_approved" ? "Đã duyệt Ship COD!" : (!kdsEnabled ? "Đã xác nhận nhận tiền & Hoàn tất đơn hàng!" : (pushToKitchen ? "Đã xác nhận nhận tiền & Chuyển Bếp!" : "Đã xác nhận nhận tiền! Nút Chuyển Bếp đã mở khóa."))}
                });
                return;
            }

            // Cổng kiểm soát Chuyển Bếp (Gatekeeper: chỉ mở khi đã TT hoặc duyệt COD hoặc Tại bàn)
            if (action == "send_to_kitchen" || action == "waiter_confirm_customer_order") {
                int64_t orderId = 0, tableId = 0;
                try { orderId = std::stoll(BodyParser::getParam(req, body, "order_id", "0")); } catch (...) {}
                try { tableId = std::stoll(BodyParser::getParam(req, body, "table_id", "0")); } catch (...) {}
                if (orderId <= 0 && tableId > 0) {
                    auto tbl = db.queryRow("SELECT active_order_id FROM tables_areas WHERE id = :id", {{":id", tableId}});
                    if (!tbl.is_null()) orderId = getInt(tbl, "active_order_id", 0);
                }
                auto ord = db.queryRow("SELECT * FROM orders WHERE id = :id AND status = 'pending'", {{":id", orderId}});
                if (ord.is_null()) {
                    sendError(res, "Không tìm thấy đơn hàng chờ duyệt!", 404);
                    return;
                }
                std::string oType = getString(ord, "order_type", "pos");
                std::string pStatus = getString(ord, "payment_status", "unpaid");
                bool isDineIn = (oType == "dine_in" || (getInt(ord, "table_id", 0) > 0 && oType != "takeaway" && getString(ord, "table_code", "").rfind("MV", 0) != 0));
                if (!isDineIn && pStatus != "paid" && pStatus != "cod_approved") {
                    sendJson(res, {{"success", false}, {"payment_required", true}, {"message", "Đơn Mang Về / Online chưa xác nhận thanh toán! Vui lòng xác nhận tiền vào hoặc duyệt COD trước khi Chuyển Bếp."}}, 400);
                    return;
                }
                auto userOpt = AuthService::instance().authenticate(req);
                std::string uName = userOpt ? userOpt->fullname : "Nhân viên";
                std::string nowStr = getCurrentTimestamp();
                db.beginTransaction();
                db.execute("UPDATE orders SET kitchen_status = 'pending', kitchen_sent_at = COALESCE(NULLIF(kitchen_sent_at, ''), :ksent) WHERE id = :id", {{":ksent", nowStr}, {":id", orderId}});
                db.execute("UPDATE order_alerts SET is_ack = 1, ack_by = :by, ack_at = :at WHERE order_id = :oid AND alert_type = 'qr_table_pending'",
                    {{":by", uName}, {":at", nowStr}, {":oid", orderId}});
                db.commit();
                CyberNexus::PluginManager::instance().dispatchEvent("ORDER_PAID", {
                    {"order_id", orderId},
                    {"client_ip", getString(body, "client_ip", req.remote_addr)}
                });
                sendJson(res, {{"success", true}, {"message", "Đã duyệt đơn và chuyển xuống Bếp thành công!"}});
                return;
            }

            // Phục vụ / Thu ngân bấm "Hối" khi đơn chờ Bếp quá lâu (>= 10 phút)
            if (action == "rush_kitchen") {
                int64_t orderId = 0, tableId = 0;
                try { orderId = std::stoll(BodyParser::getParam(req, body, "order_id", "0")); } catch (...) {}
                try { tableId = std::stoll(BodyParser::getParam(req, body, "table_id", "0")); } catch (...) {}
                if (orderId <= 0 && tableId > 0) {
                    auto tbl = db.queryRow("SELECT active_order_id FROM tables_areas WHERE id = :id", {{":id", tableId}});
                    if (!tbl.is_null()) orderId = getInt(tbl, "active_order_id", 0);
                }
                auto ord = db.queryRow("SELECT * FROM orders WHERE id = :id AND status = 'pending'", {{":id", orderId}});
                if (ord.is_null()) {
                    sendError(res, "Không tìm thấy đơn hàng đang chờ Bếp!", 404);
                    return;
                }
                auto userOpt = AuthService::instance().authenticate(req);
                std::string uName = userOpt ? userOpt->fullname : "Nhân viên";
                std::string nowStr = getCurrentTimestamp();
                int nextRush = static_cast<int>(getInt(ord, "rush_count", 0)) + 1;

                ActiveSlaConfig slaCfg = getActiveSlaConfig(db);
                int kPenalty = std::abs(slaCfg.settings.value("kpi_kitchen_rush_penalty", 5));
                int64_t kUid = getInt(ord, "kitchen_user_id", 0);
                std::string kUname = getString(ord, "kitchen_user_name", "Tổ Pha Chế & Bếp");
                if (kUname.empty()) kUname = "Tổ Pha Chế & Bếp";

                db.beginTransaction();
                db.execute(
                    "UPDATE orders SET rush_count = :rc, last_rushed_at = :at, last_rushed_by = :by WHERE id = :id",
                    {{":rc", nextRush}, {":at", nowStr}, {":by", uName}, {":id", orderId}}
                );
                if (kPenalty > 0) {
                    recordKpiEvent(db, kUid, kUname, "kitchen", orderId, getString(ord, "order_code", ""), getString(ord, "table_code", ""),
                        "kitchen_rushed", -kPenalty, uName + " hối Bếp lần " + std::to_string(nextRush) + " (quá SLA " + std::to_string(slaCfg.kitchenSla) + "p)");
                }
                ensureNotifI18nSchema(db);
                std::string tCodeRush = getString(ord, "table_code", "");
                json rushParams = {{"table", tCodeRush}, {"user", uName}, {"rush_count", nextRush}};
                db.execute(
                    "INSERT INTO order_alerts (order_id, order_code, table_id, table_code, alert_type, title, message, title_key, msg_key, msg_params_json, target_role, created_at) "
                    "VALUES (:oid, :ocode, :tid, :tcode, 'kitchen_rush', :title, :msg, 'notif.kitchen_rush_title', 'notif.kitchen_rush_msg', :mp, 'kitchen', :at)",
                    {
                        {":oid", orderId},
                        {":ocode", getString(ord, "order_code", "")},
                        {":tid", getInt(ord, "table_id", 0)},
                        {":tcode", tCodeRush},
                        {":title", "🔥 HỐI MÓN BÀN " + tCodeRush},
                        {":msg", uName + " hối Bếp lần " + std::to_string(nextRush) + " (khách đợi lâu)"},
                        {":mp", rushParams.dump()},
                        {":at", nowStr}
                    }
                );
                db.commit();
                sendJson(res, {
                    {"success", true},
                    {"code", "KITCHEN_RUSH_SENT"},
                    {"params", rushParams},
                    {"rush_count", nextRush},
                    {"last_rushed_at", nowStr},
                    {"last_rushed_by", uName},
                    {"message", "Đã gửi lệnh HỐI xuống Bếp!"}
                });
                return;
            }

            // Khách hàng đánh giá Sao sau khi hoàn thành đơn
            if (action == "submit_review") {
                ensureOrderWorkflowSchema(db);
                std::string clientIp = req.get_header_value("X-Forwarded-For");
                if (clientIp.empty()) clientIp = req.remote_addr;
                if (clientIp.empty()) clientIp = "127.0.0.1";
                int retryRev = 0;
                if (!SaleApp::Security::RateLimiter::instance().allow("qr_review", clientIp, 5, 300, retryRev)) {
                    sendJson(res, {{"success", false}, {"code", "QR_RATE_LIMITED"}, {"retry_after", retryRev}, {"message", "Gửi đánh giá quá nhanh!"}}, 429);
                    return;
                }
                std::string orderCode = BodyParser::getParam(req, body, "order_code", BodyParser::getParam(req, body, "token", ""));
                std::string accessTok = BodyParser::getParam(req, body, "access_token", "");
                int64_t orderId = 0;
                try { orderId = std::stoll(BodyParser::getParam(req, body, "order_id", "0")); } catch (...) {}
                int rating = 0;
                try { rating = std::stoi(BodyParser::getParam(req, body, "rating", "0")); } catch (...) {}
                std::string comment = BodyParser::getParam(req, body, "comment", "");
                if (rating < 1 || rating > 5) {
                    sendError(res, "Vui lòng chọn số sao từ 1 đến 5!", 400);
                    return;
                }
                auto ord = (orderId > 0)
                    ? db.queryRow("SELECT * FROM orders WHERE id = :id LIMIT 1", {{":id", orderId}})
                    : db.queryRow("SELECT * FROM orders WHERE order_code = :c LIMIT 1", {{":c", orderCode}});
                if (ord.is_null()) {
                    sendError(res, "Không tìm thấy đơn hàng!", 404);
                    return;
                }
                std::string dbAccess = ord.contains("access_token") && ord["access_token"].is_string() ? ord["access_token"].get<std::string>() : "";
                if (!dbAccess.empty() && accessTok != dbAccess && !AuthService::instance().authenticate(req).has_value()) {
                    sendErrorCode(res, "ORDER_ACCESS_DENIED", "Thiếu hoặc sai mã truy cập đơn hàng!", json::object(), 403);
                    return;
                }
                orderId = getInt(ord, "id", 0);
                orderCode = getString(ord, "order_code", "");
                std::string tCode = getString(ord, "table_code", "");
                auto existingRev = db.queryRow("SELECT id FROM order_reviews WHERE order_id = :oid", {{":oid", orderId}});
                if (!existingRev.is_null()) {
                    sendError(res, "Đơn hàng này đã được đánh giá trước đó!", 400);
                    return;
                }

                ActiveSlaConfig slaCfg = getActiveSlaConfig(db);
                std::string starCol = "kpi_star_" + std::to_string(rating) + "_pts";
                int starPts = slaCfg.settings.value(starCol, rating == 5 ? 5 : (rating == 4 ? 2 : (rating == 3 ? 0 : (rating == 2 ? -3 : -5))));
                std::string nowStr = getCurrentTimestamp();

                db.beginTransaction();
                db.execute("INSERT INTO order_reviews (order_id, order_code, table_code, rating, comment, created_at) VALUES (:oid, :ocode, :tcode, :rat, :cmt, :cat)", {
                    {":oid", orderId}, {":ocode", orderCode}, {":tcode", tCode}, {":rat", rating}, {":cmt", comment}, {":cat", nowStr}
                });
                db.execute("UPDATE orders SET customer_rating = :rat, customer_review_note = :cmt, customer_reviewed_at = :cat WHERE id = :id", {
                    {":rat", rating}, {":cmt", comment}, {":cat", nowStr}, {":id", orderId}
                });
                if (starPts != 0) {
                    int64_t wUid = getInt(ord, "served_user_id", 0);
                    std::string wUname = getString(ord, "served_user_name", "");
                    if (wUid <= 0) {
                        wUid = getInt(ord, "user_id", 0);
                        wUname = getString(ord, "user_name", "Phục vụ");
                    }
                    recordKpiEvent(db, wUid, wUname, "waiter", orderId, orderCode, tCode, "customer_rating", starPts,
                        "Khách đánh giá " + std::to_string(rating) + "⭐" + (comment.empty() ? "" : (": " + comment)));
                    int64_t kUid = getInt(ord, "kitchen_user_id", 0);
                    std::string kUname = getString(ord, "kitchen_user_name", "");
                    if (kUid > 0 && kUid != wUid) {
                        recordKpiEvent(db, kUid, kUname, "kitchen", orderId, orderCode, tCode, "customer_rating", starPts,
                            "Khách đánh giá " + std::to_string(rating) + "⭐" + (comment.empty() ? "" : (": " + comment)));
                    }
                }
                db.commit();
                sendJson(res, {
                    {"success", true},
                    {"rating", rating},
                    {"points_delta", starPts},
                    {"message", "Cảm ơn quý khách đã đánh giá!"}
                });
                return;
            }

            // Cập nhật ghi chú món (đồng bộ với order.html)
            if (action == "update_item_note") {
                int64_t itemId = 0;
                try { itemId = std::stoll(BodyParser::getParam(req, body, "item_id", "0")); } catch (...) {}
                std::string itemNote = BodyParser::getParam(req, body, "note", "");
                if (itemId <= 0) {
                    sendError(res, "Thiếu item_id!", 400);
                    return;
                }
                db.execute("UPDATE order_items SET note = :n WHERE id = :id", {{":n", itemNote}, {":id", itemId}});
                sendJson(res, {{"success", true}, {"message", "Đã cập nhật ghi chú món gửi Bếp!"}});
                return;
            }

            // Phục vụ / Thu ngân gửi yêu cầu Hủy 1 món xuống Bếp duyệt (KHÔNG nhét vào note)
            if (action == "request_cancel_item") {
                int64_t itemId = 0;
                try { itemId = std::stoll(BodyParser::getParam(req, body, "item_id", "0")); } catch (...) {}
                std::string reason = BodyParser::getParam(req, body, "reason", "Khách xin hủy");
                if (itemId <= 0) {
                    sendError(res, "Thiếu item_id!", 400);
                    return;
                }
                auto it = db.queryRow("SELECT oi.*, o.order_code, o.table_id, o.table_code, o.kitchen_status FROM order_items oi JOIN orders o ON o.id = oi.order_id WHERE oi.id = :id", {{":id", itemId}});
                if (it.is_null()) {
                    sendError(res, "Không tìm thấy món trên hóa đơn!", 404);
                    return;
                }
                auto userOpt = AuthService::instance().authenticate(req);
                std::string uName = userOpt ? userOpt->fullname : "Phục vụ";
                std::string nowStr = getCurrentTimestamp();
                int64_t ordId = getInt(it, "order_id", 0);
                std::string pName = getString(it, "product_name", "Món");
                std::string tCode = getString(it, "table_code", "");
                std::string oCode = getString(it, "order_code", "");

                db.beginTransaction();
                db.execute(R"(
                    UPDATE order_items SET
                        cancel_status = 'pending_kitchen',
                        cancel_reason = :rsn,
                        cancel_requested_by = :by,
                        cancel_requested_at = :at
                    WHERE id = :id
                )", {{":rsn", reason}, {":by", uName}, {":at", nowStr}, {":id", itemId}});
                createOrderAlert(db, ordId, oCode, getInt(it, "table_id", 0), tCode,
                    "item_cancel_requested", "Xin hủy món: " + pName + " (" + tCode + ")",
                    uName + " gửi yêu cầu hủy \"" + pName + "\" (" + reason + "). Chờ Bếp xác nhận.", "all");
                db.commit();
                sendJson(res, {{"success", true}, {"message", "Đã gửi yêu cầu xin hủy \"" + pName + "\" đến Bếp & Thu ngân!"}});
                return;
            }

            // Bếp duyệt hoặc từ chối hủy 1 món (tự động tính hoàn tiền nếu đơn đã thanh toán!)
            if (action == "kitchen_cancel_item" || action == "kitchen_reject_cancel_item" || action == "kitchen_resolve_cancel_item") {
                int64_t itemId = 0;
                try { itemId = std::stoll(BodyParser::getParam(req, body, "item_id", "0")); } catch (...) {}
                std::string decision = (action == "kitchen_reject_cancel_item") ? "reject" : BodyParser::getParam(req, body, "decision", "approve");
                std::string reason = BodyParser::getParam(req, body, "reason", decision == "approve" ? "Bếp đồng ý hủy" : "Bếp đã làm xong / đang chế biến");
                if (itemId <= 0) {
                    sendError(res, "Thiếu item_id!", 400);
                    return;
                }
                auto it = db.queryRow("SELECT oi.*, o.order_code, o.table_id, o.table_code, o.paid_amount, o.payment_status FROM order_items oi JOIN orders o ON o.id = oi.order_id WHERE oi.id = :id", {{":id", itemId}});
                if (it.is_null()) {
                    sendError(res, "Không tìm thấy món!", 404);
                    return;
                }
                auto userOpt = AuthService::instance().authenticate(req);
                int64_t uId = userOpt ? userOpt->id : 1;
                std::string uName = userOpt ? userOpt->fullname : "Bếp";
                std::string uRole = userOpt ? userOpt->role : "kitchen";
                std::string nowStr = getCurrentTimestamp();
                int64_t ordId = getInt(it, "order_id", 0);
                int64_t tId = getInt(it, "table_id", 0);
                std::string tCode = getString(it, "table_code", "");
                std::string oCode = getString(it, "order_code", "");
                std::string pName = getString(it, "product_name", "Món");
                double lineSub = getDouble(it, "subtotal", 0.0);

                db.beginTransaction();
                if (decision == "approve") {
                    db.execute(R"(
                        UPDATE order_items SET
                            cancel_status = 'approved',
                            cancel_reason = :rsn,
                            cancel_resolved_by = :by,
                            cancel_resolved_at = :at
                        WHERE id = :id
                    )", {{":rsn", reason}, {":by", uName}, {":at", nowStr}, {":id", itemId}});

                    restoreInventoryForItem(db, ordId, itemId, reason);
                    json recalc = recalculateOrderTotalsAndSettlement(db, ordId);
                    int64_t activeLeft = recalc.value("active_items", int64_t(0));
                    std::string settleSt = recalc.value("settlement_status", "settled");
                    double paidAmt = recalc.value("paid_amount", 0.0);
                    double newTot = recalc.value("total_amount", 0.0);

                    if (activeLeft <= 0) {
                        db.execute("UPDATE orders SET status = 'cancelled' WHERE id = :id", {{":id", ordId}});
                        if (tId > 0 && settleSt != "refund_due") {
                            db.execute("UPDATE tables_areas SET status = 'free', active_order_id = NULL WHERE id = :id", {{":id", tId}});
                        }
                    }

                    std::string alertMsg = "Bếp ĐỒNG Ý hủy \"" + pName + "\" bàn " + tCode + ".";
                    if (settleSt == "refund_due") {
                        double refAmt = paidAmt - newTot;
                        alertMsg += " Đơn đã thanh toán trước -> CẦN HOÀN LẠI KHÁCH " + std::to_string(static_cast<int64_t>(refAmt)) + "đ!";
                    }
                    createOrderAlert(db, ordId, oCode, tId, tCode, (settleSt == "refund_due" ? "refund_due" : "item_cancel_approved"),
                        "Bếp duyệt hủy " + pName + " (" + tCode + ")", alertMsg, "all");

                    db.execute(R"(
                        INSERT INTO audit_logs (action_code, action_label, severity, order_id, order_code, table_code, amount_impact, reason, user_id, user_name, user_role, details, created_at)
                        VALUES ('VOID_ITEM_APPROVED', :lbl, 'WARN', :oid, :oc, :tc, :amt, :rsn, :uid, :un, :ur, :dtl, :cat)
                    )", {
                        {":lbl", "Bếp duyệt hủy món " + pName + " (" + tCode + ")"},
                        {":oid", ordId}, {":oc", oCode}, {":tc", tCode}, {":amt", lineSub}, {":rsn", reason},
                        {":uid", uId}, {":un", uName}, {":ur", uRole}, {":dtl", alertMsg}, {":cat", nowStr}
                    });
                } else {
                    db.execute(R"(
                        UPDATE order_items SET
                            cancel_status = 'rejected',
                            cancel_reason = :rsn,
                            cancel_resolved_by = :by,
                            cancel_resolved_at = :at
                        WHERE id = :id
                    )", {{":rsn", reason}, {":by", uName}, {":at", nowStr}, {":id", itemId}});

                    createOrderAlert(db, ordId, oCode, tId, tCode, "item_cancel_rejected",
                        "Bếp TỪ CHỐI hủy " + pName + " (" + tCode + ")",
                        "Bếp không thể hủy \"" + pName + "\" (" + reason + "). Món vẫn giữ trên hóa đơn.", "all");
                }
                db.execute("UPDATE order_alerts SET is_ack = 1, ack_by = :by, ack_at = :at WHERE order_id = :oid AND alert_type = 'item_cancel_requested'",
                    {{":by", uName}, {":at", nowStr}, {":oid", ordId}});
                db.commit();

                sendJson(res, {{"success", true}, {"message", decision == "approve" ? "Đã đồng ý hủy món & cập nhật hóa đơn!" : "Đã từ chối hủy món & báo lại Phục vụ/Thu ngân!"}});
                return;
            }

            // Bếp báo Hết món (khóa thực đơn tùy chọn + trừ tiền + cảnh báo hoàn tiền nếu đã TT)
            if (action == "kitchen_out_of_stock") {
                int64_t itemId = 0;
                try { itemId = std::stoll(BodyParser::getParam(req, body, "item_id", "0")); } catch (...) {}
                bool lockProduct = (BodyParser::getParam(req, body, "lock_product", "1") != "0");
                if (body.contains("lock_product") && body["lock_product"].is_boolean()) lockProduct = body["lock_product"].get<bool>();
                std::string reason = BodyParser::getParam(req, body, "reason", "Bếp báo hết nguyên liệu");

                auto it = db.queryRow("SELECT oi.*, o.order_code, o.table_id, o.table_code FROM order_items oi JOIN orders o ON o.id = oi.order_id WHERE oi.id = :id", {{":id", itemId}});
                if (it.is_null()) {
                    sendError(res, "Không tìm thấy món!", 404);
                    return;
                }
                auto userOpt = AuthService::instance().authenticate(req);
                int64_t uId = userOpt ? userOpt->id : 1;
                std::string uName = userOpt ? userOpt->fullname : "Bếp";
                std::string uRole = userOpt ? userOpt->role : "kitchen";
                std::string nowStr = getCurrentTimestamp();
                int64_t ordId = getInt(it, "order_id", 0);
                int64_t prodId = getInt(it, "product_id", 0);
                int64_t tId = getInt(it, "table_id", 0);
                std::string tCode = getString(it, "table_code", "");
                std::string oCode = getString(it, "order_code", "");
                std::string pName = getString(it, "product_name", "Món");

                db.beginTransaction();
                db.execute("UPDATE order_items SET cancel_status = 'out_of_stock', cancel_reason = :rsn, cancel_resolved_by = :by, cancel_resolved_at = :at WHERE id = :id",
                    {{":rsn", reason}, {":by", uName}, {":at", nowStr}, {":id", itemId}});
                if (lockProduct && prodId > 0) {
                    db.execute("UPDATE products SET status = 'out_of_stock' WHERE id = :pid", {{":pid", prodId}});
                }
                json recalc = recalculateOrderTotalsAndSettlement(db, ordId);
                std::string settleSt = recalc.value("settlement_status", "settled");
                double refAmt = std::max(0.0, recalc.value("paid_amount", 0.0) - recalc.value("total_amount", 0.0));
                if (recalc.value("active_items", int64_t(0)) <= 0) {
                    db.execute("UPDATE orders SET status = 'cancelled' WHERE id = :id", {{":id", ordId}});
                }

                std::string msg = "Bếp báo HẾT \"" + pName + "\" bàn " + tCode + " (" + reason + "). Mời khách đổi món.";
                if (settleSt == "refund_due") {
                    msg += " Đơn đã TT -> Cần hoàn lại " + std::to_string(static_cast<int64_t>(refAmt)) + "đ!";
                }
                createOrderAlert(db, ordId, oCode, tId, tCode, (settleSt == "refund_due" ? "refund_due" : "out_of_stock"),
                    "Bếp báo HẾT món: " + pName + " (" + tCode + ")", msg, "all");
                db.execute(R"(
                    INSERT INTO audit_logs (action_code, action_label, severity, order_id, order_code, table_code, amount_impact, reason, user_id, user_name, user_role, details, created_at)
                    VALUES ('KITCHEN_OUT_OF_STOCK', :lbl, 'WARN', :oid, :oc, :tc, :amt, :rsn, :uid, :un, :ur, :dtl, :cat)
                )", {
                    {":lbl", "Bếp báo hết món " + pName + " (" + tCode + ")"},
                    {":oid", ordId}, {":oc", oCode}, {":tc", tCode}, {":amt", getDouble(it, "subtotal", 0.0)}, {":rsn", reason},
                    {":uid", uId}, {":un", uName}, {":ur", uRole}, {":dtl", msg}, {":cat", nowStr}
                });
                db.commit();

                sendJson(res, {{"success", true}, {"message", msg}, {"settlement", recalc}});
                return;
            }

            // KDS-ITEM-01: Cập nhật trạng thái riêng từng món (preparing | ready | served) & tự tổng hợp trạng thái đơn
            if (action == "update_item_status") {
                try { db.execute("ALTER TABLE order_items ADD COLUMN item_status TEXT DEFAULT ''"); } catch (...) {}
                int64_t itemId = 0;
                try { itemId = std::stoll(BodyParser::getParam(req, body, "item_id", "0")); } catch (...) {}
                std::string nextSt = BodyParser::getParam(req, body, "item_status", "ready");
                if (nextSt != "pending" && nextSt != "preparing" && nextSt != "ready" && nextSt != "served") {
                    sendError(res, "Trạng thái món không hợp lệ!", 400);
                    return;
                }
                auto itRow = db.queryRow("SELECT oi.*, o.order_code, o.table_id, o.table_code, o.kitchen_status FROM order_items oi JOIN orders o ON o.id = oi.order_id WHERE oi.id = :id", {{":id", itemId}});
                if (itRow.is_null()) {
                    sendError(res, "Không tìm thấy món!", 404);
                    return;
                }
                int64_t ordId = getInt(itRow, "order_id", 0);
                std::string oCode = getString(itRow, "order_code", "");
                std::string tCode = getString(itRow, "table_code", "");
                std::string pName = getString(itRow, "product_name", "Món");
                std::string nowStr = getCurrentTimestamp();

                db.beginTransaction();
                db.execute("UPDATE order_items SET item_status = :st WHERE id = :id", {{":st", nextSt}, {":id", itemId}});
                json allIts = db.query("SELECT COALESCE(NULLIF(item_status, ''), :oks) as st FROM order_items WHERE order_id = :oid AND COALESCE(cancel_status, 'none') NOT IN ('approved', 'out_of_stock')",
                    {{":oks", getString(itRow, "kitchen_status", "pending")}, {":oid", ordId}});
                bool allServed = !allIts.empty();
                bool allReadyOrServed = !allIts.empty();
                bool anyReady = false;
                bool anyActiveWork = false;
                for (const auto& r : allIts) {
                    std::string s = getString(r, "st", "pending");
                    if (s != "served") allServed = false;
                    if (s != "ready" && s != "served") allReadyOrServed = false;
                    if (s == "ready") anyReady = true;
                    if (s == "preparing" || s == "ready" || s == "served") anyActiveWork = true;
                }
                std::string nextOrdKs = getString(itRow, "kitchen_status", "pending");
                if (allServed) {
                    nextOrdKs = "served";
                    db.execute("UPDATE orders SET kitchen_status = 'served', kitchen_ready_at = COALESCE(kitchen_ready_at, :now), served_at = COALESCE(served_at, :now) WHERE id = :id AND status != 'cancelled'",
                        {{":now", nowStr}, {":id", ordId}});
                    syncOrderStatus(db, ordId);
                } else if (allReadyOrServed && anyReady) {
                    nextOrdKs = "ready";
                    db.execute("UPDATE orders SET kitchen_status = 'ready', kitchen_ready_at = COALESCE(kitchen_ready_at, :now) WHERE id = :id AND status != 'cancelled'",
                        {{":now", nowStr}, {":id", ordId}});
                } else if (anyActiveWork && nextOrdKs == "pending") {
                    nextOrdKs = "preparing";
                    db.execute("UPDATE orders SET kitchen_status = 'preparing' WHERE id = :id AND status != 'cancelled'", {{":id", ordId}});
                }
                if (nextSt == "ready") {
                    ensureNotifI18nSchema(db);
                    db.execute(R"(
                        INSERT INTO app_notifications (type, order_id, table_code, title, message, is_read_cashier, is_read_waiter, created_at)
                        VALUES ('kitchen_ready', :oid, :tc, :ttl, :msg, 0, 0, :cat)
                    )", {
                        {":oid", ordId},
                        {":tc", tCode},
                        {":ttl", "🍽️ Bàn " + tCode + " có món đã xong"},
                        {":msg", "Bàn " + tCode + " (" + oCode + "): \"" + pName + "\" đã xong, mời phục vụ mang ra!"},
                        {":cat", nowStr}
                    });
                }
                if (nextSt == "preparing" || nextSt == "ready" || nextSt == "served") {
                    // UPG-INV-02: Trừ kho ngay tại công đoạn Bếp nhận làm / hoàn thành món
                    deductInventoryForOrder(db, ordId);
                }
                db.commit();
                sendJson(res, {{"success", true}, {"item_id", itemId}, {"item_status", nextSt}, {"order_kitchen_status", nextOrdKs}});
                return;
            }

            // Bếp gửi yêu cầu Hủy Cả Đơn lên Thu ngân (không tự xóa thẳng hóa đơn)
            if (action == "kitchen_request_cancel_order") {
                int64_t orderId = 0;
                try { orderId = std::stoll(BodyParser::getParam(req, body, "order_id", "0")); } catch (...) {}
                std::string reason = BodyParser::getParam(req, body, "reason", "");
                if (orderId <= 0 || reason.empty()) {
                    sendJson(res, {{"success", false}, {"message", "Vui lòng chọn hoặc nhập lý do yêu cầu hủy đơn!"}}, 400);
                    return;
                }
                auto ord = db.queryRow("SELECT * FROM orders WHERE id = :id", {{":id", orderId}});
                if (ord.is_null()) {
                    sendError(res, "Không tìm thấy hóa đơn!", 404);
                    return;
                }
                auto userOpt = AuthService::instance().authenticate(req);
                std::string uName = userOpt ? userOpt->fullname : "Bếp";
                std::string nowStr = getCurrentTimestamp();
                std::string oCode = getString(ord, "order_code", "");
                std::string tCode = getString(ord, "table_code", "");

                db.beginTransaction();
                db.execute(R"(
                    UPDATE orders SET
                        kitchen_status = 'cancel_requested',
                        cancel_request_reason = :rsn,
                        cancel_requested_by = :by,
                        cancel_requested_at = :at
                    WHERE id = :id
                )", {{":rsn", reason}, {":by", uName}, {":at", nowStr}, {":id", orderId}});
                createOrderAlert(db, orderId, oCode, getInt(ord, "table_id", 0), tCode, "order_cancel_requested",
                    "Bếp yêu cầu HỦY ĐƠN " + tCode + " (" + oCode + ")",
                    "Bếp đề nghị hủy đơn vì: " + reason + ". Thu ngân vui lòng kiểm tra & chốt hủy (hoặc hoàn tiền nếu đã thu).",
                    "all");
                db.commit();

                sendJson(res, {{"success", true}, {"message", "Đã gửi yêu cầu hủy đơn " + oCode + " lên Thu ngân & Phục vụ!"}});
                return;
            }

            // Thu ngân quyết toán chênh lệch Thu thêm (extra_due) hoặc Hoàn tiền (refund_due)
            if (action == "settle_delta") {
                int64_t orderId = 0;
                try { orderId = std::stoll(BodyParser::getParam(req, body, "order_id", "0")); } catch (...) {}
                std::string method = BodyParser::getParam(req, body, "payment_method", "cash");
                std::string noteStr = BodyParser::getParam(req, body, "note", "");
                auto ord = db.queryRow("SELECT * FROM orders WHERE id = :id", {{":id", orderId}});
                if (ord.is_null()) {
                    sendError(res, "Không tìm thấy đơn hàng!", 404);
                    return;
                }
                auto userOpt = AuthService::instance().authenticate(req);
                int64_t uId = userOpt ? userOpt->id : 1;
                std::string uName = userOpt ? userOpt->fullname : "Thu ngân";
                std::string uRole = userOpt ? userOpt->role : "cashier";
                std::string nowStr = getCurrentTimestamp();

                double totAmt = getDouble(ord, "total_amount", 0.0);
                double paidAmt = getDouble(ord, "paid_amount", 0.0);
                double diff = totAmt - paidAmt;
                std::string txType = (diff >= 0) ? "extra" : "refund";
                double absAmt = std::abs(diff);
                std::string oCode = getString(ord, "order_code", "");
                std::string tCode = getString(ord, "table_code", "");
                int64_t tId = getInt(ord, "table_id", 0);
                std::string st = getString(ord, "status", "pending");

                db.beginTransaction();
                db.execute("UPDATE orders SET paid_amount = total_amount, settlement_status = :ss WHERE id = :id",
                    {{":ss", (st == "cancelled" ? "refunded" : "settled")}, {":id", orderId}});
                if (absAmt > 0.5) {
                    db.execute(R"(
                        INSERT INTO payment_transactions (order_id, order_code, tx_type, method, amount, verified_by, note, created_at)
                        VALUES (:oid, :oc, :tt, :pm, :amt, :vby, :nt, :cat)
                    )", {
                        {":oid", orderId}, {":oc", oCode}, {":tt", txType}, {":pm", method},
                        {":amt", absAmt}, {":vby", uName},
                        {":nt", noteStr.empty() ? (txType == "refund" ? "Hoàn tiền cho khách" : "Thu thêm chênh lệch đổi/thêm món") : noteStr},
                        {":cat", nowStr}
                    });
                    db.execute(R"(
                        INSERT INTO audit_logs (action_code, action_label, severity, order_id, order_code, table_code, amount_impact, reason, user_id, user_name, user_role, details, created_at)
                        VALUES (:ac, :lbl, 'WARN', :oid, :oc, :tc, :amt, :rsn, :uid, :un, :ur, :dtl, :cat)
                    )", {
                        {":ac", txType == "refund" ? "SETTLE_REFUND" : "SETTLE_EXTRA"},
                        {":lbl", (txType == "refund" ? "Hoàn tiền khách " : "Thu thêm tiền ") + tCode},
                        {":oid", orderId}, {":oc", oCode}, {":tc", tCode}, {":amt", absAmt},
                        {":rsn", noteStr.empty() ? txType : noteStr},
                        {":uid", uId}, {":un", uName}, {":ur", uRole}, {":dtl", "Phương thức: " + method}, {":cat", nowStr}
                    });
                }
                if (st == "cancelled" && tId > 0) {
                    db.execute("UPDATE tables_areas SET status = 'free', active_order_id = NULL WHERE id = :id AND active_order_id = :oid",
                        {{":id", tId}, {":oid", orderId}});
                }
                db.execute("UPDATE order_alerts SET is_ack = 1, ack_by = :by, ack_at = :at WHERE order_id = :oid AND alert_type IN ('extra_due', 'refund_due')",
                    {{":by", uName}, {":at", nowStr}, {":oid", orderId}});
                db.commit();
                CyberNexus::PluginManager::instance().dispatchEvent("ORDER_PAID", {
                    {"order_id", orderId},
                    {"client_ip", getString(body, "client_ip", req.remote_addr)}
                });

                sendJson(res, {{"success", true}, {"message", txType == "refund" ? "Đã xác nhận hoàn tiền cho khách!" : "Đã xác nhận thu thêm tiền thành công!"}});
                return;
            }

            // Đánh dấu đã xử lý / đã báo khách thông báo biến động đơn
            if (action == "ack_alert") {
                int64_t alertId = 0;
                try { alertId = std::stoll(BodyParser::getParam(req, body, "alert_id", "0")); } catch (...) {}
                auto userOpt = AuthService::instance().authenticate(req);
                std::string uName = userOpt ? userOpt->fullname : "Nhân viên";
                if (alertId > 0) {
                    db.execute("UPDATE order_alerts SET is_ack = 1, ack_by = :by, ack_at = :at WHERE id = :id",
                        {{":by", uName}, {":at", getCurrentTimestamp()}, {":id", alertId}});
                }
                sendJson(res, {{"success", true}});
                return;
            }

            // Cancel order (Bắt buộc ghi nhận Lý do vào Nhật ký Kiểm toán audit_logs)
            if (action == "cancel_order") {
                int64_t orderId = 0;
                try { orderId = std::stoll(BodyParser::getParam(req, body, "order_id", "0")); } catch (...) {}
                std::string reason = BodyParser::getParam(req, body, "reason", "");
                if (reason.empty()) {
                    sendJson(res, {{"success", false}, {"message", "Vui lòng nhập lý do hủy hóa đơn để ghi nhận Kiểm toán!"}}, 400);
                    return;
                }

                ensureOrderJukeboxQrToken(db, orderId);
                auto order = db.queryRow("SELECT * FROM orders WHERE id = :id", {{":id", orderId}});
                if (order.is_null()) {
                    sendError(res, "Hóa đơn không tồn tại!", 404);
                    return;
                }

                auto userOpt = AuthService::instance().authenticate(req);
                int64_t uId = userOpt ? userOpt->id : 1;
                std::string uName = userOpt ? userOpt->fullname : "Thu ngân";
                std::string uRole = userOpt ? userOpt->role : "cashier";
                std::string nowStr = getCurrentTimestamp();

                std::string tCode = getString(order, "table_code", "Bàn");
                std::string oCode = getString(order, "order_code", "");
                double totAmt = getDouble(order, "total_amount", 0.0);
                std::string kStatus = getString(order, "kitchen_status", "pending");
                bool wasCooked = (kStatus == "ready" || kStatus == "served");

                db.beginTransaction();
                double paidAmt = getDouble(order, "paid_amount", 0.0);
                if (paidAmt > 0.5 && (!userOpt.has_value() || (userOpt->role != "admin" && !userOpt->is_super_admin))) {
                    std::string mgrPin = BodyParser::getParam(req, body, "manager_pin", "");
                    json mgr;
                    if (!Dot6Handlers::verifyManagerPin(db, mgrPin, mgr)) {
                        db.rollback();
                        sendErrorCode(res, "MANAGER_PIN_REQUIRED", "Hủy đơn ĐÃ THANH TOÁN yêu cầu mã PIN Chủ quán (Admin)!", json::object(), 403);
                        return;
                    }
                }
                if (paidAmt > 0.5) {
                    db.execute(R"(
                        INSERT INTO payment_transactions (order_id, order_code, tx_type, method, amount, verified_by, note, created_at)
                        VALUES (:oid, :oc, 'refund', :pm, :neg, :vb, :nt, :cat)
                    )", {
                        {":oid", orderId}, {":oc", oCode},
                        {":pm", getString(order, "payment_method", "cash")},
                        {":neg", -paidAmt}, {":vb", uName}, {":nt", "Hoàn tiền do hủy đơn đã thanh toán: " + reason},
                        {":cat", nowStr}
                    });
                }
                std::string settleUpdate = (paidAmt > 0.5) ? ", total_amount = 0, settlement_status = 'refund_due'" : "";
                db.execute("UPDATE orders SET status = 'cancelled'" + settleUpdate + ", note = COALESCE(note, '') || ' | [HỦY: ' || :rsn || ']' WHERE id = :id",
                           {{":rsn", reason}, {":id", orderId}});
                restoreInventoryForOrder(db, orderId, reason);
                if (!order["table_id"].is_null() && paidAmt <= 0.5) {
                    int64_t tid = getInt(order, "table_id", 0);
                    db.execute("UPDATE tables_areas SET status = 'free', active_order_id = NULL WHERE id = :id", {{":id", tid}});
                }
                if (paidAmt > 0.5) {
                    createOrderAlert(db, orderId, oCode, getInt(order, "table_id", 0), tCode, "refund_due",
                        "Cần hoàn tiền đơn đã hủy " + oCode,
                        "Đơn " + oCode + " (" + tCode + ") đã hủy nhưng khách đã trả " + std::to_string(static_cast<int64_t>(paidAmt)) + "đ. Vui lòng hoàn tiền cho khách!",
                        "all");
                }
                db.execute("UPDATE order_alerts SET is_ack = 1, ack_by = :by, ack_at = :at WHERE order_id = :oid AND alert_type = 'order_cancel_requested'",
                    {{":by", uName}, {":at", nowStr}, {":oid", orderId}});

                db.execute(R"(
                    INSERT INTO audit_logs (
                        action_code, action_label, severity, order_id, order_code, table_code,
                        amount_impact, reason, user_id, user_name, user_role, details, created_at
                    ) VALUES (
                        'VOID_ORDER', :albl, :sev, :oid, :ocode, :tcode,
                        :amt, :rsn, :uid, :uname, :urole, :dtl, :cat
                    )
                )", {
                    {":albl", wasCooked ? ("Hủy đơn ĐÃ CHẾ BIẾN bàn " + tCode) : ("Hủy hóa đơn bàn " + tCode)},
                    {":sev", "CRITICAL"},
                    {":oid", orderId},
                    {":ocode", oCode},
                    {":tcode", tCode},
                    {":amt", totAmt},
                    {":rsn", reason},
                    {":uid", uId},
                    {":uname", uName},
                    {":urole", uRole},
                    {":dtl", "Trạng thái bếp lúc hủy: " + kStatus + " | Giá trị đơn: " + std::to_string(static_cast<int64_t>(totAmt)) + "đ"},
                    {":cat", nowStr}
                });

                db.execute(R"(
                    INSERT INTO kitchen_service_logs (
                        order_id, order_code, table_code, action, action_label, user_id, user_name, user_role, duration_seconds, note, created_at
                    ) VALUES (
                        :oid, :code, :tcode, 'void_order', 'Hủy hóa đơn (Audit)', :uid, :uname, :urole, 0, :note, :cat
                    )
                )", {
                    {":oid", orderId}, {":code", oCode}, {":tcode", tCode},
                    {":uid", uId}, {":uname", uName}, {":urole", uRole},
                    {":note", "Lý do hủy: " + reason + " (" + std::to_string(static_cast<int64_t>(totAmt)) + "đ)"},
                    {":cat", nowStr}
                });
                db.commit();

                sendJson(res, {{"success", true}, {"message", "Đã hủy đơn hàng và ghi nhận vào Nhật ký Kiểm toán!"}});
                return;
            }

            // Ghi log Kiểm toán trực tiếp từ POS (In tạm tính, In lại hóa đơn, Giảm giá...)
            if (action == "log_audit") {
                auto userOpt = AuthService::instance().authenticate(req);
                int64_t uId = userOpt ? userOpt->id : 1;
                std::string uName = userOpt ? userOpt->fullname : "Thu ngân";
                std::string uRole = userOpt ? userOpt->role : "cashier";

                std::string actCode = BodyParser::getParam(req, body, "action_code", "POS_ACTION");
                std::string actLabel = BodyParser::getParam(req, body, "action_label", "Thao tác nhạy cảm tại quầy");
                std::string severity = BodyParser::getParam(req, body, "severity", "WARN");
                int64_t orderId = 0;
                try { orderId = std::stoll(BodyParser::getParam(req, body, "order_id", "0")); } catch (...) {}
                std::string orderCode = BodyParser::getParam(req, body, "order_code", "");
                std::string tableCode = BodyParser::getParam(req, body, "table_code", "");
                double amtImpact = 0.0;
                try { amtImpact = std::stod(BodyParser::getParam(req, body, "amount_impact", "0")); } catch (...) {}
                std::string reason = BodyParser::getParam(req, body, "reason", "");
                std::string details = BodyParser::getParam(req, body, "details", "");

                db.execute(R"(
                    INSERT INTO audit_logs (
                        action_code, action_label, severity, order_id, order_code, table_code,
                        amount_impact, reason, user_id, user_name, user_role, details, created_at
                    ) VALUES (
                        :acode, :albl, :sev, :oid, :ocode, :tcode,
                        :amt, :rsn, :uid, :uname, :urole, :dtl, :cat
                    )
                )", {
                    {":acode", actCode}, {":albl", actLabel}, {":sev", severity},
                    {":oid", orderId}, {":ocode", orderCode}, {":tcode", tableCode},
                    {":amt", amtImpact}, {":rsn", reason},
                    {":uid", uId}, {":uname", uName}, {":urole", uRole},
                    {":dtl", details}, {":cat", getCurrentTimestamp()}
                });

                sendJson(res, {{"success", true}});
                return;
            }
        }

        sendJson(res, {{"success", false}, {"message", "Yêu cầu hóa đơn không hợp lệ!"}}, 400);
    } catch (const std::exception& e) {
        std::cerr << "[Orders Exception] " << e.what() << std::endl;
        sendJson(res, {{"success", false}, {"message", std::string("Lỗi xử lý đơn hàng: ") + e.what()}}, 500);
    }
}

// ==========================================
// 6. REPORTS & DASHBOARD HANDLER (Bước 4.3)
// ==========================================

} // namespace SaleApp::Backend
