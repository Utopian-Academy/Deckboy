#include "core/projection_calibration.hpp"
#include <cstdlib>
#include <iostream>
#include <cmath>
using namespace deckboy::projection;
unsigned checks=0;
void ck(bool yes,const char* what){++checks; if(!yes){std::cerr<<"FAIL "<<what<<'\n';std::exit(1);}}
Map synth(uint64_t id,int shift=0,bool shadow=false){
 Shape c{160,120},p{257,193};Decoder d(c,p,id,5);std::vector<uint8_t> f(c.w*c.h);
 for(unsigned k=0;k<count(p);k++){
  for(unsigned y=0;y<c.h;y++)for(unsigned x=0;x<c.w;x++){
   unsigned X=unsigned(x+30+shift+(y*y)/2400),Y=y+20;
   unsigned on=pattern(p,k,X,Y); unsigned ambient=30+(x+y)%20;
   f[y*c.w+x]=uint8_t(ambient+((shadow&&x>60&&x<80&&y>40&&y<60)?0:on*3/5));
  }
  ck(d.push({id,k,100+20*k,90+20*k},f),"sequence accepted");
 }
 auto m=d.finish();ck(bool(m),"complete map");return std::move(*m);
}
int main(){
 for(unsigned i=0;i<8192;i++)ck(binary(gray(i))==i,"Gray roundtrip");
 auto m=synth(1,0,true);ck(m.pixels.size()==19200,"size");
 for(unsigned y=0;y<120;y++)for(unsigned x=0;x<160;x++){
  auto q=m.pixels[y*160+x];bool blocked=x>60&&x<80&&y>40&&y<60;
  ck(blocked?!q.confidence:q.confidence&&q.x==x+30+y*y/2400&&q.y==y+20,"decode exact/shadow rejection");
 }
 std::array<Point,4> quad={Point{10,10},Point{150,10},Point{150,110},Point{10,110}};
 auto warp=grid(m,quad,5,5);ck(bool(warp),"grid proposal");ck(warp->gridOffsets.size()==25,"native grid shape");
 for(auto k:{0,4,20,24})ck(std::abs(warp->gridOffsets[k].x)<1e-9&&std::abs(warp->gridOffsets[k].y)<1e-9,"zero corner residual");
 for(unsigned y=0;y<5;y++)for(unsigned x=0;x<5;x++){
  auto s=lookup(m,bilerp(quad,x/4.,y/4.));ck(bool(s),"node lookup");
  std::array<Point,4> base={Point{0,0},Point{257,0},Point{257,193},Point{0,193}};
  for(unsigned k=0;k<4;k++){base[k].x+=warp->cornerOffsets[k].x;base[k].y+=warp->cornerOffsets[k].y;}
  auto restored=bilerp(base,x/4.,y/4.);auto o=warp->gridOffsets[y*5+x];
  ck(std::hypot(restored.x+o.x-s->x-.5,restored.y+o.y-s->y-.5)<1e-8,"exact geometry offset convention");
 }
 ck(!grid(m,quad,9,9),"hole-induced invalid dense proposal");
 auto mirrored=quad;std::swap(mirrored[1],mirrored[3]);ck(!grid(m,mirrored,5,5),"refuse fold");
 auto mask=objectMask(m,quad);ck(bool(mask),"operator mask");
 ck((*mask)[30*257+40]==255,"inside mask");
 ck((*mask)[10*257+10]==0,"outside mask");
 ck((*mask)[70*257+100]==0,"shadow remains unknown");
 auto collision=m;collision.pixels[0]=m.pixels[20*160+20];
 auto collisionMask=objectMask(collision,quad);auto colliding=collision.pixels[0];
 ck(collisionMask&&(*collisionMask)[size_t(colliding.y)*257+colliding.x]==0,"inside/outside collision remains dark");
 auto s=synth(2,8,false);auto depth=disparityResidual(m,s,20,20);ck(depth&&*depth==-8,"relative disparity");
 ck(!disparityResidual(m,m,20,20),"same session not reference");
 ck(!disparityResidual(m,s,70,50),"invalid reference point");
 auto band=disparityBand(m,s,-9,-7);ck(bool(band),"relative disparity band");
 auto good=s.pixels[20*160+20],unknown=s.pixels[50*160+70];
 ck((*band)[size_t(good.y)*257+good.x]==255,"selected disparity band");
 ck((*band)[size_t(unknown.y)*257+unknown.x]==0,"unknown stays unlit");
 auto other=disparityBand(m,s,-1,1);ck(other&&std::none_of(other->begin(),other->end(),[](uint8_t v){return v!=0;}),"no matching band stays dark");
 ck(!disparityBand(m,s,1,-1),"reject reversed band");

 Decoder invalid({65535,65535},{257,193},3,5);ck(!invalid.finish(),"cap invalid");
 std::vector<uint8_t> frame(4,0);Decoder order({2,2},{3,3},3,5);ck(!order.push({3,1,100,90},frame),"reject out-of-order");
 Decoder stale({2,2},{3,3},4,5);ck(!stale.push({4,0,100,99},frame),"reject unsettled capture");
 Decoder wrong({2,2},{3,3},5,5);ck(!wrong.push({6,0,100,90},frame),"reject wrong session");
 Decoder repeat({2,2},{3,3},8,5);ck(repeat.push({8,0,100,90},frame)&&!repeat.push({8,1,120,90},frame),"reject duplicate presentation");
 Decoder partial({2,2},{3,3},7,5);ck(partial.push({7,0,100,90},frame)&&!partial.finish(),"incomplete no publish");
 std::cout<<"PASS "<<checks<<" deterministic decoder/geometry/mask/disparity checks\n";
}
