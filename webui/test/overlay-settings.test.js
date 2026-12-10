const { boot, goto, flush } = require('./harness');

let pass = 0, fail = 0;
function assert(cond, msg) {
  if (cond) pass++;
  else { fail++; console.error('  ✗ ' + msg); }
}
const eq = (a, b) => JSON.stringify(a) === JSON.stringify(b);
const rowFor = (doc, key) => [...doc.querySelectorAll('.frow')]
  .find(r => r.querySelector('.key')?.textContent === key);
const ctl = (doc, key) => rowFor(doc, key)?.querySelector('.ctl');
const paletteInput = doc => ctl(doc, 'overlayPalette')?.querySelector('input');
const blendRow = doc => rowFor(doc, 'overlayBlend');
const blendInput = doc => ctl(doc, 'overlayBlend')?.querySelector('input[type=checkbox]');
const speedInput = doc => ctl(doc, 'overlaySpeed')?.querySelector('input[type=range]');
const overlayInput = doc => ctl(doc, 'overlay')?.querySelector('select');
const saveBar = doc => doc.querySelector('#savebar');
const displayPatches = store =>
  store.netlog.filter(l => l === 'PATCH /api/v1/display').length;

async function setValue(window, input, value) {
  if (input.type === 'checkbox') input.checked = value;
  else input.value = value;
  input.dispatchEvent(new window.Event('input', { bubbles: true }));
  input.dispatchEvent(new window.Event('change', { bubbles: true }));
  await flush(20);
}
async function save(doc) {
  doc.querySelector('#savebar .pri').click();
  await flush(60);
}
// The built-in Ocean ramp as GET /api/v1/display resolves it (#RRGGBB entries).
const ocean = ('191970 00008B 191970 000080 00008B 0000CD 2E8B57 008080 ' +
  '5F9EA0 0000FF 008B8B 6495ED 7FFFD4 2E8B57 00FFFF 87CEFA').split(' ').map(h => '#' + h);
const custom = Array.from({ length: 16 }, (_, i) =>
  '#' + String(i * 16 + 1).padStart(6, '0'));

async function testPaletteBlendSpeedRoundTrip() {
  const { window, store } = await boot();
  const doc = window.document;
  store.display = { power: true, overlay: 'rain',
    overlaySettings: { speed: 1, palette: null, blend: true } };
  await goto(window, '#/display');
  assert(paletteInput(doc).value === '', 'no palette loads as empty');
  assert(blendRow(doc).style.display === 'none', 'blend is hidden with no palette');
  await setValue(window, paletteInput(doc), 'Ocean');
  assert(blendRow(doc).style.display !== 'none', 'blend appears once a palette is set');
  await setValue(window, speedInput(doc), '50');
  await setValue(window, blendInput(doc), false);
  await save(doc);
  assert(eq(store.displayPatch, { overlaySettings: { speed: 0.5, palette: 'Ocean', blend: false } }),
    'save sends one complete overlaySettings with palette name, blend off and speed: ' +
    JSON.stringify(store.displayPatch));
  assert(eq(store.display.overlaySettings, { speed: 0.5, palette: 'Ocean', blend: false }),
    'the stored display carries the saved overlaySettings');
  window.close();
}

async function testSpeedOnlyPreservesBuiltinPalette() {
  const { window, store } = await boot();
  const doc = window.document;
  store.display = { power: true, overlay: 'snow',
    overlaySettings: { speed: 1, palette: ocean, blend: false } };
  await goto(window, '#/display');
  // A loaded built-in array comes back as its name, so preservation below is
  // asserted as that name (equivalent to the preloaded array, not byte-equal).
  assert(paletteInput(doc).value === 'Ocean', 'a built-in array loads as its name');
  assert(blendInput(doc).checked === false, 'blend false loads off');
  assert(blendRow(doc).style.display !== 'none', 'blend is shown with a palette');
  await setValue(window, speedInput(doc), '150');
  await save(doc);
  assert(eq(store.displayPatch?.overlaySettings, { speed: 1.5, palette: 'Ocean', blend: false }),
    'changing only speed preserves the loaded palette (as its name) and blend:false: ' +
    JSON.stringify(store.displayPatch));
  window.close();
}

async function testSpeedOnlyPreservesCustomPalette() {
  const { window, store } = await boot();
  const doc = window.document;
  store.display = { power: true, overlay: 'rain',
    overlaySettings: { speed: 1, palette: custom, blend: false } };
  await goto(window, '#/display');
  assert(paletteInput(doc).value === window.eval('t')('overlayPaletteCustom'),
    'an unmatched array loads as the stored-palette label, not a name');
  await setValue(window, speedInput(doc), '125');
  await save(doc);
  assert(eq(store.displayPatch?.overlaySettings?.palette, custom),
    'changing only speed re-sends the unmatched palette array instead of clearing it: ' +
    JSON.stringify(store.displayPatch?.overlaySettings));
  assert(store.displayPatch?.overlaySettings?.blend === false &&
    store.displayPatch?.overlaySettings?.speed === 1.25,
    'changing only speed preserves blend and sends the new speed');
  window.close();
}

async function testClearingOverlaySendsNoOverlaySettings() {
  const { window, store } = await boot();
  const doc = window.document;
  store.display = { power: true, overlay: 'rain',
    overlaySettings: { speed: 1.5, palette: ocean, blend: false } };
  await goto(window, '#/display');
  await setValue(window, speedInput(doc), '120');
  await setValue(window, overlayInput(doc), '');
  await save(doc);
  assert(eq(store.displayPatch, { overlay: null }),
    'clearing the overlay sends overlay:null with no overlaySettings key: ' +
    JSON.stringify(store.displayPatch));
  assert(eq(store.display.overlaySettings, { speed: 1, palette: null, blend: true }),
    'the stored settings reset to defaults, not resurrected by the same PATCH');
  window.close();
}

// F2-1: the firmware resets overlaySettings to EffectSettings{} defaults
// (speed 1, no palette, blend true) when the overlay is cleared, so the
// fields must show those defaults, clean, after the clear-save - not the
// typed values the save-bar rebase used to capture.
async function testClearResetsFieldsToDefaults() {
  const { window, store } = await boot();
  const doc = window.document;
  store.display = { power: true, overlay: 'rain',
    overlaySettings: { speed: 1.5, palette: ocean, blend: false } };
  await goto(window, '#/display');
  await setValue(window, speedInput(doc), '120');
  await setValue(window, overlayInput(doc), '');
  await save(doc);
  assert(eq(store.displayPatch, { overlay: null }),
    'the clear-save sends overlay:null with no overlaySettings: ' +
    JSON.stringify(store.displayPatch));
  assert(paletteInput(doc).value === '',
    'after clearing, the palette field shows the default (none), got ' +
    JSON.stringify(paletteInput(doc).value));
  assert(speedInput(doc).value === '100',
    'after clearing, the speed field shows the default 100, got ' +
    JSON.stringify(speedInput(doc).value));
  assert(blendInput(doc).checked === true,
    'after clearing, the blend field shows the default (on)');
  assert(blendRow(doc).style.display === 'none',
    'after clearing, the blend row hides again with no palette');
  assert(saveBar(doc).style.display === 'none' &&
    saveBar(doc).querySelector('.n').textContent === '0',
    'after clearing, the fields are clean (save bar hidden), got count ' +
    saveBar(doc).querySelector('.n').textContent);
  const patches = displayPatches(store);
  await save(doc);
  assert(displayPatches(store) === patches &&
    eq(store.displayPatch, { overlay: null }),
    'a subsequent save with nothing dirty sends no stale overlaySettings');
  await setValue(window, overlayInput(doc), 'snow');
  await save(doc);
  assert(eq(store.displayPatch, { overlay: 'snow',
    overlaySettings: { speed: 1, palette: null, blend: true } }),
    're-selecting an overlay after clearing sends the defaults, not the ' +
    'stale typed speed/palette/blend: ' + JSON.stringify(store.displayPatch));
  window.close();
}

// F2-2: a 422 unknown-palette failure throws out of saveFn, so the save-bar
// catch path runs toastErr and never re-bases: the typed values stay
// displayed and dirty, and the device applies nothing.
async function testFailedSaveStaysDirty() {
  const { window, store } = await boot();
  const doc = window.document;
  store.display = { power: true, overlay: 'rain',
    overlaySettings: { speed: 1.5, palette: ocean, blend: false } };
  await goto(window, '#/display');
  await setValue(window, paletteInput(doc), 'NoSuchPalette');
  await setValue(window, speedInput(doc), '120');
  await setValue(window, blendInput(doc), true);
  store.displayFail = 'unknown palette';
  await save(doc);
  assert(eq(store.displayPatch?.overlaySettings,
    { speed: 1.2, palette: 'NoSuchPalette', blend: true }),
    'the failed save attempted one complete overlaySettings with the typed ' +
    'values: ' + JSON.stringify(store.displayPatch));
  assert(eq(store.display.overlaySettings, { speed: 1.5, palette: ocean, blend: false }),
    'the failed save applied nothing on the device');
  assert(paletteInput(doc).value === 'NoSuchPalette' &&
    speedInput(doc).value === '120' && blendInput(doc).checked === true,
    'the typed palette/speed/blend remain displayed after the 422');
  assert(saveBar(doc).style.display !== 'none' &&
    saveBar(doc).querySelector('.n').textContent === '3',
    'the fields remain dirty after the 422 (no rebase), got count ' +
    saveBar(doc).querySelector('.n').textContent);
  const toast = doc.querySelector('.toast.err');
  assert(toast && toast.textContent.includes('unknown palette (overlaySettings.palette)'),
    'the user sees the 422 message with its field, got ' +
    JSON.stringify(toast?.textContent));
  store.displayFail = null;
  await save(doc);
  assert(eq(store.displayPatch?.overlaySettings,
    { speed: 1.2, palette: 'NoSuchPalette', blend: true }) &&
    saveBar(doc).style.display === 'none',
    'retrying the still-dirty fields sends the typed values and goes clean');
  window.close();
}

// F2-4: changing only the overlay name still sends one complete
// overlaySettings preserving the loaded palette/blend/speed, because the
// firmware replaces overlaySettings wholesale on any display PATCH that
// carries it, and the name-only save must not drop them.
async function testOverlayNameOnlyPreservesSettings() {
  const { window, store } = await boot();
  const doc = window.document;
  store.display = { power: true, overlay: 'rain',
    overlaySettings: { speed: 1.5, palette: ocean, blend: false } };
  await goto(window, '#/display');
  assert(paletteInput(doc).value === 'Ocean' && blendInput(doc).checked === false &&
    speedInput(doc).value === '150',
    'the loaded palette/blend/speed are shown untouched');
  await setValue(window, overlayInput(doc), 'snow');
  await save(doc);
  assert(store.displayPatch?.overlay === 'snow',
    'the new overlay name itself is sent: ' + JSON.stringify(store.displayPatch));
  assert(eq(store.displayPatch?.overlaySettings,
    { speed: 1.5, palette: 'Ocean', blend: false }),
    'a name-only change preserves the loaded palette/blend/speed in one ' +
    'complete overlaySettings: ' + JSON.stringify(store.displayPatch));
  assert(store.display.overlay === 'snow' &&
    eq(store.display.overlaySettings, { speed: 1.5, palette: 'Ocean', blend: false }),
    'the stored display carries the new overlay with the preserved settings');
  window.close();
}

async function testBlendVisibilityFollowsPalette() {
  const { window, store } = await boot();
  const doc = window.document;
  // The harness default has overlaySettings {speed:1}: no palette, no blend key.
  await goto(window, '#/display');
  assert(blendRow(doc).style.display === 'none', 'blend row is hidden when no palette is set');
  assert(blendInput(doc).checked === true, 'a missing blend key loads as blend on');
  await setValue(window, paletteInput(doc), 'Lava');
  assert(blendRow(doc).style.display !== 'none' && !blendInput(doc).disabled,
    'blend row is visible and enabled once a palette is set');
  await setValue(window, paletteInput(doc), '');
  assert(blendRow(doc).style.display === 'none', 'blend row hides again when the palette is cleared');
  window.close();
}

async function testClearingPaletteAndCustomName() {
  const { window, store } = await boot();
  const doc = window.document;
  store.display = { power: true, overlay: 'rain',
    overlaySettings: { speed: 1.5, palette: ocean, blend: false } };
  await goto(window, '#/display');
  await setValue(window, paletteInput(doc), '');
  await save(doc);
  assert(eq(store.displayPatch?.overlaySettings, { speed: 1.5, palette: null, blend: false }),
    'clearing the palette sends palette:null and preserves speed and blend: ' +
    JSON.stringify(store.displayPatch));
  // A typed file name goes as-is; the firmware 422s an unknown one, the mock does not invent that.
  await setValue(window, paletteInput(doc), 'MyPalette');
  await save(doc);
  assert(eq(store.displayPatch?.overlaySettings, { speed: 1.5, palette: 'MyPalette', blend: false }),
    'a typed palette file name is sent as a name string with the preserved speed and blend');
  window.close();
}

async function testCapabilitiesPaletteNames() {
  const { window } = await boot({
    caps: { transitions: [], audio: {}, palettes: ['Cloud', 'Lava'] } });
  const doc = window.document;
  await goto(window, '#/display');
  const dl = doc.getElementById('dl_overlayPalette');
  assert(eq([...dl.options].map(o => o.value), ['Cloud', 'Lava']),
    'palette suggestions come from capabilities palettes when available');
  window.close();
}

async function main() {
  await testPaletteBlendSpeedRoundTrip();
  await testSpeedOnlyPreservesBuiltinPalette();
  await testSpeedOnlyPreservesCustomPalette();
  await testClearingOverlaySendsNoOverlaySettings();
  await testClearResetsFieldsToDefaults();
  await testFailedSaveStaysDirty();
  await testOverlayNameOnlyPreservesSettings();
  await testBlendVisibilityFollowsPalette();
  await testClearingPaletteAndCustomName();
  await testCapabilitiesPaletteNames();
  await flush(20);
  console.log(`overlay-settings: ${pass} passed, ${fail} failed`);
  process.exit(fail ? 1 : 0);
}
main();
