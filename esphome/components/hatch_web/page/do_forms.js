/* ---------- doing ---------- */
const ask = (o) => new Promise((res) => { S.ask = { ...o, res }; render(); });
const light = (body) => act("light", body, false, lightGuess(body));
async function saveFirstSetup(ev) {
  if (ev.target.id !== "first-setup-form") return;
  ev.preventDefault();
  if (S.passwordBusy) return;
  const f = ev.target.elements, status = $("#setup-status", ev.target), first = !!S.s?.first_login;
  const ssid = (f.pick && f.pick.value) || f.ssid.value, wifi = f.wifi.value, password = f.password ? f.password.value : "", label = f.label.value.trim();
  if (!ssid) { status.textContent = "Choose your Wi-Fi."; return; }
  if (wifi && wifi.length < 8) { status.textContent = "A Wi-Fi password has at least 8 characters."; return; }
  S.passwordBusy = true; status.textContent = "Saving…";
  const send = (body) => fetch("/api/do", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body) });
  let error = "";
  try {
    // The clock and where it is come from this phone: nothing to choose. (Refused where Home Assistant sets them.)
    if (!first) {
      const z = browserZone();
      if (z) await send({ op: "zone", by: "browser", ...zoneBody(z) }).then((r) => r.text()).catch(() => 0);
      await send({ op: "set_time", epoch: Math.floor(Date.now() / 1000) }).then((r) => r.text()).catch(() => 0);
    }
    const r = await send({ op: "first_setup", label, ssid, password: wifi, browser_password: password });
    const j = await r.json().catch(() => ({}));
    if (!r.ok || !j.ok) error = j.error || "The Hatch said no";
  } catch (e) {
    // The Hatch restarts right after saving, so a reply lost on the way most likely means it worked.
    error = "";
  }
  if (error) { S.passwordBusy = false; status.textContent = error; return; }
  // The Hatch's network name is its name in small letters with dashes ("Hatch a1b2c3" is hatch-a1b2c3.local).
  S.setupDone = ssid; S.setupName = String((S.s && S.s.name) || "hatch").toLowerCase().replace(/[^a-z0-9]+/g, "-").replace(/^-|-$/g, "");
  render();
}
async function saveBrowserPassword(ev) {
  if (ev.target.id !== "browser-password-form") return;
  ev.preventDefault();
  if (S.passwordBusy) return;
  const form = ev.target, status = $("#password-status", form), password = form.elements.password.value;
  if (!passwordFits(password)) {
    status.textContent = limits().password.rule;
    return;
  }
  if (form.elements.confirmation.value !== password) {
    status.textContent = "The passwords don’t match.";
    return;
  }
  S.passwordBusy = true;
  const saved = await act("browser_password", { password }, true);
  S.passwordBusy = false;
  if (saved) {
    form.reset();
    S.passwordSaved = true;
    render();
  } else {
    status.textContent = "The Hatch could not save that password. Try again.";
  }
}
