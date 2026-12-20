# Kế Hoạch Thống Nhất Hệ Thống CyberNexus OS (Master · Partner · Web Public)

> **Ngày lập:** 20/12/2026  
> **Phạm vi:** `master/`, `webroot/multisite_control/`, `webroot/cybernexus.cloud/`, `webroot/cybernexus.io.vn/`  
> **Nguyên tắc thiết kế:** Tối giản, nhất quán, phẳng & trực quan chuẩn Apple · 1 Login/Session bền vững · 1 Responsive App cho cả Desktop & Mobile · **Khóa tuyệt đối bảng giá/đơn giá/giỏ hàng trên kênh công khai khi chưa được mở**.

---

## 1. Phân Vai 2 Tên Miền & Subdomain

| Kênh / Tên miền | Vai trò duy nhất | Nội dung & Quy tắc truy cập |
| :--- | :--- | :--- |
| **`cybernexus.cloud`** *(+ `www` 301 về root)* | **Website Công Khai Chính (SEO & Truyền thông)** | Giới thiệu hệ sinh thái F&B, Poster **Không Giá**, Hướng dẫn (`guides.html`), Form đăng ký tư vấn/dùng thử (`POST /api/cs/public_lead`). **Chặn `404` đối với `/banggia*`; không trả đơn giá/giỏ hàng trong `content.js` hay `/api/public/content`.** |
| **`ops.cybernexus.cloud`** | **Master Command Center (Sau Login + 2FA)** | Cổng điều hành nội bộ: Quản lý Cửa hàng, Đại lý, Điều phối CSKH (`cs-leads`), **Bảng giá 5 gói, Báo giá HaaS, Hợp đồng/Biểu mẫu có giá**, Cụm Local↔VPS, CMS, Theme/i18n Studio. |
| **`partner.cybernexus.cloud`** | **Partner Portal (Sau Login + 2FA)** | Cổng dành riêng cho Đại lý: Xem giá chiết khấu theo hạng, Tạo quán & Cấp License Key, Ví ký quỹ, Tạo báo giá HaaS (khi được mở), Nhận khách CS chuyển. |
| **`api.cybernexus.cloud`** | **Machine-to-Machine API (Slave ↔ Master)** | Chỉ phục vụ thiết bị/quán POS (`/api/license/*`, `/api/updates/*`, `/api/slave/*`, `/api/billing/*`). Không phục vụ HTML hay form đăng nhập người dùng. |
| **`cybernexus.io.vn`** | **Tên miền Dự phòng & Backend phụ (Failover)** | Làm bản dự phòng khi `cybernexus.cloud` gặp sự cố hoặc tách endpoint backend/nội bộ riêng khi có nhu cầu. **Gắn `noindex` / `canonical` trỏ về `cybernexus.cloud`** để không tự cạnh tranh SEO, và áp dụng cùng quy tắc **khóa giá public**. |

---

## 2. Cơ Chế Bảo Mật Giá (Zero Public Pricing Guard)

- **Tầng Public (`cybernexus.cloud`, `cybernexus.io.vn`):**
  - Tuyệt đối **không hiển thị bảng giá, đơn giá thiết bị, giỏ hàng hay nút thanh toán trực tiếp** khi chưa có cờ mở khóa chủ động.
  - Reverse Proxy (`multisite_control`) chặn `/banggia` và `/banggia.html` trả `404`.
  - Mọi CTA trên trang public dẫn về **Form Đăng ký dùng thử / Liên hệ tư vấn** (`POST /api/cs/public_lead`).
- **Tầng Sau Đăng Nhập (`ops.cybernexus.cloud`, `partner.cybernexus.cloud`):**
  - Toàn bộ thông tin giá gói, đơn giá HaaS, tính chiết khấu, tạo báo giá PDF/A4 và hợp đồng chỉ tải được sau khi xác thực session hợp lệ (`sa_token` / `cn_partner_token`).

---

## 3. Các Hạng Mục Đã Hoàn Thành & Kiểm Chứng (20/12/2026)

1. **Bảo mật & Session Master (`master/src/master_handlers.cpp`, `main_master.cpp`):**
   - Lưu phiên `sa_sessions` vào SQLite (hạn 30 ngày), tự nạp lại sau khi restart server.
   - Sửa lỗ hổng `POST /api/super_admin?action=logout`: thu hồi token khỏi cả RAM (`g_saSessions`), SQLite (`sa_sessions`) và cookie trình duyệt.
   - Sinh `sa_token` bằng `RAND_bytes` (32 bytes hex) + `SameSite=Lax` (+ `Secure` trên HTTPS).
   - Gom hàm `registerMasterWebRoutes()` dùng chung cho HTTP `:8500` và HTTPS LAN `:8442`; chuyển hướng `/m`, `/super_admin_mobile`, `/super_admin_mobile.html` → `/super_admin`.
2. **Sửa lỗi & Dọn trùng lặp Frontend (`master/web/`):**
   - Sửa lỗi kẹt màn hình Preview ZIP khi tải & Share bộ cài trên iPhone PWA (`PartnerPortal.downloadFile` dùng `fetch` + `ReadableStream` + `navigator.share` / thanh nổi `_showReadyDownloadBanner`).
   - Dọn **78 hàm trùng lặp** (1.978 dòng code chết) trong `super_admin.js` và **74 chỗ gọi `.php`** di sản.
   - Xóa `super_admin_mobile.html`, đưa QR cài CA iPhone (`:8442`) vào `super_admin.html`.
   - Sửa tương phản Light Mode (`#stat-revenue-year` trên `super_admin.html`), bổ sung Light Mode phẳng (0 gradient) cho `partner.html` (Desktop & Mobile), và chặn gọi API `401` khi chưa đăng nhập trong `super_admin_cluster_guard.js`.
3. **Kiểm chứng:** `cybernexus_master.exe` build thành công; `python tools/pre_ota_check.py` **PASS 100%**; kiểm tra trực tiếp trên Chrome (`127.0.0.1:8500`) đạt **0 lỗi console** ở cả trạng thái đã/chưa đăng nhập và Dark/Light Mode.

---

## 4. Lộ Trình 4 Giai Đoạn Tiếp Theo

### Giai đoạn 1 — Chuẩn hóa Routing 2 Tên Miền & Khóa Giá Tầng Public (`multisite_control/` + `webroot/`)
- Cấu hình `cybernexus.cloud` làm domain canonical chính; `cybernexus.io.vn` chạy chế độ dự phòng (`noindex`, không chứa file rác `_backup/` hay file nội bộ).
- Gỡ bỏ `admin.html` và `cs.html` rời rạc khỏi cả 2 thư mục webroot public (quản trị nội dung & CSKH thực hiện thống nhất trong `ops.cybernexus.cloud`).
- Rà soát `multisite_control`, `index.html`, `content.js` và `/api/public/content` để đảm bảo **không lộ bảng giá, đơn giá, giỏ hàng** khi chưa bật cờ mở công khai.

### Giai đoạn 2 — Thống nhất Login & Design System Chuẩn Apple (`master/web/`)
- Đồng bộ 1 mẫu Login + 2FA + Quên mật khẩu chuẩn Apple cho cả `super_admin.html` (`ops`) và `partner.html` (`partner`).
- Chuyển các style modal (`.liquid-modal-overlay`) cần thiết sang `super_admin_apple.css`, sau đó gỡ bỏ hoàn toàn `liquid-glass.css` và `super_admin.css` gradient cũ.
- Gỡ vai trò `reseller` mô phỏng thừa khỏi `#saas-role-selector` của `super_admin.html`.

### Giai đoạn 3 — Hợp nhất Studio & Làm sạch Tài nguyên Nặng (`master/web/`)
- Nhúng `Theme Studio` (`theme_studio.html`) và `i18n Studio` (`i18n_studio.html`) thành tab/module chính thức trong `super_admin.html`, dùng chung `sa_token` session (bỏ ô dán tay Bearer Token / Gemini Key và bỏ gọi chéo `:8501`).
- Di chuyển `master/web/assets/banggia.html` (3.79 MB) ra khỏi luồng tải tĩnh mặc định, chỉ nạp theo nhu cầu sau khi đăng nhập.

### Giai đoạn 4 — Kiểm thử Toàn diện 2 Lớp (Static Gate + Live Verification)
- **Static Gate:** Chạy `python tools/pre_ota_check.py` đạt 100%.
- **Live Verification thực tế:**
  1. `cybernexus.cloud` (Public): SEO canonical chuẩn, gửi Lead đăng ký vào `ops` thành công, truy cập `/banggia*` hoặc API public không lộ giá.
  2. `ops.cybernexus.cloud` & `partner.cybernexus.cloud`: kiểm tra đủ **4 trạng thái Auth** (Login + 2FA, F5 giữ phiên, Restart server giữ phiên SQLite, Logout thu hồi token), **Dark/Light Mode** trên Desktop & Mobile, các chức năng giá/báo giá chỉ hiện sau Login.
  3. `api.cybernexus.cloud`: xác thực License & OTA Slave hoạt động bình thường.
