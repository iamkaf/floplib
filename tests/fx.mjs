// tests/fx.mjs WASM ROWS: tests/fx.c built for the web, run by Node: its
// trace, or what failed. For tests/fx.
import { readFileSync } from 'node:fs';

const [, , wasm, rows] = process.argv;
const text = at => { const m = new Uint8Array(core.memory.buffer); return new TextDecoder().decode(m.slice(at, m.indexOf(0, at))); };
const fail = (what, a, b) => console.log(`FAIL tests/fx.c on the web: ${text(what)}: ${a}, ${b}`);
const core = (await WebAssembly.instantiate(readFileSync(wasm), { env: { fail } })).instance.exports;
const bytes = readFileSync(rows);
new Uint8Array(core.memory.buffer, core.fx_rows.value, bytes.length).set(bytes);
const h = core.fx_test(bytes.length) >>> 0;
console.log(h.toString(16).padStart(8, '0'));
process.exit(h ? 0 : 1);
