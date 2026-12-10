"use strict";
const D = /*DATA*/{}/*END*/;
/* ---------- small things ---------- */
const $ = (s, r = document) => r.querySelector(s);
const esc = (s) => String(s ?? "").replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[c]));
const svg = (d, f) => `<svg viewBox="0 0 24 24" aria-hidden="true"${f ? ' class="f"' : ""}>${d.split("|").map((p) => (p[0] === "c" ? `<circle ${p.slice(1).replace(/(\w+)=([\d.]+)/g, '$1="$2"')}/>` : `<path d="${p}"/>`)).join("")}</svg>`;
// Where the Hatch gets its power: a cable, its charging base, or its battery (with the level). Null on a Hatch
// with no battery (a Rest) and until the reading is there.
const battSvg = (pct, bolt) => `<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M9 5h8v16H9zM11.5 2.5h3V5"/><rect class="lv" x="10.5" y="${(6.5 + 13 * (1 - pct / 100)).toFixed(1)}" width="5" height="${(13 * pct / 100).toFixed(1)}"/>${bolt ? '<path class="lv" d="M5.5 8L1.5 13.5H4L3 18l4-5.5H4.5z"/>' : ""}</svg>`;
// The header shows the level always, with a bolt while the Hatch has power (as phones do); Settings says which.
function powerOf(s) {
  const p = s.power || {}, n = p.battery;
  if (n == null) return null;
  if (p.ext) return { icon: battSvg(n, true), text: `Plugged in · ${n}%`, short: `${n}%` };
  if (p.wireless) return { icon: battSvg(n, true), text: `On its base · ${n}%`, short: `${n}%` };
  return { icon: battSvg(n, false), text: `On battery · ${n}%`, short: `${n}%`, low: n <= 20 };
}
const I = {
  mic: svg("M12 3a3 3 0 0 0-3 3v6a3 3 0 0 0 6 0V6a3 3 0 0 0-3-3z|M5 11a7 7 0 0 0 14 0|M12 18v3"),
  back: svg("M15 5l-7 7 7 7"), plus: svg("M12 5v14M5 12h14"), dots: svg("ccx=12 cy=5 r=1.6|ccx=12 cy=12 r=1.6|ccx=12 cy=19 r=1.6", 1),
  play: svg("M8 5v14l11-7z", 1), pause: svg("M6 5h4v14H6zm8 0h4v14h-4z", 1), note: svg("M12 3v10.55A4 4 0 1 0 14 17V7h4V3h-6z", 1),
  vol: svg("M4 9v6h4l5 4V5L8 9H4z|M16.5 8.5a5 5 0 0 1 0 7|M19 6a8.5 8.5 0 0 1 0 12"), mute: svg("M4 9v6h4l5 4V5L8 9H4z|M17 9l5 6M22 9l-5 6"),
  timer: svg("ccx=12 cy=13.5 r=7.5|M12 9.5v4l2.5 2|M9.5 2.5h5"), pencil: svg("M4 20h4L19 9l-4-4L4 16v4z"), trash: svg("M5 7h14M9 7V4h6v3M7 7l1 13h8l1-13"),
  up: svg("M12 19V5M6 11l6-6 6 6"), down: svg("M12 5v14M6 13l6 6 6-6"), cal: svg("M5 6h14v14H5zM5 10h14M9 3v4M15 3v4"),
  ring: svg("ccx=12 cy=12 r=8.5|ccx=12 cy=12 r=3"), cog: svg("M4 7h9M17 7h3M4 12h3M11 12h9M4 17h11M19 17h1|ccx=15 cy=7 r=2|ccx=9 cy=12 r=2|ccx=17 cy=17 r=2"),
  bulb: svg("M9 18h6M10 21h4M12 3a6 6 0 0 0-3.5 10.9c.6.5 1 1.3 1 2.1h5c0-.8.4-1.6 1-2.1A6 6 0 0 0 12 3z"), bulboff: svg("M9 18h6M10 21h4M8 13.2A6 6 0 0 1 8 6.5M10.5 3.2A6 6 0 0 1 15.5 13.9M4 4l16 16"),
  refresh: svg("M19 12a7 7 0 1 1-2.2-5.1M19 4v4h-4"), lock: svg("M6 11h12v9H6zM8.5 11V8a3.5 3.5 0 0 1 7 0v3"), clock: svg("ccx=12 cy=12 r=8.5|M12 7.5V12l3 2"),
  sun: svg("ccx=12 cy=12 r=3.5|M12 3v2M12 19v2M3 12h2M19 12h2M5.6 5.6L7 7M17 17l1.4 1.4M18.4 5.6L17 7M7 17l-1.4 1.4"), x: svg("M6 6l12 12M18 6L6 18"),
  music: svg("M9 18V6l10-2v12|ccx=6.5 cy=18 r=2.5|ccx=16.5 cy=16 r=2.5"), moon: svg("M20 14.5A8 8 0 0 1 9.5 4a7 7 0 1 0 10.5 10.5z"), power: svg("M12 4v8M7 6.5a7 7 0 1 0 10 0"),
};
const GAMMA = 2.8;
const fromEsp = (c) => c.map((v) => Math.round(255 * Math.pow(Math.max(0, Math.min(255, v)) / 255, GAMMA)));
const toEsp = (c) => c.map((v) => Math.round(255 * Math.pow(Math.max(0, Math.min(255, v)) / 255, 1 / GAMMA)));
const RAINBOW_CSS = "linear-gradient(180deg,#8a3cff,#2f6bff,#22d37a,#ffd84a,#ff8a2a,#ff3b3b)";
const CANDLE_CSS = "radial-gradient(circle at 50% 70%,#ffe9a8,#ff9a2a 50%,#b93b0a)", OCEAN_CSS = "linear-gradient(180deg,#1436c9,#14a3ad,#46d69c)", BREATH_CSS = "radial-gradient(circle,var(--c) 30%,transparent 72%)", SOUND_CSS = "url(data:image/svg+xml,%3Csvg%20xmlns=%27http://www.w3.org/2000/svg%27%20viewBox=%270%200%2024%2024%27%20fill=%27none%27%20stroke-linecap=%27round%27%20stroke-linejoin=%27round%27%3E%3Cg%20stroke=%27%230008%27%20stroke-width=%273.6%27%3E%3Cpath%20d=%27M4%209.5h3l4.5-4v13l-4.5-4H4z%27/%3E%3Cpath%20d=%27M15%209a4.2%204.2%200%200%201%200%206M17.8%206.5a8%208%200%200%201%200%2011%27/%3E%3C/g%3E%3Cg%20stroke=%27%23fff%27%20stroke-width=%271.8%27%3E%3Cpath%20d=%27M4%209.5h3l4.5-4v13l-4.5-4H4z%27%20fill=%27%23fff%27/%3E%3Cpath%20d=%27M15%209a4.2%204.2%200%200%201%200%206M17.8%206.5a8%208%200%200%201%200%2011%27/%3E%3C/g%3E%3C/svg%3E) center/62% no-repeat,var(--c)";
// [name, its own colours as CSS ("" for an effect in the light's own colour), how a dot in the light's colour shows it].
const FX = { rainbow: ["Rainbow", RAINBOW_CSS], candle: ["Candle", CANDLE_CSS], ocean: ["Ocean", OCEAN_CSS], breathing: ["Breathing", "", BREATH_CSS], sound: ["With the sound", "", SOUND_CSS] };
const fx = (l) => (l.effect && l.effect !== "none" && FX[l.effect] ? l.effect : l.rainbow ? "rainbow" : "");
const setFx = (l, k) => { l.effect = k || "none"; l.rainbow = k === "rainbow"; };
const fxMore = () => ((S.s && S.s.light.effects) || []).filter((k) => k !== "rainbow" && FX[k]);
const lampCss = (l) => (FX[fx(l)] && FX[fx(l)][1] ? `background:${FX[fx(l)][1]}` : `--c:${cssColor(l.rgbw)}`);
// Effects in the light's own colour: a new colour keeps them going.
const ownFx = (k) => !!FX[k] && !FX[k][1] && k !== "rainbow";
const fxBody = (l) => (ownFx(fx(l)) ? { effect: fx(l) } : { effect: "none", rainbow: false });
const cssColor = (c) => {
  if (!c) return "#ffe1b0";
  const named = D.colors.find(([, k]) => k.every((v, i) => Math.abs(v - (c[i] || 0)) <= 3));
  if (named) return named[2];
  const [r, g, b, w = 0] = fromEsp(c);
  if (!r && !g && !b) return w ? "#ffffff" : "#2b3460";
  const mix = (x) => Math.round(x + (255 - x) * (w / 255) * 0.75);
  return `rgb(${mix(r)},${mix(g)},${mix(b)})`;
};
const hueToRgbw = (h) => { const f = (n) => { const k = (n + h / 60) % 6; return Math.round(255 * (1 - Math.max(0, Math.min(k, 4 - k, 1)))); }; return toEsp([f(5), f(3), f(1), 0]); };
const rgbwToHue = (c) => {
  if (!c) return 30;
  const [r, g, b] = fromEsp(c), mx = Math.max(r, g, b), mn = Math.min(r, g, b), d = mx - mn;
  if (!d) return 30;
  const h = mx === r ? ((g - b) / d) % 6 : mx === g ? (b - r) / d + 2 : (r - g) / d + 4;
  return Math.round((h * 60 + 360) % 360);
};
const same = (a, b) => JSON.stringify(a) === JSON.stringify(b);
const fmtTime = (h, m) => `${((h + 11) % 12) + 1}:${String(m).padStart(2, "0")} ${h < 12 ? "AM" : "PM"}`;
const fmtClock = (sec) => { const t = Math.max(0, Math.round(sec)), h = Math.floor(t / 3600), m = Math.floor((t % 3600) / 60), x = String(t % 60).padStart(2, "0"); return h ? `${h}:${String(m).padStart(2, "0")}:${x}` : `${m}:${x}`; };
const FADES = [5, 10, 15, 20, 30, 45, 60], SOUND_INS = [1, 2, 3, 5, 10, 15, 20, 30];
const slowOpts = (now, list) => `<option value="0" ${!now ? "selected" : ""}>At once</option>${list.map((m) => `<option value="${m}" ${now === m ? "selected" : ""}>${fmtMin(m)}</option>`).join("")}`;
const fmtMin = (n) => (n >= 60 ? `${Math.floor(n / 60)} hr${n % 60 ? ` ${n % 60} min` : ""}` : `${n} min`);
const fmtLen = (sec) => (sec >= 3600 ? `${Math.floor(sec / 3600)} hr${Math.round((sec % 3600) / 60) ? ` ${Math.round((sec % 3600) / 60)} min` : ""}` : sec >= 60 ? `${Math.round(sec / 60)} min` : "");
const DAYS = ["S", "M", "T", "W", "T", "F", "S"], DAY_NAMES = ["Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"];
const DURATIONS = [5, 10, 15, 20, 30, 45, 60, 90, 120, 180], TIMERS = [15, 30, 45, 60, 90];
