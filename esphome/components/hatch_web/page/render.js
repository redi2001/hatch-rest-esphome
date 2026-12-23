function render() {
  if (!S.pick && S.preview) { S.preview.stop(); S.preview = null; }
  if (dragging || (down && Date.now() - downAt < 4000)) { waiting = true; return; }
  waiting = false;
  // On the Hatch's own Wi-Fi, a Hatch that has a home Wi-Fi takes nothing until its bottom button is pressed.
  if (S.s?.needs_button && !S.setupDone) {
    put(".top", "");
    put(".scroll", `<div class="hero"><span class="orb">${I.moon}</span><h2>${esc(S.s.label || S.s.name)}</h2><p>${S.s.travel?.on ? "Press the bottom button" : "Press the bottom button twice"}</p></div>`, "setup");
    put("#foot", "");
    put("#over", S.toast ? `<div class="toast" role="status">${esc(S.toast)}</div>` : "");
    return;
  }
  // On the Hatch's own Wi-Fi: one screen for what it needs to get onto the home Wi-Fi, saved in one go.
  // (In travel mode the Hatch's own Wi-Fi is how the page is reached: it opens as it does at home.)
  if (S.setupDone || S.s?.first_login || (S.s?.setup && !S.skipSetup && !S.s.travel?.on)) {
    const s = S.s || {}, nets = s.networks || [], first = !!s.first_login;
    put(".top", "");
    const old = $("#first-setup-form"), kept = {};
    if (old) for (const el of old.elements) if (el.name) kept[el.name] = el.value;
    if (S.pickNet === undefined) S.pickNet = nets.length ? nets[0].ssid : "";
    const bars = (r) => { const n = r > -55 ? 4 : r > -67 ? 3 : r > -78 ? 2 : 1; return `<svg class="bars" viewBox="0 0 20 16" aria-hidden="true">${[0, 1, 2, 3].map((i) => `<rect x="${i * 5}" y="${12 - i * 4}" width="3.4" height="${4 + i * 4}" rx="1" opacity="${i < n ? 1 : 0.22}"/>`).join("")}</svg>`; };
    put(".scroll", S.setupDone
      ? `<div class="hero"><span class="orb busy">${I.moon}</span><h2>Connecting</h2><p>${esc(S.setupDone)}</p></div>
          <section class="next"><p>Put this phone back on your Wi-Fi, then open</p>
          <a class="primary" href="http://${esc(S.setupName)}.local/">${esc(S.setupName)}.local</a>
          <div class="links"><button data-a="copyaddr">${S.copied ? "Address copied" : "Copy address"}</button></div>
          ${S.copied ? "" : `<p class="addr">http://${esc(S.setupName)}.local/</p>`}
          <p class="hint flat">The Hatch says when it is connected and shows its address on the clock. If it can't join, its own Wi-Fi comes back.</p></section>`
      : `<div class="hero"><span class="orb">${I.moon}</span><h2>Set up your Hatch</h2></div>
        ${s.join_failed ? `<div class="warn bad"><span>Couldn't join <strong>${esc(s.join_failed)}</strong>. Check the password.</span></div>` : ""}
        <form id="first-setup-form" autocomplete="off" novalidate>
          <input type="hidden" name="pick" value="${esc(S.pickNet)}">
          <h3 class="sec">Wi-Fi</h3>
          <section class="nets">${nets.map((n) => `<button type="button" class="net ${S.pickNet === n.ssid ? "sel" : ""}" data-a="picknet" data-v="${esc(n.ssid)}" aria-pressed="${S.pickNet === n.ssid}"><span>${esc(n.ssid)}</span>${n.secure ? I.lock : ""}${bars(n.rssi)}</button>`).join("")}
            <button type="button" class="net ${S.pickNet === "" ? "sel" : ""}" data-a="picknet" data-v="" aria-pressed="${S.pickNet === ""}"><span>${nets.length ? "Other network" : "Enter the network's name"}</span></button></section>
          <label class="field" id="other-ssid" ${S.pickNet !== "" ? "hidden" : ""}>Home Wi-Fi name<input type="text" name="ssid" maxlength="32" autocapitalize="none" autocorrect="off" spellcheck="false"></label>
          <label class="field">Wi-Fi password<span class="pw"><input type="${S.showPw ? "text" : "password"}" name="wifi" maxlength="63" autocapitalize="none" autocorrect="off" spellcheck="false" autocomplete="off"><button type="button" class="eye" data-a="showpw" aria-label="Show the password" aria-pressed="${!!S.showPw}">${S.showPw ? "Hide" : "Show"}</button></span></label>
          <label class="field">Name (optional)<input type="text" name="label" ${labelMax()} placeholder="Nursery"></label>
          ${first ? `<label class="field">Password for this page<input type="text" name="password" minlength="8" maxlength="63" autocapitalize="none" autocorrect="off" spellcheck="false"></label>` : ""}
          <button class="primary" type="submit">Connect</button>
          <p class="hint" id="setup-status" role="status" data-own></p>
        </form>
        <div class="links"><button data-a="rescan">Look again</button>${first ? "" : '<button data-a="skipsetup">Use without Wi-Fi</button>'}</div>`, "setup");
    const form = $("#first-setup-form");
    if (form && old !== form) for (const el of form.elements) if (el.name && el.name !== "pick" && kept[el.name] != null) el.value = kept[el.name];
    put("#foot", "");
    put("#over", S.toast ? `<div class="toast" role="status">${esc(S.toast)}</div>` : "");
    return;
  }
  if (S.networkForm) {
    put(".top", `<span class="mark">${I.wifi}</span><h1>Change network</h1>`);
    put(".scroll", S.networkTarget
      ? `<section><h2>Trying ${esc(S.networkTarget)}</h2>
          <p>The Hatch will restart. Join the new Wi-Fi, then open the Hatch's page.</p>
          <a class="primary" href="http://${esc(hostName())}.local/">Open ${esc(hostName())}.local</a>
          <p>If the connection fails, the Hatch returns to its previous network in about a minute.</p>
          <button class="ghost" data-a="network-cancel">Done</button></section>`
      : `<section><form id="network-form" method="post" autocomplete="off">
          <label class="field">New Wi-Fi name<input name="ssid" type="text" required maxlength="32" autocapitalize="none" autocorrect="off" spellcheck="false"></label>
          <label class="field">Wi-Fi password<input name="password" type="password" autocomplete="new-password" minlength="8" maxlength="63" placeholder="Leave blank for an open network"></label>
          <p>Use a 2.4 GHz network. Press the two-arrows button underneath twice, then tap Connect within a minute.</p>
          <p>The Hatch will restart. If it can't join, it will return to the current network.</p>
          <p id="network-status" role="status" data-own></p>
          <button class="primary" type="submit">Connect</button>
          <button type="button" class="ghost" data-a="network-cancel">Cancel</button>
        </form></section>`, "network");
    put("#foot", ""); put("#over", "");
    return;
  }
  if (S.passwordSaved || S.passwordForm) {
    const first = false, pw = limits().password || {};
    put(".top", `<span class="mark">${I.moon}</span><h1>${first ? "Set browser password" : "Browser password"}</h1>`);
    put(".scroll", S.passwordSaved
      ? '<section><p>Password saved. Sign in again as <strong>hatch</strong> with your new password.</p><button class="primary" data-a="password-reload">Sign in again</button></section>'
      : `<section><form id="browser-password-form">
          <p>${esc(pw.rule || "")}</p>
          <label class="field">New browser password<input type="password" name="password" autocomplete="new-password" ${pw.min ? `minlength="${pw.min}" maxlength="${pw.max}"` : ""} required></label>
          <label class="field">Confirm password<input type="password" name="confirmation" autocomplete="new-password" ${pw.max ? `maxlength="${pw.max}"` : ""} required></label>
          <button class="primary" type="submit">Save password</button>
          ${first ? "" : '<button class="ghost" type="button" data-a="password-cancel">Cancel</button>'}
          <p class="hint" id="password-status" role="status" data-own></p>
        </form></section>`, "password");
    put("#foot", "");
    put("#over", "");
    return;
  }
  if (!S.s || !S.items) { put(".scroll", `<div class="empty">${S.offline ? "Can't reach the Hatch." : "Loading…"}</div>`); return; }
  const s = S.s, e = S.edit, set = !S.edit && !S.pick && S.tab === "more" && (SETS[S.set] || SUBS[S.set]) && (S.set !== "updates" || s.update) ? S.set : "", title = set ? SETS[set] || SUBS[set][0] : S.pick ? "Choose a sound" : e ? (e.kind === "ring" ? (e.i == null ? "New touch ring item" : "Edit touch ring item") : e.i == null ? "New schedule" : "Edit schedule") : s.label || s.name;
  const sub = e || S.pick, lit = s.light.on, active = lit || s.sound.state !== "idle", w = S.offline ? null : powerOf(s);
  put(".top", sub ? `<button class="nav" data-a="${S.pick ? "pickback" : "e-cancel"}" aria-label="Back">${I.back}</button><h1>${esc(title)}</h1>`
    : `${set ? `<button class="nav" data-a="set" data-v="${SUBS[set] ? SUBS[set][1] : ""}" aria-label="Back">${I.back}</button>` : `<button class="lampb" data-a="nowgo" aria-label="Light and sound">${lit ? `<span class="lamp lit" style="${lampCss(s.light)}"></span>` : `<span class="mark">${I.moon}</span>`}</button>`}
      <button class="tt now" data-a="nowgo"><h1>${esc(title)}</h1><small class="st">${esc(nowText())}</small></button>
      ${w ? `<span class="pwr${w.low ? " low" : ""}${w.chg ? " chg" : ""}" title="${w.text}" role="img" aria-label="${w.text}">${w.icon}</span>` : ""}${S.offline ? '<span class="dot bad" title="Not reachable"></span>' : ""}
      ${active && !S.offline ? `<button class="iconbtn ${S.timer || s.off_in ? "on" : ""}" data-a="timerui" aria-label="Turn off after a while" aria-expanded="${S.timer}">${I.timer}</button><button class="iconbtn pow" data-a="off" aria-label="Turn off" title="Turn off">${I.power}</button>` : ""}`);
  const view = S.pick ? "pick" : e ? "edit" : S.tab + (set ? "-" + set : "");
  put(".scroll", (e || S.pick ? "" : notes() + (S.tab === "play" && playSide() === "sound" ? "" : volRow())) + (S.pick ? picker() : e ? editor() : ({ sched, more }[S.tab] || play)()), view);
  put("#foot", S.pick ? `<footer><button class="ghost" data-a="pickback">${I.back}Back</button></footer>` : e ? `<footer><button class="ghost" data-a="e-cancel">Cancel</button><button class="primary" data-a="e-save">Save</button></footer>`
    : `<div class="tabs">${[["play", "Play", I.music], ["sched", "Schedule", I.cal], ["more", "Settings", I.cog]].map(([v, l, i]) => `<button class="${S.tab === v ? "on" : ""}" data-a="tab" data-v="${v}" aria-pressed="${S.tab === v}">${i}${l}</button>`).join("")}</div>`);
  put("#over", (S.toast ? `<div class="toast" role="status">${esc(S.toast)}</div>` : "") + (S.ask ? `<div class="sheet"><div><h2>${esc(S.ask.title)}</h2>${S.ask.text ? `<p>${esc(S.ask.text)}</p>` : ""}${S.ask.input == null ? "" : `<input class="search" type="text" data-k="ask" maxlength="48" value="${esc(S.ask.input)}" aria-label="${esc(S.ask.title)}">`}
    <button class="primary ${S.ask.danger ? "danger" : ""}" data-a="ask-yes">${esc(S.ask.ok)}</button><button class="ghost" data-a="ask-no">Cancel</button></div></div>` : ""));
  fitRows();
}
// Brings a part of the page to what it should show. A new screen is put in whole (and rises in once); the same screen
// read again is changed only where it differs, element by element (morph): what did not change stays the very same
// element, so nothing is drawn afresh, flashes, or loses its scroll, its focus or the text being typed in it.
let viewNow = "";
// A row that should show all of its chips: its letters go down half a pixel at a time until it does (to 11 px). The
// size is kept and drawn with the row, so a redraw changes nothing.
function fitRows() {
  for (const row of document.querySelectorAll(".kinds.fit")) {
    let f = S.kf || 13.5;
    while (row.scrollWidth > row.clientWidth + 1 && f > 11) { f -= 0.5; row.style.setProperty("--kf", `${f}px`); }
    S.kf = f;
  }
}
function put(sel, html, view) {
  const el = $(sel);
  if (lastHtml[sel] === html) return;
  lastHtml[sel] = html;
  if (view === undefined || view === viewNow) { morph(el, html); return; }
  el.innerHTML = html;
  // (The rise is for the moment a screen opens: left on, it would run again on every element put in later.)
  el.classList.remove("enter"); void el.offsetWidth; el.classList.add("enter");
  clearTimeout(el.enterT); el.enterT = setTimeout(() => el.classList.remove("enter"), 400);
  el.scrollTop = 0; viewNow = view;
}
function morph(el, html) { const t = document.createElement("template"); t.innerHTML = html; morphKids(el, t.content); }
function morphKids(a, b) {
  const old = [...a.childNodes], neu = [...b.childNodes];
  neu.forEach((n, i) => {
    const o = old[i];
    if (!o) a.appendChild(n);
    else if (o.nodeName !== n.nodeName) a.replaceChild(n, o);
    else if (o.nodeType !== 1) { if (o.nodeValue !== n.nodeValue) o.nodeValue = n.nodeValue; }
    else morphEl(o, n);
  });
  for (let i = neu.length; i < old.length; i++) old[i].remove();
}
function morphEl(o, n) {
  // A picture already asked for stays as it is (loaded, faded in, or hidden when it could not be had).
  if (o.tagName === "IMG" && o.getAttribute("src") === n.getAttribute("src")) return;
  const mine = o === document.activeElement;
  for (const { name } of [...o.attributes]) if (!n.hasAttribute(name)) o.removeAttribute(name);
  for (const { name, value } of [...n.attributes]) if (o.getAttribute(name) !== value && !(mine && name === "value")) o.setAttribute(name, value);
  // What a box or a slider shows is its value, not its attribute (which a person's change leaves behind).
  if (o.tagName === "INPUT" && !mine) {
    if (n.hasAttribute("value") && o.value !== n.getAttribute("value")) o.value = n.getAttribute("value");
    if (o.type === "checkbox" || o.type === "radio") o.checked = n.hasAttribute("checked");
  }
  const pick = o.tagName === "SELECT" && !mine && n.querySelector("option[selected]");
  // (A line the page writes into itself, such as a form's status, is the page's own.)
  if (!o.hasAttribute("data-own")) morphKids(o, n);
  if (pick && o.value !== pick.value) o.value = pick.value;
}
