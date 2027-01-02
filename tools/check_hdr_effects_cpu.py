#!/usr/bin/env python3
"""The HDR effects' shaders, run on this computer's processor.

Every effect has an 8-bit shader (engine/gpu_effects.hlsl and the experiments')
and one in half floats for HDR pictures (engine/gpu_effects_deep.hpp). They must
be the same effect, and only Windows can run them. This turns both into C++ for
clang's vector types (tools/hdr_effects_cpu), links them with a build's object
files and asks what `Deckboy --hdr-effects-check` asks of a real card
(engine/hdr_effects_check.hpp), so a change to either is known to be right
before a Windows machine sees it.

    python3 tools/check_hdr_effects_cpu.py [--build build] [effect ...]

Needs clang++ and a Linux build made with ninja.
"""
import argparse
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ENGINE = ROOT / "native/engine"


def conv(text,name,quant):
    t=text
    # drop preprocessor blocks for targets: evaluate with cpp-like: keep only #define consts
    p=subprocess.run(['clang','-E','-P','-x','c++','-DDECKBOY_CORE_ONLY','-'],input=re.sub(r'#include.*','',t),capture_output=True,text=True)
    assert p.returncode==0,p.stderr
    t=p.stdout
    entries=re.findall(r'\[numthreads\(([^)]*)\)\]\s*void (\w+)\(',t)
    t=re.sub(r'\[numthreads\([^)]*\)\]','',t)
    t=re.sub(r'\[(unroll|loop|branch|flatten)\]','',t)
    t=re.sub(r'\s*:\s*register\([^)]*\)','',t)
    t=re.sub(r'\s*:\s*SV_\w+','',t)
    t=re.sub(r'cbuffer \w+\s*\{(.*?)\}\s*;?',lambda m:m.group(1)+'\nTEXTURES\n',t,count=1,flags=re.S)
    t=re.sub(r'\bTexture2D<float4>\s+\w+\s*;','',t); t=re.sub(r'SamplerState\s+\w+\s*;','',t)
    t=re.sub(r'RWTexture2D<[^>]*>\s+\w+\s*;','',t); t=re.sub(r'RWStructuredBuffer<(\w+)>\s+(\w+)\s*;',r'\1 \2[1];',t)
    t=t.replace('groupshared ','')
    t=re.sub(r'\bout (\w+) (\w+)(?=\s*[,)])',r'\1& \2',t); t=re.sub(r'\bout (\w+) (\w+)\[',r'\1 \2[',t)
    t=re.sub(r'(?<![\w.])((?:\d+\.\d*|\.\d+)(?:[eE][-+]?\d+)?|\d+[eE][-+]?\d+)(?![\w.])',r'\1f',t)
    t=t.replace('a.xxxx','float4(a,a,a,a)')
    t=re.sub(r'\bstatic const\b','static constexpr',t)
    for v in ('float','int','uint'):
        for n in '234': t=re.sub(r'\b%s%s\s*\('%(v,n),'mk_%s%s('%(v,n),t)
    t=re.sub(r'\b(float|int|uint)\(',r'\1_(',t)
    tex='Tex src,aux,table,source,auxiliary; RW dst,result; Smp srcSampler,auxSampler,tableSampler,sourceSampler,auxiliarySampler;'
    t=t.replace('TEXTURES',tex)
    t=t.replace('uint kind;','alignas(16) uint kind;',1) if 'uint kind;' in t else t.replace('uint width,height,gridW','alignas(16) uint width;uint height,gridW',1)
    first='kind' if 'uint kind;' in t else 'width'
    out='struct %s : KBase {\n%s\nstatic size_t kParamsAt(){return offsetof(%s,%s);}\nstatic const std::map<std::string,Entry_<%s>>& entries(){ static const std::map<std::string,Entry_<%s>> m={\n'%(name,t,name,first,name,name)
    sig={}
    for dims,fn in entries:
        a=re.search(r'void %s\(([^)]*)\)'%fn,t).group(1)
        order=[x.strip().split() for x in a.split(',')]
        src=re.search(r'void %s\(([^)]*(?:\([^)]*\))?[^)]*)\)'%fn,p.stdout).group(1)
        sems=re.findall(r'(SV_\w+)',src)
        args=','.join({'SV_DispatchThreadID':'c.id','SV_GroupThreadID':'c.tid','SV_GroupID':'c.gid','SV_GroupIndex':'c.lane'}[s] for s in sems)
        body=p.stdout[p.stdout.index('void %s('%fn):]
        nxt=body.find('[numthreads'); body=body[:nxt if nxt>0 else None]
        d=[x.strip() for x in dims.split(',')]
        out+='{"%s",{%s,%s,%d,[](%s& k,const Ctx& c){k.%s(%s);}}},\n'%(fn,d[0],d[1],1 if 'GroupMemoryBarrierWithGroupSync' in body else 0,name,fn,args)
    out+='}; return m;}\n};\n'
    return out

def deep(header, name):
    """One shader of gpu_effects_deep.hpp, its R"deep(...)deep" pieces joined."""
    at = header.index(name)
    end = header.index(')deep";', at)
    return "".join(re.findall(r'R"deep\((.*?)\)deep"', header[at:end + 7], re.S))


def kernels():
    header = (ENGINE / "gpu_effects_deep.hpp").read_text(encoding="utf-8")
    old = lambda f: (ENGINE / f).read_text(encoding="utf-8")
    out = ""
    for name, was, now in (("Core", "gpu_effects.hlsl", "kCoreHlsl"), ("Rsmps", "rsmps_experimental.hlsl", "kRsmpsHlsl"),
                           ("Tape", "tape_physical_gpu.hlsl", "kTapePhysicalHlsl")):
        out += conv(old(was), "Sdr" + name, 1) + conv(deep(header, now), "Deep" + name, 0)
    for name, text in (("SdrPick", old("pickup_gpu.hlsl")), ("DeepPick", deep(header, "kPickupHlsl"))):
        out += conv(text, name + "Up", 0) + conv("#define PICKUP_COMPOSITE\n" + text, name + "Comp", 0)
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--build", default=str(ROOT / "build"))
    ap.add_argument("effects", nargs="*")
    args = ap.parse_args()
    build = Path(args.build).resolve()
    work = build / "hdr-effects-cpu"
    work.mkdir(exist_ok=True)
    (work / "kernels.inc").write_text(kernels(), encoding="utf-8")
    lines = subprocess.run(["ninja", "-t", "commands", "deckboy-native"], cwd=build, capture_output=True, text=True,
                           check=True).stdout.splitlines()
    flags = re.findall(r" -(?:D|I|isystem )\S+", next(l for l in lines if "gpu_effects.cpp.o -c" in l))
    here = ROOT / "tools/hdr_effects_cpu"
    subprocess.run("clang++ -std=c++20 -O2 -w %s -I%s -I%s -c %s -o %s" %
                   (" ".join(flags), work, here, here / "main.cpp", work / "main.o"), shell=True, cwd=build, check=True)
    objects = [str(o) for o in (build / "CMakeFiles/deckboy-native.dir/native").rglob("*.o")
               if o.name not in ("main.cpp.o", "gpu_effects.cpp.o")]
    libraries = lines[-1].split(" -o Deckboy ", 1)[1].split(" && ")[0]
    subprocess.run("g++ %s %s -o %s %s" % (work / "main.o", " ".join(objects), work / "check", libraries),
                   shell=True, cwd=build, check=True)
    return subprocess.run([str(work / "check")] + args.effects).returncode


if __name__ == "__main__":
    sys.exit(main())
