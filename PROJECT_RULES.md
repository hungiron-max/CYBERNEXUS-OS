# PROJECT_RULES.md — CyberNexus Workspace

## 0. Cổng Phê Duyệt Bắt Buộc (Approval Gate)

- **Chỉ được sửa code, build, hoặc deploy khi người dùng đã cho phép hoặc duyệt rõ ràng.**
- Khi người dùng yêu cầu *kiểm tra, phân tích, báo cáo, mô tả quy trình, hoặc đề xuất*, chỉ thực hiện đọc/kiểm tra (read-only) và trình bày đề xuất; **tuyệt đối không tự ý sửa file, ghi DB hay chạy build/deploy** trước khi người dùng xác nhận đồng ý.

## 1. Mục tiêu và phạm vi

Workspace có nhiều thành phần liên quan nhưng không nhất thiết dùng chung build hoặc runtime:

- `cybernexus-os/`: ứng dụng POS/backend C++17, gồm Master, Slave, mã dùng chung, plugin và giao diện web.
- `webroot/multisite_control/`: server và công cụ quản lý website đa miền viết bằng C++.
- `webroot/cybernexus.cloud/`: website giới thiệu và giao diện quản trị web.
- `webroot/hungtien.net/`: website doanh nghiệp và giao diện quản trị web.
- `crt/`, thư mục `data/`, uploads, database, release và backup có thể chứa dữ liệu vận hành, chứng chỉ hoặc artifacts; không mặc định xem chúng là mã nguồn.

Trước khi thay đổi, xác định đúng dự án, executable, luồng dữ liệu và cấu hình liên quan. Không giả định các thư mục trên cùng một ứng dụng hoặc có thể build bằng cùng một lệnh.

## 2. Nguyên tắc thay đổi

- Đọc mã nguồn, call sites và cấu hình liên quan trước khi sửa; dùng hành vi hiện tại làm cơ sở, không dựa riêng vào README.
- Thực hiện thay đổi nhỏ nhất đáp ứng yêu cầu. Không tái cấu trúc, đổi giao diện, schema hoặc API ngoài phạm vi nếu không cần thiết.
- Giữ tương thích API, định dạng dữ liệu, cấu hình, hành vi POS và quy trình vận hành hiện có, trừ khi yêu cầu nêu rõ cần thay đổi.
- Theo đúng phong cách, tên gọi, cấu trúc và helper sẵn có của từng thành phần.
- Không ghi đè, xóa hoặc hoàn tác thay đổi chưa được yêu cầu. Kiểm tra trạng thái Git trước khi thao tác và giữ nguyên các thay đổi không liên quan.
- Không tạo dependency, framework, abstraction hoặc file cấu hình mới nếu giải pháp hiện có đáp ứng được.
- Cập nhật tài liệu liên quan khi thay đổi hành vi, cấu hình, API, build hoặc vận hành.
- Báo rõ giả định, giới hạn và lỗi còn tồn tại; không tuyên bố đã kiểm thử nếu chưa chạy kiểm thử.

## 3. Quy ước theo thành phần

### C++ và backend

- Ưu tiên chuẩn C++ và cấu hình build mà dự án hiện dùng; kiểm tra CMake target tương ứng trước khi build.
- Giữ ranh giới giữa Master, Slave, shared code và plugin. Không đưa chức năng quản trị Master vào binary hoặc giao diện Slave nếu không được yêu cầu.
- Bảo đảm xử lý lỗi rõ ràng: không nuốt exception/lỗi I/O, không trả về kết quả thành công giả và không dùng fallback làm che lỗi.
- Với thay đổi đồng thời, tài nguyên hoặc vòng đời server, xem xét khóa, cleanup và shutdown theo pattern hiện có.
- Tránh thay schema database trực tiếp mà không xem xét tương thích dữ liệu cũ, đường nâng cấp và các truy vấn/call sites liên quan.

### Web, POS, KDS và admin UI

- Trước khi thêm thư viện/framework, xác nhận thành phần đó thực sự dùng thư viện ấy; ưu tiên HTML/CSS/JavaScript hiện có.
- Giữ giao diện phù hợp màn hình cảm ứng và thiết bị nhỏ; không làm hỏng luồng thu ngân, order, bếp/KDS hoặc hiển thị khách hàng.
- Không thay đổi tên API, cấu trúc request/response, session hoặc quyền truy cập mà không cập nhật tất cả call sites liên quan.
- Kiểm tra trạng thái loading, lỗi mạng, dữ liệu rỗng và phản hồi lỗi; tránh báo thành công khi thao tác chưa hoàn tất.
- Không đưa bí mật, token hoặc dữ liệu cá nhân vào HTML/JavaScript phía trình duyệt.
- Mọi thay đổi UI/CSS phải kiểm tra đồng thời cả **Dark Mode** và **Light Mode** (`html[data-theme="light"]`) trên tất cả các màn hình dùng chung (`index.html`, `admin.html`, `order.html`, `kitchen.html`, `online_orders.html`, `attendance.html`, `staff_mobile.html`); Light Mode dùng màu phẳng tương phản cao, không dùng gradient.
- Layout/component mới phải dùng CSS thuần (`.cn-*` trong `admin.css` / `theme.css`), không phụ thuộc class Tailwind chưa có trong `app-tailwind.min.css`.
- Mọi thay đổi Auth/Session/FaceID/PIN phải kiểm tra đủ 4 trạng thái vòng đời: đăng nhập mới, reload, hết phiên/restart rồi đăng nhập lại (bao gồm reset `#order-iframe` trên `/staff`), và tan ca/đăng xuất.

### Website và hệ thống đa miền

- Không giả định website tĩnh có backend riêng trong cùng thư mục; xác định server thực sự phục vụ route và API trước khi sửa.
- Bảo toàn cấu hình domain, đường dẫn nội dung, TLS/SNI và cách triển khai hiện hành.
- Khi thay đổi file tĩnh hoặc manifest integrity, kiểm tra quy trình sinh/cập nhật manifest và chữ ký tương ứng; không sửa chữ ký, khóa hoặc manifest tùy tiện.

## 4. Bảo mật và dữ liệu

- Không in, trích dẫn, commit hoặc sao chép mật khẩu, token, private key, chứng chỉ riêng, license key hay dữ liệu khách hàng.
- Không đưa nội dung từ database, file cấu hình bí mật, backup hoặc uploads vào báo cáo. Nếu phát hiện dữ liệu nhạy cảm, chỉ nêu tên/vị trí và che giá trị.
- Không đọc, thay thế, xóa hoặc tạo lại khóa/chứng chỉ đang dùng nếu chưa được yêu cầu rõ ràng.
- Xác thực và phân quyền ở backend cho mọi thao tác nhạy cảm; không coi việc ẩn nút trên giao diện là kiểm soát quyền.
- Kiểm tra đầu vào, quyền truy cập file, kích thước upload và các ranh giới tin cậy ở backend. Không ghép đường dẫn file từ input người dùng nếu chưa kiểm soát phạm vi.
- Không lưu mật khẩu dạng rõ hoặc dùng thuật toán hash không phù hợp. Không tự hạ cấp sang thuật toán yếu khi cơ chế bảo mật chính gặp lỗi.
- Không ghi log nội dung xác thực, thông tin thanh toán hoặc dữ liệu nhạy cảm.
- Không tắt xác minh chữ ký, TLS, license hoặc kiểm tra toàn vẹn để làm cho build/test “chạy được”.

## 5. Cấu hình, API và tích hợp

- Không hard-code thông tin xác thực, khóa API, URL nội bộ nhạy cảm hoặc dữ liệu khách hàng.
- Giữ cấu hình môi trường tách biệt với mã nguồn; dùng cơ chế cấu hình hiện có.
- Với tích hợp thanh toán, VietQR, webhook, thiết bị, tunnel hoặc dịch vụ cloud, kiểm tra xác thực, xác minh chữ ký, xử lý lặp và trạng thái lỗi.
- Thay đổi API phải giữ định dạng cũ nếu có thể; nếu cần breaking change, nêu rõ ảnh hưởng và cập nhật cả client lẫn server.
- Không gọi dịch vụ bên ngoài trong test nếu không cần thiết; dùng test cục bộ hoặc fixture phù hợp.

## 6. Kiểm thử và xác minh

Sau mỗi thay đổi:

1. Chọn kiểm tra nhỏ nhất nhưng trực tiếp xác minh hành vi vừa sửa.
2. Với C++, build đúng CMake target bị ảnh hưởng; không build hoặc publish toàn bộ nếu không cần.
3. Với backend/API, chạy test liên quan và kiểm tra phản hồi thành công lẫn lỗi.
4. Với UI, kiểm tra JavaScript/CSS/HTML liên quan và các luồng chính bị tác động; bắt buộc chạy `python tools/pre_ota_check.py` trước khi báo hoàn tất hoặc trước khi đóng gói OTA (`tools/release_ota.py` tự động gọi gate này và dừng nếu fail).
5. Với thay đổi schema hoặc dữ liệu, kiểm tra database sạch và đường nâng cấp tương thích khi phù hợp.
6. Không chạy target publish/release, cập nhật database vận hành hoặc khởi động dịch vụ có side effect nếu chưa được yêu cầu.
7. Báo chính xác lệnh đã chạy, kết quả và phần chưa thể xác minh.

## 7. Git và artifacts

- Không commit, amend, reset, checkout hoặc xóa file nếu chưa được yêu cầu.
- Không đưa executable, DLL, database, backup, uploads, log, cache hoặc file sinh tự động vào thay đổi nếu không cần thiết.
- Không xóa hay tái tạo dữ liệu vận hành để làm sạch workspace.
- Trước khi kết thúc, kiểm tra diff để xác nhận chỉ có thay đổi thuộc phạm vi yêu cầu.

## 8. Cách báo cáo hoàn tất

Tóm tắt ngắn gọn:

- Đã thay đổi gì và ở thành phần nào.
- Lý do hoặc hành vi được sửa.
- Kiểm thử/build đã chạy và kết quả.
- Rủi ro, giả định hoặc việc cần người dùng xác nhận (nếu có).

## 9. Quy tắc Đồng Bộ Dual-Master, Backup/Restore & Đặt Mã Chuẩn

### Đồng bộ Local ↔ VPS & Khóa Tự Nhiên (Natural Key)
- Tuyệt đối **không** đồng bộ dựa trên `id` tự tăng giữa Local và VPS.
- Mọi API đồng bộ (`push_reseller`, `push_tenant_policy`, `mirror_from_vps`) phải khớp bằng **khóa tự nhiên**:
  - Đại lý: `reseller_code` (fallback `login_username`)
  - Quán: `tenant_code`
  - Tài khoản: `username` (luôn giữ quan hệ **1-1** `username ↔ reseller_id` trong `saas_staff_users`, không để tồn tại dòng trùng lệch ID)
  - Lead CS: `lead_code`
- Không ghi đè nguyên file `cybernexus_master.db` từ Local lên VPS đang chạy live trừ khi dùng quy trình Restore có `Pre-Restore Snapshot` và xác nhận `RESTORE`.

### Quy tắc đặt mã chuẩn
- **Đại lý**: `DLxx` (2 chữ số `01–99`), chặn trùng `company_name` (không phân biệt hoa thường/khoảng trắng).
- **Quán trực tiếp CyberNexus**: `CN-xx` (`01–99`) hoặc theo chuỗi (2 chữ cái `AA`): `AA-xx`.
- **Quán qua Đại lý**: `DLxx-yy` (hoặc theo chuỗi: `DL<AA>-yy`).

### MySQL Local & Backup/Restore Dual-Format
- Cấp phát sẵn schema rỗng `cn_store_<mã_quán>` (`cn_lab_*` cho Lab) trên MySQL Local (`127.0.0.1:3306`) **không đồng nghĩa tự kéo dữ liệu từ quán về** — chỉ đồng bộ khi có lệnh gọi chủ động (`SYNC_DB_BACKUP`, On-Demand Only).
- Mỗi bản snapshot Master/VPS theo chuẩn **Dual-Format**: `sqlite/*.db` (bản gốc `.backup`) + `mysql/*.sql` (`utf8mb4`) + `manifest.json` (SHA-256 + `PRAGMA integrity_check` + đối soát số dòng).
- Mọi thao tác Restore (Chế độ A: từ `sqlite/*.db`; Chế độ B: từ MySQL Local → build `candidate.db` theo khung schema SQLite gốc → đẩy VPS) bắt buộc chạy `Pre-Restore Snapshot` + `integrity_check` + Atomic Swap (tự rollback nếu lỗi).

### Ranh giới Master (VPS + Local) vs Slave (Chỉ tại quán / OTA)
- `master/src/` và `slave/src/` tách biệt hoàn toàn: trên VPS không tồn tại Slave. Mỗi bên dùng header ngữ cảnh nội bộ riêng (`master_handler_ctx.hpp` và `slave_handler_ctx.hpp`).
- Khi deploy `cybernexus_master` lên VPS Linux, bắt buộc đồng bộ kèm `CMakeLists.txt` và toàn bộ các file `.cpp`/`.hpp` trong `master/src/`.
- Trước khi phát hành OTA Slave xuống quán đang vận hành, phải cập nhật `web_integrity.json` + ký số ECDSA P-256 qua `tools/release_ota.py` (tự gọi `tools/pre_ota_check.py`).
