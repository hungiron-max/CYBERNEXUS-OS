// CyberNexus Waiter PWA Service Worker (iOS Standalone Safe — never intercepts navigation!)
self.addEventListener('install', (event) => {
  self.skipWaiting();
});

self.addEventListener('activate', (event) => {
  event.waitUntil(self.clients.claim());
});

// Handle Web Push
self.addEventListener('push', (event) => {
  let data = { title: 'CyberNexus Phục Vụ', body: 'Có thông báo mới từ Bếp!', url: '/order.html' };
  try {
    if (event.data) data = Object.assign(data, event.data.json());
  } catch (_) {
    if (event.data) data.body = event.data.text();
  }
  event.waitUntil(
    self.registration.showNotification(data.title || 'CyberNexus Phục Vụ', {
      body: data.body || '',
      icon: '/favicon-cn.png?v=20261216c',
      badge: '/favicon-cn.png?v=20261216c',
      vibrate: [200, 100, 200],
      tag: data.tag || 'cn-waiter-alert',
      renotify: true,
      data: { url: data.url || '/order.html' }
    })
  );
});

// Focus or open /order.html when waiter taps a notification on iPhone/Android
self.addEventListener('notificationclick', (event) => {
  event.notification.close();
  const targetUrl = (event.notification.data && event.notification.data.url) || '/order.html';
  event.waitUntil(
    self.clients.matchAll({ type: 'window', includeUncontrolled: true }).then((clients) => {
      for (const client of clients) {
        if (client.url.includes('/order.html') && 'focus' in client) {
          return client.focus();
        }
      }
      if (self.clients.openWindow) return self.clients.openWindow(targetUrl);
    })
  );
});
