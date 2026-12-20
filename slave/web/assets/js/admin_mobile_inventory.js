/**
 * CyberNexus Admin Mobile — Inventory & Smart Receipt Import
 * Native mobile-first UI (Dark & Flat Light Mode, min/max sizing, zero horizontal scroll)
 */
(function (global) {
    'use strict';

    const state = {
        materials: [],
        filter: 'all', // all | low
        query: '',
        images: [],
        invoiceImageUrl: '',
        reviewItems: [],
        suppliers: [],
        transactions: []
    };

    const esc = (s) => String(s ?? '').replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
    const normKey = (s) => String(s ?? '').normalize('NFD').replace(/[\u0300-\u036f]/g, '').replace(/đ/g, 'd').replace(/Đ/g, 'D').toLowerCase().replace(/\s+/g, ' ').trim();
    const fmt = (n) => Number(n || 0).toLocaleString('vi-VN');
    const fmtK = (n) => {
        const v = Number(n || 0);
        if (v >= 1e6) return (v / 1e6).toFixed(1).replace('.', ',') + 'tr';
        if (v >= 1000) return Math.round(v / 1000) + 'k';
        return fmt(v) + 'đ';
    };

    function authHeaders(extra) {
        const h = Object.assign({}, extra || {});
        try {
            const tok = localStorage.getItem('pos_token') || localStorage.getItem('cbnx_token');
            if (tok && !h.Authorization) h.Authorization = 'Bearer ' + tok;
        } catch (_) {}
        return h;
    }

    async function apiJson(url, opts) {
        const o = Object.assign({ credentials: 'same-origin', cache: 'no-store' }, opts || {});
        o.headers = authHeaders(o.headers);
        const r = await fetch(url, o);
        if (r.status === 401) {
            location.replace('/login');
            throw new Error('401');
        }
        return r.json();
    }

    function notify(msg) {
        if (typeof global.toast === 'function') global.toast(msg);
    }

    async function loadMaterials() {
        const wrap = document.getElementById('inv-mob-list');
        if (wrap && !state.materials.length) wrap.innerHTML = '<div class="empty">Đang tải kho...</div>';
        try {
            const d = await apiJson('/api/operations?action=get_materials&category=all');
            state.materials = Array.isArray(d.materials) ? d.materials : (Array.isArray(d.data) ? d.data : []);
            renderInventory();
        } catch (e) {
            if (e.message !== '401' && wrap) wrap.innerHTML = '<div class="empty">Không tải được dữ liệu kho</div>';
        }
    }

    function renderInventory() {
        const lowItems = state.materials.filter((m) => Number(m.quantity || 0) <= Number(m.min_quantity || 0));
        const totalVal = state.materials.reduce((s, m) => s + Math.max(0, Number(m.quantity || 0)) * Math.max(0, Number(m.cost_price || 0)), 0);

        const lowCntEl = document.getElementById('inv-k-low');
        const lowSubEl = document.getElementById('inv-k-low-sub');
        const valEl = document.getElementById('inv-k-val');
        const cntEl = document.getElementById('inv-k-cnt');
        if (lowCntEl) lowCntEl.textContent = String(lowItems.length);
        if (lowSubEl) lowSubEl.textContent = lowItems.length ? lowItems.slice(0, 2).map((x) => x.name).join(', ') : 'Đủ hàng';
        if (valEl) valEl.textContent = fmtK(totalVal);
        if (cntEl) cntEl.textContent = state.materials.length + ' mặt hàng';

        const kw = state.query.toLowerCase().trim();
        const rows = state.materials.filter((m) => {
            const isLow = Number(m.quantity || 0) <= Number(m.min_quantity || 0);
            if (state.filter === 'low' && !isLow) return false;
            return !kw || `${m.name || ''} ${m.code || ''} ${m.category || ''}`.toLowerCase().includes(kw);
        });

        const wrap = document.getElementById('inv-mob-list');
        if (!wrap) return;

        // Detect duplicate names in active materials
        const dupGroups = {};
        state.materials.forEach((m) => {
            const k = normKey(m.name);
            if (!k) return;
            if (!dupGroups[k]) dupGroups[k] = [];
            dupGroups[k].push(m.name);
        });
        const dupNames = Object.values(dupGroups).filter((g) => g.length > 1).map((g) => g[0]);
        const dupBanner = dupNames.length
            ? `<div class="inv-card low" style="background:var(--amber-soft);"><div class="inv-card-l"><div class="inv-name" style="color:var(--amber)">⚠️ Trùng tên: ${esc(dupNames.join(', '))}</div><div class="inv-meta">Nên gộp về 1 mã để tránh lệch tồn kho</div></div><button type="button" class="pill-btn" style="background:var(--accent-solid);color:#fff;border-color:var(--accent-solid);" onclick="CNXMobInv.mergeDuplicates()">Gộp ngay</button></div>`
            : '';

        if (!rows.length) {
            wrap.innerHTML = dupBanner + '<div class="empty">Không có nguyên liệu phù hợp</div>';
            return;
        }
        wrap.innerHTML = dupBanner + rows.map((m) => {
            const qty = Number(m.quantity || 0);
            const minQ = Number(m.min_quantity || 0);
            const isLow = qty <= minQ;
            const cost = Number(m.cost_price || 0);
            return `
                <div class="inv-card ${isLow ? 'low' : ''}">
                    <div class="inv-card-l">
                        <div class="inv-name">${isLow ? '⚠️ ' : ''}${esc(m.name)}</div>
                        <div class="inv-meta"><span>${esc(m.category || 'Nguyên liệu')}</span><span>·</span><span>${fmt(cost)}đ/${esc(m.unit || 'kg')}</span></div>
                    </div>
                    <div class="inv-card-r">
                        <span class="inv-pill ${isLow ? 'low' : ''}">${qty} ${esc(m.unit || '')}</span>
                        <button type="button" class="inv-plus" title="Nhập thêm" onclick="CNXMobInv.quickImport(${Number(m.id)})">+</button>
                    </div>
                </div>
            `;
        }).join('');
    }

    function open() {
        if (typeof global.openSub === 'function') {
            global.openSub('sub-inventory', 'Kho Vật Liệu', 'Quản lý tồn kho & Nhập hàng');
        }
        loadMaterials();
    }

    function setFilter(f, btn) {
        state.filter = f;
        document.querySelectorAll('#inv-chips .inv-chip').forEach((b) => b.classList.remove('active'));
        if (btn) btn.classList.add('active');
        renderInventory();
    }

    function onSearch(val) {
        state.query = val || '';
        renderInventory();
    }

    // ===== BOTTOM SHEET: NHẬP KHO & QUÉT HÓA ĐƠN =====
    function openImportSheet(mode, prefillMatId) {
        const bd = document.getElementById('inv-import-bd');
        if (!bd) return;
        bd.classList.add('open');
        if (prefillMatId) {
            const m = state.materials.find((x) => Number(x.id) === Number(prefillMatId));
            if (m) {
                state.reviewItems = [{
                    material_id: Number(m.id),
                    is_new: false,
                    raw_name: m.name,
                    quantity: 1,
                    unit: m.unit || 'kg',
                    unit_price: Number(m.cost_price || 0),
                    total_cost: Number(m.cost_price || 0)
                }];
            }
        } else if (!state.reviewItems.length && mode === 'review') {
            addManualRow();
        }
        switchImportMode(mode || 'scan');
    }

    function closeImportSheet() {
        const bd = document.getElementById('inv-import-bd');
        if (bd) bd.classList.remove('open');
    }

    function switchImportMode(mode) {
        const sBtn = document.getElementById('inv-seg-scan');
        const rBtn = document.getElementById('inv-seg-review');
        const sPane = document.getElementById('inv-pane-scan');
        const rPane = document.getElementById('inv-pane-review');
        if (sBtn) sBtn.classList.toggle('active', mode === 'scan');
        if (rBtn) rBtn.classList.toggle('active', mode === 'review');
        if (sPane) sPane.style.display = mode === 'scan' ? 'block' : 'none';
        if (rPane) rPane.style.display = mode === 'review' ? 'flex' : 'none';
        if (mode === 'review') renderReviewCards();
    }

    function quickImport(matId) {
        openImportSheet('review', matId);
    }

    function preprocessImage(dataUrl, maxDim = 1600) {
        return new Promise((resolve) => {
            const img = new Image();
            img.onload = () => {
                try {
                    const w = img.naturalWidth || img.width;
                    const h = img.naturalHeight || img.height;
                    const sc = Math.min(1, maxDim / Math.max(w, h));
                    const cv = document.createElement('canvas');
                    cv.width = Math.max(1, Math.round(w * sc));
                    cv.height = Math.max(1, Math.round(h * sc));
                    const ctx = cv.getContext('2d');
                    if (ctx) {
                        if ('filter' in ctx) ctx.filter = 'contrast(1.12) brightness(1.03)';
                        ctx.drawImage(img, 0, 0, cv.width, cv.height);
                        resolve(cv.toDataURL('image/jpeg', 0.88));
                        return;
                    }
                } catch (_) {}
                resolve(dataUrl);
            };
            img.onerror = () => resolve(dataUrl);
            img.src = dataUrl;
        });
    }

    function handleFiles(fileList) {
        const files = Array.from(fileList || []);
        if (!files.length) return;
        state.images = [];
        let done = 0;
        files.slice(0, 5).forEach((f) => {
            const rd = new FileReader();
            rd.onload = () => {
                state.images.push({ name: f.name, base64: rd.result });
                done++;
                if (done === Math.min(files.length, 5)) renderImagePreview();
            };
            rd.readAsDataURL(f);
        });
    }

    function renderImagePreview() {
        const pv = document.getElementById('inv-scan-preview');
        const goBtn = document.getElementById('inv-scan-go');
        if (!pv) return;
        if (!state.images.length) {
            pv.innerHTML = '';
            if (goBtn) goBtn.disabled = true;
            return;
        }
        pv.innerHTML = state.images.map((im) => `<img src="${esc(im.base64)}" alt="" style="width:58px;height:58px;object-fit:cover;border-radius:10px;border:1px solid var(--border);" />`).join('');
        if (goBtn) goBtn.disabled = false;
    }

    async function runScan() {
        if (!state.images.length) {
            notify('Chọn hoặc chụp ít nhất 1 ảnh hóa đơn');
            return;
        }
        const goBtn = document.getElementById('inv-scan-go');
        const stEl = document.getElementById('inv-scan-status');
        if (goBtn) goBtn.disabled = true;
        if (stEl) stEl.textContent = 'Đang đọc hóa đơn...';

        let allItems = [];
        let sup = '';
        let invNo = '';
        let lastErr = '';
        try {
            for (let i = 0; i < state.images.length; i++) {
                if (stEl && state.images.length > 1) stEl.textContent = `Đang đọc ảnh ${i + 1}/${state.images.length}...`;
                const b64 = await preprocessImage(state.images[i].base64, 1600);
                const d = await apiJson('/api/operations?action=ai_parse_invoice', {
                    method: 'POST',
                    headers: { 'Content-Type': 'application/json' },
                    body: JSON.stringify({ image_base64: b64 })
                });
                if (d && d.success) {
                    if (Array.isArray(d.items)) allItems = allItems.concat(d.items);
                    if (!sup && d.supplier) sup = d.supplier;
                    if (!invNo && d.invoice_no) invNo = d.invoice_no;
                    if (!state.invoiceImageUrl && d.invoice_image_url) state.invoiceImageUrl = d.invoice_image_url;
                } else {
                    lastErr = (d && d.message) || 'Không thể đọc hóa đơn';
                }
            }
            if (!allItems.length) {
                notify(lastErr || 'Không đọc được mặt hàng nào');
                if (stEl) stEl.textContent = lastErr || 'Vui lòng thử ảnh rõ nét hơn hoặc nhập tay';
                return;
            }
            state.reviewItems = allItems.map((it) => ({
                material_id: it.material_id || 0,
                is_new: Boolean(it.is_new),
                raw_name: it.raw_name || '',
                quantity: Number(it.quantity || 1),
                unit: it.unit || 'kg',
                unit_price: Number(it.unit_price || 0),
                total_cost: Number(it.total_cost || 0)
            }));
            const supEl = document.getElementById('inv-rev-sup');
            const noEl = document.getElementById('inv-rev-no');
            if (supEl && sup) supEl.value = sup;
            if (noEl && invNo) noEl.value = invNo;
            if (stEl) stEl.textContent = '';
            switchImportMode('review');
        } catch (e) {
            if (e.message !== '401') {
                notify('Lỗi kết nối khi đọc hóa đơn');
                if (stEl) stEl.textContent = 'Lỗi kết nối máy chủ';
            }
        } finally {
            if (goBtn) goBtn.disabled = false;
        }
    }

    function addManualRow() {
        const first = state.materials[0];
        state.reviewItems.push({
            material_id: first ? Number(first.id) : 0,
            is_new: !first,
            raw_name: first ? first.name : '',
            quantity: 1,
            unit: first ? (first.unit || 'kg') : 'kg',
            unit_price: first ? Number(first.cost_price || 0) : 0,
            total_cost: first ? Number(first.cost_price || 0) : 0
        });
        renderReviewCards();
        state.reviewItems.forEach((_, i) => updateDupHintUI(i));
    }

    function removeReviewRow(idx) {
        state.reviewItems.splice(idx, 1);
        renderReviewCards();
        state.reviewItems.forEach((_, i) => updateDupHintUI(i));
    }

    function onItemMatChange(idx, val) {
        const it = state.reviewItems[idx];
        if (!it) return;
        if (val === '__NEW__') {
            it.is_new = true;
            it.material_id = 0;
        } else {
            const mat = state.materials.find((m) => Number(m.id) === Number(val));
            it.is_new = false;
            it.material_id = Number(val);
            if (mat) {
                it.raw_name = mat.name;
                it.unit = mat.unit || it.unit;
                if (!it.total_cost && mat.cost_price) {
                    it.unit_price = Number(mat.cost_price);
                    it.total_cost = Math.round(it.quantity * it.unit_price);
                }
            }
        }
        renderReviewCards();
        state.reviewItems.forEach((_, i) => updateDupHintUI(i));
    }

    function onItemFieldChange(idx, field, val) {
        const it = state.reviewItems[idx];
        if (!it) return;
        if (field === 'raw_name') {
            it.raw_name = val;
            updateDupHintUI(idx);
        } else if (field === 'unit') it.unit = val;
        else if (field === 'quantity') {
            it.quantity = Math.max(0, Number(val || 0));
            if (it.quantity > 0 && it.total_cost > 0) it.unit_price = Math.round(it.total_cost / it.quantity);
        } else if (field === 'total_cost') {
            it.total_cost = Math.max(0, Number(val || 0));
            it.unit_price = it.quantity > 0 ? Math.round(it.total_cost / it.quantity) : 0;
        }
        updateReviewTotalUI();
    }

    function updateReviewTotalUI() {
        const total = state.reviewItems.reduce((s, it) => s + Math.max(0, Number(it.total_cost || 0)), 0);
        const totEl = document.getElementById('inv-rev-total');
        const paidEl = document.getElementById('inv-rev-paid');
        const cntEl = document.getElementById('inv-seg-cnt');
        if (totEl) totEl.textContent = fmt(Math.round(total)) + ' đ';
        if (paidEl && !paidEl.dataset.touched) paidEl.value = String(Math.round(total));
        if (cntEl) cntEl.textContent = String(state.reviewItems.length);
    }

    function findSimilarMaterial(rawName) {
        const k = normKey(rawName);
        if (!k || k.length < 2) return null;
        return state.materials.find((m) => {
            const mk = normKey(m.name);
            return mk === k || mk.includes(k) || k.includes(mk);
        }) || null;
    }

    function updateDupHintUI(idx) {
        const hintEl = document.getElementById('inv-dup-hint-' + idx);
        const it = state.reviewItems[idx];
        if (!hintEl || !it || !it.is_new) {
            if (hintEl) hintEl.innerHTML = '';
            return;
        }
        const sim = findSimilarMaterial(it.raw_name);
        if (!sim) {
            hintEl.innerHTML = '';
            return;
        }
        hintEl.innerHTML = `<div style="display:flex;align-items:center;justify-content:space-between;gap:6px;padding:6px 8px;border-radius:9px;background:var(--amber-soft);font-size:11px;color:var(--amber);"><span>💡 Đã có <b>${esc(sim.name)}</b> (tồn ${sim.quantity} ${esc(sim.unit || '')})</span><button type="button" class="pill-btn" style="padding:3px 9px;font-size:11px;" onclick="CNXMobInv.onItemMatChange(${idx}, '${sim.id}')">Dùng mục này</button></div>`;
    }

    async function mergeDuplicates() {
        try {
            const d = await apiJson('/api/operations?action=merge_duplicate_materials', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: '{}' });
            if (d && d.success) {
                notify(d.message || '✓ Đã gộp nguyên liệu trùng');
                loadMaterials();
            } else {
                notify((d && d.message) || 'Không thể gộp nguyên liệu');
            }
        } catch (e) {
            if (e.message !== '401') notify('Lỗi kết nối');
        }
    }

    function renderReviewCards() {
        const wrap = document.getElementById('inv-rev-cards');
        if (!wrap) return;
        if (!state.reviewItems.length) {
            wrap.innerHTML = '<div class="empty">Chưa có dòng nào · Bấm <b>+ Thêm dòng</b></div>';
            updateReviewTotalUI();
            return;
        }
        wrap.innerHTML = state.reviewItems.map((it, idx) => {
            const opts = `<option value="__NEW__" ${it.is_new ? 'selected' : ''}>✨ Tạo mới: ${esc(it.raw_name || 'Mặt hàng mới')}</option>` +
                state.materials.map((m) => `<option value="${m.id}" ${(!it.is_new && Number(it.material_id) === Number(m.id)) ? 'selected' : ''}>${esc(m.name)} (${esc(m.unit || '')})</option>`).join('');
            return `
                <div class="inv-ex-card">
                    <div class="inv-ex-top">
                        <select class="inv-ex-inp" style="flex:1;font-weight:750;" onchange="CNXMobInv.onItemMatChange(${idx}, this.value)">${opts}</select>
                        <span class="inv-badge ${it.is_new ? 'new' : 'ok'}">${it.is_new ? '✨ Mới' : '✓ Khớp'}</span>
                        <button type="button" class="inv-del-btn" onclick="CNXMobInv.removeReviewRow(${idx})">✕</button>
                    </div>
                    ${it.is_new ? `<input class="inv-ex-inp" value="${esc(it.raw_name)}" placeholder="Tên nguyên liệu mới" oninput="CNXMobInv.onItemFieldChange(${idx}, 'raw_name', this.value)" /><div id="inv-dup-hint-${idx}"></div>` : ''}
                    <div class="inv-ex-grid">
                        <div><div class="inv-ex-lbl">SL</div><input class="inv-ex-inp" type="number" step="any" min="0" value="${it.quantity}" oninput="CNXMobInv.onItemFieldChange(${idx}, 'quantity', this.value)" /></div>
                        <div><div class="inv-ex-lbl">Đơn vị</div><input class="inv-ex-inp" value="${esc(it.unit)}" oninput="CNXMobInv.onItemFieldChange(${idx}, 'unit', this.value)" /></div>
                        <div><div class="inv-ex-lbl">Thành tiền</div><input class="inv-ex-inp" type="number" step="any" min="0" value="${Math.round(it.total_cost || 0)}" oninput="CNXMobInv.onItemFieldChange(${idx}, 'total_cost', this.value)" /></div>
                    </div>
                </div>
            `;
        }).join('');
        updateReviewTotalUI();
    }

    async function commitImport() {
        const items = state.reviewItems
            .filter((it) => Number(it.quantity || 0) > 0 && (it.raw_name || !it.is_new))
            .map((it) => {
                const qty = Number(it.quantity);
                const tot = Number(it.total_cost || 0);
                const unitPrice = (qty > 0 && tot > 0) ? (tot / qty) : Number(it.unit_price || 0);
                if (it.is_new) {
                    return { material_id: null, is_new: true, name: it.raw_name || 'Nguyên liệu mới', category: 'Nguyên liệu', unit: it.unit || 'kg', quantity: qty, unit_price: unitPrice };
                }
                const mat = state.materials.find((m) => Number(m.id) === Number(it.material_id));
                return { material_id: Number(it.material_id), is_new: false, name: mat ? mat.name : it.raw_name, code: mat ? mat.code : '', unit: it.unit || 'kg', quantity: qty, unit_price: unitPrice };
            });

        if (!items.length) {
            notify('Chưa có mặt hàng hợp lệ (SL > 0)');
            return;
        }
        const btn = document.getElementById('inv-rev-submit');
        if (btn) btn.disabled = true;
        try {
            const sup = (document.getElementById('inv-rev-sup') || {}).value || '';
            const invNo = (document.getElementById('inv-rev-no') || {}).value || '';
            const paid = Number((document.getElementById('inv-rev-paid') || {}).value || 0);
            const pm = (document.getElementById('inv-rev-pm') || {}).value || 'cash';
            const d = await apiJson('/api/operations?action=batch_import_materials', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({
                    supplier: sup.trim(),
                    invoice_no: invNo.trim(),
                    invoice_image: state.invoiceImageUrl || '',
                    note: 'Nhập kho Mobile',
                    paid_amount: paid,
                    payment_method: pm,
                    items
                })
            });
            if (d && d.success) {
                notify(d.message || '✅ Đã nhập kho thành công');
                state.reviewItems = [];
                state.images = [];
                state.invoiceImageUrl = '';
                renderImagePreview();
                closeImportSheet();
                loadMaterials();
            } else {
                notify((d && d.message) || 'Không thể nhập kho');
            }
        } catch (e) {
            if (e.message !== '401') notify('Lỗi kết nối khi nhập kho');
        } finally {
            if (btn) btn.disabled = false;
        }
    }

    // ===== SUB SHEETS: XUẤT HỦY / KIỂM KÊ / CÔNG NỢ / LỊCH SỬ =====
    function openToolSheet(kind) {
        const bd = document.getElementById('inv-tool-bd');
        const title = document.getElementById('inv-tool-title');
        const body = document.getElementById('inv-tool-body');
        if (!bd || !body) return;
        bd.classList.add('open');

        if (kind === 'waste' || kind === 'export') {
            if (title) title.textContent = kind === 'waste' ? '🗑 Xuất Hủy / Hao Hụt' : '📋 Kiểm Kê / Xuất Dùng';
            const opts = state.materials.map((m) => `<option value="${m.id}">${esc(m.name)} (Tồn: ${m.quantity} ${esc(m.unit || '')})</option>`).join('');
            body.innerHTML = `
                <div class="inv-ex-card">
                    <div><div class="inv-ex-lbl">Nguyên liệu</div><select id="inv-tx-mat" class="inv-ex-inp">${opts}</select></div>
                    <div class="inv-ex-grid" style="grid-template-columns:1fr 1.4fr;">
                        <div><div class="inv-ex-lbl">Số lượng</div><input id="inv-tx-qty" class="inv-ex-inp" type="number" step="any" min="0.01" value="1" /></div>
                        <div><div class="inv-ex-lbl">Lý do</div><input id="inv-tx-note" class="inv-ex-inp" value="${kind === 'waste' ? 'Hỏng / hết hạn' : 'Xuất kiểm kê'}" /></div>
                    </div>
                </div>
                <button type="button" class="inv-submit-btn" onclick="CNXMobInv.submitTx('${kind}')">✓ Xác nhận</button>
            `;
        } else if (kind === 'debt') {
            if (title) title.textContent = '🤝 Công Nợ Nhà Cung Cấp';
            body.innerHTML = '<div class="empty">Đang tải công nợ...</div>';
            apiJson('/api/operations?action=get_supplier_finance').then((d) => {
                const sups = Array.isArray(d.suppliers) ? d.suppliers : (Array.isArray(d.data) ? d.data : []);
                if (!sups.length) {
                    body.innerHTML = '<div class="empty">Chưa có nhà cung cấp nào</div>';
                    return;
                }
                body.innerHTML = sups.map((s) => {
                    const debt = Number(s.total_debt || s.debt_amount || 0);
                    return `
                        <div class="inv-card">
                            <div class="inv-card-l">
                                <div class="inv-name">${esc(s.name || 'Nhà cung cấp')}</div>
                                <div class="inv-meta">${esc(s.phone || '—')}</div>
                            </div>
                            <span class="inv-pill ${debt > 0 ? 'low' : ''}">${fmt(debt)}đ</span>
                        </div>
                    `;
                }).join('');
            }).catch(() => { body.innerHTML = '<div class="empty">Không tải được công nợ</div>'; });
        } else if (kind === 'history') {
            if (title) title.textContent = '🧾 Lịch Sử Kho Hôm Nay';
            body.innerHTML = '<div class="empty">Đang tải lịch sử...</div>';
            apiJson('/api/operations?action=get_transactions&period=today&type=all').then((d) => {
                const txs = Array.isArray(d.transactions) ? d.transactions : (Array.isArray(d.data) ? d.data : []);
                if (!txs.length) {
                    body.innerHTML = '<div class="empty">Chưa có giao dịch kho hôm nay</div>';
                    return;
                }
                body.innerHTML = txs.slice(0, 30).map((t) => {
                    const isIn = t.type === 'import';
                    return `
                        <div class="inv-card">
                            <div class="inv-card-l">
                                <div class="inv-name">${esc(t.material_name || 'Nguyên liệu')}</div>
                                <div class="inv-meta">${esc(String(t.created_at || '').slice(11, 16))} · ${esc(t.note || t.type || '')}</div>
                            </div>
                            <span class="inv-pill ${isIn ? '' : 'low'}">${isIn ? '+' : '-'}${t.quantity} ${esc(t.unit || '')}</span>
                        </div>
                    `;
                }).join('');
            }).catch(() => { body.innerHTML = '<div class="empty">Không tải được lịch sử</div>'; });
        }
    }

    function closeToolSheet() {
        const bd = document.getElementById('inv-tool-bd');
        if (bd) bd.classList.remove('open');
    }

    async function submitTx(type) {
        const matId = Number((document.getElementById('inv-tx-mat') || {}).value || 0);
        const qty = Number((document.getElementById('inv-tx-qty') || {}).value || 0);
        const note = ((document.getElementById('inv-tx-note') || {}).value || '').trim();
        if (matId <= 0 || qty <= 0) {
            notify('Chọn nguyên liệu và số lượng > 0');
            return;
        }
        try {
            const d = await apiJson('/api/operations?action=create_material_transaction', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ material_id: matId, type, quantity: qty, note })
            });
            if (d && d.success) {
                notify(d.message || '✓ Đã cập nhật kho');
                closeToolSheet();
                loadMaterials();
            } else {
                notify((d && d.message) || 'Không thể cập nhật');
            }
        } catch (e) {
            if (e.message !== '401') notify('Lỗi kết nối');
        }
    }

    global.CNXMobInv = {
        open,
        loadMaterials,
        setFilter,
        onSearch,
        openImportSheet,
        closeImportSheet,
        switchImportMode,
        quickImport,
        handleFiles,
        runScan,
        addManualRow,
        removeReviewRow,
        onItemMatChange,
        onItemFieldChange,
        commitImport,
        openToolSheet,
        closeToolSheet,
        submitTx,
        mergeDuplicates
    };
})(window);
