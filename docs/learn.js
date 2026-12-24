/* Deliberately silent, local teaching models. No telemetry or dependencies. */
(() => {
  "use strict";
  const el = id => document.getElementById(id);
  const scan = el("scan"), mix = el("mix"), codec = el("codec");
  const drawScan = () => {
    const pct = Number(scan.value), height = 170 * pct / 100;
    el("scan-reveal").setAttribute("height", height);
    el("scan-line").setAttribute("y1", height);
    el("scan-line").setAttribute("y2", height);
    el("scan-read").value = pct + "%";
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
    el("codec-number").value = index + " / 8";
    el("codec-read").textContent = index === key ? "Frame " + index + " is independent." : "To show frame " + index + ", decode from frame " + key + ".";
    el("codec-track").setAttribute("aria-label", "Frames 1 and 5 are key frames; frame " + index + " selected; decode starting at frame " + key + ".");
  };
  let preview = 1, live = 0;
  const names = ["A", "B", "C"];
  const drawSwitch = () => {
    const draw = (id, index) => {
      el(id).textContent = names[index];
      el(id).className = "school-signal " + names[index].toLowerCase();
    };
    draw("preview-signal", preview);
    draw("live-signal", live);
    el("switch-read").textContent = "Source " + names[live] + " is on air. Source " + names[preview] + (preview === live ? " is also in preview." : " is ready.");
  };
  scan.addEventListener("input", drawScan);
  mix.addEventListener("input", drawMix);
  codec.addEventListener("input", drawCodec);
  el("prepare").addEventListener("click", () => { preview = (preview + 1) % names.length; drawSwitch(); });
  el("take").addEventListener("click", () => { live = preview; drawSwitch(); });
  el("reset").addEventListener("click", () => { preview = 1; live = 0; drawSwitch(); });
  drawScan(); drawMix(); drawCodec(); drawSwitch();
})();
