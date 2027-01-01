// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine/matte_asset.hpp"
#include <cstdlib>
#include <iostream>
#include <memory>
#include <vector>
namespace matte=deckboy::matte_wipe;
static void require(bool v,const char* what) {if(!v){std::cerr<<what<<'\n';std::exit(1);}}
int main(int argc,char** argv){
  require(argc==2,"usage: matte-asset-check local RGBA PNG");
  auto initial=matte::loadAsset(argv[1]);
  require(initial->ok()&&!initial->rgba.empty()&&initial->width>0&&initial->height>0,"decode verified local image");
  require(initial->bytes==std::size_t(initial->width)*initial->height*4,"exact retained bytes");
  require(!matte::loadAsset(std::string(argv[1])+".absent")->ok(),"missing file refused");
  auto undo=std::vector<std::shared_ptr<const matte::Asset>>{initial};
  for(int i=1;i<16;++i){auto a=matte::loadAsset(argv[1]);require(a->ok(),"16 live assets admitted");undo.push_back(std::move(a));}
  auto rejected=matte::loadAsset(argv[1]);
  require(!rejected->ok()&&rejected->rgba.empty()&&!rejected->shader&&rejected->bytes==0,"17th live retained asset refused without pixels");
  undo.pop_back();
  auto next=matte::loadAsset(argv[1]);require(next->ok(),"released owner frees allocation budget");
  require(!matte::loadAsset(argv[1])->ok(),"active and undo retained allocations still bounded");
  std::cout<<"7/7 production matte asset lifetime and invalid-file checks passed\n";
}
