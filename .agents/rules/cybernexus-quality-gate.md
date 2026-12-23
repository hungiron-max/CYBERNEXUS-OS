---
trigger: always_on
---

# CyberNexus OS — Quy Tắc Chống Lỗi Chéo & Kiểm Tra Bắt Buộc

0. **Chỉ làm khi người dùng cho phép hoặc duyệt (Rule 0):**
   - Khi người dùng yêu cầu kiểm tra, phân tích, báo cáo, mô tả quy trình hoặc đề xuất, tuyệt đối chỉ đọc/kiểm tra và trả lời — **không tự ý sửa file, sửa DB, build hay deploy** cho đến khi người dùng xác nhận duyệt.
1. **Cấm tuyệt đối đoán mò — Đọc & Kiểm chứng thật trước khi trả lời hoặc sửa:**
   - **Cấm đoán mò** về hành vi công cụ, kết nối trình duyệt, đường dẫn, dữ liệu hay trạng thái giao diện: phải kiểm tra trực tiếp bằng công cụ thật (ví dụ gọi `list_pages` để biết Chrome đang gắn tới tab nào, đọc trực tiếp file đích, enum/schema có sẵn, và đường dẫn `.db`/service thật trên Local/VPS) trước khi kết luận hoặc viết code.
   - Khi kiểm tra modal/popup trên trình duyệt, bắt buộc kiểm tra **vị trí hiển thị thật trong viewport** (`getComputedStyle` + `getBoundingClientRect`), không chỉ kiểm tra tồn tại trong DOM.
   - Tuân thủ tuyệt đối `PROJECT_RULES.md`, ranh giới Master/Slave/Webroot, và bảng màu icon 10+1 chuẩn (không tự vẽ icon chữ thay logo `CN` gốc).
2. **Quét ảnh hưởng toàn cục (Impact Sweep):**
   - Khi bỏ hoặc đổi tên biến/mode/route, phải tìm hết mọi chỗ dùng liên quan trên cả frontend lẫn backend trước khi sửa.
   - Kiểm tra đồng bộ cả **Dark Mode** lẫn **Light Mode** (`html[data-theme="light"]`) trên tất cả màn hình dùng chung (`index.html`, `admin.html`, `order.html`, `kitchen.html`, `online_orders.html`, `attendance.html`, `staff_mobile.html`); Light Mode dùng nền phẳng tương phản rõ, **không dùng `linear-gradient` / `radial-gradient`**.
   - Component/layout mới viết bằng CSS thuần (`.cn-*` trong `admin.css` / `theme.css`); không dùng class Tailwind chưa có trong `app-tailwind.min.css`.
   - Khi sửa file `.js` hoặc `.css`, bắt buộc nâng `?v=` cache-buster ở các file `.html` nhúng chúng.
   - Khi tạo trang báo cáo/quản lý mockup giao diện mẫu, phải tạo và lưu file HTML mockup thật trong thư mục `mockups/` của dự án và nhúng trực tiếp, không chỉ lưu tạm trong `localStorage`.
3. **Sửa Auth / Session / FaceID / PIN phải kiểm tra đủ 4 trạng thái vòng đời:**
   - (a) Đăng nhập mới (PIN & FaceID), (b) Reload / F5 giữ phiên, (c) Hết phiên / server restart → đăng nhập lại (reset `#order-iframe` trong `/staff` nếu kẹt `/login` hoặc `index.html`), (d) Tan ca / đăng xuất → xóa cookie + `localStorage` + dừng polling/chuông.
4. **Cổng kiểm tra 2 lớp bắt buộc trước khi báo xong hoặc phát hành OTA:**
   - **Static Gate:** Luôn chạy `python tools/pre_ota_check.py` (JS syntax, JSON locales, Light Mode gradient, `.cn-*`, schema `qa_tracker_data.js`, `?v=` cache-buster, bảo mật trang public) — bắt buộc pass 100%; không chạy `tools/release_ota.py --publish` nếu chưa pass.
   - **Live Verification (Bắt buộc có bằng chứng):** Sau khi build/deploy/restart, phải test trực tiếp luồng/API/giao diện đang chạy thật bằng dữ liệu thật và **in kèm kết quả test thực tế** trong báo cáo hoàn tất; không chỉ dừng ở `node --check` hay `build OK`.

5. **Tên miền, Khóa Giá Public & Chuẩn Kiến Trúc Master (`cybernexus.cloud`):**
   - **Phân vai tên miền:** `cybernexus.cloud` là website công khai chính (SEO, truyền thông, nhận Lead); `cybernexus.io.vn` chỉ dùng dự phòng / backend tùy nhu cầu (không tự cạnh tranh SEO).
   - **Cấm lộ Giá Public (Zero Public Pricing):** Tuyệt đối không hiển thị bảng giá, đơn giá, giỏ hàng hoặc mở `/banggia*` trên kênh truyền thông public khi chưa được mở khóa chủ động; mọi thông tin/thao tác liên quan đến giá chỉ hiển thị **sau 1 lớp Login** (`ops.cybernexus.cloud` hoặc `partner.cybernexus.cloud`).
   - **Master & Partner Auth/PWA:** `sa_sessions` phải lưu bền vững trong SQLite, sinh token bằng CSPRNG (`RAND_bytes`), gắn `SameSite=Lax`, và thu hồi token trên server ở cả `GET` lẫn `POST` logout. Tải file trên Partner iOS PWA dùng `fetch` → `Blob` → `navigator.share` (cấm điều hướng WebView bằng `<a href>`).
   - **Mobile Webapps & Chuẩn Mockup 1:1:** Dùng bản mobile standalone đã duyệt `master/web/super_admin_mobile.html` (`/m`) cho SuperAdmin và `slave/web/admin_mobile.html` (`/admin_mobile`) cho Chủ quán; dùng chung `registerMasterWebRoutes()` cho `:8500` và `:8442`. Khi anh duyệt mockup, bắt buộc bám sát bố cục 1:1 (số tab, loại control switch vs. checkbox, độ gọn mobile).
   - **Đường dẫn DB VPS & An toàn Hạ tầng:** DB thật của `multisite_server` trên VPS nằm tại `/var/www/webroot/multisite_control/data/multisite_registry.db` (không phải `/build/data/`). Giữ SSH port `24700` ở chế độ key-only (`00-cybernexus-hardening.conf`) + `fail2ban`; **không** đóng `8500/tcp` trên UFW khi Slave POS ngoài quán hoặc Dual-Master (`/api/cluster/*`) chưa chuyển hoàn toàn sang `https://api.cybernexus.cloud`.
   - **Chính sách Backup Dữ Liệu Bán Hàng (`cloud_sync_backup`):** Dữ liệu bán hàng của quán (`backups/` & `dr_backups/`) chỉ backup **theo yêu cầu (on-demand)**, tuyệt đối **không tự động upload định kỳ**. Module `cloud_sync_backup` phải tắt mặc định trong mọi `saas_plans`, `saas_tenants`, `fallbackMods` và default Slave; Partner không được cấp/mở (`HTTP 403`) — **chỉ duy nhất SuperAdmin** được mở.
   - **iOS Home Screen PWA Icon:** Icon `apple-touch-*.png` bắt buộc là PNG `180×180` **RGB đục (không kênh alpha/không viền trắng)**, dùng logo `CN` gốc đúng màu Brand Guard; tiêu đề ghim ngắn gọn (`CyberNexus`).

6. **Không Tự Ý Bật Module & Bắt Buộc Thông Báo Rõ (Cấm Treo Task):**
   - **Không tự ý bật/tắt module thay SuperAdmin:** Tuyệt đối không tự động thêm/xóa module (như `cloud_sync_backup`) vào `enabled_modules` / `blocked_modules` khi người dùng chỉ thao tác tính năng phụ thuộc. Việc cấp hoặc tắt module là quyền chủ động của SuperAdmin.
   - **Fail-Fast & Thông báo rõ mọi tình huống (Không để treo task):** Mọi API/luồng đẩy lệnh xuống quán hoặc tác vụ nền (`SYNC_DB_BACKUP`, `SYNC_THEME`, `sync_from_vps`, `toggle`, v.v.) bắt buộc kiểm tra điều kiện tiên quyết trước khi chạy hoặc đưa vào hàng đợi (module chưa bật, quán đang offline, thiếu URL/cấu hình, lỗi kết nối). Nếu không đủ điều kiện, phải **trả lỗi/thông báo rõ ràng ngay lập tức** (kèm lý do cụ thể để người dùng tự xử lý), tuyệt đối **không để task treo chờ timeout** hay thất bại im lặng.
