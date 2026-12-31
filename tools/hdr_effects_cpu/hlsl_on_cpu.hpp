// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// Just enough of HLSL, in clang's vector types, to run Deckboy's compute shaders
// on the processor (tools/check_hdr_effects_cpu.py). A thread group with a
// barrier runs as fibers, one a lane. Linux, a test only.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include <ucontext.h>
#include <thread>
#include <atomic>
namespace hl {
typedef unsigned int uint;
#define V(T) typedef T T##2 __attribute__((ext_vector_type(2))); typedef T T##3 __attribute__((ext_vector_type(3))); typedef T T##4 __attribute__((ext_vector_type(4)));
V(float) V(int) V(uint)
template<class X> constexpr bool isV=!std::is_arithmetic_v<X>;
template<class T,int N> struct Vec; 
#define S(T) template<> struct Vec<T,1>{using t=T;}; template<> struct Vec<T,2>{using t=T##2;}; template<> struct Vec<T,3>{using t=T##3;}; template<> struct Vec<T,4>{using t=T##4;};
S(float) S(int) S(uint)
template<class X> constexpr int N_(){ if constexpr(std::is_arithmetic_v<X>) return 1; else return sizeof(X)/4==3?3:__builtin_vectorelements(X); }
template<class X> using El=std::remove_cvref_t<decltype([]{ if constexpr(std::is_arithmetic_v<X>) return X{}; else return std::remove_cvref_t<decltype(X{}[0])>{}; }())>;
template<class X> auto at(const X& x,int i){ if constexpr(std::is_arithmetic_v<X>) return x; else return x[i]; }
template<class T,int N,class...A> typename Vec<T,N>::t mk(const A&...a){
  typename Vec<T,N>::t r{}; int k=0;
  if constexpr(sizeof...(A)==1){ (([&]{ if constexpr(std::is_arithmetic_v<A>) for(int i=0;i<N;++i) r[i]=(T)a; else for(int i=0;i<N;++i) r[i]=(T)a[i]; }()),...); }
  else (([&]{ for(int i=0;i<N_<std::remove_cvref_t<A>>()&&k<N;++i) r[k++]=(T)at(a,i); }()),...);
  return r; }
#define MK(T) template<class...A> T##2 mk_##T##2(const A&...a){return mk<T,2>(a...);} template<class...A> T##3 mk_##T##3(const A&...a){return mk<T,3>(a...);} template<class...A> T##4 mk_##T##4(const A&...a){return mk<T,4>(a...);}
MK(float) MK(int) MK(uint)
template<class A> float float_(A a){return (float)a;}
template<class A> int int_(A a){return (int)a;}
inline uint uint_(float a){return a<=0?0u:a>=4294967040.f?4294967295u:(uint)a;} inline uint uint_(int a){return (uint)a;} inline uint uint_(uint a){return a;} inline uint uint_(bool a){return a;}
template<class F,class A> auto m1(const A& a,F f){ if constexpr(std::is_arithmetic_v<A>) return f((float)a); else { typename Vec<float,N_<A>()>::t r{}; for(int i=0;i<N_<A>();++i) r[i]=f((float)a[i]); return r; } }
#define F1(n,e) template<class A> auto n(const A& a){ return m1(a,[](float x)->float{return e;}); }
F1(floor,std::floor(x)) F1(round,std::nearbyint(x)) F1(trunc,std::trunc(x)) F1(frac,x-std::floor(x)) F1(sqrt,std::sqrt(x)) F1(exp,std::exp(x)) F1(sin,std::sin(x)) F1(cos,std::cos(x)) F1(acos,std::acos(x)) F1(tanh,std::tanh(x)) F1(saturate,x!=x?0.f:x<0?0.f:x>1?1.f:x)
template<class A> auto abs(const A& a){ using E=El<A>; if constexpr(std::is_same_v<E,int>){ if constexpr(std::is_arithmetic_v<A>) return a<0?-a:a; else {A r=a; for(int i=0;i<N_<A>();++i) r[i]=a[i]<0?-a[i]:a[i]; return r;} } else return m1(a,[](float x){return std::fabs(x);}); }
template<class A> auto sign(const A& a){ return m1(a,[](float x){return x>0?1.f:x<0?-1.f:0.f;}); }
template<class A,class B> using Cm=std::conditional_t<std::is_same_v<El<A>,float>||std::is_same_v<El<B>,float>,float,std::conditional_t<std::is_same_v<El<A>,uint>||std::is_same_v<El<B>,uint>,uint,int>>;
template<class F,class A,class B> auto m2(const A& a,const B& b,F f){ using T=Cm<A,B>; constexpr int n=N_<A>()>N_<B>()?N_<A>():N_<B>(); if constexpr(n==1) return (T)f((T)a,(T)b); else { typename Vec<T,n>::t r{}; for(int i=0;i<n;++i) r[i]=f((T)at(a,i),(T)at(b,i)); return r; } }
template<class A,class B> auto min(const A& a,const B& b){return m2(a,b,[](auto x,auto y){return y<x?y:x;});}
template<class A,class B> auto max(const A& a,const B& b){return m2(a,b,[](auto x,auto y){return y>x?y:x;});}
template<class A,class B,class C> auto clamp(const A& a,const B& b,const C& c){return min(max(a,b),c);}
template<class A,class B> auto pow(const A& a,const B& b){return m2(m1(a,[](float x){return x;}),b,[](float x,float y){return std::pow(x,y);});}
inline float atan2(float a,float b){return std::atan2(a,b);} inline float fmod(float a,float b){return std::fmod(a,b);}
template<class A,class B,class C> auto lerp(const A& a,const B& b,const C& c){ return a+(b-a)*c; }
template<class A,class B> float dot(const A& a,const B& b){ float s=0; for(int i=0;i<N_<A>();++i) s+=a[i]*b[i]; return s; }
template<class A> float length(const A& a){return std::sqrt(dot(a,a));}
template<class A,class B> float distance(const A& a,const B& b){return length(a-b);}
template<class A> A normalize(const A& a){return a/length(a);}
inline float smoothstep(float a,float b,float x){float t=saturate((x-a)/(b-a));return t*t*(3-2*t);}
template<class A,class B> auto step(const A& a,const B& b){return m2(a,b,[](float x,float y){return y>=x?1.f:0.f;});}
template<class A> bool all(const A& a){for(int i=0;i<N_<A>();++i) if(!a[i])return false;return true;} template<class A> bool any(const A& a){for(int i=0;i<N_<A>();++i) if(a[i])return true;return false;}
inline void InterlockedOr(uint& a,uint b){a|=b;} inline void InterlockedAdd(uint& a,uint b){a+=b;}
struct Buf { int w=0,h=0; bool bytes=false; std::vector<float4> px; void make(int W,int H,bool b){ if(w!=W||h!=H||bytes!=b){w=W;h=H;bytes=b;px.assign((size_t)W*H,float4{});} } };
struct Smp{};
struct Tex { const Buf* b=nullptr;
  float4 get(int x,int y) const { if(!b||x<0||y<0||x>=b->w||y>=b->h) return float4{}; return b->px[(size_t)y*b->w+x]; }
  float4 Load(int3 p) const {return get(p.x,p.y);} float4 Load(uint3 p) const {return get(p.x,p.y);}
  float4 SampleLevel(Smp s,float2 uv,float) const { (void)s; if(!linear){int x=(int)std::floor(uv.x*b->w),y=(int)std::floor(uv.y*b->h); x=clamp(x,0,b->w-1);y=clamp(y,0,b->h-1);return get(x,y);}
    float fx=clamp(uv.x*b->w-.5f,0.f,b->w-1.f),fy=clamp(uv.y*b->h-.5f,0.f,b->h-1.f); int x=fx,y=fy; int x1=min(x+1,b->w-1),y1=min(y+1,b->h-1); return lerp(lerp(get(x,y),get(x1,y),fx-x),lerp(get(x,y1),get(x1,y1),fx-x),fy-y);}
  void GetDimensions(uint& w,uint& h) const {w=b->w;h=b->h;} bool linear=false; };
struct Ref { float4* p; bool bytes; void operator=(float4 v){ static float4 none; if(!p) p=&none; if(bytes) for(int i=0;i<4;++i) v[i]=std::nearbyint((v[i]!=v[i]?0:v[i]<0?0:v[i]>1?1:v[i])*255.f)/255.f; *p=v; } };
struct RW { Buf* b=nullptr; Ref operator[](uint2 q){ return {q.x<(uint)b->w&&q.y<(uint)b->h?&b->px[(size_t)q.y*b->w+q.x]:nullptr,b->bytes}; } Ref operator[](int2 q){return (*this)[mk_uint2(q)];} };
struct Ctx{uint3 id,tid,gid;uint lane;};
struct Fib { ucontext_t main,co[64]; bool done[64]; int cur=-1; };
struct KBase { Fib* fib=nullptr; void GroupMemoryBarrierWithGroupSync(){ if(fib) swapcontext(&fib->co[fib->cur],&fib->main); } };
template<class K> struct Entry_ { int tx,ty; int barrier; void(*fn)(K&,const Ctx&); };
template<class K> struct Job { K* k; Ctx c[64]; const Entry_<K>* e; Fib f; };
template<class K> void tramp(unsigned a,unsigned b,int i){ auto* j=reinterpret_cast<Job<K>*>(((uintptr_t)a<<32)|b); j->e->fn(*j->k,j->c[i]); j->f.done[i]=true; swapcontext(&j->f.co[i],&j->f.main); }
template<class K> void dispatch(const std::string& name,const void* params,size_t bytes,const Buf* src,const Buf* aux,const Buf* table,Buf* dst,int gx,int gy,bool linear=false){
  const auto& es=K::entries(); auto it=es.find(name); if(it==es.end()){fprintf(stderr,"no kernel %s\n",name.c_str());abort();}
  const auto& e=it->second; std::atomic<int> next{0};
  auto work=[&]{ std::vector<char> stacks; if(e.barrier) stacks.resize(64*65536); static thread_local std::vector<char> room; 
    auto k=std::make_unique<K>(); 
    char* first=reinterpret_cast<char*>(k.get())+K::kParamsAt(); 
    memcpy(first,params,bytes);
    k->src.b=src;k->aux.b=aux;k->table.b=table;k->dst.b=dst;k->source.b=src;k->auxiliary.b=aux;k->result.b=dst; for(Tex* t:{&k->src,&k->aux,&k->source,&k->auxiliary}) t->linear=linear;
    for(int y;(y=next++)<gy;) for(int x=0;x<gx;++x){
      const int n=e.tx*e.ty; auto ctx=[&](int i){Ctx c; c.gid=uint3{(uint)x,(uint)y,0}; c.tid=uint3{(uint)(i%e.tx),(uint)(i/e.tx),0}; c.id=uint3{x*(uint)e.tx+c.tid.x,y*(uint)e.ty+c.tid.y,0}; c.lane=i; return c;};
      if(!e.barrier){ k->fib=nullptr; for(int i=0;i<n;++i) e.fn(*k,ctx(i)); continue; }
      static thread_local Job<K>* j=nullptr; if(!j) j=new Job<K>; j->k=k.get(); j->e=&e; k->fib=&j->f;
      for(int i=0;i<n;++i){ j->c[i]=ctx(i); j->f.done[i]=false; getcontext(&j->f.co[i]); j->f.co[i].uc_stack.ss_sp=stacks.data()+i*65536; j->f.co[i].uc_stack.ss_size=65536; j->f.co[i].uc_link=&j->f.main; auto p=reinterpret_cast<uintptr_t>(j); makecontext(&j->f.co[i],(void(*)())(void(*)(unsigned,unsigned,int))&tramp<K>,3,(unsigned)(p>>32),(unsigned)p,i);} 
      for(bool any=true;any;){ any=false; for(int i=0;i<n;++i) if(!j->f.done[i]){ j->f.cur=i; swapcontext(&j->f.main,&j->f.co[i]); if(!j->f.done[i]) any=true; } }
    } };
  std::vector<std::thread> ts; for(int i=0;i<3;++i) ts.emplace_back(work); for(auto& t:ts) t.join(); }
}
