/**
 * CyberNexus POS — Unified Login Controller
 * Supports PIN 6-digit, FaceID 128D, and Username/Password on one fixed-size card.
 */
(function (global) {
    'use strict';

    let currentPin = '';
    let isLoggingIn = false;
    let camStream = null;
    let camTimer = null;
    let prevLuma = null;
    let motionAccum = 0;
    let livenessOk = false;
    let faceSubmitting = false;

    const $ = (id) => document.getElementById(id);

    function getOrCreateDeviceUuid() {
        let devId = '';
        try {
            devId = localStorage.getItem('cn_staff_device_uuid') || '';
            if (!devId) {
                devId = (global.crypto && global.crypto.randomUUID)
                    ? global.crypto.randomUUID()
                    : ('dev_' + Date.now() + '_' + Math.random().toString(36).slice(2, 10));
                localStorage.setItem('cn_staff_device_uuid', devId);
            }
        } catch (_) {}
        return devId;
    }

    function getDeviceLabel() {
        const ua = navigator.userAgent || '';
        if (/iPhone|iPad/i.test(ua)) return 'iPhone/iPad';
        if (/Android/i.test(ua)) return 'Android';
        return 'Trình duyệt POS';
    }

    function showError(msg) {
        const box = $('login-error-msg');
        const txt = $('login-error-text');
        if (box && txt) {
            txt.textContent = msg || 'Đăng nhập không thành công!';
            box.style.display = 'flex';
        }
    }

    function hideError() {
        const box = $('login-error-msg');
        if (box) box.style.display = 'none';
    }

    function getSafeRedirectParam() {
        try {
            const p = new URLSearchParams(global.location.search).get('redirect') || '';
            if (!p || p.indexOf('://') !== -1 || p.indexOf('//') === 0) return '';
            const norm = p.startsWith('/') ? p : ('/' + p);
            if (norm === '/login' || norm === '/login.html') return '';
            return norm;
        } catch (_) {
            return '';
        }
    }

    function resolveTarget(user) {
        const reqPath = getSafeRedirectParam();
        const role = (user && user.role ? String(user.role) : '').toLowerCase();
        const reqClean = reqPath.toLowerCase().split('?')[0];
        const isDefaultRootLanding = ['/', '/index', '/index.html', '/index.php', '/pos', '/pos.html'].includes(reqClean);
        if (reqPath && !(isDefaultRootLanding && role !== 'cashier')) return reqPath;
        const isMob = global.innerWidth <= 768;
        if (isMob) {
            if (role === 'admin' || (user && user.is_super_admin)) return '/admin_mobile';
            if (role === 'waiter' || role === 'cashier' || role === 'kitchen') return '/staff';
            return '/menu';
        }
        if (global.CNXAuthGuard) {
            return global.CNXAuthGuard.getRoleHome(role, user && user.is_super_admin);
        }
        if (role === 'admin' || (user && user.is_super_admin)) return '/admin';
        if (role === 'cashier') return '/pos';
        if (role === 'waiter') return '/order';
        if (role === 'kitchen') return '/kitchen';
        return '/menu';
    }

    function isMobileContext() {
        return global.innerWidth <= 768 || getSafeRedirectParam().indexOf('/staff') === 0;
    }

    function persistAndGo(data, fromPin) {
        if (data.must_change_pin) {
            localStorage.setItem('cnx_must_change_pin', '1');
        } else {
            localStorage.removeItem('cnx_must_change_pin');
        }
        if (fromPin) {
            try { sessionStorage.setItem('cn_from_pin_login', '1'); } catch (_) {}
        }
        localStorage.removeItem('cnx_session_ota_ver');
        localStorage.setItem('pos_user', JSON.stringify(data.user));
        if (data.token) localStorage.setItem('pos_token', data.token);
        global.location.replace(resolveTarget(data.user));
    }

    function stopFaceCamera() {
        if (camTimer) { clearInterval(camTimer); camTimer = null; }
        if (camStream) {
            try { camStream.getTracks().forEach((t) => t.stop()); } catch (_) {}
            camStream = null;
        }
        const vid = $('login-face-video');
        if (vid) { vid.srcObject = null; vid.classList.add('hidden'); }
        const ph = $('login-face-placeholder');
        if (ph) ph.classList.remove('hidden');
        prevLuma = null;
        motionAccum = 0;
        livenessOk = false;
        faceSubmitting = false;
    }

    function switchLoginTab(tab) {
        hideError();
        if (tab !== 'face') stopFaceCamera();

        document.querySelectorAll('.cn-seg button').forEach((b) => {
            b.classList.toggle('active', b.dataset.tab === tab);
        });
        document.querySelectorAll('.cn-pane').forEach((p) => {
            p.classList.toggle('active', p.id === 'tab-pane-' + tab);
        });

        if (tab === 'pass') {
            setTimeout(() => $('input-username') && $('input-username').focus(), 60);
        } else if (tab === 'face') {
            startFaceScan();
        }
    }

    function updatePinDots() {
        for (let i = 0; i < 6; i++) {
            const dot = $('dot-' + i);
            if (dot) dot.classList.toggle('filled', i < currentPin.length);
        }
    }

    function pressPin(digit) {
        if (isLoggingIn || currentPin.length >= 6) return;
        hideError();
        currentPin += String(digit);
        updatePinDots();
        if (currentPin.length === 6) {
            setTimeout(submitPinLogin, 120);
        }
    }

    function clearPin() {
        if (isLoggingIn) return;
        currentPin = '';
        updatePinDots();
    }

    function backspacePin() {
        if (isLoggingIn || !currentPin.length) return;
        currentPin = currentPin.slice(0, -1);
        updatePinDots();
    }

    async function submitPinLogin() {
        if (currentPin.length !== 6) return;
        hideError();
        isLoggingIn = true;
        try {
            const res = await fetch('/api/auth?action=pin_login', {
                method: 'POST',
                credentials: 'include',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({
                    pin_code: currentPin,
                    mobile_staff: isMobileContext() ? '1' : '0',
                    device_uuid: getOrCreateDeviceUuid(),
                    device_label: getDeviceLabel()
                })
            });
            const data = await res.json();
            if (data && data.success && data.user) {
                persistAndGo(data, true);
            } else {
                isLoggingIn = false;
                showError((data && data.message) || 'Mã PIN không đúng!');
                clearPin();
                if (data && data.code === 'FACEID_REQUIRED') {
                    setTimeout(() => switchLoginTab('face'), 900);
                }
            }
        } catch (_) {
            isLoggingIn = false;
            showError('Không thể kết nối máy chủ!');
            clearPin();
        }
    }

    async function handlePassLogin(e) {
        e.preventDefault();
        hideError();
        const username = ($('input-username') ? $('input-username').value : '').trim();
        const password = $('input-password') ? $('input-password').value : '';
        const btn = $('btn-submit-pass');
        if (!username || !password) {
            showError('Vui lòng nhập đầy đủ tên đăng nhập và mật khẩu!');
            return;
        }
        isLoggingIn = true;
        if (btn) { btn.disabled = true; btn.textContent = 'Đang đăng nhập...'; }
        try {
            const res = await fetch('/api/auth?action=login', {
                method: 'POST',
                credentials: 'include',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ username: username, password: password })
            });
            const data = await res.json();
            if (data && data.success && data.user) {
                persistAndGo(data);
            } else {
                isLoggingIn = false;
                showError((data && data.message) || 'Tên đăng nhập hoặc mật khẩu không chính xác!');
            }
        } catch (_) {
            isLoggingIn = false;
            showError('Không thể kết nối máy chủ!');
        } finally {
            if (btn) { btn.disabled = false; btn.textContent = 'Đăng nhập'; }
        }
    }

    function extractFaceDescriptor(videoEl, canvasEl) {
        if (!videoEl || !canvasEl || !videoEl.videoWidth || !videoEl.videoHeight) return null;
        const ctx = canvasEl.getContext('2d', { willReadFrequently: true });
        const size = Math.min(videoEl.videoWidth, videoEl.videoHeight);
        const sx = (videoEl.videoWidth - size) / 2;
        const sy = (videoEl.videoHeight - size) / 2;
        ctx.drawImage(videoEl, sx, sy, size, size, 0, 0, 96, 96);
        const imgData = ctx.getImageData(0, 0, 96, 96).data;
        const desc = [];
        const lumaGrid = new Float32Array(64);
        for (let gy = 0; gy < 8; gy++) {
            for (let gx = 0; gx < 8; gx++) {
                let sum = 0;
                const y0 = 16 + gy * 8;
                const x0 = 16 + gx * 8;
                for (let y = y0; y < y0 + 8; y++) {
                    for (let x = x0; x < x0 + 8; x++) {
                        const idx = (y * 96 + x) * 4;
                        sum += 0.299 * imgData[idx] + 0.587 * imgData[idx + 1] + 0.114 * imgData[idx + 2];
                    }
                }
                lumaGrid[gy * 8 + gx] = sum / 64;
            }
        }
        let mean = 0;
        for (let i = 0; i < 64; i++) mean += lumaGrid[i];
        mean /= 64;
        let std = 0;
        for (let i = 0; i < 64; i++) std += (lumaGrid[i] - mean) * (lumaGrid[i] - mean);
        std = Math.sqrt(std / 64) + 1e-5;
        for (let i = 0; i < 64; i++) desc.push(Number(((lumaGrid[i] - mean) / std).toFixed(4)));
        for (let gy = 0; gy < 8; gy++) {
            for (let gx = 0; gx < 8; gx++) {
                const cur = lumaGrid[gy * 8 + gx];
                const nxt = lumaGrid[gy * 8 + Math.min(7, gx + 1)];
                desc.push(Number(((nxt - cur) / std).toFixed(4)));
            }
        }
        return {
            descriptor: desc,
            modelVersion: 'legacy',
            lumaGrid: lumaGrid,
            photoBase64: canvasEl.toDataURL('image/jpeg', 0.84)
        };
    }

    async function startFaceScan() {
        const st = $('login-face-status');
        const btnHttps = $('btn-open-https-login');
        if (!navigator.mediaDevices || !navigator.mediaDevices.getUserMedia) {
            if (st) {
                st.className = 'cn-face-status err';
                st.textContent = 'Cần mở kết nối bảo mật để dùng Camera';
            }
            if (btnHttps) btnHttps.classList.remove('hidden');
            return;
        }
        if (btnHttps) btnHttps.classList.add('hidden');
        if (st) {
            st.className = 'cn-face-status';
            st.textContent = 'Đang mở camera...';
        }
        try {
            camStream = await navigator.mediaDevices.getUserMedia({ video: { facingMode: 'user' }, audio: false });
            const vid = $('login-face-video');
            const ph = $('login-face-placeholder');
            if (vid) {
                vid.srcObject = camStream;
                vid.classList.remove('hidden');
            }
            if (ph) ph.classList.add('hidden');
            if (st) st.textContent = 'Nhìn thẳng & chớp mắt nhẹ';
            camTimer = setInterval(faceTick, 260);
        } catch (_) {
            if (st) {
                st.className = 'cn-face-status err';
                st.textContent = 'Chưa cấp quyền Camera hoặc cần kết nối bảo mật';
            }
            if (btnHttps && location.protocol !== 'https:') btnHttps.classList.remove('hidden');
        }
    }

    function faceTick() {
        if (faceSubmitting) return;
        const frame = extractFaceDescriptor($('login-face-video'), $('login-face-canvas'));
        if (!frame) return;
        const st = $('login-face-status');
        if (prevLuma) {
            let diff = 0;
            for (let i = 0; i < 64; i++) diff += Math.abs(frame.lumaGrid[i] - prevLuma[i]);
            diff /= 64;
            if (diff > 2.0 && diff < 45) motionAccum += diff;
            if (motionAccum >= 7.0) livenessOk = true;
        }
        prevLuma = frame.lumaGrid;
        if (!livenessOk) {
            if (st) st.textContent = 'Cử động nhẹ đầu để xác nhận...';
            return;
        }
        submitFaceLogin(frame);
    }

    async function submitFaceLogin(prefetchedFrame) {
        if (faceSubmitting) return;
        const frame = prefetchedFrame || extractFaceDescriptor($('login-face-video'), $('login-face-canvas'));
        if (!frame) return;
        faceSubmitting = true;
        const st = $('login-face-status');
        if (st) { st.className = 'cn-face-status'; st.textContent = 'Đang xác thực...'; }
        try {
            const res = await fetch('/api/mobile_faceid/login', {
                method: 'POST',
                credentials: 'include',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({
                    descriptor: frame.descriptor,
                    model_version: frame.modelVersion,
                    liveness_passed: true,
                    photo_base64: frame.photoBase64,
                    device_uuid: getOrCreateDeviceUuid(),
                    device_label: getDeviceLabel()
                })
            });
            const data = await res.json();
            if (res.ok && data && data.success && data.user) {
                stopFaceCamera();
                if (st) st.textContent = '✓ Đã nhận diện · Đang vào ca';
                persistAndGo(data);
            } else {
                if (st) {
                    st.className = 'cn-face-status err';
                    st.textContent = (data && data.message) || 'Chưa có mẫu FaceID — Dùng PIN lần đầu rồi vào mục FaceID để chụp 3 góc';
                }
                setTimeout(() => { faceSubmitting = false; motionAccum = 0; livenessOk = false; }, 1600);
            }
        } catch (_) {
            if (st) { st.className = 'cn-face-status err'; st.textContent = 'Lỗi kết nối máy chủ'; }
            setTimeout(() => { faceSubmitting = false; }, 1600);
        }
    }

    function initSslLinks() {
        const badge = $('login-conn-badge');
        const httpsBtn = $('btn-open-https-login');
        const isHttps = location.protocol === 'https:';
        if (badge) {
            badge.className = isHttps ? 'cn-status-badge' : 'cn-status-badge warn';
            badge.textContent = isHttps ? '🔒 Kết nối an toàn' : '🔓 Kết nối nội bộ';
        }
        if (!isHttps && httpsBtn) {
            fetch('/api/ssl/info', { cache: 'no-store' })
                .then((r) => (r.ok ? r.json() : null))
                .then((info) => {
                    if (info && info.ready && info.staff_https_url) {
                        const target = info.staff_https_url.replace(/\/staff$/, '/login') + location.search;
                        httpsBtn.href = target;
                    }
                })
                .catch(() => {});
        }
    }

    function initSessionState() {
        const params = new URLSearchParams(global.location.search);
        if (params.get('logout') === '1') {
            if (global.CNXAuthGuard) global.CNXAuthGuard.clearSession();
        } else {
            const token = global.CNXApi ? global.CNXApi.getToken() : (localStorage.getItem('pos_token') || '');
            fetch('/api/auth?action=check&_t=' + Date.now(), {
                credentials: 'include',
                headers: token ? { Authorization: 'Bearer ' + token } : {},
                cache: 'no-store'
            }).then((r) => r.json()).then((res) => {
                if (isLoggingIn) return;
                if (!res || res.authenticated !== true) {
                    if (global.CNXAuthGuard) global.CNXAuthGuard.clearSession();
                } else if (res.user && getSafeRedirectParam()) {
                    global.location.replace(resolveTarget(res.user));
                }
            }).catch(() => {});
        }
    }

    document.addEventListener('keydown', function (e) {
        const panePin = $('tab-pane-pin');
        if (panePin && panePin.classList.contains('active')) {
            if (e.key >= '0' && e.key <= '9') pressPin(e.key);
            else if (e.key === 'Backspace') backspacePin();
            else if (e.key === 'Escape' || e.key === 'Delete') clearPin();
        }
    });

    global.switchLoginTab = switchLoginTab;
    global.pressPin = pressPin;
    global.clearPin = clearPin;
    global.backspacePin = backspacePin;
    global.handlePassLogin = handlePassLogin;
    global.startFaceScan = startFaceScan;

    initSslLinks();
    initSessionState();
})(window);
