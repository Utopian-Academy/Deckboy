// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/show_file.hpp"
#include "core/matte_cue_identity.hpp"
#include "core/fs.hpp"
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

namespace fs=dbfs;
namespace matte=deckboy::matte_wipe;
namespace show=deckboy::showfile;
static std::string read(const fs::path& p) {
  std::ifstream in(p,std::ios::binary);
  return {std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};
}
static bool write(const fs::path& p,const std::string& s) {
  std::ofstream out(p,std::ios::binary);
  out.write(s.data(),static_cast<std::streamsize>(s.size()));return bool(out);
}
int main(int argc,char** argv) {
  if(argc!=3) {std::cerr<<"usage: matte-identity-check NEW_DIR PNG\n";return 2;}
  unsigned checks=0,failed=0;
  auto expect=[&](bool ok,const char* what) {
    ++checks;failed+=!ok;std::cout<<(ok?"ok    ":"FAIL  ")<<what<<'\n';
  };
  std::error_code ec;
  const auto base=fs::u8path(argv[1]),fixture=fs::u8path(argv[2]);
  fs::create_directories(base,ec);if(ec)return 2;
  fs::path root;
  for(unsigned n=0;n<1024;++n) {
    const auto candidate=base/("run-"+std::to_string(n));
    if(fs::create_directory(candidate,ec)&&!ec) {root=candidate;break;}
    if(ec&&ec!=std::errc::file_exists)return 2;
    ec.clear();
  }
  if(root.empty())return 2;
  const auto home=root/"home",other=root/"other";
  fs::create_directory(home,ec);if(ec)return 2;
  fs::create_directory(other,ec);if(ec)return 2;
  if(!fs::copy_file(fixture,home/"mask.png",fs::copy_options::none,ec)||ec)return 2;
  if(!fs::copy_file(fixture,other/"mask.png",fs::copy_options::none,ec)||ec)return 2;
  auto original=home/"show.deckboy";
  Project p;p.decks.resize(1);
  Cue a;a.id="matte-owner-A";a.path="pattern://smpte-bars";a.name="A";
  a.kind=CueKind::Pattern;a.cueTransitionStyle="matte";
  a.matteWipe.path="project://mask.png";a.matteWipe.layout=matte::Layout::Fill;
  a.matteWipe.feather=.125;a.matteWipe.invert=true;
  Cue b;b.id="matte-owner-B";b.path="pattern://smpte-bars";b.name="B";b.kind=CueKind::Pattern;
  p.decks[0].cues={a,b};
  if(!show::save(original.string(),p))return 2;
  const auto serialized=read(original);
  const std::string needle="cue_matte\tproject://mask.png\t2\t0.125\t1";
  auto row=serialized.find(needle);
  if(row==std::string::npos) {std::cerr<<"fixture missing matte record\n";return 2;}
  const auto lineEnd=serialized.find('\n',row);
  expect(lineEnd!=std::string::npos && serialized.substr(row,lineEnd-row)==needle+"\tmatte-owner-A","new matte row records exact cue owner");
  auto loaded=show::load(original.string());
  if(loaded.decks.empty()||loaded.decks[0].cues.size()!=2)return 2;
  auto& first=loaded.decks[0].cues[0];
  const auto canonicalMask=fs::canonical(home/"mask.png",ec);
  if(ec)return 2;
  expect(first.matteProjectBinding && first.matteProjectBinding->ok() &&
         first.matteProjectBinding->path==canonicalMask.string(),"load binds relative matte to actual project folder");
  expect(show::save((home/"same-folder.deckboy").string(),loaded),"same-folder save preserves bound matte");
  expect(!show::save((other/"wrong.deckboy").string(),loaded) && !fs::exists(other/"wrong.deckboy"),"cross-folder save rejects existing same-named different asset");
  // Malformed cue with empty path is ignored by actual loader. Its extra row
  // must not attach to the last valid cue. This reproduced the prior defect.
  auto malformed=serialized;
  malformed.insert(lineEnd+1,"cue\t\ncue_matte\trogue.png\t0\t0.5\t0\n");
  if(!write(home/"malformed.deckboy",malformed))return 2;
  auto bad=show::load((home/"malformed.deckboy").string());
  expect(bad.decks[0].cues.size()==2 && bad.decks[0].cues[0].matteWipe.path==a.matteWipe.path &&
         bad.decks[0].cues[0].matteWipe.feather==a.matteWipe.feather,"skipped malformed cue cannot steal previous cue's matte");
  auto wrongOwner=serialized;
  wrongOwner.insert(lineEnd+1,"cue_matte\trogue.png\t0\t0.5\t0\tmatte-owner-B\n");
  if(!write(home/"wrong-owner.deckboy",wrongOwner))return 2;
  auto owner=show::load((home/"wrong-owner.deckboy").string());
  expect(owner.decks[0].cues[0].matteWipe.path==a.matteWipe.path && owner.decks[0].cues[1].matteWipe.path.empty(),"reordered keyed matte record cannot mutate wrong cue");
  auto shortRow=serialized;
  shortRow.insert(lineEnd+1,"cue_matte\trogue.png\n");
  if(!write(home/"short.deckboy",shortRow))return 2;
  auto shortLoaded=show::load((home/"short.deckboy").string());
  expect(shortLoaded.decks[0].cues[0].matteWipe.path==a.matteWipe.path,"truncated matte row refused without clearing a valid matte");
  for(const auto& invalid:std::vector<std::pair<std::string,const char*>>{
          {"0\t0.1junk\t1","non-numeric suffix refused atomically"},
          {"0\tnan\t1","nonfinite feather refused atomically"},
          {"9\t0.2\t1","unknown layout refused atomically"},
          {"0\t0.2\tmaybe","unknown polarity refused atomically"},
          {"0\t0.6\t1","out-of-range feather refused atomically"}}) {
    auto damaged=serialized;
    damaged.insert(lineEnd+1,"cue_matte\trogue.png\t"+invalid.first+"\tmatte-owner-A\n");
    if(!write(home/"invalid-fields.deckboy",damaged))return 2;
    auto result=show::load((home/"invalid-fields.deckboy").string());
    expect(result.decks[0].cues[0].matteWipe.path==a.matteWipe.path &&
           result.decks[0].cues[0].matteWipe.feather==a.matteWipe.feather &&
           result.decks[0].cues[0].matteWipe.layout==a.matteWipe.layout &&
           result.decks[0].cues[0].matteWipe.invert,invalid.second);
  }
  auto legacy=serialized;legacy.replace(row,lineEnd-row,needle);
  if(!write(home/"legacy.deckboy",legacy))return 2;
  auto old=show::load((home/"legacy.deckboy").string());
  expect(old.decks[0].cues[0].matteWipe.path==a.matteWipe.path && old.decks[0].cues[0].matteWipe.invert,"legacy adjacent five-field matte still accepted");
  // Clipboard helper uses actual prepared pixels, never the new show's
  // file at a coincidentally identical URI.
  first.matteAsset=matte::loadAsset((home/"mask.png").string());
  expect(first.matteAsset&&first.matteAsset->ok(),"actual local matte preflight");
  expect(matte::canPasteCueMatte(first,original.string()),"same project clipboard allowed");
  namespace paths=deckboy::isf::project_assets;
  expect(paths::sameLocalAssetPath((home/"mask.png").generic_string(),canonicalMask.string()),
         "alternate separator spelling identifies same actual file");
  Cue alternate=first;
  alternate.matteAsset=matte::loadAsset((home/"mask.png").generic_string());
  expect(matte::canPasteCueMatte(alternate,original.string()),"same project clipboard accepts native versus generic separators");
  const auto relativeMask=fs::relative(home/"mask.png",fs::current_path(ec),ec);
  if(ec || relativeMask.empty())return 2;
  alternate.matteAsset=matte::loadAsset(relativeMask.string());
  expect(matte::canPasteCueMatte(alternate,original.string()),"same project clipboard accepts actual relative file spelling");
  const auto caseMask=home/"MASK.PNG";
  const bool caseAlias=fs::equivalent(caseMask,canonicalMask,ec)&&!ec;
  ec.clear();
  expect(paths::sameLocalAssetPath(caseMask.string(),canonicalMask.string())==caseAlias,
         "case spelling follows actual filesystem identity, not string folding alone");
  if(caseAlias) {
    alternate.matteAsset=matte::loadAsset(caseMask.string());
    expect(matte::canPasteCueMatte(alternate,original.string()),"same project clipboard accepts real case alias");
  } else {
    alternate.matteAsset=matte::loadAsset(caseMask.string());
    expect(!matte::canPasteCueMatte(alternate,original.string()),"case-distinct or absent file cannot be substituted");
  }
  expect(!paths::sameLocalAssetPath((other/"mask.png").string(),canonicalMask.string()),"same name in another folder is not the prepared file");

  expect(!matte::canPasteCueMatte(first,(other/"show.deckboy").string()),"new show with same URI rejects stale old-project clipboard");
  Cue target=b;
  matte::copyCueMatte(target,first);
  expect(target.id==b.id && target.matteWipe.path==first.matteWipe.path &&
         target.matteWipe.layout==first.matteWipe.layout && target.matteWipe.feather==first.matteWipe.feather &&
         target.matteAsset==first.matteAsset && target.matteProjectBinding==first.matteProjectBinding,"paste copies complete immutable matte settings without changing target identity");
  Cue defaults;
  matte::copyCueMatte(target,defaults);
  expect(target.id==b.id && target.matteWipe.path.empty() && !target.matteAsset && !target.matteProjectBinding &&
         target.matteWipe.layout==matte::Layout::Fit && target.matteWipe.feather==.08 && !target.matteWipe.invert,"reset clears external asset and binding");
  Cue stale=first;stale.matteWipe.path="project://other.png";
  expect(!matte::canPasteCueMatte(stale,original.string()),"mismatched serialized URI cannot reuse prepared pixels");
  Cue absolute=first;absolute.matteWipe.path=first.matteAsset->path;absolute.matteProjectBinding.reset();
  expect(matte::canPasteCueMatte(absolute,(other/"show.deckboy").string()),"explicit absolute asset may be copied across shows");
  absolute.matteWipe.path=(other/"mask.png").string();
  expect(!matte::canPasteCueMatte(absolute,(other/"show.deckboy").string()),"absolute asset pointer mismatch refused");
  std::cout<<checks-failed<<'/'<<checks<<" matte identity checks passed\n";
  return failed?1:0;
}
