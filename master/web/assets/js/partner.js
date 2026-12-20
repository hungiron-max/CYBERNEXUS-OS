const PartnerPortal = {
    profile: null,
    plans: [],
    catalog: [],
    tenants: [],
    walletLogs: [],
    leads: [],
    _knownLeadIds: new Set(),
    _leadsLoadedOnce: false,
    _authToken: '',

    async _getDeviceId() {
        let did = '';
        try { did = localStorage.getItem('cn_partner_did') || ''; } catch (_) {}
        if (!did) {
            try {
                const m = document.cookie.match(/(?:^|;\s*)cn_partner_did=([^;]+)/);
                if (m) did = decodeURIComponent(m[1]);
            } catch (_) {}
        }
        if (!did) {
            try { did = await this._idbGet('device_id') || ''; } catch (_) {}
        }
        if (!did) {
            did = 'did_' + (typeof crypto !== 'undefined' && crypto.randomUUID
                ? crypto.randomUUID()
                : (Date.now().toString(36) + '_' + Math.random().toString(36).slice(2, 10)));
        }
        try { localStorage.setItem('cn_partner_did', did); } catch (_) {}
        try { document.cookie = 'cn_partner_did=' + encodeURIComponent(did) + '; Path=/; Max-Age=31536000; SameSite=Lax'; } catch (_) {}
        try { await this._idbSet('device_id', did); } catch (_) {}
        return did;
    },

    _openAuthIdb() {
        return new Promise((resolve) => {
            if (!('indexedDB' in window)) return resolve(null);
            try {
                const req = indexedDB.open('cn_partner_auth_db', 1);
                req.onupgradeneeded = () => {
                    const db = req.result;
                    if (!db.objectStoreNames.contains('kv')) db.createObjectStore('kv');
                };
                req.onsuccess = () => resolve(req.result);
                req.onerror = () => resolve(null);
            } catch (_) { resolve(null); }
        });
    },

    async _idbSet(k, v) {
        const db = await this._openAuthIdb();
        if (!db) return;
        return new Promise((resolve) => {
            const tm = setTimeout(() => { try { db.close(); } catch (_) {} resolve(); }, 1200);
            try {
                const tx = db.transaction('kv', 'readwrite');
                tx.objectStore('kv').put(v, k);
                tx.oncomplete = () => { clearTimeout(tm); try { db.close(); } catch (_) {} resolve(); };
                tx.onerror = () => { clearTimeout(tm); try { db.close(); } catch (_) {} resolve(); };
            } catch (_) { clearTimeout(tm); resolve(); }
        });
    },

    async _idbGet(k) {
        const db = await this._openAuthIdb();
        if (!db) return '';
        return new Promise((resolve) => {
            const tm = setTimeout(() => { try { db.close(); } catch (_) {} resolve(''); }, 1200);
            try {
                const tx = db.transaction('kv', 'readonly');
                const req = tx.objectStore('kv').get(k);
                req.onsuccess = () => { clearTimeout(tm); const v = req.result || ''; try { db.close(); } catch (_) {} resolve(v); };
                req.onerror = () => { clearTimeout(tm); try { db.close(); } catch (_) {} resolve(''); };
            } catch (_) { clearTimeout(tm); resolve(''); }
        });
    },

    async _idbDel(k) {
        const db = await this._openAuthIdb();
        if (!db) return;
        return new Promise((resolve) => {
            const tm = setTimeout(() => { try { db.close(); } catch (_) {} resolve(); }, 1200);
            try {
                const tx = db.transaction('kv', 'readwrite');
                tx.objectStore('kv').delete(k);
                tx.oncomplete = () => { clearTimeout(tm); try { db.close(); } catch (_) {} resolve(); };
                tx.onerror = () => { clearTimeout(tm); try { db.close(); } catch (_) {} resolve(); };
            } catch (_) { clearTimeout(tm); resolve(); }
        });
    },

    async _saveToken(tok) {
        const t = String(tok || '').trim();
        if (!t) return;
        this._authToken = t;
        const sec = location.protocol === 'https:' ? '; Secure' : '';
        try { localStorage.setItem('cn_partner_token', t); } catch (_) {}
        try { document.cookie = 'cn_partner_token_ls=' + encodeURIComponent(t) + '; Path=/; Max-Age=2592000; SameSite=Lax' + sec; } catch (_) {}
        await this._idbSet('token', t);
    },

    async _loadToken() {
        if (this._authToken) return this._authToken;
        let t = '';
        try { t = localStorage.getItem('cn_partner_token') || ''; } catch (_) {}
        if (!t) {
            try {
                const m = document.cookie.match(/(?:^|;\s*)cn_partner_token_ls=([^;]+)/);
                if (m) t = decodeURIComponent(m[1]);
            } catch (_) {}
        }
        if (!t) t = await this._idbGet('token');
        if (t) {
            this._authToken = t;
            try { localStorage.setItem('cn_partner_token', t); } catch (_) {}
        }
        return t;
    },

    async _clearToken() {
        this._authToken = '';
        try { localStorage.removeItem('cn_partner_token'); } catch (_) {}
        try { document.cookie = 'cn_partner_token_ls=; Path=/; Max-Age=0; SameSite=Lax'; } catch (_) {}
        await this._idbDel('token');
    },

    async init() {
        if (!window._cnPartnerFetchWrapped) {
            window._cnPartnerFetchWrapped = true;
            const origFetch = window.fetch.bind(window);
            window.fetch = async (...args) => {
                const url = typeof args[0] === 'string' ? args[0] : (args[0]?.url || '');
                if (PartnerPortal._authToken && url.startsWith('/api/')) {
                    const opts = Object.assign({}, args[1] || {});
                    const hdrs = new Headers(opts.headers || {});
                    if (!hdrs.has('Authorization')) hdrs.set('Authorization', 'Bearer ' + PartnerPortal._authToken);
                    if (!hdrs.has('X-Partner-Token')) hdrs.set('X-Partner-Token', PartnerPortal._authToken);
                    opts.headers = hdrs;
                    if (!opts.credentials) opts.credentials = 'same-origin';
                    args = [args[0], opts];
                }
                const resp = await origFetch(...args);
                if (resp.status === 401 && (url.includes('/api/partner/portal') || url.includes('/api/partner/haas'))) {
                    try {
                        const clone = resp.clone();
                        const jd = await clone.json();
                        if (jd && (jd.kicked || jd.code === 'SESSION_KICKED')) {
                            PartnerPortal.handleForceLogout(jd.message);
                        }
                    } catch (_) {}
                }
                return resp;
            };
        }
        await this._loadToken();
        try {
            const hdrs = { 'Content-Type': 'application/json' };
            if (this._authToken) {
                hdrs['Authorization'] = 'Bearer ' + this._authToken;
                hdrs['X-Partner-Token'] = this._authToken;
            }
            const res = await fetch('/api/partner/auth?action=session_check', {
                method: 'POST',
                credentials: 'same-origin',
                headers: hdrs,
                body: JSON.stringify({ token: this._authToken || '' })
            });
            if (res.status >= 500) {
                if (this._authToken) {
                    document.getElementById('partner-login-overlay').classList.add('hidden');
                    document.getElementById('partner-app').classList.remove('hidden');
                    this.refreshAll().catch(() => {});
                    return;
                }
            }
            const d = await res.json().catch(() => ({}));
            if (res.ok && d.success && d.authenticated) {
                document.getElementById('partner-login-overlay').classList.add('hidden');
                document.getElementById('partner-app').classList.remove('hidden');
                await this.refreshAll();
                return;
            }
            if (res.status === 401) {
                await this._clearToken();
            }
            if (d && (d.kicked || d.code === 'SESSION_KICKED') && d.message) {
                const err = document.getElementById('partner-login-err');
                if (err) { err.textContent = d.message; err.classList.remove('hidden'); }
            }
        } catch (_) {
            // Network blip / iOS wakeup: keep session open if token exists (like cs.html)
            if (this._authToken) {
                document.getElementById('partner-login-overlay').classList.add('hidden');
                document.getElementById('partner-app').classList.remove('hidden');
                this.refreshAll().catch(() => {});
                return;
            }
        }
        try {
            const savedUser = localStorage.getItem('cn_partner_remember_user') || '';
            const uEl = document.getElementById('p-login-user');
            const rEl = document.getElementById('p-login-remember');
            if (savedUser && uEl && rEl) {
                uEl.value = savedUser;
                rEl.checked = true;
            }
        } catch (_) {}
        document.getElementById('partner-login-overlay').classList.remove('hidden');
        document.getElementById('partner-app').classList.add('hidden');
    },

    openForgotView() {
        document.getElementById('p-login-view')?.classList.add('hidden');
        document.getElementById('p-forgot-view')?.classList.remove('hidden');
        const msgEl = document.getElementById('p-forgot-msg');
        if (msgEl) msgEl.classList.add('hidden');
        const u = document.getElementById('p-login-user')?.value.trim() || '';
        const pfU = document.getElementById('pf-user');
        if (pfU && u) pfU.value = u;
        (pfU && !pfU.value ? pfU : document.getElementById('pf-totp'))?.focus();
    },

    closeForgotView() {
        document.getElementById('p-forgot-view')?.classList.add('hidden');
        document.getElementById('p-login-view')?.classList.remove('hidden');
    },

    async submitForgotPassword(e) {
        e.preventDefault();
        const msgEl = document.getElementById('p-forgot-msg');
        const setMsg = (txt, ok) => {
            if (!msgEl) return;
            msgEl.textContent = txt;
            msgEl.className = `p-3 rounded-2xl text-xs font-semibold text-center ${ok ? 'bg-emerald-500/20 border border-emerald-400/40 text-emerald-200' : 'bg-rose-500/20 border border-rose-400/40 text-rose-200'}`;
        };
        const username = document.getElementById('pf-user').value.trim();
        const totp_code = document.getElementById('pf-totp').value.trim();
        const new_password = document.getElementById('pf-new-pw').value;
        const confirm_pw = document.getElementById('pf-confirm-pw').value;
        if (new_password !== confirm_pw) {
            setMsg('Mật khẩu xác nhận không khớp!', false);
            return;
        }
        const btn = document.getElementById('pf-submit-btn');
        if (btn) btn.disabled = true;
        try {
            const res = await fetch('/api/partner/auth?action=forgot_password_2fa', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ username, totp_code, new_password })
            });
            const d = await res.json();
            if (res.ok && d.success) {
                setMsg(d.message || 'Đặt lại mật khẩu thành công!', true);
                document.getElementById('pf-totp').value = '';
                document.getElementById('pf-new-pw').value = '';
                document.getElementById('pf-confirm-pw').value = '';
                setTimeout(() => {
                    const uEl = document.getElementById('p-login-user');
                    if (uEl) uEl.value = username;
                    this.closeForgotView();
                }, 1400);
            } else {
                setMsg(d.message || 'Không thể đặt lại mật khẩu!', false);
            }
        } catch (_) {
            setMsg('Lỗi kết nối máy chủ!', false);
        } finally {
            if (btn) btn.disabled = false;
        }
    },

    togglePw() {
        const inp = document.getElementById('p-login-pass');
        const btn = document.getElementById('p-login-eye');
        if (!inp || !btn) return;
        const show = inp.type === 'password';
        inp.type = show ? 'text' : 'password';
        btn.setAttribute('aria-pressed', show ? 'true' : 'false');
        btn.innerHTML = show ? '<i class="fas fa-eye-slash"></i>' : '<i class="fas fa-eye"></i>';
    },

    async login(e) {
        e.preventDefault();
        const errEl = document.getElementById('partner-login-err');
        errEl.classList.add('hidden');
        const username = document.getElementById('p-login-user').value.trim();
        const password = document.getElementById('p-login-pass').value;
        const totp_code = document.getElementById('p-login-totp')?.value.trim() || '';
        const device_id = await this._getDeviceId();
        try {
            const res = await fetch('/api/partner/auth?action=login', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                credentials: 'same-origin',
                body: JSON.stringify({ username, password, totp_code, device_id })
            });
            const d = await res.json();
            if (d.requires_2fa) {
                document.getElementById('p-login-2fa-wrap')?.classList.remove('hidden');
                document.getElementById('p-login-totp')?.focus();
                if (!d.success) {
                    errEl.textContent = d.message || 'Mã 2FA không hợp lệ!';
                    errEl.classList.remove('hidden');
                }
                return;
            }
            if (res.ok && d.success) {
                if (d.token) await this._saveToken(d.token);
                // Preserve/unlock bell & audio inside login user gesture so user doesn't need to re-enable
                if (this._bellEnabled) {
                    this._audioUnlocked = true;
                    try { localStorage.setItem('cn_partner_bell_unlocked', '1'); } catch (_) {}
                    try {
                        const Ctx = window.AudioContext || window.webkitAudioContext;
                        if (Ctx) {
                            if (!this._audioCtx) this._audioCtx = new Ctx();
                            if (this._audioCtx.state === 'suspended' && typeof this._audioCtx.resume === 'function') {
                                this._audioCtx.resume();
                            }
                        }
                    } catch (_) {}
                }
                try {
                    const rem = document.getElementById('p-login-remember')?.checked;
                    if (rem) localStorage.setItem('cn_partner_remember_user', username);
                    else localStorage.removeItem('cn_partner_remember_user');
                } catch (_) {}
                document.getElementById('p-login-pass').value = '';
                if (document.getElementById('p-login-totp')) document.getElementById('p-login-totp').value = '';
                document.getElementById('p-login-2fa-wrap')?.classList.add('hidden');
                document.getElementById('partner-login-overlay').classList.add('hidden');
                document.getElementById('partner-app').classList.remove('hidden');
                await this.refreshAll();
            } else {
                errEl.textContent = d.message || 'Đăng nhập thất bại!';
                errEl.classList.remove('hidden');
            }
        } catch (_) {
            errEl.textContent = 'Lỗi kết nối máy chủ!';
            errEl.classList.remove('hidden');
        }
    },

    handleForceLogout(reason) {
        if (this._hbTimer) { clearInterval(this._hbTimer); this._hbTimer = null; }
        this._clearToken();
        const app = document.getElementById('partner-app');
        const ov = document.getElementById('partner-login-overlay');
        const err = document.getElementById('partner-login-err');
        if (app) app.classList.add('hidden');
        if (ov) ov.classList.remove('hidden');
        if (err) {
            err.textContent = reason || 'Tài khoản đã được đăng nhập trên thiết bị/IP khác. Phiên hiện tại đã bị đăng xuất!';
            err.classList.remove('hidden');
        }
    },

    async logout() {
        await fetch('/api/partner/auth?action=logout', { method: 'POST', credentials: 'same-origin' }).catch(() => {});
        await this._clearToken();
        location.reload();
    },

    async refreshAll() {
        await Promise.all([
            this.loadProfile(),
            this.loadPlans(),
            this.loadCatalog(),
            this.loadTenants(),
            this.loadWalletLogs(),
            this.loadLeads(true)
        ]);
        if (!this._leadsTimer) {
            this._leadsTimer = setInterval(() => this.loadLeads(true), 15000);
        }
        this.syncBellUi();
        this._ensurePushSubscription().then(() => this.syncBellUi());
        if (!this._swMsgBound && 'serviceWorker' in navigator) {
            this._swMsgBound = true;
            navigator.serviceWorker.addEventListener('message', (ev) => {
                if (ev && ev.data && ev.data.type === 'CN_PARTNER_NEW_LEAD') {
                    this.loadLeads(false);
                }
            });
        }
    },

    async loadProfile() {
        const r = await fetch('/api/partner/portal?action=get_profile', { credentials: 'same-origin' });
        const d = await r.json();
        if (!d.success) return;
        if (!this._hbTimer) {
            this._hb401Streak = 0;
            this._hbTimer = setInterval(async () => {
                try {
                    const hbRes = await fetch('/api/partner/portal?action=heartbeat', { credentials: 'same-origin' });
                    if (hbRes.status === 401) {
                        const hbData = await hbRes.json().catch(() => ({}));
                        this._hb401Streak = (this._hb401Streak || 0) + 1;
                        if (hbData && (hbData.kicked || hbData.code === 'SESSION_KICKED')) {
                            this.handleForceLogout(hbData.message || 'Tài khoản đã đăng nhập trên thiết bị khác. Phiên hiện tại đã bị đăng xuất!');
                        } else if (this._hb401Streak >= 2) {
                            this.handleForceLogout(hbData.message || 'Phiên đăng nhập đã hết hạn!');
                        }
                    } else if (hbRes.ok) {
                        this._hb401Streak = 0;
                    }
                } catch (_) {}
            }, 15000);
        }
        this.profile = d.profile;
        const p = this.profile;
        const tierLabel = { bronze: '🥉 Đồng', silver: '🥈 Bạc', gold: '🥇 Vàng', diamond: '💎 Kim Cương' }[p.tier] || '🥇 Vàng';
        document.getElementById('hdr-company-name').textContent = `${p.company_name} (${p.reseller_code})`;
        document.getElementById('kpi-tier').textContent = `${tierLabel} · Giảm ${p.discount_percent}%`;
        document.getElementById('kpi-code').textContent = `Mã ĐL: ${p.reseller_code}`;
        document.getElementById('kpi-wallet').textContent = `${Number(p.wallet_balance || 0).toLocaleString('vi-VN')} đ`;
        document.getElementById('kpi-stores').textContent = String(p.total_tenants || 0);
        document.getElementById('kpi-spent').textContent = `${Number(p.total_spent || 0).toLocaleString('vi-VN')} đ`;
        const haasBtn = document.getElementById('ptab-btn-haas');
        const haasMobBtn = document.getElementById('pmnav-btn-haas');
        const hideHaas = Number(p.allow_haas_quote) !== 1;
        if (haasBtn) haasBtn.classList.toggle('hidden', hideHaas);
        if (haasMobBtn) haasMobBtn.classList.toggle('hidden', hideHaas);
        const themeBtn = document.getElementById('ptab-btn-theme');
        const themeMobBtn = document.getElementById('pmnav-btn-theme');
        const hideTheme = Number(p.allow_theme_studio) !== 1;
        if (themeBtn) themeBtn.classList.toggle('hidden', hideTheme);
        if (themeMobBtn) themeMobBtn.classList.toggle('hidden', hideTheme);
    },

    async loadPlans() {
        const r = await fetch('/api/partner/portal?action=get_plans', { credentials: 'same-origin' });
        const d = await r.json();
        if (d.success) this.plans = d.data || [];
    },

    async loadCatalog() {
        const r = await fetch('/api/partner/portal?action=get_module_catalog', { credentials: 'same-origin' });
        const d = await r.json();
        if (d.success) this.catalog = d.data || [];
    },

    async loadTenants() {
        const r = await fetch('/api/partner/portal?action=get_tenants', { credentials: 'same-origin' });
        const d = await r.json();
        if (d.success) {
            this.tenants = d.data || [];
            this.renderStores();
        }
    },

    async loadWalletLogs() {
        const r = await fetch('/api/partner/portal?action=get_wallet_logs', { credentials: 'same-origin' });
        const d = await r.json();
        if (d.success) {
            this.walletLogs = d.data || [];
            this.renderWalletLogs();
        }
    },

    switchTab(tab) {
        const allowHaas = this.profile && Number(this.profile.allow_haas_quote) === 1;
        const allowTheme = this.profile && Number(this.profile.allow_theme_studio) === 1;
        if (tab === 'haas' && !allowHaas) return;
        if (tab === 'theme' && !allowTheme) return;
        ['stores', 'leads', 'wallet', 'guide', 'haas', 'theme'].forEach(t => {
            const sec = document.getElementById(`ptab-${t}`);
            if (sec) sec.classList.toggle('hidden', t !== tab);
            const btn = document.getElementById(`ptab-btn-${t}`);
            if (btn) {
                const hideBtn = (t === 'haas' && !allowHaas) || (t === 'theme' && !allowTheme);
                btn.className = (hideBtn ? 'hidden ' : '') + (t === tab
                    ? 'px-4 py-2 rounded-xl text-xs font-bold bg-teal-500/20 text-teal-300 border border-teal-500/40 cursor-pointer inline-flex items-center gap-1.5'
                    : 'px-4 py-2 rounded-xl text-xs font-bold text-slate-300 hover:bg-white/5 cursor-pointer inline-flex items-center gap-1.5');
            }
            const mbtn = document.getElementById(`pmnav-btn-${t}`);
            if (mbtn) {
                if ((t === 'haas' && !allowHaas) || (t === 'theme' && !allowTheme)) mbtn.classList.add('hidden');
                mbtn.classList.toggle('active', t === tab);
            }
        });
        if (tab === 'theme') this.initThemeTab();
        if (tab === 'leads') this.loadLeads(false);
        if (tab === 'haas' && window.HaasQuote) {
            HaasQuote.mount('partner-haas-root', 'partner', this.profile);
        }
    },

    _audioCtx: null,
    _bellEnabled: (function () { try { return localStorage.getItem('cn_partner_bell') !== '0'; } catch (_) { return true; } })(),
    _audioUnlocked: (function () { try { return localStorage.getItem('cn_partner_bell_unlocked') === '1'; } catch (_) { return false; } })(),

    _unlockAndPlayChimeSync() {
        this._bellEnabled = true;
        this._audioUnlocked = true;
        try {
            localStorage.setItem('cn_partner_bell', '1');
            localStorage.setItem('cn_partner_bell_unlocked', '1');
        } catch (_) {}
        try {
            const Ctx = window.AudioContext || window.webkitAudioContext;
            if (Ctx) {
                if (!this._audioCtx) this._audioCtx = new Ctx();
                if (this._audioCtx.state === 'suspended' && typeof this._audioCtx.resume === 'function') {
                    this._audioCtx.resume();
                }
                const ctx = this._audioCtx;
                // Unlock silent buffer first for iOS 15 WebKit
                const buf = ctx.createBuffer(1, 1, 22050);
                const src = ctx.createBufferSource();
                src.buffer = buf;
                src.connect(ctx.destination);
                if (src.start) src.start(0);

                const o = ctx.createOscillator();
                const g = ctx.createGain();
                o.type = 'sine';
                o.frequency.setValueAtTime(880, ctx.currentTime);
                o.frequency.exponentialRampToValueAtTime(1174.66, ctx.currentTime + 0.14);
                g.gain.setValueAtTime(0.12, ctx.currentTime);
                g.gain.exponentialRampToValueAtTime(0.001, ctx.currentTime + 0.36);
                o.connect(g);
                g.connect(ctx.destination);
                o.start(0);
                o.stop(ctx.currentTime + 0.37);
            }
        } catch (_) {}
        try { if (navigator.vibrate) navigator.vibrate([120, 60, 120]); } catch (_) {}
    },

    _playLeadChime() {
        if (!this._bellEnabled) return;
        try {
            const Ctx = window.AudioContext || window.webkitAudioContext;
            if (!Ctx) return;
            if (!this._audioCtx) this._audioCtx = new Ctx();
            if (this._audioCtx.state === 'suspended') {
                this._audioCtx.resume().catch(() => {});
            }
            const ctx = this._audioCtx;
            const o = ctx.createOscillator();
            const g = ctx.createGain();
            o.type = 'sine';
            o.frequency.setValueAtTime(880, ctx.currentTime);
            o.frequency.exponentialRampToValueAtTime(1174.66, ctx.currentTime + 0.14);
            g.gain.setValueAtTime(0.10, ctx.currentTime);
            g.gain.exponentialRampToValueAtTime(0.001, ctx.currentTime + 0.36);
            o.connect(g);
            g.connect(ctx.destination);
            o.start(0);
            o.stop(ctx.currentTime + 0.37);
        } catch (_) {}
    },

    _urlB64ToUint8Array(b64) {
        const pad = '='.repeat((4 - (b64.length % 4)) % 4);
        const base64 = (b64 + pad).replace(/-/g, '+').replace(/_/g, '/');
        const raw = atob(base64);
        const out = new Uint8Array(raw.length);
        for (let i = 0; i < raw.length; i++) out[i] = raw.charCodeAt(i);
        return out;
    },

    async _ensurePushSubscription() {
        try {
            if (!('serviceWorker' in navigator) || !('PushManager' in window)) return false;
            if (!('Notification' in window) || Notification.permission !== 'granted') return false;
            const reg = await navigator.serviceWorker.register('/assets/js/sw-partner.js?v=1', { scope: '/assets/js/' });
            await new Promise((resolve) => {
                if (reg.active) return resolve();
                const sw = reg.installing || reg.waiting;
                if (!sw) return resolve();
                sw.addEventListener('statechange', () => { if (sw.state === 'activated') resolve(); });
                setTimeout(resolve, 8000);
            });
            let sub = await reg.pushManager.getSubscription();
            if (!sub) {
                const kr = await fetch('/api/partner/push/vapid', { credentials: 'same-origin' });
                const kj = await kr.json();
                if (!kj || !kj.vapidPublicKey) return false;
                sub = await reg.pushManager.subscribe({
                    userVisibleOnly: true,
                    applicationServerKey: this._urlB64ToUint8Array(kj.vapidPublicKey)
                });
            }
            const j = sub.toJSON();
            if (!j || !j.keys) return false;
            const r = await fetch('/api/partner/portal?action=push_subscribe', {
                method: 'POST',
                credentials: 'same-origin',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({
                    endpoint: sub.endpoint,
                    p256dh: j.keys.p256dh,
                    auth: j.keys.auth,
                    device_label: String(navigator.userAgent || '').slice(0, 80)
                })
            });
            const d = await r.json().catch(() => ({}));
            if (d && d.success) {
                this._pushEndpoint = sub.endpoint;
                this._pushActive = true;
                return true;
            }
        } catch (_) {}
        return false;
    },

    enableAlerts() {
        // Must unlock audio synchronously inside user gesture for iOS 15 (iPhone 7 Plus)
        this._unlockAndPlayChimeSync();
        this.syncBellUi();

        if ('Notification' in window && typeof Notification.requestPermission === 'function') {
            try {
                const req = Notification.requestPermission();
                if (req && typeof req.then === 'function') {
                    req.then((perm) => {
                        if (perm === 'granted') {
                            try {
                                new Notification('CyberNexus Partner', {
                                    body: 'Đã bật chuông & thông báo khách hàng CS thành công!',
                                    icon: 'assets/images/favicon-partner.png?v=20261216m'
                                });
                            } catch (_) {}
                        }
                        if (perm === 'granted') {
                            this._ensurePushSubscription().then(() => this.syncBellUi());
                        }
                        this.syncBellUi();
                    }).catch(() => this.syncBellUi());
                }
            } catch (_) {}
        }
    },

    testAlertSound() {
        this._unlockAndPlayChimeSync();
        if (this._pushEndpoint) {
            fetch('/api/partner/push/test', {
                method: 'POST',
                credentials: 'same-origin',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ endpoint: this._pushEndpoint })
            }).catch(() => {});
        }
        if ('Notification' in window && Notification.permission === 'granted') {
            try {
                new Notification('Thử thông báo CyberNexus Partner', {
                    body: 'Chuông & thông báo trên thiết bị đang hoạt động bình thường.',
                    icon: 'assets/images/favicon-partner.png?v=20261216m'
                });
            } catch (_) {}
        }
        this.syncBellUi();
    },

    syncBellUi() {
        const hasNotifApi = ('Notification' in window);
        const perm = hasNotifApi ? Notification.permission : 'unsupported';
        const isGranted = perm === 'granted';
        const isIos = /iPad|iPhone|iPod/.test(navigator.userAgent || '');
        const isStandalone = (window.navigator && window.navigator.standalone === true) || (window.matchMedia && window.matchMedia('(display-mode: standalone)').matches);

        const hdrBtn = document.getElementById('btn-partner-bell');
        const hdrLbl = document.getElementById('hdr-bell-label');
        if (hdrBtn) {
            if (isGranted || this._audioUnlocked) {
                hdrBtn.className = 'cn-mob-hdr-btn px-3 py-2 rounded-xl bg-emerald-500/20 hover:bg-emerald-500/30 text-emerald-300 border border-emerald-500/40 text-xs font-bold flex items-center gap-1.5 cursor-pointer whitespace-nowrap';
                if (hdrLbl) hdrLbl.textContent = 'Chuông bật';
            } else {
                hdrBtn.className = 'cn-mob-hdr-btn px-3 py-2 rounded-xl bg-amber-500/15 hover:bg-amber-500/25 text-amber-300 border border-amber-500/30 text-xs font-bold flex items-center gap-1.5 cursor-pointer whitespace-nowrap';
                if (hdrLbl) hdrLbl.textContent = 'Bật chuông';
            }
        }

        const stEl = document.getElementById('partner-bell-status');
        const hintEl = document.getElementById('partner-bell-hint');
        const btnEn = document.getElementById('btn-card-bell-enable');
        const btnTest = document.getElementById('btn-card-bell-test');
        if (stEl && hintEl) {
            if (isGranted) {
                stEl.className = 'font-bold text-emerald-300';
                stEl.textContent = '✅ Đã bật chuông & thông báo trên thiết bị này';
                hintEl.textContent = 'Khi Trưởng CS chuyển khách mới, điện thoại sẽ phát chuông và hiện thông báo.';
                if (btnEn) btnEn.classList.add('hidden');
                if (btnTest) btnTest.classList.remove('hidden');
            } else if (!hasNotifApi && this._audioUnlocked) {
                stEl.className = 'font-bold text-emerald-300';
                stEl.textContent = '✅ Đã bật chuông & cảnh báo trong app';
                hintEl.textContent = 'Thiết bị (iOS 15 trở xuống) không hỗ trợ Web Push nền, app sẽ phát chuông & hiện banner khi đang mở (lưu ý tắt gạt Im lặng bên hông máy).';
                if (btnEn) btnEn.classList.add('hidden');
                if (btnTest) btnTest.classList.remove('hidden');
            } else if (!hasNotifApi) {
                stEl.className = 'font-bold text-amber-300';
                stEl.textContent = '🔔 Chạm để bật chuông & cảnh báo trên iPhone';
                hintEl.textContent = 'iOS 15 trở xuống không hỗ trợ thông báo đẩy hệ thống; bấm nút bên cạnh để bật chuông kêu + banner khi mở app.';
                if (btnEn) btnEn.classList.remove('hidden');
                if (btnTest) btnTest.classList.add('hidden');
            } else if (isIos && !isStandalone) {
                stEl.className = 'font-bold text-amber-300';
                stEl.textContent = '📲 Trên iPhone: Thêm ra Màn hình chính để nhận thông báo';
                hintEl.textContent = 'Bấm nút Chia sẻ (⎋) ở dưới Safari → chọn "Thêm vào MH chính", mở lại app rồi bấm Bật chuông.';
                if (btnEn) btnEn.classList.remove('hidden');
                if (btnTest) btnTest.classList.remove('hidden');
            } else if (perm === 'denied') {
                stEl.className = 'font-bold text-rose-300';
                stEl.textContent = '🔕 Trình duyệt đang chặn quyền Thông báo';
                hintEl.textContent = 'Vui lòng mở Cài đặt trang web (biểu tượng AA/ổ khóa) → bật Thông báo cho partner.cybernexus.cloud.';
                if (btnEn) btnEn.classList.remove('hidden');
                if (btnTest) btnTest.classList.remove('hidden');
            } else {
                stEl.className = 'font-bold text-amber-300';
                stEl.textContent = '🔔 Chuông & Thông báo chưa được kích hoạt trên thiết bị này';
                hintEl.textContent = 'Chạm nút bên cạnh để mở khóa âm thanh và cấp quyền thông báo.';
                if (btnEn) btnEn.classList.remove('hidden');
                if (btnTest) btnTest.classList.add('hidden');
            }
        }
    },

    async loadLeads(silent = false) {
        try {
            const r = await fetch('/api/cs/leads', { credentials: 'same-origin' });
            const d = await r.json();
            if (!d.success) return;
            const list = d.data || [];
            if (this._leadsLoadedOnce) {
                const fresh = list.filter(x => !this._knownLeadIds.has(x.id) && (x.status === 'assigned' || x.status === 'new'));
                if (fresh.length > 0) {
                    this._playLeadChime();
                    const banner = document.getElementById('partner-inapp-alert');
                    const bannerBody = document.getElementById('partner-inapp-alert-body');
                    if (banner && bannerBody) {
                        bannerBody.textContent = `${fresh[0].customer_name || 'Khách mới'} (${fresh[0].phone || 'Chưa có SĐT'})`;
                        banner.classList.remove('hidden');
                    }
                    if ('Notification' in window && Notification.permission === 'granted') {
                        try {
                            new Notification('Khách hàng CS mới được chuyển', {
                                body: `${fresh[0].customer_name} (${fresh[0].phone || 'Chưa có SĐT'})`,
                                icon: 'assets/images/favicon-partner.png?v=20261216m'
                            });
                        } catch (_) {}
                    }
                }
            }
            this._leadsLoadedOnce = true;
            this._knownLeadIds = new Set(list.map(x => x.id));
            this.leads = list.filter(x => x.status !== 'rejected');
            const unread = this.leads.filter(x => x.status === 'assigned' || x.status === 'new').length;
            const b1 = document.getElementById('p-leads-badge');
            const b2 = document.getElementById('pmnav-leads-badge');
            [b1, b2].forEach(b => {
                if (!b) return;
                b.textContent = String(unread);
                b.classList.toggle('hidden', unread === 0);
            });
            if (!silent || !document.getElementById('ptab-leads')?.classList.contains('hidden')) {
                this.renderLeads();
            }
        } catch (_) {}
    },

    renderLeads() {
        const box = document.getElementById('p-leads-cards');
        if (!box) return;
        if (!this.leads.length) {
            box.innerHTML = '<div class="col-span-full py-10 text-center text-xs text-slate-400">Chưa có khách hàng nào được Trưởng CS chuyển cho bạn.</div>';
            return;
        }
        const statusMap = {
            new: { label: 'Mới', cls: 'bg-sky-500/20 text-sky-300 border-sky-400/30' },
            assigned: { label: 'Chờ tiếp nhận', cls: 'bg-amber-500/20 text-amber-300 border-amber-400/30' },
            contacting: { label: 'Đang tư vấn', cls: 'bg-indigo-500/20 text-indigo-300 border-indigo-400/30' },
            done: { label: 'Đã chốt / Hoàn tất', cls: 'bg-emerald-500/20 text-emerald-300 border-emerald-400/30' }
        };
        const esc = s => String(s || '').replace(/[&<>"']/g, c => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
        box.innerHTML = this.leads.map(l => {
            const st = statusMap[l.status] || statusMap.assigned;
            const prio = l.priority === 'urgent'
                ? '<span class="px-2 py-0.5 rounded-full bg-rose-500/20 text-rose-300 border border-rose-400/40 text-[10px] font-black">GẤP</span>'
                : (l.priority === 'high' ? '<span class="px-2 py-0.5 rounded-full bg-amber-500/20 text-amber-300 text-[10px] font-bold">Ưu tiên</span>' : '');
            const telClean = String(l.phone || '').replace(/\D/g, '');
            const telHref = telClean ? `tel:${esc(telClean)}` : '#';
            const isPending = (l.status === 'assigned' || l.status === 'new');
            const isAccepted = !isPending && l.status !== 'rejected';
            return `
                <div class="rounded-2xl p-4 bg-slate-900/75 border border-white/10 flex flex-col justify-between gap-3">
                    <div class="space-y-2">
                        <div class="flex items-start justify-between gap-2">
                            <div>
                                <div class="font-bold text-white text-sm">${esc(l.customer_name || 'Khách hàng')}</div>
                                <div class="text-[11px] text-slate-400">${esc(l.store_name || 'Chưa rõ tên quán')} &bull; ${esc(l.lead_code || '')}</div>
                            </div>
                            <div class="flex items-center gap-1 shrink-0">
                                ${prio}
                                <span class="px-2 py-0.5 rounded-full border text-[10px] font-bold ${st.cls}">${st.label}</span>
                                ${isPending ? `<button type="button" onclick="PartnerPortal.rejectLead(${l.id})" title="Từ chối / Đóng thông báo" class="w-5 h-5 rounded-full bg-rose-500/20 hover:bg-rose-500/35 text-rose-300 border border-rose-400/40 text-[10px] font-black flex items-center justify-center cursor-pointer">&times;</button>` : ''}
                            </div>
                        </div>
                        <div class="text-xs text-slate-300 bg-slate-950/60 rounded-xl p-2.5 border border-white/5 space-y-1">
                            <div class="flex items-center justify-between gap-2">
                                <div><i class="fas fa-phone text-teal-400 mr-1.5"></i><span class="font-mono font-bold text-white">${esc(l.phone || '—')}</span></div>
                                ${isAccepted && telClean ? `<a href="https://zalo.me/${esc(telClean)}" target="_blank" rel="noopener" class="px-2.5 py-1 rounded-lg bg-sky-500/20 hover:bg-sky-500/35 text-sky-300 border border-sky-400/40 text-[11px] font-bold inline-flex items-center gap-1 shrink-0"><i class="fas fa-comment-dots"></i> Zalo</a>` : ''}
                            </div>
                            ${l.message ? `<div class="text-[11px] text-slate-300">${esc(l.message)}</div>` : ''}
                            ${l.assign_note ? `<div class="text-[11px] text-sky-300"><i class="fas fa-comment-dots mr-1"></i>Trưởng CS: ${esc(l.assign_note)}</div>` : ''}
                        </div>
                    </div>
                    <div class="flex flex-wrap items-center gap-1.5 pt-1">
                        ${telClean ? `<a href="${telHref}" class="px-3 py-1.5 rounded-xl bg-emerald-500 text-slate-950 text-[11px] font-black inline-flex items-center gap-1"><i class="fas fa-phone-volume"></i> Gọi Ngay</a>` : ''}
                        ${isPending ? `<button type="button" onclick="PartnerPortal.updateLeadStatus(${l.id}, 'contacting')" class="px-3 py-1.5 rounded-xl bg-sky-500/20 text-sky-300 border border-sky-400/40 text-[11px] font-bold cursor-pointer">Tiếp Nhận</button>` : ''}
                        ${l.status !== 'done' ? `<button type="button" onclick="PartnerPortal.updateLeadStatus(${l.id}, 'done')" class="px-3 py-1.5 rounded-xl bg-teal-500/20 text-teal-300 border border-teal-400/40 text-[11px] font-bold cursor-pointer">Hoàn Tất</button>` : ''}
                    </div>
                </div>`;
        }).join('');
        listEl.innerHTML = tiersHtml || '<div class="col-span-full py-8 text-center text-slate-400 text-xs">Không có module nào trong gói này.</div>';
    },

    async rejectLead(leadId) {
        if (!confirm('Từ chối tiếp nhận khách hàng này và đóng thông báo?')) return;
        await this.updateLeadStatus(leadId, 'rejected');
    },

    async updateLeadStatus(leadId, status) {
        try {
            const r = await fetch('/api/cs/update_lead_status', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                credentials: 'same-origin',
                body: JSON.stringify({ lead_id: leadId, status })
            });
            const d = await r.json();
            if (!d.success) { alert(d.message || 'Không thể cập nhật trạng thái'); return; }
            await this.loadLeads(false);
        } catch (e) {
            alert('Lỗi kết nối: ' + e.message);
        }
    },

    showToast(msg) {
        let el = document.getElementById('p-dl-toast');
        if (!el) {
            el = document.createElement('div');
            el.id = 'p-dl-toast';
            el.style.cssText = 'position:fixed;bottom:76px;right:16px;z-index:9999;background:#0f172a;color:#a7f3d0;border:1px solid rgba(16,185,129,0.45);padding:10px 14px;border-radius:12px;font-size:12px;font-weight:700;box-shadow:0 10px 30px rgba(0,0,0,0.45);max-width:92vw;';
            document.body.appendChild(el);
        }
        el.textContent = msg;
        el.style.display = 'block';
        clearTimeout(this._toastTimer);
        this._toastTimer = setTimeout(() => { el.style.display = 'none'; }, 12000);
    },

    _showReadyDownloadBanner(file, blob, fileName, zipPwd) {
        this._pendingDownload = { file, blob, fileName };
        let bar = document.getElementById('p-dl-ready-bar');
        if (!bar) {
            bar = document.createElement('div');
            bar.id = 'p-dl-ready-bar';
            document.body.appendChild(bar);
        }
        const isLight = document.documentElement.getAttribute('data-theme') === 'light';
        bar.style.cssText = isLight
            ? 'position:fixed;left:12px;right:12px;bottom:calc(74px + env(safe-area-inset-bottom,0px));z-index:10000;background:#ffffff;color:#0f172a;border:1px solid rgba(15,23,42,0.14);border-radius:16px;padding:12px 14px;box-shadow:0 12px 32px rgba(15,23,42,0.16);display:flex;align-items:center;justify-content:space-between;gap:10px;max-width:520px;margin:0 auto;'
            : 'position:fixed;left:12px;right:12px;bottom:calc(74px + env(safe-area-inset-bottom,0px));z-index:10000;background:#151d28;color:#f8fafc;border:1px solid rgba(45,212,191,0.45);border-radius:16px;padding:12px 14px;box-shadow:0 12px 32px rgba(0,0,0,0.55);display:flex;align-items:center;justify-content:space-between;gap:10px;max-width:520px;margin:0 auto;';
        const sizeMb = (blob.size / (1024 * 1024)).toFixed(1);
        const pwdHtml = zipPwd ? `<div style="font-size:11px;opacity:.85;margin-top:2px;">🔐 MK giải nén: <b>${zipPwd}</b> (đã copy)</div>` : '';
        bar.innerHTML = `
            <div style="min-width:0;flex:1;">
                <div style="font-size:12.5px;font-weight:700;white-space:nowrap;overflow:hidden;text-overflow:ellipsis;">✅ Đã tải: ${fileName} (${sizeMb} MB)</div>
                ${pwdHtml}
            </div>
            <div style="display:flex;align-items:center;gap:6px;flex-shrink:0;">
                <button type="button" onclick="PartnerPortal.sharePendingDownload()" style="border:0;border-radius:10px;padding:8px 12px;background:#0d9488;color:#fff;font-size:12px;font-weight:700;cursor:pointer;">Chia sẻ / Lưu</button>
                <button type="button" onclick="PartnerPortal.dismissReadyDownload()" aria-label="Đóng" style="border:0;border-radius:10px;padding:8px 10px;background:${isLight ? '#e2e8f0' : '#273244'};color:${isLight ? '#0f172a' : '#e2e8f0'};font-size:12px;font-weight:700;cursor:pointer;">✕</button>
            </div>`;
    },

    dismissReadyDownload() {
        const bar = document.getElementById('p-dl-ready-bar');
        if (bar) bar.remove();
        this._pendingDownload = null;
    },

    async sharePendingDownload() {
        const p = this._pendingDownload;
        if (!p) return;
        try {
            if (navigator.canShare && navigator.canShare({ files: [p.file] })) {
                await navigator.share({ files: [p.file], title: p.fileName });
                this.dismissReadyDownload();
                return;
            }
        } catch (err) {
            if (err && err.name === 'AbortError') return;
        }
        const objUrl = URL.createObjectURL(p.blob);
        const a = document.createElement('a');
        a.href = objUrl;
        a.download = p.fileName;
        a.style.display = 'none';
        document.body.appendChild(a);
        a.click();
        setTimeout(() => { a.remove(); URL.revokeObjectURL(objUrl); }, 60000);
        this.dismissReadyDownload();
    },

    async downloadFile(url, btn) {
        const origHtml = btn ? btn.innerHTML : '';
        if (btn) { btn.style.pointerEvents = 'none'; btn.innerHTML = '<i class="fas fa-spinner fa-spin mr-1"></i>Đang kiểm tra...'; }
        try {
            const sep = url.includes('?') ? '&' : '?';
            const r = await fetch(url + sep + 'check=1', { credentials: 'same-origin' });
            const d = await r.json().catch(() => ({}));
            if (!r.ok || !d.success) {
                alert(d.message || 'Không tìm thấy tệp trên máy chủ!');
                return;
            }
            if (d.zip_password) {
                try { navigator.clipboard && navigator.clipboard.writeText(d.zip_password); } catch (_) {}
                this.showToast(`🔐 Mật khẩu giải nén bộ cài: ${d.zip_password} (đã copy)`);
            }
            const fileName = String(d.filename || 'CyberNexus_Package.zip').replace(/[/\\:*?"<>|]/g, '_');
            if (btn) btn.innerHTML = '<i class="fas fa-spinner fa-spin mr-1"></i>Đang tải...';

            const dlRes = await fetch(url, { credentials: 'same-origin' });
            if (!dlRes.ok) {
                const errJson = await dlRes.json().catch(() => ({}));
                alert(errJson.message || `Không thể tải tệp (HTTP ${dlRes.status})`);
                return;
            }

            let blob;
            const total = Number(dlRes.headers.get('Content-Length') || 0);
            if (dlRes.body && dlRes.body.getReader) {
                const reader = dlRes.body.getReader();
                const chunks = [];
                let received = 0;
                while (true) {
                    const { done, value } = await reader.read();
                    if (done) break;
                    chunks.push(value);
                    received += value.byteLength;
                    if (btn && total > 0) {
                        const pct = Math.min(99, Math.round((received / total) * 100));
                        btn.innerHTML = `<i class="fas fa-spinner fa-spin mr-1"></i>${pct}%`;
                    }
                }
                blob = new Blob(chunks, { type: dlRes.headers.get('Content-Type') || 'application/zip' });
            } else {
                blob = await dlRes.blob();
            }

            const file = new File([blob], fileName, { type: blob.type || 'application/zip' });
            const canShareFile = !!(navigator.canShare && navigator.canShare({ files: [file] }));
            if (canShareFile) {
                try {
                    await navigator.share({ files: [file], title: fileName });
                    return;
                } catch (shareErr) {
                    if (shareErr && shareErr.name === 'AbortError') return;
                    // On iOS PWA, user gesture expires after async fetch: show 1-tap native Share button inside app
                    this._showReadyDownloadBanner(file, blob, fileName, d.zip_password || '');
                    return;
                }
            }

            const objUrl = URL.createObjectURL(blob);
            const a = document.createElement('a');
            a.href = objUrl;
            a.download = fileName;
            a.style.display = 'none';
            document.body.appendChild(a);
            a.click();
            setTimeout(() => { a.remove(); URL.revokeObjectURL(objUrl); }, 60000);
        } catch (e) {
            alert('Lỗi kết nối: ' + e.message);
        } finally {
            if (btn) { btn.style.pointerEvents = ''; btn.innerHTML = origHtml; }
        }
    },

    renderStores() {
        const tbody = document.getElementById('p-stores-tbody');
        const mobileBox = document.getElementById('p-stores-mobile');
        const q = (document.getElementById('p-store-search')?.value || '').toLowerCase().trim();
        const rows = this.tenants.filter(t =>
            !q || (t.store_name || '').toLowerCase().includes(q) || (t.tenant_code || '').toLowerCase().includes(q) || (t.phone || '').includes(q)
        );
        if (!rows.length) {
            tbody.innerHTML = '<tr><td colspan="6" class="text-center py-8 text-slate-400">Chưa có cửa hàng nào. Bấm "Tạo Quán & Cấp Key" để bắt đầu.</td></tr>';
            if (mobileBox) mobileBox.innerHTML = '<div class="text-center py-8 text-xs text-slate-400">Chưa có cửa hàng nào. Bấm "Tạo Quán &amp; Cấp Key" để bắt đầu.</div>';
            return;
        }
        if (mobileBox) {
            // Sync 2-card mobile summary strip from live KPI values
            const mw = document.getElementById('kpi-mob-wallet');
            const ms = document.getElementById('kpi-mob-spent');
            const mc = document.getElementById('kpi-mob-stores');
            const md = document.getElementById('kpi-mob-disc');
            if (mw) mw.textContent = (document.getElementById('kpi-wallet')?.textContent || '0 đ').replace(/\s+đ$/i, 'đ');
            if (ms) ms.textContent = 'Đã chi: ' + (document.getElementById('kpi-spent')?.textContent || '0 đ').replace(/\s+đ$/i, 'đ');
            if (mc) mc.textContent = document.getElementById('kpi-stores')?.textContent || String(this.tenants.length || 0);
            if (md) {
                const dp = this.profile?.discount_percent;
                md.textContent = (dp !== undefined && dp !== null) ? `Chiết khấu: -${dp}%` : (document.getElementById('kpi-tier')?.textContent || '');
            }
            mobileBox.innerHTML = `<div class="pt-ios-list">${rows.map(t => {
                const shortPlan = String(t.plan_name || '').replace(/Gói\s+/i, '').replace(/Trải Nghiệm\s*\(.*?\)/i, 'Trial').replace(/Khởi Nghiệp\s*\((.*?)\)/i, '$1').replace(/Nâng Cao \d\s*\((.*?)\)/i, '$1').replace(/Cao Cấp\s*\((.*?)\)/i, '$1').trim() || t.plan_name || '';
                const badge = t.is_tunnel_online
                    ? '<span class="pt-ios-badge online">Online ›</span>'
                    : (t.machine_id ? '<span class="pt-ios-badge offline">Offline ›</span>' : '<span class="pt-ios-badge pending">Chưa gắn ›</span>');
                return `
                    <button type="button" onclick="PartnerPortal.openStoreSheet(${t.id})" class="pt-ios-row">
                        <div class="min-w-0 flex-1 text-left">
                            <div class="pt-ios-row-title truncate">${t.tenant_code} · ${t.store_name}</div>
                            <div class="pt-ios-row-sub truncate">${t.owner_name || '—'} · ${shortPlan} · ${t.active_module_count || 0}/18 module</div>
                        </div>
                        ${badge}
                    </button>`;
            }).join('')}</div>`;
        }
        tbody.innerHTML = rows.map(t => {
            const hasPkg = !!t.package_download_url;
            const hasLegal = !!t.has_legal_package || !!t.legal_package_url;
            const onlineBadge = t.is_tunnel_online
                ? '<span class="px-2 py-0.5 rounded-full bg-emerald-500/15 text-emerald-300 text-[10px] font-bold">Online</span>'
                : '<span class="px-2 py-0.5 rounded-full bg-slate-700/60 text-slate-400 text-[10px]">Offline</span>';
            const legalBtn = hasLegal
                ? `<button type="button" onclick="PartnerPortal.downloadFile('/api/reseller/download_legal?tenant_id=${t.id}', this)" class="px-2 py-1 rounded-lg bg-indigo-500/20 text-indigo-200 border border-indigo-400/40 text-[11px] font-bold whitespace-nowrap cursor-pointer" title="Tải Hồ Sơ Pháp Lý"><i class="fas fa-file-contract mr-1"></i>Hồ Sơ</button>`
                : `<span class="px-2 py-1 rounded-lg bg-slate-800/70 text-slate-400 text-[10px] whitespace-nowrap">Chưa có HS</span>`;
            const dlBtn = hasPkg
                ? `<button type="button" onclick="PartnerPortal.downloadFile('/api/reseller/download_package?tenant_id=${t.id}', this)" class="px-2 py-1 rounded-lg bg-emerald-500/20 text-emerald-300 border border-emerald-500/40 text-[11px] font-bold whitespace-nowrap cursor-pointer" title="Tải Bộ Cài Đặt POS"><i class="fas fa-box-open mr-1"></i>Bộ Cài</button>`
                : `<span class="px-2 py-1 rounded-lg bg-amber-500/15 text-amber-300 text-[10px] whitespace-nowrap">Chờ Đóng Gói</span>`;
            return `
                <tr class="hover:bg-white/5">
                    <td class="py-3 px-2.5 font-mono font-bold text-teal-300 whitespace-nowrap">${t.tenant_code}</td>
                    <td class="py-3 px-2.5">
                        <div class="font-bold text-white whitespace-nowrap">${t.store_name}</div>
                        <div class="text-[11px] text-slate-400 whitespace-nowrap">${t.owner_name || ''}${t.phone ? ' &bull; ' + t.phone : ''}</div>
                    </td>
                    <td class="py-3 px-2.5">
                        <div class="font-semibold text-sky-300 whitespace-nowrap">${t.plan_name || ''}</div>
                        <div class="text-[10.5px] text-slate-400 whitespace-nowrap">${t.active_module_count || 0} modules &bull; <span class="font-mono text-slate-300 select-all">${t.license_key || ''}</span></div>
                    </td>
                    <td class="py-3 px-2.5 font-mono whitespace-nowrap">${t.expire_date || ''}</td>
                    <td class="py-3 px-2.5 whitespace-nowrap">${onlineBadge}</td>
                    <td class="py-3 px-2.5 text-right whitespace-nowrap">
                        <div class="inline-flex items-center justify-end gap-1 whitespace-nowrap">
                            ${legalBtn}
                            ${dlBtn}
                            <button type="button" onclick="PartnerPortal.openModulesModal(${t.id})" class="px-2 py-1 rounded-lg bg-sky-500/15 text-sky-300 border border-sky-500/30 text-[11px] font-bold cursor-pointer whitespace-nowrap">Mở Module</button>
                            <button type="button" onclick="PartnerPortal.openRenewModal(${t.id})" class="px-2 py-1 rounded-lg bg-amber-500/15 text-amber-300 border border-amber-500/30 text-[11px] font-bold cursor-pointer whitespace-nowrap">Gia Hạn</button>
                            <button type="button" onclick="PartnerPortal.reissueKey(${t.id}, '${t.tenant_code}')" class="px-2 py-1 rounded-lg bg-purple-500/15 text-purple-300 border border-purple-500/30 text-[11px] font-bold cursor-pointer whitespace-nowrap">Tái Cấp Key</button>
                            <button type="button" onclick="PartnerPortal.resetHw(${t.id}, '${t.tenant_code}')" class="px-2 py-1 rounded-lg bg-slate-800 text-slate-200 border border-white/10 text-[11px] cursor-pointer whitespace-nowrap" title="Mở khóa máy"><i class="fas fa-microchip"></i></button>
                            <button type="button" onclick="PartnerPortal.resetPin(${t.id}, '${t.tenant_code}')" class="px-2 py-1 rounded-lg bg-slate-800 text-slate-200 border border-white/10 text-[11px] cursor-pointer whitespace-nowrap" title="Reset PIN 6 số"><i class="fas fa-shield-alt"></i></button>
                        </div>
                    </td>
                </tr>
            `;
        }).join('');
        listEl.innerHTML = tiersHtml || '<div class="col-span-full py-8 text-center text-slate-400 text-xs">Không có module nào trong gói này.</div>';
    },

    renderWalletLogs() {
        const tbody = document.getElementById('p-wallet-tbody');
        const mob = document.getElementById('p-wallet-mobile');
        const typeLabelMap = {
            deposit: 'Nạp Tiền Ví',
            issue_key: 'Cấp Bản Quyền',
            renew_key: 'Gia Hạn',
            unlock_module: 'Mở Module',
            refund: 'Hoàn Tiền'
        };
        if (!this.walletLogs.length) {
            if (tbody) tbody.innerHTML = '<tr><td colspan="5" class="text-center py-8 text-slate-400">Chưa có giao dịch ví nào.</td></tr>';
            if (mob) mob.innerHTML = '<div class="text-center py-6 text-xs text-slate-400">Chưa có giao dịch ví nào.</div>';
            return;
        }
        if (tbody) {
            tbody.innerHTML = this.walletLogs.map(l => {
                const isCredit = l.trans_type === 'deposit' || l.trans_type === 'refund';
                const lbl = typeLabelMap[l.trans_type] || l.trans_type || '';
                return `
                    <tr class="hover:bg-white/5">
                        <td class="py-2.5 px-3 font-mono text-[11px] text-slate-400">${l.created_at || ''}</td>
                        <td class="py-2.5 px-3 font-bold ${isCredit ? 'text-emerald-400' : 'text-amber-300'}">${lbl}</td>
                        <td class="py-2.5 px-3 font-mono font-bold ${isCredit ? 'text-emerald-400' : 'text-rose-300'}">${isCredit ? '+' : '-'}${Number(l.amount || 0).toLocaleString('vi-VN')} đ</td>
                        <td class="py-2.5 px-3 font-mono text-[11px]">${Number(l.balance_before || 0).toLocaleString('vi-VN')} &rarr; ${Number(l.balance_after || 0).toLocaleString('vi-VN')} đ</td>
                        <td class="py-2.5 px-3 text-slate-300">${l.note || ''}</td>
                    </tr>
                `;
            }).join('');
        }
        if (mob) {
            mob.innerHTML = this.walletLogs.map(l => {
                const isCredit = l.trans_type === 'deposit' || l.trans_type === 'refund';
                const lbl = typeLabelMap[l.trans_type] || l.trans_type || '';
                const amtStr = `${isCredit ? '+' : '-'}${Number(l.amount || 0).toLocaleString('vi-VN')} đ`;
                const bef = Number(l.balance_before || 0).toLocaleString('vi-VN');
                const aft = Number(l.balance_after || 0).toLocaleString('vi-VN');
                return `
                    <div class="rounded-2xl p-3.5 bg-slate-900/75 border border-white/10 space-y-1.5">
                        <div class="flex items-center justify-between gap-2">
                            <span class="px-2 py-0.5 rounded-full text-[10px] font-bold ${isCredit ? 'bg-emerald-500/20 text-emerald-300 border border-emerald-400/30' : 'bg-violet-500/20 text-violet-300 border border-violet-400/30'}">${lbl}</span>
                            <span class="font-mono font-black text-sm ${isCredit ? 'text-emerald-400' : 'text-rose-300'}">${amtStr}</span>
                        </div>
                        <div class="flex items-center justify-between text-[11px] text-slate-400 font-mono">
                            <span>${l.created_at || ''}</span>
                            <span>${bef} &rarr; <b class="text-slate-200">${aft} đ</b></span>
                        </div>
                        ${l.note ? `<div class="text-xs text-slate-300 leading-snug pt-0.5">${l.note}</div>` : ''}
                    </div>
                `;
            }).join('');
        }
        listEl.innerHTML = tiersHtml || '<div class="col-span-full py-8 text-center text-slate-400 text-xs">Không có module nào trong gói này.</div>';
    },

    openModal(id) { document.getElementById(id).classList.add('open'); },
    closeModal(id) { document.getElementById(id).classList.remove('open'); },

    openIssueModal() {
        const sel = document.getElementById('pi-plan');
        sel.innerHTML = this.plans.map(p => `<option value="${p.id}" data-code="${p.plan_code || ''}">${p.name} (${Number(p.price_year || 0).toLocaleString('vi-VN')}đ/năm)</option>`).join('');
        document.getElementById('pi-result').classList.add('hidden');
        this.updateIssueCalc();
        this.openModal('modal-p-issue');
    },

    updateIssueCalc() {
        const pid = document.getElementById('pi-plan').value;
        const periodEl = document.getElementById('pi-period');
        const p = this.plans.find(x => String(x.id) === String(pid)) || this.plans[0];
        const isTrial = !!(p && (String(p.plan_code || '').toLowerCase().includes('trial') || (Number(p.price_month || 0) === 0 && Number(p.price_year || 0) === 0)));
        if (periodEl) {
            const opt14d = periodEl.querySelector('option[value="14d"]');
            Array.from(periodEl.options).forEach(o => {
                if (o.value === '14d') {
                    o.hidden = !isTrial;
                    o.disabled = !isTrial;
                } else {
                    o.hidden = isTrial;
                    o.disabled = isTrial;
                }
            });
            if (isTrial) {
                if (opt14d) opt14d.hidden = false;
                periodEl.value = '14d';
                periodEl.disabled = true;
            } else {
                periodEl.disabled = false;
                if (periodEl.value === '14d' || !periodEl.value) periodEl.value = '1y';
            }
        }
        const period = periodEl ? periodEl.value : '1y';
        const pMonth = p ? Number(p.price_month || 399000) : 399000;
        const pYear = p ? Number(p.price_year || 3990000) : 3990000;
        let msrp = pYear;
        if (isTrial || period === '14d') msrp = 0;
        else if (period === '1m') msrp = pMonth;
        else if (period === '3m') msrp = pMonth * 3;
        else if (period === '6m') msrp = pMonth * 6;
        const discPct = Number(this.profile?.discount_percent || 0);
        const disc = msrp * discPct / 100;
        document.getElementById('pi-msrp').textContent = `${msrp.toLocaleString('vi-VN')} đ`;
        const discLbl = document.getElementById('pi-disc-label');
        if (discLbl) discLbl.textContent = `Chiết khấu đại lý (${discPct}%):`;
        document.getElementById('pi-disc').textContent = `-${disc.toLocaleString('vi-VN')} đ`;
        document.getElementById('pi-final').textContent = `${(msrp - disc).toLocaleString('vi-VN')} đ`;
    },

    async submitIssue(e) {
        e.preventDefault();
        const payload = {
            store_name: document.getElementById('pi-store').value.trim(),
            owner_phone: document.getElementById('pi-phone').value.trim(),
            owner_name: document.getElementById('pi-owner').value.trim(),
            owner_email: document.getElementById('pi-email').value.trim(),
            store_address: document.getElementById('pi-addr').value.trim(),
            plan_id: Number(document.getElementById('pi-plan').value || 0),
            period: document.getElementById('pi-period').value
        };
        const r = await fetch('/api/partner/portal?action=issue_license', {
            method: 'POST', headers: { 'Content-Type': 'application/json' }, credentials: 'same-origin', body: JSON.stringify(payload)
        });
        const d = await r.json();
        if (d.success) {
            const box = document.getElementById('pi-result');
            box.innerHTML = `<div class="text-emerald-300 font-bold">Thành công! Mã quán: ${d.tenant_code}</div><div>Key: <span class="select-all text-white">${d.license_key}</span></div>`;
            box.classList.remove('hidden');
            await this.refreshAll();
        } else {
            alert(d.message || 'Lỗi cấp bản quyền!');
        }
    },

    _moduleTierDefs: [
        {
            id: 'basic',
            title: 'Cơ Bản',
            subtitle: 'Module nền tảng vận hành quán',
            icon: 'fa-store',
            headClass: 'bg-emerald-500/15 border-emerald-500/30 text-emerald-300',
            codes: ['pos_core', 'vietqr_payment', 'qr_customer_order', 'staff_shifts', 'advanced_reports', 'cloud_sync_backup']
        },
        {
            id: 'addon',
            title: 'Nâng Cao',
            subtitle: 'Module mở rộng tính phí (Add-on)',
            icon: 'fa-gem',
            headClass: 'bg-amber-500/15 border-amber-500/30 text-amber-300',
            codes: ['kitchen_kds', 'mod_payos_payment', 'mod_card_payment', 'qr_table_order', 'inventory_recipes', 'promo_voucher_engine', 'staff_kpi', 'finance_reports']
        },
        {
            id: 'ai',
            title: 'Cao Cấp',
            subtitle: 'Module AI & Hạ tầng thông minh',
            icon: 'fa-wand-magic-sparkles',
            headClass: 'bg-purple-500/15 border-purple-500/30 text-purple-300',
            codes: ['ai_invoice_ocr', 'advertising_promotions', 'mod_media_stream', 'mod_network_qos']
        }
    ],

    _getModuleTierId(m) {
        const code = String(m.code || '').trim();
        for (const t of this._moduleTierDefs) {
            if (t.codes.includes(code)) return t.id;
        }
        if (/^ai_|_ai$/i.test(code) || /\bAI\b/.test(String(m.name || ''))) return 'ai';
        if (m.addon) return 'addon';
        return 'basic';
    },

    openStoreSheet(tid) {
        const t = (this.tenants || []).find(x => Number(x.id) === Number(tid));
        if (!t) return;
        const sheet = document.getElementById('pt-store-action-sheet');
        const title = document.getElementById('pt-sas-title');
        const sub = document.getElementById('pt-sas-sub');
        const body = document.getElementById('pt-sas-body');
        if (!sheet || !body) return;
        const safeName = (t.store_name || '').replace(/'/g, "\\'");
        const safeCode = (t.tenant_code || '').replace(/'/g, "\\'");
        if (title) title.textContent = `${t.tenant_code} · ${t.store_name}`;
        if (sub) sub.textContent = `${t.owner_name || ''}${t.phone ? ' · ' + t.phone : ''} · HSD: ${t.expire_date || '—'}`;
        const closeSheet = "document.getElementById('pt-store-action-sheet').classList.remove('open');";
        const hasPkg = !!t.package_download_url;
        const hasLegal = !!t.has_legal_package || !!t.legal_package_url;
        body.innerHTML = [
            hasLegal ? `<button type="button" onclick="${closeSheet}PartnerPortal.downloadFile('/api/reseller/download_legal?tenant_id=${t.id}', this)" class="pt-msheet-row"><span><i class="fas fa-file-contract"></i>Tải Hồ Sơ Pháp Lý</span><span>›</span></button>` : '',
            hasPkg ? `<button type="button" onclick="${closeSheet}PartnerPortal.downloadFile('/api/reseller/download_package?tenant_id=${t.id}', this)" class="pt-msheet-row"><span><i class="fas fa-box-open"></i>Tải Bộ Cài POS</span><span>›</span></button>` : `<div class="pt-msheet-row opacity-50"><span><i class="fas fa-clock"></i>Chờ đóng gói bộ cài</span><span>—</span></div>`,
            `<button type="button" onclick="${closeSheet}PartnerPortal.openModulesModal(${t.id})" class="pt-msheet-row"><span><i class="fas fa-sliders"></i>Mở Module (${t.active_module_count || 0}/18)</span><span>›</span></button>`,
            `<button type="button" onclick="${closeSheet}PartnerPortal.openRenewModal(${t.id})" class="pt-msheet-row"><span><i class="fas fa-calendar-plus"></i>Gia Hạn Bản Quyền</span><span>›</span></button>`,
            `<button type="button" onclick="${closeSheet}PartnerPortal.reissueKey(${t.id}, '${safeName}')" class="pt-msheet-row"><span><i class="fas fa-key"></i>Cấp Lại Key</span><span>›</span></button>`,
            `<button type="button" onclick="${closeSheet}PartnerPortal.resetHw(${t.id}, '${safeCode}')" class="pt-msheet-row"><span><i class="fas fa-microchip"></i>Mở Khóa Thiết Bị</span><span>›</span></button>`,
            `<button type="button" onclick="${closeSheet}PartnerPortal.resetPin(${t.id}, '${safeCode}')" class="pt-msheet-row"><span><i class="fas fa-shield-halved"></i>Reset PIN 6 Số</span><span>›</span></button>`
        ].filter(Boolean).join('');
        sheet.classList.add('open');
    },

    openModulesModal(tid) {
        const t = this.tenants.find(x => x.id === tid);
        if (!t) return;
        this._pmTenant = t;
        this._pmSelected = new Set();
        this._pmPlanTab = 'ALL';
        document.getElementById('pm-tenant-id').value = String(tid);
        document.getElementById('pm-store-name').textContent = `${t.store_name} (${t.tenant_code})`;
        const sEl = document.getElementById('pm-search');
        if (sEl) sEl.value = '';
        this.renderModulesMatrix();
        this.openModal('modal-p-modules');
    },

    _getPlanKey(p) {
        return String((p && (p.plan_code || p.code || p.id)) || '');
    },

    _shortPlanLabel(p) {
        const s = `${this._getPlanKey(p)} ${p.name || ''}`.toLowerCase();
        if (s.includes('pro-max') || s.includes('promax') || s.includes('nâng cao 2')) return 'Promax';
        if (s.includes('ultra') || s.includes('cao cấp')) return 'Ultra';
        if (s.includes('pro') || s.includes('nâng cao 1')) return 'Pro';
        if (s.includes('sta') || s.includes('khởi nghiệp')) return 'STA';
        return this._getPlanKey(p) || p.name || '';
    },

    setModulesPlanTab(tabKey) {
        this._pmPlanTab = String(tabKey || 'ALL');
        this.renderModulesMatrix();
    },

    _getPlanModules(p) {
        if (!p) return [];
        if (Array.isArray(p.modules)) return p.modules;
        if (Array.isArray(p.default_modules)) return p.default_modules;
        if (typeof p.default_modules === 'string') {
            try {
                const arr = JSON.parse(p.default_modules);
                if (Array.isArray(arr)) return arr;
            } catch (_) {}
        }
        return [];
    },

    _getCurrentTabAllowedSet() {
        if (!this._pmPlanTab || this._pmPlanTab === 'ALL') return null;
        const p = (this.plans || []).find(x => this._getPlanKey(x) === String(this._pmPlanTab));
        if (!p) return null;
        return new Set(this._getPlanModules(p));
    },

    selectAllInCurrentTab() {
        const t = this._pmTenant;
        if (!t) return;
        const enabled = new Set(t.enabled_modules_list || []);
        const allowed = this._getCurrentTabAllowedSet();
        if (!this._pmSelected) this._pmSelected = new Set();
        this.catalog.forEach(m => {
            if (m.code === 'cloud_sync_backup') return;
            if (enabled.has(m.code)) return;
            if (allowed && !allowed.has(m.code)) return;
            this._pmSelected.add(m.code);
        });
        this.renderModulesMatrix();
    },

    clearSelectedModules() {
        this._pmSelected = new Set();
        this.renderModulesMatrix();
    },

    _getCycleMeta(billingCycle) {
        const c = String(billingCycle || 'yearly').toLowerCase();
        if (c === 'monthly' || c === '1m' || c === 'trial' || c === '14d') return { mult: 1, label: '/tháng', name: '1 tháng' };
        if (c === 'quarterly' || c === '3m') return { mult: 3, label: '/3 tháng', name: '3 tháng' };
        if (c === 'semiannual' || c === '6m') return { mult: 6, label: '/6 tháng', name: '6 tháng' };
        return { mult: 10, label: '/năm', name: '1 năm' };
    },

    renderModulesMatrix() {
        const t = this._pmTenant;
        const listEl = document.getElementById('pm-list');
        if (!t || !listEl) return;
        const enabled = new Set(t.enabled_modules_list || []);
        const discPct = Number(this.profile?.discount_percent || 0);
        const cyc = this._getCycleMeta(t.billing_cycle);
        const q = (document.getElementById('pm-search')?.value || '').trim().toLowerCase();

        const paidPlans = (Array.isArray(this.plans) ? this.plans : []).filter(p => !/trial|trải nghiệm/i.test(`${this._getPlanKey(p)} ${p.name || ''}`));
        const tabEl = document.getElementById('pm-plan-tabs');
        if (tabEl) {
            const tabs = [{ key: 'ALL', label: 'Tất cả' }].concat(paidPlans.map(p => ({ key: this._getPlanKey(p), label: this._shortPlanLabel(p) })));
            tabEl.style.gridTemplateColumns = `repeat(${tabs.length}, minmax(0, 1fr))`;
            tabEl.innerHTML = tabs.map(tb => {
                const active = this._pmPlanTab === tb.key;
                const cls = active
                    ? 'py-2 px-1 rounded-xl bg-sky-500 text-slate-950 font-black text-[11px] text-center cursor-pointer whitespace-nowrap truncate'
                    : 'py-2 px-1 rounded-xl bg-slate-800/85 text-slate-300 border border-white/10 font-bold text-[11px] text-center cursor-pointer whitespace-nowrap truncate';
                return `<button type="button" onclick="PartnerPortal.setModulesPlanTab('${tb.key}')" class="${cls}">${tb.label}</button>`;
            }).join('');
        }

        const allowedSet = this._getCurrentTabAllowedSet();
        const hintEl = document.getElementById('pm-plan-hint');
        if (hintEl) {
            if (!allowedSet) {
                hintEl.textContent = `Tất cả ${this.catalog.length} module`;
            } else {
                const activePlan = paidPlans.find(p => this._getPlanKey(p) === this._pmPlanTab);
                hintEl.textContent = `Gói ${this._shortPlanLabel(activePlan || {})} (${allowedSet.size} module)`;
            }
        }

        const sumEl = document.getElementById('pm-summary');
        if (sumEl) {
            sumEl.textContent = `Đã bật: ${enabled.size}/${this.catalog.length} module • Chu kỳ: ${cyc.name} • Chiết khấu đại lý: -${discPct}%`;
        }

        const tiersHtml = this._moduleTierDefs.map(tier => {
            const tierAll = this.catalog
                .filter(m => this._getModuleTierId(m) === tier.id && (!allowedSet || allowedSet.has(m.code)))
                .sort((a, b) => {
                    const ia = tier.codes.indexOf(a.code);
                    const ib = tier.codes.indexOf(b.code);
                    return (ia === -1 ? 999 : ia) - (ib === -1 ? 999 : ib);
                });
            if (tierAll.length === 0) return '';
            const onCnt = tierAll.filter(m => enabled.has(m.code)).length;
            const visible = tierAll.filter(m => !q || `${m.name || ''} ${m.code || ''}`.toLowerCase().includes(q));

            const cardsHtml = visible.length ? visible.map(m => {
                const on = enabled.has(m.code);
                const superOnly = (m.code === 'cloud_sync_backup');
                const locked = on || superOnly;
                const checked = on || (!superOnly && this._pmSelected && this._pmSelected.has(m.code));
                const pMonth = Number(m.price_month || (m.required ? 0 : 99000));
                const msrp = Math.round(pMonth * cyc.mult);
                const price = Math.round(msrp * (100 - discPct) / 100);
                const priceHtml = on
                    ? `<span class="px-2 py-0.5 rounded-lg bg-emerald-500/15 text-emerald-300 border border-emerald-500/30 font-bold text-[10.5px] whitespace-nowrap">✓ Đã bật</span>`
                    : (superOnly
                        ? `<span class="px-2 py-0.5 rounded-lg bg-rose-500/15 text-rose-300 border border-rose-500/30 font-bold text-[10.5px] whitespace-nowrap">🔒 Chỉ SuperAdmin</span>`
                        : `<div class="text-right shrink-0 whitespace-nowrap">
                           <div class="font-mono font-bold text-sky-300 text-[11.5px]">${price.toLocaleString('vi-VN')} đ<span class="text-[10px] font-normal opacity-80">${cyc.label}</span></div>
                           ${discPct > 0 && msrp > price ? `<div class="font-mono text-[10px] text-slate-500 line-through">${msrp.toLocaleString('vi-VN')} đ</div>` : ''}
                       </div>`);
                return `
                    <label class="flex items-center justify-between gap-2.5 p-2.5 rounded-xl bg-slate-900/75 border ${checked && !on ? 'border-sky-400/70 bg-sky-950/30' : 'border-white/10'} ${locked ? 'opacity-65 cursor-not-allowed' : 'cursor-pointer hover:border-sky-400/50'} transition-all">
                        <div class="flex items-center gap-2.5 min-w-0">
                            <input type="checkbox" value="${m.code}" data-price="${price}" ${on ? 'checked disabled' : (superOnly ? 'disabled' : (checked ? 'checked' : ''))} ${locked ? '' : `onchange="PartnerPortal.onModuleToggle('${m.code}', this.checked)"`} class="shrink-0">
                            <div class="min-w-0">
                                <div class="font-bold text-white leading-snug">${m.name}</div>
                                <div class="text-[10px] text-slate-400 font-mono truncate">${m.code}</div>
                            </div>
                        </div>
                        ${priceHtml}
                    </label>
                `;
            }).join('') : '<div class="text-center py-6 text-slate-500 text-[11px]">Không có module phù hợp</div>';

            return `
                <div class="rounded-2xl bg-slate-950/50 border border-white/10 flex flex-col overflow-hidden">
                    <div class="px-3.5 py-2.5 border-b ${tier.headClass} flex items-center justify-between gap-2 shrink-0">
                        <div class="flex items-center gap-2 min-w-0">
                            <i class="fas ${tier.icon}"></i>
                            <div class="min-w-0">
                                <div class="font-black text-xs">${tier.title}</div>
                                <div class="text-[10px] opacity-80 truncate">${tier.subtitle}</div>
                            </div>
                        </div>
                        <span class="px-2 py-0.5 rounded-full text-[10px] font-mono font-bold bg-black/25 whitespace-nowrap">${onCnt}/${tierAll.length}</span>
                    </div>
                    <div class="p-2.5 space-y-2 overflow-y-auto">${cardsHtml}</div>
                </div>
            `;
        }).join('');
        listEl.innerHTML = tiersHtml || '<div class="col-span-full py-8 text-center text-slate-400 text-xs">Không có module nào trong gói này.</div>';
        this.updateModulesTotal();
    },

    onModuleToggle(code, isChecked) {
        if (!this._pmSelected) this._pmSelected = new Set();
        if (isChecked) this._pmSelected.add(code);
        else this._pmSelected.delete(code);
        this.updateModulesTotal();
    },

    updateModulesTotal() {
        const discPct = Number(this.profile?.discount_percent || 0);
        const cyc = this._getCycleMeta(this._pmTenant?.billing_cycle);
        let sum = 0;
        (this._pmSelected ? Array.from(this._pmSelected) : []).forEach(code => {
            const m = this.catalog.find(x => x.code === code);
            if (m) {
                const pMonth = Number(m.price_month || (m.required ? 0 : 99000));
                const msrp = Math.round(pMonth * cyc.mult);
                sum += Math.round(msrp * (100 - discPct) / 100);
            }
        });
        document.getElementById('pm-total').textContent = `${sum.toLocaleString('vi-VN')} đ`;
    },

    async submitUnlockModules() {
        const tid = Number(document.getElementById('pm-tenant-id').value || 0);
        const modules = this._pmSelected ? Array.from(this._pmSelected) : [];
        if (!modules.length) { alert('Chọn ít nhất 1 module!'); return; }
        const r = await fetch('/api/partner/portal?action=unlock_modules', {
            method: 'POST', headers: { 'Content-Type': 'application/json' }, credentials: 'same-origin', body: JSON.stringify({ tenant_id: tid, modules })
        });
        const d = await r.json();
        alert(d.message || 'Xong');
        if (d.success) { this.closeModal('modal-p-modules'); await this.refreshAll(); }
    },

    openRenewModal(tid) {
        const t = this.tenants.find(x => x.id === tid);
        if (!t) return;
        document.getElementById('pr-tenant-id').value = String(tid);
        document.getElementById('pr-store-name').textContent = `${t.store_name} (${t.tenant_code})`;
        this.updateRenewCalc();
        this.openModal('modal-p-renew');
    },

    updateRenewCalc() {
        const tid = Number(document.getElementById('pr-tenant-id').value || 0);
        const t = this.tenants.find(x => x.id === tid);
        const p = this.plans.find(x => String(x.id) === String(t?.plan_id)) || this.plans[0];
        const period = document.getElementById('pr-period').value;
        const pMonth = p ? Number(p.price_month || 399000) : 399000;
        const pYear = p ? Number(p.price_year || 3990000) : 3990000;
        let msrp = pYear;
        if (period === '1m') msrp = pMonth;
        else if (period === '3m') msrp = pMonth * 3;
        else if (period === '6m') msrp = pMonth * 6;
        const finalPrice = Math.round(msrp * (100 - Number(this.profile?.discount_percent || 0)) / 100);
        document.getElementById('pr-final').textContent = `${finalPrice.toLocaleString('vi-VN')} đ`;
    },

    async submitRenew() {
        const tid = Number(document.getElementById('pr-tenant-id').value || 0);
        const period = document.getElementById('pr-period').value;
        const r = await fetch('/api/partner/portal?action=renew_license', {
            method: 'POST', headers: { 'Content-Type': 'application/json' }, credentials: 'same-origin', body: JSON.stringify({ tenant_id: tid, period })
        });
        const d = await r.json();
        alert(d.message || 'Xong');
        if (d.success) { this.closeModal('modal-p-renew'); await this.refreshAll(); }
    },

    async reissueKey(tid, tcode) {
        if (!confirm(`Tái cấp License Key mới & mở khóa máy cho quán ${tcode}?`)) return;
        const r = await fetch('/api/partner/portal?action=reissue_key', {
            method: 'POST', headers: { 'Content-Type': 'application/json' }, credentials: 'same-origin', body: JSON.stringify({ tenant_id: tid })
        });
        const d = await r.json();
        alert(d.message ? `${d.message}\nKey mới: ${d.license_key || ''}` : 'Lỗi');
        if (d.success) await this.refreshAll();
    },

    async resetHw(tid, tcode) {
        if (!confirm(`Mở khóa phần cứng cho quán ${tcode}?`)) return;
        const r = await fetch('/api/partner/portal?action=reset_hardware_lock', {
            method: 'POST', headers: { 'Content-Type': 'application/json' }, credentials: 'same-origin', body: JSON.stringify({ tenant_id: tid })
        });
        const d = await r.json();
        alert(d.message || 'Xong');
        if (d.success) await this.refreshAll();
    },

    async resetPin(tid, tcode) {
        if (!confirm(`Reset PIN 6 số cho quán ${tcode}?`)) return;
        const r = await fetch('/api/partner/portal?action=reset_owner_pin', {
            method: 'POST', headers: { 'Content-Type': 'application/json' }, credentials: 'same-origin', body: JSON.stringify({ tenant_id: tid })
        });
        const d = await r.json();
        alert(d.message ? `${d.message}\nPIN mới: ${d.new_pin || ''}` : 'Lỗi');
    },

    async open2faModal() {
        this.openModal('modal-p-2fa');
        const box = document.getElementById('p-2fa-body');
        box.innerHTML = 'Đang kiểm tra trạng thái 2FA...';
        const r = await fetch('/api/partner/portal?action=get_2fa_status', { credentials: 'same-origin' });
        const d = await r.json();
        if (!d.success) { box.innerHTML = `<div class="text-amber-300">${d.message || 'Lỗi'}</div>`; return; }
        if (d.enabled) {
            box.innerHTML = `
                <div class="p-3 rounded-xl bg-emerald-500/15 border border-emerald-500/30 text-emerald-300 font-bold">2FA đang BẬT cho ${d.username}</div>
                <input id="p-2fa-disable-code" type="text" class="input-dark w-full font-mono" placeholder="Nhập 6 số để TẮT 2FA">
                <button type="button" onclick="PartnerPortal.disable2fa()" class="px-4 py-2 rounded-xl bg-rose-500/20 text-rose-300 border border-rose-500/40 font-bold cursor-pointer">Tắt 2FA</button>
            `;
        } else {
            box.innerHTML = `
                <div class="p-3 rounded-xl bg-slate-900/70 border border-white/10">Quét mã QR bằng <strong>Microsoft Authenticator</strong> để bật bảo mật 2 lớp.</div>
                <button type="button" onclick="PartnerPortal.startSetup2fa()" class="px-4 py-2 rounded-xl bg-emerald-500/25 text-emerald-200 border border-emerald-500/40 font-bold cursor-pointer">Tạo Mã QR Kích Hoạt</button>
            `;
        }
    },

    async startSetup2fa() {
        const box = document.getElementById('p-2fa-body');
        const r = await fetch('/api/partner/portal?action=setup_2fa', { method: 'POST', headers: { 'Content-Type': 'application/json' }, credentials: 'same-origin', body: '{}' });
        const d = await r.json();
        if (!d.success) { alert(d.message || 'Lỗi'); return; }
        box.innerHTML = `
            <div class="text-center space-y-2">
                <div id="p-2fa-qr" class="inline-block p-3 bg-white rounded-xl"></div>
                <div class="text-[11px] font-mono text-slate-400">Mã thủ công: <span class="select-all text-sky-300">${d.secret}</span></div>
            </div>
            <input id="p-2fa-confirm-code" type="text" class="input-dark w-full font-mono text-center text-base tracking-widest" placeholder="Nhập 6 số từ Microsoft Authenticator">
            <button type="button" onclick="PartnerPortal.confirm2fa()" class="w-full py-2 rounded-xl bg-emerald-500 text-slate-950 font-black cursor-pointer">Xác Nhận &amp; Bật 2FA</button>
        `;
        if (window.QRCode) new QRCode(document.getElementById('p-2fa-qr'), { text: d.otpauth_uri, width: 170, height: 170 });
    },

    async confirm2fa() {
        const code = document.getElementById('p-2fa-confirm-code')?.value.trim() || '';
        const r = await fetch('/api/partner/portal?action=confirm_2fa', { method: 'POST', headers: { 'Content-Type': 'application/json' }, credentials: 'same-origin', body: JSON.stringify({ totp_code: code }) });
        const d = await r.json();
        if (!d.success) { alert(d.message || 'Mã không đúng'); return; }
        document.getElementById('p-2fa-body').innerHTML = `
            <div class="p-3 rounded-xl bg-emerald-500/20 text-emerald-300 font-bold">${d.message}</div>
            <div class="font-bold text-amber-300">Lưu lại 6 mã dự phòng 1 lần:</div>
            <div class="p-3 rounded-xl bg-slate-950 font-mono text-xs grid grid-cols-2 gap-2">${(d.recovery_codes || []).map(c => `<div class="select-all">${c}</div>`).join('')}</div>
        `;
    },

    async disable2fa() {
        const code = document.getElementById('p-2fa-disable-code')?.value.trim() || '';
        const r = await fetch('/api/partner/portal?action=disable_2fa', { method: 'POST', headers: { 'Content-Type': 'application/json' }, credentials: 'same-origin', body: JSON.stringify({ totp_code: code }) });
        const d = await r.json();
        alert(d.message || 'Xong');
        if (d.success) this.open2faModal();
    },

    async openPasswordModal() {
        ['ppw-cur', 'ppw-new', 'ppw-confirm', 'ppw-totp'].forEach(id => {
            const el = document.getElementById(id);
            if (el) el.value = '';
        });
        const wrap = document.getElementById('ppw-2fa-wrap');
        if (wrap) wrap.classList.add('hidden');
        try {
            const r = await fetch('/api/partner/portal?action=get_2fa_status', { credentials: 'same-origin' });
            const d = await r.json();
            if (d.success && d.enabled && wrap) wrap.classList.remove('hidden');
        } catch (_) {}
        this.openModal('modal-p-password');
    },

    async submitChangePassword(e) {
        e.preventDefault();
        const cur = document.getElementById('ppw-cur').value;
        const nw = document.getElementById('ppw-new').value;
        const cf = document.getElementById('ppw-confirm').value;
        const totp = document.getElementById('ppw-totp')?.value.trim() || '';
        if (nw !== cf) { alert('Mật khẩu nhập lại không khớp!'); return; }
        const r = await fetch('/api/partner/portal?action=change_password', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            credentials: 'same-origin',
            body: JSON.stringify({ current_password: cur, new_password: nw, totp_code: totp })
        });
        const d = await r.json();
        if (d.requires_2fa) {
            document.getElementById('ppw-2fa-wrap')?.classList.remove('hidden');
            document.getElementById('ppw-totp')?.focus();
        }
        alert(d.message || 'Xong');
        if (d.success) this.closeModal('modal-p-password');
    },

    // THEME-PARTNER-47: Mobile-First Apple Theme Studio (WCAG Presets + Gradient ON/OFF)
    THEME_PRESETS: {
        cyber: {
            template_name: 'Cyber Default', radius: 16, blur: 16, font: 'system-ui, -apple-system, sans-serif', slogan: 'Hệ thống Bán Hàng & Vận Hành POS Thông Minh',
            dark:  { primary: '#38bdf8', accent: '#8b5cf6', bg_start: '#070d1b', bg_end: '#0f172a', text: '#f1f5f9', card_bg: 'rgba(15,23,42,0.82)', card_border: 'rgba(56,189,248,0.28)' },
            light: { primary: '#0071e3', accent: '#5856d6', bg_start: '#f5f5f7', bg_end: '#f5f5f7', text: '#1d1d1f', card_bg: 'rgba(255,255,255,0.94)', card_border: 'rgba(0,113,227,0.16)' }
        },
        espresso: {
            template_name: 'Warm Espresso', radius: 12, blur: 14, font: "'Times New Roman', serif", slogan: 'Đậm đà hương vị rang xay',
            dark:  { primary: '#d97706', accent: '#92400e', bg_start: '#1c120c', bg_end: '#2b1b12', text: '#fef3c7', card_bg: 'rgba(38,24,16,0.86)', card_border: 'rgba(217,119,6,0.35)' },
            light: { primary: '#b45309', accent: '#9a3412', bg_start: '#fafaf9', bg_end: '#f5f5f4', text: '#1c1917', card_bg: 'rgba(255,255,255,0.96)', card_border: 'rgba(180,83,9,0.16)' }
        },
        boba: {
            template_name: 'Pastel Boba', radius: 22, blur: 16, font: "'Segoe UI', sans-serif", slogan: 'Tươi mát & Ngọt ngào mỗi ngày',
            dark:  { primary: '#ec4899', accent: '#a855f7', bg_start: '#251026', bg_end: '#1a1033', text: '#fdf2f8', card_bg: 'rgba(42,18,46,0.82)', card_border: 'rgba(236,72,153,0.35)' },
            light: { primary: '#db2777', accent: '#7c3aed', bg_start: '#fafafa', bg_end: '#f8fafc', text: '#18181b', card_bg: 'rgba(255,255,255,0.95)', card_border: 'rgba(219,39,119,0.16)' }
        },
        bistro: {
            template_name: 'Midnight Bistro', radius: 8, blur: 12, font: "'Times New Roman', serif", slogan: 'Craft Kitchen & Lounge',
            dark:  { primary: '#eab308', accent: '#ca8a04', bg_start: '#09090b', bg_end: '#18181b', text: '#fafafa', card_bg: 'rgba(24,24,27,0.88)', card_border: 'rgba(234,179,8,0.35)' },
            light: { primary: '#a16207', accent: '#334155', bg_start: '#f5f5f7', bg_end: '#f4f4f5', text: '#18181b', card_bg: 'rgba(255,255,255,0.96)', card_border: 'rgba(161,98,7,0.18)' }
        },
        matcha: {
            template_name: 'Matcha Zen', radius: 18, blur: 16, font: 'system-ui, -apple-system, sans-serif', slogan: 'Thanh khiết tự nhiên',
            dark:  { primary: '#10b981', accent: '#059669', bg_start: '#071a14', bg_end: '#0d261e', text: '#ecfdf5', card_bg: 'rgba(10,36,27,0.84)', card_border: 'rgba(16,185,129,0.32)' },
            light: { primary: '#059669', accent: '#0f766e', bg_start: '#f6f8f7', bg_end: '#f3f6f4', text: '#0f172a', card_bg: 'rgba(255,255,255,0.95)', card_border: 'rgba(5,150,105,0.16)' }
        }
    },
    _themeMode: 'dark',
    _themePresetKey: 'cyber',
    _themeObj: null,

    initThemeTab() {
        const sel = document.getElementById('pt-theme-store');
        if (!sel) return;
        const list = (this.tenants || []).filter(t => t.subscription_status !== 'deleted');
        if (!list.length) {
            sel.innerHTML = '<option value="">Chưa có cửa hàng nào</option>';
            return;
        }
        const prev = sel.value;
        sel.innerHTML = list.map(t => `<option value="${t.tenant_code}">${t.tenant_code} — ${t.store_name}</option>`).join('');
        if (prev && list.some(t => t.tenant_code === prev)) sel.value = prev;
        const prow = document.getElementById('pt-theme-presets');
        if (prow) {
            prow.innerHTML = Object.entries(this.THEME_PRESETS).map(([k, p]) => `
                <button type="button" onclick="PartnerPortal.selectThemePreset('${k}')" data-tpreset="${k}" class="shrink-0 px-3 py-2 rounded-xl border border-white/10 bg-slate-900/70 text-xs font-bold text-slate-200 flex items-center gap-2 cursor-pointer">
                    <span style="width:12px;height:12px;border-radius:999px;background:${p.dark.primary};display:inline-block"></span>
                    <span>${p.template_name}</span>
                </button>`).join('');
        }
        if (!this._themeObj) this._themeObj = JSON.parse(JSON.stringify(this.THEME_PRESETS.cyber));
        this.loadStoreTheme(sel.value);
    },

    async loadStoreTheme(tc) {
        if (!tc) return;
        const t = (this.tenants || []).find(x => x.tenant_code === tc) || {};
        const pill = document.getElementById('pt-theme-online');
        if (pill) {
            const on = Boolean(t.is_online || Number(t.online) === 1);
            pill.textContent = on ? '● Online' : '● Offline';
            pill.className = 'px-2.5 py-0.5 rounded-full text-[10px] font-bold ' + (on ? 'bg-emerald-500/20 text-emerald-300' : 'bg-slate-800 text-slate-400');
        }
        const st = document.getElementById('pt-theme-status');
        if (st) st.textContent = '';
        try {
            const r = await fetch(`/api/partner/portal?action=get_tenant_theme&tenant_code=${encodeURIComponent(tc)}`, { credentials: 'same-origin' });
            const d = await r.json();
            if (d.success && d.theme_json) {
                const parsed = typeof d.theme_json === 'string' ? JSON.parse(d.theme_json) : d.theme_json;
                this._themeObj = (parsed && parsed.dark && parsed.light) ? parsed : JSON.parse(JSON.stringify(this.THEME_PRESETS.cyber));
            } else {
                this._themeObj = JSON.parse(JSON.stringify(this.THEME_PRESETS.cyber));
            }
        } catch (_) {
            this._themeObj = JSON.parse(JSON.stringify(this.THEME_PRESETS.cyber));
        }
        const gEl = document.getElementById('pt-theme-grad');
        const sEl = document.getElementById('pt-theme-slogan');
        if (gEl) gEl.checked = this._themeObj.use_gradient !== false;
        if (sEl) sEl.value = this._themeObj.slogan || '';
        this.renderThemePreview();
    },

    selectThemePreset(key) {
        this._themePresetKey = key;
        const p = this.THEME_PRESETS[key] || this.THEME_PRESETS.cyber;
        this._themeObj = JSON.parse(JSON.stringify(p));
        const sEl = document.getElementById('pt-theme-slogan');
        if (sEl) sEl.value = this._themeObj.slogan || '';
        document.querySelectorAll('[data-tpreset]').forEach(el => {
            el.style.borderColor = el.dataset.tpreset === key ? '#10b981' : 'rgba(255,255,255,0.1)';
        });
        this.renderThemePreview();
    },

    setThemePreviewMode(mode) {
        this._themeMode = mode === 'light' ? 'light' : 'dark';
        const dBtn = document.getElementById('pt-theme-mode-dark');
        const lBtn = document.getElementById('pt-theme-mode-light');
        if (dBtn) dBtn.className = 'py-2 rounded-xl text-xs font-bold border cursor-pointer ' + (this._themeMode === 'dark' ? 'border-emerald-500/40 bg-emerald-500/20 text-emerald-200' : 'border-white/10 bg-slate-900/60 text-slate-300');
        if (lBtn) lBtn.className = 'py-2 rounded-xl text-xs font-bold border cursor-pointer ' + (this._themeMode === 'light' ? 'border-emerald-500/40 bg-emerald-500/20 text-emerald-200' : 'border-white/10 bg-slate-900/60 text-slate-300');
        this.renderThemePreview();
    },

    renderThemePreview() {
        const box = document.getElementById('pt-theme-preview');
        if (!box) return;
        const t = this._themeObj || this.THEME_PRESETS.cyber;
        const pal = t[this._themeMode] || t.dark;
        const useGrad = document.getElementById('pt-theme-grad') ? document.getElementById('pt-theme-grad').checked : (t.use_gradient !== false);
        const slogan = (document.getElementById('pt-theme-slogan')?.value || t.slogan || 'Chào mừng Quý khách').trim();
        t.use_gradient = useGrad;
        t.slogan = slogan;
        const tc = document.getElementById('pt-theme-store')?.value || '';
        const store = (this.tenants || []).find(x => x.tenant_code === tc);
        const name = (store && store.store_name) || tc || 'CyberNexus POS';

        box.style.background = (useGrad && this._themeMode === 'dark')
            ? `radial-gradient(circle at 15% 15%, ${pal.primary}33, transparent 48%), linear-gradient(145deg, ${pal.bg_start}, ${pal.bg_end})`
            : pal.bg_end;
        box.style.color = pal.text;
        box.style.fontFamily = t.font || 'system-ui, sans-serif';
        const btnBg = (useGrad && this._themeMode === 'dark') ? `linear-gradient(90deg,${pal.primary},${pal.accent})` : pal.primary;
        box.innerHTML = `
            <div style="width:100%;max-width:300px;background:${pal.card_bg};border:1px solid ${pal.card_border};border-radius:${t.radius || 16}px;padding:16px;">
                <div style="font-size:15px;font-weight:800;color:${pal.primary};">${this.esc ? this.esc(name) : name}</div>
                <div style="font-size:11px;opacity:.75;margin:3px 0 12px;">${this.esc ? this.esc(slogan) : slogan}</div>
                <div style="display:grid;grid-template-columns:1fr 1fr;gap:8px;margin-bottom:12px;">
                    <div style="padding:10px;border-radius:10px;border:1px solid ${pal.card_border};font-size:11.5px;"><b>Trà Đào</b><div style="color:${pal.primary};font-weight:800;margin-top:3px;">35.000đ</div></div>
                    <div style="padding:10px;border-radius:10px;border:1px solid ${pal.card_border};font-size:11.5px;"><b>Cà Phê Muối</b><div style="color:${pal.primary};font-weight:800;margin-top:3px;">32.000đ</div></div>
                </div>
                <div style="background:${btnBg};color:#fff;text-align:center;padding:9px;border-radius:${Math.max(6,(t.radius||16)-4)}px;font-size:12px;font-weight:700;">Xem Giỏ Hàng &amp; Đặt Món</div>
            </div>`;
    },

    async saveStoreTheme(isReset) {
        const tc = document.getElementById('pt-theme-store')?.value || '';
        if (!tc) return;
        if (isReset && !confirm(`Khôi phục giao diện mặc định cho quán ${tc}?`)) return;
        const st = document.getElementById('pt-theme-status');
        if (st) st.textContent = 'Đang lưu...';
        const r = await fetch('/api/partner/portal?action=save_tenant_theme', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            credentials: 'same-origin',
            body: JSON.stringify(isReset ? { tenant_code: tc, reset: true } : { tenant_code: tc, theme_json: this._themeObj })
        });
        const d = await r.json();
        if (st) {
            st.textContent = d.message || (d.success ? 'Đã lưu!' : 'Lỗi lưu');
            st.className = 'text-xs font-semibold ' + (d.success ? 'text-emerald-400' : 'text-rose-400');
        }
        if (d.success && isReset) {
            this._themeObj = JSON.parse(JSON.stringify(this.THEME_PRESETS.cyber));
            const gEl = document.getElementById('pt-theme-grad');
            if (gEl) gEl.checked = true;
            this.renderThemePreview();
        }
    }
};

document.addEventListener('DOMContentLoaded', () => PartnerPortal.init());
