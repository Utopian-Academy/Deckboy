// ============================================================================
// app_settings_actions.ipp — what a press in the Settings window does.
//
// handleSettingsClick() and its Part2/Part3 continuations route each settings
// control's action id (kSettingsAction*) to its handler, with the phone, sync
// and no-screen handlers they call. The drawing stays in
// app_render_settings.ipp; tools/audit_actions.py checks that every id a
// control sends is handled here.
//
// Part of class App — included inside the class body by app_render_settings.ipp,
// at the place these functions used to stand. Do NOT compile it separately.
// ============================================================================

  void handlePhoneSettingsAction(int action) {
    if (action == kSettingsActionPhoneLeadOn) {
      project_.syncLead = true;
      markProjectDirty();
      triggerToast("This desk leads: phones can follow it");
      return;
    }
    const bool identify = action >= kSettingsActionPhoneIdentifyBase;
    const int row = action - (identify ? kSettingsActionPhoneIdentifyBase : kSettingsActionPhonePlaysBase);
    if (row < 0 || row >= static_cast<int>(settingsPhoneRows_.size())) return;
    SyncFollower* phone = findPhone(settingsPhoneRows_[static_cast<std::size_t>(row)]);
    if (!phone) return;
    if (identify) {
      identifyPhone(*phone);
      return;
    }
    const int plays = nextPhonePlays(phonePlaysFor(phone->name));
    setPhonePlays(phone->name, plays);
    triggerToast(deckboy::core::i18n::format("{1} plays {2}", {phone->name, phonePlaysLabel(plays)}));
  }

  void handleSyncSettingsAction(int action) {
    if (action == kSettingsActionSyncFollowHost) {
      settingsOpen_ = false;
      openInlineTextEditor("settings.sync_follow_host", "Follow a desk",
                           "The leading desk's IP address, like 192.168.1.20 (or 192.168.1.20:5510). Empty = do not follow",
                           project_.syncFollowHost,
                           [this](const std::string& value) {
                             project_.syncFollowHost = trim(value);
                             markProjectDirty();
                             startDeskFollow();
                             triggerToast(project_.syncFollowHost.empty()
                                            ? std::string("Not following another desk")
                                            : deckboy::core::i18n::format("Following {1} as a {2}",
                                                {project_.syncFollowHost, deckboy::core::i18n::translate(project_.syncFollowRole)}));
                           });
    } else if (action == kSettingsActionSyncFollowRole) {
      project_.syncFollowRole = project_.syncFollowRole == "fleet" ? "backup" : "fleet";
      markProjectDirty();
      if (!project_.syncFollowHost.empty()) startDeskFollow();
    } else if (action == kSettingsActionSyncTakeoverMs) {
      static const int steps[] = {500, 1000, 2000, 4000};
      int next = steps[0];
      for (int i = 0; i < 4; ++i) {
        if (steps[i] == project_.syncTakeoverMs) { next = steps[(i + 1) % 4]; break; }
      }
      project_.syncTakeoverMs = next;
      markProjectDirty();
    } else if (action == kSettingsActionSyncBackupAtem) {
      settingsOpen_ = false;
      openInlineTextEditor("settings.sync_backup_atem", "Backup cuts the ATEM to",
                           "The switcher input this desk is on. At a takeover the backup cuts the programme to it. 0 = no cut",
                           std::to_string(project_.syncBackupAtemInput),
                           [this](const std::string& value) {
                             project_.syncBackupAtemInput = std::clamp(std::atoi(trim(value).c_str()), 0, 9999);
                             markProjectDirty();
                           });
    } else if (action == kSettingsActionSyncBackupDrill) {
      if (backupLive_) backupRearm();
      else backupTakeOver("drill", true);
    } else if (action == kSettingsActionOperatorLock) {
      const bool lock = !networkOperatorLock_.load();
      networkOperatorLock_.store(lock);   // until Deckboy closes, like SHOWLOCK: never saved in the show
      showLog("CONTROL", lock ? "network operator lock ON" : "network operator lock OFF");
      triggerToast(lock ? "Phones, panels and other machines can run the show, not change it"
                        : "Phones, panels and other machines can run and change the show");
    } else if (action == kSettingsActionSyncLeadToggle) {
      if (project_.syncLead) endSyncLead("the leading desk stopped leading");
      project_.syncLead = !project_.syncLead;
      if (!project_.syncLead) syncFollowers_.clear();
      triggerToast(project_.syncLead ? "Leading: other machines may follow this desk" : "No longer leading");
      markProjectDirty();
    }
  }

  // NO SCREEN's own Resolution (237) and Refresh rate (241): the rows
  // offer the output's own raster and rate instead of the show-wide ones.
  // Its own function: the click chain is at MSVC's nesting limit (C1061).
  bool handleNoScreenSettingsClick(const SettingsButton& sb) {
    if ((sb.action != 237 && sb.action != 241) || !focusedOutput().noScreen) return false;
    if (sb.action == 237) {
        // NO SCREEN: its own raster, the standard ones first.
        const OutputTarget& o = focusedOutput();
        openDropdown("settings.noscreen_raster", sb.rect,
                     {{"1280x720", "1280x720 (720p)"}, {"1920x1080", "1920x1080 (1080p)"},
                      {"3840x2160", "3840x2160 (2160p UHD)"}, {"custom", "Custom..."}},
                     std::to_string(o.noScreenWidth) + "x" + std::to_string(o.noScreenHeight),
                     [this](const std::string& value) {
                       if (value == "custom") {
                         const OutputTarget& f = focusedOutput();
                         openInlineTextEditor("settings.noscreen_raster_custom", "Output Raster",
                                              "WIDTHxHEIGHT (e.g. 2560x1080)",
                                              std::to_string(f.noScreenWidth) + "x" + std::to_string(f.noScreenHeight),
                                              [this](const std::string& raw) {
                                                const std::string t = toUpper(trim(raw));
                                                const auto x = t.find('X');
                                                try {
                                                  if (x != std::string::npos && x > 0 && x + 1 < t.size()) {
                                                    setFocusedNoScreenFormat(std::stoi(t.substr(0, x)), std::stoi(t.substr(x + 1)), -1.0);
                                                    return;
                                                  }
                                                } catch (...) {
                                                }
                                                triggerToast("raster: invalid");
                                              });
                         return;
                       }
                       const auto x = value.find('x');
                       setFocusedNoScreenFormat(std::stoi(value.substr(0, x)), std::stoi(value.substr(x + 1)), -1.0);
                     });
      return true;
    }
    if (sb.action == 241) {
        // NO SCREEN: its own rate, the broadcast ones.
        const double own = focusedOutput().noScreenRateHz;
        openDropdown("settings.noscreen_rate", sb.rect,
                     {{"0", "auto (the show's, or 60)"}, {"23.976", "23.98"}, {"24", "24"}, {"25", "25"},
                      {"29.97", "29.97"}, {"30", "30"}, {"50", "50"}, {"59.94", "59.94"}, {"60", "60"}},
                     own > 1.0 ? formatRefreshRateLabel(own) : std::string("0"),
                     [this](const std::string& value) {
                       try {
                         setFocusedNoScreenFormat(0, 0, deckboy::core::utils::finiteStod(value));
                       } catch (...) {
                       }
                     });
      return true;
    }
    return false;
  }

#if defined(DECKBOY_EXPERIMENTAL_MUSICAL_BUS)
  unsigned musicalRouteReadings(const Cue* c,
      std::array<deckboy::effects::MusicalBaseLive,deckboy::experimental::musical::maxMultiRoutes>& readings) {
    if(!c)return 0;
    unsigned n=deckboy::effects::musicalRouteReadout(c->id,c->effects,readings);
    if(!deckIsOnAir(project_.focusedDeckIndex)||deckIsHeldOffOutput(project_.focusedDeckIndex))return n;
    auto settings=c->liquid;std::array<deckboy::source_music::Reading,3> source{};
    const unsigned count=deckboy::source_music::resolve(deckboy::source_music::cueIdentity(*c),settings,source,false);
    for(unsigned i=0;i<count&&n<readings.size();++i)if(!source[i].manualPriority)
      readings[n++]={0,source[i].slot,source[i].base,source[i].live,source[i].config};
    return n;
  }
  std::string musicalSourceRouteLabel(const Cue& cue,unsigned slot) {
    const auto source=deckboy::source_music::cueIdentity(cue);
    if(source.mode<0||slot>=deckboy::source_music::labels.size())return deckboy::core::i18n::translate("No matching effect");
    return deckboy::core::i18n::translate(std::string(deckboy::liquid::names[static_cast<std::size_t>(source.mode)]))+" / "+
      deckboy::core::i18n::translate(deckboy::source_music::labels[slot]);
  }
#endif
  void handleSettingsClick(int mx, int my) {
    // Check close button
    if (pointInRect(mx, my, settingsCloseBtn_)) {
      settingsOpen_ = false;
      uiWatchdogPopupEvent("settings_modal", false);
      return;
    }
    if (!settingsOpen_) return;
    if (settingsTab_ == 4 && nook_.open && handleNookClick(mx, my)) return;

    for (const auto& sb : settingsBtns_) {
      if (!pointInRect(mx, my, sb.rect)) continue;
      if (handleFixtureSettingsClick(sb.action)) continue;
      if (handleMidiMapSettingsClick(sb)) continue;
      if (handleNoScreenSettingsClick(sb)) continue;
      if (handleEncoderSettingsClick(sb)) continue;
#ifdef DECKBOY_EXPERIMENTAL_MCP_LOOK_APP
      if (handleMcpLookSettingsClick(sb.action)) continue;
#endif
      if (handleWebHttpsSettingsClick(sb)) continue;   // app_web_https.ipp, off the C1061 chain
#if defined(DECKBOY_EXPERIMENTAL_PROJECTION_CALIBRATION)
      if (handleProjectionCalibrationAction(sb.action)) continue;
#endif
#if defined(DECKBOY_EXPERIMENTAL_MUSICAL_BUS)
      // Session-only owner action; no project writes. Off long MSVC chain.
      if(sb.action==kSettingsActionMusicalBind||sb.action==kSettingsActionMusicalUnbind||sb.action==kSettingsActionMusicalInspect){
        if(remoteDispatchDepth_!=0||remoteCallerIsNetwork_)continue; // local operator only
        namespace music=deckboy::experimental::musical;
        if(!music::multiRouteMode())continue;
        if(sb.action==kSettingsActionMusicalInspect){
          const Cue* c=activeCuePtr(project_.focusedDeckIndex);std::array<deckboy::effects::MusicalBaseLive,music::maxMultiRoutes> list{};
          const unsigned n=musicalRouteReadings(c,list);
          if(n){unsigned i=0;for(;i<n;++i)if(list[i].effectToken==musicalInspectToken_&&list[i].slot==musicalInspectSlot_)break;
            const auto& r=list[i==n?0:(i+1)%n];musicalInspectToken_=r.effectToken;musicalInspectSlot_=r.slot;}
          continue;
        }
        Cue* c=selectedCueMutable();if(!c){triggerToast("Musical route unavailable");continue;}
        const std::string cueUuid=c->id;const auto draft=music::routeConfig();
        std::vector<music::RouteKey> keys;std::vector<std::pair<std::string,std::string>> choices;
        auto append=[&](const music::RouteKey& key,const deckboy::effects::CueEffect* fx,unsigned index){
          std::string label=std::to_string(index+1)+" / ";
          if(deckboy::source_music::isSource(key))label=musicalSourceRouteLabel(*c,key.slot);
          else if(fx){const char* param=key.slot==4?"amount":deckboy::effects::cueEffectParamLabelFor(*fx,static_cast<int>(key.slot<4?key.slot:key.slot-1));
            label+=deckboy::core::i18n::translate(deckboy::effects::cueEffectLabel(fx->kind))+" / "+deckboy::core::i18n::translate(param?param:"amount");}
          else label+=deckboy::core::i18n::translate("No matching effect");
          choices.emplace_back(std::to_string(keys.size()),std::move(label));keys.push_back(key);
        };
        const bool binding=sb.action==kSettingsActionMusicalBind;
        if(binding){
          // Explicit owner maintenance only. Route definitions for deleted or
          // replaced cues/effects must not silently consume the fixed table.
          if(!music::multiRouteHub().prune([&](const music::RouteKey& key){
            if(deckboy::source_music::isSource(key))return ownsSourceMusicalRoute(key);
            unsigned matches=0;for(const auto& deck:project_.decks)for(const auto& cue:deck.cues){
              if(cue.id!=key.cueUuid)continue;
              for(const auto& fx:cue.effects)
                if(fx.musicalRouteToken==key.effectToken&&static_cast<unsigned>(fx.kind)==key.effectKind)++matches;
            }return matches==1;})){(void)music::multiRouteHub().clear();triggerToast("Musical route unavailable");continue;}
          unsigned sameCue=0;for(const auto& deck:project_.decks)for(const auto& cue:deck.cues)if(cue.id==cueUuid)++sameCue;
          if(sameCue!=1){triggerToast("Musical route unavailable");continue;}
          // Assign metadata only on explicit menu open, not per frame/persistence.
          // The callback uses actual immutable token rather than captured index.
          for(unsigned i=0;i<c->effects.size();++i){auto& fx=c->effects[i];
            for(unsigned slot=0;slot<7;++slot)if(deckboy::effects::musicalSlotEligible(fx,slot)){
              if(!fx.musicalRouteToken)fx.musicalRouteToken=music::nextEffectRouteToken();
              if(deckboy::effects::uniqueMusicalToken(c->effects,fx.musicalRouteToken))append({cueUuid,fx.musicalRouteToken,static_cast<unsigned>(fx.kind),slot},&fx,i);
            }
          }
          const auto source=deckboy::source_music::cueIdentity(*c);
          if(source.mode>=0)for(unsigned slot=0;slot<deckboy::source_music::labels.size();++slot){
            const auto key=deckboy::source_music::key(source,slot);
            if(ownsSourceMusicalRoute(key))append(key,nullptr,0);
          }
        }else {
          const auto defs=music::multiRouteHub().snapshot();
          for(unsigned i=0;i<defs->count;++i){const auto& key=defs->entries[i].key;if(key.cueUuid!=cueUuid)continue;
            if(deckboy::source_music::isSource(key)){append(key,nullptr,0);continue;}
            unsigned j=0;for(;j<c->effects.size();++j)if(c->effects[j].musicalRouteToken==key.effectToken)break;
            append(key,j<c->effects.size()?&c->effects[j]:nullptr,j);}
        }
        if(choices.empty()){triggerToast(binding?"No eligible parameter":"No routes on selected cue");continue;}
        openDropdown(binding?"settings.musical_bind":"settings.musical_unbind",sb.rect,choices,"",
          [this,cueUuid,draft,keys=std::move(keys),binding](const std::string& choice){
            if(remoteDispatchDepth_!=0||remoteCallerIsNetwork_)return;
            namespace music=deckboy::experimental::musical;
            if(!music::multiRouteMode())return;
            Cue* selected=selectedCueMutable();if(!selected||selected->id!=cueUuid)return;
            const auto found=std::find_if(keys.begin(),keys.end(),[&](const auto& key){return std::to_string(&key-keys.data())==choice;});
            if(found==keys.end())return;
            bool ok=false;
            if(binding){
              unsigned sameCue=0;for(const auto& deck:project_.decks)for(const auto& cue:deck.cues)if(cue.id==cueUuid)++sameCue;
              if(sameCue!=1){triggerToast("Musical route unavailable");return;}
              if(deckboy::source_music::isSource(*found)){
                if(ownsSourceMusicalRoute(*found))ok=deckboy::source_music::bind(deckboy::source_music::cueIdentity(*selected),*found,draft);
              }else for(std::size_t j=0;j<selected->effects.size();++j){const auto& fx=selected->effects[j];
                if(fx.musicalRouteToken==found->effectToken&&static_cast<unsigned>(fx.kind)==found->effectKind){
                  ok=deckboy::effects::bindMusicalRoute(cueUuid,selected->effects,j,found->slot,draft);break;}}
            }else ok=music::multiRouteHub().erase(*found);
            if(!ok){triggerToast("Musical route unavailable");return;}
            musicalInspectToken_=found->effectToken;musicalInspectSlot_=found->slot;
            controlPreviewFrameIdx_=static_cast<std::uint64_t>(-1);
            for(auto& rt:outputRuntimes_){rt.layerBridgeFrameIndices.clear();rt.layerGpuFxRan.clear();}
            if(previewTransitionRuntime_){previewTransitionRuntime_->layerBridgeFrameIndices.clear();previewTransitionRuntime_->layerGpuFxRan.clear();}
            triggerToast(binding?"Musical route set":"Musical route removed");
          });
        return;
      }
      if ((sb.action >= kSettingsActionMusicalChladniSession && sb.action <= kSettingsActionMusicalRelease)||sb.action==kSettingsActionMusicalScope) {
        if(remoteDispatchDepth_!=0||remoteCallerIsNetwork_)continue; // no remote CLICK arming
        namespace music=deckboy::experimental::musical;
        if(sb.action==kSettingsActionMusicalChladniSession)
          musicalRuntime_.setChladniSessionEnabled(!deckboy::effects::experimentalMusicalChladniEnabled());
        else if(sb.action==kSettingsActionMusicalScope) musicalRuntime_.setMultiRouteMode(!music::multiRouteMode());
        else {
          auto route=music::routeConfig();
          switch(sb.action){
            case kSettingsActionMusicalTarget:route.target=static_cast<music::RouteTarget>((static_cast<unsigned>(route.target)+1)%static_cast<unsigned>(music::RouteTarget::Count));break;
            case kSettingsActionMusicalSource:route.source=static_cast<music::RouteSource>((static_cast<unsigned>(route.source)+1)%static_cast<unsigned>(music::RouteSource::Count));break;
            case kSettingsActionMusicalDepth:route.depth=(route.depth+1)%static_cast<unsigned>(std::size(music::routeDepths));break;
            case kSettingsActionMusicalAttack:route.attack=(route.attack+1)%static_cast<unsigned>(std::size(music::routeAttacks));break;
            case kSettingsActionMusicalRelease:route.release=(route.release+1)%static_cast<unsigned>(std::size(music::routeReleases));break;
            default:break;
          }
          (void)musicalRuntime_.setRouteConfig(route);
        }
        // A disabled still must not keep its last modulated look.
        // Invalidate keys only; preserve textures and effect history.
        controlPreviewFrameIdx_ = static_cast<std::uint64_t>(-1);
        auto invalidateMusicalLook = [](OutputRuntime& rt) {
          rt.layerBridgeFrameIndices.clear();
          rt.layerGpuFxRan.clear();
        };
        for (auto& rt : outputRuntimes_) invalidateMusicalLook(rt);
        if (previewTransitionRuntime_) invalidateMusicalLook(*previewTransitionRuntime_);
        continue;
      }
#endif
      // FACE (app_face.ipp): a row of the card. Ahead of the click chain,
      // which is at MSVC's nesting limit (C1061).
      if (sb.action >= kSettingsActionFaceBase && sb.action < kSettingsActionFaceBase + 12) {
        static_assert(kFaceSettingRows == 12, "the FACE card's rows: change the range above with them");
        handleFaceSettingsRow(sb.action - kSettingsActionFaceBase);
        continue;
      }
      if (sb.action == kSettingsActionRecordToggle)   { toggleRecording(); continue; }
      if (sb.action == kSettingsActionRenderFile) { settingsOpen_ = false; uiWatchdogPopupEvent("settings_modal", false); openRenderDialog(); continue; }
      // ── The five that were saved but unreachable ────────────────────────
      if (sb.action == kSettingsActionRecordRemux) {
        project_.recordingRemuxOnStop = !project_.recordingRemuxOnStop;
        triggerToast(project_.recordingRemuxOnStop
                       ? "recordings remux to MP4 when the take stops"
                       : "recordings are left as written");
        markProjectDirty();
        continue;
      }
      if (sb.action == kSettingsActionAsioChannels) {
        // Cycles the counts an interface actually offers rather than stepping
        // one at a time: stereo, quad, then the two common multi-out widths.
        static const int kCounts[] = {2, 4, 8, 16, 32, 64, kMaxAudioOutputs};
        constexpr int kCountN = static_cast<int>(sizeof(kCounts) / sizeof(kCounts[0]));
        int at = 0;
        for (int i = 0; i < kCountN; ++i) {
          if (kCounts[i] == project_.asioChannels) { at = i; break; }
        }
        project_.asioChannels = kCounts[(at + 1) % kCountN];
        triggerToast("ASIO outputs: " + std::to_string(project_.asioChannels)
                     + " (takes effect when the driver is re-armed)");
        markProjectDirty();
        continue;
      }
      if (sb.action == kSettingsActionInputMonitor) {
        settingsOpen_ = false;
        inputMonitorOpen_ = true;
        return;
      }
      if (sb.action == kSettingsActionShowControlId) {
        openInlineTextEditor("settings.msc_id", "MSC device id",
                             "0-127; 127 is all-call",
                             std::to_string(project_.showControlDeviceId),
                             [this](const std::string& v) {
                               try {
                                 project_.showControlDeviceId =
                                   std::clamp(std::stoi(trim(v)), 0, 127);
                                 markProjectDirty();
                               } catch (...) { triggerToast("MSC id: invalid"); }
                             });
        continue;
      }
      if (sb.action == kSettingsActionPtpDomain) {
        openInlineTextEditor("settings.ptp_domain", "PTP domain",
                             "0-127; the domain the facility's clock runs on",
                             std::to_string(project_.ptpDomain),
                             [this](const std::string& v) {
                               try {
                                 project_.ptpDomain =
                                   std::clamp(std::stoi(trim(v)), 0, 127);
                                 markProjectDirty();
                               } catch (...) { triggerToast("PTP domain: invalid"); }
                             });
        continue;
      }
      if (sb.action == kSettingsActionSt2110Interface) {
        openInlineTextEditor("settings.st2110_nic", "ST 2110 network interface",
                             "NIC address or name; empty = the default route",
                             focusedOutput().st2110Interface,
                             [this](const std::string& v) {
                               project_.outputs[project_.focusedOutputIndex]
                                 .st2110Interface = trim(v);
                               markProjectDirty();
                             });
        continue;
      }
      if (sb.action == kSettingsActionRecordDirPick)  { pickRecordingDir(); continue; }
      if (sb.action == kSettingsActionWatchFolderPick) { pickWatchFolder(); continue; }
      if (sb.action == kSettingsActionWatchFolderClear) {
        Deck& deck = focusedDeckMutable();
        if (deck.watchFolder.empty()) {
          triggerToast(deck.name + " was not watching a folder");
        } else {
          deck.watchFolder.clear();
          markProjectDirty();
          triggerToast(deck.name + ": no longer watching a folder");
        }
        continue;
      }
      if (sb.action == kSettingsActionRecordDirClear) {
        project_.recordingDir.clear();
        markProjectDirty();
        triggerToast("record folder: recordings/ beside the show");
        continue;
      }
      if (sb.action >= 100 && sb.action <= 106) {
        // Tab switch
        settingsTab_ = sb.action - 100;
        settingsVideoSubTab_ = 0;
        settingsVideoScroll_ = 0;
        settingsVideoScrollMax_ = 0;
        settingsSystemScroll_ = 0;
        settingsSystemScrollMax_ = 0;
        settingsNetworkScroll_ = 0;
        settingsNetworkScrollMax_ = 0;
        settingsAudioScroll_ = 0;
        settingsAudioScrollMax_ = 0;
      } else if (sb.action == 200) {
        openDropdown(
          "settings.audio_device",
          sb.rect,
          audioOutputDeviceDropdownChoices(),
          focusedDeck().audioOutputDeviceName,
          [this](const std::string& value) {
            setAudioOutputDevice(value);
          });
        return;
      } else if (sb.action == kSettingsActionMonitorDevice) {
        // "(none)" first, so turning the monitor off is a choice in the list
        // rather than something you have to know to type.
        std::vector<std::pair<std::string, std::string>> choices;
        choices.emplace_back("", "(no monitor)");
        for (const auto& option : audioOutputDeviceDropdownChoices()) {
          if (!option.first.empty()) {
            choices.push_back(option);
          }
        }
        openDropdown("settings.monitor_device", sb.rect, choices,
                     project_.monitorDeviceName,
                     [this](const std::string& value) {
                       project_.monitorDeviceName = value;
                       markProjectDirty();
                       // The only part of the monitor that touches hardware,
                       // so the only part that reopens anything.
                       for (int d = 0;
                            d < static_cast<int>(project_.decks.size()); ++d) {
                         reopenDeckAudioOutput(
                           d, project_.decks[d].audioOutputDeviceName);
                       }
                       applyAudioMonitorSelection();
                       triggerToast(value.empty()
                                      ? std::string("monitor off")
                                      : ("monitoring on " + value));
                     });
        return;
      } else if (sb.action == kSettingsActionMonitorDeck) {
        std::vector<std::pair<std::string, std::string>> choices;
        choices.emplace_back("-1", "follow the focused playlist");
        for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
          choices.emplace_back(std::to_string(d), deckLabel(d));
        }
        openDropdown("settings.monitor_deck", sb.rect, choices,
                     std::to_string(project_.monitorDeckIndex),
                     [this](const std::string& value) {
                       project_.monitorDeckIndex = std::atoi(value.c_str());
                       applyAudioMonitorSelection();
                       markProjectDirty();
                       triggerToast(project_.monitorDeckIndex < 0
                         ? std::string("monitor follows the focused playlist")
                         : ("monitoring " + deckLabel(monitoredDeckIndex())));
                     });
        return;
      } else if (sb.action == 201) {
        project_.uiSoundsEnabled = !project_.uiSoundsEnabled;
        markProjectDirty();
      } else if (sb.action == kSettingsActionLessonVoice) {
        setLessonVoice(nextLessonVoice());
      } else if (sb.action == kSettingsActionHoverTipsToggle) {
        project_.hoverTipsEnabled = !project_.hoverTipsEnabled;
        triggerToast(project_.hoverTipsEnabled ? "hover tips on" : "hover tips off");
        markProjectDirty();
      } else if (sb.action == kSettingsActionMiamiCursorToggle) {
        project_.miamiCursorEnabled = !project_.miamiCursorEnabled;
        refreshMiamiCursor();
        triggerToast(project_.miamiCursorEnabled ? "miami cursor on"
                                                 : "system cursor");
        markProjectDirty();
      } else if (sb.action == 203) {
        toggleJumpMode();
      } else if (sb.action == 204) {
        setJumpTransitionEnabled(!project_.jumpTransitionEnabled);
      } else if (sb.action == 205) {
        cyclePanicProfile(-1);
      } else if (sb.action == 206) {
        cyclePanicProfile(1);
      } else if (sb.action == 207) {
        triggerPanicProfile();
      } else if (sb.action == 208) {
        adjustPanicFadeSeconds(-0.1);
      } else if (sb.action == 209) {
        adjustPanicFadeSeconds(0.1);
      } else if (sb.action == 212) {
        setPanicAutoRestoreEnabled(!project_.panicAutoRestore);
      } else if (sb.action == 213) {
        setTimecodeJamSyncEnabled(!focusedDeck().timecodeJamSyncEnabled);
      } else if (sb.action == 214) {
        setTimecodeFreewheelSeconds(focusedDeck().timecodeFreewheelSeconds - 0.1);
      } else if (sb.action == 215) {
        setTimecodeFreewheelSeconds(focusedDeck().timecodeFreewheelSeconds + 0.1);
      } else if (sb.action == 221) {
        settingsOpen_ = false;
        openInlineCueRenumberEditor(true);
      } else if (sb.action == kSettingsActionPlaylistPrefsEdit) {
        editFocusedDeckPlaylistPreferences();
      } else if (sb.action == kSettingsActionPlaylistDefaultLoopToggle) {
        Deck& deck = focusedDeckMutable();
        deck.playlistDefaultLoop = !deck.playlistDefaultLoop;
        triggerToast(std::string("new cues loop: ") + (deck.playlistDefaultLoop ? "on" : "off"));
        markProjectDirty();
      } else if (sb.action == kSettingsActionPlaylistDefaultFadeInToggle) {
        Deck& deck = focusedDeckMutable();
        deck.playlistDefaultFadeInEnabled = !deck.playlistDefaultFadeInEnabled;
        triggerToast(std::string("new cues fade in: ") + (deck.playlistDefaultFadeInEnabled ? "on" : "off"));
        markProjectDirty();
      } else if (sb.action == kSettingsActionPlaylistDefaultFadeOutToggle) {
        Deck& deck = focusedDeckMutable();
        deck.playlistDefaultFadeOutEnabled = !deck.playlistDefaultFadeOutEnabled;
        triggerToast(std::string("new cues fade out: ") + (deck.playlistDefaultFadeOutEnabled ? "on" : "off"));
        markProjectDirty();
      } else if (sb.action == kSettingsActionPlaylistDefaultAudioToggle) {
        Deck& deck = focusedDeckMutable();
        deck.playlistDefaultAudioEnabled = !deck.playlistDefaultAudioEnabled;
        triggerToast(std::string("new cues audio: ") + (deck.playlistDefaultAudioEnabled ? "on" : "off"));
        markProjectDirty();
      } else if (sb.action == kSettingsActionPlaylistDefaultPauseBeginToggle) {
        Deck& deck = focusedDeckMutable();
        deck.playlistDefaultPauseAtBeginning = !deck.playlistDefaultPauseAtBeginning;
        triggerToast(std::string("new cues pause begin: ") + (deck.playlistDefaultPauseAtBeginning ? "on" : "off"));
        markProjectDirty();
      } else if (sb.action == kSettingsActionPlaylistDefaultPauseEndToggle) {
        Deck& deck = focusedDeckMutable();
        deck.playlistDefaultPauseAtEnd = !deck.playlistDefaultPauseAtEnd;
        triggerToast(std::string("new cues pause end: ") + (deck.playlistDefaultPauseAtEnd ? "on" : "off"));
        markProjectDirty();
      } else if (sb.action == kSettingsActionPlaylistDefaultNextTransitionToggle) {
        Deck& deck = focusedDeckMutable();
        deck.playlistDefaultTransitionToNext = !deck.playlistDefaultTransitionToNext;
        triggerToast(std::string("new cues next transition: ") + (deck.playlistDefaultTransitionToNext ? "on" : "off"));
        markProjectDirty();
      } else if (sb.action == kSettingsActionAudioDelayDec ||
                 sb.action == kSettingsActionAudioDelayInc) {
        int step = sb.action == kSettingsActionAudioDelayInc ? 10 : -10;
        project_.audioDelayMs = std::clamp(project_.audioDelayMs + step, 0, 1000);
        // Applied live next tick (engines sync the atomic alongside master gain).
        triggerToast("A/V delay: " + std::to_string(project_.audioDelayMs) + " ms");
        markProjectDirty();
      } else if (sb.action == kSettingsActionAudioChannelsCycle) {
        // Cycle deck device channels: 2 → 4 → 6 → 8 → 2, reopening the
        // device so the new stream spec applies immediately.
        Deck& deck = focusedDeckMutable();
        // PAST EIGHT NOW. Dante Virtual Soundcard and most ASIO interfaces
        // offer far more, and the crosspoint matrix can only address channels
        // the device was opened wide enough to have.
        int cur = deck.audioOutputChannels;
        deck.audioOutputChannels = (cur <= 2) ? 4 : (cur <= 4) ? 6 : (cur <= 6) ? 8
                                 : (cur <= 8) ? 16 : (cur <= 16) ? 32
                                 : (cur <= 32) ? 64 : (cur <= 64) ? kMaxAudioOutputs : 2;
        reopenDeckAudioOutput(project_.focusedDeckIndex, deck.audioOutputDeviceName);
        triggerToast("audio outs: " + std::to_string(deck.audioOutputChannels)
                     + " ch (" + std::to_string(deck.audioOutputChannels / 2) + " pairs)");
        markProjectDirty();
      } else if (sb.action == kSettingsActionAudioBufferCycle) {
        // Cycle audio buffer: 256 → 512 → 1024 → 2048 → 256
        int cur = project_.audioBufferSamples;
        int next = (cur <= 256) ? 512 : (cur <= 512) ? 1024 : (cur <= 1024) ? 2048 : 256;
        project_.audioBufferSamples = next;
        triggerToast("audio buffer: " + std::to_string(next) + " smp (restart to apply)");
        markProjectDirty();
      } else if (sb.action == 210) {
        // Toggle MIDI
        midiEnabled_ = !midiEnabled_;
        if (midiEnabled_) startMidiInput(); else stopMidiInput();
      } else if (sb.action == 211) {
        // The inputs connected now, in the order Deckboy would pick them
        // (as --devices lists them); a port that is set but unplugged, so
        // it can be seen and kept; and the text box, for a name not here.
        std::vector<std::pair<std::string, std::string>> choices;
        bool setOneListed = midiDeviceName_().empty();
#if defined(DECKBOY_HAS_MIDI)
        for (const auto& dev : deckboy::platform::midi::MidiInput::listDevices()) {
          choices.emplace_back(dev.name, dev.name);
          if (dev.name == midiDeviceName_()) setOneListed = true;
        }
#endif
        if (!setOneListed) {
          choices.emplace_back(midiDeviceName_(), midiDeviceName_() + "  (not connected)");
        }
        static const std::string kTypeAName = std::string("\x01type");
        choices.emplace_back(kTypeAName, "type a name...");
        openDropdown("settings.midi_port", sb.rect, choices, midiDeviceName_(),
                     [this](const std::string& value) {
                       if (value == kTypeAName) {
                         settingsOpen_ = false;
                         openInlineMidiPortEditor();
                         return;
                       }
                       midiDeviceName_() = value;
                       markProjectDirty();
                       if (midiEnabled_) {
                         stopMidiInput();
                         startMidiInput();
                       }
                     });
        return;
      } else if (sb.action == 220) {
        settingsOpen_ = false;
        openInlineCompanionPortEditor();
      } else if (sb.action == kSettingsActionAllowRemoteToggle) {
        project_.allowRemoteNetwork = !project_.allowRemoteNetwork;
        // Restart all network listeners with new bind address
        stopCompanionControl();
        stopOscQueryServer();
        stopHyperDeckServer();
        if (project_.atemTriggerEnabled) stopAtemBridgeListener();
        if (project_.dmxArtNetEnabled || artNetPixels_) stopArtNetBridgeListener();
        if (project_.nmcSyncEnabled) stopNmcSyncBridge();
        startCompanionControl();
        if (project_.oscQueryEnabled) startOscQueryServer();
        startHyperDeckServer();
        if (project_.atemTriggerEnabled) startAtemBridgeListener();
        if (project_.dmxArtNetEnabled || artNetPixels_) startArtNetBridgeListener();
        if (project_.nmcSyncEnabled) startNmcSyncBridge();
        triggerToast(project_.allowRemoteNetwork ? "network: remote connections enabled" : "network: local only");
        markProjectDirty();
      } else if (sb.action == kSettingsActionTrustedControllers) {
        settingsOpen_ = false;
        openInlineTextEditor("settings.trusted_controllers", "Trusted controllers",
                             "IPv4 addresses or a.b.c.d/bits, comma separated; empty = only this computer",
                             project_.trustedControllers,
                             [this](const std::string& value) {
                               if (const std::string bad = invalidTrustEntries(value); !bad.empty()) {
                                 triggerToast("not an address: " + bad, ToastKind::Warning, kToastReadableMs);
                                 return;
                               }
                               project_.trustedControllers = trim(value);
                               markProjectDirty();
                               refreshControlTrust();
                               triggerToast(project_.trustedControllers.empty()
                                              ? "trusted controllers: only this computer"
                                              : "trusted controllers: " + project_.trustedControllers);
                             });
      } else if (sb.action == kSettingsActionCompanionPassphrase) {
        settingsOpen_ = false;
        openInlineTextEditor("settings.companion_passphrase", "Companion passphrase",
                             "8+ characters; other machines send AUTH <passphrase> first. Empty = off",
                             project_.companionPassphrase,
                             [this](const std::string& value) {
                               const std::string cleaned = trim(value);
                               if (!cleaned.empty() && cleaned.size() < 8) {
                                 triggerToast("passphrase: use 8 or more characters",
                                              ToastKind::Warning, kToastReadableMs);
                                 return;
                               }
                               project_.companionPassphrase = cleaned;
                               markProjectDirty();
                               refreshControlTrust();
                               triggerToast(cleaned.empty() ? "companion passphrase: off"
                                                            : "companion passphrase: set");
                             });
      } else if ((sb.action >= kSettingsActionSyncLeadToggle && sb.action <= kSettingsActionSyncBackupAtem) ||
                 sb.action == kSettingsActionOperatorLock) {
        handleSyncSettingsAction(sb.action);
      } else if (sb.action == kSettingsActionPhoneLeadOn ||
                 (sb.action >= kSettingsActionPhonePlaysBase && sb.action < kSettingsActionPhonePlaysBase + kMaxPhoneRows) ||
                 (sb.action >= kSettingsActionPhoneIdentifyBase && sb.action < kSettingsActionPhoneIdentifyBase + kMaxPhoneRows)) {
        handlePhoneSettingsAction(sb.action);
      } else if (sb.action == kSettingsActionTrustLastRefused) {
        if (!controlLastRefused_.empty()) trustController(controlLastRefused_);
      } else if (sb.action == kSettingsActionOutputHdrToggle) {
        // OFF -> AUTO -> ON -> OFF.
        const int at = std::clamp(project_.focusedOutputIndex, 0, 31);
        const bool on = (project_.hdrOutputs >> at) & 1u, autoOn = (project_.hdrAutoOutputs >> at) & 1u;
        handleRemoteCommand(std::string("OUTPUT HDR ") + (on ? "OFF" : autoOn ? "ON" : "AUTO"));
      } else if (sb.action == kSettingsActionLearnBasics) {
        beginTutorial();
      } else if (sb.action == kSettingsActionOutputHdrSignal) {
        handleRemoteCommand(std::string("OUTPUT HDR SIGNAL ") +
                            (hdrSignalHlg(project_.focusedOutputIndex) ? "PQ" : "HLG"));
      } else if (sb.action == kSettingsActionOutputHdrWhite) {
        static constexpr int kWhites[] = {100, 150, 203, 250, 300};
        int next = kWhites[0];
        for (int w : kWhites) if (w > project_.hdrSdrWhiteNits) { next = w; break; }
        project_.hdrSdrWhiteNits = next;
        markProjectDirty();
      } else if (sb.action == kSettingsActionLiveCaptionsToggle) {
        setLiveCaptionsEnabled(!project_.liveCaptionsEnabled);
      } else if (sb.action == kSettingsActionLiveCaptionsSource) {
        cycleLiveCaptionsSource();
      } else if (sb.action >= kSettingsActionCaptionModelBase && sb.action < kSettingsActionCaptionModelBase + 4) {
        fetchCaptionModel(deckboy::captioning::kModelChoices[sb.action - kSettingsActionCaptionModelBase].token);
      } else if (sb.action == kSettingsActionLiveCaptionsLanguage) {
        cycleCaptionsModel();
      } else if (sb.action == kSettingsActionLiveCaptionsLines) {
        project_.liveCaptionsLines = project_.liveCaptionsLines % 3 + 1;
        markProjectDirty();
      } else if (sb.action == kSettingsActionLiveCaptionsPosition) {
        project_.liveCaptionsTop = !project_.liveCaptionsTop;
        markProjectDirty();
      } else if (sb.action == kSettingsActionLiveCaptionsSize) {
        static constexpr int kSizes[] = {75, 100, 125, 150};
        int next = kSizes[0];
        for (int size : kSizes) if (size > project_.liveCaptionsSize) { next = size; break; }
        project_.liveCaptionsSize = next;
        markProjectDirty();
      } else if (sb.action == kSettingsActionLiveCaptionsTranscript) {
        project_.liveCaptionsTranscript = !project_.liveCaptionsTranscript;
        markProjectDirty();
        if (project_.liveCaptionsTranscript)
          triggerToast("live captions transcript: " + (deckboy::core::Paths::stateDir() / "captions").string());
      } else if (sb.action >= kSettingsActionLiveCaptionsOutputBase &&
                 sb.action < kSettingsActionLiveCaptionsOutputBase + 8) {
        project_.liveCaptionsOutputs ^= 1u << (sb.action - kSettingsActionLiveCaptionsOutputBase);
        markProjectDirty();
      } else if (sb.action == kSettingsActionOscQueryToggle) {
        setOscQueryEnabled(!project_.oscQueryEnabled);
      } else if (sb.action == kSettingsActionAudioSampleRateDropdown) {
        // Only the rates the desk is built for. 48000 is named as the video
        // standard because that is the reason it is the default, and an
        // operator changing it should know what they are leaving.
        std::vector<std::pair<std::string, std::string>> rates {
          {"44100", "44100 Hz  (CD, music rigs)"},
          {"48000", "48000 Hz  (video standard)"},
          {"88200", "88200 Hz"},
          {"96000", "96000 Hz"},
          {"192000", "192000 Hz"},
        };
        openDropdown("settings.audio_sample_rate", sb.rect, rates,
                     std::to_string(project_.audioSampleRate),
                     [this](const std::string& value) {
                       setAudioSampleRate(std::atoi(value.c_str()));
                     });
        return;
      } else if (sb.action == kSettingsActionVmixToggle) {
        setVmixApiEnabled(!project_.vmixApiEnabled);
      } else if (sb.action == kSettingsActionVmixHttpPortPrompt) {
        settingsOpen_ = false;
        openInlineVmixPortEditor(true);
      } else if (sb.action == kSettingsActionVmixTcpPortPrompt) {
        settingsOpen_ = false;
        openInlineVmixPortEditor(false);
      } else if (sb.action == kSettingsActionWebMonitorToggle) {
        setWebMonitorEnabled(!project_.webMonitorEnabled);
      } else if (sb.action == kSettingsActionWebRemoteToggle) {
        setWebRemoteEnabled(!project_.webRemoteEnabled);
      } else if (sb.action == kSettingsActionWebMonitorLowLatency) {
        setWebMonitorLowLatency(!project_.webMonitorLowLatency);
      } else if (sb.action == kSettingsActionWebMonitorQr) {
        openWebMonitorQr();
      } else if (sb.action == kSettingsActionSpaceTakes) {
        project_.spaceTakes = !project_.spaceTakes;
        triggerToast(project_.spaceTakes ? "Space takes (Shift+Space plays and pauses)" : "Space plays and pauses");
        markProjectDirty();
      } else if (sb.action == kSettingsActionTakeSelectsNext) {
        project_.takeSelectsNext = !project_.takeSelectsNext;
        triggerToast(project_.takeSelectsNext ? "TAKE selects the next cue" : "TAKE leaves the selection where it is");
        markProjectDirty();
      } else if (sb.action == kSettingsActionGoGuardCycle) {
        static constexpr int kSteps[] = {0, 250, 500, 1000};
        int next = 0;
        for (int i = 0; i < 4; ++i) {
          if (project_.goGuardMs == kSteps[i]) next = kSteps[(i + 1) % 4];
        }
        project_.goGuardMs = next;
        triggerToast(next == 0 ? "double-GO guard off" : "double-GO guard: " + std::to_string(next) + " ms");
        markProjectDirty();
      } else if (sb.action == kSettingsActionPhonePair) {
        openPhonePairQr();
      } else if (sb.action == kSettingsActionPhoneForget) {
        forgetPairedPhones();
      } else if (sb.action == kSettingsActionPhoneTailnet) {
        if (webRemoteTailnetUrl().empty()) {
          triggerToast("from anywhere: install Tailscale on this computer and the phone, then turn phone control on",
                       ToastKind::Warning, kToastReadableMs);
        } else {
          openPhonePairQr(true);
        }
      } else if (sb.action == kSettingsActionPhoneHaptics) {
        setPhoneHaptics(!project_.webRemoteHaptics);
      } else if (sb.action == kSettingsActionWebMonitorSource) {
        // To the web output's own page, where its Source is chosen.
        if (ensureWebMonitorProgrammeOutput()) {
          project_.focusedOutputIndex = findStreamOutputForProtocol("web");
          settingsTab_ = 3;
        }
      } else if (sb.action == kSettingsActionWebMonitorShareToggle) {
        setWebMonitorShare(!project_.webMonitorShareLan);
      } else if (sb.action == kSettingsActionWebMonitorQualityDropdown) {
        std::vector<std::pair<std::string, std::string>> choices {
          {"720", "720p (lower bandwidth)"},
          {"1080", "1080p (default)"},
          {"1440", "1440p"},
          {"2160", "2160p (highest bandwidth)"},
        };
        openDropdown("settings.web_monitor_quality", sb.rect, choices,
                     std::to_string(project_.webMonitorMaxHeight),
                     [this](const std::string& value) {
                       setWebMonitorMaxHeight(std::atoi(value.c_str()));
                     });
        return;
      } else if (sb.action == kSettingsActionWebMonitorClientsPrompt) {
        settingsOpen_ = false;
        openInlineTextEditor("settings.web_monitor_clients", "Web Monitor Viewers",
                             "live pictures sent at once, 1-64 (default 8)",
                             std::to_string(project_.webMonitorMaxClients),
                             [this](const std::string& value) {
                               try {
                                 const int n = std::stoi(trim(value));
                                 if (n >= 1 && n <= 64) { setWebMonitorMaxClients(n); return; }
                               } catch (...) {
                               }
                               triggerToast("web monitor viewers: 1-64", ToastKind::Warning,
                                            kToastReadableMs);
                             });
      } else if (sb.action == kSettingsActionWebMonitorPortPrompt) {
        settingsOpen_ = false;
        openInlineTextEditor("settings.web_monitor_port", "Web Monitor Port",
                             "port number (default 8090)", std::to_string(project_.webMonitorPort),
                             [this](const std::string& value) {
                               try {
                                 const int p = std::stoi(trim(value));
                                 if (p > 0 && p < 65536) { setWebMonitorPort(p); return; }
                               } catch (...) {
                               }
                               triggerToast("web monitor port: invalid");
                             });
      } else if (sb.action == kSettingsActionWebMonitorPinPrompt) {
        settingsOpen_ = false;
        openInlineTextEditor("settings.web_monitor_pin", "Web Monitor PIN",
                             "8+ characters; letters and symbols are allowed",
                             project_.webMonitorPin,
                             [this](const std::string& value) { setWebMonitorPin(value); });
      } else if (sb.action == kSettingsActionOscQueryPortPrompt) {
        settingsOpen_ = false;
        openInlineOscQueryPortEditor();
      } else if (sb.action == kSettingsActionOscFeedbackMirrorToggle) {
        setOscFeedbackMirrorEnabled(!project_.oscFeedbackMirrorEnabled);
      } else if (sb.action == kSettingsActionOscFeedbackRatePrompt) {
        settingsOpen_ = false;
        openInlineOscFeedbackRateEditor();
      } else if (sb.action == kSettingsActionIntegrationAtemToggle) {
        setIntegrationAdapterEnabled("ATEM", !project_.atemTriggerEnabled);
      } else if (sb.action == kSettingsActionIntegrationNdiTriggerToggle) {
        setIntegrationAdapterEnabled("NDI", !project_.ndiTriggerEnabled);
      } else if (sb.action == kSettingsActionIntegrationNmcToggle) {
        setIntegrationAdapterEnabled("NMC", !project_.nmcSyncEnabled);
      } else if (sb.action == kSettingsActionIntegrationMtcToggle) {
        setIntegrationAdapterEnabled("MTC", !project_.mtcIngestEnabled);
      } else if (sb.action == kSettingsActionIntegrationLtcToggle) {
        setIntegrationAdapterEnabled("LTC", !project_.ltcIngestEnabled);
      } else if (sb.action == kSettingsActionIntegrationArtNetToggle) {
        setIntegrationAdapterEnabled("ARTNET", !project_.dmxArtNetEnabled);
      } else if (sb.action == kSettingsActionIntegrationArtNetPortPrompt) {
        settingsOpen_ = false;
        openInlineArtNetPortEditor();
      } else if (sb.action == kSettingsActionIntegrationTslToggle) {
        project_.tslTallyEnabled = !project_.tslTallyEnabled;
        if (project_.tslTallyEnabled) {
          startTslTally();
          triggerToast("tally: enabled");
        } else {
          stopTslTally();
          triggerToast("tally: disabled");
        }
        markProjectDirty();
      } else if (sb.action == kSettingsActionIntegrationTslPortPrompt) {
        settingsOpen_ = false;
        openInlineTextEditor("tsl_port", "TSL Tally", "Tally port (default 5800)",
          std::to_string(project_.tslTallyPort),
          [this](const std::string& val) {
            try {
              int p = std::stoi(val);
              project_.tslTallyPort = std::clamp(p, 1, 65535);
            } catch (...) {}
            if (project_.tslTallyEnabled) {
              startTslTally(); // reopen socket on new port
            }
            markProjectDirty();
          });
      } else if (sb.action == kSettingsActionIntegrationTslAddrPrompt) {
        settingsOpen_ = false;
        openInlineTextEditor("tsl_address", "TSL Tally", "Target IP (or 255.255.255.255 to broadcast)",
          project_.tslTallyAddress,
          [this](const std::string& val) {
            project_.tslTallyAddress = val.empty() ? "255.255.255.255" : val;
            markProjectDirty();
          });
      } else if (sb.action == kSettingsActionOutputMatteCycle) {
        // The house shapes an operator actually asks for, and OFF first so a
        // cycle always passes back through "no mask" within one pass.
        static const std::array<const char*, 7> kMattes {{
          "off", "16:9", "4:3", "2.39:1", "1.85:1", "1:1", "9:16"
        }};
        // Then every mask in the show's library: a matte of any shape.
        std::vector<std::string> mattes(kMattes.begin(), kMattes.end());
        for (const auto& mask : project_.masks) mattes.push_back("mask:" + mask.id);
        OutputTarget& mo = focusedOutputMutable();
        std::size_t at = 0;
        for (std::size_t i = 0; i < mattes.size(); ++i) {
          if (toUpper(mo.matteAspect) == toUpper(mattes[i])) { at = i; break; }
        }
        mo.matteAspect = mattes[(at + 1) % mattes.size()];
        markProjectDirty();
        const auto* maskMatte = mo.matteAspect.rfind("mask:", 0) == 0 ? findMask(mo.matteAspect.substr(5)) : nullptr;
        triggerToast(toUpper(mo.matteAspect) == "OFF"
                       ? std::string("matte off")
                       : maskMatte ? "matte: mask " + maskMatte->name
                                   : ("matte " + mo.matteAspect));
      } else if (sb.action == kSettingsActionOutputMaskPick) {
        // The mask library's own picker, aimed at this output: a mask, none,
        // or a new one from a shape. The MASK editor follows, so the monitor's
        // MASK button then edits this one.
        if (maskEditor_.drawing) finishMaskPenPath();
        maskEditor_.target = MaskTarget::Output;
        maskEditor_.path = maskEditor_.point = -1;
        maskPickRect_ = sb.rect;
        openMaskPicker();
      } else if (sb.action == kSettingsActionOutputMatteOpacity) {
        OutputTarget& mo = focusedOutputMutable();
        // 100 -> 75 -> 50 -> 25 -> 100. A partial matte dims rather than masks,
        // which is what a rehearsal frame wants.
        int pct = static_cast<int>(std::lround(mo.matteOpacity * 100.0));
        pct = (pct <= 25) ? 100 : (pct - 25);
        mo.matteOpacity = std::clamp(pct / 100.0, 0.0, 1.0);
        markProjectDirty();
        triggerToast("matte bars " + std::to_string(pct) + "%");
      } else if (sb.action == kSettingsActionOutputHouseOverlayToggle) {
        OutputTarget& mo = focusedOutputMutable();
        mo.overlayEnabled = !mo.overlayEnabled;
        markProjectDirty();
        if (mo.overlayEnabled && mo.overlayImagePath.empty()) {
          triggerToast("overlay on -- choose an image", ToastKind::Warning,
                       kToastReadableMs);
        } else {
          triggerToast(mo.overlayEnabled ? "overlay on" : "overlay off");
        }
      } else if (sb.action == kSettingsActionOutputHouseOverlayOpacity) {
        OutputTarget& mo = focusedOutputMutable();
        int pct = static_cast<int>(std::lround(mo.overlayOpacity * 100.0));
        pct = (pct <= 25) ? 100 : (pct - 25);
        mo.overlayOpacity = std::clamp(pct / 100.0, 0.0, 1.0);
        markProjectDirty();
        triggerToast("overlay " + std::to_string(pct) + "%");
      } else if (sb.action == kSettingsActionOutputHouseOverlayPick) {
        // Static lifetime: SDL keeps the filter list until the callback fires,
        // so it must outlive this call -- never a temporary.
        static const std::vector<SDL_DialogFileFilter> kOverlayFilters {
          {"Images", "png;jpg;jpeg;tga;bmp;webp;gif"},
          {"All files", "*"},
        };
        // Captured by INDEX, not by reference: the callback runs later, on the
        // main thread, and the operator may have focused a different output by
        // then. The picture belongs to the output that was asked.
        const int pickedOutput = std::clamp(project_.focusedOutputIndex, 0,
                                            std::max(0, static_cast<int>(project_.outputs.size()) - 1));
        showOpenFileDialog(kOverlayFilters, false,
          [this, pickedOutput](std::vector<std::string> files) {
            if (files.empty()) return;
            if (pickedOutput < 0 ||
                pickedOutput >= static_cast<int>(project_.outputs.size())) {
              return;
            }
            OutputTarget& target = project_.outputs[pickedOutput];
            target.overlayImagePath = files[0];
            target.overlayEnabled = true;
            markProjectDirty();
            triggerToast("overlay: " + fs::path(files[0]).filename().string());
          });
      } else if (sb.action == kSettingsActionNmcModeCycle) {
        // Explicit either way once touched, so the show carries the direction
        // rather than inheriting whatever the launch environment happened to
        // say -- which is the whole point of it being a setting.
        project_.nmcMode = (resolvedNmcSyncMode() == "output") ? "input" : "output";
        markProjectDirty();
        startNmcSyncBridge();
        triggerToast(project_.nmcMode == "output" ? "nmc: sending out" : "nmc: listening in");
      } else if (sb.action == kSettingsActionNmcPortPrompt) {
        settingsOpen_ = false;
        openInlineTextEditor("nmc_port", "NMC Port", "UDP port for transport sync",
          std::to_string(resolvedNmcSyncPort()),
          [this](const std::string& val) {
            project_.nmcPort = std::clamp(std::atoi(val.c_str()), 0, 65535);
            markProjectDirty();
            startNmcSyncBridge();
          });
      } else if (sb.action == kSettingsActionNmcTargetPrompt) {
        settingsOpen_ = false;
        openInlineTextEditor("nmc_target", "NMC Target",
          "Where to send transport (blank = broadcast)",
          resolvedNmcSyncTargetHost(),
          [this](const std::string& val) {
            project_.nmcTargetHost = val;
            markProjectDirty();
            startNmcSyncBridge();
          });
      } else if (sb.action == kSettingsActionNmcSourcePrompt) {
        settingsOpen_ = false;
        openInlineTextEditor("nmc_source", "NMC Source",
          "Only accept transport from this sender (blank = anyone)",
          resolvedNmcSyncSourceFilter(),
          [this](const std::string& val) {
            project_.nmcSourceFilter = val;
            markProjectDirty();
            startNmcSyncBridge();
          });
      } else if (sb.action == kSettingsActionHyperDeckToggle) {
        project_.hyperDeckEnabled = !project_.hyperDeckEnabled;
        markProjectDirty();
        stopHyperDeckServer();
        startHyperDeckServer();
        triggerToast(project_.hyperDeckEnabled
                       ? ("hyperdeck emulation on at " + hyperDeckReachableAddress())
                       : "hyperdeck emulation off");
      } else if (sb.action == kSettingsActionAtemTallyTriggerToggle) {
        project_.atemTallyTriggerEnabled = !project_.atemTallyTriggerEnabled;
        markProjectDirty();
        // Restarted rather than flagged: the client is a live session with a
        // switcher, and turning it off should hang up, not stop listening.
        startAtemSwitcherClient();
        triggerToast(project_.atemTallyTriggerEnabled
                       ? (project_.atemSwitcherHost.empty()
                            ? "atem tally on -- set the switcher IP"
                            : (project_.atemTallyInput <= 0
                                 ? "atem tally on -- set which input Deckboy is"
                                 : "atem tally on -- watching input "
                                     + std::to_string(project_.atemTallyInput)))
                       : "atem tally off");
      } else if (sb.action == kSettingsActionAtemSwitcherHostPrompt) {
        settingsOpen_ = false;
        openInlineTextEditor("atem_switcher_host", "ATEM Switcher", "Switcher IP address",
          project_.atemSwitcherHost,
          [this](const std::string& val) {
            project_.atemSwitcherHost = val;
            markProjectDirty();
            startAtemSwitcherClient();
          });
      } else if (sb.action == kSettingsActionAtemTallyInputPrompt) {
        // THE SWITCHER'S OWN NAMES, when it has told us them. Typing an input
        // number means knowing that Deckboy is "3", which is the sort of thing
        // that is true right up until somebody repatches. A connected switcher
        // names its sources, so the picker can say what its panel says.
        const auto inputs = atemSwitcher_.inputList();
        if (inputs.empty()) {
          settingsOpen_ = false;
          openInlineTextEditor("atem_tally_input", "ATEM Input",
            "Which switcher input Deckboy is (0 = not set)",
            std::to_string(project_.atemTallyInput),
            [this](const std::string& val) {
              project_.atemTallyInput = std::max(0, std::atoi(val.c_str()));
              // The client thread reads the mirror, never project_.
              atemSwitcher_.setOurInput(project_.atemTallyInput);
              markProjectDirty();
            });
        } else {
          std::vector<std::pair<std::string, std::string>> choices;
          choices.emplace_back("0", "(not set)");
          for (const auto& [id, label] : inputs) {
            choices.emplace_back(std::to_string(id),
                                 std::to_string(id) + "  " + label);
          }
          openDropdown("settings.atem_input", sb.rect, choices,
                       std::to_string(project_.atemTallyInput),
                       [this](const std::string& picked) {
                         project_.atemTallyInput = std::max(0, std::atoi(picked.c_str()));
                         // The client thread reads the mirror, never project_.
                         atemSwitcher_.setOurInput(project_.atemTallyInput);
                         markProjectDirty();
                       });
        }
      } else if (sb.action == kSettingsActionIntegrationAllToggle) {
        bool allAdaptersEnabled = project_.atemTriggerEnabled && project_.ndiTriggerEnabled &&
                                  project_.nmcSyncEnabled && project_.mtcIngestEnabled &&
                                  project_.ltcIngestEnabled && project_.dmxArtNetEnabled;
        setAllIntegrationAdaptersEnabled(!allAdaptersEnabled);
      } else if (sb.action == kSettingsActionIntegrationTimecodeChaseToggle) {
        setTimecodeChaseEnabled(!focusedDeck().timecodeChaseEnabled);
      } else if (sb.action == kSettingsActionIntegrationTimecodeRunToggle) {
        setTimecodeRunEnabled(!focusedDeck().timecodeRunEnabled);
      } else if (sb.action == 230) {
        setOutputSizingModeDisplayNative();
      } else if (sb.action == 236) {
        toggleOutputFullscreen();
      } else if (sb.action == 237) {
        std::string initial = std::to_string(project_.outputRenderWidth) + "x" + std::to_string(project_.outputRenderHeight);
        openInlineTextEditor("settings.output_raster", "Custom Output Raster",
                             "WIDTHxHEIGHT (e.g. 2560x1080)", initial,
                             [this](const std::string& rawValue) {
                               std::string token = toUpper(trim(rawValue));
                               auto xPos = token.find('X');
                               if (xPos == std::string::npos || xPos == 0 || xPos + 1 >= token.size()) {
                                 triggerToast("raster: invalid");
                                 return;
                               }
                               try {
                                 int w = std::stoi(token.substr(0, xPos));
                                 int h = std::stoi(token.substr(xPos + 1));
                                 if (w > 0 && h > 0) {
                                   setOutputSizingModeFixed(w, h);
                                 } else {
                                   triggerToast("raster: invalid");
                                 }
                               } catch (...) {
                                 triggerToast("raster: invalid");
                               }
                             });
      } else if (sb.action == 238) {
        setOutputRefreshRate(0.0);
      } else if (sb.action == 239) {
        cycleOutputRefreshRate(-1);
      } else if (sb.action == 240) {
        cycleOutputRefreshRate(1);
      } else if (sb.action == 241) {
        openInlineTextEditor("settings.output_refresh", "Output Refresh",
                             "Hz or AUTO (e.g. 60 or 59.94)", outputRefreshRateLabel(),
                             [this](const std::string& rawValue) {
                               std::string token = toUpper(trim(rawValue));
                               // Prefix match: the field opens holding "auto (59.94 Hz)".
                               if (token.rfind("AUTO", 0) == 0) {
                                 setOutputRefreshRate(0.0);
                                 return;
                               }
                               try {
                                 setOutputRefreshRate(deckboy::core::utils::finiteStod(rawValue));
                               } catch (...) {
                                 triggerToast("refresh: invalid");
                               }
                             });
      } else if (sb.action == 242) {
        setOutputBitDepthMode(0);
      } else if (sb.action == 243) {
        setOutputBitDepthMode(8);
      } else if (sb.action == 244) {
        setOutputBitDepthMode(10);
      } else if (sb.action == 245) {
        setOutputCanvasMode(false);
      } else if (sb.action == 246) {
        setOutputCanvasMode(true, project_.outputCanvasWidth, project_.outputCanvasHeight);
      } else {
        handleSettingsClickPart2(sb);
      }
      return;
    }
    // Click outside modal = close
    SDL_Rect modal = settingsModalRect();
    if (!pointInRect(mx, my, modal)) settingsOpen_ = false;
  }

  // Second half of the settings-click handler, split off to keep the
  // if-else-if chain short enough for MSVC's block-nesting limit.
  void handleSettingsClickPart2(const SettingsButton& sb) {
    if (sb.action == 247) {
      std::string initial = std::to_string(project_.outputCanvasWidth) + "x" + std::to_string(project_.outputCanvasHeight);
      openInlineTextEditor("settings.output_canvas", "Output Canvas",
                           "WIDTHxHEIGHT (e.g. 5760x2160)", initial,
                           [this](const std::string& rawValue) {
                             std::string token = toUpper(trim(rawValue));
                             auto xPos = token.find('X');
                             if (xPos == std::string::npos || xPos == 0 || xPos + 1 >= token.size()) {
                               triggerToast("canvas: invalid");
                               return;
                             }
                             try {
                               int w = std::stoi(token.substr(0, xPos));
                               int h = std::stoi(token.substr(xPos + 1));
                               if (w > 0 && h > 0) {
                                 setOutputCanvasMode(true, w, h);
                               } else {
                                 triggerToast("canvas: invalid");
                               }
                             } catch (...) {
                               triggerToast("canvas: invalid");
                             }
                           });
    } else if (sb.action == 248) {
      const Deck& deck = focusedDeck();
      std::string initial = std::to_string(deck.canvasViewX) + "," + std::to_string(deck.canvasViewY);
      openInlineTextEditor("settings.canvas_view", "Canvas View",
                           "X,Y offset in pixels", initial,
                           [this](const std::string& rawValue) {
                             std::string token = trim(rawValue);
                             size_t split = token.find(',');
                             if (split == std::string::npos) {
                               split = token.find(' ');
                             }
                             if (split == std::string::npos || split == 0 || split + 1 >= token.size()) {
                               triggerToast("view: invalid");
                               return;
                             }
                             try {
                               int x = std::stoi(token.substr(0, split));
                               int y = std::stoi(token.substr(split + 1));
                               setFocusedDeckCanvasView(x, y);
                             } catch (...) {
                               triggerToast("view: invalid");
                             }
                           });
    } else if (sb.action == 251) {
        std::vector<std::pair<std::string, std::string>> choices;
        for (int o = 0; o < static_cast<int>(project_.outputs.size()); ++o) {
          choices.emplace_back(std::to_string(o), outputLabel(o));
        }
        openDropdown("settings.focused_output", sb.rect, choices,
                     std::to_string(project_.focusedOutputIndex),
                     [this](const std::string& value) {
                       if (setFocusedOutputIndex(std::atoi(value.c_str()))) {
                         playUiSound(UiSoundEffect::Navigate);
                       }
                     });
      } else if (sb.action == kSettingsActionOutputRemove) {
        removeOutput(project_.focusedOutputIndex);
      } else if (sb.action == kSettingsActionOutputAlphaPrompt) {
        int initialPct = static_cast<int>(std::lround(std::clamp(focusedOutput().outputAlpha, 0.0f, 1.0f) * 100.0f));
        openInlineTextEditor("settings.output_alpha", "Output Alpha",
                             "Percent 0-100", std::to_string(initialPct),
                             [this](const std::string& value) {
                               try {
                                 setFocusedOutputAlpha(static_cast<float>(deckboy::core::utils::finiteStod(trim(value)) / 100.0));
                               } catch (...) {
                                 triggerToast("alpha: invalid");
                               }
                             });
      } else if (sb.action == kSettingsActionOutputDelayPrompt) {
        openInlineTextEditor("settings.output_delay", "Output Delay",
                             "Milliseconds 0-5000", std::to_string(focusedOutput().outputDelayMs),
                             [this](const std::string& value) {
                               try {
                                 setFocusedOutputDelayMs(std::stoi(trim(value)));
                               } catch (...) {
                                 triggerToast("delay: invalid");
                               }
                             });
      } else if (sb.action == kSettingsActionOutputLayoutSpan) {
        setFocusedOutputLayoutMode("span");
      } else if (sb.action == kSettingsActionOutputOrientationCycle) {
        cycleFocusedOutputOrientation(1);
      } else if (sb.action == kSettingsActionOutputFlipCycle) {
        cycleFocusedOutputFlips();
      } else if (sb.action == kSettingsActionOutputTestCardToggle) {
        toggleFocusedOutputTestCardEnabled();
      } else if (sb.action == kSettingsActionOutputTestCardAllToggle) {
        setAllOutputsTestCardEnabled(allTestCardToggleTurnsOn());
      } else if (sb.action == kSettingsActionOutputTestCardExport) {
        if (!testCardExport_) {
          showFolderDialog([this](std::vector<std::string> chosen) {
            if (chosen.empty()) return;
            const std::string why = exportTestCard(30.0, 60, 0, 0, dbfs::u8path(chosen.front()));
            if (!why.empty()) triggerToast("test card export: " + why, ToastKind::Warning, kToastReadableMs);
          });
        }
      } else if (sb.action == kSettingsActionOutputBlendCurve) {
        handleRemoteCommand(std::string("VIDEO BLEND CURVE ") +
                            (focusedOutput().edgeBlendProjectorCurve ? "LINEAR" : "PROJECTOR"));
      } else if (sb.action == kSettingsActionOutputBlendGammaDec || sb.action == kSettingsActionOutputBlendGammaInc) {
        const float step = sb.action == kSettingsActionOutputBlendGammaInc ? 0.1f : -0.1f;
        char cmd[48];
        std::snprintf(cmd, sizeof(cmd), "VIDEO BLEND GAMMA %.1f",
                      std::clamp(focusedOutput().edgeBlendGamma + step, 1.0f, 3.0f));
        handleRemoteCommand(cmd);
      } else if (sb.action == kSettingsActionOutputBlendLiftDec || sb.action == kSettingsActionOutputBlendLiftInc) {
        const int now = static_cast<int>(std::lround(focusedOutput().edgeBlendBlackLift * 100.0f));
        const int next = std::clamp(now + (sb.action == kSettingsActionOutputBlendLiftInc ? 1 : -1), 0, 20);
        handleRemoteCommand("VIDEO BLEND LIFT " + std::to_string(next));
      } else if (sb.action == kSettingsActionOutputBlendPairDec || sb.action == kSettingsActionOutputBlendPairInc) {
        // 8 px a step; the first press on an unpaired output starts at 12%.
        const int at = project_.focusedOutputIndex;
        if (at + 1 >= static_cast<int>(project_.outputs.size())) {
          triggerToast("pair: add a second output first -- this one is the left projector, the next the right",
                       ToastKind::Warning, kToastReadableMs);
        } else {
          const int rasterW = std::max(16, outputRenderSizeForOutput(at).first);
          const int now = static_cast<int>(std::lround(focusedOutput().edgeBlendRight * rasterW));
          const int next = now <= 0 ? std::max(8, rasterW * 12 / 100)
                                    : std::max(8, now + (sb.action == kSettingsActionOutputBlendPairInc ? 8 : -8));
          handleRemoteCommand("VIDEO BLEND PAIR " + std::to_string(at + 2) + " " + std::to_string(next));
        }
      } else if (sb.action >= kSettingsActionOutputEdgeBlendLInc && sb.action <= kSettingsActionOutputEdgeBlendBDec) {
        // And the same for the handler: these eight buttons were adjusting
        // a number nothing renders, so the blend never moved.
        OutputTarget& bd = focusedOutputMutable();
        float step = 0.02f;
        switch (sb.action) {
          case kSettingsActionOutputEdgeBlendLInc: bd.edgeBlendLeft  = std::clamp(bd.edgeBlendLeft  + step, 0.0f, 0.49f); break;
          case kSettingsActionOutputEdgeBlendLDec: bd.edgeBlendLeft  = std::clamp(bd.edgeBlendLeft  - step, 0.0f, 0.49f); break;
          case kSettingsActionOutputEdgeBlendRInc: bd.edgeBlendRight = std::clamp(bd.edgeBlendRight + step, 0.0f, 0.49f); break;
          case kSettingsActionOutputEdgeBlendRDec: bd.edgeBlendRight = std::clamp(bd.edgeBlendRight - step, 0.0f, 0.49f); break;
          case kSettingsActionOutputEdgeBlendTInc: bd.edgeBlendTop   = std::clamp(bd.edgeBlendTop   + step, 0.0f, 0.49f); break;
          case kSettingsActionOutputEdgeBlendTDec: bd.edgeBlendTop   = std::clamp(bd.edgeBlendTop   - step, 0.0f, 0.49f); break;
          case kSettingsActionOutputEdgeBlendBInc: bd.edgeBlendBottom= std::clamp(bd.edgeBlendBottom+ step, 0.0f, 0.49f); break;
          case kSettingsActionOutputEdgeBlendBDec: bd.edgeBlendBottom= std::clamp(bd.edgeBlendBottom- step, 0.0f, 0.49f); break;
          default: break;
        }
        // normalizeProject clamps the output's own fields; the per-deck
        // normalise this used to call cannot take an OutputTarget and has
        // nothing to say about one. The clamps above are the whole of what
        // it did for these four values anyway.
        normalizeProject(project_);
        markProjectDirty();
      } else if (sb.action == kSettingsActionOutputAoiSizeDropdown) {
        AoiRectPx cur = focusedOutputAoiRectPx();
        bool isFull = cur.w >= cur.rasterW && cur.h >= cur.rasterH;
        openDropdown(
          "settings.aoi_size",
          sb.rect,
          aoiSizeChoices(),
          isFull ? std::string("full")
                 : std::to_string(cur.w) + "x" + std::to_string(cur.h),
          [this](const std::string& token) {
            applyFocusedOutputAoiSizeToken(token);
          });
      } else if (sb.action == kSettingsActionOutputAoiCentre) {
        centreFocusedOutputAoi();
      } else if (sb.action == kSettingsActionOutputAoiPixelMode) {
        OutputTarget& ot = focusedOutputMutable();
        ot.aoiPixelForPixel = !ot.aoiPixelForPixel;
        markProjectDirty();
        triggerToast(ot.aoiPixelForPixel ? "area of interest: pixel for pixel, top-left"
                                         : "area of interest: scaled to fill");
      } else if (sb.action >= kSettingsActionOutputAoiXInc && sb.action <= kSettingsActionOutputAoiReset) {
        AoiRectPx aoi = focusedOutputAoiRectPx();
        // Nudge step: 16px snaps to common raster grids; Shift is not
        // routed here, so keep one predictable increment.
        constexpr int kAoiStepPx = 16;
        switch (sb.action) {
          case kSettingsActionOutputAoiXInc: applyFocusedOutputAoiRectPx(aoi.x + kAoiStepPx, aoi.y, aoi.w, aoi.h); break;
          case kSettingsActionOutputAoiXDec: applyFocusedOutputAoiRectPx(aoi.x - kAoiStepPx, aoi.y, aoi.w, aoi.h); break;
          case kSettingsActionOutputAoiYInc: applyFocusedOutputAoiRectPx(aoi.x, aoi.y + kAoiStepPx, aoi.w, aoi.h); break;
          case kSettingsActionOutputAoiYDec: applyFocusedOutputAoiRectPx(aoi.x, aoi.y - kAoiStepPx, aoi.w, aoi.h); break;
          case kSettingsActionOutputAoiReset: {
            OutputTarget& ot = focusedOutputMutable();
            ot.aoiLeft = ot.aoiRight = ot.aoiTop = ot.aoiBottom = 0.0f;
            markProjectDirty();
            triggerToast("aoi: full raster");
            break;
          }
          default: break;
        }
      } else if (sb.action == kSettingsActionOutputAoiXEdit) {
        AoiRectPx aoi = focusedOutputAoiRectPx();
        openAoiValueEditor("settings.aoi_x", "AOI X Position", aoi.x,
                           [this, aoi](int px) { applyFocusedOutputAoiRectPx(px, aoi.y, aoi.w, aoi.h); });
      } else if (sb.action == kSettingsActionOutputAoiYEdit) {
        AoiRectPx aoi = focusedOutputAoiRectPx();
        openAoiValueEditor("settings.aoi_y", "AOI Y Position", aoi.y,
                           [this, aoi](int px) { applyFocusedOutputAoiRectPx(aoi.x, px, aoi.w, aoi.h); });
      } else if (sb.action == kSettingsActionCanvasToggle) {
        project_.outputCanvasEnabled = !project_.outputCanvasEnabled;
        markProjectDirty();
        triggerToast(project_.outputCanvasEnabled ? "canvas on" : "canvas off");
      } else if (sb.action == kSettingsActionCanvasWidthPrompt) {
        settingsOpen_ = false;
        openInlineCanvasWidthEditor();
      } else if (sb.action == kSettingsActionCanvasHeightPrompt) {
        settingsOpen_ = false;
        openInlineCanvasHeightEditor();
      } else if (sb.action == kSettingsActionOutputRename) {
        openRenameOutput(project_.focusedOutputIndex);
        return;
      } else if (sb.action == kSettingsActionLayoutDropdown) {
        openDropdown("settings.layout", sb.rect, deskLayoutChoices(),
          project_.deskLayout.empty() ? std::string("classic") : project_.deskLayout,
          [this](const std::string& value) {
            project_.deskLayout = value;
            operatorEditMode_ = false;
            markProjectDirty();
            for (const auto& c : deskLayoutChoices()) {
              if (c.first == value) triggerToast(deckboy::core::i18n::format("layout: {1}", {c.second}));
            }
          });
        return;
      } else if (sb.action == kSettingsActionThemeDropdown) {
        // Scan for available themes
        std::vector<std::pair<std::string, std::string>> choices;
        fs::path themesDir = Paths::dataDir() / "themes";
        if (deckboy::folderExists(themesDir)) {
          std::error_code ec;
          for (auto& entry : fs::directory_iterator(themesDir, ec)) {
            if (deckboy::folderExists(entry.path()) && deckboy::pathExists(entry.path() / "theme.txt")) {
              std::string name = entry.path().filename().string();
              // The RENDERED skins (style_kit) are their own group, first.
              std::string label = name;
              if (name.rfind("rendered-", 0) == 0) label = "3D  " + name.substr(9);
              choices.push_back({name, label});
            }
          }
        }
        std::sort(choices.begin(), choices.end(), [](const auto& a, const auto& b) {
          const bool a3 = a.first.rfind("rendered-", 0) == 0, b3 = b.first.rfind("rendered-", 0) == 0;
          return a3 != b3 ? a3 : a.first < b.first;
        });
        std::string current = currentThemeName_.empty() ? "gameboy" : currentThemeName_;
        openDropdown("settings.theme", sb.rect, choices, current,
          [this](const std::string& value) {
            loadTheme(value);
            project_.theme = value;
            markProjectDirty();
            triggerToast("theme: " + value);
          });
        return;
      } else if (sb.action == kSettingsActionLanguageDropdown) {
        std::vector<std::pair<std::string, std::string>> choices;
        for (const auto& lang : deckboy::core::i18n::availableLanguages(Paths::dataDir())) {
          // ENGLISH FIRST, then the endonym. The endonym is the courteous
          // label and it is also the one that may be unreadable here -- the
          // face does not change until the language does -- so the half that
          // always draws goes first and the row stays scannable either way.
          const bool sameName = lang.english.empty() || lang.english == lang.name;
          std::string label = sameName ? lang.name
                                       : (lang.english + "  -  " + lang.name);
          // SAY WHICH ONES NOBODY HAS CHECKED. A catalogue reads as finished
          // work whether or not a speaker ever saw it, and the operator has no
          // way to tell. For a living language that matters: choosing it should
          // be an informed choice, not a surprise.
          if (lang.unverified) label += "  (unreviewed)";
          choices.push_back({lang.code, label});
        }
        openDropdown("settings.language", sb.rect, choices,
                     deckboy::core::i18n::activeCode(),
          [this](const std::string& value) {
            std::string error;
            if (!applyInterfaceLanguage(value, error)) {
              triggerToast("language: " + error, ToastKind::Warning,
                           kToastReadableMs);
            }
          });
        return;
      } else if (sb.action == kSettingsActionLanguagePanic) {
        std::string error;
        deckboy::core::i18n::setLanguage("en", Paths::dataDir(), error);
        project_.language.clear();
        applyUiScale();
        markProjectDirty();
        // In English on purpose: the operator who pressed this could not read
        // the last message they were shown.
        triggerToast("Language reset to English");
      } else if (sb.action == kSettingsActionOutputTransitionStyle) {
        // PLAYLIST'S first, then the playlist's own list of styles.
        const int fo = project_.focusedOutputIndex;
        if (fo < 0 || fo >= static_cast<int>(project_.outputs.size())) return;
        auto choices = transitionStyleChoices();
        choices.insert(choices.begin(), {std::string("playlist"), std::string("PLAYLIST'S")});
        const OutputTarget& ot = project_.outputs[static_cast<std::size_t>(fo)];
        const std::string current = outputFollowsPlaylist(ot)
          ? std::string("playlist") : transitionStyleToken(parseTransitionStyleToken(ot.transitionMode));
        openDropdown("settings.output_transition", sb.rect, choices, current,
          [this, fo](const std::string& token) {
            if (fo < 0 || fo >= static_cast<int>(project_.outputs.size())) return;
            if (token == "playlist") { setOutputTransition(fo, "playlist", -1.0); return; }
            // A timed style chosen from PLAYLIST'S starts at the playlist's
            // length (or 1 s), not at 0 s, which would look like a cut.
            const OutputTarget& o = project_.outputs[static_cast<std::size_t>(fo)];
            double secs = -1.0;
            if (outputFollowsPlaylist(o) || o.transitionSeconds <= 0.0) {
              const double deckSecs = focusedDeck().transitionSeconds;
              secs = deckSecs > 0.0 ? deckSecs : 1.0;
            }
            setOutputTransition(fo, token, secs);
          });
        return;
      } else if (sb.action == kSettingsActionOutputTransitionSecondsDec ||
                 sb.action == kSettingsActionOutputTransitionSecondsInc) {
        const int fo = project_.focusedOutputIndex;
        if (fo < 0 || fo >= static_cast<int>(project_.outputs.size())) return;
        const OutputTarget& o = project_.outputs[static_cast<std::size_t>(fo)];
        const double step = sb.action == kSettingsActionOutputTransitionSecondsInc ? 0.1 : -0.1;
        setOutputTransition(fo, o.transitionMode, std::clamp(o.transitionSeconds + step, 0.0, 10.0));
      } else if (sb.action == kSettingsActionTransitionSecondsDec) {
        setTransitionSeconds(std::max(0.0, focusedDeck().transitionSeconds - 0.1));
      } else if (sb.action == kSettingsActionTransitionSecondsInc) {
        setTransitionSeconds(focusedDeck().transitionSeconds + 0.1);
      } else if (sb.action == kSettingsActionTransitionStyleCycle) {
        // A LIST, not a cycle. Three styles could be cycled through; thirteen
        // cannot -- an operator looking for "wipe left" would be pressing a
        // button ten times and watching the output change under them. Same
        // dropdown the cue inspector uses, so both places behave alike.
        const Deck& td = focusedDeck();
        openDropdown("settings.transition_style", sb.rect,
                     transitionStyleChoices(),
                     transitionStyleToken(parseTransitionStyleToken(td.transitionStyle)),
          [this](const std::string& token) {
            setTransitionStyle(parseTransitionStyleToken(token));
          });
        return;
      } else if (sb.action == 260) {
        openDropdown(
          "settings.output_mirror",
          sb.rect,
          outputMirrorSourceDropdownChoices(),
          std::to_string(focusedOutput().mirrorSourceOutputIndex),
          [this](const std::string& value) {
            try {
              setFocusedOutputMirrorSource(std::stoi(trim(value)));
            } catch (...) {
              triggerToast("mirror: invalid");
            }
          });
        return;
      } else if (sb.action == 271) {
        // setFocusedOutputNdiEnabled gates on ndiRuntimeAvailable() and shows
        // the dependency prompt itself, so we can route through unconditionally.
        setFocusedOutputNdiEnabled(!focusedOutput().ndiEnabled);
      } else if (sb.action == 272) {
        const OutputTarget& output = focusedOutput();
        std::string initial = trim(output.ndiSourceName).empty()
          ? defaultOutputNdiSourceName(output, project_.focusedOutputIndex)
          : output.ndiSourceName;
        openInlineTextEditor("settings.ndi_name", "NDI Name",
                             "Sender source name", initial,
                             [this](const std::string& value) {
                               setFocusedOutputNdiName(value);
                             });
      } else if (sb.action == 273) {
        setFocusedOutputNdiKeyEnabled(!focusedOutput().ndiKeyEnabled);
      } else if (sb.action == 274) {
        const OutputTarget& output = focusedOutput();
        std::string initial = trim(output.ndiKeySourceName).empty()
          ? defaultOutputNdiKeySourceName(output, project_.focusedOutputIndex)
          : output.ndiKeySourceName;
        openInlineTextEditor("settings.ndi_key_name", "NDI Key Name",
                             "Key sender source name", initial,
                             [this](const std::string& value) {
                               setFocusedOutputNdiKeyName(value);
                             });
      } else {
        handleSettingsClickPart3(sb);
      }
  }

  // Third part of the settings-click handler, split off to keep the
  // if-else-if chain short enough for MSVC's block-nesting limit.
  void handleSettingsClickPart3(const SettingsButton& sb) {
    if (handleMotionSettingsAction(sb.action, sb.rect)) return;
    if (handleKeysSettingsAction(sb.action, sb.rect)) return;   // Control > KEYBOARD SHORTCUTS
    if (sb.action == kSettingsActionControllerRumble) {   // Control > CONTROLLERS
      project_.controllerRumble = !project_.controllerRumble;
      markProjectDirty();
      return;
    }
    if (sb.action >= kSettingsActionControllerMapBase &&
        sb.action < kSettingsActionControllerMapBase + kControllerMapSlots) {
      // The controller in that place of the list, by name.
      int index = sb.action - kSettingsActionControllerMapBase;
      std::string name;
      for (const auto& [id, slot] : controllers_) {
        (void) id;
        if (index-- == 0) {
          name = slot.name;
          break;
        }
      }
      if (name.empty()) return;
      const std::vector<std::pair<std::string, std::string>> choices = {
        {"ready", "ready-made"}, {"off", "off"}, {"own", "my own (copied into the map)"}};
      openDropdown("settings.controller_map", sb.rect, choices, controllerMapMode(name),
                   [this, name](const std::string& value) {
                     if (value == controllerMapMode(name)) return;
                     if (value == "own") makeControllerMapOwn(name);
                     else setControllerMapMode(name, value);
                   });
      return;
    }
    if (sb.action == kSettingsActionRowPicturesToggle) {   // System > APPEARANCE (app_thumbnails.ipp)
      project_.rowPicturesEnabled = !project_.rowPicturesEnabled;
      cueRowDisplayCache_.clear();
      markProjectDirty();
      triggerToast(project_.rowPicturesEnabled ? "row pictures on" : "row pictures off");
      return;
    }
    if (sb.action == kSettingsActionCrewPages) {        // Network > PHONE & TABLET
      setCrewPagesEnabled(!project_.crewPagesEnabled);
      return;
    }
    if (sb.action == kSettingsActionDeskNamePrompt) {   // Network > THIS DESK
      settingsOpen_ = false;
      openInlineTextEditor("settings.desk_name", "Desk name",
                           "the name other machines see; empty = Deckboy",
                           project_.deskName,
                           [this](const std::string& value) { setDeskName(value); });
      return;
    }
    if (sb.action == kSettingsActionOpenScreens) {
      setScreensVisible(true);
      return;
    }
    if (sb.action == kSettingsActionLessons) {
      openLessonsList();
      return;
    }
    if (sb.action == kSettingsActionBugSwat) {
      // From inside the game the card is how a round gets set up, so this
      // just goes back to the handheld; from anywhere else it starts it.
      if (bugSwat_.active) {
        settingsOpen_ = false;
      } else {
        beginBugSwat();
      }
      return;
    }
    // Out of the modal and onto the monitor, where the warp's handles are --
    // the same hand-off ARRANGE makes for the presenter screen.
    if (sb.action == kSettingsActionOutputWarpEdit) {
      if (!focusedOutput().warpEnabled) {
        setFocusedDeckWarpEnabled(true);
      }
      warpEditLayer_ = false;
      warpEditMode_ = true;
      presenterLayoutEditMode_ = false;
      settingsOpen_ = false;
      uiWatchdogPopupEvent("settings_modal", false);
      triggerToast("drag the corners on the programme monitor");
      playUiSound(UiSoundEffect::Toggle);
      return;
    }
    // ── OUTPUTS: WHICH DECK, AND HOW MANY ─────────────────────────────────
    if (sb.action == kSettingsActionOutputHostDeckCycle) {
      // ── A LIST, NOT A LAP OF THE LIST ────────────────────────────────
      //
      // This row is DRAWN as a dropdown -- drawUIDropdownValue, chevron and
      // all -- and stepped one deck per press. With sixteen playlists
      // allowed, choosing the one before the current one is fifteen clicks,
      // and the control had been telling the operator it was a menu the
      // whole time. James, counting: "clicking 7 times to select the right
      // deck sucks."
      //
      // So it opens the menu it draws. The cycle is kept for nothing: a
      // dropdown is strictly better at one deck per press too.
      if (project_.outputs.empty() || project_.decks.size() < 2) {
        return;
      }
      const int count = static_cast<int>(project_.decks.size());
      std::vector<std::pair<std::string, std::string>> choices;
      choices.reserve(static_cast<std::size_t>(count));
      for (int d = 0; d < count; ++d) {
        choices.emplace_back(std::to_string(d), deckLabel(d));
      }
      const int hostNow = std::clamp(focusedOutputMutable().hostDeckIndex,
                                     0, count - 1);
      openDropdown("settings.output_host_deck", sb.rect, choices,
                   std::to_string(hostNow),
                   [this](const std::string& id) {
                     if (project_.outputs.empty() || project_.decks.empty()) {
                       return;
                     }
                     const int count2 = static_cast<int>(project_.decks.size());
                     const int picked = std::clamp(std::atoi(id.c_str()), 0, count2 - 1);
                     focusedOutputMutable().hostDeckIndex = picked;
                     markProjectDirty();
                     triggerToast(outputLabel(project_.focusedOutputIndex) +
                                  " -> " + deckLabel(picked));
                     playUiSound(UiSoundEffect::Toggle);
                   });
      return;
    }
    if (sb.action == kSettingsActionDeckAdd) {
      // The same one call DECKADD and the routing chip make, so a playlist
      // created here is identical to one created anywhere else -- including
      // the evolution the second one triggers.
      addDeck();
      return;
    }
    if (sb.action == kSettingsActionOutputAdd) {
      // A SCREEN OUTPUT, or an NDI OUTPUT with no screen: a new output, NO
      // SCREEN, NDI on and the output on, in one press (James 2026-12-12).
      openDropdown(
        "settings.output_add",
        sb.rect,
        {{"screen", "SCREEN OUTPUT"}, {"ndi", "NDI OUTPUT (no screen)"}},
        "",
        [this](const std::string& value) {
          // Hosted by the first deck that has no output yet, because that is
          // always what somebody adding one means. Falling back to the last
          // deck keeps it useful on a show where every deck already has a
          // screen and the operator wants a second feed of one.
          int host = static_cast<int>(project_.decks.size()) - 1;
          for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
            if (outputIndexForHostDeck(d) < 0) {
              host = d;
              break;
            }
          }
          const int added = addOutput(std::max(0, host));
          if (added < 0 || added >= static_cast<int>(project_.outputs.size())) {
            triggerToast("could not add an output");
            return;
          }
          setFocusedOutputIndex(added);
          if (value == "ndi") {
            setFocusedOutputNoScreen(true);
            setFocusedOutputNdiEnabled(true);   // the runtime prompt if NDI is missing
            if (!focusedOutput().enabled) setFocusedOutputEnabled(true);
          }
          markProjectDirty();
          playUiSound(UiSoundEffect::Import);
        });
      return;
    }
    // ── PRESENTER VIEW ────────────────────────────────────────────────────
    //
    // All of these act on the FOCUSED output, which is the one the card above
    // them is showing. They mark the project dirty and nothing else: the
    // presenter view is drawn from these fields every frame, so there is no
    // runtime to rebuild and no window to reopen.
    if (sb.action == kSettingsActionPresenterLayout ||
        (sb.action >= kSettingsActionPresenterShowPrevious &&
         sb.action <= kSettingsActionPresenterArrange)) {
      if (project_.outputs.empty()) {
        return;
      }
      OutputTarget::PresenterOptions& pv = focusedOutputMutable().presenter;
      switch (sb.action) {
        case kSettingsActionPresenterLayout:
          // CUSTOM is in the cycle only once one exists -- cycling into an
          // empty custom layout would hand the operator a blank screen -- and
          // once it does exist, cycling must be able to come back to it or a
          // stray click throws the arrangement away.
          if (pv.layout == "wide") pv.layout = "filmstrip";
          else if (pv.layout == "filmstrip") pv.layout = "notes";
          else if (pv.layout == "notes")
            pv.layout = pv.customLayout.empty() ? "wide" : "custom";
          else pv.layout = "wide";
          triggerToast("presenter layout: " + pv.layout);
          break;
        case kSettingsActionPresenterArrange:
          // Out of the modal and into the monitor, where the arranger lives.
          presenterLayoutEditMode_ = true;
          warpEditMode_ = false;
          settingsOpen_ = false;
          // The same notice the close button gives, or the stuck-popup
          // watchdog goes on believing the modal is up.
          uiWatchdogPopupEvent("settings_modal", false);
          triggerToast("drag the panels to arrange the presenter screen");
          break;
        case kSettingsActionPresenterShowLive:
          pv.showLive = !pv.showLive;
          break;
        case kSettingsActionPresenterShowPrevious:
          pv.showPrevious = !pv.showPrevious;
          break;
        // In twentieths. The clamp stops at 1.0 because the share is a SCALE
        // on each layout's own proportion, not the proportion itself -- past
        // that the pictures would be squeezed to nothing by a control that
        // reads as "more", which is what the picture switches are for.
        case kSettingsActionPresenterShareDec:
          pv.notesShare = std::max(0.15, pv.notesShare - 0.05);
          break;
        case kSettingsActionPresenterShareInc:
          pv.notesShare = std::min(1.0, pv.notesShare + 0.05);
          break;
        case kSettingsActionPresenterShowNext:
          pv.showNext = !pv.showNext;
          break;
        case kSettingsActionPresenterShowNotes:
          pv.showNotes = !pv.showNotes;
          break;
        case kSettingsActionPresenterShowClock:
          pv.showClock = !pv.showClock;
          break;
        case kSettingsActionPresenterShowTimers:
          pv.showTimers = !pv.showTimers;
          break;
        case kSettingsActionPresenterBuilds:
          pv.buildsConsumeAdvance = !pv.buildsConsumeAdvance;
          triggerToast(pv.buildsConsumeAdvance
                         ? "the clicker now spends note builds before advancing"
                         : "the clicker advances the cue");
          break;
        // In tenths, which is fine enough to tune by eye from across a room
        // and coarse enough that holding the button gets somewhere.
        case kSettingsActionPresenterScaleDec:
          pv.notesScale = std::max(0.5, pv.notesScale - 0.1);
          break;
        case kSettingsActionPresenterScaleInc:
          pv.notesScale = std::min(4.0, pv.notesScale + 0.1);
          break;
        case kSettingsActionPresenterColourBg:
        case kSettingsActionPresenterColourInk:
        case kSettingsActionPresenterColourAccent: {
          const bool bg = sb.action == kSettingsActionPresenterColourBg;
          const bool ink = sb.action == kSettingsActionPresenterColourInk;
          std::string* field = bg ? &pv.background : (ink ? &pv.ink : &pv.accent);
          const char* title = bg ? "Presenter paper colour"
                                 : (ink ? "Presenter ink colour"
                                        : "Presenter accent colour");
          openInlineTextEditor("settings.presenter_colour", title,
                               "#rrggbb -- the colour of the presenter screen",
                               *field, [this, field](const std::string& v) {
            const std::string want = trim(v);
            if (!tryParseColor(want)) {
              // Refused rather than clamped: a presenter screen painted a
              // colour nobody asked for, four minutes before doors, is worse
              // than being told the value was not understood.
              triggerToast("colour: expected #rrggbb, got " + want);
              return;
            }
            *field = want;
            markProjectDirty();
          });
          return;   // the editor marks dirty when it commits
        }
        case kSettingsActionPresenterReset:
          focusedOutputMutable().presenter = OutputTarget::PresenterOptions {};
          triggerToast("presenter view reset");
          break;
        default:
          break;
      }
      markProjectDirty();
      playUiSound(UiSoundEffect::Toggle);
      return;
    }
    if (sb.action >= kSettingsActionPrompterRun &&
        sb.action <= kSettingsActionPrompterReadingLine) {
      if (project_.outputs.empty()) {
        return;
      }
      const int outIdx = std::clamp(project_.focusedOutputIndex, 0,
                                    static_cast<int>(project_.outputs.size()) - 1);
      OutputTarget::PrompterOptions& pr = focusedOutputMutable().prompter;
      switch (sb.action) {
        case kSettingsActionPrompterRun:
          pr.running = !pr.running;
          break;
        case kSettingsActionPrompterTop:
          prompterScroll_[outIdx] = 0.0;
          triggerToast("prompter: back to the top");
          break;
        // Ten lines a minute. A reader's pace gets adjusted in conversation
        // with them -- "a bit slower" -- not dialled to a number, so the step
        // is one noticeable nudge rather than a fine control.
        case kSettingsActionPrompterSpeedDec:
          pr.linesPerMinute = std::max(10.0, pr.linesPerMinute - 10.0);
          break;
        case kSettingsActionPrompterSpeedInc:
          pr.linesPerMinute = std::min(600.0, pr.linesPerMinute + 10.0);
          break;
        case kSettingsActionPrompterSizeDec:
          pr.fontScale = std::max(0.5, pr.fontScale - 0.1);
          break;
        case kSettingsActionPrompterSizeInc:
          pr.fontScale = std::min(8.0, pr.fontScale + 0.1);
          break;
        case kSettingsActionPrompterMirror:
          // off -> left to right -> top to bottom -> both -> off. The first
          // step is what almost every rig wants, so it is one click away.
          if (!pr.mirrorHorizontal && !pr.mirrorVertical) {
            pr.mirrorHorizontal = true;
          } else if (pr.mirrorHorizontal && !pr.mirrorVertical) {
            pr.mirrorHorizontal = false;
            pr.mirrorVertical = true;
          } else if (!pr.mirrorHorizontal && pr.mirrorVertical) {
            pr.mirrorHorizontal = true;
          } else {
            pr.mirrorHorizontal = false;
            pr.mirrorVertical = false;
          }
          break;
        case kSettingsActionPrompterReadingLine:
          // One button shows it and places it: off, a quarter down, a little
          // above the middle, below the middle, off again. Where a reader
          // wants it depends on the rig and on them, and four places covers it
          // without a slider nobody can hit from across a room.
          if (!pr.showReadingLine) {
            pr.showReadingLine = true;
            pr.readingLineFraction = 0.25;
          } else if (pr.readingLineFraction < 0.3) {
            pr.readingLineFraction = 0.42;
          } else if (pr.readingLineFraction < 0.5) {
            pr.readingLineFraction = 0.6;
          } else {
            pr.showReadingLine = false;
          }
          break;
        case kSettingsActionPrompterScript:
          openInlineTextEditor("settings.prompter_script", "Prompter script",
                               "Leave empty to follow the live cue notes",
                               pr.script, [this](const std::string& v) {
            focusedOutputMutable().prompter.script = v;
            markProjectDirty();
          });
          return;   // the editor marks dirty when it commits
        default:
          break;
      }
      markProjectDirty();
      playUiSound(UiSoundEffect::Toggle);
      return;
    }
    if (sb.action == kSettingsActionDisplayIdentify) {
        showDisplayIdentify();
        triggerToast("identifying displays");
        playUiSound(UiSoundEffect::Toggle);
      } else if (sb.action == kSettingsActionDeckLinkToggle) {
        // setFocusedOutputDeckLinkEnabled gates on deckLinkRuntimeAvailable()
        // and runs the toast / shutdown path internally.
        toggleFocusedOutputDeckLink();
      } else if (sb.action == kSettingsActionDeckLinkDeviceDropdown) {
        auto devices = deckboy::platform::video::DeckLinkOutput::listDevices();
        std::vector<std::pair<std::string, std::string>> choices;
        choices.push_back({"-1", "None"});
        for (const auto& d : devices) {
          std::string label = d.modelName;
          if (d.supportsSDI && d.supportsHDMI) label += " (SDI+HDMI)";
          else if (d.supportsSDI) label += " (SDI)";
          else if (d.supportsHDMI) label += " (HDMI)";
          if (d.supports4K) label += " 4K";
          choices.push_back({std::to_string(d.id), label});
        }
        openDropdown("settings.decklink_device", sb.rect, choices,
          std::to_string(focusedOutput().deckLinkDeviceId),
          [this](const std::string& value) {
            OutputTarget& output = focusedOutputMutable();
            int newId = -1;
            try { newId = std::stoi(trim(value)); } catch (...) {}
            if (output.deckLinkDeviceId != newId) {
              output.deckLinkDeviceId = newId;
              // Shutdown so it re-inits with the new device
              auto& rt = outputRuntimes_[project_.focusedOutputIndex];
              shutdownOutputDeckLink(rt);
              markProjectDirty();
            }
          });
        return;
      } else if (sb.action == kSettingsActionDeckLinkModeDropdown) {
        using DLM = deckboy::platform::video::DeckLinkMode;
        static constexpr DLM allModes[] = {
          DLM::HD720p50, DLM::HD720p5994, DLM::HD720p60,
          DLM::HD1080i50, DLM::HD1080i5994, DLM::HD1080i60,
          DLM::HD1080p2398, DLM::HD1080p24, DLM::HD1080p25,
          DLM::HD1080p2997, DLM::HD1080p30, DLM::HD1080p50,
          DLM::HD1080p5994, DLM::HD1080p60,
          DLM::UHD2160p2398, DLM::UHD2160p24, DLM::UHD2160p25,
          DLM::UHD2160p2997, DLM::UHD2160p30, DLM::UHD2160p50,
          DLM::UHD2160p5994, DLM::UHD2160p60,
        };
        std::vector<std::pair<std::string, std::string>> choices;
        for (auto m : allModes) {
          std::string token = deckboy::platform::video::deckLinkModeToken(m);
          std::string label = deckboy::platform::video::deckLinkModeLabel(m);
          choices.push_back({token, label});
        }
        openDropdown("settings.decklink_mode", sb.rect, choices,
          focusedOutput().deckLinkMode,
          [this](const std::string& value) {
            OutputTarget& output = focusedOutputMutable();
            if (output.deckLinkMode != value) {
              output.deckLinkMode = value;
              // Shutdown so it re-inits with the new mode
              auto& rt = outputRuntimes_[project_.focusedOutputIndex];
              shutdownOutputDeckLink(rt);
              markProjectDirty();
            }
          });
        return;
      } else if (sb.action == kSettingsActionDeckLink10BitToggle) {
        OutputTarget& output = focusedOutputMutable();
        output.deckLink10Bit = !output.deckLink10Bit;
        // Shutdown so it re-inits with the new bit depth
        auto& rt = outputRuntimes_[project_.focusedOutputIndex];
        shutdownOutputDeckLink(rt);
        triggerToast(std::string("decklink 10-bit: ") + (output.deckLink10Bit ? "on" : "off"));
        markProjectDirty();
      } else if (sb.action == kSettingsActionDeckLinkKeyFillToggle) {
        OutputTarget& output = focusedOutputMutable();
        output.deckLinkKeyFill = !output.deckLinkKeyFill;
        // Both cards re-init: the mode changes what the composite contains,
        // not just where it goes.
        auto& rt = outputRuntimes_[project_.focusedOutputIndex];
        shutdownOutputDeckLink(rt);
        // SAY WHEN IT CANNOT WORK. On with no key device sends the fill and
        // nothing else -- a premultiplied picture on black, which looks
        // almost right and is not what the operator asked for.
        if (output.deckLinkKeyFill && output.deckLinkKeyDeviceId < 0) {
          triggerToast("key+fill on - now pick a Key out device",
                       ToastKind::Warning, kToastReadableMs);
        } else {
          triggerToast(std::string("key+fill: ") +
                       (output.deckLinkKeyFill ? "on" : "off"));
        }
        markProjectDirty();
      } else if (sb.action == kSettingsActionDeckLinkKeyDeviceDropdown) {
        auto devices = deckboy::platform::video::DeckLinkOutput::listDevices();
        std::vector<std::pair<std::string, std::string>> choices;
        choices.push_back({"-1", "None - fill only"});
        for (const auto& d : devices) {
          // The fill's own device is deliberately still offered rather than
          // filtered out: which card is which is the operator's decision, and
          // a picker that silently hides an entry is harder to reason about
          // than one that lets a wrong choice be made and corrected.
          std::string label = d.modelName;
          if (d.id == focusedOutput().deckLinkDeviceId) label += " (fill card)";
          choices.push_back({std::to_string(d.id), label});
        }
        openDropdown("settings.decklink_key_device", sb.rect, choices,
          std::to_string(focusedOutput().deckLinkKeyDeviceId),
          [this](const std::string& value) {
            OutputTarget& output = focusedOutputMutable();
            int newId = -1;
            try { newId = std::stoi(trim(value)); } catch (...) {}
            if (output.deckLinkKeyDeviceId != newId) {
              output.deckLinkKeyDeviceId = newId;
              auto& rt = outputRuntimes_[project_.focusedOutputIndex];
              shutdownOutputDeckLink(rt);
              markProjectDirty();
            }
          });
        return;
      } else if (sb.action == kSettingsActionSpoutToggle) {
        OutputTarget& output = focusedOutputMutable();
        output.spoutEnabled = !output.spoutEnabled;
        if (!output.spoutEnabled) {
          auto& rt = outputRuntimes_[project_.focusedOutputIndex];
          shutdownOutputSpout(rt);
        }
        triggerToast(std::string("spout: ") + (output.spoutEnabled ? "on" : "off"));
        markProjectDirty();
      } else if (sb.action == kSettingsActionSpoutNamePrompt) {
        const OutputTarget& output = focusedOutput();
        std::string initial = trim(output.spoutSenderName);
        if (initial.empty()) {
          initial = "Deckboy Output " + std::to_string(project_.focusedOutputIndex + 1);
        }
        openInlineTextEditor("settings.spout_name", "Spout Sender Name",
                             "Name visible to receivers", initial,
                             [this](const std::string& value) {
                               OutputTarget& target = focusedOutputMutable();
                               target.spoutSenderName = trim(value);
                               // Shutdown so it re-inits with the new name
                               auto& rt = outputRuntimes_[project_.focusedOutputIndex];
                               shutdownOutputSpout(rt);
                               markProjectDirty();
                             });
      } else if (sb.action >= kSettingsActionStreamDestBase &&
                 sb.action < kSettingsActionStreamDestBase + 2 * kSettingsActionStreamDestStride) {
        const int rel = sb.action - kSettingsActionStreamDestBase;
        const int dest = rel / kSettingsActionStreamDestStride;
        const int field = rel % kSettingsActionStreamDestStride;
        const std::string protoId = (dest == 0) ? "srt" : "rtmp";
        // Every field edit materialises the destination's output, so the
        // operator can fill a form in before arming anything.
        const int outIdx = ensureStreamOutputForProtocol(protoId);
        if (outIdx < 0 || outIdx >= static_cast<int>(project_.outputs.size())) {
          triggerToast("stream: could not create destination");
        } else {
          OutputTarget& st = project_.outputs[outIdx];
          switch (field) {
            case kStreamFieldToggle: {
              const bool goingLive = !(st.enabled && st.streamEnabled);
              // A stream output is useless unless the output itself is armed —
              // arming both from one button is the whole point of this page.
              st.enabled = goingLive;
              st.streamEnabled = goingLive;
              if (!goingLive) {
                stopOutputStream(outIdx);
              }
              triggerToast(toUpper(protoId) + (goingLive ? " stream: on" : " stream: off"));
              playUiSound(UiSoundEffect::Toggle);
              break;
            }
            case kStreamFieldUrl:
              openInlineTextEditor("settings.stream_url_" + protoId,
                                   toUpper(protoId) + " destination",
                                   dest == 0 ? "srt://host:port" : "rtmp://host/app",
                                   trim(st.streamUrl).empty()
                                     ? defaultOutputStreamUrl(protoId, outIdx)
                                     : st.streamUrl,
                                   [this, outIdx](const std::string& v) {
                                     project_.outputs[outIdx].streamUrl = trim(v);
                                     stopOutputStream(outIdx);
                                     markProjectDirty();
                                   });
              break;
            case kStreamFieldKey:
              openInlineTextEditor("settings.stream_key_" + protoId, "Stream key",
                                   "Paste the key from your platform", trim(st.streamKey),
                                   [this, outIdx](const std::string& v) {
                                     project_.outputs[outIdx].streamKey = trim(v);
                                     stopOutputStream(outIdx);
                                     markProjectDirty();
                                   });
              break;
            case kStreamFieldBitrate:
              openInlineTextEditor("settings.stream_bitrate_" + protoId, "Video bitrate",
                                   "kbps (500-50000)", std::to_string(st.streamBitrateKbps),
                                   [this, outIdx](const std::string& v) {
                                     try {
                                       project_.outputs[outIdx].streamBitrateKbps =
                                         std::clamp(std::stoi(trim(v)), 500, 50000);
                                       stopOutputStream(outIdx);
                                       markProjectDirty();
                                     } catch (...) { triggerToast("bitrate: invalid"); }
                                   });
              break;
            // ── Destination presets ────────────────────────────────────────
            //
            // These set the ingest URL, the keyframe interval and a starting
            // bitrate TOGETHER, because they are only correct together: a GOP
            // the service will not accept is refused with a message that
            // rarely mentions the GOP. Both of these want two seconds, and
            // YouTube will not take more than four.
            //
            // The stream KEY is never touched. It is the one thing that is
            // yours, it is a secret, and a preset that cleared it would be a
            // preset that silently unpublished your stream.
            case kStreamFieldPresetYouTube:
            case kStreamFieldPresetTwitch:
            case kStreamFieldPresetCustom: {
              OutputTarget& target = project_.outputs[outIdx];
              if (field == kStreamFieldPresetYouTube) {
                target.streamProtocol = "rtmps";
                target.streamUrl = "rtmps://a.rtmp.youtube.com/live2";
                target.streamKeyframeSeconds = 2;
                target.streamBitrateKbps = 6000;
                triggerToast("YouTube: paste your stream key next");
              } else if (field == kStreamFieldPresetTwitch) {
                target.streamProtocol = "rtmp";
                // The ingest hostname is regional; this is the one Twitch
                // hands out as the default, and it redirects.
                target.streamUrl = "rtmp://live.twitch.tv/app";
                target.streamKeyframeSeconds = 2;
                target.streamBitrateKbps = 6000;
                triggerToast("Twitch: paste your stream key next");
              } else {
                target.streamProtocol = "rtmp";
                target.streamUrl.clear();
                triggerToast("custom: set your own server and key");
              }
              // The whole lot is baked into the encoder command line, so a
              // live stream has to be re-dialled to pick any of it up.
              stopOutputStream(outIdx);
              markProjectDirty();
              break;
            }
            case kStreamFieldAudioBitrate:
              openInlineTextEditor("settings.stream_abr_" + protoId, "Audio bitrate",
                                   "kbps (32-512; 160 is a sane default)",
                                   std::to_string(st.streamAudioBitrateKbps),
                                   [this, outIdx](const std::string& v) {
                                     try {
                                       project_.outputs[outIdx].streamAudioBitrateKbps =
                                         std::clamp(std::stoi(trim(v)), 32, 512);
                                       // Restart: the bitrate is baked into the
                                       // encoder command line at spawn.
                                       stopOutputStream(outIdx);
                                       markProjectDirty();
                                     } catch (...) { triggerToast("audio bitrate: invalid"); }
                                   });
              break;
            case kStreamFieldKeyframe:
              openInlineTextEditor("settings.stream_gop_" + protoId, "Keyframe interval",
                                   "seconds (1-10; most platforms want 2)",
                                   std::to_string(st.streamKeyframeSeconds),
                                   [this, outIdx](const std::string& v) {
                                     try {
                                       project_.outputs[outIdx].streamKeyframeSeconds =
                                         std::clamp(std::stoi(trim(v)), 1, 10);
                                       stopOutputStream(outIdx);
                                       markProjectDirty();
                                     } catch (...) { triggerToast("keyframe: invalid"); }
                                   });
              break;
            case kStreamFieldSrtLatency:
              openInlineTextEditor("settings.srt_latency", "SRT latency",
                                   "milliseconds (20-8000; ~4x your RTT)",
                                   std::to_string(st.srtLatencyMs),
                                   [this, outIdx](const std::string& v) {
                                     try {
                                       project_.outputs[outIdx].srtLatencyMs =
                                         std::clamp(std::stoi(trim(v)), 20, 8000);
                                       stopOutputStream(outIdx);
                                       markProjectDirty();
                                     } catch (...) { triggerToast("latency: invalid"); }
                                   });
              break;
            case kStreamFieldSrtPassphrase:
              openInlineTextEditor("settings.srt_passphrase", "SRT passphrase",
                                   "10-79 characters, or empty for none",
                                   trim(st.srtPassphrase),
                                   [this, outIdx](const std::string& v) {
                                     std::string p = trim(v);
                                     project_.outputs[outIdx].srtPassphrase = p;
                                     if (!p.empty() && p.size() < 10) {
                                       triggerToast("srt: passphrase needs 10+ characters");
                                     }
                                     stopOutputStream(outIdx);
                                     markProjectDirty();
                                   });
              break;
            case kStreamFieldSrtStreamId:
              openInlineTextEditor("settings.srt_streamid", "SRT stream ID",
                                   "Routing hint for the receiver", trim(st.srtStreamId),
                                   [this, outIdx](const std::string& v) {
                                     project_.outputs[outIdx].srtStreamId = trim(v);
                                     stopOutputStream(outIdx);
                                     markProjectDirty();
                                   });
              break;
            case kStreamFieldSrtMode:
              st.srtMode = (st.srtMode == "listener") ? "caller" : "listener";
              stopOutputStream(outIdx);
              triggerToast("srt mode: " + st.srtMode);
              break;
            default:
              break;
          }
          markProjectDirty();
        }
      } else if (sb.action == kSettingsActionLtcOutToggle) {
        project_.ltcOutputEnabled = !project_.ltcOutputEnabled;
        if (!project_.ltcOutputEnabled) {
          stopLtcOutput();
          triggerToast("ltc out: off");
        }
        markProjectDirty();
      } else if (sb.action == kSettingsActionLtcOutFps) {
        // The four rates a rig actually runs at.
        static const std::vector<std::pair<std::string, std::string>> kRates {
          {"24", "24 fps (film)"}, {"25", "25 fps (PAL/EBU)"},
          {"29.97", "29.97 fps (NTSC)"}, {"30", "30 fps"}
        };
        openDropdown("settings.ltc_fps", sb.rect, kRates,
                     fmtFloat(project_.ltcOutputFps, 2),
                     [this](const std::string& value) {
                       try {
                         project_.ltcOutputFps = std::clamp(deckboy::core::utils::finiteStod(value), 23.0, 60.0);
                         stopLtcOutput();  // re-open at the new rate
                         markProjectDirty();
                       } catch (...) { triggerToast("ltc fps: invalid"); }
                     });
      } else if (sb.action == kSettingsActionLtcOutDevice) {
        // Same device list the decks use, plus an explicit default entry.
        // outputAudioDeviceChoices() already yields "" first for the default.
        std::vector<std::pair<std::string, std::string>> choices;
        for (const auto& name : outputAudioDeviceChoices()) {
          choices.push_back({name, name.empty() ? std::string("(system default)") : name});
        }
        openDropdown("settings.ltc_device", sb.rect, choices,
                     project_.ltcOutputDeviceName,
                     [this](const std::string& value) {
                       project_.ltcOutputDeviceName = value;
                       stopLtcOutput();
                       markProjectDirty();
                     });
      } else if (sb.action == kSettingsActionLtcOutChannel) {
        std::vector<std::pair<std::string, std::string>> choices;
        const int count = std::clamp(project_.ltcOutputChannelCount, 1, 8);
        for (int i = 0; i < count; ++i) {
          choices.push_back({std::to_string(i),
                             "Channel " + std::to_string(i + 1) +
                             (i == 0 ? " (L)" : (i == 1 ? " (R)" : ""))});
        }
        openDropdown("settings.ltc_channel", sb.rect, choices,
                     std::to_string(project_.ltcOutputChannel),
                     [this](const std::string& value) {
                       try {
                         project_.ltcOutputChannel = std::clamp(std::stoi(value), 0, 7);
                         stopLtcOutput();
                         markProjectDirty();
                       } catch (...) {}
                     });
      } else if (sb.action == kSettingsActionLtcOutChannelCount) {
        std::vector<std::pair<std::string, std::string>> choices;
        for (int n : {1, 2, 4, 6, 8}) {
          choices.push_back({std::to_string(n), std::to_string(n) + " channels"});
        }
        openDropdown("settings.ltc_channel_count", sb.rect, choices,
                     std::to_string(project_.ltcOutputChannelCount),
                     [this](const std::string& value) {
                       try {
                         project_.ltcOutputChannelCount = std::clamp(std::stoi(value), 1, 8);
                         project_.ltcOutputChannel =
                           std::clamp(project_.ltcOutputChannel, 0,
                                      project_.ltcOutputChannelCount - 1);
                         stopLtcOutput();
                         markProjectDirty();
                       } catch (...) {}
                     });
      } else if (handleSpokenSettingsClick(sb.action, sb.rect)) {
        // the spoken countdown card (app_spoken_countdown.ipp)
      } else if (sb.action == kSettingsActionSt2110Toggle) {
        OutputTarget& output = focusedOutputMutable();
        output.st2110Enabled = !output.st2110Enabled;
        if (!output.st2110Enabled) {
          shutdownOutputSt2110(outputRuntimes_[project_.focusedOutputIndex]);
          triggerToast("st 2110: off");
        } else {
          // Say the caveat at the moment of arming, not only in the section
          // header — this is when it matters.
          triggerToast("st 2110: on (experimental, no PTP lock)", ToastKind::Help, 2600);
        }
        markProjectDirty();
      } else if (sb.action == kSettingsActionSt2110AddressPrompt) {
        std::string initial = trim(focusedOutput().st2110Address);
        if (initial.empty()) initial = "239.20.10.1";
        openInlineTextEditor("settings.st2110_address", "ST 2110 Destination",
                             "Multicast group (e.g. 239.20.10.1)", initial,
                             [this](const std::string& value) {
                               OutputTarget& output = focusedOutputMutable();
                               output.st2110Address = trim(value);
                               shutdownOutputSt2110(outputRuntimes_[project_.focusedOutputIndex]);
                               markProjectDirty();
                             });
      } else if (sb.action == kSettingsActionSt2110PortPrompt) {
        openInlineTextEditor("settings.st2110_port", "ST 2110 Port",
                             "Destination UDP port", std::to_string(focusedOutput().st2110Port),
                             [this](const std::string& value) {
                               try {
                                 int port = std::clamp(std::stoi(trim(value)), 1, 65535);
                                 OutputTarget& output = focusedOutputMutable();
                                 output.st2110Port = port;
                                 shutdownOutputSt2110(outputRuntimes_[project_.focusedOutputIndex]);
                                 markProjectDirty();
                               } catch (...) {
                                 triggerToast("st 2110: invalid port");
                               }
                             });
      } else if (sb.action == kSettingsActionSt2110DepthToggle) {
        OutputTarget& output = focusedOutputMutable();
        output.st2110TenBit = !output.st2110TenBit;
        shutdownOutputSt2110(outputRuntimes_[project_.focusedOutputIndex]);
        triggerToast(output.st2110TenBit ? "st 2110: 4:2:2 10-bit" : "st 2110: 4:2:2 8-bit");
        markProjectDirty();
      } else if (sb.action == kSettingsActionSt2110CopySdp) {
        // Until NMOS IS-05 exists the SDP is the ONLY way a receiver learns
        // about this stream, so it has to be reachable from the UI. Clipboard
        // beats a file dialog for something an operator pastes into a device.
        std::string sdp = focusedOutputSt2110Sdp();
        if (SDL_SetClipboardText(sdp.c_str())) {
          triggerToast("st 2110 SDP copied to clipboard", ToastKind::Help, 2600);
        } else {
          triggerToast("st 2110: clipboard unavailable");
        }
      } else if (sb.action == kSettingsActionNmosToggle) {
        project_.nmosEnabled = !project_.nmosEnabled;
        if (!project_.nmosEnabled) {
          shutdownNmosNode();
          triggerToast("nmos: off");
        } else if (!project_.allowRemoteNetwork && !trim(project_.nmosRegistryUrl).empty()) {
          // Say it here, not only in the status line: this is the moment the
          // operator expects the plant to see them.
          triggerToast("nmos: network is LOCAL ONLY - not registering", ToastKind::Help, 3200);
        } else if (!project_.allowRemoteNetwork) {
          // Say it here, not only in the status line: this is the moment the
          // operator expects the plant to see them.
          triggerToast("NMOS: discovery needs the remote network allowed", ToastKind::Help, 3200);
        } else if (trim(project_.nmosRegistryUrl).empty()) {
          triggerToast("nmos: on - searching for a registry (mDNS)", ToastKind::Help, 2800);
        } else {
          triggerToast("nmos: on", ToastKind::Help, 2200);
        }
        markProjectDirty();
        syncNmosNode();   // apply now rather than waiting for the next tick
      } else if (sb.action == kSettingsActionNmosRegistryPrompt) {
        openInlineTextEditor("settings.nmos_registry", "NMOS Registry",
                             "Registry URL (e.g. http://192.168.1.50:8010) - blank for mDNS",
                             trim(project_.nmosRegistryUrl),
                             [this](const std::string& value) {
                               const std::string url = trim(value);
                               // Reject what the client genuinely cannot talk
                               // to, at entry, instead of failing silently in a
                               // background thread the operator never sees.
                               if (!url.empty()) {
                                 std::string host, path;
                                 int port = 0;
                                 if (!deckboy::platform::video::nmosParseUrl(url, host, port, path)) {
                                   triggerToast("nmos: need http://host:port (https not supported)");
                                   return;
                                 }
                               }
                               project_.nmosRegistryUrl = url;
                               markProjectDirty();
                               syncNmosNode();
                             });
      } else if (sb.action == kSettingsActionNmosPortPrompt) {
        openInlineTextEditor("settings.nmos_port", "NMOS Node Port",
                             "Port the Node + Connection API serve on",
                             std::to_string(project_.nmosPort),
                             [this](const std::string& value) {
                               try {
                                 project_.nmosPort = std::clamp(std::stoi(trim(value)), 1, 65535);
                                 markProjectDirty();
                                 syncNmosNode();
                               } catch (...) {
                                 triggerToast("nmos: invalid port");
                               }
                             });
      } else if (sb.action == kSettingsActionNmosInterfacePrompt) {
        openInlineTextEditor("settings.nmos_interface", "NMOS Interface Name",
                             "NIC name reported in interface_bindings (e.g. eth0)",
                             trim(project_.nmosInterfaceName),
                             [this](const std::string& value) {
                               project_.nmosInterfaceName = trim(value);
                               markProjectDirty();
                               syncNmosNode();
                             });
      } else if (sb.action == kSettingsActionNmosShowUrl) {
        const std::string url = nmosNode_.nodeApiUrl();
        if (url.empty()) {
          triggerToast("nmos: node not running");
        } else if (SDL_SetClipboardText(url.c_str())) {
          triggerToast("nmos node URL copied: " + url, ToastKind::Help, 2800);
        } else {
          triggerToast("nmos: clipboard unavailable");
        }
      } else if (sb.action == kSettingsActionDefaultsSave) {
        saveShowDefaults();
      } else if (sb.action == kSettingsActionDefaultsReset) {
        resetShowDefaults();
      } else if (sb.action == kSettingsActionDeskSettingsReset) {
        resetDeskSettings();
      } else if (sb.action == kSettingsActionOutputLimiterToggle) {
        const std::string device = deckLimiterDeviceName(project_.focusedDeckIndex);
        const OutputLimiterSetting* current = outputLimiterSetting(device);
        const bool on = !(current && current->enabled);
        setOutputLimiter(device, on, std::nullopt);
        triggerToast(std::string(on ? "limiter on: " : "limiter off: ") +
                     (device.empty() ? std::string("the system output") : device));
      } else if (sb.action == kSettingsActionOutputLimiterCeilingDec ||
                 sb.action == kSettingsActionOutputLimiterCeilingInc) {
        const std::string device = deckLimiterDeviceName(project_.focusedDeckIndex);
        const OutputLimiterSetting* current = outputLimiterSetting(device);
        const double step = sb.action == kSettingsActionOutputLimiterCeilingDec ? -0.5 : 0.5;
        setOutputLimiter(device, std::nullopt, (current ? current->ceilingDb : -1.0) + step);
      } else if (sb.action >= kSettingsActionOutputFxRowBase &&
                 sb.action < kSettingsActionOutputFxRowBase + 4 * kSettingsActionOutputFxRowStride) {
        static_assert(kMaxOutputEffects == 4, "the OUTPUT EFFECTS row block is four rows wide");
        const int rel = sb.action - kSettingsActionOutputFxRowBase;
        const auto index = static_cast<std::size_t>(rel / kSettingsActionOutputFxRowStride);
        const int which = rel % kSettingsActionOutputFxRowStride;   // 0: -, 1: +, 2: remove
        editOutputBus(deckLimiterDeviceName(project_.focusedDeckIndex), [&](OutputLimiterSetting& setting) {
          if (index >= setting.effects.size()) return;
          if (which == 2) {
            setting.effects.erase(setting.effects.begin() + static_cast<std::ptrdiff_t>(index));
            return;
          }
          deckboy::audiofx::AudioEffect& fx = setting.effects[index];
          const float step = outputEffectStep(fx.kind);
          fx.paramA = std::clamp(fx.paramA + (which == 0 ? -step : step), 0.0f, 1.0f);
        });
      } else if (sb.action == kSettingsActionOutputFxAdd) {
        const std::string device = deckLimiterDeviceName(project_.focusedDeckIndex);
        const OutputLimiterSetting* current = outputLimiterSetting(device);
        if (current && current->effects.size() >= kMaxOutputEffects) {
          triggerToast("four effects at most on one device: remove one first");
          return;
        }
        std::vector<std::pair<std::string, std::string>> choices;
        for (const auto kind : kOutputEffectKinds) {
          choices.emplace_back(deckboy::audiofx::audioEffectToken(kind), deckboy::audiofx::audioEffectLabel(kind));
        }
        openDropdown("settings.output_fx_add", sb.rect, choices, std::string(),
                     [this, device](const std::string& token) {
                       const auto kind = deckboy::audiofx::audioEffectKindFromToken(token);
                       editOutputBus(device, [kind](OutputLimiterSetting& setting) {
                         if (setting.effects.size() < kMaxOutputEffects) {
                           setting.effects.push_back(deckboy::audiofx::audioEffectDefaults(kind));
                         }
                       });
                       triggerToast(std::string(deckboy::audiofx::audioEffectLabel(kind)) + " on " +
                                    (device.empty() ? std::string("the system output") : device));
                     });
        return;
      } else if (sb.action == kSettingsActionOutputFxBypass) {
        const std::string device = deckLimiterDeviceName(project_.focusedDeckIndex);
        bool nowBypassed = false;
        editOutputBus(device, [&](OutputLimiterSetting& setting) {
          setting.bypassAll = !setting.bypassAll;
          nowBypassed = setting.bypassAll;
        });
        triggerToast(nowBypassed ? "output effects bypassed: no effect and no limit on this device"
                                 : "output effects back in",
                     nowBypassed ? ToastKind::Warning : ToastKind::Help,
                     nowBypassed ? kToastReadableMs : 1200);
      } else if (sb.action >= kSettingsActionNamedOutputRowBase &&
                 sb.action < kSettingsActionNamedOutputRowBase + 16 * 6) {
        // A named output's row: name, interface, channel - and +, pair, remove.
        static_assert(kMaxNamedAudioOutputs == 16, "the OUTPUTS row block is sixteen rows of six");
        const int row = (sb.action - kSettingsActionNamedOutputRowBase) / 6;
        const int part = (sb.action - kSettingsActionNamedOutputRowBase) % 6;
        if (row >= static_cast<int>(project_.namedAudioOutputs.size())) return;
        const std::string name = project_.namedAudioOutputs[static_cast<std::size_t>(row)].name;
        if (part == 0) {
          openInlineTextEditor("settings.named_output_name", "Output name",
                               "what the patch and the cues call it (FOH, SUB, PRESS FEED)", name,
                               [this, name](const std::string& value) {
                                 const std::string why = renameNamedOutput(name, value);
                                 triggerToast(why.empty() ? name + " is now " + cleanAudioOutputName(value) : why);
                               });
          return;
        }
        if (part == 1) {
          auto choices = audioOutputDeviceDropdownChoices();
          for (auto& choice : choices) {
            if (choice.first.empty()) choice.second = "system output";
          }
#if defined(DECKBOY_HAS_ASIO)
          if (!project_.asioDriverName.empty()) {
            const std::string asio = std::string(kAsioDevicePrefix) + project_.asioDriverName;
            choices.emplace_back(asio, asio);
          }
#endif
          openDropdown("settings.named_output_device", sb.rect, choices,
                       project_.namedAudioOutputs[static_cast<std::size_t>(row)].deviceName,
                       [this, name](const std::string& value) {
                         for (NamedAudioOutput& named : project_.namedAudioOutputs) {
                           if (named.name == name) named.deviceName = value;
                         }
                         markProjectDirty();
                         triggerToast(name + " on " + (value.empty() ? std::string("the system output") : value));
                       });
          return;
        }
        NamedAudioOutput& named = project_.namedAudioOutputs[static_cast<std::size_t>(row)];
        if (part == 2 || part == 3) {
          // A pair steps a pair at a time: 1-2, 3-4, 5-6.
          const int step = part == 2 ? -named.width : named.width;
          named.firstChannel = std::clamp(named.firstChannel + step, 1, kMaxAudioOutputs - named.width + 1);
        } else if (part == 4) {
          named.width = named.width >= 2 ? 1 : 2;
        } else {
          removeNamedOutput(name);
          triggerToast(name + " removed, and its crosspoints with it");
          return;
        }
        markProjectDirty();
        triggerToast(named.name + ": " + namedOutputChannelsLabel(named));
      } else if (sb.action == kSettingsActionNamedOutputAdd) {
        // OUT n, on the interface the focused playlist plays to, on the next
        // pair after anything already named there.
        const std::string device = focusedDeck().audioOutputDeviceName;
        int next = 1;
        for (const NamedAudioOutput& named : project_.namedAudioOutputs) {
          if (named.deviceName == device) next = std::max(next, named.firstChannel + named.width);
        }
        int n = static_cast<int>(project_.namedAudioOutputs.size()) + 1;
        while (namedAudioOutput("OUT " + std::to_string(n))) ++n;
        const std::string why = addNamedOutput("OUT " + std::to_string(n), device, next, 2);
        triggerToast(why.empty() ? "OUT " + std::to_string(n) + " added: click its name to rename it" : why);
      } else if (sb.action >= kSettingsActionPatchCellBase &&
                 sb.action < kSettingsActionPatchCellBase + 16 * 16) {
        // A crosspoint, from a click that came some other way than the mouse
        // (the press itself is taken by beginPatchScrub, for the drag).
        static_assert(kMaxDecks * kMaxNamedAudioOutputs == 16 * 16, "the PATCH block is 16 playlists by 16 outputs");
        cyclePatchCell((sb.action - kSettingsActionPatchCellBase) / kMaxNamedAudioOutputs,
                       (sb.action - kSettingsActionPatchCellBase) % kMaxNamedAudioOutputs);
      } else if (sb.action == kSettingsActionUpdateCheckToggle) {
        project_.updateCheckEnabled = !project_.updateCheckEnabled;
        markProjectDirty();
        triggerToast(project_.updateCheckEnabled
                       ? "update: will check at startup"
                       : "update: checking off");
      } else if (sb.action == kSettingsActionUpdateCheckNow) {
        checkForUpdateAsync(/*quiet=*/false);
      } else if (sb.action == kSettingsActionUpdateDownload) {
        downloadAndInstallUpdate();
      } else if (sb.action == kSettingsActionUpdateInstall) {
        if (const std::string why = requestUpdateInstall(); !why.empty()) {
          triggerToast(why);
        }
      } else if (sb.action == kSettingsActionNdiTallyTriggerToggle) {
        project_.ndiTallyTriggerEnabled = !project_.ndiTallyTriggerEnabled;
        markProjectDirty();
        triggerToast(project_.ndiTallyTriggerEnabled
                       ? "ndi tally trigger on -- program tally takes the cue"
                       : "ndi tally trigger off");
      } else if (sb.action == kSettingsActionTallySwitchOffCycle) {
        cycleTallySwitchOffAction();
      } else if (sb.action == kSettingsActionVjModeToggle) {
        // setVjMode does the real work -- it rebuilds the deck layout -- so
        // this only flips the intent and lets that decide what has to happen.
        setVjMode(!project_.vjModeEnabled);
        triggerToast(project_.vjModeEnabled ? "vj mode on" : "vj mode off");
      } else if (sb.action == kSettingsActionOutputScopesPanel) {
        std::vector<std::pair<std::string, std::string>> options;
        for (int p = -1; p <= kScopeFalseColour; ++p) options.push_back({std::to_string(p), scopesPanelLabel(p)});
        openDropdown("settings.output_scopes_panel", sb.rect, options,
                     std::to_string(outputScopesPanel(project_.focusedOutputIndex)),
                     [this](const std::string& chosen) {
                       int p = -1;
                       try { p = std::stoi(chosen); } catch (...) { return; }
                       focusedOutputMutable().scopesPanel = p >= kScopeWaveform && p <= kScopeFalseColour ? p : -1;
                       refreshFalseColourWanted();
                       markProjectDirty();
                       triggerToast(std::string("scope panel: ") + scopesPanelLabel(outputScopesPanel(project_.focusedOutputIndex)));
                     });
        return;
      } else if (sb.action == kSettingsActionOutputTypeCycle) {
        // NAMED, rather than a cycle that shows one at a time. The action id
        // keeps its old name so nothing that already fires it breaks.
        openDropdown(
          "settings.output_type",
          sb.rect,
          {{"window", "PROGRAMME"},
           {"multiview", "MULTIVIEW (every playlist)"},
           {"presenter", "PRESENTER VIEW"},
           {"prompter", "PROMPTER"},
           {"scopes", "SCOPES (picture scopes)"},
           {"stream", "STREAM"}},
          normalizeOutputType(focusedOutput().outputType),
          [this](const std::string& value) {
            if (!setFocusedOutputType(value)) {
              return;
            }
            triggerToast("output shows: " +
                         (value == "presenter" ? std::string("presenter view")
                          : value == "prompter" ? std::string("prompter (the talent's screen)")
                          : value == "multiview" ? std::string("multiview - every playlist")
                          : value == "scopes"   ? std::string("scopes - the picture scopes")
                          : value == "stream"   ? std::string("stream")
                                                : std::string("programme")));
          });
        return;
      } else if (sb.action == kSettingsActionClockCycle) {
        // off -> 24h -> 12h -> analog -> off
        const std::string was =
          project_.clockMode.empty() ? std::string("off") : project_.clockMode;
        if (was == "off") {
          project_.clockMode = "24h";
          triggerToast("clock: 24 hour");
        } else if (was == "24h") {
          project_.clockMode = "12h";
          triggerToast("clock: 12 hour");
        } else if (was == "12h") {
          project_.clockMode = "analog";
          triggerToast("clock: analog");
        } else {
          project_.clockMode = "off";
          triggerToast("clock off");
        }
        markProjectDirty();
      } else if (sb.action == kSettingsActionCreaturesToggle) {
        // off -> when idle -> always -> off
        if (!project_.creaturesEnabled) {
          project_.creaturesEnabled = true;
          project_.creaturesWhileLive = false;
          triggerToast("creatures: when idle");
        } else if (!project_.creaturesWhileLive) {
          project_.creaturesWhileLive = true;
          triggerToast("creatures: always, even during a show");
        } else {
          project_.creaturesEnabled = false;
          project_.creaturesWhileLive = false;
          triggerToast("creatures off");
        }
        markProjectDirty();
      } else if (sb.action == kSettingsActionSplashToggle) {
        const bool wasOn = project_.splashCharacter != "none";
        project_.splashCharacter = wasOn ? "none" : "deckbot";
        refreshSplashAsset();
        triggerToast(wasOn ? "splash off" : "splash on");
        markProjectDirty();
      } else if (sb.action == kSettingsActionBeastModeToggle) {
        project_.beastMode = !project_.beastMode;
        triggerToast(project_.beastMode ? "beast mode on" : "beast mode off");
        markProjectDirty();
      } else if (sb.action == kSettingsActionUiScaleDropdown) {
        // AUTO FIRST, because it is the right answer on a machine whose
        // desktop is already scaled -- which is most of them now. The explicit
        // sizes stay for a desk that wants to disagree with its own OS, which
        // is a legitimate thing to want on a stage.
        char autoLabel[64];
        snprintf(autoLabel, sizeof(autoLabel), "auto  (desktop is %.2fx)",
                 desktopUiScale());
        std::vector<std::pair<std::string, std::string>> choices = {
          {"0", autoLabel},
          {"1.00", "1.00x  (default 1080p)"},
          {"1.25", "1.25x  (large desktop)"},
          {"1.50", "1.50x  (4K desktop)"},
          {"2.00", "2.00x  (Pocket 3 / 4K small)"},
        };
        char current[16];
        if (project_.uiScale > 0.01) {
          snprintf(current, sizeof(current), "%.2f", project_.uiScale);
        } else {
          snprintf(current, sizeof(current), "0");
        }
        openDropdown("settings.ui_scale", sb.rect, choices, current,
          [this](const std::string& value) {
            double v = 1.0;
            try { v = deckboy::core::utils::finiteStod(value); } catch (...) {}
            // 0 is the sentinel for "follow the desktop"; anything else is an
            // explicit choice and is clamped to something legible.
            project_.uiScale = (v < 0.01) ? 0.0 : std::clamp(v, 0.75, 3.0);
            applyUiScale();
            char msg[64];
            if (project_.uiScale < 0.01) {
              snprintf(msg, sizeof(msg), "ui scale: auto (%.2fx)", effectiveUiScale());
            } else {
              snprintf(msg, sizeof(msg), "ui scale: %.2fx", project_.uiScale);
            }
            triggerToast(msg);
            markProjectDirty();
          });
      } else if (sb.action == kSettingsActionPocket3Preset) {
        // Toggle the Pocket 3 preset on/off. Currently bundles:
        //   - uiScale flip between 1.0 and 2.0
        //   - interactionMode flip between "mouse" and "touch" (skips hover
        //     affordances that don't translate to a tap-only input model)
        // Any future tap-friendly layout tweaks should land in this block so
        // one click flips the whole ergonomic profile in lockstep.
        bool active = std::abs(project_.uiScale - 2.0) < 0.01 &&
                      project_.interactionMode == "touch";
        if (active) {
          project_.uiScale = 1.0;
          project_.interactionMode = "mouse";
        } else {
          project_.uiScale = 2.0;
          project_.interactionMode = "touch";
        }
        applyUiScale();
        triggerToast(active ? "pocket 3 preset: off" : "pocket 3 preset: on");
        markProjectDirty();
      } else if (sb.action == kSettingsActionOutputToggle) {
        toggleFocusedOutputEnabled();
      } else if (sb.action == kSettingsActionOutputDisplayDropdown) {
        openDropdown(
          "settings.output_display",
          sb.rect,
          outputDisplayDropdownChoices(),
          focusedOutput().noScreen ? std::string("none") : std::to_string(outputDisplayIndex(project_.focusedOutputIndex)),
          [this](const std::string& value) {
            if (value == "none") {
              setFocusedOutputNoScreen(true);
              return;
            }
            try {
              int displayIndex = std::stoi(trim(value));
              if (displayIndex >= 0) {
                setOutputDisplayIndex(displayIndex);
              }
            } catch (...) {
            }
          });
        return;
      } else if (sb.action >= kSettingsActionOutputDisplaySelectBase &&
                 sb.action < kSettingsActionOutputDisplaySelectBase + 32) {
        int selectedDisplay = sb.action - kSettingsActionOutputDisplaySelectBase;
        setOutputDisplayIndex(selectedDisplay);
      } else if (sb.action == kSettingsActionAudioInputGainDec) {
        project_.audioInputGainDb = std::clamp(project_.audioInputGainDb - 1.0, -40.0, 40.0);
        project_.audioInputClipLatch = false;  // CLIP says "at this gain"
        markProjectDirty();
        return;
      } else if (sb.action == kSettingsActionAudioInputGainInc) {
        project_.audioInputGainDb = std::clamp(project_.audioInputGainDb + 1.0, -40.0, 40.0);
        project_.audioInputClipLatch = false;  // CLIP says "at this gain"
        markProjectDirty();
        return;
      } else if (sb.action == kSettingsActionAudioInputClipClear) {
        project_.audioInputClipLatch = false;
        triggerToast("clip cleared");
        return;
      } else if (sb.action == kSettingsActionAudioInputMono) {
        project_.audioInputMono = !project_.audioInputMono;
        markProjectDirty();
        triggerToast(project_.audioInputMono ? "input: mono (summed)" : "input: stereo");
        return;
      } else if (sb.action == kSettingsActionAudioInputToProgram) {
        project_.audioInputToProgram = !project_.audioInputToProgram;
        markProjectDirty();
        triggerToast(project_.audioInputToProgram
          ? "mic mixed into recording"
          : "mic not recorded");
        return;
      } else if (sb.action == kSettingsActionAudioInputDropdown) {
        openDropdown(
          "settings.audio_input",
          sb.rect,
          audioInputDeviceDropdownChoices(),
          project_.audioInputEnabled ? project_.audioInputDeviceName
                                     : std::string("__off__"),
          [this](const std::string& value) {
            if (value == "__off__") {
              project_.audioInputEnabled = false;
              stopAudioInput();
              triggerToast("audio input off");
            } else {
              project_.audioInputDeviceName = value;
              project_.audioInputEnabled = true;
              if (!startAudioInput()) project_.audioInputEnabled = false;
            }
            markProjectDirty();
          });
        return;
      } else if (sb.action == kSettingsActionAsioDropdown) {
        openDropdown(
          "settings.asio",
          sb.rect,
          asioDriverDropdownChoices(),
          project_.asioDriverName,
          [this](const std::string& value) {
            project_.asioDriverName = value;
            markProjectDirty();
            if (value.empty()) {
              disarmAsioOutput("system audio");
            } else if (!armAsioOutput(value, project_.asioChannels)) {
              // Failed to open: fall back rather than leaving the operator
              // pointed at a device that is not playing anything.
              project_.asioDriverName.clear();
            }
          });
        return;
      } else if (sb.action == kSettingsActionOutputMirrorDropdown) {
        openDropdown(
          "settings.output_mirror",
          sb.rect,
          outputMirrorSourceDropdownChoices(),
          std::to_string(focusedOutput().mirrorSourceOutputIndex),
          [this](const std::string& value) {
            try {
              setFocusedOutputMirrorSource(std::stoi(trim(value)));
            } catch (...) {
              triggerToast("mirror: invalid");
            }
          });
        return;
      } else if (sb.action >= kSettingsActionOutputDisplayFocusBase &&
                 sb.action < kSettingsActionOutputDisplayFocusBase + 64) {
        int displayIndex = sb.action - kSettingsActionOutputDisplayFocusBase;
        setOutputDisplayIndex(displayIndex);
      } else if (sb.action >= kSettingsActionRoutingTableOutputPrevBase &&
                 sb.action < kSettingsActionRoutingTableOutputPrevBase + static_cast<int>(project_.decks.size())) {
        if (project_.decks.empty() || project_.outputs.empty()) {
          return;
        }
        int deckIndex = sb.action - kSettingsActionRoutingTableOutputPrevBase;
        setFocusedDeckIndex(deckIndex);
        int outputCount = static_cast<int>(project_.outputs.size());
        auto primaryOut = primaryOutputIndexForDeck(deckIndex);
        int routeOutput = primaryOut
          ? *primaryOut
          : std::clamp(project_.focusedOutputIndex, 0, outputCount - 1);
        int nextOutput = (routeOutput - 1 + outputCount) % outputCount;
        moveDeckToOutput(deckIndex, nextOutput);
        setFocusedOutputIndex(nextOutput);
      } else if (sb.action >= kSettingsActionRoutingTableOutputNextBase &&
                 sb.action < kSettingsActionRoutingTableOutputNextBase + static_cast<int>(project_.decks.size())) {
        if (project_.decks.empty() || project_.outputs.empty()) {
          return;
        }
        int deckIndex = sb.action - kSettingsActionRoutingTableOutputNextBase;
        setFocusedDeckIndex(deckIndex);
        int outputCount = static_cast<int>(project_.outputs.size());
        auto primaryOut = primaryOutputIndexForDeck(deckIndex);
        int routeOutput = primaryOut
          ? *primaryOut
          : std::clamp(project_.focusedOutputIndex, 0, outputCount - 1);
        int nextOutput = (routeOutput + 1) % outputCount;
        moveDeckToOutput(deckIndex, nextOutput);
        setFocusedOutputIndex(nextOutput);
      } else if (sb.action >= kSettingsActionRoutingTableLayerDecBase &&
                 sb.action < kSettingsActionRoutingTableLayerDecBase + static_cast<int>(project_.decks.size())) {
        if (project_.decks.empty() || project_.outputs.empty()) {
          return;
        }
        int deckIndex = sb.action - kSettingsActionRoutingTableLayerDecBase;
        setFocusedDeckIndex(deckIndex);
        int outputCount = static_cast<int>(project_.outputs.size());
        auto primaryOut = primaryOutputIndexForDeck(deckIndex);
        int routeOutput = primaryOut
          ? *primaryOut
          : std::clamp(project_.focusedOutputIndex, 0, outputCount - 1);
        auto assignmentIndex = assignmentIndexForDeckOutput(deckIndex, routeOutput);
        if (!assignmentIndex) {
          assignDeckToOutput(deckIndex, routeOutput);
          assignmentIndex = assignmentIndexForDeckOutput(deckIndex, routeOutput);
        }
        if (!assignmentIndex) {
          return;
        }
        int currentLayer = 0; // Single-deck: always layer 0
        setDeckOutputAssignmentLayer(deckIndex, routeOutput, currentLayer - 1);
      } else if (sb.action >= kSettingsActionRoutingTableLayerIncBase &&
                 sb.action < kSettingsActionRoutingTableLayerIncBase + static_cast<int>(project_.decks.size())) {
        if (project_.decks.empty() || project_.outputs.empty()) {
          return;
        }
        int deckIndex = sb.action - kSettingsActionRoutingTableLayerIncBase;
        setFocusedDeckIndex(deckIndex);
        int outputCount = static_cast<int>(project_.outputs.size());
        auto primaryOut = primaryOutputIndexForDeck(deckIndex);
        int routeOutput = primaryOut
          ? *primaryOut
          : std::clamp(project_.focusedOutputIndex, 0, outputCount - 1);
        auto assignmentIndex = assignmentIndexForDeckOutput(deckIndex, routeOutput);
        if (!assignmentIndex) {
          assignDeckToOutput(deckIndex, routeOutput);
          assignmentIndex = assignmentIndexForDeckOutput(deckIndex, routeOutput);
        }
        if (!assignmentIndex) {
          return;
        }
        int currentLayer = 0; // Single-deck: always layer 0
        setDeckOutputAssignmentLayer(deckIndex, routeOutput, currentLayer + 1);
      } else if (sb.action >= kSettingsActionRoutingTableAssignToggleBase &&
                 sb.action < kSettingsActionRoutingTableAssignToggleBase + static_cast<int>(project_.decks.size())) {
        if (project_.decks.empty() || project_.outputs.empty()) {
          return;
        }
        int deckIndex = sb.action - kSettingsActionRoutingTableAssignToggleBase;
        setFocusedDeckIndex(deckIndex);
        int outputCount = static_cast<int>(project_.outputs.size());
        auto primaryOut = primaryOutputIndexForDeck(deckIndex);
        int routeOutput = primaryOut
          ? *primaryOut
          : std::clamp(project_.focusedOutputIndex, 0, outputCount - 1);
        auto assignmentIndex = assignmentIndexForDeckOutput(deckIndex, routeOutput);
        if (assignmentIndex) {
          unassignDeckFromOutput(deckIndex, routeOutput);
        } else {
          assignDeckToOutput(deckIndex, routeOutput);
        }
      } else if (sb.action >= kSettingsActionRoutingDeckFocusBase &&
                 sb.action < kSettingsActionRoutingDeckFocusBase + static_cast<int>(project_.decks.size())) {
        int deckIndex = sb.action - kSettingsActionRoutingDeckFocusBase;
        setFocusedDeckIndex(deckIndex);
      } else if (sb.action >= kSettingsActionRoutingOutputFocusBase &&
                 sb.action < kSettingsActionRoutingOutputFocusBase + static_cast<int>(project_.outputs.size())) {
        int outputIndex = sb.action - kSettingsActionRoutingOutputFocusBase;
        setFocusedOutputIndex(outputIndex);
      } else if (sb.action >= kSettingsActionRoutingCellBase) {
        int packed = sb.action - kSettingsActionRoutingCellBase;
        int deckIndex = packed / kSettingsActionRoutingCellStride;
        int outputIndex = packed % kSettingsActionRoutingCellStride;
        if (deckIndex >= 0 && deckIndex < static_cast<int>(project_.decks.size()) &&
            outputIndex >= 0 && outputIndex < static_cast<int>(project_.outputs.size())) {
          setFocusedDeckIndex(deckIndex);
          setFocusedOutputIndex(outputIndex);
          auto assignmentIndex = assignmentIndexForDeckOutput(deckIndex, outputIndex);
          bool shiftHeld = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0;
          bool ctrlHeld = deckboyShortcutHeld(SDL_GetModState());
          if (assignmentIndex) {
            int currentLayer = 0; // Single-deck: always layer 0
            int step = ctrlHeld ? 10 : 1;
            int delta = shiftHeld ? -step : step;
            setDeckOutputAssignmentLayer(deckIndex, outputIndex, currentLayer + delta);
          } else {
            moveDeckToOutput(deckIndex, outputIndex);
          }
        }
      } else if (sb.action >= kSettingsActionVideoSubTabBase &&
                 sb.action < kSettingsActionVideoSubTabBase + 5) {
        settingsVideoSubTab_ = sb.action - kSettingsActionVideoSubTabBase;
        // Each sub-tab is a different height, so a scroll carried over from
        // the last one lands somewhere arbitrary in this one.
        settingsVideoScroll_ = 0;
        settingsVideoScrollMax_ = 0;
      } else if (sb.action == kSettingsActionAboutVersion) {
        const Uint64 now = SDL_GetTicks();
        if (now - aboutVersionLastClickMs_ > 1500) aboutVersionClicks_ = 0;
        aboutVersionLastClickMs_ = now;
        if (++aboutVersionClicks_ >= 3) {
          aboutVersionClicks_ = 0;
          aboutSwingStartMs_ = now == 0 ? 1 : now;
        }
      } else if (sb.action == kSettingsActionReportProblem) {
        // GitHub's own "new issue" page IS the consent screen: this only
        // ever opens a browser tab. Nothing leaves the machine until the
        // operator reviews the pre-filled report -- free to edit or delete
        // any of it -- and presses Submit there themselves.
        const auto urlEncode = [](const std::string& s) {
          static const char* hex = "0123456789ABCDEF";
          std::string out;
          out.reserve(s.size() * 3);
          for (unsigned char c : s) {
            if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
              out += static_cast<char>(c);
            } else {
              out += '%';
              out += hex[(c >> 4) & 0xF];
              out += hex[c & 0xF];
            }
          }
          return out;
        };
        const std::string platformName =
#if defined(_WIN32)
            "Windows x64";
#elif defined(__APPLE__)
            "macOS";
#else
            "Linux";
#endif
        std::error_code ec;
        // ONE FILE, MADE FOR THEM (James 12-16: "the process should be
        // automated and idiot proof"). Asking someone to find a hidden folder,
        // pick two logs and zip them lost the first person who needed it.
        // The report is plain text, so they can open it and see exactly what
        // they would share; it goes on the Desktop and is shown selected, and
        // the browser form says to drag it in. Nothing is sent from here.
        const std::string diagnostics =
            "- Deckboy: " + std::string(kAppVersionTag) + " (" + std::string(__DATE__) + " build)\n"
            "- Platform: " + platformName + "\n"
            "- Renderer: " + deckboyLastRendererDriver() + "\n"
            "- Log folder: " + Paths::stateDir().string() + "\n";
        std::string reportName;
        {
          const std::time_t now = std::time(nullptr);
          std::tm local {};
#if defined(_WIN32)
          localtime_s(&local, &now);
#else
          localtime_r(&now, &local);
#endif
          char stamp[32];
          std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H%M", &local);
          reportName = std::string("Deckboy report ") + stamp + ".txt";
        }
        std::string reportPath;
        std::string keyLines;
        {
          // The end of a log is this session, which is what matters; 3 MB of
          // each keeps the file well inside GitHub's 25 MB attachment limit.
          auto tail = [&](const fs::path& file, std::uintmax_t keep) {
            std::error_code sizeEc;
            const std::uintmax_t size = fs::file_size(file, sizeEc);
            if (sizeEc) return std::string("(not there)\n");
            std::ifstream in(file, std::ios::binary);
            if (size > keep) in.seekg(static_cast<std::streamoff>(size - keep));
            std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            if (size > keep) {
              const std::size_t line = text.find('\n');
              if (line != std::string::npos) text.erase(0, line + 1);   // start on a whole line
            }
            return text;
          };
          std::ostringstream report;
          report << "Deckboy problem report\n"
                 << "Open this file to see everything in it. Remove anything private before you share it.\n\n"
                 << diagnostics << "\n";
          const fs::path state = Paths::stateDir();
          const std::string crashLog = tail(state / "deckboy-crash.log", 1u << 20);
          const std::string showLog = tail(state / "deckboy-show.log", 3u << 20);
          const std::string renderLog = tail(state / "deckboy-render.log", 3u << 20);
          report << "==== deckboy-crash.log ====\n" << crashLog << "\n";
          report << "==== deckboy-show.log (the end) ====\n" << showLog << "\n";
          report << "==== deckboy-render.log (the end) ====\n" << renderLog << "\n";
          // THE LINES THAT USUALLY SAY WHAT WENT WRONG, for the form itself,
          // so that pressing Submit already sends something useful and the
          // file is only needed when more is asked for. The newest first
          // fill a budget a browser address can carry (GitHub's form is
          // opened from a link).
          {
            static const char* kTell[] = {"error", "fail", "warn", "could not", "can't", "cannot", "not found",
                                          "stall", "timeout", "timed out", "capture", "crash", "refused"};
            std::vector<std::string> picked;
            std::size_t budget = 2200;
            for (const std::string* logText : {&renderLog, &showLog, &crashLog}) {
              std::size_t end = logText->size();
              int fromThis = 0;
              while (end > 0 && budget > 0 && fromThis < 25) {
                const std::size_t start = logText->rfind('\n', end - 1);
                const std::size_t from = start == std::string::npos ? 0 : start + 1;
                std::string line = logText->substr(from, end - from);
                end = start == std::string::npos ? 0 : start;
                std::string lower = line;
                for (char& ch : lower) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                bool tells = false;
                for (const char* word : kTell) {
                  if (lower.find(word) != std::string::npos) { tells = true; break; }
                }
                if (!tells || line.empty()) continue;
                if (line.size() > 200) line = line.substr(0, 200) + "...";
                if (line.size() + 1 > budget) break;
                budget -= line.size() + 1;
                picked.push_back(line);
                ++fromThis;
              }
            }
            std::reverse(picked.begin(), picked.end());
            for (const std::string& line : picked) keyLines += line + "\n";
          }
          const std::string text = report.str();
          for (const fs::path& folder : {fs::u8path(deckboy::platform::desktopFolder()), state}) {
            if (folder.empty()) continue;
            const fs::path at = folder / fs::u8path(reportName);
            std::ofstream out(at, std::ios::binary);
            if (!out) continue;
            out.write(text.data(), static_cast<std::streamsize>(text.size()));
            if (out.good()) {
              reportPath = utf8OfPath(at);
              break;
            }
          }
        }
        const std::string body =
            "### What happened\n\n\n"
            "### Steps to reproduce\n\n\n"
            "### Expected behaviour\n\n\n"
            "---\n" +
            (reportPath.empty()
               ? std::string("Please attach deckboy-render.log and deckboy-show.log from the log folder below.\n")
               : "**Drag \"" + reportName + "\" into this box.** Deckboy saved it on your Desktop and showed it "
                 "in a window. It holds the information below and the end of Deckboy's logs; open it first "
                 "if you want to see what you are sharing.\n") +
            "\nDiagnostics (filled in automatically -- edit or remove anything you don't want to share):\n" +
            diagnostics +
            (keyLines.empty() ? std::string()
                              : "\nWhat Deckboy's logs say most recently (errors, warnings, captures):\n```\n" +
                                    keyLines + "```\n");
        const std::string url =
            "https://github.com/Utopian-Academy/Deckboy/issues/new?body=" + urlEncode(body);
        if (!reportPath.empty()) deckboy::platform::revealFileInFileManager(reportPath);
        if (deckboy::platform::openExternalUrl(url)) {
          triggerToast(reportPath.empty()
                         ? std::string("opened github.com in your browser -- nothing is sent "
                                       "until you submit the report there")
                         : deckboy::core::i18n::format("saved {1}: drag it into the report in your browser. "
                                                       "Nothing is sent until you submit it there",
                                                       {reportName}),
                       ToastKind::Help, kToastReadableMs);
        } else {
          triggerToast("couldn't open a browser -- please report at "
                       "github.com/Utopian-Academy/Deckboy/issues");
        }
      }
  }
