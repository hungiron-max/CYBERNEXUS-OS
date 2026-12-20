/**
 * CyberNexus POS Customer Facing Display (POS-CFD-01)
 * 100% ES5 + XMLHttpRequest — Compatible with legacy iPad 2/3/4 (iOS 9/10 Safari),
 * old Android tablets, AND modern Chrome/Edge/Safari browsers.
 * Dual-Channel Sync:
 *  1) Same-PC Dual-Screen (HDMI/USB-C): 0ms BroadcastChannel('cybernexus_pos_cfd') + localStorage
 *  2) Wireless iPad/Android Tablet over WiFi LAN: lightweight polling GET /api/pos/cfd_state?since=<rev>
 */
(function (window) {
    'use strict';

    var CHANNEL_NAME = 'cybernexus_pos_cfd';
    var STORAGE_KEY = 'cnx_pos_cfd_state';

    function xhrGetJson(url, cb) {
        try {
            var xhr = new XMLHttpRequest();
            var sep = url.indexOf('?') >= 0 ? '&' : '?';
            xhr.open('GET', url + sep + '_t=' + (new Date().getTime()), true);
            xhr.timeout = 5000;
            xhr.onreadystatechange = function () {
                if (xhr.readyState !== 4) return;
                if (xhr.status >= 200 && xhr.status < 300) {
                    try {
                        var data = JSON.parse(xhr.responseText);
                        cb(null, data);
                    } catch (e) {
                        cb(e, null);
                    }
                } else {
                    cb(new Error('HTTP ' + xhr.status), null);
                }
            };
            xhr.onerror = function () { cb(new Error('Network error'), null); };
            xhr.ontimeout = function () { cb(new Error('Timeout'), null); };
            xhr.send();
        } catch (e) {
            cb(e, null);
        }
    }

    var PosCFD = {
        rev: 0,
        slides: [],
        slideIdx: 0,
        slideTimer: null,
        slidesHash: '',
        defaultWelcomeTitle: 'Chào Mừng Quý Khách!',
        defaultWelcomeSub: 'Đơn hàng và mã thanh toán VietQR của quý khách sẽ hiển thị trực tiếp tại đây.',
        paidTimer: null,
        viaBroadcast: false,
        pollingInFlight: false,
        audioCtx: null,
        audioUnlocked: false,
        voiceEl: null,
        voiceBuffers: {},
        voiceSeqId: 0,
        lastPaidKey: '',
        lastOrderWasPaid: false,

        getAudioCtx: function () {
            try {
                var Ctx = window.AudioContext || window.webkitAudioContext;
                if (!Ctx) return null;
                if (!this.audioCtx) this.audioCtx = new Ctx();
                if (this.audioCtx.state === 'suspended' && typeof this.audioCtx.resume === 'function') {
                    this.audioCtx.resume();
                }
                return this.audioCtx;
            } catch (e) {
                return null;
            }
        },

        loadVoiceBuffer: function (tok, cb) {
            var self = this;
            if (self.voiceBuffers[tok]) { cb(self.voiceBuffers[tok]); return; }
            var ctx = self.getAudioCtx();
            if (!ctx) { cb(null); return; }
            try {
                var xhr = new XMLHttpRequest();
                xhr.open('GET', 'assets/audio/vi/' + tok + '.mp3?v=3', true);
                xhr.responseType = 'arraybuffer';
                xhr.onload = function () {
                    if (xhr.status >= 200 && xhr.status < 300 && xhr.response) {
                        ctx.decodeAudioData(xhr.response, function (buf) {
                            self.voiceBuffers[tok] = buf;
                            cb(buf);
                        }, function () { cb(null); });
                    } else {
                        cb(null);
                    }
                };
                xhr.onerror = function () { cb(null); };
                xhr.send();
            } catch (e) { cb(null); }
        },

        preloadVoiceClips: function () {
            var keys = ['da_nhan', 'dong', 'nghin', 'trieu', 'tram', 'muoi', 'muoi_10', 'linh', 'mot_1', 'tu', 'lam', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'bat_loa', 'thanh_cong'];
            for (var i = 0; i < keys.length; i++) {
                this.loadVoiceBuffer(keys[i], function () {});
            }
        },

        amountToViTokens: function (n) {
            var num = Math.round(Number(n) || 0);
            if (num <= 0) return ['thanh_cong'];
            function readThree(val, full) {
                var h = Math.floor(val / 100);
                var t = Math.floor((val % 100) / 10);
                var u = val % 10;
                var out = [];
                if (h > 0 || full) {
                    out.push(String(h), 'tram');
                    if (t === 0 && u > 0) out.push('linh');
                }
                if (t > 1) {
                    out.push(String(t), 'muoi');
                    if (u === 1) out.push('mot_1');
                    else if (u === 4) out.push('tu');
                    else if (u === 5) out.push('lam');
                    else if (u > 0) out.push(String(u));
                } else if (t === 1) {
                    out.push('muoi_10');
                    if (u === 5) out.push('lam');
                    else if (u > 0) out.push(String(u));
                } else if (u > 0) {
                    out.push(String(u));
                }
                return out;
            }
            var units = ['', 'nghin', 'trieu', 'ty'];
            var groups = [];
            var rem = num;
            while (rem > 0) {
                groups.push(rem % 1000);
                rem = Math.floor(rem / 1000);
            }
            var tokens = ['da_nhan'];
            var hasBody = false;
            for (var i = groups.length - 1; i >= 0; i--) {
                var g = groups[i];
                if (g === 0) continue;
                var w = readThree(g, hasBody);
                for (var j = 0; j < w.length; j++) tokens.push(w[j]);
                if (units[i]) tokens.push(units[i]);
                hasBody = true;
            }
            tokens.push('dong');
            return tokens;
        },

        playVoiceQueue: function (tokens) {
            try {
                if (!tokens || !tokens.length) return;
                var self = this;
                var seq = ++this.voiceSeqId;
                var ctx = this.getAudioCtx();
                if (ctx) {
                    var loaded = new Array(tokens.length);
                    var remaining = tokens.length;
                    var onAllLoaded = function () {
                        if (seq !== self.voiceSeqId) return;
                        var t = ctx.currentTime + 0.02;
                        for (var k = 0; k < loaded.length; k++) {
                            var buf = loaded[k];
                            if (!buf) continue;
                            var src = ctx.createBufferSource();
                            src.buffer = buf;
                            src.connect(ctx.destination);
                            if (typeof src.start === 'function') src.start(t);
                            else if (typeof src.noteOn === 'function') src.noteOn(t);
                            t += buf.duration + 0.015;
                        }
                    };
                    for (var i = 0; i < tokens.length; i++) {
                        (function (idx, tok) {
                            self.loadVoiceBuffer(tok, function (buf) {
                                loaded[idx] = buf;
                                remaining--;
                                if (remaining === 0) onAllLoaded();
                            });
                        })(i, tokens[i]);
                    }
                    return;
                }
                // Fallback to HTML5 Audio if Web Audio API unavailable
                if (!this.voiceEl) {
                    this.voiceEl = new Audio();
                    this.voiceEl.preload = 'auto';
                }
                var idx = 0;
                var playNext = function () {
                    if (seq !== self.voiceSeqId || idx >= tokens.length) return;
                    var tok = tokens[idx++];
                    var el = self.voiceEl;
                    el.onended = playNext;
                    el.onerror = playNext;
                    el.src = 'assets/audio/vi/' + tok + '.mp3?v=3';
                    try { el.play(); } catch (e) {}
                };
                playNext();
            } catch (e) {}
        },

        unlockAudio: function (playTest) {
            try {
                var ctx = this.getAudioCtx();
                if (ctx) {
                    var buf = ctx.createBuffer(1, 1, 22050);
                    var src = ctx.createBufferSource();
                    src.buffer = buf;
                    src.connect(ctx.destination);
                    if (typeof src.start === 'function') src.start(0);
                    else if (typeof src.noteOn === 'function') src.noteOn(0);
                }
                this.audioUnlocked = true;
                this.preloadVoiceClips();
                var btn = document.getElementById('cfd-sound-btn');
                if (btn) {
                    btn.innerHTML = '<i class="fas fa-volume-up"></i> Loa báo: Bật';
                    btn.style.color = '#6ee7b7';
                    btn.style.borderColor = 'rgba(16,185,129,0.45)';
                }
                if (playTest) {
                    this.playVoiceQueue(['bat_loa']);
                }
                return true;
            } catch (e) {
                return false;
            }
        },

        playPaidChime: function (amount) {
            this.playVoiceQueue(this.amountToViTokens(amount));
        },

        fmtMoney: function (n) {
            var v = Math.round(Number(n) || 0);
            try {
                return v.toLocaleString('vi-VN') + 'đ';
            } catch (e) {
                return String(v).replace(/\B(?=(\d{3})+(?!\d))/g, '.') + 'đ';
            }
        },

        esc: function (s) {
            var str = (s === null || typeof s === 'undefined') ? '' : String(s);
            var map = { '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' };
            return str.replace(/[&<>"']/g, function (c) { return map[c]; });
        },

        updateFsButtonLabel: function () {
            var btn = document.getElementById('cfd-fs-btn');
            if (!btn) return;
            if (window.navigator && window.navigator.standalone) {
                btn.style.display = 'none';
                return;
            }
            var doc = document;
            var isFs = !!(doc.fullscreenElement || doc.webkitFullscreenElement || doc.mozFullScreenElement || doc.msFullscreenElement);
            btn.innerHTML = isFs ? '&#x2715; Thoát' : '&#x26F6; Toàn màn hình';
        },

        toggleFullscreen: function () {
            try {
                var doc = document;
                var el = doc.documentElement;
                if (window.navigator && window.navigator.standalone) return;
                var isFs = doc.fullscreenElement || doc.webkitFullscreenElement || doc.mozFullScreenElement || doc.msFullscreenElement;
                if (!isFs) {
                    var req = el.requestFullscreen || el.webkitRequestFullscreen || el.mozRequestFullScreen || el.msRequestFullscreen;
                    if (req) {
                        var p = req.call(el);
                        if (p && typeof p.catch === 'function') {
                            p.catch(function () {
                                var tip = document.getElementById('cfd-ios-fs-tip');
                                if (tip) tip.style.display = 'flex';
                            });
                        }
                    } else {
                        // iOS Safari (iPad/iPhone) -> show Add-to-Home-Screen fullscreen guide
                        var tip2 = document.getElementById('cfd-ios-fs-tip');
                        if (tip2) tip2.style.display = 'flex';
                    }
                } else {
                    var ex = doc.exitFullscreen || doc.webkitExitFullscreen || doc.mozCancelFullScreen || doc.msExitFullscreen;
                    if (ex) {
                        var p2 = ex.call(doc);
                        if (p2 && typeof p2.catch === 'function') p2.catch(function () {});
                    }
                }
            } catch (e) {
                var tip3 = document.getElementById('cfd-ios-fs-tip');
                if (tip3) tip3.style.display = 'flex';
            }
        },

        updateClock: function () {
            var el = document.getElementById('cfd-clock');
            if (!el) return;
            var d = new Date();
            var hh = String(d.getHours());
            var mm = String(d.getMinutes());
            if (hh.length < 2) hh = '0' + hh;
            if (mm.length < 2) mm = '0' + mm;
            el.textContent = hh + ':' + mm;
        },

        loadStoreBranding: function () {
            var self = this;
            xhrGetJson('/api/settings', function (err, j) {
                if (err || !j) return;
                var d = (j && (j.data || j.settings || j)) || {};
                var storeName = d.store_name || d.shop_name || 'CYBERNEXUS POS';
                var nameEl = document.getElementById('cfd-store-name');
                var titleEl = document.getElementById('cfd-welcome-title');
                self.defaultWelcomeTitle = 'Chào Mừng Đến ' + storeName + '!';
                if (nameEl) nameEl.textContent = storeName;
                if (titleEl && !self.slides.length) titleEl.textContent = self.defaultWelcomeTitle;
                if (d.store_address) {
                    var subEl = document.getElementById('cfd-store-sub');
                    if (subEl) subEl.textContent = d.store_address;
                }
                if (d.store_logo) {
                    var lg = document.getElementById('cfd-logo');
                    if (lg) {
                        lg.src = d.store_logo;
                        lg.style.display = 'block';
                    }
                }
                if (d.wifi_ssid || d.wifi_name) {
                    var ssid = d.wifi_ssid || d.wifi_name;
                    var pass = d.wifi_pass || d.wifi_password || '';
                    var wt = document.getElementById('cfd-wifi-text');
                    var wc = document.getElementById('cfd-wifi-chip');
                    if (wt) wt.textContent = pass ? ('WiFi: ' + ssid + ' • Pass: ' + pass) : ('WiFi: ' + ssid);
                    if (wc) wc.style.display = 'inline-flex';
                }
            });
        },

        loadAdvertisingSlides: function () {
            var self = this;
            xhrGetJson('/api/advertising', function (err, j) {
                if (err || !j || !j.slides) return;
                var raw = (Object.prototype.toString.call(j.slides) === '[object Array]') ? j.slides : [];
                var out = [];
                for (var i = 0; i < raw.length; i++) {
                    var s = raw[i];
                    if (!s || s.enabled === false) continue;
                    var path = s.media_path || s.url || s.image || '';
                    if (!path) continue;
                    var isVid = (s.media_type === 'video') || /\.(mp4|webm|mov)$/i.test(path);
                    out.push({
                        path: path,
                        type: isVid ? 'video' : 'image',
                        title: s.title || '',
                        description: s.description || '',
                        duration: Number(s.duration || 0)
                    });
                }
                var h = '';
                try { h = JSON.stringify(out); } catch (e) {}
                if (h && h === self.slidesHash) return;
                self.slidesHash = h;
                self.slides = out;
                self.slideIdx = 0;
                self.renderSlides();
            });
        },

        renderSlides: function () {
            var self = this;
            var layer = document.getElementById('cfd-slides-layer');
            if (!layer) return;
            if (self.slideTimer) { clearTimeout(self.slideTimer); self.slideTimer = null; }
            if (!self.slides.length) {
                layer.innerHTML = '';
                return;
            }
            var html = '';
            for (var i = 0; i < self.slides.length; i++) {
                var s = self.slides[i];
                if (s.type === 'video') {
                    html += '<video class="cfd-slide-video" data-idx="' + i + '" src="' + self.esc(s.path) + '" muted playsinline webkit-playsinline preload="metadata"></video>';
                } else {
                    html += '<img class="cfd-slide-img" data-idx="' + i + '" src="' + self.esc(s.path) + '" alt="Promo ' + (i + 1) + '">';
                }
            }
            layer.innerHTML = html;
            self.showSlide(0);
        },

        showSlide: function (idx) {
            var self = this;
            var layer = document.getElementById('cfd-slides-layer');
            if (!layer || !self.slides.length) return;
            if (self.slideTimer) { clearTimeout(self.slideTimer); self.slideTimer = null; }

            var total = self.slides.length;
            var curIdx = ((idx % total) + total) % total;
            self.slideIdx = curIdx;

            var nodes = layer.querySelectorAll('.cfd-slide-img, .cfd-slide-video');
            for (var i = 0; i < nodes.length; i++) {
                var nd = nodes[i];
                if (i === curIdx) {
                    nd.classList.add('active');
                } else {
                    nd.classList.remove('active');
                    if (nd.tagName === 'VIDEO') {
                        try { nd.pause(); nd.currentTime = 0; } catch (e) {}
                    }
                }
            }

            var cur = self.slides[curIdx];
            var titleEl = document.getElementById('cfd-welcome-title');
            var subEl = document.getElementById('cfd-welcome-sub');
            if (titleEl) titleEl.textContent = cur.title || self.defaultWelcomeTitle;
            if (subEl) subEl.textContent = cur.description || self.defaultWelcomeSub;

            var activeNode = nodes[curIdx];
            if (cur.type === 'video' && activeNode && activeNode.tagName === 'VIDEO') {
                var advanced = false;
                var goNext = function () {
                    if (advanced) return;
                    advanced = true;
                    if (total > 1) self.showSlide(curIdx + 1);
                    else { try { activeNode.currentTime = 0; activeNode.play(); } catch (e) {} }
                };
                activeNode.onended = goNext;
                activeNode.onerror = function () {
                    self.slideTimer = setTimeout(goNext, 1200);
                };
                try {
                    activeNode.muted = true;
                    activeNode.currentTime = 0;
                    var p = activeNode.play();
                    if (p && typeof p.catch === 'function') {
                        p.catch(function () {
                            // iOS 10 fallback if autoplay is blocked: advance smoothly to next image slide
                            self.slideTimer = setTimeout(goNext, 4000);
                        });
                    }
                } catch (e) {
                    self.slideTimer = setTimeout(goNext, 4000);
                }
                // Safety max timeout in case video stalls on old iPad
                var maxMs = (cur.duration > 0 ? cur.duration : 25) * 1000;
                self.slideTimer = setTimeout(goNext, maxMs);
            } else if (total > 1) {
                var durMs = (cur.duration > 0 ? cur.duration : 6) * 1000;
                self.slideTimer = setTimeout(function () {
                    self.showSlide(curIdx + 1);
                }, durMs);
            }
        },

        pollJukebox: function () {
            xhrGetJson('/api/media/jukebox/status', function (err, j) {
                if (err || !j) return;
                var cur = j.current_track || (j.data && j.data.current_track);
                var el = document.getElementById('cfd-juke-track');
                if (el && cur && cur.title) {
                    el.textContent = 'Đang phát: ' + cur.title + (cur.artist ? (' — ' + cur.artist) : '');
                }
            });
        },

        applyState: function (state, sourceLabel) {
            var self = this;
            if (!state || typeof state !== 'object') return;
            var pill = document.getElementById('cfd-conn-pill');
            if (pill && sourceLabel) {
                pill.innerHTML = (sourceLabel === 'bc')
                    ? '<i class="fas fa-bolt"></i> Trực tiếp 0ms'
                    : '<i class="fas fa-wifi"></i> WiFi LAN Live';
            }

            if (self.paidTimer) { clearTimeout(self.paidTimer); self.paidTimer = null; }

            var main = document.getElementById('cfd-main');
            var vOrder = document.getElementById('cfd-view-ordering');
            var vPay = document.getElementById('cfd-view-payment');
            var vPaid = document.getElementById('cfd-view-paid');

            var mode = state.mode || 'idle';
            var rawItems = (Object.prototype.toString.call(state.items) === '[object Array]') ? state.items : [];
            var items = [];
            for (var k = 0; k < rawItems.length; k++) {
                var rit = rawItems[k];
                var rname = (rit && (rit.name || rit.product_name)) ? String(rit.name || rit.product_name) : '';
                if (!rname || /đã thanh toán|cần thu thêm|cần hoàn lại|bếp yêu cầu hủy|đơn qr chờ/i.test(rname)) continue;
                items.push(rit);
            }

            if (mode === 'idle' || (mode === 'ordering' && items.length === 0)) {
                main.classList.remove('has-order');
                return;
            }

            main.classList.add('has-order');
            vOrder.style.display = (mode === 'ordering') ? 'flex' : 'none';
            vPay.style.display = (mode === 'payment') ? 'flex' : 'none';
            vPaid.style.display = (mode === 'paid') ? 'flex' : 'none';

            if (mode === 'ordering') {
                document.getElementById('cfd-table-name').textContent = state.table_name || 'Đơn Tại Quầy';
                var totalQty = 0;
                var listHtml = '';
                for (var i = 0; i < items.length; i++) {
                    var it = items[i] || {};
                    var q = Number(it.qty || it.quantity || 1);
                    totalQty += q;
                    var rawLineTotal = (typeof it.line_total !== 'undefined' && it.line_total !== null)
                        ? it.line_total
                        : ((Number(it.price) || 0) * q);
                    var price = Number(rawLineTotal) || 0;
                    var note = it.note || it.toppings || '';
                    listHtml += '<div class="cfd-item-row">'
                        + '<div class="cfd-item-left">'
                        + '<div class="cfd-qty" style="font-size:13px;min-width:28px;height:28px;opacity:0.85;">' + (i + 1) + '</div>'
                        + '<div style="min-width:0;">'
                        + '<div class="cfd-item-name">' + self.esc(it.name || it.product_name || 'Món') + '</div>'
                        + (note ? ('<div class="cfd-item-note">' + self.esc(note) + '</div>') : '')
                        + '</div>'
                        + '</div>'
                        + '<div style="display:flex;align-items:center;flex-shrink:0;">'
                        + '<span style="font-size:13px;font-weight:800;color:#7dd3fc;background:rgba(56,189,248,0.16);border:1px solid rgba(56,189,248,0.35);padding:3px 9px;border-radius:8px;margin-right:12px;">x' + q + '</span>'
                        + '<div class="cfd-item-price">' + self.fmtMoney(price) + '</div>'
                        + '</div>'
                        + '</div>';
                }
                document.getElementById('cfd-item-count').textContent = (items.length === totalQty)
                    ? (totalQty + ' món')
                    : (items.length + ' dòng · SL: ' + totalQty);
                var list = document.getElementById('cfd-items-list');
                list.innerHTML = listHtml;
                list.scrollTop = list.scrollHeight;

                var subVal = (typeof state.subtotal !== 'undefined' && state.subtotal !== null)
                    ? state.subtotal
                    : ((typeof state.total !== 'undefined' && state.total !== null) ? state.total : 0);
                document.getElementById('cfd-subtotal').textContent = self.fmtMoney(subVal);
                var disc = Number(state.discount || 0);
                var discRow = document.getElementById('cfd-discount-row');
                if (disc > 0) {
                    discRow.style.display = 'flex';
                    document.getElementById('cfd-discount').textContent = '-' + self.fmtMoney(disc);
                } else {
                    discRow.style.display = 'none';
                }
                var totVal = (typeof state.total !== 'undefined' && state.total !== null) ? Number(state.total) : 0;
                var paidAmt = Number(state.paid_amount || 0);
                var grandLbl = document.querySelector('#cfd-view-ordering .cfd-tot-grand .lbl');
                var grandValEl = document.getElementById('cfd-grand-total');
                var totBox = document.querySelector('#cfd-view-ordering .cfd-totals');
                if (state.is_paid && state.settlement_status !== 'extra_due') {
                    if (grandLbl) { grandLbl.textContent = '✓ ĐÃ THANH TOÁN'; grandLbl.style.color = '#34d399'; }
                    if (grandValEl) { grandValEl.textContent = self.fmtMoney(totVal); grandValEl.style.color = '#6ee7b7'; }
                    if (totBox) { totBox.style.borderColor = 'rgba(16,185,129,0.55)'; totBox.style.background = 'linear-gradient(135deg, rgba(6,78,59,0.72), rgba(15,23,42,0.85))'; }
                    if (!self.lastOrderWasPaid) {
                        self.lastOrderWasPaid = true;
                        self.playPaidChime(totVal);
                    }
                } else if (state.settlement_status === 'extra_due' && paidAmt > 0 && totVal > paidAmt) {
                    self.lastOrderWasPaid = false;
                    if (grandLbl) { grandLbl.textContent = 'CẦN THU THÊM (Đã trả ' + self.fmtMoney(paidAmt) + ')'; grandLbl.style.color = '#fbbf24'; }
                    if (grandValEl) { grandValEl.textContent = self.fmtMoney(totVal - paidAmt); grandValEl.style.color = '#fbbf24'; }
                    if (totBox) { totBox.style.borderColor = ''; totBox.style.background = ''; }
                } else {
                    self.lastOrderWasPaid = false;
                    if (grandLbl) { grandLbl.textContent = 'Tổng thanh toán'; grandLbl.style.color = '#e2e8f0'; }
                    if (grandValEl) { grandValEl.textContent = self.fmtMoney(totVal); grandValEl.style.color = ''; }
                    if (totBox) { totBox.style.borderColor = ''; totBox.style.background = ''; }
                }
            } else if (mode === 'payment') {
                var qr = document.getElementById('cfd-qr-img');
                if (state.qr_url && qr && qr.getAttribute('src') !== state.qr_url) qr.src = state.qr_url;
                var payTot = (typeof state.total !== 'undefined' && state.total !== null) ? state.total : 0;
                document.getElementById('cfd-qr-amount').textContent = self.fmtMoney(payTot);
                var parts = [];
                if (state.bank_name) parts.push(state.bank_name);
                if (state.account_no) parts.push(state.account_no);
                if (state.account_name) parts.push(state.account_name);
                document.getElementById('cfd-qr-bank').textContent = parts.length ? parts.join(' • ') : 'Quét bằng ứng dụng ngân hàng bất kỳ';
                document.getElementById('cfd-qr-note').textContent = state.transfer_note ? ('Nội dung CK: ' + state.transfer_note) : '';
                var stEl = document.getElementById('cfd-qr-status');
                if (stEl) {
                    if (state.payos_status === 'pending') {
                        stEl.style.display = 'inline-block';
                        stEl.style.background = 'rgba(56,189,248,0.18)';
                        stEl.style.borderColor = 'rgba(56,189,248,0.5)';
                        stEl.style.color = '#bae6fd';
                        stEl.textContent = 'Đang chờ chuyển khoản tự động...' + (state.payos_countdown ? (' (' + state.payos_countdown + ')') : '');
                    } else if (state.payos_status === 'expired') {
                        stEl.style.display = 'inline-block';
                        stEl.style.background = 'rgba(244,63,94,0.22)';
                        stEl.style.borderColor = 'rgba(251,113,133,0.6)';
                        stEl.style.color = '#fecdd3';
                        stEl.textContent = 'Mã thanh toán đã hết hạn';
                    } else {
                        stEl.style.display = 'none';
                    }
                }
            } else if (mode === 'paid') {
                var amt = Number(state.total || 0);
                var refTxt = state.bank_ref ? (' (Mã GD: ' + state.bank_ref + ')') : '';
                document.getElementById('cfd-paid-sub').textContent = (amt > 0)
                    ? ('Đã thanh toán ' + self.fmtMoney(amt) + refTxt + '. Chúc quý khách ngon miệng và hẹn gặp lại!')
                    : 'Thanh toán hoàn tất. Chúc quý khách ngon miệng và hẹn gặp lại!';
                var pKey = String(state.paid_ts || '') + '|' + amt + '|' + (state.bank_ref || '');
                if (pKey !== self.lastPaidKey) {
                    self.lastPaidKey = pKey;
                    self.lastOrderWasPaid = true;
                    self.playPaidChime(amt);
                }
                self.paidTimer = setTimeout(function () {
                    main.classList.remove('has-order');
                }, 5000);
            }
        },

        pollLanState: function () {
            var self = this;
            if (self.pollingInFlight) return;
            self.pollingInFlight = true;
            xhrGetJson('/api/pos/cfd_state?since=' + self.rev, function (err, j) {
                self.pollingInFlight = false;
                if (err || !j || !j.success) return;
                if (j.rev && j.rev > self.rev) {
                    self.rev = j.rev;
                    if (!j.unchanged && j.state) {
                        self.applyState(j.state, self.viaBroadcast ? 'bc' : 'lan');
                    }
                } else if (!self.viaBroadcast) {
                    var pill = document.getElementById('cfd-conn-pill');
                    if (pill) pill.innerHTML = '<i class="fas fa-wifi"></i> WiFi LAN Sẵn sàng';
                }
            });
        },

        init: function () {
            var self = this;
            self.updateClock();
            setInterval(function () { self.updateClock(); }, 10000);
            self.loadStoreBranding();
            self.loadAdvertisingSlides();
            setInterval(function () { self.loadAdvertisingSlides(); }, 60000);
            self.pollJukebox();
            setInterval(function () { self.pollJukebox(); }, 12000);

            // Channel 1: 0ms BroadcastChannel (Same-PC Dual-Screen)
            if ('BroadcastChannel' in window) {
                try {
                    var bc = new BroadcastChannel(CHANNEL_NAME);
                    bc.onmessage = function (ev) {
                        self.viaBroadcast = true;
                        if (ev && ev.data) self.applyState(ev.data, 'bc');
                    };
                } catch (e) {}
            }
            window.addEventListener('storage', function (ev) {
                if (ev && ev.key === STORAGE_KEY && ev.newValue) {
                    try {
                        self.viaBroadcast = true;
                        self.applyState(JSON.parse(ev.newValue), 'bc');
                    } catch (e) {}
                }
            });

            // Restore initial state if already stored locally
            try {
                var cached = localStorage.getItem(STORAGE_KEY);
                if (cached) self.applyState(JSON.parse(cached), 'bc');
            } catch (e) {}

            // Channel 2: Wireless LAN Tablet polling (700ms lightweight rev check)
            self.pollLanState();
            setInterval(function () { self.pollLanState(); }, 700);

            // Unlock iOS/iPad Safari Web Audio automatically on first touch or click anywhere
            var onceUnlock = function () {
                if (!self.audioUnlocked) self.unlockAudio(false);
            };
            document.addEventListener('touchstart', onceUnlock, false);
            document.addEventListener('click', onceUnlock, false);

            // Fullscreen button state + Double-click (PC/TV) & Double-tap (Tablet/Phone)
            self.updateFsButtonLabel();
            document.addEventListener('fullscreenchange', function () { self.updateFsButtonLabel(); });
            document.addEventListener('webkitfullscreenchange', function () { self.updateFsButtonLabel(); });

            document.addEventListener('dblclick', function (ev) {
                var tag = ev && ev.target && ev.target.tagName ? ev.target.tagName.toUpperCase() : '';
                if (tag === 'BUTTON' || tag === 'A' || tag === 'INPUT') return;
                self.toggleFullscreen();
            });
            var lastTapMs = 0;
            document.addEventListener('touchend', function (ev) {
                var tag = ev && ev.target && ev.target.tagName ? ev.target.tagName.toUpperCase() : '';
                if (tag === 'BUTTON' || tag === 'A' || tag === 'INPUT') return;
                var now = new Date().getTime();
                if (now - lastTapMs > 40 && now - lastTapMs < 320) {
                    lastTapMs = 0;
                    self.toggleFullscreen();
                } else {
                    lastTapMs = now;
                }
            }, false);
        }
    };

    window.PosCFD = PosCFD;
    if (document.readyState === 'loading') {
        document.addEventListener('DOMContentLoaded', function () { PosCFD.init(); });
    } else {
        PosCFD.init();
    }
})(window);
