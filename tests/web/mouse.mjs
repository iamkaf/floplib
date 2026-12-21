// Drive the page's pointer handlers with a chord between two ticks.
import { readFileSync } from "node:fs";
import assert from "node:assert/strict";

const html = readFileSync(new URL("../../web/shell.html", import.meta.url), "utf8");
const src = html.slice(html.indexOf("/* ---- the mouse ----"), html.indexOf("/* the core's pointer"));
const events = {}, stamps = [];
const listen = (type, f) => { events[type] = f; };
const canvas = { addEventListener: listen, focus() {}, requestPointerLock() {} };
const document = { addEventListener: listen, documentElement: canvas, pointerLockElement: canvas };
const [tick, padInHand, hand] = new Function("addEventListener", "canvas", "document", "startSound", "stamp",
  src + "\nreturn [mode => { want = mode; const m = buttons | clicked; clicked = 0; return m; }, () => (padInHand(), mx), () => [padHand, mx, my]];")
  (listen, canvas, document, () => {}, (...s) => stamps.push(s));
function pointer(type, button, buttons, timeStamp) {
  events[type]({ pointerType: "mouse", button, buttons, timeStamp, movementX: 0, movementY: 0 });
}

tick(2);
pointer("pointerdown", 0, 1, 1);
assert.equal(tick(2), 1);
for (const [button, mask, bit] of [[3, 8, 32], [4, 16, 64]]) {
  pointer("pointermove", button, 1 | mask, 2);
  pointer("pointermove", -1, 1 | mask, 3);
  pointer("pointermove", button, 1, 4);
  assert.equal(tick(2), 1 | bit);
  assert.equal(tick(2), 1);
  assert.deepEqual(stamps.splice(1), [[2, bit, 1, 2], [2, bit, 0, 4]]);
}
pointer("pointerup", 0, 0, 5);
assert.equal(tick(4), 0);
assert.deepEqual(stamps.splice(0), [[2, 1, 1, 1], [2, 1, 0, 5]]);

// The button that acquired pointer lock belongs to the shell.
pointer("pointerdown", 0, 1, 6);
events.pointerlockchange({});
pointer("pointermove", 3, 9, 7);
pointer("pointermove", 0, 8, 8);
pointer("pointerup", 3, 0, 9);
assert.equal(tick(4), 32);
assert.deepEqual(stamps, [[2, 32, 1, 7], [2, 32, 0, 9]]);
// A pad's use hides the pointer, whose core has none, until the mouse moves past a nudge or is pressed.
tick(2);
document.pointerLockElement = null;
events.pointerlockchange({});
const move = (clientX, clientY, type = "pointermove") =>
  events[type]({ pointerType: "mouse", button: type === "pointerdown" ? 0 : -1, buttons: 0, timeStamp: 9, movementX: 0, movementY: 0, clientX, clientY });
move(300, 200);
assert.deepEqual(hand(), [false, 300, 200]);
padInHand();
assert.deepEqual(hand(), [true, -1, -1]);
move(300, 200), move(305, 205);
assert.deepEqual(hand(), [true, -1, -1]);
move(306, 210);
assert.deepEqual(hand(), [false, 306, 210]);
padInHand();
move(400, 100, "pointerdown");
assert.deepEqual(hand(), [false, 400, 100]);
console.log("ok web: a pad's use hides the pointer until the mouse is used, not nudged");
console.log("ok web: mouse chords keep taps and both stamps, except the click that locks");
