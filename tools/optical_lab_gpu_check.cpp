// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine/optical_lab_gpu.hpp"
#include <cstring>
#include <cstdlib>
#include <iostream>
#include <fstream>
#include <spirv_hlsl.hpp>
#include <set>
#include <string>

using namespace deckboy;
void require(bool ok, const char* why) {
  if (!ok) { std::cerr << "FAIL: " << why << '\n'; std::exit(1); }
}
int main(int argc, char** argv) {
  // Real glslang/SPIRV-Cross, not a shader-source text check.
  const auto shader = optical::compileGpuShader();
  if (!shader->ok()) std::cerr << shader->problem << '\n';
  require(shader->ok(), "built-in optical shader compiles");
  require(shader->id == optical::gpuShaderId, "reserved ID");
  require(!shader->spirv.empty() && shader->spirv[0] == 0x07230203u, "Vulkan SPIR-V");
  require(shader->hlsl.find("RWTexture2D") != std::string::npos, "Direct3D 11 HLSL");
  require(shader->msl.find("kernel") != std::string::npos, "Metal MSL");
  const std::array<const char*,9> names {"optMode","optPhaseA","optPhaseB","optAnalyser",
       "optFrequency","optThickness","optWavelength","optBrightness","optMono"};
  require(shader->inputs.size() == names.size(), "input count");
  std::set<int> offsets;
  for (unsigned k=0;k<names.size();++k) {
    const auto& in=shader->inputs[k];
    require(in.name==names[k], "uniform order follows prepared values");
    require(in.offset>=48 && in.offset+in.comps*4<=shader->uniformBytes, "uniform offset valid");
    for (int n=0;n<in.comps;++n) require(offsets.insert(in.offset+n*4).second,"uniform offsets do not overlap");
  }
  optical::Settings settings;
  for(int mode=0;mode<3;++mode) {
    settings.mode=mode; settings.motion=0;
    const double t=1.25;
    const auto values=optical::gpuValues(optical::Moment(settings,t));
    require(values.size()==names.size()*4, "four floats per input");
    require(values==optical::gpuValues(optical::Moment(settings,t+settings.period)), "exact loop uniforms");
    auto reverse=settings; reverse.motion=1;
    require(values==optical::gpuValues(optical::Moment(reverse,settings.period-t)), "exact reverse uniforms");
    auto bounce=settings; bounce.motion=2;
    require(optical::gpuValues(optical::Moment(bounce,t))==
            optical::gpuValues(optical::Moment(bounce,settings.period-t)), "exact ping-pong uniforms");
    auto seeded=settings; seeded.seed=9;
    require(values!=optical::gpuValues(optical::Moment(seeded,t)), "seed changes packed phase");
    std::vector<std::uint8_t> bytes;
    isf::packUniforms(*shader,values,0,0,0,480,270,isf::Date{},bytes);
    for(unsigned k=0;k<names.size();++k) {
      const auto& in=shader->inputs[k];
      for (int n=0;n<in.comps;++n) {
        if (k==0) {
          std::int32_t packed=0;std::memcpy(&packed,bytes.data()+in.offset,4);
          require(packed==mode,"correct integer mode");
        } else {
          float packed=0;std::memcpy(&packed,bytes.data()+in.offset+n*4,4);
          require(packed==values[k*4+static_cast<unsigned>(n)],"correct reflected uniform bytes");
        }
      }
    }
  }
  if (argc == 3 && std::string(argv[1]) == "--emit") {
    const std::string dir = argv[2];
    auto write = [&](const char* name,const void* data,std::size_t size) {
      std::ofstream file(dir+"/"+name,std::ios::binary);
      file.write(static_cast<const char*>(data),static_cast<std::streamsize>(size));
      require(bool(file),"write compiler payload");
    };
    write("optical.spv",shader->spirv.data(),shader->spirv.size()*4);
    write("optical.hlsl",shader->hlsl.data(),shader->hlsl.size());
    write("optical.msl",shader->msl.data(),shader->msl.size());
    // SM6 uses the same reflected shader; descriptor sets become register
    // spaces (SDL_GPU requires UAV space 1 and uniform buffer space 2).
    spirv_cross::CompilerHLSL cross(shader->spirv);
    spirv_cross::CompilerHLSL::Options opts;
    opts.shader_model = 60;
    cross.set_hlsl_options(opts);
    const auto dxSource = cross.compile();
    require(dxSource.find("register(u0, space1)") != std::string::npos, "DXIL UAV space");
    require(dxSource.find("register(b0, space2)") != std::string::npos, "DXIL uniform space");
    write("optical_dxil.hlsl",dxSource.data(),dxSource.size());
    std::ofstream layout(dir+"/layout.txt");
    layout << shader->uniformBytes << '\n';
    for(const auto& in:shader->inputs) layout<<in.name<<' '<<in.offset<<'\n';
    require(bool(layout),"write reflected layout");
  } else {
    require(argc == 1,"usage: optical_lab_gpu_check [--emit DIR]");
    const auto embedded=optical::embeddedGpuShader();
    require(embedded->ok() && embedded->uniformBytes==shader->uniformBytes, "embedded uniform size");
    require(embedded->spirv==shader->spirv && embedded->hlsl==shader->hlsl && embedded->msl==shader->msl,
            "embedded Vulkan/D3D11/Metal payloads match current cross-compiler");
    require(embedded->dxil.size()>4 && std::memcmp(embedded->dxil.data(),"DXBC",4)==0,
            "embedded Direct3D 12 DXIL container");
    require(embedded->inputs.size()==shader->inputs.size(),"embedded input count");
    for(unsigned k=0;k<names.size();++k)
      require(embedded->inputs[k].offset==shader->inputs[k].offset &&
              embedded->inputs[k].name==shader->inputs[k].name &&
              embedded->inputs[k].type==shader->inputs[k].type &&
              embedded->inputs[k].comps==shader->inputs[k].comps,"embedded input metadata");
    optical::warmGpuShader();
    require(optical::readyGpuShader() && optical::readyGpuShader()->dxil==embedded->dxil,
            "runtime loads native embed instead of shader compiler");
  }
  std::cout<<"Optical GPU compile/packing checks passed: SPIR-V "<<shader->spirv.size()
           <<" words, HLSL "<<shader->hlsl.size()<<" chars, MSL "<<shader->msl.size()
           <<" chars; no GPU execution claimed\n";
}
