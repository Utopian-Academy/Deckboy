// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#include "isf_bundle_assets.hpp"
#include "isf_project_assets.hpp"
#include "isf.hpp"
#include "matte_asset.hpp"
#include "core/types.hpp"
#include "core/pattern_helpers.hpp"
#include <algorithm>
#include <fstream>
#include <map>
#include <set>
#include <vector>

namespace deckboy::isf::project_assets {
namespace fs=dbfs;
namespace {
constexpr std::size_t kShaderBytes=1024u*1024u;
constexpr std::size_t kImageBytes=16u*1024u*1024u;
constexpr std::size_t kExportBytes=128u*1024u*1024u;
constexpr std::size_t kDecodedBytes=128u*1024u*1024u;
constexpr unsigned kGroups=64;

bool shaderCue(const Cue& c) { return c.kind==CueKind::Pattern && normalizePatternTypeId(c.path)=="isf"; }
bool external(const Cue& c) {return shaderCue(c)||!c.matteWipe.path.empty();}
fs::path canonicalParent(const fs::path& p,std::error_code& ec) {
  const auto parent=p.parent_path();
  return fs::canonical(parent.empty()?fs::path("."):parent,ec);
}
bool localName(const std::string& path) {
  return !path.empty() && path.find("://")==std::string::npos && path.find('\0')==std::string::npos &&
         path.rfind("file:",0)!=0 && path.rfind("data:",0)!=0;
}
bool copyBounded(const fs::path& source,const fs::path& dest,std::size_t limit,
                 std::size_t& total,std::string& why) {
  std::error_code ec;
  if(!fs::is_regular_file(source,ec)||ec) {why="asset is not a regular file";return false;}
  const auto n=fs::file_size(source,ec);
  if(ec||n==0||n>limit||n>kExportBytes-total) {why="shader/matte bundle byte budget exceeded or file unreadable";return false;}
  std::ifstream in(source,std::ios::binary);
  if(!in) {why="asset could not be read";return false;}
  std::vector<char> data(static_cast<std::size_t>(n)+1);
  in.read(data.data(),static_cast<std::streamsize>(data.size()));
  if(in.bad()||static_cast<std::uintmax_t>(in.gcount())!=n) {why="asset changed while reading";return false;}
  // Destination lives under a newly-created private tree. Never copy over
  // another file, including an existing dangling symlink.
  const auto destStatus=fs::symlink_status(dest,ec);
  if(destStatus.type()!=fs::file_type::not_found || (ec&&ec!=std::errc::no_such_file_or_directory)) {
    why="asset destination collision";return false;
  }
  ec.clear();
  fs::create_directories(dest.parent_path(),ec);
  if(ec) {why="could not create asset folder";return false;}
  std::ofstream out(dest,std::ios::binary);
  if(!out) {why="could not create staged asset";return false;}
  out.write(data.data(),static_cast<std::streamsize>(n));
  out.close();
  if(!out) {why="staged asset write failed";return false;}
  total+=static_cast<std::size_t>(n);
  return true;
}
std::shared_ptr<const Shader> compileStaged(const fs::path& staged,std::string& why) {
  std::error_code ec;const auto n=fs::file_size(staged,ec);
  if(ec||n==0||n>kShaderBytes) {why="staged shader source exceeds limit";return {};}
  std::ifstream in(staged,std::ios::binary);if(!in) {why="cannot read staged shader";return {};}
  std::string text(static_cast<std::size_t>(n)+1,'\0');
  in.read(text.data(),static_cast<std::streamsize>(text.size()));
  if(in.bad()||static_cast<std::uintmax_t>(in.gcount())!=n) {why="staged shader changed while reading";return {};}
  text.resize(static_cast<std::size_t>(n));
  auto shader=parseShader(text,staged.string());
  // Do not touch the live shader cache at all: a staging folder name may be
  // reused after rollback, and even an off-air export must not evict the
  // operator's warmed live programs.
  if(!shader->problem.empty()||!compileShader(*shader)||!loadImportedImages(*shader)||!shader->ok()) {
    why=shader->problem.empty()?"staged shader could not compile":shader->problem;return {};
  }
  return shader;
}
bool sameImage(const matte_wipe::Asset& original,const fs::path& staged) {
  Shader s;s.path=(staged.parent_path()/".matte-source.fs").string();
  ImportedImage image;image.name="matte";image.relativePath=staged.filename().generic_string();
  s.imported.push_back(std::move(image));
  if(!loadImportedImages(s)) {return false;}
  const auto& im=s.imported[0];
  if(im.width!=original.width||im.height!=original.height||im.rgba.size()!=original.rgba.size()) {return false;}
  const auto row=static_cast<std::size_t>(im.width)*4;
  for(int y=0;y<im.height;++y) {
    if(!std::equal(original.rgba.begin()+static_cast<std::size_t>(y)*row,
                   original.rgba.begin()+static_cast<std::size_t>(y+1)*row,
                   im.rgba.begin()+static_cast<std::size_t>(im.height-1-y)*row)) {return false;}
  }
  return true;
}
bool sameShader(const Shader& a,const Shader& b) {
  if(a.glsl!=b.glsl||a.audioFftWidth!=b.audioFftWidth||a.audioFftName!=b.audioFftName||
     a.imported.size()!=b.imported.size()) {return false;}
  std::vector<float> va,vb;defaultsFor(a,va);defaultsFor(b,vb);
  if(va!=vb) {return false;}
  for(std::size_t i=0;i<a.imported.size();++i) {
    const auto& x=a.imported[i];const auto& y=b.imported[i];
    if(x.name!=y.name||x.relativePath!=y.relativePath||x.width!=y.width||x.height!=y.height||x.rgba!=y.rgba) {return false;}
  }
  return true;
}
struct Staged {
  std::string uri; // raw project:// URI, shared by both shader and matte
  fs::path physical;
  std::shared_ptr<const Shader> shader;
  std::set<const matte_wipe::Asset*> matched;
};
struct Change {
  Cue* cue=nullptr;
  bool matte=false;
  std::string path;
  std::shared_ptr<const Resolution> binding;
};
}

bool hasExternalShaderAssets(const Project& p) {
  for(const auto& d:p.decks) {for(const auto& c:d.cues) {if(external(c)) {return true;}}}
  for(const auto& c:p.trackerSteps) {if(external(c)) {return true;}}
  return false;
}
BundleStage::BundleStage(std::string source,std::string destination)
  :sourceProject_(std::move(source)),destinationProject_(std::move(destination)) {}
BundleStage::~BundleStage() {rollback();}
void BundleStage::rollback() noexcept {
  if(!committed_&&!ownedDirectory_.empty()) {
    try {std::error_code ec;fs::remove_all(ownedDirectory_,ec);} catch(const std::exception&) {}
    ownedDirectory_.clear();
  }
}
bool BundleStage::stage(Project& project,std::string& why) {
  if(attempted_) {why="bundle asset stage already used";return false;}
  attempted_=true;
  if(!hasExternalShaderAssets(project)) {return true;}
  auto fail=[&](const std::string& problem) {
    why=problem;rollback();return false;
  };
  try {
    std::error_code ec;
    const auto destination=fs::u8path(destinationProject_);
    const auto parent=canonicalParent(destination,ec);
    if(ec||destination.filename().empty()) {return fail("bundle destination folder is unavailable");}
    if(!sourceProject_.empty()) {
      const auto current=fs::u8path(sourceProject_);
      const auto currentParent=canonicalParent(current,ec);
      if(!ec && currentParent==parent && current.filename()==destination.filename()) {
        return fail("bundle destination is the live show");
      }
      ec.clear();
      if(fs::equivalent(current,destination,ec)&&!ec) {return fail("bundle destination is the live show");}
      ec.clear();
    }
    // Reserve a portable name by ASCII folding the sibling names; never
    // alias a pre-existing Windows/macOS path when exported from Linux.
    std::set<std::string> used;
    unsigned scanned=0;
    for(fs::directory_iterator it(parent,ec),end;!ec&&it!=end;it.increment(ec)) {
      if(++scanned>4096) {return fail("bundle destination has too many sibling entries");}
      used.insert(detail::asciiFold(it->path().filename().generic_string()));
    }
    if(ec) {return fail("cannot inspect bundle destination folder");}
    for(unsigned n=1;n<=256;++n) {
      const auto name="deckboy-assets-"+std::to_string(n);
      if(used.count(name)) {continue;}
      const auto candidate=parent/name;
      if(fs::create_directory(candidate,ec)&&!ec) {ownedDirectory_=candidate;break;}
      if(ec && ec!=std::errc::file_exists) {return fail("could not reserve bundle asset directory");}
      ec.clear();
    }
    if(ownedDirectory_.empty()) {return fail("no unused bundle asset directory");}

    std::map<std::string,Staged> staged;
    std::size_t decodedBytes=0;
    std::vector<Change> changes;
    auto item=[&](Cue& cue,bool matte)->bool {
      const std::string raw=matte?cue.matteWipe.path:pathFromCuePath(cue.path);
      const std::string request=matte?cuePathFor(raw):cue.path;
      const auto bound=resolve(request,sourceProject_);
      if(!bound.ok()||!localName(bound.path)) {why="shader or matte asset path cannot be resolved";return false;}
      const auto lexical=fs::absolute(fs::u8path(bound.path),ec);
      if(ec) {why="asset path cannot be made absolute";return false;}
      const auto sourceParent=canonicalParent(lexical,ec);
      if(ec) {why="asset folder unavailable";return false;}
      // Important: the same canonical shader file can be linked into
      // different lexical folders containing different relative imports.
      const auto identity=sourceParent/lexical.filename();
      const auto& previousBinding=matte?cue.matteProjectBinding:cue.isfProjectBinding;
      if(bound.projectRelative && previousBinding && (!previousBinding->ok()||
         previousBinding->cuePath!=request || previousBinding->projectFolder!=bound.projectFolder ||
         previousBinding->path!=bound.path)) {
        why="asset belongs to another project or has a stale URI binding";return false;
      }
      const auto prepared=matte?cue.matteAsset:nullptr;
      if(matte&&(!prepared||!prepared->ok()||!sameLocalAssetPath(prepared->path,lexical.string()))) {
        why="matte is not prepared for this source; reload before bundling";return false;
      }
      const bool shader=!matte||bool(prepared->shader);
      const std::string key=(shader?"shader:":"image:")+identity.string();
      auto it=staged.find(key);
      if(it==staged.end()) {
        if(groups_>=kGroups) {why="shader/matte bundle asset count budget exceeded";return false;}
        const auto group=ownedDirectory_/("asset-"+std::to_string(groups_+1));
        if(!fs::create_directory(group,ec)||ec) {why="could not reserve asset group";return false;}
        Staged made;
        if(shader) {
          const auto manifest=inspect(lexical.string());
          if(!manifest.ok()) {why=manifest.problem;return false;}
          for(std::size_t i=0;i<manifest.files.size();++i) {
            const auto& f=manifest.files[i];
            if(!copyBounded(fs::u8path(f.source),group/fs::u8path(f.relative),i==0?kShaderBytes:kImageBytes,bytes_,why)) {return false;}
          }
          made.physical=group/fs::u8path(manifest.files[0].relative);
          const auto copied=inspect(made.physical.string());
          if(!copied.ok()||copied.files.size()!=manifest.files.size()) {why="staged shader/import manifest differs";return false;}
          for(std::size_t i=0;i<copied.files.size();++i) {
            if(copied.files[i].relative!=manifest.files[i].relative) {why="staged shader imports changed";return false;}
          }
          // Compile the unique staged source, not the mutable source cache.
          made.shader=compileStaged(made.physical,why);
          if(!made.shader) {return false;}
          const auto& sh=*made.shader;
          std::size_t retained=sh.spirv.size()*sizeof(std::uint32_t)+sh.glsl.size()+sh.hlsl.size()+sh.msl.size()+sh.dxil.size();
          for(const auto& image:sh.imported) {retained+=image.rgba.size();}
          if(retained>kDecodedBytes-decodedBytes) {why="shader bundle decoded asset budget exceeded";return false;}
          decodedBytes+=retained;
        } else {
          auto filename=lexical.filename().generic_string();
          if(!detail::relativeName(filename)) {why="matte filename is not portable";return false;}
          made.physical=group/fs::u8path(filename);
          if(!copyBounded(lexical,made.physical,kImageBytes,bytes_,why)) {return false;}
        }
        // group paths are produced by us, not by a user-controlled URI.
        const auto relative=(ownedDirectory_.filename()/group.filename()/made.physical.filename()).generic_string();
        const auto token=cuePathForProjectAsset(relative);
        if(token.empty()) {why="staged asset URI is not portable";return false;}
        made.uri=pathFromCuePath(token);
        it=staged.emplace(key,std::move(made)).first;++groups_;
      }
      auto& asset=it->second;
      if(matte&&!asset.matched.count(prepared.get())) {
        // A matte on air owns immutable pixels/defaults. If the original
        // disk file has changed, exporting it would change the show on its
        // next machine; refuse rather than substitute.
        const bool same=shader?(asset.shader&&sameShader(*prepared->shader,*asset.shader)):
                               sameImage(*prepared,asset.physical);
        if(!same) {why="prepared matte differs from disk; reload before bundling";return false;}
        asset.matched.insert(prepared.get());
      }
      const auto newRequest=cuePathFor(asset.uri);
      auto binding=std::make_shared<const Resolution>(resolve(newRequest,destinationProject_));
      if(!binding->ok()) {why="staged asset failed destination binding";return false;}
      changes.push_back({&cue,matte,matte?asset.uri:newRequest,std::move(binding)});
      return true;
    };
    auto stageCue=[&](Cue& c) {
      if(shaderCue(c)&&!item(c,false)) {return false;}
      if(!c.matteWipe.path.empty()&&!item(c,true)) {return false;}
      return true;
    };
    for(auto& d:project.decks) {for(auto& c:d.cues) {if(!stageCue(c)) {return fail(why);}}}
    for(auto& c:project.trackerSteps) {if(!stageCue(c)) {return fail(why);}}
    // All sources and snapshots passed, now update only the caller's clone.
    for(auto& change:changes) {
      if(change.matte) {
        change.cue->matteWipe.path=std::move(change.path);
        change.cue->matteProjectBinding=std::move(change.binding);
        change.cue->matteAsset.reset(); // clone never plays; reopen prepares bundled bytes
      } else {
        change.cue->path=std::move(change.path);
        change.cue->isfProjectBinding=std::move(change.binding);
      }
    }
    return true;
  } catch(const std::exception&) {return fail("could not stage shader/matte bundle assets");}
}
} // namespace deckboy::isf::project_assets
