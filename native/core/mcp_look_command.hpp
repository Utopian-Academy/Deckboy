// SPDX-License-Identifier: GPL-3.0-or-later
// The same narrow typed local command surface as the standalone prototype.
#pragma once
#include "mcp_look_session.hpp"
#include <sstream>
#include <iomanip>
#include <locale>
namespace deckboy::mcp_look {
inline std::string command(Session& s,const std::string& line,std::uint64_t ownerRev){
 if(line.empty()||line.size()>1023||line.find_first_of("\r\n\0",0,3)!=std::string::npos)return "ERR invalid_request";
 std::istringstream in(line);in.imbue(std::locale::classic());std::string op,extra;std::uint64_t rev=0;Result result=no("invalid_request");
 if((in>>op)&&op=="inspect"&&!(in>>extra))result=s.inspect();
 else if(op=="begin"&&(in>>rev)&&!(in>>extra))result=s.begin(rev);
 else if(op=="append"){
  std::string token;double amount;if((in>>rev>>token>>amount)&&!(in>>extra))result=s.append(rev,token,amount);
 }else if(op=="propose"){
  std::string name;if((in>>rev>>name)&&!(in>>extra))result=s.propose(rev,name,ownerRev);
 }else if(op=="preview"&&(in>>rev)&&!(in>>extra)){
  std::vector<std::uint8_t> pixels;result=s.preview(rev,pixels);
  if(result.ok){std::ostringstream out;out<<"IMAGE ";for(unsigned n:pixels)out<<std::hex<<std::setw(2)<<std::setfill('0')<<n;return out.str();}
 }
 if(result.ok)return "OK "+std::to_string(s.revision())+" "+std::to_string(s.draft().size())+" "+(s.pending()?"1":"0");
 return std::string("ERR ")+result.code;
}
}
