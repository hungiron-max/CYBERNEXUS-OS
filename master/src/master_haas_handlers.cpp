#include "master_handler_ctx.hpp"
#include "ConfigManager.hpp"
#include "upload_guard.hpp"
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <vector>

namespace SaleApp::Backend::MasterDetail {

namespace fs = std::filesystem;
inline void sendJson(httplib::Response& res, const json& data, int statusCode = 200) {
    MasterHandlers::sendJson(res, data, statusCode);
}
inline int64_t getInt(const json& j, const std::string& key, int64_t def = 0) {
    return MasterHandlers::getInt(j, key, def);
}
static auto& parseBody = MasterHandlers::parseBody;

void registerMasterHaasRoutes(httplib::Server& svr) {
    auto isRealSuperAdmin = [](const httplib::Request& req) -> bool {
        return MasterDetail::isRealSuperAdmin(req);
    };
    // =========================================================================
    // HAAS-QUOTE-06: Hardware-as-a-Service (HaaS) Quote Engine & Catalog
    // SuperAdmin: Full access (cost_vnd, payback_months, margin_pct, model_code, rent override)
    // Partner (when allow_haas_quote=1): Strictly stripped commercial catalog only
    // =========================================================================
    auto computeEffectiveRent = [](double costVnd, double paybackMonths, double marginPct, double manualRent) -> double {
        if (manualRent > 0.0) return std::round(manualRent / 1000.0) * 1000.0;
        double pm = (paybackMonths >= 1.0 && paybackMonths <= 60.0) ? paybackMonths : 6.0;
        double mp = (marginPct >= 0.0 && marginPct <= 200.0) ? marginPct : 15.0;
        double raw = (costVnd * (1.0 + mp / 100.0)) / pm;
        return std::round(raw / 1000.0) * 1000.0;
    };

    auto buildHaasPresets = [](Database& db, bool byIdOnly) -> json {
        auto devs = db.query("SELECT id, device_code FROM saas_haas_devices");
        std::map<std::string, int64_t> codeToId;
        for (const auto& d : devs) {
            std::string dc = d.value("device_code", "");
            int64_t did = d.contains("id") && d["id"].is_number() ? d["id"].get<int64_t>() : 0;
            if (!dc.empty() && did > 0) codeToId[dc] = did;
        }
        std::map<std::string, json> planMap;
        try {
            auto plans = db.query("SELECT plan_code, name, price_month, price_year, description FROM saas_plans");
            for (const auto& p : plans) {
                std::string pc = p.value("plan_code", "");
                if (!pc.empty()) planMap[pc] = p;
            }
        } catch (...) {}
        auto getPlanPrice = [&](const std::string& pc, double fallback) -> double {
            auto it = planMap.find(pc);
            if (it != planMap.end() && it->second.contains("price_month") && it->second["price_month"].is_number())
                return it->second["price_month"].get<double>();
            return fallback;
        };
        auto getPlanName = [&](const std::string& pc, const std::string& fallback) -> std::string {
            auto it = planMap.find(pc);
            if (it != planMap.end()) return it->second.value("name", fallback);
            return fallback;
        };
        auto mkItems = [&](const std::vector<std::pair<std::string, int>>& pairs) -> json {
            json arr = json::array();
            for (const auto& pr : pairs) {
                auto it = codeToId.find(pr.first);
                if (it == codeToId.end()) continue;
                json item = {{"device_id", it->second}, {"qty", pr.second}, {"min_qty", pr.second}, {"locked", true}};
                if (!byIdOnly) item["device_code"] = pr.first;
                arr.push_back(item);
            }
            return arr;
        };
        auto mkGroup = [&](const std::string& key, const std::string& name, const std::string& icon, const std::string& linkedMod, bool enabled, const std::vector<std::pair<std::string, int>>& pairs) -> json {
            return {
                {"key", key}, {"name", name}, {"icon", icon},
                {"linked_module", linkedMod}, {"enabled", enabled},
                {"items", mkItems(pairs)}
            };
        };
        return json::array({
            {{"tier", "sta"}, {"plan_code", "STA"}, {"plan_name", getPlanName("STA", "Gói Khởi Nghiệp (STA)")},
             {"plan_price_month", getPlanPrice("STA", 169000)}, {"poster_img", "/assets/posters/poster_sta.jpg"},
             {"name", "Gói 1 — KHỞI NGHIỆP (STA)"}, {"capacity", "20 – 40 khách • < 60m² • Takeaway / Cafe Nhỏ"},
             {"groups", json::array({
                 mkGroup("pos", "Nhóm Quầy Thu Ngân POS & In Ấn", "fa-cash-register", "Lõi Bán Hàng POS + VietQR (Gói STA)", true,
                         {{"POS-J6412", 1}, {"PRT-N160", 1}, {"ACC-JJ330", 1}}),
                 mkGroup("network", "Nhóm Hạ Tầng Mạng & WiFi", "fa-wifi", "Mạng LAN POS Ổn Định + WiFi Khách", true,
                         {{"RT-ER605", 1}, {"AP-EAP225", 1}, {"SW-SG1008P", 1}})
             })}},
            {{"tier", "pro"}, {"plan_code", "PRO"}, {"plan_name", getPlanName("PRO", "Gói Nâng Cao 1 (Pro)")},
             {"plan_price_month", getPlanPrice("PRO", 269000)}, {"poster_img", "/assets/posters/poster_pro.jpg"},
             {"name", "Gói 2 — CHUYÊN NGHIỆP (PRO)"}, {"capacity", "40 – 80 khách • 60–150m² • Cafe Phố / Trà Sữa"},
             {"groups", json::array({
                 mkGroup("pos", "Nhóm Quầy Thu Ngân POS & In Tem", "fa-cash-register", "POS Bán Hàng + In Tem Ly (Gói PRO)", true,
                         {{"POS-N97", 1}, {"PRT-N160", 1}, {"PRT-365B", 1}, {"ACC-JJ330", 1}}),
                 mkGroup("network", "Nhóm Hạ Tầng Mạng & WiFi Marketing", "fa-wifi", "WiFi Marketing 1:1 CyberNexus (Gói PRO)", true,
                         {{"RT-HEXGR3", 1}, {"AP-EAP610", 2}, {"SW-SG1008P", 1}}),
                 mkGroup("hr", "Nhóm Chấm Công Khuôn Mặt AI", "fa-face-smile", "Nhân Sự & Chấm Công FaceID ISAPI (Gói PRO)", true,
                         {{"ATT-K321", 1}})
             })}},
            {{"tier", "promax"}, {"plan_code", "PRO-MAX"}, {"plan_name", getPlanName("PRO-MAX", "Gói Nâng Cao 2 (Pro-Max)")},
             {"plan_price_month", getPlanPrice("PRO-MAX", 399000)}, {"poster_img", "/assets/posters/poster_promax.jpg"},
             {"name", "Gói 3 — CAO CẤP (PRO-MAX)"}, {"capacity", "80 – 150 khách • 150–300m² • Nhà Hàng / Lounge"},
             {"groups", json::array({
                 mkGroup("pos", "Nhóm Quầy Thu Ngân POS Pro & In Bếp/Tem", "fa-cash-register", "POS + In Phiếu Bếp LAN + Tem (Gói PRO-MAX)", true,
                         {{"POS-I5-DUAL15", 1}, {"PRT-Q260", 2}, {"PRT-365B", 1}, {"ACC-JJ330", 1}}),
                 mkGroup("network", "Nhóm Hạ Tầng Mạng UniFi WiFi 6", "fa-wifi", "WiFi 6 Mật Độ Cao + WiFi Marketing VIP", true,
                         {{"RT-L009", 1}, {"AP-U6PLUS", 3}, {"SW-USW8P", 1}}),
                 mkGroup("hr", "Nhóm Chấm Công AI Màn Cảm Ứng IP65", "fa-face-smile", "Quản Lý Nhân Sự, Ca Kíp & KPI (Gói PRO-MAX)", true,
                         {{"ATT-K342", 1}}),
                 mkGroup("server_kds", "Nhóm Máy Chủ Nội Bộ & Màn Hình KDS / Bar", "fa-server", "Máy Chủ Quán 24/7 + Màn Hình Bếp KDS / Auto-DJ", true,
                         {{"PC-N100", 1}, {"MON-22FHD", 1}})
             })}},
            {{"tier", "ultra"}, {"plan_code", "ULTRA"}, {"plan_name", getPlanName("ULTRA", "Gói Cao Cấp (Ultra)")},
             {"plan_price_month", getPlanPrice("ULTRA", 699000)}, {"poster_img", "/assets/posters/poster_ultra.jpg"},
             {"name", "Gói 4 — SIÊU CẤP FLAGSHIP (ULTRA)"}, {"capacity", "150 – 300+ khách • Đa Khu / Sân Vườn / Chuỗi"},
             {"groups", json::array({
                 mkGroup("pos", "Nhóm Quầy Thu Ngân Kép POS Pro & In Đa Trạm", "fa-cash-register", "Đa Quầy Thu Ngân + In Bếp/Bar/Tem (Gói ULTRA)", true,
                         {{"POS-I5-DUAL15", 2}, {"PRT-Q260", 3}, {"PRT-365B", 2}, {"ACC-JJ330", 2}}),
                 mkGroup("network", "Nhóm Hạ Tầng Mạng Doanh Nghiệp (500+ User)", "fa-wifi", "MikroTik Enterprise + UniFi U6-Pro + VLAN Tách Mạng", true,
                         {{"RT-RB5009", 1}, {"AP-U6PRO", 4}, {"SW-USW16P", 1}}),
                 mkGroup("hr", "Nhóm Chấm Công AI Màn Cảm Ứng IP65", "fa-face-smile", "Quản Lý Nhân Sự Chuỗi & KPI (Gói ULTRA)", true,
                         {{"ATT-K342", 1}}),
                 mkGroup("server_kds", "Nhóm Máy Chủ + UPS & Màn Hình KDS / Auto-DJ", "fa-server", "Server 24/7 + UPS Chống Mất Điện + KDS + Auto-DJ", true,
                         {{"PC-SRV-UPS", 1}, {"MON-24FHD", 2}})
             })}}
        });
    };


    svr.Get("/api/haas/devices", [isRealSuperAdmin, computeEffectiveRent, buildHaasPresets](const httplib::Request& req, httplib::Response& res) {
        if (!isRealSuperAdmin(req)) { sendJson(res, {{"success", false}, {"message", "Chỉ SuperAdmin có quyền quản trị danh mục thiết bị!"}}, 403); return; }
        auto& db = Database::instance();
        ensurePartnerSchemaColumns(db);
        auto rows = db.query("SELECT * FROM saas_haas_devices ORDER BY sort_order ASC, id ASC");
        for (auto& r : rows) {
            double c = r.value("cost_vnd", 0.0);
            double pm = r.value("payback_months", 6.0);
            double mp = r.value("margin_pct", 15.0);
            double mr = r.value("rent_price_vnd", 0.0);
            r["effective_rent_vnd"] = computeEffectiveRent(c, pm, mp, mr);
        }
        sendJson(res, {{"success", true}, {"devices", rows}, {"presets", buildHaasPresets(db, false)}});
    });

    svr.Post("/api/haas/devices/save", [isRealSuperAdmin](const httplib::Request& req, httplib::Response& res) {
        if (!isRealSuperAdmin(req)) { sendJson(res, {{"success", false}, {"message", "Forbidden"}}, 403); return; }
        auto& db = Database::instance();
        ensurePartnerSchemaColumns(db);
        json body = parseBody(req);
        int64_t id = body.contains("id") && body["id"].is_number() ? body["id"].get<int64_t>() : 0;
        std::string devCode = body.value("device_code", "");
        std::string cat = body.value("category", "network");
        std::string pubName = body.value("public_name", "");
        std::string modelCode = body.value("model_code", "");
        std::string brand = body.value("brand", "");
        std::string pubSpecs = body.value("public_specs", "");
        std::string imgUrl = body.value("image_url", "");
        std::string srcNote = body.value("source_note", "");
        double costVnd = body.contains("cost_vnd") && body["cost_vnd"].is_number() ? body["cost_vnd"].get<double>() : 0.0;
        double paybackM = body.contains("payback_months") && body["payback_months"].is_number() ? body["payback_months"].get<double>() : 6.0;
        double marginP = body.contains("margin_pct") && body["margin_pct"].is_number() ? body["margin_pct"].get<double>() : 15.0;
        double rentVnd = body.contains("rent_price_vnd") && body["rent_price_vnd"].is_number() ? body["rent_price_vnd"].get<double>() : 0.0;
        int active = body.contains("active") && body["active"].is_number() ? body["active"].get<int>() : 1;
        int sortOrder = body.contains("sort_order") && body["sort_order"].is_number() ? body["sort_order"].get<int>() : 100;

        if (pubName.empty()) { sendJson(res, {{"success", false}, {"message", "Vui lòng nhập tên thiết bị!"}}, 400); return; }
        if (devCode.empty()) {
            devCode = "DEV-" + std::to_string(static_cast<long long>(std::time(nullptr)) % 1000000);
        }
        if (paybackM < 1.0) paybackM = 1.0;
        if (paybackM > 60.0) paybackM = 60.0;

        if (id > 0) {
            db.execute(
                "UPDATE saas_haas_devices SET device_code=:dc, category=:cat, public_name=:pn, model_code=:mc, brand=:br, "
                "public_specs=:sp, image_url=:img, source_note=:sn, cost_vnd=:cost, payback_months=:pm, margin_pct=:mp, "
                "rent_price_vnd=:rv, active=:ac, sort_order=:so, updated_at=datetime('now','localtime') WHERE id=:id",
                {{":dc", devCode}, {":cat", cat}, {":pn", pubName}, {":mc", modelCode}, {":br", brand},
                 {":sp", pubSpecs}, {":img", imgUrl}, {":sn", srcNote}, {":cost", costVnd}, {":pm", paybackM},
                 {":mp", marginP}, {":rv", rentVnd}, {":ac", active}, {":so", sortOrder}, {":id", id}}
            );
        } else {
            db.execute(
                "INSERT INTO saas_haas_devices (device_code, category, public_name, model_code, brand, public_specs, image_url, source_note, cost_vnd, payback_months, margin_pct, rent_price_vnd, active, sort_order) "
                "VALUES (:dc, :cat, :pn, :mc, :br, :sp, :img, :sn, :cost, :pm, :mp, :rv, :ac, :so)",
                {{":dc", devCode}, {":cat", cat}, {":pn", pubName}, {":mc", modelCode}, {":br", brand},
                 {":sp", pubSpecs}, {":img", imgUrl}, {":sn", srcNote}, {":cost", costVnd}, {":pm", paybackM},
                 {":mp", marginP}, {":rv", rentVnd}, {":ac", active}, {":so", sortOrder}}
            );
        }
        sendJson(res, {{"success", true}, {"message", "Đã lưu cấu hình thiết bị HaaS thành công!"}});
    });

    svr.Post("/api/haas/devices/delete", [isRealSuperAdmin](const httplib::Request& req, httplib::Response& res) {
        if (!isRealSuperAdmin(req)) { sendJson(res, {{"success", false}, {"message", "Forbidden"}}, 403); return; }
        json body = parseBody(req);
        int64_t id = body.contains("id") && body["id"].is_number() ? body["id"].get<int64_t>() : 0;
        if (id <= 0) { sendJson(res, {{"success", false}, {"message", "Thiếu ID thiết bị"}}, 400); return; }
        Database::instance().execute("DELETE FROM saas_haas_devices WHERE id = :id", {{":id", id}});
        sendJson(res, {{"success", true}, {"message", "Đã xóa thiết bị khỏi danh mục!"}});
    });

    svr.Post("/api/haas/devices/upload_image", [isRealSuperAdmin](const httplib::Request& req, httplib::Response& res) {
        if (!isRealSuperAdmin(req)) { sendJson(res, {{"success", false}, {"message", "Forbidden"}}, 403); return; }
        if (!req.has_file("file")) { sendJson(res, {{"success", false}, {"message", "Vui lòng chọn file ảnh!"}}, 400); return; }
        auto file = req.get_file_value("file");
        if (file.content.empty() || file.content.size() > 5ULL * 1024 * 1024) {
            sendJson(res, {{"success", false}, {"message", "Ảnh không hợp lệ (tối đa 5MB)"}}, 400);
            return;
        }
        std::string ext = ".png";
        std::string origLow = file.filename;
        std::transform(origLow.begin(), origLow.end(), origLow.begin(), [](unsigned char c){ return static_cast<char>(std::tolower(c)); });
        if (origLow.size() >= 4 && origLow.substr(origLow.size() - 4) == ".jpg") ext = ".jpg";
        else if (origLow.size() >= 5 && origLow.substr(origLow.size() - 5) == ".jpeg") ext = ".jpg";
        else if (origLow.size() >= 5 && origLow.substr(origLow.size() - 5) == ".webp") ext = ".webp";
        fs::path dir = SaleApp::Config::AppConfig::instance().getBaseDir() / "uploads" / "haas";
        std::error_code ec;
        fs::create_directories(dir, ec);
        std::string fn = "haas_" + std::to_string(static_cast<long long>(std::time(nullptr))) + "_" + std::to_string(std::rand() % 9000 + 1000) + ext;
        std::ofstream ofs(dir / fn, std::ios::binary | std::ios::trunc);
        ofs.write(file.content.data(), static_cast<std::streamsize>(file.content.size()));
        ofs.close();
        sendJson(res, {{"success", true}, {"image_url", "/uploads/haas/" + fn}});
    });

    svr.Get("/api/haas/quotes", [isRealSuperAdmin](const httplib::Request& req, httplib::Response& res) {
        if (!isRealSuperAdmin(req)) { sendJson(res, {{"success", false}, {"message", "Forbidden"}}, 403); return; }
        auto& db = Database::instance();
        ensurePartnerSchemaColumns(db);
        auto rows = db.query(
            "SELECT q.*, COALESCE(r.reseller_code, '') AS reseller_code, COALESCE(r.company_name, '') AS reseller_company "
            "FROM saas_haas_quotes q LEFT JOIN saas_resellers r ON r.id = q.reseller_id "
            "ORDER BY q.id DESC LIMIT 200"
        );
        auto resellers = db.query("SELECT id, reseller_code, company_name FROM saas_resellers ORDER BY id ASC");
        sendJson(res, {{"success", true}, {"quotes", rows}, {"resellers", resellers}});
    });

    svr.Post("/api/haas/quotes/save", [isRealSuperAdmin](const httplib::Request& req, httplib::Response& res) {
        if (!isRealSuperAdmin(req)) { sendJson(res, {{"success", false}, {"message", "Forbidden"}}, 403); return; }
        auto& db = Database::instance();
        ensurePartnerSchemaColumns(db);
        json body = parseBody(req);
        json su = getSaSessionUser(req);
        std::string creator = su.is_object() ? su.value("fullname", su.value("username", "SuperAdmin")) : "SuperAdmin";
        std::time_t now = std::time(nullptr);
        std::tm tmB{};
#ifdef _WIN32
        localtime_s(&tmB, &now);
#else
        localtime_r(&now, &tmB);
#endif
        char qbuf[40];
        std::snprintf(qbuf, sizeof(qbuf), "BG-%04d%02d%02d-%04d", tmB.tm_year + 1900, tmB.tm_mon + 1, tmB.tm_mday, (int)(std::rand() % 9000 + 1000));
        std::string qcode = body.value("quote_code", "");
        if (qcode.empty()) qcode = std::string(qbuf);
        std::string itemsStr = body.contains("groups") ? body["groups"].dump()
                             : (body.contains("items") ? body["items"].dump() : body.value("items_json", "[]"));
        db.execute(
            "INSERT INTO saas_haas_quotes (quote_code, created_by_role, reseller_id, created_by_name, customer_name, customer_phone, store_name, package_tier, payback_months, margin_pct, discount_pct, deposit_months, software_fee_vnd, total_cost_vnd, total_rent_vnd, items_json, notes) "
            "VALUES (:qc, 'super_admin', 0, :cb, :cn, :cp, :sn, :pt, :pm, :mp, :dp, :dm, :sf, :tc, :tr, :ij, :nt) "
            "ON CONFLICT(quote_code) DO UPDATE SET customer_name=excluded.customer_name, customer_phone=excluded.customer_phone, store_name=excluded.store_name, package_tier=excluded.package_tier, payback_months=excluded.payback_months, margin_pct=excluded.margin_pct, discount_pct=excluded.discount_pct, deposit_months=excluded.deposit_months, software_fee_vnd=excluded.software_fee_vnd, total_cost_vnd=excluded.total_cost_vnd, total_rent_vnd=excluded.total_rent_vnd, items_json=excluded.items_json, notes=excluded.notes",
            {{":qc", qcode}, {":cb", creator}, {":cn", body.value("customer_name", "")}, {":cp", body.value("customer_phone", "")},
             {":sn", body.value("store_name", "")}, {":pt", body.value("package_tier", "custom")},
             {":pm", body.value("payback_months", 6.0)}, {":mp", body.value("margin_pct", 15.0)},
             {":dp", body.value("discount_pct", 0.0)}, {":dm", body.value("deposit_months", 2.0)},
             {":sf", body.value("software_fee_vnd", 0.0)}, {":tc", body.value("total_cost_vnd", 0.0)},
             {":tr", body.value("total_rent_vnd", 0.0)}, {":ij", itemsStr}, {":nt", body.value("notes", "")}}
        );
        sendJson(res, {{"success", true}, {"quote_code", qcode}, {"message", "Đã lưu báo giá " + qcode}});
    });

    svr.Post("/api/haas/quotes/delete", [isRealSuperAdmin](const httplib::Request& req, httplib::Response& res) {
        if (!isRealSuperAdmin(req)) { sendJson(res, {{"success", false}, {"message", "Forbidden"}}, 403); return; }
        json body = parseBody(req);
        int64_t id = body.contains("id") && body["id"].is_number() ? body["id"].get<int64_t>() : 0;
        if (id <= 0) { sendJson(res, {{"success", false}, {"message", "Thiếu ID báo giá"}}, 400); return; }
        Database::instance().execute("DELETE FROM saas_haas_quotes WHERE id = :id", {{":id", id}});
        sendJson(res, {{"success", true}, {"message", "Đã xóa báo giá!"}});
    });

    svr.Post("/api/haas/reseller_toggle", [isRealSuperAdmin](const httplib::Request& req, httplib::Response& res) {
        if (!isRealSuperAdmin(req)) { sendJson(res, {{"success", false}, {"message", "Forbidden"}}, 403); return; }
        auto& db = Database::instance();
        ensurePartnerSchemaColumns(db);
        json body = parseBody(req);
        int64_t rid = body.contains("reseller_id") && body["reseller_id"].is_number() ? body["reseller_id"].get<int64_t>() : 0;
        int allow = body.contains("allow") && body["allow"].is_boolean() ? (body["allow"].get<bool>() ? 1 : 0)
                  : (body.contains("allow") && body["allow"].is_number() ? (body["allow"].get<int>() ? 1 : 0) : 0);
        if (rid <= 0) { sendJson(res, {{"success", false}, {"message", "Thiếu reseller_id"}}, 400); return; }
        db.execute("UPDATE saas_resellers SET allow_haas_quote = :a WHERE id = :id", {{":a", allow}, {":id", rid}});
        try { pushResellerToVps(db, rid); } catch (...) {}
        sendJson(res, {{"success", true}, {"allow_haas_quote", allow}, {"message", allow ? "Đã BẬT công cụ Báo giá HaaS cho đại lý!" : "Đã TẮT công cụ Báo giá HaaS của đại lý!"}});
    });

    // Partner Portal HaaS endpoints (STRICTLY STRIPPED: NO cost_vnd, NO payback_months, NO margin_pct, NO model_code, NO device_code, NO source_note)
    svr.Get("/api/partner/haas/catalog", [computeEffectiveRent, buildHaasPresets](const httplib::Request& req, httplib::Response& res) {
        json pu = getPartnerSessionUser(req);
        int64_t sessRid = pu.is_object() ? getInt(pu, "reseller_id", 0) : 0;
        if (sessRid <= 0) { sendJson(res, {{"success", false}, {"message", "Unauthorized"}}, 401); return; }
        auto& db = Database::instance();
        ensurePartnerSchemaColumns(db);
        auto rChk = db.queryRow("SELECT COALESCE(allow_haas_quote,0) AS allow FROM saas_resellers WHERE id = :id LIMIT 1", {{":id", sessRid}});
        if (rChk.is_null() || getInt(rChk, "allow", 0) != 1) {
            sendJson(res, {{"success", false}, {"allowed", false}, {"message", "Công cụ Báo giá thiết bị chưa được bật cho tài khoản đại lý của bạn."}}, 403);
            return;
        }
        auto rows = db.query("SELECT id, category, public_name, brand, public_specs, image_url, cost_vnd, payback_months, margin_pct, rent_price_vnd FROM saas_haas_devices WHERE active = 1 ORDER BY sort_order ASC, id ASC");
        json cleanDevs = json::array();
        for (const auto& r : rows) {
            double eff = computeEffectiveRent(r.value("cost_vnd", 0.0), r.value("payback_months", 6.0), r.value("margin_pct", 15.0), r.value("rent_price_vnd", 0.0));
            cleanDevs.push_back({
                {"id", r["id"]},
                {"category", r.value("category", "network")},
                {"public_name", r.value("public_name", "")},
                {"brand", r.value("brand", "")},
                {"public_specs", r.value("public_specs", "")},
                {"image_url", r.value("image_url", "")},
                {"rent_price_vnd", eff}
            });
        }
        sendJson(res, {{"success", true}, {"allowed", true}, {"devices", cleanDevs}, {"presets", buildHaasPresets(db, true)}});
    });

    svr.Get("/api/partner/haas/quotes", [](const httplib::Request& req, httplib::Response& res) {
        json pu = getPartnerSessionUser(req);
        int64_t sessRid = pu.is_object() ? getInt(pu, "reseller_id", 0) : 0;
        if (sessRid <= 0) { sendJson(res, {{"success", false}, {"message", "Unauthorized"}}, 401); return; }
        auto& db = Database::instance();
        ensurePartnerSchemaColumns(db);
        auto rChk = db.queryRow("SELECT COALESCE(allow_haas_quote,0) AS allow FROM saas_resellers WHERE id = :id LIMIT 1", {{":id", sessRid}});
        if (rChk.is_null() || getInt(rChk, "allow", 0) != 1) {
            sendJson(res, {{"success", false}, {"allowed", false}, {"message", "Chưa được cấp quyền"}}, 403);
            return;
        }
        auto rows = db.query(
            "SELECT id, quote_code, customer_name, customer_phone, store_name, package_tier, discount_pct, deposit_months, software_fee_vnd, total_rent_vnd, items_json, notes, created_at "
            "FROM saas_haas_quotes WHERE reseller_id = :rid ORDER BY id DESC LIMIT 100",
            {{":rid", sessRid}}
        );
        sendJson(res, {{"success", true}, {"quotes", rows}});
    });

    svr.Post("/api/partner/haas/quotes/save", [](const httplib::Request& req, httplib::Response& res) {
        json pu = getPartnerSessionUser(req);
        int64_t sessRid = pu.is_object() ? getInt(pu, "reseller_id", 0) : 0;
        if (sessRid <= 0) { sendJson(res, {{"success", false}, {"message", "Unauthorized"}}, 401); return; }
        auto& db = Database::instance();
        ensurePartnerSchemaColumns(db);
        auto rChk = db.queryRow("SELECT COALESCE(allow_haas_quote,0) AS allow, company_name FROM saas_resellers WHERE id = :id LIMIT 1", {{":id", sessRid}});
        if (rChk.is_null() || getInt(rChk, "allow", 0) != 1) {
            sendJson(res, {{"success", false}, {"allowed", false}, {"message", "Chưa được cấp quyền"}}, 403);
            return;
        }
        json body = parseBody(req);
        std::time_t now = std::time(nullptr);
        std::tm tmB{};
#ifdef _WIN32
        localtime_s(&tmB, &now);
#else
        localtime_r(&now, &tmB);
#endif
        char qbuf[40];
        std::snprintf(qbuf, sizeof(qbuf), "BGDL-%04d%02d%02d-%04d", tmB.tm_year + 1900, tmB.tm_mon + 1, tmB.tm_mday, (int)(std::rand() % 9000 + 1000));
        std::string qcode = body.value("quote_code", "");
        if (qcode.empty()) qcode = std::string(qbuf);
        // Strip any sensitive fields from items/groups before storing
        json cleanPayload = json::array();
        if (body.contains("groups") && body["groups"].is_array()) {
            for (const auto& grp : body["groups"]) {
                json gItems = json::array();
                if (grp.contains("items") && grp["items"].is_array()) {
                    for (const auto& it : grp["items"]) {
                        gItems.push_back({
                            {"device_id", it.value("device_id", int64_t(0))},
                            {"public_name", it.value("public_name", "")},
                            {"brand", it.value("brand", "")},
                            {"public_specs", it.value("public_specs", "")},
                            {"image_url", it.value("image_url", "")},
                            {"qty", it.value("qty", 1)},
                            {"min_qty", it.value("min_qty", 1)},
                            {"locked", it.value("locked", false)},
                            {"rent_price_vnd", it.value("rent_price_vnd", 0.0)}
                        });
                    }
                }
                cleanPayload.push_back({
                    {"key", grp.value("key", "")},
                    {"name", grp.value("name", "")},
                    {"icon", grp.value("icon", "fa-cubes")},
                    {"linked_module", grp.value("linked_module", "")},
                    {"enabled", grp.value("enabled", true)},
                    {"items", gItems}
                });
            }
        } else if (body.contains("items") && body["items"].is_array()) {
            for (const auto& it : body["items"]) {
                cleanPayload.push_back({
                    {"device_id", it.value("device_id", int64_t(0))},
                    {"public_name", it.value("public_name", "")},
                    {"brand", it.value("brand", "")},
                    {"public_specs", it.value("public_specs", "")},
                    {"image_url", it.value("image_url", "")},
                    {"qty", it.value("qty", 1)},
                    {"rent_price_vnd", it.value("rent_price_vnd", 0.0)}
                });
            }
        }
        std::string itemsDump = cleanPayload.dump();
        db.execute(
            "INSERT INTO saas_haas_quotes (quote_code, created_by_role, reseller_id, created_by_name, customer_name, customer_phone, store_name, package_tier, payback_months, margin_pct, discount_pct, deposit_months, software_fee_vnd, total_cost_vnd, total_rent_vnd, items_json, notes) "
            "VALUES (:qc, 'reseller', :rid, :cb, :cn, :cp, :sn, :pt, 0, 0, :dp, :dm, :sf, 0, :tr, :ij, :nt) "
            "ON CONFLICT(quote_code) DO UPDATE SET customer_name=excluded.customer_name, customer_phone=excluded.customer_phone, store_name=excluded.store_name, package_tier=excluded.package_tier, discount_pct=excluded.discount_pct, deposit_months=excluded.deposit_months, software_fee_vnd=excluded.software_fee_vnd, total_rent_vnd=excluded.total_rent_vnd, items_json=excluded.items_json, notes=excluded.notes",
            {{":qc", qcode}, {":rid", sessRid}, {":cb", rChk.value("company_name", "Reseller")},
             {":cn", body.value("customer_name", "")}, {":cp", body.value("customer_phone", "")},
             {":sn", body.value("store_name", "")}, {":pt", body.value("package_tier", "custom")},
             {":dp", body.value("discount_pct", 0.0)}, {":dm", body.value("deposit_months", 2.0)},
             {":sf", body.value("software_fee_vnd", 0.0)}, {":tr", body.value("total_rent_vnd", 0.0)},
             {":ij", itemsDump}, {":nt", body.value("notes", "")}}
        );
        sendJson(res, {{"success", true}, {"quote_code", qcode}, {"message", "Đã lưu báo giá " + qcode}});
    });

    // =========================================================================
    // CS LEAD ROUTING & PARTNER MOBILE NOTIFICATIONS (STRICT RBAC)
    // =========================================================================
    auto ensureCsLeadTables = [](Database& db) {
        static std::once_flag s_csOnce;
        std::call_once(s_csOnce, [&db]() {
            db.execute(
                "CREATE TABLE IF NOT EXISTS cs_contact_leads ("
                "id INTEGER PRIMARY KEY AUTOINCREMENT,"
                "lead_code TEXT UNIQUE NOT NULL,"
                "customer_name TEXT NOT NULL,"
                "phone TEXT NOT NULL,"
                "email TEXT DEFAULT '',"
                "store_type TEXT DEFAULT '',"
                "need_note TEXT DEFAULT '',"
                "source TEXT DEFAULT 'web_contact',"
                "status TEXT DEFAULT 'new',"
                "priority TEXT DEFAULT 'normal',"
                "assigned_role TEXT DEFAULT '',"
                "assigned_target_id INTEGER DEFAULT 0,"
                "assigned_target_name TEXT DEFAULT '',"
                "assigned_by TEXT DEFAULT '',"
                "assigned_note TEXT DEFAULT '',"
                "assigned_at TEXT DEFAULT '',"
                "is_read_by_assignee INTEGER DEFAULT 0,"
                "created_at TEXT NOT NULL DEFAULT (datetime('now','localtime')),"
                "updated_at TEXT NOT NULL DEFAULT (datetime('now','localtime'))"
                ")"
            );
        });
    };

    svr.Post("/api/cs/public_lead", [ensureCsLeadTables](const httplib::Request& req, httplib::Response& res) {
        auto& db = Database::instance();
        ensureCsLeadTables(db);
        json body = parseBody(req);
        std::string name = body.value("customer_name", body.value("name", ""));
        std::string phone = body.value("phone", "");
        if (name.empty() || phone.empty()) {
            sendJson(res, {{"success", false}, {"message", "Vui lòng nhập họ tên và số điện thoại!"}}, 400);
            return;
        }
        std::time_t now = std::time(nullptr);
        std::tm tmB{};
#ifdef _WIN32
        localtime_s(&tmB, &now);
#else
        localtime_r(&now, &tmB);
#endif
        char lbuf[40];
        std::snprintf(lbuf, sizeof(lbuf), "CS-%04d%02d%02d-%04d", tmB.tm_year + 1900, tmB.tm_mon + 1, tmB.tm_mday, (int)(std::rand() % 9000 + 1000));
        std::string lcode(lbuf);
        db.execute(
            "INSERT INTO cs_contact_leads (lead_code, customer_name, phone, email, store_type, need_note, source, status) "
            "VALUES (:lc, :cn, :ph, :em, :st, :nn, :sr, 'new')",
            {{":lc", lcode}, {":cn", name}, {":ph", phone},
             {":em", body.value("email", "")}, {":st", body.value("store_type", "")},
             {":nn", body.value("need_note", body.value("message", ""))},
             {":sr", body.value("source", "web_contact")}}
        );
        sendJson(res, {{"success", true}, {"lead_code", lcode}, {"message", "Đã tiếp nhận yêu cầu tư vấn! Trưởng CS sẽ phân công xử lý sớm nhất."}});
    });

    svr.Get("/api/cs/leads", [ensureCsLeadTables](const httplib::Request& req, httplib::Response& res) {
        auto& db = Database::instance();
        ensureCsLeadTables(db);
        json pu = getPartnerSessionUser(req);
        json su = getSaSessionUser(req);
        bool isPartner = pu.is_object() && pu.value("reseller_id", int64_t(0)) > 0;
        bool isSa = su.is_object() && su.value("id", int64_t(0)) > 0;
        if (!isPartner && !isSa) {
            sendJson(res, {{"success", false}, {"message", "Unauthorized"}}, 401);
            return;
        }

        std::string role = isSa ? su.value("role", "") : "reseller";
        bool isHeadCs = (isSa && (role == "super_admin" || role == "sales"));
        if (isHeadCs) {
            std::string statusF = req.has_param("status") ? req.get_param_value("status") : "";
            std::string sql = "SELECT * FROM cs_contact_leads WHERE 1=1";
            std::vector<std::pair<std::string, json>> params;
            if (!statusF.empty() && statusF != "all") {
                sql += " AND status = :st";
                params.push_back({":st", statusF});
            }
            sql += " ORDER BY id DESC LIMIT 200";
            json rows = params.empty() ? db.query(sql) : db.query(sql, params);
            json resellers = db.query("SELECT id, reseller_code, company_name, contact_name, phone FROM saas_resellers WHERE status = 'active' ORDER BY company_name ASC");
            json csStaff = db.query("SELECT id, username, fullname, role FROM saas_staff_users WHERE COALESCE(status, 'active') = 'active' AND role != 'reseller' ORDER BY id ASC");
            sendJson(res, {{"success", true}, {"is_head_cs", true}, {"data", rows}, {"resellers", resellers}, {"cs_staff", csStaff}});
            return;
        }

        // Đại lý hoặc Nhân viên CS: CHỈ xem được những lead đã được Trưởng CS chuyển đúng cho mình
        std::string targetRole = isPartner ? "reseller" : "cs_staff";
        int64_t targetId = isPartner ? pu.value("reseller_id", int64_t(0)) : su.value("id", int64_t(0));
        json rows = db.query(
            "SELECT * FROM cs_contact_leads WHERE assigned_role = :ar AND assigned_target_id = :aid ORDER BY id DESC LIMIT 200",
            {{":ar", targetRole}, {":aid", targetId}}
        );
        int unread = 0;
        for (const auto& r : rows) {
            if (r.value("is_read_by_assignee", 0) == 0) unread++;
        }
        sendJson(res, {{"success", true}, {"is_head_cs", false}, {"unread_count", unread}, {"data", rows}});
    });

    svr.Post("/api/cs/assign_lead", [ensureCsLeadTables](const httplib::Request& req, httplib::Response& res) {
        json su = getSaSessionUser(req);
        std::string role = su.is_object() ? su.value("role", "") : "";
        if (role != "super_admin" && role != "sales") {
            sendJson(res, {{"success", false}, {"message", "Chỉ Trưởng CS / Quản trị cấp cao mới được quyền phân công khách!"}}, 403);
            return;
        }
        auto& db = Database::instance();
        ensureCsLeadTables(db);
        json body = parseBody(req);
        int64_t leadId = body.contains("lead_id") && body["lead_id"].is_number() ? body["lead_id"].get<int64_t>() : 0;
        std::string aRole = body.value("assigned_role", "");
        int64_t aId = body.contains("assigned_target_id") && body["assigned_target_id"].is_number() ? body["assigned_target_id"].get<int64_t>() : 0;
        std::string aName = body.value("assigned_target_name", "");
        std::string aNote = body.value("assigned_note", "");
        std::string prio = body.value("priority", "normal");
        if (leadId <= 0 || (aRole != "reseller" && aRole != "cs_staff") || aId <= 0) {
            sendJson(res, {{"success", false}, {"message", "Thiếu thông tin người nhận xử lý!"}}, 400);
            return;
        }
        std::string byName = su.value("fullname", su.value("username", "Trưởng CS"));
        db.execute(
            "UPDATE cs_contact_leads SET assigned_role = :ar, assigned_target_id = :aid, assigned_target_name = :an, "
            "assigned_by = :ab, assigned_note = :ano, priority = :pr, status = 'assigned', is_read_by_assignee = 0, "
            "assigned_at = datetime('now','localtime'), updated_at = datetime('now','localtime') WHERE id = :id",
            {{":ar", aRole}, {":aid", aId}, {":an", aName}, {":ab", byName}, {":ano", aNote}, {":pr", prio}, {":id", leadId}}
        );
        sendJson(res, {{"success", true}, {"message", "Đã chuyển thông báo khách hàng cho " + aName}});
    });

    svr.Post("/api/cs/update_lead_status", [ensureCsLeadTables](const httplib::Request& req, httplib::Response& res) {
        auto& db = Database::instance();
        ensureCsLeadTables(db);
        json pu = getPartnerSessionUser(req);
        json su = getSaSessionUser(req);
        bool isPartner = pu.is_object() && pu.value("reseller_id", int64_t(0)) > 0;
        bool isSa = su.is_object() && su.value("id", int64_t(0)) > 0;
        if (!isPartner && !isSa) {
            sendJson(res, {{"success", false}, {"message", "Unauthorized"}}, 401);
            return;
        }
        json body = parseBody(req);
        int64_t leadId = body.contains("lead_id") && body["lead_id"].is_number() ? body["lead_id"].get<int64_t>() : 0;
        std::string st = body.value("status", "in_progress");
        auto row = db.queryRow("SELECT * FROM cs_contact_leads WHERE id = :id LIMIT 1", {{":id", leadId}});
        if (row.is_null()) {
            sendJson(res, {{"success", false}, {"message", "Không tìm thấy yêu cầu khách hàng!"}}, 404);
            return;
        }
        std::string saRole = isSa ? su.value("role", "") : "";
        bool isHeadCs = (isSa && (saRole == "super_admin" || saRole == "sales"));
        if (!isHeadCs) {
            std::string myRole = isPartner ? "reseller" : "cs_staff";
            int64_t myId = isPartner ? pu.value("reseller_id", int64_t(0)) : su.value("id", int64_t(0));
            if (row.value("assigned_role", "") != myRole || getInt(row, "assigned_target_id", 0) != myId) {
                sendJson(res, {{"success", false}, {"message", "Bạn chỉ được thao tác trên khách hàng do Trưởng CS phân công cho bạn!"}}, 403);
                return;
            }
        }
        db.execute(
            "UPDATE cs_contact_leads SET status = :st, is_read_by_assignee = 1, "
            "assigned_note = CASE WHEN :nt != '' THEN :nt ELSE assigned_note END, "
            "updated_at = datetime('now','localtime') WHERE id = :id",
            {{":st", st}, {":nt", body.value("note", "")}, {":id", leadId}}
        );
        sendJson(res, {{"success", true}, {"message", "Đã cập nhật trạng thái xử lý!"}});
    });

    svr.Post("/api/cs/delete_lead", [ensureCsLeadTables](const httplib::Request& req, httplib::Response& res) {
        json su = getSaSessionUser(req);
        std::string role = su.is_object() ? su.value("role", "") : "";
        if (role != "super_admin" && role != "sales") {
            sendJson(res, {{"success", false}, {"message", "Chỉ Trưởng CS / Quản trị cấp cao mới có quyền xóa yêu cầu!"}}, 403);
            return;
        }
        auto& db = Database::instance();
        ensureCsLeadTables(db);
        json body = parseBody(req);
        int64_t leadId = body.contains("lead_id") && body["lead_id"].is_number() ? body["lead_id"].get<int64_t>() : 0;
        if (leadId <= 0) {
            sendJson(res, {{"success", false}, {"message", "Thiếu lead_id!"}}, 400);
            return;
        }
        auto row = db.queryRow("SELECT lead_code FROM cs_contact_leads WHERE id = :id LIMIT 1", {{":id", leadId}});
        std::string lcode = row.is_null() ? "" : row.value("lead_code", "");
        db.execute("DELETE FROM cs_contact_leads WHERE id = :id", {{":id", leadId}});
        if (lcode.rfind("CS-WEB-", 0) == 0 && lcode.size() > 7) {
            int64_t webId = 0;
            try { webId = std::stoll(lcode.substr(7)); } catch (...) {}
            if (webId > 0) {
                try {
                    const char* webDbPath = "/var/www/webroot/cybernexus.cloud/data/cybernexus.db";
                    if (fs::exists(webDbPath)) {
                        sqlite3* wdb = nullptr;
                        if (sqlite3_open_v2(webDbPath, &wdb, SQLITE_OPEN_READWRITE, nullptr) == SQLITE_OK && wdb) {
                            sqlite3_stmt* st = nullptr;
                            if (sqlite3_prepare_v2(wdb, "DELETE FROM cn_leads WHERE id = ?;", -1, &st, nullptr) == SQLITE_OK) {
                                sqlite3_bind_int64(st, 1, webId);
                                sqlite3_step(st);
                                sqlite3_finalize(st);
                            }
                            sqlite3_close(wdb);
                        }
                    }
                } catch (...) {}
            }
        }
        sendJson(res, {{"success", true}, {"message", "Đã xóa yêu cầu khách hàng!"}});
    });

    // PRICE-PRIV-30: Internal plans catalog & SuperAdmin plan price editor
    svr.Post("/api/sa/plans/update_price", [isRealSuperAdmin](const httplib::Request& req, httplib::Response& res) {
        if (!isRealSuperAdmin(req)) { sendJson(res, {{"success", false}, {"message", "Forbidden"}}, 403); return; }
        auto& db = Database::instance();
        json body = parseBody(req);
        int64_t pid = body.contains("plan_id") && body["plan_id"].is_number() ? body["plan_id"].get<int64_t>() : 0;
        double pm = body.contains("price_month") && body["price_month"].is_number() ? body["price_month"].get<double>() : -1.0;
        double py = body.contains("price_year") && body["price_year"].is_number() ? body["price_year"].get<double>() : -1.0;
        if (pid <= 0 || pm < 0 || py < 0) {
            sendJson(res, {{"success", false}, {"message", "Dữ liệu giá gói không hợp lệ!"}}, 400);
            return;
        }
        std::string desc = body.value("description", "");
        db.execute(
            "UPDATE saas_plans SET price_month = :pm, price_year = :py, "
            "description = CASE WHEN :ds != '' THEN :ds ELSE description END WHERE id = :id",
            {{":pm", pm}, {":py", py}, {":ds", desc}, {":id", pid}}
        );
        sendJson(res, {{"success", true}, {"message", "Đã cập nhật giá gói và đồng bộ hệ thống!"}});
    });

}

} // namespace SaleApp::Backend::MasterDetail
