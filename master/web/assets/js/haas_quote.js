// =========================================================================
// HAAS-QUOTE-06 v2.0: Grouped HaaS Quote Engine (4 Software-Linked Packages)
// - 4 Tiers linked to CyberNexus OS Plans & 4 Posters: STA, PRO, PRO-MAX, ULTRA
// - Multi-Group per package with ON/OFF toggle per group
// - Strict "Add-Only" inside active groups (locked base min_qty cannot be deleted/reduced)
// - SuperAdmin: full control (cost_vnd, payback_months, margin_pct, model_code, rent override)
// - Partner: strictly stripped commercial view (NO cost, NO payback, NO model_code)
// =========================================================================
(function () {
    const CAT_LABELS = {
        router: 'Router Chịu Tải',
        wifi_ap: 'WiFi Access Point',
        switch_poe: 'Switch PoE',
        pos_terminal: 'Máy POS 2 Màn Win',
        printer: 'Máy In Bill / Tem',
        attendance: 'Máy Chấm Công',
        pc_server: 'Bộ Máy Chủ / PC',
        monitor: 'Màn Hình Phụ KDS',
        accessory: 'Phụ Kiện Quầy'
    };

    const TIER_THEMES = {
        sta: {
            chip: 'GÓI KHỞI NGHIỆP • STA',
            c1: '#064e3b', c2: '#0f172a', accent: '#10b981', accent2: '#0ea5e9',
            softBg: '#ecfdf5', softBd: '#a7f3d0', textDark: '#065f46',
            poster: '/assets/posters/poster_sta.jpg',
            cardActive: 'bg-emerald-500/20 border-emerald-400/60 shadow-emerald-900/30',
            badgeCls: 'text-emerald-300'
        },
        pro: {
            chip: 'GÓI CHUYÊN NGHIỆP • PRO',
            c1: '#1e3a8a', c2: '#0f172a', accent: '#0284c7', accent2: '#f59e0b',
            softBg: '#eff6ff', softBd: '#bfdbfe', textDark: '#1e40af',
            poster: '/assets/posters/poster_pro.jpg',
            cardActive: 'bg-sky-500/20 border-sky-400/60 shadow-sky-900/30',
            badgeCls: 'text-sky-300'
        },
        promax: {
            chip: 'GÓI CAO CẤP • PRO-MAX',
            c1: '#3b0764', c2: '#0f172a', accent: '#7c3aed', accent2: '#0ea5e9',
            softBg: '#f5f3ff', softBd: '#ddd6fe', textDark: '#5b21b6',
            poster: '/assets/posters/poster_promax.jpg',
            cardActive: 'bg-purple-500/20 border-purple-400/60 shadow-purple-900/30',
            badgeCls: 'text-purple-300'
        },
        ultra: {
            chip: 'GÓI SIÊU CẤP FLAGSHIP • ULTRA',
            c1: '#701a75', c2: '#090d1f', accent: '#ec4899', accent2: '#f59e0b',
            softBg: '#fdf2f8', softBd: '#fbcfe8', textDark: '#9d174d',
            poster: '/assets/posters/poster_ultra.jpg',
            cardActive: 'bg-pink-500/20 border-pink-400/60 shadow-pink-900/30',
            badgeCls: 'text-pink-300'
        }
    };

    const fmtVnd = (n) => `${Math.round(Number(n) || 0).toLocaleString('vi-VN')} đ`;
    const esc = (s) => String(s == null ? '' : s)
        .replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;').replace(/"/g, '&quot;');

    const HaasQuote = {
        mode: 'super_admin',
        mountId: 'haas-quote-root',
        partnerProfile: null,
        devices: [],
        presets: [],
        quotes: [],
        quoteResellers: [],
        csLeads: [],
        filterResellerId: 'all',
        subtab: 'builder',
        state: {
            quote_code: '',
            package_tier: 'pro',
            plan_code: 'PRO',
            plan_name: 'Gói Nâng Cao 1 (Pro)',
            include_software: true,
            customer_name: '',
            customer_phone: '',
            store_name: '',
            payback_months: 6,
            margin_pct: 15,
            discount_pct: 0,
            deposit_months: 2,
            software_fee_vnd: 269000,
            notes: '• Bảo hành đổi mới 1-1 trong suốt thời gian thuê thiết bị.\n• Miễn phí khảo sát, lắp đặt tận nơi, cài đặt phần mềm CyberNexus OS và hướng dẫn vận hành.\n• Hỗ trợ kỹ thuật trực tuyến 24/7. Tiền cọc được hoàn trả 100% khi kết thúc hợp đồng.',
            groups: []
        },

        async mount(mountId, mode = 'super_admin', partnerProfile = null) {
            this.mountId = mountId;
            this.mode = mode;
            this.partnerProfile = partnerProfile;
            if (mode === 'partner' && this.subtab === 'catalog') this.subtab = 'builder';
            await this.reloadData();
            if (!this.state.groups.length && this.presets.length) {
                const defTier = this.presets.find(p => p.tier === 'pro') ? 'pro' : this.presets[0].tier;
                this.applyPreset(defTier, false);
            }
            this.render();
        },

        async reloadData() {
            try {
                const isSA = this.mode === 'super_admin';
            const uiCompact = !isSA || document.body?.dataset?.haasCompact === '1';
            const isFullSA = isSA && !uiCompact;
                const [dRes, qRes, lRes] = await Promise.all([
                    fetch(isSA ? '/api/haas/devices' : '/api/partner/haas/catalog', { credentials: 'same-origin' }),
                    fetch(isSA ? '/api/haas/quotes' : '/api/partner/haas/quotes', { credentials: 'same-origin' }),
                    fetch('/api/cs/leads', { credentials: 'same-origin' }).catch(() => null)
                ]);
                const dData = await dRes.json();
                const qData = await qRes.json();
                const lData = lRes && lRes.ok ? await lRes.json().catch(() => ({})) : {};
                if (lData && lData.success && Array.isArray(lData.data)) {
                    this.csLeads = lData.data.filter(x => x.status !== 'rejected');
                } else if (!isSA && window.PartnerPortal && Array.isArray(window.PartnerPortal.leads)) {
                    this.csLeads = window.PartnerPortal.leads;
                }
                if (dData.success) {
                    this.devices = dData.devices || [];
                    this.presets = dData.presets || [];
                } else {
                    this.devices = [];
                    this.presets = [];
                }
                if (qData.success) {
                    this.quotes = qData.quotes || [];
                    this.quoteResellers = qData.resellers || [];
                }
            } catch (e) {
                console.error('[HaasQuote] reload error:', e);
            }
        },

        calcItemRent(it) {
            if (this.mode === 'partner') {
                return Math.round((Number(it.rent_price_vnd) || 0) / 1000) * 1000;
            }
            if (it.manual_rent && Number(it.rent_price_vnd) > 0) {
                return Math.round(Number(it.rent_price_vnd) / 1000) * 1000;
            }
            const cost = Number(it.cost_vnd) || 0;
            const pm = Math.max(1, Number(it.payback_months || this.state.payback_months) || 6);
            const mp = Math.max(0, Number(it.margin_pct != null ? it.margin_pct : this.state.margin_pct) || 0);
            return Math.round(((cost * (1 + mp / 100)) / pm) / 1000) * 1000;
        },

        _deviceToQuoteItem(dev, qty = 1, locked = false, minQty = 1) {
            const q = Math.max(locked ? (Number(minQty) || 1) : 1, Number(qty) || 1);
            if (this.mode === 'partner') {
                return {
                    device_id: dev.id,
                    category: dev.category || 'network',
                    public_name: dev.public_name || '',
                    brand: dev.brand || '',
                    public_specs: dev.public_specs || '',
                    image_url: dev.image_url || '',
                    qty: q,
                    min_qty: locked ? (Number(minQty) || 1) : 1,
                    locked: !!locked,
                    rent_price_vnd: Number(dev.rent_price_vnd) || 0
                };
            }
            const hasManual = Number(dev.rent_price_vnd) > 0;
            return {
                device_id: dev.id,
                device_code: dev.device_code || '',
                category: dev.category || 'network',
                public_name: dev.public_name || '',
                model_code: dev.model_code || '',
                brand: dev.brand || '',
                public_specs: dev.public_specs || '',
                image_url: dev.image_url || '',
                qty: q,
                min_qty: locked ? (Number(minQty) || 1) : 1,
                locked: !!locked,
                cost_vnd: Number(dev.cost_vnd) || 0,
                payback_months: Number(this.state.payback_months) || Number(dev.payback_months) || 6,
                margin_pct: Number(this.state.margin_pct != null ? this.state.margin_pct : (dev.margin_pct || 15)),
                manual_rent: hasManual,
                rent_price_vnd: hasManual ? Number(dev.rent_price_vnd) : Number(dev.effective_rent_vnd || 0)
            };
        },

        selectSoftwarePlanOnly(tier) {
            const p = (this.presets || []).find(x => x.tier === tier);
            if (!p) return;
            this.state.plan_code = p.plan_code || tier.toUpperCase();
            this.state.plan_name = p.plan_name || p.name || '';
            this.state.software_fee_vnd = Number(p.plan_price_month) || 0;
            this.state.include_software = true;
            this.render();
        },

        applyPreset(tier, doRender = true) {
            const p = this.presets.find(x => x.tier === tier);
            if (!p) return;
            this.state.package_tier = tier;
            this.state.plan_code = p.plan_code || tier.toUpperCase();
            this.state.plan_name = p.plan_name || p.name || '';
            this.state.software_fee_vnd = Number(p.plan_price_month) || 0;
            this.state.include_software = true;
            this.state.quote_code = '';
            const groups = [];
            for (const g of (p.groups || [])) {
                const gItems = [];
                for (const gi of (g.items || [])) {
                    const dev = this.devices.find(d => Number(d.id) === Number(gi.device_id));
                    if (!dev) continue;
                    gItems.push(this._deviceToQuoteItem(dev, gi.qty || 1, gi.locked !== false, gi.min_qty || gi.qty || 1));
                }
                groups.push({
                    key: g.key || 'grp',
                    name: g.name || 'Nhóm Thiết Bị',
                    icon: g.icon || 'fa-cubes',
                    linked_module: g.linked_module || '',
                    enabled: g.enabled !== false,
                    items: gItems
                });
            }
            this.state.groups = groups;
            if (doRender) this.render();
        },

        pickCsLead(leadId) {
            if (!leadId) return;
            const l = (this.csLeads || []).find(x => String(x.id) === String(leadId));
            if (!l) return;
            this.state.customer_name = l.customer_name || '';
            this.state.customer_phone = l.phone || '';
            this.state.store_name = l.store_name || '';
            this.render();
        },

        toggleGroup(gIdx) {
            const grp = this.state.groups[gIdx];
            if (!grp) return;
            grp.enabled = !grp.enabled;
            this.render();
        },

        addDeviceToGroup(gIdx) {
            const grp = this.state.groups[gIdx];
            const sel = document.getElementById(`haas-add-dev-grp-${gIdx}`);
            if (!grp || !sel || !sel.value) return;
            const dev = this.devices.find(d => String(d.id) === String(sel.value));
            if (!dev) return;
            const ex = grp.items.find(x => Number(x.device_id) === Number(dev.id));
            if (ex) {
                ex.qty = (Number(ex.qty) || 1) + 1;
            } else {
                // Extra added device is NOT locked, so user can remove it if added by mistake
                grp.items.push(this._deviceToQuoteItem(dev, 1, false, 1));
            }
            this.render();
        },

        removeExtraItem(gIdx, iIdx) {
            const grp = this.state.groups[gIdx];
            if (!grp || !grp.items[iIdx]) return;
            if (grp.items[iIdx].locked) {
                alert('Thiết bị định mức chuẩn trong Group không thể xóa lẻ. Nếu khách không sử dụng nhóm này, vui lòng gạt OFF cả Group.');
                return;
            }
            grp.items.splice(iIdx, 1);
            this.render();
        },

        swapDeviceInRow(gIdx, iIdx, newDevId) {
            const grp = this.state.groups[gIdx];
            if (!grp || !grp.items[iIdx]) return;
            const cur = grp.items[iIdx];
            const dev = this.devices.find(d => String(d.id) === String(newDevId));
            if (!dev) return;
            const replaced = this._deviceToQuoteItem(dev, cur.qty || 1, !!cur.locked, cur.min_qty || 1);
            grp.items[iIdx] = replaced;
            this.render();
        },

        updateItemField(gIdx, iIdx, field, val) {
            const grp = this.state.groups[gIdx];
            if (!grp || !grp.items[iIdx]) return;
            const it = grp.items[iIdx];
            if (field === 'qty') {
                const minQ = it.locked ? Math.max(1, Number(it.min_qty) || 1) : 1;
                const parsed = parseInt(val, 10) || minQ;
                it.qty = Math.max(minQ, parsed);
                const el = document.getElementById(`haas-qty-${gIdx}-${iIdx}`);
                if (el && Number(el.value) < minQ) el.value = minQ;
            } else if (field === 'cost_vnd') {
                it.cost_vnd = Math.max(0, Number(val) || 0);
                it.manual_rent = false;
            } else if (field === 'payback_months') {
                it.payback_months = Math.max(1, Math.min(60, Number(val) || 6));
                it.manual_rent = false;
            } else if (field === 'rent_price_vnd') {
                it.rent_price_vnd = Math.max(0, Number(val) || 0);
                it.manual_rent = true;
            } else {
                it[field] = val;
            }
            this._refreshTotalsDom();
        },

        applyGlobalPayback(months) {
            const m = Math.max(1, Math.min(60, Number(months) || 6));
            this.state.payback_months = m;
            if (this.mode === 'super_admin') {
                this.state.groups.forEach(g => g.items.forEach(it => {
                    it.payback_months = m;
                    it.manual_rent = false;
                }));
            }
            this.render();
        },

        applyGlobalMargin(pct) {
            const p = Math.max(0, Math.min(200, Number(pct) || 0));
            this.state.margin_pct = p;
            if (this.mode === 'super_admin') {
                this.state.groups.forEach(g => g.items.forEach(it => {
                    it.margin_pct = p;
                    it.manual_rent = false;
                }));
            }
            this.render();
        },

        computeSummary() {
            let totalCost = 0;
            let rawHwRent = 0;
            let totalQty = 0;
            const groupTotals = [];
            this.state.groups.forEach(g => {
                let gRent = 0;
                let gCost = 0;
                let gQty = 0;
                if (g.enabled) {
                    (g.items || []).forEach(it => {
                        const q = Math.max(it.locked ? (Number(it.min_qty) || 1) : 1, Number(it.qty) || 1);
                        const u = this.calcItemRent(it);
                        gQty += q;
                        gRent += u * q;
                        if (this.mode === 'super_admin') gCost += (Number(it.cost_vnd) || 0) * q;
                    });
                    rawHwRent += gRent;
                    totalCost += gCost;
                    totalQty += gQty;
                }
                groupTotals.push({ rent: gRent, cost: gCost, qty: gQty });
            });
            const discPct = Math.max(0, Math.min(80, Number(this.state.discount_pct) || 0));
            const hwRentAfterDisc = Math.round((rawHwRent * (1 - discPct / 100)) / 1000) * 1000;
            const swFee = this.state.include_software ? Math.max(0, Number(this.state.software_fee_vnd) || 0) : 0;
            const grandMonthly = hwRentAfterDisc + swFee;
            const depositMonths = Math.max(0, Number(this.state.deposit_months) || 0);
            const depositVnd = hwRentAfterDisc * depositMonths;
            const realPayback = (hwRentAfterDisc > 0 && totalCost > 0) ? (totalCost / hwRentAfterDisc) : 0;
            return { totalCost, rawHwRent, hwRentAfterDisc, swFee, grandMonthly, depositVnd, realPayback, totalQty, groupTotals };
        },

        _refreshTotalsDom() {
            const s = this.computeSummary();
            this.state.groups.forEach((g, gIdx) => {
                const gtEl = document.getElementById(`haas-grp-sub-${gIdx}`);
                if (gtEl) gtEl.textContent = g.enabled ? fmtVnd(s.groupTotals[gIdx].rent) + '/tháng' : 'ĐÃ TẮT (0 đ)';
                (g.items || []).forEach((it, iIdx) => {
                    const u = this.calcItemRent(it);
                    const lt = u * (Number(it.qty) || 1);
                    const uEl = document.getElementById(`haas-unit-${gIdx}-${iIdx}`);
                    if (uEl && document.activeElement !== uEl) uEl.value = u;
                    const lEl = document.getElementById(`haas-line-${gIdx}-${iIdx}`);
                    if (lEl) lEl.textContent = fmtVnd(lt);
                });
            });
            const setTxt = (id, v) => { const el = document.getElementById(id); if (el) el.textContent = v; };
            setTxt('haas-sum-hw-rent', fmtVnd(s.hwRentAfterDisc));
            setTxt('haas-sum-sw-fee', fmtVnd(s.swFee));
            setTxt('haas-sum-grand-monthly', fmtVnd(s.grandMonthly));
            setTxt('haas-sum-deposit', fmtVnd(s.depositVnd));
            setTxt('haas-sum-first-pay', fmtVnd(s.grandMonthly + s.depositVnd));
            if (this.mode === 'super_admin') {
                setTxt('haas-sum-capex', fmtVnd(s.totalCost));
                setTxt('haas-sum-payback', s.realPayback > 0 ? `${s.realPayback.toFixed(1)} tháng` : '—');
                setTxt('haas-sum-profit12', fmtVnd(Math.max(0, s.hwRentAfterDisc * 12 - s.totalCost)));
            }
        },

        async saveQuote(silent = false) {
            const s = this.computeSummary();
            const isPartner = this.mode === 'partner';
            const groupsPayload = this.state.groups.map(g => ({
                key: g.key,
                name: g.name,
                icon: g.icon,
                linked_module: g.linked_module,
                enabled: !!g.enabled,
                items: (g.items || []).map(it => {
                    const u = this.calcItemRent(it);
                    if (isPartner) {
                        return {
                            device_id: it.device_id || 0,
                            public_name: it.public_name || '',
                            brand: it.brand || '',
                            public_specs: it.public_specs || '',
                            image_url: it.image_url || '',
                            qty: Number(it.qty) || 1,
                            min_qty: Number(it.min_qty) || 1,
                            locked: !!it.locked,
                            rent_price_vnd: u
                        };
                    }
                    return {
                        device_id: it.device_id || 0,
                        device_code: it.device_code || '',
                        public_name: it.public_name || '',
                        model_code: it.model_code || '',
                        brand: it.brand || '',
                        public_specs: it.public_specs || '',
                        image_url: it.image_url || '',
                        qty: Number(it.qty) || 1,
                        min_qty: Number(it.min_qty) || 1,
                        locked: !!it.locked,
                        cost_vnd: Number(it.cost_vnd) || 0,
                        payback_months: Number(it.payback_months) || this.state.payback_months,
                        margin_pct: Number(it.margin_pct != null ? it.margin_pct : this.state.margin_pct),
                        rent_price_vnd: u
                    };
                })
            }));
            const url = isPartner ? '/api/partner/haas/quotes/save' : '/api/haas/quotes/save';
            const body = {
                quote_code: this.state.quote_code || '',
                customer_name: this.state.customer_name,
                customer_phone: this.state.customer_phone,
                store_name: this.state.store_name,
                package_tier: this.state.package_tier,
                discount_pct: Number(this.state.discount_pct) || 0,
                deposit_months: Number(this.state.deposit_months) || 0,
                software_fee_vnd: s.swFee,
                total_rent_vnd: s.grandMonthly,
                groups: groupsPayload,
                notes: this.state.notes
            };
            if (!isPartner) {
                body.payback_months = Number(this.state.payback_months) || 6;
                body.margin_pct = Number(this.state.margin_pct) || 15;
                body.total_cost_vnd = s.totalCost;
            }
            const r = await fetch(url, {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                credentials: 'same-origin',
                body: JSON.stringify(body)
            });
            const d = await r.json();
            if (d.success) {
                this.state.quote_code = d.quote_code || this.state.quote_code;
                if (!silent) alert(d.message || 'Đã lưu báo giá thành công!');
                await this.reloadData();
                this.render();
                return this.state.quote_code || '';
            } else {
                if (!silent) alert(d.message || 'Không thể lưu báo giá!');
                return '';
            }
        },

        openSavedQuote(qId) {
            const q = this.quotes.find(x => Number(x.id) === Number(qId));
            if (!q) return;
            let parsed = [];
            try { parsed = JSON.parse(q.items_json || '[]'); } catch (_) {}
            this.state.quote_code = q.quote_code || '';
            this.state.customer_name = q.customer_name || '';
            this.state.customer_phone = q.customer_phone || '';
            this.state.store_name = q.store_name || '';
            this.state.package_tier = TIER_THEMES[q.package_tier] ? q.package_tier : 'pro';
            const preset = this.presets.find(p => p.tier === this.state.package_tier);
            this.state.plan_code = preset ? preset.plan_code : this.state.package_tier.toUpperCase();
            this.state.plan_name = preset ? preset.plan_name : '';
            this.state.discount_pct = Number(q.discount_pct) || 0;
            this.state.deposit_months = Number(q.deposit_months) || 2;
            this.state.software_fee_vnd = Number(q.software_fee_vnd) || 0;
            this.state.include_software = Number(q.software_fee_vnd) > 0;
            this.state.notes = q.notes || '';
            if (this.mode === 'super_admin') {
                this.state.payback_months = Number(q.payback_months) || 6;
                this.state.margin_pct = Number(q.margin_pct) || 15;
            }
            // Handle both grouped v2 and legacy flat v1 items
            if (Array.isArray(parsed) && parsed.length && parsed[0] && Array.isArray(parsed[0].items)) {
                this.state.groups = parsed.map(g => ({
                    ...g,
                    enabled: g.enabled !== false,
                    items: (g.items || []).map(it => ({ ...it, manual_rent: this.mode === 'super_admin' }))
                }));
            } else {
                this.state.groups = [{
                    key: 'custom', name: 'Danh Sách Thiết Bị', icon: 'fa-cubes', linked_module: '', enabled: true,
                    items: (parsed || []).map(it => ({ ...it, manual_rent: this.mode === 'super_admin' }))
                }];
            }
            this.subtab = 'builder';
            this.render();
        },

        async deleteQuote(qId) {
            if (this.mode !== 'super_admin') return;
            if (!confirm('Xóa báo giá này khỏi lịch sử?')) return;
            const r = await fetch('/api/haas/quotes/delete', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                credentials: 'same-origin',
                body: JSON.stringify({ id: qId })
            });
            const d = await r.json();
            if (d.success) { await this.reloadData(); this.render(); }
        },

        // SuperAdmin Catalog CRUD
        openDeviceEditor(devId = 0) {
            if (this.mode !== 'super_admin') return;
            const d = devId ? (this.devices.find(x => Number(x.id) === Number(devId)) || {}) : {};
            const modal = document.getElementById('haas-device-modal');
            if (!modal) return;
            const set = (id, v) => { const el = document.getElementById(id); if (el) el.value = v == null ? '' : v; };
            set('hd-id', d.id || 0);
            set('hd-code', d.device_code || '');
            set('hd-cat', d.category || 'pos_terminal');
            set('hd-pub-name', d.public_name || '');
            set('hd-model', d.model_code || '');
            set('hd-brand', d.brand || '');
            set('hd-specs', d.public_specs || '');
            set('hd-img', d.image_url || '');
            set('hd-src', d.source_note || '');
            set('hd-cost', d.cost_vnd || 0);
            set('hd-payback', d.payback_months || 6);
            set('hd-margin', d.margin_pct != null ? d.margin_pct : 15);
            set('hd-rent', d.rent_price_vnd || 0);
            set('hd-sort', d.sort_order || 100);
            const act = document.getElementById('hd-active');
            if (act) act.checked = (d.active == null ? true : Number(d.active) === 1);
            modal.classList.remove('hidden');
            modal.classList.add('flex');
        },

        closeDeviceEditor() {
            const modal = document.getElementById('haas-device-modal');
            if (modal) { modal.classList.add('hidden'); modal.classList.remove('flex'); }
        },

        async uploadDeviceImage(inputEl) {
            if (!inputEl || !inputEl.files || !inputEl.files[0]) return;
            const fd = new FormData();
            fd.append('file', inputEl.files[0]);
            const r = await fetch('/api/haas/devices/upload_image', { method: 'POST', credentials: 'same-origin', body: fd });
            const d = await r.json();
            if (d.success && d.image_url) {
                const el = document.getElementById('hd-img');
                if (el) el.value = d.image_url;
            } else {
                alert(d.message || 'Upload ảnh thất bại!');
            }
            inputEl.value = '';
        },

        async saveDeviceEditor(e) {
            e.preventDefault();
            const g = (id) => (document.getElementById(id) || {}).value || '';
            const payload = {
                id: parseInt(g('hd-id'), 10) || 0,
                device_code: g('hd-code').trim(),
                category: g('hd-cat'),
                public_name: g('hd-pub-name').trim(),
                model_code: g('hd-model').trim(),
                brand: g('hd-brand').trim(),
                public_specs: g('hd-specs').trim(),
                image_url: g('hd-img').trim(),
                source_note: g('hd-src').trim(),
                cost_vnd: Number(g('hd-cost')) || 0,
                payback_months: Number(g('hd-payback')) || 6,
                margin_pct: Number(g('hd-margin')) || 15,
                rent_price_vnd: Number(g('hd-rent')) || 0,
                sort_order: parseInt(g('hd-sort'), 10) || 100,
                active: (document.getElementById('hd-active') && document.getElementById('hd-active').checked) ? 1 : 0
            };
            const r = await fetch('/api/haas/devices/save', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                credentials: 'same-origin',
                body: JSON.stringify(payload)
            });
            const d = await r.json();
            if (d.success) {
                this.closeDeviceEditor();
                await this.reloadData();
                this.render();
            } else {
                alert(d.message || 'Không lưu được thiết bị!');
            }
        },

        async deleteDevice(devId) {
            if (!confirm('Xóa thiết bị này khỏi thư viện HaaS?')) return;
            const r = await fetch('/api/haas/devices/delete', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                credentials: 'same-origin',
                body: JSON.stringify({ id: devId })
            });
            const d = await r.json();
            if (d.success) { await this.reloadData(); this.render(); }
        },

        // =========================================================================
        // 4-POSTER THEMED A4 COMMERCIAL QUOTE LETTERHEAD (ZERO INTERNAL LEAKAGE)
        // =========================================================================
        printQuoteA4() {
            const s = this.computeSummary();
            const isPartner = this.mode === 'partner';
            const theme = TIER_THEMES[this.state.package_tier] || TIER_THEMES.pro;
            const posterUrl = window.location.origin + theme.poster;
            const brandTitle = isPartner && this.partnerProfile
                ? (this.partnerProfile.company_name || 'ĐỐI TÁC CYBERNEXUS')
                : 'CYBERNEXUS OS';
            const brandSub = isPartner && this.partnerProfile
                ? `Đối Tác Ủy Quyền Chính Thức • ${this.partnerProfile.contact_name || ''} • Hotline: ${this.partnerProfile.phone || ''}`
                : 'Hệ Sinh Thái Quản Trị F&B Toàn Diện • POS • WiFi Marketing • FaceID AI • Auto-DJ';
            const today = new Date().toLocaleDateString('vi-VN');

            let stt = 0;
            const groupsHtml = this.state.groups.map((g, gIdx) => {
                if (!g.enabled) return '';
                const gSub = s.groupTotals[gIdx] ? s.groupTotals[gIdx].rent : 0;
                const itemRows = (g.items || []).map(it => {
                    stt++;
                    const u = this.calcItemRent(it);
                    const lt = u * (Number(it.qty) || 1);
                    const imgHtml = it.image_url
                        ? `<img src="${esc(it.image_url)}" style="width:44px;height:44px;object-fit:cover;border-radius:8px;border:1px solid #e2e8f0;" />`
                        : `<div style="width:44px;height:44px;border-radius:8px;background:${theme.softBg};border:1px solid ${theme.softBd};display:flex;align-items:center;justify-content:center;color:${theme.textDark};font-size:11px;font-weight:800;">#${stt}</div>`;
                    return `<tr>
                        <td style="padding:8px 6px;border-bottom:1px solid #e2e8f0;text-align:center;color:#64748b;font-weight:700;">${stt}</td>
                        <td style="padding:8px 6px;border-bottom:1px solid #e2e8f0;text-align:center;">${imgHtml}</td>
                        <td style="padding:8px 8px;border-bottom:1px solid #e2e8f0;">
                            <div style="font-weight:700;color:#0f172a;font-size:12.5px;">${esc(it.public_name)}</div>
                            ${it.brand ? `<span style="display:inline-block;margin-top:2px;padding:1px 6px;border-radius:99px;background:${theme.softBg};color:${theme.textDark};border:1px solid ${theme.softBd};font-size:10px;font-weight:700;">${esc(it.brand)}</span>` : ''}
                            ${it.public_specs ? `<div style="font-size:11px;color:#475569;margin-top:3px;line-height:1.35;">${esc(it.public_specs)}</div>` : ''}
                        </td>
                        <td style="padding:8px 6px;border-bottom:1px solid #e2e8f0;text-align:center;font-weight:800;color:#0f172a;">${Number(it.qty) || 1}</td>
                        <td style="padding:8px 8px;border-bottom:1px solid #e2e8f0;text-align:right;font-family:Consolas,monospace;color:#334155;">${fmtVnd(u)}</td>
                        <td style="padding:8px 8px;border-bottom:1px solid #e2e8f0;text-align:right;font-family:Consolas,monospace;font-weight:800;color:#0f172a;">${fmtVnd(lt)}</td>
                    </tr>`;
                }).join('');
                return `
                    <tr style="background:${theme.softBg};">
                        <td colspan="4" style="padding:9px 10px;border-top:2px solid ${theme.accent};border-bottom:1px solid ${theme.softBd};">
                            <div style="font-weight:800;color:${theme.textDark};font-size:12.5px;text-transform:uppercase;letter-spacing:0.3px;">${esc(g.name)}</div>
                            ${g.linked_module ? `<div style="font-size:10.5px;color:#475569;margin-top:1px;">Liên kết phần mềm: ${esc(g.linked_module)}</div>` : ''}
                        </td>
                        <td colspan="2" style="padding:9px 10px;border-top:2px solid ${theme.accent};border-bottom:1px solid ${theme.softBd};text-align:right;font-family:Consolas,monospace;font-weight:800;color:${theme.textDark};font-size:12.5px;">
                            ${fmtVnd(gSub)} / tháng
                        </td>
                    </tr>
                    ${itemRows}
                `;
            }).join('');

            const sheetBody = `
            <div class="hq-sheet-root" style="width:820px;background:#ffffff;border-radius:14px;overflow:hidden;box-shadow:0 20px 50px rgba(15,23,42,0.22);font-family:'Segoe UI',system-ui,-apple-system,Arial,sans-serif;color:#0f172a;font-size:12.5px;position:relative;-webkit-print-color-adjust:exact;print-color-adjust:exact;">
                <div style="position:relative;color:#fff;padding:24px 28px 20px;background:linear-gradient(125deg,${theme.c1}ee 0%,${theme.c2}f2 68%,${theme.c1}e6 100%),url('${posterUrl}') center/cover no-repeat;border-bottom:4px solid ${theme.accent};">
                    <div style="display:flex;justify-content:space-between;align-items:flex-start;gap:16px;">
                        <div>
                            <div style="display:inline-block;padding:4px 12px;border-radius:999px;background:rgba(255,255,255,0.14);border:1px solid ${theme.accent};color:#fff;font-size:10.5px;font-weight:800;letter-spacing:0.8px;text-transform:uppercase;margin-bottom:8px;">${esc(theme.chip)}</div>
                            <div style="font-size:22px;font-weight:900;letter-spacing:0.5px;margin:0;color:#ffffff;">${esc(brandTitle)}</div>
                            <div style="font-size:11.5px;color:rgba(255,255,255,0.86);margin-top:4px;max-width:440px;line-height:1.4;">${esc(brandSub)}</div>
                        </div>
                        <div style="text-align:right;background:rgba(15,23,42,0.48);border:1px solid rgba(255,255,255,0.22);border-radius:10px;padding:10px 14px;min-width:190px;">
                            <div style="font-size:14px;font-weight:900;letter-spacing:0.4px;color:#fff;">BẢNG BÁO GIÁ DỊCH VỤ</div>
                            <div style="font-size:11px;color:rgba(255,255,255,0.85);margin-top:3px;">Mã phiếu: <b id="hq-sheet-code">${esc(this.state.quote_code || 'Bản nháp')}</b></div>
                            <div style="font-size:11px;color:rgba(255,255,255,0.85);margin-top:2px;">Ngày lập: <b>${new Date().toLocaleDateString('vi-VN')}</b></div>
                            <div style="font-size:11px;color:rgba(255,255,255,0.85);margin-top:2px;">Hiệu lực: <b>15 ngày</b></div>
                        </div>
                    </div>
                </div>
                <div style="padding:20px 26px 26px;">
                    <div style="display:flex;justify-content:space-between;gap:16px;background:${theme.softBg};border:1px solid ${theme.softBd};border-left:4px solid ${theme.accent};border-radius:10px;padding:12px 16px;margin-bottom:16px;">
                        <div>
                            <div><b>Kính gửi:</b> ${esc(this.state.customer_name || 'Quý Khách Hàng')}</div>
                            <div style="margin-top:4px;"><b>Cơ sở / Quán:</b> ${esc(this.state.store_name || '—')}</div>
                        </div>
                        <div style="text-align:right;">
                            <div><b>Điện thoại:</b> ${esc(this.state.customer_phone || '—')}</div>
                            <div style="margin-top:4px;"><b>Tổng số thiết bị thuê:</b> ${s.totalQty} thiết bị</div>
                        </div>
                    </div>

                    <table style="width:100%;border-collapse:collapse;margin-bottom:16px;border:1px solid #cbd5e1;">
                        <thead>
                            <tr>
                                <th style="background:${theme.c2};color:#fff;padding:9px 8px;font-size:11px;text-transform:uppercase;width:36px;text-align:center;">STT</th>
                                <th style="background:${theme.c2};color:#fff;padding:9px 8px;font-size:11px;text-transform:uppercase;width:54px;text-align:center;">Ảnh</th>
                                <th style="background:${theme.c2};color:#fff;padding:9px 8px;font-size:11px;text-transform:uppercase;text-align:left;">Hạng Mục Thiết Bị &amp; Tính Năng</th>
                                <th style="background:${theme.c2};color:#fff;padding:9px 8px;font-size:11px;text-transform:uppercase;width:44px;text-align:center;">SL</th>
                                <th style="background:${theme.c2};color:#fff;padding:9px 8px;font-size:11px;text-transform:uppercase;width:108px;text-align:right;">Đơn Giá/T</th>
                                <th style="background:${theme.c2};color:#fff;padding:9px 8px;font-size:11px;text-transform:uppercase;width:116px;text-align:right;">Thành Tiền/T</th>
                            </tr>
                        </thead>
                        <tbody>${groupsHtml}</tbody>
                    </table>

                    <div style="display:flex;justify-content:space-between;align-items:flex-start;gap:18px;margin-top:8px;">
                        <div style="flex:1;background:#fffbeb;border:1px solid #fde68a;border-left:4px solid #f59e0b;border-radius:10px;padding:12px 14px;font-size:11.5px;color:#78350f;line-height:1.5;">
                            <div style="font-weight:800;margin-bottom:4px;text-transform:uppercase;">Cam Kết &amp; Điều Khoản Dịch Vụ</div>
                            ${esc(this.state.notes).replace(/\n/g, '<br/>')}
                        </div>
                        <table style="width:340px;border-collapse:collapse;border:1px solid ${theme.softBd};">
                            <tr><td style="padding:7px 12px;border-bottom:1px solid #e2e8f0;font-size:12px;">Tổng thuê thiết bị / tháng:</td><td style="padding:7px 12px;border-bottom:1px solid #e2e8f0;font-size:12px;text-align:right;font-family:Consolas,monospace;font-weight:700;">${fmtVnd(s.rawHwRent)}</td></tr>
                            ${Number(this.state.discount_pct) > 0 ? `<tr><td style="padding:7px 12px;border-bottom:1px solid #e2e8f0;font-size:12px;">Ưu đãi chiết khấu (${Number(this.state.discount_pct)}%):</td><td style="padding:7px 12px;border-bottom:1px solid #e2e8f0;font-size:12px;text-align:right;font-family:Consolas,monospace;color:#16a34a;font-weight:700;">-${fmtVnd(s.rawHwRent - s.hwRentAfterDisc)}</td></tr>` : ''}
                            ${s.swFee > 0 ? `<tr><td style="padding:7px 12px;border-bottom:1px solid #e2e8f0;font-size:12px;">Phần mềm ${esc(this.state.plan_name || this.state.plan_code)}:</td><td style="padding:7px 12px;border-bottom:1px solid #e2e8f0;font-size:12px;text-align:right;font-family:Consolas,monospace;font-weight:700;">${fmtVnd(s.swFee)}</td></tr>` : ''}
                            <tr><td style="background:${theme.c2};color:#fff;font-weight:900;font-size:13.5px;padding:10px 12px;">TỔNG CỘNG / THÁNG:</td><td style="background:${theme.c2};color:#fff;font-weight:900;font-size:13.5px;padding:10px 12px;text-align:right;font-family:Consolas,monospace;">${fmtVnd(s.grandMonthly)}</td></tr>
                            ${s.depositVnd > 0 ? `<tr><td style="padding:7px 12px;border-bottom:1px solid #e2e8f0;font-size:12px;">Đặt cọc thiết bị (${Number(this.state.deposit_months)} tháng):</td><td style="padding:7px 12px;border-bottom:1px solid #e2e8f0;font-size:12px;text-align:right;font-family:Consolas,monospace;">${fmtVnd(s.depositVnd)}</td></tr>` : ''}
                            <tr><td style="padding:7px 12px;font-size:12px;"><b>Thanh toán đợt đầu (T1 + Cọc):</b></td><td style="padding:7px 12px;font-size:12px;text-align:right;font-family:Consolas,monospace;font-weight:900;color:${theme.textDark};">${fmtVnd(s.grandMonthly + s.depositVnd)}</td></tr>
                        </table>
                    </div>

                    <div style="display:flex;justify-content:space-between;gap:30px;margin-top:26px;padding-top:14px;border-top:1px dashed #cbd5e1;text-align:center;">
                        <div style="flex:1;">
                            <div style="font-weight:800;color:#0f172a;font-size:12px;text-transform:uppercase;">Đại Diện Bên Cho Thuê</div>
                            <div style="font-size:10.5px;color:#64748b;margin-top:2px;margin-bottom:44px;">(Ký, ghi rõ họ tên)</div>
                            <div style="font-weight:700;color:#334155;">${esc(brandTitle)}</div>
                        </div>
                        <div style="flex:1;">
                            <div style="font-weight:800;color:#0f172a;font-size:12px;text-transform:uppercase;">Xác Nhận Khách Hàng</div>
                            <div style="font-size:10.5px;color:#64748b;margin-top:2px;margin-bottom:44px;">(Ký, ghi rõ họ tên)</div>
                            <div style="font-weight:700;color:#334155;">${esc(this.state.customer_name || '')}</div>
                        </div>
                    </div>
                </div>
            </div>`;

            const getPdfFileName = () => {
                const sc = (this.state.quote_code || 'BanNhap').replace(/[^A-Za-z0-9_-]/g, '_');
                return `BaoGia_CyberNexus_${sc}.pdf`;
            };
            const ensureSavedBeforeExport = async () => {
                try {
                    const code = await this.saveQuote(true);
                    if (code) {
                        const codeEl = sheetEl?.querySelector('#hq-sheet-code');
                        if (codeEl) codeEl.textContent = code;
                    }
                } catch (_) {}
            };
            const buildPdfBlob = async (sheetEl) => {
                if (typeof window.html2canvas !== 'function' || !window.jspdf || !window.jspdf.jsPDF) {
                    throw new Error('Thư viện tạo PDF chưa sẵn sàng');
                }
                const prevTransform = sheetEl.style.transform;
                const prevMargin = sheetEl.style.marginBottom;
                sheetEl.style.transform = 'none';
                sheetEl.style.marginBottom = '0';
                try {
                    const canvas = await window.html2canvas(sheetEl, {
                        scale: 2,
                        useCORS: true,
                        backgroundColor: '#ffffff',
                        width: 820,
                        windowWidth: 820
                    });
                    const imgData = canvas.toDataURL('image/jpeg', 0.94);
                    const { jsPDF } = window.jspdf;
                    const pdfW = 210;
                    const pdfH = Math.max(297, Math.round((canvas.height * pdfW) / canvas.width));
                    const pdf = new jsPDF({ orientation: 'portrait', unit: 'mm', format: [pdfW, pdfH], compress: true });
                    pdf.addImage(imgData, 'JPEG', 0, 0, pdfW, pdfH, undefined, 'FAST');
                    return pdf.output('blob');
                } finally {
                    sheetEl.style.transform = prevTransform;
                    sheetEl.style.marginBottom = prevMargin;
                }
            };

            document.getElementById('hq-print-overlay')?.remove();
            const ov = document.createElement('div');
            ov.id = 'hq-print-overlay';
            ov.style.cssText = 'position:fixed;inset:0;z-index:9999;background:#0f172a;display:flex;flex-direction:column;';
            const bar = document.createElement('div');
            bar.style.cssText = 'display:flex;align-items:center;justify-content:space-between;gap:8px;padding:calc(10px + env(safe-area-inset-top)) 14px 10px;background:#0b111e;border-bottom:1px solid rgba(148,163,184,0.2);flex-shrink:0;';

            const btnClose = document.createElement('button');
            btnClose.type = 'button';
            btnClose.textContent = '← Đóng';
            btnClose.style.cssText = 'padding:8px 14px;border-radius:10px;background:#1e293b;color:#f8fafc;font-size:13px;font-weight:700;border:1px solid rgba(148,163,184,0.25);cursor:pointer;';
            btnClose.onclick = () => ov.remove();

            const rightBox = document.createElement('div');
            rightBox.style.cssText = 'display:flex;gap:8px;';

            const btnShare = document.createElement('button');
            btnShare.type = 'button';
            btnShare.textContent = 'Chia sẻ PDF';
            btnShare.style.cssText = 'padding:8px 14px;border-radius:10px;background:#0284c7;color:#fff;font-size:13px;font-weight:700;border:none;cursor:pointer;';

            const btnPdf = document.createElement('button');
            btnPdf.type = 'button';
            btnPdf.textContent = 'Tải / In PDF';
            btnPdf.style.cssText = 'padding:8px 14px;border-radius:10px;background:#10b981;color:#022c22;font-size:13px;font-weight:800;border:none;cursor:pointer;';

            rightBox.appendChild(btnShare);
            rightBox.appendChild(btnPdf);
            bar.appendChild(btnClose);
            bar.appendChild(rightBox);

            const stage = document.createElement('div');
            stage.style.cssText = 'flex:1;overflow:auto;padding:12px 8px 36px;background:#cbd5e1;-webkit-overflow-scrolling:touch;display:flex;justify-content:center;align-items:flex-start;';
            const wrap = document.createElement('div');
            wrap.style.cssText = 'width:820px;flex-shrink:0;';
            wrap.innerHTML = sheetBody;
            stage.appendChild(wrap);
            ov.appendChild(bar);
            ov.appendChild(stage);
            document.body.appendChild(ov);

            const sheetEl = wrap.querySelector('.hq-sheet-root');
            const fitSheet = () => {
                if (!sheetEl) return;
                const avail = Math.max(280, stage.clientWidth - 16);
                if (avail < 820) {
                    const sc = avail / 820;
                    sheetEl.style.transformOrigin = 'top left';
                    sheetEl.style.transform = `scale(${sc.toFixed(4)})`;
                    wrap.style.width = `${Math.round(820 * sc)}px`;
                    wrap.style.height = `${Math.round(sheetEl.offsetHeight * sc)}px`;
                } else {
                    sheetEl.style.transform = 'none';
                    wrap.style.width = '820px';
                    wrap.style.height = 'auto';
                }
            };
            setTimeout(fitSheet, 30);

            btnShare.onclick = async () => {
                const orig = btnShare.textContent;
                btnShare.disabled = true;
                btnShare.textContent = 'Đang tạo PDF...';
                try {
                    await ensureSavedBeforeExport();
                    const fileName = getPdfFileName();
                    const blob = await buildPdfBlob(sheetEl);
                    fitSheet();
                    const file = new File([blob], fileName, { type: 'application/pdf' });
                    if (navigator.canShare && navigator.canShare({ files: [file] })) {
                        await navigator.share({ files: [file], title: fileName });
                    } else {
                        const url = URL.createObjectURL(blob);
                        const a = document.createElement('a');
                        a.href = url; a.download = fileName;
                        document.body.appendChild(a); a.click(); a.remove();
                        setTimeout(() => URL.revokeObjectURL(url), 4000);
                    }
                } catch (err) {
                    if (err && err.name !== 'AbortError') alert('Không thể xuất/chia sẻ PDF: ' + (err.message || err));
                } finally {
                    fitSheet();
                    btnShare.disabled = false;
                    btnShare.textContent = orig;
                }
            };

            btnPdf.onclick = async () => {
                const orig = btnPdf.textContent;
                btnPdf.disabled = true;
                btnPdf.textContent = 'Đang xuất PDF...';
                try {
                    await ensureSavedBeforeExport();
                    const fileName = getPdfFileName();
                    const blob = await buildPdfBlob(sheetEl);
                    fitSheet();
                    const url = URL.createObjectURL(blob);
                    const a = document.createElement('a');
                    a.href = url; a.download = fileName;
                    document.body.appendChild(a); a.click(); a.remove();
                    setTimeout(() => URL.revokeObjectURL(url), 6000);
                } catch (err) {
                    alert('Không thể xuất PDF: ' + (err.message || err));
                } finally {
                    fitSheet();
                    btnPdf.disabled = false;
                    btnPdf.textContent = orig;
                }
            };
        },

        render() {
            const root = document.getElementById(this.mountId);
            if (!root) return;
            const isSA = this.mode === 'super_admin';
            const uiCompact = !isSA || document.body?.dataset?.haasCompact === '1';
            const isFullSA = isSA && !uiCompact;
            const s = this.computeSummary();

            const tabBtn = (id, icon, label, shortLabel) => {
                const act = this.subtab === id;
                const lblHtml = shortLabel
                    ? `<span class="sm:hidden">${shortLabel}</span><span class="hidden sm:inline">${label}</span>`
                    : `<span>${label}</span>`;
                return `<button type="button" onclick="HaasQuote.subtab='${id}';HaasQuote.render();" class="flex-1 sm:flex-initial inline-flex items-center justify-center gap-1.5 whitespace-nowrap px-2.5 sm:px-3.5 py-2 rounded-xl text-[11px] sm:text-xs font-bold transition ${act ? 'bg-sky-500/25 text-sky-200 border border-sky-400/40' : 'bg-slate-900/60 text-slate-400 hover:text-white border border-white/10'}"><i class="fas ${icon}"></i>${lblHtml}</button>`;
            };

            let bodyHtml = '';
            if (this.subtab === 'builder') {
                const presetBtns = (this.presets || []).map(p => {
                    const th = TIER_THEMES[p.tier] || TIER_THEMES.pro;
                    const active = this.state.package_tier === p.tier;
                    return `<button type="button" onclick="HaasQuote.applyPreset('${p.tier}')" class="p-3 rounded-2xl text-left border transition shadow-lg ${active ? th.cardActive + ' text-white' : 'bg-slate-900/60 border-white/10 text-slate-300 hover:border-white/30'}">
                        <div class="flex items-center justify-between gap-2">
                            <span class="text-xs font-black ${active ? th.badgeCls : 'text-white'}">${esc(p.name)}</span>
                            <span class="text-[10px] font-mono px-1.5 py-0.5 rounded bg-black/30 text-slate-200">${esc(p.plan_code)}</span>
                        </div>
                        <div class="text-[11px] text-slate-400 mt-1">${esc(p.capacity)}</div>
                        <div class="text-[10px] text-emerald-300 font-mono mt-1">Phần mềm: ${fmtVnd(p.plan_price_month)}/tháng</div>
                    </button>`;
                }).join('');

                const devOptions = this.devices.map(d => {
                    const cat = CAT_LABELS[d.category] || d.category;
                    const priceLabel = fmtVnd(isSA ? d.effective_rent_vnd : d.rent_price_vnd);
                    const suffix = isSA && d.model_code ? ` [${d.model_code}]` : '';
                    return `<option value="${d.id}">[${cat}] ${esc(d.public_name)}${esc(suffix)} — ${priceLabel}/tháng</option>`;
                }).join('');

                const groupsHtml = this.state.groups.map((g, gIdx) => {
                    const gSub = s.groupTotals[gIdx] ? s.groupTotals[gIdx].rent : 0;
                    const rowsHtml = (g.items || []).map((it, iIdx) => {
                        const uRent = this.calcItemRent(it);
                        const lTot = uRent * (Number(it.qty) || 1);
                        const minQ = it.locked ? Math.max(1, Number(it.min_qty) || 1) : 1;
                        const thumb = isFullSA
                            ? (it.image_url
                                ? `<img src="${esc(it.image_url)}" class="w-9 h-9 rounded-lg object-cover border border-white/10 shrink-0" />`
                                : `<div class="w-9 h-9 rounded-lg bg-slate-800/90 border border-white/10 flex items-center justify-center text-slate-400 text-xs shrink-0"><i class="fas fa-microchip"></i></div>`)
                            : '';
                        const actionCell = it.locked
                            ? `<span class="text-[10px] text-slate-500" title="Thiết bị định mức gói (chỉ được tăng SL hoặc thêm mới, muốn bỏ hãy OFF cả Group)"><i class="fas fa-lock"></i></span>`
                            : `<button type="button" onclick="HaasQuote.removeExtraItem(${gIdx},${iIdx})" class="text-rose-400 hover:text-rose-300 p-1" title="Xóa thiết bị thêm thêm"><i class="fas fa-trash"></i></button>`;

                        // Same-category alternatives from catalog for 1-click device swapping (e.g., TP-Link <-> UniFi)
                        const curCat = it.category || (this.devices.find(d => Number(d.id) === Number(it.device_id)) || {}).category || '';
                        const sameCatDevs = curCat ? this.devices.filter(d => d.category === curCat) : [];
                        const swapSelectHtml = sameCatDevs.length > 1
                            ? `<select onchange="HaasQuote.swapDeviceInRow(${gIdx},${iIdx},this.value)" title="Đổi sang thiết bị tương ứng cùng nhóm" class="mt-1 max-w-full text-[11px] py-1 px-2 rounded-lg bg-slate-950/90 border border-cyan-500/35 text-cyan-200 focus:outline-none focus:border-cyan-400 cursor-pointer">
                                ${sameCatDevs.map(d => {
                                    const pr = fmtVnd(isSA ? d.effective_rent_vnd : d.rent_price_vnd);
                                    const modTag = isSA && d.model_code ? ` [${d.model_code}]` : (d.brand ? ` (${d.brand})` : '');
                                    return `<option value="${d.id}" ${Number(d.id) === Number(it.device_id) ? 'selected' : ''}>Đổi: ${esc(d.public_name)}${esc(modTag)} — ${pr}/T</option>`;
                                }).join('')}
                            </select>`
                            : '';

                        if (isFullSA) {
                            return `<tr class="hover:bg-white/[0.03]">
                                <td class="py-2 px-2.5 min-w-[300px]">
                                    <div class="flex items-center gap-2.5">
                                        ${thumb}
                                        <div class="min-w-0 flex-1">
                                            <input type="text" title="${esc(it.public_name)}" value="${esc(it.public_name)}" onchange="HaasQuote.updateItemField(${gIdx},${iIdx},'public_name',this.value)" class="bg-transparent text-xs font-bold text-white w-full focus:outline-none focus:bg-slate-800/80 rounded px-1" />
                                            <div class="text-[10px] text-sky-300 font-mono px-1 break-words">${esc(it.model_code || it.device_code || '')} ${it.brand ? '· ' + esc(it.brand) : ''} ${it.locked ? `<span class="text-amber-300/80">• Min ${minQ}</span>` : '<span class="text-emerald-300">• Thêm ngoài</span>'}</div>
                                            ${swapSelectHtml}
                                        </div>
                                    </div>
                                </td>
                                <td class="py-2 px-2 text-center">
                                    <input id="haas-qty-${gIdx}-${iIdx}" type="number" min="${minQ}" value="${Number(it.qty) || minQ}" oninput="HaasQuote.updateItemField(${gIdx},${iIdx},'qty',this.value)" class="liquid-input w-14 text-center text-xs py-1 px-1 font-mono" />
                                </td>
                                <td class="py-2 px-2 text-right">
                                    <input type="number" min="0" step="50000" value="${Math.round(Number(it.cost_vnd) || 0)}" oninput="HaasQuote.updateItemField(${gIdx},${iIdx},'cost_vnd',this.value)" class="liquid-input w-28 text-right text-xs py-1 px-2 font-mono text-amber-300" />
                                </td>
                                <td class="py-2 px-2 text-center">
                                    <input type="number" min="1" max="60" step="0.5" value="${Number(it.payback_months) || this.state.payback_months}" oninput="HaasQuote.updateItemField(${gIdx},${iIdx},'payback_months',this.value)" class="liquid-input w-16 text-center text-xs py-1 px-1 font-mono text-purple-300" />
                                </td>
                                <td class="py-2 px-2 text-right">
                                    <input id="haas-unit-${gIdx}-${iIdx}" type="number" min="0" step="10000" value="${uRent}" oninput="HaasQuote.updateItemField(${gIdx},${iIdx},'rent_price_vnd',this.value)" class="liquid-input w-28 text-right text-xs py-1 px-2 font-mono text-emerald-300 font-bold" />
                                </td>
                                <td id="haas-line-${gIdx}-${iIdx}" class="py-2 px-2.5 text-right font-mono font-bold text-cyan-300 whitespace-nowrap">${fmtVnd(lTot)}</td>
                                <td class="py-2 px-2 text-center">${actionCell}</td>
                            </tr>`;
                        }
                        const shortGrpName = String(g.name || '').replace(/^Nhóm\s+/i, '');
                        return `<div class="p-2.5 space-y-1.5 border-b border-white/5 last:border-b-0">
                            <div class="flex items-start justify-between gap-2">
                                <div class="min-w-0 flex-1">
                                    <div class="text-xs font-bold text-white leading-snug">${esc(it.public_name)}</div>
                                    ${it.brand ? `<div class="text-[10.5px] text-teal-300 font-semibold">${esc(it.brand)}</div>` : ''}
                                </div>
                                <div class="shrink-0">${actionCell}</div>
                            </div>
                            ${swapSelectHtml ? `<div class="w-full [&>select]:w-full">${swapSelectHtml}</div>` : ''}
                            <div class="flex items-center justify-between gap-2 pt-0.5 text-xs">
                                <div class="flex items-center gap-1.5">
                                    <span class="text-[10.5px] text-slate-400">SL</span>
                                    <input id="haas-qty-${gIdx}-${iIdx}" type="number" min="${minQ}" value="${Number(it.qty) || minQ}" oninput="HaasQuote.updateItemField(${gIdx},${iIdx},'qty',this.value)" class="w-14 text-center text-xs py-1 px-1 rounded-lg bg-slate-900/80 border border-white/15 text-white font-mono" />
                                </div>
                                <div class="text-right font-mono whitespace-nowrap">
                                    <span class="text-[10.5px] text-slate-400 mr-1.5">${fmtVnd(uRent)}/t</span>
                                    <b id="haas-line-${gIdx}-${iIdx}" class="text-cyan-300">${fmtVnd(lTot)}</b>
                                </div>
                            </div>
                        </div>`;
                    }).join('');

                    return `
                        <div class="rounded-2xl border transition ${g.enabled ? 'bg-slate-900/65 border-white/15' : 'bg-slate-950/50 border-white/5 opacity-60'} overflow-hidden">
                            <div class="px-3.5 py-2.5 bg-slate-950/60 border-b border-white/10 space-y-1.5">
                                <div class="flex items-start justify-between gap-2.5">
                                    <div class="min-w-0 flex-1">
                                        <div class="text-xs font-extrabold text-white flex items-center gap-1.5 leading-snug">
                                            <i class="fas ${esc(g.icon || 'fa-cubes')} text-cyan-400 shrink-0"></i>
                                            <span>${esc(isFullSA ? g.name : String(g.name || '').replace(/^Nhóm\s+/i, ''))}</span>
                                        </div>
                                        ${g.linked_module && isFullSA ? `<div class="text-[10px] text-slate-400 truncate">Liên kết phần mềm: <span class="text-sky-300">${esc(g.linked_module)}</span></div>` : ''}
                                    </div>
                                    <label class="cn-ios-sw shrink-0" aria-label="Bật/tắt nhóm thiết bị"><input type="checkbox" ${g.enabled ? 'checked' : ''} onchange="HaasQuote.toggleGroup(${gIdx})" /><span></span></label>
                                </div>
                                <div class="flex items-center justify-between text-[11px]">
                                    <span class="text-slate-400">${g.enabled ? `${(g.items || []).length} thiết bị` : 'Đang tắt'}</span>
                                    <span id="haas-grp-sub-${gIdx}" class="font-mono font-black whitespace-nowrap ${g.enabled ? 'text-emerald-300' : 'text-slate-500'}">${g.enabled ? fmtVnd(gSub) + '/tháng' : '0 đ'}</span>
                                </div>
                            </div>
                            ${g.enabled ? `
                            <div class="p-2.5 space-y-2.5">
                                ${isFullSA ? `
                                <div class="overflow-x-auto rounded-xl border border-white/10">
                                    <table class="w-full text-left border-collapse text-xs">
                                        <thead>
                                            <tr class="bg-slate-950/70 text-slate-400 text-[10px] uppercase border-b border-white/10">
                                                <th class="py-2 px-2.5">Thiết Bị &amp; Model Nội Bộ</th>
                                                <th class="py-2 px-1.5 text-center w-12">SL</th>
                                                <th class="py-2 px-2 text-right w-28 text-amber-300">Giá Vốn</th>
                                                <th class="py-2 px-2 text-center w-20 text-purple-300">Hoàn Vốn</th>
                                                <th class="py-2 px-2 text-right w-24 text-emerald-300">Thuê / Tháng</th>
                                                <th class="py-2 px-2 text-right w-24 text-cyan-300">Thành tiền</th>
                                                <th class="py-2 px-1 text-center w-8"></th>
                                            </tr>
                                        </thead>
                                        <tbody class="divide-y divide-white/5">${rowsHtml}</tbody>
                                    </table>
                                </div>` : `
                                <div class="rounded-xl border border-white/10 bg-slate-950/40 overflow-hidden">${rowsHtml}</div>`}
                                <div class="flex flex-wrap items-center gap-2 pt-1">
                                    <select id="haas-add-dev-grp-${gIdx}" class="flex-1 min-w-0 w-full sm:w-auto text-xs py-1.5 px-2.5 rounded-xl bg-slate-950/80 border border-white/15 text-slate-200">${devOptions}</select>
                                    <button type="button" onclick="HaasQuote.addDeviceToGroup(${gIdx})" class="py-1.5 px-3 rounded-xl text-xs font-bold bg-sky-500/20 hover:bg-sky-500/35 text-sky-200 border border-sky-400/35 shrink-0"><i class="fas fa-plus mr-1"></i>${isFullSA ? 'Thêm Vào Nhóm Này' : 'Thêm'}</button>
                                </div>
                            </div>` : ''}
                        </div>
                    `;
                }).join('');

                bodyHtml = `
                    <div class="grid grid-cols-1 sm:grid-cols-2 lg:grid-cols-4 gap-3 mb-4">${presetBtns}</div>

                    <div class="grid grid-cols-1 lg:grid-cols-3 gap-4 mb-4">
                        <div class="lg:col-span-2 p-4 rounded-2xl bg-slate-900/60 border border-white/10 space-y-3">
                            <div class="text-xs font-bold text-sky-300 uppercase tracking-wider"><i class="fas fa-store mr-1.5"></i>Thông Tin Khách Hàng</div>
                            ${(this.csLeads && this.csLeads.length) ? `
                            <div>
                                <select onchange="HaasQuote.pickCsLead(this.value)" class="liquid-input w-full text-xs py-2 px-3 rounded-xl bg-slate-950/80 border border-sky-500/35 text-sky-200 font-semibold">
                                    <option value="">Chọn khách</option>
                                    ${this.csLeads.map(l => `<option value="${l.id}">${esc(l.customer_name || 'Khách')} · ${esc(l.phone || '')} ${l.store_name ? '(' + esc(l.store_name) + ')' : ''}</option>`).join('')}
                                </select>
                            </div>` : ''}
                            <div class="grid grid-cols-1 sm:grid-cols-3 gap-2.5">
                                <input type="text" placeholder="Tên khách hàng / Chủ quán" value="${esc(this.state.customer_name)}" oninput="HaasQuote.state.customer_name=this.value" class="liquid-input text-xs py-2 px-3 rounded-xl bg-slate-950/70 border border-white/10 text-white" />
                                <input type="text" placeholder="Số điện thoại" value="${esc(this.state.customer_phone)}" oninput="HaasQuote.state.customer_phone=this.value" class="liquid-input text-xs py-2 px-3 rounded-xl bg-slate-950/70 border border-white/10 text-white" />
                                <input type="text" placeholder="Tên quán / Cơ sở" value="${esc(this.state.store_name)}" oninput="HaasQuote.state.store_name=this.value" class="liquid-input text-xs py-2 px-3 rounded-xl bg-slate-950/70 border border-white/10 text-white" />
                            </div>
                            <div class="grid grid-cols-${isFullSA ? '2 sm:grid-cols-5' : '2 sm:grid-cols-3'} gap-2 sm:gap-2.5">
                                ${isFullSA ? `
                                <div>
                                    <label class="block text-[10px] text-purple-300 font-bold mb-1">Thu hồi vốn (Tháng)</label>
                                    <select onchange="HaasQuote.applyGlobalPayback(this.value)" class="liquid-input w-full text-xs py-1.5 px-2 rounded-xl bg-slate-950/70 border border-purple-500/30 text-purple-200 font-bold">
                                        ${[3, 4, 5, 6, 9, 12].map(m => `<option value="${m}" ${Number(this.state.payback_months) === m ? 'selected' : ''}>${m} tháng</option>`).join('')}
                                    </select>
                                </div>
                                <div>
                                    <label class="block text-[10px] text-amber-300 font-bold mb-1">Dự phòng BH (%)</label>
                                    <input type="number" min="0" max="100" value="${Number(this.state.margin_pct)}" onchange="HaasQuote.applyGlobalMargin(this.value)" class="liquid-input w-full text-xs py-1.5 px-2 rounded-xl bg-slate-950/70 border border-amber-500/30 text-amber-200 font-mono" />
                                </div>` : ''}
                                <div>
                                    <label class="block text-[10px] text-slate-400 font-bold mb-1 whitespace-nowrap">Chiết khấu (%)</label>
                                    <input type="number" min="0" max="80" value="${Number(this.state.discount_pct)}" oninput="HaasQuote.state.discount_pct=Number(this.value)||0;HaasQuote._refreshTotalsDom();" class="liquid-input w-full text-xs py-1.5 px-2 rounded-xl bg-slate-950/70 border border-white/10 text-white font-mono" />
                                </div>
                                <div>
                                    <label class="block text-[10px] text-slate-400 font-bold mb-1 whitespace-nowrap">Đặt cọc (Tháng)</label>
                                    <input type="number" min="0" max="12" value="${Number(this.state.deposit_months)}" oninput="HaasQuote.state.deposit_months=Number(this.value)||0;HaasQuote._refreshTotalsDom();" class="liquid-input w-full text-xs py-1.5 px-2 rounded-xl bg-slate-950/70 border border-white/10 text-white font-mono" />
                                </div>
                                <div class="${isFullSA ? '' : 'col-span-2 sm:col-span-1'}">
                                    <label class="block text-[10px] text-emerald-300 font-bold mb-1 whitespace-nowrap truncate">Gộp gói phần mềm</label>
                                    <div style="display:flex;align-items:center;gap:8px;padding:0 10px;height:40px;border-radius:0.75rem;background:rgba(2,6,23,0.7);border:1px solid rgba(16,185,129,0.3);">
                                        <input type="checkbox" ${this.state.include_software ? 'checked' : ''} onchange="HaasQuote.state.include_software=this.checked;HaasQuote._refreshTotalsDom();" class="accent-emerald-400" style="width:16px;height:16px;flex-shrink:0;margin:0;cursor:pointer;" title="Gộp phí phần mềm" />
                                        <select onchange="HaasQuote.selectSoftwarePlanOnly(this.value)" style="background:transparent;border:none;outline:none;font-size:12px;font-weight:700;color:#6ee7b7;cursor:pointer;min-width:0;max-width:110px;">
                                            ${(this.presets || []).map(p => `<option value="${esc(p.tier)}" style="background:#0f172a;color:#f8fafc" ${this.state.plan_code === p.plan_code ? 'selected' : ''}>${esc(p.plan_code)}</option>`).join('')}
                                        </select>
                                        <input type="number" min="0" step="10000" value="${Number(this.state.software_fee_vnd)}" ${isSA ? '' : 'readonly'} oninput="HaasQuote.state.software_fee_vnd=Number(this.value)||0;HaasQuote._refreshTotalsDom();" style="flex:1;min-width:0;width:100%;background:transparent;border:none;outline:none;text-align:right;font-family:ui-monospace,SFMono-Regular,Menlo,monospace;font-size:12px;color:#a7f3d0;padding:0;" />
                                    </div>
                                </div>
                            </div>
                        </div>

                        <div class="p-4 rounded-2xl bg-slate-900/80 border border-emerald-500/30 flex flex-col justify-between space-y-2.5">
                            <div class="space-y-1.5 text-xs">
                                <div class="flex justify-between text-slate-300"><span>Thuê thiết bị / tháng:</span><b id="haas-sum-hw-rent" class="font-mono text-white">${fmtVnd(s.hwRentAfterDisc)}</b></div>
                                <div class="flex justify-between text-slate-300"><span>Phần mềm (${esc(this.state.plan_code)}):</span><b id="haas-sum-sw-fee" class="font-mono text-sky-300">${fmtVnd(s.swFee)}</b></div>
                                <div class="flex justify-between text-slate-300"><span>Đặt cọc thiết bị:</span><b id="haas-sum-deposit" class="font-mono text-amber-300">${fmtVnd(s.depositVnd)}</b></div>
                                <div class="flex justify-between text-sm pt-2 border-t border-white/10"><span class="font-bold text-emerald-300">TỔNG THUÊ / THÁNG:</span><b id="haas-sum-grand-monthly" class="font-mono text-emerald-300">${fmtVnd(s.grandMonthly)}</b></div>
                                <div class="flex justify-between text-[11px] text-slate-400"><span>Thanh toán đợt đầu (T1+Cọc):</span><b id="haas-sum-first-pay" class="font-mono text-sky-300">${fmtVnd(s.grandMonthly + s.depositVnd)}</b></div>
                                ${isSA ? `
                                <div class="mt-2 pt-2 border-t border-amber-500/25 space-y-1 text-[11px] bg-amber-500/10 rounded-xl p-2.5">
                                    <div class="font-bold text-amber-300"><i class="fas fa-lock mr-1"></i>Phân Tích Nội Bộ (Ẩn khi in &amp; Ẩn ĐL)</div>
                                    <div class="flex justify-between text-slate-300"><span>Tổng vốn đầu tư (CAPEX):</span><b id="haas-sum-capex" class="font-mono text-amber-200">${fmtVnd(s.totalCost)}</b></div>
                                    <div class="flex justify-between text-slate-300"><span>Hoàn vốn thực tế:</span><b id="haas-sum-payback" class="font-mono text-purple-300">${s.realPayback > 0 ? s.realPayback.toFixed(1) + ' tháng' : '—'}</b></div>
                                    <div class="flex justify-between text-slate-300"><span>Lãi ròng dự kiến năm 1:</span><b id="haas-sum-profit12" class="font-mono text-emerald-300">${fmtVnd(Math.max(0, s.hwRentAfterDisc * 12 - s.totalCost))}</b></div>
                                </div>` : ''}
                            </div>
                            <div class="flex gap-2 pt-1">
                                <button type="button" onclick="HaasQuote.saveQuote()" class="flex-1 py-2 px-3 rounded-xl text-xs font-bold bg-emerald-600/30 hover:bg-emerald-600/45 text-emerald-200 border border-emerald-500/40 transition"><i class="fas fa-save mr-1"></i>Lưu Báo Giá</button>
                                <button type="button" onclick="HaasQuote.printQuoteA4()" class="flex-1 py-2 px-3 rounded-xl text-xs font-bold bg-sky-600/30 hover:bg-sky-600/45 text-sky-200 border border-sky-500/40 transition"><i class="fas fa-print mr-1"></i>In / PDF A4</button>
                            </div>
                        </div>
                    </div>

                    <div class="space-y-3 mb-4">${groupsHtml}</div>

                    <div class="p-4 rounded-2xl bg-slate-900/60 border border-white/10">
                        <label class="block text-[11px] text-slate-400 font-semibold mb-1">Cam kết &amp; Điều khoản in trên phiếu báo giá A4:</label>
                        <textarea rows="3" oninput="HaasQuote.state.notes=this.value" class="w-full text-xs p-2.5 rounded-xl bg-slate-950/70 border border-white/10 text-slate-200">${esc(this.state.notes)}</textarea>
                    </div>
                `;
            } else if (this.subtab === 'banggia') {
                bodyHtml = `
                    <div class="rounded-2xl bg-slate-900/70 border border-white/10 overflow-hidden">
                        <div class="px-4 py-2.5 bg-slate-950/70 border-b border-white/10 flex flex-wrap items-center justify-between gap-2">
                            <div class="text-xs font-bold text-sky-300 flex items-center gap-2">
                                <i class="fas fa-file-invoice-dollar"></i> Bảng Giá 4 Gói Phần Mềm CyberNexus OS (In A5 / A4 / A3 &amp; PDF)
                            </div>
                            <a href="/assets/banggia.html" target="_blank" rel="noopener" class="py-1.5 px-3 rounded-xl text-xs font-bold bg-sky-500/20 hover:bg-sky-500/35 text-sky-200 border border-sky-400/35 transition">
                                <i class="fas fa-up-right-from-square mr-1"></i> Mở Toàn Màn Hình / In PDF
                            </a>
                        </div>
                        <iframe src="/assets/banggia.html" class="w-full border-0 bg-slate-950" style="height: 82vh; min-height: 680px;" title="Bảng Giá 4 Gói CyberNexus OS"></iframe>
                    </div>
                `;
            } else if (this.subtab === 'catalog' && isSA) {
                const catRows = this.devices.map(d => `
                    <tr class="hover:bg-white/[0.03]">
                        <td class="py-2.5 px-3">
                            <div class="flex items-center gap-2.5">
                                ${d.image_url ? `<img src="${esc(d.image_url)}" class="w-9 h-9 rounded-lg object-cover border border-white/10" />` : `<div class="w-9 h-9 rounded-lg bg-slate-800 flex items-center justify-center text-slate-500 text-xs"><i class="fas fa-image"></i></div>`}
                                <div>
                                    <div class="font-bold text-white">${esc(d.public_name)}</div>
                                    <div class="text-[10px] text-sky-300 font-mono">${esc(d.device_code)} · ${esc(d.model_code)}</div>
                                    <div class="text-[10px] text-slate-400">${esc(d.brand)} · ${esc(d.source_note)}</div>
                                </div>
                            </div>
                        </td>
                        <td class="py-2.5 px-2 text-slate-300">${esc(CAT_LABELS[d.category] || d.category)}</td>
                        <td class="py-2.5 px-2 text-right font-mono text-amber-300">${fmtVnd(d.cost_vnd)}</td>
                        <td class="py-2.5 px-2 text-center font-mono text-purple-300">${Number(d.payback_months)}T (+${Number(d.margin_pct)}%)</td>
                        <td class="py-2.5 px-2 text-right font-mono font-bold text-emerald-300">${fmtVnd(d.effective_rent_vnd)}${Number(d.rent_price_vnd) > 0 ? ' <span class="text-[9px] text-amber-300">(Cố định)</span>' : ''}</td>
                        <td class="py-2.5 px-2 text-center">
                            <button type="button" onclick="HaasQuote.openDeviceEditor(${d.id})" class="px-2 py-1 rounded-lg bg-sky-500/20 text-sky-300 hover:bg-sky-500/35 mr-1"><i class="fas fa-pen"></i></button>
                            <button type="button" onclick="HaasQuote.deleteDevice(${d.id})" class="px-2 py-1 rounded-lg bg-rose-500/20 text-rose-300 hover:bg-rose-500/35"><i class="fas fa-trash"></i></button>
                        </td>
                    </tr>
                `).join('');
                bodyHtml = `
                    <div class="p-4 rounded-2xl bg-slate-900/60 border border-white/10 space-y-3">
                        <div class="flex items-center justify-between">
                            <div>
                                <div class="text-xs font-bold text-amber-300 uppercase">Thư Viện Thiết Bị &amp; Giá Vốn / Hoàn Vốn (Chỉ SuperAdmin)</div>
                                <div class="text-[11px] text-slate-400">Chỉnh giá vốn, thời gian hoàn vốn (3-6T), giá thuê chốt tay hoặc upload ảnh sản phẩm. Đại lý chỉ thấy Tên thương mại, Ảnh, Thông số &amp; Giá thuê.</div>
                            </div>
                            <button type="button" onclick="HaasQuote.openDeviceEditor(0)" class="py-2 px-3.5 rounded-xl text-xs font-bold bg-emerald-600/30 hover:bg-emerald-600/45 text-emerald-200 border border-emerald-500/40"><i class="fas fa-plus mr-1"></i>Thêm Thiết Bị Mới</button>
                        </div>
                        <div class="overflow-x-auto rounded-xl border border-white/10">
                            <table class="w-full text-left border-collapse text-xs">
                                <thead><tr class="bg-slate-950/70 text-slate-400 text-[11px] uppercase border-b border-white/10">
                                    <th class="py-2.5 px-3">Thiết bị &amp; Model nội bộ</th>
                                    <th class="py-2.5 px-2">Nhóm</th>
                                    <th class="py-2.5 px-2 text-right">Giá vốn</th>
                                    <th class="py-2.5 px-2 text-center">Hoàn vốn / BH</th>
                                    <th class="py-2.5 px-2 text-right">Giá thuê/tháng</th>
                                    <th class="py-2.5 px-2 text-center">Sửa/Xóa</th>
                                </tr></thead>
                                <tbody class="divide-y divide-white/5">${catRows}</tbody>
                            </table>
                        </div>
                    </div>
                `;
            } else {
                const filteredQuotes = (this.quotes || []).filter(q => {
                    if (!isSA || this.filterResellerId === 'all') return true;
                    if (this.filterResellerId === '0') return Number(q.reseller_id || 0) === 0;
                    return String(q.reseller_id || 0) === String(this.filterResellerId);
                });
                const qRows = filteredQuotes.map(q => {
                    const ownerBadge = Number(q.reseller_id || 0) > 0
                        ? `<div class="font-bold text-teal-300">${esc(q.reseller_company || q.created_by_name || 'Đại lý')}</div><div class="text-[10px] font-mono text-slate-400">${esc(q.reseller_code || ('ĐL #' + q.reseller_id))}</div>`
                        : `<div class="font-bold text-sky-300">${esc(q.created_by_name || 'SuperAdmin')}</div><div class="text-[10px] text-slate-400">Trụ sở</div>`;
                    return `
                    <tr class="hover:bg-white/[0.03]">
                        <td class="py-2.5 px-3 font-mono font-bold text-sky-300">${esc(q.quote_code)}</td>
                        <td class="py-2.5 px-3"><div class="font-bold text-white">${esc(q.store_name || '—')}</div><div class="text-[11px] text-slate-400">${esc(q.customer_name || '')} ${q.customer_phone ? '· ' + esc(q.customer_phone) : ''}</div></td>
                        ${isSA ? `<td class="py-2.5 px-2 whitespace-nowrap">${ownerBadge}</td>` : ''}
                        <td class="py-2.5 px-2 uppercase font-bold text-slate-300">${esc(q.package_tier || 'custom')}</td>
                        ${isSA ? `<td class="py-2.5 px-2 text-right font-mono text-amber-300">${fmtVnd(q.total_cost_vnd)}</td>` : ''}
                        <td class="py-2.5 px-3 text-right font-mono font-bold text-emerald-300">${fmtVnd(q.total_rent_vnd)}/T</td>
                        <td class="py-2.5 px-2 text-slate-400 font-mono text-[11px]">${esc(q.created_at || '')}</td>
                        <td class="py-2.5 px-2 text-center whitespace-nowrap">
                            <button type="button" onclick="HaasQuote.openSavedQuote(${q.id})" class="px-2.5 py-1 rounded-lg bg-sky-500/20 text-sky-300 hover:bg-sky-500/35 text-[11px] font-bold mr-1">Mở / In</button>
                            ${isSA ? `<button type="button" onclick="HaasQuote.deleteQuote(${q.id})" class="px-2 py-1 rounded-lg bg-rose-500/20 text-rose-300 hover:bg-rose-500/35"><i class="fas fa-trash"></i></button>` : ''}
                        </td>
                    </tr>`;
                }).join('');
                const resellerOpts = (this.quoteResellers || []).map(r => `<option value="${r.id}" ${String(this.filterResellerId) === String(r.id) ? 'selected' : ''}>${esc(r.reseller_code || '')} — ${esc(r.company_name || '')}</option>`).join('');
                bodyHtml = `
                    <div class="p-4 rounded-2xl bg-slate-900/60 border border-white/10 space-y-3">
                        ${isSA ? `
                        <div class="flex flex-wrap items-center justify-between gap-2">
                            <div class="text-xs font-bold text-slate-300">Lọc theo Đại lý / Nguồn tạo:</div>
                            <select onchange="HaasQuote.filterResellerId=this.value;HaasQuote.render();" class="bg-slate-950 border border-white/15 rounded-xl px-3 py-1.5 text-xs text-white">
                                <option value="all" ${this.filterResellerId === 'all' ? 'selected' : ''}>Tất cả báo giá (${this.quotes.length})</option>
                                <option value="0" ${this.filterResellerId === '0' ? 'selected' : ''}>Chỉ SuperAdmin</option>
                                ${resellerOpts}
                            </select>
                        </div>` : ''}
                        <div class="overflow-x-auto rounded-xl border border-white/10">
                            <table class="w-full text-left border-collapse text-xs">
                                <thead><tr class="bg-slate-950/70 text-slate-400 text-[11px] uppercase border-b border-white/10">
                                    <th class="py-2.5 px-3">Mã Báo Giá</th>
                                    <th class="py-2.5 px-3">Quán &amp; Khách Hàng</th>
                                    ${isSA ? `<th class="py-2.5 px-2">Đại Lý / Nguồn</th>` : ''}
                                    <th class="py-2.5 px-2">Gói</th>
                                    ${isSA ? `<th class="py-2.5 px-2 text-right">Tổng Vốn</th>` : ''}
                                    <th class="py-2.5 px-3 text-right">Tổng Thuê / Tháng</th>
                                    <th class="py-2.5 px-2">Ngày Tạo</th>
                                    <th class="py-2.5 px-2 text-center">Thao Tác</th>
                                </tr></thead>
                                <tbody class="divide-y divide-white/5">${qRows || `<tr><td colspan="${isSA ? 8 : 6}" class="py-6 text-center text-slate-500">Chưa có báo giá nào được lưu.</td></tr>`}</tbody>
                            </table>
                        </div>
                    </div>
                `;
            }

            const modalHtml = isSA ? `
                <div id="haas-device-modal" class="hidden fixed inset-0 z-[999] bg-black/70 backdrop-blur-sm items-center justify-center p-4">
                    <form onsubmit="HaasQuote.saveDeviceEditor(event)" class="w-full max-w-2xl rounded-3xl bg-slate-900 border border-sky-500/30 p-5 space-y-3 text-xs text-slate-200 max-h-[90vh] overflow-y-auto">
                        <div class="flex justify-between items-center pb-2 border-b border-white/10">
                            <h3 class="text-sm font-extrabold text-sky-300">Cấu Hình Thiết Bị HaaS (Nội Bộ SuperAdmin)</h3>
                            <button type="button" onclick="HaasQuote.closeDeviceEditor()" class="text-slate-400 hover:text-white text-lg">&times;</button>
                        </div>
                        <input type="hidden" id="hd-id" value="0" />
                        <div class="grid grid-cols-1 sm:grid-cols-3 gap-2.5">
                            <div><label class="block text-[11px] text-slate-400 mb-1">Mã SKU nội bộ (Ẩn ĐL)</label><input id="hd-code" type="text" class="w-full p-2 rounded-xl bg-slate-950 border border-white/15 text-sky-300 font-mono" /></div>
                            <div><label class="block text-[11px] text-slate-400 mb-1">Nhóm thiết bị</label><select id="hd-cat" class="w-full p-2 rounded-xl bg-slate-950 border border-white/15">${Object.entries(CAT_LABELS).map(([k, v]) => `<option value="${k}">${v}</option>`).join('')}</select></div>
                            <div><label class="block text-[11px] text-slate-400 mb-1">Thương hiệu</label><input id="hd-brand" type="text" class="w-full p-2 rounded-xl bg-slate-950 border border-white/15" /></div>
                        </div>
                        <div><label class="block text-[11px] text-slate-400 mb-1">Tên thương mại (Hiển thị cho Đại lý &amp; Khách) (*)</label><input id="hd-pub-name" required type="text" class="w-full p-2 rounded-xl bg-slate-950 border border-white/15 font-bold text-white" /></div>
                        <div class="grid grid-cols-1 sm:grid-cols-2 gap-2.5">
                            <div><label class="block text-[11px] text-amber-300 mb-1">Model chi tiết (Ẩn với Đại lý)</label><input id="hd-model" type="text" class="w-full p-2 rounded-xl bg-slate-950 border border-amber-500/30 font-mono" /></div>
                            <div><label class="block text-[11px] text-amber-300 mb-1">Nguồn mua / Ghi chú nhập (Ẩn ĐL)</label><input id="hd-src" type="text" class="w-full p-2 rounded-xl bg-slate-950 border border-amber-500/30" /></div>
                        </div>
                        <div><label class="block text-[11px] text-slate-400 mb-1">Thông số thương mại (In trên báo giá)</label><input id="hd-specs" type="text" class="w-full p-2 rounded-xl bg-slate-950 border border-white/15" /></div>
                        <div class="flex items-end gap-2">
                            <div class="flex-1"><label class="block text-[11px] text-slate-400 mb-1">Ảnh sản phẩm (URL hoặc Upload)</label><input id="hd-img" type="text" class="w-full p-2 rounded-xl bg-slate-950 border border-white/15 font-mono" /></div>
                            <label class="py-2 px-3 rounded-xl bg-sky-500/20 hover:bg-sky-500/35 text-sky-200 border border-sky-400/30 font-bold cursor-pointer"><i class="fas fa-upload mr-1"></i>Tải Ảnh<input type="file" accept="image/*" class="hidden" onchange="HaasQuote.uploadDeviceImage(this)" /></label>
                        </div>
                        <div class="grid grid-cols-2 sm:grid-cols-4 gap-2.5 pt-2 border-t border-white/10">
                            <div><label class="block text-[11px] text-amber-300 mb-1">Giá vốn (VNĐ)</label><input id="hd-cost" type="number" min="0" step="50000" class="w-full p-2 rounded-xl bg-slate-950 border border-amber-500/30 font-mono text-amber-200" /></div>
                            <div><label class="block text-[11px] text-purple-300 mb-1">Hoàn vốn (Tháng)</label><input id="hd-payback" type="number" min="1" max="60" step="0.5" class="w-full p-2 rounded-xl bg-slate-950 border border-purple-500/30 font-mono text-purple-200" /></div>
                            <div><label class="block text-[11px] text-slate-400 mb-1">Dự phòng BH (%)</label><input id="hd-margin" type="number" min="0" max="100" class="w-full p-2 rounded-xl bg-slate-950 border border-white/15 font-mono" /></div>
                            <div><label class="block text-[11px] text-emerald-300 mb-1">Giá thuê cố định (0=Tự tính)</label><input id="hd-rent" type="number" min="0" step="10000" class="w-full p-2 rounded-xl bg-slate-950 border border-emerald-500/30 font-mono text-emerald-200" /></div>
                        </div>
                        <div class="flex items-center justify-between pt-2">
                            <label class="inline-flex items-center gap-2 cursor-pointer"><input id="hd-active" type="checkbox" checked class="w-4 h-4 accent-emerald-400" /><span>Hiển thị cho Báo giá</span></label>
                            <div class="flex items-center gap-2">
                                <input id="hd-sort" type="number" class="w-16 p-1.5 rounded-lg bg-slate-950 border border-white/15 text-center font-mono" title="Thứ tự" />
                                <button type="button" onclick="HaasQuote.closeDeviceEditor()" class="py-2 px-4 rounded-xl bg-slate-800 text-slate-300">Hủy</button>
                                <button type="submit" class="py-2 px-5 rounded-xl bg-emerald-600 hover:bg-emerald-500 text-white font-bold">Lưu Thiết Bị</button>
                            </div>
                        </div>
                    </form>
                </div>` : '';

            root.innerHTML = `
                <div class="space-y-4">
                    <div class="flex flex-wrap items-center justify-between gap-2">
                        <div class="flex flex-nowrap items-center gap-1.5 sm:gap-2 w-full sm:w-auto overflow-x-auto">
                            ${tabBtn('builder', 'fa-calculator', 'Lập Bảng Báo Giá Thuê Thiết Bị', 'Báo giá')}
                            ${tabBtn('banggia', 'fa-file-invoice-dollar', 'Bảng Giá 4 Gói (A5/A4/A3)', '4 Gói')}
                            ${isSA ? tabBtn('catalog', 'fa-boxes-stacked', `Danh Mục Thiết Bị & Giá Vốn (${this.devices.length})`, `Thiết bị (${this.devices.length})`) : ''}
                            ${tabBtn('history', 'fa-clock-rotate-left', `Lịch Sử Báo Giá (${this.quotes.length})`, `Lịch sử (${this.quotes.length})`)}
                        </div>
                        <div class="text-[11px] text-slate-400">${isSA ? 'ON/OFF theo Group • Chỉ tăng/thêm, không giảm dưới định mức Group' : 'Bật/tắt theo nhóm'}</div>
                    </div>
                    ${bodyHtml}
                </div>
                ${modalHtml}
            `;
        }
    };

    window.HaasQuote = HaasQuote;
})();
