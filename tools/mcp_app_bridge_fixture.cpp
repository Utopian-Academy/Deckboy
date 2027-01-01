// SPDX-License-Identifier: GPL-3.0-or-later
// Compiles the ACTUAL App fragment against a bounded fake desk facade:
// exact native effects, stdio worker, local-owner gate, exclusive preset store.
// Not an SDL/full App qualification; no real live output or user files.
#define DECKBOY_EXPERIMENTAL_MCP_LOOK_APP 1
#include "../native/core/mcp_owner_presets.hpp"
#include "core/cue_effects_text.hpp"
#include "../native/core/mcp_stdio_channel.hpp"
#include "../native/core/mcp_look_command.hpp"
#include <iostream>
#include <atomic>
#include <thread>
struct Fixture {
 bool live=false,remoteCallerIsNetwork_=false;
 int remoteDispatchDepth_=0;std::atomic<bool> networkOperatorLock_{false};
 std::uint64_t projectEditSerial_=5;dbfs::path root;
 struct Entry{std::string name;};std::vector<Entry> effectPresets_;
 bool showIsLive()const{return live;}
 void triggerToast(const char*){}
 void readEffectPresets(){}
 std::string effectPresetKey(std::string s){return s;}
 dbfs::path effectPresetsUserDir(){return root;}
 std::string serializeCueEffects(const deckboy::mcp_look::Stack& s){return deckboy::effects::serializeCueEffects(s);}
#include "../native/app/app_mcp_look.ipp"
};
int main(int argc,char**argv){
 if(argc!=3)return 2;Fixture f;f.root=argv[1];std::string mode=argv[2];
 f.live=mode=="live";
 if(!f.mcpLookPipe_.start())return 3;
 // An ordinary generic remote click must never grant access.
 f.remoteDispatchDepth_=1;f.handleMcpLookSettingsClick(f.kSettingsActionMcpRead);
 if(f.mcpLookSession_.policy().read)return 4;
 f.remoteDispatchDepth_=0;
 f.mcpOwnerPointerEvent_=true;
 f.handleMcpLookSettingsClick(f.kSettingsActionMcpRead);
 if(f.mcpLookSession_.policy().read==f.live)return 5;
 if(mode=="build"||mode=="accept"){
   f.handleMcpLookSettingsClick(f.kSettingsActionMcpBuild);
   f.handleMcpLookSettingsClick(f.kSettingsActionMcpImage);
   f.handleMcpLookSettingsClick(f.kSettingsActionMcpPropose);
 }
 f.mcpOwnerPointerEvent_=false;
 const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(12);
 bool accepted=false;
 while(f.mcpLookPipe_.available()&&std::chrono::steady_clock::now()<deadline){
  f.tickMcpLook();
  if(mode=="accept"&&!accepted&&f.mcpLookSession_.pending()){
    // Remote attempt first, actual local fixture action second.
    f.remoteDispatchDepth_=1;f.handleMcpLookSettingsClick(f.kSettingsActionMcpAccept);
    if(f.mcpLookUndo_)return 6;
    f.remoteDispatchDepth_=0;f.mcpOwnerPointerEvent_=true;f.handleMcpLookSettingsClick(f.kSettingsActionMcpAccept);
    f.mcpOwnerPointerEvent_=false;accepted=true;if(!f.mcpLookUndo_)return 7;
    std::ifstream saved(f.mcpLookUndo_->visible.string(),std::ios::binary);std::string line;bool parsed=false;
    while(std::getline(saved,line))if(line.rfind("effects\t",0)==0){
      auto roundtrip=deckboy::effects::parseCueEffects(line.substr(8));
      parsed=roundtrip.size()==1&&roundtrip.front().kind==deckboy::effects::CueEffectKind::Glow&&std::fabs(roundtrip.front().amount-.4f)<.0001f;
    }
    if(!parsed)return 8;
    // Same path reload/show swap revokes owner authority even if the
    // projectEditSerial value happens to be unchanged; created file remains.
    const auto visible=f.mcpLookUndo_->visible;
    f.invalidateMcpLookShow();
    if(f.mcpLookUndo_||f.mcpLookSession_.policy().read||f.mcpLookSession_.pending()||
       !dbfs::exists(visible))return 9;
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(1));
 }
 f.mcpLookSession_.ownerPolicy({});f.mcpLookPipe_.stop();return 0;
}
