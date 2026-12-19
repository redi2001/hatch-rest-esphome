// The editor of a touch ring item or a schedule is editor.js (shared with the Home Assistant card). What the page has
// of its own for it:
const editorPlace = () => ({ a: "data-a", i: I, colors: D.colors, css: cssColor, hue: rgbwToHue, fromHue: hueToRgbw, rainbow: D.rainbow, fx: FX, effects: fxMore(), clock: true, sound: soundName,
  ring: S.items ? S.items.ring.map((it, i) => [i, it]).filter(([, it]) => it.used).map(([i, it]) => [i, it.name]) : [], item: (i) => S.items.ring[i], events: !!(S.items && S.items.step_events) });
const editor = () => EDITOR.draw(S.edit, editorPlace());
function picker() {
  const s = S.edit.step;
  return `<button class="nonebtn ${s.uri ? "" : "sel"}" data-a="picknone">${I.mute}No sound</button>${soundList("pick", s.uri || "")}`;
}
