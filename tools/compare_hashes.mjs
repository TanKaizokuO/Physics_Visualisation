#!/usr/bin/env node
// compare_hashes.mjs: native against WebAssembly for the circle engine
// (SPEC 12.3), Node built-ins only.
//
// Reads the "State hash ..." checks that demos/circles/test.c records in
// results/circles-native.json and results/circles-wasm.json, compares their
// measured values exactly, and writes results/circles-parity.json in the
// shared/results.h format. Its headline check passes only if every state hash
// matches; only then may the page claim the browser computes exactly the same
// result as the native engine, bit for bit.
//
// Usage: node tools/compare_hashes.mjs [--native PATH] [--wasm PATH] [--out PATH]
// Exit code: 0 all hashes match, 1 a mismatch or a missing hash, 2 an input file is missing.

import { readFile, writeFile } from 'node:fs/promises';
import process from 'node:process';
import { parseArgs } from 'node:util';

const { values: opts } = parseArgs({
  options: {
    native: { type: 'string', default: 'results/circles-native.json' },
    wasm: { type: 'string', default: 'results/circles-wasm.json' },
    out: { type: 'string', default: 'results/circles-parity.json' },
  },
});

// The two halves of pe_hash() that demos/circles/test.c records; results.h
// writes them with %.17g, so each 32-bit half is exact. Any other check whose
// name starts with "State hash" is compared as well.
const REQUIRED = ['State hash after 3,600 steps (high 32 bits)', 'State hash after 3,600 steps (low 32 bits)'];
const isHashCheck = (check) => typeof check?.name === 'string' && /^state hash/i.test(check.name.trim());

async function load(file) {
  try {
    const data = JSON.parse(await readFile(file, 'utf8'));
    if (!Array.isArray(data.checks)) throw new Error('no "checks" array');
    return data;
  } catch (err) {
    console.error(`compare_hashes: cannot read ${file}: ${err.message}`);
    process.exit(2);
  }
}

const native = await load(opts.native);
const wasm = await load(opts.wasm);
const wasmByName = new Map(wasm.checks.filter(isHashCheck).map((c) => [c.name, c]));
const hashes = native.checks.filter(isHashCheck);
// A required half missing from the native file still counts, as a mismatch.
for (const name of REQUIRED) {
  if (!hashes.some((c) => c.name === name)) {
    console.error(`compare_hashes: "${name}" is missing from ${opts.native}`);
    hashes.push({ name, measured: null });
  }
}

const checks = [];
let matched = 0;
for (const n of hashes) {
  const w = wasmByName.get(n.name);
  const same = w !== undefined && typeof n.measured === 'number' && w.measured === n.measured;
  if (same) matched++;
  checks.push({
    name: `${n.name}: WebAssembly equals native`,
    measured: w?.measured ?? null,
    reference: n.measured,
    error: same ? 0 : 1,
    tolerance: 0,
    unit: '',
    pass: same,
    headline: false,
  });
  console.log(`${same ? 'ok  ' : 'FAIL'} ${n.name}: native ${n.measured}, wasm ${w?.measured ?? 'missing'}`);
}
for (const name of wasmByName.keys()) {
  if (!hashes.some((n) => n.name === name)) console.warn(`compare_hashes: ${name} is only in ${opts.wasm}`);
}

const sameCommit = native.commit === wasm.commit;
if (!sameCommit) console.warn(`compare_hashes: the files come from different commits (${native.commit}, ${wasm.commit})`);
checks.unshift({
  name: 'Native and WebAssembly runs from the same commit',
  measured: sameCommit ? 1 : 0,
  reference: 1,
  error: sameCommit ? 0 : 1,
  tolerance: 0,
  unit: '',
  pass: sameCommit,
  headline: false,
});
const allMatch = matched === hashes.length && sameCommit;
checks.unshift({
  name: 'State hashes equal, native against WebAssembly (bit for bit)',
  measured: matched,
  reference: hashes.length,
  error: hashes.length - matched,
  tolerance: 0,
  unit: 'hashes',
  pass: allMatch,
  headline: true,
});

const result = { demo: 'circles', build: 'parity', commit: native.commit ?? 'unknown', checks };
await writeFile(opts.out, `${JSON.stringify(result, null, 2)}\n`);
console.log(`compare_hashes: ${matched} of ${hashes.length} state hashes match; wrote ${opts.out}`);
process.exit(allMatch ? 0 : 1);
