// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#include "isf.hpp"
#include "isf_cache.hpp"
#include "isf_project_assets.hpp"
#include "matte_asset.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include "core/fs.hpp"   // dbfs: the Intel Mac build runs on 10.13, before std::filesystem
#include <fstream>
#include <limits>
#include <locale>
#include <iomanip>
#include <set>
#include <map>
#include <mutex>
#include <sstream>
// Existing vendored stb_image, private instance (the plinth uses another).
// Only bounded memory PNG/JPEG decoding: no filename or network protocols.
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_MAX_DIMENSIONS 2048
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#endif
#include "third_party/stb_image.h"
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#ifdef DECKBOY_ISF
#include <glslang/Public/ShaderLang.h>
#include <SPIRV/GlslangToSpv.h>
#if defined(DECKBOY_ISF_RESOURCE_LIMITS)
#include <glslang/Public/ResourceLimits.h>
#endif
#include <spirv_hlsl.hpp>
#include <spirv_msl.hpp>
#endif

namespace deckboy::isf {
namespace {

// Bound untrusted shader text before reading or recursing through its header.
constexpr std::size_t kMaxShaderBytes = 1024 * 1024;
constexpr int kMaxHeaderDepth = 64;
constexpr std::size_t kMaxInputCount = 32;  // Cue::isf / kIsfMaxInputs: the ones with a knob
constexpr std::size_t kMaxNamedInputs = 256;
constexpr std::size_t kMaxImportedFileBytes = 16 * 1024 * 1024;
constexpr int kMaxImportedDimension = 2048;

// ---------------------------------------------------------------------------
// A small tolerant JSON reader: ISF headers are written by hand, so a
// trailing comma, a missing one, a line break inside a description, a name
// given twice (the first counts) or a comment must not sink a shader that ran
// before. What is bounded is how much it reads, not how neatly it was typed.
struct Json {
  enum Type { Null, Bool, Num, Str, Arr, Obj } type = Null;
  bool b = false;
  double n = 0;
  std::string s;
  std::vector<Json> a;
  std::vector<std::pair<std::string, Json>> o;
  const Json* get(const char* key) const {
    for (const auto& kv : o)
      if (kv.first == key) return &kv.second;
    return nullptr;
  }
};

class JsonReader {
 public:
  explicit JsonReader(const std::string& t) : t_(t) {}
  bool parse(Json& out) {
    if (!value(out)) return false;
    return true;
  }
  std::string error;

 private:
  const std::string& t_;
  std::size_t i_ = 0;
  void ws() {
    for (;;) {
      while (i_ < t_.size() && std::isspace(static_cast<unsigned char>(t_[i_]))) ++i_;
      if (t_.compare(i_, 2, "//") == 0) {
        while (i_ < t_.size() && t_[i_] != '\n') ++i_;
      } else if (t_.compare(i_, 2, "/*") == 0) {
        const auto e = t_.find("*/", i_ + 2);
        i_ = e == std::string::npos ? t_.size() : e + 2;
      } else {
        return;
      }
    }
  }
  bool fail(const std::string& m) {
    if (error.empty()) {
      int line = 1;
      for (std::size_t k = 0; k < i_ && k < t_.size(); ++k) line += t_[k] == '\n';
      error = m + " (header line " + std::to_string(line) + ")";
    }
    return false;
  }
  // Four hex digits at `at`, read without moving on.
  bool hex4(std::size_t at, unsigned& result) const {
    if (at + 4 > t_.size()) return false;
    result = 0;
    for (std::size_t k = 0; k < 4; ++k) {
      const unsigned char c = static_cast<unsigned char>(t_[at + k]);
      unsigned digit = 0;
      if (c >= '0' && c <= '9') digit = c - '0';
      else if (c >= 'a' && c <= 'f') digit = c - 'a' + 10;
      else if (c >= 'A' && c <= 'F') digit = c - 'A' + 10;
      else return false;
      result = result * 16 + digit;
    }
    return true;
  }
  static void appendUtf8(std::string& out, unsigned code) {
    if (code <= 0x7F) out += static_cast<char>(code);
    else if (code <= 0x7FF) {
      out += static_cast<char>(0xC0 | (code >> 6));
      out += static_cast<char>(0x80 | (code & 0x3F));
    } else if (code <= 0xFFFF) {
      out += static_cast<char>(0xE0 | (code >> 12));
      out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (code & 0x3F));
    } else {
      out += static_cast<char>(0xF0 | (code >> 18));
      out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
      out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (code & 0x3F));
    }
  }
  bool str(std::string& out) {
    ++i_;
    while (i_ < t_.size() && t_[i_] != '"') {
      const unsigned char c = static_cast<unsigned char>(t_[i_++]);
      if (c == '\\') {
        if (i_ >= t_.size()) return fail("unterminated escape");
        switch (t_[i_++]) {
          case 'n': out += '\n'; break;
          case 't': out += '\t'; break;
          case 'r': out += '\r'; break;
          case 'b': out += '\b'; break;
          case 'f': out += '\f'; break;
          case '"': out += '"'; break;
          case '\\': out += '\\'; break;
          case '/': out += '/'; break;
          case 'u': {
            // A code that is not one reads as '?', and the text goes on.
            unsigned code = 0, low = 0;
            if (!hex4(i_, code)) { out += '?'; break; }
            i_ += 4;
            if (code >= 0xD800 && code <= 0xDBFF && t_.compare(i_, 2, "\\u") == 0 && hex4(i_ + 2, low) &&
                low >= 0xDC00 && low <= 0xDFFF) {
              i_ += 6;
              code = 0x10000 + ((code - 0xD800) << 10) + low - 0xDC00;
            }
            if (code >= 0xD800 && code <= 0xDFFF) { out += '?'; break; }
            appendUtf8(out, code);
            break;
          }
          default: out += t_[i_ - 1]; break;
        }
      } else {
        out += static_cast<char>(c);
      }
    }
    if (i_ >= t_.size()) return fail("unterminated string");
    ++i_;
    return true;
  }
  bool value(Json& v, int depth = 0) {
    if (depth > kMaxHeaderDepth) return fail("header nested too deeply");
    ws();
    if (i_ >= t_.size()) return fail("unexpected end");
    const char c = t_[i_];
    if (c == '{') {
      v.type = Json::Obj;
      ++i_;
      std::set<std::string> keys;
      for (;;) {
        ws();
        if (i_ < t_.size() && t_[i_] == '}') { ++i_; return true; }
        if (i_ >= t_.size() || t_[i_] != '"') return fail("expected a name");
        std::string key;
        if (!str(key)) return false;
        ws();
        if (i_ >= t_.size() || t_[i_] != ':') return fail("expected ':'");
        ++i_;
        Json child;
        if (!value(child, depth + 1)) return false;
        if (keys.insert(key).second) v.o.emplace_back(std::move(key), std::move(child));
        ws();
        if (i_ < t_.size() && t_[i_] == ',') ++i_;
      }
    }
    if (c == '[') {
      v.type = Json::Arr;
      ++i_;
      for (;;) {
        ws();
        if (i_ < t_.size() && t_[i_] == ']') { ++i_; return true; }
        Json child;
        if (!value(child, depth + 1)) return false;
        v.a.push_back(std::move(child));
        ws();
        if (i_ < t_.size() && t_[i_] == ',') ++i_;
      }
    }
    if (c == '"') {
      v.type = Json::Str;
      return str(v.s);
    }
    if (t_.compare(i_, 4, "true") == 0) { v.type = Json::Bool; v.b = true; i_ += 4; return true; }
    if (t_.compare(i_, 5, "false") == 0) { v.type = Json::Bool; v.b = false; i_ += 5; return true; }
    if (t_.compare(i_, 4, "null") == 0) { i_ += 4; return true; }
    char* end = nullptr;
    v.n = std::strtod(t_.c_str() + i_, &end);
    if (end == t_.c_str() + i_) return fail("unexpected character");
    if (!std::isfinite(v.n) || std::abs(v.n) > std::numeric_limits<float>::max())
      return fail("number is not finite or exceeds float range");
    v.type = Json::Num;
    i_ = static_cast<std::size_t>(end - t_.c_str());
    return true;
  }
};

float numOf(const Json* j, float fallback) {
  if (!j) return fallback;
  if (j->type == Json::Num) return static_cast<float>(j->n);
  if (j->type == Json::Bool) return j->b ? 1.0f : 0.0f;
  return fallback;
}

// Identifier-wise replace.
std::string replaceToken(const std::string& text, const std::string& from, const std::string& to) {
  std::string out;
  out.reserve(text.size());
  auto isId = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
  std::size_t i = 0;
  while (i < text.size()) {
    if (text.compare(i, from.size(), from) == 0 && (i == 0 || !isId(text[i - 1])) &&
        (i + from.size() >= text.size() || !isId(text[i + from.size()]))) {
      out += to;
      i += from.size();
    } else {
      out += text[i++];
    }
  }
  return out;
}

bool validName(const std::string& n) {
  if (n.empty() || std::isdigit(static_cast<unsigned char>(n[0]))) return false;
  for (char c : n)
    if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_') return false;
  return n.find("__") == std::string::npos && n.rfind("gl_", 0) != 0 && n.rfind("isf_", 0) != 0;
}

// Only relative portable asset paths inside the shader's own folder. The
// canonical path is checked again at load time, including symlinks.
bool validAssetPath(const std::string& name) {
  if (name.empty() || name.size() > 1024 || name.front() == '/' ||
      name.find('\\') != std::string::npos || name.find(':') != std::string::npos ||
      name.find('\0') != std::string::npos) return false;
  std::istringstream parts(name);
  std::string component;
  while (std::getline(parts, component, '/')) {
    if (component == ".." || component.empty()) return false;
  }
  return true;
}

detail::ShaderCache gShaderCache;

}  // namespace

bool compilerAvailable(std::string* why) {
#ifdef DECKBOY_ISF
  (void) why;
  return true;
#else
  if (why) *why = "this build was made without shader support (DECKBOY_ISF is off)";
  return false;
#endif
}

std::shared_ptr<Shader> parseShader(const std::string& text, const std::string& path) {
  auto sh = std::make_shared<Shader>();
  sh->path = path;
  if (text.size() > kMaxShaderBytes) {
    sh->problem = "shader exceeds the 1 MiB source limit";
    return sh;
  }
  if (text.find('\0') != std::string::npos) {
    sh->problem = "shader source contains a NUL byte";
    return sh;
  }
  // The header: the first /* { ... } */ comment, blanked (newlines kept) so
  // the GLSL's line numbers are the file's.
  std::string body = text;
  std::string header;
  const auto open = text.find("/*");
  std::size_t at = open == std::string::npos ? std::string::npos : open + 2;
  while (at != std::string::npos && at < text.size() && std::isspace(static_cast<unsigned char>(text[at]))) ++at;
  const bool hasHeader = open != std::string::npos && at < text.size() && text[at] == '{';
  // A file with an ISF header keeps ISF semantics whatever its extension.
  // Raw .frag/.glsl is an explicitly limited Shadertoy Image pass, with no
  // channel textures yet. Leave a malformed ISF header an ISF error.
  const auto dot = path.find_last_of('.');
  const auto separator = path.find_last_of("/\\");
  std::string extension = dot != std::string::npos && (separator == std::string::npos || dot > separator)
                            ? path.substr(dot) : std::string();
  std::transform(extension.begin(), extension.end(), extension.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  const bool toy = !hasHeader && (extension == ".frag" || extension == ".glsl");
  Json root;
  if (hasHeader) {
    const auto close = text.find("*/", open + 2);
    if (close == std::string::npos) {
      sh->problem = "the header comment is never closed";
      return sh;
    }
    header = text.substr(at, close - at);
    for (std::size_t k = open; k < close + 2; ++k) {
      if (body[k] != '\n') body[k] = ' ';
    }
    JsonReader reader(header);
    if (!reader.parse(root) || root.type != Json::Obj) {
      sh->problem = "the header is not valid JSON: " + (reader.error.empty() ? std::string("not an object") : reader.error);
      return sh;
    }
  } else if (toy) {
    root.type = Json::Obj;
    sh->description = "Shadertoy Image pass (no channel textures or mouse yet)";
  } else {
    sh->problem = "no /*{ ... }*/ header at the top of the file";
    return sh;
  }
  if (const Json* d = root.get("DESCRIPTION"); d && d->type == Json::Str) sh->description = d->s;
  if (const Json* d = root.get("CREDIT"); d && d->type == Json::Str) sh->credit = d->s;
  if (const Json* c = root.get("CATEGORIES"); c && c->type == Json::Arr)
    for (const auto& e : c->a)
      if (e.type == Json::Str) sh->categories.push_back(e.s);
  // Our renderer is a single, full-size RGBA8 output. Do not compile a
  // shader that requests different framebuffer semantics and quietly show
  // the wrong picture. ISF allows boolean or numeric pass flags, and
  // WIDTH/HEIGHT expressions; the identity expressions need no extra buffer.
  if (const Json* p = root.get("PASSES")) {
    if (p->type != Json::Arr) {
      sh->problem = "PASSES must be an array";
      return sh;
    }
    if (p->a.size() > 1) {
      sh->problem = "this shader has " + std::to_string(p->a.size()) +
                    " passes; only single-pass shaders run so far";
      return sh;
    }
    if (!p->a.empty()) {
      const Json& pass = p->a[0];
      if (pass.type != Json::Obj) {
        sh->problem = "a pass must be an object";
        return sh;
      }
      const auto flag = [&](const char* key, bool positiveOnly, const char* unsupported) {
        const Json* v = pass.get(key);
        if (!v) return true;
        if (v->type != Json::Bool && v->type != Json::Num) {
          sh->problem = std::string(key) + " must be boolean or numeric";
          return false;
        }
        const bool enabled = v->type == Json::Bool ? v->b :
                             (positiveOnly ? v->n > 0 : v->n != 0);
        if (enabled) {
          sh->problem = unsupported;
          return false;
        }
        return true;
      };
      if (!flag("PERSISTENT", true, "this shader keeps a picture from frame to frame; that does not run yet") ||
          !flag("FLOAT", false, "floating-point pass targets are not supported yet")) return sh;
      const auto dimension = [&](const char* key, const char* identity) {
        const Json* v = pass.get(key);
        if (!v) return true;
        if (v->type == Json::Str) {
          const auto first = v->s.find_first_not_of(" \t\r\n");
          const auto last = v->s.find_last_not_of(" \t\r\n");
          if (first != std::string::npos && v->s.compare(first, last - first + 1, identity) == 0)
            return true;
        }
        sh->problem = std::string("only full-size pass targets are supported; unsupported ") + key;
        return false;
      };
      if (!dimension("WIDTH", "$WIDTH") || !dimension("HEIGHT", "$HEIGHT")) return sh;
    }
  }
  std::vector<Input> fixed;   // past the knobs a cue has: these stay at their defaults
  std::set<std::string> names = {"TIME", "TIMEDELTA", "FRAMEINDEX", "PASSINDEX", "RENDERSIZE", "DATE", "vv_FragNormCoord",
                                 "IMG_SIZE", "IMG_NORM_PIXEL", "IMG_PIXEL", "IMG_THIS_PIXEL", "IMG_THIS_NORM_PIXEL"};
  if (const Json* in = root.get("INPUTS"); in && in->type == Json::Arr) {
    if (in->a.size() > kMaxNamedInputs) {
      sh->problem = "shader has more than 256 inputs";
      return sh;
    }
    for (const auto& e : in->a) {
      Input input;
      const Json* name = e.get("NAME");
      const Json* type = e.get("TYPE");
      if (!name || name->type != Json::Str || !type || type->type != Json::Str) {
        sh->problem = "an input has no NAME or TYPE";
        return sh;
      }
      input.name = name->s;
      if (!validName(input.name)) {
        sh->problem = "the input name \"" + input.name + "\" cannot be used in GLSL";
        return sh;
      }
      if (!names.insert(input.name).second) {
        sh->problem = "duplicate or reserved input name: " + input.name;
        return sh;
      }
      if (const Json* l = e.get("LABEL"); l && l->type == Json::Str) input.label = l->s;
      if (input.label.empty()) input.label = input.name;
      const std::string& t = type->s;
      if (t == "float") { input.type = InputType::Float; input.comps = 1; }
      else if (t == "color") { input.type = InputType::Color; input.comps = 4; }
      else if (t == "bool") { input.type = InputType::Bool; input.comps = 1; }
      else if (t == "long") { input.type = InputType::Long; input.comps = 1; }
      else if (t == "point2D") { input.type = InputType::Point2D; input.comps = 2; }
      else if (t == "event") { input.type = InputType::Event; input.comps = 1; }
      else if (t == "audioFFT") {
        if (sh->audioFftWidth) {
          sh->problem = "only one audioFFT input is supported";
          return sh;
        }
        const Json* max = e.get("MAX");
        const double width = max && max->type == Json::Num ? max->n : 0.0;
        if (max && (width < 1 || width > kMaxAudioFftWidth || std::floor(width) != width)) {
          sh->problem = "audioFFT MAX must be a whole number from 1 to 512";
          return sh;
        }
        sh->audioFftName = input.name;
        sh->audioFftWidth = max ? static_cast<unsigned>(width) : kMaxAudioFftWidth;
        continue;  // sampler, not a uniform or user-editable value
      }
      else if (t == "image" || t == "audio") {
        sh->problem = "the input \"" + input.name + "\" is a" + (t == "image" ? "n image" : "n audio") +
                      " input; only imported images and audioFFT samplers are supported so far";
        return sh;
      } else {
        sh->problem = "the input \"" + input.name + "\" has a type this does not know: " + t;
        return sh;
      }
      const Json* def = e.get("DEFAULT");
      const Json* mn = e.get("MIN");
      const Json* mx = e.get("MAX");
      if (input.type == InputType::Float) {
        input.mn[0] = numOf(mn, 0.0f);
        input.mx[0] = numOf(mx, 1.0f);
        input.def[0] = numOf(def, input.mn[0]);
      } else if (input.type == InputType::Color) {
        for (int c = 0; c < 4; ++c) input.def[c] = c == 3 ? 1.0f : 0.0f;
        if (def && def->type == Json::Arr)
          for (int c = 0; c < 4 && c < static_cast<int>(def->a.size()); ++c) input.def[c] = numOf(&def->a[static_cast<std::size_t>(c)], input.def[c]);
        for (int c = 0; c < 4; ++c) { input.mn[c] = 0; input.mx[c] = 1; }
      } else if (input.type == InputType::Point2D) {
        for (int c = 0; c < 2; ++c) {
          input.def[c] = 0;
          input.mn[c] = mn && mn->type == Json::Arr && c < static_cast<int>(mn->a.size()) ? numOf(&mn->a[static_cast<std::size_t>(c)], 0) : 0;
          input.mx[c] = mx && mx->type == Json::Arr && c < static_cast<int>(mx->a.size()) ? numOf(&mx->a[static_cast<std::size_t>(c)], 1) : 1;
        }
        if (def && def->type == Json::Arr)
          for (int c = 0; c < 2 && c < static_cast<int>(def->a.size()); ++c) input.def[c] = numOf(&def->a[static_cast<std::size_t>(c)], 0);
      } else if (input.type == InputType::Long) {
        if (const Json* v = e.get("VALUES"); v && v->type == Json::Arr)
          for (const auto& x : v->a) {
            const double number = std::trunc(x.type == Json::Num ? x.n : numOf(&x, 0));
            if (number < std::numeric_limits<int>::min() || number > std::numeric_limits<int>::max() ||
                static_cast<double>(static_cast<float>(number)) != number) {
              sh->problem = "choice value is not a representable integer: " + input.name;
              return sh;
            }
            input.values.push_back(static_cast<int>(number));
          }
        if (const Json* l = e.get("LABELS"); l && l->type == Json::Arr)
          for (const auto& x : l->a) input.labels.push_back(x.type == Json::Str ? x.s : std::string());
        if (input.values.empty()) {
          const int count = std::max<int>(1, static_cast<int>(input.labels.size()));
          for (int k = 0; k < count; ++k) input.values.push_back(k);
        }
        while (input.labels.size() < input.values.size()) input.labels.push_back(std::to_string(input.values[input.labels.size()]));
        input.def[0] = numOf(def, static_cast<float>(input.values[0]));
      } else {   // bool, event
        input.def[0] = numOf(def, 0.0f) != 0.0f ? 1.0f : 0.0f;
      }
      (sh->inputs.size() < kMaxInputCount ? sh->inputs : fixed).push_back(std::move(input));
    }
  }

  if (const Json* imported = root.get("IMPORTED")) {
    if (imported->type != Json::Obj || imported->o.size() > kMaxImportedImages) {
      sh->problem = "IMPORTED must contain at most four named images";
      return sh;
    }
    for (const auto& image : imported->o) {
      const Json* asset = image.second.get("PATH");
      if (!validName(image.first) || !names.insert(image.first).second ||
          !asset || asset->type != Json::Str || !validAssetPath(asset->s)) {
        sh->problem = "invalid imported image name or file-local PATH: " + image.first;
        return sh;
      }
      ImportedImage made;
      made.name = image.first;
      made.relativePath = asset->s;
      sh->imported.push_back(std::move(made));
    }
    sh->assetsReady = sh->imported.empty();
  }
  // The wrapped compute shader. The block is std140; its members are the
  // inputs by their own names, so the shader reads them as globals.
  std::ostringstream g;
  g << "#version 450\n"
       "layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;\n"
       "layout(set = 1, binding = 0, rgba8) uniform writeonly image2D isf_out;\n";
  for (std::size_t i = 0; i < sh->samplerCount(); ++i) {
    g << "layout(set = 0, binding = " << i << ") uniform sampler2D " << sh->samplerName(i) << ";\n";
  }
  g <<
       "layout(std140, set = 2, binding = 0) uniform ISFBlock {\n"
       "  float TIME;\n  float TIMEDELTA;\n  int FRAMEINDEX;\n  int PASSINDEX;\n"
       "  vec2 RENDERSIZE;\n  vec4 DATE;\n";
  for (const auto& in : sh->inputs) {
    switch (in.type) {
      case InputType::Float: g << "  float " << in.name << ";\n"; break;
      case InputType::Color: g << "  vec4 " << in.name << ";\n"; break;
      case InputType::Point2D: g << "  vec2 " << in.name << ";\n"; break;
      case InputType::Long: g << "  int " << in.name << ";\n"; break;
      default: g << "  int isf_u_" << in.name << ";\n"; break;
    }
  }
  g << "};\n";
  for (const auto& in : sh->inputs)
    if (in.type == InputType::Bool || in.type == InputType::Event)
      g << "#define " << in.name << " (isf_u_" << in.name << " != 0)\n";
  for (const auto& in : fixed) {
    const auto number = [](float v) {
      std::ostringstream one;
      one.imbue(std::locale::classic());
      one << std::scientific << std::setprecision(9) << v;
      return one.str();
    };
    g << "const ";
    switch (in.type) {
      case InputType::Float: g << "float " << in.name << " = " << number(in.def[0]); break;
      case InputType::Point2D: g << "vec2 " << in.name << " = vec2(" << number(in.def[0]) << ", " << number(in.def[1]) << ")"; break;
      case InputType::Color: g << "vec4 " << in.name << " = vec4(" << number(in.def[0]) << ", " << number(in.def[1]) << ", "
                               << number(in.def[2]) << ", " << number(in.def[3]) << ")"; break;
      case InputType::Long: g << "int " << in.name << " = " << std::to_string(static_cast<int>(in.def[0])); break;
      default: g << "bool " << in.name << " = " << (in.def[0] != 0.0f ? "true" : "false"); break;
    }
    g << ";\n";
  }
  g << "vec4 isf_FragColor = vec4(0.0);\n"
       "vec4 isf_FragCoord = vec4(0.0);\n"
       "vec2 isf_FragNormCoord = vec2(0.0);\n"
       "vec2 vv_FragNormCoord = vec2(0.0);\n";
  if (sh->samplerCount()) {
    // The asset's bottom-first rows make all sampling helpers (and direct
    // texture() use) follow the ISF/GLSL coordinate system.
    g << "#define IMG_SIZE(i) vec2(textureSize(i, 0))\n"
         "#define IMG_NORM_PIXEL(i, p) textureLod(i, (p), 0.0)\n"
         "#define IMG_PIXEL(i, p) IMG_NORM_PIXEL(i, (p) / IMG_SIZE(i))\n"
         "#define IMG_THIS_NORM_PIXEL(i) IMG_NORM_PIXEL(i, isf_FragNormCoord)\n"
         "#define IMG_THIS_PIXEL(i) IMG_PIXEL(i, isf_FragCoord.xy)\n";
  }
  if (toy) {
    // The source is pasted from Shadertoy, which supplies these globals and
    // calls mainImage. Do not manufacture channel/mouse/audio data: references
    // to those unsupported inputs get a compiler diagnostic instead.
    g << "#define iResolution vec3(RENDERSIZE, 1.0)\n"
         "#define iTime TIME\n#define iTimeDelta TIMEDELTA\n"
         "#define iFrame FRAMEINDEX\n#define iDate DATE\n"
         "#define iFrameRate (TIMEDELTA > 0.0 ? 1.0 / TIMEDELTA : 0.0)\n";
  }
  std::string shaderText = body;
  shaderText = replaceToken(shaderText, "gl_FragColor", "isf_FragColor");
  shaderText = replaceToken(shaderText, "gl_FragCoord", "isf_FragCoord");
  shaderText = replaceToken(shaderText, "main", "isf_shader_main");
  shaderText = replaceToken(shaderText, "texture2D", "texture");
  // The shader's own lines keep the file's numbers.
  g << "#line 1\n" << shaderText << "\n#line 100000\n"
       "void main() {\n"
       "  ivec2 p = ivec2(gl_GlobalInvocationID.xy);\n"
       "  if (p.x >= int(RENDERSIZE.x) || p.y >= int(RENDERSIZE.y)) return;\n"
       "  isf_FragCoord = vec4(float(p.x) + 0.5, RENDERSIZE.y - float(p.y) - 0.5, 0.0, 1.0);\n"
       "  isf_FragNormCoord = isf_FragCoord.xy / RENDERSIZE;\n"
       "  vv_FragNormCoord = isf_FragNormCoord;\n"
       << (toy ? "  mainImage(isf_FragColor, isf_FragCoord.xy);\n" : "  isf_shader_main();\n") <<
       "  imageStore(isf_out, p, clamp(isf_FragColor, 0.0, 1.0));\n"
       "}\n";
  sh->glsl = g.str();
  return sh;
}

#ifdef DECKBOY_ISF
namespace {
std::mutex gCompileLock;
bool gInit = false;

#if !defined(DECKBOY_ISF_RESOURCE_LIMITS)
// glslang's default limits, for a build whose glslang has no limits library.
TBuiltInResource makeLimits() {
  TBuiltInResource r {};
  r.maxLights = 32; r.maxClipPlanes = 6; r.maxTextureUnits = 32; r.maxTextureCoords = 32;
  r.maxVertexAttribs = 64; r.maxVertexUniformComponents = 4096; r.maxVaryingFloats = 64;
  r.maxVertexTextureImageUnits = 32; r.maxCombinedTextureImageUnits = 80; r.maxTextureImageUnits = 32;
  r.maxFragmentUniformComponents = 4096; r.maxDrawBuffers = 32; r.maxVertexUniformVectors = 128;
  r.maxVaryingVectors = 8; r.maxFragmentUniformVectors = 16; r.maxVertexOutputVectors = 16;
  r.maxFragmentInputVectors = 15; r.minProgramTexelOffset = -8; r.maxProgramTexelOffset = 7;
  r.maxClipDistances = 8; r.maxComputeWorkGroupCountX = 65535; r.maxComputeWorkGroupCountY = 65535;
  r.maxComputeWorkGroupCountZ = 65535; r.maxComputeWorkGroupSizeX = 1024; r.maxComputeWorkGroupSizeY = 1024;
  r.maxComputeWorkGroupSizeZ = 64; r.maxComputeUniformComponents = 1024; r.maxComputeTextureImageUnits = 16;
  r.maxComputeImageUniforms = 8; r.maxComputeAtomicCounters = 8; r.maxComputeAtomicCounterBuffers = 1;
  r.maxVaryingComponents = 60; r.maxVertexOutputComponents = 64; r.maxGeometryInputComponents = 64;
  r.maxGeometryOutputComponents = 128; r.maxFragmentInputComponents = 128; r.maxImageUnits = 8;
  r.maxCombinedImageUnitsAndFragmentOutputs = 8; r.maxCombinedShaderOutputResources = 8;
  r.maxImageSamples = 0; r.maxVertexImageUniforms = 0; r.maxTessControlImageUniforms = 0;
  r.maxTessEvaluationImageUniforms = 0; r.maxGeometryImageUniforms = 0; r.maxFragmentImageUniforms = 8;
  r.maxCombinedImageUniforms = 8; r.maxGeometryTextureImageUnits = 16; r.maxGeometryOutputVertices = 256;
  r.maxGeometryTotalOutputComponents = 1024; r.maxGeometryUniformComponents = 1024;
  r.maxGeometryVaryingComponents = 64; r.maxTessControlInputComponents = 128;
  r.maxTessControlOutputComponents = 128; r.maxTessControlTextureImageUnits = 16;
  r.maxTessControlUniformComponents = 1024; r.maxTessControlTotalOutputComponents = 4096;
  r.maxTessEvaluationInputComponents = 128; r.maxTessEvaluationOutputComponents = 128;
  r.maxTessEvaluationTextureImageUnits = 16; r.maxTessEvaluationUniformComponents = 1024;
  r.maxTessPatchComponents = 120; r.maxPatchVertices = 32; r.maxTessGenLevel = 64; r.maxViewports = 16;
  r.maxVertexAtomicCounters = 0; r.maxTessControlAtomicCounters = 0; r.maxTessEvaluationAtomicCounters = 0;
  r.maxGeometryAtomicCounters = 0; r.maxFragmentAtomicCounters = 8; r.maxCombinedAtomicCounters = 8;
  r.maxAtomicCounterBindings = 1; r.maxVertexAtomicCounterBuffers = 0; r.maxTessControlAtomicCounterBuffers = 0;
  r.maxTessEvaluationAtomicCounterBuffers = 0; r.maxGeometryAtomicCounterBuffers = 0;
  r.maxFragmentAtomicCounterBuffers = 1; r.maxCombinedAtomicCounterBuffers = 1;
  r.maxAtomicCounterBufferSize = 16384; r.maxTransformFeedbackBuffers = 4;
  r.maxTransformFeedbackInterleavedComponents = 64; r.maxCullDistances = 8;
  r.maxCombinedClipAndCullDistances = 8; r.maxSamples = 4;
  r.limits.nonInductiveForLoops = true; r.limits.whileLoops = true; r.limits.doWhileLoops = true;
  r.limits.generalUniformIndexing = true; r.limits.generalAttributeMatrixVectorIndexing = true;
  r.limits.generalVaryingIndexing = true; r.limits.generalSamplerIndexing = true;
  r.limits.generalVariableIndexing = true; r.limits.generalConstantMatrixVectorIndexing = true;
  return r;
}
#endif
}  // namespace
#endif

bool compileShader(Shader& sh) {
  if (!sh.problem.empty()) return false;
#ifndef DECKBOY_ISF
  sh.problem = "this build was made without shader support (DECKBOY_ISF is off)";
  return false;
#else
  std::lock_guard<std::mutex> hold(gCompileLock);
  if (!gInit) {
    glslang::InitializeProcess();
    gInit = true;
  }
#if defined(DECKBOY_ISF_RESOURCE_LIMITS)
  const TBuiltInResource* limits = GetDefaultResources();
#else
  static const TBuiltInResource limitsValue = makeLimits();
  const TBuiltInResource* limits = &limitsValue;
#endif
  glslang::TShader shader(EShLangCompute);
  const char* src = sh.glsl.c_str();
  shader.setStrings(&src, 1);
  shader.setEnvInput(glslang::EShSourceGlsl, EShLangCompute, glslang::EShClientVulkan, 100);
  shader.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_0);
  shader.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_0);
  if (!shader.parse(limits, 450, false, static_cast<EShMessages>(EShMsgSpvRules | EShMsgVulkanRules))) {
    std::string log = shader.getInfoLog();
    // "ERROR: 0:12: ..." -> "line 12: ..." (the file's own line).
    std::string out;
    std::istringstream lines(log);
    std::string line;
    while (std::getline(lines, line)) {
      if (line.rfind("ERROR: ", 0) != 0) continue;
      std::string rest = line.substr(7);
      const auto c1 = rest.find(':');
      const auto c2 = c1 == std::string::npos ? c1 : rest.find(':', c1 + 1);
      if (c2 != std::string::npos) {
        const std::string num = rest.substr(c1 + 1, c2 - c1 - 1);
        const int n = std::atoi(num.c_str());
        rest = (n >= 100000 ? std::string("the wrapper") : "line " + num) + ":" + rest.substr(c2 + 1);
      }
      out += (out.empty() ? "" : " | ") + rest;
      if (out.size() > 400) break;
    }
    sh.problem = "compile error, " + (out.empty() ? log : out);
    return false;
  }
  glslang::TProgram program;
  program.addShader(&shader);
  if (!program.link(static_cast<EShMessages>(EShMsgSpvRules | EShMsgVulkanRules))) {
    sh.problem = std::string("link error, ") + program.getInfoLog();
    return false;
  }
  sh.spirv.clear();
  glslang::GlslangToSpv(*program.getIntermediate(EShLangCompute), sh.spirv);
  if (sh.spirv.empty()) {
    sh.problem = "no SPIR-V came out";
    return false;
  }
  try {
    // The block's offsets, from the SPIR-V itself.
    spirv_cross::Compiler reflect(sh.spirv);
    const auto res = reflect.get_shader_resources();
    if (res.uniform_buffers.empty()) {
      sh.problem = "the wrapped shader has no uniform block";
      return false;
    }
    const auto& ubo = res.uniform_buffers[0];
    const auto& type = reflect.get_type(ubo.base_type_id);
    sh.uniformBytes = static_cast<int>(reflect.get_declared_struct_size(type));
    for (auto& in : sh.inputs) {
      const std::string want = (in.type == InputType::Bool || in.type == InputType::Event) ? "isf_u_" + in.name : in.name;
      in.offset = -1;
      for (std::uint32_t m = 0; m < type.member_types.size(); ++m)
        if (reflect.get_member_name(ubo.base_type_id, m) == want)
          in.offset = static_cast<int>(reflect.type_struct_member_offset(type, m));
    }
    // The host allocates and binds only this declared resource layout. A
    // shader cannot introduce another buffer/image binding and get undefined
    // device state, even if its source manages to compile.
    if (res.uniform_buffers.size() != 1 || res.storage_images.size() != 1 ||
        res.sampled_images.size() != sh.samplerCount() || !res.storage_buffers.empty() ||
        !res.separate_images.empty() || !res.separate_samplers.empty() || !res.subpass_inputs.empty() ||
        !res.push_constant_buffers.empty() || !res.atomic_counters.empty() || !res.acceleration_structures.empty() ||
        !res.gl_plain_uniforms.empty() || !res.tensors.empty() || !res.shader_record_buffers.empty() ||
        !res.stage_inputs.empty() || !res.stage_outputs.empty()) {
      sh.problem = "shader declares resources the host cannot bind";
      return false;
    }
    auto hasBinding = [&](const spirv_cross::Resource& r, unsigned set, unsigned binding) {
      return reflect.get_decoration(r.id, spv::DecorationDescriptorSet) == set &&
             reflect.get_decoration(r.id, spv::DecorationBinding) == binding;
    };
    if (!hasBinding(ubo, 2, 0) || !hasBinding(res.storage_images[0], 1, 0)) {
      sh.problem = "shader changed the host's resource binding layout";
      return false;
    }
    for (std::size_t i = 0; i < sh.samplerCount(); ++i) {
      const auto found = std::find_if(res.sampled_images.begin(), res.sampled_images.end(), [&](const auto& r) {
        return r.name == sh.samplerName(i) && hasBinding(r, 0, static_cast<unsigned>(i));
      });
      if (found == res.sampled_images.end()) {
        sh.problem = "shader changed a sampled image binding";
        return false;
      }
    }
    spirv_cross::CompilerHLSL hlsl(sh.spirv);
    spirv_cross::CompilerHLSL::Options ho;
    ho.shader_model = 50;
    hlsl.set_hlsl_options(ho);
    sh.hlsl = hlsl.compile();
    spirv_cross::CompilerMSL msl(sh.spirv);
    spirv_cross::CompilerMSL::Options mo;
    mo.set_msl_version(2, 0);
    msl.set_msl_options(mo);
    // SDL_GPU's Metal table puts sampled textures first, then storage.
    // SPIRV-Cross must not choose the slots from declaration order.
    for (std::size_t i = 0; i < sh.samplerCount(); ++i) {
      spirv_cross::MSLResourceBinding b {};
      b.stage = spv::ExecutionModelGLCompute;
      b.desc_set = 0;
      b.binding = static_cast<unsigned>(i);
      b.msl_texture = static_cast<unsigned>(i);
      b.msl_sampler = static_cast<unsigned>(i);
      msl.add_msl_resource_binding(b);
    }
    spirv_cross::MSLResourceBinding outBinding {};
    outBinding.stage = spv::ExecutionModelGLCompute;
    outBinding.desc_set = 1;
    outBinding.binding = 0;
    outBinding.msl_texture = static_cast<unsigned>(sh.samplerCount());
    msl.add_msl_resource_binding(outBinding);
    sh.msl = msl.compile();
  } catch (const std::exception& e) {
    sh.problem = std::string("cross-compile error, ") + e.what();
    return false;
  }
  sh.compiled = true;
  return true;
#endif
}

// A Direct3D compute kernel for SDL's GPU renderer: SPIR-V, and Metal's language
// too when it is asked for. Its textures are read as storage ones, in the order
// SDL wants them: t0.. in set 0, the output in set 1, the constants in set 2.
std::shared_ptr<const Kernel> compiledKernel(const char* text, const char* entry, int textures, bool metal) {
  static std::mutex& keptLock = *new std::mutex();
  static auto& kept = *new std::map<std::string, std::shared_ptr<const Kernel>>();
  const std::string name = std::string(entry) + (metal ? " metal" : "");
  {
    std::lock_guard<std::mutex> hold(keptLock);
    if (const auto it = kept.find(name); it != kept.end()) return it->second;
  }
  const auto made = std::make_shared<Kernel>();
#ifndef DECKBOY_ISF
  (void) text; (void) textures;
  made->problem = "this build was made without a shader compiler (DECKBOY_ISF is off)";
#else
  {
    // glslang turns HLSL's fmod into one whose sign is the divisor's; Direct3D's
    // is the dividend's.
    std::string hlsl =
      "#define LOADS_ONLY 1\n"
      "float fmodAsDirect3D(float a, float b) { return a - b * trunc(a / b); }\n"
      "#define fmod fmodAsDirect3D\n";
    std::istringstream lines(text);
    for (std::string line; std::getline(lines, line);) {
      if (line.rfind("SamplerState ", 0) == 0) continue;
      if (line.rfind("RWTexture2D<float4> ", 0) == 0) hlsl += "[[spv::format_rgba16f]] ";
      hlsl += line + "\n";
    }
    std::lock_guard<std::mutex> hold(gCompileLock);
    if (!gInit) {
      glslang::InitializeProcess();
      gInit = true;
    }
#if defined(DECKBOY_ISF_RESOURCE_LIMITS)
    const TBuiltInResource* limits = GetDefaultResources();
#else
    static const TBuiltInResource limitsValue = makeLimits();
    const TBuiltInResource* limits = &limitsValue;
#endif
    constexpr auto messages = static_cast<EShMessages>(EShMsgSpvRules | EShMsgVulkanRules | EShMsgReadHlsl | EShMsgHlslOffsets);
    glslang::TShader shader(EShLangCompute);
    const char* source = hlsl.c_str();
    shader.setStrings(&source, 1);
    shader.setEntryPoint(entry);
    shader.setSourceEntryPoint(entry);
    shader.setEnvInput(glslang::EShSourceHlsl, EShLangCompute, glslang::EShClientVulkan, 100);
    shader.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_0);
    shader.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_0);
    shader.setResourceSetBinding({"t0", "0", "0", "t1", "0", "1", "t2", "0", "2", "u0", "1", "0", "b0", "2", "0"});
    glslang::TProgram program;
    if (!shader.parse(limits, 500, false, messages)) {
      made->problem = std::string("compile error, ") + shader.getInfoLog();
    } else {
      program.addShader(&shader);
      if (!program.link(messages) || !program.mapIO()) made->problem = std::string("link error, ") + program.getInfoLog();
      else glslang::GlslangToSpv(*program.getIntermediate(EShLangCompute), made->spirv);
    }
    if (made->problem.empty() && made->spirv.empty()) made->problem = "no SPIR-V came out";
    if (made->problem.empty() && metal) {
      try {
        spirv_cross::CompilerMSL msl(made->spirv);
        spirv_cross::CompilerMSL::Options mo;
        mo.set_msl_version(2, 0);
        msl.set_msl_options(mo);
        const auto place = [&](unsigned set, unsigned binding, unsigned slot) {
          spirv_cross::MSLResourceBinding b {};
          b.stage = spv::ExecutionModelGLCompute;
          b.desc_set = set;
          b.binding = binding;
          b.msl_texture = b.msl_buffer = b.msl_sampler = slot;
          msl.add_msl_resource_binding(b);
        };
        for (int i = 0; i < textures; ++i) place(0, static_cast<unsigned>(i), static_cast<unsigned>(i));
        place(1, 0, static_cast<unsigned>(textures));
        place(2, 0, 0);
        made->msl = msl.compile();
      } catch (const std::exception& e) {
        made->problem = std::string("cross-compile error, ") + e.what();
      }
    }
    if (made->problem.size() > 300) made->problem.resize(300);
  }
#endif
  std::lock_guard<std::mutex> hold(keptLock);
  return kept.emplace(name, made).first->second;
}

bool loadImportedImages(Shader& sh) {
  if (!sh.problem.empty()) return false;
  if (sh.imported.empty()) { sh.assetsReady = true; return true; }
  namespace fs = dbfs;
  std::error_code ec;
  fs::path folder;
  try {
    const auto sourceDir = fs::u8path(sh.path).parent_path();
    folder = fs::canonical(sourceDir.empty() ? fs::path(".") : sourceDir, ec);
  } catch (const std::exception&) {
    sh.problem = "cannot resolve shader folder";
    return false;
  }
  if (ec) { sh.problem = "cannot resolve shader folder"; return false; }
  for (auto& image : sh.imported) {
    const auto bad = [&](const std::string& why) {
      sh.problem = "imported image " + image.name + ": " + why;
      sh.assetsReady = false;
      for (auto& loaded : sh.imported) {
        std::vector<std::uint8_t>().swap(loaded.rgba);
        loaded.width = loaded.height = 0;
      }
      return false;
    };
    if (!validAssetPath(image.relativePath)) return bad("invalid file-local PATH");
    fs::path asset;
    try {
      asset = fs::canonical(folder / fs::u8path(image.relativePath), ec);
    } catch (const std::exception&) {
      return bad("cannot resolve file-local PATH");
    }
    if (ec) return bad("cannot resolve file-local PATH");
    auto f = folder.begin(), a = asset.begin();
    for (; f != folder.end() && a != asset.end() && *f == *a; ++f, ++a) {}
    if (f != folder.end() || a == asset.end()) return bad("PATH escapes shader folder");
    if (!fs::is_regular_file(asset, ec) || ec) return bad("not a regular image file");
    const auto bytes = fs::file_size(asset, ec);
    if (ec || bytes == 0 || bytes > kMaxImportedFileBytes) return bad("file exceeds 16 MiB or is unreadable");
    std::ifstream in(asset, std::ios::binary);
    if (!in) return bad("cannot read image");
    std::vector<stbi_uc> encoded(static_cast<std::size_t>(bytes) + 1);
    in.read(reinterpret_cast<char*>(encoded.data()), static_cast<std::streamsize>(encoded.size()));
    if (in.bad() || static_cast<std::uintmax_t>(in.gcount()) != bytes) return bad("file changed while reading");
    int w = 0, h = 0, channels = 0;
    if (!stbi_info_from_memory(encoded.data(), static_cast<int>(bytes), &w, &h, &channels) ||
        w < 1 || h < 1 || w > kMaxImportedDimension || h > kMaxImportedDimension) {
      return bad("not a supported PNG/JPEG or exceeds 2048 x 2048");
    }
    // Decode memory only; the codec cannot follow additional file references.
    std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels(
      stbi_load_from_memory(encoded.data(), static_cast<int>(bytes), &w, &h, &channels, 4), stbi_image_free);
    if (!pixels || w < 1 || h < 1 || w > kMaxImportedDimension || h > kMaxImportedDimension) {
      return bad("PNG/JPEG decode failed");
    }
    image.width = w;
    image.height = h;
    const std::size_t row = static_cast<std::size_t>(w) * 4;
    image.rgba.resize(row * static_cast<std::size_t>(h));
    for (int y = 0; y < h; ++y) {
      std::memcpy(image.rgba.data() + static_cast<std::size_t>(h - 1 - y) * row,
                  pixels.get() + static_cast<std::size_t>(y) * row, row);
    }
  }
  sh.assetsReady = true;
  return true;
}

std::shared_ptr<const Shader> loadShader(const std::string& path) {
  namespace fs = dbfs;
  std::error_code ec;
  const auto fsPath = fs::u8path(path);
  // Do not open devices, directories or named pipes from a show path.
  if (!fs::is_regular_file(fsPath, ec) || ec) {
    auto sh = std::make_shared<Shader>();
    sh->path = path;
    sh->problem = "cannot open " + path;
    return sh;
  }
  const auto size = fs::file_size(fsPath, ec);
  const auto when = ec ? fs::file_time_type() : fs::last_write_time(fsPath, ec);
  const std::string stamp = std::to_string(static_cast<long long>(size)) + ":" +
                            std::to_string(static_cast<long long>(when.time_since_epoch().count()));
  auto ticket = gShaderCache.begin(path, stamp);
  if (auto cached = ticket.cachedShader()) return cached;
  std::shared_ptr<Shader> sh;
  std::ifstream in(fsPath, std::ios::binary);
  if (!ec && size > kMaxShaderBytes) {
    sh = std::make_shared<Shader>();
    sh->path = path;
    sh->problem = "shader exceeds the 1 MiB source limit";
  } else if (!in) {
    sh = std::make_shared<Shader>();
    sh->path = path;
    sh->problem = "cannot open " + path;
  } else {
    // Bound the actual read too: the file can grow after the size lookup.
    std::string source(kMaxShaderBytes + 1, '\0');
    in.read(source.data(), static_cast<std::streamsize>(source.size()));
    source.resize(static_cast<std::size_t>(in.gcount()));
    if (in.bad()) {
      sh = std::make_shared<Shader>();
      sh->path = path;
      sh->problem = "cannot read " + path;
    } else {
      sh = parseShader(source, path);
      if (sh->problem.empty() && compileShader(*sh)) loadImportedImages(*sh);
    }
  }
  return gShaderCache.finish(ticket, std::move(sh));
}

namespace project_assets {
std::shared_ptr<const Shader> loadBoundShader(const std::string& cuePath,
                                             const std::shared_ptr<const Resolution>& binding) {
  const auto path = boundPath(cuePath, binding);
  if (!path.empty() || !isProjectRelative(cuePath)) return loadShader(path);
  auto sh = std::make_shared<Shader>();
  sh->path = cuePath;
  sh->problem = binding && binding->cuePath == cuePath && !binding->problem.empty()
    ? binding->problem : "project-relative shader must be resolved by opening its show";
  return sh;
}

Manifest inspect(const std::string& shaderFile) {
  Manifest out;
  const auto bad = [&](const std::string& why) {
    out.problem = why;
    out.files.clear();
    return out;
  };
  namespace fs = dbfs;
  try {
    std::error_code ec;
    const auto path = fs::u8path(shaderFile);
    const auto parent = path.parent_path();
    const auto folder = fs::canonical(parent.empty() ? fs::path(".") : parent, ec);
    if (ec) return bad("cannot resolve shader folder");
    const auto source = fs::canonical(path, ec);
    if (ec || !fs::is_regular_file(source, ec) || ec) return bad("shader is not a regular file");
    const auto bytes = fs::file_size(source, ec);
    if (ec || bytes > kMaxShaderBytes) return bad("shader is unreadable or exceeds the source limit");
    std::ifstream in(source, std::ios::binary);
    if (!in) return bad("cannot read shader");
    std::string text(static_cast<std::size_t>(bytes) + 1, '\0');
    in.read(text.data(), static_cast<std::streamsize>(text.size()));
    if (in.bad() || static_cast<std::uintmax_t>(in.gcount()) != bytes) return bad("shader changed while reading");
    text.resize(static_cast<std::size_t>(bytes));
    const auto shader = parseShader(text, shaderFile);
    if (!shader->problem.empty() || !loadImportedImages(*shader)) return bad(shader->problem);
    const auto filename = path.filename().generic_string();
    if (!detail::relativeName(filename)) return bad("shader filename is not portable");
    out.files.push_back({filename, source.string()});
    std::set<std::string> seen {filename};
    // A full-path case fold alone misses file/directory conflicts such as
    // "A.png" and "a.png/inside.png", or two spellings of the same directory.
    // Both work on a case-sensitive source disk but cannot be moved intact
    // through a case-insensitive bundle filesystem.
    std::map<std::string,std::pair<std::string,bool>> portableNodes;
    const auto portableName=[&](const std::string& relative) {
      std::string prefix,component;
      std::istringstream parts(relative);
      while(std::getline(parts,component,'/')) {
        if(!prefix.empty()) {prefix+='/';}
        prefix+=component;
        const bool file=prefix==relative;
        const auto folded=detail::asciiFold(prefix);
        auto [entry,inserted]=portableNodes.emplace(folded,std::make_pair(prefix,file));
        if(!inserted && entry->second!=std::make_pair(prefix,file)) {return false;}
      }
      return true;
    };
    if(!portableName(filename)) {return bad("shader filename is not portable");}
    for (const auto& image : shader->imported) {
      // Existing shaders may use ./ prefixes. Normalize them, but never
      // change their actual relative destination after joining the folder.
      const auto relative = fs::u8path(image.relativePath).lexically_normal().generic_string();
      if (!detail::relativeName(relative)) return bad("imported image path is not portable: " + image.name);
      const auto asset = fs::canonical(folder / fs::u8path(relative), ec);
      if (ec || !detail::below(folder, asset) || !fs::is_regular_file(asset, ec) || ec)
        return bad("imported image escapes shader folder: " + image.name);
      if (seen.insert(relative).second) {
        if (!portableName(relative))
          return bad("case-insensitive asset destination collision: " + relative);
        out.files.push_back({relative, asset.string()});
      } else if (relative == filename)
        return bad("imported image collides with shader filename");
    }
  } catch (const std::exception&) {
    return bad("could not inspect shader assets");
  }
  return out;
}
} // namespace project_assets

void forgetShaders() { gShaderCache.clear(); }
void forgetShader(const std::string& path) { gShaderCache.forget(path); }

void defaultsFor(const Shader& shader, std::vector<float>& flat) {
  flat.assign(shader.inputs.size() * 4, 0.0f);
  for (std::size_t i = 0; i < shader.inputs.size(); ++i)
    for (int c = 0; c < 4; ++c) flat[i * 4 + static_cast<std::size_t>(c)] = shader.inputs[i].def[c];
}

Date dateAt(std::time_t timestamp) {
  std::tm local {};
#ifdef _WIN32
  if (localtime_s(&local, &timestamp) != 0) return {};
#else
  if (!localtime_r(&timestamp, &local)) return {};
#endif
  return { static_cast<float>(local.tm_year + 1900), static_cast<float>(local.tm_mon + 1),
           static_cast<float>(local.tm_mday),
           static_cast<float>(local.tm_hour * 3600 + local.tm_min * 60 + local.tm_sec) };
}

void FrameClock::reset() {
  started_ = false;
  cueId_.clear();
  shaderId_ = 0;
  moment_ = {};
}

FrameMoment FrameClock::sample(const std::string& cueId, std::uint64_t shaderId,
                               double time, std::time_t timestamp,
                               std::shared_ptr<const SpectrumFrame> spectrum) {
  if (!std::isfinite(time)) {
    reset();
    return {};
  }
  if (!started_ || cueId_ != cueId || shaderId_ != shaderId || time < moment_.time) {
    reset();
    started_ = true;
    cueId_ = cueId;
    shaderId_ = shaderId;
    static std::atomic<std::uint64_t> activation {0};
    moment_.generation = activation.fetch_add(1, std::memory_order_relaxed) + 1;
    moment_.time = time;
    moment_.date = dateAt(timestamp);
    moment_.spectrum = std::move(spectrum);
  } else if (time > moment_.time) {
    moment_.delta = time - moment_.time;
    moment_.time = time;
    ++moment_.frame;
    moment_.date = dateAt(timestamp);
    moment_.spectrum = std::move(spectrum);
  }
  return moment_;
}

void packUniforms(const Shader& shader, const std::vector<float>& value, double time, double delta,
                  std::int64_t frame, int width, int height, const Date& date, std::vector<std::uint8_t>& out) {
  out.assign(static_cast<std::size_t>(std::max(shader.uniformBytes, 48)), 0);
  auto putF = [&](int off, float v) { if (off >= 0 && off + 4 <= static_cast<int>(out.size())) std::memcpy(out.data() + off, &v, 4); };
  auto putI = [&](int off, std::int32_t v) { if (off >= 0 && off + 4 <= static_cast<int>(out.size())) std::memcpy(out.data() + off, &v, 4); };
  putF(0, static_cast<float>(time));
  putF(4, static_cast<float>(delta));
  putI(8, static_cast<std::int32_t>(frame));
  putI(12, 0);
  putF(16, static_cast<float>(width));
  putF(20, static_cast<float>(height));
  for (int c = 0; c < 4; ++c) putF(32 + c * 4, date[static_cast<std::size_t>(c)]);
  for (std::size_t i = 0; i < shader.inputs.size(); ++i) {
    const Input& in = shader.inputs[i];
    if (in.offset < 0) continue;
    const float* v = i * 4 + 3 < value.size() ? &value[i * 4] : in.def;
    switch (in.type) {
      case InputType::Float: putF(in.offset, v[0]); break;
      case InputType::Color:
        for (int c = 0; c < 4; ++c) putF(in.offset + c * 4, v[c]);
        break;
      case InputType::Point2D:
        putF(in.offset, v[0]);
        putF(in.offset + 4, v[1]);
        break;
      case InputType::Long: putI(in.offset, static_cast<std::int32_t>(std::lround(v[0]))); break;
      default: putI(in.offset, v[0] >= 0.5f ? 1 : 0); break;
    }
  }
}

}  // namespace deckboy::isf

namespace deckboy::matte_wipe {
std::shared_ptr<const Asset> loadAsset(const std::string& path) {
  auto out=std::make_shared<Asset>();
  out->path=path;
  // Undo snapshots and active TAKEs can retain an asset no longer in the
  // current show. Charge every live allocation, including these owners.
  auto admit=[&]() -> std::shared_ptr<const Asset> {
    if(!out->ok())return out;
    static std::mutex lock;
    static std::vector<std::weak_ptr<const Asset>> live;
    std::lock_guard<std::mutex> hold(lock);
    std::size_t bytes=out->bytes;
    for(auto it=live.begin();it!=live.end();) {
      if(auto a=it->lock()){bytes+=a->bytes;++it;}else it=live.erase(it);
    }
    if(bytes>64u*1024u*1024u || live.size()>=16) {
      out->problem="live matte asset budget exceeded (including undo and held TAKEs)";
      std::vector<std::uint8_t>().swap(out->rgba);out->shader.reset();out->bytes=0;
    } else live.emplace_back(out);
    return out;
  };
  try {
    const auto file=dbfs::u8path(path);
    std::error_code ec;
    if(!dbfs::is_regular_file(file,ec) || ec) {out->problem="matte file is missing";return out;}
    std::string ext=file.extension().string();
    std::transform(ext.begin(),ext.end(),ext.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
    if(ext==".fs"||ext==".frag"||ext==".glsl") {
      const auto sh=isf::loadShader(path);
      if(!sh || !sh->ok()) {out->problem=sh?sh->problem:"shader unavailable";return out;}
      // A matte has its own explicit generated clock. Audio-input fields
      // need a separately pinned publisher and are not yet available here.
      if(sh->audioFftWidth) {out->problem="matte shader cannot use audioFFT yet";return out;}
      const std::size_t code=sh->spirv.size()*sizeof(std::uint32_t)+sh->hlsl.size()+sh->msl.size()+sh->glsl.size()+sh->dxil.size();
      out->bytes=code;
      for(const auto& a:sh->imported) out->bytes+=a.rgba.size();
      if(out->bytes>32u*1024u*1024u) {out->problem="matte shader exceeds 32 MiB asset budget";return out;}
      out->shader=sh;return admit();
    }
    if(ext!=".png" && ext!=".jpg" && ext!=".jpeg") {out->problem="matte must be PNG/JPEG or an ISF shader";return out;}
    // Same production import decoder: bounded local regular file, at most
    // 16 MiB encoded and 2048x2048 decoded; no process/network fallback.
    isf::Shader one;one.path=(file.parent_path()/".matte-source.fs").string();
    isf::ImportedImage image;image.name="matte";image.relativePath=file.filename().string();
    one.imported.push_back(std::move(image));
    if(!isf::loadImportedImages(one)) {out->problem=one.problem;return out;}
    auto& pixels=one.imported[0];
    out->width=pixels.width;out->height=pixels.height;out->rgba=std::move(pixels.rgba);
    const auto row=std::size_t(out->width)*4;
    // ISF imports are bottom-first. The transition texture is top-first.
    for(int y=0;y<out->height/2;++y)
      std::swap_ranges(out->rgba.begin()+std::size_t(y)*row,out->rgba.begin()+std::size_t(y+1)*row,
                       out->rgba.begin()+std::size_t(out->height-1-y)*row);
    out->bytes=out->rgba.size();
  } catch(const std::exception&) {
    out->problem="matte file could not be prepared";
    std::vector<std::uint8_t>().swap(out->rgba);out->shader.reset();out->bytes=0;
  }
  return admit();
}
} // namespace deckboy::matte_wipe
