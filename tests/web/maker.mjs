// tests/web/maker.mjs: the web shell's pad maker (web/shell.html's maker),
// taken from the page: the USB ids from what each browser calls a pad, or
// its maker by its name where it gives none, so a core names the buttons
// printed on it (base/hand.h).
import { readFileSync } from "node:fs";
import assert from "node:assert/strict";

const html = readFileSync(new URL("../../web/shell.html", import.meta.url), "utf8");
const src = html.match(/^function maker\([\s\S]*?^}$/m);
assert(src, "no function maker in web/shell.html");
const maker = new Function(`${src[0]}\nreturn maker;`)();

for (const [id, ids] of [
  ["DualSense Wireless Controller (STANDARD GAMEPAD Vendor: 054c Product: 0ce6)", [0x054c, 0x0ce6]],   // Chrome
  ["Wireless Controller (STANDARD GAMEPAD Vendor: 054c Product: 09cc)", [0x054c, 0x09cc]],             // a DualShock 4
  ["057e-2009-Pro Controller", [0x57e, 0x2009]],                                                       // Firefox
  ["45e-28e-Microsoft X-Box 360 pad", [0x45e, 0x28e]],
  ["DualSense Wireless Controller", [0x054c, 0x0ce6]],                                                 // Safari: names only
  ["Nintendo Switch Pro Controller", [0x057e, 0]],
  ["Xbox Wireless Controller Extended Gamepad", [0, 0]],
]) assert.deepEqual(maker(id), ids, id);
console.log("ok web maker: a pad's maker from what Chrome, Firefox and Safari call it");
