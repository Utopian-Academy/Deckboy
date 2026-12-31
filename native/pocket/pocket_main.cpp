// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// pocket_main.cpp -- Deckboy Pocket: the phone app.
//
// The desk's own MediaEngine behind a one-handed portrait screen: the program
// picture on top, the cue list under it, the button strip at the bottom (a pad
// that picks a cue, GO and BACK, BLACK and MENU). A clicker's Right/Left are
// GO/BACK exactly as on the desk.
//
// Built for Android by Gradle (android/), as the libmain.so SDL's activity
// loads. Until the Android FFmpeg build is in, it plays what Deckboy makes
// itself (bars, Pocket Test, Illusion and the other generators).
//
// Four parts stand in files of their own, included inside the class where
// their code used to be: pocket_camera.ipp (cameras and the microphone),
// pocket_remote.ipp (remote control and SYNC, following a desk),
// pocket_face.ipp (the face, the Magic 8 Ball, the splash) and pocket_map.ipp
// (the output's area and corner pin).
// ============================================================================
#define SDL_MAIN_USE_CALLBACKS 1
#undef SDL_MAIN_HANDLED   // the desk's sources bring it; Pocket's main is SDL's
#include "core/atomic_file.hpp"
#include "core/av_sync_analyser.hpp"
#include "core/follow_sync.hpp"
#include "core/http_request_line.hpp"
#include "core/magic_8_ball.hpp"
#include "core/sampler.hpp"
#include "platform/link_session.hpp"
#include "core/sdl_compat.hpp"
#include <SDL3/SDL_main.h>
#include <SDL3_ttf/SDL_ttf.h>

#include "core/constants.hpp"
#include "core/fs.hpp"
#include "core/media_probe.hpp"
#include "core/pattern_helpers.hpp"
#include "core/numeric_params.hpp"
#include "core/show_file.hpp"
#include "core/lava_lamp.hpp"
#include "core/loading_quips.hpp"
#include "core/face.hpp"
#include "pocket/android_camera.hpp"
#include "core/pocket_face_lines.hpp"
#include "core/seal.hpp"
#include <future>
#include "engine/gpu_effects.hpp"
#include "deckboy_version.hpp"
#include "core/types.hpp"
#include "core/utils.hpp"
#include "engine/media_engine.hpp"
#include "platform/ndi_api.hpp"   // guarded by DECKBOY_HAS_NDI_SDK
#include "render/text_shaper.hpp"     // every label: bidi and fallback faces, as on the desk
#include "core/audio_effects.hpp"
#include "core/i18n.hpp"
#include "extras/vat/vat.hpp"
#include "extras/kiln/kiln.hpp"
#include "extras/nook/nook.hpp"
#include "core/dmg_chip.hpp"
#include "render/font_fallbacks.hpp"
#if defined(DECKBOY_INPROC_DECODE)
#include "engine/libav_decoder.hpp"   // the rendered shells' JPEGs
#endif
#include "engine/direction_inproc.hpp"
#include "core/cue_helpers.hpp"
#include "core/expression_parser.hpp"
#include <optional>
#include "platform/network.hpp"
using namespace deckboy::platform;   // the remote port (sockets)

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <array>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include <deque>

#include <cctype>
#include <cerrno>
#include <mutex>
#include <set>
#include <thread>
#include <condition_variable>
#include <sstream>
#include <iomanip>
#include <random>
#ifndef _WIN32
#include <fcntl.h>
#endif

#if defined(SDL_PLATFORM_ANDROID)
#include <android/native_window.h>
#include <android/native_window_jni.h>
#include <jni.h>
#endif
#if defined(SDL_PLATFORM_ANDROID) && defined(DECKBOY_INPROC_DECODE)
extern "C" {
#include <libavcodec/jni.h>
}
#endif

namespace {

// The inks, set from a Deckboy theme (data/themes/<name>/theme.txt) by
// applyTheme; these are the Pocket theme's, for before one is read.
struct Ink { Uint8 r, g, b; };
Ink kLight {196, 207, 161};
Ink kMid {140, 148, 106};
Ink kDark {74, 80, 56};
Ink kDeep {26, 30, 20};
Ink kShell {184, 184, 176};
Ink kShellShade {150, 150, 142};
Ink kBezel {44, 44, 52};
Ink kPad {30, 30, 34};
Ink kButton {120, 28, 62};
Ink kButtonLit {176, 60, 104};
Ink kPill {96, 96, 104};
Ink kPrint {46, 46, 70};
constexpr Ink kBlack {0, 0, 0};
constexpr Ink kInOut {35, 73, 127};   // IN and OUT marks: blue, apart from the four inks

double gThemeHueCycle = 0.0;              // seconds per turn; 0 = still
std::array<Ink, 10> gThemeBase {};          // the theme's own inks, before any turn

Ink mixInk(Ink a, Ink b, float t) {
  auto m = [t](Uint8 x, Uint8 y) { return static_cast<Uint8>(std::lround(x + (y - x) * t)); };
  return {m(a.r, b.r), m(a.g, b.g), m(a.b, b.b)};
}
float lumaOf(Ink c) { return (0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b) / 255.0f; }

// A desk theme's colours, mapped onto Pocket's parts. The screen keeps the
// theme's four LCD inks; the shell, its print and the buttons come from the
// theme's case colours, so every one of the desk's themes is a Pocket skin.
bool applyTheme(const std::string& dataDir, const std::string& name) {
  const std::string path = dataDir + "themes/" + name + "/theme.txt";
  size_t size = 0;
  char* text = static_cast<char*>(SDL_LoadFile(path.c_str(), &size));
  if (!text) return false;
  std::map<std::string, Ink> c;
  std::string all(text, size);
  SDL_free(text);
  std::size_t at = 0;
  while (at < all.size()) {
    std::size_t end = all.find('\n', at);
    if (end == std::string::npos) end = all.size();
    std::string line = all.substr(at, end - at);
    at = end + 1;
    if (line.empty() || line[0] == '#') continue;
    const std::size_t tab = line.find('\t');
    if (tab == std::string::npos) continue;
    const std::string key = line.substr(0, tab);
    std::string hex = line.substr(tab + 1);
    while (!hex.empty() && (hex.back() == '\r' || hex.back() == ' ')) hex.pop_back();
    if (key == "hue_cycle") {   // seconds for one turn of the colour wheel (Rainbow Road)
      gThemeHueCycle = std::atof(hex.c_str());
      continue;
    }
    if (hex.size() < 6) continue;
    const unsigned long v = std::strtoul(hex.substr(0, 6).c_str(), nullptr, 16);
    c[key] = Ink {static_cast<Uint8>(v >> 16), static_cast<Uint8>(v >> 8), static_cast<Uint8>(v)};
  }
  if (!c.count("screen_light") || !c.count("screen_deep") || !c.count("shell_outer")) return false;
  gThemeHueCycle = 0.0;
  for (std::size_t at2 = 0; at2 < all.size();) {   // hue_cycle, read again now the theme is known good
    std::size_t end2 = all.find('\n', at2);
    if (end2 == std::string::npos) end2 = all.size();
    const std::string line2 = all.substr(at2, end2 - at2);
    at2 = end2 + 1;
    if (line2.rfind("hue_cycle\t", 0) == 0) gThemeHueCycle = std::atof(line2.c_str() + 10);
  }
  auto get = [&](const char* k, Ink fallback) { auto it = c.find(k); return it == c.end() ? fallback : it->second; };
  kLight = c["screen_light"];
  kDeep = c["screen_deep"];
  kMid = get("screen_mid", mixInk(kLight, kDeep, 0.35f));
  kDark = get("screen_dark", mixInk(kLight, kDeep, 0.7f));
  kShell = c["shell_outer"];
  const Ink shadow = get("shell_shadow", mixInk(kShell, Ink {0, 0, 0}, 0.45f));
  kShellShade = mixInk(kShell, shadow, 0.35f);
  kBezel = mixInk(shadow, Ink {0, 0, 0}, 0.35f);
  kPad = mixInk(shadow, Ink {0, 0, 0}, 0.6f);
  kButton = get("delete_bezel", Ink {120, 28, 62});
  kButtonLit = mixInk(kButton, Ink {255, 255, 255}, 0.3f);
  kPill = get("button_bezel", mixInk(kShell, shadow, 0.6f));
  // Print on the shell: the theme's dark on a light case, light on a dark one.
  kPrint = lumaOf(kShell) > 0.45f ? mixInk(shadow, Ink {0, 0, 40}, 0.4f) : mixInk(kShell, Ink {255, 255, 255}, 0.75f);
  gThemeBase = {kLight, kMid, kDark, kDeep, kShell, kShellShade, kBezel, kPad, kPill, kPrint};
  return true;
}

// A cycling theme (hue_cycle): every ink but the buttons' (danger stays red)
// turned round the wheel, keeping its brightness, as the desk does.
Ink rotateHue(Ink c, double degrees) {
  const double a = degrees * 3.14159265358979 / 180.0, co = std::cos(a), si = std::sin(a);
  const double m[9] = {
    0.2126 + co * 0.7874 - si * 0.2126, 0.7152 - co * 0.7152 - si * 0.7152, 0.0722 - co * 0.0722 + si * 0.9278,
    0.2126 - co * 0.2126 + si * 0.1430, 0.7152 + co * 0.2848 + si * 0.1400, 0.0722 - co * 0.0722 - si * 0.2830,
    0.2126 - co * 0.2126 - si * 0.7874, 0.7152 - co * 0.7152 + si * 0.7152, 0.0722 + co * 0.9278 + si * 0.0722,
  };
  auto ch = [](double v) { return static_cast<Uint8>(std::clamp(std::lround(v), 0L, 255L)); };
  return {ch(m[0] * c.r + m[1] * c.g + m[2] * c.b), ch(m[3] * c.r + m[4] * c.g + m[5] * c.b), ch(m[6] * c.r + m[7] * c.g + m[8] * c.b)};
}

void turnTheme(double degrees) {
  Ink* targets[10] = {&kLight, &kMid, &kDark, &kDeep, &kShell, &kShellShade, &kBezel, &kPad, &kPill, &kPrint};
  for (int i = 0; i < 10; ++i) *targets[i] = rotateHue(gThemeBase[static_cast<std::size_t>(i)], degrees);
}

// What a first launch copies out of the APK, so Deckboy's file-based code
// (Paths::dataDir) finds its data where it always does.
const char* const kBundledData[] = {
    "PressStart2P.ttf",
    "fonts/LiberationSans-Regular.ttf",
    "fonts/LiberationMono-Regular.ttf",
    "fonts/NotoSansArabic-Regular.ttf",
    "fonts/NotoSansTifinagh-Regular.ttf",
    "fonts/NotoSansLao-Regular.ttf",
    "fonts/NotoSansCherokee-Regular.ttf",
    "themes/pocket/theme.txt",
};

std::string joinPath(const std::string& a, const std::string& b) {
  if (a.empty()) return b;
  return a.back() == '/' ? a + b : a + "/" + b;
}

// THE PHONE'S LANGUAGE (James 11-24: "is pocket fully translated as well?" --
// it was not, at all). Pocket speaks whatever the phone is set to, from the
// desk's own catalogues: the APK carries them all, and only the one in use
// is copied out, afresh at every start, so an update brings its new words.
std::string phoneLanguageCode() {
  std::string code = deckboyPreferredLanguageCode();   // core/sdl_compat.hpp, shared with Mini
  if (const char* forced = SDL_getenv("DECKBOY_POCKET_LANGUAGE")) code = forced;   // tests, and a desktop build
  return code;
}

// lang/<code>.tsv out of the APK (or a desktop build's data folder). False when
// Deckboy has no catalogue for it: Pocket then stays in English.
bool copyCatalogue(const std::string& data, const std::string& code) {
  const std::string rel = "lang/" + code + ".tsv";
  size_t size = 0;
  void* bytes = SDL_LoadFile(("data/" + rel).c_str(), &size);
  if (!bytes) return false;
  const std::string to = joinPath(data, rel);
  SDL_CreateDirectory(joinPath(data, "lang").c_str());
  const bool ok = SDL_SaveFile(to.c_str(), bytes, size);
  SDL_free(bytes);
  return ok;
}

// `chosen`: a catalogue's code (MENU > PHONE > LANGUAGE), or empty for the
// phone's own language. Also called again when the choice changes.
void applyLanguage(const std::string& data, TTF_Font* probeFont, const std::string& chosen) {
  // Arabic, Persian and Kurdish need the shaper's right-to-left runs; say
  // whether this build has them, as the desk does, before choosing.
  if (probeFont) {
    const bool can = TTF_SetFontDirection(probeFont, TTF_DIRECTION_RTL);
    TTF_SetFontDirection(probeFont, TTF_DIRECTION_LTR);
    deckboy::core::i18n::noteShapingAvailable(can);
  }
  const std::string code = chosen.empty() ? phoneLanguageCode() : chosen;
  std::string error;
  if (code.rfind("cy-", 0) == 0) {   // a cypher: no catalogue to copy
    if (!deckboy::core::i18n::setLanguage(code, data, error)) SDL_Log("pocket: language %s: %s", code.c_str(), error.c_str());
    deckboy::render::shaping::setFallbackChain(deckboy::render::scriptFallbacks("en"));
    return;
  }
  if (code == "en" || !copyCatalogue(data, code)) {
    deckboy::core::i18n::setLanguage("en", data, error);   // (back to English from another)
    deckboy::render::shaping::setFallbackChain(deckboy::render::scriptFallbacks("en"));
    return;
  }
  if (code == "es-CU") copyCatalogue(data, "es");   // its catalogue fills its gaps from Spanish
  if (!deckboy::core::i18n::setLanguage(code, data, error)) {
    SDL_Log("pocket: language %s: %s", code.c_str(), error.c_str());
    return;
  }
  deckboy::core::i18n::noteRtlSupported(deckboy::core::i18n::activeIsRtl() && deckboy::core::i18n::shapingAvailable());
  // The faces for its script first (a Japanese phone's Han in a Japanese face).
  deckboy::render::shaping::setFallbackChain(deckboy::render::scriptFallbacks(code));
  SDL_Log("pocket: speaking %s", code.c_str());
}

#if defined(SDL_PLATFORM_ANDROID)
// -- Android's Java side (PocketBridge.java) --
// Called on SDL's main thread, which Java started, so FindClass sees the
// app's own classes.
jobject appContext() {
  static jobject context = nullptr;
  if (!context) {
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    jobject local = static_cast<jobject>(SDL_GetAndroidActivity());
    if (env && local) {
      context = env->NewGlobalRef(local);
      env->DeleteLocalRef(local);
    }
  }
  return context;
}

jclass bridgeClass(JNIEnv* env) {
  static jclass cls = nullptr;
  if (!cls) {
    jclass local = env->FindClass("io/github/utopian_academy/deckboy/pocket/PocketBridge");
    if (!local) {
      env->ExceptionClear();
      return nullptr;
    }
    cls = static_cast<jclass>(env->NewGlobalRef(local));
    env->DeleteLocalRef(local);
  }
  return cls;
}

std::string bridgeString(const char* method, const std::string& uri) {
  auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
  jclass cls = env ? bridgeClass(env) : nullptr;
  if (!cls) return "";
  jmethodID m = env->GetStaticMethodID(cls, method, "(Landroid/content/Context;Ljava/lang/String;)Ljava/lang/String;");
  if (!m) { env->ExceptionClear(); return ""; }
  jstring arg = env->NewStringUTF(uri.c_str());
  auto* result = static_cast<jstring>(env->CallStaticObjectMethod(cls, m, appContext(), arg));
  env->DeleteLocalRef(arg);
  if (env->ExceptionCheck()) { env->ExceptionClear(); return ""; }
  std::string out;
  if (result) {
    const char* chars = env->GetStringUTFChars(result, nullptr);
    out = chars ? chars : "";
    env->ReleaseStringUTFChars(result, chars);
    env->DeleteLocalRef(result);
  }
  return out;
}

int bridgeInt(const char* method) {
  auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
  jclass cls = env ? bridgeClass(env) : nullptr;
  if (!cls) return -1;
  jmethodID m = env->GetStaticMethodID(cls, method, "(Landroid/content/Context;)I");
  if (!m) { env->ExceptionClear(); return -1; }
  const jint v = env->CallStaticIntMethod(cls, m, appContext());
  if (env->ExceptionCheck()) { env->ExceptionClear(); return -1; }
  return v;
}

void bridgeKeepAccess(const std::string& uri) {
  auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
  jclass cls = env ? bridgeClass(env) : nullptr;
  if (!cls) return;
  jmethodID m = env->GetStaticMethodID(cls, "keepAccess", "(Landroid/content/Context;Ljava/lang/String;)Z");
  if (!m) { env->ExceptionClear(); return; }
  jstring arg = env->NewStringUTF(uri.c_str());
  env->CallStaticBooleanMethod(cls, m, appContext(), arg);
  env->DeleteLocalRef(arg);
  if (env->ExceptionCheck()) env->ExceptionClear();
}

int bridgeRenderPdf(const std::string& uri, const std::string& outDir, int width) {
  auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
  jclass cls = env ? bridgeClass(env) : nullptr;
  if (!cls) return -1;
  jmethodID m = env->GetStaticMethodID(cls, "renderPdf", "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;I)I");
  if (!m) { env->ExceptionClear(); return -1; }
  jstring a = env->NewStringUTF(uri.c_str());
  jstring b = env->NewStringUTF(outDir.c_str());
  const jint pages = env->CallStaticIntMethod(cls, m, appContext(), a, b, static_cast<jint>(width));
  env->DeleteLocalRef(a);
  env->DeleteLocalRef(b);
  if (env->ExceptionCheck()) { env->ExceptionClear(); return -1; }
  return pages;
}
#endif

// ── The show output: a second screen's surface, from PocketActivity ──
//
// Java's UI thread hands it over (or takes it away); SDL's main thread draws
// into it. The lock is held only to swap the pointer or to post one frame.
struct OutputScreen {
  std::mutex lock;
#if defined(SDL_PLATFORM_ANDROID)
  ANativeWindow* window = nullptr;
#endif
  int width = 0, height = 0;      // the screen's own size
  float refreshHz = 0;
  std::string name;
  int generation = 0;             // bumps on every change, so the app re-sizes
};
OutputScreen& outputScreen() {
  static OutputScreen screen;
  return screen;
}

// Picture-in-picture, shared with Java's UI thread.
std::atomic<bool> gWantsPip {false};    // a cue is live: leaving Pocket keeps it up
std::atomic<bool> gInPip {false};
std::mutex gPipLock;
std::vector<int> gPipActions;          // 1 GO, 2 BACK, 3 BLACK from the floating window

}  // namespace

#if defined(SDL_PLATFORM_ANDROID)
extern "C" JNIEXPORT void JNICALL
Java_io_github_utopian_1academy_deckboy_pocket_PocketActivity_nativeSetOutputSurface(
    JNIEnv* env, jclass, jobject surface, jint width, jint height, jfloat refreshHz, jstring name) {
  OutputScreen& out = outputScreen();
  std::lock_guard<std::mutex> hold(out.lock);
  if (out.window) {
    ANativeWindow_release(out.window);
    out.window = nullptr;
  }
  out.width = out.height = 0;
  out.refreshHz = 0;
  out.name.clear();
  if (surface && width > 0 && height > 0) {
    out.window = ANativeWindow_fromSurface(env, surface);
    out.width = width;
    out.height = height;
    out.refreshHz = refreshHz;
    if (name) {
      const char* chars = env->GetStringUTFChars(name, nullptr);
      out.name = chars ? chars : "";
      env->ReleaseStringUTFChars(name, chars);
    }
  }
  ++out.generation;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_io_github_utopian_1academy_deckboy_pocket_PocketActivity_nativeWantsPip(JNIEnv*, jclass) {
  return gWantsPip.load() ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT void JNICALL
Java_io_github_utopian_1academy_deckboy_pocket_PocketActivity_nativeSetPip(JNIEnv*, jclass, jboolean on) {
  gInPip.store(on == JNI_TRUE);
}

extern "C" JNIEXPORT void JNICALL
Java_io_github_utopian_1academy_deckboy_pocket_PocketActivity_nativePipAction(JNIEnv*, jclass, jint action) {
  std::lock_guard<std::mutex> hold(gPipLock);
  gPipActions.push_back(static_cast<int>(action));
}
#endif

namespace {

bool endsWithNoCase(const std::string& s, const std::string& tail) {
  if (s.size() < tail.size()) return false;
  for (std::size_t i = 0; i < tail.size(); ++i) {
    if (std::tolower(static_cast<unsigned char>(s[s.size() - tail.size() + i])) != tail[i]) return false;
  }
  return true;
}

// Copy the bundled data into app storage and point Deckboy's paths at it.
std::string prepareDataDir() {
  const char* base = nullptr;
#if defined(SDL_PLATFORM_ANDROID)
  base = SDL_GetAndroidInternalStoragePath();
#endif
  std::string root = base ? joinPath(base, "deckboy") : std::string(SDL_GetPrefPath("Deckboy", "Pocket"));
#if !defined(SDL_PLATFORM_ANDROID)
  // A CHECK'S OWN POCKET: DECKBOY_POCKET_HOME puts the whole app folder (its
  // data copy, list, show and settings) somewhere else. DECKBOY_STATE_DIR
  // cannot: it is set from the root below, so a check that set it ran on the
  // operator's own desktop Pocket list (2026-12-05).
  if (const char* home = SDL_getenv("DECKBOY_POCKET_HOME"); home && *home) {
    SDL_CreateDirectory(home);
    root = home;
    if (root.back() != '/' && root.back() != '\\') root += '/';
  }
#endif
  const std::string data = joinPath(root, "data");
  for (const char* rel : kBundledData) {
    const std::string to = joinPath(data, rel);
    SDL_PathInfo info;
    if (SDL_GetPathInfo(to.c_str(), &info) && info.size > 0) continue;
    size_t size = 0;
    void* bytes = SDL_LoadFile((std::string("data/") + rel).c_str(), &size);  // from the APK's assets
    if (!bytes) {
      SDL_Log("pocket: no bundled %s (%s)", rel, SDL_GetError());
      continue;
    }
    SDL_CreateDirectory(to.substr(0, to.find_last_of('/')).c_str());
    if (!SDL_SaveFile(to.c_str(), bytes, size)) SDL_Log("pocket: cannot write %s (%s)", to.c_str(), SDL_GetError());
    SDL_free(bytes);
  }
  // Every desk theme: Gradle writes themes/index.txt, one folder name a line.
  size_t indexSize = 0;
  if (char* index = static_cast<char*>(SDL_LoadFile("data/themes/index.txt", &indexSize))) {
    std::string names(index, indexSize);
    SDL_free(index);
    std::size_t at = 0;
    while (at < names.size()) {
      std::size_t end = names.find('\n', at);
      if (end == std::string::npos) end = names.size();
      std::string name = names.substr(at, end - at);
      at = end + 1;
      while (!name.empty() && (name.back() == '\r' || name.back() == ' ')) name.pop_back();
      if (name.empty()) continue;
      const std::string rel = "themes/" + name + "/theme.txt";
      const std::string to = joinPath(data, rel);
      SDL_PathInfo info;
      if (SDL_GetPathInfo(to.c_str(), &info) && info.size > 0) continue;
      size_t n = 0;
      if (void* bytes = SDL_LoadFile(("data/" + rel).c_str(), &n)) {
        SDL_CreateDirectory(to.substr(0, to.find_last_of('/')).c_str());
        SDL_SaveFile(to.c_str(), bytes, n);
        SDL_free(bytes);
      }
    }
    const std::string indexTo = joinPath(data, "themes/index.txt");
    SDL_SaveFile(indexTo.c_str(), names.data(), names.size());
  }
  SDL_setenv_unsafe("DECKBOY_ROOT", root.c_str(), 1);
  const std::string state = joinPath(root, "state");
  SDL_CreateDirectory(state.c_str());
  SDL_setenv_unsafe("DECKBOY_STATE_DIR", state.c_str(), 1);
  return data;
}

// ── Drawing ──────────────────────────────────────────────────────────────────

void setInk(SDL_Renderer* r, Ink c, Uint8 a = 255) { SDL_SetRenderDrawColor(r, c.r, c.g, c.b, a); }

void fillRect(SDL_Renderer* r, Ink c, const SDL_FRect& rect) {
  setInk(r, c);
  SDL_RenderFillRect(r, &rect);
}

// A filled shape from its outline (a triangle fan around the centre).
void fillOutline(SDL_Renderer* r, Ink c, const std::vector<SDL_FPoint>& outline, SDL_FPoint centre, float alpha = 1.0f) {
  if (outline.size() < 3) return;
  std::vector<SDL_Vertex> v;
  std::vector<int> idx;
  const SDL_FColor col {c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, alpha};
  v.push_back({centre, col, {0, 0}});
  for (const SDL_FPoint& p : outline) v.push_back({p, col, {0, 0}});
  const int n = static_cast<int>(outline.size());
  for (int i = 0; i < n; ++i) {
    idx.push_back(0);
    idx.push_back(1 + i);
    idx.push_back(1 + (i + 1) % n);
  }
  SDL_RenderGeometry(r, nullptr, v.data(), static_cast<int>(v.size()), idx.data(), static_cast<int>(idx.size()));
}

// Corners in order round the shape (y grows downward): top-left 180-270
// degrees, top-right 270-360, bottom-right 0-90, bottom-left 90-180.
std::vector<SDL_FPoint> roundRectOutline(const SDL_FRect& b, float radius) {
  const float rad = std::max(0.0f, std::min({radius, b.w / 2, b.h / 2}));
  std::vector<SDL_FPoint> pts;
  const float cx[4] = {b.x + rad, b.x + b.w - rad, b.x + b.w - rad, b.x + rad};
  const float cy[4] = {b.y + rad, b.y + rad, b.y + b.h - rad, b.y + b.h - rad};
  const float start[4] = {180, 270, 0, 90};
  for (int k = 0; k < 4; ++k) {
    for (int i = 0; i <= 8; ++i) {
      const float a = (start[k] + 90.0f * static_cast<float>(i) / 8.0f) * 3.14159265f / 180.0f;
      pts.push_back({cx[k] + rad * std::cos(a), cy[k] + rad * std::sin(a)});
    }
  }
  return pts;
}

void fillRound(SDL_Renderer* r, Ink c, const SDL_FRect& b, float radius) {
  fillOutline(r, c, roundRectOutline(b, radius), {b.x + b.w / 2, b.y + b.h / 2});
}

// See-through, for marks laid over a rendered shell (a press, BLACK on).
void fillRoundAlpha(SDL_Renderer* r, Ink c, float alpha, const SDL_FRect& b, float radius) {
  fillOutline(r, c, roundRectOutline(b, radius), {b.x + b.w / 2, b.y + b.h / 2}, alpha);
}

void fillCircle(SDL_Renderer* r, Ink c, SDL_FPoint centre, float radius) {
  std::vector<SDL_FPoint> pts;
  for (int i = 0; i < 48; ++i) {
    const float a = static_cast<float>(i) * 2.0f * 3.14159265f / 48.0f;
    pts.push_back({centre.x + radius * std::cos(a), centre.y + radius * std::sin(a)});
  }
  fillOutline(r, c, pts, centre);
}

bool inside(const SDL_FRect& r, float x, float y) { return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h; }

// Text through SDL_ttf, cached by (font, text, ink). Labels that do not fit
// are cut with an ellipsis rather than run off the edge.
class Text {
 public:
  void init(SDL_Renderer* r) { renderer_ = r; }
  ~Text() { clear(); }
  void clear() {
    for (auto& [k, t] : cache_) SDL_DestroyTexture(t.tex);
    cache_.clear();
  }

  // Draw in box (left, or centred when centre is set), vertically centred.
  void draw(TTF_Font* font, const std::string& s, Ink c, const SDL_FRect& box, bool centre = false) {
    // Translated as the desk's draw helpers translate: a label with a line in
    // the phone's catalogue, or one built from pieces that have (i18n.cpp).
    drawName(font, deckboy::core::i18n::translate(s), c, box, centre);
  }

  // A NAME, drawn as it was typed: a cue, a show, a playlist, an address.
  // Through the translator "My Clip" came out as "Dir Clip" in German.
  void drawName(TTF_Font* font, const std::string& sIn, Ink c, const SDL_FRect& box, bool centre = false) {
    if (!font || sIn.empty()) return;
    // Under a CYPHER a name is cyphered too, as on the desk (the cypher runs
    // once, so text draw() already cyphered is left as it is).
    const std::string s = deckboy::core::i18n::activeIsCypher() ? deckboy::core::i18n::translate(sIn) : sIn;
    const std::string fitted = fit(font, s, box.w);
    Entry& e = entry(font, fitted, c);
    if (!e.tex) return;
    const float x = centre ? box.x + (box.w - e.w) / 2 : box.x;
    const float y = box.y + (box.h - e.h) / 2;
    SDL_FRect dst {std::round(x), std::round(y), e.w, e.h};
    SDL_RenderTexture(renderer_, e.tex, nullptr, &dst);
  }

 private:
  struct Entry { SDL_Texture* tex = nullptr; float w = 0, h = 0; };

  std::string fit(TTF_Font* font, const std::string& s, float maxW) {
    int w = 0, h = 0;
    deckboy::render::shaping::textSize(font, s.c_str(), 0, &w, &h);
    if (static_cast<float>(w) <= maxW) return s;
    std::string cut = s;
    while (!cut.empty()) {
      cut.pop_back();
      const std::string withDots = cut + "...";
      deckboy::render::shaping::textSize(font, withDots.c_str(), 0, &w, &h);
      if (static_cast<float>(w) <= maxW) return withDots;
    }
    return "";
  }

  Entry& entry(TTF_Font* font, const std::string& s, Ink c) {
    char key[48];
    std::snprintf(key, sizeof key, "%p|%02x%02x%02x|", static_cast<void*>(font), c.r, c.g, c.b);
    auto [it, fresh] = cache_.try_emplace(key + s);
    if (fresh) {
      if (cache_.size() > 400) {  // a long show scrolls through many labels
        clear();
        it = cache_.try_emplace(key + s).first;
      }
      SDL_Surface* surf = deckboy::render::shaping::renderText(font, s.c_str(), 0, SDL_Color {c.r, c.g, c.b, 255});
      if (surf) {
        it->second.tex = SDL_CreateTextureFromSurface(renderer_, surf);
        it->second.w = static_cast<float>(surf->w);
        it->second.h = static_cast<float>(surf->h);
        SDL_DestroySurface(surf);
      }
    }
    return it->second;
  }

  SDL_Renderer* renderer_ = nullptr;
  std::map<std::string, Entry> cache_;
};

std::string clock(double seconds) {
  if (!(seconds >= 0)) seconds = 0;
  const int s = static_cast<int>(seconds);
  char buf[16];
  std::snprintf(buf, sizeof buf, "%02d:%02d:%02d", s / 3600, (s / 60) % 60, s % 60);
  return buf;
}

// mm:ss.ff, frames at the cue's own rate (hh: only when there are hours).
std::string timecode(double seconds, double fps) {
  if (!(seconds >= 0)) seconds = 0;
  if (!(fps > 1)) fps = 30;
  const long frames = static_cast<long>(std::floor(seconds * fps + 1e-6));
  const long perSec = static_cast<long>(std::lround(fps));
  const long total = frames / std::max(1L, perSec);
  const long ff = frames % std::max(1L, perSec);
  char buf[32];
  if (total >= 3600) {
    std::snprintf(buf, sizeof buf, "%ld:%02ld:%02ld.%02ld", total / 3600, (total / 60) % 60, total % 60, ff);
  } else {
    std::snprintf(buf, sizeof buf, "%02ld:%02ld.%02ld", total / 60, total % 60, ff);
  }
  return buf;
}

// A cue's played range: in to out (out 0 = the end of the media).
double cueIn(const Cue& c) { return std::max(0.0, c.inPointSeconds); }
double cueOut(const Cue& c) {
  return (c.outPointSeconds > 0.0 && (c.duration <= 0.0 || c.outPointSeconds < c.duration)) ? c.outPointSeconds : c.duration;
}
double cueFrame(const Cue& c) { return 1.0 / (c.fps > 1.0 ? c.fps : 30.0); }
bool cueHasTimeline(const Cue& c) {
  return (c.kind == CueKind::Video || c.kind == CueKind::Audio) && c.duration > 0.0;
}

// What a cue does at its end: the three choices Pocket offers, and Stop,
// which a desk show can hold. READ AS THE DESK AND THE ENGINE READ IT
// (resolvedCueEndAction): an explicit end action wins over the loop switch,
// and Inherit falls back to loop, then hold, then next. Pocket's own reading
// used to call a desk cue with no end action set HOLD (the desk plays the
// next cue, the engine ends it, Pocket then sat there), a cue with
// the loop switch on and an end action of STOP or NEXT LOOP, and STOP HOLD.
enum class EndMode { Hold, Loop, Next, Stop };
EndMode endModeOf(const Cue& c) {
  switch (resolvedCueEndAction(c)) {
    case CueEndAction::Loop: return EndMode::Loop;
    case CueEndAction::AutoNext: return EndMode::Next;
    case CueEndAction::Goto: return EndMode::Next;   // to the cue it names: followEnd
    case CueEndAction::Stop: return EndMode::Stop;
    default: return EndMode::Hold;
  }
}
const char* endModeWord(EndMode m) {
  return m == EndMode::Loop ? "LOOP" : m == EndMode::Next ? "NEXT" : m == EndMode::Stop ? "STOP" : "HOLD";
}
const char* endModeToken(EndMode m) {   // STATUS's end=
  return m == EndMode::Loop ? "loop" : m == EndMode::Next ? "next" : m == EndMode::Stop ? "stop" : "hold";
}
void setEndMode(Cue& c, EndMode m) {
  c.loop = (m == EndMode::Loop);
  c.pauseOnLastFrame = true;   // the last frame holds through any change
  c.endAction = m == EndMode::Loop ? CueEndAction::Loop : m == EndMode::Next ? CueEndAction::AutoNext : CueEndAction::PauseOnLast;
}

const char* kindTag(const Cue& c) {
  switch (c.kind) {
    case CueKind::Video: return "VIDEO";
    case CueKind::Image: return "STILL";
    case CueKind::Audio: return "SOUND";
    // James 11-20: PATTERN for patterns (bars, test cards), SYNTH for synths
    // (the moving generators and the desk's Video Synth). Was MADE for all.
    case CueKind::Pattern:
      return generatorPatternName(normalizePatternTypeId(c.path.rfind("pattern://", 0) == 0 ? c.path.substr(10) : c.path)).empty()
                 ? "PATTERN" : "SYNTH";
    case CueKind::VideoSynth: return "SYNTH";
    case CueKind::Text: return "TEXT";
    case CueKind::LowerThird: return "LOWER THIRD";
    case CueKind::Timer: return "TIMER";
    case CueKind::Tone: return "TONE";
    case CueKind::Camera: return "CAMERA";
    case CueKind::Browser: return "WEB";
    default: return "CUE";
  }
}

// ── The app ──────────────────────────────────────────────────────────────────

class Pocket {
 public:
  bool init() {
    const std::string data = prepareDataDir();
    // Keep running when Pocket is not in front: picture-in-picture and the
    // HDMI output both need the show to go on while another app has the screen.
    SDL_SetHint(SDL_HINT_ANDROID_BLOCK_ON_PAUSE, "0");
    // Turn with the phone: portrait for one hand, landscape for the Advance-style layout.
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "Portrait LandscapeLeft LandscapeRight");
    // A gamepad keeps working when another window has the focus (the desktop
    // build; on a phone Pocket is the window).
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_EVENTS | SDL_INIT_GAMEPAD | SDL_INIT_JOYSTICK)) {
      SDL_Log("pocket: SDL_Init failed: %s", SDL_GetError());
      return false;
    }
    if (!TTF_Init()) SDL_Log("pocket: TTF_Init failed: %s", SDL_GetError());
    // A cue name in Arabic, Hebrew or Japanese draws joined, in order and
    // with its glyphs: the shaper falls back to the system's faces, as Mini does.
    deckboy::render::shaping::setFallbackChain(deckboy::render::scriptFallbacks("en"));
#if defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_IOS)
    // RESIZABLE is what lets it turn: for a fixed window SDL locks the
    // orientation to the window's first shape (portrait), whatever the hint
    // allows (SDLActivity.setOrientationBis). James 11-23: "pocket isnt rotating".
    window_ = SDL_CreateWindow("Deckboy Pocket", 0, 0, SDL_WINDOW_FULLSCREEN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
#else
    // A desktop build is for working on Pocket: a phone-shaped window.
    // DECKBOY_POCKET_WINDOW=WxH (tests: 1040x480 is the phone on its side)
    int winW = 480, winH = 1040;
    if (const char* size = SDL_getenv("DECKBOY_POCKET_WINDOW")) std::sscanf(size, "%dx%d", &winW, &winH);
    window_ = SDL_CreateWindow("Deckboy Pocket", winW, winH, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
#endif
    if (!window_) {
      SDL_Log("pocket: no window: %s", SDL_GetError());
      return false;
    }
    // The GPU renderer (Vulkan on Android, Metal on iOS) is where Deckboy's
    // GPU effects run; SDL's own choice is the fallback.
    renderer_ = SDL_CreateRenderer(window_, "gpu");
    if (!renderer_) renderer_ = SDL_CreateRenderer(window_, nullptr);
    if (!renderer_) {
      SDL_Log("pocket: no renderer: %s", SDL_GetError());
      return false;
    }
    SDL_SetRenderVSync(renderer_, 1);
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    text_.init(renderer_);
    SDL_Log("pocket: renderer %s, data %s", SDL_GetRendererName(renderer_), data.c_str());

    SDL_AudioSpec spec {};
    spec.freq = kAudioRate;
    spec.format = SDL_AUDIO_S16;
    spec.channels = kAudioChannels;
    audio_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    if (!audio_) SDL_Log("pocket: no audio (%s); picture only", SDL_GetError());

#if defined(SDL_PLATFORM_ANDROID) && defined(DECKBOY_INPROC_DECODE)
    // The phone's hardware decoders (MediaCodec) are Java objects underneath;
    // ffmpeg reaches them through the VM.
    if (auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv())) {
      JavaVM* vm = nullptr;
      if (env->GetJavaVM(&vm) == JNI_OK && vm) av_jni_set_java_vm(vm, nullptr);
      // ...and files the system picker hands over (content://) through the app.
      if (jobject ctx = appContext()) av_jni_set_android_app_ctx(ctx, nullptr);
    }
#endif
    // The engine places its picture for the OUTPUT's shape. Pocket's program is
    // a 1920x1080 picture (drawProgramTexture); without this the engine took
    // the portrait phone screen as the output and squeezed the picture.
    engine_ = std::make_unique<MediaEngine>(renderer_, audio_,
                                            // The sound as it played, for A/V SYNC on a cue other than the camera.
                                            [this](const std::vector<std::int16_t>& played) {
                                              offerNdiSound(played);   // and to NDI, while someone watches
                                              if (!avSyncTapOn_.load(std::memory_order_relaxed)) return;
                                              std::lock_guard<std::mutex> hold(avSyncLock_);
                                              if (avSyncFifo_.size() < 400) avSyncFifo_.push_back({played, SDL_GetTicksNS()});
                                            },
                                            MediaEngine::CuePathResolver {}, MediaEngine::DecodeDeviceProvider {},
                                            [this] { return MediaEngine::OutputModeHint {programW_, programH_, programHz_}; });
    engine_->setDrawsOwnTexture(true);
    engine_->setVolume(0.8f);

    // The desk's remote protocol on the desk's port, so Companion, scripts and
    // the desk itself drive Pocket as deck 1 (the same shape Mini answers in).
    // ON THE PHONE ONLY (USB through adb forward, and apps on the phone), as
    // Mini is without --remote. It listened on every network with no
    // passphrase: anyone on a venue's Wi-Fi could GO, BLACK, delete cues or
    // write a file with SNAP (security check 2026-11-25). Following a desk is
    // a connection Pocket makes, so it is unaffected.
    loadRemoteSettings();
    openRemotePort();
    loadMediaFolder();
    // The list starts with what is in the media folder and nothing else
    // (James, 11-20: it need not open with a row of patterns). Tests ask for
    // the demo list with DECKBOY_POCKET_DEMO=1.
    const char* demo = SDL_getenv("DECKBOY_POCKET_DEMO");
    const bool demoList = demo && demo[0] == '1';
    const std::pair<const char*, const char*> kFirstShow[] = {
        {"smpte-bars", "SMPTE colour bars"}, {"pocket-test", "Pocket Test"}, {"illusion", ""},
        {"swirl", ""}, {"lumia", ""}, {"fireside", ""}, {"crosshatch", "Crosshatch"}};
    for (const auto& [type, label] : kFirstShow) {
      if (!demoList) break;
      Cue cue;
      cue.kind = CueKind::Pattern;
      cue.path = std::string("pattern://") + type;
      const std::string generated = generatorPatternName(type);
      cue.name = generated.empty() ? label : generated;
      cue.width = 1920;
      cue.height = 1080;
      cue.formatName = "generated";
      cue.pauseOnLastFrame = true;
      cue.stillDurationSeconds = 0.0;
      cue.hasAudio = cue.audioEnabled = patternMakesSound(type);   // Pocket Test's pop, the A/V Sync card's burst
      cue.id = "pocket-" + std::to_string(++nextId_);   // the queue, the shuffle and SYNC find cues by id
      cues_.push_back(cue);
    }
    deckboy::lava::registerGenerator();   // hidden until found, as on the desk
    // The desk's effects as GPU compute shaders, where the renderer is
    // SDL_GPU (Vulkan on Android): null otherwise, and then the CPU runs them.
    gpuFx_ = deckboy::gpu::createGpuEffects(renderer_);
    SDL_Log("pocket: GPU effects %s", gpuFx_ ? deckboy::gpu::gpuEffectsBackend(gpuFx_).c_str() : "off (the CPU runs them)");
    // Portal, Shatter, Clouds and Ghastly: the desk's own plan and kernel.
    if (gpuFx_) {
      engine_->setTransitionLayerHook([this](SDL_Texture* outgoing, int w, int h, TransitionStyle style, double progress, double elapsed,
                                             std::uint64_t seed) -> SDL_Texture* {
        if (!gpuFx_ || !outgoing || w < 2 || h < 2) return nullptr;
        deckboy::gpu::TransitionPlan plan;
        if (!MediaEngine::planGpuTransition(style, w & ~1, h & ~1, progress, elapsed, seed, plan)) return nullptr;
        deckboy::gpu::TransitionSource source;
        source.texture = outgoing;
        source.stamp = (seed << 1) | 1u;   // the same picture for the whole transition: fetched once
        return deckboy::gpu::runGpuTransition(gpuFx_, kTransitionSlot, source, plan);
      });
    }
    if (!demoList) {
      std::error_code ec;
      const bool firstRun = !dbfs::exists(dbfs::path(statePath("pocket_list.deckboy")), ec);
      restoreList();
      if (firstRun && cues_.empty()) loadTour();   // a new Pocket opens with the Tour of tricks
    }
    loadThemes();
    loadFonts();
    loadSyncSettings();
    loadNdiSettings();
    loadShells();
    loadDefaults();
    loadUnlocks();
    loadHelpers();
    loadSplash();
    {
      size_t n = 0;
      const char* state = SDL_getenv("DECKBOY_STATE_DIR");
      if (char* saved = static_cast<char*>(SDL_LoadFile((std::string(state ? state : ".") + "/pocket_pill.txt").c_str(), &n))) {
        const int v = std::atoi(std::string(saved, n).c_str());
        if (v >= 0 && v < static_cast<int>(Pill::Count)) pill_ = static_cast<Pill>(v);
        SDL_free(saved);
      }
    }
    {
      size_t n = 0;
      const char* state = SDL_getenv("DECKBOY_STATE_DIR");
      if (char* saved = static_cast<char*>(SDL_LoadFile((std::string(state ? state : ".") + "/pocket_haptics.txt").c_str(), &n))) {
        haptics_ = !(n > 0 && saved[0] == '0');
        SDL_free(saved);
      }
    }
    return true;
  }

  // The desk's themes, and the one chosen last time (state/pocket.txt).
  void loadThemes() {
    const std::string data = std::string(SDL_getenv("DECKBOY_ROOT") ? SDL_getenv("DECKBOY_ROOT") : ".") + "/data/";
    size_t n = 0;
    if (char* index = static_cast<char*>(SDL_LoadFile((data + "themes/index.txt").c_str(), &n))) {
      std::string names(index, n);
      SDL_free(index);
      std::size_t at = 0;
      while (at < names.size()) {
        std::size_t end = names.find('\n', at);
        if (end == std::string::npos) end = names.size();
        std::string name = names.substr(at, end - at);
        at = end + 1;
        while (!name.empty() && (name.back() == '\r' || name.back() == ' ')) name.pop_back();
        if (!name.empty()) themes_.push_back(name);
      }
    }
    std::sort(themes_.begin(), themes_.end());
    std::string want = "pocket";
    const char* state = SDL_getenv("DECKBOY_STATE_DIR");
    if (state) {
      if (char* saved = static_cast<char*>(SDL_LoadFile((std::string(state) + "/pocket.txt").c_str(), &n))) {
        std::string line(saved, n);
        SDL_free(saved);
        if (line.rfind("theme\t", 0) == 0) {
          want = line.substr(6, line.find('\n') == std::string::npos ? std::string::npos : line.find('\n') - 6);
          while (!want.empty() && (want.back() == '\r' || want.back() == ' ')) want.pop_back();
        }
      }
    }
    setTheme(want);
  }

  // Where this phone starts on the wheel: picked once per install and kept,
  // so two phones (or a phone and a desk) on Rainbow Road look different at a
  // glance -- the point of a cycling theme. (Every phone calls itself
  // "localhost", so the desk's computer-name rule cannot work here.)
  double huePhase() {
    if (huePhase_ >= 0.0) return huePhase_;
    const char* state = SDL_getenv("DECKBOY_STATE_DIR");
    const std::string file = std::string(state ? state : ".") + "/pocket_phase.txt";
    size_t n = 0;
    if (char* saved = static_cast<char*>(SDL_LoadFile(file.c_str(), &n))) {
      huePhase_ = std::atof(std::string(saved, n).c_str());
      SDL_free(saved);
    }
    if (!(huePhase_ >= 0.0 && huePhase_ < 1.0)) {
      huePhase_ = static_cast<double>(SDL_rand(3600)) / 3600.0;
      const std::string text = std::to_string(huePhase_);
      SDL_SaveFile(file.c_str(), text.data(), text.size());
    }
    return huePhase_;
  }

  void serviceThemeHue() {
    if (gThemeHueCycle <= 0.0) return;
    const double turns = static_cast<double>(SDL_GetTicks()) / 1000.0 / gThemeHueCycle + huePhase();
    const int step = static_cast<int>((turns - std::floor(turns)) * 180.0) % 180;
    if (step == hueStep_) return;
    hueStep_ = step;
    turnTheme(step * 2.0);
    text_.clear();
  }

  void setTheme(const std::string& name) {
    const std::string data = std::string(SDL_getenv("DECKBOY_ROOT") ? SDL_getenv("DECKBOY_ROOT") : ".") + "/data/";
    if (!applyTheme(data, name)) return;
    theme_ = name;
    hueStep_ = -1;
    text_.clear();   // cached labels carry the old inks
    if (const char* state = SDL_getenv("DECKBOY_STATE_DIR")) {
      const std::string line = "theme\t" + name + "\n";
      SDL_SaveFile((std::string(state) + "/pocket.txt").c_str(), line.data(), line.size());
    }
  }

  void stepTheme(int by) {
    if (themes_.empty()) return;
    auto it = std::find(themes_.begin(), themes_.end(), theme_);
    int i = it == themes_.end() ? 0 : static_cast<int>(it - themes_.begin());
    i = (i + by + static_cast<int>(themes_.size())) % static_cast<int>(themes_.size());
    setTheme(themes_[static_cast<std::size_t>(i)]);
  }

  // Every playable file in the app's media folder, in name order:
  // Android/data/<app>/files/media on the phone (copy files there over USB).
  void loadMediaFolder() {
    std::string base;
#if defined(SDL_PLATFORM_ANDROID)
    if (const char* ext = SDL_GetAndroidExternalStoragePath()) base = ext;
#endif
    if (base.empty()) base = SDL_GetPrefPath("Deckboy", "Pocket");
#if !defined(SDL_PLATFORM_ANDROID)
    // A check's own Pocket keeps its media and shows in its own folder too.
    if (const char* home = SDL_getenv("DECKBOY_POCKET_HOME"); home && *home) base = home;
#endif
    mediaDir_ = joinPath(base, "media");
    SDL_CreateDirectory(mediaDir_.c_str());
    showsDir_ = joinPath(base, "shows");
    SDL_CreateDirectory(showsDir_.c_str());
    std::vector<dbfs::path> files;
    std::error_code ec;
    for (const auto& entry : dbfs::directory_iterator(dbfs::path(mediaDir_), ec)) {
      if (entry.is_regular_file(ec) && deckboy::core::media::isAcceptableMediaPath(entry.path())) {
        files.push_back(entry.path());
      }
    }
    std::sort(files.begin(), files.end());
    for (const dbfs::path& f : files) {
      std::optional<Cue> probed = deckboy::core::media::probeCue(f);
      if (!probed) {
        SDL_Log("pocket: could not read %s", f.string().c_str());
        continue;
      }
      Cue cue = std::move(*probed);
      cue.id = "pocket-" + std::to_string(++nextId_);
      applyDefaults(cue);   // what new cues start with (MENU > SHOW)
      if (cue.kind == CueKind::Image) cue.stillDurationSeconds = 0.0;  // a still holds until the next GO
      cue.pauseOnLastFrame = true;
      cues_.push_back(std::move(cue));
    }
    SDL_Log("pocket: %zu media cues from %s", cues_.size(), mediaDir_.c_str());
  }

  void shutdown() {
    clearAreaDelay();
    if (areaBase_) SDL_DestroyTexture(areaBase_);
    if (areaTexture_) SDL_DestroyTexture(areaTexture_);
    {
      std::lock_guard<std::mutex> hold(genLock_);
      genQuit_ = true;
    }
    genCv_.notify_all();
    if (genThread_.joinable()) genThread_.join();
    if (engine_) engine_->setLookTexture(nullptr, 0, 0);
    if (gpuFx_) deckboy::gpu::destroyGpuEffects(gpuFx_);
    if (stillsThread_.joinable()) stillsThread_.join();
    for (auto& [id, list] : stillsTex_) for (SDL_Texture* t : list) if (t) SDL_DestroyTexture(t);
    dirCancel_ = true;
    if (dirThread_.joinable()) dirThread_.join();
    fetchStop_ = true;
    if (fetchThread_.joinable()) fetchThread_.join();
    ndiStop(false);
#if defined(DECKBOY_HAS_NDI_SDK)
    ndiApi_.shutdown();
#endif
    if (ndiTex_) SDL_DestroyTexture(ndiTex_);
    dropFollowSocket();
    closePads();
    if (shellTex_) SDL_DestroyTexture(shellTex_);
    for (RemoteClient& c : clients_) closeSocket(c.socket);
    if (listen_ != kInvalidSocket) closeSocket(listen_);
    if (mic_) { SDL_DestroyAudioStream(mic_); mic_ = nullptr; }
    if (accel_) { SDL_CloseSensor(accel_); accel_ = nullptr; }
    if (gyro_) { SDL_CloseSensor(gyro_); gyro_ = nullptr; }
    deckboy::effects::publishPhoneLfo(0.5f, 0.5f, 0.0f, 0.0f);
    engine_.reset();
    text_.clear();
    for (TTF_Font* f : {pixel_, pixelSmall_, pixelTiny_, sans_, mono_, printFont_, textCueFont_}) if (f) { deckboy::render::shaping::forgetFace(f); TTF_CloseFont(f); }
    if (audio_) SDL_DestroyAudioStream(audio_);
    if (renderer_) SDL_DestroyRenderer(renderer_);
    if (window_) SDL_DestroyWindow(window_);
    TTF_Quit();
    SDL_Quit();
  }

  // Idle: nothing on air, nobody touching for three seconds, nothing
  // moving on the screen. Then a frame waits up to 100 ms for an event
  // (without taking it), so the phone draws ten times a second instead of
  // sixty and still wakes the moment a finger lands.
  bool idle() const {
    const Uint64 now = SDL_GetTicks();
    if (active_ >= 0 && !black_) return false;
    if (now - lastInputMs_ < 3000) return false;
    if (splashing() || splashEnding()) return false;
    if (faceShown() && !faceAsleep()) return false;   // she moves; asleep she barely does
    if (now < addedFlashUntil_) return false;
    if (follow_ != Follow::Off || hostEditing_ || passEditing_ || renameIndex_ != -1 || calcOpen_ || pickerOpen_) return false;
    if (now < noticeUntil_ || now < ghostUntil_ || (undoCue_ && now < undoUntil_)) return false;
    if (!fingers_.empty() || drag_ != Drag::None) return false;
    return true;
  }

  void waitIfIdle() {
    if (idle() && padHeld_ == 0 && !padBackDown_) SDL_WaitEventTimeout(nullptr, 100);   // a held pad repeats
  }

  bool event(const SDL_Event& e) {
    switch (e.type) {   // a person doing something, not the system
      case SDL_EVENT_FINGER_DOWN: case SDL_EVENT_FINGER_MOTION: case SDL_EVENT_FINGER_UP:
      case SDL_EVENT_KEY_DOWN: case SDL_EVENT_TEXT_INPUT: case SDL_EVENT_MOUSE_BUTTON_DOWN: case SDL_EVENT_MOUSE_WHEEL:
      case SDL_EVENT_GAMEPAD_BUTTON_DOWN: case SDL_EVENT_JOYSTICK_BUTTON_DOWN: case SDL_EVENT_JOYSTICK_HAT_MOTION:
        lastInputMs_ = SDL_GetTicks();
        break;
      default:
        break;
    }
    if (padEvent(e)) return true;
    switch (e.type) {
      case SDL_EVENT_QUIT:
        autosaveList();
        return false;
      case SDL_EVENT_WILL_ENTER_BACKGROUND:
      case SDL_EVENT_TERMINATING:
        autosaveList();   // Android may end Pocket from here without asking
        break;
      case SDL_EVENT_TEXT_INPUT:
        if (passEditing_) {
          for (const char* c = e.text.text; *c; ++c) {
            if (static_cast<unsigned char>(*c) > ' ' && static_cast<unsigned char>(*c) < 127 && passDraft_.size() < 64) passDraft_ += *c;
          }
        } else if (hostEditing_) {
          for (const char* c = e.text.text; *c; ++c) {
            if ((std::isalnum(static_cast<unsigned char>(*c)) || *c == '.' || *c == ':' || *c == '-') && followHost_.size() < 64) {
              followHost_ += *c;
            }
          }
        } else if (renameIndex_ != -1 && renameText_.size() < 200) {
          renameText_ += e.text.text;   // any language: SDL hands over UTF-8
        }
        break;
      case SDL_EVENT_KEY_DOWN:
        if (passEditing_) {
          if (e.key.key == SDLK_BACKSPACE && !passDraft_.empty()) passDraft_.pop_back();
          else if (e.key.key == SDLK_RETURN || e.key.key == SDLK_KP_ENTER) endPassEdit(true);
          else if (e.key.key == SDLK_AC_BACK || e.key.key == SDLK_ESCAPE) { wantNetworkAfterPass_ = false; endPassEdit(false); }
          return true;
        }
        if (hostEditing_) {
          if (e.key.key == SDLK_BACKSPACE && !followHost_.empty()) followHost_.pop_back();
          else if (e.key.key == SDLK_RETURN || e.key.key == SDLK_KP_ENTER) { endHostEdit(); startFollowing(); }
          else if (e.key.key == SDLK_AC_BACK || e.key.key == SDLK_ESCAPE) endHostEdit();
          return true;
        }
        if (renameIndex_ != -1) {
          if (e.key.key == SDLK_BACKSPACE && !renameText_.empty()) {
            // one whole character, however many bytes it took
            std::size_t cut = renameText_.size() - 1;
            while (cut > 0 && (static_cast<unsigned char>(renameText_[cut]) & 0xC0) == 0x80) --cut;
            renameText_.erase(cut);
          } else if (e.key.key == SDLK_RETURN || e.key.key == SDLK_KP_ENTER) {
            endRename(true);
          } else if (e.key.key == SDLK_AC_BACK || e.key.key == SDLK_ESCAPE) {
            endRename(false);
          }
          return true;
        }
        switch (e.key.key) {
          case SDLK_RIGHT: case SDLK_PAGEDOWN: case SDLK_SPACE: go(); break;
          case SDLK_LEFT: case SDLK_PAGEUP: back(); break;
          case SDLK_UP: select(selected_ - 1); break;
          case SDLK_DOWN: select(selected_ + 1); break;
          case SDLK_B: black_ = !black_; break;
          case SDLK_MENU: menuOpen_ = !menuOpen_; break;
          case SDLK_A: openPicker(); break;
          case SDLK_AC_BACK:   // Back closes what is open; it never quits mid-show
            if (phoneFull_) phoneFull_ = false;
            else if (sheet_ >= 0) sheet_ = -1;
            else if (menuOpen_) menuOpen_ = false;
            return true;
          default: break;
        }
        break;
      case SDL_EVENT_MOUSE_WHEEL:
        if (menuOpen_ && menuScrollMax() > 0) {
          menuScroll_ = std::clamp(menuScroll_ - e.wheel.y * 6 * unit_, 0.0f, menuScrollMax());
        }
        break;
      case SDL_EVENT_FINGER_DOWN: {
        const SDL_FPoint pt {e.tfinger.x * pxW_, e.tfinger.y * pxH_};
        fingers_[e.tfinger.fingerID] = pt;
        if (gesture_ || (sheet_ >= 0 && page_ == Page::Place && !calcOpen_ && inside(picRect_, pt.x, pt.y))) {
          beginGesture();
        } else if (fingers_.size() == 1) {
          onDown(pt.x, pt.y);
        }
        break;
      }
      case SDL_EVENT_FINGER_MOTION: {
        const SDL_FPoint pt {e.tfinger.x * pxW_, e.tfinger.y * pxH_};
        fingers_[e.tfinger.fingerID] = pt;
        if (gesture_) moveGesture();
        else if (fingers_.size() == 1) onMove(pt.x, pt.y);
        break;
      }
      case SDL_EVENT_FINGER_UP:
      case SDL_EVENT_FINGER_CANCELED:
        fingers_.erase(e.tfinger.fingerID);
        if (heldPad_ >= 0 && fingers_.empty()) padReleased();
        tbarDir_ = 0;   // the T-bar stays where it is (a quick GO tap was never held: it runs on)
        tbarFromGo_ = false;
        if (menuPress_) {   // a scrolling page's button: it answers now, if the finger stayed put
          menuPress_ = false;
          if (!menuDragged_ && e.type == SDL_EVENT_FINGER_UP && menuOpen_) pressHit(downX_, downY_);
        }
        if (gesture_) {
          if (fingers_.empty()) gesture_ = false;
          else beginGesture();   // one finger lifted: carry on from here with the rest
        }
        if (trayDrag_ >= 0) finishTrayDrag();
        drag_ = Drag::None;
        activeSlider_ = -1;
        holdRow_ = -1;
        if (swiping_ && swipeRow_ >= 0 && -swipeDx_ >= kSwipeDelete * unit_) {
          if (swipeRow_ == active_) {
            notice_ = "On air: take another cue first, or DELETE it in its sheet";
            noticeUntil_ = SDL_GetTicks() + 3000;
          } else {
            deleteCueAt(swipeRow_);
          }
        }
        swipeRow_ = -1;
        swiping_ = false;
        swipeDx_ = 0;
        picHoldSince_ = 0;
        if (pillDownAt_ && fingers_.empty()) {   // a tap on the left pill, not a hold
          pillDownAt_ = 0;
          doPill();
        }
        break;
      case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
      case SDL_EVENT_WINDOW_SAFE_AREA_CHANGED:
        loadFonts();
        break;
      default:
        break;
    }
    return true;
  }

  void frame() {
    servicePads();
    serviceSeal2();
    serviceNook();
    const Uint64 t0 = SDL_GetPerformanceCounter();
    if (splashPending_) {
      splashPending_ = false;
      splashUntil_ = SDL_GetTicks() + kSplashMs;
    }
    takePicks();
    // The show's LFO clock, as the desk publishes its own: every ~ reads it
    // (sources, effects, shaders, masks). The beat is the show's tempo (or
    // Link's), the one the sampler plays to; the sound is the programme's.
    if (engine_) serviceBeatClock();
    {   // frames per second, for STATUS
      ++fpsFrames_;
      const Uint64 nowMs = SDL_GetTicks();
      if (nowMs - fpsSince_ >= 1000) {
        fps_ = static_cast<double>(fpsFrames_) * 1000.0 / static_cast<double>(nowMs - fpsSince_);
        picFps_ = static_cast<double>(genShown_) * 1000.0 / static_cast<double>(nowMs - fpsSince_);
        genShown_ = 0;
        fpsFrames_ = 0;
        fpsSince_ = nowMs;
      }
    }
    if (SDL_GetTicks() >= autosaveAt_) {
      autosaveAt_ = SDL_GetTicks() + 4000;
      autosaveList();
    }
    pollRemote();
    pollFollow();
    tbarService();
    serviceDirection();
    serviceStills();
    // A picture the engine could not read is SAID, never left as black: the
    // phone's pictures all came up black once, with nothing said (11-26).
    if (engine_ && engine_->consumeStillDecodeFailure()) {
      const std::string name = active_ >= 0 && active_ < static_cast<int>(cues_.size())
                                 ? cues_[static_cast<std::size_t>(active_)].name : std::string();
      notice_ = deckboy::core::i18n::format("Could not read {1}", {name});
      noticeUntil_ = SDL_GetTicks() + 4000;
    }
    serviceMeter();
    // holding the left pill opens its choices (MENU > SKIN > LEFT BUTTON)
    if (pillDownAt_ && SDL_GetTicks() - pillDownAt_ > 600) {
      pillDownAt_ = 0;
      menuOpen_ = true;
      menuTab_ = 4;
      sheet_ = -1;
      buzz("lock");
      notice_ = "Choose what the left button does";
      noticeUntil_ = SDL_GetTicks() + 2500;
    }
    // holding the picture during a show opens PLACE for the live cue
    if (picHoldSince_ && SDL_GetTicks() - picHoldSince_ > 500) {
      picHoldSince_ = 0;
      if (active_ >= 0 && sheet_ < 0) {
        if (liveIsSurf()) {
          surfTray_ = true;   // THROW IN: the list gives way to what can go in the water
        } else {
          openSheet(active_);
          page_ = Page::Place;
        }
        buzz("lock");
      }
    }
    if (follow_ != loggedFollow_) {
      SDL_Log("pocket: sync %s -> %s %s", followHeadline(loggedFollow_).c_str(), followHeadline(follow_).c_str(),
              followError_.c_str());
      loggedFollow_ = follow_;
    }
    serviceShake();
    serviceSampler();
    serviceCamera();
    serviceMic();
    servicePhoneLfo();
    engine_->update();
    // Animated generators (Swirl, Fireside, Lumia...) are redrawn every tick
    // from the wall clock, as the desk's update loop does; without this they
    // show their first frame and stop.
    if (active_ >= 0) {
      const Cue& c = cues_[static_cast<std::size_t>(active_)];
      if (builtOnWorker(c) && engine_->hasPictureToShow()) {
        serviceGenerator(c);
      } else if (c.kind == CueKind::Pattern && (patternTypeIsAnimated(c.path) || deckboy::params::paramLfosOn(c)) &&
                 engine_->hasPictureToShow()) {
        engine_->rebuildPatternFrame(c, static_cast<double>(SDL_GetTicks()) / 1000.0);
      } else if (c.kind == CueKind::VideoSynth) {
        engine_->rebuildVideoSynthFrame(c, static_cast<double>(SDL_GetTicks()) / 1000.0, engine_->programAudioLevel01());
      }
    }
    serviceAvSync();
    updatePixelHook();
    // A look left over from effects since removed. (A take needs nothing
    // here: the engine copies the outgoing look into its transition and
    // starts the incoming cue without one.)
    if (active_ < 0 || !deckboy::effects::cueEffectStackActive(cues_[static_cast<std::size_t>(active_)].effects)) {
      engine_->setLookTexture(nullptr, 0, 0);
    }
    if (active_ >= 0 && !black_) {
      const Cue& live = cues_[static_cast<std::size_t>(active_)];
      if (!builtOnWorker(live) && deckboy::effects::cueEffectStackActive(live.effects) && effectsMove(live.effects)) engine_->refreshPixelHook();
    }
    const Uint64 t1 = SDL_GetPerformanceCounter();
    followEnd();
    serviceWaiting();
    takePipActions();
    pollHealth();
    serviceThemeHue();
    gWantsPip.store(active_ >= 0 && !black_);
    updateShowRunning();
    // Hold a cue for its sheet.
    if (holdRow_ >= 0 && SDL_GetTicks() - holdStart_ > 450) {
      openSheet(holdRow_);
      holdRow_ = -1;
    }
    drawProgramTexture();
    serviceNdi();
    prepareAreaPicture();
    const Uint64 t2 = SDL_GetPerformanceCounter();
    drawOutputScreen();
    const Uint64 t3 = SDL_GetPerformanceCounter();
    layout();
    SDL_Renderer* r = renderer_;
    sendDeskPicture();   // the desk runs this list: what is on air, small
    hits_.clear();
    sliders_.clear();
    // Picture-in-picture and full screen: the program alone.
    if (gInPip.load() || phoneFull_) {
      drawProgramAlone(phoneFull_ && !gInPip.load());
      takeSnap();
      SDL_RenderPresent(r);
      return;
    }
    // The shell stays behind every portrait screen, menus and pages included:
    // a flat sheet behind MENU read as a white page (James, 11-20). Only the
    // show screen lets the shell's own windows and buttons stand in for
    // Pocket's (shellFace); editing draws its panels over the shell.
    // Landscape has no rendered shells yet: it keeps the chosen shell's own
    // colours, sampled from its picture (James 11-23: "it should stay in
    // the same theme"), and puts the theme's back when the frame is done.
    const bool shellColours = landscape_ && shellTex_ && shellPal_.valid && !(shellWideTex_ && !editing_);
    const std::array<Ink, 8> themeInks {kShell, kShellShade, kBezel, kPad, kButton, kButtonLit, kPill, kPrint};
    if (shellColours) {
      kShell = shellPal_.shell; kShellShade = shellPal_.shade; kBezel = shellPal_.bezel; kPad = shellPal_.pad;
      kButton = shellPal_.button; kButtonLit = shellPal_.buttonLit; kPill = shellPal_.pill; kPrint = shellPal_.print;
    }
    if (shellTex_ && !landscape_ && !compact_) drawShell();
    else if (shellWideTex_ && landscape_ && !editing_) drawShellWide();
    else fillRect(r, kShell, {0, 0, pxW_, pxH_});
    drawProgram();
    drawTbar();
    drawPlaceHandles();
    if (hostEditing_) drawTextEditor("DESK ADDRESS", followHost_, "ENTER TO FOLLOW");
    if (passEditing_) drawTextEditor("REMOTE PASSPHRASE", passDraft_, "8 OR MORE CHARACTERS, ENTER TO KEEP");
    if (renameIndex_ >= 0) drawTextEditor("CUE NAME", renameText_, "ENTER TO KEEP, BACK TO LEAVE IT");
    if (renameIndex_ == kNamingShow) drawTextEditor("SHOW NAME", renameText_, "ENTER TO SAVE, BACK TO LEAVE IT");
    if (renameIndex_ == kNamingPlaylist) drawTextEditor("PLAYLIST NAME", renameText_, "ENTER TO KEEP, BACK TO LEAVE IT");
    if (renameIndex_ == kEditingWords) drawTextEditor("WORDS", renameText_, "ENTER TO KEEP.  /  STARTS A NEW LINE");
    if (sheet_ >= 0) {
      drawSheet();
    } else if (menuOpen_) {
      drawMenu();
      if (aboutPage()) drawControls();
    } else {
      if (!compact_) {   // the compact face: ON and NEXT under the picture instead
        if (samplerOn_) drawSampler();
        else drawCueList();
      }
      drawControls();
    }
    if (shellColours) {
      kShell = themeInks[0]; kShellShade = themeInks[1]; kBezel = themeInks[2]; kPad = themeInks[3];
      kButton = themeInks[4]; kButtonLit = themeInks[5]; kPill = themeInks[6]; kPrint = themeInks[7];
    }
    takeSnap();
    SDL_RenderPresent(r);
    traceFrame(t0, t1, t2, t3, SDL_GetPerformanceCounter());
    if (pressedUntil_ && SDL_GetTicks() > pressedUntil_) pressed_ = Pressed::None, pressedUntil_ = 0;
  }

 private:
  enum class Pressed { None, Go, Back, Up, Down, Left, Right, Black, Menu };

  void loadFonts() {
    int w = 0, h = 0;
    SDL_GetRenderOutputSize(renderer_, &w, &h);
    pxW_ = static_cast<float>(w);
    pxH_ = static_cast<float>(h);
    SDL_Rect safe {0, 0, w, h};
    SDL_GetWindowSafeArea(window_, &safe);
    // The safe area is in window points; the renderer draws in pixels.
    int ww = 0, wh = 0;
    SDL_GetWindowSize(window_, &ww, &wh);
    const float sx = ww > 0 ? pxW_ / static_cast<float>(ww) : 1.0f;
    const float sy = wh > 0 ? pxH_ / static_cast<float>(wh) : 1.0f;
    safe_ = {safe.x * sx, safe.y * sy, safe.w * sx, safe.h * sy};
    // THE LAYOUT'S OWN RECTANGLE. Pocket is drawn 72 units across its short
    // side and needs at least kLayoutLong along its long one (the 16:9 phone:
    // 72 x 128; the shells' plates are 72 x 156 with a band that gives way).
    // The unit was the short side over 72 and nothing else, so a screen near
    // square -- a flip phone's cover screen (720 x 748), a fold's inner one
    // (2160 x 1856), a tablet -- ran the layout off its long side: the pad over
    // the picture, rows on rows (James 11-26). Now the unit fits BOTH ways, the
    // way up (upright or on its side) that gives the larger unit wins, and the
    // layout takes that rectangle (layoutRect, every frame); safe_ becomes it,
    // so everything placed from safe_ follows. A phone's usual shape gets
    // exactly what it had: there the short side was already the limit.
    {
      constexpr float kLayoutLong = 128.0f;
      screenSafe_ = safe_;
      const float uTall = std::min(safe_.w / 72.0f, safe_.h / kLayoutLong);
      const float uWide = std::min(safe_.h / 72.0f, safe_.w / kLayoutLong);
      wideWay_ = uWide > uTall || (uWide == uTall && safe_.w > safe_.h);
      unit_ = wideWay_ ? uWide : uTall;
      // THE COMPACT FACE (James 11-26): upright on a small screen near square
      // (a flip phone's cover screen), a unit came out under 4 dp and every
      // word too small to read. There the list and the pad step behind MENU,
      // and what is left -- the picture, ON and NEXT, BACK and GO -- is drawn
      // 84 units tall instead of 128, so larger. DECKBOY_POCKET_DISPLAY_SCALE
      // stands in for the phone's density on a desktop build (tests).
      float density = std::max(1.0f, SDL_GetWindowDisplayScale(window_));
      if (const char* forced = SDL_getenv("DECKBOY_POCKET_DISPLAY_SCALE")) density = std::max(0.5f, static_cast<float>(std::atof(forced)));
      compact_ = !wideWay_ && unit_ / density < 4.0f && safe_.h < safe_.w * 1.6f;
      if (compact_) unit_ = std::min(safe_.w / 72.0f, safe_.h / 84.0f);
      layoutRect();
    }
    const float u = unit_;
    const std::string data = std::string(SDL_getenv("DECKBOY_ROOT") ? SDL_getenv("DECKBOY_ROOT") : ".") + "/data/";
    text_.clear();
    for (TTF_Font* f : {pixel_, pixelSmall_, pixelTiny_, sans_, mono_, printFont_}) if (f) { deckboy::render::shaping::forgetFace(f); TTF_CloseFont(f); }
    pixel_ = TTF_OpenFont((data + "PressStart2P.ttf").c_str(), 2.6f * u);
    pixelSmall_ = TTF_OpenFont((data + "PressStart2P.ttf").c_str(), 1.6f * u);
    pixelTiny_ = TTF_OpenFont((data + "PressStart2P.ttf").c_str(), 1.25f * u);   // a button label that would not fit
    sans_ = TTF_OpenFont((data + "fonts/LiberationSans-Regular.ttf").c_str(), 3.0f * u);
    mono_ = TTF_OpenFont((data + "fonts/LiberationMono-Regular.ttf").c_str(), 2.9f * u);
    static bool spoken = false;
    dataDir_ = data;
    if (!spoken) {   // once: fonts reopen whenever the phone turns
      spoken = true;
      size_t n = 0;
      if (char* saved = static_cast<char*>(SDL_LoadFile(statePath("pocket_language.txt").c_str(), &n))) {
        language_ = std::string(saved, n);
        SDL_free(saved);
        while (!language_.empty() && (language_.back() == '\n' || language_.back() == '\r' || language_.back() == ' ')) language_.pop_back();
      }
      applyLanguage(data, sans_, language_);
    }
    // The left pill's word, printed to match the MENU the shell prints beside
    // it. The shells set MENU at Blender text size 2.0, which comes out smaller
    // than Liberation Mono at 2.0 units: on a phone MENU's capitals were 14.5 px
    // to the word's 19.5 (James 11-27: "still too big"). 1.5 units matches them.
    printFont_ = TTF_OpenFont((data + "fonts/LiberationMono-Regular.ttf").c_str(), kPrintSize * u);
    {
      using deckboy::render::shaping::registerFace;
      if (pixel_) registerFace(pixel_, data + "PressStart2P.ttf", 2.6f * u);
      if (pixelSmall_) registerFace(pixelSmall_, data + "PressStart2P.ttf", 1.6f * u);
      if (pixelTiny_) registerFace(pixelTiny_, data + "PressStart2P.ttf", 1.25f * u);
      if (sans_) registerFace(sans_, data + "fonts/LiberationSans-Regular.ttf", 3.0f * u);
      if (mono_) registerFace(mono_, data + "fonts/LiberationMono-Regular.ttf", 2.9f * u);
      if (printFont_) registerFace(printFont_, data + "fonts/LiberationMono-Regular.ttf", kPrintSize * u);
    }
    if (!pixel_ || !mono_) SDL_Log("pocket: fonts missing under %s (%s)", data.c_str(), SDL_GetError());
  }

  // Where everything goes, from the phone's own shape.
  //
  // PORTRAIT: the program panel on top (its title strip carries LIVE, the
  // output, notices, the meter and the battery), the cue list taking every
  // millimetre left, the buttons at the bottom. A short phone (status bar and
  // gesture bar taking their share) gets a shorter button strip before the
  // list loses a row. Editing (a cue sheet or MENU open), the program shrinks
  // to its picture and the page takes the rest.
  //
  // LANDSCAPE (Advance-style): the pad and BLACK / MENU on the left, the
  // picture and the cue list in the middle, GO and BACK on the right.
  // Editing: the picture on the left, the page on the right.
  // The portrait strip of buttons (pad, GO, BACK, the two pills), where the
  // rendered faces draw theirs. Placed in every portrait layout: the show
  // screen uses them, and ABOUT keeps them in reach for the codes.
  void placeButtons(float H) {
    const float u = unit_, x0 = safe_.x, y0 = safe_.y;
    auto at = [&](float x, float y) { return SDL_FPoint {x0 + x * u, y0 + y * u}; };
    const float stripH = 44.0f;   // the rendered faces are drawn with this strip
    strip_ = {x0, y0 + (H - stripH) * u, safe_.w, stripH * u};
    const float cy = (H - stripH) + (stripH - 10) / 2;
    padCentre_ = at(17, cy);
    goCentre_ = at(57, cy - 5);
    backCentre_ = at(41, cy + 8);
    blackPill_ = {x0 + 18 * u, y0 + (H - 9.5f) * u, 12 * u, 4 * u};
    menuPill_ = {x0 + 36 * u, y0 + (H - 9.5f) * u, 12 * u, 4 * u};
  }

  // MENU > PHONE > ABOUT, upright: the buttons below it do nothing but listen.
  bool aboutPage() const { return menuOpen_ && menuTab_ == 6 && !landscape_; }

  // The layout's rectangle in the screen's safe area (see loadFonts). Upright:
  // 72 units wide, centred, the whole height (the cue list takes what is
  // spare). On its side: the whole width, and the whole height too -- the
  // picture and the list grow into it -- except under a rendered shell's
  // sideways face, a fixed 72-unit picture whose frames the layout must sit
  // in: then a 72-unit band, centred, its plastic carried over the rest.
  void layoutRect() {
    const float u = unit_;
    if (!wideWay_) {
      const float layW = 72.0f * u;
      safe_ = {screenSafe_.x + (screenSafe_.w - layW) / 2, screenSafe_.y, layW, screenSafe_.h};
    } else if (shellWideTex_ && sheet_ < 0 && !menuOpen_) {
      const float layH = 72.0f * u;
      safe_ = {screenSafe_.x, screenSafe_.y + (screenSafe_.h - layH) / 2, screenSafe_.w, layH};
    } else {
      safe_ = screenSafe_;
    }
  }

  void layout() {
    layoutRect();
    const float u = unit_, x0 = safe_.x, y0 = safe_.y;
    landscape_ = safe_.w > safe_.h;
    editing_ = sheet_ >= 0 || menuOpen_;
    const float W = safe_.w / u, H = safe_.h / u;   // the layout's size, in units
    auto at = [&](float x, float y) { return SDL_FPoint {x0 + x * u, y0 + y * u}; };
    if (!landscape_ && compact_) {
      if (editing_) {
        // a smaller picture on top (PLACE still has it to touch), the page below
        const float picW = 40, picH = picW * 9.0f / 16.0f;
        program_ = {x0 + (72 - picW - 7) / 2 * u, y0 + u, (picW + 7) * u, (5 + 1 + picH + 1 + 2) * u};
        picRect_ = {program_.x + 3.5f * u, program_.y + 6 * u, picW * u, picH * u};
        sheetRect_ = {x0 + 2 * u, program_.y + program_.h + u, 68 * u, 0};
        sheetRect_.h = y0 + safe_.h - u - sheetRect_.y;
      } else {
        const float picH = (68 - 7) * 9.0f / 16.0f;
        // title 5, picture, ON and NEXT (two rows), margins
        program_ = {x0 + 2 * u, y0 + u, 68 * u, (5 + 1 + picH + 1 + 2 * 4.6f + 2.5f) * u};
        picRect_ = {program_.x + 3.5f * u, program_.y + 6 * u, 61 * u, picH * u};
        list_ = {};
        listLcd_ = {};
        strip_ = {};
        const float row = (program_.y + program_.h - y0) / u + 10;   // the buttons' centre line, in units
        backCentre_ = at(22, row);
        goCentre_ = at(50, row);
        padCentre_ = {-100000.0f, -100000.0f};   // no pad: the arrow keys still work
        blackPill_ = {x0 + 10 * u, y0 + (H - 8.5f) * u, 12 * u, 4 * u};
        menuPill_ = {x0 + 50 * u, y0 + (H - 8.5f) * u, 12 * u, 4 * u};
      }
    } else if (!landscape_) {
      if (editing_) {
        const float picH = (68 - 7) * 9.0f / 16.0f;
        program_ = {x0 + 2 * u, y0 + 1.5f * u, 68 * u, (5 + 1 + picH + 1 + 2.5f) * u};
        picRect_ = {program_.x + 3.5f * u, program_.y + 6 * u, 61 * u, picH * u};
        sheetRect_ = {x0 + 2 * u, program_.y + program_.h + 1.5f * u, 68 * u, 0};
        sheetRect_.h = y0 + safe_.h - u - sheetRect_.y;
        placeButtons(H);
        if (aboutPage()) sheetRect_.h = strip_.y - u - sheetRect_.y;   // the buttons stay in reach
      } else {
        const float picH = (68 - 7) * 9.0f / 16.0f;
        // title 5, picture, name and time 4.5, scrub 4, buttons 6, margins
        program_ = {x0 + 2 * u, y0 + 1.5f * u, 68 * u, (5 + 1 + picH + 1.2f + 4.5f + 4 + 6 + 2.5f) * u};
        picRect_ = {program_.x + 3.5f * u, program_.y + 6 * u, 61 * u, picH * u};
        placeButtons(H);
        list_ = {x0 + 2 * u, program_.y + program_.h + 1.5f * u, 68 * u, 0};
        list_.h = std::max(16 * u, strip_.y - list_.y - 1.5f * u);
      }
    } else {
      if (editing_) {
        // the picture on the left at the height's use, the page on the right
        const float pw = std::max(30.0f, std::min({W * 0.48f, (H - 12) * 16.0f / 9.0f + 7, W - 72.5f}));   // the page keeps 68
        const float picW = pw - 7, picH = picW * 9.0f / 16.0f;
        program_ = {x0 + 1.5f * u, y0 + 1.5f * u, pw * u, (5 + 1 + picH + 1 + 2.5f) * u};
        picRect_ = {program_.x + 3.5f * u, program_.y + 6 * u, picW * u, picH * u};
        sheetRect_ = {program_.x + program_.w + 1.5f * u, y0 + 1.5f * u, 0, (H - 3) * u};
        sheetRect_.w = x0 + safe_.w - 1.5f * u - sheetRect_.x;
      } else {
        // the middle: the program (title, picture, one row of name, time and
        // buttons) over the cue list, the controls either side. James 11-23:
        // same layout, used properly -- the program spans the middle, the
        // name and buttons share a row, and nothing overlaps the list.
        const float side = 30;   // the pad is 28 units across
        const float cw = W - 2 * side;
        const float listH = 3 * 5.2f + 5;   // three cues at least
        const float chrome = 5 + 1 + 1.2f + 6 + 2.5f;   // title, gaps, the row, margin
        const float picH = std::max(12.0f, std::min((cw - 7) * 9.0f / 16.0f, H - 3 - 1.5f - listH - chrome));
        program_ = {x0 + side * u, y0 + 1.5f * u, cw * u, (chrome + picH) * u};
        // James 11-23: "the preview window seems slightly small in landscape".
        // The frame stays where the shells have it; inside it the picture
        // takes the frame's whole height, the transport stands in a column to
        // its right, and the cue's name and time go up into the title strip.
        // On a phone 128 units across (16:9) the column left the picture 44
        // wide with 14 units of empty screen above and below it (James 11-26:
        // "the negative space on the wide ones is a bit weird"): there the
        // transport goes in a row under the picture instead, as upright.
        // Whichever shows the larger picture is used.
        {
          const float lcdH = chrome + picH - 6 - 2.5f;   // the LCD's room below the title
          const float colW = std::min(lcdH * 16.0f / 9.0f, cw - 5 - 2 - 1 - 16);   // the LCD, its margins, a gap, the column
          const float colH = colW * 9.0f / 16.0f;
          const float rowH = std::min(lcdH - 6.2f, (cw - 7) * 9.0f / 16.0f);   // a gap and the 5-unit row below
          const float rowW = rowH * 16.0f / 9.0f;
          columnTransport_ = colW * colH >= rowW * rowH;
          if (columnTransport_) {
            picRect_ = {program_.x + 3.5f * u, program_.y + 6 * u + (lcdH - colH) / 2 * u, colW * u, colH * u};
          } else {
            picRect_ = {program_.x + 3.5f * u + (cw - 7 - rowW) / 2 * u, program_.y + 6 * u + (lcdH - 6.2f - rowH) / 2 * u,
                        rowW * u, rowH * u};
          }
        }
        list_ = {x0 + side * u, program_.y + program_.h + 1.5f * u, cw * u, 0};
        list_.h = y0 + safe_.h - 1.5f * u - list_.y;
        strip_ = {};
        padCentre_ = at(side / 2, H * 0.40f);
        // labels under them end 2 units above the edge, clear of a gesture bar.
        // A rendered shell on its side has its pills centred 65 units down
        // (devices.py WIDEAPP: y -29 of a 72-unit band) with MENU printed
        // under its own: there the pills, their touch and the left pill's word
        // follow the plate, or the word sat 2 units above the printed MENU.
        const float pillTop = shellWideTex_ ? H - 9 : H - 11;
        blackPill_ = {x0 + 2 * u, y0 + pillTop * u, (side - 5) / 2 * u, 4 * u};
        menuPill_ = {x0 + (3 + (side - 5) / 2) * u, y0 + pillTop * u, (side - 5) / 2 * u, 4 * u};
        goCentre_ = at(W - side / 2, H * 0.34f);
        backCentre_ = at(W - side / 2 - 4, H * 0.64f);
      }
    }
    header_ = {program_.x + 5 * u, program_.y + 1.2f * u, program_.w - 21 * u, 3.2f * u};
  }

  // A still, a generator or a text cue: "holds until GO" only when it does.
  // One that goes on by itself (shown for so many seconds) counts like a clip:
  // the engine's clock runs for it (initStillTimer).
  std::string timedStillClock(const Cue& c, const char* gap) const {
    const double length = engine_->duration();
    if (c.stillDurationSeconds <= 0.0 || length <= 0.0) return "holds until GO";
    const double at = std::clamp(engine_->position(), 0.0, length);
    return timecode(at, 25.0) + gap + timecode(length - at, 25.0);
  }

  void drawProgram() {
    SDL_Renderer* r = renderer_;
    const float u = unit_;
    if (!shellFace()) fillRound(r, kBezel, program_, 3 * u);
    // the title strip: the LED, then a notice (or what this phone follows, or
    // LIVE and the output), the meter and the battery at the right
    const bool live = active_ >= 0 && !black_;
    fillCircle(r, live ? Ink {255, 50, 30} : Ink {70, 20, 20}, {program_.x + 3 * u, program_.y + 2.8f * u}, 0.9f * u);
    const std::string health = healthLabel();
    int hw = 0, hh = 0;
    if (pixelSmall_ && !health.empty()) deckboy::render::shaping::textSize(pixelSmall_, health.c_str(), 0, &hw, &hh);
    const float right = program_.x + program_.w - 2.5f * u;
    if (!health.empty()) {
      text_.draw(pixelSmall_, health, thermal_ >= 3 ? Ink {230, 80, 70} : Ink {170, 170, 180},
                 {right - static_cast<float>(hw), program_.y + 1.2f * u, static_cast<float>(hw) + 1, 3.2f * u});
    }
    const float meterW = 11 * u;
    const float meterX = right - static_cast<float>(hw) - u - meterW;
    drawMeter({meterX, program_.y + 1.0f * u, meterW, 3.4f * u}, false);
    const SDL_FRect title {program_.x + 5 * u, program_.y + 1.2f * u, meterX - program_.x - 6 * u, 3.2f * u};
    if (splashing()) {
      text_.draw(pixelSmall_, std::string("DECKBOY POCKET ") + deckboy::core::version::kVersion, Ink {235, 225, 160}, title);
    } else if (SDL_GetTicks() < noticeUntil_) {
      text_.draw(pixelSmall_, notice_, Ink {235, 225, 160}, title);
    } else if (follow_ != Follow::Off) {
      text_.draw(pixelSmall_, followHeadline(), follow_ == Follow::Following && !backupLive_ ? Ink {170, 170, 180} : Ink {230, 80, 70}, title);
    } else if (landscape_ && !editing_ && active_ >= 0) {
      // landscape: the name and time live up here (the picture has the room below)
      const Cue& onAirCue = cues_[static_cast<std::size_t>(active_)];
      std::string clock = timedStillClock(onAirCue, " -");
      if (cueHasTimeline(onAirCue)) {
        const double at = engine_->position();
        clock = timecode(std::max(0.0, at - cueIn(onAirCue)), onAirCue.fps) + " -" + timecode(std::max(0.0, cueOut(onAirCue) - at), onAirCue.fps);
      }
      text_.drawName(pixelSmall_, deckboy::core::i18n::translate(live ? "LIVE" : (black_ ? "BLACK" : "READY")) + "  " + onAirCue.name + "   " + clock +
                                  (outputsLabel().empty() ? std::string() : "   " + outputsLabel()),
                 Ink {170, 170, 180}, title);
    } else {
      text_.draw(pixelSmall_, std::string(live ? "LIVE" : (black_ ? "BLACK" : "READY")) + "   " +
                                  (outputsLabel().empty() ? std::string("NO OUTPUT") : outputsLabel()),
                 Ink {170, 170, 180}, title);
    }
    const SDL_FRect lcd {program_.x + 2.5f * u, program_.y + 5 * u, program_.w - 5 * u, program_.h - 7.5f * u};
    fillRect(r, kLight, lcd);
    const SDL_FRect pic = picRect_;
    fillRect(r, kBlack, pic);
    if (programTex_) drawProgramIn(fitProgram(pic));
    if (SDL_GetTicks() < focusMarkUntil_) {   // where a tap focused the camera
      const float m = 3.5f * unit_, t = std::max(2.0f, 0.3f * unit_);
      const Ink y {255, 210, 60};
      fillRect(renderer_, y, {focusMarkX_ - m, focusMarkY_ - m, 2 * m, t});
      fillRect(renderer_, y, {focusMarkX_ - m, focusMarkY_ + m - t, 2 * m, t});
      fillRect(renderer_, y, {focusMarkX_ - m, focusMarkY_ - m, t, 2 * m});
      fillRect(renderer_, y, {focusMarkX_ + m - t, focusMarkY_ - m, t, 2 * m});
    }
    if (faceShown()) drawFace(pic);
    else faceWasShown_ = false;
    drawSplashArt(pic);
    drawHelpers(pic);
    if (editing_) return;   // editing: the picture alone
    if (compact_) {   // the compact face: what is on air and what GO takes, nothing else
      const float rowY = pic.y + pic.h + 1.2f * u;
      auto row = [&](float y, const char* label, int index, const std::string& none) {
        text_.draw(pixelSmall_, label, kDark, {lcd.x + u, y, 11 * u, 4.2f * u});
        const std::string name = index >= 0 && index < static_cast<int>(cues_.size())
                                   ? std::to_string(index + 1) + " " + cues_[static_cast<std::size_t>(index)].name
                                   : none;
        text_.drawName(mono_, name, kDeep, {lcd.x + 12 * u, y, lcd.w - 13 * u, 4.2f * u});
      };
      row(rowY, "ON", active_, deckboy::core::i18n::translate("Nothing on air"));
      row(rowY + 4.6f * u, "NEXT", selected_ != active_ ? selected_ : -1, std::string());   // none: nothing after it
      return;
    }
    // the name and the time on one line, the scrub bar (portrait), the buttons
    float y = pic.y + pic.h + 1.2f * u;
    const Cue* onAir = active_ >= 0 ? &cues_[static_cast<std::size_t>(active_)] : nullptr;
    const double pos = onAir ? engine_->position() : 0.0;
    std::string clockText = onAir ? timedStillClock(*onAir, "  -") : "";
    if (onAir && cueHasTimeline(*onAir)) {
      clockText = timecode(std::max(0.0, pos - cueIn(*onAir)), onAir->fps) + "  -" +
                  timecode(std::max(0.0, cueOut(*onAir) - pos), onAir->fps);
    }
    int cw = 0, ch = 0;
    if (mono_ && !clockText.empty()) deckboy::render::shaping::textSize(mono_, clockText.c_str(), 0, &cw, &ch);
    if (landscape_ && !columnTransport_) {
      // on its side and narrow: the transport as a row under the picture (the
      // name and time are in the title, the scrub stays upright's)
      scrub_ = {};
      const bool pausedNow = onAir && engine_->state() == TransportState::Paused;
      const bool trim = onAir && cueHasTimeline(*onAir);
      const float gap = 0.8f * u, rowX = lcd.x + u, rowW = lcd.w - 2 * u;
      const float small = (rowW - 4 * gap) * 0.17f, wide = rowW - 4 * gap - 4 * small;
      float bx = rowX;
      button({bx, y, small, 5 * u}, "-10", [this] { skipBy(-10); }, trim); bx += small + gap;
      button({bx, y, wide, 5 * u}, pausedNow ? "PLAY" : "PAUSE", [this, pausedNow] { pausedNow ? engine_->play() : engine_->pause(); }, onAir != nullptr); bx += wide + gap;
      button({bx, y, small, 5 * u}, "+10", [this] { skipBy(10); }, trim); bx += small + gap;
      button({bx, y, small, 5 * u}, "IN", [this] { setInOut(true); }, trim); bx += small + gap;
      button({bx, y, small, 5 * u}, "OUT", [this] { setInOut(false); }, trim);
      return;
    }
    if (landscape_) {
      // the transport as a column beside the picture (name and time are in the title)
      scrub_ = {};
      const bool pausedNow = onAir && engine_->state() == TransportState::Paused;
      const bool trim = onAir && cueHasTimeline(*onAir);
      const float colX = pic.x + pic.w + u, colW = lcd.x + lcd.w - u - colX;
      const float gapY = 0.8f * u, bh = (pic.h - 4 * gapY) / 5;
      float by = pic.y;
      button({colX, by, colW, bh}, pausedNow ? "PLAY" : "PAUSE", [this, pausedNow] { pausedNow ? engine_->play() : engine_->pause(); }, onAir != nullptr); by += bh + gapY;
      button({colX, by, colW, bh}, "-10", [this] { skipBy(-10); }, trim); by += bh + gapY;
      button({colX, by, colW, bh}, "+10", [this] { skipBy(10); }, trim); by += bh + gapY;
      button({colX, by, colW, bh}, "IN", [this] { setInOut(true); }, trim); by += bh + gapY;
      button({colX, by, colW, bh}, "OUT", [this] { setInOut(false); }, trim);
      return;
    }
    const float textW = lcd.w;
    const float textY = y;
    text_.drawName(mono_, onAir ? onAir->name : deckboy::core::i18n::translate("Nothing on air"), kDeep, {lcd.x + u, textY, textW - 3 * u - static_cast<float>(cw), 4 * u});
    if (!clockText.empty()) {
      text_.draw(mono_, clockText, kDeep, {lcd.x + textW - u - static_cast<float>(cw), textY, static_cast<float>(cw) + 1, 4 * u});
    }
    y += 4.5f * u;
    {
      scrub_ = {lcd.x + u, y, lcd.w - 2 * u, 3.4f * u};
      fillRect(r, kMid, {scrub_.x, scrub_.y + 1.2f * u, scrub_.w, 1.0f * u});
      if (onAir && cueHasTimeline(*onAir)) {
        const double len = onAir->duration;
        auto xAt = [&](double t) { return scrub_.x + scrub_.w * static_cast<float>(std::clamp(t / len, 0.0, 1.0)); };
        const float xi = xAt(cueIn(*onAir)), xo = xAt(cueOut(*onAir)), xp = xAt(pos);
        fillRect(r, kDeep, {xi, scrub_.y + 1.2f * u, std::max(0.0f, xp - xi), 1.0f * u});
        fillRect(r, kInOut, {xi - 0.3f * u, scrub_.y, 0.6f * u, scrub_.h});
        fillRect(r, kInOut, {xo - 0.3f * u, scrub_.y, 0.6f * u, scrub_.h});
        fillRect(r, kDeep, {xp - 0.4f * u, scrub_.y - 0.3f * u, 0.8f * u, scrub_.h + 0.6f * u});
      }
      y += 4 * u;
    }
    const bool paused = onAir && engine_->state() == TransportState::Paused;
    const bool canTrim = onAir && cueHasTimeline(*onAir);
    const float gap = 0.8f * u;
    const float rowX = lcd.x + u;
    const float rowW = lcd.w - 2 * u;
    const float small = (rowW - 4 * gap) * 0.17f;
    const float wide = (rowW - 4 * gap - 4 * small);
    float bx = rowX;
    button({bx, y, small, 5 * u}, "-10", [this] { skipBy(-10); }, canTrim); bx += small + gap;
    button({bx, y, wide, 5 * u}, paused ? "PLAY" : "PAUSE", [this, paused] { paused ? engine_->play() : engine_->pause(); }, onAir != nullptr); bx += wide + gap;
    button({bx, y, small, 5 * u}, "+10", [this] { skipBy(10); }, canTrim); bx += small + gap;
    button({bx, y, small, 5 * u}, "IN", [this] { setInOut(true); }, canTrim); bx += small + gap;
    button({bx, y, small, 5 * u}, "OUT", [this] { setInOut(false); }, canTrim);
  }

  // The program alone, filling the screen: picture-in-picture, or full screen
  // on the phone (turned on its side, so a 16:9 picture fills a portrait phone).
  // The program picture into `fitted` (turned 90 degrees clockwise about its
  // centre when `turn`). With no TV or projector connected the phone's own
  // screen IS the output, so the MAP corner pin shows here too -- on the
  // picture window and in full screen -- not only on a connected screen.
  // With a screen connected the pin is drawn there and the phone shows
  // the flat picture, as the desk's program monitor does.
  void drawProgramIn(const SDL_FRect& fitted, bool turn = false) {
    if (!warpOn() || !outputLabel_.empty() || !mapConvex()) {   // folded: the flat picture
      if (turn) SDL_RenderTextureRotated(renderer_, areaPicture(), nullptr, &fitted, 90.0, nullptr, SDL_FLIP_NONE);
      else SDL_RenderTexture(renderer_, areaPicture(), nullptr, &fitted);
      return;
    }
    auto q = pinnedCorners(fitted, fitted.w / static_cast<float>(std::max(1, programW_)));
    SDL_FRect box = fitted;
    if (turn) {
      const float cx = fitted.x + fitted.w / 2, cy = fitted.y + fitted.h / 2;
      for (SDL_FPoint& p : q) p = SDL_FPoint {cx - (p.y - cy), cy + (p.x - cx)};
      box = {cx - fitted.h / 2, cy - fitted.w / 2, fitted.h, fitted.w};
    }
    // never outside its own picture, whatever the corners say
    SDL_Rect had {};
    const bool clipped = SDL_RenderClipEnabled(renderer_);
    if (clipped) SDL_GetRenderClipRect(renderer_, &had);
    SDL_Rect clip {static_cast<int>(box.x), static_cast<int>(box.y), static_cast<int>(box.w), static_cast<int>(box.h)};
    SDL_Rect inPage {};
    if (clipped && SDL_GetRectIntersection(&clip, &had, &inPage)) clip = inPage;   // a scrolled MENU page's room
    else if (clipped) clip = {0, 0, 0, 0};
    SDL_SetRenderClipRect(renderer_, &clip);
    if (mapConvex()) drawPinned(areaPicture(), q);
    SDL_SetRenderClipRect(renderer_, clipped ? &had : nullptr);
  }

  void drawProgramAlone(bool turned) {
    SDL_Renderer* r = renderer_;
    int w = 0, h = 0;
    SDL_GetRenderOutputSize(r, &w, &h);
    const float W = static_cast<float>(w), H = static_cast<float>(h);
    fillRect(r, kBlack, {0, 0, W, H});
    if (!programTex_ || outputDark()) {   // a backup that has not taken over shows nothing
      if (turned) drawGhost(W, H, turned && H > W);
      return;
    }
    const bool turn = turned && H > W;
    if (turn) {
      // Rotated 90 degrees: the picture's width runs down the phone. Fitted
      // in the turned box (H x W), then rotated about its centre.
      const SDL_FRect turnedBox {(W - H) / 2, (H - W) / 2, H, W};
      const SDL_FRect dst = fitProgram(turnedBox);
      drawProgramIn(dst, true);
    } else {
      drawProgramIn(fitProgram({0, 0, W, H}));
    }
    if (turned) drawGhost(W, H, turn);
  }

  // ── Ghost controls over the full-screen picture ──
  //
  // A tap in full screen shows translucent, softly lit controls floating over
  // the picture: the cue and its time, a hairline scrub, BACK, -10, PLAY /
  // PAUSE, +10, a big GO, the left pill's action, and EXIT (the only way out).
  // They fade after 3.5 s untouched. They are drawn into a layer the right way
  // up for the picture and turned with it, so they read correctly whichever
  // way the phone is held; a tap is turned back the same way to find them.

  SDL_FPoint ghostPoint(float x, float y) const {
    if (!ghostTurned_) return {x, y};
    // the layer is turned 90 degrees clockwise about the screen's centre
    const float dx = y - pxH_ / 2, dy = pxW_ / 2 - x;
    return {ghostW_ / 2 + dx, ghostH_ / 2 + dy};
  }

  void ghostTap(float x, float y) {
    const Uint64 now = SDL_GetTicks();
    if (now >= ghostUntil_) {   // hidden: the first tap only shows them
      ghostUntil_ = now + 3500;
      buzz("tap");
      return;
    }
    const SDL_FPoint p = ghostPoint(x, y);
    const float reach = 48.0f * std::max(1.0f, SDL_GetWindowDisplayScale(window_));
    std::size_t best = ghostHits_.size();
    float bestD = 1e9f;
    for (std::size_t k = 0; k < ghostHits_.size(); ++k) {
      const SDL_FRect& b = ghostHits_[k].rect;
      const float gw = std::max(0.0f, (reach - b.w) / 2), gh = std::max(0.0f, (reach - b.h) / 2);
      if (!inside({b.x - gw, b.y - gh, b.w + 2 * gw, b.h + 2 * gh}, p.x, p.y)) continue;
      const float ddx = std::max({b.x - p.x, 0.0f, p.x - (b.x + b.w)});
      const float ddy = std::max({b.y - p.y, 0.0f, p.y - (b.y + b.h)});
      if (ddx * ddx + ddy * ddy < bestD) { bestD = ddx * ddx + ddy * ddy; best = k; }
    }
    if (best < ghostHits_.size()) {
      auto fn = ghostHits_[best].fn;
      ghostPressed_ = static_cast<int>(best);
      ghostPressedAt_ = now;
      ghostUntil_ = now + 3500;
      fn();
    } else {
      ghostUntil_ = 0;   // a tap on the picture itself hides them again
    }
  }

  // The ghost's outline: rounded top corners, straight sides, and a hem of
  // scallops that ripple with `wave`. `grow` widens it all round (the halo).
  std::vector<SDL_FPoint> ghostOutline(const SDL_FRect& b0, float u, float wave, float grow) const {
    const SDL_FRect b {b0.x - grow, b0.y - grow, b0.w + 2 * grow, b0.h + 2 * grow};
    const float pi = 3.14159265f;
    const float rad = std::min(b.w / 2, b.h * 0.55f);
    std::vector<SDL_FPoint> pts;
    for (int i = 0; i <= 16; ++i) {   // top left corner, then top right
      const float a = pi + (pi / 2) * static_cast<float>(i) / 16;
      pts.push_back({b.x + rad + rad * std::cos(a), b.y + rad + rad * std::sin(a)});
    }
    for (int i = 0; i <= 16; ++i) {
      const float a = 1.5f * pi + (pi / 2) * static_cast<float>(i) / 16;
      pts.push_back({b.x + b.w - rad + rad * std::cos(a), b.y + rad + rad * std::sin(a)});
    }
    const int scallops = std::max(2, static_cast<int>(std::lround(b.w / (7 * u))));
    const float amp = std::min(1.9f * u, b.h * 0.2f);
    const int steps = scallops * 20;
    for (int k = 0; k <= steps; ++k) {   // the hem, right to left
      const float f = static_cast<float>(k) / static_cast<float>(steps);
      const float y = b.y + b.h - amp * (0.5f + 0.5f * std::cos(2 * pi * f * static_cast<float>(scallops) + wave));
      pts.push_back({b.x + b.w - b.w * f, y});
    }
    // Liquid: the body sways like jelly, still at the crown and most at the
    // hem, with the sway rolling down it.
    const float sway = std::min(1.1f * u, b.w * 0.08f);
    for (SDL_FPoint& q : pts) {
      const float down = std::clamp((q.y - b.y) / std::max(1.0f, b.h), 0.0f, 1.0f);
      q.x += sway * down * down * std::sin(wave * 0.7f - down * 2.4f);
    }
    return pts;
  }

  void ghostBlob(const SDL_FRect& b, float u, float wave, float grow, Ink ink, float alpha, float centreAlpha = -1) {
    const std::vector<SDL_FPoint> pts = ghostOutline(b, u, wave, grow);
    const SDL_FColor c {ink.r / 255.0f, ink.g / 255.0f, ink.b / 255.0f, alpha};
    const SDL_FColor mid {c.r, c.g, c.b, centreAlpha < 0 ? alpha : centreAlpha};
    std::vector<SDL_Vertex> v;
    v.reserve(pts.size() * 3);
    const SDL_FPoint centre {b.x + b.w / 2, b.y + b.h * 0.5f};
    for (std::size_t i = 0; i < pts.size(); ++i) {
      const SDL_FPoint& p0 = pts[i];
      const SDL_FPoint& p1 = pts[(i + 1) % pts.size()];
      v.push_back({centre, mid, {0, 0}});
      v.push_back({p0, c, {0, 0}});
      v.push_back({p1, c, {0, 0}});
    }
    SDL_RenderGeometry(renderer_, nullptr, v.data(), static_cast<int>(v.size()), nullptr, 0);
  }

  // Gloss: a bright crescent across the crown, inside the edge, fading out
  // at both ends, as light catches the top of a drop.
  void ghostGloss(const SDL_FRect& b, float u) {
    const float pi = 3.14159265f;
    const float rad = std::min(b.w / 2, b.h * 0.55f);
    const float inset = 0.9f * u;
    const float cx = b.x + b.w / 2, cy = b.y + rad;
    const float rx = b.w / 2 - inset, ry = rad - inset;
    std::vector<SDL_Vertex> v;
    const int n = 24;
    for (int i = 0; i < n; ++i) {
      const float f0 = static_cast<float>(i) / n, f1 = static_cast<float>(i + 1) / n;
      const float a0 = pi * (1.12f + 0.42f * f0), a1 = pi * (1.12f + 0.42f * f1);   // the upper left of the crown
      const float w0 = std::sin(pi * f0) * 0.75f * u, w1 = std::sin(pi * f1) * 0.75f * u;
      const SDL_FColor c0 {1, 1, 1, 0.8f * std::sin(pi * f0)}, c1 {1, 1, 1, 0.8f * std::sin(pi * f1)};
      const SDL_FPoint o0 {cx + rx * std::cos(a0), cy + ry * std::sin(a0)}, o1 {cx + rx * std::cos(a1), cy + ry * std::sin(a1)};
      const SDL_FPoint i0 {cx + (rx - w0) * std::cos(a0), cy + (ry - w0) * std::sin(a0)}, i1 {cx + (rx - w1) * std::cos(a1), cy + (ry - w1) * std::sin(a1)};
      for (const auto& [q, c] : {std::pair{o0, c0}, std::pair{i0, c0}, std::pair{o1, c1}, std::pair{i0, c0}, std::pair{i1, c1}, std::pair{o1, c1}})
        v.push_back({q, c, {0, 0}});
    }
    SDL_RenderGeometry(renderer_, nullptr, v.data(), static_cast<int>(v.size()), nullptr, 0);
  }

  // Melting: from each tip of the hem a drip grows, swells, and lets go as a
  // drop that falls and fades, each on its own clock (like the Melt effect).
  void ghostDrips(const SDL_FRect& b, float u, float wave, double t, float phase, float alpha) {
    const std::vector<SDL_FPoint> pts = ghostOutline(b, u, wave, 0);
    const SDL_FColor c {1, 1, 1, alpha};
    std::vector<SDL_Vertex> v;
    auto oval = [&](SDL_FPoint o, float rx, float ry, float a) {
      const SDL_FColor cc {1, 1, 1, a};
      for (int i = 0; i < 14; ++i) {
        const float a0 = 6.2831853f * static_cast<float>(i) / 14, a1 = 6.2831853f * static_cast<float>(i + 1) / 14;
        v.push_back({o, cc, {0, 0}});
        v.push_back({{o.x + rx * std::cos(a0), o.y + ry * std::sin(a0)}, cc, {0, 0}});
        v.push_back({{o.x + rx * std::cos(a1), o.y + ry * std::sin(a1)}, cc, {0, 0}});
      }
    };
    int tip = 0;
    for (std::size_t i = 34; i + 1 < pts.size(); ++i) {   // the hem starts after the two crown corners (17 + 17 points)
      if (!(pts[i].y >= pts[i - 1].y && pts[i].y > pts[i + 1].y)) continue;
      const float own = phase + static_cast<float>(tip) * 1.37f;
      const double cyc = t * (0.16 + 0.05 * std::sin(own)) + own * 0.159;
      const float f = static_cast<float>(cyc - std::floor(cyc));
      const SDL_FPoint o = pts[i];
      const float maxL = 2.4f * u;
      float len, bulb;
      if (f < 0.75f) {   // growing
        const float g = f / 0.75f;
        len = maxL * g * g;
        bulb = (0.25f + 0.3f * g) * u;
      } else {           // let go: the stem draws back up, the drop falls
        const float g = (f - 0.75f) / 0.25f;
        len = maxL * (1 - g) * 0.6f;
        bulb = 0.3f * u * (1 - g);
        const float fall = maxL + g * g * 9 * u;
        oval({o.x, o.y + fall}, 0.42f * u, 0.55f * u, alpha * (1 - g));
      }
      // the stem: a narrow ribbon, wide at the hem, thin at the bulb
      const float w0 = 0.55f * u, w1 = 0.2f * u;
      const SDL_FPoint a {o.x - w0, o.y - 0.3f * u}, bb {o.x + w0, o.y - 0.3f * u}, cc {o.x - w1, o.y + len}, d {o.x + w1, o.y + len};
      for (const SDL_FPoint& q : {a, bb, cc, bb, d, cc}) v.push_back({q, c, {0, 0}});
      if (bulb > 0.05f * u) oval({o.x, o.y + len}, bulb, bulb * 1.2f, alpha);
      ++tip;
    }
    if (!v.empty()) SDL_RenderGeometry(renderer_, nullptr, v.data(), static_cast<int>(v.size()), nullptr, 0);
  }

  // The bright edge: the outline as a ribbon a third of a unit wide.
  void ghostRim(const SDL_FRect& b, float u, float wave, float alpha) {
    const std::vector<SDL_FPoint> pts = ghostOutline(b, u, wave, 0);
    const SDL_FColor c {1, 1, 1, alpha};
    const float t = 0.32f * u;
    std::vector<SDL_Vertex> v;
    for (std::size_t i = 0; i < pts.size(); ++i) {
      const SDL_FPoint p0 = pts[i], p1 = pts[(i + 1) % pts.size()];
      const float dx = p1.x - p0.x, dy = p1.y - p0.y;
      const float len = std::max(0.001f, std::sqrt(dx * dx + dy * dy));
      const float nx = -dy / len * t / 2, ny = dx / len * t / 2;
      const SDL_FPoint a {p0.x + nx, p0.y + ny}, bb {p0.x - nx, p0.y - ny}, cc {p1.x + nx, p1.y + ny}, d {p1.x - nx, p1.y - ny};
      for (const SDL_FPoint& q : {a, bb, cc, bb, d, cc}) v.push_back({q, c, {0, 0}});
    }
    SDL_RenderGeometry(renderer_, nullptr, v.data(), static_cast<int>(v.size()), nullptr, 0);
  }

  void ghostOval(SDL_FPoint centre, float rx, float ry, Ink ink, float alpha) {
    const SDL_FColor c {ink.r / 255.0f, ink.g / 255.0f, ink.b / 255.0f, alpha};
    std::vector<SDL_Vertex> v;
    const int n = 20;
    for (int i = 0; i < n; ++i) {
      const float a0 = 6.2831853f * static_cast<float>(i) / n, a1 = 6.2831853f * static_cast<float>(i + 1) / n;
      v.push_back({centre, c, {0, 0}});
      v.push_back({{centre.x + rx * std::cos(a0), centre.y + ry * std::sin(a0)}, c, {0, 0}});
      v.push_back({{centre.x + rx * std::cos(a1), centre.y + ry * std::sin(a1)}, c, {0, 0}});
    }
    SDL_RenderGeometry(renderer_, nullptr, v.data(), static_cast<int>(v.size()), nullptr, 0);
  }

  void drawGhost(float W, float H, bool turn) {
    const Uint64 now = SDL_GetTicks();
    ghostHits_.clear();
    if (now >= ghostUntil_) { ghostWasShown_ = false; return; }
    SDL_Renderer* r = renderer_;
    ghostTurned_ = turn;
    ghostW_ = turn ? H : W;
    ghostH_ = turn ? W : H;
    const int tw = static_cast<int>(ghostW_), th = static_cast<int>(ghostH_);
    if (!ghostTex_ || ghostTexW_ != tw || ghostTexH_ != th) {
      if (ghostTex_) SDL_DestroyTexture(ghostTex_);
      ghostTex_ = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, tw, th);
      ghostTexW_ = tw;
      ghostTexH_ = th;
      if (!ghostTex_) return;
    }
    SDL_Texture* previous = SDL_GetRenderTarget(r);
    SDL_SetRenderTarget(r, ghostTex_);
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(r, 0, 0, 0, 0);
    SDL_RenderClear(r);
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    const float u = std::min(ghostW_, ghostH_) / 72.0f;   // the short side is 72 units, as everywhere
    const Ink white {255, 255, 255};
    const double secs = static_cast<double>(now) / 1000.0;
    if (!ghostWasShown_) ghostShownAt_ = now;   // just appeared: they rise into place
    ghostWasShown_ = true;
    const float rise = std::clamp(static_cast<float>(now - ghostShownAt_) / 450.0f, 0.0f, 1.0f);
    // A little ghost: round on top, a hem that ripples like something liquid,
    // and see-through, with a glowing rim, a glassy shine and dot eyes. Each
    // one bobs at its own pace and squishes like jelly when pressed. Labels
    // carry a soft shadow so they read over a bright picture.
    auto ghost = [&](const SDL_FRect& hit, const std::string& label, std::function<void()> fn, bool lit = false, bool big = false) {
      const std::size_t k = ghostHits_.size();
      // Each ghost keeps its own time: its own speed (golden-ratio spread, so
      // no two match) and its own start, and a bob of two slow waves, so they
      // never fall into step with each other.
      const float kf = static_cast<float>(k);
      const float speed = 0.7f + 0.6f * (kf * 0.618034f - std::floor(kf * 0.618034f));
      const float phase = kf * 2.39996f;
      const double t = secs * speed;
      SDL_FRect b = hit;
      b.y += static_cast<float>(std::sin(t * 0.9 + phase) * 0.65 + std::sin(t * 0.37 + phase * 1.9) * 0.35) * 1.0f * u +
             (1.0f - rise) * 4 * u;
      b.x += static_cast<float>(std::sin(t * 0.43 + phase * 0.7)) * 0.35f * u;
      if (static_cast<int>(k) == ghostPressed_ && now - ghostPressedAt_ < 520) {
        const float q = std::sin(3.14159f * static_cast<float>(now - ghostPressedAt_) / 520.0f);
        const float sx = 1 + 0.12f * q, sy = 1 - 0.14f * q;
        b = {b.x + b.w * (1 - sx) / 2, b.y + b.h * (1 - sy), b.w * sx, b.h * sy};
      }
      ghostBlob(b, u, static_cast<float>(t * 1.3) + phase, 0.9f * u, white, 0.07f);   // halo
      ghostDrips(b, u, static_cast<float>(t * 1.3) + phase, t, phase, lit ? 0.38f : 0.26f);
      ghostBlob(b, u, static_cast<float>(t * 1.3) + phase, 0.0f, white, lit ? 0.42f : 0.28f, lit ? 0.2f : 0.07f);   // body: clear middle, dense edge
      ghostRim(b, u, static_cast<float>(t * 1.3) + phase, 0.6f);
      ghostGloss(b, u);
      ghostOval({b.x + b.w * 0.74f, b.y + std::min(b.h * 0.22f, 2.4f * u)}, 0.45f * u, 0.45f * u, white, 0.85f);   // sparkle
      const float eyeY = b.y + b.h * (big ? 0.34f : 0.26f);
      const float eyeR = big ? 1.1f * u : 0.45f * u;
      if (b.h >= 8 * u) {
        const Ink ink {40, 30, 70};
        ghostOval({b.x + b.w * 0.5f - (big ? 3.2f : 1.6f) * u, eyeY}, eyeR * 0.8f, eyeR, ink, 0.85f);
        ghostOval({b.x + b.w * 0.5f + (big ? 3.2f : 1.6f) * u, eyeY}, eyeR * 0.8f, eyeR, ink, 0.85f);
        if (big) {   // blush
          ghostOval({b.x + b.w * 0.5f - 5.2f * u, eyeY + 1.6f * u}, 1.3f * u, 0.6f * u, Ink {255, 140, 180}, 0.55f);
          ghostOval({b.x + b.w * 0.5f + 5.2f * u, eyeY + 1.6f * u}, 1.3f * u, 0.6f * u, Ink {255, 140, 180}, 0.55f);
        }
      }
      const SDL_FRect words {b.x, b.h >= 8 * u ? b.y + b.h * (big ? 0.42f : 0.3f) : b.y, b.w, b.h >= 8 * u ? b.h * (big ? 0.45f : 0.62f) : b.h};
      text_.draw(big ? pixel_ : pixelSmall_, label, Ink {30, 20, 60}, {words.x + 0.2f * u, words.y + 0.2f * u, words.w, words.h}, true);
      text_.draw(big ? pixel_ : pixelSmall_, label, white, words, true);
      ghostHits_.push_back({hit, std::move(fn)});
    };
    // the cue and its time, top left; EXIT top right
    const Cue* onAir = active_ >= 0 ? &cues_[static_cast<std::size_t>(active_)] : nullptr;
    const double pos = onAir ? engine_->position() : 0.0;
    std::string title = onAir ? onAir->name : deckboy::core::i18n::translate("Nothing on air");
    if (onAir && cueHasTimeline(*onAir)) {
      title += "   " + timecode(std::max(0.0, pos - cueIn(*onAir)), onAir->fps) + "  -" +
               timecode(std::max(0.0, cueOut(*onAir) - pos), onAir->fps);
    }
    ghostBlob({3 * u, 3 * u, ghostW_ * 0.6f, 6 * u}, u, static_cast<float>(secs * 2.0), 0.0f, white, 0.12f);
    text_.drawName(mono_, title, Ink {30, 20, 60}, {5.2f * u, 3.2f * u, ghostW_ * 0.6f - 4 * u, 6 * u});
    text_.drawName(mono_, title, white, {5 * u, 3 * u, ghostW_ * 0.6f - 4 * u, 6 * u});
    ghost({ghostW_ - 22 * u, 3 * u, 19 * u, 7 * u}, "EXIT", [this] { phoneFull_ = false; ghostUntil_ = 0; });
    // the transport along the bottom, GO the biggest and furthest right
    const float by = ghostH_ - 16 * u;
    const float bh = 11 * u;
    float bx = 4 * u;
    ghost({bx, by + 1 * u, 18 * u, bh - 2 * u}, pillName(pill_), [this] { doPill(); }, pillLit());
    bx += 22 * u;
    // Gaps wide enough for each ghost's halo, sway and squish: they move on
    // their own clocks and must never touch.
    const float gap = 3.5f * u;
    const float midW = ghostW_ - bx - 32 * u;
    const float k = (midW - 3 * gap) / 5.0f;
    const bool paused = onAir && engine_->state() == TransportState::Paused;
    ghost({bx, by + 1 * u, k * 1.2f, bh - 2 * u}, "BACK", [this] { back(); buzz("back"); });
    bx += k * 1.2f + gap;
    ghost({bx, by + 1 * u, k, bh - 2 * u}, "-10", [this] { skipBy(-10); });
    bx += k + gap;
    ghost({bx, by + 1 * u, k * 1.6f, bh - 2 * u}, paused ? "PLAY" : "PAUSE",
          [this, paused] { if (active_ >= 0) { paused ? engine_->play() : engine_->pause(); } });
    bx += k * 1.6f + gap;
    ghost({bx, by + 1 * u, k, bh - 2 * u}, "+10", [this] { skipBy(10); });
    ghost({ghostW_ - 26 * u, by - 6 * u, 22 * u, 17 * u}, "GO", [this] { go(); buzz("go"); }, false, true);
    // the hairline scrub above it all
    if (onAir && cueHasTimeline(*onAir) && onAir->duration > 0) {
      const SDL_FRect line {4 * u, by - 4 * u, ghostW_ - 34 * u, 0.5f * u};
      fillRoundAlpha(r, white, 0.35f, line, 0);
      const float f = static_cast<float>(std::clamp(pos / onAir->duration, 0.0, 1.0));
      fillRoundAlpha(r, white, 0.9f, {line.x, line.y - 0.25f * u, line.w * f, u}, 0);
    }
    SDL_SetRenderTarget(r, previous);
    // fade in the last half second
    const float left = static_cast<float>(ghostUntil_ - now);
    const float alpha = std::clamp(left / 500.0f, 0.0f, 1.0f);
    SDL_SetTextureBlendMode(ghostTex_, SDL_BLENDMODE_BLEND_PREMULTIPLIED);
    SDL_SetTextureColorModFloat(ghostTex_, alpha, alpha, alpha);   // premultiplied: fade the colour with the alpha
    SDL_SetTextureAlphaModFloat(ghostTex_, alpha);
    if (turn) {
      const SDL_FRect box {(W - H) / 2, (H - W) / 2, H, W};
      SDL_RenderTextureRotated(r, ghostTex_, nullptr, &box, 90.0, nullptr, SDL_FLIP_NONE);
    } else {
      SDL_RenderTexture(r, ghostTex_, static_cast<const SDL_FRect*>(nullptr), static_cast<const SDL_FRect*>(nullptr));
    }
  }

  // DECKBOY_POCKET_PERF=1: frames per second and where the time goes
  // (engine update + pattern rebuild, program draw, output, phone UI), every
  // two seconds in the log. How the 87 ms -O0 frame was found (11-19).
  void traceFrame(Uint64 t0, Uint64 t1, Uint64 t2, Uint64 t3, Uint64 t4) {
    {   // always: each stage's time, smoothed, for STATUS stages=
      const double f = 1000.0 / static_cast<double>(SDL_GetPerformanceFrequency());
      const double now[4] = {(t1 - t0) * f, (t2 - t1) * f, (t3 - t2) * f, (t4 - t3) * f};
      for (int k = 0; k < 4; ++k) stageMs_[k] = stageMs_[k] * 0.97 + now[k] * 0.03;
    }
    const char* trace = SDL_getenv("DECKBOY_POCKET_PERF");
    if (!trace || trace[0] != '1') return;
    const double f = 1000.0 / static_cast<double>(SDL_GetPerformanceFrequency());
    perf_[0] += (t1 - t0) * f;
    perf_[1] += (t2 - t1) * f;
    perf_[2] += (t3 - t2) * f;
    perf_[3] += (t4 - t3) * f;
    ++perfFrames_;
    const Uint64 now = SDL_GetTicks();
    if (perfSince_ == 0) perfSince_ = now;
    if (now - perfSince_ >= 2000) {
      const double n = static_cast<double>(perfFrames_);
      SDL_Log("pocketperf fps=%.1f update=%.1f program=%.1f output=%.1f ui+present=%.1f ms", n * 1000.0 / static_cast<double>(now - perfSince_),
              perf_[0] / n, perf_[1] / n, perf_[2] / n, perf_[3] / n);
      perf_[0] = perf_[1] = perf_[2] = perf_[3] = 0;
      perfFrames_ = 0;
      perfSince_ = now;
    }
  }
  double perf_[4] {};
  int perfFrames_ = 0;
  Uint64 perfSince_ = 0;

  void takePipActions() {
#if defined(SDL_PLATFORM_ANDROID)
    std::vector<int> actions;
    {
      std::lock_guard<std::mutex> hold(gPipLock);
      actions.swap(gPipActions);
    }
    for (int a : actions) {
      if (a == 1) go();
      else if (a == 2) back();
      else if (a == 3) black_ = !black_;
      else if (a == 4 && active_ >= 0) {
        engine_->state() == TransportState::Paused ? engine_->play() : engine_->pause();
      }
    }
#endif
  }

  // "Show running": tell Android (PocketActivity.setShowRunning) whenever the
  // live cue changes, so its foreground service keeps the show playing
  // behind other apps. Only on a change: the Java side posts to its thread.
  void updateShowRunning() {
#if defined(SDL_PLATFORM_ANDROID)
    // The show runs (and the phone stays awake) while a cue is live, while it
    // is held in BLACK, and while Pocket follows a desk: a long show parked in
    // black between segments must not be frozen to save battery.
    std::string title;
    if (active_ >= 0) title = cues_[static_cast<std::size_t>(active_)].name + (black_ ? " (in black)" : " live");
    else if (follow_ != Follow::Off) title = "Following " + followHost_;
    if (title == showRunningTitle_) return;
    showRunningTitle_ = title;
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    if (!env) return;
    jclass cls = env->FindClass("io/github/utopian_academy/deckboy/pocket/PocketActivity");
    if (!cls) { env->ExceptionClear(); return; }
    jmethodID m = env->GetStaticMethodID(cls, "setShowRunning", "(Ljava/lang/String;)V");
    if (m) {
      jstring t = env->NewStringUTF(title.c_str());
      env->CallStaticVoidMethod(cls, m, t);
      env->DeleteLocalRef(t);
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(cls);
#endif
  }

  // Battery and heat, every five seconds: what can end a show on a phone.
  void pollHealth() {
#if defined(SDL_PLATFORM_ANDROID)
    const Uint64 now = SDL_GetTicks();
    if (now < nextHealth_) return;
    nextHealth_ = now + 5000;
    const int b = bridgeInt("battery");
    charging_ = b >= 1000;
    battery_ = b >= 1000 ? b - 1000 : b;
    thermal_ = bridgeInt("thermal");
    powerSave_ = bridgeInt("powerSave") == 1;
#endif
  }

  // The header's right side: heat first (it is what slows a show down), then battery.
  std::string healthLabel() const {
    std::string s;
    if (thermal_ >= 3) s = "TOO HOT  ";
    else if (thermal_ == 2) s = "WARM  ";
    if (powerSave_) s += "SAVER  ";   // Battery Saver slows the phone: worth knowing before a show
    if (battery_ >= 0) s += std::to_string(battery_) + (charging_ ? "% +" : "%");
    return s;
  }

  // -- MENU --
  void drawMenu() {
    SDL_Renderer* r = renderer_;
    const float u = unit_;
    const float x = sheetRect_.x, w = sheetRect_.w;
    float y = sheetRect_.y;
    const SDL_FRect panel = sheetRect_;
    fillRound(r, kBezel, panel, 3 * u);
    const SDL_FRect lcd {x + 2.5f * u, y + 2.5f * u, w - 5 * u, panel.h - 5 * u};
    fillRect(r, kLight, lcd);
    const float lx = lcd.x + u, lw = lcd.w - 2 * u;
    y = lcd.y + u;
    if (calcOpen_) {   // the calculator takes the whole panel while it is open
      drawCalc(lcd);
      return;
    }
    if (menuTab_ < 0) {   // the six tiles
      drawTiles(lcd);
      return;
    }
    {
      // a page: its name at the top, back to the tiles and CLOSE along the bottom (thumb reach)
      static const char* kNames[13] = {"SOURCES", "OUTPUT", "LIST", "SYNC", "PHONE", "SHOW", "ABOUT", "NEW CUES", "OPEN A SHOW", "MAP", "SONG", "AREA", "A/V SYNC"};
      text_.draw(pixel_, kNames[std::clamp(menuTab_, 0, 12)], kDark, {lx, y, lw, 5 * u});
      const float bh = 7 * u, by = lcd.y + lcd.h - bh - 0.5f * u;
      const float bw = (lw - u) / 2;
      const int up = menuTab_ == 6 ? 4 : (menuTab_ == 7 || menuTab_ == 8 || menuTab_ == 10) ? 5 : (menuTab_ == 9 || menuTab_ == 11 || menuTab_ == 12) ? 1 : -1;
      button({lx, by, bw, bh}, up == 4 ? "< PHONE" : up == 5 ? "< SHOW" : up == 1 ? "< OUTPUT" : "< MENU", [this, up] { menuTab_ = up; confirmOpen_.clear(); endHostEdit(); });
      button({lx + bw + u, by, bw, bh}, "CLOSE", [this] { menuOpen_ = false; endHostEdit(); });
      // THE PAGE between its title and that row, never over it. A page
      // taller than the room scrolls (a drag, or the wheel on a desktop), so
      // a short phone, a flip's cover or a sideways phone loses nothing.
      menuView_ = {lcd.x, y + 7 * u, lcd.w, by - 0.5f * u - (y + 7 * u)};
    }
    if (menuTab_ != menuScrollTab_) {   // a new page starts at its top
      menuScrollTab_ = menuTab_;
      menuScroll_ = 0;
    }
    y += 7 * u - menuScroll_;
    const float pageTop = y;
    const std::size_t pageHits = hits_.size();
    const SDL_Rect pageClip {static_cast<int>(std::floor(menuView_.x)), static_cast<int>(std::floor(menuView_.y)),
                             static_cast<int>(std::ceil(menuView_.w)), static_cast<int>(std::ceil(menuView_.h))};
    SDL_SetRenderClipRect(r, &pageClip);
    drawMenuPage(lx, lw, y);
    SDL_SetRenderClipRect(r, nullptr);
    // what the page took, for the scroll's limit; a button scrolled out of
    // the room answers only where it shows
    menuPageH_ = y - pageTop + u;
    menuScroll_ = std::clamp(menuScroll_, 0.0f, menuScrollMax());
    for (std::size_t k = hits_.size(); k-- > pageHits;) {
      SDL_FRect& b = hits_[k].rect;
      const float top = std::max(b.y, menuView_.y), bottom = std::min(b.y + b.h, menuView_.y + menuView_.h);
      if (bottom - top < 0.5f) hits_.erase(hits_.begin() + static_cast<std::ptrdiff_t>(k));
      else { b.y = top; b.h = bottom - top; }
    }
    if (menuScrollMax() > 0) {
      // a row cut by the edge is the page going on, not text cut off: the
      // screen fades into it, at whichever edge there is more past
      const int steps = 8;
      const float band = 3 * u;
      for (int k = 0; k < steps; ++k) {
        const float a = 0.9f * (1.0f - static_cast<float>(k) / steps), hk = band / steps;
        if (menuScroll_ < menuScrollMax() - 0.5f) {
          fillRoundAlpha(r, kLight, a, {menuView_.x, menuView_.y + menuView_.h - hk * (k + 1), menuView_.w, hk}, 0);
        }
        if (menuScroll_ > 0.5f) {
          fillRoundAlpha(r, kLight, a, {menuView_.x, menuView_.y + hk * k, menuView_.w, hk}, 0);
        }
      }
      // where you are on the page: a bar down the right edge
      const float track = menuView_.h - u, frac = menuView_.h / (menuView_.h + menuScrollMax());
      const float barH = std::max(4 * u, track * frac);
      const float barY = menuView_.y + 0.5f * u + (track - barH) * (menuScroll_ / menuScrollMax());
      fillRound(r, kDark, {lcd.x + lcd.w - 0.9f * u, barY, 0.6f * u, barH}, 0.3f * u);
    }
  }

  // How far the open page can scroll (0: it fits).
  float menuScrollMax() const { return std::max(0.0f, menuPageH_ - menuView_.h); }

  // The open MENU page's controls, from y down (drawMenu clips and scrolls it).
  void drawMenuPage(float lx, float lw, float& y) {
    SDL_Renderer* r = renderer_;
    const float u = unit_;

    auto heading = [&](const char* t) {
      text_.draw(pixelSmall_, t, kDark, {lx, y, lw, 3.5f * u});
      y += 4.2f * u;
    };
    auto item = [&](const std::string& label, std::function<void()> fn, bool on = false) {
      button({lx, y, lw, 5 * u}, label, std::move(fn), true, on);
      y += 6 * u;
    };

    if (menuTab_ == 0) {
    heading("ADD");
    item("CLIPS, PICTURES, SOUND, PDF", [this] { menuOpen_ = false; openPicker(); });
    {
      // Made by Deckboy: one button per generator, two to a row.
      // One PATTERN and one SYNTH (James 11-20): the type is the cue's own
      // setting (its SET page), not a button each. A secret, once found, also
      // gets a button of its own here -- the reward for finding it.
      static const std::pair<const char*, const char*> kMade[] = {{"smpte-bars", "PATTERN"}, {"swirl", "SYNTH"}, {"camera", "CAMERA"}};
      std::vector<std::pair<const char*, const char*>> made(std::begin(kMade), std::end(kMade));
      if (vatOpen_ && !vatLabel_.empty()) made.push_back({"vat", vatLabel_.c_str()});
      if (plinthOpen_ && !plinthLabel_.empty()) made.push_back({"plinth", plinthLabel_.c_str()});
      if (lavaFound_) made.push_back({"lava-lamp", "LAVA LAMP"});
      made.push_back({"magic-8-ball", "MAGIC 8 BALL"});
      made.push_back({"text", "TEXT"});
      const float bw = (lw - u) / 2;
      for (int i = 0; i < static_cast<int>(made.size()); ++i) {
        const char* type = made[static_cast<std::size_t>(i)].first;
        sourceButton({lx + static_cast<float>(i % 2) * (bw + u), y, bw, 4.5f * u}, type, made[static_cast<std::size_t>(i)].second,
                     [this, type] {
                       const std::string t = type;
                       if (t == "video-synth") addVideoSynth();
                       else if (t == "text") addTextCue();
                       else if (t == "camera") addCamera();
                       else addGenerator(type);
                     });
        if (i % 2 == 1) y += 5.5f * u;
      }
      y += made.size() % 2 == 1 ? 7 * u : 1.5f * u;
      if (SDL_GetTicks() < addedLineUntil_) {
        text_.draw(mono_, "Added: " + addedLine_, kDeep, {lx, y, lw, 4.5f * u});
        y += 4.5f * u;
        text_.draw(mono_, "Hold the cue, then SET: its type", kDark, {lx, y, lw, 4.5f * u});
        y += 5 * u;
      }
    }

    }
    if (menuTab_ == 1) {
    heading("OUTPUT");
    {
      OutputScreen& out = outputScreen();
      std::string line = "No screen connected. Plug in USB-C to HDMI.";
      {
        std::lock_guard<std::mutex> hold(out.lock);
#if defined(SDL_PLATFORM_ANDROID)
        if (out.window) {
          char b[160];
          std::snprintf(b, sizeof b, "%s  %dx%d  %.4g Hz", out.name.empty() ? "Screen" : out.name.c_str(),
                        out.width, out.height, static_cast<double>(out.refreshHz));
          line = b;
        }
#endif
      }
      wrappedLine(line, kDeep, lx, lw, y);
      y += u;
      const float bw = (lw - u) / 2;
      button({lx, y, bw, 5 * u}, testPattern_ ? "TEST PATTERN ON" : "TEST PATTERN", [this] { testPattern_ = !testPattern_; }, true, testPattern_);
      button({lx + bw + u, y, bw, 5 * u}, "IDENTIFY", [this] { identifyUntil_ = SDL_GetTicks() + 4000; });
      y += 6.5f * u;
      item("PHONE FULL SCREEN", [this] { menuOpen_ = false; phoneFull_ = true; ghostUntil_ = SDL_GetTicks() + 3500; });
      item(warpOn() ? "MAP: CORNER PIN ON  >" : "MAP: CORNER PIN  >", [this] { menuTab_ = 9; }, warpOn());
      item("AREA  >", [this] { menuTab_ = 11; });
      item("A/V SYNC  >", [this] { menuTab_ = 12; });
      drawNdiRows(lx, lw, y);
    }

    }
    if (menuTab_ == 2) {
      drawListTab(lx, lw, y);
    }
    if (menuTab_ == 3) {
      drawSyncTab(lx, lw, y);
    }
    if (menuTab_ == 5) {
      drawShowPage(lx, lw, y);
    }
    if (menuTab_ == 7) {
      drawDefaultsPage(lx, lw, y);
    }
    if (menuTab_ == 8) {
      drawOpenPage(lx, lw, y);
    }
    if (menuTab_ == 9) {
      drawMapPage(lx, lw, y);
    }
    if (menuTab_ == 11) drawAreaPage(lx, lw, y);
    if (menuTab_ == 12) drawAvSyncPage(lx, lw, y);
    if (menuTab_ == 10) {
      drawSongPage(lx, lw, y);
    }
    if (menuTab_ == 4) {
    heading("SHELL");
    {
      const float bw = 9 * u;
      button({lx, y, bw, 5 * u}, "<", [this] { stepShell(-1); });
      text_.draw(mono_, shells_.empty() ? std::string("No shells in this build") : shellName(), kDeep,
                 {lx + bw + u, y, lw - 2 * bw - 2 * u, 5 * u}, true);
      button({lx + lw - bw, y, bw, 5 * u}, ">", [this] { stepShell(1); });
      y += 6.5f * u;
    }
    heading("SCREEN COLOURS");
    {
      const float bw = 9 * u;
      button({lx, y, bw, 5 * u}, "<", [this] { stepTheme(-1); });
      char label[96];
      std::snprintf(label, sizeof label, "%s  %d/%d", theme_.c_str(),
                    themes_.empty() ? 0 : static_cast<int>(std::find(themes_.begin(), themes_.end(), theme_) - themes_.begin()) + 1,
                    static_cast<int>(themes_.size()));
      text_.draw(mono_, label, kDeep, {lx + bw + u, y, lw - 2 * bw - 2 * u, 5 * u}, true);
      button({lx + lw - bw, y, bw, 5 * u}, ">", [this] { stepTheme(1); });
      y += 6.5f * u;
    }

    heading("LANGUAGE");
    {
      const float bw = 9 * u;
      button({lx, y, bw, 5 * u}, "<", [this] { stepLanguage(-1); });
      text_.drawName(mono_, languageLabel(), kDeep, {lx + bw + u, y, lw - 2 * bw - 2 * u, 5 * u}, true);
      button({lx + lw - bw, y, bw, 5 * u}, ">", [this] { stepLanguage(1); });
      y += 6.5f * u;
    }
    heading("LEFT BUTTON");
    {
      const float bw = 9 * u;
      button({lx, y, bw, 5 * u}, "<", [this] { setPill(static_cast<Pill>((static_cast<int>(pill_) + static_cast<int>(Pill::Count) - 1) % static_cast<int>(Pill::Count))); });
      text_.draw(mono_, pillName(pill_), kDeep, {lx + bw + u, y, lw - 2 * bw - 2 * u, 5 * u}, true);
      button({lx + lw - bw, y, bw, 5 * u}, ">", [this] { setPill(static_cast<Pill>((static_cast<int>(pill_) + 1) % static_cast<int>(Pill::Count))); });
      y += 6.5f * u;
    }
    heading("PHONE");
    {
      // one a row: side by side, the longer label was cut off (James 11-23: "squished")
      // HAPTICS (James 11-26), once "buttons you can feel"
      button({lx, y, lw, 5 * u}, haptics_ ? "HAPTICS: ON" : "HAPTICS: OFF",
             [this] { setHaptics(!haptics_); }, true, haptics_);
      y += 6 * u;
      button({lx, y, lw, 5 * u}, splashOn_ ? "SPLASH AT START: ON" : "SPLASH AT START: OFF",
             [this] { splashOn_ = !splashOn_; saveHelpers(); }, true, splashOn_);
      y += 6.5f * u;
    }
    heading("REMOTE CONTROL");
    {
      button({lx, y, lw, 5 * u}, remoteNetwork_ ? "FROM THE NETWORK" : "ON THIS PHONE ONLY",
             [this] {
               if (remoteNetwork_) { setRemoteNetwork(false); return; }
               if (remotePass_.size() < 8) { wantNetworkAfterPass_ = true; beginPassEdit(); return; }
               setRemoteNetwork(true);
             }, true, remoteNetwork_);
      y += 6 * u;
      if (remoteNetwork_) {
        text_.drawName(mono_, deckboy::core::i18n::format("This phone: {1}", {remoteAddressText()}), kDeep, {lx, y, lw, 4.5f * u});
        y += 5 * u;
      }
      button({lx, y, lw, 5 * u}, remotePass_.size() >= 8 ? "CHANGE THE PASSPHRASE" : "SET A PASSPHRASE",
             [this] { wantNetworkAfterPass_ = false; beginPassEdit(); });
      y += 6.5f * u;
    }
    heading("ON THE PICTURE (THE PHONE ONLY)");
    {
      const float tw = (lw - 2 * u) / 3;
      button({lx, y, tw, 5 * u}, std::string("CLOCK ") + clockName(clock_),
             [this] { clock_ = static_cast<ClockMode>((static_cast<int>(clock_) + 1) % 4); saveHelpers(); }, true, clock_ != ClockMode::Off);
      button({lx + tw + u, y, tw, 5 * u}, "REMAINING", [this] { showRemaining_ = !showRemaining_; saveHelpers(); }, true, showRemaining_);
      button({lx + 2 * (tw + u), y, tw, 5 * u}, "FPS", [this] { showFps_ = !showFps_; saveHelpers(); }, true, showFps_);
      y += 6.5f * u;
    }
    if (!healthLabel().empty()) {   // nothing to say, no line (it drew a lone "-")
      text_.draw(mono_, "Battery " + healthLabel(), kDeep, {lx, y, lw, 4.5f * u});
      y += 5.5f * u;
    }
    button({lx, y, lw, 5 * u}, "ABOUT", [this] { menuTab_ = 6; });
    y += 6 * u;
    }
    if (menuTab_ == 6) {
      if (nookOpen_ && deckboy::extras::nook::isOpen()) drawNook(lx, lw, y);
      else drawAboutPage(lx, lw, y);
    }
    (void)r;
  }

  // ── MENU's six tiles, each with its live state (board: MENU) ──
  void drawTiles(const SDL_FRect& lcd) {
    SDL_Renderer* r = renderer_;
    const float u = unit_;
    const float gap = u;
    const float bh = 7 * u;
    const float area = lcd.h - bh - 2.5f * u;
    // three across only where each is as wide as an upright tile (30 units);
    // on a phone on its side the page is narrower than that and three cut
    // every tile's text short
    const bool three = (lcd.w - 2 * u - 2 * gap) / 3 >= 30 * u;
    const int cols = three ? 3 : 2, rows = three ? 2 : 3;
    const float tw = (lcd.w - 2 * u - gap * static_cast<float>(cols - 1)) / static_cast<float>(cols);
    const float th = (area - gap * static_cast<float>(rows - 1)) / static_cast<float>(rows);
    struct Tile { int page; const char* name; };
    const Tile tiles[6] = {{5, "SHOW"}, {2, "LIST"}, {1, "OUTPUT"}, {0, "SOURCES"}, {3, "SYNC"}, {4, "PHONE"}};
    for (int k = 0; k < 6; ++k) {
      const SDL_FRect t {lcd.x + u + static_cast<float>(k % cols) * (tw + gap), lcd.y + u + static_cast<float>(k / cols) * (th + gap), tw, th};
      const int page = tiles[k].page;
      // the whole tile opens its page
      fillRect(r, kMid, t);
      hits_.push_back({t, [this, page] { menuTab_ = page; buzz("tap"); }});
      text_.draw(pixel_, tiles[k].name, kDeep, {t.x + u, t.y + 0.8f * u, t.w - 2 * u, 4.5f * u});
      const SDL_FRect body {t.x + u, t.y + 6 * u, t.w - 2 * u, t.h - 7 * u};
      drawTileBody(page, body);
    }
    button({lcd.x + u, lcd.y + lcd.h - bh - 0.5f * u, lcd.w - 2 * u, bh}, "CLOSE", [this] { menuOpen_ = false; });
  }

  void drawTileBody(int page, const SDL_FRect& b) {
    SDL_Renderer* r = renderer_;
    const float u = unit_;
    const float lh = 4.2f * u;
    float y = b.y;
    auto line = [&](const std::string& t, bool strong = false) {
      if (y + lh > b.y + b.h) return;
      if (strong) {   // a name, highlighted: one row (a long one ends in ...)
        fillRect(r, kDeep, {b.x, y, b.w, lh - 0.4f * u});
        text_.draw(mono_, t, kLight, {b.x + 0.5f * u, y, b.w - u, lh});
        y += lh;
        return;
      }
      // anything else WRAPS onto the tile's next row ("files from t..." on
      // every upright phone): translated whole, then wrapped, so the line is
      // still looked up as the sentence it is
      for (const std::string& row : wrapWords(mono_, deckboy::core::i18n::translate(t), b.w - u)) {
        if (y + lh > b.y + b.h) return;
        text_.drawName(mono_, row, kDeep, {b.x + 0.5f * u, y, b.w - u, lh});
        y += lh;
      }
    };
    switch (page) {
      case 5:   // SHOW
        line(showName(), true);
        if (show_.decks.size() > 1) line("playlist " + std::to_string(showDeck_ + 1) + " of " + std::to_string(show_.decks.size()));
        line(std::to_string(cues_.size()) + " cues");
        break;
      case 2: {  // LIST: what is on air and what comes next
        if (active_ >= 0) line(std::to_string(active_ + 1) + " " + cues_[static_cast<std::size_t>(active_)].name, true);
        for (int k = 0, i = selected_; k < 3 && i < static_cast<int>(cues_.size()); ++k, ++i) {
          if (i == active_) { --k; continue; }
          line(std::to_string(i + 1) + " " + cues_[static_cast<std::size_t>(i)].name);
        }
        std::string modes;
        if (shuffle_) modes += "shuffle ";
        if (loopList_) modes += "loop ";
        if (!queueIds_.empty()) modes += "next " + std::to_string(queueIds_.size());
        if (!modes.empty()) line(modes);
        break;
      }
      case 1: {  // OUTPUT: the picture as it goes out
        line(outputLabel_.empty() ? "the phone" : outputLabel_);
        if (programTex_) {
          const float ph = std::min(b.h - (y - b.y), b.w * 9.0f / 16.0f);
          const SDL_FRect pic {b.x, y, ph * 16.0f / 9.0f, ph};
          fillRect(r, kBlack, pic);
          drawProgramIn(fitProgram(pic));
        }
        break;
      }
      case 0:   // SOURCES
        line("files from the phone");
        line("made by Deckboy");
        line(std::to_string(cues_.size()) + " in the list");
        break;
      case 3:   // SYNC
        if (follow_ == Follow::Off) {
          line("not following");
        } else {
          line(followHost_);
          line(followHeadline(), follow_ != Follow::Following);
          if (follow_ == Follow::Following) {
            char d[48];
            std::snprintf(d, sizeof d, "%.1f frames", driftFrames_);
            line(d);
          }
        }
        break;
      case 4: {  // PHONE
        line(shellName());
        line(std::string("left: ") + pillName(pill_));
        line(haptics_ ? "haptics on" : "haptics off");
        const std::string health = healthLabel();
        if (!health.empty()) line(health);
        break;
      }
      default:
        break;
    }
  }

  // ── What a new cue starts with (the list's defaults) ──
  struct Defaults {
    double fadeIn = 0.0, fadeOut = 0.0, still = 0.0;   // still: 0 = until GO
    EndMode end = EndMode::Hold;
  };

  void applyDefaults(Cue& c) const {
    c.fadeInSeconds = defaults_.fadeIn;
    c.fadeOutSeconds = c.kind == CueKind::Image ? 0.0 : defaults_.fadeOut;   // a held still never dips to black
    if (c.kind == CueKind::Image || c.kind == CueKind::Pattern) c.stillDurationSeconds = defaults_.still;
    setEndMode(c, defaults_.end);
  }

  void saveDefaults() {
    const char* state = SDL_getenv("DECKBOY_STATE_DIR");
    std::ostringstream o;
    o << "fade_in\t" << defaults_.fadeIn << "\nfade_out\t" << defaults_.fadeOut << "\nstill\t" << defaults_.still
      << "\nend\t" << static_cast<int>(defaults_.end) << "\n";
    const std::string text = o.str();
    SDL_SaveFile((std::string(state ? state : ".") + "/pocket_defaults.txt").c_str(), text.data(), text.size());
  }

  void loadDefaults() {
    size_t n = 0;
    const char* state = SDL_getenv("DECKBOY_STATE_DIR");
    char* saved = static_cast<char*>(SDL_LoadFile((std::string(state ? state : ".") + "/pocket_defaults.txt").c_str(), &n));
    if (!saved) return;
    std::istringstream in(std::string(saved, n));
    SDL_free(saved);
    std::string key;
    double v = 0;
    while (in >> key >> v) {
      if (key == "fade_in") defaults_.fadeIn = std::clamp(v, 0.0, 10.0);
      else if (key == "fade_out") defaults_.fadeOut = std::clamp(v, 0.0, 10.0);
      else if (key == "still") defaults_.still = std::clamp(v, 0.0, 120.0);
      else if (key == "end") defaults_.end = static_cast<EndMode>(std::clamp(static_cast<int>(v), 0, 2));
    }
  }

  // MENU > SHOW: what new cues start with. (Opening and saving .deckboy
  // shows joins this page with the desk's own show code.)
  void drawDefaultsPage(float lx, float lw, float& y) {
    const float u = unit_;
    text_.draw(pixelSmall_, "NEW CUES START WITH", kDark, {lx, y, lw, 3.5f * u});
    y += 4.5f * u;
    const float rowH = 9 * u;
    auto secs = [this](const char* label, double Defaults::*field, double max) {
      NumSpec n;
      n.label = label;
      n.unit = "s";
      n.decimals = 1;
      n.min = 0;
      n.max = max;
      n.step = 0.1;
      n.presets = {{"NONE", 0}, {"HALF", 0.5}, {"1 S", 1}};
      n.get = [this, field] { return defaults_.*field; };
      n.set = [this, field](double v) { defaults_.*field = v; saveDefaults(); };
      return n;
    };
    numberRow({lx, y, lw, rowH}, secs("FADE IN", &Defaults::fadeIn, 10));
    y += rowH;
    numberRow({lx, y, lw, rowH}, secs("FADE OUT", &Defaults::fadeOut, 10));
    y += rowH;
    {
      NumSpec n = secs("STILLS FOR", &Defaults::still, 120);
      n.zeroText = "until GO";
      n.presets = {{"UNTIL GO", 0}, {"5 S", 5}, {"10 S", 10}};
      numberRow({lx, y, lw, rowH}, n);
      y += rowH;
    }
    text_.draw(pixelSmall_, "AT THE END", kDark, {lx, y + u, lw, 3.5f * u});
    y += 4.5f * u;
    auto setEnd = [this](EndMode m) { return [this, m] { defaults_.end = m; saveDefaults(); }; };
    chipRow({lx, y, lw, 7 * u}, {{"HOLD", setEnd(EndMode::Hold)}, {"LOOP", setEnd(EndMode::Loop)}, {"NEXT", setEnd(EndMode::Next)}},
            {defaults_.end == EndMode::Hold, defaults_.end == EndMode::Loop, defaults_.end == EndMode::Next});
    y += 8 * u;
    chipRow({lx, y, lw, 7 * u}, {{"GIVE THESE TO EVERY CUE", [this] {
                                    for (Cue& c : cues_) applyDefaults(c);
                                    if (active_ >= 0) cueEdited(active_, false);
                                    notice_ = "Every cue now starts as the defaults say";
                                    noticeUntil_ = SDL_GetTicks() + 2500;
                                  }}}, {false});
    y += 8 * u;
  }

  // ── Shows: the desk's .deckboy files, read and written by the desk's own
  // code (deckboy::showfile) ──
  //
  // Pocket plays one playlist of a show at a time. show_ keeps the whole show
  // (every playlist, its outputs, its settings), so saving writes back what
  // Pocket did not touch exactly as it came; cues_ is the playlist in hand.
  // The list in hand is also saved every few seconds (state/pocket_list.deckboy)
  // and comes back when Pocket starts again.

  static constexpr int kNamingShow = -2;   // renameIndex_: the name editor is naming the show
  static constexpr int kNamingPlaylist = -3;   // ... or the playlist on show
  static constexpr int kEditingWords = -4;     // ... or a text cue's words (wordsCue_)
  int wordsCue_ = -1;

  std::string showName() const {
    if (showFile_.empty()) return cues_.empty() ? "New list" : "Unsaved list";
    const std::string f = showFile_.substr(showFile_.find_last_of("/\\") + 1);
    return f.substr(0, f.rfind('.'));
  }

  // The show as it stands: the playlist in hand written back into the rest.
  Project currentShow() const {
    Project p = show_;
    if (p.decks.empty()) p.decks.resize(1);
    const std::size_t d = static_cast<std::size_t>(std::clamp(showDeck_, 0, static_cast<int>(p.decks.size()) - 1));
    p.decks[d].cues = cues_;
    p.decks[d].selectedIndex = cues_.empty() ? -1 : selected_;
    p.focusedDeckIndex = static_cast<int>(d);
    return p;
  }

  // -- LANGUAGE (MENU > PHONE) --
  //
  // Every catalogue the build carries, by its own name. The APK's assets
  // cannot be listed from native code, so the build writes lang/index.txt;
  // a desktop build lists its data folder. Each catalogue's name is read
  // from its first lines, not the whole file.
  struct LanguageChoice { std::string code, name; };
  const std::vector<LanguageChoice>& languages() {
    if (!languages_.empty()) return languages_;
    std::vector<std::string> codes;
    size_t n = 0;
    if (char* index = static_cast<char*>(SDL_LoadFile("data/lang/index.txt", &n))) {
      std::istringstream in(std::string(index, n));
      SDL_free(index);
      std::string line;
      while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (!line.empty()) codes.push_back(line);
      }
    } else {
      std::error_code ec;
      for (const auto& f : dbfs::directory_iterator("data/lang", ec)) {
        if (f.path().extension() == ".tsv") codes.push_back(f.path().stem().string());
      }
      std::sort(codes.begin(), codes.end());
    }
    languages_.push_back({"en", "English"});
    for (const std::string& code : codes) {
      if (code == "en") continue;
      std::string name = code, english;
      if (SDL_IOStream* io = SDL_IOFromFile(("data/lang/" + code + ".tsv").c_str(), "rb")) {
        char head[600] = {};
        const size_t got = SDL_ReadIO(io, head, sizeof head - 1);
        SDL_CloseIO(io);
        std::istringstream in(std::string(head, got));
        std::string line;
        while (std::getline(in, line)) {
          if (line.rfind("#name ", 0) == 0) name = line.substr(6);
          else if (line.rfind("#english ", 0) == 0) english = line.substr(9);
          else if (!line.empty() && line[0] != '#') break;
        }
        while (!name.empty() && (name.back() == '\r' || name.back() == ' ')) name.pop_back();
        while (!english.empty() && (english.back() == '\r' || english.back() == ' ')) english.pop_back();
      }
      // in its own words, and in English (a script this face cannot draw yet
      // is read by its English name until it is chosen)
      languages_.push_back({code, english.empty() || english == name ? name : name + "  " + english});
    }
    // THE CYPHERS, last, as the desk lists them (1337, Backwards, ROT13...).
    // They are transforms of the English, not catalogue files, so the scan
    // above never found one and Pocket had none (James 2026-11-29: "is
    // pocket missing 1337 etc?").
    for (const auto& info : deckboy::core::i18n::availableLanguages(dbfs::path("no-catalogues-here"))) {
      if (info.cypher) languages_.push_back({info.code, info.name});
    }
    return languages_;
  }

  std::string languageLabel() {
    const std::string code = language_.empty() ? phoneLanguageCode() : language_;
    std::string name = code;
    for (const LanguageChoice& l : languages()) if (l.code == code) name = l.name;
    return language_.empty() ? deckboy::core::i18n::format("PHONE'S ({1})", {name}) : name;
  }

  // PHONE'S, then every language, round and round.
  void stepLanguage(int by) {
    const auto& list = languages();
    const int count = static_cast<int>(list.size()) + 1;   // + PHONE'S
    int at = 0;
    for (int k = 0; k < static_cast<int>(list.size()); ++k) if (list[static_cast<std::size_t>(k)].code == language_) at = k + 1;
    at = ((at + by) % count + count) % count;
    language_ = at == 0 ? std::string() : list[static_cast<std::size_t>(at - 1)].code;
    SDL_SaveFile(statePath("pocket_language.txt").c_str(), language_.data(), language_.size());
    applyLanguage(dataDir_, sans_, language_);
    text_.clear();   // every label drawn again in the new language
  }

  std::string statePath(const char* name) const {
    const char* state = SDL_getenv("DECKBOY_STATE_DIR");
    return std::string(state ? state : ".") + "/" + name;
  }

  // Only when something changed: the bytes are compared with the last save.
  void autosaveList() {
    const std::string path = statePath("pocket_list.deckboy");
    const std::string tmp = path + ".tmp";
    if (!deckboy::showfile::save(tmp, currentShow())) return;
    size_t n = 0;
    char* bytes = static_cast<char*>(SDL_LoadFile(tmp.c_str(), &n));
    if (!bytes) return;
    std::string now(bytes, n);
    SDL_free(bytes);
    if (now == lastAutosave_) {
      SDL_RemovePath(tmp.c_str());
      return;
    }
    SDL_RemovePath(path.c_str());
    if (SDL_RenamePath(tmp.c_str(), path.c_str())) lastAutosave_ = std::move(now);
    const std::string where = "file\t" + showFile_ + "\ndeck\t" + std::to_string(showDeck_) + "\n";
    SDL_SaveFile(statePath("pocket_show.txt").c_str(), where.data(), where.size());
  }

  // At start: the list as it was left, with anything new in the media folder after it.
  void restoreList() {
    const std::string path = statePath("pocket_list.deckboy");
    std::error_code ec;
    if (!dbfs::exists(dbfs::path(path), ec)) return;
    const std::vector<Cue> folder = cues_;
    show_ = deckboy::showfile::load(path);
    size_t n = 0;
    if (char* saved = static_cast<char*>(SDL_LoadFile(statePath("pocket_show.txt").c_str(), &n))) {
      std::istringstream in(std::string(saved, n));
      SDL_free(saved);
      std::string line;
      while (std::getline(in, line)) {
        const std::size_t tab = line.find('\t');
        if (tab == std::string::npos) continue;
        if (line.compare(0, tab, "file") == 0) showFile_ = line.substr(tab + 1);
        if (line.compare(0, tab, "deck") == 0) showDeck_ = std::atoi(line.c_str() + tab + 1);
      }
    }
    takePlaylist(std::clamp(showDeck_, 0, std::max(0, static_cast<int>(show_.decks.size()) - 1)));
    for (const Cue& c : folder) {
      const bool known = std::any_of(cues_.begin(), cues_.end(), [&](const Cue& k) { return k.path == c.path; });
      if (!known) cues_.push_back(c);
    }
    size_t m = 0;
    if (char* bytes = static_cast<char*>(SDL_LoadFile(path.c_str(), &m))) {
      lastAutosave_.assign(bytes, m);
      SDL_free(bytes);
    }
  }

  // A file the show names that is not on this phone: the same file name in
  // Pocket's media folder stands in (a show made on the desk names the
  // desk's own disks).
  void relinkMedia(Cue& c) const {
    const std::string& p = c.path;
    if (p.empty() || p.find("://") != std::string::npos) return;   // made by Deckboy, a stream, a phone link
    std::error_code ec;
    if (dbfs::exists(dbfs::path(p), ec)) return;
    const std::string file = p.substr(p.find_last_of("/\\") + 1);
    const std::string here = joinPath(mediaDir_, file);
    if (dbfs::exists(dbfs::path(here), ec)) c.path = here;
  }

  // The playlist in hand becomes playlist `d` of the open show.
  void takePlaylist(int d, bool keepPicture = false, bool looseRelink = true) {
    if (show_.decks.empty()) show_.decks.resize(1);
    showDeck_ = std::clamp(d, 0, static_cast<int>(show_.decks.size()) - 1);
    cues_ = show_.decks[static_cast<std::size_t>(showDeck_)].cues;
    for (Cue& c : cues_) {
      if (looseRelink && !(backupRole_ && carryOpen())) relinkMedia(c);
      if (c.id.empty()) c.id = "pocket-" + std::to_string(++nextId_);
      if (c.id.rfind("pocket-", 0) == 0) nextId_ = std::max(nextId_, std::atoi(c.id.c_str() + 7));
    }
    if (!keepPicture) engine_->clear();
    active_ = -1; cancelWaiting();
    queueIds_.clear();
    listEnded_ = false;
    endHandled_ = false;
    undoCue_.reset();
    sheet_ = -1;
    scroll_ = 0;
    selected_ = 0;
    const int sel = show_.decks[static_cast<std::size_t>(showDeck_)].selectedIndex;
    if (sel >= 0 && sel < static_cast<int>(cues_.size())) selected_ = sel;
    if (const int first = playableFrom(selected_); first >= 0) selected_ = first;   // not on a disarmed cue
    if (shuffle_) refillShuffle(-1);
  }

  void switchPlaylist(int by) {
    if (show_.decks.size() < 2) return;
    show_ = currentShow();   // keep what was done to this one
    const int n = static_cast<int>(show_.decks.size());
    takePlaylist(((showDeck_ + by) % n + n) % n);
    notice_ = deckboy::core::i18n::format("Playlist {1}: {2}", {std::to_string(showDeck_ + 1), show_.decks[static_cast<std::size_t>(showDeck_)].name});
    noticeUntil_ = SDL_GetTicks() + 2500;
  }

  bool saveShowTo(const std::string& path) {
    const Project p = currentShow();
    if (!deckboy::showfile::save(path, p)) {
      notice_ = "Could not save the show";
      noticeUntil_ = SDL_GetTicks() + 4000;
      return false;
    }
    show_ = p;
    showFile_ = path;
    autosaveList();
    return true;
  }

  void saveShow() {
    if (showFile_.empty()) { beginSaveAs(); return; }
    if (saveShowTo(showFile_)) {
      notice_ = deckboy::core::i18n::format("Saved {1}", {showName()});
      noticeUntil_ = SDL_GetTicks() + 2500;
      buzz("go");
    }
  }

  void beginSaveAs() {
    endHostEdit();
    renameIndex_ = kNamingShow;
    renameText_ = showFile_.empty() ? std::string() : showName();
    SDL_StartTextInput(window_);
  }

  void saveShowAs(std::string name) {
    for (char& ch : name) if (std::strchr("/\\:*?\"<>|", ch)) ch = '-';
    const std::string path = joinPath(showsDir_, name + ".deckboy");
    show_.title = name;
    if (saveShowTo(path)) {
      notice_ = deckboy::core::i18n::format("Saved as {1}", {name});
      noticeUntil_ = SDL_GetTicks() + 2500;
      buzz("go");
    }
  }

  // Opening replaces the list in hand: a saved show is saved first, and an
  // unsaved list asks (OPEN pressed twice).
  void openShow(const std::string& path) {
    clearAreaDelay();
    std::error_code ec;
    if (!dbfs::exists(dbfs::path(path), ec)) {
      notice_ = "That show is not there any more";
      noticeUntil_ = SDL_GetTicks() + 3000;
      return;
    }
    if (!showFile_.empty() && showFile_ != path) saveShowTo(showFile_);
    show_ = deckboy::showfile::load(path);
    showFile_ = path;
    takePlaylist(show_.focusedDeckIndex);
    confirmOpen_.clear();
    menuOpen_ = false;
    notice_ = show_.decks.size() > 1 ? deckboy::core::i18n::format("Opened {1} ({2} playlists)", {showName(), std::to_string(show_.decks.size())})
                                     : deckboy::core::i18n::format("Opened {1}", {showName()});
    noticeUntil_ = SDL_GetTicks() + 3000;
    buzz("go");
    autosaveList();
  }

  // -- THE TOUR OF TRICKS (James 11-26) --
  //
  // What a new Pocket opens with, and MENU > SHOW > OPEN offers: one playlist
  // of highlights, made by Deckboy (nothing to download). Each cue goes on by
  // itself after 8 seconds, with a different transition, and the list stops at
  // the end (LOOP LIST stays off).
  std::vector<Cue> tourCues() {
    std::vector<Cue> out;
    auto generator = [&](const char* type, const char* style) {
      Cue cue;
      cue.kind = CueKind::Pattern;
      cue.path = std::string("pattern://") + type;
      cue.name = sourceName(type);
      cue.width = programW_ > 0 ? programW_ : 1920;
      cue.height = programH_ > 0 ? programH_ : 1080;
      cue.formatName = "generated";
      cue.pauseOnLastFrame = true;
      cue.hasAudio = cue.audioEnabled = patternMakesSound(type);   // Pocket Test's pop, the A/V Sync card's burst
      if (std::string(type) == "surf") cue.surf.seed = static_cast<std::uint32_t>(SDL_GetTicksNS() * 2654435761ull) | 1u;
      cue.cueTransitionStyle = style;
      cue.cueTransitionSeconds = 1.0;
      out.push_back(cue);
    };
    {
      Cue hello;   // the greeting, big
      hello.kind = CueKind::Text;
      hello.name = "Ahoy hoy";
      hello.textBody = "Ahoy hoy!";
      hello.textSizePct = 18.0;
      hello.width = programW_ > 0 ? programW_ : 1920;
      hello.height = programH_ > 0 ? programH_ : 1080;
      hello.cueTransitionStyle = "crossfade";
      hello.cueTransitionSeconds = 1.0;
      out.push_back(hello);
    }
    generator("smpte-bars", "crossfade");
    generator("surf", "iris");
    generator("lumia", "pushleft");
    generator("illusion", "clouds");
    generator("pocket-test", "crossfade");
    generator("swirl", "wipeleft");
    {   // with an effect on top
      deckboy::effects::CueEffect fx;
      fx.kind = deckboy::effects::CueEffectKind::MegaRipple;
      fx.amount = 1.0f;
      deckboy::effects::applyCueEffectArrivalDefaults(fx);
      out.back().effects.push_back(fx);
    }
    generator("fireside", "dipblack");
    for (Cue& cue : out) {
      cue.id = "pocket-" + std::to_string(++nextId_);
      setEndMode(cue, EndMode::Next);
      cue.stillDurationSeconds = 8.0;
    }
    return out;
  }

  void loadTour() {
    show_ = Project {};
    show_.decks.resize(1);
    show_.decks[0].name = "Tour of tricks";
    showFile_.clear();
    takePlaylist(0);
    cues_ = tourCues();
    loopList_ = false;
    select(0);
    confirmNew_ = false;
    autosaveList();
  }

  void newShow() {
    clearAreaDelay();
    if (!showFile_.empty()) saveShowTo(showFile_);
    show_ = Project {};
    show_.decks.resize(1);
    show_.decks[0].name = "Pocket";
    showFile_.clear();
    takePlaylist(0);
    cues_.clear();
    confirmNew_ = false;
    notice_ = "A new list";
    noticeUntil_ = SDL_GetTicks() + 2500;
    autosaveList();
  }

  std::vector<std::string> savedShows() const {
    std::vector<std::pair<dbfs::file_time_type, std::string>> found;
    std::error_code ec;
    for (const auto& e : dbfs::directory_iterator(dbfs::path(showsDir_), ec)) {
      if (e.is_regular_file(ec) && endsWithNoCase(e.path().string(), ".deckboy")) found.push_back({e.last_write_time(ec), e.path().string()});
    }
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first > b.first; });   // newest first
    std::vector<std::string> out;
    for (auto& f : found) out.push_back(std::move(f.second));
    return out;
  }

  // A show from anywhere on the phone (Downloads, a drive, a message): copied
  // into Pocket's shows folder, then opened.
  void importShow(const std::string& uri) {
    std::string name;
#if defined(SDL_PLATFORM_ANDROID)
    name = bridgeString("displayName", uri);
#endif
    if (name.empty()) name = uri.substr(uri.find_last_of("/\\") + 1);
    if (!endsWithNoCase(name, ".deckboy")) {
      notice_ = deckboy::core::i18n::format("{1} is not a Deckboy show", {name});
      noticeUntil_ = SDL_GetTicks() + 3500;
      return;
    }
    size_t n = 0;
    char* bytes = static_cast<char*>(SDL_LoadFile(uri.c_str(), &n));
    if (!bytes) {
      notice_ = deckboy::core::i18n::format("Could not read {1}", {name});
      noticeUntil_ = SDL_GetTicks() + 3500;
      return;
    }
    const std::string path = joinPath(showsDir_, name);
    const bool ok = SDL_SaveFile(path.c_str(), bytes, n);
    SDL_free(bytes);
    if (ok) openShow(path);
  }

  void openShowPicker() {
    {
      std::lock_guard<std::mutex> hold(pickLock_);
      if (pickerOpen_) return;
      pickerOpen_ = true;
      pickingShow_ = true;
    }
    SDL_ShowOpenFileDialog(&Pocket::picked, this, window_, nullptr, 0, nullptr, false);
  }

  void drawShowPage(float lx, float lw, float& y) {
    const float u = unit_;
    text_.drawName(pixel_, showName(), kDeep, {lx, y, lw, 5 * u});
    y += 5.5f * u;
    text_.draw(mono_, std::to_string(cues_.size()) + (cues_.size() == 1 ? " cue" : " cues") +
                          (showFile_.empty() ? std::string(", not saved yet") : std::string()),
               kDark, {lx, y, lw, 4.5f * u});
    y += 6 * u;
    {
      // PLAYLISTS: made here as well as on a desk (James 11-25), and chained into a SONG.
      text_.draw(pixelSmall_, "PLAYLIST", kDark, {lx, y, lw, 3.5f * u});
      y += 4.2f * u;
      const float bw = 9 * u;
      const bool several = show_.decks.size() > 1;
      button({lx, y, bw, 6 * u}, "<", [this] { switchPlaylist(-1); }, several);
      text_.drawName(mono_, std::to_string(showDeck_ + 1) + "/" + std::to_string(std::max<std::size_t>(1, show_.decks.size())) + "  " +
                            playlistName(showDeck_),
                 kDeep, {lx + bw + u, y, lw - 2 * bw - 2 * u, 6 * u}, true);
      button({lx + lw - bw, y, bw, 6 * u}, ">", [this] { switchPlaylist(1); }, several);
      y += 7 * u;
      const float tw = (lw - 2 * u) / 3;
      button({lx, y, tw, 6 * u}, "NEW", [this] { newPlaylist(); });
      button({lx + tw + u, y, tw, 6 * u}, "RENAME", [this] { beginPlaylistRename(); });
      button({lx + 2 * (tw + u), y, tw, 6 * u}, confirmDeletePlaylist_ ? "SURE?" : "DELETE",
             [this] { if (confirmDeletePlaylist_) deletePlaylist(); else confirmDeletePlaylist_ = true; },
             several, false, confirmDeletePlaylist_);
      y += 7 * u;
      button({lx, y, lw, 6 * u}, songPlaying_ ? "SONG  (PLAYING)  >" : "SONG  >", [this] { menuTab_ = 10; }, true, songPlaying_);
      y += 8 * u;
      button({lx, y, lw, 6 * u}, samplerOn_ ? "SAMPLER: ON" : "SAMPLER: OFF", [this] {
        samplerOn_ = !samplerOn_;
        menuOpen_ = false;
      }, true, samplerOn_);
      y += 8 * u;
    }
    const float bw = (lw - u) / 2;
    button({lx, y, bw, 7 * u}, "SAVE", [this] { saveShow(); });
    button({lx + bw + u, y, bw, 7 * u}, "SAVE AS", [this] { beginSaveAs(); });
    y += 8 * u;
    button({lx, y, bw, 7 * u}, "OPEN", [this] { menuTab_ = 8; confirmOpen_.clear(); });
    button({lx + bw + u, y, bw, 7 * u}, confirmNew_ ? "SURE? NEW" : "NEW",
           [this] { if (confirmNew_ || (showFile_.empty() && cues_.empty()) || !showFile_.empty()) newShow(); else confirmNew_ = true; },
           true, false, confirmNew_);
    y += 9 * u;
    button({lx, y, lw, 7 * u}, "NEW CUES START WITH  >", [this] { menuTab_ = 7; });
    y += 8 * u;
  }

  static constexpr const char* kAskTour = "#tour";   // confirmOpen_ while the tour asks first (not a label)

  void drawOpenPage(float lx, float lw, float& y) {
    const float u = unit_;
    button({lx, y, lw, 7 * u}, "FROM THE PHONE'S FILES", [this] { openShowPicker(); });
    y += 8.5f * u;
    {   // the demo; a list not saved asks first, as opening a show does
      const bool unsavedList = showFile_.empty() && !cues_.empty();
      const bool asking = confirmOpen_ == kAskTour;
      button({lx, y, lw, 6 * u}, asking ? "THE LIST IS NOT SAVED. OPEN THE TOUR?" : "TOUR OF TRICKS",
             [this, unsavedList] {
               if (!unsavedList || confirmOpen_ == kAskTour) {
                 if (!showFile_.empty()) saveShowTo(showFile_);
                 loadTour();
                 confirmOpen_.clear();
                 menuOpen_ = false;
               } else {
                 confirmOpen_ = kAskTour;
               }
             }, true, false, asking);
      y += 7.5f * u;
    }
    text_.draw(pixelSmall_, "IN POCKET", kDark, {lx, y, lw, 3.5f * u});
    y += 4.5f * u;
    const std::vector<std::string> shows = savedShows();
    if (shows.empty()) text_.draw(mono_, "No saved shows yet.", kDark, {lx, y, lw, 4.5f * u});
    const bool unsaved = showFile_.empty() && !cues_.empty();
    for (const std::string& path : shows) {
      if (y + 6.5f * u > sheetRect_.y + sheetRect_.h - 12 * u) break;   // room left above < SHOW / CLOSE
      std::string name = path.substr(path.find_last_of("/\\") + 1);
      name = name.substr(0, name.rfind('.'));
      const bool asking = confirmOpen_ == path;
      button({lx, y, lw, 6 * u}, asking ? "THE LIST IS NOT SAVED. OPEN " + name + "?" : name,
             [this, path, unsaved] { if (!unsaved || confirmOpen_ == path) openShow(path); else confirmOpen_ = path; },
             true, path == showFile_, asking);
      y += 7 * u;
    }
  }

  // After adding a source: the menu STAYS (several can be added in a row,
  // James 11-20), and the tapped button answers -- it lights and reads ADDED
  // (ADDED x2 on the next), the page says which cue it became, a tap is felt,
  // and the new row flashes in the list behind. A tap gave no sign at all
  // before, so sources were added twice by accident.
  void landOnAdded(const std::string& id) {
    addedFlashId_ = id;
    addedFlashUntil_ = SDL_GetTicks() + 1200;
    for (std::size_t k = 0; k < cues_.size(); ++k) {
      if (cues_[k].id == id) {
        addedLine_ = cues_[k].name + " is cue " + std::to_string(k + 1);
        break;
      }
    }
    addedLineUntil_ = SDL_GetTicks() + 3000;
    buzz("go");
  }

  // A source button that answers: ADDED (and a count) after its tap, and a
  // second tap within half a second is taken as a slip, not a second add.
  void sourceButton(const SDL_FRect& b, const std::string& key, const std::string& label, std::function<void()> add) {
    const Uint64 now = SDL_GetTicks();
    const bool fresh = key == addedKey_ && now - addedKeyAt_ < 1500;
    const std::string shown = fresh ? (addedKeyCount_ > 1 ? "ADDED x" + std::to_string(addedKeyCount_) : std::string("ADDED")) : label;
    button(b, shown, [this, key, add] {
      const Uint64 t = SDL_GetTicks();
      if (key == addedKey_ && t - addedKeyAt_ < 500) return;   // a slip of the finger
      addedKeyCount_ = (key == addedKey_ && t - addedKeyAt_ < 1500) ? addedKeyCount_ + 1 : 1;
      addedKey_ = key;
      addedKeyAt_ = t;
      add();
    }, true, fresh);
  }

  // The desk's Video Synth (oscillators, feedback, mirroring), as the desk
  // makes it: its own cue kind, not a pattern; the engine draws it.
  void addVideoSynth() {
    Cue cue;
    cue.kind = CueKind::VideoSynth;
    cue.path = "vsynth://";
    cue.name = "Video Synth";
    cue.width = programW_;
    cue.height = programH_;
    cue.color = {90, 50, 120, 255};
    cue.formatName = "generated";
    cue.pauseOnLastFrame = true;
    cue.stillDurationSeconds = 0.0;
    cue.id = "pocket-" + std::to_string(++nextId_);
    applyDefaults(cue);   // what new cues start with (MENU > SHOW)
    const int at = std::min(selected_ + 1, static_cast<int>(cues_.size()));
    cues_.insert(cues_.begin() + at, cue);
    if (active_ >= at) ++active_;
    select(at);
    notice_ = "Added Video Synth";
    landOnAdded(cue.id);
    noticeUntil_ = SDL_GetTicks() + 2500;
  }

  // MENU > PHONE > ABOUT: what this is, and the way to the big Deckboy.
  void drawAboutPage(float lx, float lw, float& y) {
    const float u = unit_;
    text_.draw(pixel_, std::string("DECKBOY POCKET ") + deckboy::core::version::kVersion, kDeep, {lx, y, lw, 5 * u});
    y += 6 * u;
    text_.draw(mono_, "Free software: GPL-3.0 or later.", kDark, {lx, y, lw, 4.5f * u});
    y += 4.5f * u;
    text_.draw(mono_, "The phone half of Deckboy.", kDark, {lx, y, lw, 4.5f * u});
    y += 5.5f * u;
    const float bw = (lw - 2 * u) / 3;
    button({lx, y, bw, 6 * u}, "DECKBOY", [] { SDL_OpenURL("https://utopian-academy.github.io/Deckboy/"); });
    button({lx + bw + u, y, bw, 6 * u}, "MANUAL", [] { SDL_OpenURL("https://utopian-academy.github.io/Deckboy/manual"); });
    button({lx + 2 * (bw + u), y, bw, 6 * u}, "SOURCE", [] { SDL_OpenURL("https://github.com/Utopian-Academy/Deckboy"); });
    y += 7 * u;
  }

  // ── SET: what a source is, and its own settings ──
  //
  // James 11-20: "why isnt pattern a single source with all the types of
  // patterns as settings" -- and every source's settings live. A PATTERN is
  // one source whose TYPE is a setting (the desk's test signals); a SYNTH
  // likewise (the generators, the Video Synth, and any secret found). Below
  // the type, the cue's own settings: the SAME rows the desk's inspector
  // shows (core/numeric_params.hpp, paramRowsForCue / choiceRowsForCue), so
  // a setting added on the desk appears here with nothing more to do.

  // The test signals, by their short names (the desk's list, shared).
  static std::vector<std::pair<std::string, std::string>> patternChoices() {
    std::vector<std::pair<std::string, std::string>> out;
    for (const auto& [id, label] : patternTestSignalTypes()) {
      const std::size_t cut = label.find(" (");
      out.emplace_back(id, cut == std::string::npos ? label : label.substr(0, cut));
    }
    return out;
  }

  std::vector<std::pair<std::string, std::string>> synthChoices() const {
    std::vector<std::pair<std::string, std::string>> out = {
        {"swirl", "Swirl"}, {"lumia", "Lumia"}, {"illusion", "Illusion"}, {"fireside", "Fireside"},
        {"portal", "Portal"}, {"moire-field", "Moire"}, {"surf", "Surf"}, {"video-synth", "Video Synth"}};
    for (const auto& g : deckboy::extras::generators()) {
      // a source whose name is still sealed is not on the list at all: a
      // nameless button there was blank, and said something was hidden (12-06)
      if (g.name.empty()) continue;
      if (g.id == "lava-lamp" && !lavaFound_) continue;
      if (g.id == "plinth" && (!plinthOpen_ || g.name.empty())) continue;
      if ((g.id == "vat" || g.id == "vat-pico") && (!vatOpen_ || g.name.empty())) continue;
      const std::size_t cut = g.name.find(" (");
      out.emplace_back(g.id, cut == std::string::npos ? g.name : g.name.substr(0, cut));
    }
    return out;
  }

  static bool isSynthCue(const Cue& c) { return std::string(kindTag(c)) == "SYNTH"; }

  static std::string sourceTypeOf(const Cue& c) {
    if (c.kind == CueKind::VideoSynth) return "video-synth";
    return normalizePatternTypeId(c.path.rfind("pattern://", 0) == 0 ? c.path.substr(10) : c.path);
  }

  // A new source's name: the generator's own, else the test signal's.
  static std::string sourceName(const std::string& type) {
    if (type == "video-synth") return "Video Synth";
    if (type == "magic-8-ball") return "Magic 8 Ball";
    const std::string generated = generatorPatternName(type);
    if (!generated.empty()) return generated;
    if (type == "smpte-bars") return "SMPTE colour bars";
    for (const auto& [id, label] : patternChoices()) if (id == type) return label;
    return type;
  }

  // Turn cue i into another type. Its name follows unless it was renamed;
  // everything else (trim, fades, place, look, effects) stays.
  void setSourceType(int i, const std::string& type) {
    if (i < 0 || i >= static_cast<int>(cues_.size())) return;
    Cue& c = cues_[static_cast<std::size_t>(i)];
    if (type == sourceTypeOf(c)) return;
    const bool named = c.name != sourceName(sourceTypeOf(c));
    if (type == "video-synth") {
      c.kind = CueKind::VideoSynth;
      c.path = "vsynth://";
      c.color = {90, 50, 120, 255};
    } else {
      c.kind = CueKind::Pattern;
      c.path = "pattern://" + type;
    }
    c.hasAudio = c.audioEnabled = type == "pocket-test";
    if (!named) c.name = sourceName(type);
    buzz("tap");
    if (i == active_) take(i);
  }

  // A setting changed: the cue on air shows it at once.
  void settingChanged(int i) {
    if (i != active_ || i < 0) return;
    const Cue& c = cues_[static_cast<std::size_t>(i)];
    engine_->syncActiveCueSnapshot(forEngine(c));
    if (c.kind == CueKind::Pattern && !patternTypeIsAnimated(c.path)) {
      engine_->rebuildPatternFrame(c, static_cast<double>(SDL_GetTicks()) / 1000.0);
    }
  }

  // ZOOM, FOCUS (and its distance), EXPOSURE, LOCK, FLASHLIGHT: the phone
  // camera's controls, each saved in the cue (CamSettings).
  template <class Items>
  void cameraControlItems(int i, Items& items) {
    const pocketcam::Caps caps = pocketcam::isOpen() ? pocketcam::caps() : pocketcam::Caps {};
    auto edit = [this, i](auto change) {
      Cue& m = cues_[static_cast<std::size_t>(i)];
      CamSettings k = camSettings(m);
      change(k);
      setCamSettings(m, k);
    };
    items.push_back({1.0f, [this, i, caps, edit](const SDL_FRect& row) {
      NumSpec n;
      n.label = "ZOOM";
      n.unit = "x";
      n.min = caps.zoomMax > caps.zoomMin ? caps.zoomMin : 0.5;
      n.max = caps.zoomMax > caps.zoomMin ? caps.zoomMax : 10.0;
      n.decimals = 1;
      n.step = 0.1;
      n.zero = 1.0;
      n.reset = 1.0;
      n.get = [this, i] { return static_cast<double>(camSettings(cues_[static_cast<std::size_t>(i)]).zoom); };
      n.set = [edit](double v) { edit([v](CamSettings& k) { k.zoom = static_cast<float>(v); }); };
      numberRow(row, std::move(n));
    }});
    items.push_back({0.8f, [this, i, edit](const SDL_FRect& row) {
      const float u = unit_;
      const CamSettings k = camSettings(cues_[static_cast<std::size_t>(i)]);
      text_.draw(pixelSmall_, "FOCUS", kDark, {row.x, row.y, row.w * 0.30f, row.h});
      const float bw = (row.w * 0.68f - u) / 2;
      button({row.x + row.w * 0.32f, row.y + 0.4f * u, bw, row.h - 0.8f * u}, "AUTO",
             [edit] { edit([](CamSettings& m) { m.manualFocus = false; }); }, true, !k.manualFocus);
      button({row.x + row.w * 0.32f + bw + u, row.y + 0.4f * u, bw, row.h - 0.8f * u}, "BY HAND",
             [edit] { edit([](CamSettings& m) { m.manualFocus = true; }); }, true, k.manualFocus);
    }});
    if (camSettings(cues_[static_cast<std::size_t>(i)]).manualFocus) {
      items.push_back({1.0f, [this, i, edit](const SDL_FRect& row) {
        NumSpec n;
        n.label = "NEAR";
        n.unit = "%";
        n.min = 0;
        n.max = 100;
        n.step = 1;
        n.reset = 0;
        n.zeroText = "FAR";
        n.get = [this, i] { return static_cast<double>(camSettings(cues_[static_cast<std::size_t>(i)]).focus) * 100.0; };
        n.set = [edit](double v) { edit([v](CamSettings& k) { k.focus = static_cast<float>(v / 100.0); }); };
        numberRow(row, std::move(n));
      }});
    } else {
      items.push_back({0.7f, [this](const SDL_FRect& row) { text_.draw(mono_, "Tap the picture to focus there.", kDark, row); }});
    }
    items.push_back({1.0f, [this, i, caps, edit](const SDL_FRect& row) {
      NumSpec n;
      n.label = "EXPOSURE";
      n.unit = "EV";
      const bool known = caps.exposureStep > 0 && caps.exposureMax > caps.exposureMin;
      n.min = known ? caps.exposureMin * caps.exposureStep : -3.0;
      n.max = known ? caps.exposureMax * caps.exposureStep : 3.0;
      n.decimals = 1;
      n.step = known ? caps.exposureStep : 0.1;
      n.reset = 0;
      n.get = [this, i] { return static_cast<double>(camSettings(cues_[static_cast<std::size_t>(i)]).ev); };
      n.set = [edit](double v) { edit([v](CamSettings& k) { k.ev = static_cast<float>(v); }); };
      numberRow(row, std::move(n));
    }});
    items.push_back({0.8f, [this, i, caps, edit](const SDL_FRect& row) {
      const float u = unit_;
      const CamSettings k = camSettings(cues_[static_cast<std::size_t>(i)]);
      const float bw = (row.w - u) / 2;
      button({row.x, row.y + 0.4f * u, bw, row.h - 0.8f * u}, k.lock ? "LOCK: ON" : "LOCK: OFF",
             [edit] { edit([](CamSettings& m) { m.lock = !m.lock; }); }, true, k.lock);
      const bool lightHere = !pocketcam::isOpen() || caps.flash;
      button({row.x + bw + u, row.y + 0.4f * u, bw, row.h - 0.8f * u}, k.flashlight ? "FLASHLIGHT: ON" : "FLASHLIGHT: OFF",
             [edit] { edit([](CamSettings& m) { m.flashlight = !m.flashlight; }); }, lightHere, k.flashlight);
    }});
  }

  template <class Items>
  void sourceItems(Cue& c, Items& items) {
    const int i = sheet_;
    const bool typed = c.kind == CueKind::Pattern || c.kind == CueKind::VideoSynth;
    const bool synth = isSynthCue(c);
    if (typed && typePicking_) {   // the types: two to a row, a page at a time
      const auto all = synth ? synthChoices() : patternChoices();
      constexpr int kPerPage = 16;
      const int pages = (static_cast<int>(all.size()) + kPerPage - 1) / kPerPage;
      typePickPage_ = std::clamp(typePickPage_, 0, std::max(0, pages - 1));
      items.push_back({1.0f, [this, pages, synth](const SDL_FRect& row) {
        const float u = unit_, bw = 9 * u;
        button({row.x, row.y + 0.4f * u, bw, row.h - 0.8f * u}, "<", [this] { --typePickPage_; }, typePickPage_ > 0);
        text_.draw(pixelSmall_, std::string(synth ? "SYNTH" : "PATTERN") + "  " + std::to_string(typePickPage_ + 1) + "/" + std::to_string(pages),
                   kDeep, {row.x + bw + u, row.y, row.w - 2 * bw - 2 * u, row.h}, true);
        button({row.x + row.w - bw, row.y + 0.4f * u, bw, row.h - 0.8f * u}, ">", [this] { ++typePickPage_; }, typePickPage_ < pages - 1);
      }});
      const std::string now = sourceTypeOf(c);
      for (int k = 0; k < kPerPage; k += 2) {
        const int a = typePickPage_ * kPerPage + k;
        if (a >= static_cast<int>(all.size())) break;
        items.push_back({1.0f, [this, i, a, all, now](const SDL_FRect& row) {
          const float u = unit_, bw = (row.w - u) / 2;
          for (int q = 0; q < 2 && a + q < static_cast<int>(all.size()); ++q) {
            const auto& choice = all[static_cast<std::size_t>(a + q)];
            const std::string id = choice.first;
            button({row.x + static_cast<float>(q) * (bw + u), row.y + 0.3f * u, bw, row.h - 0.6f * u}, upper(choice.second),
                   [this, i, id] { setSourceType(i, id); typePicking_ = false; setPage_ = 0; }, true, id == now);
          }
        }});
      }
      items.push_back({1.0f, [this](const SDL_FRect& row) {
        button({row.x, row.y + 0.3f * unit_, row.w, row.h - 0.6f * unit_}, "CANCEL", [this] { typePicking_ = false; });
      }});
      return;
    }
    if (typed) {   // TYPE: what it is; a tap lists the others
      items.push_back({1.0f, [this, i, synth](const SDL_FRect& row) {
        const float u = unit_;
        const Cue& cc = cues_[static_cast<std::size_t>(i)];
        text_.draw(pixelSmall_, synth ? "SYNTH" : "PATTERN", kDark, {row.x, row.y, row.w * 0.30f, row.h});
        const std::string now = sourceTypeOf(cc);
        std::string label = now;
        for (const auto& [id, name] : synth ? synthChoices() : patternChoices()) if (id == now) label = name;
        button({row.x + row.w * 0.32f, row.y + 0.4f * u, row.w * 0.68f, row.h - 0.8f * u}, upper(label) + "  >", [this, synth, now] {
          typePicking_ = true;
          const auto all = synth ? synthChoices() : patternChoices();
          for (std::size_t k = 0; k < all.size(); ++k) if (all[k].first == now) typePickPage_ = static_cast<int>(k) / 16;
        });
      }});
    }
    if (isCameraCue(c)) {   // CAMERA: which one, and mirrored or not
      items.push_back({1.0f, [this, i](const SDL_FRect& row) {
        const float u = unit_;
        const Cue& cc = cues_[static_cast<std::size_t>(i)];
        text_.draw(pixelSmall_, "CAMERA", kDark, {row.x, row.y, row.w * 0.30f, row.h});
        const auto list = cameras();
        std::string now = cameraWanted(cc);
        std::string label = list.empty() ? std::string("NONE FOUND") : upper(now);
        button({row.x + row.w * 0.32f, row.y + 0.4f * u, row.w * 0.68f, row.h - 0.8f * u}, label + (list.size() > 1 ? "  >" : ""),
               [this, i, list, now] {
                 if (list.size() < 2) return;
                 std::size_t at = 0;
                 for (std::size_t k = 0; k < list.size(); ++k) if (list[k].key == now) at = k;
                 Cue& m = cues_[static_cast<std::size_t>(i)];
                 const CamInfo& next = list[(at + 1) % list.size()];
                 CamSettings k = camSettings(m);
                 k.key = next.key;
                 setCamSettings(m, k);
                 m.name = "Camera (" + next.key + ")";
                 settingChanged(i);
               }, !list.empty());
      }});
      items.push_back({0.8f, [this, i](const SDL_FRect& row) {
        const float u = unit_;
        Cue& cc = cues_[static_cast<std::size_t>(i)];
        text_.draw(pixelSmall_, "MIRROR", kDark, {row.x, row.y, row.w * 0.30f, row.h});
        button({row.x + row.w * 0.32f, row.y + 0.4f * u, row.w * 0.68f, row.h - 0.8f * u}, cc.flipHorizontal ? "ON" : "OFF",
               [this, i] { Cue& m = cues_[static_cast<std::size_t>(i)]; m.flipHorizontal = !m.flipHorizontal; settingChanged(i); }, true,
               cc.flipHorizontal);
      }});
      items.push_back({0.8f, [this, i](const SDL_FRect& row) {
        const float u = unit_;
        Cue& cc = cues_[static_cast<std::size_t>(i)];
        const CamSettings k = camSettings(cc);
        text_.draw(pixelSmall_, "SOUND", kDark, {row.x, row.y, row.w * 0.30f, row.h});
        button({row.x + row.w * 0.32f, row.y + 0.4f * u, row.w * 0.68f, row.h - 0.8f * u}, k.mic ? "FROM THE MIC" : "OFF",
               [this, i] {
                 Cue& m = cues_[static_cast<std::size_t>(i)];
                 CamSettings s2 = camSettings(m);
                 s2.mic = !s2.mic;
                 setCamSettings(m, s2);
               }, true, k.mic);
      }});
      if (pocketcam::available()) {
        cameraControlItems(i, items);
      } else {
        items.push_back({0.8f, [this](const SDL_FRect& row) {
          text_.draw(mono_, "Zoom, focus and the rest are on a phone.", kDark, row);
        }});
      }
      if (!camNotice_.empty()) {
        items.push_back({0.8f, [this](const SDL_FRect& row) { text_.draw(mono_, camNotice_, kDeep, row); }});
      }
      return;
    }
    // its settings: the desk's choices first, then its numbers, a page at a time
    struct Row { int choice = -1; deckboy::params::ParamRow num {"", deckboy::params::NumericParam::None, ""}; };
    const auto choices = deckboy::params::choiceRowsForCue(c);
    std::vector<Row> rows;
    for (int k = 0; k < static_cast<int>(choices.size()); ++k) rows.push_back({k, {"", deckboy::params::NumericParam::None, ""}});
    for (const auto& pr : deckboy::params::paramRowsForCue(c)) {
      if (pr.id == deckboy::params::NumericParam::None || !deckboy::params::numericParamSpec(pr.id, &c)) continue;
      // a setting already offered as a choice (by name) is not repeated as a number
      bool chosen = false;
      for (const auto& ch : choices) if (upper(ch.label) == upper(pr.key)) chosen = true;
      if (chosen) continue;
      rows.push_back({-1, pr});
    }
    if (rows.empty()) {
      items.push_back({1.0f, [this](const SDL_FRect& row) {
        text_.draw(mono_, "Nothing more to set on this one.", kDark, row);
      }});
      return;
    }
    const int perPage = typed ? 6 : 7;
    const int pages = (static_cast<int>(rows.size()) + perPage - 1) / perPage;
    setPage_ = std::clamp(setPage_, 0, pages - 1);
    if (pages > 1) {
      items.push_back({0.8f, [this, pages](const SDL_FRect& row) {
        const float u = unit_, bw = 9 * u;
        button({row.x, row.y + 0.3f * u, bw, row.h - 0.6f * u}, "<", [this] { --setPage_; }, setPage_ > 0);
        text_.draw(pixelSmall_, "SETTINGS  " + std::to_string(setPage_ + 1) + "/" + std::to_string(pages), kDeep,
                   {row.x + bw + u, row.y, row.w - 2 * bw - 2 * u, row.h}, true);
        button({row.x + row.w - bw, row.y + 0.3f * u, bw, row.h - 0.6f * u}, ">", [this] { ++setPage_; }, setPage_ < pages - 1);
      }});
    }
    for (int k = setPage_ * perPage; k < std::min(static_cast<int>(rows.size()), (setPage_ + 1) * perPage); ++k) {
      const Row rw = rows[static_cast<std::size_t>(k)];
      if (rw.choice >= 0) {
        const deckboy::params::ChoiceRow ch = choices[static_cast<std::size_t>(rw.choice)];
        items.push_back({0.8f, [this, i, ch](const SDL_FRect& row) {
          const float u = unit_;
          Cue& cc = cues_[static_cast<std::size_t>(i)];
          const int n = static_cast<int>(ch.options.size());
          if (n == 0) return;
          const int v = std::clamp(ch.get(cc), 0, n - 1);
          text_.draw(pixelSmall_, upper(ch.label), kDark, {row.x, row.y, row.w * 0.30f, row.h});
          const float bw = 7 * u;
          button({row.x + row.w * 0.32f, row.y + 0.4f * u, bw, row.h - 0.8f * u}, "<", [this, i, ch, v, n] {
            ch.set(cues_[static_cast<std::size_t>(i)], (v + n - 1) % n);
            settingChanged(i);
          });
          button({row.x + row.w * 0.32f + bw + u, row.y + 0.4f * u, row.w * 0.68f - bw - u, row.h - 0.8f * u},
                 upper(ch.options[static_cast<std::size_t>(v)]), [this, i, ch, v, n] {
                   ch.set(cues_[static_cast<std::size_t>(i)], (v + 1) % n);
                   settingChanged(i);
                 });
        }});
        continue;
      }
      const deckboy::params::ParamRow pr = rw.num;
      items.push_back({1.0f, [this, i, pr](const SDL_FRect& row) {
        Cue& cc = cues_[static_cast<std::size_t>(i)];
        const deckboy::params::NumericParamSpec* spec = deckboy::params::numericParamSpec(pr.id, &cc);
        if (!spec) return;
        NumSpec n;
        n.label = upper(spec->label && *spec->label ? spec->label : pr.key);
        n.min = spec->lo;
        n.max = spec->hi;
        n.decimals = spec->integral ? 0 : spec->precision;
        n.step = spec->integral ? 1.0 : 0.0;   // fluid: a slider is not held to the desk's button step
        double now = 0;
        deckboy::params::readNumericParam(cc, pr.id, now);
        n.zero = std::clamp(0.0, n.min, n.max);
        n.reset = now;
        const deckboy::params::NumericParam id = pr.id;
        n.get = [this, i, id] {
          double v = 0;
          deckboy::params::readNumericParam(cues_[static_cast<std::size_t>(i)], id, v);
          return v;
        };
        n.set = [this, i, id](double v) {
          deckboy::params::writeNumericParam(cues_[static_cast<std::size_t>(i)], id, v);
          settingChanged(i);
        };
        n.lfo = [this, i, id]() -> deckboy::effects::ParamLfo* {
          if (i < 0 || i >= static_cast<int>(cues_.size())) return nullptr;
          return deckboy::params::paramLfoFor(cues_[static_cast<std::size_t>(i)], id);
        };
        numberRow(row, std::move(n));
      }});
    }
  }

#include "pocket_camera.ipp"

  // A button on the LCD: drawn, and registered for this frame's taps.
  // A button's label in its own type, or a size down when that would not fit
  // the button (a narrow screen, a long translation), before it is ever cut.
  TTF_Font* labelFont(const std::string& label, float room) const {
    if (!pixelSmall_ || !pixelTiny_) return pixelSmall_;
    int w = 0, h = 0;
    const std::string shown = deckboy::core::i18n::translate(label);
    deckboy::render::shaping::textSize(pixelSmall_, shown.c_str(), 0, &w, &h);
    return static_cast<float>(w) <= room ? pixelSmall_ : pixelTiny_;
  }

  void button(const SDL_FRect& b, const std::string& label, std::function<void()> fn, bool enabled = true,
              bool on = false, bool warn = false) {
    SDL_Renderer* r = renderer_;
    TTF_Font* const face = labelFont(label, b.w - 0.8f * unit_);
    // ON reads as lit: the button turns light with a heavy dark frame, the
    // opposite of its neighbours, rather than a shade that is hard to tell.
    if (on && enabled) {
      fillRound(r, kDeep, b, 0.8f * unit_);
      const float t = 0.5f * unit_;
      fillRound(r, kLight, {b.x + t, b.y + t, b.w - 2 * t, b.h - 2 * t}, 0.5f * unit_);
      text_.draw(face, label, kDeep, b, true);
    } else {
      const Ink fill = !enabled ? kMid : warn ? Ink {122, 46, 46} : kDeep;
      fillRound(r, fill, b, 0.8f * unit_);
      text_.draw(face, label, enabled ? kLight : kDark, b, true);
    }
    if (enabled) hits_.push_back({b, std::move(fn)});
  }

  // SET IN / SET OUT: the playhead's frame on the cue on air.
  void setInOut(bool in) {
    if (active_ < 0) return;
    Cue& c = cues_[static_cast<std::size_t>(active_)];
    if (!cueHasTimeline(c)) return;
    const double f = cueFrame(c);
    const double at = std::floor(engine_->position() / f + 1e-6) * f;
    if (in) {
      c.inPointSeconds = std::clamp(at, 0.0, cueOut(c) - f);
    } else {
      c.outPointSeconds = std::clamp(at, cueIn(c) + f, c.duration);
    }
    cueEdited(active_, true);
    notice_ = deckboy::core::i18n::format(in ? "IN {1}" : "OUT {1}", {timecode(at, c.fps)});
    noticeUntil_ = SDL_GetTicks() + 2000;
  }

  // ── SURF: THROWING THINGS IN (core/surf.hpp) ────────────────────────────
  //
  // Holding the picture while a Surf is on air puts THROW IN where the list
  // was: the beach things, then this list's pictures, videos and words. A chip
  // dragged onto the picture goes in where it is let go; a tap throws it in
  // anywhere. Same queue as the desk's, so the engine here takes it alike.
  bool liveIsSurf() const {
    return active_ >= 0 && active_ < static_cast<int>(cues_.size()) &&
           cues_[static_cast<std::size_t>(active_)].kind == CueKind::Pattern &&
           sourceTypeOf(cues_[static_cast<std::size_t>(active_)]) == "surf";
  }

  static bool surfCanThrow(const Cue& c) {
    return c.kind == CueKind::Image || c.kind == CueKind::Video || c.kind == CueKind::Text;
  }

  void drawSurfTray(const SDL_FRect& lcd) {
    SDL_Renderer* r = renderer_;
    const float u = unit_;
    trayChips_.clear();
    text_.draw(mono_, "THROW IN: drag onto the water", kDark, {lcd.x + 1.5f * u, lcd.y + 0.5f * u, lcd.w - 3 * u, 4.5f * u});
    const float gap = 0.8f * u, btnH = 5.2f * u;
    float y = lcd.y + 5.5f * u;
    // THE CHIPS SHARE THE ROOM ABOVE THE BUTTONS. The list panel is shorter
    // on a phone than on the desktop build, and three rows of 5.2 units ran
    // the last row into NEW BEACH / CLEAR / PLACE / LIST (430, S24 FE). Each
    // row is as tall as the room allows, up to 5.2; a very short screen puts
    // the things five across in two rows.
    const float buttonsTop = lcd.y + lcd.h - btnH - 0.5f * u;
    int throwable = 0;
    for (const Cue& c : cues_) if (surfCanThrow(c)) ++throwable;
    const float room = buttonsTop - gap - y;
    int cols = 4;   // five across cut "surprise" short, so only when it must
    int thingRows = 3;
    if ((room - gap * 2) / 3 < 3.6f * u) { cols = 5; thingRows = 2; }
    const int rows = thingRows + std::min(4, (throwable + 1) / 2);
    const float chipH = std::clamp((room - gap * static_cast<float>(rows - 1)) / static_cast<float>(rows), 3.2f * u, 5.2f * u);
    static const char* const kThings[] = {"duck", "ball", "chicken", "toaster", "melon",
                                          "cone", "bottle", "board", "critter", "surprise"};
    const float cw = (lcd.w - 2 * u - gap * static_cast<float>(cols - 1)) / static_cast<float>(cols);
    for (int i = 0; i < 10; ++i) {
      const SDL_FRect b {lcd.x + u + static_cast<float>(i % cols) * (cw + gap), y + static_cast<float>(i / cols) * (chipH + gap), cw, chipH};
      trayChips_.push_back({kThings[i], kThings[i], b});
    }
    y += static_cast<float>(thingRows) * (chipH + gap);
    const float half = (lcd.w - 2 * u - gap) / 2;
    int n = 0;
    for (const Cue& c : cues_) {
      if (!surfCanThrow(c)) continue;
      if (y + static_cast<float>(n / 2 + 1) * (chipH + gap) > buttonsTop) break;   // room for the buttons
      std::string label = c.kind == CueKind::Text ? c.textBody.substr(0, c.textBody.find('\n')) : c.name;
      if (label.find_first_not_of(' ') == std::string::npos) label = c.name;
      trayChips_.push_back({label, "cue:" + c.id, {lcd.x + u + (n % 2) * (half + gap), y + (n / 2) * (chipH + gap), half, chipH}});
      ++n;
    }
    for (std::size_t k = 0; k < trayChips_.size(); ++k) {
      if (static_cast<int>(k) == trayDrag_ && trayMoved_) continue;   // it is under the finger
      fillRound(r, kDeep, trayChips_[k].rect, 0.8f * u);
      text_.draw(pixelSmall_, trayChips_[k].label, kLight, trayChips_[k].rect, true);
    }
    // NEW BEACH gets two shares of the row, the other three one each.
    const float by = buttonsTop, bw = (lcd.w - 2 * u - gap * 3) / 5;
    button({lcd.x + u, by, 2 * bw, btnH}, "NEW BEACH", [this] { surfNewBeach(); });
    button({lcd.x + u + 2 * bw + gap, by, bw, btnH}, "CLEAR", [this] {
      deckboy::surf::pushDrop({std::string(), "#clear", -1.0f}, surfNow());
    });
    button({lcd.x + u + 3 * bw + 2 * gap, by, bw, btnH}, "PLACE", [this] {
      surfTray_ = false;
      if (active_ >= 0) { openSheet(active_); page_ = Page::Place; }
    });
    button({lcd.x + u + 4 * bw + 3 * gap, by, bw, btnH}, "LIST", [this] { surfTray_ = false; });
    // the chip in hand, over the picture
    if (trayDrag_ >= 0 && trayMoved_ && trayDrag_ < static_cast<int>(trayChips_.size())) {
      const SDL_FRect& c0 = trayChips_[static_cast<std::size_t>(trayDrag_)].rect;
      const SDL_FRect held {trayX_ - c0.w / 2, trayY_ - c0.h / 2, c0.w, c0.h};
      fillRound(r, inside(picRect_, trayX_, trayY_) ? kButtonLit : kDeep, held, 0.8f * u);
      text_.draw(pixelSmall_, trayChips_[static_cast<std::size_t>(trayDrag_)].label, kLight, held, true);
    }
  }

  static double surfNow() { return static_cast<double>(SDL_GetTicksNS()) / 1e9; }

  void finishTrayDrag() {
    const int k = trayDrag_;
    trayDrag_ = -1;
    if (k < 0 || k >= static_cast<int>(trayChips_.size())) return;
    const TrayChip chip = trayChips_[static_cast<std::size_t>(k)];
    if (trayMoved_ && inside(picRect_, trayX_, trayY_)) {
      const SDL_FRect fit = fitProgram(picRect_);
      surfThrow(chip.what, std::clamp((trayX_ - fit.x) / std::max(1.0f, fit.w), 0.0f, 1.0f), chip.label);
    } else if (!trayMoved_) {
      surfThrow(chip.what, -1.0f, chip.label);
    }
  }

  void surfNewBeach() {
    if (!liveIsSurf()) return;
    cues_[static_cast<std::size_t>(active_)].surf.seed = static_cast<std::uint32_t>(SDL_GetTicksNS() * 2654435761ull) | 1u;
    cueEdited(active_, false);
  }

  // A thing by name, or one of this list's cues ("cue:<id>"): its picture made once.
  void surfThrow(const std::string& what, float x01, const std::string& label) {
    notice_ = deckboy::core::i18n::format("Into the surf: {1}", {label});
    noticeUntil_ = SDL_GetTicks() + 1500;
    buzz("tap");
    if (what.rfind("cue:", 0) != 0 || deckboy::surf::hasPicture(what)) {
      deckboy::surf::pushDrop({std::string(), what, x01}, surfNow());
      return;
    }
    const std::string id = what.substr(4);
    const auto it = std::find_if(cues_.begin(), cues_.end(), [&](const Cue& c) { return c.id == id; });
    if (it == cues_.end()) return;
    if (it->kind == CueKind::Text) {
      std::string words = it->textBody.substr(0, it->textBody.find('\n'));
      if (words.find_first_not_of(' ') == std::string::npos) words = it->name;
      SDL_Surface* t = deckboy::render::shaping::renderText(mono_, words.c_str(), 0, SDL_Color {255, 255, 255, 255});
      SDL_Surface* rgba = t ? SDL_ConvertSurface(t, SDL_PIXELFORMAT_RGBA32) : nullptr;
      if (t) SDL_DestroySurface(t);
      if (!rgba) return;
      std::vector<std::uint8_t> px(static_cast<std::size_t>(rgba->w) * rgba->h * 4);
      for (int y = 0; y < rgba->h; ++y) {
        std::memcpy(px.data() + static_cast<std::size_t>(y) * rgba->w * 4,
                    static_cast<const std::uint8_t*>(rgba->pixels) + static_cast<std::size_t>(y) * rgba->pitch,
                    static_cast<std::size_t>(rgba->w) * 4);
      }
      auto pic = deckboy::surf::shrinkPicture(rgba->w, rgba->h, px);
      SDL_DestroySurface(rgba);
      if (!pic) return;
      deckboy::surf::registerPicture(what, pic);
      deckboy::surf::pushDrop({std::string(), what, x01}, surfNow());
      return;
    }
#if defined(DECKBOY_INPROC_DECODE)
    const std::string path = it->path;
    const double asked = surfNow();
    std::thread([what, path, x01, asked]() {
      int w = 0, h = 0;
      std::vector<std::uint8_t> rgba;
      if (!deckboy::libav::decodeImageRgba(path, w, h, rgba)) {
        SDL_Log("pocket: surf could not read a picture from %s", path.c_str());
        return;
      }
      auto pic = deckboy::surf::shrinkPicture(w, h, rgba);
      if (!pic) return;
      deckboy::surf::registerPicture(what, pic);
      deckboy::surf::pushDrop({std::string(), what, x01}, asked);
    }).detach();
#endif
  }

  // ── PLAYLISTS AND THE SONG (James 2026-11-25) ───────────────────────────
  //
  // "a way to make many playlists, and chain them together like a song". A
  // song is a list of playlists, each played to its end as many times as its
  // step says, then the next; LOOP SONG starts it again at the end. A playlist
  // ends when its last cue does (a cue set to NEXT), or when GO is pressed on
  // its last cue (one that holds waits for GO, as always). Moving on is a take
  // like any other, with the list's transition: the picture never drops to
  // black between parts. Saved in the show (Project::song), so a desk keeps it.
  std::string playlistName(int d) const {
    if (d < 0 || d >= static_cast<int>(show_.decks.size())) return "Pocket";
    const std::string& n = show_.decks[static_cast<std::size_t>(d)].name;
    return n.empty() ? "Playlist " + std::to_string(d + 1) : n;
  }

  void newPlaylist() {
    show_ = currentShow();   // keep what was done to this one
    Deck d;
    d.name = "Playlist " + std::to_string(show_.decks.size() + 1);
    show_.decks.push_back(d);
    takePlaylist(static_cast<int>(show_.decks.size()) - 1);
    confirmDeletePlaylist_ = false;
    notice_ = deckboy::core::i18n::format("New playlist: {1}", {d.name});
    noticeUntil_ = SDL_GetTicks() + 2500;
    autosaveList();
  }

  void beginPlaylistRename() {
    endHostEdit();
    renameIndex_ = kNamingPlaylist;
    renameText_ = playlistName(showDeck_);
    SDL_StartTextInput(window_);
  }

  void renamePlaylist(const std::string& name) {
    if (show_.decks.empty()) show_.decks.resize(1);
    show_.decks[static_cast<std::size_t>(std::clamp(showDeck_, 0, static_cast<int>(show_.decks.size()) - 1))].name = name;
    autosaveList();
  }

  // The playlist on show goes; a song step on it goes, the later ones follow.
  void deletePlaylist() {
    confirmDeletePlaylist_ = false;
    if (show_.decks.size() < 2) return;
    const int gone = showDeck_;
    show_ = currentShow();
    show_.decks.erase(show_.decks.begin() + gone);
    std::vector<Project::SongStep> kept;
    for (const auto& st : show_.song) {
      if (st.playlist == gone) continue;
      kept.push_back({st.playlist > gone ? st.playlist - 1 : st.playlist, st.repeats});
    }
    show_.song.swap(kept);
    if (songPlaying_) stopSong(false);
    takePlaylist(std::max(0, gone - 1));
    notice_ = "Playlist deleted";
    noticeUntil_ = SDL_GetTicks() + 2500;
    autosaveList();
  }

  void songSteps() {   // steps naming a playlist that is not there are dropped
    const int n = static_cast<int>(show_.decks.size());
    show_.song.erase(std::remove_if(show_.song.begin(), show_.song.end(),
                                    [n](const Project::SongStep& st) { return st.playlist < 0 || st.playlist >= n; }),
                     show_.song.end());
  }

  // Into a step's playlist, from its first cue, with the list's transition.
  void songEnterStep() {
    const Project::SongStep st = show_.song[static_cast<std::size_t>(songAt_)];
    if (st.pattern >= 0) {   // a pattern row: one round of it, on the bar
      if (st.playlist != showDeck_) {
        show_ = currentShow();
        takePlaylist(st.playlist, true);
      }
      patSlot_ = std::clamp(st.pattern, 0, deckboy::sampler::kPatterns - 1);
      // a repeat follows on from the round before, on its beat; a new row waits for the bar
      const double start = songRoundEnd_ > 0 && std::fabs(beat_ - songRoundEnd_) < 1.0
                             ? songRoundEnd_ : deckboy::sampler::landingBeat(beat_, deckboy::sampler::kBeatsPerBar);
      patStart_ = start;
      patPlaying_ = true;
      recording_ = false;
      songRoundEnd_ = start + editPattern().beats();
      notice_ = deckboy::core::i18n::format("Song {1}/{2}: {3}, pattern {4}",
                                            {std::to_string(songAt_ + 1), std::to_string(show_.song.size()),
                                             playlistName(st.playlist), std::to_string(patSlot_ + 1)});
      noticeUntil_ = SDL_GetTicks() + 2500;
      return;
    }
    if (songRoundEnd_ > 0) {   // from a pattern row to a playlist: the pattern stops
      patPlaying_ = false;
      songRoundEnd_ = 0;
    }
    if (st.playlist != showDeck_) {
      show_ = currentShow();
      takePlaylist(st.playlist, true);
    }
    if (cues_.empty()) return;
    notice_ = st.repeats > 1
                ? deckboy::core::i18n::format("Song {1}/{2}: {3} ({4} of {5})", {std::to_string(songAt_ + 1), std::to_string(show_.song.size()),
                                                             playlistName(st.playlist), std::to_string(songRepeat_ + 1), std::to_string(st.repeats)})
                : deckboy::core::i18n::format("Song {1}/{2}: {3}", {std::to_string(songAt_ + 1), std::to_string(show_.song.size()), playlistName(st.playlist)});
    noticeUntil_ = SDL_GetTicks() + 2500;
    if (const int first = playableFrom(0); first >= 0) takeInOrder(first);
  }

  void playSong() {
    songSteps();
    if (show_.song.empty()) {
      notice_ = "The song is empty: ADD THIS PLAYLIST first";
      noticeUntil_ = SDL_GetTicks() + 2500;
      return;
    }
    if (followLocked()) return;
    songPlaying_ = true;
    songAt_ = 0;
    songRepeat_ = 0;
    menuOpen_ = false;
    buzz("go");
    songEnterStep();
  }

  void stopSong(bool say = true) {
    songPlaying_ = false;
    if (songRoundEnd_ > 0) {   // a pattern the song was playing stops with it
      patPlaying_ = false;
      songRoundEnd_ = 0;
    }
    if (say) {
      notice_ = "Song stopped. What is on air stays.";
      noticeUntil_ = SDL_GetTicks() + 2000;
    }
  }

  // The playlist ran out: again, the next step, the top (LOOP SONG), or the end.
  // False when no song is playing, so the caller does what it always did.
  bool songAdvance() {
    if (!songPlaying_) return false;
    songSteps();
    if (show_.song.empty()) { stopSong(false); return false; }
    songAt_ = std::clamp(songAt_, 0, static_cast<int>(show_.song.size()) - 1);
    if (++songRepeat_ < show_.song[static_cast<std::size_t>(songAt_)].repeats) {
      songEnterStep();
      return true;
    }
    songRepeat_ = 0;
    if (++songAt_ >= static_cast<int>(show_.song.size())) {
      if (!show_.songLoops) {
        songPlaying_ = false;
        songAt_ = 0;
        notice_ = "End of the song";
        noticeUntil_ = SDL_GetTicks() + 2500;
        buzz("end");
        return true;
      }
      songAt_ = 0;
    }
    songEnterStep();
    return true;
  }

  // ── THE SAMPLER (core/sampler.hpp; the board James approved 2026-12-05) ──
  //
  // The playlist as 16 pads to a bank (A-D). A tap lands on the next beat
  // (or bar, or at once) and takes that cue with a CUT. ONE plays it once,
  // then what was on air before comes back; LOOP loops it until it is tapped
  // again; HOLD plays it while the finger stays. A PATTERN (16 to a playlist)
  // is 1, 2, 4 or 8 bars of beats, each a cue or a rest; REC keeps the taps,
  // snapped to the nearest beat, while it loops; a box on the grid takes a
  // pad. The SONG's pattern rows play a pattern on the bar, round by round.

  deckboy::sampler::DeckSampler& deckSampler() {
    if (show_.decks.empty()) show_.decks.resize(1);
    const int d = std::clamp(showDeck_, 0, static_cast<int>(show_.decks.size()) - 1);
    return show_.decks[static_cast<std::size_t>(d)].sampler;
  }

  deckboy::sampler::Pattern& editPattern() {
    auto& p = deckSampler().patterns[static_cast<std::size_t>(std::clamp(patSlot_, 0, deckboy::sampler::kPatterns - 1))];
    p.fit();
    return p;
  }

  int cueIndexById(const std::string& id) const {
    for (std::size_t i = 0; i < cues_.size(); ++i) if (cues_[i].id == id) return static_cast<int>(i);
    return -1;
  }

  // THE BEAT: the show's tempo (vj_bpm, the desk's), or Link's beat when the
  // show has Link on. Published as the LFO clock, so a beat-synced
  // oscillator and the pads keep one time.
  void serviceBeatClock() {
    const double now = static_cast<double>(SDL_GetTicksNS()) / 1e9;
    const double dt = lastClockAt_ > 0 ? std::clamp(now - lastClockAt_, 0.0, 0.25) : 0.0;
    lastClockAt_ = now;
    prevBeat_ = beat_;
    bool linked = false;
    if (show_.vjLinkEnabled && deckboy::LinkSession::available()) {
      if (!link_) link_ = std::make_unique<deckboy::LinkSession>();
      if (!link_->enabled()) link_->setEnabled(true, show_.vjTempoBpm);
      double b = 0;
      if (link_->beatsNow(deckboy::sampler::kBeatsPerBar, b)) {
        beat_ = b;
        show_.vjTempoBpm = std::clamp(link_->tempo(), 20.0, 300.0);
        linked = true;
      }
    } else if (link_ && link_->enabled()) {
      link_->setEnabled(false, show_.vjTempoBpm);
    }
    if (!linked) beat_ += dt * std::clamp(show_.vjTempoBpm, 20.0, 300.0) / 60.0;
    if (beat_ < prevBeat_ || beat_ - prevBeat_ > 16) prevBeat_ = beat_;   // Link jumped: fire nothing for the jump
    deckboy::effects::publishLfoClock(now, beat_, engine_->programAudioLevel01());
  }

  void setTempo(double bpm) {
    show_.vjTempoBpm = std::clamp(bpm, 20.0, 300.0);
    if (link_ && link_->enabled()) link_->proposeTempo(show_.vjTempoBpm);
    autosaveList();
  }

  // TAP: the tempo from the last taps (two or more within two seconds of
  // each other), and the tap is a beat.
  void tapTempo() {
    const double t = static_cast<double>(SDL_GetTicksNS()) / 1e9;
    if (!taps_.empty() && t - taps_.back() > 2.0) taps_.clear();
    taps_.push_back(t);
    if (taps_.size() > 6) taps_.erase(taps_.begin());
    if (taps_.size() < 2) return;
    const double each = (taps_.back() - taps_.front()) / static_cast<double>(taps_.size() - 1);
    if (each <= 0) return;
    setTempo(60.0 / each);
    beat_ = std::round(beat_);
    prevBeat_ = beat_;
  }

  std::string samplerStatus() const {
    const auto& ds = const_cast<Pocket*>(this)->deckSampler();
    const auto& pat = ds.patterns[static_cast<std::size_t>(std::clamp(patSlot_, 0, deckboy::sampler::kPatterns - 1))];
    char b[320];
    std::snprintf(b, sizeof b,
                  "on=%d bank=%c bpm=%.2f beat=%.3f quantise=%d pattern=%d bars=%d playing=%d rec=%d active=%d loop=%d return=%d held=%d pending=%zu steps=%s",
                  samplerOn_ ? 1 : 0, 'A' + bank_, show_.vjTempoBpm, beat_, quantise_, patSlot_ + 1, pat.bars,
                  patPlaying_ ? 1 : 0, recording_ ? 1 : 0, active_ + 1, loopPad_ + 1, returnTo_ + 1, heldPad_ + 1,
                  pending_.size(), deckboy::sampler::encodeSteps(pat).c_str());
    return b;
  }

  void setPadMode(int i, deckboy::sampler::PadMode m) {
    if (i < 0 || i >= static_cast<int>(cues_.size())) return;
    auto& modes = deckSampler().modes;
    if (m == deckboy::sampler::PadMode::One) modes.erase(cues_[static_cast<std::size_t>(i)].id);
    else modes[cues_[static_cast<std::size_t>(i)].id] = m;
    autosaveList();
  }

  void padPressed(int i) {
    if (i < 0 || i >= static_cast<int>(cues_.size())) return;
    const std::string& id = cues_[static_cast<std::size_t>(i)].id;
    if (padModeEdit_) {
      setPadMode(i, deckboy::sampler::nextPadMode(deckSampler().modeFor(id)));
      return;
    }
    if (gridStep_ >= 0) {   // a grid box was waiting for its pad
      auto& pat = editPattern();
      if (gridStep_ < pat.beats()) pat.steps[static_cast<std::size_t>(gridStep_)] = id;
      gridStep_ = -1;
      samplerView_ = 1;
      autosaveList();
      return;
    }
    if (recording_ && patPlaying_) {
      auto& pat = editPattern();
      pat.steps[static_cast<std::size_t>(deckboy::sampler::recordStep(pat, patStart_, beat_))] = id;
    }
    const auto mode = deckSampler().modeFor(id);
    if (mode == deckboy::sampler::PadMode::Hold) heldPad_ = i;
    const double at = deckboy::sampler::landingBeat(beat_, quantise_);
    // a LOOP pad on air, tapped again: it stops on the beat
    if (mode == deckboy::sampler::PadMode::Loop && loopPad_ == i && active_ == i) {
      pending_.push_back({-2, at});
      return;
    }
    pending_.push_back({i, at});
  }

  void padReleased() {
    const int was = heldPad_;
    heldPad_ = -1;
    if (was < 0) return;
    // let go before its beat came: it never plays
    pending_.erase(std::remove_if(pending_.begin(), pending_.end(), [was](const PendingPad& p) { return p.cue == was; }),
                   pending_.end());
    if (active_ != was || !samplerActive_) return;
    if (returnTo_ >= 0 && returnTo_ < static_cast<int>(cues_.size())) samplerTake(returnTo_);
    else samplerStop();
  }

  void samplerTake(int i) {
    if (i < 0 || i >= static_cast<int>(cues_.size())) return;
    const auto mode = deckSampler().modeFor(cues_[static_cast<std::size_t>(i)].id);
    if (mode == deckboy::sampler::PadMode::Loop) {
      loopPad_ = i;
      returnTo_ = -1;
    } else if (loopPad_ >= 0 && active_ == loopPad_) {
      returnTo_ = loopPad_;   // a ONE or HOLD over a loop: the loop comes back
    }
    samplerCutTake_ = true;
    samplerLoopTake_ = mode == deckboy::sampler::PadMode::Loop;
    doTake(i);
    samplerCutTake_ = samplerLoopTake_ = false;
    samplerTookBeat_ = beat_;
    black_ = false;
  }

  void samplerStop() {
    engine_->clear();
    active_ = -1; cancelWaiting();
    loopPad_ = -1;
    returnTo_ = -1;
    samplerActive_ = false;
  }

  void selectPattern(int slot) {
    if (slot == patSlot_) return;
    if (recording_) recording_ = false;
    patSlot_ = std::clamp(slot, 0, deckboy::sampler::kPatterns - 1);
    gridStep_ = -1;
  }
  void playPattern() {
    if (patPlaying_) return;
    patStart_ = deckboy::sampler::landingBeat(beat_, deckboy::sampler::kBeatsPerBar);
    patPlaying_ = true;
  }
  void stopPattern() {
    patPlaying_ = false;
    if (recording_) { recording_ = false; autosaveList(); }
  }
  void toggleRecord() {
    if (recording_) {
      recording_ = false;
      autosaveList();
      return;
    }
    patUndo_ = editPattern();
    recording_ = true;
    playPattern();
  }
  void clearPattern() {
    patUndo_ = editPattern();
    for (auto& st : editPattern().steps) st.clear();
    autosaveList();
  }
  void undoPattern() {
    editPattern() = patUndo_;
    editPattern().fit();
    autosaveList();
  }
  void setBars(int bars) {
    patUndo_ = editPattern();
    auto& pat = editPattern();
    pat.bars = bars;
    pat.fit();
    autosaveList();
  }

  void serviceSampler() {
    if (!engine_) return;
    const auto crossed = deckboy::sampler::beatsCrossed(prevBeat_, beat_);
    // taps whose beat has come
    for (std::size_t k = 0; k < pending_.size();) {
      if (pending_[k].at > beat_ + 1e-6) { ++k; continue; }
      const int cue = pending_[k].cue;
      pending_.erase(pending_.begin() + static_cast<std::ptrdiff_t>(k));
      if (cue == -2) samplerStop();
      else samplerTake(cue);
    }
    // the pattern's beats
    if (patPlaying_) {
      for (const long long b : crossed) {
        const double at = static_cast<double>(b);
        if (at < patStart_ - 1e-6) continue;
        auto& pat = editPattern();
        const std::string& id = pat.steps[static_cast<std::size_t>(deckboy::sampler::stepAt(pat, patStart_, at))];
        if (id.empty()) continue;
        const int i = cueIndexById(id);
        if (i < 0) continue;   // a cue that has gone is a rest
        if (i == active_ && samplerTookBeat_ > at - 0.5) continue;   // a live tap already took it on this beat
        samplerTake(i);
      }
      // a song's pattern row: its round is over
      if (songPlaying_ && songRoundEnd_ > 0 && beat_ >= songRoundEnd_ - 1e-9) {
        if (!songAdvance() || !songPlaying_) {
          patPlaying_ = false;
          songRoundEnd_ = 0;
        }
      }
    }
    // a ONE pad has played: what it covered comes back
    // (playedToEnd: true for a cue that holds at its end too, and not the
    // transport's end signal, which reachedEnd() would use up)
    if (samplerActive_ && active_ >= 0 && active_ != loopPad_ && active_ != heldPad_ && engine_->playedToEnd() &&
        returnTo_ >= 0 && returnTo_ < static_cast<int>(cues_.size()) && returnTo_ != active_) {
      samplerTake(returnTo_);
    }
  }

  void drawSampler() {
    SDL_Renderer* r = renderer_;
    const float u = unit_;
    if (!shellFace()) fillRound(r, kBezel, list_, 3 * u);
    const SDL_FRect lcd {list_.x + 2.5f * u, list_.y + 2.5f * u, list_.w - 5 * u, list_.h - 5 * u};
    fillRect(r, kLight, lcd);
    listLcd_ = lcd;
    SDL_SetRenderClipRect(r, nullptr);
    const float x = lcd.x + u, w = lcd.w - 2 * u;
    float y = lcd.y + u;
    const float rowH = 5 * u;
    const float q = (w - 3 * u) / 4;
    // PADS | PATTERN | BPM | TAP
    button({x, y, q, rowH}, "PADS", [this] { samplerView_ = 0; }, true, samplerView_ == 0);
    button({x + q + u, y, q, rowH}, "PATTERN", [this] { samplerView_ = 1; gridStep_ = -1; }, true, samplerView_ == 1);
    {
      char bpm[32];
      std::snprintf(bpm, sizeof bpm, "%.0f", show_.vjTempoBpm);
      text_.draw(mono_, deckboy::core::i18n::format("BPM {1}", {bpm}), kDeep, {x + 2 * (q + u), y, q, rowH}, true);
    }
    button({x + 3 * (q + u), y, q, rowH}, "TAP", [this] { tapTempo(); });
    y += rowH + u;
    // the bar: four lamps, the beat lit
    {
      const int inBar = static_cast<int>(std::floor(beat_)) % deckboy::sampler::kBeatsPerBar;
      const float lw = (w - 3 * u) / 4;
      for (int k = 0; k < deckboy::sampler::kBeatsPerBar; ++k) {
        fillRound(r, k == ((inBar + 4) % 4) ? kDeep : kMid, {x + static_cast<float>(k) * (lw + u), y, lw, 1.2f * u}, 0.4f * u);
      }
      y += 2.2f * u;
    }
    const float bottomH = rowH;
    const float areaH = lcd.y + lcd.h - u - bottomH - u - y;
    if (samplerView_ == 1) drawPatternView(x, y, w, areaH);
    else drawPads(x, y, w, areaH);
    // the bottom row
    const float by = lcd.y + lcd.h - u - bottomH;
    if (samplerView_ == 0) {
      const float c = (w - 6 * u) / 7;
      for (int b = 0; b < deckboy::sampler::kBanks; ++b) {
        const std::string label(1, static_cast<char>('A' + b));
        button({x + static_cast<float>(b) * (c + u), by, c, bottomH}, label, [this, b] { bank_ = b; }, true, bank_ == b);
      }
      button({x + 4 * (c + u), by, c, bottomH}, "MODE", [this] { padModeEdit_ = !padModeEdit_; }, true, padModeEdit_);
      if (gridStep_ >= 0) {
        button({x + 5 * (c + u), by, 2 * c + u, bottomH}, "REST", [this] {
          auto& pat = editPattern();
          if (gridStep_ < pat.beats()) pat.steps[static_cast<std::size_t>(gridStep_)].clear();
          gridStep_ = -1;
          samplerView_ = 1;
          autosaveList();
        });
      } else {
        button({x + 5 * (c + u), by, 2 * c + u, bottomH}, "REC", [this] { toggleRecord(); }, true, false, recording_);
      }
    } else {
      const float c = (w - 3 * u) / 4;
      button({x, by, c, bottomH}, patPlaying_ ? "STOP" : "PLAY", [this] { if (patPlaying_) stopPattern(); else playPattern(); }, true, patPlaying_);
      button({x + c + u, by, c, bottomH}, "REC", [this] { toggleRecord(); }, true, false, recording_);
      button({x + 2 * (c + u), by, c, bottomH}, "CLEAR", [this] { clearPattern(); });
      button({x + 3 * (c + u), by, c, bottomH}, "UNDO", [this] { undoPattern(); });
    }
  }

  void drawPads(float x, float y, float w, float h) {
    SDL_Renderer* r = renderer_;
    const float u = unit_;
    if (gridStep_ >= 0) {   // a grid box is waiting: say so above the pads
      text_.draw(mono_, deckboy::core::i18n::format("Pick a pad for beat {1}, or REST", {std::to_string(gridStep_ + 1)}),
                 kDeep, {x, y, w, 4 * u});
      y += 4.5f * u;
      h -= 4.5f * u;
    }
    const float g = 0.8f * u;
    const float pw = (w - 3 * g) / 4, ph = (h - 3 * g) / 4;
    const bool blink = (SDL_GetTicks() / 160) % 2 == 0;
    for (int k = 0; k < deckboy::sampler::kPadsPerBank; ++k) {
      const int i = bank_ * deckboy::sampler::kPadsPerBank + k;
      const SDL_FRect b {x + static_cast<float>(k % 4) * (pw + g), y + static_cast<float>(k / 4) * (ph + g), pw, ph};
      if (i >= static_cast<int>(cues_.size())) {
        fillRound(r, kMid, b, 0.6f * u);
        continue;
      }
      const Cue& c = cues_[static_cast<std::size_t>(i)];
      const bool waiting = std::any_of(pending_.begin(), pending_.end(), [i](const PendingPad& p) { return p.cue == i; });
      const bool lit = (i == active_ && !black_) || (waiting && blink);
      fillRound(r, kDeep, b, 0.6f * u);
      if (!lit) fillRound(r, kMid, {b.x + 0.3f * u, b.y + 0.3f * u, b.w - 0.6f * u, b.h - 0.6f * u}, 0.4f * u);
      const Ink ink = lit ? kLight : kDeep;
      // two lines: the number and the mode along the top, the name below
      const float lh = std::min(4.0f * u, (b.h - 0.6f * u) / 2);
      const float inner = b.w - 1.2f * u;
      text_.drawName(mono_, std::to_string(i + 1), ink, {b.x + 0.6f * u, b.y + 0.3f * u, inner * 0.35f, lh});
      text_.draw(mono_, deckboy::sampler::padModeLabel(deckSampler().modeFor(c.id)), ink,
                 {b.x + 0.6f * u + inner * 0.35f, b.y + 0.3f * u, inner * 0.65f, lh}, true);
      text_.drawName(mono_, c.name, ink, {b.x + 0.6f * u, b.y + b.h - lh - 0.3f * u, inner, lh});
      hits_.push_back({b, [this, i] { padPressed(i); }});
    }
  }

  void drawPatternView(float x, float y, float w, float h) {
    SDL_Renderer* r = renderer_;
    const float u = unit_;
    const float rowH = 5 * u;
    // < PATTERN 03 >   1 2 4 8
    const float aw = 5 * u;
    button({x, y, aw, rowH}, "<", [this] { selectPattern((patSlot_ + deckboy::sampler::kPatterns - 1) % deckboy::sampler::kPatterns); });
    {
      char slot[8];
      std::snprintf(slot, sizeof slot, "%02d", patSlot_ + 1);
      text_.draw(mono_, deckboy::core::i18n::format("PATTERN {1}", {slot}), kDeep, {x + aw + u, y, w * 0.45f - aw - u, rowH}, true);
    }
    button({x + w * 0.45f, y, aw, rowH}, ">", [this] { selectPattern((patSlot_ + 1) % deckboy::sampler::kPatterns); });
    {
      const float bx = x + w * 0.45f + aw + u, bw = (x + w - bx - 3 * u) / 4;
      const int choices[] = {1, 2, 4, 8};
      for (int k = 0; k < 4; ++k) {
        const int bars = choices[k];
        button({bx + static_cast<float>(k) * (bw + u), y, bw, rowH}, std::to_string(bars), [this, bars] { setBars(bars); },
               true, editPattern().bars == bars);
      }
    }
    y += rowH + u;
    text_.draw(mono_, editPattern().bars == 1 ? std::string("1 BAR")
                                               : deckboy::core::i18n::format("{1} BARS", {std::to_string(editPattern().bars)}),
               kDark, {x, y, w, 4 * u});
    y += 4.5f * u;
    h -= rowH + u + 4.5f * u;
    // the beats: 8 to a row, each the pad it takes or a rest
    auto& pat = editPattern();
    const int n = pat.beats();
    const int rows = (n + 7) / 8;
    const float g = 0.6f * u;
    const float bw = (w - 7 * g) / 8;
    const float bh = std::min(6 * u, (h - static_cast<float>(rows - 1) * g) / static_cast<float>(std::max(1, rows)));
    const int now = patPlaying_ ? deckboy::sampler::stepAt(pat, patStart_, beat_) : -1;
    for (int k = 0; k < n; ++k) {
      const SDL_FRect b {x + static_cast<float>(k % 8) * (bw + g), y + static_cast<float>(k / 8) * (bh + g), bw, bh};
      const std::string& id = pat.steps[static_cast<std::size_t>(k)];
      const int pad = id.empty() ? -1 : cueIndexById(id);
      const bool here = k == now && beat_ >= patStart_;
      // a pad's beat dark, a rest light, the beat playing now framed and grey
      fillRound(r, kDeep, b, 0.4f * u);
      const SDL_FRect in {b.x + 0.5f * u, b.y + 0.5f * u, b.w - 1.0f * u, b.h - 1.0f * u};
      if (here) fillRound(r, kMid, in, 0.3f * u);
      else if (pad < 0 && k != gridStep_) fillRound(r, kLight, {b.x + 0.25f * u, b.y + 0.25f * u, b.w - 0.5f * u, b.h - 0.5f * u}, 0.3f * u);
      if (k % 4 == 0) fillRect(r, kDeep, {b.x, b.y, 0.5f * u, b.h});   // a bar begins
      const Ink ink = here ? kDeep : (pad >= 0 || k == gridStep_) ? kLight : kDeep;
      text_.drawName(mono_, pad >= 0 ? std::to_string(pad + 1) : std::string("."), ink, b, true);
      hits_.push_back({b, [this, k] {
        gridStep_ = k;
        samplerView_ = 0;
      }});
    }
  }


  void drawSongPage(float lx, float lw, float& y) {
    const float u = unit_;
    songSteps();
    const float bottom = sheetRect_.y + sheetRect_.h - 12 * u;   // room left above < SHOW / CLOSE
    if (show_.song.empty()) {
      // One sentence, translated whole and then wrapped (fragments cannot be translated).
      const std::string hint = deckboy::core::i18n::translate(
          "Playlists in the order they play. Each plays to its end, as many times as you set, then the next.");
      std::string row;
      std::istringstream words(hint);
      for (std::string word; words >> word;) {
        const std::string tryRow = row.empty() ? word : row + " " + word;
        int w = 0;
        if (!row.empty() && deckboy::render::shaping::textSize(mono_, tryRow.c_str(), 0, &w, nullptr) && static_cast<float>(w) > lw) {
          text_.drawName(mono_, row, kDark, {lx, y, lw, 4.5f * u});
          y += 5 * u;
          row = word;
        } else {
          row = tryRow;
        }
      }
      if (!row.empty()) {
        text_.drawName(mono_, row, kDark, {lx, y, lw, 4.5f * u});
        y += 5 * u;
      }
      y += 1.5f * u;
    }
    const float bw = 7 * u;
    for (std::size_t i = 0; i < show_.song.size(); ++i) {
      if (y + 6 * u > bottom - 22 * u) {
        text_.draw(mono_, "... and " + std::to_string(show_.song.size() - i) + " more", kDark, {lx, y, lw, 4.5f * u});
        y += 6 * u;
        break;
      }
      Project::SongStep& st = show_.song[i];
      const bool now = songPlaying_ && static_cast<int>(i) == songAt_;
      const SDL_FRect nameRect {lx, y, lw - 3 * bw - 4 * u - 8 * u, 6 * u};
      if (now) fillRect(renderer_, kDeep, nameRect);
      // read from the left, as a list does (the count beside it is centred in its own cell)
      const std::string rowName = st.pattern >= 0
                                    ? std::to_string(i + 1) + " " + playlistName(st.playlist) + "  " +
                                      deckboy::core::i18n::format("Pattern {1}", {std::to_string(st.pattern + 1)})
                                    : std::to_string(i + 1) + " " + playlistName(st.playlist);
      text_.drawName(mono_, rowName, now ? kLight : kDeep, {nameRect.x + u, nameRect.y, nameRect.w - 2 * u, nameRect.h});
      text_.draw(mono_, "x" + std::to_string(st.repeats), kDeep, {nameRect.x + nameRect.w + u, y, 8 * u, 6 * u}, true);
      const float bx = lx + lw - 3 * bw - 2 * u;
      button({bx, y, bw, 6 * u}, "-", [this, i] { show_.song[i].repeats = std::max(1, show_.song[i].repeats - 1); autosaveList(); });
      button({bx + bw + u, y, bw, 6 * u}, "+", [this, i] { show_.song[i].repeats = std::min(99, show_.song[i].repeats + 1); autosaveList(); });
      button({bx + 2 * (bw + u), y, bw, 6 * u}, "X", [this, i] {
        show_.song.erase(show_.song.begin() + static_cast<std::ptrdiff_t>(i));
        if (songAt_ >= static_cast<int>(show_.song.size())) songAt_ = 0;
        if (show_.song.empty() && songPlaying_) stopSong(false);
        autosaveList();
      });
      y += 7 * u;
    }
    y += u;
    button({lx, y, lw, 6 * u}, "ADD THIS PLAYLIST: " + playlistName(showDeck_), [this] {
      if (show_.song.size() < 99) show_.song.push_back({showDeck_, 1});
      autosaveList();
    });
    y += 7.5f * u;
    button({lx, y, lw, 6 * u}, deckboy::core::i18n::format("ADD PATTERN {1}", {std::to_string(patSlot_ + 1)}), [this] {
      if (show_.song.size() < 99) show_.song.push_back({showDeck_, 1, patSlot_});
      autosaveList();
    });
    y += 7.5f * u;
    const float hw = (lw - u) / 2;
    button({lx, y, hw, 7 * u}, show_.songLoops ? "LOOP SONG: ON" : "LOOP SONG: OFF",
           [this] { show_.songLoops = !show_.songLoops; autosaveList(); }, true, show_.songLoops);
    button({lx + hw + u, y, hw, 7 * u}, songPlaying_ ? "STOP SONG" : "PLAY SONG",
           [this] { if (songPlaying_) stopSong(); else playSong(); }, !show_.song.empty() || songPlaying_, songPlaying_);
    y += 8.5f * u;
  }

  // After any edit: the cue on air takes it now (trim without a restart).
  void cueEdited(int i, bool trim) {
    if (i != active_ || i < 0) return;
    const Cue& c = cues_[static_cast<std::size_t>(i)];
    engine_->syncActiveCueSnapshot(forEngine(c));
    if (trim) engine_->applyActiveCueTrimEdit(forEngine(c));
  }

  // A cue set to NEXT takes what is selected when it ends (the next cue, or
  // what the queue, the shuffle or the loop chose) -- unless STOP AFTER THIS
  // was asked for, or the list has run out. Handled once per take.
  void followEnd() {
    if (active_ < 0 || endHandled_) return;
    if (samplerActive_ || patPlaying_) return;   // the sampler says what comes next
    const Cue& c = cues_[static_cast<std::size_t>(active_)];
    const bool follows = c.continueMode == CueContinueMode::AutoFollow;   // a desk show's continue, from end
    if ((endModeOf(c) != EndMode::Next && !follows && !cueAdvancesWhenLoopEnds(c)) || !engine_->reachedEnd()) return;
    endHandled_ = true;
    if (endAfter_) {
      endAfter_ = false;
      notice_ = "Stopped after that cue, as asked";
      noticeUntil_ = SDL_GetTicks() + 2500;
      return;
    }
    // A desk show's end action GOTO: the cue it names and no other, as on the
    // desk. When the show has no such cue the picture holds, and says why.
    if (cueGoesToTargetAtEnd(c)) {
      const std::optional<int> to = cueIndexForToken(cues_, c.gotoTarget);
      if (!to) {
        const std::string target = deckboy::core::utils::trim(c.gotoTarget);
        notice_ = target.empty() ? std::string("goto: no target set, so the playlist stopped here")
          : deckboy::core::i18n::format("goto: no cue \"{1}\", so the playlist stopped here", {target});
        noticeUntil_ = SDL_GetTicks() + 4000;
        return;
      }
      const int found = playableFrom(*to);
      if (found >= 0) goOnTo(found, follows ? c.postWaitSeconds : 0.0);
      return;
    }
    if (listEnded_ && selected_ == active_) {   // the end of the list: the song goes on, or hold here
      songAdvance();
      return;
    }
    const int next = playableFrom(selected_);
    if (next >= 0) goOnTo(next, follows ? c.postWaitSeconds : 0.0);
  }

  // -- A desk show's running order: disarmed cues, waits and continue --
  //
  // The desk's rules (MANUAL 9a), read from the same fields. A disarmed cue
  // stays in the list, does nothing and is stepped over; so is a heading. A
  // PRE-WAIT holds a cue back after GO; a CONTINUE takes the next one by
  // itself, a POST-WAIT after this one starts or ends. Pocket makes no such
  // cue itself, so its own lists play as they did.

  bool playsInOrder(int i) const {
    if (i < 0 || i >= static_cast<int>(cues_.size())) return false;
    const Cue& c = cues_[static_cast<std::size_t>(i)];
    return c.armed && !cueIsSeparator(c);
  }

  // The first cue that plays from `i` on, that one included; -1 for none.
  int playableFrom(int i) const {
    const int n = static_cast<int>(cues_.size());
    for (int k = 0; k < n && i >= 0; ++k, ++i) {
      if (i >= n) {
        if (!loopList_ || songPlaying_) return -1;
        i = 0;
      }
      if (playsInOrder(i)) return i;
    }
    return -1;
  }

  // One take waiting for its time, as on the desk: a new GO, BACK or stop
  // takes its place.
  struct WaitingTake {
    std::string id;          // empty: nothing waits
    Uint64 dueMs = 0;
    bool preWait = false;    // its own pre-wait: it is due, so do not wait again
  };
  WaitingTake waiting_;

  void cancelWaiting() { waiting_ = {}; }

  void waitFor(int i, double seconds, bool preWait) {
    const Cue& c = cues_[static_cast<std::size_t>(i)];
    waiting_ = {c.id, SDL_GetTicks() + static_cast<Uint64>(std::max(0.0, seconds) * 1000.0), preWait};
    if (seconds < 0.05) return;
    char s[16];
    std::snprintf(s, sizeof(s), "%.1f", seconds);
    notice_ = deckboy::core::i18n::format("{1} starts in {2} s", {c.name, s});
    noticeUntil_ = waiting_.dueMs;
  }

  // The cue `i`, next in the running order, after `seconds`.
  void goOnTo(int i, double seconds) {
    if (seconds > 0.0) { waitFor(i, seconds, false); return; }
    takeInOrder(i);
  }

  // A take from the list, GO's or the order's own.
  void takeInOrder(int i) {
    cancelWaiting();
    if (i < 0 || i >= static_cast<int>(cues_.size())) return;
    const Cue& c = cues_[static_cast<std::size_t>(i)];
    if (!playsInOrder(i)) {
      notice_ = deckboy::core::i18n::format("{1} is disarmed", {c.name});
      noticeUntil_ = SDL_GetTicks() + 2500;
      return;
    }
    if (c.preWaitSeconds > 0.0) {
      waitFor(i, c.preWaitSeconds, true);
      advanceFrom(i);
      return;
    }
    startInOrder(i);
  }

  void startInOrder(int i) {
    cancelWaiting();
    const Cue c = cues_[static_cast<std::size_t>(i)];
    // A memo, a WAIT, a MIDI cue: what is on air stays, as on the desk. (What
    // such a cue does is the desk's: Pocket has no MIDI, DMX or fades.)
    if (!cueKindNeverOnAir(c.kind)) take(i);
    advanceFrom(i);
    if (c.continueMode != CueContinueMode::AutoContinue || endAfter_) return;
    int next = listEnded_ ? -1 : selected_;
    if (!deckboy::core::utils::trim(c.gotoTarget).empty()) {
      if (const std::optional<int> to = cueIndexForToken(cues_, c.gotoTarget)) next = playableFrom(*to);
    }
    if (next >= 0 && next != i) waitFor(next, c.postWaitSeconds, false);
  }

  void serviceWaiting() {
    if (waiting_.id.empty()) return;
    // The desk, a pad or a pattern has the picture now.
    if (follow_ != Follow::Off || samplerActive_ || patPlaying_) { cancelWaiting(); return; }
    if (SDL_GetTicks() < waiting_.dueMs) return;
    const int i = indexOfCue(waiting_.id);
    const bool served = waiting_.preWait;
    cancelWaiting();
    if (i < 0) return;   // deleted while it waited
    if (served) startInOrder(i); else takeInOrder(i);
  }

  // The swiped row: DELETE grows in from the right under the finger, and
  // fills the row once letting go would delete it.
  void drawSwipe(const SDL_FRect& row, bool isLive) {
    SDL_Renderer* r = renderer_;
    const float u = unit_;
    const float w = std::min(row.w, -swipeDx_);
    const bool armed = -swipeDx_ >= kSwipeDelete * u;
    const SDL_FRect bar {row.x + row.w - w, row.y, w, row.h};
    fillRect(r, armed ? kDeep : kDark, bar);
    text_.draw(pixelSmall_, isLive ? "ON AIR" : armed ? "LET GO TO DELETE" : "DELETE", kLight,
               {bar.x + u, bar.y, std::max(0.0f, bar.w - 2 * u), bar.h}, true);
  }

  // After a delete: the cue's name and UNDO along the foot of the list.
  void drawUndoBar(const SDL_FRect& lcd) {
    if (!undoCue_ || SDL_GetTicks() >= undoUntil_) return;
    SDL_Renderer* r = renderer_;
    const float u = unit_;
    const float h = 6.5f * u;
    const SDL_FRect bar {lcd.x, lcd.y + lcd.h - h, lcd.w, h};
    fillRect(r, kDeep, bar);
    text_.drawName(mono_, deckboy::core::i18n::format("Deleted {1}", {undoCue_->name}), kLight, {bar.x + 1.5f * u, bar.y, bar.w - 22 * u, h});
    button({bar.x + bar.w - 19 * u, bar.y + 0.75f * u, 18 * u, h - 1.5f * u}, "UNDO", [this] { undoDelete(); });
  }

  void drawCueList() {
    SDL_Renderer* r = renderer_;
    const float u = unit_;
    if (!shellFace()) fillRound(r, kBezel, list_, 3 * u);
    const SDL_FRect lcd {list_.x + 2.5f * u, list_.y + 2.5f * u, list_.w - 5 * u, list_.h - 5 * u};
    fillRect(r, kLight, lcd);
    rowH_ = 5.2f * u;
    const int visible = std::max(1, static_cast<int>(lcd.h / rowH_));
    // keep the selection in view
    if (selected_ < scroll_) scroll_ = selected_;
    if (selected_ >= scroll_ + visible) scroll_ = selected_ - visible + 1;
    listLcd_ = lcd;
    SDL_SetRenderClipRect(r, nullptr);
    if (splashing()) {
      drawSplashList(lcd);
      return;
    }
    if (surfTray_ && !liveIsSurf()) surfTray_ = false;   // the Surf went off air
    if (surfTray_) {
      drawSurfTray(lcd);
      return;
    }
    if (cues_.empty()) {
      text_.draw(mono_, "No cues yet.", kDark, {lcd.x + 2 * u, lcd.y + 2 * u, lcd.w - 4 * u, 5 * u});
      text_.draw(mono_, "MENU > SOURCES adds them.", kDark, {lcd.x + 2 * u, lcd.y + 7 * u, lcd.w - 4 * u, 5 * u});
    }
    for (int i = scroll_; i < static_cast<int>(cues_.size()) && i < scroll_ + visible; ++i) {
      const SDL_FRect row {lcd.x, lcd.y + static_cast<float>(i - scroll_) * rowH_, lcd.w, rowH_};
      const bool isLive = (i == active_);
      const bool isSel = (i == selected_);
      // LIVE is the row filled dark. SELECTED (what GO takes) is filled
      // mid-green with a solid bar down its left edge and a heavy frame, so
      // it cannot be mistaken for anything else -- a hairline was invisible.
      if (isLive) fillRect(r, kDeep, row);
      if (isSel) {
        const float t = 0.55f * u;
        if (!isLive) fillRect(r, kMid, row);
        const Ink frame = isLive ? kMid : kDeep;
        fillRect(r, frame, {row.x, row.y, row.w, t});
        fillRect(r, frame, {row.x, row.y + row.h - t, row.w, t});
        fillRect(r, frame, {row.x + row.w - t, row.y, t, row.h});
        fillRect(r, frame, {row.x, row.y, 1.3f * u, row.h});
      }
      const Cue& c = cues_[static_cast<std::size_t>(i)];
      if (!addedFlashId_.empty() && c.id == addedFlashId_ && SDL_GetTicks() < addedFlashUntil_) {
        // just added: the row pulses bright three times, then settles
        const float left = static_cast<float>(addedFlashUntil_ - SDL_GetTicks()) / 1200.0f;
        const float pulse = 0.5f + 0.5f * std::cos((1.0f - left) * 3.0f * 6.2831853f);
        fillRoundAlpha(r, Ink {255, 245, 170}, 0.75f * pulse * left, row, 0);
      }
      const Ink ink = isLive ? kLight : kDeep;
      // Secondary ink: soft on the plain rows, full strength on the mid-green
      // selected row, where the soft ink would sink into the fill.
      const Ink soft = isLive ? kMid : isSel ? kDeep : kDark;
      text_.draw(mono_, std::to_string(i + 1), isSel && !isLive ? kLight : soft, {row.x + 1.5f * u, row.y, 5 * u, row.h});
      text_.drawName(mono_, c.name, ink, {row.x + 7 * u, row.y, row.w - 30 * u, row.h});
      const int qp = queuePlace(c);
      text_.draw(pixelSmall_, qp ? "NEXT " + std::to_string(qp) : std::string(kindTag(c)), soft,
                 {row.x + row.w - 22.5f * u, row.y, 13 * u, row.h}, true);
      const EndMode m = endModeOf(c);
      std::string right = endModeWord(m);
      const bool swiped = swiping_ && i == swipeRow_;
      if (cueHasTimeline(c) && m != EndMode::Loop) {
        const int secs = static_cast<int>(std::lround(cueOut(c) - cueIn(c)));
        char len[16];
        std::snprintf(len, sizeof len, "%d:%02d", secs / 60, secs % 60);
        right = m == EndMode::Next ? std::string(len) + ">" : len;
      }
      text_.draw(mono_, right, ink, {row.x + row.w - 9 * u, row.y, 8.5f * u, row.h});
      if (swiped) drawSwipe(row, isLive);
    }
    drawUndoBar(lcd);
  }

  void drawControls() {
    SDL_Renderer* r = renderer_;
    const float u = unit_;
    if (platePresent() && (!editing_ || aboutPage())) {
      drawShellPresses();
      return;
    }
    // the pad: up/down pick a cue, left/right are BACK/GO (as a clicker's are)
    const float arm = 13 * u, half = 4.6f * u;
    const SDL_FPoint c = padCentre_;
    fillRound(r, kShellShade, {c.x - half - 0.8f * u, c.y - arm - 0.8f * u, 2 * half + 1.6f * u, 2 * arm + 1.6f * u}, 1.6f * u);
    fillRound(r, kShellShade, {c.x - arm - 0.8f * u, c.y - half - 0.8f * u, 2 * arm + 1.6f * u, 2 * half + 1.6f * u}, 1.6f * u);
    fillRound(r, kPad, {c.x - half, c.y - arm, 2 * half, 2 * arm}, 1.2f * u);
    fillRound(r, kPad, {c.x - arm, c.y - half, 2 * arm, 2 * half}, 1.2f * u);
    const Ink arrow {78, 78, 86}, lit {150, 150, 160};
    auto tri = [&](float ax, float ay, float dx, float dy, bool on) {
      const float s = 2.0f * u;
      fillOutline(r, on ? lit : arrow,
                  {{ax + dx * s, ay + dy * s}, {ax - dy * s * 0.8f - dx * s * 0.4f, ay + dx * s * 0.8f - dy * s * 0.4f},
                   {ax + dy * s * 0.8f - dx * s * 0.4f, ay - dx * s * 0.8f - dy * s * 0.4f}},
                  {ax, ay});
    };
    tri(c.x, c.y - 8.5f * u, 0, -1, pressed_ == Pressed::Up);
    tri(c.x, c.y + 8.5f * u, 0, 1, pressed_ == Pressed::Down);
    tri(c.x - 8.5f * u, c.y, -1, 0, pressed_ == Pressed::Left);
    tri(c.x + 8.5f * u, c.y, 1, 0, pressed_ == Pressed::Right);
    // GO and BACK
    fillCircle(r, kShellShade, goCentre_, 9.0f * u);
    fillCircle(r, pressed_ == Pressed::Go ? kButtonLit : kButton, goCentre_, 8.0f * u);
    fillCircle(r, kShellShade, backCentre_, 7.3f * u);
    fillCircle(r, pressed_ == Pressed::Back ? kButtonLit : kButton, backCentre_, 6.4f * u);
    text_.draw(pixel_, "GO", {240, 225, 232}, {goCentre_.x - 8 * u, goCentre_.y - 3 * u, 16 * u, 6 * u}, true);
    text_.draw(pixelSmall_, "BACK", {240, 225, 232}, {backCentre_.x - 6 * u, backCentre_.y - 2 * u, 12 * u, 4 * u}, true);
    // BLACK and MENU
    fillRound(r, pillLit() || pressed_ == Pressed::Black ? kDark : kPill, blackPill_, 2 * u);
    fillRound(r, pressed_ == Pressed::Menu ? kDark : kPill, menuPill_, 2 * u);
    text_.draw(pixelSmall_, pillName(pill_), kPrint, {blackPill_.x - 4 * u, blackPill_.y + 5 * u, blackPill_.w + 8 * u, 3 * u}, true);
    text_.draw(pixelSmall_, "MENU", kPrint, {menuPill_.x - 2 * u, menuPill_.y + 5 * u, menuPill_.w + 4 * u, 3 * u}, true);
  }

  // The program picture, 16:9, as the engine draws an output: into a texture of
  // its own, because the engine fills its whole target (bars included).
  // The program takes the shape and size of where it is going, as the desk's
  // output raster does: a connected screen's own size (to 4K), else the
  // phone's own landscape pixels while it is full screen, else 1920x1080.
  // A 16:9 clip then fits a 19.5:9 phone as cue geometry, and Deckboy's
  // generators fill the screen edge to edge.
  void chooseProgramRaster() {
    int w = 1920, h = 1080;
    float hz = 60.0f;
#if defined(SDL_PLATFORM_ANDROID)
    {
      OutputScreen& out = outputScreen();
      std::lock_guard<std::mutex> hold(out.lock);
      if (out.window && out.width > 0 && out.height > 0) {
        const float k = std::min(1.0f, std::min(3840.0f / static_cast<float>(out.width), 2160.0f / static_cast<float>(out.height)));
        w = static_cast<int>(static_cast<float>(out.width) * k) & ~1;
        h = static_cast<int>(static_cast<float>(out.height) * k) & ~1;
        if (out.refreshHz > 1.0f) hz = out.refreshHz;
      } else if (phoneFull_) {
        w = static_cast<int>(std::max(pxW_, pxH_)) & ~1;
        h = static_cast<int>(std::min(pxW_, pxH_)) & ~1;
      }
    }
#else
    // A check on a CPU renderer can ask for a smaller program, so the phone's
    // frames keep up while it times a sync.
    if (const char* raster = SDL_getenv("DECKBOY_POCKET_RASTER")) {
      int rw = 0, rh = 0;
      if (std::sscanf(raster, "%dx%d", &rw, &rh) == 2 && rw >= 64 && rh >= 64 && rw <= 3840 && rh <= 2160) { w = rw & ~1; h = rh & ~1; }
    }
#endif
    if (w == programW_ && h == programH_) return;
    programW_ = w;
    programH_ = h;
    programHz_ = hz;
    clearAreaDelay();
    if (programTex_) {
      SDL_DestroyTexture(programTex_);
      programTex_ = nullptr;
    }
  }

  // Where a picture of the program's shape sits inside a box: fitted, centred.
  SDL_FRect fitProgram(const SDL_FRect& box) const {
    const float aspect = static_cast<float>(programW_) / static_cast<float>(std::max(1, programH_));
    float w = box.w, h = w / aspect;
    if (h > box.h) { h = box.h; w = h * aspect; }
    return {box.x + (box.w - w) / 2, box.y + (box.h - h) / 2, w, h};
  }

  void drawProgramTexture() {
    chooseProgramRaster();
    if (!programTex_) {
      programTex_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, programW_, programH_);
      if (programTex_) SDL_SetTextureScaleMode(programTex_, SDL_SCALEMODE_LINEAR);
    }
    if (!programTex_) { areaPresented_ = nullptr; return; }
    SDL_SetRenderTarget(renderer_, programTex_);
    SDL_SetRenderViewport(renderer_, nullptr);
    SDL_SetRenderClipRect(renderer_, nullptr);
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderClear(renderer_);
    if (active_ >= 0 && !black_) engine_->render(SDL_Rect {0, 0, programW_, programH_});
    SDL_SetRenderTarget(renderer_, nullptr);
    // Whatever the engine left set must not reach the phone's own drawing.
    SDL_SetRenderViewport(renderer_, nullptr);
    SDL_SetRenderClipRect(renderer_, nullptr);
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
  }

  void clearAreaDelay() {
    for (auto& frame : areaFrames_) SDL_DestroyTexture(frame.texture);
    areaFrames_.clear();
    areaPresented_ = nullptr;
  }

  SDL_Texture* areaPicture() const { return areaPresented_ ? areaPresented_ : programTex_; }

  void prepareAreaPicture() {
    if (!programTex_) return;
    const OutputTarget* output = mapOutputC();
    const int delay = output ? std::clamp(output->outputDelayMs, 0, 5000) : 0;
    if (!output || (output->aoiLeft == 0 && output->aoiTop == 0 && output->aoiRight == 0 && output->aoiBottom == 0 &&
        !output->outputFlipHorizontal && !output->outputFlipVertical && output->outputOrientationDegrees == 0 &&
        (output->matteAspect.empty() || upper(output->matteAspect) == "OFF" || output->matteOpacity <= 0.001) && delay == 0)) {
      if (!areaFrames_.empty()) clearAreaDelay();
      areaPresented_ = programTex_;
      areaDelayFailed_ = false;
      return;
    }
    if (areaWidth_ != programW_ || areaHeight_ != programH_ || delay != areaDelayMs_) {
      clearAreaDelay();
      for (SDL_Texture* texture : {areaBase_, areaTexture_}) if (texture) SDL_DestroyTexture(texture);
      areaBase_ = areaTexture_ = nullptr;
      areaWidth_ = programW_; areaHeight_ = programH_; areaDelayMs_ = delay;
    }
    if (!areaBase_) areaBase_ = deckboyCreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, programW_, programH_);
    if (!areaTexture_) areaTexture_ = deckboyCreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, programW_, programH_);
    areaPresented_ = programTex_;
    areaDelayFailed_ = false;
    if (!areaBase_ || !areaTexture_) { areaDelayFailed_ = true; return; }
    SDL_SetRenderTarget(renderer_, areaBase_);
    SDL_SetRenderViewport(renderer_, nullptr);
    SDL_SetRenderClipRect(renderer_, nullptr);
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderClear(renderer_);
    SDL_RenderTexture(renderer_, programTex_, static_cast<const SDL_FRect*>(nullptr), static_cast<const SDL_FRect*>(nullptr));
    // The desk puts matte bars into the composite before AOI and turn.
    if (output && output->matteOpacity > 0.001) {
      double numerator = 0, denominator = 0;
      char colon = 0;
      std::istringstream ratio(output->matteAspect);
      if ((ratio >> numerator >> colon >> denominator) && colon == ':' && numerator > 0 && denominator > 0 &&
          std::isfinite(numerator) && std::isfinite(denominator)) {
        int contentW = programW_, contentH = programH_;
        const double want = numerator / denominator;
        if (want > static_cast<double>(programW_) / programH_) contentH = std::max(1, static_cast<int>(std::lround(programW_ / want)));
        else contentW = std::max(1, static_cast<int>(std::lround(programH_ * want)));
        const int marginX = (programW_ - contentW) / 2, marginY = (programH_ - contentH) / 2;
        const SDL_Rect bars[] {{0, 0, programW_, marginY}, {0, marginY + contentH, programW_, programH_ - marginY - contentH},
          {0, marginY, marginX, contentH}, {marginX + contentW, marginY, programW_ - marginX - contentW, contentH}};
        SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(renderer_, 0, 0, 0, static_cast<Uint8>(std::clamp(output->matteOpacity, 0.0, 1.0) * 255));
        for (const auto& bar : bars) if (bar.w > 0 && bar.h > 0) SDL_RenderFillRect(renderer_, &bar);
      }
    }
    SDL_SetRenderTarget(renderer_, areaTexture_);
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderClear(renderer_);
    float width = static_cast<float>(programW_), height = static_cast<float>(programH_);
    if (output && output->aoiPixelForPixel) {
      width *= std::max(0.0f, 1 - output->aoiLeft - output->aoiRight);
      height *= std::max(0.0f, 1 - output->aoiTop - output->aoiBottom);
    }
    const std::array<SDL_FPoint, 4> corners {SDL_FPoint{0, 0}, SDL_FPoint{width, 0}, SDL_FPoint{width, height}, SDL_FPoint{0, height}};
    drawPinned(areaBase_, corners, true);
    areaPresented_ = areaTexture_;
    if (delay > 0 && !black_) {
      const Uint64 now = SDL_GetTicks();
      // A five-second buffer stays below 144 MiB at 640 x 360 and 30 fps.
      const float shrink = std::min(1.0f, std::min(640.0f / static_cast<float>(programW_), 360.0f / static_cast<float>(programH_)));
      const int widthPx = std::max(1, static_cast<int>(static_cast<float>(programW_) * shrink));
      const int heightPx = std::max(1, static_cast<int>(static_cast<float>(programH_) * shrink));
      SDL_Texture* recycle = nullptr;
      while (areaFrames_.size() > 1 && areaFrames_[1].at + static_cast<Uint64>(delay) <= now) {
        if (recycle) SDL_DestroyTexture(recycle);
        recycle = areaFrames_.front().texture;
        areaFrames_.pop_front();
      }
      if (areaFrames_.empty() || now >= areaFrames_.back().at + 34) {
        SDL_Texture* frame = recycle ? recycle : deckboyCreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, widthPx, heightPx);
        recycle = nullptr;
        if (frame) {
          SDL_SetRenderTarget(renderer_, frame);
          SDL_RenderTexture(renderer_, areaTexture_, static_cast<const SDL_FRect*>(nullptr), static_cast<const SDL_FRect*>(nullptr));
          areaFrames_.push_back({now, frame});
        } else areaDelayFailed_ = true;
      }
      if (recycle) SDL_DestroyTexture(recycle);
      if (!areaFrames_.empty() && areaFrames_.front().at + static_cast<Uint64>(delay) <= now) areaPresented_ = areaFrames_.front().texture;
    } else if (!areaFrames_.empty()) {
      clearAreaDelay();
      areaPresented_ = areaTexture_;
    }
    SDL_SetRenderTarget(renderer_, nullptr);
    SDL_SetRenderViewport(renderer_, nullptr);
    SDL_SetRenderClipRect(renderer_, nullptr);
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
  }

  // -- The show output --
  //
  // The program picture alone, full screen, at up to 1920x1080 (the screen's
  // compositor scales a 4K screen; a GPU path straight to the surface can
  // come later). Drawn into a texture, read back and posted to the surface.
  void drawOutputScreen() {
#if defined(SDL_PLATFORM_ANDROID)
    OutputScreen& out = outputScreen();
    int ow = 0, oh = 0, gen = 0;
    {
      std::lock_guard<std::mutex> hold(out.lock);
      if (!out.window) {
        outputLabel_.clear();
        return;
      }
      ow = out.width;
      oh = out.height;
      gen = out.generation;
      if (gen != outputGeneration_) {
        char label[96];
        std::snprintf(label, sizeof label, "OUT %dx%d %.4g", ow, oh, static_cast<double>(out.refreshHz));
        outputLabel_ = label;
      }
    }
    // Buffer size: the screen's shape, no larger than 1080p.
    const float scale = std::min(1.0f, std::min(1920.0f / static_cast<float>(ow), 1080.0f / static_cast<float>(oh)));
    const int bw = std::max(16, static_cast<int>(static_cast<float>(ow) * scale)) & ~1;
    const int bh = std::max(16, static_cast<int>(static_cast<float>(oh) * scale)) & ~1;
    if (!outputTex_ || outputTexW_ != bw || outputTexH_ != bh) {
      if (outputTex_) SDL_DestroyTexture(outputTex_);
      outputTex_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, bw, bh);
      outputTexW_ = bw;
      outputTexH_ = bh;
    }
    if (!outputTex_) return;
    // With a corner pin the picture is drawn flat first, then through the pin.
    const bool pinned = warpOn();
    if (pinned && (!flatTex_ || flatTexW_ != bw || flatTexH_ != bh)) {
      if (flatTex_) SDL_DestroyTexture(flatTex_);
      flatTex_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, bw, bh);
      if (flatTex_) SDL_SetTextureScaleMode(flatTex_, SDL_SCALEMODE_LINEAR);
      flatTexW_ = bw;
      flatTexH_ = bh;
    }
    SDL_SetRenderTarget(renderer_, pinned && flatTex_ ? flatTex_ : outputTex_);
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderClear(renderer_);
    if (testPattern_) {
      // Bars across the whole screen, the screen's own size written on them:
      // the operator sees the edges, the shape and what the screen reports.
      static const Ink kBars[7] = {{192, 192, 192}, {192, 192, 0}, {0, 192, 192}, {0, 192, 0}, {192, 0, 192}, {192, 0, 0}, {0, 0, 192}};
      const float barW = static_cast<float>(bw) / 7.0f;
      for (int i = 0; i < 7; ++i) fillRect(renderer_, kBars[i], {static_cast<float>(i) * barW, 0, barW + 1, static_cast<float>(bh) * 0.7f});
      fillRect(renderer_, kBlack, {0, static_cast<float>(bh) * 0.7f, static_cast<float>(bw), static_cast<float>(bh) * 0.3f});
      SDL_SetRenderDrawColor(renderer_, 255, 255, 255, 255);
      const SDL_FRect edge {1, 1, static_cast<float>(bw) - 2, static_cast<float>(bh) - 2};
      SDL_RenderRect(renderer_, &edge);
    } else if (areaPicture() && !outputDark()) {
      // The program has the screen's own shape, so this fills it.
      const SDL_FRect dst = fitProgram({0, 0, static_cast<float>(bw), static_cast<float>(bh)});
      SDL_RenderTexture(renderer_, areaPicture(), nullptr, &dst);
    }
    if (testPattern_ || SDL_GetTicks() < identifyUntil_) {
      char id[160];
      std::snprintf(id, sizeof id, "DECKBOY POCKET  OUTPUT 1  %dx%d", ow, oh);
      if (follow_ != Follow::Off && phoneNumber_ > 0) {
        const std::string shows = assignPlays_ == "own" ? std::string("OWN LIST")
                                : assignPlays_ == "dark" ? std::string("DARK")
                                : assignPlays_ == "focus" ? std::string("FOCUS") : "PLAYLIST " + std::to_string(assignDeck_);
        std::snprintf(id, sizeof id, "PHONE %d  %s", phoneNumber_, shows.c_str());
      }
      if (!identifyFont_ || identifyFontH_ != bh) {
        if (identifyFont_) { deckboy::render::shaping::forgetFace(identifyFont_); TTF_CloseFont(identifyFont_); }
        const char* root = SDL_getenv("DECKBOY_ROOT");
        identifyFont_ = TTF_OpenFont((std::string(root ? root : ".") + "/data/PressStart2P.ttf").c_str(), static_cast<float>(bh) / 24.0f);
        identifyFontH_ = bh;
      }
      if (identifyFont_) {
        SDL_Surface* t = deckboy::render::shaping::renderText(identifyFont_, id, 0, SDL_Color {255, 255, 255, 255});
        if (t) {
          SDL_Texture* tt = SDL_CreateTextureFromSurface(renderer_, t);
          const SDL_FRect box {(static_cast<float>(bw) - static_cast<float>(t->w)) / 2 - 20, static_cast<float>(bh) * 0.82f - 16,
                               static_cast<float>(t->w) + 40, static_cast<float>(t->h) + 32};
          fillRect(renderer_, kBlack, box);
          const SDL_FRect dst {box.x + 20, box.y + 16, static_cast<float>(t->w), static_cast<float>(t->h)};
          if (tt) SDL_RenderTexture(renderer_, tt, nullptr, &dst);
          if (tt) SDL_DestroyTexture(tt);
          SDL_DestroySurface(t);
        }
      }
    }
    if (pinned && flatTex_) {   // through the pin: offsets in the screen's pixels, the buffer may be smaller
      SDL_SetRenderTarget(renderer_, outputTex_);
      SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
      SDL_RenderClear(renderer_);
      if (mapConvex()) drawPinned(flatTex_, pinnedCorners({0, 0, static_cast<float>(bw), static_cast<float>(bh)}, static_cast<float>(bw) / static_cast<float>(ow)));
      else SDL_RenderTexture(renderer_, flatTex_, static_cast<const SDL_FRect*>(nullptr), static_cast<const SDL_FRect*>(nullptr));   // folded: flat
    }
    SDL_Surface* shot = SDL_RenderReadPixels(renderer_, nullptr);
    SDL_SetRenderTarget(renderer_, nullptr);
    if (!shot) return;
    SDL_Surface* rgba = shot->format == SDL_PIXELFORMAT_RGBA32 ? shot : SDL_ConvertSurface(shot, SDL_PIXELFORMAT_RGBA32);
    if (rgba) {
      std::lock_guard<std::mutex> hold(out.lock);
      if (out.window && out.generation == gen) {
        if (gen != outputGeneration_) {
          ANativeWindow_setBuffersGeometry(out.window, rgba->w, rgba->h, WINDOW_FORMAT_RGBA_8888);
          outputGeneration_ = gen;
        }
        ANativeWindow_Buffer buf;
        if (ANativeWindow_lock(out.window, &buf, nullptr) == 0) {
          const int rows = std::min(buf.height, rgba->h);
          const int bytes = std::min(buf.width, rgba->w) * 4;
          for (int y = 0; y < rows; ++y) {
            std::memcpy(static_cast<Uint8*>(buf.bits) + static_cast<std::size_t>(y) * static_cast<std::size_t>(buf.stride) * 4,
                        static_cast<const Uint8*>(rgba->pixels) + static_cast<std::size_t>(y) * static_cast<std::size_t>(rgba->pitch),
                        static_cast<std::size_t>(bytes));
          }
          ANativeWindow_unlockAndPost(out.window);
        }
      }
      if (rgba != shot) SDL_DestroySurface(rgba);
    }
    SDL_DestroySurface(shot);
#endif
  }

#include "pocket_remote.ipp"
#include "pocket_ndi.ipp"

  // MENU > LIST: how the list plays.
  // JUMP TO CUE: a number picks that cue (what GO takes next).
  void jumpToCue(int n) {
    if (n >= 1 && n <= static_cast<int>(cues_.size())) {
      select(n - 1);
      menuOpen_ = false;
      notice_ = deckboy::core::i18n::format("Cue {1}: {2}", {std::to_string(n), cues_[static_cast<std::size_t>(n - 1)].name});
      noticeUntil_ = SDL_GetTicks() + 2500;
      return;
    }
    if (!lavaFound_ && deckboy::core::seal::opensL(std::to_string(n))) {
      lavaFound_ = true;
      saveUnlocks();
      deckboy::extras::openSeal("l", deckboy::core::seal::keyL(std::to_string(n)));
      notice_ = deckboy::extras::kiln::text(deckboy::extras::kiln::Text::FoundPocket);
      noticeUntil_ = SDL_GetTicks() + 4000;
      buzz("go");
      return;
    }
    notice_ = deckboy::core::i18n::format("There is no cue {1}", {std::to_string(n)});
    noticeUntil_ = SDL_GetTicks() + 2500;
  }

  void drawListTab(float lx, float lw, float& y) {
    const float u = unit_;
    auto heading = [&](const char* t) {
      text_.draw(pixelSmall_, t, kDark, {lx, y, lw, 3.5f * u});
      y += 4.2f * u;
    };
    const float bw = (lw - u) / 2;
    {
      NumSpec n;
      n.label = "JUMP TO CUE";
      n.live = false;
      n.min = 1;
      n.max = 9999;
      n.step = 1;
      n.get = [this] { return static_cast<double>(selected_ + 1); };
      n.set = [this](double v) { jumpToCue(static_cast<int>(std::lround(v))); };
      button({lx, y, lw, 6 * u}, "JUMP TO CUE...", [this, n] { openCalc(n); });
      y += 7.5f * u;
    }
    heading("PLAYING THE LIST");
    button({lx, y, bw, 5 * u}, shuffle_ ? "SHUFFLE ON" : "SHUFFLE", [this] { setShuffle(!shuffle_); }, true, shuffle_);
    button({lx + bw + u, y, bw, 5 * u}, loopList_ ? "LOOP LIST ON" : "LOOP LIST", [this] {
      loopList_ = !loopList_;
      if (loopList_ && listEnded_ && active_ >= 0) advanceFrom(active_);   // the end was reached: go round
    }, true, loopList_);
    y += 6 * u;
    button({lx, y, lw, 5 * u}, endAfter_ ? "STOPS AFTER THIS CUE" : "STOP AFTER THIS CUE", [this] { endAfter_ = !endAfter_; },
           active_ >= 0, endAfter_);
    y += 6.5f * u;
    heading("BETWEEN CUES");
    {
      const double steps[] = {0.0, 0.5, 1.0, 2.0};
      const char* names[] = {"CUT", "0.5 S", "1 S", "2 S"};
      const float qw = (lw - 3 * u) / 4;
      for (int k = 0; k < 4; ++k) {
        const double v = steps[k];
        button({lx + static_cast<float>(k) * (qw + u), y, qw, 5 * u}, names[k], [this, v] { glideSeconds_ = v; },
               true, std::fabs(listGlide() - v) < 1e-6);
      }
      y += 6 * u;
      const float sw = 9 * u;
      button({lx, y, sw, 5 * u}, "<", [this] { listStyle_ = stepStyle(listStyle_, -1); });
      text_.draw(mono_, styleName(listStyle_), kDeep, {lx + sw + u, y, lw - 2 * sw - 2 * u, 5 * u}, true);
      button({lx + lw - sw, y, sw, 5 * u}, ">", [this] { listStyle_ = stepStyle(listStyle_, 1); });
      y += 6 * u;
      text_.draw(mono_, "A cue's own TRANSITION and STYLE win.", kDark, {lx, y, lw, 4 * u});
      y += 5 * u;
    }
    heading("PLAY NEXT");
    {
      std::string line = "Nothing queued. PLAY NEXT is on each cue's sheet.";
      if (!queueIds_.empty()) {
        const int q = indexOfCue(queueIds_.front());
        line = (q >= 0 ? std::to_string(q + 1) + " " + cues_[static_cast<std::size_t>(q)].name : std::string("?")) +
               (queueIds_.size() > 1 ? " +" + std::to_string(queueIds_.size() - 1) + " more" : std::string());
      }
      text_.draw(mono_, line, kDeep, {lx, y, lw - 18 * u, 5 * u});
      button({lx + lw - 17 * u, y, 17 * u, 5 * u}, "CLEAR", [this] { queueIds_.clear(); }, !queueIds_.empty());
      y += 6.5f * u;
    }
    heading("SOUND");
    button({lx, y, lw, 5 * u}, muted_ ? "MUTED: TAP FOR SOUND" : "MUTE", [this] { setMuted(!muted_); }, true, muted_);
    y += 6 * u;
  }

  // A line of the SYNC page, wrapped onto as many rows as it needs: an
  // address, a port or an error read whole, never cut off with dots.
  void wrappedLine(const std::string& english, Ink ink, float lx, float lw, float& y) {
    const float u = unit_;
    const std::string t = deckboy::core::i18n::translate(english);
    auto width = [&](const std::string& piece) {
      int w = 0, h = 0;
      if (mono_) deckboy::render::shaping::textSize(mono_, piece.c_str(), 0, &w, &h);
      return static_cast<float>(w);
    };
    std::string row;
    std::size_t at = 0;
    while (at <= t.size()) {
      std::size_t sp = t.find(' ', at);
      if (sp == std::string::npos) sp = t.size();
      const std::string word = t.substr(at, sp - at);
      const std::string longer = row.empty() ? word : row + " " + word;
      if (!row.empty() && width(longer) > lw) {
        text_.drawName(mono_, row, ink, {lx, y, lw, 4 * u});
        y += 4.4f * u;
        row = word;
      } else {
        row = longer;
      }
      at = sp + 1;
    }
    if (!row.empty()) {
      text_.drawName(mono_, row, ink, {lx, y, lw, 4 * u});
      y += 4.4f * u;
    }
  }

  // In step means within two frames of the desk, on the cue it is on.
  bool backupInStep() const { return backupArmed_ && missingCue_.empty() && std::fabs(driftFrames_) <= 2.0; }

  void drawSyncTab(float lx, float lw, float& y) {
    const float u = unit_;
    text_.draw(pixelSmall_, "FOLLOW A DESK", kDark, {lx, y, lw, 3.5f * u});
    y += 4.2f * u;
    // The desk's address: tap to type.
    const SDL_FRect field {lx, y, lw, 5 * u};
    fillRect(renderer_, kDeep, field);
    fillRect(renderer_, kLight, {field.x + 0.4f * u, field.y + 0.4f * u, field.w - 0.8f * u, field.h - 0.8f * u});
    text_.drawName(mono_, followHost_.empty() ? deckboy::core::i18n::translate("Tap, then type the desk's IP") : followHost_, kDeep,
               {field.x + u, field.y, field.w - 2 * u, field.h});
    hits_.push_back({field, [this] { beginHostEdit(); }});
    y += 6 * u;
    const float bw = (lw - u) / 2;
    button({lx, y, bw, 5 * u}, follow_ == Follow::Off ? "FOLLOW" : "FOLLOW AGAIN", [this] { endHostEdit(); startFollowing(); });
    button({lx + bw + u, y, bw, 5 * u}, "STOP", [this] { stopFollowing(); }, true, follow_ == Follow::Off);
    y += 6.5f * u;
    // PLAY ALONG: an output the desk points at a playlist. BACKUP: carries
    // the show, dark and silent, and takes over if the desk goes quiet.
    button({lx, y, bw, 5 * u}, "PLAY ALONG", [this] { setBackupRole(false); }, !backupLive_, !backupRole_);
    button({lx + bw + u, y, bw, 5 * u}, "BACKUP", [this] { setBackupRole(true); }, !backupLive_, backupRole_);
    y += 6.5f * u;
    auto line = [&](const std::string& t, Ink ink) { wrappedLine(t, ink, lx, lw, y); };
    std::string state;
    switch (follow_) {
      case Follow::Off: state = "Not following"; break;
      case Follow::Connecting: state = "Reaching " + followHost_; break;
      case Follow::Joining: state = "Asking " + followHost_ + " to lead"; break;
      case Follow::Following: state = "Following " + followHost_; break;
      case Follow::Lost: state = "Lost " + followHost_ + ", trying again"; break;
    }
    line(state, kDeep);
    if (!followError_.empty()) line(followError_, Ink {170, 40, 30});
    if (follow_ == Follow::Following) {
      char b[96];
      std::snprintf(b, sizeof b, "Clock %+.0f ms, round trip %.0f ms", static_cast<double>(clockOffset_) / 1e6,
                    static_cast<double>(clockRtt_) / 1e6);
      line(clockReady_ ? b : "Setting the clock...", kDeep);
      if (!missingCue_.empty()) {
        line("Missing: " + missingCue_, Ink {170, 40, 30});
      } else {
        std::snprintf(b, sizeof b, "%s %.1f frames from the desk", std::fabs(driftFrames_) <= 2.0 ? "In step," : "Catching up,",
                      driftFrames_);
        line(b, kDeep);
      }
    }
    if (backupRole_) drawBackupRows(lx, lw, y);
    y += u;
    text_.draw(pixelSmall_, "ON THE DESK", kDark, {lx, y, lw, 3.5f * u});
    y += 4.2f * u;
    line("Settings > Control: Listen on ALL INTERFACES,", kDeep);
    line("Lead other machines: LEADING.", kDeep);
    line("Last refused: ALLOW this phone.", kDeep);
    line(backupRole_ ? "A backup fetches the media itself." : "Put the same media on both.", kDeep);
  }

  // The backup's rows in MENU > SYNC: what it carries, whether it is dark or
  // live, how long a silence it waits, DRILL, TAKE OVER and RE-ARM.
  void drawBackupRows(float lx, float lw, float& y) {
    const float u = unit_;
    const Ink red {170, 40, 30};
    auto line = [&](const std::string& t, Ink ink) { wrappedLine(t, ink, lx, lw, y); };
    y += u;
    text_.draw(pixelSmall_, "BACKUP", kDark, {lx, y, lw, 3.5f * u});
    y += 4.2f * u;
    if (follow_ == Follow::Off) {
      line("FOLLOW the desk to carry its show.", kDeep);
    } else if (carryHave_.empty()) {
      line(fetchForCarry_ && fetchPercent_.load() >= 0
               ? deckboy::core::i18n::format("Fetching the desk's show {1}%", {std::to_string(fetchPercent_.load())})
               : std::string("Waiting for the desk's show"), kDeep);
    } else if (carryMissing_ > 0) {
      std::string t = deckboy::core::i18n::format("Carrying {1} of {2} files", {std::to_string(carryTotal_ - carryMissing_), std::to_string(carryTotal_)});
      if (fetchForCarry_ && fetchPercent_.load() >= 0) t += "  " + fetchName_ + " " + std::to_string(fetchPercent_.load()) + "%";
      line(t, red);
    } else {
      line(deckboy::core::i18n::format("Carrying the whole show: {1} files", {std::to_string(carryTotal_)}), kDeep);
    }
    if (!carryError_.empty()) line(carryError_, red);
    if (backupLive_) {
      line(deckboy::core::i18n::format(backupDrill_ ? "DRILL: live ({1})" : "LIVE: {1}", {deckboy::core::i18n::translate(backupWhy_)}), red);
      line("GO and BACK run this phone's copy.", kDeep);
      line(follow_ == Follow::Following ? "RE-ARM puts this phone back to dark, following the desk."
                                        : "RE-ARM waits for the desk to lead again.", kDeep);
    } else if (follow_ != Follow::Off) {
      if (backupInStep()) line("Dark and silent, in step", kDeep);
      else if (backupArmed_ && missingCue_.empty())
        line(deckboy::core::i18n::format("Dark and silent, {1} frames from the desk", {frameGap()}), red);
      else line("Dark and silent", kDeep);
    }
    const float bw = (lw - 2 * u) / 3;
    char after[64];
    std::snprintf(after, sizeof after, "%g", static_cast<double>(takeoverMs_) / 1000.0);
    button({lx, y, lw, 5 * u}, deckboy::core::i18n::format("TAKE OVER AFTER {1} S QUIET", {after}), [this] {
      static const int kSteps[] = {500, 1000, 2000, 4000};
      int next = kSteps[0];
      for (int i = 0; i < 4; ++i) if (kSteps[i] == takeoverMs_) next = kSteps[(i + 1) % 4];
      takeoverMs_ = next;
      saveSyncSettings();
    });
    y += 6 * u;
    const bool can = follow_ != Follow::Off && !backupLive_;
    button({lx, y, bw, 5 * u}, "DRILL", [this] { backupTakeOver("drill", true); }, can);
    button({lx + bw + u, y, bw, 5 * u}, "TAKE OVER", [this] { backupTakeOver("Taken over by hand", false); }, can, false, true);
    button({lx + 2 * (bw + u), y, bw, 5 * u}, "RE-ARM", [this] { backupRearm(); }, backupLive_ && follow_ == Follow::Following);
    y += 6.5f * u;
  }

  // While typing, the address sits over the picture: the keyboard covers the menu.
  // TEXT CUES MADE ON THE PHONE (James 12-06: "how do i create a text cue on
  // pocket"). The phone's keyboard gives one line, so " / " starts a new one;
  // the words go in the cue's textBody, the desk's own field, so a show made
  // here opens on the desk with the same card.
  static std::string wordsForEditing(const std::string& body) {
    std::string out;
    for (char ch : body) {
      if (ch == '\r') continue;
      if (ch == '\n') out += " / "; else out += ch;
    }
    return out;
  }
  void beginWords(int i) {
    if (i < 0 || i >= static_cast<int>(cues_.size())) return;
    endHostEdit();
    renameIndex_ = kEditingWords;
    wordsCue_ = i;
    renameText_ = wordsForEditing(cues_[static_cast<std::size_t>(i)].textBody);
    SDL_StartTextInput(window_);
  }
  void setCueWords(int i, const std::string& typed) {
    std::string body;
    for (std::size_t at = 0; at < typed.size();) {
      if (typed.compare(at, 3, " / ") == 0) { body += '\n'; at += 3; continue; }
      body += typed[at++];
    }
    Cue& c = cues_[static_cast<std::size_t>(i)];
    c.textBody = body;
    // a cue still called by its number takes its first line as its name
    if (c.name.rfind(deckboy::core::i18n::translate("Text"), 0) == 0 || c.name.rfind("Text", 0) == 0) {
      std::string first = body.substr(0, body.find('\n'));
      if (first.size() > 28) first = first.substr(0, 28);
      if (!first.empty()) c.name = first;
    }
    cueEdited(i, false);
    if (i == active_) showTextCue(c);   // on air: the new words go out now
  }
  void addTextCue() {
    Cue cue;
    cue.kind = CueKind::Text;
    cue.name = deckboy::core::i18n::format("Text {1}", {std::to_string(cues_.size() + 1)});
    cue.formatName = "generated";
    cue.width = programW_;
    cue.height = programH_;
    cue.pauseOnLastFrame = true;   // a title card holds until it is taken off
    cue.stillDurationSeconds = 0.0;
    cue.id = "pocket-" + std::to_string(++nextId_);
    applyDefaults(cue);
    const int at = std::min(selected_ + 1, static_cast<int>(cues_.size()));
    cues_.insert(cues_.begin() + at, cue);
    if (active_ >= at) ++active_;
    select(at);
    landOnAdded(cue.id);
    menuOpen_ = false;
    beginWords(at);   // straight to the keyboard: a text cue is its words
  }

  void beginRename(int i) {
    if (i < 0 || i >= static_cast<int>(cues_.size())) return;
    endHostEdit();
    renameIndex_ = i;
    renameText_ = cues_[static_cast<std::size_t>(i)].name;
    SDL_StartTextInput(window_);
  }

  void endRename(bool keep) {
    if (renameIndex_ == -1) return;
    std::string name = renameText_;
    while (!name.empty() && name.back() == ' ') name.pop_back();
    if (renameIndex_ == kNamingShow) {
      renameIndex_ = -1;
      SDL_StopTextInput(window_);
      if (keep && !name.empty()) saveShowAs(name);
      return;
    }
    if (renameIndex_ == kNamingPlaylist) {
      renameIndex_ = -1;
      SDL_StopTextInput(window_);
      if (keep && !name.empty()) renamePlaylist(name);
      return;
    }
    if (renameIndex_ == kEditingWords) {
      renameIndex_ = -1;
      SDL_StopTextInput(window_);
      const int i = wordsCue_;
      wordsCue_ = -1;
      if (keep && !name.empty() && i >= 0 && i < static_cast<int>(cues_.size())) setCueWords(i, name);
      return;
    }
    if (keep && !name.empty() && renameIndex_ < static_cast<int>(cues_.size())) {
      cues_[static_cast<std::size_t>(renameIndex_)].name = name;
      cueEdited(renameIndex_, false);
    }
    renameIndex_ = -1;
    SDL_StopTextInput(window_);
  }

  // While typing, the text sits over the picture: the keyboard covers the lower half.
  void drawTextEditor(const char* title, const std::string& value, const char* hint) {
    const float u = unit_;
    const SDL_FRect box {program_.x, program_.y, program_.w, 16 * u};
    editorBox_ = box;   // onDown: a tap here brings the keyboard back
    fillRound(renderer_, kBezel, box, 3 * u);
    text_.draw(pixelSmall_, title, Ink {170, 170, 180}, {box.x + 3 * u, box.y + 1.5f * u, box.w - 6 * u, 3.2f * u});
    const SDL_FRect field {box.x + 2.5f * u, box.y + 5.5f * u, box.w - 5 * u, 6 * u};
    fillRect(renderer_, kLight, field);
    const bool caret = (SDL_GetTicks() / 500) % 2 == 0;
    text_.draw(mono_, value + (caret ? "_" : " "), kDeep, {field.x + u, field.y, field.w - 2 * u, field.h});
    text_.draw(pixelSmall_, hint, Ink {170, 170, 180}, {box.x + 3 * u, box.y + 12.3f * u, box.w - 6 * u, 3.2f * u});
  }

  // -- Direction: reversed and bounced copies, made in the background --
  //
  // engine/direction_inproc.cpp makes them with libav (Pocket has no ffmpeg
  // program): the range decoded once, every frame a JPEG, written last-first.
  // One copy at a time; a cue starts its copy once its direction and trim
  // have held still for 1.5 s (dragging a trim would otherwise start a dozen).
  // Until the copy lands, the cue plays forwards, as the desk's does.

  struct DirectionJob { std::string cueId, source, dest, key; double in = 0, out = 0; bool bounce = false; };

  std::string directionFile(const Cue& c, const std::string& key) const {
    const char* state = SDL_getenv("DECKBOY_STATE_DIR");
    std::size_t h = std::hash<std::string> {}(c.path + "#" + key);
    char name[64];
    std::snprintf(name, sizeof name, "/direction/%016llx.mov", static_cast<unsigned long long>(h));
    return std::string(state ? state : ".") + name;
  }

  bool directionReady(const Cue& c) const {
    if (!cueDirectionCopyFits(c)) return false;
    SDL_PathInfo info;
    return SDL_GetPathInfo(c.directionPath.c_str(), &info) && info.size > 0;
  }

  void serviceDirection() {
    // A finished job: give the cue its copy if it still wants that one.
    if (dirFinished_.load()) {
      if (dirThread_.joinable()) dirThread_.join();
      dirFinished_ = false;
      dirBusy_ = false;
      for (std::size_t i = 0; i < cues_.size(); ++i) {
        Cue& c = cues_[i];
        if (c.id != dirJob_.cueId) continue;
        if (dirResult_ == deckboy::engine::RemuxResult::Done && cueDirectionKey(c) == dirJob_.key) {
          c.directionPath = dirJob_.dest;
          c.directionKey = dirJob_.key;
          c.directionSeconds = dirMade_.seconds;
          notice_ = deckboy::core::i18n::format(c.playDirection == kCueBounce ? "Bounce ready: {1}" : "Reverse ready: {1}", {c.name});
          noticeUntil_ = SDL_GetTicks() + 2500;
          // On air: start the copy now, from its beginning, with a short mix.
          if (static_cast<int>(i) == active_) {
            engine_->loadCue(&forEngine(c), engine_->state() == TransportState::Playing, 0.2, TransitionStyle::Crossfade);
            showTextCue(c);
          }
        } else if (dirResult_ != deckboy::engine::RemuxResult::Done && dirResult_ != deckboy::engine::RemuxResult::Cancelled) {
          dirFailed_ = dirWhy_;
          dirFailedKey_ = c.id + "|" + dirJob_.key;
          SDL_Log("pocket: direction copy failed for %s: %s", c.name.c_str(), dirWhy_.c_str());
        }
      }
    }
    if (dirBusy_.load()) {
      // A copy nobody wants any more (direction or trim changed): stop it.
      bool wanted = false;
      for (const Cue& c : cues_) wanted |= c.id == dirJob_.cueId && cueDirectionKey(c) == dirJob_.key && c.playDirection != kCueForward;
      if (!wanted) dirCancel_ = true;
      return;
    }
    // The next cue that needs a copy, once it has held still.
    const Uint64 now = SDL_GetTicks();
    for (const Cue& c : cues_) {
      if (c.playDirection == kCueForward || !cueDirectionApplies(c) || directionReady(c)) continue;
      const std::string want = c.id + "|" + cueDirectionKey(c);
      if (want == dirFailedKey_) continue;   // failed once: not again until it changes
      if (want != dirWaitKey_) { dirWaitKey_ = want; dirWaitSince_ = now; return; }
      if (now - dirWaitSince_ < 1500) return;
      DirectionJob job;
      job.cueId = c.id;
      job.source = c.path;
      job.key = cueDirectionKey(c);
      job.dest = directionFile(c, job.key);
      job.in = cueDirectionIn(c);
      job.out = cueDirectionOut(c);
      job.bounce = c.playDirection == kCueBounce;
      SDL_CreateDirectory(job.dest.substr(0, job.dest.find_last_of('/')).c_str());
      dirJob_ = job;
      dirProgress_ = 0.0;
      dirCancel_ = false;
      dirBusy_ = true;
      dirThread_ = std::thread([this, job] {
        std::string why;
        deckboy::engine::DirectionCopy made;
        const auto result = deckboy::engine::bakeDirectionInProcess(job.source, job.dest, job.in, job.out, job.bounce,
                                                                    1920, &dirProgress_, &dirCancel_, &why, &made);
        dirResult_ = result;
        dirWhy_ = why;
        dirMade_ = made;
        dirFinished_ = true;
      });
      return;
    }
  }

  // -- Rendered shells (pocket-skins/devices.py, TALL family) --
  //
  // A shell is a photograph of the device straight down, rendered in Blender
  // from Pocket's own layout (72 mm wide, 156 tall at u = 1 mm), with the
  // screens left dark. Pocket draws the picture, the cue list, the header and
  // button presses into it. A phone taller or shorter than 156 mm of layout
  // stretches only a band through the middle of the cue list, which holds
  // nothing but the bezel's straight sides.

  // bold: the face prints its legends heavier (index.txt "r g b bold"; Terrazzo,
  // where thin type was lost in the speckle -- James 11-26)
  struct ShellInfo { std::string slug, name; Ink ink; bool bold = false; };

  void loadShells() {
    size_t n = 0;
    char* index = static_cast<char*>(SDL_LoadFile("data/pocket-shells/index.txt", &n));
    if (!index) return;
    std::istringstream in(std::string(index, n));
    SDL_free(index);
    std::string line;
    while (std::getline(in, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      const std::size_t a = line.find('\t'), b = a == std::string::npos ? a : line.find('\t', a + 1);
      if (b == std::string::npos) continue;
      ShellInfo info;
      info.slug = line.substr(0, a);
      info.name = line.substr(a + 1, b - a - 1);
      int cr = 46, cg = 46, cb = 70;
      std::sscanf(line.c_str() + b + 1, "%d %d %d", &cr, &cg, &cb);
      info.ink = {static_cast<Uint8>(cr), static_cast<Uint8>(cg), static_cast<Uint8>(cb)};
      info.bold = line.find(" bold", b) != std::string::npos;
      shells_.push_back(info);
    }
    size_t m = 0;
    const char* state = SDL_getenv("DECKBOY_STATE_DIR");
    if (char* saved = static_cast<char*>(SDL_LoadFile((std::string(state ? state : ".") + "/pocket_shell.txt").c_str(), &m))) {
      std::string want(saved, m);
      SDL_free(saved);
      while (!want.empty() && (want.back() == '\n' || want.back() == '\r' || want.back() == ' ')) want.pop_back();
      setShell(want);
    }
  }

  // A shell's colours, read off its picture at known places of the TALLAPP
  // layout: the body beside the list, the pad's arm, GO, a pill, the
  // screen's frame.
  struct ShellPalette { bool valid = false; Ink shell, shade, bezel, pad, button, buttonLit, pill, print; };
  static ShellPalette samplePalette(const std::vector<std::uint8_t>& px, int w, int h) {
    ShellPalette p;
    const float k = static_cast<float>(w) / 72.0f;
    const float margin = std::max(0.0f, (static_cast<float>(h) / k - 156.0f) / 2);
    auto at = [&](float ux, float uy) {
      long sum[3] = {0, 0, 0}, n = 0;
      const int cx = static_cast<int>(ux * k), cy = static_cast<int>((uy + margin) * k), rad = std::max(1, static_cast<int>(k * 0.4f));
      for (int y = cy - rad; y <= cy + rad; ++y) {
        for (int x = cx - rad; x <= cx + rad; ++x) {
          if (x < 0 || y < 0 || x >= w || y >= h) continue;
          const std::uint8_t* q = px.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)) * 4;
          sum[0] += q[0]; sum[1] += q[1]; sum[2] += q[2]; ++n;
        }
      }
      if (!n) return Ink {128, 128, 128};
      return Ink {static_cast<Uint8>(sum[0] / n), static_cast<Uint8>(sum[1] / n), static_cast<Uint8>(sum[2] / n)};
    };
    if (w <= 0 || h <= 0 || px.size() < static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4) return p;
    p.shell = mixInk(at(0.8f, 80), at(71.2f, 80), 0.5f);
    p.shade = mixInk(p.shell, Ink {0, 0, 0}, 0.25f);
    p.bezel = at(36, 3.5f);
    p.pad = at(17, 102);
    p.button = at(53, 106.6f);
    p.buttonLit = mixInk(p.button, Ink {255, 255, 255}, 0.3f);
    p.pill = at(24, 131.1f);
    p.print = lumaOf(p.shell) > 0.45f ? mixInk(p.shell, Ink {0, 0, 0}, 0.7f) : mixInk(p.shell, Ink {255, 255, 255}, 0.75f);
    p.valid = true;
    return p;
  }

  // "" is the flat drawn chrome (the theme's own colours).
  void setShell(const std::string& slug) {
    if (shellTex_) {
      SDL_DestroyTexture(shellTex_);
      shellTex_ = nullptr;
    }
    if (shellWideTex_) {
      SDL_DestroyTexture(shellWideTex_);
      shellWideTex_ = nullptr;
    }
    shell_.clear();
    const auto it = std::find_if(shells_.begin(), shells_.end(), [&](const ShellInfo& s) { return s.slug == slug; });
    if (!slug.empty() && it != shells_.end()) {
#if defined(DECKBOY_INPROC_DECODE)
      // libav reads files, and an Android app's assets are not files: copy it out once.
      const char* root = SDL_getenv("DECKBOY_ROOT");
      const std::string file = std::string(root ? root : ".") + "/data/pocket-shells/" + slug + ".jpg";
      // Copied every time it is chosen (150 KB): a copy kept from an older
      // install showed the old face after an update.
      {
        size_t n = 0;
        if (void* bytes = SDL_LoadFile(("data/pocket-shells/" + slug + ".jpg").c_str(), &n)) {
          SDL_CreateDirectory(file.substr(0, file.find_last_of('/')).c_str());
          SDL_SaveFile(file.c_str(), bytes, n);
          SDL_free(bytes);
        }
      }
      int w = 0, h = 0;
      std::vector<std::uint8_t> rgba;
      if (deckboy::libav::decodeImageRgba(file, w, h, rgba) && w > 0 && h > 0) {
        shellTex_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w, h);
        if (shellTex_) {
          SDL_UpdateTexture(shellTex_, nullptr, rgba.data(), w * 4);
          SDL_SetTextureScaleMode(shellTex_, SDL_SCALEMODE_LINEAR);   // a photograph, drawn smaller than it is
          shellW_ = w;
          shellH_ = h;
          shell_ = slug;
          shellInk_ = it->ink;
          shellBold_ = it->bold;
          shellPal_ = samplePalette(rgba, w, h);
        }
      } else {
        SDL_Log("pocket: could not read the shell %s", file.c_str());
      }
      // and its face on its side, where it has one (wide-<slug>.jpg)
      {
        const std::string wideFile = std::string(root ? root : ".") + "/data/pocket-shells/wide-" + slug + ".jpg";
        size_t n = 0;
        if (void* bytes = SDL_LoadFile(("data/pocket-shells/wide-" + slug + ".jpg").c_str(), &n)) {
          SDL_SaveFile(wideFile.c_str(), bytes, n);
          SDL_free(bytes);
          int ww = 0, wh = 0;
          std::vector<std::uint8_t> wrgba;
          if (deckboy::libav::decodeImageRgba(wideFile, ww, wh, wrgba) && ww > 0 && wh > 0) {
            shellWideTex_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, ww, wh);
            if (shellWideTex_) {
              SDL_UpdateTexture(shellWideTex_, nullptr, wrgba.data(), ww * 4);
              SDL_SetTextureScaleMode(shellWideTex_, SDL_SCALEMODE_LINEAR);
              shellWideW_ = ww;
              shellWideH_ = wh;
            }
          }
        }
      }
#endif
    }
    text_.clear();   // the header's ink changed
    const char* state = SDL_getenv("DECKBOY_STATE_DIR");
    const std::string text = shell_ + "\n";
    SDL_SaveFile((std::string(state ? state : ".") + "/pocket_shell.txt").c_str(), text.data(), text.size());
  }

  void stepShell(int by) {
    // -1 is the flat chrome, then each shell in order
    int i = -1;
    for (std::size_t k = 0; k < shells_.size(); ++k) if (shells_[k].slug == shell_) i = static_cast<int>(k);
    const int count = static_cast<int>(shells_.size()) + 1;
    i = ((i + 1 + by) % count + count) % count - 1;
    setShell(i < 0 ? std::string() : shells_[static_cast<std::size_t>(i)].slug);
  }

  // The rendered face covers the portrait show screen; editing pages and
  // landscape have their own shapes and draw the flat chrome.
  // a rendered face for the way the phone is held: TALLAPP upright, WIDEAPP on its side
  bool platePresent() const {
    if (compact_) return false;   // the compact face is drawn flat
    return landscape_ ? shellWideTex_ != nullptr : shellTex_ != nullptr;
  }
  bool shellFace() const { return platePresent() && !editing_; }

  // WIDEAPP (pocket-skins devices.py --wideplate): Pocket's landscape show
  // layout, 72 units tall and 156 wide, with 14 units of plastic past it at
  // the left and the right. The band of columns 60..96 runs through the
  // middle of the program and list windows and stretches (or squeezes) to
  // the phone's width; the right-hand part is anchored to the right edge.
  void drawShellWide() {
    SDL_Renderer* r = renderer_;
    fillRect(r, kBlack, {0, 0, pxW_, pxH_});
    const float u = unit_;
    // The plate is 184 units across (Pocket's 156 plus 14 of plastic at each
    // end) and 72 + 2 x 14 tall: Pocket's 72-unit band, with plastic running
    // on above and below it for a status bar or a gesture bar, as the upright
    // plate runs on past its ends. (A plate rendered before 0.99.432 is just
    // the band, 72 tall; its edge is then stretched over those bars.)
    const float k = static_cast<float>(shellWideW_) / 184.0f;         // plate pixels per unit
    const float plateUnits = 184.0f;
    const float margin = std::max(0.0f, (plateUnits - 156.0f) / 2);
    const float bandTop = std::max(0.0f, (static_cast<float>(shellWideH_) / k - 72.0f) / 2) * k;   // plate pixels above the band
    const float bandH = 72.0f * k;
    const float wide = safe_.w / u;
    const float sy = safe_.h / bandH;   // screen pixels per plate pixel, down
    // Each part is drawn three times over: the band in the safe area, and the
    // plastic above and below it over the status bar and the gesture bar, at
    // the band's own scale (stretched only where the plate runs out).
    auto part = [&](float fromLayout, float toLayout, float atLayout, float widthLayout) {
      const float sx = (fromLayout + margin) * k, sw = (toLayout - fromLayout) * k;
      const float dx = safe_.x + atLayout * u, dw = widthLayout * u;
      const SDL_FRect src {sx, bandTop, sw, bandH};
      const SDL_FRect dst {dx, safe_.y, dw, safe_.h};
      SDL_RenderTexture(r, shellWideTex_, &src, &dst);
      if (safe_.y > 0) {
        const float want = safe_.y / sy;
        const float have = bandTop > 0 ? std::min(want, bandTop) : k;
        const SDL_FRect top {sx, bandTop > 0 ? bandTop - have : 0.0f, sw, have};
        const SDL_FRect above {dx, 0, dw, safe_.y};
        SDL_RenderTexture(r, shellWideTex_, &top, &above);
      }
      const float below = pxH_ - (safe_.y + safe_.h);
      if (below > 0) {
        const float bandEnd = bandTop + bandH;
        const float spare = static_cast<float>(shellWideH_) - bandEnd;
        const float want = below / sy;
        const float have = spare > 0 ? std::min(want, spare) : k;
        const SDL_FRect bottom {sx, spare > 0 ? bandEnd : static_cast<float>(shellWideH_) - k, sw, have};
        const SDL_FRect under {dx, safe_.y + safe_.h, dw, below};
        SDL_RenderTexture(r, shellWideTex_, &bottom, &under);
      }
    };
    const float cutLeft = 60.0f, cutRight = 96.0f;
    const float right = 156.0f - cutRight;   // 60: anchored to the right edge
    if (wide < cutLeft + right) {
      part(-margin, 156.0f + margin, -margin, wide + 2 * margin);   // too narrow to cut: squeeze it whole
      return;
    }
    part(-margin, cutLeft, -margin, cutLeft + margin);
    part(cutRight, 156.0f + margin, wide - right, right + margin);
    part(cutLeft, cutRight, cutLeft, wide - right - cutLeft);
  }

  std::string shellName() const {
    for (const ShellInfo& s : shells_) if (s.slug == shell_) return s.name;
    return "Flat";
  }

  void drawShell() {
    SDL_Renderer* r = renderer_;
    fillRect(r, kBlack, {0, 0, pxW_, pxH_});
    const float u = unit_;
    // The plate is the app's face (pocket-skins TALLAPP): 72 wide, Pocket's
    // 156-unit show layout with plastic running on past its top and bottom,
    // which fills a camera cut-out and a gesture bar. The band through the
    // cue list (66 to 105.5 in the layout) stretches to fit the phone.
    const float k = static_cast<float>(shellW_) / 72.0f;          // plate pixels per unit
    const float plateUnits = static_cast<float>(shellH_) / k;     // 184
    const float margin = std::max(0.0f, (plateUnits - 156.0f) / 2);
    const float tall = safe_.h / u;
    auto part = [&](float fromLayout, float toLayout, float atLayout, float heightLayout) {
      const SDL_FRect src {0, (fromLayout + margin) * k, static_cast<float>(shellW_), (toLayout - fromLayout) * k};
      const SDL_FRect dst {safe_.x, safe_.y + atLayout * u, safe_.w, heightLayout * u};
      SDL_RenderTexture(r, shellTex_, &src, &dst);
    };
    const float cutTop = 66.0f, cutBottom = 105.5f;   // the stretchable band, in the layout's units
    const float below = 156.0f - cutBottom;            // 50.5: the list's foot and the button strip
    if (tall < cutTop + below) {
      part(-margin, 156.0f + margin, -margin, tall + 2 * margin);   // too short to cut: squeeze it whole
      return;
    }
    part(-margin, cutTop, -margin, cutTop + margin);
    part(cutBottom, 156.0f + margin, tall - below, below + margin);
    part(cutTop, cutBottom, cutTop, tall - below - cutTop);
  }

  // The shell's buttons are in the picture; a press darkens the one pressed,
  // and BLACK shows red while the output is blacked out.
  void drawShellPresses() {
    SDL_Renderer* r = renderer_;
    const float u = unit_;
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    auto dim = [&](const SDL_FRect& rect, float radius) { fillRoundAlpha(r, kBlack, 0.35f, rect, radius); };
    const float arm = 13 * u, half = 4.6f * u;
    const SDL_FPoint c = padCentre_;
    switch (pressed_) {
      case Pressed::Up: dim({c.x - half, c.y - arm, 2 * half, arm - half}, 1.2f * u); break;
      case Pressed::Down: dim({c.x - half, c.y + half, 2 * half, arm - half}, 1.2f * u); break;
      case Pressed::Left: dim({c.x - arm, c.y - half, arm - half, 2 * half}, 1.2f * u); break;
      case Pressed::Right: dim({c.x + half, c.y - half, arm - half, 2 * half}, 1.2f * u); break;
      case Pressed::Go: dim({goCentre_.x - 7.5f * u, goCentre_.y - 7.5f * u, 15 * u, 15 * u}, 7.5f * u); break;
      case Pressed::Back: dim({backCentre_.x - 6 * u, backCentre_.y - 6 * u, 12 * u, 12 * u}, 6 * u); break;
      case Pressed::Menu: dim(menuPill_, 2 * u); break;
      case Pressed::Black: dim(blackPill_, 2 * u); break;
      default: break;
    }
    if (pillLit()) fillRoundAlpha(r, Ink {220, 30, 30}, 0.6f, blackPill_, 2 * u);
    // the face leaves this pill unlabelled: it does what you chose
    // ...printed as the face prints MENU: the same type, size, ink and place
    // (centred 4.4 mm below the pill's centre)
    const SDL_FRect label {blackPill_.x - 4 * u, blackPill_.y + blackPill_.h / 2 + 4.4f * u - 1.5f * u, blackPill_.w + 8 * u, 3 * u};
    text_.draw(printFont_ ? printFont_ : pixelSmall_, pillName(pill_), shellInk_, label, true);
    if (shellBold_) {   // as heavy as the face's own MENU: drawn again a hair to the right
      text_.draw(printFont_ ? printFont_ : pixelSmall_, pillName(pill_), shellInk_,
                 {label.x + std::max(1.0f, 0.12f * u), label.y, label.w, label.h}, true);
    }
  }

  // -- Adding media: the system picker --
  //
  // Android's own picker (Gallery, Files, Drive): the phone gives Pocket the
  // files picked and nothing else, so Pocket never asks to read every photo.

  static void SDLCALL picked(void* self, const char* const* files, int) {
    auto* p = static_cast<Pocket*>(self);
    std::lock_guard<std::mutex> hold(p->pickLock_);
    p->pickerOpen_ = false;
    if (!files) return;   // an error; nothing picked
    for (const char* const* f = files; *f; ++f) p->picks_.emplace_back(*f);
  }

  void openPicker() {
    {
      std::lock_guard<std::mutex> hold(pickLock_);
      if (pickerOpen_) return;
      pickerOpen_ = true;
    }
    static const SDL_DialogFileFilter kFilters[] = {
        {"Video, pictures, sound and PDF decks",
         "mp4;mov;m4v;mkv;webm;avi;mxf;jpg;jpeg;png;heic;heif;webp;gif;mp3;wav;m4a;aac;flac;ogg;pdf"},
    };
    SDL_ShowOpenFileDialog(&Pocket::picked, this, window_, kFilters, 1, nullptr, true);
  }

  // Main thread: turn what was picked into cues.
  void takePicks() {
    std::vector<std::string> picks;
    {
      std::lock_guard<std::mutex> hold(pickLock_);
      picks.swap(picks_);
    }
    bool show = false;
    {
      std::lock_guard<std::mutex> hold(pickLock_);
      if (!pickerOpen_ && !picks.empty()) { show = pickingShow_; pickingShow_ = false; }
      else if (!pickerOpen_) pickingShow_ = false;
    }
    bool ndi = false;
    {
      std::lock_guard<std::mutex> hold(pickLock_);
      if (!pickerOpen_) { ndi = pickingNdi_ && !picks.empty(); pickingNdi_ = false; }
    }
    if (ndi) {   // NDI's library, picked in MENU > OUTPUT > NDI
      const std::string problem = installNdiLibrary(picks.front());
      notice_ = problem.empty() ? deckboy::core::i18n::format("NDI library added ({1})", {ndiVersion_})
                                : deckboy::core::i18n::translate(problem);
      noticeUntil_ = SDL_GetTicks() + 5000;
      buzz(problem.empty() ? "lock" : "end");
      return;
    }
    for (const std::string& uri : picks) {
      if (show) importShow(uri);
      else addPicked(uri);
    }
  }

  void addPicked(const std::string& uri) {
    std::string name, mime;
#if defined(SDL_PLATFORM_ANDROID)
    name = bridgeString("displayName", uri);
    mime = bridgeString("mimeType", uri);
    bridgeKeepAccess(uri);
#endif
    if (name.empty()) name = uri.substr(uri.find_last_of('/') + 1);
    const std::string stem = name.substr(0, name.find_last_of('.'));
    const std::size_t before = cues_.size();
    if (mime == "application/pdf" || endsWithNoCase(name, ".pdf")) {
      addPdf(uri, stem);
    } else if (std::optional<Cue> probed = deckboy::core::media::probeCue(dbfs::path(uri))) {
      Cue cue = std::move(*probed);
      cue.path = uri;
      cue.name = stem;
      if (mime.rfind("image/", 0) == 0) cue.kind = CueKind::Image;
      else if (mime.rfind("audio/", 0) == 0) cue.kind = CueKind::Audio;
      if (cue.kind == CueKind::Image) cue.stillDurationSeconds = 0.0;
      cue.pauseOnLastFrame = true;
      cue.id = "pocket-" + std::to_string(++nextId_);
      applyDefaults(cue);   // what new cues start with (MENU > SHOW)
      cues_.push_back(std::move(cue));
    } else {
      SDL_Log("pocket: could not read %s (%s)", name.c_str(), uri.c_str());
      notice_ = deckboy::core::i18n::format("Could not read {1}", {name});
      noticeUntil_ = SDL_GetTicks() + 4000;
    }
    if (cues_.size() > before) {
      notice_ = cues_.size() - before == 1 ? deckboy::core::i18n::format("Added {1}", {stem})
                                          : deckboy::core::i18n::format("Added {1} cues from {2}", {std::to_string(cues_.size() - before), stem});
      noticeUntil_ = SDL_GetTicks() + 3000;
      select(static_cast<int>(before));
    }
  }

  // A PDF deck: every page rendered once, now, by Android's own PDF engine,
  // into an image cue per page -- the desk's import, on the phone.
  void addPdf(const std::string& uri, const std::string& stem) {
#if defined(SDL_PLATFORM_ANDROID)
    const char* root = SDL_getenv("DECKBOY_STATE_DIR");
    const std::string dir = joinPath(root ? root : ".", "slides/deck-" + std::to_string(++nextId_));
    const int pages = bridgeRenderPdf(uri, dir, 1920);
    if (pages <= 0) {
      notice_ = deckboy::core::i18n::format("Could not open the PDF {1}", {stem});
      noticeUntil_ = SDL_GetTicks() + 4000;
      return;
    }
    for (int i = 1; i <= pages; ++i) {
      char file[32];
      std::snprintf(file, sizeof file, "page-%03d.png", i);
      const std::string path = joinPath(dir, file);
      std::optional<Cue> probed = deckboy::core::media::probeCue(dbfs::path(path));
      Cue cue = probed ? std::move(*probed) : Cue {};
      cue.kind = CueKind::Image;
      cue.path = path;
      cue.name = stem + "  " + std::to_string(i) + "/" + std::to_string(pages);
      cue.stillDurationSeconds = 0.0;
      cue.pauseOnLastFrame = true;
      cue.id = "pocket-" + std::to_string(++nextId_);
      applyDefaults(cue);   // what new cues start with (MENU > SHOW)
      cues_.push_back(std::move(cue));
    }
#else
    (void) uri;
    notice_ = deckboy::core::i18n::format("PDF decks open on the phone: {1}", {stem});
    noticeUntil_ = SDL_GetTicks() + 3000;
#endif
  }

  // -- Input --

  void press(Pressed p) {
    pressed_ = p;
    pressedUntil_ = SDL_GetTicks() + 160;
    switch (p) {   // each control its own feel (PocketBridge.haptic)
      case Pressed::Go: buzz("go"); break;
      case Pressed::Back: buzz("back"); break;
      case Pressed::Up: case Pressed::Down: case Pressed::Left: case Pressed::Right: buzz("pad"); break;
      case Pressed::Black: buzz("black"); break;
      case Pressed::Menu: buzz("menu"); break;
      default: break;
    }
  }

  // Returns true when the press must do nothing else.
  // The codes are typed on MENU > PHONE > ABOUT only (seals B and T,
  // core/seal.hpp), where the shell's buttons do nothing else.
  bool codeKey(Pressed p) {
    if (aboutPage() && nookOpen_ && nookShow_ >= 0 && (p == Pressed::Left || p == Pressed::Right)) {
      turnNookPage(p == Pressed::Left ? -1 : 1);
      return true;
    }
    return aboutPage() && codeKey2(p);
  }

  // Seal B (core/seal.hpp): the shell's buttons spell letters, and the last
  // seven are checked against the stretched hash, off the main thread (a
  // check takes a moment on a phone). Nothing here says what opens it.
  static char letterOfButton(Pressed p) {
    switch (p) {
      case Pressed::Go: return 'a';
      case Pressed::Back: return 'b';
      case Pressed::Up: return 'c';
      case Pressed::Down: return 'd';
      case Pressed::Left: return 'e';
      case Pressed::Right: return 'f';
      case Pressed::Black: return 'g';
      case Pressed::Menu: return 'h';
      default: return 0;
    }
  }

  bool codeKey2(Pressed p) {
    const char letter = letterOfButton(p);
    if (!letter) return false;
    const Uint64 now = SDL_GetTicks();
    if (now - code2LastMs_ > 3000) code2Letters_.clear();
    code2LastMs_ = now;
    code2Letters_ += letter;
    if (code2Letters_.size() > deckboy::core::seal::kTLength) code2Letters_.erase(0, 1);
    if (code2Letters_.size() >= deckboy::core::seal::kMLength && !seal2Check_.valid()) {
      const std::string letters = code2Letters_;
      seal2Check_ = std::async(std::launch::async, [letters]() {
        SealFound found;
        const std::string m = deckboy::core::seal::notesSpelling(letters.substr(letters.size() - deckboy::core::seal::kMLength));
        if (deckboy::core::seal::opensM(m)) {
          found.openedM = true;
          found.keyM = deckboy::core::seal::keyM(m);
        }
        if (letters.size() < deckboy::core::seal::kBLength) return found;
        const std::string b = letters.substr(letters.size() - deckboy::core::seal::kBLength);
        if (deckboy::core::seal::opensB(b)) found.keyB = deckboy::core::seal::keyB(b);
        const std::string t = deckboy::core::seal::deskSpelling(letters);
        if (deckboy::core::seal::opensT(t)) {
          found.openedT = true;
          found.keyT = deckboy::core::seal::keyT(t);
        }
        return found;
      });
    }
    return false;
  }

  // Each frame: a seal check that has come back.
  void serviceSeal2() {
    if (!seal2Check_.valid() || seal2Check_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    const SealFound found = seal2Check_.get();
    bool opened = false;
    for (std::uint8_t b : found.keyB) opened = opened || b != 0;
    if (opened) {
      code2Letters_.clear();
      sealBKey_ = deckboy::core::Sha256::hex(found.keyB);
      openPlinth();
    }
    if (found.openedT) {
      code2Letters_.clear();
      sealTKey_ = deckboy::core::Sha256::hex(found.keyT);
      openVat();
    }
    if (found.openedM) {
      code2Letters_.clear();
      sealMKey_ = deckboy::core::Sha256::hex(found.keyM);
      openHeldSealM();
      saveUnlocks();
      nookOpen_ = deckboy::extras::nook::isOpen();
      nookShow_ = -1;
      buzz("go");
    }
  }

  void openHeldSealM() {
    if (sealMKey_.size() != 64) return;
    std::array<std::uint8_t, 32> key {};
    for (std::size_t i = 0; i < key.size(); ++i) key[i] = static_cast<std::uint8_t>(std::stoi(sealMKey_.substr(i * 2, 2), nullptr, 16));
    deckboy::extras::openSeal("m", key);
  }

  // ── Seal M's notes (extras/nook) on MENU > PHONE > ABOUT ──
  // Its sound goes to the phone's speaker on a stream of its own, like the
  // shell's sounds: never the output or a recording.
  void stopNook() {
    if (nookStream_) SDL_ClearAudioStream(nookStream_);
    nookPlaying_ = -1;
    nookLoading_ = -1;
    nookTake_.reset();
  }
  void closeNook() {
    stopNook();
    nookOpen_ = false;
    nookShow_ = -1;
    if (nookTexture_) SDL_DestroyTexture(nookTexture_);
    nookTexture_ = nullptr;
    nookTexItem_ = nookTexPage_ = -1;
  }
  void serviceNook() {
    if (nookOpen_ && !aboutPage()) closeNook();
    if (nookLoading_ >= 0 && nookTake_ && nookTake_->done.load()) {
      const int item = nookLoading_;
      nookLoading_ = -1;
      std::shared_ptr<NookTake> take = std::move(nookTake_);
      if (take->ok && !take->pcm.empty()) {
        if (!nookStream_) {
          SDL_AudioSpec spec {};
          spec.freq = 48000;
          spec.format = SDL_AUDIO_S16;
          spec.channels = 2;
          nookStream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
        }
        if (nookStream_) {
          SDL_ClearAudioStream(nookStream_);
          SDL_PutAudioStreamData(nookStream_, take->pcm.data(), static_cast<int>(take->pcm.size() * sizeof(std::int16_t)));
          SDL_FlushAudioStream(nookStream_);
          SDL_ResumeAudioStreamDevice(nookStream_);
          nookPlaying_ = item;
        }
      }
    }
    if (nookPlaying_ >= 0 && nookStream_ && SDL_GetAudioStreamQueued(nookStream_) <= 0) nookPlaying_ = -1;
  }
  void playNook(int item) {
    const bool again = nookPlaying_ == item || nookLoading_ == item;
    stopNook();
    if (again) return;
    auto take = std::make_shared<NookTake>();
    nookTake_ = take;
    nookLoading_ = item;
    if (deckboy::extras::nook::chip(item)) {
      take->pcm = deckboy::dmg::render(deckboy::dmg::startupJingle(), 0.11f, 48000);
      take->ok = true;
      take->done.store(true);
      return;
    }
    std::thread([take, item] {
      std::vector<std::uint8_t> bytes;
      if (deckboy::extras::nook::sound(item, bytes)) {
#if DECKBOY_INPROC_DECODE
        take->ok = deckboy::libav::decodeAudioS16Stereo(bytes.data(), bytes.size(), 48000, take->pcm);
#endif
      }
      take->done.store(true);
    }).detach();
  }
  void saveNook(int item) {
    namespace nook = deckboy::extras::nook;
    std::vector<std::uint8_t> bytes;
    if (!nook::document(item, bytes)) return;
#if defined(SDL_PLATFORM_ANDROID)
    // Written to the app's own cache, then copied into Downloads by Android's
    // MediaStore (no permission needed) and offered to the share sheet.
    const char* state = SDL_getenv("DECKBOY_STATE_DIR");
    const std::string temp = std::string(state ? state : ".") + "/" + nook::fileName(item);
    SDL_SaveFile(temp.c_str(), bytes.data(), bytes.size());
    const std::string where = bridgeString("saveToDownloads", temp);
    std::remove(temp.c_str());
#else
    const char* folder = SDL_GetUserFolder(SDL_FOLDER_DOWNLOADS);
    const std::string where = std::string(folder ? folder : "./") + nook::fileName(item);
    if (!SDL_SaveFile(where.c_str(), bytes.data(), bytes.size())) return;
#endif
    notice_ = where.empty() ? deckboy::core::i18n::format(nook::text(nook::Text::NotSaved), {nook::fileName(item)})
                            : deckboy::core::i18n::format(nook::text(nook::Text::SavedPhone), {nook::fileName(item)});
    noticeUntil_ = SDL_GetTicks() + 3000;
  }
  bool ensureNookTexture() {
    if (nookTexture_ && nookTexItem_ == nookShow_ && nookTexPage_ == nookPage_) return true;
    if (nookTexture_) SDL_DestroyTexture(nookTexture_);
    nookTexture_ = nullptr;
    nookTexItem_ = nookShow_;
    nookTexPage_ = nookPage_;
    std::vector<std::uint8_t> png;
    if (!deckboy::extras::nook::page(nookShow_, nookPage_, png)) return false;
    SDL_Surface* surface = SDL_LoadSurface_IO(SDL_IOFromConstMem(png.data(), png.size()), true);
    if (!surface) return false;
    nookTexture_ = SDL_CreateTextureFromSurface(renderer_, surface);
    nookTexW_ = surface->w;
    nookTexH_ = surface->h;
    SDL_DestroySurface(surface);
    if (nookTexture_) SDL_SetTextureScaleMode(nookTexture_, SDL_SCALEMODE_LINEAR);
    return nookTexture_ != nullptr;
  }
  void turnNookPage(int by) {
    const int count = deckboy::extras::nook::pages(nookShow_);
    nookPage_ = std::clamp(nookPage_ + by, 0, std::max(0, count - 1));
    menuScroll_ = 0;
  }
  void drawNook(float lx, float lw, float& y) {
    namespace nook = deckboy::extras::nook;
    const float u = unit_;
    if (nookShow_ >= 0) {
      const int count = nook::pages(nookShow_);
      text_.draw(pixel_, nook::name(nookShow_), kDeep, {lx, y, lw, 5 * u});
      y += 6 * u;
      const float bw = (lw - 2 * u) / 3;
      button({lx, y, bw, 6 * u}, nook::text(nook::Text::Back), [this] { nookShow_ = -1; menuScroll_ = 0; });
      if (nookPage_ > 0) button({lx + bw + u, y, bw, 6 * u}, "<", [this] { turnNookPage(-1); });
      if (nookPage_ + 1 < count) button({lx + 2 * (bw + u), y, bw, 6 * u}, ">", [this] { turnNookPage(1); });
      y += 7 * u;
      text_.draw(mono_, deckboy::core::i18n::format(nook::text(nook::Text::Page), {std::to_string(nookPage_ + 1), std::to_string(count)}),
                 kDark, {lx, y, lw, 4.5f * u});
      y += 5.5f * u;
      if (ensureNookTexture() && nookTexW_ > 0) {
        const float h = lw * static_cast<float>(nookTexH_) / static_cast<float>(nookTexW_);
        const SDL_FRect dst {lx, y, lw, h};
        SDL_RenderTexture(renderer_, nookTexture_, nullptr, &dst);
        y += h + u;
      }
      return;
    }
    text_.draw(pixel_, nook::text(nook::Text::Title), kDeep, {lx, y, lw, 5 * u});
    y += 6.5f * u;
    for (int i = 0; i < nook::count(); ++i) {
      const int secs = static_cast<int>(std::lround(nook::seconds(i)));
      char length[16];
      std::snprintf(length, sizeof(length), "%d:%02d", secs / 60, secs % 60);
      text_.draw(mono_, std::string(nook::name(i)) + "  " + length, kDark, {lx, y, lw, 4.5f * u});
      y += 5 * u;
      const float bw = (lw - 2 * u) / 3;
      const bool sounding = nookPlaying_ == i || nookLoading_ == i;
      button({lx, y, bw, 6 * u}, nook::text(sounding ? nook::Text::Stop : nook::Text::Play), [this, i] { playNook(i); });
      button({lx + bw + u, y, bw, 6 * u}, nook::text(nook::Text::Show), [this, i] { nookShow_ = i; nookPage_ = 0; menuScroll_ = 0; });
      button({lx + 2 * (bw + u), y, bw, 6 * u}, nook::text(nook::Text::Save), [this, i] { saveNook(i); });
      y += 7.5f * u;
    }
    button({lx, y, lw, 6 * u}, nook::text(nook::Text::Close), [this] { closeNook(); menuScroll_ = 0; });
    y += 7 * u;
  }

  // Seal B opened: the key opens the source's strings, which also name it.
  std::string plinthLabel_;
  void openHeldSealB() {
    if (sealBKey_.size() != 64) return;
    std::array<std::uint8_t, 32> key {};
    for (std::size_t i = 0; i < key.size(); ++i) key[i] = static_cast<std::uint8_t>(std::stoi(sealBKey_.substr(i * 2, 2), nullptr, 16));
    deckboy::extras::openSeal("b", key);
    if (const auto* g = deckboy::extras::findGenerator("plinth")) {
      plinthLabel_ = g->name.substr(0, g->name.find(" ("));
      for (auto& ch : plinthLabel_) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    }
  }
  void openPlinth() {
    openHeldSealB();
    if (plinthOpen_) {
      notice_ = deckboy::core::i18n::format("{1} is in MENU > SOURCES", {plinthLabel_});
      noticeUntil_ = SDL_GetTicks() + 3000;
      return;
    }
    plinthOpen_ = true;
    saveUnlocks();
    addGenerator("plinth");
    notice_ = deckboy::core::i18n::format("{1} UNLOCKED", {plinthLabel_});
    noticeUntil_ = SDL_GetTicks() + 4000;
    buzz("go");
  }



  // Seal T opened: the same, for its source.
  std::string vatLabel_;
  void openHeldSealT() {
    if (sealTKey_.size() != 64) return;
    std::array<std::uint8_t, 32> key {};
    for (std::size_t i = 0; i < key.size(); ++i) key[i] = static_cast<std::uint8_t>(std::stoi(sealTKey_.substr(i * 2, 2), nullptr, 16));
    deckboy::extras::openSeal("t", key);
    if (const auto* g = deckboy::extras::findGenerator("vat")) {
      vatLabel_ = g->name.substr(0, g->name.find(" ("));
      for (auto& ch : vatLabel_) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    }
  }
  void openVat() {
    openHeldSealT();
    vatOpen_ = true;
    saveUnlocks();
    addGenerator("vat");
    if (selected_ >= 0 && selected_ < static_cast<int>(cues_.size())) {
      cues_[static_cast<std::size_t>(selected_)].name = deckboy::extras::vat::text(deckboy::extras::vat::Text::CueName);
    }
    notice_ = deckboy::core::i18n::format("{1} UNLOCKED", {vatLabel_});
    noticeUntil_ = SDL_GetTicks() + 4000;
    buzz("go");
  }

  void saveUnlocks() {
    const char* state = SDL_getenv("DECKBOY_STATE_DIR");
    const std::string text = std::string("vat\t") + (vatOpen_ ? "1" : "0") + "\nplinth\t" + (plinthOpen_ ? "1" : "0") + "\nlava\t" + (lavaFound_ ? "1" : "0") + "\nseal_b\t" + sealBKey_ + "\nseal_t\t" + sealTKey_ + "\nseal_m\t" + sealMKey_ + "\n";
    SDL_SaveFile((std::string(state ? state : ".") + "/pocket_unlocks.txt").c_str(), text.data(), text.size());
  }

  // ── The splash: the desk's art in the picture window while Pocket wakes ──
  //
  // One of the desk's as-made splash pieces (data/pocket-splash: phone-size
  // copies), the name and version on the header, and the desk's loading lines
  // in the list (core/loading_quips.hpp), for a couple of seconds or until a
  // tap. Off with SPLASH on MENU > PHONE, as on the desk.

  static constexpr Uint64 kSplashMs = 1000;   // James 11-20: "all in a second" (the tuning in)

  bool splashing() const { return splashTex_ && SDL_GetTicks() < splashUntil_; }
  // After the tuning: the picture holds a beat, then fades out fuzzily onto
  // the face (James 11-20). Pocket is usable all the while.
  static constexpr Uint64 kSplashHoldMs = 1100, kSplashFadeMs = 650;   // James 11-20: "hold the splash a tad longer"
  bool splashEnding() const {
    const Uint64 now = SDL_GetTicks();
    return splashTex_ && splashUntil_ != 0 && now >= splashUntil_ && now < splashUntil_ + kSplashHoldMs + kSplashFadeMs &&
           !splashChannels_.empty();
  }

  // A JPEG from the app's assets as a texture (assets are not files on
  // Android, and libav reads files: copied out first, as the shells are).
  SDL_Texture* loadAssetJpeg(const std::string& rel) {
#if defined(DECKBOY_INPROC_DECODE)
    const char* root = SDL_getenv("DECKBOY_ROOT");
    const std::string file = std::string(root ? root : ".") + "/" + rel;
    {
      size_t n = 0;
      if (void* bytes = SDL_LoadFile(rel.c_str(), &n)) {
        SDL_CreateDirectory(file.substr(0, file.find_last_of('/')).c_str());
        SDL_SaveFile(file.c_str(), bytes, n);
        SDL_free(bytes);
      }
    }
    int w = 0, h = 0;
    std::vector<std::uint8_t> rgba;
    if (!deckboy::libav::decodeImageRgba(file, w, h, rgba) || w <= 0 || h <= 0) return nullptr;
    SDL_Texture* t = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w, h);
    if (t) {
      SDL_UpdateTexture(t, nullptr, rgba.data(), w * 4);
      SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
      SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    }
    return t;
#else
    (void)rel;
    return nullptr;
#endif
  }

  void loadSplash() {
    if (!splashOn_) return;
    size_t n = 0;
    char* index = static_cast<char*>(SDL_LoadFile("data/pocket-splash/index.txt", &n));
    if (!index) return;
    std::vector<std::string> names;
    std::istringstream in(std::string(index, n));
    SDL_free(index);
    for (std::string line; std::getline(in, line);) {
      while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
      if (line.rfind("splash_", 0) == 0) names.push_back(line);
    }
    splashTex_ = loadSplashLogo();   // where the dial settles
    if (!splashTex_) return;
    // three or four channels the dial passes on the way, different every launch
    std::uint64_t seed = SDL_GetPerformanceCounter() ^ (SDL_GetTicksNS() << 7);
    auto next = [&seed] { seed = seed * 6364136223846793005ull + 1442695040888963407ull; return seed >> 33; };
    const int want = 3 + static_cast<int>(next() % 2);
    for (int k = 0; k < want && !names.empty(); ++k) {
      const std::size_t pick = next() % names.size();
      if (SDL_Texture* t = loadAssetJpeg("data/pocket-splash/" + names[pick])) splashChannels_.push_back(t);
      names.erase(names.begin() + static_cast<std::ptrdiff_t>(pick));
    }
    splashSeed_ = static_cast<std::uint32_t>(next());
    // and its own kind of interference each launch (James: "different each time")
    auto unit = [&] { return static_cast<float>(next() % 10000) / 10000.0f; };
    splashStyle_.tear = 0.025f + 0.07f * unit();
    splashStyle_.tearWaves = 4.0f + 14.0f * unit();
    splashStyle_.tearSpeed = (unit() < 0.5f ? -1.0f : 1.0f) * (15.0f + 35.0f * unit());
    splashStyle_.twitch = 0.3f + 1.2f * unit();
    splashStyle_.rollSpeed = (unit() < 0.7f ? 1.0f : -1.0f) * (0.3f + 1.4f * unit());
    splashStyle_.fringe = 0.004f + 0.02f * unit();
    splashStyle_.strips = 20 + static_cast<int>(next() % 36);
    splashStyle_.humSpeed = 0.5f + 1.2f * unit();
    splashQuip_ = static_cast<int>(next() % 997) * 2;   // starts on one of Pocket's own lines
    // The clock starts at the first frame drawn, not here: on a phone,
    // starting up takes most of a second, and a clock started now had all
    // but run out by then (James saw only "a bad dip to and from black").
    splashPending_ = true;
  }

  // The logo the dial settles on: the logo art when the build carries it
  // (data/pocket-splash/logo.png, with alpha), else DECKBOY / POCKET in the
  // app's own pixel font on a clear 16:9 canvas.
  SDL_Texture* loadSplashLogo() {
    const char* root = SDL_getenv("DECKBOY_ROOT");
    const std::string font = std::string(root ? root : ".") + "/data/PressStart2P.ttf";
    TTF_Font* big = TTF_OpenFont(font.c_str(), 64.0f);
    TTF_Font* small = TTF_OpenFont(font.c_str(), 22.0f);
    if (!big || !small) {
      if (big) { deckboy::render::shaping::forgetFace(big); TTF_CloseFont(big); }
      if (small) { deckboy::render::shaping::forgetFace(small); TTF_CloseFont(small); }
      return nullptr;
    }
    const SDL_Color ink {214, 226, 170, 255};
    SDL_Surface* word = deckboy::render::shaping::renderText(big, "DECKBOY", 0, ink);
    SDL_Surface* sub = deckboy::render::shaping::renderText(small, "POCKET", 0, ink);
    deckboy::render::shaping::forgetFace(big);   // the shaper caches layouts by the face's address
    deckboy::render::shaping::forgetFace(small);
    TTF_CloseFont(big);
    TTF_CloseFont(small);
    SDL_Texture* out = nullptr;
    if (word && sub) {
      if (SDL_Surface* canvas = SDL_CreateSurface(768, 432, SDL_PIXELFORMAT_RGBA32)) {
        SDL_FillSurfaceRect(canvas, nullptr, 0);
        const int gap = 22;
        const int top = (432 - word->h - gap - sub->h) / 2;
        SDL_SetSurfaceBlendMode(word, SDL_BLENDMODE_NONE);
        SDL_SetSurfaceBlendMode(sub, SDL_BLENDMODE_NONE);
        SDL_Rect a {(768 - word->w) / 2, top, word->w, word->h};
        SDL_Rect b {(768 - sub->w) / 2, top + word->h + gap, sub->w, sub->h};
        SDL_BlitSurface(word, nullptr, canvas, &a);
        SDL_BlitSurface(sub, nullptr, canvas, &b);
        out = SDL_CreateTextureFromSurface(renderer_, canvas);
        if (out) SDL_SetTextureScaleMode(out, SDL_SCALEMODE_NEAREST);   // crisp pixels
        SDL_DestroySurface(canvas);
      }
    }
    if (word) SDL_DestroySurface(word);
    if (sub) SDL_DestroySurface(sub);
    return out;
  }

  // ── Tuning in ──
  //
  // James, 11-20: "surfing the dial through static and crazy sci-fi scenes
  // ... settles on the deckboy logo, then menu", "all in a second", "like
  // it's tuning in", "different scenes interspersed each time, blended in
  // the static, like real interference". One second in the picture window:
  // snow, and under it three or four of the desk's scenes fading in and out
  // at their own strengths (torn sync, a rolling picture, colour fringes, a
  // hum bar crawling up), then the logo's signal strengthens and the
  // interference calms onto it.

  // One picture as a weak, damaged signal: drawn in strips, each torn
  // sideways by the sync, rolled vertically, with its colour channels drifted
  // apart. `strength` is how much of it comes through.
  void drawSignal(SDL_Texture* tex, const SDL_FRect& pic, float strength, float tear, float roll, float fringe, float t, std::uint32_t salt) {
    if (!tex || strength <= 0.01f) return;
    float tw = 0, th = 0;
    SDL_GetTextureSize(tex, &tw, &th);
    const float k = std::max(pic.w / tw, pic.h / th);
    const float sw = pic.w / k, sh = pic.h / k;
    const float sx0 = (tw - sw) / 2, sy0 = (th - sh) / 2;
    const int kStrips = std::max(8, splashStyle_.strips);
    const float stripH = pic.h / static_cast<float>(kStrips);
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_ADD);
    // red, green and blue drawn apart and added back together: the fringes
    const float chans[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (int c = 0; c < 3; ++c) {
      SDL_SetTextureColorModFloat(tex, chans[c][0], chans[c][1], chans[c][2]);
      SDL_SetTextureAlphaModFloat(tex, strength);
      const float shift = (static_cast<float>(c) - 1.0f) * fringe;
      for (int i = 0; i < kStrips; ++i) {
        const float fy = static_cast<float>(i) / static_cast<float>(kStrips);
        // the sync tears each line sideways: a slow wave plus a twitch
        const float h = static_cast<float>(((salt + static_cast<std::uint32_t>(i) * 2654435761u) >> 9) % 1000) / 1000.0f;
        const float off = tear * (std::sin(fy * splashStyle_.tearWaves + t * splashStyle_.tearSpeed) * 0.6f +
                                  (h - 0.5f) * splashStyle_.twitch) * pic.w;
        // the picture rolls: each strip shows a lower part of the frame, wrapping
        float srcY = std::fmod(fy + roll, 1.0f);
        if (srcY < 0) srcY += 1.0f;
        const SDL_FRect src {sx0, sy0 + srcY * sh, sw, sh / static_cast<float>(kStrips)};
        const SDL_FRect dst {pic.x + off + shift, pic.y + static_cast<float>(i) * stripH, pic.w, stripH + 0.5f};
        SDL_RenderTexture(renderer_, tex, &src, &dst);
      }
    }
    SDL_SetTextureColorModFloat(tex, 1, 1, 1);
    SDL_SetTextureAlphaModFloat(tex, 1);
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
  }

  // The logo, small, low on the picture, on a soft dark band so it reads on
  // any picture.
  void drawSplashLogo(const SDL_FRect& pic, float strength, float tear, float roll, float fringe, float t) {
    const float w = pic.w * 0.5f, h = w * 432.0f / 768.0f;
    const SDL_FRect at {pic.x + (pic.w - w) / 2, pic.y + pic.h - h * 0.86f, w, h};
    fillRoundAlpha(renderer_, kBlack, 0.5f * strength, {at.x + w * 0.1f, at.y + h * 0.27f, w * 0.8f, h * 0.46f}, h * 0.08f);
    drawSignal(splashTex_, at, strength, tear, roll, fringe, t, splashSeed_ ^ 0x5bd1e995u);
  }

  // The ending: the picture and its logo hold, then go to snow and away,
  // and the face (drawn beneath) is what is left.
  void drawSplashEnding(const SDL_FRect& pic) {
    const Uint64 now = SDL_GetTicks();
    const float into = static_cast<float>(now - splashUntil_);
    const float q = std::clamp((into - static_cast<float>(kSplashHoldMs)) / static_cast<float>(kSplashFadeMs), 0.0f, 1.0f);
    const float gone = q * q * (3 - 2 * q);
    const float vis = 1.0f - gone;
    const float t = (static_cast<float>(kSplashMs) + into) / 1000.0f;
    const SDL_Rect clip {static_cast<int>(pic.x), static_cast<int>(pic.y), static_cast<int>(pic.w), static_cast<int>(pic.h)};
    SDL_SetRenderClipRect(renderer_, &clip);
    fillRoundAlpha(renderer_, Ink {34, 34, 40}, vis, pic, 0);
    // fuzzy: it tears and fringes more as it goes
    const float tear = splashStyle_.tear * 2.5f * std::sin(q * 3.14159f);
    const std::uint32_t salt = splashSeed_ * static_cast<std::uint32_t>(splashChannels_.size()) + 977u * static_cast<std::uint32_t>(splashChannels_.size() - 1);
    drawSignal(splashChannels_.back(), pic, vis, tear, 0.25f * q, splashStyle_.fringe * pic.w * 2.0f * q, t, salt);
    drawSplashLogo(pic, vis, tear, 0.25f * q, splashStyle_.fringe * pic.w * 2.0f * q, t);
    // snow swells in the middle of it and is gone by the end
    const float snow = 0.55f * std::sin(q * 3.14159f);
    if (snow > 0.02f && splashNoise_) {
      void* px = nullptr;
      int pitch = 0;
      if (SDL_LockTexture(splashNoise_, nullptr, &px, &pitch)) {
        std::uint32_t rnd = splashSeed_ ^ static_cast<std::uint32_t>(now * 2654435761u);
        int nw = 0, nh = 0;
        {
          float fw = 0, fh = 0;
          SDL_GetTextureSize(splashNoise_, &fw, &fh);
          nw = static_cast<int>(fw);
          nh = static_cast<int>(fh);
        }
        for (int y = 0; y < nh; ++y) {
          auto* row = static_cast<std::uint8_t*>(px) + y * pitch;
          for (int x = 0; x < nw; ++x) {
            rnd ^= rnd << 13; rnd ^= rnd >> 17; rnd ^= rnd << 5;
            const std::uint8_t v = static_cast<std::uint8_t>(rnd & 0xff);
            row[x * 4 + 0] = v; row[x * 4 + 1] = v; row[x * 4 + 2] = v; row[x * 4 + 3] = 255;
          }
        }
        SDL_UnlockTexture(splashNoise_);
        SDL_SetTextureBlendMode(splashNoise_, SDL_BLENDMODE_BLEND);
        SDL_SetTextureAlphaModFloat(splashNoise_, snow);
        SDL_RenderTexture(renderer_, splashNoise_, nullptr, &pic);
      }
    }
    // a glint of light sweeps across while it holds (James 11-20)
    // James 11-20: faster than the whole hold, then "too fast" -- a soft,
    // wide sheen over three quarters of a second, a beat into the hold
    const float g = (into - 120.0f) / 760.0f * 1.2f - 0.1f;
    if (g > -0.1f && g < 1.1f) drawGlint(pic, g, 0.16f * vis);   // James: "too much"
    SDL_SetRenderClipRect(renderer_, nullptr);
  }

  // A soft slanted band of light at `g` (0 = left edge, 1 = right), added on.
  void drawGlint(const SDL_FRect& pic, float g, float strength) {
    const float slant = pic.h * 0.35f, half = pic.w * 0.14f;
    const float cx = pic.x - slant + g * (pic.w + 2 * slant);
    auto vtx = [&](float x, float y, float a) {
      return SDL_Vertex {{x, y}, {1.0f, 0.97f, 0.88f, a}, {0, 0}};
    };
    const float top = pic.y, bot = pic.y + pic.h;
    // left edge, the bright middle, right edge; the top leans right
    const SDL_Vertex v[6] = {vtx(cx - half + slant, top, 0), vtx(cx + slant, top, strength), vtx(cx + half + slant, top, 0),
                             vtx(cx - half - slant, bot, 0), vtx(cx - slant, bot, strength), vtx(cx + half - slant, bot, 0)};
    const int idx[12] = {0, 1, 4, 0, 4, 3, 1, 2, 5, 1, 5, 4};
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_ADD);
    SDL_RenderGeometry(renderer_, nullptr, v, 6, idx, 12);
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
  }

#include "pocket_face.ipp"

#include "pocket_map.ipp"

  // ── On-screen helpers, over the phone's own picture (never the output) ──
  //
  // Eddie's Clock (the desk's name and its four modes: off, 24 hour, 12
  // hour, analog), the live cue's time remaining, and the frame rate. Set on
  // MENU > PHONE; kept in state/pocket_helpers.txt.

  enum class ClockMode { Off, H24, H12, Analog };

  static const char* clockName(ClockMode m) {
    switch (m) {
      case ClockMode::H24: return "24 HOUR";
      case ClockMode::H12: return "12 HOUR";
      case ClockMode::Analog: return "ANALOG";
      default: return "OFF";
    }
  }

  void saveHelpers() {
    const std::string text = "clock\t" + std::to_string(static_cast<int>(clock_)) + "\nremaining\t" + (showRemaining_ ? "1" : "0") +
                             "\nfps\t" + (showFps_ ? "1" : "0") + "\nsplash\t" + (splashOn_ ? "1" : "0") + "\n";
    SDL_SaveFile(statePath("pocket_helpers.txt").c_str(), text.data(), text.size());
  }

  void loadHelpers() {
    size_t n = 0;
    char* saved = static_cast<char*>(SDL_LoadFile(statePath("pocket_helpers.txt").c_str(), &n));
    if (!saved) return;
    std::istringstream in(std::string(saved, n));
    SDL_free(saved);
    std::string key;
    int v = 0;
    while (in >> key >> v) {
      if (key == "clock") clock_ = static_cast<ClockMode>(std::clamp(v, 0, 3));
      else if (key == "remaining") showRemaining_ = v != 0;
      else if (key == "fps") showFps_ = v != 0;
      else if (key == "splash") splashOn_ = v != 0;
    }
  }

  // A dark rounded chip with words on it, so they read over any picture.
  void helperChip(float x, float y, const std::string& text, TTF_Font* font, Ink ink, bool alignRight) {
    const float u = unit_;
    int tw = 0, th = 0;
    deckboy::render::shaping::textSize(font, text.c_str(), 0, &tw, &th);
    const float w = static_cast<float>(tw) + 2 * u, h = static_cast<float>(th) + 0.8f * u;
    const SDL_FRect box {alignRight ? x - w : x, y, w, h};
    fillRoundAlpha(renderer_, kBlack, 0.55f, box, 1.2f * u);
    text_.draw(font, text, ink, box, true);
  }

  void drawHelpers(const SDL_FRect& pic) {
    const float u = unit_;
    const float pad = 1.2f * u;
    if (clock_ != ClockMode::Off) {
      const std::time_t now = std::time(nullptr);
      std::tm local {};
#if defined(_WIN32)
      localtime_s(&local, &now);
#else
      localtime_r(&now, &local);
#endif
      if (clock_ == ClockMode::Analog) {
        drawAnalogClock({pic.x + pad + 4.5f * u, pic.y + pad + 4.5f * u}, 4.5f * u, local);
      } else {
        char t[16];
        if (clock_ == ClockMode::H24) {
          std::snprintf(t, sizeof t, "%02d:%02d:%02d", local.tm_hour, local.tm_min, local.tm_sec);
        } else {
          const int h12 = local.tm_hour % 12 == 0 ? 12 : local.tm_hour % 12;
          std::snprintf(t, sizeof t, "%d:%02d:%02d %s", h12, local.tm_min, local.tm_sec, local.tm_hour < 12 ? "AM" : "PM");
        }
        helperChip(pic.x + pad, pic.y + pad, t, mono_, Ink {235, 235, 235}, false);
      }
    }
    if (showFps_) {
      helperChip(pic.x + pic.w - pad, pic.y + pad, std::to_string(static_cast<int>(fps_ + 0.5)) + " FPS", pixelSmall_,
                 fps_ < 55 ? Ink {255, 170, 60} : Ink {150, 230, 150}, true);
    }
    if (showRemaining_ && active_ >= 0) {
      const Cue& c = cues_[static_cast<std::size_t>(active_)];
      if (cueHasTimeline(c)) {
        const double left = engine_->roomSecondsLeft(cueOut(c), engine_->position());
        const int whole = static_cast<int>(std::ceil(left));
        char t[24];
        std::snprintf(t, sizeof t, "-%d:%02d", whole / 60, whole % 60);
        int tw = 0, th = 0;
        deckboy::render::shaping::textSize(pixel_, t, 0, &tw, &th);
        helperChip(pic.x + pic.w - pad, pic.y + pic.h - pad - static_cast<float>(th) - 0.8f * u, t, pixel_,
                   left < 10.0 ? Ink {255, 90, 80} : Ink {240, 240, 240}, true);
      }
    }
  }

  void drawAnalogClock(SDL_FPoint c, float rad, const std::tm& t) {
    const float u = unit_;
    ghostOval(c, rad, rad, kBlack, 0.55f);
    ghostOval(c, rad * 0.92f, rad * 0.92f, Ink {235, 235, 235}, 0.12f);
    const float pi = 3.14159265f;
    auto hand = [&](float turns, float len, float width, Ink ink) {
      const float a = turns * 2 * pi - pi / 2;
      const float dx = std::cos(a), dy = std::sin(a);
      const float nx = -dy * width / 2, ny = dx * width / 2;
      const SDL_FColor col {ink.r / 255.0f, ink.g / 255.0f, ink.b / 255.0f, 1};
      const SDL_FPoint p0 {c.x - dx * len * 0.15f, c.y - dy * len * 0.15f}, p1 {c.x + dx * len, c.y + dy * len};
      const SDL_Vertex v[6] = {{{p0.x + nx, p0.y + ny}, col, {0, 0}}, {{p0.x - nx, p0.y - ny}, col, {0, 0}}, {{p1.x + nx, p1.y + ny}, col, {0, 0}},
                               {{p0.x - nx, p0.y - ny}, col, {0, 0}}, {{p1.x - nx, p1.y - ny}, col, {0, 0}}, {{p1.x + nx, p1.y + ny}, col, {0, 0}}};
      SDL_RenderGeometry(renderer_, nullptr, v, 6, nullptr, 0);
    };
    for (int k = 0; k < 12; ++k) {   // the hour marks
      const float a = static_cast<float>(k) / 12 * 2 * pi;
      ghostOval({c.x + std::cos(a) * rad * 0.8f, c.y + std::sin(a) * rad * 0.8f}, 0.18f * u, 0.18f * u, Ink {235, 235, 235}, 0.8f);
    }
    const float sec = static_cast<float>(t.tm_sec), min = static_cast<float>(t.tm_min) + sec / 60, hr = static_cast<float>(t.tm_hour % 12) + min / 60;
    hand(hr / 12, rad * 0.5f, 0.45f * u, Ink {240, 240, 240});
    hand(min / 60, rad * 0.75f, 0.32f * u, Ink {240, 240, 240});
    hand(sec / 60, rad * 0.8f, 0.15f * u, Ink {255, 90, 80});
  }

  void loadUnlocks() {
    size_t n = 0;
    const char* state = SDL_getenv("DECKBOY_STATE_DIR");
    char* saved = static_cast<char*>(SDL_LoadFile((std::string(state ? state : ".") + "/pocket_unlocks.txt").c_str(), &n));
    if (!saved) return;
    const std::string text(saved, n);
    SDL_free(saved);
    vatOpen_ = text.find("vat\t1") != std::string::npos;
    plinthOpen_ = text.find("plinth\t1") != std::string::npos;
    {
      // An older file named it otherwise: known by the name's hash.
      std::istringstream lines(text);
      std::string line;
      while (std::getline(lines, line)) {
        const auto tab = line.find('\t');
        if (tab == std::string::npos || line.substr(tab + 1) != "1") continue;
        if (deckboy::core::Sha256::hex(deckboy::core::Sha256::of("deckboy:old-name:" + line.substr(0, tab))) ==
            "fb5ac14c5465bf99ff77094b08ad72175aa94d907b1d96910644539ef6d64ec8") plinthOpen_ = true;
        if (deckboy::core::Sha256::hex(deckboy::core::Sha256::of("deckboy:old-name:" + line.substr(0, tab))) ==
            "e9092043fcdfecd2d2d09f057f38dce6aa38715848f8946a7b8ac59e9dc46b58") vatOpen_ = true;
      }
    }
    lavaFound_ = text.find("lava\t1") != std::string::npos;
    if (const std::size_t at = text.find("seal_b\t"); at != std::string::npos) {
      sealBKey_ = text.substr(at + 7, text.find('\n', at) - at - 7);
      openHeldSealB();
    }
    if (const std::size_t at = text.find("seal_t\t"); at != std::string::npos) {
      sealTKey_ = text.substr(at + 7, text.find('\n', at) - at - 7);
      openHeldSealT();
    }
    if (const std::size_t at = text.find("seal_m\t"); at != std::string::npos) {
      sealMKey_ = text.substr(at + 7, text.find('\n', at) - at - 7);
      openHeldSealM();
    }
  }

  // The left pill (SELECT on a handheld): BLACK unless you choose otherwise.
  // (saved by number: a new choice goes last, before Count)
  enum class Pill { Black, PlayPause, Mute, PlayNext, StopAfter, Shuffle, FullScreen, Identify, Clear, Count };

  static const char* pillName(Pill p) {
    switch (p) {
      case Pill::Black: return "BLACK";
      case Pill::PlayPause: return "PLAY/PAUSE";
      case Pill::Mute: return "MUTE";
      case Pill::PlayNext: return "PLAY NEXT";
      case Pill::StopAfter: return "STOP AFTER";
      case Pill::Shuffle: return "SHUFFLE";
      case Pill::FullScreen: return "FULL SCREEN";
      case Pill::Identify: return "IDENTIFY";
      case Pill::Clear: return "CLEAR";
      default: return "";
    }
  }

  bool pillLit() const {
    switch (pill_) {
      case Pill::Black: return black_;
      case Pill::Mute: return muted_;
      case Pill::StopAfter: return endAfter_;
      case Pill::Shuffle: return shuffle_;
      case Pill::PlayPause: return active_ >= 0 && engine_->state() == TransportState::Paused;
      default: return false;
    }
  }

  void doPill() {
    switch (pill_) {
      case Pill::Black: black_ = !black_; buzz("black"); break;
      case Pill::PlayPause:
        if (active_ < 0) go();
        else if (engine_->state() == TransportState::Playing) engine_->pause();
        else engine_->play();
        break;
      case Pill::Mute: setMuted(!muted_); break;
      case Pill::PlayNext:
        toggleQueued(selected_);
        notice_ = queuePlace(cues_[static_cast<std::size_t>(selected_)]) ? deckboy::core::i18n::format("Plays next: {1}", {cues_[static_cast<std::size_t>(selected_)].name}) : "Off the queue";
        noticeUntil_ = SDL_GetTicks() + 2000;
        break;
      case Pill::StopAfter: endAfter_ = !endAfter_; break;
      case Pill::Shuffle: setShuffle(!shuffle_); break;
      case Pill::FullScreen: phoneFull_ = true; ghostUntil_ = SDL_GetTicks() + 3500; break;
      case Pill::Identify: identifyUntil_ = SDL_GetTicks() + 4000; break;
      // James 12-06: "clear what is going out" -- the desk's CLEAR: whatever is on air stops
      case Pill::Clear: engine_->clear(); active_ = -1; cancelWaiting(); buzz("black"); break;
      default: break;
    }
  }

  void setPill(Pill p) {
    pill_ = p;
    const char* state = SDL_getenv("DECKBOY_STATE_DIR");
    const std::string text = std::to_string(static_cast<int>(p)) + "\n";
    SDL_SaveFile((std::string(state ? state : ".") + "/pocket_pill.txt").c_str(), text.data(), text.size());
  }

  // SNAP <file>: the frame about to be shown, as a BMP (every screen, full screen too)
  void takeSnap() {
    if (snapPath_.empty()) return;
    if (SDL_Surface* shot = SDL_RenderReadPixels(renderer_, nullptr)) {
      if (!SDL_SaveBMP(shot, snapPath_.c_str())) SDL_Log("pocket: SNAP failed: %s", SDL_GetError());
      SDL_DestroySurface(shot);
    }
    snapPath_.clear();
  }

  void buzz(const char* kind) {
    if (!haptics_) return;
#if defined(SDL_PLATFORM_ANDROID)
    bridgeString("haptic", kind);
#else
    (void)kind;
#endif
  }

  void setHaptics(bool on) {
    haptics_ = on;
    const char* state = SDL_getenv("DECKBOY_STATE_DIR");
    const std::string text = on ? "1\n" : "0\n";
    SDL_SaveFile((std::string(state ? state : ".") + "/pocket_haptics.txt").c_str(), text.data(), text.size());
    if (on) buzz("go");
  }

  enum class Drag { None, Scrub, TrimIn, TrimOut, Volume, Slider, MapCorner, XYPad, AreaEdge };

  void onDown(float x, float y) {
    downX_ = x;
    downY_ = y;
    if (splashing() || splashEnding()) {
      splashUntil_ = 0;
      return;
    }
    // A TEXT BEING TYPED OWNS THE SCREEN. The editor is drawn over the page
    // it was opened from, and a tap used to go straight through it to the
    // control underneath: MENU > PHONE > SET A PASSPHRASE, then a tap to
    // finish (or any tap once Android's Back had put the keyboard away while
    // the editor stayed open) pressed whatever was below the finger, such as
    // "< MENU", and the page the passphrase was set from was gone (James,
    // 12-16). Now a tap on the editor brings the keyboard back, and a tap
    // anywhere else finishes the text as Enter does and presses nothing.
    if (passEditing_ || hostEditing_ || renameIndex_ != -1) {
      if (inside(editorBox_, x, y)) {
        SDL_StartTextInput(window_);
        return;
      }
      if (passEditing_) {
        endPassEdit(true);
      } else if (hostEditing_) {
        endHostEdit();
        startFollowing();
      } else {
        endRename(true);
      }
      buzz("tap");
      return;
    }
    facePoke(x, y);   // never takes the tap: the picture does nothing else when empty
    cameraTap(x, y);  // nor does focusing
    if (phoneFull_) {   // full screen: a tap shows the ghost controls (EXIT leaves)
      ghostTap(x, y);
      return;
    }
    // Sheet controls and LCD buttons first (the last drawn sit on top).
    if (sheet_ >= 0) {
      Cue& c = cues_[static_cast<std::size_t>(sheet_)];
      if (cueHasTimeline(c) && inside(grow(trimBar_, unit_ * 1.5f), x, y)) {
        const float xi = trimBar_.x + trimBar_.w * static_cast<float>(cueIn(c) / c.duration);
        const float xo = trimBar_.x + trimBar_.w * static_cast<float>(cueOut(c) / c.duration);
        drag_ = std::fabs(x - xi) <= std::fabs(x - xo) ? Drag::TrimIn : Drag::TrimOut;
        onMove(x, y);
        return;
      }
      if (inside(grow(volumeBar_, unit_), x, y)) {
        drag_ = Drag::Volume;
        onMove(x, y);
        return;
      }
    }
    if (mapDown(x, y) || areaDown(x, y)) return;
    if (calcOpen_ && calcXY_ && inside(xyPad_, x, y)) {   // the XY pad: X and Y follow the finger
      drag_ = Drag::XYPad;
      xyPadAt(x, y);
      return;
    }
    // THROW IN: a chip is picked up (it goes in where it is let go over the picture).
    if (surfTray_ && sheet_ < 0 && !menuOpen_) {
      for (std::size_t k = 0; k < trayChips_.size(); ++k) {
        if (!inside(trayChips_[k].rect, x, y)) continue;
        trayDrag_ = static_cast<int>(k);
        trayX_ = x;
        trayY_ = y;
        trayMoved_ = false;
        buzz("tap");
        return;
      }
    }
    // A slider's lower half grabs it. Touching does not change the value; only
    // dragging does (onMove), so a thumb landing on a row is harmless.
    for (std::size_t k = sliders_.size(); k-- > 0;) {
      if (inside(sliders_[k].area, x, y)) {
        activeSlider_ = static_cast<int>(k);
        drag_ = Drag::Slider;
        sliderStartX_ = x;
        sliderStartY_ = y;
        sliderStartValue_ = sliders_[k].spec.get();
        sliderPos_ = sliderPosOf(sliders_[k].spec, sliderStartValue_);
        return;
      }
    }
    // A page that scrolls (drawMenu): its buttons answer when the finger
    // lifts without moving, so a drag can scroll instead. A page that fits
    // answers on the touch, as every other button does.
    if (menuOpen_ && !calcOpen_ && menuTab_ >= 0 && menuScrollMax() > 0 && inside(menuView_, x, y)) {
      menuPress_ = true;
      menuDragged_ = false;
      menuScrollFrom_ = menuScroll_;
      return;
    }
    // Holding the picture during a show (no sheet, no menu) opens PLACE for the live cue.
    if (sheet_ < 0 && !menuOpen_ && active_ >= 0 && inside(picRect_, x, y)) picHoldSince_ = SDL_GetTicks();
    // A finger is not a mouse: every button answers across at least Android's
    // 48 dp touch target (about 9 mm), even where it is drawn smaller. A touch
    // inside a button is that button; a touch near several goes to the
    // nearest one, so growing the targets never makes a neighbour unreachable.
    if (pressHit(x, y)) return;
    if (sheet_ >= 0) return;
    if (menuOpen_) { tap(x, y); return; }
    downRest(x, y);
  }

  // The button under (x, y), or the nearest one within a finger's reach.
  bool pressHit(float x, float y) {
    {
      auto fire = [this](std::size_t k) {
        auto fn = hits_[k].fn;   // the handler may rebuild hits_
        buzz("tap");
        fn();
      };
      for (std::size_t k = hits_.size(); k-- > 0;) {
        if (inside(hits_[k].rect, x, y)) { fire(k); return true; }
      }
      const float minPx = 48.0f * std::max(1.0f, SDL_GetWindowDisplayScale(window_));
      std::size_t best = hits_.size();
      float bestD = 1e9f;
      for (std::size_t k = 0; k < hits_.size(); ++k) {
        const SDL_FRect& b = hits_[k].rect;
        const float gw = std::max(0.0f, (minPx - b.w) / 2), gh = std::max(0.0f, (minPx - b.h) / 2);
        if (!inside({b.x - gw, b.y - gh, b.w + 2 * gw, b.h + 2 * gh}, x, y)) continue;
        const float dx = std::max({b.x - x, 0.0f, x - (b.x + b.w)});
        const float dy = std::max({b.y - y, 0.0f, y - (b.y + b.h)});
        const float d = dx * dx + dy * dy;
        if (d < bestD) { bestD = d; best = k; }
      }
      if (best < hits_.size()) { fire(best); return true; }
    }
    return false;
  }

  // onDown's last part: the scrub, the list, the pad.
  void downRest(float x, float y) {
    if (active_ >= 0 && cueHasTimeline(cues_[static_cast<std::size_t>(active_)]) && inside(grow(scrub_, unit_), x, y)) {
      drag_ = Drag::Scrub;
      onMove(x, y);
      return;
    }
    if (inside(listLcd_, x, y) && rowH_ > 0) {
      const int row = scroll_ + static_cast<int>((y - listLcd_.y) / rowH_);
      if (row >= 0 && row < static_cast<int>(cues_.size())) {
        holdRow_ = row;
        holdStart_ = SDL_GetTicks();
        swipeRow_ = row;
        swiping_ = false;
        swipeDx_ = 0;
      }
    }
    tap(x, y);
  }

  void onMove(float x, float y) {
    if (drag_ == Drag::AreaEdge) {
      const float fraction = areaEdge_ == 0 ? (x - areaBox_.x) / areaBox_.w
        : areaEdge_ == 1 ? (y - areaBox_.y) / areaBox_.h
        : areaEdge_ == 2 ? (areaBox_.x + areaBox_.w - x) / areaBox_.w
        : (areaBox_.y + areaBox_.h - y) / areaBox_.h;
      setAreaEdge(areaEdge_, fraction);
      return;
    }
    if (menuPress_) {
      if (!menuDragged_ && std::fabs(y - downY_) > 2 * unit_) menuDragged_ = true;
      if (menuDragged_) menuScroll_ = std::clamp(menuScrollFrom_ - (y - downY_), 0.0f, menuScrollMax());
      return;
    }
    if (trayDrag_ >= 0) {
      trayX_ = x;
      trayY_ = y;
      if (std::fabs(x - downX_) > 2 * unit_ || std::fabs(y - downY_) > 2 * unit_) trayMoved_ = true;
      return;
    }
    if (holdRow_ >= 0 && (std::fabs(x - downX_) > 2 * unit_ || std::fabs(y - downY_) > 2 * unit_)) holdRow_ = -1;
    if (swipeRow_ >= 0) {
      const float dx = x - downX_, dy = y - downY_;
      if (!swiping_ && std::fabs(dx) > 2.5f * unit_ && std::fabs(dx) > std::fabs(dy) * 1.5f) swiping_ = true;
      else if (!swiping_ && std::fabs(dy) > 2.5f * unit_) swipeRow_ = -1;   // a scroll, not a swipe
      if (swiping_) {
        const bool wasArmed = -swipeDx_ >= kSwipeDelete * unit_;
        swipeDx_ = std::min(0.0f, dx);
        if (!wasArmed && -swipeDx_ >= kSwipeDelete * unit_) buzz("tap");   // you can feel where it will delete
        return;
      }
    }
    if (picHoldSince_ && (std::fabs(x - downX_) > 2 * unit_ || std::fabs(y - downY_) > 2 * unit_)) picHoldSince_ = 0;
    if (drag_ == Drag::XYPad) {
      xyPadAt(x, y);
      return;
    }
    if (drag_ == Drag::MapCorner) {   // the corner moves with the finger, in output pixels
      const float k = 1.0f / std::max(0.0001f, mapScale_);
      moveMapCorner(mapCorner_, (x - mapLastX_) * k, (y - mapLastY_) * k);
      mapLastX_ = x;
      mapLastY_ = y;
      return;
    }
    if (drag_ == Drag::Slider && activeSlider_ >= 0 && activeSlider_ < static_cast<int>(sliders_.size())) {
      // By how far the finger moved, not where it is. A finger dragged
      // further above or below the row moves the value more finely: one
      // tenth at about 4 cm away (the way a phone's media scrubber works).
      const Slider& sl = sliders_[static_cast<std::size_t>(activeSlider_)];
      const float away = std::fabs(y - (sl.track.y + sl.track.h / 2));
      const double fine = std::clamp(1.0 - static_cast<double>(away / (40 * unit_)) * 0.9, 0.1, 1.0);
      // The PLACE on the track moves, unrounded, and the value is read from
      // it: re-anchoring on the rounded value lost every move smaller than
      // one step, which by ratio is most of them near the bottom.
      sliderPos_ = std::clamp(sliderPos_ + static_cast<double>((x - sliderStartX_) / std::max(1.0f, sl.track.w)) * fine,
                              0.0, 1.0);
      setNum(sl.spec, sliderValueAt(sl.spec, sliderPos_));
      sliderStartValue_ = sl.spec.get();
      sliderStartX_ = x;
      return;
    }
    if (drag_ == Drag::Scrub && active_ >= 0) {
      const Cue& c = cues_[static_cast<std::size_t>(active_)];
      const double t = c.duration * std::clamp(static_cast<double>((x - scrub_.x) / scrub_.w), 0.0, 1.0);
      engine_->seek(std::clamp(t, cueIn(c), cueOut(c)));
    } else if ((drag_ == Drag::TrimIn || drag_ == Drag::TrimOut) && sheet_ >= 0) {
      Cue& c = cues_[static_cast<std::size_t>(sheet_)];
      const double f = cueFrame(c);
      double t = c.duration * std::clamp(static_cast<double>((x - trimBar_.x) / trimBar_.w), 0.0, 1.0);
      t = std::round(t / f) * f;
      if (drag_ == Drag::TrimIn) c.inPointSeconds = std::clamp(t, 0.0, cueOut(c) - f);
      else c.outPointSeconds = std::clamp(t, cueIn(c) + f, c.duration);
      cueEdited(sheet_, true);
    } else if (drag_ == Drag::Volume && sheet_ >= 0) {
      Cue& c = cues_[static_cast<std::size_t>(sheet_)];
      const float k = std::clamp((x - volumeBar_.x) / volumeBar_.w, 0.0f, 1.0f);
      c.audioGainDb = std::round(-40.0f + 46.0f * k);   // -40 dB to +6 dB, whole dB
      cueEdited(sheet_, false);
    }
  }

  // ── The picture as the control (PLACE): drag moves it, pinch scales it, two
  // fingers turn it, a double-tap puts it back. Distances on the phone are
  // turned into the program's own pixels, so a drag across the picture
  // moves it across the output.
  void beginGesture() {
    if (sheet_ < 0) return;
    const Cue& c = cues_[static_cast<std::size_t>(sheet_)];
    if (!gesture_ && fingers_.size() == 1) {
      const Uint64 now = SDL_GetTicks();
      if (now - lastPicTap_ < 300) { resetPlace(sheet_); buzz("spin"); lastPicTap_ = 0; }
      else lastPicTap_ = now;
    }
    gesture_ = true;
    gestureFingers_ = fingers_.size();
    SDL_FPoint c0 {0, 0};
    for (const auto& [id, p] : fingers_) { c0.x += p.x; c0.y += p.y; }
    c0.x /= static_cast<float>(fingers_.size());
    c0.y /= static_cast<float>(fingers_.size());
    gestureC0_ = c0;
    gestureD0_ = 0;
    gestureA0_ = 0;
    if (fingers_.size() >= 2) {
      auto it = fingers_.begin();
      const SDL_FPoint a = it->second, b = (++it)->second;
      gestureD0_ = std::hypot(b.x - a.x, b.y - a.y);
      gestureA0_ = std::atan2(b.y - a.y, b.x - a.x);
    }
    gestureScale0_ = c.outputScaleX;
    gestureScaleY0_ = c.outputScaleY;
    gestureOffX0_ = c.outputOffsetX;
    gestureOffY0_ = c.outputOffsetY;
    gestureRot0_ = c.outputRotationDegrees;
    // EDGE-DRAG CROP: one finger landing on an edge of the cue's picture crops
    // that edge instead of moving it. Only while the cue sits level (0 or 180
    // degrees): a turned cue's edges are not along the screen's.
    cropEdge_ = -1;
    if (fingers_.size() == 1 && cueLevel(c)) {
      const SDL_FRect R = placedOnPicture(c);
      const SDL_FPoint f = fingers_.begin()->second;
      const float grab = std::max(3.0f * unit_, 0.5f * 48.0f * std::max(1.0f, SDL_GetWindowDisplayScale(window_)) / 2);
      const bool inX = f.x > R.x - grab && f.x < R.x + R.w + grab, inY = f.y > R.y - grab && f.y < R.y + R.h + grab;
      const float d[4] = {inY ? std::fabs(f.x - R.x) : 1e9f, inX ? std::fabs(f.y - R.y) : 1e9f,
                          inY ? std::fabs(f.x - (R.x + R.w)) : 1e9f, inX ? std::fabs(f.y - (R.y + R.h)) : 1e9f};
      int best = -1;
      for (int k = 0; k < 4; ++k) if (d[k] < grab && (best < 0 || d[k] < d[best])) best = k;
      if (best >= 0 && R.w > 4 * grab && R.h > 4 * grab) {   // a small picture is moved, not cropped
        cropEdge_ = best;
        cropRect0_ = R;
        cropStart_[0] = c.cropLeft;
        cropStart_[1] = c.cropTop;
        cropStart_[2] = c.cropRight;
        cropStart_[3] = c.cropBottom;
      }
    }
  }

  // Level: turned 0 or 180 degrees (within one), so its edges lie along the screen's.
  static bool cueLevel(const Cue& c) {
    const float a = std::fabs(std::fmod(c.outputRotationDegrees, 180.0f));
    return a < 1.0f || a > 179.0f;
  }

  // Where cue c is drawn on the phone's picture (phone pixels), as the engine
  // places it (MediaEngine::drawTextureFitted: crop, fit, scale, centre and
  // offset), before any turn or oscillator.
  SDL_FRect placedOnPicture(const Cue& c) const {
    const SDL_FRect pr = fitProgram(picRect_);
    const double PW = std::max(1, programW_), PH = std::max(1, programH_);
    const double k = pr.w / PW;
    const double w = c.width > 0 ? c.width : PW, h = c.height > 0 ? c.height : PH;
    const double srcW = std::max(1.0, w * (1.0 - c.cropLeft - c.cropRight));
    const double srcH = std::max(1.0, h * (1.0 - c.cropTop - c.cropBottom));
    double drawW = srcW, drawH = srcH;
    if (c.scaleMode == ScaleMode::Fit || c.scaleMode == ScaleMode::Fill) {
      const double sc = c.scaleMode == ScaleMode::Fit ? std::min(PW / srcW, PH / srcH) : std::max(PW / srcW, PH / srcH);
      drawW = srcW * sc;
      drawH = srcH * sc;
    } else if (c.scaleMode == ScaleMode::Stretch) {
      drawW = PW;
      drawH = PH;
    }
    const double sw = drawW * c.outputScaleX, sh = drawH * c.outputScaleY;
    const double x = (PW - sw) / 2 + c.outputOffsetX, y = (PH - sh) / 2 + c.outputOffsetY;
    return {pr.x + static_cast<float>(x * k), pr.y + static_cast<float>(y * k), static_cast<float>(sw * k), static_cast<float>(sh * k)};
  }

  // The edge being dragged: the finger moves it through the picture as shown
  // (a quarter of the shown width crops a quarter of what is shown). A flip,
  // or a half turn, puts the source's other edge on that side.
  void moveCropEdge() {
    Cue& c = cues_[static_cast<std::size_t>(sheet_)];
    const SDL_FPoint f = fingers_.begin()->second;
    const SDL_FPoint f0 = gestureC0_;
    const bool half = std::fabs(std::fmod(c.outputRotationDegrees, 360.0f)) > 90.0f && std::fabs(std::fmod(c.outputRotationDegrees, 360.0f)) < 270.0f;
    const bool mirrorX = c.flipHorizontal != half, mirrorY = c.flipVertical != half;
    const float shownW = 1.0f - cropStart_[0] - cropStart_[2], shownH = 1.0f - cropStart_[1] - cropStart_[3];
    const float dx = (f.x - f0.x) / std::max(1.0f, cropRect0_.w) * shownW;
    const float dy = (f.y - f0.y) / std::max(1.0f, cropRect0_.h) * shownH;
    float crop[4] = {cropStart_[0], cropStart_[1], cropStart_[2], cropStart_[3]};   // left top right bottom, of the source
    int side = cropEdge_;   // the screen's edge: 0 left, 1 top, 2 right, 3 bottom
    float push = side == 0 ? dx : side == 2 ? -dx : side == 1 ? dy : -dy;   // inward is positive
    if ((side == 0 || side == 2) && mirrorX) side = 2 - side;
    if ((side == 1 || side == 3) && mirrorY) side = 4 - side;
    const int across = (side + 2) % 4;
    const float keep = 0.05f;   // never less than a twentieth of the picture
    crop[side] = std::clamp(cropStart_[side] + push, 0.0f, 1.0f - crop[across] - keep);
    c.cropLeft = crop[0];
    c.cropTop = crop[1];
    c.cropRight = crop[2];
    c.cropBottom = crop[3];
    cueEdited(sheet_, false);
  }

  // PLACE: small handles at the middle of the cue's edges, where a finger crops.
  void drawPlaceHandles() {
    if (sheet_ < 0 || page_ != Page::Place || calcOpen_) return;
    const Cue& c = cues_[static_cast<std::size_t>(sheet_)];
    if (!cueLevel(c)) return;
    const SDL_FRect R = placedOnPicture(c);
    const float u = unit_, len = 4 * u, th = 0.9f * u;
    SDL_Rect clip {static_cast<int>(picRect_.x), static_cast<int>(picRect_.y), static_cast<int>(picRect_.w), static_cast<int>(picRect_.h)};
    SDL_SetRenderClipRect(renderer_, &clip);
    const SDL_FRect bars[4] = {{R.x - th / 2, R.y + R.h / 2 - len / 2, th, len}, {R.x + R.w / 2 - len / 2, R.y - th / 2, len, th},
                               {R.x + R.w - th / 2, R.y + R.h / 2 - len / 2, th, len}, {R.x + R.w / 2 - len / 2, R.y + R.h - th / 2, len, th}};
    const SDL_FRect P = grow(picRect_, -0.4f * u);   // a handle sits wholly on the picture, its outline too
    for (int k = 0; k < 4; ++k) {
      SDL_FRect b = bars[k];
      // an edge off the screen has no handle; one at the screen's edge is drawn just inside it
      if (b.x + b.w < P.x - th || b.x > P.x + P.w + th || b.y + b.h < P.y - th || b.y > P.y + P.h + th) continue;
      b.x = std::clamp(b.x, P.x, P.x + P.w - b.w);
      b.y = std::clamp(b.y, P.y, P.y + P.h - b.h);
      const bool held = gesture_ && cropEdge_ == k;
      fillRound(renderer_, Ink {0, 0, 0}, grow(b, 0.35f * u), 0.4f * u);
      fillRound(renderer_, held ? Ink {235, 225, 160} : Ink {245, 240, 225}, b, 0.3f * u);
    }
    SDL_SetRenderClipRect(renderer_, nullptr);
  }

  void moveGesture() {
    if (sheet_ < 0 || fingers_.empty()) return;
    if (fingers_.size() != gestureFingers_) { beginGesture(); return; }
    if (cropEdge_ >= 0 && fingers_.size() == 1) { moveCropEdge(); return; }
    Cue& c = cues_[static_cast<std::size_t>(sheet_)];
    SDL_FPoint cn {0, 0};
    for (const auto& [id, p] : fingers_) { cn.x += p.x; cn.y += p.y; }
    cn.x /= static_cast<float>(fingers_.size());
    cn.y /= static_cast<float>(fingers_.size());
    const float k = static_cast<float>(programW_) / std::max(1.0f, picRect_.w);   // program pixels per phone pixel
    c.outputOffsetX = std::clamp(gestureOffX0_ + (cn.x - gestureC0_.x) * k, -static_cast<float>(programW_), static_cast<float>(programW_));
    c.outputOffsetY = std::clamp(gestureOffY0_ + (cn.y - gestureC0_.y) * k, -static_cast<float>(programH_), static_cast<float>(programH_));
    if (fingers_.size() >= 2 && gestureD0_ > 1) {
      auto it = fingers_.begin();
      const SDL_FPoint a = it->second, b = (++it)->second;
      const float ratio = std::hypot(b.x - a.x, b.y - a.y) / gestureD0_;
      c.outputScaleX = std::clamp(gestureScale0_ * ratio, 0.05f, 4.0f);
      c.outputScaleY = linkScale_ ? c.outputScaleX : std::clamp(gestureScaleY0_ * ratio, 0.05f, 4.0f);
      float turn = gestureRot0_ + (std::atan2(b.y - a.y, b.x - a.x) - gestureA0_) * 57.29578f;
      while (turn > 180) turn -= 360;
      while (turn < -180) turn += 360;
      // within 2 degrees of level or a quarter turn, it settles there
      for (float snap : {-180.0f, -90.0f, 0.0f, 90.0f, 180.0f}) if (std::fabs(turn - snap) < 2.0f) turn = snap;
      c.outputRotationDegrees = turn;
    }
    cueEdited(sheet_, false);
  }

  static SDL_FRect grow(const SDL_FRect& r, float by) { return {r.x - by, r.y - by, r.w + 2 * by, r.h + 2 * by}; }

  // ── The cue sheet: hold a cue ──
  void openSheet(int i) {
    if (i < 0 || i >= static_cast<int>(cues_.size())) return;
    if (sheet_ != i) {
      page_ = Page::Play;
      setPage_ = 0;
    }
    typePicking_ = false;
    calcOpen_ = false;
    lfoSlot_ = -1;
    sheet_ = i;
    select(i);
    confirmDelete_ = false;
  }

  // ── The cue sheet, in pages (board SDX2ThoeT8cixkEYepyLBd, approved 11-19) ──
  //
  // PLAY, PLACE, LOOK, SOUND: each page fills the panel below the picture,
  // its rows share the height (about 9 mm each, a thumb's width), and nothing
  // scrolls, so a drag is never mistaken for a scroll. The page tabs and DONE
  // sit along the bottom, where a thumb holding the phone reaches.
  //
  // A number is a row: its name and value over a slider. Touching the slider
  // does not change anything; only dragging does, by how far the finger
  // moves, and a finger dragged further from the row moves the value more
  // finely. Tap the value to type it on a calculator (the desk's own sums).

  enum class Page { Source, Play, Place, Look, Fx, Sound };

  struct NumSpec {
    std::string label, unit;
    double min = 0, max = 1, zero = 0, step = 0, reset = 0;
    int decimals = 0;
    double percentOf = 0;   // what "25%" means when typed (0: a plain hundredth)
    int lfoSlot = -1;       // a Cue::geometryLfo slot: the row gets a ~ chip
    // ...or any other oscillator behind the number (a source's, an effect's):
    // the row gets the same ~ chip, and it opens the same LFO page
    std::function<deckboy::effects::ParamLfo*()> lfo;
    std::string zeroText;   // what 0 says, when 0 means something ("until GO")
    bool live = true;       // the calculator applies each key as typed; false: only OK does (an action, not a value)
    std::function<double()> get;
    std::function<void(double)> set;
    std::vector<std::pair<std::string, double>> presets;
    // POSITION'S XY PAD: the other axis of a position (X's Y, Y's X); the
    // panel then has an XY key. pairIsY: this spec is X and the pair is Y.
    std::function<double()> pairGet;
    std::function<void(double)> pairSet;
    bool pairIsY = false;
    double pairExtent = 0;   // the pair's own +/- range
  };

  struct Slider { SDL_FRect area, track; NumSpec spec; };

  std::string numText(const NumSpec& n, double v) const {
    if (!n.zeroText.empty() && std::fabs(v) < 1e-9) return n.zeroText;
    char b[48];
    std::snprintf(b, sizeof b, "%+.*f", n.decimals, v);
    std::string t = (n.min >= 0) ? std::string(b + (b[0] == '+' ? 1 : 0)) : std::string(b);
    return n.unit.empty() ? t : t + " " + n.unit;
  }

  // WHERE A VALUE SITS ON ITS SLIDER (0..1). A setting whose top is 100 or
  // more times its bottom, both above zero, is spread by RATIO (James
  // 2026-11-29: an LED tile, 8-8192, put 8 and 128 fourteen pixels apart, so
  // the knob at 128 looked like the bottom). Each length of the track then
  // moves the value by the same share: 8 at the left, 128 at 40%, 8192 at
  // the right. Every other slider stays straight.
  static bool sliderByRatio(const NumSpec& n) { return n.min > 0.0 && n.max >= n.min * 100.0; }
  static double sliderPosOf(const NumSpec& n, double v) {
    if (!(n.max > n.min)) return 0.0;
    if (sliderByRatio(n)) return std::clamp(std::log(std::max(v, n.min) / n.min) / std::log(n.max / n.min), 0.0, 1.0);
    return std::clamp((v - n.min) / (n.max - n.min), 0.0, 1.0);
  }
  static double sliderValueAt(const NumSpec& n, double pos) {
    pos = std::clamp(pos, 0.0, 1.0);
    if (sliderByRatio(n)) return n.min * std::pow(n.max / n.min, pos);
    return n.min + pos * (n.max - n.min);
  }

  void setNum(const NumSpec& n, double v) {
    if (!(v == v)) return;
    v = std::clamp(v, n.min, n.max);
    if (n.step > 0) v = std::round(v / n.step) * n.step;
    n.set(v);
  }

  // One number row: name, value (tap: calculator), slider under them.
  void numberRow(const SDL_FRect& row, NumSpec n) {
    SDL_Renderer* r = renderer_;
    const float u = unit_;
    const double v = n.get();
    const float half = row.h * 0.5f;
    const bool hasLfo = (n.lfoSlot >= 0 && sheet_ >= 0) || (n.lfo && n.lfo());
    text_.draw(pixelSmall_, n.label, kDark, {row.x, row.y, row.w * (hasLfo ? 0.30f : 0.46f), half});
    if (n.lfoSlot >= 0 && sheet_ >= 0) {
      const int slot = n.lfoSlot;
      const bool on = cues_[static_cast<std::size_t>(sheet_)].geometryLfo[static_cast<std::size_t>(slot)].on;
      button({row.x + row.w * 0.33f, row.y + 0.3f * u, row.w * 0.12f, half - 0.3f * u}, "~", [this, slot] { openLfo(slot); }, true, on);
    } else if (n.lfo && n.lfo()) {
      const auto get = n.lfo;
      const std::string name = n.label;
      button({row.x + row.w * 0.33f, row.y + 0.3f * u, row.w * 0.12f, half - 0.3f * u}, "~",
             [this, get, name] { openParamLfo(get, name); }, true, get()->on);
    }
    const std::string vt = numText(n, v);
    const SDL_FRect vbox {row.x + row.w * 0.48f, row.y + 0.3f * u, row.w * 0.52f, half - 0.3f * u};
    button(vbox, vt, [this, n] { openCalc(n); });
    // the slider: a line, a mark at zero, the stretch from zero to the value, the knob
    const SDL_FRect track {row.x + 1.5f * u, row.y + half + 0.6f * u, row.w - 3 * u, half - 1.2f * u};
    const float mid = track.y + track.h / 2;
    fillRect(r, kDark, {track.x, mid - 0.15f * u, track.w, 0.3f * u});
    auto at = [&](double val) { return track.x + track.w * static_cast<float>(sliderPosOf(n, val)); };
    const float xz = at(n.zero), xv = at(v);
    fillRect(r, kDark, {xz - 0.15f * u, track.y + 0.4f * u, 0.3f * u, track.h - 0.8f * u});
    fillRect(r, kDeep, {std::min(xz, xv), mid - 0.5f * u, std::fabs(xv - xz), u});
    fillRect(r, kDeep, {xv - 1.2f * u, track.y, 2.4f * u, track.h});
    fillRect(r, kMid, {row.x, row.y + row.h - 0.15f * u, row.w, 0.3f * u});
    sliders_.push_back({{row.x, row.y + half, row.w, half}, track, std::move(n)});
  }

  // Chips: one row of choices, the chosen one lit.
  void chipRow(const SDL_FRect& row, const std::vector<std::pair<std::string, std::function<void()>>>& chips,
               const std::vector<bool>& on) {
    const float u = unit_;
    const float gap = 0.8f * u;
    const float cw = (row.w - gap * static_cast<float>(chips.size() - 1)) / static_cast<float>(chips.size());
    for (std::size_t k = 0; k < chips.size(); ++k) {
      button({row.x + static_cast<float>(k) * (cw + gap), row.y + 0.5f * u, cw, row.h - u}, chips[k].first, chips[k].second,
             true, k < on.size() && on[k]);
    }
  }

  void drawSheet() {
    SDL_Renderer* r = renderer_;
    const float u = unit_;
    Cue& c = cues_[static_cast<std::size_t>(sheet_)];
    const SDL_FRect panel = sheetRect_;
    const float top = panel.y;
    const float w = panel.w;
    const float x = panel.x;
    fillRound(r, kBezel, panel, 3 * u);
    const SDL_FRect lcd {x + 2 * u, top + 2 * u, w - 4 * u, panel.h - 4 * u};
    fillRect(r, kLight, lcd);
    const float lx = lcd.x + u, lw = lcd.w - 2 * u;
    if (calcOpen_) {   // the calculator takes the whole panel while it is open
      drawCalc(lcd);
      return;
    }
    if (lfoSlot_ >= 0) {   // ...and so does an LFO
      drawLfo(lcd, c);
      return;
    }
    // the cue, at the top (information only)
    std::string title = std::to_string(sheet_ + 1) + " " + c.name;
    if (sheet_ == active_) title += "  (LIVE)";
    text_.draw(mono_, title, kDeep, {lx, lcd.y + 0.5f * u, lw, 4.5f * u});
    // the tabs and DONE, along the bottom where the thumb is
    const float barH = 7 * u;
    const float barY = lcd.y + lcd.h - barH - 0.5f * u;
    {
      const std::vector<std::pair<const char*, Page>> tabs = {
          {"SET", Page::Source}, {"PLAY", Page::Play}, {"PLACE", Page::Place}, {"LOOK", Page::Look}, {"FX", Page::Fx}, {"SOUND", Page::Sound}};
      // widths by the words, so PLACE and SOUND fit beside FX and SET
      const float dw = 10 * u, gap = 0.6f * u;
      float letters = 0;
      for (const auto& t : tabs) letters += static_cast<float>(std::strlen(t.first)) + 1.5f;
      const float per = (lw - dw - gap * static_cast<float>(tabs.size())) / letters;
      float tx = lx;
      for (std::size_t k = 0; k < tabs.size(); ++k) {
        const Page pg = tabs[k].second;
        const float tw = per * (static_cast<float>(std::strlen(tabs[k].first)) + 1.5f);
        const float at = tx;
        tx += tw + gap;
        button({at, barY, tw, barH}, tabs[k].first,
               [this, pg] { page_ = pg; fxPicking_ = false; typePicking_ = false; }, true, page_ == pg);
      }
      button({lx + lw - dw, barY, dw, barH}, "DONE", [this] { sheet_ = -1; });
    }
    // the page's rows share what is left
    struct Item { float weight; std::function<void(const SDL_FRect&)> draw; };
    std::vector<Item> items;
    switch (page_) {
      case Page::Source: sourceItems(c, items); break;
      case Page::Play: playItems(c, items); break;
      case Page::Place: placeItems(c, items); break;
      case Page::Look: lookItems(c, items); break;
      case Page::Fx: fxItems(c, items); break;
      case Page::Sound: soundItems(c, items); break;
    }
    float total = 0;
    for (const Item& it : items) total += it.weight;
    const float y0 = lcd.y + 5.5f * u, y1 = barY - u;
    // rows share the height: never more than 12 units, and never past the tabs
    const float rowH = std::min((y1 - y0) / std::max(1.0f, total), 12.0f * u);
    float y = y0;
    for (const Item& it : items) {
      const float h = rowH * it.weight;
      it.draw({lx, y, lw, h});
      y += h;
    }
  }

  // ── Effects: the desk's effect stack, run on each frame (engine pixel hook) ──

  static std::string upper(std::string t) {
    for (char& ch : t) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    return t;
  }

  static bool effectsMove(const std::vector<deckboy::effects::CueEffect>& stack) {
    if (deckboy::effects::cueEffectStackAnimates(stack)) return true;
    for (const auto& fx : stack) {
      if (fx.bypassed) continue;
      for (const auto& l : fx.lfo) if (l.on) return true;
    }
    return false;
  }

  // ── Smooth by construction ──
  //
  // Measured on the phone (11-20): Swirl rebuilt on the main thread at
  // 1920x1080 took 21 ms a frame, longer than a frame lasts, and warmed the
  // phone. So an animated generator is built on a worker thread, at the
  // size the picture is drawn, with its effects; the main thread only shows
  // the newest finished frame and never waits for one. If a generator cannot
  // keep up, its picture changes less often; the phone's own screen and
  // touch stay at the display's rate. (A drawing cue keeps the engine's own
  // path: its clock and change detection live there.)

  static bool builtOnWorker(const Cue& c) {
    if (c.kind != CueKind::Pattern || !patternTypeIsAnimated(c.path)) return false;
    return stripPatternMotionSuffix(normalizePatternTypeId(c.path)) != "draw";
  }

  // The size to build at: the program raster halved while half is still at
  // least as wide as the picture is drawn.
  std::pair<int, int> generatorSize() const {
    int w = programW_, h = programH_;
    const float drawn = std::max(1.0f, pictureDrawnWidth());
    while (static_cast<float>(w / 2) >= drawn && h / 2 >= 16) { w /= 2; h /= 2; }
    return {w & ~1, h & ~1};
  }

  void serviceGenerator(const Cue& c) {
    if (!genThread_.joinable()) genThread_ = std::thread([this] { generatorLoop(); });
    std::lock_guard<std::mutex> hold(genLock_);
    if (genReady_) {
      // a GPU look that fails hands the effects back to the worker from the next
      // frame, never a run of frames shown without them
      if (genLookOnGpu_ && !gpuLook(genOut_.pixels.data(), genOut_.width, genOut_.height, c, ++genFrames_, genScale_)) {
        genGpuRefused_ = true;
      } else if (!genLookOnGpu_) {
        engine_->setLookTexture(nullptr, 0, 0);
      }
      engine_->showBuiltFrame(genOut_);   // genOut_ now holds the old buffer
      genReady_ = false;
      ++genShown_;
      if (genSpare_.pixels.empty()) std::swap(genSpare_, genOut_);
    }
    if (!genBusy_) {
      const auto [w, h] = generatorSize();
      genCue_ = c;
      genTime_ = static_cast<double>(SDL_GetTicksNS()) / 1e9;
      genEightSince_ = genTime_ - eightAt_;
      genEightPick_ = eightAsked_ ? eightPick_ : deckboy::core::eightball::kNotAsked;
      genW_ = w;
      genH_ = h;
      genScale_ = static_cast<double>(w) / std::max(1, programW_);
      genAudio_ = engine_->programAudioLevel01();
      genLookOnGpu_ = gpuFx_ && gpuOn_ && !genGpuRefused_ && deckboy::effects::cueEffectStackActive(c.effects) &&
                      deckboy::gpu::gpuEffectsSupportStack(c.effects);
      genEffectsHere_ = !genLookOnGpu_;
      genHaveJob_ = true;
      genBusy_ = true;
      genCv_.notify_one();
    }
  }

  void generatorLoop() {
    std::uint64_t lastTake = 0;
    std::vector<std::vector<std::uint8_t>> state;   // what this worker's effects remember
    for (;;) {
      std::unique_lock<std::mutex> lk(genLock_);
      genCv_.wait(lk, [this] { return genQuit_ || genHaveJob_; });
      if (genQuit_) return;
      Cue cue = genCue_;
      const double t = genTime_, scale = genScale_, audio = genAudio_;
      // The 8 Ball draws from the time since its shake and the answer picked
      // then (buildMagic8Ball reads the pick from the seed on this copy).
      const bool eightBall = stripPatternMotionSuffix(normalizePatternTypeId(cue.path)) == "magic-8-ball";
      if (eightBall) cue.surf.seed = genEightPick_;
      const double buildT = eightBall ? genEightSince_ : t;
      const bool effectsHere = genEffectsHere_;
      const int w = genW_, h = genH_;
      const std::uint64_t take = genTake_;
      genHaveJob_ = false;
      DecodedFrame f = std::move(genSpare_);
      genSpare_ = DecodedFrame {};
      lk.unlock();

      MediaEngine::buildPatternFrameInto(f, cue, buildT, w, h);
      if (effectsHere && !f.pixels.empty() && deckboy::effects::cueEffectStackActive(cue.effects)) {
        if (take != lastTake) state.clear();
        if (state.size() < cue.effects.size()) state.resize(cue.effects.size());
        deckboy::effects::CueEffectContext ctx;
        ctx.width = f.width;
        ctx.height = f.height;
        ctx.frameIndex = ++genFrames_;
        ctx.seconds = t;
        ctx.pixelScale = scale;
        ctx.effectState = &state;
        std::vector<deckboy::effects::CueEffect> modulated;
        const deckboy::effects::LfoTakeScope onceFrom(cue.id);
        const bool moving = deckboy::effects::modulateCueEffectStack(cue.effects, t, t * 2.0, modulated, audio);
        deckboy::effects::applyCueEffectStack(f.pixels, moving ? modulated : cue.effects, ctx);
      }
      lastTake = take;

      lk.lock();
      if (take == genTake_ && !f.pixels.empty()) {
        std::swap(genOut_, f);
        genReady_ = true;
      }
      if (genSpare_.pixels.empty()) genSpare_ = std::move(f);
      genBusy_ = false;
    }
  }

  // The engine's pixel hook only while the live cue has a look for it (a
  // hooked frame is copied first); a worker-built frame brings its own.
  void updatePixelHook() {
    bool want = false;
    if (active_ >= 0 && active_ < static_cast<int>(cues_.size())) {
      const Cue& c = cues_[static_cast<std::size_t>(active_)];
      want = !builtOnWorker(c) && !isCameraCue(c) && deckboy::effects::cueEffectStackActive(c.effects);
    }
    if (want == hookSet_) return;
    hookSet_ = want;
    if (want) engine_->setPixelHook([this](std::vector<std::uint8_t>& px, int& w, int& h, std::uint64_t index) { runEffects(px, w, h, index); });
    else engine_->setPixelHook(nullptr);
  }

  // The cue's whole stack on the GPU, if every effect in it has a GPU
  // version: the engine draws the result in place of the frame. False when
  // the CPU must run it (no GPU effects, an effect without a GPU version, or
  // any GPU fault), and the engine is told to draw the frame as uploaded.
  bool gpuLook(const std::uint8_t* px, int w, int h, const Cue& c, std::uint64_t index, double scale) {
    if (!gpuFx_ || !gpuOn_ || !deckboy::gpu::gpuEffectsSupportStack(c.effects)) {
      engine_->setLookTexture(nullptr, 0, 0);
      return false;
    }
    deckboy::effects::CueEffectContext ctx;
    ctx.width = w;
    ctx.height = h;
    ctx.frameIndex = index;
    const double secs = static_cast<double>(SDL_GetTicksNS()) / 1e9;
    ctx.seconds = secs;
    ctx.pixelScale = scale;
    // an effect that remembers (Mega Ripple's water), as the CPU path -- sized
    // here too: a take empties it, and an unsized slot made the plan refuse
    if (fxState_.size() < c.effects.size()) fxState_.resize(c.effects.size());
    ctx.effectState = &fxState_;
    std::vector<deckboy::effects::CueEffect> modulated;
    const deckboy::effects::LfoTakeScope onceFrom(c.id);
    const bool moving = deckboy::effects::modulateCueEffectStack(c.effects, secs, secs * 2.0, modulated, engine_->programAudioLevel01());
    const Uint64 started = SDL_GetPerformanceCounter();
    SDL_Texture* t = deckboy::gpu::runGpuEffects(gpuFx_, 0, px, w, h, moving ? modulated : c.effects, ctx);
    const double ms = static_cast<double>(SDL_GetPerformanceCounter() - started) * 1000.0 / static_cast<double>(SDL_GetPerformanceFrequency());
    fxMs_ = fxMs_ * 0.97 + ms * 0.03;
    engine_->setLookTexture(t, w, h);
    return t != nullptr;
  }

  // How wide the picture is drawn, in screen pixels: the output's width when
  // one is connected, else the phone's own picture.
  float pictureDrawnWidth() const {
    if (!outputLabel_.empty()) return static_cast<float>(programW_);
    if (phoneFull_) return std::max(pxW_, pxH_);
    return picRect_.w;
  }

  void runEffects(std::vector<std::uint8_t>& px, int& w, int& h, std::uint64_t index) {
    if (active_ < 0 || active_ >= static_cast<int>(cues_.size())) return;
    const Cue& c = cues_[static_cast<std::size_t>(active_)];
    if (!deckboy::effects::cueEffectStackActive(c.effects)) return;
    if (fxState_.size() < c.effects.size()) fxState_.resize(c.effects.size());
    const Uint64 started = SDL_GetPerformanceCounter();
    // At the size the picture is drawn (the desk's layerFxShrinkFor): halved
    // while half is still at least as wide as it is shown. Box-averaged, so
    // nothing is lost that the screen could have shown.
    int shrink = 1;
    const float drawn = std::max(1.0f, pictureDrawnWidth());
    while (fxShrinkOn_ && static_cast<float>(w / (shrink * 2)) >= drawn && h / (shrink * 2) >= 16) shrink *= 2;
    if (shrink > 1) {
      const int sw = w / shrink, sh = h / shrink;
      fxSmall_.resize(static_cast<std::size_t>(sw) * static_cast<std::size_t>(sh) * 4);
      const std::uint8_t* src = px.data();
      std::uint8_t* dst = fxSmall_.data();
      const int stride = w * 4, area = shrink * shrink;
      deckboy::effects::detail::parallelRows(sh, sw, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
          for (int x = 0; x < sw; ++x) {
            unsigned sum[4] = {0, 0, 0, 0};
            for (int dy = 0; dy < shrink; ++dy) {
              const std::uint8_t* row = src + static_cast<std::size_t>(y * shrink + dy) * stride + static_cast<std::size_t>(x * shrink) * 4;
              for (int dx = 0; dx < shrink; ++dx) {
                sum[0] += row[dx * 4];
                sum[1] += row[dx * 4 + 1];
                sum[2] += row[dx * 4 + 2];
                sum[3] += row[dx * 4 + 3];
              }
            }
            std::uint8_t* o = dst + (static_cast<std::size_t>(y) * sw + x) * 4;
            for (int k = 0; k < 4; ++k) o[k] = static_cast<std::uint8_t>(sum[k] / area);
          }
        }
      });
      px.swap(fxSmall_);
      w = sw;
      h = sh;
    }
    if (gpuLook(px.data(), w, h, c, index, 1.0 / shrink)) return;   // the frame goes up as it is; the look is drawn
    deckboy::effects::CueEffectContext ctx;
    ctx.width = w;
    ctx.height = h;
    ctx.pixelScale = 1.0 / shrink;
    ctx.frameIndex = index;
    const double secs = static_cast<double>(SDL_GetTicksNS()) / 1e9;
    ctx.seconds = secs;
    ctx.effectState = &fxState_;
    std::vector<deckboy::effects::CueEffect> modulated;
    const deckboy::effects::LfoTakeScope onceFrom(c.id);
    const bool moving = deckboy::effects::modulateCueEffectStack(c.effects, secs, secs * 2.0, modulated, engine_->programAudioLevel01());
    deckboy::effects::applyCueEffectStack(px, moving ? modulated : c.effects, ctx);
    // the time effects take, averaged over about a second (STATUS fx_ms=)
    const double ms = static_cast<double>(SDL_GetPerformanceCounter() - started) * 1000.0 / static_cast<double>(SDL_GetPerformanceFrequency());
    fxMs_ = fxMs_ * 0.97 + ms * 0.03;
  }

  // An edit that can change whether the cue on air needs CPU frames: it
  // takes the new look without restarting where the engine can.
  void lookChanged(int i) {
    if (i != active_ || i < 0) return;
    const Cue& c = cues_[static_cast<std::size_t>(i)];
    engine_->syncActiveCueSnapshot(forEngine(c));
    if (!engine_->adoptLookWithoutRestart(forEngine(c))) take(i);
  }

  // The desk's order: the basics first, then the rest as they were added.
  static std::vector<deckboy::effects::CueEffectKind> effectChoices() {
    using deckboy::effects::CueEffectKind;
    std::vector<CueEffectKind> out = {CueEffectKind::Levels, CueEffectKind::Curves, CueEffectKind::Colour,
                                      CueEffectKind::ColourReplace, CueEffectKind::Blur, CueEffectKind::Sharpen,
                                      CueEffectKind::Glow, CueEffectKind::Mirror, CueEffectKind::Mosaic,
                                      CueEffectKind::Edges, CueEffectKind::LumaKey, CueEffectKind::Strobe};
    for (int k = 1; k < static_cast<int>(CueEffectKind::Count); ++k) {
      const auto kind = static_cast<CueEffectKind>(k);
      if (std::find(out.begin(), out.end(), kind) == out.end()) out.push_back(kind);
    }
    return out;
  }

  void addEffect(int i, deckboy::effects::CueEffectKind kind) {
    Cue& c = cues_[static_cast<std::size_t>(i)];
    if (c.effects.size() >= 12) {
      notice_ = "Twelve effects is the most a cue can have";
      noticeUntil_ = SDL_GetTicks() + 3000;
      return;
    }
    deckboy::effects::CueEffect fx;
    fx.kind = kind;
    fx.amount = 1.0f;
    deckboy::effects::applyCueEffectArrivalDefaults(fx);
    c.effects.push_back(fx);
    fxShown_ = static_cast<int>(c.effects.size()) - 1;
    fxPicking_ = false;
    notice_ = deckboy::core::i18n::format("Added {1}", {upper(deckboy::core::i18n::translate(deckboy::effects::cueEffectLabel(kind)))});
    noticeUntil_ = SDL_GetTicks() + 2000;
    lookChanged(i);
  }

  template <class Items>
  void fxItems(Cue& c, Items& items) {
    using namespace deckboy::effects;
    const int i = sheet_;
    if (fxPicking_) {   // the picker: two to a row, a page at a time
      const std::vector<CueEffectKind> all = effectChoices();
      constexpr int kPerPage = 16;
      const int pages = (static_cast<int>(all.size()) + kPerPage - 1) / kPerPage;
      fxPickPage_ = std::clamp(fxPickPage_, 0, pages - 1);
      items.push_back({1.0f, [this, pages](const SDL_FRect& row) {
        const float u = unit_, bw = 9 * u;
        button({row.x, row.y + 0.4f * u, bw, row.h - 0.8f * u}, "<", [this] { --fxPickPage_; }, fxPickPage_ > 0);
        text_.draw(pixelSmall_, "ADD AN EFFECT  " + std::to_string(fxPickPage_ + 1) + "/" + std::to_string(pages), kDeep,
                   {row.x + bw + u, row.y, row.w - 2 * bw - 2 * u, row.h}, true);
        button({row.x + row.w - bw, row.y + 0.4f * u, bw, row.h - 0.8f * u}, ">", [this] { ++fxPickPage_; }, fxPickPage_ < pages - 1);
      }});
      for (int k = 0; k < kPerPage; k += 2) {
        const int a = fxPickPage_ * kPerPage + k;
        if (a >= static_cast<int>(all.size())) break;
        items.push_back({1.0f, [this, i, a, all](const SDL_FRect& row) {
          const float u = unit_, bw = (row.w - u) / 2;
          for (int q = 0; q < 2 && a + q < static_cast<int>(all.size()); ++q) {
            const CueEffectKind kind = all[static_cast<std::size_t>(a + q)];
            button({row.x + static_cast<float>(q) * (bw + u), row.y + 0.3f * u, bw, row.h - 0.6f * u}, upper(cueEffectLabel(kind)),
                   [this, i, kind] { addEffect(i, kind); });
          }
        }});
      }
      items.push_back({1.0f, [this](const SDL_FRect& row) {
        button({row.x, row.y + 0.3f * unit_, row.w, row.h - 0.6f * unit_}, "CANCEL", [this] { fxPicking_ = false; });
      }});
      return;
    }
    const int n = static_cast<int>(c.effects.size());
    fxShown_ = std::clamp(fxShown_, 0, std::max(0, n - 1));
    if (n == 0) {
      items.push_back({1.0f, [this](const SDL_FRect& row) {
        text_.draw(mono_, "No effects on this cue.", kDark, row);
      }});
    } else {
      // which effect: < 2/3 Blur >, with ON and REMOVE
      items.push_back({1.0f, [this, i, n](const SDL_FRect& row) {
        const float u = unit_, bw = 8 * u;
        Cue& cc = cues_[static_cast<std::size_t>(i)];
        CueEffect& fx = cc.effects[static_cast<std::size_t>(fxShown_)];
        button({row.x, row.y + 0.4f * u, bw, row.h - 0.8f * u}, "<", [this] { --fxShown_; }, fxShown_ > 0);
        text_.draw(mono_, std::to_string(fxShown_ + 1) + "/" + std::to_string(n) + " " + upper(cueEffectLabel(fx.kind)), kDeep,
                   {row.x + bw + u, row.y, row.w - 3 * bw - 13 * u, row.h});
        button({row.x + row.w - 2 * bw - 13 * u, row.y + 0.4f * u, bw, row.h - 0.8f * u}, ">", [this] { ++fxShown_; }, fxShown_ < n - 1);
        button({row.x + row.w - bw - 12 * u, row.y + 0.4f * u, 11 * u, row.h - 0.8f * u}, fx.bypassed ? "OFF" : "ON",
               [this, i] { auto& f = cues_[static_cast<std::size_t>(i)].effects[static_cast<std::size_t>(fxShown_)]; f.bypassed = !f.bypassed; lookChanged(i); },
               true, !fx.bypassed);
        button({row.x + row.w - bw, row.y + 0.4f * u, bw, row.h - 0.8f * u}, "X", [this, i] {
          auto& st = cues_[static_cast<std::size_t>(i)].effects;
          st.erase(st.begin() + fxShown_);
          fxState_.clear();
          lookChanged(i);
        });
      }});
      // the amount, then each parameter the effect names
      auto param = [this, i](int which) {
        return [this, i, which](const SDL_FRect& row) {
          Cue& cc = cues_[static_cast<std::size_t>(i)];
          if (fxShown_ >= static_cast<int>(cc.effects.size())) return;
          const CueEffect& fx = cc.effects[static_cast<std::size_t>(fxShown_)];
          NumSpec s;
          s.label = which < 0 ? std::string("AMOUNT") : upper(cueEffectParamLabelFor(fx, which));
          s.unit = "%";
          s.min = 0;
          s.max = 100;
          s.step = 1;
          s.reset = which < 0 ? 100 : 50;
          s.get = [this, i, which] {
            CueEffect& f = cues_[static_cast<std::size_t>(i)].effects[static_cast<std::size_t>(fxShown_)];
            return (which < 0 ? f.amount : cueEffectParam(f, which)) * 100.0;
          };
          s.set = [this, i, which](double v) {
            CueEffect& f = cues_[static_cast<std::size_t>(i)].effects[static_cast<std::size_t>(fxShown_)];
            (which < 0 ? f.amount : cueEffectParam(f, which)) = static_cast<float>(v / 100.0);
            cueEdited(i, false);
          };
          // its oscillator, as on the desk: slot 4 is the amount's
          const int e = fxShown_;
          s.lfo = [this, i, e, which]() -> deckboy::effects::ParamLfo* {
            if (i < 0 || i >= static_cast<int>(cues_.size())) return nullptr;
            auto& stack = cues_[static_cast<std::size_t>(i)].effects;
            if (e < 0 || e >= static_cast<int>(stack.size())) return nullptr;
            CueEffect& f = stack[static_cast<std::size_t>(e)];
            const int slot = which < 0 ? 4 : deckboy::effects::cueEffectLfoIndex(which);
            if (slot < 0 || slot >= static_cast<int>(std::size(f.lfo))) return nullptr;
            return &f.lfo[static_cast<std::size_t>(slot)];
          };
          numberRow(row, s);
        };
      };
      items.push_back({1.0f, param(-1)});
      const CueEffect& shown = c.effects[static_cast<std::size_t>(fxShown_)];
      for (int which = 0; which < kCueEffectParamSlots; ++which) {
        const char* label = cueEffectParamLabelFor(shown, which);
        if (label && *label) items.push_back({1.0f, param(which)});
      }
    }
    items.push_back({1.0f, [this](const SDL_FRect& row) {
      button({row.x, row.y + 0.3f * unit_, row.w, row.h - 0.6f * unit_}, "ADD AN EFFECT", [this] { fxPicking_ = true; });
    }});
  }

  template <class Items>
  void playItems(Cue& c, Items& items) {
    const float u = unit_;
    const int i = sheet_;
    auto secs = [](double v) { char b[16]; std::snprintf(b, sizeof b, "%.1f s", v); return std::string(b); };
    (void)secs;
    if (cueHasTimeline(c)) {
      // the filmstrip: the clip's own frames, IN and OUT handles to drag
      items.push_back({1.6f, [this, &c](const SDL_FRect& row) { drawFilmstrip(c, row); }});
      auto trimRow = [this, &c, i](bool in) {
        return [this, &c, i, in](const SDL_FRect& row) {
          const float uu = unit_;
          const double f = cueFrame(c);
          text_.draw(pixelSmall_, in ? "IN" : "OUT", kDark, {row.x, row.y, 8 * uu, row.h});
          NumSpec n;
          n.label = in ? "IN" : "OUT";
          n.unit = "s";
          n.decimals = 2;
          n.min = in ? 0.0 : cueIn(c) + f;
          n.max = in ? cueOut(c) - f : c.duration;
          n.zero = n.min;
          n.reset = in ? 0.0 : c.duration;
          n.get = [this, i, in] { const Cue& cc = cues_[static_cast<std::size_t>(i)]; return in ? cueIn(cc) : cueOut(cc); };
          n.set = [this, i, in](double t) {
            Cue& cc = cues_[static_cast<std::size_t>(i)];
            if (in) cc.inPointSeconds = t; else cc.outPointSeconds = t;
            cueEdited(i, true);
          };
          const float bw = 8 * uu, g = 0.8f * uu;
          button({row.x + 9 * uu, row.y + 0.5f * uu, row.w - 9 * uu - 3 * (bw + g), row.h - uu},
                 timecode(in ? cueIn(c) : cueOut(c), c.fps), [this, n] { openCalc(n); });
          button({row.x + row.w - 3 * bw - 2 * g, row.y + 0.5f * uu, bw, row.h - uu}, "<", [this, in, f] { nudgeTrim(in, -f); });
          button({row.x + row.w - 2 * bw - g, row.y + 0.5f * uu, bw, row.h - uu}, ">", [this, in, f] { nudgeTrim(in, f); });
          button({row.x + row.w - bw, row.y + 0.5f * uu, bw, row.h - uu}, "SET", [this, in] { if (sheet_ == active_) setInOut(in); },
                 sheet_ == active_);
        };
      };
      items.push_back({1.0f, trimRow(true)});
      items.push_back({1.0f, trimRow(false)});
    } else {
      trimBar_ = {};
      items.push_back({1.0f, [this, i](const SDL_FRect& row) {
        NumSpec n;
        n.label = "SHOW FOR";
        n.zeroText = "until GO";
        n.unit = "s";
        n.decimals = 1;
        n.min = 0;
        n.max = 120;
        n.step = 0.5;
        n.presets = {{"UNTIL GO", 0}, {"5 S", 5}, {"10 S", 10}};
        n.get = [this, i] { return cues_[static_cast<std::size_t>(i)].stillDurationSeconds; };
        n.set = [this, i](double v) { cues_[static_cast<std::size_t>(i)].stillDurationSeconds = v; cueEdited(i, false); };
        numberRow(row, n);
      }});
    }
    items.push_back({1.0f, [this, &c, i](const SDL_FRect& row) {
      const EndMode m = endModeOf(c);
      auto set = [this, i](EndMode md) { return [this, i, md] { setEndMode(cues_[static_cast<std::size_t>(i)], md); cueEdited(i, false); }; };
      chipRow(row, {{"HOLD", set(EndMode::Hold)}, {"LOOP", set(EndMode::Loop)}, {"NEXT", set(EndMode::Next)}},
              {m == EndMode::Hold, m == EndMode::Loop, m == EndMode::Next});
    }});
    if (cueDirectionApplies(c)) {
      items.push_back({1.0f, [this, &c, i](const SDL_FRect& row) {
        auto set = [this, i](int k) { return [this, i, k] { cues_[static_cast<std::size_t>(i)].playDirection = k; cueEdited(i, false); if (k) buzz("spin"); }; };
        std::string rev = "REVERSE", bou = "BOUNCE";
        if (c.playDirection != kCueForward && !directionReady(c)) {
          const int pct = dirBusy_.load() && dirJob_.cueId == c.id ? static_cast<int>(dirProgress_.load() * 100) : 0;
          (c.playDirection == kCueReverse ? rev : bou) += " " + std::to_string(pct) + "%";
        }
        chipRow(row, {{"FORWARD", set(0)}, {rev, set(1)}, {bou, set(2)}},
                {c.playDirection == 0, c.playDirection == 1, c.playDirection == 2});
      }});
      items.push_back({1.0f, [this, i](const SDL_FRect& row) {
        NumSpec n;
        n.label = "SPEED";
        n.unit = "x";
        n.decimals = 2;
        n.min = 0.25;
        n.max = 4;
        n.zero = 1;
        n.step = 0.05;
        n.reset = 1;
        n.presets = {{"HALF", 0.5}, {"NORMAL", 1}, {"DOUBLE", 2}};
        n.get = [this, i] { return cues_[static_cast<std::size_t>(i)].playbackSpeed; };
        n.set = [this, i](double v) {
          Cue& cc = cues_[static_cast<std::size_t>(i)];
          cc.playbackSpeed = v;
          if (i == active_) engine_->refreshActiveCueRuntime(&forEngine(cc));
        };
        numberRow(row, n);
      }});
    }
    auto secondsRow = [this, i](const char* label, double Cue::*field) {
      return [this, i, label, field](const SDL_FRect& row) {
        NumSpec n;
        n.label = label;
        n.unit = "s";
        n.decimals = 1;
        n.min = 0;
        n.max = 10;
        n.step = 0.1;
        n.presets = {{"NONE", 0}, {"HALF", 0.5}, {"1 S", 1}};
        n.get = [this, i, field] { return cues_[static_cast<std::size_t>(i)].*field; };
        n.set = [this, i, field](double v) { cues_[static_cast<std::size_t>(i)].*field = v; cueEdited(i, false); };
        numberRow(row, n);
      };
    };
    items.push_back({1.0f, secondsRow("FADE IN", &Cue::fadeInSeconds)});
    items.push_back({1.0f, secondsRow("FADE OUT", &Cue::fadeOutSeconds)});
    items.push_back({1.0f, [this, &c, i](const SDL_FRect& row) {
      const float uu = unit_;
      // the label as wide as it is (in the phone's language), not 20 units:
      // that cut the style short ("Dissol...") on a narrow screen
      int hw = 0, hh = 0;
      const std::string heading = deckboy::core::i18n::translate("TRANSITION");
      if (pixelSmall_) deckboy::render::shaping::textSize(pixelSmall_, heading.c_str(), 0, &hw, &hh);
      const float headW = std::min(row.w * 0.4f, static_cast<float>(hw) + uu);
      text_.draw(pixelSmall_, "TRANSITION", kDark, {row.x, row.y, headW, row.h});
      const float bw = 7 * uu;
      button({row.x + headW, row.y + 0.5f * uu, bw, row.h - uu}, "<", [this] { stepCueStyle(-1); });
      const std::string label = (c.cueTransitionStyle.empty() ? styleName(listStyle_) : styleName(cueStyle(c))) + ", " +
                                (c.cueTransitionSeconds < 0 ? std::to_string(listGlide()).substr(0, 3) : std::to_string(c.cueTransitionSeconds).substr(0, 3)) + " s";
      NumSpec n;
      n.label = "TRANSITION";
      n.unit = "s";
      n.decimals = 1;
      n.min = 0;
      n.max = 10;
      n.step = 0.1;
      n.presets = {{"CUT", 0}, {"HALF", 0.5}, {"1 S", 1}};
      n.get = [this, i] { const Cue& cc = cues_[static_cast<std::size_t>(i)]; return cc.cueTransitionSeconds < 0 ? listGlide() : cc.cueTransitionSeconds; };
      n.set = [this, i](double v) { cues_[static_cast<std::size_t>(i)].cueTransitionSeconds = v; };
      button({row.x + headW + bw + 0.8f * uu, row.y + 0.5f * uu, row.w - headW - 2 * bw - 1.6f * uu, row.h - uu}, label, [this, n] { openCalc(n); });
      button({row.x + row.w - bw, row.y + 0.5f * uu, bw, row.h - uu}, ">", [this] { stepCueStyle(1); });
    }});
    // a text cue's words, typed on the phone
    if (cues_[static_cast<std::size_t>(i)].kind == CueKind::Text) {
      items.push_back({1.0f, [this, i](const SDL_FRect& row) {
        chipRow(row, {{"WORDS", [this, i] { beginWords(i); }}}, {false});
      }});
    }
    // what you do with the cue itself
    // (two rows of three: six in one row cut "PLAY NEXT" short on every phone)
    items.push_back({1.0f, [this, i](const SDL_FRect& row) {
      const int qp = queuePlace(cues_[static_cast<std::size_t>(i)]);
      chipRow(row, {{qp ? "NEXT " + std::to_string(qp) : std::string("PLAY NEXT"), [this, i] { toggleQueued(i); }},
                    {"RENAME", [this, i] { beginRename(i); }},
                    {"COPY", [this] { duplicateSheetCue(); }}},
              {qp > 0, false, false});
    }});
    items.push_back({1.0f, [this](const SDL_FRect& row) {
      chipRow(row, {{"UP", [this] { moveSheetCue(-1); }},
                    {"DOWN", [this] { moveSheetCue(1); }},
                    {confirmDelete_ ? "ON AIR. SURE?" : "DELETE", [this] { deleteSheetCue(); }}},
              {false, false, confirmDelete_});
    }});
    (void)u;
  }

  template <class Items>
  void placeItems(Cue& c, Items& items) {
    const int i = sheet_;
    const double W = static_cast<double>(programW_), H = static_cast<double>(programH_);
    if (i != active_) {
      items.push_back({0.6f, [this](const SDL_FRect& row) {
        text_.draw(mono_, "Not on air: the picture shows it once taken.", kDark, row);
      }});
    }
    items.push_back({1.0f, [this, &c, i](const SDL_FRect& row) {
      auto set = [this, i](ScaleMode m) { return [this, i, m] { cues_[static_cast<std::size_t>(i)].scaleMode = m; cueEdited(i, false); }; };
      chipRow(row, {{"FIT", set(ScaleMode::Fit)}, {"FILL", set(ScaleMode::Fill)}, {"STRETCH", set(ScaleMode::Stretch)}, {"1:1", set(ScaleMode::Unscaled)}},
              {c.scaleMode == ScaleMode::Fit, c.scaleMode == ScaleMode::Fill, c.scaleMode == ScaleMode::Stretch, c.scaleMode == ScaleMode::Unscaled});
    }});
    items.push_back({1.0f, [this, i](const SDL_FRect& row) {
      NumSpec n;
      n.label = linkScale_ ? "SCALE" : "WIDTH";
      n.lfoSlot = kGeoLfoScaleX;
      n.unit = "%";
      n.min = 5;
      n.max = 400;
      n.zero = 100;
      n.step = 1;
      n.reset = 100;
      n.presets = {{"HALF", 50}, {"100 %", 100}, {"DOUBLE", 200}};
      n.get = [this, i] { return cues_[static_cast<std::size_t>(i)].outputScaleX * 100.0; };
      n.set = [this, i](double v) {
        Cue& cc = cues_[static_cast<std::size_t>(i)];
        cc.outputScaleX = static_cast<float>(v / 100.0);
        if (linkScale_) cc.outputScaleY = cc.outputScaleX;
        cueEdited(i, false);
      };
      numberRow(row, n);
    }});
    if (!linkScale_) {
      items.push_back({1.0f, [this, i](const SDL_FRect& row) {
        NumSpec n;
        n.label = "HEIGHT";
        n.unit = "%";
        n.min = 5;
        n.max = 400;
        n.zero = 100;
        n.step = 1;
        n.reset = 100;
        n.get = [this, i] { return cues_[static_cast<std::size_t>(i)].outputScaleY * 100.0; };
        n.set = [this, i](double v) { cues_[static_cast<std::size_t>(i)].outputScaleY = static_cast<float>(v / 100.0); cueEdited(i, false); };
        numberRow(row, n);
      }});
    }
    auto offsetRow = [this, i](bool horizontal, double extent) {
      return [this, i, horizontal, extent](const SDL_FRect& row) {
        NumSpec n;
        n.label = horizontal ? "X" : "Y";
        n.lfoSlot = horizontal ? kGeoLfoOffsetX : kGeoLfoOffsetY;
        n.unit = "px";
        n.min = -extent;
        n.max = extent;
        n.step = 1;
        n.percentOf = extent;
        n.presets = {{"CENTRE", 0}, {horizontal ? "LEFT HALF" : "UP HALF", -extent / 4}, {horizontal ? "RIGHT HALF" : "DOWN HALF", extent / 4}};
        n.get = [this, i, horizontal] { const Cue& cc = cues_[static_cast<std::size_t>(i)]; return static_cast<double>(horizontal ? cc.outputOffsetX : cc.outputOffsetY); };
        n.set = [this, i, horizontal](double v) {
          Cue& cc = cues_[static_cast<std::size_t>(i)];
          (horizontal ? cc.outputOffsetX : cc.outputOffsetY) = static_cast<float>(v);
          cueEdited(i, false);
        };
        // the other axis, for the XY pad
        n.pairIsY = horizontal;
        n.pairExtent = horizontal ? static_cast<double>(programH_) : static_cast<double>(programW_);
        n.pairGet = [this, i, horizontal] { const Cue& cc = cues_[static_cast<std::size_t>(i)]; return static_cast<double>(horizontal ? cc.outputOffsetY : cc.outputOffsetX); };
        n.pairSet = [this, i, horizontal](double v) {
          Cue& cc = cues_[static_cast<std::size_t>(i)];
          (horizontal ? cc.outputOffsetY : cc.outputOffsetX) = static_cast<float>(v);
          cueEdited(i, false);
        };
        numberRow(row, n);
      };
    };
    items.push_back({1.0f, offsetRow(true, W)});
    items.push_back({1.0f, offsetRow(false, H)});
    items.push_back({1.0f, [this, i](const SDL_FRect& row) {
      NumSpec n;
      n.label = "ROTATION";
      n.lfoSlot = kGeoLfoRotation;
      n.unit = "deg";
      n.decimals = 1;
      n.min = -180;
      n.max = 180;
      n.step = 0.5;
      n.presets = {{"LEVEL", 0}, {"90 LEFT", -90}, {"90 RIGHT", 90}};
      n.get = [this, i] { return static_cast<double>(cues_[static_cast<std::size_t>(i)].outputRotationDegrees); };
      n.set = [this, i](double v) { cues_[static_cast<std::size_t>(i)].outputRotationDegrees = static_cast<float>(v); cueEdited(i, false); };
      numberRow(row, n);
    }});
    items.push_back({1.0f, [this, &c, i](const SDL_FRect& row) {
      chipRow(row, {{"FLIP H", [this, i] { Cue& cc = cues_[static_cast<std::size_t>(i)]; cc.flipHorizontal = !cc.flipHorizontal; cueEdited(i, false); }},
                    {"FLIP V", [this, i] { Cue& cc = cues_[static_cast<std::size_t>(i)]; cc.flipVertical = !cc.flipVertical; cueEdited(i, false); }},
                    {"LINK W/H", [this, i] {
                       linkScale_ = !linkScale_;
                       if (linkScale_) { Cue& cc = cues_[static_cast<std::size_t>(i)]; cc.outputScaleY = cc.outputScaleX; cueEdited(i, false); }
                     }}},
              {c.flipHorizontal, c.flipVertical, linkScale_});
    }});
    // WIGGLE: the Lower Third's bob and tilt, on any picture (Cue::geometryWiggle).
    items.push_back({1.0f, [this, &c, i](const SDL_FRect& row) {
      chipRow(row, {{"WIGGLE", [this, i] { Cue& cc = cues_[static_cast<std::size_t>(i)]; cc.geometryWiggle = !cc.geometryWiggle; cueEdited(i, false); }}},
              {c.geometryWiggle});
    }});
    auto cropPair = [this, i](const char* a, float Cue::*fa, const char* b, float Cue::*fb) {
      return [this, i, a, fa, b, fb](const SDL_FRect& row) {
        const float g = unit_;
        for (int k = 0; k < 2; ++k) {
          float Cue::*f = k ? fb : fa;
          NumSpec n;
          n.label = k ? b : a;
          n.unit = "%";
          n.min = 0;
          n.max = 90;
          n.step = 1;
          n.get = [this, i, f] { return cues_[static_cast<std::size_t>(i)].*f * 100.0; };
          n.set = [this, i, f](double v) { cues_[static_cast<std::size_t>(i)].*f = static_cast<float>(v / 100.0); cueEdited(i, false); };
          numberRow({row.x + static_cast<float>(k) * (row.w / 2 + g / 2), row.y, row.w / 2 - g / 2, row.h}, n);
        }
      };
    };
    items.push_back({1.0f, cropPair("CROP L", &Cue::cropLeft, "CROP R", &Cue::cropRight)});
    items.push_back({1.0f, cropPair("CROP TOP", &Cue::cropTop, "CROP BOT", &Cue::cropBottom)});
    items.push_back({1.0f, [this, i](const SDL_FRect& row) {
      chipRow(row, {{"RESET PLACE", [this, i] { resetPlace(i); }}}, {false});
    }});
  }

  void resetPlace(int i) {
    Cue& cc = cues_[static_cast<std::size_t>(i)];
    cc.outputScaleX = cc.outputScaleY = 1.0f;
    cc.outputOffsetX = cc.outputOffsetY = 0.0f;
    cc.outputRotationDegrees = 0.0f;
    cc.cropLeft = cc.cropRight = cc.cropTop = cc.cropBottom = 0.0f;
    cc.flipHorizontal = cc.flipVertical = false;
    cueEdited(i, false);
  }

  template <class Items>
  void lookItems(Cue& c, Items& items) {
    const int i = sheet_;
    auto pctRow = [this, i](const char* label, float Cue::*f) {
      return [this, i, label, f](const SDL_FRect& row) {
        NumSpec n;
        n.label = label;
        n.unit = "%";
        n.min = 0;
        n.max = 200;
        n.zero = 100;
        n.step = 1;
        n.reset = 100;
        n.presets = {{"NONE", 0}, {"NORMAL", 100}, {"DOUBLE", 200}};
        n.get = [this, i, f] { return cues_[static_cast<std::size_t>(i)].*f * 100.0; };
        n.set = [this, i, f](double v) { cues_[static_cast<std::size_t>(i)].*f = static_cast<float>(v / 100.0); cueEdited(i, false); };
        numberRow(row, n);
      };
    };
    items.push_back({1.0f, pctRow("BRIGHTNESS", &Cue::brightness)});
    items.push_back({1.0f, pctRow("CONTRAST", &Cue::contrast)});
    items.push_back({1.0f, pctRow("SATURATION", &Cue::saturation)});
    items.push_back({1.0f, [this, i](const SDL_FRect& row) {
      NumSpec n;
      n.label = "HUE";
      n.unit = "deg";
      n.min = -180;
      n.max = 180;
      n.step = 1;
      n.get = [this, i] { return static_cast<double>(cues_[static_cast<std::size_t>(i)].hueShift); };
      n.set = [this, i](double v) { cues_[static_cast<std::size_t>(i)].hueShift = static_cast<float>(v); cueEdited(i, false); };
      numberRow(row, n);
    }});
    items.push_back({1.0f, [this, &c, i](const SDL_FRect& row) {
      chipRow(row, {{c.chromaKeyEnabled ? "GREEN SCREEN ON" : "GREEN SCREEN", [this, i] {
                       Cue& cc = cues_[static_cast<std::size_t>(i)];
                       cc.chromaKeyEnabled = !cc.chromaKeyEnabled;
                       cueEdited(i, false);
                     }}}, {c.chromaKeyEnabled});
    }});
    if (c.chromaKeyEnabled) {
      auto keyRow = [this, i](const char* label, float Cue::*f, double max) {
        return [this, i, label, f, max](const SDL_FRect& row) {
          NumSpec n;
          n.label = label;
          n.min = 0;
          n.max = max;
          n.step = 1;
          n.get = [this, i, f] { return static_cast<double>(cues_[static_cast<std::size_t>(i)].*f); };
          n.set = [this, i, f](double v) { cues_[static_cast<std::size_t>(i)].*f = static_cast<float>(v); cueEdited(i, false); };
          numberRow(row, n);
        };
      };
      items.push_back({1.0f, keyRow("KEY REACH", &Cue::chromaKeyTolerance, 255)});
      items.push_back({1.0f, keyRow("KEY SOFTNESS", &Cue::chromaKeySoftness, 128)});
    }
    items.push_back({1.0f, [this, i](const SDL_FRect& row) {
      chipRow(row, {{"RESET LOOK", [this, i] {
                       Cue& cc = cues_[static_cast<std::size_t>(i)];
                       cc.brightness = cc.contrast = cc.saturation = 1.0f;
                       cc.hueShift = 0.0f;
                       cc.chromaKeyEnabled = false;
                       cueEdited(i, false);
                     }}}, {false});
    }});
  }

  template <class Items>
  void soundItems(Cue& c, Items& items) {
    const int i = sheet_;
    items.push_back({1.4f, [this](const SDL_FRect& row) { drawMeter(row, true); }});
    if (!(c.hasAudio || c.kind == CueKind::Audio)) {
      items.push_back({1.0f, [this](const SDL_FRect& row) { text_.draw(mono_, "This cue has no sound.", kDark, row); }});
      return;
    }
    items.push_back({1.0f, [this, &c, i](const SDL_FRect& row) {
      chipRow(row, {{c.audioEnabled ? "SOUND ON" : "SOUND OFF", [this, i] {
                       Cue& cc = cues_[static_cast<std::size_t>(i)];
                       cc.audioEnabled = !cc.audioEnabled;
                       if (i == active_) engine_->refreshActiveCueRuntime(&forEngine(cc));
                     }},
                    {"MONO", [this, i] { Cue& cc = cues_[static_cast<std::size_t>(i)]; cc.audioMono = !cc.audioMono; cueEdited(i, false); }}},
              {c.audioEnabled, c.audioMono});
    }});
    items.push_back({1.0f, [this, i](const SDL_FRect& row) {
      NumSpec n;
      n.label = "VOLUME";
      n.unit = "dB";
      n.min = -40;
      n.max = 6;
      n.step = 1;
      n.presets = {{"-12 DB", -12}, {"0 DB", 0}, {"+6 DB", 6}};
      n.get = [this, i] { return static_cast<double>(cues_[static_cast<std::size_t>(i)].audioGainDb); };
      n.set = [this, i](double v) { cues_[static_cast<std::size_t>(i)].audioGainDb = static_cast<float>(v); cueEdited(i, false); };
      numberRow(row, n);
    }});
    items.push_back({1.0f, [this, i](const SDL_FRect& row) {
      NumSpec n;
      n.label = "PAN";
      n.min = -100;
      n.max = 100;
      n.step = 1;
      n.presets = {{"LEFT", -100}, {"CENTRE", 0}, {"RIGHT", 100}};
      n.get = [this, i] { return cues_[static_cast<std::size_t>(i)].audioPan * 100.0; };
      n.set = [this, i](double v) { cues_[static_cast<std::size_t>(i)].audioPan = static_cast<float>(v / 100.0); cueEdited(i, false); };
      numberRow(row, n);
    }});
    if (c.audioTrackCount > 1) {
      items.push_back({1.0f, [this, &c, i](const SDL_FRect& row) {
        std::vector<std::pair<std::string, std::function<void()>>> chips;
        std::vector<bool> on;
        for (int k = 0; k < std::min(c.audioTrackCount, 6); ++k) {
          chips.push_back({"TRACK " + std::to_string(k + 1), [this, i, k] {
                             Cue& cc = cues_[static_cast<std::size_t>(i)];
                             cc.audioTrack = k;
                             if (i == active_) engine_->refreshActiveCueRuntime(&forEngine(cc));
                           }});
          on.push_back(c.audioTrack == k);
        }
        chipRow(row, chips, on);
      }});
    }
  }

  // The programme's sound, as Mini shows it: two small bars, green to amber
  // to red, a peak that hangs a moment. big = the SOUND page's own row.
  void drawMeter(const SDL_FRect& area, bool big) {
    SDL_Renderer* r = renderer_;
    const float u = unit_;
    const float gap = big ? u : 0.4f * u;
    const float bh = (area.h - gap * 3) / 2;
    for (int ch = 0; ch < 2; ++ch) {
      const SDL_FRect bar {area.x + (big ? 6 * u : 0), area.y + gap + static_cast<float>(ch) * (bh + gap), area.w - (big ? 6 * u : 0), bh};
      if (big) text_.draw(pixelSmall_, ch ? "R" : "L", kDark, {area.x, bar.y, 5 * u, bar.h});
      fillRect(r, kDeep, bar);
      const int segs = big ? 30 : 12;
      const float sw = bar.w / segs;
      const int lit = static_cast<int>(std::round(meterLevel_[ch] * segs));
      const int peak = static_cast<int>(std::round(meterPeak_[ch] * segs)) - 1;
      for (int k = 0; k < segs; ++k) {
        const float f = static_cast<float>(k) / segs;
        const Ink on = f > 0.9f ? Ink {230, 60, 50} : f > 0.7f ? Ink {230, 180, 40} : Ink {120, 210, 90};
        if (k < lit || k == peak) fillRect(r, on, {bar.x + k * sw + 0.15f * sw, bar.y + 0.15f * bar.h, sw * 0.7f, bar.h * 0.7f});
      }
    }
  }

  // Levels from the last 50 ms of programme sound, with a meter's ballistics:
  // up at once, down gently; the peak holds a second, then falls.
  void serviceMeter() {
    static std::vector<float> recent;
    recent.clear();
    const std::size_t n = engine_->copyRecentProgramAudio(recent);
    float pk[2] = {0, 0};
    const std::size_t take = std::min<std::size_t>(n, 2400 * 2);
    for (std::size_t k = n - take; k + 1 < n; k += 2) {
      pk[0] = std::max(pk[0], std::fabs(recent[k]));
      pk[1] = std::max(pk[1], std::fabs(recent[k + 1]));
    }
    const Uint64 now = SDL_GetTicks();
    for (int ch = 0; ch < 2; ++ch) {
      // a dB scale: -48 dB at the left, 0 dB full
      const float db = pk[ch] > 1e-5f ? 20.0f * std::log10(pk[ch]) : -96.0f;
      const float level = std::clamp((db + 48.0f) / 48.0f, 0.0f, 1.0f);
      meterLevel_[ch] = level > meterLevel_[ch] ? level : std::max(level, meterLevel_[ch] - 0.04f);
      if (level >= meterPeak_[ch]) { meterPeak_[ch] = level; meterPeakAt_[ch] = now; }
      else if (now - meterPeakAt_[ch] > 1000) meterPeak_[ch] = std::max(level, meterPeak_[ch] - 0.02f);
    }
  }

  // ── The calculator: typing a number ──
  //
  // The desk's own sums (core/expression_parser.hpp: + - x / and brackets,
  // "1920x2", "960px*2"), plus NOW (the value as it stands), % (a share of
  // the output for a position, else a hundredth), and the setting's presets.
  // The picture follows as you type; CANCEL puts the value back.

  // The XY pad: the programme's shape, twice its size each way (a position
  // runs from -width to +width), the programme itself outlined in the middle;
  // the dot is the picture's centre. A finger sets X and Y together.
  void drawXYPad(float lx, float lw, float top, float bottom) {
    const float u = unit_, gap = 0.8f * u;
    const float kh = std::max(6 * u, (bottom - top) / 7);
    const float padBottom = bottom - kh - gap;
    const float aspect = static_cast<float>(std::max(1, programW_)) / static_cast<float>(std::max(1, programH_));
    float pw = lw, ph = pw / aspect;
    if (ph > padBottom - top) { ph = padBottom - top; pw = ph * aspect; }
    xyPad_ = {lx + (lw - pw) / 2, top + (padBottom - top - ph) / 2, pw, ph};
    fillRect(renderer_, kDeep, xyPad_);
    const SDL_FRect frame {xyPad_.x + pw / 4, xyPad_.y + ph / 4, pw / 2, ph / 2};
    fillRect(renderer_, kDark, frame);
    fillRect(renderer_, kMid, {xyPad_.x + pw / 2 - 0.15f * u, xyPad_.y, 0.3f * u, ph});
    fillRect(renderer_, kMid, {xyPad_.x, xyPad_.y + ph / 2 - 0.15f * u, pw, 0.3f * u});
    const double x = calcSpec_.pairIsY ? calcSpec_.get() : calcSpec_.pairGet();
    const double y = calcSpec_.pairIsY ? calcSpec_.pairGet() : calcSpec_.get();
    const float dx = xyPad_.x + pw / 2 + static_cast<float>(x / (2.0 * std::max(1, programW_))) * pw;
    const float dy = xyPad_.y + ph / 2 + static_cast<float>(y / (2.0 * std::max(1, programH_))) * ph;
    fillCircle(renderer_, kLight, {dx, dy}, 1.6f * u);
    fillCircle(renderer_, kDeep, {dx, dy}, 0.7f * u);
    const float tw = (lw - 3 * gap) / 4;
    const float by = bottom - kh;
    button({lx, by, tw, kh}, "KEYS", [this] { calcXY_ = false; });
    button({lx + tw + gap, by, tw, kh}, "RESET", [this] { setXY(0, 0); });
    button({lx + 2 * (tw + gap), by, tw, kh}, "CANCEL", [this] {
      calcSpec_.set(calcBefore_);
      calcSpec_.pairSet(calcPairBefore_);
      calcOpen_ = false;
    });
    button({lx + 3 * (tw + gap), by, tw, kh}, "OK", [this] { calcOpen_ = false; buzz("tap"); }, true, true);
  }

  void setXY(double x, double y) {
    const double X = std::clamp(x, -static_cast<double>(programW_), static_cast<double>(programW_));
    const double Y = std::clamp(y, -static_cast<double>(programH_), static_cast<double>(programH_));
    calcSpec_.set(calcSpec_.pairIsY ? std::round(X) : std::round(Y));
    calcSpec_.pairSet(calcSpec_.pairIsY ? std::round(Y) : std::round(X));
  }

  // A finger on the pad: the picture's centre goes there.
  void xyPadAt(float fx, float fy) {
    if (xyPad_.w <= 0 || xyPad_.h <= 0) return;
    setXY((fx - (xyPad_.x + xyPad_.w / 2)) / xyPad_.w * 2.0 * programW_,
          (fy - (xyPad_.y + xyPad_.h / 2)) / xyPad_.h * 2.0 * programH_);
  }

  void openCalc(const NumSpec& n) {
    calcSpec_ = n;
    calcBefore_ = n.get();
    calcXY_ = false;
    xyPad_ = {};
    if (n.pairGet) calcPairBefore_ = n.pairGet();
    calcExpr_.clear();
    calcOpen_ = true;
  }

  std::optional<double> calcValue() const {
    std::string e;
    for (std::size_t k = 0; k < calcExpr_.size(); ++k) {
      if (calcExpr_.compare(k, 3, "NOW") == 0) {
        e += "(" + std::to_string(calcBefore_) + ")";
        k += 2;
      } else if (calcExpr_[k] == '%') {
        e += calcSpec_.percentOf > 0 ? "*" + std::to_string(calcSpec_.percentOf / 100.0) : std::string("/100");
      } else {
        e += calcExpr_[k];
      }
    }
    if (e.empty()) return std::nullopt;
    return parseNumericExpression(e);
  }

  void calcKey(const std::string& key) {
    if (key == "DEL") {
      if (calcExpr_.size() >= 3 && calcExpr_.compare(calcExpr_.size() - 3, 3, "NOW") == 0) calcExpr_.resize(calcExpr_.size() - 3);
      else if (!calcExpr_.empty()) calcExpr_.pop_back();
    } else if (key == "-X") {
      calcExpr_ = calcExpr_.empty() ? std::string("-NOW") : "-(" + calcExpr_ + ")";
    } else if (calcExpr_.size() < 40) {
      calcExpr_ += key == "x" ? std::string("*") : key;
    }
    if (!calcSpec_.live) return;
    if (const auto v = calcValue()) setNum(calcSpec_, *v);   // the picture follows
  }

  void drawCalc(const SDL_FRect& lcd) {
    const float u = unit_;
    const float lx = lcd.x + u, lw = lcd.w - 2 * u;
    float y = lcd.y + u;
    // the sum and its answer
    const SDL_FRect shown {lx, y, lw, 11 * u};
    fillRect(renderer_, kDeep, shown);
    if (calcXY_ && calcSpec_.pairGet) {   // the XY pad: both numbers, live
      const double px = calcSpec_.pairIsY ? calcSpec_.get() : calcSpec_.pairGet();
      const double py = calcSpec_.pairIsY ? calcSpec_.pairGet() : calcSpec_.get();
      text_.draw(pixelSmall_, "XY", kMid, {shown.x + u, shown.y + 0.5f * u, lw - 2 * u, 3 * u});
      char both[96];
      std::snprintf(both, sizeof both, "X %+.0f   Y %+.0f px", px, py);
      text_.draw(mono_, both, kLight, {shown.x + u, shown.y + 3.5f * u, lw - 2 * u, 4 * u});
      drawXYPad(lx, lw, y + 12 * u, lcd.y + lcd.h - u);
      return;
    }
    text_.draw(pixelSmall_, calcSpec_.label, kMid, {shown.x + u, shown.y + 0.5f * u, lw - 2 * u, 3 * u});
    text_.draw(mono_, calcExpr_.empty() ? std::string("type a value or a sum") : calcExpr_, kLight,
               {shown.x + u, shown.y + 3.5f * u, lw - 2 * u, 4 * u});
    const auto v = calcValue();
    // whole sentences, so they translate (a German panel read "now +0 px")
    namespace i18n = deckboy::core::i18n;
    const std::string answer = calcExpr_.empty() ? i18n::format("now {1}", {numText(calcSpec_, calcBefore_)})
                               : v ? i18n::format("= {1}   (was {2})", {numText(calcSpec_, std::clamp(*v, calcSpec_.min, calcSpec_.max)),
                                                                        numText(calcSpec_, calcBefore_)})
                                   : i18n::translate("not a sum yet");
    text_.draw(mono_, answer, kMid, {shown.x + u, shown.y + 7 * u, lw - 2 * u, 3.6f * u});
    y += 12 * u;
    // the keys: 5 across, rows sharing the height; presets and the answer keys last
    std::vector<std::vector<std::string>> rows = {
        {"7", "8", "9", "/", "("}, {"4", "5", "6", "x", ")"}, {"1", "2", "3", "-", "%"}, {"0", ".", "DEL", "+", "NOW"}};
    const float gap = 0.8f * u;
    const float bottom = lcd.y + lcd.h - u;
    const int keyRows = 6;
    const float kh = (bottom - y - gap * (keyRows - 1)) / keyRows;
    const float kw = (lw - gap * 4) / 5;
    for (const auto& row : rows) {
      for (int k = 0; k < 5; ++k) {
        const std::string key = row[static_cast<std::size_t>(k)];
        button({lx + static_cast<float>(k) * (kw + gap), y, kw, kh}, key, [this, key] { calcKey(key); });
      }
      y += kh + gap;
    }
    // presets and -X
    {
      const auto& ps = calcSpec_.presets;
      const int count = static_cast<int>(std::min<std::size_t>(ps.size(), 3));
      const float pw = (lw - kw - gap * static_cast<float>(count)) / std::max(1, count);
      for (int k = 0; k < count; ++k) {
        const double pv = ps[static_cast<std::size_t>(k)].second;
        button({lx + static_cast<float>(k) * (pw + gap), y, pw, kh}, ps[static_cast<std::size_t>(k)].first,
               [this, pv] { calcExpr_ = numText({calcSpec_.label, "", 0, 0, 0, 0, 0, calcSpec_.decimals}, pv); setNum(calcSpec_, pv); });
      }
      button({lx + lw - kw, y, kw, kh}, "-X", [this] { calcKey("-X"); });
      y += kh + gap;
    }
    // a position has a fourth key here, XY (the pad), where the pad has KEYS
    const bool xy = static_cast<bool>(calcSpec_.pairGet);
    const int answerKeys = xy ? 4 : 3;
    const float tw = (lw - static_cast<float>(answerKeys - 1) * gap) / static_cast<float>(answerKeys);
    button({lx, y, tw, kh}, "RESET", [this] { setNum(calcSpec_, calcSpec_.reset); calcOpen_ = false; });
    button({lx + tw + gap, y, tw, kh}, "CANCEL", [this] { if (calcSpec_.live) calcSpec_.set(calcBefore_); calcOpen_ = false; });
    if (xy) button({lx + 2 * (tw + gap), y, tw, kh}, "XY", [this] { calcXY_ = true; });
    button({lx + static_cast<float>(answerKeys - 1) * (tw + gap), y, tw, kh}, "OK", [this] {
      if (const auto val = calcValue()) setNum(calcSpec_, *val);
      calcOpen_ = false;
      buzz("tap");
    }, true, true);
  }

  // ── An LFO: a number that moves by itself ──
  //
  // The cue's own oscillators (Cue::geometryLfo), as the desk keeps them:
  // the same show file, the same arithmetic in the engine's drawing. ON, the
  // shape, how fast (free in seconds, or on the beat), how far. The centre is
  // the value you set, so turning one on never jumps the picture.

  void openLfo(int slot) {
    const int i = sheet_;
    lfoSlot_ = slot;
    lfoRef_ = [this, i, slot]() -> deckboy::effects::ParamLfo* {
      if (i < 0 || i >= static_cast<int>(cues_.size())) return nullptr;
      return &cues_[static_cast<std::size_t>(i)].geometryLfo[static_cast<std::size_t>(slot)];
    };
    lfoName_ = lfoSlotName(slot);
    buzz("tap");
  }

  // Any other oscillator (a source's number, an effect's dial or amount):
  // the same page, the same controls (James 11-23: "most of pocket's
  // parameters that could have lfo/mod control don't").
  void openParamLfo(std::function<deckboy::effects::ParamLfo*()> get, const std::string& name) {
    lfoSlot_ = kOtherLfo;
    lfoRef_ = std::move(get);
    lfoName_ = name;
    buzz("tap");
  }

  static const char* lfoSlotName(int slot) {
    switch (slot) {
      case kGeoLfoOffsetX: return "X";
      case kGeoLfoOffsetY: return "Y";
      case kGeoLfoScaleX: return "SCALE";
      case kGeoLfoScaleY: return "HEIGHT";
      case kGeoLfoRotation: return "ROTATION";
      default: return "LFO";
    }
  }

  void drawLfo(const SDL_FRect& lcd, Cue& c) {
    using deckboy::effects::LfoShape;
    const float u = unit_;
    const int i = sheet_;
    const int slot = lfoSlot_;
    deckboy::effects::ParamLfo* lfoNow = lfoRef_ ? lfoRef_() : nullptr;
    if (!lfoNow) {   // its row went away (the cue's type changed, the effect was removed)
      lfoSlot_ = -1;
      return;
    }
    auto& L = *lfoNow;
    // the engine plays its own copy of the live cue: hand it this one's LFOs
    if (i == active_) engine_->syncActiveCueSnapshot(forEngine(c));
    const float lx = lcd.x + u, lw = lcd.w - 2 * u;
    float y = lcd.y + u;
    text_.draw(pixelSmall_, "~ " + lfoName_ + " MOVES BY ITSELF", kDark, {lx, y, lw, 4 * u});
    y += 5 * u;
    // a small picture of it moving: the wave, and where it is now
    {
      const SDL_FRect wave {lx, y, lw, 8 * u};
      fillRect(renderer_, kDeep, wave);
      const double now = static_cast<double>(SDL_GetTicksNS()) / 1e9;
      const double rate = L.beatSync ? 2.0 / std::max(0.25f, L.beats) : std::max(0.01f, L.rateHz);
      SDL_SetRenderDrawColor(renderer_, L.on ? 120 : 110, L.on ? 210 : 110, L.on ? 90 : 110, 255);
      SDL_FPoint prev {};
      for (int k = 0; k <= 60; ++k) {
        const double t = now - 2.0 + 2.0 * k / 60.0;   // the last two seconds
        deckboy::effects::ParamLfo probe = L;
        probe.on = true;
        const double v = L.shape == LfoShape::Audio ? engine_->programAudioLevel01()
                                                    : deckboy::effects::lfoUnitValue(probe, t, t * 2.0, 0.0);
        const SDL_FPoint pt {wave.x + wave.w * k / 60.0f, wave.y + wave.h * (1.0f - static_cast<float>(v)) * 0.85f + wave.h * 0.075f};
        if (k) SDL_RenderLine(renderer_, prev.x, prev.y, pt.x, pt.y);
        prev = pt;
      }
      (void)rate;
      y += 9 * u;
    }
    const float bottom = lcd.y + lcd.h - u;
    // The rows share the room above STOP IT / DONE. Their weights are summed
    // from what is drawn below: a fixed divisor written for three lines of
    // shapes pushed HOW FAR and the limits under the buttons and off the
    // panel once the shapes became six lines (James 12-09, screenshot).
    const std::vector<std::pair<const char*, LfoShape>> shapes = {
        {"SINE", LfoShape::Sine}, {"TRI", LfoShape::Triangle}, {"SAW", LfoShape::Saw}, {"RAMP", LfoShape::Ramp},
        {"SQUARE", LfoShape::Square}, {"STEPS", LfoShape::Sample}, {"SOUND", LfoShape::Audio}, {"TILT", LfoShape::Tilt},
        {"TURN", LfoShape::Turn}, {"SHAKE", LfoShape::Shake}, {"MIC", LfoShape::Mic},
        // The twelve added 2026-12-04 (Rise and Fall are two).
        {"WANDER", LfoShape::Wander}, {"PULSE", LfoShape::Pulse}, {"BOUNCE", LfoShape::Bounce},
        {"SPRING", LfoShape::Spring}, {"HEART", LfoShape::Heartbeat}, {"BREATHE", LfoShape::Breathe},
        {"STAIRS", LfoShape::Stairs}, {"RISE", LfoShape::Rise}, {"FALL", LfoShape::Fall},
        {"STUTTER", LfoShape::Stutter}, {"CHAOS", LfoShape::Chaos}, {"ONCE", LfoShape::Once},
        {"CLOCK", LfoShape::Clock}};
    const int shapeCount = static_cast<int>(shapes.size());
    float weights = 1.0f + static_cast<float>((shapeCount + 3) / 4);   // MOVING/STILL + the shapes
    if (L.shape == LfoShape::Clock) weights += 1.0f;
    else if (deckboy::effects::lfoShapeUsesAmount(L.shape)) weights += 1.3f;
    if (slot == kGeoLfoRotation) weights += 1.0f;
    if (!deckboy::effects::lfoShapeIsPhone(L.shape)) weights += 1.0f + 1.3f;   // FREE / ON THE BEAT + its number
    weights += 1.3f + 1.3f;   // HOW FAR, LOWEST / HIGHEST
    const float buttonsTop = bottom - 7 * u;
    const float rowH = std::min(9.0f * u, std::max(0.0f, buttonsTop - y) / weights);
    auto row = [&](float weight) { const SDL_FRect rr {lx, y, lw, rowH * weight}; y += rowH * weight; return rr; };
    chipRow(row(1), {{L.on ? "MOVING" : "STILL", [this, i, slot] {
                        auto& l = *lfoRef_();
                        l.on = !l.on;
                        if (l.on) buzz("spin");
                      }}}, {L.on});
    const int shapeLines = static_cast<int>((shapes.size() + 3) / 4);
    for (int line = 0; line < shapeLines; ++line) {
      std::vector<std::pair<std::string, std::function<void()>>> chips;
      std::vector<bool> on;
      for (std::size_t k = static_cast<std::size_t>(line * 4); k < std::min(shapes.size(), static_cast<std::size_t>((line + 1) * 4)); ++k) {
        const LfoShape sh = shapes[k].second;
        chips.push_back({shapes[k].first, [this, i, slot, sh] {
                           auto& l = *lfoRef_();
                           l.shape = sh;
                           l.on = true;
                         }});
        on.push_back(L.shape == sh);
      }
      chipRow(row(1), chips, on);
    }
    // The setting five shapes have (ParamLfo::amount).
    if (L.shape == LfoShape::Clock) {
      auto hand = [this, i, slot](float a) { return [this, i, slot, a] { (*lfoRef_()).amount = a; }; };
      const int h = deckboy::effects::lfoClockHand(L.amount);
      chipRow(row(1), {{"SECONDS", hand(0.0f)}, {"MINUTES", hand(0.5f)}, {"HOURS", hand(1.0f)}},
              {h == 0, h == 1, h == 2});
    } else if (deckboy::effects::lfoShapeUsesAmount(L.shape)) {
      NumSpec n;
      if (L.shape == LfoShape::Stairs) {
        n.label = "STEPS";
        n.unit = "";
        n.decimals = 0;
        n.min = 2;
        n.max = 16;
        n.step = 1;
        n.reset = 9;
        n.presets = {{"3", 3}, {"5", 5}, {"8", 8}};
        n.get = [this, i, slot] { return static_cast<double>(deckboy::effects::lfoStairSteps((*lfoRef_()).amount)); };
        n.set = [this, i, slot](double v) { (*lfoRef_()).amount = static_cast<float>(std::clamp((v - 2.0) / 14.0, 0.0, 1.0)); };
      } else {
        n.label = L.shape == LfoShape::Pulse ? "WIDTH" : L.shape == LfoShape::Spring ? "SPRINGY" : "HOW OFTEN";
        n.unit = "%";
        n.min = 0;
        n.max = 100;
        n.step = 1;
        n.reset = 50;
        n.presets = {{"LOW", 15}, {"HALF", 50}, {"HIGH", 85}};
        n.get = [this, i, slot] { return static_cast<double>((*lfoRef_()).amount) * 100.0; };
        n.set = [this, i, slot](double v) { (*lfoRef_()).amount = static_cast<float>(std::clamp(v / 100.0, 0.0, 1.0)); };
      }
      numberRow(row(1.3f), n);
    }
    if (slot == kGeoLfoRotation) {
      // A whole turn every cycle, round and round: a ramp across the full
      // range, whose two ends are the same angle, so it never jumps.
      auto spin = [this, i, slot](bool right) {
        return [this, i, slot, right] {
          auto& l = *lfoRef_();
          l.on = true;
          l.shape = right ? deckboy::effects::LfoShape::Saw : deckboy::effects::LfoShape::Ramp;
          l.depth = 1.0f;
          buzz("spin");
        };
      };
      const bool spinning = L.on && L.depth >= 0.999f;
      chipRow(row(1), {{"SPIN RIGHT", spin(true)}, {"SPIN LEFT", spin(false)}},
              {spinning && L.shape == deckboy::effects::LfoShape::Saw, spinning && L.shape == deckboy::effects::LfoShape::Ramp});
    }
    if (!deckboy::effects::lfoShapeIsPhone(L.shape)) {
      chipRow(row(1), {{"FREE", [this, i, slot] { (*lfoRef_()).beatSync = false; }},
                       {"ON THE BEAT", [this, i, slot] { (*lfoRef_()).beatSync = true; }}},
              {!L.beatSync, L.beatSync});
      {
        NumSpec n;
        if (L.beatSync) {
          n.label = "EVERY";
          n.unit = "beats";
          n.decimals = 2;
          n.min = 0.25;
          n.max = 32;
          n.step = 0.25;
          n.reset = 4;
          n.presets = {{"1 BEAT", 1}, {"1 BAR", 4}, {"4 BARS", 16}};
          n.get = [this, i, slot] { return static_cast<double>((*lfoRef_()).beats); };
          n.set = [this, i, slot](double v) { (*lfoRef_()).beats = static_cast<float>(v); };
        } else {
          const bool spinning = slot == kGeoLfoRotation && L.depth >= 0.999f &&
                                (L.shape == deckboy::effects::LfoShape::Saw || L.shape == deckboy::effects::LfoShape::Ramp);
          n.label = spinning ? "TURNS" : "RATE";
          n.unit = spinning ? "/ s" : "Hz";
          n.decimals = 2;
          n.min = 0.01;
          n.max = 8;
          n.step = 0.01;
          n.reset = 0.25;
          n.presets = {{"SLOW", 0.1}, {"BREATH", 0.25}, {"FAST", 2}};
          n.get = [this, i, slot] { return static_cast<double>((*lfoRef_()).rateHz); };
          n.set = [this, i, slot](double v) { (*lfoRef_()).rateHz = static_cast<float>(v); };
        }
        numberRow(row(1.3f), n);
      }
    }
    {
      NumSpec n;
      n.label = "HOW FAR";
      n.unit = "%";
      n.min = 0;
      n.max = 100;
      n.step = 1;
      n.reset = 50;
      n.presets = {{"A LITTLE", 10}, {"HALF", 50}, {"ALL", 100}};
      n.get = [this, i, slot] { return (*lfoRef_()).depth * 100.0; };
      n.set = [this, i, slot](double v) { (*lfoRef_()).depth = static_cast<float>(v / 100.0); };
      numberRow(row(1.3f), n);
    }
    {
      // The limits (James, 11-20): the wave travels only between LOWEST and
      // HIGHEST, as a share of its swing; squeezed, so it stays smooth.
      const SDL_FRect both = row(1.3f);
      auto limit = [this, i, slot](bool high) {
        NumSpec n;
        n.label = high ? "HIGHEST" : "LOWEST";
        n.unit = "%";
        n.min = 0;
        n.max = 100;
        n.step = 1;
        n.reset = high ? 100 : 0;
        n.presets = high ? std::vector<std::pair<std::string, double>> {{"HALF", 50}, {"3/4", 75}, {"TOP", 100}}
                         : std::vector<std::pair<std::string, double>> {{"BOTTOM", 0}, {"1/4", 25}, {"HALF", 50}};
        n.get = [this, i, slot, high] {
          const auto& l = (*lfoRef_());
          return (high ? l.hi : l.lo) * 100.0;
        };
        n.set = [this, i, slot, high](double v) {
          auto& l = *lfoRef_();
          const float f = static_cast<float>(v / 100.0);
          if (high) { l.hi = f; if (l.lo > f) l.lo = f; }
          else { l.lo = f; if (l.hi < f) l.hi = f; }
        };
        return n;
      };
      numberRow({both.x, both.y, both.w / 2 - unit_ / 2, both.h}, limit(false));
      numberRow({both.x + both.w / 2 + unit_ / 2, both.y, both.w / 2 - unit_ / 2, both.h}, limit(true));
    }
    // back to the page
    const float bw = lw / 2 - u / 2;
    button({lx, bottom - 6 * u, bw, 6 * u}, "STOP IT", [this, i, slot] {
      (*lfoRef_()).on = false;
      lfoSlot_ = -1;
    }, true, false, true);
    button({lx + bw + u, bottom - 6 * u, bw, 6 * u}, "DONE", [this] { lfoSlot_ = -1; }, true, true);
    (void)c;
  }

  // ── The filmstrip: the clip's own frames along the trim (Final Cut style) ──
  //
  // Ten stills across the media, decoded once in the background with libav
  // (engine/direction_inproc's decodeStills) and kept per cue and trim-free
  // (the strip is the whole file; IN and OUT are drawn over it).

  void drawFilmstrip(const Cue& c, const SDL_FRect& row) {
    SDL_Renderer* r = renderer_;
    const float u = unit_;
    trimBar_ = {row.x, row.y + 0.6f * u, row.w, row.h - 1.2f * u};
    fillRect(r, kDeep, trimBar_);
    requestStills(c);
    const auto it = stillsTex_.find(c.id);
    if (it != stillsTex_.end() && !it->second.empty()) {
      const float fw = trimBar_.w / static_cast<float>(it->second.size());
      for (std::size_t k = 0; k < it->second.size(); ++k) {
        SDL_Texture* t = it->second[k];
        if (!t) continue;
        float tw = 0, th = 0;
        SDL_GetTextureSize(t, &tw, &th);
        // each still fills its slot, centred, cropped to the slot's shape
        const float slotAspect = fw / trimBar_.h, aspect = tw / std::max(1.0f, th);
        SDL_FRect src {0, 0, tw, th};
        if (aspect > slotAspect) { src.w = th * slotAspect; src.x = (tw - src.w) / 2; }
        else { src.h = tw / slotAspect; src.y = (th - src.h) / 2; }
        const SDL_FRect dst {trimBar_.x + static_cast<float>(k) * fw + 0.15f * u, trimBar_.y, fw - 0.3f * u, trimBar_.h};
        SDL_RenderTexture(r, t, &src, &dst);
      }
    }
    // outside IN..OUT dimmed, the handles, the playhead
    const float xi = trimBar_.x + trimBar_.w * static_cast<float>(cueIn(c) / c.duration);
    const float xo = trimBar_.x + trimBar_.w * static_cast<float>(cueOut(c) / c.duration);
    fillRoundAlpha(r, kBlack, 0.6f, {trimBar_.x, trimBar_.y, xi - trimBar_.x, trimBar_.h}, 0);
    fillRoundAlpha(r, kBlack, 0.6f, {xo, trimBar_.y, trimBar_.x + trimBar_.w - xo, trimBar_.h}, 0);
    for (float hx : {xi, xo}) fillRect(r, kInOut, {hx - 0.8f * u, trimBar_.y - 0.6f * u, 1.6f * u, trimBar_.h + 1.2f * u});
    if (sheet_ == active_) {
      const float xp = trimBar_.x + trimBar_.w * static_cast<float>(std::clamp(engine_->position() / c.duration, 0.0, 1.0));
      fillRect(r, kLight, {xp - 0.25f * u, trimBar_.y, 0.5f * u, trimBar_.h});
    }
  }

  void requestStills(const Cue& c) {
    if (stillsTex_.count(c.id) || stillsBusy_.load()) return;
    if (stillsFor_ == c.id && stillsFailed_) return;
    if (stillsThread_.joinable()) stillsThread_.join();
    stillsFor_ = c.id;
    stillsFailed_ = false;
    stillsBusy_ = true;
    const std::string path = c.path;
    const double dur = c.duration;
    stillsThread_ = std::thread([this, path, dur] {
      std::vector<deckboy::engine::Still> got;
      std::vector<double> at;
      for (int k = 0; k < 10; ++k) at.push_back(dur * (k + 0.5) / 10.0);
      const bool ok = deckboy::engine::decodeStills(path, at, 192, got);
      std::lock_guard<std::mutex> hold(stillsLock_);
      stillsReady_ = std::move(got);
      stillsFailed_ = !ok;
      stillsBusy_ = false;
    });
  }

  // On the main thread: the decoded stills become textures.
  void serviceStills() {
    if (stillsBusy_.load() || stillsFor_.empty() || stillsTex_.count(stillsFor_)) return;
    std::vector<deckboy::engine::Still> got;
    {
      std::lock_guard<std::mutex> hold(stillsLock_);
      got.swap(stillsReady_);
    }
    if (got.empty()) return;
    std::vector<SDL_Texture*> texes;
    for (const auto& st : got) {
      SDL_Texture* t = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, st.width, st.height);
      if (t) {
        SDL_UpdateTexture(t, nullptr, st.rgba.data(), st.width * 4);
        SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
      }
      texes.push_back(t);
    }
    stillsTex_[stillsFor_] = std::move(texes);
  }

  void nudgeTrim(bool in, double by) {
    if (sheet_ < 0) return;
    Cue& c = cues_[static_cast<std::size_t>(sheet_)];
    const double f = cueFrame(c);
    if (in) c.inPointSeconds = std::clamp(cueIn(c) + by, 0.0, cueOut(c) - f);
    else c.outPointSeconds = std::clamp(cueOut(c) + by, cueIn(c) + f, c.duration);
    cueEdited(sheet_, true);
  }

  void bump(double Cue::*field, double by) {
    if (sheet_ < 0) return;
    Cue& c = cues_[static_cast<std::size_t>(sheet_)];
    c.*field = std::clamp(c.*field + by, 0.0, 30.0);
    cueEdited(sheet_, false);
  }

  void stepCueStyle(int by) {
    if (sheet_ < 0) return;
    Cue& c = cues_[static_cast<std::size_t>(sheet_)];
    c.cueTransitionStyle = deckboy::core::utils::transitionStyleToken(stepStyle(cueStyle(c), by));
  }

  void duplicateSheetCue() {
    if (sheet_ < 0) return;
    Cue copy = cues_[static_cast<std::size_t>(sheet_)];
    copy.id = "pocket-" + std::to_string(++nextId_);
    copy.name += " copy";
    cues_.insert(cues_.begin() + sheet_ + 1, copy);
    if (active_ > sheet_) ++active_;
    openSheet(sheet_ + 1);
  }

  void moveSheetCue(int by) {
    const int to = sheet_ + by;
    if (sheet_ < 0 || to < 0 || to >= static_cast<int>(cues_.size())) return;
    std::swap(cues_[static_cast<std::size_t>(sheet_)], cues_[static_cast<std::size_t>(to)]);
    if (active_ == sheet_) active_ = to;
    else if (active_ == to) active_ = sheet_;
    sheet_ = to;
    select(to);
  }

  // The sheet's DELETE: one tap, with UNDO after. Only the cue on air asks
  // first, because deleting it clears the picture.
  void deleteSheetCue() {
    if (sheet_ < 0) return;
    if (sheet_ == active_ && !confirmDelete_) {
      confirmDelete_ = true;
      return;
    }
    const int i = sheet_;
    sheet_ = -1;
    confirmDelete_ = false;
    deleteCueAt(i);
  }

  // Removes a cue, keeping it for UNDO for six seconds.
  void deleteCueAt(int i) {
    if (i < 0 || i >= static_cast<int>(cues_.size())) return;
    if (i == active_) {
      engine_->clear();
      active_ = -1; cancelWaiting();
    } else if (active_ > i) {
      --active_;
    }
    undoCue_ = cues_[static_cast<std::size_t>(i)];
    undoAt_ = i;
    undoUntil_ = SDL_GetTicks() + 6000;
    queueIds_.erase(std::remove(queueIds_.begin(), queueIds_.end(), undoCue_->id), queueIds_.end());
    cues_.erase(cues_.begin() + i);
    if (selected_ > i) --selected_;
    selected_ = std::clamp(selected_, 0, std::max(0, static_cast<int>(cues_.size()) - 1));
    buzz("back");
  }

  void undoDelete() {
    if (!undoCue_) return;
    const int at = std::clamp(undoAt_, 0, static_cast<int>(cues_.size()));
    cues_.insert(cues_.begin() + at, *undoCue_);
    if (active_ >= at) ++active_;
    undoCue_.reset();
    undoUntil_ = 0;
    select(at);
    buzz("go");
  }

  void tap(float x, float y) {
    const float u = unit_;
    auto within = [&](SDL_FPoint c, float rad) { return (x - c.x) * (x - c.x) + (y - c.y) * (y - c.y) <= rad * rad; };
    if (menuOpen_ || sheet_ >= 0) {
      if (!aboutPage()) return;   // under a page the buttons are covered: a tap there is not a press
      Pressed p = Pressed::None;
      const float dx = x - padCentre_.x, dy = y - padCentre_.y;
      if (within(goCentre_, 10 * u)) p = Pressed::Go;
      else if (within(backCentre_, 8.5f * u)) p = Pressed::Back;
      else if (std::fabs(dx) < 15 * u && std::fabs(dy) < 15 * u)
        p = std::fabs(dx) > std::fabs(dy) ? (dx > 0 ? Pressed::Right : Pressed::Left) : (dy > 0 ? Pressed::Down : Pressed::Up);
      else if (inside(grow(menuPill_, 2 * u), x, y)) p = Pressed::Menu;
      else if (inside(grow(blackPill_, 2 * u), x, y)) p = Pressed::Black;
      if (p != Pressed::None) { press(p); codeKey(p); }
      return;
    }
    if (within(goCentre_, 10 * u)) { press(Pressed::Go); if (!codeKey(Pressed::Go)) go(); return; }
    if (within(backCentre_, 8.5f * u)) { press(Pressed::Back); if (!codeKey(Pressed::Back)) back(); return; }
    const float dx = x - padCentre_.x, dy = y - padCentre_.y;
    if (std::fabs(dx) < 15 * u && std::fabs(dy) < 15 * u) {
      const Pressed pad = std::fabs(dx) > std::fabs(dy) ? (dx > 0 ? Pressed::Right : Pressed::Left) : (dy > 0 ? Pressed::Down : Pressed::Up);
      if (codeKey(pad)) { press(pad); return; }
      if (std::fabs(dx) > std::fabs(dy)) {
        const int dir = dx > 0 ? 1 : -1;
        if (engine_->transitionInProgress() && !followLocked()) {
          // THE T-BAR: a transition on its way is grabbed where it is, and
          // moves while the arrow is held (RIGHT on, LEFT back).
          press(dir > 0 ? Pressed::Right : Pressed::Left);
          engine_->holdTransition();
          tbarDir_ = dir;
          tbarFromGo_ = false;
          tbarLastNs_ = SDL_GetTicksNS();
          return;
        }
        const bool paused = active_ >= 0 && engine_->state() == TransportState::Paused &&
                            cueHasTimeline(cues_[static_cast<std::size_t>(active_)]);
        if (paused) {
          // Paused: the pad's left/right step one frame (a clicker stays GO/BACK).
          const Cue& c = cues_[static_cast<std::size_t>(active_)];
          const double f = cueFrame(c);
          press(dx > 0 ? Pressed::Right : Pressed::Left);
          engine_->seek(std::clamp(engine_->position() + (dx > 0 ? f : -f), cueIn(c), cueOut(c)));
        } else if (dx > 0) {
          press(Pressed::Right);
          go();
          // still held after kTbarHoldMs, this GO becomes the T-bar (tbarService);
          // not while following, where the transition is the desk's
          if (!followLocked() && engine_->transitionInProgress()) {
            tbarDir_ = 1;
            tbarFromGo_ = true;
            tbarDownMs_ = SDL_GetTicks();
            tbarLastNs_ = SDL_GetTicksNS();
          }
        } else { press(Pressed::Left); back(); }
      } else {
        if (dy > 0) { press(Pressed::Down); select(selected_ + 1); } else { press(Pressed::Up); select(selected_ - 1); }
      }
      return;
    }
    const SDL_FRect blackHit {blackPill_.x - 2 * u, blackPill_.y - 3 * u, blackPill_.w + 4 * u, blackPill_.h + 9 * u};
    const SDL_FRect menuHit {menuPill_.x - 2 * u, menuPill_.y - 3 * u, menuPill_.w + 4 * u, menuPill_.h + 9 * u};
    if (inside(blackHit, x, y)) {   // acts on release (a hold chooses what it does)
      pillDownAt_ = SDL_GetTicks();
      press(Pressed::Black);
      return;
    }
    if (inside(menuHit, x, y)) {
      press(Pressed::Menu);
      if (codeKey(Pressed::Menu)) return;
      menuOpen_ = true; menuTab_ = -1; sheet_ = -1;
      return;
    }
    if (inside(listLcd_, x, y) && rowH_ > 0) {
      select(scroll_ + static_cast<int>((y - listLcd_.y) / rowH_));
    }
  }

  void select(int i) {
    if (cues_.empty()) return;
    selected_ = std::clamp(i, 0, static_cast<int>(cues_.size()) - 1);
    listEnded_ = false;
  }

  // GO takes the selected cue and moves the selection on (advanceFrom: the
  // queue, the shuffle, the next cue, the loop), as the desk does.
  // -- THE T-BAR (James 11-26: "pocket has not way to stop in the middle of a
  // transition. it needs something like a tbar") --
  //
  // HOLD TO MOVE on the pad: a tap of RIGHT is GO as always, but held past
  // kTbarHoldMs the transition it started moves only while it is held, and
  // stops where it is let go. Either arrow grabs a transition on its way;
  // RIGHT moves it on, LEFT back, at the transition's own speed. Back at the
  // start, the take is cancelled: the cue that was on air comes back where it
  // was (playing or paused), with the list's selection, shuffle and queue as
  // they were. GO finishes a held transition at its own speed.
  static constexpr Uint64 kTbarHoldMs = 350;

  void tbarService() {
    if (!engine_) return;
    const Uint64 nowNs = SDL_GetTicksNS();
    const double dt = std::min(0.1, static_cast<double>(nowNs - tbarLastNs_) / 1e9);
    tbarLastNs_ = nowNs;
    if (tbarDir_ == 0) return;
    if (!engine_->transitionInProgress() && !engine_->transitionHeld()) {   // it reached its end
      tbarDir_ = 0;
      tbarFromGo_ = false;
      return;
    }
    if (tbarFromGo_ && !engine_->transitionHeld()) {
      if (SDL_GetTicks() - tbarDownMs_ < kTbarHoldMs) return;   // a tap so far: GO as always
      engine_->holdTransition();
      tbarFromGo_ = false;
    }
    if (!engine_->transitionHeld()) return;
    const double at = engine_->moveTransition(tbarDir_ * dt);
    if (tbarDir_ < 0 && at <= 0.0) cancelTake();
  }

  // The bar pulled back to its start: the take did not happen.
  void cancelTake() {
    tbarDir_ = 0;
    const TakeUndo u = takeUndo_;
    takeUndo_.valid = false;
    if (!u.valid || u.deck != showDeck_) return;   // another playlist's take (a song step): it stays held at the start
    const int was = u.activeId.empty() ? -1 : indexOfCue(u.activeId);
    if (was < 0) {
      engine_->clear();
      active_ = -1; cancelWaiting();
      updatePixelHook();
    } else {
      tbarRestoring_ = true;
      dropGeneratorWork();   // the cancelled cue's frame must not show as the old one's
      const Cue& c = cues_[static_cast<std::size_t>(was)];
      active_ = was;
      updatePixelHook();
      fxState_.clear();
      endHandled_ = false;
      engine_->loadCue(&forEngine(c), !u.paused, 0.0, TransitionStyle::Cut);
      showTextCue(c);
      if (cueHasTimeline(c)) engine_->seek(std::clamp(u.position, cueIn(c), cueOut(c)));
      if (u.paused) engine_->pause();
      tbarRestoring_ = false;
    }
    black_ = u.black;
    selected_ = u.selected;
    listEnded_ = u.listEnded;
    shuffleBag_ = u.bag;
    queueIds_ = u.queue;
    notice_ = "Take cancelled";
    noticeUntil_ = SDL_GetTicks() + 1500;
    buzz("back");
  }

  // The bar along the bottom of the picture while it is held or moving.
  void drawTbar() {
    if (!engine_ || !(engine_->transitionHeld() || (tbarDir_ != 0 && !tbarFromGo_))) return;
    if (picRect_.w <= 0) return;
    SDL_Renderer* r = renderer_;
    const float u = unit_;
    const float p = static_cast<float>(engine_->transitionProgress01());
    const SDL_FRect track {picRect_.x + 2 * u, picRect_.y + picRect_.h - 3.2f * u, picRect_.w - 4 * u, 1.6f * u};
    fillRoundAlpha(r, Ink {0, 0, 0}, 0.55f, {track.x - 0.6f * u, track.y - 0.6f * u, track.w + 1.2f * u, track.h + 1.2f * u}, 1.1f * u);
    fillRoundAlpha(r, Ink {235, 225, 160}, 0.9f, {track.x, track.y, track.w * p, track.h}, 0.8f * u);
    const float kx = track.x + track.w * p;
    fillRound(r, Ink {245, 240, 225}, {kx - 0.8f * u, track.y - 1.2f * u, 1.6f * u, track.h + 2.4f * u}, 0.5f * u);
  }

  // ── Game controllers ──
  //
  // A gamepad or a flight stick runs Pocket by one fixed map, through the same
  // commands as the remote (so following a desk still locks GO, BACK, TAKE):
  //   confirm (A, where the pad puts it) GO  |  the other face button STOP
  //   West  play/pause  |  North  TAKE the picked cue
  //   D-pad up/down  pick (held, it repeats)  |  left BACK, right GO
  //   LB / RB  10 s back / on  |  Start  MENU  |  Back held 1 s  BLACK
  // A stick that is not a gamepad: button 1 GO, button 2 STOP, the hat as the
  // D-pad. GO buzzes the pad that pressed it while HAPTICS is on.
  struct Pad {
    SDL_Gamepad* pad = nullptr;
    SDL_Joystick* joy = nullptr;
    std::string name;
    bool confirmIsEast = false;
  };
  std::map<SDL_JoystickID, Pad> pads_;
  SDL_JoystickID virtualPad_ = 0;
  int padHeld_ = 0;             // -1 up, +1 down while held; 0 none
  Uint64 padHeldNext_ = 0;
  Uint64 padBackDown_ = 0;      // when Back went down; 0 when up
  Uint8 padHat_ = SDL_HAT_CENTERED;

  void padNotice(const std::string& text) {
    notice_ = text;
    noticeUntil_ = SDL_GetTicks() + 2500;
  }

  void padAdded(SDL_JoystickID id) {
    if (pads_.count(id)) return;
    Pad pad;
    if (SDL_IsGamepad(id)) {
      pad.pad = SDL_OpenGamepad(id);
      if (!pad.pad) return;
      const char* n = SDL_GetGamepadName(pad.pad);
      pad.name = n ? n : "gamepad";
      pad.confirmIsEast = SDL_GetGamepadButtonLabel(pad.pad, SDL_GAMEPAD_BUTTON_SOUTH) == SDL_GAMEPAD_BUTTON_LABEL_B;
    } else {
      pad.joy = SDL_OpenJoystick(id);
      if (!pad.joy) return;
      const char* n = SDL_GetJoystickName(pad.joy);
      pad.name = n ? n : "joystick";
    }
    padNotice(deckboy::core::i18n::format("Controller connected: {1}", {pad.name}));
    pads_[id] = pad;
  }

  void padRemoved(SDL_JoystickID id) {
    auto it = pads_.find(id);
    if (it == pads_.end()) return;
    padNotice(deckboy::core::i18n::format("Controller gone: {1}", {it->second.name}));
    if (it->second.pad) SDL_CloseGamepad(it->second.pad);
    if (it->second.joy) SDL_CloseJoystick(it->second.joy);
    pads_.erase(it);
    padHeld_ = 0;
    padBackDown_ = 0;
  }

  void closePads() {
    for (auto& [id, pad] : pads_) {
      (void) id;
      if (pad.pad) SDL_CloseGamepad(pad.pad);
      if (pad.joy) SDL_CloseJoystick(pad.joy);
    }
    pads_.clear();
    if (virtualPad_) SDL_DetachVirtualJoystick(virtualPad_);
    virtualPad_ = 0;
  }

  void padGo(const Pad& pad) {
    remoteCommand("GO");
    if (haptics_ && pad.pad) SDL_RumbleGamepad(pad.pad, 0x6000, 0x6000, 90);
  }

  void padStep(int direction, bool down) {
    if (!down) {
      if (padHeld_ == direction) padHeld_ = 0;
      return;
    }
    select(selected_ + direction);
    padHeld_ = direction;
    padHeldNext_ = SDL_GetTicks() + 400;
  }

  void padButton(const Pad& pad, int button, bool down) {
    switch (button) {
      case SDL_GAMEPAD_BUTTON_DPAD_UP: padStep(-1, down); return;
      case SDL_GAMEPAD_BUTTON_DPAD_DOWN: padStep(1, down); return;
      case SDL_GAMEPAD_BUTTON_BACK: padBackDown_ = down ? std::max<Uint64>(SDL_GetTicks(), 1) : 0; return;
      default: break;
    }
    if (!down) return;
    const int confirm = pad.confirmIsEast ? SDL_GAMEPAD_BUTTON_EAST : SDL_GAMEPAD_BUTTON_SOUTH;
    const int cancel = pad.confirmIsEast ? SDL_GAMEPAD_BUTTON_SOUTH : SDL_GAMEPAD_BUTTON_EAST;
    if (button == confirm) padGo(pad);
    else if (button == cancel) remoteCommand("STOP");
    else if (button == SDL_GAMEPAD_BUTTON_WEST) {
      if (active_ >= 0) remoteCommand(engine_->state() == TransportState::Playing ? "PAUSE" : "PLAY");
    } else if (button == SDL_GAMEPAD_BUTTON_NORTH) remoteCommand("TAKE");
    else if (button == SDL_GAMEPAD_BUTTON_DPAD_LEFT) remoteCommand("BACK");
    else if (button == SDL_GAMEPAD_BUTTON_DPAD_RIGHT) padGo(pad);
    else if (button == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) { if (active_ >= 0) remoteCommand("SEEK -10"); }
    else if (button == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) { if (active_ >= 0) remoteCommand("SEEK +10"); }
    else if (button == SDL_GAMEPAD_BUTTON_START) menuOpen_ = !menuOpen_;
  }

  bool padEvent(const SDL_Event& e) {
    switch (e.type) {
      case SDL_EVENT_GAMEPAD_ADDED: padAdded(e.gdevice.which); return true;
      case SDL_EVENT_JOYSTICK_ADDED:
        if (!SDL_IsGamepad(e.jdevice.which)) padAdded(e.jdevice.which);
        return true;
      case SDL_EVENT_GAMEPAD_REMOVED: case SDL_EVENT_JOYSTICK_REMOVED: padRemoved(e.jdevice.which); return true;
      case SDL_EVENT_GAMEPAD_BUTTON_DOWN: case SDL_EVENT_GAMEPAD_BUTTON_UP: {
        auto it = pads_.find(e.gbutton.which);
        if (it != pads_.end() && it->second.pad) padButton(it->second, e.gbutton.button, e.gbutton.down);
        return true;
      }
      case SDL_EVENT_JOYSTICK_BUTTON_DOWN: {
        auto it = pads_.find(e.jbutton.which);
        if (it == pads_.end() || it->second.pad) return true;   // a gamepad's own events carry it
        if (e.jbutton.button == 0) padGo(it->second);
        else if (e.jbutton.button == 1) remoteCommand("STOP");
        return true;
      }
      case SDL_EVENT_JOYSTICK_HAT_MOTION: {
        auto it = pads_.find(e.jhat.which);
        if (it == pads_.end() || it->second.pad || e.jhat.hat != 0) return true;
        const Uint8 was = padHat_, is = e.jhat.value;
        padHat_ = is;
        if ((was ^ is) & SDL_HAT_UP) padStep(-1, (is & SDL_HAT_UP) != 0);
        if ((was ^ is) & SDL_HAT_DOWN) padStep(1, (is & SDL_HAT_DOWN) != 0);
        if ((is & ~was) & SDL_HAT_LEFT) remoteCommand("BACK");
        if ((is & ~was) & SDL_HAT_RIGHT) padGo(it->second);
        return true;
      }
      case SDL_EVENT_GAMEPAD_AXIS_MOTION: case SDL_EVENT_JOYSTICK_AXIS_MOTION:
        return true;   // no axis is mapped; never let one reach the touch code
      default: return false;
    }
  }

  // Each frame: a held direction repeats; Back held one second is BLACK.
  void servicePads() {
    const Uint64 now = SDL_GetTicks();
    if (padHeld_ != 0 && now >= padHeldNext_) {
      select(selected_ + padHeld_);
      padHeldNext_ = now + 120;
    }
    if (padBackDown_ && now - padBackDown_ >= 1000) {
      padBackDown_ = 0;
      remoteCommand("BLACK");
    }
  }

  // PADS: what is connected. PADS VIRTUAL ... (this computer only) drives SDL's
  // virtual controller, so a check with no controller presses the same buttons.
  std::string padsCommand(const std::string& rest) {
    std::istringstream in(rest);
    std::string sub;
    in >> sub;
    for (char& c : sub) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (sub.empty() || sub == "LIST") {
      std::string out = "OK PADS: " + std::to_string(pads_.size()) + " connected";
      for (const auto& [id, pad] : pads_) {
        (void) id;
        out += " | " + pad.name + (pad.pad ? (pad.confirmIsEast ? " (gamepad, A right)" : " (gamepad, A bottom)")
                                           : " (joystick)");
      }
      return out + "\n";
    }
    if (sub != "VIRTUAL") return "ERR PADS: LIST or VIRTUAL\n";
    if (!remoteCallerLocal_) return "ERR PADS: local connections only\n";
    std::string what;
    in >> what;
    for (char& c : what) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (what == "ADD") {
      if (virtualPad_) return "ERR PADS: one virtual controller at a time\n";
      std::string kind;
      in >> kind;
      for (char& c : kind) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
      const bool gamepad = kind == "GAMEPAD";
      SDL_VirtualJoystickDesc desc;
      SDL_INIT_INTERFACE(&desc);
      desc.type = gamepad ? SDL_JOYSTICK_TYPE_GAMEPAD : SDL_JOYSTICK_TYPE_FLIGHT_STICK;
      desc.nbuttons = gamepad ? SDL_GAMEPAD_BUTTON_COUNT : 12;
      desc.naxes = gamepad ? SDL_GAMEPAD_AXIS_COUNT : 4;
      desc.nhats = gamepad ? 0 : 1;
      if (gamepad) {
        desc.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1u;
        desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1u;
      }
      desc.name = gamepad ? "Deckboy test gamepad" : "Deckboy test stick";
      virtualPad_ = SDL_AttachVirtualJoystick(&desc);
      if (!virtualPad_) return std::string("ERR PADS: ") + SDL_GetError() + "\n";
      return "OK PADS\n";
    }
    if (what == "REMOVE") {
      if (!virtualPad_) return "ERR PADS: no virtual controller\n";
      SDL_DetachVirtualJoystick(virtualPad_);
      virtualPad_ = 0;
      return "OK PADS\n";
    }
    SDL_Joystick* joy = virtualPad_ ? SDL_GetJoystickFromID(virtualPad_) : nullptr;
    int index = 0, value = 0;
    if (!(in >> index >> value)) return "ERR PADS: VIRTUAL BUTTON|HAT <index> <value>\n";
    if (!joy) return "ERR PADS: no virtual controller\n";
    const bool done = what == "BUTTON" ? SDL_SetJoystickVirtualButton(joy, index, value != 0)
                      : what == "HAT"  ? SDL_SetJoystickVirtualHat(joy, index, static_cast<Uint8>(value))
                                       : false;
    return done ? "OK PADS\n" : "ERR PADS: VIRTUAL BUTTON|HAT <index> <value>\n";
  }

  void go() {
    if (followLocked()) return;
    if (cues_.empty()) return;
    if (engine_->transitionHeld()) {   // the T-bar left it partway: GO lets it finish
      engine_->letTransitionRun();
      // the undo stays: grabbed again before it ends, it can still go back
      // (only the next take replaces it, and a finished one cannot be grabbed)
      return;
    }
    if (listEnded_ && selected_ == active_ && songAdvance()) return;   // a song: the next step
    if (listEnded_ && selected_ == active_) {
      notice_ = "End of the list. LOOP LIST in MENU > LIST plays it again.";
      noticeUntil_ = SDL_GetTicks() + 2500;
      buzz("end");
      return;
    }
    // GO steps over a disarmed cue, as it does on the desk.
    const int next = playableFrom(selected_);
    takeInOrder(next >= 0 ? next : selected_);
  }

  void back() {
    if (followLocked()) return;
    if (cues_.empty()) return;
    int to = active_ > 0 ? active_ - 1 : 0;
    while (to > 0 && !playsInOrder(to)) --to;   // back over a disarmed cue too
    if (!playsInOrder(to)) to = active_ >= 0 ? active_ : playableFrom(0);
    if (to < 0) return;
    cancelWaiting();
    take(to);
    const int next = playableFrom(to + 1);
    select(next >= 0 ? next : to + 1);
  }

  void take(int i) {
    if (i < 0 || i >= static_cast<int>(cues_.size())) return;
    const Cue& asked = cues_[static_cast<std::size_t>(i)];
    // A camera with no picture yet: wait for its first frame (see cameraCueWanted).
    if (isCameraCue(asked) && !(camPrerollHas_ && camPrerollPath_ == asked.path) &&
        !(active_ >= 0 && active_ < static_cast<int>(cues_.size()) && isCameraCue(cues_[static_cast<std::size_t>(active_)]))) {
      camTakePending_ = i;
      camTakeAskedAt_ = SDL_GetTicks();
      camNotice_ = "Starting the camera...";
      return;
    }
    camTakePending_ = -1;
    doTake(i);
  }

  // A frame still being built for the cue being left is dropped, and the GPU
  // gets another chance at the look: a take, and a take put back (cancelTake).
  void dropGeneratorWork() {
    std::lock_guard<std::mutex> hold(genLock_);
    ++genTake_;
    genReady_ = false;
    genGpuRefused_ = false;
  }

  void doTake(int i) {
    if (i < 0 || i >= static_cast<int>(cues_.size())) return;
    const bool leavingCamera = active_ >= 0 && active_ < static_cast<int>(cues_.size()) &&
                               isCameraCue(cues_[static_cast<std::size_t>(active_)]) && active_ != i;
    if (!tbarRestoring_) {
      takeUndo_ = {};
      takeUndo_.valid = true;
      takeUndo_.deck = showDeck_;
      takeUndo_.active = active_;
      takeUndo_.activeId = active_ >= 0 && active_ < static_cast<int>(cues_.size()) ? cues_[static_cast<std::size_t>(active_)].id : std::string();
      takeUndo_.position = engine_->position();
      takeUndo_.paused = engine_->state() == TransportState::Paused;
      takeUndo_.black = black_;
      takeUndo_.selected = selected_;
      takeUndo_.listEnded = listEnded_;
      takeUndo_.bag = shuffleBag_;
      takeUndo_.queue = queueIds_;
    }
    fxState_.clear();   // an effect that remembers starts fresh on each take
    dropGeneratorWork();
    active_ = i;
    updatePixelHook();
    black_ = false;
    endHandled_ = false;
    const Cue& c = cues_[static_cast<std::size_t>(i)];
    // A sampler take is a CUT (the approved board), and a LOOP pad loops
    // whatever the cue's own end says.
    samplerActive_ = samplerCutTake_;
    const double fade = samplerCutTake_ ? 0.0 : c.cueTransitionSeconds >= 0 ? c.cueTransitionSeconds : listGlide();
    const TransitionStyle style = samplerCutTake_ ? TransitionStyle::Cut : cueStyle(c);
    const Cue* forTake = &forEngine(c);
    if (samplerLoopTake_) {
      engineLoopCue_ = *forTake;
      engineLoopCue_.endAction = CueEndAction::Loop;
      engineLoopCue_.loop = true;
      forTake = &engineLoopCue_;
    }
    engine_->loadCue(forTake, true, style == TransitionStyle::Cut ? 0.0 : fade, fade > 0 ? style : TransitionStyle::Cut);
    showTextCue(c);   // a text cue's words are the picture the transition goes to
    // Taking the ball puts it up unasked: no die, no words, until a shake
    // (James 12-06: "it shouldnt show any text or the triangle UNTIL you shake it").
    if (isEightBall(c)) { eightAsked_ = false; eightAt_ = static_cast<double>(SDL_GetTicksNS()) / 1e9; }
    // Into a camera: its newest frame is the picture the transition goes to.
    if (isCameraCue(c) && camPrerollHas_ && camPrerollPath_ == c.path) {
      DecodedFrame first = camPreroll_;
      cameraLookAndShow(first, c);
      camPrerollHas_ = false;
    }
    // Out of a camera: it closes once the transition has run.
    if (leavingCamera) camCloseAt_ = SDL_GetTicks() + static_cast<Uint64>((style == TransitionStyle::Cut ? 0.0 : fade) * 1000.0) + 400;
  }

  // -- Playing the list: shuffle, loop, stop after this, play next --
  //
  // Every mode answers one question -- what is selected after a take -- so
  // the list always shows what GO (and a NEXT cue's end) takes, and the two
  // cannot disagree. The order: anything queued with PLAY NEXT, then the
  // shuffle (every cue once before any repeats), then simply the next cue;
  // at the end of the list LOOP starts it again, or the list stops there.

  double listGlide() const { return glideSeconds_ >= 0 ? glideSeconds_ : 0.5; }

  // The styles Pocket can draw (engine: drawTransitionOverlay and
  // drawGeometricTransition). Portal, Shatter, Clouds and Ghastly need the
  // GPU (the desk's kernel, through the engine's transition-layer hook);
  // without it they play as a crossfade.
  static constexpr TransitionStyle kPocketStyles[] = {
      TransitionStyle::Crossfade, TransitionStyle::Cut, TransitionStyle::DipBlack, TransitionStyle::DipWhite,
      TransitionStyle::PushLeft, TransitionStyle::PushRight, TransitionStyle::PushUp, TransitionStyle::PushDown,
      TransitionStyle::WipeLeft, TransitionStyle::WipeRight, TransitionStyle::WipeUp, TransitionStyle::WipeDown,
      TransitionStyle::Iris, TransitionStyle::Portal, TransitionStyle::Shatter, TransitionStyle::Clouds, TransitionStyle::Ghastly};
  static constexpr int kTransitionSlot = 7;   // the GPU effects slot the transitions use
  static bool gpuStyle(TransitionStyle s) {
    return s == TransitionStyle::Portal || s == TransitionStyle::Shatter || s == TransitionStyle::Clouds || s == TransitionStyle::Ghastly;
  }

  TransitionStyle drawableStyle(TransitionStyle s) const {
    if (gpuStyle(s) && !gpuFx_) return TransitionStyle::Crossfade;
    for (TransitionStyle k : kPocketStyles) if (k == s) return s;
    return TransitionStyle::Crossfade;
  }

  TransitionStyle cueStyle(const Cue& c) const {
    if (c.cueTransitionStyle.empty()) return listStyle_;
    return drawableStyle(deckboy::core::utils::parseTransitionStyleToken(c.cueTransitionStyle));
  }

  TransitionStyle stepStyle(TransitionStyle now, int by) const {
    std::vector<TransitionStyle> styles;
    for (TransitionStyle k : kPocketStyles) if (!gpuStyle(k) || gpuFx_) styles.push_back(k);
    const int n = static_cast<int>(styles.size());
    int i = 0;
    for (int k = 0; k < n; ++k) if (styles[static_cast<std::size_t>(k)] == now) i = k;
    return styles[static_cast<std::size_t>(((i + by) % n + n) % n)];
  }

  static std::string styleName(TransitionStyle s) { return deckboy::core::utils::transitionStyleLabel(s); }

  int indexOfCue(const std::string& id) const {
    for (std::size_t k = 0; k < cues_.size(); ++k) if (cues_[k].id == id) return static_cast<int>(k);
    return -1;
  }

  void refillShuffle(int except) {
    shuffleBag_.clear();
    for (std::size_t k = 0; k < cues_.size(); ++k) {
      if (static_cast<int>(k) != except && playsInOrder(static_cast<int>(k))) shuffleBag_.push_back(cues_[k].id);
    }
  }

  void advanceFrom(int took) {
    listEnded_ = false;
    if (took >= 0 && took < static_cast<int>(cues_.size())) {   // just played: out of this round's draw
      const std::string& id = cues_[static_cast<std::size_t>(took)].id;
      shuffleBag_.erase(std::remove(shuffleBag_.begin(), shuffleBag_.end(), id), shuffleBag_.end());
    }
    const int n = static_cast<int>(cues_.size());
    while (!queueIds_.empty()) {
      const int q = indexOfCue(queueIds_.front());
      queueIds_.erase(queueIds_.begin());
      if (q >= 0) { selected_ = q; return; }
    }
    if (shuffle_) {
      for (;;) {
        if (shuffleBag_.empty() && loopList_ && !songPlaying_) refillShuffle(took);
        if (shuffleBag_.empty()) break;
        const std::size_t k = static_cast<std::size_t>(SDL_rand(static_cast<Sint32>(shuffleBag_.size())));
        const int pick = indexOfCue(shuffleBag_[k]);
        shuffleBag_.erase(shuffleBag_.begin() + static_cast<std::ptrdiff_t>(k));
        if (playsInOrder(pick)) { selected_ = pick; return; }
      }
    } else if (const int next = playableFrom(took + 1); next >= 0) {
      selected_ = next;
      return;
    }
    selected_ = std::clamp(took, 0, std::max(0, n - 1));
    listEnded_ = true;
  }

  void setShuffle(bool on) {
    shuffle_ = on;
    if (on) refillShuffle(-1); else shuffleBag_.clear();   // a new round: every cue in the draw
    notice_ = on ? "Shuffle: every cue once before any repeats" : "Shuffle off";
    noticeUntil_ = SDL_GetTicks() + 2000;
    if (on) buzz("spin");
  }

  void toggleQueued(int i) {
    if (i < 0 || i >= static_cast<int>(cues_.size())) return;
    const std::string& id = cues_[static_cast<std::size_t>(i)].id;
    auto at = std::find(queueIds_.begin(), queueIds_.end(), id);
    if (at != queueIds_.end()) queueIds_.erase(at);
    else queueIds_.push_back(id);
  }

  int queuePlace(const Cue& c) const {
    auto at = std::find(queueIds_.begin(), queueIds_.end(), c.id);
    return at == queueIds_.end() ? 0 : static_cast<int>(at - queueIds_.begin()) + 1;
  }

  void setMuted(bool on) {
    muted_ = on;
    // A backup that has not taken over is silent, whatever the level.
    engine_->setVolume(on || outputDark() ? 0.0f : static_cast<float>(volume_) / 100.0f);
  }

  // Seconds forwards or back in the cue on air, inside its IN and OUT.
  void skipBy(double seconds) {
    if (active_ < 0) return;
    const Cue& c = cues_[static_cast<std::size_t>(active_)];
    if (!cueHasTimeline(c)) return;
    engine_->seek(std::clamp(engine_->position() + seconds, cueIn(c), cueOut(c) - cueFrame(c)));
  }

  SDL_Window* window_ = nullptr;
  SDL_Renderer* renderer_ = nullptr;
  SDL_AudioStream* audio_ = nullptr;
  std::unique_ptr<MediaEngine> engine_;
  Text text_;
  TTF_Font* pixel_ = nullptr;
  TTF_Font* pixelSmall_ = nullptr;
  TTF_Font* pixelTiny_ = nullptr;   // a button's label when pixelSmall_'s does not fit (labelFont)
  TTF_Font* sans_ = nullptr;
  TTF_Font* mono_ = nullptr;
  TTF_Font* printFont_ = nullptr;
  static constexpr float kPrintSize = 1.5f;   // the left pill's word, in face units (matches the shells' MENU)
  bool shellBold_ = false;   // the shell prints its legends heavier (ShellInfo::bold)

  std::vector<Cue> cues_;
  std::string mediaDir_;
  int nextId_ = 0;
  std::mutex pickLock_;
  std::vector<std::string> picks_;
  bool pickerOpen_ = false;
  bool pickingShow_ = false;   // the open picker is choosing a show, not media
  bool pickingNdi_ = false;    // ... or NDI's library
  // NDI (pocket_ndi.ipp)
#if defined(DECKBOY_HAS_NDI_SDK)
  NdiApi ndiApi_;
  NDIlib_send_instance_t ndiSender_ = nullptr;
#else
  void* ndiSender_ = nullptr;
#endif
  std::string ndiName_, ndiSentName_, ndiVersion_, ndiError_, ndiTally_;
  int ndiSize_ = 720;          // 720, 1080, or 0: the program's own size
  bool ndiWanted_ = false;
  int ndiWatchers_ = 0;
  std::atomic<bool> ndiWatched_ {false}, ndiSilent_ {false};
  std::atomic<int> ndiFrames_ {0}, ndiAudioFrames_ {0};
  Uint64 ndiPollAt_ = 0, ndiRetryAt_ = 0;
  SDL_Texture* ndiTex_ = nullptr;
  int ndiTexW_ = 0, ndiTexH_ = 0;
  std::thread ndiThread_;
  std::mutex ndiLock_;
  std::condition_variable ndiCv_;
  bool ndiQuit_ = false, ndiVideoReady_ = false;
  NdiVideo ndiVideo_;
  std::vector<std::int16_t> ndiAudio_;
  // the open show (see currentShow)
  Project show_;
  // ── A/V SYNC (core/av_sync_analyser.hpp, as the desk's Scopes) ──
  // With a CAMERA cue live it measures THE ROOM: the camera's picture as it
  // arrives and the microphone as it hears, pointed at a screen and speaker
  // showing the A/V Sync card from the source. With any other cue live, that
  // cue as Pocket plays it (the card itself: a self-check of Pocket).
  deckboy::core::AvSyncAnalyser avSync_ {48000};
  bool avSyncArmed_ = false;       // AVSYNC ON: measures with the page shut
  bool avSyncWas_ = false;         // measuring last tick
  int avSyncMode_ = 0;             // 1: the live cue as it plays; 2: the room
  std::atomic<bool> avSyncTapOn_ {false};
  std::mutex avSyncLock_;
  std::vector<std::pair<std::vector<std::int16_t>, Uint64>> avSyncFifo_;
  std::uint64_t avSyncFrame_ = ~std::uint64_t {0};
  Uint64 avSyncLookNs_ = 0;
  int showDeck_ = 0;
  // Text cues (textCueFrame): what the engine is given in their place, and
  // the face at the size last drawn.
  Cue engineTextCue_;
  TTF_Font* textCueFont_ = nullptr;
  int textCueFontPx_ = 0;
  // LANGUAGE: the chosen catalogue ("" = the phone's), the list, where data is
  std::string language_, dataDir_;
  std::vector<LanguageChoice> languages_;
  // The T-bar (tbarService): which way a held arrow moves it (0 none), whether
  // the hold began as a GO that is still a tap, and what the take replaced.
  int tbarDir_ = 0;
  bool tbarFromGo_ = false, tbarRestoring_ = false;
  Uint64 tbarDownMs_ = 0, tbarLastNs_ = 0;
  struct TakeUndo {
    bool valid = false, paused = false, black = false, listEnded = false;
    int deck = 0, active = -1, selected = 0;
    std::string activeId;
    double position = 0.0;
    std::vector<std::string> bag, queue;
  };
  TakeUndo takeUndo_;
  std::string showFile_, showsDir_, lastAutosave_, confirmOpen_;
  bool confirmNew_ = false;
  Uint64 autosaveAt_ = 0;
  std::string notice_;
  Uint64 noticeUntil_ = 0;
  int programW_ = 1920, programH_ = 1080;
  float programHz_ = 60.0f;
  SDL_Texture* programTex_ = nullptr;
  SDL_Texture* areaBase_ = nullptr;
  SDL_Texture* areaTexture_ = nullptr;
  SDL_Texture* areaPresented_ = nullptr;
  struct AreaFrame { Uint64 at; SDL_Texture* texture; };
  std::deque<AreaFrame> areaFrames_;
  int areaWidth_ = 0, areaHeight_ = 0, areaDelayMs_ = 0;
  bool areaDelayFailed_ = false;
  SDL_FRect areaBox_ {};
  int areaEdge_ = 0;
  struct Hit { SDL_FRect rect; std::function<void()> fn; };
  std::vector<Hit> hits_;
  Drag drag_ = Drag::None;
  float downX_ = 0, downY_ = 0;
  int holdRow_ = -1;
  Uint64 holdStart_ = 0;
  int sheet_ = -1;
  bool menuOpen_ = false;
  // A MENU page taller than its sheet scrolls (drawMenu): the room it has,
  // how tall it drew, how far it is scrolled, and a press waiting for the lift.
  SDL_FRect menuView_ {};
  float menuPageH_ = 0, menuScroll_ = 0, menuScrollFrom_ = 0;
  int menuScrollTab_ = -2;
  bool menuPress_ = false, menuDragged_ = false;
  int menuTab_ = -1;   // -1 the tiles; 0 SOURCES, 1 OUTPUT, 2 LIST, 3 SYNC, 4 PHONE, 5 SHOW
  bool phoneFull_ = false;
  bool testPattern_ = false;
  Uint64 identifyUntil_ = 0;
  TTF_Font* identifyFont_ = nullptr;
  int identifyFontH_ = 0;
  int battery_ = -1, thermal_ = 0;
  std::string showRunningTitle_;
  static constexpr int kRemotePort = 5510;   // the desk's
  // The port Pocket listens on: the desk's, unless DECKBOY_POCKET_PORT says
  // otherwise -- so a check can drive a desktop Pocket while a desk runs.
  static int ownPort() {
    const char* e = SDL_getenv("DECKBOY_POCKET_PORT");
    const int p = e ? std::atoi(e) : 0;
    return p > 0 && p < 65536 ? p : kRemotePort;
  }
  SocketHandle listen_ = kInvalidSocket;
  std::vector<RemoteClient> clients_;
  int volume_ = 80;
  // SYNC follower
  Follow follow_ = Follow::Off, loggedFollow_ = Follow::Off;
  bool followWanted_ = false;
  std::string followHost_, followError_, followBuffer_;
  sockaddr_in followAddr_ {};
  SocketHandle followSock_ = kInvalidSocket;
  Uint64 followSince_ = 0, followRetryAt_ = 0, lastHeard_ = 0, nextTimeProbe_ = 0, seekHoldUntil_ = 0;
  std::vector<ClockSample> clockSamples_;
  Sint64 clockOffset_ = 0;
  Uint64 clockRtt_ = 0;
  bool clockReady_ = false;
  SyncLine lastSync_;
  std::string syncCue_, missingCue_;
  // What the desk has this phone show (SYNC ASSIGN): "focus", "dark" or a
  // playlist number; the playlist's name; this phone's number on that desk.
  std::string assignPlays_ = "focus", assignName_;
  int assignDeck_ = 0, phoneNumber_ = 0;
  Uint64 nextReport_ = 0;
  // A phone as a deck (assignPlays_ "own"): the desk runs THIS list. What was
  // last sent of the list, when the next picture goes, its little target,
  // and the lines waiting for the socket (a picture is a long line).
  bool ownMode_ = false;
  std::string listSent_, followOut_;
  Uint64 nextPicture_ = 0;
  SDL_Texture* deskPicTex_ = nullptr;
  // A cue's media fetched from the desk (SYNC MEDIA), on a thread of its own.
  std::thread fetchThread_;
  std::atomic<int> fetchPercent_ {-1};
  std::atomic<bool> fetchDone_ {false}, fetchStop_ {false};
  std::mutex fetchLock_;
  std::string fetchCue_, fetchName_, fetchPath_, fetchError_;
  std::vector<std::string> fetchRefused_;   // cues the desk could not give: not asked again this session
  // This phone as a BACKUP (pocket_remote.ipp, THIS PHONE AS A BACKUP).
  bool backupRole_ = false;                 // saved: role\tbackup
  bool backupArmed_ = false;                // in step since joining: silence now is a failure
  bool backupLive_ = false, backupDrill_ = false, darkApplied_ = false;
  std::string backupWhy_;
  int takeoverMs_ = 1000;                   // saved: takeover\t<ms>
  std::string carryRev_, carryHave_;        // the desk's copy of the show, and the one on this phone
  std::string beforeBackupShow_;            // the show that was open, back when the phone stops being a backup
  std::string carryError_;
  std::string fetchCarryHost_, fetchCarryRev_, fetchCarryTarget_;
  bool carryLegacy_ = false;                // old flat cache must be refreshed
  bool fetchCarryObsolete_ = false;
  std::vector<std::string> carryQueue_, carryRefused_;   // cue ids whose file is still to fetch; ones the desk could not give
  int carryTotal_ = 0, carryMissing_ = 0;
  bool carryWantShow_ = false, fetchForCarry_ = false;
  bool carrySavePending_ = false;           // complete local named show needs atomic persistence
  Uint64 carryRetryAt_ = 0;
  double driftFrames_ = 0.0;
  double seekLead_ = 0.0;   // seconds a seek takes to land; measured, then set
  int syncSeeks_ = 0;
  bool seekLanding_ = false;
  bool hostEditing_ = false;
  bool reopenRemote_ = false;
  bool remoteNetwork_ = false, passEditing_ = false, wantNetworkAfterPass_ = false, remoteCallerLocal_ = false;
  std::string remotePass_, passDraft_;
  std::string snapPath_;
  bool haptics_ = true;
  Defaults defaults_;
  Pill pill_ = Pill::Black;
  bool vatOpen_ = false, plinthOpen_ = false, lavaFound_ = false;
  std::string code2Letters_;
  struct SealFound {
    deckboy::core::Sha256::Digest keyB {};
    bool openedT = false;
    deckboy::core::Sha256::Digest keyT {};
    bool openedM = false;
    deckboy::core::Sha256::Digest keyM {};
  };
  std::future<SealFound> seal2Check_;
  std::string sealBKey_;   // core/seal.hpp: seal B's key once opened (saved with the unlocks)
  std::string sealTKey_;   // and seal T's
  std::string sealMKey_;   // and seal M's
  // Seal M's notes on the About page (extras/nook): open, the item whose
  // pages show (-1: the list), the page, what sounds and what is decoding.
  bool nookOpen_ = false;
  int nookShow_ = -1, nookPage_ = 0, nookPlaying_ = -1, nookLoading_ = -1;
  struct NookTake {
    std::atomic<bool> done {false};
    bool ok = false;
    std::vector<std::int16_t> pcm;
  };
  std::shared_ptr<NookTake> nookTake_;
  SDL_AudioStream* nookStream_ = nullptr;
  SDL_Texture* nookTexture_ = nullptr;
  int nookTexW_ = 0, nookTexH_ = 0, nookTexItem_ = -1, nookTexPage_ = -1;
  Uint64 code2LastMs_ = 0;
  // ghost controls over full screen
  Uint64 ghostUntil_ = 0;
  std::vector<Hit> ghostHits_;
  SDL_Texture* ghostTex_ = nullptr;
  int ghostTexW_ = 0, ghostTexH_ = 0;
  float ghostW_ = 0, ghostH_ = 0;
  bool ghostTurned_ = false;
  bool ghostWasShown_ = false;
  Uint64 ghostShownAt_ = 0, ghostPressedAt_ = 0;
  int ghostPressed_ = -1;
  Uint64 pillDownAt_ = 0;
  // the cue sheet's pages and numbers
  Page page_ = Page::Play;
  std::vector<Slider> sliders_;
  int activeSlider_ = -1;
  float sliderStartX_ = 0, sliderStartY_ = 0;
  double sliderStartValue_ = 0;
  double sliderPos_ = 0;   // the drag's place on the track, 0..1 (sliderPosOf)
  bool linkScale_ = true;
  bool calcOpen_ = false;
  int lfoSlot_ = -1;   // the cue sheet's LFO page is open: a Cue::geometryLfo slot, or kOtherLfo
  static constexpr int kOtherLfo = 100;
  std::function<deckboy::effects::ParamLfo*()> lfoRef_;   // the oscillator it shows
  std::string lfoName_;
  NumSpec calcSpec_;
  std::string calcExpr_;
  double calcBefore_ = 0;
  // the meter
  float meterLevel_[2] {0, 0}, meterPeak_[2] {0, 0};
  Uint64 meterPeakAt_[2] {0, 0};
  // the filmstrip's stills
  std::thread stillsThread_;
  std::atomic<bool> stillsBusy_ {false};
  std::mutex stillsLock_;
  std::vector<deckboy::engine::Still> stillsReady_;
  std::map<std::string, std::vector<SDL_Texture*>> stillsTex_;
  std::string stillsFor_;
  bool stillsFailed_ = false;
  // the picture as a control (PLACE), and holding it during a show
  SDL_FRect picRect_ {};
  SDL_FRect editorBox_ {};   // the open text editor, as drawTextEditor last drew it
  SDL_FRect sheetRect_ {};
  bool landscape_ = false, editing_ = false;
  bool compact_ = false;   // the compact face (loadFonts): a small screen near square, upright
  std::map<SDL_FingerID, SDL_FPoint> fingers_;
  bool gesture_ = false;
  std::size_t gestureFingers_ = 0;
  SDL_FPoint gestureC0_ {};
  // edge-drag crop: the screen edge held (0 left, 1 top, 2 right, 3 bottom;
  // -1 none), where the picture sat and its crop when the finger landed
  int cropEdge_ = -1;
  // the number panel's XY pad (drawXYPad): shown, where, and the pair's value when it opened
  bool calcXY_ = false;
  SDL_FRect xyPad_ {};
  double calcPairBefore_ = 0;
  SDL_FRect cropRect0_ {};
  float cropStart_[4] = {};
  float gestureD0_ = 0, gestureA0_ = 0;
  float gestureScale0_ = 1, gestureScaleY0_ = 1, gestureOffX0_ = 0, gestureOffY0_ = 0, gestureRot0_ = 0;
  Uint64 lastPicTap_ = 0;
  Uint64 picHoldSince_ = 0;
  // The song (drawSongPage, songAdvance): playing, which step, which repeat of it.
  bool songPlaying_ = false;
  int songAt_ = 0;
  int songRepeat_ = 0;
  bool confirmDeletePlaylist_ = false;
  // SURF's THROW IN tray (drawSurfTray): open, its chips this frame, the one in hand.
  struct TrayChip { std::string label, what; SDL_FRect rect; };
  bool surfTray_ = false;
  std::vector<TrayChip> trayChips_;
  int trayDrag_ = -1;
  float trayX_ = 0.0f, trayY_ = 0.0f;
  bool trayMoved_ = false;
  int renameIndex_ = -1;
  std::string renameText_;
  // playing the list
  bool shuffle_ = false, loopList_ = false, endAfter_ = false, listEnded_ = false, endHandled_ = false, muted_ = false;
  std::vector<std::string> queueIds_, shuffleBag_;
  double glideSeconds_ = -1.0;   // between cues that set none; -1 = 0.5 s
  TransitionStyle listStyle_ = TransitionStyle::Crossfade;
  // direction copies (one worker)
  std::thread dirThread_;
  std::atomic<bool> dirBusy_ {false}, dirCancel_ {false}, dirFinished_ {false};
  std::atomic<double> dirProgress_ {0.0};
  DirectionJob dirJob_;
  deckboy::engine::RemuxResult dirResult_ = deckboy::engine::RemuxResult::Failed;
  deckboy::engine::DirectionCopy dirMade_;
  std::string dirWhy_, dirFailed_, dirFailedKey_, dirWaitKey_;
  Uint64 dirWaitSince_ = 0;
  // rendered shells
  std::vector<ShellInfo> shells_;
  std::string shell_;
  SDL_Texture* shellTex_ = nullptr;
  ShellPalette shellPal_;
  int shellW_ = 0, shellH_ = 0;
  SDL_Texture* shellWideTex_ = nullptr;   // the same shell on its side (WIDEAPP), where it has one
  int shellWideW_ = 0, shellWideH_ = 0;
  Ink shellInk_ {46, 46, 70};
  std::vector<std::string> themes_;
  double huePhase_ = -1.0;
  int hueStep_ = -1;
  std::string theme_ = "pocket";
  bool charging_ = false;
  Uint64 nextHealth_ = 0;
  bool confirmDelete_ = false;
  // effects: what each effect in the live stack remembers, the effect the FX
  // page shows, and the picker
  std::vector<std::vector<std::uint8_t>> fxState_;
  std::vector<std::uint8_t> fxSmall_;   // the reduced picture effects run on
  bool hookSet_ = false;
  // the generator worker (see builtOnWorker)
  std::thread genThread_;
  std::mutex genLock_;
  std::condition_variable genCv_;
  bool genQuit_ = false, genHaveJob_ = false, genBusy_ = false, genReady_ = false;
  Cue genCue_;
  double genTime_ = 0, genScale_ = 1, genAudio_ = 0;
  // The Magic 8 Ball: when it was last shaken (SDL seconds) and the answer then.
  double eightAt_ = 0, genEightSince_ = 0;
  std::uint32_t eightPick_ = 0, genEightPick_ = 0;
  bool eightAsked_ = false;   // a shake since the ball was taken
  // THE SAMPLER (core/sampler.hpp). The beat: the show's tempo (vj_bpm, the
  // desk's), TAP, or Ableton Link when the show has it on.
  double beat_ = 0, prevBeat_ = 0, lastClockAt_ = 0;
  std::unique_ptr<deckboy::LinkSession> link_;
  std::vector<double> taps_;
  bool samplerOn_ = false;        // the pads in place of the list
  int samplerView_ = 0;           // 0 pads, 1 pattern
  int bank_ = 0;                  // A-D
  int quantise_ = 1;              // a tap lands on: 0 now, 1 the next beat, 4 the next bar
  bool padModeEdit_ = false;      // MODE: a tap sets the pad's mode instead of playing it
  struct PendingPad { int cue; double at; };   // cue -2 = stop
  std::vector<PendingPad> pending_;
  int heldPad_ = -1;              // a HOLD pad under a finger
  int loopPad_ = -1;              // the LOOP pad on air
  int returnTo_ = -1;             // what a ONE or HOLD pad goes back to
  bool samplerActive_ = false;    // the cue on air was taken by the sampler
  bool samplerCutTake_ = false, samplerLoopTake_ = false;
  double samplerTookBeat_ = -1e9;
  Cue engineLoopCue_;
  int patSlot_ = 0;               // the pattern in hand (0-15)
  bool patPlaying_ = false, recording_ = false;
  double patStart_ = 0;
  deckboy::sampler::Pattern patUndo_;
  int gridStep_ = -1;             // a grid box waiting for its pad
  double songRoundEnd_ = 0;       // a song's pattern row: the beat its round ends
  int genW_ = 0, genH_ = 0;
  std::uint64_t genTake_ = 0, genFrames_ = 0;
  DecodedFrame genOut_, genSpare_;
  bool genLookOnGpu_ = false, genEffectsHere_ = true;
  bool genGpuRefused_ = false;   // the GPU look failed for this cue: the worker runs the effects (until the next take)
  deckboy::gpu::GpuEffects* gpuFx_ = nullptr;
  bool gpuOn_ = true;   // FXGPU OFF: the CPU only, for measuring
  int genShown_ = 0;
  double picFps_ = 0;   // worker-built frames shown per second
  double fxMs_ = 0;
  double stageMs_[4] = {0, 0, 0, 0};   // update, program, output, phone UI + present
  bool fxShrinkOn_ = true;
  int fxShown_ = 0, fxPickPage_ = 0;
  bool typePicking_ = false;    // SET: the list of types is open
  int typePickPage_ = 0, setPage_ = 0;
  bool fxPicking_ = false;
  Uint64 lastInputMs_ = 0;
  std::string addedFlashId_;   // the cue just added, flashing in the list
  std::string addedKey_, addedLine_;   // the source button just tapped, and what it made
  Uint64 addedKeyAt_ = 0, addedLineUntil_ = 0;
  int addedKeyCount_ = 0;
  Uint64 addedFlashUntil_ = 0;
  bool powerSave_ = false;
  ClockMode clock_ = ClockMode::Off;
  bool showRemaining_ = false, showFps_ = false;
  // MAP
  SDL_Texture* flatTex_ = nullptr;
  int flatTexW_ = 0, flatTexH_ = 0;
  SDL_FRect mapBox_ {};
  float mapScale_ = 1, mapLastX_ = 0, mapLastY_ = 0;
  int mapCorner_ = 0;
  bool mapFine_ = false;
  bool splashOn_ = true;
  SDL_Texture* splashTex_ = nullptr;          // the logo the dial settles on
  std::vector<SDL_Texture*> splashChannels_;   // the scenes passed on the way
  SDL_Texture* splashNoise_ = nullptr;         // the snow
  std::uint32_t splashSeed_ = 1;
  bool splashPending_ = false;
  // each launch's own interference (loadSplash)
  struct SplashStyle {
    float tear = 0.05f, tearWaves = 9, tearSpeed = 31, twitch = 0.8f, rollSpeed = 0.8f, fringe = 0.012f, humSpeed = 0.9f;
    int strips = 36;
  } splashStyle_;
  int splashFrames_ = 0;   // loaded; its second starts with the first frame
  Uint64 splashUntil_ = 0;
  deckboy::face::Pokes facePokes_;
  float faceCx_ = 0, faceCy_ = 0, faceR_ = 0;
  Uint64 faceLastPokeMs_ = 0, faceSince_ = 0;
  int faceDealt_ = 0;   // lines already said in earlier appearances
  SDL_Sensor* accel_ = nullptr;
  SDL_Sensor* gyro_ = nullptr;
  bool sensorOverride_ = false;
  std::array<float, 4> sensorValues_ {0.5f, 0.5f, 0.0f, 0.0f};
  float sensorTiltTarget_ = 0.5f;   // the last steady reading of the lean (servicePhoneLfo)
  std::array<float, 3> grav_ {0.0f, 9.8f, 0.0f};   // where "down" is, in the phone's axes (servicePhoneLfo)
  bool gravSeeded_ = false;
  float sensorTurn_ = 0.0f;
  double sensorTime_ = 0.0;
  bool shakeTried_ = false;
  std::vector<Uint64> jolts_;
  Uint64 lastJolt_ = 0, faceShakeAt_ = 0;
  int faceShakes_ = 0;
  SDL_Camera* cam_ = nullptr;     // open only while a camera cue is on air
  SDL_CameraID camId_ = 0;
  bool camInit_ = false;
  std::string camNotice_;
  std::uint64_t camFrames_ = 0;
  int camFrameW_ = 0, camFrameH_ = 0;   // the last camera frame, upright
  SDL_AudioStream* mic_ = nullptr;      // shared by camera sound and live MIC LFOs
  std::vector<std::int16_t> micBuf_;
  static std::atomic<int>& micPermission() { static std::atomic<int> allowed {-2}; return allowed; }
  std::atomic<int>& micAllowed_ = micPermission();    // Android: -2 never asked, 0 asked, 1 yes, -1 no
  std::string micNotice_;
  float micPeak_ = 0;
  std::uint64_t micFrames_ = 0;
  float focusMarkX_ = 0, focusMarkY_ = 0;
  Uint64 focusMarkUntil_ = 0;
  Cue engineCamCue_;              // what the engine holds for a camera cue (forEngine)
  std::uint32_t faceShakeSeed_ = 1;
  bool faceWasShown_ = false;
  SDL_Texture* faceBack_ = nullptr;   // the tube behind her
  int splashQuip_ = 0;
  Uint64 fpsSince_ = 0;
  int fpsFrames_ = 0;
  double fps_ = 0;
  // swipe a row left to delete it; UNDO for a while after
  static constexpr float kSwipeDelete = 24.0f;   // units: a third of the row
  int swipeRow_ = -1;
  bool swiping_ = false;
  float swipeDx_ = 0;
  std::optional<Cue> undoCue_;
  int undoAt_ = 0;
  Uint64 undoUntil_ = 0;
  SDL_FRect scrub_ {}, trimBar_ {}, volumeBar_ {};
  SDL_Texture* outputTex_ = nullptr;
  int outputTexW_ = 0, outputTexH_ = 0, outputGeneration_ = -1;
  std::string outputLabel_;
  int selected_ = 0;
  int active_ = -1;
  int scroll_ = 0;
  bool black_ = false;
  Pressed pressed_ = Pressed::None;
  Uint64 pressedUntil_ = 0;

  float pxW_ = 0, pxH_ = 0, unit_ = 1, rowH_ = 0;
  // The screen's safe area, and whether the layout runs on its side
  // (loadFonts); safe_ is the layout's rectangle in it (layoutRect).
  SDL_FRect screenSafe_ {};
  bool wideWay_ = false;
  // On its side: the transport beside the picture (true) or under it.
  bool columnTransport_ = true;
  SDL_FRect safe_ {}, header_ {}, program_ {}, list_ {}, listLcd_ {}, strip_ {}, blackPill_ {}, menuPill_ {};
  SDL_FPoint padCentre_ {}, goCentre_ {}, backCentre_ {};
};

}  // namespace

SDL_AppResult SDL_AppInit(void** state, int, char**) {
  SDL_SetAppMetadata("Deckboy Pocket", "0.1", "io.github.utopian_academy.deckboy.pocket");
  auto* app = new Pocket;
  *state = app;
  return app->init() ? SDL_APP_CONTINUE : SDL_APP_FAILURE;
}

SDL_AppResult SDL_AppEvent(void* state, SDL_Event* e) {
  return static_cast<Pocket*>(state)->event(*e) ? SDL_APP_CONTINUE : SDL_APP_SUCCESS;
}

SDL_AppResult SDL_AppIterate(void* state) {
  static_cast<Pocket*>(state)->waitIfIdle();
  static_cast<Pocket*>(state)->frame();
  return SDL_APP_CONTINUE;
}

void SDL_AppQuit(void* state, SDL_AppResult) {
  auto* app = static_cast<Pocket*>(state);
  if (app) {
    app->shutdown();
    delete app;
  }
}
