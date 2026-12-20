'use strict';
// Zero-dependency RFC-8291 (aes128gcm) + RFC-8292 (VAPID ES256) Web Push Sender for iOS APNs & Android FCM
const crypto = require('crypto');
const https = require('https');
const http = require('http');

function b64urlEncode(buf) {
  return Buffer.from(buf).toString('base64').replace(/\+/g, '-').replace(/\//g, '_').replace(/=+$/g, '');
}

function b64urlDecode(str) {
  let s = String(str || '').replace(/-/g, '+').replace(/_/g, '/');
  while (s.length % 4) s += '=';
  return Buffer.from(s, 'base64');
}

function hkdf(salt, ikm, info, len) {
  const prk = crypto.createHmac('sha256', salt).update(ikm).digest();
  const out = crypto.createHmac('sha256', prk).update(Buffer.concat([info, Buffer.from([1])])).digest();
  return out.subarray(0, len);
}

function buildVapidAuth(endpoint, pubKeyB64Url, privKeyPem) {
  const u = new URL(endpoint);
  const aud = u.protocol + '//' + u.host;
  const exp = Math.floor(Date.now() / 1000) + 12 * 3600;
  const header = b64urlEncode(JSON.stringify({ typ: 'JWT', alg: 'ES256' }));
  const payload = b64urlEncode(JSON.stringify({ aud, exp, sub: 'mailto:support@cybernexus.cloud' }));
  const unsigned = header + '.' + payload;
  const sig = crypto.sign('sha256', Buffer.from(unsigned), { key: privKeyPem, dsaEncoding: 'ieee-p1363' });
  const jwt = unsigned + '.' + b64urlEncode(sig);
  return 'vapid t=' + jwt + ', k=' + pubKeyB64Url;
}

function encryptRfc8291(payloadStr, userPubB64Url, userAuthB64Url) {
  const userPub = b64urlDecode(userPubB64Url);
  const userAuth = b64urlDecode(userAuthB64Url);
  const ecdh = crypto.createECDH('prime256v1');
  ecdh.generateKeys();
  const localPub = ecdh.getPublicKey(); // 65 bytes uncompressed
  const sharedSecret = ecdh.computeSecret(userPub);
  const salt = crypto.randomBytes(16);

  // IKM = HKDF(salt=userAuth, ikm=sharedSecret, info="WebPush: info\0" || userPub || localPub, len=32)
  const keyInfo = Buffer.concat([Buffer.from('WebPush: info\0', 'utf8'), userPub, localPub]);
  const ikm = hkdf(userAuth, sharedSecret, keyInfo, 32);

  // CEK & Nonce
  const cek = hkdf(salt, ikm, Buffer.from('Content-Encoding: aes128gcm\0', 'utf8'), 16);
  const nonce = hkdf(salt, ikm, Buffer.from('Content-Encoding: nonce\0', 'utf8'), 12);

  // Record: plaintext || 0x02 (final delimiter)
  const plaintext = Buffer.concat([Buffer.from(payloadStr, 'utf8'), Buffer.from([2])]);
  const cipher = crypto.createCipheriv('aes-128-gcm', cek, nonce);
  const ciphertext = Buffer.concat([cipher.update(plaintext), cipher.final(), cipher.getAuthTag()]);

  // Header: salt (16) || rs (4, uint32be=4096) || idlen (1, =65) || keyid (65)
  const rs = Buffer.alloc(4);
  rs.writeUInt32BE(4096, 0);
  const header = Buffer.concat([salt, rs, Buffer.from([localPub.length]), localPub]);
  return Buffer.concat([header, ciphertext]);
}

function sendOne(sub, payloadStr, pubKeyB64Url, privKeyPem) {
  return new Promise((resolve) => {
    try {
      const body = encryptRfc8291(payloadStr, sub.p256dh, sub.auth);
      const authHeader = buildVapidAuth(sub.endpoint, pubKeyB64Url, privKeyPem);
      const u = new URL(sub.endpoint);
      const lib = u.protocol === 'https:' ? https : http;
      const req = lib.request(u, {
        method: 'POST',
        timeout: 8000,
        headers: {
          'Authorization': authHeader,
          'Content-Encoding': 'aes128gcm',
          'Content-Type': 'application/octet-stream',
          'Content-Length': body.length,
          'TTL': '120',
          'Urgency': 'high'
        }
      }, (res) => {
        let chunks = '';
        res.on('data', (c) => { chunks += c; });
        res.on('end', () => resolve({ endpoint: sub.endpoint, status: res.statusCode, body: chunks.slice(0, 120) }));
      });
      req.on('error', (e) => resolve({ endpoint: sub.endpoint, status: 0, error: e.message }));
      req.on('timeout', () => { req.destroy(); resolve({ endpoint: sub.endpoint, status: 0, error: 'timeout' }); });
      req.write(body);
      req.end();
    } catch (e) {
      resolve({ endpoint: sub.endpoint, status: 0, error: e.message });
    }
  });
}

let input = '';
process.stdin.setEncoding('utf8');
process.stdin.on('data', (d) => { input += d; });
process.stdin.on('end', async () => {
  try {
    const job = JSON.parse(input);
    const payloadStr = JSON.stringify(job.payload || {});
    const subs = Array.isArray(job.subscriptions) ? job.subscriptions : [];
    const results = await Promise.all(subs.map((s) => sendOne(s, payloadStr, job.pubKey, job.privKeyPem)));
    process.stdout.write(JSON.stringify({ ok: true, results }));
  } catch (e) {
    process.stdout.write(JSON.stringify({ ok: false, error: e.message }));
    process.exitCode = 1;
  }
});
