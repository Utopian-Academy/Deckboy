#include "core/record_file_audio_startup.hpp"
#include <cstdint>
#include <iostream>
#include <limits>
#include <vector>
namespace f=deckboy::core::record_file_audio;
int main(){
 unsigned passed=0;
 auto check=[&](bool valid,const char* name){if(valid){++passed;return true;}std::cerr<<"FAIL "<<name<<'\n';return false;};
 bool ok=true;
 ok &= check(f::configured(true,true) && !f::configured(true,false) && !f::configured(false,true),"only real FILE");
 ok &= check(f::collect(false,false,true) && f::collect(true,false,true),"preconnect and connected FILE");
 ok &= check(!f::collect(false,false,false) && f::collect(false,true,false) && f::collect(true,false,false),"fallback and legacy WEB/stream");
 ok &= check(f::waiting(true,false) && !f::waiting(false,false) && !f::waiting(true,true),"only FILE pending startup");
 ok &= check(f::reserveStartupSlots(4,0,8)==4 && f::reserveStartupSlots(4,7,8)==1,"bounded admitted prefix");
 ok &= check(f::reserveStartupSlots(4,8,8)==0 && f::reserveStartupSlots(4,9,8)==0 && f::reserveStartupSlots(0,0,8)==0,"full queue defers pull");
 ok &= check(!f::exceedsPending(0,f::filePendingLimit) && f::exceedsPending(0,f::filePendingLimit+1),"queue exact bound");
 ok &= check(!f::exceedsPending(f::filePendingLimit-3200,3200) && f::exceedsPending(f::filePendingLimit-3200,3201),"bounded append");
 ok &= check(f::exceedsPending(std::numeric_limits<std::size_t>::max(),1),"overflow safe");
 using A=f::Action;
 ok &= check(f::next(false,false,false,0)==A::Wait && f::next(false,false,false,3200)==A::Wait,"missing fd waits, retains early PCM");
 ok &= check(f::next(true,false,false,3200)==A::Write && f::next(true,false,false,0)==A::Wait,"fd ready drains");
 ok &= check(f::next(false,false,true,0)==A::Fail && f::next(false,false,true,3200)==A::Fail,"timeout explicit");
 ok &= check(f::next(false,true,false,3200)==A::Abandon && f::next(false,true,true,0)==A::Finish,"disconnected stop explicit");
 ok &= check(f::next(true,true,true,3200)==A::Write && f::next(true,true,true,0)==A::Finish,"connected stop drain");
 // Deterministic admission/descriptor sequence with distinct samples, no sleep.
 // Simulates the production decisions (not actual native connector I/O).
 std::vector<std::int16_t> pending,written,expected;
 for(int slot=0;slot<9;++slot){const int count=f::reserveStartupSlots(1,static_cast<std::size_t>(slot),8);
   if(count==0)continue;
   if(!f::collect(false,false,true)||f::exceedsPending(pending.size(),3200))return 1;
   const auto sample=static_cast<std::int16_t>(100+slot);pending.insert(pending.end(),3200,sample);expected.insert(expected.end(),3200,sample);
   if(f::next(false,false,false,pending.size())!=A::Wait)return 1;
 }
 ok &= check(pending.size()==8*3200u && written.empty(),"during deferred connect eight pictures/eight chunks, ninth not consumed");
 if(f::next(true,false,false,pending.size())==A::Write)written.swap(pending);
 ok &= check(written==expected && pending.empty(),"after publish all admitted PCM ordered byte-exact");
 ok &= check(f::next(false,true,false,3200)==A::Abandon && f::next(false,false,true,3200)==A::Fail,"connect failure/stop deterministic terminal policy");
 ok &= check(f::connectFailure(true,false,false) && !f::connectFailure(true,true,false) && !f::connectFailure(true,false,true) && !f::connectFailure(false,false,false),"connector failure only genuine pending real FILE, no undo race");
 std::cout<<passed<<"/18 startup policy and deterministic queue checks\n";
 return ok&&passed==18?0:1;
}
