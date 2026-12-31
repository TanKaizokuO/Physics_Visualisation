/**
 * @file The theme, and nothing else. A classic script in <head>, so a stored
 * choice is in place before the first paint (the CSP forbids inline scripts).
 * Without a stored choice, site.css follows prefers-color-scheme by itself.
 *
 * It also marks a page opened with a demo's link (html[data-view]), so the
 * landing page does not flash before main.js routes.
 */
(() => {
    'use strict';
    const KEY = 'theme';
    const root = document.documentElement;
    const dark = matchMedia('(prefers-color-scheme: dark)');

    // Scripts run here, so the parts that need them may show (see site.css).
    root.classList.remove('no-js');

    try {
        const stored = localStorage.getItem(KEY);
        if (stored === 'light' || stored === 'dark') root.dataset.theme = stored;
    } catch {
        /* storage blocked: follow the system */
    }

    const hash = location.hash.slice(1);
    if (hash && !['demos', 'about', 'main'].includes(hash)) root.dataset.view = 'demo';

    const isDark = () => (root.dataset.theme ? root.dataset.theme === 'dark' : dark.matches);

    /** The browser's own colour around the page, and the toggle's words. */
    function show() {
        const button = document.getElementById('theme-toggle');
        if (button) {
            button.textContent = isDark() ? '☀ Light' : '☾ Dark';
            button.setAttribute('aria-label', isDark() ? 'Switch to the light theme' : 'Switch to the dark theme');
            button.hidden = false;
        }
        // Each meta tag has its own media query; a stored choice overrides both.
        for (const meta of document.querySelectorAll('meta[name="theme-color"]')) {
            const own = meta.media.includes('dark') ? 'dark' : 'light';
            const use = root.dataset.theme || own;
            meta.content = use === 'dark' ? '#14171f' : '#e7eaf0';
        }
    }

    document.addEventListener('DOMContentLoaded', () => {
        show();
        document.getElementById('theme-toggle')?.addEventListener('click', () => {
            root.dataset.theme = isDark() ? 'light' : 'dark';
            try {
                localStorage.setItem(KEY, root.dataset.theme);
            } catch {
                /* not kept; still applied to this page */
            }
            show();
        });
        dark.addEventListener('change', show);
    });
})();
