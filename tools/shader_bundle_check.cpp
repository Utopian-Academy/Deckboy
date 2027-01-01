// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine/isf_bundle_assets.hpp"
#include "engine/isf_project_assets.hpp"
#include "engine/isf.hpp"
#include "engine/matte_asset.hpp"
#include "core/show_file.hpp"
#include "core/fs.hpp"
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

namespace fs=dbfs;
namespace isf=deckboy::isf;
namespace assets=isf::project_assets;
namespace matte=deckboy::matte_wipe;
namespace show=deckboy::showfile;
static std::string read(const fs::path& p) {
  std::ifstream in(p,std::ios::binary);return {std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};
}
static bool write(const fs::path& p,const std::string& s) {
  std::ofstream out(p,std::ios::binary);out.write(s.data(),static_cast<std::streamsize>(s.size()));return bool(out);
}
static unsigned countAssets(const fs::path& p) {
  unsigned n=0;for(const auto& e:fs::directory_iterator(p)) {
    if(assets::detail::asciiFold(e.path().filename().generic_string()).rfind("deckboy-assets-",0)==0)++n;
  }return n;
}
static Cue pattern(const std::string& id,const std::string& path="pattern://smpte-bars") {
  Cue c;c.id=id;c.name=id;c.kind=CueKind::Pattern;c.path=path;return c;
}
static Project cues(std::vector<Cue> v) {Project p;p.decks.resize(1);p.decks[0].cues=std::move(v);return p;}
static bool sameImported(const isf::Shader& a,const isf::Shader& b) {
  if(a.glsl!=b.glsl||a.imported.size()!=b.imported.size())return false;
  for(std::size_t i=0;i<a.imported.size();++i) {
    const auto& x=a.imported[i];const auto& y=b.imported[i];
    if(x.name!=y.name||x.width!=y.width||x.height!=y.height||x.rgba!=y.rgba)return false;
  }return true;
}
int main(int argc,char** argv) {
  if(argc!=3) {std::cerr<<"usage: shader-bundle-check SCRATCH TRACKED_SHADER\n";return 2;}
  unsigned checks=0,failed=0,skips=0;
  auto expect=[&](bool ok,const char* what){++checks;failed+=!ok;std::cout<<(ok?"ok    ":"FAIL  ")<<what<<'\n';};
  auto stop=[&](bool ok,const char* what){expect(ok,what);return ok;};
  std::error_code ec;
  const auto base=fs::u8path(argv[1]),fixture=fs::u8path(argv[2]);
  fs::create_directories(base,ec);if(ec)return 2;
  fs::path root;
  for(unsigned i=0;i<1024;++i) {
    const auto candidate=base/("run-"+std::to_string(i));
    if(fs::create_directory(candidate,ec)&&!ec) {root=candidate;break;}
    if(ec&&ec!=std::errc::file_exists)return 2;ec.clear();
  }
  if(root.empty())return 2;
  const auto src=root/"source",dst=root/"bundle";
  fs::create_directories(src/"images",ec);if(ec)return 2;
  fs::create_directory(dst,ec);if(ec)return 2;
  auto copy=[&](const fs::path& a,const fs::path& b){return fs::copy_file(a,b,fs::copy_options::none,ec)&&!ec;};
  const auto png=fixture.parent_path()/"imported_texture.png",sentinel=fixture.parent_path()/"imported_sentinel.png";
  const auto mask=src/"mask.png",shader=src/"card.fs",sourceShow=src/"show.deckboy";
  if(!copy(png,mask)||!copy(png,src/"images/texture.png")||!copy(sentinel,src/"imported_sentinel.png"))return 2;
  std::string shaderText=read(fixture);
  const auto name=shaderText.find("imported_texture.png");
  if(name==std::string::npos)return 2;
  shaderText.replace(name,std::string("imported_texture.png").size(),"./images/texture.png");
  if(!write(shader,shaderText))return 2;
  // A pre-existing case-variant folder and sentinel must never be touched.
  fs::create_directory(dst/"Deckboy-Assets-1",ec);if(ec)return 2;
  if(!write(dst/"Deckboy-Assets-1/keep.txt","existing"))return 2;
  const auto target=dst/"portable.deckboy";
  Cue image=pattern("image");
  image.matteWipe.path="project://mask.png";image.cueTransitionStyle="matte";
  image.matteWipe.layout=matte::Layout::Fill;image.matteWipe.feather=.2;image.matteWipe.invert=true;
  image.matteProjectBinding=assets::bindMatte(image.matteWipe.path,sourceShow.string());
  image.matteAsset=matte::loadAsset(mask.string());
  if(!stop(image.matteAsset&&image.matteAsset->ok(),"prepare actual source matte PNG"))return 1;
  Cue imageAgain=image;imageAgain.id="image-again";
  Project source=cues({image,imageAgain});
  if(!show::save(sourceShow.string(),source))return 2;
  const auto originalBytes=read(sourceShow);
  std::string why;
  {
    Project clean=cues({pattern("ordinary")});
    assets::BundleStage empty(sourceShow.string(),target.string());
    expect(!assets::hasExternalShaderAssets(clean)&&empty.stage(clean,why)&&empty.groups()==0&&countAssets(dst)==1,"ordinary show has no new asset IO");
  }
  Project portable=source;
  {
    assets::BundleStage tx(sourceShow.string(),target.string());
    if(!stop(tx.stage(portable,why),"stage image bundle using real prepared asset")){std::cerr<<why<<'\n';return 1;}
    expect(tx.groups()==1&&tx.bytes()==read(mask).size(),"duplicate source deduplicated; exact encoded bytes");
    expect(portable.decks[0].cues[0].matteWipe.path==portable.decks[0].cues[1].matteWipe.path &&
           portable.decks[0].cues[0].matteWipe.path.rfind("project://deckboy-assets-2/",0)==0,
           "URI is portable, casefold collision skipped");
    expect(portable.decks[0].cues[0].matteProjectBinding&&portable.decks[0].cues[0].matteProjectBinding->ok()&&
           !portable.decks[0].cues[0].matteAsset,"rebased clone has destination binding, not stale runtime pixels");
    expect(show::save(target.string(),portable),"actual codec saves staged clone");
    tx.commit();
  }
  expect(read(sourceShow)==originalBytes&&source.decks[0].cues[0].matteWipe.path=="project://mask.png"&&source.decks[0].cues[0].matteAsset==image.matteAsset,"original show bytes/path/prepared asset unchanged");
  expect(read(dst/"Deckboy-Assets-1/keep.txt")=="existing","pre-existing directory and data preserved");
  {
    Project wrong=source;
    assets::BundleStage tx(sourceShow.string(),sourceShow.string());
    expect(!tx.stage(wrong,why)&&read(sourceShow)==originalBytes,"export to live show file refused");
  }
  const auto before=countAssets(dst);
  {
    Project wrong=source;
    wrong.decks[0].cues[0].matteAsset=matte::loadAsset((src/"images/texture.png").string());
    assets::BundleStage tx(sourceShow.string(),(dst/"wrong-prepared-path.deckboy").string());
    expect(!tx.stage(wrong,why)&&why.find("not prepared")!=std::string::npos&&countAssets(dst)==before,
           "identical pixels prepared from a different lexical file are refused");
  }
  {
    Project rollback=source;Cue missing=image;missing.id="missing";missing.matteWipe.path="project://absent.png";
    rollback.decks[0].cues.push_back(missing);
    const auto unchanged=show::serializedProject(rollback);
    assets::BundleStage tx(sourceShow.string(),(dst/"failed.deckboy").string());
    expect(!tx.stage(rollback,why)&&show::serializedProject(rollback)==unchanged&&countAssets(dst)==before&&!fs::exists(dst/"failed.deckboy"),"late missing asset rolls back staged files and leaves clone unchanged");
  }
  {
    Project rollback=source;
    assets::BundleStage tx(sourceShow.string(),(dst/"unsaved.deckboy").string());
    expect(tx.stage(rollback,why)&&countAssets(dst)==before+1,"successful stage owns a fresh directory before save");
    // Simulated caller failure: do not commit or publish. RAII cleans it.
  }
  expect(countAssets(dst)==before&&!fs::exists(dst/"unsaved.deckboy"),"abandoned staged transaction cleans only owned tree");
  // The pinned original image is still on-air-ready; a new disk file is
  // not allowed to silently replace that picture in a bundle.
  if(!fs::copy_file(sentinel,mask,fs::copy_options::overwrite_existing,ec)||ec)return 2;
  {
    Project stale=source;assets::BundleStage tx(sourceShow.string(),(dst/"stale.deckboy").string());
    expect(!tx.stage(stale,why)&&why.find("differs")!=std::string::npos&&countAssets(dst)==before,"changed static matte bytes refused until explicit reload");
  }
  if(!fs::copy_file(png,mask,fs::copy_options::overwrite_existing,ec)||ec)return 2;
  // Over-budget original file must fail before attempting allocation/decode.
  {
    std::ofstream large(mask,std::ios::binary|std::ios::trunc);
    large.seekp(16*1024*1024);large.put('x');large.close();
    Project stale=source;assets::BundleStage tx(sourceShow.string(),(dst/"oversize.deckboy").string());
    expect(!tx.stage(stale,why)&&countAssets(dst)==before,"oversize encoded matte refused and rolled back");
  }
  if(!fs::copy_file(png,mask,fs::copy_options::overwrite_existing,ec)||ec)return 2;
  // Distinct URI bindings in a copied or relocated project must not resolve
  // against another source context without rebinding.
  {
    const auto different=root/"different";fs::create_directory(different,ec);
    if(ec||!copy(png,different/"mask.png"))return 2;
    Project stale=source;
    assets::BundleStage tx((different/"show.deckboy").string(),(dst/"stale-uri.deckboy").string());
    expect(!tx.stage(stale,why)&&countAssets(dst)==before,"stale old-folder URI binding rejected even if filename exists");
  }
  // Portable-name edge: a full-name lowercase set used to miss a file /
  // directory prefix collision on a case-sensitive source filesystem.
  const auto clash=src/"clash";fs::create_directory(clash,ec);if(ec)return 2;
  if(!copy(png,clash/"A.png"))return 2;
  fs::create_directory(clash/"a.png",ec);
  if(!ec) {
    if(!copy(sentinel,clash/"a.png/inside.png"))return 2;
    auto code=std::string("/*{\"ISFVSN\":\"2\",\"IMPORTED\":{\"a\":{\"PATH\":\"A.png\"},\"b\":{\"PATH\":\"a.png/inside.png\"}}}*/\nvoid main(){gl_FragColor=IMG_NORM_PIXEL(a,isf_FragNormCoord)+IMG_NORM_PIXEL(b,isf_FragNormCoord);}");
    if(!write(clash/"clash.fs",code))return 2;
    expect(!assets::inspect((clash/"clash.fs").string()).ok(),"case-insensitive file/directory prefix collision refused");
  } else {++skips;std::cout<<"skip file/directory case collision cannot exist on this filesystem\n";ec.clear();}
  // Another ambiguous cross-platform case: directory casing differs even
  // when child filenames themselves do not collide.
  const auto dirCase=src/"dir-case";fs::create_directory(dirCase,ec);if(ec)return 2;
  fs::create_directory(dirCase/"Assets",ec);if(ec)return 2;
  bool second=fs::create_directory(dirCase/"assets",ec);
  if(second&&!ec) {
    if(!copy(png,dirCase/"Assets/one.png")||!copy(sentinel,dirCase/"assets/two.png"))return 2;
    auto code=std::string("/*{\"ISFVSN\":\"2\",\"IMPORTED\":{\"a\":{\"PATH\":\"Assets/one.png\"},\"b\":{\"PATH\":\"assets/two.png\"}}}*/\nvoid main(){gl_FragColor=IMG_NORM_PIXEL(a,isf_FragNormCoord)+IMG_NORM_PIXEL(b,isf_FragNormCoord);}");
    if(!write(dirCase/"clash.fs",code))return 2;
    expect(!assets::inspect((dirCase/"clash.fs").string()).ok(),"case-insensitive directory alias refused");
  } else {++skips;std::cout<<"skip two different directory cases cannot exist on this filesystem\n";ec.clear();}
  // Compiler OFF is an explicit refusal for shaders, not a false-green
  // portability certificate. Image-only bundling remains available.
  const auto shaderTarget=dst/"shader-portable.deckboy";
  Cue card=pattern("shader",isf::cuePathFor(shader.string()));
  Cue cardAgain=card;cardAgain.id="shader-again";
  if(!isf::compilerAvailable()) {
    auto p=cues({card});
    assets::BundleStage tx(sourceShow.string(),shaderTarget.string());
    expect(!tx.stage(p,why)&&countAssets(dst)==before,"compiler-off build refuses shader export rather than certify uncompiled code");
  } else {
    auto prepared=isf::loadShader(shader.string());
    if(!stop(prepared&&prepared->ok(),"compile authentic source shader and declared imports")) {std::cerr<<prepared->problem<<'\n';return 1;}
    // The same source is used by two ISF cues and an external matte.
    Cue field=pattern("shader-matte");field.cueTransitionStyle="matte";
    field.matteWipe.path=shader.string();field.matteAsset=matte::loadAsset(shader.string());
    if(!stop(field.matteAsset&&field.matteAsset->ok(),"prepare same shader as matte"))return 1;
    auto p=cues({card,cardAgain,field});
    {
      assets::BundleStage tx(sourceShow.string(),shaderTarget.string());
      if(!stop(tx.stage(p,why),"stage actual compiled shader with nested declared imports")) {std::cerr<<why<<'\n';return 1;}
      expect(tx.groups()==1&&p.decks[0].cues[0].path==p.decks[0].cues[1].path&&
             isf::pathFromCuePath(p.decks[0].cues[0].path)==p.decks[0].cues[2].matteWipe.path,"three references share one complete shader asset set");
      expect(show::save(shaderTarget.string(),p),"save bundled shader and matte URI through actual codec");tx.commit();
    }
    // Same shader file through two different lexical folders may have
    // different relative imports. Do not dedup just by canonical file.
    const auto shared=src/"shared.fs";
    const auto linkText=std::string("/*{\"ISFVSN\":\"2\",\"IMPORTED\":{\"tex\":{\"PATH\":\"tex.png\"}}}*/\nvoid main(){gl_FragColor=IMG_NORM_PIXEL(tex,isf_FragNormCoord);}");
    if(!write(shared,linkText))return 2;
    fs::create_directory(src/"one",ec);if(ec)return 2;
    fs::create_directory(src/"two",ec);if(ec)return 2;
    if(!copy(png,src/"one/tex.png")||!copy(sentinel,src/"two/tex.png"))return 2;
    fs::create_symlink(shared,src/"one/shared.fs",ec);
    if(!ec) {
      fs::create_symlink(shared,src/"two/shared.fs",ec);
      if(!ec) {
        auto aliases=cues({pattern("alias-one",isf::cuePathFor((src/"one/shared.fs").string())),
                           pattern("alias-two",isf::cuePathFor((src/"two/shared.fs").string()))});
        assets::BundleStage tx(sourceShow.string(),(dst/"aliases.deckboy").string());
        expect(tx.stage(aliases,why)&&tx.groups()==2&&aliases.decks[0].cues[0].path!=aliases.decks[0].cues[1].path,"symlink aliases in different asset folders not conflated");
        if(tx.groups()==2) {
          const auto& a=aliases.decks[0].cues[0];const auto& b=aliases.decks[0].cues[1];
          auto sa=assets::loadBoundShader(a.path,a.isfProjectBinding),sb=assets::loadBoundShader(b.path,b.isfProjectBinding);
          expect(sa&&sb&&sa->ok()&&sb->ok()&&sa->imported[0].rgba!=sb->imported[0].rgba,"each alias retains its own decoded texture");
        }
      } else {++skips;std::cout<<"skip second symlink not supported\n";ec.clear();}
    } else {++skips;std::cout<<"skip symlink not supported\n";ec.clear();}
    // Recompilation catches invalid GLSL, even with a structurally valid
    // header and stable file size. It cannot be certified by parser alone.
    const auto badShader=src/"bad.fs";
    if(!write(badShader,"/*{\"ISFVSN\":\"2\"}*/\nvoid main(){ gl_FragColor=not_a_declared_variable; }"))return 2;
    const auto count=countAssets(dst);
    auto invalid=cues({card,pattern("bad",isf::cuePathFor(badShader.string()))});
    {
      assets::BundleStage tx(sourceShow.string(),(dst/"invalid.deckboy").string());
      expect(!tx.stage(invalid,why)&&countAssets(dst)==count,"invalid shader compile after valid group rolls back all staged groups");
    }
    // Changing disk shader code/defaults after preparation must not change
    // the picture on the portable copy without a reload.
    if(!write(shader,shaderText+"\n// new body differs\n"))return 2;
    auto oldField=cues({field});
    {
      assets::BundleStage tx(sourceShow.string(),(dst/"stale-field.deckboy").string());
      expect(!tx.stage(oldField,why)&&countAssets(dst)==count,"changed prepared shader source refused");
    }
    if(!write(shader,shaderText))return 2;
    // Relocation after deleting the originals is verified below.
    const auto reopened=show::load(shaderTarget.string());
    expect(reopened.decks[0].cues[0].isfProjectBinding&&reopened.decks[0].cues[0].isfProjectBinding->ok()&&
           reopened.decks[0].cues[2].matteProjectBinding&&reopened.decks[0].cues[2].matteProjectBinding->ok(),"reopened shader and matte bind to staged folder");
  }
  // Carry the show to a new location with the original source tree gone.
  fs::remove_all(src,ec);if(ec)return 2;
  const auto moved=root/"relocated";
  fs::rename(dst,moved,ec);if(ec)return 2;
  auto re=show::load((moved/"portable.deckboy").string());
  const auto& cue=re.decks[0].cues[0];
  if(!stop(cue.matteProjectBinding&&cue.matteProjectBinding->ok(),"relocated matte URI binds only to new local bundle"))return 1;
  auto pixels=matte::loadAsset(cue.matteProjectBinding->path);
  expect(pixels&&pixels->ok()&&pixels->rgba==image.matteAsset->rgba&&cue.matteWipe.layout==image.matteWipe.layout&&
         cue.matteWipe.feather==image.matteWipe.feather&&cue.matteWipe.invert==image.matteWipe.invert,"relocated image pixels and settings exact after original deletion");
  if(isf::compilerAvailable()) {
    auto reShader=show::load((moved/"shader-portable.deckboy").string());
    const auto& c=reShader.decks[0].cues[0];
    auto sh=assets::loadBoundShader(c.path,c.isfProjectBinding);
    expect(sh&&sh->ok()&&sh->imported.size()==2,"relocated shader compiles with all declared images after original deletion");
    const auto& m=reShader.decks[0].cues[2];
    auto ma=matte::loadAsset(m.matteProjectBinding?m.matteProjectBinding->path:std::string());
    expect(ma&&ma->ok()&&ma->shader&&sameImported(*sh,*ma->shader),"relocated shader/matte decoded data and generated wrapper identical");
  }
  std::cout<<checks-failed<<'/'<<checks<<" shader/matte bundle checks passed; "<<skips<<" platform-conditional skips\n";
  return failed?1:0;
}
