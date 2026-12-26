// web/chrome.mjs: a Chrome or Chromium already on the machine, headless and
// muted, driven over the DevTools protocol on a pipe: no port, no window,
// nothing downloaded. web/page.mjs, web/check.mjs and web/tape.mjs use
// it. Node 22 or later.
//
//   const c = await chrome({ size: [w, h] })   null: no Chrome here; gl: its
//                                              WebGL drawn in software, alike
//                                              on every machine, no GPU asked;
//                                              or by FLOP_ANGLE
//   const s = await c.page()                   a new tab: s(method, params)
//   s.on(f)                                    f(message) for each of its events
//   await c.close()
//
// CHROME names the browser; else google-chrome, chromium or
// chromium-browser on PATH, or on Windows the Chrome installed there.
//
// FLOP_ANGLE names another of Chrome's ways to draw WebGL where gl is asked:
// on Windows d3d11, what a player's Chrome uses, on the card, and d3d11-warp,
// the same with no card. Direct3D's compiler is no other's: a shader right
// everywhere else can be wrong there.
//
// On Windows the profile is one folder, flop-page in the temporary ones, kept
// from run to run, so one run at a time: Chrome tries an empty password on the
// person's Windows account once for each new profile, and ten wrong ones lock
// the account.
//
// A browser drawing in software takes every processor it can, so on a
// machine with flock each waits for one of FLOP_BROWSERS turns (3) shared by
// every program of the person's that keeps to them: a lock file each, and one
// for the queue, in $XDG_RUNTIME_DIR/flop-browsers; first come, first served.
// The turn goes with the browser. FLOP_BROWSER_TURN set: one is held already.
// A program told to stop (a time cap's SIGTERM, Ctrl+C) takes its browser with
// it; one that is killed outright gives its place in the queue up by itself.
import { spawn } from "node:child_process";
import { existsSync, mkdtempSync, readdirSync, rmSync, statSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

// Waits its turn, then is the browser, which holds the turn's lock until it ends.
/* $1 the turns' folder, $2 how many, $3 the process that asks: with it gone, however it went, its place is given up */
const TURN = `mkdir -p "$1" && exec 9>>"$1/queue" || exit 1
flock 9 & place=$!
{ while kill -0 "$3"; do sleep 0.5; done; kill $place; } 2>/dev/null 9>&- & watch=$!
wait $place; got=$?
kill $watch 2>/dev/null; wait $watch
[ $got = 0 ] || exit 1
while kill -0 "$3" 2>/dev/null; do
  i=0
  while [ $i -lt "$2" ]; do
    exec 8>>"$1/$i"
    if flock -n 8; then exec 9>&-; shift 3; exec "$@"; fi
    i=$((i + 1))
  done
  sleep 0.5
done`;

function turned(cmd) {
  if (process.env.FLOP_BROWSER_TURN || process.platform === "win32" || !which(["flock"])) return cmd;
  const dir = join(process.env.XDG_RUNTIME_DIR || tmpdir(), "flop-browsers");
  return ["sh", "-c", TURN, "turn", dir, process.env.FLOP_BROWSERS || "3", String(process.pid), ...cmd];
}

function which(names) {
  if (process.platform === "win32") return [process.env.ProgramFiles, process.env["ProgramFiles(x86)"], process.env.LOCALAPPDATA]
    .map((d) => join(d || "", "Google/Chrome/Application/chrome.exe")).find(existsSync) || null;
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
  const kept = process.platform === "win32";
  if (!kept) clearLeft();
  const profile = kept ? join(tmpdir(), "flop-page") : mkdtempSync(join(tmpdir(), `flop-page-${process.pid}-`));
  const [cmd, ...args] = turned([exe, "--headless=new", "--remote-debugging-pipe", "--mute-audio", "--no-first-run",
    "--no-default-browser-check", "--disable-extensions", "--disable-background-timer-throttling",
    "--disable-renderer-backgrounding", "--autoplay-policy=no-user-gesture-required",
    ...(gl ? [`--use-angle=${process.env.FLOP_ANGLE || "swiftshader"}`, "--enable-unsafe-swiftshader"] : []),
    `--user-data-dir=${profile}`, `--window-size=${size[0]},${size[1]}`, "about:blank"]);
  const proc = spawn(cmd, args,
    { stdio: ["ignore", "ignore", "ignore", "pipe", "pipe"], detached: true,      /* a group of its own, to end whole */
      env: kept ? process.env : { ...process.env, TMPDIR: profile } });       /* killed, it leaves its temporary folders: they go with the profile */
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
  const kill = () => { try { process.kill(-proc.pid, "SIGKILL"); } catch { proc.kill("SIGKILL"); } };
  const stop = Object.entries({ SIGHUP: 129, SIGINT: 130, SIGTERM: 143 }).map(([sig, code]) => [sig, () => { kill(); process.exit(code); }]);
  for (const [sig, f] of stop) process.on(sig, f);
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
      for (const [sig, f] of stop) process.off(sig, f);
      kill();
      await gone;
      await new Promise(r => setTimeout(r, 200));   /* its other processes, gone with the group */
      if (!kept) try { rmSync(profile, { recursive: true, force: true, maxRetries: 5, retryDelay: 100 }); } catch {}
    },
  };
}
