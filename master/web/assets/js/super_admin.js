/**
 * Super Admin SaaS Management Controller JavaScript
 * Real-time Module Licensing, Subscription Matrix, Billing & Multi-Tenant Analytics
 */

const SuperAdmin = {
    currentTab: 'dashboard',
    plans: [],
    tenants: [],
    resellers: [],
    currentTenantInModal: null,
    revenueChartInstance: null,
    pendingTenantLogo: null,
    logoProcessing: null,
    logoProcessingGeneration: 0,
    tenantSaveInProgress: false,

    async init() {
        if (!document.getElementById('tab-content-dashboard')) return;
        let user = null;
        try {
            const auth = await fetch('/api/super_admin?action=check_auth', { cache: 'no-store' }).then(r => r.json());
            if (auth && auth.authenticated === false) {
                sessionStorage.removeItem('sa_logged_in');
                sessionStorage.removeItem('sa_user');
                document.body.classList.add('sa-unauth');
                const wrap = document.querySelector('.sa-login-wrap');
                if (wrap) wrap.style.display = 'flex';
                document.documentElement.classList.remove('sa-boot-auth');
                return;
            }
            if (auth && auth.user) user = auth.user;
            document.body.classList.remove('sa-unauth');
            const wrap = document.querySelector('.sa-login-wrap');
            if (wrap) wrap.style.display = 'none';
            document.documentElement.classList.remove('sa-boot-auth');
        } catch (_) {
            document.documentElement.classList.remove('sa-boot-auth');
        }
        if (!user) {
            try { user = JSON.parse(sessionStorage.getItem('sa_user') || 'null'); } catch (_) {}
        }
        this.currentUser = user || { role: 'super_admin', username: 'superadmin', fullname: 'Super Admin', department: (window.cnxT?window.cnxT('js.m_sa.d34f4767','Ban Giám Đốc'):'Ban Giám Đốc') };
        const role = this.currentUser.role || 'super_admin';
        const nameEl = document.getElementById('sa-header-user-name');
        const deptEl = document.getElementById('sa-header-user-dept');
        if (nameEl) nameEl.textContent = this.currentUser.fullname || this.currentUser.username || 'Super Admin';
        if (deptEl) deptEl.textContent = this.currentUser.department || role;
        const selector = document.getElementById('saas-role-selector');
        if (selector) {
            selector.value = role;
            selector.disabled = (role !== 'super_admin');
            selector.title = (role !== 'super_admin') ? 'Tài khoản bị khóa đúng theo vai trò bộ phận' : (window.cnxT?window.cnxT('js.m_sa.36eaf9fe','Chuyển góc nhìn kiểm tra phân quyền'):'Chuyển góc nhìn kiểm tra phân quyền');
        }
        this.switchRoleView(role);
        const urlTab = new URLSearchParams(window.location.search).get('tab');
        const defaultTab = (role === 'reseller') ? 'resellers' : 'dashboard';
        this.switchTab(urlTab && document.getElementById(`tab-content-${urlTab}`) ? urlTab : defaultTab);
        this.loadPlans();
        if (role !== 'reseller' && this.currentTab !== 'resellers') {
            this.loadResellers();
        }
        if (window.ClusterGuard && ClusterGuard.refreshBanner) {
            ClusterGuard.refreshBanner();
        }
    },

    showToast(msg, type = 'info') {
        let el = document.getElementById('sa-global-toast');
        if (!el) {
            el = document.createElement('div');
            el.id = 'sa-global-toast';
            document.body.appendChild(el);
        }
        const colors = {
            success: 'background:#065f46;color:#ecfdf5;border:1px solid rgba(52,211,153,0.45);',
            error: 'background:#9f1239;color:#fff1f2;border:1px solid rgba(251,113,133,0.45);',
            info: 'background:#151d28;color:#f8fafc;border:1px solid rgba(45,212,191,0.45);'
        };
        el.style.cssText = `position:fixed;bottom:calc(76px + env(safe-area-inset-bottom,0px));right:16px;left:16px;max-width:440px;margin:0 auto;z-index:10050;padding:11px 14px;border-radius:14px;font-size:12.5px;font-weight:700;box-shadow:0 12px 32px rgba(0,0,0,0.45);text-align:center;${colors[type] || colors.info}`;
        el.textContent = msg;
        el.style.display = 'block';
        clearTimeout(this._toastTimer);
        this._toastTimer = setTimeout(() => { el.style.display = 'none'; }, 5000);
    },

    // --- TAB SWITCHER ---
    switchTab(tabId) {
        this.currentTab = tabId;

        // Update navigation buttons
        document.querySelectorAll('.saas-nav-btn').forEach(btn => {
            btn.classList.remove('active', 'bg-purple-600/20', 'text-white', 'border-l-4', 'border-purple-500');
            btn.classList.add('text-slate-300');
        });

        const activeNavBtn = document.getElementById(`nav-tab-${tabId}`);
        if (activeNavBtn) {
            activeNavBtn.classList.add('active', 'bg-purple-600/20', 'text-white', 'border-l-4', 'border-purple-500');
            activeNavBtn.classList.remove('text-slate-300');
        }

        // Toggle sections
        document.querySelectorAll('.saas-tab-section').forEach(sec => sec.classList.add('hidden'));
        const activeSec = document.getElementById(`tab-content-${tabId}`);
        if (activeSec) {
            activeSec.classList.remove('hidden');
        }

        // Load data based on tab
        if (tabId === 'dashboard') {
            this.loadDashboard();
        } else if (tabId === 'tenants') {
            this.loadTenants();
        } else if (tabId === 'plans') {
            this.loadPlans();
        } else if (tabId === 'billing') {
            this.loadBilling();
        } else if (tabId === 'staff') {
            this.loadStaffUsers();
        } else if (tabId === 'audit') {
            this.loadAuditLogs();
        } else if (tabId === 'ai-vault') {
            this.loadMasterAiVault();
        } else if (tabId === 'settings') {
            this.loadSaasSettings();
            this.loadOtaPatchArchive();
            this.initSecurityPanel();
        } else if (tabId === 'templates') {
            this.loadLegalTemplates();
        } else if (tabId === 'haas') {
            if (window.HaasQuote) HaasQuote.mount('sa-haas-root', 'super_admin');
        } else if (tabId === 'cluster') {
            this.loadClusterDashboard(true);
        } else if (tabId === 'mysql-backup') {
            if (window.MasterMysqlBackup) MasterMysqlBackup.openConsole(true);
        } else if (tabId === 'resellers') {
            this.loadResellers();
        } else if (tabId === 'cs-leads') {
            this.loadCsLeads();
        } else if (tabId === 'cms') {
            this.loadCmsBlocks();
        } else if (tabId === 'theme-studio') {
            const f = document.getElementById('sa-theme-studio-frame');
            if (f && !f.getAttribute('src') && f.dataset.src) f.setAttribute('src', f.dataset.src);
        } else if (tabId === 'i18n-studio') {
            const f = document.getElementById('sa-i18n-studio-frame');
            if (f && !f.getAttribute('src') && f.dataset.src) f.setAttribute('src', f.dataset.src);
        }
    },

    // --- 1. DASHBOARD & ANALYTICS ---
    async loadDashboard() {
        try {
            const res = await fetch('/api/super_admin?action=dashboard_stats');
            const data = await res.json();
            if (!data.success) return;

            const s = data.stats;
            document.getElementById('stat-total-tenants').innerText = s.total_tenants || 0;
            document.getElementById('stat-active-tenants').innerText = s.active_tenants || 0;
            document.getElementById('stat-expiring-tenants').innerText = s.expiring_tenants || 0;
            document.getElementById('stat-revenue-month').innerText = (s.revenue_month || 0).toLocaleString('vi-VN') + (window.cnxT?window.cnxT('js.m_sa.fce50cf4',' đ'):' đ');
            document.getElementById('stat-revenue-year').innerText = (window.cnxT?window.cnxT('js.m_sa.271cea6c','Năm: '):'Năm: ') + (s.revenue_year || 0).toLocaleString('vi-VN') + (window.cnxT?window.cnxT('js.m_sa.fce50cf4',' đ'):' đ');

            const badgeTotal = document.getElementById('badge-total-tenants');
            if (badgeTotal) badgeTotal.innerText = s.total_tenants || 0;

            // Render Urgent Renewals List
            this.renderUrgentRenewals(s.urgent_renewals || []);

            // Render Revenue Chart
            this.renderRevenueChart(s.chart_labels || [], s.chart_data || []);

            // Render Plan Distribution
            this.renderPlanDistribution(s.plan_distribution || []);

        } catch (err) {
            console.error('loadDashboard error:', err);
        }
    },

    renderUrgentRenewals(list) {
        const container = document.getElementById('urgent-tenants-list');
        if (!container) return;

        if (list.length === 0) {
            container.innerHTML = `
                <div class="p-4 rounded-xl bg-slate-900/60 border border-white/5 text-center text-xs text-emerald-300 flex items-center justify-center gap-2">
                    <i class="fas fa-circle-check text-emerald-400"></i>
                    <span>${window.cnxT?window.cnxT('js.m_sa.889698bc','Tất cả các cửa hàng đều có hạn bản quyền an toàn (không có quán nào sắp hết hạn trong 7 ngày tới).'):'Tất cả các cửa hàng đều có hạn bản quyền an toàn (không có quán nào sắp hết hạn trong 7 ngày tới).'}</span>
                </div>
            `;
            return;
        }

        container.innerHTML = list.map(t => {
            const isExpired = t.days_left < 0;
            const daysText = isExpired ? `${window.cnxT?window.cnxT('js.m_sa.35db2e7e','Đã quá hạn'):'Đã quá hạn'} ${Math.abs(t.days_left)} ${window.cnxT?window.cnxT('ui.sa_html.span_0a0e7b6e','ngày'):'ngày'}` : `${window.cnxT?window.cnxT('js.m_sa.fe85fb32','Còn'):'Còn'} ${t.days_left} ${window.cnxT?window.cnxT('ui.sa_html.span_0a0e7b6e','ngày'):'ngày'}`;
            const badgeClass = isExpired ? 'bg-rose-500/20 text-rose-300 border-rose-500/30' : 'bg-amber-500/20 text-amber-300 border-amber-500/30';

            return `
                <div class="flex flex-col sm:flex-row sm:items-center justify-between gap-3 p-3 rounded-xl bg-slate-900/80 border border-white/10 hover:border-amber-500/30 transition-all">
                    <div class="flex items-center gap-3">
                        <div class="w-8 h-8 rounded-lg bg-amber-500/20 border border-amber-500/30 flex items-center justify-center text-amber-400 font-mono font-bold text-xs">
                            ${t.tenant_code}
                        </div>
                        <div>
                            <div class="font-bold text-white text-xs flex items-center gap-2">
                                <span>${t.store_name}</span>
                                <span class="px-2 py-0.5 rounded-full text-[10px] font-mono border ${badgeClass}">${daysText}</span>
                            </div>
                            <div class="text-[11px] text-slate-400 flex items-center gap-2 mt-0.5">
                                <span>${window.cnxT?window.cnxT('js.m_sa.e08538aa','Chủ quán:'):'Chủ quán:'} <b>${t.owner_name}</b></span>
                                <span>&bull;</span>
                                <span>${window.cnxT?window.cnxT('js.m_sa.c151c0ab','SĐT:'):'SĐT:'} <a href="tel:${t.phone}" class="text-sky-400 hover:underline">${t.phone}</a></span>
                                <span>&bull;</span>
                                <span>${window.cnxT?window.cnxT('ui.sa_html.span_28dcc65f','Gói:'):'Gói:'} <b class="text-purple-300">${t.plan_name}</b></span>
                            </div>
                        </div>
                    </div>

                    <div class="flex items-center gap-2 shrink-0">
                        <a href="tel:${t.phone}" class="btn-glass text-[11px] py-1 px-2.5 text-slate-300 hover:text-white flex items-center gap-1" title="Gọi điện nhắc gia hạn">
                            <i class="fas fa-phone text-emerald-400"></i> ${window.cnxT?window.cnxT('js.m_sa.2e3e5c83','Gọi'):'Gọi'}
                        </a>
                        <button type="button" onclick="SuperAdmin.openQuickExtend(${t.id}, '${t.store_name}', '${t.plan_name}', '${t.expire_date}')" class="btn-glass-success text-[11px] py-1 px-3 font-bold flex items-center gap-1 shadow-md shadow-emerald-500/20">
                            <i class="fas fa-calendar-plus"></i> ${window.cnxT?window.cnxT('js.m_sa.c3455fd1','Gia Hạn 1-Click'):'Gia Hạn 1-Click'}
                        </button>
                    </div>
                </div>
            `;
        }).join('');
    },

    renderRevenueChart(labels, data) {
        const ctx = document.getElementById('saasRevenueChart');
        if (!ctx) return;

        if (this.revenueChartInstance) {
            this.revenueChartInstance.destroy();
        }

        const maxVal = Math.max(0, ...(data || []).map(v => Number(v) || 0));

        this.revenueChartInstance = new Chart(ctx, {
            type: 'bar',
            data: {
                labels: labels,
                datasets: [{
                    label: (window.cnxT?window.cnxT('js.m_sa.a444ef7e','Doanh Thu Thu Phí (VNĐ)'):'Doanh Thu Thu Phí (VNĐ)'),
                    data: data,
                    backgroundColor: 'rgba(147, 51, 234, 0.4)',
                    borderColor: 'rgba(168, 85, 247, 1)',
                    borderWidth: 1.5,
                    borderRadius: 8,
                    hoverBackgroundColor: 'rgba(147, 51, 234, 0.7)'
                }]
            },
            options: {
                responsive: true,
                maintainAspectRatio: false,
                plugins: {
                    legend: { display: false },
                    tooltip: {
                        callbacks: {
                            label: (item) => ' Doanh thu: ' + (item.raw || 0).toLocaleString('vi-VN') + (window.cnxT?window.cnxT('js.m_sa.fce50cf4',' đ'):' đ')
                        }
                    }
                },
                scales: {
                    x: {
                        grid: { display: false },
                        ticks: { color: '#94a3b8', font: { size: 11 } }
                    },
                    y: {
                        beginAtZero: true,
                        suggestedMax: maxVal > 0 ? undefined : 10000000,
                        grid: { color: 'rgba(255, 255, 255, 0.05)' },
                        ticks: {
                            color: '#94a3b8',
                            font: { size: 10 },
                            callback: (val) => {
                                const m = val / 1000000;
                                if (m === 0) return '0M';
                                if (m < 0.1) return Math.round(val / 1000) + 'K';
                                return Number(m.toFixed(1)).toString().replace(/\.0$/, '') + 'M';
                            }
                        }
                    }
                }
            }
        });
    },

    async renderPlanDistribution(distribution) {
        const container = document.getElementById('plan-distribution-container');
        if (!container) return;

        // 1) Aggregate real stores into the 5 canonical plans
        const planDefs = [
            { key: 'trial',  short: 'Trial', full: 'Trải Nghiệm',   match: /trial|trải nghiệm/i,           dark: '#10b981', light: '#059669' },
            { key: 'sta',    short: 'STA',   full: 'Khởi Nghiệp',   match: /\bsta\b|khởi nghiệp|starter/i,  dark: '#0ea5e9', light: '#0284c7' },
            { key: 'pro',    short: 'PRO',   full: 'Chuyên Nghiệp', match: /\bpro\b(?!-?\s*max)|chuyên nghiệp/i, dark: '#6366f1', light: '#4f46e5' },
            { key: 'promax', short: 'P-MAX', full: 'Cao Cấp',       match: /pro-?\s*max|p-max/i,            dark: '#f59e0b', light: '#d97706' },
            { key: 'ultra',  short: 'ULTRA', full: 'Siêu Cấp',      match: /ultra|siêu cấp|cao cấp/i,       dark: '#f43f5e', light: '#e11d48' }
        ];
        const planCounts = [0, 0, 0, 0, 0];
        (distribution || []).forEach(p => {
            const name = String(p.plan_name || p.plan_code || '');
            const c = Number(p.count || 0);
            let idx = planDefs.findIndex(d => d.match.test(name));
            if (idx < 0) idx = 0;
            planCounts[idx] += c;
        });

        // 2) Aggregate real stores per Reseller (DL01, DL02, DL03...)
        let tenants = Array.isArray(this.tenants) && this.tenants.length ? this.tenants : [];
        if (!tenants.length) {
            try {
                const r = await fetch('/api/super_admin?action=get_tenants').then(x => x.json());
                if (r && r.success && Array.isArray(r.data)) {
                    tenants = r.data;
                    this.tenants = r.data;
                }
            } catch (_) {}
        }
        const activeTenants = tenants.filter(t => t.subscription_status !== 'deleted');
        const resMap = {};
        activeTenants.forEach(t => {
            const code = String(t.reseller_code || '').trim().toUpperCase() || 'TRỰC TIẾP';
            const label = t.reseller_name || code;
            if (!resMap[code]) resMap[code] = { short: code, full: label, count: 0 };
            resMap[code].count += 1;
        });
        const resPalette = [
            { dark: '#10b981', light: '#059669' },
            { dark: '#0ea5e9', light: '#0284c7' },
            { dark: '#f59e0b', light: '#d97706' },
            { dark: '#6366f1', light: '#4f46e5' },
            { dark: '#f43f5e', light: '#e11d48' }
        ];
        const resItems = Object.values(resMap)
            .sort((a, b) => a.short.localeCompare(b.short))
            .map((item, i) => ({
                ...item,
                dark: resPalette[i % resPalette.length].dark,
                light: resPalette[i % resPalette.length].light
            }));

        const isLight = document.documentElement.dataset.theme === 'light';
        const polar = (r, deg) => {
            const rad = (deg - 90) * Math.PI / 180;
            return [r * Math.cos(rad), r * Math.sin(rad)];
        };
        const buildPiePanel = (id, title, items) => {
            const total = items.reduce((s, d) => s + d.count, 0) || 1;
            const maxVal = Math.max(...items.map(d => d.count));
            const maxIdx = items.findIndex(d => d.count === maxVal && d.count > 0);
            const R = 88, GAP = 11;
            let acc = 0, slices = '';
            items.forEach((d, i) => {
                if (d.count <= 0) return;
                const col = isLight ? d.light : d.dark;
                const span = (d.count / total) * 360;
                const a0 = acc, a1 = acc + span, mid = (a0 + a1) / 2;
                const pct = Math.round((d.count / total) * 100);
                const [dx, dy] = (i === maxIdx) ? polar(GAP, mid) : [0, 0];
                let pathD = '';
                if (span >= 359.99) {
                    pathD = `M 0 ${-R} A ${R} ${R} 0 1 1 -0.01 ${-R} Z`;
                } else {
                    const [x1, y1] = polar(R, a0), [x2, y2] = polar(R, a1);
                    const large = span > 180 ? 1 : 0;
                    pathD = `M 0 0 L ${x1.toFixed(2)} ${y1.toFixed(2)} A ${R} ${R} 0 ${large} 1 ${x2.toFixed(2)} ${y2.toFixed(2)} Z`;
                }
                let lbl = '';
                if (pct >= 11) {
                    const [lx, ly] = polar(R * 0.56, mid);
                    lbl = `<text x="${lx.toFixed(1)}" y="${(ly + 3).toFixed(1)}" text-anchor="middle" fill="#ffffff" font-size="11.5" font-weight="800" style="pointer-events:none">${d.count} (${pct}%)</text>`;
                }
                const sh = (i === maxIdx) ? `drop-shadow(0 5px 10px rgba(0,0,0,${isLight ? '0.14' : '0.32'}))` : 'none';
                slices += `<g class="sa-pie-slice" data-chart="${id}" data-idx="${i}" data-base="${dx.toFixed(2)},${dy.toFixed(2)}" data-mid="${mid.toFixed(2)}" data-dist="${i === maxIdx ? GAP : 0}" transform="translate(${dx.toFixed(2)},${dy.toFixed(2)})" style="filter:${sh}"><title>${d.short} (${d.full}): ${d.count}/${total} quán (${pct}%)</title><path d="${pathD}" fill="${col}" fill-opacity="0.93" stroke="rgba(255,255,255,0.45)" stroke-width="1.6" stroke-linejoin="round"></path>${lbl}</g>`;
                acc = a1;
            });
            const chips = items.map((d, i) => {
                const col = isLight ? d.light : d.dark;
                const pct = Math.round((d.count / total) * 100);
                return `<span class="sa-pie-chip ${d.count === 0 ? 'zero' : ''}" data-chart="${id}" data-idx="${i}" title="${d.full}: ${d.count} quán (${pct}%)"><span class="sa-pie-dot" style="background:${col}"></span>${d.short}</span>`;
            }).join('');
            return `
                <div class="sa-pie-panel">
                    <div class="sa-pie-label">${title}</div>
                    <div class="sa-pie-body">
                        <div class="sa-pie-wrap"><svg viewBox="-108 -108 216 216">${slices}</svg></div>
                        <div class="sa-pie-legend">${chips}</div>
                    </div>
                </div>`;
        };

        const planItems = planDefs.map((d, i) => ({ ...d, count: planCounts[i] }));
        container.innerHTML = `<div class="sa-dual-pie-grid">${buildPiePanel('plan', 'Theo 5 gói dịch vụ', planItems)}${buildPiePanel('res', 'Theo đại lý / tổng quán', resItems)}</div>`;

        // Smooth hover highlight
        container.querySelectorAll('.sa-pie-slice, .sa-pie-chip').forEach(node => {
            node.addEventListener('mouseenter', () => {
                const ch = node.dataset.chart, idx = node.dataset.idx;
                container.querySelectorAll(`.sa-pie-slice[data-chart="${ch}"]`).forEach(sl => {
                    const on = sl.dataset.idx === idx;
                    sl.classList.toggle('dim', !on);
                    const [nx, ny] = polar(Number(sl.dataset.dist) + (on ? 6 : 0), Number(sl.dataset.mid));
                    sl.setAttribute('transform', `translate(${nx.toFixed(2)},${ny.toFixed(2)})`);
                });
                container.querySelectorAll(`.sa-pie-chip[data-chart="${ch}"]`).forEach(cp => cp.classList.toggle('active', cp.dataset.idx === idx));
            });
            node.addEventListener('mouseleave', () => {
                const ch = node.dataset.chart;
                container.querySelectorAll(`.sa-pie-slice[data-chart="${ch}"]`).forEach(sl => {
                    sl.classList.remove('dim');
                    sl.setAttribute('transform', `translate(${sl.dataset.base})`);
                });
                container.querySelectorAll(`.sa-pie-chip[data-chart="${ch}"]`).forEach(cp => cp.classList.remove('active'));
            });
        });
    },

    tenantLogoPath(path) {
        return /^\/?uploads\/tenant-logos\/[a-z0-9_-]+\.(?:png|jpe?g|webp)$/i.test(path || '') ? String(path).replace(/^\/+/, '') : '';
    },

    // --- 2. TENANTS MANAGEMENT ---
    async loadTenants() {
        const tbody = document.getElementById('tenants-table-body');
        if (tbody) {
            tbody.innerHTML = `<tr><td colspan="8" class="text-center py-6 text-slate-400"><i class="fas fa-spinner fa-spin mr-2"></i>${window.cnxT?window.cnxT('js.m_sa.e611aa0c','Đang tải dữ liệu...'):'Đang tải dữ liệu...'}</td></tr>`;
        }

        const kw = document.getElementById('tenant-search-input')?.value || '';
        const status = document.getElementById('tenant-filter-status')?.value || '';

        try {
            const url = `/api/super_admin?action=get_tenants&kw=${encodeURIComponent(kw)}&status=${encodeURIComponent(status)}`;
            const res = await fetch(url);
            const data = await res.json();

            if (data.success) {
                this.tenants = data.data || [];
                if (status !== 'deleted') {
                    const activeCount = this.tenants.filter(t => t.subscription_status !== 'deleted' && t.subscription_status !== 'suspended').length;
                    const hdrNodes = document.getElementById('hdr-active-nodes-badge');
                    if (hdrNodes) hdrNodes.textContent = `${activeCount} Nodes Bản Quyền Active`;
                    const sideBadge = document.getElementById('badge-total-tenants');
                    if (sideBadge) sideBadge.textContent = String(this.tenants.length);
                }
                const trashBadge = document.getElementById('badge-trash-tenants');
                if (trashBadge && typeof data.deleted_count !== 'undefined') trashBadge.innerText = data.deleted_count;
                const btnTrash = document.getElementById('btn-toggle-trash');
                if (btnTrash) {
                    const inTrash = (status === 'deleted');
                    btnTrash.classList.toggle('bg-rose-500/35', inTrash);
                    btnTrash.classList.toggle('text-white', inTrash);
                }
                this.renderTenantsTable(this.tenants);
            }
        } catch (err) {
            console.error('loadTenants error:', err);
        }
    },

    filterTenants() {
        clearTimeout(this._filterTimer);
        this._filterTimer = setTimeout(() => this.loadTenants(), 300);
    },

    classifyTenantGroup(t) {
        const code = String(t.tenant_code || '').toUpperCase().trim();
        if (/^DL[A-Z]{2}-\d{2}$/.test(code)) {
            const pfx = code.slice(0, 4);
            return { kind: 'chain', key: 'CHAIN:' + pfx, label: `🔗 Chuỗi Đại lý ${pfx}`, order: 2 };
        }
        if (/^[A-Z]{2}-\d{2}$/.test(code) && !code.startsWith('CN-') && !code.startsWith('DL-')) {
            const pfx = code.slice(0, 2);
            return { kind: 'chain', key: 'CHAIN:' + pfx, label: `🔗 Chuỗi CyberNexus ${pfx}`, order: 2 };
        }
        if (/^DL\d{2}-\d{2}$/.test(code) || Number(t.reseller_id || 0) > 0) {
            const dlCode = t.reseller_code || (/^DL\d{2}/.test(code) ? code.slice(0, 4) : 'DL');
            const dlLabel = t.reseller_name ? `${t.reseller_name} (${dlCode})` : dlCode;
            return { kind: 'reseller', key: 'DL:' + (t.reseller_id || dlCode), label: `🤝 Đại lý ${dlLabel}`, order: 1 };
        }
        return { kind: 'direct', key: 'DIRECT:CN', label: '🏢 CyberNexus Trực Tiếp', order: 0 };
    },

    renderTenantsTable(tenants) {
        const tbody = document.getElementById('tenants-table-body');
        if (!tbody) return;
        const gFilter = document.getElementById('tenant-group-filter')?.value || 'all';
        const groupMode = document.getElementById('tenant-group-mode')?.checked ?? true;
        const filtered = (tenants || []).filter(t => gFilter === 'all' || this.classifyTenantGroup(t).kind === gFilter);

        const mobBox = document.getElementById('sa-tenants-mobile');
        if (filtered.length === 0) {
            tbody.innerHTML = `<tr><td colspan="9" class="text-center py-8 text-slate-400">${window.cnxT?window.cnxT('js.m_sa.35af741c','Không tìm thấy cửa hàng nào phù hợp!'):'Không tìm thấy cửa hàng nào phù hợp!'}</td></tr>`;
            if (mobBox) mobBox.innerHTML = '<div class="sa-ios-list"><div class="p-6 text-center text-xs opacity-70">Không tìm thấy cửa hàng nào phù hợp.</div></div>';
            return;
        }
        if (mobBox) {
            const escM = s => String(s || '').replace(/[&<>"']/g, c => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
            mobBox.innerHTML = `<div class="sa-ios-list">${filtered.map(t => {
                const isSusp = t.subscription_status === 'suspended';
                const isDel = t.subscription_status === 'deleted';
                const badgeCls = isDel ? 'bad' : (isSusp ? 'bad' : (t.is_tunnel_online ? 'ok' : (t.days_left <= 7 ? 'warn' : 'info')));
                const badgeTxt = isDel ? 'Đã xóa' : (isSusp ? 'Tạm khóa' : (t.is_tunnel_online ? `Online${t.last_ping_latency_ms > 0 ? ' ' + t.last_ping_latency_ms + 'ms' : ''} ›` : (t.days_left <= 7 ? `Còn ${t.days_left}d ›` : 'Offline ›')));
                const exp = t.expire_date ? new Date(t.expire_date).toLocaleDateString('vi-VN') : '—';
                const lanIp = t.lan_ip || '—';
                const wanIp = t.wan_ip || t.last_check_ip || '—';
                const latNum = parseFloat(t.geo_lat);
                const lngNum = parseFloat(t.geo_lng);
                const hasGeo = Number.isFinite(latNum) && Number.isFinite(lngNum) && latNum !== 0 && lngNum !== 0;
                const geoTxt = hasGeo ? (t.geo_label || `${latNum.toFixed(3)}, ${lngNum.toFixed(3)}`) : 'Chưa định vị';
                const hwPill = t.machine_id ? '<span class="sa-mob-tel-pill ok">🔒 Đã khóa máy</span>' : '<span class="sa-mob-tel-pill warn">🔓 Chưa gắn máy</span>';
                const verTxt = t.app_version || t.ota_version ? `<span class="sa-mob-tel-pill">v${escM(t.app_version || t.ota_version)}</span>` : '';
                return `
                    <button type="button" onclick="SuperAdmin.openTenantMobileSheet(${t.id})" class="sa-ios-row">
                        <div class="min-w-0 flex-1">
                            <div class="sa-ios-title">${escM(t.tenant_code)} · ${escM(t.store_name)}</div>
                            <div class="sa-ios-sub">${escM(t.owner_name || '—')} · ${escM(t.plan_name || '')} · HSD ${escM(exp)}</div>
                            <div class="sa-mob-tel-row">
                                <span class="sa-mob-tel-pill">LAN: ${escM(lanIp)}</span>
                                <span class="sa-mob-tel-pill">WAN: ${escM(wanIp)}</span>
                                <span class="sa-mob-tel-pill">📍 ${escM(geoTxt)}</span>
                                ${hwPill}${verTxt}
                            </div>
                        </div>
                        <span class="sa-ios-badge ${badgeCls}">${badgeTxt}</span>
                    </button>`;
            }).join('')}</div>`;
        }

        const renderRow = (t, groupKeyAttr = '') => {
            const isSuspended = t.subscription_status === 'suspended';
            const expireDateFormatted = new Date(t.expire_date).toLocaleDateString('vi-VN');
            const logoPath = this.tenantLogoPath(t.logo_path);
            const lanIp = t.lan_ip || '—';
            const wanIp = t.wan_ip || t.last_check_ip || '—';
            const latNum = parseFloat(t.geo_lat);
            const lngNum = parseFloat(t.geo_lng);
            const hasGeo = Number.isFinite(latNum) && Number.isFinite(lngNum) && latNum !== 0 && lngNum !== 0;
            const geoLat = hasGeo ? latNum.toFixed(5) : '';
            const geoLng = hasGeo ? lngNum.toFixed(5) : '';
            const mapUrl = hasGeo ? `https://www.google.com/maps?q=${latNum},${lngNum}` : '';
            const isGps = (t.geo_source || 'ip') === 'gps';
            const geoText = hasGeo
                ? (t.geo_label ? t.geo_label : `${geoLat}, ${geoLng}`)
                : (window.cnxT?window.cnxT('js.m_sa.8da791db','Chưa định vị'):'Chưa định vị');

            return `
                <tr ${groupKeyAttr} class="hover:bg-white/5 transition-all">
                    <td class="py-2 px-2.5 font-mono font-bold text-sky-400 text-xs">${t.tenant_code}</td>
                    <td class="py-2 px-2.5">
                        <div class="flex items-center gap-2">
                            <span class="flex h-8 w-8 shrink-0 items-center justify-center overflow-hidden rounded-lg border border-white/10 bg-white/95 p-0.5">
                                ${logoPath ? `<img src="${logoPath}" alt="" class="h-full w-full object-contain">` : '<i class="fas fa-store text-xs text-slate-400"></i>'}
                            </span>
                            <div class="min-w-0">
                                <div class="flex items-center gap-1.5">
                                    <span id="tenant-dot-${t.id}" class="inline-block w-2.5 h-2.5 rounded-full shrink-0 ${t.is_tunnel_online ? 'bg-emerald-400 shadow-[0_0_8px_rgba(52,211,153,0.85)] animate-pulse' : 'bg-slate-500'}" title="${t.is_tunnel_online ? 'Đang Online qua kênh WAN' : (window.cnxT?window.cnxT('js.m_sa.bba36dd0','Offline / Chưa kết nối'):'Offline / Chưa kết nối')}"></span>
                                    <span class="font-bold text-white text-xs truncate max-w-[155px]" title="${t.store_name}">${t.store_name}</span>
                                </div>
                                <div id="tenant-presence-${t.id}" class="text-[10px] ${t.is_tunnel_online ? 'text-emerald-300' : 'text-slate-400'} truncate max-w-[165px]" title="IP: ${t.last_check_ip || 'N/A'} ${window.cnxT?window.cnxT('js.m_sa.ee8d8a22','| Lần cuối:'):'| Lần cuối:'} ${t.last_check_at || (window.cnxT?window.cnxT('js.m_sa.febea634','Chưa có'):'Chưa có')}">
                                    ${t.is_tunnel_online
                                        ? `Online${t.last_ping_latency_ms > 0 ? ` • ${t.last_ping_latency_ms}ms` : ''}`
                                        : (t.last_check_at ? `Offline • ${t.last_check_at}` : (window.cnxT?window.cnxT('js.m_sa.cd9aa117','Offline • Chưa kết nối'):'Offline • Chưa kết nối'))}
                                </div>
                                <div class="mt-0.5 flex items-center gap-1 flex-wrap">
                                    ${t.machine_id 
                                        ? `<span class="inline-flex items-center gap-1 text-[9px] px-1.5 py-0.2 rounded bg-emerald-500/15 text-emerald-300 border border-emerald-500/30 font-mono" title="Đã khóa phần cứng: ${t.machine_name || t.machine_id}"><i class="fas fa-desktop text-[8px]"></i> ${window.cnxT?window.cnxT('js.m_sa.acd4f700','Đã Khóa Máy'):'Đã Khóa Máy'}</span>` 
                                        : `<span class="inline-flex items-center gap-1 text-[9px] px-1.5 py-0.2 rounded bg-amber-500/15 text-amber-300 border border-amber-500/30 font-mono" title="Chưa kích hoạt trên máy nào"><i class="fas fa-unlock text-[8px]"></i> ${window.cnxT?window.cnxT('js.m_sa.bff22c5f','Chưa Gắn Máy'):'Chưa Gắn Máy'}</span>`
                                    }
                                </div>
                            </div>
                        </div>
                    </td>
                    <td class="py-2 px-2.5">
                        <div class="text-slate-200 font-semibold text-xs">${t.owner_name}</div>
                        <div class="text-[10px] text-sky-400 font-mono">${t.phone}</div>
                    </td>
                    <td class="py-2 px-2.5">
                        <div class="space-y-1 text-[10px]">
                            <div class="flex items-center gap-1.5 font-mono">
                                <span class="px-1 py-0.2 rounded bg-sky-500/15 text-sky-300 border border-sky-500/25 font-bold text-[9px] shrink-0">LAN</span>
                                <span id="tenant-lan-${t.id}" class="text-slate-200 truncate max-w-[120px]" title="IP Nội bộ LAN: ${lanIp}">${lanIp}</span>
                                ${lanIp !== '—' ? `<button type="button" onclick="SuperAdmin.copyIpText('${lanIp}', this)" class="text-slate-400 hover:text-sky-300 transition" title="Sao chép IP LAN"><i class="far fa-copy text-[9px]"></i></button>` : ''}
                            </div>
                            <div class="flex items-center gap-1.5 font-mono">
                                <span class="px-1 py-0.2 rounded bg-purple-500/15 text-purple-300 border border-purple-500/25 font-bold text-[9px] shrink-0">WAN</span>
                                <span id="tenant-wan-${t.id}" class="text-slate-300 truncate max-w-[120px]" title="IP Public WAN: ${wanIp}">${wanIp}</span>
                                ${wanIp !== '—' ? `<button type="button" onclick="SuperAdmin.copyIpText('${wanIp}', this)" class="text-slate-400 hover:text-purple-300 transition" title="Sao chép IP WAN"><i class="far fa-copy text-[9px]"></i></button>` : ''}
                            </div>
                            <div class="flex items-center gap-1">
                                ${hasGeo
                                    ? `<a href="${mapUrl}" target="_blank" rel="noopener" class="inline-flex items-center gap-1 text-emerald-300 hover:text-emerald-200 hover:underline truncate max-w-[155px]" title="Mở Google Maps (${geoLat}, ${geoLng}${window.cnxT?window.cnxT('js.m_sa.983cdebe',') • Nguồn:'):') • Nguồn:'} ${isGps ? 'GPS Chính Xác' : (window.cnxT?window.cnxT('js.m_sa.afb7f4e5','Ước lượng IP'):'Ước lượng IP')}">
                                        <i class="fas fa-location-dot text-rose-400 text-[10px] shrink-0"></i>
                                        <span class="truncate">${geoText}</span>
                                       </a>
                                       <span class="px-1 py-0.2 rounded text-[8px] font-bold ${isGps ? 'bg-emerald-500/20 text-emerald-300 border border-emerald-500/30' : 'bg-amber-500/15 text-amber-300 border border-amber-500/25'} shrink-0">${isGps ? 'GPS' : 'IP'}</span>`
                                    : `<span class="text-slate-500 inline-flex items-center gap-1"><i class="fas fa-location-dot text-[9px]"></i> ${window.cnxT?window.cnxT('js.m_sa.662a766d','Chưa có vị trí'):'Chưa có vị trí'}</span>`
                                }
                                <button type="button" onclick="SuperAdmin.promptStoreLocation(${t.id}, '${t.store_name.replace(/'/g, "\\'")}', '${geoLat}', '${geoLng}')" class="text-slate-400 hover:text-amber-300 ml-0.5 transition shrink-0" title="Ghim tọa độ Google Maps chính xác">
                                    <i class="fas fa-map-pin text-[9px]"></i>
                                </button>
                            </div>
                        </div>
                    </td>
                    <td class="py-2 px-2.5">
                        <span class="px-2 py-0.5 rounded-full text-[10px] font-bold bg-purple-500/20 text-purple-300 border border-purple-500/30 truncate inline-block max-w-[110px]" title="${t.plan_name}">
                            ${t.plan_name}
                        </span>
                    </td>
                    <td class="py-2 px-2.5">
                        <div class="font-mono text-xs ${t.days_left <= 7 ? 'text-amber-400 font-bold' : 'text-slate-300'}">${expireDateFormatted}</div>
                        <div class="text-[9px] ${t.days_left < 0 ? 'text-rose-400 font-bold' : (t.days_left <= 7 ? 'text-amber-400' : 'text-slate-500')}">
                            ${t.days_left < 0 ? `${window.cnxT?window.cnxT('js.m_sa.138cf3ad','Quá hạn'):'Quá hạn'} ${Math.abs(t.days_left)} ${window.cnxT?window.cnxT('ui.sa_html.span_0a0e7b6e','ngày'):'ngày'}` : `${window.cnxT?window.cnxT('js.m_sa.fe85fb32','Còn'):'Còn'} ${t.days_left} ${window.cnxT?window.cnxT('ui.sa_html.span_0a0e7b6e','ngày'):'ngày'}`}
                        </div>
                    </td>
                    <td class="py-2 px-2.5 text-center">
                        <button type="button" onclick="SuperAdmin.openModulePermissions(${t.id})" class="inline-flex items-center gap-1 px-2 py-0.5 rounded-lg bg-gradient-to-r from-purple-600/30 to-sky-600/30 hover:from-purple-600/50 hover:to-sky-600/50 text-purple-200 border border-purple-500/30 text-[10px] font-bold transition-all shadow-sm" title="Bấm để Cấp quyền Bật/Tắt module">
                            <i class="fas fa-sliders text-amber-400 text-[10px]"></i>
                            <span>${t.active_module_count}/${t.total_catalog_count}</span>
                        </button>
                    </td>
                    <td class="py-2 px-2.5 text-center">
                        <span class="inline-block px-2 py-0.5 rounded-full text-[9px] font-bold border bg-${t.badge_color}-500/20 text-${t.badge_color}-300 border-${t.badge_color}-500/30">
                            ${t.badge_status}
                        </span>
                        <div class="text-[9px] mt-1 font-semibold ${t.subscription_status === 'deleted' ? 'text-rose-300' : (t.workflow_stage === 'active' ? 'text-emerald-400' : (t.workflow_stage === 'trial' ? 'text-sky-300' : 'text-amber-300'))}">
                            ${t.subscription_status === 'deleted' ? ((window.cnxT?window.cnxT('js.m_sa.5fe077e8','Đã xóa: '):'Đã xóa: ') + (t.deleted_at || '')) : this.getWorkflowLabel(t)}
                        </div>
                        ${t.approval_status === 'pending_approval' ? `<div class="mt-1"><span class="inline-block px-2 py-0.5 rounded-full text-[9px] font-black bg-amber-500/20 text-amber-300 border border-amber-500/40">⏳ Chờ Duyệt Local</span></div>` : ''}
                    </td>
                    <td class="py-2 px-2.5 text-right whitespace-nowrap">
                        <div class="inline-flex items-center gap-1 justify-end">
                            ${t.subscription_status === 'deleted' ? `
                                <button type="button" onclick="SuperAdmin.openPackagesModal(${t.id})" class="inline-flex items-center gap-1 px-2.5 py-1 rounded-lg bg-amber-500/15 hover:bg-amber-500/30 text-amber-300 border border-amber-500/30 text-[11px] font-bold transition" title="Xem lại hồ sơ đã lưu">
                                    <i class="fas fa-folder-open text-[10px]"></i> <span>${window.cnxT?window.cnxT('js.m_sa.cf0d0280','Hồ Sơ'):'Hồ Sơ'}</span>
                                </button>
                                <button type="button" onclick="SuperAdmin.editTenant(${t.id})" class="inline-flex items-center gap-1 px-2.5 py-1 rounded-lg bg-slate-800 hover:bg-slate-700 text-slate-200 border border-white/10 text-[11px] font-bold transition" title="Xem lại thông tin quán">
                                    <i class="fas fa-eye text-[10px]"></i> <span>Xem</span>
                                </button>
                                <button type="button" onclick="SuperAdmin.restoreTenant(${t.id}, '${t.tenant_code}')" class="inline-flex items-center gap-1 px-2.5 py-1 rounded-lg bg-emerald-500/20 hover:bg-emerald-500/35 text-emerald-300 border border-emerald-500/40 text-[11px] font-bold transition" title="Khôi phục quán từ Thùng rác">
                                    <i class="fas fa-rotate-left text-[10px]"></i> <span>${window.cnxT?window.cnxT('js.m_sa.54dd8de7','Khôi Phục'):'Khôi Phục'}</span>
                                </button>
                            ` : (this.currentUser?.role === 'reseller' || this.currentRoleView === 'reseller') ? `
                            ${t.has_legal_package ? `
                                <a href="/api/reseller/download_legal?tenant_id=${t.id}" class="inline-flex items-center gap-1 px-2 py-1 rounded-lg bg-indigo-500/20 hover:bg-indigo-500/35 text-indigo-200 border border-indigo-400/40 text-[11px] font-bold transition shadow-sm" title="Tải Hồ Sơ Pháp Lý (VPS)">
                                    <i class="fas fa-file-contract text-[10px]"></i> <span>Hồ Sơ</span>
                                </a>
                            ` : ''}
                            ${t.has_release_package ? `
                                <a href="/api/reseller/download_package?tenant_id=${t.id}" class="inline-flex items-center gap-1 px-2.5 py-1 rounded-lg bg-emerald-500/20 hover:bg-emerald-500/35 text-emerald-300 border border-emerald-500/40 text-[11px] font-bold transition shadow-sm" title="Tải bộ cài POS 1-Click (.ZIP)">
                                    <i class="fas fa-download text-[10px]"></i> <span>Bộ Cài</span>
                                </a>
                            ` : `
                                <span class="inline-flex items-center gap-1 px-2 py-1 rounded-lg bg-amber-500/15 text-amber-300 border border-amber-500/30 text-[10px] font-semibold" title="Master Local đang đóng gói và đồng bộ lên VPS">
                                    <i class="fas fa-clock text-[10px]"></i> <span>Chờ Đóng Gói</span>
                                </span>
                            `}
                            <button type="button" onclick="SuperAdmin.openLicense(${t.id})" class="w-7 h-7 rounded-lg bg-purple-500/15 hover:bg-purple-500/30 text-purple-300 border border-purple-500/30 flex items-center justify-center text-[11px] transition" title="Xem License Key">
                                <i class="fas fa-key text-[10px]"></i>
                            </button>
                            <button type="button" onclick="SuperAdmin.resetHardwareLock(${t.id}, '${t.tenant_code}')" class="w-7 h-7 rounded-lg bg-sky-500/15 hover:bg-sky-500/30 text-sky-300 border border-sky-500/30 flex items-center justify-center text-[11px] transition" title="Mở khóa phần cứng">
                                <i class="fas fa-microchip text-[10px]"></i>
                            </button>
                            <button type="button" onclick="SuperAdmin.resetOwnerPin(${t.id}, '${t.tenant_code}')" class="w-7 h-7 rounded-lg bg-amber-500/15 hover:bg-amber-500/30 text-amber-300 border border-amber-500/30 flex items-center justify-center text-[11px] transition" title="Reset PIN 6 số mặc định">
                                <i class="fas fa-shield-halved text-[10px]"></i>
                            </button>
                            ` : `
                            ${(t.approval_status === 'pending_approval' && (!window.ClusterGuard || (ClusterGuard.state.node_role !== 'prod_primary' && ClusterGuard.state.node_role !== 'prod_edge'))) ? `
                                <button type="button" onclick="window.ClusterGuard && ClusterGuard.approveTenant(${t.id}, '${t.tenant_code}')" class="inline-flex items-center gap-1 px-2 py-1 rounded-lg bg-emerald-500/25 hover:bg-emerald-500/40 text-emerald-200 border border-emerald-400/50 text-[11px] font-black transition shadow-sm" title="Duyệt quán, tạo schema & tài khoản MySQL và đẩy lên VPS">
                                    <i class="fas fa-check-circle text-[10px]"></i> <span>Duyệt</span>
                                </button>
                            ` : ''}
                            <button type="button" onclick="SuperAdmin.checkStoreOnline(${t.id}, this)" class="w-7 h-7 rounded-lg bg-emerald-500/15 hover:bg-emerald-500/30 text-emerald-300 border border-emerald-500/30 flex items-center justify-center text-[11px] transition" title="Gọi kiểm tra Store Online ngay">
                                <i class="fas fa-satellite-dish text-[10px]"></i>
                            </button>
                            <button type="button" onclick="SuperAdmin.openPackagesModal(${t.id})" class="inline-flex items-center gap-1 px-2 py-1 rounded-lg bg-amber-500/15 hover:bg-amber-500/30 text-amber-300 border border-amber-500/30 text-[11px] font-bold transition shadow-sm" title="Quản lý Hồ sơ, Hợp đồng & Đóng gói">
                                <i class="fas fa-box-archive text-[10px]"></i>
                                <span>${window.cnxT?window.cnxT('js.m_sa_ext.ddba9df6','Gói'):'Gói'}</span>
                            </button>
                            <button type="button" onclick="SuperAdmin.openLicense(${t.id})" class="w-7 h-7 rounded-lg bg-purple-500/15 hover:bg-purple-500/30 text-purple-300 border border-purple-500/30 flex items-center justify-center text-[11px] transition" title="License & Khóa Máy">
                                <i class="fas fa-key text-[10px]"></i>
                            </button>
                            <button type="button" onclick="SuperAdmin.resetHardwareLock(${t.id}, '${t.tenant_code}')" class="w-7 h-7 rounded-lg bg-sky-500/15 hover:bg-sky-500/30 text-sky-300 border border-sky-500/30 flex items-center justify-center text-[11px] transition" title="Reset Machine ID">
                                <i class="fas fa-microchip text-[10px]"></i>
                            </button>
                            <button type="button" onclick="SuperAdmin.resetOwnerPin(${t.id}, '${t.tenant_code}')" class="w-7 h-7 rounded-lg bg-amber-500/15 hover:bg-amber-500/30 text-amber-300 border border-amber-500/30 flex items-center justify-center text-[11px] transition" title="Reset PIN 6 số mặc định & gửi file về Control Center quán">
                                <i class="fas fa-shield-halved text-[10px]"></i>
                            </button>
                            <button type="button" onclick="SuperAdmin.openQuickExtend(${t.id}, '${t.store_name}', '${t.plan_name}', '${t.expire_date}')" class="w-7 h-7 rounded-lg bg-emerald-500/15 hover:bg-emerald-500/30 text-emerald-300 border border-emerald-500/30 flex items-center justify-center text-[11px] transition" title="Gia hạn gói">
                                <i class="fas fa-calendar-plus text-[10px]"></i>
                            </button>
                            <button type="button" onclick="SuperAdmin.toggleTenantStatus(${t.id}, '${isSuspended ? 'active' : 'suspended'}')" class="w-7 h-7 rounded-lg bg-slate-800 hover:bg-slate-700 text-${isSuspended ? 'emerald' : 'rose'}-400 border border-white/10 flex items-center justify-center text-[11px] transition" title="${isSuspended ? 'Mở khóa' : (window.cnxT?window.cnxT('js.m_sa_ext.0d6c7f3c','Tạm khóa'):'Tạm khóa')}">
                                <i class="fas fa-${isSuspended ? 'unlock' : 'lock'} text-[10px]"></i>
                            </button>
                            <button type="button" onclick="SuperAdmin.editTenant(${t.id})" class="w-7 h-7 rounded-lg bg-slate-800 hover:bg-slate-700 text-slate-300 border border-white/10 flex items-center justify-center text-[11px] transition" title="Chỉnh sửa">
                                <i class="fas fa-pen text-[10px]"></i>
                            </button>
                            <button type="button" onclick="SuperAdmin.softDeleteTenant(${t.id}, '${t.tenant_code}')" class="w-7 h-7 rounded-lg bg-rose-500/15 hover:bg-rose-500/35 text-rose-400 border border-rose-500/30 flex items-center justify-center text-[11px] transition" title="Chuyển quán vào Thùng rác (Trash)">
                                <i class="fas fa-trash text-[10px]"></i>
                            </button>
                            `}
                        </div>
                    </td>
                </tr>
            `;
        };

        if (!groupMode) {
            tbody.innerHTML = filtered.map(t => renderRow(t)).join('');
            return;
        }
        const groups = new Map();
        filtered.forEach(t => {
            const g = this.classifyTenantGroup(t);
            if (!groups.has(g.key)) groups.set(g.key, { ...g, items: [] });
            groups.get(g.key).items.push(t);
        });
        const sortedGroups = [...groups.values()].sort((a, b) => a.order - b.order || a.key.localeCompare(b.key));
        this._collapsedGroups = this._collapsedGroups || {};
        tbody.innerHTML = sortedGroups.map(g => {
            const collapsed = !!this._collapsedGroups[g.key];
            const onlineCnt = g.items.filter(x => x.is_tunnel_online).length;
            const hdr = `
                <tr onclick="SuperAdmin.toggleTenantGroup('${g.key}')" class="bg-slate-900/90 hover:bg-slate-800/90 cursor-pointer border-y border-white/10">
                    <td colspan="9" class="py-2 px-3">
                        <div class="flex items-center justify-between">
                            <div class="flex items-center gap-2 text-xs font-bold text-sky-200">
                                <i class="fas fa-chevron-${collapsed ? 'right' : 'down'} text-[10px] text-slate-400"></i>
                                <span>${g.label}</span>
                                <span class="px-2 py-0.5 rounded-full text-[10px] bg-sky-500/20 text-sky-300 border border-sky-500/30 font-mono">${g.items.length} quán</span>
                                ${onlineCnt > 0 ? `<span class="px-2 py-0.5 rounded-full text-[10px] bg-emerald-500/20 text-emerald-300 border border-emerald-500/30 font-mono">${onlineCnt} online</span>` : ''}
                            </div>
                        </div>
                    </td>
                </tr>
            `;
            if (collapsed) return hdr;
            return hdr + g.items.map(t => renderRow(t)).join('');
        }).join('');
    },

    closeMobileActionSheet() {
        document.getElementById('sa-mob-action-sheet')?.classList.remove('open');
    },

    openTenantMobileSheet(tid) {
        const t = (this.tenants || []).find(x => Number(x.id) === Number(tid));
        if (!t) return;
        const sh = document.getElementById('sa-mob-action-sheet');
        if (!sh) return;
        document.getElementById('sa-asheet-title').textContent = `${t.tenant_code} · ${t.store_name}`;
        const exp = t.expire_date ? new Date(t.expire_date).toLocaleDateString('vi-VN') : '—';
        document.getElementById('sa-asheet-sub').textContent = `${t.plan_name || ''} · ${t.active_module_count || 0}/${t.total_catalog_count || 18} module · HSD ${exp}`;
        const isSusp = t.subscription_status === 'suspended';
        const isDel = t.subscription_status === 'deleted';
        const grid = document.getElementById('sa-asheet-grid');
        if (isDel) {
            grid.innerHTML = `
                <button type="button" class="sa-asheet-btn primary" onclick="SuperAdmin.closeMobileActionSheet();SuperAdmin.restoreTenant(${t.id}, '${String(t.tenant_code).replace(/'/g, '')}')"><i class="fas fa-rotate-left"></i>Khôi phục quán</button>
                <button type="button" class="sa-asheet-btn" onclick="SuperAdmin.closeMobileActionSheet();SuperAdmin.openPackagesModal(${t.id})"><i class="fas fa-folder-open"></i>Hồ sơ</button>
                <button type="button" class="sa-asheet-btn" onclick="SuperAdmin.closeMobileActionSheet();SuperAdmin.editTenant(${t.id})"><i class="fas fa-eye"></i>Xem</button>`;
        } else {
            const safeName = String(t.store_name || '').replace(/'/g, "\\'");
            const safePlan = String(t.plan_name || '').replace(/'/g, "\\'");
            const safeExp = String(t.expire_date || '').replace(/'/g, "\\'");
            const safeTc = String(t.tenant_code || '').replace(/'/g, "\\'");
            grid.innerHTML = `
                <button type="button" class="sa-asheet-btn primary" onclick="SuperAdmin.closeMobileActionSheet();SuperAdmin.checkStoreOnline(${t.id}, null)"><i class="fas fa-satellite-dish"></i>Kiểm tra Online ngay</button>
                <button type="button" class="sa-asheet-btn" onclick="SuperAdmin.closeMobileActionSheet();SuperAdmin.openQuickExtend(${t.id}, '${safeName}', '${safePlan}', '${safeExp}')"><i class="fas fa-calendar-plus"></i>Gia hạn gói</button>
                <button type="button" class="sa-asheet-btn" onclick="SuperAdmin.closeMobileActionSheet();SuperAdmin.openModulePermissions(${t.id})"><i class="fas fa-sliders"></i>Module</button>
                <button type="button" class="sa-asheet-btn" onclick="SuperAdmin.closeMobileActionSheet();SuperAdmin.openLicense(${t.id})"><i class="fas fa-key"></i>License Key</button>
                <button type="button" class="sa-asheet-btn" onclick="SuperAdmin.closeMobileActionSheet();SuperAdmin.openPackagesModal(${t.id})"><i class="fas fa-box-archive"></i>Hồ sơ &amp; Gói</button>
                <button type="button" class="sa-asheet-btn" onclick="SuperAdmin.closeMobileActionSheet();SuperAdmin.editTenant(${t.id})"><i class="fas fa-pen"></i>Chỉnh sửa</button>
                <button type="button" class="sa-asheet-btn" onclick="SuperAdmin.closeMobileActionSheet();SuperAdmin.promptStoreLocation(${t.id}, '${safeName}', '${t.geo_lat || ''}', '${t.geo_lng || ''}')"><i class="fas fa-map-pin"></i>Vị trí Maps</button>
                <button type="button" class="sa-asheet-btn" onclick="SuperAdmin.closeMobileActionSheet();SuperAdmin.resetHardwareLock(${t.id}, '${safeTc}')"><i class="fas fa-microchip"></i>Mở khóa máy</button>
                <button type="button" class="sa-asheet-btn" onclick="SuperAdmin.closeMobileActionSheet();SuperAdmin.resetOwnerPin(${t.id}, '${safeTc}')"><i class="fas fa-shield-halved"></i>Reset PIN 6 số</button>
                <button type="button" class="sa-asheet-btn danger" onclick="SuperAdmin.closeMobileActionSheet();SuperAdmin.toggleTenantStatus(${t.id}, '${isSusp ? 'active' : 'suspended'}')"><i class="fas fa-${isSusp ? 'unlock' : 'lock'}"></i>${isSusp ? 'Mở khóa quán' : 'Tạm khóa quán'}</button>`;
        }
        sh.classList.add('open');
    },

    openResellerMobileSheet(rid) {
        const r = (this.resellers || []).find(x => Number(x.id) === Number(rid));
        if (!r) return;
        const sh = document.getElementById('sa-mob-action-sheet');
        if (!sh) return;
        document.getElementById('sa-asheet-title').textContent = `${r.reseller_code} · ${r.company_name}`;
        document.getElementById('sa-asheet-sub').textContent = `Ví: ${Number(r.wallet_balance || 0).toLocaleString('vi-VN')}đ · CK ${r.discount_percent || 0}% · ${r.total_tenants ?? r.tenants_count ?? 0} quán`;
        const safeComp = String(r.company_name || '').replace(/'/g, "\\'");
        const safeCode = String(r.reseller_code || '').replace(/'/g, "\\'");
        const grid = document.getElementById('sa-asheet-grid');
        grid.innerHTML = `
            <button type="button" class="sa-asheet-btn primary" onclick="SuperAdmin.closeMobileActionSheet();SuperAdmin.openDepositModal(${r.id}, '${safeComp}', ${Number(r.wallet_balance || 0)})"><i class="fas fa-wallet"></i>Nạp tiền Ví</button>
            <button type="button" class="sa-asheet-btn" onclick="SuperAdmin.closeMobileActionSheet();SuperAdmin.openResellerIssueLicenseModal()"><i class="fas fa-key"></i>Cấp Key quán</button>
            <button type="button" class="sa-asheet-btn" onclick="SuperAdmin.closeMobileActionSheet();SuperAdmin.openWalletLogsModal(${r.id}, '${safeComp}')"><i class="fas fa-history"></i>Sao kê Ví</button>
            <button type="button" class="sa-asheet-btn" onclick="SuperAdmin.closeMobileActionSheet();SuperAdmin.editReseller(${JSON.stringify(r).replace(/"/g, '&quot;')})"><i class="fas fa-pen"></i>Sửa đại lý</button>
            <button type="button" class="sa-asheet-btn" onclick="SuperAdmin.closeMobileActionSheet();SuperAdmin.toggleResellerHaas(${r.id}, ${Number(r.allow_haas_quote) === 1 ? 'false' : 'true'})"><i class="fas fa-calculator"></i>${Number(r.allow_haas_quote) === 1 ? 'Tắt Báo giá HaaS' : 'Bật Báo giá HaaS'}</button>
            <button type="button" class="sa-asheet-btn danger" onclick="SuperAdmin.closeMobileActionSheet();SuperAdmin.resetReseller2fa(${r.id}, '${safeCode}')"><i class="fas fa-shield-alt"></i>Reset 2FA Đại lý</button>`;
        sh.classList.add('open');
    },

    toggleTenantGroup(key) {
        this._collapsedGroups = this._collapsedGroups || {};
        this._collapsedGroups[key] = !this._collapsedGroups[key];
        this.renderTenantsTable(this.tenants || []);
    },

    copyIpText(text, btn) {
        navigator.clipboard?.writeText(text).then(() => {
            if (btn) {
                const orig = btn.innerHTML;
                btn.innerHTML = '<i class="fas fa-check text-emerald-400 text-[9px]"></i>';
                setTimeout(() => { btn.innerHTML = orig; }, 1200);
            }
        });
    },

    async promptStoreLocation(tenantId, storeName, curLat, curLng) {
        const defVal = (curLat && curLng) ? `${curLat}, ${curLng}` : '';
        const input = prompt(
            `Ghim vị trí Google Maps chính xác cho "${storeName}":\n` +
            `${window.cnxT?window.cnxT('js.m_sa.f0f7d46f','- Nhập tọa độ dạng: 10.85063, 106.77191\\n'):'- Nhập tọa độ dạng: 10.85063, 106.77191\\n'}` +
            `${window.cnxT?window.cnxT('js.m_sa.49c97c42','- Hoặc dán trực tiếp link Google Maps (có chứa @lat,lng):'):'- Hoặc dán trực tiếp link Google Maps (có chứa @lat,lng):'}`,
            defVal
        );
        if (!input || !input.trim()) return;
        let lat = 0, lng = 0;
        const atMatch = input.match(/@(-?\d+\.\d+),\s*(-?\d+\.\d+)/);
        const qMatch = input.match(/(-?\d+\.\d+)\s*,\s*(-?\d+\.\d+)/);
        if (atMatch) {
            lat = parseFloat(atMatch[1]);
            lng = parseFloat(atMatch[2]);
        } else if (qMatch) {
            lat = parseFloat(qMatch[1]);
            lng = parseFloat(qMatch[2]);
        }
        if (!lat || !lng || isNaN(lat) || isNaN(lng)) {
            alert((window.cnxT?window.cnxT('js.m_sa.27fe5c8d','Không nhận diện được tọa độ (lat, lng). Ví dụ đúng: 10.85063, 106.77191'):'Không nhận diện được tọa độ (lat, lng). Ví dụ đúng: 10.85063, 106.77191'));
            return;
        }
        const label = prompt((window.cnxT?window.cnxT('js.m_sa.e5a14547','Tên địa điểm hiển thị ngắn gọn (VD: Thủ Đức, TP.HCM):'):'Tên địa điểm hiển thị ngắn gọn (VD: Thủ Đức, TP.HCM):'), '') || '';
        try {
            const res = await fetch('/api/super_admin?action=update_store_location', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ tenant_id: tenantId, geo_lat: lat, geo_lng: lng, geo_label: label.trim() })
            });
            const data = await res.json();
            alert(data.message || (window.cnxT?window.cnxT('js.m_sa.df8624a2','Đã cập nhật vị trí!'):'Đã cập nhật vị trí!'));
            await this.loadTenants();
        } catch (e) {
            alert((window.cnxT?window.cnxT('js.m_sa.99e92054','Lỗi cập nhật vị trí: '):'Lỗi cập nhật vị trí: ') + e.message);
        }
    },

    async checkStoreOnline(tenantId, btnEl) {
        const origHtml = btnEl ? btnEl.innerHTML : '';
        if (btnEl) {
            btnEl.disabled = true;
            btnEl.innerHTML = '<i class="fas fa-spinner fa-spin text-[10px]"></i>';
        }
        try {
            const res = await fetch(`/api/super_admin?action=check_store_online&tenant_id=${tenantId}`);
            const data = await res.json();
            const tObj = (this.tenants || []).find(x => Number(x.id) === Number(tenantId));
            if (tObj) {
                tObj.is_tunnel_online = !!data.online;
                tObj.last_ping_latency_ms = data.latency_ms || 0;
                if (data.last_check_at) tObj.last_check_at = data.last_check_at;
                if (data.last_check_ip) tObj.last_check_ip = data.last_check_ip;
            }
            this.showToast(data.online ? `🟢 Quán đang Online (${data.latency_ms || 0}ms)` : `⚪ Quán đang Offline`, data.online ? 'success' : 'info');
            const dot = document.getElementById(`tenant-dot-${tenantId}`);
            const info = document.getElementById(`tenant-presence-${tenantId}`);
            if (dot && info) {
                if (data.online) {
                    dot.className = 'inline-block w-2.5 h-2.5 rounded-full shrink-0 bg-emerald-400 shadow-[0_0_8px_rgba(52,211,153,0.85)] animate-pulse';
                    const rt = data.runtime || {};
                    const extra = rt.active_orders !== undefined ? ` • ${rt.active_orders} ${window.cnxT?window.cnxT('js.m_sa.61abc818','đơn'):'đơn'}` : '';
                    info.className = 'text-[10px] text-emerald-300 truncate max-w-[165px]';
                    info.textContent = `Online • ${data.latency_ms}ms${extra}`;
                    info.title = `IP: ${data.last_check_ip || 'N/A'} ${window.cnxT?window.cnxT('js.m_sa.e3be84e7','| Phản hồi:'):'| Phản hồi:'} ${data.latency_ms}ms | Check: ${data.last_check_at || (window.cnxT?window.cnxT('js.m_sa.300f9719','vừa xong'):'vừa xong')}`;
                } else {
                    dot.className = 'inline-block w-2.5 h-2.5 rounded-full shrink-0 bg-slate-500';
                    info.className = 'text-[10px] text-slate-400 truncate max-w-[165px]';
                    info.textContent = data.last_check_at ? `Offline • ${data.last_check_at}` : (window.cnxT?window.cnxT('js.m_sa.43e1ebb0','Offline • Không phản hồi'):'Offline • Không phản hồi');
                    info.title = data.reason || (window.cnxT?window.cnxT('js.m_sa.5ee92596','Store đang tắt hoặc mất mạng'):'Store đang tắt hoặc mất mạng');
                }
            }
            const t = this.tenants.find(x => x.id === tenantId);
            const needRowRefresh = !!(data.online && t && (!t.machine_id || !t.lan_ip || !t.wan_ip));
            if (t) {
                t.is_tunnel_online = !!data.online;
                t.last_ping_latency_ms = data.latency_ms || -1;
                if (data.last_check_at) t.last_check_at = data.last_check_at;
            }
            if (needRowRefresh) {
                this.loadTenants();
            } else {
                this.renderTenantsTable(this.tenants || []);
            }
        } catch (err) {
            alert((window.cnxT?window.cnxT('js.m_sa.905e39da','Lỗi kiểm tra Store: '):'Lỗi kiểm tra Store: ') + err.message);
        } finally {
            if (btnEl) {
                btnEl.disabled = false;
                btnEl.innerHTML = origHtml;
            }
        }
    },

    async checkAllStoresOnline(btnEl) {
        const origHtml = btnEl ? btnEl.innerHTML : '';
        if (btnEl) {
            btnEl.disabled = true;
            btnEl.innerHTML = (window.cnxT?window.cnxT('js.m_sa.2021f2f6','<i class="fas fa-spinner fa-spin"></i> <span>Đang kiểm tra...</span>'):'<i class="fas fa-spinner fa-spin"></i> <span>Đang kiểm tra...</span>');
        }
        try {
            const res = await fetch('/api/super_admin?action=check_store_online');
            const data = await res.json();
            if (data.success && Array.isArray(data.results)) {
                let onCount = 0;
                data.results.forEach(r => {
                    if (r.online) onCount++;
                    const tObj = (this.tenants || []).find(x => Number(x.id) === Number(r.tenant_id));
                    if (tObj) {
                        tObj.is_tunnel_online = !!r.online;
                        tObj.last_ping_latency_ms = r.latency_ms || 0;
                        if (r.last_check_at) tObj.last_check_at = r.last_check_at;
                        if (r.last_check_ip) tObj.last_check_ip = r.last_check_ip;
                    }
                    const dot = document.getElementById(`tenant-dot-${r.tenant_id}`);
                    const info = document.getElementById(`tenant-presence-${r.tenant_id}`);
                    if (dot && info) {
                        if (r.online) {
                            dot.className = 'inline-block w-2.5 h-2.5 rounded-full shrink-0 bg-emerald-400 shadow-[0_0_8px_rgba(52,211,153,0.85)] animate-pulse';
                            info.className = 'text-[10px] text-emerald-300 truncate max-w-[165px]';
                            info.textContent = `Online • ${r.latency_ms}ms`;
                        } else {
                            dot.className = 'inline-block w-2.5 h-2.5 rounded-full shrink-0 bg-slate-500';
                            info.className = 'text-[10px] text-slate-400 truncate max-w-[165px]';
                            info.textContent = r.last_check_at ? `Offline • ${r.last_check_at}` : 'Offline';
                        }
                    }
                });
                this.renderTenantsTable(this.tenants || []);
                this.showToast(`${window.cnxT?window.cnxT('js.m_sa.24959ae8','Hoàn tất kiểm tra'):'Hoàn tất kiểm tra'} ${data.results.length} ${window.cnxT?window.cnxT('js.m_sa.9ca85ba1','cửa hàng:'):'cửa hàng:'} ${onCount} Online • ${data.results.length - onCount} Offline`, onCount > 0 ? 'success' : 'info');
            }
        } catch (err) {
            this.showToast((window.cnxT?window.cnxT('js.m_sa.e2bdf558','Lỗi kiểm tra toàn bộ Store: '):'Lỗi kiểm tra toàn bộ Store: ') + err.message, 'error');
        } finally {
            if (btnEl) {
                btnEl.disabled = false;
                btnEl.innerHTML = origHtml;
            }
        }
    },

    async retryStorePackage(tenantId) {
        if (!confirm((window.cnxT?window.cnxT('js.m_sa.4f581775','Chỉ thử lại sau khi kiểm tra thư mục gói và nhật ký trên máy chủ. Tiếp tục?'):'Chỉ thử lại sau khi kiểm tra thư mục gói và nhật ký trên máy chủ. Tiếp tục?'))) return;
        try {
            const res = await fetch('/api/super_admin?action=retry_store_package', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ tenant_id: tenantId })
            });
            const data = await res.json();
            alert(data.message || (window.cnxT?window.cnxT('js.m_sa.69eff4d7','Không thể tạo gói quán.'):'Không thể tạo gói quán.'));
            await this.loadTenants();
        } catch (err) {
            alert((window.cnxT?window.cnxT('js.m_sa.a0fdb15b','Lỗi kết nối máy chủ; kiểm tra trạng thái trước khi thử lại.'):'Lỗi kết nối máy chủ; kiểm tra trạng thái trước khi thử lại.'));
        }
    },

    // --- 3. MODULE PERMISSIONS MATRIX (ON / OFF SWITCHES) ---
    async openModulePermissions(tenantId) {
        try {
            const res = await fetch(`/api/super_admin?action=get_tenant_detail&id=${tenantId}`);
            const data = await res.json();
            if (!data.success) {
                alert(data.message || (window.cnxT?window.cnxT('js.m_sa.cb0821f4','Lỗi tải dữ liệu'):'Lỗi tải dữ liệu'));
                return;
            }

            this.currentTenantInModal = data.tenant;
            const t = data.tenant;

            document.getElementById('modal-perm-store-name').innerText = t.store_name;
            document.getElementById('modal-perm-code').innerText = t.tenant_code;
            document.getElementById('modal-perm-plan').innerText = t.plan_name;
            document.getElementById('modal-perm-expire').innerText = new Date(t.expire_date).toLocaleDateString('vi-VN');

            this.renderModuleMatrix(tenantId, data.modules || []);
            this.openModal('modal-module-permissions');

        } catch (err) {
            console.error('openModulePermissions error:', err);
        }
    },

    _permModulesCache: [],
    _permTenantId: 0,

    // Phân loại thương mại 3 cột chuẩn: Cơ Bản | Nâng Cao | Cao Cấp (AI)
    _permTierDefs: [
        {
            id: 'basic',
            title: 'Cơ Bản',
            subtitle: 'Gói cố định cho 1 quán cơ bản vận hành trơn tru',
            icon: 'fa-store',
            accent: '#10b981',
            headBg: 'linear-gradient(135deg, rgba(16,185,129,0.18), rgba(14,165,233,0.10))',
            pillBg: 'rgba(16,185,129,0.20)',
            pillBorder: 'rgba(16,185,129,0.45)',
            pillColor: '#6ee7b7',
            codes: ['pos_core', 'vietqr_payment', 'qr_customer_order', 'staff_shifts', 'advanced_reports', 'cloud_sync_backup']
        },
        {
            id: 'addon',
            title: 'Nâng Cao',
            subtitle: 'Module nâng cao & mở rộng tính phí (Add-on)',
            icon: 'fa-gem',
            accent: '#f59e0b',
            headBg: 'linear-gradient(135deg, rgba(245,158,11,0.18), rgba(99,102,241,0.12))',
            pillBg: 'rgba(245,158,11,0.20)',
            pillBorder: 'rgba(245,158,11,0.45)',
            pillColor: '#fcd34d',
            codes: ['kitchen_kds', 'mod_payos_payment', 'mod_card_payment', 'qr_table_order', 'inventory_recipes', 'promo_voucher_engine', 'staff_kpi', 'finance_reports']
        },
        {
            id: 'ai',
            title: 'Cao Cấp',
            subtitle: 'Module AI thông minh & Giải pháp hạ tầng cao cấp',
            icon: 'fa-wand-magic-sparkles',
            accent: '#d946ef',
            headBg: 'linear-gradient(135deg, rgba(217,70,239,0.20), rgba(168,85,247,0.12))',
            pillBg: 'rgba(217,70,239,0.20)',
            pillBorder: 'rgba(217,70,239,0.45)',
            pillColor: '#f0abfc',
            codes: ['ai_invoice_ocr', 'advertising_promotions', 'mod_media_stream', 'mod_network_qos']
        }
    ],

    _getModuleTierId(m) {
        const code = String(m.code || '').trim();
        for (const t of this._permTierDefs) {
            if (t.codes.includes(code)) return t.id;
        }
        if (/^ai_|_ai$/i.test(code) || /\bAI\b/.test(String(m.name || '') + ' ' + String(m.badge || ''))) return 'ai';
        if (m.addon) return 'addon';
        return 'basic';
    },

    renderModuleMatrix(tenantId, modules) {
        this._permTenantId = tenantId;
        this._permModulesCache = Array.isArray(modules) ? modules.map(m => ({ ...m })) : [];
        const searchEl = document.getElementById('modal-perm-search');
        const stEl = document.getElementById('modal-perm-state-filter');
        if (searchEl) searchEl.value = '';
        if (stEl) stEl.value = 'all';
        this.applyModuleFilters();
    },

    _refreshModuleSummaryHeader() {
        const list = this._permModulesCache || [];
        let onCnt = 0, offCnt = 0, blkCnt = 0;
        const tierCounts = { basic: { on: 0, total: 0 }, addon: { on: 0, total: 0 }, ai: { on: 0, total: 0 } };
        list.forEach(m => {
            const blk = Boolean(m.is_blocked || m.state === 'BLOCKED');
            const on = Boolean(m.is_enabled) && !blk;
            if (blk) blkCnt++;
            else if (on) onCnt++;
            else offCnt++;
            const tid = this._getModuleTierId(m);
            if (tierCounts[tid]) {
                tierCounts[tid].total++;
                if (on) tierCounts[tid].on++;
            }
        });
        const pills = document.getElementById('modal-perm-summary-pills');
        if (pills) {
            pills.innerHTML = `
                <span class="px-2 py-0.5 rounded-full text-[10px] font-bold bg-emerald-500/20 text-emerald-300 border border-emerald-500/35 sa-perm-nowrap">ON: ${onCnt}/${list.length}</span>
                ${offCnt > 0 ? `<span class="px-2 py-0.5 rounded-full text-[10px] font-bold bg-slate-800 text-slate-300 border border-white/10 sa-perm-nowrap">OFF: ${offCnt}</span>` : ''}
                ${blkCnt > 0 ? `<span class="px-2 py-0.5 rounded-full text-[10px] font-bold bg-rose-500/20 text-rose-300 border border-rose-500/35 sa-perm-nowrap">BLOCK: ${blkCnt}</span>` : ''}
            `;
        }
        Object.entries(tierCounts).forEach(([tid, c]) => {
            const el = document.getElementById(`sa-col-count-${tid}`);
            if (el) el.textContent = `${c.on}/${c.total} ON`;
        });
    },

    applyModuleFilters() {
        const container = document.getElementById('modal-perm-matrix-container');
        if (!container) return;

        const tenantId = this._permTenantId;
        const allMods = this._permModulesCache || [];
        this._refreshModuleSummaryHeader();

        const q = (document.getElementById('modal-perm-search')?.value || '').trim().toLowerCase();
        const stFilter = document.getElementById('modal-perm-state-filter')?.value || 'all';

        const colsHtml = this._permTierDefs.map(tier => {
            const tierAll = allMods
                .filter(m => this._getModuleTierId(m) === tier.id)
                .sort((a, b) => {
                    const ia = tier.codes.indexOf(a.code);
                    const ib = tier.codes.indexOf(b.code);
                    return (ia === -1 ? 999 : ia) - (ib === -1 ? 999 : ib);
                });

            const onTotal = tierAll.filter(x => Boolean(x.is_enabled) && !(x.is_blocked || x.state === 'BLOCKED')).length;

            const visible = tierAll.filter(m => {
                const isBlocked = Boolean(m.is_blocked || m.state === 'BLOCKED');
                const isEnabled = Boolean(m.is_enabled) && !isBlocked;
                if (stFilter === 'on' && !isEnabled) return false;
                if (stFilter === 'off' && (isEnabled || isBlocked)) return false;
                if (stFilter === 'blocked' && !isBlocked) return false;
                if (q) {
                    const hay = `${m.name || ''} ${m.code || ''} ${m.desc || ''} ${m.badge || ''} ${tier.title}`.toLowerCase();
                    if (!hay.includes(q)) return false;
                }
                return true;
            });

            const cardsHtml = visible.length ? visible.map(m => {
                const isBlocked = Boolean(m.is_blocked || m.state === 'BLOCKED');
                const isEnabled = Boolean(m.is_enabled) && !isBlocked;
                const stateStr = isBlocked ? 'BLOCK' : (isEnabled ? 'ON' : 'OFF');
                const stateColor = isBlocked ? 'text-rose-400' : (isEnabled ? 'text-emerald-400' : 'text-slate-500');
                const pricePill = (m.addon && (m.price_month || 0) > 0)
                    ? `<span class="px-1.5 py-0.5 rounded text-[9.5px] font-mono font-bold text-amber-300 bg-amber-500/15 border border-amber-500/30 sa-perm-nowrap">+${(m.price_month || 0).toLocaleString('vi-VN')}đ/th</span>`
                    : (tier.id === 'addon'
                        ? `<span class="px-1.5 py-0.5 rounded text-[9.5px] font-bold text-amber-300 bg-amber-500/15 border border-amber-500/30 sa-perm-nowrap">💎 Tính phí</span>`
                        : (tier.id === 'ai'
                            ? `<span class="px-1.5 py-0.5 rounded text-[9.5px] font-bold text-fuchsia-300 bg-fuchsia-500/15 border border-fuchsia-500/35 sa-perm-nowrap">${/ai_|advertising/.test(m.code) ? '✨ AI Pro' : '👑 Cao Cấp'}</span>`
                            : ''));

                const cardFeeHtml = m.code === 'mod_card_payment' ? `
                    <div class="mt-2 pt-2 border-t border-slate-700/60 flex flex-wrap items-center gap-1.5 text-[10.5px]">
                        <span class="text-indigo-300 font-semibold sa-perm-nowrap"><i class="fas fa-percent mr-0.5"></i>Phí thẻ:</span>
                        <input id="input-card-fee-${tenantId}" type="number" step="0.1" min="0" max="20" value="${Number(m.card_fee_percent ?? 0)}" class="w-14 px-1.5 py-0.5 rounded bg-slate-900 border border-indigo-500/40 text-white font-mono text-[11px] text-right" />
                        <span class="text-slate-400">%</span>
                        <button type="button" onclick="SuperAdmin.saveMasterCardFee(${tenantId})" class="px-2 py-0.5 rounded-md bg-indigo-500/20 hover:bg-indigo-500/35 text-indigo-300 border border-indigo-500/40 font-bold text-[10px] cursor-pointer">Lưu</button>
                    </div>
                ` : '';

                const reqList = Array.isArray(m.requires) && m.requires.length ? m.requires.join(', ') : '';

                return `
                <div id="module-row-${m.code}" class="sa-perm-card ${isEnabled ? 'is-enabled' : 'is-disabled'} ${isBlocked ? 'is-blocked' : ''}">
                    <div style="display:flex;align-items:flex-start;justify-content:space-between;gap:8px;">
                        <div style="display:flex;align-items:flex-start;gap:9px;min-width:0;flex:1;">
                            <div class="w-8 h-8 rounded-lg bg-${m.badge_color}-500/20 border border-${m.badge_color}-500/35 flex items-center justify-center text-${m.badge_color}-300 text-xs shrink-0 mt-0.5">
                                <i class="fas ${m.icon}"></i>
                            </div>
                            <div class="min-w-0" style="flex:1;">
                                <div class="font-bold text-[12.5px] text-white leading-snug">${m.name}</div>
                                <div style="display:flex;align-items:center;gap:5px;flex-wrap:wrap;margin-top:4px;">
                                    <span class="px-1.5 py-0.5 rounded text-[9px] font-bold uppercase bg-${m.badge_color}-500/20 text-${m.badge_color}-300 border border-${m.badge_color}-500/30 sa-perm-nowrap">${m.badge}</span>
                                    ${pricePill}
                                    <code class="text-[9.5px] text-slate-500 font-mono sa-perm-nowrap">${m.code}</code>
                                </div>
                            </div>
                        </div>
                        <div style="display:flex;align-items:center;gap:6px;flex-shrink:0;">
                            <span id="badge-toggle-label-${m.code}" class="text-[10px] font-mono font-black ${stateColor} sa-perm-nowrap">${stateStr}</span>
                            <label class="sa-module-switch" title="${m.required ? 'Module bắt buộc' : (isEnabled ? 'Tắt module' : 'Bật module')}">
                                <input id="module-switch-${m.code}" type="checkbox" role="switch" aria-label="Bật hoặc tắt ${m.name}" onchange="SuperAdmin.toggleSingleModule(${tenantId}, '${m.code}', this.checked, this)" class="sa-module-switch__input" ${isEnabled ? 'checked' : ''} ${m.required ? 'disabled' : ''} />
                                <span class="sa-module-switch__track" aria-hidden="true"><span class="sa-module-switch__thumb"></span></span>
                            </label>
                        </div>
                    </div>
                    <div class="text-[11px] text-slate-400 mt-2 leading-relaxed">${m.desc}</div>
                    ${cardFeeHtml}
                    ${!m.required ? `
                    <div class="mt-2 pt-1.5 border-t border-white/5" style="display:flex;align-items:center;justify-content:space-between;gap:8px;">
                        <span class="text-[10px] text-slate-500 truncate" title="${reqList ? 'Yêu cầu: ' + reqList : 'Hoạt động độc lập'}">
                            ${reqList ? `<i class="fas fa-link text-[9px] mr-1 text-slate-600"></i>Yêu cầu: <span class="font-mono text-slate-400">${reqList}</span>` : '<i class="fas fa-circle-check text-[9px] mr-1 text-slate-600"></i>Độc lập'}
                        </span>
                        <button id="btn-block-mod-${m.code}" type="button" onclick="SuperAdmin.toggleBlockModule(${tenantId}, '${m.code}')" title="${isBlocked ? 'Bỏ khóa (Unblock) module này' : 'Khóa cưỡng chế (BLOCK) module này từ Master'}" class="px-2 py-0.5 rounded-md text-[10px] font-bold border transition cursor-pointer sa-perm-nowrap ${isBlocked ? 'bg-rose-600 text-white border-rose-400' : 'bg-slate-800/80 text-slate-400 border-slate-700 hover:text-rose-300 hover:border-rose-500/40'}">
                            <i class="fas fa-ban mr-0.5"></i>${isBlocked ? 'ĐÃ BLOCK' : 'BLOCK'}
                        </button>
                    </div>
                    ` : `
                    <div class="mt-2 pt-1.5 border-t border-white/5 text-[10px] text-emerald-400/80 font-semibold">
                        <i class="fas fa-shield-halved mr-1"></i>Module nền tảng bắt buộc luôn bật
                    </div>
                    `}
                </div>`;
            }).join('') : `<div class="text-center py-8 text-slate-500 text-[11px] italic">Không có module khớp bộ lọc trong nhóm này.</div>`;

            return `
                <section class="sa-perm-col" style="border-top: 3px solid ${tier.accent};">
                    <div class="sa-perm-col-head" style="background: ${tier.headBg};">
                        <div style="display:flex;align-items:center;gap:10px;min-width:0;">
                            <div style="width:34px;height:34px;border-radius:10px;background:${tier.pillBg};border:1px solid ${tier.pillBorder};color:${tier.pillColor};display:flex;align-items:center;justify-content:center;flex-shrink:0;font-size:14px;">
                                <i class="fas ${tier.icon}"></i>
                            </div>
                            <div class="min-w-0">
                                <div class="font-black text-[13px] uppercase tracking-wide text-white">${tier.title}</div>
                                <div class="text-[10.5px] text-slate-300/80 leading-tight mt-0.5">${tier.subtitle}</div>
                            </div>
                        </div>
                        <span id="sa-col-count-${tier.id}" class="sa-perm-nowrap" style="padding:3px 9px;border-radius:999px;font-size:10.5px;font-weight:800;font-family:monospace;background:${tier.pillBg};border:1px solid ${tier.pillBorder};color:${tier.pillColor};">
                            ${onTotal}/${tierAll.length} ON
                        </span>
                    </div>
                    <div class="sa-perm-col-body custom-scrollbar">${cardsHtml}</div>
                </section>
            `;
        }).join('');

        container.innerHTML = `<div class="sa-perm-3col">${colsHtml}</div>`;
    },

    setModuleToggleState(moduleCode, isEnabled, isBlocked = false) {
        const cached = (this._permModulesCache || []).find(x => x.code === moduleCode);
        if (cached) {
            cached.is_enabled = Boolean(isEnabled && !isBlocked);
            cached.is_blocked = Boolean(isBlocked);
            cached.state = isBlocked ? 'BLOCKED' : (isEnabled ? 'ON' : 'OFF');
        }
        this._refreshModuleSummaryHeader();
        const label = document.getElementById(`badge-toggle-label-${moduleCode}`);
        if (label) {
            label.textContent = isBlocked ? 'BLOCK' : (isEnabled ? 'ON' : 'OFF');
            label.className = `text-[10px] font-mono font-black ${isBlocked ? 'text-rose-400' : (isEnabled ? 'text-emerald-400' : 'text-slate-500')} sa-perm-nowrap`;
        }

        const switchInput = document.getElementById(`module-switch-${moduleCode}`);
        if (switchInput) {
            switchInput.checked = Boolean(isEnabled && !isBlocked);
            if (switchInput.parentElement) {
                switchInput.parentElement.title = isEnabled ? 'Tắt module' : (window.cnxT?window.cnxT('js.m_sa.7476d7c0','Bật module'):'Bật module');
            }
        }

        const blockBtn = document.getElementById(`btn-block-mod-${moduleCode}`);
        if (blockBtn) {
            blockBtn.className = `px-2 py-0.5 rounded-md text-[10px] font-bold border transition cursor-pointer sa-perm-nowrap ${isBlocked ? 'bg-rose-600 text-white border-rose-400' : 'bg-slate-800/80 text-slate-400 border-slate-700 hover:text-rose-300 hover:border-rose-500/40'}`;
            blockBtn.innerHTML = `<i class="fas fa-ban mr-0.5"></i>${isBlocked ? 'ĐÃ BLOCK' : 'BLOCK'}`;
        }

        const row = document.getElementById(`module-row-${moduleCode}`);
        if (row) {
            row.classList.toggle('is-enabled', Boolean(isEnabled && !isBlocked));
            row.classList.toggle('is-disabled', !isEnabled || isBlocked);
            row.classList.toggle('is-blocked', Boolean(isBlocked));
        }
    },

    async toggleBlockModule(tenantId, moduleCode) {
        const label = document.getElementById(`badge-toggle-label-${moduleCode}`);
        const lblText = label ? label.textContent.trim() : '';
        const currentlyBlocked = lblText === 'BLOCKED' || lblText === 'BLOCK';
        const nextState = currentlyBlocked ? 'OFF' : 'BLOCKED';

        try {
            const res = await fetch('/api/super_admin?action=toggle_module', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({
                    tenant_id: tenantId,
                    module_code: moduleCode,
                    state: nextState,
                    blocked: nextState === 'BLOCKED' ? 1 : 0,
                    enabled: 0
                })
            });
            const data = await res.json();
            if (!res.ok || !data.success) {
                throw new Error(data.message || (window.cnxT?window.cnxT('js.m_sa.ccc6a321','Không thể cập nhật trạng thái BLOCK module.'):'Không thể cập nhật trạng thái BLOCK module.'));
            }
            this.setModuleToggleState(moduleCode, false, nextState === 'BLOCKED');
            this.loadTenants();
        } catch (err) {
            alert(err.message || (window.cnxT?window.cnxT('js.m_sa.39909e42','Lỗi kết nối máy chủ khi khóa module.'):'Lỗi kết nối máy chủ khi khóa module.'));
        }
    },

    async saveMasterCardFee(tenantId) {
        const input = document.getElementById(`input-card-fee-${tenantId}`);
        const feeVal = parseFloat(input?.value || '0') || 0;
        try {
            const res = await fetch('/api/super_admin?action=save_card_fee', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({
                    tenant_id: tenantId,
                    card_fee_percent: feeVal
                })
            });
            const data = await res.json();
            alert(data.message || (window.cnxT?window.cnxT('js.m_sa.e9da3926','Đã lưu cấu hình phí giao dịch thẻ!'):'Đã lưu cấu hình phí giao dịch thẻ!'));
        } catch (err) {
            alert((window.cnxT?window.cnxT('js.m_sa.b64584c0','Lỗi kết nối khi lưu phí giao dịch thẻ.'):'Lỗi kết nối khi lưu phí giao dịch thẻ.'));
        }
    },

    async toggleSingleModule(tenantId, moduleCode, isChecked, input) {
        const switchInput = input || document.getElementById(`module-switch-${moduleCode}`);
        if (switchInput) switchInput.disabled = true;
        this.setModuleToggleState(moduleCode, isChecked, false);

        try {
            const res = await fetch('/api/super_admin?action=toggle_module', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({
                    tenant_id: tenantId,
                    module_code: moduleCode,
                    state: isChecked ? 'ON' : 'OFF',
                    blocked: 0,
                    enabled: isChecked ? 1 : 0
                })
            });
            const data = await res.json();
            if (!res.ok || !data.success) {
                throw new Error(data.message || (window.cnxT?window.cnxT('js.m_sa.fac177a9','Không thể cập nhật quyền module.'):'Không thể cập nhật quyền module.'));
            }
            this.loadTenants();
        } catch (err) {
            console.error('toggleSingleModule error:', err);
            if (switchInput) switchInput.checked = !isChecked;
            this.setModuleToggleState(moduleCode, !isChecked);
            alert(err.message || (window.cnxT?window.cnxT('js.m_sa.f9d0f6f4','Không thể kết nối để cập nhật quyền module.'):'Không thể kết nối để cập nhật quyền module.'));
        } finally {
            if (switchInput) switchInput.disabled = false;
        }
    },

    async setAllModules(mode) {
        if (!this.currentTenantInModal) return;
        const tenantId = this.currentTenantInModal.id;

        try {
            const res = await fetch('/api/super_admin?action=set_all_modules', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ tenant_id: tenantId, mode: mode })
            });
            const data = await res.json();
            if (data.success) {
                // Refresh modal
                this.openModulePermissions(tenantId);
                this.loadTenants();
            } else {
                alert(data.message);
            }
        } catch (err) {
            console.error('setAllModules error:', err);
        }
    },

    // --- 4. QUICK EXTEND MODAL & BILLING ---
    openQuickExtend(tenantId, storeName, planName, currentExpire) {
        document.getElementById('extend-tenant-id').value = tenantId;
        document.getElementById('extend-store-name').innerText = storeName;
        document.getElementById('extend-plan-name').innerText = planName;
        document.getElementById('extend-current-expire').innerText = new Date(currentExpire).toLocaleDateString('vi-VN');

        this.calculateExtendFee();
        this.openModal('modal-quick-extend');
    },

    calculateExtendFee() {
        const duration = parseInt(document.getElementById('extend-duration')?.value || 12);
        const amountInput = document.getElementById('extend-amount');
        if (!amountInput) return;

        // Bảng giá mặc định
        let fee = 3990000; // 1 năm Pro Max
        if (duration === 1) fee = 399000;
        else if (duration === 3) fee = 1100000;
        else if (duration === 6) fee = 2100000;
        else if (duration === 12) fee = 3990000;
        else if (duration >= 999) fee = 9990000;

        amountInput.value = fee;
    },

    async submitQuickExtend(e) {
        e.preventDefault();
        const payload = {
            tenant_id: parseInt(document.getElementById('extend-tenant-id').value),
            duration_months: parseInt(document.getElementById('extend-duration').value),
            amount: parseFloat(document.getElementById('extend-amount').value),
            payment_method: document.getElementById('extend-payment-method').value,
            note: document.getElementById('extend-note').value
        };

        try {
            const res = await fetch('/api/super_admin?action=quick_extend', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify(payload)
            });
            const data = await res.json();
            if (data.success) {
                alert(data.message);
                this.closeModal('modal-quick-extend');
                this.loadTenants();
                this.loadDashboard();
            } else {
                alert(data.message || (window.cnxT?window.cnxT('js.m_sa.df927415','Lỗi gia hạn'):'Lỗi gia hạn'));
            }
        } catch (err) {
            alert((window.cnxT?window.cnxT('js.m_sa.26ee0245','Lỗi kết nối máy chủ'):'Lỗi kết nối máy chủ'));
        }
    },

    // --- GIẤY PHÉP SỐ & KHÓA PHẦN CỨNG (License Key, Node-Lock) ---
    currentLicenseTenantId: null,

    async licApi(action, body) {
        const opt = body ? { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body) } : {};
        const url = 'api/super_admin?action=' + action;
        const res = await fetch(url, opt);
        return res.json();
    },

    async openLicense(tenantId) {
        this.currentLicenseTenantId = tenantId;
        const esc = s => String(s ?? '').replace(/[&<>"']/g, c => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
        try {
            const [ov, tl] = await Promise.all([
                this.licApi('license_overview'),
                this.licApi('get_tenant_license&tenant_id=' + tenantId)
            ]);
            if (!tl.success) { 
                alert(tl.message || (window.cnxT?window.cnxT('js.m_sa.b768c673','Lỗi tải thông tin giấy phép'):'Lỗi tải thông tin giấy phép')); 
                return; 
            }
            const o = ov.data || {}, d = tl.data || {};

            // Cập nhật thông tin lên Modal
            const elStore = document.getElementById('lic-store-name');
            if (elStore) elStore.textContent = `${window.cnxT?window.cnxT('ui.sa_html.span_10d06664','Cửa hàng:'):'Cửa hàng:'} ${d.store_name || '--'}`;

            const elKey = document.getElementById('lic-key-display');
            if (elKey) elKey.textContent = d.license_key || (window.cnxT?window.cnxT('js.m_sa.80fc267a','LIC-CHƯA-CẤP-MÃ'):'LIC-CHƯA-CẤP-MÃ');

            // Trạng thái Node-Lock
            const elNodeStatus = document.getElementById('lic-node-status');
            const elMachineId = document.getElementById('lic-machine-id');
            const elMachineName = document.getElementById('lic-machine-name');
            const elMachineBound = document.getElementById('lic-machine-bound');
            const elLastCheck = document.getElementById('lic-last-check');
            const btnReset = document.getElementById('btn-lic-reset-machine');

            if (d.machine_id && d.machine_id.trim() !== '') {
                if (elNodeStatus) {
                    elNodeStatus.className = 'px-2 py-0.5 rounded-full text-[10px] font-bold bg-emerald-500/20 text-emerald-300 border border-emerald-500/30 flex items-center gap-1.5';
                    elNodeStatus.innerHTML = (window.cnxT?window.cnxT('js.m_sa.e764f2b4','<span class="w-1.5 h-1.5 rounded-full bg-emerald-400 animate-pulse"></span>ĐÃ KHÓA PHẦN CỨNG'):'<span class="w-1.5 h-1.5 rounded-full bg-emerald-400 animate-pulse"></span>ĐÃ KHÓA PHẦN CỨNG');
                }
                if (elMachineId) {
                    elMachineId.textContent = d.machine_id;
                    elMachineId.className = 'font-mono font-bold text-emerald-300 truncate max-w-[280px]';
                }
                if (elMachineName) elMachineName.textContent = d.machine_name || (window.cnxT?window.cnxT('js.m_sa.341733e8','PC Quán POS'):'PC Quán POS');
                if (elMachineBound) elMachineBound.textContent = d.machine_bound_at || '—';
                if (btnReset) {
                    btnReset.disabled = false;
                    btnReset.classList.remove('opacity-40', 'cursor-not-allowed');
                }
            } else {
                if (elNodeStatus) {
                    elNodeStatus.className = 'px-2 py-0.5 rounded-full text-[10px] font-bold bg-amber-500/20 text-amber-300 border border-amber-500/30 flex items-center gap-1.5';
                    elNodeStatus.innerHTML = (window.cnxT?window.cnxT('js.m_sa.0b7b8ad7','<i class="fas fa-unlock text-[9px]"></i>CHƯA GẮN MÁY (Sẵn sàng kích hoạt)'):'<i class="fas fa-unlock text-[9px]"></i>CHƯA GẮN MÁY (Sẵn sàng kích hoạt)');
                }
                if (elMachineId) {
                    elMachineId.textContent = (window.cnxT?window.cnxT('js.m_sa.04837457','(Chưa kích hoạt trên máy nào)'):'(Chưa kích hoạt trên máy nào)');
                    elMachineId.className = 'font-mono text-amber-300/80 truncate max-w-[280px] italic';
                }
                if (elMachineName) elMachineName.textContent = '—';
                if (elMachineBound) elMachineBound.textContent = '—';
                if (btnReset) {
                    btnReset.disabled = true;
                    btnReset.classList.add('opacity-40', 'cursor-not-allowed');
                }
            }

            if (elLastCheck) {
                if (d.last_check_at) {
                    elLastCheck.textContent = `${d.last_check_at} (IP: ${d.last_check_ip || 'LAN/WAN'})`;
                } else {
                    elLastCheck.textContent = (window.cnxT?window.cnxT('ui.sa_html.span_d36f5dad','Chưa lần nào'):'Chưa lần nào');
                }
            }

            const elGrace = document.getElementById('lic-grace-input');
            if (elGrace) elGrace.value = o.grace_days ?? 7;

            this.openModal('modal-tenant-license');
        } catch (err) {
            console.error('openLicense error:', err);
            alert((window.cnxT?window.cnxT('js.m_sa.26ee0245','Lỗi kết nối máy chủ'):'Lỗi kết nối máy chủ'));
        }
    },

    copyLicenseKey() {
        const elKey = document.getElementById('lic-key-display');
        const text = elKey ? elKey.textContent.trim() : '';
        if (!text) return;
        if (navigator.clipboard) {
            navigator.clipboard.writeText(text);
        }
        const btnText = document.getElementById('btn-lic-copy-text');
        if (btnText) {
            const original = btnText.textContent;
            btnText.innerHTML = (window.cnxT?window.cnxT('js.m_sa.59567cfa','<i class="fas fa-check text-emerald-400"></i> Đã chép!'):'<i class="fas fa-check text-emerald-400"></i> Đã chép!');
            setTimeout(() => { btnText.textContent = original; }, 2000);
        }
    },

    async doResetMachine() {
        if (!this.currentLicenseTenantId) return;
        if (!confirm((window.cnxT?window.cnxT('js.m_sa.b29869a8','Bạn có chắc chắn muốn GỠ KHÓA PHẦN CỨNG cho cửa hàng này?\n\nSau khi gỡ, mã máy cũ sẽ bị hủy liên kết và quán có thể mở ứng dụng trên máy tính mới để kích hoạt lại.'):'Bạn có chắc chắn muốn GỠ KHÓA PHẦN CỨNG cho cửa hàng này?\n\nSau khi gỡ, mã máy cũ sẽ bị hủy liên kết và quán có thể mở ứng dụng trên máy tính mới để kích hoạt lại.'))) return;
        try {
            const r = await this.licApi('reset_machine', { tenant_id: this.currentLicenseTenantId });
            alert(r.message || (window.cnxT?window.cnxT('js.m_sa.06d919ff','Đã gỡ liên kết phần cứng thành công!'):'Đã gỡ liên kết phần cứng thành công!'));
            this.openLicense(this.currentLicenseTenantId);
            this.loadTenants();
        } catch (e) {
            alert((window.cnxT?window.cnxT('js.m_sa.656450bb','Lỗi gỡ khóa phần cứng: '):'Lỗi gỡ khóa phần cứng: ') + e.message);
        }
    },

    async doRegenerateKey() {
        if (!this.currentLicenseTenantId) return;
        if (!confirm((window.cnxT?window.cnxT('js.m_sa.480299cc','CẢNH BÁO NGUY HIỂM:\nCấp mã License Key MỚI sẽ THU HỒI key cũ ngay lập tức!\n\nQuán sẽ không thể đồng bộ cho đến khi nhập mã key mới này. Bạn có muốn tiếp tục?'):'CẢNH BÁO NGUY HIỂM:\nCấp mã License Key MỚI sẽ THU HỒI key cũ ngay lập tức!\n\nQuán sẽ không thể đồng bộ cho đến khi nhập mã key mới này. Bạn có muốn tiếp tục?'))) return;
        try {
            const r = await this.licApi('regenerate_license_key', { tenant_id: this.currentLicenseTenantId });
            alert(r.message + (r.license_key ? (window.cnxT?window.cnxT('js.m_sa.579f5578','\n\nMã mới: '):'\n\nMã mới: ') + r.license_key : ''));
            this.openLicense(this.currentLicenseTenantId);
            this.loadTenants();
        } catch (e) {
            alert((window.cnxT?window.cnxT('js.m_sa.8f5793a7','Lỗi cấp lại mã license: '):'Lỗi cấp lại mã license: ') + e.message);
        }
    },

    async saveGraceDays() {
        const input = document.getElementById('lic-grace-input');
        const val = parseInt(input?.value || '7', 10);
        try {
            const r = await this.licApi('license_save_grace', { grace_days: val });
            alert(r.message || (window.cnxT?window.cnxT('js.m_sa.4f22b05d','Đã lưu cấu hình thời gian ân hạn offline!'):'Đã lưu cấu hình thời gian ân hạn offline!'));
        } catch (e) {
            alert((window.cnxT?window.cnxT('js.m_sa.0e06219d','Lỗi lưu ân hạn: '):'Lỗi lưu ân hạn: ') + e.message);
        }
    },
    async toggleTenantStatus(tenantId, newStatus) {
        const confirmMsg = newStatus === 'suspended' 
            ? 'Bạn có chắc chắn muốn TẠM KHÓA cửa hàng này? Khi bị khóa, khách hàng sẽ không thể truy cập các module bán hàng!' 
            : (window.cnxT?window.cnxT('js.m_sa.0d4d30a8','Mở khóa và cho phép cửa hàng hoạt động bình thường?'):'Mở khóa và cho phép cửa hàng hoạt động bình thường?');

        if (!confirm(confirmMsg)) return;

        try {
            const res = await fetch('/api/super_admin?action=toggle_status', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ tenant_id: tenantId, status: newStatus })
            });
            const data = await res.json();
            if (data.success) {
                this.loadTenants();
                this.loadDashboard();
            } else {
                alert(data.message);
            }
        } catch (err) {
            alert((window.cnxT?window.cnxT('js.m_sa.b30e5784','Lỗi máy chủ'):'Lỗi máy chủ'));
        }
    },

    // --- 5. ADD / EDIT TENANT FORM ---
    openNewTenantModal() {
        this.logoProcessingGeneration++;
        this.logoProcessing = null;
        this.pendingTenantLogo = null;
        document.getElementById('form-tenant-logo').disabled = false;
        document.getElementById('tenant-modal-title').innerText = (window.cnxT?window.cnxT('ui.sa_html.h3_e26e2990','Thêm Cửa Hàng / Khách Hàng Mới'):'Thêm Cửa Hàng / Khách Hàng Mới');
        document.getElementById('form-tenant-id').value = '0';
        const code = document.getElementById('form-tenant-code');
        code.value = '';
        code.readOnly = false;
        if (code.dataset.central === '1') {
            code.required = true;
            code.pattern = '[a-z0-9]+(?:-[a-z0-9]+)*';
            code.maxLength = 32;
        }
        document.getElementById('form-tenant-store-name').value = '';
        document.getElementById('form-tenant-owner-name').value = '';
        document.getElementById('form-tenant-rep-role').value = (window.cnxT?window.cnxT('js.m_sa.524269de','Chủ hộ kinh doanh'):'Chủ hộ kinh doanh');
        document.getElementById('form-tenant-legal-entity').value = '';
        document.getElementById('form-tenant-tax-id').value = '';
        document.getElementById('form-tenant-phone').value = '';
        document.getElementById('form-tenant-email').value = '';
        document.getElementById('form-tenant-address').value = '';
        document.getElementById('form-tenant-billing-address').value = '';
        document.getElementById('form-tenant-note').value = '';
        const smWrap = document.getElementById('form-tenant-start-mode-wrap');
        const smEl = document.getElementById('form-tenant-start-mode');
        if (smWrap) smWrap.style.display = '';
        if (smEl) smEl.value = 'standard';
        document.getElementById('form-tenant-logo').value = '';
        document.getElementById('form-tenant-remove-logo').checked = false;
        this.setTenantLogoPreview('');

        // Mặc định hết hạn 1 năm sau
        const nextYear = new Date();
        nextYear.setFullYear(nextYear.getFullYear() + 1);
        document.getElementById('form-tenant-expire-date').value = nextYear.toISOString().split('T')[0];

        this.populatePlanSelect();
        this._tenantCodeManual = false;
        this.populateResellerSelect(0).then(() => this.refreshTenantCodeSuggestions(true));
        this.refreshTenantCodeSuggestions(true);
        const sBtn = document.getElementById('btn-suggest-tenant-code');
        if (sBtn) sBtn.style.display = '';
        this.openModal('modal-tenant-form');
    },

    editTenant(id) {
        const t = this.tenants.find(x => x.id === id);
        if (!t) return;

        this.logoProcessingGeneration++;
        this.logoProcessing = null;
        this.pendingTenantLogo = null;
        document.getElementById('form-tenant-logo').disabled = false;
        document.getElementById('tenant-modal-title').innerText = `${window.cnxT?window.cnxT('js.m_sa.7a187d55','Chỉnh Sửa Thông Tin:'):'Chỉnh Sửa Thông Tin:'} ${t.store_name}`;
        document.getElementById('form-tenant-id').value = t.id;
        const code = document.getElementById('form-tenant-code');
        code.value = t.tenant_code;
        code.readOnly = true;
        code.required = false;
        code.removeAttribute('pattern');
        document.getElementById('form-tenant-store-name').value = t.store_name;
        document.getElementById('form-tenant-owner-name').value = t.owner_name;
        document.getElementById('form-tenant-rep-role').value = t.representative_role || (window.cnxT?window.cnxT('js.m_sa.524269de','Chủ hộ kinh doanh'):'Chủ hộ kinh doanh');
        document.getElementById('form-tenant-legal-entity').value = t.legal_entity_name || '';
        document.getElementById('form-tenant-tax-id').value = t.tax_id_or_cccd || '';
        document.getElementById('form-tenant-phone').value = t.phone;
        document.getElementById('form-tenant-email').value = t.email || '';
        document.getElementById('form-tenant-address').value = t.address || '';
        document.getElementById('form-tenant-billing-address').value = t.billing_address || t.address || '';
        const smWrap = document.getElementById('form-tenant-start-mode-wrap');
        if (smWrap) smWrap.style.display = 'none';
        document.getElementById('form-tenant-expire-date').value = t.expire_date;
        document.getElementById('form-tenant-note').value = t.note || '';
        document.getElementById('form-tenant-logo').value = '';
        document.getElementById('form-tenant-remove-logo').checked = false;
        this.setTenantLogoPreview(this.tenantLogoPath(t.logo_path));

        this.populatePlanSelect(t.plan_id);
        this.populateResellerSelect(t.reseller_id || 0);
        const sw = document.getElementById('tenant-code-suggest-wrap');
        const sBtn = document.getElementById('btn-suggest-tenant-code');
        if (sw) sw.innerHTML = '';
        if (sBtn) sBtn.style.display = 'none';
        this.openModal('modal-tenant-form');
    },

    async populateResellerSelect(selectedRid = 0) {
        const sel = document.getElementById('form-tenant-reseller');
        if (!sel) return;
        if (!Array.isArray(this.resellers) || !this.resellers.length) {
            try {
                const res = await fetch('api/super_admin?action=get_resellers');
                const data = await res.json();
                if (data && data.success) {
                    this.resellers = data.resellers || data.data || [];
                }
            } catch (_) {}
        }
        const opts = ['<option value="0">CyberNexus OS</option>'];
        (this.resellers || []).forEach(r => {
            const name = r.company_name || r.contact_name || r.reseller_code || ('Đại lý #' + r.id);
            const code = r.reseller_code ? ` (${r.reseller_code})` : '';
            opts.push(`<option value="${Number(r.id)}">${name}${code}</option>`);
        });
        sel.innerHTML = opts.join('');
        sel.value = String(Number(selectedRid) || 0);
    },

    // --- AUTO-SUGGEST TENANT CODE (Rule Section 9: CN-xx / AA-xx / DLxx-yy / DLAA-yy) ---
    _extractStoreInitials(storeName) {
        const clean = String(storeName || '')
            .normalize('NFD').replace(/[\u0300-\u036f]/g, '')
            .replace(/đ/g, 'd').replace(/Đ/g, 'D')
            .toUpperCase()
            .replace(/[^A-Z0-9\s]/g, ' ')
            .trim();
        if (!clean) return '';
        const words = clean.split(/\s+/).filter(Boolean);
        if (words.length >= 2) {
            return (words[0][0] + words[1][0]).replace(/[^A-Z]/g, '');
        }
        return words[0].replace(/[^A-Z]/g, '').slice(0, 2);
    },

    _nextCodeWithPrefix(prefix, isLower) {
        const existing = new Set((this.tenants || []).map(t => String(t.tenant_code || '').trim().toUpperCase()));
        const rx = new RegExp('^' + prefix.replace(/[-/\\^$*+?.()|[\]{}]/g, '\\$&') + '-(\\d+)$', 'i');
        let maxN = 0;
        existing.forEach(c => {
            const m = c.match(rx);
            if (m) maxN = Math.max(maxN, parseInt(m[1], 10) || 0);
        });
        let n = maxN + 1;
        let cand = `${prefix}-${String(n).padStart(2, '0')}`;
        while (existing.has(cand.toUpperCase())) {
            n += 1;
            cand = `${prefix}-${String(n).padStart(2, '0')}`;
        }
        return isLower ? cand.toLowerCase() : cand.toUpperCase();
    },

    buildTenantCodeSuggestions() {
        const codeEl = document.getElementById('form-tenant-code');
        const isLower = Boolean(codeEl && codeEl.dataset.central === '1');
        const rid = parseInt(document.getElementById('form-tenant-reseller')?.value || '0', 10) || 0;
        const storeName = document.getElementById('form-tenant-store-name')?.value || '';
        const initials = this._extractStoreInitials(storeName);

        const reseller = rid > 0 ? (this.resellers || []).find(r => Number(r.id) === rid) : null;
        const rCode = reseller ? String(reseller.reseller_code || `DL${String(reseller.id).padStart(2, '0')}`).toUpperCase().replace(/[^A-Z0-9]/g, '') : '';

        const out = [];
        if (rid > 0 && rCode) {
            out.push({ code: this._nextCodeWithPrefix(rCode, isLower), label: 'Theo đại lý' });
            if (initials.length >= 2) {
                out.push({ code: this._nextCodeWithPrefix('DL' + initials, isLower), label: 'Chuỗi ĐL' });
            }
        } else {
            out.push({ code: this._nextCodeWithPrefix('CN', isLower), label: 'Trực tiếp' });
            if (initials.length >= 2) {
                out.push({ code: this._nextCodeWithPrefix(initials, isLower), label: 'Theo tên quán' });
            }
        }
        return out;
    },

    refreshTenantCodeSuggestions(forceFill = false) {
        const idVal = parseInt(document.getElementById('form-tenant-id')?.value || '0', 10) || 0;
        const wrap = document.getElementById('tenant-code-suggest-wrap');
        const codeEl = document.getElementById('form-tenant-code');
        if (!wrap || !codeEl || idVal > 0 || codeEl.readOnly) return;

        const list = this.buildTenantCodeSuggestions();
        if ((forceFill || !this._tenantCodeManual || !codeEl.value.trim()) && list.length) {
            codeEl.value = list[0].code;
        }
        wrap.innerHTML = `<span class="text-[10px]" style="color:var(--sa-muted)">Gợi ý:</span>` + list.map(item =>
            `<button type="button" onclick="SuperAdmin.pickSuggestedTenantCode('${item.code}')" class="px-2 py-0.5 rounded-full text-[10.5px] font-mono font-bold cursor-pointer" style="background:var(--sa-accent-soft);color:var(--sa-accent-text);border:1px solid transparent" title="${item.label}">${item.code}</button>`
        ).join('');
    },

    pickSuggestedTenantCode(val) {
        const codeEl = document.getElementById('form-tenant-code');
        if (!codeEl || codeEl.readOnly) return;
        codeEl.value = val;
        this._tenantCodeManual = true;
    },

    applySuggestedTenantCode(forceFill = false) {
        this._tenantCodeManual = false;
        this.refreshTenantCodeSuggestions(forceFill);
    },

    populatePlanSelect(selectedPlanId = 1) {
        const select = document.getElementById('form-tenant-plan');
        if (!select) return;

        select.innerHTML = this.plans.map(p => `
            <option value="${p.id}" ${p.id === selectedPlanId ? 'selected' : ''}>
                ${p.name} (${(p.price_year || 0).toLocaleString('vi-VN')} đ/năm)
            </option>
        `).join('');
    },

    setTenantLogoPreview(src) {
        const image = document.getElementById('form-tenant-logo-preview');
        const placeholder = document.getElementById('form-tenant-logo-placeholder');
        if (!image || !placeholder) return;
        image.classList.toggle('hidden', !src);
        placeholder.classList.toggle('hidden', Boolean(src));
        if (src) image.src = src;
        else image.removeAttribute('src');
    },

    async previewTenantLogo(input) {
        const file = input.files?.[0];
        if (!file) return;
        const generation = ++this.logoProcessingGeneration;
        input.disabled = true;
        this.pendingTenantLogo = null;
        this.logoProcessing = ImageProcessor.processFile(file, 'logo');
        try {
            const optimizedLogo = await this.logoProcessing;
            if (generation !== this.logoProcessingGeneration) return;
            this.pendingTenantLogo = optimizedLogo;
            document.getElementById('form-tenant-remove-logo').checked = false;
            const previewUrl = URL.createObjectURL(this.pendingTenantLogo);
            const image = document.getElementById('form-tenant-logo-preview');
            image.onload = () => URL.revokeObjectURL(previewUrl);
            image.onerror = () => {
                URL.revokeObjectURL(previewUrl);
                this.setTenantLogoPreview('');
            };
            this.setTenantLogoPreview(previewUrl);
        } catch (error) {
            if (generation !== this.logoProcessingGeneration) return;
            this.pendingTenantLogo = null;
            input.value = '';
            alert(error.message || (window.cnxT?window.cnxT('js.m_sa.4d13157b','Không thể chuẩn hóa logo cửa hàng.'):'Không thể chuẩn hóa logo cửa hàng.'));
        } finally {
            if (generation === this.logoProcessingGeneration) {
                this.logoProcessing = null;
                input.disabled = false;
            }
        }
    },

    clearTenantLogo() {
        this.logoProcessingGeneration++;
        this.logoProcessing = null;
        this.pendingTenantLogo = null;
        document.getElementById('form-tenant-logo').disabled = false;
        const removeLogo = document.getElementById('form-tenant-remove-logo').checked;
        if (removeLogo) {
            document.getElementById('form-tenant-logo').value = '';
            this.setTenantLogoPreview('');
            return;
        }

        const tenantId = parseInt(document.getElementById('form-tenant-id').value, 10);
        const tenant = this.tenants.find(item => Number(item.id) === tenantId);
        this.setTenantLogoPreview(this.tenantLogoPath(tenant?.logo_path));
    },

    async submitTenantForm(e) {
        e.preventDefault();
        if (this.tenantSaveInProgress) return;
        this.tenantSaveInProgress = true;
        const submitButton = e.currentTarget.querySelector('button[type="submit"]');
        const submitLabel = submitButton.querySelector('span');
        const originalLabel = submitLabel.textContent;
        submitButton.disabled = true;
        submitLabel.textContent = (window.cnxT?window.cnxT('js.m_sa.ad22d992','Đang lưu, vui lòng chờ...'):'Đang lưu, vui lòng chờ...');
        const payload = {
            id: parseInt(document.getElementById('form-tenant-id').value),
            tenant_code: document.getElementById('form-tenant-code').value.trim(),
            store_name: document.getElementById('form-tenant-store-name').value.trim(),
            owner_name: document.getElementById('form-tenant-owner-name').value.trim(),
            representative_role: document.getElementById('form-tenant-rep-role').value.trim(),
            legal_entity_name: document.getElementById('form-tenant-legal-entity').value.trim(),
            tax_id_or_cccd: document.getElementById('form-tenant-tax-id').value.trim(),
            phone: document.getElementById('form-tenant-phone').value.trim(),
            email: document.getElementById('form-tenant-email').value.trim(),
            address: document.getElementById('form-tenant-address').value.trim(),
            billing_address: document.getElementById('form-tenant-billing-address').value.trim(),
            plan_id: parseInt(document.getElementById('form-tenant-plan').value),
            reseller_id: parseInt(document.getElementById('form-tenant-reseller')?.value || '0', 10) || 0,
            expire_date: document.getElementById('form-tenant-expire-date').value,
            note: document.getElementById('form-tenant-note').value.trim(),
            start_mode: document.getElementById('form-tenant-start-mode')?.value || 'standard'
        };

        try {
            if (this.logoProcessing) await this.logoProcessing.catch(() => null);
            const formData = new FormData();
            Object.entries(payload).forEach(([key, value]) => formData.append(key, value));
            const logoFile = this.pendingTenantLogo;
            if (logoFile) formData.append('store_logo', logoFile);
            if (document.getElementById('form-tenant-remove-logo').checked) formData.append('remove_logo', '1');

            const res = await fetch('/api/super_admin?action=save_tenant', {
                method: 'POST',
                body: formData
            });
            const data = await res.json();
            if (data.success) {
                this.pendingTenantLogo = null;
                alert(data.message);
                this.closeModal('modal-tenant-form');
                this.loadTenants();
                this.loadDashboard();
            } else {
                alert(data.message || (window.cnxT?window.cnxT('js.m_sa.d8f4ffd5','Lỗi lưu thông tin'):'Lỗi lưu thông tin'));
                if (data.tenant_saved) {
                    this.closeModal('modal-tenant-form');
                    this.loadTenants();
                    this.loadDashboard();
                }
            }
        } catch (err) {
            alert((window.cnxT?window.cnxT('js.m_sa.885939e8','Không nhận được kết quả từ máy chủ. Hãy kiểm tra danh sách cửa hàng và trạng thái cấp phát trước khi thử lại.'):'Không nhận được kết quả từ máy chủ. Hãy kiểm tra danh sách cửa hàng và trạng thái cấp phát trước khi thử lại.'));
        } finally {
            this.tenantSaveInProgress = false;
            submitButton.disabled = false;
            submitLabel.textContent = originalLabel;
        }
    },

    // --- 6. PLANS MANAGEMENT ---
    async loadPlans() {
        try {
            const res = await fetch('/api/super_admin?action=get_plans');
            const data = await res.json();
            if (data.success) {
                this.plans = data.data || [];
                this.renderPlansGrid(this.plans);
            }
        } catch (err) {
            console.error('loadPlans error:', err);
        }
    },

    renderPlansGrid(plans) {
        const container = document.getElementById('plans-grid-container');
        if (!container) return;

        container.innerHTML = plans.map(p => `
            <div class="liquid-glass p-5 rounded-3xl border border-${p.badge_color}-500/30 flex flex-col justify-between space-y-4 shadow-xl hover:border-${p.badge_color}-500/60 transition-all">
                <div class="space-y-3">
                    <div class="flex items-center justify-between">
                        <span class="px-2.5 py-0.5 rounded-full text-[10px] font-mono font-bold bg-${p.badge_color}-500/20 text-${p.badge_color}-300 border border-${p.badge_color}-500/30 uppercase">
                            ${p.plan_code}
                        </span>
                        <span class="text-xs font-semibold text-slate-400">${p.module_count} Modules ON</span>
                    </div>

                    <div>
                        <h3 class="text-base font-bold text-white">${p.name}</h3>
                        <p class="text-xs text-slate-400 mt-1 leading-relaxed">${p.description || ''}</p>
                    </div>

                    <div class="pt-2 border-t border-white/10 space-y-1">
                        <div class="flex items-baseline gap-1">
                            <span class="text-2xl font-black font-mono text-${p.badge_color}-400">
                                ${(p.price_month || 0).toLocaleString('vi-VN')} đ
                            </span>
                            <span class="text-xs text-slate-400">${window.cnxT?window.cnxT('js.m_sa.5b7f82a9','/ tháng'):'/ tháng'}</span>
                        </div>
                        <div class="text-[11px] text-slate-400 font-mono">
                            ${window.cnxT?window.cnxT('js.m_sa.5b886227','Hoặc'):'Hoặc'} <b>${(p.price_year || 0).toLocaleString('vi-VN')} đ</b> ${window.cnxT?window.cnxT('js.m_sa.e4022154','/ năm (Tiết kiệm 20%)'):'/ năm (Tiết kiệm 20%)'}
                        </div>
                    </div>
                </div>

                <div class="pt-3 border-t border-white/10">
                    <div class="text-[11px] text-slate-400 mb-2 font-semibold">${window.cnxT?window.cnxT('js.m_sa.4370d292','Bao gồm các module:'):'Bao gồm các module:'}</div>
                    <div class="flex flex-wrap gap-1">
                        ${p.modules.map(m => `
                            <span class="px-2 py-0.5 rounded text-[10px] bg-slate-900 border border-white/10 text-slate-300">
                                ${m}
                            </span>
                        `).join('')}
                    </div>
                </div>

                <div class="pt-2 border-t border-white/10 flex justify-end">
                    <button type="button" onclick="SuperAdmin.editPlanPrice(${p.id})" style="background:rgba(56,189,248,0.18);color:#7dd3fc;border:1px solid rgba(56,189,248,0.4);" class="px-3 py-1.5 rounded-xl text-xs font-bold cursor-pointer">
                        <i class="fas fa-pen-to-square mr-1"></i> Sửa Giá Gói
                    </button>
                </div>
            </div>
        `).join('');
    },

    editPlanPrice(planId) {
        const p = (this.plans || []).find(x => Number(x.id) === Number(planId));
        if (!p) return;
        document.getElementById('ep-plan-id').value = String(p.id);
        document.getElementById('ep-plan-header').innerHTML = `<div class="font-bold text-white">${p.name}</div><div class="text-[11px] font-mono text-sky-300 mt-0.5">${p.plan_code} · ${p.module_count || 0} Modules</div>`;
        document.getElementById('ep-price-month').value = String(Math.round(Number(p.price_month || 0)));
        document.getElementById('ep-price-year').value = String(Math.round(Number(p.price_year || 0)));
        document.getElementById('ep-plan-desc').value = p.description || '';
        document.getElementById('modal-plan-price').classList.remove('hidden');
    },

    async submitPlanPrice(e) {
        e.preventDefault();
        const plan_id = parseInt(document.getElementById('ep-plan-id').value || '0', 10);
        const price_month = Number(document.getElementById('ep-price-month').value || 0);
        const price_year = Number(document.getElementById('ep-price-year').value || 0);
        const description = document.getElementById('ep-plan-desc').value.trim();
        if (!plan_id || isNaN(price_month) || isNaN(price_year) || price_month < 0 || price_year < 0) return;
        const r = await fetch('/api/sa/plans/update_price', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            credentials: 'same-origin',
            body: JSON.stringify({ plan_id, price_month, price_year, description })
        }).then(x => x.json());
        if (!r.success) {
            if (typeof this.showToast === 'function') this.showToast(r.message || 'Lỗi cập nhật giá gói!', 'error');
            else alert(r.message || 'Lỗi cập nhật giá gói!');
            return;
        }
        document.getElementById('modal-plan-price').classList.add('hidden');
        await this.loadPlans();
        if (typeof this.showToast === 'function') this.showToast(r.message || 'Đã cập nhật giá gói!', 'success');
    },

    // --- 7. BILLING & INVOICES ---
    async loadBilling() {
        const selfTbody = document.getElementById('self-billing-orders-tbody');
        if (selfTbody) {
            try {
                const bRes = await fetch('/api/billing/orders');
                const bData = await bRes.json();
                if (bData.success) {
                    const rows = bData.data || [];
                    const mobSelf = document.getElementById('sa-self-billing-mobile');
                    if (mobSelf) {
                        mobSelf.innerHTML = rows.length === 0
                            ? '<div class="text-center py-3 text-xs opacity-70">Chưa có đơn tự gia hạn / mua AI Credit nào.</div>'
                            : rows.map(r => {
                                const isPaid = r.status === 'paid';
                                const svc = r.billing_type === 'buy_ai_credits' ? `+${r.quantity} AI Credits` : `Gia hạn ${r.quantity} tháng`;
                                const amt = (Number(r.amount_vnd) || 0).toLocaleString('vi-VN') + 'đ';
                                return `
                                    <div class="sa-inv-card">
                                        <div class="flex items-center justify-between gap-2">
                                            <span class="font-mono text-xs font-bold text-amber-300">${r.order_code}</span>
                                            <span class="sa-ios-badge ${isPaid ? 'ok' : 'warn'}">${isPaid ? 'Đã Duyệt' : 'Chờ CK'}</span>
                                        </div>
                                        <div class="flex items-baseline justify-between gap-2">
                                            <div class="sa-ios-title truncate">${r.store_name || r.tenant_code}</div>
                                            <div class="font-mono text-sm font-extrabold text-emerald-400 shrink-0">${amt}</div>
                                        </div>
                                        <div class="sa-inv-meta">
                                            <div>Dịch vụ: <b>${svc}</b></div>
                                            <div>Ngày: <b>${r.created_at || '—'}</b></div>
                                        </div>
                                        ${!isPaid ? `<button type="button" onclick="SuperAdmin.confirmSelfBillingOrder('${r.order_code}')" class="sa-lead-btn primary">✅ Duyệt Đã Nhận Tiền</button>` : ''}
                                    </div>`;
                            }).join('');
                    }
                    selfTbody.innerHTML = rows.length === 0
                        ? `<tr><td colspan="7" class="text-center py-5 text-slate-500">${window.cnxT?window.cnxT('js.m_sa.941f56c3','Chưa có đơn tự gia hạn / mua AI Credit nào.'):'Chưa có đơn tự gia hạn / mua AI Credit nào.'}</td></tr>`
                        : rows.map(r => {
                            const isPaid = r.status === 'paid';
                            const svc = r.billing_type === 'buy_ai_credits' ? `+${r.quantity} AI Credits` : `${window.cnxT?window.cnxT('js.m_sa.ed9085d8','Gia hạn'):'Gia hạn'} ${r.quantity} ${window.cnxT?window.cnxT('js.m_sa.dc4a0e29','tháng'):'tháng'}`;
                            return `
                                <tr class="hover:bg-white/5">
                                    <td class="py-2.5 px-4 font-mono font-bold text-amber-300">${r.order_code}</td>
                                    <td class="py-2.5 px-4 font-bold text-white">${r.store_name || r.tenant_code} <span class="text-[10px] font-mono text-slate-400">(${r.tenant_code})</span></td>
                                    <td class="py-2.5 px-4 text-sky-300 font-semibold">${svc}</td>
                                    <td class="py-2.5 px-4 font-mono font-bold text-emerald-400">${(Number(r.amount_vnd) || 0).toLocaleString('vi-VN')} đ</td>
                                    <td class="py-2.5 px-4 font-mono text-[11px] text-slate-400">${r.created_at || ''}</td>
                                    <td class="py-2.5 px-4 text-center">
                                        ${isPaid
                                            ? `<span class="px-2 py-0.5 rounded-full text-[10px] font-bold bg-emerald-500/20 text-emerald-300 border border-emerald-500/30">${window.cnxT?window.cnxT('js.m_sa.724ace49','Đã Duyệt'):'Đã Duyệt'}</span>`
                                            : `<span class="px-2 py-0.5 rounded-full text-[10px] font-bold bg-amber-500/20 text-amber-300 border border-amber-500/30 animate-pulse">${window.cnxT?window.cnxT('js.m_sa.ea4a4017','Chờ CK'):'Chờ CK'}</span>`}
                                    </td>
                                    <td class="py-2.5 px-4 text-right">
                                        ${isPaid
                                            ? `<span class="text-[11px] text-slate-500 font-mono">${r.paid_at || ''}</span>`
                                            : `<button type="button" onclick="SuperAdmin.confirmSelfBillingOrder('${r.order_code}')" class="px-2.5 py-1 rounded-lg bg-emerald-600 hover:bg-emerald-500 text-white text-[11px] font-bold">${window.cnxT?window.cnxT('js.m_sa.67f94d07','Duyệt Đã Nhận Tiền'):'Duyệt Đã Nhận Tiền'}</button>`}
                                    </td>
                                </tr>
                            `;
                        }).join('');
                }
            } catch (e) {}
        }

        const tbody = document.getElementById('invoices-table-body');
        if (!tbody) return;

        tbody.innerHTML = `<tr><td colspan="10" class="text-center py-6 text-slate-400"><i class="fas fa-spinner fa-spin mr-2"></i>${window.cnxT?window.cnxT('js.m_sa.4bfcdb3f','Đang tải hóa đơn...'):'Đang tải hóa đơn...'}</td></tr>`;

        try {
            const res = await fetch('/api/super_admin?action=get_invoices');
            const data = await res.json();
            if (data.success) {
                const invoices = data.data || [];
                const mobInv = document.getElementById('sa-invoices-mobile');
                if (mobInv) {
                    mobInv.innerHTML = invoices.length === 0
                        ? '<div class="sa-inv-card text-center text-xs opacity-70">Chưa có giao dịch thu phí nào.</div>'
                        : invoices.map(iv => {
                            const amt = (parseFloat(iv.amount) || 0).toLocaleString('vi-VN') + 'đ';
                            const ivEsc = JSON.stringify(iv).replace(/"/g, '&quot;');
                            return `
                                <div class="sa-inv-card">
                                    <div class="flex items-center justify-between gap-2">
                                        <span class="font-mono text-xs font-bold text-emerald-400">${iv.invoice_code}</span>
                                        <span class="sa-ios-badge ok">Đã Thu</span>
                                    </div>
                                    <div class="flex items-baseline justify-between gap-2">
                                        <div class="sa-ios-title truncate">${iv.store_name || '—'}</div>
                                        <div class="font-mono text-sm font-extrabold text-emerald-400 shrink-0">${amt}</div>
                                    </div>
                                    <div class="sa-inv-meta">
                                        <div>Gói: <b>${iv.plan_name || '—'}</b></div>
                                        <div>Thời hạn: <b>${iv.duration_months || 0} tháng</b></div>
                                        <div>P.thức: <b>${String(iv.payment_method || '—').toUpperCase()}</b></div>
                                        <div>Ngày thu: <b>${iv.paid_at || '—'}</b></div>
                                        <div style="grid-column:span 2">Người thu: <b>${iv.collector_name || '—'}</b></div>
                                    </div>
                                    <button type="button" onclick="SuperAdmin.printInvoiceModal(${ivEsc})" class="sa-lead-btn"><i class="fas fa-print"></i>In Phiếu Xác Nhận</button>
                                </div>`;
                        }).join('');
                }
                if (invoices.length === 0) {
                    tbody.innerHTML = `<tr><td colspan="10" class="text-center py-6 text-slate-400">${window.cnxT?window.cnxT('js.m_sa.f15a4543','Chưa có giao dịch thu phí nào.'):'Chưa có giao dịch thu phí nào.'}</td></tr>`;
                    return;
                }

                tbody.innerHTML = invoices.map(iv => `
                    <tr class="hover:bg-white/5 transition-all">
                        <td class="py-3 px-4 font-mono font-bold text-emerald-400">${iv.invoice_code}</td>
                        <td class="py-3 px-4 font-bold text-white">${iv.store_name}</td>
                        <td class="py-3 px-4 text-purple-300">${iv.plan_name}</td>
                        <td class="py-3 px-4 font-mono">${iv.duration_months} tháng</td>
                        <td class="py-3 px-4 font-mono font-bold text-emerald-400 text-sm">
                            ${(parseFloat(iv.amount) || 0).toLocaleString('vi-VN')} đ
                        </td>
                        <td class="py-3 px-4 text-slate-300 uppercase text-[11px] font-mono">${iv.payment_method}</td>
                        <td class="py-3 px-4 text-slate-400 font-mono text-[11px]">${iv.paid_at}</td>
                        <td class="py-3 px-4 text-slate-300 font-medium">${iv.collector_name}</td>
                        <td class="py-3 px-4 text-center">
                            <span class="px-2 py-0.5 rounded-full text-[10px] font-bold bg-emerald-500/20 text-emerald-300 border border-emerald-500/30">
                                ${window.cnxT?window.cnxT('js.m_sa.c82d1288','Đã Thu'):'Đã Thu'}
                            </span>
                        </td>
                        <td class="py-3 px-4 text-right">
                            <button type="button" onclick="SuperAdmin.printInvoiceModal(${JSON.stringify(iv).replace(/"/g, '&quot;')})" class="btn-glass text-[11px] py-1 px-2.5 text-slate-300 hover:text-white" title="In phiếu xác nhận">
                                <i class="fas fa-print"></i> In
                            </button>
                        </td>
                    </tr>
                `).join('');
            }
        } catch (err) {
            console.error('loadBilling error:', err);
        }
    },

    async confirmSelfBillingOrder(orderCode) {
        if (!confirm(`${window.cnxT?window.cnxT('js.m_sa.a73dbda2','Xác nhận đã nhận tiền đơn'):'Xác nhận đã nhận tiền đơn'} ${orderCode} ${window.cnxT?window.cnxT('js.m_sa.e61c028e','và tự động gia hạn / cộng AI Credit cho quán?'):'và tự động gia hạn / cộng AI Credit cho quán?'}`)) return;
        try {
            const res = await fetch('/api/billing/confirm', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ order_code: orderCode })
            });
            const data = await res.json();
            if (!res.ok || !data.success) throw new Error(data.message || (window.cnxT?window.cnxT('js.m_sa.058d69f0','Lỗi duyệt đơn'):'Lỗi duyệt đơn'));
            this.showToast(data.message || (window.cnxT?window.cnxT('js.m_sa.7ae402b3','Đã duyệt thành công!'):'Đã duyệt thành công!'), 'success');
            this.loadBilling();
            if (typeof this.loadDashboard === 'function') this.loadDashboard();
        } catch (e) {
            alert(e.message || (window.cnxT?window.cnxT('js.m_sa.058d69f0','Lỗi duyệt đơn'):'Lỗi duyệt đơn'));
        }
    },

    printInvoiceModal(iv) {
        const content = document.getElementById('printable-receipt-content');
        if (!content) return;

        content.innerHTML = `
            <div class="text-center pb-3 border-b border-dashed border-slate-300">
                <div class="font-black text-sm uppercase">${window.cnxT?window.cnxT('js.m_sa.cc3cc7ad','PHIẾU XÁC NHẬN BẢN QUYỀN CYBERNEXUS OS'):'PHIẾU XÁC NHẬN BẢN QUYỀN CYBERNEXUS OS'}</div>
                <div class="text-[10px] text-slate-500 font-mono">Mã: ${iv.invoice_code}</div>
            </div>
            <div class="space-y-1.5 pt-2 text-xs">
                <div class="flex justify-between">
                    <span class="text-slate-500">${window.cnxT?window.cnxT('js.m_sa.de50ac3c','Khách Hàng:'):'Khách Hàng:'}</span>
                    <span class="font-bold">${iv.store_name}</span>
                </div>
                <div class="flex justify-between">
                    <span class="text-slate-500">${window.cnxT?window.cnxT('js.m_sa.bf76ac9b','Gói Dịch Vụ:'):'Gói Dịch Vụ:'}</span>
                    <span class="font-bold text-purple-700">${iv.plan_name}</span>
                </div>
                <div class="flex justify-between">
                    <span class="text-slate-500">${window.cnxT?window.cnxT('js.m_sa.963711fa','Thời Gian Sử Dụng:'):'Thời Gian Sử Dụng:'}</span>
                    <span class="font-mono">${iv.duration_months} tháng</span>
                </div>
                <div class="flex justify-between">
                    <span class="text-slate-500">${window.cnxT?window.cnxT('js.m_sa.4fb3a8c3','Hiệu Lực:'):'Hiệu Lực:'}</span>
                    <span class="font-mono">${iv.start_date} &rarr; ${iv.expire_date}</span>
                </div>
                <div class="flex justify-between">
                    <span class="text-slate-500">${window.cnxT?window.cnxT('js.m_sa.78c12c0d','Phương Thức:'):'Phương Thức:'}</span>
                    <span class="uppercase font-mono">${iv.payment_method}</span>
                </div>
                <div class="flex justify-between pt-2 border-t border-slate-300 text-sm font-black">
                    <span>${window.cnxT?window.cnxT('js.m_sa.45f76967','TỔNG TIỀN THU:'):'TỔNG TIỀN THU:'}</span>
                    <span class="text-emerald-700 font-mono">${(parseFloat(iv.amount) || 0).toLocaleString('vi-VN')} VNĐ</span>
                </div>
            </div>
            <div class="text-center text-[10px] text-slate-500 pt-3 border-t border-dashed border-slate-300 italic">
                ${window.cnxT?window.cnxT('js.m_sa.66e21329','Cảm ơn Quý khách đã tin dùng hệ thống CyberNexus OS!'):'Cảm ơn Quý khách đã tin dùng hệ thống CyberNexus OS!'}
            </div>
        `;

        this.openModal('modal-print-invoice');
    },

    // --- 8. SAAS SETTINGS & VIETQR ---
    async syncMasterUrlToAllStores() {
        const pub = document.getElementById('cfg-master-public-url')?.value.trim() || '';
        const fb = document.getElementById('cfg-master-fallback-url')?.value.trim() || '';
        if (!pub) { alert((window.cnxT?window.cnxT('js.m_sa.598a4063','Vui lòng nhập Tên miền / URL Master chính!'):'Vui lòng nhập Tên miền / URL Master chính!')); return; }
        if (!confirm(`${window.cnxT?window.cnxT('js.m_sa.a4d19881','Lưu URL Master:\\n- Chính:'):'Lưu URL Master:\\n- Chính:'} ${pub}${window.cnxT?window.cnxT('js.m_sa.34fbe03d','\\n- Dự phòng:'):'\\n- Dự phòng:'} ${fb || (window.cnxT?window.cnxT('js.m_sa.7bde15b3','(Không)'):'(Không)')}${window.cnxT?window.cnxT('js.m_sa.3c5a8753','\\n\\nvà đẩy đồng bộ xuống TẤT CẢ các quán đang hoạt động?'):'\\n\\nvà đẩy đồng bộ xuống TẤT CẢ các quán đang hoạt động?'}`)) return;
        const btn = document.getElementById('btn-sync-master-url');
        if (btn) btn.disabled = true;
        try {
            const res = await fetch('/api/super_admin?action=sync_master_url', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ master_public_url: pub, master_fallback_url: fb })
            }).then(r => r.json());
            alert(res.message || (window.cnxT?window.cnxT('js.m_sa.ea86de15','Đã đồng bộ!'):'Đã đồng bộ!'));
        } catch (e) {
            alert((window.cnxT?window.cnxT('js.m_sa.e5f87ad3','Lỗi kết nối: '):'Lỗi kết nối: ') + e.message);
        } finally {
            if (btn) btn.disabled = false;
        }
    },

    async loadSaasSettings() {
        this.updateSaasQrPreview();
        if (document.getElementById('cfg-package-storage')) this.loadPackageStorage();
        try {
            const res = await fetch('/api/super_admin?action=get_saas_settings');
            const data = await res.json();
            if (data.success && data.data) {
                const s = data.data;
                if (s.saas_app_name) document.getElementById('cfg-saas-app-name').value = s.saas_app_name;
                if ('saas_subtitle' in s) document.getElementById('cfg-saas-subtitle').value = s.saas_subtitle || '';
                if (s.saas_hotline) document.getElementById('cfg-saas-hotline').value = s.saas_hotline;
                if ('saas_email' in s) document.getElementById('cfg-saas-email').value = s.saas_email || '';
                if (s.saas_bank_id) document.getElementById('cfg-saas-bank-id').value = s.saas_bank_id;
                if (s.saas_bank_account_no) document.getElementById('cfg-saas-bank-acc').value = s.saas_bank_account_no;
                if (s.saas_bank_account_name) document.getElementById('cfg-saas-bank-name').value = s.saas_bank_account_name;
                if (s.saas_warning_days) document.getElementById('cfg-saas-warning-days').value = s.saas_warning_days;
                if (s.saas_grace_period_days) document.getElementById('cfg-saas-grace-days').value = s.saas_grace_period_days;
                if (document.getElementById('cfg-master-public-url')) {
                    document.getElementById('cfg-master-public-url').value = s.master_public_url || '';
                }
                if (document.getElementById('cfg-master-fallback-url')) {
                    document.getElementById('cfg-master-fallback-url').value = s.master_fallback_url || '';
                }
                if (document.getElementById('cfg-wan-tunnel-enabled')) {
                    document.getElementById('cfg-wan-tunnel-enabled').checked = String(s.wan_tunnel_enabled ?? '1') !== '0';
                }
                if (s.wan_poll_timeout_sec && document.getElementById('cfg-wan-poll-timeout')) {
                    document.getElementById('cfg-wan-poll-timeout').value = s.wan_poll_timeout_sec;
                }
                if (s.wan_check_timeout_ms && document.getElementById('cfg-wan-check-timeout')) {
                    document.getElementById('cfg-wan-check-timeout').value = s.wan_check_timeout_ms;
                }
                if (s.wan_heartbeat_interval_sec && document.getElementById('cfg-wan-heartbeat-sec')) {
                    document.getElementById('cfg-wan-heartbeat-sec').value = s.wan_heartbeat_interval_sec;
                }
                if (s.wan_retry_base_sec && document.getElementById('cfg-wan-retry-base')) {
                    document.getElementById('cfg-wan-retry-base').value = s.wan_retry_base_sec;
                }
                if (s.wan_retry_max_sec && document.getElementById('cfg-wan-retry-max')) {
                    document.getElementById('cfg-wan-retry-max').value = s.wan_retry_max_sec;
                }
                if (document.getElementById('cfg-gdrive-client-id')) {
                    document.getElementById('cfg-gdrive-client-id').value = s.gdrive_client_id || '';
                }
                if (document.getElementById('cfg-gdrive-folder-id')) {
                    document.getElementById('cfg-gdrive-folder-id').value = s.gdrive_folder_id || '';
                }
                const secBadge = document.getElementById('cfg-gdrive-secret-badge');
                if (secBadge) secBadge.textContent = s.gdrive_client_secret_set ? '(Đã lưu)' : '';
                const tokBadge = document.getElementById('cfg-gdrive-token-badge');
                if (tokBadge) tokBadge.textContent = s.gdrive_refresh_token_set ? '(Đã lưu)' : '';
                this.updateSaasQrPreview();
            } else {
                this.showSaasSettingsMessage(data.message || (window.cnxT?window.cnxT('js.m_sa.300dd586','Không tải được cấu hình SaaS.'):'Không tải được cấu hình SaaS.'), false);
            }
        } catch (err) {
            console.error('loadSaasSettings error:', err);
            this.showSaasSettingsMessage((window.cnxT?window.cnxT('js.m_sa.07ed1534','Không thể kết nối để tải cấu hình SaaS.'):'Không thể kết nối để tải cấu hình SaaS.'), false);
        }
    },

    async loadPackageStorage() {
        const field = document.getElementById('cfg-package-storage');
        const button = document.getElementById('cfg-package-storage-save');
        if (!field || !button) return;
        try {
            const response = await fetch('/api/super_admin?action=get_package_storage');
            const data = await response.json();
            if (!data.success || typeof data.path !== 'string') throw new Error(data.message || (window.cnxT?window.cnxT('js.m_sa.525552d9','Không tải được thư mục gói.'):'Không tải được thư mục gói.'));
            field.value = data.path;
            field.disabled = false;
            button.disabled = false;
        } catch (error) {
            console.error('loadPackageStorage error:', error);
            this.showSaasSettingsMessage((window.cnxT?window.cnxT('js.m_sa.0cb3fd2b','Không thể tải thư mục gói. Kiểm tra cấu hình và nhật ký máy chủ.'):'Không thể tải thư mục gói. Kiểm tra cấu hình và nhật ký máy chủ.'), false);
        }
    },

    async savePackageStorage(event) {
        event.preventDefault();
        const field = document.getElementById('cfg-package-storage');
        const button = document.getElementById('cfg-package-storage-save');
        if (!field || !button) return;
        button.disabled = true;
        try {
            const response = await fetch('/api/super_admin?action=save_package_storage', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ path: field.value })
            });
            const data = await response.json();
            if (data.success && typeof data.path === 'string') field.value = data.path;
            this.showSaasSettingsMessage(data.message || (window.cnxT?window.cnxT('js.m_sa.a2e8ccb2','Không thể lưu thư mục gói.'):'Không thể lưu thư mục gói.'), !!data.success);
        } catch (error) {
            console.error('savePackageStorage error:', error);
            this.showSaasSettingsMessage((window.cnxT?window.cnxT('js.m_sa.dcd9bd40','Lỗi kết nối khi lưu thư mục gói; kiểm tra lại trước khi thử.'):'Lỗi kết nối khi lưu thư mục gói; kiểm tra lại trước khi thử.'), false);
        } finally {
            button.disabled = false;
        }
    },

    updateSaasQrPreview() {
        const bankId = document.getElementById('cfg-saas-bank-id')?.value.trim().toUpperCase() || '';
        const accountNo = document.getElementById('cfg-saas-bank-acc')?.value.trim() || '';
        const accountName = document.getElementById('cfg-saas-bank-name')?.value.trim().toUpperCase() || '';
        const image = document.getElementById('cfg-saas-qr-image');
        const loading = document.getElementById('cfg-saas-qr-loading');
        const error = document.getElementById('cfg-saas-qr-error');
        const namePreview = document.getElementById('cfg-saas-qr-account-name');
        const detailsPreview = document.getElementById('cfg-saas-qr-account-details');
        if (!image || !loading || !error) return;

        if (namePreview) namePreview.textContent = accountName || (window.cnxT?window.cnxT('js.m_sa.e2dac778','Chưa nhập tên chủ tài khoản'):'Chưa nhập tên chủ tài khoản');
        if (detailsPreview) detailsPreview.textContent = [bankId || (window.cnxT?window.cnxT('js.m_sa.0dd7151e','Chưa chọn ngân hàng'):'Chưa chọn ngân hàng'), accountNo || (window.cnxT?window.cnxT('js.m_sa.6fcfbbd9','Chưa nhập số tài khoản'):'Chưa nhập số tài khoản')].join(' · ');
        image.classList.add('hidden');

        if (!bankId || !accountNo || !accountName) {
            image.removeAttribute('src');
            loading.classList.add('hidden');
            error.classList.remove('hidden');
            return;
        }

        error.classList.add('hidden');
        loading.classList.remove('hidden');
        const params = new URLSearchParams({
            amount: '0',
            addInfo: 'GIA HAN CYBERNEXUS OS',
            accountName
        });
        image.src = `https://img.vietqr.io/image/${encodeURIComponent(bankId)}-${encodeURIComponent(accountNo)}-compact2.png?${params.toString()}`;
    },

    onSaasQrLoaded() {
        const image = document.getElementById('cfg-saas-qr-image');
        if (!image || !image.getAttribute('src')) return;
        image.classList.remove('hidden');
        document.getElementById('cfg-saas-qr-loading')?.classList.add('hidden');
        document.getElementById('cfg-saas-qr-error')?.classList.add('hidden');
    },

    onSaasQrError() {
        document.getElementById('cfg-saas-qr-image')?.classList.add('hidden');
        document.getElementById('cfg-saas-qr-loading')?.classList.add('hidden');
        document.getElementById('cfg-saas-qr-error')?.classList.remove('hidden');
    },

    async copySaasBankAccount() {
        const accountNo = document.getElementById('cfg-saas-bank-acc')?.value.trim() || '';
        if (!accountNo) {
            this.showSaasSettingsMessage((window.cnxT?window.cnxT('js.m_sa.07d11adf','Vui lòng nhập số tài khoản trước khi sao chép.'):'Vui lòng nhập số tài khoản trước khi sao chép.'), false);
            return;
        }

        try {
            await navigator.clipboard.writeText(accountNo);
            this.showSaasSettingsMessage((window.cnxT?window.cnxT('js.m_sa.613e6577','Đã sao chép số tài khoản.'):'Đã sao chép số tài khoản.'), true);
        } catch (err) {
            console.error('copySaasBankAccount error:', err);
            this.showSaasSettingsMessage((window.cnxT?window.cnxT('js.m_sa.8e0d4813','Không thể sao chép tự động. Vui lòng chọn và sao chép số tài khoản.'):'Không thể sao chép tự động. Vui lòng chọn và sao chép số tài khoản.'), false);
        }
    },

    showSaasSettingsMessage(message, success) {
        const alertBox = document.getElementById('saas-settings-alert');
        if (!alertBox) return;
        alertBox.className = 'p-3.5 rounded-2xl text-sm font-semibold ' +
            (success ? 'bg-emerald-950/80 border border-emerald-500/40 text-emerald-200' : 'bg-rose-950/80 border border-rose-500/40 text-rose-200');
        alertBox.textContent = message;
        alertBox.classList.remove('hidden');
        window.clearTimeout(this.saasSettingsAlertTimer);
        this.saasSettingsAlertTimer = window.setTimeout(() => alertBox.classList.add('hidden'), 5000);
    },

    async saveSaasSettings(e) {
        e.preventDefault();

        const payload = {
            saas_app_name: document.getElementById('cfg-saas-app-name').value.trim(),
            saas_subtitle: document.getElementById('cfg-saas-subtitle').value.trim(),
            saas_hotline: document.getElementById('cfg-saas-hotline').value.trim(),
            saas_email: document.getElementById('cfg-saas-email').value.trim(),
            saas_bank_id: document.getElementById('cfg-saas-bank-id').value.trim().toUpperCase(),
            saas_bank_account_no: document.getElementById('cfg-saas-bank-acc').value.trim(),
            saas_bank_account_name: document.getElementById('cfg-saas-bank-name').value.trim().toUpperCase(),
            saas_warning_days: parseInt(document.getElementById('cfg-saas-warning-days').value || 7),
            saas_grace_period_days: parseInt(document.getElementById('cfg-saas-grace-days').value || 3),
            wan_tunnel_enabled: document.getElementById('cfg-wan-tunnel-enabled')?.checked ? 1 : 0,
            wan_poll_timeout_sec: parseInt(document.getElementById('cfg-wan-poll-timeout')?.value || 25),
            wan_check_timeout_ms: parseInt(document.getElementById('cfg-wan-check-timeout')?.value || 4000),
            wan_heartbeat_interval_sec: parseInt(document.getElementById('cfg-wan-heartbeat-sec')?.value || 1800),
            wan_retry_base_sec: parseInt(document.getElementById('cfg-wan-retry-base')?.value || 5),
            wan_retry_max_sec: parseInt(document.getElementById('cfg-wan-retry-max')?.value || 60),
            gdrive_client_id: document.getElementById('cfg-gdrive-client-id')?.value.trim() || '',
            gdrive_folder_id: document.getElementById('cfg-gdrive-folder-id')?.value.trim() || ''
        };
        const gSecret = document.getElementById('cfg-gdrive-client-secret')?.value.trim() || '';
        if (gSecret) payload.gdrive_client_secret = gSecret;
        const gToken = document.getElementById('cfg-gdrive-refresh-token')?.value.trim() || '';
        if (gToken) payload.gdrive_refresh_token = gToken;

        try {
            const res = await fetch('/api/super_admin?action=save_saas_settings', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify(payload)
            });
            const data = await res.json();

            this.showSaasSettingsMessage(data.message || (data.success ? 'Đã lưu cài đặt.' : (window.cnxT?window.cnxT('js.m_sa.052561ed','Không thể lưu cài đặt.'):'Không thể lưu cài đặt.')), !!data.success);
        } catch (err) {
            console.error('saveSaasSettings error:', err);
            this.showSaasSettingsMessage((window.cnxT?window.cnxT('js.m_sa.d92d09ac','Lỗi kết nối máy chủ khi lưu cài đặt.'):'Lỗi kết nối máy chủ khi lưu cài đặt.'), false);
        }
    },

    async testGdriveConnection() {
        const btn = document.getElementById('btn-test-gdrive');
        const out = document.getElementById('gdrive-test-result');
        if (btn) btn.disabled = true;
        if (out) { out.className = 'text-xs font-medium text-sky-300'; out.textContent = '⏳ Đang kiểm tra kết nối Google Drive...'; }
        try {
            const payload = {
                gdrive_client_id: document.getElementById('cfg-gdrive-client-id')?.value.trim() || '',
                gdrive_folder_id: document.getElementById('cfg-gdrive-folder-id')?.value.trim() || '',
                gdrive_client_secret: document.getElementById('cfg-gdrive-client-secret')?.value.trim() || '',
                gdrive_refresh_token: document.getElementById('cfg-gdrive-refresh-token')?.value.trim() || ''
            };
            const res = await fetch('/api/super_admin?action=test_gdrive_connection', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify(payload)
            });
            const data = await res.json();
            if (out) {
                out.className = 'text-xs font-semibold ' + (data.success ? 'text-emerald-300' : 'text-rose-300');
                out.textContent = data.message || (data.success ? '✅ Kết nối thành công!' : '❌ Kết nối thất bại.');
            }
        } catch (err) {
            if (out) { out.className = 'text-xs font-semibold text-rose-300'; out.textContent = '❌ Lỗi kết nối máy chủ.'; }
        } finally {
            if (btn) btn.disabled = false;
        }
    },

    _security2faEnabled: false,
    async initSecurityPanel() {
        const pill = document.getElementById('cfg-2fa-pill');
        const pillTxt = document.getElementById('cfg-2fa-pill-text');
        const wrap2fa = document.getElementById('cfg-pwd-2fa-wrap');
        const resetWrap = document.getElementById('cfg-2fa-reset-wrap');
        try {
            const r = await fetch('/api/super_admin?action=get_2fa_status', { cache: 'no-store' });
            const d = await r.json();
            this._security2faEnabled = Boolean(d && d.success && d.enabled);
            if (pill) pill.classList.toggle('on', this._security2faEnabled);
            if (pillTxt) pillTxt.textContent = this._security2faEnabled ? '2FA: Đang BẬT' : '2FA: Chưa bật';
            if (wrap2fa) wrap2fa.classList.toggle('hidden', !this._security2faEnabled);
            if (resetWrap) resetWrap.classList.toggle('hidden', !this._security2faEnabled);
        } catch (_) {
            if (pillTxt) pillTxt.textContent = '2FA: Không rõ';
        }
    },

    toggle2faResetMode(enabled) {
        const curWrap = document.getElementById('cfg-cur-pass-wrap');
        const curInp = document.getElementById('cfg-cur-password');
        const totpInp = document.getElementById('cfg-pwd-2fa');
        if (curWrap) curWrap.classList.toggle('hidden', Boolean(enabled));
        if (curInp) {
            curInp.required = !enabled;
            if (enabled) curInp.value = '';
        }
        if (totpInp) {
            totpInp.required = Boolean(enabled || this._security2faEnabled);
            if (enabled) totpInp.focus();
        }
    },

    updatePasswordStrength() {
        const p = document.getElementById('cfg-new-password')?.value || '';
        const c = document.getElementById('cfg-confirm-password')?.value || '';
        const fill = document.getElementById('cfg-pwd-bar-fill');
        const txt = document.getElementById('cfg-pwd-strength-txt');
        const matchTxt = document.getElementById('cfg-pwd-match-txt');

        let score = 0;
        if (p.length >= 8) score++;
        if (p.length >= 12) score++;
        if (/[A-Z]/.test(p) && /[a-z]/.test(p)) score++;
        if (/[0-9]/.test(p) && /[^A-Za-z0-9]/.test(p)) score++;

        if (fill && txt) {
            if (!p.length) {
                fill.style.width = '0%';
                fill.style.backgroundColor = 'transparent';
                txt.textContent = 'Chưa nhập';
                txt.className = 'text-[11px] font-semibold text-slate-400';
            } else if (p.length < 8 || score <= 1) {
                fill.style.width = '33%';
                fill.style.backgroundColor = '#f43f5e';
                txt.textContent = 'Yếu';
                txt.className = 'text-[11px] font-semibold text-rose-400';
            } else if (score === 2 || score === 3) {
                fill.style.width = '68%';
                fill.style.backgroundColor = '#f59e0b';
                txt.textContent = 'Trung bình';
                txt.className = 'text-[11px] font-semibold text-amber-400';
            } else {
                fill.style.width = '100%';
                fill.style.backgroundColor = '#10b981';
                txt.textContent = 'Mạnh';
                txt.className = 'text-[11px] font-semibold text-emerald-400';
            }
        }
        if (matchTxt) {
            if (!c.length) {
                matchTxt.textContent = '';
            } else if (p === c) {
                matchTxt.textContent = '✓ Mật khẩu xác nhận khớp';
                matchTxt.className = 'text-[11px] font-semibold text-emerald-400';
            } else {
                matchTxt.textContent = '✕ Mật khẩu xác nhận chưa khớp';
                matchTxt.className = 'text-[11px] font-semibold text-rose-400';
            }
        }
    },

    async changePassword(e) {
        e.preventDefault();
        const use2faReset = Boolean(document.getElementById('cfg-pwd-2fa-reset')?.checked);
        const curPass = document.getElementById('cfg-cur-password')?.value || '';
        const newPass = document.getElementById('cfg-new-password')?.value || '';
        const confirmPass = document.getElementById('cfg-confirm-password')?.value || '';
        const totpCode = document.getElementById('cfg-pwd-2fa')?.value.trim() || '';
        const btn = document.getElementById('btn-change-pwd');

        if (!use2faReset && !curPass) {
            this.showToast('Vui lòng nhập mật khẩu hiện tại!', 'error');
            return;
        }
        if (newPass.length < 8) {
            this.showToast('Mật khẩu mới phải có ít nhất 8 ký tự!', 'error');
            return;
        }
        if (newPass !== confirmPass) {
            this.showToast('Xác nhận mật khẩu mới không khớp!', 'error');
            return;
        }
        if ((use2faReset || this._security2faEnabled) && !totpCode) {
            this.showToast('Vui lòng nhập mã xác thực 2FA!', 'error');
            return;
        }

        if (btn) btn.disabled = true;
        try {
            const res = await fetch('/api/super_admin?action=change_password', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({
                    current_password: curPass,
                    new_password: newPass,
                    confirm_password: confirmPass,
                    totp_code: totpCode,
                    use_2fa_reset: use2faReset
                })
            });
            const data = await res.json();
            this.showToast(data.message || (data.success ? 'Đã cập nhật mật khẩu!' : 'Lỗi đổi mật khẩu'), data.success ? 'success' : 'error');
            if (data.success) {
                ['cfg-cur-password', 'cfg-new-password', 'cfg-confirm-password', 'cfg-pwd-2fa'].forEach(id => {
                    const el = document.getElementById(id);
                    if (el) el.value = '';
                });
                const chk = document.getElementById('cfg-pwd-2fa-reset');
                if (chk && chk.checked) {
                    chk.checked = false;
                    this.toggle2faResetMode(false);
                }
                this.updatePasswordStrength();
            }
        } catch (err) {
            this.showToast((window.cnxT?window.cnxT('js.m_sa.b30e5784','Lỗi máy chủ'):'Lỗi máy chủ'), 'error');
        } finally {
            if (btn) btn.disabled = false;
        }
    },

    // --- 9. AUTHENTICATION & UI HELPERS ---
    _loginMode: 'password',
    switchLoginMode(mode) {
        this._loginMode = mode === 'totp_only' ? 'totp_only' : 'password';
        const is2fa = this._loginMode === 'totp_only';
        document.getElementById('login-tab-pwd')?.classList.toggle('active', !is2fa);
        document.getElementById('login-tab-2fa')?.classList.toggle('active', is2fa);
        const pwdWrap = document.getElementById('login-password-wrap');
        const pwdInp = document.getElementById('login-password');
        const wrap2fa = document.getElementById('login-2fa-wrap');
        const inp2fa = document.getElementById('login-totp-code');
        const hint2fa = document.getElementById('login-2fa-hint');
        const errBox = document.getElementById('login-error-alert');
        if (errBox) errBox.classList.add('hidden');
        if (pwdWrap) pwdWrap.classList.toggle('hidden', is2fa);
        if (pwdInp) {
            pwdInp.required = !is2fa;
            if (is2fa) pwdInp.value = '';
        }
        if (wrap2fa) wrap2fa.classList.toggle('hidden', !is2fa);
        if (hint2fa) hint2fa.classList.toggle('hidden', !is2fa);
        if (inp2fa) {
            inp2fa.required = is2fa;
            if (is2fa) inp2fa.focus();
            else inp2fa.value = '';
        }
    },
    async handleLogin(e) {
        e.preventDefault();
        const username = document.getElementById('login-username').value.trim();
        const password = document.getElementById('login-password').value;
        const errBox = document.getElementById('login-error-alert');
        const errMsg = document.getElementById('login-error-msg');
        const submitBtn = document.getElementById('btn-login-submit');

        if (errBox) errBox.classList.add('hidden');
        if (submitBtn) submitBtn.disabled = true;

        try {
            const res = await fetch('/api/super_admin?action=login', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ username, password })
            });
            const data = await res.json();

            if (data.success) {
                window.location.reload();
            } else {
                if (errBox && errMsg) {
                    errMsg.innerText = data.message || (window.cnxT?window.cnxT('js.m_sa.313d776d','Đăng nhập thất bại'):'Đăng nhập thất bại');
                    errBox.classList.remove('hidden');
                }
            }
        } catch (err) {
            if (errBox && errMsg) {
                errMsg.innerText = (window.cnxT?window.cnxT('js.m_sa.4b4344ff','Lỗi kết nối đến máy chủ'):'Lỗi kết nối đến máy chủ');
                errBox.classList.remove('hidden');
            }
        } finally {
            if (submitBtn) submitBtn.disabled = false;
        }
    },

    async handleLogout() {
        if (!confirm((window.cnxT?window.cnxT('js.m_sa.7366d6de','Bạn có muốn đăng xuất khỏi Super Admin?'):'Bạn có muốn đăng xuất khỏi Super Admin?'))) return;
        try {
            sessionStorage.removeItem('sa_logged_in');
            sessionStorage.removeItem('sa_user');
            await fetch('/api/super_admin?action=logout', { credentials: 'same-origin' });
            window.location.href = '/';
        } catch (e) {
            window.location.href = '/';
        }
    },

    togglePasswordView(inputId, btn) {
        const input = document.getElementById(inputId);
        if (!input) return;
        const icon = btn.querySelector('i');
        if (input.type === 'password') {
            input.type = 'text';
            if (icon) { icon.classList.remove('fa-eye'); icon.classList.add('fa-eye-slash'); }
        } else {
            input.type = 'password';
            if (icon) { icon.classList.remove('fa-eye-slash'); icon.classList.add('fa-eye'); }
        }
    },

    async open2faModal() {
        this.openModal('modal-sa-2fa');
        const box = document.getElementById('sa-2fa-body');
        box.innerHTML = 'Đang kiểm tra trạng thái 2FA...';
        try {
            const r = await fetch('/api/super_admin?action=get_2fa_status');
            const d = await r.json();
            if (!d.success) { box.innerHTML = `<div class="text-amber-300">${d.message || 'Không hỗ trợ 2FA'}</div>`; return; }
            if (d.enabled) {
                box.innerHTML = `
                    <div class="p-3 rounded-xl bg-emerald-500/15 border border-emerald-500/30 text-emerald-300 font-bold">2FA đang BẬT cho tài khoản ${d.username}</div>
                    <div><label class="block mb-1 font-bold">Nhập mã 6 số từ Microsoft Authenticator để TẮT 2FA:</label>
                    <input id="sa-2fa-disable-code" type="text" class="liquid-input w-full font-mono" placeholder="000000" /></div>
                    <button type="button" onclick="SuperAdmin.disable2fa()" class="btn-glass px-4 py-2 bg-rose-500/20 text-rose-300 border-rose-500/40 font-bold">Tắt 2FA</button>
                `;
            } else {
                box.innerHTML = `
                    <div class="p-3 rounded-xl bg-slate-900/70 border border-white/10">2FA hiện đang TẮT. Quét mã QR bằng app <strong>Microsoft Authenticator</strong> để bật bảo mật 2 lớp.</div>
                    <button type="button" onclick="SuperAdmin.startSetup2fa()" class="btn-glass px-4 py-2 bg-emerald-500/20 text-emerald-300 border-emerald-500/40 font-bold">Tạo Mã QR Kích Hoạt 2FA</button>
                `;
            }
        } catch (_) { box.innerHTML = '<div class="text-rose-400">Lỗi kết nối máy chủ</div>'; }
    },

    async startSetup2fa() {
        const box = document.getElementById('sa-2fa-body');
        const r = await fetch('/api/super_admin?action=setup_2fa', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: '{}' });
        const d = await r.json();
        if (!d.success) { alert(d.message || 'Lỗi'); return; }
        box.innerHTML = `
            <div class="text-center space-y-2">
                <div class="text-slate-300">Mở <strong>Microsoft Authenticator</strong> &rarr; Thêm tài khoản &rarr; Quét mã QR bên dưới:</div>
                <div id="sa-2fa-qr" class="inline-block p-3 bg-white rounded-xl"></div>
                <div class="text-[11px] font-mono text-slate-400">Mã thủ công: <span class="select-all text-sky-300">${d.secret}</span></div>
            </div>
            <div><label class="block mb-1 font-bold">Nhập 6 chữ số trên Microsoft Authenticator để xác nhận:</label>
            <input id="sa-2fa-confirm-code" type="text" class="liquid-input w-full font-mono text-center text-base tracking-widest" placeholder="000000" /></div>
            <button type="button" onclick="SuperAdmin.confirm2fa()" class="btn-glass w-full py-2 bg-emerald-500/25 text-emerald-200 border-emerald-500/40 font-bold">Xác Nhận &amp; Bật 2FA</button>
        `;
        if (window.QRCode) new QRCode(document.getElementById('sa-2fa-qr'), { text: d.otpauth_uri, width: 170, height: 170 });
    },

    async confirm2fa() {
        const code = document.getElementById('sa-2fa-confirm-code')?.value.trim() || '';
        const r = await fetch('/api/super_admin?action=confirm_2fa', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ totp_code: code }) });
        const d = await r.json();
        if (!d.success) { alert(d.message || 'Mã không đúng'); return; }
        const box = document.getElementById('sa-2fa-body');
        box.innerHTML = `
            <div class="p-3 rounded-xl bg-emerald-500/20 border border-emerald-500/40 text-emerald-300 font-bold">${d.message}</div>
            <div class="font-bold text-amber-300">Lưu lại 6 mã dự phòng dùng 1 lần (khi mất điện thoại):</div>
            <div class="p-3 rounded-xl bg-slate-950 font-mono text-xs grid grid-cols-2 gap-2">${(d.recovery_codes || []).map(c => `<div class="select-all">${c}</div>`).join('')}</div>
        `;
    },

    async disable2fa() {
        const code = document.getElementById('sa-2fa-disable-code')?.value.trim() || '';
        const r = await fetch('/api/super_admin?action=disable_2fa', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ totp_code: code }) });
        const d = await r.json();
        alert(d.message || 'Xong');
        if (d.success) this.open2faModal();
    },

    // ========================================================
    // SOP-09: QUẢN LÝ HỒ SƠ KHÁCH HÀNG & GÓI CÀI ĐẶT RELEASE
    // ========================================================
    currentPackageTenantId: null,
    currentPackageTenantCode: '',

    async openPackagesModal(tenantId) {
        this.currentPackageTenantId = tenantId;
        this.openModal('modal-tenant-packages');
        this.switchPkgTab('release');

        const loadingHtml = `<div class="rounded-xl border border-white/10 bg-slate-950/50 text-center py-6 text-xs text-slate-400"><i class="fas fa-spinner fa-spin mr-2"></i>Đang tải dữ liệu hồ sơ và tài liệu...</div>`;
        ['pkg-release-list', 'pkg-templates-list', 'pkg-documents-tbody'].forEach(id => {
            const el = document.getElementById(id);
            if (el) el.innerHTML = loadingHtml;
        });

        await this.loadTenantPackages(tenantId);
    },

    switchPkgTab(tab) {
        const tabs = ['release', 'templates', 'signed'];
        tabs.forEach(t => {
            const panel = document.getElementById('pkg-tab-panel-' + t);
            const btn = document.getElementById('pkg-tab-btn-' + t);
            const active = (t === tab);
            if (panel) panel.classList.toggle('hidden', !active);
            if (btn) {
                btn.className = active
                    ? 'px-3.5 py-1.5 rounded-lg text-xs font-bold border transition bg-amber-500/20 text-amber-300 border-amber-500/40 inline-flex items-center gap-1.5'
                    : 'px-3.5 py-1.5 rounded-lg text-xs font-bold border transition bg-slate-900/70 text-slate-300 border-white/10 hover:border-sky-400/40 inline-flex items-center gap-1.5';
            }
        });
    },

    async loadTenantPackages(tenantId) {
        try {
            const res = await fetch(`/api/super_admin?action=get_tenant_packages&tenant_id=${tenantId}`);
            const data = await res.json();
            if (data.success) {
                this.renderPackagesModal(data);
            } else {
                alert(data.message || (window.cnxT?window.cnxT('js.m_sa.a5d59e49','Không thể tải thông tin hồ sơ.'):'Không thể tải thông tin hồ sơ.'));
            }
        } catch (err) {
            console.error('loadTenantPackages error:', err);
            alert((window.cnxT?window.cnxT('js.m_sa.26ee0245','Lỗi kết nối máy chủ'):'Lỗi kết nối máy chủ'));
        }
    },

    renderPackagesModal(data) {
        const tenant = data.tenant || {};
        const summary = data.summary || {};
        const docs = data.documents || [];

        this.currentPackageTenantCode = tenant.tenant_code || '';

        // Header info
        const badgeEl = document.getElementById('pkg-modal-badge');
        const nameEl = document.getElementById('pkg-modal-store-name');
        const dirEl = document.getElementById('pkg-storage-dir');
        const countEl = document.getElementById('pkg-doc-count');

        if (badgeEl) badgeEl.textContent = tenant.tenant_code;
        if (nameEl) nameEl.textContent = `${tenant.store_name} ${window.cnxT?window.cnxT('js.m_sa.25562f26','• Gói:'):'• Gói:'} ${tenant.plan_name} ${window.cnxT?window.cnxT('js.m_sa.5a249c8c','(Hạn:'):'(Hạn:'} ${new Date(tenant.expire_date).toLocaleDateString('vi-VN')})`;
        if (dirEl) dirEl.textContent = `master/packages/${tenant.tenant_code}/`;
        if (countEl) countEl.textContent = docs.length;

        // KPI Status Cards
        const kpiContract = document.getElementById('pkg-kpi-contract');
        const kpiInvoice = document.getElementById('pkg-kpi-invoice');
        const kpiHandover = document.getElementById('pkg-kpi-handover');
        const kpiRelease = document.getElementById('pkg-kpi-release');
        const btnDownloadZip = document.getElementById('btn-pkg-download-zip');
        const btnGenRel = document.getElementById('btn-pkg-generate-release');
        const wfBar = document.getElementById('pkg-workflow-bar');
        const wfHint = document.getElementById('pkg-workflow-hint');
        const btnTrial = document.getElementById('btn-pkg-trial-7d');
        const btnPay = document.getElementById('btn-pkg-confirm-pay');
        const btnOverride = document.getElementById('btn-pkg-override');

        const stage = summary.workflow_stage || 'pending_contract';
        const isTrial = summary.release_mode === 'trial';
        const isPaid = !!summary.payment_confirmed || !!summary.has_invoice;
        const canGen = !!summary.can_generate_release;

        if (wfBar) {
            const steps = [
                { label: (window.cnxT?window.cnxT('js.m_sa.6f55715f','1. Khởi Tạo'):'1. Khởi Tạo'), dept: 'Sales', done: true, active: false },
                { label: (window.cnxT?window.cnxT('js.m_sa.49b662c8','2. Hợp Đồng'):'2. Hợp Đồng'), dept: 'Sales', done: !!summary.has_contract, active: stage === 'pending_contract' },
                { label: (window.cnxT?window.cnxT('js.m_sa.0ac42e97','3. Thanh Toán'):'3. Thanh Toán'), dept: (window.cnxT?window.cnxT('js.m_sa.5612e814','Kế toán'):'Kế toán'), done: isPaid, active: stage === 'pending_payment' },
                { label: (window.cnxT?window.cnxT('js.m_sa.e0b9655c','4. Đóng Gói & Cài'):'4. Đóng Gói & Cài'), dept: (window.cnxT?window.cnxT('js.m_sa.6076bd4f','Kỹ thuật'):'Kỹ thuật'), done: !!summary.has_release && canGen, active: stage === 'ready_to_install' || isTrial },
                { label: (window.cnxT?window.cnxT('js.m_sa.543db43a','5. Nghiệm Thu'):'5. Nghiệm Thu'), dept: (window.cnxT?window.cnxT('js.m_sa.6076bd4f','Kỹ thuật'):'Kỹ thuật'), done: !!summary.has_handover, active: stage === 'pending_handover' }
            ];
            wfBar.innerHTML = steps.map(s => {
                const cls = s.done ? 'bg-emerald-500/20 text-emerald-300 border-emerald-500/40'
                    : (s.active ? 'bg-amber-500/20 text-amber-300 border-amber-500/40' : 'bg-slate-900/80 text-slate-400 border-white/10');
                return `<div class="p-1.5 rounded-lg border ${cls}">
                    <div>${s.done ? '✓ ' : ''}${s.label}</div>
                    <div class="text-[9px] opacity-80">${s.dept}</div>
                </div>`;
            }).join('');
        }
        if (wfHint) {
            if (isTrial) {
                wfHint.innerHTML = (window.cnxT?window.cnxT('js.m_sa.0ca4e14e','<span class="text-sky-300 font-bold">Chế độ Dùng Thử 07 Ngày:</span> Đã mở khóa đóng gói bản Trial. Chờ Sales/Kế toán chốt Hợp đồng &amp; Thanh toán để nâng lên chính thức.'):'<span class="text-sky-300 font-bold">Chế độ Dùng Thử 07 Ngày:</span> Đã mở khóa đóng gói bản Trial. Chờ Sales/Kế toán chốt Hợp đồng &amp; Thanh toán để nâng lên chính thức.');
            } else if (!canGen) {
                wfHint.innerHTML = (window.cnxT?window.cnxT('js.m_sa.31247a76','<span class="text-amber-300 font-bold">Đang khóa đóng gói chính thức:</span> Cần upload Hợp đồng + Xác nhận thanh toán/VAT (hoặc Cấp Dùng Thử 07 Ngày).'):'<span class="text-amber-300 font-bold">Đang khóa đóng gói chính thức:</span> Cần upload Hợp đồng + Xác nhận thanh toán/VAT (hoặc Cấp Dùng Thử 07 Ngày).');
            } else if (!summary.has_handover) {
                wfHint.innerHTML = (window.cnxT?window.cnxT('js.m_sa.931088e2','<span class="text-emerald-300 font-bold">Đã mở khóa đóng gói:</span> Kỹ thuật đóng gói, cài đặt tại quán và upload Biên bản nghiệm thu để kích hoạt bảo hành.'):'<span class="text-emerald-300 font-bold">Đã mở khóa đóng gói:</span> Kỹ thuật đóng gói, cài đặt tại quán và upload Biên bản nghiệm thu để kích hoạt bảo hành.');
            } else {
                wfHint.innerHTML = `<span class="text-emerald-400 font-bold">${window.cnxT?window.cnxT('js.m_sa.fc96096d','Đã nghiệm thu &amp; bảo hành:'):'Đã nghiệm thu &amp; bảo hành:'}</span> Đến ${summary.warranty_until || (window.cnxT?window.cnxT('js.m_sa.046c4f15','theo hợp đồng'):'theo hợp đồng')}.`;
            }
        }
        if (btnTrial) btnTrial.style.display = (isTrial || isPaid || stage === 'active') ? 'none' : 'inline-flex';
        if (btnPay) btnPay.style.display = isPaid ? 'none' : 'inline-flex';
        if (btnOverride) btnOverride.style.display = (canGen || this.currentRoleView !== 'super_admin') ? 'none' : 'inline-flex';
        if (btnGenRel) {
            btnGenRel.disabled = !canGen;
            btnGenRel.classList.toggle('opacity-50', !canGen);
            btnGenRel.classList.toggle('cursor-not-allowed', !canGen);
            const lbl = btnGenRel.querySelector('span');
            if (lbl) lbl.textContent = isTrial ? 'Đóng Gói Bản Trial (7 Ngày)' : (window.cnxT?window.cnxT('ui.sa_html.button_d3e2aaee','Đóng Gói Bộ Cài'):'Đóng Gói Bộ Cài');
        }

        if (kpiContract) {
            kpiContract.innerHTML = summary.has_contract ? 
                `<i class="fas fa-circle-check text-emerald-400"></i> <span class="text-emerald-400">${window.cnxT?window.cnxT('ui.sa_html.span_8f19e552','Đã Ký Kết'):'Đã Ký Kết'}</span>` : 
                `<i class="fas fa-circle-exclamation text-amber-400"></i> <span class="text-amber-400">${window.cnxT?window.cnxT('js.m_sa.7dc4b66a','Chưa Có Hợp Đồng'):'Chưa Có Hợp Đồng'}</span>`;
        }
        if (kpiInvoice) {
            kpiInvoice.innerHTML = summary.has_invoice ? 
                `<i class="fas fa-circle-check text-emerald-400"></i> <span class="text-emerald-400">${window.cnxT?window.cnxT('ui.sa_html.span_c0989c27','Đã Xuất VAT'):'Đã Xuất VAT'}</span>` : 
                `<i class="fas fa-circle-exclamation text-amber-400"></i> <span class="text-amber-400">${window.cnxT?window.cnxT('js.m_sa.b1aa90f2','Chưa Xuất VAT'):'Chưa Xuất VAT'}</span>`;
        }
        if (kpiHandover) {
            kpiHandover.innerHTML = summary.has_handover ? 
                `<i class="fas fa-circle-check text-emerald-400"></i> <span class="text-emerald-400">${window.cnxT?window.cnxT('ui.sa_html.span_3bceef14','Đã Nghiệm Thu'):'Đã Nghiệm Thu'}</span>` : 
                `<i class="fas fa-clock text-amber-400"></i> <span class="text-amber-400">${window.cnxT?window.cnxT('js.m_sa.97a2e04f','Chờ Nghiệm Thu'):'Chờ Nghiệm Thu'}</span>`;
        }
        if (kpiRelease) {
            kpiRelease.innerHTML = summary.has_release ? 
                `<i class="fas fa-box-open text-amber-400"></i> <span class="text-amber-300">${window.cnxT?window.cnxT('js.m_sa.770d2223','Đã Đóng Gói'):'Đã Đóng Gói'}</span>` : 
                `<i class="fas fa-circle-question text-slate-400"></i> <span class="text-slate-400">${window.cnxT?window.cnxT('js.m_sa.a6622242','Chưa Tạo Gói'):'Chưa Tạo Gói'}</span>`;
        }

        if (btnDownloadZip) {
            const dlPath = summary.release_exe_path || summary.release_zip_path;
            if (summary.has_release && dlPath) {
                btnDownloadZip.href = `/api/download_package?file=${encodeURIComponent(dlPath)}`;
                btnDownloadZip.setAttribute('download', dlPath.split('/').pop() || 'CyberNexus_Setup.exe');
                const dlLbl = btnDownloadZip.querySelector('span');
                if (dlLbl) dlLbl.textContent = isTrial ? 'Tải Bộ Cài [TRIAL 07 NGÀY]' : (window.cnxT?window.cnxT('js.m_sa.c746bd3e','Tải Bộ Cài [CHÍNH THỨC]'):'Tải Bộ Cài [CHÍNH THỨC]');
                btnDownloadZip.classList.remove('hidden');
                btnDownloadZip.style.display = 'inline-flex';
            } else {
                btnDownloadZip.href = '#';
                btnDownloadZip.classList.add('hidden');
                btnDownloadZip.style.display = 'none';
            }
        }

        // Render 3 clean tabs: (1) Đóng Gói & Tài Khoản, (2) 5 Biểu Mẫu Pháp Lý, (3) Hồ Sơ Đã Ký (Upload)
        const releaseListEl = document.getElementById('pkg-release-list');
        const tplListEl = document.getElementById('pkg-templates-list');
        const signedListEl = document.getElementById('pkg-documents-tbody');
        const cntTplEl = document.getElementById('pkg-cnt-templates');
        const cntSignedEl = document.getElementById('pkg-cnt-signed');

        const catNames = {
            'contracts': '<span class="px-2 py-0.5 rounded text-[10px] bg-sky-500/20 text-sky-300 border border-sky-500/30">Hợp Đồng</span>',
            'invoices': '<span class="px-2 py-0.5 rounded text-[10px] bg-emerald-500/20 text-emerald-300 border border-emerald-500/30">Hóa Đơn VAT</span>',
            'handover': '<span class="px-2 py-0.5 rounded text-[10px] bg-purple-500/20 text-purple-300 border border-purple-500/30">Biên Bản Bàn Giao</span>',
            'quotes': '<span class="px-2 py-0.5 rounded text-[10px] bg-cyan-500/20 text-cyan-300 border border-cyan-500/30">Báo Giá</span>',
            'terms': '<span class="px-2 py-0.5 rounded text-[10px] bg-rose-500/20 text-rose-300 border border-rose-500/30">Điều Khoản</span>',
            'warranty': '<span class="px-2 py-0.5 rounded text-[10px] bg-teal-500/20 text-teal-300 border border-teal-500/30">Bảo Hành</span>',
            'release': '<span class="px-2 py-0.5 rounded text-[10px] bg-amber-500/20 text-amber-300 border border-amber-500/30 font-bold">Gói Cài Đặt</span>',
            'setup_exe': '<span class="px-2 py-0.5 rounded text-[10px] bg-emerald-500/20 text-emerald-300 border border-emerald-500/30 font-bold">Bộ Cài 1-Click</span>',
            'credentials': '<span class="px-2 py-0.5 rounded text-[10px] bg-indigo-500/20 text-indigo-300 border border-indigo-500/30">Tài Khoản Khởi Tạo</span>',
            'other': '<span class="px-2 py-0.5 rounded text-[10px] bg-slate-500/20 text-slate-300 border border-slate-500/30">Biểu Mẫu</span>'
        };

        const tplToSignedCat = {
            'hop_dong_dich_vu.html': 'contracts',
            'bien_ban_ban_giao_nghiem_thu.html': 'handover',
            'bao_gia_dich_vu.html': 'quotes',
            'dieu_khoan_su_dung_ban_quyen.html': 'terms',
            'phieu_bao_hanh_ky_thuat.html': 'warranty'
        };
        const signedByCat = {};
        docs.forEach(d => {
            const isSignedDoc = (d.status === 'signed') || String(d.file_name || '').toLowerCase().includes('_signed') || ['contracts', 'invoices', 'handover', 'quotes', 'terms', 'warranty'].includes(d.category);
            if (isSignedDoc && !signedByCat[d.category] && d.file_name !== 'THONG_TIN_DANG_NHAP_BAN_DAU.txt') {
                signedByCat[d.category] = d;
            }
        });

        const renderDocCard = (doc) => {
            const kb = (doc.file_size / 1024).toFixed(1);
            const sizeStr = doc.file_size >= 1048576 ? `${(doc.file_size / 1048576).toFixed(1)} MB` : `${kb} KB`;
            const dateStr = doc.created_at ? new Date(doc.created_at).toLocaleString('vi-VN') : '--';
            const catBadge = catNames[doc.category] || `<span class="px-2 py-0.5 rounded text-[10px] bg-slate-800 text-slate-400">${doc.category}</span>`;
            const isHtmlTpl = (doc.file_ext === 'html' || (doc.file_name || '').endsWith('.html'));
            const mappedSigned = isHtmlTpl ? signedByCat[tplToSignedCat[doc.file_name]] : null;
            const isSignedFile = (doc.status === 'signed') || String(doc.file_name || '').toLowerCase().includes('_signed');
            const viewTargetPath = mappedSigned ? mappedSigned.file_path : doc.file_path;
            const signedBadge = isSignedFile
                ? `<span class="px-1.5 py-0.2 rounded-full text-[9px] bg-emerald-500/20 text-emerald-300 border border-emerald-500/40 font-bold whitespace-nowrap"><i class="fas fa-circle-check mr-0.5"></i>Đã Ký</span>`
                : (mappedSigned ? `<span class="px-1.5 py-0.2 rounded-full text-[9px] bg-emerald-500/20 text-emerald-300 border border-emerald-500/40 font-bold whitespace-nowrap" title="Đã upload bản ký: ${mappedSigned.file_name}"><i class="fas fa-circle-check mr-0.5"></i>Đã có bản Signed</span>` : '');

            return `
                <div class="rounded-xl border border-white/10 bg-slate-900/75 hover:border-sky-400/35 hover:bg-slate-900/95 transition-all px-3.5 py-2.5 flex flex-wrap items-center justify-between gap-3">
                    <div class="min-w-0 flex-1 space-y-0.5">
                        <div class="flex items-center gap-2 flex-wrap">
                            <i class="fas ${isSignedFile || mappedSigned ? 'fa-circle-check text-emerald-400' : (doc.category === 'release' || doc.category === 'setup_exe' ? 'fa-box-archive text-amber-400' : 'fa-file-lines text-sky-400')} text-xs shrink-0"></i>
                            <span class="font-bold text-xs text-sky-200">${doc.title || doc.file_name}</span>
                            ${catBadge}
                            ${signedBadge}
                        </div>
                        <div class="text-[11px] text-slate-400 leading-snug break-words">
                            <span class="font-mono text-slate-300">${doc.file_name}</span>
                            <span class="mx-1.5 text-slate-600">•</span>
                            <span class="font-mono text-amber-300/90">${sizeStr}</span>
                            <span class="mx-1.5 text-slate-600">•</span>
                            <span>${dateStr}</span>
                        </div>
                    </div>
                    <div class="flex items-center gap-1.5 shrink-0">
                        ${(isHtmlTpl || isSignedFile) ? `
                            <button type="button" onclick="SuperAdmin.previewStoreDocument('${viewTargetPath}')" class="btn-glass text-[11px] py-1 px-2.5 bg-emerald-600/20 hover:bg-emerald-600/40 text-emerald-300 border border-emerald-500/35 font-bold inline-flex items-center gap-1 whitespace-nowrap">
                                <i class="fas fa-eye"></i> <span>${mappedSigned ? 'Xem Bản Ký' : 'Xem / In PDF'}</span>
                            </button>
                        ` : ''}
                        ${isHtmlTpl ? `
                            <button type="button" onclick="SuperAdmin.editStoreTemplate('${doc.file_name}')" class="btn-glass text-[11px] py-1 px-2.5 bg-amber-600/20 hover:bg-amber-600/40 text-amber-300 border border-amber-500/35 font-bold inline-flex items-center gap-1 whitespace-nowrap">
                                <i class="fas fa-pen"></i> <span>Sửa</span>
                            </button>
                        ` : ''}
                        <a href="/api/download_package?file=${encodeURIComponent(doc.file_path)}" download="${doc.file_name || ''}" class="btn-glass text-[11px] py-1 px-2.5 bg-sky-600/25 hover:bg-sky-600/45 text-sky-200 border border-sky-500/40 font-bold inline-flex items-center gap-1 whitespace-nowrap">
                            <i class="fas fa-download"></i> <span>Tải</span>
                        </a>
                        ${!isHtmlTpl ? `
                            <button type="button" onclick="SuperAdmin.deleteTenantDocument(${doc.id})" class="btn-glass text-[11px] py-1 px-2 bg-rose-500/10 hover:bg-rose-600/40 text-rose-400 hover:text-white border border-rose-500/35 inline-flex items-center justify-center" title="Xóa tài liệu">
                                <i class="fas fa-trash"></i>
                            </button>
                        ` : ''}
                    </div>
                </div>
            `;
        };

        const tplDocs = docs.filter(d => d.file_ext === 'html' || String(d.file_name || '').endsWith('.html'));
        const relDocs = docs.filter(d => d.category === 'release' || d.category === 'setup_exe' || d.category === 'credentials');
        const signedDocs = docs.filter(d => !tplDocs.includes(d) && !relDocs.includes(d));

        if (cntTplEl) cntTplEl.textContent = tplDocs.length;
        if (cntSignedEl) cntSignedEl.textContent = signedDocs.length;

        if (releaseListEl) {
            releaseListEl.innerHTML = relDocs.length
                ? relDocs.map(renderDocCard).join('')
                : `<div class="rounded-xl border border-white/10 bg-slate-950/40 text-center py-4 text-xs text-slate-400">Chưa có bộ cài đặt nào. Bấm <b>Đóng Gói Bộ Cài</b> ở trên để tạo gói 1-Click (.EXE trong .ZIP).</div>`;
        }
        if (tplListEl) {
            tplListEl.innerHTML = tplDocs.length
                ? tplDocs.map(renderDocCard).join('')
                : `<div class="rounded-xl border border-white/10 bg-slate-950/40 text-center py-5 text-xs text-slate-400">Chưa có biểu mẫu pháp lý cho quán này.</div>`;
        }
        if (signedListEl) {
            signedListEl.innerHTML = signedDocs.length
                ? signedDocs.map(renderDocCard).join('')
                : `<div class="rounded-xl border border-white/10 bg-slate-950/40 text-center py-5 text-xs text-slate-400">Chưa có hồ sơ đã ký nào được tải lên. Hãy chọn file Ảnh/PDF đã ký ở form trên để tải lên.</div>`;
        }
    },

    async uploadTenantDocument(event) {
        event.preventDefault();
        const tid = this.currentPackageTenantId;
        const tcode = this.currentPackageTenantCode;
        if (!tid) return;

        const category = document.getElementById('pkg-upload-category')?.value || 'contracts';
        const title = document.getElementById('pkg-upload-title')?.value.trim() || (window.cnxT?window.cnxT('js.m_sa.f817eb26','Tài liệu đính kèm'):'Tài liệu đính kèm');
        const fileInput = document.getElementById('pkg-upload-file');

        if (!fileInput || !fileInput.files || fileInput.files.length === 0) {
            alert((window.cnxT?window.cnxT('js.m_sa.72b27292','Vui lòng chọn một tệp tin hợp lệ!'):'Vui lòng chọn một tệp tin hợp lệ!'));
            return;
        }
        const chosenFile = fileInput.files[0];
        const lowName = String(chosenFile.name || '').toLowerCase();
        if (!(/\.(pdf|png|jpe?g|webp)$/).test(lowName)) {
            alert('Chỉ cho phép tải lên file Ảnh (PNG, JPG, WEBP) hoặc PDF đã ký!');
            fileInput.value = '';
            return;
        }

        const formData = new FormData();
        formData.append('tenant_id', tid);
        formData.append('tenant_code', tcode);
        formData.append('category', category);
        formData.append('title', title);
        formData.append('document_file', fileInput.files[0]);

        const btn = document.getElementById('btn-pkg-upload');
        if (btn) btn.disabled = true;

        try {
            const res = await fetch('/api/super_admin?action=upload_tenant_document', {
                method: 'POST',
                body: formData
            });
            const data = await res.json();
            if (data.success) {
                alert(data.message || (window.cnxT?window.cnxT('js.m_sa.013a15b8','Đã tải lên tài liệu thành công!'):'Đã tải lên tài liệu thành công!'));
                document.getElementById('pkg-upload-title').value = '';
                fileInput.value = '';
                await this.loadTenantPackages(tid);
            } else {
                alert(data.message || (window.cnxT?window.cnxT('js.m_sa.d69c0b13','Lỗi khi tải lên tài liệu'):'Lỗi khi tải lên tài liệu'));
            }
        } catch (err) {
            console.error('uploadTenantDocument error:', err);
            alert((window.cnxT?window.cnxT('js.m_sa.26ee0245','Lỗi kết nối máy chủ'):'Lỗi kết nối máy chủ'));
        } finally {
            if (btn) btn.disabled = false;
        }
    },

    toggleTrashView() {
        const sel = document.getElementById('tenant-filter-status');
        if (!sel) return;
        sel.value = (sel.value === 'deleted') ? '' : 'deleted';
        this.loadTenants();
    },

    async softDeleteTenant(tid, tcode) {
        const reason = prompt(`${window.cnxT?window.cnxT('js.m_sa.ede9c89c','Chuyển quán ['):'Chuyển quán ['}${tcode}${window.cnxT?window.cnxT('js.m_sa.3a0e3f16','] vào Thùng rác (Trash)?\\n(Không xóa vĩnh viễn — có thể xem lại & khôi phục bất cứ lúc nào)\\n\\nNhập lý do chuyển vào Thùng rác:'):'] vào Thùng rác (Trash)?\\n(Không xóa vĩnh viễn — có thể xem lại & khôi phục bất cứ lúc nào)\\n\\nNhập lý do chuyển vào Thùng rác:'}`, (window.cnxT?window.cnxT('js.m_sa.147eec7b','Ngưng hợp tác / Tạo nhầm'):'Ngưng hợp tác / Tạo nhầm'));
        if (reason === null) return;
        const res = await fetch('/api/super_admin?action=soft_delete_tenant', {
            method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ tenant_id: tid, reason })
        }).then(r => r.json());
        alert(res.message || (window.cnxT?window.cnxT('js.m_sa.745b8310','Đã chuyển vào Thùng rác'):'Đã chuyển vào Thùng rác'));
        if (res.success) { this.loadTenants(); this.loadDashboard(); }
    },

    async restoreTenant(tid, tcode) {
        if (!confirm(`${window.cnxT?window.cnxT('js.m_sa.899e2eac','Khôi phục quán ['):'Khôi phục quán ['}${tcode}${window.cnxT?window.cnxT('js.m_sa.e2a18835','] từ Thùng rác về danh sách hoạt động?'):'] từ Thùng rác về danh sách hoạt động?'}`)) return;
        const res = await fetch('/api/super_admin?action=restore_tenant', {
            method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ tenant_id: tid })
        }).then(r => r.json());
        alert(res.message || (window.cnxT?window.cnxT('js.m_sa.85217ecd','Đã khôi phục'):'Đã khôi phục'));
        if (res.success) { this.loadTenants(); this.loadDashboard(); }
    },

    previewStoreDocument(filePath) {
        window.open('/' + String(filePath || '').replace(/^\/+/, ''), '_blank');
    },

    async editStoreTemplate(fileName) {
        const tid = this.currentPackageTenantId;
        this.closeModal('modal-tenant-packages');
        this.activeLegalTemplateFile = fileName;
        this.switchTab('templates');
        setTimeout(() => {
            const sel = document.getElementById('tpl-preview-tenant');
            if (sel && tid) sel.value = String(tid);
        }, 250);
    },

    async generateTenantRelease() {
        const tid = this.currentPackageTenantId;
        const tcode = this.currentPackageTenantCode;
        if (!tid) return;

        const btn = document.getElementById('btn-pkg-generate-release');
        const origHtml = btn ? btn.innerHTML : '';
        if (btn) {
            btn.disabled = true;
            btn.innerHTML = `<i class="fas fa-spinner fa-spin"></i> <span>Đang đóng gói (.EXE trong .ZIP)...</span>`;
        }
        this._showPkgFeedback('<i class="fas fa-spinner fa-spin mr-1.5"></i>Đang đóng gói bộ cài 1-Click (.EXE bọc trong .ZIP), vui lòng chờ khoảng 10–15 giây...', 'info');

        try {
            const res = await fetch('/api/super_admin?action=generate_tenant_release', {
                method: 'POST',
                credentials: 'same-origin',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ tenant_id: tid, tenant_code: tcode })
            });
            const data = await res.json();
            if (data.success) {
                this._showPkgFeedback('✅ ' + (data.message || 'Đã đóng gói thành công bộ cài đặt!'), 'success');
                await this.loadTenantPackages(tid);
                if (this.loadTenants) this.loadTenants();
            } else {
                this._showPkgFeedback('❌ ' + (data.message || 'Lỗi khi đóng gói bộ cài!'), 'error');
            }
        } catch (err) {
            console.error('generateTenantRelease error:', err);
            this._showPkgFeedback('❌ Lỗi kết nối máy chủ khi đóng gói: ' + (err.message || err), 'error');
        } finally {
            if (btn) {
                btn.disabled = false;
                btn.innerHTML = origHtml;
            }
        }
    },

    async deleteTenantDocument(docId) {
        if (!confirm((window.cnxT?window.cnxT('js.m_sa.cbe1a000','Bạn có chắc chắn muốn xóa tài liệu này khỏi kho hồ sơ?'):'Bạn có chắc chắn muốn xóa tài liệu này khỏi kho hồ sơ?'))) return;
        try {
            const res = await fetch('/api/super_admin?action=delete_tenant_document', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ document_id: docId })
            });
            const data = await res.json();
            if (data.success) {
                await this.loadTenantPackages(this.currentPackageTenantId);
            } else {
                alert(data.message || (window.cnxT?window.cnxT('js.m_sa.c8f3e130','Lỗi khi xóa tài liệu'):'Lỗi khi xóa tài liệu'));
            }
        } catch (err) {
            console.error('deleteTenantDocument error:', err);
            alert((window.cnxT?window.cnxT('js.m_sa.26ee0245','Lỗi kết nối máy chủ'):'Lỗi kết nối máy chủ'));
        }
    },

    // ========================================================
    // RBAC: PHÂN QUYỀN BỘ PHẬN & NHÂN SỰ
    // ========================================================
    currentRoleView: 'super_admin',
    staffUsersList: [],
    rawAuditLogsList: [],

    switchRoleView(role) {
        this.currentRoleView = role;
        const selector = document.getElementById('saas-role-selector');
        if (selector) selector.value = role;

        const roleNames = {
            'super_admin': (window.cnxT?window.cnxT('js.m_sa.76057883','Ban Giám Đốc (SuperAdmin - Toàn Quyền)'):'Ban Giám Đốc (SuperAdmin - Toàn Quyền)'),
            'technical': (window.cnxT?window.cnxT('js.m_sa.f225ee9c','Phòng Kỹ Thuật & Triển Khai (Tech Lead)'):'Phòng Kỹ Thuật & Triển Khai (Tech Lead)'),
            'finance': (window.cnxT?window.cnxT('js.m_sa.856384c7','Phòng Kế Toán - Tài Chính (Finance)'):'Phòng Kế Toán - Tài Chính (Finance)'),
            'sales': (window.cnxT?window.cnxT('js.m_sa.420bbef8','Phòng Kinh Doanh & CSKH (Sales)'):'Phòng Kinh Doanh & CSKH (Sales)'),
            'auditor': (window.cnxT?window.cnxT('js.m_sa.b2395899','Ban Kiểm Toán & Tuân Thủ (Audit Read-only)'):'Ban Kiểm Toán & Tuân Thủ (Audit Read-only)'),
            'reseller': 'Đại Lý Phân Phối (Reseller Portal)'
        };
        console.log(`${window.cnxT?window.cnxT('js.m_sa.5ace5015','[RBAC] Chuyển đổi góc nhìn phân quyền sang:'):'[RBAC] Chuyển đổi góc nhìn phân quyền sang:'} ${roleNames[role] || role}`);
        this.applyRoleViewEnforcement(role);
    },

    applyRoleViewEnforcement(role) {
        const navIds = ['dashboard', 'tenants', 'billing', 'resellers', 'plans', 'staff', 'ai-vault', 'settings', 'templates', 'audit', 'mysql-backup', 'cluster'];
        navIds.forEach(id => {
            const el = document.getElementById('nav-tab-' + id);
            if (el) el.style.display = '';
        });

        const hideNavs = (ids) => ids.forEach(id => {
            const el = document.getElementById('nav-tab-' + id);
            if (el) el.style.display = 'none';
        });

        const btnAddRes = document.getElementById('btn-add-reseller');
        if (btnAddRes) btnAddRes.style.display = (role === 'reseller') ? 'none' : '';

        document.querySelectorAll('button[type="submit"]').forEach(b => { b.disabled = false; });

        const elPillReset = document.getElementById('hdr-node-telemetry-pill');
        if (elPillReset) elPillReset.style.display = '';
        const elRoleSwReset = document.getElementById('hdr-role-switcher-wrap');
        if (elRoleSwReset) elRoleSwReset.style.display = '';

        if (role === 'technical') {
            hideNavs(['billing', 'resellers', 'plans', 'staff', 'ai-vault', 'settings']);
        } else if (role === 'finance') {
            hideNavs(['staff', 'ai-vault', 'settings', 'templates']);
        } else if (role === 'sales') {
            hideNavs(['staff', 'ai-vault', 'settings', 'audit']);
        } else if (role === 'auditor') {
            hideNavs(['staff', 'ai-vault', 'settings']);
            document.querySelectorAll('button[type="submit"]:not(#btn-login-submit)').forEach(b => {
                b.disabled = true;
            });
        } else if (role === 'reseller') {
            hideNavs(['dashboard', 'billing', 'plans', 'staff', 'ai-vault', 'theme-studio', 'settings', 'templates', 'audit', 'mysql-backup', 'cluster']);
            const elPill = document.getElementById('hdr-node-telemetry-pill');
            if (elPill) elPill.style.display = 'none';
            const elRoleSw = document.getElementById('hdr-role-switcher-wrap');
            if (elRoleSw) elRoleSw.style.display = 'none';
            const elEnvBar = document.getElementById('cnx-env-guard-bar');
            if (elEnvBar) elEnvBar.remove();
            const elTitle = document.getElementById('sa-brand-title');
            if (elTitle) elTitle.textContent = 'CYBERNEXUS PARTNER';
            const elVer = document.getElementById('sa-brand-version');
            if (elVer) elVer.textContent = 'Partner Portal';
            const elSub = document.getElementById('sa-brand-subtitle');
            if (elSub) elSub.textContent = 'Cổng Đối Tác Phân Phối & Cấp Bản Quyền';
            const elResTitle = document.getElementById('reseller-page-title');
            if (elResTitle) elResTitle.innerHTML = '<i class="fas fa-handshake text-teal-400"></i> Tổng Quan &amp; Ví Ký Quỹ Đối Tác';
            const elResSub = document.getElementById('reseller-page-subtitle');
            if (elResSub) elResSub.textContent = 'Theo dõi số dư ví ký quỹ, hạng chiết khấu, cấp License Key tức thì và nhận bộ cài POS trực tiếp';
            const navTenSpan = document.querySelector('#nav-tab-tenants span');
            if (navTenSpan) navTenSpan.textContent = 'Cửa Hàng Của Tôi';
            const navResSpan = document.querySelector('#nav-tab-resellers span');
            if (navResSpan) navResSpan.textContent = 'Tổng Quan & Ví Đại Lý';
            if (typeof this.loadTenants === 'function') this.loadTenants();
        }
    },

    async resetHardwareLock(tenantId, tenantCode) {
        if (!confirm(`${window.cnxT?window.cnxT('js.m_sa.4c260611','Bạn có chắc chắn muốn MỞ KHÓA MÁY TRẠM cho cửa hàng ['):'Bạn có chắc chắn muốn MỞ KHÓA MÁY TRẠM cho cửa hàng ['}${tenantCode}${window.cnxT?window.cnxT('js.m_sa.be14a4e8',']?\\n\\nHành động này sẽ giải phóng Hardware GUID cũ, cho phép chủ quán hoặc kỹ thuật viên kích hoạt máy POS mới.'):']?\\n\\nHành động này sẽ giải phóng Hardware GUID cũ, cho phép chủ quán hoặc kỹ thuật viên kích hoạt máy POS mới.'}`)) return;
        try {
            const res = await fetch('/api/super_admin?action=reset_hardware_lock', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ tenant_id: tenantId, tenant_code: tenantCode })
            });
            const data = await res.json();
            alert(data.message || (data.success ? 'Đã mở khóa phần cứng thành công!' : (window.cnxT?window.cnxT('js.m_sa.f05de904','Lỗi mở khóa'):'Lỗi mở khóa')));
            if (data.success) {
                this.loadTenants();
            }
        } catch (e) {
            console.error('resetHardwareLock error:', e);
            alert((window.cnxT?window.cnxT('js.m_sa.26ee0245','Lỗi kết nối máy chủ'):'Lỗi kết nối máy chủ'));
        }
    },

    async resetOwnerPin(tenantId, tenantCode) {
        if (!confirm(`${window.cnxT?window.cnxT('js.m_sa.2e44a0db','Xác nhận RESET PIN 6 SỐ MẶC ĐỊNH cho quán ['):'Xác nhận RESET PIN 6 SỐ MẶC ĐỊNH cho quán ['}${tenantCode}${window.cnxT?window.cnxT('js.m_sa.18d682bf',']?\\n\\n• Hệ thống sẽ đặt lại PIN chủ quán về 6 số mặc định (dùng 1 lần, bắt buộc đổi).\\n• Tự động gửi lại file DEFAULT_OWNER_PIN.txt và bật chấm xanh thông báo trên Control Center của quán.'):']?\\n\\n• Hệ thống sẽ đặt lại PIN chủ quán về 6 số mặc định (dùng 1 lần, bắt buộc đổi).\\n• Tự động gửi lại file DEFAULT_OWNER_PIN.txt và bật chấm xanh thông báo trên Control Center của quán.'}`)) return;
        try {
            const res = await fetch('/api/super_admin?action=reset_store_owner_pin', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ tenant_id: tenantId, tenant_code: tenantCode })
            });
            const data = await res.json();
            alert(data.message || (data.success ? 'Đã gửi lệnh Reset PIN mặc định!' : (window.cnxT?window.cnxT('js.m_sa.97d3b30d','Lỗi reset PIN'):'Lỗi reset PIN')));
        } catch (e) {
            console.error('resetOwnerPin error:', e);
            alert((window.cnxT?window.cnxT('js.m_sa.26ee0245','Lỗi kết nối máy chủ'):'Lỗi kết nối máy chủ'));
        }
    },

    // --- 7. QUẢN LÝ NHÂN SỰ BỘ PHẬN (STAFF RBAC) ---
    async loadStaffUsers() {
        const tbody = document.getElementById('staff-table-tbody');
        if (tbody) {
            tbody.innerHTML = `<tr><td colspan="7" class="text-center py-6 text-slate-400"><i class="fas fa-spinner fa-spin mr-2"></i>${window.cnxT?window.cnxT('js.m_sa.667fab03','Đang tải dữ liệu nhân viên...'):'Đang tải dữ liệu nhân viên...'}</td></tr>`;
        }

        try {
            const res = await fetch('/api/super_admin?action=get_staff_users');
            const data = await res.json();
            if (data.success && Array.isArray(data.data)) {
                this.staffUsersList = data.data;
                this.renderStaffTable(this.staffUsersList);
            }
        } catch (e) {
            console.error('loadStaffUsers error:', e);
            if (tbody) tbody.innerHTML = `<tr><td colspan="7" class="text-center py-6 text-rose-400">${window.cnxT?window.cnxT('js.m_sa.445c062a','Lỗi khi tải danh sách nhân viên'):'Lỗi khi tải danh sách nhân viên'}</td></tr>`;
        }
    },

    renderStaffTable(list) {
        const tbody = document.getElementById('staff-table-tbody');
        const countEl = document.getElementById('staff-total-count');
        if (!tbody) return;

        if (countEl) countEl.innerText = list.length;

        if (list.length === 0) {
            tbody.innerHTML = `<tr><td colspan="7" class="text-center py-6 text-slate-400">${window.cnxT?window.cnxT('js.m_sa.21a59cc1','Chưa có nhân viên bộ phận nào'):'Chưa có nhân viên bộ phận nào'}</td></tr>`;
            return;
        }

        const roleBadges = {
            'super_admin': (window.cnxT?window.cnxT('js.m_sa.e2f57b3e','<span class="px-2 py-0.5 rounded-full text-[10px] font-bold bg-purple-500/20 text-purple-300 border border-purple-500/30">👑 Ban Giám Đốc</span>'):'<span class="px-2 py-0.5 rounded-full text-[10px] font-bold bg-purple-500/20 text-purple-300 border border-purple-500/30">👑 Ban Giám Đốc</span>'),
            'technical': (window.cnxT?window.cnxT('js.m_sa.bb39e41d','<span class="px-2 py-0.5 rounded-full text-[10px] font-bold bg-sky-500/20 text-sky-300 border border-sky-500/30">🛠️ Kỹ Thuật (Tech Lead)</span>'):'<span class="px-2 py-0.5 rounded-full text-[10px] font-bold bg-sky-500/20 text-sky-300 border border-sky-500/30">🛠️ Kỹ Thuật (Tech Lead)</span>'),
            'finance': (window.cnxT?window.cnxT('js.m_sa.55ac7d63','<span class="px-2 py-0.5 rounded-full text-[10px] font-bold bg-emerald-500/20 text-emerald-300 border border-emerald-500/30">💼 Kế Toán (Finance)</span>'):'<span class="px-2 py-0.5 rounded-full text-[10px] font-bold bg-emerald-500/20 text-emerald-300 border border-emerald-500/30">💼 Kế Toán (Finance)</span>'),
            'sales': '<span class="px-2 py-0.5 rounded-full text-[10px] font-bold bg-amber-500/20 text-amber-300 border border-amber-500/30">📈 Kinh Doanh (Sales)</span>',
            'auditor': (window.cnxT?window.cnxT('js.m_sa.a370bfe1','<span class="px-2 py-0.5 rounded-full text-[10px] font-bold bg-rose-500/20 text-rose-300 border border-rose-500/30">🛡️ Kiểm Toán (Auditor)</span>'):'<span class="px-2 py-0.5 rounded-full text-[10px] font-bold bg-rose-500/20 text-rose-300 border border-rose-500/30">🛡️ Kiểm Toán (Auditor)</span>')
        };

        tbody.innerHTML = list.map(u => {
            const isSuper = (u.role === 'super_admin' || u.id === 1);
            return `
                <tr class="hover:bg-white/5 transition-all">
                    <td class="py-3 px-4 font-bold text-white flex items-center gap-2.5">
                        <div class="w-8 h-8 rounded-full bg-gradient-to-tr from-indigo-600/30 to-purple-600/30 border border-indigo-500/30 flex items-center justify-center text-xs text-indigo-300 font-bold">
                            ${(u.fullname || u.username || 'U').charAt(0).toUpperCase()}
                        </div>
                        <div>
                            <div>${u.fullname || u.username}</div>
                            <div class="text-[10px] text-slate-400">${u.department || (window.cnxT?window.cnxT('js.m_sa.7c4267fc','Bộ Phận'):'Bộ Phận')}</div>
                        </div>
                    </td>
                    <td class="py-3 px-4 font-mono font-bold text-indigo-300">${u.username}</td>
                    <td class="py-3 px-4">${roleBadges[u.role] || u.role}</td>
                    <td class="py-3 px-4 text-[11px] text-slate-400">
                        <div><i class="fas fa-phone text-xs mr-1 text-slate-500"></i>${u.phone || (window.cnxT?window.cnxT('js.m_sa.a0301c23','Chưa cập nhật'):'Chưa cập nhật')}</div>
                        <div><i class="fas fa-envelope text-xs mr-1 text-slate-500"></i>${u.email || '-'}</div>
                    </td>
                    <td class="py-3 px-4 font-mono text-[11px] text-slate-400">${u.last_login_at || (window.cnxT?window.cnxT('js.m_sa.cd575ab6','Chưa đăng nhập'):'Chưa đăng nhập')}</td>
                    <td class="py-3 px-4">
                        <span class="px-2 py-0.5 rounded-full text-[10px] font-bold bg-emerald-500/15 text-emerald-300 border border-emerald-500/30">${window.cnxT?window.cnxT('js.m_sa.d1642b61','Hoạt Động'):'Hoạt Động'}</span>
                    </td>
                    <td class="py-3 px-4 text-center">
                        <div class="inline-flex items-center gap-1.5">
                            <button type="button" onclick="SuperAdmin.editStaffMember(${u.id})" class="btn-glass text-[11px] py-1 px-2.5 text-slate-300 hover:text-white" title="Sửa thông tin & phân quyền">
                                <i class="fas fa-pen"></i>
                            </button>
                            ${!isSuper ? `
                            <button type="button" onclick="SuperAdmin.deleteStaffMember(${u.id}, '${u.username}')" class="btn-glass text-[11px] py-1 px-2.5 text-rose-400 hover:text-rose-200" title="Xóa nhân viên">
                                <i class="fas fa-trash"></i>
                            </button>` : ''}
                        </div>
                    </td>
                </tr>
            `;
        }).join('');
    },

    openStaffModal() {
        document.getElementById('staff-input-id').value = '0';
        document.getElementById('staff-input-username').value = '';
        document.getElementById('staff-input-username').disabled = false;
        document.getElementById('staff-input-password').value = '';
        document.getElementById('staff-input-fullname').value = '';
        document.getElementById('staff-input-role').value = 'technical';
        document.getElementById('staff-input-dept').value = (window.cnxT?window.cnxT('ui.sa_html.ph_b6ff2d75','Phòng Kỹ Thuật & Triển Khai'):'Phòng Kỹ Thuật & Triển Khai');
        document.getElementById('staff-input-phone').value = '';
        document.getElementById('staff-input-email').value = '';
        document.getElementById('staff-modal-title').innerText = (window.cnxT?window.cnxT('ui.sa_html.h3_8d263e32','Thêm Nhân Viên Bộ Phận Mới'):'Thêm Nhân Viên Bộ Phận Mới');
        this.openModal('modal-staff-member');
    },

    editStaffMember(id) {
        const u = this.staffUsersList.find(x => x.id === id);
        if (!u) return;

        document.getElementById('staff-input-id').value = u.id;
        document.getElementById('staff-input-username').value = u.username;
        document.getElementById('staff-input-username').disabled = (u.id === 1);
        document.getElementById('staff-input-password').value = '';
        document.getElementById('staff-input-fullname').value = u.fullname || '';
        document.getElementById('staff-input-role').value = u.role || 'technical';
        document.getElementById('staff-input-dept').value = u.department || '';
        document.getElementById('staff-input-phone').value = u.phone || '';
        document.getElementById('staff-input-email').value = u.email || '';
        document.getElementById('staff-modal-title').innerText = (window.cnxT?window.cnxT('js.m_sa.c11098ba','Chỉnh Sửa Phân Quyền: '):'Chỉnh Sửa Phân Quyền: ') + u.username;
        this.openModal('modal-staff-member');
    },

    onStaffRoleChange(role) {
        const deptInput = document.getElementById('staff-input-dept');
        const depts = {
            'super_admin': (window.cnxT?window.cnxT('js.m_sa.d34f4767','Ban Giám Đốc'):'Ban Giám Đốc'),
            'technical': (window.cnxT?window.cnxT('ui.sa_html.ph_b6ff2d75','Phòng Kỹ Thuật & Triển Khai'):'Phòng Kỹ Thuật & Triển Khai'),
            'finance': (window.cnxT?window.cnxT('js.m_sa.73fad08e','Phòng Kế Toán - Tài Chính'):'Phòng Kế Toán - Tài Chính'),
            'sales': (window.cnxT?window.cnxT('js.m_sa.d3821830','Phòng Kinh Doanh & CSKH'):'Phòng Kinh Doanh & CSKH'),
            'auditor': (window.cnxT?window.cnxT('js.m_sa.92ac980c','Ban Kiểm Toán & Tuân Thủ'):'Ban Kiểm Toán & Tuân Thủ')
        };
        if (deptInput && depts[role]) {
            deptInput.value = depts[role];
        }
    },

    async saveStaffMember(e) {
        if (e && e.preventDefault) e.preventDefault();
        const id = document.getElementById('staff-input-id').value;
        const username = document.getElementById('staff-input-username').value.trim();
        const password = document.getElementById('staff-input-password').value;
        const fullname = document.getElementById('staff-input-fullname').value.trim();
        const role = document.getElementById('staff-input-role').value;
        const department = document.getElementById('staff-input-dept').value.trim();
        const phone = document.getElementById('staff-input-phone').value.trim();
        const email = document.getElementById('staff-input-email').value.trim();

        const perms = [];
        document.querySelectorAll('#staff-permissions-checkboxes input:checked').forEach(cb => {
            perms.push(cb.value);
        });

        try {
            const res = await fetch('/api/super_admin?action=save_staff_user', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({
                    id: parseInt(id) || 0,
                    username, password, fullname, role, department, phone, email,
                    permissions: JSON.stringify(perms)
                })
            });
            const data = await res.json();
            alert(data.message || (data.success ? 'Đã lưu tài khoản nhân viên!' : (window.cnxT?window.cnxT('js.m_sa.c0c66ef8','Lỗi'):'Lỗi')));
            if (data.success) {
                this.closeModal('modal-staff-member');
                this.loadStaffUsers();
            }
        } catch (err) {
            console.error('saveStaffMember error:', err);
            alert((window.cnxT?window.cnxT('js.m_sa.26ee0245','Lỗi kết nối máy chủ'):'Lỗi kết nối máy chủ'));
        }
    },

    async deleteStaffMember(id, username) {
        if (!confirm(`${window.cnxT?window.cnxT('js.m_sa.99b58399','Bạn có chắc chắn muốn xóa tài khoản nhân viên ['):'Bạn có chắc chắn muốn xóa tài khoản nhân viên ['}${username}]?`)) return;
        try {
            const res = await fetch('/api/super_admin?action=delete_staff_user', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ id })
            });
            const data = await res.json();
            alert(data.message || (data.success ? 'Đã xóa tài khoản!' : (window.cnxT?window.cnxT('js.m_sa.c0c66ef8','Lỗi'):'Lỗi')));
            if (data.success) {
                this.loadStaffUsers();
            }
        } catch (err) {
            console.error('deleteStaffMember error:', err);
            alert((window.cnxT?window.cnxT('js.m_sa.26ee0245','Lỗi kết nối máy chủ'):'Lỗi kết nối máy chủ'));
        }
    },

    // --- 8. NHẬT KÝ KIỂM TOÁN (AUDIT TRAIL) ---

    // ==========================================
    // RESELLER / DISTRIBUTOR CHANNEL MANAGEMENT
    // ==========================================

    async toggleResellerHaas(rId, allow) {
        try {
            const r = await fetch('api/haas/reseller_toggle', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                credentials: 'same-origin',
                body: JSON.stringify({ reseller_id: rId, allow: !!allow })
            });
            const d = await r.json();
            if (d.success) {
                this.loadResellers();
            } else {
                alert(d.message || 'Không thể cập nhật quyền HaaS!');
            }
        } catch (e) {
            alert('Lỗi kết nối khi cập nhật quyền HaaS!');
        }
    },

    async resetReseller2fa(rId, rCode) {
        if (!confirm(`Reset bảo mật 2FA cho đại lý ${rCode}?`)) return;
        const r = await fetch('/api/super_admin?action=reset_reseller_2fa', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ reseller_id: rId })
        });
        const d = await r.json();
        alert(d.message || 'Xong');
    },

    openResellerIssueLicenseModal(preferredResellerId) {
        const select = document.getElementById('issue-lic-reseller-select');
        if (!select) return;

        const isResellerUser = (this.currentUser?.role === 'reseller' && Number(this.currentUser?.reseller_id || 0) > 0);
        const lockedRid = isResellerUser ? Number(this.currentUser.reseller_id) : preferredResellerId;

        select.innerHTML = (window.cnxT?window.cnxT('js.m_sa.7a467435','<option value="">-- Chọn đại lý phân phối --</option>'):'<option value="">-- Chọn đại lý phân phối --</option>') +
            this.resellers.map(r => `
                <option value="${r.id}" ${r.id === lockedRid ? 'selected' : ''}>
                    ${r.reseller_code} - ${r.company_name} ${window.cnxT?window.cnxT('js.m_sa.47c51f00','(Ví:'):'(Ví:'} ${Number(r.wallet_balance || 0).toLocaleString('vi-VN')}${window.cnxT?window.cnxT('js.m_sa.6de9ae7f','đ, Giảm:'):'đ, Giảm:'} ${r.discount_percent}%)
                </option>
            `).join('');
        select.disabled = isResellerUser;

        const planSelect = document.getElementById('issue-lic-plan-select');
        if (planSelect && Array.isArray(this.plans) && this.plans.length > 0) {
            planSelect.innerHTML = this.plans.map((p, idx) => {
                const modCnt = p.module_count ?? (Array.isArray(p.modules) ? p.modules.length : 0);
                const priceYr = Number(p.price_year || 0).toLocaleString('vi-VN');
                const sel = (idx === this.plans.length - 1) ? 'selected' : '';
                return `<option value="${p.id}" data-code="${p.plan_code || ''}" ${sel}>${p.name} (${modCnt} modules - ${priceYr}đ/năm)</option>`;
            }).join('');
        }

        document.getElementById('issue-lic-store-name').value = '';
        document.getElementById('issue-lic-owner-phone').value = '';
        const elOn = document.getElementById('issue-lic-owner-name'); if (elOn) elOn.value = '';
        const elOe = document.getElementById('issue-lic-owner-email'); if (elOe) elOe.value = '';
        const elAd = document.getElementById('issue-lic-store-address'); if (elAd) elAd.value = '';
        document.getElementById('issue-lic-period').value = '1y';

        const resBox = document.getElementById('issue-lic-result-box');
        if (resBox) resBox.classList.add('hidden');

        const submitBtn = document.getElementById('btn-submit-issue-lic');
        if (submitBtn) submitBtn.disabled = false;

        this.onIssueLicResellerChange();
        this.openModal('modal-reseller-issue-license');
    },

    onIssueLicResellerChange() {
        const select = document.getElementById('issue-lic-reseller-select');
        const rId = Number(select?.value || 0);
        const r = this.resellers.find(x => x.id === rId);

        const discountText = document.getElementById('issue-lic-discount-text');
        const walletText = document.getElementById('issue-lic-wallet-text');

        if (r) {
            const tm = { bronze: (window.cnxT?window.cnxT('js.m_sa.934f6c87','🥉 Đồng'):'🥉 Đồng'), silver: (window.cnxT?window.cnxT('js.m_sa.7d4eefcf','🥈 Bạc'):'🥈 Bạc'), gold: (window.cnxT?window.cnxT('js.m_sa.32741230','🥇 Vàng'):'🥇 Vàng'), diamond: (window.cnxT?window.cnxT('js.m_sa.6064522d','💎 Kim Cương'):'💎 Kim Cương') }[r.tier] || (window.cnxT?window.cnxT('js.m_sa.32741230','🥇 Vàng'):'🥇 Vàng');
            if (discountText) discountText.innerHTML = `${tm} &bull; <b class="text-teal-300 font-mono">Chiết khấu ${r.discount_percent}%</b>`;
            if (walletText) walletText.innerText = Number(r.wallet_balance || 0).toLocaleString('vi-VN') + (window.cnxT?window.cnxT('js.m_sa.fce50cf4',' đ'):' đ');
        } else {
            if (discountText) discountText.innerText = (window.cnxT?window.cnxT('js.m_sa_ext.c41d7f02','Vui lòng chọn đại lý'):'Vui lòng chọn đại lý');
            if (walletText) walletText.innerText = (window.cnxT?window.cnxT('ui.sa_html.div_e995e897','0 đ'):'0 đ');
        }

        this.updateIssueLicPriceCalc();
    },

    updateIssueLicPriceCalc() {
        const periodEl = document.getElementById('issue-lic-period');
        const planSelect = document.getElementById('issue-lic-plan-select');
        const planVal = planSelect ? planSelect.value : '';
        const selectedPlan = (this.plans || []).find(p => String(p.id) === String(planVal) || String(p.plan_code || '').toUpperCase() === String(planVal).toUpperCase())
            || (this.plans && this.plans.length ? this.plans[this.plans.length - 1] : null);
        const isTrial = !!(selectedPlan && (String(selectedPlan.plan_code || '').toLowerCase().includes('trial') || (Number(selectedPlan.price_month || 0) === 0 && Number(selectedPlan.price_year || 0) === 0)));

        if (periodEl) {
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
                periodEl.value = '14d';
                periodEl.disabled = true;
            } else {
                periodEl.disabled = false;
                if (periodEl.value === '14d' || !periodEl.value) periodEl.value = '1y';
            }
        }
        const period = periodEl?.value || '1y';

        let msrp = 3990000;
        if (isTrial || period === '14d') {
            msrp = 0;
        } else if (selectedPlan) {
            const pMonth = Number(selectedPlan.price_month || 0);
            const pYear = Number(selectedPlan.price_year || 0);
            if (period === '1m') msrp = pMonth || 399000;
            else if (period === '3m') msrp = (pMonth || 399000) * 3;
            else if (period === '6m') msrp = (pMonth || 399000) * 6;
            else msrp = pYear || 3990000;
        } else {
            const msrpMap = { '14d': 0, '1m': 399000, '3m': 1197000, '6m': 2394000, '1y': 3990000 };
            msrp = msrpMap[period] ?? 3990000;
        }

        const select = document.getElementById('issue-lic-reseller-select');
        const rId = Number(select?.value || 0);
        const r = this.resellers.find(x => x.id === rId);
        const discPercent = r ? Number(r.discount_percent || 0) : 0;

        const discAmount = msrp * discPercent / 100;
        const finalPrice = msrp - discAmount;

        const elMsrp = document.getElementById('issue-lic-calc-msrp');
        const elDiscLabel = document.getElementById('issue-lic-calc-discount-label');
        const elDiscAmount = document.getElementById('issue-lic-calc-discount-amount');
        const elFinal = document.getElementById('issue-lic-calc-final-price');

        if (elMsrp) elMsrp.innerText = msrp.toLocaleString('vi-VN') + (window.cnxT?window.cnxT('js.m_sa.fce50cf4',' đ'):' đ');
        if (elDiscLabel) elDiscLabel.innerText = `${window.cnxT?window.cnxT('js.m_sa_ext.b0bf31ee','Chiết khấu đại lý ('):'Chiết khấu đại lý ('}${discPercent}%):`;
        if (elDiscAmount) elDiscAmount.innerText = '-' + discAmount.toLocaleString('vi-VN') + (window.cnxT?window.cnxT('js.m_sa.fce50cf4',' đ'):' đ');
        if (elFinal) elFinal.innerText = finalPrice.toLocaleString('vi-VN') + (window.cnxT?window.cnxT('js.m_sa.fce50cf4',' đ'):' đ');
        const submitBtn = document.getElementById('btn-submit-issue-lic');
        const insufficient = !!(r && Number(r.wallet_balance || 0) < finalPrice);
        if (submitBtn) {
            submitBtn.disabled = insufficient;
            submitBtn.style.opacity = insufficient ? '0.45' : '';
            submitBtn.style.cursor = insufficient ? 'not-allowed' : '';
            submitBtn.title = insufficient ? `Số dư ví không đủ (${Number(r.wallet_balance || 0).toLocaleString('vi-VN')}đ < ${finalPrice.toLocaleString('vi-VN')}đ)` : '';
        }
        let warnEl = document.getElementById('issue-lic-insufficient-warn');
        if (!warnEl && elFinal && elFinal.parentElement && elFinal.parentElement.parentElement) {
            warnEl = document.createElement('div');
            warnEl.id = 'issue-lic-insufficient-warn';
            warnEl.style.cssText = 'margin-top:8px;padding:6px 10px;border-radius:8px;background:rgba(239,68,68,0.14);border:1px solid rgba(239,68,68,0.45);color:#f87171;font-size:11px;font-weight:700;display:none;';
            elFinal.parentElement.parentElement.appendChild(warnEl);
        }
        if (warnEl) {
            if (insufficient) {
                warnEl.textContent = `⚠️ Ví đại lý không đủ số dư (${Number(r.wallet_balance || 0).toLocaleString('vi-VN')}đ < ${finalPrice.toLocaleString('vi-VN')}đ). Vui lòng nạp thêm tiền vào ví!`;
                warnEl.style.display = 'block';
            } else {
                warnEl.style.display = 'none';
            }
        }
    },

    async submitResellerIssueLicense(event) {
        if (event && event.preventDefault) event.preventDefault();

        const rId = Number(document.getElementById('issue-lic-reseller-select')?.value || 0);
        if (!rId) {
            alert((window.cnxT?window.cnxT('js.m_sa_ext.70f4496d','Vui lòng chọn đại lý!'):'Vui lòng chọn đại lý!'));
            return;
        }

        const storeName = document.getElementById('issue-lic-store-name').value.trim();
        const ownerPhone = document.getElementById('issue-lic-owner-phone').value.trim();
        const ownerName = document.getElementById('issue-lic-owner-name')?.value.trim() || '';
        const ownerEmail = document.getElementById('issue-lic-owner-email')?.value.trim() || '';
        const storeAddress = document.getElementById('issue-lic-store-address')?.value.trim() || '';
        const period = document.getElementById('issue-lic-period').value;
        const planSelect = document.getElementById('issue-lic-plan-select');
        const planVal = planSelect ? planSelect.value : '';
        const planId = /^\d+$/.test(planVal) ? Number(planVal) : 0;
        const planCode = planSelect?.selectedOptions?.[0]?.dataset?.code || (planId === 0 ? planVal : '');

        if (!storeName || !ownerPhone) {
            alert((window.cnxT?window.cnxT('js.m_sa_ext.dcae3401','Vui lòng nhập tên quán và số điện thoại chủ quán!'):'Vui lòng nhập tên quán và số điện thoại chủ quán!'));
            return;
        }

        const submitBtn = document.getElementById('btn-submit-issue-lic');
        if (submitBtn) submitBtn.disabled = true;

        try {
            const res = await fetch('api/super_admin?action=reseller_issue_license', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({
                    reseller_id: rId,
                    store_name: storeName,
                    owner_name: ownerName,
                    owner_phone: ownerPhone,
                    owner_email: ownerEmail,
                    store_address: storeAddress,
                    period: period,
                    plan_id: planId,
                    plan_code: planCode
                })
            });
            const data = await res.json();
            if (data.success) {
                // Show result box
                const resBox = document.getElementById('issue-lic-result-box');
                const keyEl = document.getElementById('issue-lic-result-key');
                const detailEl = document.getElementById('issue-lic-result-detail');

                if (resBox && keyEl && detailEl) {
                    keyEl.innerText = data.license_key || '';
                    detailEl.innerHTML = `Mã quán: <b class="text-sky-300 font-mono">${data.tenant_code}</b> ${window.cnxT?window.cnxT('js.m_sa_ext.dd12bb06','&bull; Quán:'):'&bull; Quán:'} <b class="text-white">${storeName}</b> ${window.cnxT?window.cnxT('js.m_sa_ext.5253c5df','&bull; Hạn:'):'&bull; Hạn:'} <b class="text-amber-300 font-mono">${data.expire_date}</b> ${window.cnxT?window.cnxT('js.m_sa_ext.8ca307bc','&bull; Thực trừ:'):'&bull; Thực trừ:'} <b class="text-emerald-400 font-mono">${(data.price_charged || 0).toLocaleString('vi-VN')} đ</b>`;
                    resBox.classList.remove('hidden');
                }

                // Update wallet text in modal
                const walletText = document.getElementById('issue-lic-wallet-text');
                if (walletText && data.wallet_balance !== undefined) {
                    walletText.innerText = Number(data.wallet_balance).toLocaleString('vi-VN') + (window.cnxT?window.cnxT('js.m_sa.fce50cf4',' đ'):' đ');
                }

                // Background reload
                this.loadResellers();
                this.loadTenants();

            } else {
                alert(data.message || (window.cnxT?window.cnxT('js.m_sa_ext.40a8ef08','Lỗi khi cấp bản quyền!'):'Lỗi khi cấp bản quyền!'));
                if (submitBtn) submitBtn.disabled = false;
            }
        } catch (err) {
            console.error('submitResellerIssueLicense error:', err);
            alert((window.cnxT?window.cnxT('js.m_sa_ext.7469e70e','Lỗi kết nối máy chủ khi cấp bản quyền.'):'Lỗi kết nối máy chủ khi cấp bản quyền.'));
            if (submitBtn) submitBtn.disabled = false;
        }
    },

    // --- LEGAL TEMPLATES MANAGER (SOP-09) ---

    _showPkgFeedback(msg, kind = 'info') {
        const box = document.getElementById('pkg-action-feedback');
        if (!box) return;
        const styles = {
            info: 'bg-sky-500/15 text-sky-200 border-sky-400/40',
            success: 'bg-emerald-500/15 text-emerald-200 border-emerald-400/40',
            error: 'bg-rose-500/15 text-rose-200 border-rose-400/40'
        };
        box.className = `rounded-xl px-3.5 py-2.5 text-xs font-bold border ${styles[kind] || styles.info}`;
        box.innerHTML = msg;
        box.classList.remove('hidden');
    },

    async activateTrial7d() {
        const tid = this.currentPackageTenantId;
        if (!tid) { this._showPkgFeedback('❌ Chưa xác định được cửa hàng. Vui lòng mở lại hộp thoại hồ sơ!', 'error'); return; }
        const btn = document.getElementById('btn-pkg-trial-7d');
        if (btn) btn.disabled = true;
        this._showPkgFeedback('<i class="fas fa-spinner fa-spin mr-1.5"></i>Đang kích hoạt chế độ Dùng Thử 07 Ngày...', 'info');
        try {
            const resp = await fetch('/api/super_admin?action=activate_trial_7d', {
                method: 'POST', credentials: 'same-origin',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ tenant_id: tid })
            });
            const res = await resp.json();
            this._showPkgFeedback((res.success ? '✅ ' : '❌ ') + (res.message || (res.success ? 'Đã kích hoạt Dùng thử 07 ngày!' : 'Thao tác thất bại!')), res.success ? 'success' : 'error');
            if (res.success) { await this.loadTenantPackages(tid); if (this.loadTenants) this.loadTenants(); }
        } catch (err) {
            console.error('activateTrial7d error:', err);
            this._showPkgFeedback('❌ Lỗi kết nối máy chủ: ' + (err.message || err), 'error');
        } finally {
            if (btn) btn.disabled = false;
        }
    },

    async confirmTenantPayment() {
        const tid = this.currentPackageTenantId;
        if (!tid) { this._showPkgFeedback('❌ Chưa xác định được cửa hàng. Vui lòng mở lại hộp thoại hồ sơ!', 'error'); return; }
        const btn = document.getElementById('btn-pkg-confirm-pay');
        if (btn) btn.disabled = true;
        this._showPkgFeedback('<i class="fas fa-spinner fa-spin mr-1.5"></i>Đang xác nhận đã thu tiền & mở khóa đóng gói...', 'info');
        try {
            const resp = await fetch('/api/super_admin?action=confirm_payment', {
                method: 'POST', credentials: 'same-origin',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ tenant_id: tid })
            });
            const res = await resp.json();
            this._showPkgFeedback((res.success ? '✅ ' : '❌ ') + (res.message || (res.success ? 'Đã xác nhận thanh toán!' : 'Thao tác thất bại!')), res.success ? 'success' : 'error');
            if (res.success) { await this.loadTenantPackages(tid); if (this.loadTenants) this.loadTenants(); }
        } catch (err) {
            console.error('confirmTenantPayment error:', err);
            this._showPkgFeedback('❌ Lỗi kết nối máy chủ: ' + (err.message || err), 'error');
        } finally {
            if (btn) btn.disabled = false;
        }
    },

    async grantWorkflowOverride() {
        const tid = this.currentPackageTenantId;
        if (!tid) { this._showPkgFeedback('❌ Chưa xác định được cửa hàng. Vui lòng mở lại hộp thoại hồ sơ!', 'error'); return; }
        const btn = document.getElementById('btn-pkg-override');
        if (btn) btn.disabled = true;
        this._showPkgFeedback('<i class="fas fa-spinner fa-spin mr-1.5"></i>Đang duyệt ngoại lệ & mở khóa đóng gói...', 'info');
        try {
            const resp = await fetch('/api/super_admin?action=grant_workflow_override', {
                method: 'POST', credentials: 'same-origin',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ tenant_id: tid })
            });
            const res = await resp.json();
            this._showPkgFeedback((res.success ? '✅ ' : '❌ ') + (res.message || (res.success ? 'Đã duyệt ngoại lệ!' : 'Thao tác thất bại!')), res.success ? 'success' : 'error');
            if (res.success) { await this.loadTenantPackages(tid); if (this.loadTenants) this.loadTenants(); }
        } catch (err) {
            console.error('grantWorkflowOverride error:', err);
            this._showPkgFeedback('❌ Lỗi kết nối máy chủ: ' + (err.message || err), 'error');
        } finally {
            if (btn) btn.disabled = false;
        }
    },

    // --- DUAL-MASTER CLUSTER COMMAND CENTER ---
    _setClusterFeedback(msg, ok = true) {
        const box = document.getElementById('clu-feedback');
        if (!box) return;
        box.textContent = msg;
        box.className = 'p-3 rounded-xl text-xs font-semibold border ' + (ok
            ? 'bg-emerald-500/15 border-emerald-500/40 text-emerald-200'
            : 'bg-rose-500/15 border-rose-500/40 text-rose-200');
        box.classList.remove('hidden');
    },

    _renderNodeStats(elId, node) {
        const el = document.getElementById(elId);
        if (!el) return;
        if (!node || node.online === false) {
            el.innerHTML = `<div class="col-span-2 p-2.5 rounded-xl bg-slate-950/70 border border-white/10 text-slate-400">${(node && node.error) ? node.error : 'Chưa cấu hình hoặc chưa kết nối tới VPS Master.'}</div>`;
            return;
        }
        const kb = Math.round((Number(node.db_size_bytes) || 0) / 1024);
        const otaMb = ((Number(node.ota_size_bytes) || 0) / (1024 * 1024)).toFixed(1);
        el.innerHTML = `
            <div class="p-2 rounded-xl bg-slate-950/70 border border-white/10"><span class="text-slate-400 block text-[10px]">DB Profile / File</span><b class="text-white font-mono">${node.active_db_profile || 'prod_live'} (${kb} KB)</b></div>
            <div class="p-2 rounded-xl bg-slate-950/70 border border-white/10"><span class="text-slate-400 block text-[10px]">Quán Online / Tổng</span><b class="text-emerald-300 font-mono">${node.online_stores || 0} / ${node.tenant_count || 0}</b></div>
            <div class="p-2 rounded-xl bg-slate-950/70 border border-white/10"><span class="text-slate-400 block text-[10px]">Phiên bản OTA</span><b class="text-purple-300 font-mono">${node.ota_version || '—'} (${otaMb} MB)</b></div>
            <div class="p-2 rounded-xl bg-slate-950/70 border border-white/10"><span class="text-slate-400 block text-[10px]">Backup Quán / Gói</span><b class="text-sky-300 font-mono">${node.backup_files_count || 0} bk • ${node.package_files_count || 0} pkg</b></div>
        `;
    },

    async loadClusterDashboard(queryVps = true) {
        try {
            const res = await fetch('/api/cluster/status?query_vps=' + (queryVps ? '1' : '0'), { cache: 'no-store' });
            const j = await res.json();
            if (!j || !j.success) return;
            const loc = j.local || {};
            const vps = j.vps;

            const vpsUrlInp = document.getElementById('clu-vps-url');
            if (vpsUrlInp && !vpsUrlInp.matches(':focus')) vpsUrlInp.value = loc.vps_master_url || '';
            const roleSel = document.getElementById('clu-node-role');
            if (roleSel) roleSel.value = loc.node_role || 'tech_hub';
            const tkChk = document.getElementById('clu-takeover');
            if (tkChk) tkChk.checked = Boolean(loc.emergency_takeover);

            const locBadge = document.getElementById('clu-loc-badge');
            if (locBadge) {
                locBadge.textContent = loc.write_blocked ? 'DR STANDBY (CHỈ ĐỌC)' : `ACTIVE (${(loc.active_db_profile || '').toUpperCase()})`;
                locBadge.className = 'px-2.5 py-1 rounded-full text-[11px] font-bold border ' + (loc.write_blocked
                    ? 'bg-amber-500/20 text-amber-300 border-amber-400/40'
                    : 'bg-sky-500/20 text-sky-300 border-sky-400/40');
            }
            ['tech_lab', 'dr_vault', 'prod_live'].forEach(p => {
                const btn = document.getElementById('clu-prof-' + p);
                if (!btn) return;
                const active = loc.active_db_profile === p;
                btn.className = active
                    ? 'px-2.5 py-2 rounded-xl border-2 border-emerald-400 bg-emerald-500/20 text-xs font-black text-white cursor-pointer'
                    : 'px-2.5 py-2 rounded-xl border border-white/15 bg-slate-950/80 hover:border-sky-400 text-xs font-bold text-slate-300 cursor-pointer';
            });
            this._renderNodeStats('clu-loc-stats', loc);

            const isVpsProd = (loc.node_role === 'prod_primary');
            const n1Tag = document.getElementById('clu-node1-tag');
            const n1Title = document.getElementById('clu-node1-title');
            const profBox = document.getElementById('clu-profile-box');
            const n2Card = document.getElementById('clu-node2-card');
            if (n1Tag) n1Tag.textContent = isVpsProd ? 'Production Cloud 24/7' : 'Node 1 • Engineering & DR Vault';
            if (n1Title) n1Title.textContent = isVpsProd ? 'Master Chính Thức (VPS Hiện Tại)' : 'Master Kỹ Thuật (Node Hiện Tại)';
            if (profBox) profBox.classList.toggle('hidden', isVpsProd);
            if (n2Card) n2Card.classList.toggle('hidden', isVpsProd);

            const vpsBadge = document.getElementById('clu-vps-badge');
            if (isVpsProd) {
                this._setClusterFeedback('🚀 Node này đang chạy vai trò Master Chính Thức (VPS Production 24/7). Mọi thao tác đẩy OTA & đồng bộ DR Vault được điều khiển từ Local Master.', true);
            } else if (vps && vps.online) {
                if (vpsBadge) {
                    vpsBadge.textContent = `ONLINE • ${vps.latency_ms || 0}ms`;
                    vpsBadge.className = 'px-2.5 py-1 rounded-full text-[11px] font-bold bg-emerald-500/20 text-emerald-300 border border-emerald-400/40';
                }
                this._renderNodeStats('clu-vps-stats', vps);
            } else {
                if (vpsBadge) {
                    vpsBadge.textContent = vps ? 'OFFLINE / LỖI KẾT NỐI' : 'CHƯA CẤU HÌNH VPS';
                    vpsBadge.className = 'px-2.5 py-1 rounded-full text-[11px] font-bold bg-slate-800 text-rose-300 border border-rose-500/30';
                }
                this._renderNodeStats('clu-vps-stats', vps || { online: false, error: 'Nhập VPS Master URL ở trên rồi bấm Lưu Cấu Hình.' });
            }
            if (!isVpsProd && loc.last_sync_at) {
                this._setClusterFeedback(`Lần đồng bộ DR gần nhất: ${loc.last_sync_at} — ${loc.last_sync_summary || ''}`, true);
            }
        } catch (e) {
            this._setClusterFeedback('Lỗi tải trạng thái cụm: ' + e.message, false);
        }
    },

    async saveClusterConfig() {
        const payload = {
            vps_master_url: (document.getElementById('clu-vps-url')?.value || '').trim(),
            node_role: document.getElementById('clu-node-role')?.value || 'tech_hub',
            emergency_takeover: Boolean(document.getElementById('clu-takeover')?.checked)
        };
        const r = await fetch('/api/cluster/config', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(payload) }).then(x => x.json());
        this._setClusterFeedback(r.message || 'Đã lưu cấu hình!', Boolean(r.success));
        if (r.success) await this.loadClusterDashboard(true);
    },

    async switchClusterProfile(profile) {
        if (!confirm(`Chuyển sang Database Profile [${profile}] ngay lập tức (không cần tắt server)?`)) return;
        const r = await fetch('/api/cluster/switch_profile', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ profile }) }).then(x => x.json());
        this._setClusterFeedback(r.message || '', Boolean(r.success));
        if (r.success) {
            await this.loadClusterDashboard(false);
            if (typeof this.loadDashboard === 'function') this.loadDashboard();
        }
    },

    async pullClusterBackup() {
        this._setClusterFeedback('Đang kéo Snapshot DB + toàn bộ backups/packages/uploads từ VPS về Local DR Vault...', true);
        const r = await fetch('/api/cluster/pull_backup', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: '{}' }).then(x => x.json());
        this._setClusterFeedback(r.message || '', Boolean(r.success));
        if (r.success) await this.loadClusterDashboard(true);
    },

    async pushClusterOta() {
        if (!confirm('Xác nhận đẩy gói OTA đã kiểm thử & ký số (updates/patch_latest.zip) từ Local lên VPS Chính Thức?')) return;
        this._setClusterFeedback('Đang tải gói OTA lên VPS và xác thực chữ ký bảo mật...', true);
        const r = await fetch('/api/cluster/push_ota', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: '{}' }).then(x => x.json());
        this._setClusterFeedback(r.message || '', Boolean(r.success));
        if (r.success) await this.loadClusterDashboard(true);
    },

    async rollbackClusterOta() {
        if (!confirm('Khôi phục gói OTA trên VPS về phiên bản trước đó (Rollback 1-Click)?')) return;
        const r = await fetch('/api/cluster/rollback_ota', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ remote: true }) }).then(x => x.json());
        this._setClusterFeedback(r.message || '', Boolean(r.success));
        if (r.success) await this.loadClusterDashboard(true);
    },

    // --- CSKH & PHÂN TUYẾN KHÁCH HÀNG (TRƯỞNG CS) ---
    _csLeads: [],
    _csResellers: [],
    _csStaff: [],

    async loadCsLeads() {
        try {
            const r = await fetch('/api/cs/leads', { credentials: 'same-origin' });
            const d = await r.json();
            if (!d.success) return;
            this._csLeads = d.data || [];
            this._csResellers = d.resellers || [];
            this._csStaff = d.cs_staff || [];
            const newCnt = this._csLeads.filter(x => x.status === 'new').length;
            const badge = document.getElementById('badge-cs-leads-new');
            if (badge) {
                badge.textContent = String(newCnt);
                badge.classList.toggle('hidden', newCnt === 0);
            }
            this.renderCsLeads();
        } catch (e) {
            console.error('loadCsLeads error', e);
        }
    },

    renderCsLeads() {
        const tbody = document.getElementById('cs-leads-tbody');
        if (!tbody) return;
        const stFilter = document.getElementById('cs-lead-filter-status')?.value || '';
        const q = (document.getElementById('cs-lead-search')?.value || '').toLowerCase().trim();
        const rows = (this._csLeads || []).filter(l => {
            if (stFilter && l.status !== stFilter) return false;
            if (q) {
                const hay = `${l.customer_name || ''} ${l.phone || ''} ${l.store_type || l.store_name || ''} ${l.need_note || l.message || ''} ${l.assigned_target_name || ''}`.toLowerCase();
                if (!hay.includes(q)) return false;
            }
            return true;
        });
        const mobLeads = document.getElementById('sa-cs-leads-mobile');
        if (!rows.length) {
            tbody.innerHTML = '<tr><td colspan="6" class="py-10 text-center text-slate-400">Chưa có thông báo khách hàng nào phù hợp bộ lọc.</td></tr>';
            if (mobLeads) mobLeads.innerHTML = '<div class="sa-lead-card text-center text-xs opacity-70">Chưa có thông báo khách hàng nào phù hợp bộ lọc.</div>';
            return;
        }
        const esc = s => String(s || '').replace(/[&<>"']/g, c => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
        const parseNeedTags = (l) => {
            const raw = l.need_note || l.message || '';
            if (!raw) return '<span class="text-slate-500">—</span>';
            try {
                const arr = JSON.parse(raw);
                if (Array.isArray(arr) && arr.length) {
                    return `<div class="flex flex-wrap gap-1">${arr.map(x => `<span class="px-2 py-0.5 rounded-md bg-white/10 text-slate-200 text-[11px]">${esc(x)}</span>`).join('')}</div>`;
                }
            } catch (_) {}
            return `<div class="text-slate-200">${esc(raw)}</div>`;
        };
        const stMap = {
            new: '<span class="px-2 py-0.5 rounded-full bg-rose-500/20 text-rose-300 border border-rose-400/30 text-[10px] font-bold">Mới (Chờ chuyển)</span>',
            assigned: '<span class="px-2 py-0.5 rounded-full bg-amber-500/20 text-amber-300 border border-amber-400/30 text-[10px] font-bold">Đã chuyển</span>',
            contacting: '<span class="px-2 py-0.5 rounded-full bg-sky-500/20 text-sky-300 border border-sky-400/30 text-[10px] font-bold">Đang tư vấn</span>',
            contacted: '<span class="px-2 py-0.5 rounded-full bg-sky-500/20 text-sky-300 border border-sky-400/30 text-[10px] font-bold">Đang tư vấn</span>',
            demo: '<span class="px-2 py-0.5 rounded-full bg-violet-500/20 text-violet-300 border border-violet-400/30 text-[10px] font-bold">Hẹn Demo</span>',
            won: '<span class="px-2 py-0.5 rounded-full bg-emerald-500/20 text-emerald-300 border border-emerald-400/30 text-[10px] font-bold">Đã chốt</span>',
            lost: '<span class="px-2 py-0.5 rounded-full bg-slate-500/20 text-slate-300 border border-slate-400/30 text-[10px] font-bold">Không nhu cầu</span>',
            done: '<span class="px-2 py-0.5 rounded-full bg-emerald-500/20 text-emerald-300 border border-emerald-400/30 text-[10px] font-bold">Hoàn tất</span>'
        };
        if (mobLeads) {
            const stMobMap = {
                new: ['Mới', 'bad'], assigned: ['Đã chuyển', 'warn'], contacting: ['Đang tư vấn', 'info'],
                contacted: ['Đang tư vấn', 'info'], demo: ['Hẹn Demo', 'info'], won: ['Đã chốt', 'ok'],
                lost: ['Không nhu cầu', 'info'], done: ['Hoàn tất', 'ok']
            };
            mobLeads.innerHTML = rows.map(l => {
                const st = stMobMap[l.status] || ['Mới', 'bad'];
                const telClean = String(l.phone || '').replace(/\D/g, '');
                const target = l.assigned_target_name ? `Giao: ${esc(l.assigned_target_name)}` : 'Chưa phân tuyến';
                let needTxt = '';
                try {
                    const arr = JSON.parse(l.need_note || l.message || '');
                    if (Array.isArray(arr)) needTxt = arr.join(', ');
                } catch (_) { needTxt = String(l.need_note || l.message || ''); }
                return `
                    <div class="sa-lead-card">
                        <div class="flex items-start justify-between gap-2">
                            <div class="min-w-0 flex-1">
                                <div class="sa-ios-title">${esc(l.customer_name || 'Khách hàng')} · ${esc(l.phone || '')}</div>
                                <div class="sa-ios-sub">${esc(target)}${needTxt ? ' · ' + esc(needTxt) : ''}</div>
                            </div>
                            <span class="sa-ios-badge ${st[1]}">${st[0]}</span>
                        </div>
                        <div class="sa-lead-actions">
                            ${telClean ? `<a href="tel:${esc(telClean)}" class="sa-lead-btn"><i class="fas fa-phone"></i>Gọi ngay</a>` : `<button type="button" onclick="SuperAdmin.openEditCsLeadModal(${l.id})" class="sa-lead-btn"><i class="fas fa-pen"></i>Xử lý</button>`}
                            <button type="button" onclick="SuperAdmin.openAssignCsLeadModal(${l.id})" class="sa-lead-btn primary"><i class="fas fa-share-nodes"></i>Phân tuyến</button>
                        </div>
                    </div>`;
            }).join('');
        }
        tbody.innerHTML = rows.map(l => {
            const targetBadge = l.assigned_target_name
                ? `<div class="font-bold text-teal-300">${esc(l.assigned_target_name)}</div><div class="text-[10px] text-slate-400">${l.assigned_role === 'reseller' ? 'Đại lý' : 'Nhân viên CS'}</div>`
                : '<span class="text-amber-300/90 font-semibold">⏳ Chưa chuyển</span>';
            const telClean = String(l.phone || '').replace(/\D/g, '');
            const csNote = l.assigned_note || l.assign_note || '';
            return `
                <tr class="hover:bg-white/5">
                    <td class="py-3 px-3 whitespace-nowrap">
                        <div class="font-mono font-bold text-sky-300">${esc(l.lead_code)}</div>
                        <div class="text-[10px] text-slate-400">${esc(l.created_at || '')}</div>
                    </td>
                    <td class="py-3 px-3">
                        <div class="font-bold text-white">${esc(l.customer_name)}</div>
                        <div class="text-[11px] font-mono text-emerald-300">${esc(l.phone)}</div>
                        ${l.store_name ? `<div class="text-[10px] text-slate-400">${esc(l.store_name)}</div>` : ''}
                    </td>
                    <td class="py-3 px-3 max-w-xs">
                        ${parseNeedTags(l)}
                        ${csNote ? `<div class="text-[10px] text-amber-300 mt-1">📝 ${esc(csNote)}</div>` : ''}
                    </td>
                    <td class="py-3 px-3 whitespace-nowrap">${targetBadge}</td>
                    <td class="py-3 px-3 whitespace-nowrap">${stMap[l.status] || stMap.new}</td>
                    <td class="py-3 px-3 text-right whitespace-nowrap space-x-1">
                        ${telClean ? `<a href="tel:${esc(telClean)}" class="inline-flex items-center px-2 py-1.5 rounded-lg bg-emerald-500/20 hover:bg-emerald-500/35 text-emerald-200 border border-emerald-400/40 text-[11px] font-bold" title="Gọi"><i class="fas fa-phone mr-1"></i>Gọi</a>` : ''}
                        ${telClean ? `<a href="https://zalo.me/${esc(telClean)}" target="_blank" rel="noopener" class="inline-flex items-center px-2 py-1.5 rounded-lg bg-amber-500/20 hover:bg-amber-500/35 text-amber-200 border border-amber-400/40 text-[11px] font-bold" title="Zalo"><i class="fas fa-comment-dots mr-1"></i>Zalo</a>` : ''}
                        <button type="button" onclick="SuperAdmin.openEditCsLeadModal(${l.id})" class="px-2 py-1.5 rounded-lg bg-slate-700/70 hover:bg-slate-600 text-slate-100 border border-white/15 text-[11px] font-bold cursor-pointer">
                            <i class="fas fa-pen mr-1"></i>Xử lý
                        </button>
                        <button type="button" onclick="SuperAdmin.openAssignCsLeadModal(${l.id})" class="px-2.5 py-1.5 rounded-lg bg-sky-500/20 hover:bg-sky-500/35 text-sky-200 border border-sky-400/40 text-[11px] font-bold cursor-pointer">
                            <i class="fas fa-share-nodes mr-1"></i>Chuyển
                        </button>
                        <button type="button" onclick="SuperAdmin.deleteCsLead(${l.id})" class="px-2 py-1.5 rounded-lg bg-rose-500/20 hover:bg-rose-500/35 text-rose-200 border border-rose-400/40 text-[11px] font-bold cursor-pointer" title="Xóa">
                            <i class="fas fa-trash"></i>
                        </button>
                    </td>
                </tr>`;
        }).join('');
    },

    openAssignCsLeadModal(leadId) {
        const lead = (this._csLeads || []).find(x => x.id === leadId);
        if (!lead) return;
        document.getElementById('csa-lead-id').value = String(lead.id);
        document.getElementById('csa-lead-summary').innerHTML = `<div class="font-bold text-white">${lead.customer_name} &bull; <span class="font-mono text-emerald-300">${lead.phone}</span></div><div class="text-[11px] text-slate-400 mt-0.5">${lead.store_name || ''} ${lead.message ? '— ' + lead.message : ''}</div>`;
        document.getElementById('csa-role').value = lead.assigned_role === 'cs_staff' ? 'cs_staff' : 'reseller';
        document.getElementById('csa-priority').value = lead.priority || 'normal';
        document.getElementById('csa-note').value = lead.assign_note || '';
        this.populateAssignTargets(lead.assigned_target_id);
        document.getElementById('modal-cs-assign').classList.remove('hidden');
    },

    populateAssignTargets(selectedId = 0) {
        const role = document.getElementById('csa-role')?.value || 'reseller';
        const sel = document.getElementById('csa-target');
        if (!sel) return;
        const list = role === 'reseller' ? (this._csResellers || []) : (this._csStaff || []);
        if (!list.length) {
            sel.innerHTML = '<option value="0">-- Chưa có tài khoản khả dụng --</option>';
            return;
        }
        sel.innerHTML = list.map(item => {
            const label = role === 'reseller'
                ? `${item.company_name || item.username} (${item.reseller_code || ''})`
                : `${item.full_name || item.username} (${item.role || 'CS'})`;
            return `<option value="${item.id}" ${Number(selectedId) === Number(item.id) ? 'selected' : ''}>${label}</option>`;
        }).join('');
    },

    async submitAssignCsLead() {
        const lead_id = Number(document.getElementById('csa-lead-id').value || 0);
        const assigned_role = document.getElementById('csa-role').value;
        const targetSel = document.getElementById('csa-target');
        const assigned_target_id = Number(targetSel.value || 0);
        const assigned_target_name = targetSel.options[targetSel.selectedIndex]?.text || '';
        const priority = document.getElementById('csa-priority').value;
        const assign_note = document.getElementById('csa-note').value.trim();
        if (!lead_id || !assigned_target_id) {
            alert('Vui lòng chọn Đại lý hoặc Nhân viên CS để chuyển!');
            return;
        }
        const r = await fetch('/api/cs/assign_lead', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            credentials: 'same-origin',
            body: JSON.stringify({ lead_id, assigned_role, assigned_target_id, assigned_target_name, priority, assign_note })
        }).then(x => x.json());
        if (!r.success) { alert(r.message || 'Lỗi phân tuyến'); return; }
        document.getElementById('modal-cs-assign').classList.add('hidden');
        await this.loadCsLeads();
    },

    openCreateCsLeadModal() {
        ['csc-name', 'csc-phone', 'csc-store', 'csc-msg'].forEach(id => {
            const el = document.getElementById(id);
            if (el) el.value = '';
        });
        document.getElementById('modal-cs-create').classList.remove('hidden');
    },

    async createManualCsLead(e) {
        e.preventDefault();
        const payload = {
            customer_name: document.getElementById('csc-name').value.trim(),
            phone: document.getElementById('csc-phone').value.trim(),
            store_name: document.getElementById('csc-store').value.trim(),
            message: document.getElementById('csc-msg').value.trim(),
            source: 'head_cs_manual'
        };
        const r = await fetch('/api/cs/public_lead', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify(payload)
        }).then(x => x.json());
        if (!r.success) { alert(r.message || 'Không thể lưu thông tin khách'); return; }
        document.getElementById('modal-cs-create').classList.add('hidden');
        await this.loadCsLeads();
    },

    async updateCsLeadStatus(lead_id, status, note = '') {
        const r = await fetch('/api/cs/update_lead_status', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            credentials: 'same-origin',
            body: JSON.stringify({ lead_id, status, note })
        }).then(x => x.json());
        if (!r.success) { alert(r.message || 'Lỗi cập nhật'); return; }
        await this.loadCsLeads();
    },

    openEditCsLeadModal(leadId) {
        const lead = (this._csLeads || []).find(x => x.id === leadId);
        if (!lead) return;
        document.getElementById('cse-lead-id').value = String(lead.id);
        document.getElementById('cse-lead-summary').innerHTML = `<div class="font-bold text-white">${lead.customer_name} &bull; <span class="font-mono text-emerald-300">${lead.phone}</span></div>`;
        document.getElementById('cse-status').value = lead.status || 'new';
        document.getElementById('cse-note').value = lead.assigned_note || lead.assign_note || '';
        document.getElementById('modal-cs-edit').classList.remove('hidden');
    },

    async submitEditCsLead() {
        const lead_id = parseInt(document.getElementById('cse-lead-id')?.value || '0', 10);
        const status = document.getElementById('cse-status')?.value || 'contacting';
        const note = document.getElementById('cse-note')?.value?.trim() || '';
        if (!lead_id) return;
        await this.updateCsLeadStatus(lead_id, status, note);
        document.getElementById('modal-cs-edit').classList.add('hidden');
    },

    async deleteCsLead(lead_id) {
        if (!confirm('Xóa yêu cầu khách hàng này?')) return;
        const r = await fetch('/api/cs/delete_lead', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            credentials: 'same-origin',
            body: JSON.stringify({ lead_id })
        }).then(x => x.json());
        if (!r.success) { alert(r.message || 'Lỗi xóa'); return; }
        await this.loadCsLeads();
    },

    // --- CMS POSTER & HƯỚNG DẪN (CMS-PUB-31) ---
    _cmsDefaults: {"posters_sta": {"kicker": "☕ Quán Cafe • Trà Sữa • Bánh Mì • Ăn Vặt", "headline": "Bán Hàng Siêu Mượt 2 Chạm — Mở Quán Nhàn Tênh!", "sub": "Vận hành tinh gọn không cần màn hình bếp phức tạp — thanh toán xong tự giải phóng bàn ngay, chạy mượt cả khi mất Internet.", "highlights": ["POS Bán Hàng & In Nhiệt K80/K58: Chọn món nhanh, gộp/chuyển bàn, hỗ trợ Màn hình phụ cho khách (iPad, TV, Tablet) & Trợ lý Offline.", "Thanh Toán VietQR Tự Động: Tự sinh mã QR đúng số tiền & mã hóa đơn chuẩn NAPAS247 — khách quét 1 giây, không lo gõ nhầm.", "Thực Đơn QR & Đơn Mang Về: Khách quét mã xem menu ảnh đẹp, xem banner khuyến mãi và đặt trước mang về cực tiện lợi.", "Nhân Sự, Giao Ca & Quỹ Quầy: Phân quyền Thu ngân / Chủ quán, đối soát tiền mặt đầu ca – cuối ca minh bạch tuyệt đối.", "Báo Cáo Doanh Thu & Lợi Nhuận: Biểu đồ trực quan theo ngày/tuần/tháng, xếp hạng món bán chạy, khung giờ đông khách.", "Sao Lưu Dữ Liệu An Toàn: Lưu trữ độc lập tại máy quán, tự động sao lưu định kỳ giúp chủ quán an tâm kinh doanh."]}, "guides_sta": {"kicker": "Tài liệu hướng dẫn khách hàng • Phiên bản chuẩn A4", "headline": "GÓI KHỞI NGHIỆP (STA) & DÙNG THỬ 14 NGÀY", "sub": "Bộ giải pháp bán hàng tinh gọn 6 tính năng cốt lõi cho quán Cafe, Trà sữa, Bánh mì & Quán ăn nhỏ. Vận hành siêu tốc 1–2 chạm, không cần màn hình bếp, chạy mượt 100% cả khi mất Internet.", "highlights": ["1.1. Mở phần mềm & Đăng nhập lần đầu", "1.2. Tạo Thực Đơn (Món ăn / Đồ uống) & Hình ảnh chuẩn 4:3", "2.1. Bán hàng theo 2 mô hình: Trả Tiền Trước & Ăn Xong Trả Sau", "2.2. Cài đặt Thanh Toán VietQR Động & Màn Hình Phụ Cho Khách (iPad / TV / Màn hình 2)", "3.1. Thực Đơn QR Mang Về & Banner Khuyến Mãi Công Khai", "3.2. Giao Ca Quỹ Quầy, Báo Cáo Doanh Thu, AI Copilot Offline & Sao Lưu"]}, "posters_pro": {"kicker": "🍽️ Quán Cafe Đông Khách • Quán Ăn • Trà Sữa Có Bếp/Bar", "headline": "Tăng Tốc Ra Món — Chống Thất Thoát Toàn Diện!", "sub": "Kết nối đồng bộ Thu ngân ↔ Bếp KDS ↔ QR Tại Bàn + Tự động báo tiền về PayOS tức thì, khóa chặt kho nguyên liệu.", "highlights": ["Màn Hình Bếp & Pha Chế (KDS): Hiển thị đơn realtime tại Bếp/Bar, cảnh báo món trễ, báo phục vụ bưng ngay — không còn rơi phiếu giấy.", "PayOS Tự Động Báo Tiền Về: Tiền vào thẳng tài khoản riêng của quán, tự phát tiếng ting-ting & tự in hóa đơn — dẹp sạch bill chuyển khoản giả!", "Đặt Món QR Tại Bàn Không Chạm: Khách quét mã QR riêng từng bàn để tự gọi thêm món vào hóa đơn đang mở — tiết kiệm nhân công phục vụ.", "Kho Nguyên Liệu & Định Lượng: Tự động trừ kho theo công thức từng ly/món bán ra, cảnh báo sắp hết hàng và kiểm soát hao hụt.", "Khuyến Mãi & Voucher Tự Động: Chạy giờ vàng giảm giá, điều kiện đơn tối thiểu, phát mã Voucher trên cả POS & Menu QR.", "Đầy Đủ 6 Tính Năng Gói STA: POS in nhiệt, Màn hình phụ CFD, VietQR động, Thực đơn QR mang về, Giao ca quỹ & Báo cáo doanh thu."]}, "guides_pro": {"kicker": "Tài liệu hướng dẫn khách hàng • Gói bán chạy nhất", "headline": "GÓI NÂNG CAO - PRO", "sub": "Bao gồm trọn bộ 6 tính năng Gói STA + 5 tính năng tăng tốc vận hành & chống thất thoát: Màn hình Bếp KDS, PayOS tự báo tiền về, Đặt món QR tại bàn, Kho định lượng & Khuyến mãi Voucher tự động.", "highlights": ["1.1. Vận hành Màn Hình Bếp / Bar (KDS)", "2.1. Kết nối tài khoản PayOS riêng của quán (1 lần duy nhất)", "2.2. Trải nghiệm thanh toán 2 màn hình siêu mượt", "3.1. Đặt Món QR Theo Bàn Không Chạm", "3.2. Quản Lý Kho Nguyên Liệu & Định Lượng Tự Động (BOM)", "3.3. Chương Trình Khuyến Mãi Giờ Vàng & Mã Voucher Tự Động"]}, "posters_promax": {"kicker": "🏢 Nhà Hàng Chuyên Nghiệp • Quán Quy Mô Lớn • Chuỗi", "headline": "Quản Trị Tài Chính & Nhân Sự Chuẩn Doanh Nghiệp!", "sub": "Tích hợp cà thẻ SmartPOS tự động, chấm công – bảng lương – KPI nhân viên và kiểm soát lãi lỗ, công nợ, thuế sắc nét từng đồng.", "highlights": ["Cổng Cà Thẻ & SmartPOS (ECR): Kết nối trực tiếp máy cà thẻ ngân hàng (PAX, Sunmi, Verifone, VNPAY), đẩy số tiền tự động, thu phụ phí & kết toán lô.", "Chấm Công, Bảng Lương & KPI: Chấm công Kiosk, tự tính lương giờ, thưởng doanh số, chấm điểm KPI Bếp & Phục vụ công bằng, minh bạch.", "Tài Chính, Công Nợ & Quỹ Tiền: Quản lý phiếu thu/chi, công nợ nhà cung cấp, báo cáo lãi lỗ (P&L) và cấu hình thuế VAT linh hoạt.", "PayOS + Bếp KDS + QR Tại Bàn: Quy trình 3 trạm Thu ngân ↔ Bếp ↔ Phục vụ tốc độ cao, tự đối soát chuyển khoản & in bill tự động.", "Kho Định Lượng & Voucher Full: Trừ kho tự động theo công thức món, chạy khuyến mãi giờ vàng & đo lường hiệu quả từng chiến dịch.", "Kiểm Toán Ca & Khóa PIN Chủ Quán: Ghi nhận nhật ký mọi thao tác hủy đơn, giảm giá, mở két tiền — bảo vệ tuyệt đối doanh thu khi chủ vắng mặt."]}, "guides_promax": {"kicker": "Tài liệu hướng dẫn khách hàng • Quản trị toàn diện", "headline": "GÓI CAO CẤP - PRO-MAX", "sub": "Trọn bộ 14 tính năng Cơ Bản & Nâng Cao — bổ sung 3 trụ cột quản trị chuyên sâu chuẩn doanh nghiệp: Cà thẻ SmartPOS ECR, Chấm công – Bảng lương – KPI và Quản trị Tài chính, Công nợ & Lãi Lỗ (P&L).", "highlights": ["1.1. Liên kết máy cà thẻ ngân hàng & Kết toán lô cuối ngày", "2.1. Chấm công nhân viên & Theo dõi ca trực tiếp", "2.2. Thiết lập SLA & Bảng điểm KPI Bếp – Phục vụ", "3.1. Sổ Quỹ Thu/Chi, Công Nợ Nhà Cung Cấp & Báo Cáo Lãi Lỗ (P&L)"]}, "posters_ultra": {"kicker": "✨ Flagship Cafe • Lounge • Chuỗi Thương Hiệu Dẫn Đầu", "headline": "Hệ Sinh Thái AI & Trải Nghiệm Đẳng Cấp 5 Sao!", "sub": "Mở khóa trọn bộ 18/18 sức mạnh: AI quét hóa đơn nhập kho, Studio Quảng cáo AI, Nhạc Lossless Jukebox & WiFi VIP theo hóa đơn.", "highlights": ["AI OCR Quét Hóa Đơn Nhập Kho: Chụp ảnh hóa đơn in nhiệt hoặc phiếu viết tay — AI tự bóc tách tên hàng, số lượng, đơn giá nhập thẳng vào kho trong 3 giây.", "Studio Quảng Cáo & Slide AI: Tạo slide khuyến mãi bằng AI, phát video & ảnh sản phẩm nổi bật lên Màn hình phụ (TV/iPad) và Menu QR thu hút khách mua thêm.", "Smart Jukebox & Nhạc Lossless DSP: Phát nhạc chuẩn Hi-Res Offline 100%, chỉnh Equalizer 10-Band chuyên nghiệp, khách quét QR chọn bài & bình chọn sôi động.", "WiFi Marketing & Router VIP (SNM): Cấp băng thông WiFi tốc độ cao theo mã hóa đơn, trang chào quảng bá thương hiệu & bảo vệ mạng quán an toàn.", "Toàn Bộ 14 Tính Năng PRO-MAX: POS, Bếp KDS, PayOS tự động, Cà thẻ SmartPOS, QR bàn, Kho định lượng, Voucher, Lương KPI & Tài chính P&L.", "Đặc Quyền Hỗ Trợ Ưu Tiên VIP: Tư vấn set-up trọn gói âm thanh, màn hình phụ, mạng WiFi và đồng hành kỹ thuật ưu tiên riêng cho chuỗi."]}, "guides_ultra": {"kicker": "Tài liệu hướng dẫn khách hàng • Hệ sinh thái All-in-One 5 Sao", "headline": "GÓI SIÊU CẤP - ULTRA", "sub": "Mở khóa 100% toàn bộ 18 tính năng đỉnh cao nhất: AI OCR quét hóa đơn nhập kho trong 3 giây, Studio Quảng Cáo AI đa màn hình, Smart Jukebox nhạc Lossless DSP & WiFi Marketing VIP theo hóa đơn.", "highlights": ["1.1. Nhập kho siêu tốc không cần gõ tay từng dòng", "2.1. Tạo chiến dịch hình ảnh/video trình chiếu lên Màn hình phụ & Menu QR", "3.1. Quản trị âm nhạc không quảng cáo & Cho khách quét QR chọn bài", "4.1. Cấp WiFi tốc độ cao cho khách có hóa đơn & Bảo vệ mạng quán"]}},
    _cmsBlocks: {},
    _cmsKind: 'posters',
    _cmsPkg: 'sta',

    async loadCmsBlocks() {
        try {
            const r = await fetch('/api/sa/cms/blocks', { credentials: 'same-origin' }).then(x => x.json());
            const map = {};
            if (r && r.success && Array.isArray(r.blocks)) {
                r.blocks.forEach(b => {
                    let payload = {};
                    try { payload = JSON.parse(b.payload_json || '{}'); } catch (_) {}
                    map[b.block_key] = { title: b.title || '', payload, updated_at: b.updated_at || '' };
                });
            }
            this._cmsBlocks = map;
            this.syncCmsForm();
        } catch (e) { console.error('loadCmsBlocks error', e); }
    },

    selectCmsTarget(kind, pkg) {
        if (kind) this._cmsKind = kind;
        if (pkg) this._cmsPkg = pkg;
        const kp = document.getElementById('cms-kind-posters');
        const kg = document.getElementById('cms-kind-guides');
        if (kp && kg) {
            kp.style.background = this._cmsKind === 'posters' ? '#d946ef' : 'transparent';
            kp.style.color = this._cmsKind === 'posters' ? '#ffffff' : '#cbd5e1';
            kg.style.background = this._cmsKind === 'guides' ? '#d946ef' : 'transparent';
            kg.style.color = this._cmsKind === 'guides' ? '#ffffff' : '#cbd5e1';
        }
        document.querySelectorAll('.cms-pkg-btn').forEach(btn => {
            const active = btn.getAttribute('data-cms-pkg') === this._cmsPkg;
            btn.style.background = active ? '#0ea5e9' : 'transparent';
            btn.style.color = active ? '#ffffff' : '#cbd5e1';
        });
        this.syncCmsForm();
    },

    syncCmsForm() {
        const key = `${this._cmsKind}_${this._cmsPkg}`;
        const saved = (this._cmsBlocks[key] && this._cmsBlocks[key].payload) || {};
        const def = (this._cmsDefaults && this._cmsDefaults[key]) || {};
        const cur = {
            kicker: saved.kicker || def.kicker || '',
            headline: saved.headline || def.headline || '',
            sub: saved.sub || def.sub || '',
            highlights: (Array.isArray(saved.highlights) && saved.highlights.length) ? saved.highlights : (def.highlights || [])
        };
        const elK = document.getElementById('cms-f-kicker');
        const elH = document.getElementById('cms-f-headline');
        const elS = document.getElementById('cms-f-sub');
        const elL = document.getElementById('cms-f-highlights');
        if (elK) elK.value = cur.kicker || '';
        if (elH) elH.value = cur.headline || '';
        if (elS) elS.value = cur.sub || '';
        if (elL) elL.value = Array.isArray(cur.highlights) ? cur.highlights.join('\n') : '';
        const pk = document.getElementById('cms-preview-key');
        if (pk) pk.textContent = key;
        this.renderCmsPreview();
    },

    renderCmsPreview() {
        const box = document.getElementById('cms-live-preview');
        if (!box) return;
        const esc = s => String(s || '').replace(/[&<>"']/g, c => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
        const kicker = document.getElementById('cms-f-kicker')?.value.trim() || `Gói ${this._cmsPkg.toUpperCase()}`;
        const headline = document.getElementById('cms-f-headline')?.value.trim() || '(Chưa nhập tiêu đề tùy chỉnh — dùng mặc định hệ thống)';
        const sub = document.getElementById('cms-f-sub')?.value.trim() || 'Nội dung mô tả sẽ hiển thị đồng bộ trên cybernexus.cloud, cybernexus.io.vn & Partner Portal.';
        const lines = (document.getElementById('cms-f-highlights')?.value || '').split(/\r?\n/).map(x => x.trim()).filter(Boolean);
        box.innerHTML = `
            <span class="inline-block px-2.5 py-1 rounded-full bg-fuchsia-500/20 text-fuchsia-300 border border-fuchsia-400/30 text-[11px] font-bold">${esc(kicker)}</span>
            <h3 class="text-base font-black text-white leading-snug">${esc(headline)}</h3>
            <p class="text-slate-300 leading-relaxed">${esc(sub)}</p>
            ${lines.length ? `<ul class="space-y-1.5 pt-2 border-t border-white/10">${lines.map(l => `<li class="flex items-start gap-2 text-emerald-300"><span>✓</span><span class="text-slate-200">${esc(l.replace(/^[•\-✓]\s*/, ''))}</span></li>`).join('')}</ul>` : ''}
        `;
    },

    async saveCmsBlock() {
        const block_key = `${this._cmsKind}_${this._cmsPkg}`;
        const kicker = document.getElementById('cms-f-kicker')?.value.trim() || '';
        const headline = document.getElementById('cms-f-headline')?.value.trim() || '';
        const sub = document.getElementById('cms-f-sub')?.value.trim() || '';
        const highlights = (document.getElementById('cms-f-highlights')?.value || '').split(/\r?\n/).map(x => x.trim()).filter(Boolean);
        const payload = { kicker, headline, sub, highlights };
        const r = await fetch('/api/sa/cms/blocks/save', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            credentials: 'same-origin',
            body: JSON.stringify({ block_key, title: headline || block_key, payload })
        }).then(x => x.json());
        if (!r.success) { alert(r.message || 'Lỗi lưu nội dung!'); return; }
        this._cmsBlocks[block_key] = { title: headline || block_key, payload };
        alert(r.message || 'Đã lưu & xuất bản!');
    }
};

document.addEventListener('DOMContentLoaded', () => {
    SuperAdmin.init();
});
