#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Actual App fragment/stdio integration fixture, no SDL or user project."""
import pathlib,subprocess,sys,tempfile,time
exe=pathlib.Path(sys.argv[1]).resolve()
n=0
def ck(x,m):
 global n;n+=1
 if not x:raise AssertionError(m)
class Client:
 def __init__(self,root,mode):
  self.p=subprocess.Popen([str(exe),str(root),mode],stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True)
 def req(self,s):
  time.sleep(.055)
  self.p.stdin.write(s+"\n");self.p.stdin.flush()
  return self.p.stdout.readline().strip()
 def close(self):
  self.p.stdin.close();ck(self.p.wait(timeout=15)==0,"fixture exit")
with tempfile.TemporaryDirectory(prefix="deckboy-mcp-fixture-") as work:
 root=pathlib.Path(work)
 c=Client(root/"read","read");reply=c.req("inspect");ck(reply.startswith("OK "),"local read only");r=int(reply.split()[1])
 c.p.stdin.write("inspect\n");c.p.stdin.flush();ck(c.p.stdout.readline().strip()=="ERR rate_limit","native rate limit")
 ck(c.req(f"append {r} glow .4")=="ERR build_disabled","build disabled")
 ck(c.req(f"preview {r}")=="ERR preview_disabled","preview separate")
 ck(c.req(f"propose {r} demo")=="ERR save_proposal_disabled","save separate");c.close()
 c=Client(root/"live","live");ck(c.req("inspect")=="ERR offline_only","active show gate");c.close()
 c=Client(root/"accept","accept");r=int(c.req("inspect").split()[1])
 ck(c.req(f"append {r} glow .4").startswith("OK "),"native build");r=int(c.req("inspect").split()[1])
 ck(c.req(f"ownerAccept {r}")=="ERR invalid_request","no remote owner approval")
 ck(c.req(f"propose {r} smoke").startswith("OK "),"proposal staged")
 for i in range(100):
  if (root/"accept"/"mcp-smoke.chain").exists():break
  time.sleep(.02)
 ck((root/"accept"/"mcp-smoke.chain").read_text().startswith("deckboy-effect-chain 1\nname\tsmoke\neffects\tglow:0.4:"),"local-only create exclusive")
 c.close()
 print(f"PASS {n} actual App fragment/stdio/owner fixture assertions")
