// tests/web/ease.mjs: when a sized game's page draws a smaller picture
// (web/shell.html's ease), taken from the page and given made-up seconds:
//   - pictures late as each takes the page's thread too long: every such
//     second counts, and one in time starts the count again;
//   - a page in time, however busy, a display slower than the game, and a
//     page that stood still do not count.
// Node 22 or later; run from floplib's root.
import { readFileSync } from "node:fs";
import assert from "node:assert/strict";

const html = readFileSync(new URL("../../web/shell.html", import.meta.url), "utf8");
const src = html.match(/^function ease\([\s\S]*?^}$/m);
assert(src, "no function ease in web/shell.html");
const ease = new Function(src[0] + "\nreturn ease;")(), step = 1000 / 60;

// frames shown in a second, each `cost` ms of the thread
const second = (slow, frames, cost, elapsed = 1000) => ease(slow, frames, frames * cost, elapsed, step);

for (const [frames, cost] of [[30, 18], [30, 33], [20, 45], [40, 24], [3, 300], [50, 20]])
  assert.equal(second(second(second(0, frames, cost), frames, cost), frames, cost), 3, `${frames} frames of ${cost} ms: not three late seconds`);
assert.equal(ease(1, 0, 900, 1000, step), 2, "one picture longer than a second");
for (const [frames, cost, why] of [[60, 16, "in time, with nothing to spare"], [55, 17, "a few missed"], [30, 9, "a display of 30 Hz"],
  [50, 8, "a display of 50 Hz"], [24, 12, "a display of 24 Hz, three ticks a picture"], [144, 3, "a display of 144 Hz"], [2, 5, "a page that stood still"]])
  assert.equal(second(2, frames, cost), 0, `${why}: counted as late`);
assert.equal(second(2, 3, 6, 9000), 0, "back from another tab: counted as late");
console.log("ok ease: a sized picture steps down for a thread too slow, and for no slow display");
