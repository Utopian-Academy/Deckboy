/* Offline, local mathematical models: no audio, analytics, network or device access. */
(() => {
  "use strict";
  const $ = id => document.getElementById(id);
  const val = id => Number($(id).value);
  const out = (id, text) => { $(id+"-result").value = text; };
  const fmt = (x,n=3) => Number.isFinite(x) ? (Math.abs(x)<0.5*10**-n ? 0 : x).toFixed(n) : "∞";
  const signed = (x,n=3) => (x>0?"+":"")+fmt(x,n);
  const svg = (id,markup) => { $(id+"-plot").innerHTML=markup; };
  const rect=(x,y,w,h,fill)=>`<rect x="${x}" y="${y}" width="${w}" height="${h}" fill="${fill}"/>`;
  const path=(points,color,dash="")=>`<polyline points="${points.map(([x,y])=>fmt(x,2)+","+fmt(y,2)).join(" ")}" fill="none" stroke="${color}" stroke-width="2" ${dash?'stroke-dasharray="'+dash+'"':""}/>`;
  const text=(x,y,s,color="#f3fdca")=>`<text x="${x}" y="${y}" fill="${color}" font-size="12" font-family="monospace">${s}</text>`;
  const colors={a:"#fcfe1f",b:"#ffb2cc",c:"#79dfec",muted:"#729160",bg:"#102b18"};
  const decode = x => x<=0.04045 ? x/12.92 : ((x+0.055)/1.055)**2.4;
  const encode = x => x<=0.0031308 ? 12.92*x : 1.055*x**(1/2.4)-0.055;
  const gray = x => `rgb(${Math.round(x*255)},${Math.round(x*255)},${Math.round(x*255)})`;
  const update = {
    alias(){
      const f=val("alias-freq"),fs=val("alias-rate"),signedF=(((f+fs/2)%fs)+fs)%fs-fs/2,a=Math.abs(signedF);
      const duration=0.25, x=t=>30+t/duration*490, y=v=>86-v*48;
      const curve=freq=>Array.from({length:501},(_,i)=>{const t=i/500*duration;return [x(t),y(Math.sin(2*Math.PI*freq*t))]});
      let m=path([[30,86],[520,86]],colors.muted)+path(curve(f),colors.c)+path(curve(signedF),colors.b,"5 3");
      for(let n=0;n/fs<=duration+1e-12;n++){const t=n/fs;m+=`<circle cx="${fmt(x(t),2)}" cy="${fmt(y(Math.sin(2*Math.PI*f*t)),2)}" r="3" fill="${colors.a}"/>`;}
      m+=text(30,18,"Continuous tone",colors.c)+text(180,18,"Folded signed tone",colors.b)+text(365,18,"Samples",colors.a)+text(30,154,"0 s")+text(450,154,"0.25 s");
      svg("alias",m);
      out("alias",`Input ${f} Hz at ${fs} samples/s → ${f>fs/2?`${fmt(a,3)} Hz alias (signed ${fmt(signedF,3)} Hz)`:`${fmt(a,3)} Hz, no alias`}; Nyquist ${fmt(fs/2,1)} Hz. ${f>fs/2?"Above Nyquist.":f===fs/2?"At Nyquist: phase matters.":"Below Nyquist."}`);
    },
    blend(){
      const p=val("blend-mix")/100,ld=decode(p),ec=encode(p);
      svg("blend",text(30,21,"Encoded-space mixture")+text(300,21,"Linear-light mixture")+rect(30,33,230,94,gray(p))+rect(300,33,230,94,gray(ec))+text(30,151,"Code "+fmt(p,5))+text(300,151,"Code "+fmt(ec,5)));
      out("blend",`${fmt(p*100,0)}% white: code-space ${fmt(p,5)} → linear ${fmt(ld,5)}; linear-space ${fmt(p,5)} → code ${fmt(ec,5)}.`);
    },
    resample(){
      const n=val("resample-factor"),phase=val("resample-phase"),x=Array.from({length:24},(_,i)=>(i+phase)%2),a=[],b=[];
      for(let i=0;i<x.length;i+=n){const block=x.slice(i,i+n);a.push(block[0]);b.push(block.reduce((s,e)=>s+e,0)/block.length);}
      const row=(ar,y)=>ar.map((v,i)=>rect(30+i*500/ar.length,y,500/ar.length-0.7,25,gray(v))).join("");
      svg("resample",text(30,15,"Original 24 samples")+row(x,21)+text(30,62,"First-sample selection")+row(a,68)+text(30,109,"Box average")+row(b,115));
      const mean=ar=>ar.reduce((s,v)=>s+v,0)/ar.length;
      out("resample",`Factor ${n}, phase ${phase}: nearest mean ${fmt(mean(a))}; box mean ${fmt(mean(b))}; ${a.length} output samples. First nearest ${fmt(a[0])}, first box ${fmt(b[0])}.`);
    },
    rate(){
      const l=val("rate-lambda"),cost=[16+80*l,8+160*l,2+400*l],names=["A","B","C"],min=Math.min(...cost),wins=names.filter((_,i)=>Math.abs(cost[i]-min)<1e-8);
      svg("rate",cost.map((v,i)=>text(30,40+40*i,names[i],colors.a)+rect(56,19+40*i,v/82*440,26,wins.includes(names[i])?colors.a:colors.muted)+text(60+v/82*440,38+40*i,fmt(v))).join(""));
      out("rate",`λ=${fmt(l)}: A=${fmt(cost[0])}, B=${fmt(cost[1])}, C=${fmt(cost[2])}; ${wins.length>1?"tie":"choose"} ${wins.join("/")}.`);
    },
    drift(){
      const ppm=val("drift-ppm"),mins=val("drift-minutes"),dt=ppm*mins*60*1e-6;
      svg("drift",path([[30,85],[530,85]],colors.muted)+path([[30,85],[530,85-dt/.72*65]],colors.a)+text(30,15,"Relative clock error; zero reference")+text(30,150,"Start")+text(430,150,`${mins} min`));
      out("drift",`${ppm} ppm across ${mins} min: ${signed(dt,6)} s; ${signed(dt*48000,3)} samples at 48 kHz; ${signed(dt*60000/1001,3)} frame intervals at 59.94.`);
    },
    network(){
      const P=val("network-payload"),O=val("network-overhead"),n=val("network-streams"),B=1920*1080*20*60000/1001,wire=B*(P+O)/P,aggregate=n*wire,u=aggregate/1e10;
      svg("network",text(30,18,"Approximate 10 Gbit/s budget")+rect(30,42,500,32,"#386c50")+rect(30,42,Math.min(u,1)*500,32,u>1?colors.b:colors.a)+text(30,98,`${fmt(100*u,2)}% estimated utilization`,u>1?colors.b:colors.a)+text(30,132,"100% is the link rate, not an acceptance target"));
      out("network",`Payload ${fmt(B/1e9,6)} Gbit/s per stream; approximate wire ${fmt(wire/1e9,6)} Gbit/s; ${fmt(B/(8*P),0)} packets/s; ${n} streams ${fmt(aggregate/1e9,6)} Gbit/s, ${fmt(100*u,2)}% of 10 Gbit/s. ${u>1?"Above modeled link capacity.":"Physical pacing still unproven."}`);
    },
    metric(){
      const e=val("metric-error"),p=val("metric-peak"),ref=[16,64,128,235],obs=[16,64-e,128+e,235-e],mse=3*e*e/4,mae=3*e/4,psnr=mse===0?Infinity:10*Math.log10(p*p/mse);
      svg("metric",text(30,16,"Reference (left) vs observed (right)")+ref.map((v,i)=>{const x=30+i*125;return rect(x,30,58,74,gray(v/255))+rect(x+59,30,58,74,gray(obs[i]/255))+text(x,126,`${v}/${obs[i]}`);}).join(""));
      out("metric",`e=${e}: MAE ${fmt(mae)}; MSE ${fmt(mse)}; PSNR ${fmt(psnr,3)} dB at peak ${p}.`);
    },
    tracker(){
      const bpm=val("tracker-bpm"),rpb=val("tracker-rpb"),rows=val("tracker-rows"),requested=val("tracker-event"),i=Math.min(rows-1,requested),rt=60/(bpm*rpb),t=i*rt,frame=Math.round(t*24),error=1000*(frame/24-t);
      let m=text(30,17,"Row grid • yellow selected; cyan beat");for(let k=0;k<rows;k++){const col=k===i?colors.a:k%rpb===0?colors.c:colors.muted;m+=rect(30+k*500/rows,38,Math.max(1,500/rows-1),55,col);}
      m+=text(30,120,"Row 0")+text(425,120,"Row "+(rows-1));svg("tracker",m);
      out("tracker",`${bpm} BPM ×${rpb} rows/beat: row ${fmt(rt,6)} s, ${rows} rows ${fmt(rt*rows,6)} s, row ${i} at ${fmt(t,6)} s, nearest 24 fps frame ${frame} (${signed(error,3)} ms).${requested!==i?" Requested row clamped to last pattern row.":""}`);
    }
  };
  for(const [id,draw] of Object.entries(update)){
    const lab=$("lab-"+id);
    const sliders=[...lab.querySelectorAll("input[type=range]")];
    const redraw=()=>{ for(const input of sliders) $(input.id+"-value").value=input.value;draw(); };
    sliders.forEach(input=>input.addEventListener("input",redraw));
    lab.querySelector("button").addEventListener("click",()=>{sliders.forEach(input=>{input.value=input.defaultValue;});redraw();});
    redraw();
  }
})();

(() => {
  "use strict";
  const key = "deckboy-academy-advanced-study-record-v1";
  const checkboxes = Array.from(document.querySelectorAll(".academy-task input[data-track]"));
  const known = new Set(checkboxes.map(el => el.id));
  const byId = id => document.getElementById(id);
  let storage = null, completed = new Set();
  const action = byId("action-status"), storageStatus = byId("storage-status");
  const warnStorage = () => {
    storage = null;
    storageStatus.textContent = "Progress is available for this session only. Browser storage is unavailable. Export your record before leaving.";
  };
  // Validate shape and identifiers; no arbitrary fields or personal data accepted.
  function parse(text) {
    const data = JSON.parse(text);
    if (!data || Array.isArray(data) || Object.keys(data).sort().join(",") !== "completed,schema" ||
        data.schema !== "deckboy-academy-advanced-v1" || !Array.isArray(data.completed) ||
        data.completed.length > known.size || data.completed.some(x => typeof x !== "string" || !known.has(x)) ||
        new Set(data.completed).size !== data.completed.length) {
      throw new Error("This is not a valid study record from this version.");
    }
    return new Set(data.completed);
  }
  const serialize = () => JSON.stringify({schema:"deckboy-academy-advanced-v1",completed:checkboxes.filter(x=>completed.has(x.id)).map(x=>x.id)}, null, 2);
  try {
    storage=window.localStorage;
    // Probe using our own dedicated key, without altering the user's record.
    const probe=key+"-probe";
    storage.setItem(probe,"1");storage.removeItem(probe);
    const prior=storage.getItem(key);
    if (prior !== null) {
      try {completed=parse(prior);}
      catch {action.textContent="Existing browser record could not be read. Restore a valid exported backup or start over."; }
    }
    storageStatus.textContent="Changes save automatically in this browser. Export before changing devices.";
  } catch {warnStorage();}
  function persist() {
    if (!storage) return;
    try {storage.setItem(key,serialize());}
    catch {warnStorage();}
  }
  function draw() {
    checkboxes.forEach(box=>box.checked=completed.has(box.id));
    for (const track of ["advanced"]) {
      const boxes=checkboxes.filter(box=>box.dataset.track===track);
      const done=boxes.filter(box=>completed.has(box.id)).length;
      byId(track+"-status").textContent=`${done} of ${boxes.length} completed`;
      byId(track+"-progress").value=done;
      const next=boxes.find(box=>!completed.has(box.id));
      const resume=byId(track+"-resume");
      if (next) {
        resume.href=byId("title-"+next.id).getAttribute("href");
        resume.textContent=(done?"Continue: ":"Start: ")+byId("title-"+next.id).textContent;
      } else {
        resume.href="#capstone";
        resume.textContent="All activities marked complete • revisit course";
      }
    }
  }
  for(const box of checkboxes) {
    box.disabled=false;
    box.addEventListener("change",()=>{if(box.checked) completed.add(box.id);else completed.delete(box.id);persist();draw();action.textContent="Study record updated.";});
  }
  for(const id of ["export","print","recovery","reset"])byId(id).disabled=false;
  byId("export").addEventListener("click",()=>{
    const url=URL.createObjectURL(new Blob([serialize()+"\n"],{type:"application/json"}));
    const a=document.createElement("a");a.href=url;a.download="deckboy-advanced-progress.json";document.body.appendChild(a);a.click();a.remove();setTimeout(()=>URL.revokeObjectURL(url),1000);
    action.textContent="Progress export prepared.";
  });
  byId("print").addEventListener("click",()=>window.print());
  byId("recovery").addEventListener("change",async e=>{
    const file=e.target.files[0];if(!file)return;
    // Disable destructive state changes while a local asynchronous import is read.
    e.target.disabled=true;checkboxes.forEach(b=>b.disabled=true);byId("reset").disabled=true;
    try {
      if(file.size>65536)throw new Error("Backup is too large.");
      completed=parse(await file.text());persist();draw();
      action.textContent="Study record restored from backup. This replaced the current local checklist.";
    } catch(err) {action.textContent="Backup not restored: "+(err instanceof SyntaxError?"invalid JSON.":err.message);}
    finally{e.target.value="";e.target.disabled=false;checkboxes.forEach(b=>b.disabled=false);byId("reset").disabled=false;}
  });
  byId("reset").addEventListener("click",()=>{
    if(!window.confirm("Clear the advanced study record in this browser?"))return;
    completed.clear();persist();draw();action.textContent="Local study record cleared.";
  });
  draw();
})();
