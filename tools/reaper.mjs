// reaper.mjs: started by tools/cdp.mjs in its own process group, with a pipe from its parent on
// stdin. The parent writes one JSON line per process it starts ({"add":{"pid","group","dir"}}) and
// per process it stops ({"del":pid}). When the pipe closes, because the parent ended in any way,
// even by SIGKILL, this kills what is still listed and removes its folders. Without it, a smoke
// or screenshot run that was killed left headless Chrome (and its SwiftShader GPU process) running.

import { rmSync } from 'node:fs';
import process from 'node:process';

/** @type {Map<number, {pid: number, group?: boolean, dir?: string}>} */
const live = new Map();
let buf = '';
let done = false;

function reap() {
    if (done) return;
    done = true;
    for (const [pid, it] of live) {
        try { process.kill(it.group ? -pid : pid, 'SIGKILL'); } catch { /* already gone */ }
    }
    // SIGKILL takes effect at once, but give the processes a moment to release their files.
    setTimeout(() => {
        for (const it of live.values()) {
            if (it.dir) try { rmSync(it.dir, { recursive: true, force: true }); } catch { /* best effort */ }
        }
        process.exit(0);
    }, 300);
}

process.stdin.setEncoding('utf8');
process.stdin.on('data', (d) => {
    buf += d;
    for (let i; (i = buf.indexOf('\n')) >= 0;) {
        const line = buf.slice(0, i);
        buf = buf.slice(i + 1);
        try {
            const m = JSON.parse(line);
            if (m.add) live.set(m.add.pid, m.add);
            else if (m.del) live.delete(m.del);
        } catch { /* ignore a bad line */ }
    }
});
process.stdin.on('end', reap);
process.stdin.on('error', reap);
for (const s of ['SIGINT', 'SIGTERM', 'SIGHUP']) process.on(s, reap);
