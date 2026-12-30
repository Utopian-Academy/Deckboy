// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#include "engine/isf.hpp"
#include "core/fs.hpp"
#include <cmath>
#include <cstring>
#include <limits>
#include <iterator>
#include <iostream>
#include <fstream>
#include <string>

namespace isf = deckboy::isf;
int main(int argc, char** argv) {
  unsigned fails = 0, checks = 0;
  auto expect = [&](bool result, const std::string& label) {
    ++checks;
    if (!result) ++fails;
    std::cout << (result ? "ok    " : "FAIL  ") << label << '\n';
  };
  const std::string main = "\nvoid main() { gl_FragColor=vec4(1.0); }\n";
  auto parse = [&](const std::string& header) { return isf::parseShader("/*" + header + "*/" + main, "test.fs"); };
  auto reject = [&](const std::string& header, const std::string& label) {
    expect(!parse(header)->problem.empty(), label);
  };
  const auto good = parse("{\"INPUTS\":[{\"NAME\":\"speed\",\"TYPE\":\"float\",\"DEFAULT\":0.5,},], // trailing comma and comment\n}");
  expect(good->problem.empty() && good->inputs.size() == 1 && good->inputs[0].def[0] == 0.5f,
         "ISF accepts valid headers with comments and trailing commas");
  expect(good->glsl.find("isf_shader_main();") != std::string::npos &&
         good->glsl.find("#define iTime") == std::string::npos, "old ISF wrapper is retained");
  reject("{} true", "trailing JSON content is refused");
  reject("{\"DESCRIPTION\":\"a\" \"CREDIT\":\"b\"}", "object requires a comma");
  reject("{\"CATEGORIES\":[\"a\" \"b\"]}", "array requires a comma");
  reject("{\"DESCRIPTION\":\"a\",\"DESCRIPTION\":\"b\"}", "duplicate JSON key refused");
  reject("{\"nested\":" + std::string(100, '[') + "0" + std::string(100, ']') + "}", "deep JSON refused");
  reject("{\"INPUTS\":[{\"NAME\":\"speed\",\"TYPE\":\"float\",\"DEFAULT\":NaN}]}", "nonfinite number refused");
  reject("{\"INPUTS\":[{\"NAME\":\"speed\",\"TYPE\":\"float\",\"DEFAULT\":1e100}]}", "float overflow refused");
  reject("{\"INPUTS\":[{\"NAME\":\"k\",\"TYPE\":\"long\",\"VALUES\":[2147483648]}]}", "oversized choice refused");
  reject("{\"INPUTS\":[{\"NAME\":\"k\",\"TYPE\":\"long\",\"VALUES\":[2147483647]}]}", "choice not representable in float settings refused");
  reject("{\"INPUTS\":[{\"NAME\":\"k\",\"TYPE\":\"long\",\"VALUES\":[1,3],\"DEFAULT\":2}]}", "choice default outside choices refused");
  reject("{\"INPUTS\":[{\"NAME\":\"TIME\",\"TYPE\":\"float\"}]}", "reserved input name refused");
  reject("{\"INPUTS\":[{\"NAME\":\"n\",\"TYPE\":\"float\"},{\"NAME\":\"n\",\"TYPE\":\"bool\"}]}", "duplicate input name refused");
  std::string many = "{\"INPUTS\":[";
  for (unsigned i = 0; i < 32; ++i) {
    if (i) many += ',';
    many += "{\"NAME\":\"n" + std::to_string(i) + "\",\"TYPE\":\"float\"}";
  }
  expect(parse(many + "]}")->inputs.size() == 32, "32 inputs accepted");
  reject(many + ",{\"NAME\":\"n32\",\"TYPE\":\"float\"}]}", "33 inputs refused");
  expect(!isf::parseShader("/*{}*/" + std::string(1024 * 1024, ' '), "large.fs")->problem.empty(), "oversize source refused");
  expect(!isf::parseShader(std::string("/*{}*/\0", 7) + main, "nul.fs")->problem.empty(), "NUL source refused");
  const std::string toy = "// User-provided Image tab\nvoid mainImage(out vec4 col, in vec2 pos) {\n  col = vec4(pos / iResolution.xy, iTime + float(iFrame) + iFrameRate + iTimeDelta, 1.0);\n}\n";
  const auto raw = isf::parseShader(toy, "user.frag");
  expect(raw->problem.empty() && raw->glsl.find("mainImage(isf_FragColor, isf_FragCoord.xy)") != std::string::npos &&
         raw->glsl.find("#define iResolution vec3(RENDERSIZE, 1.0)") != std::string::npos &&
         raw->glsl.find("#line 1\n" + toy) != std::string::npos, "raw Shadertoy Image wrapper and original line positions");
  expect(isf::parseShader(toy, "user.GLSL")->problem.empty(), "uppercase GLSL extension accepts Image code");
  expect(!isf::parseShader(toy, "user.fs")->problem.empty(), "ISF file still requires header");
  expect(isf::parseShader("/*{}*/" + main, "user.frag")->glsl.find("isf_shader_main();") != std::string::npos,
         "ISF header retains ISF in frag file");
  expect(!isf::parseShader("/*{malformed}*/" + toy, "user.frag")->problem.empty(), "bad ISF header is not disguised as Shadertoy");
  expect(parse("{\"DESCRIPTION\":\"\\u0416 \\uD83D\\uDE00\"}")->description == "\xD0\x96 \xF0\x9F\x98\x80",
         "JSON Unicode escapes preserve UTF-8 metadata and filenames");
  reject("{\"DESCRIPTION\":\"\\uD800x\"}", "invalid surrogate pair is refused");
  reject("{\"DESCRIPTION\":\"\\u12xy\"}", "invalid Unicode hex is refused");
  reject("{\"DESCRIPTION\":\"\\q\"}", "unknown JSON escape is refused");
  const auto imported = parse("{\"IMPORTED\":{\"plate\":{\"PATH\":\"images/plate.png\"}}}");
  expect(imported->problem.empty() && !imported->assetsReady && imported->imported.size() == 1 &&
         imported->glsl.find("layout(set = 0, binding = 0) uniform sampler2D plate;") != std::string::npos &&
         imported->glsl.find("#define IMG_PIXEL") != std::string::npos, "ISF imported image becomes a declared sampler, not a float");
  reject("{\"IMPORTED\":{\"plate\":{\"PATH\":\"../secret.png\"}}}", "parent directory imports refused");
  reject("{\"IMPORTED\":{\"plate\":{\"PATH\":\"/absolute.png\"}}}", "absolute imports refused");
  reject("{\"IMPORTED\":{\"plate\":{\"PATH\":\"https://example.invalid/image.png\"}}}", "network imports refused");
  reject("{\"INPUTS\":[{\"NAME\":\"plate\",\"TYPE\":\"float\"}],\"IMPORTED\":{\"plate\":{\"PATH\":\"plate.png\"}}}",
         "texture/scalar binding collision refused");
  reject("{\"IMPORTED\":{\"a\":{\"PATH\":\"a.png\"},\"b\":{\"PATH\":\"b.png\"},\"c\":{\"PATH\":\"c.png\"},\"d\":{\"PATH\":\"d.png\"},\"e\":{\"PATH\":\"e.png\"}}}",
         "import count bound enforced");
  isf::FrameClock clock, other;
  const std::time_t stamp = 1798233600;
  const auto first = clock.sample("shared-id", 1, 23.0, stamp);
  const auto second = clock.sample("shared-id", 1, 23.016, stamp + 1);
  const auto redraw = clock.sample("shared-id", 1, 23.016, stamp + 2);
  const auto independent = other.sample("shared-id", 1, 23.016, stamp + 2);
  expect(first.time == 23.0 && first.frame == 0 && first.delta == 0 && first.date == isf::dateAt(stamp),
         "first frame has zero delta, stable DATE, and preserves existing TIME origin");
  expect(second.frame == 1 && std::abs(second.delta - 0.016) < 1e-10,
         "frame advances once at a new time");
  expect(redraw.frame == second.frame && redraw.delta == second.delta && redraw.date == second.date,
         "same logical moment repeats its timing and date, even after wall clock changes");
  expect(independent.frame == 0 && independent.delta == 0, "different engines sharing cue id do not share clocks");
  const auto rewind = clock.sample("shared-id", 1, 20.0, stamp + 3);
  expect(rewind.frame == 0 && rewind.delta == 0 && rewind.time == 20.0, "rewind resets frame state");
  clock.sample("shared-id", 1, 21.0, stamp + 3);
  const auto reloaded = clock.sample("shared-id", 2, 22.0, stamp + 4);
  expect(reloaded.frame == 0 && reloaded.delta == 0, "shader revision starts a new clock");
  clock.sample("shared-id", 2, 23.0, stamp + 4);
  expect(clock.sample("different-cue", 2, 24.0, stamp + 5).frame == 0, "cue change starts a new clock");
  clock.sample("different-cue", 2, 25.0, stamp + 5);
  clock.reset();
  expect(clock.sample("different-cue", 2, 26.0, stamp + 5).frame == 0, "same cue re-take resets explicit activation");
  clock.sample("different-cue", 2, std::numeric_limits<double>::quiet_NaN(), stamp);
  expect(clock.sample("different-cue", 2, 27.0, stamp).frame == 0, "invalid time cannot poison later cue moments");
  std::vector<std::uint8_t> full, desk;
  isf::packUniforms(*raw, {}, second.time, second.delta, second.frame, 1920, 1080, second.date, full);
  isf::packUniforms(*raw, {}, redraw.time, redraw.delta, redraw.frame, 640, 360, redraw.date, desk);
  expect(full.size() >= 48 && desk.size() >= 48 && std::memcmp(full.data(), desk.data(), 16) == 0 &&
         std::memcmp(full.data() + 32, desk.data() + 32, 16) == 0 &&
         std::memcmp(full.data() + 32, second.date.data(), 16) == 0 &&
         std::memcmp(full.data() + 16, desk.data() + 16, 8) != 0,
         "full and desk uniforms carry identical timing/DATE and their own raster sizes");
  if (argc >= 2) {
    const dbfs::path large = dbfs::u8path(argv[1]);
    { std::ofstream out(large, std::ios::binary); out << std::string(1024 * 1024 + 1, ' '); }
    expect(isf::loadShader(large.string())->problem.find("1 MiB") != std::string::npos, "actual oversized file rejected");
    expect(isf::loadShader(large.parent_path().string())->problem.find("cannot open") != std::string::npos, "directory shader path rejected");
    std::error_code ec;
    dbfs::remove(large, ec);
  }
  if (argc >= 3) {
    const dbfs::path shaderPath = dbfs::u8path(argv[2]);
    std::ifstream fixture(shaderPath, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(fixture)), std::istreambuf_iterator<char>());
    auto asset = isf::parseShader(text, shaderPath.string());
    const bool ready = isf::loadImportedImages(*asset);
    const std::vector<std::uint8_t> expected {
      0,255,255,255, 255,0,255,128, 255,255,0,255,
      255,0,0,255, 0,255,0,255, 0,0,255,255
    };
    expect(ready && asset->assetsReady && asset->imported.size() == 2 && asset->imported[0].width == 3 &&
           asset->imported[0].height == 2 && asset->imported[0].rgba == expected &&
           asset->imported[1].width == 1 && asset->imported[1].height == 1 &&
           asset->imported[1].rgba == std::vector<std::uint8_t>({17,79,203,255}),
           "real PNG decode preserves every exact bottom-first RGBA pixel, including alpha");
    auto absent = isf::parseShader("/*{\"IMPORTED\":{\"plate\":{\"PATH\":\"absent.png\"}}}*/" + main, shaderPath.string());
    expect(!isf::loadImportedImages(*absent) && !absent->assetsReady && absent->problem.find("plate") != std::string::npos,
           "missing asset fails with a named problem, not a black sampler");
    const auto scratch = dbfs::u8path(argv[1]).parent_path() / "isf-parser-import-scratch";
    const auto link = scratch / "isf-parser-escape.png";
    std::error_code ec;
    dbfs::create_directories(scratch, ec);
    dbfs::remove(link, ec);
    dbfs::create_symlink(dbfs::canonical(shaderPath.parent_path() / "imported_texture.png", ec), link, ec);
    if (!ec) {
      auto escaped = isf::parseShader("/*{\"IMPORTED\":{\"plate\":{\"PATH\":\"isf-parser-escape.png\"}}}*/" + main,
                                      (scratch / "shader.fs").string());
      expect(!isf::loadImportedImages(*escaped) && escaped->problem.find("escapes") != std::string::npos,
             "symlink outside shader folder is rejected");
      dbfs::remove(link, ec);
    } else {
      std::cout << "SKIP  symlink creation not permitted on this test filesystem\n";
    }
    const auto malformed = scratch / "isf-parser-malformed.png";
    { std::ofstream out(malformed, std::ios::binary); out << "not an image"; }
    auto invalid = isf::parseShader("/*{\"IMPORTED\":{\"plate\":{\"PATH\":\"isf-parser-malformed.png\"}}}*/" + main,
                                    (scratch / "shader.fs").string());
    expect(!isf::loadImportedImages(*invalid) && !invalid->assetsReady, "malformed image is refused");
    dbfs::remove(malformed, ec);
    dbfs::remove(scratch, ec);
  }
  // The compiler-enabled app smoke/GPU check cover actual SPIR-V/HLSL/MSL and
  // pixels; this target intentionally needs no GPU, SDL or shader compiler.
  std::cout << checks - fails << '/' << checks << " checks passed\n";
  return fails ? 1 : 0;
}
