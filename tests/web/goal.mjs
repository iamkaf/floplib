// tests/web/goal.mjs WITH WITHOUT: two builds of tests/web/probe.c, one
// made with its goals (-DGOAL=1), served on localhost and played headless
// (web/page.mjs). In a frame, pressed four times and left to run on, it
// tells the page that holds the frame each goal once, in order, as
// floplib.h's flop_goal says, and nothing before the first; in none, it
// tells its own page; and the build without them tells nothing.
import { createServer } from "node:http";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { execFile } from "node:child_process";
import { promisify } from "node:util";

const [withGoals, without] = process.argv.slice(2);
const server = createServer((q, s) => {
  const path = new URL(q.url, "http://x").pathname, dir = { "/with/": withGoals, "/without/": without }[path];
  if (!dir) { s.writeHead(path.endsWith("/sw.js") ? 200 : 404, { "content-type": "text/javascript" }).end(); return; }
  s.writeHead(200, { "content-type": "text/html" }).end(readFileSync(join(dir, "index.html")));
});
await new Promise(r => server.listen(0, "127.0.0.1", r));
const url = `http://localhost:${server.address().port}/with/`;

const probe = `(async () => {
  const told = { own: [], framed: [], without: [], early: 0 };
  const frames = {};
  addEventListener("message", e => {
    if (e.data?.flop !== "goal") return;
    const to = e.source === window ? "own" : e.source === frames.framed?.contentWindow ? "framed" : "without";
    told[to].push(Object.values(e.data).join(" "));
  });
  const soon = () => new Promise(r => setTimeout(r, 50));
  const play = async w => {
    const so = () => told.own.length + told.framed.length + told.without.length, before = so();
    w.flop.hold = true;
    w.flop.tick(5);
    await soon();
    told.early += so() - before;
    for (let i = 0; i < 4; i++) {
      w.dispatchEvent(new w.KeyboardEvent("keydown", { code: "Space", key: " " }));
      w.flop.tick(3);
      w.dispatchEvent(new w.KeyboardEvent("keyup", { code: "Space", key: " " }));
      w.flop.tick(3);
    }
    w.flop.tick(60);
    await soon();
  };
  for (const [name, at] of [["framed", "/with/"], ["without", "/without/"]]) {
    const f = frames[name] = document.createElement("iframe");
    f.src = at;
    document.body.append(f);
    while (!f.contentWindow.flop) await soon();
    localStorage.clear();
    await play(f.contentWindow);
  }
  await play(window);
  return told;
})()`;

let out;
try {
  out = (await promisify(execFile)(process.execPath, [join(import.meta.dirname, "../../web/page.mjs"), url, "--seconds", "1",
    "--probe", probe], { encoding: "utf8" })).stdout.trim();
} catch (e) {
  out = (e.stdout || "").trim() || e.message;
} finally {
  server.close();
  server.closeAllConnections();
}
if (out.includes("skipped")) { console.log("skip web goals: " + out); process.exit(0); }
let p;
try { p = JSON.parse(out.split("\n").pop()).probe; } catch { console.log("FAIL web goals: " + out); process.exit(1); }
const both = "goal webprobe first-press,goal webprobe third-press";
if (p?.framed?.join() !== both || p.own.join() !== both || p.without.length || p.early) { console.log("FAIL web goals: " + out); process.exit(1); }
console.log("ok web goals: each told once, to the page that holds the game or to its own; none from a core without them");
