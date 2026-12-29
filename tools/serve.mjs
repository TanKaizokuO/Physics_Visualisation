#!/usr/bin/env node
// serve.mjs: a small static server for dist/ that behaves like Cloudflare
// Workers Static Assets for this site (Node built-ins only).
//
//   - Applies the rules in <root>/_headers (Cloudflare format: a URL pattern
//     on its own line, with "*" matching anything and ":name" one segment,
//     then indented "Name: value" lines; "! Name" removes a header set by an
//     earlier rule; a header set by several rules is joined with ", ").
//   - Serves correct MIME types (.wasm application/wasm, .mjs and .js
//     text/javascript), "/" and folders as index.html, "/about" as about.html,
//     and 404.html with status 404 for anything missing (not_found_handling
//     "404-page" in wrangler.jsonc).
//   - Supports HEAD, ETag / If-None-Match and single byte ranges.
//   - Never serves _headers itself, or anything outside the root.
//
// Usage: node tools/serve.mjs [root=dist] [--port 8080] [--host 127.0.0.1]

import { createReadStream } from 'node:fs';
import { readFile, stat } from 'node:fs/promises';
import http from 'node:http';
import path from 'node:path';
import process from 'node:process';
import { parseArgs } from 'node:util';

const MIME = {
  '.html': 'text/html; charset=utf-8',
  '.htm': 'text/html; charset=utf-8',
  '.css': 'text/css; charset=utf-8',
  '.js': 'text/javascript; charset=utf-8',
  '.mjs': 'text/javascript; charset=utf-8',
  '.json': 'application/json; charset=utf-8',
  '.map': 'application/json; charset=utf-8',
  '.webmanifest': 'application/manifest+json; charset=utf-8',
  '.wasm': 'application/wasm',
  '.svg': 'image/svg+xml',
  '.png': 'image/png',
  '.jpg': 'image/jpeg',
  '.jpeg': 'image/jpeg',
  '.gif': 'image/gif',
  '.webp': 'image/webp',
  '.avif': 'image/avif',
  '.ico': 'image/x-icon',
  '.mp4': 'video/mp4',
  '.webm': 'video/webm',
  '.woff': 'font/woff',
  '.woff2': 'font/woff2',
  '.txt': 'text/plain; charset=utf-8',
  '.xml': 'application/xml; charset=utf-8',
};

// ---- _headers ------------------------------------------------------------------

function parseHeadersFile(text) {
  const rules = [];
  let current = null;
  for (const [n, raw] of text.split(/\r?\n/).entries()) {
    const line = raw.replace(/\s+$/, '');
    if (!line.trim() || line.trim().startsWith('#')) continue;
    if (!/^\s/.test(line)) {
      current = { pattern: line.trim(), regex: patternToRegex(line.trim()), set: [], remove: [] };
      rules.push(current);
      continue;
    }
    if (!current) {
      console.warn(`serve: _headers line ${n + 1}: header before any URL pattern; ignored`);
      continue;
    }
    const entry = line.trim();
    if (entry.startsWith('!')) {
      current.remove.push(entry.slice(1).trim().toLowerCase());
      continue;
    }
    const colon = entry.indexOf(':');
    if (colon <= 0) {
      console.warn(`serve: _headers line ${n + 1}: expected "Name: value"; ignored`);
      continue;
    }
    current.set.push([entry.slice(0, colon).trim(), entry.slice(colon + 1).trim()]);
  }
  return rules;
}

function patternToRegex(pattern) {
  let p = pattern;
  // Absolute patterns (https://host/path) match on the path only, here.
  const m = /^[a-z]+:\/\/[^/]+(\/.*)?$/i.exec(p);
  if (m) p = m[1] ?? '/';
  let re = '';
  for (let i = 0; i < p.length; i++) {
    const c = p[i];
    if (c === '*') {
      re += '.*';
    } else if (c === ':' && /[A-Za-z]/.test(p[i + 1] ?? '')) {
      while (/[A-Za-z0-9_]/.test(p[i + 1] ?? '')) i++;
      re += '[^/]+';
    } else {
      re += c.replace(/[.+?^${}()|[\]\\]/g, '\\$&');
    }
  }
  return new RegExp(`^${re}$`);
}

function headersFor(rules, urlPath) {
  const out = new Map(); // lower-case name -> [name, value]
  for (const rule of rules) {
    if (!rule.regex.test(urlPath)) continue;
    for (const name of rule.remove) out.delete(name);
    for (const [name, value] of rule.set) {
      const key = name.toLowerCase();
      const prev = out.get(key);
      out.set(key, [name, prev ? `${prev[1]}, ${value}` : value]);
    }
  }
  return out;
}

// ---- Files -------------------------------------------------------------------------

async function fileAt(p) {
  try {
    const s = await stat(p);
    return s.isFile() ? s : null;
  } catch {
    return null;
  }
}

// The file for a URL path, following Cloudflare's default html handling.
async function resolve(root, urlPath) {
  const rel = path.normalize(urlPath).replace(/^([/\\])+/, '');
  const full = path.join(root, rel);
  if (full !== root && !full.startsWith(root + path.sep)) return null;
  if (path.basename(full) === '_headers') return null;
  const candidates = urlPath.endsWith('/')
    ? [path.join(full, 'index.html')]
    : [full, `${full}.html`, path.join(full, 'index.html')];
  for (const c of candidates) {
    const s = await fileAt(c);
    if (s) return { file: c, stat: s };
  }
  return null;
}

// ---- Server ------------------------------------------------------------------------

function main() {
  const { values, positionals } = parseArgs({
    options: {
      port: { type: 'string', default: process.env.PORT ?? '8080' },
      host: { type: 'string', default: '127.0.0.1' },
    },
    allowPositionals: true,
  });
  const root = path.resolve(positionals[0] ?? 'dist');
  const port = Number(values.port);
  let rules = [];
  let headersMtime = -1;

  async function loadRules() {
    const s = await fileAt(path.join(root, '_headers'));
    const mtime = s ? s.mtimeMs : 0;
    if (mtime === headersMtime) return;
    headersMtime = mtime;
    rules = s ? parseHeadersFile(await readFile(path.join(root, '_headers'), 'utf8')) : [];
    console.log(`serve: ${rules.length} rules from ${s ? '_headers' : '(no _headers file)'}`);
  }

  const server = http.createServer(async (req, res) => {
    const started = Date.now();
    let status = 500;
    try {
      if (req.method !== 'GET' && req.method !== 'HEAD') {
        status = 405;
        res.writeHead(status, { Allow: 'GET, HEAD', 'Content-Type': 'text/plain; charset=utf-8' });
        res.end('Method not allowed\n');
        return;
      }
      await loadRules();
      let urlPath;
      try {
        urlPath = decodeURIComponent(new URL(req.url ?? '/', 'http://localhost').pathname);
      } catch {
        status = 400;
        res.writeHead(status, { 'Content-Type': 'text/plain; charset=utf-8' });
        res.end('Bad request\n');
        return;
      }
      if (urlPath.includes('\0')) {
        status = 400;
        res.writeHead(status);
        res.end();
        return;
      }

      let found = await resolve(root, urlPath);
      status = 200;
      if (!found) {
        status = 404;
        found = await resolve(root, '/404.html');
        if (!found) {
          res.writeHead(status, { 'Content-Type': 'text/plain; charset=utf-8' });
          res.end('Not found\n');
          return;
        }
      }

      const headers = {};
      for (const [, [name, value]] of headersFor(rules, urlPath)) headers[name] = value;
      const ext = path.extname(found.file).toLowerCase();
      headers['Content-Type'] = MIME[ext] ?? 'application/octet-stream';
      const etag = `"${found.stat.size.toString(16)}-${Math.floor(found.stat.mtimeMs).toString(16)}"`;
      headers.ETag = etag;
      headers['Last-Modified'] = found.stat.mtime.toUTCString();
      headers['Accept-Ranges'] = 'bytes';

      if (status === 200 && req.headers['if-none-match'] === etag) {
        status = 304;
        res.writeHead(status, headers);
        res.end();
        return;
      }

      let start = 0;
      let end = found.stat.size - 1;
      const range = status === 200 ? /^bytes=(\d*)-(\d*)$/.exec(req.headers.range ?? '') : null;
      if (range && (range[1] || range[2])) {
        if (range[1]) {
          start = Number(range[1]);
          if (range[2]) end = Math.min(Number(range[2]), end);
        } else {
          start = Math.max(0, found.stat.size - Number(range[2]));
        }
        if (start > end || start >= found.stat.size) {
          status = 416;
          res.writeHead(status, { 'Content-Range': `bytes */${found.stat.size}` });
          res.end();
          return;
        }
        status = 206;
        headers['Content-Range'] = `bytes ${start}-${end}/${found.stat.size}`;
      }
      headers['Content-Length'] = String(found.stat.size === 0 ? 0 : end - start + 1);
      res.writeHead(status, headers);
      if (req.method === 'HEAD' || found.stat.size === 0) {
        res.end();
        return;
      }
      const stream = createReadStream(found.file, { start, end });
      stream.on('error', () => res.destroy());
      stream.pipe(res);
    } catch (err) {
      status = 500;
      if (!res.headersSent) res.writeHead(status, { 'Content-Type': 'text/plain; charset=utf-8' });
      res.end('Internal error\n');
      console.error(err);
    } finally {
      res.on('finish', () => console.log(`${req.method} ${req.url} ${status} ${Date.now() - started} ms`));
    }
  });

  server.on('error', (err) => {
    if (err.code === 'EADDRINUSE') console.error(`serve: port ${port} is in use; try --port ${port + 1}`);
    else console.error(`serve: ${err.message}`);
    process.exit(1);
  });
  server.listen(port, values.host, () => {
    console.log(`serve: ${path.relative(process.cwd(), root) || '.'} at http://${values.host}:${port}/`);
  });
}

main();
