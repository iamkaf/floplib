// tests/web/held.mjs DIR: the page of DIR, whose picture is the window's size
// (tests/web/sized.c's), held, as a game that is paused, and made another
// size: its last picture is still there, filling the new one, in the page's
// own canvas. Node 22 or later, and Chrome; run from floplib's root.
import { join, resolve } from "node:path";
import { pathToFileURL } from "node:url";
import assert from "node:assert/strict";
import { chrome } from "../../web/chrome.mjs";

const browser = await chrome({ size: [1280, 720], gl: true });
if (!browser) { console.log("skip web held: no Chrome or Chromium on this machine"); process.exit(0); }
try {
  const S = await browser.page();
  const ev = async expression => {
    const r = await S("Runtime.evaluate", { expression, returnByValue: true, awaitPromise: true });
    if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description || r.exceptionDetails.text);
    return r.result.value;
  };
  await S("Page.enable");
  await S("Emulation.setDeviceMetricsOverride", { width: 640, height: 360, deviceScaleFactor: 1, mobile: false });
  await S("Page.navigate", { url: pathToFileURL(resolve(join(process.argv[2], "index.html"))).href + "?hold" });
  for (let i = 0; i < 200 && !await ev("!!window.flop").catch(() => false); i++) await new Promise(r => setTimeout(r, 50));
  await ev("flop.tick(30), 0");
  // the picture's size, and its light in each quarter
  const look = () => ev(`(() => { const c = document.getElementById("screen"), w = c.width, h = c.height, px = c.getContext("2d").getImageData(0, 0, w, h).data, sum = [0, 0, 0, 0];
    for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) { const i = 4 * (y * w + x); sum[(y >= h / 2) * 2 + (x >= w / 2)] += px[i] + px[i + 1] + px[i + 2]; }
    return { size: [w, h], light: sum.map(s => s / (w * h / 4 * 3)) }; })()`);
  const before = await look();
  assert(Math.max(...before.light) > 8, `the picture is black before: ${before.light}`);
  for (const [w, h] of [[960, 540], [700, 560], [500, 280]]) {
    await S("Emulation.setDeviceMetricsOverride", { width: w, height: h, deviceScaleFactor: 1, mobile: false });
    await ev("new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)))");
    const { size, light } = await look();
    assert.deepEqual(size, [w, h], "the picture is not the window's size");
    // of another shape, its sides are cut: the light is near, not the same
    for (let i = 0; i < 4; i++) assert(Math.abs(light[i] - before.light[i]) < before.light[i] * 0.25 + 4, `${w}x${h}: light ${light.map(Math.round)}, before ${before.light.map(Math.round)}`);
  }
  console.log("ok web held: a held page made another size keeps its last picture");
} finally { await browser.close(); }
