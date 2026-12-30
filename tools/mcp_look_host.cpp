// SPDX-License-Identifier: GPL-3.0-or-later
// Optional local stdio helper, no network or file access.
#include "../native/core/mcp_look_session.hpp"
#include <iostream>
#include <sstream>
#include <iomanip>
using namespace deckboy::mcp_look;
int main(int argc,char**argv){
 Policy policy{};
 for(int n=1;n<argc;n++){std::string a=argv[n];if(a=="--read")policy.read=true;
 else if(a=="--build")policy.build=true;else if(a=="--preview-image")policy.previewImage=true;
 else if(a=="--save-proposal")policy.proposeSave=true;else return 2;}
 Session s;s.ownerPolicy(policy);
 char line[1024];
 while(std::cin.getline(line,sizeof line)){
  std::istringstream in(line); std::string op,extra;std::uint64_t rev=0;Result result=no("invalid_request");
  if((in>>op)&&op=="inspect"&&!(in>>extra)){
   result=s.inspect();
  }else if(op=="begin"&&(in>>rev)&&!(in>>extra))result=s.begin(rev);
  else if(op=="append"){
   std::string token;double amount;if((in>>rev>>token>>amount)&&!(in>>extra))result=s.append(rev,token,amount);
  }else if(op=="propose"){
   std::string name;if((in>>rev>>name)&&!(in>>extra))result=s.propose(rev,name,0);
  }else if(op=="preview"&&(in>>rev)&&!(in>>extra)){
   std::vector<std::uint8_t> pixels;result=s.preview(rev,pixels);
   if(result.ok){std::cout<<"IMAGE ";for(unsigned n:pixels)std::cout<<std::hex<<std::setw(2)<<std::setfill('0')<<n;
    std::cout<<std::dec<<"\n"<<std::flush;continue;}
  }
  if(result.ok)std::cout<<"OK "<<s.revision()<<" "<<s.draft().size()<<" "<<(s.pending()?1:0)<<"\n"<<std::flush;
  else std::cout<<"ERR "<<result.code<<"\n"<<std::flush;
 }
}
