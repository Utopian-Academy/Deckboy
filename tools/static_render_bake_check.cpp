#include "../native/core/static_render_bake.hpp"
#include <iostream>
using namespace deckboy::core::shotbake;
using namespace deckboy::effects;
void ck(bool b,const char* s){if(!b){std::cerr<<"FAIL "<<s<<"\n";std::exit(1);}}
int main(){
 std::vector<uint8_t> p(64*32*4);for(size_t i=0;i<p.size();i++)p[i]=uint8_t(i*39+11);
 CueEffect f;f.kind=CueEffectKind::Invert;f.amount=.8f;f.paramA=.5f;
 CueEffect g;g.kind=CueEffectKind::Posterise;g.amount=.7f;g.paramA=.3f;
 std::vector<CueEffect> stack{f,g};
 auto a=staticRenderKey("job-1","cue-a",64,32,30,p,stack);ck(bool(a),"key");
 auto changed=p;changed[0]^=1;ck(a!=staticRenderKey("job-1","cue-a",64,32,30,changed,stack),"content identity");
 ck(a!=staticRenderKey("job-2","cue-a",64,32,30,p,stack),"job scope");
 auto swapped=stack;std::swap(swapped[0],swapped[1]);ck(a!=staticRenderKey("job-1","cue-a",64,32,30,p,swapped),"order");
 StaticRenderBake bake;ck(bake.bake("job-1","cue-a",64,32,30,p,stack),"bake");
 for(int i=0;i<90;i++){auto expected=p;CueEffectContext ctx;ctx.width=64;ctx.height=32;ctx.frameIndex=i;ctx.seconds=i/30.;applyCueEffectStack(expected,stack,ctx);std::vector<uint8_t> got;ck(bake.copy(got)&&got==expected,"frame exact");}
 stack[0].lfo[0].on=true;ck(!bake.bake("job-1","cue-a",64,32,30,p,stack),"LFO refused");std::vector<uint8_t> got;ck(!bake.copy(got),"no stale");
 stack[0]=f;stack[0].kind=CueEffectKind::Feedback;ck(!staticRenderStackEligible(stack),"history refused");
 std::cout<<"PASS 90 exact real RGBA native frames; source/owner/order identity; LFO/history refusal and no stale\n";
}
