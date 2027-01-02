#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
import base64,json,subprocess,sys
from pathlib import Path
root=Path(__file__).resolve().parent
script=root.parent/"data"/"assistant"/"deckboy_look_mcp.py"
host=Path(sys.argv[1]).resolve()
checks=0
def ck(value,message):
 global checks;checks+=1
 if not value:raise AssertionError(message)
class Client:
 def __init__(self,*flags):
  self.proc=subprocess.Popen([sys.executable,str(script),"--host",str(host),*flags],stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True)
  self.id=0;self.send("initialize",{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"test","version":"1"}})
 def send(self,method,params={}):
  self.id+=1;self.proc.stdin.write(json.dumps({"jsonrpc":"2.0","id":self.id,"method":method,"params":params})+"\n");self.proc.stdin.flush()
  return json.loads(self.proc.stdout.readline())
 def names(self):return {i["name"] for i in self.send("tools/list")["result"]["tools"]}
 def call(self,tool,**args):return self.send("tools/call",{"name":"deckboy_"+tool,"arguments":args})["result"]
 def state(self):return json.loads(self.call("inspect_look")["content"][0]["text"])
 def close(self):self.proc.stdin.close();ck(self.proc.wait(timeout=5)==0,"host exit")
c=Client();ck(c.names()==set(),"default off");ck(c.call("inspect_look")["isError"],"disabled direct call");ck("error" in c.send("resources/list"),"no resources");c.close()
c=Client("--read");ck(c.names()=={"deckboy_inspect_look"},"read-only initial");r=c.state()["revision"];ck(c.call("append_effect",revision=r,effect="glow",amount=.3)["isError"],"build off");ck(c.call("preview_test_pattern",revision=r)["isError"],"preview off");ck(c.call("propose_save_look",revision=r,name="look")["isError"],"save off");c.close()
c=Client("--read","--build","--preview-image","--save-proposal")
r=c.state()["revision"];ck(len(c.names())==5,"opt-in tools")
for bad in ("../../a","glow\nTAKE","strobe","FX ADD glow","feedback","camera"):
 ck(c.call("append_effect",revision=r,effect=bad,amount=.3)["isError"],"refused token")
ck(c.call("append_effect",revision=r,effect="glow",amount=1.0)["isError"],"bounded amount")
ck(c.call("append_effect",revision=r,effect="glow",amount=.3,command="TAKE")["isError"],"no raw extra")
a=c.call("preview_test_pattern",revision=r);ck(not a["isError"],"synthetic PNG");raw=base64.b64decode(a["content"][0]["data"]);ck(raw.startswith(b"\x89PNG\r\n\x1a\n"),"PNG signature")
ck(not c.call("append_effect",revision=r,effect="vignette",amount=.7)["isError"],"native safe effect");rev=c.state()["revision"]
ck(c.call("append_effect",revision=r,effect="glow",amount=.3)["isError"],"stale token")
b=c.call("preview_test_pattern",revision=rev);ck(a["content"][0]["data"]!=b["content"][0]["data"],"native changed picture")
ck(c.call("propose_save_look",revision=rev,name="../overwrite")["isError"],"no path")
ck(not c.call("propose_save_look",revision=rev,name="approved-look")["isError"],"RAM-only proposal")
ck(c.state()["save_proposal_pending"],"pending remains uncommitted")
ck(c.call("owner_accept",revision=rev)["isError"],"owner action unavailable to MCP")
# Reconnect invalidates scratch, no persistent state.
c.close();c=Client("--read");ck(c.state()["effect_count"]==0 and not c.state()["save_proposal_pending"],"no persistent project write");c.close()
print(f"PASS {checks} MCP stdio protocol/safety assertions")
