/* MQTT over TLS on the System page: the client certificate row (upload from one file or two,
   its badge and confirmed removal) and the TLS reasons on the connection line.
   Run: node mqtt-tls-card.test.js */
const { boot, goto, flush } = require(process.env.HARNESS || './harness');
const assert = require('node:assert/strict');

const audio = { rtttl: true, track: false, mp3: true, radio: true };
const LEAF = '-----BEGIN CERTIFICATE-----\nMIIBleaf\n-----END CERTIFICATE-----';
const CA = '-----BEGIN CERTIFICATE-----\nMIIBca\n-----END CERTIFICATE-----';
const KEY = '-----BEGIN PRIVATE KEY-----\nMIGHkey\n-----END PRIVATE KEY-----';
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
  const certRow = row('Client certificate');
  return {
    window, log, tr: window.eval('t'), row, certRow,
    badge: certRow.querySelector('.badge'),
    input: certRow.querySelector('input[type=file]'),
    remove: [...certRow.querySelectorAll('button')].find(b => b.textContent === window.eval('t')('del')),
  };
}

// The UI reads a picked file with text(), which every browser has.
async function pick(c, ...texts) {
  const files = texts.map((text, i) => ({ name: 'file' + i + '.pem', text: async () => text }));
  Object.defineProperty(c.input, 'files', { configurable: true, value: files });
  c.input.dispatchEvent(new c.window.Event('change'));
  await flush(80);
}

const puts = c => c.log.filter(l => l.method === 'PUT');

(async () => {
  let c = await open({ ca: 'public', pending: null, client: null });
  try {
    assert.equal(c.badge.textContent, 'None');
    assert.equal(c.remove.style.display, 'none', 'nothing to delete yet');
    assert.ok(c.input.accept.includes('.key'));

    await pick(c, LEAF + '\n' + KEY + '\n' + CA + '\n');
    assert.deepEqual(puts(c), [{ method: 'PUT', path: '/api/v1/mqtt/tls/client',
                                 body: { certificate: LEAF + '\n' + CA, key: KEY } }],
                     'one file: the key goes alone, the certificates keep their order');
    assert.ok(c.badge.textContent.startsWith('kitchen · until '), c.badge.textContent);
    assert.ok(c.badge.textContent.includes('2027'));
    assert.equal(c.badge.className, 'badge');
    assert.ok(c.badge.title.includes('CN=kitchen,O=Home') && c.badge.title.includes('Issued by CN=Home CA'));
    assert.equal(c.remove.style.display, '');

    await pick(c, KEY, LEAF);
    assert.deepEqual(puts(c)[1].body, { certificate: LEAF, key: KEY }, 'two files, in any order');

    await pick(c, LEAF);
    await pick(c, LEAF + '\n' + KEY + '\n' + KEY.replace('MIGHkey', 'MIGHother'));
    await pick(c, KEY);
    assert.equal(puts(c).length, 2, 'without exactly one key and a certificate nothing is sent');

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

  console.log('mqtt tls card: client certificate upload, badge, removal and TLS reasons passed');
})().catch(e => { console.error(e); process.exit(1); });
