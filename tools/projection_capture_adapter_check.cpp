#include "core/projection_capture_adapter.hpp"
#include <cstdlib>
#include <iostream>
using namespace deckboy::projection;
unsigned checks=0;
void ck(bool b,const char* why){++checks;if(!b){std::cerr<<"FAIL "<<why<<"\n";std::exit(1);}}
int main(){
 CaptureIdentity id{1,2,3,4,{2,2}};
 std::vector<uint8_t> rgba={255,0,0,255,0,255,0,255,0,0,255,255,255,255,255,255};
 Exposure e{id,0,0,10,20,25,28,true,true,true,false,true,false,rgba};
 CaptureAdapter a(id,5,30);
 auto s=a.consume(e,30);ck(s&&s->session==1&&s->captureTick==25&&s->presentedTick==10,"trusted frame stamp");
 auto lum=a.luminance();ck(lum.size()==4&&lum[0]==54&&lum[1]==182&&lum[2]==19&&lum[3]==255,"owned actual luminance");
 rgba[0]=0;ck(a.luminance()[0]==54,"copy not borrowed");
 e.sequence=1;e.frameIndex=1;e.presentedTick=40;e.exposureStartTick=50;e.exposureEndTick=55;e.arrivalTick=58;
 ck(bool(a.consume(e,60)),"next monotonic frame");
 ck(!a.consume(e,61)&&a.luminance().empty(),"duplicate invalidates entire session");
 auto test=[&](Exposure altered,uint64_t now,const char* msg){CaptureAdapter x(id,5,30);altered.sequence=0;ck(!x.consume(altered,now)&&x.luminance().empty(),msg);};
 auto b=e;b.exposureFromTrustedDriver=false;test(b,60,"unproven pipe arrival rejected");
 b=e;b.presentationFence=false;test(b,60,"unproven renderer present rejected");
 b=e;b.identity.sourceGeneration++;test(b,60,"source restart rejected");
 b=e;b.identity.clockDomain++;test(b,60,"clock mismatch rejected");
 b=e;b.held=true;test(b,60,"held previous source rejected");
 b=e;b.placeholder=true;test(b,60,"placeholder rejected");
 b=e;b.rgbaCpu=false;test(b,60,"GPU/nonRGBA rejected");
 b=e;b.actualCamera=false;test(b,60,"noncamera rejected");
 b=e;b.exposureStartTick=41;test(b,60,"unsettled exposure rejected");
 b=e;b.exposureEndTick=49;test(b,60,"invalid exposure rejected");
 b=e;test(b,86,"stale exposure rejected");
 b=e;b.arrivalTick=61;test(b,60,"time in future rejected");
 b=e;b.rgba=std::span<const uint8_t>{rgba.data(),15};test(b,60,"short data rejected");
 std::cout<<"PASS "<<checks<<" future capture-contract checks (no native camera access)\n";
}
