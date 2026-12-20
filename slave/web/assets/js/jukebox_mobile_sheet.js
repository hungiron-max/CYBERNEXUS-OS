/**
 * CyberNexus OS — Jukebox Mobile Bottom Sheet (Apple Music Style)
 * Used on mobile viewports (<= 768px) across POS, Staff Mobile, and Admin Mobile.
 * Desktop keeps the full 10-Band DSP Console unchanged.
 */
(function (global) {
    'use strict';

    let activeTab = 'queue';
    let tracksCache = [];
    let currentState = { currentTrack: null, queue: [], isPlaying: false, volume: 65 };
    let pollTimer = null;
    let volTimer = null;

    const ICON_PLAY = '<svg width="20" height="20" viewBox="0 0 24 24" fill="currentColor"><path d="M8 5v14l11-7z"/></svg>';
    const ICON_PAUSE = '<svg width="20" height="20" viewBox="0 0 24 24" fill="currentColor"><path d="M6 5h4v14H6zm8 0h4v14h-4z"/></svg>';
    const ICON_NEXT = '<svg width="18" height="18" viewBox="0 0 24 24" fill="currentColor"><path d="M6 18l8.5-6L6 6v12zm10-12v12h2V6h-2z"/></svg>';

    function unlockMobileAudio() {
        const eng = global.JukeboxEngine;
        if (!eng) return;
        try { eng.init(); } catch (_) {}
        try {
            if (eng._setupWebAudio) eng._setupWebAudio();
            if (eng.audioCtx && eng.audioCtx.state === 'suspended') eng.audioCtx.resume();
        } catch (_) {}
    }

    function esc(s) {
        return String(s || '').replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
    }

    function authHeaders(extra) {
        const h = Object.assign({}, extra || {});
        try {
            const tok = localStorage.getItem('cbnx_token');
            if (tok && !h.Authorization) h.Authorization = 'Bearer ' + tok;
        } catch (_) {}
        return h;
    }

    function showNotice(msg) {
        const subEl = document.getElementById('cn-jb-now-sub');
        if (subEl && msg) subEl.textContent = msg;
    }

    function ensureStyles() {
        if (document.getElementById('cn-jb-sheet-style')) return;
        const st = document.createElement('style');
        st.id = 'cn-jb-sheet-style';
        st.textContent = `
            .cn-jb-backdrop{position:fixed;inset:0;z-index:99990;background:rgba(0,0,0,.55);display:none;align-items:flex-end;justify-content:center}
            .cn-jb-backdrop.open{display:flex}
            .cn-jb-sheet{width:100%;max-width:460px;background:var(--cn-card-bg,#13241f);color:var(--cn-text,#f2fbf7);border-top:1px solid rgba(167,243,208,.16);border-radius:24px 24px 0 0;padding:10px 16px calc(20px + env(safe-area-inset-bottom,0px));display:flex;flex-direction:column;gap:12px;box-shadow:0 -16px 40px rgba(0,0,0,.45);max-height:88vh;font-family:-apple-system,BlinkMacSystemFont,"SF Pro Display","Segoe UI",sans-serif}
            html[data-theme="light"] .cn-jb-sheet{background:var(--cn-light-card-bg,#fff);color:var(--cn-light-text,#0f172a);border-color:rgba(6,78,59,.14)}
            .cn-jb-grab{width:38px;height:4px;border-radius:999px;background:rgba(148,163,184,.4);margin:0 auto}
            .cn-jb-hd{display:flex;align-items:center;justify-content:space-between}
            .cn-jb-hd h3{margin:0;font-size:16px;font-weight:800}
            .cn-jb-close{border:0;background:rgba(148,163,184,.16);color:inherit;width:30px;height:30px;border-radius:999px;font-size:18px;cursor:pointer}
            .cn-jb-now{background:rgba(255,255,255,.05);border:1px solid rgba(167,243,208,.14);border-radius:16px;padding:12px;display:flex;flex-direction:column;gap:12px}
            html[data-theme="light"] .cn-jb-now{background:#e9f2ed;border-color:rgba(6,78,59,.12)}
            .cn-jb-top{display:flex;align-items:center;gap:12px}
            .cn-jb-art{width:48px;height:48px;border-radius:13px;background:rgba(16,185,129,.18);display:flex;align-items:center;justify-content:center;font-size:24px;flex-shrink:0}
            .cn-jb-title{font-size:14.5px;font-weight:800;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
            .cn-jb-sub{font-size:12px;opacity:.75;margin-top:2px;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
            .cn-jb-ctrl{display:flex;align-items:center;justify-content:center;gap:20px}
            .cn-jb-cbtn{border:1px solid rgba(167,243,208,.18);background:rgba(255,255,255,.08);color:inherit;width:44px;height:44px;border-radius:999px;display:inline-flex;align-items:center;justify-content:center;cursor:pointer;transition:transform .12s,opacity .15s}
            .cn-jb-cbtn:active{transform:scale(.93)}
            .cn-jb-cbtn:disabled{opacity:.45;cursor:wait}
            html[data-theme="light"] .cn-jb-cbtn{background:#fff;border-color:rgba(6,78,59,.16);color:#0f172a}
            .cn-jb-cbtn.play{width:56px;height:56px;background:var(--cn-primary,#059669);border-color:var(--cn-primary,#059669);color:#fff !important;box-shadow:0 6px 18px rgba(5,150,105,.35)}
            .cn-jb-vol{display:flex;align-items:center;gap:10px;font-size:14px}
            .cn-jb-vol input{flex:1;accent-color:var(--cn-primary,#059669)}
            .cn-jb-presets{display:grid;grid-template-columns:repeat(4,1fr);gap:6px}
            .cn-jb-pbtn{border:1px solid rgba(167,243,208,.14);background:rgba(255,255,255,.05);color:inherit;opacity:.78;padding:8px 4px;border-radius:11px;font-size:11.5px;font-weight:700;cursor:pointer}
            html[data-theme="light"] .cn-jb-pbtn{background:#e9f2ed;border-color:rgba(6,78,59,.12)}
            .cn-jb-pbtn.active{opacity:1;background:rgba(16,185,129,.18);border-color:var(--cn-primary,#10b981);color:var(--cn-primary,#10b981)}
            .cn-jb-seg{display:grid;grid-template-columns:1fr 1fr;gap:3px;padding:3px;background:rgba(255,255,255,.06);border-radius:10px}
            html[data-theme="light"] .cn-jb-seg{background:#e9f2ed}
            .cn-jb-seg button{border:0;background:transparent;color:inherit;opacity:.72;padding:6px;border-radius:8px;font-size:12px;font-weight:700;cursor:pointer}
            .cn-jb-seg button.active{opacity:1;background:var(--cn-card-bg,#13241f);box-shadow:0 1px 4px rgba(0,0,0,.18)}
            html[data-theme="light"] .cn-jb-seg button.active{background:#fff}
            .cn-jb-search{width:100%;padding:8px 11px;border-radius:11px;border:1px solid rgba(167,243,208,.18);background:rgba(255,255,255,.06);color:inherit;font-size:12.5px;outline:none}
            html[data-theme="light"] .cn-jb-search{background:#f8fafc;border-color:rgba(6,78,59,.15)}
            .cn-jb-list{overflow-y:auto;max-height:190px;border:1px solid rgba(167,243,208,.14);border-radius:14px;background:rgba(255,255,255,.03)}
            html[data-theme="light"] .cn-jb-list{background:#f8fafc;border-color:rgba(6,78,59,.12)}
            .cn-jb-row{display:flex;align-items:center;justify-content:space-between;gap:8px;padding:10px 12px;border-bottom:1px solid rgba(167,243,208,.1)}
            html[data-theme="light"] .cn-jb-row{border-bottom-color:rgba(6,78,59,.1)}
            .cn-jb-row:last-child{border-bottom:0}
            .cn-jb-rinfo{min-width:0;flex:1}
            .cn-jb-rname{font-size:13px;font-weight:750;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
            .cn-jb-rmeta{font-size:11px;opacity:.7;margin-top:2px}
            .cn-jb-btn-play{border:0;background:rgba(52,211,153,.18);color:#34d399;padding:5px 9px;border-radius:9px;font-size:11.5px;font-weight:750;cursor:pointer}
            html[data-theme="light"] .cn-jb-btn-play{color:#047857}
            .cn-jb-btn-del{border:0;background:rgba(251,113,133,.16);color:#fb7185;padding:5px 8px;border-radius:9px;font-size:11.5px;font-weight:750;cursor:pointer}
            html[data-theme="light"] .cn-jb-btn-del{color:#b91c1c}
            .cn-jb-btn-add{border:0;background:rgba(16,185,129,.18);color:var(--cn-primary,#10b981);padding:5px 10px;border-radius:9px;font-size:11.5px;font-weight:750;cursor:pointer}
        `;
        document.head.appendChild(st);
    }

    function ensureDom() {
        ensureStyles();
        if (document.getElementById('cn-jb-backdrop')) return;
        const wrap = document.createElement('div');
        wrap.id = 'cn-jb-backdrop';
        wrap.className = 'cn-jb-backdrop';
        wrap.onclick = (e) => { if (e.target === wrap) close(); };
        wrap.innerHTML = `
            <div class="cn-jb-sheet">
                <div class="cn-jb-grab"></div>
                <div class="cn-jb-hd">
                    <h3>🎵 Nhạc Quán</h3>
                    <button type="button" class="cn-jb-close" onclick="CNXJukeboxSheet.close()">&times;</button>
                </div>
                <div class="cn-jb-now">
                    <div class="cn-jb-top">
                        <div class="cn-jb-art">🎶</div>
                        <div style="min-width:0;flex:1;">
                            <div class="cn-jb-title" id="cn-jb-now-title">Sẵn sàng</div>
                            <div class="cn-jb-sub" id="cn-jb-now-sub">Chọn bài hoặc bấm ▶</div>
                        </div>
                    </div>
                    <div class="cn-jb-ctrl">
                        <button type="button" class="cn-jb-cbtn play" onclick="CNXJukeboxSheet.togglePlay()" id="cn-jb-play-btn" title="Phát / Tạm dừng">${ICON_PLAY}</button>
                        <button type="button" class="cn-jb-cbtn" onclick="CNXJukeboxSheet.skip()" id="cn-jb-next-btn" title="Bài tiếp theo">${ICON_NEXT}</button>
                    </div>
                    <div class="cn-jb-vol">
                        <span>🔈</span>
                        <input type="range" id="cn-jb-vol" min="0" max="100" value="65" oninput="CNXJukeboxSheet.setVolume(this.value)" />
                        <span id="cn-jb-vol-pct" style="font-size:12px;font-weight:700;min-width:34px;text-align:right;">65%</span>
                    </div>
                </div>
                <div class="cn-jb-presets">
                    <button type="button" class="cn-jb-pbtn active" onclick="CNXJukeboxSheet.applyTone('flat',this)">Gốc</button>
                    <button type="button" class="cn-jb-pbtn" onclick="CNXJukeboxSheet.applyTone('bass',this)">Bass +</button>
                    <button type="button" class="cn-jb-pbtn" onclick="CNXJukeboxSheet.applyTone('vocal',this)">Giọng hát</button>
                    <button type="button" class="cn-jb-pbtn" onclick="CNXJukeboxSheet.applyTone('air',this)">Nhẹ nhàng</button>
                </div>
                <div class="cn-jb-seg">
                    <button type="button" class="active" id="cn-jb-tab-q" onclick="CNXJukeboxSheet.switchTab('queue')">📃 Hàng đợi (<span id="cn-jb-q-cnt">0</span>)</button>
                    <button type="button" id="cn-jb-tab-lib" onclick="CNXJukeboxSheet.switchTab('lib')">➕ Thêm bài</button>
                </div>
                <input type="text" id="cn-jb-search" class="cn-jb-search" style="display:none;" placeholder="🔍 Tìm tên bài hát..." oninput="CNXJukeboxSheet.renderList()" />
                <div class="cn-jb-list" id="cn-jb-list"></div>
            </div>
        `;
        document.body.appendChild(wrap);
    }

    function renderState(st) {
        if (st) currentState = st;
        const cur = currentState.currentTrack;
        const titleEl = document.getElementById('cn-jb-now-title');
        const subEl = document.getElementById('cn-jb-now-sub');
        const playBtn = document.getElementById('cn-jb-play-btn');
        const cntEl = document.getElementById('cn-jb-q-cnt');
        if (titleEl) titleEl.textContent = (cur && (cur.track_title || cur.title)) || 'Nhạc quán sẵn sàng';
        if (subEl) subEl.textContent = currentState.isPlaying
            ? ('🔊 Loa quán đang phát' + ((cur && (cur.artist || cur.requested_by_table)) ? ' · ' + (cur.artist || cur.requested_by_table) : ''))
            : ('⏸ Loa quán tạm dừng' + ((cur && (cur.artist || cur.requested_by_table)) ? ' · ' + (cur.artist || cur.requested_by_table) : ''));
        if (playBtn) playBtn.innerHTML = currentState.isPlaying ? ICON_PAUSE : ICON_PLAY;
        const volEl = document.getElementById('cn-jb-vol');
        const volLbl = document.getElementById('cn-jb-vol-pct');
        if (volEl && typeof currentState.volume === 'number' && currentState.volume >= 0) {
            volEl.value = String(currentState.volume);
            if (volLbl) volLbl.textContent = currentState.volume + '%';
        }
        const q = Array.isArray(currentState.queue) ? currentState.queue : [];
        if (cntEl) cntEl.textContent = String(q.length);
        if (activeTab === 'queue') renderList();
    }

    function renderList() {
        const listEl = document.getElementById('cn-jb-list');
        if (!listEl) return;
        if (activeTab === 'queue') {
            const q = Array.isArray(currentState.queue) ? currentState.queue : [];
            if (!q.length) {
                listEl.innerHTML = '<div style="padding:14px;text-align:center;font-size:12px;opacity:.7;">Hàng đợi trống · Bấm <b>➕ Thêm bài</b></div>';
                return;
            }
            listEl.innerHTML = q.map((item, idx) => `
                <div class="cn-jb-row">
                    <div class="cn-jb-rinfo">
                        <div class="cn-jb-rname">${idx + 1}. ${esc(item.track_title || item.title || 'Bài hát')}</div>
                        <div class="cn-jb-rmeta">${esc(item.requested_by_table || item.artist || 'Quán')}</div>
                    </div>
                    <div style="display:flex;gap:5px;flex-shrink:0;">
                        <button type="button" class="cn-jb-btn-play" onclick="CNXJukeboxSheet.playQueued(${item.id})">▶ Phát</button>
                        <button type="button" class="cn-jb-btn-del" onclick="CNXJukeboxSheet.removeQueued(${item.id})">✕ Bỏ</button>
                    </div>
                </div>
            `).join('');
        } else {
            const kw = ((document.getElementById('cn-jb-search') || {}).value || '').toLowerCase().trim();
            const filtered = tracksCache.filter((t) =>
                (t.title || '').toLowerCase().includes(kw) || (t.artist || '').toLowerCase().includes(kw)
            );
            if (!filtered.length) {
                listEl.innerHTML = '<div style="padding:14px;text-align:center;font-size:12px;opacity:.7;">Không tìm thấy bài hát</div>';
                return;
            }
            listEl.innerHTML = filtered.slice(0, 60).map((t) => `
                <div class="cn-jb-row">
                    <div class="cn-jb-rinfo">
                        <div class="cn-jb-rname">${esc(t.title || 'Không tên')}</div>
                        <div class="cn-jb-rmeta">${esc(t.artist || 'Nhạc quán')}</div>
                    </div>
                    <button type="button" class="cn-jb-btn-add" onclick="CNXJukeboxSheet.addTrack(${t.id}, this)">+ Thêm</button>
                </div>
            `).join('');
        }
    }

    async function refreshData() {
        try {
            const r = await fetch('/api/media/jukebox/status', { credentials: 'include', headers: authHeaders(), cache: 'no-store' });
            if (r.ok) {
                const j = await r.json();
                renderState({
                    currentTrack: j.now_playing || j.current || j.currentTrack || null,
                    queue: j.queue || [],
                    isPlaying: Boolean(j.is_playing || j.isPlaying),
                    volume: (typeof j.remote_volume === 'number' && j.remote_volume >= 0) ? j.remote_volume : currentState.volume
                });
            }
        } catch (_) {}
        if (!tracksCache.length) {
            try {
                const r2 = await fetch('/api/media/tracks', { credentials: 'include', headers: authHeaders(), cache: 'no-store' });
                if (r2.ok) {
                    const j2 = await r2.json();
                    tracksCache = Array.isArray(j2.tracks) ? j2.tracks : (Array.isArray(j2.data) ? j2.data : []);
                    if (activeTab === 'lib') renderList();
                }
            } catch (_) {}
        }
    }

    function open() {
        ensureDom();
        const bd = document.getElementById('cn-jb-backdrop');
        if (bd) bd.classList.add('open');
        refreshData();
        if (pollTimer) clearInterval(pollTimer);
        pollTimer = setInterval(refreshData, 3000);
    }

    function close() {
        const bd = document.getElementById('cn-jb-backdrop');
        if (bd) bd.classList.remove('open');
        if (pollTimer) { clearInterval(pollTimer); pollTimer = null; }
    }

    function switchTab(tab) {
        activeTab = tab;
        const tq = document.getElementById('cn-jb-tab-q');
        const tl = document.getElementById('cn-jb-tab-lib');
        const sr = document.getElementById('cn-jb-search');
        if (tq) tq.classList.toggle('active', tab === 'queue');
        if (tl) tl.classList.toggle('active', tab === 'lib');
        if (sr) sr.style.display = tab === 'lib' ? 'block' : 'none';
        renderList();
    }

    async function togglePlay() {
        const playBtn = document.getElementById('cn-jb-play-btn');
        if (playBtn) playBtn.disabled = true;
        try {
            if (!currentState.currentTrack) {
                if (Array.isArray(currentState.queue) && currentState.queue.length > 0) {
                    await skip();
                    return;
                }
                if (tracksCache.length > 0) {
                    await addTrack(tracksCache[0].id);
                    await skip();
                    return;
                }
                showNotice('Chưa có bài nào trong kho nhạc');
                return;
            }
            const nextAction = currentState.isPlaying ? 'pause' : 'play';
            const r = await fetch('/api/media/jukebox/playback', {
                method: 'POST',
                credentials: 'include',
                headers: authHeaders({ 'Content-Type': 'application/json' }),
                body: JSON.stringify({ action: nextAction })
            });
            const d = await r.json().catch(() => ({}));
            if (!r.ok || d.success === false) {
                showNotice(d.message || 'Chỉ Chủ quán / Thu ngân mới được điều khiển');
                return;
            }
            currentState.isPlaying = Boolean(d.is_playing);
            renderState(currentState);
        } catch (_) {
            showNotice('Lỗi kết nối máy chủ nhạc');
        } finally {
            if (playBtn) playBtn.disabled = false;
        }
    }

    async function skip() {
        const nextBtn = document.getElementById('cn-jb-next-btn');
        if (nextBtn) nextBtn.disabled = true;
        showNotice('Đang chuyển bài trên loa quán...');
        try {
            const r = await fetch('/api/media/jukebox/skip', {
                method: 'POST',
                credentials: 'include',
                headers: authHeaders({ 'Content-Type': 'application/json' })
            });
            const d = await r.json().catch(() => ({}));
            if (!r.ok || d.success === false) {
                showNotice(d.message || 'Không thể chuyển bài (kiểm tra quyền)');
                return;
            }
            await fetch('/api/media/jukebox/playback', {
                method: 'POST',
                credentials: 'include',
                headers: authHeaders({ 'Content-Type': 'application/json' }),
                body: JSON.stringify({ action: 'play' })
            }).catch(() => {});
        } catch (_) {
            showNotice('Lỗi kết nối khi chuyển bài');
        } finally {
            if (nextBtn) nextBtn.disabled = false;
        }
        refreshData();
    }

    function setVolume(val) {
        const pct = Math.max(0, Math.min(100, Number(val || 0)));
        currentState.volume = pct;
        const lbl = document.getElementById('cn-jb-vol-pct');
        if (lbl) lbl.textContent = pct + '%';
        if (volTimer) clearTimeout(volTimer);
        volTimer = setTimeout(() => {
            fetch('/api/media/jukebox/playback', {
                method: 'POST',
                credentials: 'include',
                headers: authHeaders({ 'Content-Type': 'application/json' }),
                body: JSON.stringify({ action: 'volume', volume: pct })
            }).catch(() => {});
        }, 120);
    }

    function applyTone(tone, btn) {
        document.querySelectorAll('.cn-jb-pbtn').forEach((b) => b.classList.remove('active'));
        if (btn) btn.classList.add('active');
        const map = { flat: 'Flat', bass: 'Bass Boost', vocal: 'Vocal', air: 'Acoustic' };
        fetch('/api/media/eq/apply', {
            method: 'POST',
            credentials: 'include',
            headers: authHeaders({ 'Content-Type': 'application/json' }),
            body: JSON.stringify({ preset_name: map[tone] || 'Flat' })
        }).catch(() => {});
    }

    async function playQueued(queueId) {
        try {
            await fetch('/api/media/jukebox/vote', {
                method: 'POST',
                credentials: 'include',
                headers: authHeaders({ 'Content-Type': 'application/json' }),
                body: JSON.stringify({ queue_id: queueId })
            });
            await skip();
        } catch (_) {}
    }

    async function removeQueued(queueId) {
        try {
            const r = await fetch('/api/media/jukebox/remove', {
                method: 'POST',
                credentials: 'include',
                headers: authHeaders({ 'Content-Type': 'application/json' }),
                body: JSON.stringify({ queue_id: queueId })
            });
            const d = await r.json().catch(() => ({}));
            if (!r.ok || d.success === false) showNotice(d.message || 'Không thể xóa bài');
        } catch (_) {}
        refreshData();
    }

    async function addTrack(trackId, btn) {
        try {
            const r = await fetch('/api/media/jukebox/request', {
                method: 'POST',
                credentials: 'include',
                headers: authHeaders({ 'Content-Type': 'application/json' }),
                body: JSON.stringify({ track_id: trackId, requested_by_table: 'Quản lý' })
            });
            const d = await r.json().catch(() => ({}));
            if (!r.ok || d.success === false) {
                showNotice(d.message || 'Không thể thêm bài');
                return;
            }
        } catch (_) {
            showNotice('Lỗi kết nối khi thêm bài');
            return;
        }
        if (btn) {
            btn.textContent = '✓ Đã thêm';
            setTimeout(() => { btn.textContent = '+ Thêm'; }, 900);
        }
        refreshData();
    }

    global.CNXJukeboxSheet = {
        open: open,
        close: close,
        switchTab: switchTab,
        togglePlay: togglePlay,
        skip: skip,
        setVolume: setVolume,
        applyTone: applyTone,
        playQueued: playQueued,
        removeQueued: removeQueued,
        addTrack: addTrack
    };
})(window);
