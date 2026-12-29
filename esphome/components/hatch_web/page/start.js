// Theme changes leave the current editor, scroll position and audio preview intact.
if (window.matchMedia) {
  const day = window.matchMedia("(prefers-color-scheme: light)");
  const updateColors = () => {
    document.documentElement.classList.toggle("hatch-day", day.matches);
    document.querySelector('meta[name="theme-color"]').content = day.matches ? "#f1f4fa" : "#0a1429";
  };
  updateColors();
  day.addEventListener?.("change", updateColors);
}
document.addEventListener("click", click);
document.addEventListener("submit", saveBrowserPassword);
document.addEventListener("submit", saveFirstSetup);
document.addEventListener("submit", changeNetwork);
document.addEventListener("input", input);
document.addEventListener("change", (ev) => change(ev, false));
document.addEventListener("pointerdown", (ev) => { down = true; downAt = Date.now(); dragging = !!(ev.target.matches && ev.target.matches("input[type=range]")); }, true);
const lifted = () => { down = dragging = false; setTimeout(() => { if (waiting) render(); }, 0); };   // after the tap itself has been handled
for (const up of ["pointerup", "pointercancel"]) document.addEventListener(up, lifted, true);
window.addEventListener("blur", lifted);
document.addEventListener("visibilitychange", () => { if (!document.hidden) poll(); });
setInterval(() => { if (!document.hidden) poll(); }, 2500);
// The position in a track moves on between two reads of the Hatch: only its number and its slider are touched.
setInterval(() => {
  const row = $(".prog");
  if (document.hidden || down || !row || !S.s || S.s.sound.state !== "playing") return;
  const pr = progress(), slider = $("input", row);
  if (!pr) return;
  $(".pos", row).textContent = fmtClock(pr.pos);
  slider.value = Math.round(pr.pos); slider.style.setProperty("--p", `${(100 * pr.pos) / pr.dur}%`);
}, 1000);
poll();
loadCat();
