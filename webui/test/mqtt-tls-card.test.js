/* MQTT over TLS on the System page: the client certificate rows (what is installed, a field for
   the certificate file and one for its key file, confirmed removal) and the TLS reasons on the
   connection line.
   Run: node mqtt-tls-card.test.js */
const { boot, goto, flush } = require(process.env.HARNESS || './harness');
const assert = require('node:assert/strict');

const audio = { rtttl: true, track: false, mp3: true, radio: true };
const LEAF = '-----BEGIN CERTIFICATE-----\nMIIBleaf\n-----END CERTIFICATE-----\n';
const CA = '-----BEGIN CERTIFICATE-----\nMIIBca\n-----END CERTIFICATE-----\n';
const KEY = '-----BEGIN PRIVATE KEY-----\nMIGHkey\n-----END PRIVATE KEY-----\n';
const END = '2027-03-01T10:00:00Z';
const client = state => ({ state, subject: 'CN=kitchen,O=Home', issuer: 'CN=Home CA', notAfter: END });
const offline = error => ({ enabled: true, state: 'offline', host: 'broker.local', endpoint: '', attempts: 1,
                            retryInMs: 0, connects: 0, error, lastError: error });

function mock(window, tls) {
  const device = window.fetch, log = [];
  window.fetch = async (url, o = {}) => {
    const path = String(url), method = (o.method || 'GET').toUpperCase();
    if (!path.startsWith('/api/v1/mqtt/tls')) return device(url, o);
    log.push({ method, path, body: o.body ? JSON.parse(o.body) : null });
    if (path === '/api/v1/mqtt/tls/client' && method === 'PUT') tls.client = client('valid');
    else if (path === '/api/v1/mqtt/tls/client' && method === 'DELETE') tls.client = null;
    else if (path !== '/api/v1/mqtt/tls' || method !== 'GET') return new Response('{}', { status: 405 });
    return new Response(JSON.stringify(tls));
  };
  return log;
}

async function open(tls, mqtt = offline(null)) {
  const { window } = await boot({
    caps: { transitions: [], audio, mqttTls: true },
    system: { hostname: 'awtrix-ng', mqttEnabled: true, mqttHost: 'broker.local', mqttPort: 8883,
              mqttTls: true, mqttTlsPin: '' },
    device: { mqtt },
  });
  const log = mock(window, tls);
  await goto(window, '#/system');
  await flush(120);
  const sec = window.document.querySelector('#sec-mqtt');
  const row = label => [...sec.querySelectorAll('.frow')].find(r => r.querySelector('.l1 b').textContent === label);
  const button = (r, label) => [...r.querySelectorAll('button')].find(b => b.textContent === label);
  const status = row('Client certificate'), certRow = row('Certificate file'), keyRow = row('Private key file');
  return {
    window, log, tr: window.eval('t'), row,
    badge: status.querySelector('.badge'),
    remove: button(status, window.eval('t')('del')),
    cert: { row: certRow, name: certRow.querySelector('.badge'), input: certRow.querySelector('input[type=file]') },
    key: { row: keyRow, name: keyRow.querySelector('.badge'), input: keyRow.querySelector('input[type=file]') },
    upload: button(keyRow, 'Upload'),
  };
}

// The UI reads a picked file with text(), which every browser has.
async function pick(c, field, name, text) {
  Object.defineProperty(field.input, 'files', { configurable: true, value: [{ name, text: async () => text }] });
  field.input.dispatchEvent(new c.window.Event('change'));
  await flush(80);
}

const puts = c => c.log.filter(l => l.method === 'PUT');

(async () => {
  let c = await open({ ca: 'public', pending: null, client: null });
  try {
    assert.equal(c.badge.textContent, 'None');
    assert.equal(c.remove.style.display, 'none', 'nothing to delete yet');
    assert.equal(c.cert.name.textContent, 'No file');
    assert.equal(c.key.name.textContent, 'No file');
    assert.ok(c.upload.disabled, 'nothing to upload yet');
    assert.ok(c.cert.input.accept.includes('.crt') && c.key.input.accept.includes('.key'));

    await pick(c, c.cert, 'client.key', KEY);
    assert.equal(c.cert.name.textContent, 'No file', 'a key is not taken as the certificate');
    await pick(c, c.cert, 'client.crt', LEAF + CA);
    assert.equal(c.cert.name.textContent, 'client.crt');
    assert.ok(c.upload.disabled, 'the key is still missing');
    await pick(c, c.key, 'client.crt', LEAF);
    assert.equal(c.key.name.textContent, 'No file', 'a certificate is not taken as the key');
    await pick(c, c.key, 'client.key', KEY);
    assert.equal(c.key.name.textContent, 'client.key');
    assert.ok(!c.upload.disabled, 'both chosen');
    assert.equal(puts(c).length, 0, 'choosing sends nothing');

    c.upload.click(); await flush(80);
    assert.deepEqual(puts(c), [{ method: 'PUT', path: '/api/v1/mqtt/tls/client',
                                 body: { certificate: LEAF + CA, key: KEY } }],
                     'Upload sends each file as it is');
    assert.ok(c.badge.textContent.startsWith('kitchen · until '), c.badge.textContent);
    assert.ok(c.badge.textContent.includes('2027'));
    assert.equal(c.badge.className, 'badge');
    assert.ok(c.badge.title.includes('CN=kitchen,O=Home') && c.badge.title.includes('Issued by CN=Home CA'));
    assert.equal(c.remove.style.display, '');
    assert.equal(c.cert.name.textContent, 'No file', 'the fields are empty again');
    assert.equal(c.key.name.textContent, 'No file');
    assert.ok(c.upload.disabled);

    c.remove.click(); await flush();
    assert.ok(!c.log.some(l => l.method === 'DELETE'), 'the first click only asks for confirmation');
    c.remove.click(); await flush();
    assert.deepEqual(c.log.filter(l => l.method === 'DELETE'),
                     [{ method: 'DELETE', path: '/api/v1/mqtt/tls/client', body: null }]);
    assert.equal(c.badge.textContent, 'None');
    assert.equal(c.remove.style.display, 'none');
  } finally { c.window.close(); }

  const states = [['expiring', 'badge warn', 'kitchen · expires '], ['expired', 'badge bad', 'kitchen · expired '],
                  ['unusable', 'badge bad', 'Unusable']];
  for (const [state, className, text] of states) {
    c = await open({ ca: 'uploaded', pending: null, client: client(state) });
    try {
      assert.equal(c.badge.className, className, state);
      assert.ok(c.badge.textContent.startsWith(text), state + ': ' + c.badge.textContent);
      assert.equal(c.remove.style.display, '', 'a stored certificate can always be deleted');
    } finally { c.window.close(); }
  }

  const reasons = { brokerNotTrusted: 'mqeTrust', certificateRequired: 'mqeCertNeeded',
                    certificateRejected: 'mqeCertRejected', tlsFailed: 'mqeTls' };
  for (const [error, key] of Object.entries(reasons)) {
    c = await open({ ca: 'public', pending: null, client: null }, offline(error));
    try {
      const line = c.row(c.tr('mqStatus')).querySelector('.badge').textContent;
      assert.notEqual(c.tr(key), key, key + ' has a text');
      assert.ok(line.includes(c.tr(key)), error + ': ' + line);
    } finally { c.window.close(); }
  }

  console.log('mqtt tls card: client certificate and key fields, upload, badge, removal and TLS reasons passed');
})().catch(e => { console.error(e); process.exit(1); });
