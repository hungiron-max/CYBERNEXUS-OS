---
name: master-web-architecture
description: >-
  Architectural map and guardrails for CyberNexus Master (master/), Multisite
  Reverse Proxy (webroot/multisite_control/), and the main public website
  (webroot/cybernexus.cloud/). Use before modifying Master auth, routes, UI,
  Partner Portal, CS Leads, or public website pricing/domain rules.
---

# CyberNexus Master & `cybernexus.cloud` Architecture Map

## 1. Domain & Subdomain Roles
- **`cybernexus.cloud`** (Public Main): SEO, marketing, product showcase, no-price posters (`posters.html`), user guides (`guides.html`), and Lead/Trial form (`POST /api/cs/public_lead`).
- **`cybernexus.io.vn`** (Backup / Optional Backend): Failover/mirror only; must not compete on SEO (`noindex` / `canonical` → `cybernexus.cloud`).
- **`ops.cybernexus.cloud`** (Master Command Center): Internal ops, tenants, resellers, CS lead dispatch (`cs-leads`), HaaS quotes, pricing/plans, CMS, Theme/i18n Studio (behind Login + 2FA).
- **`partner.cybernexus.cloud`** (Partner Portal): Reseller-only portal (behind Login + 2FA).
- **`api.cybernexus.cloud`** (Machine-to-Machine): Slave POS endpoints (`/api/license/*`, `/api/updates/*`, `/api/slave/*`, `/api/billing/*`). No user HTML/login.

## 2. Zero Public Pricing Rule
- Public channels (`cybernexus.cloud`, `cybernexus.io.vn`) MUST NOT expose pricing tables, unit prices, or shopping carts unless explicitly unlocked.
- `multisite_control/src/main.cpp` blocks `/banggia` and `/banggia.html` with `404` on public hosts.
- All pricing, HaaS quotes, and reseller discounts appear only after authentication (`ops.` or `partner.`).

## 3. Master (`master/`) File Map
### C++ Backend (`master/src/`)
- `main_master.cpp`: HTTP `:8500`, Local LAN HTTPS `:8442` (auto-disabled on `prod_primary`/`prod_edge`; **never share `:8443` with Slave** because Windows `SO_REUSEADDR` silently allows dual bind and misroutes `/m` to Slave `404`), shared `registerMasterWebRoutes()` including `/super_admin_mobile.html`, `/super_admin_mobile`, `/m`, VPS `set_pre_routing_handler` blocking direct `:8500` portal access.
- `master_handlers.cpp`: SuperAdmin APIs (`/api/super_admin`), SQLite `sa_sessions` + `RAND_bytes` token + `SameSite=Lax`, License (`/api/license/*`), Reseller package/legal downloads (`/api/reseller/download_package`, `/api/reseller/download_legal`).
- `master_haas_handlers.cpp`: HaaS catalog/quotes & CS Leads (`/api/cs/public_lead`, `/api/cs/leads`, `/api/cs/assign_lead`, `/api/cs/update_lead_status`, `/api/cs/delete_lead`).
- `master_partner_handlers.cpp`: Partner auth (`/api/partner/auth` + SQLite `partner_sessions` single-device kick) and Partner Portal (`/api/partner/portal`).
- `master_local_ssl.hpp`: Local Root CA & iOS `.mobileconfig` generator for LAN `:8442`.

### Frontend (`master/web/`)
- `super_admin.html`: Desktop command center (auto-redirects `<= 768px` to `/super_admin_mobile.html` unless `?desktop=1` or `#haas`).
- `super_admin_mobile.html` (`/m`): Standalone iOS 18 mobile webapp matching approved `master_mobile_apple_mockup.html`. Embeds real `HaasQuote` engine (`data-haas-compact="1"`), includes QR CA installer (`Thêm → Cài HTTPS / CA`), opaque `180×180` RGB `apple-touch-master.png`, title `CyberNexus`. `apple-mobile-web-app-capable="yes"` requires HTTPS `:8442` on iOS LAN (plain `http://` causes white screen when pinned).
- `partner.html`: Partner Portal (`partner.js`, `partner_mobile.css`, `haas_quote.js`, `theme.js` + flat Light Mode). Bottom bar has 4 tabs (`Cửa hàng · CSKH · Ví · Thêm`), store rows open Action Sheet. iOS PWA downloads MUST use `fetch` → `Blob` → `navigator.share` (never `<a href>` navigation).
- **HaaS Quote (`haas_quote.js`) Mobile Compact Rules:** Zero images, concise text, zero horizontal scroll on mobile (PDF export retains images & full specs). Device group toggle = **iOS switch (`.cn-ios-sw`)**; `Gộp gói phần mềm` = **checkbox** (NOT switch) + inline plan dropdown (`STA`/`PRO`/`PRO-MAX`/`ULTRA`). Monthly software fee field from `/api/haas/devices` is `plan_price_month`.
- `theme_studio.html`, `i18n_studio.html`: Standalone studios (planned to be embedded into `ops`).

## 4. Verification Checklist
1. Read target source files directly before editing (never assume from memory).
2. Check both Dark Mode and flat Light Mode (`html[data-theme="light"]`, zero gradients) + bump `?v=` cache-busters on modified JS/CSS.
3. Run `node --check` on modified JS and `python tools/pre_ota_check.py` (must pass 100%).
4. If C++ changed, rebuild `cybernexus_master` and verify live on `http://127.0.0.1:8500`.

## 5. Known Paths & Pitfalls
- **Live Master Binary:** `master\cybernexus_master.exe` (copy from `build\` after rebuild; if port/route changes look stale, delete `build/.../main_master.cpp.obj` and kill duplicate PIDs).
- **Live Master DB:** `master/database/cybernexus_master.db` (NEVER `cybernexus.db`).
- **Live VPS URLs:** Direct `:8500` portal returns `403` on VPS; verify via `https://ops.cybernexus.cloud/m` and `https://partner.cybernexus.cloud/`.
- **Backup Policy:** `cloud_sync_backup` disabled in all plans/tenants & locked to SuperAdmin-only (`partner` gets `HTTP 403`; Slave `SYNC_DB_BACKUP` checks `isModuleEnabled("cloud_sync_backup")`).
- **Slave Admin Mobile:** `slave/web/admin_mobile.html` (`/admin_mobile`, Crimson `#B91C1C`); `/staff` auto-redirects `admin`/`super_admin` on `<= 768px` (unless `?stay=1`). Real Slave APIs use `.php` actions (`/api/reports.php?action=summary|chart|top_selling`, `/api/orders.php?action=history`, `/api/products.php`, `/api/tables.php`, `/api/users.php`).
