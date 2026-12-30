"""Undocumented but steady since Windows 10: set the first display's scale, as Settings does."""
import ctypes, struct, sys
u=ctypes.windll.user32
def q():
    a,b=ctypes.c_uint32(),ctypes.c_uint32(); u.GetDisplayConfigBufferSizes(2,ctypes.byref(a),ctypes.byref(b))
    p=(ctypes.c_byte*(72*a.value))(); m=(ctypes.c_byte*(64*b.value))()
    r=u.QueryDisplayConfig(2,ctypes.byref(a),p,ctypes.byref(b),m,None); assert r==0,r
    return struct.unpack_from("<IiI",bytes(p),0)   # adapter LUID, source id
lo,hi,sid=q()
buf=ctypes.create_string_buffer(struct.pack("<iIIiIiii",-3,32,lo,hi,sid,0,0,0),32)
r=u.DisplayConfigGetDeviceInfo(buf); mn,cur,mx=struct.unpack_from("<iii",buf.raw,20); print("get",r,mn,cur,mx)
S=[100,125,150,175,200,225,250,300,350,400,450,500]; rec=-mn
print("recommended",S[rec],"now",S[rec+cur],"max",S[rec+mx])
want=S.index(int(sys.argv[1]))-rec
b=ctypes.create_string_buffer(struct.pack("<iIIiIi",-4,24,lo,hi,sid,want),24)
print("set",u.DisplayConfigSetDeviceInfo(b))
