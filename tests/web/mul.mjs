// tests/web/mul.mjs MODULE: base/rt.c's __multi3, as WebAssembly calls it for
// a 128-bit product, held to BigInt's product's low 128 bits on edges and
// on random numbers of every width.
import { readFileSync } from "node:fs";
const { instance } = await WebAssembly.instantiate(readFileSync(process.argv[2]), {});
const mul = instance.exports.mul, M = (1n << 128n) - 1n;
const words = v => [96n, 64n, 32n, 0n].map(s => Number(v >> s & 0xffffffffn) >>> 0);
let n = 0;
function check(a, b) {
  a &= M, b &= M;
  const want = a * b & M, aw = words(a), bw = words(b);
  let got = 0n;
  for (let w = 0; w < 4; w++) got |= BigInt(mul(...aw, ...bw, w) >>> 0) << BigInt(32 * w);
  if (got !== want) { console.log(`FAIL web mul: ${a} * ${b} gave ${got}, not ${want}`); process.exit(1); }
  n++;
}
const edges = [0n, 1n, 2n, 0xffffffffn, 1n << 32n, (1n << 64n) - 1n, 1n << 64n, (1n << 127n) - 1n, 1n << 127n, M];
for (const a of edges) for (const b of edges) { check(a, b); check(-a, b); check(a, -b); }
let s = 12345n;
const next = () => (s = (s * 6364136223846793005n + 1442695040888963407n) & ((1n << 64n) - 1n));
for (let i = 0; i < 100000; i++) {
  const a = (next() << 64n | next()) >> BigInt(i % 128), b = (next() << 64n | next()) >> BigInt((i * 7) % 128);
  check(i & 1 ? -a : a, i & 2 ? -b : b);
}
console.log(`ok web mul: ${n} products alike`);
