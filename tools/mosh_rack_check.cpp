// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/mosh_rack.hpp"
#include "core/cue_effects_text.hpp"
#include <cstdlib>
#include <iostream>
#include <set>
#include <string>
namespace mr=deckboy::moshrack;
using namespace deckboy::effects;
static int checks=0;
static void ck(bool pass,const char* label) {
  ++checks; if(!pass){std::cerr<<"FAIL "<<label<<"\n";std::exit(1);}
}
static std::vector<std::uint8_t> picture(int w,int h,int tick) {
  std::vector<std::uint8_t> p(std::size_t(w)*h*4);
  for(int y=0;y<h;++y)for(int x=0;x<w;++x){
    auto i=(std::size_t(y)*w+x)*4;
    p[i]=std::uint8_t((x*7+y*3+tick*13)&255);
    p[i+1]=std::uint8_t((x*2+y*9+tick*5)&255);
    p[i+2]=std::uint8_t((x*5+y+tick*19)&255);p[i+3]=255;
  }
  return p;
}
int main(){
  std::set<std::string> signatures;
  for(int n=0;n<mr::operators;++n){
    std::string sig;
    for(int j=0;j<12;++j){
      float t=float(j)*0.31f;
      auto v=mr::transform({0.19f+float(j)*0.37f,-0.83f+float(j)*0.17f},
                           {0.08f+float(j)*0.071f,0.91f-float(j)*0.063f},t,n);
      ck(std::isfinite(v.x)&&std::isfinite(v.y),"finite operator");
      sig+=std::to_string(std::lround(v.x*10000))+","+std::to_string(std::lround(v.y*10000))+";";
    }
    signatures.insert(sig);
  }
  ck(signatures.size()==143,"143 distinct operator response curves");
  std::set<std::string> presets;
  for(int i=0;i<mr::presetCount;++i){
    auto s=mr::preset(i),copy=mr::Settings{};
    auto text=mr::serialize(s);ck(mr::parse(text,copy)&&copy==s,"preset roundtrip");
    presets.insert(text);
  }
  ck(presets.size()==30,"30 distinct presets");
  mr::Settings setting;
  for(auto bad:{"","MR1","MR1,0,1,2,0,0,0,0,0,nan","MR1,999,1,2,0,0,0,0,0,0","MR1,0,1,2,0,0,0,0,0,0,extra"})
    ck(!mr::parse(bad,setting),"malformed rack rejected");
  std::set<long> modes;
  for(int mode=0;mode<5;++mode){
    float sum=0;
    for(int y=0;y<48;++y)for(int x=0;x<48;++x)sum+=mr::refresh(mode,.7f,float(x),float(y),.31f,.78f,21);
    modes.insert(std::lround(sum*100));
  }
  ck(modes.size()==5,"five refresh responses");
  constexpr int w=97,h=65;
  auto first=picture(w,h,0),a=first;std::vector<std::uint8_t> state;
  ck(mr::apply(a,w,h,1,false,&state,setting,1,.96f,.3f,.035f,.55f,.08f,0,1)&&a==first,"first frame dry");
  auto firstHeld=first;
  ck(mr::apply(firstHeld,w,h,1,true,&state,setting,1,.96f,.3f,.035f,.55f,.08f,0,1)&&firstHeld==first,"first frame held exactly dry");
  a=picture(w,h,1);ck(mr::apply(a,w,h,2,false,&state,setting,1,.96f,.3f,.035f,.55f,.08f,0,1),"advance");
  auto frozen=state,hold=picture(w,h,1);
  ck(mr::apply(hold,w,h,2,true,&state,setting,1,.96f,.3f,.035f,.55f,.08f,0,1)&&state==frozen&&hold==a,"second output holds");
  ck(!mr::apply(hold,0,h,3,false,&state,setting,1,.96f,.3f,.035f,.55f,.08f,0,1),"invalid size");
  ck(!mr::apply(hold,w,h,3,false,&state,setting,1,.96f,.3f,.035f,.55f,.08f,0,std::nanf("")),"nonfinite");
  auto solid=[](int v){std::vector<std::uint8_t> p(std::size_t(w)*h*4,std::uint8_t(v));
    for(std::size_t i=3;i<p.size();i+=4) { p[i]=255; }
    return p;};
  std::array<int,3> output{};
  for(int cut=0;cut<3;++cut){
    std::vector<std::uint8_t> slot;auto black=solid(0),white=solid(255);
    setting=mr::Settings{};setting.cut=cut;setting.threshold=.1f;
    mr::apply(black,w,h,1,false,&slot,setting,1,1,.3f,0,0,0,0,1);
    mr::apply(white,w,h,2,false,&slot,setting,1,1,.3f,0,0,0,0,1);
    output[cut]=white[0];
  }
  ck(output[1]<20&&output[2]>235&&output[0]<20,"cut hold and refresh");
  CueEffect fx;fx.kind=CueEffectKind::FlowMosh;fx.flowMoshOperator.mode=FlowMoshOperatorMode::Rack;
  fx.flowMoshOperator.strength=1;fx.flowMoshOperator.rack=mr::preset(23);
  auto text=serializeCueEffects({fx});auto parsed=parseCueEffects(text);
  ck(parsed.size()==1&&parsed[0]==fx,"full effect save/load");
  auto off=fx;off.flowMoshOperator.mode=FlowMoshOperatorMode::Reference;
  ck(parseCueEffects(serializeCueEffects({off})).at(0)==off,"inactive rack settings retained");
  std::vector<float> hdr(std::size_t(w)*h*4,0);
  for(std::size_t i=0;i<hdr.size();i+=4){hdr[i]=510;hdr[i+1]=300;hdr[i+2]=-10;hdr[i+3]=255;}
  std::vector<std::uint8_t> deepSlot;
  setting=mr::Settings{};setting.cut=0;
  ck(mr::apply(hdr,w,h,1,false,&deepSlot,setting,1,1,.3f,0,0,0,0,1),"HDR seed");
  ck(mr::apply(hdr,w,h,2,false,&deepSlot,setting,1,1,.3f,0,0,0,0,1)&&hdr[0]>400&&hdr[2]<0,"HDR preserves extended range");
  auto dispatch=selectFlowMoshOperator(fx.flowMoshOperator,false,1);
  ck(dispatch.unsupported&&dispatch.mode==0,"GPU unavailable selects CPU fallback");
  ck(!cueEffectStackRequiresGpu({fx}),"rack can render on CPU");
  std::cout<<"PASS "<<checks<<" checks; "<<mr::operators<<" operators, "<<mr::presetCount<<" presets\n";
}
