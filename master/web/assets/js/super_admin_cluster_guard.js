/**
 * CyberNexus Master Cluster Authority & Environment Guard (CLU-AUTH-01..05, CLU-MIRROR-01)
 * - Full-width visual banner distinguishing Sandbox LAB (:8510) vs PROD Local (:8500) vs VPS Edge 24/7
 * - 1-Click Manual Full-Mirror (VPS -> Local) + Configurable Auto-Sync Toggle & Interval (1p/5p/15p/30p/60p)
 * - 1-Click Pull Telemetry (VPS -> Local), Flush Outbox (Local -> VPS)
 * - 2-Step Store-Code Confirmation for sensitive actions on `production` stores at PROD Local
 */
(function (window) {
    'use strict';

    const ClusterGuard = {
        state: { node_role: '', is_sandbox_lab: false, bind_port: 8500, outbox_pending_count: 0, pending_approval_count: 0 },
        mirrorCfg: { enabled: false, interval_sec: 300, last_mirror_at: '', last_mirror_summary: '' },
        _lastSeenMirrorAt: '',

        _isResellerSession() {
            try {
                if (typeof SuperAdmin !== 'undefined' && SuperAdmin.currentUser && SuperAdmin.currentUser.role === 'reseller') return true;
                const u = JSON.parse(sessionStorage.getItem('sa_user') || 'null');
                if (u && u.role === 'reseller') return true;
            } catch (_) {}
            return false;
        },

        _isUnauth() {
            if (document.body.classList.contains('sa-unauth')) return true;
            return !(window.SuperAdmin && SuperAdmin.currentUser && SuperAdmin.currentUser.username);
        },

        async init() {
            if (this._isResellerSession()) {
                const bar = document.getElementById('cnx-env-guard-bar');
                if (bar) bar.remove();
                return;
            }
            if (!this._isUnauth()) {
                try {
                    const cached = JSON.parse(localStorage.getItem('cnx_cluster_banner_cache') || 'null');
                    if (cached && cached.state) {
                        this.state = cached.state;
                        if (cached.mirrorCfg) this.mirrorCfg = cached.mirrorCfg;
                        this.renderBanner();
                    }
                } catch (_) {}
                await this.refreshBanner();
            }
            setInterval(() => this.refreshBanner(true), 30000);
        },

        async refreshBanner(silent = false) {
            if (this._isResellerSession() || this._isUnauth()) {
                const bar = document.getElementById('cnx-env-guard-bar');
                if (bar) bar.remove();
                return;
            }
            try {
                const [res, mcRes] = await Promise.all([
                    fetch('/api/cluster/status?ping=0', { credentials: 'same-origin' }),
                    fetch('/api/cluster/mirror_config', { credentials: 'same-origin' }).catch(() => null)
                ]);
                if (!res.ok) return;
                const j = await res.json();
                if (!j || !j.success || !j.local) return;
                this.state = j.local;

                const role = String(this.state.node_role || '');
                const isLocalProd = !this.state.is_sandbox_lab && role !== 'prod_primary' && role !== 'prod_edge' && role !== 'sandbox_lab';
                if (isLocalProd && mcRes && mcRes.ok) {
                    try {
                        const mc = await mcRes.json();
                        if (mc && mc.success) {
                            const prevAt = this._lastSeenMirrorAt;
                            this.mirrorCfg = {
                                enabled: !!mc.enabled,
                                interval_sec: Number(mc.interval_sec || 300),
                                last_mirror_at: String(mc.last_mirror_at || ''),
                                last_mirror_summary: String(mc.last_mirror_summary || '')
                            };
                            this._lastSeenMirrorAt = this.mirrorCfg.last_mirror_at;
                            if (silent && prevAt && this._lastSeenMirrorAt && this._lastSeenMirrorAt !== prevAt) {
                                if (typeof SuperAdmin !== 'undefined' && typeof SuperAdmin.loadTenants === 'function') {
                                    SuperAdmin.loadTenants();
                                }
                            }
                        }
                    } catch (_) {}
                }

                try {
                    localStorage.setItem('cnx_cluster_banner_cache', JSON.stringify({ state: this.state, mirrorCfg: this.mirrorCfg }));
                } catch (_) {}
                this.renderBanner();
                if (!silent && isLocalProd) {
                    // Auto pull live status & mirror from VPS -> Local
                    fetch('/api/cluster/mirror_from_vps', { method: 'POST', credentials: 'same-origin' })
                        .then(x => x.ok ? x.json() : null)
                        .then(r => {
                            if (r && r.success && typeof SuperAdmin !== 'undefined' && typeof SuperAdmin.loadTenants === 'function') {
                                SuperAdmin.loadTenants();
                            }
                        })
                        .catch(() => {});
                }
            } catch (_) {}
        },

        _formatShortTime(ts) {
            if (!ts) return 'Chưa đồng bộ';
            const parts = String(ts).trim().split(/\s+/);
            return parts.length >= 2 ? parts[1] : ts;
        },

        renderBanner() {
            let bar = document.getElementById('cnx-env-guard-bar');
            if (!bar) {
                bar = document.createElement('div');
                bar.id = 'cnx-env-guard-bar';
                document.body.insertBefore(bar, document.body.firstChild);
            }
            const s = this.state;
            const role = String(s.node_role || '');
            const isLab = !!s.is_sandbox_lab || role === 'sandbox_lab';
            const isVps = role === 'prod_primary' || role === 'prod_edge';

            if (isLab) {
                bar.style.cssText = 'width:100%;padding:7px 16px;background:linear-gradient(90deg,#b45309,#d97706,#b45309);color:#fffbeb;font-size:12px;font-weight:800;display:flex;align-items:center;justify-content:space-between;gap:12px;z-index:9990;border-bottom:2px solid #fde68a;flex-shrink:0;';
                bar.innerHTML = `
                    <div>🧪 SANDBOX LAB (127.0.0.1:${s.bind_port || 8510}) — CHỈ 2 DB MẪU: GÓC PHỐ (DEMO) &amp; SI ĐÔ LA (TEST MÔ PHỎNG) · CẮT CỨNG VPS · KHÔNG ẢNH HƯỞNG DUAL-MASTER</div>
                    <span style="background:rgba(0,0,0,0.28);padding:2px 10px;border-radius:999px;font-size:11px;">MySQL Prefix: cn_lab_*</span>
                `;
            } else if (isVps) {
                bar.style.cssText = 'width:100%;padding:6px 16px;background:linear-gradient(90deg,#064e3b,#065f46,#064e3b);color:#ecfdf5;font-size:11.5px;font-weight:700;display:flex;align-items:center;justify-content:space-between;gap:12px;z-index:9990;border-bottom:1px solid rgba(52,211,153,0.4);flex-shrink:0;';
                bar.innerHTML = `
                    <div>🚀 MASTER VPS — EDGE 24/7 (:${s.bind_port || 8500}) · Tiếp nhận hồ sơ Chờ duyệt &amp; Thực thi License/Module theo Chính sách ký từ Master Local</div>
                    <span style="background:rgba(0,0,0,0.28);padding:2px 10px;border-radius:999px;font-size:11px;">Chờ duyệt: ${s.pending_approval_count || 0}</span>
                `;
            } else {
                const ob = Number(s.outbox_pending_count || 0);
                const pa = Number(s.pending_approval_count || 0);
                const mc = this.mirrorCfg || { enabled: false, interval_sec: 300, last_mirror_at: '', last_mirror_summary: '' };
                const iv = Number(mc.interval_sec || 300);
                const shortTime = this._formatShortTime(mc.last_mirror_at);
                const tipText = mc.last_mirror_at
                    ? `Đồng bộ gần nhất: ${mc.last_mirror_at}${mc.last_mirror_summary ? ' (' + mc.last_mirror_summary + ')' : ''}`
                    : 'Chưa chạy đồng bộ gương VPS → Local';

                const ivOptions = [
                    { v: 60, l: '1 phút' },
                    { v: 300, l: '5 phút' },
                    { v: 900, l: '15 phút' },
                    { v: 1800, l: '30 phút' },
                    { v: 3600, l: '60 phút' }
                ].map(o => `<option value="${o.v}"${iv === o.v ? ' selected' : ''} style="background:#0f172a;color:#e2e8f0;">${o.l}</option>`).join('');

                bar.style.cssText = 'width:100%;padding:6px 20px;font-size:11.5px;font-weight:600;display:flex;align-items:center;justify-content:space-between;gap:10px;flex-wrap:wrap;z-index:25;flex-shrink:0;';
                bar.innerHTML = `
                    <div>🏛️ MASTER LOCAL — ROOT AUTHORITY (:${s.bind_port || 8500}) · Quyền duyệt thanh toán, Ký License/OTA &amp; Dự phòng Hot-Standby cho VPS</div>
                    <div style="display:flex;align-items:center;gap:8px;flex-wrap:wrap;">
                        <button type="button" id="btn-clu-pull-tel" onclick="ClusterGuard.pullTelemetry()" style="background:rgba(56,189,248,0.2);border:1px solid rgba(56,189,248,0.45);color:#bae6fd;padding:3px 9px;border-radius:8px;font-size:11px;font-weight:700;cursor:pointer;">📡 Telemetry VPS</button>
                        <button type="button" id="btn-clu-mirror-vps" onclick="ClusterGuard.mirrorFromVps()" title="Đồng bộ 2 chiều 100% dữ liệu quán + Logo + Gói cước giữa Local và VPS" style="background:rgba(251,191,36,0.22);border:1px solid rgba(251,191,36,0.5);color:#fde68a;padding:3px 10px;border-radius:8px;font-size:11px;font-weight:800;cursor:pointer;">🔄 Đồng Bộ 2 Chiều (Local ↔ VPS)${pa > 0 ? ' · ' + pa + ' chờ' : ''}</button>
                        <div style="display:inline-flex;align-items:center;gap:6px;background:rgba(15,23,42,0.55);border:1px solid ${mc.enabled ? 'rgba(52,211,153,0.55)' : 'rgba(148,163,184,0.35)'};padding:2px 8px;border-radius:8px;">
                            <label style="display:inline-flex;align-items:center;gap:4px;cursor:pointer;font-size:11px;color:${mc.enabled ? '#6ee7b7' : '#cbd5e1'};user-select:none;" title="Bật/Tắt tự động đồng bộ gương VPS → Local theo chu kỳ">
                                <input type="checkbox" id="chk-clu-auto-mirror" ${mc.enabled ? 'checked' : ''} onchange="ClusterGuard.saveMirrorConfig()" style="accent-color:#10b981;cursor:pointer;margin:0;">
                                <span>🔄 Tự động</span>
                            </label>
                            <select id="sel-clu-auto-interval" onchange="ClusterGuard.saveMirrorConfig()" title="Chu kỳ tự động đồng bộ VPS → Local" style="background:rgba(30,41,59,0.85);color:#e2e8f0;border:1px solid rgba(148,163,184,0.35);border-radius:6px;padding:1px 5px;font-size:11px;font-weight:700;cursor:pointer;">
                                ${ivOptions}
                            </select>
                            <span id="txt-clu-last-mirror" title="${tipText.replace(/"/g, '&quot;')}" style="font-size:10.5px;color:#94a3b8;font-weight:600;border-left:1px solid rgba(148,163,184,0.25);padding-left:6px;">🕒 ${shortTime}</span>
                        </div>
                        ${ob > 0 ? `<button type="button" onclick="ClusterGuard.flushOutbox()" style="background:rgba(244,63,94,0.25);border:1px solid rgba(251,113,133,0.6);color:#fecdd3;padding:3px 9px;border-radius:8px;font-size:11px;font-weight:700;cursor:pointer;">📤 Đẩy Bù Outbox (${ob})</button>` : ''}
                    </div>
                `;
            }
        },

        confirmProductionAction(tenantCode, envTag, actionLabel) {
            if (this.state.is_sandbox_lab) return true;
            if (String(envTag || '').toLowerCase() === 'demo' || String(tenantCode || '').toUpperCase() === 'GP001') return true;
            const code = String(tenantCode || '').trim().toUpperCase();
            if (!code) return true;
            const typed = window.prompt(`⚠️ XÁC NHẬN PRODUCTION ROOT\nThao tác: ${actionLabel}\nNhập đúng Mã Quán (${code}) để xác nhận & đẩy chính sách lên VPS:`);
            if (typed === null) return false;
            if (typed.trim().toUpperCase() !== code) {
                alert(`Mã quán không khớp (${code}). Đã hủy thao tác để bảo vệ quán Production.`);
                return false;
            }
            return true;
        },

        toast(msg, type = 'info') {
            if (window.SaToast && typeof window.SaToast.show === 'function') {
                window.SaToast.show(msg, type);
                return;
            }
            let box = document.getElementById('clu-toast-box');
            if (!box) {
                box = document.createElement('div');
                box.id = 'clu-toast-box';
                box.style.cssText = 'position:fixed;bottom:20px;right:20px;z-index:99999;padding:10px 16px;border-radius:12px;font-size:12.5px;font-weight:700;color:#fff;box-shadow:0 12px 30px rgba(0,0,0,0.45);transition:opacity 0.25s ease;';
                document.body.appendChild(box);
            }
            box.style.background = type === 'error' ? 'rgba(225,29,72,0.95)' : (type === 'success' ? 'rgba(5,150,105,0.95)' : 'rgba(14,165,233,0.95)');
            box.textContent = msg;
            box.style.opacity = '1';
            clearTimeout(this._toastTimer);
            this._toastTimer = setTimeout(() => { box.style.opacity = '0'; }, 3500);
        },

        async pullTelemetry() {
            const btn = document.getElementById('btn-clu-pull-tel');
            if (btn) { btn.disabled = true; btn.textContent = '⏳ Đang kéo Telemetry...'; }
            try {
                const resp = await fetch('/api/cluster/mirror_from_vps', { method: 'POST', credentials: 'same-origin' });
                const raw = await resp.text();
                let r = null;
                try { r = raw ? JSON.parse(raw) : null; } catch (_) { r = null; }
                if (!r) r = { success: false, message: `Máy chủ trả về HTTP ${resp.status} (không có dữ liệu JSON)` };
                this.toast(r.success ? (`📡 ` + (r.message || 'Đã đồng bộ Telemetry & trạng thái quán từ VPS!')) : (r.message || 'Lỗi kéo Telemetry'), r.success ? 'success' : 'error');
                if (r.success) {
                    await this.refreshBanner(true);
                    if (typeof SuperAdmin !== 'undefined' && typeof SuperAdmin.loadTenants === 'function') {
                        await SuperAdmin.loadTenants();
                    }
                }
            } catch (e) {
                this.toast('Lỗi kéo Telemetry: ' + e.message, 'error');
            } finally {
                if (btn) { btn.disabled = false; btn.textContent = '📡 Telemetry VPS'; }
            }
        },

        async mirrorFromVps() {
            const btn = document.getElementById('btn-clu-mirror-vps');
            const origText = btn ? btn.textContent : '';
            if (btn) { btn.disabled = true; btn.textContent = '⏳ Đang đồng bộ gương VPS → Local...'; }
            try {
                const r = await fetch('/api/cluster/mirror_from_vps', { method: 'POST', credentials: 'same-origin' }).then(x => x.json());
                const msg = r.message || (r.success ? 'Đồng bộ gương VPS → Local hoàn tất!' : 'Lỗi kết nối VPS');
                if (window.SaToast) SaToast.show(msg, r.success ? 'success' : 'error');
                await this.refreshBanner(true);
                if (r.success && typeof SuperAdmin !== 'undefined' && typeof SuperAdmin.loadTenants === 'function') {
                    await SuperAdmin.loadTenants();
                }
            } catch (e) {
                if (window.SaToast) SaToast.show('Lỗi đồng bộ VPS → Local: ' + e.message, 'error');
            } finally {
                if (btn) { btn.disabled = false; if (btn.textContent.startsWith('⏳')) btn.textContent = origText; }
            }
        },

        async saveMirrorConfig() {
            const chk = document.getElementById('chk-clu-auto-mirror');
            const sel = document.getElementById('sel-clu-auto-interval');
            const enabled = chk ? !!chk.checked : false;
            const interval_sec = sel ? Number(sel.value || 300) : 300;
            try {
                const r = await fetch('/api/cluster/mirror_config', {
                    method: 'POST',
                    credentials: 'same-origin',
                    headers: { 'Content-Type': 'application/json' },
                    body: JSON.stringify({ enabled, interval_sec })
                }).then(x => x.json());
                if (r && r.success) {
                    this.mirrorCfg = {
                        enabled: !!r.enabled,
                        interval_sec: Number(r.interval_sec || interval_sec),
                        last_mirror_at: String(r.last_mirror_at || this.mirrorCfg.last_mirror_at || ''),
                        last_mirror_summary: String(r.last_mirror_summary || this.mirrorCfg.last_mirror_summary || '')
                    };
                    this.renderBanner();
                    if (window.SaToast) SaToast.show(r.message || 'Đã lưu cấu hình tự động đồng bộ!', 'success');
                } else {
                    if (window.SaToast) SaToast.show((r && r.message) || 'Không lưu được cấu hình tự động đồng bộ', 'error');
                }
            } catch (e) {
                if (window.SaToast) SaToast.show('Lỗi lưu cấu hình đồng bộ: ' + e.message, 'error');
            }
        },

        async syncPending() {
            return this.mirrorFromVps();
        },

        async flushOutbox() {
            const r = await fetch('/api/cluster/flush_outbox', { method: 'POST', credentials: 'same-origin' }).then(x => x.json()).catch(e => ({ success: false, message: e.message }));
            if (window.SaToast) SaToast.show(r.message || (r.success ? 'Đã đẩy bù outbox!' : 'Lỗi đẩy outbox'), r.success ? 'success' : 'error');
            this.refreshBanner(true);
        },

        async approveTenant(tid, tenantCode) {
            if (!confirm(`Xác nhận DUYỆT quán ${tenantCode} sau thanh toán, tạo schema MySQL & đẩy chính sách kích hoạt lên VPS?`)) return;
            const r = await fetch('/api/cluster/approve_tenant', { method: 'POST', credentials: 'same-origin', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ tenant_id: tid }) }).then(x => x.json()).catch(e => ({ success: false, message: e.message }));
            if (window.SaToast) SaToast.show(r.message || 'Hoàn tất', r.success ? 'success' : 'error');
            this.refreshBanner(true);
            if (r.success && typeof SuperAdmin !== 'undefined' && typeof SuperAdmin.loadTenants === 'function') SuperAdmin.loadTenants();
        }
    };

    window.ClusterGuard = ClusterGuard;
    if (document.readyState === 'loading') {
        document.addEventListener('DOMContentLoaded', () => ClusterGuard.init());
    } else {
        ClusterGuard.init();
    }
})(window);
