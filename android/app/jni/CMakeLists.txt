cmake_minimum_required(VERSION 3.22)
project(deckboy_pocket LANGUAGES C CXX)

# Sources that are not in the repository (SDL, SDL_ttf, the FFmpeg build) live
# under POCKET_DEPS (default X:/android); see android/README.md.
# Optimised even in a debug APK: Gradle's debug variant builds native code at
# -O0, and Deckboy's engine at -O0 ran Pocket Test's card at 87 ms a frame
# (11 fps) on the phone. Debug symbols stay, so crash stacks still read.
# (The NDK toolchain sets its own CMAKE_*_FLAGS_DEBUG, so the flag goes on
# every target directly; it comes after -O0 on the command line and wins.)
add_compile_options(-O2)

# Every library 16 KB-page ready (Android 15+ phones with 16 KB pages refuse
# the rest): SDL and SDL_ttf are built here too, not only Pocket's own.
string(APPEND CMAKE_SHARED_LINKER_FLAGS " -Wl,-z,max-page-size=16384")
set(POCKET_DEPS "X:/android" CACHE PATH "Where SDL's source and the Android FFmpeg build are")
add_subdirectory("${POCKET_DEPS}/src/SDL" SDL)
set(SDLTTF_VENDORED ON CACHE BOOL "" FORCE)
set(SDLTTF_SAMPLES OFF CACHE BOOL "" FORCE)
add_subdirectory("${POCKET_DEPS}/src/SDL_ttf" SDL_ttf)

# FFmpeg built for this ABI (android/build_ffmpeg_android.sh). When it is not
# there yet, Pocket builds without video and plays Deckboy's generators.
set(_ffmpeg "${POCKET_DEPS}/prefix/${ANDROID_ABI}")
if(EXISTS "${_ffmpeg}/include/libavcodec/avcodec.h")
  list(APPEND CMAKE_FIND_ROOT_PATH "${_ffmpeg}")
  set(DECKBOY_INPROC_DECODE ON CACHE BOOL "" FORCE)
  set(DECKBOY_REQUIRE_INPROC_DECODE ON CACHE BOOL "" FORCE)
else()
  message(WARNING "Pocket: no FFmpeg at ${_ffmpeg}; building without video")
  set(DECKBOY_INPROC_DECODE OFF CACHE BOOL "" FORCE)
endif()

# Deckboy itself, with what a phone cannot have switched off. The desk target
# is configured but never built: Gradle asks for "main" only.
# Pocket uses the very same header-only, dynamically loaded NDI API as the
# desk. An APK does not contain the proprietary runtime: the operator adds it.
# A separate Pocket option also repairs existing Gradle caches where the old
# forced OFF value would otherwise persist. Explicit opt-out is still possible.
option(POCKET_ENABLE_NDI "Compile Pocket's optional NDI integration" ON)
set(DECKBOY_ENABLE_NDI ${POCKET_ENABLE_NDI} CACHE BOOL "" FORCE)
if(POCKET_ENABLE_NDI AND NOT DECKBOY_NDI_INCLUDE_DIR)
  # The Android toolchain restricts find_path to its target roots. These
  # vendored, architecture-independent headers live in the source tree.
  set(DECKBOY_NDI_INCLUDE_DIR
      "${CMAKE_CURRENT_SOURCE_DIR}/../../../native/extras/ndi-sdk/include"
      CACHE PATH "NDI SDK headers" FORCE)
endif()
if(POCKET_ENABLE_NDI AND NOT EXISTS "${DECKBOY_NDI_INCLUDE_DIR}/Processing.NDI.Lib.h")
  message(FATAL_ERROR "Pocket NDI headers not found: ${DECKBOY_NDI_INCLUDE_DIR}. "
                      "Restore the vendored headers or configure with -DPOCKET_ENABLE_NDI=OFF.")
endif()
foreach(_off DECKBOY_BUILD_MINI BUILD_TESTING DECKBOY_ENABLE_ALSA_MTC
             ENABLE_DECKLINK ENABLE_ASIO ENABLE_VST3 ENABLE_LINK ENABLE_MIDI ENABLE_CEF
             ENABLE_WEBVIEW ENABLE_SPOUT ENABLE_SIPHON DECKBOY_ISF
             DECKBOY_HTTPS)   # the desk's Web Monitor and phone remote: Pocket serves no pages
  set(${_off} OFF CACHE BOOL "" FORCE)
endforeach()
set(DECKBOY_BUILD_POCKET ON CACHE BOOL "" FORCE)
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../.." deckboy)

# Verify the actual Gradle target, not just an option that might be overwritten.
# An APK with NDI silently compiled out cannot be repaired by adding a runtime.
get_target_property(_pocket_definitions main COMPILE_DEFINITIONS)
if(POCKET_ENABLE_NDI AND NOT "DECKBOY_HAS_NDI_SDK=1" IN_LIST _pocket_definitions)
  message(FATAL_ERROR "Pocket NDI is enabled but missing from the native app target.")
elseif(NOT POCKET_ENABLE_NDI AND "DECKBOY_HAS_NDI_SDK=1" IN_LIST _pocket_definitions)
  message(FATAL_ERROR "Pocket NDI is disabled but present in the native app target.")
endif()
