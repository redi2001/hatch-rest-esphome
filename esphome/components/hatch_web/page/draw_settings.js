function health(s) {
  const h = s.health || {}, bad = [];
  if (h.card) bad.push("The card with the sounds isn't working: sounds from it won't play.");
  if (h.amp) bad.push("The speaker's amplifier didn't switch on: sound may be silent.");
  if (h.stuck) bad.push("The sound player is stuck: new sounds are refused until a restart.");
  if (h.reconnecting) bad.push("A stream broke off and the Hatch is asking for the rest.");
  return `${bad.length ? bad.map((b) => `<div class="warn bad">${esc(b)}</div>`).join("") : '<p class="hint flat">No problems reported.</p>'}
    <dl class="kv">${h.restart ? `<dt>Last start</dt><dd>${esc(h.restart)}</dd>` : ""}${h.starts != null ? `<dt>Times started</dt><dd>${h.starts}</dd>` : ""}</dl>`;
}
async function loadRecent() { try { S.recent = await get("/api/recent"); } catch (e) { say("Can't reach the Hatch"); } render(); }

// Settings: a short list, each line with what it is set to now; a tap opens that group on a screen of its own.
const SETS = { clock: "Clock", lock: BUTTONS.TITLES.lock[0], sound: "Sound", updates: "Updates", wifi: "Wi-Fi", about: "About", recent: "Recent" };
// A screen under one of the groups: its title and the group it goes back to. (All of them are the Buttons screens',
// which buttons.js draws: the same file the Home Assistant card draws them from.)
const SUBS = Object.fromEntries(Object.entries(BUTTONS.TITLES).filter(([, t]) => t[1]));
// What the page has of its own for those screens.
const buttonsPlace = () => ({ a: "data-a", lit: !!S.s.light.on, colors: D.colors, css: cssColor, hue: rgbwToHue, fromHue: hueToRgbw,
  level: (v, k) => `<div class="row last">${I.sun}${range(`data-k="${k}" aria-label="Brightness"`, v)}<span class="val">${v}%</span></div>` });
// What follows from a press on one of them (see buttons.js, press()).
async function buttonsDo(r) {
  if (!r.ask) { if (r.say) say(r.say); return; }
  const { op, ...body } = r.ask;
  if (!(await act(op, body, false, r.guess ? { apply: r.guess, done: r.seen || (() => false) } : undefined))) return;
  if (r.done) r.done();
  if (r.go != null && BUTTONS.TITLES[S.set]) S.set = r.go;
  if (r.say) say(r.say);
}
function more() {
  const s = S.s, t = s.time, c = s.local_controls, u = s.update;
  const pw = powerOf(s), power = pw ? pw.text : "Plugged in";
  if (S.set === "clock") return `<section><div class="line"><span class="two">Show the time</span>${toggle("showclock", s.clock.show, "Show the clock")}</div>
      ${s.clock.show || s.clock.text === undefined ? "" : `<label class="field">Text instead of the time<input type="text" maxlength="128" data-k="clocktext" value="${esc(s.clock.text)}" placeholder="e.g. SLEEP"></label>`}
      <div class="line"><span class="two">24-hour</span>${toggle("clock24", c.clock_24h, "24-hour time")}</div>
      ${s.clock.on === undefined ? "" : `<div class="line"><span class="two">Display on</span>${toggle("clockon", s.clock.on, "Display on")}</div>`}
      <div class="line"><input id="msg" type="text" maxlength="64" data-k="msg" value="${esc(S.msg || "")}" placeholder="Scroll a message once" aria-label="Message to scroll once"><button class="small" data-a="sendtext">Send</button></div>
      <div class="line"><span class="two">When it shows<small>${BUTTONS.CLOCK[c.clock.mode] || ""}</small></span><button class="small" data-a="set" data-v="clockrule">Change</button></div>
      ${zoneFields(t, c.clock_24h, s.ha, "data-a")}</section>`;
  if (BUTTONS.TITLES[S.set]) return BUTTONS.draw(S.set, s, S.bw, buttonsPlace());
  if (S.set === "sound") entries();
  if (S.set === "sound") return `<section><div class="lbl">Loudest volume</div><div class="row">${I.vol}<input type="range" min="10" max="100" step="5" value="${held("loudest", s.loudest)}" style="--p:${held("loudest", s.loudest)}%" data-k="loudest" aria-label="Loudest volume"><span class="val">${held("loudest", s.loudest)}%</span></div>
      <div class="line"><span class="two">Wake-up alarms<small>${c.alarms_enabled ? "On" : "Paused"}</small></span>${toggle("alarms", c.alarms_enabled, "Wake-up alarms")}</div>
      ${s.spoken !== undefined ? `<div class="line"><span class="two">Spoken messages<small>${s.spoken ? "On" : "Off"}</small></span>${toggle("spoken", s.spoken, "Spoken messages")}</div>` : ""}
      <div class="line"><span class="two">Sounds on the card<small>${S.files ? `${S.files.length + (S.recs || []).length} read` : "Not read yet"}</small></span><button class="small" data-a="readfiles" data-v="1">${S.reading ? "Reading…" : "Refresh"}</button></div>
      ${stockLines()}
      <div class="line"><span class="two">Loop sounds</span>${toggle("loopsounds", s.sound.loop, "Loop sounds")}</div>
      ${archiveLine(archived, S.showArch, "data-a", esc)}</section>`;
  if (S.set === "updates" && u) return `<section><div class="line"><span class="two">Firmware<small>${esc(s.update.current)}${s.update.state === 2 ? ` · ${esc(s.update.latest)} is ${s.update.older ? "older" : "ready"}` : s.update.state === 1 ? " · up to date" : s.update.state === 3 ? " · installing" : s.update.state === 4 ? " · couldn't check" : ""}${u.trial_text ? `<br>${esc(u.trial_text)}` : u.trial ? "<br>on trial" : ""}${s.update.refused ? `<br>${esc(s.update.refused)}` : ""}${s.update.unchecked ? "<br>Updates are not signature-checked" : ""}</small></span>${s.update.state === 3 ? `<span class="val">${s.update.progress != null ? s.update.progress + "%" : "…"}</span>` : s.update.state === 2 ? (s.update.older ? '<button class="small" data-a="fw-older">Install this older version</button>' : '<button class="small on" data-a="fw-install">Update</button>') : '<button class="small" data-a="fw-check">Check</button>'}</div>${s.update.auto != null ? `<div class="line"><span class="two">Update automatically<small>2 AM</small></span>${toggle("fw-auto", s.update.auto, "Update automatically")}</div>` : ""}${s.update.early != null ? `<div class="line"><span class="two">New versions early</span>${toggle("fw-early", s.update.early, "New versions early")}</div>` : ""}${s.update.address != null ? `<label class="field">Update address<input type="url" maxlength="200" data-k="fw-address" value="${esc(s.update.address)}" placeholder="Built in" autocomplete="off" autocapitalize="off" spellcheck="false"></label>` : ""}</section>`;
  if (S.set === "wifi") return `<section><dl class="kv"><dt>Network</dt><dd>${esc(s.wifi.ssid)} (${s.wifi.rssi} dBm)</dd><dt>Address</dt><dd>${esc(s.wifi.ip)}</dd><dt>Home Assistant</dt><dd>${s.ha ? "Connected" : "Not connected"}</dd></dl>
      ${!s.setup && s.has_wifi ? '<button class="primary" data-a="network-open">Change network</button>' : ""}
      ${s.travel ? `<div class="line"><span class="two">Travel mode<small>Wi-Fi off</small></span>${toggle("travel", s.travel.on, "Travel mode")}</div>` : ""}
      <div class="line"><span class="two">Address on the Hatch's clock</span><button class="small" data-a="address">Show</button></div>
      ${s.browser_password ? `<div class="line"><span class="two">Page password<small>${s.has_password ? "Sign in as hatch" : "None"}</small></span><button class="small" data-a="password-open">${s.has_password ? "Change" : "Set"}</button>${s.has_password && !s.first_login ? '<button class="small" data-a="password-clear">Remove</button>' : ""}</div>` : ""}</section>`;
  if (S.set === "about") return `<section>${health(s)}<dl class="kv"><dt>Power</dt><dd>${power}</dd>${pw && pw.more ? `<dt>Charging</dt><dd>${pw.more}</dd>` : ""}
      <dt>Running for</dt><dd>${s.up >= 86400 ? `${Math.floor(s.up / 86400)} d ` : ""}${Math.floor((s.up % 86400) / 3600)} h ${Math.floor((s.up % 3600) / 60)} min</dd><dt>Firmware</dt><dd>${esc(s.fw)}</dd>
      ${s.power.fault === undefined ? "" : `<dt>Power fault</dt><dd>${s.power.fault ? "FAULT" : "None"}</dd>`}<dt>Wi-Fi signal</dt><dd>${Math.round(s.wifi.rssi) || "n/a"} dBm</dd>
      ${/^\d+\.\d+\.\d+\.\d+$/.test(s.wifi.ip) ? `<dt>Address</dt><dd><a href="http://${s.wifi.ip}/" target="_blank" rel="noopener">${s.wifi.ip}</a></dd>` : ""}${s.free > 0 ? `<dt>Memory free</dt><dd>${Math.round(s.free / 1024)} kB</dd>` : ""}</dl>
      ${s.travel ? `<div class="line"><span class="two">Travel mode</span>${toggle("travel", s.travel.on, "Travel mode")}</div>` : ""}
      ${S.about?.update_password_in_ha ? '<dl class="kv"><dt>Update password</dt><dd>Shown in Home Assistant</dd></dl>' : ""}</section>`;
  if (S.set === "recent") return recentSection(S.recent, stemTitle, "data-a");
  const h = s.health || {}, bad = ["card", "amp", "stuck", "reconnecting"].filter((k) => h[k]).length;
  const now = { clock: [c.clock_24h ? "24-hour" : "12-hour", (s.clock.on ?? s.clock.show) ? "On" : "Off"].join(" · "), lock: BUTTONS.summary(s),
    sound: `Loudest ${s.loudest}%${c.alarms_enabled ? "" : " · alarms paused"}`,
    updates: u ? `${u.current}${u.state === 2 ? ` · ${u.latest} is ${u.older ? "older" : "ready"}` : u.state === 1 ? " · up to date" : u.state === 3 ? " · installing" : u.state === 4 ? " · couldn't check" : ""}` : "",
    about: bad ? `${bad} ${bad === 1 ? "problem" : "problems"}` : power, recent: "" };
  const ICON = { clock: I.clock, lock: I.lock, sound: I.vol, updates: I.get, about: I.info, recent: I.list };
  return `<div class="title"><h2>Settings</h2></div>
    ${s.setup ? `<section><label class="field">Home Wi-Fi name<input type="text" id="setup-ssid" maxlength="32" autocomplete="off"></label>
      <label class="field">Home Wi-Fi password<input type="password" id="setup-password" maxlength="63" autocomplete="new-password"></label>
      <button class="primary" data-a="wifi-setup">Join home Wi-Fi</button></section>` : ""}
    <section class="navs"><label class="navrow name"><span class="ni">${I.pencil}</span><span>Name</span><input class="bare" type="text" ${labelMax()} data-k="label" value="${esc(s.label)}" placeholder="${esc(s.name)}" aria-label="This Hatch's name"></label>
      ${Object.keys(SETS).filter((k) => k !== "wifi" && (k !== "updates" || u)).map((k) => `<button class="navrow${k === "about" && bad ? " bad" : ""}" data-a="set" data-v="${k}"><span class="ni">${ICON[k]}</span><span class="two">${SETS[k]}${now[k] ? `<small>${esc(now[k])}</small>` : ""}</span>${I.go}</button>`).join("")}</section>
    <section><div class="line"><span class="two">Restart the Hatch</span><button class="small" data-a="restart">Restart</button></div>
      ${s.browser_password && !s.first_login && !s.ha ? '<div class="line"><span class="two">Start over<small>Forget everything and set up again</small></span><button class="small" data-a="startover">Start over</button></div>' : ""}</section>
    <section class="navs"><button class="navrow" data-a="set" data-v="wifi"><span class="ni">${I.wifi}</span><span class="two">Wi-Fi<small>${esc(s.travel && s.travel.on ? "Travel mode" : s.wifi.ssid)}</small></span>${I.go}</button></section>`;
}
const minuteText = (minute) => `${String(Math.floor(minute / 60)).padStart(2, "0")}:${String(minute % 60).padStart(2, "0")}`;
