const { boot, goto, flush, useFakeTimers } = require('./harness');
const restoreTimers = useFakeTimers();

// The mock backend has no moodlight route, so capture PUT/DELETE here and
// mirror the reply into store.display the way the firmware would: a PUT
// stores color (or white for a kelvin-only body) and brightness, a DELETE
// clears it. GET /api/v1/display then reports it back to the poller.
function captureMoodlight(window, store, ctl = {}) {
  const calls = [];
  const device = window.fetch;
  const answer = (method, body) => {
    store.display.moodlight = method === 'PUT'
      ? { color: (body && body.color) || '#FFFFFF', brightness: body && body.brightness }
      : null;
    return { ok: true, status: 200, text: async () => '{"ok":true}' };
  };
  window.fetch = (url, o = {}) => {
    const method = (o.method || 'GET').toUpperCase();
    if (String(url) === '/api/v1/display/moodlight' && (method === 'PUT' || method === 'DELETE')) {
      const body = o.body ? JSON.parse(o.body) : null;
      calls.push({ method, body, raw: o.body || '' });
      // ctl.fail: that method's request rejects, as a dropped connection would.
      if (ctl.fail === method) return Promise.reject(new Error('network down'));
      // ctl.hold: keep the request pending until the test calls ctl.release().
      if (ctl.hold === method) return new Promise(resolve => {
        ctl.release = () => resolve(answer(method, body));
      });
      return Promise.resolve(answer(method, body));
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

async function openDashboard(moodlight, ctl) {
  const ctx = await boot();
  ctx.store.display = { power: true, overlay: null, overlaySettings: { speed: 1 }, moodlight };
  const calls = captureMoodlight(ctx.window, ctx.store, ctl);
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

const displayGets = d => d.netlog.filter(l => l === 'GET /api/v1/display').length;

// Advance fake time until the dashboard poller fetches the display again.
async function awaitNextPoll(d, before) {
  for (let i = 0; i < 60 && displayGets(d) <= before; i++) await flush(100);
  assert(displayGets(d) > before, 'a poll fetched /api/v1/display again');
}

// A poll that arrives while a moodlight PUT is still in flight reports the
// pre-PUT state; it must not flip the switch the user just toggled.
async function testPollDuringPendingPut() {
  const ctl = { hold: 'PUT' };
  const d = await openDashboard(null, ctl);
  const sw = d.onSwitch();
  assert(sw && !sw.checked, 'switch is off before the held PUT');
  const before = displayGets(d);
  sw.checked = true;
  fire(d.window, sw, 'change');
  await flush(40);
  assert(d.calls.length === 1 && d.calls[0].method === 'PUT',
    'the PUT was issued and is held pending');
  assert(sw.checked, 'switch shows the toggled state while the PUT is pending');
  await awaitNextPoll(d, before);
  assert(sw.checked, 'a stale poll during the pending PUT does not flip the switch back');
  assert(!d.store.display.moodlight, 'the held PUT has not reached the device yet');
  ctl.release();
  await flush(40);
  assert(sw.checked, 'switch stays on once the PUT lands');
  const beforeRelease = displayGets(d);
  await awaitNextPoll(d, beforeRelease);
  assert(sw.checked, 'the next poll keeps the switch on (moodOn settled true)');
  d.window.close();
}

async function testFailedPutReverts() {
  const ctl = { fail: 'PUT' };
  const d = await openDashboard(null, ctl);
  const sw = d.onSwitch();
  assert(sw && !sw.checked, 'switch is off before the failing PUT');
  sw.checked = true;
  fire(d.window, sw, 'change');
  await flush(40);
  assert(d.calls.some(c => c.method === 'PUT'), 'the failing PUT was attempted');
  assert(!sw.checked, 'switch reverts off when the PUT fails');
  assert(!d.store.display.moodlight, 'a failed PUT leaves the device off');
  const before = displayGets(d);
  await awaitNextPoll(d, before);
  assert(!sw.checked, 'a poll after the failed PUT keeps the switch off');
  ctl.fail = null;
  sw.checked = true;
  fire(d.window, sw, 'change');
  await flush(40);
  assert(sw.checked, 'switch turns on after a successful PUT');
  ctl.fail = 'PUT';
  d.saveBtn().click();
  await flush(40);
  assert(sw.checked, 'switch stays on when a Save PUT fails');
  d.window.close();
}

async function testFailedDeleteReverts() {
  const ctl = { fail: 'DELETE' };
  const d = await openDashboard({ color: '#FF0000', brightness: 200 }, ctl);
  const sw = d.onSwitch();
  assert(sw && sw.checked, 'switch is on before the failing DELETE');
  sw.checked = false;
  fire(d.window, sw, 'change');
  await flush(40);
  assert(d.calls.some(c => c.method === 'DELETE'), 'the failing DELETE was attempted');
  assert(sw.checked, 'switch reverts on when the DELETE fails');
  assert(d.store.display.moodlight && d.store.display.moodlight.color === '#FF0000',
    'a failed DELETE leaves the device on');
  const before = displayGets(d);
  await awaitNextPoll(d, before);
  assert(sw.checked, 'a poll after the failed DELETE keeps the switch on');
  ctl.fail = null;
  sw.checked = false;
  fire(d.window, sw, 'change');
  await flush(40);
  assert(!sw.checked, 'switch turns off after a successful DELETE');
  assert(!d.store.display.moodlight, 'a successful DELETE clears the device');
  d.window.close();
}

// While the kelvin field is focused with a typed value, a poll reporting a
// different color and brightness must not clobber what the user is typing.
async function testKelvinFieldSurvivesPoll() {
  const d = await openDashboard({ color: '#FF0000', brightness: 200 });
  chooseSource(d, true);
  const num = d.kelvinNum();
  num.focus();
  num.value = '3000';
  fire(d.window, num, 'input');
  await flush(20);
  assert(d.window.document.activeElement === num, 'the kelvin field holds focus while typing');
  d.store.display.moodlight = { color: '#00FF00', brightness: 55 };
  const before = displayGets(d);
  await awaitNextPoll(d, before);
  assert(num.value === '3000', 'a poll does not clobber the typed kelvin value');
  assert(Number(d.kelvinRange().value) === 3000, 'a poll does not move the kelvin slider');
  assert(Number(d.moodBri().value) === 200,
    'a poll does not move the brightness slider while typing');
  assert(d.colorInput().value.toUpperCase() === '#FF0000',
    'a poll does not repaint the color while typing');
  num.blur();
  const beforeBlur = displayGets(d);
  await awaitNextPoll(d, beforeBlur);
  assert(Number(d.moodBri().value) === 55, 'after blur the next poll paints the reported brightness');
  assert(d.colorInput().value.toUpperCase() === '#00FF00',
    'after blur the next poll paints the reported color');
  d.window.close();
}

async function main() {
  await testOnOffRoundTrip();
  await testKelvinColorExclusivity();
  await testEmptyBodyNeverSent();
  await testBrightnessClamp();
  await testPollDuringPendingPut();
  await testFailedPutReverts();
  await testFailedDeleteReverts();
  await testKelvinFieldSurvivesPoll();
  await flush(20);
  console.log(`moodlight: ${pass} passed, ${fail} failed`);
  restoreTimers();
  process.exit(fail ? 1 : 0);
}
main();
