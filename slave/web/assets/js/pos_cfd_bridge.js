/**
 * CyberNexus POS -> Customer Facing Display Bridge (POS-CFD-01)
 * Pushes live cart, VietQR payment, and checkout-complete states to:
 *  1) BroadcastChannel('cybernexus_pos_cfd') + localStorage (0ms same-PC Dual-Screen)
 *  2) POST /api/pos/cfd_state (debounced 120ms RAM buffer for Wireless LAN iPad/Tablet)
 */
(function (window) {
    'use strict';

    const CHANNEL_NAME = 'cybernexus_pos_cfd';
    const STORAGE_KEY = 'cnx_pos_cfd_state';

    const PosCFDBridge = {
        bc: ('BroadcastChannel' in window) ? new BroadcastChannel(CHANNEL_NAME) : null,
        lanTimer: null,
        lastJson: '',
        lastNonZeroTotal: 0,
        wasInPayment: false,
        paidLockUntil: 0,
        paidLockTableId: null,
        winRef: null,

        parseMoney(txt) {
            const digits = String(txt || '').replace(/[^\d]/g, '');
            return digits ? parseInt(digits, 10) : 0;
        },

        openDisplay() {
            const url = `${window.location.origin}/customer_display.html`;
            this.winRef = window.open(url, 'CyberNexusCFD', 'width=1150,height=720,menubar=no,toolbar=no,location=no,status=no');
            setTimeout(() => this.syncNow(true), 500);
            if (window.POSJukebox && typeof window.POSJukebox.showToast === 'function') {
                window.POSJukebox.showToast(`🖥️ Đã mở Màn Hình Phụ! Kéo sang màn hình 2 (F11) hoặc mở trên iPad/Tablet: ${url}`, 'info');
            }
        },

        collectCartItems() {
            // 1. Prefer live in-memory POS order/cart items if available
            const p = window.POS;
            const rawList = (p && Array.isArray(p.currentOrderItems) && p.currentOrderItems.length)
                ? p.currentOrderItems
                : ((p && Array.isArray(p.cart) && p.cart.length) ? p.cart : null);
            if (rawList) {
                return rawList.map(it => {
                    const topExtra = Array.isArray(it.toppings)
                        ? it.toppings.reduce((s, t) => s + (Number(t.price) || 0), 0)
                        : 0;
                    const qty = Number(it.quantity || it.qty || 1);
                    const unitP = (Number(it.unit_price || it.price || 0)) + topExtra;
                    const topText = Array.isArray(it.toppings) && it.toppings.length
                        ? it.toppings.map(t => '+' + (t.name || '')).join(', ')
                        : '';
                    const noteText = [topText, it.note || it.toppings_text || ''].filter(Boolean).join(' • ');
                    return {
                        name: it.product_name || it.name || 'Món',
                        qty: qty,
                        price: unitP,
                        line_total: Number(it.total_price || it.line_total || (unitP * qty)),
                        note: noteText
                    };
                });
            }
            // 2. Fallback: extract cleanly from rendered #cart-items-container (skip status banners)
            const box = document.getElementById('cart-items-container');
            if (!box) return [];
            const rows = [];
            for (const child of Array.from(box.children)) {
                const txt = (child.innerText || '').trim();
                if (!txt || /chưa có món|giỏ hàng trống|empty|đã thanh toán|cần thu thêm|cần hoàn lại|bếp yêu cầu hủy|đơn qr chờ/i.test(txt)) continue;
                const lines = txt.split('\n').map(s => s.trim()).filter(Boolean);
                if (!lines.length) continue;
                const name = lines[0].replace(/^\d+x\s*/i, '');
                const qtyInput = child.querySelector('input[type="number"]');
                const qty = qtyInput ? (parseInt(qtyInput.value, 10) || 1) : 1;
                const priceLine = lines.find(l => /\d[\d.,]*\s*(đ|vnđ|₫)?$/i.test(l) && l !== lines[0]) || '';
                const lineTotal = this.parseMoney(priceLine);
                rows.push({ name, qty, price: qty ? Math.round(lineTotal / qty) : lineTotal, line_total: lineTotal, note: '' });
            }
            return rows;
        },

        buildPayload() {
            const qrModal = document.getElementById('pos-vietqr-modal');
            const qrOpen = qrModal && (
                qrModal.classList.contains('active') ||
                qrModal.classList.contains('show') ||
                (window.getComputedStyle(qrModal).display !== 'none' && window.getComputedStyle(qrModal).visibility !== 'hidden' && window.getComputedStyle(qrModal).opacity !== '0')
            );

            if (qrOpen) {
                const img = document.getElementById('pos-vietqr-image');
                const qrUrl = img ? img.getAttribute('src') || '' : '';
                if (qrUrl) {
                    const amt = this.parseMoney(document.getElementById('pos-vietqr-amount')?.textContent);
                    if (amt > 0) this.lastNonZeroTotal = amt;
                    this.wasInPayment = true;
                    return {
                        mode: 'payment',
                        table_name: document.getElementById('pos-vietqr-table')?.textContent?.trim() || document.getElementById('current-table-label')?.textContent?.trim() || '',
                        total: amt,
                        qr_url: qrUrl,
                        bank_name: document.getElementById('pos-vietqr-bank')?.textContent?.trim() || '',
                        account_no: document.getElementById('pos-vietqr-account')?.textContent?.trim() || '',
                        account_name: document.getElementById('pos-vietqr-account-name')?.textContent?.trim() || '',
                        transfer_note: document.getElementById('pos-vietqr-note')?.textContent?.trim() || document.getElementById('pos-vietqr-code')?.textContent?.trim() || '',
                        payos_status: (window.POS && window.POS._payosUiStatus) || '',
                        payos_countdown: (window.POS && window.POS._payosUiCountdown) || ''
                    };
                }
            }

            const items = this.collectCartItems();
            const subtotal = this.parseMoney(document.getElementById('cart-subtotal')?.textContent);
            const discount = this.parseMoney(document.getElementById('cart-discount')?.textContent);
            const total = this.parseMoney(document.getElementById('cart-total')?.textContent);
            const tableName = document.getElementById('current-table-label')?.textContent?.trim() || 'Đơn Tại Quầy';

            if (items.length > 0 || total > 0) {
                this.lastNonZeroTotal = total;
                this.wasInPayment = false;
                const p = window.POS;
                const tbl = p && p.currentTable ? p.currentTable : null;
                const settleSt = (tbl && tbl.settlement_status) || 'settled';
                const paidAmt = (tbl && Number(tbl.paid_amount || 0)) || 0;
                const cartBoxTxt = (document.getElementById('cart-items-container')?.innerText || '');
                const domPaid = /đã thanh toán|đã\s*tt\b/i.test(cartBoxTxt);
                const isPaid = !!((domPaid || (p && (p.activeOrderPaymentStatus === 'paid' || (tbl && (tbl.payment_status === 'paid' || Boolean(tbl.paid_at)))))) && settleSt !== 'extra_due');
                return {
                    mode: 'ordering',
                    table_name: tableName,
                    items,
                    subtotal,
                    discount,
                    total,
                    is_paid: isPaid,
                    paid_amount: paidAmt,
                    settlement_status: settleSt
                };
            }

            if (this.wasInPayment && this.lastNonZeroTotal > 0) {
                const paidAmt = this.lastNonZeroTotal;
                this.wasInPayment = false;
                this.lastNonZeroTotal = 0;
                return { mode: 'paid', total: paidAmt, items: [] };
            }

            return { mode: 'idle', items: [] };
        },

        pushState(payload, force = false, immediateLan = false) {
            const serialized = JSON.stringify(payload);
            if (!force && serialized === this.lastJson) return;
            this.lastJson = serialized;

            // Channel 1: 0ms Same-PC Dual-Screen
            try {
                if (this.bc) this.bc.postMessage(payload);
                localStorage.setItem(STORAGE_KEY, serialized);
            } catch (_) {}

            // Channel 2: Wireless LAN Tablet RAM Buffer
            if (this.lanTimer) { clearTimeout(this.lanTimer); this.lanTimer = null; }
            const sendLan = () => {
                fetch('/api/pos/cfd_state', {
                    method: 'POST',
                    headers: { 'Content-Type': 'application/json' },
                    body: serialized
                }).catch(() => {});
            };
            if (immediateLan) {
                sendLan();
            } else {
                this.lanTimer = setTimeout(sendLan, 120);
            }
        },

        notifyPaid(totalAmount, bankRef = '') {
            this.wasInPayment = false;
            this.lastNonZeroTotal = 0;
            const curTblId = (window.POS && window.POS.currentTable) ? window.POS.currentTable.id : null;
            this.paidLockTableId = curTblId;
            this.paidLockUntil = Date.now() + 4500;
            this.pushState({
                mode: 'paid',
                total: Number(totalAmount) || 0,
                bank_ref: bankRef || '',
                paid_ts: Date.now(),
                items: []
            }, true, true);
            if (this._paidReleaseTimer) clearTimeout(this._paidReleaseTimer);
            this._paidReleaseTimer = setTimeout(() => {
                this.paidLockUntil = 0;
                this.syncNow(true);
            }, 4600);
        },

        syncNow(force = false) {
            if (Date.now() < this.paidLockUntil) {
                const curTblId = (window.POS && window.POS.currentTable) ? window.POS.currentTable.id : null;
                const switchedTable = curTblId && this.paidLockTableId && curTblId !== this.paidLockTableId;
                if (!switchedTable) return;
                this.paidLockUntil = 0;
            }
            this.pushState(this.buildPayload(), force);
        },

        init() {
            const targets = [
                document.getElementById('cart-items-container'),
                document.getElementById('cart-total'),
                document.getElementById('cart-subtotal'),
                document.getElementById('cart-discount'),
                document.getElementById('current-table-label'),
                document.getElementById('pos-vietqr-modal')
            ].filter(Boolean);

            const obs = new MutationObserver(() => this.syncNow(false));
            targets.forEach(t => obs.observe(t, { childList: true, subtree: true, characterData: true, attributes: true, attributeFilter: ['class', 'style', 'src'] }));

            setTimeout(() => this.syncNow(true), 800);
        }
    };

    window.PosCFDBridge = PosCFDBridge;
    document.addEventListener('DOMContentLoaded', () => PosCFDBridge.init());
})(window);
