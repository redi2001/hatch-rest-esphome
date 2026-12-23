// The Hatch's own web page in a real browser, against the simulator (tests/hatch_web_sim.py: the firmware's request
// code and a pretend Hatch). Needs node with playwright-core and a Chromium:
//   NODE_PATH=<dir with playwright-core> CHROMIUM=<chrome binary> node tests/browser/hatch_web_page.mjs [chromium|webkit]
import { createRequire } from 'module';
import { spawn } from 'child_process';
import path from 'path';
import { fileURLToPath } from 'url';
import { make } from '../page/stock_file.mjs';
const require = createRequire(process.env.PW_FROM ? process.env.PW_FROM + '/' : import.meta.url);
const { chromium, webkit } = require('playwright-core');
const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
const OUT = process.env.OUT || ROOT + '/work/';
const engine = process.argv[2] || 'chromium';
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
let bad = 0; const ok = (c, what, extra = '') => { console.log((c ? '  ok   ' : '  FAIL ') + what + (extra ? '  ' + extra : '')); if (!c) bad++; };

const port = 18700 + Math.floor(Math.random() * 200);
const sim = spawn('python3', [ROOT + '/tests/hatch_web_sim.py', String(port)], { stdio: ['ignore', 'pipe', 'inherit'] });
await new Promise((res, rej) => { sim.stdout.on('data', (d) => { if (String(d).includes('http://')) res(); }); sim.on('exit', () => rej(new Error('the simulator did not start'))); setTimeout(() => rej(new Error('the simulator took too long')), 60000); });
const base = `http://127.0.0.1:${port}`;
const simSet = (p) => fetch(base + '/__sim/' + p).then((r) => r.json());
const log = async () => (await simSet('log')).log;
const state = () => fetch(base + '/api/state').then((r) => r.json());
const items = () => fetch(base + '/api/items').then((r) => r.json());

const b = await (engine === 'webkit' ? webkit : chromium).launch({ executablePath: process.env.CHROMIUM || undefined, args: engine === 'webkit' ? [] : ['--no-sandbox', '--use-fake-device-for-media-stream', '--use-fake-ui-for-media-stream'] });
const W = Number(process.env.W || 390);
const ctx = await b.newContext({ viewport: { width: W, height: 844 }, deviceScaleFactor: 2, timezoneId: 'America/Chicago', colorScheme: 'dark' });
// The card's public catalogue and pictures: not reached (as on the Hatch's own Wi-Fi) until a stub is put there below.
let cdn = null; const cdnAsked = [];
await ctx.route('https://cdn.jsdelivr.net/**', (r) => { cdnAsked.push(r.request().url()); return cdn ? cdn(r) : r.abort('internetdisconnected'); });
const p = await ctx.newPage(); const errs = [];
p.on('pageerror', (e) => errs.push(String(e).slice(0, 300)));
// A refused request is logged by the browser as a failed load: the test provokes one on purpose.
p.on('console', (m) => { if (m.type() === 'error' && !/favicon|Failed to load resource/.test(m.text())) errs.push('console: ' + m.text().slice(0, 200)); });
const txt = (sel = '.scroll') => p.locator(sel).innerText();
// After a press the page asks the Hatch and draws the answer. That is waited for, not a fixed time: until a request
// the page made since has been answered and none is out (twice in a row), then a frame drawn; where the press asks
// the Hatch nothing, 120 ms; `most` at the longest. (It was 350 ms after every press and half a second after most
// saves: over a minute of the run.)
let out = 0, asked = 0;
const mine = (r) => r.url().startsWith(base + '/api/');
p.on('request', (r) => { if (mine(r)) { out++; asked++; } });
p.on('requestfinished', (r) => { if (mine(r)) out = Math.max(0, out - 1); });
p.on('requestfailed', (r) => { if (mine(r)) out = Math.max(0, out - 1); });
const settle = async (most = 350, since = asked) => {
  const from = Date.now();
  for (let quiet = 0; Date.now() - from < most;) {
    await sleep(25);
    const waited = Date.now() - from;
    quiet = out === 0 && (asked !== since || waited >= 120) ? quiet + 1 : 0;
    if (quiet >= 2) break;
  }
  await p.evaluate(() => new Promise((done) => requestAnimationFrame(() => done()))).catch(() => {});
};
const tap = async (sel, opt) => { const since = asked; await p.locator(sel).first().click(opt); await settle(350, since); };
// The touch ring: the third part of Play (as in the Home Assistant card).
const ring = async () => { await tap('[data-a="tab"][data-v="play"]'); await tap('[data-a="lib"][data-v="ring"]'); };
// The page looks at the Hatch every 2.5 s by itself (the wait at the start of this test sees that it does). Where a
// step only needs the page to have looked once more, it is asked to look now and the answer is waited for.
const look = async () => { await p.evaluate(() => poll()); await sleep(250); };
const setRange = async (sel, v) => { await p.evaluate(([s, val]) => { const el = document.querySelector(s); el.dispatchEvent(new PointerEvent('pointerdown', { bubbles: true })); el.value = String(val); el.dispatchEvent(new Event('input', { bubbles: true })); el.dispatchEvent(new Event('change', { bubbles: true })); document.dispatchEvent(new PointerEvent('pointerup', { bubbles: true })); }, [sel, v]); await sleep(450); };
const type = async (sel, v) => { await p.locator(sel).fill(v); await sleep(150); };
const doOp = (body) => fetch(base + '/api/do', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body) }).then((r) => r.json());
const overflow = () => p.evaluate(() => document.documentElement.scrollWidth > window.innerWidth + 1);

// The run goes in sections. Each is timed. One that throws (a button that is not there, a wait that runs out) is told
// as failed under its name with a picture of the screen, and the run goes on with the next: one broken step does not
// hide what the sections after it have to say. (They share the pretend Hatch, so a section that stopped half-way can
// make a later one fail too: the first one listed is the one to look at.)
const sections = [];
let s, it, l;   // the state, the lists and the simulator's log as last read: every section reads them afresh
p.setDefaultTimeout(10000);
const section = async (name, run) => {
  const from = Date.now(), had = bad;
  console.log('== ' + name);
  try { await run(); } catch (e) {
    console.log('  FAIL this section stopped: ' + String(e).split('\n')[0].slice(0, 300)); bad++;
    await p.screenshot({ path: OUT + `web-stopped-${sections.length}.png` }).catch(() => {});
  }
  sections.push([name, bad - had, Date.now() - from]);
};

await p.goto(base + '/', { waitUntil: 'networkidle' }); await sleep(600);
await section('first look: an empty Hatch that does not know where it is', async () => {
  ok((await p.locator('.tabs button').allInnerTexts()).map((x) => x.trim()).join(' | ') === 'Play | Schedule | Settings' && await p.locator('.tabs button.on').getAttribute('data-v') === 'play', 'three tabs, Play first, and the page opens on it', (await p.locator('.tabs button').allInnerTexts()).join('|'));
  ok((await p.locator('.seg [data-a="lib"]').allInnerTexts()).map((x) => x.trim()).join(' | ') === 'Sound | Light | Touch ring' && await p.locator('.seg button.on').getAttribute('data-v') === 'sound', 'Play has three parts: Sound, Light, Touch ring; with nothing on it shows the sounds');
  { // Laid out for three: the tabs fill the bar, and Play's three parts stand on one row.
    const box = (sel) => p.locator(sel).evaluateAll((els) => els.map((e) => { const r = e.getBoundingClientRect(); return [Math.round(r.left), Math.round(r.top), Math.round(r.right)]; }));
    const tb = await box('.tabs button'), sg = await box('.seg [data-a="lib"]'), bar = (await box('.tabs'))[0];
    ok(new Set(sg.map((r) => r[1])).size === 1 && new Set(tb.map((r) => r[1])).size === 1 && bar[2] - tb[2][2] < 16 && tb[0][0] - bar[0] < 16, 'both rows are laid out for three: one line each, the tabs across the whole bar', JSON.stringify([tb, sg, bar]));
  }
  await ring();
  ok(/^Off$/.test((await txt('.top .st')).trim()) && /Nothing on the touch ring yet/.test(await txt()) && await p.locator('.seg button.on').getAttribute('aria-selected') === 'true', 'a new Hatch: off (the top row says so), an empty touch ring');
  await sleep(3000);
  ok(!/needs to know where it is/.test(await txt()) && (await state()).time.zone === 'Central (Chicago)', 'its timezone came from this browser by itself', JSON.stringify((await state()).time));
  ok(await p.title() === 'Hatch Test' && (await txt('.top h1')).trim() === 'Hatch Test', 'the page carries the Hatch\'s name');
  ok(!(await overflow()), 'nothing runs off the side');
  await p.screenshot({ path: OUT + `web-first-${W}.png` });
  await tap('[data-a="tab"][data-v="more"] >> nth=0'); await tap('[data-a="set"][data-v="clock"]');
  s = await state();
  ok(s.time.zone === 'Central (Chicago)' && s.time.zone_from === 'browser' && (await log()).includes('zone Central (Chicago) (browser)'), 'it is set on the Hatch without a tap, as the phone\'s own', JSON.stringify(s.time));
  ok(/From the phone it was set up with/.test(await txt('#zone-from')) && !(await p.locator('select[data-k="zone"] option[value="@auto"]').count()), 'and the page says where it came from');
  await settle(400);
  ok(!/needs to know where it is/.test(await txt()) && !(await p.locator('[data-a="zonehere"]').count()), 'and the prompt is gone');
  await p.locator('select[data-k="zone"]').selectOption('Sydney, Melbourne'); await settle(500);
  s = await state(); ok(s.time.zone === 'Sydney, Melbourne' && s.time.zone_from === 'page' && /^Chosen here$/.test((await txt('#zone-from')).trim()), 'another one can be picked from the list', JSON.stringify(s.time));
  await tap('.top [data-a="set"]');
  await type('input[data-k="label"]', "Emma's Hatch"); await p.locator('input[data-k="label"]').blur(); await sleep(700);
  ok((await state()).label === "Emma's Hatch" && (await txt('.top h1')).trim() === "Emma's Hatch" && await p.title() === "Emma's Hatch", 'a name typed in Settings becomes the page\'s title');
  ok(await p.locator('[data-a="set"]').count() >= 6 && /12-hour/.test(await txt('[data-a="set"][data-v="clock"]')) && /home-wifi/.test(await txt('[data-a="set"][data-v="wifi"]')), 'Settings is a short list of its groups, each with what it is set to now');
  await tap('[data-a="set"][data-v="wifi"]'); const wf = (await txt()).replace(/\n/g, ' '); ok((await txt('.top h1')).trim() === 'Wi-Fi', 'a group opens on a screen of its own, under its name');
  await tap('.top [data-a="set"]'); await tap('[data-a="set"][data-v="about"]'); const ab = (await txt()).replace(/\n/g, ' '); await tap('.top [data-a="set"]');
  ok(/Network\s*home-wifi/.test(wf) && /192\.168\.1\.50/.test(wf) && /Plugged in · 87%/.test(ab) && /Firmware\s*2026\.10\.0 \(pretend\)/.test(ab), 'Wi-Fi shows the network and the address, About the power and the firmware', ab.slice(-400));
  await tap('[data-a="set"][data-v="lock"]');
  ok((await txt('.top h1')).trim() === 'Buttons' && /Child Lock\s*Buttons are\s*Unlocked\s*Locked/i.test(await txt()) && await p.locator('[data-a="b-lock"][data-v="0"].on').count() === 1, 'Buttons: Child Lock says what the buttons are, the lit side is the state');
  await tap('[data-a="b-lock"][data-v="1"]'); ok((await state()).lock === true && await p.locator('[data-a="b-lock"][data-v="1"]').getAttribute('aria-pressed') === 'true', 'a tap on Locked locks');
  await tap('[data-a="b-lock"][data-v="1"]'); ok((await state()).lock === true, 'a second tap on Locked changes nothing');
  await tap('[data-a="b-lock"][data-v="0"]'); ok((await state()).lock === false && await p.locator('[data-a="b-lock"][data-v="0"].on').count() === 1, 'a tap on Unlocked unlocks');
  await tap('.top [data-a="set"]'); await tap('[data-a="set"][data-v="clock"]');
  await tap('[data-a="clock24"]');
  ok((await state()).local_controls.clock_24h === true && await p.locator('[data-a="clock24"]').getAttribute('aria-checked') === 'true', '24-hour time is a switch in Settings');
  await tap('[data-a="set"][data-v="clockrule"]');
  ok((await txt('.top h1')).trim() === 'When it shows' && await p.locator('[data-a="b-mode"]').count() === 4 && await p.locator('select[data-k="child_lock-mode"]').count() === 0, 'the clock\'s rule opens by itself');
  await tap('[data-a="b-mode"][data-v="3"]'); await tap('[data-a="b-rule-save"]');
  s = await state(); ok(s.local_controls.clock.mode === 3 && s.local_controls.clock_24h === true && s.local_controls.child_lock.mode === 0 && /While light and sound are off/.test(await txt('section')) && (await txt('.top h1')).trim() === 'Clock', 'and saving it keeps the other settings', JSON.stringify(s.local_controls));
  await tap('[data-a="set"][data-v="clockrule"]'); await tap('[data-a="b-mode"][data-v="0"]'); await tap('[data-a="b-rule-save"]');
  await tap('.top [data-a="set"]'); await tap('[data-a="set"][data-v="lock"]');
  await tap('[data-a="set"][data-v="lockrule"]');
  ok((await txt('.top h1')).trim() === 'Lock automatically' && await p.locator('[data-a="b-mode"]').count() === 3 && await p.locator('select[data-k="clock-mode"]').count() === 0 && await p.locator('[data-a="b-mode"][data-v="0"].on').count() === 1, 'and Child Lock\'s rule on a screen of its own: Never, At set times, While light or sound is on');
  await tap('[data-a="b-mode"][data-v="1"]');
  ok(await p.locator('input[data-k="b-start"]').inputValue() === '19:00' && await p.locator('input[data-k="b-end"]').inputValue() === '07:00' && await p.locator('.day.sel').count() === 7, '"At set times" opens its times and days');
  await tap('[data-a="b-day"][data-v="0"]'); await tap('[data-a="b-day"][data-v="6"]');
  ok(await p.locator('.day.sel').count() === 5 && (await state()).local_controls.child_lock.mode === 0, 'a day taken off is on the screen only: nothing is sent before Save');
  await tap('.top [data-a="set"]');
  ok((await txt('.top h1')).trim() === 'Buttons' && /Lock automatically\s*Never/.test(await txt()) && (await state()).local_controls.child_lock.mode === 0, 'the arrow leaves without saving: the rule is as it was');
  await tap('[data-a="set"][data-v="lockrule"]');
  ok(await p.locator('[data-a="b-mode"][data-v="0"].on').count() === 1, 'and what was chosen and not saved is forgotten');
  await tap('[data-a="b-mode"][data-v="1"]'); await tap('[data-a="b-day"][data-v="0"]'); await tap('[data-a="b-day"][data-v="6"]'); await tap('[data-a="b-rule-save"]');
  s = await state(); ok(s.local_controls.child_lock.mode === 1 && s.local_controls.child_lock.days === 62 && s.local_controls.child_lock.start === 1140 && s.local_controls.clock_24h === true && (await txt('.top h1')).trim() === 'Buttons' && /Lock automatically\s*Mon to Fri · 19:00 – 07:00/.test(await txt()), 'Save keeps the rule on the Hatch, the other settings with it, and goes back to Buttons', JSON.stringify(s.local_controls));
  await tap('[data-a="set"][data-v="lockrule"]'); await tap('[data-a="b-mode"][data-v="0"]'); await tap('[data-a="b-rule-save"]');
  ok((await state()).local_controls.child_lock.mode === 0 && /Lock automatically\s*Never/.test(await txt()), 'and "Never" takes it off again');
  await tap('.top [data-a="set"]'); ok(await p.locator('[data-a="set"]').count() >= 6 && (await txt('.top h1')).trim() === "Emma's Hatch", 'and the arrow goes back to the list');
  await tap('[data-a="set"][data-v="wifi"]');
  await tap('[data-a="network-open"]');
  await type('#network-form [name="ssid"]', 'Another network');
  await type('#network-form [name="password"]', 'example-only');
  await tap('#network-form [type="submit"]');
  ok((await txt('.sheet')).includes('Another network') && !(await txt('.sheet')).includes('example-only'), 'confirm the chosen Wi-Fi without the password');
  await tap('[data-a="ask-no"]');
  ok(!(await log()).includes('try Another network'), 'cancel leaves the Wi-Fi unchanged');
  await tap('#network-form [type="submit"]');
  await tap('[data-a="ask-yes"]');
  ok((await log()).includes('try Another network') && (await txt()).includes('Trying Another network'), 'confirmation starts the Wi-Fi change');
  await tap('[data-a="network-cancel"]');
  await tap('[data-a="network-open"]');
  ok(await p.locator('#network-form [name="password"]').inputValue() === '', 'cancel clears the Wi-Fi password');
  await tap('[data-a="network-cancel"]');
  await tap('[data-a="address"]'); ok((await log()).includes('address'), 'the address can be shown on the Hatch\'s clock');
  await p.screenshot({ path: OUT + `web-settings-${W}.png`, fullPage: false });

});
await section('a touch ring item', async () => {
  await ring(); await tap('[data-a="addring"]');
  ok((await txt('.top')).trim() === 'New touch ring item' && await p.locator('footer [data-a="e-save"]').count() === 1, 'the editor opens with Save and Cancel');
  await tap('[data-a="e-save"]'); ok(/Give it a name/.test(await txt('#over')), 'it will not save without a name');
  await type('input[data-k="e-name"]', 'Bedtime');
  await tap('[data-a="e-color"][title="Blue"]');
  await setRange('input[data-k="e-b"]', 20);
  await tap('[data-a="e-pick"]');
  ok((await txt('.top')).trim() === 'Choose a sound', 'the sound picker opens');
  for (let i = 0; i < 40 && !(await p.locator('.chip', { hasText: 'Sleep' }).count()); i++) await sleep(250);
  ok(await p.locator('.kinds .chip').count() >= 3, 'the card\'s sounds are read and sorted into groups', (await p.locator('.kinds').innerText()).replace(/\n/g, ' | '));
  await tap('.prow .pmain:has-text("Ocean")');
  ok((await txt('.top')).trim() === 'New touch ring item' && /Ocean/.test(await p.locator('.pickline').innerText()), 'picking one comes back to the editor with it');
  await setRange('input[data-k="e-vol"]', 16);
  ok(/Light 20% · Ocean 16%/.test(await p.locator('.steph .sub').innerText()), 'the summary reads "Light 20% · Ocean 16%"', await p.locator('.steph .sub').innerText());
  await p.screenshot({ path: OUT + `web-editor-${W}.png` });
  await tap('[data-a="e-try"]');
  l = await log(); ok(l.includes('light') && l.some((x) => /^play .*Crashing_Ocean/.test(x)), '"Try it" shows the light and plays the sound on the Hatch');
  await tap('[data-a="e-save"]'); await settle(500);
  it = await items();
  ok(it.ring.length === 1 && it.ring[0].name === 'Bedtime' && it.ring[0].b === 20 && it.ring[0].vol === 16 && it.ring[0].rgbw[2] === 255 && /Crashing_Ocean/.test(it.ring[0].uri), 'Save writes it to the Hatch', JSON.stringify(it.ring[0]).slice(0, 130));
  ok(/Bedtime/.test(await txt()) && /Light 20% · Ocean 16%/.test(await txt()) && !(await p.locator('footer').count()), 'and it is on the list');
  await simSet('log'); await tap('[data-a="off"]'); await settle(400);
  await tap('.card [data-a="play"]'); await settle(500);
  s = await state(); ok(s.fav === 0 && s.light.on && s.sound.state === 'playing' && (await p.locator('.card.cur').count()) === 1, 'a tap on it plays it, and it is marked as the one playing');
  ok(/Light on 20%/.test(await txt('.now')) && /Ocean 16%/.test(await txt('.now')), 'the top row says what is on', (await txt('.now')).replace(/\n/g, ' | ').slice(0, 60));

});
await section('a press shows what it does at once, before the Hatch answers; a refusal puts it back', async () => {
  await simSet('slow?ms=1200');
  await p.locator('[data-a="off"]').click(); await sleep(250);
  s = await state(); ok(/^Off$/.test((await txt('.top .st')).trim()) && s.light.on && s.sound.state === 'playing', '"Turn off" shows off at once, before the Hatch has answered');
  await sleep(1400); s = await state(); ok(!s.light.on && s.sound.state === 'idle' && /^Off$/.test((await txt('.top .st')).trim()), 'and stays so once it has');
  await p.locator('.card [data-a="play"]').click(); await sleep(250);
  ok(!(await state()).light.on && (await p.locator('.card.cur').count()) === 1 && /Light on 20%/.test(await txt('.now')) && /Ocean · Starting…/.test(await txt('.now')),
    'a touch-ring item shows its light, its place and "Starting…" before the Hatch answers', (await txt('.now')).replace(/\n/g, ' | ').slice(0, 60));
  await sleep(1400); ok(/Ocean 16%/.test(await txt('.now')) && !/Starting/.test(await txt('.now')), 'then what the Hatch says: playing');
  await simSet('refuse?op=off');
  await p.locator('[data-a="off"]').click(); await sleep(250);
  ok(/^Off$/.test((await txt('.top .st')).trim()), 'a press the Hatch will refuse shows its effect too');
  await sleep(1400);
  ok(/Light on 20%/.test(await txt('.now')) && /Ocean 16%/.test(await txt('.now')) && /Refused for the test/.test(await txt('#over')) && (await state()).light.on, 'refused: the reason, and the page shows what is on again');
  await simSet('slow?ms=0');

});
await section('Play', async () => {
  await tap('.top .tt');
  ok(await p.locator('.tabs button.on').getAttribute('data-v') === 'play' && await p.locator('.seg button.on').getAttribute('data-v') === 'sound', 'the top row opens Play on Sound');
  await setRange('input[data-k="vol"]', 31); s = await state(); ok(s.sound.vol === 31, 'the volume slider sets the volume', String(s.sound.vol));
  await simSet('lag?ms=300'); await simSet('reads');
  await p.locator('.stile:not(.sel):not(:has-text("Rain"))').first().click(); await sleep(150);
  ok(/Starting…/.test(await txt('.now')) && await p.locator('.stile.sel').count() === 1, 'a sound pressed shows at once, with "Starting…" while the Hatch does not play it yet', (await txt('.now')).replace(/\n/g, ' | ').slice(0, 60));
  await sleep(650); const reads = (await simSet('reads')).reads;
  ok(!/Starting/.test(await txt('.now')) && reads >= 2, 'the state is read right after and again a moment later: "playing" shows without waiting for the next look', `${reads} reads`);
  await simSet('lag?ms=0');
  await tap('.stile:has-text("Rain")'); s = await state(); ok(/Steady_Rain/.test(s.sound.uri) && s.sound.vol === 31, 'a tile plays that sound at the volume it has');
  await tap('.chip:has-text("Sleep")'); const sleepRows = await p.locator('.prow').count();
  await type('input[data-k="q"]', 'track 05'); await settle(400);
  ok(sleepRows > 60 && await p.locator('.prow').count() === 1 && await p.evaluate(() => document.activeElement && document.activeElement.dataset.k === 'q'), 'the search narrows the list while the box keeps the keyboard', `${sleepRows} -> ${await p.locator('.prow').count()}`);
  await tap('.prow .pmain'); s = await state(); ok(/Sleep_Track_05/.test(s.sound.uri), 'and a result plays');
  await tap('[data-a="pause"]'); ok((await state()).sound.state === 'paused' && /paused/.test(await txt('.now')), 'pause');
  await tap('[data-a="resume"]'); ok((await state()).sound.state === 'playing', 'and resume');
  ok(!(await p.locator('.prog').count()) && /· on repeat/.test(await txt('.now')), 'a sleep sound on repeat shows no position, only that it repeats', (await txt('.now')).replace(/\n/g, ' '));
  await doOp({ op: 'loop', on: false }); await look();
  ok(await p.locator('.prog').count() === 1 && !(await p.locator('.rep').count()), 'not on repeat, it has a position in the track');
  await setRange('input[data-k="seek"]', 300); s = await state(); ok(Math.abs(s.sound.pos - 300) < 1, 'the position slider moves the track', String(s.sound.pos));
  await tap('[data-a="mute"]'); ok((await state()).sound.muted === true, 'mute'); await tap('[data-a="mute"]');
  await tap('[data-a="timerui"]'); ok((await p.locator('.timer.pick .chip').allTextContents()).join('|') === '15|30|60|90|120' && /^Turn off in\s*15\s*30\s*60\s*90\s*120\s*min$/.test((await txt('.timer.pick')).trim()) && await p.locator('.timer.pick').evaluate((e) => e.getBoundingClientRect().height < 60), 'the timer is one line: five lengths in minutes, up to 120');
  await tap('[data-a="timer"][data-v="30"]'); await settle(500);
  s = await state(); ok(s.off_in === 1800 && /Turns off at \d+:\d\d [AP]M/.test(await txt('.timer:has([data-a="timer"])')) && await p.locator('[data-a="timer"]').count() === 1, 'a timer: off in 30 minutes, with the time it ends and its way out', (await txt('.timer:has([data-a="timer"])')).match(/Turns off at [^\n]*/)?.[0]);
  await tap('[data-a="lib"][data-v="light"]');
  await tap('[data-a="l-color"][title="Red"]'); s = await state(); ok(s.light.on && s.light.rgbw[0] === 255 && s.light.rgbw[2] === 0 && !s.light.rainbow, 'Light: a swatch sets the color');
  await setRange('input[data-k="l-b"]', 4); ok((await state()).light.b === 4, 'the brightness slider sets the brightness');
  await setRange('input[data-k="l-hue"]', 120); s = await state(); ok(s.light.rgbw[1] === 255 && s.light.rgbw[0] === 0, 'the color slider gives any color (120 = green)', JSON.stringify(s.light.rgbw));
  await tap('[data-a="l-rainbow"]'); ok((await state()).light.rainbow === true && /Rainbow/.test(await txt('.now')), 'the rainbow');
  await tap('[data-a="l-rainbow"]'); s = await state(); ok(s.light.on && s.light.rainbow === false && s.light.effect === 'none', 'tapped again, the rainbow is off and the light stays on');
  await tap('[data-a="l-rainbow"]');
  await tap('[data-a="l-fx"][data-v="candle"]'); s = await state(); ok(s.light.effect === 'candle' && s.light.rainbow === false && /Candle/.test(await txt('.now')) && await p.locator('input[data-k="l-hue"]').count() === 0, 'the candle, which hides the color slider');
  await tap('[data-a="l-fx"][data-v="ocean"]'); ok((await state()).light.effect === 'ocean' && /Ocean/.test(await txt('.now')), 'the ocean');
  await tap('[data-a="l-fx"][data-v="breathing"]'); ok((await state()).light.effect === 'breathing' && await p.locator('input[data-k="l-hue"]').count() === 1, 'breathing, which keeps the color slider');
  await setRange('input[data-k="l-hue"]', 240); s = await state(); ok(s.light.effect === 'breathing' && s.light.rgbw[2] === 255, 'a color picked while it breathes: it breathes on in that color', JSON.stringify(s.light));
  await tap('[data-a="l-fx"][data-v="sound"]'); ok((await state()).light.effect === 'sound' && /With the sound/.test(await txt('.now')) && await p.locator('input[data-k="l-hue"]').count() === 1, 'with the sound, which keeps the color slider');
  await setRange('input[data-k="l-hue"]', 120); s = await state(); ok(s.light.effect === 'sound' && s.light.rgbw[1] === 255, 'a color picked while it follows the sound: it goes on in that color', JSON.stringify(s.light));
  ok(await p.locator('input[data-k="l-depth"]').count() === 1, 'and shows how far the light moves');
  await setRange('input[data-k="l-depth"]', 30); ok((await state()).light.depth === 30, 'which can be set');
  await tap('[data-a="l-fx"][data-v="sound"]'); s = await state(); ok(s.light.on && s.light.effect === 'none' && s.light.rgbw[1] === 255 && await p.locator('input[data-k="l-depth"]').count() === 0, 'tapped again, it is off: the light stays on in its color', JSON.stringify(s.light));
  await tap('[data-a="l-fx"][data-v="breathing"]'); await tap('[data-a="l-fx"][data-v="breathing"]'); ok((await state()).light.effect === 'none', 'the same for breathing');
  ok((await p.locator('.fxs .fxt').allTextContents()).join('|') === 'Rainbow|Candle|Ocean|Aurora|Sunset|Breathing|Twinkle|With the sound', 'the effects are a grid of named tiles in a group of their own', (await p.locator('.fxs .fxt').allTextContents()).join('|'));
  await tap('[data-a="l-fx"][data-v="aurora"]'); s = await state(); ok(s.light.effect === 'aurora' && /Aurora/.test(await txt('.now')) && await p.locator('input[data-k="l-hue"]').count() === 0, 'the aurora, with colors of its own');
  await tap('[data-a="l-fx"][data-v="sunset"]'); ok((await state()).light.effect === 'sunset', 'the sunset');
  await tap('[data-a="l-color"][title="Blue"]'); await tap('[data-a="l-fx"][data-v="twinkle"]'); s = await state(); ok(s.light.effect === 'twinkle' && s.light.rgbw[2] === 255 && await p.locator('input[data-k="l-hue"]').count() === 1, 'twinkle, in the light\'s own color');
  await tap('[data-a="l-color"][title="Red"]'); s = await state(); ok(s.light.effect === 'twinkle' && s.light.rgbw[0] === 255, 'a color picked while it twinkles: it twinkles on in that color', JSON.stringify(s.light));
  await tap('[data-a="l-fx"][data-v="candle"]'); await tap('[data-a="l-color"][title="Red"]'); s = await state(); ok(s.light.effect === 'none' && s.light.rgbw[0] === 255, 'a color ends the candle');
  await tap('[data-a="l-off"]'); ok((await state()).light.on === false, 'and off');
  ok(await p.locator('input[data-k="kb"]').count() === 0, 'the clock as bright as the light: no slider of its own');
  await tap('[data-a="clockauto"][data-v="0"]'); ok((await state()).clock.follow === false && await p.locator('input[data-k="kb"]').count() === 1, '"Its own": the clock has its own slider');
  await setRange('input[data-k="kb"]', 60); s = await state(); ok(s.clock.follow === false && s.clock.b === 60, 'which sets the clock by hand');
  await tap('[data-a="clockauto"][data-v="1"]'); ok((await state()).clock.follow === true && await p.locator('input[data-k="kb"]').count() === 0, '"Same as the light": the clock goes back to the light');
  ok((await p.locator('.scroll h3.sec').allTextContents()).join('|') === 'Color|Effect|Clock' && await p.locator('.scroll > section').count() === 3, 'Light is three cards, each under its heading: Color, Effect, Clock');
  await tap('[data-a="showclock"]'); ok((await state()).clock.show === false, 'the clock can be hidden'); await tap('[data-a="showclock"]');
  await p.screenshot({ path: OUT + `web-play-light-${W}.png` });
  ok(!(await overflow()), 'still nothing runs off the side');

});
await section('my recordings: a file from this phone onto the card', async () => {
  await tap('[data-a="lib"][data-v="sound"]');
  await tap('.chip[aria-label="My recordings"]');
  ok(await p.locator('[data-a="addrec"]').isVisible() && await p.locator('.prow').count() === 0, 'My recordings: empty, with a button to add one');
  const choose = async (name, bytes) => { const [fc] = await Promise.all([p.waitForEvent('filechooser'), p.locator('[data-a="addrec"]').click()]); await fc.setFiles({ name, mimeType: 'application/octet-stream', buffer: bytes }); await sleep(900); };
  const sound = (head, n = 40000) => { const d = Buffer.alloc(n, 7); Buffer.from(head, 'latin1').copy(d); return d; };
  // (What is not an MP3 or WAV file is decoded by the browser and goes up as a WAV file. This browser decodes no AAC,
  // so the voice memo here is a 44.1 kHz stereo WAV file under a memo's name: the same road.)
  const memo = (seconds, rate = 44100) => {
    const n = Math.round(seconds * rate), d = Buffer.alloc(44 + 4 * n);
    d.write('RIFF', 0, 'latin1'); d.writeUInt32LE(36 + 4 * n, 4); d.write('WAVEfmt ', 8, 'latin1'); d.writeUInt32LE(16, 16); d.writeUInt16LE(1, 20); d.writeUInt16LE(2, 22);
    d.writeUInt32LE(rate, 24); d.writeUInt32LE(4 * rate, 28); d.writeUInt16LE(4, 32); d.writeUInt16LE(16, 34); d.write('data', 36, 'latin1'); d.writeUInt32LE(4 * n, 40);
    // Left: a 440 Hz tone at half scale. Right: silence. Mixed, a quarter scale.
    for (let i = 0; i < n; i++) d.writeInt16LE(Math.round(16384 * Math.sin((2 * Math.PI * 440 * i) / rate)), 44 + 4 * i);
    return d;
  };
  // What goes up is kept as it leaves the page (a file's bytes are not to be had from the browser afterwards).
  await p.evaluate(() => { const send = XMLHttpRequest.prototype.send, open = XMLHttpRequest.prototype.open; window.sentUp = [];
    XMLHttpRequest.prototype.open = function (m, url) { this.to = url; return open.apply(this, arguments); };
    XMLHttpRequest.prototype.send = function (body) { if (/\/api\/upload/.test(this.to) && body && body.arrayBuffer) { const at = window.sentUp.push([decodeURIComponent(this.to.split('name=')[1]), null]) - 1; body.arrayBuffer().then((b) => { window.sentUp[at][1] = Array.from(new Uint8Array(b)); }); } return send.apply(this, arguments); }; });
  const sent = []; const sentNow = async () => { const all = await p.evaluate(() => window.sentUp); sent.length = 0; for (const [n, b] of all) sent.push([n, Buffer.from(b || [])]); };
  await choose('memo.m4a', sound('\0\0\0 ftypM4A '));
  ok(/^audio\/\*,/.test(await p.locator('#recfile').getAttribute('accept')), 'the chooser offers any sound', await p.locator('#recfile').getAttribute('accept'));
  ok(/Couldn't read this recording/.test(await txt('.toast')) && !(await p.evaluate(() => window.sentUp.length)) && !(await log()).some((l) => /recording/.test(l)) && await p.locator('[data-a="addrec"]').isVisible(), 'a file the browser cannot decode is refused with the reason, nothing sent', await txt('.toast'));
  await choose('Voice memo 1.m4a', memo(1.5)); await settle(600); await sentNow();
  const wav = sent.length === 1 ? sent[0][1] : Buffer.alloc(64);
  ok(sent.length === 1 && sent[0][0] === 'Voice memo 1.wav' && (await log()).includes('recording kept /Recordings/Voice memo 1.wav'), 'a voice memo goes up as a WAV file under the same title', JSON.stringify((await log()).slice(-3)));
  ok(wav.toString('latin1', 0, 4) === 'RIFF' && wav.readUInt16LE(22) === 1 && wav.readUInt32LE(24) === 16000 && wav.readUInt16LE(34) === 16 && wav.length === 44 + 2 * 24000 && wav.readUInt32LE(40) === 48000,
    'one channel, 16 kHz, 16 bits, as long as the memo', `${wav.length} bytes`);
  let peak = 0; for (let i = 44 + 2 * 4000; i < wav.length - 2 * 4000; i += 2) peak = Math.max(peak, Math.abs(wav.readInt16LE(i)));
  ok(peak > 7000 && peak < 9400, 'the two channels are mixed into one', `peak ${peak}`);
  ok(await p.locator('.prow').count() === 1 && /Voice memo 1/.test(await txt('.prow')) && /Recording added/.test(await txt('.toast')), 'and is in the list');
  await choose('memo.mp3', memo(0.5, 22050)); await settle(400); await sentNow();
  ok(sent.length === 2 && sent[1][0] === 'memo.wav' && sent[1][1].length === 44 + 2 * 8000, 'a file only called .mp3 is converted as well', sent.length > 1 ? `${sent[1][0]} ${sent[1][1].length}` : '');
  // (Twenty-one minutes of silence, 8-bit and one channel to keep it small.)
  const long = Buffer.alloc(44 + 21 * 60 * 8000, 128); memo(0, 8000).copy(long); long.writeUInt32LE(long.length - 8, 4); long.writeUInt16LE(1, 22); long.writeUInt32LE(8000, 28); long.writeUInt16LE(1, 32); long.writeUInt16LE(8, 34); long.writeUInt32LE(long.length - 44, 40);
  await choose('long.m4a', long); await sleep(1500); await sentNow();
  ok(/Too long: keep it under 20 minutes/.test(await txt('.toast')) && sent.length === 2, 'a recording longer than fits is refused with the length, nothing sent', await txt('.toast'));
  for (const title of ['Voice memo 1', 'memo']) { await tap(`.prow:has-text("${title}") [data-a="menu"]`); await tap('[data-a="recdel"]'); await tap('[data-a="ask-yes"]'); await settle(500); }
  ok(await p.locator('.prow').count() === 0, 'both taken off again');
  // (a recording made here, with the microphone (this browser's pretend one; this address counts as secure): in the same section, it uses the helpers above)
  ok(await p.locator('[data-a="rec"]').isVisible(), 'where the browser gives a page the microphone there is a Record button');
  await tap('[data-a="rec"]'); await sleep(2600);
  ok(/Recording/.test(await txt('.uprow')) && /0:0[1-3]/.test(await txt('.uprow')) && await p.locator('[data-a="recstop"]').isVisible() && !(await p.locator('[data-a="addrec"]').count()), 'Record shows the time and a Stop button', await txt('.uprow'));
  await tap('[data-a="recstop"]');
  ok(/^Recording \d{4}-\d\d-\d\d \d\d-\d\d$/.test(await p.locator('input[data-k="ask"]').inputValue()), 'Stop asks for a name, with one offered', await p.locator('input[data-k="ask"]').inputValue());
  ok(await p.locator('[data-a="rec"]').isVisible() && !(await p.locator('[data-a="recstop"]').count()), 'and the Record button is back');
  await type('input[data-k="ask"]', 'Story for tonight'); await tap('[data-a="ask-yes"]'); await sleep(1200); await sentNow();
  const story = sent.length === 3 ? sent[2][1] : Buffer.alloc(64), secs = (story.length - 44) / 32000;
  ok(sent.length === 3 && sent[2][0] === 'Story for tonight.wav' && (await log()).includes('recording kept /Recordings/Story for tonight.wav'), 'the recording goes up under that name');
  ok(story.readUInt16LE(22) === 1 && story.readUInt32LE(24) === 16000 && story.readUInt16LE(34) === 16 && secs > 1.5 && secs < 4.5, 'one channel, 16 kHz, 16 bits, as long as it was recorded', `${secs.toFixed(2)} s`);
  let loud = 0; for (let i = 44; i < story.length; i += 2) loud = Math.max(loud, Math.abs(story.readInt16LE(i)));
  ok(loud > 500, 'with the microphone\'s sound in it', `peak ${loud}`);
  await tap('[data-a="rec"]'); await sleep(800); await tap('[data-a="recstop"]'); await tap('[data-a="ask-no"]'); await settle(400); await sentNow();
  ok(sent.length === 3 && await p.locator('.prow').count() === 1, 'Cancel at the name adds nothing');
  await tap('.prow:has-text("Story for tonight") [data-a="menu"]'); await tap('[data-a="recdel"]'); await tap('[data-a="ask-yes"]'); await settle(500);
  await p.evaluate(() => { Object.defineProperty(window, 'isSecureContext', { value: false, configurable: true }); render(); }); await sleep(300);
  ok(await p.locator('[data-a="addrec"]').isVisible() && !(await p.locator('[data-a="rec"]').count()), 'where it does not (a page not served securely) there is no Record button');
  await p.evaluate(() => { delete window.isSecureContext; render(); }); await sleep(200);
  await simSet('busy?on=1');
  await choose('Good night!.mp3', sound('ID3'));
  ok(/playing/.test(await txt('.toast')) && await p.locator('.prow').count() === 0, 'while the Hatch plays from its card the upload waits, and says so', await txt('.toast'));
  await simSet('busy?on=0');
  await choose('Good night!.mp3', sound('ID3'));
  const recLog = await log();
  ok(recLog.includes("recording begin /Recordings/Good night.mp3") && recLog.includes('recording kept /Recordings/Good night.mp3'), "an MP3 goes up under a clean name", recLog.join(' | '));
  ok(await p.locator('.prow').count() === 1 && /Good night/.test(await txt('.prow')) && /Recording added/.test(await txt('.toast')), 'and is in the list at once');
  await choose('Good night!.mp3', sound('ID3'));
  ok(await p.locator('.prow').count() === 2 && /Good night 2/.test(await txt('#list')), 'the same name again gets a number');
  await tap('.prow:has-text("Good night 2") [data-a="menu"]'); await tap('[data-a="recname"]');
  await type('input[data-k="ask"]', 'Bedtime story'); await tap('[data-a="ask-yes"]'); await settle(500);
  ok(/Bedtime story/.test(await txt('#list')) && !/Good night 2/.test(await txt('#list')) && (await log()).includes('recording renamed /Recordings/Bedtime story.mp3'), 'Rename gives it another title');
  await tap('.prow:has-text("Bedtime story") [data-a="menu"]'); await tap('[data-a="recdel"]'); await tap('[data-a="ask-yes"]'); await settle(500);
  ok(await p.locator('.prow').count() === 1 && (await log()).includes('recording deleted /Recordings/Bedtime story.mp3'), 'Delete takes it off the card');
  await p.screenshot({ path: OUT + `web-recordings-${W}.png` });
  await type('input[data-k="q"]', 'good night'); await settle(400);
  ok(await p.locator('.prow').count() === 1 && /My recordings/.test(await txt('.prow')), 'a recording is found by the search like any sound');
  await type('input[data-k="q"]', ''); await sleep(300);
  ok(!(await overflow()), 'nothing runs off the side there either');

});
await section('schedules', async () => {
  await tap('[data-a="tab"][data-v="sched"]');
  const today = await p.evaluate(() => new Date().getDay());   // the page's own day (its timezone is not this machine's)
  ok(new RegExp('Nothing scheduled').test(await txt()), 'Schedule: nothing yet');
  await tap('[data-a="addsched"]');
  await type('input[data-k="e-name"]', 'Wake up'); await p.locator('input[data-k="e-time"]').fill('06:30'); await p.locator('input[data-k="e-time"]').blur(); await sleep(200);
  await tap(`[data-a="e-day"][data-v="${(today + 1) % 7}"]`);
  await p.locator('select[data-k="e-minutes"]').selectOption('60'); await sleep(200);
  await p.locator('select[data-k="e-overlap"]').selectOption('1');
  await tap('[data-a="e-alarm"]');
  await p.locator('input[data-k="e-snooze"]').fill('7');
  await p.locator('input[data-k="e-snooze"]').blur();
  await tap('[data-a="e-color"][title="Green"]'); await setRange('input[data-k="e-b"]', 40);
  await tap('[data-a="e-pick"]'); await tap('.chip:has-text("Wake-ups")'); await tap('.prow .pmain >> nth=0');
  await setRange('input[data-k="e-vol"]', 11);
  await tap('[data-a="e-save"]'); await settle(500);
  it = await items();
  const sc = it.scheds[0];
  ok(it.scheds.length === 1 && sc.name === 'Wake up' && sc.h === 6 && sc.m === 30 && sc.minutes === 60 && sc.enabled && sc.days === ((1 << today) | (1 << ((today + 1) % 7))) && sc.b === 40 && sc.vol === 11 && sc.slot === 9, 'a schedule is saved on the Hatch with its time, days, length and what plays', JSON.stringify(sc).slice(0, 150));
  ok(sc.plan.wake_alarm === true && sc.plan.wait_if_playing === true && sc.plan.snooze_minutes === 7,
    'the editor saves alarm, snooze and overlap settings');
  ok(/6:30\s*AM/.test((await txt()).replace(/\n/g, ' ')) && /Wake up/.test(await txt()) && /1 hr/.test(await txt()), 'and shows on its day');
  await tap('.card [data-a="menu"]'); await tap('[data-a="schedon"]'); await settle(400);
  ok((await items()).scheds[0].enabled === false && /Turned off/.test(await txt()), 'it can be switched off without losing it');
  await tap('.card [data-a="menu"]'); await tap('[data-a="playsched"]'); s = await state(); ok(s.fav === 9 && s.light.rgbw[1] === 255, '"Play now" plays it');
  await ring(); await tap('[data-a="snooze"]'); await settle(400);
  ok((await state()).snoozed_minutes === 7 && /Snoozed · 7 min/.test(await txt()) && !(await p.locator('[data-a="snooze"]').count()), 'a snoozed alarm says how long is left');
  await tap('[data-a="endalarm"]'); await settle(400);
  ok((await state()).snoozed_minutes === 0 && !/Snoozed/.test(await txt()), 'and can be ended from the page');
  await tap('[data-a="tab"][data-v="sched"]');
  await tap('.card .main'); ok((await txt('.top')).trim() === 'Edit schedule' && await p.locator('input[data-k="e-time"]').inputValue() === '06:30', 'a tap opens it for editing, with its time');
  await p.locator('input[data-k="e-time"]').fill('07:15'); await p.locator('input[data-k="e-time"]').blur(); await sleep(200); await tap('[data-a="e-save"]'); await settle(500);
  it = await items(); ok(it.scheds.length === 1 && it.scheds[0].h === 7 && it.scheds[0].m === 15 && it.scheds[0].slot === 9, 'a changed time is saved in the same place');
  await p.screenshot({ path: OUT + `web-schedule-${W}.png` });

});
await section('more ring items: reorder, schedule from one, remove', async () => {
  await ring(); await tap('[data-a="addring"]');
  await type('input[data-k="e-name"]', 'Night light'); await tap('[data-a="e-color"][title="White"]'); await tap('[data-a="e-save"]'); await settle(500);
  ok((await items()).ring.length === 2 && /Light 30% · No sound/.test(await txt()), 'a second item: a light with no sound');
  await tap('.card >> nth=1 >> [data-a="menu"]'); await tap('[data-a="move"]'); await settle(400);
  it = await items(); ok(it.ring[0].name === 'Night light' && it.ring[1].name === 'Bedtime', '"Move up" changes the order on the Hatch');
  await tap('.card >> nth=0 >> [data-a="menu"]'); await tap('[data-a="delring"]');
  ok(/Remove "Night light"/.test(await txt('#over')), 'removing asks first');
  await tap('[data-a="ask-no"]'); ok((await items()).ring.length === 2, 'Cancel keeps it');
  await tap('.card >> nth=0 >> [data-a="menu"]'); await tap('[data-a="delring"]'); await tap('[data-a="ask-yes"]'); await settle(500);
  it = await items(); ok(it.ring.length === 1 && it.ring[0].name === 'Bedtime', 'Remove takes it off the Hatch');

});
await section('the lists change on the Hatch while an editor is open on a place in them', async () => {
  for (const name of ['First extra', 'Second extra']) { await tap('[data-a="addring"]'); await type('input[data-k="e-name"]', name); await tap('[data-a="e-color"][title="White"]'); await tap('[data-a="e-save"]'); await settle(500); }
  ok((await items()).ring.length === 3, 'three items on the ring');
  await tap('.card >> nth=1 >> [data-a="menu"]'); await tap('[data-a="editring"]'); await p.fill('[data-k="e-name"]', 'Edited');
  // Another phone, or an app, takes that very item off: its place is the next item's now.
  { const r = await fetch(base + '/api/do', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ op: 'ring_delete', i: 1 }) }); ok(r.ok && typeof (await r.json()).rev === 'number', 'a change answers with the lists\' new revision'); }
  await look(); await look();   // the page has looked at the Hatch again meanwhile: the editor still holds the lists it opened on
  await tap('[data-a="e-save"]'); await sleep(900);
  it = await items();
  ok(/This changed on the Hatch; look again/.test(await txt('#over')), 'a save made for lists that have changed since is refused, in the Hatch\'s words', await txt('#over'));
  ok(it.ring.length === 2 && it.ring[1].name === 'Second extra' && it.ring[0].name === 'Bedtime', 'and nothing was written over the item that moved into that place', JSON.stringify(it.ring.map((x) => x.name)));
  ok(!(await p.locator('footer [data-a="e-save"]').count()) && /Second extra/.test(await txt()) && !/First extra/.test(await txt()), 'the editor is closed and the lists are read again');
  await tap('.card >> nth=1 >> [data-a="menu"]'); await tap('[data-a="delring"]'); await tap('[data-a="ask-yes"]'); await settle(500);
  it = await items(); ok(it.ring.length === 1 && it.ring[0].name === 'Bedtime', 'the next change, made on the lists as they are, goes through');

});
await section('the Hatch could not save', async () => {
  await simSet('fail?on=1');
  await tap('[data-a="addring"]'); await type('input[data-k="e-name"]', 'Lost'); await tap('[data-a="e-save"]'); await settle(500);
  ok(/could not save/.test(await txt('#over')) && (await txt('.top')).trim() === 'New touch ring item', 'when the Hatch cannot save, the page says so and keeps what was typed');
  await simSet('fail?on=0'); await tap('[data-a="e-cancel"]');

  await tap('.card [data-a="menu"]'); await tap('[data-a="editring"]');
  await tap('[data-a="e-add-step"]');
  await tap('[data-a="e-color"][title="Blue"]');
  await tap('[data-a="e-save"]'); await settle(500);
  it = await items();
  ok(it.ring[0].plan.timing.seconds === 300 && it.ring[0].plan.extra.length === 1, 'a two-step routine saves from the phone editor');
  await tap('.card [data-a="play"]'); await tap('[data-a="nextstep"]');
  ok((await state()).step === 1, 'the running routine can skip forward from the phone');

});
await section("a step's end is chosen from a list or typed; a schedule takes a touch ring item's steps", async () => {
  // (The first touch ring item has two steps from the section before.)
  const end = p.locator('select[data-k="e-end"]'), chosen = () => end.locator('option:checked').innerText();
  await tap('.card [data-a="menu"]'); await tap('[data-a="editring"]');
  ok(!(await end.locator('option[value="hold"]').count()) && (await end.inputValue()) === 't300' && (await chosen()) === 'After 5 min', 'a step that another follows cannot stay on: its end is a length from the list', await end.inputValue());
  await end.selectOption('t600'); await sleep(200);
  ok(!(await p.locator('[data-k="e-seconds"]').count()), 'a length from the list asks for nothing more');
  await tap('[data-a="e-step"][data-v="1"]');
  ok((await end.locator('option[value="hold"]').count()) === 1 && (await end.inputValue()) === 'hold', 'the last step can stay on until it is turned off');
  await end.selectOption('other'); await settle(300);
  ok((await p.locator('input[data-k="e-seconds"]').count()) === 1, '"Other…" asks for the seconds');
  await type('input[data-k="e-seconds"]', '95');
  await tap('[data-a="e-save"]'); await settle(500);
  it = await items();
  ok(it.ring[0].plan.timing.end === 1 && it.ring[0].plan.timing.seconds === 600 && it.ring[0].plan.extra[0].timing.end === 1 && it.ring[0].plan.extra[0].timing.seconds === 95,
    'both ends are saved: ten minutes from the list, and the 95 seconds typed', JSON.stringify([it.ring[0].plan.timing, it.ring[0].plan.extra[0].timing]));
  await tap('.card [data-a="menu"]'); await tap('[data-a="editring"]'); await tap('[data-a="e-step"][data-v="1"]');
  ok((await end.inputValue()) === 't95' && (await chosen()) === 'After 1 min 35 s' && !(await p.locator('[data-k="e-seconds"]').count()), 'a length that is not in the list is shown as it is', await chosen());
  await tap('[data-a="e-cancel"]');
  await tap('[data-a="tab"][data-v="sched"]'); await tap('[data-a="addsched"]');
  await p.locator('select[data-k="e-copy"]').selectOption('0'); await settle(300);
  ok((await p.locator('[data-a="e-step"]').count()) === 2 && (await p.inputValue('[data-k="e-name"]')) === it.ring[0].name, 'Copy from the touch ring: that item\'s steps and, into an empty name, its name',
    await p.inputValue('[data-k="e-name"]'));
  await tap('[data-a="e-cancel"]'); await tap('[data-a="tab"][data-v="play"]');
});
await section('a Hatch that Home Assistant looks after', async () => {
  await simSet('ha?on=1'); await look();
  ok((await p.locator('[data-a="addring"]').count()) === 1 && (await p.locator('.card [data-a="menu"]').count()) > 0 && !/set up from Home Assistant/.test(await txt()), 'with Home Assistant connected: the ring can be edited');
  { const before = (await items()).ring[0].name;
    await tap('.card [data-a="menu"]'); await tap('[data-a="editring"]'); await p.fill('[data-k="e-name"]', 'Renamed'); await tap('[data-a="e-save"]'); await settle(500);
    ok((await items()).ring[0].name === 'Renamed', 'and an edit made there is kept by the Hatch');
    await tap('.card [data-a="menu"]'); await tap('[data-a="editring"]'); await p.fill('[data-k="e-name"]', before); await tap('[data-a="e-save"]'); await settle(500); }
  await tap('.card [data-a="play"]'); ok((await state()).fav === 0, 'and can still be played');
  await tap('[data-a="tab"][data-v="more"]'); await tap('[data-a="set"][data-v="clock"]');
  { // The timezone with Home Assistant connected: Home Assistant's is known, the choice made here stands, and can be given up and made again.
    const shown = () => p.locator('select[data-k="zone"] option').first().innerText();
    await simSet('hazone?zone=berlin'); await look();
    ok((await state()).time.zone === 'Sydney, Melbourne' && /Chosen here · Home Assistant: Central Europe \(Paris, Berlin\)/.test(await txt('#zone-from')), 'Home Assistant reports its timezone: the one chosen here stands, and both are shown', await txt('#zone-from'));
    ok(/Automatic \(Home Assistant: Central Europe \(Paris, Berlin\)\)/.test(await p.locator('select[data-k="zone"] option[value="@auto"]').innerText()), 'and "Automatic" is offered');
    await p.locator('select[data-k="zone"]').selectOption('@auto'); await settle(600);
    s = await state();
    ok(s.time.zone_from === 'ha' && s.time.rule === '<+01>-1<+02>-2,M3.5.0,M10.5.0/3' && (await shown()) === 'Central Europe (Paris, Berlin)' && /^From Home Assistant$/.test((await txt('#zone-from')).trim()), 'Automatic: Home Assistant\'s timezone is used and named', JSON.stringify(s.time));
    ok(!(await p.locator('select[data-k="zone"] option[value="@auto"]').count()), 'and there is nothing to go back from');
    await simSet('hazone?zone=kathmandu'); await look();
    ok((await state()).time.zone_from === 'ha' && (await shown()) === '<+0545>-5:45', 'a timezone the page has no name for is used and shown by its rule', await shown());
    await simSet('hazone?zone=newfoundland'); await look();
    ok((await shown()) === '<-0330>3:30<-0230>2:30,M3.2.0,M11.1.0', 'with summer time too', await shown());
    await p.locator('select[data-k="zone"]').selectOption('Central (Chicago)'); await settle(600);
    s = await state();
    ok(s.time.zone === 'Central (Chicago)' && s.time.zone_from === 'page' && s.time.ha === '<-0330>3:30<-0230>2:30,M3.2.0,M11.1.0', 'and one can be chosen here with Home Assistant connected', JSON.stringify(s.time));
    ok(!/needs to know where it is/.test(await txt()) && !(await overflow()), 'nothing runs off the side'); }
  await simSet('ha?on=0');
  await simSet('time?on=0'); await look(); await ring();
  ok(/doesn't know the time yet/.test(await txt()), 'a Hatch without the time says so');
  await tap('[data-a="tab"][data-v="more"]'); await tap('[data-a="set"][data-v="clock"]'); await tap('[data-a="timehere"]');
  ok((await state()).time.valid, 'the phone can supply the time without internet');
  await simSet('first_login?on=1');
  await p.reload({ waitUntil: 'networkidle' });
  ok(await p.getByRole('heading', { name: 'Set up your Hatch' }).isVisible()
    && await p.getByLabel('Home Wi-Fi name').isVisible() && await p.getByLabel('Password for this page').isVisible(),
    'a new Hatch shows one screen: its name, the home Wi-Fi and the page password');
  await p.getByLabel('Home Wi-Fi name').fill('Home');
  await p.getByLabel('Wi-Fi password').fill('example-only');
  await p.getByLabel('Password for this page').fill('short7x');
  await p.getByRole('button', { name: 'Connect' }).click();
  await p.locator('#setup-status').filter({ hasText: /8 to 63/ }).waitFor();   // (the Hatch's own words: it is the one that checks)
  ok(/8 to 63/.test(await txt('#setup-status')) && (await state()).first_login, 'a page password under 8 characters is refused, nothing saved');
  await p.getByLabel('Password for this page').fill('eightchr');
  await p.getByLabel('Name (optional)').fill('Nursery');
  // What the page hands the clipboard, and what the browser answers (first "not copied", as a phone's sign-in window may).
  await p.evaluate(() => { window.__copies = []; window.__copyWorks = false;
    document.execCommand = (c) => { window.__copies.push(c + ' ' + document.activeElement.value); return window.__copyWorks; }; });
  await p.getByRole('button', { name: 'Connect' }).click();
  await p.getByRole('heading', { name: 'Connecting' }).waitFor();
  ok(/Home/.test(await txt()) && !(await state()).first_login && (await state()).label === 'Nursery',
    'one tap saves the name, the Wi-Fi and the password, and says what happens next');
  const address = 'http://' + (await state()).name.toLowerCase().replace(/[^a-z0-9]+/g, '-') + '.local/';
  ok((await p.evaluate(() => window.__copies)).join() === 'copy ' + address,
    'the tap on Connect hands the address to open afterwards to the clipboard', await p.evaluate(() => window.__copies));
  ok(await p.getByRole('button', { name: 'Copy address' }).isVisible() && (await txt('.addr')) === address
    && await p.evaluate(() => getComputedStyle(document.querySelector('.addr')).userSelect) === 'all',
    'where the browser did not copy it: a button to copy it and the address as text that can be marked');
  await p.evaluate(() => { window.__copyWorks = true; });
  await p.getByRole('button', { name: 'Copy address' }).click();
  await p.getByRole('button', { name: 'Address copied' }).waitFor();
  ok((await p.evaluate(() => window.__copies)).length === 2 && await p.locator('.addr').count() === 0, 'the button copies it and says so');
  await simSet('first_login?on=0');
  await p.reload({ waitUntil: 'networkidle' });
  await tap('[data-a="tab"][data-v="more"]'); await tap('[data-a="set"][data-v="wifi"]');
  await tap('[data-a="password-open"]');
  ok(await p.getByLabel('New browser password').isVisible(), 'the password can be changed from Settings');
});
await section('a Hatch that has a home Wi-Fi, reached over its own network: nothing until its bottom button is pressed', async () => {
  await simSet('own?on=1');
  await p.reload({ waitUntil: 'networkidle' }); await settle(500);
  ok(/Press the bottom button twice/.test(await txt()) && !(await p.locator('#first-setup-form').count()) && !(await p.locator('[data-a="tab"]').count()),
    'over its own network a Hatch that has a home Wi-Fi asks for its button first', (await txt()).replace(/\n/g, ' ').slice(0, 200));
  const closed = await fetch(base + '/api/do', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ op: 'light', on: true }) });
  ok(closed.status === 403 && (await fetch(base + '/api/items')).status === 403, 'and takes no request meanwhile');
  await simSet('window?on=1'); await look();
  ok(!/Press the bottom button/.test(await txt()) && await p.getByRole('heading', { name: 'Set up your Hatch' }).isVisible(), 'once the button is pressed, the page is there');
  await simSet('window?on=0'); await simSet('own?on=0');
});
await section('the page is not loaded again by a browser that has it', async () => {
  const first = await fetch(base + '/');
  const again = await fetch(base + '/', { headers: { 'If-None-Match': first.headers.get('etag') } });
  ok(first.status === 200 && /^"[0-9a-f]{16}"$/.test(first.headers.get('etag') || '') && again.status === 304, 'the page has a tag, and a browser that holds it loads nothing');
});
await section('read again and again: what did not change is not drawn again (a redraw made the page flash dark)', async () => {
  await p.reload({ waitUntil: 'networkidle' }); await sleep(300);
  { // Play opens on what is on: the sound when one plays, else the light when it is lit, else the sounds.
    const st = await state(), want = st.sound.state !== 'idle' ? 'sound' : st.light.on ? 'light' : 'sound';
    ok(await p.locator('.tabs button.on').getAttribute('data-v') === 'play' && await p.locator('.seg button.on').getAttribute('data-v') === want, `opened afresh, the page is on Play, ${want}: what is on`, `${st.sound.state} / light ${st.light.on}`);
    const lit = st.light.on, snd = st.sound.state !== 'idle';
    if (!snd) { await doOp(lit ? { op: 'light', on: false } : { op: 'light', on: true }); await p.reload({ waitUntil: 'networkidle' }); await sleep(300);
      ok(await p.locator('.seg button.on').getAttribute('data-v') === (lit ? 'sound' : 'light'), `and with the light ${lit ? 'off' : 'on'} and no sound, on ${lit ? 'Sound' : 'Light'}`);
      await doOp({ op: 'light', on: lit }); await p.reload({ waitUntil: 'networkidle' }); await sleep(300); }
  }
  await ring(); await sleep(800);
  await doOp({ op: 'stop' }); await doOp({ op: 'light', on: false }); await look();
  await p.evaluate(() => { window.__kids = [...document.querySelectorAll('.scroll > *, .scroll .card, .tabs button, .top h1')]; });
  await look(); await look(); await look();   // (three reads of the Hatch)
  ok(await p.evaluate(() => window.__kids.length > 3 && window.__kids.every((n) => n.isConnected)), 'three reads of the same state: every element is still the same one', String(await p.evaluate(() => window.__kids.filter((n) => !n.isConnected).map((n) => n.className).join(','))));
  ok(await p.evaluate(() => !document.querySelector('.scroll').classList.contains('enter') && document.getAnimations().filter((a) => a.playState === 'running').length === 0), 'and nothing is animating');
  await doOp({ op: 'sound', uri: 'hatch-library:///Rest_Sounds/wav/003_pinknoise16.wav', vol: 20 }); await look();
  await p.evaluate(() => { window.__kids = [...document.querySelectorAll('.scroll > *, .scroll .card, .tabs button, .top .lamp')]; window.__muts = []; new MutationObserver((m) => window.__muts.push(...m)).observe(document.getElementById('app'), { subtree: true, childList: true, attributes: true, characterData: true }); });
  await doOp({ op: 'vol', v: 44 }); await look();
  const changed = await p.evaluate(() => window.__muts.map((m) => (m.target.nodeType === 3 ? m.target.parentElement : m.target)));
  ok(/44%/.test(await txt('.now')) && await p.evaluate(() => window.__kids.every((n) => n.isConnected) && window.__muts.length > 0 && window.__muts.every((m) => {
      // (The text in the top row, and the sound's own row where a screen has it: its slider and the figure beside it. No element is made or taken away.)
      const el = m.target.nodeType === 3 ? m.target.parentElement : m.target;
      return m.type === 'characterData' ? !!el.closest('.top .st, .row .val') : m.type === 'attributes' && el.matches('.row input[data-k="vol"]'); })),
    'a new volume changes only its own text and its own slider', String(await p.evaluate(() => window.__muts.map((m) => m.type + ':' + (m.target.nodeType === 3 ? m.target.parentElement.tagName : m.target.tagName)).join(','))));
});
await section('a sound on repeat: no 22-second bar going round; "on repeat" on its own line and the turn-off time; the box keeps its height', async () => {
  await p.route('**/api/state', async (r) => { const res = await r.fetch(); const j = await res.json(); if (j.sound && j.sound.state !== 'idle') Object.assign(j.sound, { dur: 21.9, pos: 5, loop: true }); j.off_in = 1800; await r.fulfill({ response: res, json: j }); });
  await sleep(3000);
  ok(!(await p.locator('.prog').count()) && /· on repeat/.test(await txt('.now')) && /Turns off at/.test(await txt('.timer:has([data-a="timer"])')), 'a noise on repeat: "on repeat" and the turn-off time, no bar', (await txt('.now')).replace(/\n/g, ' '));
  await doOp({ op: 'sound', uri: 'hatch-library:///RestMini_Sounds/Lullaby_One_20200115.mp3' }); await look();
  ok(await p.locator('.prog').count() === 1, 'music on repeat keeps its position in the track');
  await p.unroute('**/api/state'); await doOp({ op: 'stop' }); await doOp({ op: 'timer', minutes: 0 }).catch(() => {});
});
await section('Settings, Sound: spoken messages can be switched off and on; a Hatch without them shows no switch', async () => {
  await tap('[data-a="tab"][data-v="more"]'); await tap('[data-a="set"][data-v="sound"]');
  const sw = p.locator('[data-a="spoken"]');
  ok(await sw.count() === 1 && (await state()).spoken === true && /Spoken messages\s*On/.test(await txt()), 'the switch is there and on');
  await tap('[data-a="spoken"]');
  ok((await state()).spoken === false && /Spoken messages\s*Off/.test(await txt()), 'one tap: off on the Hatch and on the page');
  await tap('[data-a="spoken"]');
  ok((await state()).spoken === true, 'and on again');
  await p.route('**/api/state', async (r) => { const res = await r.fetch(); const j = await res.json(); delete j.spoken; await r.fulfill({ response: res, json: j }); });
  await look();
  ok(!(await p.locator('[data-a="spoken"]').count()) && /Wake-up alarms/.test(await txt()), 'a Hatch that has no spoken lines: no switch');
  await p.unroute('**/api/state'); await look(); await ring();
});
await section('Settings, Buttons: locked by its rule and unlocked past it; Program buttons has two switches a button', async () => {
  await tap('[data-a="tab"][data-v="more"]'); await tap('[data-a="set"][data-v="lock"]');
  const s0 = await state(), now = s0.time.h * 60 + s0.time.m, c = s0.local_controls, rule = (start, end) => doOp({ op: 'local_controls', clock_24h: c.clock_24h, clock: c.clock, child_lock: { mode: 1, days: 127, start: (now + start) % 1440, end: (now + end) % 1440 } });
  ok(/Lock automatically\s*Never/.test(await txt()) && !(await p.locator('.why').count()), 'no rule: "Never", and no line under the state');
  await rule(120, 600); await look();
  ok(/Automatic · locks at /.test(await txt('.why')) && /Every day · /.test(await txt()) && (await state()).lock === false, 'a window ahead: when it locks next');
  await rule(1380, 480); await look();
  let s = await state();
  ok(s.lock === true && s.lock_by === 2 && s.local_controls.manual_lock === false && /Automatic · until /.test(await txt('.why.on')) && await p.locator('[data-a="b-lock"][data-v="1"].on').count() === 1, 'the window holds: Locked, automatic, until its end');
  await tap('[data-a="set"][data-v="program"]');
  ok((await txt('.top h1')).trim() === 'Program buttons' && (await p.locator('.bt small.on').allInnerTexts()).join('|') === 'Child Lock on|Child Lock on|Child Lock on' && /Night light\s*Light on · off/.test(await txt()), 'Program buttons while locked: the three rows the lock holds say so, the night light does not');
  await tap('.top [data-a="set"]'); ok((await txt('.top h1')).trim() === 'Buttons', 'its arrow goes back to Buttons');
  await tap('[data-a="b-lock"][data-v="0"]');
  s = await state();
  ok(s.lock === false && s.lock_by === 0 && s.local_controls.manual_lock === false && /Automatic · locks at /.test(await txt('.why')) && await p.locator('[data-a="b-lock"][data-v="0"].on').count() === 1, 'a tap on Unlocked lifts the rule\'s lock until the next window');
  await doOp({ op: 'local_controls', clock_24h: c.clock_24h, clock: c.clock, child_lock: c.child_lock }); await look();
  await tap('[data-a="set"][data-v="program"]');
  const rows = p.locator('[data-a="b-btn"]');
  ok(await rows.count() === 8 && /Hatch\s*action\s*Send to Home\s*Assistant\s*Touch ring\s*Tap for next favorite/.test(await txt()) && /Volume\s*Up · down\s*Brightness\s*Up · down\s*Night light/.test(await txt()), 'four rows, two switches each, under their headings');
  ok(await p.locator('[data-a="b-btn"].on').count() === 8 && Object.values((await state()).buttons).every((x) => x.act && x.tell), 'all on to begin with');
  await tap('[data-a="b-btn"][data-v="touch"][data-f="act"]');
  let b = (await state()).buttons;
  ok(b.touch.act === false && b.touch.tell === true && b.volume_up.act === true && await p.locator('[data-a="b-btn"].on').count() === 7, 'Hatch action off for the top ring: that switch alone, on the Hatch and on the page');
  await tap('[data-a="b-btn"][data-v="volume"][data-f="tell"]');
  b = (await state()).buttons;
  ok(b.volume_up.tell === false && b.volume_down.tell === false && b.volume_up.act === true && b.brightness_up.tell === true, 'Volume is both of its buttons');
  await tap('[data-a="b-btn"][data-v="volume"][data-f="tell"]'); await tap('[data-a="b-btn"][data-v="touch"][data-f="act"]');
  ok(Object.values((await state()).buttons).every((x) => x.act && x.tell), 'and back');
  ok(!/Night light button/.test(await txt()) && !(await p.locator('[data-a="night"]').count()), 'the night light button\'s light is not set here any more');
  await tap('.top [data-a="set"]');
  ok(await p.locator('[data-a="set"][data-v="program"]').count() === 1 && await p.locator('[data-a="set"][data-v="night"]').count() === 1, 'Buttons has a row for each: Program buttons, Night light button');
  await p.route('**/api/state', async (r) => { const res = await r.fetch(); const j = await res.json(); delete j.buttons; await r.fulfill({ response: res, json: j }); });
  await look();
  ok(!(await p.locator('[data-a="set"][data-v="program"]').count()) && await p.locator('[data-a="set"][data-v="night"]').count() === 1 && /Night light button still works/.test(await txt()), 'a Hatch without the choice a button: no Program buttons row, the night light button\'s stays');
  await p.unroute('**/api/state'); await look(); await ring();
});
await section('Settings, Buttons, Night light button: its color and brightness, changed on the screen and kept by Save, or taken from the light as it is', async () => {
  const s0 = await state(), night0 = s0.night, light0 = s0.light;
  await tap('[data-a="tab"][data-v="more"]'); await tap('[data-a="set"][data-v="lock"]');
  ok(new RegExp(`Night light button\\s*${night0.b}%`).test(await txt()) && await p.locator('[data-a="set"][data-v="night"] .nd').count() === 1, 'its row on Buttons shows the color and the brightness it has', JSON.stringify(night0));
  await tap('[data-a="set"][data-v="night"]');
  ok((await txt('.top h1')).trim() === 'Night light button' && await p.locator('.swatches .sw').count() >= 6 && await p.locator('input.hue').count() === 1 && await p.locator('[data-k="b-level"]').count() === 1 && await p.locator('[data-a="b-night-save"]').isDisabled() && /Saved\s*Use the light as it is now/.test(await txt()), 'the screen: named colors, any color, brightness, "Saved" (nothing to save yet), "Use the light as it is now"');
  const red = await p.locator('.swatches .sw[title="Red"]').getAttribute('data-v');
  await tap('.swatches .sw[title="Red"]'); await setRange('[data-k="b-level"]', 17);
  ok(JSON.stringify((await state()).night) === JSON.stringify(night0) && !(await p.locator('[data-a="b-night-save"]').isDisabled()) && await p.locator('.swatches .sw[title="Red"].sel').count() === 1 && !(await log()).some((l) => /night_set/.test(l)), 'a color and a brightness chosen: on the screen only, with Save to press');
  await doOp({ op: 'light', on: false }); await look();
  await tap('[data-a="b-night-save"]'); await settle(1500);
  let s = await state();
  ok(s.night.rgbw.join(',') === red && s.night.b === 17 && s.light.on === false && await p.locator('[data-a="b-night-save"]').isDisabled() && (await log()).some((l) => /night_set/.test(l)), 'Save keeps both on the Hatch and does not light it', JSON.stringify(s.night));
  await tap('[data-a="b-night-cap"]');
  ok(/Turn the light on first/.test(await txt('.toast')) && (await state()).night.b === 17, '"Use the light as it is now" with the light off: says to turn it on first, nothing changed', await txt('.toast'));
  await doOp({ op: 'light', on: true, rgbw: [0, 0, 255, 0], b: 9 }); await look();
  await tap('[data-a="b-night-cap"]'); await settle(1500); await look();
  s = await state();
  ok(s.night.rgbw.join(',') === '0,0,255,0' && s.night.b === 9 && await p.locator('.swatches .sw[title="Blue"].sel').count() === 1, 'with the light on: the button turns on that light from now on, and the screen shows it', JSON.stringify(s.night));
  await tap('.swatches .sw[title="Red"]'); await tap('.top [data-a="set"]'); await tap('[data-a="set"][data-v="night"]');
  ok(await p.locator('.swatches .sw[title="Blue"].sel').count() === 1 && await p.locator('[data-a="b-night-save"]').isDisabled(), 'a color chosen and left without Save is forgotten');
  await tap('.swatches .sw[title="Red"]'); await simSet('fail?on=1'); await tap('[data-a="b-night-save"]'); await settle(1500);
  ok(/could not save/.test(await txt('.toast')) && (await state()).night.rgbw.join(',') === '0,0,255,0' && !(await p.locator('[data-a="b-night-save"]').isDisabled()), 'a Save the Hatch could not keep: said so, and Save is still there to press', await txt('.toast'));
  await simSet('fail?on=0');
  await doOp({ op: 'night', rgbw: night0.rgbw, b: night0.b }); await doOp({ op: 'light', on: light0.on, rgbw: light0.rgbw, b: light0.b }); await look();
  ok(JSON.stringify((await state()).night) === JSON.stringify(night0), 'put back');
  await ring();
});
await section('the battery in the top row: a bolt whenever the Hatch has power, full or not; none on battery', async () => {
  let power = { battery: 100, ext: false, wireless: true, charging: false };
  await p.route('**/api/state', async (r) => { const res = await r.fetch(); const j = await res.json(); j.power = power; await r.fulfill({ response: res, json: j }); });
  await look();
  ok(await p.locator('.top .bat .bz').count() === 1 && (await p.locator('.top .bat text').textContent()) === '100', 'full on its base, the charger at rest: the bolt is there');
  power = { battery: 58, ext: true, wireless: false, charging: true }; await look();
  ok(await p.locator('.top .bat .bz').count() === 1, 'charging from a cable: the bolt');
  power = { battery: 58, ext: false, wireless: false, charging: false }; await p.evaluate(() => { S.powerAt = 0; }); await look();
  ok(!(await p.locator('.top .bat .bz').count()) && (await p.locator('.top .bat text').textContent()) === '58', 'on battery: no bolt');
  await p.unroute('**/api/state'); await look();
});
await section('music from another app: the track it names, in the top row and in full under it; "Playing from another app" when it names none', async () => {
  await simSet('music?title=' + encodeURIComponent('Clair de <b>lune</b>, L. 32 (from the Suite bergamasque, third movement)') + '&artist=' + encodeURIComponent('Claude Debussy')); await look();
  ok((await txt('.now')).includes('Clair de <b>lune</b>'), 'the title stands in the top row', (await txt('.now')).replace(/\n/g, ' '));
  ok((await txt('.nowp.track b')) === 'Clair de <b>lune</b>, L. 32 (from the Suite bergamasque, third movement)' && (await txt('.nowp.track small')) === 'Claude Debussy', 'the title in full and the artist stand in a row of their own', (await txt('.nowp.track')).replace(/\n/g, ' | '));
  ok(!(await p.locator('.now b, .nowp.track b b').count()), 'markup in a title is shown as text');
  ok(!(await overflow()), 'a long title does not widen the page');
  await simSet('music?title=' + encodeURIComponent('Weightless')); await look();
  ok(/Weightless \d+%/.test(await txt('.now')) && !(await p.locator('.nowp.track small').count()), 'a title alone, with the volume after it', (await txt('.now')).replace(/\n/g, ' '));
  await simSet('music'); await look();
  ok((await txt('.now')).includes('Playing from another app') && !(await p.locator('.nowp.track').count()), 'no track named: "Playing from another app", and no row');
  await simSet('music?on=0'); await look();
  ok(!/Weightless|another app/.test(await txt('.now')) && !(await p.locator('.nowp.track').count()), 'nothing of it once the music stops');
});
await section('pictures and titles from the card\'s catalogue: none offline, shown when it is reached', async () => {
  await tap('[data-a="tab"][data-v="play"]'); await tap('[data-a="lib"][data-v="sound"]'); await sleep(1500);
  ok(cdnAsked.some((u) => u.endsWith('/catalog.json')) && !(await p.locator('img.pic').count()), 'without internet: the catalogue was asked for, the page works, and no picture is shown');
  const rowH = await p.locator('.stile').first().evaluate((e) => e.getBoundingClientRect().height);
  const D0 = await p.evaluate(() => D);
  const stub = { catalog: Object.assign({}, D0.catalog, { 'Sleep_Track_03_20200101.mp3': ['Third Sleep Track', 600, 1, ''] }), no_art: ['Sleep_Track_04_20200101.mp3'] };
  const jpg = Buffer.from('iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==', 'base64');   // (a picture of one dot)
  cdn = (r) => (r.request().url().endsWith('/catalog.json') ? r.fulfill({ json: stub, headers: { 'access-control-allow-origin': '*' } }) : r.fulfill({ body: jpg, contentType: 'image/png', headers: { 'access-control-allow-origin': '*' } }));
  await p.reload({ waitUntil: 'networkidle' }); await tap('[data-a="tab"][data-v="play"]'); await tap('[data-a="lib"][data-v="sound"]'); await sleep(1500);
  ok(await p.locator('.stile img.pic').count() >= 10 && Math.abs(await p.locator('.stile').first().evaluate((e) => e.getBoundingClientRect().height) - rowH) < 0.5,
    'with the catalogue reached: the tiles show their pictures, at the size they had', `${await p.locator('.stile img.pic').count()} pictures`);
  ok(cdnAsked.some((u) => /\/art\/003_pinknoise16\.wav\.jpg$/.test(u)), 'a picture is the file\'s own, under art/');
  await tap('.chip:has-text("Sleep")'); await settle(500);
  ok(/Third Sleep Track/.test(await txt('#list')) && await p.locator('.prow:has-text("Third Sleep Track") img.pic').count() === 1, 'the catalogue gives a title and a picture to a file the page had no name for');
  ok(await p.locator('.prow:has-text("Sleep Track 04") img.pic').count() === 0 && await p.locator('.prow:has-text("Sleep Track 04") .pth svg').count() === 1, 'a file without a picture keeps its icon');
  ok(!(await overflow()), 'nothing runs off the side');
  cdn = null; await p.evaluate(() => localStorage.removeItem('hatch-cat'));
  ok(errs.length === 0, 'no page errors', errs.join(' | ').slice(0, 300));
});
await section('favorites and schedules made in the Hatch app: read from the card, one of each brought over', async () => {
  // The file the original firmware kept, as the Hatch hands it over: one routine on its ring, one schedule for it.
  const file = make({ ring: [0x51], schedules: [{ days: 0b0111110, routine: 0x51, start: '2024-09-02 06:15:00', interrupt: 1 }], routines: [
    { id: 0x51, steps: [{ colorId: 234, brightness: 16383, colorSeconds: 1800, colorUntil: 1, series: [[0, 65535, 0, 0, 1800]], soundId: 9, volume: 13107,
      url: 'https://assets.example.net/a/003_pinknoise16.wav', soundSeconds: 1800, soundUntil: 1 }] }] });
  await ctx.route('**/api/stock', (r) => r.fulfill({ status: 200, contentType: 'application/octet-stream', body: Buffer.from(file) }));
  await p.reload({ waitUntil: 'networkidle' });
  await tap('[data-a="tab"][data-v="more"]'); await tap('[data-a="set"][data-v="sound"]');
  ok(/Hatch app favorites\s*Not read yet/.test(await txt()), 'Settings > Sound offers them, not read yet');
  await tap('[data-a="stock-read"]');
  await p.locator('[data-a="stock-sched"]').waitFor();
  ok(/1 found, 1 schedule/.test(await txt()) && /6:15 AM · Mon to Fri · 30 min/.test(await txt()), 'read: one favorite and one schedule, the schedule with its time, days and length', (await txt()).split('Hatch app favorites')[1].replace(/\n+/g, ' | ').slice(0, 200));
  const had = await items();
  await tap('[data-a="stock-add"][data-v="0"]'); await settle(600);
  it = await items();
  const ringNow = it.ring.filter((x) => x.used), ringHad = had.ring.filter((x) => x.used);
  ok(ringNow.length === ringHad.length + 1 && /pinknoise/.test(ringNow.at(-1).uri) && ringNow.at(-1).vol === 20, 'Add puts the favorite on the touch ring with its sound and volume', JSON.stringify(ringNow.at(-1)).slice(0, 160));
  await tap('[data-a="stock-sched"][data-v="0"]'); await settle(600);
  it = await items();
  const made = it.scheds.find((x) => x.h === 6 && x.m === 15);
  ok(it.scheds.length === had.scheds.length + 1 && made && made.days === 62 && made.minutes === 30 && made.enabled, 'Add schedule makes the schedule: 6:15 on weekdays for 30 minutes, switched on', JSON.stringify(made || it.scheds).slice(0, 200));
  ok(await p.locator('[data-a="stock-sched"][data-v="0"]').isDisabled() && /Added/.test(await p.locator('[data-a="stock-sched"][data-v="0"]').innerText()), 'and its button says Added');
  await ctx.unroute('**/api/stock');
  ok(errs.length === 0, 'no page errors', errs.join(' | ').slice(0, 300));
});
console.log('== sections');
for (const [name, failed, ms] of sections) console.log(`  ${failed ? 'FAILED' : 'ok    '} ${(ms / 1000).toFixed(1).padStart(5)} s  ${name}${failed ? `  (${failed})` : ''}`);
console.log(bad ? `${bad} FAILED` : 'ALL OK');
await ctx.close(); await b.close(); sim.kill(); process.exit(bad ? 1 : 0);
