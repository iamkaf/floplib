// tests/web/fit.mjs [DIR]: how large a picture of one size is shown
// (web/shell.html's fit). First the sizes, by the function taken from the
// page: a whole step where it fills nine tenths of the room, else as large
// as fits, its pixels enlarged alike to the next whole step first. Then,
// where Chrome is, the page of DIR (tests/web/probe.c's), headless, at
// each of VIEWS:
//   - it fills the room so, within it and centred, and its canvas is the
//     game's own picture still, of its own size;
//   - columns of light a pixel wide, painted on that canvas, come out alike
//     on the screen wherever they stand, as wide as the step says (taken so
//     many times and a part, some would be a pixel wider than others);
//   - the mouse over a pixel of the picture is at that pixel to the core;
//   - held, as a game that is paused, a page made another size still shows
//     the picture.
// Node 22 or later; run from floplib's root.
import { readFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { pathToFileURL } from "node:url";
import assert from "node:assert/strict";
import { chrome } from "../../web/chrome.mjs";

const html = readFileSync(new URL("../../web/shell.html", import.meta.url), "utf8");
const src = html.match(/^function fit\([\s\S]*?^}$/m);
assert(src, "no function fit in web/shell.html");
const fit = new Function(src[0] + "\nreturn fit;")();

// a 640 by 360 picture in rooms of the screen's pixels: times, and `up`
for (const [w, h, k, up] of [
  [640, 360, 1, 0], [1280, 720, 2, 0], [1280, 800, 2, 0], [1920, 1080, 3, 0], [2560, 1440, 4, 0], [3840, 2160, 6, 0],
  [1366, 768, 2, 0], [704, 396, 1, 0],                    /* nine tenths and more: whole */
  [1036, 913, 1036 / 640, 2], [1440, 900, 2.25, 3], [1920, 1000, 1000 / 360, 3], [2560, 1360, 1360 / 360, 4], [1170, 2532, 1170 / 640, 2],
  [500, 300, 500 / 640, 1], [320, 200, 0.5, 1],           /* less than once */
]) assert.deepEqual(fit(w, h, 640, 360), { k, up }, `${w}x${h}`);
for (let w = 200; w < 4000; w += 7) for (let h = 150; h < 2300; h += 31) {
  const { k, up } = fit(w, h, 640, 360), most = Math.min(w / 640, h / 360);
  assert(k <= most && k >= most * 0.9 && (up ? k === most && up >= k && up < k + 1 : Number.isInteger(k) && k > 0), `${w}x${h}: ${k}, ${up}`);
}
console.log("ok web: a picture of one size at a whole step where that fills nine tenths of the room, else as large as fits");

const dir = process.argv[2], browser = dir && await chrome({ size: [1280, 720], gl: true });
if (!browser) { if (dir) console.log("skip web fit: no Chrome or Chromium on this machine"); process.exit(0); }
// the view in CSS pixels, the screen's pixels to each, and the times a 160 by 90 picture's pixels are shown there
const VIEWS = [[320, 200, 1, 2], [208, 117, 1, 1.3], [256, 150, 1, 1.6], [259, 228, 1, 259 / 160], [304, 171, 1, 1.9], [400, 230, 1.25, 3.125 * 0.96],
               [205, 160, 1.25, 1.6015625], [205, 160, 1.5, 1.921875], [195, 300, 2, 2.4375], [160, 90, 2, 2], [120, 90, 1, 0.75]];
let failed = 0;
try {
  const S = await browser.page();
  await S("Page.enable");
  const ev = async expression => {
    const r = await S("Runtime.evaluate", { expression, returnByValue: true, awaitPromise: true });
    if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description || r.exceptionDetails.text);
    return r.result.value;
  };
  await S("Page.navigate", { url: pathToFileURL(resolve(join(dir, "index.html"))).href + "?hold" });
  for (let i = 0; i < 200 && !await ev("!!window.flop").catch(() => false); i++) await new Promise(r => setTimeout(r, 50));
  await ev("flop.tick(2), 0");
  /* columns of light, one in eight, on black: the held game's picture */
  await ev(`(() => { const g = document.getElementById("screen").getContext("2d"); g.fillStyle = "#000"; g.fillRect(0, 0, 160, 90);
    g.fillStyle = "#fff"; for (let x = 4; x < 160; x += 8) g.fillRect(x, 0, 1, 90); })()`);
  for (const [w, h, dpr, k] of VIEWS) {
    const name = `${w}x${h} at ${dpr}`;
    await S("Emulation.setDeviceMetricsOverride", { width: w, height: h, deviceScaleFactor: dpr, mobile: false });
    await ev("new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)))");
    const at = await ev(`(() => { const r = [...document.querySelectorAll("#screen, #large")].filter(c => getComputedStyle(c).display !== "none").map(c => c.getBoundingClientRect());
      return { boxes: r.map(b => [b.x, b.y, b.width, b.height]), size: flop.size, own: [document.getElementById("screen").width, document.getElementById("screen").height] }; })()`);
    try {
      assert.deepEqual(at.own, [160, 90], "the canvas is not the game's picture");
      for (const [x, y, bw, bh] of at.boxes) {
        assert(Math.abs(bw * dpr - 160 * k) < 0.1 && Math.abs(bh * dpr - 90 * k) < 0.1, `shown ${bw * dpr} by ${bh * dpr}, not ${k} times`);
        assert(Math.abs(x - (w - bw) / 2) <= 0.51 && Math.abs(y - (h - bh) / 2) <= 0.51, `not centred: at ${x}, ${y}`);
      }
      /* the light of each column across the middle row, in the screen's pixels */
      const { data } = await S("Page.captureScreenshot", { format: "png" });
      const light = await ev(`(async () => { const b = await createImageBitmap(await (await fetch("data:image/png;base64,${data}")).blob());
        const c = new OffscreenCanvas(b.width, b.height).getContext("2d"); c.drawImage(b, 0, 0);
        const px = c.getImageData(0, b.height >> 1, b.width, 1).data, k = ${k}, x0 = ${at.boxes[0][0] * dpr}, sums = [];
        for (let x = 4; x < 160; x += 8) { let s = 0; for (let i = Math.round(x0 + (x - 3) * k); i < Math.round(x0 + (x + 4) * k); i++) s += (px[4 * i] || 0) / 255; sums.push(s); }
        return sums; })()`);
      const least = Math.min(...light), most = Math.max(...light);
      assert(least > k - 0.45 && most < k + 0.45 && most - least < 0.5, `columns ${least.toFixed(2)} to ${most.toFixed(2)} pixels wide, not ${k}`);
      for (const [x, y] of [[0, 0], [159, 89], [80, 45], [37, 71]]) {
        const [cx, cy] = await ev(`flop.at(${x}, ${y})`);
        await S("Input.dispatchMouseEvent", { type: "mouseMoved", x: cx, y: cy });
        /* a tick draws the game's own picture: the columns put back after it */
        const got = await ev(`(() => { const c = document.getElementById("screen"), g = c.getContext("2d"), was = g.getImageData(0, 0, 160, 90); flop.tick(1); g.putImageData(was, 0, 0);
          const v = new DataView(flop.exports.memory.buffer), i = flop.exports.web_input(); return [v.getInt32(i + 52, true), v.getInt32(i + 56, true)]; })()`);
        if (k >= 1) assert.deepEqual(got, [x, y], "the mouse over a pixel is at another to the core");
      }
      console.log(`ok web fit: ${name}, ${k.toFixed(2)} times, columns ${least.toFixed(2)} to ${most.toFixed(2)} wide`);
    } catch (e) { failed = 1; console.log(`FAIL web fit: ${name}: ${e.message}`); }
  }
} finally { await browser.close(); }
process.exit(failed);
