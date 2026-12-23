function playUri(uri) { store.set("hatch-last", uri); return act("sound", { uri }, false, soundGuess(uri)); }
function openEdit(kind, i, from) {
  S.edit = EDITOR.open(kind, i, from, { rev: S.items ? S.items.rev : null, day: S.day });
  S.menu = null; S.pick = null;
}
async function save() {
  const r = EDITOR.body(S.edit, editorPlace());
  if (r.say) return say(r.say);
  const { op, ...body } = r.ask;
  if (await act(op, body)) { S.edit = null; say("Saved"); }
}
async function tryStep() {
  const s = S.edit.step;
  await act("light", s.on ? { on: true, rgbw: s.rgbw, b: s.b, rainbow: fx(s) === "rainbow", effect: fx(s) || "none" } : { on: false }, true);
  if (s.uri) await act("sound", { uri: s.uri, vol: s.vol }); else await act("stop", {});
  say("Playing this on the Hatch");
}
async function click(ev) {
  const el = ev.target.closest("[data-a]");
  if (!el) return;
  // A text box that still has the keyboard gives it up, so the page can be drawn again (and what was typed is kept).
  const typed = document.activeElement;
  if (typed && typed !== el && /^(INPUT|SELECT)$/.test(typed.tagName) && typed.type !== "range") typed.blur();
  const a = el.dataset.a, v = el.dataset.v, i = el.dataset.i == null ? null : Number(el.dataset.i), e = S.edit, it = S.items;
  // The lists the tapped place is in (a question may be asked before the request goes, and the lists read anew meanwhile).
  const rev = it ? it.rev : undefined;
  const keep = a === "menu";
  if (a === "started") { store.set(`hatch-started:${S.s.name}`, 1); render(); return; }
  if (a === "tab") { S.tab = v; S.set = ""; BUTTONS.fresh(S.bw); S.timer = false; S.q = ""; if (v === "play") openSounds(); }
  else if (a === "nowgo") { const snd = soundNow(), lit = S.s.light.on; if ((lit || snd) && (ev.target.closest(".lamp") || !snd)) S.lib = "light"; else if (snd) S.lib = "sound"; S.tab = "play"; S.timer = false; openSounds(); }
  else if (a === "lib") S.lib = v;
  else if (a === "day") S.day = Number(v);
  else if (a === "menu") S.menu = S.menu === v ? null : v;
  else if (a === "kind") { S.kind = v === "star" ? v : Number(v); S.q = ""; }
  else if (a === "star") {
    const stars = soundStars();
    if (!stars.delete(v)) stars.add(v);
    store.set(starsKey(), [...stars]);
  }
  else if (a === "timerui") S.timer = !S.timer;
  else if (a === "timer") { S.timer = false; if (await act("timer", { minutes: Number(v) })) say(Number(v) ? `Turning off in ${Number(v)} min` : "Timer cancelled"); }
  else if (a === "off") act("off", {}, false, both(lightGuess({ on: false }), soundGuess(""), pathGuess("step", -1)));
  else if (a === "nextstep") act("next_step", {});
  else if (a === "snooze") { if (await act("snooze", {})) say("Alarm snoozed"); }
  else if (a === "endalarm") { if (await act("off", {})) say("Alarm ended"); }
  else if (a === "play") act("play", { i }, false, itemGuess(it.ring[i], i));
  else if (a === "playsched") act("play_sched", { i }, false, itemGuess(it.scheds.find((x) => x.i === i)));
  else if (a === "pause" || a === "resume") act(a, {}, false, pathGuess("sound.state", a === "pause" ? "paused" : "playing"));
  else if (a === "playlast") playUri(store.get("hatch-last"));
  else if (a === "mute") act("mute", { on: !S.s.sound.muted }, false, pathGuess("sound.muted", !S.s.sound.muted));
  else if (a === "readfiles") readFiles(true);
  else if (a === "sound") { if (S.pick) { EDITOR.sound(e, v); S.pick = null; S.q = ""; } else playUri(v); }
  else if (a === "preview-to" && S.pick) S.preview.select(v);
  else if (a === "preview" && S.pick) {
    if (v === S.s.sound.uri && S.s.sound.state !== "idle" && S.preview.onSpeaker(v)) {
      S.preview.speakerKey = null;
      act("stop", {}, false, soundGuess(""));
    } else S.preview.play(v, v, entryOf(v).stream, (vol) => act("sound", { uri: v, vol }, false, soundGuess(v, vol)));
  }
  else if (a === "addrec") chooseRec();
  else if (a === "rec") startRec();
  else if (a === "recstop") stopRec();
  else if (a === "recname") {
    S.menu = null;
    const name = await ask({ title: "Rename", input: entryOf(v).name, ok: "Save" });
    if (name && name.trim() && name.trim() !== entryOf(v).name && await act("rec_rename", { path: v.slice(LIB.length), name: name.trim() })) await readRecs();
  }
  else if (a === "recdel") {
    S.menu = null;
    if (await ask({ title: `Delete "${entryOf(v).name}"?`, ok: "Delete", danger: true }) && await act("rec_delete", { path: v.slice(LIB.length) })) { await readRecs(); say("Deleted"); }
  }
  else if (a === "picknone") {
    EDITOR.sound(e, "");
    S.pick = null; S.q = "";
  }
  else if (a === "pickback") { S.pick = null; S.q = ""; }
  else if (a === "l-off") light({ on: false });
  else if (a === "l-color") light({ on: true, rgbw: v.split(",").map(Number), ...fxBody(S.s.light.on ? S.s.light : {}) });
  // An effect that is on is tapped off again: the light stays on in its color.
  else if (a === "l-rainbow") light(S.s.light.on && fx(S.s.light) === "rainbow" ? { on: true, effect: "none", rainbow: false } : { on: true, rainbow: true });
  else if (a === "l-fx" && FX[v]) light(S.s.light.on && fx(S.s.light) === v ? { on: true, effect: "none", rainbow: false } : { on: true, effect: v });
  else if (a === "moretime") { S.timer = false; if (await act("more_time", { minutes: Number(v) || 15 })) say(`${Number(v) || 15} more minutes`); }
  else if (a === "startnext") { if (await act("start_next", {})) say("Started. It ends when it would have ended anyway."); }
  else if (a === "clockon") act("clock", { on: !S.s.clock.on }, false, pathGuess("clock.on", !S.s.clock.on));
  else if (a === "sendtext") { const t = (S.msg || "").trim(); if (t && (await act("scroll", { text: t }))) { S.msg = ""; render(); } }
  else if (a === "loopsounds") act("loop", { on: !S.s.sound.loop }, false, pathGuess("sound.loop", !S.s.sound.loop));
  else if (a === "showclock") act("clock", { show: !S.s.clock.show }, false, pathGuess("clock.show", !S.s.clock.show));
  else if (a === "clockauto") { const follow = v == null ? !S.s.clock.follow : v === "1"; if (follow !== !!S.s.clock.follow) act("clock", follow ? { follow: true } : { b: S.s.clock.b }, false, pathGuess("clock.follow", follow)); }
  else if (a === "alarms") act("alarms", { on: !S.s.local_controls.alarms_enabled }, false, pathGuess("local_controls.alarms_enabled", !S.s.local_controls.alarms_enabled));
  else if (a === "spoken") act("spoken", { on: !S.s.spoken }, false, pathGuess("spoken", !S.s.spoken));
  else if (a === "clock24") {
    const { clock_24h, clock, child_lock } = S.s.local_controls;
    act("local_controls", { clock_24h: !clock_24h, clock, child_lock }, false, pathGuess("local_controls.clock_24h", !clock_24h));
  }
  else if (a === "stock-read") { stockLoad(); return; }
  else if (a === "stock-add") { await stockAdd(Number(v)); return; }
  else if (a === "stock-sched") { await stockAddSched(Number(v)); return; }
  else if (a === "stock-go") { S.tab = "more"; S.set = "sound"; stockLoad(); return; }
  else if (/^b-/.test(a)) { const r = BUTTONS.press(a, v, el.dataset.f, S.s, S.bw, buttonsPlace()); if (r) await buttonsDo(r); }
  else if (a === "set") { S.set = v; BUTTONS.fresh(S.bw); if (v === "recent") loadRecent(); }
  else if (a === "address") { if (await act("address", {})) say("Look at the Hatch's clock"); }
  else if (a === "zonehere") { const z = browserZone(); if (z && await act("zone", zoneBody(z))) say("Timezone set"); }
  else if (a === "timehere") {
    if (await act("set_time", { epoch: Math.floor(Date.now() / 1000) })) say("Clock set from this phone");
  }
  else if (a === "network-open") S.networkForm = true;
  else if (a === "network-cancel" && !S.networkBusy) { S.networkForm = false; S.networkTarget = ""; }
  else if (a === "password-open") S.passwordForm = true;
  else if (a === "fw-auto") act("update_auto", { on: !S.s.update.auto });
  else if (a === "fw-early") act("update_early", { on: !S.s.update.early }, false, pathGuess("update.early", !S.s.update.early));
  else if (a === "fw-check") { if (await act("update_check", {}, true)) { say("Checking…"); setTimeout(poll, 4000); setTimeout(poll, 9000); } }
  else if (a === "fw-install") { if (await ask({ title: `Update to ${S.s.update.latest}?`, text: "The Hatch restarts when it is done.", ok: "Update" })) { if (await act("update_install", {})) say("Updating"); } }
  else if (a === "archui") S.showArch = !S.showArch;
  else if (a === "fw-older") {
    const version = S.s.update.latest;
    if (await ask({ title: "Install this older version?", text: version, ok: "Install" })) {
      if (await act("update_install", { older: true, version })) say("Installing");
    }
  }
  else if (a === "travel" && !S.s.travel.on) { if (await ask({ title: "Turn on travel mode?", text: "The Hatch leaves the Wi-Fi. Hold its bottom button for 3 seconds to bring it back.", ok: "Turn on" })) { if (await act("travel", { on: true })) say("Travel mode on"); } }
  else if (a === "travel" || a === "travel-off") { if (await act("travel", { on: false })) say("Travel mode off"); }
  else if (a === "startover") { if (await ask({ title: "Start over?", text: "The Hatch forgets its Wi-Fi, name, touch ring and schedules.", ok: "Start over", danger: true })) { if (await act("start_over", {})) say("Starting over"); } }
  else if (a === "password-clear") { if (await act("browser_password_clear", {})) say("Page password removed"); }
  else if (a === "skipsetup") S.skipSetup = true;
  else if (a === "copyaddr") S.copied = copyText(`http://${S.setupName}.local/`);
  else if (a === "picknet") S.pickNet = v;
  else if (a === "showpw") S.showPw = !S.showPw;
  else if (a === "rescan") { if (await act("wifi_scan", {}, true)) { say("Looking…"); setTimeout(poll, 3500); } }
  else if (a === "password-cancel") S.passwordForm = false;
  else if (a === "password-reload") location.reload();
  else if (a === "wifi-setup") {
    const ssid = $("#setup-ssid"), password = $("#setup-password");
    if (ssid && password && await act("wifi_setup", { ssid: ssid.value, password: password.value })) {
      password.value = "";
      say("The Hatch is joining your Wi-Fi. Check its clock for the new address.");
    }
  }
  else if (a === "restart") { if (await ask({ title: "Restart this Hatch?", text: "Light and sound stop for about fifteen seconds.", ok: "Restart", danger: true })) { await act("restart", {}); say("Restarting…"); } }
  else if (a === "addring") { if (it.room <= 0) say("The touch ring is full"); else openEdit("ring", null); }
  else if (a === "editring") openEdit("ring", i, it.ring[i]);
  else if (a === "move") act("ring_move", { i, to: Number(v), rev });
  else if (a === "delring") { if (await ask({ title: `Remove "${it.ring[i].name || `item ${i + 1}`}" from the touch ring?`, ok: "Remove", danger: true })) act("ring_delete", { i, rev }); }
  else if (a === "ringtosched") { if (!it.sched_room) say("There is no room for another schedule"); else { openEdit("sched", null, { ...it.ring[i], h: 19, m: 0, days: 127 }); S.tab = "sched"; } }
  else if (a === "addsched") { if (!it.sched_room) say("There is no room for another schedule"); else openEdit("sched", null); }
  else if (a === "editsched") openEdit("sched", i, it.scheds.find((x) => x.i === i));
  else if (a === "dupsched") {
    const source = it.scheds.find((x) => x.i === i);
    if (!it.sched_room) say("No room for another one");
    else if (source) openEdit("sched", null, { ...source, name: `${source.name} copy`, enabled: true });
  }
  else if (a === "schedon") act("sched_on", { i, on: v === "1", rev }, false, listGuess((l) => { l.scheds.find((x) => x.i === i).enabled = v === "1"; }));
  else if (a === "schedskip") act("sched_skip", { i, times: Number(v), rev }, false, listGuess((l) => { l.scheds.find((x) => x.i === i).skip = Number(v); })).then((ok) => ok && say(v === "1" ? "It will skip its next run" : "It runs as usual"));
  else if (a === "recent") loadRecent();
  else if (a === "delsched") { const x = it.scheds.find((y) => y.i === i); if (await ask({ title: `Delete "${x.name || "this schedule"}"?`, ok: "Delete", danger: true })) act("sched_delete", { i, rev }); }
  else if (/^e-/.test(a)) {
    // The editor's presses (editor.js says what follows from one).
    const r = EDITOR.press(a, v, e, editorPlace());
    if (!r) return;
    if (r.pick) {
      S.preview = new SoundPreview(S.s.sound.muted ? 0 : S.s.sound.vol, readPreview, render, say);
      S.pick = true; S.q = ""; openSounds();
    }
    else if (r.play) tryStep();
    else if (r.say) return say(r.say);
    else if (r.ask) await save();
    else if (r.close) { S.edit = null; S.pick = null; }
  }
  else if (a === "ask-yes" || a === "ask-no") { const q = S.ask; S.ask = null; if (q) q.res(a === "ask-yes" && (q.input == null ? true : q.input)); }
  if (!keep) S.menu = null;
  render();
}
