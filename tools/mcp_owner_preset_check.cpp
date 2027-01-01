// SPDX-License-Identifier: GPL-3.0-or-later
#include "../native/core/mcp_owner_presets.hpp"
#include <iostream>
#include <cstdlib>
using namespace deckboy::mcp_look;
int checksMade=0;void ck(bool b,const char*m){++checksMade;if(!b){std::cerr<<"FAIL "<<m<<"\n";std::exit(1);}}
int main(int argc,char**argv){
 if(argc!=2)return 2;dbfs::path root(argv[1]);dbfs::create_directory(root);
 Session s;s.ownerPolicy({true,true,true,true});ck(s.append(s.revision(),"glow",.4).ok,"append native");
 ck(s.propose(s.revision(),"good",5).ok,"proposal");auto p=*s.pending();
 const auto pre=root/"mcp-good.chain";{std::ofstream o(pre.string());o<<"existing";}
 ck(!createOwnerPreset(root,p,"glow:0.4").has_value(),"existing refused");
 {std::ifstream in(pre.string());std::string x;in>>x;ck(x=="existing","no overwrite");}
 auto different=p;different.name="other";auto record=createOwnerPreset(root,different,"glow:0.4");
 ck(record.has_value(),"exclusive create");ck(readExactPreset(record->visible,record->bytes),"exact complete bytes");
 ck(!createOwnerPreset(root,different,"glow:0.4"),"same name refused");
 ck(undoOwnerPreset(*record),"owner undo");ck(!dbfs::exists(record->visible)&&dbfs::exists(record->txnDir/"undone.chain"),"reversible hidden backup");ck(!undoOwnerPreset(*record),"double undo refused");
 different.name="edited";auto edited=createOwnerPreset(root,different,"glow:0.4");ck(bool(edited),"edited fixture");
 {std::ofstream o(edited->visible.string(),std::ios::app);o<<"changed";}
 ck(!undoOwnerPreset(*edited)&&dbfs::exists(edited->visible),"edited preset remains");
 different.name="replaced";auto replaced=createOwnerPreset(root,different,"glow:0.4");ck(bool(replaced),"replace fixture");
 dbfs::remove(replaced->visible);{std::ofstream o(replaced->visible.string());o<<replaced->bytes;}
 ck(!undoOwnerPreset(*replaced)&&dbfs::exists(replaced->visible),"same bytes different inode refused");
#ifndef _WIN32
 different.name="symlink";std::error_code ec;auto victim=root/"victim";{std::ofstream o(victim.string());o<<"preserve";}
 dbfs::create_symlink(victim,root/"mcp-symlink.chain",ec);ck(!ec,"symlink fixture");
 ck(!createOwnerPreset(root,different,"glow:0.4"),"symlink collision refused");
 {std::ifstream i(victim.string());std::string x;i>>x;ck(x=="preserve","symlink target untouched");}
#endif
 different.name="../outside";ck(!createOwnerPreset(root,different,"glow:0.4"),"invalid traversal");
 different.name="inject";ck(!createOwnerPreset(root,different,"glow\nname\tbad"),"record injection denied");
 std::cout<<"PASS "<<checksMade<<" local-owner create-exclusive and undo checks\n";
}
