/**
 * CyberNexus Master On-Demand MySQL Backup Console (SYNC-01)
 * - Configure Master MySQL server (127.0.0.1:3306, AES-256 encrypted credentials)
 * - Toggle per-store MySQL backup (provisions isolated schema `cn_store_<code>` & user `<code>@localhost` using store's default PIN)
 * - On-demand Verify (CHECK_DB_SYNC) and Sync Now (SYNC_DB_BACKUP) strictly for the selected store only
 */
(function (window) {
    'use strict';

    const MasterMysqlBackup = {
        esc(s) {
            return String(s ?? '').replace(/[&<>"']/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
        },

        async openConsole(inline) {
            const inlineRoot = document.getElementById('tab-content-mysql-backup');
            const useInline = Boolean(inlineRoot && (inline !== false));
            let container = inlineRoot;
            if (!useInline) {
                let modal = document.getElementById('sa-mysql-backup-modal');
                if (!modal) {
                    modal = document.createElement('div');
                    modal.id = 'sa-mysql-backup-modal';
                    modal.className = 'fixed inset-0 z-[9998] bg-slate-950/85 backdrop-blur-md flex items-center justify-center p-4';
                    modal.onclick = (e) => { if (e.target === modal) modal.remove(); };
                    document.body.appendChild(modal);
                }
                container = modal;
            } else {
                const oldModal = document.getElementById('sa-mysql-backup-modal');
                if (oldModal) oldModal.remove();
            }

            const [cfgRes, tenRes] = await Promise.all([
                fetch('/api/admin/mysql_backup_config').then(r => r.json()).catch(() => ({})),
                fetch('/api/super_admin?action=get_tenants').then(r => r.json()).catch(() => ({}))
            ]);
            const cfg = (cfgRes && cfgRes.data) || { host: '127.0.0.1', port: '3306', user: 'root', has_password: false };
            const tenants = (tenRes && Array.isArray(tenRes.data)) ? tenRes.data : ((tenRes && Array.isArray(tenRes.tenants)) ? tenRes.tenants : []);

            const innerHtml = `
                <div class="${useInline ? 'w-full flex flex-col gap-4 text-xs' : 'w-full max-w-5xl max-h-[88vh] rounded-2xl bg-slate-900/95 border border-white/10 shadow-2xl flex flex-col overflow-hidden text-xs'}">
                    <div class="${useInline ? 'flex flex-wrap items-center justify-between gap-3' : 'px-5 py-3 border-b border-white/10 flex items-center justify-between'}">
                        <div>
                            <h2 class="text-lg sm:text-xl font-black text-white flex items-center gap-2"><i class="fas fa-database" style="color:var(--sa-accent,#2dd4bf)"></i> <span>Sao Lưu, Khôi Phục &amp; Quản Lý Chuỗi Quán</span></h2>
                            <p class="text-xs text-slate-400 mt-0.5">Auto-Backup 6h/lần tại quán · Restore 1-Click · Đồng bộ &amp; đối soát MySQL theo từng cửa hàng</p>
                        </div>
                        <div class="flex items-center gap-2">
                            <button type="button" onclick="MasterMysqlBackup.openChainsModal()" class="px-3 py-1.5 rounded-xl bg-amber-500/20 hover:bg-amber-500/35 text-amber-200 border border-amber-500/40 font-bold text-[11px]"><i class="fas fa-sitemap mr-1"></i>Chuỗi Quán (Cùng 1 Chủ)</button>
                            <button type="button" onclick="MasterMysqlBackup.openConsole(true)" class="px-3 py-1.5 rounded-xl bg-white/5 hover:bg-white/15 text-slate-200 border border-white/10 font-bold text-[11px]"><i class="fas fa-rotate mr-1"></i>Làm mới</button>
                            ${useInline ? '' : `<button type="button" onclick="document.getElementById('sa-mysql-backup-modal')?.remove()" class="w-8 h-8 rounded-xl bg-white/5 hover:bg-white/15 text-slate-400 hover:text-white"><i class="fas fa-times"></i></button>`}
                        </div>
                    </div>

                    <div class="${useInline ? 'space-y-4' : 'p-4 overflow-y-auto space-y-4 flex-1'}">
                        <div class="liquid-glass p-4 rounded-2xl border border-white/10 space-y-2.5">
                            <div class="font-bold uppercase text-[11px]" style="color:var(--sa-accent-text,#5eead4)">1. Cấu hình MySQL Server trên Master (Nội bộ: 127.0.0.1 | VPS không có MySQL: nhập URL Relay)</div>
                            <div class="grid grid-cols-2 sm:grid-cols-5 gap-2.5 items-end">
                                <div><label class="text-slate-400 block mb-1">Host</label><input id="mb-host" value="${this.esc(cfg.host)}" class="w-full px-2.5 py-1.5 rounded-lg bg-slate-900 border border-white/10 text-white font-mono" /></div>
                                <div><label class="text-slate-400 block mb-1">Port</label><input id="mb-port" value="${this.esc(cfg.port)}" class="w-full px-2.5 py-1.5 rounded-lg bg-slate-900 border border-white/10 text-white font-mono" /></div>
                                <div><label class="text-slate-400 block mb-1">Admin User</label><input id="mb-user" value="${this.esc(cfg.user)}" class="w-full px-2.5 py-1.5 rounded-lg bg-slate-900 border border-white/10 text-white font-mono" /></div>
                                <div><label class="text-slate-400 block mb-1">Password ${cfg.has_password ? '(đã lưu)' : ''}</label><input id="mb-pass" type="password" placeholder="${cfg.has_password ? '•••••• (giữ nguyên)' : 'Nhập mật khẩu...'}" class="w-full px-2.5 py-1.5 rounded-lg bg-slate-900 border border-white/10 text-white font-mono" /></div>
                                <div class="flex gap-1.5">
                                    <button type="button" onclick="MasterMysqlBackup.testConfig()" class="px-2.5 py-1.5 rounded-lg bg-amber-500/20 hover:bg-amber-500/35 text-amber-300 border border-amber-500/30 font-bold">Test</button>
                                    <button type="button" onclick="MasterMysqlBackup.saveConfig()" class="px-3 py-1.5 rounded-lg font-bold flex-1 text-white" style="background:var(--sa-accent-solid,#0f766e)">Lưu</button>
                                </div>
                            </div>
                            <div id="mb-cfg-status" class="text-[11px] text-slate-400"></div>
                        </div>

                        <div class="liquid-glass rounded-2xl border border-white/10 overflow-hidden">
                            <div class="overflow-x-auto">
                            <table class="w-full text-left">
                                <thead class="text-[10.5px] uppercase text-slate-400 border-b border-white/10">
                                    <tr>
                                        <th class="py-2.5 px-3">Quán / Mã</th>
                                        <th class="py-2.5 px-2">Schema &amp; User Cô Lập</th>
                                        <th class="py-2.5 px-2">Đồng bộ gần nhất</th>
                                        <th class="py-2.5 px-3 text-right">Điều khiển On-Demand</th>
                                    </tr>
                                </thead>
                                <tbody class="divide-y divide-white/5">
                                    ${tenants.map(t => {
                                        const on = Number(t.mysql_backup_enabled) === 1;
                                        const code = String(t.tenant_code || '').toLowerCase();
                                        const schema = t.mysql_schema || ('cn_store_' + code);
                                        const muser = t.mysql_user || (code + '@localhost');
                                        return `
                                            <tr class="hover:bg-white/[0.03]">
                                                <td class="py-2.5 px-3">
                                                    <div class="font-bold text-white">${this.esc(t.store_name || t.tenant_code)}</div>
                                                    <div class="text-[10px] font-mono" style="color:var(--sa-accent-text,#5eead4)">${this.esc(t.tenant_code)}</div>
                                                </td>
                                                <td class="py-2.5 px-2 font-mono text-[11px]">
                                                    <div class="text-emerald-300">${this.esc(schema)}</div>
                                                    <div class="text-slate-400 text-[10px]">${this.esc(muser)}</div>
                                                </td>
                                                <td class="py-2.5 px-2 text-[11px]">
                                                    <div class="text-slate-300 font-mono">${this.esc(t.last_mysql_sync_at || 'Chưa đồng bộ')}</div>
                                                    <div class="text-[10px] ${t.last_mysql_sync_status === 'ok' ? 'text-emerald-400' : (t.last_mysql_sync_status === 'error' ? 'text-rose-400' : 'text-amber-300')}">${this.esc(t.last_mysql_sync_summary || t.last_mysql_sync_status || '—')}</div>
                                                </td>
                                                <td class="py-2.5 px-3 text-right">
                                                    <div class="inline-flex items-center gap-1.5 flex-wrap justify-end">
                                                        <button type="button" onclick="MasterMysqlBackup.toggleStore(${t.id}, ${on ? 0 : 1})" class="px-2.5 py-1 rounded-lg font-bold ${on ? 'bg-emerald-500/20 text-emerald-300 border border-emerald-500/40' : 'bg-slate-800 text-slate-400 border border-white/10'}">${on ? 'Đang BẬT' : 'Đang TẮT'}</button>
                                                        <button type="button" ${on ? '' : 'disabled'} onclick="MasterMysqlBackup.verifyStore(${t.id})" class="px-2.5 py-1 rounded-lg font-bold ${on ? 'bg-sky-500/20 hover:bg-sky-500/35 text-sky-300 border border-sky-500/35' : 'bg-slate-900 text-slate-600 cursor-not-allowed'}"><i class="fas fa-check-double mr-1"></i>Kiểm tra</button>
                                                        <button type="button" ${on ? '' : 'disabled'} onclick="MasterMysqlBackup.syncStore(${t.id})" class="px-2.5 py-1 rounded-lg font-bold ${on ? 'bg-indigo-500/25 hover:bg-indigo-500/40 text-indigo-200 border border-indigo-500/40' : 'bg-slate-900 text-slate-600 cursor-not-allowed'}"><i class="fas fa-sync mr-1"></i>Đồng bộ</button>
                                                        <button type="button" ${on ? '' : 'disabled'} onclick="MasterMysqlBackup.syncStore(${t.id}, 'vps')" title="Gọi VPS yêu cầu quán chụp snapshot mới nhất rồi kéo về đổ vào MySQL local" class="mb-btn-vps px-2.5 py-1 rounded-lg font-bold ${on ? 'hover:opacity-90 cursor-pointer' : 'bg-slate-900 text-slate-600 cursor-not-allowed'}"><i class="fas fa-cloud-download-alt mr-1"></i>Từ VPS</button>
                                                        <button type="button" onclick="MasterMysqlBackup.openRestoreModal(${t.id}, '${this.esc(t.tenant_code)}', '${this.esc(t.store_name || t.tenant_code)}')" class="px-2.5 py-1 rounded-lg font-bold bg-amber-500/20 hover:bg-amber-500/35 text-amber-200 border border-amber-500/40"><i class="fas fa-history mr-1"></i>Restore</button>
                                                    </div>
                                                </td>
                                            </tr>
                                        `;
                                    }).join('')}
                                </tbody>
                            </table>
                            </div>
                        </div>
                        <div id="mb-action-log" class="liquid-glass p-3 rounded-xl border border-white/10 font-mono text-[11px] text-slate-300 min-h-[38px]">Sẵn sàng nhận lệnh đồng bộ / kiểm tra cho từng quán.</div>
                    </div>
                </div>
            `;
            container.innerHTML = innerHtml;
        },

        setLog(msg, ok = true) {
            const el = document.getElementById('mb-action-log');
            if (el) {
                el.className = 'p-2.5 rounded-xl bg-slate-950/80 border font-mono text-[11px] ' + (ok ? 'border-emerald-500/35 text-emerald-300' : 'border-rose-500/35 text-rose-300');
                el.textContent = msg;
            }
        },

        async testConfig() {
            const payload = {
                action: 'test',
                host: document.getElementById('mb-host')?.value.trim() || '127.0.0.1',
                port: document.getElementById('mb-port')?.value.trim() || '3306',
                user: document.getElementById('mb-user')?.value.trim() || 'root',
                password: document.getElementById('mb-pass')?.value || ''
            };
            const st = document.getElementById('mb-cfg-status');
            if (st) st.textContent = 'Đang kiểm tra kết nối MySQL...';
            this.setLog('Đang kiểm tra kết nối MySQL...', true);
            const r = await fetch('/api/admin/mysql_backup_config', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(payload) }).then(x => x.json()).catch(e => ({ success: false, message: e.message }));
            if (st) st.innerHTML = `<span class="${r.success ? 'text-emerald-400' : 'text-rose-400'}">${this.esc(r.message)}</span>`;
            this.setLog(r.message || 'Hoàn tất kiểm tra', !!r.success);
        },

        async saveConfig() {
            const payload = {
                action: 'save',
                host: document.getElementById('mb-host')?.value.trim() || '127.0.0.1',
                port: document.getElementById('mb-port')?.value.trim() || '3306',
                user: document.getElementById('mb-user')?.value.trim() || 'root',
                password: document.getElementById('mb-pass')?.value || ''
            };
            const st = document.getElementById('mb-cfg-status');
            if (st) st.textContent = 'Đang lưu cấu hình MySQL...';
            this.setLog('Đang lưu cấu hình MySQL...', true);
            const r = await fetch('/api/admin/mysql_backup_config', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(payload) }).then(x => x.json()).catch(e => ({ success: false, message: e.message }));
            if (st) st.innerHTML = `<span class="${r.success ? 'text-emerald-400' : 'text-rose-400'}">${this.esc(r.message)}</span>`;
            this.setLog(r.message || 'Đã lưu cấu hình', !!r.success);
        },

        async toggleStore(tenantId, enabled) {
            this.setLog(enabled ? 'Đang khởi tạo Schema & User MySQL riêng cho quán...' : 'Đang tắt chế độ sao lưu MySQL...', true);
            const r = await fetch('/api/admin/tenants/mysql_backup', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ tenant_id: tenantId, action: 'toggle', enabled }) }).then(x => x.json()).catch(e => ({ success: false, message: e.message }));
            this.setLog(r.message || 'Hoàn tất', !!r.success);
            if (r.success) setTimeout(() => this.openConsole(), 600);
        },

        async verifyStore(tenantId) {
            this.setLog('Đang gửi lệnh CHECK_DB_SYNC xuống quán & đối soát với MySQL...', true);
            const r = await fetch('/api/admin/tenants/mysql_backup', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ tenant_id: tenantId, action: 'verify', pull_fresh: true }) }).then(x => x.json()).catch(e => ({ success: false, message: e.message }));
            this.setLog(r.message || JSON.stringify(r), !!r.success);
        },

        async syncStore(tenantId, mode) {
            if (this._pollTimer) { clearInterval(this._pollTimer); this._pollTimer = null; }
            const fromVps = mode === 'vps';
            this.setLog(fromVps ? '⏳ Đang gửi lệnh qua VPS Master để quán chụp snapshot mới & kéo về MySQL local...' : '⏳ Đang gửi lệnh SYNC_DB_BACKUP tức thì xuống đúng quán được chọn...', true);
            const r = await fetch('/api/admin/tenants/mysql_backup', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ tenant_id: tenantId, action: fromVps ? 'sync_from_vps' : 'sync_now' }) }).then(x => x.json()).catch(e => ({ success: false, message: e.message }));
            if (!r.success) {
                this.setLog(r.message || 'Lỗi gửi lệnh đồng bộ', false);
                return;
            }
            this.setLog(`⏳ ${r.message} (0s)...`, true);
            let elapsed = 0;
            const limit = fromVps ? 180 : 60;
            this._pollTimer = setInterval(async () => {
                elapsed += 1.5;
                const alive = document.getElementById('sa-mysql-backup-modal') || document.getElementById('mb-log');
                if (!alive || elapsed > limit) {
                    clearInterval(this._pollTimer);
                    this._pollTimer = null;
                    if (elapsed > limit) this.setLog(`⚠️ Hết thời gian chờ phản hồi (${limit}s) — ${fromVps ? 'Kiểm tra kết nối tới VPS Master.' : 'Nếu quán đang nối VPS thì bấm nút "Từ VPS".'}`, false);
                    return;
                }
                const st = await fetch('/api/admin/tenants/mysql_backup', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ tenant_id: tenantId, action: 'status' }) }).then(x => x.json()).catch(() => null);
                const row = st && st.data;
                if (!row) return;
                const s = row.last_mysql_sync_status || '';
                if (s === 'ok') {
                    clearInterval(this._pollTimer);
                    this._pollTimer = null;
                    await this.openConsole();
                    this.setLog(`✅ ${row.last_mysql_sync_summary || 'Đồng bộ MySQL thành công!'} (${row.last_mysql_sync_at || ''})`, true);
                } else if (s === 'error') {
                    clearInterval(this._pollTimer);
                    this._pollTimer = null;
                    await this.openConsole();
                    this.setLog(`❌ Lỗi đồng bộ: ${row.last_mysql_sync_summary || 'Không rõ nguyên nhân'}`, false);
                } else {
                    this.setLog(`⏳ ${row.last_mysql_sync_summary || 'Đang xử lý đồng bộ'} (${Math.round(elapsed)}s)...`, true);
                }
            }, 1500);
        },

        async openRestoreModal(tenantId, tenantCode, storeName) {
            document.getElementById('sa-restore-modal')?.remove();
            const m = document.createElement('div');
            m.id = 'sa-restore-modal';
            m.className = 'fixed inset-0 z-[10000] bg-black/75 backdrop-blur-sm flex items-center justify-center p-4';
            document.body.appendChild(m);
            m.innerHTML = `<div class="w-full max-w-2xl rounded-2xl bg-slate-900 border border-amber-500/40 p-4 text-xs text-slate-200">⏳ Đang tải danh sách bản sao lưu của ${this.esc(tenantCode)}...</div>`;
            const res = await fetch('/api/admin/tenants/backups?tenant_id=' + encodeURIComponent(tenantId)).then(r => r.json()).catch(() => ({}));
            const list = (res && res.backups) || [];
            m.innerHTML = `
                <div class="w-full max-w-2xl max-h-[82vh] rounded-2xl bg-slate-900 border border-amber-500/40 flex flex-col overflow-hidden text-xs">
                    <div class="px-4 py-3 border-b border-white/10 flex items-center justify-between bg-amber-950/30">
                        <div>
                            <h4 class="font-bold text-amber-200 text-sm">♻️ KHÔI PHỤC DỮ LIỆU (RESTORE) — ${this.esc(tenantCode)} (${this.esc(storeName)})</h4>
                            <p class="text-[11px] text-slate-400">Slave sẽ tự chụp bản dự phòng trước khi ghi đè <code>store_local.db</code></p>
                        </div>
                        <button type="button" onclick="document.getElementById('sa-restore-modal')?.remove()" class="w-7 h-7 rounded-lg bg-white/10 text-slate-300">✕</button>
                    </div>
                    <div class="p-4 overflow-y-auto space-y-2 flex-1">
                        ${!list.length ? '<div class="text-slate-400 py-6 text-center">Chưa có bản backup .db nào cho quán này. Hãy bấm "Đồng bộ" trước.</div>' : list.map(b => `
                            <div class="flex items-center justify-between gap-2 p-2.5 rounded-xl bg-slate-950/80 border border-white/10">
                                <div>
                                    <div class="font-mono font-bold text-white">${this.esc(b.filename)}</div>
                                    <div class="text-[10.5px] text-slate-400">Nguồn: <b>${this.esc(b.source)}</b> • ${b.size_mb} MB</div>
                                </div>
                                <button type="button" onclick="MasterMysqlBackup.triggerRestore(${tenantId}, '${this.esc(b.source)}', '${this.esc(b.filename)}')" class="px-3 py-1.5 rounded-lg bg-amber-500/25 hover:bg-amber-500/40 text-amber-200 border border-amber-500/40 font-bold">♻️ Khôi phục bản này</button>
                            </div>
                        `).join('')}
                    </div>
                    <div id="rst-msg" class="px-4 py-2 border-t border-white/10 text-[11px] font-mono text-slate-300">Chọn một bản backup để khôi phục xuống máy quán.</div>
                </div>
            `;
        },

        async triggerRestore(tenantId, source, filename) {
            if (!confirm(`Xác nhận KHÔI PHỤC bản "${filename}" xuống máy quán?\n(Máy quán sẽ tự sao lưu bản hiện tại trước khi khôi phục.)`)) return;
            const msgEl = document.getElementById('rst-msg');
            if (msgEl) msgEl.textContent = '⏳ Đang gửi lệnh khôi phục xuống máy quán...';
            const r = await fetch('/api/admin/tenants/restore_backup', {
                method: 'POST', headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ tenant_id: tenantId, source, filename, mode: 'full' })
            }).then(x => x.json()).catch(() => null);
            if (msgEl) {
                msgEl.className = 'px-4 py-2 border-t border-white/10 text-[11px] font-mono ' + (r && r.success ? 'text-emerald-300' : 'text-rose-300');
                msgEl.textContent = (r && r.message) || 'Lỗi gửi lệnh khôi phục';
            }
        },

        async openChainsModal() {
            document.getElementById('sa-chains-modal')?.remove();
            const m = document.createElement('div');
            m.id = 'sa-chains-modal';
            m.className = 'fixed inset-0 z-[10000] bg-black/75 backdrop-blur-sm flex items-center justify-center p-4';
            document.body.appendChild(m);
            m.innerHTML = '<div class="w-full max-w-4xl rounded-2xl bg-slate-900 border border-amber-500/40 p-5 text-xs text-slate-200">⏳ Đang tải danh sách Chuỗi quán...</div>';
            const res = await fetch('/api/admin/chains').then(r => r.json()).catch(() => ({}));
            const chains = (res && res.chains) || [];
            const tenants = (res && res.tenants) || [];
            m.innerHTML = `
                <div class="w-full max-w-4xl max-h-[86vh] rounded-2xl bg-slate-900 border border-amber-500/40 flex flex-col overflow-hidden text-xs">
                    <div class="px-5 py-3 border-b border-white/10 flex items-center justify-between bg-amber-950/30">
                        <div>
                            <h4 class="font-bold text-amber-200 text-sm">🏢 QUẢN LÝ CHUỖI QUÁN CÙNG 1 CHỦ</h4>
                            <p class="text-[11px] text-slate-400">Gom nhóm chi nhánh cùng chủ • Backup cả chuỗi 1 chạm • Nhân bản Menu/Công thức/Khách VIP sang chi nhánh mới</p>
                        </div>
                        <button type="button" onclick="document.getElementById('sa-chains-modal')?.remove()" class="w-7 h-7 rounded-lg bg-white/10 text-slate-300">✕</button>
                    </div>
                    <div class="p-4 overflow-y-auto space-y-4 flex-1">
                        <div class="p-3.5 rounded-xl bg-slate-950/80 border border-white/10 space-y-2.5">
                            <div class="font-bold text-amber-300">➕ Tạo / Cập nhật Chuỗi Quán</div>
                            <input type="hidden" id="ch-id" value="0" />
                            <div class="grid grid-cols-1 sm:grid-cols-3 gap-2">
                                <input id="ch-name" placeholder="Tên chuỗi quán" class="px-2.5 py-1.5 rounded-lg bg-slate-900 border border-white/10 text-white" />
                                <input id="ch-owner" placeholder="Tên chủ chuỗi" class="px-2.5 py-1.5 rounded-lg bg-slate-900 border border-white/10 text-white" />
                                <input id="ch-phone" placeholder="SĐT chủ chuỗi" class="px-2.5 py-1.5 rounded-lg bg-slate-900 border border-white/10 text-white" />
                            </div>
                            <div>
                                <div class="text-[11px] text-slate-400 mb-1">Chọn các chi nhánh thuộc chuỗi này:</div>
                                <div class="flex flex-wrap gap-2 max-h-28 overflow-y-auto p-2 rounded-lg bg-slate-900/80 border border-white/10">
                                    ${tenants.map(t => `<label class="inline-flex items-center gap-1.5 px-2 py-1 rounded bg-white/5 cursor-pointer"><input type="checkbox" class="ch-tchk" value="${t.id}" /> <span>${this.esc(t.tenant_code)} — ${this.esc(t.store_name)}</span></label>`).join('')}
                                </div>
                            </div>
                            <button type="button" onclick="MasterMysqlBackup.saveChain()" class="px-3.5 py-1.5 rounded-lg bg-emerald-500/25 text-emerald-200 border border-emerald-500/40 font-bold">💾 Lưu Chuỗi Quán</button>
                        </div>

                        <div class="space-y-2.5">
                            ${!chains.length ? '<div class="text-slate-400 text-center py-4">Chưa có chuỗi quán nào.</div>' : chains.map(c => `
                                <div class="p-3.5 rounded-xl bg-slate-950/70 border border-white/10 space-y-2">
                                    <div class="flex flex-wrap items-center justify-between gap-2">
                                        <div>
                                            <span class="font-bold text-white text-sm">${this.esc(c.chain_name)}</span>
                                            <span class="text-slate-400 ml-2">${this.esc(c.owner_name)} ${c.owner_phone ? '• ' + this.esc(c.owner_phone) : ''}</span>
                                        </div>
                                        <div class="flex gap-1.5">
                                            <button type="button" onclick="MasterMysqlBackup.backupChain(${c.id})" class="px-2.5 py-1 rounded-lg bg-indigo-500/25 text-indigo-200 border border-indigo-500/40 font-bold">🔄 Backup Cả Chuỗi (${(c.stores || []).length})</button>
                                            <button type="button" onclick="MasterMysqlBackup.deleteChain(${c.id})" class="px-2.5 py-1 rounded-lg bg-rose-500/20 text-rose-300 border border-rose-500/35 font-bold">Xóa</button>
                                        </div>
                                    </div>
                                    <div class="flex flex-wrap gap-1.5">
                                        ${(c.stores || []).map(s => `<span class="px-2 py-0.5 rounded bg-sky-500/15 text-sky-300 border border-sky-500/30 font-mono">${this.esc(s.tenant_code)}: ${this.esc(s.store_name)}</span>`).join('')}
                                    </div>
                                    ${(c.stores || []).length >= 2 ? `
                                        <div class="flex flex-wrap items-center gap-2 pt-1.5 border-t border-white/5">
                                            <span class="text-slate-400">Nhân bản Menu/Công thức/Khách VIP từ:</span>
                                            <select id="cl-src-${c.id}" class="px-2 py-1 rounded bg-slate-900 border border-white/10">${(c.stores || []).map(s => `<option value="${s.id}">${this.esc(s.tenant_code)} — ${this.esc(s.store_name)}</option>`).join('')}</select>
                                            <span class="text-slate-400">→ sang:</span>
                                            <select id="cl-dst-${c.id}" class="px-2 py-1 rounded bg-slate-900 border border-white/10">${(c.stores || []).map(s => `<option value="${s.id}">${this.esc(s.tenant_code)} — ${this.esc(s.store_name)}</option>`).join('')}</select>
                                            <button type="button" onclick="MasterMysqlBackup.cloneChain(${c.id})" class="px-2.5 py-1 rounded-lg bg-amber-500/25 text-amber-200 border border-amber-500/40 font-bold">📋 Nhân bản sang chi nhánh</button>
                                        </div>
                                    ` : ''}
                                </div>
                            `).join('')}
                        </div>
                    </div>
                    <div id="ch-msg" class="px-4 py-2 border-t border-white/10 text-[11px] font-mono text-slate-300">Sẵn sàng quản lý chuỗi quán.</div>
                </div>
            `;
        },

        async saveChain() {
            const tenant_ids = [...document.querySelectorAll('.ch-tchk:checked')].map(x => Number(x.value));
            const r = await fetch('/api/admin/chains/save', {
                method: 'POST', headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({
                    id: Number(document.getElementById('ch-id')?.value || 0),
                    chain_name: document.getElementById('ch-name')?.value.trim() || '',
                    owner_name: document.getElementById('ch-owner')?.value.trim() || '',
                    owner_phone: document.getElementById('ch-phone')?.value.trim() || '',
                    tenant_ids
                })
            }).then(x => x.json()).catch(() => null);
            if (r && r.success) { await this.openChainsModal(); document.getElementById('ch-msg').textContent = '✅ ' + r.message; }
            else if (document.getElementById('ch-msg')) document.getElementById('ch-msg').textContent = '❌ ' + ((r && r.message) || 'Lỗi lưu chuỗi');
        },

        async deleteChain(id) {
            if (!confirm('Xóa chuỗi quán này? (Các quán bên trong không bị xóa.)')) return;
            await fetch('/api/admin/chains/delete', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ id }) });
            await this.openChainsModal();
        },

        async backupChain(chainId) {
            const r = await fetch('/api/admin/chains/backup_all', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ chain_id: chainId }) }).then(x => x.json()).catch(() => null);
            const el = document.getElementById('ch-msg');
            if (el) el.textContent = (r && r.success ? '✅ ' : '❌ ') + ((r && r.message) || 'Lỗi');
        },

        async cloneChain(chainId) {
            const src = Number(document.getElementById('cl-src-' + chainId)?.value || 0);
            const dst = Number(document.getElementById('cl-dst-' + chainId)?.value || 0);
            if (!src || !dst || src === dst) { alert('Hãy chọn Quán nguồn và Chi nhánh đích khác nhau!'); return; }
            if (!confirm('Nhân bản Menu, Công thức, Nguyên liệu, Khuyến mãi & Khách VIP từ quán nguồn sang chi nhánh đích?\n(Hóa đơn cũ của chi nhánh đích được giữ nguyên, dữ liệu menu cũ của chi nhánh đích sẽ thay bằng quán nguồn.)')) return;
            const r = await fetch('/api/admin/chains/clone_template', {
                method: 'POST', headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ source_tenant_id: src, target_tenant_id: dst })
            }).then(x => x.json()).catch(() => null);
            const el = document.getElementById('ch-msg');
            if (el) el.textContent = (r && r.success ? '✅ ' : '❌ ') + ((r && r.message) || 'Lỗi nhân bản');
        }
    };

    window.MasterMysqlBackup = MasterMysqlBackup;
    window.SuperAdmin = window.SuperAdmin || {};
    window.SuperAdmin.mysqlBackup = MasterMysqlBackup;
})(window);
