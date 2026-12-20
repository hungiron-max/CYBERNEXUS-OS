// CyberNexus Staff Mobile Service Worker (HTTPS 8443 — iOS Standalone Safe)
self.addEventListener('install', () => {
  self.skipWaiting();
});

self.addEventListener('activate', (event) => {
  event.waitUntil(self.clients.claim());
});

// Bắt buộc có fetch handler để Chrome Android nhận diện chuẩn PWA Standalone (full màn hình không thanh địa chỉ)
self.addEventListener('fetch', (event) => {
  if (event.request.method !== 'GET') return;
  event.respondWith(fetch(event.request));
});

self.addEventListener('push', (event) => {
  let data = { title: 'CyberNexus Nhân viên', body: 'Có thông báo mới từ Bếp!', url: '/staff' };
  try {
    if (event.data) data = Object.assign(data, event.data.json());
  } catch (_) {
    if (event.data) data.body = event.data.text();
  }
  event.waitUntil(
    self.registration.showNotification(data.title || 'CyberNexus Nhân viên', {
      body: data.body || '',
      icon: '/assets/images/favicon-cn.png',
      badge: '/assets/images/favicon-cn.png',
      vibrate: [200, 100, 200],
      tag: data.tag || 'cn-staff-alert',
      renotify: true,
      data: { url: data.url || '/staff' }
    })
  );
});

self.addEventListener('notificationclick', (event) => {
  event.notification.close();
  const targetUrl = (event.notification.data && event.notification.data.url) || '/staff';
  event.waitUntil(
    self.clients.matchAll({ type: 'window', includeUncontrolled: true }).then((clients) => {
      for (const c of clients) {
        if (c.url.includes('/staff') && 'focus' in c) return c.focus();
      }
      if (self.clients.openWindow) return self.clients.openWindow(targetUrl);
    })
  );
});
