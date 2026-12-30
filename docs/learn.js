/* Deliberately silent, local teaching models. No telemetry or dependencies. */
(() => {
  "use strict";
  const el = id => document.getElementById(id);
  const scan = el("scan"), mix = el("mix"), codec = el("codec");
  /* 34 lines, ten steps along each: the spot is the only thing on the wire. */
  const LINES = 34, STEPS = 10, LINE_H = 5;
  const drawScan = () => {
    const at = Number(scan.value), line = Math.min(LINES - 1, Math.floor(at / STEPS));
    const along = at >= LINES * STEPS ? 300 : 300 * (at - line * STEPS) / STEPS;
    el("scan-reveal").setAttribute("height", line * LINE_H);
    el("scan-part").setAttribute("y", line * LINE_H);
    el("scan-part").setAttribute("width", along);
    el("scan-spot").setAttribute("cx", along);
    el("scan-spot").setAttribute("cy", line * LINE_H + LINE_H / 2);
    const said = "line " + (line + 1) + " of " + LINES;
    el("scan-read").value = said;
    scan.setAttribute("aria-valuetext", said);
  };
  const drawMix = () => {
    const pct = Number(mix.value);
    el("mix-b").setAttribute("opacity", pct / 100);
    el("mix-read").value = pct + "% B";
  };
  const drawCodec = () => {
    const index = Number(codec.value), key = index <= 4 ? 1 : 5;
    const frames = Array.from(el("codec-track").children);
    frames.forEach((frame, i) => {
      frame.classList.toggle("decode", i + 1 >= key && i + 1 < index);
      frame.classList.toggle("selected", i + 1 === index);
    });
    const need = [];
    for (let f = key; f <= index; ++f) need.push(f);
    const list = need.length > 1 ? need.slice(0, -1).join(", ") + " and " + index : String(index);
    const said = index === key ? "Frame " + index + " is whole. Decode it and show it." : "To show frame " + index + ", decode " + list + ".";
    el("codec-number").value = index + " of 8";
    el("codec-read").textContent = said;
    el("codec-track").setAttribute("aria-label", "Frames 1 and 5 are whole. " + said);
  };
  let preview = 1, live = 0;
  const names = ["A", "B", "C"];
  const drawSwitch = () => {
    const draw = (id, index) => {
      el(id).textContent = names[index];
      el(id).className = "school-signal " + (id === "live-signal" ? "school-pgm " : "school-pvw ") + names[index].toLowerCase();
    };
    draw("preview-signal", preview);
    draw("live-signal", live);
    el("switch-read").textContent = "Source " + names[live] + " is on air. Source " + names[preview] + " is ready.";
  };
  scan.addEventListener("input", drawScan);
  mix.addEventListener("input", drawMix);
  codec.addEventListener("input", drawCodec);
  el("prepare").addEventListener("click", () => {
    do { preview = (preview + 1) % names.length; } while (preview === live);
    drawSwitch();
  });
  el("take").addEventListener("click", () => { [live, preview] = [preview, live]; drawSwitch(); });
  el("reset").addEventListener("click", () => { preview = 1; live = 0; drawSwitch(); });
  /* Stripes of red and green on the screen's own pixels, finer with every step
     back. (A CSS gradient blurs to red at one pixel, so this is a canvas.) */
  const walk = el("walk"), wall = el("walk-wall");
  const drawWalk = () => {
    const css = Math.max(1, 20 - Number(walk.value)), dpr = window.devicePixelRatio || 1;
    const far = Number(walk.value) >= Number(walk.max);
    const stripe = far ? 1 : Math.max(1, Math.round(css * dpr));
    wall.width = Math.max(1, Math.round(wall.clientWidth * dpr));
    wall.height = 1;
    const pen = wall.getContext("2d");
    for (let x = 0, i = 0; x < wall.width; x += stripe, ++i) {
      pen.fillStyle = i % 2 ? "#00ff00" : "#ff0000";
      pen.fillRect(x, 0, stripe, 1);
    }
    const said = css > 12 ? "close" : css > 6 ? "a few steps" : css > 1 ? "across the room" : "back of the venue";
    el("walk-read").value = said;
    walk.setAttribute("aria-valuetext", said);
  };
  window.addEventListener("resize", drawWalk);
  walk.addEventListener("input", drawWalk);
  /* The ball crosses in three seconds at any rate; only the number of jumps
     changes. It starts still, and stops when the page is hidden. */
  const fps = el("fps"), roll = el("roll"), ball = el("ball");
  let timer = 0, began = 0;
  const place = () => {
    const rate = Number(fps.value), frame = Math.floor((performance.now() - began) / 1000 * rate);
    ball.style.left = (frame / (rate * 3) % 1) * 92 + "%";
  };
  const stopBall = () => { clearInterval(timer); timer = 0; roll.textContent = "Play"; };
  const startBall = () => {
    clearInterval(timer);
    timer = setInterval(place, 1000 / Number(fps.value));
    roll.textContent = "Stop";
  };
  roll.addEventListener("click", () => { if (timer) stopBall(); else { began = performance.now(); startBall(); } });
  fps.addEventListener("input", () => { el("fps-read").value = fps.value; if (timer) startBall(); });
  document.addEventListener("visibilitychange", () => { if (document.hidden) stopBall(); });
  el("fps-read").value = fps.value;
  drawScan(); drawMix(); drawCodec(); drawSwitch(); drawWalk();
})();
