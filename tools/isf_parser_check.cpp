// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#include "engine/isf.hpp"
#include "engine/isf_audio.hpp"
#include "core/fs.hpp"
#include <cmath>
#include <cstring>
#include <limits>
#include <iterator>
#include <iostream>
#include <fstream>
#include <string>
#include <vector>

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
  // Headers that ran before stay running: shows hold shaders typed by hand.
  const std::string knob = "\"INPUTS\":[{\"NAME\":\"speed\",\"TYPE\":\"float\",\"DEFAULT\":0.5}]";
  auto keeps = [&](const std::string& header, const std::string& label) {
    const auto sh = parse(header);
    expect(sh->problem.empty() && sh->inputs.size() == 1 && sh->inputs[0].def[0] == 0.5f, label);
  };
  keeps("{" + knob + "} written by hand", "words after the header are let be");
  keeps("{\"DESCRIPTION\":\"a\" \"CREDIT\":\"b\" " + knob + "}", "a missing comma between names is let be");
  keeps("{\"CATEGORIES\":[\"a\" \"b\"]," + knob + "}", "a missing comma in a list is let be");
  keeps("{\"DESCRIPTION\":\"two\n\tlines\"," + knob + "}", "a line break and a tab inside a description are let be");
  keeps("{\"DESCRIPTION\":\"C:\\Shaders \\q\"," + knob + "}", "an unknown escape reads as the letter itself");
  keeps("{\"DESCRIPTION\":\"\\uD800x \\u12xy\"," + knob + "}", "a broken Unicode escape reads as a question mark");
  expect(parse("{\"DESCRIPTION\":\"a\",\"DESCRIPTION\":\"b\"}")->description == "a", "a name given twice keeps the first, as before");
  {
    const auto sh = parse("{\"INPUTS\":[{\"NAME\":\"k\",\"TYPE\":\"long\",\"VALUES\":[1,3.5],\"DEFAULT\":2}]}");
    expect(sh->problem.empty() && sh->inputs[0].def[0] == 2.0f && sh->inputs[0].values == std::vector<int>({1, 3}),
           "a choice whose default is not on its list still starts there");
  }
  reject("{\"DESCRIPTION\":\"a\"", "a header that never ends is refused");
  reject("{\"nested\":" + std::string(100, '[') + "0" + std::string(100, ']') + "}", "deep JSON refused");
  reject("{\"INPUTS\":[{\"NAME\":\"speed\",\"TYPE\":\"float\",\"DEFAULT\":NaN}]}", "nonfinite number refused");
  reject("{\"INPUTS\":[{\"NAME\":\"speed\",\"TYPE\":\"float\",\"DEFAULT\":1e100}]}", "float overflow refused");
  reject("{\"INPUTS\":[{\"NAME\":\"k\",\"TYPE\":\"long\",\"VALUES\":[2147483648]}]}", "oversized choice refused");
  reject("{\"INPUTS\":[{\"NAME\":\"k\",\"TYPE\":\"long\",\"VALUES\":[2147483647]}]}", "choice not representable in float settings refused");
  reject("{\"INPUTS\":[{\"NAME\":\"TIME\",\"TYPE\":\"float\"}]}", "reserved input name refused");
  reject("{\"INPUTS\":[{\"NAME\":\"n\",\"TYPE\":\"float\"},{\"NAME\":\"n\",\"TYPE\":\"bool\"}]}", "duplicate input name refused");
  expect(parse(R"({"PASSES":[{}]})")->problem.empty(), "explicit single default pass remains supported");
  expect(parse(R"({"PASSES":[{"PERSISTENT":false,"FLOAT":0,"WIDTH":"$WIDTH","HEIGHT":"$HEIGHT"}]})")->problem.empty(),
         "normal precision/full-size single pass remains supported");
  reject(R"({"PASSES":[{"PERSISTENT":1}]})", "numeric persistent flag is refused");
  reject(R"({"PASSES":[{"PERSISTENT":true}]})", "boolean persistent flag is refused");
  reject(R"({"PASSES":[{"FLOAT":1}]})", "numeric float target is refused");
  reject(R"({"PASSES":[{"FLOAT":true}]})", "boolean float target is refused");
  reject(R"({"PASSES":[{"WIDTH":"$WIDTH/2.0"}]})", "non-default pass width is refused");
  reject(R"({"PASSES":[{"HEIGHT":"$HEIGHT/2.0"}]})", "non-default pass height is refused");
  reject(R"({"PASSES":[{"FLOAT":"true"}]})", "malformed precision flag is refused");
  reject(R"({"PASSES":[{"PERSISTENT":"true"}]})", "malformed persistent flag is refused");
  reject(R"({"PASSES":{}})", "malformed passes metadata is refused");
  reject(R"({"PASSES":[7]})", "pass must be an object");
  reject(R"({"PASSES":[{},{}]})", "multiple passes remain refused");
  auto fft = parse(R"({"INPUTS":[{"NAME":"fft","TYPE":"audioFFT"},{"NAME":"speed","TYPE":"float"}]})");
  expect(fft->problem.empty() && fft->audioFftWidth == 512 && fft->samplerCount() == 1 &&
         fft->inputs.size() == 1 && fft->samplerName(0) == "fft" &&
         fft->glsl.find("binding = 0) uniform sampler2D fft;") != std::string::npos &&
         fft->glsl.find("#define IMG_PIXEL") != std::string::npos,
         "audioFFT is a standard automatic sampler, not a cue scalar");
  fft = parse(R"({"INPUTS":[{"NAME":"fft","TYPE":"audioFFT","MAX":16}],"IMPORTED":{"other":{"PATH":"image.png"}}})");
  expect(fft->problem.empty() && fft->audioFftWidth == 16 && fft->samplerCount() == 2 &&
         fft->samplerName(0) == "other" && fft->samplerName(1) == "fft",
         "imported still and audioFFT retain distinct ordered bindings");
  reject(R"({"INPUTS":[{"NAME":"one","TYPE":"audioFFT"},{"NAME":"two","TYPE":"audioFFT"}]})", "second audioFFT refused");
  reject(R"({"INPUTS":[{"NAME":"fft","TYPE":"audioFFT","MAX":513}]})", "unbounded FFT width refused");
  reject(R"({"INPUTS":[{"NAME":"fft","TYPE":"audioFFT","MAX":3.5}]})", "fractional FFT width refused");
  reject(R"({"INPUTS":[{"NAME":"fft","TYPE":"audioFFT","MAX":"16"}]})", "string FFT max refused");
  reject(R"({"INPUTS":[{"NAME":"fft","TYPE":"audioFFT","MAX":0}]})", "zero FFT max refused");
  reject(R"({"INPUTS":[{"NAME":"fft","TYPE":"audioFFT"}],"IMPORTED":{"fft":{"PATH":"image.png"}}})", "FFT and imported duplicate name refused");
  isf::Shader invalidTexture;
  invalidTexture.compiled = true;
  invalidTexture.audioFftWidth = 513; invalidTexture.audioFftName = "fft";
  const bool invalidWidth = !invalidTexture.ok();
  invalidTexture.audioFftWidth = 16; invalidTexture.audioFftName.clear();
  expect(invalidWidth && !invalidTexture.ok(), "direct host-created shader cannot bypass sampler bounds");

  isf::SpectrumPcm pcm;
  pcm.frames = isf::kSpectrumFrames;
  pcm.revision = 1;
  for (std::size_t i = 0; i < pcm.frames; ++i) {
    const double phase = 6.283185307179586 * i / pcm.frames;
    pcm.samples[i * 2] = static_cast<std::int16_t>(std::lround(26214.0 * std::sin(32.0 * phase)));
    pcm.samples[i * 2 + 1] = static_cast<std::int16_t>(std::lround(16384.0 * std::sin(352.0 * phase)));
  }
  isf::SpectrumFrame bins;
  std::array<std::complex<double>, isf::kSpectrumFrames> scratch {};
  isf::calculateSpectrum(pcm, bins, scratch);
  expect(std::abs(bins.bins[0][32] - 0.8f) < 0.002f && std::abs(bins.bins[1][352] - 0.5f) < 0.002f,
         "actual Hann FFT follows independent bin-centred stereo amplitudes");
  expect(bins.bins[0][352] < 0.001f && bins.bins[1][32] < 0.001f,
         "audioFFT channels never mono-fold or cross-contaminate");
  std::array<std::uint8_t, isf::kSpectrumTextureBytes> texture {};
  isf::spectrumTexture(&bins, 16, texture);
  auto rgba = [&](unsigned x, unsigned y, unsigned c) { return texture[(y * 16 + x) * 4 + c]; };
  expect(rgba(1, 0, 0) >= 203 && rgba(11, 1, 0) >= 127 && rgba(11, 0, 0) == 0 &&
         rgba(1, 1, 0) == 0 && rgba(1, 0, 0) == rgba(1, 0, 1) &&
         rgba(1, 0, 0) == rgba(1, 0, 2) && rgba(1, 0, 3) == 255,
         "bounded RGBA8 texture retains channel order, grouped peaks and opaque alpha");
  isf::spectrumTexture(nullptr, 16, texture);
  bool black = true;
  for (unsigned i = 0; i < 16 * 2 * 4; ++i) black &= texture[i] == (i % 4 == 3 ? 255 : 0);
  expect(black, "missing/stale audio is opaque black");
  isf::SpectrumPcm nyquist;
  nyquist.frames = isf::kSpectrumFrames;
  for (std::size_t i = 0; i < nyquist.frames; ++i) {
    nyquist.samples[i * 2] = 16384;
    nyquist.samples[i * 2 + 1] = i % 2 ? -16384 : 16384;
  }
  isf::calculateSpectrum(nyquist, bins, scratch);
  expect(std::abs(bins.bins[0][0] - 0.5f) < 0.002f && std::abs(bins.bins[1][512] - 0.5f) < 0.002f,
         "FFT exposes DC and Nyquist without doubling them");
  isf::spectrumTexture(&bins, 16, texture);
  expect(rgba(0, 0, 0) >= 127 && rgba(15, 1, 0) >= 127, "last grouped bin includes Nyquist");

  isf::SpectrumHistory hist;
  hist.push(pcm.samples.data(), 512, 7, 100);
  hist.push(pcm.samples.data()+1024, 512, 7, 110);
  auto kept = hist.read(7, 120);
  expect(kept.frames == 1024 && kept.samples == pcm.samples, "fixed bounded history assembles short played chunks");
  hist.push(nyquist.samples.data(), nyquist.frames, 7, 130);
  expect(hist.read(7, 131).samples == nyquist.samples, "history keeps actual newest 1024 stereo frames");
  expect(!hist.read(7, 281).frames && !hist.read(8, 131).frames, "stale or different playlist never leaks audio");
  hist.push(pcm.samples.data(), 3, 8, 132);
  expect(hist.read(8, 133).frames == 3 && !hist.read(7, 133).frames, "focus/source change resets history");
  hist.push(pcm.samples.data()+6, 2, 8, 400);
  expect(hist.read(8, 400).frames == 2, "gap discards old history rather than joining discontinuous PCM");
  hist.clear();
  expect(!hist.read(8, 401).frames, "stop clears history");

  isf::SpectrumHub hub;
  expect(!hub.begin(100), "ordinary show has no FFT demand");
  expect(!hub.request() && hub.begin(101), "request starts publisher with silence until samples exist");
  hub.publish(pcm, 1);
  const auto firstSpectrum = hub.request();
  expect(firstSpectrum && firstSpectrum->serial == 1, "publisher emits first immutable snapshot");
  hub.publish(pcm, 1);
  expect(hub.request() == firstSpectrum, "same PCM revision never recalculates or allocates");
  pcm.revision++;
  hub.publish(pcm, 1);
  auto secondSpectrum = hub.request();
  expect(secondSpectrum && secondSpectrum->serial == 2 && firstSpectrum->serial == 1, "new PCM never mutates pinned snapshot");
  isf::FrameClock audioClock;
  const auto firstMoment = audioClock.sample("audio", 10, 1.0, 100, firstSpectrum);
  const auto sameMoment = audioClock.sample("audio", 10, 1.0, 101, secondSpectrum);
  const auto laterMoment = audioClock.sample("audio", 10, 1.01, 101, secondSpectrum);
  expect(firstMoment.spectrum == firstSpectrum && sameMoment.spectrum == firstSpectrum &&
         laterMoment.spectrum == secondSpectrum, "logical frame pins its spectrum across outputs and redraws");
  const auto rewoundMoment = audioClock.sample("audio", 10, 0.0, 101, secondSpectrum);
  const auto otherMoment = audioClock.sample("other", 10, 0.0, 101, secondSpectrum);
  expect(firstMoment.generation != 0 && sameMoment.generation == firstMoment.generation &&
         laterMoment.generation == firstMoment.generation &&
         rewoundMoment.generation != firstMoment.generation && otherMoment.generation != rewoundMoment.generation,
         "audio busy-picture reuse is scoped to the same logical activation");
  expect(isf::retainBusySpectrumImage(true,1,160,80,1,160,80) &&
         !isf::retainBusySpectrumImage(true,1,160,80,2,160,80) &&
         !isf::retainBusySpectrumImage(true,1,160,80,1,80,80) &&
         !isf::retainBusySpectrumImage(false,1,160,80,1,160,80) &&
         !isf::retainBusySpectrumImage(true,0,160,80,0,160,80),
         "busy image never crosses TAKE generation, size, or validity boundary");
  std::vector<std::shared_ptr<const isf::SpectrumFrame>> pinned {firstSpectrum, secondSpectrum};
  for (int i = 0; i < 14; ++i) {
    ++pcm.revision;
    hub.publish(pcm, 1);
    pinned.push_back(hub.request());
  }
  const auto last = hub.request();
  ++pcm.revision;
  hub.publish(pcm, 1);
  expect(hub.request() == last, "all 16 snapshots pinned: skip without allocation or overwriting");
  ++pcm.revision;
  hub.publish(pcm, 2);
  expect(!hub.request(), "exhausted pool clears stale previous source instead of publishing it");
  pinned.clear();
  ++pcm.revision;
  hub.publish(pcm, 2);
  expect(hub.request() && hub.request()->serial == 17, "bounded publisher recovers after readers release");
  hub.publish({}, 2);
  expect(!hub.request(), "no audio clears shared snapshot");
  hub.begin(2000);
  expect(!hub.begin(3001), "demand expires: disabled work is idle");

  std::string many = "{\"INPUTS\":[";
  for (unsigned i = 0; i < 32; ++i) {
    if (i) many += ',';
    many += "{\"NAME\":\"n" + std::to_string(i) + "\",\"TYPE\":\"float\"}";
  }
  expect(parse(many + "]}")->inputs.size() == 32, "32 inputs accepted");
  {
    const auto more = parse(many + ",{\"NAME\":\"n32\",\"TYPE\":\"float\",\"DEFAULT\":0.25},{\"NAME\":\"n33\",\"TYPE\":\"bool\",\"DEFAULT\":true}]}");
    expect(more->problem.empty() && more->inputs.size() == 32 &&
           more->glsl.find("const float n32 = 2.500000000e-01;") != std::string::npos &&
           more->glsl.find("const bool n33 = true;") != std::string::npos, "inputs past the 32 with a knob keep their defaults");
    std::string flood = "{\"INPUTS\":[";
    for (unsigned i = 0; i < 257; ++i) flood += "{\"NAME\":\"n" + std::to_string(i) + "\",\"TYPE\":\"float\"},";
    reject(flood + "]}", "257 inputs refused");
  }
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
