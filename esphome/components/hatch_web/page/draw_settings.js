function health(s) {
  const h = s.health || {}, bad = [];
  if (h.card) bad.push("The card with the sounds isn't working: sounds from it won't play.");
  if (h.amp) bad.push("The speaker's amplifier didn't switch on: sound may be silent.");
  if (h.stuck) bad.push("The sound player is stuck: new sounds are refused until a restart.");
  if (h.reconnecting) bad.push("A stream broke off and the Hatch is asking for the rest.");
  return `${bad.length ? bad.map((b) => `<div class="warn bad">${esc(b)}</div>`).join("") : '<p class="hint flat">No problems reported.</p>'}
    <dl class="kv">${h.restart ? `<dt>Last start</dt><dd>${esc(h.restart)}</dd>` : ""}${h.starts != null ? `<dt>Starts</dt><dd>${h.starts}</dd>` : ""}</dl>`;
}
async function loadRecent() { try { S.recent = await get("/api/recent"); } catch (e) { say("Can't reach the Hatch"); } render(); }
function recentList() {
  const r = S.recent; if (!r) return "";
  if (!r.recent.length) return '<p class="hint flat">Nothing yet since the Hatch started.</p>';
  const when = (x) => x.at ? new Date(x.at * 1000).toLocaleString([], { weekday: "short", hour: "numeric", minute: "2-digit" })
    : `${Math.max(0, Math.round((r.up - x.up) / 60))} min ago`;
  return `<ul class="recent">${r.recent.map((x) => `<li><b>${esc(x.what.replace(/^Played (.+)$/, (m, f) => `Played ${stemTitle(f)}`))}</b><small>${esc(x.who)} · ${esc(when(x))}</small></li>`).join("")}</ul>`;
}
function more() {
  const s = S.s, t = s.time, z = zoneName(t), mine = browserZone(), c = s.local_controls;
  const pw = powerOf(s), power = pw ? pw.text : "Plugged in";
  return `<div class="title"><h2>Settings</h2></div>
    ${s.setup ? `<section><label class="field">Home Wi-Fi name<input type="text" id="setup-ssid" maxlength="32" autocomplete="off"></label>
      <label class="field">Home Wi-Fi password<input type="password" id="setup-password" maxlength="63" autocomplete="new-password"></label>
      <button class="primary" data-a="wifi-setup">Join home Wi-Fi</button></section>` : ""}
    ${s.browser_password ? `<section><div class="line"><span class="two">Page password<small>${s.has_password ? "Sign in as hatch" : "None"}</small></span><button class="small" data-a="password-open">${s.has_password ? "Change" : "Set"}</button>${s.has_password && !s.first_login ? '<button class="small" data-a="password-clear">Remove</button>' : ""}</div></section>` : ""}
    ${s.update ? `<section><div class="line"><span class="two">Firmware<small>${esc(s.update.current)}${s.update.state === 2 ? ` · ${esc(s.update.latest)} is ${s.update.older ? "older" : "ready"}` : s.update.state === 1 ? " · up to date" : s.update.state === 3 ? " · installing" : s.update.state === 4 ? " · couldn't check" : ""}${s.update.refused ? `<br>${esc(s.update.refused)}` : ""}${s.update.unchecked ? "<br>Updates are not signature-checked" : ""}</small></span>${s.update.state === 3 ? `<span class="val">${s.update.progress != null ? s.update.progress + "%" : "…"}</span>` : s.update.state === 2 ? (s.update.older ? '<button class="small" data-a="fw-older">Install this older version</button>' : '<button class="small on" data-a="fw-install">Update</button>') : '<button class="small" data-a="fw-check">Check</button>'}</div>${s.update.auto != null ? `<div class="line"><span class="two">Update automatically<small>2 AM</small></span>${toggle("fw-auto", s.update.auto, "Update automatically")}</div>` : ""}${s.update.address != null ? `<label class="field">Update address<input type="url" maxlength="200" data-k="fw-address" value="${esc(s.update.address)}" placeholder="Built in" autocomplete="off" autocapitalize="off" spellcheck="false"></label>` : ""}</section>` : ""}
    ${s.travel ? `<section><div class="line"><span class="two">Travel mode<small>Wi-Fi off</small></span>${toggle("travel", s.travel.on, "Travel mode")}</div></section>` : ""}
    ${s.browser_password && !s.first_login && !s.ha ? '<section><div class="line"><span class="two">Start over<small>Forget everything and set up again</small></span><button class="small" data-a="startover">Start over</button></div></section>' : ""}
    <section><label class="field">This Hatch's name<input type="text" ${labelMax()} data-k="label" value="${esc(s.label)}" placeholder="${esc(s.name)}"></label>
      <label class="field">Timezone<select data-k="zone"><option value="">${esc(z)}</option>${t.zone_from === "page" ? `<option value="@auto">Automatic${t.ha ? ` (Home Assistant: ${esc(zoneNamed(t.ha))})` : s.ha ? " (Home Assistant)" : ""}</option>` : ""}${ZONES.filter((x) => x[0] !== z).map((x, i) => `<option value="${esc(x[0])}">${esc(x[0])}</option>`).join("")}</select></label>
      <p class="hint flat" id="zone-from">${ZONE_FROM[t.zone_from] || ""}${t.zone_from === "page" && t.ha ? ` · Home Assistant: ${esc(zoneNamed(t.ha))}` : ""}</p>
      ${mine && mine[0] !== z ? `<button class="ghost wide" data-a="zonehere">Use this phone's: ${esc(mine[0])}</button>` : ""}
      <p class="hint flat">${s.time.valid ? `The Hatch's clock says ${c.clock_24h ? minuteText(s.time.h * 60 + s.time.m) : fmtTime(s.time.h, s.time.m)}, ${DAY_NAMES[(s.time.dow + 6) % 7]}.` : "The Hatch doesn't know the time yet."}</p>
      ${s.time.valid ? "" : '<button class="ghost wide" data-a="timehere">Set time from this phone</button>'}</section>
    <section><div class="line"><span class="two">Child Lock<small>${s.lock && !c.manual_lock ? "Locked by an automatic rule." : "The dedicated night-light button still works."}</small></span>${toggle("lock", c.manual_lock, "Manual Child Lock")}</div>
      <div class="line"><span class="two">Show the clock</span>${toggle("showclock", s.clock.show, "Show the clock")}</div>
      ${s.clock.show || s.clock.text === undefined ? "" : `<label class="field">Text shown instead of the time<input type="text" maxlength="128" data-k="clocktext" value="${esc(s.clock.text)}" placeholder="e.g. SLEEP"></label>`}
      <div class="line"><span class="two">Wake-up alarms<small>Pause or resume schedules marked as alarms.</small></span>${toggle("alarms", c.alarms_enabled, "Wake-up alarms")}</div>
      <div class="line"><span class="two">Clock and Child Lock rules</span><button class="small" data-a="controls">Configure</button></div>
      <div class="line"><span class="two">Night-light button<small>Turn the light on the way that button should have it, then tap Save.</small></span><button class="small" data-a="night">Save</button></div>
      <div class="line"><span class="two">Sounds on the card<small>${S.files ? `${S.files.length} read` : "Not read yet"}</small></span><button class="small" data-a="readfiles" data-v="1">${S.reading ? "Reading…" : "Read again"}</button></div>
      <div class="lbl">Loudest volume</div><div class="row">${I.vol}<input type="range" min="10" max="100" step="5" value="${held("loudest", s.loudest)}" style="--p:${held("loudest", s.loudest)}%" data-k="loudest" aria-label="Loudest volume"><span class="val">${held("loudest", s.loudest)}%</span></div>
      </section>
    <h3 class="sec">Health</h3>
    <section>${health(s)}</section>
    <h3 class="sec">Recent</h3>
    <section>${recentList()}<button class="ghost wide" data-a="recent">${S.recent ? "Refresh" : "Show what happened lately"}</button></section>
    <h3 class="sec">About</h3>
    <section><dl class="kv"><dt>Wi-Fi</dt><dd>${esc(s.wifi.ssid)} (${s.wifi.rssi} dBm)</dd><dt>Address</dt><dd>${esc(s.wifi.ip)}</dd><dt>Power</dt><dd>${power}</dd>
      <dt>Running for</dt><dd>${s.up >= 86400 ? `${Math.floor(s.up / 86400)} d ` : ""}${Math.floor((s.up % 86400) / 3600)} h ${Math.floor((s.up % 3600) / 60)} min</dd><dt>Firmware</dt><dd>${esc(s.fw)}</dd>
      <dt>Home Assistant</dt><dd>${s.ha ? "Connected" : "Not connected"}</dd>${S.about?.update_password_in_ha ? "<dt>Update password</dt><dd>Shown in Home Assistant</dd>" : ""}</dl></section>
    <button class="ghost wide" data-a="address">Show this address on the Hatch's clock</button>
    <button class="ghost wide danger" data-a="restart">Restart the Hatch</button>`;
}
const minuteText = (minute) => `${String(Math.floor(minute / 60)).padStart(2, "0")}:${String(minute % 60).padStart(2, "0")}`;
function controlsEditor() {
  const c = S.controls;
  const rule = (key, title, modes) => {
    const r = c[key];
    return `<section><label class="field">${title}<select data-k="${key}-mode">${modes.map((label, i) => `<option value="${i}" ${i === r.mode ? "selected" : ""}>${label}</option>`).join("")}</select></label>
      ${r.mode === 1 ? `<div class="field">Days the window starts<div class="days">${DAYS.map((label, d) => `<button class="day ${r.days & (1 << d) ? "sel" : ""}" data-a="rule-day" data-rule="${key}" data-v="${d}" aria-label="${DAY_NAMES[d]}" aria-pressed="${!!(r.days & (1 << d))}">${label}</button>`).join("")}</div></div>
      <label class="field">From<input type="time" data-k="${key}-start" value="${minuteText(r.start)}"></label>
      <label class="field">Until<input type="time" data-k="${key}-end" value="${minuteText(r.end)}"></label>` : ""}</section>`;
  };
  return `<section><label class="field">Clock format<select data-k="clock-format"><option value="0" ${!c.clock_24h ? "selected" : ""}>12-hour</option><option value="1" ${c.clock_24h ? "selected" : ""}>24-hour</option></select></label></section>
    ${rule("clock", "Clock visibility", ["Always show when enabled", "During a scheduled window", "While light or sound is active", "While light and sound are off"])}
    ${rule("child_lock", "Automatic Child Lock", ["Off", "During a scheduled window", "While light or sound is active"])}`;
}
