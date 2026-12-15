// tests/web/opus.mjs MODULE: Opus in WebAssembly (tests/web/opus.c) held to
// the reference vectors, tests/opus-vectors/: each decodes to libopus's own
// hash, as every native build's does (tests/opus), so a game's sound is the
// same samples in a browser.
import { readFileSync } from "node:fs";
const { instance } = await WebAssembly.instantiate(readFileSync(process.argv[2]), {});
const X = instance.exports, dir = "tests/opus-vectors/";
let n = 0, bad = 0;
for (const line of readFileSync(dir + "vectors.txt", "utf8").split("\n").filter(l => l && l[0] !== "#")) {
  const [name, ch, want] = line.split(" "), bytes = readFileSync(dir + name + ".ops");
  new Uint8Array(X.memory.buffer, X.file(), bytes.length).set(bytes);
  const got = BigInt.asUintN(64, X.decoded(bytes.length, +ch)).toString(16).padStart(16, "0");
  if (got !== want) { console.log(`FAIL web opus: ${name} decoded to ${got}, not ${want}`); bad++; }
  n++;
}
if (bad || !n) process.exit(1);
console.log(`ok web opus: ${n} vectors decoded as libopus does`);
