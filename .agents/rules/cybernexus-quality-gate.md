---
trigger: always_on
---

# CyberNexus OS — Quy Tắc Chống Lỗi Chéo & Kiểm Tra Bắt Buộc

0. **Chỉ làm khi người dùng cho phép hoặc duyệt (Rule 0):**
   - Khi người dùng yêu cầu kiểm tra, phân tích, báo cáo, mô tả quy trình hoặc đề xuất, tuyệt đối chỉ đọc/kiểm tra và trả lời — **không tự ý sửa file, sửa DB, build hay deploy** cho đến khi người dùng xác nhận duyệt.
1. **Đọc thật trước khi sửa — Cấm tự bịa từ trí nhớ:**
   - Phải đọc trực tiếp file đích, enum/schema có sẵn (ví dụ bảng giá trị hợp lệ trong `13_BANG_THEO_DOI_KHUYET_TAT.html` cho `qa_tracker_data.js`), và đường dẫn `.db`/service thật trên Local/VPS trước khi viết code.
   - Tuân thủ tuyệt đối `PROJECT_RULES.md`, ranh giới Master/Slave/Webroot, và bảng màu icon 10+1 chuẩn (không tự vẽ icon chữ thay logo `CN` gốc).
2. **Quét ảnh hưởng toàn cục (Impact Sweep):**
   - Khi bỏ hoặc đổi tên biến/mode/route, phải tìm hết mọi chỗ dùng liên quan trên cả frontend lẫn backend trước khi sửa.
   - Kiểm tra đồng bộ cả **Dark Mode** lẫn **Light Mode** (`html[data-theme="light"]`) trên tất cả màn hình dùng chung (`index.html`, `admin.html`, `order.html`, `kitchen.html`, `online_orders.html`, `attendance.html`, `staff_mobile.html`); Light Mode dùng nền phẳng tương phản rõ, **không dùng `linear-gradient` / `radial-gradient`**.
   - Component/layout mới viết bằng CSS thuần (`.cn-*` trong `admin.css` / `theme.css`); không dùng class Tailwind chưa có trong `app-tailwind.min.css`.
   - Khi sửa file `.js` hoặc `.css`, bắt buộc nâng `?v=` cache-buster ở các file `.html` nhúng chúng.
3. **Sửa Auth / Session / FaceID / PIN phải kiểm tra đủ 4 trạng thái vòng đời:**
   - (a) Đăng nhập mới (PIN & FaceID), (b) Reload / F5 giữ phiên, (c) Hết phiên / server restart → đăng nhập lại (reset `#order-iframe` trong `/staff` nếu kẹt `/login` hoặc `index.html`), (d) Tan ca / đăng xuất → xóa cookie + `localStorage` + dừng polling/chuông.
4. **Cổng kiểm tra 2 lớp bắt buộc trước khi báo xong hoặc phát hành OTA:**
   - **Static Gate:** Luôn chạy `python tools/pre_ota_check.py` (JS syntax, JSON locales, Light Mode gradient, `.cn-*`, schema `qa_tracker_data.js`, `?v=` cache-buster, bảo mật trang public) — bắt buộc pass 100%; không chạy `tools/release_ota.py --publish` nếu chưa pass.
   - **Live Verification (Bắt buộc có bằng chứng):** Sau khi build/deploy/restart, phải test trực tiếp luồng/API/giao diện đang chạy thật bằng dữ liệu thật và **in kèm kết quả test thực tế** trong báo cáo hoàn tất; không chỉ dừng ở `node --check` hay `build OK`.

5. **Tên miền, Khóa Giá Public & Chuẩn Kiến Trúc Master (`cybernexus.cloud`):**
   - **Phân vai tên miền:** `cybernexus.cloud` là website công khai chính (SEO, truyền thông, nhận Lead); `cybernexus.io.vn` chỉ dùng dự phòng / backend tùy nhu cầu (không tự cạnh tranh SEO).
   - **Cấm lộ Giá Public (Zero Public Pricing):** Tuyệt đối không hiển thị bảng giá, đơn giá, giỏ hàng hoặc mở `/banggia*` trên kênh truyền thông public khi chưa được mở khóa chủ động; mọi thông tin/thao tác liên quan đến giá chỉ hiển thị **sau 1 lớp Login** (`ops.cybernexus.cloud` hoặc `partner.cybernexus.cloud`).
   - **Master & Partner Auth/PWA:** `sa_sessions` phải lưu bền vững trong SQLite, sinh token bằng CSPRNG (`RAND_bytes`), gắn `SameSite=Lax`, và thu hồi token trên server ở cả `GET` lẫn `POST` logout. Tải file trên Partner iOS PWA dùng `fetch` → `Blob` → `navigator.share` (cấm điều hướng WebView bằng `<a href>`).
   - **1 Responsive App:** Không tách `super_admin_mobile.html` riêng; dùng chung `super_admin.html` + `super_admin_mobile.css` và `registerMasterWebRoutes()` cho cả `:8500` và `:8442`.
   - **Đường dẫn DB VPS & An toàn Hạ tầng:** DB thật của `multisite_server` trên VPS nằm tại `/var/www/webroot/multisite_control/data/multisite_registry.db` (không phải `/build/data/`). Giữ SSH port `24700` ở chế độ key-only (`00-cybernexus-hardening.conf`) + `fail2ban`; **không** đóng `8500/tcp` trên UFW khi Slave POS ngoài quán hoặc Dual-Master (`/api/cluster/*`) chưa chuyển hoàn toàn sang `https://api.cybernexus.cloud`.
