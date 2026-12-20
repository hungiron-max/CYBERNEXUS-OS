// CyberNexus Staff Unified Mobile App (Apple HIG — 3 Roles + Offline AI 128D FaceID)
(function () {
  'use strict';
  const $ = (id) => document.getElementById(id);

  let currentUser = null;
  let activeRole = 'waiter'; // waiter | cashier | kitchen
  let activeTab = 'main';
  let sslMeta = null;
  let storeBankMeta = null;

  // Push & Bell
  let bellEnabled = localStorage.getItem('cn_staff_bell') !== '0';
  let vapidPublicKey = '';
  let swReg = null;
  let pushSubscribed = false;
  let knownAlertIds = new Set();
  let pollTimer = null;

  // Offline AI 128D FaceID Engine
  let aiReady = false;
  let aiLoading = false;
  let faceEnrolled = false;
  let nextPunchMode = 'checkin';
  let camStream = null;
  let camTimer = null;
  let prevLuma = null;
  let motionAccum = 0;
  let livenessOk = false;
  let autoSubmitted = false;
  let enrollAngles = [];
  let enrollInProgress = false;

  // Cashier & Kitchen state
  let cashierOrders = [];
  let cashierFilter = 'unpaid';
  let selectedPayOrder = null;
  let selectedPayMethod = 'cash';
  let kitchenTickets = [];
  let menuItems = [];

  function escapeHtml(s) {
    return String(s || '').replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
  }

  function fmtMoney(v) {
    return (Math.round(Number(v || 0))).toLocaleString('vi-VN') + ' đ';
  }

  function haptic(pattern) {
    try { if (navigator.vibrate) navigator.vibrate(pattern || 25); } catch (_) {}
  }

  function authHeaders(extra) {
    const token = localStorage.getItem('pos_token') || '';
    return Object.assign(token ? { Authorization: 'Bearer ' + token } : {}, extra || {});
  }

  function isIOS() {
    return /iPad|iPhone|iPod/.test(navigator.userAgent) ||
      (navigator.platform === 'MacIntel' && navigator.maxTouchPoints > 1);
  }

  function isStandalone() {
    return window.matchMedia('(display-mode: standalone)').matches || window.navigator.standalone === true;
  }

  function showToast(msg, isErr) {
    const t = $('cn-toast');
    if (!t) return;
    t.textContent = msg;
    t.className = 'cn-toast show' + (isErr ? ' err' : '');
    clearTimeout(t._tm);
    t._tm = setTimeout(() => t.classList.remove('show'), 3200);
  }

  // ===== 1. FAST 2D CANVAS FACEID ENGINE (0ms WebGL-free, iPhone Safari rock-solid) =====
  async function ensureAiModels() { return true; }

  async function extractFaceDescriptor(videoEl, canvasEl) {
    if (!videoEl || !canvasEl || !videoEl.videoWidth || !videoEl.videoHeight) return null;
    const ctx = canvasEl.getContext('2d', { willReadFrequently: true });
    const size = Math.min(videoEl.videoWidth, videoEl.videoHeight);
    const sx = (videoEl.videoWidth - size) / 2;
    const sy = (videoEl.videoHeight - size) / 2;
    ctx.drawImage(videoEl, sx, sy, size, size, 0, 0, 96, 96);
    const imgData = ctx.getImageData(0, 0, 96, 96).data;

    // 128-dim Z-score normalized luminance (8x8) + horizontal gradient (8x8) trên vùng mặt trung tâm
    const desc = [];
    const lumaGrid = new Float32Array(64);
    for (let gy = 0; gy < 8; gy++) {
      for (let gx = 0; gx < 8; gx++) {
        let sum = 0, cnt = 0;
        const y0 = 16 + gy * 8, x0 = 16 + gx * 8;
        for (let y = y0; y < y0 + 8; y++) {
          for (let x = x0; x < x0 + 8; x++) {
            const idx = (y * 96 + x) * 4;
            sum += 0.299 * imgData[idx] + 0.587 * imgData[idx + 1] + 0.114 * imgData[idx + 2];
            cnt++;
          }
        }
        lumaGrid[gy * 8 + gx] = sum / cnt;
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
    const photoBase64 = canvasEl.toDataURL('image/jpeg', 0.84);
    return { descriptor: desc, modelVersion: 'legacy', lumaGrid, photoBase64 };
  }

  // ===== 2. LOGIN (FACEID REQUIRED + PIN FIRST-TIME ENROLL) =====
  let pinValue = '';
  let pinSubmitting = false;

  function renderPinDots() {
    document.querySelectorAll('#pin-dots .pin-dot').forEach((d, i) => d.classList.toggle('filled', i < pinValue.length));
  }

  window.pinInput = function (digit) {
    if (pinSubmitting || pinValue.length >= 6) return;
    haptic(12);
    $('login-err').classList.add('hidden');
    pinValue += String(digit);
    renderPinDots();
    if (pinValue.length === 6) setTimeout(() => window.submitPinLogin(), 100);
  };
  window.pinBack = function () {
    if (pinSubmitting || !pinValue.length) return;
    haptic(10);
    pinValue = pinValue.slice(0, -1);
    renderPinDots();
  };
  window.pinClear = function () {
    if (pinSubmitting) return;
    pinValue = '';
    renderPinDots();
    $('login-err').classList.add('hidden');
  };

  window.submitPinLogin = async function () {
    const err = $('login-err');
    if (pinValue.length !== 6) {
      err.textContent = 'Vui lòng nhập đủ 6 chữ số mã PIN.';
      err.classList.remove('hidden');
      return;
    }
    pinSubmitting = true;
    err.classList.add('hidden');
    const btn = $('btn-login');
    btn.disabled = true;
    btn.innerHTML = '<i class="fas fa-spinner fa-spin"></i> Đang kiểm tra...';
    try {
      let devId = localStorage.getItem('cn_staff_device_uuid') || '';
      if (!devId) {
        devId = (window.crypto && crypto.randomUUID) ? crypto.randomUUID() : ('dev_' + Date.now() + '_' + Math.random().toString(36).slice(2, 10));
        localStorage.setItem('cn_staff_device_uuid', devId);
      }
      const ua = navigator.userAgent || '';
      const devLabel = /iPhone|iPad/i.test(ua) ? 'iPhone/iPad' : (/Android/i.test(ua) ? 'Android Mobile' : 'Trình duyệt POS');
      const r = await fetch('/api/auth?action=pin_login', {
        method: 'POST',
        credentials: 'include',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ pin_code: pinValue, mobile_staff: '1', device_uuid: devId, device_label: devLabel })
      });
      const j = await r.json();
      if (r.ok && j && (j.success || j.authenticated) && j.user) {
        if (j.token) localStorage.setItem('pos_token', j.token);
        localStorage.setItem('pos_user', JSON.stringify(j.user));
        pinValue = '';
        renderPinDots();
        haptic([25, 40, 35]);
        enterApp(j.user, true);
      } else {
        pinValue = '';
        renderPinDots();
        haptic([60, 40, 60]);
        err.textContent = (j && j.message) || 'Mã PIN không đúng.';
        err.classList.remove('hidden');
      }
    } catch (_) {
      err.textContent = 'Không kết nối được máy chủ quán.';
      err.classList.remove('hidden');
    } finally {
      pinSubmitting = false;
      btn.disabled = false;
      btn.innerHTML = '<i class="fas fa-key"></i> PIN';
    }
  };

  // Zero-tap Apple Face ID Login
  function stopAnyCamera() {
    if (camTimer) { clearInterval(camTimer); camTimer = null; }
    if (camStream) { camStream.getTracks().forEach((t) => t.stop()); camStream = null; }
  }

  window.openLoginFaceId = async function () {
    stopAnyCamera();
    $('staff-pin-form').classList.add('hidden');
    $('staff-face-login-box').classList.remove('hidden');
    $('login-err').classList.add('hidden');
    const st = $('login-face-status');
    $('login-face-stage').className = 'face-stage scanning';
    livenessOk = false;
    lastCenteredFrame = null;
    motionAccum = 0;
    prevLuma = null;
    autoSubmitted = false;

    if (!navigator.mediaDevices || !navigator.mediaDevices.getUserMedia) {
      st.className = 'face-status err';
      st.textContent = 'Cần mở qua HTTPS :8443 để dùng Camera FaceID!';
      return;
    }
    await ensureAiModels(st);
    st.className = 'face-status';
    st.textContent = 'Đang mở camera trước...';
    try {
      camStream = await navigator.mediaDevices.getUserMedia({
        video: { facingMode: 'user' },
        audio: false
      });
      $('login-face-video').srcObject = camStream;
      st.textContent = 'Cử động nhẹ đầu hoặc chớp mắt để xác nhận người thật...';
      camTimer = setInterval(loginAutoScanTick, 250);
    } catch (e) {
      st.className = 'face-status err';
      st.textContent = 'Không mở được camera: ' + (e.message || 'Cần cấp quyền Camera');
    }
  };

  window.closeLoginFaceId = function () {
    stopAnyCamera();
    $('staff-face-login-box').classList.add('hidden');
    $('staff-pin-form').classList.remove('hidden');
  };

  async function loginAutoScanTick() {
    if (autoSubmitted) return;
    const frame = await extractFaceDescriptor($('login-face-video'), $('login-face-canvas'));
    if (!frame) return;
    const st = $('login-face-status');
    if (frame.noFace) {
      st.className = 'face-status';
      st.textContent = 'Đưa khuôn mặt vào giữa vòng tròn...';
      return;
    }
    if (prevLuma) {
      let diff = 0;
      for (let i = 0; i < 64; i++) diff += Math.abs(frame.lumaGrid[i] - prevLuma[i]);
      diff /= 64;
      if (diff > 2.0 && diff < 45) motionAccum += diff;
      if (motionAccum >= 7.0) livenessOk = true;
    }
    prevLuma = frame.lumaGrid;
    if (!livenessOk) {
      st.className = 'face-status';
      st.textContent = 'Đã thấy khuôn mặt — cử động nhẹ đầu hoặc chớp mắt...';
      return;
    }
    if ($('btn-do-face-login')) $('btn-do-face-login').disabled = false;
    window.submitFaceIdLogin(frame);
  }

  window.submitFaceIdLogin = async function (prefetchedFrame) {
    if (autoSubmitted) return;
    const frame = prefetchedFrame || await extractFaceDescriptor($('login-face-video'), $('login-face-canvas'));
    if (!frame || frame.noFace) return;
    const st = $('login-face-status');
    autoSubmitted = true;
    $('login-face-stage').className = 'face-stage live-ok';
    st.className = 'face-status ok';
    st.textContent = 'Đang xác thực FaceID AI...';
    try {
      let devId = localStorage.getItem('cn_staff_device_uuid') || '';
      if (!devId) {
        devId = (window.crypto && crypto.randomUUID) ? crypto.randomUUID() : ('dev_' + Date.now() + '_' + Math.random().toString(36).slice(2, 10));
        localStorage.setItem('cn_staff_device_uuid', devId);
      }
      const ua = navigator.userAgent || '';
      const devLabel = /iPhone|iPad/i.test(ua) ? 'iPhone/iPad' : (/Android/i.test(ua) ? 'Android Mobile' : 'Trình duyệt POS');
      const r = await fetch('/api/mobile_faceid/login', {
        method: 'POST',
        credentials: 'include',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({
          descriptor: frame.descriptor,
          model_version: frame.modelVersion,
          liveness_passed: true,
          photo_base64: frame.photoBase64,
          device_uuid: devId,
          device_label: devLabel
        })
      });
      const j = await r.json();
      if (r.ok && j && j.success && j.user) {
        haptic([20, 40, 40]);
        st.className = 'face-status ok';
        st.textContent = '✅ ' + (j.message || 'Đăng nhập & Chấm công thành công!');
        window.testStaffBell();
        stopAnyCamera();
        if (j.token) localStorage.setItem('pos_token', j.token);
        localStorage.setItem('pos_user', JSON.stringify(j.user));
        setTimeout(() => {
          $('staff-face-login-box').classList.add('hidden');
          $('staff-pin-form').classList.remove('hidden');
          let fromPin = false;
          try {
            fromPin = sessionStorage.getItem('cn_from_pin_login') === '1';
            sessionStorage.removeItem('cn_from_pin_login');
          } catch (_) {}
          enterApp(j.user, fromPin);
        }, 700);
      } else {
        haptic([50, 40, 50]);
        st.className = 'face-status err';
        st.textContent = (j && j.message) || 'Không nhận diện được. Bấm "Dùng PIN" nếu bạn chưa tạo mẫu!';
        setTimeout(() => { autoSubmitted = false; motionAccum = 0; livenessOk = false; $('login-face-stage').className = 'face-stage scanning'; }, 1800);
      }
    } catch (_) {
      st.className = 'face-status err';
      st.textContent = 'Lỗi kết nối máy chủ.';
      setTimeout(() => { autoSubmitted = false; }, 1800);
    }
  };

  // ===== 3. DYNAMIC ROLE SHELL (WAITER / CASHIER / KITCHEN / ADMIN) =====
  function getTabsForRole(role) {
    if (role === 'cashier') {
      return [
        { id: 'cashier_pay', icon: 'fa-cash-register', label: 'Thu tiền' },
        { id: 'cashier_shift', icon: 'fa-wallet', label: 'Ca & Két' },
        { id: 'faceid', icon: 'fa-face-smile', label: 'FaceID' },
        { id: 'alerts', icon: 'fa-bell', label: 'Chuông', badge: true },
        { id: 'account', icon: 'fa-user', label: 'Tôi' }
      ];
    }
    if (role === 'kitchen') {
      return [
        { id: 'kitchen_kds', icon: 'fa-fire-burner', label: 'Đang làm', kdsBadge: true },
        { id: 'kitchen_86', icon: 'fa-toggle-on', label: 'Hết món' },
        { id: 'faceid', icon: 'fa-face-smile', label: 'FaceID' },
        { id: 'account', icon: 'fa-user', label: 'Tôi' }
      ];
    }
    return [
      { id: 'order', icon: 'fa-border-all', label: 'Phục vụ' },
      { id: 'faceid', icon: 'fa-face-smile', label: 'FaceID' },
      { id: 'alerts', icon: 'fa-bell', label: 'Chuông', badge: true },
      { id: 'qr', icon: 'fa-qrcode', label: 'QR Khách' },
      { id: 'account', icon: 'fa-user', label: 'Tôi' }
    ];
  }

  function renderRoleBottomNav() {
    const tabs = getTabsForRole(activeRole);
    const nav = $('app-bnav');
    nav.style.gridTemplateColumns = 'repeat(' + tabs.length + ', 1fr)';
    nav.innerHTML = tabs.map((t) =>
      '<button type="button" class="bnav-btn" data-tab="' + t.id + '" onclick="switchTab(\'' + t.id + '\')">' +
      '<i class="fas ' + t.icon + '"></i><span>' + t.label + '</span>' +
      (t.badge ? '<span id="alerts-badge" class="bnav-badge hidden">0</span>' : '') +
      (t.kdsBadge ? '<span id="kds-badge" class="bnav-badge hidden">0</span>' : '') +
      '</button>'
    ).join('');
  }

  window.switchAdminWorkspace = function (role) {
    activeRole = role;
    document.querySelectorAll('#admin-role-switcher button').forEach((b) => {
      b.classList.toggle('active', b.getAttribute('data-role') === role);
    });
    renderRoleBottomNav();
    const firstTab = getTabsForRole(role)[0].id;
    switchTab(firstTab);
  };

  function enterApp(user, fromPinLogin) {
    currentUser = user;
    stopAnyCamera();
    $('view-login').classList.add('hidden');
    $('view-app').classList.remove('hidden');
    const resetIfr = $('order-iframe');
    if (resetIfr) resetIfr.src = '/order?embedded=1&_t=' + Date.now();

    const disp = user.full_name || user.fullname || user.username || 'Nhân viên';
    const roleRaw = (user.role || 'waiter').toLowerCase();
    $('app-staff-name').textContent = disp;
    $('acc-fullname').textContent = disp;
    $('acc-role').textContent = roleRaw.toUpperCase();

    const isAdmin = (roleRaw === 'admin' || roleRaw === 'super_admin');
    if (isAdmin && window.innerWidth <= 768 && !location.search.includes('stay=1')) {
      location.replace('/admin_mobile');
      return;
    }
    $('admin-role-switcher').classList.toggle('hidden', !isAdmin);

    activeRole = (roleRaw === 'cashier' || roleRaw === 'kitchen') ? roleRaw : 'waiter';
    renderRoleBottomNav();
    if (isAdmin) {
      document.querySelectorAll('#admin-role-switcher button').forEach((b) => {
        b.classList.toggle('active', b.getAttribute('data-role') === activeRole);
      });
    }

    initPushAndBell();

    const defaultTab = getTabsForRole(activeRole)[0].id;
    switchTab(defaultTab);

    loadFaceStatus().then(() => {
      if (fromPinLogin && !faceEnrolled) {
        switchTab('faceid');
        showToast('Hãy tạo mẫu FaceID 3 góc để lần sau quét 1 chạm!');
        startEnrollWizard();
      }
    });

    if (pollTimer) clearInterval(pollTimer);
    pollAllActive();
    pollTimer = setInterval(pollAllActive, 4000);
  }

  window.switchTab = function (tab) {
    activeTab = tab;
    haptic(10);
    document.querySelectorAll('#app-bnav .bnav-btn').forEach((b) => {
      b.classList.toggle('active', b.getAttribute('data-tab') === tab);
    });
    ['order', 'cashier_pay', 'cashier_shift', 'kitchen_kds', 'kitchen_86', 'faceid', 'alerts', 'qr', 'account'].forEach((id) => {
      const el = $('pane-' + id);
      if (el) el.classList.toggle('hidden', id !== tab);
    });
    if (tab !== 'faceid') stopAnyCamera();
    if (tab === 'order') {
      const ifr = $('order-iframe');
      if (ifr) {
        let curHref = '';
        try { curHref = ifr.contentWindow ? String(ifr.contentWindow.location.href || '') : ''; } catch (_) {}
        const needLoad = !ifr.src || ifr.src === 'about:blank' || ifr.src.indexOf('/login') !== -1
          || curHref.indexOf('/login') !== -1 || curHref.indexOf('index.html') !== -1 || curHref.indexOf('need_login') !== -1;
        if (needLoad) ifr.src = '/order?embedded=1&_t=' + Date.now();
      }
    }
    if (tab === 'cashier_pay' || tab === 'cashier_shift') loadCashierOverview();
    if (tab === 'kitchen_kds') loadKitchenTickets();
    if (tab === 'kitchen_86') loadKitchenMenu86();
    if (tab === 'faceid') loadFaceStatus();
    if (tab === 'alerts') pollAlerts();
    if (tab === 'qr') renderGuestQr();
    if (tab === 'account') loadFaceStatus();
  };

  window.refreshActiveTab = function () {
    haptic(15);
    if (activeTab === 'order') {
      const ifr = $('order-iframe');
      if (ifr && ifr.contentWindow) ifr.contentWindow.location.reload();
    } else if (activeTab === 'cashier_pay' || activeTab === 'cashier_shift') loadCashierOverview();
    else if (activeTab === 'kitchen_kds') loadKitchenTickets();
    else if (activeTab === 'kitchen_86') loadKitchenMenu86();
    else if (activeTab === 'faceid') loadFaceStatus();
    else if (activeTab === 'alerts') pollAlerts();
  };

  function pollAllActive() {
    if (activeRole === 'kitchen') loadKitchenTickets(true);
    else pollAlerts();
    if (activeTab === 'cashier_pay' || activeTab === 'cashier_shift') loadCashierOverview(true);
  }

  // ===== 4. CASHIER WORKSPACE (APPLE PAY BOTTOM SHEET + VIETQR) =====
  window.setCashierFilter = function (f) {
    cashierFilter = f;
    document.querySelectorAll('#cashier-seg button').forEach((b) => b.classList.toggle('active', b.getAttribute('data-f') === f));
    renderCashierList();
  };

  async function loadCashierOverview(silent) {
    try {
      const r = await fetch('/api/staff_mobile/cashier_overview', { credentials: 'include', headers: authHeaders(), cache: 'no-store' });
      if (!r.ok) return;
      const j = await r.json();
      cashierOrders = Array.isArray(j.orders) ? j.orders : [];
      renderCashierList();
      if (j.summary) {
        $('cs-sum-total').textContent = fmtMoney(j.summary.paid_total);
        $('cs-sum-cash').textContent = fmtMoney(j.summary.cash_total);
        $('cs-sum-transfer').textContent = fmtMoney(j.summary.transfer_total);
        $('cs-sum-count').textContent = String(j.summary.paid_count || 0) + ' đơn';
      }
    } catch (_) {
      if (!silent) showToast('Không tải được danh sách thu tiền', true);
    }
  }

  function renderCashierList() {
    const wrap = $('cashier-orders-list');
    if (!wrap) return;
    const list = cashierFilter === 'unpaid'
      ? cashierOrders.filter((o) => o.payment_status !== 'paid')
      : cashierOrders;
    if (!list.length) {
      wrap.innerHTML = '<div class="apple-card" style="text-align:center;color:var(--muted);padding:28px 14px;">Không có bàn chờ thanh toán.</div>';
      return;
    }
    wrap.innerHTML = list.map((o) => {
      const paid = o.payment_status === 'paid';
      const badge = paid
        ? '<span class="pill-tag green">Đã TT</span>'
        : '<span class="pill-tag amber">Chờ thu tiền</span>';
      return '<div class="apple-card tap-card" onclick="openCashierPaySheet(' + o.id + ')">' +
        '<div style="display:flex;justify-content:space-between;align-items:center;margin-bottom:6px;">' +
        '<div style="font-weight:800;font-size:15px;color:#fff;">' + escapeHtml(o.table_code) + ' <span style="font-size:11.5px;color:var(--muted);font-weight:600;">#' + escapeHtml(o.order_code) + '</span></div>' +
        badge + '</div>' +
        '<div style="display:flex;justify-content:space-between;align-items:center;">' +
        '<div style="font-size:12.5px;color:var(--muted);">' + (o.item_count || 0) + ' món • ' + escapeHtml((o.created_at || '').slice(11, 16)) + '</div>' +
        '<div style="font-size:16px;font-weight:900;color:#5eead4;font-family:ui-monospace,monospace;">' + fmtMoney(o.total_amount) + '</div>' +
        '</div></div>';
    }).join('');
  }

  let mobOnlinePlat = 'GrabFood';
  let mobOnlineCart = {};
  let mobOnlineCatalog = [];

  window.openMobileOnlineSheet = async function () {
    mobOnlineCart = {};
    const wrap = $('mob-ol-products');
    if (wrap && !mobOnlineCatalog.length) {
      try {
        const r = await fetch('/api/products?action=list', { headers: authHeaders(), cache: 'no-store' });
        const j = await r.json();
        const rows = Array.isArray(j.data) ? j.data : (Array.isArray(j.products) ? j.products : []);
        mobOnlineCatalog = rows.filter((p) => Number(p.is_available !== 0));
      } catch (_) {}
    }
    if (wrap) {
      wrap.innerHTML = mobOnlineCatalog.slice(0, 40).map((p) =>
        '<div style="display:flex;align-items:center;justify-content:space-between;padding:7px 2px;border-bottom:0.5px solid var(--line);font-size:13px;">' +
        '<div style="min-width:0;flex:1;"><div style="font-weight:700;white-space:nowrap;overflow:hidden;text-overflow:ellipsis;">' + escapeHtml(p.name) + '</div>' +
        '<div style="font-size:11.5px;color:var(--muted);">' + fmtMoney(p.price) + '</div></div>' +
        '<div style="display:flex;align-items:center;gap:6px;">' +
        '<button type="button" onclick="chgMobOlQty(' + p.id + ',-1)" style="width:26px;height:26px;border-radius:8px;border:1px solid var(--line);background:var(--panel);font-weight:800;">-</button>' +
        '<span id="mob-ol-q-' + p.id + '" style="min-width:16px;text-align:center;font-weight:800;">0</span>' +
        '<button type="button" onclick="chgMobOlQty(' + p.id + ',1)" style="width:26px;height:26px;border-radius:8px;border:0;background:var(--accent-dk);color:#fff;font-weight:800;">+</button>' +
        '</div></div>'
      ).join('') || '<div style="color:var(--muted);font-size:12px;padding:10px;">Không tải được thực đơn</div>';
    }
    $('cashier-online-sheet').classList.add('open');
  };
  window.closeMobileOnlineSheet = function () { $('cashier-online-sheet').classList.remove('open'); };
  window.selectMobOnlinePlat = function (plat, btn) {
    mobOnlinePlat = plat;
    document.querySelectorAll('#mob-ol-plats button').forEach((b) => b.classList.toggle('active', b === btn));
  };
  window.chgMobOlQty = function (pid, delta) {
    mobOnlineCart[pid] = Math.max(0, (mobOnlineCart[pid] || 0) + delta);
    const el = $('mob-ol-q-' + pid);
    if (el) el.textContent = String(mobOnlineCart[pid]);
  };
  window.submitMobileOnlineOrder = async function () {
    const items = Object.keys(mobOnlineCart).filter((k) => mobOnlineCart[k] > 0).map((k) => {
      const p = mobOnlineCatalog.find((x) => Number(x.id) === Number(k));
      return p ? { product_id: p.id, product_name: p.name, quantity: mobOnlineCart[k], unit_price: Number(p.price || 0) } : null;
    }).filter(Boolean);
    if (!items.length) { showToast('Vui lòng chọn ít nhất 1 món', true); return; }
    const chMap = { GrabFood: 'grab', ShopeeFood: 'shopee', BeFood: 'be' };
    const ext = ($('mob-ol-code') ? $('mob-ol-code').value : '').trim();
    const note = ($('mob-ol-note') ? $('mob-ol-note').value : '').trim();
    const label = '[' + mobOnlinePlat + ']' + (ext ? ' #' + ext : '') + (note ? ' · ' + note : '');
    try {
      const r = await fetch('/api/orders?action=create', {
        method: 'POST',
        credentials: 'include',
        headers: authHeaders({ 'Content-Type': 'application/json' }),
        body: JSON.stringify({
          table_code: 'ONLINE',
          order_type: 'online',
          order_channel: chMap[mobOnlinePlat] || 'online',
          customer_name: label,
          note: note || ('Đơn sàn ' + mobOnlinePlat),
          items: items
        })
      });
      const j = await r.json();
      if (r.ok && j && j.success) {
        closeMobileOnlineSheet();
        showToast('🚀 Đã tạo đơn ' + mobOnlinePlat + ' & gửi Bếp!');
        loadCashierOverview();
      } else {
        showToast((j && j.message) || 'Không tạo được đơn sàn', true);
      }
    } catch (_) {
      showToast('Lỗi kết nối máy chủ', true);
    }
  };

  window.openCashierPaySheet = function (orderId) {
    const o = cashierOrders.find((x) => x.id === orderId);
    if (!o) return;
    selectedPayOrder = o;
    selectedPayMethod = 'cash';
    haptic(15);
    $('pay-sheet-title').textContent = o.table_code + ' • #' + o.order_code;
    $('pay-sheet-total').textContent = fmtMoney(o.total_amount);
    const items = Array.isArray(o.items) ? o.items : [];
    $('pay-sheet-items').innerHTML = items.map((it) =>
      '<div style="display:flex;justify-content:space-between;padding:6px 0;border-bottom:1px solid rgba(255,255,255,.06);font-size:13px;">' +
      '<span><b>' + it.quantity + 'x</b> ' + escapeHtml(it.product_name) + '</span>' +
      '<span style="font-family:ui-monospace,monospace;color:#cbd5e1;">' + fmtMoney(it.subtotal) + '</span></div>'
    ).join('') || '<div style="color:var(--muted);font-size:12px;">Chưa có món.</div>';
    window.selectPayMethod('cash');
    $('cashier-pay-sheet').classList.add('open');
  };

  window.closeCashierPaySheet = function () {
    $('cashier-pay-sheet').classList.remove('open');
    selectedPayOrder = null;
  };

  window.selectPayMethod = function (m) {
    selectedPayMethod = m;
    $('pm-cash').classList.toggle('active', m === 'cash');
    $('pm-transfer').classList.toggle('active', m === 'transfer');
    const qrWrap = $('pay-vietqr-wrap');
    if (m === 'transfer' && selectedPayOrder && storeBankMeta && storeBankMeta.bank_id && storeBankMeta.bank_account) {
      const amt = Math.round(Number(selectedPayOrder.total_amount || 0));
      const addInfo = encodeURIComponent('TT ' + selectedPayOrder.table_code + ' ' + selectedPayOrder.order_code);
      const url = 'https://img.vietqr.io/image/' + encodeURIComponent(storeBankMeta.bank_id) + '-' + encodeURIComponent(storeBankMeta.bank_account) + '-compact2.png?amount=' + amt + '&addInfo=' + addInfo + '&accountName=' + encodeURIComponent(storeBankMeta.bank_owner || '');
      $('pay-vietqr-img').src = url;
      qrWrap.classList.remove('hidden');
    } else {
      qrWrap.classList.add('hidden');
    }
  };

  window.confirmCashierPay = async function () {
    if (!selectedPayOrder) return;
    const btn = $('btn-confirm-pay');
    btn.disabled = true;
    btn.textContent = 'Đang xử lý thanh toán...';
    try {
      const r = await fetch('/api/orders?action=pay_order', {
        method: 'POST',
        credentials: 'include',
        headers: authHeaders({ 'Content-Type': 'application/json' }),
        body: JSON.stringify({
          order_id: selectedPayOrder.id,
          payment_method: selectedPayMethod,
          cash_received: selectedPayOrder.total_amount
        })
      });
      const j = await r.json();
      if (r.ok && j && j.success) {
        haptic([25, 40, 35]);
        showToast('✅ Đã thu tiền ' + fmtMoney(selectedPayOrder.total_amount) + '!');
        window.closeCashierPaySheet();
        loadCashierOverview();
      } else {
        showToast((j && j.message) || 'Lỗi thanh toán', true);
      }
    } catch (_) {
      showToast('Lỗi kết nối máy chủ', true);
    } finally {
      btn.disabled = false;
      btn.innerHTML = '<i class="fas fa-check-circle"></i> Xác nhận Thu tiền';
    }
  };

  // ===== 5. KITCHEN WORKSPACE (APPLE KDS TICKET CARDS + 86 MENU TOGGLES) =====
  async function loadKitchenTickets(silent) {
    try {
      const r = await fetch('/api/orders?action=kitchen_tickets', { credentials: 'include', headers: authHeaders(), cache: 'no-store' });
      if (!r.ok) return;
      const j = await r.json();
      const raw = (j && Array.isArray(j.data)) ? j.data : ((j && Array.isArray(j.tickets)) ? j.tickets : []);
      kitchenTickets = raw.filter((t) => (t.kitchen_status || 'pending') !== 'ready' && t.status !== 'completed' && t.status !== 'cancelled');
      const kb = $('kds-badge');
      if (kb) {
        if (kitchenTickets.length > 0) { kb.textContent = String(kitchenTickets.length); kb.classList.remove('hidden'); }
        else kb.classList.add('hidden');
      }
      renderKitchenTickets();
    } catch (_) {
      if (!silent) showToast('Không tải được phiếu bếp', true);
    }
  }

  function renderKitchenTickets() {
    const wrap = $('kds-tickets-list');
    if (!wrap) return;
    if (!kitchenTickets.length) {
      wrap.innerHTML = '<div class="apple-card" style="text-align:center;color:var(--muted);padding:34px 16px;"><div style="font-size:32px;margin-bottom:8px;">✨</div>Hiện chưa có đơn chờ pha chế / nấu.</div>';
      return;
    }
    wrap.innerHTML = kitchenTickets.map((t) => {
      const mins = Number(t.elapsed_minutes || 0);
      const isRush = Number(t.rush_count || 0) > 0;
      const slaClass = (isRush || mins >= 10) ? 'sla-red' : (mins >= 5 ? 'sla-amber' : 'sla-green');
      const items = Array.isArray(t.items) ? t.items : [];
      const itemsHtml = items.map((it) => {
        const itSt = String(it.item_status || t.kitchen_status || 'pending').toLowerCase();
        const isDone = itSt === 'ready' || itSt === 'served';
        const actionHtml = itSt === 'served'
          ? '<span class="pill-tag green">✓ Đã bưng</span>'
          : (itSt === 'ready'
            ? '<span class="pill-tag green">✓ Đã xong</span>'
            : '<button type="button" onclick="markKitchenItemReady(' + Number(it.id) + ', this)" style="border:0;background:rgba(16,185,129,.22);color:#34d399;padding:6px 10px;border-radius:10px;font-size:12px;font-weight:800;cursor:pointer;flex-shrink:0;">✓ Xong</button>');
        return '<div class="kds-item-row' + (isDone ? ' done' : '') + '">' +
          '<span class="kds-qty">' + it.quantity + '×</span>' +
          '<div style="flex:1;min-width:0;"><div style="font-weight:700;font-size:15px;">' + escapeHtml(it.product_name) + '</div>' +
          (it.note ? '<div style="font-size:12px;color:#fcd34d;margin-top:2px;">📝 ' + escapeHtml(it.note) + '</div>' : '') +
          '</div>' + actionHtml + '</div>';
      }).join('');
      return '<div class="apple-card kds-ticket ' + slaClass + '">' +
        '<div style="display:flex;justify-content:space-between;align-items:center;margin-bottom:10px;">' +
        '<div><div style="font-size:17px;font-weight:900;">' + escapeHtml(t.table_code || 'Bàn') + '</div>' +
        '<div style="font-size:11.5px;color:var(--muted);">#' + escapeHtml(t.order_code || t.id) + '</div></div>' +
        '<div style="display:flex;gap:6px;align-items:center;">' +
        (isRush ? '<span class="pill-tag red">🔥 HỐI</span>' : '') +
        '<span class="pill-tag ' + (mins >= 10 ? 'red' : (mins >= 5 ? 'amber' : 'green')) + '">' + mins + ' phút</span>' +
        '</div></div>' +
        '<div style="margin-bottom:12px;">' + itemsHtml + '</div>' +
        '<button type="button" class="btn-primary kds-done-btn" onclick="markKitchenOrderReady(' + t.id + ')"><i class="fas fa-check-double"></i> Xong cả bàn</button>' +
        '</div>';
    }).join('');
  }

  window.markKitchenItemReady = async function (itemId, btnEl) {
    haptic([18, 25]);
    if (btnEl) btnEl.disabled = true;
    try {
      const r = await fetch('/api/orders?action=update_item_status', {
        method: 'POST',
        credentials: 'include',
        headers: authHeaders({ 'Content-Type': 'application/json' }),
        body: JSON.stringify({ item_id: itemId, item_status: 'ready' })
      });
      const j = await r.json();
      if (r.ok && j && j.success) {
        showToast('🔔 Đã báo xong món này cho Phục vụ!');
        loadKitchenTickets(true);
      } else {
        if (btnEl) btnEl.disabled = false;
        showToast((j && j.message) || 'Không thể báo xong món', true);
      }
    } catch (_) {
      if (btnEl) btnEl.disabled = false;
      showToast('Lỗi kết nối máy chủ', true);
    }
  };

  window.markKitchenOrderReady = async function (orderId) {
    haptic([25, 30, 35]);
    try {
      const r = await fetch('/api/orders?action=kitchen_ready', {
        method: 'POST',
        credentials: 'include',
        headers: authHeaders({ 'Content-Type': 'application/json' }),
        body: JSON.stringify({ order_id: orderId })
      });
      const j = await r.json();
      if (r.ok && j && j.success) {
        showToast('🔔 Đã báo xong món cho Phục vụ!');
        loadKitchenTickets();
      } else {
        showToast((j && j.message) || 'Không thể báo xong món', true);
      }
    } catch (_) {
      showToast('Lỗi kết nối máy chủ', true);
    }
  };

  async function loadKitchenMenu86() {
    try {
      const r = await fetch('/api/staff_mobile/menu_availability', { credentials: 'include', headers: authHeaders(), cache: 'no-store' });
      if (!r.ok) return;
      const j = await r.json();
      menuItems = Array.isArray(j.data) ? j.data : [];
      renderKitchenMenu86();
    } catch (_) {}
  }

  window.renderKitchenMenu86 = function () {
    const q = (($('kds-86-search') && $('kds-86-search').value) || '').trim().toLowerCase();
    const wrap = $('kds-86-list');
    if (!wrap) return;
    const filtered = menuItems.filter((p) => !q || (p.name || '').toLowerCase().includes(q) || (p.category_name || '').toLowerCase().includes(q));
    wrap.innerHTML = filtered.map((p) => {
      const avail = (p.status || 'active') === 'active';
      return '<div class="apple-card" style="display:flex;justify-content:space-between;align-items:center;padding:12px 14px;margin-bottom:8px;">' +
        '<div><div style="font-weight:700;font-size:14px;color:' + (avail ? '#fff' : '#94a3b8') + ';' + (avail ? '' : 'text-decoration:line-through;') + '">' + escapeHtml(p.name) + '</div>' +
        '<div style="font-size:11.5px;color:var(--muted);">' + escapeHtml(p.category_name) + ' • ' + (avail ? 'Đang bán' : 'ĐÃ BÁO HẾT') + '</div></div>' +
        '<label class="ios-switch"><input type="checkbox" ' + (avail ? 'checked' : '') + ' onchange="toggleProductSoldOut(' + p.id + ', this.checked)"><span class="ios-slider"></span></label>' +
        '</div>';
    }).join('') || '<div class="apple-card" style="text-align:center;color:var(--muted);">Không tìm thấy món.</div>';
  };

  window.toggleProductSoldOut = async function (pid, avail) {
    haptic(15);
    try {
      const r = await fetch('/api/staff_mobile/toggle_soldout', {
        method: 'POST',
        credentials: 'include',
        headers: authHeaders({ 'Content-Type': 'application/json' }),
        body: JSON.stringify({ product_id: pid, available: avail })
      });
      const j = await r.json();
      if (r.ok && j && j.success) {
        const it = menuItems.find((x) => x.id === pid);
        if (it) it.status = j.status;
        renderKitchenMenu86();
        showToast(j.message);
      }
    } catch (_) {}
  };

  // ===== 6. FACEID TAB (3-ANGLE ENROLLMENT WIZARD + TAN CA AUTO-LOGOUT) =====
  async function loadFaceStatus() {
    try {
      const r = await fetch('/api/mobile_faceid/status', { credentials: 'include', headers: authHeaders(), cache: 'no-store' });
      if (!r.ok) return;
      const j = await r.json();
      faceEnrolled = !!j.enrolled;
      $('btn-face-enroll').classList.toggle('hidden', faceEnrolled);
      $('acc-face-status').textContent = faceEnrolled ? 'Đã đăng ký mẫu AI' : 'Chưa đăng ký';
      $('acc-face-status').style.color = faceEnrolled ? '#5eead4' : '#fcd34d';

      const box = $('face-today-box');
      const btnPunch = $('btn-face-punch');
      if (j.today_attendance) {
        const a = j.today_attendance;
        if (a.check_out) {
          nextPunchMode = 'checkin';
          box.innerHTML = '<span style="color:#5eead4;font-weight:700;">✅ Đã tan ca:</span> Vào ' + escapeHtml(a.check_in) + ' • Ra ' + escapeHtml(a.check_out);
          if (btnPunch) btnPunch.innerHTML = '<i class="fas fa-fingerprint"></i> Vào ca';
        } else {
          nextPunchMode = 'checkout';
          box.innerHTML = '<span style="color:#4ade80;font-weight:700;">🟢 Đang trong ca</span> từ <b>' + escapeHtml(a.check_in) + '</b>';
          if (btnPunch) btnPunch.innerHTML = '<i class="fas fa-right-from-bracket"></i> Tan ca';
        }
      } else {
        nextPunchMode = 'checkin';
        box.innerHTML = '<span style="color:#fcd34d;font-weight:700;">⏳ Hôm nay chưa chấm công vào ca.</span>';
        if (btnPunch) btnPunch.innerHTML = '<i class="fas fa-fingerprint"></i> Vào ca';
      }
    } catch (_) {}
  }

  window.startEnrollWizard = function () {
    enrollInProgress = true;
    enrollAngles = [];
    $('btn-face-enroll').classList.remove('hidden');
    $('btn-face-enroll').innerHTML = '<i class="fas fa-camera"></i> Chụp góc 1/3 (Nhìn thẳng)';
    window.startFaceCamera();
  };

  window.reEnrollFaceFromAccount = function () {
    switchTab('faceid');
    window.startEnrollWizard();
  };

  window.startFaceCamera = async function () {
    stopAnyCamera();
    const st = $('face-status');
    if (!navigator.mediaDevices || !navigator.mediaDevices.getUserMedia) {
      st.className = 'face-status err';
      st.textContent = 'Cần mở qua HTTPS :8443 để cấp quyền Camera trước!';
      return;
    }
    await ensureAiModels(st);
    livenessOk = false;
    lastCenteredFrame = null;
    motionAccum = 0;
    prevLuma = null;
    $('face-stage').className = 'face-stage scanning';
    $('btn-face-punch').disabled = true;
    st.className = 'face-status';
    st.textContent = 'Đang mở camera trước...';
    try {
      camStream = await navigator.mediaDevices.getUserMedia({
        video: { facingMode: 'user' },
        audio: false
      });
      $('face-video').srcObject = camStream;
      st.textContent = enrollInProgress
        ? 'Bước 1/3: Nhìn thẳng vào vòng tròn rồi bấm nút "Chụp góc 1/3"'
        : 'Cử động nhẹ đầu hoặc chớp mắt để vòng tròn chuyển xanh lá...';
      camTimer = setInterval(faceTabLivenessTick, 250);
    } catch (e) {
      st.className = 'face-status err';
      st.textContent = 'Không mở được camera: ' + (e.message || 'Cần cấp quyền Camera');
    }
  };

  let lastCenteredFrame = null;

  async function faceTabLivenessTick() {
    if (enrollInProgress) return;
    const frame = await extractFaceDescriptor($('face-video'), $('face-canvas'));
    if (!frame || frame.noFace) return;
    if (prevLuma) {
      let diff = 0;
      for (let i = 0; i < 64; i++) diff += Math.abs(frame.lumaGrid[i] - prevLuma[i]);
      diff /= 64;
      if (diff > 2.0 && diff < 45) motionAccum += diff;
      if (motionAccum >= 7.0 && !livenessOk) {
        livenessOk = true;
        haptic(20);
        $('face-stage').className = 'face-stage live-ok';
        $('btn-face-punch').disabled = false;
        const st = $('face-status');
        st.className = 'face-status ok';
        st.textContent = '✅ Đã xác nhận người thật! Bấm nút bên dưới ngay.';
      }
      if (livenessOk && diff < 3.5) {
        lastCenteredFrame = frame;
      }
    }
    prevLuma = frame.lumaGrid;
  }

  window.submitFaceEnroll = async function () {
    if (!camStream) { window.startEnrollWizard(); return; }
    const st = $('face-status');
    const btn = $('btn-face-enroll');
    st.className = 'face-status';
    st.textContent = 'Đang trích xuất đặc trưng AI khuôn mặt...';
    const frame = await extractFaceDescriptor($('face-video'), $('face-canvas'));
    if (!frame || frame.noFace) {
      st.className = 'face-status err';
      st.textContent = 'Không tìm thấy khuôn mặt rõ nét — đưa mặt vào giữa vòng tròn nơi đủ sáng!';
      return;
    }
    haptic(20);
    enrollAngles.push({ descriptor: frame.descriptor, photo: frame.photoBase64, modelVersion: frame.modelVersion });

    if (enrollAngles.length === 1) {
      st.className = 'face-status ok';
      st.textContent = '✅ Đã lưu góc 1/3! Bước 2/3: Nghiêng nhẹ mặt sang TRÁI rồi bấm nút dưới.';
      btn.innerHTML = '<i class="fas fa-camera"></i> Chụp góc 2/3 (Nghiêng trái nhẹ)';
      return;
    }
    if (enrollAngles.length === 2) {
      st.className = 'face-status ok';
      st.textContent = '✅ Đã lưu góc 2/3! Bước 3/3: Nghiêng nhẹ mặt sang PHẢI rồi bấm nút dưới.';
      btn.innerHTML = '<i class="fas fa-camera"></i> Chụp góc 3/3 (Nghiêng phải nhẹ)';
      return;
    }

    st.textContent = 'Đang lưu bộ mẫu AI FaceID 3 góc...';
    btn.disabled = true;
    try {
      const r = await fetch('/api/mobile_faceid/enroll', {
        method: 'POST',
        credentials: 'include',
        headers: authHeaders({ 'Content-Type': 'application/json' }),
        body: JSON.stringify({
          descriptors: enrollAngles.map((x) => x.descriptor),
          model_version: enrollAngles[0].modelVersion,
          photo_base64: enrollAngles[0].photo
        })
      });
      const j = await r.json();
      if (r.ok && j.success) {
        haptic([25, 40, 40]);
        st.className = 'face-status ok';
        st.textContent = '✅ Đã lưu mẫu FaceID AI 3 góc thành công!';
        enrollInProgress = false;
        enrollAngles = [];
        faceEnrolled = true;
        btn.classList.add('hidden');
        stopAnyCamera();
        loadFaceStatus();
      } else {
        st.className = 'face-status err';
        st.textContent = (j && j.message) || 'Lỗi lưu mẫu khuôn mặt.';
      }
    } catch (_) {
      st.className = 'face-status err';
      st.textContent = 'Lỗi kết nối máy chủ.';
    } finally {
      btn.disabled = false;
    }
  };

  window.submitFacePunch = async function () {
    const liveFrame = await extractFaceDescriptor($('face-video'), $('face-canvas'));
    const frame = (liveFrame && !liveFrame.noFace) ? liveFrame : lastCenteredFrame;
    const st = $('face-status');
    if (!frame || frame.noFace) {
      st.className = 'face-status err';
      st.textContent = 'Không nhận diện được khuôn mặt rõ nét!';
      return;
    }
    st.className = 'face-status';
    st.textContent = 'Đang đối chiếu FaceID AI...';
    $('btn-face-punch').disabled = true;
    try {
      const r = await fetch('/api/mobile_faceid/punch', {
        method: 'POST',
        credentials: 'include',
        headers: authHeaders({ 'Content-Type': 'application/json' }),
        body: JSON.stringify({
          descriptor: frame.descriptor,
          model_version: frame.modelVersion,
          liveness_passed: livenessOk,
          photo_base64: frame.photoBase64,
          mode: nextPunchMode
        })
      });
      const j = await r.json();
      if (r.ok && j.success) {
        haptic([25, 40, 40]);
        st.className = 'face-status ok';
        st.textContent = '✅ ' + (j.message || 'Thành công!') + (j.similarity ? ' (' + j.similarity + '%)' : '');
        window.testStaffBell();
        stopAnyCamera();
        if (j.force_logout) {
          const ifr = $('order-iframe');
          if (ifr) ifr.src = 'about:blank';
          if (pollTimer) clearInterval(pollTimer);
          setTimeout(() => {
            localStorage.removeItem('pos_token');
            localStorage.removeItem('pos_user');
            location.reload();
          }, 1400);
        } else {
          loadFaceStatus();
        }
      } else {
        haptic([60, 40, 60]);
        if (j && (j.need_enroll || j.need_reenroll)) {
          $('btn-face-enroll').classList.remove('hidden');
        }
        st.className = 'face-status err';
        st.textContent = (j && j.message) || 'Chấm công thất bại.';
        $('btn-face-punch').disabled = false;
      }
    } catch (_) {
      st.className = 'face-status err';
      st.textContent = 'Lỗi kết nối máy chủ.';
      $('btn-face-punch').disabled = false;
    }
  };

  // ===== 7. BELL / WEB PUSH / QR / LOGOUT =====
  function urlBase64ToUint8Array(base64String) {
    const padding = '='.repeat((4 - (base64String.length % 4)) % 4);
    const base64 = (base64String + padding).replace(/-/g, '+').replace(/_/g, '/');
    const rawData = atob(base64);
    const out = new Uint8Array(rawData.length);
    for (let i = 0; i < rawData.length; ++i) out[i] = rawData.charCodeAt(i);
    return out;
  }

  async function initPushAndBell() {
    const hint = $('ios-pwa-hint');
    if (hint) hint.classList.toggle('hidden', !(isIOS() && !isStandalone()));
    try {
      const r = await fetch('/api/staff_mobile/vapid_key', { cache: 'no-store' });
      if (r.ok) { const j = await r.json(); if (j && j.publicKey) vapidPublicKey = j.publicKey; }
    } catch (_) {}
    if ('serviceWorker' in navigator && location.protocol === 'https:') {
      try {
        swReg = await navigator.serviceWorker.register('/staff-sw.js', { scope: '/' });
        await navigator.serviceWorker.ready;
        if ('PushManager' in window) {
          const sub = await swReg.pushManager.getSubscription();
          pushSubscribed = !!(sub && 'Notification' in window && Notification.permission === 'granted');
        }
      } catch (_) {}
    }
    renderBellState();
  }

  function renderBellState() {
    const pill = $('btn-bell-pill');
    const icon = $('bell-pill-icon');
    const lbl = $('bell-pill-label');
    const btn = $('btn-push-toggle');
    const btnTest = $('btn-push-test');
    const txt = $('push-status-txt');
    const notifGranted = ('Notification' in window) && Notification.permission === 'granted';
    const isActive = pushSubscribed || (bellEnabled && notifGranted);
    if (pill) pill.classList.toggle('on', isActive);
    if (icon) icon.className = isActive ? 'fas fa-bell' : 'fas fa-bell-slash';
    if (lbl) lbl.textContent = isActive ? 'Chuông bật' : 'Chuông tắt';
    if (btn && txt) {
      if (isIOS() && !isStandalone()) {
        btn.textContent = '📱 Ghim lên Màn hình chính để bật thông báo iOS';
        txt.textContent = 'Trên iPhone, bấm Chia sẻ → Thêm vào Màn hình chính rồi mở từ icon ngoài màn hình.';
        if (btnTest) btnTest.classList.add('hidden');
      } else if (isActive) {
        btn.textContent = '🔕 Tắt chuông trên thiết bị này';
        txt.innerHTML = '<span style="color:#5eead4;font-weight:700;">✅ Thiết bị đang bật thông báo chuông.</span>';
        if (btnTest) btnTest.classList.remove('hidden');
      } else {
        btn.textContent = '🔔 Bật chuông báo tin mới';
        txt.textContent = 'Bấm nút bên dưới để cho phép nhận thông báo chuông trên điện thoại.';
        if (btnTest) btnTest.classList.add('hidden');
      }
    }
  }

  window.toggleStaffBell = function () {
    const hasAlerts = !!document.querySelector('#app-bnav [data-tab="alerts"]');
    if (hasAlerts) switchTab('alerts');
    else window.testStaffBell();
  };

  window.toggleDevicePush = async function () {
    const txt = $('push-status-txt');
    if (isIOS() && !isStandalone()) {
      alert('Trên iPhone, bấm nút Chia sẻ → "Thêm vào Màn hình chính", rồi mở từ biểu tượng ngoài Màn hình chính!');
      return;
    }
    if (!('Notification' in window)) return;
    if (pushSubscribed || (bellEnabled && Notification.permission === 'granted')) {
      try {
        if (swReg && 'PushManager' in window) {
          const sub = await swReg.pushManager.getSubscription();
          if (sub) {
            await fetch('/api/staff_mobile/push_unsubscribe', { method: 'POST', credentials: 'include', headers: authHeaders({ 'Content-Type': 'application/json' }), body: JSON.stringify({ endpoint: sub.endpoint }) }).catch(() => {});
            await sub.unsubscribe();
          }
        }
      } catch (_) {}
      pushSubscribed = false;
      bellEnabled = false;
      localStorage.setItem('cn_staff_bell', '0');
      renderBellState();
      return;
    }
    try {
      const perm = await Notification.requestPermission();
      if (perm !== 'granted') {
        if (txt) txt.innerHTML = '<span style="color:#fca5a5;">Bạn chưa cho phép thông báo trong Cài đặt iPhone.</span>';
        return;
      }
      bellEnabled = true;
      localStorage.setItem('cn_staff_bell', '1');
      if (swReg && 'PushManager' in window && vapidPublicKey) {
        try {
          let sub = await swReg.pushManager.getSubscription();
          if (!sub) sub = await swReg.pushManager.subscribe({ userVisibleOnly: true, applicationServerKey: urlBase64ToUint8Array(vapidPublicKey) });
          const sj = sub.toJSON ? sub.toJSON() : {};
          await fetch('/api/staff_mobile/push_subscribe', {
            method: 'POST', credentials: 'include',
            headers: authHeaders({ 'Content-Type': 'application/json' }),
            body: JSON.stringify({ endpoint: sub.endpoint, p256dh: (sj.keys && sj.keys.p256dh) || '', auth: (sj.keys && sj.keys.auth) || '' })
          });
        } catch (_) {}
      }
      pushSubscribed = true;
      renderBellState();
      window.sendTestNotification();
    } catch (_) {}
  };

  window.sendTestNotification = async function () {
    window.testStaffBell();
    try {
      await fetch('/api/staff_mobile/push_test', {
        method: 'POST', credentials: 'include', headers: authHeaders({ 'Content-Type': 'application/json' }), body: '{}'
      });
      showToast('🔔 Đã gửi thông báo đẩy iOS tới điện thoại!');
    } catch (_) {}
  };

  window.testStaffBell = function () {
    try { const a = $('staff-chime'); if (a) { a.currentTime = 0; a.play().catch(() => {}); } haptic([120, 60, 120]); } catch (_) {}
  };

  async function forceLogoutEndedShift() {
    stopAnyCamera();
    if (pollTimer) { clearInterval(pollTimer); pollTimer = null; }
    const ifr = $('order-iframe');
    if (ifr) ifr.src = 'about:blank';
    try {
      if (swReg && 'PushManager' in window) {
        const sub = await swReg.pushManager.getSubscription();
        if (sub) await sub.unsubscribe().catch(() => {});
      }
    } catch (_) {}
    try { await fetch('/api/auth?action=logout', { method: 'POST', credentials: 'include' }); } catch (_) {}
    localStorage.removeItem('pos_token');
    localStorage.removeItem('pos_user');
    location.reload();
  }

  async function pollAlerts() {
    try {
      const r = await fetch('/api/staff_mobile/alerts', { credentials: 'include', headers: authHeaders(), cache: 'no-store' });
      if (r.status === 401) {
        await forceLogoutEndedShift();
        return;
      }
      if (!r.ok) return;
      const j = await r.json();
      if (j && j.force_logout) {
        await forceLogoutEndedShift();
        return;
      }
      const list = (j && Array.isArray(j.alerts)) ? j.alerts : [];
      const badge = $('alerts-badge');
      if (badge) {
        if (list.length > 0) { badge.textContent = list.length > 99 ? '99+' : String(list.length); badge.classList.remove('hidden'); }
        else { badge.textContent = '0'; badge.classList.add('hidden'); }
      }
      let hasNew = false;
      for (const a of list) {
        if (!knownAlertIds.has(a.id)) {
          if (knownAlertIds.size > 0) hasNew = true;
          knownAlertIds.add(a.id);
        }
      }
      if (hasNew && bellEnabled) {
        window.testStaffBell();
        if (swReg && swReg.showNotification && 'Notification' in window && Notification.permission === 'granted' && list[0]) {
          swReg.showNotification(list[0].title, { body: list[0].body, icon: '/assets/images/favicon-cn.png' }).catch(() => {});
        }
      }
      const wrap = $('alerts-list');
      if (wrap) {
        wrap.innerHTML = list.length
          ? list.map((a) => {
              const oid = Number(a.order_id || 0);
              const isReady = a.type === 'kitchen_ready' && oid > 0;
              const actions = isReady
                ? '<div style="display:flex;gap:8px;margin-top:10px;">'
                  + '<button type="button" onclick="markMobileAlertServed(' + oid + ', this)" style="flex:1;padding:8px 10px;border:none;border-radius:10px;background:#059669;color:#fff;font-weight:700;font-size:12px;cursor:pointer;">✅ Đã bàn giao</button>'
                  + '<button type="button" onclick="openWaiterOrdersFromAlert()" style="padding:8px 12px;border:1px solid rgba(148,163,184,.35);border-radius:10px;background:transparent;color:inherit;font-weight:700;font-size:12px;cursor:pointer;">Mở Phục vụ</button>'
                  + '</div>'
                : '';
              return '<div class="alert-item"><h4>' + escapeHtml(a.title) + '</h4><p>' + escapeHtml(a.body) + '</p><div class="alert-time">' + escapeHtml(a.time || '') + '</div>' + actions + '</div>';
            }).join('')
          : '<div class="apple-card" style="text-align:center;color:var(--muted);padding:24px;">Chưa có thông báo mới từ Bếp.</div>';
      }
    } catch (_) {}
  }

  window.openWaiterOrdersFromAlert = function () {
    const tabBtn = document.querySelector('#app-bnav [data-tab="orders"]');
    if (tabBtn) switchTab('orders');
  };

  window.markMobileAlertServed = async function (orderId, btnEl) {
    const oid = Number(orderId || 0);
    if (!oid) return;
    if (btnEl) btnEl.disabled = true;
    try {
      const r = await fetch('/api/orders?action=waiter_served', {
        method: 'POST',
        credentials: 'include',
        headers: authHeaders({ 'Content-Type': 'application/json' }),
        body: JSON.stringify({ order_id: oid })
      });
      const j = await r.json();
      if (j && j.success) {
        await pollAlerts();
        try {
          const ifr = $('order-iframe');
          if (ifr && ifr.contentWindow && typeof ifr.contentWindow.loadTablesData === 'function') {
            ifr.contentWindow.loadTablesData();
          }
        } catch (_) {}
      } else {
        alert((j && j.message) || 'Không thể xác nhận bàn giao!');
      }
    } catch (_) {
      alert('Lỗi kết nối máy chủ!');
    } finally {
      if (btnEl) btnEl.disabled = false;
    }
  };

  function renderGuestQr() {
    const box = $('guest-qr-canvas');
    if (!box) return;
    const ip = (sslMeta && sslMeta.primary_ip) || location.hostname;
    const httpPort = (sslMeta && sslMeta.http_port) || 8501;
    const url = 'http://' + ip + ':' + httpPort + '/menu';
    $('guest-qr-url').textContent = url;
    box.innerHTML = '';
    if (window.QRCode) new QRCode(box, { text: url, width: 200, height: 200, colorDark: '#081211', colorLight: '#ffffff' });
  }

  window.staffLogout = async function () {
    stopAnyCamera();
    if (pollTimer) clearInterval(pollTimer);
    const ifr = $('order-iframe');
    if (ifr) ifr.src = 'about:blank';
    try { await fetch('/api/auth?action=logout', { method: 'POST', credentials: 'include' }); } catch (_) {}
    localStorage.removeItem('pos_token');
    localStorage.removeItem('pos_user');
    sessionStorage.clear();
    location.replace('/login?logout=1&redirect=/staff');
  };

  async function boot() {
    const isHttps = location.protocol === 'https:';
    const b = $('login-ssl-badge');
    if (b) {
      b.className = isHttps ? 'ssl-badge' : 'ssl-badge warn';
      b.innerHTML = isHttps ? '<i class="fas fa-lock"></i> HTTPS :' + (location.port || '443') : '<i class="fas fa-triangle-exclamation"></i> HTTP nội bộ';
    }
    if ($('acc-proto')) $('acc-proto').textContent = isHttps ? 'HTTPS :' + (location.port || '443') : 'HTTP';

    try { const r = await fetch('/api/ssl/info', { cache: 'no-store' }); if (r.ok) sslMeta = await r.json(); } catch (_) {}
    try {
      const r2 = await fetch('/api/settings?action=public_brand', { cache: 'no-store' });
      if (r2.ok) {
        const d = await r2.json();
        const cfg = (d && d.data) || d || {};
        storeBankMeta = cfg;
        if (cfg.store_name) {
          $('login-store-name').textContent = cfg.store_name;
          $('app-store-name').textContent = cfg.store_name;
        }
      }
    } catch (_) {}

    // Preload offline AI FaceID models silently in background
    setTimeout(() => ensureAiModels(null), 600);

    try {
      const r3 = await fetch('/api/auth?action=check&_t=' + Date.now(), { credentials: 'include', headers: authHeaders(), cache: 'no-store' });
      if (r3.ok) {
        const j = await r3.json();
        if (j && j.authenticated && j.user) {
          try {
            localStorage.setItem('pos_user', JSON.stringify(j.user));
            if (j.token) localStorage.setItem('pos_token', j.token);
          } catch (_) {}
          let fromPin = false;
          try {
            fromPin = sessionStorage.getItem('cn_from_pin_login') === '1';
            sessionStorage.removeItem('cn_from_pin_login');
          } catch (_) {}
          enterApp(j.user, fromPin);
          return;
        }
      }
    } catch (_) {}
    location.replace('/login?redirect=/staff');
  }

  document.addEventListener('keydown', (e) => {
    const vl = $('view-login');
    if (!vl || vl.classList.contains('hidden')) return;
    if (e.key >= '0' && e.key <= '9') window.pinInput(e.key);
    else if (e.key === 'Backspace') window.pinBack();
    else if (e.key === 'Escape') window.pinClear();
    else if (e.key === 'Enter') window.submitPinLogin();
  });

  boot();
})();
