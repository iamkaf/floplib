// tests/web/turns.mjs: the turns browsers take on one machine
// (web/chrome.mjs), with a stand-in for Chrome that notes its start and ends
// as Chrome does, when the program that drives it is gone. One turn and four
// programs: the first has it, the second and the third are killed outright
// or told to stop while they wait, and the fourth has the turn next, with
// nothing started for those gone; a program told to stop with the turn takes its browser with
// it. In a folder of its own, no browser started.
import { spawn } from "node:child_process";
import { chmodSync, existsSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { delimiter, join } from "node:path";

if (process.platform === "win32" || !process.env.PATH.split(delimiter).some(d => existsSync(join(d, "flock")))) {
  console.log("skip web turns: no flock on this machine");
  process.exit(0);
}
const dir = mkdtempSync(join(tmpdir(), "flop-turns-")), log = join(dir, "log"), stub = join(dir, "chrome");
writeFileSync(log, "");
writeFileSync(stub, `#!/bin/sh\necho "$WHO $$" >> "${log}"\nexec cat <&3 >/dev/null\n`);
chmodSync(stub, 0o755);
const env = { ...process.env, CHROME: stub, XDG_RUNTIME_DIR: dir, FLOP_BROWSERS: "1" };
delete env.FLOP_BROWSER_TURN;
const lines = () => readFileSync(log, "utf8").split("\n").filter(Boolean), started = () => lines().map(l => l.split(" ")[0]).join("");
const until = async (f, ms = 20000) => { for (const t = Date.now(); !f() && Date.now() - t < ms;) await new Promise(r => setTimeout(r, 20)); return f(); };
const all = [];
const ask = WHO => { const p = spawn(process.execPath, ["-e", `import(${JSON.stringify(new URL("../../web/chrome.mjs", import.meta.url).href)}).then(m => m.chrome()).then(() => { console.log("asked"); setInterval(() => {}, 1000); })`],
  { env: { ...env, WHO }, stdio: ["ignore", "pipe", "inherit"] }); all.push(p); return new Promise(r => p.stdout.once("data", () => r(p))); };
const alive = pid => { try { process.kill(pid, 0); return true; } catch { return false; } };
/* how many wait for the queue's lock, or have it */
const queued = () => new Promise(r => { let s = ""; spawn("pgrep", ["-fc", `^sh -c .*turn ${dir}/flop-browsers`]).stdout.on("data", d => s += d).on("end", () => r(+s)); });
let fail = "";
try {
  const a = await ask("a");
  if (!await until(() => started() === "a")) throw new Error("the first program had no turn");
  const b = await ask("b"), c = await ask("c"), d = await ask("d");
  await new Promise(r => setTimeout(r, 300));
  b.kill("SIGKILL"), c.kill("SIGTERM");
  for (const t = Date.now(); await queued() > 1 && Date.now() - t < 20000;) await new Promise(r => setTimeout(r, 50));
  if (await queued() !== 1) throw new Error("a place whose program is gone is still in the queue, the turn taken");
  a.kill("SIGKILL");
  if (!await until(() => started().length > 1)) throw new Error("the turn did not come up again");
  if (started() !== "ad") throw new Error(`started ${started()}, not a and then d`);
  d.kill("SIGTERM");
  if (!await until(() => !lines().some(l => alive(+l.split(" ")[1])))) throw new Error("a program told to stop left its browser");
} catch (e) { fail = e.message; }
for (const p of all) p.kill("SIGKILL");
await new Promise(r => setTimeout(r, 700));
rmSync(dir, { recursive: true, force: true });
console.log(fail ? `FAIL web turns: ${fail}` : "ok web turns: a place in the queue whose program is gone, killed or told to stop, is given up, and the next has its turn");
process.exit(fail ? 1 : 0);
