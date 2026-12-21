// web/check.mjs: a game's web build played headless, to hold it to working
// in a browser: it boots, draws, takes input, makes sound, keeps its save
// across a reload, plays offline and goes full screen. A game's check runs
// it on what web/build made (its OUT/web); Chrome or Chromium, through
// web/chrome.mjs, plays it muted, with no window. Node 22 or later.
//
//   node floplib/web/check.mjs DIR [--needs LIST] [--steps FILE] [--size WxH]
//        [--shot FILE] [--keep] [--off PERCENT] [--gpu-shots DIR]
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
//             page falls back to software for. Chrome draws the WebGL in
//             software here, alike on every machine. --gpu-shots DIR keeps
//             the worst tick's two pictures.
//
// --needs lists what must pass (boot always): any of keys, mouse, touch,
// pad, controls, sound, save, offline, install, full, gpu; "keys,sound" when not given.
// What is not needed is said, not failed. --steps FILE is what the player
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
// again without playing.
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
let dir = null, needs = "keys,sound", stepsFile = null, size = "1280x720", shot = null, keep = false, off = 5, gpuShots = null;
for (let i = 0; i < args.length; i++) {
  const a = args[i];
  if (a === "--needs") needs = args[++i];
  else if (a === "--steps") stepsFile = args[++i];
  else if (a === "--size") size = args[++i];
  else if (a === "--shot") shot = args[++i];
  else if (a === "--keep") keep = true;
  else if (a === "--off") off = Number(args[++i]);
  else if (a === "--gpu-shots") gpuShots = args[++i];
  else dir = a;
}
if (!dir || !existsSync(join(dir, "index.html"))) {
  console.error("usage: node web/check.mjs DIR [--needs LIST] [--steps FILE] [--size WxH] [--shot FILE] [--keep]\n" +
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
// The check's half in the page: a copy of the module's memory, ticks with
// their sound, and the state the ticks end in.
const HELP = `window.__c = (() => {
  const X = flop.exports, N = X.web_info(3) / X.web_info(2) * X.web_info(4);
  let snap = null;
  const over = document.getElementById("ended"), ended = () => over.style.display === "flex";
  return {
    snap() { snap = new Uint8Array(X.memory.buffer).slice(); return snap.length; },
    put() { if (ended()) over.dispatchEvent(new Event("pointerup"));   /* the page plays again, as on a tap */
            const m = X.memory; if (m.buffer.byteLength < snap.length) m.grow((snap.length - m.buffer.byteLength) / 65536);
            new Uint8Array(m.buffer).set(snap); },
    run(n, keep) { let e = 0; const got = keep ? [] : null;
      for (let i = 0; i < n; i++) { flop.tick(1); const a = new Int16Array(X.memory.buffer, X.web_audio(), N);
        for (let k = 0; k < N; k++) e += Math.abs(a[k]);
        if (got) got.push(Array.from(a)); }
      return { e, got }; },
    state() { const [w, h] = flop.size, px = new Uint32Array(X.memory.buffer, X.web_pixels(), w * h); let p = 2166136261;
      for (let i = 0; i < px.length; i++) p = Math.imul(p ^ px[i], 16777619) >>> 0;
      return (X.flop_hash() >>> 0).toString(16) + "/" + p.toString(16) + (ended() ? "/ended" : ""); },
    colours() { const [w, h] = flop.size, px = new Uint32Array(X.memory.buffer, X.web_pixels(), w * h), s = new Set();
      for (let i = 0; i < px.length && s.size < 8; i += 7) s.add(px[i] & 0xffffff); return s.size; },
    want() { return X.flop_want(); },
  };
})(), 0`;

async function open(url) {
  const S = await browser.page();
  const errors = [];
  S.on(m => {
    if (m.method === "Runtime.exceptionThrown") errors.push(m.params.exceptionDetails.exception?.description || m.params.exceptionDetails.text);
    if (m.method === "Runtime.consoleAPICalled" && m.params.type === "error") errors.push(m.params.args.map(a => a.value ?? a.description).join(" "));
  });
  await S("Runtime.enable");
  await S("Page.enable");
  await S("Emulation.setDeviceMetricsOverride", { width: vw, height: vh, deviceScaleFactor: 1, mobile: false });
  await S("Page.addScriptToEvaluateOnNewDocument", { source: PAD });
  const ev = async (expression, awaitPromise = false) => {
    const r = await S("Runtime.evaluate", { expression, returnByValue: true, awaitPromise });
    if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description || r.exceptionDetails.text);
    return r.result.value;
  };
  const page = { S, ev, errors };
  page.go = async u => {
    await S("Page.navigate", { url: u });
    for (let i = 0; i < 300; i++) {
      if (await ev("!!window.flop").catch(() => false)) { await ev(HELP); return true; }
      if (errors.length) return false;
      await sleep(50);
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
// of them, each tick by tick()
async function play(Q, tick) {
  const last = steps.reduce((m, s) => Math.max(m, s.tick), 0);
  const at = await Q.ev("flop.at(0, 0).concat(flop.at(1, 1))");
  const px = (x, y) => [at[0] + (x * (at[2] - at[0])), at[1] + (y * (at[3] - at[1]))];
  for (let t = 0; t <= last + 60; t++) {
    for (const st of steps.filter(s => s.tick === t)) {
      if (st.key) {
        if (st.down !== false) await key(Q.S, st.key, true);
        if (st.down === undefined) { await tick(); await key(Q.S, st.key, false); }
        else if (st.down === false) await key(Q.S, st.key, false);
      } else if (st.click) {
        const [x, y] = px(...st.click);
        await mouse(Q.S, "mouseMoved", x, y); await mouse(Q.S, "mousePressed", x, y, 1);
        await tick(); await mouse(Q.S, "mouseReleased", x, y);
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
        await tick(); await touch(Q.S, "touchEnd", []);
      }
    }
    await tick();
  }
}

// The part gpu's half in the page: a second copy of the module, its memory
// the page's own at the start, never armed (web_arm), given each tick the
// input the page gave its own. tick() is whether the two are in one state
// after it, and the page's frame was listed; look() compares the page's
// picture with the copy's.
const TWIN = `(async () => {
  const bytes = Uint8Array.from(atob(document.getElementById("core").textContent), c => c.charCodeAt(0));
  const X = flop.exports, T = (await WebAssembly.instantiate(bytes, {})).instance.exports;
  T.memory.grow((X.memory.buffer.byteLength - T.memory.buffer.byteLength) / 65536);
  new Uint8Array(T.memory.buffer).set(new Uint8Array(X.memory.buffer));
  T.web_arm(0);
  const copy = (at, n) => new Uint8Array(T.memory.buffer, at, n).set(new Uint8Array(X.memory.buffer, at, n));
  const g = document.getElementById("screen").getContext("2d");
  let t = 0, worst = { off: -1 };
  window.__twin = {
    tick() {
      flop.tick(1);
      copy(X.web_input(), 228); copy(X.web_touch(), 64); copy(X.web_time(), 264);
      if (T.flop_touch) T.flop_touch(T.web_touch());
      if (T.flop_time) T.flop_time(T.web_time());
      const [w, h] = flop.size;
      T.web_tick(w, h, 0);
      if (T.flop_save(T.web_slot(), 0) > 0) T.flop_saved(0);
      t++;
      return X.flop_hash() !== T.flop_hash() ? "state" : X.web_listed() < 0 ? "drawn" : "";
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

let code = 0;
try {
  const { url, server } = await serve();
  servers.push(server);
  const P = await open(url + HOLD);
  const { S, ev } = P;

  // boot
  if (!P.ok) throw new Error("the page did not start: " + (P.errors[0] || "no window.flop in 15 s"));
  const bad = await ev("flop.bad");
  await ev("__c.run(120)");
  const colours = await ev("__c.colours()");
  result("boot", !bad && colours > 1 && !P.errors.length,
    bad ? "the data file is damaged (flop_load)" : P.errors.length ? P.errors[0] : colours > 1 ? `120 ticks, the picture ${await ev("flop.size.join(' by ')")}` : "the picture is one colour after 120 ticks");
  const alone = await ev(`(async () => { for (let i = 0; i < 100 && !(flop.node && flop.audio?.state === "running"); i++) await new Promise(r => setTimeout(r, 20));
    return !!flop.node && flop.audio?.state === "running"; })()`, true);   /* the sound, before any key: the page's own start */
  if (shot) writeFileSync(shot, Buffer.from((await S("Page.captureScreenshot", { format: "png" })).data, "base64"));
  if (fails.length) throw new Error("");

  // input, on copies of the memory at tick 120
  await ev("__c.snap()");
  const [mx, my] = await ev("flop.at(flop.size[0] >> 1, flop.size[1] >> 1)");
  const want = await ev("__c.want()");
  let loud = { e: 0, got: null, what: "" };
  async function fork(setup, act, undo) {
    await ev("__c.put()");
    if (setup) await setup();
    const quiet = await ev("__c.run(60).e, __c.state()");
    await ev("__c.put()");
    if (setup) await setup();
    if (act) await act();
    const a = await ev("__c.run(10, true)");
    if (undo) await undo();
    const b = await ev("__c.run(50, true)");
    const moved = await ev("__c.state()");
    const e = a.e + b.e;
    if (e > loud.e) loud = { e, got: [...a.got, ...b.got] };
    return quiet !== moved;
  }
  async function tryAll(part, tries) {
    for (const [what, setup, act, undo] of tries) {
      if (await fork(setup, act, undo)) { if (what) result(part, true, what); return true; }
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
      await sleep(50);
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
        await sleep(100);
        if (await ev("!!document.pointerLockElement")) return true;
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
      await sleep(100);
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
  await sleep(200);
  const full = await ev("!!document.fullscreenElement");
  await key(S, "Enter", true, 1); await key(S, "Enter", false, 1);
  await sleep(200);
  const back = !await ev("!!document.fullscreenElement");
  result("full", full && back, full ? back ? "Alt+Enter, and back" : "Alt+Enter, and it stayed full screen" : "Alt+Enter took nothing full screen");
  await ev("__c.put(); 0");

  // the steps, on a site of their own (an empty storage), for the save
  // below; played before the sound, which takes their samples when every
  // try above was silent
  const site = await serve();
  servers.push(site.server);
  const V = await open(site.url + HOLD);
  const heardSteps = { e: 0, got: [] };
  if (V.ok) await play(V, async () => {
    const r = await V.ev("__c.run(1, true)");
    if ((r.e || heardSteps.got.length) && heardSteps.got.length < 120) heardSteps.e += r.e, heardSteps.got.push(...r.got);
  });
  const fromSteps = !loud.e && heardSteps.e > 0;
  if (fromSteps) loud = { e: heardSteps.e, got: heardSteps.got };

  // the sound: the core's, then each path's
  if (!loud.e) result("sound", false, "the core's samples were all zero in every try" + (steps.length ? " and in the steps" : ""));
  else {
    const heard = [];
    for (const path of ["worklet", "buffers", "script"]) {
      const Q = path === "worklet" ? P : await open(url + HOLD + "&sound=" + path);
      if (!Q.ok) { heard.push(`${path}: the page did not start`); continue; }
      await key(Q.S, "F13", true); await key(Q.S, "F13", false);   /* a key that is no game's: the page's sound starts */
      const peak = await Q.ev(`(async () => {
        for (let i = 0; i < 100 && !(flop.node && flop.out && flop.audio.state === "running"); i++) await new Promise(r => setTimeout(r, 20));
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
      heard.push(peak > 1e-4 ? `${path} ${peak.toFixed(3)}` : `${path}: ${peak < 0 ? "no sound started" : "silent"}`);
      if (Q !== P) await Q.S("Page.close").catch(() => {});
    }
    const all = heard.every(h => /^\w+ [\d.]+$/.test(h));
    result("sound", all && alone, `the core's${fromSteps ? ", in the steps," : ","} played through each path, peak: ${heard.join(", ")}; ` +
      (alone ? "started with the page, with no key" : "it did not start with the page, with no key (Floppy Club plays a page so)"));
  }

  // the save, on the site of the steps
  if (!V.ok) result("save", false, "the page did not start on a second site");
  else {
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
      const ready = await V.ev(`(async () => { await navigator.serviceWorker.ready;
        if (!navigator.serviceWorker.controller) await new Promise(r => navigator.serviceWorker.addEventListener("controllerchange", r));
        return true; })()`, true).catch(() => false);
      await V.ev(`fetch("__gone").catch(() => 0), 0`);
      const off = ready && await V.go(site.url + HOLD);
      const offKept = off ? await V.ev("flop.kept") : 0;
      result("offline", off, off ? `opens with the server gone${after ? offKept === 1 ? ", and takes its save" : ", but its save not" : ""}` :
        "the page did not open with the server gone");
    }
    // install: what Chrome says, on the first site (still up)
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
  if (!listed) result("gpu", false, "the page draws in software (web/build --gpu makes one that does not)");
  else {
    const own = await serve();
    servers.push(own.server);
    const G = await open(own.url + "?hold&anygl"), looks = [];
    let state = 0, drawn = 0, t = 0;
    if (G.ok && await G.ev("flop.drawn") === "gpu") {
      await G.ev(TWIN, true);
      await play(G, async () => {
        const r = await G.ev("__twin.tick()");
        if (r === "state" && !state) state = t + 1;
        if (r === "drawn" && !drawn) drawn = t + 1;
        if (t++ % 10 === 0) looks.push(await G.ev("__twin.look()"));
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
  if (P.errors.length) fails.push(`the page's errors: ${P.errors.join("; ")}`);
} catch (e) {
  if (e.message) fails.push(e.message);
} finally {
  await browser.close();
  for (const s of servers) { s.close(); s.closeAllConnections(); }
}
if (fails.length) { console.log(`FAIL web: ${fails.join("; ")}`); code = 1; }
else {
  const line = `ok web: ${dir}: ${Object.entries(said).filter(([, v]) => !v.startsWith("NOT")).map(([k]) => k).join(", ")}`;
  console.log(line);
  if (keep) { mkdirSync(dirname(kept), { recursive: true }); writeFileSync(kept, line + "\n"); }
}
process.exit(code);
