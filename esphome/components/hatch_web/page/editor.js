/* ---------- The editor of a touch ring item or a schedule ---------- */
// ONE FILE FOR TWO PLACES, as buttons.js is. The Hatch's own page is built from this file (build_page.py), and the Home
// Assistant card carries it word for word between its PAGE-PART marks (the card's tools/page_parts.mjs puts it there;
// a test of the card fails when the two differ). What the editor shows, says and asks of the Hatch is written here
// and nowhere else; how it looks is page.css, shared the same way. Nothing of the page or of the card is used in
// here. What a place has of its own comes in as `x`.
//
//   m  the item in the editor, as open() makes it from what the Hatch gives for it: kind ("ring" | "sched"), i (its
//      place, null for a new one), rev (the lists it was read with, null to leave that to the place), name, h, m, days
//      (a bit a day, Sunday first), minutes, enabled, once, steps (each as the Hatch has a step, with its timing),
//      current (the step shown), childLock, wakeAlarm, snoozeMinutes, waitIfPlaying, fadeIn, fadeOut, soundIn, sunrise.
//      A step may carry `mine`: what the place keeps with it; the editor carries it along and never reads it.
//   x  the place: x.a (the attribute a press is named by), x.i (icons: note, mute, vol, sun, clock, play, bulboff),
//      x.colors (the named colors, [name, rgbw] each), x.css(rgbw), x.hue(rgbw), x.fromHue(0..359), x.rainbow (the
//      rainbow's rgbw), x.fx ({ effect: [name, its own colors as CSS or "", how a dot in the light's color shows it] }),
//      x.effects (the effects this Hatch has besides the rainbow), x.clock (this Hatch has a clock), x.sound(step)
//      (the name of the step's sound), x.ring ([place, name] of each touch ring item) and x.item(place) (that item as
//      the Hatch gives it): for "Copy from the touch ring". A place that plays something else with a step says so:
//      x.plays(step) (its name, "" for nothing) and x.more(step) (what it shows for it under the step's sound).
//      x.events: this Hatch sends an event to Home Assistant as each step begins, which a step can name (its lists say
//      step_events).
//
// draw(m, x) gives the editor's content. press(a, v, m, x) takes a press and change(k, value, m, x) a changed field;
// typed(k, value, m) takes what is being typed. press() answers null (not one of the editor's presses) or what
// follows from it: {} (only drawn again), { pick } (the place shows its sounds; sound(m, uri) takes the one chosen),
// { play: step } (the place plays this step on the Hatch now), { ask } (the request that stores it: Save), { say }
// (a line to show: why it is not stored), { close } (Cancel). change() answers null or { draw } (whether what is
// drawn changes with it).
const EDITOR = (() => {
  const STEPS = 3;   // the steps one item holds on the Hatch
  const DAY = ["Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"], LETTER = ["S", "M", "T", "W", "T", "F", "S"];
  const DURATIONS = [5, 10, 15, 20, 30, 45, 60, 90, 120, 180], FADES = [5, 10, 15, 20, 30, 45, 60], SOUND_INS = [1, 2, 3, 5, 10, 15, 20, 30];
  const HOLD = 0, TIMER = 1, TRACK = 2, TAP_SNOOZE = 2;   // a step's end and its tap, as the Hatch numbers them
  const esc = (s) => String(s == null ? "" : s).replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[c]));
  const same = (a, b) => JSON.stringify(a) === JSON.stringify(b);
  const mins = (n) => (n >= 60 ? `${Math.floor(n / 60)} hr${n % 60 ? ` ${n % 60} min` : ""}` : `${n} min`);
  const secs = (n) => (n % 60 ? `${n >= 60 ? `${Math.floor(n / 60)} min ` : ""}${n % 60} s` : mins(n / 60));
  const colorOf = (v) => String(v).replace(/[^\d,]/g, "").split(",").map(Number);
  // A name as the Hatch takes one: one line, 32 bytes at most (a letter is never cut in two).
  const nameOf = (v) => {
    const enc = new TextEncoder();
    let out = "";
    for (const ch of String(v || "").replace(/[\u0000-\u001f]+/g, " ").trim()) { if (enc.encode(out + ch).length > 32) break; out += ch; }
    return out;
  };
  // What a tap on the top does in a step, as the Hatch keeps it: with an alarm that snoozes, a tap snoozes wherever
  // it snoozed or did the usual; without one, it does the usual there (the Hatch's own rule for a schedule it stores).
  const snoozes = (m) => !!(m.wakeAlarm && m.snoozeMinutes);
  const tapOf = (s, m) => (s.timing.tap === 0 || s.timing.tap === TAP_SNOOZE ? (snoozes(m) ? TAP_SNOOZE : 0) : s.timing.tap);
  // A step's timing as the Hatch takes it. The name of its event for Home Assistant (timing.event) is left out where
  // it has none.
  const timingOf = (s, m) => {
    const { event, ...t } = s.timing;
    const name = nameOf(event);
    return { ...t, tap: tapOf(s, m), ...(name ? { event: name } : {}) };
  };
  const step0 = () => ({ on: true, rgbw: [255, 0, 0, 0], b: 30, rainbow: false, effect: "none", uri: "", vol: 30, clock: 0, loop: true,
    timing: { end: HOLD, seconds: 0, tap: 0, fade_seconds: 1 } });
  // A step's effect ("" for none), and the ones in the light's own color: a new color keeps those going.
  const fx = (l, x) => (l.effect && l.effect !== "none" && x.fx[l.effect] ? l.effect : l.rainbow ? "rainbow" : "");
  const setFx = (l, k) => { l.effect = k || "none"; l.rainbow = k === "rainbow"; };
  const ownFx = (k, x) => !!x.fx[k] && !x.fx[k][1] && k !== "rainbow";
  const plays = (s, x) => (x.plays ? x.plays(s) || "" : "");
  const text = (s, x) => `${s.on ? `${fx(s, x) ? x.fx[fx(s, x)][0] : "Light"} ${s.b}%` : "Light off"} · ${plays(s, x) ? `${esc(plays(s, x))} ${s.vol}%` : s.uri ? `${esc(x.sound(s))} ${s.vol}%` : "No sound"}${s.clock ? ` · Clock ${s.clock}%` : ""}`;

  // The item as the editor holds it, from what the Hatch gives for it (`from`; left out: a new one). o.rev: the lists
  // it was read with; o.day: the day a new schedule starts with.
  function open(kind, i, from, o = {}) {
    const f = from || step0(), plan = f.plan;
    const copy = (s, timing) => ({ ...step0(), on: !!s.on, rgbw: (s.rgbw || [255, 0, 0, 0]).slice(), b: s.b || 30, rainbow: s.effect === "rainbow" || (!!s.rainbow && (!s.effect || s.effect === "none")),
      effect: s.effect && s.effect !== "none" ? s.effect : s.rainbow ? "rainbow" : "none", uri: s.uri || "", vol: s.vol == null ? 30 : s.vol, clock: s.clock || 0, loop: s.loop !== false,
      timing: { ...step0().timing, ...timing }, ...(s.mine === undefined ? {} : { mine: s.mine }) });
    const m = { kind, i, rev: o.rev == null ? null : o.rev, name: (from && from.name) || "", h: from && from.h != null ? from.h : 19, m: from && from.m != null ? from.m : 0,
      days: from && from.days ? from.days : kind === "sched" ? 1 << (o.day || 0) : 0, minutes: (from && from.minutes) || 0, enabled: from ? from.enabled !== false : true,
      steps: [copy(f, plan && plan.timing), ...(plan ? (plan.extra || []).map((s) => copy(s, s.timing)) : [])],
      childLock: !!(plan && plan.child_lock), wakeAlarm: !!(plan && plan.wake_alarm), waitIfPlaying: !!(plan && plan.wait_if_playing), snoozeMinutes: plan && plan.wake_alarm ? plan.snooze_minutes : 9,
      fadeIn: (from && from.fade_in) || 0, fadeOut: (from && from.fade_out) || 0, soundIn: (from && from.sound_in) || 0, once: !!(from && from.once), sunrise: !!(from && from.sunrise),
      current: 0, get step() { return this.steps[this.current]; } };
    m.was = { once: m.once };
    // Only the last step can stay on until it is turned off.
    m.steps.slice(0, -1).forEach((s) => { if (s.timing.end === HOLD) Object.assign(s.timing, { end: TIMER, seconds: 300 }); });
    return m;
  }
  // The sound of the step shown ("" for none). A step without a sound cannot end with it.
  function sound(m, uri) {
    const s = m.step;
    s.uri = uri || "";
    if (!s.uri && s.timing.end === TRACK) Object.assign(s.timing, { end: TIMER, seconds: 300 });
  }
  // The request that stores the item, or the line that says why it is not stored.
  function body(m, x) {
    const name = nameOf(m.name);
    if (!name) return { say: "Give it a name" };
    if (m.steps.some((s) => !s.on && !s.uri && !plays(s, x))) return { say: "Choose a light or sound for every step" };
    if (m.kind === "sched" && !m.days) return { say: "Pick at least one day" };
    const steps = m.steps.map((s) => ({ on: s.on, rgbw: s.rgbw, b: s.b, rainbow: s.on && fx(s, x) === "rainbow", effect: s.on ? fx(s, x) || "none" : "none", uri: s.uri, vol: s.vol, clock: s.clock,
      loop: s.timing.end !== TRACK && s.loop, timing: timingOf(s, m) }));
    const [step, ...extra] = steps;
    const plan = { child_lock: m.childLock, timing: step.timing, extra, wake_alarm: m.wakeAlarm, wait_if_playing: m.waitIfPlaying, snooze_minutes: m.wakeAlarm ? m.snoozeMinutes : 0 };
    if (x.events) plan.step_events = true;
    // An item that is there is changed in the lists as they were when its editor opened.
    const place = m.i == null ? {} : { i: m.i, ...(m.rev == null ? {} : { rev: m.rev }) };
    if (m.kind === "ring") return { ask: { op: "ring_save", ...place, name, step, plan } };
    // A schedule that is made to run once is on: one that has run once was switched off by the Hatch.
    return { ask: { op: "sched_save", ...place, name, h: m.h, m: m.m, days: m.days, minutes: m.minutes, enabled: m.enabled || (m.once && !(m.was && m.was.once)), step, plan,
      fade_in: step.on ? m.fadeIn : 0, fade_out: step.on && m.minutes ? Math.min(m.fadeOut, m.minutes) : 0, sound_in: step.uri ? m.soundIn : 0, once: m.once,
      sunrise: !!(step.on && step.effect === "none" && m.fadeIn && m.sunrise) } };
  }

  function draw(m, x) {
    const s = m.step, ring = m.kind === "ring", hasSound = !!s.uri, len = m.minutes || 0, listed = !len || DURATIONS.includes(len), I = x.i, last = m.current === m.steps.length - 1;
    const a = (name, v) => `${x.a}="${name}"${v == null ? "" : ` data-v="${v}"`}`;
    const toggle = (name, on, label) => `<button class="sw-t ${on ? "on" : ""}" role="switch" aria-checked="${!!on}" aria-label="${label}" ${a(name)}><i></i></button>`;
    const slide = (icon, k, label, v) => `<div class="row last">${icon}<input type="range" min="1" max="100" value="${v}" style="--p:${((v - 1) / 99) * 100}%" data-k="${k}" aria-label="${label}"><span class="val">${v}%</span></div>`;
    const slow = (now, list) => `<option value="0" ${!now ? "selected" : ""}>At once</option>${list.map((n) => `<option value="${n}" ${now === n ? "selected" : ""}>${mins(n)}</option>`).join("")}`;
    const pick = (k, list, now) => `<select data-k="${k}">${list.map(([v, l]) => `<option value="${v}" ${String(now) === String(v) ? "selected" : ""}>${l}</option>`).join("")}</select>`;
    // The light: off or a color, any color, how bright; then the effects.
    const cur = s.rgbw, f = s.on ? fx(s, x) : "", own = !f || ownFx(f, x), hue = x.hue(cur);
    const tile = (k) => `<button class="fxt ${f === k ? "sel" : ""}" aria-pressed="${f === k}" ${k === "rainbow" ? a("e-rainbow") : a("e-fx", k)}><i style="${x.fx[k][1] ? `background:${x.fx[k][1]}` : `--c:${x.css(cur)};background:${x.fx[k][2]}`}"></i><span>${x.fx[k][0]}</span></button>`;
    const color = `<div class="swatches"><button class="sw off ${s.on ? "" : "sel"}" ${a("e-off")} aria-label="Light off" title="Off">${I.bulboff}</button>
      ${x.colors.map(([nm, c]) => `<button class="sw ${s.on && own && same(c, cur) ? "sel" : ""}" title="${nm}" aria-label="${nm}" style="--c:${x.css(c)}" ${a("e-color", c.join(","))}></button>`).join("")}</div>
      ${!own ? "" : `<input class="hue ${s.on && !x.colors.some(([, c]) => same(c, cur)) ? "sel" : ""}" type="range" min="0" max="359" value="${hue}" style="--h:hsl(${hue} 100% 55%)" data-k="e-hue" aria-label="Any color">`}
      ${s.on ? slide(I.sun, "e-b", "Brightness", s.b) : ""}`;
    const effect = `<div class="fxs">${tile("rainbow")}${x.effects.map(tile).join("")}</div>`;
    // How the step ends: when it is turned off (the last step only), after a time from the list or one typed in
    // seconds, or with its sound.
    const t = s.timing, odd = t.end === TIMER && !s.other && !DURATIONS.includes(t.seconds / 60);
    const ends = [...(last ? [["hold", "When turned off"]] : []), ...DURATIONS.map((d) => [`t${d * 60}`, `After ${mins(d)}`]), ...(odd ? [[`t${t.seconds}`, `After ${secs(t.seconds)}`]] : []),
      ...(hasSound ? [["track", "When the sound finishes"]] : []), ["other", "Other…"]];
    const end = s.other ? "other" : t.end === HOLD ? "hold" : t.end === TRACK ? "track" : `t${t.seconds}`;
    const taps = [snoozes(m) ? [TAP_SNOOZE, "Snooze the alarm"] : [0, "Go to the next touch-ring item"], [1, "Go to the next step"], [3, "Ignore the tap"]];
    return `<section><label class="field">Name<input type="text" maxlength="32" data-k="e-name" value="${esc(m.name)}" placeholder="${ring ? "Bedtime" : "Time to rise"}"></label>
      ${ring ? "" : `<label class="field">Starts at<input type="time" data-k="e-time" value="${String(m.h).padStart(2, "0")}:${String(m.m).padStart(2, "0")}"></label>
      <div class="field">On<div class="days">${LETTER.map((l, d) => `<button class="day ${m.days & (1 << d) ? "sel" : ""}" ${a("e-day", d)} aria-label="${DAY[d]}" aria-pressed="${!!(m.days & (1 << d))}">${l}</button>`).join("")}</div></div>
      ${x.ring && x.ring.length ? `<label class="field">Copy from the touch ring<select data-k="e-copy"><option value="">Choose…</option>${x.ring.map(([i, name]) => `<option value="${i}">${esc(name)}</option>`).join("")}</select></label>` : ""}
      <label class="field">How long<select data-k="e-minutes"><option value="0" ${!len ? "selected" : ""}>Stays on until turned off</option>${DURATIONS.map((d) => `<option value="${d}" ${len === d ? "selected" : ""}>${mins(d)}</option>`).join("")}${listed ? "" : `<option value="${len}" selected>${mins(len)}</option>`}</select></label>
      <label class="field">If something is playing${pick("e-overlap", [[0, "Start this routine"], [1, "Skip this start"]], m.waitIfPlaying ? 1 : 0)}</label>
      <div class="line"><span class="two">Wake-up alarm</span>${toggle("e-alarm", m.wakeAlarm, "Wake-up alarm")}</div>
      ${m.wakeAlarm ? `<label class="field">Snooze in minutes (0 to disable)<input type="number" min="0" max="60" step="1" data-k="e-snooze" value="${m.snoozeMinutes}"></label>` : ""}
      <label class="field">Repeats${pick("e-once", [[0, "On the days above"], [1, "Only once, then off"]], m.once ? 1 : 0)}</label>
      ${m.steps[0].on ? `<label class="field">The light comes up over<select data-k="e-fadein">${slow(m.fadeIn, FADES)}</select></label>
      ${m.fadeIn && !fx(m.steps[0], x) ? `<div class="line"><span class="two">Sunrise colors</span>${toggle("e-sunrise", m.sunrise, "Sunrise colors")}</div>` : ""}
      ${len ? `<label class="field">The light goes down over the last<select data-k="e-fadeout">${slow(m.fadeOut, FADES.filter((n) => n <= len))}</select></label>` : ""}` : ""}
      ${m.steps[0].uri ? `<label class="field">The sound comes up over<select data-k="e-soundin">${slow(m.soundIn, SOUND_INS)}</select></label>` : ""}`}</section>
    <section><div class="line"><span class="two">Child Lock during this routine</span>${toggle("e-lock", m.childLock, "Child Lock during this routine")}</div>
      <div class="seg">${m.steps.map((_, i) => `<button class="${i === m.current ? "on" : ""}" ${a("e-step", i)} aria-pressed="${i === m.current}">Step ${i + 1}</button>`).join("")}</div>
      <div class="steph"><span class="sub">${text(s, x)}</span>${m.steps.length > 1 ? `<button class="small" ${a("e-remove-step")}>Remove step</button>` : ""}</div>
      <div class="lbl">Color</div>${color}<div class="lbl">Effect</div>${effect}
      ${x.clock ? `<div class="lbl">Clock</div><div class="lbl sub">Brightness</div><div class="seg mini"><button class="${s.clock ? "" : "on"}" ${a("e-clockauto", 1)} aria-pressed="${!s.clock}">Same as the light</button><button class="${s.clock ? "on" : ""}" ${a("e-clockauto", 0)} aria-pressed="${!!s.clock}">Its own</button></div>
      ${s.clock ? slide(I.clock, "e-clock", "Clock brightness", s.clock) : ""}` : ""}
      <div class="lbl">Sound</div><div class="pickline"><span class="cur">${hasSound ? I.note : I.mute}${hasSound ? esc(x.sound(s)) : "No sound"}</span><button class="small" ${a("e-pick")}>Change</button></div>
      ${hasSound || plays(s, x) ? `<div class="row">${I.vol}<input type="range" min="1" max="100" value="${s.vol}" style="--p:${((s.vol - 1) / 99) * 100}%" data-k="e-vol" aria-label="Volume"><span class="val">${s.vol}%</span></div>` : ""}
      <label class="field">End this step${pick("e-end", ends, end)}</label>
      ${s.other ? `<label class="field">Duration in seconds<input type="number" min="1" max="86400" step="1" data-k="e-seconds" value="${t.seconds || ""}"></label>` : ""}
      <label class="field">Light fade in seconds<input type="number" min="0" max="600" step="1" data-k="e-fade" value="${t.fade_seconds}"></label>
      <label class="field">When the top is tapped${pick("e-top", taps, tapOf(s, m))}</label>
      ${x.events ? `<label class="field">Home Assistant event name (optional)<input type="text" maxlength="32" data-k="e-evname" value="${esc(t.event || "")}" placeholder="lights_out"></label>` : ""}
      <button class="ghost" ${a("e-try")}>${I.play}Try this step on the Hatch</button>
      ${m.steps.length < STEPS ? `<button class="ghost" ${a("e-add-step")}>Add a step</button>` : ""}
      ${x.more ? x.more(s) : ""}</section>`;
  }

  function press(a, v, m, x) {
    if (!/^e-/.test(a || "") || !m) return null;
    const s = m.step;
    if (a === "e-step") m.current = Math.max(0, Math.min(m.steps.length - 1, Number(v) || 0));
    else if (a === "e-lock") m.childLock = !m.childLock;
    else if (a === "e-alarm") m.wakeAlarm = !m.wakeAlarm;
    else if (a === "e-sunrise") m.sunrise = !m.sunrise;
    else if (a === "e-add-step") {
      if (m.steps.length >= STEPS) return {};
      const end = m.steps[m.steps.length - 1];
      if (end.timing.end === HOLD) Object.assign(end.timing, { end: TIMER, seconds: 300 });
      m.steps.push(step0());
      m.current = m.steps.length - 1;
    }
    else if (a === "e-remove-step") {
      if (m.steps.length < 2) return {};
      m.steps.splice(m.current, 1);
      m.current = Math.min(m.current, m.steps.length - 1);
    }
    else if (a === "e-off") { s.on = false; setFx(s, ""); }
    else if (a === "e-color") { if (!s.on || !ownFx(fx(s, x), x)) setFx(s, ""); s.on = true; s.rgbw = colorOf(v); }
    else if (a === "e-rainbow") { if (s.on && fx(s, x) === "rainbow") setFx(s, ""); else { s.on = true; setFx(s, "rainbow"); s.rgbw = x.rainbow.slice(); } }
    else if (a === "e-fx") { if (!x.fx[v]) return {}; if (s.on && fx(s, x) === v) setFx(s, ""); else { s.on = true; setFx(s, v); } }
    else if (a === "e-clockauto") s.clock = String(v) === "1" ? 0 : s.clock || 30;
    else if (a === "e-day") m.days ^= 1 << Number(v);
    else if (a === "e-pick") return { pick: true };
    else if (a === "e-try") return { play: s };
    else if (a === "e-save") return body(m, x);
    else if (a === "e-cancel") return { close: true };
    else return null;
    return {};
  }
  // What is being typed, letter by letter: kept, and nothing is drawn again under the hands.
  function typed(k, value, m) {
    if (!m) return false;
    const n = Number(value) || 0;
    if (k === "e-name") m.name = String(value);
    else if (k === "e-seconds") m.step.timing.seconds = Math.max(0, Math.min(86400, Math.round(n)));
    else if (k === "e-fade") m.step.timing.fade_seconds = Math.max(0, Math.min(600, Math.round(n)));
    else if (k === "e-evname") m.step.timing.event = String(value);
    else if (k === "e-snooze") m.snoozeMinutes = Math.max(0, Math.min(60, Math.round(n)));
    else return false;
    return true;
  }
  function change(k, value, m, x) {
    if (!/^e-/.test(k || "") || !m) return null;
    const s = m.step, n = Number(value);
    if (typed(k, value, m)) return { draw: k === "e-snooze" };
    if (k === "e-b") s.b = n;
    else if (k === "e-hue") { if (!s.on || !ownFx(fx(s, x), x)) setFx(s, ""); s.on = true; s.rgbw = x.fromHue(n); }
    else if (k === "e-vol") s.vol = n;
    else if (k === "e-clock") s.clock = n;
    else if (k === "e-time") { const [h, mi] = String(value).split(":").map(Number); if (!isNaN(h) && !isNaN(mi)) { m.h = h; m.m = mi; } return { draw: false }; }
    // The light can go down only over a time the schedule has: drawn again when that comes or goes.
    else if (k === "e-minutes") { const had = !!m.minutes; m.minutes = n || 0; return { draw: had !== !!m.minutes }; }
    else if (k === "e-overlap") { m.waitIfPlaying = n === 1; return { draw: false }; }
    else if (k === "e-once") { m.once = n === 1; return { draw: false }; }
    // The sunrise switch is there only with a slow start.
    else if (k === "e-fadein") { const had = !!m.fadeIn; m.fadeIn = n || 0; return { draw: had !== !!m.fadeIn }; }
    else if (k === "e-fadeout") { m.fadeOut = n || 0; return { draw: false }; }
    else if (k === "e-soundin") { m.soundIn = n || 0; return { draw: false }; }
    else if (k === "e-top") { s.timing.tap = n || 0; return { draw: false }; }
    else if (k === "e-end") {
      const was = !!s.other;
      s.other = value === "other";
      if (s.other) Object.assign(s.timing, { end: TIMER, seconds: s.timing.end === TIMER && s.timing.seconds ? s.timing.seconds : 300 });
      else if (value === "hold") Object.assign(s.timing, { end: HOLD, seconds: 0 });
      else if (value === "track") Object.assign(s.timing, { end: TRACK, seconds: 0 });
      else Object.assign(s.timing, { end: TIMER, seconds: Math.max(1, Number(String(value).slice(1)) || 300) });
      return { draw: was || s.other };
    }
    else if (k === "e-copy") {
      const from = value === "" || !x.item ? null : x.item(Number(value));
      if (!from) return { draw: false };
      const c = open("ring", null, from);
      m.steps = c.steps; m.current = 0;
      if (!m.name) m.name = c.name;
    }
    else return null;
    return { draw: true };
  }
  return { STEPS, step0, open, sound, body, text, draw, press, typed, change };
})();
