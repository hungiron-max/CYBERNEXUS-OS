/**
 * CyberNexus OS — Unified Auth Guard & Session Lifecycle Manager
 * Handles: (1) New login routing, (2) F5 reload, (3) Expired/restart reset, (4) Logout cleanup.
 */
(function (global) {
    'use strict';

    const ROLE_HOME = {
        admin: '/admin',
        super_admin: '/admin',
        cashier: '/pos',
        waiter: '/order',
        kitchen: '/kitchen',
        customer: '/menu'
    };

    function getRoleHome(role, isSuperAdmin) {
        if (isSuperAdmin) return '/admin';
        const r = String(role || '').toLowerCase();
        return ROLE_HOME[r] || '/menu';
    }

    function clearSession() {
        try {
            if (Array.isArray(global.__cnxCleanupHooks)) {
                global.__cnxCleanupHooks.forEach(function (fn) {
                    try { if (typeof fn === 'function') fn(); } catch (_) {}
                });
            }
        } catch (_) {}
        try {
            if (global.localStorage) {
                global.localStorage.removeItem('pos_user');
                global.localStorage.removeItem('pos_token');
            }
            if (global.sessionStorage) global.sessionStorage.clear();
        } catch (_) {}
        try {
            document.cookie = 'pos_token=; path=/; expires=Thu, 01 Jan 1970 00:00:00 GMT';
            document.cookie = 'PHPSESSID=; path=/; expires=Thu, 01 Jan 1970 00:00:00 GMT';
            document.cookie = 'pos_remember=; path=/; expires=Thu, 01 Jan 1970 00:00:00 GMT';
        } catch (_) {}
    }

    function registerCleanup(fn) {
        if (typeof fn !== 'function') return;
        if (!Array.isArray(global.__cnxCleanupHooks)) global.__cnxCleanupHooks = [];
        global.__cnxCleanupHooks.push(fn);
    }

    function uncloak() {
        const el = document.getElementById('auth-cloak');
        if (el) el.remove();
        document.documentElement.style.removeProperty('display');
        document.documentElement.style.removeProperty('visibility');
    }

    function redirectToLogin(redirectPath) {
        clearSession();
        const target = redirectPath ? ('/login?redirect=' + encodeURIComponent(redirectPath)) : '/login';
        global.location.replace(target);
    }

    function isRoleAllowed(user, allowedRoles) {
        if (!user) return false;
        if (user.is_super_admin || user.role === 'admin') return true;
        if (!Array.isArray(allowedRoles) || allowedRoles.length === 0) return true;
        return allowedRoles.indexOf(String(user.role || '').toLowerCase()) !== -1;
    }

    async function requireSession(options) {
        const opts = options || {};
        const redirectPath = opts.redirectPath || (global.location.pathname + global.location.search);
        const token = global.CNXApi ? global.CNXApi.getToken() : (localStorage.getItem('pos_token') || '');
        const headers = token ? { Authorization: 'Bearer ' + token } : {};

        try {
            const res = await fetch('/api/auth?action=check&_t=' + Date.now(), {
                method: 'GET',
                credentials: 'include',
                headers: headers,
                cache: 'no-store'
            });
            if (!res.ok) throw new Error('HTTP ' + res.status);
            const data = await res.json();
            if (!data || data.authenticated !== true || !data.user) {
                redirectToLogin(redirectPath);
                return null;
            }
            const user = data.user;
            if (!isRoleAllowed(user, opts.allowedRoles)) {
                global.location.replace(getRoleHome(user.role, user.is_super_admin));
                return null;
            }
            try { localStorage.setItem('pos_user', JSON.stringify(user)); } catch (_) {}
            global.currentUser = user;
            if (document.readyState === 'loading') {
                document.addEventListener('DOMContentLoaded', uncloak);
            } else {
                uncloak();
            }
            return user;
        } catch (_) {
            redirectToLogin(redirectPath);
            return null;
        }
    }

    async function logout(redirectUrl) {
        try {
            await fetch('/api/auth?action=logout', {
                method: 'POST',
                credentials: 'include',
                headers: global.CNXApi ? global.CNXApi.authHeaders() : {}
            });
        } catch (_) {}
        clearSession();
        global.location.replace(redirectUrl || '/login?logout=1');
    }

    global.CNXAuthGuard = {
        getRoleHome: getRoleHome,
        clearSession: clearSession,
        registerCleanup: registerCleanup,
        uncloak: uncloak,
        requireSession: requireSession,
        logout: logout
    };
})(window);
