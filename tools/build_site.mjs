#!/usr/bin/env node
// build_site.mjs: assembles the site in dist/ (Node built-ins only).
//
//   1. Copies web/ into dist/, the built WebAssembly modules (.mjs + .wasm)
//      into dist/demos/, and results/*.json into dist/results/. Counts the
//      checks of the demos in web/js/manifest.js into dist/results/summary.json
//      (the totals on the landing page).
//   2. Puts a content hash in the name of every .js, .mjs, .wasm and .css
//      file and rewrites every reference to them (HST-5): HTML attributes,
//      CSS url() and @import, ES module imports, plain path strings such as
//      the module paths in web/js/manifest.js, and the .wasm name inside each
//      Emscripten module. Files are hashed leaves first, so a file's hash
//      covers the hashed names of everything it refers to; files that refer to
//      each other in a cycle share one hash over all of them.
//   3. Writes a size report with gzip sizes and fails if a budget is passed
//      (SPEC 9.3): page + styles + scripts + the hero demo at or under 300 KB,
//      every other demo module + wasm at or under 150 KB (1 KB = 1000 bytes).
//
// Usage: node tools/build_site.mjs [--web web] [--modules build/web/demos]
//          [--results results] [--demos demos] [--out dist] [--hero water-medium]
//          [--report build/size-report.json] [--strict] [--no-hash] [--no-budget]
//
// --strict fails the build when a page file refers to a script, module or
// stylesheet that does not exist (for example a demo listed in the manifest
// whose module was not built).

import { createHash } from 'node:crypto';
import { cp, mkdir, readdir, readFile, rename, rm, stat, writeFile } from 'node:fs/promises';
import path from 'node:path';
import process from 'node:process';
import { parseArgs } from 'node:util';
import { gzipSync } from 'node:zlib';
import { readManifest } from './cdp.mjs';

const HASHED_EXT = new Set(['.js', '.mjs', '.wasm', '.css']);
const TEXT_EXT = new Set(['.html', '.htm', '.css', '.js', '.mjs', '.json', '.webmanifest', '.svg', '.xml']);
// Files whose URL must never change.
const KEEP_NAME = new Set(['sw.js', 'service-worker.js']);
const KB = 1000;
const PAGE_BUDGET = 300 * KB;
const DEMO_BUDGET = 150 * KB;
const HASH_LENGTH = 10;

const posix = path.posix;

// A quoted string, url(...) or unquoted attribute value that names a file with
// one of the hashed extensions. Group 2 is the path, group 3 a query or hash.
const REF_RE = /(["'`(=])([^"'`()\s<>{}$\\]*?\.(?:m?js|wasm|css))([?#][^"'`()\s<>]*)?(?=["'`)\s>])/g;
// A template literal that builds such a path at run time; it cannot be hashed.
const DYNAMIC_RE = /\$\{[^}]*\}[^"'`\s]*\.(?:m?js|wasm)\b/g;

function fail(message) {
  console.error(`build_site: ${message}`);
  process.exit(1);
}

function options() {
  const { values } = parseArgs({
    options: {
      web: { type: 'string', default: 'web' },
      modules: { type: 'string', default: 'build/web/demos' },
      results: { type: 'string', default: 'results' },
      out: { type: 'string', default: 'dist' },
      demos: { type: 'string', default: 'demos' },
      hero: { type: 'string', default: 'water-medium' },
      report: { type: 'string', default: 'build/size-report.json' },
      strict: { type: 'boolean', default: false },
      'no-hash': { type: 'boolean', default: false },
      'no-budget': { type: 'boolean', default: false },
    },
    strict: true,
  });
  return values;
}

async function exists(p) {
  try {
    await stat(p);
    return true;
  } catch {
    return false;
  }
}

// Every file below root, as posix paths relative to root, sorted.
async function walk(root) {
  const out = [];
  async function visit(dir) {
    for (const entry of await readdir(path.join(root, dir), { withFileTypes: true })) {
      const rel = dir ? `${dir}/${entry.name}` : entry.name;
      if (entry.isDirectory()) await visit(rel);
      else if (entry.isFile()) out.push(rel);
    }
  }
  await visit('');
  return out.sort();
}

const isJunk = (name) => name.startsWith('.') || name.endsWith('~') || name.endsWith('.swp');
const extOf = (rel) => posix.extname(rel).toLowerCase();
const isText = (rel) => TEXT_EXT.has(extOf(rel));

function withHash(rel, hash) {
  const ext = posix.extname(rel);
  return `${rel.slice(0, rel.length - ext.length)}.${hash}${ext}`;
}

// The site path a reference names, if it is one of `known`.
function resolveRef(fromRel, ref, known) {
  if (/^[a-z][a-z0-9+.-]*:/i.test(ref) || ref.startsWith('//')) return null; // https:, data:, node: ...
  const candidates = [];
  if (ref.startsWith('/')) {
    candidates.push(posix.normalize(ref.slice(1)));
  } else {
    candidates.push(posix.normalize(posix.join(posix.dirname(fromRel), ref)));
    if (!ref.startsWith('.')) candidates.push(posix.normalize(ref)); // relative to the site root
  }
  return candidates.find((c) => known.has(c)) ?? null;
}

function references(fromRel, text, known) {
  const found = [];
  for (const m of text.matchAll(REF_RE)) {
    const target = resolveRef(fromRel, m[2], known);
    if (target) found.push(target);
  }
  return found;
}

// Rewrite every reference whose target has a new name; only the file name changes.
function rewrite(fromRel, text, known, renamed) {
  return text.replace(REF_RE, (whole, open, ref, suffix = '') => {
    const target = resolveRef(fromRel, ref, known);
    const next = target && renamed.get(target);
    if (!next) return whole;
    const base = posix.basename(target);
    return `${open}${ref.slice(0, ref.length - base.length)}${posix.basename(next)}${suffix}`;
  });
}

// Strongly connected components (Tarjan). Components come out leaves first:
// each one after every component it refers to.
function components(nodes, edges) {
  let index = 0;
  const idx = new Map();
  const low = new Map();
  const onStack = new Set();
  const stack = [];
  const result = [];
  function connect(v) {
    idx.set(v, index);
    low.set(v, index);
    index++;
    stack.push(v);
    onStack.add(v);
    for (const w of edges.get(v) ?? []) {
      if (!idx.has(w)) {
        connect(w);
        low.set(v, Math.min(low.get(v), low.get(w)));
      } else if (onStack.has(w)) {
        low.set(v, Math.min(low.get(v), idx.get(w)));
      }
    }
    if (low.get(v) === idx.get(v)) {
      const scc = [];
      let w;
      do {
        w = stack.pop();
        onStack.delete(w);
        scc.push(w);
      } while (w !== v);
      result.push(scc.sort());
    }
  }
  for (const v of nodes) if (!idx.has(v)) connect(v);
  return result;
}

async function copyInputs(opts, out) {
  await rm(out, { recursive: true, force: true });
  await mkdir(out, { recursive: true });
  await cp(opts.web, out, {
    recursive: true,
    filter: (src) => !isJunk(path.basename(src)) || path.resolve(src) === path.resolve(opts.web),
  });

  const modules = [];
  if (await exists(opts.modules)) {
    await mkdir(path.join(out, 'demos'), { recursive: true });
    for (const name of (await readdir(opts.modules)).sort()) {
      if (!/\.(mjs|wasm)$/.test(name)) continue;
      await cp(path.join(opts.modules, name), path.join(out, 'demos', name));
      if (name.endsWith('.mjs')) modules.push(name.slice(0, -4));
    }
  } else {
    console.warn(`build_site: warning: no modules folder ${opts.modules}; the site has no demos`);
  }

  let results = 0;
  if (await exists(opts.results)) {
    await mkdir(path.join(out, 'results'), { recursive: true });
    for (const name of (await readdir(opts.results)).sort()) {
      if (!name.endsWith('.json')) continue;
      await cp(path.join(opts.results, name), path.join(out, 'results', name));
      results++;
    }
  }
  return { modules, results };
}

// Totals for the landing page, counted from the results files of the demos in
// the manifest, native and WebAssembly. A build is one demo at one quality
// level; engines are those the demos' demo.mk files name.
async function writeSummary(opts, out) {
  const { DEMOS } = await readManifest(path.join(opts.web, 'js', 'manifest.js'));
  let checks = 0;
  let passed = 0;
  let builds = 0;
  const engines = new Set();
  for (const d of DEMOS) {
    const mk = await readFile(path.join(opts.demos, d.id, 'demo.mk'), 'utf8').catch(() => '');
    const engine = mk.match(new RegExp(`^${d.id}_ENGINE\\s*:=\\s*(\\S+)`, 'm'))?.[1];
    if (engine && engine !== 'none') engines.add(engine);
    for (const base of d.variants ? d.variants.map((v) => `${d.id}-${v.id}`) : [d.id]) {
      let measured = false;
      for (const build of ['native', 'wasm']) {
        const file = path.join(opts.results, `${base}-${build}.json`);
        if (!(await exists(file))) continue;
        const list = JSON.parse(await readFile(file, 'utf8')).checks ?? [];
        checks += list.length;
        passed += list.filter((c) => c.pass === true).length;
        measured = true;
      }
      if (measured) builds++;
    }
  }
  const summary = { checks, passed, demos: DEMOS.length, engines: engines.size, builds };
  await mkdir(path.join(out, 'results'), { recursive: true });
  await writeFile(path.join(out, 'results', 'summary.json'), `${JSON.stringify(summary)}\n`);
  console.log(`build_site: ${passed} of ${checks} checks pass, ${DEMOS.length} demos, ${engines.size} engines, ${builds} builds`);
}

// Content hashes in file names, leaves first. Returns old path -> new path.
async function hashNames(out, files) {
  const known = new Set(files);
  const hashable = files.filter((f) => HASHED_EXT.has(extOf(f)) && !KEEP_NAME.has(posix.basename(f)));
  const hashableSet = new Set(hashable);
  const texts = new Map();
  for (const f of files) if (isText(f)) texts.set(f, await readFile(path.join(out, f), 'utf8'));

  const edges = new Map();
  for (const f of hashable) {
    if (!texts.has(f)) continue;
    edges.set(f, [...new Set(references(f, texts.get(f), known))].filter((t) => hashableSet.has(t) && t !== f));
  }

  const renamed = new Map();
  for (const scc of components(hashable, edges)) {
    // References out of this component already point at final names.
    const content = new Map();
    for (const f of scc) {
      content.set(f, texts.has(f) ? rewrite(f, texts.get(f), known, renamed) : await readFile(path.join(out, f)));
    }
    const h = createHash('sha256');
    for (const f of scc) {
      if (scc.length > 1) h.update(`${f}\0`);
      h.update(content.get(f));
    }
    const hash = h.digest('hex').slice(0, HASH_LENGTH);
    for (const f of scc) renamed.set(f, withHash(f, hash));
    for (const f of scc) {
      const next = renamed.get(f);
      if (texts.has(f)) {
        // Members of a cycle refer to each other by their new names too.
        const text = scc.length > 1 ? rewrite(f, content.get(f), known, renamed) : content.get(f);
        await writeFile(path.join(out, next), text);
        await rm(path.join(out, f));
        texts.delete(f);
      } else {
        await rename(path.join(out, f), path.join(out, next));
      }
    }
  }

  // Everything else that can refer to them: HTML, JSON, kept-name scripts ...
  for (const [f, text] of texts) {
    const next = rewrite(f, text, known, renamed);
    if (next !== text) await writeFile(path.join(out, f), next);
  }
  return renamed;
}

// References in the page's own files (from web/) to scripts, modules or
// stylesheets that do not exist, and run-time-built paths that cannot be hashed.
async function checkReferences(out, webFiles, files) {
  const known = new Set(files);
  const missing = [];
  const dynamic = [];
  for (const f of webFiles) {
    if (!isText(f) || !known.has(f)) continue;
    const text = await readFile(path.join(out, f), 'utf8');
    for (const m of text.matchAll(REF_RE)) {
      const ref = m[2];
      if (/^[a-z][a-z0-9+.-]*:/i.test(ref) || ref.startsWith('//')) continue;
      if (posix.basename(ref).startsWith('.')) continue; // an extension test such as '.wasm'
      if (!resolveRef(f, ref, known)) missing.push(`${f}: ${ref}`);
    }
    for (const m of text.matchAll(DYNAMIC_RE)) dynamic.push(`${f}: ${m[0]}`);
  }
  return { missing, dynamic };
}

function gzipSize(buffer) {
  return gzipSync(buffer, { level: 9 }).length;
}

const kb = (n) => `${(n / KB).toFixed(1).padStart(7)} KB`;

async function sizeReport(out, opts, renamed, modules) {
  const files = await walk(out);
  const sizes = new Map();
  for (const f of files) {
    const buf = await readFile(path.join(out, f));
    sizes.set(f, { bytes: buf.length, gzip: gzipSize(buf) });
  }
  const finalName = (rel) => renamed.get(rel) ?? rel;
  const sum = (list) => list.reduce((a, f) => a + (sizes.get(f)?.gzip ?? 0), 0);

  // The first load: the page, its styles and its scripts (everything outside demos/).
  const pageFiles = files.filter(
    (f) => f === 'index.html' || (/\.(css|m?js)$/.test(f) && !f.startsWith('demos/')),
  );
  const moduleFiles = (stem) => [finalName(`demos/${stem}.mjs`), finalName(`demos/${stem}.wasm`)].filter((f) => sizes.has(f));

  const report = { unit: 'gzip -9 bytes; 1 KB = 1000 bytes', budgets: { page: PAGE_BUDGET, demo: DEMO_BUDGET }, groups: [], files: [] };
  const over = [];

  const page = sum(pageFiles);
  const heroFiles = moduleFiles(opts.hero);
  const hero = sum(heroFiles);
  if (!modules.includes(opts.hero)) {
    console.warn(`build_site: warning: hero demo ${opts.hero} was not built; the first-load figure leaves it out`);
  }
  const first = page + hero;
  report.groups.push({ name: 'page, styles and scripts', gzip: page, files: pageFiles });
  report.groups.push({ name: `hero demo ${opts.hero}`, gzip: hero, files: heroFiles });
  report.groups.push({ name: 'first load', gzip: first, budget: PAGE_BUDGET, ok: first <= PAGE_BUDGET });
  if (first > PAGE_BUDGET) over.push(`first load (page + hero ${opts.hero}) is ${kb(first).trim()}, budget ${PAGE_BUDGET / KB} KB`);

  console.log('size report (gzip -9; 1 KB = 1000 bytes)');
  console.log(`  page, styles and scripts       ${kb(page)}`);
  console.log(`  hero ${opts.hero.padEnd(26)}${kb(hero)}`);
  console.log(`  first load                     ${kb(first)} of ${PAGE_BUDGET / KB} KB  ${first <= PAGE_BUDGET ? 'ok' : 'OVER'}`);

  for (const stem of modules) {
    if (stem === opts.hero) continue;
    const list = moduleFiles(stem);
    const total = sum(list);
    const ok = total <= DEMO_BUDGET;
    report.groups.push({ name: `demo ${stem}`, gzip: total, budget: DEMO_BUDGET, ok, files: list });
    console.log(`  demo ${stem.padEnd(26)}${kb(total)} of ${DEMO_BUDGET / KB} KB  ${ok ? 'ok' : 'OVER'}`);
    if (!ok) over.push(`demo ${stem} is ${kb(total).trim()}, budget ${DEMO_BUDGET / KB} KB`);
  }
  for (const f of files) report.files.push({ path: f, ...sizes.get(f) });
  report.ok = over.length === 0;
  report.over = over;
  return report;
}

async function main() {
  const opts = options();
  const out = path.resolve(opts.out);
  const web = path.resolve(opts.web);
  const cwd = path.resolve('.');
  if (out === cwd || out === path.parse(out).root || web === out || web.startsWith(out + path.sep)) {
    fail(`refusing to replace ${opts.out}: it would delete the sources`);
  }
  if (!(await exists(path.join(opts.web, 'index.html')))) fail(`${opts.web}/index.html not found`);

  const webFiles = (await walk(opts.web)).filter((f) => !f.split('/').some(isJunk));
  const { modules, results } = await copyInputs(opts, out);
  await writeSummary(opts, out);
  const files = await walk(out);
  console.log(`build_site: ${webFiles.length} page files, ${modules.length} demo modules, ${results} results files`);

  const renamed = opts['no-hash'] ? new Map() : await hashNames(out, files);
  if (!opts['no-hash']) console.log(`build_site: content hash added to ${renamed.size} file names`);

  const finalFiles = await walk(out);
  const finalWeb = webFiles.map((f) => renamed.get(f) ?? f);
  const { missing, dynamic } = await checkReferences(out, finalWeb, finalFiles);
  for (const d of dynamic) console.warn(`build_site: warning: path built at run time cannot be hashed: ${d}`);
  for (const m of missing) console.warn(`build_site: ${opts.strict ? 'error' : 'warning'}: missing file: ${m}`);

  const report = await sizeReport(out, opts, renamed, modules);
  report.renamed = Object.fromEntries(renamed);
  report.missing = missing;
  if (opts.report) {
    await mkdir(path.dirname(path.resolve(opts.report)), { recursive: true });
    await writeFile(opts.report, `${JSON.stringify(report, null, 2)}\n`);
  }

  let failed = false;
  if (opts.strict && missing.length) {
    console.error(`build_site: ${missing.length} references to files that do not exist`);
    failed = true;
  }
  if (!report.ok) {
    for (const o of report.over) console.error(`build_site: over budget: ${o}`);
    if (!opts['no-budget']) failed = true;
  }
  if (failed) process.exit(1);
  console.log(`build_site: ${opts.out}/ is ready`);
}

main().catch((err) => fail(err?.stack ?? String(err)));
