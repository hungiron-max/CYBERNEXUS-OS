/**
 * CyberNexus OS — Shared UI Helpers (LAN QR Modal & Unified Logout)
 */
(function (global) {
    'use strict';

    function getCustomerMenuUrl(targetPath) {
        const page = targetPath || 'customer.html';
        const cached = global.CN_SERVER_LAN_BASE_URL || '';
        const hostname = global.location.hostname;
        const isLocalhost = (hostname === 'localhost' || hostname === '127.0.0.1' || hostname === '::1');
        const computeOriginUrl = () => {
            const origin = global.location.protocol + '//' + global.location.host;
            const path = global.location.pathname;
            const dir = path.substring(0, path.lastIndexOf('/'));
            return origin + (dir ? dir + '/' : '/') + page;
        };
        if (!isLocalhost && hostname) {
            return computeOriginUrl();
        }
        if (cached) {
            return (cached.endsWith('/') ? cached : (cached + '/')) + page;
        }
        return computeOriginUrl();
    }

    function renderCustomerQr(url, opts) {
        const urlEl = document.getElementById(opts.urlTextId);
        const linkEl = document.getElementById(opts.directLinkId);
        const canvasContainer = document.getElementById(opts.canvasId);

        if (urlEl) urlEl.textContent = url;
        if (linkEl) linkEl.href = url;

        if (canvasContainer && typeof global.QRCode !== 'undefined') {
            canvasContainer.innerHTML = '';
            try {
                new global.QRCode(canvasContainer, {
                    text: url,
                    width: 190,
                    height: 190,
                    colorDark: '#0b0f19',
                    colorLight: '#ffffff',
                    correctLevel: global.QRCode.CorrectLevel.M
                });
            } catch (e) {
                console.error('Lỗi vẽ QR code:', e);
                canvasContainer.innerHTML = (global.cnxT
                    ? global.cnxT('js.s_kds.ef9ce55d', '<span class="text-rose-400 text-xs p-4">Không thể tạo mã QR</span>')
                    : '<span class="text-rose-400 text-xs p-4">Không thể tạo mã QR</span>');
            }
        }
    }

    async function showLanQrModal(opts) {
        const cfg = opts || {};
        const targetPath = cfg.targetPath || 'customer.html';
        const modal = document.getElementById(cfg.modalId || 'lan-qr-modal');
        const initialUrl = getCustomerMenuUrl(targetPath);
        renderCustomerQr(initialUrl, cfg);
        if (modal) modal.classList.add('open');

        try {
            const res = await fetch('api/settings');
            const json = await res.json();
            if (json.success && json.data) {
                const ip = json.data.server_ip || json.data.primary_lan_ip;
                const port = json.data.server_port || global.location.port || '8501';
                if (ip) {
                    const base = 'http://' + ip + ':' + port + '/';
                    global.CN_SERVER_LAN_BASE_URL = base;
                    const freshUrl = base + targetPath;
                    if (freshUrl !== initialUrl) {
                        renderCustomerQr(freshUrl, cfg);
                    }
                }
            }
        } catch (e) {
            if (global.CyberSecurity) global.CyberSecurity.logSilentError(cfg.logTag || 'cn_common_ui.js', e);
            else console.debug(cfg.logTag || 'cn_common_ui.js', e);
        }
    }

    function closeLanQrModal(modalId) {
        const modal = document.getElementById(modalId || 'lan-qr-modal');
        if (modal) modal.classList.remove('open');
    }

    function copyCustomerUrl(targetPath) {
        const url = getCustomerMenuUrl(targetPath);
        const msg = (global.cnxT
            ? global.cnxT('js.s_kds.361bd0c8', 'Đã sao chép đường link gọi món:\n')
            : 'Đã sao chép đường link gọi món:\n') + url;
        if (navigator.clipboard && navigator.clipboard.writeText) {
            navigator.clipboard.writeText(url).then(() => alert(msg));
        } else {
            const t = document.createElement('textarea');
            t.value = url;
            document.body.appendChild(t);
            t.select();
            document.execCommand('copy');
            document.body.removeChild(t);
            alert(msg);
        }
    }

    async function handleLogout(opts) {
        const cfg = opts || {};
        const confirmed = cfg.useNativeConfirm
            ? confirm(cfg.confirmMessage)
            : (await global.cnxConfirm(cfg.confirmMessage));
        if (!confirmed) return;

        if (cfg.stopJukebox && global.JukeboxEngine) {
            global.JukeboxEngine.stopAndLogout();
        }
        try {
            await fetch('api/auth?action=logout');
        } catch (e) {
            if (global.CyberSecurity) global.CyberSecurity.logSilentError(cfg.logTag || 'cn_common_ui.js', e);
            else console.debug(cfg.logTag || 'cn_common_ui.js', e);
        }
        localStorage.removeItem('pos_user');
        localStorage.removeItem('pos_token');
        if (cfg.clearSession) sessionStorage.clear();
        document.cookie = 'pos_token=; path=/; expires=Thu, 01 Jan 1970 00:00:00 GMT';
        if (cfg.clearAllCookies) {
            document.cookie = 'PHPSESSID=; path=/; expires=Thu, 01 Jan 1970 00:00:00 GMT';
            document.cookie = 'pos_remember=; path=/; expires=Thu, 01 Jan 1970 00:00:00 GMT';
        }
        if (cfg.clearCurrentUser) global.currentUser = null;
        global.location.replace(cfg.redirectUrl || 'login.html?logout=1');
    }

    global.CyberCommonUI = {
        getCustomerMenuUrl,
        showLanQrModal,
        closeLanQrModal,
        copyCustomerUrl,
        handleLogout
    };
})(window);
