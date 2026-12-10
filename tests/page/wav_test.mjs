// The page's WAV maker (esphome/components/hatch_web/page/wav.js) by itself: the part has nothing of the page or
// of the browser's sound in it, so node runs it as it is written.   node tests/page/wav_test.mjs
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
const part = fs.readFileSync(ROOT + '/esphome/components/hatch_web/page/wav.js', 'utf8');
const { WAV, recAsIs, wavName, wavSize, wavMinutes, wavTooLong, mixMono, wavFile, takeChunk, joinChunks, recClock, recTitle } =
  new Function(part + '\nreturn { WAV, recAsIs, wavName, wavSize, wavMinutes, wavTooLong, mixMono, wavFile, takeChunk, joinChunks, recClock, recTitle };')();
const bytes = (s, n = 12) => { const b = new Uint8Array(n); for (let i = 0; i < s.length; i++) b[i] = s.charCodeAt(i); return b; };
const TYPES = ['mp3', 'wav'], MB = 1024 * 1024;

// ---- which files go up as they are ----
assert.equal(recAsIs('Story.mp3', bytes('ID3\x04'), TYPES), true);
assert.equal(recAsIs('Story.MP3', new Uint8Array([255, 251, 144, 0]), TYPES), true, 'an MP3 without a tag starts with a frame');
assert.equal(recAsIs('Story.wav', bytes('RIFF\x24\x00\x00\x00WAVE'), TYPES), true);
assert.equal(recAsIs('memo.m4a', bytes('\0\0\0 ftypM4A '), TYPES), false, 'a voice memo is converted');
assert.equal(recAsIs('memo.mp3', bytes('\0\0\0 ftypM4A '), TYPES), false, 'and so is one that is only called .mp3');
assert.equal(recAsIs('memo.wav', bytes('ID3'), TYPES), false);
assert.equal(recAsIs('memo.wav', bytes('RIFF\x24\x00\x00\x00AVI '), TYPES), false);
assert.equal(recAsIs('memo', bytes('ID3'), TYPES), false, 'no ending: decoded');
assert.equal(recAsIs('song.ogg', bytes('OggS'), TYPES), false);
assert.equal(recAsIs('Story.mp3', new Uint8Array(0), TYPES), false, 'an empty file is nothing');
assert.equal(recAsIs('Story.mp3', bytes('ID3'), ['wav']), false, 'only what the Hatch says it takes');

// ---- the name it goes up under ----
assert.equal(wavName('New Recording 12.m4a'), 'New Recording 12.wav');
assert.equal(wavName('memo.final.AAC'), 'memo.final.wav');
assert.equal(wavName('memo'), 'memo.wav');
assert.equal(wavName('memo.mp3'), 'memo.wav');
assert.equal(wavName('.m4a'), 'Recording.wav');

// ---- sizes and lengths ----
assert.equal(WAV.rate, 16000);
assert.equal(wavSize(0), 44);
assert.equal(wavSize(1), 44 + 32000);
assert.equal(wavSize(60), 1920044, 'a minute is 1.9 MB');
assert.equal(wavSize(0.00001), 46, 'a part of a sample is a sample');
assert.equal(wavMinutes(50 * MB), 20, 'never more than the longest a phone is asked to decode');
assert.equal(wavMinutes(10 * MB), 5);
assert.equal(wavMinutes(1920044), 1);
assert.equal(wavMinutes(1920043), 0);
assert.equal(wavMinutes(0), 0);
for (const max of [10 * MB, 50 * MB, 3 * MB]) assert.ok(wavSize(wavMinutes(max) * 60) <= max, 'the longest allowed fits');
assert.equal(wavTooLong(300, 10 * MB), false);
assert.equal(wavTooLong(300.1, 10 * MB), true);
assert.equal(wavTooLong(1200, 50 * MB), false);
assert.equal(wavTooLong(1201, 50 * MB), true);

// ---- every channel into one ----
const one = Float32Array.of(0.25, -0.5);
assert.equal(mixMono([one]), one, 'one channel is not copied');
assert.deepEqual([...mixMono([Float32Array.of(1, 0, -1, 0.5), Float32Array.of(0, 0, -1, -0.5)])], [0.5, 0, -1, 0]);
assert.deepEqual([...mixMono([Float32Array.of(0.75, 0.75), Float32Array.of(0, 0.75), Float32Array.of(0, 0.75)])], [0.25, 0.75]);
assert.equal(mixMono([Float32Array.of(1, 1, 1), Float32Array.of(1)]).length, 1, 'no longer than the shortest');
assert.equal(mixMono([]).length, 0);

// ---- the file ----
const file = wavFile(Float32Array.of(0, 1, -1, 0.5, -0.5, 2, -2, NaN)), v = new DataView(file.buffer);
const str = (at, n) => String.fromCharCode(...file.slice(at, at + n));
assert.equal(file.length, 44 + 16);
assert.equal(file.length, wavSize(8 / WAV.rate));
assert.equal(str(0, 4), 'RIFF'); assert.equal(v.getUint32(4, true), file.length - 8);
assert.equal(str(8, 8), 'WAVEfmt '); assert.equal(v.getUint32(16, true), 16);
assert.equal(v.getUint16(20, true), 1, 'PCM'); assert.equal(v.getUint16(22, true), 1, 'one channel');
assert.equal(v.getUint32(24, true), 16000); assert.equal(v.getUint32(28, true), 32000, 'bytes a second');
assert.equal(v.getUint16(32, true), 2, 'bytes a sample'); assert.equal(v.getUint16(34, true), 16, 'bits');
assert.equal(str(36, 4), 'data'); assert.equal(v.getUint32(40, true), 16);
const got = []; for (let i = 0; i < 8; i++) got.push(v.getInt16(44 + 2 * i, true));
assert.deepEqual(got, [0, 32767, -32768, 16384, -16384, 32767, -32768, 0], 'full scale, half, cut off at full scale, nothing for no number');
assert.equal(recAsIs('x.wav', file, TYPES), true, 'what is made is what the Hatch takes as it is');
assert.equal(wavFile(new Float32Array(0)).length, 44);
const at48 = new DataView(wavFile(Float32Array.of(0, 0.5), 48000).buffer);
assert.equal(at48.getUint32(24, true), 48000, 'a recording at the microphone\'s rate says so'); assert.equal(at48.getUint32(28, true), 96000);

// ---- a recording made here ----
const chunks = [], piece = Float32Array.of(0.1, 0.2, 0.3);
let have = takeChunk(chunks, 0, piece, 5);
piece[0] = 9;   // the browser uses its buffer again
have = takeChunk(chunks, have, Float32Array.of(0.4, 0.5, 0.6), 5);
assert.equal(have, 5, 'never past the most');
assert.equal(takeChunk(chunks, have, Float32Array.of(0.7), 5), 5);
assert.equal(chunks.length, 2);
assert.deepEqual([...joinChunks(chunks)], [...Float32Array.of(0.1, 0.2, 0.3, 0.4, 0.5)], 'in order, the kept part of the last piece, a copy of each');
assert.equal(joinChunks([]).length, 0);
assert.equal(recClock(0), '0:00'); assert.equal(recClock(7.9), '0:07'); assert.equal(recClock(65), '1:05'); assert.equal(recClock(1200), '20:00');
assert.equal(recTitle(new Date(2026, 2, 1, 19, 5, 59)), 'Recording 2026-03-01 19-05');
assert.ok(/^[A-Za-z0-9 _-]{1,48}$/.test(recTitle(new Date(2031, 11, 31, 23, 59))), 'a name the card takes as it is');
console.log('wav ok');
