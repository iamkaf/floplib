// tests/web/offline.mjs DIR: a page web/build made with icons, served from
// DIR on localhost and played headless (web/page.mjs): Chrome finds
// nothing in the way of installing it as an app; its service worker takes
// the page; a new build on the server is what the page gets next; and
// with the server gone the page, its manifest and its icons still come,
// the last build, as an installed game's would.
//
// The server answers /__new with the next build (the page with a mark at
// its end) from then on, and /__gone by closing every connection after.
import { createServer } from "node:http";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { execFile } from "node:child_process";
import { promisify } from "node:util";

const dir = process.argv[2];
let next = false, gone = false;
const types = { html: "text/html", js: "text/javascript", webmanifest: "application/manifest+json", png: "image/png" };
const server = createServer((q, s) => {
  const path = new URL(q.url, "http://x").pathname;
  if (gone || path === "/__gone") { gone = true; q.socket.destroy(); return; }
  if (path === "/__new") { next = true; s.end("ok"); return; }
  const name = path === "/" ? "index.html" : path.slice(1);
  let body;
  try { body = readFileSync(join(dir, name)); } catch { s.writeHead(404).end(); return; }
  if (name === "index.html" && next) body = Buffer.concat([body, Buffer.from("<!--next-->\n")]);
  s.writeHead(200, { "content-type": types[name.split(".").pop()] || "application/octet-stream", "cache-control": "no-cache" });
  s.end(body);
});
await new Promise(r => server.listen(0, "127.0.0.1", r));
const url = `http://localhost:${server.address().port}/`;

const probe = `(async () => {
  const sw = navigator.serviceWorker;
  await sw.ready;
  if (!sw.controller) await new Promise(r => sw.addEventListener("controllerchange", r));
  const text = u => fetch(u).then(r => r.text(), () => "");
  const first = await text("./");
  await fetch("__new");
  const fresh = await text("./");
  await fetch("__gone").catch(() => 0);
  const kept = await text("./");
  const ok = u => fetch(u).then(r => r.ok, () => false);
  const frame = document.createElement("iframe");
  frame.src = "./?offline";
  document.body.append(frame);
  await new Promise(r => frame.onload = r);
  return { taken: !!sw.controller, first: !first.includes("<!--next-->") && first.includes('id="core"'),
           fresh: fresh.includes("<!--next-->"), kept: kept.includes("<!--next-->"),
           manifest: await ok("manifest.webmanifest"), icon: await ok("icon-192.png"),
           opened: !!frame.contentDocument.getElementById("screen") };
})()`;

let out;
try {
  out = (await promisify(execFile)(process.execPath, [join(import.meta.dirname, "../../web/page.mjs"), url, "--seconds", "1",
    "--install", "--probe", probe], { encoding: "utf8" })).stdout.trim();
} catch (e) {
  out = (e.stdout || "").trim() || e.message;
} finally {
  server.close();
  server.closeAllConnections();
}
if (out.includes("skipped")) { console.log("skip web offline: " + out); process.exit(0); }
let r;
try { r = JSON.parse(out.split("\n").pop()); } catch { console.log("FAIL web offline: " + out); process.exit(1); }
const p = r.probe || {}, want = ["taken", "first", "fresh", "kept", "manifest", "icon", "opened"];
const bad = [...(r.install?.errors || []), ...(r.errors || []), ...want.filter(k => p[k] !== true), ...(p.error ? [p.error] : [])];
if (!r.install || bad.length) { console.log("FAIL web offline: " + bad.join("; ") + " " + out); process.exit(1); }
console.log("ok web offline: installable, served by its worker; a new build next, the last kept with the server gone");
