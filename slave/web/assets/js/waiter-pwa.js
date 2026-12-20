// CyberNexus Phục Vụ — Mobile CS Navigation & iPhone PWA Helper
// Chỉ phục vụ giao diện mobile (<= 768px) & thông báo; KHÔNG ảnh hưởng desktop!
(function () {
    'use strict';

    function isIOS() {
        return /iPad|iPhone|iPod/.test(navigator.userAgent) ||
            (navigator.platform === 'MacIntel' && navigator.maxTouchPoints > 1);
    }

    function isStandalone() {
        return window.matchMedia('(display-mode: standalone)').matches || window.navigator.standalone === true;
    }

    function syncMobileStaffAndBell() {
        try {
            var desktopName = document.getElementById('order-staff-name');
            var mobileName = document.getElementById('cs-mobile-staff-name');
            var accName = document.getElementById('cs-acc-name');
            var accRole = document.getElementById('cs-acc-role');
            var u = null;
            try { u = JSON.parse(localStorage.getItem('pos_user') || 'null'); } catch (_) {}
            var nameText = (desktopName && desktopName.textContent && desktopName.textContent.trim()) ||
                (u && (u.full_name || u.username)) || 'Phục vụ';
            if (mobileName) mobileName.textContent = nameText;
            if (accName) accName.textContent = nameText;
            if (accRole && u) accRole.textContent = (u.role || 'waiter').toUpperCase();

            // Sync bell pill state from #sound-toggle-icon without mutating desktop button
            var deskIcon = document.getElementById('sound-toggle-icon');
            var pill = document.getElementById('cs-bell-pill');
            var pillIcon = document.getElementById('cs-bell-icon');
            var pillLabel = document.getElementById('cs-bell-label');
            if (deskIcon && pill) {
                var muted = deskIcon.classList.contains('fa-volume-xmark') || deskIcon.classList.contains('fa-volume-mute');
                pill.classList.toggle('on', !muted);
                if (pillIcon) pillIcon.className = muted ? 'fas fa-bell-slash' : 'fas fa-bell';
                if (pillLabel) pillLabel.textContent = muted ? 'Chuông tắt' : 'Chuông bật';
            }

            // Sync alert badge on mobile bottom nav (strictly hidden when 0)
            var navBellCount = document.getElementById('nav-bell-count');
            var waiterAlertCount = document.getElementById('waiter-alert-count');
            var navBellBtn = document.getElementById('nav-bell-btn');
            var c1 = (navBellBtn && !navBellBtn.classList.contains('hidden') && navBellCount) ? (parseInt(navBellCount.textContent, 10) || 0) : 0;
            var c2 = waiterAlertCount ? (parseInt(waiterAlertCount.textContent, 10) || 0) : 0;
            var total = Math.max(c1, c2);
            var badge = document.getElementById('cs-bnav-alert-badge');
            if (badge) {
                if (total > 0) {
                    badge.textContent = total > 99 ? '99+' : String(total);
                    badge.classList.remove('hidden');
                } else {
                    badge.textContent = '0';
                    badge.classList.add('hidden');
                }
            }
        } catch (_) {}
    }

    function setActiveTab(tab) {
        document.querySelectorAll('#cs-mobile-bnav .cs-bnav-btn').forEach(function (btn) {
            btn.classList.toggle('active', btn.getAttribute('data-tab') === tab);
        });
    }

    window.csMobileToggleBell = function () {
        if (typeof window.testAndToggleSound === 'function') {
            window.testAndToggleSound();
        }
        if ('Notification' in window && Notification.permission === 'default') {
            try { Notification.requestPermission().catch(function () {}); } catch (_) {}
        }
        setTimeout(syncMobileStaffAndBell, 120);
    };

    window.csMobileRefresh = function () {
        if (typeof window.loadTablesData === 'function') window.loadTablesData();
        syncMobileStaffAndBell();
    };

    window.csMobileFilterTables = function (q) {
        var term = (q || '').trim().toLowerCase();
        var grid = document.getElementById('waiter-tables-grid');
        if (!grid) return;
        Array.from(grid.children).forEach(function (card) {
            var txt = (card.textContent || '').toLowerCase();
            card.style.display = (!term || txt.indexOf(term) !== -1) ? '' : 'none';
        });
    };

    window.csMobileSwitchTab = function (tab) {
        window.csCloseSheets();
        if (tab === 'tables') {
            if (typeof window.backToTablesView === 'function') window.backToTablesView();
            setActiveTab('tables');
        } else if (tab === 'order') {
            var vOrder = document.getElementById('view-order');
            if (vOrder && !vOrder.classList.contains('hidden')) {
                setActiveTab('order');
            } else {
                // Nếu chưa chọn bàn, nhắc nhẹ trên mobile
                setActiveTab('tables');
                var grid = document.getElementById('waiter-tables-grid');
                if (grid && grid.firstElementChild) grid.firstElementChild.scrollIntoView({ behavior: 'smooth', block: 'center' });
            }
        } else if (tab === 'alerts') {
            var sheet = document.getElementById('cs-mobile-alerts-sheet');
            var body = document.getElementById('cs-alerts-sheet-body');
            if (body) {
                var list = document.getElementById('waiter-alert-list');
                var readyBanner = document.getElementById('kitchen-alert-banner');
                var html = '';
                if (readyBanner && !readyBanner.classList.contains('hidden')) {
                    var readyTxt = (document.getElementById('kitchen-alert-text') || {}).textContent || 'Bếp báo xong món';
                    html += '<div class="cs-sheet-card" style="border-color:rgba(245,158,11,.5);background:rgba(245,158,11,.12)">' +
                        '<div style="font-weight:800;color:#fcd34d;margin-bottom:4px">🔔 BẾP BÁO XONG MÓN</div>' +
                        '<div>' + readyTxt + '</div></div>';
                }
                if (list && list.innerHTML.trim()) {
                    html += '<div class="cs-sheet-card">' + list.innerHTML + '</div>';
                }
                if (!html) {
                    html = '<div class="cs-sheet-card" style="text-align:center;color:#94b3ad;padding:22px 12px">Chưa có thông báo mới từ Bếp.</div>';
                }
                body.innerHTML = html;
            }
            if (sheet) sheet.classList.add('open');
            setActiveTab('alerts');
        } else if (tab === 'qr') {
            if (typeof window.showLanQrModal === 'function') window.showLanQrModal();
        } else if (tab === 'account') {
            syncMobileStaffAndBell();
            var acc = document.getElementById('cs-mobile-account-sheet');
            if (acc) acc.classList.add('open');
            setActiveTab('account');
        }
    };

    window.csCloseSheets = function () {
        var s1 = document.getElementById('cs-mobile-alerts-sheet');
        var s2 = document.getElementById('cs-mobile-account-sheet');
        if (s1) s1.classList.remove('open');
        if (s2) s2.classList.remove('open');
    };

    window.csDismissIosBanner = function () {
        try { localStorage.setItem('cn_waiter_ios_banner_dismissed', '1'); } catch (_) {}
        var b = document.getElementById('cs-ios-install-banner');
        if (b) b.classList.remove('show');
    };

    document.addEventListener('DOMContentLoaded', function () {
        if (window.location.search.indexOf('embedded=1') !== -1 || window.self !== window.top) {
            document.body.classList.add('cn-embedded');
        }
        // Chỉ hiện banner hướng dẫn ghim iPhone trên đúng iOS Safari di động chưa ghim
        try {
            var dismissed = localStorage.getItem('cn_waiter_ios_banner_dismissed') === '1';
            if (isIOS() && !isStandalone() && !dismissed && window.innerWidth <= 768) {
                var banner = document.getElementById('cs-ios-install-banner');
                if (banner) banner.classList.add('show');
            }
        } catch (_) {}

        syncMobileStaffAndBell();
        setInterval(syncMobileStaffAndBell, 1500);

        // Theo dõi chuyển qua lại giữa view-tables và view-order để highlight đúng tab mobile
        var vOrder = document.getElementById('view-order');
        if (vOrder && typeof MutationObserver !== 'undefined') {
            new MutationObserver(function () {
                if (!vOrder.classList.contains('hidden')) setActiveTab('order');
                else setActiveTab('tables');
            }).observe(vOrder, { attributes: true, attributeFilter: ['class'] });
        }
    });
})();
