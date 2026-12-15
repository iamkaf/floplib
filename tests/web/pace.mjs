// tests/web/pace.mjs: the web shell's pacing (web/shell.html's pace), taken
// from the page and played against displays made up here: each frame comes
// at the display's beat after the last one's work is done, a tick costing
// what the case says, the frame's time a little off its beat as a
// browser's is. What it holds:
//   - a display at the game's rate (60, 59.94 Hz) runs one tick every
//     frame once two have run, from any phase against the page's clock,
//     when the core is quick;
//   - a display at half the rate runs two a frame; a faster one (144 Hz)
//     the game's rate, never two in one frame;
//   - a quick core that misses a frame, or stalls, catches up;
//   - a core that draws in its tick and is slow (a tick over half of one)
//     plays a tick a frame, every frame drawn, and gains nothing by
//     catching up;
//   - a sized game catches up by four, as it draws only the last.
// Node 22 or later; run from floplib's root.
import { readFileSync } from "node:fs";
import assert from "node:assert/strict";

const html = readFileSync(new URL("../../web/shell.html", import.meta.url), "utf8");
const src = html.match(/^function pace\([\s\S]*?^}$/m);
assert(src, "no function pace in web/shell.html");
const pace = new Function(src[0] + "\nreturn pace;")();

// A display of `hz`, a game of 60 Hz whose tick costs `cost` ms (a function
// of the tick's number, for a stall), played `seconds`: the frames drawn
// and the ticks run, and the most ticks in one frame.
function play({ hz, cost, seconds = 10, sized = false, phase = 0, wobble = 0.3, seed = 1 }) {
  const step = 1000 / 60, beat = 1000 / hz;
  let rnd = seed;
  const noise = () => ((rnd = (rnd * 1103515245 + 12345) % 2147483648) / 2147483648 - 0.5) * 2 * wobble;
  let t = phase, last = t, acc = 0, ticks = 0, frames = 0, most = 0, spent = [];
  const costOf = typeof cost === "function" ? cost : () => cost;
  const per = [];
  while (t < seconds * 1000) {
    const now = t + noise();
    const [due, owed] = pace(acc, Math.min(now - last, 250), step, sized, spent.length > 1 ? Math.min(...spent.slice(-2)) : Infinity);
    last = now;
    acc = owed;
    let work = 0.3;
    for (let i = 0; i < due; i++) { const c = costOf(ticks); spent.push(c); work += c; ticks++; }
    if (due) frames++;
    most = Math.max(most, due);
    per.push(due);
    t += beat * Math.max(1, Math.ceil(work / beat));   // the next beat after the work
  }
  return { frames: frames / seconds, ticks: ticks / seconds, most, per };
}

const near = (v, want, by, what) => assert(Math.abs(v - want) <= by, `${what}: ${v}, not ${want} ± ${by}`);

// At the game's rate, quick: a tick every frame, from any phase.
for (const hz of [60, 59.94, 60.05])
  for (const phase of [0, 2, 8.3, 16]) {
    const r = play({ hz, cost: 7.5, phase, seed: phase + 3 });
    assert(r.per.slice(3).every(n => n === 1), `${hz} Hz, phase ${phase}: a frame without one tick (${r.per.join("")})`);
    near(r.frames, hz, 0.2, `${hz} Hz frames a second`);
  }
console.log("ok pace: a display at the game's rate runs one tick every frame, from any phase, every frame drawn");

// Half the rate: two a frame. 144 Hz: the game's rate, one at most.
let r = play({ hz: 30, cost: 5 });
assert(r.per.slice(3).every(n => n === 2), "30 Hz: not two ticks a frame");
near(r.ticks, 60, 0.5, "30 Hz ticks a second");
r = play({ hz: 144, cost: 5 });
near(r.ticks, 60, 0.3, "144 Hz ticks a second");
assert(r.most === 1, "144 Hz: two ticks in a frame");
near(r.frames, 60, 0.3, "144 Hz frames drawn a second");
console.log("ok pace: 30 Hz runs two a frame, 144 Hz the game's rate, one at most");

// Quick, a frame missed now and then, or a stall of 80 ms: caught up.
r = play({ hz: 60, cost: n => n % 97 === 50 ? 20 : 6 });
near(r.ticks, 60, 0.2, "a missed frame: ticks a second");
assert(r.most === 2, `a missed frame: caught up by ${r.most}`);
r = play({ hz: 60, cost: n => n === 300 ? 80 : 6 });
near(r.ticks, 60, 0.3, "a stall: ticks a second");
assert(r.most === 4, `a stall: caught up by ${r.most}`);
console.log("ok pace: a quick core catches up a missed frame and a stall");

// Slow, drawing in its tick: a tick a frame, every frame drawn.
for (const cost of [10, 14.5, 24, 40]) {
  r = play({ hz: 60, cost });
  assert(r.most === 1, `a ${cost} ms tick: ${r.most} ticks in a frame`);
  assert(r.frames === r.ticks, `a ${cost} ms tick: ${r.frames} frames for ${r.ticks} ticks`);
  const beats = Math.ceil((cost + 0.3) / (1000 / 60));
  near(r.frames, 60 / beats, 0.3, `a ${cost} ms tick: frames a second`);
}
console.log("ok pace: a slow core that draws in its tick plays a tick a frame, every frame drawn");

// Sized, slow: four at most, as it draws only the last.
r = play({ hz: 60, cost: 24, sized: true });
assert(r.most === 4, `sized: caught up by ${r.most}`);
console.log("ok pace: a sized game catches up by four");
