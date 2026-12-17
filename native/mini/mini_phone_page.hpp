// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// mini_phone_page.hpp — the page a phone opens to control Deckboy Mini.
//
// IN THE BINARY, not in data/: Mini is packaged for three systems by three
// scripts that copy only what they name, and a page left out of one of them
// would leave that system's phones with a 404. One page, no external files,
// no network beyond Mini itself.
//
// Kept in pieces under 12 KB because MSVC refuses a single string literal
// longer than about 16 KB (C2026); adjacent pieces are joined by the compiler.
//
// The page talks to three endpoints (mini_main.cpp, "Phone control"):
//   POST /mini/pair     X-Deckboy-Pair: <code>   -> the phone's key
//   POST /mini/state    X-Deckboy-Key: <key>     -> JSON
//   POST /mini/command  X-Deckboy-Key: <key>, body = one command
// ============================================================================

#pragma once

namespace mini::phone {

inline const char* page() {
  return
R"MINIPAGE(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1, viewport-fit=cover">
<meta name="theme-color" content="#0f380f">
<meta name="apple-mobile-web-app-capable" content="yes">
<title>Deckboy Mini</title>
<style>
:root { --deep:#0f380f; --dim:#306230; --mid:#8bac0f; --bright:#9bbc0f; --ink:#0f380f; --warn:#e6b43c; --bad:#e0603c; }
* { box-sizing:border-box; -webkit-tap-highlight-color:transparent; }
html,body { margin:0; background:var(--deep); color:var(--bright); font:16px/1.35 system-ui,-apple-system,"Segoe UI",Roboto,sans-serif; }
body { padding:max(12px,env(safe-area-inset-top)) 12px max(16px,env(safe-area-inset-bottom)); max-width:560px; margin:0 auto; }
header { display:flex; align-items:center; justify-content:space-between; margin-bottom:10px; }
h1 { font-size:15px; letter-spacing:.18em; margin:0; color:var(--mid); }
#link { font-size:13px; color:var(--mid); }
#link.lost { color:var(--warn); }
.panel { background:#1c4a1c; border:1px solid var(--dim); border-radius:12px; padding:12px; margin-bottom:12px; }
#state { font-weight:700; letter-spacing:.08em; }
#name { font-size:20px; font-weight:600; margin:4px 0 8px; overflow-wrap:anywhere; }
.bar { height:6px; background:var(--dim); border-radius:3px; overflow:hidden; }
.bar > i { display:block; height:100%; width:0; background:var(--bright); }
.times { display:flex; justify-content:space-between; font-variant-numeric:tabular-nums; color:var(--mid); font-size:14px; margin-top:6px; }
.row { display:flex; gap:10px; margin-bottom:10px; }
button { font:inherit; color:var(--ink); background:var(--bright); border:0; border-radius:12px; padding:0 10px; min-height:64px; flex:1; font-weight:700; letter-spacing:.04em; touch-action:manipulation; user-select:none; -webkit-user-select:none; }
button:active { background:var(--mid); }
button.big { min-height:88px; font-size:22px; flex:1.4; }
button.quiet { background:transparent; color:var(--bright); border:1px solid var(--dim); min-height:48px; font-weight:600; }
button.danger { background:transparent; color:var(--warn); border:1px solid var(--warn); }
button.hold { position:relative; overflow:hidden; }
button.hold > span { position:absolute; left:0; bottom:0; height:5px; width:0; background:var(--deep); }
button.on { background:var(--warn); }
button:disabled { opacity:.45; }
.vol { display:flex; align-items:center; gap:10px; }
.vol button { flex:0 0 64px; }
input[type=range] { flex:1; accent-color:var(--bright); height:40px; }
#volnum { width:3ch; text-align:right; font-variant-numeric:tabular-nums; }
h2 { font-size:13px; letter-spacing:.14em; color:var(--mid); margin:4px 0 8px; font-weight:700; }
ol { list-style:none; margin:0; padding:0; }
#cues li { display:flex; gap:10px; align-items:center; padding:12px 10px; border-radius:10px; border:1px solid transparent; }
#cues li + li { margin-top:4px; }
#cues li:active { background:var(--dim); }
#cues li.live { border-color:var(--bright); background:#245524; }
#cues li .n { color:var(--mid); width:3ch; text-align:right; font-variant-numeric:tabular-nums; }
#cues li .t { flex:1; overflow-wrap:anywhere; }
#cues li .d { color:var(--mid); font-size:14px; font-variant-numeric:tabular-nums; }
#phones li { display:flex; align-items:center; gap:10px; padding:6px 0; }
#phones li span { flex:1; }
#phones li button { flex:0 0 auto; min-height:40px; padding:0 14px; }
.note { color:var(--mid); font-size:14px; margin:6px 0 0; }
.err { color:var(--warn); min-height:1.3em; margin:8px 0 0; }
#pair input { width:100%; font:700 30px/1 ui-monospace,Menlo,Consolas,monospace; letter-spacing:.3em; text-align:center; text-transform:uppercase; padding:14px 8px; border-radius:12px; border:2px solid var(--dim); background:var(--deep); color:var(--bright); margin:8px 0 12px; }
.hidden { display:none !important; }
</style>
</head>
<body>
<header><h1>DECKBOY MINI</h1><span id="link">connecting</span></header>

<section id="pair" class="panel hidden">
  <h2>PAIR THIS PHONE</h2>
  <p id="pairWhy" class="note">Type the code on the TV, or scan its QR code with the camera.</p>
  <input id="code" inputmode="text" autocomplete="off" autocapitalize="characters" spellcheck="false" maxlength="8" placeholder="------">
  <div class="row"><button id="pairGo">PAIR</button></div>
  <p class="note">No code on the TV? Stop the show on Mini, then press I on its keyboard, or use a phone that is already paired.</p>
  <p id="pairErr" class="err"></p>
</section>

<main id="control" class="hidden">
  <section class="panel">
    <div id="state">-</div>
    <div id="name">&nbsp;</div>
    <div class="bar"><i id="done"></i></div>
    <div class="times"><span id="pos">0:00</span><span id="cueOf"></span><span id="dur">0:00</span></div>
  </section>
  <div class="row">
    <button id="prev" aria-label="Previous cue">&#9664;&#9664;</button>
    <button id="play" class="big" aria-label="Play or pause">PLAY</button>
    <button id="next" aria-label="Next cue">&#9654;&#9654;</button>
  </div>
  <div class="row">
    <button id="stop" class="quiet">STOP</button>
    <button id="black" class="hold quiet">BLACKOUT<span></span></button>
  </div>
  <p class="note" style="margin:-4px 0 10px">Hold BLACKOUT to switch it on or off.</p>
  <section class="panel">
    <div class="vol">
      <button id="volDown" class="quiet" aria-label="Volume down">&minus;</button>
      <input id="vol" type="range" min="0" max="100" step="1" aria-label="Volume">
      <span id="volnum">100</span>
      <button id="volUp" class="quiet" aria-label="Volume up">+</button>
    </div>
  </section>
  <section class="panel">
    <h2>CUES</h2>
    <ol id="cues"></ol>
    <p id="noCues" class="note hidden">Mini has nothing to play yet.</p>
  </section>
  <section class="panel">
    <h2>PAIRED PHONES</h2>
    <ol id="phones"></ol>
    <div class="row" style="margin:10px 0 0"><button id="another" class="quiet">PAIR ANOTHER PHONE</button></div>
    <p id="anotherWhy" class="note"></p>
  </section>
  <p id="err" class="err"></p>
</main>
)MINIPAGE"
R"MINIPAGE(<script>
'use strict';
(() => {
  const KEY = 'deckboy-mini-key';
  const store = {
    get() { try { return localStorage.getItem(KEY) || ''; } catch { return ''; } },
    set(v) { try { v ? localStorage.setItem(KEY, v) : localStorage.removeItem(KEY); } catch { /* private mode */ } }
  };
  const $ = (id) => document.getElementById(id);
  let key = store.get();
  let listRev = '';
  let cues = [];
  let last = null;
  let polling = null;
  let failures = 0;

  async function post(path, body, extra) {
    const headers = Object.assign({ 'Content-Type': 'text/plain' }, extra || {});
    if (key) headers['X-Deckboy-Key'] = key;
    const controller = new AbortController();
    const timer = setTimeout(() => controller.abort(), 4000);
    try {
      const r = await fetch(path, { method: 'POST', cache: 'no-store', headers, body: body || '', signal: controller.signal });
      const text = await r.text();
      return { status: r.status, text };
    } finally {
      clearTimeout(timer);
    }
  }

  function clock(s) {
    if (!isFinite(s) || s < 0) s = 0;
    const m = Math.floor(s / 60), r = Math.floor(s % 60);
    return m + ':' + String(r).padStart(2, '0');
  }

  function showPair(why) {
    $('control').classList.add('hidden');
    $('pair').classList.remove('hidden');
    if (why) $('pairErr').textContent = why;
    $('link').textContent = 'not paired';
  }
  function showControl() {
    $('pair').classList.add('hidden');
    $('control').classList.remove('hidden');
  }

  async function pairWith(code) {
    $('pairErr').textContent = '';
    try {
      const saved = key;
      key = '';
      const r = await post('/mini/pair', '', { 'X-Deckboy-Pair': code });
      if (r.status === 200 && /^[0-9a-f]{32}$/.test(r.text.trim())) {
        key = r.text.trim();
        store.set(key);
        listRev = '';
        showControl();
        poll();
        return true;
      }
      key = saved;
      showPair(r.text.replace(/^ERR [^:]*: ?/, '').trim() || 'That did not work. Try the code on the TV again.');
    } catch {
      showPair('Cannot reach Mini. Is this phone on the same network?');
    }
    return false;
  }

  function render(s) {
    last = s;
    $('link').textContent = 'connected';
    $('link').classList.remove('lost');
    const state = s.blackout ? 'BLACKOUT' : s.state.toUpperCase();
    $('state').textContent = s.following ? state + '  (following the desk)' : state;
    $('name').textContent = s.cue > 0 ? s.name : (s.count ? 'Nothing on air' : 'No cues yet');
    $('cueOf').textContent = s.cue > 0 ? s.cue + ' / ' + s.count : '- / ' + s.count;
    $('pos').textContent = clock(s.position);
    $('dur').textContent = s.duration > 0 ? clock(s.duration) : '--:--';
    $('done').style.width = (s.duration > 0 ? Math.min(100, 100 * s.position / s.duration) : 0) + '%';
    $('play').textContent = s.state === 'playing' ? 'PAUSE' : 'PLAY';
    $('black').classList.toggle('on', !!s.blackout);
    if (document.activeElement !== $('vol') && !volTimer) { $('vol').value = s.volume; $('volnum').textContent = s.volume; }
    if (s.cues) { cues = s.cues; listRev = s.list; drawCues(); }
    else markLive();
    drawPhones(s);
  }

  function drawCues() {
    const ol = $('cues');
    ol.textContent = '';
    for (const c of cues) {
      const li = document.createElement('li');
      li.dataset.n = c.n;
      const n = document.createElement('span'); n.className = 'n'; n.textContent = c.n;
      const t = document.createElement('span'); t.className = 't'; t.textContent = c.name;
      const d = document.createElement('span'); d.className = 'd'; d.textContent = c.duration > 0 ? clock(c.duration) : '';
      li.append(n, t, d);
      li.addEventListener('click', () => send('TAKE ' + c.n));
      ol.appendChild(li);
    }
    $('noCues').classList.toggle('hidden', cues.length > 0);
    markLive();
  }
  function markLive() {
    for (const li of $('cues').children) li.classList.toggle('live', last && Number(li.dataset.n) === last.cue);
  }

  function drawPhones(s) {
    const ol = $('phones');
    ol.textContent = '';
    for (const p of s.phones || []) {
      const li = document.createElement('li');
      const name = document.createElement('span');
      name.textContent = p.name + (p.you ? '  (this phone)' : '');
      const forget = document.createElement('button');
      forget.className = 'danger';
      forget.textContent = 'FORGET';
      forget.addEventListener('click', () => {
        if (confirm(p.you ? 'Forget this phone? It will need the code on the TV again.' : 'Forget ' + p.name + '? It will need the code on the TV again.')) {
          send('PHONES FORGET ' + p.id);
        }
      });
      li.append(name, forget);
      ol.appendChild(li);
    }
    $('another').disabled = !s.pairable;
    $('anotherWhy').textContent = s.pairable ? 'Shows a new code on the TV for 60 seconds.'
      : s.cardUp ? 'The code is on the TV now.' : 'The code shows only when nothing is playing, so it never covers the show. Pause or stop first.';
  }

  async function poll() {
    clearTimeout(polling);
    if (!key) { showPair(''); return; }
    try {
      const r = await post('/mini/state', '', { 'X-Deckboy-List': listRev });
      if (r.status === 401) {
        key = ''; store.set('');
        showPair('This phone is no longer paired. Type the code on the TV to pair it again.');
        return;
      }
      if (r.status === 200) {
        failures = 0;
        showControl();
        render(JSON.parse(r.text));
      } else {
        $('err').textContent = r.text;
      }
    } catch {
      if (++failures >= 2) { $('link').textContent = 'cannot reach Mini'; $('link').classList.add('lost'); }
    }
    polling = setTimeout(poll, document.hidden ? 4000 : 1000);
  }

  async function send(command) {
    $('err').textContent = '';
    if (navigator.vibrate) navigator.vibrate(12);
    try {
      const r = await post('/mini/command', command);
      if (r.status === 401) { key = ''; store.set(''); showPair('This phone is no longer paired.'); return; }
      if (r.status !== 200) $('err').textContent = r.text.replace(/^ERR [^:]*: ?/, '');
    } catch {
      $('err').textContent = 'Cannot reach Mini.';
    }
    poll();
  }

  // Hold to fire, as on the desk's phone page: a pocket cannot black out a show.
  function holdButton(el, ms, fire) {
    let timer = null, start = 0, raf = 0;
    const bar = el.querySelector('span');
    const stop = () => { clearTimeout(timer); cancelAnimationFrame(raf); timer = null; if (bar) bar.style.width = '0'; };
    const grow = () => { if (!timer) return; if (bar) bar.style.width = Math.min(100, 100 * (performance.now() - start) / ms) + '%'; raf = requestAnimationFrame(grow); };
    el.addEventListener('pointerdown', (e) => { e.preventDefault(); start = performance.now(); timer = setTimeout(() => { stop(); fire(); }, ms); grow(); });
    for (const ev of ['pointerup', 'pointerleave', 'pointercancel']) el.addEventListener(ev, stop);
    el.addEventListener('contextmenu', (e) => e.preventDefault());
  }

  $('prev').addEventListener('click', () => send('SKIPBACK'));
  $('next').addEventListener('click', () => send('SKIP'));
  $('play').addEventListener('click', () => send(last && last.state === 'playing' ? 'PAUSE' : 'PLAY'));
  $('stop').addEventListener('click', () => send('STOP'));
  holdButton($('black'), 600, () => send('BLACKOUT TOGGLE'));
  let volTimer = null;
  const setVol = (v) => {
    v = Math.max(0, Math.min(100, Math.round(v)));
    $('vol').value = v; $('volnum').textContent = v;
    clearTimeout(volTimer);
    volTimer = setTimeout(() => { volTimer = null; send('VOLUME ' + v); }, 150);
  };
  $('vol').addEventListener('input', () => setVol(Number($('vol').value)));
  $('volDown').addEventListener('click', () => setVol(Number($('vol').value) - 10));
  $('volUp').addEventListener('click', () => setVol(Number($('vol').value) + 10));
  $('another').addEventListener('click', () => send('PAIR ANOTHER'));
  $('pairGo').addEventListener('click', () => pairWith($('code').value));
  $('code').addEventListener('keydown', (e) => { if (e.key === 'Enter') pairWith($('code').value); });
  document.addEventListener('visibilitychange', () => { if (!document.hidden) poll(); });

  // THE QR'S CODE is in the address's #part (never sent to a server, never in
  // a log). It is taken out of the address at once, so a bookmark or a shared
  // tab does not carry it. A phone that is already paired keeps its key and
  // leaves the code alone: trying it would burn the code for another phone.
  (async () => {
    const m = /(?:^|[#&])pair=([A-Za-z0-9]{4,10})/.exec(location.hash);
    if (m) history.replaceState(null, '', location.pathname);
    if (key) {
      try {
        const r = await post('/mini/state', '', { 'X-Deckboy-List': '' });
        if (r.status === 200) { showControl(); render(JSON.parse(r.text)); poll(); return; }
        if (r.status === 401) { key = ''; store.set(''); }
      } catch { /* fall through */ }
    }
    if (m) { $('code').value = m[1].toUpperCase(); await pairWith(m[1]); return; }
    if (key) { poll(); return; }
    showPair('');
  })();
})();
</script>
</body>
</html>
)MINIPAGE";
}

}  // namespace mini::phone
