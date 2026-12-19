// The editor of a touch ring item or a schedule (esphome/components/hatch_web/page/editor.js) by itself. The file is
// also part of the Home Assistant card, so it must use nothing of the page: node runs it here as it is written, with
// a place made up for the test. What is opened, drawn, pressed, changed and asked of the Hatch is checked here; how
// the page uses it is the browser test's.   node tests/page/editor_test.mjs
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
const part = fs.readFileSync(ROOT + '/esphome/components/hatch_web/page/editor.js', 'utf8');
// "use strict": a name the file does not define itself is an error, not a quiet global.
const EDITOR = new Function('"use strict";\n' + part + '\nreturn EDITOR;')();

// ---- a place: what the page or the card hands in ----
const RING = [{ used: true, name: 'Bedtime', on: true, rgbw: [0, 0, 255, 0], b: 20, rainbow: false, effect: 'none', uri: 'lib:///rain.wav', vol: 25, clock: 0, loop: true,
  plan: { child_lock: true, wake_alarm: false, wait_if_playing: false, snooze_minutes: 0, timing: { end: 1, seconds: 600, tap: 0, fade_seconds: 1 },
    extra: [{ on: false, rgbw: [255, 0, 0, 0], b: 30, rainbow: false, effect: 'none', uri: 'lib:///ocean.wav', vol: 30, clock: 0, loop: true, timing: { end: 0, seconds: 0, tap: 0, fade_seconds: 1 }, mine: { list: 'Lullabies' } }] } }];
const place = (o = {}) => ({ a: 'data-press', i: { note: '(note)', mute: '(mute)', vol: '(vol)', sun: '(sun)', clock: '(clock)', play: '(play)', bulboff: '(off)' },
  colors: [['Red', [255, 0, 0, 0]], ['Blue', [0, 0, 255, 0]]], css: (c) => `rgb(${c[0]},${c[1]},${c[2]})`, hue: (c) => (c[2] ? 240 : 0), fromHue: (h) => [h, 1, 2, 0], rainbow: [9, 9, 9, 0],
  fx: { rainbow: ['Rainbow', 'linear-gradient(red,blue)'], candle: ['Candle', 'orange'], breathing: ['Breathing', '', 'radial-gradient(var(--c),transparent)'] }, effects: ['candle', 'breathing'],
  clock: true, sound: (s) => s.uri.split('/').pop().replace('.wav', ''), ring: RING.map((it, i) => [i, it.name]), item: (i) => RING[i], ...o });
const text = (html) => html.replace(/<[^>]+>/g, ' ').replace(/\s+/g, ' ').trim();
const field = (html, k) => { const m = html.match(new RegExp(`<(select|input)[^>]*data-k="${k}"[^>]*>`)); return m ? m[0] : null; };
const options = (html, k) => { const m = html.match(new RegExp(`<select data-k="${k}">([\\s\\S]*?)</select>`)); return m ? [...m[1].matchAll(/<option value="([^"]*)"( selected)? ?>([^<]*)/g)].map((o) => [o[1], o[3], !!o[2]]) : null; };

// ---- a new touch ring item: a red light at 30 %, no sound, stays on ----
{
  const x = place(), m = EDITOR.open('ring', null, null, { rev: 7 });
  assert.deepEqual([m.kind, m.i, m.name, m.steps.length, m.current, m.step.on, m.step.b, m.step.uri, m.step.timing.end], ['ring', null, '', 1, 0, true, 30, '', 0]);
  const html = EDITOR.draw(m, x), t = text(html);
  for (const words of ['Name', 'Child Lock during this routine', 'Step 1', 'Light 30% · No sound', 'Color', 'Effect', 'Clock', 'Same as the light', 'Sound', 'No sound', 'End this step', 'Light fade in seconds', 'When the top is tapped', 'Try this step on the Hatch', 'Add a step'])
    assert.ok(t.includes(words), words);
  for (const words of ['Starts at', 'Copy from the touch ring', 'How long', 'Wake-up alarm', 'Repeats', 'Remove step', 'Duration in seconds'])
    assert.ok(!t.includes(words), `a ring item has no "${words}"`);
  assert.ok(html.includes('data-press="e-save"') === false && html.includes('data-press="e-try"') && !html.includes('data-a='), 'presses are named by the place\'s attribute');
  assert.ok(!field(html, 'e-vol'), 'no volume without a sound');
  // The list of ends: the last step can stay on; lengths from the list; no "when the sound finishes" without a sound.
  const ends = options(html, 'e-end');
  assert.deepEqual(ends[0], ['hold', 'When turned off', true]);
  assert.deepEqual(ends.slice(1, 4).map((o) => o.slice(0, 2)), [['t300', 'After 5 min'], ['t600', 'After 10 min'], ['t900', 'After 15 min']]);
  assert.deepEqual(ends.at(-1).slice(0, 2), ['other', 'Other…']);
  assert.ok(!ends.some(([v]) => v === 'track'));
  // Nothing to store without a name; with one, the request is the Hatch's ring_save.
  assert.deepEqual(EDITOR.press('e-save', null, m, x), { say: 'Give it a name' });
  assert.equal(EDITOR.typed('e-name', '  Nap ', m), true);
  const ask = EDITOR.press('e-save', null, m, x).ask;
  assert.deepEqual([ask.op, ask.name, 'i' in ask, 'rev' in ask, ask.step.on, ask.step.effect, ask.plan.extra.length, ask.plan.timing.end, ask.plan.child_lock], ['ring_save', 'Nap', false, false, true, 'none', 0, 0, false]);
  // A press that is not the editor's is nobody's here.
  assert.equal(EDITOR.press('play', null, m, x), null);
  assert.equal(EDITOR.press('e-something-else', null, m, x), null);
  assert.equal(EDITOR.change('vol', '5', m, x), null);
}

// ---- an item the Hatch has: its steps, its plan, what the place keeps with a step ----
{
  const x = place(), m = EDITOR.open('ring', 0, RING[0], { rev: 12 });
  assert.deepEqual([m.name, m.steps.length, m.childLock, m.step.uri, m.steps[0].timing.seconds, m.steps[1].on, m.steps[1].mine], ['Bedtime', 2, true, 'lib:///rain.wav', 600, false, { list: 'Lullabies' }]);
  let html = EDITOR.draw(m, x);
  assert.ok(text(html).includes('Light 20% · rain 25%') && field(html, 'e-vol') && text(html).includes('Remove step'));
  // The first of two steps cannot stay on; with a sound it can end with it.
  let ends = options(html, 'e-end');
  assert.ok(!ends.some(([v]) => v === 'hold') && ends.some(([v, l]) => v === 'track' && l === 'When the sound finishes'));
  assert.deepEqual(ends.find((o) => o[2]).slice(0, 2), ['t600', 'After 10 min']);
  // A length that is not in the list is shown as it is; "Other…" asks for the seconds.
  m.step.timing.seconds = 95;
  assert.deepEqual(options(EDITOR.draw(m, x), 'e-end').find((o) => o[2]).slice(0, 2), ['t95', 'After 1 min 35 s']);
  assert.deepEqual(EDITOR.change('e-end', 'other', m, x), { draw: true });
  html = EDITOR.draw(m, x);
  assert.ok(text(html).includes('Duration in seconds') && /value="95"/.test(field(html, 'e-seconds')) && options(html, 'e-end').find((o) => o[2])[0] === 'other');
  EDITOR.typed('e-seconds', '120', m);
  assert.deepEqual(EDITOR.change('e-end', 'track', m, x), { draw: true });
  assert.deepEqual([m.step.timing.end, m.step.timing.seconds, !!m.step.other], [2, 0, false]);
  // Without its sound the step cannot end with it.
  EDITOR.sound(m, '');
  assert.deepEqual([m.step.uri, m.step.timing.end, m.step.timing.seconds], ['', 1, 300]);
  EDITOR.sound(m, 'lib:///wind.wav');
  // The second step: what the place keeps with it is carried, and a place that plays something else with a step
  // names it and adds its own line.
  EDITOR.press('e-step', '1', m, x);
  assert.equal(m.current, 1);
  const mine = place({ plays: (s) => (s.mine ? s.mine.list : ''), more: (s) => (s.mine ? `<p>Playlist ${s.mine.list}</p>` : '') });
  html = EDITOR.draw(m, mine);
  assert.ok(text(html).includes('Light off · Lullabies 30%') && text(html).includes('Playlist Lullabies') && field(html, 'e-vol'));
  // Light: a color lights it, the rainbow takes the place's rainbow color, an effect of its own keeps the color.
  EDITOR.press('e-color', '0,0,255,0', m, x);
  assert.deepEqual([m.step.on, m.step.rgbw, m.step.effect], [true, [0, 0, 255, 0], 'none']);
  EDITOR.press('e-color', '[255,0,0,0]', m, x);   // (a place may write the color as a list)
  assert.deepEqual(m.step.rgbw, [255, 0, 0, 0]);
  EDITOR.press('e-fx', 'breathing', m, x);
  EDITOR.change('e-hue', '200', m, x);
  assert.deepEqual([m.step.effect, m.step.rgbw], ['breathing', [200, 1, 2, 0]]);
  EDITOR.press('e-fx', 'candle', m, x);
  EDITOR.press('e-color', '0,0,255,0', m, x);
  assert.equal(m.step.effect, 'none', 'a color ends an effect of other colors');
  EDITOR.press('e-rainbow', null, m, x);
  assert.deepEqual([m.step.rainbow, m.step.effect, m.step.rgbw], [true, 'rainbow', [9, 9, 9, 0]]);
  assert.ok(!field(EDITOR.draw(m, x), 'e-hue'), 'no any-color slider under the rainbow');
  EDITOR.press('e-off', null, m, x);
  assert.deepEqual([m.step.on, m.step.effect, m.step.rainbow], [false, 'none', false]);
  assert.ok(!field(EDITOR.draw(m, x), 'e-b'), 'no brightness with the light off');
  // The clock: the light's brightness, or its own.
  EDITOR.press('e-clockauto', '0', m, x);
  assert.equal(m.step.clock, 30);
  assert.ok(field(EDITOR.draw(m, x), 'e-clock'));
  EDITOR.change('e-clock', '44', m, x);
  EDITOR.press('e-clockauto', '1', m, x);
  assert.equal(m.step.clock, 0);
  assert.ok(!text(EDITOR.draw(m, place({ clock: false }))).includes('Same as the light'), 'a Hatch without a clock shows none');
  // Save: the place and the lists it was read with go along; the playlist is the place's and is not sent.
  const ask = EDITOR.body(m, mine).ask;
  assert.deepEqual([ask.op, ask.i, ask.rev, ask.name, ask.step.uri, ask.plan.timing.end, ask.plan.extra.length, ask.plan.extra[0].on, 'mine' in ask.plan.extra[0], ask.plan.child_lock], ['ring_save', 0, 12, 'Bedtime', 'lib:///wind.wav', 1, 1, false, false, true]);
  // A step with nothing in it is refused, unless the place plays something with it.
  EDITOR.sound(m, '');
  assert.deepEqual(EDITOR.body(m, x), { say: 'Choose a light or sound for every step' });
  assert.ok(EDITOR.body(m, mine).ask);
  // Three steps at most; a step added after one that stayed on gives that one a length.
  m.step.timing.end = 0;
  assert.deepEqual(EDITOR.press('e-add-step', null, m, x), {});
  assert.deepEqual([m.steps.length, m.current, m.steps[1].timing.end, m.steps[1].timing.seconds, m.steps[2].timing.end], [3, 2, 1, 300, 0]);
  assert.ok(!text(EDITOR.draw(m, x)).includes('Add a step'));
  EDITOR.press('e-add-step', null, m, x);
  assert.equal(m.steps.length, 3);
  EDITOR.press('e-remove-step', null, m, x);
  assert.deepEqual([m.steps.length, m.current], [2, 1]);
  assert.deepEqual(EDITOR.press('e-pick', null, m, x), { pick: true });
  assert.equal(EDITOR.press('e-try', null, m, x).play, m.step);
  assert.deepEqual(EDITOR.press('e-cancel', null, m, x), { close: true });
}

// ---- a schedule ----
{
  const x = place(), m = EDITOR.open('sched', null, null, { day: 3 });
  assert.deepEqual([m.days, m.h, m.m, m.enabled, m.once, m.minutes], [8, 19, 0, true, false, 0]);
  let html = EDITOR.draw(m, x), t = text(html);
  for (const words of ['Starts at', 'On', 'Copy from the touch ring', 'How long', 'If something is playing', 'Wake-up alarm', 'Repeats', 'The light comes up over'])
    assert.ok(t.includes(words), words);
  assert.ok(/value="19:00"/.test(field(html, 'e-time')) && !t.includes('Sunrise colors') && !t.includes('The light goes down') && !t.includes('The sound comes up over') && !t.includes('Snooze'));
  // Its fields.
  assert.deepEqual(EDITOR.change('e-time', '06:45', m, x), { draw: false });
  EDITOR.press('e-day', '0', m, x); EDITOR.press('e-day', '3', m, x);
  assert.deepEqual([m.h, m.m, m.days], [6, 45, 1]);
  assert.deepEqual(EDITOR.change('e-minutes', '30', m, x), { draw: true });
  assert.deepEqual(EDITOR.change('e-minutes', '45', m, x), { draw: false });
  assert.deepEqual(EDITOR.change('e-fadein', '10', m, x), { draw: true });
  html = EDITOR.draw(m, x); t = text(html);
  assert.ok(t.includes('Sunrise colors') && t.includes('The light goes down over the last'));
  assert.deepEqual(options(html, 'e-fadeout').map(([v]) => v), ['0', '5', '10', '15', '20', '30', '45'], 'no longer than the schedule');
  EDITOR.change('e-fadeout', '45', m, x); EDITOR.press('e-sunrise', null, m, x); EDITOR.change('e-overlap', '1', m, x);
  EDITOR.press('e-alarm', null, m, x);
  html = EDITOR.draw(m, x);
  assert.ok(/value="9"/.test(field(html, 'e-snooze')) && options(html, 'e-top').some(([v, l]) => v === '2' && l === 'Snooze the alarm'));
  // With an alarm that snoozes, a tap snoozes wherever it did the usual (the Hatch stores it so): the list says so.
  assert.deepEqual(options(html, 'e-top').map((o) => o.slice(0, 2)), [['2', 'Snooze the alarm'], ['1', 'Go to the next step'], ['3', 'Ignore the tap']]);
  assert.deepEqual([options(html, 'e-top').find((o) => o[2])[0], EDITOR.body({ ...m, name: 'x', get step() { return m.step; } }, x).ask.plan.timing.tap], ['2', 2]);
  assert.deepEqual(EDITOR.change('e-snooze', '0', m, x), { draw: true });
  assert.deepEqual([options(EDITOR.draw(m, x), 'e-top')[0].slice(0, 2), EDITOR.body({ ...m, name: 'x', get step() { return m.step; } }, x).ask.plan.timing.tap], [['0', 'Go to the next touch-ring item'], 0]);
  EDITOR.typed('e-snooze', '7', m); EDITOR.change('e-top', '1', m, x); EDITOR.change('e-top', '2', m, x); EDITOR.typed('e-fade', '5', m);
  // Copy from the touch ring: that item's steps, and its name into an empty one.
  assert.deepEqual(EDITOR.change('e-copy', '', m, x), { draw: false });
  assert.deepEqual(EDITOR.change('e-copy', '0', m, x), { draw: true });
  assert.deepEqual([m.name, m.steps.length, m.step.uri, m.steps[1].mine, m.h, m.days, m.minutes], ['Bedtime', 2, 'lib:///rain.wav', { list: 'Lullabies' }, 6, 1, 45]);
  m.name = 'Mine'; EDITOR.change('e-copy', '0', m, x);
  assert.equal(m.name, 'Mine', 'a name that is there stays');
  assert.ok(text(EDITOR.draw(m, x)).includes('The sound comes up over'));
  EDITOR.change('e-soundin', '5', m, x); EDITOR.change('e-once', '1', m, x);
  const ask = EDITOR.press('e-save', null, m, x).ask;
  assert.deepEqual([ask.op, ask.name, ask.h, ask.m, ask.days, ask.minutes, ask.enabled, ask.once, ask.fade_in, ask.fade_out, ask.sound_in, ask.sunrise, ask.plan.wake_alarm, ask.plan.snooze_minutes, ask.plan.wait_if_playing],
    ['sched_save', 'Mine', 6, 45, 1, 45, true, true, 10, 45, 5, true, true, 7, true]);
  m.days = 0;
  assert.deepEqual(EDITOR.body(m, x), { say: 'Pick at least one day' });
}

// ---- a schedule the Hatch switched off after it ran once ----
{
  const x = place(), from = { ...RING[0], name: 'Once', h: 7, m: 0, days: 2, minutes: 0, enabled: false, once: true, fade_in: 0, fade_out: 0, sound_in: 0, sunrise: false, i: 4 };
  let m = EDITOR.open('sched', 4, from);
  assert.equal(EDITOR.body(m, x).ask.enabled, false, 'saved as it was: still off');
  EDITOR.change('e-once', '0', m, x); EDITOR.change('e-once', '1', m, x);
  assert.equal(EDITOR.body(m, x).ask.enabled, false, 'once again as before: still off');
  m = EDITOR.open('sched', 4, { ...from, once: false });
  EDITOR.change('e-once', '1', m, x);
  assert.equal(EDITOR.body(m, x).ask.enabled, true, 'newly made to run once: on');
  // Only the last step stays on: an earlier one that did gets a length when the item is opened.
  const odd = EDITOR.open('ring', 0, { ...RING[0], plan: { ...RING[0].plan, timing: { end: 0, seconds: 0, tap: 0, fade_seconds: 1 } } });
  assert.deepEqual([odd.steps[0].timing.end, odd.steps[0].timing.seconds, odd.steps[1].timing.end], [1, 300, 0]);
}

// ---- a name as the Hatch takes one: one line, 32 bytes at most, no letter cut in two ----
{
  const x = place(), m = EDITOR.open('ring', null, null);
  m.name = '  Bed\ntime  ';
  assert.equal(EDITOR.body(m, x).ask.name, 'Bed time');
  m.name = 'a'.repeat(40);
  assert.equal(EDITOR.body(m, x).ask.name, 'a'.repeat(32));
  m.name = 'é'.repeat(20);
  assert.equal(EDITOR.body(m, x).ask.name, 'é'.repeat(16));
  m.name = 'a' + 'é'.repeat(16);
  assert.equal(new TextEncoder().encode(EDITOR.body(m, x).ask.name).length, 31);
  m.name = ' \n ';
  assert.deepEqual(EDITOR.body(m, x), { say: 'Give it a name' });
}

// ---- what is drawn is text: a name with markup in it stays a name ----
{
  const x = place({ sound: () => '<b>x</b>' }), m = EDITOR.open('ring', null, { ...RING[0], name: '"><img src=x>' });
  const html = EDITOR.draw(m, x);
  assert.ok(!html.includes('<img') && !html.includes('<b>x</b>') && html.includes('&lt;b&gt;x&lt;/b&gt;'));
}
// ---- nothing is drawn from a value that is not there ----
for (const kind of ['ring', 'sched']) {
  const x = place(), m = EDITOR.open(kind, 0, kind === 'ring' ? RING[0] : { ...RING[0], h: 7, m: 5, days: 3, minutes: 30, fade_in: 5 });
  for (let i = 0; i < m.steps.length; i++) { m.current = i; assert.ok(!/undefined|NaN|null/.test(EDITOR.draw(m, x)), `${kind}, step ${i + 1}`); }
  // An effect in the light's own color is drawn as a dot in that color.
  m.current = 0;
  assert.ok(EDITOR.draw(m, x).includes('style="--c:rgb(0,0,255);background:radial-gradient(var(--c),transparent)"'));
}
// ---- a step's event for Home Assistant: every step sends one; its name is the only choice, where the Hatch has them ----
{
  const without = place(), x = place({ events: true }), m = EDITOR.open('ring', 0, RING[0], { rev: 3 });
  assert.ok(!field(EDITOR.draw(m, without), 'e-evname'), 'a Hatch without step events is not offered a name');
  const html = EDITOR.draw(m, x);
  assert.ok(field(html, 'e-evname') && text(html).includes('Home Assistant event name') && !html.includes('data-press="e-event"'));
  assert.ok(!('event' in EDITOR.press('e-save', null, m, x).ask.plan.timing), 'no name: none is sent');
  // Typed, letter by letter, and kept as the Hatch keeps a name: one line of 32 bytes at most.
  assert.equal(EDITOR.typed('e-evname', '  lights\nout ', m), true);
  assert.equal(EDITOR.press('e-save', null, m, x).ask.plan.timing.event, 'lights out');
  EDITOR.typed('e-evname', 'x'.repeat(40), m);
  assert.equal(EDITOR.press('e-save', null, m, x).ask.plan.timing.event, 'x'.repeat(32));
  EDITOR.typed('e-evname', '   ', m);
  assert.ok(!('event' in EDITOR.press('e-save', null, m, x).ask.plan.timing), 'only spaces: no name');
  // Each step has its own; a later step's goes in its own timing.
  EDITOR.typed('e-evname', 'bedtime', m);
  EDITOR.press('e-step', 1, m, x);
  assert.ok(field(EDITOR.draw(m, x), 'e-evname') && !EDITOR.draw(m, x).includes('value="bedtime"'), 'the second step has none yet');
  EDITOR.typed('e-evname', 'lights_out', m);
  let ask = EDITOR.press('e-save', null, m, x).ask;
  assert.deepEqual([ask.plan.timing.event, ask.plan.extra[0].timing.event], ['bedtime', 'lights_out']);
  // What the Hatch lists comes back into the editor; cleared, it is gone from the request.
  const again = EDITOR.open('ring', 0, { ...RING[0], plan: ask.plan }, { rev: 4 });
  assert.deepEqual([again.steps[0].timing.event, again.steps[1].timing.event], ['bedtime', 'lights_out']);
  EDITOR.typed('e-evname', '', again);
  ask = EDITOR.press('e-save', null, again, x).ask;
  assert.equal(ask.plan.step_events, true);
  assert.ok(!('event' in ask.plan.timing) && ask.plan.extra[0].timing.event === 'lights_out');
}

console.log('editor ok');
