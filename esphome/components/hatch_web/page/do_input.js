// While a slider moves: the number beside it and its filled part. The Hatch is told when it is let go (and a few
// times a second on the way, for the light and the volume, which should follow the finger).
let sent = 0;
function input(ev) {
  const el = ev.target, k = el.dataset.k, e = S.edit;
  if (el.type === "range") {
    const min = Number(el.min) || 0, max = Number(el.max) || 100, n = Number(el.value);
    el.style.setProperty("--p", `${((n - min) / (max - min)) * 100}%`);
    if (el.classList.contains("hue")) el.style.setProperty("--h", `hsl(${n} 100% 55%)`);
    const val = el.parentNode.querySelector(".val"), pos = el.parentNode.querySelector(".pos");
    if (val) val.textContent = `${n}%`;
    if (pos) pos.textContent = fmtClock(n);
    if ((k === "vol" || k === "l-b" || k === "l-hue") && Date.now() - sent > 250) { sent = Date.now(); change(ev, true); }
  }
  if (k === "q") { S.q = el.value; render(); }
  if (k === "ask" && S.ask) S.ask.input = el.value;
  if (k === "e-name") e.name = el.value;
  if (k === "e-seconds") e.step.timing.seconds = el.valueAsNumber || 0;
  if (k === "e-fade") e.step.timing.fade_seconds = el.valueAsNumber || 0;
  if (k === "e-snooze") e.snoozeMinutes = el.valueAsNumber || 0;
}
function change(ev, moving) {
  const el = ev.target, k = el.dataset.k, e = S.edit, n = Number(el.value);
  if (k === "vol") act("vol", { v: n }, true, pathGuess("sound.vol", n));
  else if (k === "l-b") light({ b: n });
  else if (k === "l-hue") light({ on: true, rgbw: hueToRgbw(n), ...fxBody(S.s.light.on ? S.s.light : {}) });
  else if (k === "kb") { hold("kb", n); act("clock", { b: n }); }
  else if (k === "seek") { hold("seek", n); act("seek", { pos: n, dur: S.s.sound.dur || 0 }); }
  else if (k === "fw-address") act("update_address", { url: el.value.trim() }).then((ok) => ok && say("Saved"));
  else if (k === "label") act("label", { text: el.value.trim() }).then((ok) => ok && say("Saved"));
  else if (k === "clocktext") act("clock", { text: el.value }, false, pathGuess("clock.text", el.value)).then((ok) => ok && say("Saved"));
  else if (k === "zone" && el.value === "@auto") act("zone_auto").then((ok) => ok && say("Timezone automatic"));
  else if (k === "zone") { const z = ZONES.find((x) => x[0] === el.value); if (z) act("zone", zoneBody(z)).then((ok) => ok && say("Timezone set")); }
  else if (k === "e-b") e.step.b = n;
  else if (k === "e-hue") { if (!e.step.on || !ownFx(fx(e.step))) setFx(e.step, ""); e.step.on = true; e.step.rgbw = hueToRgbw(n); }
  else if (k === "e-vol") e.step.vol = n;
  else if (k === "e-clock") e.step.clock = n;
  else if (k === "e-time") { const [h, m] = el.value.split(":").map(Number); if (!isNaN(h) && !isNaN(m)) { e.h = h; e.m = m; } }
  else if (k === "e-minutes") e.minutes = n;
  else if (k === "e-overlap") e.waitIfPlaying = n === 1;
  else if (k === "e-once") e.once = n === 1;
  else if (k === "e-fadein") {
    // The sunrise switch is there only with a slow start: drawn again when that comes or goes.
    const had = !!e.fadeIn;
    e.fadeIn = n;
    if (had !== !!n) { el.blur(); render(); }
  }
  else if (k === "e-fadeout") e.fadeOut = n;
  else if (k === "e-soundin") e.soundIn = n;
  else if (k === "l-depth") { hold("depth", n); act("light_depth", { v: n }); }
  else if (k === "loudest") { hold("loudest", n); act("loudest", { v: n }).then((ok) => ok && say("Saved")); }
  else if (k === "e-top") e.step.timing.tap = n;
  else if (k === "e-end") {
    Object.assign(e.step.timing, { end: n, seconds: n === 1 ? 300 : 0 });
    el.blur();
    render();
  }
  else if (S.controls && k) {
    const [key, field] = k.split("-");
    if (k === "clock-format") S.controls.clock_24h = n === 1;
    else if (S.controls[key] && field === "mode") {
      const r = S.controls[key];
      r.mode = n;
      if (n === 1 && r.start === r.end) { r.start = 19 * 60; r.end = 7 * 60; }
      el.blur();
      render();
    } else if (S.controls[key] && (field === "start" || field === "end") && el.value) {
      const [h, m] = el.value.split(":").map(Number);
      S.controls[key][field] = h * 60 + m;
    }
  }
  // Only a slider changes what is drawn around it. A text box, a time or a list shows its own new value, and drawing
  // here would take the page from under a tap that is just landing (leaving a text box fires this).
  if (!moving && el.type === "range") render();
}
