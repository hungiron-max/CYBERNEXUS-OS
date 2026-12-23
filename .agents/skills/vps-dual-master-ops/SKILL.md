---
name: vps-dual-master-ops
description: >-
  Operational runbook and architectural invariants for CyberNexus Dual-Master
  (Local Windows Root Authority <-> VPS Linux Edge 24/7 <-> Sandbox LAB :8510),
  vps_dashboard (:8900), Time Machine Dual-Format Backup/Restore, and VPS
  hardening (SSH 24700, Fail2Ban, UFW, multisite_server WAF/ipset).
---

# CyberNexus Dual-Master & VPS Operations Runbook

## 1. Three-Node Role Separation (Zero Split-Brain)
- **Master Local PROD (`0.0.0.0:8500`, Windows):** Root Authority & Full Failover. Holds ECDSA P-256 root private key, MySQL 8.4 (`cn_store_<code>`), approves tenants/resellers/modules (`policy_rev++` -> `/api/cluster/push_tenant_policy` with `cluster_outbox`), builds & signs OTA packages.
- **Master VPS PROD (`0.0.0.0:8500` behind `multisite_server :443`, Linux `162.4.176.78`):** Edge Serving & Intake 24/7. Serves licenses/OTA/tunnel, creates new signups only as `pending_approval` (`VPS -> Local`), relays store SQLite snapshots to Local MySQL (`/api/cluster/import_store_mysql`), collects telemetry. **Never** hosts MySQL, `slave/`, or root signing keys.
- **Sandbox LAB (`127.0.0.1:8510`, `master_lab/`, `cn_lab_*`):** Strictly isolated (`GP001`, `SDL002` only), `vps_master_url=""`, no NAT. Never serves production failover.

## 2. `vps_dashboard` (`VPS_Control_Center.exe`, `127.0.0.1:8900`) & Paths
- Source: `vps_dashboard/src/main.cpp`, `vps_dashboard/src/dashboard_ui.hpp`, `vps_dashboard/tools/{deploy_vps_binary.py,sync_cybernexus_web.py,backup_time_machine.py}`.
- **Exact VPS DB paths (NEVER use `/build/data/`):**
  - Master DB: `/var/www/cybernexus-master/master/database/cybernexus_master.db`
  - Multisite DB: `/var/www/webroot/multisite_control/data/multisite_registry.db`
- **SSH Client Invariant:** Always use `-o StrictHostKeyChecking=accept-new` (never `no`).
- **Time Machine Backup/Restore:** Dual-Format (`sqlite/*.db` + `mysql/*.sql` `utf8mb4` + `manifest.json`), 3-2-1 retention (7 daily / 4 weekly / 3 monthly; keep `pinned`, `pre_deploy`, `pre_restore`). Mode A (SQLite) & Mode B (MySQL -> `candidate.db`) both require `Pre-Restore Snapshot` + `PRAGMA integrity_check` + Atomic Swap.
- **Deploy Invariant:** `deploy_vps_binary.py` compiles in `/tmp/_cn_*_build` and deletes source via `trap ... EXIT` so zero `.cpp`/`.hpp` source remains on VPS.
- **No Auto-Start Invariant:** `VPS_Control_Center.exe` must NOT be registered in Windows Startup or auto-restarted by Windows Restart Manager (`UnregisterApplicationRestart()`). Agents must not leave `VPS_Control_Center.exe` running as a persistent background daemon unless testing/debugging or explicitly requested by the user.

## 3. VPS Hardening & Anti-Lockout Checklist
- **SSH (`24700/tcp`):** Key-only (`Ed25519` in `/root/.ssh/authorized_keys`). Override config MUST be named `/etc/ssh/sshd_config.d/00-cybernexus-hardening.conf` (`00-` beats `50-cloud-init.conf` under OpenSSH *first-match-wins*). Always run `sshd -t`, reload `ssh`, and verify a new `BatchMode=yes` session before closing the active session.
- **Fail2Ban:** Jail `[sshd]` on port `24700` (`backend = systemd`, `maxretry = 5`, `findtime = 10m`, `bantime = 24h`) with admin IP whitelisted in `ignoreip`.
- **Webroot & SSL Permissions:** Webroot dirs `755` / files `644` (never `777`); SSL private keys `600`.
- **Auto-Upgrades:** `20auto-upgrades` enabled (`1`), `Unattended-Upgrade::Automatic-Reboot "false"`.
- **Port `8500/tcp` Closure Gate:** Do NOT delete `ufw allow 8500/tcp` until (1) `api.cybernexus.cloud` in `multisite_control/src/main.cpp` allows `/api/cluster/*` (or `ops.` is active), (2) `master/config.json` `vps_master_url` uses `https://api.cybernexus.cloud`, and (3) all live Slave POS nodes have updated via OTA from `http://cybernexus.cloud:8500` to `https://api.cybernexus.cloud`.

## 4. Windows PowerShell -> SSH Quoting Guardrail
- PowerShell strips `\"` inside double-quoted `ssh ... "..."` arguments and expands `$var`. For multi-line or quoted remote commands, use `ssh ... 'cat << "EOF" > /path/file ... EOF'` or `echo <base64> | base64 -d | python3`.
