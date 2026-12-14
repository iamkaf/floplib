// tests/web/run.mjs MODULE DATA SESSION TICKS: a web build's module
// (web/build's GAME_ID.wasm) played headless by Node, as the page plays it
// but with a kept session's input (dev/keep.c's session.txt) in place of
// the devices: a line a tick, "<tick> <picture> <sound> <state>", as
// check/harness/harness.c prints them, so the two compare line for line.
// A timed core's flop_time (GAME_TIME) comes from the session's "t" lines,
// as the harness gives it.
import { readFileSync } from "node:fs";

const [wasm, dataPath, session, ticksArg] = process.argv.slice(2);
const { instance } = await WebAssembly.instantiate(readFileSync(wasm), {});
const X = instance.exports, mem = X.memory;
const W = X.web_info(0), H = X.web_info(1), HZ = X.web_info(2), RATE = X.web_info(3), CH = X.web_info(4);
const SIZED = X.web_info(8);
const ticks = Number(ticksArg);

// the data file after the module's own memory, as the page puts it
const data = readFileSync(dataPath);
const at = (X.__heap_base.value + 15) & ~15, need = at + data.length - mem.buffer.byteLength;
if (need > 0) mem.grow(Math.ceil(need / 65536));
new Uint8Array(mem.buffer, at, data.length).set(data);
if (X.web_start(at, data.length, 0, 0, 1)) console.log("# data refused");

// the session: the input from each line's tick until the next line's
const changes = new Map(), times = new Map();
for (const line of readFileSync(session, "utf8").split("\n")) {
  const m = /^(\d+) ([0-9a-f]{456})$/.exec(line), t = /^t (\d+) ((?:[0-9a-f]{16})+)$/.exec(line);
  if (m) changes.set(Number(m[1]), Uint8Array.from(m[2].match(/../g), h => parseInt(h, 16)));
  if (t) times.set(Number(t[1]), Uint8Array.from(t[2].match(/../g), h => parseInt(h, 16)));
}
// a tick with no "t" line has the last one's heard and known, and no stamps
let time = new Uint8Array(264);

const fnv = (h, v, bytes) => { for (let i = 0; i < bytes; i++) h = Math.imul(h ^ (v >>> (8 * i) & 0xff), 16777619) >>> 0; return h; };
const hex = h => h.toString(16).padStart(8, "0");
let input = new Uint8Array(228);
for (let t = 0; t < ticks; t++) {
  if (changes.has(t)) input = changes.get(t);
  new Uint8Array(mem.buffer, X.web_input(), 228).set(input);
  if (X.flop_time) {
    if (times.has(t)) time = new Uint8Array(264), time.set(times.get(t));
    else time.fill(0, 4, 6), time.fill(0, 7);
    new Uint8Array(mem.buffer, X.web_time(), 264).set(time);
    X.flop_time(X.web_time());
  }
  const quit = X.web_tick(W, H);
  const px = new Uint32Array(mem.buffer, X.web_pixels(), W * H), au = new Int16Array(mem.buffer, X.web_audio(), RATE / HZ * CH);
  let ph = 2166136261, sh = 2166136261;
  for (let i = 0; i < px.length; i++) ph = fnv(ph, px[i], 4);
  for (let i = 0; i < au.length; i++) sh = fnv(sh, au[i] & 0xffff, 2);
  console.log(`${t} ${hex(ph)} ${hex(sh)} ${hex(X.flop_hash() >>> 0)}`);
  if (quit) { console.log(`# quit ${t}`); break; }
}
if (SIZED) console.log("# sized: drawn at GAME_W by GAME_H");
