// The page's reader of the original firmware's favourites file (esphome/components/hatch_web/page/stock.js) by
// itself: it has nothing of the page in it, so node runs it as it is written.   node tests/page/stock_test.mjs
// The file here is made from the layout the reader documents; nothing of a real Hatch's card is in the repository.
// With a real file's path as its argument it also reads that one to its end and prints what it holds.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
const part = fs.readFileSync(ROOT + '/esphome/components/hatch_web/page/stock.js', 'utf8');
const { STOCK, stockRead, stockInRingOrder, stockFile, stockStep, stockItem } =
  new Function(part + '\nreturn { STOCK, stockRead, stockInRingOrder, stockFile, stockStep, stockItem };')();

// ---- a file as the original firmware writes it ----
const u16 = (b, at, v) => { b[at] = v & 255; b[at + 1] = (v >> 8) & 255; };
const u32 = (b, at, v) => { u16(b, at, v & 0xffff); u16(b, at + 2, (v >>> 16) & 0xffff); };
const ascii = (b, at, s) => { for (let i = 0; i < s.length; i++) b[at + i] = s.charCodeAt(i); };
function make({ version = '7.1.650', routines, triggers = 0, ring, tail = 8 }) {
  const steps = routines.reduce((n, r) => n + r.steps.length, 0), vlen = version.length + 1;
  const size = 4 + vlen + 4 + routines.length * STOCK.ROUTINE + steps * STOCK.STEP + 4 + triggers * STOCK.TRIGGER + 4 + ring.length * 16 + 8 + tail;
  const b = new Uint8Array(size);
  let at = 0;
  u32(b, at, vlen); ascii(b, at + 4, version); at += 4 + vlen;
  u32(b, at, routines.length); at += 4;
  for (const r of routines) {
    u32(b, at, r.id); u16(b, at + 0x0c, r.count ?? r.steps.length); at += STOCK.ROUTINE;
    for (const s of r.steps) {
      u16(b, at + 0x06, s.tap ?? 0x0080);
      u32(b, at + 0x2c, s.colorId ?? 234); u16(b, at + 0x30, (s.series || []).length); u16(b, at + 0x3a, s.brightness ?? 0);
      u32(b, at + 0x3c, s.colorSeconds ?? 0); u32(b, at + 0x44, s.colorUntil ?? 0);
      (s.series || []).forEach(([r1, g, bl, w, sec], k) => { const c = at + 0x48 + 12 * k; u16(b, c, r1); u16(b, c + 2, g); u16(b, c + 4, bl); u16(b, c + 6, w); u32(b, c + 8, sec || 0); });
      u32(b, at + 0x240, s.soundId ?? 0); u32(b, at + 0x248, s.soundId ?? 0); u16(b, at + 0x250, s.volume ?? 0);
      ascii(b, at + 0x253, s.url || ''); u32(b, at + 0x354, s.soundSeconds ?? 0); u32(b, at + 0x464, s.soundUntil ?? 0);
      at += STOCK.STEP;
    }
  }
  u32(b, at, triggers); at += 4;
  for (let i = 0; i < triggers * STOCK.TRIGGER; i++) b[at + i] = 0x5a;   // a schedule's bytes are skipped whatever they are
  at += triggers * STOCK.TRIGGER;
  u32(b, at, ring.length); at += 4;
  for (const id of ring) { u32(b, at, id); u32(b, at + 8, 0x3fa7a208); at += 16; }   // (an address the firmware saved beside each: of no use)
  return b;
}
const CDN = 'https://assets.example.net/abc/def/';
const file = make({ triggers: 2, ring: [0x12ef1497, 0x12ef1496], routines: [
  { id: 0x12ef1496, steps: [
    { tap: 0x0200, colorId: 233, brightness: 65535, colorSeconds: 1800, colorUntil: 1, series: [[0, 0, 0, 65535, 1800]],
      soundId: 10195, volume: 9830, url: CDN + 'Campfire_Lake_2_20210412.wav', soundSeconds: 1800, soundUntil: 1 },
    { tap: 0x0080, colorId: 234, brightness: 16383, series: [[65535, 0, 0, 0, 0]], soundId: 10192, volume: 29490, url: CDN + '011_brahms16.wav?x=1' }] },
  { id: 0x12ef1497, steps: [{ colorId: 234, brightness: 16383, series: [[65535, 0, 0, 0, 0]], soundId: 10200, volume: 29490, url: CDN + 'Brown_Noise_2_20210412.wav' }] }] });

// ---- reading it ----
const read = stockRead(file);
assert.equal(read.version, '7.1.650');
assert.deepEqual(read.routines.map((r) => [r.id, r.steps.length]), [['12ef1496', 2], ['12ef1497', 1]]);
assert.deepEqual(read.ring, ['12ef1497', '12ef1496'], 'the top ring\'s order comes after the schedules, which are skipped');
const first = read.routines[0].steps[0];
assert.deepEqual(first.color, { id: 233, brightness: 65535, seconds: 1800, until: 1, series: [{ r: 0, g: 0, b: 0, w: 65535, seconds: 1800 }] });
assert.deepEqual(first.sound, { id: '27d3', volume: 9830, url: CDN + 'Campfire_Lake_2_20210412.wav', seconds: 1800, until: 1 });
assert.equal(first.tap, 0x0200);
assert.deepEqual(stockInRingOrder(read).map((r) => r.id), ['12ef1497', '12ef1496'], 'in the order of the ring, not of the file');
assert.deepEqual(stockInRingOrder({ routines: read.routines, ring: ['12ef1497', 'gone'] }).map((r) => r.id), ['12ef1497', '12ef1496'], 'one that is not on the ring comes after; an id with no routine is passed over');
// a view into a larger buffer reads the same (the page's bytes may be such a view)
const padded = new Uint8Array(file.length + 7); padded.set(file, 7);
assert.deepEqual(stockRead(padded.subarray(7)).ring, read.ring);

// ---- what is not such a file ----
assert.throws(() => stockRead(new Uint8Array([8])), /cut short/, 'the one byte that 2026.12.42 to .48 handed over');
assert.throws(() => stockRead(new TextEncoder().encode('{"favorites":[2,5]}')), /not the original firmware's favourites file/);
assert.throws(() => stockRead(file.subarray(0, 4000)), /cut short/, 'a file that ends inside a step');
assert.throws(() => stockRead(file.subarray(0, file.length - 30)), /cut short/, 'a file that ends inside the ring\'s order');
{ const bad = file.slice(); u16(bad, 4 + 8 + 4 + 0x0c, 11); assert.throws(() => stockRead(bad), /not readable/, 'more steps than the firmware writes'); }

// ---- a step of theirs as a step of ours ----
const card = { 'campfire_lake_2_20210412.wav': 'hatch-library:///Sleep_Sounds/Campfire_Lake_2_20210412.wav', '011_brahms16.wav': 'hatch-library:///Rest_Sounds/wav/011_brahms16.wav' };
const find = (f) => card[f.toLowerCase()] || '';
assert.equal(stockFile(CDN + '011_brahms16.wav?x=1#y'), '011_brahms16.wav');
assert.equal(stockFile(CDN + 'A%20Story.mp3'), 'A Story.mp3');
assert.equal(stockFile(''), '');
const one = stockStep(first, find);
assert.deepEqual(one, { missing: '', step: { on: true, rgbw: [0, 0, 0, 255], b: 100, rainbow: false, effect: 'none', uri: card['campfire_lake_2_20210412.wav'], vol: 15, clock: 0, loop: true,
  timing: { end: 1, seconds: 1800, tap: 1, fade_seconds: 1 } } }, 'white at full, the sound at 15 %, half an hour, a tap goes to the next step');
const two = stockStep(read.routines[0].steps[1], find);
assert.deepEqual([two.step.rgbw, two.step.b, two.step.vol, two.step.timing], [[255, 0, 0, 0], 25, 45, { end: 0, seconds: 0, tap: 0, fade_seconds: 1 }], 'red at a quarter, until it is turned off');
const lost = stockStep(read.routines[1].steps[0], find);
assert.deepEqual([lost.missing, lost.step.uri, lost.step.on], ['Brown_Noise_2_20210412.wav', '', true], 'a sound the card does not have: the light alone, and the file\'s name said');
const step = (over) => ({ tap: 0x0080, color: { id: 234, brightness: 0, seconds: 0, until: 0, series: [], ...(over.color || {}) }, sound: { id: '0', volume: 0, url: '', seconds: 0, until: 0, ...(over.sound || {}) } });
assert.deepEqual(stockStep(step({ color: { id: STOCK.RAINBOW, brightness: 32768 } }), find).step, { on: true, rgbw: [0, 0, 0, 255], b: 50, rainbow: true, effect: 'rainbow', uri: '', vol: 0, clock: 0, loop: true,
  timing: { end: 0, seconds: 0, tap: 0, fade_seconds: 1 } }, 'the built-in rainbow');
assert.equal(stockStep(step({ color: { brightness: 65535, series: [{ r: 0, g: 0, b: 0, w: 0, seconds: 0 }] } }), find).step.on, false, 'a colour of nothing is no light');
assert.equal(stockStep(step({ color: { brightness: 0, series: [{ r: 65535, g: 0, b: 0, w: 0, seconds: 0 }] } }), find).step.on, false, 'no brightness is no light');
const untilEnd = stockStep(step({ sound: { id: '27d0', volume: 65535, url: CDN + '011_brahms16.wav', until: 2 } }), find).step;
assert.deepEqual([untilEnd.timing.end, untilEnd.loop, untilEnd.vol], [2, false, 100], 'until the track ends: once through, not on repeat');
assert.equal(stockStep(step({ sound: { id: '27d0', url: CDN + 'nowhere.wav', until: 2 }, color: { brightness: 65535, series: [{ r: 65535, g: 0, b: 0, w: 0, seconds: 0 }] } }), find).step.timing.end, 0,
  'until the end of a track the card does not have: until turned off');
assert.equal(stockStep(step({ color: { brightness: 65535, until: 1, seconds: 200000, series: [{ r: 65535, g: 0, b: 0, w: 0, seconds: 0 }] } }), find).step.timing.seconds, 86400, 'no longer than a day');

// ---- a routine as an item of the touch ring ----
const item = stockItem(read.routines[0], find, (s) => (s.uri ? 'Campfire' : 'Light'));
assert.equal(item.name, 'Campfire');
assert.deepEqual([item.step.timing.tap, item.plan.extra.length, item.plan.extra[0].timing.tap, item.missing, item.more], [1, 1, 0, [], 0]);
assert.deepEqual(item.plan.timing, item.step.timing);
assert.deepEqual([item.plan.child_lock, item.plan.wake_alarm, item.plan.wait_if_playing, item.plan.snooze_minutes], [false, false, false, 0]);
assert.equal(stockItem({ id: '1', steps: [step({})] }, find, () => 'x'), null, 'a routine of neither light nor sound is none');
const red = { color: { brightness: 65535, series: [{ r: 65535, g: 0, b: 0, w: 0, seconds: 0 }] } };
const long = stockItem({ id: '2', steps: [1, 2, 3, 4, 5].map(() => ({ ...step(red), tap: 0x0200 })) }, find, () => 'Long');
assert.deepEqual([long.plan.extra.length, long.more, long.step.timing.tap, long.plan.extra[1].timing.tap], [2, 2, 1, 0], 'three steps at most here: the rest are counted, and the last kept one ends the item');
const gap = stockItem({ id: '3', steps: [step({}), step(red)] }, find, () => 'Gap');
assert.deepEqual([gap.plan.extra.length, gap.step.on], [0, true], 'a step of nothing is left out');

// ---- a real file, when one is named ----
if (process.argv[2]) {
  const real = new Uint8Array(fs.readFileSync(process.argv[2])), got = stockRead(real);
  console.log(`real file: ${real.length} bytes, version ${got.version}, ${got.routines.length} routines (${got.routines.map((r) => r.steps.length).join(' + ')} steps), ring ${got.ring.join(', ')}`);
  for (const r of stockInRingOrder(got)) for (const s of r.steps) {
    const m = stockStep(s, () => '');
    console.log(`  ${r.id}: light ${m.step.on ? `${m.step.rgbw} ${m.step.b}%` : 'off'} | sound ${stockFile(s.sound.url) || 'none'} ${m.step.vol}% | end ${m.step.timing.end} ${m.step.timing.seconds} s | tap ${m.step.timing.tap}`);
  }
}
console.log('stock ok');
