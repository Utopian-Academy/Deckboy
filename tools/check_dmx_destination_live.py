#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Actual Desk CHECK destination syntax, without sending any cue."""
import argparse
import json
import os
from pathlib import Path
import sys
import socket
import time
from example_show_runtime import Runtime
p=argparse.ArgumentParser(description=__doc__)
p.add_argument("--exe",required=True,type=Path)
p.add_argument("--work",required=True,type=Path)
p.add_argument("--reproduce-old",action="store_true",help="reproduce observed old false-green instead of requiring corrected CHECK")
p.add_argument("--exercise-loopback-fire",action="store_true",help="separate positive control: send only to a private ephemeral loopback UDP socket")
a=p.parse_args()
if sys.platform!="linux" or os.environ.get("SDL_VIDEODRIVER")!="offscreen":
    raise SystemExit("synthetic Linux offscreen fixture only")
w=a.work.resolve()
w.mkdir(parents=True,exist_ok=False)
show=w/"valid.deckboy"
show.write_text("title\tSynthetic Art-Net CHECK\nupdate_check\t0\nui_sounds\t0\n",encoding="utf8")
def inactive(db):
    s=json.loads(db.send("STATUS JSON"))
    assert all(not o["enabled"] for o in s["outputs"]),s["outputs"]
    assert all(d["active"]==0 for d in s["decks"]),s["decks"]
# Bind only an ephemeral loopback UDP port. CHECK and editor validation must
# never send there (even though it is a valid destination). No DNS or network
# reachability claim is made. The invalid host below cannot reach a real node.
listener=socket.socket(socket.AF_INET,socket.SOCK_DGRAM)
listener.bind(("127.0.0.1",0))
port=listener.getsockname()[1]
listener.setblocking(False)
def zero_packets():
    try: data,peer=listener.recvfrom(2048)
    except BlockingIOError: return
    raise AssertionError(("Unexpected DMX datagram during CHECK",peer,len(data)))
with Runtime(a.exe,w/"valid",show) as db:
    inactive(db)
    db.commands("DECK 1","DMXCUE NEW","DMXCUE SET 1=0","DMXCUE HOST 127.0.0.1",f"DMXCUE PORT {port}")
    status,check=db.send("DMXCUE"),db.send("CHECK")
    assert "1=0" in status and "127.0.0.1" in status and "nothing broken" in check
    print("valid control:",status,check,flush=True)
    try: db.send("DMXCUE HOST invalid-host")
    except RuntimeError as ex:
        assert "not an IPv4 address" in str(ex)
        print("setter invalid host rejected:",ex,flush=True)
    else: raise AssertionError("invalid host accepted by setter")
    inactive(db)
    zero_packets()
    saved=db.saved()
# A cue also carries the unrelated default OSC loopback address. Target
# only the exact DMX channel/host/universe/fade/ephemeral-port field sequence.
marker=f"\t1=0\t127.0.0.1\t0\t0\t{port}\t"
assert saved.count(marker)==1
bad=w/"malformed.deckboy"
bad.write_text(saved.replace(marker,marker.replace("127.0.0.1","invalid-host")),encoding="utf8")
with Runtime(a.exe,w/"invalid",bad) as db:
    inactive(db)
    db.commands("DECK 1","SELECT 1")
    status,check=db.send("DMXCUE"),db.send("CHECK")
    assert "1=0" in status and "invalid-host" in status
    if not a.reproduce_old:
        assert "deck 1 cue 1" in check and "invalid-host" in check and "not an IPv4 address" in check,(status,check)
    else:
        assert "nothing broken" in check,(status,check)
    print("loaded malformed host:",status,check,flush=True)
    inactive(db)
zero_packets()
print("REPRODUCED false-green Art-Net invalid IPv4 destination" if a.reproduce_old else "PATCH acceptance passed",flush=True)
print("No FIRE, TAKE, output enable, send or external probe used; loopback listener saw zero packets.",flush=True)
if a.exercise_loopback_fire:
    # Separate real valid-output control. The only destination is the local
    # listener's ephemeral port, even on an operator's network.
    loop=w/"loopback.deckboy"
    loop.write_text("title\tSynthetic loopback Art-Net FIRE\nupdate_check\t0\nui_sounds\t0\n",encoding="utf8")
    with Runtime(a.exe,w/"fire",loop) as db:
        inactive(db)
        db.commands("DECK 1","DMXCUE NEW","DMXCUE SET 1=173","DMXCUE HOST 127.0.0.1",
                    f"DMXCUE PORT {port}","DMXCUE UNIVERSE 5")
        assert "nothing broken" in db.send("CHECK")
        zero_packets()
        db.send("DMXCUE FIRE")
        listener.settimeout(0.25)
        deadline=time.monotonic()+4
        seen=0
        while time.monotonic()<deadline and seen<3:
            try: data,peer=listener.recvfrom(2048)
            except socket.timeout: continue
            assert peer[0]=="127.0.0.1",peer
            assert data[:8]==b"Art-Net\0" and data[8:10]==b"\x00\x50",data[:18]
            payload=int.from_bytes(data[16:18],"big")
            assert len(data)==18+payload and payload>=2 and data[14:16]==b"\x05\x00",data[:18]
            assert data[18]==173 and all(x==0 for x in data[19:]),tuple(data[18:32])
            seen+=1
        assert seen==3,seen
        inactive(db)
        print("Valid FIRE: 3 exact ArtDMX packets on 127.0.0.1 only; video outputs remain disabled.",flush=True)
listener.close()
