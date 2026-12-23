window.QA_ARCH_CODEBASE = {
 "generated": "21/12/2026 19:29",
 "arch": {
  "overview": {
   "version": "v2.5.0",
   "ota": "v2026.12.18.02",
   "summary": "CyberNexus OS là hệ sinh thái quản trị không gian số F&B theo kiến trúc Vi hạt nhân C++17 (Offline-First tại quán + điều hành tập trung từ Master SaaS), hợp nhất POS/KDS/Chấm công + WiFi Marketing & Router QoS + Media Server & Smart Jukebox.",
   "pillars": [
    {
     "title": "Host Core Master (:8500)",
     "desc": "cybernexus_master.exe — Điều hành chuỗi quán, cấp phép 18 modules ECDSA P-256, SOP-09 đóng gói 1-Click, Đại lý 4 hạng & Ví ký quỹ, Master AI Vault Zero-Exposure, Self-Billing VietQR và Kho bản vá OTA."
    },
    {
     "title": "Host Core Slave (:8501)",
     "desc": "cybernexus_slave.exe — Chạy 100% Offline trên SQLite 3 WAL (42 bảng), phục vụ 10 màn hình Web (POS, Admin 11 tab, KDS, Order, QR Khách, Online, Chấm công HR-11, WiFi, I18N Studio) mà không chứa mã SuperAdmin."
    },
    {
     "title": "3 Plugin DLL Động (.sig v2)",
     "desc": "Nạp qua IModulePlugin + PluginManager sau khi kiểm chứng chữ ký ECDSA-P256-SHA256: libmod_media_stream.dll, libmod_network_qos.dll, libmod_card_payment.dll (đã gỡ 2 DLL thừa mod_pos_core & mod_finance_admin ở ARCH-01)."
    },
    {
     "title": "4 Ứng Dụng Desktop Windows GUI",
     "desc": "CyberNexus_Control_Center.exe (Master & Slave Tray App — không cửa sổ CMD đen), CyberNexus_Setup_Stub.exe (Cài đặt 1-Click SOP-09), CyberNexus_Vault_Admin.exe (Cứu hộ nội bộ)."
    }
   ],
   "event_bus": [
    {
     "event": "ORDER_PAID",
     "pub": "Slave Host Core (slave_handlers.cpp)",
     "sub": "libmod_network_qos.dll",
     "desc": "Hóa đơn hợp lệ có thể dùng mã hóa đơn mở khóa phiên WiFi VIP dài hạn trên wifi.html."
    },
    {
     "event": "ORDER_CREATED / RUSH",
     "pub": "Slave Host Core",
     "sub": "KDS & Order UI + Audio Ducking",
     "desc": "Bắn cảnh báo đơn mới/hối bếp, tự hạ nhạc nền Jukebox khi bật Auto Audio Ducking."
    },
    {
     "event": "SONG_REQUESTED / VOTE",
     "pub": "Customer QR / POS / Admin",
     "sub": "libmod_media_stream.dll",
     "desc": "Kiểm tra cooldown chống spam theo bàn, cập nhật hàng đợi ưu tiên & phát đồng bộ qua Leader Election."
    },
    {
     "event": "SYSTEM_UPDATE / RESET_PIN",
     "pub": "Master Tunnel (master_tunnel.h)",
     "sub": "Slave Tunnel & Control Center",
     "desc": "Đẩy bản vá OTA theo phiên bản chỉ định hoặc lệnh tạo lại file DEFAULT_OWNER_PIN.txt từ xa."
    },
    {
     "event": "IPS_ABNORMAL_TRAFFIC",
     "pub": "Slave Host Core (Smart IPS / POS Block Spammer)",
     "sub": "libmod_network_qos.dll",
     "desc": "Tự động đá rớt (kick-sta bậc 2) hoặc Ban MAC (block-sta bậc 3) trên UniFi khi phát hiện HTTP Flood, WAF Probe hoặc chặn Spammer QR."
    }
   ]
  },
  "security": {
   "algo": "ECDSA P-256 + SHA-256 (Windows CNG — shared/include/license_crypto.hpp)",
   "points": [
    {
     "name": "Ký số Plugin DLL v2 (--sign-dll)",
     "detail": "Chạy cybernexus_master.exe --sign-dll <file.dll> để tính SHA-256 và ký bằng khóa bí mật ECDSA P-256, sinh tệp .dll.sig v2 (algorithm, key_fingerprint, sha256, ecdsa_sig, version: 2). Slave từ chối nạp mọi DLL sai dù chỉ 1 byte."
    },
    {
     "name": "Khóa Phần Cứng (Hardware Node-Lock)",
     "detail": "Ràng buộc License Key (CBNX-XXXX-XXXX-XXXX-XXXX) với Machine ID phần cứng máy quán. Khi quán đổi máy tính, kỹ thuật bấm Reset Hardware Lock trên Master rồi kích hoạt lại."
    },
    {
     "name": "Chống Sửa Tay local_license_cache (ARCH-04)",
     "detail": "Chữ ký ECDSA bảo vệ đồng thời 6 trường cốt lõi (license_key, machine_id, expire_date, subscription_status, enabled_modules, blocked_modules). Sửa tay SQLite lập tức kích hoạt lỗi 403 LICENSE_SIGNATURE_TAMPERED."
    },
    {
     "name": "Chống Lùi Đồng Hồ & Ân Hạn Offline",
     "detail": "Theo dõi mốc thời gian đơn điệu (last_seen_monotonic) chống lùi ngày hệ thống; cho phép quán bán hàng liên tục khi mất mạng WAN trong số ngày ân hạn (Grace Days) do Master cấu hình."
    },
    {
     "name": "Toàn Vẹn Mã Web (web_integrity.json)",
     "detail": "Mỗi file HTML/JS/CSS trong web/ có mã băm SHA-256 trong web_integrity.json; Control Center và /api/system/integrity phát hiện ngay mọi file bị sửa/thiếu trái phép."
    },
    {
     "name": "Chống Brute-Force & Spam QR (SEC-16)",
     "detail": "Khóa tạm HTTP 429 khi nhập sai mật khẩu/PIN liên tiếp (login_attempts); chặn IP/SĐT spam đơn QR vào qr_blacklist; chống gửi trùng đơn bằng idempotency_key."
    }
   ]
  },
  "business_ai": {
   "pillars": [
    {
     "name": "18 Modules Bản Quyền Linh Hoạt",
     "detail": "Bật/tắt hoặc Chặn (BLOCK) độc lập từng tính năng theo quán trên Master (pos_core, kitchen_kds, waiter_mobile, qr_table_order, online_orders, advertising_promotions, promo_voucher_engine, finance_reports, inventory_recipes, staff_shifts, staff_kpi, mod_media_stream, mod_network_qos, mod_card_payment, ai_dish_studio, cloud_sync_backup...)."
    },
    {
     "name": "Kênh Đại Lý 4 Hạng & Ví Ký Quỹ",
     "detail": "Đồng (15%), Bạc (25%), Vàng (40%), Kim Cương (55%). Nạp tiền vào ví ký quỹ (saas_reseller_wallet_logs), cấp License Key tự động tính giá sau chiết khấu và trừ ví nguyên tử."
    },
    {
     "name": "Self-Billing VietQR 24/7",
     "detail": "Chủ quán tự gia hạn gói hoặc mua thêm AI Credit ngay trên Slave Admin (modal-store-billing) qua mã VietQR SVG động; Webhook ngân hàng tự đối soát hoặc Kế toán duyệt tay."
    },
    {
     "name": "Master AI Vault (Zero-Exposure Proxy)",
     "detail": "API Key Google Gemini chỉ lưu duy nhất trên Master (master_ai_keys), tuyệt đối không gửi xuống máy quán. Hỗ trợ đa key xoay vòng ưu tiên và tính phí theo AI Credit (chỉ trừ khi gọi thành công): OCR hóa đơn = 1cr, Tạo ảnh món = 2cr, Tạo slide quảng cáo = 3cr."
    }
   ],
   "ai_real": [
    "AI Copilot Dashboard (Admin Slave): Hỏi đáp doanh thu, món bán chạy, gợi ý nhập kho & kiểm tra bất thường.",
    "AI OCR Nhập Kho 3 Cách (modal-smart-import): Chụp Camera hoặc tải ảnh hóa đơn giấy để Gemini bóc tách mặt hàng/số lượng/đơn giá (1 credit).",
    "AI Tạo Ảnh Món Ăn 4:3 + Smart Menu Studio (0 AI Token tìm ảnh thật + 2 credit nếu tạo ảnh AI).",
    "AI Tạo Slide / Banner Quảng Cáo (Admin › Cài Đặt › Studio Quảng Cáo — 3 credit).",
    "AI Dịch Đa Ngôn Ngữ Tự Động trong I18N Studio (/api/i18n/ai-translate — hỗ trợ ~4.800 chuỗi VI/EN)."
   ],
   "ai_future": [
    "Bot Zalo tự động gửi báo cáo doanh thu (hiện đã hỗ trợ Telegram Bot).",
    "AI phân tích lưu lượng Router chống torrent/DDoS tự động (mod_ai_netshield).",
    "AI lọc ca từ bài hát tự động theo thời gian thực khi khách yêu cầu Jukebox."
   ]
  },
  "media_dsp": {
   "features_v25": [
    "Streaming nội bộ Offline 100% chuẩn HTTP Range 206 Partial Content + bảo mật HMAC-SHA256 Ticket chống cào trộm kho nhạc.",
    "10-Band DSP Mastering Equalizer (31Hz, 62Hz, 125Hz, 250Hz, 500Hz, 1kHz, 2kHz, 4kHz, 8kHz, 16kHz) + Preamp + 15 Preset + đồ thị sóng âm động + Auto Audio Ducking.",
    "Nhập nhạc từ YouTube, Nghe thử, Tải về lưu Offline vĩnh viễn trên ổ cứng và nút Cập nhật yt-dlp trực tiếp ngay trên web (admin_media_dsp.js).",
    "Audio Engine đa tab (jukebox-engine.js) dùng BroadcastChannel + Leader Election chống phát chồng 2 loa khi mở nhiều tab, tự dừng sạch khi đăng xuất.",
    "POS Mini Jukebox (pos-jukebox.js) tích hợp ngay trên thanh tiêu đề màn hình Thu ngân + Lịch phát nhạc tự động theo khung giờ + Tự phân loại thể loại (auto_classify).",
    "Khách quét QR bàn (customer.html) xem bài đang phát, yêu cầu bài, bình chọn (Vote) kèm luật chống spam Cooldown theo bàn."
   ],
   "eq_bands": [
    [
     "31 Hz",
     "Sub-Bass Sâu",
     "Độ rung trầm uy lực cho nhạc EDM, Gaming tối"
    ],
    [
     "62 Hz",
     "Bass Trầm",
     "Lực nảy trống kick drum"
    ],
    [
     "125 Hz",
     "Upper Bass",
     "Độ dày đàn bass, sự ấm cúng"
    ],
    [
     "250 Hz",
     "Low-Mid",
     "Độ ấm giọng nam & guitar thùng"
    ],
    [
     "500 Hz",
     "Mid Trung Tâm",
     "Sự tự nhiên giọng hát Vocal, piano"
    ],
    [
     "1 kHz",
     "High-Mid",
     "Độ nổi lời bài hát trong quán đông"
    ],
    [
     "2 kHz",
     "Upper-Mid",
     "Độ sắc nét nhạc cụ (tránh đẩy quá gây chói)"
    ],
    [
     "4 kHz",
     "Presence",
     "Độ mở sân khấu âm thanh"
    ],
    [
     "8 kHz",
     "Treble Sáng",
     "Tiếng hi-hat, cymbal bay bổng"
    ],
    [
     "16 kHz",
     "Air / Siêu Tép",
     "Độ tơi xốp, thoáng đãng không gian"
    ]
   ]
  },
  "sop09": {
   "steps": [
    {
     "step": "1. Tạo Quán & Hồ Sơ Pháp Lý (Sales)",
     "detail": "Trên Master (/super_admin.html) tạo Tenant mới (Mã quán, MST/CCCD, gói cước, logo) → tự sinh License Key CBNX + PIN 6 số mặc định. Xuất hợp đồng tự điền biến từ tab Biểu Mẫu & Hợp Đồng và upload bản ký vào modal SOP-09."
    },
    {
     "step": "2. Xác Nhận Thương Mại (Finance / Sales)",
     "detail": "Kế toán bấm Xác nhận đã thu tiền (hoặc Sales bật Dùng thử 7 ngày, hoặc SuperAdmin cấp Workflow Override) để mở khóa nút Đóng gói."
    },
    {
     "step": "3. Đóng Gói 1-Click (Tech)",
     "detail": "Trong modal SOP-09 bấm Tạo Gói Cài Đặt → Master tự build bộ cài CyberNexus_POS_Setup_<CODE>.exe (dùng CyberNexus_Setup_Stub.exe) nhúng sẵn License Key, URL Master, 3/3 DLL đã ký .sig v2, web_integrity.json và DEFAULT_OWNER_PIN.txt."
    },
    {
     "step": "4. Cài Đặt & Kích Hoạt Tại Quán",
     "detail": "Chạy file Setup .EXE (tự dừng bản cũ, tự mở Firewall 8501, tạo Shortcut & chạy CyberNexus_Control_Center.exe không hiện CMD đen). Đăng nhập lần đầu bằng PIN trong DEFAULT_OWNER_PIN.txt → bắt buộc đổi PIN 6 số mới → Kết nối Master WAN & Kích hoạt License."
    },
    {
     "step": "5. Nghiệm Thu Chuẩn v2.5.0 (Control Center)",
     "detail": "Bấm \"Kiểm tra Port & Code\" trên Control Center xác nhận 4 tiêu chí xanh: Port 8501 OK · 3/3 DLL .sig ECDSA v2 hợp lệ (libmod_card_payment, libmod_media_stream, libmod_network_qos) · Web SHA-256 0 file lỗi · SQLite OK."
    },
    {
     "step": "6. Bảo Trì, Reset PIN & Cứu Hộ",
     "detail": "Chủ quán quên PIN → đối chiếu email → Master bấm Reset PIN 6 số → Control Center hiện chấm xanh mở lại file PIN. Khôi phục khẩn cấp nội bộ dùng CyberNexus_Vault_Admin.exe (bảo vệ bằng vault_admin.key)."
    }
   ],
   "troubleshoot": [
    [
     "Machine ID không khớp / LICENSE_SIGNATURE_TAMPERED",
     "Quán đổi máy/cài lại Windows hoặc sửa tay SQLite",
     "Master bấm Reset Hardware Lock → Slave kích hoạt lại"
    ],
    [
     "Đụng Port 8500 / 8501 khi khởi chạy",
     "Tiến trình cũ treo hoặc ứng dụng khác chiếm cổng",
     "Control Center → Kiểm tra Port & Code → Giải phóng Port → Khởi chạy"
    ],
    [
     "Quét QR bàn ra localhost",
     "Chưa chọn card mạng IP LAN vật lý",
     "Slave Admin › Cài Đặt › Quán & Slide → chọn IP LAN thật → Lưu & in lại QR"
    ],
    [
     "Báo lỗi sai chữ ký .sig hoặc Web SHA-256",
     "Sửa nhầm file web hoặc thiếu file .dll.sig",
     "Bấm Kiểm tra Update trên Control Center để đồng bộ bản chuẩn"
    ],
    [
     "Quán ngoài mạng báo Offline",
     "Chưa mở Port 8500 WAN / CGNAT / DNS có bản ghi IPv6 AAAA",
     "Mở Port Forward 8500 TCP, kiểm IP Public thật, xóa bản ghi DNS AAAA"
    ],
    [
     "CSDL SQLite malformed / locked",
     "Cúp điện đột ngột hoặc 2 tiến trình cùng mở DB",
     "Dừng trên Control Center → kiểm tra quick_check → khôi phục backup / Vault Admin"
    ]
   ]
  },
  "restore_points": [
   {
    "ver": "v2.5.0",
    "ota": "2026.11.22.04",
    "tag": "v2.5.0",
    "branch": "restore/v2.5",
    "current": true,
    "notes": "Hoàn thiện 90/90 QA: Kiến trúc Offline-First + 3 DLL ký ECDSA P-256 CNG v2 (ARCH-01/SEC-10), Chống sửa tay local_license_cache 6 trường, I18N Studio đa ngôn ngữ (~4.800 chuỗi + AI Dịch), Bảng ca Real-Time HR-11 + Hikvision, Thanh toán/Két tiền/Chống spam QR, Sổ tay Slave & Master tương tác."
   },
   {
    "ver": "v2.3b",
    "ota": "2026.11.20.5",
    "tag": "v2.3b",
    "branch": "restore/v2.3b",
    "current": false,
    "notes": "OTA 6 bước an toàn trên Control Center (Active Orders Guard, SHA-256, Auto-Rollback), ẩn triệt để module chưa cấp phép, đồng bộ thương hiệu 1 nguồn store_brand.js, gói Setup 1-Click."
   },
   {
    "ver": "v2.0.0",
    "ota": "2026.11.16.21",
    "tag": "v2.0.0",
    "branch": "restore/v2.0",
    "current": false,
    "notes": "Kiến trúc DLL + .sig v1, giao diện WiFi Marketing Mobile-First (wifi_portal.css), giới hạn hàng đợi Jukebox 5 bài & chống vote trùng IP."
   },
   {
    "ver": "v1.3.0",
    "ota": "2026.11.16.20",
    "tag": "v1.3.0",
    "branch": "restore/v1.3",
    "current": false,
    "notes": "Bảo mật Auth cho /api/settings, bỏ PIN hardcode 9999, bật CSP & Security Headers, tách admin.js thành các module riêng."
   },
   {
    "ver": "v1.2.0",
    "ota": "2026.11.16.19",
    "tag": "v1.2.0",
    "branch": "restore/v1.2",
    "current": false,
    "notes": "Tách CSS/JS, WiFi Marketing cơ bản, Router QoS MikroTik/EdgeRouter, AI Copilot, Lịch phát nhạc theo giờ, SLA/KPI & đánh giá Sao."
   }
  ],
  "hybrid_network": {
   "title": "Kiến Trúc Mạng Hybrid Dual-Plane (EdgeRouter X + UniFi OS Server + CyberNexus POS)",
   "ota": "v2026.11.23.12",
   "summary": "Mô hình phân vai chuẩn doanh nghiệp cho quán F&B: EdgeRouter X đảm nhiệm tầng định tuyến L3/L4, Firewall chính xác từng Port, Smart Queue (FQ-CoDel) và Safe WiFi DNS; UniFi OS Server + UniFi AP đảm nhiệm tầng sóng L2, L2 Client Isolation và điều khiển phiên từng thiết bị theo MAC; CyberNexus POS Slave (libmod_network_qos.dll) là trung tâm điều phối 1 chạm, hợp nhất danh sách LAN/WiFi, giám sát NOC và kích hoạt Smart IPS 3 bậc.",
   "devices": [
    {
     "name": "1. Router EdgeRouter X (Gateway L3/L4)",
     "layer": "Lớp Mạng L3 / L4 (WAN & LAN Gateway)",
     "ip_port": "172.16.0.1 • SSH :22",
     "role": "Cổng An Ninh Tổng, Định Tuyến VLAN & Điều Phối Băng Thông WAN",
     "functions": [
      "Quản lý đường truyền Internet (hỗ trợ Dual-WAN Failover tự chuyển mạch < 5s khi rớt mạng chính).",
      "Phân tách 2 phân mạng độc lập: VLAN 10 (Nội bộ / POS / Máy in / Camera) và VLAN 20 (WiFi Khách).",
      "Thực thi Firewall L3/L4 (GUEST_IN / GUEST_LOCAL) chính xác tới từng Port: CHỈ mở duy nhất TCP <POS_IP>:8501 cho khách gọi món QR; KHÓA CHẾT RDP :3389, SMB :445, UniFi :11443 ngay trên máy chủ POS và DROP toàn bộ RFC1918 (10/8, 172.16/12, 192.168/16).",
      "Smart Queue (FQ-CoDel): Dành ưu tiên băng thông tối cao (25–30%) cho Máy chủ POS, thanh toán VietQR và Master Tunnel — giờ cao điểm 50 khách xem video vẫn tính tiền < 50ms.",
      "Lọc nội dung DNS (Safe WiFi: Cloudflare 1.1.1.2 / 1.1.1.3 Family / AdGuard) + chống treo bảng NAT (Connection Limit 150 phiên/khách).",
      "Cấp phát IP (DHCP Server) và đồng bộ danh sách thiết bị LAN dây (máy in, camera, PC) về CyberNexus."
     ]
    },
    {
     "name": "2. UniFi OS Server (Bộ Não Quản Trị WiFi)",
     "layer": "Lớp Điều Khiển WiFi (Management Plane)",
     "ip_port": "172.16.38.119 • HTTPS API :11443",
     "role": "Điều Khiển Phiên Khách Theo MAC & Thu Thập Telemetry Sóng",
     "functions": [
      "Cung cấp REST API (/api/auth/login, /proxy/network/api/s/default/*) có Session Cookie Cache 15 phút trên CyberNexus (chấm dứt triệt để HTTP 429).",
      "Thực thi lệnh tức thì theo từng địa chỉ MAC: Cấp VIP (authorize-guest 180 phút), Ghim Nội bộ ∞ (525600 phút = 1 năm không giới hạn), Ngắt mềm (unauthorize-guest + kick-sta, không Ban), Chặn cứng / Mở chặn (block-sta / unblock-sta).",
      "Đẩy chính sách Guest Access (Restricted Subnets RFC1918 + Allowed Exception <POS_IP>/32) và bật L2 Client Isolation xuống toàn bộ UniFi AP.",
      "Đồng bộ danh sách thiết bị đang bị Ban (/rest/user blocked=true) bền vững kể cả sau khi khởi động lại Slave.",
      "Cung cấp dữ liệu giám sát NOC (/stat/device, /stat/sta): số khách bám từng AP, băng tần 2.4G/5G, cường độ tín hiệu RSSI và dung lượng tiêu thụ (MB) của từng thiết bị."
     ]
    },
    {
     "name": "3. Cục Phát WiFi UniFi Access Points (AP)",
     "layer": "Lớp Truy Cập Vô Tuyến L2 (Access Plane)",
     "ip_port": "PoE LAN • 2.4GHz / 5GHz",
     "role": "Phát Sóng 2 SSID Tách Biệt & Cô Lập Tầng L2 Giữa Các Máy Khách",
     "functions": [
      "Phát song song 2 SSID độc lập: SSID Nội bộ (gắn VLAN 10 cho nhân viên/POS) và SSID Khách (gắn VLAN 20, VD: Goc_pho).",
      "Thực thi L2 Client Isolation: 2 điện thoại khách ngồi cùng bàn không thể ping, quét mạng (Fing) hay tấn công ARP Spoofing lẫn nhau.",
      "Chấp hành lệnh đá rớt (kick-sta) hoặc chặn MAC (block-sta) ngay tại tầng sóng radio trong < 1 giây."
     ]
    },
    {
     "name": "4. Máy Chủ POS CyberNexus Slave",
     "layer": "Lớp Ứng Dụng & Điều Phối Trung Tâm (Orchestration Plane)",
     "ip_port": "172.16.38.119 • HTTP :8501",
     "role": "Nhạc Trưởng Hybrid 1 Chạm, Smart IPS 3 Bậc & Bảo Vệ Cổng Nội Bộ Lớp 3",
     "functions": [
      "Chế độ Hybrid (libmod_network_qos.dll): Cấu hình & kiểm tra song song cả EdgeRouter X + UniFi OS Server, hợp nhất danh sách thiết bị WiFi + LAN dây kèm dung lượng MB & loại sóng.",
      "Điều phối 1 chạm: Bấm 'Áp dụng lên Router' đồng thời đẩy L2 Isolation (UniFi) + Firewall GUEST_IN / Safe WiFi DNS / FQ-CoDel (EdgeRouter X).",
      "Smart IPS & Auto-Ban 3 bậc (main_slave.cpp): Phát hiện HTTP Flood (>80 req/10s), WAF Probe (/.env, /wp-admin, SQLi) & Payload Flood (>2MB) -> Bậc 1 (429) -> Bậc 2 (Cách ly 15p + kick-sta) -> Bậc 3 (Tự động block-sta trên UniFi + ghi security_incidents).",
      "Admin IP Guard Lớp 3: Khi bật, mọi IP khách gõ tay /admin.html, /index.html, /kitchen.html tự chuyển hướng về /customer.html (chỉ mở trang QR Gọi Món & WiFi Portal).",
      "Chống phá Jukebox & Spam API: Bỏ X-Forwarded-For, ép is_priority=0, cooldown 60s, max 3 bài/khách, max 2 lượt WiFi Free/ngày, chỉ nhận hóa đơn VIP trong ngày."
     ]
    },
    {
     "name": "5. Thiết Bị Nội Bộ Quán (Nội bộ ∞ / VLAN 10)",
     "layer": "Vùng Tin Cậy (Trusted Zone)",
     "ip_port": "VLAN 10 • Whitelist MAC + IP",
     "role": "Vận Hành Quán — Miễn Trừ 100% Giới Hạn & Được Bảo Vệ Tuyệt Đối",
     "functions": [
      "Bao gồm: Máy chủ POS, máy in hóa đơn nhiệt LAN (:9100), màn hình Bếp KDS, điện thoại Chủ quán & Nhân viên, Camera CCTV, Máy chấm công Hikvision.",
      "Lưu định danh theo cả MAC & IP (whitelist_macs + whitelist_ips): đổi IP DHCP vẫn giữ nguyên quyền Nội bộ ∞ không giới hạn thời lượng/băng thông.",
      "Miễn trừ tuyệt đối khỏi Smart IPS, Khóa cổng Admin Lớp 3 và bộ đếm thời gian WiFi."
     ]
    },
    {
     "name": "6. Thiết Bị Khách Hàng (VLAN 20 — WiFi Khách)",
     "layer": "Vùng Không Tin Cậy (Untrusted Guest Zone)",
     "ip_port": "VLAN 20 • Chỉ mở TCP POS:8501 + Internet",
     "role": "Trải Nghiệm Mượt Mà (QR Order + WiFi VIP) Trong Khung An Toàn Tuyệt Đối",
     "functions": [
      "Mù 100% với toàn bộ thiết bị LAN (máy in, camera, router, máy chấm công, điện thoại khách khác).",
      "Chỉ được chạm đúng Máy Chủ POS cổng 8501 cho /customer.html (Gọi món QR, Jukebox công bằng) và /wifi.html (Dùng thử Free tối đa 2 lượt/ngày hoặc nhập mã hóa đơn trong ngày mở WiFi VIP 180 phút).",
      "Lưu lượng Internet đi qua Safe WiFi DNS (chặn mã độc/lừa đảo/web đen) và nằm dưới trần băng thông FQ-CoDel để không bao giờ làm chậm POS."
     ]
    }
   ],
   "vlans": [
    {
     "id": "VLAN 10 (Nội bộ / POS)",
     "subnet": "172.16.10.0/24 (hoặc LAN chính 172.16.38.0/24)",
     "ssid": "Goc_pho_NB (ẩn hoặc mật khẩu riêng)",
     "policy": "Toàn quyền nội bộ • Ưu tiên băng thông POS/VietQR (Priority 1) • Miễn trừ IPS & Khóa Admin"
    },
    {
     "id": "VLAN 20 (WiFi Khách)",
     "subnet": "172.16.20.0/24",
     "ssid": "Goc_pho (Bật L2 Client Isolation)",
     "policy": "ACCEPT duy nhất TCP <POS_IP>:8501 + DNS/DHCP • DROP toàn bộ RFC1918 & cổng 3389/445/11443/22 • DNS sạch 1.1.1.3 • Giới hạn trần 70% WAN"
    }
   ],
   "flows": [
    {
     "name": "Luồng 1 — Cô Lập Zero-Trust 3 Lớp (1 chạm)",
     "steps": "Admin bấm 'Áp dụng lên Router' -> UniFi bật L2 Isolation + chặn RFC1918 (chỉ mở POS/32) -> EdgeRouter X nạp GUEST_IN chỉ mở TCP POS:8501 (khóa 3389/445/11443) -> Slave bật Admin IP Guard Lớp 3 (khách chỉ vào /customer.html & /wifi.html)."
    },
    {
     "name": "Luồng 2 — Thanh Toán Hóa Đơn -> Tự Động Mở WiFi VIP & Ưu Tiên Jukebox",
     "steps": "Thu ngân bấm thanh toán trên POS -> Slave phát sự kiện ORDER_PAID -> mod_network_qos gọi UniFi authorize-guest 180p (hoặc khách nhập mã hóa đơn trong ngày tại /wifi.html) & mod_media_stream tự bật is_priority=1 cho bài hát của bàn đó."
    },
    {
     "name": "Luồng 3 — Smart IPS 3 Bậc Tự Động Phòng Thủ",
     "steps": "Khách flood >80 req/10s hoặc dò /.env, SQLi -> Bậc 1 trả HTTP 429 -> Bậc 2 cách ly IP 15p + đẩy kick-sta lên UniFi -> Bậc 3 tự động block-sta trên UniFi + ghi bảng security_incidents (chủ quán thấy ngay để Mở chặn 1 chạm nếu cần)."
    },
    {
     "name": "Luồng 4 — Bảo Vệ Giờ Cao Điểm & Giám Sát NOC",
     "steps": "EdgeRouter X chạy Smart Queue FQ-CoDel giữ 25-30% băng thông ưu tiên cho POS/VietQR; CyberNexus đọc /stat/device (UniFi APs) + uptime (EdgeRouter X) + dung lượng MB từng khách ngay trên màn hình Admin › WiFi Marketing."
    }
   ]
  }
 },
 "codebase": {
  "stats": {
   "files": 233,
   "total_lines": 186231,
   "folders": 11,
   "targets": 9
  },
  "folderTree": [
   {
    "path": "CMakeLists.txt",
    "scope": "Build Root",
    "desc": "Cấu hình biên dịch toàn dự án: 2 Host Core (Master/Slave), 3 Plugin DLL và 4 Windows Launcher GUI.",
    "rule": "Tách biệt tuyệt đối target Master & Slave"
   },
   {
    "path": "shared/",
    "scope": "Lõi dùng chung",
    "desc": "25 tệp C/C++ nền tảng: SQLite3 WAL (db.cpp), Xác thực bcrypt/token (auth.cpp), ECDSA P-256 CNG (license_crypto.hpp), PluginManager, ConfigManager, httplib, Gemini Client.",
    "rule": "Dùng chung cho Master, Slave & Launcher"
   },
   {
    "path": "master/src/ & master/web/",
    "scope": "Master SaaS (:8500)",
    "desc": "Máy chủ Cloud Super Admin: quản lý cửa hàng, cấp phép 18 modules, SOP-09 đóng gói 1-Click, Đại lý & Ví ký quỹ, Master AI Vault, Self-Billing, OTA Archive, Theme & I18N Studio.",
    "rule": "KHÔNG đóng gói xuống máy quán"
   },
   {
    "path": "slave/src/ & slave/web/",
    "scope": "Slave Edge (:8501)",
    "desc": "Máy chủ tại quán (chạy 100% Offline): 10 màn hình Web (POS, Admin 11 tab, KDS, Order, Customer QR, Online, Attendance HR-11, Login, WiFi, I18N Studio) + 30 module JS + SQLite 42 bảng.",
    "rule": "KHÔNG chứa mã nguồn SuperAdmin"
   },
   {
    "path": "modules/",
    "scope": "3 Plugin DLL động",
    "desc": "3 thư viện động có chữ ký ECDSA .sig v2: libmod_media_stream.dll (Jukebox/DSP/YouTube), libmod_network_qos.dll (WiFi/Router), libmod_card_payment.dll (SmartPOS ECR). (mod_pos_core & mod_finance_admin đã tắt từ ARCH-01).",
    "rule": "Bắt buộc có chữ ký .dll.sig v2 mới được nạp"
   },
   {
    "path": "launcher/",
    "scope": "4 Ứng dụng Windows GUI",
    "desc": "CyberNexus_Control_Center.exe (Slave & Master Tray App), CyberNexus_Setup_Stub.exe (Bộ cài 1-Click SOP-09), CyberNexus_Vault_Admin.exe (Cứu hộ mật khẩu nội bộ).",
    "rule": "Không dùng cửa sổ CMD đen hay file .bat"
   },
   {
    "path": "tools/ & scripts/",
    "scope": "Công cụ & Đóng gói",
    "desc": "Script ký module, tạo web_integrity.json, đóng gói bản vá OTA và đồng bộ từ điển i18n.",
    "rule": "Chạy khi build & phát hành"
   },
   {
    "path": "tests/ & .github/workflows/",
    "scope": "Kiểm thử & CI/CD",
    "desc": "verify_regression_v1.py (chữ ký .sig + node --check + OTA), test_api_e2e.py (chạy Slave thật test toàn luồng) và 3 workflow GitHub Actions (Windows MSVC + Linux GCC + Release).",
    "rule": "Tự động chạy khi push lên main"
   },
   {
    "path": "docs/",
    "scope": "Tài liệu sống (4 công cụ)",
    "desc": "13_BANG_THEO_DOI_KHUYET_TAT.html (5 Tab trọn gói), 19_SO_TAY_VAN_HANH_SLAVE.html, 20_SO_TAY_VAN_HANH_MASTER.html, 16_QUAN_TRI_NGON_NGU_I18N_STUDIO.html.",
    "rule": "100% đồng bộ từ mã nguồn thật v2.5.0"
   },
   {
    "path": "master_lab/",
    "desc": "Môi trường Sandbox LAB cô lập 127.0.0.1:8510 (config_lab.json, master_lab.db chỉ 2 DB mẫu GP001 Demo & SDL002 Test, cắt cứng VPS, MySQL cn_lab_*)."
   },
   {
    "path": "webroot/",
    "desc": "1 nguồn duy nhất cho Website thương hiệu & Reverse Proxy (cybernexus.cloud/, hungtien.net/, multisite_control/ HTTPS SNI+WAF, crt/ SSL)."
   },
   {
    "path": "vps_dashboard/",
    "desc": "VPS Command & Monitor Center (VPS_Control_Center.exe :8900): giám sát VPS 162.4.176.78, Start/Stop/Restart systemd & Deploy 1-Click trực tiếp từ cybernexus-os/ & webroot/."
   },
   {
    "path": "H:\\CyberNexus_Build\\",
    "desc": "Thư mục biên dịch C++ out-of-source trên ổ cứng cục bộ H: (Ninja + MinGW UCRT64), tách hoàn toàn khỏi Google Drive qua tools/build_h.ps1."
   }
  ],
  "cmakeTargets": [
   {
    "target": "cybernexus_master.exe",
    "type": "Host Core (Master)",
    "sources": "shared/* + master/src/{main_master,master_handlers,master_license}.cpp",
    "libs": "ws2_32, crypt32, iphlpapi, winhttp, bcrypt",
    "role": "Máy chủ Super Admin SaaS (:8500) + CLI --sign-dll"
   },
   {
    "target": "cybernexus_slave.exe",
    "type": "Host Core (Slave)",
    "sources": "shared/* + slave/src/{main_slave,slave_handlers,slave_dot6_handlers,slave_license,slave_license_handlers}.cpp",
    "libs": "ws2_32, crypt32, iphlpapi, winhttp, bcrypt, winspool",
    "role": "Máy chủ POS/KDS/Admin tại quán (:8501), chạy Offline 100%"
   },
   {
    "target": "libmod_media_stream.dll",
    "type": "Plugin DLL #1",
    "sources": "modules/mod_media_stream/{mod_media_stream,yt_audio_helper}.cpp",
    "libs": "Ký ECDSA .sig v2",
    "role": "Media Server HTTP Range 206, 10-Band EQ, Jukebox & YouTube Offline"
   },
   {
    "target": "libmod_network_qos.dll",
    "type": "Plugin DLL #2",
    "sources": "modules/mod_network_qos/mod_network_qos.cpp",
    "libs": "Ký ECDSA .sig v2",
    "role": "WiFi Marketing Captive Portal & Router QoS (EdgeRouter/MikroTik)"
   },
   {
    "target": "libmod_card_payment.dll",
    "type": "Plugin DLL #3",
    "sources": "modules/mod_card_payment/mod_card_payment.cpp",
    "libs": "Ký ECDSA .sig v2",
    "role": "Cổng cà thẻ SmartPOS (ECR), handshake & kết toán lô"
   },
   {
    "target": "CyberNexus_Control_Center.exe",
    "type": "Windows GUI (Slave)",
    "sources": "launcher/CyberNexusControlCenter.cpp + shared/{db,auth,sqlite3}",
    "libs": "shell32, psapi, crypt32",
    "role": "Khay hệ thống điều khiển Slave, kiểm tra Port/Code/DLL & OTA 6 bước"
   },
   {
    "target": "CyberNexus_Control_Center.exe (Master)",
    "type": "Windows GUI (Master)",
    "sources": "launcher/CyberNexusControlCenter.cpp + master_app.rc",
    "libs": "shell32, psapi, crypt32",
    "role": "Khay hệ thống điều khiển Master (:8500)"
   },
   {
    "target": "CyberNexus_Setup_Stub.exe",
    "type": "Installer Stub",
    "sources": "launcher/CyberNexusSetupStub.cpp",
    "libs": "shell32, ole32, comctl32, gdi32",
    "role": "Bộ cài 1-Click tự giải nén SOP-09, tự mở Firewall & tạo Shortcut"
   },
   {
    "target": "CyberNexus_Vault_Admin.exe",
    "type": "Internal Rescue Tool",
    "sources": "launcher/CyberNexusVaultAdmin.cpp + shared/{db,auth}",
    "libs": "crypt32, shell32",
    "role": "Cứu hộ mật khẩu SuperAdmin, xem PIN quán & khôi phục DB (nội bộ)"
   }
  ],
  "layerLinks": [
   {
    "from": "Trình duyệt Quán (10 HTML)",
    "to": "30 Module JS (slave/web/assets/js)",
    "proto": "DOM / LocalStorage / WebAudio / BroadcastChannel",
    "detail": "index.html → pos.js + pos-jukebox.js; admin.html → admin.js + admin_media_dsp.js + admin_finance_ecr.js + admin_inventory.js + admin_ops_kpi.js; attendance.html → attendance_kiosk.js."
   },
   {
    "from": "30 Module JS (Slave)",
    "to": "Slave Host Core (:8501)",
    "proto": "REST JSON HTTP (78 routes / 154 actions)",
    "detail": "Gọi slave_handlers.cpp, slave_dot6_handlers.cpp, slave_license_handlers.cpp; xác thực Bearer Token / Cookie phiên."
   },
   {
    "from": "Slave Host Core (:8501)",
    "to": "3 Plugin DLL (slave/modules/*.dll)",
    "proto": "C-Linkage IModulePlugin + Event Bus",
    "detail": "PluginManager.cpp kiểm tra chữ ký ECDSA .dll.sig v2 rồi gọi LoadLibrary() và registerHttpRoutes() gắn trực tiếp các route /api/media/*, /api/wifi/*, /api/card/*."
   },
   {
    "from": "Slave Host Core (:8501)",
    "to": "store_local.db (SQLite 3 WAL)",
    "proto": "db.cpp (Thread-safe Mutex + Prepared Stmt)",
    "detail": "42 bảng SQLite lưu cục bộ 100% offline: orders, pos_shifts, attendances, materials, media_tracks, local_license_cache, audit_logs..."
   },
   {
    "from": "Slave (:8501) ↔ Master (:8500)",
    "to": "Kênh WAN Reverse Long-Polling",
    "proto": "HTTP/HTTPS Long-Polling + ECDSA P-256",
    "detail": "POST /api/license/verify (cấp quyền 18 modules), /api/license/poll + /ack (nhận lệnh OTA, Reset PIN, thông báo), /api/ai/proxy (Zero-Exposure AI), /api/billing/* (Self-Billing VietQR), /api/updates/* (tải patch OTA), /api/slave/backup (sao lưu DB)."
   },
   {
    "from": "Super Admin Web (3 HTML)",
    "to": "Master Host Core (:8500) → cybernexus_master.db",
    "proto": "REST JSON (42 routes / 79 actions) → 38 bảng SQLite",
    "detail": "super_admin.html → super_admin.js + super_admin_ext.js; theme_studio.html; i18n_studio.html → master_handlers.cpp → saas_tenants, saas_resellers, master_ai_keys, saas_invoices, saas_audit_logs."
   }
  ],
  "files": [
   {
    "path": "CMakeLists.txt",
    "folder": "(root)",
    "lang": "CMake",
    "lines": 178,
    "bytes": 7912,
    "role": "Cấu hình build CMake trung tâm: biên dịch 2 Host Core (Master/Slave), 3 Plugin DLL động và 4 ứng dụng Windows Launcher/Admin.",
    "symbols": [
     "cybernexus_master",
     "cybernexus_slave",
     "CyberNexus_Control_Center",
     "CyberNexus_Control_Center_Master",
     "CyberNexus_Setup_Stub",
     "CyberNexus_Vault_Admin"
    ],
    "deps": [
     "modules/mod_pos_core",
     "modules/mod_network_qos",
     "modules/mod_media_stream",
     "modules/mod_card_payment",
     "modules/mod_finance_admin"
    ],
    "apis": [],
    "tables": [
     "build"
    ]
   },
   {
    "path": "launcher/CyberNexusControlCenter.cpp",
    "folder": "launcher/",
    "lang": "C++",
    "lines": 2013,
    "bytes": 99728,
    "role": "Ứng dụng Desktop Windows GUI (System Tray): bật/tắt an toàn Master/Slave, kiểm tra Port/Code/DLL/SQLite, cập nhật OTA 6 bước, Live Console.",
    "symbols": [
     "array",
     "buildDllSigPayload",
     "copy",
     "copy_file",
     "create_directories",
     "directory_iterator",
     "exists",
     "find",
     "getline",
     "is_regular_file",
     "now",
     "parse"
    ],
    "deps": [
     "auth.hpp",
     "embedded_favicons.hpp",
     "httplib.h",
     "nlohmann/json.hpp",
     "pos_bcrypt.h",
     "sqlite3.h"
    ],
    "apis": [
     "/api/control/apply-update",
     "/api/control/auth-status",
     "/api/control/clear-logs",
     "/api/control/free-port",
     "/api/control/integrity",
     "/api/control/lab-reset",
     "/api/control/lab-start",
     "/api/control/locales/",
     "/api/control/lock",
     "/api/control/login",
     "/api/control/open-kiosk",
     "/api/control/open-pin-file",
     "/api/control/ota-progress",
     "/api/control/ports",
     "/api/control/quit"
    ],
    "tables": [
     "SET",
     "app_notifications",
     "orders",
     "saas_settings",
     "store_settings",
     "users"
    ]
   },
   {
    "path": "launcher/CyberNexusSetupStub.cpp",
    "folder": "launcher/",
    "lang": "C++",
    "lines": 735,
    "bytes": 31568,
    "role": "Trình cài đặt 1-Click tự giải nén (Self-Extracting Setup Stub) dùng cho bộ cài SOP-09 bàn giao từng quán.",
    "symbols": [
     "copy_file",
     "create_directories",
     "directory_iterator",
     "exists",
     "file_size",
     "getline",
     "memcmp",
     "path",
     "remove",
     "remove_all",
     "to_wstring",
     "towlower"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "launcher/CyberNexusVaultAdmin.cpp",
    "folder": "launcher/",
    "lang": "C++",
    "lines": 473,
    "bytes": 24154,
    "role": "Công cụ cứu hộ mật khẩu nội bộ bảo vệ bằng Master Recovery Key (reset SuperAdmin, xem PIN quán, cứu hộ DB).",
    "symbols": [
     "array",
     "decryptPinForLicense",
     "encryptPinForLicense",
     "exists",
     "generateRandomPin6",
     "getline",
     "hashPassword",
     "isValidPin6",
     "object",
     "parse",
     "path",
     "sha256"
    ],
    "deps": [
     "auth.hpp",
     "embedded_favicons.hpp",
     "httplib.h",
     "nlohmann/json.hpp",
     "pin_vault.hpp",
     "pos_bcrypt.h",
     "sqlite3.h"
    ],
    "apis": [
     "/api/vault/create-master-staff",
     "/api/vault/data",
     "/api/vault/quit",
     "/api/vault/reset-master",
     "/api/vault/reset-store-user",
     "/api/vault/status",
     "/api/vault/store-users",
     "/api/vault/tenant-pin",
     "/api/vault/unlock"
    ],
    "tables": [
     "SET",
     "saas_settings",
     "saas_staff_users",
     "saas_tenants",
     "users"
    ]
   },
   {
    "path": "launcher/icons/master_app.rc",
    "folder": "launcher/",
    "lang": "Windows RC",
    "lines": 31,
    "bytes": 824,
    "role": "Mã nguồn Windows RC thuộc phân hệ launcher/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "launcher/icons/store_app.rc",
    "folder": "launcher/",
    "lang": "Windows RC",
    "lines": 31,
    "bytes": 816,
    "role": "Mã nguồn Windows RC thuộc phân hệ launcher/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "launcher/icons/vault_app.rc",
    "folder": "launcher/",
    "lang": "Windows RC",
    "lines": 1,
    "bytes": 33,
    "role": "Mã nguồn Windows RC thuộc phân hệ launcher/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "master/src/main_master.cpp",
    "folder": "master/",
    "lang": "C++",
    "lines": 595,
    "bytes": 30805,
    "role": "Điểm khởi chạy Master Server (:8500), chế độ ký số DLL ngoại tuyến (--sign-dll ECDSA P-256), khởi tạo CSDL & route tĩnh.",
    "symbols": [
     "ThreadPool",
     "buildCanonicalPayload",
     "buildDllSigPayload",
     "buildIosMobileConfig",
     "create_directories",
     "ensureReady",
     "exists",
     "file_size",
     "getPublicKeyFingerprint",
     "instance",
     "is_regular_file",
     "object"
    ],
    "deps": [
     "ConfigManager.hpp",
     "auth.hpp",
     "db.hpp",
     "httplib.h",
     "license.hpp",
     "license_crypto.hpp",
     "master_handlers.hpp",
     "master_tunnel.h"
    ],
    "apis": [
     "/api/download_package",
     "/api/health",
     "/api/partner/",
     "/api/ssl/cybernexus-master-ca.crt",
     "/api/ssl/cybernexus-master-ca.mobileconfig",
     "/api/ssl/info",
     "/api/super_admin"
    ],
    "tables": [
     "saas_pending_commands",
     "saas_reseller_wallet_logs",
     "saas_resellers",
     "saas_tenants"
    ]
   },
   {
    "path": "master/src/master_cluster.hpp",
    "folder": "master/",
    "lang": "C++ Header",
    "lines": 702,
    "bytes": 34751,
    "role": "Mã nguồn C++ Header thuộc phân hệ master/",
    "symbols": [
     "array",
     "copy_file",
     "create_directories",
     "encode_url",
     "exists",
     "file_size",
     "instance",
     "llabs",
     "now",
     "object",
     "parse",
     "recursive_directory_iterator"
    ],
    "deps": [],
    "apis": [
     "/api/cluster/config",
     "/api/cluster/export_snapshot",
     "/api/cluster/file",
     "/api/cluster/manifest_files",
     "/api/cluster/pull_backup",
     "/api/cluster/push_ota",
     "/api/cluster/receive_ota",
     "/api/cluster/remote_status",
     "/api/cluster/rollback_ota",
     "/api/cluster/status",
     "/api/cluster/switch_profile"
    ],
    "tables": [
     "VPS",
     "backups",
     "cluster_outbox",
     "saas_tenants"
    ]
   },
   {
    "path": "master/src/master_cluster_handlers.cpp",
    "folder": "master/",
    "lang": "C++",
    "lines": 1005,
    "bytes": 69921,
    "role": "Module C++ xử lý đồng bộ 2 chiều Local <-> VPS, đẩy đại lý/chính sách & tự động cấp schema MySQL (/api/cluster/*).",
    "symbols": [
     "array",
     "base64Decode",
     "buildSignedHeaders",
     "create_directories",
     "exists",
     "file_size",
     "getInt",
     "getString",
     "instance",
     "is_regular_file",
     "llabs",
     "max"
    ],
    "deps": [],
    "apis": [
     "/api/cluster/all_tenants_mirror",
     "/api/cluster/approve_tenant",
     "/api/cluster/flush_outbox",
     "/api/cluster/import_store_mysql",
     "/api/cluster/mirror_config",
     "/api/cluster/mirror_from_vps",
     "/api/cluster/pending_tenants",
     "/api/cluster/provision_store_mysql",
     "/api/cluster/push_reseller",
     "/api/cluster/push_tenant_policy",
     "/api/cluster/sync_pending_from_vps",
     "/api/cluster/trigger_store_backup"
    ],
    "tables": [
     "Local",
     "Master",
     "SET",
     "VPS",
     "cluster_outbox",
     "cs_contact_leads",
     "local",
     "master_ai_key_history",
     "ota_releases",
     "ota_store_rollouts",
     "pragma_table_info",
     "saas_billing_orders",
     "saas_chains",
     "saas_cms_blocks",
     "saas_haas_devices"
    ]
   },
   {
    "path": "master/src/master_haas_handlers.cpp",
    "folder": "master/",
    "lang": "C++",
    "lines": 669,
    "bytes": 43956,
    "role": "Mã nguồn C++ thuộc phân hệ master/",
    "symbols": [
     "array",
     "call_once",
     "create_directories",
     "exists",
     "getInt",
     "instance",
     "isRealSuperAdmin",
     "rand",
     "round",
     "sendJson",
     "snprintf",
     "stoll"
    ],
    "deps": [],
    "apis": [
     "/api/cs/assign_lead",
     "/api/cs/delete_lead",
     "/api/cs/leads",
     "/api/cs/public_lead",
     "/api/cs/update_lead_status",
     "/api/haas/devices",
     "/api/haas/devices/delete",
     "/api/haas/devices/save",
     "/api/haas/devices/upload_image",
     "/api/haas/quotes",
     "/api/haas/quotes/delete",
     "/api/haas/quotes/save",
     "/api/haas/reseller_toggle",
     "/api/partner/haas/catalog",
     "/api/partner/haas/quotes"
    ],
    "tables": [
     "SET",
     "cn_leads",
     "cs_contact_leads",
     "items",
     "saas_haas_devices",
     "saas_haas_quotes",
     "saas_plans",
     "saas_resellers",
     "saas_staff_users"
    ]
   },
   {
    "path": "master/src/master_handler_ctx.hpp",
    "folder": "master/",
    "lang": "C++ Header",
    "lines": 64,
    "bytes": 3298,
    "role": "Mã nguồn C++ Header thuộc phân hệ master/",
    "symbols": [
     "ResellerPeriodPricing"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "master/src/master_handlers.cpp",
    "folder": "master/",
    "lang": "C++",
    "lines": 8426,
    "bytes": 512863,
    "role": "Toàn bộ 33 HTTP route & 79 action quản trị Super Admin (Tenant, License, SOP-09, Đại lý, AI Vault, Billing, OTA, I18N, Backup).",
    "symbols": [
     "array",
     "atoi",
     "autoProvisionMysqlForTenant",
     "base64Encode",
     "buildCanonicalPayload",
     "buildCanonicalPayloadV2",
     "buildDishImagePrompt",
     "buildEmvCoPayload",
     "buildInvoiceOcrPromptAndSchema",
     "buildOfflineVietQrSvg",
     "buildSignedHeaders",
     "call_once"
    ],
    "deps": [
     "ConfigManager.hpp",
     "gemini_client.hpp",
     "license.hpp",
     "license_crypto.hpp",
     "master_handlers.hpp",
     "master_tunnel.h",
     "pin_vault.hpp",
     "pos_bcrypt.h",
     "rate_limiter.hpp",
     "sqlite3.h",
     "upload_guard.hpp",
     "vietqr_emvco.hpp"
    ],
    "apis": [
     "/api/admin/chains",
     "/api/admin/chains/backup_all",
     "/api/admin/chains/clone_template",
     "/api/admin/chains/delete",
     "/api/admin/chains/save",
     "/api/admin/mysql_backup_config",
     "/api/admin/tenants/backups",
     "/api/admin/tenants/mysql_backup",
     "/api/admin/tenants/restore_backup",
     "/api/ai/proxy",
     "/api/ai/quota",
     "/api/billing/confirm",
     "/api/billing/create_order",
     "/api/billing/orders",
     "/api/billing/status"
    ],
    "tables": [
     "SET",
     "Slave",
     "VPS",
     "ai_usage_logs",
     "app_notifications",
     "attendances",
     "audit_logs",
     "card_transactions",
     "cash_transactions",
     "cluster_outbox",
     "finance_expenses",
     "i18n_catalog",
     "kitchen_service_logs",
     "local_license_cache",
     "master_ai_key_history"
    ]
   },
   {
    "path": "master/src/master_handlers.hpp",
    "folder": "master/",
    "lang": "C++ Header",
    "lines": 29,
    "bytes": 1010,
    "role": "Khai báo giao diện đăng ký các HTTP handler của Master Server.",
    "symbols": [
     "MasterHandlers"
    ],
    "deps": [
     "auth.hpp",
     "body_parser.hpp",
     "db.hpp",
     "httplib.h",
     "nlohmann/json.hpp"
    ],
    "apis": [],
    "tables": []
   },
   {
    "path": "master/src/master_license.cpp",
    "folder": "master/",
    "lang": "C++",
    "lines": 500,
    "bytes": 20475,
    "role": "Logic sinh/xác thực License Key CBNX, khóa phần cứng Machine ID và ký số chứng thư bản quyền phía Master.",
    "symbols": [
     "LicenseService",
     "activateLicense",
     "array",
     "computeRightsRevision",
     "difftime",
     "ensureTableExists",
     "find",
     "getCatalog",
     "getEnabledModules",
     "getHardwareFactors",
     "getLicenseStatus",
     "getMachineId"
    ],
    "deps": [
     "auth.hpp",
     "db.hpp",
     "license.hpp"
    ],
    "apis": [],
    "tables": [
     "saas_tenants"
    ]
   },
   {
    "path": "master/src/master_local_ssl.hpp",
    "folder": "master/",
    "lang": "C++ Header",
    "lines": 430,
    "bytes": 18501,
    "role": "Mã nguồn C++ Header thuộc phân hệ master/",
    "symbols": [
     "create_directories",
     "exists",
     "fclose",
     "fopen",
     "snprintf",
     "stable_sort",
     "time",
     "LocalSslManager",
     "LocalSslPaths"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "master/src/master_partner_handlers.cpp",
    "folder": "master/",
    "lang": "C++",
    "lines": 908,
    "bytes": 61683,
    "role": "Mã nguồn C++ thuộc phân hệ master/",
    "symbols": [
     "array",
     "exists",
     "getInt",
     "getString",
     "hashPassword",
     "instance",
     "max",
     "now",
     "object",
     "parse",
     "remove",
     "sendJson"
    ],
    "deps": [],
    "apis": [
     "/api/partner/auth",
     "/api/partner/plans_catalog",
     "/api/partner/portal",
     "/api/public/content"
    ],
    "tables": [
     "SET",
     "partner_push_subs",
     "partner_sessions",
     "saas_cms_blocks",
     "saas_plans",
     "saas_reseller_wallet_logs",
     "saas_resellers",
     "saas_staff_users",
     "saas_tenants"
    ]
   },
   {
    "path": "master/src/master_tunnel.h",
    "folder": "master/",
    "lang": "C/C++ Header",
    "lines": 373,
    "bytes": 13244,
    "role": "Bộ quản lý kênh WAN Reverse Long-Polling (StoreTunnelManager) đẩy lệnh OTA/Thông báo/Reset PIN xuống Slave.",
    "symbols": [
     "instance",
     "milliseconds",
     "move",
     "now",
     "object",
     "parse",
     "seconds",
     "to_string",
     "AckWaiter",
     "PingResult",
     "StoreTunnelManager",
     "StoreTunnelState"
    ],
    "deps": [
     "db.hpp",
     "nlohmann/json.hpp"
    ],
    "apis": [
     "/api/license/ack",
     "/api/license/poll"
    ],
    "tables": [
     "saas_pending_commands"
    ]
   },
   {
    "path": "master/web/assets/css/liquid-glass.css",
    "folder": "master/",
    "lang": "CSS",
    "lines": 1240,
    "bytes": 32590,
    "role": "Mã nguồn CSS thuộc phân hệ master/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": [
     "overriding"
    ]
   },
   {
    "path": "master/web/assets/css/partner_mobile.css",
    "folder": "master/",
    "lang": "CSS",
    "lines": 463,
    "bytes": 13591,
    "role": "Mã nguồn CSS thuộc phân hệ master/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": [
     "iOS"
    ]
   },
   {
    "path": "master/web/assets/css/super_admin.css",
    "folder": "master/",
    "lang": "CSS",
    "lines": 259,
    "bytes": 9422,
    "role": "Mã nguồn CSS thuộc phân hệ master/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "master/web/assets/css/super_admin_apple.css",
    "folder": "master/",
    "lang": "CSS",
    "lines": 1044,
    "bytes": 33788,
    "role": "Mã nguồn CSS thuộc phân hệ master/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": [
     "pills",
     "removed"
    ]
   },
   {
    "path": "master/web/assets/css/super_admin_mobile.css",
    "folder": "master/",
    "lang": "CSS",
    "lines": 1138,
    "bytes": 31481,
    "role": "Mã nguồn CSS thuộc phân hệ master/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": [
     "iOS"
    ]
   },
   {
    "path": "master/web/assets/css/theme.css",
    "folder": "master/",
    "lang": "CSS",
    "lines": 184,
    "bytes": 8685,
    "role": "Mã nguồn CSS thuộc phân hệ master/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "master/web/assets/js/haas_quote.js",
    "folder": "master/",
    "lang": "JavaScript",
    "lines": 1318,
    "bytes": 95199,
    "role": "Mã nguồn JavaScript thuộc phân hệ master/",
    "symbols": [
     "_deviceToQuoteItem",
     "_refreshTotalsDom",
     "addDeviceToGroup",
     "applyGlobalMargin",
     "applyGlobalPayback",
     "applyPreset",
     "calcItemRent",
     "closeDeviceEditor",
     "computeSummary",
     "deleteDevice",
     "deleteQuote",
     "forEach"
    ],
    "deps": [],
    "apis": [
     "/api/cs/leads",
     "/api/haas/devices",
     "/api/haas/devices/delete",
     "/api/haas/devices/save",
     "/api/haas/devices/upload_image",
     "/api/haas/quotes",
     "/api/haas/quotes/delete",
     "/api/haas/quotes/save",
     "/api/partner/haas/catalog",
     "/api/partner/haas/quotes",
     "/api/partner/haas/quotes/save"
    ],
    "tables": [
     "catalog"
    ]
   },
   {
    "path": "master/web/assets/js/i18n.js",
    "folder": "master/",
    "lang": "JavaScript",
    "lines": 485,
    "bytes": 21565,
    "role": "Module JavaScript giao diện Master (i18n.js).",
    "symbols": [
     "addEventListener",
     "apiMessage",
     "applyDom",
     "dbText",
     "deepGet",
     "detectInitialLang",
     "ensureLoaded",
     "findReverseTranslation",
     "forEach",
     "formatVars",
     "getElementDefaultText",
     "mergeDict"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "master/web/assets/js/image_processor.js",
    "folder": "master/",
    "lang": "JavaScript",
    "lines": 122,
    "bytes": 6934,
    "role": "Module JavaScript giao diện Master (image_processor.js).",
    "symbols": [
     "canvasToDataUrl",
     "decodeImage",
     "encodeCanvas",
     "fileFromBlob",
     "fileToDataUrl",
     "processCanvas",
     "processFile",
     "toBlob"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "master/web/assets/js/partner.js",
    "folder": "master/",
    "lang": "JavaScript",
    "lines": 1802,
    "bytes": 102778,
    "role": "Mã nguồn JavaScript thuộc phân hệ master/",
    "symbols": [
     "_clearToken",
     "_ensurePushSubscription",
     "_getCurrentTabAllowedSet",
     "_getCycleMeta",
     "_getDeviceId",
     "_getModuleTierId",
     "_getPlanKey",
     "_getPlanModules",
     "_idbDel",
     "_idbGet",
     "_idbSet",
     "_loadToken"
    ],
    "deps": [],
    "apis": [
     "/api/cs/leads",
     "/api/cs/update_lead_status",
     "/api/partner/haas",
     "/api/partner/portal",
     "/api/partner/push/test",
     "/api/partner/push/vapid"
    ],
    "tables": [
     "live"
    ]
   },
   {
    "path": "master/web/assets/js/security_utils.js",
    "folder": "master/",
    "lang": "JavaScript",
    "lines": 95,
    "bytes": 2986,
    "role": "Module JavaScript giao diện Master (security_utils.js).",
    "symbols": [
     "escapeHtml",
     "escapeJsAttr",
     "logSilentError",
     "renderOfflineVietQr",
     "replace",
     "safeUrl"
    ],
    "deps": [],
    "apis": [
     "/api/payment/vietqr_svg"
    ],
    "tables": []
   },
   {
    "path": "master/web/assets/js/super_admin.js",
    "folder": "master/",
    "lang": "JavaScript",
    "lines": 4342,
    "bytes": 284145,
    "role": "Logic chính Super Admin: Dashboard, Cửa hàng, 18 Modules, Gia hạn, License, Gói cước, Thu phí, Cài đặt SaaS/VietQR.",
    "symbols": [
     "_extractStoreInitials",
     "_getModuleTierId",
     "_nextCodeWithPrefix",
     "_refreshModuleSummaryHeader",
     "_renderNodeStats",
     "_setClusterFeedback",
     "_showPkgFeedback",
     "activateTrial7d",
     "applyModuleFilters",
     "applyRoleViewEnforcement",
     "applySuggestedTenantCode",
     "buildTenantCodeSuggestions"
    ],
    "deps": [],
    "apis": [
     "/api/billing/confirm",
     "/api/billing/orders",
     "/api/cluster/config",
     "/api/cluster/pull_backup",
     "/api/cluster/push_ota",
     "/api/cluster/rollback_ota",
     "/api/cluster/switch_profile",
     "/api/cs/assign_lead",
     "/api/cs/delete_lead",
     "/api/cs/leads",
     "/api/cs/public_lead",
     "/api/cs/update_lead_status",
     "/api/sa/cms/blocks",
     "/api/sa/cms/blocks/save",
     "/api/sa/plans/update_price"
    ],
    "tables": [
     "navigation",
     "the",
     "wallet"
    ]
   },
   {
    "path": "master/web/assets/js/super_admin_cluster_guard.js",
    "folder": "master/",
    "lang": "JavaScript",
    "lines": 306,
    "bytes": 19363,
    "role": "Rào chắn trực quan & Cluster Authority (CLU-AUTH-01..05): banner PROD/LAB/VPS, kéo Telemetry VPS, kéo hồ sơ chờ duyệt, đẩy bù Outbox & xác nhận 2 bước.",
    "symbols": [
     "_formatShortTime",
     "_isResellerSession",
     "_isUnauth",
     "approveTenant",
     "confirmProductionAction",
     "flushOutbox",
     "init",
     "mirrorFromVps",
     "pullTelemetry",
     "refreshBanner",
     "renderBanner",
     "saveMirrorConfig"
    ],
    "deps": [],
    "apis": [
     "/api/cluster/approve_tenant",
     "/api/cluster/flush_outbox",
     "/api/cluster/mirror_config",
     "/api/cluster/mirror_from_vps"
    ],
    "tables": [
     "VPS"
    ]
   },
   {
    "path": "master/web/assets/js/super_admin_ext.js",
    "folder": "master/",
    "lang": "JavaScript",
    "lines": 1609,
    "bytes": 109230,
    "role": "Logic mở rộng Super Admin: Audit Trail, Đại lý & Ví ký quỹ, Master AI Vault, Kho bản vá OTA, Biểu mẫu Hợp đồng SOP-09.",
    "symbols": [
     "_escHtml",
     "activateGeminiKey",
     "activateOtaPatch",
     "closeModal",
     "copyResultKey",
     "deleteMasterGeminiKey",
     "deleteOtaPatch",
     "editReseller",
     "execTplCmd",
     "exportAuditCsv",
     "filterAuditLogsLocal",
     "filterMasterAiHistory"
    ],
    "deps": [],
    "apis": [
     "/api/super_admin",
     "/api/updates/download"
    ],
    "tables": [
     "super_admin"
    ]
   },
   {
    "path": "master/web/assets/js/super_admin_mysql_backup.js",
    "folder": "master/",
    "lang": "JavaScript",
    "lines": 382,
    "bytes": 32988,
    "role": "Giao diện Master điều khiển sao lưu & đồng bộ On-Demand SQLite -> MySQL theo từng quán (SYNC-01).",
    "symbols": [
     "backupChain",
     "cloneChain",
     "deleteChain",
     "esc",
     "openChainsModal",
     "openConsole",
     "openRestoreModal",
     "saveChain",
     "saveConfig",
     "setLog",
     "syncStore",
     "testConfig"
    ],
    "deps": [],
    "apis": [
     "/api/admin/chains",
     "/api/admin/chains/backup_all",
     "/api/admin/chains/clone_template",
     "/api/admin/chains/delete",
     "/api/admin/chains/save",
     "/api/admin/mysql_backup_config",
     "/api/admin/tenants/mysql_backup",
     "/api/admin/tenants/restore_backup"
    ],
    "tables": []
   },
   {
    "path": "master/web/assets/js/sw-partner.js",
    "folder": "master/",
    "lang": "JavaScript",
    "lines": 46,
    "bytes": 1546,
    "role": "Mã nguồn JavaScript thuộc phân hệ master/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "master/web/assets/js/theme.js",
    "folder": "master/",
    "lang": "JavaScript",
    "lines": 86,
    "bytes": 3783,
    "role": "Module JavaScript giao diện Master (theme.js).",
    "symbols": [
     "addEventListener",
     "apply",
     "createToggle",
     "forEach",
     "tTheme"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "master/web/assets/master-manifest.json",
    "folder": "master/",
    "lang": "JSON",
    "lines": 22,
    "bytes": 488,
    "role": "Mã nguồn JSON thuộc phân hệ master/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "master/web/assets/partner-manifest.json",
    "folder": "master/",
    "lang": "JSON",
    "lines": 30,
    "bytes": 714,
    "role": "Mã nguồn JSON thuộc phân hệ master/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "master/web/banggia.html",
    "folder": "master/",
    "lang": "HTML",
    "lines": 1243,
    "bytes": 3792537,
    "role": "Mã nguồn HTML thuộc phân hệ master/",
    "symbols": [],
    "deps": [],
    "apis": [
     "/api/partner/plans_catalog"
    ],
    "tables": [
     "authenticated"
    ]
   },
   {
    "path": "master/web/i18n_studio.html",
    "folder": "master/",
    "lang": "HTML",
    "lines": 1014,
    "bytes": 52421,
    "role": "Ứng dụng Quản trị Ngôn ngữ & AI Translation Studio phía Master.",
    "symbols": [
     "modal-body",
     "modal-save-btn",
     "modal-title"
    ],
    "deps": [
     "i18n_studio_data.js"
    ],
    "apis": [
     "/api/i18n/ai-translate",
     "/api/i18n/catalog",
     "/api/i18n/publish",
     "/api/i18n/save"
    ],
    "tables": []
   },
   {
    "path": "master/web/locales/en.json",
    "folder": "master/",
    "lang": "JSON",
    "lines": 6223,
    "bytes": 385953,
    "role": "Mã nguồn JSON thuộc phân hệ master/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": [
     "App",
     "CyberNexus",
     "Draft",
     "Employee",
     "Key",
     "Master",
     "Number",
     "Period",
     "Queue",
     "Router",
     "Slide",
     "Stores",
     "Table",
     "Trash",
     "YouTube"
    ]
   },
   {
    "path": "master/web/locales/vi.json",
    "folder": "master/",
    "lang": "JSON",
    "lines": 6223,
    "bytes": 430311,
    "role": "Mã nguồn JSON thuộc phân hệ master/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": [
     "action"
    ]
   },
   {
    "path": "master/web/partner.html",
    "folder": "master/",
    "lang": "HTML",
    "lines": 794,
    "bytes": 58598,
    "role": "Mã nguồn HTML thuộc phân hệ master/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "master/web/super_admin.html",
    "folder": "master/",
    "lang": "HTML",
    "lines": 3354,
    "bytes": 291245,
    "role": "Giao diện Trung Tâm Chỉ Huy Super Admin SaaS (10 tab quản trị, 5 vai trò bộ phận, 17 modal nghiệp vụ).",
    "symbols": [
     "modal-deposit-reseller-wallet",
     "modal-module-permissions",
     "modal-perm-code",
     "modal-perm-expire",
     "modal-perm-matrix-container",
     "modal-perm-plan",
     "modal-perm-store-name",
     "modal-print-invoice",
     "modal-push-update",
     "modal-quick-extend",
     "modal-reseller-form",
     "modal-reseller-issue-license",
     "modal-reseller-wallet-logs",
     "modal-staff-member",
     "modal-tenant-form"
    ],
    "deps": [
     "assets/css/app-tailwind.min.css",
     "assets/js/chart.min.js",
     "assets/vendor/fontawesome/css/all.min.css"
    ],
    "apis": [
     "/api/ssl/cybernexus-master-ca.crt",
     "/api/ssl/cybernexus-master-ca.mobileconfig",
     "/api/ssl/info"
    ],
    "tables": []
   },
   {
    "path": "master/web/theme_studio.html",
    "folder": "master/",
    "lang": "HTML",
    "lines": 545,
    "bytes": 35556,
    "role": "Ứng dụng Theme & Brand Studio tùy biến màu nhận diện Dual-Mode riêng cho từng quán.",
    "symbols": [],
    "deps": [
     "assets/vendor/fontawesome/css/all.min.css"
    ],
    "apis": [
     "/api/super_admin"
    ],
    "tables": []
   },
   {
    "path": "master_lab/config_lab.json",
    "folder": "master_lab/",
    "lang": "JSON",
    "lines": 14,
    "bytes": 427,
    "role": "Cấu hình Sandbox LAB cô lập 127.0.0.1:8510 (chỉ 2 DB mẫu GP001 Demo & SDL002 Test, cắt cứng VPS, MySQL prefix cn_lab_*).",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "master_lab/packages/GP001/Ho_So_Mau/bao_gia_dich_vu.html",
    "folder": "master_lab/",
    "lang": "HTML",
    "lines": 106,
    "bytes": 7443,
    "role": "Mã nguồn HTML thuộc phân hệ master_lab/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "master_lab/packages/GP001/Ho_So_Mau/bien_ban_ban_giao_nghiem_thu.html",
    "folder": "master_lab/",
    "lang": "HTML",
    "lines": 80,
    "bytes": 6783,
    "role": "Mã nguồn HTML thuộc phân hệ master_lab/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "master_lab/packages/GP001/Ho_So_Mau/dieu_khoan_su_dung_ban_quyen.html",
    "folder": "master_lab/",
    "lang": "HTML",
    "lines": 65,
    "bytes": 5590,
    "role": "Mã nguồn HTML thuộc phân hệ master_lab/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "master_lab/packages/GP001/Ho_So_Mau/hop_dong_dich_vu.html",
    "folder": "master_lab/",
    "lang": "HTML",
    "lines": 117,
    "bytes": 10588,
    "role": "Mã nguồn HTML thuộc phân hệ master_lab/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "master_lab/packages/GP001/Ho_So_Mau/phieu_bao_hanh_ky_thuat.html",
    "folder": "master_lab/",
    "lang": "HTML",
    "lines": 60,
    "bytes": 4611,
    "role": "Mã nguồn HTML thuộc phân hệ master_lab/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "master_lab/packages/GP001/release/config.json",
    "folder": "master_lab/",
    "lang": "JSON",
    "lines": 10,
    "bytes": 304,
    "role": "Mã nguồn JSON thuộc phân hệ master_lab/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "master_lab/templates/bao_gia_dich_vu.html",
    "folder": "master_lab/",
    "lang": "HTML",
    "lines": 106,
    "bytes": 6714,
    "role": "Mã nguồn HTML thuộc phân hệ master_lab/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "master_lab/templates/bien_ban_ban_giao_nghiem_thu.html",
    "folder": "master_lab/",
    "lang": "HTML",
    "lines": 80,
    "bytes": 6005,
    "role": "Mã nguồn HTML thuộc phân hệ master_lab/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "master_lab/templates/dieu_khoan_su_dung_ban_quyen.html",
    "folder": "master_lab/",
    "lang": "HTML",
    "lines": 65,
    "bytes": 5614,
    "role": "Mã nguồn HTML thuộc phân hệ master_lab/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "master_lab/templates/hop_dong_dich_vu.html",
    "folder": "master_lab/",
    "lang": "HTML",
    "lines": 117,
    "bytes": 9817,
    "role": "Mã nguồn HTML thuộc phân hệ master_lab/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "master_lab/templates/phieu_bao_hanh_ky_thuat.html",
    "folder": "master_lab/",
    "lang": "HTML",
    "lines": 60,
    "bytes": 4601,
    "role": "Mã nguồn HTML thuộc phân hệ master_lab/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "modules/mod_card_payment/CMakeLists.txt",
    "folder": "modules/",
    "lang": "CMake",
    "lines": 23,
    "bytes": 846,
    "role": "Tệp mã nguồn / cấu hình dự án.",
    "symbols": [
     "mod_card_payment"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "modules/mod_card_payment/mod_card_payment.cpp",
    "folder": "modules/",
    "lang": "C++",
    "lines": 1302,
    "bytes": 70289,
    "role": "Plugin DLL #3: Tích hợp máy cà thẻ SmartPOS (ECR), handshake, kết toán lô & quản lý phí thẻ.",
    "symbols": [
     "array",
     "getenv",
     "isdigit",
     "max",
     "min",
     "now",
     "object",
     "parse",
     "round",
     "snprintf",
     "stod",
     "strftime"
    ],
    "deps": [
     "IModulePlugin.hpp",
     "sqlite3.h"
    ],
    "apis": [
     "/api/card/charge",
     "/api/card/config",
     "/api/card/settle",
     "/api/card/status",
     "/api/card/test-connection",
     "/api/card/transactions",
     "/api/card/void"
    ],
    "tables": [
     "audit_logs",
     "card_terminal_catalog",
     "card_terminal_config",
     "card_transactions",
     "local_license_cache"
    ]
   },
   {
    "path": "modules/mod_media_stream/CMakeLists.txt",
    "folder": "modules/",
    "lang": "CMake",
    "lines": 24,
    "bytes": 876,
    "role": "Tệp mã nguồn / cấu hình dự án.",
    "symbols": [
     "mod_media_stream"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "modules/mod_media_stream/embedded_web_assets.hpp",
    "folder": "modules/",
    "lang": "C++ Header",
    "lines": 15,
    "bytes": 1319085,
    "role": "Mã nguồn C++ Header thuộc phân hệ modules/",
    "symbols": [
     "string"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "modules/mod_media_stream/mod_media_stream.cpp",
    "folder": "modules/",
    "lang": "C++",
    "lines": 938,
    "bytes": 53051,
    "role": "Plugin DLL #1: Streaming nhạc/video HTTP Range 206, HMAC-SHA256 Ticket, Jukebox Queue/Vote, 10-Band EQ & Lịch phát.",
    "symbols": [
     "array",
     "clamp",
     "exists",
     "get_admin_media_dsp_js",
     "get_jukebox_engine_js",
     "get_pos_jukebox_js",
     "isspace",
     "max",
     "object",
     "parse",
     "snprintf",
     "stoi"
    ],
    "deps": [
     "IModulePlugin.hpp",
     "sqlite3.h"
    ],
    "apis": [
     "/api/media/ducking",
     "/api/media/eq/apply",
     "/api/media/eq/presets",
     "/api/media/jukebox/bar_display",
     "/api/media/jukebox/playback",
     "/api/media/jukebox/remove",
     "/api/media/jukebox/request",
     "/api/media/jukebox/skip",
     "/api/media/jukebox/status",
     "/api/media/jukebox/vote",
     "/api/media/tracks"
    ],
    "tables": [
     "media_eq_presets",
     "media_jukebox_queue",
     "media_jukebox_votes",
     "media_time_schedules",
     "media_tracks",
     "signed",
     "store_settings",
     "tables_areas"
    ]
   },
   {
    "path": "modules/mod_media_stream/yt_audio_helper.cpp",
    "folder": "modules/",
    "lang": "C++",
    "lines": 1264,
    "bytes": 50338,
    "role": "Trợ lý tải/stream âm thanh YouTube Offline qua yt-dlp cho mod_media_stream.",
    "symbols": [
     "array",
     "copy_file",
     "create_directories",
     "current_path",
     "exists",
     "file_size",
     "hours",
     "is_regular_file",
     "min",
     "move",
     "now",
     "parse"
    ],
    "deps": [
     "httplib.h",
     "nlohmann/json.hpp"
    ],
    "apis": [
     "/api/media/stream-yt",
     "/api/media/youtube/add",
     "/api/media/youtube/download-offline",
     "/api/media/youtube/edit",
     "/api/media/youtube/job-status",
     "/api/media/youtube/preview",
     "/api/media/youtube/update-ytdlp"
    ],
    "tables": [
     "YouTube",
     "media_jukebox_queue",
     "media_tracks"
    ]
   },
   {
    "path": "modules/mod_network_qos/CMakeLists.txt",
    "folder": "modules/",
    "lang": "CMake",
    "lines": 20,
    "bytes": 797,
    "role": "Tệp mã nguồn / cấu hình dự án.",
    "symbols": [
     "mod_network_qos"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "modules/mod_network_qos/embedded_web_assets.hpp",
    "folder": "modules/",
    "lang": "C++ Header",
    "lines": 9,
    "bytes": 74531,
    "role": "Mã nguồn C++ Header thuộc phân hệ modules/",
    "symbols": [
     "string"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "modules/mod_network_qos/mod_network_qos.cpp",
    "folder": "modules/",
    "lang": "C++",
    "lines": 1697,
    "bytes": 89668,
    "role": "Plugin DLL #2: WiFi Marketing Portal, thu thập Leads và điều khiển Router QoS (EdgeRouter SSH / MikroTik).",
    "symbols": [
     "absolute",
     "array",
     "copy_file",
     "create_directories",
     "exists",
     "find",
     "get_wifi_portal_js",
     "getenv",
     "getline",
     "max",
     "now",
     "object"
    ],
    "deps": [
     "IModulePlugin.hpp"
    ],
    "apis": [
     "/api/auth/login",
     "/api/login",
     "/api/network/config",
     "/api/network/devices",
     "/api/network/isolation/apply",
     "/api/network/noc",
     "/api/network/qos/set",
     "/api/network/test-connection",
     "/api/network/whitelist",
     "/api/s/"
    ],
    "tables": [
     "signed"
    ]
   },
   {
    "path": "shared/include/ConfigManager.hpp",
    "folder": "shared/",
    "lang": "C++ Header",
    "lines": 420,
    "bytes": 17933,
    "role": "Đọc config.json, tham số CLI (--port, --database, --web) và tự động phân giải đường dẫn chạy.",
    "symbols": [
     "canonical",
     "copy_file",
     "create_directories",
     "current_path",
     "exists",
     "getenv",
     "object",
     "parse",
     "path",
     "stoi",
     "AppConfig"
    ],
    "deps": [
     "nlohmann/json.hpp"
    ],
    "apis": [],
    "tables": [
     "build",
     "config",
     "exe"
    ]
   },
   {
    "path": "shared/include/IModulePlugin.hpp",
    "folder": "shared/",
    "lang": "C++ Header",
    "lines": 86,
    "bytes": 3166,
    "role": "Giao diện chuẩn C++ (IModulePlugin, CoreContext, ModuleMetadata) cho mọi Plugin DLL động.",
    "symbols": [
     "CoreContext",
     "IModulePlugin",
     "ModuleMetadata"
    ],
    "deps": [
     "httplib.h",
     "nlohmann/json.hpp"
    ],
    "apis": [],
    "tables": []
   },
   {
    "path": "shared/include/PluginManager.hpp",
    "folder": "shared/",
    "lang": "C++ Header",
    "lines": 74,
    "bytes": 2468,
    "role": "Quản lý nạp/gỡ nóng DLL (LoadLibrary/dlopen), kiểm tra chữ ký .sig trước khi nạp vào RAM.",
    "symbols": [
     "LoadedPluginRecord",
     "PluginManager"
    ],
    "deps": [
     "IModulePlugin.hpp"
    ],
    "apis": [],
    "tables": []
   },
   {
    "path": "shared/include/auth.hpp",
    "folder": "shared/",
    "lang": "C++ Header",
    "lines": 65,
    "bytes": 2133,
    "role": "Header thư viện lõi dùng chung cho cả Master & Slave.",
    "symbols": [
     "AuthService",
     "SessionUser"
    ],
    "deps": [
     "httplib.h",
     "nlohmann/json.hpp"
    ],
    "apis": [],
    "tables": [
     "HTTP"
    ]
   },
   {
    "path": "shared/include/body_parser.hpp",
    "folder": "shared/",
    "lang": "C++ Header",
    "lines": 48,
    "bytes": 1412,
    "role": "Header thư viện lõi dùng chung cho cả Master & Slave.",
    "symbols": [
     "object",
     "BodyParser"
    ],
    "deps": [
     "httplib.h",
     "nlohmann/json.hpp"
    ],
    "apis": [],
    "tables": [
     "key",
     "query"
    ]
   },
   {
    "path": "shared/include/db.hpp",
    "folder": "shared/",
    "lang": "C++ Header",
    "lines": 62,
    "bytes": 1717,
    "role": "Header thư viện lõi dùng chung cho cả Master & Slave.",
    "symbols": [
     "Database"
    ],
    "deps": [
     "nlohmann/json.hpp"
    ],
    "apis": [],
    "tables": []
   },
   {
    "path": "shared/include/embedded_favicons.hpp",
    "folder": "shared/",
    "lang": "C++ Header",
    "lines": 3962,
    "bytes": 397559,
    "role": "Header thư viện lõi dùng chung cho cả Master & Slave.",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "shared/include/gemini_client.hpp",
    "folder": "shared/",
    "lang": "C++ Header",
    "lines": 917,
    "bytes": 39760,
    "role": "Client gọi Google Gemini API phục vụ AI Proxy, OCR hóa đơn, Tạo ảnh, Copilot & Dịch I18N.",
    "symbols": [
     "array",
     "find",
     "isdigit",
     "minutes",
     "now",
     "parse",
     "sort",
     "stable_sort",
     "stoi",
     "string",
     "to_string",
     "CachedModels"
    ],
    "deps": [],
    "apis": [
     "/api/whoami-v2"
    ],
    "tables": []
   },
   {
    "path": "shared/include/handlers.hpp",
    "folder": "shared/",
    "lang": "C++ Header",
    "lines": 44,
    "bytes": 2221,
    "role": "Header thư viện lõi dùng chung cho cả Master & Slave.",
    "symbols": [
     "object",
     "ApiHandlers"
    ],
    "deps": [
     "httplib.h",
     "nlohmann/json.hpp"
    ],
    "apis": [],
    "tables": []
   },
   {
    "path": "shared/include/license.hpp",
    "folder": "shared/",
    "lang": "C++ Header",
    "lines": 70,
    "bytes": 2305,
    "role": "Header thư viện lõi dùng chung cho cả Master & Slave.",
    "symbols": [
     "LicenseService",
     "SaasModule"
    ],
    "deps": [
     "nlohmann/json.hpp"
    ],
    "apis": [],
    "tables": []
   },
   {
    "path": "shared/include/license_crypto.hpp",
    "folder": "shared/",
    "lang": "C++ Header",
    "lines": 318,
    "bytes": 13170,
    "role": "Thư viện mật mã ECDSA P-256 SHA-256 (Windows CNG): ký & kiểm chứng chứng thư bản quyền và chữ ký .dll.sig v2.",
    "symbols": [
     "memcpy",
     "setfill",
     "setw",
     "sha256",
     "stoul",
     "to_string",
     "toupper"
    ],
    "deps": [
     "auth.hpp"
    ],
    "apis": [],
    "tables": []
   },
   {
    "path": "shared/include/payos_client.hpp",
    "folder": "shared/",
    "lang": "C++ Header",
    "lines": 300,
    "bytes": 11485,
    "role": "Mã nguồn C++ Header thuộc phân hệ shared/",
    "symbols": [
     "parse",
     "sha256",
     "sscanf",
     "to_string",
     "tolower",
     "transform"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "shared/include/pin_vault.hpp",
    "folder": "shared/",
    "lang": "C++ Header",
    "lines": 123,
    "bytes": 4958,
    "role": "Header thư viện lõi dùng chung cho cả Master & Slave.",
    "symbols": [
     "all_of",
     "create_directories",
     "isdigit",
     "sha256",
     "snprintf",
     "sscanf",
     "to_string"
    ],
    "deps": [
     "auth.hpp"
    ],
    "apis": [],
    "tables": []
   },
   {
    "path": "shared/include/pos_bcrypt.h",
    "folder": "shared/",
    "lang": "C/C++ Header",
    "lines": 27,
    "bytes": 702,
    "role": "Header thư viện lõi dùng chung cho cả Master & Slave.",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "shared/include/rate_limiter.hpp",
    "folder": "shared/",
    "lang": "C++ Header",
    "lines": 215,
    "bytes": 8470,
    "role": "Header thư viện lõi dùng chung cho cả Master & Slave.",
    "symbols": [
     "all_of",
     "getline",
     "hours",
     "isdigit",
     "minutes",
     "now",
     "seconds",
     "stoi",
     "tolower",
     "transform",
     "FailState",
     "RateLimiter"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "shared/include/upload_guard.hpp",
    "folder": "shared/",
    "lang": "C++ Header",
    "lines": 288,
    "bytes": 12373,
    "role": "Header thư viện lõi dùng chung cho cả Master & Slave.",
    "symbols": [
     "create_directories",
     "isalnum",
     "tolower",
     "transform",
     "weakly_canonical",
     "UploadGuard",
     "UploadKind",
     "ValidatedUpload"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "shared/include/vietqr_emvco.hpp",
    "folder": "shared/",
    "lang": "C++ Header",
    "lines": 522,
    "bytes": 19408,
    "role": "Header thư viện lõi dùng chung cho cả Master & Slave.",
    "symbols": [
     "abs",
     "all_of",
     "encodeByteM",
     "isalnum",
     "move",
     "snprintf",
     "string",
     "to_string",
     "toupper",
     "QrMatrix",
     "VersionSpecM"
    ],
    "deps": [],
    "apis": [],
    "tables": [
     "EMVCo"
    ]
   },
   {
    "path": "shared/src/PluginManager.cpp",
    "folder": "shared/",
    "lang": "C++",
    "lines": 330,
    "bytes": 12864,
    "role": "Triển khai nạp DLL động, kiểm chứng chữ ký ECDSA .sig v2 và truyền CoreContext/Event Bus.",
    "symbols": [
     "array",
     "buildDllSigPayload",
     "create_directories",
     "directory_iterator",
     "dispatchEvent",
     "exists",
     "getModulesStatusMatrix",
     "instance",
     "is_directory",
     "loadPlugin",
     "now",
     "path"
    ],
    "deps": [
     "PluginManager.hpp",
     "license_crypto.hpp"
    ],
    "apis": [],
    "tables": []
   },
   {
    "path": "shared/src/auth.cpp",
    "folder": "shared/",
    "lang": "C++",
    "lines": 468,
    "bytes": 15814,
    "role": "Dịch vụ xác thực, băm mật khẩu bcrypt/SHA-256, sinh/xác thực token phiên và chống brute-force.",
    "symbols": [
     "AuthService",
     "activeSessionCount",
     "authenticate",
     "clearAllSessions",
     "createSession",
     "destroySession",
     "extractToken",
     "formatClearCookie",
     "formatCookie",
     "hasRole",
     "hashPassword",
     "instance"
    ],
    "deps": [
     "auth.hpp",
     "db.hpp",
     "pos_bcrypt.h"
    ],
    "apis": [],
    "tables": [
     "saas_settings",
     "user",
     "users"
    ]
   },
   {
    "path": "shared/src/body_parser.cpp",
    "folder": "shared/",
    "lang": "C++",
    "lines": 126,
    "bytes": 3332,
    "role": "Phân tích body HTTP (JSON, form-urlencoded, multipart/form-data upload file ảnh/nhạc/tài liệu).",
    "symbols": [
     "getAction",
     "getParam",
     "getline",
     "hasParam",
     "object",
     "parse",
     "parseBody",
     "parseFormUrlEncoded",
     "to_string",
     "urlDecode"
    ],
    "deps": [
     "body_parser.hpp"
    ],
    "apis": [],
    "tables": []
   },
   {
    "path": "shared/src/db.cpp",
    "folder": "shared/",
    "lang": "C++",
    "lines": 234,
    "bytes": 7579,
    "role": "Lớp bao SQLite3 (WAL mode, mutex thread-safe, prepared statements, query trả JSON).",
    "symbols": [
     "array",
     "beginTransaction",
     "bindParams",
     "close",
     "commit",
     "execute",
     "getLastError",
     "instance",
     "isOpen",
     "object",
     "open",
     "query"
    ],
    "deps": [
     "db.hpp"
    ],
    "apis": [],
    "tables": []
   },
   {
    "path": "shared/src/pos_bcrypt.c",
    "folder": "shared/",
    "lang": "C",
    "lines": 628,
    "bytes": 23473,
    "role": "Tệp mã nguồn / cấu hình dự án.",
    "symbols": [
     "BlowfishContext"
    ],
    "deps": [
     "pos_bcrypt.h"
    ],
    "apis": [],
    "tables": [
     "raw"
    ]
   },
   {
    "path": "slave/src/hikvision_isapi.hpp",
    "folder": "slave/",
    "lang": "C++ Header",
    "lines": 365,
    "bytes": 15243,
    "role": "Tệp mã nguồn / cấu hình dự án.",
    "symbols": [
     "array",
     "extractAttr",
     "extractXmlTag",
     "makeCnonce",
     "md5Hex",
     "object",
     "parse",
     "setfill",
     "setw",
     "to_string",
     "transform",
     "IsapiClient"
    ],
    "deps": [
     "httplib.h",
     "nlohmann/json.hpp"
    ],
    "apis": [],
    "tables": [
     "Hikvision"
    ]
   },
   {
    "path": "slave/src/main_slave.cpp",
    "folder": "slave/",
    "lang": "C++",
    "lines": 1747,
    "bytes": 106821,
    "role": "Điểm khởi chạy Slave Edge Server (:8501), kiểm tra toàn vẹn Web SHA-256, nạp 3 Plugin DLL, khởi chạy WAN Tunnel & Updater.",
    "symbols": [
     "array",
     "atoi",
     "buildCanonicalPayload",
     "buildDllSigPayload",
     "create_directories",
     "directory_iterator",
     "ensureReady",
     "ensureSchema",
     "exists",
     "formatClearCookie",
     "getenv",
     "getline"
    ],
    "deps": [
     "ConfigManager.hpp",
     "PluginManager.hpp",
     "auth.hpp",
     "db.hpp",
     "httplib.h",
     "license.hpp",
     "pin_vault.hpp",
     "slave_handlers.hpp",
     "slave_net_info.h",
     "slave_tunnel.h",
     "slave_updater.h"
    ],
    "apis": [
     "/api/auth",
     "/api/card_payment/",
     "/api/categories",
     "/api/finance",
     "/api/health",
     "/api/license",
     "/api/license/ack",
     "/api/license/poll",
     "/api/media",
     "/api/media/",
     "/api/media/ducking",
     "/api/media/eq/apply",
     "/api/media/jukebox/playback",
     "/api/media/jukebox/remove",
     "/api/media/jukebox/request"
    ],
    "tables": [
     "SET",
     "audit_logs",
     "cash_transactions",
     "finance_expenses",
     "local_license_cache",
     "main",
     "orders",
     "pos_shifts",
     "pragma_table_info",
     "security_incidents",
     "sqlite_master",
     "src_db",
     "store_settings",
     "users",
     "wifi_marketing_leads"
    ]
   },
   {
    "path": "slave/src/printer_bridge.hpp",
    "folder": "slave/",
    "lang": "C++ Header",
    "lines": 276,
    "bytes": 13052,
    "role": "Cầu nối in hóa đơn nhiệt ESC/POS qua TCP LAN / Windows Spooler và lệnh mở két tiền.",
    "symbols": [
     "abs",
     "max",
     "min",
     "reverse",
     "string",
     "to_string",
     "PrinterBridge"
    ],
    "deps": [
     "httplib.h",
     "nlohmann/json.hpp"
    ],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/src/slave_dot6_handlers.cpp",
    "folder": "slave/",
    "lang": "C++",
    "lines": 2796,
    "bytes": 151327,
    "role": "Các API mở rộng Đợt 6–7: Bảng ca real-time HR-11 (/api/hr/*), Chấm công Hikvision, Chống spam QR, Thanh toán & In nhiệt.",
    "symbols": [
     "array",
     "bankIdToBin",
     "base64Decode",
     "buildCashDrawerPulse",
     "buildEmvCoPayload",
     "buildOfflineVietQrSvg",
     "buildReceiptEscPos",
     "cancelPaymentLink",
     "createPaymentLink",
     "create_directories",
     "decryptSecret",
     "encryptSecret"
    ],
    "deps": [
     "ConfigManager.hpp",
     "auth.hpp",
     "body_parser.hpp",
     "gemini_client.hpp",
     "handlers.hpp",
     "hikvision_isapi.hpp",
     "license.hpp",
     "printer_bridge.hpp",
     "rate_limiter.hpp",
     "slave_dot6_handlers.hpp",
     "upload_guard.hpp",
     "vietqr_emvco.hpp"
    ],
    "apis": [
     "/api/attendance/hikvision/devices",
     "/api/attendance/hikvision/event",
     "/api/attendance/hikvision/poll",
     "/api/attendance/hikvision/sync-users",
     "/api/attendance/hikvision/test",
     "/api/hr/live-board",
     "/api/hr/shift-status",
     "/api/i18n/ai-translate",
     "/api/i18n/catalog",
     "/api/i18n/publish",
     "/api/i18n/save",
     "/api/payment/vietqr_payload",
     "/api/payment/vietqr_svg",
     "/api/payos/cancel",
     "/api/payos/config"
    ],
    "tables": [
     "Master",
     "SET",
     "attendance_devices",
     "attendance_raw_logs",
     "attendances",
     "audit_logs",
     "categories",
     "i18n_catalog",
     "local_license_cache",
     "order_items",
     "orders",
     "payment_transactions",
     "payos_transactions",
     "products",
     "promotions"
    ]
   },
   {
    "path": "slave/src/slave_dot6_handlers.hpp",
    "folder": "slave/",
    "lang": "C++ Header",
    "lines": 48,
    "bytes": 1840,
    "role": "Tệp mã nguồn / cấu hình dự án.",
    "symbols": [
     "Dot6Handlers"
    ],
    "deps": [
     "db.hpp",
     "httplib.h",
     "nlohmann/json.hpp"
    ],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/src/slave_finance_reports_handlers.cpp",
    "folder": "slave/",
    "lang": "C++",
    "lines": 1430,
    "bytes": 82609,
    "role": "Mã nguồn C++ thuộc phân hệ slave/",
    "symbols": [
     "abs",
     "array",
     "getParam",
     "handleFinance",
     "handleReports",
     "instance",
     "localtime",
     "max",
     "min",
     "object",
     "round",
     "snprintf"
    ],
    "deps": [],
    "apis": [],
    "tables": [
     "SET",
     "app_notifications",
     "attendances",
     "audit_logs",
     "cash_transactions",
     "categories",
     "dates",
     "finance_expenses",
     "kitchen_service_logs",
     "material_transactions",
     "order_items",
     "orders",
     "payment_transactions",
     "pos_shifts",
     "products"
    ]
   },
   {
    "path": "slave/src/slave_handler_ctx.hpp",
    "folder": "slave/",
    "lang": "C++ Header",
    "lines": 86,
    "bytes": 4374,
    "role": "Mã nguồn C++ Header thuộc phân hệ slave/",
    "symbols": [
     "object",
     "ActiveSlaConfig",
     "ShiftCfg"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/src/slave_handlers.cpp",
    "folder": "slave/",
    "lang": "C++",
    "lines": 5739,
    "bytes": 290882,
    "role": "Các API nghiệp vụ cốt lõi Slave: Auth/Login/Owner QR, Đơn hàng, POS, Bàn, Thực đơn, Kho, Chấm công, Ca/Quỹ, Báo cáo, Cài đặt.",
    "symbols": [
     "all_of",
     "array",
     "autoProcessShifts",
     "base64Decode",
     "buildDishImagePrompt",
     "callMasterAiProxy",
     "closeStaffAttendance",
     "computeAttendancePay",
     "computeElapsedMinutesSql",
     "computePromoDiscount",
     "copy_file",
     "createOrderAlert"
    ],
    "deps": [
     "ConfigManager.hpp",
     "PluginManager.hpp",
     "auth.hpp",
     "body_parser.hpp",
     "db.hpp",
     "gemini_client.hpp",
     "handlers.hpp",
     "hikvision_isapi.hpp",
     "license.hpp",
     "pin_vault.hpp",
     "pos_bcrypt.h",
     "printer_bridge.hpp"
    ],
    "apis": [
     "/api/advertising",
     "/api/ai/copilot",
     "/api/ai/proxy",
     "/api/ai/quota",
     "/api/ai/test",
     "/api/auth",
     "/api/categories",
     "/api/cloud_backup",
     "/api/finance",
     "/api/license",
     "/api/license/ping",
     "/api/license_client",
     "/api/local_backups",
     "/api/local_backups/create",
     "/api/local_backups/download"
    ],
    "tables": [
     "Category",
     "Product",
     "SET",
     "action",
     "ad_slides",
     "app_notifications",
     "attendances",
     "audit_logs",
     "categories",
     "customers",
     "finance_expenses",
     "first",
     "kitchen_service_logs",
     "kpi_logs",
     "kpi_sla_settings"
    ]
   },
   {
    "path": "slave/src/slave_handlers.hpp",
    "folder": "slave/",
    "lang": "C++ Header",
    "lines": 42,
    "bytes": 1901,
    "role": "Tệp mã nguồn / cấu hình dự án.",
    "symbols": [
     "ApiHandlers"
    ],
    "deps": [
     "httplib.h",
     "nlohmann/json.hpp"
    ],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/src/slave_hr_handlers.cpp",
    "folder": "slave/",
    "lang": "C++",
    "lines": 2326,
    "bytes": 138657,
    "role": "Mã nguồn C++ thuộc phân hệ slave/",
    "symbols": [
     "abs",
     "array",
     "base64Decode",
     "buildInvoiceOcrPromptAndSchema",
     "create_directories",
     "geminiGenerateContentText",
     "getParam",
     "handleDot6Operations",
     "handleOperations",
     "instance",
     "isspace",
     "max"
    ],
    "deps": [],
    "apis": [],
    "tables": [
     "COGS",
     "OPEX",
     "SET",
     "app_notifications",
     "attendances",
     "audit_logs",
     "customers",
     "earliest",
     "finance_expenses",
     "kpi_logs",
     "kpi_sla_settings",
     "live",
     "material_batches",
     "material_transactions",
     "material_uom_presets"
    ]
   },
   {
    "path": "slave/src/slave_license.cpp",
    "folder": "slave/",
    "lang": "C++",
    "lines": 1055,
    "bytes": 51285,
    "role": "Xác thực chữ ký ECDSA P-256 cục bộ, khóa Hardware ID, chống sửa bảng local_license_cache và chống lùi đồng hồ.",
    "symbols": [
     "LicenseService",
     "activateLicense",
     "array",
     "buildCanonicalPayload",
     "buildCanonicalPayloadV2",
     "computeRightsRevision",
     "difftime",
     "ensureTableExists",
     "find",
     "getCatalog",
     "getEnabledModules",
     "getHardwareFactors"
    ],
    "deps": [
     "ConfigManager.hpp",
     "auth.hpp",
     "db.hpp",
     "httplib.h",
     "license.hpp",
     "license_crypto.hpp"
    ],
    "apis": [
     "/api/license/verify"
    ],
    "tables": [
     "SET",
     "local",
     "local_license_cache",
     "store_settings"
    ]
   },
   {
    "path": "slave/src/slave_license_handlers.cpp",
    "folder": "slave/",
    "lang": "C++",
    "lines": 203,
    "bytes": 9490,
    "role": "API kích hoạt/đồng bộ bản quyền, kiểm soát bật/chặn 18 modules và Self-Billing VietQR phía Slave.",
    "symbols": [
     "encode_url",
     "getParam",
     "handleLicense",
     "handleLicenseClient",
     "instance",
     "now",
     "object",
     "parse",
     "string",
     "thread",
     "time"
    ],
    "deps": [
     "ConfigManager.hpp",
     "auth.hpp",
     "body_parser.hpp",
     "db.hpp",
     "handlers.hpp",
     "license.hpp"
    ],
    "apis": [
     "/api/billing/create_order"
    ],
    "tables": [
     "local_license_cache"
    ]
   },
   {
    "path": "slave/src/slave_local_ssl.hpp",
    "folder": "slave/",
    "lang": "C++ Header",
    "lines": 430,
    "bytes": 18007,
    "role": "Mã nguồn C++ Header thuộc phân hệ slave/",
    "symbols": [
     "create_directories",
     "exists",
     "fclose",
     "fopen",
     "snprintf",
     "stable_sort",
     "time",
     "LocalSslManager",
     "LocalSslPaths"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/src/slave_mobile_staff.hpp",
    "folder": "slave/",
    "lang": "C++ Header",
    "lines": 1396,
    "bytes": 76970,
    "role": "Mã nguồn C++ Header thuộc phân hệ slave/",
    "symbols": [
     "array",
     "base64Encode",
     "buildIosMobileConfig",
     "create_directories",
     "exists",
     "formatClearCookie",
     "formatCookie",
     "instance",
     "json",
     "max",
     "min",
     "move"
    ],
    "deps": [],
    "apis": [
     "/api/mobile_faceid/active_shifts",
     "/api/mobile_faceid/admin_close_shift",
     "/api/mobile_faceid/enroll",
     "/api/mobile_faceid/login",
     "/api/mobile_faceid/pin_policy",
     "/api/mobile_faceid/profiles",
     "/api/mobile_faceid/punch",
     "/api/mobile_faceid/shift_reason",
     "/api/mobile_faceid/status",
     "/api/ssl/ca.crt",
     "/api/ssl/cybernexus-ca.mobileconfig",
     "/api/ssl/info",
     "/api/staff/devices",
     "/api/staff/devices/action",
     "/api/staff_mobile/alerts"
    ],
    "tables": [
     "SET",
     "attendances",
     "order_items",
     "orders",
     "products",
     "staff_devices",
     "staff_face_profiles",
     "staff_push_subscriptions",
     "store_settings",
     "users"
    ]
   },
   {
    "path": "slave/src/slave_net_info.h",
    "folder": "slave/",
    "lang": "C/C++ Header",
    "lines": 260,
    "bytes": 11121,
    "role": "Quét card mạng LAN/IP vật lý máy chủ quán phục vụ sinh mã QR bàn chính xác.",
    "symbols": [
     "instance",
     "parse",
     "stod",
     "stoi",
     "time",
     "to_string",
     "wstring",
     "SlaveNetInfoService",
     "StoreNetGeoInfo"
    ],
    "deps": [
     "db.hpp",
     "httplib.h",
     "nlohmann/json.hpp"
    ],
    "apis": [],
    "tables": [
     "store_settings"
    ]
   },
   {
    "path": "slave/src/slave_order_handlers.cpp",
    "folder": "slave/",
    "lang": "C++",
    "lines": 2693,
    "bytes": 170100,
    "role": "Mã nguồn C++ thuộc phân hệ slave/",
    "symbols": [
     "abs",
     "array",
     "bankIdToBin",
     "buildEmvCoPayload",
     "dispatchWebPushToWorkingStaffAsync",
     "encode_url",
     "find",
     "getOrCreateStoreSecret",
     "getParam",
     "handleDot6Orders",
     "handleOrders",
     "hmacSha256Hex"
    ],
    "deps": [],
    "apis": [],
    "tables": [
     "Draft",
     "app_notifications",
     "audit_logs",
     "items",
     "kitchen_service_logs",
     "order_alerts",
     "order_items",
     "order_reviews",
     "orders",
     "payment_transactions",
     "products",
     "promotions",
     "store_settings",
     "tables_areas"
    ]
   },
   {
    "path": "slave/src/slave_tunnel.h",
    "folder": "slave/",
    "lang": "C/C++ Header",
    "lines": 120,
    "bytes": 3147,
    "role": "Client Reverse Long-Polling duy trì kết nối WAN tới Master nhận lệnh OTA, Reset PIN, thông báo tức thì.",
    "symbols": [
     "put_time",
     "time",
     "SlaveTunnelStatus"
    ],
    "deps": [
     "nlohmann/json.hpp"
    ],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/src/slave_updater.h",
    "folder": "slave/",
    "lang": "C/C++ Header",
    "lines": 521,
    "bytes": 24308,
    "role": "Cơ chế tải, kiểm chứng SHA-256, giải nén và cập nhật OTA an toàn cho Slave.",
    "symbols": [
     "array",
     "copy_file",
     "create_directories",
     "exists",
     "exit",
     "instance",
     "max",
     "milliseconds",
     "parse",
     "recursive_directory_iterator",
     "relative",
     "remove_all"
    ],
    "deps": [
     "ConfigManager.hpp",
     "auth.hpp",
     "db.hpp",
     "httplib.h",
     "nlohmann/json.hpp"
    ],
    "apis": [
     "/api/updates/download",
     "/api/updates/latest"
    ],
    "tables": [
     "OTA",
     "SET",
     "app_notifications",
     "orders",
     "store_settings"
    ]
   },
   {
    "path": "slave/web/admin-manifest.json",
    "folder": "slave/",
    "lang": "JSON",
    "lines": 32,
    "bytes": 799,
    "role": "Mã nguồn JSON thuộc phân hệ slave/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/admin.html",
    "folder": "slave/",
    "lang": "HTML",
    "lines": 5933,
    "bytes": 549772,
    "role": "Màn hình Quản trị Chủ quán: 4 nhóm / 11 tab (Dashboard, Bàn, Hóa đơn, Mặt hàng, Nhóm, Kho/Công/Lương/KPI, Nhân sự, Hiệu suất, Kế toán, Media, Cài đặt).",
    "symbols": [
     "modal-cat-icon",
     "modal-cat-id",
     "modal-cat-name",
     "modal-cat-order",
     "modal-edit-attendance",
     "modal-edit-salary",
     "modal-fin-expense",
     "modal-fin-tax",
     "modal-kpi",
     "modal-mat-category",
     "modal-mat-code",
     "modal-mat-cost",
     "modal-mat-id",
     "modal-mat-minqty",
     "modal-mat-name"
    ],
    "deps": [
     "assets/css/app-tailwind.min.css",
     "assets/images/dishes/default_dish.jpg",
     "assets/images/dishes/dish_1793448692_5cbbfa81.jpg",
     "assets/js/chart.min.js",
     "assets/js/store_brand.js",
     "assets/vendor/fontawesome/css/all.min.css",
     "assets/vendor/qrcode.min.js"
    ],
    "apis": [
     "/api/mobile_faceid/pin_policy",
     "/api/mobile_faceid/shift_reason",
     "/api/payos/config",
     "/api/payos/test",
     "/api/ssl/ca.crt",
     "/api/ssl/cybernexus-ca.mobileconfig",
     "/api/ssl/info"
    ],
    "tables": [
     "Segment"
    ]
   },
   {
    "path": "slave/web/admin_mobile.html",
    "folder": "slave/",
    "lang": "HTML",
    "lines": 580,
    "bytes": 42996,
    "role": "Mã nguồn HTML thuộc phân hệ slave/",
    "symbols": [],
    "deps": [],
    "apis": [
     "/api/products",
     "/api/staff/devices",
     "/api/staff/devices/action",
     "/api/tables",
     "/api/users"
    ],
    "tables": []
   },
   {
    "path": "slave/web/assets/css/admin.css",
    "folder": "slave/",
    "lang": "CSS",
    "lines": 977,
    "bytes": 28750,
    "role": "Mã nguồn CSS thuộc phân hệ slave/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": [
     "liquid"
    ]
   },
   {
    "path": "slave/web/assets/css/admin_mobile.css",
    "folder": "slave/",
    "lang": "CSS",
    "lines": 186,
    "bytes": 4614,
    "role": "Mã nguồn CSS thuộc phân hệ slave/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/assets/css/customer.css",
    "folder": "slave/",
    "lang": "CSS",
    "lines": 414,
    "bytes": 11381,
    "role": "Mã nguồn CSS thuộc phân hệ slave/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/assets/css/liquid-glass.css",
    "folder": "slave/",
    "lang": "CSS",
    "lines": 1372,
    "bytes": 35541,
    "role": "Mã nguồn CSS thuộc phân hệ slave/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": [
     "overriding"
    ]
   },
   {
    "path": "slave/web/assets/css/login.css",
    "folder": "slave/",
    "lang": "CSS",
    "lines": 479,
    "bytes": 9918,
    "role": "Mã nguồn CSS thuộc phân hệ slave/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/assets/css/online_orders.css",
    "folder": "slave/",
    "lang": "CSS",
    "lines": 118,
    "bytes": 3859,
    "role": "Mã nguồn CSS thuộc phân hệ slave/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/assets/css/pos_mobile.css",
    "folder": "slave/",
    "lang": "CSS",
    "lines": 197,
    "bytes": 5101,
    "role": "Mã nguồn CSS thuộc phân hệ slave/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/assets/css/theme.css",
    "folder": "slave/",
    "lang": "CSS",
    "lines": 310,
    "bytes": 14668,
    "role": "Mã nguồn CSS thuộc phân hệ slave/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/assets/css/waiter-cs.css",
    "folder": "slave/",
    "lang": "CSS",
    "lines": 476,
    "bytes": 12789,
    "role": "Mã nguồn CSS thuộc phân hệ slave/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/assets/css/wifi_portal.css",
    "folder": "slave/",
    "lang": "CSS",
    "lines": 461,
    "bytes": 10813,
    "role": "Mã nguồn CSS thuộc phân hệ slave/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/assets/js/admin.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 3037,
    "bytes": 160413,
    "role": "Bộ máy điều hướng 11 tab Quản trị Chủ quán, Dashboard, Bàn QR, Hóa đơn, Sản phẩm & Danh mục.",
    "symbols": [
     "addRecipeRow",
     "addTable",
     "adjustZoom",
     "aiGenerateDishImage",
     "analyzeMenuStyleDNA",
     "applySmartDishCandidate",
     "autoCenterFit",
     "autoCropAndSaveNow",
     "batchAiAssignImages",
     "bindNavigation",
     "classifyOrderChannel",
     "clearOrderHistoryPreset"
    ],
    "deps": [],
    "apis": [],
    "tables": [
     "Header",
     "Media",
     "Stats",
     "backend",
     "breadcrumb",
     "live"
    ]
   },
   {
    "path": "slave/web/assets/js/admin_bom_studio.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 521,
    "bytes": 36174,
    "role": "BOM Studio tập trung (INV-01): thiết lập định mức theo đơn vị gốc ml/g/cái, nhân bản công thức, nhập quy đổi 1.5L/1L -> ml, xuất hủy & kiểm kê hao hụt.",
    "symbols": [
     "addEditorRow",
     "cloneFromSelected",
     "esc",
     "fmt",
     "fmtQty",
     "onSearch",
     "openBomStudio",
     "openSmartUomImportModal",
     "openWasteStocktakeModal",
     "recalcLiveCost",
     "reloadData",
     "renderMatrix"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/assets/js/admin_finance_ecr.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 1644,
    "bytes": 122813,
    "role": "Kế toán ca, Audit chống thất thoát, P&L 3 tháng, Cấu hình VietQR, SmartPOS ECR, AI & Telegram.",
    "symbols": [
     "applySubviewLicenseLock",
     "applySystemUpdate",
     "deleteFinanceExpense",
     "deleteLocalGeminiKey",
     "deletePromotion",
     "dismissSystemUpdate",
     "enforceModuleLicenses",
     "exportFinanceCsv",
     "filterAuditLogs",
     "forEach",
     "handleAdminBadgeUpdateClick",
     "isModuleAllowed"
    ],
    "deps": [],
    "apis": [
     "/api/ai/test",
     "/api/card/config",
     "/api/card/settle",
     "/api/card/status",
     "/api/card/test-connection",
     "/api/card/void",
     "/api/system/updates"
    ],
    "tables": [
     "License",
     "admin"
    ]
   },
   {
    "path": "slave/web/assets/js/admin_inline_ext.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 1216,
    "bytes": 73062,
    "role": "Module JavaScript giao diện Slave (admin_inline_ext.js).",
    "symbols": [
     "adManagerAlert",
     "aiGenerateAdvertisingSlide",
     "applySlidePreset",
     "cancelEditAdvertisingSlide",
     "closeAdPreviewModal",
     "closeBankPickerModal",
     "copyLiveServerUrl",
     "detectServerNetwork",
     "editAdvertisingSlide",
     "filterBankList",
     "formatPreviewSlideLabel",
     "handleAdminLogout"
    ],
    "deps": [],
    "apis": [
     "/api/system/control"
    ],
    "tables": [
     "live",
     "server"
    ]
   },
   {
    "path": "slave/web/assets/js/admin_inventory.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 2232,
    "bytes": 135092,
    "role": "Quản lý kho nguyên vật liệu, Nhập kho thông minh 3 cách (Camera/OCR/Tay) & Công nợ nhà cung cấp.",
    "symbols": [
     "_escInvHtml",
     "_hrNotify",
     "_normalizeAttTs",
     "_payrollFilterParams",
     "_splitStaffNameAndDept",
     "addManualImportRow",
     "addReviewRow",
     "applyAttendanceFilter",
     "attendancePage",
     "calcManualImportTotal",
     "calcReviewTotals",
     "calcTransTotal"
    ],
    "deps": [],
    "apis": [],
    "tables": [
     "admin",
     "tab"
    ]
   },
   {
    "path": "slave/web/assets/js/admin_media_dsp.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 1851,
    "bytes": 102988,
    "role": "Studio Âm thanh 10-Band DSP Equalizer, Audio Ducking, Kho nhạc, YouTube Offline/yt-dlp & Lịch phát tự động.",
    "symbols": [
     "addMediaSchedule",
     "applyBatchGenre",
     "applyEqChanges",
     "autoClassifyMediaTracks",
     "clearUploadQueue",
     "closeConfirmDialog",
     "closeUploadMediaModal",
     "closeYoutubeImportModal",
     "deleteMediaSchedule",
     "deleteMediaTrack",
     "editMediaTrack",
     "editYoutubeTrack"
    ],
    "deps": [],
    "apis": [
     "/api/media/eq/apply",
     "/api/media/eq/presets",
     "/api/media/jukebox/remove",
     "/api/media/jukebox/request",
     "/api/media/jukebox/skip",
     "/api/media/jukebox/status",
     "/api/media/jukebox/vote",
     "/api/media/schedules",
     "/api/media/schedules/delete",
     "/api/media/schedules/save",
     "/api/media/schedules/toggle_master",
     "/api/media/tracks",
     "/api/media/tracks/auto_classify",
     "/api/media/tracks/rescan",
     "/api/media/tracks/save"
    ],
    "tables": [
     "admin"
    ]
   },
   {
    "path": "slave/web/assets/js/admin_mobile_inventory.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 621,
    "bytes": 29250,
    "role": "Mã nguồn JavaScript thuộc phân hệ slave/",
    "symbols": [
     "addManualRow",
     "apiJson",
     "authHeaders",
     "closeImportSheet",
     "closeToolSheet",
     "commitImport",
     "findSimilarMaterial",
     "handleFiles",
     "loadMaterials",
     "mergeDuplicates",
     "notify",
     "onItemFieldChange"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/assets/js/admin_ops_kpi.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 2817,
    "bytes": 188988,
    "role": "Cấu hình SLA cao/thấp điểm, bảng điểm KPI, chấm công/lương & hiệu suất bếp-phục vụ.",
    "symbols": [
     "_applyReceiptStudioControls",
     "_callHikAction",
     "_collectReceiptStudioConfig",
     "_fmtBackupBytes",
     "_showLocalBackupAlert",
     "addSlaSlot",
     "applyGuestLanIsolation",
     "askAiCopilot",
     "assign",
     "closeBillingModal",
     "closeCloudSyncModal",
     "closeMaterialModal"
    ],
    "deps": [],
    "apis": [
     "/api/ai/copilot",
     "/api/attendance/hikvision/devices",
     "/api/attendance/hikvision/poll",
     "/api/attendance/hikvision/sync-users",
     "/api/attendance/hikvision/test",
     "/api/local_backups",
     "/api/local_backups/create",
     "/api/local_backups/restore",
     "/api/mobile_faceid/profiles",
     "/api/network/config",
     "/api/network/devices",
     "/api/network/isolation/apply",
     "/api/network/noc",
     "/api/network/qos/set",
     "/api/network/test-connection"
    ],
    "tables": [
     "KPI",
     "admin",
     "sub"
    ]
   },
   {
    "path": "slave/web/assets/js/api_client.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 67,
    "bytes": 2108,
    "role": "Mã nguồn JavaScript thuộc phân hệ slave/",
    "symbols": [
     "authHeaders",
     "fetchJson",
     "getToken",
     "normalizePath",
     "request"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/assets/js/attendance_kiosk.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 567,
    "bytes": 38069,
    "role": "Logic Bảng ca real-time (polling 5s), chuyển trạng thái ca, Web Check-in/out & Kiosk PIN + Selfie.",
    "symbols": [
     "adminForceStatus",
     "appendPin",
     "authHeaders",
     "captureSelfieBase64",
     "clearPin",
     "init",
     "loadLiveBoard",
     "loadPersonalStatus",
     "map",
     "personalLogin",
     "personalLogout",
     "promptDelivery"
    ],
    "deps": [],
    "apis": [
     "/api/hr/live-board",
     "/api/hr/shift-status",
     "/api/mobile_faceid/pin_policy",
     "/api/mobile_faceid/profiles",
     "/api/mobile_faceid/shift_reason"
    ],
    "tables": []
   },
   {
    "path": "slave/web/assets/js/auth_guard.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 129,
    "bytes": 4714,
    "role": "Mã nguồn JavaScript thuộc phân hệ slave/",
    "symbols": [
     "clearSession",
     "forEach",
     "getRoleHome",
     "isRoleAllowed",
     "logout",
     "redirectToLogin",
     "registerCleanup",
     "requireSession",
     "uncloak"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/assets/js/cn_common_ui.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 142,
    "bytes": 5752,
    "role": "Mã nguồn JavaScript thuộc phân hệ slave/",
    "symbols": [
     "closeLanQrModal",
     "copyCustomerUrl",
     "getCustomerMenuUrl",
     "handleLogout",
     "renderCustomerQr",
     "showLanQrModal"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/assets/js/cn_station_nav.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 315,
    "bytes": 15534,
    "role": "Module điều hướng chuyển trạm dùng chung cho toàn bộ 6 trang Slave (UI-04): 1 thứ tự cố định, lọc tự động theo role & license.",
    "symbols": [
     "MutationObserver",
     "applyAdminKdsVisibility",
     "autoMountAll",
     "cloakInternalLinks",
     "ensureMobileNavControls",
     "getCurrentPath",
     "isStationModuleEnabled",
     "openMobileDrawer",
     "renderStationNav",
     "syncLicenseStations"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/assets/js/customer_app.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 2113,
    "bytes": 117846,
    "role": "Module JavaScript giao diện Slave (customer_app.js).",
    "symbols": [
     "_renderCardCtaHtml",
     "activateTableWifiVip",
     "addItem",
     "applyCatalogI18nDom",
     "applyCustomerPromo",
     "applyFilters",
     "bindSlides",
     "bounceCartButton",
     "callService",
     "changeQty",
     "checkOrderStatus",
     "close"
    ],
    "deps": [],
    "apis": [
     "/api/media/jukebox/request",
     "/api/media/jukebox/status",
     "/api/media/jukebox/vote",
     "/api/wifi/unlock",
     "/api/wifi/vip_status"
    ],
    "tables": [
     "API",
     "indicators",
     "verified"
    ]
   },
   {
    "path": "slave/web/assets/js/date_format_ddmmyy.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 162,
    "bytes": 6051,
    "role": "Module JavaScript giao diện Slave (date_format_ddmmyy.js).",
    "symbols": [
     "enhanceDateInput",
     "formatDateDDMMYY",
     "injectStyles",
     "scanAndEnhance",
     "syncAll",
     "syncInput"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/assets/js/i18n.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 494,
    "bytes": 21966,
    "role": "Module JavaScript giao diện Slave (i18n.js).",
    "symbols": [
     "addEventListener",
     "apiMessage",
     "applyDom",
     "dbText",
     "deepGet",
     "detectInitialLang",
     "ensureLoaded",
     "findReverseTranslation",
     "forEach",
     "formatVars",
     "getElementDefaultText",
     "mergeDict"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/assets/js/image_processor.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 122,
    "bytes": 6934,
    "role": "Module JavaScript giao diện Slave (image_processor.js).",
    "symbols": [
     "canvasToDataUrl",
     "decodeImage",
     "encodeCanvas",
     "fileFromBlob",
     "fileToDataUrl",
     "processCanvas",
     "processFile",
     "toBlob"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/assets/js/jukebox-engine.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 863,
    "bytes": 36834,
    "role": "Audio Engine đa tab Web Audio API + BroadcastChannel + Leader Election chống phát chồng 2 loa.",
    "symbols": [
     "_applyStatus",
     "_autoResumePlayback",
     "_broadcast",
     "_claimLeadership",
     "_handleChannelMessage",
     "_injectMarqueeStyles",
     "_notifyListeners",
     "_resumeLocalAudio",
     "_setupAudioEvents",
     "_setupCrossTabChannel",
     "_setupLeaderElection",
     "_setupWebAudio"
    ],
    "deps": [],
    "apis": [
     "/api/media/eq/presets",
     "/api/media/jukebox/playback",
     "/api/media/jukebox/remove",
     "/api/media/jukebox/request",
     "/api/media/jukebox/skip",
     "/api/media/jukebox/status",
     "/api/media/jukebox/vote"
    ],
    "tables": [
     "mobile",
     "server"
    ]
   },
   {
    "path": "slave/web/assets/js/jukebox_mobile_sheet.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 424,
    "bytes": 23041,
    "role": "Mã nguồn JavaScript thuộc phân hệ slave/",
    "symbols": [
     "addTrack",
     "applyTone",
     "authHeaders",
     "close",
     "ensureDom",
     "ensureStyles",
     "esc",
     "open",
     "playQueued",
     "refreshData",
     "removeQueued",
     "renderList"
    ],
    "deps": [],
    "apis": [
     "/api/media/eq/apply",
     "/api/media/jukebox/playback",
     "/api/media/jukebox/remove",
     "/api/media/jukebox/request",
     "/api/media/jukebox/skip",
     "/api/media/jukebox/status",
     "/api/media/jukebox/vote",
     "/api/media/tracks"
    ],
    "tables": []
   },
   {
    "path": "slave/web/assets/js/kitchen_kds.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 816,
    "bytes": 55304,
    "role": "Module JavaScript giao diện Slave (kitchen_kds.js).",
    "symbols": [
     "archiveKitchenTicket",
     "closeKitchenActionModal",
     "closeLanQrModal",
     "closeLockedDishesModal",
     "copyCustomerUrl",
     "filterLockedDishesModal",
     "getCustomerMenuUrl",
     "handleLogout",
     "loadAllDishesForModal",
     "loadKitchenOrders",
     "markKitchenReady",
     "openKitchenActionModal"
    ],
    "deps": [],
    "apis": [],
    "tables": [
     "counts"
    ]
   },
   {
    "path": "slave/web/assets/js/license_ping.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 142,
    "bytes": 10285,
    "role": "Module JavaScript giao diện Slave (license_ping.js).",
    "symbols": [
     "addEventListener",
     "ping",
     "renderGraceBanner",
     "renderLockModal",
     "runPing",
     "showChanged"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/assets/js/login_unified.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 439,
    "bytes": 17244,
    "role": "Mã nguồn JavaScript thuộc phân hệ slave/",
    "symbols": [
     "addEventListener",
     "backspacePin",
     "clearPin",
     "extractFaceDescriptor",
     "faceTick",
     "getDeviceLabel",
     "getOrCreateDeviceUuid",
     "getSafeRedirectParam",
     "handlePassLogin",
     "hideError",
     "initSessionState",
     "initSslLinks"
    ],
    "deps": [],
    "apis": [
     "/api/mobile_faceid/login",
     "/api/ssl/info"
    ],
    "tables": []
   },
   {
    "path": "slave/web/assets/js/online_orders.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 344,
    "bytes": 28276,
    "role": "Module JavaScript giao diện Slave (online_orders.js).",
    "symbols": [
     "approveCod",
     "cancelOrder",
     "closePayment",
     "confirmDelivery",
     "confirmPayment",
     "escape",
     "load",
     "money",
     "openPayment",
     "render",
     "selectPaymentMethod",
     "sendToKitchen"
    ],
    "deps": [],
    "apis": [],
    "tables": [
     "orders"
    ]
   },
   {
    "path": "slave/web/assets/js/online_orders_page.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 32,
    "bytes": 2363,
    "role": "Module JavaScript giao diện Slave (online_orders_page.js).",
    "symbols": [
     "handleOnlineLogout",
     "renderOnlineBackLinks"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/assets/js/order_waiter.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 1574,
    "bytes": 88764,
    "role": "Module JavaScript giao diện Slave (order_waiter.js).",
    "symbols": [
     "ackKitchenCancellation",
     "ackWaiterAlert",
     "activateMobileAudio",
     "addEventListener",
     "addItemToCart",
     "addNoteToConfirmedItem",
     "addNoteToItem",
     "adjustGuestCount",
     "backToTablesView",
     "changeQty",
     "closeCartBottomSheet",
     "closeLanQrModal"
    ],
    "deps": [],
    "apis": [],
    "tables": [
     "error",
     "locked",
     "newCartItems"
    ]
   },
   {
    "path": "slave/web/assets/js/pos-jukebox.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 1300,
    "bytes": 85524,
    "role": "Jukebox Mini tích hợp ngay trên thanh tiêu đề & modal màn hình POS Thu ngân.",
    "symbols": [
     "_createModalDOM",
     "applyFlatEq",
     "applyPresetValues",
     "applyQuickTone",
     "applyScheduleGenre",
     "checkMediaLicense",
     "closeModal",
     "filterCatalog",
     "handleFileUpload",
     "init",
     "loadCatalog",
     "loadEqPresets"
    ],
    "deps": [],
    "apis": [
     "/api/media/eq/apply",
     "/api/media/eq/presets",
     "/api/media/schedules",
     "/api/media/tracks",
     "/api/media/tracks/rescan",
     "/api/media/tracks/upload"
    ],
    "tables": [
     "queue"
    ]
   },
   {
    "path": "slave/web/assets/js/pos.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 3294,
    "bytes": 200380,
    "role": "Bộ máy POS Thu ngân (giỏ hàng, tính tiền, thanh toán, chia/gộp bàn, giao ca, in bill 80mm).",
    "symbols": [
     "_amountToViTokens",
     "_fmtCountdown",
     "_loadPosVoiceBuffer",
     "_updatePayosStatusUI",
     "ackCancelAlert",
     "ackPosAlert",
     "addToCart",
     "applyDiscount",
     "applyPromoCodeInModal",
     "applyToppings",
     "bindEvents",
     "calcChange"
    ],
    "deps": [],
    "apis": [
     "/api/card/charge",
     "/api/card/status",
     "/api/payos/cancel",
     "/api/payos/create"
    ],
    "tables": [
     "header"
    ]
   },
   {
    "path": "slave/web/assets/js/pos_cfd.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 723,
    "bytes": 34660,
    "role": "Mã nguồn JavaScript thuộc phân hệ slave/",
    "symbols": [
     "addEventListener",
     "decodeAudioData",
     "loadVoiceBuffer",
     "readThree",
     "replace",
     "setInterval",
     "setTimeout",
     "xhrGetJson"
    ],
    "deps": [],
    "apis": [
     "/api/advertising",
     "/api/media/jukebox/status",
     "/api/settings"
    ],
    "tables": []
   },
   {
    "path": "slave/web/assets/js/pos_cfd_bridge.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 227,
    "bytes": 11253,
    "role": "Mã nguồn JavaScript thuộc phân hệ slave/",
    "symbols": [
     "buildPayload",
     "collectCartItems",
     "init",
     "notifyPaid",
     "openDisplay",
     "parseMoney",
     "pushState",
     "syncNow"
    ],
    "deps": [],
    "apis": [
     "/api/pos/cfd_state"
    ],
    "tables": [
     "rendered"
    ]
   },
   {
    "path": "slave/web/assets/js/pos_shift_reports.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 1090,
    "bytes": 74699,
    "role": "Module JavaScript giao diện Slave (pos_shift_reports.js).",
    "symbols": [
     "clearReprintSearch",
     "closeReceiptModal",
     "closeReprintModal",
     "closeRevenueStatsModal",
     "forEach",
     "generateReceiptHtml",
     "handleReprintSearchKeyup",
     "loadReprintOrders",
     "loadRevenueStats",
     "map",
     "openReprintModal",
     "openRevenueStatsModal"
    ],
    "deps": [],
    "apis": [],
    "tables": [
     "pos"
    ]
   },
   {
    "path": "slave/web/assets/js/receipt_template.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 442,
    "bytes": 24049,
    "role": "Module JavaScript giao diện Slave (receipt_template.js).",
    "symbols": [
     "esc",
     "fmtMoney",
     "getConfig",
     "getLabel",
     "normalizeConfig",
     "openNoSaleDrawerModal",
     "printHtmlInIframe",
     "printViaBridgeOrBrowser",
     "renderHtml"
    ],
    "deps": [],
    "apis": [
     "/api/printer/open-drawer",
     "/api/printer/print-receipt"
    ],
    "tables": []
   },
   {
    "path": "slave/web/assets/js/security_utils.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 225,
    "bytes": 8963,
    "role": "Module JavaScript giao diện Slave (security_utils.js).",
    "symbols": [
     "_open",
     "addEventListener",
     "enqueue",
     "escapeHtml",
     "escapeJsAttr",
     "flush",
     "list",
     "logSilentError",
     "renderOfflineVietQr",
     "replace",
     "safeUrl",
     "syncServerSession"
    ],
    "deps": [],
    "apis": [
     "/api/auth",
     "/api/payment/vietqr_svg"
    ],
    "tables": []
   },
   {
    "path": "slave/web/assets/js/staff_mobile_app.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 1374,
    "bytes": 58623,
    "role": "Mã nguồn JavaScript thuộc phân hệ slave/",
    "symbols": [
     "authHeaders",
     "boot",
     "ensureAiModels",
     "enterApp",
     "escapeHtml",
     "extractFaceDescriptor",
     "faceTabLivenessTick",
     "fmtMoney",
     "forceLogoutEndedShift",
     "getTabsForRole",
     "haptic",
     "initPushAndBell"
    ],
    "deps": [],
    "apis": [
     "/api/mobile_faceid/enroll",
     "/api/mobile_faceid/login",
     "/api/mobile_faceid/punch",
     "/api/mobile_faceid/status",
     "/api/ssl/info",
     "/api/staff_mobile/alerts",
     "/api/staff_mobile/cashier_overview",
     "/api/staff_mobile/menu_availability",
     "/api/staff_mobile/push_subscribe",
     "/api/staff_mobile/push_test",
     "/api/staff_mobile/push_unsubscribe",
     "/api/staff_mobile/toggle_soldout",
     "/api/staff_mobile/vapid_key"
    ],
    "tables": []
   },
   {
    "path": "slave/web/assets/js/store_brand.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 310,
    "bytes": 18313,
    "role": "Module JavaScript giao diện Slave (store_brand.js).",
    "symbols": [
     "applyStoreBrand",
     "applyStoreTheme",
     "loadStoreBrand",
     "openCnxDialog",
     "showInPageNotice"
    ],
    "deps": [],
    "apis": [
     "/api/settings"
    ],
    "tables": []
   },
   {
    "path": "slave/web/assets/js/theme.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 99,
    "bytes": 4219,
    "role": "Module JavaScript giao diện Slave (theme.js).",
    "symbols": [
     "addEventListener",
     "apply",
     "createToggle",
     "forEach",
     "tTheme"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/assets/js/virtual-keyboard.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 131,
    "bytes": 6156,
    "role": "Module JavaScript giao diện Slave (virtual-keyboard.js).",
    "symbols": [
     "backspace",
     "bindEvents",
     "clear",
     "close",
     "confirm",
     "createNumpadModal",
     "init",
     "press"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/assets/js/waiter-pwa.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 178,
    "bytes": 8839,
    "role": "Mã nguồn JavaScript thuộc phân hệ slave/",
    "symbols": [
     "MutationObserver",
     "addEventListener",
     "forEach",
     "isIOS",
     "isStandalone",
     "setActiveTab",
     "syncMobileStaffAndBell"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/assets/js/wifi_portal.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 263,
    "bytes": 12957,
    "role": "Module JavaScript giao diện Slave (wifi_portal.js).",
    "symbols": [
     "_wtx",
     "addEventListener",
     "applyWifiTheme",
     "formatVipDuration",
     "initWifiTheme",
     "launchCelebrationConfetti",
     "loadPortalInfo",
     "preventInitialMobileKeyboard",
     "renderSlide",
     "renderSlideDots",
     "switchWifiTab",
     "toggleWifiTheme"
    ],
    "deps": [],
    "apis": [
     "/api/wifi/portal_info",
     "/api/wifi/unlock"
    ],
    "tables": []
   },
   {
    "path": "slave/web/assets/waiter-manifest.json",
    "folder": "slave/",
    "lang": "JSON",
    "lines": 31,
    "bytes": 815,
    "role": "Mã nguồn JSON thuộc phân hệ slave/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/attendance.html",
    "folder": "slave/",
    "lang": "HTML",
    "lines": 203,
    "bytes": 16842,
    "role": "Cổng Chấm công & Theo dõi Ca Real-time (HR-11): 8 trạng thái trực, chấm công Web cá nhân, Kiosk PIN 6 số + Selfie.",
    "symbols": [],
    "deps": [
     "assets/css/app-tailwind.min.css",
     "assets/js/store_brand.js",
     "assets/vendor/fontawesome/css/all.min.css"
    ],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/customer-sw.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 23,
    "bytes": 771,
    "role": "Mã nguồn JavaScript thuộc phân hệ slave/",
    "symbols": [
     "addEventListener",
     "all",
     "forEach",
     "then"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/customer.html",
    "folder": "slave/",
    "lang": "HTML",
    "lines": 799,
    "bytes": 69379,
    "role": "Màn hình Khách hàng quét QR: thực đơn điện tử, đặt món, VietQR động, theo dõi tiến độ, đánh giá sao, Jukebox chọn bài.",
    "symbols": [
     "tab-btn-juke-queue",
     "tab-btn-juke-tracks"
    ],
    "deps": [
     "assets/css/app-tailwind.min.css",
     "assets/css/liquid-glass.css",
     "assets/images/dishes/bm005_mi_goi_bo.jpg",
     "assets/images/dishes/bm008.jpg",
     "assets/images/dishes/bm009.jpg",
     "assets/images/dishes/bm010.jpg",
     "assets/images/dishes/bm011.jpg",
     "assets/images/dishes/bm012.jpg",
     "assets/images/dishes/cf003.jpg",
     "assets/images/dishes/dish_1793438761_26c1602f.jpg",
     "assets/images/dishes/dish_1793438866_74ff69e5.jpg",
     "assets/images/dishes/dish_1793439034_158d1f7c.jpg"
    ],
    "apis": [
     "/api/payment/vietqr_svg"
    ],
    "tables": []
   },
   {
    "path": "slave/web/customer_display.html",
    "folder": "slave/",
    "lang": "HTML",
    "lines": 290,
    "bytes": 17159,
    "role": "Mã nguồn HTML thuộc phân hệ slave/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/i18n_studio.html",
    "folder": "slave/",
    "lang": "HTML",
    "lines": 1001,
    "bytes": 51988,
    "role": "Ứng dụng I18N Studio chỉnh sửa/dịch AI/xuất bản đa ngôn ngữ ngay tại Slave.",
    "symbols": [
     "modal-body",
     "modal-save-btn",
     "modal-title"
    ],
    "deps": [
     "i18n_studio_data.js"
    ],
    "apis": [
     "/api/i18n/ai-translate",
     "/api/i18n/catalog",
     "/api/i18n/publish",
     "/api/i18n/save"
    ],
    "tables": []
   },
   {
    "path": "slave/web/index.html",
    "folder": "slave/",
    "lang": "HTML",
    "lines": 953,
    "bytes": 71980,
    "role": "Màn hình POS Thu ngân: bán hàng, tách/gộp bàn, thanh toán 3 yếu tố, giao ca/sổ quỹ, Jukebox mini.",
    "symbols": [],
    "deps": [
     "assets/css/app-tailwind.min.css",
     "assets/js/store_brand.js",
     "assets/js/virtual-keyboard.js",
     "assets/vendor/fontawesome/css/all.min.css",
     "assets/vendor/qrcode.min.js"
    ],
    "apis": [],
    "tables": [
     "sleep"
    ]
   },
   {
    "path": "slave/web/kitchen.html",
    "folder": "slave/",
    "lang": "HTML",
    "lines": 332,
    "bytes": 24643,
    "role": "Màn hình Bếp & Pha chế (KDS): phiếu chế biến real-time, báo xong, báo hết món (86), nhắc phục vụ.",
    "symbols": [
     "modal-manage-locked-dishes",
     "tab-filter-active",
     "tab-filter-all",
     "tab-filter-history",
     "tab-filter-served"
    ],
    "deps": [
     "assets/css/app-tailwind.min.css",
     "assets/js/store_brand.js",
     "assets/vendor/fontawesome/css/all.min.css",
     "assets/vendor/qrcode.min.js"
    ],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/locales/en.json",
    "folder": "slave/",
    "lang": "JSON",
    "lines": 8650,
    "bytes": 517033,
    "role": "Mã nguồn JSON thuộc phân hệ slave/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": [
     "App",
     "CyberNexus",
     "Draft",
     "Employee",
     "Key",
     "Master",
     "Number",
     "Period",
     "Queue",
     "Router",
     "Slide",
     "Stores",
     "Table",
     "Trash",
     "YouTube"
    ]
   },
   {
    "path": "slave/web/locales/vi.json",
    "folder": "slave/",
    "lang": "JSON",
    "lines": 8650,
    "bytes": 574760,
    "role": "Mã nguồn JSON thuộc phân hệ slave/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": [
     "action"
    ]
   },
   {
    "path": "slave/web/login.html",
    "folder": "slave/",
    "lang": "HTML",
    "lines": 135,
    "bytes": 7712,
    "role": "Cổng Đăng nhập duy nhất (Tài khoản/Mật khẩu, PIN, Owner QR) & Host Control.",
    "symbols": [
     "tab-btn-pass",
     "tab-btn-pin",
     "tab-pane-pass",
     "tab-pane-pin"
    ],
    "deps": [
     "assets/css/app-tailwind.min.css",
     "assets/js/store_brand.js",
     "assets/vendor/fontawesome/css/all.min.css"
    ],
    "apis": [
     "/api/system/control"
    ],
    "tables": []
   },
   {
    "path": "slave/web/order.html",
    "folder": "slave/",
    "lang": "HTML",
    "lines": 580,
    "bytes": 41474,
    "role": "Màn hình Order Phục vụ (Mobile/Tablet): gọi món tại bàn, duyệt đơn QR, hối bếp, xác nhận đã bưng.",
    "symbols": [],
    "deps": [
     "assets/css/app-tailwind.min.css",
     "assets/js/store_brand.js",
     "assets/sounds/dingdong.wav",
     "assets/vendor/fontawesome/css/all.min.css",
     "assets/vendor/qrcode.min.js"
    ],
    "apis": [],
    "tables": [
     "Confirmed"
    ]
   },
   {
    "path": "slave/web/staff-manifest.json",
    "folder": "slave/",
    "lang": "JSON",
    "lines": 33,
    "bytes": 868,
    "role": "Mã nguồn JSON thuộc phân hệ slave/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/staff-sw.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 47,
    "bytes": 1680,
    "role": "Mã nguồn JavaScript thuộc phân hệ slave/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/staff_mobile.html",
    "folder": "slave/",
    "lang": "HTML",
    "lines": 548,
    "bytes": 33612,
    "role": "Mã nguồn HTML thuộc phân hệ slave/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/sw.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 23,
    "bytes": 771,
    "role": "Mã nguồn JavaScript thuộc phân hệ slave/",
    "symbols": [
     "addEventListener",
     "all",
     "forEach",
     "then"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/waiter-sw.js",
    "folder": "slave/",
    "lang": "JavaScript",
    "lines": 45,
    "bytes": 1584,
    "role": "Mã nguồn JavaScript thuộc phân hệ slave/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "slave/web/wifi.html",
    "folder": "slave/",
    "lang": "HTML",
    "lines": 83,
    "bytes": 4621,
    "role": "Trang chào WiFi Marketing Captive Portal (tốc độ tối đa: Dùng thử giới hạn phiên & WiFi VIP theo mã hóa đơn).",
    "symbols": [
     "tab-free-min",
     "tab-wifi-free",
     "tab-wifi-vip"
    ],
    "deps": [
     "assets/css/app-tailwind.min.css",
     "assets/js/store_brand.js",
     "assets/vendor/fontawesome/css/all.min.css"
    ],
    "apis": [],
    "tables": []
   },
   {
    "path": "tests/run_full_scenario_matrix.py",
    "folder": "tests/",
    "lang": "Python",
    "lines": 160,
    "bytes": 8170,
    "role": "Mã nguồn Python thuộc phân hệ tests/",
    "symbols": [
     "api",
     "record"
    ],
    "deps": [],
    "apis": [
     "/api/media/jukebox/bar_display",
     "/api/media/jukebox/status",
     "/api/payment/vietqr_svg",
     "/api/plugins/matrix",
     "/api/products.php",
     "/api/system/integrity"
    ],
    "tables": []
   },
   {
    "path": "tests/test_api_e2e.py",
    "folder": "tests/",
    "lang": "Python",
    "lines": 278,
    "bytes": 15027,
    "role": "Kiểm thử tích hợp End-to-End CI: khởi chạy cybernexus_slave thật trên DB sạch, test Login → Tables/SLA → Order → KDS → Review.",
    "symbols": [
     "find_slave_binary",
     "get_free_port",
     "http_req",
     "run_e2e"
    ],
    "deps": [
     "json",
     "os",
     "shutil",
     "socket",
     "sqlite3",
     "subprocess",
     "sys",
     "tempfile",
     "time",
     "urllib.error"
    ],
    "apis": [
     "/api/ai/copilot",
     "/api/network/devices",
     "/api/products",
     "/api/tables",
     "/api/wifi/portal_info",
     "/api/wifi/unlock"
    ],
    "tables": [
     "app_notifications",
     "categories",
     "kitchen_service_logs",
     "local_license_cache",
     "materials",
     "order_items",
     "orders",
     "products",
     "saas_settings",
     "store_settings",
     "tables_areas",
     "users"
    ]
   },
   {
    "path": "tests/verify_live_smoke.py",
    "folder": "tests/",
    "lang": "Python",
    "lines": 91,
    "bytes": 3903,
    "role": "Mã nguồn Python thuộc phân hệ tests/",
    "symbols": [
     "call",
     "check",
     "main",
     "make_client"
    ],
    "deps": [],
    "apis": [],
    "tables": [
     "pathlib"
    ]
   },
   {
    "path": "tests/verify_regression_v1.py",
    "folder": "tests/",
    "lang": "Python",
    "lines": 177,
    "bytes": 9371,
    "role": "Kiểm thử hồi quy CI: kiểm chứng chữ ký .sig, cú pháp toàn bộ JS/HTML bằng node --check và tính toàn vẹn gói OTA.",
    "symbols": [
     "check_frontend_integrity",
     "check_js_syntax",
     "check_module_sigs",
     "check_ota_package"
    ],
    "deps": [
     "hashlib",
     "json",
     "os",
     "re",
     "subprocess",
     "tempfile",
     "zipfile"
    ],
    "apis": [],
    "tables": [
     "collections"
    ]
   },
   {
    "path": "tools/build_customer_html.py",
    "folder": "tools/",
    "lang": "Python",
    "lines": 1317,
    "bytes": 82533,
    "role": "Script Python công cụ hỗ trợ đóng gói / ký số / bảo trì.",
    "symbols": [
     "format_money"
    ],
    "deps": [
     "html",
     "json",
     "sqlite3"
    ],
    "apis": [],
    "tables": [
     "API",
     "categories",
     "indicators",
     "products"
    ]
   },
   {
    "path": "tools/build_release.py",
    "folder": "tools/",
    "lang": "Python",
    "lines": 470,
    "bytes": 19015,
    "role": "Mã nguồn Python thuộc phân hệ tools/",
    "symbols": [
     "copy_with_lock_check",
     "do_build_and_publish",
     "do_deploy_vps",
     "do_list_releases",
     "do_rollback",
     "ensure_cmake_configured",
     "get_git_commit",
     "load_version",
     "main",
     "parse_version_tuple",
     "run_direct",
     "sha256_file"
    ],
    "deps": [],
    "apis": [],
    "tables": [
     "VERSION",
     "exc",
     "pathlib",
     "typing"
    ]
   },
   {
    "path": "tools/embed_dll_assets.py",
    "folder": "tools/",
    "lang": "Python",
    "lines": 51,
    "bytes": 1917,
    "role": "Mã nguồn Python thuộc phân hệ tools/",
    "symbols": [
     "main",
     "write_hpp"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "tools/generate_web_integrity.py",
    "folder": "tools/",
    "lang": "Python",
    "lines": 46,
    "bytes": 1697,
    "role": "Script Python công cụ hỗ trợ đóng gói / ký số / bảo trì.",
    "symbols": [
     "generate_for_web_dir"
    ],
    "deps": [
     "datetime",
     "hashlib",
     "json",
     "os"
    ],
    "apis": [],
    "tables": []
   },
   {
    "path": "tools/mysql_backup_sync.py",
    "folder": "tools/",
    "lang": "Python",
    "lines": 369,
    "bytes": 13716,
    "role": "Worker Python trên Master thực hiện test kết nối, khởi tạo schema/user cô lập từng quán, đồng bộ SQLite -> MySQL và đối soát On-Demand (SYNC-01).",
    "symbols": [
     "cmd_import",
     "cmd_provision",
     "cmd_test",
     "cmd_verify",
     "main",
     "map_sqlite_type",
     "sanitize_ident",
     "sql_escape"
    ],
    "deps": [],
    "apis": [],
    "tables": [
     "information_schema",
     "pathlib",
     "sqlite_master"
    ]
   },
   {
    "path": "tools/pre_ota_check.py",
    "folder": "tools/",
    "lang": "Python",
    "lines": 237,
    "bytes": 10051,
    "role": "Mã nguồn Python thuộc phân hệ tools/",
    "symbols": [
     "check_admin_html_structure",
     "check_js_syntax",
     "check_json_locales",
     "check_light_mode_no_gradient",
     "check_public_security_leaks",
     "check_pwa_cache_busters",
     "check_qa_tracker_schema",
     "main"
    ],
    "deps": [],
    "apis": [
     "/api/system/control"
    ],
    "tables": []
   },
   {
    "path": "tools/qa_tracker_server.py",
    "folder": "tools/",
    "lang": "Python",
    "lines": 86,
    "bytes": 3396,
    "role": "Mã nguồn Python thuộc phân hệ tools/",
    "symbols": [],
    "deps": [],
    "apis": [
     "/api/refresh_arch"
    ],
    "tables": []
   },
   {
    "path": "tools/refresh_qa_arch_data.py",
    "folder": "tools/",
    "lang": "Python",
    "lines": 190,
    "bytes": 11841,
    "role": "Script tự động quét lại toàn bộ mã nguồn dự án và cập nhật chính xác số file/dòng code vào docs/qa_arch_codebase_data.js (DOC-14).",
    "symbols": [
     "collect_live_files",
     "extract_meta",
     "main"
    ],
    "deps": [],
    "apis": [],
    "tables": [
     "datetime",
     "pathlib",
     "qa_tracker_data"
    ]
   },
   {
    "path": "tools/release_ota.py",
    "folder": "tools/",
    "lang": "Python",
    "lines": 221,
    "bytes": 9846,
    "role": "Công cụ đóng gói OTA 1-Click chuẩn hóa: ký số ECDSA P-256 CNG, sinh web_integrity, auto cache-busting ?v=<ota>, tự cập nhật cây mã nguồn và cấm ghi đè version cũ.",
    "symbols": [
     "collect_files",
     "main",
     "sha256_file",
     "sign_dlls_ecdsa"
    ],
    "deps": [],
    "apis": [],
    "tables": [
     "SET",
     "datetime",
     "store_settings"
    ]
   },
   {
    "path": "tools/sign_module.py",
    "folder": "tools/",
    "lang": "Python",
    "lines": 40,
    "bytes": 1392,
    "role": "Script Python công cụ hỗ trợ đóng gói / ký số / bảo trì.",
    "symbols": [
     "sign_file"
    ],
    "deps": [
     "hashlib",
     "hmac",
     "json",
     "os",
     "sys",
     "time"
    ],
    "apis": [],
    "tables": []
   },
   {
    "path": "tools/sign_modules.py",
    "folder": "tools/",
    "lang": "Python",
    "lines": 51,
    "bytes": 1541,
    "role": "Tiện ích kiểm tra & ký manifest module (tự bảo toàn chữ ký ECDSA v2 hợp lệ).",
    "symbols": [
     "sign_file"
    ],
    "deps": [
     "glob",
     "hashlib",
     "json",
     "os"
    ],
    "apis": [],
    "tables": []
   },
   {
    "path": "tools/tailwind/build_tailwind.py",
    "folder": "tools/",
    "lang": "Python",
    "lines": 32,
    "bytes": 1213,
    "role": "Mã nguồn Python thuộc phân hệ tools/",
    "symbols": [
     "build_all"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "tools/tailwind/input.css",
    "folder": "tools/",
    "lang": "CSS",
    "lines": 3,
    "bytes": 59,
    "role": "Mã nguồn CSS thuộc phân hệ tools/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "tools/tailwind/tailwind.master.config.js",
    "folder": "tools/",
    "lang": "JavaScript",
    "lines": 11,
    "bytes": 201,
    "role": "Mã nguồn JavaScript thuộc phân hệ tools/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "tools/tailwind/tailwind.slave.config.js",
    "folder": "tools/",
    "lang": "JavaScript",
    "lines": 11,
    "bytes": 199,
    "role": "Mã nguồn JavaScript thuộc phân hệ tools/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "vps_dashboard/src/app_icon.rc",
    "folder": "vps_dashboard/",
    "lang": "Windows RC",
    "lines": 2,
    "bytes": 44,
    "role": "Mã nguồn Windows RC thuộc phân hệ vps_dashboard/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "vps_dashboard/src/dashboard_ui.hpp",
    "folder": "vps_dashboard/",
    "lang": "C++ Header",
    "lines": 948,
    "bytes": 50331,
    "role": "Giao diện Web Dashboard điều khiển VPS (:8900) nhúng trực tiếp trong VPS_Control_Center.exe.",
    "symbols": [],
    "deps": [],
    "apis": [
     "/api/backup/create",
     "/api/backup/delete",
     "/api/backup/diff",
     "/api/backup/list",
     "/api/backup/pin",
     "/api/backup/restore",
     "/api/quit",
     "/api/ssh/inject",
     "/api/ssh/keygen",
     "/api/ssh/status",
     "/api/ssh/test",
     "/api/vps/action",
     "/api/vps/connections",
     "/api/vps/ip/ban",
     "/api/vps/ip/unban"
    ],
    "tables": []
   },
   {
    "path": "vps_dashboard/src/main.cpp",
    "folder": "vps_dashboard/",
    "lang": "C++",
    "lines": 991,
    "bytes": 51263,
    "role": "VPS Command & Monitor Center (:8900): giám sát CPU/RAM/Disk VPS 162.4.176.78, quản lý systemd Start/Stop/Restart & đồng bộ 1-Click từ nguồn duy nhất cybernexus-os & webroot.",
    "symbols": [
     "build_html",
     "create_directories",
     "exists",
     "find",
     "getenv",
     "getline",
     "max",
     "milliseconds",
     "now",
     "parse",
     "path",
     "regex_match"
    ],
    "deps": [],
    "apis": [
     "/api/backup/create",
     "/api/backup/delete",
     "/api/backup/diff",
     "/api/backup/list",
     "/api/backup/pin",
     "/api/backup/restore",
     "/api/jobs/status",
     "/api/quit",
     "/api/ssh/inject",
     "/api/ssh/keygen",
     "/api/ssh/status",
     "/api/ssh/test",
     "/api/vps/action",
     "/api/vps/connections",
     "/api/vps/ip/ban"
    ],
    "tables": [
     "auto"
    ]
   },
   {
    "path": "vps_dashboard/tools/backup_time_machine.py",
    "folder": "vps_dashboard/",
    "lang": "Python",
    "lines": 615,
    "bytes": 26259,
    "role": "Mã nguồn Python thuộc phân hệ vps_dashboard/",
    "symbols": [
     "_health_for_latest",
     "build_sqlite_from_mysql",
     "cmd_backup",
     "cmd_delete",
     "cmd_diff",
     "cmd_list",
     "cmd_pin",
     "cmd_restore",
     "convert_sqlite_to_mysql_dump",
     "import_sql_to_local_mysql",
     "main",
     "rotate_snapshots"
    ],
    "deps": [],
    "apis": [],
    "tables": [
     "Local",
     "MySQL",
     "SQLite",
     "cs_contact_leads",
     "datetime",
     "information_schema",
     "legacy",
     "pathlib",
     "saas_reseller_wallet_logs",
     "saas_resellers",
     "saas_staff_users",
     "saas_tenants",
     "schema_ref_db",
     "snapshot",
     "sqlite_master"
    ]
   },
   {
    "path": "vps_dashboard/tools/deploy_vps_binary.py",
    "folder": "vps_dashboard/",
    "lang": "Python",
    "lines": 147,
    "bytes": 6151,
    "role": "Mã nguồn Python thuộc phân hệ vps_dashboard/",
    "symbols": [
     "deploy_master",
     "deploy_multisite",
     "main",
     "pack_master",
     "pack_multisite",
     "run_step",
     "scp_cmd",
     "ssh_cmd"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "vps_dashboard/tools/sync_cybernexus_web.py",
    "folder": "vps_dashboard/",
    "lang": "Python",
    "lines": 158,
    "bytes": 5357,
    "role": "Mã nguồn Python thuộc phân hệ vps_dashboard/",
    "symbols": [
     "ensure_remote_dirs",
     "main",
     "scan_local",
     "scan_remote",
     "scp_base",
     "sha256_file",
     "ssh_base"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "webroot/cybernexus.cloud/admin.html",
    "folder": "webroot/",
    "lang": "HTML",
    "lines": 431,
    "bytes": 38776,
    "role": "Mã nguồn HTML thuộc phân hệ webroot/",
    "symbols": [],
    "deps": [],
    "apis": [
     "/api/admin/cs-users",
     "/api/admin/cs-users/delete",
     "/api/admin/cs-users/revoke",
     "/api/admin/cs-users/save",
     "/api/backups",
     "/api/content",
     "/api/images",
     "/api/login",
     "/api/password",
     "/api/ping",
     "/api/restore",
     "/api/upload"
    ],
    "tables": []
   },
   {
    "path": "webroot/cybernexus.cloud/banggia.html",
    "folder": "webroot/",
    "lang": "HTML",
    "lines": 1209,
    "bytes": 3790940,
    "role": "Mã nguồn HTML thuộc phân hệ webroot/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "webroot/cybernexus.cloud/content.js",
    "folder": "webroot/",
    "lang": "JavaScript",
    "lines": 620,
    "bytes": 24532,
    "role": "Dữ liệu nội dung động, bảng giá & danh mục thiết bị cho thuê (POS 2 màn hình, KDS, WiFi VIP) của cybernexus.cloud.",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": [
     "open"
    ]
   },
   {
    "path": "webroot/cybernexus.cloud/cs-manifest.json",
    "folder": "webroot/",
    "lang": "JSON",
    "lines": 30,
    "bytes": 627,
    "role": "Mã nguồn JSON thuộc phân hệ webroot/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "webroot/cybernexus.cloud/cs.html",
    "folder": "webroot/",
    "lang": "HTML",
    "lines": 1075,
    "bytes": 50678,
    "role": "Mã nguồn HTML thuộc phân hệ webroot/",
    "symbols": [],
    "deps": [],
    "apis": [
     "/api/cs/assign-targets",
     "/api/cs/blacklist",
     "/api/cs/blacklist/remove",
     "/api/cs/lead/assign",
     "/api/cs/lead/delete",
     "/api/cs/lead/spam",
     "/api/cs/lead/update",
     "/api/cs/login",
     "/api/cs/logout",
     "/api/cs/me",
     "/api/cs/partner-stores/delete",
     "/api/cs/partner-stores/update",
     "/api/cs/push/subscribe",
     "/api/cs/push/test",
     "/api/cs/push/unsubscribe"
    ],
    "tables": []
   },
   {
    "path": "webroot/cybernexus.cloud/guides.html",
    "folder": "webroot/",
    "lang": "HTML",
    "lines": 1129,
    "bytes": 3803834,
    "role": "Mã nguồn HTML thuộc phân hệ webroot/",
    "symbols": [],
    "deps": [],
    "apis": [
     "/api/public/content"
    ],
    "tables": [
     "SuperAdmin"
    ]
   },
   {
    "path": "webroot/cybernexus.cloud/index.html",
    "folder": "webroot/",
    "lang": "HTML",
    "lines": 2359,
    "bytes": 133528,
    "role": "Trang chủ Landing & giới thiệu hệ sinh thái CyberNexus OS (cybernexus.cloud).",
    "symbols": [],
    "deps": [],
    "apis": [
     "/api/content",
     "/api/lead"
    ],
    "tables": [
     "Open",
     "Small"
    ]
   },
   {
    "path": "webroot/cybernexus.cloud/posters.html",
    "folder": "webroot/",
    "lang": "HTML",
    "lines": 1327,
    "bytes": 3797724,
    "role": "Mã nguồn HTML thuộc phân hệ webroot/",
    "symbols": [],
    "deps": [],
    "apis": [
     "/api/public/content"
    ],
    "tables": [
     "SuperAdmin"
    ]
   },
   {
    "path": "webroot/cybernexus.cloud/sw-cs.js",
    "folder": "webroot/",
    "lang": "JavaScript",
    "lines": 46,
    "bytes": 1494,
    "role": "Mã nguồn JavaScript thuộc phân hệ webroot/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "webroot/cybernexus.cloud/theo_doi_web_cybernexus.html",
    "folder": "webroot/",
    "lang": "HTML",
    "lines": 271,
    "bytes": 17049,
    "role": "Mã nguồn HTML thuộc phân hệ webroot/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "webroot/cybernexus.cloud/videos/studio/build_audio_sta.py",
    "folder": "webroot/",
    "lang": "Python",
    "lines": 441,
    "bytes": 18500,
    "role": "Mã nguồn Python thuộc phân hệ webroot/",
    "symbols": [
     "generate_sfx",
     "generate_upbeat_bgm",
     "mix_master_audio",
     "run_ffmpeg_duration",
     "save_wav_stereo"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "webroot/cybernexus.cloud/videos/studio/render_sta_9x16.py",
    "folder": "webroot/",
    "lang": "Python",
    "lines": 238,
    "bytes": 8035,
    "role": "Mã nguồn Python thuộc phân hệ webroot/",
    "symbols": [
     "main",
     "start_http_server"
    ],
    "deps": [],
    "apis": [],
    "tables": [
     "stdin"
    ]
   },
   {
    "path": "webroot/cybernexus.cloud/videos/studio/scene_sta_9x16.html",
    "folder": "webroot/",
    "lang": "HTML",
    "lines": 1039,
    "bytes": 50108,
    "role": "Mã nguồn HTML thuộc phân hệ webroot/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": [
     "Top"
    ]
   },
   {
    "path": "webroot/cybernexus.cloud/videos/studio/timeline_sta.json",
    "folder": "webroot/",
    "lang": "JSON",
    "lines": 237,
    "bytes": 7200,
    "role": "Mã nguồn JSON thuộc phân hệ webroot/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "webroot/hungtien.net/404.html",
    "folder": "webroot/",
    "lang": "HTML",
    "lines": 21,
    "bytes": 1086,
    "role": "Mã nguồn HTML thuộc phân hệ webroot/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "webroot/hungtien.net/admin/admin.css",
    "folder": "webroot/",
    "lang": "CSS",
    "lines": 234,
    "bytes": 19387,
    "role": "Mã nguồn CSS thuộc phân hệ webroot/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "webroot/hungtien.net/admin/admin.js",
    "folder": "webroot/",
    "lang": "JavaScript",
    "lines": 879,
    "bytes": 42798,
    "role": "Mã nguồn JavaScript thuộc phân hệ webroot/",
    "symbols": [
     "apiRequest",
     "clearNotice",
     "escapeHtml",
     "formatDate",
     "loadBootstrapData",
     "navigateSection",
     "renderContactsSection",
     "renderCurrentSection",
     "renderEntityEditor",
     "renderEntityList",
     "renderOverviewSection",
     "renderSettingsSection"
    ],
    "deps": [],
    "apis": [
     "/api/admin/bootstrap",
     "/api/admin/contact/delete",
     "/api/admin/contact/status",
     "/api/admin/entity/delete",
     "/api/admin/entity/save",
     "/api/admin/login",
     "/api/admin/logout",
     "/api/admin/password",
     "/api/admin/settings",
     "/api/admin/upload"
    ],
    "tables": []
   },
   {
    "path": "webroot/hungtien.net/admin/admin/admin.css",
    "folder": "webroot/",
    "lang": "CSS",
    "lines": 234,
    "bytes": 19387,
    "role": "Mã nguồn CSS thuộc phân hệ webroot/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "webroot/hungtien.net/admin/admin/admin.js",
    "folder": "webroot/",
    "lang": "JavaScript",
    "lines": 879,
    "bytes": 42798,
    "role": "Mã nguồn JavaScript thuộc phân hệ webroot/",
    "symbols": [
     "apiRequest",
     "clearNotice",
     "escapeHtml",
     "formatDate",
     "loadBootstrapData",
     "navigateSection",
     "renderContactsSection",
     "renderCurrentSection",
     "renderEntityEditor",
     "renderEntityList",
     "renderOverviewSection",
     "renderSettingsSection"
    ],
    "deps": [],
    "apis": [
     "/api/admin/bootstrap",
     "/api/admin/contact/delete",
     "/api/admin/contact/status",
     "/api/admin/entity/delete",
     "/api/admin/entity/save",
     "/api/admin/login",
     "/api/admin/logout",
     "/api/admin/password",
     "/api/admin/settings",
     "/api/admin/upload"
    ],
    "tables": []
   },
   {
    "path": "webroot/hungtien.net/admin/admin/index.html",
    "folder": "webroot/",
    "lang": "HTML",
    "lines": 69,
    "bytes": 4518,
    "role": "Mã nguồn HTML thuộc phân hệ webroot/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "webroot/hungtien.net/admin/index.html",
    "folder": "webroot/",
    "lang": "HTML",
    "lines": 69,
    "bytes": 4518,
    "role": "Mã nguồn HTML thuộc phân hệ webroot/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "webroot/hungtien.net/article.html",
    "folder": "webroot/",
    "lang": "HTML",
    "lines": 79,
    "bytes": 4077,
    "role": "Mã nguồn HTML thuộc phân hệ webroot/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "webroot/hungtien.net/index.html",
    "folder": "webroot/",
    "lang": "HTML",
    "lines": 196,
    "bytes": 13887,
    "role": "Mã nguồn HTML thuộc phân hệ webroot/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "webroot/hungtien.net/site.css",
    "folder": "webroot/",
    "lang": "CSS",
    "lines": 473,
    "bytes": 46943,
    "role": "Mã nguồn CSS thuộc phân hệ webroot/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "webroot/hungtien.net/site.js",
    "folder": "webroot/",
    "lang": "JavaScript",
    "lines": 789,
    "bytes": 36950,
    "role": "Mã nguồn JavaScript thuộc phân hệ webroot/",
    "symbols": [
     "addHeroShutterLayer",
     "buildHeroCarousel",
     "closeProjectPopup",
     "getServiceSvgIcon",
     "handleCleanNavigation",
     "hideLinkStatusPreview",
     "initPublicSite",
     "observeReveals",
     "openProjectPopupAtIndex",
     "renderSiteData",
     "showContactNotice",
     "showHeroSlide"
    ],
    "deps": [],
    "apis": [
     "/api/contact",
     "/api/site-data"
    ],
    "tables": []
   },
   {
    "path": "webroot/multisite_control/CMakeLists.txt",
    "folder": "webroot/",
    "lang": "CMake",
    "lines": 53,
    "bytes": 1823,
    "role": "Mã nguồn CMake thuộc phân hệ webroot/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "webroot/multisite_control/build_linux.sh",
    "folder": "webroot/",
    "lang": "Shell",
    "lines": 50,
    "bytes": 2253,
    "role": "Mã nguồn Shell thuộc phân hệ webroot/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "webroot/multisite_control/build_win/CMakeFiles/4.3.3/CompilerIdCXX/CMakeCXXCompilerId.cpp",
    "folder": "webroot/",
    "lang": "C++",
    "lines": 949,
    "bytes": 30429,
    "role": "Mã nguồn C++ thuộc phân hệ webroot/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": [
     "getting",
     "index"
    ]
   },
   {
    "path": "webroot/multisite_control/build_win/CMakeFiles/InstallScripts.json",
    "folder": "webroot/",
    "lang": "JSON",
    "lines": 7,
    "bytes": 140,
    "role": "Mã nguồn JSON thuộc phân hệ webroot/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "webroot/multisite_control/src/app_icon.rc",
    "folder": "webroot/",
    "lang": "Windows RC",
    "lines": 3,
    "bytes": 77,
    "role": "Mã nguồn Windows RC thuộc phân hệ webroot/",
    "symbols": [],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "webroot/multisite_control/src/control_ui.hpp",
    "folder": "webroot/",
    "lang": "C++ Header",
    "lines": 1189,
    "bytes": 68407,
    "role": "Mã nguồn C++ Header thuộc phân hệ webroot/",
    "symbols": [],
    "deps": [],
    "apis": [
     "/api/cc/auth-state",
     "/api/cc/exchange-launch",
     "/api/cc/fs/mkdir",
     "/api/cc/fs/pick-native",
     "/api/cc/login",
     "/api/cc/logs/clear",
     "/api/cc/ops-portal/toggle",
     "/api/cc/quit",
     "/api/cc/settings/admin-guard",
     "/api/cc/settings/password",
     "/api/cc/settings/ports",
     "/api/cc/settings/startup",
     "/api/cc/setup-password",
     "/api/cc/sites/",
     "/api/cc/sites/add"
    ],
    "tables": []
   },
   {
    "path": "webroot/multisite_control/src/main.cpp",
    "folder": "webroot/",
    "lang": "C++",
    "lines": 5675,
    "bytes": 304416,
    "role": "Máy chủ Reverse Proxy HTTPS SNI + WAF C++ phục vụ đồng thời cybernexus.cloud & hungtien.net trên VPS Linux.",
    "symbols": [
     "atoi",
     "atoll",
     "build_control_center_html",
     "build_starter_site_html",
     "build_suspended_page_html",
     "copy_file",
     "create_directories",
     "current_path",
     "directory_iterator",
     "exists",
     "file_size",
     "find"
    ],
    "deps": [],
    "apis": [
     "/api/admin",
     "/api/admin/",
     "/api/admin/bootstrap",
     "/api/admin/contact/delete",
     "/api/admin/contact/status",
     "/api/admin/cs-users",
     "/api/admin/cs-users/delete",
     "/api/admin/cs-users/revoke",
     "/api/admin/cs-users/save",
     "/api/admin/entity/delete",
     "/api/admin/entity/save",
     "/api/admin/login",
     "/api/admin/logout",
     "/api/admin/password",
     "/api/admin/settings"
    ],
    "tables": [
     "SET",
     "SQLite",
     "admin_credentials",
     "articles",
     "cc_settings",
     "cn_admin",
     "cn_cs_sessions",
     "cn_cs_users",
     "cn_lead_blacklist",
     "cn_leads",
     "cn_partner_stores",
     "cn_push_subs",
     "cn_vapid_keys",
     "contact_requests",
     "cs_contact_leads"
    ]
   },
   {
    "path": "webroot/multisite_control/src/tray_platform.hpp",
    "folder": "webroot/",
    "lang": "C++ Header",
    "lines": 349,
    "bytes": 12866,
    "role": "Mã nguồn C++ Header thuộc phân hệ webroot/",
    "symbols": [
     "create_directories",
     "exists",
     "getenv",
     "milliseconds",
     "path",
     "remove",
     "sleep_for",
     "string",
     "weakly_canonical",
     "wstring",
     "Callbacks"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   },
   {
    "path": "webroot/multisite_control/src/win32_gui.hpp",
    "folder": "webroot/",
    "lang": "C++ Header",
    "lines": 2015,
    "bytes": 91521,
    "role": "Mã nguồn C++ Header thuộc phân hệ webroot/",
    "symbols": [
     "atoi",
     "clamp",
     "create_fallback_icon",
     "exists",
     "getline",
     "max",
     "min",
     "open_local_folder",
     "open_local_url",
     "path",
     "pick_folder_native_hwnd",
     "to_string"
    ],
    "deps": [],
    "apis": [],
    "tables": []
   }
  ]
 }
};
