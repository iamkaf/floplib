// web/check.mjs: a game's web build played headless, to hold it to working
// in a browser: it boots, draws, takes input, makes sound, keeps its save
// across a reload, plays offline and goes full screen. A game's check runs
// it on what web/build made (its OUT/web); Chrome or Chromium, through
// web/chrome.mjs, plays it muted, with no window. Node 22 or later.
//
//   node floplib/web/check.mjs DIR [--needs LIST] [--steps FILE] [--size WxH]
//        [--shot FILE] [--keep] [--off PERCENT] [--gpu-shots DIR] [--times]
//
// DIR is served on localhost, a secure context, as a site would serve it,
// and the page is opened held (?hold): it ticks only when the check ticks
// it (window.flop.tick), so what it does is the same each time.
//
//   boot      the page starts with no error, the data file whole, and
//             after 120 ticks the picture holds more than one colour
//   input     from that tick, each device is tried on a copy of the
//             module's memory, its state put back after each try: 60 ticks
//             with the device doing nothing, against 60 with it pressed
//             (keys: Enter, Space, the arrows, WASD, ...; the mouse: moved
//             to the middle and pressed, captured where the core turns a
//             view by it; a finger: down in the middle and moved; a pad
//             with the standard mapping: A, Start, the pad's arrows, the
//             left stick; its press must also hide the mouse's pointer,
//             until the mouse moves). A device whose 60 ticks end otherwise, in
//             flop_hash or the picture, is taken. Captured, the mouse
//             taken back by the browser (on its Escape, which the page
//             never sees) must end 60 ticks as the page letting it go and
//             Escape tapped do. A try that ends the game (one that quits on
//             Escape) counts as ending so, and the next starts it again.
//   sound     the core's samples in those ticks are not all zero (or, all
//             silent, in the steps' ticks: a game that sounds only when
//             the player does something of its own); then the
//             loudest try's samples, played through each of the page's
//             three paths (the AudioWorklet, buffers on the sound's clock,
//             a ScriptProcessor: ?sound=), come out of its last node
//             (flop.out), rendered, not heard; and it started with no
//             key, as the page started (this Chrome lets a page's sound
//             start on its own, as an app's frame does)
//   save      on a fresh site, held: FILE's steps played (below), then the
//             page reloaded, which saves as the page goes (pagehide):
//             the save is in the browser's storage and the core takes it
//             (flop_keep says 1) as the page starts again
//   offline   where the page has its service worker (web/build --icons):
//             the server gone, the page still opens, and takes the save
//   install   where it has a manifest: Chrome finds nothing in the way of
//             installing it, and its icons come
//   controls  where the manifest gives on-screen controls (GAME_TOUCH):
//             none show on a desktop; each, by a finger on it (a stick
//             leant each way until one is taken), is tried as a device
//             above and must change the game; a key hides them, and a
//             pad's button
//   full      Alt+Enter takes the page full screen, and again back
//   gpu       where the page draws on the GPU (web/build --gpu; every part
//             above plays it with ?soft): the steps again, the page's
//             ticks listed and drawn by WebGL, each beside a second copy
//             of the module that draws its own picture from the same
//             input. flop_hash is the same on every tick; on one tick in
//             ten the page's picture is the module's: of their pixels, all
//             but --off in a hundred (5) within 24 of 255 in each channel,
//             and no 16 by 16 of them further than 16 off on average, so a
//             part missing is seen however small; and no frame is one the
//             page falls back to software for. Of the ticks not compared
//             WebGL draws only the one before each, and the module draws a
//             sized game's bands for no other: a picture made of the last
//             one is made of the same on both. Chrome draws the WebGL in
//             software here, alike on every machine. --gpu-shots DIR keeps
//             the worst tick's two pictures.
//
// --needs lists what must pass (boot always): any of keys, mouse, touch,
// pad, controls, sound, save, offline, install, full, gpu; "keys,sound" when not given.
// What is not needed is said, not failed; but gpu, the longest, is played
// only when it is needed, and with nothing else needed it is all that is
// played after the boot: a game may run it beside a run of the rest.
// --steps FILE is what the player
// does before the save, a JSON list, each {"tick": N, ...} with one of
//   "key": CODE, "down": B      a key (KeyboardEvent.code); without "down",
//                               pressed and let go a tick later
//   "click": [x, y]             the mouse pressed and let go a tick later,
//                               at that pixel of the picture
//   "touch": [[x, y], ...]      the fingers down at those pixels; [] lifts them
//   "pad": [BUTTONS, [AXES]]    a pad: BUTTONS a mask of the standard
//                               mapping's buttons, AXES its sticks (-1 to 1)
//   "control": NAME             an on-screen control's finger, by its label
//                               or "stick" ("stick:1,0" leant right), down
//                               and lifted a tick later
// and the ticks run to 60 past the last. --shot FILE keeps a PNG of the
// page after the boot's 120 ticks. --keep: a page whose files, steps and
// needs all passed before (kept in $XDG_CACHE_HOME/floplib/web) passes
// again without playing. --times says how long each part took, and the wait
// for a browser (web/chrome.mjs's turns) before them.
//
// After the boot, three pages play side by side: what the devices do, then
// the sound; the steps and their save; and the GPU's picture.
//
// The last line is "ok web: ..." or "FAIL web: ...", and the exit 0 or 1.
// No Chrome on the machine: "skip web: ..." and 0.
import { createServer } from "node:http";
import { readFileSync, readdirSync, existsSync, mkdirSync, writeFileSync, statSync } from "node:fs";
import { join, dirname } from "node:path";
import { createHash } from "node:crypto";
import { fileURLToPath } from "node:url";
import { chrome } from "./chrome.mjs";

const args = process.argv.slice(2);
let dir = null, needs = "keys,sound", stepsFile = null, size = "1280x720", shot = null, keep = false, off = 5, gpuShots = null, times = false;
for (let i = 0; i < args.length; i++) {
  const a = args[i];
  if (a === "--needs") needs = args[++i];
  else if (a === "--steps") stepsFile = args[++i];
  else if (a === "--size") size = args[++i];
  else if (a === "--shot") shot = args[++i];
  else if (a === "--keep") keep = true;
  else if (a === "--off") off = Number(args[++i]);
  else if (a === "--gpu-shots") gpuShots = args[++i];
  else if (a === "--times") times = true;
  else dir = a;
}
if (!dir || !existsSync(join(dir, "index.html"))) {
  console.error("usage: node web/check.mjs DIR [--needs LIST] [--steps FILE] [--size WxH] [--shot FILE] [--keep] [--times]\n" +
                "(DIR holds web/build's index.html)");
  process.exit(2);
}
const need = new Set(needs.split(",").filter(Boolean));
const PARTS = ["keys", "mouse", "touch", "pad", "controls", "sound", "save", "offline", "install", "full", "gpu"];
for (const n of need) if (!PARTS.includes(n)) { console.error(`web/check.mjs: --needs ${n}? (${PARTS.join(", ")})`); process.exit(2); }
const steps = stepsFile ? JSON.parse(readFileSync(stepsFile, "utf8")) : [];
const [vw, vh] = size.split("x").map(Number);

// --keep: the page's files, the steps, the needs and this check's own code, by their hash
const here = dirname(fileURLToPath(import.meta.url));
const sum = (() => {
  const h = createHash("sha256");
  for (const f of readdirSync(dir).sort()) if (statSync(join(dir, f)).isFile()) h.update(f + "\0").update(readFileSync(join(dir, f)));
  for (const f of ["check.mjs", "chrome.mjs"]) h.update(readFileSync(join(here, f)));
  h.update(JSON.stringify([[...need].sort(), steps, size, off]));
  return h.digest("hex");
})();
const kept = join(process.env.XDG_CACHE_HOME || join(process.env.HOME || "/tmp", ".cache"), "floplib", "web", sum);
if (keep && existsSync(kept)) {
  console.log(readFileSync(kept, "utf8").trim().replace(/^ok web: /, "ok web: kept, as it passed before: "));
  process.exit(0);
}

// The server: DIR on localhost; /__gone closes every connection after.
const types = { html: "text/html", js: "text/javascript", webmanifest: "application/manifest+json", png: "image/png", txt: "text/plain" };
function serve() {
  let gone = false;
  const server = createServer((q, s) => {
    const p = new URL(q.url, "http://x").pathname;
    if (gone || p === "/__gone") { gone = true; q.socket.destroy(); return; }
    const name = p === "/" ? "index.html" : p.slice(1);
    let body;
    try { body = readFileSync(join(dir, name)); } catch { s.writeHead(404).end(); return; }
    s.writeHead(200, { "content-type": types[name.split(".").pop()] || "application/octet-stream", "cache-control": "no-cache" });
    s.end(body);
  });
  return new Promise(r => server.listen(0, "127.0.0.1", () => r({ url: `http://localhost:${server.address().port}/`, server })));
}

const listed = readFileSync(join(dir, "index.html"), "utf8").includes("function flopGpu(");   /* web/build --gpu's */
const began = performance.now(), took = {};
const timed = async (what, f) => { const at = performance.now(); try { return await f(); } finally { took[what] = (performance.now() - at) / 1000; } };
const browser = await chrome({ size: [vw, vh], gl: listed });
if (!browser) { console.log("skip web: no Chrome or Chromium on this machine"); process.exit(0); }
const servers = [];
const HOLD = listed ? "?hold&soft" : "?hold";      /* the core's own picture, whose pixels the parts below read */
const said = {}, fails = [];
const sleep = ms => new Promise(r => setTimeout(r, ms));
function result(part, ok, words) {
  said[part] = (ok ? "" : "NOT ") + words;
  if (!ok && (part === "boot" || need.has(part))) fails.push(`${part}: ${words}`);
  console.log(`${ok ? "ok  " : need.has(part) || part === "boot" ? "FAIL" : "--  "} ${part}: ${words}`);
}

// A pad of the standard mapping the page reads through getGamepads, there
// only while the check holds it so; and a still of the page.
const PAD = `(() => {
  const pad = { id: "web/check.mjs", index: 0, connected: true, mapping: "standard", timestamp: 1, vibrationActuator: null,
    buttons: Array.from({ length: 17 }, () => ({ pressed: false, touched: false, value: 0 })), axes: [0, 0, 0, 0] };
  let on = false;
  window.__pad = (b, a) => { on = b !== null; pad.buttons.forEach((x, i) => { x.pressed = x.touched = !!(b & 1 << i); x.value = x.pressed ? 1 : 0; });
    pad.axes = a || [0, 0, 0, 0]; pad.timestamp++; };
  Object.defineProperty(Navigator.prototype, "getGamepads", { configurable: true, value: () => [on ? pad : null, null, null, null] });
})()`;
// And whether the page has the mouse captured, as its own handler has been told.
const LOCK = `document.addEventListener("pointerlockchange", () => { window.__locked = !!document.pointerLockElement; })`;
// The check's half in the page: a copy of the module's memory, ticks with
// their sound, kept from a hush() on where asked (all of it, or from the first that
// is not silent, two seconds), and the state the ticks end in.
const HELP = `window.__c = (() => {
  const X = flop.exports, N = X.web_info(3) / X.web_info(2) * X.web_info(4);
  let snap = null, kept = [], loud = 0;
  const over = document.getElementById("ended"), ended = () => over.style.display === "flex";
  return {
    snap() { snap = new Uint8Array(X.memory.buffer).slice(); return snap.length; },
    put() { if (ended()) over.dispatchEvent(new Event("pointerup"));   /* the page plays again, as on a tap */
            const m = X.memory; if (m.buffer.byteLength < snap.length) m.grow((snap.length - m.buffer.byteLength) / 65536);
            new Uint8Array(m.buffer).set(snap); },
    hush() { kept = [], loud = 0; },
    run(n, keep) { let e = 0;
      for (let i = 0; i < n; i++) { flop.tick(1); const a = new Int16Array(X.memory.buffer, X.web_audio(), N);
        let t = 0; for (let k = 0; k < N; k++) t += Math.abs(a[k]);
        e += t;
        if (keep === "all" || keep && (t || kept.length) && kept.length < 120) kept.push(Array.from(a)), loud += t; }
      return e; },
    heard() { return { e: loud, got: kept }; },
    state() { const [w, h] = flop.size, px = new Uint32Array(X.memory.buffer, X.web_pixels(), w * h); let p = 2166136261;
      for (let i = 0; i < px.length; i++) p = Math.imul(p ^ px[i], 16777619) >>> 0;
      return (X.flop_hash() >>> 0).toString(16) + "/" + p.toString(16) + (ended() ? "/ended" : ""); },
    colours() { const [w, h] = flop.size, px = new Uint32Array(X.memory.buffer, X.web_pixels(), w * h), s = new Set();
      for (let i = 0; i < px.length && s.size < 8; i += 7) s.add(px[i] & 0xffffff); return s.size; },
    want() { return X.flop_want(); },
  };
})(), 0`;

async function open(url, S) {
  S ||= await browser.page();
  const errors = [];
  S.on(m => {
    if (m.method === "Runtime.exceptionThrown") errors.push(m.params.exceptionDetails.exception?.description || m.params.exceptionDetails.text);
    if (m.method === "Runtime.consoleAPICalled" && m.params.type === "error") errors.push(m.params.args.map(a => a.value ?? a.description).join(" "));
  });
  await S("Runtime.enable");
  await S("Page.enable");
  await S("Emulation.setDeviceMetricsOverride", { width: vw, height: vh, deviceScaleFactor: 1, mobile: false });
  await S("Emulation.setFocusEmulationEnabled", { enabled: true });   /* each page in front, whatever the others do */
  for (const source of [PAD, LOCK]) await S("Page.addScriptToEvaluateOnNewDocument", { source });
  const ev = async (expression, awaitPromise = false) => {
    const r = await S("Runtime.evaluate", { expression, returnByValue: true, awaitPromise });
    if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description || r.exceptionDetails.text);
    return r.result.value;
  };
  /* whether it is so, asked in the page until it is, or for ms */
  const until = (what, ms) => ev(`(async () => { const t = performance.now();
    while (!(${what}) && performance.now() - t < ${ms}) await new Promise(r => setTimeout(r, 5));
    return !!(${what}); })()`, true);
  const page = { S, ev, errors, until };
  page.go = async u => {
    await S("Page.navigate", { url: u });
    for (const t = performance.now(); performance.now() - t < 60000;) {
      if (await ev("!!window.flop").catch(() => false)) { await ev(HELP); return true; }
      if (errors.length) return false;
      await sleep(20);
    }
    return false;
  };
  page.ok = await page.go(url);
  return page;
}

// what a device does, by the check's own events: real ones through
// DevTools, so the page's own handlers take them
const KEYS = { Enter: "Enter", Space: " ", ArrowUp: "ArrowUp", ArrowDown: "ArrowDown", ArrowLeft: "ArrowLeft", ArrowRight: "ArrowRight",
  KeyW: "w", KeyA: "a", KeyS: "s", KeyD: "d", KeyZ: "z", KeyX: "x", KeyE: "e", KeyF: "f", ShiftLeft: "Shift", Tab: "Tab", Digit1: "1" };
const key = (S, code, down, mods = 0) => S("Input.dispatchKeyEvent", { type: down ? "rawKeyDown" : "keyUp", code, key: KEYS[code] || code, modifiers: mods });
const mouse = (S, type, x, y, buttons = 0) => S("Input.dispatchMouseEvent", { type, x, y, button: type === "mouseMoved" ? "none" : "left",
  buttons, clickCount: type === "mouseMoved" ? 0 : 1 });
const touch = (S, type, pts) => S("Input.dispatchTouchEvent", { type, touchPoints: pts.map(([x, y], i) => ({ x, y, id: i + 1, radiusX: 4, radiusY: 4, force: 1 })) });

// the steps played on page Q, held, from its first tick to 60 past the last
// of them, by ticks(n), n at a time where nothing is done between
async function play(Q, ticks) {
  const last = steps.reduce((m, s) => Math.max(m, s.tick), 0);
  const at = await Q.ev("flop.at(0, 0).concat(flop.at(1, 1))");
  const px = (x, y) => [at[0] + (x * (at[2] - at[0])), at[1] + (y * (at[3] - at[1]))];
  for (let t = 0; t <= last + 60;) {
    for (const st of steps.filter(s => s.tick === t)) {
      if (st.key) {
        if (st.down !== false) await key(Q.S, st.key, true);
        if (st.down === undefined) { await ticks(1); await key(Q.S, st.key, false); }
        else if (st.down === false) await key(Q.S, st.key, false);
      } else if (st.click) {
        const [x, y] = px(...st.click);
        await mouse(Q.S, "mouseMoved", x, y); await mouse(Q.S, "mousePressed", x, y, 1);
        await ticks(1); await mouse(Q.S, "mouseReleased", x, y);
      } else if (st.touch) {
        await Q.S("Emulation.setTouchEmulationEnabled", { enabled: true, maxTouchPoints: 5 });
        await touch(Q.S, st.touch.length ? "touchStart" : "touchEnd", st.touch.map(p => px(...p)));
      } else if (st.pad) await Q.ev(`__pad(${st.pad[0]}, ${JSON.stringify(st.pad[1] || [0, 0, 0, 0])}), 0`);
      else if (st.control) {
        const [name, lean] = st.control.split(":"), [dx, dy] = lean ? lean.split(",").map(Number) : [0, 0];
        const c = (await Q.ev("flop.controls")).find(c => c.label === name || c.kind === name);
        if (!c) throw new Error(`steps: no control ${name} on the page`);
        await Q.S("Emulation.setTouchEmulationEnabled", { enabled: true, maxTouchPoints: 5 });
        await touch(Q.S, "touchStart", [[c.x + dx * c.r, c.y + dy * c.r]]);
        await ticks(1); await touch(Q.S, "touchEnd", []);
      }
    }
    const next = Math.min(last + 61, t + 30, ...steps.map(s => s.tick).filter(k => k > t));
    await ticks(next - t);
    t = next;
  }
}

// The part gpu's half in the page: a second copy of the module, its memory
// the page's own at the start, never armed (web_arm), given each tick the
// input the page gave its own. run(n) plays n ticks: the first after which
// the two are not in one state, and the first whose frame was not listed; on
// one in ten it compares the page's picture with the copy's (look()). Those
// and the tick before each are drawn, by WebGL and in the copy; so is one
// that lacks something, for the page to say what, and one that keeps its
// picture for another (render/pass.h's fr_hold). In the tick before, a
// sized game's copy of the last picture (list.h's struct fr_fade) is the twin's in the page
// too: neither drew the ones between.
const TWIN = `(async () => {
  const bytes = Uint8Array.from(atob(document.getElementById("core").textContent), c => c.charCodeAt(0));
  const X = flop.exports, T = (await WebAssembly.instantiate(bytes, {})).instance.exports;
  T.memory.grow((X.memory.buffer.byteLength - T.memory.buffer.byteLength) / 65536);
  new Uint8Array(T.memory.buffer).set(new Uint8Array(X.memory.buffer));
  T.web_arm(0);
  const copy = (from, to, at, n) => new Uint8Array(to.memory.buffer, at, n).set(new Uint8Array(from.memory.buffer, at, n));
  const g = document.getElementById("screen").getContext("2d");
  const sized = X.web_info(8), words = () => new Uint32Array(X.memory.buffer);
  const keeps = () => { const m = words(), L = X.web_list() >> 2, n = m[L + 14]; return n > 0 && m[(m[L + 13] >> 2) + 24 * (n - 1)] === 34; };
  function faded() {
    const f = words().subarray((X.web_list() >> 2) + 49), [last, stride, , h] = f;
    if (last) copy(T, X, last, 4 * stride * h), f[11] = 1, flop.forget();
  }
  let t = 0, worst = { off: -1 };
  window.__twin = {
    run(n) {
      const r = { state: 0, drawn: 0, looks: [] };
      while (n--) {
        const seen = t % 10 === 0, w = this.tick(seen || t % 10 === 9);
        if (w && !r[w]) r[w] = t;
        if (seen) r.looks.push(this.look());
      }
      return r;
    },
    tick(near) {
      flop.tick(1, false);
      const lacks = X.web_listed();
      if (sized && near && lacks === 0 && t % 10 === 9) faded();
      copy(X, T, X.web_input(), 228); copy(X, T, X.web_touch(), 64); copy(X, T, X.web_time(), 264);
      if (T.flop_touch) T.flop_touch(T.web_touch());
      if (T.flop_time) T.flop_time(T.web_time());
      const [w, h] = flop.size;
      T.web_tick(w, h, near ? 0 : 2);
      if (T.flop_save(T.web_slot(), 0) > 0) T.flop_saved(0);
      if (near || lacks || keeps()) flop.show();
      t++;
      return X.flop_hash() !== T.flop_hash() ? "state" : lacks < 0 ? "drawn" : "";
    },
    look() {
      const [w, h] = flop.size, a = g.getImageData(0, 0, w, h).data, b = new Uint8ClampedArray(T.memory.buffer, T.web_rgba(w * h), 4 * w * h);
      let off = 0, block = 0, at = null;
      for (let y = 0; y < h; y += 16) for (let x = 0; x < w; x += 16) {
        const sum = [0, 0, 0];
        let n = 0;
        for (let j = y; j < Math.min(h, y + 16); j++) for (let i = x; i < Math.min(w, x + 16); i++, n++) {
          let most = 0;
          for (let c = 0; c < 3; c++) { const d = a[4 * (j * w + i) + c] - b[4 * (j * w + i) + c]; sum[c] += d; most = Math.max(most, Math.abs(d)); }
          off += most > 24;
        }
        const m = Math.max(...sum.map(v => Math.abs(v) / n));
        if (m > block) block = m, at = [x, y];
      }
      const r = { tick: t, off: 100 * off / (w * h), block, at };
      if (r.block + r.off > (worst.block || 0) + worst.off) worst = { ...r, gpu: a, core: b.slice() };
      return r;
    },
    shots() {
      const [w, h] = flop.size;
      return [worst.gpu, worst.core].map(p => { const c = document.createElement("canvas"); c.width = w, c.height = h;
        c.getContext("2d").putImageData(new ImageData(p, w, h), 0, 0); return c.toDataURL().split(",")[1]; });
    },
  };
})()`;

const rest = need.size !== 1 || !need.has("gpu");   /* the parts but gpu are played */
let code = 0;
try {
  /* the devices' page is made last, and none after it until they are tried: Chrome gives
     the mouse and full screen only to the page in front */
  const tabs = {};
  await timed("the wait for a browser", async () => { for (const k of ["gpu", "save", "devices"]) tabs[k] = await browser.page(); });
  const { url, server } = await serve();
  servers.push(server);
  let P, S, ev, until, alone, loud = { e: 0, got: null };
  await timed("boot", boot);
  if (fails.length) throw new Error("");

  // three pages side by side, each its own parts: what fails in one leaves the others to end
  let heard;                           /* what the steps sounded, once they are played */
  const stepped = new Promise(r => heard = r), none = { e: 0, got: [] };
  const beside = (what, f) => timed(what, f).catch(e => { if (!fails.includes(e.message)) fails.push(e.message); });
  const parts = [];
  if (rest) parts.push(beside("devices and sound", async () => { await input(); await sound(); await install(); }),
    beside("steps, save and offline", save).finally(() => heard(none)));
  else console.log("--   the rest: not played, as --needs asks for gpu alone");
  if (need.has("gpu")) parts.push(beside("gpu", picture));
  else console.log("--   gpu: not played, as --needs does not ask for it");
  await Promise.all(parts);
  if (P.errors.length) fails.push(`the page's errors: ${P.errors.join("; ")}`);

  async function boot() {
    P = await open(url + HOLD, tabs.devices);
    ({ S, ev, until } = P);
    if (!P.ok) throw new Error("the page did not start: " + (P.errors[0] || "no window.flop in a minute"));
    const bad = await ev("flop.bad");
    await ev("__c.run(120)");
    const colours = await ev("__c.colours()");
    result("boot", !bad && colours > 1 && !P.errors.length,
      bad ? "the data file is damaged (flop_load)" : P.errors.length ? P.errors[0] : colours > 1 ? `120 ticks, the picture ${await ev("flop.size.join(' by ')")}` : "the picture is one colour after 120 ticks");
    alone = await ev(`(async () => { for (let i = 0; i < 500 && !(flop.node && flop.audio?.state === "running"); i++) await new Promise(r => setTimeout(r, 20));
      return !!flop.node && flop.audio?.state === "running"; })()`, true);   /* the sound, before any key: the page's own start */
    if (shot) writeFileSync(shot, Buffer.from((await S("Page.captureScreenshot", { format: "png" })).data, "base64"));
  }

  // what each device does, and full screen
  async function input() {
    // input, on copies of the memory at tick 120
    await ev("__c.snap()");
    const [mx, my] = await ev("flop.at(flop.size[0] >> 1, flop.size[1] >> 1)");
    const want = await ev("__c.want()");
    /* 60 ticks from there, and how they end: with nothing done, and with a device's press, whose sound is kept if it is the loudest yet */
    const start = async setup => { await ev("__c.put()"); if (setup) await setup(); };
    const still = async setup => { await start(setup); return ev("__c.run(60), __c.state()"); };
    async function pressed(setup, act, undo) {
      await start(setup);
      await ev("__c.hush()");
      if (act) await act();
      let e = await ev("__c.run(10, 'all')");
      if (undo) await undo();
      e += await ev("__c.run(50, 'all')");
      const end = await ev("__c.state()");
      if (e > loud.e) loud = { e, got: (await ev("__c.heard()")).got };
      return end;
    }
    /* a part's tries are held to one play of nothing done, played again after a try that ended otherwise, for what the tries before it left in the page */
    async function tryAll(part, tries) {
      let quiet = null;
      for (const [what, setup, act, undo] of tries) {
        const first = quiet === null;
        if (first) quiet = await still(setup);
        const end = await pressed(setup, act, undo);
        if (end === quiet || !first && end === (quiet = await still(setup))) continue;
        if (what) result(part, true, what);
        return true;
      }
      return false;
    }
    // keys
    if (!await tryAll("keys", Object.keys(KEYS).map(c => [`taken (${c})`, null, () => key(S, c, true), () => key(S, c, false)])))
      result("keys", false, "no key changed the game in 60 ticks");
    // the mouse: captured where the core turns a view by it
    const looks = !!(want & 4);
    const mouseTries = [[looks ? "taken, captured (FLOP_WANT_MOUSE)" : "taken (pressed in the middle)", null, async () => {
      await mouse(S, "mouseMoved", mx, my);
      await mouse(S, "mousePressed", mx, my, 1);
      if (looks) {                       /* the first press captures it: then a press and a turn */
        await mouse(S, "mouseReleased", mx, my);
        await until("window.__locked", 1000);
        await mouse(S, "mousePressed", mx, my, 1);
      }
      await mouse(S, "mouseMoved", mx + 40, my + 10, 1);
    }, async () => {
      await mouse(S, "mouseReleased", mx + 40, my + 10);
      await mouse(S, "mouseMoved", mx + 80, my + 20);
      if (looks) await ev("flop.release(), 0");
    }]];
    if (!await tryAll("mouse", mouseTries)) result("mouse", false, looks ? "the game wants the mouse captured, and nothing changed: is Pointer Lock refused?" : "a press in the middle changed nothing in 60 ticks");
    if (looks) said.mouse += `; captured: ${await ev("document.pointerLockElement ? 'yes' : 'no'")}`;
    // captured, the browser takes the mouse back (its Escape, which the page
    // never sees): the same 60 ticks as the page letting it go and Escape tapped
    if (looks) {
      const capture = async () => {
        for (let i = 0; i < 20; i++) {
          await mouse(S, "mouseMoved", mx, my); await mouse(S, "mousePressed", mx, my, 1); await mouse(S, "mouseReleased", mx, my);
          if (await until("window.__locked", 100)) return true;
        }
        return false;
      };
      await ev("__c.put()");
      if (await capture()) {
        await ev("document.exitPointerLock(), 0");
        await sleep(400);                /* past the shell's guard on a second Escape */
        const back = await ev("__c.run(60), __c.state()");
        await ev("__c.put()");
        await capture();
        await ev("flop.release(), 0");
        await until("!window.__locked", 1000);
        await key(S, "Escape", true); await key(S, "Escape", false);
        const esc = await ev("__c.run(60), __c.state()");
        await sleep(400);
        result("mouse", back === esc, back === esc ? said.mouse + "; the browser taking it back is Escape" :
          "the browser taking the captured mouse back is not Escape tapped, to the core");
      } else result("mouse", false, "captured once, then not again: the browser taking it back not tried");
    }
    // a finger
    const fingerOn = async () => { await S("Emulation.setTouchEmulationEnabled", { enabled: true, maxTouchPoints: 5 }); };
    const touched = await tryAll("touch", [["taken (a finger in the middle)", fingerOn, async () => {
      await touch(S, "touchStart", [[mx, my]]); await touch(S, "touchMove", [[mx + 30, my]]);
    }, async () => { await touch(S, "touchMove", [[mx + 60, my]]); await touch(S, "touchEnd", []); }]]);
    await S("Emulation.setTouchEmulationEnabled", { enabled: false });
    if (!touched) result("touch", false, "a finger in the middle changed nothing in 60 ticks");
    // a pad
    const padOn = async () => ev("__pad(0), 0");
    const padTries = [[0, "A"], [9, "Start"], [12, "up"], [15, "right"], [1, "B"], [-1, "the left stick"]].map(([b, name]) =>
      [`taken (${name})`, padOn, () => ev(b < 0 ? "__pad(0, [0.9, 0, 0, 0]), 0" : `__pad(${1 << b}), 0`), padOn]);
    const padded = await tryAll("pad", padTries);
    // its press has the mouse's pointer go, and the mouse moved brings it back
    const pointer = `document.querySelector("canvas").style.cursor`;
    await ev("__pad(1 << 13), flop.tick(1), __pad(0), flop.tick(1), 0");
    const hid = await ev(pointer) === "none";
    for (const x of [mx, mx + 60]) await mouse(S, "mouseMoved", x, my);
    await ev("flop.tick(1), 0");
    const seen = await ev(pointer) !== "none";
    if (padded && !(hid && seen)) result("pad", false, hid ? "the mouse's pointer stays hidden as it moves, after a pad" : "the mouse's pointer stays shown as a pad is used");
    await ev("__pad(null), 0");
    if (!padded) result("pad", false, "no button or stick of a standard pad changed the game in 60 ticks");

    // the on-screen controls: shown for the tries, as on a phone
    const controls = await ev("flop.controls");
    if (!controls.length) result("controls", false, "none (the manifest has no GAME_TOUCH)");
    else {
      const desk = await ev("flop.shown");
      const shownOn = async () => { await fingerOn(); await ev("flop.shown = true"); };
      const dead = [];
      for (const c of controls) {
        const leans = c.kind === "stick" ? [[0.9, 0], [-0.9, 0], [0, -0.9], [0, 0.9]] : [[0, 0]];
        if (!await tryAll("--", leans.map(([dx, dy]) => ["", shownOn,
          () => touch(S, "touchStart", [[c.x + dx * c.r, c.y + dy * c.r]]), () => touch(S, "touchEnd", [])])))
          dead.push(c.label || c.kind);
      }
      await ev("flop.shown = true");
      await key(S, "F13", true); await key(S, "F13", false);
      const byKey = !await ev("flop.shown");
      await ev("flop.shown = true; __pad(1), flop.tick(1), __pad(null), 0");
      const byPad = !await ev("flop.shown");
      await S("Emulation.setTouchEmulationEnabled", { enabled: false });
      await ev("flop.shown = false");
      const names = controls.map(c => c.label || c.kind).join(", ");
      result("controls", !desk && !dead.length && byKey && byPad, desk ? "shown on a desktop, with no finger" :
        dead.length ? `a finger on ${dead.join(", ")} changed nothing in 60 ticks` :
        !byKey ? "still shown after a key" : !byPad ? "still shown after a pad's button" :
        `${controls.length}, each taken by a finger (${names}); hidden on a desktop, by a key and by a pad`);
    }

    // full screen: Alt+Enter, and again
    await key(S, "Enter", true, 1); await key(S, "Enter", false, 1);
    const full = await until("document.fullscreenElement", 2000);
    await key(S, "Enter", true, 1); await key(S, "Enter", false, 1);
    const back = await until(`!document.fullscreenElement && innerWidth === ${vw} && innerHeight === ${vh}`, 2000);
    result("full", full && back, full ? back ? "Alt+Enter, and back" : "Alt+Enter, and it stayed full screen" : "Alt+Enter took nothing full screen");
    await ev("__c.put(); 0");
  }

  // the steps, on a site of their own (an empty storage), then the save; if
  // every try of a device was silent, the sound takes their samples
  async function save() {
    const site = await serve();
    servers.push(site.server);
    const V = await open(site.url + HOLD, tabs.save);
    if (!V.ok) {
      result("save", false, "the page did not start on a second site");
      return;
    }
    await play(V, n => V.ev(`__c.run(${n}, "from the first")`));
    heard(await V.ev("__c.heard()"));
    const before = await V.ev("localStorage.getItem(flop.save) || ''");
    const again = await V.go(site.url + HOLD);
    const after = await V.ev("localStorage.getItem(flop.save) || ''").catch(() => "");
    const took = again ? await V.ev("flop.kept") : 0;
    result("save", !!after && took === 1, !after ? "no save written by the steps or as the page went" :
      took === 1 ? `${Buffer.from(after, "base64").length} bytes kept in localStorage${before ? "" : " as the page went"}, taken again on reload` :
      `kept in localStorage, but flop_keep said ${took} on reload`);

    // offline: the service worker's, the server gone
    if (!existsSync(join(dir, "sw.js"))) result("offline", false, "no sw.js (web/build --icons makes it)");
    else {
      /* its worker at work, which the next page opened is given; this one may have come before it, and never be */
      const ready = await V.until("window.__sw?.active?.state === 'activated' || (navigator.serviceWorker.getRegistration().then(r => window.__sw = r), false)", 60000).catch(() => false);
      await V.ev(`fetch("__gone").catch(() => 0), 0`);
      const off = ready && await V.go(site.url + HOLD);
      const offKept = off ? await V.ev("flop.kept") : 0;
      result("offline", off, off ? `opens with the server gone${after ? offKept === 1 ? ", and takes its save" : ", but its save not" : ""}` :
        ready ? "the page did not open with the server gone" : "its service worker not at work in a minute");
    }
  }

  // the sound: the core's, then each path's
  async function sound() {
    const fromSteps = !loud.e && (await stepped).e > 0;
    if (fromSteps) loud = await stepped;
    if (!loud.e) result("sound", false, "the core's samples were all zero in every try" + (steps.length ? " and in the steps" : ""));
    else {
      const heard = await Promise.all(["worklet", "buffers", "script"].map(async path => {
        const Q = path === "worklet" ? P : await open(url + HOLD + "&sound=" + path);
        if (!Q.ok) return `${path}: the page did not start`;
        await key(Q.S, "F13", true); await key(Q.S, "F13", false);   /* a key that is no game's: the page's sound starts */
        const peak = await Q.ev(`(async () => {
          for (let i = 0; i < 500 && !(flop.node && flop.out && flop.audio.state === "running"); i++) await new Promise(r => setTimeout(r, 20));
          if (!flop.out) return -1;
          const a = flop.audio.createAnalyser(), buf = new Float32Array(2048), got = ${JSON.stringify(loud.got)};
          a.fftSize = 2048; flop.out.connect(a);
          let peak = 0, n = 0;
          const look = setInterval(() => { a.getFloatTimeDomainData(buf); for (const v of buf) peak = Math.max(peak, Math.abs(v)); }, 10);
          await new Promise(done => { const t = setInterval(() => {
            if (n < got.length) { const s = got[n++], f = new Float32Array(s.length); for (let i = 0; i < s.length; i++) f[i] = s[i] / 32768;
                                  flop.play(f); }
            else { clearInterval(t); setTimeout(done, 400); } }, 1000 / 60); });
          clearInterval(look);
          return peak; })()`, true);
        if (Q !== P) await Q.S("Page.close").catch(() => {});
        return peak > 1e-4 ? `${path} ${peak.toFixed(3)}` : `${path}: ${peak < 0 ? "no sound started" : "silent"}`;
      }));
      const all = heard.every(h => /^\w+ [\d.]+$/.test(h));
      result("sound", all && alone, `the core's${fromSteps ? ", in the steps," : ","} played through each path, peak: ${heard.join(", ")}; ` +
        (alone ? "started with the page, with no key" : "it did not start with the page, with no key (Floppy Club plays a page so)"));
    }
  }

  // install: what Chrome says, on the first site
  async function install() {
    if (!existsSync(join(dir, "manifest.webmanifest"))) result("install", false, "no manifest.webmanifest (web/build --icons makes it)");
    else {
      const m = await S("Page.getAppManifest"), ie = await S("Page.getInstallabilityErrors");
      const errs = [...m.errors.map(e => e.message), ...ie.installabilityErrors.map(e => e.errorId)];
      const icons = JSON.parse(readFileSync(join(dir, "manifest.webmanifest"), "utf8")).icons || [];
      const missing = [];
      for (const i of icons) if (!await ev(`fetch(${JSON.stringify(i.src)}).then(r => r.ok, () => false)`, true)) missing.push(i.src);
      result("install", !errs.length && !missing.length, errs.length ? errs.join("; ") : missing.length ? `its icons not served: ${missing.join(", ")}` :
        `installable, ${icons.length} icons`);
    }
  }

  // the GPU's picture, on a site of its own
  async function picture() {
    if (!listed) {
      result("gpu", false, "the page draws in software (web/build --gpu makes one that does not)");
      return;
    }
    const own = await serve();
    servers.push(own.server);
    const G = await open(own.url + "?hold&anygl", tabs.gpu), looks = [];
    let state = 0, drawn = 0, t = 0;
    if (G.ok && await G.ev("flop.drawn") === "gpu") {
      await G.ev(TWIN, true);
      await play(G, async n => {
        const r = await G.ev(`__twin.run(${n})`);
        state ||= r.state, drawn ||= r.drawn, t += n;
        looks.push(...r.looks);
      });
    }
    const by = await G.ev("flop.drawn").catch(() => "the page did not start");
    const worst = k => looks.reduce((m, l) => l[k] > m[k] ? l : m, looks[0]);
    if (gpuShots && looks.length) {
      mkdirSync(gpuShots, { recursive: true });
      (await G.ev("__twin.shots()")).forEach((b, i) => writeFileSync(join(gpuShots, ["gpu.png", "core.png"][i]), Buffer.from(b, "base64")));
    }
    if (G.errors.length) result("gpu", false, G.errors[0]);
    else if (by !== "gpu" || drawn) result("gpu", false, `drawn by the core${drawn ? ", from tick " + drawn : ""}: ${by}`);
    else if (state) result("gpu", false, `the game plays otherwise listed than drawn, from tick ${state}`);
    else {
      const o = worst("off"), b = worst("block");
      result("gpu", o.off <= off && b.block <= 16, `${t} ticks alike listed and drawn; of ${looks.length} pictures, at most ${o.off.toFixed(2)}% of pixels off (tick ${o.tick}), ` +
        `16 by 16 of them ${b.block.toFixed(1)} of 255 (tick ${b.tick}${b.at ? `, at ${b.at.join(", ")}` : ""})`);
    }
  }
} catch (e) {
  if (e.message) fails.push(e.message);
} finally {
  await browser.close();
  for (const s of servers) { s.close(); s.closeAllConnections(); }
}
if (times) console.log(`     times: ${Object.entries(took).map(([k, v]) => `${k} ${v.toFixed(1)} s`).join(", ")}, all ${((performance.now() - began) / 1000).toFixed(1)} s`);
if (fails.length) { console.log(`FAIL web: ${fails.join("; ")}`); code = 1; }
else {
  const line = `ok web: ${dir}: ${["boot", ...PARTS].filter(k => said[k] && !said[k].startsWith("NOT")).join(", ")}`;
  console.log(line);
  if (keep) { mkdirSync(dirname(kept), { recursive: true }); writeFileSync(kept, line + "\n"); }
}
process.exit(code);
