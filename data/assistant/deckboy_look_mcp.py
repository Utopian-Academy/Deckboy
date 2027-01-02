#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Lets an assistant on this computer that speaks MCP suggest an effect look to Deckboy.

It starts Deckboy itself and talks to it over a private pipe. It opens no
network port, takes no file path from the assistant and can't reach the show:
it works on an empty draft and a test picture, and every ability is a switch,
off until you turn it on in Settings > Control. A look is saved only when you
press SAVE there.

    python3 deckboy_look_mcp.py --read --build --preview-image --save-proposal

--app-host names Deckboy when this file isn't in Deckboy's own data folder.
"""
import argparse,base64,json,math,re,struct,subprocess,sys,time,zlib
from pathlib import Path
MAX_LINE=65536
EFFECTS=["vignette","posterise","solarise","levels","blur","glow","scanlines","channel_offset"]
W,H=192,108
def strict_object(items):
 d={}
 for k,v in items:
  if k in d:raise ValueError("duplicate key")
  d[k]=v
 return d
def send(x):
 sys.stdout.write(json.dumps(x,separators=(",",":"),ensure_ascii=False)+"\n");sys.stdout.flush()
def text(s):return {"type":"text","text":s}
def result(s,error=False):return {"content":[text(s)],"isError":error}
def png(rgb):
 if len(rgb)!=W*H*3:raise ValueError("native image length mismatch")
 def ch(t,d):return struct.pack(">I",len(d))+t+d+struct.pack(">I",zlib.crc32(t+d)&0xffffffff)
 raw=b"".join(b"\x00"+rgb[y*W*3:(y+1)*W*3] for y in range(H))
 return b"\x89PNG\r\n\x1a\n"+ch(b"IHDR",struct.pack(">IIBBBBB",W,H,8,2,0,0,0))+ch(b"IDAT",zlib.compress(raw,6))+ch(b"IEND",b"")
def schema(props,req=()):
 return {"type":"object","properties":props,"required":list(req),"additionalProperties":False}
REV={"type":"integer","minimum":0,"maximum":2**53-1}
def main():
 p=argparse.ArgumentParser(description=__doc__)
 for a in ("read","build","preview-image","save-proposal"):p.add_argument("--"+a,action="store_true")
 p.add_argument("--host",type=Path,help=argparse.SUPPRESS)  # the checks' stand-in for the app
 p.add_argument("--app-host",type=Path,help="Deckboy's program file, when it isn't found from here. The desk stays open when the assistant goes")
 args=p.parse_args()
 if not args.host and not args.app_host:
  here=Path(__file__).resolve().parents
  args.app_host=next((c for c in (here[2]/"Deckboy.exe",here[2]/"Deckboy",here[2].parent/"MacOS"/"Deckboy") if c.is_file()),None)
  if args.read and not args.app_host:p.error("Deckboy was not found; name it with --app-host")
 if not args.read and (args.build or args.preview_image or args.save_proposal):p.error("read switch required")
 if args.save_proposal and not args.build:p.error("build switch required")
 tools={}
 def add(name,desc,props,req=()):
  tools[name]={"name":name,"description":desc,"inputSchema":schema(props,req)}
 if args.read:add("deckboy_inspect_look","Inspect only this synthetic scratch-look session: revision, count and pending proposal. No show or path data.",{})
 if args.build:
  add("deckboy_begin_look","Start an empty RAM-only draft, not a live or saved project.",{"revision":REV},("revision",))
  add("deckboy_append_effect","Append a native stateless effect to this isolated draft (maximum eight, amount <= 0.8).",{"revision":REV,"effect":{"type":"string","enum":EFFECTS},"amount":{"type":"number","minimum":0,"maximum":0.8}},("revision","effect","amount"))
 if args.preview_image:add("deckboy_preview_test_pattern","A single PNG of a synthetic test pattern through the native effect stack. No device, camera, file, live output or screen capture.",{"revision":REV},("revision",))
 if args.save_proposal:add("deckboy_propose_save_look","Stage a RAM-only, create-only preset proposal for a future local owner confirmation. Does not write a file or change the project.",{"revision":REV,"name":{"type":"string","pattern":"^[a-zA-Z0-9_-]{1,40}$"}},("revision","name"))
 host=None
 if args.read:
  flags=["--read"]+["--"+k for k,v in (("build",args.build),("preview-image",args.preview_image),("save-proposal",args.save_proposal)) if v]
  launch=[str(args.app_host.resolve()),"--mcp-look-stdio"] if args.app_host else [str(args.host.resolve()),*flags]
  host=subprocess.Popen(launch,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.DEVNULL,text=True,bufsize=1)
 def native(line):
  assert host is not None
  host.stdin.write(line+"\n");host.stdin.flush()
  # fixed native maximum synthetic RGB hex; native process does no untrusted I/O.
  line=host.stdout.readline(W*H*6+80)
  if not line.endswith("\n"):raise ValueError("native response too long or unavailable")
  return line.rstrip("\n")
 def call(params):
  if not isinstance(params,dict) or set(params)!={"name","arguments"}:return result("invalid tool request",True)
  name=params["name"];v=params["arguments"]
  if not isinstance(name,str) or name not in tools or not isinstance(v,dict):return result("tool disabled or unknown",True)
  want=tools[name]["inputSchema"]["required"]
  if set(v)!=set(want):return result("invalid tool arguments",True)
  r=v.get("revision",0)
  if type(r) is not int or not 0<=r<=2**53-1:return result("invalid revision",True)
  if name=="deckboy_inspect_look": line="inspect"
  elif name=="deckboy_begin_look":line=f"begin {r}"
  elif name=="deckboy_append_effect":
   e,a=v["effect"],v["amount"]
   if not isinstance(e,str) or e not in EFFECTS or type(a) not in (int,float) or not math.isfinite(a) or not 0<=a<=.8:return result("invalid effect or amount",True)
   line=f"append {r} {e} {a:.8f}"
  elif name=="deckboy_preview_test_pattern":line=f"preview {r}"
  elif name=="deckboy_propose_save_look":
   n=v["name"]
   if not isinstance(n,str) or not re.fullmatch(r"[a-zA-Z0-9_-]{1,40}",n):return result("invalid proposal name",True)
   line=f"propose {r} {n}"
  else:return result("tool disabled",True)
  reply=native(line)
  if reply.startswith("ERR "):return result(reply[4:],True)
  if reply.startswith("IMAGE ") and name=="deckboy_preview_test_pattern":
   raw=bytes.fromhex(reply[6:]);return {"content":[{"type":"image","data":base64.b64encode(png(raw)).decode(),"mimeType":"image/png"}],"isError":False}
  if reply.startswith("OK "):
   _,rev,count,pending=reply.split()
   return result(json.dumps({"revision":int(rev),"effect_count":int(count),"save_proposal_pending":pending=="1","allowed_effects":EFFECTS}))
  return result("native protocol error",True)
 initialized=False;last_calls=[]
 try:
  while True:
   raw=sys.stdin.buffer.readline(MAX_LINE+1)
   if not raw:break
   if len(raw)>MAX_LINE or not raw.endswith(b"\n"):break # bounded transport, close
   req_id=None
   try:
    req=json.loads(raw,object_pairs_hook=strict_object,parse_constant=lambda x: (_ for _ in ()).throw(ValueError("nonfinite")))
    if not isinstance(req,dict) or req.get("jsonrpc")!="2.0":raise ValueError("invalid envelope")
    req_id=req.get("id");m=req.get("method");par=req.get("params",{})
    if "id" not in req:
     if m=="notifications/initialized" and initialized:continue
     continue
    if type(req_id) not in (int,str) or (isinstance(req_id,str) and len(req_id)>128):raise ValueError("invalid id")
    if m=="initialize":
     initialized=True;r={"protocolVersion":"2025-06-18","capabilities":{"tools":{"listChanged":False}},"serverInfo":{"name":"deckboy-look","version":"1.0"}}
    elif not initialized:raise ValueError("initialize first")
    elif m=="ping":r={}
    elif m=="tools/list":r={"tools":list(tools.values())}
    elif m=="tools/call":
     now=time.monotonic();last_calls=[t for t in last_calls if now-t<1]
     if len(last_calls)>=20:r=result("rate limit",True)
     else:last_calls.append(now);r=call(par)
    else:send({"jsonrpc":"2.0","id":req_id,"error":{"code":-32601,"message":"Method not supported"}});continue
    send({"jsonrpc":"2.0","id":req_id,"result":r})
   except (ValueError,TypeError,KeyError,OverflowError,UnicodeError,OSError,BrokenPipeError):
    send({"jsonrpc":"2.0","id":req_id,"error":{"code":-32602,"message":"Invalid or unavailable request"}})
 finally:
  if host:
   host.stdin.close()
   if args.app_host:
    # The real GUI desk is the user's process. Closing the inherited pipe
    # revokes capability; never terminate or wait on the live desk.
    host.stdout.close()
   else:
    try:host.wait(timeout=2)
    except subprocess.TimeoutExpired:host.kill();host.wait()
if __name__=="__main__":main()
