// SPDX-License-Identifier: GPL-3.0-or-later
// Class App fragment. No access to the generic command handler/network ports.
#ifdef DECKBOY_EXPERIMENTAL_MCP_LOOK_APP
  deckboy::mcp_look::Session mcpLookSession_;
  deckboy::mcp_look::StdioChannel mcpLookPipe_;
  std::optional<deckboy::mcp_look::CreatedPreset> mcpLookUndo_;
  bool mcpOwnerPointerEvent_ = false;
  std::chrono::steady_clock::time_point mcpLookLastRequest_{};
  static constexpr int kSettingsActionMcpRead = 60120;
  static constexpr int kSettingsActionMcpBuild = 60121;
  static constexpr int kSettingsActionMcpImage = 60122;
  static constexpr int kSettingsActionMcpPropose = 60123;
  static constexpr int kSettingsActionMcpAccept = 60124;
  static constexpr int kSettingsActionMcpCancel = 60125;
  static constexpr int kSettingsActionMcpUndo = 60126;
  void invalidateMcpLookShow() {
    // Every incoming/recovered/replaced show revokes draft and owner undo
    // authority. A saved create-only preset remains on disk; no cross-show undo.
    mcpLookSession_.ownerPolicy({});
    mcpLookUndo_.reset();
  }
  bool mcpLookUiVisible() const { return mcpLookPipe_.started(); }
  bool mcpLookOffline() const { return !showIsLive() && !networkOperatorLock_.load(); }
  void tickMcpLook() {
    if (!mcpLookPipe_.started()) return;
    // Live transport or network show lock revokes every session capability.
    // Main thread never waits for stdio; only one isolated bounded request/frame.
    if ((!mcpLookPipe_.available() || !mcpLookOffline()) && mcpLookSession_.policy().read)
      mcpLookSession_.ownerPolicy({});
    auto request = mcpLookPipe_.take();
    if (!request) return;
    if (!mcpLookOffline()) { mcpLookPipe_.respond("ERR offline_only"); return; }
    const auto now=std::chrono::steady_clock::now();
    if(now-mcpLookLastRequest_<std::chrono::milliseconds(50)){mcpLookPipe_.respond("ERR rate_limit");return;}
    mcpLookLastRequest_=now;
    mcpLookPipe_.respond(deckboy::mcp_look::command(mcpLookSession_, *request, projectEditSerial_));
  }
  bool handleMcpLookSettingsClick(int action) {
    using namespace deckboy::mcp_look;
    if (action < kSettingsActionMcpRead || action > kSettingsActionMcpUndo) return false;
    // This flag is only scoped around a real left-button SDL event on the
    // desk control window. Generic remote CLICK invokes the handler directly
    // (and increments remoteDispatchDepth_), so cannot grant/accept permissions.
    if (!mcpOwnerPointerEvent_ || remoteDispatchDepth_ != 0 || remoteCallerIsNetwork_) return true;
    if (!mcpLookUiVisible()) return true;
    auto p = mcpLookSession_.policy();
    if (action == kSettingsActionMcpRead && p.read) {
      mcpLookSession_.ownerPolicy({}); return true; // immediate local revoke
    }
    if (!mcpLookOffline()) {triggerToast("MCP look requires an offline desk"); return true;}
    if (action == kSettingsActionMcpUndo) {
      if (!mcpLookUndo_) { triggerToast("No MCP preset to undo"); return true; }
      if (!undoOwnerPreset(*mcpLookUndo_)) {triggerToast("MCP undo refused: preset changed"); return true;}
      mcpLookUndo_.reset();readEffectPresets();triggerToast("MCP preset reverted");return true;
    }
    if (!mcpLookPipe_.available()) {triggerToast("MCP client disconnected");return true;}
    if (action == kSettingsActionMcpCancel) {mcpLookSession_.ownerCancel();triggerToast("MCP proposal cancelled");return true;}
    if (action == kSettingsActionMcpAccept) {
      const auto& pending=mcpLookSession_.pending();
      if(!pending){triggerToast("No MCP save proposal");return true;}
      const auto r=mcpLookSession_.ownerAccept(pending->draftRevision,projectEditSerial_,
        [this](const Proposal& proposal){
          readEffectPresets();
          for(const auto& saved:effectPresets_)if(effectPresetKey(saved.name)==effectPresetKey(proposal.name))return false;
          // No selected cue, motion driver, file path or existing preset is used.
          // Owner-only create-exclusive preset with its own one-record local undo.
          auto record=createOwnerPreset(effectPresetsUserDir(),proposal,serializeCueEffects(proposal.stack));
          if(!record)return false;
          mcpLookUndo_=std::move(*record);readEffectPresets();return true;
        });
      triggerToast(r.ok?"MCP preset saved":"MCP save refused: name or show changed");
      return true;
    }
    if (action == kSettingsActionMcpRead) p.read=true;
    else if (!p.read) {triggerToast("Enable MCP look read access first");return true;}
    else if (action == kSettingsActionMcpBuild) {p.build=!p.build;if(!p.build)p.proposeSave=false;}
    else if (action == kSettingsActionMcpImage) p.previewImage=!p.previewImage;
    else if (action == kSettingsActionMcpPropose) {
      if(!p.build){triggerToast("Enable MCP draft edits first");return true;}
      p.proposeSave=!p.proposeSave;
    }
    mcpLookSession_.ownerPolicy(p); // every permission change invalidates scratch/proposal
    return true;
  }
#endif
