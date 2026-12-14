// web/page.mjs: a web build's page played in a headless browser, at a
// phone's size with its touch screen, or any other, for a check, a still
// or a clip. It runs a Chrome or Chromium already on the machine (CHROME
// names one; else google-chrome, chromium or chromium-browser on PATH),
// headless and muted, over the DevTools protocol on a pipe: no port, no
// window, nothing downloaded. Node 22 or later.
//
//   node web/page.mjs PAGE [--size WxH] [--dpr N] [--touch] [--seconds S]
//        [--steps FILE] [--shot MS:FILE ...] [--clip DIR] [--fingers]
//
//   PAGE        the page: web/build's index.html, or a URL
//   --size      the view, in CSS pixels (390x844, a phone held upright)
//   --dpr       the screen's pixels to a CSS pixel (3)
//   --touch     a touch screen: the page sees fingers, not a mouse
//   --seconds   how long it plays (5)
//   --steps     what the player does: a JSON list, each {"at": MS, ...}
//               with one of
//                 "touch": [[x, y], ...]   the fingers now (CSS pixels);
//                                          [] lifts them all
//                 "to": MS2                with touch: moved there in a
//                                          straight line from the fingers
//                                          before, by MS2
//                 "key": CODE, "down": B   a key (KeyboardEvent.code)
//                 "eval": JS               run in the page
//   --shot      a PNG of the view at MS after the start, as FILE
//   --clip      every frame the browser shows, as DIR/NNNNN.jpg, with
//               DIR/frames.txt giving each one's time in ms
//   --fingers   draw each finger as a ring, for a clip
//   --probe JS  at the end, JS run in the page and awaited; its value
//               printed as "probe"
//   --install   at the end, what Chrome says of installing the page as
//               an app: "install": {manifest, errors} (served, not a file)
//
// It prints, as JSON: the ticks' times in ms (median, 95th percentile,
// most), the frames a second, the page's errors, and the picture's size.
import { spawn } from "node:child_process";
import { mkdirSync, writeFileSync, readFileSync, existsSync, mkdtempSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { pathToFileURL } from "node:url";

const args = process.argv.slice(2);
const opt = { size: "390x844", dpr: 3, seconds: 5, shots: [] };
let page = null;
for (let i = 0; i < args.length; i++) {
  const a = args[i];
  if (a === "--size") opt.size = args[++i];
  else if (a === "--dpr") opt.dpr = Number(args[++i]);
  else if (a === "--touch") opt.touch = true;
  else if (a === "--seconds") opt.seconds = Number(args[++i]);
  else if (a === "--steps") opt.steps = JSON.parse(readFileSync(args[++i], "utf8"));
  else if (a === "--shot") { const [ms, f] = args[++i].split(/:(.*)/s); opt.shots.push({ at: Number(ms), file: f }); }
  else if (a === "--clip") opt.clip = args[++i];
  else if (a === "--fingers") opt.fingers = true;
  else if (a === "--probe") opt.probe = args[++i];
  else if (a === "--install") opt.install = true;
  else page = a;
}
if (!page) { console.error("usage: node web/page.mjs PAGE [--size WxH] [--dpr N] [--touch] [--seconds S] [--steps FILE] [--shot MS:FILE] [--clip DIR] [--fingers] [--probe JS] [--install]"); process.exit(2); }
const url = /^[a-z]+:/.test(page) ? page : pathToFileURL(resolve(page)).href;
const [vw, vh] = opt.size.split("x").map(Number);

function which(names) {
  for (const n of names) for (const d of (process.env.PATH || "").split(":")) if (d && existsSync(join(d, n))) return join(d, n);
  return null;
}
const chrome = process.env.CHROME || which(["google-chrome", "chromium", "chromium-browser", "google-chrome-stable"]);
if (!chrome) { console.log(JSON.stringify({ skipped: "no Chrome or Chromium on this machine" })); process.exit(0); }

const profile = mkdtempSync(join(tmpdir(), "flop-page-"));
const proc = spawn(chrome, ["--headless=new", "--remote-debugging-pipe", "--mute-audio", "--no-first-run",
  "--no-default-browser-check", "--disable-extensions", "--disable-background-timer-throttling",
  "--disable-renderer-backgrounding", "--autoplay-policy=no-user-gesture-required",
  `--user-data-dir=${profile}`, `--window-size=${vw},${vh}`, "about:blank"],
  { stdio: ["ignore", "ignore", "ignore", "pipe", "pipe"] });
const toChrome = proc.stdio[3], fromChrome = proc.stdio[4];
let nextId = 1, buf = "";
const waiting = new Map(), handlers = [];
fromChrome.on("data", d => {
  buf += d.toString();
  let z;
  while ((z = buf.indexOf("\0")) >= 0) {
    const msg = JSON.parse(buf.slice(0, z));
    buf = buf.slice(z + 1);
    if (msg.id && waiting.has(msg.id)) { const [ok, no] = waiting.get(msg.id); waiting.delete(msg.id); msg.error ? no(new Error(msg.error.message)) : ok(msg.result); }
    else for (const h of handlers) h(msg);
  }
});
function send(method, params = {}, sessionId) {
  const id = nextId++;
  toChrome.write(JSON.stringify({ id, method, params, sessionId }) + "\0");
  return new Promise((ok, no) => waiting.set(id, [ok, no]));
}
const sleep = ms => new Promise(r => setTimeout(r, ms));
const errors = [];
let code = 0;
try {
  const { targetId } = await send("Target.createTarget", { url: "about:blank" });
  const { sessionId: s } = await send("Target.attachToTarget", { targetId, flatten: true });
  const S = (m, p) => send(m, p, s);
  handlers.push(m => {
    if (m.sessionId !== s) return;
    if (m.method === "Runtime.exceptionThrown") errors.push(m.params.exceptionDetails.exception?.description || m.params.exceptionDetails.text);
    if (m.method === "Runtime.consoleAPICalled" && m.params.type === "error") errors.push(m.params.args.map(a => a.value ?? a.description).join(" "));
  });
  await S("Runtime.enable");
  await S("Page.enable");
  await S("Emulation.setDeviceMetricsOverride", { width: vw, height: vh, deviceScaleFactor: opt.dpr, mobile: !!opt.touch });
  if (opt.touch) await S("Emulation.setTouchEmulationEnabled", { enabled: true, maxTouchPoints: 5 });
  const frames = [];
  let t0 = 0;
  if (opt.clip) {
    mkdirSync(opt.clip, { recursive: true });
    handlers.push(m => {
      if (m.sessionId !== s || m.method !== "Page.screencastFrame") return;
      S("Page.screencastFrameAck", { sessionId: m.params.sessionId });
      if (!t0) return;
      const n = frames.length;
      writeFileSync(join(opt.clip, String(n).padStart(5, "0") + ".jpg"), Buffer.from(m.params.data, "base64"));
      frames.push(Math.round(m.params.metadata.timestamp * 1000 - t0));
    });
  }
  await S("Page.navigate", { url });
  for (let i = 0; i < 200; i++) {
    const r = await S("Runtime.evaluate", { expression: "!!(window.flop && window.flop.times.length)", returnByValue: true });
    if (r.result.value) break;
    if (errors.length) throw new Error(errors[0]);
    await sleep(50);
  }
  if (opt.fingers) await S("Runtime.evaluate", { expression: `(() => {
    const c = document.createElement("canvas"); c.style.cssText = "position:fixed;inset:0;pointer-events:none;z-index:9";
    c.width = innerWidth, c.height = innerHeight; document.body.appendChild(c); const g = c.getContext("2d"); const f = new Map();
    const up = e => { if (e.type === "pointerup" || e.type === "pointercancel") f.delete(e.pointerId); else f.set(e.pointerId, [e.clientX, e.clientY]);
      g.clearRect(0, 0, c.width, c.height); for (const [x, y] of f.values()) { g.beginPath(); g.arc(x, y, 22, 0, 7);
      g.fillStyle = "#ffffff40"; g.fill(); g.lineWidth = 3; g.strokeStyle = "#ffffffc0"; g.stroke(); } };
    for (const t of ["pointerdown", "pointermove", "pointerup", "pointercancel"]) addEventListener(t, up, true); })()` });
  if (opt.clip) await S("Page.startScreencast", { format: "jpeg", quality: 90, everyNthFrame: 1 });
  const start = Date.now();
  t0 = performance.timeOrigin + performance.now();
  /* the steps, as events at their times; a move, a point every 16 ms */
  const events = [];
  let fingers = [];
  for (const st of opt.steps || []) {
    if (st.touch && st.to) {
      const from = fingers.length ? fingers : st.touch;
      for (let t = st.at; t <= st.to; t += 16) {
        const k = st.to === st.at ? 1 : (t - st.at) / (st.to - st.at);
        events.push({ at: t, touch: st.touch.map((p, i) => [from[i] ? from[i][0] + (p[0] - from[i][0]) * k : p[0], from[i] ? from[i][1] + (p[1] - from[i][1]) * k : p[1]]) });
      }
      fingers = st.touch;
    } else { events.push(st); if (st.touch) fingers = st.touch; }
  }
  events.sort((a, b) => a.at - b.at);
  const shots = [...opt.shots].sort((a, b) => a.at - b.at);
  let held = [];
  while (Date.now() - start < opt.seconds * 1000) {
    const now = Date.now() - start;
    while (events.length && events[0].at <= now) {
      const e = events.shift();
      if (e.touch) {
        const pts = e.touch.map(([x, y], i) => ({ x, y, id: i + 1, radiusX: 8, radiusY: 8, force: 1 }));
        if (!pts.length || pts.length < held.length) await S("Input.dispatchTouchEvent", { type: "touchEnd", touchPoints: [] });
        if (pts.length) await S("Input.dispatchTouchEvent", { type: pts.length !== held.length ? "touchStart" : "touchMove", touchPoints: pts });
        held = pts;
      } else if (e.key) {
        await S("Input.dispatchKeyEvent", { type: e.down === false ? "keyUp" : "rawKeyDown", code: e.key, key: e.key, windowsVirtualKeyCode: 0 });
      } else if (e.eval) await S("Runtime.evaluate", { expression: e.eval });
    }
    while (shots.length && shots[0].at <= now) {
      const sh = shots.shift();
      const { data } = await S("Page.captureScreenshot", { format: "png" });
      writeFileSync(sh.file, Buffer.from(data, "base64"));
    }
    await sleep(4);
  }
  if (opt.clip) { await S("Page.stopScreencast"); writeFileSync(join(opt.clip, "frames.txt"), frames.join("\n") + "\n"); }
  const r = await S("Runtime.evaluate", { returnByValue: true, expression: `(() => {
    const t = [...flop.times].sort((a, b) => a - b), c = document.getElementById("screen");
    return { median: t[t.length >> 1], p95: t[Math.floor(t.length * 0.95)], most: t[t.length - 1], fps: flop.fps,
             picture: [c.width, c.height], shown: [parseFloat(c.style.width), parseFloat(c.style.height)] }; })()` });
  const out = { tick_ms: { median: r.result.value.median, p95: r.result.value.p95, most: r.result.value.most },
    fps: r.result.value.fps, picture: r.result.value.picture, shown_css: r.result.value.shown, errors };
  if (opt.install) {
    const m = await S("Page.getAppManifest"), ie = await S("Page.getInstallabilityErrors");
    out.install = { manifest: m.url, errors: [...m.errors.map(e => e.message), ...ie.installabilityErrors.map(e => e.errorId)] };
  }
  if (opt.probe) {
    const p = await S("Runtime.evaluate", { returnByValue: true, awaitPromise: true, expression: opt.probe });
    out.probe = p.exceptionDetails ? { error: p.exceptionDetails.exception?.description || p.exceptionDetails.text } : p.result.value;
  }
  console.log(JSON.stringify(out));
  if (errors.length) code = 1;
} catch (e) {
  console.error("web/page.mjs: " + e.message);
  code = 1;
} finally {
  proc.kill("SIGKILL");
  rmSync(profile, { recursive: true, force: true });
}
process.exit(code);
