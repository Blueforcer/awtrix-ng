const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const zlib = require('node:zlib');
const { boot, goto, flush } = require('./harness');

const header = fs.readFileSync(path.join(__dirname, '../../src/transport/http/WebUiAsset.h'), 'utf8');
function asset(name) {
  const match = header.match(new RegExp(name + '_GZ\\[\\] PROGMEM = \\{([\\s\\S]*?)\\};'));
  assert.ok(match, 'embedded asset exists');
  return zlib.gunzipSync(Buffer.from(match[1].match(/0x[\da-f]+/g).map(Number))).toString('utf8');
}

(async () => {
  for (const full of [false, true]) {
    const html = asset(full ? 'WEBUI_FULL' : 'WEBUI');
    const { window, store } = await boot({ html, caps: {
      transitions: [], audio: { mp3: full, rtttl: true, radio: full }, voice: full, oauth: true,
      microphone: full, display: { width: full ? 52 : 32, height: full ? 16 : 8 }
    }, oauth: () => [{ apps: [] }, 200] });
    try {
      if (full) store.settings.musicSource = 'auto';
      await goto(window, '#/system');
      assert.ok(window.document.querySelector('#sec-hub'), 'shared system controls render');
      assert.equal(!!window.document.querySelector('#sec-voice'), full, 'voice card matches the platform');
      const fields = [...window.document.querySelectorAll('.frow .key')].map(node => node.textContent);
      assert.equal(fields.includes('musicSource'), full, 'music-source field matches the platform');
      const rules = [...window.document.styleSheets].flatMap(sheet => [...sheet.cssRules]);
      assert.equal(rules.some(rule => rule.selectorText?.includes('#sec-voice .ctl')), full,
        'voice styles ship only in the Linux asset');
      assert.equal(html.includes('musicSource'), full, 'music-source controls ship only in the Linux asset');
      assert.equal(html.includes('clockFace'), full, 'clock-face controls ship only in the Linux asset');
      assert.ok(html.includes('/api/v1/secrets'), 'script keys ship in both assets, for clocks with a script host');
      await goto(window, '#/apps');
      assert.ok(store.oauthCalls.some(c => c.method === 'GET' && c.path === '/api/v1/oauth'),
        "sign-in sections follow the clock's capabilities in both assets");
    } finally {
      window.close();
    }
  }
  const { window, store } = await boot({
    device: { ipAddress: '0.0.0.0' },
    system: { wifiSsid: '', wifiAuth: 'personal', wifiEapUser: '', wifiEapTrust: 'ca',
      wifiEapCa: '', hostname: '' }
  });
  try {
    await goto(window, '#/system');
    const row = key => [...window.document.querySelectorAll('.frow')]
      .find(node => node.querySelector('.key')?.textContent === key);
    assert.equal(row('wifiEapUser').style.display, 'none');
    const select = row('wifiAuth').querySelector('select');
    select.value = 'peap';
    select.dispatchEvent(new window.Event('input', { bubbles: true }));
    assert.equal(row('wifiEapUser').style.display, '');
    const set = (key, selector, value) => {
      const input = row(key).querySelector(selector);
      input.value = value;
      input.dispatchEvent(new window.Event('input', { bubbles: true }));
    };
    set('wifiSsid', 'input', 'work');
    set('wifiEapUser', 'input', 'alice');
    set('wifiEapPass', 'input', 'password');
    set('wifiEapTrust', 'select', 'unverified');
    window.document.querySelector('#savebar button.pri').click();
    await flush();
    assert.equal(store.systemPut.wifiAuth, 'peap');
    assert.equal(store.systemPut.wifiEapUser, 'alice');
    assert.equal(store.systemPut.wifiEapPass, 'password');
    assert.equal(store.systemPut.wifiEapTrust, 'unverified');
    assert.equal('wifiPass' in store.systemPut, false);
  } finally { window.close(); }
  console.log('build variants: ESP32 and Linux system pages passed');
})().catch(error => { console.error(error); process.exitCode = 1; });
