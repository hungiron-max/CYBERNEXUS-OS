self.addEventListener('install', (e) => {
  self.skipWaiting();
});

self.addEventListener('activate', (e) => {
  e.waitUntil(self.clients.claim());
});

self.addEventListener('push', (e) => {
  let data = { title: 'Khách hàng mới từ Trưởng CS', body: 'Bạn có khách hàng mới được phân công.', url: '/' };
  try {
    if (e.data) data = Object.assign(data, e.data.json());
  } catch (_) {}

  e.waitUntil((async () => {
    const clientsList = await self.clients.matchAll({ type: 'window', includeUncontrolled: true });
    for (const c of clientsList) {
      c.postMessage({ type: 'CN_PARTNER_NEW_LEAD', payload: data });
    }
    await self.registration.showNotification(data.title || 'CN partner', {
      body: data.body || '',
      icon: '/assets/images/favicon-partner.png?v=20261216m',
      badge: '/assets/images/favicon-partner.png?v=20261216m',
      tag: 'cn-partner-lead-' + (data.id || 'notify'),
      renotify: true,
      vibrate: [200, 100, 200, 100, 200],
      data: { url: data.url || '/' }
    });
  })());
});

self.addEventListener('notificationclick', (e) => {
  e.notification.close();
  const targetUrl = (e.notification.data && e.notification.data.url) || '/';
  e.waitUntil((async () => {
    const clientsList = await self.clients.matchAll({ type: 'window', includeUncontrolled: true });
    for (const c of clientsList) {
      if ('focus' in c) {
        return c.focus();
      }
    }
    if (self.clients.openWindow) {
      return self.clients.openWindow(targetUrl);
    }
  })());
});
