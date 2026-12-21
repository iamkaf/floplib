// web/chrome.mjs: a Chrome or Chromium already on the machine, headless and
// muted, driven over the DevTools protocol on a pipe: no port, no window,
// nothing downloaded. web/page.mjs, web/check.mjs and web/tape.mjs use
// it. Node 22 or later.
//
//   const c = await chrome({ size: [w, h] })   null: no Chrome here; gl: its
//                                              WebGL drawn in software, alike
//                                              on every machine, no GPU asked
//   const s = await c.page()                   a new tab: s(method, params)
//   s.on(f)                                    f(message) for each of its events
//   await c.close()
//
// CHROME names the browser; else google-chrome, chromium or
// chromium-browser on PATH.
//
// A browser drawing in software takes every processor it can, so on a
// machine with flock each waits for one of FLOP_BROWSERS turns (3) shared by
// every program of the person's that keeps to them: a lock file each, and one
// for the queue, in $XDG_RUNTIME_DIR/flop-browsers; first come, first served.
// The turn goes with the browser. FLOP_BROWSER_TURN set: one is held already.
import { spawn } from "node:child_process";
import { existsSync, mkdtempSync, readdirSync, rmSync, statSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

// Waits its turn, then is the browser, which holds the turn's lock until it ends.
const TURN = `mkdir -p "$1" && exec 9>>"$1/queue" && flock 9 || exit 1
while :; do
  i=0
  while [ $i -lt "$2" ]; do
    exec 8>>"$1/$i"
    if flock -n 8; then exec 9>&-; shift 2; exec "$@"; fi
    i=$((i + 1))
  done
  sleep 0.5
done`;

function turned(cmd) {
  if (process.env.FLOP_BROWSER_TURN || process.platform === "win32" || !which(["flock"])) return cmd;
  const dir = join(process.env.XDG_RUNTIME_DIR || tmpdir(), "flop-browsers");
  return ["sh", "-c", TURN, "turn", dir, process.env.FLOP_BROWSERS || "3", ...cmd];
}

function which(names) {
  for (const n of names) for (const d of (process.env.PATH || "").split(":")) if (d && existsSync(join(d, n))) return join(d, n);
  return null;
}

/* A process killed before close() leaves its Chrome's profile behind, up to
   hundreds of MB: each names its process, and the next to start clears
   those of this user's whose process is gone. */
function clearLeft() {
  for (const n of readdirSync(tmpdir())) {
    const pid = +(n.match(/^flop-page-(\d+)-/) || [])[1];
    if (!pid) continue;
    try { process.kill(pid, 0); continue; } catch (e) { if (e.code !== "ESRCH") continue; }
    try {
      const dir = join(tmpdir(), n);
      if (!process.getuid || statSync(dir).uid === process.getuid()) rmSync(dir, { recursive: true, force: true });
    } catch {}                         /* another start clearing it too */
  }
}

export async function chrome({ size = [390, 844], gl = false } = {}) {
  const exe = process.env.CHROME || which(["google-chrome", "chromium", "chromium-browser", "google-chrome-stable"]);
  if (!exe) return null;
  clearLeft();
  const profile = mkdtempSync(join(tmpdir(), `flop-page-${process.pid}-`));
  const [cmd, ...args] = turned([exe, "--headless=new", "--remote-debugging-pipe", "--mute-audio", "--no-first-run",
    "--no-default-browser-check", "--disable-extensions", "--disable-background-timer-throttling",
    "--disable-renderer-backgrounding", "--autoplay-policy=no-user-gesture-required",
    ...(gl ? ["--use-angle=swiftshader", "--enable-unsafe-swiftshader"] : []),
    `--user-data-dir=${profile}`, `--window-size=${size[0]},${size[1]}`, "about:blank"]);
  const proc = spawn(cmd, args,
    { stdio: ["ignore", "ignore", "ignore", "pipe", "pipe"], detached: true,      /* a group of its own, to end whole */
      env: { ...process.env, TMPDIR: profile } });       /* killed, it leaves its temporary folders: they go with the profile */
  const toChrome = proc.stdio[3], fromChrome = proc.stdio[4];
  let nextId = 1, buf = "";
  const waiting = new Map(), handlers = [];
  fromChrome.on("data", d => {
    buf += d.toString();
    let z;
    while ((z = buf.indexOf("\0")) >= 0) {
      const msg = JSON.parse(buf.slice(0, z));
      buf = buf.slice(z + 1);
      if (msg.id && waiting.has(msg.id)) {
        const [ok, no] = waiting.get(msg.id);
        waiting.delete(msg.id);
        msg.error ? no(new Error(msg.error.message)) : ok(msg.result);
      } else for (const h of handlers) h(msg);
    }
  });
  const gone = new Promise(r => proc.on("exit", r));
  gone.then(() => { for (const [, [, no]] of waiting) no(new Error("Chrome went away")); waiting.clear(); });
  function send(method, params = {}, sessionId) {
    const id = nextId++;
    toChrome.write(JSON.stringify({ id, method, params, sessionId }) + "\0");
    return new Promise((ok, no) => waiting.set(id, [ok, no]));
  }
  return {
    send,
    async page() {
      const { targetId } = await send("Target.createTarget", { url: "about:blank" });
      const { sessionId } = await send("Target.attachToTarget", { targetId, flatten: true });
      const s = (m, p) => send(m, p, sessionId);
      s.id = sessionId;
      s.on = f => handlers.push(m => { if (m.sessionId === sessionId) f(m); });
      return s;
    },
    async close() {                    /* Chrome gone first: it writes its profile until it is */
      try { process.kill(-proc.pid, "SIGKILL"); } catch { proc.kill("SIGKILL"); }
      await gone;
      await new Promise(r => setTimeout(r, 200));   /* its other processes, gone with the group */
      try { rmSync(profile, { recursive: true, force: true, maxRetries: 5, retryDelay: 100 }); } catch {}
    },
  };
}
