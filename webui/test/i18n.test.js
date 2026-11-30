const assert = require('node:assert/strict');
const { boot, flush } = require('./harness');

async function main() {
  const { window } = await boot();
  const doc = window.document;

  // 1. Dictionary completeness and placeholder parity
  const STR = window.eval('STR');
  const RU = window.eval('RU');
  const placeholders = s => (String(s).match(/\{[a-z]\}/g) || []).sort().join(',');
  for (const [k, enVal] of Object.entries(STR)) {
    assert.ok(typeof RU[k] === 'string' && RU[k].length > 0, `RU missing key: ${k}`);
    assert.equal(placeholders(RU[k]), placeholders(enVal), `placeholder mismatch for ${k}`);
  }

  // 2. Default language in test harness is EN
  const btn = doc.getElementById('langbtn');
  assert.ok(btn, 'language toggle button exists');
  assert.equal(btn.textContent, 'EN', 'initial button shows EN');
  assert.equal(doc.documentElement.lang, 'en', 'document lang starts as en');

  // 3. Clicking #langbtn switches to RU and re-renders navigation + view
  btn.click();
  await flush(40);
  assert.equal(btn.textContent, 'RU', 'button switches to RU');
  assert.equal(doc.documentElement.lang, 'ru', 'document lang updates to ru');
  assert.equal(window.localStorage.awtrixLang, 'ru', 'language persisted in localStorage');
  const navTexts = [...doc.querySelectorAll('#nav a')].map(a => a.textContent);
  assert.ok(navTexts.includes('Обзор') && navTexts.includes('Система'), 'navigation translated to Russian');

  // 4. Display settings render Russian field labels and select options
  window.location.hash = '#/display';
  await flush(120);
  const labels = [...doc.querySelectorAll('.frow .lab b')].map(n => n.textContent);
  assert.ok(labels.includes('Экран включён') && labels.includes('Погодный эффект'), 'display fields translated to Russian');
  const selectOpts = [...doc.querySelectorAll('select option')].map(o => o.textContent);
  assert.ok(selectOpts.includes('Дождь') && selectOpts.includes('Снег'), 'select options translated to Russian');

  // 5. Clicking #langbtn again switches back to EN
  btn.click();
  await flush(40);
  assert.equal(btn.textContent, 'EN', 'button switches back to EN');
  assert.equal(doc.documentElement.lang, 'en', 'document lang returns to en');
  assert.equal(window.localStorage.awtrixLang, 'en', 'EN persisted in localStorage');

  window.close();
  console.log('i18n: all checks passed');
}

main().catch(err => { console.error(err); process.exit(1); });
