// SPDX-License-Identifier: GPL-3.0-or-later
// Local-owner preset creation and reversible one-record undo. No MCP transport.
#pragma once
#include "fs.hpp"
#include "mcp_look_session.hpp"
#include <cstdio>
#include <fstream>
#include <random>
#include <cctype>
#include <system_error>
namespace deckboy::mcp_look {
struct CreatedPreset{dbfs::path visible, witness, txnDir;std::string bytes;};
inline bool readExactPreset(const dbfs::path& p,std::string_view expected){
 std::error_code ec;auto st=dbfs::symlink_status(p,ec);
 if(ec||st.type()!=dbfs::file_type::regular||dbfs::file_size(p,ec)!=expected.size()||ec)return false;
 std::ifstream in(p.string(),std::ios::binary);if(!in)return false;
 std::string got(expected.size(),'\0');in.read(got.data(),static_cast<std::streamsize>(got.size()));
 return in&&in.peek()==EOF&&got==expected;
}
inline std::optional<CreatedPreset> createOwnerPreset(const dbfs::path& dir,const Proposal& p,std::string_view serialized){
 if(!validName(p.name)||p.stack.empty()||p.stack.size()>maxEffects||serialized.empty()||serialized.size()>16384||
    serialized.find_first_of("\r\n\t")!=std::string_view::npos)return {};
 std::error_code ec;
 if(!dbfs::exists(dir,ec)){ec.clear();dbfs::create_directory(dir,ec);if(ec)return {};}
 ec.clear();const auto st=dbfs::symlink_status(dir,ec);if(ec||st.type()!=dbfs::file_type::directory)return {};
 std::string slug=p.name;for(auto& ch:slug)ch=char(std::tolower(static_cast<unsigned char>(ch)));
 const auto visible=dir/("mcp-"+slug+".chain");
 // Exclusive directory reservation means the staging file and rollback witness
 // are not arbitrary paths and cannot collide with an existing preset.
 dbfs::path tx;try{std::random_device rng;
  for(int i=0;i<8;++i){ec.clear();auto d=dir/(".mcp-txn-"+std::to_string(rng())+"-"+std::to_string(rng()));
   if(dbfs::create_directory(d,ec)&&!ec){tx=d;break;}}
 }catch(...){return {};}
 if(tx.empty())return {};
 const auto witness=tx/"created.chain";
 const std::string bytes="deckboy-effect-chain 1\nname\t"+p.name+"\neffects\t"+std::string(serialized)+"\n";
 // Reserved directory is ours; exclusive hard link publishes only a complete
 // file, and fails rather than replacing any existing path, including symlinks.
 auto cleanup=[&]{std::error_code ignored;dbfs::remove(witness,ignored);dbfs::remove(tx,ignored);};
 // fopen exclusive mode refuses an existing file; the reserved directory is
 // not recursively deleted if another local process added any files.
 FILE* out=nullptr;
#ifdef _WIN32
 if(_wfopen_s(&out,witness.wstring().c_str(),L"wbx")!=0) {dbfs::remove(tx,ec);return {};}
#else
 out=std::fopen(witness.string().c_str(),"wbx");
 if(!out){dbfs::remove(tx,ec);return {};}
#endif
 const bool wrote=std::fwrite(bytes.data(),1,bytes.size(),out)==bytes.size();
 const bool flushed=std::fflush(out)==0;
 const bool closed=std::fclose(out)==0;
 if(!wrote||!flushed||!closed||!readExactPreset(witness,bytes)){cleanup();return {};}
 ec.clear();dbfs::create_hard_link(witness,visible,ec);
 if(ec){cleanup();return {};}
 return CreatedPreset{visible,witness,tx,bytes};
}
// Local owner undo only. Move a still-identical newly created preset to its
// private transaction directory. Never delete a different or edited preset.
// Retain the hidden file for reversible recovery, rather than deleting data.
inline bool undoOwnerPreset(const CreatedPreset& r){
 std::error_code ec;const auto dest=r.txnDir/"undone.chain";
 if(!readExactPreset(r.visible,r.bytes)||!readExactPreset(r.witness,r.bytes)||
    !dbfs::equivalent(r.visible,r.witness,ec)||ec)return false;
 ec.clear();if(dbfs::exists(dest,ec)||ec)return false;
 // Reserve the destination by the already exclusive owner transaction directory;
 // no agent-supplied path. A concurrent OS-user replacement is not destroyed:
 // verify after the rename and attempt create-only restoration if mismatched.
 ec.clear();dbfs::rename(r.visible,dest,ec);if(ec)return false;
 ec.clear();if(dbfs::equivalent(dest,r.witness,ec)&&!ec&&readExactPreset(dest,r.bytes))return true;
 ec.clear();dbfs::create_hard_link(dest,r.visible,ec); // fails if any destination now exists
 return false; // never delete mismatched or raced data
}
}
