import sys,subprocess,time,glob,os
sys.argv=[sys.argv[0],"x",sys.argv[1],sys.argv[2],sys.argv[3]]
src=open(os.path.join(os.path.dirname(os.path.abspath(__file__)),"win_shots.py")).read().split("p=subprocess.Popen")[0]
exec(src)
p=subprocess.Popen([extra[0]]); t0=time.time(); c=0; seen=0
while time.time()-t0<40:
    f=find(lambda k,t:"eckboy" in t or "ninstall" in t)
    if f:
        h,k,t=f; seen+=1
        shot(h,"uninstall-"+k); click(h,("Yes","OK")); time.sleep(.5)
    else:
        if seen: c+=1
        if c>25: break
        time.sleep(.15)
