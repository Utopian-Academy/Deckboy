// SPDX-License-Identifier: GPL-3.0-or-later
#include "../native/core/mcp_look_session.hpp"
#include <iostream>
#include <limits>
#include <cstdlib>
using namespace deckboy::mcp_look;
int checks=0;void ck(bool ok,const char* label){++checks;if(!ok){std::cerr<<"FAIL "<<label<<"\n";std::exit(1);}}
int main(){
 Session s;std::vector<std::uint8_t>a,b;int commits=0;
 auto commit=[&](const Proposal& p){++commits;return p.name=="Nice-look"&&p.stack.size()==1;};
 ck(!s.inspect().ok,"default closed");ck(!s.append(0,"blur",.3).ok,"build off");ck(!s.preview(0,a).ok&&a.empty(),"preview off");
 ck(!s.propose(0,"x",0).ok,"save off");
 s.ownerPolicy({true,false,false,false});auto r=s.revision();ck(s.inspect().ok,"read allowed");ck(!s.begin(r).ok&&!s.append(r,"blur",.4).ok,"read-only");
 ck(!s.preview(r,a).ok,"separate images");ck(!s.propose(r,"x",0).ok,"separate save");
 s.ownerPolicy({true,true,false,true});r=s.revision();
 for(auto t:{"strobe","datamosh","feedback","audioprint","take","blackout","FX ADD blur","../../a","camera","plugin","glow\nTAKE"})ck(!s.append(r,t,.3).ok,"deny non-whitelisted effect");
 for(auto v:{-1.,.81,1.,std::numeric_limits<double>::infinity(),std::numeric_limits<double>::quiet_NaN()})ck(!s.append(r,"glow",v).ok,"amount validation");
 ck(s.append(r,"glow",.4).ok,"native effect");ck(!s.append(r,"blur",.4).ok,"stale append");r=s.revision();
 ck(!s.preview(r,a).ok,"images remain off");ck(!s.propose(r,"../outside",7).ok,"no traversal");ck(!s.propose(r,"bad\nname",7).ok,"no control char");
 ck(s.propose(r,"Nice-look",7).ok,"RAM proposal");ck(commits==0&&s.pending().has_value(),"no project action");
 ck(!s.ownerAccept(r,8,commit).ok&&commits==0,"owner revision race");
 ck(!s.ownerAccept(r-1,7,commit).ok&&commits==0,"draft revision race");
 ck(!s.ownerAccept(r,7,[&](const Proposal&){return false;}).ok&&s.pending().has_value(),"owner refused atomically");
 ck(s.ownerAccept(r,7,commit).ok&&commits==1,"explicit owner acceptance");
 ck(!s.ownerAccept(r,7,commit).ok&&commits==1,"no double commit");
 s.ownerPolicy({true,true,true,true});r=s.revision();ck(s.preview(r,a).ok&&a.size()==imageW*imageH*3,"synthetic preview");
 ck(s.append(r,"vignette",.7).ok,"native vignette");r=s.revision();ck(s.preview(r,b).ok&&a!=b,"actual native rendered pixels change");
 ck(s.preview(r,a).ok&&a==b,"deterministic synthetic output");
 for(std::size_t n=1;n<maxEffects;++n){ck(s.append(s.revision(),"levels",.2).ok,"bounded stack");}
 ck(!s.append(s.revision(),"glow",.4).ok,"stack hard cap");ck(s.begin(s.revision()).ok&&s.draft().empty(),"scratch reset only");
 s.ownerPolicy({});ck(!s.inspect().ok&&!s.preview(s.revision(),a).ok&&a.empty(),"revocation immediate");
 ck(s.draft().empty()&&!s.pending(),"revoke clears scratch");
 std::cout<<"PASS "<<checks<<" native default-deny/transaction/preview checks\n";
}
