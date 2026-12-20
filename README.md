# CyberNexus OS

CyberNexus OS là nền tảng POS và vận hành cửa hàng viết bằng C++17. Ứng dụng chính được chia thành dịch vụ **Master** trung tâm và dịch vụ **Slave** tại cửa hàng. Cả hai cung cấp giao diện web/API, dùng chung một số thành phần backend và có thể nạp các plugin native được hỗ trợ.

README này mô tả repository `cybernexus-os`. Thư mục `webroot` bên cạnh trong workspace chứa các website và máy chủ multisite riêng; các dự án đó không được build bằng cấu hình CMake của repository này.

## Kiến trúc

| Thành phần | Vai trò | Mã nguồn chính |
| --- | --- | --- |
| Master | Dịch vụ SaaS/SuperAdmin trung tâm, license, billing, quản trị tenant/cluster và cập nhật | `master/src/` |
| Slave | POS và vận hành tại cửa hàng: đơn hàng, sản phẩm, nhân viên, tài chính, KDS, thiết bị và tích hợp cục bộ | `slave/src/` |
| Backend dùng chung | Xác thực, truy cập cơ sở dữ liệu, phân tích request, nạp plugin và header dùng chung | `shared/` |
| Module native | Plugin Network QoS, media streaming và thanh toán thẻ | `modules/` |
| Launcher Windows | Control Center, Setup Stub và Vault Admin | `launcher/` |
| Giao diện trình duyệt | Trang quản trị Master và giao diện POS/KDS/admin phía cửa hàng | `master/web/`, `slave/web/` |
| QA và công cụ build | Kiểm tra API, tiện ích release, manifest toàn vẹn và tạo assets | `tests/`, `tools/`, `scripts/` |
| Tài liệu vận hành | Hướng dẫn tiếng Việt, tài liệu QA và nội dung sản phẩm | `docs/` |

Master và Slave được build thành hai executable riêng. Slave phục vụ POS/vận hành tại cửa hàng; chức năng chỉ dành cho Master không nên đưa vào ứng dụng Slave. SQLite được biên dịch từ mã nguồn dùng chung. Build Linux cần thêm OpenSSL và Threads.

## Yêu cầu

- CMake 3.15 trở lên.
- Trình biên dịch C11 và C++17.
- Windows: toolchain C++ tương thích (MSVC hoặc MinGW); resource và launcher riêng cho Windows được bật trên nền tảng này.
- Linux: CMake, toolchain C/C++, các gói phát triển OpenSSL và pthreads/Threads.
- Node.js nếu cần kiểm tra cú pháp JavaScript.
- Python 3 nếu cần chạy test hoặc tiện ích Python.

## Cấu hình và build

Chạy từ thư mục gốc repository:

```sh
cmake -S . -B build
cmake --build build --config Release --target cybernexus_master cybernexus_slave
```

Trên Linux, có thể chỉ định build type khi cấu hình:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target cybernexus_master cybernexus_slave
```

Các target khác trong CMake:

- `mod_network_qos`
- `mod_media_stream`
- `mod_card_payment`
- Trên Windows: `CyberNexus_Control_Center`, `CyberNexus_Control_Center_Master`, `CyberNexus_Setup_Stub`, `CyberNexus_Vault_Admin`
- Trên Windows: `publish_release`

Build plugin sẽ chạy bước hậu build để sao chép binary vào các thư mục runtime/release trong repository. Target `publish_release` sao chép executable và plugin đã build vào source tree. Chỉ chạy các target này khi chủ đích cập nhật những file đó; hãy xem lệnh trong CMake và kiểm tra `git status` trước.

`tools/build_release.py` là quy trình release riêng, dùng các đường dẫn phụ thuộc môi trường và có thể publish/deploy/rollback. Hãy xem các tùy chọn và cấu hình trước khi chạy. Không cần script này cho build CMake thông thường.

## Chạy Master và Slave

Ứng dụng tìm `config.json` ở một số vị trí gần executable, base directory hoặc thư mục làm việc hiện tại. Có thể chỉ định cấu hình bằng `--config`/`-c`, biến môi trường và tham số dòng lệnh. Tham số dòng lệnh được ưu tiên hơn biến môi trường và file cấu hình.

Các thiết lập phổ biến gồm bind host/port, thư mục web, uploads, đường dẫn database, mã tenant và URL Master. Cổng mặc định là **8500 cho Master** và **8501 cho Slave**. Bind host mặc định là `0.0.0.0`; cần cấu hình firewall và giới hạn truy cập phù hợp trước khi chạy trên máy có thể truy cập từ mạng.

Các tùy chọn cấu hình được hỗ trợ:

- Biến môi trường: `CYBERNEXUS_CONFIG_PATH`, `CYBERNEXUS_HOST`, `CYBERNEXUS_PORT`, `CYBERNEXUS_WEB_DIR`, `CYBERNEXUS_UPLOADS_DIR`, `CYBERNEXUS_DB_PATH`, `CYBERNEXUS_MASTER_URL`, `CYBERNEXUS_TENANT_CODE`.
- Tham số dòng lệnh: `-c`/`--config`, `-h`/`--host`, `-p`/`--port`, `-d`/`--database`, `-w`/`--web`, `-u`/`--uploads`, `-m`/`--master`.

Ví dụ chạy Slave với cấu hình thử nghiệm riêng:

```sh
./build/cybernexus_slave --config ./slave/config.json --host 127.0.0.1 --port 8501
```

Trên Windows, chạy executable tại vị trí output của generator/configuration CMake (thường là `build/Release/`). Không dùng database hoặc thông tin xác thực production để thử nghiệm cục bộ.

## Kiểm thử và xác minh

Repository hiện có các loại kiểm tra sau:

- `tests/verify_regression_v1.py` kiểm tra một số manifest chữ ký plugin và cú pháp JavaScript/script nhúng; đồng thời cần các file release tương ứng trong checkout.
- `tests/test_api_e2e.py` chạy executable Slave với database tạm và kiểm tra một số API cục bộ.
- `tests/verify_live_smoke.py` yêu cầu Master và Slave đang chạy tại cổng 8500 và 8501.
- `tests/run_full_scenario_matrix.py` chạy các kịch bản đơn hàng/vận hành với Slave đang hoạt động; cần dùng dịch vụ và database thử nghiệm riêng vì test có thể ghi dữ liệu.

Có thể chạy kiểm tra cục bộ từ thư mục gốc:

```sh
python tests/verify_regression_v1.py
python tests/test_api_e2e.py
```

API E2E cần có executable Slave tương thích đã build. Live smoke và scenario matrix yêu cầu các dịch vụ tương ứng; không kết nối chúng tới production. Một số kiểm tra phụ thuộc artifact release hoặc plugin đã ký, nên lỗi có thể do thiếu fixture/artifact chứ không nhất thiết là lỗi biên dịch mã nguồn.

## Cấu trúc repository

```text
.
├── CMakeLists.txt
├── docs/
├── launcher/
├── master/
│   ├── src/
│   └── web/
├── modules/
├── scripts/
├── shared/
│   ├── include/
│   └── src/
├── slave/
│   ├── src/
│   └── web/
├── tests/
└── tools/
```

Checkout có thể chứa thêm build output, gói release, database, uploads, backup, manifest được sinh tự động và binary đã biên dịch. Đây là dữ liệu vận hành/artifact, không phải nguồn chuẩn; không sửa hoặc publish chúng trừ khi yêu cầu công việc cần đến.

## Lưu ý bảo mật và vận hành

- Không đưa thông tin xác thực, khóa ký, private TLS key, dữ liệu license hoặc dữ liệu khách hàng vào source control hay log.
- Coi `config.json`, database, backup, uploads và chứng chỉ trong checkout là dữ liệu có thể nhạy cảm; không sao chép nội dung của chúng vào ticket hoặc tài liệu.
- Dùng database và tài khoản thử nghiệm cho phát triển và kiểm thử tự động.
- Không mở Master, Slave hoặc endpoint quản trị ra Internet nếu chưa rà soát xác thực, kiểm soát mạng và cấu hình triển khai.
- Thay đổi browser assets có thể cần sinh lại và ký manifest toàn vẹn web tương ứng. Tuân theo quy trình hiện có; không vô hiệu hóa bước kiểm tra toàn vẹn/chữ ký.
- Kiểm tra `git status` trước và sau khi build. Bước hậu build của plugin và công cụ release có thể sửa file bên ngoài build directory.

## Các dự án liên quan trong workspace

Các dự án sau nằm trong thư mục `webroot` bên cạnh và không thuộc CMake build của repository này:

- `../webroot/multisite_control/` — server multisite và Control Center viết bằng C++.
- `../webroot/cybernexus.cloud/` — website giới thiệu và giao diện quản trị CyberNexus.
- `../webroot/hungtien.net/` — website HUNG TIEN Engineering và giao diện quản trị.

Kiểm tra source và hướng dẫn riêng của từng dự án trước khi build/triển khai. Không mặc định thư mục frontend của một website cũng chứa backend server.
