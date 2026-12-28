// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// Generated. Do not edit.
#include "vat_data.inc"
#include "core/private_extras.hpp"
#include "core/i18n.hpp"
#include "extras/vat/vat.hpp"
#include <algorithm>
#include <array>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>
#include <utility>
#include <ctime>
#include <cmath>
#include <limits>
namespace zcaa {
#include <ctime>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#pragma comment(lib, "winmm.lib")
#undef near
#undef far
#endif
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>
#include <utility>
static constexpr int NUM_VOICES = 3;
static inline float clamp11f(float v){ return v<-1.f?-1.f:(v>1.f?1.f:v); }
#ifndef ZCAA_W
#define ZCAA_W 200
#endif
#ifndef ZCAA_H
#define ZCAA_H 112
#endif
static constexpr int W = ZCAA_W;
static constexpr int H = ZCAA_H;
static constexpr int CW = 96;
static constexpr int CH = 54;
static constexpr int DEFAULT_TPS = 6;
static constexpr int ZCDG_TICKS = 900;
static constexpr int DAY_TICKS = 900;
static constexpr int WIND_CHANGE_TICKS = 220;
static constexpr int MAX_WIND = 5;
enum ZcdfState { CLEAR=0, ZCDP=1, ZCDH=2, ZCDN=3 };
static constexpr float VIVID_SAT = 1.32f;
static constexpr float VIVID_VAL = 1.10f;
static constexpr int BUG_CAP_BASE = (W * H) / 75;
static constexpr int ZCBM_CAP_BASE = (W * H) / 260;
static constexpr int ZCBX_CAP = (W * H) / 1600;
static constexpr int ZCBZ_CAP= (W * H) / 1100;
static constexpr int ZCBQ_CAP = (W * H) / 1400;
static constexpr int ZCBT_CAP = (W * H) / 1500;
static constexpr int CRAWLER_CAP = (W * H) / 1700;
static constexpr int ORB_CAP = (W * H) / 2600;
static constexpr int ZCBO_CAP = (W * H) / 1600;
static constexpr int CRANE_CAP = (W * H) / 3800;
static constexpr int RABBIT_CAP_BASE = (W * H) / 420;
static constexpr int ZCBU_CAP_BASE = (W * H) / 1200;
static constexpr int ZCCA_CAP_BASE = (W * H) / 320;
static constexpr int DEER_CAP_BASE = (W * H) / 2400;
static constexpr int ZCBR_CAP_BASE = (W * H) / 2200;
static constexpr int ZCCD_CAP_BASE = (W * H) / 3200;
using Grid = std::vector<std::string>;
using Water = std::vector<std::vector<uint8_t>>;
static inline bool inBounds(int x, int y) { return x >= 0 && x < W && y >= 0 && y < H; }
struct Rng {
uint64_t state;
Rng(uint32_t seed=0xC0FFEEu) {
state = (uint64_t)seed * 0x9E3779B97F4A7C15ull + 0xD1B54A32D192ED03ull;
if (state == 0) state = 0xC0FFEEull;
u32(); u32();
}
uint32_t u32() {
state ^= state >> 12;
state ^= state << 25;
state ^= state >> 27;
return (uint32_t)((state * 0x2545F4914F6CDD1Dull) >> 32);
}
int irange(int a,int b){
if (b < a) std::swap(a, b);
uint32_t span = (uint32_t)(b - a) + 1u;
return a + (int)(((uint64_t)u32() * (uint64_t)span) >> 32);
}
float u01(){ return (float)(u32() >> 8) * (1.0f / 16777216.0f); }
bool oneIn(int n){ return n <= 1 ? true : irange(1, n) == 1; }
int i(int lo, int hi) { return irange(lo, hi); }
};
enum Mood : uint8_t { MOOD_CALM=0, MOOD_CURIOUS, MOOD_ZCBE, MOOD_ZCBI, MOOD_FEARFUL, MOOD_ENRAGED, MOOD_EUPHORIC };
enum Intent : uint8_t { INTENT_WANDER=0, INTENT_ZCBF, INTENT_DRINK, INTENT_FLEE, INTENT_ZCBC, INTENT_REST };
struct Agent {
int id=0;
int x=0, y=0;
char zcef='?';
uint8_t zcad=0;
float zcbd=0.0f;
float zcbh=0.0f;
float fatigue=0.0f;
float stress=0.0f;
float health=1.0f;
Mood mood = MOOD_CALM;
Intent intent = INTENT_WANDER;
uint8_t flags=0;
};
static constexpr uint8_t AGF_PANIC = 1u<<0;
static constexpr uint8_t AGF_LEGEND_A= 1u<<1;
static constexpr uint8_t AGF_LEGEND_B= 1u<<2;
static inline bool isLegendary(const Agent& a){ return (a.flags & (AGF_LEGEND_A|AGF_LEGEND_B))!=0; }
static inline bool isZccz(char g){ return g=='>'||g=='<'||g=='W'||g=='S'||g=='D'; }
static inline bool isZcax(char g){ return g=='r'||g=='D'||g=='K'; }
static inline bool isZcay(char g){ return g=='n'||g=='H'||g=='S'||g=='K'; }
static inline bool isZcbm(char g){ return g=='v'||g=='O'||g=='C'; }
static inline bool isZcbgZcaf(char t){
switch(t){
case ',': case '"': case ';': case 'f': case 'F': case 'p': case 'y': case 'Y': return true;
default: return false;
}
}
static inline char zcal(char t){
switch(t){
case '"': return ',';
case ';': return ',';
case 'f': return ',';
case ',': return '.';
default: return t;
}
}
static inline uint32_t hash3(uint32_t x, uint32_t y, uint32_t salt) {
uint32_t h = x * 0x9E3779B1u ^ y * 0x85EBCA6Bu ^ salt * 0xC2B2AE35u;
h ^= (h >> 16); h *= 0x7FEB352Du; h ^= (h >> 15); h *= 0x846CA68Bu; h ^= (h >> 16);
return h;
}
static inline uint8_t clampU8(int v){ return (uint8_t)std::clamp(v, 0, 255); }
static inline int clampi(int v,int lo,int hi){ return v<lo?lo:(v>hi?hi:v); }
inline int countNeighborsChar(const Grid& g, int x, int y, char c) {
int n = 0;
for (int dy=-1; dy<=1; ++dy) for (int dx=-1; dx<=1; ++dx) {
if (dx==0 && dy==0) continue;
int nx=x+dx, ny=y+dy;
if (inBounds(nx,ny) && g[ny][nx]==c) n++;
}
return n;
}
enum Zcdg { SPRING=0, ZCDS=1, ZCDT=2, ZCDU=3 };
inline constexpr int ZCCL_COUNT = 9;
enum Zccl { ZCCN=0, ZCDA=1, ZCCP=2, ALIEN=3, ZCDE=4, ZCCO=5,
CITY=6, ZCCW=7, SKY=8 };
inline constexpr char CITY_ROAD = 'R';
inline constexpr char CITY_WALK = '_';
inline constexpr char CITY_LOW = 'h';
inline constexpr char CITY_MID = 'N';
inline constexpr char CITY_TOWER = 'k';
inline constexpr char CITY_GLASS = 'G';
inline constexpr char CITY_NEON = 'Z';
inline constexpr char CITY_BRIDGE = 'j';
inline constexpr char CITY_QUAY = 'q';
inline constexpr char CITY_LOT = 'z';
inline constexpr int CITY_GROUND = 170;
inline constexpr int CITY_WALK_H = 174;
inline constexpr int CITY_QUAY_H = 176;
inline constexpr int CITY_PARK_H = 172;
inline constexpr int CITY_DECK_H = 190;
inline constexpr int CITY_BASE_H = 180;
inline constexpr int CITY_STOREY = 2;
inline bool isCityBuilding(char c) {
return c == CITY_LOW || c == CITY_MID || c == CITY_TOWER || c == CITY_GLASS;
}
inline bool isCityPaved(char c) {
return c == CITY_ROAD || c == CITY_WALK || c == CITY_BRIDGE || c == CITY_QUAY;
}
inline bool isCityZcef(char c) {
return isCityBuilding(c) || isCityPaved(c) || c == CITY_NEON || c == CITY_LOT;
}
enum Zcad : uint8_t {
ZCAE_ZCCK=0,
ZCAE_ZCCG=1,
ZCAE_ZCCJ=2,
ZCAE_ENGINEER=3,
ZCAE_ZCCF=4,
ZCAE_ZCCH=5,
ZCAE_MYSTIC=6,
ZCAE_ZCCI=7,
ZCAE_COUNT=8
};
struct ZcclWeights {
float zcdbDensity = 0.0f;
float stoneChance = 0.0f;
float zcanChance = 0.0f;
float zcamChance = 0.0f;
float zcahChance = 0.0f;
float bigZcahChance = 0.0f;
float zcaqChance = 0.0f;
float zcavChance = 0.0f;
float growRate = 0.0f;
float zcaiRate = 0.0f;
float fireRate = 0.0f;
float alienRate = 0.0f;
};
struct Wind {
int dx = 0;
int dy = 0;
int strength = 0;
};
struct Zcdf {
ZcdfState state = CLEAR;
float zcdhStrength = 0.0f;
int timer = 0;
bool lastTickWasZcdi = false;
};
struct Clouds {
std::vector<uint8_t> field;
std::vector<uint8_t> display;
float displayOffX=0.f, displayOffY=0.f;
float displayVx=0.f, displayVy=0.f;
float offX = 0.0f;
float offY = 0.0f;
Clouds() : field(CW * CH, 0) {}
};
struct VisualMotion {
bool initialized=false;
double last=0.0, seconds=0.0, cloudDistance=0.0, streakDistance=0.0;
double leafX=0.0, leafY=0.0;
float heading=0.f, strength=0.f, length=.55f, zcdh=0.f;
float headingCos=1.f,headingSin=0.f,waveTime=0.f,waveCos=1.f,waveSin=0.f,crossCos=1.f,crossSin=0.f;
uint64_t revision=0;
};
struct Zcac {
uint32_t zcacSeed = 0xC0FFEEu;
bool zccv = false;
int ventX = -1, ventY = -1;
int eruptEnd = 0;
Grid terrain;
Grid entities;
Water water;
std::vector<std::vector<uint8_t>> height;
Grid overlay;
Wind wind;
mutable VisualMotion visualMotion;
int64_t zcefDriftX=0,zcefDriftY=0;
Zcdf zcdf;
Clouds clouds;
float cloudOpacity = 1.0f;
float cloudClimateMean = 95.f, cloudFromMean = 95.f;
float cloudFromOpacity = 1.f, cloudBias = 0.f, cloudFromBias = 0.f;
Zccl zccl = ZCCN;
Zccl targetZccl = ZCCN;
float zcclFade = 0.0f;
int zcclFadeDir = 0;
bool zcclMorphActive = false;
float zcclMorphT = 0.0f;
ZcclWeights bwFrom{};
ZcclWeights bwTo{};
ZcclWeights bw{};
std::vector<std::vector<uint8_t>> zced;
std::vector<std::pair<int,int>> springs;
std::vector<Agent> agents;
};
inline void updateVisualBasis(VisualMotion& m){
m.headingCos=std::cos(m.heading);m.headingSin=std::sin(m.heading);
m.waveTime=float(std::fmod(m.seconds,6283.185307179586));
float angle=m.heading+.5f*std::sin(m.waveTime*.009f);
m.waveCos=std::cos(angle);m.waveSin=std::sin(angle);
m.crossCos=std::cos(angle+.42f);m.crossSin=std::sin(angle+.42f);
}
inline const VisualMotion& visualMotionAt(const Zcac& w,double time) {
auto& m=w.visualMotion;
constexpr double tau=6.2831853071795864769;
if(!std::isfinite(time))return m;
if(m.initialized && m.last==time)return m;
const bool calm=w.wind.dx==0&&w.wind.dy==0;
float targetHeading=calm?m.heading:std::atan2(float(w.wind.dy),float(w.wind.dx));
float targetLength=calm?.55f:std::sqrt(float(w.wind.dx*w.wind.dx+w.wind.dy*w.wind.dy));
float targetStrength=float(std::clamp(w.wind.strength,0,MAX_WIND));
float targetZcdh=std::clamp(w.zcdf.zcdhStrength,0.f,1.f);
if(!m.initialized){
m.initialized=true;m.last=time;m.seconds=std::max(0.0,time);
m.heading=targetHeading;m.length=targetLength;m.strength=targetStrength;m.zcdh=targetZcdh;
updateVisualBasis(m);++m.revision;return m;
}
const double dt=std::clamp(time-m.last,0.0,.25);
m.last=time;
if(dt==0.0)return m;
float fdt=float(dt), blend=1.f-std::exp(-fdt/2.f);
float turn=float(std::remainder(double(targetHeading-m.heading),tau));
m.heading=float(std::remainder(double(m.heading+std::clamp(turn,-.11f*fdt,.11f*fdt)),tau));
m.strength+=(targetStrength-m.strength)*blend;
m.length+=(targetLength-m.length)*blend;
m.zcdh+=(targetZcdh-m.zcdh)*blend;
m.seconds+=dt;
updateVisualBasis(m);
m.cloudDistance+=dt*2.4*(.85+.35*m.strength)*m.length/(1.+.45*m.strength);
m.streakDistance+=dt*5.5*(.6+.5*m.strength);
float drift=.9f+.45f*m.strength;
m.leafX+=dt*m.headingCos*m.length*drift;
m.leafY+=dt*(m.headingSin*m.length+.55)*drift;
++m.revision;
return m;
}
inline uint8_t sampleCloudCell(const Clouds& clouds,int x,int y){
const bool presented=!clouds.display.empty();
const auto& field=presented?clouds.display:clouds.field;
float fx=float(x)/float(W)*CW+(presented?clouds.displayOffX:clouds.offX);
float fy=float(y)/float(H)*CH+(presented?clouds.displayOffY:clouds.offY);
float bx=std::floor(fx),by=std::floor(fy);
int x0=int(bx)%CW,y0=int(by)%CH;
if(x0<0)x0+=CW;
if(y0<0)y0+=CH;
int x1=(x0+1)%CW,y1=(y0+1)%CH;
float tx=fx-bx,ty=fy-by;
int a=field[y0*CW+x0],b=field[y0*CW+x1];
int c=field[y1*CW+x0],d=field[y1*CW+x1];
return uint8_t(std::clamp((a+(b-a)*tx)*(1.f-ty)+(c+(d-c)*tx)*ty,0.f,255.f)+.5f);
}
inline bool hasOpenZccx(const Zcac& w) { return w.zccv || w.zccl == ZCCW; }
inline constexpr char FOAM_ZCEF = '=';
inline constexpr char LILYPAD_ZCEF = 'l';
inline constexpr char ZCAP_ZCEF = 'u';
struct Ripple {
int cx=0, cy=0;
float t=0.f;
float amp=3.f;
float speed=18.f;
float width=2.5f;
float chaos=1.f;
};
struct AleaWeights {
float zcdhChance=1.f;
float spawnChance=1.f;
float zcdxRate=1.f;
float drift=1.f;
float chaos=1.f;
float noteLen=1.f;
float holdChance=0.06f;
};
struct StepEvent {
int x=0, y=0;
int dx=0, dy=0;
char zcef='?';
float strength=1.f;
};
static constexpr int MOD_N = 70;
inline const char* g_modName[MOD_N] = {
S(0), S(1), S(2), S(3), S(4),
S(5), S(6), S(7), S(8), S(9),
S(10), S(11), S(12), S(13), S(14),
S(15), S(16), S(17), S(18), S(19),
S(20), S(21), S(22), S(23), S(24),
S(25), S(26), S(27), S(28), S(29),
S(30), S(31), S(32), S(33), S(34),
S(35), S(36), S(37), S(38), S(39),
S(40), S(41), S(42), S(43), S(44),
S(45), S(46), S(47), S(48), S(49),
S(50), S(51), S(52), S(53),
S(54), S(55), S(56), S(57),
S(58), S(59), S(60), S(61), S(62),
S(63), S(64), S(65), S(66), S(67),
S(68), S(69)
};
enum ModDest : int {
DEST_NONE=0,
DEST_CC11_EXPR=1,
DEST_CC74_BRIGHT=2,
DEST_PAN=3,
DEST_PORTA_V0=4,
DEST_PORTA_V1=5,
DEST_PORTA_V2=6,
DEST_MIDI_CC=7,
DEST_COUNT=8
};
static inline const char* modDestName(int d){
switch(d){
case DEST_CC11_EXPR: return S(70);
case DEST_CC74_BRIGHT: return S(71);
case DEST_PAN: return S(72);
case DEST_PORTA_V0: return S(73);
case DEST_PORTA_V1: return S(74);
case DEST_PORTA_V2: return S(75);
case DEST_MIDI_CC: return S(76);
default: return S(77);
}
}
struct ModMap {
int src=0;
int dest=DEST_NONE;
float amt=0.0f;
float smooth=0.20f;
float state=0.0f;
bool enabled=false;
int cc=1;
};
static constexpr int MOD_SLOTS=12;
struct ZcabCoreState {
std::vector<StepEvent> stepEvents;
int zoom=1,inspectIdx=-1;
bool followInspect=false;
int camX=0,camY=0;
std::vector<Ripple> ripples;
AleaWeights alea;
float modVal[MOD_N]={0};
ModMap modMap[MOD_SLOTS];
int modScroll=0,mmSel=0,mmField=0;
float cc11Expr=1.f,cc74Bright=.5f,pan01=.5f;
float porta01[NUM_VOICES]={0.f,0.f,0.f};
float modCC01[MOD_SLOTS]={-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1};
int modCCLastSent[MOD_SLOTS]={-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1};
int zcdwMode=1,zcdgMode=0,zcdfMode=0;
float prevWater=0,prevZcaf=0,prevStress=0,prevZcbd=0,prevZcbh=0,
prevFat=0,prevHealth=0,prevPanic=0;
float prevMod[MOD_N]={0};
};
inline ZcabCoreState zcabDefaultCore;
inline thread_local ZcabCoreState* zcabBoundCore=&zcabDefaultCore;
inline ZcabCoreState& zcabCore(){return *zcabBoundCore;}
class ZcabCoreScope {
public:
explicit ZcabCoreScope(ZcabCoreState& state) noexcept
: before_(zcabBoundCore){zcabBoundCore=&state;}
~ZcabCoreScope(){zcabBoundCore=before_;}
ZcabCoreScope(const ZcabCoreScope&)=delete;
ZcabCoreScope& operator=(const ZcabCoreScope&)=delete;
private: ZcabCoreState* before_;
};
#define g_stepEvents (zcabCore().stepEvents)
#define g_zoom (zcabCore().zoom)
#define g_inspectIdx (zcabCore().inspectIdx)
#define g_followInspect (zcabCore().followInspect)
#define g_camX (zcabCore().camX)
#define g_camY (zcabCore().camY)
#define g_ripples (zcabCore().ripples)
#define g_alea (zcabCore().alea)
#define g_modVal (zcabCore().modVal)
#define g_modMap (zcabCore().modMap)
#define g_g_modScroll (zcabCore().modScroll)
#define g_g_mmSel (zcabCore().mmSel)
#define g_g_mmField (zcabCore().mmField)
#define g_cc11Expr (zcabCore().cc11Expr)
#define g_cc74Bright (zcabCore().cc74Bright)
#define g_pan01 (zcabCore().pan01)
#define g_porta01 (zcabCore().porta01)
#define g_modCC01 (zcabCore().modCC01)
#define g_zcdwMode (zcabCore().zcdwMode)
#define g_zcdgMode (zcabCore().zcdgMode)
#define g_zcdfMode (zcabCore().zcdfMode)
inline bool modMapControls(int dest) {
for(int i=0;i<MOD_SLOTS;++i)
if(g_modMap[i].enabled&&g_modMap[i].dest==dest)return true;
return false;
}
void applyModMatrix();
void updateModPool(Zcac& w, int tick, int viewW, int viewH);
struct ZcdgPosition { Zcdg zcdg=SPRING;float phase=0.f; };
ZcdgPosition calendarZcdgPosition(const std::tm& local,int mode);
ZcdgPosition zcdgPositionAt(int tick);
inline Zcdg previousZcdg(Zcdg s){return Zcdg((int(s)+3)%4);}
inline uint32_t stableCellVisualHash(const Zcac& w,int x,int y){
return hash3(uint32_t(x),uint32_t(y),w.zcacSeed);
}
inline float zcajSway01(const VisualMotion& m,int x,int y){
double p=.17*(double(x)-m.leafX)+.11*(double(y)-m.leafY)+double(m.waveTime)*.35;
return (.5f+.5f*float(std::sin(p)))*(m.strength/MAX_WIND);
}
inline float zcdgEntryBlend(float phase){
float t=std::clamp(phase/.18f,0.f,1.f);
return t*t*(3.f-2.f*t);
}
inline float zcdgLightFactor(Zcdg zcdg,float phase){
float year=(float(zcdg)+std::clamp(phase,0.f,1.f)-1.5f)*1.57079632679f;
return .90f+.10f*std::cos(year);
}
Zcdg zcdgAt(int tick);
float zcdgLerp(int tick);
bool nightish(int tick);
inline int wrapTick(int t) {
return (t >= 1000000000) ? t - 999993600 : t;
}
struct Zcdv {
float level = 1.0f;
float warm = 0.0f;
};
Zcdv zcdvForHour(float hour);
Zcdv zcdvNow(int tick);
float displayBrightness();
int displayBgMode();
float zcaaSeconds();
inline constexpr float ALIEN_APPARITION_EPOCH = 900.f;
inline constexpr float ALIEN_APPARITION_DWELL = 30.f;
inline constexpr uint32_t ALIEN_APPARITION_ODDS = 11u;
float alienApparition01(const Zcac& w, float seconds);
struct SkyFlyer {
float period;
float dwell;
uint32_t s1, s2;
uint32_t modv;
uint32_t modr;
};
inline constexpr SkyFlyer SKY_ZCBY = {400.f, 62.f, 0xD2A6047u, 0x11FEu, 13u, 0u};
inline constexpr SkyFlyer SKY_ZCCC = {260.f, 46.f, 0x5EC2E7u, 0x0417u, 3u, 0u};
inline constexpr SkyFlyer SKY_UFO = {330.f, 52.f, 0x0F0B12u, 0x5A0CEu, 4u, 0u};
inline constexpr SkyFlyer SKY_RIDER = {290.f, 30.f, 0x21DE2u, 0xC10DDu, 3u, 1u};
inline constexpr SkyFlyer SKY_ZCCE = {355.f, 40.f, 0x17C4Bu, 0xB2003u, 3u, 2u};
inline constexpr SkyFlyer SKY_BANNER = {310.f, 54.f, 0xBA22E7u, 0x9F10Du, 3u, 1u};
inline constexpr SkyFlyer SKY_CHOPPER = {430.f, 72.f, 0xC40FFEu, 0x3E1A5u, 4u, 1u};
inline constexpr SkyFlyer SKY_AIRSHIP = {340.f, 96.f, 0xA125B7u, 0x6D30Cu, 3u, 0u};
bool skyFlyerUp(const SkyFlyer& f, float seconds, float* age, uint32_t* h);
float skyTraffic01(float seconds);
float displaySwell();
float displayLift();
float displayHarmony();
float displayContrast();
struct PanelGeom {
int diameter = 0;
int offX = 0;
int offY = 0;
};
PanelGeom displayPanel();
struct LiveZcdf {
bool valid = false;
bool zcdl = false;
int code = 0, cloud = 0, winddir = 0;
float windspeed = 0.f, temp = 0.f;
long ts = 0;
};
const LiveZcdf& liveZcdfNow();
const char* zcdfName(ZcdfState state);
const char* zcdgName(Zcdg zcdg);
const char* zcadName(uint8_t s);
const char* zcclName(Zccl b);
ZcclWeights weightsFor(Zccl b);
ZcclWeights lerpZcclWeights(const ZcclWeights& a, const ZcclWeights& b, float t);
void initClouds(Clouds& c, Rng& r, Zccl b);
void startZcclMorph(Zcac& zcac);
void advanceZcclMorph(Zcac& zcac);
float clamp01(float v);
char waterFlowZcef(const Zcac& w, int x, int y, int tick);
bool isWaterVisualZcef(unsigned char c);
bool isZcaq(char c);
bool isZcau(char c);
int zcadVariant2(const Zcac& w, int x, int y, int n);
void seedZcac(Zcac& w, Rng& r, Zccl zccl);
void step(Zcac& w, Rng& r, std::string& banner, int tick);
#if defined(ZCAB_PICO_FRAME_INPUTS)
struct ZceeFrameInputs {
int tick;
float brightness, contrast, lift, harmony, swell;
int bg;
Zcdv zcdv;
ZcdgPosition zcdg;
bool liveZcdk;
};
inline thread_local const ZceeFrameInputs* zceeFrameInputs=nullptr;
#if defined(ZCAB_PICO_FRAME_INPUTS_PROBE)
struct ZceeInputCounts {
uint64_t brightness=0, contrast=0, lift=0, harmony=0, swell=0, bg=0;
uint64_t zcdv=0, zcdg=0, zcdf=0;
};
inline thread_local ZceeInputCounts zceeInputCounts;
#define ZCAA_INPUT_COUNT(k) (++zceeInputCounts.k)
#else
#define ZCAA_INPUT_COUNT(k) ((void)0)
#endif
inline float zceeRawBrightness(){ZCAA_INPUT_COUNT(brightness);return displayBrightness();}
inline float zceeRawContrast(){ZCAA_INPUT_COUNT(contrast);return displayContrast();}
inline float zceeRawLift(){ZCAA_INPUT_COUNT(lift);return displayLift();}
inline float zceeRawHarmony(){ZCAA_INPUT_COUNT(harmony);return displayHarmony();}
inline float zceeRawSwell(){ZCAA_INPUT_COUNT(swell);return displaySwell();}
inline int zceeRawBg(){ZCAA_INPUT_COUNT(bg);return displayBgMode();}
inline Zcdv zceeRawZcdv(int t){ZCAA_INPUT_COUNT(zcdv);return zcdvNow(t);}
inline ZcdgPosition zceeRawZcdg(int t){ZCAA_INPUT_COUNT(zcdg);return zcdgPositionAt(t);}
inline bool zceeRawLiveZcdk(){
if(g_zcdfMode!=1)return false;
ZCAA_INPUT_COUNT(zcdf);return liveZcdfNow().zcdl;
}
#undef ZCAA_INPUT_COUNT
class ZceeFrameInputScope {
public:
explicit ZceeFrameInputScope(int tick)
: inputs_{tick,zceeRawBrightness(),zceeRawContrast(),
zceeRawLift(),zceeRawHarmony(),zceeRawSwell(),
zceeRawBg(),zceeRawZcdv(tick),zceeRawZcdg(tick),
zceeRawLiveZcdk()}, previous_(zceeFrameInputs) {
zceeFrameInputs=&inputs_;
}
~ZceeFrameInputScope(){zceeFrameInputs=previous_;}
ZceeFrameInputScope(const ZceeFrameInputScope&)=delete;
ZceeFrameInputScope& operator=(const ZceeFrameInputScope&)=delete;
private:
const ZceeFrameInputs inputs_;
const ZceeFrameInputs* previous_;
};
inline float zceeFrameBrightness(){return zceeFrameInputs?zceeFrameInputs->brightness:zceeRawBrightness();}
inline float zceeFrameContrast(){return zceeFrameInputs?zceeFrameInputs->contrast:zceeRawContrast();}
inline float zceeFrameLift(){return zceeFrameInputs?zceeFrameInputs->lift:zceeRawLift();}
inline float zceeFrameHarmony(){return zceeFrameInputs?zceeFrameInputs->harmony:zceeRawHarmony();}
inline float zceeFrameSwell(){return zceeFrameInputs?zceeFrameInputs->swell:zceeRawSwell();}
inline int zceeFrameBg(){return zceeFrameInputs?zceeFrameInputs->bg:zceeRawBg();}
inline Zcdv zceeFrameZcdv(int tick){
return zceeFrameInputs&&zceeFrameInputs->tick==tick?zceeFrameInputs->zcdv:zceeRawZcdv(tick);
}
inline ZcdgPosition zceeFrameZcdg(int tick){
return zceeFrameInputs&&zceeFrameInputs->tick==tick?zceeFrameInputs->zcdg:zceeRawZcdg(tick);
}
inline bool zceeFrameLiveZcdk(){return zceeFrameInputs?zceeFrameInputs->liveZcdk:zceeRawLiveZcdk();}
#else
#define zceeFrameBrightness displayBrightness
#define zceeFrameContrast displayContrast
#define zceeFrameLift displayLift
#define zceeFrameHarmony displayHarmony
#define zceeFrameSwell displaySwell
#define zceeFrameBg displayBgMode
#define zceeFrameZcdv zcdvNow
#define zceeFrameZcdg zcdgPositionAt
#define zceeFrameLiveZcdk() (g_zcdfMode == 1 && liveZcdfNow().zcdl)
#endif
#include <limits>
struct ZceeRGB {
uint8_t r = 0, g = 0, b = 0;
};
struct ZceeCast; struct ZceeSkyCast; struct ZceeSkyField;
struct CityHarbour; struct CityBoats; struct CityTraffic; struct ZccyZcea; struct AlienHead;
inline ZceeCast& zceeCachedCast();
inline ZceeSkyCast& zceeCachedSkyCast();
inline ZceeSkyField& zceeCachedSkyField();
inline std::vector<float>& zceeSkyScratch();
inline CityHarbour* zceeHarbourSlots();
inline int& zceeHarbourNext();
inline CityBoats& zceeCachedBoats();
inline CityTraffic* zceeTrafficSlots();
inline int& zceeTrafficNext();
inline ZccyZcea* zceeZccySlots();
inline int& zceeZccyNext();
inline AlienHead& zceeCachedAlien();
inline float& zceeCachedLift();
inline float* zceeLiftLut();
struct ZceeContrastMap;
inline ZceeContrastMap& zceeCachedContrastMap();
inline float zceeMote(uint32_t h, float animT, float zceaSec,
uint32_t density, float flutterHz) {
float t = (animT + (float)(h % 1024u) * 0.037f) / zceaSec;
uint32_t epoch = (uint32_t)t;
float frac = t - (float)epoch;
uint32_t sh = hash3(h, epoch * 2654435761u, 0x4D4F5445u);
if ((sh % density) != 0u) return 0.f;
float env = std::sin(3.14159f * frac);
env *= env;
float rate = flutterHz * (0.7f + 0.6f * (float)((sh >> 3) & 15u) / 15.f);
float fl = 0.75f + 0.25f * std::sin(animT * rate + (float)(sh & 63u));
return env * fl;
}
inline float zceeValueNoise(int x, int y, float scale, uint32_t salt) {
float fx = (float)x / scale, fy = (float)y / scale;
int ix = (int)std::floor(fx), iy = (int)std::floor(fy);
float tx = fx - (float)ix, ty = fy - (float)iy;
tx = tx * tx * (3.f - 2.f * tx);
ty = ty * ty * (3.f - 2.f * ty);
auto at = [&](int gx, int gy) {
return (float)(hash3((uint32_t)gx, (uint32_t)gy, salt) & 1023u) / 1023.f;
};
float a = at(ix, iy), b2 = at(ix + 1, iy);
float c = at(ix, iy + 1), d2 = at(ix + 1, iy + 1);
return (a + (b2 - a) * tx) * (1.f - ty) + (c + (d2 - c) * tx) * ty;
}
inline float zceeFbm2(int x, int y, float scale, uint32_t salt) {
return zceeValueNoise(x, y, scale, salt) * 0.65f +
zceeValueNoise(x, y, scale * 0.4f, salt ^ 0x9E37u) * 0.35f;
}
inline float zceeValueNoiseF(double fx, double fy, float scale,
uint32_t salt) {
fx /= scale; fy /= scale;
double ffx = std::floor(fx), ffy = std::floor(fy);
int64_t ix = int64_t(ffx), iy = int64_t(ffy);
float tx = float(fx - ffx), ty = float(fy - ffy);
tx = tx * tx * (3.f - 2.f * tx);
ty = ty * ty * (3.f - 2.f * ty);
auto at = [&](int64_t gx, int64_t gy) {
return (float)(hash3((uint32_t)gx, (uint32_t)gy, salt) & 1023u) / 1023.f;
};
float a = at(ix, iy), b2 = at(ix + 1, iy);
float c = at(ix, iy + 1), d2 = at(ix + 1, iy + 1);
return (a + (b2 - a) * tx) * (1.f - ty) + (c + (d2 - c) * tx) * ty;
}
inline float zceeFbm3F(double fx, double fy, float scale, uint32_t salt) {
return zceeValueNoiseF(fx, fy, scale, salt) * 0.54f +
zceeValueNoiseF(fx, fy, scale * 0.45f, salt ^ 0x9E37u) * 0.31f +
zceeValueNoiseF(fx, fy, scale * 0.19f, salt ^ 0x2C1Fu) * 0.15f;
}
inline float zceeBillowF(double fx, double fy, float scale, uint32_t salt) {
auto oct = [&](float s, uint32_t k) {
float n = zceeValueNoiseF(fx, fy, s, salt ^ k);
return 1.f - std::fabs(2.f * n - 1.f);
};
return oct(scale, 0u) * 0.66f +
oct(scale * 0.44f, 0x9E37u) * 0.22f +
oct(scale * 0.19f, 0x2C1Fu) * 0.12f;
}
inline float zceeCloudF(double fx, double fy, float scale, uint32_t salt) {
float wu = zceeValueNoiseF(fx + 31.7f, fy - 12.3f, scale * 1.9f,
salt ^ 0x77A1u) - 0.5f;
float wv = zceeValueNoiseF(fx - 8.9f, fy + 44.1f, scale * 1.9f,
salt ^ 0x3B0Du) - 0.5f;
const float warp = scale * 0.22f;
double wxx = fx + wu * warp, wyy = fy + wv * warp;
float smooth = zceeFbm3F(wxx, wyy, scale, salt);
float billow = zceeBillowF(wxx, wyy, scale * 0.85f, salt ^ 0x1234u);
return smooth * 0.62f + billow * 0.38f;
}
inline float zceeSwell(const Zcac& w, int x, int y, double visualT,
float* grpOut, float* chopOut = nullptr) {
const VisualMotion& motion=visualMotionAt(w,visualT);
float animT=motion.waveTime;
float ca=motion.waveCos,sa=motion.waveSin;
float px=float(x)-.5f*W,py=float(y)-.5f*H;
float base=px*ca+py*sa;
float along=py*ca-px*sa;
float ang = 0.13f * along;
float s1 = std::sin(0.34f * base + animT * 1.55f +
0.42f * std::sin(ang * 1.3f + animT * 0.13f));
float base2 = px*motion.crossCos + py*motion.crossSin;
float s2 = std::sin(0.21f * base2 + animT * 1.02f +
0.5f * std::sin(ang * 0.7f - animT * 0.09f));
float grp = 0.55f + 0.45f * std::sin(0.045f * base + animT * 0.30f +
0.7f * std::sin(along * 0.02f));
if (grpOut) *grpOut = grp;
float cw = 1.5f * s1 + 1.2f * s2;
float chop = (std::sin(1.35f * base + animT * 5.2f + cw) * 0.6f +
std::sin(1.90f * (base * 0.7f + along * 0.7f) - animT * 6.4f +
cw * 1.3f) * 0.4f) *
(0.55f + 0.45f * grp);
float energy = 0.70f + 0.10f * motion.strength;
if (chopOut) *chopOut = chop * (0.35f + 0.65f * energy);
return (0.62f * s1 + 0.38f * s2) * grp * energy;
}
struct ZceeCast {
float t = -1e9f;
float zcbmX[3], zcbmY[3];
bool shipUp = false;
float shipX, shipY, shipAng;
bool pirateUp = false;
float pirX, pirY, pirAng;
bool zcbsUp = false;
float zcbsX, zcbsY, zcbsAge;
bool zcbvUp = false;
float zcbwX[6], zcbwY[6];
};
inline ZceeCast& zceeCast(float animT) {
auto& C=zceeCachedCast();
if (C.t != animT) {
C.t = animT;
float cc = (float)W * 0.5f - 0.5f;
float R = (float)W * 0.5f;
for (int i = 0; i < 3; ++i) {
float a = animT * (0.09f + 0.02f * (float)i) + (float)i * 2.09f;
float rad = R * (0.52f + 0.05f * std::sin(animT * 0.21f + (float)i));
C.zcbmX[i] = cc + rad * std::cos(a);
C.zcbmY[i] = cc + rad * std::sin(a);
}
{
uint32_t sep = (uint32_t)(animT / 240.f);
uint32_t shh = hash3(sep, 0x5A11u, 0xB0A7u);
float age = animT - (float)sep * 240.f;
C.shipUp = age < 110.f;
if (C.shipUp) {
float th = (float)(shh & 1023u) / 1023.f * 6.283f;
float side = ((shh >> 12) & 1u) ? 1.f : -1.f;
float tx2 = cc + R * 0.82f * std::cos(th);
float ty2 = cc + R * 0.82f * std::sin(th);
float dirx = -std::sin(th) * side, diry = std::cos(th) * side;
float span = R * 1.35f;
C.shipX = tx2 + dirx * (-span + age * (2.f * span / 110.f));
C.shipY = ty2 + diry * (-span + age * (2.f * span / 110.f));
C.shipAng = std::atan2(diry, dirx);
}
}
{
uint32_t pep = (uint32_t)(animT / 560.f);
uint32_t phh = hash3(pep, 0x9147Eu, 0xB1AC4u);
float age = animT - (float)pep * 560.f;
C.pirateUp = ((phh % 2u) == 0u) && age < 100.f;
if (C.pirateUp) {
float th = (float)(phh & 1023u) / 1023.f * 6.283f;
float side = ((phh >> 12) & 1u) ? 1.f : -1.f;
float tx2 = cc + R * 0.78f * std::cos(th);
float ty2 = cc + R * 0.78f * std::sin(th);
float dirx = -std::sin(th) * side, diry = std::cos(th) * side;
float span = R * 1.35f;
C.pirX = tx2 + dirx * (-span + age * (2.f * span / 100.f));
C.pirY = ty2 + diry * (-span + age * (2.f * span / 100.f));
C.pirAng = std::atan2(diry, dirx);
}
}
uint32_t wep = (uint32_t)(animT / 75.f);
uint32_t wh = hash3(wep, 0x37A1Eu, 0x1234u);
C.zcbsAge = animT - (float)wep * 75.f;
C.zcbsUp = ((wh % 3u) == 0u) && C.zcbsAge < 14.f;
if (C.zcbsUp) {
float wa = (float)((wh >> 4) & 1023u) / 1023.f * 6.283f;
float wr = R * (0.68f + 0.14f * (float)((wh >> 14) & 255u) / 255.f);
C.zcbsX = cc + wr * std::cos(wa);
C.zcbsY = cc + wr * std::sin(wa);
}
uint32_t sep2 = (uint32_t)(animT / 160.f);
uint32_t sh3 = hash3(sep2, 0x5EA9u, 0x77u);
float sAge = animT - (float)sep2 * 160.f;
C.zcbvUp = ((sh3 % 4u) == 0u) && sAge < 30.f;
if (C.zcbvUp) {
float dir = ((sh3 >> 8) & 1u) ? 1.f : -1.f;
float sa = (float)((sh3 >> 4) & 1023u) / 1023.f * 6.283f +
dir * sAge * 0.06f;
float srad = R * (0.70f + 0.08f * std::sin(sAge * 0.35f));
for (int i = 0; i < 6; ++i) {
float aa = sa - dir * (float)i * 0.05f;
float rr2 = srad + 1.6f * std::sin(sAge * 1.1f + (float)i * 1.3f);
C.zcbwX[i] = cc + rr2 * std::cos(aa);
C.zcbwY[i] = cc + rr2 * std::sin(aa);
}
}
}
return C;
}
struct ZceeSkyCast {
float t = -1e9f;
static const int kBalloons = 3;
bool balloonUp[kBalloons];
float balloonX[kBalloons], balloonY[kBalloons], balloonR[kBalloons];
uint32_t balloonH[kBalloons];
static const int kPlanes = 2;
bool planeUp[kPlanes];
float planeX[kPlanes], planeY[kPlanes], planeDX[kPlanes], planeDY[kPlanes];
float planeSize[kPlanes], planeAge[kPlanes];
bool zcccUp = false;
float uniX = 0.f, uniY = 0.f, uniDir = 1.f, uniAge = 0.f, uniSize = 1.f;
bool ufoUp = false;
float ufoX = 0.f, ufoY = 0.f, ufoR = 0.f, ufoAge = 0.f, ufoTilt = 0.f;
float ufoSpeed = 0.f, ufoVX = 0.f, ufoVY = 0.f;
static const int kZcbySegs = 32;
bool zcbyUp = false;
float dragX[kZcbySegs], dragY[kZcbySegs], dragR[kZcbySegs];
uint32_t dragHue = 0;
bool riderUp = false;
float riderX = 0.f, riderY = 0.f, riderDir = 1.f;
bool zcceUp = false;
float zcceX = 0.f, zcceY = 0.f, zcceDir = 1.f, zcceAge = 0.f;
bool bannerUp = false;
float banX = 0.f, banY = 0.f, banDir = 1.f, banAge = 0.f;
uint32_t banHue = 0;
bool chopUp = false;
float chopX = 0.f, chopY = 0.f, chopDir = 1.f, chopAge = 0.f;
float wallX = 0.f, wallY = 0.f;
bool airUp = false;
float airX = 0.f, airY = 0.f, airDir = 1.f, airAge = 0.f;
uint32_t airHue = 0;
static const int kZcbn = 9;
float zcbmX[kZcbn], zcbmY[kZcbn];
#if defined(ZCAB_PICO_FRAME_INPUTS)
float zcbmFlap[kZcbn], zcbmSpan[kZcbn];
#endif
bool zccb = false;
};
inline ZceeSkyCast& zceeSkyCast(float animT) {
auto& S=zceeCachedSkyCast();
if (S.t == animT) return S;
S.t = animT;
const float fw = (float)W, fh = (float)H;
for (int i = 0; i < ZceeSkyCast::kBalloons; ++i) {
float period = 150.f + 40.f * (float)i;
uint32_t ep = (uint32_t)(animT / period);
uint32_t hh = hash3(ep, 0xBA1100u + (uint32_t)i, 0x5C1Eu);
float age = animT - (float)ep * period;
float cross = period * 0.82f;
S.balloonUp[i] = ((hh % 3u) != 0u) && age < cross;
if (S.balloonUp[i]) {
float p = age / cross;
float ang = (float)(hh & 1023u) / 1023.f * 6.283f;
float dirx = std::cos(ang), diry = std::sin(ang) * 0.45f;
float dlen = std::sqrt(dirx * dirx + diry * diry);
if (dlen < 0.001f) { dirx = 1.f; diry = 0.f; dlen = 1.f; }
dirx /= dlen; diry /= dlen;
float halfDiag = 0.5f * std::sqrt(fw * fw + fh * fh);
float span = 2.f * (halfDiag + 10.f);
float lane = ((float)((hh >> 12) & 255u) / 255.f - 0.5f) * fh * 0.7f;
S.balloonX[i] = fw * 0.5f + dirx * (-span * 0.5f + p * span) - diry * lane;
S.balloonY[i] = fh * 0.5f + diry * (-span * 0.5f + p * span) + dirx * lane +
2.2f * std::sin(animT * 0.30f + (float)i * 2.1f);
S.balloonR[i] = 2.6f + 1.9f * (float)((hh >> 20) & 15u) / 15.f;
S.balloonH[i] = hh;
}
}
for (int i = 0; i < ZceeSkyCast::kPlanes; ++i) {
float period = 95.f + 37.f * (float)i;
uint32_t ep = (uint32_t)(animT / period);
uint32_t hh = hash3(ep, 0x50A12u + (uint32_t)i, 0xA12Cu);
float age = animT - (float)ep * period;
float cross = 34.f;
S.planeUp[i] = ((hh % 5u) < 3u) && age < cross;
if (S.planeUp[i]) {
float p = age / cross;
float ang = (float)(hh & 1023u) / 1023.f * 6.283f;
float dirx = std::cos(ang), diry = std::sin(ang);
float span = fw * 1.9f;
float off = ((float)((hh >> 11) & 255u) / 255.f - 0.5f) * fh * 0.85f;
S.planeX[i] = fw * 0.5f + dirx * (-span * 0.5f + p * span) - diry * off;
S.planeY[i] = fh * 0.5f + diry * (-span * 0.5f + p * span) + dirx * off;
S.planeDX[i] = dirx;
S.planeDY[i] = diry;
S.planeSize[i] = ((hh >> 19) & 1u) ? 1.0f : 0.62f;
S.planeAge[i] = age;
}
}
{
float age = 0.f; uint32_t hh = 0u;
const float cross = SKY_ZCCC.dwell;
S.zcccUp = skyFlyerUp(SKY_ZCCC, animT, &age, &hh);
if (S.zcccUp) {
float p = age / cross;
S.uniDir = ((hh >> 5) & 1u) ? 1.f : -1.f;
float lane = 0.24f + 0.42f * (float)((hh >> 8) & 255u) / 255.f;
S.uniX = (S.uniDir > 0.f) ? (-8.f + p * (fw + 16.f))
: (fw + 8.f - p * (fw + 16.f));
S.uniY = fh * lane - 9.f * std::sin(p * 3.14159f) +
1.8f * std::sin(animT * 2.3f);
S.uniSize = 1.f;
S.uniAge = age;
}
}
{
float age = 0.f; uint32_t hh = 0u;
const float dwell = SKY_UFO.dwell;
S.ufoUp = skyFlyerUp(SKY_UFO, animT, &age, &hh);
if (S.ufoUp) {
const int kLegs = 8;
const float legDur = dwell / (float)kLegs;
int leg = std::min((int)(age / legDur), kLegs - 1);
float lt = (age - (float)leg * legDur) / legDur;
auto wp = [&](int k, float* wx2, float* wy2) {
if (k <= 0 || k >= kLegs) {
uint32_t eh = hash3(hh, (k <= 0) ? 0x1Du : 0u, 0x0FFu);
float ang = (float)(eh & 1023u) / 1023.f * 6.283f;
*wx2 = fw * 0.5f + std::cos(ang) * fw * 0.95f;
*wy2 = fh * 0.5f + std::sin(ang) * fh * 0.95f;
return;
}
uint32_t wh = hash3(hh, (uint32_t)k * 2654435761u, 0x0F0Bu);
*wx2 = fw * (0.16f + 0.68f * (float)(wh & 1023u) / 1023.f);
*wy2 = fh * (0.16f + 0.68f * (float)((wh >> 10) & 1023u) / 1023.f);
};
float ax, ay, bx2, by2;
wp(leg, &ax, &ay);
wp(leg + 1, &bx2, &by2);
bool edgeLeg = (leg == 0) || (leg == kLegs - 1);
float e = edgeLeg ? std::clamp(lt * 1.25f, 0.f, 1.f)
: std::clamp((lt - 0.62f) / 0.16f, 0.f, 1.f);
e = e * e * e * (e * (e * 6.f - 15.f) + 10.f);
S.ufoX = ax + (bx2 - ax) * e;
S.ufoY = ay + (by2 - ay) * e;
S.ufoR = 3.4f + 1.3f * (float)((hh >> 22) & 7u) / 7.f;
S.ufoTilt = (bx2 - ax) * 0.010f * std::sin(e * 3.14159f);
float de = 30.f * e * (1.f - e) * (e * (1.f - e));
S.ufoSpeed = std::clamp(de * 2.2f, 0.f, 1.f);
S.ufoVX = bx2 - ax;
S.ufoVY = by2 - ay;
S.ufoAge = age;
}
}
{
float age = 0.f; uint32_t hh = 0u;
const float cross = SKY_ZCBY.dwell;
S.zcbyUp = skyFlyerUp(SKY_ZCBY, animT, &age, &hh);
if (S.zcbyUp) {
float p = age / cross;
float dir = ((hh >> 3) & 1u) ? 1.f : -1.f;
float lane = 0.22f + 0.5f * (float)((hh >> 8) & 255u) / 255.f;
const float kSegLag = 0.0125f;
const float kTailLag = (float)(ZceeSkyCast::kZcbySegs - 1) * kSegLag;
float headU = -0.28f + p * (1.56f + kTailLag);
S.dragHue = hh;
for (int i = 0; i < ZceeSkyCast::kZcbySegs; ++i) {
float lag = (float)i * kSegLag;
float uu = headU - lag;
float sx2 = (dir > 0.f) ? uu * fw : fw - uu * fw;
float sy2 = fh * lane
+ 6.0f * std::sin(uu * 20.0f - animT * 2.1f)
+ 4.0f * std::sin(uu * 3.1f + animT * 0.5f);
S.dragX[i] = sx2;
S.dragY[i] = sy2;
float t2 = (float)i / (float)(ZceeSkyCast::kZcbySegs - 1);
float body = 1.30f + 2.20f * std::pow(1.f - t2, 0.8f);
body *= 1.f + 0.16f * std::sin(3.14159f * std::min(1.f, t2 * 4.f));
if (t2 > 0.88f) body += 1.9f * (t2 - 0.88f) / 0.12f;
S.dragR[i] = (i == 0) ? 4.2f : body;
}
}
}
{
float age = 0.f; uint32_t hh = 0u;
const float cross = SKY_RIDER.dwell;
S.riderUp = skyFlyerUp(SKY_RIDER, animT, &age, &hh);
if (S.riderUp) {
float p = age / cross;
S.riderDir = ((hh >> 4) & 1u) ? 1.f : -1.f;
float lane = 0.20f + 0.55f * (float)((hh >> 9) & 255u) / 255.f;
S.riderX = (S.riderDir > 0.f) ? (-10.f + p * (fw + 20.f))
: (fw + 10.f - p * (fw + 20.f));
S.riderY = fh * lane + 3.0f * std::sin(animT * 1.2f);
}
}
{
float age = 0.f; uint32_t hh = 0u;
const float cross = SKY_ZCCE.dwell;
S.zcceUp = skyFlyerUp(SKY_ZCCE, animT, &age, &hh);
if (S.zcceUp) {
float p = age / cross;
S.zcceDir = ((hh >> 6) & 1u) ? 1.f : -1.f;
float lane = 0.18f + 0.5f * (float)((hh >> 11) & 255u) / 255.f;
S.zcceX = (S.zcceDir > 0.f) ? (-12.f + p * (fw + 24.f))
: (fw + 12.f - p * (fw + 24.f));
S.zcceY = fh * lane - 10.f * std::sin(p * 3.14159f * 1.5f);
S.zcceAge = age;
}
}
{
float age = 0.f; uint32_t hh = 0u;
const float cross = SKY_BANNER.dwell;
S.bannerUp = skyFlyerUp(SKY_BANNER, animT, &age, &hh);
if (S.bannerUp) {
float p = age / cross;
S.banDir = ((hh >> 7) & 1u) ? 1.f : -1.f;
float lane = 0.22f + 0.5f * (float)((hh >> 13) & 255u) / 255.f;
const float kTow = 38.f;
S.banX = (S.banDir > 0.f) ? (-kTow + p * (fw + kTow * 2.f))
: (fw + kTow - p * (fw + kTow * 2.f));
S.banY = fh * lane + 1.1f * std::sin(animT * 0.7f);
S.banAge = age;
S.banHue = hh;
}
}
{
float age = 0.f; uint32_t hh = 0u;
const float cross = SKY_CHOPPER.dwell;
S.chopUp = skyFlyerUp(SKY_CHOPPER, animT, &age, &hh);
if (S.chopUp) {
float p = age / cross;
S.chopDir = ((hh >> 3) & 1u) ? 1.f : -1.f;
float lane = 0.16f + 0.34f * (float)((hh >> 10) & 255u) / 255.f;
const float kHang = 34.f;
S.chopX = (S.chopDir > 0.f) ? (-kHang + p * (fw + kHang * 2.f))
: (fw + kHang - p * (fw + kHang * 2.f));
S.chopY = fh * lane + 1.4f * std::sin(animT * 0.9f);
S.chopAge = age;
float swing = 3.4f * std::sin(animT * 0.62f) + 1.5f * std::sin(animT * 0.29f);
S.wallX = S.chopX - S.chopDir * 3.2f + swing;
S.wallY = S.chopY + 13.5f + 0.9f * std::cos(animT * 0.62f);
}
}
{
float age = 0.f; uint32_t hh = 0u;
const float cross = SKY_AIRSHIP.dwell;
S.airUp = skyFlyerUp(SKY_AIRSHIP, animT, &age, &hh);
if (S.airUp) {
float p = age / cross;
S.airDir = ((hh >> 9) & 1u) ? 1.f : -1.f;
float lane = 0.20f + 0.46f * (float)((hh >> 15) & 255u) / 255.f;
const float kHalf = 30.f;
S.airX = (S.airDir > 0.f) ? (-kHalf + p * (fw + kHalf * 2.f))
: (fw + kHalf - p * (fw + kHalf * 2.f));
S.airY = fh * lane + 1.3f * std::sin(animT * 0.33f);
S.airAge = age;
S.airHue = hh;
}
}
{
float lead = animT * 0.30f;
uint32_t fh2 = hash3((uint32_t)(animT / 210.f), 0xF1A3u, 0x60u);
S.zccb = (fh2 % 3u) == 0u;
float span = fw + 44.f;
float lx = std::fmod(lead * 7.f, span) - 22.f;
float ly = fh * (0.30f + 0.16f * std::sin(lead * 0.5f));
for (int i = 0; i < ZceeSkyCast::kZcbn; ++i) {
int rank = (i + 1) / 2;
float side = (i == 0) ? 0.f : ((i & 1) ? -1.f : 1.f);
float bob = 0.7f * std::sin(animT * 3.4f + (float)i * 0.8f);
S.zcbmX[i] = lx - (float)rank * 2.6f;
S.zcbmY[i] = ly + side * (float)rank * 1.9f + bob;
#if defined(ZCAB_PICO_FRAME_INPUTS)
S.zcbmFlap[i] = std::sin(animT * 6.5f + (float)i * 0.9f);
S.zcbmSpan[i] = 1.05f + 0.85f * std::fabs(S.zcbmFlap[i]);
#endif
}
}
return S;
}
struct ZceeSkyDeckCfg {
float scale, speed, cover, soft, lit, stretch;
};
inline const ZceeSkyDeckCfg* zceeSkyDecks() {
static const ZceeSkyDeckCfg decks[3] = {
{30.f, 1.55f, 0.36f, 0.30f, 1.06f, 3.4f},
{19.f, 0.85f, 0.37f, 0.17f, 1.00f, 1.9f},
{11.f, 0.42f, 0.28f, 0.12f, 0.94f, 1.35f},
};
return decks;
}
struct ZceeSkyField {
double t = -1e9;
uint32_t seed = 0;
const Zcac* zcac = nullptr;
uint64_t revision=0;
float heading=0.f,strength=0.f;
double distance=0.0;
std::vector<float> d[3];
#if defined(ZCAB_PICO_FRAME_INPUTS)
float coverThreshold[3]{};
mutable float sunLevel=-1.f,sunWarm=-1.f,sunX=0.f,sunY=0.f;
#endif
};
inline const ZceeSkyField& zceeSkyFieldAt(const Zcac& w,
double animT) {
auto& F=zceeCachedSkyField();
const auto& motion=visualMotionAt(w,animT);
if(F.t==animT && F.seed==w.zcacSeed && F.zcac==&w && F.revision==motion.revision &&
F.heading==motion.heading && F.strength==motion.strength && F.distance==motion.cloudDistance)return F;
F.t=animT; F.seed=w.zcacSeed; F.zcac=&w; F.revision=motion.revision;
F.heading=motion.heading; F.strength=motion.strength; F.distance=motion.cloudDistance;
float ca=motion.headingCos,sa=motion.headingSin;
const int HWn = (W + 1) / 2 + 1, HHn = (H + 1) / 2 + 1;
auto& tmp=zceeSkyScratch();
if (tmp.size() != (size_t)HWn * HHn) tmp.assign((size_t)HWn * HHn, 0.f);
const ZceeSkyDeckCfg* decks = zceeSkyDecks();
for (int L = 0; L < 3; ++L) {
const ZceeSkyDeckCfg& D = decks[L];
#if defined(ZCAB_PICO_FRAME_INPUTS)
const float cover = D.cover + 0.20f * motion.zcdh +
0.05f * std::sin(float(std::fmod(motion.seconds,190.39955476))*0.033f + (float)L);
F.coverThreshold[L] = 1.f - cover;
#endif
if (F.d[L].size() != (size_t)W * H) F.d[L].assign((size_t)W * H, 0.f);
float stretch = D.stretch*(1.f+0.45f*motion.strength);
double drift=motion.cloudDistance*D.speed/D.stretch;
uint32_t salt = w.zcacSeed ^ (0x51000u + (uint32_t)L * 0x77u);
for (int hy = 0; hy < HHn; ++hy) {
for (int hx = 0; hx < HWn; ++hx) {
float px2=float(hx*2)-.5f*W,py2=float(hy*2)-.5f*H;
double u=(px2*ca+py2*sa)/stretch+.5f*W/D.stretch-drift;
float v=-px2*sa+py2*ca+.5f*H;
tmp[(size_t)hy*HWn+hx]=zceeCloudF(u,v,D.scale,salt);
}
}
for (int y = 0; y < H; ++y) {
int iy = y >> 1;
float fy2 = (y & 1) ? 0.5f : 0.f;
const float* r0 = &tmp[(size_t)iy * HWn];
const float* r1 = &tmp[(size_t)(iy + 1) * HWn];
float* out = &F.d[L][(size_t)y * W];
for (int x = 0; x < W; ++x) {
int ix = x >> 1;
float fx2 = (x & 1) ? 0.5f : 0.f;
float a0 = r0[ix] + (r0[ix + 1] - r0[ix]) * fx2;
float a1 = r1[ix] + (r1[ix + 1] - r1[ix]) * fx2;
out[x] = a0 + (a1 - a0) * fy2;
}
}
}
return F;
}
inline void zceeSkyCell(const Zcac& w, int x, int y, double visualT,
const Zcdv& dl, float& rr, float& gg,
float& bb, float detail=0.f) {
const float animT=float(visualT);
const float fw = (float)W, fh = (float)H;
const float fx = (float)x, fy = (float)y;
float dxc = (fx - fw * 0.5f) / (fw * 0.5f);
float dyc = (fy - fh * 0.5f) / (fh * 0.5f);
float rad = std::sqrt(dxc * dxc + dyc * dyc);
float horizon = std::clamp(rad, 0.f, 1.f);
horizon = horizon * horizon;
float lv = std::clamp(dl.level, 0.f, 1.f);
float warm = dl.warm > 0.f ? dl.warm : 0.f;
float zr = 38.f, zg = 96.f, zb = 176.f;
float hr = 152.f, hg = 196.f, hb = 232.f;
zr += 44.f * warm; zg += 2.f * warm; zb -= 34.f * warm;
hr += 74.f * warm; hg += 6.f * warm; hb -= 96.f * warm;
float nightMix = 1.f - lv;
zr = zr * (1.f - nightMix) + 6.f * nightMix;
zg = zg * (1.f - nightMix) + 10.f * nightMix;
zb = zb * (1.f - nightMix) + 34.f * nightMix;
hr = hr * (1.f - nightMix) + 16.f * nightMix;
hg = hg * (1.f - nightMix) + 22.f * nightMix;
hb = hb * (1.f - nightMix) + 52.f * nightMix;
rr = zr + (hr - zr) * horizon;
gg = zg + (hg - zg) * horizon;
bb = zb + (hb - zb) * horizon;
if (lv < 0.45f) {
float sNight = (0.45f - lv) / 0.45f;
uint32_t sh = hash3((uint32_t)x, (uint32_t)y, w.zcacSeed ^ 0x57A25u);
if ((sh % 190u) == 0u) {
float tw = 0.55f + 0.45f * std::sin(animT * 1.7f + (float)(sh & 63u));
float p = sNight * tw;
rr += 190.f * p; gg += 200.f * p; bb += 225.f * p;
}
}
const auto& motion=visualMotionAt(w,visualT);
const ZceeSkyDeckCfg* decks = zceeSkyDecks();
const ZceeSkyField& F = zceeSkyFieldAt(w, visualT);
float ca=motion.headingCos,sa=motion.headingSin;
#if defined(ZCAB_PICO_FRAME_INPUTS)
if(F.sunLevel!=lv || F.sunWarm!=warm){
const float sunA = 3.14159f * (0.25f + 0.5f * std::clamp(lv, 0.f, 1.f)) +
(warm > 0.f ? 0.6f : 0.f);
F.sunX=std::cos(sunA);F.sunY=std::sin(sunA);
F.sunLevel=lv;F.sunWarm=warm;
}
const float sunX=F.sunX,sunY=F.sunY;
#else
float sunA = 3.14159f * (0.25f + 0.5f * std::clamp(lv, 0.f, 1.f)) +
(warm > 0.f ? 0.6f : 0.f);
float sunX = std::cos(sunA), sunY = std::sin(sunA);
#endif
for (int L = 0; L < 3; ++L) {
const ZceeSkyDeckCfg& D = decks[L];
const std::vector<float>& buf = F.d[L];
auto at = [&](int xx, int yy) {
xx = std::clamp(xx, 0, W - 1);
yy = std::clamp(yy, 0, H - 1);
return buf[(size_t)yy * W + xx];
};
float n = at(x, y);
#if defined(ZCAB_PICO_FRAME_INPUTS)
const float thr=F.coverThreshold[L];
#else
float cover = D.cover + 0.20f * motion.zcdh +
0.05f * std::sin(float(std::fmod(motion.seconds,190.39955476))*0.033f + (float)L);
float thr = 1.f - cover;
#endif
float a = std::clamp((n - thr) / std::max(0.04f, D.soft), 0.f, 1.f);
if (a <= 0.f) continue;
a = a * a * (3.f - 2.f * a);
float depth = std::clamp((n - thr) / 0.22f, 0.f, 1.f);
float gx2 = (at(x + 1, y) - at(x - 1, y)) * 0.5f;
float gy2 = (at(x, y + 1) - at(x, y - 1)) * 0.5f;
float lit = std::clamp(0.5f + (gx2 * sunX + gy2 * sunY) * 16.f, 0.f, 1.f);
float body = 132.f + (252.f - 132.f) * (0.30f + 0.70f * lit);
body *= 0.80f + 0.20f * depth;
float cr = body * D.lit, cg = body * D.lit, cb = body * D.lit;
cr += (-14.f + 40.f * lit) * (0.35f + warm);
cg += ( -9.f + 24.f * lit) * (0.35f + warm);
cb += ( 20.f - 14.f * lit);
if(detail>0.f){
const float energy=detail*lv*(1.f-.72f*motion.zcdh);
const float shoulder=4.f*depth*(1.f-depth);
const float facing=std::max(0.f,(lit-.46f)/.54f);
const float rim=energy*shoulder*facing*facing;
const float shade=energy*depth*(1.f-lit)*.45f;
cr+=(25.f+24.f*warm)*rim-12.f*shade;
cg+=(24.f+9.f*warm)*rim-10.f*shade;
cb+=(20.f-8.f*warm)*rim-4.f*shade;
}
cr = cr * lv + (cr * 0.10f + 14.f) * (1.f - lv);
cg = cg * lv + (cg * 0.10f + 17.f) * (1.f - lv);
cb = cb * lv + (cb * 0.12f + 30.f) * (1.f - lv);
float alpha = a * (0.55f + 0.45f * depth);
rr += (cr - rr) * alpha;
gg += (cg - gg) * alpha;
bb += (cb - bb) * alpha;
}
{
float rx=float(x)-.5f*W,ry=float(y)-.5f*H;
double pu=rx*ca+ry*sa+.5f*W-motion.streakDistance;
float pv=-rx*sa+ry*ca+.5f*H;
float s = zceeValueNoiseF(pu / 9.0f, pv, 15.f, w.zcacSeed ^ 0x71DDu);
if (s > 0.80f) {
float k = (s - 0.80f) / 0.20f * 0.15f * (0.4f + 0.6f * lv);
rr += (250.f - rr) * k;
gg += (252.f - gg) * k;
bb += (255.f - bb) * k;
}
}
const ZceeSkyCast& S = zceeSkyCast(animT);
auto paint = [&](float pr, float pg, float pb, float amt) {
amt = std::clamp(amt, 0.f, 1.f);
rr += (pr - rr) * amt;
gg += (pg - gg) * amt;
bb += (pb - bb) * amt;
};
for (int i = 0; i < ZceeSkyCast::kPlanes; ++i) {
if (!S.planeUp[i] || S.planeSize[i] < 0.8f) continue;
float relx = fx - S.planeX[i], rely = fy - S.planeY[i];
float along = -(relx * S.planeDX[i] + rely * S.planeDY[i]);
float across = relx * S.planeDY[i] - rely * S.planeDX[i];
const float trailLen = (float)W * 0.26f;
if (along < 1.f || along > trailLen) continue;
float spread = 0.30f + along * (2.2f / trailLen);
float fade = std::clamp(1.f - along / trailLen, 0.f, 1.f);
float core = std::clamp(1.f - std::fabs(across) / spread, 0.f, 1.f);
if (core <= 0.f) continue;
uint32_t ch = hash3((uint32_t)x, (uint32_t)y, 0xC047A11u);
float ragged = 0.55f + 0.45f * (float)(ch & 255u) / 255.f;
paint(238.f, 244.f, 250.f, core * fade * fade * 0.55f * ragged);
}
for (int i = 0; i < ZceeSkyCast::kZcbn; ++i) {
float dbx = fx - S.zcbmX[i], dby = fy - S.zcbmY[i];
#if defined(ZCAB_PICO_FRAME_INPUTS)
const float flap=S.zcbmFlap[i],span=S.zcbmSpan[i];
#else
float flap = std::sin(animT * 6.5f + (float)i * 0.9f);
float span = 1.05f + 0.85f * std::fabs(flap);
#endif
float u2 = dbx / span, v2 = dby / 0.55f;
float d2b = u2 * u2 + v2 * v2;
if (d2b < 1.f) {
float soft = std::clamp(1.f - d2b, 0.f, 1.f);
if (S.zccb) {
float edge = std::clamp(std::fabs(u2), 0.f, 1.f);
if (edge > 0.72f) paint(48.f, 34.f, 44.f, 0.85f * soft);
else paint(246.f - 30.f * edge, 128.f + 26.f * edge,
156.f + 20.f * edge, 0.92f * soft);
} else {
float lit2 = 0.5f + 0.5f * flap;
paint(78.f + 40.f * lit2, 84.f + 40.f * lit2, 104.f + 40.f * lit2,
0.72f * soft);
}
}
}
for (int i = 0; i < ZceeSkyCast::kBalloons; ++i) {
if (!S.balloonUp[i]) continue;
float R = S.balloonR[i];
float dbx = fx - S.balloonX[i], dby = fy - S.balloonY[i];
float v = dby / (R * 1.15f);
float taper = 1.f - 0.45f * std::max(0.f, v);
float u = dbx / std::max(0.25f, R * taper);
float d2 = u * u + v * v;
if (d2 < 1.f) {
uint32_t bh = S.balloonH[i];
float goreF = std::atan2(dbx, -dby) * 2.6f;
int gore = (int)std::floor(goreF) + 8;
float band = v * 2.4f;
float shade = 0.72f + 0.28f * std::clamp(1.f - d2 * 0.9f, 0.f, 1.f);
shade *= 0.80f + 0.20f * (0.5f - u * 0.5f);
static const uint8_t kEnv[8][6] = {
{228, 64, 72, 248, 196, 92},
{60, 128, 208, 246, 246, 238},
{236, 132, 48, 250, 224, 120},
{96, 176, 96, 240, 236, 176},
{186, 92, 196, 250, 214, 236},
{40, 148, 156, 244, 236, 200},
{232, 88, 140, 252, 236, 244},
{250, 206, 64, 70, 74, 96},
};
static const uint8_t kZcdr[6][3] = {
{232, 66, 62}, {244, 148, 52}, {248, 218, 74},
{104, 196, 104}, {74, 150, 232}, {172, 104, 216}};
float pr, pg, pb;
uint32_t style = (bh >> 3) % 5u;
const uint8_t* pal = kEnv[bh % 8u];
if (style == 4u) {
int k = (int)std::floor(band + 0.5f);
k = (k % 6 + 6) % 6;
pr = kZcdr[k][0]; pg = kZcdr[k][1]; pb = kZcdr[k][2];
} else {
int pick;
if (style == 0u) pick = gore & 1;
else if (style == 1u) pick = ((int)std::floor(band) & 1);
else if (style == 2u) pick = (gore ^ (int)std::floor(band)) & 1;
else pick = (band < -0.35f) ? 0 : 1;
const uint8_t* c2 = pal + (pick ? 3 : 0);
pr = c2[0]; pg = c2[1]; pb = c2[2];
}
paint(pr * shade, pg * shade, pb * shade, 1.f);
} else {
float bx2 = dbx, by2 = dby - R * 1.55f;
if (std::fabs(bx2) < R * 0.28f && std::fabs(by2) < R * 0.22f)
paint(122.f, 82.f, 46.f, 1.f);
else if (std::fabs(bx2) < R * 0.62f && by2 > -R * 0.30f &&
by2 < R * 0.02f && ((x + y) & 1))
paint(150.f, 130.f, 96.f, 0.5f);
}
}
for (int i = 0; i < ZceeSkyCast::kPlanes; ++i) {
if (!S.planeUp[i]) continue;
float sz = S.planeSize[i];
float relx = fx - S.planeX[i], rely = fy - S.planeY[i];
float along = relx * S.planeDX[i] + rely * S.planeDY[i];
float across = relx * S.planeDY[i] - rely * S.planeDX[i];
bool body = std::fabs(along) < 2.2f * sz && std::fabs(across) < 0.62f * sz;
bool wing = std::fabs(along) < 0.72f * sz && std::fabs(across) < 1.9f * sz;
bool tail = along < -1.3f * sz && along > -2.3f * sz &&
std::fabs(across) < 1.15f * sz;
if (body || wing || tail) {
float lit = 0.86f + 0.14f * std::clamp(across, -1.f, 1.f);
paint(226.f * lit, 230.f * lit, 238.f * lit, 1.f);
} else if (lv < 0.4f) {
float bl = (std::sin(animT * 3.4f) > 0.72f) ? 1.f : 0.25f;
if (std::fabs(along) < 0.7f * sz && std::fabs(across - 1.9f * sz) < 0.8f)
paint(60.f, 240.f, 90.f, 0.9f * bl);
if (std::fabs(along) < 0.7f * sz && std::fabs(across + 1.9f * sz) < 0.8f)
paint(250.f, 60.f, 55.f, 0.9f * bl);
}
}
if (S.bannerUp) {
float d = S.banDir;
float bx = (fx - S.banX) * d, by = fy - S.banY;
bool fuse = std::fabs(bx) < 2.3f && std::fabs(by + 0.1f) < 0.85f;
bool upper = std::fabs(bx - 0.2f) < 2.1f && std::fabs(by + 2.0f) < 0.55f;
bool lower = std::fabs(bx - 0.1f) < 1.7f && std::fabs(by - 1.0f) < 0.5f;
bool strut = std::fabs(bx - 1.1f) < 0.4f && by > -2.0f && by < 1.0f;
bool rudder = bx < -1.6f && bx > -2.6f && by < 0.1f && by > -2.2f;
bool tailpl = bx < -1.5f && bx > -2.8f && std::fabs(by - 0.1f) < 1.2f;
if (fuse || upper || lower || strut || rudder || tailpl) {
bool flash = fuse && by < -0.1f;
if (flash) paint(246.f, 236.f, 206.f, 1.f);
else paint(178.f, 52.f, 48.f, 1.f);
} else if (std::fabs(bx - 2.9f) < 0.8f && std::fabs(by) < 1.9f) {
float sp = 0.32f + 0.30f * std::sin(animT * 22.f + by * 1.7f);
paint(250.f, 250.f, 240.f, sp);
}
const float kStart = 4.5f, kLen = 22.f;
float s = -bx - kStart;
if (s > 0.f && s < kLen) {
float ripple = 1.5f * std::sin(s * 0.55f - animT * 3.2f) * (0.35f + s / kLen);
float halfH = 1.9f - 0.25f * (s / kLen);
if (std::fabs(by - ripple) < halfH) {
static const uint8_t kBan[4][6] = {
{198, 40, 58, 255, 246, 232},
{ 40, 52, 92, 252, 232, 96},
{180, 46, 140, 255, 250, 250},
{ 26, 92, 74, 255, 244, 214},
};
const uint8_t* pal = kBan[S.banHue % 4u];
uint32_t blk = (uint32_t)(s * 0.55f);
bool ink = ((blk ^ (S.banHue >> 4)) % 3u) == 0u;
float slope = std::cos(s * 0.55f - animT * 3.2f);
float lit = 0.84f + 0.16f * slope;
bool hem = std::fabs(by - ripple) > halfH - 0.75f;
const uint8_t* c = (ink && !hem) ? pal : pal + 3;
paint((float)c[0] * lit, (float)c[1] * lit, (float)c[2] * lit, 1.f);
}
else if (s < 0.8f && std::fabs(by) < 0.6f) {
paint(210.f, 205.f, 190.f, 0.55f);
}
}
}
if (S.airUp) {
float d = S.airDir;
float ax = (fx - S.airX) * d, ay = fy - S.airY;
static const uint8_t kShip[4][6] = {
{186, 62, 72, 248, 234, 208},
{ 92, 70, 160, 246, 214, 128},
{ 38, 118, 118, 242, 236, 214},
{166, 96, 40, 250, 226, 178},
};
const uint8_t* pal = kShip[S.airHue % 4u];
const float kLen = 10.5f, kTall = 4.8f;
float u2 = ax / kLen;
if (std::fabs(u2) < 1.f) {
float prof = kTall * std::pow(1.f - u2 * u2, 0.62f);
if (std::fabs(ay) < prof) {
float vv = ay / std::max(0.6f, prof);
float lit = 0.74f + 0.32f * (0.5f - vv);
bool stripe = std::fabs(vv + 0.05f) < 0.30f;
const uint8_t* c = stripe ? pal : pal + 3;
paint((float)c[0] * lit, (float)c[1] * lit, (float)c[2] * lit, 1.f);
if (u2 > 0.84f)
paint((float)pal[0] * 0.85f, (float)pal[1] * 0.85f,
(float)pal[2] * 0.85f, 0.9f);
}
}
if (ax < -8.0f && ax > -11.4f) {
float reach = 3.3f * (1.f - (std::fabs(ax) - 8.0f) / 3.4f) + 1.4f;
if (std::fabs(ay) < reach && std::fabs(ay) > 0.8f)
paint((float)pal[0] * 0.92f, (float)pal[1] * 0.92f,
(float)pal[2] * 0.92f, 1.f);
}
float hy = ay - 6.9f;
float hull = 3.8f;
if (std::fabs(ax + 0.4f) < hull && hy > -1.2f) {
float uh = (ax + 0.4f) / hull;
float depth = 2.0f * std::pow(1.f - uh * uh, 0.55f);
if (hy < depth) {
bool plank = ((int)std::floor(hy + 4.f) & 1) == 0;
float tr = plank ? 162.f : 132.f, tg = plank ? 112.f : 88.f,
tb = plank ? 66.f : 50.f;
if (hy < -0.4f) { tr = (float)pal[0]; tg = (float)pal[1]; tb = (float)pal[2]; }
paint(tr, tg, tb, 1.f);
if (lv < 0.45f && hy > 0.1f && hy < 1.1f) {
float ph = std::fmod(std::fabs(ax + 0.4f), 2.0f);
if (ph < 0.75f) paint(255.f, 206.f, 128.f, 0.95f);
}
}
}
for (int s2 = -1; s2 <= 1; s2 += 2) {
float cxx = (float)s2 * 2.7f - 0.4f;
if (std::fabs(ax - cxx) < 0.5f && ay > 3.6f && ay < 6.0f)
paint(70.f, 58.f, 46.f, 0.8f);
}
{
float stx = 3.0f;
if (std::fabs(ax - stx) < 0.45f && ay < -4.3f && ay > -7.1f)
paint(90.f, 72.f, 54.f, 0.9f);
for (int k = 0; k < 9; ++k) {
float f2 = (float)k / 8.f;
float flx = stx - 0.6f - f2 * 6.4f;
float fly = -6.7f + 1.25f * std::sin(f2 * 4.2f - animT * 4.6f) * f2;
float thick = 0.80f * (1.f - f2 * 0.72f);
if (std::fabs(ax - flx) < 0.62f && std::fabs(ay - fly) < thick)
paint((float)pal[3] * 0.98f, (float)pal[4] * 0.98f,
(float)pal[5] * 0.98f, 0.95f);
}
for (int k = 0; k < 9; ++k) {
float f2 = (float)k / 8.f;
float flx = -12.0f - f2 * 6.5f;
float fly = 0.4f + 1.9f * std::sin(f2 * 3.6f - animT * 3.9f) * f2;
if (std::fabs(ax - flx) < 0.6f && std::fabs(ay - fly) < 0.62f)
paint((float)pal[3], (float)pal[4], (float)pal[5], 0.9f);
}
}
}
if (S.chopUp) {
float d = S.chopDir;
const float kW = 5.5f, kH = 3.6f;
float wxr = fx - S.wallX, wyr = fy - S.wallY;
if (std::fabs(wxr) < kW + 0.9f && std::fabs(wyr) < kH + 0.9f) {
bool inScreen = std::fabs(wxr) < kW && std::fabs(wyr) < kH;
if (!inScreen) {
paint(48.f, 46.f, 58.f, 1.f);
} else {
float u = (wxr + kW) / (2.f * kW);
float v = (wyr + kH) / (2.f * kH);
static const uint8_t kZcdh[6][3] = {
{255, 74, 92}, {255, 168, 56}, {252, 236, 80},
{ 92, 226, 128}, { 86, 176, 255}, {198, 120, 250}};
float phase = u * 6.f + animT * 2.1f;
int bi = ((int)phase % 6 + 6) % 6;
float rr2 = kZcdh[bi][0], gg2 = kZcdh[bi][1], bb2 = kZcdh[bi][2];
float bounce = 0.16f * std::sin(animT * 4.4f);
float cxf = (u - 0.5f), cyf = (v - 0.52f - bounce);
float rface = std::sqrt(cxf * cxf * 1.7f + cyf * cyf * 2.6f);
if (rface < 0.30f) {
rr2 = 255.f; gg2 = 246.f; bb2 = 236.f;
bool blink = std::sin(animT * 0.9f) > 0.955f;
float eyeY = cyf + 0.05f;
bool eye = (std::fabs(std::fabs(cxf) - 0.11f) < 0.045f) &&
(blink ? std::fabs(eyeY) < 0.018f
: std::fabs(eyeY) < 0.055f);
bool mouth = cyf > 0.08f && cyf < 0.15f && std::fabs(cxf) < 0.075f;
if (eye) { rr2 = 58.f; gg2 = 44.f; bb2 = 70.f; }
if (mouth) { rr2 = 244.f; gg2 = 110.f; bb2 = 150.f; }
if (std::fabs(std::fabs(cxf) - 0.20f) < 0.04f &&
std::fabs(cyf - 0.06f) < 0.03f) {
rr2 = 255.f; gg2 = 168.f; bb2 = 186.f;
}
} else {
uint32_t sh = hash3((uint32_t)(u * 20.f), (uint32_t)(v * 20.f),
0x59A6Cu);
float ph = (float)(sh & 255u) / 255.f * 6.283f;
float tw = std::sin(animT * 5.5f + ph);
if ((sh % 7u) == 0u && tw > 0.55f) {
float k = (tw - 0.55f) / 0.45f;
rr2 += (255.f - rr2) * k;
gg2 += (255.f - gg2) * k;
bb2 += (255.f - bb2) * k;
}
}
paint(rr2, gg2, bb2, 1.f);
}
}
{
float ax = S.chopX, ay = S.chopY + 1.6f;
float bx2 = S.wallX, by2 = S.wallY - kH - 0.9f;
for (int k = 1; k < 9; ++k) {
float t2 = (float)k / 9.f;
float lx = ax + (bx2 - ax) * t2;
float ly = ay + (by2 - ay) * t2 + 1.6f * std::sin(t2 * 3.14159f);
if (std::fabs(fx - lx) < 0.55f && std::fabs(fy - ly) < 0.55f)
paint(150.f, 148.f, 156.f, 0.85f);
}
}
float hx3 = (fx - S.chopX) * d, hy3 = fy - S.chopY;
bool cabin = (hx3 * hx3) / 6.8f + (hy3 * hy3) / 1.9f < 1.f;
bool boom = hx3 < -1.6f && hx3 > -5.4f && std::fabs(hy3 + 0.2f) < 0.55f;
bool tailfin = hx3 < -4.6f && hx3 > -5.6f && hy3 < 0.2f && hy3 > -1.8f;
if (cabin || boom || tailfin) {
float lit = 0.88f + 0.12f * hy3;
paint(74.f * lit, 92.f * lit, 122.f * lit, 1.f);
if (hx3 > 0.7f && hx3 < 2.0f && std::fabs(hy3 + 0.2f) < 0.7f)
paint(180.f, 220.f, 246.f, 0.9f);
}
if (std::fabs(hy3 + 2.3f) < 0.7f && std::fabs(hx3) < 6.2f) {
float sp = 0.22f + 0.30f * std::fabs(std::sin(animT * 26.f + hx3 * 0.9f));
paint(228.f, 232.f, 240.f, sp);
}
if (std::fabs(hx3 + 5.2f) < 0.8f && std::fabs(hy3 + 0.8f) < 1.5f) {
float sp = 0.20f + 0.28f * std::fabs(std::sin(animT * 34.f + hy3));
paint(224.f, 228.f, 236.f, sp);
}
}
if (S.zcbyUp) {
static const uint8_t kScale[3][6] = {
{ 62, 168, 108, 180, 246, 176},
{188, 56, 62, 250, 206, 120},
{ 78, 126, 214, 198, 232, 250},
};
const uint8_t* pal = kScale[S.dragHue % 3u];
for (int i = ZceeSkyCast::kZcbySegs - 1; i >= 0; --i) {
float ddx = fx - S.dragX[i], ddy = fy - S.dragY[i];
float R = S.dragR[i];
if (std::fabs(ddx) > R || std::fabs(ddy) > R) continue;
float d2 = (ddx * ddx + ddy * ddy) / (R * R);
if (d2 >= 1.f) continue;
float belly = std::clamp((ddy / R) * 1.4f, -1.f, 1.f);
float k = std::clamp(0.5f + belly * 0.5f, 0.f, 1.f);
float shade = 0.80f + 0.20f * (1.f - d2);
float cr2 = (pal[0] + (pal[3] - pal[0]) * k) * shade;
float cg2 = (pal[1] + (pal[4] - pal[1]) * k) * shade;
float cb2 = (pal[2] + (pal[5] - pal[2]) * k) * shade;
paint(cr2, cg2, cb2, 1.f);
if (i == 0) {
if (ddy < -R * 0.25f && std::fabs(ddx) < R * 0.75f)
paint(cr2 * 1.12f, cg2 * 1.10f, cb2 * 1.06f, 0.8f);
if (std::fabs(ddx - R * 0.30f) < 0.75f &&
std::fabs(ddy + R * 0.10f) < 0.75f)
paint(255.f, 196.f, 70.f, 1.f);
}
if (i > 0 && i < 11 && ddy < -R * 0.55f) {
float m = 0.6f + 0.4f * std::sin(animT * 3.f + (float)i * 0.5f);
paint(250.f, 232.f, 170.f, 0.55f * m);
}
}
const float trav =
(S.dragX[0] > S.dragX[ZceeSkyCast::kZcbySegs - 1]) ? 1.f : -1.f;
for (int i = 1; i < ZceeSkyCast::kZcbySegs - 2; ++i) {
float R = S.dragR[i];
float tx2 = S.dragX[i] - S.dragX[i + 1];
float ty2 = S.dragY[i] - S.dragY[i + 1];
float tl = std::sqrt(tx2 * tx2 + ty2 * ty2);
if (tl < 0.001f) continue;
tx2 /= tl; ty2 /= tl;
float nx2 = trav * ty2, ny2 = -trav * tx2;
float hgt = (1.05f + ((i & 1) ? 0.75f : 0.f)) * (R / 3.0f);
for (int k = 0; k < 3; ++k) {
float f2 = (float)k / 2.f;
float px2 = S.dragX[i] + nx2 * (R - 0.7f + hgt * f2);
float py2 = S.dragY[i] + ny2 * (R - 0.7f + hgt * f2);
float wdt = 0.78f * (1.f - f2 * 0.55f);
if (std::fabs(fx - px2) < wdt && std::fabs(fy - py2) < wdt)
paint(250.f, 222.f, 138.f, 0.95f);
}
}
{
const int kHip[2] = {5, 17};
for (int L = 0; L < 2; ++L) {
int i = kHip[L];
float bx3 = S.dragX[i], by3 = S.dragY[i];
float axx = S.dragX[i] - S.dragX[i + 1];
float ayy = S.dragY[i] - S.dragY[i + 1];
float al = std::sqrt(axx * axx + ayy * ayy);
if (al < 0.001f) continue;
axx /= al; ayy /= al;
for (int s2 = -1; s2 <= 1; s2 += 2) {
float sw = 0.55f * std::sin(animT * 3.6f + (float)L * 2.0f +
(float)s2 * 1.1f);
for (int k = 1; k <= 3; ++k) {
float ext = S.dragR[i] * 0.75f + 0.85f * (float)k;
float lx = bx3 - ayy * (float)s2 * ext + axx * sw * (float)k;
float ly = by3 + axx * (float)s2 * ext + ayy * sw * (float)k;
if (std::fabs(fx - lx) < 0.62f && std::fabs(fy - ly) < 0.62f) {
bool claw = (k == 3);
paint(claw ? 250.f : (float)pal[0] * 1.25f,
claw ? 240.f : (float)pal[1] * 1.25f,
claw ? 200.f : (float)pal[2] * 1.25f, claw ? 0.95f : 1.f);
}
}
}
}
}
{
float hx2 = S.dragX[0], hy2 = S.dragY[0];
for (int s2 = -1; s2 <= 1; s2 += 2) {
for (int t3 = 1; t3 <= 7; ++t3) {
float wxx = hx2 - (S.dragX[0] - S.dragX[1]) * (float)t3 * 0.55f;
float wyy = hy2 + (float)s2 * (1.4f + 0.5f * (float)t3) +
1.1f * std::sin(animT * 2.6f + (float)t3 * 0.6f);
if (std::fabs(fx - wxx) < 0.6f && std::fabs(fy - wyy) < 0.6f)
paint(250.f, 236.f, 186.f, 0.8f);
}
}
}
}
if (S.riderUp) {
float d = S.riderDir;
float rx2 = (fx - S.riderX) * d, ry2 = fy - S.riderY;
float cu = rx2 / 4.2f, cv = (ry2 - 1.4f) / 1.5f;
if (cu * cu + cv * cv < 1.f) {
float g2 = 0.82f + 0.18f * std::sin(animT * 2.f + rx2 * 0.5f);
paint(252.f * g2, 216.f * g2, 96.f * g2, 1.f);
}
if (std::fabs(rx2) < 1.3f && ry2 > -1.6f && ry2 < 0.4f)
paint(238.f, 130.f, 44.f, 1.f);
if (std::fabs(rx2) < 1.0f && ry2 > -2.9f && ry2 < -1.5f)
paint(246.f, 206.f, 160.f, 1.f);
for (int k = -2; k <= 2; ++k) {
float sxk = rx2 - (float)k * 0.85f;
float syk = ry2 + 3.5f + 0.55f * std::fabs((float)k);
if (std::fabs(sxk) < 0.55f && std::fabs(syk) < 0.85f)
paint(46.f, 38.f, 44.f, 1.f);
}
}
if (S.zcceUp) {
float d = S.zcceDir;
float wx2 = (fx - S.zcceX) * d, wy2 = fy - S.zcceY;
const float ink = 34.f, ink2 = 40.f, ink3 = 58.f;
float handle = wy2 - (0.22f * wx2);
if (wx2 > -6.5f && wx2 < 4.2f && std::fabs(handle - 0.9f) < 0.55f)
paint(122.f, 84.f, 46.f, 1.f);
if (wx2 > -9.5f && wx2 <= -6.0f) {
float spread = 1.5f * (-wx2 - 6.0f) / 3.5f;
if (std::fabs(handle - 0.9f) < 0.5f + spread)
paint(186.f, 148.f, 78.f, 0.92f);
}
if (std::fabs(wx2) < 1.25f && wy2 > -2.2f && wy2 < 0.9f)
paint(ink, ink2, ink3, 1.f);
if (std::fabs(wx2 - 0.2f) < 0.95f && wy2 > -3.4f && wy2 < -2.0f)
paint(ink, ink2, ink3, 1.f);
if (std::fabs(wx2 - 0.2f) < 2.1f && std::fabs(wy2 + 3.6f) < 0.5f)
paint(ink, ink2, ink3, 1.f);
for (int t3 = 0; t3 < 4; ++t3) {
float hxk = wx2 - 0.1f + (float)t3 * 0.42f;
float hyk = wy2 + 4.1f + (float)t3 * 0.75f;
if (std::fabs(hxk) < 0.85f - (float)t3 * 0.16f && std::fabs(hyk) < 0.6f)
paint(ink, ink2, ink3, 1.f);
}
for (int t3 = 1; t3 <= 6; ++t3) {
float cxk = wx2 + (float)t3 * 1.0f;
float cyk = wy2 - 0.4f - 0.8f * std::sin((float)t3 * 0.7f - animT * 4.f);
float thick = 1.15f - (float)t3 * 0.13f;
if (std::fabs(cxk) < 0.62f && std::fabs(cyk) < thick)
paint(ink + 14.f, ink2 + 10.f, ink3 + 18.f, 0.92f);
}
if (std::fabs(wx2 + 7.3f) < 0.85f && std::fabs(handle - 0.1f) < 0.85f)
paint(28.f, 26.f, 34.f, 1.f);
}
if (S.ufoUp) {
float R = S.ufoR;
float dux = fx - S.ufoX, duy = fy - S.ufoY;
float ct = std::cos(S.ufoTilt), st = std::sin(S.ufoTilt);
float hx = dux * ct + duy * st;
float hy = -dux * st + duy * ct;
if (S.ufoSpeed > 0.05f) {
float vl = std::sqrt(S.ufoVX * S.ufoVX + S.ufoVY * S.ufoVY);
if (vl > 0.001f) {
float nx = S.ufoVX / vl, ny = S.ufoVY / vl;
float behind = -(dux * nx + duy * ny);
float across2 = dux * ny - duy * nx;
float len = R * 9.f * S.ufoSpeed;
if (behind > 0.f && behind < len &&
std::fabs(across2) < R * 0.55f) {
float k = (1.f - behind / len) * S.ufoSpeed * 0.5f *
(1.f - std::fabs(across2) / (R * 0.55f));
paint(170.f, 226.f, 236.f, k);
}
}
}
float beamLen = R * 4.2f;
float beamPhase = std::sin(S.ufoAge * 0.55f);
if (beamPhase > 0.55f && hy > 0.f && hy < beamLen) {
float t2 = hy / beamLen;
float halfW = R * (0.30f + 0.85f * t2);
if (std::fabs(hx) < halfW) {
float p = (1.f - t2) * (beamPhase - 0.55f) / 0.45f * 0.42f *
(1.f - std::fabs(hx) / halfW);
paint(190.f, 255.f, 205.f, p);
}
}
float hu = hx / (R * 1.9f), hv = hy / (R * 0.52f);
bool hull = (hu * hu + hv * hv) < 1.f;
float du2 = hx / (R * 0.80f), dv2 = (hy + R * 0.42f) / (R * 0.62f);
bool dome = (du2 * du2 + dv2 * dv2) < 1.f && hy < R * 0.1f;
if (dome) {
float g2 = 0.55f + 0.45f * std::sin(S.ufoAge * 2.2f);
paint(150.f + 60.f * g2, 232.f, 220.f, 1.f);
} else if (hull) {
float lit = std::clamp(0.5f - hv * 0.55f, 0.f, 1.f);
float base = 74.f + 96.f * lit;
paint(base * 0.92f, base * 0.98f, base * 1.06f, 1.f);
if (hv > 0.15f) {
float ring = std::sin(hx * 1.5f - S.ufoAge * 7.f);
if (ring > 0.80f) {
uint32_t lh = (uint32_t)((hx + 64.f) * 0.5f);
switch (lh % 3u) {
case 0: paint(255.f, 90.f, 90.f, 0.95f); break;
case 1: paint(120.f, 255.f, 140.f, 0.95f); break;
default: paint(140.f, 190.f, 255.f, 0.95f); break;
}
}
}
}
}
if (S.zcccUp) {
float sz = S.uniSize;
float dux = (fx - S.uniX) * S.uniDir, duy = fy - S.uniY;
auto blob = [&](float bx2, float by2, float rx2, float ry2) {
float ux = (dux - bx2) / rx2, uy = (duy - by2) / ry2;
return ux * ux + uy * uy < 1.f;
};
float gait = std::sin(animT * 7.0f) * 1.5f;
bool leg = false;
for (int L = 0; L < 4; ++L) {
float lx = (L < 2 ? -1.9f : 1.7f) * sz;
float sw = ((L & 1) ? gait : -gait) * 0.5f;
if (blob(lx + sw, 2.3f * sz, 0.55f * sz, 1.5f * sz)) leg = true;
}
bool barrel = blob(0.f, 0.f, 3.3f * sz, 1.7f * sz);
bool neck = blob(2.6f * sz, -1.9f * sz, 1.1f * sz, 1.7f * sz);
bool head = blob(3.7f * sz, -3.3f * sz, 1.4f * sz, 0.95f * sz);
bool horn = blob(4.9f * sz, -4.5f * sz, 0.95f * sz, 0.42f * sz);
bool tail2 = blob(-3.7f * sz, -0.9f * sz, 1.3f * sz, 1.0f * sz);
if (horn) {
float shimmer = 0.7f + 0.3f * std::sin(animT * 4.f + fx * 0.4f);
paint(255.f, 232.f, 150.f * shimmer + 90.f, 1.f);
} else if (head || neck || barrel || leg) {
float shade = 0.88f + 0.12f * std::sin(dux * 0.5f + duy * 0.7f);
paint(248.f * shade, 246.f * shade, 252.f * shade, 1.f);
} else if (tail2) {
float band = duy * 0.55f + dux * 0.30f + animT * 1.1f;
int k = ((int)std::floor(band) % 6 + 6) % 6;
static const uint8_t kMane[6][3] = {
{236, 82, 96}, {246, 158, 70}, {248, 226, 96},
{110, 208, 122}, {96, 168, 240}, {186, 122, 226}};
paint((float)kMane[k][0], (float)kMane[k][1], (float)kMane[k][2], 0.95f);
}
uint32_t gh = hash3((uint32_t)(x + (int)(animT * 3.f)), (uint32_t)y,
0x5A2C1Eu);
if (dux < 0.f && dux > -14.f * sz && std::fabs(duy) < 5.f * sz &&
(gh % 60u) == 0u) {
float tw = 0.5f + 0.5f * std::sin(animT * 5.f + (float)(gh & 31u));
paint(255.f, 246.f, 210.f, 0.75f * tw);
}
}
float br = zceeFrameBrightness();
rr *= br; gg *= br; bb *= br;
}
struct CityHarbour {
uint32_t seed = 0xFFFFFFFFu;
bool valid = false;
float cx = 0.f, cy = 0.f;
float ax = 1.f, ay = 0.f;
float halfLen = 0.f;
float halfWid = 0.f;
int berthN = 0;
float berthX[6] = {0}, berthY[6] = {0};
};
inline const CityHarbour& zceeHarbour(const Zcac& w) {
auto* slot=zceeHarbourSlots();
auto& next=zceeHarbourNext();
for (int i = 0; i < 2; ++i)
if (slot[i].seed == w.zcacSeed) return slot[i];
CityHarbour h;
h.seed = w.zcacSeed;
double sx = 0, sy = 0, n = 0;
for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x)
if (w.water[y][x] >= 3) { sx += x; sy += y; n += 1; }
if (n > 40) {
h.valid = true;
h.cx = (float)(sx / n); h.cy = (float)(sy / n);
double mxx = 0, myy = 0, mxy = 0;
for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
if (w.water[y][x] < 3) continue;
double dx = x - h.cx, dy = y - h.cy;
mxx += dx * dx; myy += dy * dy; mxy += dx * dy;
}
mxx /= n; myy /= n; mxy /= n;
double th = 0.5 * std::atan2(2.0 * mxy, mxx - myy);
h.ax = (float)std::cos(th); h.ay = (float)std::sin(th);
double e1 = 0.5 * (mxx + myy) + 0.5 * std::sqrt((mxx - myy) * (mxx - myy) + 4 * mxy * mxy);
double e2 = 0.5 * (mxx + myy) - 0.5 * std::sqrt((mxx - myy) * (mxx - myy) + 4 * mxy * mxy);
h.halfLen = (float)(2.0 * std::sqrt(std::max(1.0, e1)));
h.halfWid = (float)(2.0 * std::sqrt(std::max(1.0, e2)));
for (int tries = 0; tries < 4000 && h.berthN < 6; ++tries) {
uint32_t q = hash3((uint32_t)tries, w.zcacSeed, 0xB0A7u);
int x = (int)(q % (uint32_t)W), y = (int)((q >> 11) % (uint32_t)H);
if (w.water[y][x] < 2 || w.water[y][x] > 4) continue;
bool nearQuay = false;
for (int oy = -2; oy <= 2 && !nearQuay; ++oy)
for (int ox = -2; ox <= 2; ++ox) {
int nx = x + ox, ny = y + oy;
if (inBounds(nx, ny) && w.water[ny][nx] == 0) { nearQuay = true; break; }
}
if (!nearQuay) continue;
bool tooClose = false;
for (int i = 0; i < h.berthN; ++i) {
float dx = h.berthX[i] - (float)x, dy = h.berthY[i] - (float)y;
if (dx * dx + dy * dy < 100.f) { tooClose = true; break; }
}
if (tooClose) continue;
h.berthX[h.berthN] = (float)x; h.berthY[h.berthN] = (float)y;
++h.berthN;
}
}
slot[next] = h;
next ^= 1;
return slot[next ^ 1];
}
struct CityBoats {
float t = -1e9f;
uint32_t seed = 0;
bool ferryUp = false;
float ferX = 0, ferY = 0, ferDx = 1, ferDy = 0;
bool shipUp = false;
float shpX = 0, shpY = 0, shpDx = 1, shpDy = 0;
int mooredN = 0;
float mooX[6] = {0}, mooY[6] = {0};
};
inline const CityBoats& zceeCityBoats(const Zcac& w, float animT) {
auto& B=zceeCachedBoats();
const CityHarbour& h = zceeHarbour(w);
if (B.t == animT && B.seed == w.zcacSeed) return B;
B.t = animT; B.seed = w.zcacSeed;
B.ferryUp = B.shipUp = false; B.mooredN = 0;
if (!h.valid) return B;
{
const float period = 84.f;
float ph = std::fmod(animT, period) / period;
float tri = (ph < 0.5f) ? (ph * 2.f) : (2.f - ph * 2.f);
float dir = (ph < 0.5f) ? 1.f : -1.f;
float s = (tri * 2.f - 1.f) * h.halfLen * 0.86f;
float cross = 0.35f * h.halfWid * std::sin(animT * 0.05f);
B.ferX = h.cx + h.ax * s - h.ay * cross;
B.ferY = h.cy + h.ay * s + h.ax * cross;
B.ferDx = h.ax * dir; B.ferDy = h.ay * dir;
B.ferryUp = true;
}
{
uint32_t ep = (uint32_t)(animT / 200.f);
uint32_t hh = hash3(ep, w.zcacSeed, 0x5417u);
float age = animT - (float)ep * 200.f;
if ((hh % 3u) == 0u && age < 150.f) {
float dir = (hh & 0x10000u) ? 1.f : -1.f;
float s = (age / 150.f * 2.f - 1.f) * h.halfLen * 1.25f * dir;
float cross = ((float)((hh >> 4) & 255u) / 255.f - 0.5f) * h.halfWid * 0.7f;
B.shpX = h.cx + h.ax * s - h.ay * cross;
B.shpY = h.cy + h.ay * s + h.ax * cross;
B.shpDx = h.ax * dir; B.shpDy = h.ay * dir;
B.shipUp = true;
}
}
for (int i = 0; i < h.berthN; ++i) {
float bob = 0.45f * std::sin(animT * 0.9f + (float)i * 1.7f);
B.mooX[i] = h.berthX[i] + bob * 0.4f;
B.mooY[i] = h.berthY[i] + bob;
++B.mooredN;
}
return B;
}
struct CityCar {
float x = 0.f, y = 0.f;
int8_t dx = 1, dy = 0;
float speed = 6.f;
float wait = 0.f;
uint8_t hue = 0;
};
struct CityTraffic {
float t = -1e9f;
uint32_t seed = 0xFFFFFFFFu;
std::vector<CityCar> cars;
std::vector<uint8_t> cell;
std::vector<uint8_t> dirOf;
};
inline bool zceeIsRoad(const Zcac& w, int x, int y) {
if (!inBounds(x, y)) return false;
char c = w.terrain[y][x];
return c == CITY_ROAD || c == CITY_BRIDGE;
}
inline const CityTraffic& zceeTraffic(const Zcac& w, float animT) {
auto* slot=zceeTrafficSlots();
auto& rr2=zceeTrafficNext();
CityTraffic* T = nullptr;
for (int i = 0; i < 2; ++i) if (slot[i].seed == w.zcacSeed) T = &slot[i];
if (!T) {
T=&slot[rr2]; rr2^=1;
T->t=-1e9f; T->seed=w.zcacSeed;
T->cars.clear(); T->cell.clear(); T->dirOf.clear();
}
if (T->t == animT) return *T;
float dt = (T->t < -1e8f) ? 0.f : std::min(0.35f, animT - T->t);
bool first = T->cars.empty();
T->t = animT;
if (T->cell.empty()) { T->cell.assign((size_t)W * H, 0); T->dirOf.assign((size_t)W * H, 0); }
uint32_t rs = w.zcacSeed ^ 0x7A4F1Cu;
auto rnd = [&]() { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; };
if (first) {
int want = std::max(8, (W * H) / 620);
for (int tries = 0; tries < want * 60 && (int)T->cars.size() < want; ++tries) {
int x = (int)(rnd() % (uint32_t)W), y = (int)(rnd() % (uint32_t)H);
if (!zceeIsRoad(w, x, y)) continue;
const int dxs[4] = {1, -1, 0, 0}, dys[4] = {0, 0, 1, -1};
int pick = -1;
for (int k = 0; k < 4; ++k) {
int kk = (int)((rnd() + (uint32_t)k) % 4u);
if (zceeIsRoad(w, x + dxs[kk], y + dys[kk])) { pick = kk; break; }
}
if (pick < 0) continue;
CityCar c;
c.x = (float)x + 0.5f; c.y = (float)y + 0.5f;
c.dx = (int8_t)dxs[pick]; c.dy = (int8_t)dys[pick];
c.speed = 3.2f + (float)(rnd() % 1000u) * 0.0075f;
c.hue = (uint8_t)(rnd() & 255u);
T->cars.push_back(c);
}
}
std::fill(T->cell.begin(), T->cell.end(), (uint8_t)0);
std::fill(T->dirOf.begin(), T->dirOf.end(), (uint8_t)0);
for (size_t i = 0; i < T->cars.size(); ++i) {
CityCar& c = T->cars[i];
if (c.wait > 0.f) {
c.wait -= dt;
} else {
int cx = (int)c.x, cy = (int)c.y;
float step = c.speed * dt;
while (step > 0.f) {
float hop = std::min(step, 0.45f);
step -= hop;
c.x += (float)c.dx * hop;
c.y += (float)c.dy * hop;
int nx = (int)c.x, ny = (int)c.y;
if (nx == cx && ny == cy) continue;
cx = nx; cy = ny;
bool ahead = zceeIsRoad(w, nx + c.dx, ny + c.dy);
int lx = -c.dy, ly = c.dx;
bool left = zceeIsRoad(w, nx + lx, ny + ly);
bool right = zceeIsRoad(w, nx - lx, ny - ly);
bool junction = (left || right);
uint32_t roll = rnd();
if (!ahead || (junction && (roll % 100u) < 16u)) {
bool goLeft = left && (!right || (roll & 0x100u));
if (goLeft) { c.dx = (int8_t)lx; c.dy = (int8_t)ly; }
else if (right) { c.dx = (int8_t)-lx; c.dy = (int8_t)-ly; }
else if (!ahead) { c.dx = (int8_t)-c.dx; c.dy = (int8_t)-c.dy; }
c.x = (float)nx + 0.5f; c.y = (float)ny + 0.5f;
if ((roll >> 12) % 5u == 0u) c.wait = 0.25f + (float)((roll >> 16) % 90u) * 0.01f;
break;
}
if (!zceeIsRoad(w, nx, ny)) {
c.dx = (int8_t)-c.dx; c.dy = (int8_t)-c.dy;
c.x = (float)cx + 0.5f; c.y = (float)cy + 0.5f;
break;
}
}
}
int ix = std::clamp((int)c.x, 0, W - 1), iy = std::clamp((int)c.y, 0, H - 1);
T->cell[(size_t)iy * W + ix] = (uint8_t)(1u + (i & 0x7Fu));
T->dirOf[(size_t)iy * W + ix] = (uint8_t)((c.dx + c.dy > 0) ? 1u : 2u);
}
return *T;
}
struct Shoal {
float cx = 0.f, cy = 0.f;
float hx = 1.f, hy = 0.f;
float speed = 2.2f;
int n = 0;
float ox[42], oy[42];
float phase[42];
uint8_t kind = 0;
};
struct ZccyZcea {
float t = -1e9f;
uint32_t seed = 0xFFFFFFFFu;
std::vector<Shoal> shoals;
std::vector<uint8_t> cell;
};
inline const ZccyZcea& zceeZccy(const Zcac& w, float animT) {
auto* slot=zceeZccySlots();
auto& rr3=zceeZccyNext();
ZccyZcea* M = nullptr;
for (int i = 0; i < 2; ++i) if (slot[i].seed == w.zcacSeed) M = &slot[i];
if (!M) {
M=&slot[rr3]; rr3^=1;
M->t=-1e9f; M->seed=w.zcacSeed;
M->shoals.clear(); M->cell.clear();
}
if (M->t == animT) return *M;
float dt = (M->t < -1e8f) ? 0.f : std::min(0.35f, animT - M->t);
bool first = M->shoals.empty();
M->t = animT;
if (M->cell.empty()) M->cell.assign((size_t)W * H, 0);
uint32_t rs = w.zcacSeed ^ 0xF15Au;
auto rnd = [&]() { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; };
auto wet = [&](float fx2, float fy2) {
int xi = (int)fx2, yi = (int)fy2;
return inBounds(xi, yi) && w.water[yi][xi] > 0;
};
if (first) {
int want = std::max(4, (W * H) / 1500);
for (int tries = 0; tries < want * 80 && (int)M->shoals.size() < want; ++tries) {
int x = (int)(rnd() % (uint32_t)W), y = (int)(rnd() % (uint32_t)H);
if (!inBounds(x, y) || w.water[y][x] < 2) continue;
Shoal s;
s.cx = (float)x; s.cy = (float)y;
float a = (float)(rnd() % 628u) * 0.01f;
s.hx = std::cos(a); s.hy = std::sin(a);
s.kind = (uint8_t)(rnd() % 10u < 6u ? 0 : (rnd() % 2u ? 1 : 2));
s.speed = (s.kind == 2) ? 0.9f : 1.8f + (float)(rnd() % 100u) * 0.02f;
s.n = (s.kind == 2) ? 1 + (int)(rnd() % 2u)
: 14 + (int)(rnd() % 26u);
float spread = (s.kind == 0) ? 2.6f : 2.0f;
for (int i = 0; i < s.n; ++i) {
s.ox[i] = ((float)(rnd() % 1000u) / 500.f - 1.f) * spread;
s.oy[i] = ((float)(rnd() % 1000u) / 500.f - 1.f) * spread * 0.7f;
s.phase[i] = (float)(rnd() % 628u) * 0.01f;
}
M->shoals.push_back(s);
}
}
std::fill(M->cell.begin(), M->cell.end(), (uint8_t)0);
for (auto& s : M->shoals) {
float turn = 0.35f * std::sin(animT * 0.23f + s.phase[0]);
float ahead = 3.5f;
if (!wet(s.cx + s.hx * ahead, s.cy + s.hy * ahead)) turn += 2.2f;
float ca = std::cos(turn * dt), sa2 = std::sin(turn * dt);
float nhx = s.hx * ca - s.hy * sa2, nhy = s.hx * sa2 + s.hy * ca;
s.hx = nhx; s.hy = nhy;
s.cx += s.hx * s.speed * dt;
s.cy += s.hy * s.speed * dt;
if (s.cx < 1.f) s.cx = (float)W - 2.f;
if (s.cx > (float)W - 1.f) s.cx = 1.f;
if (s.cy < 1.f) s.cy = (float)H - 2.f;
if (s.cy > (float)H - 1.f) s.cy = 1.f;
float px2 = -s.hy, py2 = s.hx;
for (int i = 0; i < s.n; ++i) {
float wob = 0.5f * std::sin(animT * 3.1f + s.phase[i]);
float ax = s.ox[i] + wob * 0.35f, ay = s.oy[i] + wob;
float fx2 = s.cx + s.hx * ax + px2 * ay;
float fy2 = s.cy + s.hy * ax + py2 * ay;
int xi = (int)fx2, yi = (int)fy2;
if (!inBounds(xi, yi) || w.water[yi][xi] == 0) continue;
M->cell[(size_t)yi * W + xi] = (uint8_t)(1u + s.kind);
}
}
return *M;
}
inline void zceeCityRoof(uint32_t fam, int storeys, int& r, int& g, int& b) {
switch (fam % 14u) {
case 0: r = 48; g = 122; b = 178; break;
case 1: r = 40; g = 148; b = 132; break;
case 2: r = 196; g = 92; b = 62; break;
case 3: r = 214; g = 168; b = 58; break;
case 4: r = 72; g = 96; b = 168; break;
case 5: r = 226; g = 118; b = 132; break;
case 6: r = 232; g = 158; b = 120; break;
case 7: r = 238; g = 212; b = 176; break;
case 8: r = 84; g = 80; b = 88; break;
case 9: r = 158; g = 74; b = 130; break;
case 10: r = 96; g = 186; b = 196; break;
case 11: r = 190; g = 150; b = 108; break;
case 12: r = 130; g = 128; b = 136; break;
default: r = 208; g = 96; b = 88; break;
}
float t = std::min(1.f, (float)storeys / 26.f) * 0.38f;
r = (int)(r * (1.f - t) + 120 * t);
g = (int)(g * (1.f - t) + 138 * t);
b = (int)(b * (1.f - t) + 160 * t);
}
inline bool zceeSameBuilding(const Zcac& w, int x, int y, int nx, int ny) {
if (!inBounds(nx, ny)) return false;
if (!isCityBuilding(w.terrain[ny][nx])) return false;
return w.height[ny][nx] == w.height[y][x];
}
struct AlienHead {
float t = -1e9f;
bool up = false;
int side = -1;
float cx = 0.f, cy = 0.f;
float rx = 1.f, ry = 1.f;
float tilt = 0.f;
float rise = 0.f;
float gaze = 0.f;
float blink = 1.f;
float handX = 0.f, handY = 0.f;
float age = 0.f;
};
inline const AlienHead& zceeAlienHead(const Zcac& w, float animT) {
auto& A=zceeCachedAlien();
if (A.t == animT) return A;
A.t = animT;
const float kEpoch = ALIEN_APPARITION_EPOCH, kDwell = ALIEN_APPARITION_DWELL;
uint32_t ep = (uint32_t)(animT / kEpoch);
uint32_t hh = hash3(ep, w.zcacSeed, 0x8EAD5u);
float age = animT - (float)ep * kEpoch;
float rise = alienApparition01(w, animT);
A.up = rise > 0.f;
#ifdef ZCAA_FORCE_HEAD
A.up = true;
age = std::fmod(animT, kDwell * 2.f) * 0.5f + 6.f;
rise = 1.f;
#endif
if (!A.up) return A;
A.age = age;
A.rise = rise;
A.side = ((hh >> 20) & 1u) ? 1 : -1;
A.rx = (float)W * (0.15f + 0.04f * (float)((hh >> 4) & 15u) / 15.f);
A.ry = A.rx * 1.35f;
float inX = (float)W * (A.side < 0 ? 0.26f : 0.74f);
float outX = (A.side < 0) ? -A.rx * 1.6f : (float)W + A.rx * 1.6f;
A.cx = outX + (inX - outX) * rise;
A.cy = (float)H * (0.40f + 0.03f * std::sin(age * 0.35f));
A.tilt = (float)-A.side * 0.26f * rise;
{
float cc = (float)W * 0.5f - 0.5f, R = (float)W * 0.5f;
float baseAng = (A.side < 0) ? 3.14159f : 0.f;
float ang = baseAng + (float)-A.side * (0.62f + 0.06f * std::sin(age * 0.5f));
float rr3 = R * (0.995f - 0.16f * rise);
A.handX = cc + rr3 * std::cos(ang);
A.handY = cc + rr3 * std::sin(ang);
}
A.gaze = std::sin(age * 0.42f) * 0.75f + 0.25f * std::sin(age * 0.17f + 1.3f);
float bph = std::sin(age * 0.9f + (float)(hh & 31u));
A.blink = (bph > 0.972f) ? 0.12f : 1.f;
return A;
}
inline void zceeZcclGrade(Zccl bi, int& r, int& g, int& b) {
float fr = (float)r, fg = (float)g, fb = (float)b;
switch (bi) {
case ZCCN:
fr *= 1.10f; fg *= 1.07f; fb *= 0.86f;
fr += 6.f; fg += 6.f; fb += 2.f;
break;
case ZCDA:
fr *= 0.76f; fg *= 0.98f; fb *= 1.12f;
fb += 10.f; fg += 4.f;
break;
case ZCCP: {
float grey = 0.30f * fr + 0.59f * fg + 0.11f * fb;
fr = fr * 0.58f + grey * 0.42f;
fg = fg * 0.64f + grey * 0.36f;
fb = fb * 0.58f + grey * 0.42f;
fr *= 0.96f; fg *= 1.02f; fb *= 1.05f;
fb += 5.f;
break;
}
case ZCDE:
fr *= 0.80f; fg *= 1.10f; fb *= 0.90f;
fg += 6.f;
break;
case ZCCO:
fr *= 1.08f; fg *= 1.00f; fb *= 0.87f;
fr += 6.f; fg += 3.f; fb += 2.f;
break;
default:
return;
}
r = (int)fr; g = (int)fg; b = (int)fb;
}
inline void zceeZcclZceb(Zccl bi, int j, int x, int y, uint32_t seed,
int& r, int& g, int& b) {
switch (bi) {
case ZCCN: {
float dry = zceeFbm2(x, y, 8.0f, seed ^ 0x6EA00u);
dry = std::clamp((dry - 0.32f) * 1.8f, 0.f, 1.f);
r = (int)(30.f + 32.f * dry) + j / 2;
g = (int)(26.f + 28.f * dry) + j / 2;
b = (int)(18.f + 15.f * dry);
break;
}
case ZCDA: r = 48 + j / 2; g = 46 + j / 2; b = 38; break;
case ZCCP: {
float f = zceeFbm2(x, y, 11.0f, seed ^ 0x5C2EEu);
float g2 = zceeValueNoise(x, y, 3.5f, seed ^ 0x10C5u);
float v = std::clamp(f * 0.74f + g2 * 0.26f, 0.f, 1.f);
r = (int)(46.f + 62.f * v) + j / 2;
g = (int)(50.f + 64.f * v) + j / 2;
b = (int)(56.f + 66.f * v);
break;
}
case ZCDE: {
float shade = zceeFbm2(x, y, 9.0f, seed ^ 0x50113u);
shade = std::clamp((shade - 0.34f) * 2.1f, 0.f, 1.f);
r = (int)(38.f + 44.f * shade) + j / 2;
g = (int)(32.f + 40.f * shade) + j / 2;
b = (int)(26.f + 22.f * shade);
break;
}
case ZCCO: r = 178 + j / 2; g = 148 + j / 2; b = 104; break;
default: r = 26 + j / 2; g = 22 + j / 2; b = 18; break;
}
}
inline void zceeZcclWater(Zccl bi, int depth, float& fr, float& fg,
float& fb) {
switch (bi) {
case ZCDA: {
float t = 0.72f;
fr = fr * (1.f - t) + (44.f + 5.f * (float)depth) * t;
fg = fg * (1.f - t) + (62.f + 3.f * (float)depth) * t;
fb = fb * (1.f - t) + (40.f + 2.f * (float)depth) * t;
break;
}
case ZCCP:
fr *= 0.92f; fg *= 1.14f; fb *= 1.10f;
fr += 18.f; fg += 26.f; fb += 14.f;
break;
case ZCDE:
fr *= 0.86f; fg *= 1.12f; fb *= 1.04f;
fg += 8.f;
break;
case ZCCO:
fr *= 0.82f; fg *= 1.06f; fb *= 0.92f;
fg += 5.f;
break;
case ZCCN:
fg += 6.f; fb += 10.f;
break;
default:
break;
}
}
inline void zceeHarmonise(float& rr, float& gg, float& bb, float amt,
float ceilAmt = 1.0f) {
if (amt <= 0.002f) return;
float lum = 0.299f * rr + 0.587f * gg + 0.114f * bb;
float mx = std::max(rr, std::max(gg, bb));
float mn = std::min(rr, std::min(gg, bb));
float chroma = mx - mn;
const float kKnee = 82.f;
if (chroma > kKnee && ceilAmt > 0.002f) {
float over = chroma - kKnee;
float want = kKnee + over / (1.f + over / 105.f);
float k = 1.f - (1.f - want / chroma) * amt * ceilAmt;
rr = lum + (rr - lum) * k;
gg = lum + (gg - lum) * k;
bb = lum + (bb - lum) * k;
}
float t = std::clamp(lum * (1.f / 255.f), 0.f, 1.f);
float shadow = (1.f - t) * (1.f - t);
float high = t * t;
rr += (-2.5f * shadow + 6.0f * high) * amt;
gg += (-0.5f * shadow + 3.5f * high) * amt;
bb += ( 8.0f * shadow - 5.0f * high) * amt;
if (zceeFrameBg() != 1) {
float lift = shadow * 7.0f * amt;
rr += lift * 0.85f; gg += lift * 0.90f; bb += lift;
}
}
inline float zceeContrast(float v,float k) {
if(k<=1.f || v<=0.f || v>=255.f) return (v-128.f)*k+128.f;
const float x=v-128.f;
const float t=x<0.f?(-x)*(1.f/128.f):x*(1.f/127.f);
return 128.f+x*(k-(k-1.f)*t);
}
struct ZceeContrastMap {
static constexpr int binsPerCode=32, binCount=255*binsPerCode;
static constexpr uint8_t unknown=255;
float control=-1.f;
uint8_t code[binCount]{};
static uint8_t scalar(float v,float k){return clampU8(int(zceeContrast(v,k)));}
void rebuild(float k){
static_assert(std::numeric_limits<float>::is_iec559,
"contrast guard uses IEEE binary32 error bound");
for(int i=0;i<binCount;++i){
const float lo=float(i)*(1.f/binsPerCode), hi=float(i+1)*(1.f/binsPerCode);
const uint8_t a=scalar(std::max(0.f,lo-.002f),k);
const uint8_t b=scalar(std::min(255.f,hi+.002f),k);
code[i]=a==b?a:unknown;
}
control=k;
}
uint8_t map(float v)const{
if(v<=0.f)return 0;
if(v>=255.f)return 255;
const uint8_t y=code[int(v*binsPerCode)];
return y==unknown?scalar(v,control):y;
}
};
inline ZceeRGB zceeHighContrast(float r,float g,float b,float k){
if(!(k<=1.8f))return {ZceeContrastMap::scalar(r,k),ZceeContrastMap::scalar(g,k),
ZceeContrastMap::scalar(b,k)};
auto& c=zceeCachedContrastMap();
if(c.control!=k)c.rebuild(k);
return {c.map(r),c.map(g),c.map(b)};
}
inline uint8_t zceeCloudAt(const Zcac& w,int x,int y){
return uint8_t(std::clamp(float(sampleCloudCell(w.clouds,x,y))*w.cloudOpacity,0.f,255.f));
}
struct ZceeZcai { uint8_t r, g, b; };
inline const ZceeZcai* zceeZcaiList(Zccl bi, int& n) {
static const ZceeZcai kZccn[] = {
{225, 70, 55}, {255, 215, 90}, {175, 120, 235}, {248, 246, 238},
{120, 190, 250}, {236, 120, 160}, {250, 232, 150}, {130, 120, 225},
{190, 165, 225}};
static const ZceeZcai kZccp[] = {
{ 60, 110, 225}, {240, 240, 228}, {150, 120, 220}, {226, 90, 120},
{250, 200, 80}, {224, 110, 180}, {245, 238, 205}};
static const ZceeZcai kZcda[] = {
{250, 206, 70}, {232, 130, 175}, {190, 90, 190}, {150, 205, 245},
{246, 240, 215}, {252, 220, 90}};
static const ZceeZcai kZcco[] = {
{226, 80, 150}, {252, 208, 70}, {230, 72, 58}, {250, 186, 60},
{140, 120, 215}, {250, 244, 230}};
static const ZceeZcai kZcde[] = {
{255, 95, 125}, {255, 225, 150}, {255, 150, 45}, {230, 105, 220},
{255, 125, 175}, {250, 80, 50}, {110, 225, 205}, {255, 180, 60}};
switch (bi) {
case ZCCP: n = 7; return kZccp;
case ZCDA: n = 6; return kZcda;
case ZCCO: n = 6; return kZcco;
case ZCDE: n = 8; return kZcde;
case ZCCW: n = 8; return kZcde;
default: n = 9; return kZccn;
}
}
inline void zceeZcahColor(const Zcac& w, char t, int x, int y,
uint32_t h, int& r, int& g, int& b,
int* zcad = nullptr) {
int n = 0;
const ZceeZcai* list = zceeZcaiList(w.zccl, n);
float dn = zceeValueNoise(x, y, 13.f, w.zcacSeed ^ 0xB100Du);
int dom = std::min(n - 1, (int)(dn * (float)n));
int free = (int)((h >> 5) % (uint32_t)n);
bool takeDom = ((h >> 17) & 255u) < 148u;
int idx = takeDom ? dom : free;
if (t == '&' || t == '!') idx = (idx + n / 2) % n;
if (zcad) *zcad = idx;
const ZceeZcai& p = list[idx];
float v = 0.88f + 0.24f * (float)((h >> 9) & 63u) / 63.f;
float warm = ((float)((h >> 21) & 31u) / 31.f - 0.5f) * 18.f;
r = std::clamp((int)((float)p.r * v + warm), 0, 255);
g = std::clamp((int)((float)p.g * v), 0, 255);
b = std::clamp((int)((float)p.b * v - warm), 0, 255);
}
struct ZceeWaterglass {
uint32_t a=0,b=0;
float intensity=0.f;
};
inline ZceeWaterglass zceeWaterglassFrame(const Zcac& w,int tick,double time,float detail){
if(detail<=0.f||w.zccl==SKY)return {};
const auto& motion=visualMotionAt(w,time);
auto phase=[](double cycles){return uint32_t(std::fmod(cycles,1.0)*65536.0);};
const float sun=std::clamp((zceeFrameZcdv(tick).level-.48f)/.42f,0.f,1.f);
const float energy=sun*sun*(3.f-2.f*sun)*(1.f-.75f*motion.zcdh);
return {phase(motion.seconds*.19),phase(motion.seconds*.13),detail*energy};
}
inline uint32_t zceeWaterglassFold(uint32_t p){
p&=65535u;return p<32768u?p:65536u-p;
}
inline float zceeWaterglassRidge(int x,int y,const ZceeWaterglass& f){
const uint32_t u=uint32_t(x),v=uint32_t(y);
const uint32_t warpA=zceeWaterglassFold(u*6321u-v*4313u+f.b)*3u/4u;
const uint32_t warpB=zceeWaterglassFold(u*3181u+v*5677u-f.a)*3u/4u;
auto line=[](uint32_t p){
float v=std::max(0.f,1.f-float(zceeWaterglassFold(p))/12500.f);
return v*v*(3.f-2.f*v);
};
const float a=line(u*10429u+v*6271u+f.a+warpA);
const float b=line(u*5731u-v*12329u-f.b+warpB);
return .74f*std::max(a,b)+.26f*std::min(a,b);
}
inline void zceeWaterglassTint(const ZceeWaterglass* f,int x,int y,int depth,
float clarity,int& r,int& g,int& b){
if(!f||f->intensity<=0.f||depth>3)return;
const float lift=f->intensity*clarity*(4-depth)/3.f*zceeWaterglassRidge(x,y,*f);
r+=int(17.f*lift);g+=int(31.f*lift);b+=int(24.f*lift);
}
inline ZceeRGB zceeCellColor(const Zcac& w, int x, int y, int tick,
double visualT = -1.0,
const ZceeWaterglass* waterglass = nullptr,
float skyDetail = 0.f) {
if (visualT < 0.0) visualT = double(tick) * 0.2;
float animT=float(visualT);
visualMotionAt(w,visualT);
if (w.zccl == SKY) {
float rr=0.f,gg=0.f,bb=0.f;
Zcdv dl=zceeFrameZcdv(tick);
zceeSkyCell(w, x, y, visualT, dl, rr, gg, bb, skyDetail);
zceeHarmonise(rr, gg, bb, zceeFrameHarmony(), 0.0f);
float lift = zceeFrameLift();
if (lift > 1.001f) {
rr = 255.f * (1.f - std::pow(1.f - std::clamp(rr / 255.f, 0.f, 1.f), lift));
gg = 255.f * (1.f - std::pow(1.f - std::clamp(gg / 255.f, 0.f, 1.f), lift));
bb = 255.f * (1.f - std::pow(1.f - std::clamp(bb / 255.f, 0.f, 1.f), lift));
}
float ck2 = zceeFrameContrast();
if (ck2 > 1.0f) return zceeHighContrast(rr,gg,bb,ck2);
if (ck2 != 1.0f) {
rr = zceeContrast(rr,ck2);
gg = zceeContrast(gg,ck2);
bb = zceeContrast(bb,ck2);
}
return ZceeRGB{clampU8((int)rr), clampU8((int)gg), clampU8((int)bb)};
}
uint32_t h = hash3((uint32_t)x, (uint32_t)y, w.zcacSeed);
int j = (int)(h & 15u) - 8;
const ZcdgPosition zcdgPos=zceeFrameZcdg(tick);
Zcdg zcdg=zcdgPos.zcdg;
const float seasonalEntry=zcdgEntryBlend(zcdgPos.phase);
bool liveZcdk = zceeFrameLiveZcdk();
bool zcdm = liveZcdk ||
(zcdg == ZCDU && w.zccl != ZCDE && w.zccl != ZCCO);
int r = 0, g = 0, b = 0;
bool tintable = false;
char e = w.entities[y][x];
char o = w.overlay[y][x];
uint8_t d = w.water[y][x];
char t = w.terrain[y][x];
if (e != ' ') {
if (isZccz(e)) {
r = 185; g = 220; b = 250;
} else {
r = 255; g = 230; b = 160;
}
} else if (o == '|' || o == '/' || o == '\\') {
if (zcdm) { r = 238; g = 242; b = 250; }
else { r = 150; g = 190; b = 235; }
} else if (o == '=' || o == '-' || o == '~' || o == '+' || o == '!') {
switch (o) {
case '=': r = 235; g = 70; b = 60; break;
case '-': r = 255; g = 150; b = 45; break;
case '~': r = 255; g = 220; b = 70; break;
case '+': r = 95; g = 205; b = 95; break;
default: r = 150; g = 110; b = 235; break;
}
} else if (o != ' ') {
uint32_t oh = hash3((uint32_t)o, 7u, 77u);
r = 140 + (int)(oh & 0x7F); g = 140 + (int)((oh >> 7) & 0x7F);
b = 140 + (int)((oh >> 14) & 0x7F);
} else if (d > 0) {
const double waterT=w.visualMotion.seconds;
int dd = std::min<int>(7, d);
int sh = 7 - dd;
r = 10 + sh * 4 + j / 2;
g = 56 + sh * 14 + j;
b = 118 + sh * 15 + j;
{
float fr2 = (float)r, fg2 = (float)g, fb2 = (float)b;
zceeZcclWater(w.zccl, dd, fr2, fg2, fb2);
r = (int)fr2; g = (int)fg2; b = (int)fb2;
}
if (((h >> 4) + (uint32_t)(tick / 6)) % 97u == 0u) { r = g = b = 235; }
bool zccr = false;
int cor[3] = {0, 0, 0};
if (t == 'C' && d <= 3) {
static const uint8_t kZccr[5][3] = {
{235, 110, 140},
{240, 140, 70},
{175, 110, 220},
{245, 205, 160},
{212, 92, 104},
};
float dn = zceeValueNoise(x, y, 9.f, w.zcacSeed ^ 0xC02A1u);
int dom = std::min(4, (int)(dn * 5.f));
int idx = (((h >> 17) & 255u) < 178u) ? dom : (int)((h >> 5) % 5u);
float v = 0.90f + 0.20f * (float)((h >> 9) & 63u) / 63.f;
cor[0] = (int)((float)kZccr[idx][0] * v);
cor[1] = (int)((float)kZccr[idx][1] * v);
cor[2] = (int)((float)kZccr[idx][2] * v);
cor[0] -= d * 14; cor[1] -= d * 8; cor[2] += d * 4;
zccr = true;
r = cor[0]; g = cor[1]; b = cor[2];
}
{
int gx = 0, gy = 0;
if (x > 0 && x < W - 1) gx = (int)w.height[y][x-1] - (int)w.height[y][x+1];
if (y > 0 && y < H - 1) gy = (int)w.height[y-1][x] - (int)w.height[y+1][x];
int landNear = 0;
for (int oy = -2; oy <= 2; ++oy)
for (int ox = -2; ox <= 2; ++ox) {
if (ox == 0 && oy == 0) continue;
int nx2 = x + ox, ny2 = y + oy;
if (nx2 < 0 || ny2 < 0 || nx2 >= W || ny2 >= H) continue;
if (w.water[ny2][nx2] == 0) ++landNear;
}
bool channel = landNear >= 16;
const int grad = std::abs(gx) + std::abs(gy);
bool zccxZccl = (w.zccl == ZCCW || w.zccl == ZCDE);
bool zcct = zccxZccl && channel;
bool zcdd = !zcct &&
(channel || (!zccxZccl && grad >= 2 && d <= 3));
bool stillZccl = (w.zccl == ZCDA || w.zccl == ZCCO);
if (zcct) {
double ph = 0.28 * ((float)x + 0.62f * (float)y) - waterT * .75;
float ripple = 0.68f * std::sin(ph) +
0.32f * std::sin(ph * 0.43f + 1.7f);
int lift = (int)(ripple * 7.f);
r += lift / 2; g += lift; b += lift;
zceeWaterglassTint(waterglass,x,y,d,1.f,r,g,b);
} else if (zcdd) {
float fx = (float)((gx > 0) - (gx < 0));
float fy = (float)((gy > 0) - (gy < 0));
double ph = 0.8 * ((float)x * fx + (float)y * fy) - waterT * 2.8;
float ripple = std::sin(ph + 0.7f * std::sin(ph * 0.37f + (float)(h & 7u)));
int lift = (int)(ripple * 14.f);
r += lift / 2; g += lift; b += lift;
if (ripple > .82f) {
float crest = std::clamp((ripple-.82f)/.18f,0.f,1.f);
crest = crest*crest*(3.f-2.f*crest);
r += int(50.f*crest); g += int(55.f*crest); b += int(50.f*crest);
}
} else if (!stillZccl) {
float grp, chop;
float swell = zceeSwell(w, x, y, visualT, &grp, &chop);
float shoal = std::clamp((5.f - (float)d) / 4.f, 0.f, 1.f);
float shore = std::clamp(((float)landNear - 2.f) / 11.f, 0.f, 1.f);
shoal = std::max(shoal, shore * 0.9f);
float crest = swell * std::fabs(swell);
float amp = 0.42f + 1.45f * shoal;
float surf = crest * amp + chop * (0.20f - 0.13f * shoal);
static const uint8_t kZccx[12][3] = {
{ 4, 18, 52}, { 6, 26, 68}, { 9, 36, 86}, { 12, 48, 104},
{ 16, 62, 122}, { 20, 78, 140}, { 25, 95, 158}, { 31, 113, 175},
{ 38, 133, 190}, { 47, 152, 202}, { 58, 172, 213}, { 74, 194, 222},
};
float offshore = 0.06f + 0.80f * zceeFrameSwell();
float gain = offshore + (1.15f - offshore) * shoal;
float t01 = std::clamp(surf * gain + 0.5f, 0.f, 1.f);
int lvl = std::clamp((int)(t01 * 11.999f), 0, 11);
float pale = shoal * 26.f;
r = (int)((float)kZccx[lvl][0] + pale * 0.7f + (float)(j / 3));
g = (int)((float)kZccx[lvl][1] + pale + (float)(j / 2));
b = (int)((float)kZccx[lvl][2] + pale * 0.8f + (float)(j / 2));
if (zccr) {
float k = std::clamp(0.92f - 0.20f * (float)(d - 1), 0.f, 1.f);
r = (int)((float)r + ((float)cor[0] - (float)r) * k);
g = (int)((float)g + ((float)cor[1] - (float)g) * k);
b = (int)((float)b + ((float)cor[2] - (float)b) * k);
}
if(zccxZccl)zceeWaterglassTint(waterglass,x,y,d,1.f,r,g,b);
if (surf > 0.28f && surf <= 0.72f && shoal > 0.12f) {
float f = (surf - 0.28f) / 0.44f * (0.55f * shoal);
r += (int)(26.f * f); g += (int)(64.f * f); b += (int)(52.f * f);
}
if (shoal < 0.45f) {
float slope = std::fabs(swell) * (1.25f - 0.5f * zceeFrameSwell());
double age = waterT*4. + double((h >> 8) & 1023u)/1024.;
int64_t epoch = int64_t(age);
uint32_t gh = hash3((uint32_t)x, uint32_t(int64_t(y)+epoch),
w.zcacSeed ^ 0x611778u);
float density = std::max(8.f,90.f-62.f*slope);
float q = float(gh)*(1.f/4294967296.f)*density*.82f;
if (q < 1.18f) {
float gate = std::clamp((1.18f-q)/.36f,0.f,1.f);
gate = gate*gate*(3.f-2.f*gate);
float zcea = float(age-double(epoch));
float fade = std::clamp(std::min(zcea,1.f-zcea)/.18f,0.f,1.f);
fade = fade*fade*(3.f-2.f*fade);
float g2 = (0.35f + 0.65f * slope)*gate*fade;
r = (int)(r + (210 - r) * g2 * 0.55f);
g = (int)(g + (232 - g) * g2 * 0.55f);
b = (int)(b + (246 - b) * g2 * 0.55f);
}
}
float thresh = 0.74f - 0.48f * shoal;
if (surf > thresh) {
float over = std::clamp((surf - thresh) / std::max(0.12f, 1.f - thresh), 0.f, 1.f);
uint32_t cellId = hash3((uint32_t)(x / 2), (uint32_t)(y / 2), w.zcacSeed);
double age=waterT*1.7;
uint32_t epoch=uint32_t(int64_t(age));
uint32_t bh = hash3(cellId, epoch, 0xB2EAu);
float zcea=float(age-std::floor(age));
float gate = 1.f;
if (shoal <= 0.55f) {
float rank = float(bh % 100u) + 1.f;
gate = std::clamp((10.f + 60.f * over - rank + 6.f) / 12.f, 0.f, 1.f);
gate = gate * gate * (3.f - 2.f * gate);
}
if (gate > 0.f) {
float fade = shoal > 0.55f ? 1.f
: std::sin(3.14159f * std::clamp(zcea, 0.f, 1.f));
float f = std::min(1.f, over * (0.9f + 1.4f * shoal)) * fade * gate;
r = (int)(r + (236 - r) * f);
g = (int)(g + (246 - g) * f);
b = (int)(b + (252 - b) * f);
}
}
if (shore > 0.f) {
float washPh = surf * 0.5f + 0.5f;
float wash = shore * (0.35f + 0.45f * grp) * washPh;
float fn = zceeValueNoiseF(double(x)+waterT*1.7,
double(y)+waterT*1.1, 5.5f,
w.zcacSeed ^ 0xF0AAu);
if (fn > 0.50f) {
float k = wash * std::min(1.f, (fn - 0.50f) / 0.18f);
r = (int)(r + (232 - r) * k);
g = (int)(g + (242 - g) * k);
b = (int)(b + (248 - b) * k);
}
}
if (surf > 0.52f && shoal < 0.5f) {
double age = waterT * 3. + double((h >> 12) & 1023u) / 1024.;
int64_t epoch = int64_t(age);
uint32_t sp = hash3((uint32_t)x, uint32_t(int64_t(y)+epoch),
w.zcacSeed ^ 0x5D1F7u);
if ((sp % 79u) == 0u) {
float gate = std::clamp((surf - 0.52f) / 0.06f, 0.f, 1.f);
gate = gate * gate * (3.f - 2.f * gate);
float zcea = float(age - double(epoch));
float fade = std::clamp(std::min(zcea, 1.f-zcea) / 0.12f, 0.f, 1.f);
fade = fade * fade * (3.f - 2.f * fade);
float f = gate * fade;
r += int(55.f*f); g += int(60.f*f); b += int(62.f*f);
}
}
} else {
zceeWaterglassTint(waterglass,x,y,d,.55f,r,g,b);
}
}
} else {
tintable = true;
uint32_t fam = (h >> 6) & 3u;
switch (t) {
case ',':
switch (fam) {
case 0: r = 60 + j; g = 140 + j; b = 70; break;
case 1: r = 82 + j; g = 148 + j; b = 56; break;
case 2: r = 48 + j; g = 130 + j; b = 92; break;
default: r = 92 + j; g = 138 + j; b = 78; break;
}
break;
case '"':
switch (fam) {
case 0: r = 48 + j; g = 126 + j; b = 62; break;
case 1: r = 66 + j; g = 132 + j; b = 48; break;
case 2: r = 38 + j; g = 116 + j; b = 82; break;
default: r = 74 + j; g = 122 + j; b = 66; break;
}
break;
case ';':
r = (fam & 1) ? 52 + j : 40 + j;
g = (fam & 1) ? 118 + j : 110 + j;
b = (fam & 1) ? 46 : 58;
break;
case '#':
switch (fam) {
case 0: r = 36 + j; g = 96 + j; b = 52; break;
case 1: r = 58 + j; g = 102 + j; b = 40; break;
case 2: r = 30 + j; g = 88 + j; b = 66; break;
default: r = 48 + j; g = 94 + j; b = 56; break;
}
break;
case ':': r = 66 + j; g = 150 + j; b = 96; break;
case 'T': case 'Y': case 'P':
switch (fam) {
case 0: r = 30; g = 84 + j; b = 40; break;
case 1: r = 24; g = 74 + j; b = 52; break;
case 2: r = 44; g = 92 + j; b = 36; break;
default: r = 34; g = 88 + j; b = 58; break;
}
break;
case 'm':
switch ((h >> 5) % 3u) {
case 0: r = 230 + j; g = 210; b = 185; break;
case 1: r = 195 + j; g = 160; b = 120; break;
default: r = 205; g = 70 + j; b = 55; break;
}
break;
case 'f': case '+': case '&': case '!':
zceeZcahColor(w, t, x, y, h, r, g, b);
break;
case CITY_ROAD: {
r = 34 + j / 2; g = 36 + j / 2; b = 46 + j / 2;
float wet = w.zcdf.zcdhStrength;
if (wet > 0.02f) {
r = (int)(r * (1.f - 0.30f * wet)); g = (int)(g * (1.f - 0.30f * wet));
b = (int)(b * (1.f - 0.18f * wet));
}
break;
}
case CITY_WALK: r = 78 + j; g = 76 + j; b = 84 + j; break;
case CITY_QUAY: r = 96 + j; g = 90 + j; b = 82 + j; break;
case CITY_BRIDGE:r = 112 + j; g = 106 + j; b = 116 + j; break;
case CITY_LOT: r = 62 + j; g = 57 + j; b = 50 + j; break;
case CITY_LOW: case CITY_MID: case CITY_TOWER: case CITY_GLASS: {
int storeys = std::max(0, ((int)w.height[y][x] - CITY_BASE_H) / CITY_STOREY);
uint32_t famh = hash3((uint32_t)w.height[y][x], w.zcacSeed, 0x0F00Fu);
if (t == CITY_GLASS) {
float band = 0.5f + 0.5f * std::sin((float)(x + y) * 1.9f);
r = 92 + (int)(30 * band); g = 118 + (int)(34 * band);
b = 140 + (int)(38 * band);
} else {
zceeCityRoof(famh, storeys, r, g, b);
}
r += j / 2; g += j / 2; b += j / 2;
bool edgeNW = !zceeSameBuilding(w, x, y, x - 1, y) ||
!zceeSameBuilding(w, x, y, x, y - 1);
bool edgeSE = !zceeSameBuilding(w, x, y, x + 1, y) ||
!zceeSameBuilding(w, x, y, x, y + 1);
bool edge = edgeNW || edgeSE;
if (edgeNW) { r += 24; g += 23; b += 22; }
else if (edgeSE) { r -= 18; g -= 17; b -= 16; }
uint32_t rh = hash3((uint32_t)x, (uint32_t)y, famh ^ 0x0F007u);
uint32_t kind = rh % 100u;
if (!edge) {
if (kind < 4u) { r = 118; g = 112; b = 104; }
else if (kind < 6u) { r = 96; g = 72; b = 52; }
else if (kind < 8u && storeys >= 4) { r = 150; g = 150; b = 156; }
else if (kind < 11u && storeys <= 6) { r = 62; g = 116; b = 64; }
}
break;
}
case CITY_NEON: {
switch ((h >> 7) % 5u) {
case 0: r = 236; g = 60; b = 150; break;
case 1: r = 70; g = 220; b = 226; break;
case 2: r = 255; g = 156; b = 60; break;
case 3: r = 150; g = 240; b = 110; break;
default: r = 240; g = 84; b = 80; break;
}
break;
}
case 'V': r = 46; g = 38 + j / 2; b = 40; break;
case '$': r = 220; g = 190 + j; b = 90; break;
case 'd': case 'e': case 'g': r = 105 + j; g = 70; b = 44; break;
case '^': case 'B': r = 130 + j; g = 130 + j; b = 142; break;
case 'M': r = 150 + j; g = 165 + j; b = 190; break;
case '*': r = 255; g = 120 + ((tick * 13 + (int)(h & 31)) % 80); b = 30; break;
case 'x': r = 70; g = 40; b = 36; break;
case 's': r = 205 + j; g = 185 + j; b = 130; break;
case 'c': r = 90; g = 170 + j; b = 100; break;
default:
if (zceeFrameBg() == 1) { r = g = b = 0; }
else zceeZcclZceb(w.zccl, j, x, y, w.zcacSeed, r, g, b);
break;
}
if (t == ZCAP_ZCEF) { r = 24; g = 140 + j; b = 110; }
bool accent = (t == 'f' || t == '+' || t == '&' || t == '!' || t == 'm' ||
t == '$' || t == '*' || t == 'V' || t == 'C');
if (!accent && w.zccl != CITY) {
zceeZcclGrade(w.zccl, r, g, b);
} else if (accent && w.zccl != CITY) {
int gr = r, gg2 = g, gb = b;
zceeZcclGrade(w.zccl, gr, gg2, gb);
r += (gr - r) / 5; g += (gg2 - g) / 5; b += (gb - b) / 5;
}
}
if (tintable && w.zccl == ALIEN) {
float tide = std::sin((float)x * 0.045f + (float)y * 0.031f + animT * 0.11f);
float tide2 = std::sin((float)x * 0.017f - (float)y * 0.023f - animT * 0.07f);
float shift = 0.5f + 0.5f * tide;
uint32_t fam = (h >> 6) & 3u;
switch (t) {
case ',': case '"': case ';': case ':': {
r = 26 + (int)(38.f * shift) + j;
g = 88 + (int)(52.f * (1.f - shift)) + j;
b = 96 + (int)(58.f * shift);
if (fam == 0) { r += 20; b += 18; }
break;
}
case '#': {
r = 62 + (int)(48.f * shift) + j;
g = 42 + (int)(36.f * (1.f - shift));
b = 104 + (int)(42.f * shift);
break;
}
case 'T': case 'Y': case 'P': {
r = 38 + (int)(30.f * shift);
g = 28 + (int)(72.f * (0.35f + 0.65f * (1.f - shift))) + j;
b = 92 + (int)(62.f * shift);
break;
}
case 'm': {
float pulse = 0.55f + 0.45f * std::sin(animT * 1.9f + (float)(h & 31u));
r = (int)(70.f + 120.f * pulse);
g = (int)(210.f + 40.f * pulse);
b = (int)(180.f + 60.f * pulse);
break;
}
case 'f': case '+': case '&': case '!': {
float pulse = 0.5f + 0.5f * std::sin(animT * 1.3f + (float)(h & 63u));
switch ((h >> 5) % 4u) {
case 0: r = (int)(90 + 90 * pulse); g = 250; b = 230; break;
case 1: r = 240; g = (int)(70 + 60 * pulse); b = 250; break;
case 2: r = (int)(180 + 60 * pulse); g = 255; b = 90; break;
default: r = 150; g = (int)(120 + 90 * pulse); b = 255; break;
}
break;
}
case '$': r = 250; g = 230; b = 120; break;
case 'c': r = 90; g = 230; b = 190; break;
case 'd': case 'e': case 'g':
r = 74 + (int)(20.f * tide2) + j / 2;
g = 52 + (int)(16.f * tide) + j / 2;
b = 86 + (int)(26.f * tide2);
break;
case '^': case 'B': r = 104; g = 96; b = 128; break;
case 'M': r = 150; g = 140; b = 178; break;
case 's': r = 168; g = 150; b = 190; break;
case '.': default:
if (zceeFrameBg() == 1) { r = g = b = 0; }
else {
r = 34 + (int)(14.f * tide2) + j / 2;
g = 24 + j / 2;
b = 44 + (int)(18.f * tide) + j / 2;
}
break;
}
}
float terrainShape = 1.0f;
if (tintable) {
int sgx = 0, sgy = 0;
if (x > 0 && x < W - 1) sgx = (int)w.height[y][x+1] - (int)w.height[y][x-1];
if (y > 0 && y < H - 1) sgy = (int)w.height[y+1][x] - (int)w.height[y-1][x];
float hill = 1.0f + std::max(-0.16f, std::min(0.20f, (float)(-sgx - sgy) * 0.010f));
int tall = 0;
for (int oy = -1; oy <= 1; ++oy) for (int ox = -1; ox <= 1; ++ox) {
if (!ox && !oy) continue;
int nx2 = x + ox, ny2 = y + oy;
if (nx2 < 0 || ny2 < 0 || nx2 >= W || ny2 >= H) continue;
char n = w.terrain[ny2][nx2];
if (n == 'T' || n == 'Y' || n == 'P' || n == '#') ++tall;
}
bool selfTall = (t == 'T' || t == 'Y' || t == 'P' || t == '#');
float ao = 1.0f - (selfTall ? 0.030f : 0.020f) * (float)tall;
terrainShape = hill * ao;
r = (int)(r * terrainShape); g = (int)(g * terrainShape); b = (int)(b * terrainShape);
}
auto seasonalGrade=[&](Zcdg evalZcdg,float sl,int& r,int& g,int& b){
const bool evalZcdm=liveZcdk||(evalZcdg==ZCDU&&w.zccl!=ZCDE&&w.zccl!=ZCCO);
if (tintable && w.zccl != ZCDE && w.zccl != ALIEN && w.zccl != CITY) {
bool zcat = (t == 'T' || t == 'Y' || t == 'P');
bool zcas = zcat || t == '#';
bool zcak = (t == ',' || t == '"' || t == ';' || t == ':');
if (zcas) {
uint32_t th = hash3((uint32_t)(x / 2), (uint32_t)(y / 2),
w.zcacSeed ^ 0xAC0A17u);
float own = (float)(th & 255u) / 255.f;
if (evalZcdg == ZCDT) {
float turn = std::clamp(sl * 1.5f - own * 0.45f, 0.f, 1.f);
int tr, tg, tb;
switch ((th >> 9) % 4u) {
case 0: tr = 226; tg = 178; tb = 52; break;
case 1: tr = 218; tg = 132; tb = 44; break;
case 2: tr = 176; tg = 86; tb = 40; break;
default: tr = 196; tg = 62; tb = 46; break;
}
if (w.zccl == ZCCN || w.zccl == ZCDA || w.zccl == ZCCP) {
if (!zcat) { tr = tr * 7 / 10; tg = tg * 3 / 5; tb += 12; }
tr = int(tr * terrainShape); tg = int(tg * terrainShape); tb = int(tb * terrainShape);
}
r = (int)(r + (tr - r) * turn);
g = (int)(g + (tg - g) * turn);
b = (int)(b + (tb - b) * turn);
} else if (evalZcdg == ZCDU) {
float bare = std::clamp(0.55f + 0.45f * sl, 0.f, 1.f);
int tr = 104 + (int)(26.f * own), tg = 88 + (int)(20.f * own), tb = 74;
if (w.zccl == ZCCN || w.zccl == ZCDA || w.zccl == ZCCP) {
if (zcat) { tr = 139 + int(22.f * own); tg = 108 + int(16.f * own); tb = 88; }
else { tr = 77 + int(18.f * own); tg = 91 + int(16.f * own); tb = 72 + int(8.f * own); }
tr = int(tr * terrainShape); tg = int(tg * terrainShape); tb = int(tb * terrainShape);
}
r = (int)(r + (tr - r) * bare);
g = (int)(g + (tg - g) * bare);
b = (int)(b + (tb - b) * bare);
} else if (evalZcdg == SPRING) {
float fresh = std::clamp(1.f - sl * 0.7f, 0.f, 1.f);
g = (int)(g + (200 - g) * 0.30f * fresh);
r = (int)(r + (150 - r) * 0.16f * fresh);
if (zcat && (w.zccl == ZCCN || w.zccl == ZCDA || w.zccl == ZCCP)) {
r -= 4; g -= 12; b += 5;
}
if (zcat && ((th >> 17) % 3u) == 0u) {
float zcai = std::clamp(1.3f - sl * 1.8f, 0.f, 1.f);
uint32_t ph = hash3((uint32_t)x, (uint32_t)y, 0xB105u);
if ((ph % 3u) == 0u) {
int pr = ((th >> 20) & 1u) ? 244 : 250;
int pg = ((th >> 20) & 1u) ? 196 : 232;
int pb = ((th >> 20) & 1u) ? 214 : 236;
r = (int)(r + (pr - r) * zcai);
g = (int)(g + (pg - g) * zcai);
b = (int)(b + (pb - b) * zcai);
}
}
} else if (evalZcdg == ZCDS) {
g = (int)(g * 0.94f); r = (int)(r * 1.05f);
if (zcat && (w.zccl == ZCCN || w.zccl == ZCDA || w.zccl == ZCCP)) {
r = int(r * .93f); g = int(g * .90f); b += 4;
}
}
} else if (zcak) {
uint32_t gh2 = hash3((uint32_t)(x / 3), (uint32_t)(y / 3),
w.zcacSeed ^ 0x62A55u);
float own = (float)(gh2 & 255u) / 255.f;
if (evalZcdg == ZCDT) {
float turn = std::clamp(sl * 1.3f - own * 0.35f, 0.f, 1.f) * 0.70f;
int tr = 172 + (int)(26.f * own), tg = 148 + (int)(20.f * own), tb = 84;
if (w.zccl == ZCCN || w.zccl == ZCDA || w.zccl == ZCCP) {
switch (t) {
case ',': tr = 164 + int(25.f * own); tg = 151 + int(21.f * own); tb = 73; break;
case '"': tr = 142 + int(25.f * own); tg = 135 + int(20.f * own); tb = 66; break;
case ';': tr = 111 + int(22.f * own); tg = 116 + int(18.f * own); tb = 63; break;
default: tr = 130 + int(24.f * own); tg = 149 + int(20.f * own); tb = 92; break;
}
if (w.zccl == ZCDA) { tr -= 15; tg += 3; tb += 14; }
if (w.zccl == ZCCP) { tr -= 8; tg -= 3; tb += 12; }
tr = int(tr * terrainShape); tg = int(tg * terrainShape); tb = int(tb * terrainShape);
turn *= 0.92f;
}
r = (int)(r + (tr - r) * turn);
g = (int)(g + (tg - g) * turn);
b = (int)(b + (tb - b) * turn);
} else if (evalZcdg == ZCDU) {
float zcbl = std::clamp(0.45f + 0.40f * sl, 0.f, 1.f) * 0.78f;
int tr = 134 + (int)(20.f * own), tg = 120 + (int)(16.f * own), tb = 88;
r = (int)(r + (tr - r) * zcbl);
g = (int)(g + (tg - g) * zcbl);
b = (int)(b + (tb - b) * zcbl);
} else if (evalZcdg == SPRING) {
float fresh = std::clamp(1.f - sl * 0.6f, 0.f, 1.f);
g = (int)(g + (190 - g) * 0.22f * fresh);
b = (int)(b + (110 - b) * 0.10f * fresh);
}
}
}
if (tintable) {
if (evalZcdg == ZCDT) { r += 6; g += 1; b -= 4; }
else if (evalZcdg == SPRING) { g += 7; b += 2; }
else if (evalZcdm) {
r = (int)(r * 0.90f) + 14; g = (int)(g * 0.92f) + 12; b += 22;
bool ground = (t == ',' || t == '"' || t == ';' || t == '.' ||
t == ':' || t == 's' ||
isCityPaved(t) || t == CITY_LOT);
if (ground) {
float depth = zceeFbm2(x, y, 7.0f, w.zcacSeed ^ 0x534E4F57u);
float level = 0.26f + 0.44f * sl;
float lay = std::clamp((depth - (1.f - level)) * 3.2f, 0.f, 1.f);
if (lay > 0.f) {
float sh2 = 0.82f + 0.18f * zceeValueNoise(x, y, 3.0f, 0x5D0Cu);
int sr = (int)(204.f * sh2) + 14, sg = (int)(214.f * sh2) + 16,
sb = (int)(230.f * sh2) + 18;
r = (int)(r + (sr - r) * lay);
g = (int)(g + (sg - g) * lay);
b = (int)(b + (sb - b) * lay);
}
}
if (w.zccl == CITY && isCityBuilding(t)) {
uint32_t sh = hash3((uint32_t)x, (uint32_t)y, 0x524F4F46u);
float lay = (0.10f + 0.20f * sl) *
(0.35f + 0.65f * (float)(sh & 255u) / 255.f);
r = (int)(r + (232 - r) * lay);
g = (int)(g + (238 - g) * lay);
b = (int)(b + (248 - b) * lay);
}
}
}
};
if(tintable){
if(seasonalEntry<1.f){
int pr=r,pg=g,pb=b;
seasonalGrade(previousZcdg(zcdg),1.f,pr,pg,pb);
seasonalGrade(zcdg,zcdgPos.phase,r,g,b);
r=int(pr+(r-pr)*seasonalEntry);g=int(pg+(g-pg)*seasonalEntry);b=int(pb+(b-pb)*seasonalEntry);
}else seasonalGrade(zcdg,zcdgPos.phase,r,g,b);
}
if (d > 0 && (w.zccl == ZCCW || w.zccv || w.zccl == ZCDE)) {
const ZccyZcea& M = zceeZccy(w, animT);
uint8_t m = M.cell[(size_t)y * W + x];
if (m) {
int sh2 = 7 - std::min(7, (int)d);
switch (m - 1) {
case 0:
r = 176 + sh2 * 6; g = 200 + sh2 * 5; b = 214 + sh2 * 4;
break;
case 1:
switch ((h >> 11) % 4u) {
case 0: r = 250; g = 170; b = 60; break;
case 1: r = 240; g = 210; b = 90; break;
case 2: r = 90; g = 200; b = 220; break;
default: r = 220; g = 110; b = 160; break;
}
break;
default:
r = 54 + sh2 * 3; g = 66 + sh2 * 3; b = 86 + sh2 * 3;
break;
}
}
}
const bool naturalIce=w.zccl!=ZCDE&&w.zccl!=ZCCO;
float iceZcdg=0.f;
if(naturalIce){
if(zcdg==ZCDU)iceZcdg=std::clamp(zcdgPos.phase*1.25f,0.f,1.f)*seasonalEntry;
else if(zcdg==SPRING)iceZcdg=1.f-seasonalEntry;
}
if(liveZcdk&&w.zccl!=ZCDE)
iceZcdg=std::max(iceZcdg,std::clamp(zcdgPos.phase*1.25f,0.f,1.f));
if(d>0&&iceZcdg>0.f){
float depthFactor = (d <= 2) ? 1.0f : (d <= 4 ? 0.45f : 0.10f);
float rough = 0.78f + 0.22f * zceeFbm2(x, y, 6.0f,
w.zcacSeed ^ 0x1CE1u);
float ice = iceZcdg * depthFactor * rough;
if (ice > 0.02f) {
r = (int)(r + (198 - r) * ice);
g = (int)(g + (220 - g) * ice);
b = (int)(b + (236 - b) * ice);
if (ice > 0.55f) {
float cf = zceeValueNoise(x, y, 11.0f, w.zcacSeed ^ 0xC2ACu);
float vein = std::fabs(cf - 0.5f);
if (vein < 0.028f) {
float k = (1.f - vein / 0.028f) * 0.85f;
r = (int)(r + (236 - r) * k);
g = (int)(g + (246 - g) * k);
b = (int)(b + (252 - b) * k);
}
}
}
}
float shade = 1.0f - (zceeCloudAt(w, x, y) / 255.0f) * 0.35f;
Zcdv dl = zceeFrameZcdv(tick);
float bright = shade * (0.38f + 0.62f * dl.level) * zceeFrameBrightness();
float rr = (float)r * bright * (1.f + 0.20f * dl.warm);
float gg = (float)g * bright * (1.f + 0.04f * (dl.warm > 0.f ? dl.warm : 0.f));
float bb = (float)b * bright * (1.f - 0.18f * dl.warm);
if (w.zccl != ZCDE && w.zccl != ALIEN && d == 0 && e == ' ' &&
(zcdg == ZCDT || zcdg == SPRING)) {
float br2 = zceeFrameBrightness();
const auto& motion=visualMotionAt(w,visualT);
uint32_t lh = hash3((uint32_t)(int64_t(x)-int64_t(motion.leafX)),
(uint32_t)(int64_t(y)-int64_t(motion.leafY)),
w.zcacSeed ^ (zcdg == ZCDT ? 0x1EAFu : 0xB1055u));
if ((lh % (zcdg == ZCDT ? 300u : 420u)) == 0u) {
float flutter = 0.55f + 0.45f * std::sin(animT * 3.1f + (float)(lh & 31u));
float p = flutter * br2 * (zcdg == ZCDT ? 0.85f : 0.75f) * seasonalEntry * zcdgEntryBlend(1.f-zcdgPos.phase);
if (zcdg == ZCDT) {
switch ((lh >> 7) % 3u) {
case 0: rr += 210.f * p; gg += 140.f * p; bb += 40.f * p; break;
case 1: rr += 190.f * p; gg += 80.f * p; bb += 36.f * p; break;
default: rr += 220.f * p; gg += 176.f * p; bb += 56.f * p; break;
}
} else {
rr += 240.f * p; gg += 200.f * p; bb += 215.f * p;
}
}
}
if (dl.level < 0.30f && zcdg != ZCDU && d == 0 && e == ' ' &&
(w.zccl == ZCCN || w.zccl == ZCDA || w.zccl == ZCDE)) {
uint32_t fh = hash3((uint32_t)x, (uint32_t)y, 0xF12EF1u ^ w.zcacSeed);
float p = zceeMote(fh, animT, 6.0f, 1600u, 2.0f) * zceeFrameBrightness();
rr += 200.f * p; gg += 215.f * p; bb += 90.f * p;
}
if (w.zccl == CITY) {
const float br = zceeFrameBrightness();
const float night = std::clamp(1.0f - dl.level / 0.60f, 0.0f, 1.0f);
const float fx = (float)x, fy = (float)y;
if (dl.level > 0.20f) {
int hHere = (int)w.height[y][x];
float dark = 0.f;
for (int k = 1; k <= 4; ++k) {
int nx = x - k, ny = y - k;
if (!inBounds(nx, ny)) break;
if (!isCityBuilding(w.terrain[ny][nx])) continue;
int over = (int)w.height[ny][nx] - hHere;
if (over <= 0) continue;
float reach = (float)over / (float)CITY_STOREY;
if (reach >= (float)k)
dark = std::max(dark, 0.42f * (1.f - (float)(k - 1) * 0.18f));
}
if (dark > 0.f) {
float f = dark * dl.level;
rr *= (1.f - f); gg *= (1.f - f * 0.94f); bb *= (1.f - f * 0.82f);
}
}
if (dl.warm > 0.f) {
float ww = dl.warm * br;
rr += 34.f * ww; gg += 9.f * ww; bb += 20.f * ww;
}
if (isCityBuilding(t) && night > 0.02f) {
uint32_t wh = hash3((uint32_t)x, (uint32_t)y, 0x5711DEu ^ w.zcacSeed);
float zceaSec = 50.f + (float)(wh % 120u);
uint32_t ep = (uint32_t)(animT / zceaSec + (float)(wh % 977u) * 0.0011f);
uint32_t st = hash3(wh, ep * 2654435761u, 0x1417u);
float density = (t == CITY_LOW) ? 0.26f
: (t == CITY_GLASS) ? 0.30f : 0.38f;
density *= 0.45f + 0.55f * night;
uint32_t bh = hash3((uint32_t)w.height[y][x], w.zcacSeed, 0x0CC0u);
density *= 0.20f + 1.35f * (float)(bh & 255u) / 255.f;
bool onEdge = !zceeSameBuilding(w, x, y, x - 1, y) ||
!zceeSameBuilding(w, x, y, x + 1, y) ||
!zceeSameBuilding(w, x, y, x, y - 1) ||
!zceeSameBuilding(w, x, y, x, y + 1);
density *= onEdge ? 1.6f : 0.35f;
if ((float)(st & 1023u) / 1023.f < density) {
float p = night * br;
switch ((st >> 12) % 8u) {
case 0: rr += 120.f * p; gg += 170.f * p; bb += 235.f * p; break;
case 1: rr += 235.f * p; gg += 232.f * p; bb += 215.f * p; break;
default: rr += 245.f * p; gg += 205.f * p; bb += 140.f * p; break;
}
}
}
if (night > 0.02f && (isCityPaved(t) || isCityBuilding(t) ||
t == CITY_NEON || t == CITY_LOT)) {
float glowR = 0.f, glowG = 0.f, glowB = 0.f;
for (int oy = -1; oy <= 1; ++oy) for (int ox = -1; ox <= 1; ++ox) {
int nx = x + ox, ny = y + oy;
if (!inBounds(nx, ny)) continue;
char n = w.terrain[ny][nx];
bool self = (ox == 0 && oy == 0);
float fall = self ? 1.0f : (ox && oy ? 0.28f : 0.42f);
if (n == CITY_NEON) {
uint32_t nh = hash3((uint32_t)nx, (uint32_t)ny, w.zcacSeed);
float pulse = 0.72f + 0.28f * std::sin(animT * (1.1f + (float)(nh & 7u) * 0.3f) +
(float)(nh & 63u));
if (((nh >> 9) % 7u) == 0u &&
std::sin(animT * 6.0f + (float)(nh & 31u)) > 0.93f) pulse *= 0.25f;
float a = pulse * fall * night;
switch ((nh >> 7) % 5u) {
case 0: glowR += 236.f * a; glowG += 60.f * a; glowB += 150.f * a; break;
case 1: glowR += 70.f * a; glowG += 220.f * a; glowB += 226.f * a; break;
case 2: glowR += 255.f * a; glowG += 156.f * a; glowB += 60.f * a; break;
case 3: glowR += 150.f * a; glowG += 240.f * a; glowB += 110.f * a; break;
default: glowR += 240.f * a; glowG += 84.f * a; glowB += 80.f * a; break;
}
} else if (n == CITY_WALK || n == CITY_BRIDGE) {
if ((hash3((uint32_t)nx, (uint32_t)ny, 0x1A47Fu) % 19u) == 0u) {
float a = fall * night * (0.85f + 0.15f * std::sin(animT * 0.7f + (float)nx));
glowR += 210.f * a; glowG += 160.f * a; glowB += 85.f * a;
}
}
}
rr += glowR * 0.80f * br; gg += glowG * 0.80f * br; bb += glowB * 0.80f * br;
}
if (isCityBuilding(t) && night > 0.15f &&
(int)w.height[y][x] >= CITY_BASE_H + 20 * CITY_STOREY) {
uint32_t ah = hash3((uint32_t)w.height[y][x], w.zcacSeed, 0xA71Au);
if ((hash3((uint32_t)x, (uint32_t)y, ah) % 23u) == 0u) {
float blink = std::sin(animT * 1.7f + (float)(ah & 63u));
if (blink > 0.55f) {
float p = night * br * (blink - 0.55f) / 0.45f;
rr += 235.f * p; gg += 40.f * p; bb += 30.f * p;
}
}
}
if (t == CITY_ROAD || t == CITY_BRIDGE) {
const CityTraffic& T = zceeTraffic(w, animT);
uint8_t occ = T.cell[(size_t)y * W + x];
if (occ) {
uint32_t ch = hash3((uint32_t)occ, w.zcacSeed, 0xCA25u);
bool heading = (T.dirOf[(size_t)y * W + x] == 1u);
uint32_t kind = ch % 100u;
if (night > 0.35f) {
if (kind < 4u) {
float f = std::sin(animT * 9.f + (float)(ch & 31u)) > 0.f ? 1.f : 0.25f;
rr = 60.f * br * f; gg = 110.f * br * f; bb = 255.f * br * f;
} else if (kind < 12u) {
rr = 255.f * br; gg = 196.f * br; bb = 70.f * br;
} else if (heading) {
if (kind < 56u) { rr = 255.f * br; gg = 238.f * br; bb = 200.f * br; }
else { rr = 226.f * br; gg = 238.f * br; bb = 255.f * br; }
} else {
if (kind < 60u) { rr = 240.f * br; gg = 52.f * br; bb = 40.f * br; }
else { rr = 245.f * br; gg = 120.f * br; bb = 40.f * br; }
}
} else {
switch (kind % 11u) {
case 0: rr = 232.f; gg = 236.f; bb = 240.f; break;
case 1: rr = 44.f; gg = 46.f; bb = 54.f; break;
case 2: rr = 198.f; gg = 58.f; bb = 52.f; break;
case 3: rr = 62.f; gg = 104.f; bb = 188.f; break;
case 4: rr = 246.f; gg = 202.f; bb = 58.f; break;
case 5: rr = 132.f; gg = 140.f; bb = 146.f; break;
case 6: rr = 54.f; gg = 132.f; bb = 96.f; break;
case 7: rr = 236.f; gg = 138.f; bb = 62.f; break;
case 8: rr = 88.f; gg = 176.f; bb = 186.f; break;
case 9: rr = 176.f; gg = 84.f; bb = 152.f; break;
default: rr = 214.f; gg = 208.f; bb = 190.f; break;
}
rr *= br; gg *= br; bb *= br;
}
}
}
if (d > 0 && night > 0.05f) {
float wob = 1.4f * std::sin(fy * 0.8f + animT * 1.7f);
for (int k = 2; k <= 8; k += 3) {
int sxr = (int)(fx + wob), syr = y - k;
if (!inBounds(sxr, syr)) continue;
char src = w.terrain[syr][sxr];
float a = night * br * (0.30f - 0.03f * (float)k);
if (src == CITY_NEON) {
uint32_t nh = hash3((uint32_t)sxr, (uint32_t)syr, w.zcacSeed);
switch ((nh >> 7) % 5u) {
case 0: rr += 190.f * a; gg += 50.f * a; bb += 120.f * a; break;
case 1: rr += 55.f * a; gg += 175.f * a; bb += 180.f * a; break;
case 2: rr += 205.f * a; gg += 125.f * a; bb += 50.f * a; break;
case 3: rr += 120.f * a; gg += 190.f * a; bb += 90.f * a; break;
default: rr += 190.f * a; gg += 70.f * a; bb += 65.f * a; break;
}
} else if (isCityBuilding(src)) {
uint32_t wh2 = hash3((uint32_t)sxr, (uint32_t)syr, 0x5711DEu ^ w.zcacSeed);
if ((wh2 % 5u) == 0u) {
rr += 170.f * a; gg += 145.f * a; bb += 100.f * a;
}
}
}
}
if (d > 0) {
const CityBoats& B = zceeCityBoats(w, animT);
auto hull = [&](float bx, float by, float dx2, float dy2, float len,
float wid) {
float px = fx - bx, py = fy - by;
float along = px * dx2 + py * dy2;
float across = -px * dy2 + py * dx2;
return (along * along) / (len * len) + (across * across) / (wid * wid);
};
if (B.ferryUp) {
float q = hull(B.ferX, B.ferY, B.ferDx, B.ferDy, 2.6f, 1.15f);
if (q < 1.f) {
rr = 232.f * br; gg = 234.f * br; bb = 238.f * br;
if (q < 0.28f && night > 0.3f) {
rr = 255.f * br; gg = 226.f * br; bb = 160.f * br;
}
} else if (q < 2.6f) {
float px = fx - B.ferX, py = fy - B.ferY;
float along = px * B.ferDx + py * B.ferDy;
if (along < 0.f) {
uint32_t fh = hash3((uint32_t)x, (uint32_t)y,
(uint32_t)(animT * 5.f) * 2654435761u);
if ((fh % 3u) == 0u) {
rr = rr * 0.4f + 205.f * br * 0.6f;
gg = gg * 0.4f + 225.f * br * 0.6f;
bb = bb * 0.4f + 240.f * br * 0.6f;
}
}
}
if (night > 0.35f) {
float px = fx - B.ferX, py = fy - B.ferY;
float across = -px * B.ferDy + py * B.ferDx;
float along = px * B.ferDx + py * B.ferDy;
if (along > 1.6f && along < 3.0f && std::fabs(across) > 0.6f &&
std::fabs(across) < 1.8f) {
if (across > 0.f) { rr = 60.f * br; gg = 240.f * br; bb = 90.f * br; }
else { rr = 245.f * br; gg = 50.f * br; bb = 50.f * br; }
}
}
}
if (B.shipUp) {
float q = hull(B.shpX, B.shpY, B.shpDx, B.shpDy, 6.5f, 1.9f);
if (q < 1.f) {
float px = fx - B.shpX, py = fy - B.shpY;
float along = px * B.shpDx + py * B.shpDy;
if (along > 2.0f) {
uint32_t ch = hash3((uint32_t)x, (uint32_t)y, w.zcacSeed ^ 0xC0A7u);
switch (ch % 4u) {
case 0: rr = 170.f * br; gg = 55.f * br; bb = 48.f * br; break;
case 1: rr = 45.f * br; gg = 95.f * br; bb = 150.f * br; break;
case 2: rr = 60.f * br; gg = 130.f * br; bb = 90.f * br; break;
default: rr = 190.f * br; gg = 150.f * br; bb = 60.f * br; break;
}
} else {
rr = 48.f * br; gg = 52.f * br; bb = 62.f * br;
if (night > 0.3f && along < -3.5f) {
rr = 250.f * br; gg = 220.f * br; bb = 160.f * br;
}
}
}
}
for (int i = 0; i < B.mooredN; ++i) {
float dxm = fx - B.mooX[i], dym = fy - B.mooY[i];
if (dxm * dxm + dym * dym * 2.2f < 1.6f) {
rr = 208.f * br; gg = 206.f * br; bb = 196.f * br;
if (night > 0.4f && ((hash3((uint32_t)i, 0x11u, w.zcacSeed) & 1u) == 0u)) {
rr = 250.f * br; gg = 210.f * br; bb = 120.f * br;
}
}
}
}
}
if (w.zccl == ZCCP && dl.level < 0.25f) {
float aph = (float)x * 0.05f + (float)y * 0.02f;
float a1 = std::sin(aph + animT * 0.50f); a1 = a1 > 0.f ? a1 * a1 : 0.f;
float a2 = std::sin(aph * 0.7f - animT * 0.33f + 2.1f);
a2 = a2 > 0.f ? a2 * a2 : 0.f;
float br = zceeFrameBrightness();
rr += 14.f * a2 * br;
gg += (26.f * a1 + 10.f * a2) * br;
bb += (16.f * a1 + 22.f * a2) * br;
}
if (w.zccl == ZCCO && dl.level < 0.25f) {
float br = zceeFrameBrightness();
uint32_t st = hash3((uint32_t)x, (uint32_t)y, 0xDE5E27u ^ w.zcacSeed);
{
float p = zceeMote(st, animT, 5.0f, 1900u, 3.0f) * br;
rr += 175.f * p; gg += 190.f * p; bb += 220.f * p;
}
uint32_t sep = (uint32_t)(animT / 40.0f);
uint32_t se = hash3(sep, 0x57A2u, w.zcacSeed);
float t0 = (float)sep * 40.0f + (float)(se % 860u) / 25.0f;
float tt = animT - t0;
if (tt > 0.f && tt < 1.2f) {
float px = (float)((se >> 8) & 127u) / 127.f * (float)W + tt * 90.f;
float py = (float)((se >> 16) & 63u) / 63.f * (float)H * 0.5f + tt * 38.f;
float ddx = (float)x - px, ddy = (float)y - py;
float dist2 = ddx * ddx + ddy * ddy;
if (dist2 < 2.5f) { rr += 230.f * br; gg += 235.f * br; bb += 240.f * br; }
else {
float back = (ddx * -90.f + ddy * -38.f) / 97.7f;
if (back > 0.f && back < 7.f && dist2 - back * back < 1.8f) {
float fade = (1.f - back / 7.f) * 0.8f * br;
rr += 200.f * fade; gg += 205.f * fade; bb += 215.f * fade;
}
}
}
}
if (w.zccl == ALIEN) {
const float br = zceeFrameBrightness();
const float dark = std::clamp(1.0f - dl.level, 0.0f, 1.0f);
if (e == ' ' && d == 0) {
float emit = 0.f;
switch (t) {
case 'f': case '+': case '&': case '!': emit = 0.85f; break;
case 'm': emit = 0.70f; break;
case 'T': case 'Y': case 'P': emit = 0.18f; break;
case '#': emit = 0.10f; break;
case ',': case '"': case ';': case ':': emit = 0.04f; break;
default: break;
}
if (emit > 0.f) {
float pulse = 0.62f + 0.38f * std::sin(animT * 1.5f + (float)(h & 63u));
float p = emit * pulse * (0.25f + 0.75f * dark) * br;
rr += (float)r * p * 0.55f; gg += (float)g * p * 0.55f; bb += (float)b * p * 0.55f;
}
}
if (d > 0) {
float vio = 0.5f + 0.5f * std::sin((float)x * 0.03f - (float)y * 0.02f + animT * 0.09f);
float nr = rr * 0.72f + bb * 0.30f * vio + 18.f * vio;
float ng = gg * 0.94f + 16.f * (1.f - vio);
float nb = bb * 0.88f + gg * 0.16f;
rr = nr; gg = ng; bb = nb;
}
{
float band = std::sin(((float)x + (float)y) * 0.06f - animT * 0.55f);
if (band > 0.92f) {
float p = (band - 0.92f) / 0.08f * 0.22f * br;
rr += 40.f * p; gg += 150.f * p; bb += 130.f * p;
}
}
const AlienHead& A = zceeAlienHead(w, animT);
if (A.up && A.rise > 0.01f) {
const float fxx = (float)x, fyy = (float)y;
float bx0 = std::min(A.cx, A.handX) - A.rx * 2.6f;
float bx1 = std::max(A.cx, A.handX) + A.rx * 2.6f;
float by0 = A.cy - A.ry * 1.8f;
float by1 = std::max(A.cy + A.ry * 3.4f, A.handY + A.rx * 1.2f);
if (fxx > bx0 && fxx < bx1 && fyy > by0 && fyy < by1) {
auto ellipse = [&](float cx2, float cy2, float rx2, float ry2, float rot) {
float dx2 = fxx - cx2, dy2 = fyy - cy2;
float c = std::cos(rot), s2 = std::sin(rot);
float a2 = dx2 * c + dy2 * s2, b2 = -dx2 * s2 + dy2 * c;
return (a2 * a2) / (rx2 * rx2) + (b2 * b2) / (ry2 * ry2);
};
auto capsule = [&](float x0, float y0, float x1, float y1, float rad) {
float vx = x1 - x0, vy = y1 - y0;
float len2 = vx * vx + vy * vy;
float tt = (len2 > 0.f) ? ((fxx - x0) * vx + (fyy - y0) * vy) / len2 : 0.f;
tt = std::clamp(tt, 0.f, 1.f);
float px2 = x0 + vx * tt - fxx, py2 = y0 + vy * tt - fyy;
return (px2 * px2 + py2 * py2) / (rad * rad);
};
float ct = std::cos(A.tilt), st = std::sin(A.tilt);
float hx = (fxx - A.cx) * ct + (fyy - A.cy) * st;
float hy = -(fxx - A.cx) * st + (fyy - A.cy) * ct;
float v = hy / A.ry;
float taper = 1.f - 0.62f * std::max(0.f, v);
float u = hx / (A.rx * std::max(0.18f, taper));
float dHead = u * u + v * v;
float shX = A.cx - (float)A.side * A.rx * 0.85f;
float shY = A.cy + A.ry * 1.30f;
float dBody = ellipse(shX, shY, A.rx * 1.75f, A.ry * 1.15f,
(float)-A.side * 0.35f);
float dNeck = capsule(A.cx, A.cy + A.ry * 0.72f, shX, shY, A.rx * 0.30f);
float elbowX = (shX + A.handX) * 0.5f + (float)A.side * A.rx * 0.30f;
float elbowY = (shY + A.handY) * 0.5f + A.ry * 0.55f;
float dArm = std::min(capsule(shX, shY, elbowX, elbowY, A.rx * 0.24f),
capsule(elbowX, elbowY, A.handX, A.handY, A.rx * 0.19f));
float inwX = (float)W * 0.5f - A.handX, inwY = (float)H * 0.5f - A.handY;
float inwL = std::sqrt(inwX * inwX + inwY * inwY);
if (inwL > 0.001f) { inwX /= inwL; inwY /= inwL; }
float tanX = -inwY, tanY = inwX;
float dHand = ellipse(A.handX, A.handY, A.rx * 0.34f, A.rx * 0.26f, 0.f);
for (int fgr = 0; fgr < 4; ++fgr) {
float off = ((float)fgr - 1.5f) * A.rx * 0.17f;
float bxf = A.handX + tanX * off, byf = A.handY + tanY * off;
float tipLen = A.rx * (0.52f - 0.06f * std::fabs((float)fgr - 1.5f));
float txf = bxf + inwX * tipLen, tyf = byf + inwY * tipLen;
dHand = std::min(dHand, capsule(bxf, byf, txf, tyf, A.rx * 0.072f));
}
(void)dBody; (void)dNeck; (void)dArm; (void)dHand;
float dAny = dHead;
if (dAny >= 1.f && dAny < 2.0f) {
float haze = (1.f - (dAny - 1.f) / 1.0f) * 0.32f * A.rise;
rr = rr * (1.f - haze) + 26.f * haze;
gg = gg * (1.f - haze) + 30.f * haze;
bb = bb * (1.f - haze) + 44.f * haze;
}
if (dAny < 1.f) {
float rim = std::max(0.f, (dAny - 0.70f) / 0.30f);
float bR = 12.f + 42.f * rim, bG = 14.f + 50.f * rim, bB = 22.f + 70.f * rim;
rr = rr * (1.f - A.rise) + bR * A.rise;
gg = gg * (1.f - A.rise) + bG * A.rise;
bb = bb * (1.f - A.rise) + bB * A.rise;
}
if (dHead < 1.2f) {
for (int sd = -1; sd <= 1; sd += 2) {
float ex = (0.44f * (float)sd + A.gaze * 0.10f) * A.rx;
float ey = -0.10f * A.ry;
float dx2 = hx - ex, dy2 = hy - ey;
float sl = 0.42f * (float)sd;
float rxq = dx2 * std::cos(sl) - dy2 * std::sin(sl);
float ryq = dx2 * std::sin(sl) + dy2 * std::cos(sl);
float exr = A.rx * 0.30f, eyr = A.ry * 0.13f * A.blink;
float q = (rxq * rxq) / (exr * exr) + (ryq * ryq) / (eyr * eyr);
if (q < 1.f) {
float core = 1.f - q;
float pulse = 0.72f + 0.28f * std::sin(animT * 2.1f);
float p = A.rise * pulse * br * (0.35f + 0.65f * core);
rr = rr * (1.f - p) + 120.f * p;
gg = gg * (1.f - p) + 246.f * p;
bb = bb * (1.f - p) + 238.f * p;
if (q < 0.22f) { rr += 60.f * p; gg += 20.f * p; bb += 40.f * p; }
}
}
}
}
}
}
if (w.zccl == ALIEN && dl.level < 0.35f && d == 0) {
uint32_t yy = (uint32_t)((float)y + animT * 1.4f);
uint32_t sp2 = hash3((uint32_t)x, yy, 0xA11E17u ^ w.zcacSeed);
if ((sp2 % 1500u) == 0u) {
float p = (0.55f + 0.45f * std::sin(animT * 1.6f + (float)(sp2 & 63u))) *
zceeFrameBrightness();
if (sp2 & 64u) { rr += 90.f * p; gg += 200.f * p; bb += 210.f * p; }
else { rr += 200.f * p; gg += 80.f * p; bb += 220.f * p; }
}
}
if (dl.level > 0.85f) {
float br = zceeFrameBrightness();
if ((w.zccl == ZCCN || w.zccl == ZCDE) && d == 0 && e == ' ' &&
zcdg != ZCDU) {
uint32_t bh = hash3((uint32_t)x, (uint32_t)y, 0xB77E12u ^ w.zcacSeed);
float p = zceeMote(bh, animT, 5.0f, 3200u, 3.5f) * br;
if (p > 0.f) {
if (w.zccl == ZCCN) {
switch ((bh >> 8) % 3u) {
case 0: rr += 190.f * p; gg += 190.f * p; bb += 180.f * p; break;
case 1: rr += 205.f * p; gg += 175.f * p; bb += 60.f * p; break;
default: rr += 215.f * p; gg += 120.f * p; bb += 45.f * p; break;
}
} else {
switch ((bh >> 8) % 3u) {
case 0: rr += 65.f * p; gg += 160.f * p; bb += 210.f * p; break;
case 1: rr += 205.f * p; gg += 65.f * p; bb += 150.f * p; break;
default: rr += 205.f * p; gg += 180.f * p; bb += 50.f * p; break;
}
}
}
}
if (w.zccl == ZCDA && d == 0) {
bool nearWater = (x > 0 && w.water[y][x-1] > 0) ||
(x < W-1 && w.water[y][x+1] > 0) ||
(y > 0 && w.water[y-1][x] > 0) ||
(y < H-1 && w.water[y+1][x] > 0);
if (nearWater) {
uint32_t dh = hash3((uint32_t)x, (uint32_t)y, 0xD2A60Fu ^ w.zcacSeed);
float p = zceeMote(dh, animT, 3.0f, 2400u, 5.0f) * br;
rr += 60.f * p; gg += 205.f * p; bb += 195.f * p;
}
}
if (w.zccl == ZCCO && d == 0) {
float twSpan = (float)W * 1.4f;
uint32_t twe = (uint32_t)(animT / 45.f);
uint32_t twh = hash3(twe, 0x70B1Eu, w.zcacSeed);
float age = animT - (float)twe * 45.f;
if ((twh % 2u) == 0u && age < 34.f) {
float wx3 = (w.wind.dx == 0 && w.wind.dy == 0) ? 1.f : (float)w.wind.dx;
float wy3 = (float)w.wind.dy * 0.4f;
float n = std::sqrt(wx3 * wx3 + wy3 * wy3);
float sx0 = ((twh >> 8) & 1023u) / 1023.f * (float)W;
float sy0 = ((twh >> 18) & 1023u) / 1023.f * (float)H;
float px2 = sx0 + wx3 / n * (age * twSpan / 34.f - twSpan * 0.5f);
float py2 = sy0 + wy3 / n * (age * twSpan / 34.f - twSpan * 0.5f) -
2.2f * std::fabs(std::sin(age * 2.2f));
px2 = px2 - std::floor(px2 / (float)W) * (float)W;
float ddx2 = (float)x - px2;
if (ddx2 > (float)W * 0.5f) ddx2 -= (float)W;
if (ddx2 < -(float)W * 0.5f) ddx2 += (float)W;
float ddy2 = (float)y - py2;
if (ddx2 * ddx2 + ddy2 * ddy2 < 1.2f) {
rr = 185.f * br; gg = 155.f * br; bb = 105.f * br;
}
}
uint32_t dde = (uint32_t)(animT / 90.f);
uint32_t ddh = hash3(dde, 0xD05Eu, w.zcacSeed);
float dage = animT - (float)dde * 90.f;
if ((ddh % 3u) == 0u && dage < 20.f) {
float dxc = ((ddh >> 6) & 1023u) / 1023.f * (float)W * 0.7f + (float)W * 0.15f +
6.f * std::sin(dage * 0.7f);
float dyc = ((ddh >> 16) & 1023u) / 1023.f * (float)H * 0.7f + (float)H * 0.15f +
6.f * std::cos(dage * 0.5f);
float ex = (float)x - dxc, ey = (float)y - dyc;
float dist2 = ex * ex + ey * ey;
if (dist2 < 6.5f) {
float swirl = std::sin(std::atan2(ey, ex) * 3.f + animT * 8.f -
std::sqrt(dist2) * 1.8f);
float f = (1.f - dist2 / 6.5f) * (0.5f + 0.5f * swirl) * 0.5f * br;
rr += 120.f * f; gg += 105.f * f; bb += 75.f * f;
}
}
}
if (w.zccl == ZCCO && dl.level > 0.95f) {
float sh2 = std::sin((float)y * 0.35f + (float)x * 0.07f + animT * 1.6f) *
std::sin((float)x * 0.22f - animT * 1.1f);
float amp = 3.2f * br;
rr += sh2 * amp; gg += sh2 * amp * 0.9f; bb += sh2 * amp * 0.7f;
}
if (w.zccl == ZCCP && d == 0) {
uint32_t gh = hash3((uint32_t)x, (uint32_t)y, 0x911770u ^ w.zcacSeed);
float p = zceeMote(gh, animT, 2.5f, 3600u, 5.0f) * br;
p = p * p;
rr += 200.f * p; gg += 205.f * p; bb += 215.f * p;
}
if (w.zccl == ALIEN && d == 0) {
uint32_t ph2 = hash3((uint32_t)x, (uint32_t)y, 0xA71E20u ^ w.zcacSeed);
float p = zceeMote(ph2, animT, 7.0f, 3000u, 1.0f) * br;
if (p > 0.f) {
float base = animT * 1.3f + (float)(ph2 & 63u);
rr += (60.f + 60.f * std::sin(base)) * p;
gg += (60.f + 60.f * std::sin(base + 2.09f)) * p;
bb += (60.f + 60.f * std::sin(base + 4.19f)) * p;
}
}
}
if (hasOpenZccx(w)) {
ZceeCast& C = zceeCast(animT);
float br = zceeFrameBrightness();
float fx = (float)x, fy = (float)y;
if (C.zcbvUp) {
for (int i = 0; i < 6; i += 2) {
float dxs = fx - C.zcbwX[i], dys = fy - C.zcbwY[i];
if (dxs * dxs + dys * dys < (i == 0 ? 2.2f : 1.4f)) {
rr = 26.f * br; gg = 62.f * br; bb = 52.f * br;
if (i == 0 && dl.level < 0.35f) {
rr = 200.f * br; gg = 40.f * br; bb = 30.f * br;
}
}
}
}
if (C.zcbsUp) {
float dxw = fx - C.zcbsX, dyw = fy - C.zcbsY;
if ((dxw * dxw) / 9.f + (dyw * dyw) / 2.8f < 1.f) {
rr = 42.f * br; gg = 52.f * br; bb = 74.f * br;
}
if (C.zcbsAge < 4.f) {
float sx2 = fx - C.zcbsX, sy2 = fy - (C.zcbsY - 2.6f);
if (sx2 * sx2 + sy2 * sy2 < 1.2f) {
float fd = (1.f - C.zcbsAge / 4.f) * br;
rr = 215.f * fd + rr * (1.f - fd);
gg = 228.f * fd + gg * (1.f - fd);
bb = 240.f * fd + bb * (1.f - fd);
}
}
}
if (C.shipUp && d > 0) {
float dxs = fx - C.shipX, dys = fy - C.shipY;
if (dxs * dxs + dys * dys < 2.4f) {
rr = 108.f * br; gg = 76.f * br; bb = 48.f * br;
}
float sailX = C.shipX - std::sin(C.shipAng) * 1.5f;
float sailY = C.shipY + std::cos(C.shipAng) * 1.5f;
float dxl = fx - sailX, dyl = fy - sailY;
if (dxl * dxl + dyl * dyl < 1.1f) {
if (dl.level > 0.35f) {
rr = 232.f * br; gg = 232.f * br; bb = 226.f * br;
} else {
float p = (0.75f + 0.25f * std::sin(animT * 2.3f)) * br;
rr = 255.f * p; gg = 185.f * p; bb = 90.f * p;
}
}
}
if (C.pirateUp && d > 0) {
float dxp = fx - C.pirX, dyp = fy - C.pirY;
if (dxp * dxp + dyp * dyp < 2.4f) {
rr = 38.f * br; gg = 34.f * br; bb = 36.f * br;
}
float sailX = C.pirX - std::sin(C.pirAng) * 1.5f;
float sailY = C.pirY + std::cos(C.pirAng) * 1.5f;
float dxl = fx - sailX, dyl = fy - sailY;
if (dxl * dxl + dyl * dyl < 1.1f) {
if (dl.level > 0.35f) {
rr = 72.f * br; gg = 66.f * br; bb = 78.f * br;
} else {
rr = 30.f * br; gg = 28.f * br; bb = 34.f * br;
}
}
float pnX = sailX - std::sin(C.pirAng) * 1.4f;
float pnY = sailY + std::cos(C.pirAng) * 1.4f;
float dxn = fx - pnX, dyn = fy - pnY;
if (dxn * dxn + dyn * dyn < 0.5f) {
rr = 190.f * br; gg = 35.f * br; bb = 30.f * br;
}
}
if (dl.level > 0.5f) {
for (int i = 0; i < 3; ++i) {
float dxb = fx - C.zcbmX[i], dyb = fy - C.zcbmY[i];
if (dxb * dxb + dyb * dyb < 0.9f) {
float flap = 0.75f + 0.25f * std::sin(animT * 7.f + (float)i * 2.1f);
rr = 238.f * flap * br; gg = 240.f * flap * br; bb = 244.f * flap * br;
}
}
}
}
if (w.ventX >= 0) {
float br = zceeFrameBrightness();
float vdx = (float)x - (float)w.ventX, vdy = (float)y - (float)w.ventY;
float vd2 = vdx * vdx + vdy * vdy;
bool erupting = (w.eruptEnd > tick);
if (!erupting && vd2 < 3.5f) {
float breathe = 0.5f + 0.5f * std::sin(animT * 0.8f);
float glow = (0.25f + 0.45f * (1.f - dl.level)) * breathe *
(1.f - vd2 / 3.5f) * br;
rr += 160.f * glow; gg += 55.f * glow; bb += 15.f * glow;
}
if (erupting) {
float fury = std::min(1.f, (float)(w.eruptEnd - tick) / 120.f);
if (vd2 < 9.f) {
float f = (1.f - vd2 / 9.f) * (0.65f + 0.35f * std::sin(animT * 7.f)) * br;
rr += 255.f * f * fury; gg += 130.f * f * fury; bb += 25.f * f * fury;
}
if (vd2 < 240.f && d == 0) {
float wdot = vdx * (float)w.wind.dx + vdy * (float)w.wind.dy;
uint32_t eh = hash3((uint32_t)x, (uint32_t)y, 0xE38E5u ^ w.zcacSeed);
float em = zceeMote(eh, animT, 2.2f, wdot > 0.f ? 240u : 700u, 6.f);
em *= fury * br;
rr += 230.f * em; gg += 120.f * em; bb += 25.f * em;
if (wdot > 0.f) {
float haze = std::min(1.f, wdot / 16.f) * (1.f - vd2 / 240.f) * 0.35f * fury;
rr = rr * (1.f - haze) + 70.f * haze * br;
gg = gg * (1.f - haze) + 66.f * haze * br;
bb = bb * (1.f - haze) + 68.f * haze * br;
}
}
}
}
if (w.zcdf.state == ZCDN && (hash3((uint32_t)tick, 99u, 7u) % 19u) == 0u) {
rr = rr * 1.5f + 70.f; gg = gg * 1.5f + 70.f; bb = bb * 1.4f + 60.f;
}
zceeHarmonise(rr, gg, bb,
zceeFrameHarmony() * (w.zccl == ALIEN ? 0.33f : 1.0f),
d > 0 ? 0.0f : 1.0f);
{
float lift = zceeFrameLift();
if (lift > 1.001f) {
auto& cachedLift=zceeCachedLift();
auto* lut=zceeLiftLut();
if (cachedLift != lift) {
cachedLift = lift;
for (int i = 0; i < 256; ++i)
lut[i] = 255.f * (1.f - std::pow(1.f - (float)i / 255.f, lift));
}
rr = lut[clampU8((int)rr)];
gg = lut[clampU8((int)gg)];
bb = lut[clampU8((int)bb)];
}
}
float ck = zceeFrameContrast();
if (ck > 1.0f) return zceeHighContrast(rr,gg,bb,ck);
if (ck != 1.0f) {
rr = zceeContrast(rr,ck);
gg = zceeContrast(gg,ck);
bb = zceeContrast(bb,ck);
}
return ZceeRGB{clampU8((int)rr), clampU8((int)gg), clampU8((int)bb)};
}
struct ZceeCacheState {
ZceeCast cast;
ZceeSkyCast skyCast;
ZceeSkyField skyField;
std::vector<float> skyScratch;
CityHarbour harbour[2];
int harbourNext=0;
CityBoats boats;
CityTraffic traffic[2];
int trafficNext=0;
ZccyZcea zccy[2];
int zccyNext=0;
AlienHead alien;
float cachedLift=-1.f;
float liftLut[256]{};
ZceeContrastMap contrastMap;
void prepare(){
for(auto& grid:skyField.d) grid.reserve((size_t)W*H);
skyScratch.reserve((size_t)((W+1)/2+1)*((H+1)/2+1));
for(auto& city:traffic){
city.cars.reserve((size_t)std::max(8,(W*H)/620));
city.cell.reserve((size_t)W*H);city.dirOf.reserve((size_t)W*H);
}
for(auto& zccw:zccy){
zccw.shoals.reserve((size_t)std::max(4,(W*H)/1500));
zccw.cell.reserve((size_t)W*H);
}
}
};
inline ZceeCacheState zceeDefaultCache;
inline thread_local ZceeCacheState* zceeBoundCache=&zceeDefaultCache;
class ZceeCacheScope {
public:
explicit ZceeCacheScope(ZceeCacheState& state) noexcept
: before_(zceeBoundCache){zceeBoundCache=&state;}
~ZceeCacheScope(){zceeBoundCache=before_;}
ZceeCacheScope(const ZceeCacheScope&)=delete;
ZceeCacheScope& operator=(const ZceeCacheScope&)=delete;
private: ZceeCacheState* before_;
};
inline ZceeCast& zceeCachedCast(){return zceeBoundCache->cast;}
inline ZceeSkyCast& zceeCachedSkyCast(){return zceeBoundCache->skyCast;}
inline ZceeSkyField& zceeCachedSkyField(){return zceeBoundCache->skyField;}
inline std::vector<float>& zceeSkyScratch(){return zceeBoundCache->skyScratch;}
inline CityHarbour* zceeHarbourSlots(){return zceeBoundCache->harbour;}
inline int& zceeHarbourNext(){return zceeBoundCache->harbourNext;}
inline CityBoats& zceeCachedBoats(){return zceeBoundCache->boats;}
inline CityTraffic* zceeTrafficSlots(){return zceeBoundCache->traffic;}
inline int& zceeTrafficNext(){return zceeBoundCache->trafficNext;}
inline ZccyZcea* zceeZccySlots(){return zceeBoundCache->zccy;}
inline int& zceeZccyNext(){return zceeBoundCache->zccyNext;}
inline AlienHead& zceeCachedAlien(){return zceeBoundCache->alien;}
inline float& zceeCachedLift(){return zceeBoundCache->cachedLift;}
inline float* zceeLiftLut(){return zceeBoundCache->liftLut;}
inline ZceeContrastMap& zceeCachedContrastMap(){return zceeBoundCache->contrastMap;}
#if !defined(ZCAB_PICO_FRAME_INPUTS)
#undef zceeFrameBrightness
#undef zceeFrameContrast
#undef zceeFrameLift
#undef zceeFrameHarmony
#undef zceeFrameSwell
#undef zceeFrameBg
#undef zceeFrameZcdv
#undef zceeFrameZcdg
#undef zceeFrameLiveZcdk
#endif
}
namespace zcaa {
#include <ctime>
static inline float smooth1(float cur,float tgt,float s){
float a=std::clamp(s,0.0f,0.98f);
return cur*a + tgt*(1.0f-a);
}
void applyModMatrix(){
g_cc11Expr=1.0f; g_cc74Bright=0.5f; g_pan01=0.5f;
for(int v=0; v<NUM_VOICES; ++v) g_porta01[v]=0.0f;
for(int i=0;i<MOD_SLOTS;++i) g_modCC01[i]=-1.0f;
for(int i=0;i<MOD_SLOTS;++i){
auto& mm=g_modMap[i];
if(!mm.enabled || mm.dest==DEST_NONE) continue;
int src=std::clamp(mm.src,0,MOD_N-1);
float x=g_modVal[src];
float target=x*mm.amt;
mm.state=smooth1(mm.state,target,mm.smooth);
float v=mm.state;
switch(mm.dest){
case DEST_CC11_EXPR: g_cc11Expr=std::clamp(1.0f+0.7f*v,0.0f,1.0f); break;
case DEST_CC74_BRIGHT: g_cc74Bright=std::clamp(0.5f+0.5f*v,0.0f,1.0f); break;
case DEST_PAN: g_pan01=std::clamp(0.5f+0.5f*v,0.0f,1.0f); break;
case DEST_PORTA_V0: g_porta01[0]=std::clamp(0.5f+0.5f*v,0.0f,1.0f); break;
case DEST_PORTA_V1: g_porta01[1]=std::clamp(0.5f+0.5f*v,0.0f,1.0f); break;
case DEST_PORTA_V2: g_porta01[2]=std::clamp(0.5f+0.5f*v,0.0f,1.0f); break;
case DEST_MIDI_CC: g_modCC01[i]=std::clamp(0.5f+0.5f*v,0.0f,1.0f); break;
default: break;
}
}
}
static void applyRippleChaos(Zcac& w, Rng& r, int tick);
static int countNeighborsWater(const Water& w, int x, int y) {
int n = 0;
for (int dy=-1; dy<=1; ++dy) for (int dx=-1; dx<=1; ++dx) {
if (dx==0 && dy==0) continue;
int nx=x+dx, ny=y+dy;
if (inBounds(nx,ny) && w[ny][nx]>0) n++;
}
return n;
}
static std::time_t localNow(std::tm& lt) {
std::time_t now=std::time(nullptr);
thread_local std::time_t last{};
thread_local std::tm cached{};
thread_local bool ready=false;
if(!ready||last!=now){
#ifdef _WIN32
localtime_s(&cached,&now);
#else
localtime_r(&now,&cached);
#endif
last=now;ready=true;
}
lt=cached;return now;
}
static bool leapYear(int y){return y%4==0&&(y%100!=0||y%400==0);}
static int daysInMonth(int y,int m){
constexpr int days[]={31,28,31,30,31,30,31,31,30,31,30,31};
return days[m]+(m==1&&leapYear(y)?1:0);
}
static int64_t daysAtYearStart(int y){
auto leaps=[](int64_t v){return v/4-v/100+v/400;};
return int64_t(y-1970)*365+leaps(y-1)-leaps(1969);
}
ZcdgPosition calendarZcdgPosition(const std::tm& lt,int mode){
int y=lt.tm_year+1900,m=std::clamp(lt.tm_mon,0,11);
int day=std::clamp(lt.tm_mday,1,daysInMonth(y,m));
float dayPhase=std::clamp((float(lt.tm_hour)*3600.f+float(lt.tm_min)*60.f+
float(lt.tm_sec))/86400.f,0.f,1.f);
if(mode==1){
int64_t n=daysAtYearStart(y)+day-1;
for(int i=0;i<m;++i)n+=daysInMonth(y,i);
return {Zcdg((n%4+4)%4),dayPhase};
}
Zcdg s=(m==11||m<=1)?ZCDU:m<=4?SPRING:m<=7?ZCDS:ZCDT;
int into=(m==11)?0:((m+1)%3);
return {s,(float(into)+(float(day-1)+dayPhase)/float(daysInMonth(y,m)))/3.f};
}
ZcdgPosition zcdgPositionAt(int tick){
if(g_zcdgMode==1||g_zcdgMode==2){
std::tm lt{};const std::time_t now=localNow(lt);
thread_local std::time_t last{};
thread_local int mode=-1;
thread_local ZcdgPosition cached{};
if(mode!=g_zcdgMode||last!=now){
cached=calendarZcdgPosition(lt,g_zcdgMode);last=now;mode=g_zcdgMode;
}
return cached;
}
return {Zcdg((tick/ZCDG_TICKS)%4),float(tick%ZCDG_TICKS)/float(ZCDG_TICKS)};
}
Zcdg zcdgAt(int tick){return zcdgPositionAt(tick).zcdg;}
float zcdgLerp(int tick){return zcdgPositionAt(tick).phase;}
bool nightish(int tick) { return zcdvNow(tick).level < 0.35f; }
Zcdv zcdvNow(int tick) {
float hour;
if(g_zcdwMode==2){
std::tm lt{};localNow(lt);
hour=float(lt.tm_hour)+float(lt.tm_min)/60.f+float(lt.tm_sec)/3600.f;
} else if (g_zcdwMode == 1) {
const int cycle = DAY_TICKS * 8;
hour = 9.0f + 24.0f * (float)(tick % cycle) / (float)cycle;
if (hour >= 24.0f) hour -= 24.0f;
} else {
return {1.0f, 0.0f};
}
return zcdvForHour(hour);
}
Zcdv zcdvForHour(float hour){
if(hour<0.f||hour>=24.f){hour=std::fmod(hour,24.f);if(hour<0.f)hour+=24.f;}
auto smooth = [](float x) {
x = x < 0.f ? 0.f : (x > 1.f ? 1.f : x);
return x * x * (3.f - 2.f * x);
};
Zcdv d;
if (hour < 5.f) d.level = 0.f;
else if (hour < 8.f) d.level = smooth((hour - 5.f) / 3.f);
else if (hour < 18.f) d.level = 1.f;
else if (hour < 22.f) d.level = 1.f - smooth((hour - 18.f) / 4.f);
else d.level = 0.f;
if (hour >= 5.f && hour < 8.5f)
d.warm = 0.8f * (1.f - std::fabs((hour - 6.75f) / 1.75f));
else if (hour >= 17.5f && hour < 22.f)
d.warm = 1.0f * (1.f - std::fabs((hour - 19.75f) / 2.25f));
else if(hour<5.f)
d.warm=-.6f*(1.f-smooth(hour-4.f));
else if(hour>=22.f)
d.warm=-.6f*smooth(hour-22.f);
return d;
}
int displayBgMode() {
static thread_local int cached = 0;
static thread_local std::chrono::steady_clock::time_point lastRead{};
auto now = std::chrono::steady_clock::now();
if (now - lastRead < std::chrono::seconds(1)) return cached;
lastRead = now;
const char* home = std::getenv(S(78));
if (!home) return cached;
std::string path = std::string(home) + S(79);
cached = 0;
if (FILE* f = std::fopen(path.c_str(), S(80))) {
int c = std::fgetc(f);
if (c == 'o' || c == 'O') cached = 1;
std::fclose(f);
}
return cached;
}
const LiveZcdf& liveZcdfNow() {
static thread_local LiveZcdf cached;
static thread_local std::chrono::steady_clock::time_point lastRead{};
auto now = std::chrono::steady_clock::now();
if (now - lastRead < std::chrono::seconds(60)) return cached;
lastRead = now;
const char* home = std::getenv(S(78));
if (!home) return cached;
std::string path = std::string(home) + S(81);
FILE* f = std::fopen(path.c_str(), S(80));
if (!f) { cached.valid = false; return cached; }
LiveZcdf lw;
char key[32]; float val;
while (std::fscanf(f, S(82), key, &val) == 2) {
if (!std::strcmp(key, S(83))) lw.code = (int)val;
else if (!std::strcmp(key, S(84))) lw.cloud = (int)val;
else if (!std::strcmp(key, S(85))) lw.windspeed = val;
else if (!std::strcmp(key, S(86))) lw.winddir = (int)val;
else if (!std::strcmp(key, S(87))) lw.temp = val;
else if (!std::strcmp(key, S(88))) lw.ts = (long)val;
}
std::fclose(f);
lw.valid = (std::time(nullptr) - lw.ts) < 7200;
lw.zcdl = (lw.code >= 71 && lw.code <= 77) || lw.code == 85 || lw.code == 86;
cached = lw;
return cached;
}
float displayContrast() {
static thread_local float cached = 1.0f;
static thread_local std::chrono::steady_clock::time_point lastRead{};
auto now = std::chrono::steady_clock::now();
if (now - lastRead < std::chrono::seconds(1)) return cached;
lastRead = now;
const char* home = std::getenv(S(78));
if (!home) return cached;
std::string path = std::string(home) + S(89);
if (FILE* f = std::fopen(path.c_str(), S(80))) {
float v = 1.0f;
if (std::fscanf(f, S(90), &v) == 1) cached = std::clamp(v, 0.5f, 1.8f);
std::fclose(f);
} else {
cached = 1.0f;
}
return cached;
}
float displaySwell() {
static thread_local float cached = 0.30f;
static thread_local std::chrono::steady_clock::time_point lastRead{};
auto now = std::chrono::steady_clock::now();
if (now - lastRead < std::chrono::seconds(1)) return cached;
lastRead = now;
const char* home = std::getenv(S(78));
if (!home) return cached;
std::string path = std::string(home) + S(91);
cached = 0.30f;
if (FILE* f = std::fopen(path.c_str(), S(80))) {
float v = 0.30f;
if (std::fscanf(f, S(90), &v) == 1) cached = std::clamp(v, 0.f, 1.f);
std::fclose(f);
}
return cached;
}
bool skyFlyerUp(const SkyFlyer& f, float seconds, float* age, uint32_t* h) {
uint32_t ep = (uint32_t)(seconds / f.period);
uint32_t hh = hash3(ep, f.s1, f.s2);
float a = seconds - (float)ep * f.period;
if (age) *age = a;
if (h) *h = hh;
return ((hh % f.modv) == f.modr) && a < f.dwell;
}
float skyTraffic01(float seconds) {
struct Entry { const SkyFlyer* f; float weight; };
static const Entry kAll[] = {
{&SKY_ZCBY, 1.00f}, {&SKY_ZCCC, 0.85f}, {&SKY_UFO, 0.80f},
{&SKY_RIDER, 0.55f}, {&SKY_ZCCE, 0.65f}, {&SKY_BANNER, 0.45f},
{&SKY_CHOPPER, 0.95f}, {&SKY_AIRSHIP, 0.70f},
};
float sum = 0.f;
for (const Entry& e : kAll) {
float age = 0.f;
if (!skyFlyerUp(*e.f, seconds, &age, nullptr)) continue;
float p = std::clamp(age / e.f->dwell, 0.f, 1.f);
sum += e.weight * std::sin(3.14159f * p);
}
return clamp01(sum);
}
float displayHarmony() {
static thread_local float cached = 1.00f;
static thread_local std::chrono::steady_clock::time_point lastRead{};
auto now = std::chrono::steady_clock::now();
if (now - lastRead < std::chrono::seconds(1)) return cached;
lastRead = now;
const char* home = std::getenv(S(78));
if (!home) return cached;
std::string path = std::string(home) + S(92);
cached = 1.00f;
if (FILE* f = std::fopen(path.c_str(), S(80))) {
float v = 1.00f;
if (std::fscanf(f, S(90), &v) == 1) cached = std::clamp(v, 0.f, 1.f);
std::fclose(f);
}
return cached;
}
float zcaaSeconds() {
static auto t0 = std::chrono::steady_clock::now();
return std::chrono::duration<float>(std::chrono::steady_clock::now() - t0)
.count();
}
float alienApparition01(const Zcac& w, float seconds) {
uint32_t ep = (uint32_t)(seconds / ALIEN_APPARITION_EPOCH);
uint32_t hh = hash3(ep, w.zcacSeed, 0x8EAD5u);
if ((hh % ALIEN_APPARITION_ODDS) != 0u) return 0.f;
float age = seconds - (float)ep * ALIEN_APPARITION_EPOCH;
if (age >= ALIEN_APPARITION_DWELL) return 0.f;
float rise;
if (age < 5.f) rise = age / 5.f;
else if (age < ALIEN_APPARITION_DWELL - 6.f) rise = 1.f;
else rise = std::max(0.f, (ALIEN_APPARITION_DWELL - age) / 6.f);
return rise * rise * (3.f - 2.f * rise);
}
float displayLift() {
static thread_local float cached = 1.0f;
static thread_local std::chrono::steady_clock::time_point lastRead{};
auto now = std::chrono::steady_clock::now();
if (now - lastRead < std::chrono::seconds(1)) return cached;
lastRead = now;
const char* home = std::getenv(S(78));
if (!home) return cached;
std::string path = std::string(home) + S(93);
cached = 1.0f;
if (FILE* f = std::fopen(path.c_str(), S(80))) {
float v = 1.0f;
if (std::fscanf(f, S(90), &v) == 1 && v > 1.0f) cached = std::min(v, 3.0f);
std::fclose(f);
}
return cached;
}
PanelGeom displayPanel() {
static thread_local PanelGeom cached;
static thread_local std::chrono::steady_clock::time_point lastRead{};
auto now = std::chrono::steady_clock::now();
if (now - lastRead < std::chrono::seconds(1)) return cached;
lastRead = now;
const char* home = std::getenv(S(78));
if (!home) return cached;
std::string path = std::string(home) + S(94);
PanelGeom pg;
if (FILE* f = std::fopen(path.c_str(), S(80))) {
int d = 0, x = 0, y = 0;
int n = std::fscanf(f, S(95), &d, &x, &y);
if (n >= 1 && d > 0) pg.diameter = std::clamp(d, 8, 4096);
if (n >= 2) pg.offX = std::clamp(x, -4096, 4096);
if (n >= 3) pg.offY = std::clamp(y, -4096, 4096);
std::fclose(f);
}
cached = pg;
return cached;
}
float displayBrightness() {
static thread_local float cached = 1.0f;
static thread_local std::chrono::steady_clock::time_point lastRead{};
auto now = std::chrono::steady_clock::now();
if (now - lastRead < std::chrono::seconds(1)) return cached;
lastRead = now;
const char* home = std::getenv(S(78));
if (!home) return cached;
std::string path = std::string(home) + S(93);
if (FILE* f = std::fopen(path.c_str(), S(80))) {
float v = 1.0f;
if (std::fscanf(f, S(90), &v) == 1)
cached = std::clamp(v, 0.05f, 1.0f);
std::fclose(f);
} else {
cached = 1.0f;
}
return cached;
}
const char* zcdfName(ZcdfState state) {
switch (state) {
case CLEAR: return S(96);
case ZCDP: return S(97);
case ZCDH: return S(98);
case ZCDN: return S(99);
}
return S(96);
}
const char* zcdgName(Zcdg zcdg) {
switch (zcdg) {
case SPRING: return S(100);
case ZCDS: return S(101);
case ZCDT: return S(102);
case ZCDU: return S(103);
}
return S(100);
}
const char* zcadName(uint8_t s){
switch(s){
case ZCAE_ZCCK: return S(104);
case ZCAE_ZCCG: return S(105);
case ZCAE_ZCCJ: return S(106);
case ZCAE_ENGINEER: return S(107);
case ZCAE_ZCCF: return S(108);
case ZCAE_ZCCH:return S(109);
case ZCAE_MYSTIC: return S(110);
case ZCAE_ZCCI: return S(111);
}
return S(112);
}
static inline uint8_t pickZcclZcad(Zccl b, Rng& r){
float u = r.u01();
switch(b){
case ZCDA:
if(u<0.18f) return ZCAE_ZCCG;
if(u<0.32f) return ZCAE_ZCCJ;
if(u<0.44f) return ZCAE_ZCCF;
if(u<0.56f) return ZCAE_ENGINEER;
if(u<0.70f) return ZCAE_MYSTIC;
if(u<0.82f) return ZCAE_ZCCI;
return ZCAE_ZCCK;
case ZCCO:
if(u<0.22f) return ZCAE_ENGINEER;
if(u<0.40f) return ZCAE_ZCCI;
if(u<0.54f) return ZCAE_ZCCH;
if(u<0.68f) return ZCAE_MYSTIC;
if(u<0.80f) return ZCAE_ZCCF;
return ZCAE_ZCCK;
case ZCDE:
if(u<0.22f) return ZCAE_ZCCJ;
if(u<0.40f) return ZCAE_ZCCF;
if(u<0.54f) return ZCAE_ENGINEER;
if(u<0.68f) return ZCAE_ZCCI;
if(u<0.80f) return ZCAE_MYSTIC;
return ZCAE_ZCCK;
case ZCCP:
if(u<0.20f) return ZCAE_ZCCH;
if(u<0.38f) return ZCAE_MYSTIC;
if(u<0.54f) return ZCAE_ENGINEER;
if(u<0.68f) return ZCAE_ZCCI;
if(u<0.80f) return ZCAE_ZCCJ;
return ZCAE_ZCCK;
case ALIEN:
if(u<0.25f) return ZCAE_MYSTIC;
if(u<0.45f) return ZCAE_ZCCI;
if(u<0.60f) return ZCAE_ZCCF;
if(u<0.74f) return ZCAE_ENGINEER;
if(u<0.86f) return ZCAE_ZCCJ;
return ZCAE_ZCCK;
case ZCCW:
if(u<0.32f) return ZCAE_ZCCJ;
if(u<0.50f) return ZCAE_MYSTIC;
if(u<0.64f) return ZCAE_ZCCH;
if(u<0.78f) return ZCAE_ZCCF;
if(u<0.88f) return ZCAE_ZCCG;
return ZCAE_ZCCK;
case CITY:
if(u<0.30f) return ZCAE_ZCCJ;
if(u<0.50f) return ZCAE_ZCCI;
if(u<0.66f) return ZCAE_ZCCF;
if(u<0.80f) return ZCAE_ENGINEER;
if(u<0.90f) return ZCAE_ZCCH;
return ZCAE_ZCCK;
case ZCCN:
default:
if(u<0.18f) return ZCAE_ZCCJ;
if(u<0.32f) return ZCAE_ENGINEER;
if(u<0.44f) return ZCAE_ZCCI;
if(u<0.56f) return ZCAE_MYSTIC;
if(u<0.68f) return ZCAE_ZCCH;
if(u<0.78f) return ZCAE_ZCCF;
return ZCAE_ZCCK;
}
}
static inline char zcadDisplayZcef(uint8_t zcae, Zccl , int tick, bool legendA, bool legendB){
int ph = (tick/5)&1;
if(legendA) return (char)(ph? 'Y' : 'y');
if(legendB) return (char)(ph? 'Z' : 'z');
uint8_t s = (uint8_t)(zcae % ZCAE_COUNT);
return (char)(0x80u + (uint8_t)(s*2u + (uint8_t)ph));
}
const char* zcclName(Zccl b) {
switch (b) {
case ZCCN: return S(113);
case ZCDA:return S(114);
case ZCCP: return S(115);
case ALIEN: return S(116);
case ZCDE: return S(117);
case ZCCO: return S(118);
case CITY: return S(119);
case ZCCW: return S(120);
case SKY: return S(121);
}
return S(113);
}
ZcclWeights lerpZcclWeights(const ZcclWeights& a, const ZcclWeights& b, float t){
ZcclWeights o;
o.zcdbDensity = a.zcdbDensity + (b.zcdbDensity - a.zcdbDensity) * t;
o.stoneChance = a.stoneChance + (b.stoneChance - a.stoneChance) * t;
o.zcanChance = a.zcanChance + (b.zcanChance - a.zcanChance) * t;
o.zcamChance = a.zcamChance + (b.zcamChance - a.zcamChance) * t;
o.zcahChance = a.zcahChance + (b.zcahChance - a.zcahChance) * t;
o.bigZcahChance = a.bigZcahChance + (b.bigZcahChance - a.bigZcahChance) * t;
o.zcaqChance = a.zcaqChance + (b.zcaqChance - a.zcaqChance) * t;
o.zcavChance = a.zcavChance + (b.zcavChance - a.zcavChance) * t;
o.growRate = a.growRate + (b.growRate - a.growRate) * t;
o.zcaiRate = a.zcaiRate + (b.zcaiRate - a.zcaiRate) * t;
o.fireRate = a.fireRate + (b.fireRate - a.fireRate) * t;
o.alienRate = a.alienRate + (b.alienRate - a.alienRate) * t;
return o;
}
ZcclWeights weightsFor(Zccl b) {
switch (b) {
case ZCCN:
return {0.35f, 1.0f, 0.55f, 0.85f, 0.55f, 0.55f, 1.0f, 0.90f, 1.0f, 0.85f, 0.90f, 0.70f};
case ZCDA:
return {1.70f, 0.7f, 1.55f, 1.05f, 0.95f, 0.90f, 0.85f, 1.15f, 1.0f, 1.15f, 0.80f, 0.70f};
case ZCCP:
return {0.18f, 1.85f, 0.35f, 0.45f, 0.35f, 0.35f, 0.60f, 0.55f, 0.70f, 0.55f, 1.05f, 0.80f};
case ALIEN:
return {1.05f, 1.0f, 0.90f, 0.90f, 1.25f, 1.35f, 1.05f, 1.15f, 1.05f, 1.45f, 0.85f, 1.60f};
case ZCDE:
return {1.30f, 0.6f, 1.35f, 1.25f, 1.35f, 1.15f, 1.20f, 1.05f, 1.15f, 1.45f, 0.75f, 1.00f};
case ZCCO:
return {0.05f, 1.10f, 0.05f, 0.10f, 0.10f, 0.10f, 0.20f, 0.10f, 0.35f, 0.15f, 1.45f, 0.40f};
case CITY:
return {0.30f, 0.30f, 0.25f, 0.35f, 0.45f, 0.30f, 0.55f, 0.25f, 0.60f, 0.70f, 0.30f, 0.35f};
case ZCCW:
return {0.10f, 0.90f, 0.30f, 0.30f, 0.55f, 0.40f, 0.45f, 0.20f, 0.70f, 0.90f, 0.10f, 0.45f};
case SKY:
return {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
}
return weightsFor(ZCCN);
}
void updateModPool(Zcac& w, int tick, int viewW, int viewH){
int x0=g_camX, y0=g_camY;
int x1=std::min(W, g_camX+viewW);
int y1=std::min(H, g_camY+viewH);
int waterC=0, zcafC=0, overC=0;
int agentsV=0, panicC=0;
float stressSum=0, zcbdSum=0, zcbhSum=0, fatSum=0, healthSum=0;
float speedSum=0;
int stressHi=0;
int shellHi=0, shellN=0;
int swarmN=0;
int zccfN=0;
int engineerN=0;
int mysticN=0;
int trickN=0;
int packN=0;
int sx = std::max(1, (x1-x0)/64);
int sy = std::max(1, (y1-y0)/36);
int samp=0;
for(int y=y0; y<y1; y+=sy){
for(int x=x0; x<x1; x+=sx){
++samp;
if (w.water[y][x]>0) ++waterC;
if (isZcbgZcaf(w.terrain[y][x])) ++zcafC;
if (w.overlay[y][x] != ' ') ++overC;
}
}
float waterFrac = (samp>0)? (float)waterC/samp : 0.f;
float zcafFrac = (samp>0)? (float)zcafC/samp : 0.f;
float overFrac = (samp>0)? (float)overC/samp : 0.f;
for (auto &a: w.agents){
if (a.x<x0 || a.x>=x1 || a.y<y0 || a.y>=y1) continue;
agentsV++;
stressSum += a.stress;
zcbdSum += a.zcbd;
zcbhSum += a.zcbh;
fatSum += a.fatigue;
healthSum += a.health;
if (a.stress > 0.75f) stressHi++;
if (a.flags & 1) panicC++;
float sp = 0.0f;
if (a.intent==INTENT_FLEE) sp = 1.0f;
else if (a.intent==INTENT_DRINK || a.intent==INTENT_ZCBF || a.intent==INTENT_ZCBC) sp = 0.7f;
else sp = 0.35f;
sp *= (1.0f - 0.65f*a.fatigue);
speedSum += sp;
switch(a.zcad){
case ZCAE_ZCCG: shellN++; if (a.stress>0.70f) shellHi++; break;
case ZCAE_ZCCJ: swarmN++; break;
case ZCAE_ZCCF: zccfN++; break;
case ZCAE_ENGINEER: engineerN++; break;
case ZCAE_MYSTIC: mysticN++; break;
case ZCAE_ZCCI: trickN++; break;
case ZCAE_ZCCH: packN++; break;
default: break;
}
}
float invA = (agentsV>0)? (1.0f/agentsV) : 0.f;
float stressMean = stressSum*invA;
float zcbdMean = zcbdSum*invA;
float zcbhMean = zcbhSum*invA;
float fatMean = fatSum*invA;
float healthMean = healthSum*invA;
float agentSpeed = speedSum*invA;
int zcba=0, zcbb=0;
for (auto &a: w.agents){
if (a.x<x0 || a.x>=x1 || a.y<y0 || a.y>=y1) continue;
if (isZcay(a.zcef)) zcba++; else zcbb++;
}
float zcazPressure = (zcbb>0)? (float)zcba/(float)zcbb : (zcba? 4.f:0.f);
float rippleE=0.f;
for (auto &rp: g_ripples){
float cx=float(rp.cx), cy=float(rp.cy);
float vx=float((x0+x1)*0.5f), vy=float((y0+y1)*0.5f);
float dx=cx-vx, dy=cy-vy;
float dist = std::sqrt(dx*dx+dy*dy);
rippleE += (rp.amp) * std::exp(-dist/40.0f) * (1.0f - std::min(1.0f, rp.t/3.0f));
}
rippleE = std::min(3.0f, rippleE);
auto& prevWater=zcabCore().prevWater;
auto& prevZcaf=zcabCore().prevZcaf;
auto& prevStress=zcabCore().prevStress;
auto& prevZcbd=zcabCore().prevZcbd;
auto& prevZcbh=zcabCore().prevZcbh;
auto& prevFat=zcabCore().prevFat;
auto& prevHealth=zcabCore().prevHealth;
auto& prevPanic=zcabCore().prevPanic;
float waterFlux = std::fabs(waterFrac - prevWater);
float zcafFlux = std::fabs(zcafFrac - prevZcaf);
float stressFlux= std::fabs(stressMean - prevStress);
float zcbdFlux= std::fabs(zcbdMean - prevZcbd);
float zcbhFlux= std::fabs(zcbhMean - prevZcbh);
float fatFlux = std::fabs(fatMean - prevFat);
float healthFlux= std::fabs(healthMean - prevHealth);
float panicFlux = std::fabs((float)panicC*invA - prevPanic);
prevWater=waterFrac; prevZcaf=zcafFrac; prevStress=stressMean; prevZcbd=zcbdMean; prevZcbh=zcbhMean; prevFat=fatMean; prevHealth=healthMean; prevPanic=(float)panicC*invA;
auto clamp01f=[](float v){ return v<0.f?0.f:(v>1.f?1.f:v); };
g_modVal[0]=clamp01f(waterFrac);
g_modVal[1]=clamp01f(zcafFrac);
g_modVal[2]=clamp01f(overFrac);
g_modVal[3]=clamp01f((float)agentsV/60.f);
g_modVal[4]=clamp01f(agentSpeed);
g_modVal[5]=clamp01f(stressMean);
g_modVal[6]=clamp01f((float)stressHi/ std::max(1.f,(float)agentsV));
g_modVal[7]=clamp01f((float)panicC/ std::max(1.f,(float)agentsV));
g_modVal[8]=clamp01f(zcbdMean);
g_modVal[9]=clamp01f(zcbhMean);
g_modVal[10]=clamp01f(fatMean);
g_modVal[11]=clamp01f(healthMean);
g_modVal[12]=clamp01f(std::min(2.0f,zcazPressure)/2.0f);
g_modVal[13]=clamp01f(zcafFlux*3.0f);
g_modVal[14]=clamp01f(stressFlux*3.0f);
g_modVal[15]=clamp01f(rippleE/3.0f);
float windMag = std::sqrt((float)w.wind.dx*w.wind.dx + (float)w.wind.dy*w.wind.dy) * (float)w.wind.strength/8.0f;
g_modVal[16]=clamp01f(windMag);
g_modVal[17]=clamp01f(zcdgLerp(tick));
g_modVal[18]=clamp01f(w.cloudOpacity);
g_modVal[19]=clamp01f((float)w.zcdf.state/4.0f);
g_modVal[20]=clamp01f((shellN>0)? (float)shellHi/shellN : 0.f);
g_modVal[21]=clamp01f((float)swarmN/50.f * (1.0f - agentSpeed));
g_modVal[22]=clamp01f((float)zccfN/40.f * (0.3f + stressMean));
g_modVal[23]=clamp01f((float)engineerN/40.f * (0.2f + waterFrac));
g_modVal[24]=clamp01f((float)mysticN/40.f * (0.5f + overFrac));
g_modVal[25]=clamp01f((float)trickN/40.f * (0.5f + rippleE/3.0f));
g_modVal[26]=clamp01f((float)packN/40.f * (0.4f + zcazPressure*0.25f));
g_modVal[27]=clamp01f(zcafFlux*4.0f);
g_modVal[28]=clamp01f(waterFlux*4.0f);
g_modVal[29]=clamp01f(stressFlux*4.0f);
g_modVal[30]=clamp01f(zcbdFlux*4.0f);
g_modVal[31]=clamp01f(zcbhFlux*4.0f);
g_modVal[32]=clamp01f(fatFlux*4.0f);
g_modVal[33]=clamp01f(healthFlux*4.0f);
g_modVal[34]=clamp01f(panicFlux*4.0f);
float o0 = (g_modVal[20]*g_modVal[15]);
float o1 = (g_modVal[12]* (1.0f-g_modVal[1]));
float o2 = (g_modVal[8]*g_modVal[9]);
float o3 = std::fabs(g_modVal[16]-g_modVal[19]);
float o4 = g_modVal[21] * (0.3f + g_modVal[2]);
float o5 = g_modVal[5] * (0.5f + g_modVal[28]);
float o6 = g_modVal[11] * (1.0f - g_modVal[10]);
float o7 = g_modVal[24] * (0.2f + g_modVal[17]);
float o8 = g_modVal[25] * (0.2f + g_modVal[4]);
float o9 = (g_modVal[0]+g_modVal[1])*0.5f;
float o10= std::fabs(g_modVal[0]-g_modVal[1]);
float o11= g_modVal[7] * (0.3f + g_modVal[12]);
float o12= g_modVal[18] * (0.2f + g_modVal[2]);
float o13= g_modVal[13] * (0.2f + g_modVal[29]);
float o14= (float)((tick/37)%11)/10.0f;
float odd[15]={o0,o1,o2,o3,o4,o5,o6,o7,o8,o9,o10,o11,o12,o13,o14};
auto& prev=zcabCore().prevMod;
for(int i=0;i<15;++i) g_modVal[35+i]=clamp01f(odd[i]);
{
Zcdv dl = zcdvNow(tick);
g_modVal[50] = clamp01f(dl.level);
g_modVal[51] = clamp01f(std::max(0.f, dl.warm));
g_modVal[52] = clamp01f(w.zcdf.zcdhStrength);
g_modVal[53] = clamp01f(0.6f * g_modVal[16] + 0.4f * w.zcdf.zcdhStrength);
g_modVal[54] = (w.ventX >= 0 && w.eruptEnd > tick)
? clamp01f((float)(w.eruptEnd - tick) / 120.f)
: 0.f;
const LiveZcdf& lw = liveZcdfNow();
g_modVal[55] = lw.valid ? clamp01f((lw.temp + 10.f) / 45.f) : 0.5f;
g_modVal[56] = lw.valid ? clamp01f(lw.windspeed / 40.f) : g_modVal[16];
g_modVal[57] = (lw.valid && lw.zcdl) ? 1.f : 0.f;
}
{
Zcdv dl = zcdvNow(tick);
int built = 0, streets = 0, neon = 0, deep = 0, zccs = 0, emissive = 0;
long storeys = 0;
for (int y = 0; y < H; ++y) {
const std::string& row = w.terrain[y];
for (int x = 0; x < W; ++x) {
char c = row[x];
if (isCityBuilding(c)) {
++built;
storeys += std::max(0, ((int)w.height[y][x] - CITY_BASE_H) / CITY_STOREY);
} else if (c == CITY_ROAD || c == CITY_BRIDGE) {
++streets;
} else if (c == CITY_NEON) {
++neon;
} else if (c == 'C') {
++zccs;
}
if (w.water[y][x] >= 4) ++deep;
if (w.zccl == ALIEN &&
(c == 'f' || c == '+' || c == '&' || c == '!' || c == 'm')) ++emissive;
}
}
const float area = (float)(W * H);
g_modVal[58] = clamp01f((float)built / area * 3.2f);
g_modVal[59] = built ? clamp01f((float)storeys / (float)built / 26.f) : 0.f;
g_modVal[60] = clamp01f((float)neon / area * 26.f) *
clamp01f(1.f - dl.level / 0.6f);
g_modVal[61] = clamp01f((float)streets / area * 4.5f);
{
float d = dl.level;
float rush = 1.f - std::fabs(d - 0.5f) * 2.f;
g_modVal[62] = clamp01f(rush * (streets ? 1.f : 0.f));
}
{
float secs = zcaaSeconds();
float boats = 0.f;
if (w.zccl == CITY && streets) {
boats = 0.45f;
uint32_t ep = (uint32_t)(secs / 200.f);
uint32_t hh2 = hash3(ep, w.zcacSeed, 0x5417u);
float age = secs - (float)ep * 200.f;
if ((hh2 % 3u) == 0u && age < 150.f) boats += 0.55f;
}
g_modVal[63] = clamp01f(boats);
}
g_modVal[64] = clamp01f((float)deep / area);
g_modVal[65] = clamp01f((float)zccs / area * 30.f);
g_modVal[66] = (w.zccl == ALIEN)
? clamp01f(alienApparition01(w, zcaaSeconds()))
: 0.f;
g_modVal[67] = clamp01f((float)emissive / area * 18.f) *
clamp01f(0.25f + 0.75f * (1.f - dl.level));
g_modVal[68] = (w.zccl == SKY) ? clamp01f(skyTraffic01(zcaaSeconds())) : 0.f;
g_modVal[69] = (w.zccl == SKY)
? clamp01f((1.f - w.zcdf.zcdhStrength) *
(0.35f + 0.65f * dl.level) *
(0.55f + 0.45f * clamp01f(
(float)w.wind.strength / 3.f)))
: 0.f;
}
for(int i=0;i<MOD_N;++i){
float v = g_modVal[i]*2.0f - 1.0f;
float dv = v - prev[i];
prev[i] = v;
float sp = v + 0.85f*dv + ((float)((tick + i*131) % 97) / 96.0f - 0.5f) * 0.06f;
g_modVal[i] = clamp11f(sp);
}
}
static inline uint32_t zcclSalt(Zccl b) {
switch (b) {
case ZCCN: return 0xA17C3u;
case ZCDA: return 0x55D1Bu;
case ZCCP: return 0xC0FFEu;
case ZCCO: return 0xD3A5Eu;
case ZCDE: return 0x7A0F1u;
case ALIEN: return 0xA11E1u;
case CITY: return 0xC17F0u;
case ZCCW: return 0x0CEA1u;
case SKY: return 0x5C1E5u;
default: return 0xBEEFu;
}
}
static inline uint32_t zcadSeed2(const Zcac& w, int x, int y) {
return hash3((uint32_t)x, (uint32_t)y, w.zcacSeed ^ zcclSalt(w.zccl));
}
int zcadVariant2(const Zcac& w, int x, int y, int n) {
if (n <= 1) return 0;
return (int)(zcadSeed2(w,x,y) % (uint32_t)n);
}
char waterFlowZcef(const Zcac& w, int x, int y, int tick) {
uint8_t d0 = w.water[y][x];
if (!d0) return '.';
int d = std::min<int>(7, d0);
int bestDx = 0, bestDy = 0;
int here = (int)w.height[y][x] + (int)w.water[y][x]*8;
int bestDrop = 0;
for (int dy=-1; dy<=1; ++dy) for (int dx=-1; dx<=1; ++dx) {
if (!dx && !dy) continue;
int nx=x+dx, ny=y+dy;
if (!inBounds(nx,ny)) continue;
int there = (int)w.height[ny][nx] + (int)w.water[ny][nx]*8;
int drop = here - there;
if (drop > bestDrop) { bestDrop = drop; bestDx = dx; bestDy = dy; }
}
if (bestDrop < 2) return (char)('0' + d);
int cat = 0;
if (bestDx != 0 && bestDy != 0) cat = 2;
else if (bestDy != 0) cat = 1;
int base = (cat==0 ? 0x01 : (cat==1 ? 0x08 : 0x0F));
int phase = ((tick/6) + x + y) & 1;
if (d >= 4 && phase) d = std::max(1, d-1);
return (char)(base + (d-1));
}
bool isWaterVisualZcef(unsigned char c) {
if (c >= (unsigned char)'1' && c <= (unsigned char)'7') return true;
if (c == (unsigned char)'0') return true;
if (c == (unsigned char)FOAM_ZCEF) return true;
if (c < 0x20u && c != 0u) return true;
return false;
}
bool isZcaq(char c) { return c=='T' || c=='Y' || c=='P'; }
bool isZcau(char c) {
return (c==','||c=='"'||c=='#'||c=='m'||c=='f'||c=='+'||c=='&'||c==';'||c==':'||c=='$'||c=='!'||isZcaq(c));
}
static inline bool blocksEntity(char terrain, uint8_t waterDepth) {
if (waterDepth > 0) return true;
if (terrain == '*' || terrain == 'B' || terrain == 'M' || terrain == '^' || terrain=='X' || terrain=='c') return true;
return false;
}
static float zcclCloudMean(Zccl b) {
float base = (b==ZCDA) ? 110.f : (b==ZCCP ? 80.f : 95.f);
if (b==ALIEN) base = 105.f;
if (b==ZCDE) base = 92.f;
return base;
}
static float zcclCloudOpacity(Zccl b) {
return b==ZCDE ? .40f : b==ZCCO ? .35f : b==ALIEN ? .75f : 1.f;
}
static float zcclCloudBias(Zccl b) {
return b==ZCDE ? 35.f : b==ZCCO ? 25.f : 0.f;
}
void initClouds(Clouds& c, Rng& r, Zccl b) {
float base = zcclCloudMean(b);
for (int y=0; y<CH; ++y) for (int x=0; x<CW; ++x) {
float n = r.u01();
int v = int(base + (n-0.5f)*120.f);
c.field[y*CW + x] = clampU8(v);
}
c.offX = r.u01() * CW;
c.offY = r.u01() * CH;
c.display = c.field;
c.displayOffX = c.offX;
c.displayOffY = c.offY;
c.displayVx = c.displayVy = 0.f;
}
void startZcclMorph(Zcac& w) {
w.targetZccl = Zccl((int(w.zccl) + 1) % ZCCL_COUNT);
w.zcclMorphActive = true;
w.zcclMorphT = 0.f;
w.bwFrom = w.bw;
w.bwTo = weightsFor(w.targetZccl);
w.cloudFromMean = w.cloudClimateMean;
w.cloudFromOpacity = w.cloudOpacity;
w.cloudFromBias = w.cloudBias;
w.zccl = w.targetZccl;
w.zcclFadeDir = 0;
w.zcclFade = 0.f;
}
void advanceZcclMorph(Zcac& w) {
if (!w.zcclMorphActive) return;
w.zcclMorphT = std::min(1.f, w.zcclMorphT + 1.f/42.f);
if (w.zcclMorphT > 1.f - 0.00001f) w.zcclMorphT = 1.f;
float t = w.zcclMorphT;
t = t*t*(3.f-2.f*t);
auto blend = [t](float a,float b){return a+(b-a)*t;};
w.bw = lerpZcclWeights(w.bwFrom,w.bwTo,t);
const float density = blend(w.cloudFromMean,zcclCloudMean(w.targetZccl));
const int delta = int(std::lround(density))-int(std::lround(w.cloudClimateMean));
if (delta) for (auto& c : w.clouds.field) c=clampU8(int(c)+delta);
w.cloudClimateMean = density;
w.cloudBias = blend(w.cloudFromBias,zcclCloudBias(w.targetZccl));
if (g_zcdfMode != 1 || !liveZcdfNow().valid)
w.cloudOpacity = blend(w.cloudFromOpacity,zcclCloudOpacity(w.targetZccl));
if (w.zcclMorphT >= 1.f) {
w.zcclMorphActive = false;
w.bw = w.bwTo;
}
}
static void blurClouds(Clouds& c) {
std::vector<uint8_t> tmp = c.field;
for (int y=0; y<CH; ++y) for (int x=0; x<CW; ++x) {
int acc=0, cnt=0;
for (int dy=-1; dy<=1; ++dy) for (int dx=-1; dx<=1; ++dx) {
int nx = (x+dx+CW)%CW, ny=(y+dy+CH)%CH;
acc += tmp[ny*CW+nx];
cnt++;
}
c.field[y*CW+x] = (uint8_t)(acc/cnt);
}
}
static void zcdyClouds(Clouds& c, Rng& r, const Wind& w, const Zcdf& we, int tick) {
float speed = 0.010f + 0.008f * (float)w.strength;
if (we.state == ZCDN) speed *= 1.6f;
c.offX += speed * (float)w.dx;
c.offY += speed * (float)w.dy;
if (c.offX < 0) {
c.offX += CW;
}
if (c.offX >= CW) {
c.offX -= CW;
}
if (c.offY < 0) {
c.offY += CH;
}
if (c.offY >= CH) {
c.offY -= CH;
}
if (tick % 9 == 0) {
for (int i=0; i< (CW*CH)/18; ++i) {
int x = r.i(0, CW-1), y = r.i(0, CH-1);
int idx = y*CW+x;
int v = (int)c.field[idx] + r.i(-6, 6);
if (we.state == ZCDP) v += 3;
if (we.state == CLEAR) v -= 2;
if (we.state == ZCDH) v += 4;
if (we.state == ZCDN) v += 6;
c.field[idx] = clampU8(v);
}
}
if (tick % 23 == 0) blurClouds(c);
if (!c.display.empty()) {
for (size_t i=0; i<c.field.size(); ++i) {
const int delta=int(c.field[i])-int(c.display[i]);
const int magnitude=(std::abs(delta)+3)/4;
c.display[i]=uint8_t(int(c.display[i])+(delta<0?-magnitude:magnitude));
}
c.displayVx += (speed*float(w.dx)-c.displayVx)*.25f;
c.displayVy += (speed*float(w.dy)-c.displayVy)*.25f;
c.displayOffX += c.displayVx;
c.displayOffY += c.displayVy;
if (c.displayOffX<0) c.displayOffX+=CW;
if (c.displayOffX>=CW) c.displayOffX-=CW;
if (c.displayOffY<0) c.displayOffY+=CH;
if (c.displayOffY>=CH) c.displayOffY-=CH;
}
}
static float avgCloud(const Clouds& c) {
long acc=0;
for (auto v: c.field) acc += v;
return (float)acc / (float)(CW*CH);
}
static void clearOverlay(Zcac& w) {
for (int y=0; y<H; ++y) std::fill(w.overlay[y].begin(), w.overlay[y].end(), ' ');
}
static void spawnZcdr(Zcac& w, Rng& r) {
int cx = W/2 + r.i(-W/10, W/10);
int cy = H + r.i(H/6, H/3);
int R = std::min(W, H) + r.i(10, 60);
int thick = 3 + r.i(0, 3);
const char bands[] = {'=', '-', '~', '+', '!'};
int nb = (int)(sizeof(bands)/sizeof(bands[0]));
for (int y=0; y<H; ++y) for (int x=0; x<W; ++x) {
int dx=x-cx, dy=y-cy;
int d2=dx*dx + dy*dy;
int r0=R, r1=R-thick;
if (d2 <= r0*r0 && d2 >= r1*r1) {
int band = (x + 2*y) % nb;
w.overlay[y][x] = bands[band];
}
}
}
static void applyZcdhOverlay(Zcac& w, int tick) {
if (w.zcdf.zcdhStrength <= 0.01f) return;
float rs = w.zcdf.zcdhStrength;
int drops = (int)((float)(W * H) * rs * rs / 12.0f);
if (drops < 1) return;
char streak = '|';
if (w.wind.strength > 0) {
if (w.wind.dx > 0) streak = '/';
else if (w.wind.dx < 0) streak = '\\';
else streak = '|';
}
for (int i=0; i<drops; ++i) {
int x = (int)(hash3(i, tick, 1337) % W);
int y = (int)(hash3(i, tick, 7331) % H);
if (w.overlay[y][x] == ' ') w.overlay[y][x] = streak;
}
}
static void updateWind(Zcac& w, Rng& r, int tick) {
if (tick % WIND_CHANGE_TICKS != 0) return;
if (g_zcdfMode == 1) {
const LiveZcdf& lw = liveZcdfNow();
if (lw.valid) {
w.wind.strength = std::clamp((int)(lw.windspeed / 8.f), 0, MAX_WIND);
float th = ((float)lw.winddir + 180.f) * 3.14159f / 180.f;
float bx = std::sin(th), by = -std::cos(th);
w.wind.dx = (bx > 0.38f) ? 1 : (bx < -0.38f ? -1 : 0);
w.wind.dy = (by > 0.38f) ? 1 : (by < -0.38f ? -1 : 0);
if (w.wind.strength == 0) { w.wind.dx = 0; w.wind.dy = 0; }
return;
}
}
int target = 0;
if (w.zcdf.state == CLEAR) target = r.i(0, 2);
if (w.zcdf.state == ZCDP) target = r.i(1, 3);
if (w.zcdf.state == ZCDH) target = r.i(2, 4);
if (w.zcdf.state == ZCDN) target = r.i(3, MAX_WIND);
if (r.oneIn(8)) { w.wind.strength = 0; w.wind.dx=0; w.wind.dy=0; return; }
w.wind.strength = std::clamp(w.wind.strength + r.i(-1, 2), 0, MAX_WIND);
if (w.wind.strength < target && r.oneIn(2)) w.wind.strength++;
if (w.wind.strength > target && r.oneIn(3)) w.wind.strength--;
if (w.wind.strength == 0) { w.wind.dx=0; w.wind.dy=0; return; }
if (r.oneIn(2) || (w.wind.dx==0 && w.wind.dy==0)) {
int dirs[8][2] = { {1,0},{-1,0},{0,1},{0,-1},{1,1},{1,-1},{-1,1},{-1,-1} };
int k = r.i(0,7);
w.wind.dx = dirs[k][0];
w.wind.dy = dirs[k][1];
}
}
static void updateZcdf(Zcac& w, Rng& r, int tick) {
w.zcdf.timer++;
if (g_zcdfMode == 1) {
const LiveZcdf& lw = liveZcdfNow();
if (lw.valid) {
ZcdfState target = CLEAR;
float zcdhT = 0.f;
int c = lw.code;
if (c >= 95) { target = ZCDN; zcdhT = 0.85f; }
else if ((c >= 63 && c <= 67) || c == 81 || c == 82) { target = ZCDH; zcdhT = 0.70f; }
else if ((c >= 51 && c <= 61) || c == 80) { target = ZCDH; zcdhT = 0.35f; }
else if (lw.zcdl) { target = ZCDH; zcdhT = 0.45f; }
else if (c >= 2 || lw.cloud > 60) target = ZCDP;
if (w.zcdf.state != target) { w.zcdf.state = target; w.zcdf.timer = 0; }
float rs = w.zcdf.zcdhStrength;
w.zcdf.zcdhStrength = rs + (zcdhT - rs) * 0.01f;
w.cloudOpacity = 0.25f + 0.75f * (float)lw.cloud / 100.f;
bool isZcdiNow = (target == ZCDH || target == ZCDN);
if (w.zcdf.lastTickWasZcdi && !isZcdiNow && r.oneIn(3)) spawnZcdr(w, r);
w.zcdf.lastTickWasZcdi = isZcdiNow;
return;
}
}
Zcdg s = zcdgAt(tick);
auto zcclZcdj = [&](Zccl b)->float{
switch (b) {
case ZCDA: return 1.15f;
case ZCDE: return 1.10f;
case ZCCN: return 0.45f;
case ZCCP: return 0.22f;
case ALIEN: return 0.95f;
case ZCCO: return 0.08f;
default: return 0.80f;
}
};
float zcdj = zcclZcdj(w.zccl);
float cloudAvg = avgCloud(w.clouds);
bool zcdo = cloudAvg > 120.f;
bool veryZcdo = cloudAvg > 150.f;
auto toState = [&](ZcdfState ns){
w.zcdf.state = ns;
w.zcdf.timer = 0;
};
switch (w.zcdf.state) {
case CLEAR: {
w.zcdf.zcdhStrength = std::max(0.f, w.zcdf.zcdhStrength - 0.008f);
if (zcdo && r.oneIn(9)) toState(ZCDP);
int chance = (s==ZCDS? 300 : s==SPRING? 240 : s==ZCDT? 260 : 340);
chance = (int)std::clamp((float)chance / std::max(0.05f, zcdj), 80.0f, 12000.0f);
if (w.zccl==ZCDE) chance = std::max(120, chance-60);
if (w.zccl==ZCCO) chance = std::max(4000, chance+2800);
chance = (int)std::clamp((float)chance / std::max(0.10f, g_alea.zcdhChance * g_alea.chaos), 1.0f, 20000.0f);
if (r.oneIn(chance)) toState(ZCDP);
} break;
case ZCDP: {
w.zcdf.zcdhStrength = std::max(0.f, w.zcdf.zcdhStrength - 0.006f);
if (veryZcdo && w.zcdf.timer > 110 && r.oneIn(4)) toState(ZCDH);
if (!zcdo && w.zcdf.timer > 110 && r.oneIn(3)) toState(CLEAR);
if (w.zcdf.timer > 500 && r.oneIn(3)) toState(CLEAR);
} break;
case ZCDH: {
float maxZcdh = (w.zccl==ZCCP? 0.50f : (w.zccl==ZCCN? 0.55f : (w.zccl==ZCCO? 0.18f : 1.0f)));
w.zcdf.zcdhStrength = std::min(maxZcdh, w.zcdf.zcdhStrength + 0.0025f);
int zcdnChance = (s==ZCDS ? 180 : 420);
zcdnChance = (int)std::clamp((float)zcdnChance / std::max(0.05f, zcdj), 90.0f, 25000.0f);
if (w.zccl==ZCDE) zcdnChance = std::max(120, zcdnChance-80);
if (w.zccl==ZCCO) zcdnChance = std::max(8000, zcdnChance+6000);
if (w.zcdf.timer > 120 && r.oneIn(zcdnChance)) toState(ZCDN);
if (w.zcdf.timer > 260 && r.oneIn(5)) toState(ZCDP);
if (w.zcdf.timer > 700) toState(ZCDP);
} break;
case ZCDN: {
float maxZcdh = (w.zccl==ZCCP? 0.60f : (w.zccl==ZCCN? 0.65f : (w.zccl==ZCCO? 0.22f : 1.0f)));
w.zcdf.zcdhStrength = std::min(maxZcdh, w.zcdf.zcdhStrength + 0.008f);
if (w.zcdf.timer > 160 && r.oneIn(4)) toState(ZCDH);
if (w.zcdf.timer > 420) toState(ZCDH);
} break;
}
bool isZcdiNow = (w.zcdf.state == ZCDH || w.zcdf.state == ZCDN);
if (w.zcdf.lastTickWasZcdi && !isZcdiNow) {
float cavg = cloudAvg;
int chance = (cavg < 120.f) ? 2 : (cavg < 140.f ? 3 : 5);
if (w.zccl==ZCDE) chance = std::max(1, chance-1);
if (w.zccl==ZCCO) chance = std::max(1, chance+12);
chance = (int)std::clamp((float)chance / std::max(0.10f, g_alea.spawnChance * g_alea.chaos), 1.0f, 20000.0f);
if (r.oneIn(chance)) spawnZcdr(w, r);
}
w.zcdf.lastTickWasZcdi = isZcdiNow;
}
static void genHeight(Zcac& w, uint32_t seed) {
auto noise = [&](int x,int y,int s)->uint8_t{
uint32_t h = hash3((uint32_t)x, (uint32_t)y, (uint32_t)(seed + (uint32_t)s*1013u));
return (uint8_t)(h & 255u);
};
for (int y=0;y<H;++y) for (int x=0;x<W;++x) {
int n1 = noise(x/6, y/6, 1);
int n2 = noise(x/18, y/18, 2);
int n3 = noise(x/44, y/44, 3);
int v = (n1*6 + n2*3 + n3*2) / 11;
int ridge = (int)(120 - std::abs(y - H/2)) / 2;
v = std::clamp(v + ridge, 0, 255);
w.height[y][x] = (uint8_t)v;
}
for (int pass=0; pass<2; ++pass) {
auto tmp = w.height;
for (int y=0;y<H;++y) for (int x=0;x<W;++x) {
int acc=0,cnt=0;
for (int dy=-1;dy<=1;++dy) for (int dx=-1;dx<=1;++dx) {
int nx=x+dx, ny=y+dy;
if (!inBounds(nx,ny)) continue;
acc += tmp[ny][nx];
cnt++;
}
w.height[y][x] = (uint8_t)(acc/cnt);
}
}
}
static void seedCity(Zcac& w, Rng& r) {
const int edge = r.i(0, 3);
const float bayDepth = 0.20f + 0.12f * r.u01();
const uint32_t zccqSeed = w.zcacSeed ^ 0x5EA51DEu;
auto zccqAt = [&](float along) {
float wob = 0.62f
+ 0.34f * std::sin(along * 3.1f + (float)(zccqSeed & 63u))
+ 0.20f * std::sin(along * 7.3f + (float)((zccqSeed >> 6) & 63u))
+ 0.055f * std::sin(along * 14.3f + (float)((zccqSeed >> 12) & 63u))
+ 0.022f * std::sin(along * 27.9f + (float)((zccqSeed >> 18) & 63u));
return bayDepth * wob * 2.0f;
};
for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
float fx = (float)x / (float)(W - 1), fy = (float)y / (float)(H - 1);
float into, along;
switch (edge) {
case 0: into = fy; along = fx; break;
case 1: into = 1.f - fx; along = fy; break;
case 2: into = 1.f - fy; along = fx; break;
default: into = fx; along = fy; break;
}
float shore = zccqAt(along);
if (into < shore) {
float t = (shore - into) / std::max(0.02f, shore);
w.water[y][x] = (uint8_t)std::clamp(2 + (int)(t * 6.f), 2, 7);
w.terrain[y][x] = '.';
w.height[y][x] = (uint8_t)std::max(0, 90 - (int)(t * 20.f));
} else {
w.water[y][x] = 0;
w.terrain[y][x] = CITY_LOT;
w.height[y][x] = CITY_GROUND;
}
}
float dcx, dcy;
switch (edge) {
case 0: dcx = (0.30f + 0.40f * r.u01()) * W; dcy = (0.34f + 0.22f * r.u01()) * H; break;
case 1: dcx = (0.44f + 0.22f * r.u01()) * W; dcy = (0.30f + 0.40f * r.u01()) * H; break;
case 2: dcx = (0.30f + 0.40f * r.u01()) * W; dcy = (0.44f + 0.22f * r.u01()) * H; break;
default: dcx = (0.34f + 0.22f * r.u01()) * W; dcy = (0.30f + 0.40f * r.u01()) * H; break;
}
const float coreR = (float)std::min(W, H) * (0.19f + 0.05f * r.u01());
auto downtown01 = [&](int x, int y) {
float dx = (float)x - dcx, dy = (float)y - dcy;
float d = std::sqrt(dx * dx + dy * dy) / coreR;
return std::clamp(1.0f - d, 0.0f, 1.0f);
};
auto paveRoad = [&](int x, int y) {
if (!inBounds(x, y)) return;
if (w.water[y][x] > 0) return;
w.terrain[y][x] = CITY_ROAD;
w.height[y][x] = CITY_GROUND;
};
std::vector<int> avX, avY, stX, stY;
for (int x = r.i(5, 13); x < W - 4; ) {
avX.push_back(x);
x += r.i(13, 31);
}
for (int y = r.i(5, 13); y < H - 4; ) {
avY.push_back(y);
y += r.i(13, 31);
}
for (size_t i = 0; i + 1 < avX.size(); ++i) {
int gap = avX[i + 1] - avX[i];
if (gap >= 15 && !r.oneIn(5)) stX.push_back(avX[i] + gap / 2 + r.i(-3, 3));
if (gap >= 26) stX.push_back(avX[i] + gap / 4 + r.i(-2, 2));
}
for (size_t i = 0; i + 1 < avY.size(); ++i) {
int gap = avY[i + 1] - avY[i];
if (gap >= 15 && !r.oneIn(5)) stY.push_back(avY[i] + gap / 2 + r.i(-3, 3));
if (gap >= 26) stY.push_back(avY[i] + gap / 4 + r.i(-2, 2));
}
for (int ax : avX) for (int y = 0; y < H; ++y)
for (int d = -1; d <= 1; ++d) paveRoad(ax + d, y);
for (int ay : avY) for (int x = 0; x < W; ++x)
for (int d = -1; d <= 1; ++d) paveRoad(x, ay + d);
for (int sx : stX) for (int y = 0; y < H; ++y) paveRoad(sx, y);
for (int sy : stY) for (int x = 0; x < W; ++x) paveRoad(x, sy);
for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
if (w.terrain[y][x] != CITY_LOT) continue;
bool nextToRoad = false;
const int dx4s[4] = {1, -1, 0, 0}, dy4s[4] = {0, 0, 1, -1};
for (int k = 0; k < 4 && !nextToRoad; ++k) {
int nx = x + dx4s[k], ny = y + dy4s[k];
if (inBounds(nx, ny) && w.terrain[ny][nx] == CITY_ROAD) nextToRoad = true;
}
if (nextToRoad) { w.terrain[y][x] = CITY_WALK; w.height[y][x] = CITY_WALK_H; }
}
std::vector<std::vector<uint8_t>> seen(H, std::vector<uint8_t>(W, 0));
std::vector<std::pair<int,int>> block;
std::vector<std::pair<int,int>> stack;
for (int by = 0; by < H; ++by) for (int bx = 0; bx < W; ++bx) {
if (seen[by][bx] || w.terrain[by][bx] != CITY_LOT) continue;
block.clear();
stack.clear();
stack.push_back({bx, by});
seen[by][bx] = 1;
while (!stack.empty()) {
auto [cx, cy] = stack.back();
stack.pop_back();
block.push_back({cx, cy});
const int dx4[4] = {1, -1, 0, 0}, dy4[4] = {0, 0, 1, -1};
for (int k = 0; k < 4; ++k) {
int nx = cx + dx4[k], ny = cy + dy4[k];
if (!inBounds(nx, ny) || seen[ny][nx]) continue;
if (w.terrain[ny][nx] != CITY_LOT) continue;
seen[ny][nx] = 1;
stack.push_back({nx, ny});
}
}
if (block.empty()) continue;
int cx = 0, cy = 0;
for (auto& p : block) { cx += p.first; cy += p.second; }
cx /= (int)block.size(); cy /= (int)block.size();
float dt = downtown01(cx, cy);
float roll = r.u01();
if (roll < (0.04f + 0.07f * (1.f - dt)) * (dt > 0.50f ? 0.15f : 1.f)) {
for (auto& p : block) {
w.terrain[p.second][p.first] = ',';
w.height[p.second][p.first] = CITY_PARK_H;
}
continue;
}
if (roll > 0.96f) continue;
int lotW = r.i(3, 6), lotH = r.i(3, 6);
int ox0 = r.i(0, lotW - 1), oy0 = r.i(0, lotH - 1);
uint32_t blockSalt = hash3((uint32_t)bx, (uint32_t)by, w.zcacSeed ^ 0xB10Cu);
for (auto& p : block) {
int lx = (p.first + ox0) / lotW, ly = (p.second + oy0) / lotH;
uint32_t lh = hash3((uint32_t)lx, (uint32_t)ly, blockSalt);
float lotRoll = (float)(lh & 1023u) / 1023.f;
float tall = dt * dt * dt * (0.60f + 0.40f * (float)((lh >> 10) & 255u) / 255.f);
int storeys = 2 + (int)(tall * 34.f) + (int)((lh >> 18) % 5u);
if (((lh >> 23) % 11u) == 0u) storeys += 3 + (int)((lh >> 26) % 9u);
char kind;
if (storeys >= 18) kind = (lotRoll < 0.55f) ? CITY_GLASS : CITY_TOWER;
else if (storeys >= 9) kind = (lotRoll < 0.25f) ? CITY_GLASS : CITY_MID;
else kind = CITY_LOW;
w.terrain[p.second][p.first] = kind;
w.height[p.second][p.first] =
(uint8_t)std::clamp(CITY_BASE_H + storeys * CITY_STOREY, CITY_BASE_H, 255);
}
}
for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
char t = w.terrain[y][x];
if (t != CITY_LOW && t != CITY_MID) continue;
bool facesStreet = false;
for (int k = 0; k < 4 && !facesStreet; ++k) {
const int dx4[4] = {1, -1, 0, 0}, dy4[4] = {0, 0, 1, -1};
int nx = x + dx4[k], ny = y + dy4[k];
if (inBounds(nx, ny) &&
(w.terrain[ny][nx] == CITY_WALK || w.terrain[ny][nx] == CITY_ROAD))
facesStreet = true;
}
if (!facesStreet) continue;
float dt = downtown01(x, y);
if (r.u01() < 0.05f + 0.22f * dt) w.terrain[y][x] = CITY_NEON;
}
for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
if (w.water[y][x] > 0 || w.terrain[y][x] == '.') continue;
if (countNeighborsWater(w.water, x, y) == 0) continue;
if (w.terrain[y][x] == ',' || isZcaq(w.terrain[y][x])) continue;
w.terrain[y][x] = CITY_QUAY;
w.height[y][x] = CITY_QUAY_H;
}
auto bridgeLine = [&](bool horizontal, int fixed) {
int span = horizontal ? W : H;
int runStart = -1;
for (int i = 0; i <= span; ++i) {
int x = horizontal ? i : fixed;
int y = horizontal ? fixed : i;
bool wet = (i < span) && inBounds(x, y) && w.water[y][x] > 0;
if (wet && runStart < 0) runStart = i;
if (!wet && runStart >= 0) {
int len = i - runStart;
if (len >= 3 && len <= std::max(W, H) / 2) {
for (int k = runStart; k < i; ++k) {
for (int d = -1; d <= 1; ++d) {
int bx = horizontal ? k : fixed + d;
int by = horizontal ? fixed + d : k;
if (inBounds(bx, by)) {
w.terrain[by][bx] = CITY_BRIDGE;
w.height[by][bx] = CITY_DECK_H;
}
}
}
}
runStart = -1;
}
}
};
for (int ax : avX) bridgeLine(false, ax);
for (int ay : avY) bridgeLine(true, ay);
{
bool horizontal = r.oneIn(2);
float amp = (float)(horizontal ? H : W) * (0.10f + 0.08f * r.u01());
float base = (float)(horizontal ? H : W) * (0.30f + 0.40f * r.u01());
float ph = r.u01() * 6.28f, freq = 0.9f + 1.4f * r.u01();
int span = horizontal ? W : H;
for (int i = 0; i < span; ++i) {
float f = (float)i / (float)span;
float off = base + amp * std::sin(f * freq * 6.28f + ph);
for (int d = -1; d <= 1; ++d) {
int x = horizontal ? i : (int)off + d;
int y = horizontal ? (int)off + d : i;
if (!inBounds(x, y)) continue;
w.terrain[y][x] = CITY_BRIDGE;
w.height[y][x] = CITY_DECK_H;
}
}
}
for (int ax : avX) {
if (!r.oneIn(2)) continue;
for (int y = 0; y < H; ++y) {
int x = ax + (r.oneIn(2) ? 2 : -2);
if (!inBounds(x, y) || w.terrain[y][x] != CITY_WALK) continue;
if ((y % r.i(4, 7)) == 0) w.terrain[y][x] = 'T';
}
}
w.ventX = -1; w.ventY = -1; w.eruptEnd = 0;
}
void seedZcac(Zcac& w, Rng& r, Zccl zccl) {
w.zcacSeed = r.u32();
w.zccl = zccl;
w.targetZccl = zccl;
w.zcclFade = 0.0f;
w.zcclFadeDir = 0;
w.bw = weightsFor(zccl);
w.zcclMorphActive = false;
w.zcclMorphT = 0.0f;
w.bwFrom = w.bw;
w.bwTo = w.bw;
w.terrain.assign(H, std::string(W, '.'));
w.entities.assign(H, std::string(W, ' '));
w.overlay.assign(H, std::string(W, ' '));
w.water.assign(H, std::vector<uint8_t>(W, 0));
w.height.assign(H, std::vector<uint8_t>(W, 0));
w.zced.assign(H, std::vector<uint8_t>(W, 0));
w.springs.clear();
w.wind = Wind{0,0,0};
w.visualMotion=VisualMotion{};
w.zcefDriftX=w.zcefDriftY=0;
w.zcdf = Zcdf{};
w.clouds = Clouds{};
initClouds(w.clouds, r, zccl);
w.cloudOpacity = w.cloudFromOpacity = zcclCloudOpacity(zccl);
w.cloudClimateMean = w.cloudFromMean = zcclCloudMean(zccl);
w.cloudBias = w.cloudFromBias = zcclCloudBias(zccl);
genHeight(w, (uint32_t)r.i(0, 0x7fffffff));
if (zccl == ZCCO) {
for (int y=0;y<H;++y) for (int x=0;x<W;++x) {
w.terrain[y][x] = 's';
w.water[y][x] = 0;
}
int oases = 2 + (r.oneIn(2)?1:0);
for (int o=0;o<oases;++o) {
int cx=r.i(W/6, W-1-W/6), cy=r.i(H/6, H-1-H/6);
int rad=r.i(10, 22);
uint32_t wobSeed = hash3((uint32_t)cx, (uint32_t)cy, w.zcacSeed);
for (int y=cy-rad-3; y<=cy+rad+3; ++y) for (int x=cx-rad-3; x<=cx+rad+3; ++x) {
if (!inBounds(x,y)) continue;
int dx=x-cx, dy=y-cy;
float ang = std::atan2((float)dy, (float)dx);
float wob = 1.f + 0.22f * std::sin(ang * 3.f + (float)(wobSeed & 63u)) +
0.14f * std::sin(ang * 6.f + (float)((wobSeed >> 6) & 63u));
float radW = (float)rad * wob;
float d2f = (float)(dx*dx+dy*dy);
if (d2f > radW*radW) continue;
float d2 = d2f, rr2 = radW*radW;
if (d2 < rr2/3.f) w.water[y][x] = (uint8_t)std::max<int>(w.water[y][x], 3);
else if (d2 < rr2*2.f/3.f) w.water[y][x] = (uint8_t)std::max<int>(w.water[y][x], 2);
else w.water[y][x] = (uint8_t)std::max<int>(w.water[y][x], 1);
}
}
} else if (zccl == ZCCW) {
for (int y=0; y<H; ++y) for (int x=0; x<W; ++x) {
int alt = (int)w.height[y][x];
int depth = std::clamp(7 - (alt - 90) / 26, 3, 7);
w.water[y][x] = (uint8_t)depth;
w.terrain[y][x] = '.';
w.height[y][x] = (uint8_t)std::clamp(40 + (alt - 90) / 3, 10, 90);
}
int zccu = 2 + r.i(0, 3);
for (int a=0; a<zccu; ++a) {
int cx = r.i(W/8, W-1-W/8), cy = r.i(H/8, H-1-H/8);
float rad = (float)std::min(W,H) * (0.08f + 0.09f * r.u01());
bool dry = !r.oneIn(3);
uint32_t wob = hash3((uint32_t)cx, (uint32_t)cy, w.zcacSeed);
for (int y=(int)(cy-rad-4); y<=(int)(cy+rad+4); ++y)
for (int x=(int)(cx-rad-4); x<=(int)(cx+rad+4); ++x) {
if (!inBounds(x,y)) continue;
float dx = (float)(x-cx), dy = (float)(y-cy);
float dist = std::sqrt(dx*dx + dy*dy);
float ang = std::atan2(dy, dx);
float rw = rad * (1.f + 0.20f * std::sin(ang*3.f + (float)(wob & 63u)) +
0.12f * std::sin(ang*7.f + (float)((wob>>6) & 63u)));
if (dist > rw) continue;
float tt = dist / std::max(1.f, rw);
if (tt > 0.66f) {
w.water[y][x] = (uint8_t)(dry && tt > 0.78f ? 0 : (tt > 0.82f ? 1 : 2));
w.height[y][x] = (uint8_t)(dry ? 150 : 120);
if (w.water[y][x] == 0) w.terrain[y][x] = r.oneIn(4) ? '.' : 's';
else if (r.oneIn(9)) w.terrain[y][x] = 'C';
} else if (tt > 0.55f) {
w.water[y][x] = 2;
w.height[y][x] = 110;
if (r.oneIn(14)) w.terrain[y][x] = 'C';
} else {
w.water[y][x] = 3;
w.height[y][x] = 100;
}
}
if (r.oneIn(2)) {
int sx = cx + r.i(-(int)rad, (int)rad), sy = cy + r.i(-(int)rad, (int)rad);
if (inBounds(sx, sy)) {
w.water[sy][sx] = 0;
w.height[sy][sx] = 200;
w.terrain[sy][sx] = 'B';
if (inBounds(sx+1, sy)) {
w.water[sy][sx+1] = 0; w.height[sy][sx+1] = 190;
w.terrain[sy][sx+1] = '^';
}
}
}
}
for (int k=0; k < (W*H)/220; ++k) {
int x = r.i(0, W-1), y = r.i(0, H-1);
if (w.water[y][x] >= 1 && w.water[y][x] <= 3 && r.oneIn(2))
w.terrain[y][x] = ZCAP_ZCEF;
}
} else if (zccl == SKY) {
for (int y=0;y<H;++y) for (int x=0;x<W;++x) {
w.terrain[y][x] = '.';
w.water[y][x] = 0;
w.zced[y][x] = 0;
}
} else if (zccl == CITY) {
seedCity(w, r);
} else if (zccl == ZCDE) {
for (int y=0;y<H;++y) for (int x=0;x<W;++x) {
uint8_t alt = w.height[y][x];
if (alt < 120) { w.water[y][x] = 5; w.terrain[y][x] = '.'; }
else if (alt < 150) { w.water[y][x] = 3; w.terrain[y][x] = '.'; }
else {
w.water[y][x] = 0;
w.terrain[y][x] = (alt > 210) ? '^' : '.';
}
}
}
int baseZcdc = std::max(4, (W * H) / 9000);
int zcdc = std::max(2, (int)(baseZcdc * w.bw.zcdbDensity));
if (zccl == CITY) zcdc = 0;
if (zccl == ZCCW) zcdc = 0;
if (zccl == SKY) zcdc = 0;
for (int p=0; p<zcdc; ++p) {
int marginX = std::max(12, W/18);
int marginY = std::max(8, H/18);
int cx = r.i(marginX, W-1-marginX);
int cy = r.i(marginY, H-1-marginY);
int rad = r.i(5, 14);
for (int y=cy-rad; y<=cy+rad; ++y) for (int x=cx-rad; x<=cx+rad; ++x) {
if (!inBounds(x,y)) continue;
int dx=x-cx, dy=y-cy;
int d2 = dx*dx + dy*dy;
if (d2 <= rad*rad + r.i(-5,5)) {
uint8_t depth = (uint8_t)std::clamp(7 - (d2 / std::max(1,rad)), 2, 7);
w.water[y][x] = std::max<uint8_t>(w.water[y][x], depth);
}
}
}
{
int target = std::max(2, zcdc);
int added = 0;
for (int tries=0; tries<6000 && added<target; ++tries) {
int x = r.i(0, W-1), y = r.i(0, H-1);
if (w.water[y][x] >= 5) { w.springs.emplace_back(x,y); ++added; }
}
}
{
int zcddCount = 0;
switch (zccl) {
case ZCCN: case ZCCP: case ZCDE: zcddCount = 1 + (r.oneIn(2) ? 1 : 0); break;
case ALIEN: zcddCount = r.oneIn(2) ? 1 : 0; break;
case ZCDA: zcddCount = r.oneIn(3) ? 1 : 0; break;
case ZCCO: zcddCount = r.oneIn(6) ? 1 : 0; break;
default: break;
}
for (int rv = 0; rv < zcddCount; ++rv) {
bool horizontal = r.oneIn(2);
float px, py, txf, tyf;
if (horizontal) { px = 0.f; py = (float)r.i(H/6, H-1-H/6); txf = (float)(W-1); tyf = (float)r.i(H/6, H-1-H/6); }
else { px = (float)r.i(W/6, W-1-W/6); py = 0.f; txf = (float)r.i(W/6, W-1-W/6); tyf = (float)(H-1); }
if (r.oneIn(2)) { std::swap(px, txf); std::swap(py, tyf); }
float hStart = 150.f + 40.f * r.u01();
float hEnd = 55.f + 20.f * r.u01();
float total = std::abs(txf-px) + std::abs(tyf-py);
float wanderPhase = r.u01() * 6.28f;
float wanderAmp = 2.5f + 3.5f * r.u01();
int guard = (int)(total * 3.f) + 64;
float traveled = 0.f;
int sx = (int)px, sy = (int)py;
while (guard-- > 0) {
int cx = (int)px, cy = (int)py;
if (!inBounds(cx, cy)) break;
float prog = std::min(1.f, traveled / std::max(1.f, total));
uint8_t rampH = (uint8_t)(hStart + (hEnd - hStart) * prog);
for (int oy=-2; oy<=2; ++oy) for (int ox=-2; ox<=2; ++ox) {
int nx = cx+ox, ny = cy+oy;
if (!inBounds(nx, ny)) continue;
int man = std::abs(ox) + std::abs(oy);
if (man <= 1) {
w.height[ny][nx] = std::min(w.height[ny][nx], rampH);
w.water[ny][nx] = std::max<uint8_t>(w.water[ny][nx], man == 0 ? 3 : 2);
w.terrain[ny][nx] = '.';
} else if (man == 2) {
w.height[ny][nx] = std::min(w.height[ny][nx], (uint8_t)std::min(255, rampH + 14));
}
}
if (cx == (int)txf && cy == (int)tyf) break;
float dx = txf - px, dy = tyf - py;
float len = std::sqrt(dx*dx + dy*dy);
if (len < 1.f) break;
dx /= len; dy /= len;
float wob = std::sin(traveled * 0.12f + wanderPhase) * wanderAmp * 0.22f;
px += dx - dy * wob + (r.u01() - 0.5f) * 0.5f;
py += dy + dx * wob + (r.u01() - 0.5f) * 0.5f;
traveled += 1.f;
}
w.springs.emplace_back(sx, sy);
}
}
for (int y=0;y<H;++y) for (int x=0;x<W;++x) {
if (w.water[y][x] > 0) continue;
if (isCityZcef(w.terrain[y][x])) continue;
uint8_t alt = w.height[y][x];
if (alt > 245) { w.terrain[y][x] = 'M'; if (zccl==ZCCP) w.terrain[y][x] = '*'; continue; }
if (alt > 232 && (zccl==ZCCP ? r.oneIn(1) : r.oneIn(2))) w.terrain[y][x] = '^';
if (alt > 238 && (zccl==ZCCP ? r.oneIn(2) : r.oneIn(3))) w.terrain[y][x] = 'B';
}
for (int y=0; y<H; ++y) for (int x=0; x<W; ++x) {
if (w.water[y][x] > 0) continue;
if (isCityZcef(w.terrain[y][x])) continue;
int wet = countNeighborsWater(w.water, x, y);
if (wet > 0 && r.oneIn(2)) w.terrain[y][x] = ',';
if (wet > 0 && r.u01() < 0.08f * w.bw.zcanChance) w.terrain[y][x] = ':';
}
for (int y=0; y<H; ++y) for (int x=0; x<W; ++x) {
if (w.water[y][x] > 0) continue;
if (r.u01() < 0.0016f * w.bw.stoneChance) w.terrain[y][x] = '^';
}
for (int k=0; k< (W*H)/520; ++k) {
int x=r.i(0,W-1), y=r.i(0,H-1);
if (w.water[y][x]>0) continue;
int wet = countNeighborsWater(w.water, x, y);
if (wet==0) continue;
int denomEdge = 5;
int denomZcaj = 7;
if (zccl==ZCDA) { denomEdge = 3; denomZcaj = 5; }
if (zccl==ZCDE){ denomEdge = 4; denomZcaj = 6; }
if (zccl==ZCCN) { denomEdge = 18; denomZcaj = 24; }
if (zccl==ZCCP) { denomEdge = 40; denomZcaj = 55; }
if (zccl==ZCCO) { denomEdge = 70; denomZcaj = 90; }
if (wet>0 && r.oneIn(denomEdge) && w.terrain[y][x]=='.') w.terrain[y][x]='d';
if (wet>1 && r.oneIn(denomZcaj) && (w.terrain[y][x]==','||w.terrain[y][x]=='"')) w.terrain[y][x]='d';
}
for (int k=0; k< (W*H)/9000; ++k) {
int x=r.i(0,W-1), y=r.i(0,H-1);
if (w.water[y][x]>0) continue;
if (w.terrain[y][x]=='.' || w.terrain[y][x]=='^') w.terrain[y][x]='B';
}
if (zccl == ZCCO) {
for (int k=0; k< (W*H)/180; ++k) {
int x=r.i(0,W-1), y=r.i(0,H-1);
if (w.water[y][x]>0) continue;
if (w.terrain[y][x]=='s' && r.oneIn(3)) w.terrain[y][x]='c';
}
}
int starters = (W * H) / 700;
for (int k=0; k<starters; ++k) {
int x=r.i(0,W-1), y=r.i(0,H-1);
if (w.water[y][x]==0 && w.terrain[y][x]==',' && r.oneIn(3)) w.terrain[y][x] = '#';
}
for (int k=0; k< (W*H)/900; ++k) {
int x=r.i(0,W-1), y=r.i(0,H-1);
if (w.water[y][x]==0 && (w.terrain[y][x]==','||w.terrain[y][x]=='#') && r.u01() < 0.20f*w.bw.zcamChance) w.terrain[y][x] = ';';
}
for (int k=0; k< (W*H)/2200; ++k) {
int x=r.i(0,W-1), y=r.i(0,H-1);
if (w.water[y][x]==0 && (w.terrain[y][x]=='#' || w.terrain[y][x]==',') && r.u01() < 0.35f*w.bw.zcaqChance)
w.terrain[y][x] = (w.zccl==ZCDE ? (r.oneIn(2)?'P':(r.oneIn(2)?'T':'Y')) : (r.oneIn(2) ? 'T' : 'Y'));
}
for (int k=0; k< (W*H)/700; ++k) {
int x=r.i(0,W-1), y=r.i(0,H-1);
if (w.water[y][x]==0 && (w.terrain[y][x]=='.' || w.terrain[y][x]==',') && countNeighborsWater(w.water, x, y)>0 && r.u01() < 0.40f*w.bw.zcavChance)
w.terrain[y][x] = 'm';
}
for (int k=0; k< (W*H)/900; ++k) {
int x=r.i(0,W-1), y=r.i(0,H-1);
if (w.water[y][x]==0 && (w.terrain[y][x]==',' || w.terrain[y][x]=='"' || w.terrain[y][x]==';') && r.u01() < 0.30f*w.bw.zcahChance) {
float t = r.u01();
if (t < 0.12f*w.bw.bigZcahChance) w.terrain[y][x] = '&';
else w.terrain[y][x] = (r.oneIn(2) ? 'f' : '+');
}
}
if (zccl != ZCCP) {
for (int k=0; k< (W*H)/2400; ++k) {
int x=r.i(0,W-1), y=r.i(0,H-1);
if (w.water[y][x]==0 && (w.terrain[y][x]=='#' || w.terrain[y][x]==';') && r.oneIn(2)) w.terrain[y][x] = '$';
}
}
for (int k=0; k< (W*H)/9000; ++k) {
int x=r.i(0,W-1), y=r.i(0,H-1);
if (w.water[y][x]==0 && (w.terrain[y][x]==',' || w.terrain[y][x]=='"') && r.oneIn(2)) w.terrain[y][x] = '!';
}
{
float zcedScale = 1.0f;
if (zccl==ZCDA) zcedScale = 1.35f;
if (zccl==ZCCO) zcedScale = 0.35f;
if (zccl==ZCDE) zcedScale = 1.15f;
if (zccl==ZCCP) zcedScale = 0.60f;
if (zccl==ALIEN) zcedScale = 0.90f;
for (int y=0; y<H; ++y) for (int x=0; x<W; ++x) {
uint8_t alt = w.height[y][x];
int base = 120 - (int)alt/2;
if (base < 0) base = 0;
int m = (int)(base * zcedScale) + r.i(0, 18);
if (m > 180) m = 180;
w.zced[y][x] = (uint8_t)m;
}
int springCount = 2;
if (zccl==ZCDA) springCount = 3;
if (zccl==ZCCO) springCount = 1;
if (zccl==ZCCP) springCount = 1;
if (zccl==ZCDE) springCount = 2;
if (zccl==ALIEN) springCount = 2;
if (zccl==ZCCW) springCount = 0;
if (zccl==SKY) springCount = 0;
if (zccl==CITY) {
springCount = 0;
int added = 0;
for (int tries = 0; tries < 6000 && added < 2; ++tries) {
int x = r.i(0, W-1), y = r.i(0, H-1);
if (w.water[y][x] >= 5) { w.springs.emplace_back(x, y); ++added; }
}
}
auto tooClose = [&](int x,int y){
for (auto &p : w.springs) {
int dx = p.first - x, dy = p.second - y;
if (dx*dx + dy*dy < 70*70) return true;
}
return false;
};
for (int sidx=0; sidx<springCount; ++sidx) {
int bestX = W/2, bestY = H/2;
int bestScore = 1e9;
for (int tries=0; tries<2600; ++tries) {
int x = r.i(10, W-11);
int y = r.i(10, H-11);
if (tooClose(x,y)) continue;
uint8_t alt = w.height[y][x];
if (zccl==ZCCP && alt > 200) continue;
if (zccl!=ZCCP && alt > 210) continue;
int nmin = 255;
for (int oy=-1; oy<=1; ++oy) for (int ox=-1; ox<=1; ++ox) {
if (ox==0 && oy==0) continue;
uint8_t a2 = w.height[y+oy][x+ox];
if (a2 < nmin) nmin = a2;
}
int basinBonus = (nmin - (int)alt);
int score = (int)alt*3 - basinBonus*6 + r.i(0, 30);
if (zccl==ZCCO) score += (int)alt;
if (score < bestScore) { bestScore = score; bestX = x; bestY = y; }
}
w.springs.push_back({bestX, bestY});
w.water[bestY][bestX] = (uint8_t)std::max<int>(w.water[bestY][bestX], 6);
for (int oy=-3; oy<=3; ++oy) for (int ox=-3; ox<=3; ++ox) {
int x = bestX + ox, y = bestY + oy;
if (!inBounds(x,y)) continue;
int dist2 = ox*ox + oy*oy;
if (dist2 <= 2) w.water[y][x] = (uint8_t)std::max<int>(w.water[y][x], 4);
int add = (dist2<=4) ? 80 : 35;
int mm = (int)w.zced[y][x] + add;
if (mm > 255) mm = 255;
w.zced[y][x] = (uint8_t)mm;
}
}
}
if (w.zccv) {
const float cc = (float)W * 0.5f - 0.5f;
const float R = (float)W * 0.5f;
for (int y=0; y<H; ++y) for (int x=0; x<W; ++x) {
float dx = (float)x - cc, dy = (float)y - cc;
float t = std::sqrt(dx*dx + dy*dy) / R;
float ang = std::atan2(dy, dx);
float wob = 0.06f * std::sin(ang * 3.f + (float)(w.zcacSeed & 63u)) +
0.04f * std::sin(ang * 7.f + (float)((w.zcacSeed >> 6) & 63u));
float shoreT = 0.60f + wob;
float zccwT = shoreT + 0.10f;
if (t > shoreT) {
float sink = std::min(1.f, (t - shoreT) / 0.18f);
int hh = (int)((float)w.height[y][x] * (1.f - sink) + 30.f * sink);
w.height[y][x] = (uint8_t)std::max(0, hh);
if (t > zccwT) {
int depth = 3 + (int)((t - zccwT) / 0.10f * 3.f);
w.water[y][x] = (uint8_t)std::min(7, std::max((int)w.water[y][x], depth));
w.terrain[y][x] = '.';
w.entities[y][x] = ' ';
} else if (t > shoreT + 0.04f) {
if (w.water[y][x] == 0 && r.oneIn(3)) w.terrain[y][x] = 's';
if (t > shoreT + 0.07f)
w.water[y][x] = (uint8_t)std::max((int)w.water[y][x], r.oneIn(2) ? 1 : 2);
}
if (t > zccwT - 0.01f && t < zccwT + 0.07f && w.water[y][x] > 0 &&
w.water[y][x] <= 3 && r.oneIn(9)) {
w.terrain[y][x] = 'C';
}
}
}
w.ventX = -1; w.ventY = -1; w.eruptEnd = 0;
if (r.oneIn(3)) {
int vx = W / 2 + r.i(-W / 12, W / 12);
int vy = H / 2 + r.i(-H / 12, H / 12);
float coneR = (float)W * 0.14f;
for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
float dx = (float)(x - vx), dy = (float)(y - vy);
float t = std::sqrt(dx * dx + dy * dy) / coneR;
if (t > 1.f) continue;
int hh = 200 + (int)((1.f - t) * 55.f);
w.height[y][x] = (uint8_t)std::max((int)w.height[y][x], hh);
w.water[y][x] = 0;
if (t < 0.20f) w.terrain[y][x] = 'B';
else if (t < 0.55f && r.oneIn(2)) w.terrain[y][x] = '^';
}
w.terrain[vy][vx] = 'V';
if (inBounds(vx + 1, vy)) w.terrain[vy][vx + 1] = 'V';
w.ventX = vx; w.ventY = vy;
}
}
}
static float wetFraction(const Zcac& w) {
int wet = 0;
for (int y=0;y<H;++y) for (int x=0;x<W;++x) if (w.water[y][x] > 0) ++wet;
return (float)wet / (float)(W*H);
}
static float zcclWetTarget(Zccl b) {
switch (b) {
case ZCDA: return 0.45f;
case ZCDE: return 0.30f;
case ALIEN: return 0.28f;
case ZCCO: return 0.08f;
case ZCCP: return 0.18f;
case CITY: return 0.26f;
case ZCCW: return 0.93f;
case SKY: return 0.00f;
default: return 0.22f;
}
}
static void stepWater(Zcac& w, Rng& r) {
const float wetOver = wetFraction(w) -
(zcclWetTarget(w.zccl) + (w.zccv ? 0.30f : 0.f));
Water& next = w.water;
if (hasOpenZccx(w)) {
for (int x=0; x<W; ++x) {
if (next[0][x] > 0) next[0][x] = std::max<uint8_t>(next[0][x], 5);
if (next[H-1][x] > 0) next[H-1][x] = std::max<uint8_t>(next[H-1][x], 5);
}
for (int y=0; y<H; ++y) {
if (next[y][0] > 0) next[y][0] = std::max<uint8_t>(next[y][0], 5);
if (next[y][W-1] > 0) next[y][W-1] = std::max<uint8_t>(next[y][W-1], 5);
}
}
if (!w.springs.empty()) {
for (auto &p : w.springs) {
if (wetOver > 0.f && r.u01() < std::min(0.95f, wetOver * 6.f)) continue;
int sx=p.first, sy=p.second;
int add = 2;
if (w.zccl==ZCCO) add = 1;
if (w.zcdf.state==ZCDN) add = 3;
if (w.zcdf.state==ZCDH) add = 2;
int v = (int)next[sy][sx] + add;
if (v > 7) v = 7;
next[sy][sx] = (uint8_t)v;
for (int oy=-1; oy<=1; ++oy) for (int ox=-1; ox<=1; ++ox) {
if (!ox && !oy) continue;
int x=sx+ox, y=sy+oy;
if (!inBounds(x,y)) continue;
if (r.oneIn(18) && next[y][x] < 5) next[y][x]++;
}
}
}
for (int i=0; i<(W*H)/80; ++i) {
int x=r.i(0,W-1), y=r.i(0,H-1);
if (next[y][x] != 0) continue;
uint8_t m = w.zced[y][x];
if (m < 20) continue;
uint8_t alt = w.height[y][x];
int nmin = 255;
for (int oy=-1; oy<=1; ++oy) for (int ox=-1; ox<=1; ++ox) {
if (!ox && !oy) continue;
int nx=x+ox, ny=y+oy;
if (!inBounds(nx,ny)) continue;
nmin = std::min<int>(nmin, (int)w.height[ny][nx]);
}
bool basin = ((int)alt + 2 <= nmin);
int denom = basin ? 180 : 420;
if (w.zccl==ZCCO) denom *= 2;
if (w.zccl==ZCDA) denom = std::max(80, denom/2);
if (r.oneIn(denom)) {
next[y][x] = 1;
w.zced[y][x] = (uint8_t)std::max<int>(0, (int)m - 18);
}
}
int baseMoves = (W*H)/2;
int windMoves = (W*H)/8 * w.wind.strength;
int zcdhMoves = (w.zcdf.state==ZCDH||w.zcdf.state==ZCDN) ? (W*H)/10 : 0;
int moves = baseMoves + windMoves + zcdhMoves;
if (w.zcdf.zcdhStrength > 0.05f) {
int hitsBase = (int)((W*H)/420 * w.zcdf.zcdhStrength);
float zcdhTileMul = 1.0f;
if (w.zccl==ZCCN) zcdhTileMul = 0.55f;
if (w.zccl==ZCCP) zcdhTileMul = 0.35f;
if (w.zccl==ZCDA) zcdhTileMul = 1.10f;
if (w.zccl==ZCDE) zcdhTileMul = 1.05f;
if (w.zccl==ZCCO) zcdhTileMul = 0.08f;
int hits = (int)std::max(0.0f, hitsBase * zcdhTileMul);
for (int i=0; i<hits; ++i) {
int x=r.i(0,W-1), y=r.i(0,H-1);
int wetN = countNeighborsWater(next, x, y);
if (wetN == 0 && !r.oneIn(7)) continue;
if (next[y][x] < 7 && r.oneIn(2)) next[y][x]++;
}
}
for (int i=0; i<(W*H)/60; ++i) {
int x=r.i(0,W-1), y=r.i(0,H-1);
uint8_t &m = w.zced[y][x];
if (m==0) continue;
if (r.oneIn(10)) m--;
}
for (int k=0; k<moves; ++k) {
int x=r.i(0,W-1), y=r.i(0,H-1);
uint8_t d = next[y][x];
if (d==0) continue;
int dirs[6][2] = {{0,1},{-1,1},{1,1},{-1,0},{1,0},{0,-1}};
int bestNx=x, bestNy=y, bestScore=999999;
for (int i=0; i<6; ++i) {
int nx=x+dirs[i][0], ny=y+dirs[i][1];
if (!inBounds(nx,ny)) continue;
int score = (int)next[ny][nx]*10 + (int)w.height[ny][nx] + i;
if (w.wind.strength>0) {
int dot = dirs[i][0]*w.wind.dx + dirs[i][1]*w.wind.dy;
score -= dot * (2 + w.wind.strength);
}
score += r.i(0,4);
if (score < bestScore) { bestScore=score; bestNx=nx; bestNy=ny; }
}
if (bestNx==x && bestNy==y) continue;
uint8_t nd = next[bestNy][bestNx];
if (nd + 1 < d) { next[y][x]--; next[bestNy][bestNx]++; }
else if (w.wind.strength>=3 && r.oneIn(7) && nd < d) { next[y][x]--; next[bestNy][bestNx]++; }
else if (r.oneIn(12) && nd < d) { next[y][x]--; next[bestNy][bestNx]++; }
}
for (int y=0;y<H;++y) for (int x=0;x<W;++x) next[y][x] = (uint8_t)std::min<int>(7, next[y][x]);
}
static void waterSinks(Zcac& w, Rng& r, Zcdg s) {
float evap = 0.00006f;
if (s == ZCDS) evap *= 1.6f;
if (s == ZCDU) evap *= 0.55f;
if (w.zcdf.state == CLEAR) evap *= 1.35f;
if (w.zcdf.state == ZCDP) evap *= 0.95f;
if (w.zcdf.state == ZCDH) evap *= 0.45f;
if (w.zcdf.state == ZCDN) evap *= 0.35f;
evap *= (1.0f + 0.10f * (float)w.wind.strength);
float infil = 0.00012f;
if (w.zccl == ZCDE) infil *= 0.85f;
if (w.zccl == ZCCO) infil *= 1.85f;
if (s == ZCDS) infil *= 1.15f;
if (s == ZCDU) infil *= 0.75f;
float edgeDrain = 0.0016f;
if (w.zccl == ZCDA) edgeDrain *= 0.60f;
if (w.zccl == ZCDE) edgeDrain *= 0.70f;
{
float over = wetFraction(w) -
(zcclWetTarget(w.zccl) + (w.zccv ? 0.30f : 0.f));
if (over > 0.f) {
float boost = 1.0f + 14.0f * over;
evap *= boost;
infil *= boost;
edgeDrain *= boost;
}
}
for (int y=0; y<H; ++y) for (int x=0; x<W; ++x) {
uint8_t &d = w.water[y][x];
if (d == 0) continue;
uint8_t alt = w.height[y][x];
int nmin = 255;
for (int oy=-1; oy<=1; ++oy) for (int ox=-1; ox<=1; ++ox) {
if (!ox && !oy) continue;
int nx=x+ox, ny=y+oy;
if (!inBounds(nx,ny)) continue;
nmin = std::min<int>(nmin, (int)w.height[ny][nx]);
}
bool basin = ((int)alt + 2 <= nmin);
float retain = 1.0f;
if (alt < 90) retain *= 0.75f;
if (basin) retain *= 0.35f;
if (d >= 4) retain *= 0.55f;
if (d <= 2) {
char t = w.terrain[y][x];
bool porous =
(t=='.' || t==',' || t=='"' || t==';' || t=='#' || t==':' || t=='d' ||
t=='m' || t=='f' || t=='+' || t=='&' || t=='!' || t=='$' || isZcaq(t));
if (porous && r.u01() < infil*retain) {
d--;
int mm = (int)w.zced[y][x] + 22;
if (mm > 255) mm = 255;
w.zced[y][x] = (uint8_t)mm;
continue;
}
}
if (r.u01() < evap*retain) {
d--;
int mm = (int)w.zced[y][x] + 6;
if (mm > 255) mm = 255;
w.zced[y][x] = (uint8_t)mm;
continue;
}
bool nearEdge = (x < 2 || y < 2 || x > W-3 || y > H-3);
if (nearEdge && d <= 3 && r.u01() < edgeDrain*retain) {
d--;
continue;
}
if (!w.zccv && (x == 0 || y == 0 || x == W-1 || y == H-1) &&
r.u01() < 0.05f) {
d--;
continue;
}
}
}
static void stepCity(Zcac& w, Rng& r, int tick) {
const int lots = std::max(1, (W * H) / 900);
for (int k = 0; k < lots; ++k) {
int x = r.i(0, W - 1), y = r.i(0, H - 1);
if (w.water[y][x] > 0) continue;
char t = w.terrain[y][x];
int h = (int)w.height[y][x];
int tallNear = 0, greenNear = 0;
for (int oy = -2; oy <= 2; ++oy) for (int ox = -2; ox <= 2; ++ox) {
int nx = x + ox, ny = y + oy;
if (!inBounds(nx, ny) || (!ox && !oy)) continue;
char n = w.terrain[ny][nx];
if (isCityBuilding(n) && w.height[ny][nx] > (uint8_t)h) ++tallNear;
if (isZcau(n) || isZcaq(n)) ++greenNear;
}
if (t == CITY_LOT) {
if (r.oneIn(greenNear > 3 ? 40 : 260)) { w.terrain[y][x] = ','; continue; }
if (r.oneIn(90)) {
w.terrain[y][x] = (tallNear > 6) ? CITY_MID : CITY_LOW;
w.height[y][x] = (uint8_t)std::clamp(
CITY_BASE_H + (tallNear > 6 ? 10 : 3) * CITY_STOREY, CITY_BASE_H, 255);
}
continue;
}
if (isCityBuilding(t)) {
if (r.oneIn(1400) && tallNear >= 8) {
char up = (t == CITY_LOW) ? CITY_MID
: (t == CITY_MID) ? (r.oneIn(2) ? CITY_GLASS : CITY_TOWER)
: t;
if (up != t) {
w.terrain[y][x] = up;
w.height[y][x] = (uint8_t)std::min(255, h + 6 * CITY_STOREY);
} else if (h < 250) {
w.height[y][x] = (uint8_t)std::min(255, h + CITY_STOREY);
}
}
else if (r.oneIn(9000)) {
w.terrain[y][x] = CITY_LOT;
w.height[y][x] = CITY_GROUND;
}
continue;
}
if (t == CITY_NEON) {
if (r.oneIn(3000)) w.terrain[y][x] = CITY_LOW;
continue;
}
if (t == CITY_WALK && greenNear >= 4 && r.oneIn(2200)) w.terrain[y][x] = ',';
if ((t == ',' || t == '"') && greenNear <= 1 && r.oneIn(2600) &&
(int)w.height[y][x] <= CITY_PARK_H)
w.terrain[y][x] = CITY_WALK;
}
(void)tick;
}
static void stepTerrain(Zcac& w, Rng& r, Zcdg s, int tick) {
Grid next = w.terrain;
float springBoost = (s==SPRING) ? 1.35f : 1.0f;
float zcdtZcav = (s==ZCDT) ? 1.35f : 1.0f;
float zcduSlow = (s==ZCDU) ? 1.55f : 1.0f;
float zcdhBoost = (w.zcdf.state==ZCDH || w.zcdf.state==ZCDN) ? (1.0f + 0.7f*w.zcdf.zcdhStrength) : 1.0f;
bool anyFire = false;
for (int y=0; y<H && !anyFire; ++y)
anyFire = (w.terrain[y].find('*') != std::string::npos);
for (int y=0; y<H; ++y) for (int x=0; x<W; ++x) {
if (w.water[y][x] > 0) {
if (w.terrain[y][x] == '*') next[y][x] = 'x';
if (w.terrain[y][x] == ZCAP_ZCEF && r.oneIn(700)) next[y][x] = '.';
if (w.water[y][x] <= 2 && (w.terrain[y][x]=='.' || w.terrain[y][x]==',' || w.terrain[y][x]==';')) {
int boost = (w.zccl==ZCDA || w.zccl==ZCDE) ? 1 : 0;
boost += (w.zcdf.state==ZCDH || w.zcdf.state==ZCDN) ? 1 : 0;
int chance = 520 - 80*boost;
uint32_t hh = hash3((uint32_t)(x + tick/17), (uint32_t)(y - tick/23), 0x4B454C50u);
if (chance > 60 && (hh % (uint32_t)chance)==0u) next[y][x] = ZCAP_ZCEF;
}
continue;
}
char c = w.terrain[y][x];
if (c == ZCAP_ZCEF) {
if (r.oneIn(12)) next[y][x] = (r.oneIn(2) ? ',' : '.');
continue;
}
if (c == 'C') {
if (r.oneIn(160)) next[y][x] = 's';
continue;
}
if (c == 'V') continue;
uint8_t alt = w.height[y][x];
float altGrow = 1.0f;
if (alt > 220) altGrow *= 0.45f;
else if (alt > 200) altGrow *= 0.65f;
else if (alt < 80) altGrow *= 1.25f;
if (c=='*') { next[y][x] = (r.oneIn(3) ? 'x' : '*'); continue; }
if (c=='x') {
int wet = countNeighborsWater(w.water, x, y);
if (wet>0 && r.oneIn(6)) next[y][x]=',';
else if (r.oneIn((int)(35*zcduSlow))) next[y][x]='.';
continue;
}
if (anyFire && isZcau(c)) {
bool ignite = false;
for (int dy=-1; dy<=1 && !ignite; ++dy) for (int dx=-1; dx<=1 && !ignite; ++dx) {
if (dx==0 && dy==0) continue;
int nx=x+dx, ny=y+dy;
if (!inBounds(nx,ny)) continue;
if (w.terrain[ny][nx]=='*') {
int dot = dx*w.wind.dx + dy*w.wind.dy;
int boost = 0;
if (w.wind.strength>0) boost += std::max(0, dot)*w.wind.strength;
if (w.zcdf.state==ZCDN) boost += 2;
int denom = std::max(2, (int)(10 - boost));
if (w.zccl==ZCDE && w.zcdf.state==ZCDN) denom = std::max(2, denom-1);
if (r.oneIn(denom)) ignite = true;
}
}
if (ignite) { next[y][x]='*'; continue; }
}
int wet=0, g=0, tg=0, sh=0, tr=0, flo=0, zcam=0, zcao=0;
for (int dy=-1; dy<=1; ++dy) for (int dx=-1; dx<=1; ++dx) {
if (dx==0 && dy==0) continue;
int nx=x+dx, ny=y+dy;
if (!inBounds(nx,ny)) continue;
if (w.water[ny][nx] > 0) wet++;
switch (w.terrain[ny][nx]) {
case ',': g++; break;
case '"': tg++; break;
case '#': sh++; break;
case 'T': case 'Y': case 'P': tr++; break;
case 'f': case '+': case '&': case '!': case '$': flo++; break;
case ';': zcam++; break;
case ':': zcao++; break;
default: break;
}
}
if (c=='.') {
int zcec = wet*3 + g + tg + flo + zcam;
float p = 0.0032f * zcec * w.bw.growRate * springBoost * zcdhBoost * altGrow / zcduSlow;
if (w.zccl==ZCDE) p *= 1.25f;
if (zcec>0 && r.u01() < p) next[y][x] = ',';
if (wet>0 && r.u01() < 0.05f * w.bw.zcanChance * zcdhBoost / zcduSlow) next[y][x] = ':';
continue;
}
if (c=='^') {
if (wet>0 && r.oneIn((int)(220 / (w.bw.growRate*zcdhBoost)))) next[y][x] = ',';
continue;
}
if (c==':') {
if (wet==0 && r.oneIn((int)(18*zcduSlow))) next[y][x]='.';
if (wet>0 && r.oneIn(40)) {
int nx=x+r.i(-1,1), ny=y+r.i(-1,1);
if (inBounds(nx,ny) && w.water[ny][nx]==0 && w.terrain[ny][nx]=='.') next[ny][nx]=':';
}
continue;
}
if (c==';') {
if (wet==0 && r.oneIn((int)(30*zcduSlow))) next[y][x]=',';
if (wet>0 && r.oneIn((int)(55 / (springBoost*zcdhBoost)))) {
int nx=x+r.i(-1,1), ny=y+r.i(-1,1);
if (inBounds(nx,ny) && w.water[ny][nx]==0 && (w.terrain[ny][nx]==',' || w.terrain[ny][nx]=='.')) next[ny][nx]=';';
}
continue;
}
if (c=='d') {
if (wet==0) {
int mm = (int)w.zced[y][x];
bool dryAir = (w.zcdf.state==CLEAR || w.zcdf.state==ZCDP);
int denom = 140;
if (w.zccl==ZCCN) denom = 65;
if (w.zccl==ZCCP) denom = 55;
if (w.zccl==ZCDA) denom = 190;
if (w.zccl==ZCDE) denom = 150;
if (w.zccl==ZCCO) denom = 28;
if (mm < 50 && dryAir && r.oneIn(std::max(10, (int)(denom*zcduSlow)))) next[y][x] = (r.oneIn(3)?',':'.');
}
if (wet>1 && w.zccl==ZCDA && r.oneIn(90)) {
int nx=x+r.i(-1,1), ny=y+r.i(-1,1);
if (inBounds(nx,ny) && w.water[ny][nx]==0 && w.terrain[ny][nx]=='.') next[ny][nx]='d';
}
continue;
}
if (c=='$') {
if (s==ZCDS && wet>0 && r.oneIn(900)) {
int nx=x+r.i(-1,1), ny=y+r.i(-1,1);
if (inBounds(nx,ny) && w.water[ny][nx]==0 && (w.terrain[ny][nx]==',' || w.terrain[ny][nx]==';')) next[ny][nx]='$';
}
if (r.oneIn(350)) next[y][x]='#';
if (s==ZCDU && r.oneIn(80)) next[y][x]='#';
continue;
}
if (c==',') {
{
uint32_t bh2 = hash3((uint32_t)x, (uint32_t)y, 0xB100E5u);
int thresh = 95 + (int)(bh2 % 55u);
if (w.zccl==ZCCO && (int)w.zced[y][x] > thresh && r.oneIn(400))
next[y][x] = (r.oneIn(4) ? '&' : 'f');
}
if ((g+tg)>=4 && r.oneIn((int)(90*zcduSlow))) next[y][x]='"';
float zcahScale = (alt > 200) ? 0.35f : 1.0f;
if (wet>0 && r.u01() < (0.005f * springBoost * zcdhBoost * w.bw.zcaiRate * zcahScale)) {
float t = r.u01();
if (t < 0.05f * w.bw.bigZcahChance) next[y][x] = '!';
else if (t < 0.16f * w.bw.bigZcahChance) next[y][x] = '&';
else next[y][x] = (r.oneIn(2) ? 'f' : '+');
}
if (wet>0 && r.oneIn((int)(260 / (springBoost*zcdhBoost)))) next[y][x]=';';
if ((wet+g+tg+zcao)==0 && r.oneIn((int)(75*zcduSlow))) next[y][x]='.';
continue;
}
if (c=='"') {
if ((g+tg)>=5 && r.oneIn((int)(140*zcduSlow))) next[y][x]='#';
if (wet>0 && r.u01() < (0.004f * springBoost * zcdhBoost * w.bw.zcaiRate)) {
float t=r.u01();
if (t < 0.10f*w.bw.bigZcahChance) next[y][x]='&';
else next[y][x] = (r.oneIn(2)?'f':'+');
}
if (wet==0 && r.oneIn((int)(120*zcduSlow))) next[y][x]=',';
continue;
}
if (c=='#') {
if ((sh+tr)>=3 && wet>0 && r.oneIn((int)(280*zcduSlow)))
next[y][x]=(w.zccl==ZCDE ? (r.oneIn(2)?'P':(r.oneIn(2)?'T':'Y')) : (r.oneIn(2)?'T':'Y'));
if (wet==0 && r.oneIn((int)(170*zcduSlow))) next[y][x]='"';
if (wet>0 && r.u01() < 0.006f * zcdtZcav * zcdhBoost * w.bw.zcavChance) next[y][x]='m';
if (s==ZCDS && r.oneIn(2000) && w.zccl!=ZCCP) next[y][x]='$';
continue;
}
if (isZcaq(c)) {
if (wet>0 && r.oneIn((int)(230 / (zcdhBoost)))) {
int nx=x+r.i(-1,1), ny=y+r.i(-1,1);
if (inBounds(nx,ny) && w.water[ny][nx]==0 && (w.terrain[ny][nx]=='.'||w.terrain[ny][nx]==',')) {
int pick = r.i(1, 10);
if (pick <= 3) next[ny][nx]='m';
else if (pick <= 5) next[ny][nx]=';';
else if (pick <= 7) next[ny][nx]='$';
else if (pick == 8) next[ny][nx]='!';
else next[ny][nx]=(r.oneIn(2)?'f':'+');
}
}
if (wet==0 && r.oneIn((int)(1400*zcduSlow))) next[y][x]='#';
if (r.oneIn(9000)) next[y][x]='#';
continue;
}
if (c=='m') {
if (wet==0 && tr==0 && r.oneIn((int)(28*zcduSlow))) next[y][x]='.';
if ((wet+tr)>=2 && r.u01() < 0.02f * zcdtZcav * zcdhBoost * w.bw.zcavChance) {
int nx=x+r.i(-1,1), ny=y+r.i(-1,1);
if (inBounds(nx,ny) && w.water[ny][nx]==0 && (w.terrain[ny][nx]=='.'||w.terrain[ny][nx]==',')) next[ny][nx]='m';
}
continue;
}
if (c=='f' || c=='+' || c=='&' || c=='!' ) {
int fade = 170;
if (s==ZCDU) fade = 70;
if (s==SPRING) fade = 230;
if (w.zcdf.state==ZCDN) fade = std::max(40, fade-30);
if (w.zccl==ZCDE) fade = (int)(fade * 1.25f);
if (r.oneIn((int)(fade*zcduSlow))) next[y][x] = (r.oneIn(2)?',':'.');
if (wet>0 && (g+tg+zcam)>=3 && r.u01() < 0.0045f * springBoost * zcdhBoost * w.bw.zcaiRate) {
int nx=x+r.i(-1,1), ny=y+r.i(-1,1);
if (inBounds(nx,ny) && w.water[ny][nx]==0 && (w.terrain[ny][nx]==','||w.terrain[ny][nx]=='"'||w.terrain[ny][nx]==';')) {
float t=r.u01();
if (t < 0.06f*w.bw.bigZcahChance) next[ny][nx]='!';
else if (t < 0.18f*w.bw.bigZcahChance) next[ny][nx]='&';
else next[ny][nx]=(r.oneIn(2)?'f':'+');
}
}
continue;
}
}
w.terrain.swap(next);
}
static void zcdq(Zcac& w, Rng& r, std::string& banner) {
banner = S(122);
int strikes = 2 + r.i(0, 4);
for (int s=0; s<strikes; ++s) {
int cx=r.i(0,W-1), cy=r.i(0,H-1);
for (int k=0; k<260; ++k) {
int x=cx+r.i(-20,20), y=cy+r.i(-12,12);
if (!inBounds(x,y)) continue;
if (w.water[y][x] > 0) continue;
if (isZcau(w.terrain[y][x]) && r.oneIn(2)) w.terrain[y][x]='*';
}
}
}
static void chaosAlien(Zcac& w, Rng& r, std::string& banner) {
banner = S(123);
for (int tries=0; tries<800; ++tries) {
int x=r.i(0,W-1), y=r.i(0,H-1);
if (w.water[y][x]>0) continue;
if (w.entities[y][x]==' ') { w.entities[y][x]='A'; break; }
}
for (int k=0; k<340; ++k) {
int x=r.i(0,W-1), y=r.i(0,H-1);
if (r.oneIn(9)) w.water[y][x] = (uint8_t)r.i(0,7);
if (w.water[y][x]==0) {
char &t = w.terrain[y][x];
if (t=='.' && r.oneIn(3)) t=',';
else if (t==',' && r.oneIn(3)) t=(r.oneIn(2)?'"':(r.oneIn(2)?';':':'));
else if (t=='"' && r.oneIn(5)) t='#';
else if (t=='#' && r.oneIn(6)) t=(r.oneIn(2)?'T':'Y');
else if (isZcaq(t) && r.oneIn(18)) t='*';
else if (t==',' && r.oneIn(20)) t='!';
}
}
}
static void maybeChaos(Zcac& w, Rng& r, std::string& banner, Zcdg s) {
int base = (w.zccl==ALIEN) ? 900 : (w.zccl==ZCDE ? 1100 : 1400);
if (!r.oneIn(base)) { banner = S(124); return; }
int roll = r.i(1, 100);
if (s==SPRING) {
if (roll <= 55) banner = S(125);
else if (roll <= 65) chaosAlien(w,r,banner);
else banner = S(126);
} else if (s==ZCDS) {
if (roll <= 45) banner = S(127);
else if (roll <= 70) chaosAlien(w,r,banner);
else banner = S(128);
} else if (s==ZCDT) {
if (roll <= 35) banner = S(129);
else if (roll <= 55) chaosAlien(w,r,banner);
else banner = S(130);
} else {
if (roll <= 20) chaosAlien(w,r,banner);
else banner = S(131);
}
}
static void agentsInitFromGrid(Zcac& w, Rng& r){
w.agents.clear();
int nextId=0;
for(int y=0;y<H;++y){
for(int x=0;x<W;++x){
char g = w.entities[y][x];
if(g=='.' || g==' ') continue;
Agent a; a.id=nextId++; a.x=x; a.y=y; a.zcef=g; a.zcad = pickZcclZcad(w.zccl, r);
a.zcbd = r.u01()*0.5f;
a.zcbh = r.u01()*0.5f;
a.stress = r.u01()*0.2f;
a.health = 0.8f + r.u01()*0.2f;
w.agents.push_back(a);
}
}
}
static inline bool cellPassableForAgent(const Zcac& w, int x, int y){
if(!inBounds(x,y)) return false;
char t = w.terrain[y][x];
if(t=='#') return false;
return true;
}
static void ensureLegendaryCouple(Zcac& w, Rng& r){
bool haveA=false, haveB=false;
for(const auto& a: w.agents){
if(a.flags & AGF_LEGEND_A) haveA=true;
if(a.flags & AGF_LEGEND_B) haveB=true;
}
auto spawnLegend = [&](uint8_t flag){
int cx = W/2, cy = H/2;
for(int tries=0; tries<4000; ++tries){
int x = (tries<500) ? clampi(cx + (int)r.irange(-20,20), 0, W-1) : r.irange(0,W-1);
int y = (tries<500) ? clampi(cy + (int)r.irange(-12,12), 0, H-1) : r.irange(0,H-1);
if(!cellPassableForAgent(w,x,y)) continue;
bool occ=false;
for(const auto& a: w.agents){ if(a.x==x && a.y==y) { occ=true; break; } }
if(occ) continue;
Agent a;
a.id = (int)w.agents.size() ? (w.agents.back().id + 1) : 999999;
a.x=x; a.y=y;
a.zcef = (flag==AGF_LEGEND_A)? 'Y':'Z';
a.zcad = pickZcclZcad(w.zccl, r);
a.zcbd = r.u01()*0.2f;
a.zcbh = r.u01()*0.2f;
a.stress = r.u01()*0.1f;
a.fatigue = r.u01()*0.2f;
a.health = 1.0f;
a.flags |= flag;
w.agents.push_back(a);
return;
}
};
if(!haveA) spawnLegend(AGF_LEGEND_A);
if(!haveB) spawnLegend(AGF_LEGEND_B);
}
static void agentsWriteToGrid(Zcac& w, int tick){
for(int y=0;y<H;++y) for(int x=0;x<W;++x) w.entities[y][x]=' ';
for(auto &a: w.agents){
if(!inBounds(a.x,a.y)) continue;
w.entities[a.y][a.x]=zcadDisplayZcef(a.zcad, w.zccl, tick, (a.flags&AGF_LEGEND_A)!=0, (a.flags&AGF_LEGEND_B)!=0);
}
}
float clamp01(float v){ return v<0.f?0.f:(v>1.f?1.f:v); }
static void applyRippleChaos(Zcac& w, Rng& r, int tick) {
if (g_ripples.empty()) return;
for (const auto& rp : g_ripples) {
float ring = rp.speed * rp.t;
const float chaos = rp.chaos * g_alea.chaos;
for (auto& agent : w.agents) {
float rx = float(agent.x - rp.cx);
float ry = float(agent.y - rp.cy);
float dist = std::sqrt(rx * rx + ry * ry);
float delta = std::fabs(dist - ring);
if (delta > rp.width) continue;
float strength =
(1.0f - delta / std::max(0.001f, rp.width)) * rp.amp;
if (dist < 0.001f) {
rx = 1.0f;
ry = 0.0f;
dist = 1.0f;
}
float nx = rx / dist;
float ny = ry / dist;
int push = (strength > 1.6f) ? 2 : 1;
int nextX = clampi(agent.x + (int)std::lround(nx * push), 0, W - 1);
int nextY = clampi(agent.y + (int)std::lround(ny * push), 0, H - 1);
if (!isZccz(agent.zcef) && w.water[nextY][nextX] > 5) {
if (std::fabs(nx) > std::fabs(ny)) {
nextY = clampi(nextY + (r.oneIn(2) ? 1 : -1), 0, H - 1);
} else {
nextX = clampi(nextX + (r.oneIn(2) ? 1 : -1), 0, W - 1);
}
}
agent.x = nextX;
agent.y = nextY;
agent.stress = clamp01(agent.stress + 0.10f * strength * chaos);
if (r.u01() < 0.10f * chaos) agent.flags |= AGF_PANIC;
if (r.u01() < 0.08f * chaos) {
agent.zcbd = clamp01(agent.zcbd + 0.05f * chaos);
agent.zcbh = clamp01(agent.zcbh + 0.05f * chaos);
}
}
for (int i = 0; i < 10; ++i) {
float angle = float(r.u01() * 6.2831853);
float radius = ring + (r.u01() * 2.0f - 1.0f) * rp.width;
int x = rp.cx + (int)std::lround(std::cos(angle) * radius);
int y = rp.cy + (int)std::lround(std::sin(angle) * radius);
if (!inBounds(x, y)) continue;
float p = rp.chaos * g_alea.chaos;
if (r.u01() < 0.25f * p) {
int depth = (int)w.water[y][x];
depth += (r.oneIn(2) ? 1 : -1);
w.water[y][x] = (uint8_t)clampi(depth, 0, 7);
}
if (r.u01() < 0.18f * p) {
static const char kOverlayChoices[] = {'~', '`', '*', '+', ';', '"', ':', '.'};
w.overlay[y][x] = kOverlayChoices[r.irange(0, (int)(sizeof(kOverlayChoices) - 1))];
}
if (r.u01() < 0.08f * p) {
char& terrain = w.terrain[y][x];
if (terrain == '.') terrain = ',';
else if (terrain == ',') terrain = '"';
else if (terrain == '"') terrain = ';';
else if (terrain == ';') terrain = '.';
}
}
}
(void)tick;
}
static inline float waterNearby01(const Zcac& w,int x,int y){
int wet=0, tot=0;
for(int dy=-1;dy<=1;++dy) for(int dx=-1;dx<=1;++dx){
if(dx==0 && dy==0) continue;
int nx=x+dx, ny=y+dy;
if(!inBounds(nx,ny)) continue;
tot++;
if(w.water[ny][nx]>0) wet++;
}
return tot? (float)wet/(float)tot : 0.f;
}
static inline int nearestZcayDist(const Zcac& w,int x,int y,int radius){
int best = radius + 1;
for (const auto &p : w.agents) {
if (!isZcay(p.zcef)) continue;
int dx = p.x - x;
int dy = p.y - y;
int d = std::abs(dx) + std::abs(dy);
if (d > radius) continue;
if (d < best) best = d;
}
return best;
}
static inline void moveRandom(Rng& r,int &x,int &y){
static const int dirs[8][2]={{1,0},{-1,0},{0,1},{0,-1},{1,1},{-1,1},{1,-1},{-1,-1}};
int k=r.irange(0,7);
x+=dirs[k][0]; y+=dirs[k][1];
}
static void maybeZcdzAgents(Zcac& w, Rng& r) {
const int cap = (W * H) / 300;
if ((int)w.agents.size() >= cap) return;
int denom = (int)std::max(2.0f, 8.0f / std::max(0.1f, g_alea.spawnChance));
if (!r.oneIn(denom)) return;
char zcef = 'r';
float u = r.u01();
if (u < 0.15f) zcef = 'n';
else if (u < 0.32f) zcef = 'v';
for (int tries = 0; tries < 60; ++tries) {
int side = r.irange(0, 3);
int x = (side == 0) ? 0 : (side == 1) ? W - 1 : r.irange(0, W - 1);
int y = (side == 2) ? 0 : (side == 3) ? H - 1 : r.irange(0, H - 1);
uint8_t depth = w.water[y][x];
char resolved = zcef;
if (depth > 2) resolved = (r.oneIn(2) ? '>' : '<');
else if (depth > 0 && !isZcbm(zcef)) continue;
if (!cellPassableForAgent(w, x, y)) continue;
Agent a;
a.id = w.agents.empty() ? 1 : (w.agents.back().id + 1);
a.x = x;
a.y = y;
a.zcef = resolved;
a.zcad = pickZcclZcad(w.zccl, r);
a.zcbd = r.u01() * 0.4f;
a.zcbh = r.u01() * 0.4f;
a.fatigue = r.u01() * 0.3f;
a.stress = r.u01() * 0.2f;
a.health = 0.85f + r.u01() * 0.15f;
w.agents.push_back(a);
return;
}
}
static void stepEntities(Zcac& w, Rng& r, int tick) {
if (w.agents.empty()) agentsInitFromGrid(w, r);
bool doUpdate = (tick % 6) == 0;
if (doUpdate) {
maybeZcdzAgents(w, r);
for (auto &a : w.agents) {
float dt = 0.1f;
float zcclZcbh = (w.zccl==ZCCO) ? 1.6f : (w.zccl==ZCDE?0.9f:1.0f);
float zcclZcbd = (w.zccl==ZCCP) ? 1.15f : 1.0f;
a.zcbd = clamp01(a.zcbd + (0.020f*zcclZcbd) * dt);
a.zcbh = clamp01(a.zcbh + (0.030f*zcclZcbh) * dt);
a.stress = clamp01(a.stress - 0.050f * dt);
if (a.zcad == ZCAE_ZCCF) {
for (auto &b : w.agents) {
if (&b==&a) continue;
int d = std::abs(b.x-a.x) + std::abs(b.y-a.y);
if (d<=1) {
b.stress = clamp01(b.stress + 0.10f*dt);
b.zcbh = clamp01(b.zcbh + 0.04f*dt);
a.zcbd = clamp01(a.zcbd - 0.03f*dt);
}
}
} else if (a.zcad == ZCAE_ENGINEER) {
if (r.oneIn(30)) {
if (w.water[a.y][a.x]>0 && w.water[a.y][a.x]<3) {
if (isZcbgZcaf(w.terrain[a.y][a.x])==false && r.oneIn(2)) w.terrain[a.y][a.x] = '"';
} else if (w.water[a.y][a.x]==0 && r.oneIn(3)) {
w.water[a.y][a.x] = 1;
}
a.stress = clamp01(a.stress - 0.04f*dt);
}
} else if (a.zcad == ZCAE_ZCCJ) {
int near=0;
for (auto &b : w.agents) {
if (&b==&a) continue;
if (b.zcad != ZCAE_ZCCJ) continue;
int d = std::abs(b.x-a.x) + std::abs(b.y-a.y);
if (d<=4) near++;
}
if (near>=3) a.stress = clamp01(a.stress - 0.06f*dt);
else a.stress = clamp01(a.stress + 0.03f*dt);
} else if (a.zcad == ZCAE_ZCCG) {
if (!g_ripples.empty()) a.stress = clamp01(a.stress + 0.03f*dt);
a.fatigue = clamp01(a.fatigue - 0.02f*dt);
} else if (a.zcad == ZCAE_MYSTIC) {
if (r.oneIn(40)) {
float j = (r.u01()<0.5f) ? -0.25f : 0.25f;
a.stress = clamp01(a.stress + j);
a.zcbd = clamp01(a.zcbd + 0.10f*(r.u01()-0.5f));
}
} else if (a.zcad == ZCAE_ZCCI) {
if (!g_ripples.empty()) {
const Ripple& rp = g_ripples.back();
int d = std::abs(a.x - rp.cx) + std::abs(a.y - rp.cy);
if (d<6) {
a.stress = clamp01(a.stress - 0.08f*dt);
a.zcbd = clamp01(a.zcbd + 0.02f*dt);
}
}
} else if (a.zcad == ZCAE_ZCCH) {
int pack=0;
for (auto &b : w.agents) {
if (b.zcad!=ZCAE_ZCCH) continue;
int d=std::abs(b.x-a.x)+std::abs(b.y-a.y);
if (d<=5) pack++;
}
if (pack>=3) a.stress = clamp01(a.stress - 0.05f*dt);
}
int pd = nearestZcayDist(w, a.x, a.y, 8);
if (!isZcay(a.zcef) && pd <= 6) {
float threat = (6 - pd) / 6.0f;
a.stress = clamp01(a.stress + (0.45f * threat) * dt);
if (a.stress > 0.75f) a.flags |= 1;
} else {
a.flags &= ~1;
}
if (!isZccz(a.zcef)) {
float wet01 = waterNearby01(w, a.x, a.y);
if (wet01 > 0.3f) a.zcbh = clamp01(a.zcbh - (0.25f*wet01) * dt);
} else {
a.zcbh = clamp01(a.zcbh - 0.40f * dt);
}
char &tile = w.terrain[a.y][a.x];
if (isZcax(a.zcef) && isZcbgZcaf(tile)) {
a.zcbd = clamp01(a.zcbd - 0.30f * dt);
tile = zcal(tile);
a.stress = clamp01(a.stress - 0.05f * dt);
}
float harm = 0.0f;
if (a.zcbd > 0.92f) harm += (a.zcbd - 0.92f) * 0.6f;
if (a.zcbh > 0.90f) harm += (a.zcbh - 0.90f) * 0.9f;
if ((a.flags & 1) && a.stress > 0.8f) harm += 0.15f * (a.stress - 0.8f);
a.health = clamp01(a.health - harm * dt);
if (isLegendary(a)) { a.health = std::max(a.health, 0.12f); a.stress = clamp01(a.stress * 0.985f); }
if (isZcay(a.zcef)) {
for (auto &zcbb : w.agents) {
if (&zcbb==&a) continue;
if (isZcay(zcbb.zcef)) continue;
int d = std::abs(zcbb.x - a.x) + std::abs(zcbb.y - a.y);
if (d==1 && r.oneIn(8)) {
zcbb.health = clamp01(zcbb.health - 0.25f);
zcbb.stress = clamp01(zcbb.stress + 0.6f);
zcbb.flags |= 1;
}
}
}
if (a.zcbd < 0.35f && a.zcbh < 0.35f && a.stress < 0.35f) {
a.health = clamp01(a.health + 0.06f * dt);
}
a.mood = MOOD_CALM;
float best = a.stress;
if (a.zcbh > best) { best = a.zcbh; a.mood = MOOD_ZCBI; }
if (a.zcbd > best) { best = a.zcbd; a.mood = MOOD_ZCBE; }
if (a.stress > 0.70f) a.mood = MOOD_FEARFUL;
if (a.health < 0.25f && a.stress > 0.6f) a.mood = MOOD_ENRAGED;
if (a.zcbd < 0.25f && a.zcbh < 0.25f && a.stress < 0.20f) a.mood = MOOD_EUPHORIC;
int ox=a.x, oy=a.y;
int nx=a.x, ny=a.y;
{
float dl = zcdvNow(tick).level;
bool urgent = (a.flags & 1) || a.zcbd > 0.75f || a.zcbh > 0.75f;
if (!urgent && dl < 0.6f) {
float restChance = (0.6f - dl) / 0.6f * 0.75f;
if (r.u01() < restChance) {
a.intent = INTENT_WANDER;
a.fatigue = clamp01(a.fatigue - 0.05f * dt);
continue;
}
}
}
if (a.flags & 1) {
a.intent = INTENT_FLEE;
int bestDx=0, bestDy=0, bestScore=-999;
for(int dy=-1;dy<=1;++dy) for(int dx=-1;dx<=1;++dx){
if(dx==0 && dy==0) continue;
int tx=a.x+dx, ty=a.y+dy;
if(!inBounds(tx,ty)) continue;
if(!isZccz(a.zcef) && w.water[ty][tx]>2) continue;
int d = nearestZcayDist(w, tx, ty, 8);
int score = d;
if(score>bestScore){ bestScore=score; bestDx=dx; bestDy=dy; }
}
nx=a.x+bestDx; ny=a.y+bestDy;
} else if (a.zcbh > 0.65f && !isZccz(a.zcef)) {
a.intent = INTENT_DRINK;
int bestDx=0,bestDy=0; float best=waterNearby01(w,a.x,a.y);
for(int dy=-1;dy<=1;++dy) for(int dx=-1;dx<=1;++dx){
if(dx==0 && dy==0) continue;
int tx=a.x+dx, ty=a.y+dy;
if(!inBounds(tx,ty)) continue;
float w01=waterNearby01(w,tx,ty);
if(w01>best){ best=w01; bestDx=dx; bestDy=dy; }
}
nx=a.x+bestDx; ny=a.y+bestDy;
if(best<0.34f && r.oneIn(3)) moveRandom(r,nx,ny);
} else if (a.zcbd > 0.65f && isZcax(a.zcef)) {
a.intent = INTENT_ZCBF;
int bestDx=0,bestDy=0; int bestScore=-999;
for(int dy=-1;dy<=1;++dy) for(int dx=-1;dx<=1;++dx){
if(dx==0 && dy==0) continue;
int tx=a.x+dx, ty=a.y+dy;
if(!inBounds(tx,ty)) continue;
if(!isZccz(a.zcef) && w.water[ty][tx]>2) continue;
int score = isZcbgZcaf(w.terrain[ty][tx]) ? 2 : 0;
score += (w.water[ty][tx]==0)?1:0;
if(score>bestScore){ bestScore=score; bestDx=dx; bestDy=dy; }
}
nx=a.x+bestDx; ny=a.y+bestDy;
if(bestScore<=0 && r.oneIn(3)) moveRandom(r,nx,ny);
} else {
a.intent = INTENT_WANDER;
if (r.oneIn(3)) moveRandom(r,nx,ny);
}
if (isZccz(a.zcef)) {
if (!inBounds(nx,ny) || w.water[ny][nx]==0) { nx=a.x; ny=a.y; }
} else {
if (!inBounds(nx,ny)) { nx=a.x; ny=a.y; }
}
a.x=nx; a.y=ny;
if (a.x!=ox || a.y!=oy) a.fatigue = clamp01(a.fatigue + 0.08f * dt);
else a.fatigue = clamp01(a.fatigue - 0.04f * dt);
if (a.x!=ox || a.y!=oy) {
StepEvent ev; ev.x=a.x; ev.y=a.y; ev.dx=a.x-ox; ev.dy=a.y-oy; ev.zcef=a.zcef;
ev.strength = (std::abs(ev.dx)+std::abs(ev.dy) > 1) ? 2.f : 1.f;
g_stepEvents.push_back(ev);
}
}
int inspectId = -1;
if (g_inspectIdx >= 0 && g_inspectIdx < (int)w.agents.size())
inspectId = w.agents[g_inspectIdx].id;
w.agents.erase(std::remove_if(w.agents.begin(), w.agents.end(),
[&](const Agent& a){ return a.health <= 0.01f; }), w.agents.end());
if (inspectId >= 0) {
g_inspectIdx = -1;
for (int i = 0; i < (int)w.agents.size(); ++i) {
if (w.agents[i].id == inspectId) { g_inspectIdx = i; break; }
}
}
}
agentsWriteToGrid(w, tick);
}
static void maybeSpawnAncientZcaq(Zcac& w, Rng& r) {
int count = 0;
for (int y=0;y<H;++y) for (int x=0;x<W;++x) {
if (w.entities[y][x] != 'Q') continue;
++count;
if (r.oneIn(30000)) {
w.entities[y][x] = ' ';
w.terrain[y][x] = 'm';
--count;
}
}
if (count >= std::max(2, (W*H)/900)) return;
if (!r.oneIn(2200)) return;
for (int tries=0; tries<500; ++tries) {
int x=r.i(1, W-2), y=r.i(1, H-2);
if (w.water[y][x] > 0) continue;
if (w.entities[y][x] != ' ') continue;
int zcar = countNeighborsChar(w.terrain, x, y, 'T') + countNeighborsChar(w.terrain, x, y, 'Y') + countNeighborsChar(w.terrain, x, y, 'P');
if (zcar < 2) continue;
w.entities[y][x] = 'Q';
break;
}
}
void step(Zcac& w, Rng& r, std::string& banner, int tick) {
advanceZcclMorph(w);
clearOverlay(w);
ensureLegendaryCouple(w, r);
Zcdg s = zcdgAt(tick);
zcdyClouds(w.clouds, r, w.wind, w.zcdf, tick);
updateZcdf(w, r, tick);
updateWind(w, r, tick);
w.zcefDriftX+=w.wind.dx;
w.zcefDriftY+=w.wind.dy;
if (w.zcdf.state == ZCDN && r.oneIn(35)) zcdq(w, r, banner);
maybeChaos(w, r, banner, s);
if (w.ventX >= 0) {
if (w.eruptEnd <= tick && r.oneIn(35000)) {
w.eruptEnd = tick + 500;
banner = S(132);
}
if (w.eruptEnd > tick && r.oneIn(4)) {
int ex = w.ventX + r.i(-12, 12), ey = w.ventY + r.i(-12, 12);
if (inBounds(ex, ey) && w.water[ey][ex] == 0 && isZcau(w.terrain[ey][ex]))
w.terrain[ey][ex] = '*';
}
}
stepWater(w, r);
waterSinks(w, r, s);
stepTerrain(w, r, s, tick);
if (w.zccl == CITY) stepCity(w, r, tick);
stepEntities(w, r, tick);
applyRippleChaos(w, r, tick);
maybeSpawnAncientZcaq(w, r);
applyZcdhOverlay(w, tick);
}
}
#include <cstdint>
#include <vector>
namespace zcaa {
inline int frameWidthForCellPx(int cellPx) { return W * cellPx; }
inline int frameHeightForCellPx(int cellPx) { return H * cellPx; }
inline void renderZcacRgba(const Zcac& zcac,
int tick,
float animT,
int cellPx,
std::vector<std::uint8_t>& out) {
if (cellPx < 1) {
cellPx = 1;
}
const int frameW = frameWidthForCellPx(cellPx);
const int frameH = frameHeightForCellPx(cellPx);
out.resize(static_cast<std::size_t>(frameW) * static_cast<std::size_t>(frameH) * 4u);
for (int cy = 0; cy < H; ++cy) {
for (int cx = 0; cx < W; ++cx) {
const ZceeRGB c = zceeCellColor(zcac, cx, cy, tick, animT);
for (int py = 0; py < cellPx; ++py) {
const std::size_t rowStart =
(static_cast<std::size_t>(cy * cellPx + py) * static_cast<std::size_t>(frameW)
+ static_cast<std::size_t>(cx * cellPx)) * 4u;
std::uint8_t* p = out.data() + rowStart;
for (int px = 0; px < cellPx; ++px) {
p[0] = c.r;
p[1] = c.g;
p[2] = c.b;
p[3] = 255;
p += 4;
}
}
}
}
}
}
namespace {
struct Frame {
std::vector<std::uint8_t> pixels;
int width = 0, height = 0;
};
void buildZcabFrame(Frame& frame, double wallSeconds, int cellPx) {
static std::mutex mutex;
static zcaa::Zcac zcac;
static zcaa::Rng rng {0xDECB0Fu};
static std::string banner;
static int tick = 0;
static double lastStepSeconds = -1.0;
static bool seeded = false;
static std::vector<std::uint8_t> cached[2];
static float cachedAnimT[2] = {-1.0f, -1.0f};
static int cachedCellPx[2] = {0, 0};
static int cachedTick[2] = {-1, -1};
const int cacheSlot = (cellPx <= 1) ? 0 : 1;
std::lock_guard<std::mutex> lock(mutex);
constexpr double kStepSeconds = 1.0 / 9.0;
bool dirty = false;
if (!seeded) {
zcaa::seedZcac(zcac, rng, zcaa::ZCCN);
for (int i = 0; i < 120; ++i) {
zcaa::step(zcac, rng, banner, tick);
++tick;
}
seeded = true;
lastStepSeconds = wallSeconds;
dirty = true;
}
int steps = 0;
while (wallSeconds - lastStepSeconds >= kStepSeconds && steps < 5) {
zcaa::step(zcac, rng, banner, tick);
++tick;
lastStepSeconds += kStepSeconds;
++steps;
dirty = true;
}
if (wallSeconds - lastStepSeconds >= kStepSeconds) {
lastStepSeconds = wallSeconds;
}
const float animT = static_cast<float>(wallSeconds);
const bool animMoved = cachedAnimT[cacheSlot] < 0.0f ||
(animT - cachedAnimT[cacheSlot]) >= (1.0f / 12.0f);
if (dirty || animMoved || cached[cacheSlot].empty() ||
cachedCellPx[cacheSlot] != cellPx || cachedTick[cacheSlot] != tick) {
zcaa::renderZcacRgba(zcac, tick, animT, cellPx, cached[cacheSlot]);
cachedAnimT[cacheSlot] = animT;
cachedCellPx[cacheSlot] = cellPx;
cachedTick[cacheSlot] = tick;
}
frame.width = zcaa::frameWidthForCellPx(cellPx);
frame.height = zcaa::frameHeightForCellPx(cellPx);
frame.pixels = cached[cacheSlot];
}
void renderFitted(std::uint8_t* rgba, int w, int h, double seconds, bool small) {
std::fill(rgba, rgba + static_cast<std::size_t>(w) * h * 4, std::uint8_t {0});
for (std::size_t i = 3; i < static_cast<std::size_t>(w) * h * 4; i += 4) rgba[i] = 255;
if (!textOpen()) return;
Frame f;
buildZcabFrame(f, seconds, small ? 1 : std::clamp(w / zcaa::W, 1, 24));
if (f.width <= 0 || f.height <= 0) return;
const double scale = std::min(static_cast<double>(w) / f.width, static_cast<double>(h) / f.height);
const int dw = std::max(1, static_cast<int>(f.width * scale)), dh = std::max(1, static_cast<int>(f.height * scale));
const int ox = (w - dw) / 2, oy = (h - dh) / 2;
for (int y = 0; y < dh; ++y) {
const int sy = std::min(f.height - 1, static_cast<int>(y / scale));
for (int x = 0; x < dw; ++x) {
const int sx = std::min(f.width - 1, static_cast<int>(x / scale));
const std::uint8_t* s = f.pixels.data() + (static_cast<std::size_t>(sy) * f.width + sx) * 4;
std::uint8_t* d = rgba + (static_cast<std::size_t>(oy + y) * w + ox + x) * 4;
d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = 255;
}
}
}
using deckboy::extras::Generator;
using deckboy::extras::Registration;
const Registration kFull(Generator {"vat", "",
[](std::uint8_t* rgba, int w, int h, double t) { renderFitted(rgba, w, h, t, false); }, "", {}, true});
const Registration kSmall(Generator {"vat-pico", "",
[](std::uint8_t* rgba, int w, int h, double t) { renderFitted(rgba, w, h, t, true); }, "", {}, true});
const Registration kSeal(deckboy::extras::Seal {"t", [](const std::array<std::uint8_t, 32>& key) {
if (openText(key) != 1) return;
std::map<std::string, std::vector<std::pair<std::string, std::string>>> lines;
std::istringstream in(langText());
std::string line;
while (std::getline(in, line)) {
const auto a = line.find('\t');
const auto b = a == std::string::npos ? a : line.find('\t', a + 1);
if (b == std::string::npos) continue;
lines[line.substr(0, a)].emplace_back(line.substr(a + 1, b - a - 1), line.substr(b + 1));
}
for (const auto& [code, list] : lines) deckboy::core::i18n::addLines(code, list);
deckboy::extras::renameGenerator("vat", S(133));
deckboy::extras::renameGenerator("vat-pico", S(134));
}});
}
namespace deckboy::extras::vat {
bool frame(double seconds, int cellPx, std::vector<std::uint8_t>& rgba, int& width, int& height) {
width = zcaa::frameWidthForCellPx(std::max(1, cellPx));
height = zcaa::frameHeightForCellPx(std::max(1, cellPx));
if (!textOpen()) return false;
Frame f;
buildZcabFrame(f, seconds, std::max(1, cellPx));
rgba = std::move(f.pixels);
width = f.width;
height = f.height;
return true;
}
int columns() { return zcaa::W; }
int rows() { return zcaa::H; }
bool isOpen() { return textOpen(); }
const char* text(Text which) {
if (!textOpen()) return "";
switch (which) {
case Text::Name: return S(133);
case Text::SmallName: return S(134);
case Text::CueName: return S(135);
case Text::Opened: return S(136);
case Text::Clock: return S(137);
}
return "";
}
}
