// tests/tine.mjs MODULE SNDS: Tine's music rendered on a page's worker
// (sound/tine.h's TN_AWAY; web/shell.html's farSide and nearSide, taken from
// the page), held to the same module rendering it in its own ticks: every
// tick's samples and state the same, however far ahead or behind the
// worker is. A render taken back from the worker plays on. A game that
// renders its first piece's start before its first tick, as a desktop's
// flop_init does, hears it from that tick with the worker too, which takes
// over the renders done before it. MODULE is
// sound/'s players for wasm32, SNDS the section tests/tine packs.
import { readFileSync } from "node:fs";
import assert from "node:assert/strict";

const html = readFileSync(new URL("../web/shell.html", import.meta.url), "utf8");
const take = name => {
  const src = html.match(new RegExp(`^function ${name}\\([\\s\\S]*?^}$`, "m"));
  assert(src, `no function ${name} in web/shell.html`);
  return new Function(`return ${src[0]}`)();
};
const farSide = take("farSide"), nearSide = take("nearSide");
const module = await WebAssembly.compile(readFileSync(process.argv[2]));
const file = readFileSync(process.argv[3]), sec = file.subarray(file.indexOf(10) + 1);
const N = 800, TICKS = 900;

// what a game does, by its tick: a piece wanted at once, left for another
// before it is rendered, wanted again, and the other again after
const loop = 0x400, once = 0x401;                 // SFX_RECORDING and the one after: the section's two
const script = { 0: X => (X.mu_play(loop, 0), X.mu_prepare(once)), 40: X => X.mu_play(once, 10),
                 200: X => X.mu_play(loop, 20), 700: X => X.mu_play(once, 5) };

const fnv = b => { let h = 2166136261; for (let i = 0; i < b.length; i++) h = Math.imul(h ^ b[i], 16777619) >>> 0; return h; };

// before the first tick, as a game's flop_init: the loop's start rendered
// here, its render under way (start: it renders whole in about 215 slices,
// its first half in 190); or the loop's and then the other's begun, so the
// first tick goes back to the loop and the worker begins it (two)
const BUDGET = 100000n;                           // tests/tine's TN_BUDGET
const before = {
  start: X => { X.mu_play(loop, 0), X.tn_need(loop); for (let i = 0; i < 195; i++) X.tn_step(BUDGET); X.mu_prepare(once); },
  two: X => { X.mu_play(loop, 0), X.tn_need(loop); for (let i = 0; i < 100; i++) X.tn_step(BUDGET);
              X.mu_prepare(once), X.tn_need(once); for (let i = 0; i < 15; i++) X.tn_step(BUDGET); },
};

// the script played: seed 0, by the module alone; else with a worker that
// runs when the seed says, and from tick `back` by the module alone again;
// pre, one of `before`, in place of the script's first tick
function play(seed, back = Infinity, pre = null) {
  const X = new WebAssembly.Instance(module, {}).exports, mem = X.memory;
  const at = (X.__heap_base.value + 15) & ~15, lr = (at + sec.length + 15) & ~15;
  const need = lr + 8 * N - mem.buffer.byteLength;
  if (need > 0) mem.grow(Math.ceil(need / 65536));
  new Uint8Array(mem.buffer, at, sec.length).set(sec);
  assert.equal(X.sfx_load(at, sec.length), 0, "the section is refused");
  X.sfx_reset(), X.mu_reset(), X.tn_reset();
  if (pre) pre(X);
  const random = n => (seed = Math.imul(seed, 1103515245) + 12345 >>> 0, (seed >>> 8) % n);
  let music = null, next = null, waits = 0, away = 0, over = 0;
  const page = { postMessage: data => worker.onmessage({ data }) };
  const worker = { postMessage: data => page.onmessage({ data: structuredClone(data) }) };
  const run = () => { const f = next; next = null; if (f) f(); };
  if (seed) {
    farSide(worker, f => { next = f; });
    page.postMessage({ module });
    music = nearSide(X, mem, page);
    assert(music, "the worker cannot take over the renders done before it");
  }
  const trace = [];
  for (let t = 0; t < TICKS; t++) {
    if (t === back) music = null, X.tn_away(0);
    if (t || !pre) script[t]?.(X);
    const w = music ? X.tn_waits() : 0;
    if (w > 0) away++;
    while (music && !music.give()) waits++, assert(next, "the worker has nothing to do, and the page waits"), run();
    if (w < 0 && !X.tn_waits()) over++;           // taking over, the worker's end given: away from this slice
    new Int32Array(mem.buffer, lr, 2 * N).fill(0);
    X.mu_render(lr, N);
    if (music) music.ask(), random(3) || run();
    trace.push(`${t} ${fnv(new Uint8Array(mem.buffer, lr, 8 * N))} ${X.mu_hash() >>> 0}`);
  }
  return { trace, waits, away, over };
}
const silence = fnv(new Uint8Array(8 * N));
const heard = l => l.trace.findIndex(x => +x.split(" ")[1] !== silence);

const here = play(0);
assert(new Set(here.trace.map(l => l.split(" ")[1])).size > 100, "the pieces are silent");
for (const seed of [11, 12, 13]) {
  const far = play(seed);
  here.trace.forEach((l, t) => assert.equal(far.trace[t], l, "rendered by a worker, a tick is another"));
  assert(far.waits > 1, "no tick waited for the worker");
}
console.log(`tine: rendered by a page's worker as by the core, ${TICKS} ticks`);
for (const back of [20, 230]) {                   // in the first render, and in the one after one was left
  const sound = l => l.trace.slice(-150).map(x => x.split(" ")[1]).join();
  assert.equal(sound(play(11, back)), sound(here), "a render taken back from the worker plays another sound");
}
console.log("tine: a render taken back from the worker plays on");
for (const [name, pre] of Object.entries(before)) {
  const here = play(0, Infinity, pre);
  if (name === "start") assert.equal(heard(here), 0, "rendered before the first tick, the loop is not heard from it");
  for (const seed of [11, 12, 13]) {
    const far = play(seed, Infinity, pre);
    here.trace.forEach((l, t) => assert.equal(far.trace[t], l, `${name}: the worker taking over, tick ${t} is another`));
    if (name === "start") assert.equal(far.over, 1, "start: the worker never took over the render under way");
    else assert(far.away > 100, "two: the worker never took the renders over");
  }
}
console.log("tine: renders done before the first tick taken over by the worker, the music heard from the first tick");
