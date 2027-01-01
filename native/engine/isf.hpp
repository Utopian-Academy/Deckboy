// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#pragma once
// SHADERS AS A SOURCE (ISF, https://isf.video).
//
// A .fs file is GLSL plus a /*{ JSON }*/ header that names its INPUTS. Here it
// is parsed, wrapped as one GLSL 450 compute shader and (with DECKBOY_ISF)
// compiled at run time: glslang makes SPIR-V (Vulkan takes it as it is) and
// SPIRV-Cross turns that into HLSL (Direct3D 11) and MSL (Metal).
//
// One pass with bounded local IMPORTED still images and one audioFFT spectrum.
// General live image inputs are not supported yet.
// Raw .frag/.glsl Shadertoy
// Image code can use time, date, frame and resolution without channel inputs.
// Unsupported shaders are refused with a reason a cue can show.
#include "isf_path.hpp"
#include <array>
#include <cstddef>
#include <ctime>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace deckboy::isf {

enum class InputType : int { Float = 0, Color, Bool, Long, Point2D, Event };

struct Input {
  std::string name, label;
  InputType type = InputType::Float;
  int comps = 1;                 // 1 float/bool/long, 2 point2D, 4 colour
  float def[4] = {0, 0, 0, 1};
  float mn[4] = {0, 0, 0, 0};
  float mx[4] = {1, 1, 1, 1};
  std::vector<int> values;       // long: VALUES
  std::vector<std::string> labels;  // long: LABELS
  int offset = -1;               // byte offset in the uniform block (from the SPIR-V)
};

// Imported PNG/JPEG is immutable for this shader revision. Rows are stored
// bottom-first to give ISF/GLSL its own texture coordinate convention on all
// backends, even though Deckboy's decoded video surfaces are top-first.
inline constexpr std::size_t kMaxImportedImages = 4;
inline constexpr std::size_t kMaxSamplers = kMaxImportedImages + 1;
inline constexpr unsigned kMaxAudioFftWidth = 512;
struct SpectrumFrame;
struct ImportedImage {
  std::string name, relativePath;
  int width = 0, height = 0;
  std::vector<std::uint8_t> rgba;
};

struct Shader {
  std::string path;
  std::string description, credit;
  std::vector<std::string> categories;
  std::vector<Input> inputs;
  std::vector<ImportedImage> imported;
  // Automatic ISF audioFFT input, following the desk's existing input/focused
  // playlist listener. It is a texture, not a saved numerical cue control.
  std::string audioFftName;
  unsigned audioFftWidth = 0;
  std::size_t samplerCount() const { return imported.size() + (audioFftWidth ? 1 : 0); }
  const std::string& samplerName(std::size_t n) const { return n < imported.size() ? imported[n].name : audioFftName; }
  // Empty when the shader can run; otherwise why not (refused, parse error,
  // compile error with its line).
  std::string problem;
  std::string glsl;              // the wrapped compute shader
  std::vector<std::uint32_t> spirv;
  // Optional offline-compiled native payload (built-in sources only).
  std::vector<std::uint8_t> dxil;
  std::string hlsl;              // Direct3D 11 (entry "main", cs_5_0)
  std::string msl;               // Metal (entry "main0")
  int uniformBytes = 0;
  std::uint64_t id = 0;          // new for every load of changed text
  bool compiled = false;
  bool assetsReady = true;
  bool ok() const {
    return problem.empty() && compiled && assetsReady &&
           imported.size() <= kMaxImportedImages && audioFftWidth <= kMaxAudioFftWidth &&
           ((audioFftWidth == 0) == audioFftName.empty());
  }
};

// Whether this build can compile shaders at all (DECKBOY_ISF); `why` says so
// when it cannot.
bool compilerAvailable(std::string* why = nullptr);

// Parse and wrap `text` (no compile). `name` is only for messages.
std::shared_ptr<Shader> parseShader(const std::string& text, const std::string& path);
// Compile a parsed shader (SPIR-V, HLSL, MSL) and read the block's offsets.
// Returns false and sets `problem` on failure. Thread-safe.
bool compileShader(Shader& shader);
// A Direct3D compute kernel's text (gpu_effects_deep.hpp) for SDL's GPU
// renderer, compiled once a run. `problem` says why there is none.
struct Kernel {
  std::vector<std::uint32_t> spirv;
  std::string msl;
  std::string problem;
};
std::shared_ptr<const Kernel> compiledKernel(const char* text, const char* entry, int textures, bool metal);
// Decode and validate this parsed shader's immutable file-local assets.
bool loadImportedImages(Shader& shader);
// Read, parse and compile a file; cached by path, size and modified time.
// Never null: a shader that cannot run carries its `problem`.
std::shared_ptr<const Shader> loadShader(const std::string& path);
// Forget the cache (the EDIT button's next load reads the file again).
void forgetShaders();
void forgetShader(const std::string& path);


// What a cue keeps for one input.
struct Setting {
  std::string name;
  float v[4] = {0, 0, 0, 1};
};
// The starting value of every input.
void defaultsFor(const Shader& shader, std::vector<float>& flat);   // 4 floats per input

// One cue activation's logical frame clock. It is owned by the playing
// MediaEngine (or a dump), not a global cue-id map shared by decks. A redraw
// of the same moment, even on another output or at a different desk size,
// must see the same timing and date. TIME retains Deckboy's existing time origin.
using Date = std::array<float, 4>;
Date dateAt(std::time_t timestamp);
struct FrameMoment {
  double time = 0, delta = 0;
  std::int64_t frame = 0;
  std::uint64_t generation = 0;  // globally distinct logical activations
  Date date {};
  std::shared_ptr<const SpectrumFrame> spectrum;
};
class FrameClock {
 public:
  void reset();
  FrameMoment sample(const std::string& cueId, std::uint64_t shaderId,
                     double time, std::time_t timestamp,
                     std::shared_ptr<const SpectrumFrame> spectrum = {});
 private:
  bool started_ = false;
  std::string cueId_;
  std::uint64_t shaderId_ = 0;
  FrameMoment moment_;
};

// The uniform block's bytes for one moment. `value` holds four floats per
// input, in the shader's order (already modulated by any LFO).
void packUniforms(const Shader& shader, const std::vector<float>& value, double time, double delta,
                  std::int64_t frame, int width, int height, const Date& date, std::vector<std::uint8_t>& out);

}  // namespace deckboy::isf
