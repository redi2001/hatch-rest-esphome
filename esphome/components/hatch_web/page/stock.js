/* ---------- the favourites the original firmware kept on the card (nothing of the page in it) ---------- */
// The original firmware keeps its routines and the order of the top ring in one file on the card, RDL_data.ini: a
// version string and then its records as it holds them in memory, numbers low byte first. The Hatch hands the file
// over as it is (GET /api/stock); this reads it. The layout is from the owner's analysis of stock 7.1.650
// (rest-stock-routine-store.md, 2026-12-10), checked against a file of 9,046 bytes that it reads to its end:
//
//   u32 n, n bytes     the version, NUL-terminated ("7.1.650")
//   u32                routines
//   each routine       23 bytes: u64 id at 0, u16 steps at 0x0c (10 at most); then its steps, 0xba0 bytes each
//   each step          0x06 u16 what a tap does (0x0200 next step, 0x0080 next favourite)
//                      0x2c u32 colour id (9997: the built-in rainbow), 0x30 u16 colours in the series (20 at most),
//                      0x3a u16 brightness, 0x3c u32 seconds, 0x44 u32 until (0 for good, 1 timed, 2 the track's end),
//                      0x48 + 12 k: r g b w as u16 and u32 seconds
//                      0x240 u64 sound id, 0x250 u16 volume, 0x253 the sound's address (257 bytes, NUL-terminated),
//                      0x354 u32 seconds, 0x464 u32 until
//   u32 t, 88 t bytes  schedules (not read here)
//   u32 c, 16 c bytes  the top ring's order: u64 routine id, 8 bytes of no use
const STOCK = { ROUTINE: 23, STEP: 0xba0, STEPS_MAX: 10, SERIES_MAX: 20, TRIGGER: 88, RAINBOW: 9997, NEXT_STEP: 0x0200, FULL: 65535 };
// The file's bytes (a Uint8Array) as { version, routines: [{ id, steps }], ring: [id] }. Throws with a plain reason
// for a file that is not one, is cut short, or says more than the firmware ever writes.
function stockRead(bytes) {
  const v = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength), size = bytes.byteLength;
  const need = (at, n) => { if (at < 0 || at + n > size) throw new Error("The saved favourites are cut short"); };
  const u16 = (at) => (need(at, 2), v.getUint16(at, true)), u32 = (at) => (need(at, 4), v.getUint32(at, true));
  // Ids are 64 bits; those the app gives fit a JavaScript number, and one is written as text so that none is rounded.
  const id = (at) => { need(at, 8); const hi = v.getUint32(at + 4, true), lo = v.getUint32(at, true); return hi ? `${hi.toString(16)}${lo.toString(16).padStart(8, "0")}` : lo.toString(16); };
  const text = (at, max) => { need(at, max); let s = ""; for (let i = 0; i < max && bytes[at + i]; i++) s += String.fromCharCode(bytes[at + i]); return s; };
  const n = u32(0);
  if (n < 2 || n > 32) throw new Error("This is not the original firmware's favourites file");
  const version = text(4, n);
  if (!/^\d+\.\d+\.\d+/.test(version)) throw new Error("This is not the original firmware's favourites file");
  let at = 4 + n;
  const count = u32(at); at += 4;
  if (count > 64) throw new Error("The saved favourites are not readable");
  const routines = [];
  for (let r = 0; r < count; r++) {
    const steps = u16(at + 0x0c), routine = { id: id(at), steps: [] };
    if (steps > STOCK.STEPS_MAX) throw new Error("The saved favourites are not readable");
    at += STOCK.ROUTINE;
    for (let s = 0; s < steps; s++, at += STOCK.STEP) {
      need(at, STOCK.STEP);
      const colours = Math.min(u16(at + 0x30), STOCK.SERIES_MAX), series = [];
      for (let k = 0; k < colours; k++) { const c = at + 0x48 + 12 * k; series.push({ r: u16(c), g: u16(c + 2), b: u16(c + 4), w: u16(c + 6), seconds: u32(c + 8) }); }
      routine.steps.push({ tap: u16(at + 0x06),
        color: { id: u32(at + 0x2c), brightness: u16(at + 0x3a), seconds: u32(at + 0x3c), until: u32(at + 0x44), series },
        sound: { id: id(at + 0x240), volume: u16(at + 0x250), url: text(at + 0x253, 257), seconds: u32(at + 0x354), until: u32(at + 0x464) } });
    }
    routines.push(routine);
  }
  const triggers = u32(at); at += 4 + STOCK.TRIGGER * triggers;
  const ringed = u32(at); at += 4;
  if (ringed > 64) throw new Error("The saved favourites are not readable");
  const ring = [];
  for (let i = 0; i < ringed; i++, at += 16) ring.push(id(at));
  return { version, routines, ring };
}
// The routines in the order of the top ring (those on the ring first, as they stand there; then any others).
function stockInRingOrder(read) {
  const by = new Map(read.routines.map((r) => [r.id, r])), out = [];
  for (const i of read.ring) if (by.has(i)) { out.push(by.get(i)); by.delete(i); }
  return out.concat([...by.values()]);
}
// The file a sound's address names: the last part of its path, without what follows a "?".
const stockFile = (url) => decodeURIComponent(String(url || "").split(/[?#]/)[0].split("/").pop() || "");
// One of the original's steps as a step of this firmware's touch ring. `find(file)` gives the card's address for a
// sound file's name, or "" where the card has none by that name. Gives { step, missing } (missing: a sound's file
// name that the card does not have; the step is then its light alone).
function stockStep(s, find) {
  const pct = (x) => Math.max(0, Math.min(100, Math.round((x * 100) / STOCK.FULL))), byte = (x) => Math.round((x * 255) / STOCK.FULL);
  const c = s.color.series[0], rainbow = s.color.id === STOCK.RAINBOW, lit = s.color.brightness > 0 && (rainbow || (!!c && c.r + c.g + c.b + c.w > 0));
  const file = stockFile(s.sound.url), wanted = s.sound.id !== "0" && !!file, uri = wanted ? find(file) || "" : "";
  // How it ends: with its sound where that is set and there is a sound; else after its time; else when turned off.
  const timed = [s.color, s.sound].filter((x) => x.until === 1 && x.seconds > 0).map((x) => x.seconds);
  const end = uri && s.sound.until === 2 ? 2 : timed.length ? 1 : 0;
  return { step: { on: lit, rgbw: lit && !rainbow ? [byte(c.r), byte(c.g), byte(c.b), byte(c.w)] : [0, 0, 0, 255], b: Math.max(1, pct(s.color.brightness)), rainbow: lit && rainbow,
      effect: lit && rainbow ? "rainbow" : "none", uri, vol: pct(s.sound.volume), clock: 0, loop: end !== 2,
      timing: { end, seconds: end === 1 ? Math.min(86400, Math.max(...timed)) : 0, tap: s.tap === STOCK.NEXT_STEP ? 1 : 0, fade_seconds: 1 } },
    missing: wanted && !uri ? file : "" };
}
// A routine as what "ring_save" takes: its steps, with every step that has neither light nor sound left out. Null
// where nothing is left. `name(step)` names it (the page knows the sounds' titles).
function stockItem(routine, find, name) {
  const made = routine.steps.map((s) => stockStep(s, find)), steps = made.map((m) => m.step).filter((s) => s.on || s.uri);
  if (!steps.length) return null;
  const more = Math.max(0, steps.length - 3);
  steps.length = Math.min(steps.length, 3);
  // The last step has nothing after it: a tap there goes to the next item of the ring.
  steps[steps.length - 1].timing.tap = 0;
  const [step, ...extra] = steps;
  return { name: name(step), step, more, missing: made.map((m) => m.missing).filter(Boolean),
    plan: { child_lock: false, timing: step.timing, extra, wake_alarm: false, wait_if_playing: false, snooze_minutes: 0 } };
}
