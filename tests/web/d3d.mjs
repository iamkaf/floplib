// tests/web/d3d.mjs: web/gpu.js by Direct3D 11, which a player's Chrome on
// Windows draws WebGL with. Its compiler can read a right shader wrong where
// every other reads it right, so software WebGL shows nothing of it. The
// tapes tests/web/check left in build/web/d3d are played by web/tape.mjs,
// which holds each picture to the core's own.
//
//   node tests/web/d3d.mjs [DIR] [d3d11]      on Windows, in a signed-in session
//
// By WARP, Direct3D with no card; d3d11: on the machine's card.
import { spawnSync } from "node:child_process";
import { readdirSync, readFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { fileURLToPath } from "node:url";

const [dir = "build/web/d3d", angle = "d3d11-warp"] = process.argv.slice(2);
const names = readdirSync(dir);
let bad = names.length ? 0 : 1;
for (const n of names) {
  const at = (f) => join(dir, n, f), options = readFileSync(at("options"), "utf8").trim().split(/\s+/);
  const r = spawnSync(process.execPath, [fileURLToPath(new URL("../../web/tape.mjs", import.meta.url)), at("wasm"), at("data"), at("tape"), join(tmpdir(), "flop-d3d", n), ...options],
    { encoding: "utf8", env: { ...process.env, FLOP_ANGLE: angle } });
  const said = (r.stdout + r.stderr).trim();
  console.log(`${n}: ${said}`);
  if (r.status || !/^ok gpu: .*Direct3D11/.test(said)) bad = 1;    // skipped, or drawn another way: not this check
}
console.log(bad ? "FAIL d3d" : "ok d3d");
process.exit(bad);
