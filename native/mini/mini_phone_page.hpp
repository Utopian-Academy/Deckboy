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
/* The desk's phone page, in Mini's own file: the Game Boy greens, hard 4px
   frames and a pressed bevel. Every row is a grid of minmax(0, 1fr), so a
   360 px phone fits it with nothing cut off. */
:root { --surface:#9bbc0f; --button:#8bac0f; --mid:#306230; --deep:#0f380f; --warn:#b8401c;
  --mono:ui-monospace,"SF Mono",Menlo,Consolas,"Roboto Mono",monospace; --read:system-ui,-apple-system,"Segoe UI",Roboto,Arial,sans-serif; }
* { box-sizing:border-box; min-width:0; -webkit-tap-highlight-color:transparent; }
html { background:var(--surface); }
body { margin:0 auto; max-width:34rem; color:var(--deep); font:16px/1.35 var(--read); padding:12px;
  padding:max(12px,env(safe-area-inset-top)) max(12px,env(safe-area-inset-right)) max(20px,env(safe-area-inset-bottom)) max(12px,env(safe-area-inset-left)); }
.hidden { display:none !important; }
button, input { font:inherit; color:inherit; }
button { font:700 13px/1.1 var(--mono); letter-spacing:.04em; min-height:48px; padding:4px 2px; cursor:pointer;
  background:var(--button); color:var(--deep); border:4px solid var(--deep); border-radius:0;
  box-shadow:inset 0 -5px 0 var(--mid); touch-action:manipulation; user-select:none; -webkit-user-select:none; }
button:active { box-shadow:none; transform:translateY(2px); }
button:disabled { opacity:.45; }
button.on { background:var(--mid); color:var(--surface); box-shadow:inset 0 -5px 0 var(--deep); }
:focus-visible { outline:3px solid var(--deep); outline-offset:2px; }
.top { display:flex; align-items:center; gap:8px; margin-bottom:10px; }
.plate { font:700 13px var(--mono); letter-spacing:.08em; padding:8px 10px; background:var(--mid); color:var(--surface); box-shadow:inset 0 0 0 3px var(--button); }
#link { flex:1; text-align:right; font:700 12px var(--mono); }
#link.lost { color:var(--warn); }
.label { font:700 12px var(--mono); letter-spacing:.06em; margin:16px 0 6px; display:flex; justify-content:space-between; gap:8px; flex-wrap:wrap; }
.label .dim { font-weight:400; opacity:.75; }
.now { padding:10px 12px; display:grid; gap:6px; box-shadow:inset 0 0 0 4px var(--mid); margin-bottom:6px; }
.now-top { display:flex; justify-content:space-between; gap:8px; font:700 12px var(--mono); }
#state.black { color:var(--warn); }
#name { font-weight:700; font-size:19px; overflow-wrap:anywhere; }
.bar { height:8px; background:var(--button); box-shadow:inset 0 0 0 1px var(--mid); }
.bar i { display:block; height:100%; width:0; background:var(--deep); }
.next { font:12px var(--mono); }
.next b { font:700 15px var(--read); }
.go { width:100%; min-height:96px; font-size:26px; margin-bottom:6px; background:var(--mid); color:var(--surface);
  box-shadow:inset 0 -8px 0 var(--deep), inset 0 0 0 3px var(--button); display:grid; place-content:center; gap:4px; }
.go small { font:400 13px var(--read); letter-spacing:0; opacity:.9; }
.row5, .row4, .row3, .row2 { display:grid; gap:6px; margin-bottom:6px; }
.row5 { grid-template-columns:repeat(5,minmax(0,1fr)); }
.row4 { grid-template-columns:repeat(4,minmax(0,1fr)); }
.row3 { grid-template-columns:repeat(3,minmax(0,1fr)); }
.row2 { grid-template-columns:repeat(2,minmax(0,1fr)); }
.row5 button { min-height:60px; font-size:15px; }
.hold { position:relative; overflow:hidden; }
.hold > span { position:absolute; left:0; bottom:0; height:6px; width:0; background:var(--deep); }
#black.on { background:var(--deep); color:var(--surface); }
.vol { display:grid; grid-template-columns:48px minmax(0,1fr) 3ch 48px; gap:8px; align-items:center; }
.vol button { min-height:48px; font-size:20px; }
input[type=range] { width:100%; height:40px; margin:0; accent-color:var(--deep); }
#volnum { font:700 14px var(--mono); text-align:right; }
.list { display:grid; grid-template-columns:minmax(0,1fr); gap:4px; }
.list button { display:grid; grid-template-columns:2.4ch minmax(0,1fr) auto; align-items:center; gap:8px; text-align:left; width:100%;
  min-height:52px; padding:4px 10px; background:var(--surface); box-shadow:none; font:700 15px var(--read); letter-spacing:0; }
.list .n { font:700 13px var(--mono); }
.list .t { overflow:hidden; text-overflow:ellipsis; white-space:nowrap; }
.list .d { font:12px var(--mono); }
.list button.picked { background:var(--button); }
.list button.live { background:var(--deep); color:var(--surface); }
.list button.arming { box-shadow:inset 0 -6px 0 var(--mid); }
.note { font-size:14px; margin:6px 0 0; }
.err { color:var(--warn); font-weight:700; min-height:1.3em; margin:8px 0 0; overflow-wrap:anywhere; }
details { margin-top:16px; border:4px solid var(--deep); padding:8px 10px; }
summary { font:700 12px var(--mono); letter-spacing:.06em; cursor:pointer; min-height:28px; display:flex; align-items:center; }
#phones { list-style:none; margin:8px 0; padding:0; display:grid; gap:6px; }
#phones li { display:grid; grid-template-columns:minmax(0,1fr) auto; gap:8px; align-items:center; }
#phones li span { overflow-wrap:anywhere; }
#phones li button { padding:4px 10px; min-height:40px; }
#pair { display:grid; gap:10px; padding:14px; box-shadow:inset 0 0 0 4px var(--mid); }
#pair h2 { font:700 14px var(--mono); letter-spacing:.06em; margin:0; }
#code { width:100%; min-height:64px; font:700 30px var(--mono); letter-spacing:.3em; text-align:center; text-transform:uppercase;
  background:var(--button); border:4px solid var(--deep); border-radius:0; padding:0 4px; }
@media (prefers-reduced-motion: reduce) { button:active { transform:none; } }
</style>
</head>
<body>
<header class="top"><span class="plate">DECKBOY MINI</span><span id="link">connecting</span></header>

<section id="pair" class="hidden">
  <h2>PAIR THIS PHONE</h2>
  <p class="note" style="margin:0">Type the code on the TV, or scan its QR code with the camera.</p>
  <input id="code" inputmode="text" autocomplete="off" autocapitalize="characters" spellcheck="false" maxlength="8" placeholder="------" aria-label="Code on the TV">
  <button id="pairGo" class="go" style="min-height:64px;font-size:20px">PAIR</button>
  <p class="note">No code on the TV? Stop the show, then press I on Mini's keyboard (MENU on a TV remote), or ask a phone that is already paired.</p>
  <p id="pairErr" class="err"></p>
</section>

<main id="control" class="hidden">
  <section class="now" aria-live="polite">
    <div class="now-top"><span id="state">-</span><span id="clock">-</span></div>
    <div id="name">-</div>
    <div class="bar"><i id="done"></i></div>
    <div class="next">NEXT <b id="nextName">-</b></div>
  </section>

  <button id="go" class="go">GO<small id="goWhat"></small></button>
  <div class="row5">
    <button id="prev" aria-label="Previous cue">|&#9664;&#9664;</button>
    <button data-cmd="SEEK -10" aria-label="Back 10 seconds">-10s</button>
    <button data-cmd="STOP">STOP</button>
    <button data-cmd="SEEK 10" aria-label="On 10 seconds">+10s</button>
    <button id="next" aria-label="Next cue">&#9654;&#9654;|</button>
  </div>
  <div class="row3">
    <button id="black" class="hold">BLACKOUT<span></span></button>
    <button id="loop" aria-pressed="false">LOOP</button>
    <button id="mute" aria-pressed="false">MUTE</button>
  </div>
  <div class="vol">
    <button id="volDown" aria-label="Volume down">&minus;</button>
    <input id="vol" type="range" min="0" max="100" step="1" aria-label="Volume">
    <span id="volnum">-</span>
    <button id="volUp" aria-label="Volume up">+</button>
  </div>

  <p class="label"><span>CUES</span><span class="dim">TAP: NEXT &middot; HOLD: PLAY NOW</span></p>
  <div id="cues" class="list"></div>
  <p id="noCues" class="note hidden">Mini has nothing to play yet.</p>

  <p class="label"><span>RUNNING ORDER</span></p>
  <div class="row3">
    <button id="shuffle" aria-pressed="false">SHUFFLE</button>
    <button id="last" aria-pressed="false">STOP AFTER</button>
    <button id="xfade">CROSSFADE</button>
  </div>
  <p id="err" class="err" role="status"></p>

  <details>
    <summary>PHONES</summary>
    <ol id="phones"></ol>
    <button id="another" style="width:100%">PAIR ANOTHER PHONE</button>
    <p id="anotherWhy" class="note"></p>
  </details>
</main>
<script>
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
  const press = (el, on) => { el.classList.toggle('on', !!on); el.setAttribute('aria-pressed', on ? 'true' : 'false'); };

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
    $('link').textContent = s.following ? 'following the desk' : 'connected';
    $('link').classList.remove('lost');
    $('state').textContent = s.blackout ? 'BLACKOUT' : s.state.toUpperCase() + (s.cue > 0 ? '  ' + s.cue + '/' + s.count : '');
)MINIPAGE"
R"MINIPAGE(    $('state').classList.toggle('black', !!s.blackout);
    $('name').textContent = s.cue > 0 ? s.name : (s.count ? 'Nothing on air' : 'No cues yet');
    $('clock').textContent = s.cue > 0 ? clock(s.position) + (s.duration > 0 ? ' / ' + clock(s.duration) : '') : '';
    $('done').style.width = (s.duration > 0 ? Math.min(100, 100 * s.position / s.duration) : 0) + '%';
    $('nextName').textContent = s.next > 0 ? s.next + '  ' + s.nextName : (s.nextName || 'nothing');
    const go = $('go');
    if (s.state === 'playing') { go.firstChild.textContent = 'PAUSE'; $('goWhat').textContent = ''; }
    else if (s.state === 'paused') { go.firstChild.textContent = 'PLAY'; $('goWhat').textContent = 'carries on ' + s.cue; }
    else { go.firstChild.textContent = 'GO'; $('goWhat').textContent = s.next > 0 ? 'plays ' + s.next + '  ' + s.nextName : ''; }
    go.disabled = !s.count;
    press($('black'), s.blackout);
    press($('loop'), s.loop);
    press($('mute'), s.muted);
    press($('shuffle'), s.shuffle);
    press($('last'), s.endAfter);
    press($('xfade'), s.crossfade > 0);
    $('xfade').textContent = s.crossfade > 0 ? 'XFADE ' + s.crossfade + 's' : 'CROSSFADE';
    if (document.activeElement !== $('vol') && !volTimer) { $('vol').value = s.volume; $('volnum').textContent = s.volume; }
    if (s.cues) { cues = s.cues; listRev = s.list; drawCues(); }
    else markCues();
    drawPhones(s);
  }

  function drawCues() {
    const box = $('cues');
    box.textContent = '';
    for (const c of cues) {
      const b = document.createElement('button');
      b.dataset.n = c.n;
      const n = document.createElement('span'); n.className = 'n'; n.textContent = c.n;
      const t = document.createElement('span'); t.className = 't'; t.textContent = c.name;
      const d = document.createElement('span'); d.className = 'd'; d.textContent = c.duration > 0 ? clock(c.duration) : 'still';
      b.append(n, t, d);
      // Tap: the cue GO plays next (picked when stopped, queued when not).
      // Hold: it plays now, as the desk's phone page does.
      holdButton(b, 500, () => send('TAKE ' + c.n), () => send((last && last.state !== 'stopped' ? 'QUEUE ' : 'SELECT ') + c.n));
      box.appendChild(b);
    }
    $('noCues').classList.toggle('hidden', cues.length > 0);
    markCues();
  }
  function markCues() {
    for (const b of $('cues').children) {
      const n = Number(b.dataset.n);
      b.classList.toggle('live', !!last && n === last.cue);
      b.classList.toggle('picked', !!last && n === last.next && n !== last.cue);
    }
  }

  function drawPhones(s) {
    const ol = $('phones');
    ol.textContent = '';
    for (const p of s.phones || []) {
      const li = document.createElement('li');
      const name = document.createElement('span');
      name.textContent = p.name + (p.you ? '  (this phone)' : '');
      const forget = document.createElement('button');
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

  // Hold to fire, as on the desk's phone page: a pocket cannot black out a
  // show. With a tap action, a short press does that instead.
  function holdButton(el, ms, fire, tap) {
    const fill = el.classList.contains('hold') ? el.lastElementChild : null;
    let timer = null, start = 0, raf = 0;
    const stop = () => { clearTimeout(timer); cancelAnimationFrame(raf); timer = null; el.classList.remove('arming'); if (fill) fill.style.width = '0'; };
    const grow = () => { if (!timer) return; if (fill) fill.style.width = Math.min(100, 100 * (performance.now() - start) / ms) + '%'; raf = requestAnimationFrame(grow); };
    el.addEventListener('pointerdown', () => { start = performance.now(); el.classList.add('arming'); timer = setTimeout(() => { stop(); fire(); }, ms); grow(); });
    el.addEventListener('pointerup', () => { const short = !!timer; stop(); if (short && tap) tap(); });
    for (const ev of ['pointerleave', 'pointercancel']) el.addEventListener(ev, stop);
    el.addEventListener('contextmenu', (e) => e.preventDefault());
    if (tap) el.addEventListener('keydown', (e) => { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); tap(); } });
  }

  $('go').addEventListener('click', () => send('GO'));
  $('prev').addEventListener('click', () => send('SKIPBACK'));
  $('next').addEventListener('click', () => send('SKIP'));
  for (const b of document.querySelectorAll('[data-cmd]')) b.addEventListener('click', () => send(b.dataset.cmd));
  holdButton($('black'), 600, () => send('BLACKOUT TOGGLE'));
  $('loop').addEventListener('click', () => send('LOOP TOGGLE'));
  $('mute').addEventListener('click', () => send('MUTE TOGGLE'));
  $('shuffle').addEventListener('click', () => send('SHUFFLE TOGGLE'));
  $('last').addEventListener('click', () => send('ENDAFTER TOGGLE'));
  $('xfade').addEventListener('click', () => send('CROSSFADE NEXT'));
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
</html>)MINIPAGE";
}

}  // namespace mini::phone
