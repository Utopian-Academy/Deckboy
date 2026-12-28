// SPDX-License-Identifier: GPL-3.0-or-later
// Matte transition cue controls and local asset preparation. Part of App.

  // The draw helpers localize this literal when they paint it. This marker
  // also makes variable/ternary labels visible to the catalogue scanner,
  // without translating a second time (including cypher languages).
  static constexpr const char* uiCatalogueKey(const char* key) {return key;}

  static const char* matteLayoutName(deckboy::matte_wipe::Layout layout) {
    using L=deckboy::matte_wipe::Layout;
    return layout==L::Stretch?"stretch":layout==L::Fill?"fill":"fit";
  }

  // Resolve only local file paths, never a network address. Explicit
  // project-relative names share ISF's validated portable URI reader.
  std::string matteFilePath(const std::string& path) const {
    if(path.empty()) return {};
    if(path.rfind("project://",0)==0) {
      const auto r=deckboy::isf::project_assets::resolve(deckboy::isf::cuePathFor(path),currentProjectFile_.string());
      return r.ok()?r.path:std::string();
    }
    if(path.find("://")!=std::string::npos || path.find('\0')!=std::string::npos) return {};
    try {std::error_code ec;const auto p=fs::absolute(fs::u8path(path),ec);return ec?std::string():p.string();}
    catch(const std::exception&) {return {};}
  }

  static std::shared_ptr<const deckboy::matte_wipe::Asset> matteFailure(const std::string& path,const std::string& why) {
    auto a=std::make_shared<deckboy::matte_wipe::Asset>();a->path=path;a->problem=why;return a;
  }
  static constexpr std::size_t kMatteAssetBudget=64u*1024u*1024u;
  static constexpr std::size_t kMatteAssetCount=16;
  using MatteAsset = deckboy::matte_wipe::Asset;

  void prepareMatteAssetsForShow() {
    std::map<std::string,std::shared_ptr<const MatteAsset>> prepared;
    std::size_t bytes=0;
    for(auto& deck:project_.decks) for(auto& cue:deck.cues) {
      cue.matteProjectBinding=deckboy::isf::project_assets::bindMatte(cue.matteWipe.path,currentProjectFile_.string());
      if(cue.matteWipe.path.empty()) {cue.matteAsset.reset();continue;}
      const auto path=cue.matteProjectBinding ? (cue.matteProjectBinding->ok()?cue.matteProjectBinding->path:std::string())
                                              : matteFilePath(cue.matteWipe.path);
      if(path.empty()) {cue.matteAsset=matteFailure(cue.matteWipe.path,uiCatalogueKey("matte path cannot be resolved"));continue;}
      if(auto it=prepared.find(path);it!=prepared.end()) {cue.matteAsset=it->second;continue;}
      if(prepared.size()>=kMatteAssetCount) {cue.matteAsset=matteFailure(path,uiCatalogueKey("matte asset count budget exceeded"));continue;}
      auto a=cue.matteAsset && cue.matteAsset->ok() && cue.matteAsset->path==path
        ? cue.matteAsset : deckboy::matte_wipe::loadAsset(path);
      if(a->ok() && a->bytes>kMatteAssetBudget-bytes) a=matteFailure(path,"matte asset memory budget exceeded");
      if(a->ok()) bytes+=a->bytes;
      prepared.emplace(path,a);cue.matteAsset=std::move(a);
    }
  }

  bool selectMatteFile(const std::string& file,std::string& why) {
    Cue* cue=selectedCueMutable();
    if(!cue) {why="select an incoming cue first";return false;}
    const auto path=matteFilePath(file);
    if(path.empty()) {why="matte file path cannot be resolved";return false;}
    const auto a=deckboy::matte_wipe::loadAsset(path);
    if(!a->ok()) {why=a->problem;return false;}
    // Count exact active prepared allocations in this show (deduplicated
    // shared pointers); the selected cue's old asset may be replaced.
    std::set<const MatteAsset*> seen;
    std::size_t bytes=a->bytes;
    for(const auto& deck:project_.decks) for(const auto& c:deck.cues) {
      if(&c==cue || !c.matteAsset || !c.matteAsset->ok()) continue;
      if(seen.insert(c.matteAsset.get()).second) {
        if(c.matteAsset->bytes>kMatteAssetBudget-std::min(bytes,kMatteAssetBudget)) {
          why="matte asset memory budget exceeded";return false;
        }
        bytes+=c.matteAsset->bytes;
      }
    }
    if(bytes>kMatteAssetBudget || seen.size()>=kMatteAssetCount) {why="matte asset budget exceeded";return false;}
    pushUndoSnapshot();
    cue->matteWipe.path=file.rfind("project://",0)==0?file:path;
    cue->matteAsset=a;
    cue->matteProjectBinding=deckboy::isf::project_assets::bindMatte(cue->matteWipe.path,currentProjectFile_.string());
    cue->cueTransitionStyle="matte";markProjectDirty();
    return true;
  }

  bool handleMatteQuickAction(QuickAction action) {
    using L=deckboy::matte_wipe::Layout;
    switch(action) {
      case QuickAction::MatteLoad:
      case QuickAction::MatteBuiltin:
      case QuickAction::MatteInvert:
      case QuickAction::MatteLayout:
      case QuickAction::MatteFeatherDec:
      case QuickAction::MatteFeatherInc:
        break;
      default: return false;
    }
    Cue* cue=selectedCueMutable();if(!cue)return true;
    if(action==QuickAction::MatteLoad) {
      static const std::vector<SDL_DialogFileFilter> filters={{uiCatalogueKey("Luminance matte"),"png;jpg;jpeg;fs;frag;glsl"},{uiCatalogueKey("All files"),"*"}};
      // Selection may change while the dialog is open; don't modify another cue.
      const std::string id=cue->id;
      showOpenFileDialog(filters,false,[this,id](std::vector<std::string> files){
        if(files.empty() || !selectedCuePtr() || selectedCuePtr()->id!=id) return;
        std::string why;
        if(!selectMatteFile(files.front(),why))
          triggerToastTranslated(deckboy::core::i18n::format("matte: {1}",{deckboy::core::i18n::translate(why)}),
                                 ToastKind::Warning,kToastReadableMs);
      },true);
      return true;
    }
    pushUndoSnapshot();
    if(action==QuickAction::MatteBuiltin) {cue->matteWipe.path.clear();cue->matteAsset.reset();cue->matteProjectBinding.reset();}
    else if(action==QuickAction::MatteInvert) cue->matteWipe.invert=!cue->matteWipe.invert;
    else if(action==QuickAction::MatteLayout)
      cue->matteWipe.layout=static_cast<L>((static_cast<int>(cue->matteWipe.layout)+1)%3);
    else cue->matteWipe.feather=std::clamp(cue->matteWipe.feather+(action==QuickAction::MatteFeatherInc?0.01:-0.01),0.0,0.5);
    cue->cueTransitionStyle="matte";markProjectDirty();return true;
  }

  void handleMatteCommand(const std::vector<std::string>& parts) {
    using L=deckboy::matte_wipe::Layout;
    Cue* cue=selectedCueMutable();if(!cue){failRemoteCommand("matte: select an incoming cue first");return;}
    const std::string sub=parts.size()>1?toUpper(parts[1]):"STATUS";
    if(sub=="STATUS") {
      remoteCommandDetail_="source="+(cue->matteWipe.path.empty()?std::string("animated built-in"):cue->matteWipe.path)+
          " layout="+matteLayoutName(cue->matteWipe.layout)+" feather="+std::to_string(cue->matteWipe.feather)+
          " invert="+(cue->matteWipe.invert?"on":"off");
      if(!cue->matteWipe.path.empty()) remoteCommandDetail_+=cue->matteAsset&&cue->matteAsset->ok()?" ready":
          " unavailable="+(cue->matteAsset?cue->matteAsset->problem:std::string("not prepared"));
      return;
    }
    if(sub=="LOAD" && parts.size()>=3) {
      std::string why;if(!selectMatteFile(joinParts(parts,2),why)) {
        remoteCommandError_="matte: "+why; // machine response stays canonical English
        triggerToastTranslated(deckboy::core::i18n::format("matte: {1}",{deckboy::core::i18n::translate(why)}),
                               ToastKind::Warning,kToastReadableMs);
      }
      else remoteCommandDetail_="matte prepared";
      return;
    }
    if(sub=="BUILTIN" && parts.size()==2) {handleMatteQuickAction(QuickAction::MatteBuiltin);return;}
    if(parts.size()!=3) {failRemoteCommand("MATTE STATUS|BUILTIN|LOAD <local file>|FEATHER 0..0.5|LAYOUT FIT/FILL/STRETCH|INVERT ON/OFF");return;}
    if(sub=="FEATHER") {
      char* end=nullptr;double v=deckboy::core::utils::finiteStrtod(parts[2].c_str(),&end);
      if(end==parts[2].c_str()||*end||!std::isfinite(v)||v<0||v>0.5) {failRemoteCommand("matte feather: 0..0.5");return;}
      pushUndoSnapshot();cue->matteWipe.feather=v;
    } else if(sub=="LAYOUT") {
      const auto v=toUpper(parts[2]);
      if(v!="FIT"&&v!="FILL"&&v!="STRETCH"){failRemoteCommand("matte layout: FIT, FILL or STRETCH");return;}
      pushUndoSnapshot();cue->matteWipe.layout=v=="FIT"?L::Fit:v=="FILL"?L::Fill:L::Stretch;
    } else if(sub=="INVERT") {
      const auto v=toUpper(parts[2]);
      if(v!="ON"&&v!="OFF"){failRemoteCommand("matte invert: ON or OFF");return;}
      pushUndoSnapshot();cue->matteWipe.invert=v=="ON";
    } else {failRemoteCommand("unknown MATTE command");return;}
    cue->cueTransitionStyle="matte";markProjectDirty();
  }
