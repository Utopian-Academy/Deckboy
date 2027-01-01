#include "core/cue_effects_text.hpp"
#include <iostream>
#include <cstdlib>
using namespace deckboy::effects;
int checksMade=0;
void ck(bool b,const char* s){++checksMade;if(!b){std::cerr<<"FAIL "<<s<<'\n';std::exit(1);}}
int main(){
 CueEffect fx;fx.kind=CueEffectKind::FlowMosh;fx.amount=.9f;fx.paramA=.96f;fx.paramB=.3f;fx.paramC=.035f;fx.paramD=.55f;fx.paramE=.08f;
 for(int which=0;which<kCueEffectParamSlots;++which){
  const char* label=cueEffectParamLabelFor(fx,which);
  const char* tip=cueEffectParamTipFor(fx,which);
  ck(label&&*label&&tip&&*tip,"named Flow Mosh inspector param has meaningful tip");
 }
 auto old=serializeCueEffects({fx});std::cout<<"OLD "<<old<<"\n";
#ifdef BASELINE
 std::string line;if(std::getline(std::cin,line))std::cout<<"PARSED "<<serializeCueEffects(parseCueEffects(line))<<"\n";return 0;
#else
 ck(old=="flow_mosh:0.9:0.96:0.3:0:0.035:0.55:::0.08:0","legacy spelling");
 ck(parseCueEffects(old).at(0)==fx,"old load");
 auto y=fx;auto& op=y.flowMoshOperator;op.mode=FlowMoshOperatorMode::ConfidenceFracture;op.strength=.75f;op.shape=.25f;
 op.strengthLfo.on=true;op.strengthLfo.rateHz=.5f;op.shapeLfo.depth=.25f;
 auto ext=serializeCueEffects({y});std::cout<<"EXT "<<ext<<"\n";
 ck(parseCueEffects(ext).at(0)==y,"FM1 round trip");
 ck(cueEffectStackHasLfo({y}),"active LFO");
 std::vector<CueEffect> out;ck(modulateCueEffectStack({y},.5,0,out),"modulated");
 ck(out[0].flowMoshOperator.strength==lfoApply(op.strengthLfo,op.strength,.5,0),"same clock");
 ck(y.flowMoshOperator.strength==.75f,"saved unchanged");
 ck(out[0].paramA==fx.paramA&&out[0].paramF==fx.paramF,"legacy knobs unchanged");
 auto d=selectFlowMoshOperator(op,true,.9f);ck(d.mode==1&&d.strength==.75f&&d.shape==.25f&&!d.unsupported,"dispatch fracture");
 d=selectFlowMoshOperator(op,false,.9f);ck(d.mode==0&&d.unsupported,"unsupported explicit");ck(selectFlowMoshOperator(op,true,0).mode==0,"dry");
 op.mode=FlowMoshOperatorMode::ChromaticSlip;ck(selectFlowMoshOperator(op,true,.9f).mode==2,"dispatch slip");
 op.strength=0;ck(selectFlowMoshOperator(op,true,.9f).mode==0,"zero");ck(modulateCueEffectStack({y},1.0,0,out)&&out[0].flowMoshOperator.strength>0,"zero lifted");
 op.strength=2;op.shape=-1;d=selectFlowMoshOperator(op,true,.9f);ck(d.strength==1&&d.shape==0,"clamp");
 op.strength=std::nanf("");ck(selectFlowMoshOperator(op,true,.9f).mode==0,"nan safe");
 op.mode=FlowMoshOperatorMode::Reference;op.strength=.5f;op.shape=.25f;ck(!cueEffectStackHasLfo({y}),"disabled no copy");
 ck(parseCueEffects(serializeCueEffects({y})).at(0)==y,"off settings");
 op.mode=FlowMoshOperatorMode::ConfidenceFracture;y.bypassed=true;ck(!cueEffectStackHasLfo({y}),"bypass");ck(parseCueEffects(serializeCueEffects({y})).at(0)==y,"bypass settings");
 auto replace=[&](std::string bad){auto s=ext;auto at=s.find("FM1,");auto e=s.find(':',at);s.replace(at,e-at,bad);return parseCueEffects(s+"|invert:1:0:0:0:0:0");};
 for(auto bad:{"FM2,1,.5,.5","FM1,9,.5,.5","FM1,1,nan,.5","FM1,1,.5junk,.5","FM1,1,.5,.5,extra","FM1,1,.5"}){auto a=replace(bad);ck(a.size()==2&&a[0]==fx&&a[1].kind==CueEffectKind::Invert,"malformed extension inert");}
 auto z=replace("FM1,2,4,-1");ck(z[0].flowMoshOperator.strength==1&&z[0].flowMoshOperator.shape==0,"load clamps");
 ck(!modulateCueEffectStack({fx},1,0,out),"legacy no copy");std::cout<<"PASS "<<checksMade<<"\n";
#endif
}
