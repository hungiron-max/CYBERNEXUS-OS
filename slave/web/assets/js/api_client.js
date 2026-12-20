/**
 * CyberNexus OS — Unified Slave API Client
 * Standardizes Clean URL (/api/*) requests, auth headers, and 401 handling.
 */
(function (global) {
    'use strict';

    function normalizePath(url) {
        if (!url) return '/api';
        let clean = String(url).trim();
        if (clean.indexOf('api/') === 0) clean = '/' + clean;
        clean = clean.replace(/^(\/api\/[\w/-]+)\.php(?=\?|$)/i, '$1');
        return clean;
    }

    function getToken() {
        try {
            return global.localStorage ? (global.localStorage.getItem('pos_token') || '') : '';
        } catch (_) {
            return '';
        }
    }

    function authHeaders(extra) {
        const hdrs = Object.assign({}, extra || {});
        const token = getToken();
        if (token && !hdrs.Authorization) {
            hdrs.Authorization = 'Bearer ' + token;
        }
        return hdrs;
    }

    async function request(url, options) {
        const opts = Object.assign({
            method: 'GET',
            credentials: 'include',
            cache: 'no-store'
        }, options || {});
        opts.headers = authHeaders(opts.headers);
        if (opts.body && typeof opts.body === 'object' && !(opts.body instanceof FormData)) {
            if (!opts.headers['Content-Type']) {
                opts.headers['Content-Type'] = 'application/json';
            }
            opts.body = JSON.stringify(opts.body);
        }
        const target = normalizePath(url);
        const res = await fetch(target, opts);
        if (res.status === 401 && typeof opts.onUnauthorized === 'function') {
            opts.onUnauthorized(res);
        }
        return res;
    }

    async function fetchJson(url, options) {
        const res = await request(url, options);
        const data = await res.json().catch(function () { return null; });
        return { ok: res.ok, status: res.status, data: data };
    }

    global.CNXApi = {
        normalizePath: normalizePath,
        getToken: getToken,
        authHeaders: authHeaders,
        request: request,
        fetchJson: fetchJson
    };
})(window);
