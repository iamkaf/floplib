// tests/web/sqrt.mjs MODULE: fx_sqrt as WebAssembly computes it (base/fix.c's
// f64.sqrt path) held to the exact root rounded down, by BigInt, on every
// value up to 2^20, on squares and their neighbours to 2^64, and on random ones.
import { readFileSync } from "node:fs";
const { instance } = await WebAssembly.instantiate(readFileSync(process.argv[2]), {});
const root = instance.exports.root;
function exact(v) {
  if (v < 2n) return v;
  let x = BigInt(Math.floor(Math.sqrt(Number(v))));
  while (x * x > v) x--;
  while ((x + 1n) * (x + 1n) <= v) x++;
  return x;
}
let n = 0;
function check(v) {
  const got = BigInt(root(Number(v >> 32n) >>> 0, Number(v & 0xffffffffn) >>> 0) >>> 0);
  if (got !== exact(v)) { console.log(`FAIL web sqrt: ${v} gave ${got}, not ${exact(v)}`); process.exit(1); }
  n++;
}
for (let v = 0n; v < 1n << 20n; v++) check(v);
for (let b = 1n; b < 1n << 32n; b = b * 3n / 2n + 1n) for (const d of [-1n, 0n, 1n]) { check(b * b + d); }
for (const d of [1n, 2n, 3n]) check((1n << 64n) - d);
let s = 12345n;
for (let i = 0; i < 300000; i++) { s = (s * 6364136223846793005n + 1442695040888963407n) & ((1n << 64n) - 1n); check(s >> BigInt(i % 40)); }
console.log(`ok web sqrt: ${n} roots alike`);
