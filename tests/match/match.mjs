// MATCH: the Hatch's own page and the Home Assistant card in front of the SAME Hatch, screen by screen, compared by
// machine. The two are meant to be the same but for what only one of them can do (exceptions.json). For each screen:
// what is on it (texts and controls with their names, values and states, in order), where each one is, and a
// picture of each side. The normal walk only reads. Actions run on local simulators only.
//
//   node tests/match/match.mjs sim <out> --actions
//       quick, separate check of button presses on two independent simulated Hatches
//   node tests/match/match.mjs sim <out> [--write-baseline] [screen ...]
//       both in front of the pretend Hatch (tests/hatch_web_sim.py). The card: MATCH_CARD names hatch-app.js (its
//       app-kit.js beside it in ../ha-apps/, or MATCH_KIT) or a built card file.
//   node tests/match/match.mjs real <out> [screen ...]
//       a Hatch's own page and the card as deployed in a Home Assistant: MATCH_HATCH (http://address), MATCH_HA
//       (http://address:8123), MATCH_HA_TOKEN_FILE (a file with "**Long-lived token:** <token>" or the token alone),
//       MATCH_DEV (the Hatch's entity prefix), MATCH_HOURS ("7-22": the hours it may run) and MATCH_TZ.
//
// What still differs is kept in baseline.json (the pretend Hatch's run): the run fails when a difference appears that
// is not there, so neither side can drift further; --write-baseline writes it afresh after a difference is closed.
// Output: <out>/report.md, report.json, <screen>-page.png, <screen>-card.png.
import fs from 'fs';
import path from 'path';
import { spawn } from 'child_process';
import { createRequire } from 'module';
import { fileURLToPath } from 'url';
const HERE = path.dirname(fileURLToPath(import.meta.url)), ROOT = path.resolve(HERE, '../..');
const require = createRequire(process.env.PW_FROM ? process.env.PW_FROM + '/' : import.meta.url);
const { chromium } = require('playwright-core');
const args = process.argv.slice(2), mode = args.shift(), OUT = args.shift(), WRITE = args.includes('--write-baseline'), only = args.filter((a) => !a.startsWith('--'));
if (!['sim', 'real'].includes(mode) || !OUT) { console.log('usage: match.mjs sim|real <out folder> [--write-baseline] [screen ...]'); process.exit(2); }
const actions = args.includes('--actions');
if (actions && mode !== 'sim') throw Error('Action checks are simulation only');
const EXC = JSON.parse(fs.readFileSync(HERE + '/exceptions.json', 'utf8'));
const env = (k) => { if (!process.env[k]) { console.log(`${k} is not set`); process.exit(2); } return process.env[k]; };
fs.mkdirSync(OUT, { recursive: true });
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const VIEW = { viewport: { width: 402, height: 874 }, deviceScaleFactor: 1, colorScheme: process.env.MATCH_LIGHT === '1' ? 'light' : 'dark', timezoneId: 'America/Chicago' };

/* ---------- what is on a screen (runs inside each side's document) ---------- */
const SNAP = (root, sel) => {
  const col = root.querySelector(sel.col); if (!col) return { error: 'no column' };
  const o = col.getBoundingClientRect(), out = [];
  const norm = (t) => (t || '').replace(/\s+/g, ' ').trim();
  const vis = (el) => { const cs = getComputedStyle(el); if (cs.display === 'none' || cs.visibility === 'hidden' || Number(cs.opacity) === 0) return false; const r = el.getBoundingClientRect(); return r.width > 0 && r.height > 0; };
  const box = (r) => [Math.round(r.left - o.left), Math.round(r.top - o.top), Math.round(r.width), Math.round(r.height)];
  const CTL = 'button,input,select,textarea,a[href],[role=button],[role=switch],[role=tab],progress';
  const flags = (el) => {
    const f = [];
    for (const [a, yes] of [['aria-pressed', 'on'], ['aria-checked', 'on'], ['aria-selected', 'on'], ['aria-expanded', 'open']]) if (el.getAttribute(a) === 'true') f.push(yes);
    if (!f.length && !['aria-pressed', 'aria-checked', 'aria-selected'].some((a) => el.hasAttribute(a)) && /(^|\s)(on|sel|cur)(\s|$)/.test(el.className || '')) f.push('on');
    if (el.disabled) f.push('disabled');
    // A dot that shows nothing (an effect's or a color's picture that was not drawn): no text can tell that.
    const blank = (d) => { const cs = getComputedStyle(d); return vis(d) && cs.backgroundImage === 'none' && /^(transparent|rgba\(0, 0, 0, 0\))$/.test(cs.backgroundColor); };
    if ([...el.querySelectorAll('i')].some(blank)) f.push('blank');
    return [...new Set(f)].join(',');
  };
  const control = (el, region) => {
    const tag = el.tagName, label = norm(el.getAttribute('aria-label') || el.getAttribute('title') || '');
    let kind, name, value = '';
    if (tag === 'INPUT' && el.type === 'range') { kind = 'slider'; name = label; value = el.value; }
    else if (tag === 'INPUT' && (el.type === 'checkbox' || el.type === 'radio')) { kind = el.type; name = label; value = el.checked ? 'on' : ''; }
    else if (tag === 'INPUT' || tag === 'TEXTAREA') { kind = 'field' + (el.type && el.type !== 'text' ? ':' + el.type : ''); name = label || norm(el.placeholder); value = el.type === 'password' ? '' : el.value; }
    else if (tag === 'SELECT') { kind = 'select'; name = label; value = norm((el.selectedOptions[0] || {}).textContent) + ` (of ${el.options.length})`; }
    else if (tag === 'PROGRESS') { kind = 'progress'; name = label; }
    else { kind = el.getAttribute('role') || (tag === 'A' ? 'link' : 'button'); name = norm(el.innerText) || label; }
    out.push({ region, kind, name, value, state: flags(el), box: box(el.getBoundingClientRect()) });
  };
  const walk = (n, region) => {
    if (n.nodeType === 3) { const t = norm(n.nodeValue); if (t) { const r = document.createRange(); r.selectNodeContents(n); out.push({ region, kind: 'text', name: t, value: '', state: '', box: box(r.getBoundingClientRect()) }); } return; }
    if (n.nodeType !== 1 || n.matches('style,script,svg,img,template') || !vis(n)) return;
    if (n.matches(CTL)) return control(n, region);
    if (!n.querySelector(CTL)) { const b = box(n.getBoundingClientRect()); for (const line of (n.innerText || '').split('\n').map(norm).filter(Boolean)) out.push({ region, kind: 'text', name: line, value: '', state: '', box: b }); return; }
    for (const c of n.childNodes) walk(c, region);
  };
  for (const region of ['top', 'body', 'foot']) for (const el of root.querySelectorAll(sel[region])) walk(el, region);
  // Something drawn from a value that was not there shows as a style with "undefined" or "NaN" in it.
  const lost = [...root.querySelectorAll('[style]')].filter((el) => /undefined|NaN/.test(el.getAttribute('style'))).length;
  if (lost) out.push({ region: 'body', kind: 'fault', name: `${lost} drawn from a value that is not there`, value: '', state: '', box: [0, 0, 0, 0] });
  return { items: out };
};
const PAGE_SEL = { col: '.col', top: '.top', body: '.scroll', foot: '#foot' }, CARD_SEL = { col: '.col', top: '.top', body: '.page:last-child .scroll', foot: '.bottom' };

/* ---------- the two sides ---------- */
const b = await chromium.launch({ executablePath: process.env.CHROMIUM || undefined, args: ['--no-sandbox'] });
const caught = { page: [], card: [] }, errs = { page: [], card: [] };
let sim = null, base = '', pp, cp, WAIT = 1300, cardCalls = async () => [];
const stop = async () => { await b.close().catch(() => {}); if (sim) sim.kill(); };
process.on('exit', () => { if (sim) sim.kill(); });   // a run that dies leaves no pretend Hatch behind
if (mode === 'sim') {
  const port = 18300 + Math.floor(Math.random() * 300);
  sim = spawn('python3', [ROOT + '/tests/hatch_web_sim.py', String(port), ...(actions ? ['--pair'] : [])], { stdio: ['ignore', 'pipe', 'inherit'] });
  base = `http://127.0.0.1:${port}`; WAIT = 450;
  const cardBase = actions ? `http://127.0.0.1:${port + 1}` : base;
  await new Promise((resolve, reject) => {
    let out = '';
    const timer = setTimeout(() => reject(Error('Simulator startup timeout')), actions ? 30000 : 240000);
    sim.stdout.on('data', (d) => {
      out += d;
      if (out.includes(base + '/') && out.includes(cardBase + '/')) { clearTimeout(timer); resolve(); }
    });
    sim.once('exit', () => { clearTimeout(timer); reject(Error('Simulator exited')); });
  });
  await fetch(base + '/__sim/match');
  if (actions) await fetch(cardBase + '/__sim/match');
  const doOp = (body) => fetch(base + '/api/do', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body) }).then((r) => r.json());
  // A Hatch in use: where it is, two things on its ring, a schedule, the light on and a sound playing.
  const timing = { end: 0, seconds: 0, tap: 0, fade_seconds: 1 };
  const step = (o) => ({ on: true, rgbw: [255, 0, 0, 0], b: 30, rainbow: false, effect: 'none', uri: '', vol: 30, clock: 0, loop: true, timing, ...o });
  const plan = { child_lock: false, timing, extra: [], wake_alarm: false, wait_if_playing: false, snooze_minutes: 0 };
  const set = [{ op: 'label', label: 'Nursery' },
    { op: 'ring_save', name: 'Ocean', step: step({ uri: 'hatch-library:///Sleep_Sounds/Crashing_Ocean_Waves_20210412.wav' }), plan },
    { op: 'ring_save', name: 'Night light', step: step({ rgbw: [0, 0, 0, 255], b: 40 }), plan },
    { op: 'sched_save', name: 'Bedtime', h: 19, m: 0, days: 127, minutes: 120, enabled: true, step: step({ uri: 'hatch-library:///Rest_Sounds/wav/011_brahms16.wav', vol: 25 }), plan, fade_in: 0, fade_out: 0, sound_in: 0, once: false, sunrise: false },
    { op: 'light', on: true, rgbw: [255, 0, 0, 0], b: 10 }, { op: 'sound', uri: 'hatch-library:///Rest_Sounds/wav/011_brahms16.wav' }, { op: 'vol', v: 8 }];
  for (const o of actions ? [] : set) { const r = await doOp(o); if (!r || r.ok === false) console.log(`  (the pretend Hatch refused ${o.op}: ${JSON.stringify(r).slice(0, 120)})`); }
  // The card, on a bare page of the same origin, with the pretend Home Assistant in front of the pretend Hatch.
  const CARD = process.env.MATCH_CARD || `${process.env.HOME}/homelab/hatch-app/hatch-app.js`;
  if (!fs.existsSync(CARD)) { console.log(`no card at ${CARD} (MATCH_CARD names it)`); await stop(); process.exit(3); }
  const KIT = process.env.MATCH_KIT || path.resolve(path.dirname(CARD), '../ha-apps/app-kit.js'), CAT = path.join(path.dirname(CARD), 'catalog.json');
  const stock = {}; for (const m of fs.readFileSync(ROOT + '/esphome/components/hatch_plus/stock_sounds.h', 'utf8').matchAll(/\{"([^"]+)",\s*"(\/[^"]+)"\}/g)) if (!stock['hatch-library://' + m[2]]) stock['hatch-library://' + m[2]] = m[1];
  const ctx = await b.newContext(VIEW);
  await ctx.route('**/*', (r) => {
    const u = new URL(r.request().url());
    if (process.env.MATCH_ART && u.pathname.includes('/art/')) {
      const file = path.basename(decodeURIComponent(u.pathname));
      const image = path.join(process.env.MATCH_ART, file);
      if (file.endsWith('.jpg') && fs.existsSync(image)) return r.fulfill({ contentType: 'image/jpeg', path: image });
    }
    if (u.pathname.endsWith('/catalog.json') && fs.existsSync(CAT)) return r.fulfill({ contentType: 'application/json', headers: { 'Access-Control-Allow-Origin': '*' }, body: fs.readFileSync(CAT, 'utf8') });
    if (u.origin !== base && u.origin !== cardBase) return r.abort();   // nothing outside this machine (the page's catalogue and pictures too)
    if (u.pathname === '/__card/') return r.fulfill({ contentType: 'text/html', body: '<!doctype html><meta name="viewport" content="width=device-width"><body style="margin:0;background:#000"></body>' });
    if (u.pathname === '/local/hatch/hatch-app.js') return r.fulfill({ contentType: 'application/javascript', body: fs.readFileSync(CARD, 'utf8') });
    if (u.pathname === '/local/apps/app-kit.js') return fs.existsSync(KIT) ? r.fulfill({ contentType: 'application/javascript', body: fs.readFileSync(KIT, 'utf8') }) : r.fulfill({ status: 404, body: '' });

    if (u.pathname.startsWith('/local/')) return r.fulfill({ status: 404, body: '' });
    return r.continue();
  });
  pp = await ctx.newPage(); cp = await ctx.newPage();
  // Both browser clocks follow the Friday evening on FakeDevice.
  for (const browser of [pp, cp]) await browser.clock.setFixedTime(new Date('2026-12-11T19:05:00-06:00'));
  await pp.goto(base + '/', { waitUntil: actions ? 'domcontentloaded' : 'networkidle' }); if (!actions) await sleep(1500);
  await cp.goto(cardBase + '/__card/');
  await cp.addScriptTag({ url: '/local/hatch/hatch-app.js', type: 'module' });
  await cp.waitForFunction(() => !!customElements.get('hatch-app'), null, { timeout: 20000 });
  await cp.addScriptTag({ content: fs.readFileSync(HERE + '/card_host.js', 'utf8') });
  await cp.evaluate(([f, s, a]) => window.matchHost(f, s, a), [JSON.parse(fs.readFileSync(HERE + '/entities.json', 'utf8')), stock, actions]); if (!actions) await sleep(2500);
  if (!actions) {
    // Run the same walk with MATCH_LIGHT=1 for daylight. Home Assistant can override the browser.
    const day = VIEW.colorScheme === 'light';
    const check = async (page, light) => page.waitForFunction(light => {
      const root = window.__el || document.documentElement;
      return getComputedStyle(root).getPropertyValue('--bg').trim() === (light ? '#f1f4fa' : '#0a1429');
    }, light, { timeout: 3000 });
    await check(pp, day);
    await check(cp, day);
    await cp.evaluate(darkMode => { window.__el.hass = { ...window.H.hass(), themes: { darkMode } }; }, day);
    await check(cp, !day);
    await cp.evaluate(() => { window.__el.hass = window.H.hass(); });
    await check(cp, day);
  }
  cardCalls = () => cp.evaluate(() => window.H.calls);
} else {
  const [from, to] = env('MATCH_HOURS').split('-').map(Number), hour = Number(new Intl.DateTimeFormat('en-US', { timeZone: env('MATCH_TZ'), hour: 'numeric', hour12: false }).format(new Date()));
  if (hour < from || hour >= to) { console.log(`outside ${from}:00-${to}:00 there: not now`); await b.close(); process.exit(1); }
  const HATCH = env('MATCH_HATCH'), HA = env('MATCH_HA'), DEV = env('MATCH_DEV'), tf = fs.readFileSync(env('MATCH_HA_TOKEN_FILE'), 'utf8'), TOKEN = (tf.match(/\*\*Long-lived token:\*\* (\S+)/) || [0, tf.trim()])[1];
  // Not in the Hatch's first 100 s: two pages loading while it starts used up its memory once (2026-12-14).
  for (;;) { const up = await fetch(HATCH + '/api/state').then((r) => r.json()).then((s) => s.up).catch(() => null); if (up == null || up >= 100) break;
    console.log(`the Hatch started ${up} s ago: waiting`); await sleep((100 - up) * 1000 + 1000); }
  // The Hatch's own page: of its requests only the ones that read go through.
  pp = await (await b.newContext(VIEW)).newPage();
  await pp.route('**/api/do', (r) => { let op = ''; try { op = JSON.parse(r.request().postData() || '{}').op; } catch (e) { /* not JSON */ }
    if (['about', 'controls'].includes(op)) return r.continue(); caught.page.push(r.request().postData()); return r.fulfill({ status: 200, json: { ok: true } }); });
  // The deployed card, inside Home Assistant: of what it asks, only the reads go through.
  const cctx = await b.newContext(VIEW);
  await cctx.addInitScript(([t, u]) => { if (location.origin !== u) return;
    localStorage.setItem('hassTokens', JSON.stringify({ access_token: t, token_type: 'Bearer', expires_in: 86400, hassUrl: u, clientId: u + '/', expires: Date.now() + 864e5, refresh_token: '' }));
    window.__caught = [];
    const op = (m) => { try { return JSON.parse((m.service_data || {}).body || '{}').op; } catch (e) { return ''; } };
    const reads = (m) => /_(hatch_items|hatch_stock|library_page)$/.test(m.service || '') || (/_hatch_request$/.test(m.service || '') && ['controls', 'about', 'recent'].includes(op(m)));
    const wsRead = (m) => m && (m.type === 'call_service' ? reads(m) : !/update|delete|remove|create|save|set/.test(m.type || ''));
    const relayRead = (p, body) => p === 'hatch_relay/call' && body && ((body.rest && String(body.rest.method).toUpperCase() === 'GET') || (body.ws && wsRead(body.ws)));
    setInterval(() => { const ha = document.querySelector('home-assistant'); if (!ha || !ha.hass || ha.hass.__fenced) return; const h = ha.hass, ca = h.callApi, cw = h.callWS;
      h.callService = (d, s) => { window.__caught.push(`${d}.${s}`); return Promise.resolve({}); };
      h.callApi = (m, p, body) => { if (String(m).toUpperCase() === 'GET' || relayRead(p, body)) return ca.call(h, m, p, body); window.__caught.push(`${m} ${p}`); return Promise.resolve({}); };
      h.callWS = (m) => { if (m && !wsRead(m)) { window.__caught.push(`ws ${m.domain}.${m.service} ${op(m)}`); return Promise.resolve({ response: { status: 200, body: '{"ok":true}' } }); } return cw.call(h, m); };
      h.__fenced = true; }, 10); }, [TOKEN, HA]);
  cp = await cctx.newPage();
  // MATCH_CARD_FILE: a card file to try in Home Assistant before it is deployed there (served to this browser only).
  if (process.env.MATCH_CARD_FILE) await cp.route(/\/hatch-app\.js(\?|$)/, (r) => r.fulfill({ contentType: 'application/javascript', body: fs.readFileSync(process.env.MATCH_CARD_FILE, 'utf8') }));
  await Promise.all([pp.goto(HATCH + '/', { waitUntil: 'networkidle' }).then(() => sleep(2500)),
    cp.goto(HA + '/hatch-app/hatch', { waitUntil: 'networkidle', timeout: 60000 }).catch(() => {}).then(() => sleep(9000)).then(() => cp.screenshot({ path: path.join(OUT, 'card-list-of-hatches.png') }).catch(() => {}))
      .then(() => cp.locator('hatch-app').evaluate((e, d) => e._open(d), DEV)).then(() => sleep(8000))]);
  cardCalls = () => cp.evaluate(() => window.__caught || []);
}
pp.on('pageerror', (e) => errs.page.push(String(e).slice(0, 200))); cp.on('pageerror', (e) => errs.card.push(String(e).slice(0, 200)));
const page = { name: 'page', p: pp, attr: 'data-a', scope: '', sel: PAGE_SEL, snap: () => pp.evaluate(([f, s]) => (0, eval)(`(${f})`)(document, s), [SNAP.toString(), PAGE_SEL]) };
const card = { name: 'card', p: cp, attr: 'data-act', scope: 'hatch-app ', sel: CARD_SEL, snap: () => cp.locator('hatch-app').evaluate((e, [f, s]) => (0, eval)(`(${f})`)(e.shadowRoot, s), [SNAP.toString(), CARD_SEL]) };
const sides = [page, card];

// A press, named the way both sides name it: the action and its value. False when that side has no such control.
const press = async (side, a, v) => {
  const l = side.p.locator(`${side.scope}[${side.attr}="${a}"]${v == null ? '' : `[data-v="${v}"]`}`).first();
  if (!(await l.count()) || !(await l.isVisible().catch(() => false))) return false;
  // The floating tabs can cover the last row even though it is inside the viewport.
  await l.evaluate((el) => el.scrollIntoView({ block: 'center', inline: 'nearest', behavior: 'instant' }));
  await l.click({ timeout: 4000 });
  return true;
};
const both = async (a, v) => { const r = await Promise.all(sides.map((s) => press(s, a, v))); await sleep(WAIT); return r; };
const values = (side, a) => side.p.locator(`${side.scope}${side.sel.body} [${side.attr}="${a}"]`).evaluateAll((els) => els.map((e) => e.getAttribute('data-v')).filter(Boolean));

/* ---------- compare ---------- */
const key = (x) => [x.region, x.kind, x.name, x.value, x.state].join(' | ');
const show = (x) => `${x.region}: ${x.kind} "${x.name}"${x.value ? ` = ${x.value}` : ''}${x.state ? ` [${x.state}]` : ''}`;
const excused = (screen, side, line) => EXC.find((e) => (!e.screen || new RegExp(e.screen).test(screen)) && (!e.side || e.side === side) && new RegExp(e.line).test(line));
function diff(a, c) {   // the longest run of equal lines in the same order; the rest is one side's own
  const n = a.length, m = c.length, t = Array.from({ length: n + 1 }, () => new Uint16Array(m + 1));
  for (let i = n - 1; i >= 0; i--) for (let j = m - 1; j >= 0; j--) t[i][j] = key(a[i]) === key(c[j]) ? t[i + 1][j + 1] + 1 : Math.max(t[i + 1][j], t[i][j + 1]);
  const same = [], onlyA = [], onlyB = []; let i = 0, j = 0;
  while (i < n && j < m) { if (key(a[i]) === key(c[j])) same.push([a[i++], c[j++]]); else if (t[i + 1][j] >= t[i][j + 1]) onlyA.push(a[i++]); else onlyB.push(c[j++]); }
  onlyA.push(...a.slice(i)); onlyB.push(...c.slice(j));
  return { same, onlyA, onlyB };
}
const results = [];
async function screen(name, reached = [true, true]) {
  if (only.length && !only.includes(name)) return;
  const file = name.replace(/[^a-z0-9]+/gi, '-'), r = { name, reached, content: [], layout: [], excused: [] };
  if (!reached.some(Boolean)) r.content.push({ side: 'both', line: 'SCREEN: neither side reached this screen' });
  if (reached[0] !== reached[1]) r.content.push({ side: reached[0] ? 'page' : 'card', line: `SCREEN: only the ${reached[0] ? 'page' : 'card'} has this screen` });
  const snaps = [null, null];
  for (const [k, s] of sides.entries()) if (reached[k]) { snaps[k] = await s.snap().catch((e) => ({ error: String(e).slice(0, 200) })); await s.p.screenshot({ path: `${OUT}/${file}-${s.name}.png` }); }
  if (snaps[0] && snaps[1] && snaps[0].items && snaps[1].items) {
    const d = diff(snaps[0].items, snaps[1].items), left = [...d.onlyB];
    // The same item on both sides at another place in the order: told once, as an order difference.
    for (const x of d.onlyA) { const j = left.findIndex((y) => key(y) === key(x)); if (j < 0) r.content.push({ side: 'page', line: show(x) }); else { left.splice(j, 1); r.content.push({ side: 'order', line: show(x) }); } }
    for (const x of left) r.content.push({ side: 'card', line: show(x) });
    r.items = [snaps[0].items.length, snaps[1].items.length];
    for (const [x, y] of d.same) if (x.box.some((v, i) => Math.abs(y.box[i] - v) > 3)) r.layout.push({ line: show(x), page: x.box, card: y.box });
  } else for (const [k, s] of sides.entries()) if (snaps[k] && snaps[k].error) r.content.push({ side: s.name, line: `ERROR: ${snaps[k].error}` });
  r.excused = r.content.filter((c) => excused(name, c.side, c.line)); r.content = r.content.filter((c) => !excused(name, c.side, c.line));
  results.push(r);
  console.log(`${r.content.length ? 'DIFF' : r.layout.length ? 'LAYOUT' : 'SAME'}  ${name}  (${r.content.length} content, ${r.layout.length} layout${r.excused.length ? `, ${r.excused.length} excused` : ''})`);
}

if (actions) {
  try {
    const { checkActions } = await import('./actions.mjs');
    await checkActions(sides, OUT);
  } finally { await stop(); }
  process.exit(0);
}

/* ---------- the walk ---------- */
try {
  await both('tab', 'play');
  for (const [v, n] of [['sound', 'Sound'], ['light', 'Light'], ['ring', 'Touch ring']]) {
    const r = await both('lib', v);
    await screen(`Play / ${n}`, r);
    if (mode === 'sim' && v === 'sound') {
      for (const [kind, name] of [['1', 'Sleep'], ['3', 'Music'], ['5', 'Wake-ups']]) {
        await screen(`Play / Sound / ${name}`, await both('kind', kind));
      }
      await screen('Play / Sound / My recordings', await both('kind', '6'));
      await screen('Play / Sound / Recording menu', await both('menu'));
      await both('kind', '0');
    }
  }
  if (mode === 'sim') {
    await screen('Touch ring / Menu', await both('menu'));
    await both('menu');
  }
  await screen('Touch ring / Add (editor)', await both('addring'));
  if (mode === 'sim') {
    await screen('Touch ring / Choose a sound', await both('e-pick'));
    await screen('Touch ring / Preview on Hatch', await both('preview-to', 'hatch'));
    await both('pickback');
  }
  await both('e-cancel'); await sleep(WAIT);
  { const r = await both('timerui'); await screen('Timer (top row)', r); await both('timerui'); }
  { const r = await both('tab', 'sched'); await screen('Schedule', r); }
  if (mode === 'sim') {
    await screen('Schedule / Menu', await both('menu'));
    await screen('Schedule / Duplicate (editor)', await both('dupsched'));
    await both('e-cancel');
  }
  { const r = await both('addsched'); await screen('Schedule / Add (editor)', r); await both('e-cancel'); await sleep(WAIT); }
  if (mode === 'sim') {
    // A step's Home Assistant event, with its name typed in.
    const r = await both('addsched');
    for (const s of sides) { const f = s.p.locator(`${s.scope}[data-k="e-evname"]`).first(); if (await f.count()) { await f.fill('lights_out'); await f.evaluate((el) => el.scrollIntoView({ block: 'center', behavior: 'instant' })); } }
    await sleep(WAIT); await screen('Schedule / Add (editor) / Home Assistant event', r); await both('e-cancel'); await sleep(WAIT);
  }
  { const r = await both('tab', 'more'); await screen('Settings', r); }
  const groups = [[], []]; for (const [k, s] of sides.entries()) groups[k] = await values(s, 'set');
  for (const g of [...new Set([...groups[0], ...groups[1]])]) {
    await both('tab', 'more'); const r = await both('set', g); await screen(`Settings / ${g}`, r);
    if (g === 'sound' && mode === 'sim') {
      const opened = await both('archui');
      if (opened.some(Boolean)) await screen('Settings / sound / archive', opened);
    }
    const subs = [[], []]; for (const [k, s] of sides.entries()) if (r[k]) subs[k] = (await values(s, 'set')).filter((x) => x !== g && !groups[k].includes(x));
    for (const sub of [...new Set([...subs[0], ...subs[1]])]) {
      await both('tab', 'more'); const r1 = await both('set', g), r2 = await both('set', sub); await screen(`Settings / ${g} / ${sub}`, [r1[0] && r2[0], r1[1] && r2[1]]);
      if (mode === 'sim' && sub === 'clockrule') await screen('Settings / clock / window', await both('b-mode', '1'));
    }
  }
  await both('tab', 'play'); await both('lib', 'sound');
  caught.card = await cardCalls().catch(() => []);
} finally { await stop(); }

/* ---------- the report ---------- */
// A line that differs on four screens or more is the frame every screen stands in (the top row, what is on now, the
// tabs): told once in the report, not under every screen.
const seen = new Map(); for (const r of results) for (const c of r.content) { c.k = `${c.side} ${c.line.replace(/^top: text ".*"$/, 'top: text <the screen\'s title>')}`; seen.set(c.k, (seen.get(c.k) || 0) + 1); }
const frame = [...seen].filter(([, n]) => n >= 4), own = (r) => r.content.filter((c) => seen.get(c.k) < 4);
const total = results.reduce((n, r) => n + r.content.length, 0), bad = results.filter((r) => r.content.length), lay = results.filter((r) => !r.content.length && r.layout.length);
const md = [`# Page and card, screen by screen (${mode === 'sim' ? 'the pretend Hatch' : 'a Hatch and its deployed card'})`, '',
  `${results.length} screens: ${results.length - bad.length - lay.length} the same, ${lay.length} with the same content and another layout, ${bad.length} with other content.`,
  `Content differences: ${total} (${frame.length} of them are the frame, on four screens or more); items in another place or size: ${results.reduce((n, r) => n + r.layout.length, 0)}; excused by exceptions.json: ${results.reduce((n, r) => n + r.excused.length, 0)}.`, '',
  '## On four screens or more (the frame): told once', '', ...frame.map(([k, n]) => `- ${k.replace(/^(page|card) /, 'only on the $1: ').replace(/^order /, 'another place in the order: ')}  (${n} screens)`), '',
  '| Screen | Content, its own | Layout | Items page / card |', '|---|---|---|---|',
  ...results.map((r) => `| ${r.name} | ${own(r).length || 'same'} | ${r.layout.length || 'same'} | ${r.items ? r.items.join(' / ') : '-'} |`), ''];
for (const r of results) if (own(r).length || r.layout.length) {
  md.push(`## ${r.name}`, '');
  for (const side of ['page', 'card', 'order']) { const l = own(r).filter((c) => c.side === side); if (l.length) md.push(side === 'order' ? 'On both, at another place in the order:' : `Only on the ${side}:`, ...l.map((c) => `- ${c.line}`), ''); }
  if (r.layout.length) md.push('The same item at another place or size ([left, top, width, height], page then card):', ...r.layout.slice(0, 40).map((c) => `- ${c.line}: ${JSON.stringify(c.page)} / ${JSON.stringify(c.card)}`), '');
}
md.push('## Not sent (what either side would have changed)', '', `page: ${JSON.stringify(caught.page)}`, `card: ${JSON.stringify(caught.card)}`, '', `page errors: ${JSON.stringify(errs)}`);
fs.writeFileSync(`${OUT}/report.md`, md.join('\n'));
fs.writeFileSync(`${OUT}/report.json`, JSON.stringify({ results, caught, errs }, null, 1));
console.log(`\n${results.length} screens: ${results.length - bad.length - lay.length} same, ${lay.length} layout only, ${bad.length} content; ${total} content differences. Report: ${OUT}/report.md`);
if (errs.page.length || errs.card.length) console.log(`page errors: ${JSON.stringify(errs)}`);

/* ---------- the baseline: what still differs may only shrink ---------- */
// Numbers are left out of a line here, so that a volume or a count that moves is not a new difference.
const flat = (c) => `${c.side} ${c.line.replace(/\d+/g, '#')}`, BASE = HERE + '/baseline.json';
const now = {}; for (const r of results) now[r.name] = { content: [...new Set(r.content.map(flat))].sort(), layout: r.layout.length };
if (mode !== 'sim') process.exit(total ? 1 : 0);
if (WRITE) { fs.writeFileSync(BASE, JSON.stringify(now, null, 1) + '\n'); console.log(`baseline written: ${Object.values(now).reduce((n, x) => n + x.content.length, 0)} content differences on ${Object.keys(now).length} screens`); process.exit(0); }
const was = fs.existsSync(BASE) ? JSON.parse(fs.readFileSync(BASE, 'utf8')) : {};
let fresh = 0, closed = 0;
for (const [name, x] of Object.entries(now)) {
  if (only.length && !only.includes(name)) continue;
  const w = was[name] || { content: [], layout: 0 };
  for (const line of x.content) if (!w.content.includes(line)) { fresh++; console.log(`NEW DIFFERENCE  ${name}: ${line}`); }
  closed += w.content.filter((line) => !x.content.includes(line)).length;
  if (!x.content.length && !w.content.length && x.layout > w.layout) { fresh++; console.log(`NEW DIFFERENCE  ${name}: ${x.layout} items at another place or size (${w.layout} before)`); }
}
if (!only.length) for (const name of Object.keys(was)) if (!now[name]) { fresh++; console.log(`NEW DIFFERENCE  the screen "${name}" was not reached`); }
if (errs.page.length || errs.card.length) fresh++;
console.log(fresh ? `${fresh} NEW: the page and the card moved further apart` : `MATCH OK: nothing new differs${closed ? ` (${closed} of the baseline's differences are closed: write it afresh with --write-baseline)` : ''}`);
process.exit(fresh ? 1 : 0);
