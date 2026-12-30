"""Drive a Deckboy setup.exe page by page on a runner and photograph each window."""
import ctypes, sys, time, subprocess, os, winreg
from ctypes import wintypes as W
from PIL import ImageGrab
u=ctypes.windll.user32; dwm=ctypes.windll.dwmapi
try: ctypes.windll.shcore.SetProcessDpiAwareness(2)
except Exception: pass
setup, out, mode = sys.argv[1], sys.argv[2], sys.argv[3]   # mode light|dark
extra = sys.argv[4:]
os.makedirs(out, exist_ok=True)
with winreg.CreateKey(winreg.HKEY_CURRENT_USER, r"Software\Microsoft\Windows\CurrentVersion\Themes\Personalize") as k:
    for n in ("AppsUseLightTheme","SystemUsesLightTheme"): winreg.SetValueEx(k,n,0,winreg.REG_DWORD,0 if mode=="dark" else 1)
def wins():
    r=[]
    @ctypes.WINFUNCTYPE(W.BOOL,W.HWND,W.LPARAM)
    def cb(h,l):
        if u.IsWindowVisible(h): r.append((h,cls(h),txt(h)))
        return True
    u.EnumWindows(cb,0); return r
def cls(h): b=ctypes.create_unicode_buffer(256); u.GetClassNameW(h,b,256); return b.value
def txt(h): b=ctypes.create_unicode_buffer(512); u.GetWindowTextW(h,b,512); return b.value
def kids(h):
    r=[]
    @ctypes.WINFUNCTYPE(W.BOOL,W.HWND,W.LPARAM)
    def cb(c,l):
        if u.IsWindowVisible(c): r.append((c,cls(c),txt(c)))
        return True
    u.EnumChildWindows(h,cb,0); return r
n=0
def shot(h,name):
    global n; n+=1
    u.SetWindowPos(h,-1,0,0,0,0,3); time.sleep(.35)
    r=W.RECT(); dwm.DwmGetWindowAttribute(h,9,ctypes.byref(r),ctypes.sizeof(r))
    p=os.path.join(out,f"{n:02d}-{name}.png"); ImageGrab.grab((r.left,r.top,r.right,r.bottom),all_screens=True).save(p); print(p,r.right-r.left,r.bottom-r.top,flush=True)
def click(h,labels):
    for c,k,t in kids(h):
        if "Button" in k and t.replace("&","") in labels and u.IsWindowEnabled(c): u.PostMessageW(c,0xF5,0,0); return t
def find(sub):
    for h,k,t in sorted(wins(),key=lambda x:x[1]=="TWizardForm"):
        if k in("TWizardForm","TUninstallProgressForm","TSelectLanguageForm","TSetupForm","TTaskDialogForm","TMessageForm","#32770") and sub(k,t): return h,k,t
p=subprocess.Popen([setup,"/SP-","/NORESTART",*extra])
last=None; done=False; t0=time.time(); inst=0
while time.time()-t0<75 and not done:
    f=find(lambda k,t:"eckboy" in t or "Setup" in t or "Exists" in t)
    if not f: 
        if p.poll() is not None: break
        time.sleep(.2); continue
    h,k,t=f
    if k!="TWizardForm":
        shot(h,"dialog"); print("dialog",k,t,[x[2] for x in kids(h)],flush=True); click(h,("OK","Yes","Install for me only (recommended)")); time.sleep(1); continue
    ks=kids(h); sig=tuple(x[2] for x in ks if x[2] and "%" not in x[2])
    btn=[x[2].replace("&","") for x in ks if "Button" in x[1]]
    st=[x[2] for x in ks if "StaticText" in x[1]]
    if any("Next" in b for b in btn) or "Install" in btn or "Finish" in btn:
        time.sleep(.6)
        if "Finish" in btn: subprocess.run(["taskkill","/f","/im","Deckboy.exe"],capture_output=True); time.sleep(1)
        name="finish" if "Finish" in btn else ("ready" if "Install" in btn else "page")
        shot(h,name); print(btn,flush=True)
        done="Finish" in btn
        click(h,("Next","Next >","Install","Finish")); time.sleep(.5)
    else:
        inst+=1
        if inst in(1,2,4,7,12,20,35): shot(h,"installing")
        time.sleep(.15)
time.sleep(3)
