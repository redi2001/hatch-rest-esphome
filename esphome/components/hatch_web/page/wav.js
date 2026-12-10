/* ---------- a recording the Hatch cannot play as it is, made into one it can ---------- */
// A phone's voice memo is AAC, which the Hatch has no decoder for. The browser has one: it decodes the file, and
// what is here turns the samples into a WAV file. Nothing in this part touches the page or the browser's sound, so
// it is tested by itself (tests/page/wav_test.mjs); the decoding is in library.js (toWav).
// The file made: 16-bit PCM, one channel, 16000 samples a second, which is what the Hatch's own alarm tone is and
// what sounds its card came with are. A minute is 1.9 MB. Twenty minutes is as much as a phone's browser is asked
// to hold decoded; the Hatch's own limit on a file's size may make it less.
const WAV = { rate: 16000, head: 44, minutes: 20 };
// Whether a file goes up as it is: its name ends in a kind the Hatch takes (`types`), and its first bytes are that
// kind's (a voice memo renamed to .mp3 is still not one). Anything else is decoded and sent as a WAV file.
function recAsIs(name, head, types) {
  const kind = (/\.([a-z0-9]+)$/i.exec(name) || ["", ""])[1].toLowerCase(), tag = String.fromCharCode(...head.slice(0, 12));
  if (!types.includes(kind)) return false;
  if (kind === "wav") return tag.startsWith("RIFF") && tag.slice(8) === "WAVE";
  if (kind === "mp3") return tag.startsWith("ID3") || (head[0] === 255 && (head[1] & 224) === 224);
  return true;
}
// The name the converted file goes up under: the same title, ending in .wav.
const wavName = (name) => `${name.replace(/\.[a-z0-9]+$/i, "") || "Recording"}.wav`;
// How large the WAV file of a recording that many seconds long is.
const wavSize = (seconds) => WAV.head + 2 * Math.ceil(seconds * WAV.rate);
// The longest recording, in whole minutes, whose WAV file is no larger than `maxBytes`.
const wavMinutes = (maxBytes) => Math.max(0, Math.min(WAV.minutes, Math.floor((maxBytes - WAV.head) / (2 * WAV.rate * 60))));
const wavTooLong = (seconds, maxBytes) => seconds > wavMinutes(maxBytes) * 60;
// Every channel into one: the mean, sample by sample. One channel is given back as it is.
function mixMono(channels) {
  if (channels.length === 1) return channels[0];
  const n = channels.length ? Math.min(...channels.map((c) => c.length)) : 0, out = new Float32Array(n);
  for (const c of channels) for (let i = 0; i < n; i++) out[i] += c[i];
  for (let i = 0; i < n; i++) out[i] /= channels.length;
  return out;
}
// The WAV file of samples between -1 and 1 (louder is cut off at full scale), as bytes. `rate`: samples a second
// (a recording made here is first a file at the microphone's rate).
function wavFile(samples, rate = WAV.rate) {
  const data = 2 * samples.length, bytes = new Uint8Array(WAV.head + data), v = new DataView(bytes.buffer);
  const text = (at, s) => { for (let i = 0; i < s.length; i++) bytes[at + i] = s.charCodeAt(i); };
  text(0, "RIFF"); v.setUint32(4, 36 + data, true); text(8, "WAVEfmt ");
  v.setUint32(16, 16, true); v.setUint16(20, 1, true); v.setUint16(22, 1, true);
  v.setUint32(24, rate, true); v.setUint32(28, 2 * rate, true); v.setUint16(32, 2, true); v.setUint16(34, 16, true);
  text(36, "data"); v.setUint32(40, data, true);
  for (let i = 0; i < samples.length; i++) {
    const s = Math.max(-1, Math.min(1, samples[i] || 0));
    v.setInt16(WAV.head + 2 * i, Math.round(s < 0 ? s * 32768 : s * 32767), true);
  }
  return bytes;
}
// ---- a recording made here, with this phone's microphone ----
// The microphone's sound comes in pieces. One more piece onto those kept, never past `most` samples in all (the
// piece is copied: the browser uses its buffer again). Gives how many samples are kept now.
function takeChunk(chunks, have, chunk, most) {
  const keep = Math.max(0, Math.min(chunk.length, most - have));
  if (keep > 0) chunks.push(chunk.slice(0, keep));
  return have + keep;
}
function joinChunks(chunks) {
  const out = new Float32Array(chunks.reduce((n, c) => n + c.length, 0));
  let at = 0;
  for (const c of chunks) { out.set(c, at); at += c.length; }
  return out;
}
// How long it has been recording, as a clock shows it.
const recClock = (seconds) => `${Math.floor(seconds / 60)}:${String(Math.floor(seconds) % 60).padStart(2, "0")}`;
// The title a recording is offered: "Recording 2026-03-01 19-05" (only what a name on the card may hold).
const recTitle = (d) => { const two = (n) => String(n).padStart(2, "0"); return `Recording ${d.getFullYear()}-${two(d.getMonth() + 1)}-${two(d.getDate())} ${two(d.getHours())}-${two(d.getMinutes())}`; };
