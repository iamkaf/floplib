// web/tape.mjs: a web build's picture on the GPU (web/build --gpu) held to
// the core's own over a whole recorded play, for a game's own check. Its
// harness gives the play; web/check.mjs's part gpu plays a few steps.
//
//   node floplib/web/tape.mjs WASM DATA TAPE OUT [--every N] [--size WxH]
//
// WASM is the module of web/build --gpu, with the game's harness linked in
// (--link), which exports:
//
//   gpu_begin(data, n)   the play started, as the tape's was: not 0, the
//                        data is damaged
//   gpu_draws(on)        the ticks from here draw their picture, or leave
//                        it out and change nothing else by it; a sized game
//                        (floplib.h) needs none, its bands left out instead
//   gpu_state()          a word of the game's state
//   gpu_moment()         what is on the picture: another number, something
//                        new to look at
//   gpu_view(i)          if there: the game seen another way, by turns
//   gpu_runs()           if there: not 0, this tick's picture hangs on the
//                        one before it (render/pass.h's fr_held): it is
//                        compared, after one that was
//   gpu_given(), gpu_ngiven()
//                        if there: what else the tape gives a tick, where in
//                        the module and how many bytes
//
// TAPE is the play, a record a tick: gpu_state() before it, four bytes;
// what gpu_given asks for; and the struct flop_input. Or it is a session a
// dev build kept (dev/keep.c's session.txt), begun with no save: what each
// tick was given, with no state to hold the play to.
//
// The page has the module twice. One plays the tape, and its state before
// every tick must be the tape's. A sized game's picture is --size's (its
// GAME_W by GAME_H without it), which must be what it was recorded at if the
// game's state goes by it. On one tick in N (977), and where
// something new is on the picture, its memory is copied to the other, and
// both play the tick, the one listing its frame (render/list.h) for
// web/gpu.js to draw, the other drawing it: the two end in one state,
// nothing is missing from the list, and the pictures are compared. So they
// are on each Nth as gpu_view has it, the memory put back after. The tick
// before one compared is drawn too, for a game that changes an image while
// it draws, seen a frame late; the others leave their picture out. Where
// ticks in a row hang on one another (gpu_runs), both modules play them all,
// each with the pictures it made itself, and every one is compared. A sized
// game's tick before is drawn by both modules, so that a picture that fades
// into the next (list.h's struct fr_fade) is there for either.
//
// A pixel is off where a channel is over 24 of 255 from the core's: at
// most 3 in a hundred may be, in any picture. And a part missing shows as a
// 16 by 16 of them more than 16 off on average (24 in a sized picture,
// where a straight edge runs through many of them): one picture in fifty
// may have one, and none over 64, as Chrome's software WebGL lays an edge
// by the sixteenth of a pixel (a GPU by the 256th), and a thin bright
// thing's lost row takes some of its glow along. The worst go to OUT as
// TICK-gpu.png and TICK-core.png.
//
// FLOP_ANGLE has Chrome draw another way (web/chrome.mjs): on Windows, by
// Direct3D 11 as a player's does. The words then name what drew.
//
// The last line is "ok gpu: ..." or "FAIL gpu: ..."; with no Chrome on the
// machine, "skip gpu: ..." and 0.
import { createServer } from "node:http";
import { mkdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { chrome } from "./chrome.mjs";

const args = process.argv.slice(2);
const option = (name, or) => { const at = args.indexOf(name); return at < 0 ? or : args.splice(at, 2)[1]; };
const every = +option("--every", 977), [wide, high] = option("--size", "0x0").split("x").map(Number);
const [wasm, data, tape, out] = args;
if (!out || !(every > 1) || !(wide >= 0 && high >= 0)) { console.error("usage: node web/tape.mjs WASM DATA TAPE OUT [--every N] [--size WxH]"); process.exit(2); }
const files = {
  "/": ["text/html", `<!doctype html><script>${readFileSync(new URL("gpu.js", import.meta.url), "utf8")}</script>`],
  "/wasm": ["application/wasm", readFileSync(wasm)],
  "/data": ["application/octet-stream", readFileSync(data)],
  "/tape": ["application/octet-stream", readFileSync(tape)],
};
const browser = await chrome({ size: [700, 400], gl: true });
if (!browser) { console.log("skip gpu: no Chrome or Chromium on this machine"); process.exit(0); }
const server = createServer((q, s) => {
  const f = files[q.url];
  if (!f) return s.writeHead(404).end();
  s.writeHead(200, { "content-type": f[0] }).end(f[1]);
});
await new Promise((r) => server.listen(0, "127.0.0.1", r));

async function play(EVERY, wide, high) {                       // in the page
  const INPUT = 228;                               // floplib.h's struct flop_input
  const get = async (u) => new Uint8Array(await (await fetch(u)).arrayBuffer());
  let [module, data, tape] = [await get("/wasm"), await get("/data"), await get("/tape")];
  const make = async () => (await WebAssembly.instantiate(module, {})).instance.exports;
  const X = await make(), T = await make(), base = X.__heap_base.value, sized = X.web_info(8);
  const W = sized && wide || X.web_info(0), H = sized && high || X.web_info(1);
  for (const M of [X, T]) M.memory.grow(Math.ceil((base + data.length + 65536 - M.memory.buffer.byteLength) / 65536));
  const bytes = (M, at, n) => new Uint8Array(M.memory.buffer, at, n);
  bytes(X).set(data, base);
  if (X.gpu_begin(base, data.length)) throw new Error("the data file is damaged");
  X.web_arm(1);
  const gpu = flopGpu(X, true);
  if (!gpu) throw new Error("no WebGL2 in this Chrome");
  const canvas = Object.assign(document.createElement("canvas"), { width: W, height: H });
  const g = canvas.getContext("2d", { willReadFrequently: true });
  const given = X.gpu_ngiven ? X.gpu_ngiven() : 0, RECORD = 4 + given + INPUT;
  const kept = new TextDecoder().decode(tape.subarray(0, 12)) === "flop-session";
  if (kept) tape = session(tape, RECORD);
  const state = new DataView(tape.buffer), ticks = tape.length / RECORD, seen = new Set(), worst = [];
  if (!ticks || ticks % 1) throw new Error("the tape is not whole records of this game's");
  const sum = { ticks, pictures: 0, off: 0, offAt: 0, block: 0, blockAt: 0, parts: 0, limit: sized ? 24 : 16 };
  let turn = 0;

  function session(text, size) {                   /* a line a tick whose input is another: its number and the bytes, in hex */
    const lines = new TextDecoder().decode(text).split("\n").map((l) => l.split(" ")), end = lines.find((l) => l[0] === "end");
    const given = lines.filter((l) => /^\d+$/.test(l[0])), ticks = end ? +end[1] : given.length ? +given.at(-1)[0] + 1 : 0, all = new Uint8Array(ticks * size);
    given.forEach(([t, hex], i) => {
      const input = Uint8Array.from(hex.match(/../g), (b) => parseInt(b, 16)), to = i + 1 < given.length ? +given[i + 1][0] : ticks;
      for (; t < to; t++) all.set(input, (+t + 1) * size - INPUT);
    });
    return all;
  }
  const give = (M, t) => {
    const r = t * RECORD + 4;
    if (given) bytes(M, M.gpu_given(), given).set(tape.subarray(r, r + given));
    bytes(M, M.web_input(), INPUT).set(tape.subarray(r + given, r + given + INPUT));
  };
  function compare(t) {
    if (!gpu.draw()) throw new Error(`tick ${t}: not drawn by the GPU`);
    g.drawImage(gpu.canvas, 0, 0);
    const a = g.getImageData(0, 0, W, H).data, b = new Uint8ClampedArray(T.memory.buffer, T.web_rgba(W * H), 4 * W * H);
    let off = 0, block = 0;
    for (let y = 0; y < H; y += 16) for (let x = 0; x < W; x += 16) {
      const by = [0, 0, 0];
      let n = 0;
      for (let j = y; j < Math.min(H, y + 16); j++) for (let i = x; i < Math.min(W, x + 16); i++, n++) {
        let most = 0;
        for (let c = 0, k = 4 * (j * W + i); c < 3; c++, k++) { const d = a[k] - b[k]; by[c] += d; most = Math.max(most, Math.abs(d)); }
        off += most > 24;
      }
      block = Math.max(block, ...by.map((d) => Math.abs(d) / n));
    }
    off *= 100 / (W * H);
    sum.pictures++, sum.parts += block > sum.limit;
    if (off > sum.off) sum.off = off, sum.offAt = t;
    if (block > sum.block) sum.block = block, sum.blockAt = t;
    const score = block + 5 * off;
    if (worst.length < 4 || score > worst.at(-1).score) {
      worst.push({ t, score, pictures: [a.slice(), b.slice()] });
      worst.sort((p, q) => q.score - p.score), worst.length = Math.min(worst.length, 4);
    }
  }
  const tick = (M) => { M.gpu_draws?.(1); M.web_tick(W, H, 0); M.gpu_draws?.(0); };
  const same = () => { bytes(T).set(bytes(X)); T.web_arm(0); gpu.forget(); };
  /* a sized game's list ends with the fade: the game's own copy of the last picture, which T drew, is X's too */
  function faded() {
    const F = X.web_list() / 4 + 49, f = new Uint32Array(X.memory.buffer, 4 * F, 12), [last, stride, , h] = f;
    if (!last) return;
    bytes(X, last, 4 * stride * h).set(bytes(T, last, 4 * stride * h));
    f[11] = 1, gpu.forget();
  }
  function both(t, view, on) {                     /* on: T has played the tick before, and goes on from there */
    if (!on) same();
    for (const M of [X, T]) { give(M, t); if (view >= 0) M.gpu_view(view); tick(M); if (sized && M === X) faded(); }
    if (X.flop_hash() !== T.flop_hash()) throw new Error(`tick ${t}: the game plays otherwise listed than drawn`);
    const lacks = X.web_listed();
    if (lacks > 0) throw new Error(`tick ${t}: the frame lacks ${lacks} (render/list.h's FR_LACKS_)`);
    if (lacks === 0) compare(t);
  }
  const drawn = () => { if (sized) same(), tick(T); tick(X); };
  let before = false, running = false;             // the tick before was drawn, for this one; was played by both, for this one
  X.gpu_draws?.(0);
  for (let t = 0; t < ticks; t++) {
    give(X, t);
    if (!kept && X.gpu_state() >>> 0 !== state.getUint32(t * RECORD, true)) throw new Error(`tick ${t}: not the tape's play`);
    const hangs = !!X.gpu_runs && X.gpu_runs() !== 0;
    if (X.gpu_view && !hangs && t % EVERY === 0 && t + 1 < ticks) {
      const was = (sized && before ? [X, T] : [X]).map((M) => [M, bytes(M).slice()]);
      X.gpu_view(turn);
      drawn();
      both(t + 1, turn++, sized);
      for (const [M, all] of was) bytes(M).set(all);
    }
    const now = X.gpu_moment(), news = t % EVERY === 0 || !seen.has(now);
    seen.add(now);
    if (before || hangs) both(t, -1, hangs && running || sized && before);
    else if (news) drawn();
    else X.web_tick(W, H, 1);
    before = news && !before && !hangs, running = hangs;
  }
  const png = (p) => { g.putImageData(new ImageData(p, W, H), 0, 0); return canvas.toDataURL().split(",")[1]; };
  const gl = document.createElement("canvas").getContext("webgl2"), by = gl.getParameter(gl.getExtension("WEBGL_debug_renderer_info").UNMASKED_RENDERER_WEBGL);
  return { ...sum, by, worst: worst.map((w) => ({ t: w.t, gpu: png(w.pictures[0]), core: png(w.pictures[1]) })) };
}

let fail;
try {
  const page = await browser.page();
  await page("Page.enable");
  await page("Page.navigate", { url: `http://localhost:${server.address().port}/` });
  for (let i = 0; i < 100 && !(await page("Runtime.evaluate", { expression: "typeof flopGpu" })).result.value.startsWith("f"); i++)
    await new Promise((r) => setTimeout(r, 50));
  const r = await page("Runtime.evaluate", { expression: `(${play})(${every}, ${wide}, ${high})`, awaitPromise: true, returnByValue: true });
  if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description.split("\n")[0] ?? r.exceptionDetails.text);
  const s = r.result.value;
  rmSync(out, { recursive: true, force: true });
  mkdirSync(out, { recursive: true });
  for (const w of s.worst) for (const k of ["gpu", "core"]) writeFileSync(`${out}/${w.t}-${k}.png`, Buffer.from(w[k], "base64"));
  const words = `${s.ticks} ticks alike listed and drawn; of ${s.pictures} pictures, at most ${s.off.toFixed(2)}% of pixels off (tick ${s.offAt}), ` +
    `16 by 16 of them ${s.block.toFixed(1)} of 255 (tick ${s.blockAt}), ${s.parts} over ${s.limit}${process.env.FLOP_ANGLE ? `, by ${s.by}` : ""}`;
  if (s.off > 3 || s.block > 64 || s.parts > s.pictures / 50) fail = `${words}: the worst in ${out}/`;
  else console.log(`ok gpu: ${words}`);
} catch (e) {
  fail = e.message;
} finally {
  await browser.close();
  server.close(), server.closeAllConnections();
}
if (fail) console.log(`FAIL gpu: ${fail}`);
process.exit(fail ? 1 : 0);
