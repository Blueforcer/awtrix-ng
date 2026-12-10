const { boot, goto, flush } = require('./harness');

// The mock backend has no moodlight route, so capture PUT/DELETE here and
// mirror the reply into store.display the way the firmware would: a PUT
// stores color (or white for a kelvin-only body) and brightness, a DELETE
// clears it. GET /api/v1/display then reports it back to the poller.
function captureMoodlight(window, store) {
  const calls = [];
  const device = window.fetch;
  window.fetch = (url, o = {}) => {
    const method = (o.method || 'GET').toUpperCase();
    if (String(url) === '/api/v1/display/moodlight' && (method === 'PUT' || method === 'DELETE')) {
      const body = o.body ? JSON.parse(o.body) : null;
      calls.push({ method, body, raw: o.body || '' });
      store.display.moodlight = method === 'PUT'
        ? { color: (body && body.color) || '#FFFFFF', brightness: body && body.brightness }
        : null;
      return Promise.resolve({ ok: true, status: 200, text: async () => '{"ok":true}' });
    }
    return device(url, o);
  };
  return calls;
}

let pass = 0, fail = 0;
function assert(cond, msg) {
  if (cond) pass++;
  else { fail++; console.error('  ✗ ' + msg); }
}

async function openDashboard(moodlight) {
  const ctx = await boot();
  ctx.store.display = { power: true, overlay: null, overlaySettings: { speed: 1 }, moodlight };
  const calls = captureMoodlight(ctx.window, ctx.store);
  await goto(ctx.window, '#/system');
  await goto(ctx.window, '#/');
  await flush(40);
  const section = () => ctx.window.document.querySelector('#moodlight');
  const q = sel => section().querySelector(sel);
  return {
    ...ctx, calls, section,
    onSwitch: () => q('input[aria-label="On"]'),
    kelvinRadio: () => q('input[name="moodSource"][value="kelvin"]'),
    colorRadio: () => q('input[name="moodSource"][value="color"]'),
    colorInput: () => q('input[type="color"]'),
    kelvinNum: () => q('input[type="number"]'),
    kelvinRange: () => q('input[type="range"][aria-label="Kelvin"]'),
    moodBri: () => q('input[type="range"][aria-label="Mood-light brightness"]'),
    saveBtn: () => [...section().querySelectorAll('button')].find(b => b.textContent === 'Save'),
  };
}

const fire = (window, node, type) =>
  node.dispatchEvent(new window.Event(type, { bubbles: true }));

function chooseSource(d, kelvin) {
  d.kelvinRadio().checked = kelvin;
  d.colorRadio().checked = !kelvin;
  fire(d.window, kelvin ? d.kelvinRadio() : d.colorRadio(), 'change');
}

async function testOnOffRoundTrip() {
  const d = await openDashboard(null);
  assert(!!d.section(), 'dashboard shows the mood-light section');
  assert(d.section().textContent.includes('kelvin wins'),
    'help text says kelvin wins when both are sent');
  assert(d.section().textContent.includes('does not report the current kelvin'),
    'help text says the clock does not report the current kelvin');
  const sw = d.onSwitch();
  assert(sw && !sw.checked, 'switch is off when the mood light is off');

  sw.checked = true;
  fire(d.window, sw, 'change');
  await flush(40);
  assert(d.calls.length === 1 && d.calls[0].method === 'PUT',
    'switching on PUTs to the moodlight endpoint');
  assert(d.calls[0].body && d.calls[0].body.color === '#FFFFFF' && d.calls[0].body.brightness === 120,
    'turning on sends the default color and brightness, got ' + JSON.stringify(d.calls[0].body));
  assert(sw.checked, 'switch stays on after a successful PUT');

  sw.checked = false;
  fire(d.window, sw, 'change');
  await flush(40);
  assert(d.calls.length === 2 && d.calls[1].method === 'DELETE',
    'switching off DELETEs the moodlight endpoint');
  assert(!d.calls[1].raw, 'switching off sends no body');
  assert(!sw.checked, 'switch is off after DELETE');

  sw.checked = true;
  fire(d.window, sw, 'change');
  await flush(40);
  assert(d.calls.length === 3 && d.calls[2].method === 'PUT',
    'switching on again PUTs again');
  d.window.close();
}

async function testKelvinColorExclusivity() {
  const d = await openDashboard({ color: '#FF0000', brightness: 200 });
  assert(d.onSwitch().checked, 'switch is on when the mood light is on');
  assert(d.colorInput().value.toUpperCase() === '#FF0000',
    'color picker shows the reported color');
  assert(Number(d.moodBri().value) === 200, 'brightness slider shows the reported brightness');

  chooseSource(d, true);
  d.kelvinNum().value = '3000';
  fire(d.window, d.kelvinNum(), 'input');
  await flush(20);
  assert(Number(d.kelvinRange().value) === 3000, 'kelvin slider follows the number field');
  d.saveBtn().click();
  await flush(40);
  let put = d.calls.filter(c => c.method === 'PUT').at(-1);
  assert(put && put.body.kelvin === 3000, 'kelvin mode sends the kelvin value');
  assert(put && !('color' in put.body), 'kelvin mode never sends color');
  assert(put && put.body.brightness === 200,
    'kelvin mode sends the last-known brightness instead of dropping it');

  chooseSource(d, false);
  d.colorInput().value = '#0000ff';
  fire(d.window, d.colorInput(), 'input');
  d.saveBtn().click();
  await flush(40);
  put = d.calls.filter(c => c.method === 'PUT').at(-1);
  assert(put && put.body.color === '#0000FF', 'color mode sends the picked color');
  assert(put && !('kelvin' in put.body), 'color mode never sends kelvin');
  assert(put && put.body.brightness === 200, 'color mode keeps the last-known brightness');
  assert(d.calls.filter(c => c.method === 'PUT')
    .every(c => !('kelvin' in c.body && 'color' in c.body)),
    'no PUT ever carried both kelvin and color');
  d.window.close();
}

async function testEmptyBodyNeverSent() {
  const d = await openDashboard(null);
  const sw = d.onSwitch();
  sw.checked = true;
  fire(d.window, sw, 'change');
  await flush(40);
  d.saveBtn().click();
  await flush(40);
  chooseSource(d, true);
  d.saveBtn().click();
  await flush(40);
  const puts = d.calls.filter(c => c.method === 'PUT');
  assert(puts.length === 3, 'on, Save and kelvin Save each PUT once (' + puts.length + ')');
  assert(puts.every(c => c.raw && c.raw !== '{}' && Object.keys(c.body).length > 0),
    'every PUT body is non-empty and not {}');
  d.window.close();
}

async function testBrightnessClamp() {
  const d = await openDashboard(null);
  const bri = d.moodBri();
  bri.value = '300';
  fire(d.window, bri, 'input');
  const sw = d.onSwitch();
  sw.checked = true;
  fire(d.window, sw, 'change');
  await flush(40);
  let put = d.calls.filter(c => c.method === 'PUT').at(-1);
  assert(put && put.body.brightness === 255,
    'a slider value above 255 is sent as 255, got ' + (put && put.body.brightness));

  bri.value = '-5';
  fire(d.window, bri, 'input');
  d.saveBtn().click();
  await flush(40);
  put = d.calls.filter(c => c.method === 'PUT').at(-1);
  assert(put && put.body.brightness === 0,
    'a slider value below 0 is sent as 0, got ' + (put && put.body.brightness));
  assert(d.calls.filter(c => c.method === 'PUT')
    .every(c => c.body.brightness >= 0 && c.body.brightness <= 255),
    'every PUT brightness stays inside 0-255');

  chooseSource(d, true);
  d.kelvinNum().value = '999999';
  fire(d.window, d.kelvinNum(), 'input');
  fire(d.window, d.kelvinNum(), 'change');
  d.saveBtn().click();
  await flush(40);
  put = d.calls.filter(c => c.method === 'PUT').at(-1);
  assert(put && put.body.kelvin === 40000,
    'a kelvin value above 40000 is sent as 40000, got ' + (put && put.body.kelvin));
  d.window.close();
}

async function main() {
  await testOnOffRoundTrip();
  await testKelvinColorExclusivity();
  await testEmptyBodyNeverSent();
  await testBrightnessClamp();
  await flush(20);
  console.log(`moodlight: ${pass} passed, ${fail} failed`);
  process.exit(fail ? 1 : 0);
}
main();
