const { boot, goto, flush } = require('./harness');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const audio = { rtttl: true, track: false, mp3: true, radio: true };
const PIPES = [
  { id: 'p1', name: 'Speech', stt_engine: 'stt.whisper', tts_engine: 'tts.piper' },
  { id: 'p2', name: 'Text only', stt_engine: null, tts_engine: null },
];
const HA = { url: 'http://ha.local:8123', tokenSet: true };

// The wake word route as the clock answers it: the release's word or one upload, and why an upload is not used.
function wordRoute(window, vc, log, method, o) {
  const form = o.body instanceof window.FormData ? [...o.body.keys()] : null;
  log.push({ method, word: true, form, headers: o.headers || {} });
  const word = vc.word || (vc.word = { error: '' });
  if (method === 'POST') {
    if (vc.rejectWord) return new Response(JSON.stringify({ error: { code: 'validationFailed', message: vc.rejectWord } }), { status: 400 });
    Object.assign(vc, { wakeWordName: 'Hey Mycroft', wakeWordUploaded: true });
    word.error = '';
  } else if (method === 'DELETE') {
    Object.assign(vc, { wakeWordName: 'Hey Awtrix', wakeWordUploaded: false });
    word.error = '';
  }
  return new Response(JSON.stringify({ name: vc.wakeWordName, uploaded: vc.wakeWordUploaded, bytes: 47336, maxBytes: 524288, error: word.error }));
}

function voiceMock(window, vc) {
  const device = window.fetch, log = [];
  window.fetch = async (url, o = {}) => {
    const p = String(url), method = (o.method || 'GET').toUpperCase();
    if (p === '/api/v1/voice/wake-word') return wordRoute(window, vc, log, method, o);
    if (p !== '/api/v1/voice') return device(url, o);
    if (method === 'GET') { log.push({ method }); return new Response(JSON.stringify(vc)); }
    const body = JSON.parse(o.body);
    log.push({ method, body, headers: o.headers || {} });
    const next = { ...vc.config, ...body };
    if (body.clearToken) next.tokenSet = false;
    if (body.token) next.tokenSet = true;
    if (vc.reject) return new Response(JSON.stringify({ error: { code: 'validationFailed', field: vc.reject, message: 'invalid value' } }), { status: 422 });
    for (const k of ['wakeWord', 'wakeSensitivity', 'wakeCutoff', 'wakeInterrupts', 'earlyAnswer', 'reportExchanges', 'listenAfterAgent', 'look', 'confirm', 'confirmAreas', 'url', 'pipeline', 'device', 'tokenSet', 'assistant']) vc.config[k] = next[k];
    return new Response('{"ok":true}');
  };
  return log;
}

function state(overrides = {}) {
  return { state: 'offline', error: '', lastError: '', pipelines: [], areas: [], areasError: '', wakeWordAvailable: true, wakeListening: false, assistantApps: [], ...overrides,
    config: { wakeWord: false, wakeSensitivity: 'normal', wakeCutoff: null, wakeInterrupts: true, earlyAnswer: true, reportExchanges: false, listenAfterAgent: false, look: 'house', confirm: 'speech', confirmAreas: [], url: '', pipeline: '', device: '', tokenSet: false, assistant: 'ha', ...overrides.config } };
}

const ready = (overrides = {}) => state({ state: 'ready', pipelines: PIPES, ...overrides, config: { ...HA, ...overrides.config } });

async function open(voice, vc) {
  const { window } = await boot({ caps: { transitions: [], audio, voice } });
  const log = voiceMock(window, vc);
  await goto(window, '#/system');
  await flush(80);
  const sec = window.document.querySelector('#sec-voice');
  const buttons = sec ? [...sec.querySelectorAll('button')] : [];
  const selects = sec ? [...sec.querySelectorAll('select')] : [];
  const tr = window.eval('t');
  const shown = node => {
    for (let n = node; n; n = n.parentElement) if (n.style?.display === 'none') return false;
    return true;
  };
  const status = sec && sec.querySelector('.badge');
  const wake = sec && sec.querySelector('input[type=checkbox]');
  const early = sec && [...sec.querySelectorAll('.frow')].find(r => r.textContent.includes(tr('vcEarly')))?.querySelector('input[type=checkbox]');
  const stop = sec && [...sec.querySelectorAll('.frow')].find(r => r.textContent.includes(tr('vcStop')))?.querySelector('input[type=checkbox]');
  const report = sec && [...sec.querySelectorAll('.frow')].find(r => r.textContent.includes(tr('vcReport')))?.querySelector('input[type=checkbox]');
  const listen = sec && [...sec.querySelectorAll('.frow')].find(r => r.textContent.includes(tr('vcListen')))?.querySelector('input[type=checkbox]');
  const confirmSel = sec && sec.querySelector('select[aria-label="' + tr('vcConfirm') + '"]');
  const lookSel = sec && sec.querySelector('select[aria-label="' + tr('vcLook') + '"]');
  const areasRow = sec && [...sec.querySelectorAll('.frow')].find(r => r.querySelector('.days'));
  const wordIn = sec && sec.querySelector('input[type=file]'), wordRow = wordIn && wordIn.closest('.frow');
  return { window, log, vc, sec, tr, shown, status,
    posts: () => log.filter(l => l.method === 'POST' && !l.word),
    toast: () => [...window.document.querySelectorAll('.toast')].pop()?.textContent || '',
    hint: status && status.closest('.frow').querySelector('.help'),
    url: sec && sec.querySelector('input[inputmode=url]'), token: sec && sec.querySelector('input[type=password]'),
    dev: sec && sec.querySelector('input[placeholder="' + tr('vcDevP') + '"]'),
    wake, wakeHint: wake && wake.closest('.frow').querySelector('.help'),
    early, earlyHint: early && early.closest('.frow').querySelector('.help'),
    stop, stopHint: stop && stop.closest('.frow').querySelector('.help'),
    report, reportHint: report && report.closest('.frow').querySelector('.help'),
    listen, listenHint: listen && listen.closest('.frow').querySelector('.help'),
    look: lookSel, lookHint: lookSel && lookSel.closest('.frow').querySelector('.help'),
    confirm: confirmSel, areasRow, areasHint: areasRow && areasRow.querySelector('.help'),
    areaBoxes: () => [...(areasRow ? areasRow.querySelectorAll('label.daybox') : [])].map(l => ({ name: l.textContent, box: l.querySelector('input') })),
    wordIn, word: wordRow && wordRow.querySelector('.badge'), wordHint: wordRow && wordRow.querySelector('.help'),
    wordBack: wordRow && [...wordRow.querySelectorAll('button')].find(b => b.textContent === tr('svBuiltin')),
    assist: selects[0], sens: selects[1], pipe: sec && sec.querySelector('select[aria-label="' + tr('vcPipe') + '"]'), cut: sec && sec.querySelector('input[type=number]'),
    box: sec && sec.querySelector('details'),
    connect: buttons.find(b => b.textContent === tr('vcConnect')),
    clear: buttons.find(b => b.textContent === tr('seRemove')) };
}

async function visit(voice, vc, check) {
  const c = await open(voice, vc);
  try {
    await check(c);
  } finally { c.window.close(); }
}

const card = (vc, check) => visit(true, vc, check);

async function pick(c, select, value) {
  select.value = value;
  select.dispatchEvent(new c.window.Event('change'));
  await flush(80);
}

async function type(c, input, value) {
  input.value = value;
  input.dispatchEvent(new c.window.Event('input'));
}

async function commit(c, input, value) {
  input.value = value;
  input.dispatchEvent(new c.window.Event('change'));
  await flush(80);
}

const wakeHelp = (c, word = 'Hey AWTRIX') => c.tr('vcWakeH').replace('{w}', word);

function choose(c, names) {
  const files = names.map(name => new c.window.File([new Uint8Array([1, 2, 3])], name));
  Object.defineProperty(c.wordIn, 'files', { configurable: true, value: files });
  c.wordIn.dispatchEvent(new c.window.Event('change'));
}

async function toggle(c, value) {
  c.wake.checked = value;
  c.wake.dispatchEvent(new c.window.Event('change'));
  await flush(80);
}

const repaint = c => toggle(c, false);

async function gating() {
  for (const voice of [undefined, false]) {
    await visit(voice, state(), async c => {
      assert.equal(c.sec, null, 'no card without the voice capability (' + voice + ')');
      assert.equal(c.log.length, 0, 'nothing is polled without the capability');
      assert.ok(c.window.document.querySelector('#sec-hub'), 'the rest of the page still renders');
    });
  }
}

async function homeAssistantFromScratch() {
  await card(state(), async c => {
    assert.ok(c.sec, 'the card appears with the capability');
    assert.equal(c.posts().length, 0, 'opening the page only reads the state');
    assert.equal(c.status.textContent, c.tr('vcUnset'), 'a new setup says so, not that a connection failed');
    assert.equal(c.hint.textContent, c.tr('vcUnsetH'), 'and what comes next');
    assert.equal(c.box.open, true, 'the fields are open');
    for (const node of [c.pipe, c.dev, c.clear, c.wake, c.sens, c.stop]) assert.equal(c.shown(node), false, 'and nothing else asks for attention');
    assert.equal(c.connect.disabled, true, 'nothing to connect with yet');

    await type(c, c.url, 'http://ha.local:8123');
    assert.equal(c.connect.disabled, true, 'an address alone does not connect');
    await type(c, c.token, 'secret');
    assert.equal(c.connect.disabled, false, 'an address and a token do');

    c.connect.click();
    await flush(80);
    const post = c.posts()[0];
    assert.deepEqual(post.body, { url: 'http://ha.local:8123', token: 'secret' }, 'Connect sends what it connects with');
    assert.equal(post.headers['X-Awtrix-Voice'], '1', 'the device only takes voice settings with this header');
    assert.equal(c.token.value, '', 'the token field empties');
    assert.equal(c.token.placeholder, c.tr('oaKeep'), 'and says it holds one');
    assert.equal(c.shown(c.clear), true, 'which can go again');
    assert.equal(c.status.textContent, c.tr('mqbusy'), 'an address and a token without a connection yet are connecting');
    assert.equal(c.box.open, true, 'the fields stay until it worked');
    assert.equal(c.shown(c.wake), true, 'the wake word comes with the setup');

    Object.assign(c.vc, { state: 'ready', pipelines: PIPES, wakeListening: false });
    await repaint(c);
    assert.equal(c.status.textContent, c.tr('vcready'), 'connected');
    assert.ok(c.status.classList.contains('good'));
    assert.equal(c.hint.textContent, '', 'and nothing to do');
    assert.equal(c.box.open, false, 'the fields close once it worked');
    assert.equal(c.shown(c.pipe), true, 'the list of assistants is there now');
    assert.equal(c.shown(c.dev), true, 'and the room');

    c.box.open = true;
    await repaint(c);
    assert.equal(c.box.open, true, 'opened by hand, the fields stay open');
  });

  await card(ready({ state: 'connecting', error: 'connectionLost' }), async typing => {
    assert.equal(typing.box.open, true);
    typing.url.focus();
    Object.assign(typing.vc, { state: 'ready', error: '' });
    await repaint(typing);
    assert.equal(typing.box.open, true, 'a connection that comes back does not close the field being typed in');
    typing.url.blur();
    await repaint(typing);
    assert.equal(typing.box.open, false, 'leaving the field it does');
    typing.vc.state = 'connecting';
    typing.vc.error = 'connectionLost';
    await repaint(typing);
    typing.token.focus();
    typing.token.value = 'secret';
    typing.token.dispatchEvent(new typing.window.KeyboardEvent('keydown', { key: 'Enter' }));
    await flush(80);
    typing.vc.state = 'ready';
    typing.vc.error = '';
    await repaint(typing);
    assert.equal(typing.box.open, false, 'Enter counts as done with typing');
  });
}

async function states() {
  await card(ready({ config: { pipeline: 'p1' } }), async c => {
    assert.equal(c.status.textContent, c.tr('vcready'));
    assert.equal(c.box.open, false, 'a working setup hides its fields');
    assert.equal(c.url.value, HA.url);
    assert.equal(c.pipe.value, 'p1');
    assert.deepEqual([...c.pipe.options].map(o => o.value), ['', 'p1'], 'only assistants with speech in and out');
    assert.equal(c.token.value, '', 'the token is never shown');
    assert.equal(c.connect.disabled, false, 'a saved token is enough to connect again');
  });

  for (const busy of ['starting', 'listening', 'processing', 'speaking']) {
    await card(ready({ state: busy }), async c => {
      assert.equal(c.status.textContent, c.tr('vc' + busy), 'a request shows ' + busy);
      assert.equal(c.hint.textContent, '', 'and needs no explanation');
      assert.equal(c.box.open, false);
    });
  }

  await card(ready({ state: 'error', error: 'tokenRejected' }), async c => {
    assert.equal(c.status.textContent, c.tr('vcetokenRejected'), 'the reason is translated');
    assert.ok(c.status.classList.contains('bad'));
    assert.equal(c.hint.textContent, c.tr('vcxtokenRejected'), 'and says what to do');
    assert.equal(c.box.open, true, 'the fields to fix it are open');
    assert.equal(c.shown(c.wake), true, 'a broken connection keeps the wake word switch');
  });

  await card(ready({ state: 'connecting', error: 'connectionLost', pipelines: [] }), async c => {
    assert.equal(c.status.textContent, c.tr('vceconnectionLost'), 'a retry keeps the reason');
    assert.equal(c.hint.textContent, c.tr('vcxconnectionLost'));
    assert.equal(c.box.open, true);
    assert.equal(c.shown(c.pipe), false, 'no list of assistants without a connection');
    assert.equal(c.shown(c.dev), false, 'and no room');
  });

  await card(ready({ state: 'error', error: 'pipelineIncomplete', config: { pipeline: 'gone' } }), async c => {
    assert.equal(c.status.textContent, c.tr('vcepipelineIncomplete'));
    assert.equal(c.box.open, true);
    assert.equal(c.shown(c.pipe), true, 'with a list known, another assistant can be picked');
    assert.equal(c.pipe.value, 'gone', 'a saved assistant HA no longer lists stays selected');
  });

  await card(ready({ error: 'microphoneUpdate' }), async c => {
    assert.equal(c.status.textContent, c.tr('vcemicrophoneUpdate'), 'a reason wins over Ready');
    assert.equal(c.box.open, false, 'the connection fields would not fix it');
  });

  await card(ready({ state: 'error', error: 'somethingNew' }), async c => {
    assert.equal(c.status.textContent, 'somethingNew', 'an unknown code from newer firmware still shows');
    assert.equal(c.hint.textContent, '');
  });

  await card(ready({ lastError: 'nothingUnderstood' }), async c => {
    assert.equal(c.status.textContent, c.tr('vcready'), 'a failed try leaves the clock ready');
    assert.ok(c.status.classList.contains('good'));
    assert.equal(c.hint.textContent, c.tr('vcLast') + ' ' + c.tr('vcenothingUnderstood') + '. ' + c.tr('vcxnothingUnderstood'), 'and says what went wrong');
    assert.ok(c.hint.classList.contains('warn'));
    assert.equal(c.box.open, false);
  });

  await card(ready({ state: 'error', lastError: 'audioTooSlow' }), async c => {
    assert.equal(c.status.textContent, c.tr('mqbusy'), 'right after a failed try it connects again');
    assert.ok(c.hint.textContent.includes(c.tr('vceaudioTooSlow')));
    assert.equal(c.box.open, false, 'without opening the fields');
  });

  await card(state({ error: 'configUnavailable', config: { assistant: 'off' } }), async c => {
    assert.equal(c.shown(c.status), true, 'unreadable settings show even though they read as off');
    assert.equal(c.status.textContent, c.tr('vceconfigUnavailable'));
  });
}

async function wakeWord() {
  await card(ready({ wakeListening: true }), async c => {
    assert.equal(c.wake.checked, false, 'the wake word starts off');
    assert.equal(c.wakeHint.textContent, wakeHelp(c), 'it keeps its microphone help');
    assert.equal(c.shown(c.sens), false, 'no sensitivity while it is off');
    await toggle(c, true);
    assert.deepEqual(c.posts().map(p => p.body), [{ wakeWord: true }], 'the switch saves at once and only itself');
    assert.equal(c.wake.checked, true, 'the switch shows what the device has');
    assert.equal(c.shown(c.sens), true, 'on, the sensitivity shows');
    assert.equal(c.wakeHint.textContent, wakeHelp(c), 'a clock that listens needs no note');
  });

  await card(ready({ wakeListening: true, config: { wakeWord: true, wakeSensitivity: 'high' } }), async c => {
    assert.deepEqual([...c.sens.options].map(o => o.value), ['low', 'normal', 'high', 'custom'], 'three levels and a value of your own');
    const levels = ['vcSenslow', 'vcSensnormal', 'vcSenshigh', 'vcSenscustom'];
    for (const key of levels) assert.notEqual(c.tr(key), key, key + ' has a text');
    assert.deepEqual([...c.sens.options].map(o => o.textContent), levels.map(c.tr));
    assert.equal(c.sens.value, 'high', 'the level of the device');
    await pick(c, c.sens, 'low');
    assert.deepEqual(c.posts().map(p => p.body), [{ wakeSensitivity: 'low', wakeCutoff: null }], 'the level saves at once and drops a value of your own');
    assert.equal(c.toast(), c.tr('saved'));
    assert.equal(c.sens.value, 'low');
  });

  await card(ready({ state: 'connecting', error: 'connectionLost', config: { wakeWord: true } }), async c => {
    assert.equal(c.wakeHint.textContent, c.tr('vcWakeWait'), 'on but not listening: a note');
    assert.ok(c.wakeHint.classList.contains('warn'));
  });

  await card(ready({ error: 'microphoneUpdate', config: { wakeWord: true } }), async c => {
    assert.equal(c.wakeHint.textContent, c.tr('vcWakeWait'), 'also with a connection');
  });

  await card(ready({ state: 'speaking', config: { wakeWord: true } }), async c => {
    assert.equal(c.wakeHint.textContent, wakeHelp(c), 'a request running is no reason for a note');
    assert.equal(c.wakeHint.classList.contains('warn'), false);
  });

  await card(state({ state: 'error', error: 'appMissing', assistantApps: ['Chat'], config: { wakeWord: true, assistant: 'app:Gone' } }), async c => {
    assert.equal(c.wakeHint.textContent, c.tr('vcWakeWait'), 'an app that cannot answer: the same note');
  });

  await card(ready({ wakeWordAvailable: false, config: { wakeWord: true } }), async c => {
    for (const node of [c.wake, c.sens]) assert.equal(c.shown(node), false, 'without a wake word on the clock the rows are hidden');
  });
}

// Whether the answer plays while it loads: on by default, one switch that saves at once, only where
// Home Assistant answers.
async function earlyAnswer() {
  await card(ready(), async c => {
    assert.ok(c.early, 'the switch is there');
    assert.notEqual(c.tr('vcEarly'), 'vcEarly', 'it has a name');
    assert.equal(c.earlyHint.textContent, c.tr('vcEarlyH'), 'and says when to switch it off');
    assert.equal(c.shown(c.early), true, 'with Home Assistant set up');
    assert.equal(c.early.checked, true, 'on by default');
    c.early.checked = false;
    c.early.dispatchEvent(new c.window.Event('change'));
    await flush(80);
    assert.deepEqual(c.posts().map(p => p.body), [{ earlyAnswer: false }], 'the switch saves at once and only itself');
    assert.equal(c.toast(), c.tr('saved'));
    assert.equal(c.early.checked, false, 'and shows what the device has');
    assert.equal(c.wake.checked, false, 'the wake word is another switch');
  });

  await card(ready({ config: { earlyAnswer: false } }), async c => {
    assert.equal(c.early.checked, false, 'off as the device has it');
  });

  await card(state(), async c => {
    assert.equal(c.shown(c.early), false, 'not before Home Assistant is set up');
  });

  await card(state({ state: 'ready', assistantApps: ['Chat'], config: { assistant: 'app:Chat' } }), async c => {
    assert.equal(c.shown(c.early), false, 'nor when an app answers');
  });
}

// Whether each question and its answer go out over MQTT: off by default, one switch that saves at
// once, only where Home Assistant answers.
async function reportExchanges() {
  await card(ready(), async c => {
    assert.ok(c.report, 'the switch is there');
    assert.notEqual(c.tr('vcReport'), 'vcReport', 'it has a name');
    assert.equal(c.reportHint.textContent, c.tr('vcReportH'), 'and a hint');
    assert.ok(c.tr('vcReportH').includes('state/voice/exchange'), 'which names the topic');
    assert.equal(c.shown(c.report), true, 'with Home Assistant set up');
    assert.equal(c.report.checked, false, 'off by default');
    c.report.checked = true;
    c.report.dispatchEvent(new c.window.Event('change'));
    await flush(80);
    assert.deepEqual(c.posts().map(p => p.body), [{ reportExchanges: true }], 'the switch saves at once and only itself');
    assert.equal(c.toast(), c.tr('saved'));
    assert.equal(c.report.checked, true, 'and shows what the device has');
    assert.equal(c.early.checked, true, 'the answer while it loads is another switch');
  });

  await card(ready({ config: { reportExchanges: true } }), async c => {
    assert.equal(c.report.checked, true, 'on as the device has it');
  });

  await card(state(), async c => {
    assert.equal(c.shown(c.report), false, 'not before Home Assistant is set up');
  });

  await card(state({ state: 'ready', assistantApps: ['Chat'], config: { assistant: 'app:Chat' } }), async c => {
    assert.equal(c.shown(c.report), false, 'nor when an app answers');
  });
}

// Whether the clock listens again after every answer of an AI agent: off by default, one switch that
// saves at once, only where Home Assistant answers.
async function listenAfterAgent() {
  await card(ready(), async c => {
    assert.ok(c.listen, 'the switch is there');
    assert.notEqual(c.tr('vcListen'), 'vcListen', 'it has a name');
    assert.equal(c.listenHint.textContent, c.tr('vcListenH'), 'and a hint');
    assert.ok(c.tr('vcListenH').includes('5 seconds'), 'which says how long the clock listens');
    assert.equal(c.shown(c.listen), true, 'with Home Assistant set up');
    assert.equal(c.listen.checked, false, 'off by default');
    c.listen.checked = true;
    c.listen.dispatchEvent(new c.window.Event('change'));
    await flush(80);
    assert.deepEqual(c.posts().map(p => p.body), [{ listenAfterAgent: true }], 'the switch saves at once and only itself');
    assert.equal(c.toast(), c.tr('saved'));
    assert.equal(c.listen.checked, true, 'and shows what the device has');
    assert.equal(c.report.checked, false, 'the report is another switch');
  });

  await card(ready({ config: { listenAfterAgent: true } }), async c => {
    assert.equal(c.listen.checked, true, 'on as the device has it');
  });

  await card(state(), async c => {
    assert.equal(c.shown(c.listen), false, 'not before Home Assistant is set up');
  });

  await card(state({ state: 'ready', assistantApps: ['Chat'], config: { assistant: 'app:Chat' } }), async c => {
    assert.equal(c.shown(c.listen), false, 'nor when an app answers');
  });
}

// What the clock shows while Home Assistant listens, thinks and answers: the house of its logo by
// default, or eyes. The choice saves at once and only itself.
async function lookChoice() {
  await card(ready(), async c => {
    assert.ok(c.look, 'the choice is there');
    assert.deepEqual([...c.look.options].map(o => [o.value, o.textContent]), [['house', c.tr('vcLookhouse')], ['eyes', c.tr('vcLookeyes')]],
      'the Home Assistant house or eyes');
    for (const k of ['vcLook', 'vcLookH', 'vcLookhouse', 'vcLookeyes', 'vcflook']) assert.notEqual(c.tr(k), k, k + ' has a text');
    assert.equal(c.lookHint.textContent, c.tr('vcLookH'), 'with a hint');
    assert.equal(c.shown(c.look), true, 'with Home Assistant set up');
    assert.equal(c.look.value, 'house', 'the house by default');
    await pick(c, c.look, 'eyes');
    assert.deepEqual(c.posts().map(p => p.body), [{ look: 'eyes' }], 'the choice saves at once and only itself');
    assert.equal(c.toast(), c.tr('saved'));
    assert.equal(c.look.value, 'eyes', 'and shows what the device has');
    assert.equal(c.confirm.value, 'speech', 'the confirmation is another choice');
  });

  await card(ready({ config: { look: 'eyes' } }), async c => {
    assert.equal(c.look.value, 'eyes', 'as the device has it');
  });

  await card(ready({ config: { look: 'robot' } }), async c => {
    assert.equal(c.look.value, 'house', 'an unknown look shows as the house');
  });

  await card(state(), async c => {
    assert.equal(c.shown(c.look), false, 'not before Home Assistant is set up');
  });

  await card(state({ state: 'ready', assistantApps: ['Chat'], config: { assistant: 'app:Chat' } }), async c => {
    assert.equal(c.shown(c.look), false, 'nor when an app answers, which draws itself');
  });

  await card(ready(), async c => {
    c.vc.reject = 'look';
    await pick(c, c.look, 'eyes');
    assert.equal(c.toast(), c.tr('vcflook'), 'a refused choice says why');
    assert.equal(c.look.value, 'house', 'and shows what the device kept');
  });
}

// How a command Home Assistant carried out itself is confirmed: its spoken answer by default, a tone,
// or a tone only in the areas ticked from Home Assistant's list. Each choice saves at once and only itself.
async function confirmCommands() {
  const AREAS = [{ id: 'kitchen', name: 'Kitchen' }, { id: 'living_room', name: 'Living room' }, { id: 'hall', name: 'Hall' }];
  await card(ready({ areas: AREAS }), async c => {
    assert.ok(c.confirm, 'the choice is there');
    assert.deepEqual([...c.confirm.options].map(o => o.textContent), ['vcConfirmspeech', 'vcConfirmtone', 'vcConfirmareas'].map(k => c.tr(k)),
      'spoken answer, tone, or tone in chosen areas');
    for (const k of ['vcConfirm', 'vcConfirmH', 'vcAreas', 'vcAreasH', 'vcAreasWait', 'vcAreasBad', 'vcfconfirm', 'vcfconfirmAreas'])
      assert.notEqual(c.tr(k), k, k + ' has a text');
    assert.equal(c.shown(c.confirm), true, 'with Home Assistant set up');
    assert.equal(c.confirm.value, 'speech', 'the spoken answer by default');
    assert.equal(c.shown(c.areasRow), false, 'no areas to choose for the spoken answer');
    await pick(c, c.confirm, 'tone');
    assert.deepEqual(c.posts().map(p => p.body), [{ confirm: 'tone' }], 'the choice saves at once and only itself');
    assert.equal(c.toast(), c.tr('saved'));
    assert.equal(c.confirm.value, 'tone', 'and shows what the device has');
    assert.equal(c.shown(c.areasRow), false, 'a tone everywhere needs no areas');
    await pick(c, c.confirm, 'areas');
    assert.equal(c.shown(c.areasRow), true, 'a tone in chosen areas shows the areas');
    assert.deepEqual(c.areaBoxes().map(a => [a.name, a.box.checked]), [['Kitchen', false], ['Living room', false], ['Hall', false]],
      'every area of Home Assistant, by name, none ticked yet');
    assert.equal(c.areasHint.textContent, c.tr('vcAreasH'), 'and says what ticking does');
    const tick = async (name, on) => {
      const { box } = c.areaBoxes().find(a => a.name === name);
      box.checked = on;
      box.dispatchEvent(new c.window.Event('change'));
      await flush(80);
    };
    await tick('Living room', true);
    await tick('Kitchen', true);
    assert.deepEqual(c.posts().slice(2).map(p => p.body), [{ confirmAreas: ['living_room'] }, { confirmAreas: ['kitchen', 'living_room'] }],
      'each tick saves the ticked areas by id, in Home Assistant\'s order');
    assert.deepEqual(c.areaBoxes().map(a => a.box.checked), [true, true, false], 'and shows them ticked');
    await tick('Living room', false);
    assert.deepEqual(c.posts().pop().body, { confirmAreas: ['kitchen'] }, 'unticking saves the rest');
  });

  await card(ready({ areas: AREAS, config: { confirm: 'areas', confirmAreas: ['living_room', 'dining_room'] } }), async c => {
    assert.equal(c.confirm.value, 'areas', 'as the device has it');
    assert.deepEqual(c.areaBoxes().map(a => [a.name, a.box.checked]), [['Kitchen', false], ['Living room', true], ['Hall', false], ['dining_room', true]],
      'a chosen area Home Assistant no longer lists stays, by its id, so it can be unticked');
  });

  await card(ready({ config: { confirm: 'areas' } }), async c => {
    assert.equal(c.areasHint.textContent, c.tr('vcAreasWait'), 'before Home Assistant lists its areas the clock says it waits');
  });

  await card(ready({ areas: AREAS, areasError: 'unauthorized', config: { confirm: 'areas', confirmAreas: ['kitchen'] } }), async c => {
    assert.equal(c.areasHint.textContent, c.tr('vcAreasBad').replace('{s}', 'unauthorized'), 'a refusal is named');
    assert.ok(c.areasHint.classList.contains('warn'), 'and stands out');
  });

  await card(ready({ config: { confirm: 'beep' } }), async c => {
    assert.equal(c.confirm.value, 'speech', 'an unknown choice shows as the spoken answer');
  });

  await card(state(), async c => {
    assert.equal(c.shown(c.confirm), false, 'not before Home Assistant is set up');
  });

  await card(state({ state: 'ready', assistantApps: ['Chat'], config: { assistant: 'app:Chat', confirm: 'areas' } }), async c => {
    assert.equal(c.shown(c.confirm), false, 'nor when an app answers');
    assert.equal(c.shown(c.areasRow), false, 'and no areas either');
  });

  await card(ready(), async c => {
    c.vc.reject = 'confirm';
    await pick(c, c.confirm, 'tone');
    assert.equal(c.toast(), c.tr('vcfconfirm'), 'a refused choice says why');
    assert.equal(c.confirm.value, 'speech', 'and shows what the device kept');
  });

  await card(ready({ areas: AREAS, config: { confirm: 'areas' } }), async c => {
    c.vc.reject = 'confirmAreas';
    const { box } = c.areaBoxes()[0];
    box.checked = true;
    box.dispatchEvent(new c.window.Event('change'));
    await flush(80);
    assert.equal(c.toast(), c.tr('vcfconfirmAreas'), 'so does a refused area');
    assert.equal(c.areaBoxes()[0].box.checked, false, 'and the box shows what the device kept');
  });
}

// Whether the wake word stops the answer: on by default, one switch that saves at once, only where
// Home Assistant answers and the wake word is on.
async function wakeInterrupts() {
  await card(ready({ wakeListening: true, config: { wakeWord: true } }), async c => {
    assert.ok(c.stop, 'the switch is there');
    assert.notEqual(c.tr('vcStop'), 'vcStop', 'it has a name');
    assert.equal(c.stopHint.textContent, c.tr('vcStopH'), 'and says when to switch it off');
    assert.equal(c.shown(c.stop), true, 'with Home Assistant and the wake word on');
    assert.equal(c.stop.checked, true, 'on by default');
    c.stop.checked = false;
    c.stop.dispatchEvent(new c.window.Event('change'));
    await flush(80);
    assert.deepEqual(c.posts().map(p => p.body), [{ wakeInterrupts: false }], 'the switch saves at once and only itself');
    assert.equal(c.toast(), c.tr('saved'));
    assert.equal(c.stop.checked, false, 'and shows what the device has');
    assert.equal(c.wake.checked, true, 'the wake word stays on');
    assert.equal(c.early.checked, true, 'and so does the answer while it loads');
  });

  await card(ready({ wakeListening: true, config: { wakeWord: true, wakeInterrupts: false } }), async c => {
    assert.equal(c.stop.checked, false, 'off as the device has it');
  });

  await card(ready(), async c => {
    assert.equal(c.shown(c.stop), false, 'not while the wake word is off');
    await toggle(c, true);
    assert.equal(c.shown(c.stop), true, 'it shows once the wake word is on');
  });

  await card(ready({ wakeWordAvailable: false, config: { wakeWord: true } }), async c => {
    assert.equal(c.shown(c.stop), false, 'nor without a wake word on the clock');
  });

  await card(state({ config: { wakeWord: true } }), async c => {
    assert.equal(c.shown(c.stop), false, 'nor before Home Assistant is set up');
  });

  await card(state({ state: 'ready', wakeListening: true, assistantApps: ['Chat'], config: { wakeWord: true, assistant: 'app:Chat' } }), async c => {
    assert.equal(c.shown(c.stop), false, 'nor when an app answers');
  });
}

async function ownWord() {
  const named = { wakeListening: true, wakeWordName: 'Hey Awtrix', wakeWordUploaded: false };
  await card(ready({ ...named, config: { wakeWord: true } }), async c => {
    for (const key of ['vcWord', 'vcWordH', 'vcWordPick', 'vcWordBad']) assert.notEqual(c.tr(key), key, key + ' has a text');
    assert.equal(c.shown(c.word), true, 'with the wake word on, its word shows');
    assert.equal(c.word.textContent, 'Hey Awtrix · ' + c.tr('svBuiltinTag'), "the release's word, marked as built in");
    assert.equal(c.shown(c.wordBack), false, "nothing to remove while the release's word counts");
    assert.equal(c.wordHint.textContent, c.tr('vcWordH'));
    assert.equal(c.wakeHint.textContent, wakeHelp(c, 'Hey Awtrix'), 'the help names the word to say');
    assert.equal(c.wordIn.accept, '.tflite,.json');
    assert.equal(c.wordIn.multiple, true, 'model and settings are chosen together');

    for (const names of [['hey_mycroft.tflite'], ['a.tflite', 'b.tflite'], ['hey_mycroft.tflite', 'hey_mycroft.json', 'notes.txt']]) {
      choose(c, names); await flush(80);
      assert.equal(c.toast(), c.tr('vcWordPick'), 'not a model with its settings: ' + names.join(', '));
    }
    assert.ok(!c.log.some(l => l.word && l.method !== 'GET'), 'and nothing is sent');

    c.vc.rejectWord = 'settings: feature_step_size must be 10';
    choose(c, ['hey_mycroft.json', 'hey_mycroft.tflite']); await flush(80);
    assert.equal(c.toast(), 'settings: feature_step_size must be 10', 'a refusal says why');
    assert.equal(c.word.textContent, 'Hey Awtrix · ' + c.tr('svBuiltinTag'), 'and changes nothing');
    delete c.vc.rejectWord;

    choose(c, ['hey_mycroft.json', 'hey_mycroft.tflite']); await flush(80);
    const sent = c.log.filter(l => l.word && l.method === 'POST').pop();
    assert.deepEqual(sent.form, ['model', 'settings'], 'model and settings go up as one form');
    assert.equal(sent.headers['X-Awtrix-Voice'], '1', "from the clock's own page");
    assert.equal(c.toast(), c.tr('saved'));
    assert.equal(c.word.textContent, 'Hey Mycroft', 'the upload is the word now');
    assert.equal(c.shown(c.wordBack), true);
    assert.equal(c.wakeHint.textContent, wakeHelp(c, 'Hey Mycroft'), 'and the help names it');

    c.wordBack.click(); await flush();
    assert.ok(!c.log.some(l => l.word && l.method === 'DELETE'), 'the first click only asks for confirmation');
    c.wordBack.click(); await flush(80);
    const removed = c.log.filter(l => l.word && l.method === 'DELETE');
    assert.equal(removed.length, 1);
    assert.equal(removed[0].headers['X-Awtrix-Voice'], '1');
    assert.equal(c.word.textContent, 'Hey Awtrix · ' + c.tr('svBuiltinTag'), "back to the release's word");
    assert.equal(c.shown(c.wordBack), false);
  });

  const refused = 'wake.tflite does not belong to wake.json, upload the wake word again';
  await card(ready({ ...named, word: { error: refused }, config: { wakeWord: true } }), async c => {
    assert.equal(c.wordHint.textContent, c.tr('vcWordBad').replace('{s}', refused), 'an upload refused at the start says why');
    assert.ok(c.wordHint.classList.contains('warn'));
  });

  await card(ready({ ...named, config: { wakeWord: false } }), async c => {
    assert.equal(c.shown(c.word), false, 'with the wake word off its word hides');
    assert.ok(!c.log.some(l => l.word), 'and is not asked for');
  });

  await card(ready({ wakeListening: true, config: { wakeWord: true } }), async c => {
    assert.equal(c.shown(c.word), false, 'a clock that names no word shows no row');
    assert.equal(c.wakeHint.textContent, wakeHelp(c), "and the help names the release's word");
  });
}

async function customCutoff() {
  await card(ready({ wakeListening: true, config: { wakeWord: true } }), async c => {
    for (const key of ['vcCut', 'vcCutH', 'vcfwakeCutoff']) assert.notEqual(c.tr(key), key, key + ' has a text');
    assert.equal(c.sens.value, 'normal');
    assert.equal(c.shown(c.cut), false, 'no field while a level is chosen');
    await pick(c, c.sens, 'custom');
    assert.equal(c.posts().length, 0, 'Custom alone stores nothing');
    assert.equal(c.shown(c.cut), true, 'Custom shows the field');
    assert.equal(c.cut.value, '', 'empty without a stored value');
    assert.equal(c.cut.placeholder, '0.30–0.99', 'and names the range');
    assert.equal(c.window.document.activeElement, c.cut, 'ready to type');
    assert.deepEqual([c.cut.min, c.cut.max, c.cut.step], ['0.3', '0.99', '0.01']);

    const reads = c.log.length;
    c.cut.blur();
    await flush(2300);
    assert.ok(c.log.length > reads, 'the page polled meanwhile');
    assert.equal(c.sens.value, 'custom', 'the poll keeps a fresh Custom');
    assert.equal(c.shown(c.cut), true, 'and its field');

    for (const bad of ['0.2', '1', '']) {
      await commit(c, c.cut, bad);
      assert.equal(c.posts().length, 0, bad + ' is not sent');
      assert.equal(c.toast(), c.tr('vcfwakeCutoff'), 'and the range is named');
    }

    await commit(c, c.cut, '0.6');
    assert.deepEqual(c.posts().map(p => p.body), [{ wakeCutoff: 0.6 }], 'a valid value saves at once and only itself');
    assert.equal(c.toast(), c.tr('saved'));
    assert.equal(c.sens.value, 'custom');
    assert.equal(c.cut.value, '0.6');

    c.vc.config.wakeCutoff = null;
    await flush(2300);
    assert.equal(c.sens.value, 'normal', 'once stored, Custom follows the device again');
    assert.equal(c.shown(c.cut), false);

    await pick(c, c.sens, 'high');
    assert.deepEqual(c.posts()[1].body, { wakeSensitivity: 'high', wakeCutoff: null }, 'a level replaces the value in one request');
    assert.equal(c.vc.config.wakeCutoff, null);
    assert.equal(c.sens.value, 'high');
    assert.equal(c.shown(c.cut), false, 'and hides the field');

    await pick(c, c.sens, 'custom');
    assert.equal(c.cut.value, '', 'Custom again starts empty, not with the dropped value');
    assert.equal(c.posts().length, 2);
  });

  await card(ready({ wakeListening: true, config: { wakeWord: true, wakeSensitivity: 'low', wakeCutoff: 0.55 } }), async c => {
    assert.equal(c.sens.value, 'custom', 'a stored value shows as Custom');
    assert.equal(c.shown(c.cut), true);
    assert.equal(c.cut.value, '0.55', 'with the value in the field');

    c.cut.focus();
    c.cut.value = '0.7';
    c.vc.config.wakeCutoff = 0.8;
    await flush(2300);
    assert.equal(c.cut.value, '0.7', 'a poll does not overwrite the field being typed in');
    c.cut.blur();
    await flush(2300);
    assert.equal(c.cut.value, '0.8', 'once left, the field shows what the device has');

    c.vc.config.wakeCutoff = null;
    await flush(2300);
    assert.equal(c.sens.value, 'low', 'a value removed elsewhere shows the level again');
    assert.equal(c.shown(c.cut), false);

    c.vc.config.wakeCutoff = 0.5;
    await toggle(c, false);
    for (const node of [c.sens, c.cut]) assert.equal(c.shown(node), false, 'without the wake word neither row shows');
  });

  await card(ready({ reject: 'wakeCutoff', wakeListening: true, config: { wakeWord: true, wakeCutoff: 0.5 } }), async c => {
    await commit(c, c.cut, '0.7');
    assert.deepEqual(c.posts().map(p => p.body), [{ wakeCutoff: 0.7 }]);
    assert.equal(c.toast(), c.tr('vcfwakeCutoff'), 'a refused value is explained the same way');
  });
}

async function saving() {
  for (const [typed, sent] of [
    [' http://ha.local:8123 ', 'http://ha.local:8123'],
    ['ha.local:8123', 'http://ha.local:8123'],
    ['192.168.1.20:8123/', 'http://192.168.1.20:8123'],
    ['http://ha.local:8123/lovelace/0?x=1', 'http://ha.local:8123'],
    ['https://ha.example.com/', 'https://ha.example.com'],
    ['http://bad host', 'http://bad host'],
  ]) {
    await card(ready(), async c => {
      await type(c, c.url, typed);
      await type(c, c.token, ' secret ');
      c.connect.click();
      await flush(80);
      assert.deepEqual(c.posts()[0].body, { url: sent, token: 'secret' }, 'the address is reduced to what the clock takes: ' + typed);
      assert.equal(c.url.value, sent, 'and the field shows it');
    });
  }

  await card(ready(), async c => {
    c.connect.click();
    await flush(80);
    assert.equal('token' in c.posts()[0].body, false, 'an empty field keeps the saved token');
    c.url.dispatchEvent(new c.window.KeyboardEvent('keydown', { key: 'Enter' }));
    await flush(80);
    assert.equal(c.posts().length, 2, 'Enter in the field connects too');
  });

  await card(ready(), async c => {
    await type(c, c.url, 'http://other.local:8123');
    assert.equal(c.connect.disabled, true, 'a saved token does not move to another address');
    assert.equal(c.token.placeholder, c.tr('vcTokenAgain'), 'and the field asks for it again');
    await type(c, c.token, 'secret');
    assert.equal(c.connect.disabled, false);
    await type(c, c.token, '');
    await type(c, c.url, 'HTTP://ha.local:8123/');
    assert.equal(c.connect.disabled, false, 'the same address written differently keeps it');
    assert.equal(c.token.placeholder, c.tr('oaKeep'));
  });

  await card(state(), async c => {
    c.token.dispatchEvent(new c.window.KeyboardEvent('keydown', { key: 'Enter' }));
    await flush(80);
    assert.equal(c.posts().length, 0, 'not while nothing can connect');
  });

  await card(ready(), async c => {
    await pick(c, c.pipe, 'p1');
    assert.deepEqual(c.posts().map(p => p.body), [{ pipeline: 'p1' }], 'the assistant saves at once and only itself');
    assert.equal(c.toast(), c.tr('saved'));
  });

  await card(ready(), async c => {
    await pick(c, c.dev, ' http://ha.local:8123/config/devices/device/0123456789abcdef0123456789abcdef ');
    assert.deepEqual(c.posts().map(p => p.body), [{ device: '0123456789abcdef0123456789abcdef' }], 'a pasted device page keeps only its ID and saves at once');
    assert.equal(c.dev.value, '0123456789abcdef0123456789abcdef');
    await pick(c, c.dev, '');
    assert.deepEqual(c.posts()[1].body, { device: '' }, 'empty clears it');
  });

  for (const field of ['url', 'token']) {
    await card(state({ reject: field }), async c => {
      await type(c, c.url, 'http://ha.local:8123');
      await type(c, c.token, 'secret');
      c.connect.click();
      await flush(80);
      assert.equal(c.toast(), c.tr('vcf' + field), 'a refused ' + field + ' is explained');
      assert.equal(c.token.value, 'secret', 'a refused token stays in the field');
      assert.equal(c.connect.disabled, false);
    });
  }

  await card(ready({ reject: 'device' }), async c => {
    await pick(c, c.dev, 'not an id!');
    assert.equal(c.toast(), c.tr('vcfdevice'));
  });
}

async function removeToken() {
  await card(ready(), async c => {
    c.clear.click();
    await flush();
    assert.equal(c.posts().length, 0, 'the first click only arms');
    assert.equal(c.clear.textContent, c.tr('sure'));
    c.clear.click();
    await flush(80);
    assert.deepEqual(c.posts()[0].body, { clearToken: true }, 'removing the token switches nothing');
    assert.equal(c.assist.value, 'ha', 'Home Assistant stays the choice');
    assert.equal(c.shown(c.clear), false, 'nothing left to remove');
    assert.equal(c.token.placeholder, '');
    c.vc.state = 'offline';
    await repaint(c);
    assert.equal(c.connect.disabled, true);
    assert.equal(c.box.open, true, 'the fields open for a new one');
  });
}

async function assistant() {
  const ha = c => [c.url, c.token, c.connect, c.box];
  await card(state({ assistantApps: ['Chat', 'Talk'], config: { assistant: 'off', ...HA } }), async c => {
    assert.deepEqual([...c.assist.options].map(o => o.value), ['off', 'ha', 'app:Chat', 'app:Talk'],
      'Off, Home Assistant and every app that can answer');
    assert.notEqual(c.tr('mqoff'), 'mqoff', 'Off has a text');
    assert.equal(c.assist.options[0].textContent, c.tr('mqoff'));
    assert.equal(c.assist.value, 'off');
    for (const node of [c.status, c.wake, c.sens, ...ha(c)]) assert.equal(c.shown(node), false, 'off is the choice alone');

    await pick(c, c.assist, 'ha');
    assert.deepEqual(c.posts().map(p => p.body), [{ assistant: 'ha' }], 'the choice saves at once and only itself');
    for (const node of [c.status, c.wake, ...ha(c)]) assert.equal(c.shown(node), true, 'Home Assistant shows its state and fields');
    assert.equal(c.url.value, HA.url, 'off kept the address');

    Object.assign(c.vc, { state: 'ready', wakeListening: true });
    await pick(c, c.assist, 'app:Chat');
    assert.equal(c.status.textContent, c.tr('vcready'), 'an app has a state too');
    assert.equal(c.hint.textContent, '');
    for (const node of ha(c)) assert.equal(c.shown(node), false, 'an app needs none of the HA fields');
    assert.equal(c.shown(c.wake), true, 'the wake word starts an app too');

    await pick(c, c.assist, 'off');
    assert.equal(c.vc.config.assistant, 'off', 'and off is one choice away');
    assert.equal(c.posts().some(p => 'enabled' in p.body), false, 'the page never writes enabled');
  });

  await card(state({ state: 'error', error: 'appMissing', assistantApps: ['Chat'], config: { assistant: 'app:Gone' } }), async c => {
    assert.equal(c.assist.value, 'app:Gone', 'a saved app that is no longer installed stays selected');
    assert.equal(c.status.textContent, c.tr('vceappMissing'), 'and the status says it is missing');
    assert.ok(c.status.classList.contains('bad'));
    assert.equal(c.hint.textContent, c.tr('vcxappMissing'));
    await pick(c, c.assist, 'off');
    assert.deepEqual([...c.assist.options].map(o => o.value), ['off', 'ha', 'app:Chat'], 'once replaced it leaves the list');
  });

  for (const error of ['appOff', 'appBroken']) {
    await card(state({ state: 'error', error, assistantApps: ['Chat'], config: { assistant: 'app:Chat' } }), async c => {
      assert.equal(c.status.textContent, c.tr('vce' + error));
      assert.equal(c.hint.textContent, c.tr('vcx' + error));
    });
  }
}

function firmwareCodes() {
  const source = fs.readFileSync(path.join(__dirname, '../../src/platform/tc002/voice/VoiceErrors.def'), 'utf8');
  const records = source.split(/\r?\n/).filter(line => line.trim() && !line.startsWith('//'));
  return records.map(line => {
    const record = /^AWTRIX_VOICE_ERROR\(([A-Za-z]+)\)$/.exec(line);
    assert.ok(record, 'valid voice error data record: ' + line);
    return record[1];
  });
}

async function reasons() {
  const { window } = await boot();
  try {
    const STR = window.eval('STR');
    const codes = firmwareCodes();
    assert.ok(codes.length > 0, 'voice errors are exported');
    assert.equal(new Set(codes).size, codes.length, 'error codes are unique');
    for (const code of codes) {
      assert.ok(STR['vce' + code], 'the web UI names ' + code);
      assert.ok(STR['vcx' + code], 'and says what to do about it');
    }
  } finally { window.close(); }
}

(async () => {
  await gating();
  await homeAssistantFromScratch();
  await states();
  await wakeWord();
  await earlyAnswer();
  await reportExchanges();
  await listenAfterAgent();
  await wakeInterrupts();
  await lookChoice();
  await confirmCommands();
  await ownWord();
  await customCutoff();
  await saving();
  await removeToken();
  await assistant();
  await reasons();
  console.log('voice-card: gating, setup from scratch, states and reasons, wake word, the look, confirming commands, own word, custom cutoff, saving, confirmed token removal, assistant choice and reason texts passed');
})().catch(error => { console.error(error); process.exitCode = 1; });
