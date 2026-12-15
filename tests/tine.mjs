// tests/tine.mjs MODULE SNDS: Tine's music rendered on a page's worker
// (sound/tine.h's TN_AWAY; web/shell.html's farSide and nearSide, taken from
// the page), held to the same module rendering it in its own ticks: every
// tick's samples and state the same, however far ahead or behind the
// worker is. A render taken back from the worker plays on. MODULE is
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

// the script played: seed 0, by the module alone; else with a worker that
// runs when the seed says, and from tick `back` by the module alone again
function play(seed, back = Infinity) {
  const X = new WebAssembly.Instance(module, {}).exports, mem = X.memory;
  const at = (X.__heap_base.value + 15) & ~15, lr = (at + sec.length + 15) & ~15;
  const need = lr + 8 * N - mem.buffer.byteLength;
  if (need > 0) mem.grow(Math.ceil(need / 65536));
  new Uint8Array(mem.buffer, at, sec.length).set(sec);
  assert.equal(X.sfx_load(at, sec.length), 0, "the section is refused");
  X.sfx_reset(), X.mu_reset(), X.tn_reset();
  const random = n => (seed = Math.imul(seed, 1103515245) + 12345 >>> 0, (seed >>> 8) % n);
  let music = null, next = null, waits = 0;
  const page = { postMessage: data => worker.onmessage({ data }) };
  const worker = { postMessage: data => page.onmessage({ data: structuredClone(data) }) };
  const run = () => { const f = next; next = null; if (f) f(); };
  if (seed) {
    farSide(worker, f => { next = f; });
    page.postMessage({ module });
    music = nearSide(X, mem, page);
  }
  const trace = [];
  for (let t = 0; t < TICKS; t++) {
    if (t === back) music = null, X.tn_away(0);
    script[t]?.(X);
    while (music && !music.give()) waits++, assert(next, "the worker has nothing to do, and the page waits"), run();
    new Int32Array(mem.buffer, lr, 2 * N).fill(0);
    X.mu_render(lr, N);
    if (music) music.ask(), random(3) || run();
    trace.push(`${t} ${fnv(new Uint8Array(mem.buffer, lr, 8 * N))} ${X.mu_hash() >>> 0}`);
  }
  return { trace, waits };
}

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
