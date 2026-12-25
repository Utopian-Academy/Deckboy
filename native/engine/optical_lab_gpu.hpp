// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#pragma once
#include "core/optical_lab.hpp"
#include "engine/isf.hpp"
#include <atomic>
#include <mutex>
#include <iterator>

// Built-in use of Deckboy's existing single-pass shader compiler, not a
// separately installed shader or a third-party effect. CPU-prepared phase and
// all values come from the same reference Moment as the software renderer.
namespace deckboy::optical {
inline constexpr char gpuSource[] = R"GLSL(
/*{"DESCRIPTION":"Deckboy built-in Optical Laboratory",
"INPUTS":[
{"NAME":"optMode","TYPE":"long","VALUES":[0,1,2]},
{"NAME":"optPhaseA","TYPE":"float"},
{"NAME":"optPhaseB","TYPE":"float"},
{"NAME":"optAnalyser","TYPE":"float"},
{"NAME":"optFrequency","TYPE":"float"},
{"NAME":"optThickness","TYPE":"float"},
{"NAME":"optWavelength","TYPE":"float"},
{"NAME":"optBrightness","TYPE":"float"},
{"NAME":"optMono","TYPE":"color"}
]}*/
const float optPi = 3.14159265358979323846;
vec3 opticalBands(float path) {
    const vec3 wave = vec3(620.0,535.0,460.0);
    vec3 a=sin(optPi*path/(wave-18.0));
    vec3 b=sin(optPi*path/wave);
    vec3 c=sin(optPi*path/(wave+18.0));
    return (a*a+2.0*b*b+c*c)/4.0;
}
// Same four-nanometre interpolation as the CPU's lookup table.
vec3 opticalSpectrum(float path) {
    float idx=clamp(abs(path)/4.0,0.0,2048.0);
    float lo=floor(idx), hi=min(lo+1.0,2048.0);
    return mix(opticalBands(lo*4.0),opticalBands(hi*4.0),idx-lo);
}
float opticalEncode(float v) {
    v=floor(clamp(v,0.0,1.0)*4096.0+0.5)/4096.0;
    v=v<=0.0031308 ? 12.92*v : 1.055*pow(v,1.0/2.4)-0.055;
    return floor(v*255.0+0.5)/255.0;
}
void main() {
    float m=min(RENDERSIZE.x,RENDERSIZE.y);
    // ISF's coordinate origin is bottom-left; the reference uses rows from top.
    vec2 coord=vec2(gl_FragCoord.x,RENDERSIZE.y-gl_FragCoord.y);
    vec2 p=(coord-RENDERSIZE*0.5)/m;
    float bend=sin(optFrequency*p.x+optPhaseB+0.7*sin(optPhaseA))
              +cos(optFrequency*p.y+optPhaseA);
    vec3 c;
    if(optMode==0) {
        float thickness=optThickness*(0.95+0.35*tanh(2.0*p.y)+0.28*bend);
        float incidence=1.0/sqrt(1.0+0.25*dot(p,p));
        c=opticalSpectrum(2.0*1.33*thickness*incidence);
    } else if(optMode==1) {
        float path=optWavelength*(optFrequency*(p.x*cos(optAnalyser)+p.y*sin(optAnalyser))
                    +0.25*bend+0.35*sin(optPhaseA));
        float v=cos(optPi*path/optWavelength);
        c=v*v*optMono.rgb;
    } else {
        float path=optThickness*(0.5+0.25*bend+0.3*dot(p,p));
        float axis=0.5*bend+optPhaseB;
        float u=cos(axis)*cos(optAnalyser-axis);
        float v=sin(axis)*sin(optAnalyser-axis);
        float base=cos(optAnalyser)*cos(optAnalyser);
        c=clamp(base+4.0*u*v*opticalSpectrum(path),0.0,1.0);
    }
    c*=optBrightness;
    gl_FragColor=vec4(opticalEncode(c.r),opticalEncode(c.g),opticalEncode(c.b),1.0);
}
)GLSL";

// ISF file IDs begin at one and are allocated on file load. Reserve the
// high-bit value for this immutable built-in, so its backend cache cannot
// collide with a user shader. Do not expose it as an editable ISF cue.
inline constexpr std::uint64_t gpuShaderId = std::uint64_t{1} << 63;
inline constexpr std::uint64_t gpuMomentBase = std::uint64_t{1} << 62;
#include "optical_lab_shader.inc"
inline std::shared_ptr<const isf::Shader> compileGpuShader() {
  auto shader = isf::parseShader(gpuSource, "Deckboy Optical Laboratory (builtin)");
  if (shader->problem.empty()) isf::compileShader(*shader);
  shader->id = gpuShaderId;
  return shader;
}
inline std::shared_ptr<const isf::Shader> embeddedGpuShader() {
  auto shader = std::make_shared<isf::Shader>();
  shader->path = "Deckboy Optical Laboratory (builtin)";
  shader->id = gpuShaderId;
  shader->spirv.assign(std::begin(kOpticalSpirv), std::end(kOpticalSpirv));
  shader->dxil.assign(std::begin(kOpticalDxil), std::end(kOpticalDxil));
  shader->hlsl = kOpticalHlsl;
  shader->msl = kOpticalMsl;
  shader->uniformBytes = kOpticalUniformBytes;
  constexpr std::array<const char*,9> names {"optMode","optPhaseA","optPhaseB","optAnalyser",
      "optFrequency","optThickness","optWavelength","optBrightness","optMono"};
  static_assert(std::size(kOpticalOffsets)==names.size());
  for (unsigned k=0;k<names.size();++k) {
    isf::Input in;
    in.name = names[k];
    in.offset = kOpticalOffsets[k];
    in.type = k==0 ? isf::InputType::Long : (k==8 ? isf::InputType::Color : isf::InputType::Float);
    in.comps = k==8 ? 4 : 1;
    shader->inputs.push_back(in);
  }
  shader->compiled = true;
  return shader;
}
inline std::shared_ptr<const isf::Shader> gpuProgram;
inline std::atomic<bool> gpuPublished {false};
inline std::once_flag gpuCompileOnce;
inline void warmGpuShader() {
  std::call_once(gpuCompileOnce, [] {
    gpuProgram = embeddedGpuShader();
    gpuPublished.store(true, std::memory_order_release);
  });
}
inline std::shared_ptr<const isf::Shader> readyGpuShader() {
  // Immutable after publication. Release/acquire works on the older libc++
  // targets too, and the live thread never waits for compiler or cache locks.
  if (!gpuPublished.load(std::memory_order_acquire)) return nullptr;
  const auto shader = gpuProgram;
  return shader && shader->ok() ? shader : nullptr;
}
// Four floats per input in the shader's declared order. The shader reads
// the packed phase, never the system DATE, wall time, delta, or frame number.
inline std::vector<float> gpuValues(const Moment& m) {
  return {static_cast<float>(m.s.mode),0,0,0,
          static_cast<float>(m.a),0,0,0, static_cast<float>(m.b),0,0,0,
          static_cast<float>(m.analyser),0,0,0,
          static_cast<float>(3+0.12*m.s.density),0,0,0,
          static_cast<float>(m.s.thickness),0,0,0,
          static_cast<float>(m.s.wavelength),0,0,0,
          static_cast<float>(m.s.brightness/100),0,0,0,
          static_cast<float>(m.monochrome[0]),static_cast<float>(m.monochrome[1]),
          static_cast<float>(m.monochrome[2]),1};
}
} // namespace deckboy::optical
