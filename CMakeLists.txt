# glslang asks for 3.22.1 too, and it is what the Android SDK brings.
cmake_minimum_required(VERSION 3.22.1)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" DECKBOY_VERSION_RAW)
string(STRIP "${DECKBOY_VERSION_RAW}" DECKBOY_VERSION_STRING)
if(NOT DECKBOY_VERSION_STRING MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)(-[0-9A-Za-z.-]+)?$")
  message(FATAL_ERROR
    "VERSION must use SemVer: MAJOR.MINOR.PATCH or MAJOR.MINOR.PATCH-prerelease"
  )
endif()

set(DECKBOY_VERSION_MAJOR "${CMAKE_MATCH_1}")
set(DECKBOY_VERSION_MINOR "${CMAKE_MATCH_2}")
set(DECKBOY_VERSION_PATCH "${CMAKE_MATCH_3}")
set(DECKBOY_VERSION_PRERELEASE "${CMAKE_MATCH_4}")
set(DECKBOY_VERSION_TAG "v${DECKBOY_VERSION_STRING}")

# HOW OLD A macOS THIS BINARY WILL RUN ON.
#
# Must be set BEFORE project(), because that is when the compiler is probed.
#
# With nothing here, clang stamps the BUILD machine's OS as the minimum, and
# the OS refuses to launch a binary whose minimum is newer than itself. CI
# builds on a GitHub runner, so the release bundle quietly acquired whatever
# macOS that image happened to be -- and would not open on Sonoma, which is
# exactly what was reported from the field.
#
# This floor is only half of it. The bundle also carries its libraries, and a
# Homebrew bottle is built for the runner's own OS -- v0.99.405 claimed macOS
# 11, was built for 13, and carried 32 libraries built for 14 (15 on Intel),
# so on Ventura its ffmpeg could not start. Release bundles are now built
# against tools/macos_build_deps.sh, which builds every library for THIS floor,
# and tools/audit_macos_minos.py fails the package if any file needs newer.
# Keep this, the deps build and LSMinimumSystemVersion (package_macos.sh,
# DECKBOY_MACOS_MIN) the same number.
#
# 12.0 is the default for a build made here. The INTEL release is built for
# 10.13 High Sierra (the macos-package job passes it), because Intel Macs are
# the ones held on old systems -- a 2015 MacBook Pro at a show was. What that
# costs: std::filesystem is ghc::filesystem there (core/fs.hpp), captions need
# 10.15 and screen/window/browser capture 12.3, each said on the screen.
if(APPLE AND NOT CMAKE_OSX_DEPLOYMENT_TARGET)
  set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING
      "Oldest macOS this build will run on" FORCE)
endif()

# Vendored C sources also build when ISF is OFF (glslang otherwise enables C).
project(deckboy_native VERSION
  ${DECKBOY_VERSION_MAJOR}.${DECKBOY_VERSION_MINOR}.${DECKBOY_VERSION_PATCH}
  LANGUAGES C CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

function(deckboy_target_link_frameworks target)
  if(NOT APPLE)
    return()
  endif()

  foreach(framework IN LISTS ARGN)
    find_library(DECKBOY_${framework}_FRAMEWORK NAMES ${framework})
    if(NOT DECKBOY_${framework}_FRAMEWORK)
      message(FATAL_ERROR "Required macOS framework not found: ${framework}")
    endif()
    target_link_libraries(${target} PRIVATE ${DECKBOY_${framework}_FRAMEWORK})
  endforeach()
endfunction()

# SDL3 + SDL3_ttf (migrated from SDL2, v0.77.0). Prefer CMake config packages
# (vcpkg on Windows); fall back to pkg-config on Linux.
set(DECKBOY_SDL_TARGET "")
set(DECKBOY_SDL_TTF_TARGET "")
set(DECKBOY_SDL_INCLUDE_DIRS "")
set(DECKBOY_SDL_TTF_INCLUDE_DIRS "")
set(DECKBOY_SDL_LINK_LIBS "")
set(DECKBOY_SDL_TTF_LINK_LIBS "")
set(DECKBOY_SDL_COMPILE_OPTIONS "")
set(DECKBOY_SDL_LINK_DIRS "")

find_package(SDL3 QUIET CONFIG)
find_package(SDL3_ttf QUIET CONFIG)

if(TARGET SDL3::SDL3)
  set(DECKBOY_SDL_TARGET SDL3::SDL3)
elseif(TARGET SDL3::SDL3-static)
  set(DECKBOY_SDL_TARGET SDL3::SDL3-static)
endif()

if(TARGET SDL3_ttf::SDL3_ttf)
  set(DECKBOY_SDL_TTF_TARGET SDL3_ttf::SDL3_ttf)
elseif(TARGET SDL3_ttf::SDL3_ttf-static)
  set(DECKBOY_SDL_TTF_TARGET SDL3_ttf::SDL3_ttf-static)
endif()

# Unconditional: pkg_check_modules is also used further down (RtMidi), and
# looking PkgConfig up only inside the SDL fallback meant that when SDL3 came
# from a CONFIG package the command was never defined — so configuring with
# -DENABLE_MIDI=ON failed outright with "Unknown CMake command".
find_package(PkgConfig QUIET)

if(PkgConfig_FOUND AND NOT DECKBOY_SDL_TARGET)
  pkg_check_modules(SDL3 QUIET sdl3)
  set(DECKBOY_SDL_INCLUDE_DIRS ${SDL3_INCLUDE_DIRS})
  set(DECKBOY_SDL_LINK_LIBS ${SDL3_LIBRARIES})
  list(APPEND DECKBOY_SDL_COMPILE_OPTIONS ${SDL3_CFLAGS_OTHER})
  list(APPEND DECKBOY_SDL_LINK_DIRS ${SDL3_LIBRARY_DIRS})
endif()

if(PkgConfig_FOUND AND NOT DECKBOY_SDL_TTF_TARGET)
  pkg_check_modules(SDL3_TTF QUIET sdl3-ttf)
  set(DECKBOY_SDL_TTF_INCLUDE_DIRS ${SDL3_TTF_INCLUDE_DIRS})
  set(DECKBOY_SDL_TTF_LINK_LIBS ${SDL3_TTF_LIBRARIES})
  list(APPEND DECKBOY_SDL_COMPILE_OPTIONS ${SDL3_TTF_CFLAGS_OTHER})
  list(APPEND DECKBOY_SDL_LINK_DIRS ${SDL3_TTF_LIBRARY_DIRS})
endif()

if(NOT DECKBOY_SDL_TARGET AND NOT DECKBOY_SDL_LINK_LIBS)
  message(FATAL_ERROR "SDL3 development files are required")
endif()
if(NOT DECKBOY_SDL_TTF_TARGET AND NOT DECKBOY_SDL_TTF_LINK_LIBS)
  message(FATAL_ERROR "SDL3_ttf development files are required")
endif()

option(DECKBOY_ENABLE_NDI "Enable optional NDI SDK integration" ON)
if(DECKBOY_ENABLE_NDI)
  find_path(DECKBOY_NDI_INCLUDE_DIR
    NAMES Processing.NDI.Lib.h
    PATHS
      "$ENV{DECKBOY_NDI_SDK}/include"
      "$ENV{NDI_SDK_DIR}/Include"
      # Windows — NDI 6/5 SDK standard install locations
      "C:/Program Files/NDI/NDI 6 SDK/Include"
      "C:/Program Files/NDI/NDI 5 SDK/Include"
      # Linux — standard install locations (installer extracts to CWD)
      "/opt/NDI SDK for Linux/include"
      "$ENV{HOME}/NDI SDK for Linux/include"
      "/usr/local/include"
      "/usr/include"
      # The vendored copy, last, so an installed SDK still wins locally.
      "${CMAKE_CURRENT_SOURCE_DIR}/native/extras/ndi-sdk/include"
  )
  # The headers are vendored, so a miss is a broken checkout, not a missing
  # optional SDK. Before they were, this search failed silently in CI and every
  # released package shipped without NDI while the build stayed green. Turn NDI
  # off explicitly with -DDECKBOY_ENABLE_NDI=OFF to build the stub.
  if(NOT DECKBOY_NDI_INCLUDE_DIR)
    message(FATAL_ERROR "NDI headers not found. They should be vendored in "
                        "native/extras/ndi-sdk/include; configure with "
                        "-DDECKBOY_ENABLE_NDI=OFF to build without NDI.")
  endif()
  message(STATUS "NDI headers: ${DECKBOY_NDI_INCLUDE_DIR}")
endif()

option(DECKBOY_ENABLE_ALSA_MTC "Enable optional ALSA MTC ingest integration" ON)
if(UNIX AND NOT APPLE AND DECKBOY_ENABLE_ALSA_MTC)
  find_path(DECKBOY_ALSA_INCLUDE_DIR
    NAMES asoundlib.h
    PATH_SUFFIXES alsa
    PATHS
      /usr/include
      /usr/local/include
  )
  find_library(DECKBOY_ALSA_LIBRARY
    NAMES asound
  )
endif()

# XTEST — driving a browser cue on Linux.
#
# The Linux browser backend is Chromium on a private Xvfb display, so there is
# no JavaScript channel the way WebView2 gives one on Windows. XTEST sends REAL
# pointer events to that display instead, which is strictly better: it drives
# the page exactly as a person would, including anything a synthetic DOM event
# would miss.
#
# Optional, and found rather than required: libXtst is present on any desktop
# Linux, but a headless build box may not have it, and a browser cue that
# cannot be clicked is a smaller loss than a build that will not configure.
if(UNIX AND NOT APPLE)
  find_path(DECKBOY_XTEST_INCLUDE_DIR
    NAMES X11/extensions/XTest.h
    PATHS /usr/include /usr/local/include
  )
  find_library(DECKBOY_XTEST_LIBRARY NAMES Xtst)
  find_library(DECKBOY_X11_LIBRARY NAMES X11)
endif()

# In-process libav* decode (GPU decode rewrite, docs/GPU_DECODE_PLAN.md).
# When ON and the FFmpeg dev libraries are found, file-backed Video/Audio
# cues decode in-process (d3d11va zero-copy on Windows) instead of spawning
# ffmpeg subprocess pipes. OFF (or libs missing) keeps the CLI pipe path —
# the break-glass fallback build.
option(DECKBOY_INPROC_DECODE "Decode media in-process via libav (GPU zero-copy)" ON)
# A release build sets this: a missing libav is then a failed build, not a
# warning nobody reads and a download without GPU decode or SRT sound.
option(DECKBOY_REQUIRE_INPROC_DECODE "Fail the configure if libav is not found" OFF)
# Diver's experiments. Each is built in, and none does anything to a show until
# somebody picks it: a generator to add, an effect to add, a row that starts off.
# Turn one OFF here to build without it; a show that uses it still opens.
option(DECKBOY_EXPERIMENTAL_BEAT_LOOK_MORPH "Tiles menu: morph to a saved look over 4, 8 or 16 beats" ON)
option(DECKBOY_EXPERIMENTAL_REGION_MASKS "Region masks: the detector and matte behind the visual tracker" ON)
option(DECKBOY_EXPERIMENTAL_MUSICAL_BUS "Settings > Audio: the sound moves effect and generator controls" ON)
option(DECKBOY_EXPERIMENTAL_REGION_MASK_UI "Mask section: the visual tracker's rows (needs REGION_MASKS)" ON)
option(DECKBOY_EXPERIMENTAL_VOLUMETRIC_FIRESIDE "Generator: Volumetric Fireside" ON)
option(DECKBOY_EXPERIMENTAL_LIQUID_LIGHT "Generator: Liquid Light" ON)
option(DECKBOY_EXPERIMENTAL_LIQUID_GENERATORS "Generators: Ferrofluid, Ink Flow, Filament Trails and Endless Gates" ON)
option(DECKBOY_EXPERIMENTAL_FILAMENT_GPU "Filament Trails on the graphics card (needs LIQUID_GPU)" ON)
option(DECKBOY_EXPERIMENTAL_LIQUID_GPU "The liquid generators on the graphics card (needs LIQUID_GENERATORS)" ON)
option(DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL "Effect: tape physical" ON)
option(DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU "Tape physical on the graphics card (needs TAPE_PHYSICAL)" ON)
option(DECKBOY_EXPERIMENTAL_PROJECTION_CALIBRATION "Settings > Video: projection calibration on a simulated wall" ON)
option(DECKBOY_EXPERIMENTAL_RSMPS_STYLIZE_TESTS "Tests only: kuwahara and infinite zoom against their reference" ON)
option(DECKBOY_EXPERIMENTAL_STATIC_RENDER_BAKE "RENDER: draw a still image's effects once and reuse them" ON)
option(DECKBOY_EXPERIMENTAL_PICKUP_TUBE "Effect: pickup tube" ON)
option(DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU "Pickup tube on the graphics card (needs PICKUP_TUBE)" ON)
option(DECKBOY_EXPERIMENTAL_PICKUP_GPU_TESTS "Tests only: the pickup tube's history on the graphics card" ON)
option(DECKBOY_EXPERIMENTAL_RSMPS_GPU "Effects: kuwahara and infinite zoom" ON)
option(DECKBOY_EXPERIMENTAL_SHOT_BAKE_CACHE_TESTS "Tests only: the bake cache's life cycle" ON)
option(DECKBOY_EXPERIMENTAL_MCP_LOOK_APP "--mcp-look-stdio: a local assistant may read and propose effect looks" ON)

# Symbols for an MSVC Release build: the same optimised code, a .pdb beside the
# exe. CI turns it on so a test that hangs prints every thread's stack through
# cdb (tools/deckboy_harness.py). Never packaged: package_windows.ps1 copies
# the exe and the DLLs only.
option(DECKBOY_RELEASE_PDB "Write a .pdb for MSVC Release builds" OFF)
if(MSVC AND DECKBOY_RELEASE_PDB)
  add_compile_options("$<$<CONFIG:Release>:/Zi>" "$<$<CONFIG:Release>:/FS>")
  add_link_options("$<$<CONFIG:Release>:/DEBUG>" "$<$<CONFIG:Release>:/OPT:REF>" "$<$<CONFIG:Release>:/OPT:ICF>")
endif()
set(DECKBOY_INPROC_DECODE_ACTIVE OFF)
if(DECKBOY_INPROC_DECODE)
  find_path(DECKBOY_AVCODEC_INCLUDE_DIR NAMES libavcodec/avcodec.h)
  find_library(DECKBOY_AVCODEC_LIBRARY NAMES avcodec)
  find_library(DECKBOY_AVFORMAT_LIBRARY NAMES avformat)
  find_library(DECKBOY_AVUTIL_LIBRARY NAMES avutil)
  find_library(DECKBOY_AVFILTER_LIBRARY NAMES avfilter)
  find_library(DECKBOY_SWSCALE_LIBRARY NAMES swscale)
  find_library(DECKBOY_SWRESAMPLE_LIBRARY NAMES swresample)
  if(DECKBOY_AVCODEC_INCLUDE_DIR AND DECKBOY_AVCODEC_LIBRARY AND
     DECKBOY_AVFORMAT_LIBRARY AND DECKBOY_AVUTIL_LIBRARY AND
     DECKBOY_AVFILTER_LIBRARY AND DECKBOY_SWSCALE_LIBRARY AND
     DECKBOY_SWRESAMPLE_LIBRARY)
    set(DECKBOY_INPROC_DECODE_ACTIVE ON)
    message(STATUS "In-process libav decode enabled: ${DECKBOY_AVCODEC_LIBRARY}")
  else()
    if(DECKBOY_REQUIRE_INPROC_DECODE)
      message(FATAL_ERROR "DECKBOY_REQUIRE_INPROC_DECODE=ON but the FFmpeg dev libraries "
                          "(avcodec avformat avutil avfilter swscale swresample) were not found")
    endif()
    message(WARNING "DECKBOY_INPROC_DECODE=ON but FFmpeg dev libraries were not found; building with the ffmpeg CLI decode path only")
  endif()
endif()

# Pro Features Feature Gates
# ON by default: the SDK headers are vendored in native/extras/decklink-sdk, so
# there is nothing to download and no reason for a downloaded build to arrive
# unable to talk to a card. The runtime comes from Blackmagic's Desktop Video
# package, and a machine without it simply reports no devices.
option(ENABLE_DECKLINK "Build with Blackmagic DeckLink capture and playout" ON)
option(ENABLE_MIDI "Build with RtMidi cross-platform MIDI input" OFF)
option(ENABLE_SIPHON "Build with macOS Siphon interprocess texture sharing" OFF)
option(ENABLE_SPOUT "Build with Windows Spout interprocess texture sharing" OFF)
option(ENABLE_ASIO "Build with Steinberg ASIO low-latency audio (Windows)" ON)
option(ENABLE_CEF "Build with Chromium Embedded Framework browser cues" OFF)

option(ENABLE_VST3 "Host third-party VST3 audio plugins" ON)

# Ableton Link: join the tempo and bar phase of any other Link app on the LAN
# (Live, Traktor, Rekordbox, ...). Vendored in native/extras/link (GPLv2+,
# which a GPL-3 project may carry; Asio rides along, Boost licence). Header
# only, so there is nothing to find and nothing to fetch. Only
# native/platform/link_session.cpp includes it. With ENABLE_LINK=OFF that file
# compiles to a stub and the LINK toggle in the VJ bar says it is not built in.
option(ENABLE_LINK "Build with Ableton Link tempo sync" ON)

# -- VST3, for the operator's own plugins in a cue's audio chain -------------
#
# HEADERS ONLY, and vendored in native/extras/vst3-sdk. They are MIT, so a
# GPL-3 project may simply carry them -- note that this is the INTERFACES
# package, not the full VST3 SDK, which is the dual-licensed GPLv3-or-
# proprietary one and is neither needed nor included. VST2's SDK is licensed
# to no new host at all, which is why only this one is here. See
# native/platform/audio_plugin.hpp.
#
# A build with ENABLE_VST3=OFF still SCANS and still lists what the machine
# has -- it just says it cannot load them -- so an operator is never shown an
# empty list that reads as "you own none".
# THE HEADERS ARE VENDORED, so this cannot quietly find nothing.
#
# v0.99.370 was first published on all three platforms advertising VST3 plugin
# hosting with no plugin host in it: the runners had no SDK, this search was
# quiet by design, every job went green, and the binaries would have listed an
# operator's plugins and refused to load every one. It was deleted before
# anyone downloaded it.
#
# That is the same failure the NDI block above records ("every released package
# shipped without NDI while the build stayed green") and the same one the
# WEBVIEW2 comment in .github/workflows/build.yml records for browser cues.
# Three times is a pattern, and the pattern is: an optional dependency that is
# absent by accident looks exactly like one that is absent on purpose.
#
# So the answer is the one NDI and DeckLink already use -- vendor it, prefer an
# installed copy, and treat a miss as a broken checkout. Turn plugin hosting
# off deliberately with -DENABLE_VST3=OFF; there is no longer a way to lose it
# by accident.
if(ENABLE_VST3)
  find_path(VST3_INCLUDE_DIR
    NAMES pluginterfaces/base/funknown.h
    PATHS
      # An SDK installed on the machine wins, so a developer who keeps their
      # own (vcpkg, a manual install) builds against that.
      "$ENV{VST3_SDK_DIR}"
      # The vendored copy, last. MIT-licensed; see native/extras/vst3-sdk.
      "${CMAKE_CURRENT_SOURCE_DIR}/native/extras/vst3-sdk"
    PATH_SUFFIXES vst3sdk)
  if(NOT VST3_INCLUDE_DIR)
    message(FATAL_ERROR
      "VST3 headers not found. They should be vendored in "
      "native/extras/vst3-sdk/pluginterfaces; configure with "
      "-DENABLE_VST3=OFF to build without plugin hosting.")
  endif()
  message(STATUS "VST3 SDK: ${VST3_INCLUDE_DIR}")
endif()

###############################################################################
##                                                                           ##
##             T H E   S W I T C H ,   A N D   W H Y   I T   I S            ##
##                   L E F T   T U R N E D   O F F                          ##
##                                                                           ##
##  Here is the one rule we do not break, and we resent it properly.        ##
##                                                                           ##
##  Steinberg withdrew the VST2 SDK in 2018 and licenses it to nobody new.  ##
##  Its terms and the GPL will not share a room. The result is twenty       ##
##  years of working plugins stranded by paperwork, and we cannot fix that  ##
##  by pretending it is not there: a Deckboy release carrying VST2 is a     ##
##  Deckboy that cannot be released at all, and then nobody gets anything.  ##
##  So ENABLE_VST2 is OFF here, it stays OFF, and every binary this         ##
##  project publishes is built without it.                                  ##
##                                                                           ##
##  What we will not do is stand in your way. The host in                    ##
##  audio_plugin_vst2.inc is written from the API's shape and includes      ##
##  NONE of Steinberg's headers -- nothing of theirs is in this repo. Point ##
##  it at an SDK you hold a licence for and it builds:                      ##
##                                                                           ##
##    cmake -B build -DENABLE_VST2=ON -DVST2_SDK_DIR=/path/to/VST2_SDK      ##
##                                                                           ##
##  It refuses to configure without that path, on purpose. Your SDK, your   ##
##  build, your call -- and your name on it, which is the part that makes   ##
##  it legitimate rather than clever.                                       ##
##                                                                           ##
##  Nothing else changes. The scan, the chain slot, the parameter rows and  ##
##  the show format never cared what format a plugin was; VST2 is one more  ##
##  branch in openAudioPlugin. That is what the seam was for.               ##
##                                                                           ##
##  Flipping this for something you then publish as Deckboy is the single   ##
##  move that makes it everybody's problem. Don't be that pirate.           ##
##                                                                           ##
###############################################################################
option(ENABLE_VST2 "Host VST2 plugins. OFF, and off in every shipped build: \
the VST2 SDK is not licensed to new hosts. Requires VST2_SDK_DIR pointing at \
an SDK you hold a licence for." OFF)
set(VST2_SDK_DIR "" CACHE PATH "Your own VST2 SDK, for ENABLE_VST2 builds")

if(ENABLE_VST2)
  find_path(VST2_INCLUDE_DIR
    NAMES pluginterfaces/vst2.x/aeffect.h public.sdk/source/vst2.x/aeffect.h aeffect.h
    HINTS ${VST2_SDK_DIR}
    NO_DEFAULT_PATH)
  if(VST2_INCLUDE_DIR)
    # LOUD, every configure. A switch like this must never be something a
    # build turns on quietly and somebody notices later.
    message(WARNING
      "=========================================================\n"
      "  VST2 HOSTING IS ON. Welcome aboard.\n"
      "  SDK: ${VST2_INCLUDE_DIR}\n"
      "  This is not a configuration Deckboy ships, so this\n"
      "  binary is yours -- your SDK licence, your build, your\n"
      "  name on it. Do not hand it out as a Deckboy release.\n"
      "=========================================================")
  else()
    message(FATAL_ERROR
      "ENABLE_VST2=ON but no VST2 SDK was found. Set VST2_SDK_DIR to your own "
      "copy. Deckboy does not ship one and cannot obtain one for you.")
  endif()
endif()



# ── zlib, for reading the notes out of a .pptx ──────────────────────────────
#
# A PowerPoint file is a ZIP, and the speaker notes are XML inside it -- which
# makes them the only per-slide notes that are properly machine-readable
# without a PDF parser. Google Slides exports .pptx too, so a team that works
# in Slides and exports a PDF for the fonts can drop the .pptx beside it and
# keep their notes.
#
# OPTIONAL, and quietly so: zlib is present on macOS and Linux as a matter of
# course and comes from vcpkg on Windows, but a build without it simply loses
# .pptx notes. The sidecar route keeps working either way, so nothing an
# operator relies on disappears.
find_package(ZLIB QUIET)
if(ZLIB_FOUND)
  message(STATUS "zlib found: .pptx speaker notes will be read")
else()
  message(STATUS "zlib not found: .pptx notes disabled (sidecar notes still work)")
endif()
option(ENABLE_WEBVIEW "Build with native WebView APIs (macOS WKWebView, Windows WebView2)" OFF)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated")
# Generate version header at build time so editing VERSION triggers a rebuild
# without needing to re-run cmake configure.
set(GENERATED_VERSION_HPP "${CMAKE_CURRENT_BINARY_DIR}/generated/deckboy_version.hpp")
add_custom_command(
  OUTPUT "${GENERATED_VERSION_HPP}"
  COMMAND "${CMAKE_COMMAND}"
    "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
    "-DOUTPUT_FILE=${GENERATED_VERSION_HPP}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/generate_version.cmake"
  DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/VERSION"
    "${CMAKE_CURRENT_SOURCE_DIR}/native/core/version.hpp.in"
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/generate_version.cmake"
  COMMENT "Generating deckboy_version.hpp from VERSION"
  VERBATIM
)
add_custom_target(deckboy_generate_version DEPENDS "${GENERATED_VERSION_HPP}")

# DeckLink SDK (Blackmagic DeckLink SDK 16.x)
#
# The SDK ships platform-specific headers:
#   Windows: .idl files → compiled by MIDL → DeckLinkAPI_h.h + DeckLinkAPI_i.c
#   Linux:   .h files + DeckLinkAPIDispatch.cpp (dynamic loader stub)
#   macOS:   .h files + DeckLinkAPIDispatch.cpp (dynamic loader stub)
#
# Set DECKLINK_SDK_DIR (cmake var or env) to the SDK root, e.g.:
#   -DDECKLINK_SDK_DIR="G:/Blackmagic_DeckLink_SDK_16.0/Blackmagic DeckLink SDK 16.0"
#
if(ENABLE_DECKLINK)
  # Resolve SDK root from cmake variable, then environment variable
  if(NOT DECKLINK_SDK_DIR)
    set(DECKLINK_SDK_DIR "$ENV{DECKLINK_SDK_DIR}")
  endif()
  # Also accept the older env var name
  if(NOT DECKLINK_SDK_DIR)
    set(DECKLINK_SDK_DIR "$ENV{DECKLINK_SDK}")
  endif()

  # The vendored headers, used unless something else was named explicitly.
  if(NOT DECKLINK_SDK_DIR)
    set(DECKLINK_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/native/extras/decklink-sdk")
  endif()

  if(WIN32)
    # Windows SDK uses .idl files in Win/include/
    find_path(DECKLINK_IDL_DIR
      NAMES DeckLinkAPI.idl
      PATHS
        "${DECKLINK_SDK_DIR}/Win/include"
        "$ENV{DECKLINK_SDK}/Win/include"
      NO_DEFAULT_PATH
    )
    if(NOT DECKLINK_IDL_DIR)
      # Also try auto-discovery under common install paths
      find_path(DECKLINK_IDL_DIR
        NAMES DeckLinkAPI.idl
        PATHS
          "C:/Program Files/Blackmagic Design/DeckLink SDK/Win/include"
          "C:/Blackmagic DeckLink SDK/Win/include"
      )
    endif()
    if(NOT DECKLINK_IDL_DIR)
      message(FATAL_ERROR "DeckLink SDK not found (Windows). Set DECKLINK_SDK_DIR to the SDK root (containing Win/include/DeckLinkAPI.idl)")
    endif()
    message(STATUS "DeckLink support enabled (Windows IDL): ${DECKLINK_IDL_DIR}")
  else()
    # Linux / macOS SDK uses .h files directly
    if(APPLE)
      set(_DECKLINK_PLATFORM_SUBDIR "Mac")
    else()
      set(_DECKLINK_PLATFORM_SUBDIR "Linux")
    endif()
    find_path(DECKLINK_INCLUDE_DIR
      NAMES DeckLinkAPI.h
      PATHS
        "${DECKLINK_SDK_DIR}/${_DECKLINK_PLATFORM_SUBDIR}/include"
        "$ENV{DECKLINK_SDK}/${_DECKLINK_PLATFORM_SUBDIR}/include"
        "$ENV{DECKLINK_SDK}/include"
        "/opt/Blackmagic DeckLink SDK/${_DECKLINK_PLATFORM_SUBDIR}/include"
        "/usr/local/include"
        "/usr/include"
    )
    if(NOT DECKLINK_INCLUDE_DIR)
      message(FATAL_ERROR "DeckLink SDK not found. Set DECKLINK_SDK_DIR to the SDK root or disable ENABLE_DECKLINK")
    endif()
    # Verify dispatch source exists
    if(NOT EXISTS "${DECKLINK_INCLUDE_DIR}/DeckLinkAPIDispatch.cpp")
      message(FATAL_ERROR "DeckLinkAPIDispatch.cpp not found in ${DECKLINK_INCLUDE_DIR}")
    endif()
    message(STATUS "DeckLink support enabled: ${DECKLINK_INCLUDE_DIR}")
  endif()
endif()

# RtMidi — auto-detect from vcpkg, then fallback to pkg-config / manual paths
find_package(rtmidi CONFIG QUIET)
if(rtmidi_FOUND AND NOT ENABLE_MIDI)
  set(ENABLE_MIDI ON CACHE BOOL "Build with RtMidi cross-platform MIDI input" FORCE)
  message(STATUS "RtMidi auto-detected from vcpkg, enabling MIDI support")
endif()

if(ENABLE_MIDI)
  if(NOT rtmidi_FOUND AND PkgConfig_FOUND)
    pkg_check_modules(RTMIDI rtmidi QUIET)
  endif()

  if(NOT rtmidi_FOUND AND NOT RTMIDI_FOUND)
    find_path(RTMIDI_INCLUDE_DIR
      NAMES RtMidi.h
      PATHS
        "$ENV{RTMIDI_SDK}/include"
        "/usr/local/include"
        "/usr/include"
    )
    find_library(RTMIDI_LIBRARY
      NAMES rtmidi
      PATHS
        "$ENV{RTMIDI_SDK}/lib"
        "/usr/local/lib"
        "/usr/lib"
    )
  endif()

  if(rtmidi_FOUND OR RTMIDI_FOUND OR (RTMIDI_INCLUDE_DIR AND RTMIDI_LIBRARY))
    if(rtmidi_FOUND)
      message(STATUS "RtMidi support enabled (vcpkg)")
    elseif(RTMIDI_FOUND)
      message(STATUS "RtMidi support enabled (pkg-config)")
    else()
      message(STATUS "RtMidi support enabled: ${RTMIDI_LIBRARY}")
    endif()
  else()
    message(STATUS "RtMidi SDK not found, using stub implementation (no actual MIDI input)")
  endif()
else()
  message(STATUS "RtMidi support disabled (ENABLE_MIDI=OFF)")
endif()

# Syphon (macOS). NOTE: the framework is "Syphon" (with a y); the earlier
# scaffolding searched for "Siphon" and so could never have found it. The build
# OPTION keeps the historical ENABLE_SIPHON spelling for compatibility.
if(ENABLE_SIPHON AND APPLE)
  find_library(SYPHON_FRAMEWORK Syphon)
  if(NOT SYPHON_FRAMEWORK)
    message(FATAL_ERROR "Syphon.framework not found. Build it from "
      "github.com/Syphon/Syphon-Framework and install it where find_library can "
      "see it, or disable ENABLE_SIPHON. See docs/SYPHON_PLAN.md.")
  endif()
  message(STATUS "Syphon support enabled: ${SYPHON_FRAMEWORK}")
endif()

# Spout (Windows) — auto-detect from vcpkg or manual SDK path
if(WIN32)
  find_package(Spout2 CONFIG QUIET)
  if(Spout2_FOUND)
    set(ENABLE_SPOUT ON)
    message(STATUS "Spout support auto-detected and enabled (vcpkg)")
  elseif(ENABLE_SPOUT)
    find_path(SPOUT_INCLUDE_DIR
      NAMES SpoutLibrary.h
      PATHS
        "$ENV{SPOUT_SDK}/include"
        "C:/Spout/include"
    )
    if(NOT SPOUT_INCLUDE_DIR)
      message(FATAL_ERROR "Spout SDK not found on Windows. Disable ENABLE_SPOUT or set SPOUT_SDK env var")
    endif()
    message(STATUS "Spout support enabled (manual SDK)")
  endif()
endif()

# CEF (Chromium Embedded Framework)
if(ENABLE_CEF)
  # Headers alone are NOT enough to claim CEF support. The previous version of
  # this block located cef_api_hash.h, defined DECKBOY_HAS_CEF, and stopped —
  # so a build with -DENABLE_CEF=ON advertised CEF in the About dialog while
  # browser cues still went through Xvfb. Require the library too, and the
  # wrapper static lib that every real CEF app links.
  find_path(CEF_INCLUDE_DIR
    NAMES cef_api_hash.h
    PATHS
      "$ENV{CEF_SDK}/include"
      "/opt/cef/include"
      "/opt/cef"
    PATH_SUFFIXES include
  )
  find_library(CEF_LIBRARY
    NAMES cef libcef
    PATHS
      "$ENV{CEF_SDK}/Release"
      "$ENV{CEF_SDK}/lib"
      "/opt/cef/Release"
  )
  find_library(CEF_DLL_WRAPPER
    NAMES cef_dll_wrapper libcef_dll_wrapper
    PATHS
      "$ENV{CEF_SDK}/libcef_dll_wrapper"
      "$ENV{CEF_SDK}/build/libcef_dll_wrapper/Release"
      "$ENV{CEF_SDK}/Release"
      "/opt/cef/libcef_dll_wrapper"
  )
  if(NOT CEF_INCLUDE_DIR OR NOT CEF_LIBRARY OR NOT CEF_DLL_WRAPPER)
    message(FATAL_ERROR
      "ENABLE_CEF=ON but a complete CEF SDK was not found.\n"
      "  headers     : ${CEF_INCLUDE_DIR}\n"
      "  libcef      : ${CEF_LIBRARY}\n"
      "  dll_wrapper : ${CEF_DLL_WRAPPER}\n"
      "Set CEF_SDK to a CEF binary distribution whose libcef_dll_wrapper has "
      "been built, or disable ENABLE_CEF. See docs/BROWSER_CEF_PLAN.md.")
  endif()
  message(STATUS "CEF support enabled: ${CEF_LIBRARY}")
endif()

# WebView (macOS/Windows native)
if(ENABLE_WEBVIEW AND NOT APPLE AND NOT WIN32)
  message(FATAL_ERROR "ENABLE_WEBVIEW is only supported on macOS and Windows")
endif()

add_executable(deckboy-native
  native/main.cpp
  native/core/show_file.cpp
  native/core/paths.cpp
  native/core/i18n.cpp
  native/core/utils.cpp
  native/core/subprocess.cpp
  native/core/media_probe.cpp
  native/core/watch_folder.cpp
  native/core/media_encode_run.cpp
  native/core/bidi.cpp
  native/core/scopes.cpp
  native/engine/media_engine.cpp
  native/platform/browser.cpp
  native/platform/pdf_import.cpp
  native/platform/capture_backend.cpp
  native/platform/audio_plugin.cpp
  native/platform/integration_backend.cpp
  native/platform/output_backend.cpp
  # Mirrored-vs-extended detection: OS display APIs only (DisplayConfig,
  # CoreGraphics, XRandR loaded at runtime), so no new dependency anywhere.
  native/platform/display_topology.cpp
  # Notices a drawing call that never comes back (a hung graphics driver).
  native/platform/draw_watch.cpp
  # Pick a colour from anywhere on screen. Windows and Linux (libX11 and
  # libdbus opened at run time); the Mac's half is screen_colour_mac.mm.
  native/platform/screen_colour.cpp
  # The computer's own speech voices, rendered to samples for the spoken
  # countdown: SAPI, AVSpeechSynthesizer, espeak-ng (platform/system_voice.hpp).
  native/platform/system_voice.cpp
  # ST 2110-20 sender: plain sockets only, no SDK, so it compiles unconditionally
  # on every platform (same reasoning as decklink.cpp above — a feature-guarded
  # translation unit whose symbols are referenced unguarded breaks the link).
  native/platform/st2110_output.cpp
  # HAP frame decoding: container parse + a vendored Snappy decompressor, no
  # SDK and no new dependency, so it compiles unconditionally like the two
  # above. Snappy is vendored rather than linked because decompression is a
  # small frozen format and a per-platform dep is exactly what kept this CI
  # red for months.
  native/engine/hap_decoder.cpp
  native/engine/scratch_deck.cpp
  native/engine/record_input.cpp
  # Always compiled: the recording readback is a RENDERER concern, and
  # living in libav_decoder.cpp meant a build with in-process decode off
  # did not have it at all.
  native/engine/gpu_readback.cpp
  # The scopes' analysis as a compute shader (D3D11; stubs elsewhere).
  native/engine/gpu_scopes.cpp
  # Picture effects as compute shaders (D3D11 and SDL_GPU); the CPU effects
  # stay the reference and the fallback.
  native/engine/gpu_effects.cpp
  native/engine/hdr_effects_check.cpp
  native/engine/deep_effects.cpp
  # Shaders as a source (ISF): the header parser and the GLSL wrapper always
  # compile; the compiler half (glslang + SPIRV-Cross) is behind DECKBOY_ISF.
  native/engine/isf.cpp
  native/engine/isf_bundle_assets.cpp
  # Always compiled; the libav half is guarded inside, so a build without
  # in-process decode gets stubs rather than a link error.
  native/engine/motion_field.cpp
  # PTPv2 slave for ST 2059 media-clock alignment. Plain sockets, no SDK.
  native/platform/ptp_client.cpp
  # Ableton Link (header-only, vendored). Always compiled: a build with
  # ENABLE_LINK=OFF gets a stub, so the app code needs no #ifdef of its own.
  native/platform/link_session.cpp
  # NMOS IS-04/IS-05 node: HTTP server + registration client for the 2110
  # senders. Plain sockets and a hand-rolled JSON reader, no SDK, so this also
  # compiles unconditionally.
  native/platform/nmc_sync.cpp
  native/platform/nmos_node.cpp
  native/platform/nmos_mdns.cpp
  native/extras/vat/vat.cpp
  native/extras/kiln/kiln.cpp
  native/extras/nook/nook.cpp
  native/extras/tide/tide.cpp
  native/extras/plinth/plinth.cpp
  native/extras/upstream/qrcodegen/qrcodegen.cpp
  native/render/primitives.cpp
  native/render/text_renderer.cpp
  native/render/text_shaper.cpp
  native/render/font_fallbacks.cpp
  native/render/waveform_renderer.cpp
  native/render/output_renderer.cpp
)
if(DECKBOY_EXPERIMENTAL_BEAT_LOOK_MORPH)
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_EXPERIMENTAL_BEAT_LOOK_MORPH=1)
endif()
if(DECKBOY_EXPERIMENTAL_MUSICAL_BUS)
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_EXPERIMENTAL_MUSICAL_BUS=1)
endif()
if(DECKBOY_EXPERIMENTAL_MCP_LOOK_APP)
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_EXPERIMENTAL_MCP_LOOK_APP=1)
endif()


if(DECKBOY_EXPERIMENTAL_REGION_MASKS)
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_EXPERIMENTAL_REGION_MASKS=1)
  if(DECKBOY_EXPERIMENTAL_REGION_MASK_UI)
    target_compile_definitions(deckboy-native PRIVATE DECKBOY_EXPERIMENTAL_REGION_MASK_UI=1)
  endif()
endif()
if(DECKBOY_EXPERIMENTAL_REGION_MASK_UI AND NOT DECKBOY_EXPERIMENTAL_REGION_MASKS)
  message(FATAL_ERROR "Experimental visual region UI requires DECKBOY_EXPERIMENTAL_REGION_MASKS")
endif()
if(DECKBOY_EXPERIMENTAL_STATIC_RENDER_BAKE)
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_EXPERIMENTAL_STATIC_RENDER_BAKE=1)
endif()
if(DECKBOY_EXPERIMENTAL_PICKUP_TUBE)
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_EXPERIMENTAL_PICKUP_TUBE=1)
endif()
if(DECKBOY_EXPERIMENTAL_PROJECTION_CALIBRATION)
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_EXPERIMENTAL_PROJECTION_CALIBRATION=1)
endif()
if(DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL)
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL=1)
endif()
if(DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU)
  if(NOT DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL)
    message(FATAL_ERROR "Tape Physical GPU requires its native CPU reference")
  endif()
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/build_tape_physical_shaders.py" --check
    RESULT_VARIABLE tape_pack_status)
  if(NOT tape_pack_status EQUAL 0)
    message(FATAL_ERROR "Tape Physical GPU needs its separately generated native DXC pack.")
  endif()
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU=1)
endif()
if(DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU)
  if(NOT DECKBOY_EXPERIMENTAL_PICKUP_TUBE)
    message(FATAL_ERROR "Pickup Tube GPU family requires its independent CPU reference flag")
  endif()
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/build_pickup_gpu_shaders.py" --check RESULT_VARIABLE pickup_pack_status)
  if(NOT pickup_pack_status EQUAL 0)
    message(FATAL_ERROR "Pickup Tube needs its verified separate native shader pack")
  endif()
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU=1)
endif()
set_target_properties(deckboy-native PROPERTIES OUTPUT_NAME "Deckboy")
if(DECKBOY_EXPERIMENTAL_LIQUID_LIGHT OR DECKBOY_EXPERIMENTAL_LIQUID_GENERATORS)
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_EXPERIMENTAL_LIQUID_LIGHT=1)
endif()
if(DECKBOY_EXPERIMENTAL_LIQUID_GENERATORS)
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_EXPERIMENTAL_LIQUID_GENERATORS=1)
endif()
if(DECKBOY_EXPERIMENTAL_LIQUID_GPU)
  if(NOT DECKBOY_EXPERIMENTAL_LIQUID_GENERATORS)
    message(FATAL_ERROR "Liquid GPU needs the experimental five-generator source family")
  endif()
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/build_liquid_source_shaders.py" --check RESULT_VARIABLE liquid_pack_status)
  if(NOT liquid_pack_status EQUAL 0)
    message(FATAL_ERROR "Liquid GPU requires exact separate native shader pack")
  endif()
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_EXPERIMENTAL_LIQUID_GPU=1)
endif()
if(DECKBOY_EXPERIMENTAL_FILAMENT_GPU)
  if(NOT DECKBOY_EXPERIMENTAL_LIQUID_GPU)
    message(FATAL_ERROR "Filament GPU depends on the bounded liquid source GPU backend")
  endif()
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/build_filament_source_shaders.py" --check RESULT_VARIABLE filament_pack_status)
  if(NOT filament_pack_status EQUAL 0)
    message(FATAL_ERROR "Filament GPU requires exact separate native shader pack")
  endif()
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_EXPERIMENTAL_FILAMENT_GPU=1)
endif()
if(DECKBOY_EXPERIMENTAL_VOLUMETRIC_FIRESIDE)
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_EXPERIMENTAL_VOLUMETRIC_FIRESIDE=1)
endif()
if(DECKBOY_EXPERIMENTAL_RSMPS_GPU)
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/build_rsmps_shaders.py" --check
    RESULT_VARIABLE rsmps_pack_status)
  if(NOT rsmps_pack_status EQUAL 0)
    message(FATAL_ERROR "Experimental RSMPS GPU needs its separately generated native DXC pack.")
  endif()
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_EXPERIMENTAL_RSMPS=1 DECKBOY_EXPERIMENTAL_RSMPS_GPU=1 DECKBOY_EXPERIMENTAL_RSMPS_CPU_FILE=1)
endif()


# A build's own extras, when it has any (see native/core/private_extras.hpp).
# The folder is not in the public repository; without it nothing changes. It
# adds its sources to deckboy-native with target_sources().
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/private-extras/CMakeLists.txt")
  include("${CMAKE_CURRENT_SOURCE_DIR}/private-extras/CMakeLists.txt")
endif()

# macOS screen capture helper. avfoundation screen capture is gone on current
# macOS, so window/screen cues run this small ScreenCaptureKit binary, which
# writes raw RGBA frames to stdout exactly like ffmpeg does. Built for every
# macOS build (no feature flag) so the bundle always ships it. @available guards
# the 12.3+ symbols, so the deployment target stays at the app's minimum.
if(APPLE)
  # ARC, EXPLICITLY.
  #
  # clang does NOT enable ARC by default, and every .mm file here is written
  # for it -- no retain, no release, strong properties, and __block object
  # pointers that only hold a reference under ARC. Built without it,
  # sckcapture.mm's `__block SCDisplay* chosen` does not retain what the
  # completion handler assigns, so the display is gone by the time the filter
  # is built: a segfault in -[SCContentFilter initWithDisplay:excludingWindows:],
  # which macOS shows the operator as "Deckboy quit unexpectedly".
  #
  # This hid for a long time because building a helper by hand to test it
  # means passing -fobjc-arc on the command line, so the hand-built one worked
  # and only the packaged build crashed.
  add_executable(deckboy-sckcapture native/platform/sckcapture.mm)
  target_compile_options(deckboy-sckcapture PRIVATE -fobjc-arc)
  set_target_properties(deckboy-sckcapture PROPERTIES OUTPUT_NAME "deckboy-sckcapture")
  target_link_libraries(deckboy-sckcapture PRIVATE
    # AppKit for NSApplicationLoad: ScreenCaptureKit aborts a process with no
    # window-server connection (CGS_REQUIRE_INIT), and connecting is AppKit's
    # job. Building this helper by hand with -framework AppKit is what hid the
    # missing link line here.
    "-framework AppKit"
    # WEAK: ScreenCaptureKit is macOS 12.3+, and the Intel build runs on
    # 10.13. The app never starts this helper below 12.3
    # (capture_backend.cpp), and the helper checks again itself.
    "-weak_framework ScreenCaptureKit"
    "-framework CoreMedia"
    "-framework CoreVideo"
    "-framework CoreGraphics"
    "-framework Foundation")
  # Deckboy depends on the helper existing next to it, so build it alongside.
  add_dependencies(deckboy-native deckboy-sckcapture)

  # The browser cue backend. A WKWebView in a parked NSWindow, captured through
  # the sckcapture helper above as an ordinary "window:<id>" source -- so the
  # browser cue reuses the whole macOS capture path rather than growing a
  # second one.
  add_executable(deckboy-webview native/platform/webview_macos.mm)
  target_compile_options(deckboy-webview PRIVATE -fobjc-arc)
  set_target_properties(deckboy-webview PROPERTIES OUTPUT_NAME "deckboy-webview")
  target_link_libraries(deckboy-webview PRIVATE
    "-framework Cocoa"
    "-framework WebKit"
    "-framework Foundation")
  add_dependencies(deckboy-native deckboy-webview)

  # The main app's window picker (listCaptureWindows in capture_backend.cpp)
  # enumerates on-screen windows via CoreGraphics/CoreFoundation, so the app
  # itself must link them (the helper's own link line above is separate).
  target_link_libraries(deckboy-native PRIVATE
    "-framework CoreGraphics"
    "-framework CoreFoundation")
endif()

# ── Steinberg ASIO ───────────────────────────────────────────────────────────
# The vendored SDK subset is used under the GPL v3 half of its DUAL licence,
# which is compatible with Deckboy's own GPL-3.0-or-later. See
# native/third_party/asio/README.md before assuming otherwise -- the common
# advice that ASIO cannot ship in a GPL program describes older SDK releases.
#
# ON by default because there is no licence obstacle and no external dependency
# to install: the driver itself is supplied by the user's audio interface, and
# its absence is a runtime condition rather than a build one.
#
# asio_audio.cpp is compiled EVERYWHERE. It carries a full set of stubs under
# `#if !defined(DECKBOY_HAS_ASIO)` -- "built without ASIO support" -- and the
# app calls AsioOutput unconditionally. Adding the file only inside this Windows
# branch meant macOS and Linux linked against declarations with no definitions
# and failed at link, which is how ASIO broke both of those builds outright.
target_sources(deckboy-native PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/native/platform/asio_audio.cpp")

if(WIN32 AND ENABLE_ASIO)
  set(DECKBOY_ASIO_DIR "${CMAKE_CURRENT_SOURCE_DIR}/native/third_party/asio")
  if(EXISTS "${DECKBOY_ASIO_DIR}/asio.h")
    target_sources(deckboy-native PRIVATE
      "${DECKBOY_ASIO_DIR}/asio.cpp"
      "${DECKBOY_ASIO_DIR}/asiodrivers.cpp"
      "${DECKBOY_ASIO_DIR}/asiolist.cpp")
    target_include_directories(deckboy-native PRIVATE "${DECKBOY_ASIO_DIR}")
    target_compile_definitions(deckboy-native PRIVATE DECKBOY_HAS_ASIO=1)
    # The SDK predates modern warning levels and is not ours to clean up.
    if(MSVC)
      set_source_files_properties(
        "${DECKBOY_ASIO_DIR}/asio.cpp"
        "${DECKBOY_ASIO_DIR}/asiodrivers.cpp"
        "${DECKBOY_ASIO_DIR}/asiolist.cpp"
        # /FI force-includes: the SDK sources use the COM `interface` macro
        # and IUnknown without including the headers that define them, relying
        # on the host project having done so first. Forcing them per-TU is
        # cleaner than editing vendored code we will re-extract on update.
        PROPERTIES COMPILE_FLAGS "/w /FIwindows.h /FIobjbase.h")
    endif()
    message(STATUS "ASIO: enabled (vendored SDK 2.3.4, GPLv3 option)")
  else()
    message(STATUS "ASIO: SDK sources missing, skipping")
  endif()
endif()

# Export dynamic symbols on POSIX so the crash handler's backtrace resolves to
# function names. Without this, backtrace_symbols_fd can only print
# "Deckboy(+0x4b83b)" for our own frames — the crash log tells you a crash
# happened and nothing about where, which is most of its value gone. Verified
# on Linux: the difference between an offset and `App::renderOutputWindow`.
# Costs a slightly larger dynamic symbol table and nothing else.
if(NOT MSVC)
  set_target_properties(deckboy-native PROPERTIES ENABLE_EXPORTS ON)
  target_link_options(deckboy-native PRIVATE -rdynamic)
endif()
add_dependencies(deckboy-native deckboy_generate_version)
# Slide-deck import renders PDF pages through CoreGraphics and writes them
# with ImageIO. Not behind a feature flag, because importing a deck is not
# optional -- and CI caught this the hard way: the code compiled and only the
# LINK failed, on the one platform that could not be built locally.
# CoreVideo is here for the VideoToolbox zero-copy path: the decoder asks a
# frame's CVPixelBuffer what format it is before wrapping it as a texture. Same
# shape of mistake as the line above, caught the same way -- the header is
# included, every translation unit compiles, and only the link fails.
if(APPLE)
  deckboy_target_link_frameworks(deckboy-native
    CoreGraphics ImageIO CoreFoundation CoreVideo Cocoa)
  # A full-screen output stays over the menu bar when focus moves elsewhere
  # (platform/mac_output_level.hpp). Written for ARC like the helpers above.
  target_sources(deckboy-native PRIVATE native/platform/mac_output_level.mm)
  set_source_files_properties(native/platform/mac_output_level.mm
    PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
  # The screen's vblank paces the loop, because Metal's vsync does not
  # (platform/mac_vblank.hpp). CoreVideo is linked above.
  target_sources(deckboy-native PRIVATE native/platform/mac_vblank.mm)
  set_source_files_properties(native/platform/mac_vblank.mm
    PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
  # Which output the Mac's sound goes to, asked of CoreAudio because SDL can
  # miss the change (platform/mac_audio_default.hpp). SDL's own link to
  # CoreAudio does not cover the app's calls; only the link step would say so.
  target_sources(deckboy-native PRIVATE native/platform/mac_audio_default.cpp)
  # Pick from screen: NSColorSampler (platform/screen_colour.hpp).
  target_sources(deckboy-native PRIVATE native/platform/screen_colour_mac.mm)
  set_source_files_properties(native/platform/screen_colour_mac.mm
    PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
  target_sources(deckboy-native PRIVATE native/platform/system_voice_mac.mm)
  set_source_files_properties(native/platform/system_voice_mac.mm
    PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
  deckboy_target_link_frameworks(deckboy-native CoreAudio AVFoundation)
endif()

if(WIN32)
  # WindowsApp.lib is the WinRT entry point. It is here for Windows.Data.Pdf,
  # which renders imported slide decks -- the same engine Edge uses, so a PDF
  # needs no bundled rasteriser and no third-party licence.
  target_link_libraries(deckboy-native PRIVATE windowsapp sapi ole32)
  set_target_properties(deckboy-native PROPERTIES WIN32_EXECUTABLE TRUE)
  # 16 MB main-thread stack, like the 8 MB macOS and Linux give by default.
  # Windows' 1 MB held about five nested remote commands (~195 KB each), so a
  # nested script or a dashboard loop overflowed it before any depth limit
  # could answer (audit 2026-10-19, F2).
  if(MSVC)
    target_link_options(deckboy-native PRIVATE /STACK:16777216)
  endif()

  # EVERY runtime DLL the binary actually imports, put beside it.
  #
  # vcpkg deploys the DLLs of the packages it resolved through CONFIG targets,
  # which covered SDL3, freetype and the rest -- and silently did not cover
  # RtMidi, which is found through pkg-config on some paths. So a feature build
  # produced a Deckboy.exe with no rtmidi.dll next to it, the packager copied
  # "every .dll CMake placed here" and got a set with a hole in it, and the
  # zipped build would not START on any machine that did not already have
  # RtMidi installed. It ran fine on the machine that built it, which is the
  # worst possible way for this to behave.
  #
  # TARGET_RUNTIME_DLLS asks the linker what was actually imported instead of
  # maintaining a list by hand, so the next optional dependency cannot repeat
  # it. CMake 3.21+; the project floor is 3.20, so it is guarded rather than
  # made a new requirement.
  if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.21)
    add_custom_command(TARGET deckboy-native POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
              "$<TARGET_RUNTIME_DLLS:deckboy-native>"
              "$<TARGET_FILE_DIR:deckboy-native>"
      COMMAND_EXPAND_LISTS
      VERBATIM)
  endif()

  # Embed the application icon as resource IDI_DECKBOY_APP_ICON. This drives the
  # Explorer/Alt-Tab/taskbar-pin icon AND is loaded at runtime by
  # applyDeckboyWindowIcon() (WM_SETICON) for the live window/taskbar icon.
  # UTF-8 as the process code page, so a path named in any script imports
  # (art/windows/deckboy.manifest says why). MSVC merges it with its own.
  target_sources(deckboy-native PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/art/windows/deckboy.manifest")
  set(DECKBOY_APP_ICON "${CMAKE_CURRENT_SOURCE_DIR}/art/windows/icons/deckboy_app.ico")
  if(EXISTS "${DECKBOY_APP_ICON}")
    file(TO_NATIVE_PATH "${DECKBOY_APP_ICON}" _deckboy_icon_native)
    string(REPLACE "\\" "\\\\" DECKBOY_APP_ICON_RC_PATH "${_deckboy_icon_native}")
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/art/windows/deckboy.rc.in"
                   "${CMAKE_CURRENT_BINARY_DIR}/deckboy.rc" @ONLY)
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/deckboy.rc"
      PROPERTIES OBJECT_DEPENDS "${DECKBOY_APP_ICON}")
    target_sources(deckboy-native PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/deckboy.rc")
  else()
    message(WARNING "Deckboy app icon not found at ${DECKBOY_APP_ICON}; exe will use the default icon.")
  endif()
endif()

# Platform modules (conditional)

# midi.cpp compiles unconditionally, for exactly the reason decklink.cpp does
# below. It already carries a full stub set behind !DECKBOY_HAS_MIDI --
# listDevices returns {}, open returns false, send returns false -- and MIDI
# CUES call MidiOutput and the message encoder without feature guards. Built
# only when ENABLE_MIDI was on, every ENABLE_MIDI=OFF configuration failed at
# LINK on all three platforms, which is precisely what CI's "none" job caught
# and the Windows dev build (MIDI on) never could.
target_sources(deckboy-native PRIVATE native/platform/midi.cpp)

# decklink.cpp compiles unconditionally: it already carries a full stub
# implementation behind !DECKBOY_HAS_DECKLINK (listDevices returns {}, init
# reports unavailable). The UI calls DeckLinkOutput::listDevices() and the
# mode helpers without feature guards, so excluding the whole translation unit
# left those symbols undefined and broke every build with ENABLE_DECKLINK=OFF
# at link time. That never showed up locally because the Windows dev build
# has DeckLink enabled.
target_sources(deckboy-native PRIVATE native/platform/decklink.cpp)
target_sources(deckboy-native PRIVATE native/platform/ndi_input.cpp)
# ALWAYS COMPILED, like every other platform file here: the whole body is
# behind DECKBOY_HAS_SPOUT and collapses to stubs without it, and callers ask
# SpoutInput::available() unconditionally. Gating the SOURCE on ENABLE_SPOUT
# instead left those callers with nothing to link against and broke all three
# platforms at once -- including Windows, in the configuration without Spout.
target_sources(deckboy-native PRIVATE native/platform/spout_input.cpp)
# The GL context Spout receive needs -- see spout_input.hpp. Only when it is
# actually built with Spout; nothing else in Deckboy uses OpenGL.
if(ENABLE_SPOUT)
  target_link_libraries(deckboy-native PRIVATE opengl32)
endif()

if(ENABLE_DECKLINK)
  if(WIN32)
    # On Windows, compile the IDL with MIDL to generate DeckLinkAPI_h.h and
    # DeckLinkAPI_i.c in the build directory, then compile the _i.c file.
    set(DECKLINK_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/decklink_generated")
    file(MAKE_DIRECTORY "${DECKLINK_GENERATED_DIR}")
    add_custom_command(
      OUTPUT
        "${DECKLINK_GENERATED_DIR}/DeckLinkAPI_h.h"
        "${DECKLINK_GENERATED_DIR}/DeckLinkAPI_i.c"
      COMMAND midl
        /h "DeckLinkAPI_h.h"
        /iid "DeckLinkAPI_i.c"
        /proxy "DeckLinkAPI_p.c"
        /tlb "DeckLinkAPI.tlb"
        /out "${DECKLINK_GENERATED_DIR}"
        "${DECKLINK_IDL_DIR}/DeckLinkAPI.idl"
      DEPENDS "${DECKLINK_IDL_DIR}/DeckLinkAPI.idl"
      COMMENT "Compiling DeckLink IDL (MIDL)"
      VERBATIM
    )
    add_custom_target(deckboy_decklink_idl DEPENDS
      "${DECKLINK_GENERATED_DIR}/DeckLinkAPI_h.h"
      "${DECKLINK_GENERATED_DIR}/DeckLinkAPI_i.c"
    )
    add_dependencies(deckboy-native deckboy_decklink_idl)
    target_sources(deckboy-native PRIVATE "${DECKLINK_GENERATED_DIR}/DeckLinkAPI_i.c")
    set_source_files_properties("${DECKLINK_GENERATED_DIR}/DeckLinkAPI_i.c"
      PROPERTIES
        GENERATED TRUE
        LANGUAGE C
    )
  else()
    # On Linux/macOS, compile the SDK dispatch source (provides CreateDeckLinkIteratorInstance)
    target_sources(deckboy-native PRIVATE "${DECKLINK_INCLUDE_DIR}/DeckLinkAPIDispatch.cpp")
  endif()
endif()

if(ENABLE_SIPHON OR ENABLE_SPOUT)
  target_sources(deckboy-native PRIVATE native/platform/siphon_spout.cpp)
endif()

if(DECKBOY_INPROC_DECODE_ACTIVE)
  target_sources(deckboy-native PRIVATE native/engine/libav_decoder.cpp native/engine/card_picture_check.cpp native/engine/direction_remux.cpp
                 native/engine/direction_inproc.cpp native/engine/scratch_copy.cpp)
  target_include_directories(deckboy-native PRIVATE ${DECKBOY_AVCODEC_INCLUDE_DIR})
  target_link_libraries(deckboy-native PRIVATE
    ${DECKBOY_AVCODEC_LIBRARY}
    ${DECKBOY_AVFORMAT_LIBRARY}
    ${DECKBOY_AVUTIL_LIBRARY}
    ${DECKBOY_AVFILTER_LIBRARY}
    ${DECKBOY_SWSCALE_LIBRARY}
    ${DECKBOY_SWRESAMPLE_LIBRARY}
  )
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_INPROC_DECODE=1)
endif()

target_include_directories(deckboy-native PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/native
  ${CMAKE_CURRENT_BINARY_DIR}/generated
)

if(NOT DECKBOY_SDL_TARGET)
  target_include_directories(deckboy-native PRIVATE ${DECKBOY_SDL_INCLUDE_DIRS})
endif()

if(NOT DECKBOY_SDL_TTF_TARGET)
  target_include_directories(deckboy-native PRIVATE ${DECKBOY_SDL_TTF_INCLUDE_DIRS})
endif()

# Pro Features includes and defines
if(ENABLE_DECKLINK)
  if(WIN32)
    # Include the MIDL-generated headers directory
    target_include_directories(deckboy-native PRIVATE "${DECKLINK_GENERATED_DIR}")
  else()
    # Include the SDK headers directory (contains DeckLinkAPI.h + LinuxCOM.h)
    target_include_directories(deckboy-native PRIVATE "${DECKLINK_INCLUDE_DIR}")
  endif()
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_HAS_DECKLINK=1)
endif()

if(ENABLE_MIDI)
  if(rtmidi_FOUND)
    target_link_libraries(deckboy-native PRIVATE RtMidi::rtmidi)
  elseif(RTMIDI_FOUND)
    target_include_directories(deckboy-native PRIVATE ${RTMIDI_INCLUDE_DIRS})
    target_link_libraries(deckboy-native PRIVATE ${RTMIDI_LIBRARIES})
  elseif(RTMIDI_INCLUDE_DIR AND RTMIDI_LIBRARY)
    target_include_directories(deckboy-native PRIVATE ${RTMIDI_INCLUDE_DIR})
    target_link_libraries(deckboy-native PRIVATE ${RTMIDI_LIBRARY})
  endif()
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_HAS_MIDI=1)
endif()

if(ENABLE_SIPHON AND APPLE)
  # The Objective-C++ publisher and the frameworks it needs. Only pulled in with
  # ENABLE_SIPHON so a default macOS build stays free of Metal/Syphon.
  target_sources(deckboy-native PRIVATE native/platform/syphon_metal.mm)
  # Same reasoning as the helpers above: written for ARC, so compile it that way.
  set_source_files_properties(native/platform/syphon_metal.mm
    PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
  deckboy_target_link_frameworks(deckboy-native Syphon Metal Foundation)
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_HAS_SIPHON=1)
endif()

# SYPHON INPUT (macOS): a Syphon/Spout source cue receives a Syphon server, the
# way Spout receive works on Windows. Syphon's CLIENT side is built here from
# its own sources (Syphon-Framework, BSD 3-clause, fetched at a pinned commit:
# tags stop at 5, from 2019, before SyphonClientBase existed), so a plain macOS
# build and CI compile it with no framework installed. Only the eleven files
# the client needs: the client base, its connection manager, the server
# directory and the CFMessagePort messaging -- no OpenGL, Metal or image
# classes. Written for ARC; every Objective-C file gets Syphon's own prefix
# header (Cocoa and SYPHONLOG). With ENABLE_SIPHON the installed framework is
# used instead, so no class is defined twice in one process.
option(DECKBOY_SYPHON_INPUT "Receive Syphon servers as a source on macOS" ON)
if(APPLE AND DECKBOY_SYPHON_INPUT)
  target_sources(deckboy-native PRIVATE native/platform/syphon_input.mm)
  set_source_files_properties(native/platform/syphon_input.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_HAS_SYPHON_INPUT=1)
  if(ENABLE_SIPHON)
    target_compile_definitions(deckboy-native PRIVATE DECKBOY_SYPHON_FRAMEWORK=1)
  else()
    include(FetchContent)
    FetchContent_Declare(syphon_framework
      GIT_REPOSITORY https://github.com/Syphon/Syphon-Framework.git
      GIT_TAG f13dd7e56f01ab324f136d8832c2eb8e3d049880)
    FetchContent_MakeAvailable(syphon_framework)   # no CMakeLists of its own: only fetched
    set(_syphon_dir "${syphon_framework_SOURCE_DIR}")
    set(_syphon_objc
      SyphonClientBase.m SyphonClientConnectionManager.m SyphonServerDirectory.m SyphonPrivate.m
      SyphonMessaging.m SyphonMessageReceiver.m SyphonMessageSender.m SyphonCFMessageReceiver.m
      SyphonCFMessageSender.m SyphonMessageQueue.m)
    set(_syphon_sources "${_syphon_dir}/SyphonDispatch.c")
    foreach(_f IN LISTS _syphon_objc)
      list(APPEND _syphon_sources "${_syphon_dir}/${_f}")
      set_source_files_properties("${_syphon_dir}/${_f}" PROPERTIES
        COMPILE_OPTIONS "-fobjc-arc;-include;${_syphon_dir}/Syphon_Prefix.pch")
    endforeach()
    add_library(deckboy_syphon_client STATIC ${_syphon_sources})
    target_include_directories(deckboy_syphon_client PUBLIC "${_syphon_dir}")
    target_compile_definitions(deckboy_syphon_client PRIVATE SYPHON_CORE_SHARE)
    # Its own code, not Deckboy's: the deprecated OSAtomic queue and the like
    # are Syphon's to change.
    target_compile_options(deckboy_syphon_client PRIVATE -w)
    target_link_libraries(deckboy-native PRIVATE deckboy_syphon_client)
    target_compile_definitions(deckboy-native PRIVATE DECKBOY_SYPHON_SOURCES=1)
  endif()
  deckboy_target_link_frameworks(deckboy-native Cocoa IOSurface Foundation)
endif()

if(ENABLE_SPOUT AND WIN32)
  if(Spout2_FOUND)
    target_link_libraries(deckboy-native PRIVATE Spout2::SpoutLibrary)
  else()
    target_include_directories(deckboy-native PRIVATE ${SPOUT_INCLUDE_DIR})
  endif()
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_HAS_SPOUT=1)
endif()

if(ENABLE_LINK)
  set(_link_root "${CMAKE_CURRENT_SOURCE_DIR}/native/extras/link")
  if(NOT EXISTS "${_link_root}/include/ableton/Link.hpp" OR
     NOT EXISTS "${_link_root}/asio/include/asio.hpp")
    message(FATAL_ERROR
      "Ableton Link is not vendored where native/extras/link says. "
      "Configure with -DENABLE_LINK=OFF to build without it.")
  endif()
  # Asio's version becomes the inline namespace Link wants, as Link's own
  # cmake does, so a second Asio in the process can never collide with it.
  file(STRINGS "${_link_root}/asio/include/asio/version.hpp" _asio_line
       REGEX "^#define ASIO_VERSION ")
  string(REGEX MATCH "[0-9]+" _asio_ver "${_asio_line}")
  math(EXPR _asio_major "${_asio_ver} / 100000")
  math(EXPR _asio_minor "${_asio_ver} / 100 % 1000")
  math(EXPR _asio_sub "${_asio_ver} % 100")
  set(_link_defs ASIO_NO_TYPEID=1 ASIO_STANDALONE=1
      ASIO_VERSION_NAMESPACE=link_asio_${_asio_major}_${_asio_minor}_${_asio_sub})
  if(WIN32)
    list(APPEND _link_defs LINK_PLATFORM_WINDOWS=1 INCL_EXTRA_HTON_FUNCTIONS=1
         _WIN32_WINNT=0x0601)
  elseif(APPLE)
    list(APPEND _link_defs LINK_PLATFORM_UNIX=1 LINK_PLATFORM_MACOSX=1)
  else()
    list(APPEND _link_defs LINK_PLATFORM_UNIX=1 LINK_PLATFORM_LINUX=1)
  endif()
  # Per source file, so Link's platform macros and Asio never reach main.cpp.
  # GCC and Clang read the vendored headers as SYSTEM headers: their own
  # warnings (Asio's shadowed 'promise', Link's 'four-char' tags) are
  # upstream's, and editing them would break the next clean sync.
  if(MSVC)
    set_source_files_properties(native/platform/link_session.cpp PROPERTIES
      COMPILE_DEFINITIONS "${_link_defs}"
      INCLUDE_DIRECTORIES "${_link_root}/include;${_link_root}/asio/include")
  else()
    set_source_files_properties(native/platform/link_session.cpp PROPERTIES
      COMPILE_DEFINITIONS "${_link_defs}"
      COMPILE_OPTIONS "-isystem;${_link_root}/include;-isystem;${_link_root}/asio/include")
  endif()
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_HAS_LINK=1)
  if(WIN32)
    target_link_libraries(deckboy-native PRIVATE ws2_32 iphlpapi)
  elseif(NOT APPLE)
    target_link_libraries(deckboy-native PRIVATE atomic pthread)
  endif()
  message(STATUS "Ableton Link: vendored (native/extras/link)")
endif()

if(VST3_INCLUDE_DIR)
  target_include_directories(deckboy-native PRIVATE ${VST3_INCLUDE_DIR})
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_HAS_VST3=1)
endif()

# OFF in everything this project releases; see the ENABLE_VST2 block above.
if(VST2_INCLUDE_DIR)
  target_include_directories(deckboy-native PRIVATE ${VST2_INCLUDE_DIR})
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_HAS_VST2=1)
endif()

if(ZLIB_FOUND)
  target_link_libraries(deckboy-native PRIVATE ZLIB::ZLIB)
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_HAS_ZLIB=1)
endif()

if(ENABLE_CEF)
  target_include_directories(deckboy-native PRIVATE ${CEF_INCLUDE_DIR})
  target_link_libraries(deckboy-native PRIVATE ${CEF_DLL_WRAPPER} ${CEF_LIBRARY})
  # DECKBOY_HAS_CEF means "libcef is linked into this binary". It does NOT yet
  # mean browser cues run on CEF — that is gated separately at runtime until the
  # off-screen backend lands (docs/BROWSER_CEF_PLAN.md, phase 3).
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_HAS_CEF=1)
endif()

if(ENABLE_WEBVIEW)
  if(APPLE)
    deckboy_target_link_frameworks(deckboy-native WebKit)
    target_compile_definitions(deckboy-native PRIVATE DECKBOY_HAS_WEBVIEW=1)
  elseif(WIN32)
    find_package(unofficial-webview2 CONFIG REQUIRED)
    target_link_libraries(deckboy-native PRIVATE unofficial::webview2::webview2 dwmapi)
    target_compile_definitions(deckboy-native PRIVATE DECKBOY_HAS_WEBVIEW=1)
    message(STATUS "WebView2 support enabled")
  endif()
elseif(WIN32)
  # Auto-detect WebView2 even when ENABLE_WEBVIEW is OFF
  find_package(unofficial-webview2 CONFIG QUIET)
  if(unofficial-webview2_FOUND)
    target_link_libraries(deckboy-native PRIVATE unofficial::webview2::webview2 dwmapi)
    target_compile_definitions(deckboy-native PRIVATE DECKBOY_HAS_WEBVIEW=1)
    message(STATUS "WebView2 auto-detected and enabled")
  endif()
endif()

if(DECKBOY_ENABLE_NDI AND DECKBOY_NDI_INCLUDE_DIR)
  target_include_directories(deckboy-native PRIVATE
    ${DECKBOY_NDI_INCLUDE_DIR}
  )
  target_compile_definitions(deckboy-native PRIVATE
    DECKBOY_HAS_NDI_SDK=1
  )
endif()

if(UNIX AND NOT APPLE AND DECKBOY_ENABLE_ALSA_MTC AND DECKBOY_ALSA_INCLUDE_DIR AND DECKBOY_ALSA_LIBRARY)
  target_include_directories(deckboy-native PRIVATE
    ${DECKBOY_ALSA_INCLUDE_DIR}
  )
  target_link_libraries(deckboy-native PRIVATE
    ${DECKBOY_ALSA_LIBRARY}
  )
  target_compile_definitions(deckboy-native PRIVATE
    DECKBOY_HAS_ALSA=1
  )
endif()

target_compile_options(deckboy-native PRIVATE
  ${DECKBOY_SDL_COMPILE_OPTIONS}
)

if(DECKBOY_SDL_LINK_DIRS)
  target_link_directories(deckboy-native PRIVATE
    ${DECKBOY_SDL_LINK_DIRS}
  )
endif()

if(DECKBOY_SDL_TARGET)
  target_link_libraries(deckboy-native PRIVATE ${DECKBOY_SDL_TARGET})
else()
  target_link_libraries(deckboy-native PRIVATE ${DECKBOY_SDL_LINK_LIBS})
endif()

if(DECKBOY_SDL_TTF_TARGET)
  target_link_libraries(deckboy-native PRIVATE ${DECKBOY_SDL_TTF_TARGET})
else()
  target_link_libraries(deckboy-native PRIVATE ${DECKBOY_SDL_TTF_LINK_LIBS})
endif()

# -- Shaders as a source (ISF) -------------------------------------------------
#
# A .fs file's GLSL is wrapped as a compute shader and compiled AT RUN TIME:
# glslang makes SPIR-V (Vulkan takes that as it is), SPIRV-Cross turns it into
# HLSL for Direct3D 11 and MSL for Metal. Both libraries are fetched at pinned
# release tags with only their library targets (no tools, tests or optimiser).
# glslang is BSD-3-Clause and Apache-2.0, SPIRV-Cross is Apache-2.0: both are
# compatible with GPL-3.0. With DECKBOY_ISF=OFF everything still builds, and a
# shader cue says why it cannot run.
option(DECKBOY_ISF "Run ISF shaders as a source (glslang + SPIRV-Cross, fetched)" ON)
if(DECKBOY_ISF)
  include(FetchContent)
  set(FETCHCONTENT_QUIET ON)
  set(BUILD_SHARED_LIBS OFF)
  set(ENABLE_OPT OFF CACHE BOOL "" FORCE)
  set(ENABLE_SPVREMAPPER OFF CACHE BOOL "" FORCE)
  set(ENABLE_GLSLANG_BINARIES OFF CACHE BOOL "" FORCE)
  set(ENABLE_GLSLANG_JS OFF CACHE BOOL "" FORCE)
  # On: the HDR effects' kernels are Direct3D text (gpu_effects_deep.hpp).
  set(ENABLE_HLSL ON CACHE BOOL "" FORCE)
  set(ENABLE_CTEST OFF CACHE BOOL "" FORCE)
  set(GLSLANG_TESTS OFF CACHE BOOL "" FORCE)
  set(GLSLANG_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
  set(BUILD_EXTERNAL OFF CACHE BOOL "" FORCE)
  set(SPIRV_CROSS_CLI OFF CACHE BOOL "" FORCE)
  set(SPIRV_CROSS_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
  set(SPIRV_CROSS_ENABLE_GLSL ON CACHE BOOL "" FORCE)
  set(SPIRV_CROSS_ENABLE_HLSL ON CACHE BOOL "" FORCE)
  set(SPIRV_CROSS_ENABLE_MSL ON CACHE BOOL "" FORCE)
  set(SPIRV_CROSS_ENABLE_CPP OFF CACHE BOOL "" FORCE)
  set(SPIRV_CROSS_ENABLE_REFLECT OFF CACHE BOOL "" FORCE)
  set(SPIRV_CROSS_ENABLE_C_API OFF CACHE BOOL "" FORCE)
  set(SPIRV_CROSS_ENABLE_UTIL OFF CACHE BOOL "" FORCE)
  set(SPIRV_CROSS_SKIP_INSTALL ON CACHE BOOL "" FORCE)
  set(SPIRV_CROSS_SHARED OFF CACHE BOOL "" FORCE)
  set(SPIRV_CROSS_STATIC ON CACHE BOOL "" FORCE)
  set(SPIRV_CROSS_FORCE_PIC ON CACHE BOOL "" FORCE)
  # tools/flatpak's manifest carries these two at the same tags, because a
  # Flatpak build has no network. Change both places together.
  FetchContent_Declare(glslang
    GIT_REPOSITORY https://github.com/KhronosGroup/glslang.git
    GIT_TAG 16.2.0
    GIT_SHALLOW ON)
  FetchContent_Declare(spirv_cross
    GIT_REPOSITORY https://github.com/KhronosGroup/SPIRV-Cross.git
    GIT_TAG vulkan-sdk-1.4.350.1
    GIT_SHALLOW ON)
  FetchContent_MakeAvailable(glslang spirv_cross)
  # A Mac below 10.15 has no std::filesystem, and glslang uses it in exactly
  # one place: InfoSink::location makes a file name absolute when the caller
  # asks for absolute paths (EShMsgAbsolutePath). Deckboy never asks and passes
  # no file name, so there the name is used as given -- the same text we get
  # on every other platform. The Intel bundle's floor is 10.13.
  if(APPLE AND CMAKE_OSX_DEPLOYMENT_TARGET AND CMAKE_OSX_DEPLOYMENT_TARGET VERSION_LESS "10.15")
    set(_isf_sink "${glslang_SOURCE_DIR}/glslang/Include/InfoSink.h")
    file(READ "${_isf_sink}" _isf_text)
    string(REPLACE "std::filesystem::absolute(shaderFileName).string()" "std::string(shaderFileName)"
           _isf_text "${_isf_text}")
    string(REPLACE "std::filesystem::absolute(location).string()" "location" _isf_text "${_isf_text}")
    if(_isf_text MATCHES "std::filesystem::")
      message(FATAL_ERROR "glslang's InfoSink.h uses std::filesystem somewhere new: "
                          "look again before building for macOS ${CMAKE_OSX_DEPLOYMENT_TARGET}")
    endif()
    file(WRITE "${_isf_sink}" "${_isf_text}")
    message(STATUS "ISF shaders: glslang's absolute-path messages off for macOS ${CMAKE_OSX_DEPLOYMENT_TARGET}")
  endif()
  # Their warnings are theirs: the build-log audit reads ours only.
  foreach(_isf_target glslang SPIRV OSDependent GenericCodeGen MachineIndependent
                      glslang-default-resource-limits spirv-cross-core spirv-cross-glsl
                      spirv-cross-hlsl spirv-cross-msl)
    if(TARGET ${_isf_target})
      if(MSVC)
        target_compile_options(${_isf_target} PRIVATE /w)
      else()
        target_compile_options(${_isf_target} PRIVATE -w)
      endif()
    endif()
  endforeach()
  target_link_libraries(deckboy-native PRIVATE glslang SPIRV spirv-cross-hlsl spirv-cross-msl spirv-cross-glsl
                                               spirv-cross-core)
  if(TARGET glslang-default-resource-limits)
    target_link_libraries(deckboy-native PRIVATE glslang-default-resource-limits)
    target_compile_definitions(deckboy-native PRIVATE DECKBOY_ISF_RESOURCE_LIMITS=1)
  endif()
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_ISF=1)
else()
  message(STATUS "ISF shaders: off (DECKBOY_ISF=OFF)")
endif()

# HTTPS for the Web Monitor and the phone remote (core/web_tls.cpp): Mbed TLS,
# fetched at a pinned release and checked against its hash, with only its
# libraries built. Mbed TLS is Apache-2.0 (or GPL-2.0-or-later), compatible
# with GPL-3.0. TLS 1.2 only: cmake/mbedtls_deckboy_config.h says why. With
# DECKBOY_HTTPS=OFF the pages are served over HTTP alone and Settings says so.
option(DECKBOY_HTTPS "Serve the Web Monitor and phone remote over HTTPS too (Mbed TLS, fetched)" ON)
target_sources(deckboy-native PRIVATE native/core/web_tls.cpp)
if(DECKBOY_HTTPS)
  include(FetchContent)
  set(FETCHCONTENT_QUIET ON)
  set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
  set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
  set(MBEDTLS_FATAL_WARNINGS OFF CACHE BOOL "" FORCE)
  set(USE_SHARED_MBEDTLS_LIBRARY OFF CACHE BOOL "" FORCE)
  set(USE_STATIC_MBEDTLS_LIBRARY ON CACHE BOOL "" FORCE)
  set(DISABLE_PACKAGE_CONFIG_AND_INSTALL ON CACHE BOOL "" FORCE)
  set(MBEDTLS_USER_CONFIG_FILE "${CMAKE_CURRENT_SOURCE_DIR}/cmake/mbedtls_deckboy_config.h" CACHE FILEPATH "" FORCE)
  # CMake before 3.24 doesn't know this word and takes it as part of the hash.
  set(_deckboy_archive_times "")
  if(CMAKE_VERSION VERSION_GREATER_EQUAL "3.24")
    set(_deckboy_archive_times DOWNLOAD_EXTRACT_TIMESTAMP ON)
  endif()
  # tools/flatpak's manifest carries this at the same release, because a
  # Flatpak build has no network. Change both places together.
  FetchContent_Declare(mbedtls
    URL https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.6/mbedtls-3.6.6.tar.bz2
    URL_HASH SHA256=8fb65fae8dcae5840f793c0a334860a411f884cc537ea290ce1c52bb64ca007a
    ${_deckboy_archive_times})
  FetchContent_MakeAvailable(mbedtls)
  foreach(_tls_target mbedtls mbedx509 mbedcrypto everest p256m)
    if(TARGET ${_tls_target})
      if(MSVC)
        target_compile_options(${_tls_target} PRIVATE /w)
      else()
        target_compile_options(${_tls_target} PRIVATE -w)
      endif()
    endif()
  endforeach()
  target_link_libraries(deckboy-native PRIVATE mbedtls mbedx509 mbedcrypto)
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_HTTPS=1)
else()
  message(STATUS "HTTPS: off (DECKBOY_HTTPS=OFF)")
endif()

# (A companion executable that used to be built here was retired in v0.81.5.)

if(UNIX AND NOT APPLE)
  target_link_libraries(deckboy-native PRIVATE dl)
endif()

if(UNIX AND NOT APPLE AND DECKBOY_XTEST_INCLUDE_DIR
   AND DECKBOY_XTEST_LIBRARY AND DECKBOY_X11_LIBRARY)
  target_include_directories(deckboy-native PRIVATE ${DECKBOY_XTEST_INCLUDE_DIR})
  target_link_libraries(deckboy-native PRIVATE
    ${DECKBOY_XTEST_LIBRARY} ${DECKBOY_X11_LIBRARY})
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_HAS_XTEST=1)
  message(STATUS "Browser cue input: XTEST enabled (Linux pages can be clicked and scrolled)")
elseif(UNIX AND NOT APPLE)
  message(STATUS "Browser cue input: XTEST not found - Linux browser cues will not take input")
endif()

target_compile_definitions(deckboy-native PRIVATE
  $<$<CONFIG:Debug>:DECKBOY_DEBUG=1>
  $<$<BOOL:${WIN32}>:NOMINMAX>
  $<$<BOOL:${WIN32}>:WIN32_LEAN_AND_MEAN>
  $<$<BOOL:${WIN32}>:SDL_MAIN_HANDLED>
)

if(MSVC)
  target_compile_options(deckboy-native PRIVATE /bigobj)
  # Two warnings promoted out of level 4, where nobody was ever going to see
  # them, because both have already cost real time here:
  #
  #   C4456-C4459  a name that hides another. Whoever edits the inner scope has
  #                no indication the outer one exists, which is how the wrong
  #                variable gets used. A duplicated block whose second copy
  #                shadowed the first meant a fix applied to half the cases.
  #   C4189        a local that is initialised and never read -- the leftover of
  #                an approach that was replaced, still reading as though it
  #                matters, and it gave a later loop something to shadow.
  #
  # Level 1 so they appear in an ordinary build, not just under /W4, whose
  # other 380 warnings are int-to-float conversions into SDL's float APIs and
  # would bury these. tools/audit_warnings.py is the gate.
  target_compile_options(deckboy-native PRIVATE
    /w14456 /w14457 /w14458 /w14459 /w14189)
else()
  # The same two, as GCC and Clang spell them. -Wshadow=local rather than
  # -Wshadow: the full form also fires on a local that shadows a member, and
  # this codebase's App class has hundreds of members.
  target_compile_options(deckboy-native PRIVATE -Wunused-variable)
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(deckboy-native PRIVATE -Wshadow=local)
  else()
    target_compile_options(deckboy-native PRIVATE -Wshadow)
  endif()
endif()

if(WIN32)
  target_link_libraries(deckboy-native PRIVATE ws2_32 shell32 iphlpapi)
endif()

# ── Deckboy Mini ─────────────────────────────────────────────────────────────
# One deck, one output, no desk: native/mini/mini_main.cpp around the same
# MediaEngine. It takes the desk target's FINISHED configuration -- every
# source except the desk's own main.cpp and its resources, and every define,
# include path and library the feature options above added -- so a feature
# switched on or off for the desk is switched the same way for Mini, and this
# block never needs to repeat that logic. A console program on Windows, so it
# can be run and stopped from a terminal.
option(DECKBOY_BUILD_MINI "Build deckboy-mini, the single-deck command-line player" ON)
if(DECKBOY_BUILD_MINI)
  get_target_property(_desk_sources deckboy-native SOURCES)
  set(_mini_sources native/mini/mini_main.cpp)
  foreach(_src IN LISTS _desk_sources)
    if(NOT _src MATCHES "native/main\\.cpp$" AND NOT _src MATCHES "\\.(rc|plist|icns|manifest)$")
      list(APPEND _mini_sources "${_src}")
    endif()
  endforeach()
  add_executable(deckboy-mini ${_mini_sources})
  if(WIN32 AND EXISTS "${CMAKE_CURRENT_BINARY_DIR}/deckboy.rc")
    target_sources(deckboy-mini PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/deckboy.rc")
  endif()
  if(WIN32)
    target_sources(deckboy-mini PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/art/windows/deckboy.manifest")
  endif()
  foreach(_prop COMPILE_DEFINITIONS COMPILE_OPTIONS COMPILE_FEATURES INCLUDE_DIRECTORIES
                LINK_LIBRARIES LINK_OPTIONS LINK_DIRECTORIES CXX_STANDARD CXX_STANDARD_REQUIRED
                MSVC_RUNTIME_LIBRARY ENABLE_EXPORTS)
    get_target_property(_value deckboy-native ${_prop})
    if(_value)
      set_property(TARGET deckboy-mini PROPERTY ${_prop} "${_value}")
    endif()
  endforeach()
  # Beside Deckboy, so it finds the same bundled ffmpeg and libraries.
  set_target_properties(deckboy-mini PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "$<TARGET_FILE_DIR:deckboy-native>")
  # Only what Mini's own sources need generated first -- NOT the desk itself.
  # Depending on deckboy-native made `--target deckboy-mini` compile main.cpp,
  # which a 1 GB Raspberry Pi 3 cannot do (the compiler is killed for memory),
  # so Mini could not be built on the very machines it is for.
  add_dependencies(deckboy-mini deckboy_generate_version)
  if(TARGET deckboy_decklink_idl)
    add_dependencies(deckboy-mini deckboy_decklink_idl)
  endif()
endif()

# ── Deckboy Pocket (Android) ──────────────────────────────────────────────────
# The phone app: native/pocket/pocket_main.cpp around the same engine, built as
# the shared library SDL's Android activity loads (libmain.so). Like Mini it
# takes the desk target's finished configuration -- every source except the
# desk's own main.cpp, every define, include path and library -- so a feature
# switched off for the phone is switched off the same way. Built by Gradle from
# android/ (see android/README.md), which asks for this target only.
option(DECKBOY_BUILD_POCKET "Build Deckboy Pocket's native library (Android)" OFF)
if(DECKBOY_BUILD_POCKET)
  get_target_property(_desk_sources deckboy-native SOURCES)
  set(_pocket_sources native/pocket/pocket_main.cpp native/pocket/android_camera.cpp)
  foreach(_src IN LISTS _desk_sources)
    if(NOT _src MATCHES "native/main\.cpp$" AND NOT _src MATCHES "\.(rc|plist|icns|manifest|mm)$")
      list(APPEND _pocket_sources "${_src}")
    endif()
  endforeach()
  # On Android Pocket is the shared library SDL's activity loads ("main"). On a
  # desktop it is a phone-shaped window, for working on Pocket (and testing it
  # against a desk) without a phone.
  if(ANDROID)
    add_library(main SHARED ${_pocket_sources})
  else()
    add_executable(main ${_pocket_sources})
    set_target_properties(main PROPERTIES OUTPUT_NAME deckboy-pocket)
  endif()
  foreach(_prop COMPILE_DEFINITIONS COMPILE_OPTIONS COMPILE_FEATURES INCLUDE_DIRECTORIES
                LINK_LIBRARIES LINK_OPTIONS LINK_DIRECTORIES CXX_STANDARD CXX_STANDARD_REQUIRED)
    get_target_property(_value deckboy-native ${_prop})
    if(_value)
      set_property(TARGET main PROPERTY ${_prop} "${_value}")
    endif()
  endforeach()
  if(ANDROID)
    target_link_options(main PRIVATE "-Wl,-z,max-page-size=16384")
    target_link_libraries(main PRIVATE android log camera2ndk mediandk)   # the output screen's ANativeWindow; the camera
  endif()
  add_dependencies(main deckboy_generate_version)
endif()

include(CTest)
if(BUILD_TESTING AND DECKBOY_EXPERIMENTAL_PROJECTION_CALIBRATION)
  foreach(test projection_calibration projection_calibration_session projection_calibration_app projection_capture_adapter)
    add_executable(deckboy-${test}-check tools/${test}_check.cpp)
    target_include_directories(deckboy-${test}-check PRIVATE native)
    if(MSVC)
      target_compile_options(deckboy-${test}-check PRIVATE /W4 /WX)
    else()
      target_compile_options(deckboy-${test}-check PRIVATE -Wall -Wextra -Wshadow -Werror)
    endif()
    add_test(NAME ${test} COMMAND deckboy-${test}-check)
  endforeach()
endif()

if(BUILD_TESTING AND DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU)
  add_executable(deckboy-tape-physical-gpu-check tools/tape_physical_gpu_check.cpp)
  target_include_directories(deckboy-tape-physical-gpu-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-tape-physical-gpu-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-tape-physical-gpu-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME tape-physical-gpu-host COMMAND deckboy-tape-physical-gpu-check)
  find_package(Threads REQUIRED)
  add_executable(deckboy-tape-physical-gpu-dry-check tools/tape_physical_gpu_dry_check.cpp)
  target_include_directories(deckboy-tape-physical-gpu-dry-check PRIVATE native)
  target_link_libraries(deckboy-tape-physical-gpu-dry-check PRIVATE Threads::Threads)
  target_compile_definitions(deckboy-tape-physical-gpu-dry-check PRIVATE DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL=1 DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU=1)
  if(MSVC)
    target_compile_options(deckboy-tape-physical-gpu-dry-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-tape-physical-gpu-dry-check PRIVATE -Wall -Wextra -Werror)
  endif()
  add_test(NAME tape-physical-gpu-dry COMMAND deckboy-tape-physical-gpu-dry-check)

endif()
if(BUILD_TESTING AND DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL)
  find_package(Threads REQUIRED)
  add_executable(deckboy-tape-physical-check tools/tape_physical_check.cpp)
  target_include_directories(deckboy-tape-physical-check PRIVATE native)
  target_link_libraries(deckboy-tape-physical-check PRIVATE Threads::Threads)
  target_compile_definitions(deckboy-tape-physical-check PRIVATE DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL=1)
  if(MSVC)
    target_compile_options(deckboy-tape-physical-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-tape-physical-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME tape-physical COMMAND deckboy-tape-physical-check)
endif()
if(BUILD_TESTING AND DECKBOY_EXPERIMENTAL_FILAMENT_GPU)
  add_executable(deckboy-filament-gpu-check tools/filament_gpu_check.cpp)
  target_include_directories(deckboy-filament-gpu-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-filament-gpu-check PRIVATE /W4)
  else()
    target_compile_options(deckboy-filament-gpu-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME filament-gpu COMMAND deckboy-filament-gpu-check)
endif()
if(BUILD_TESTING AND DECKBOY_EXPERIMENTAL_LIQUID_GPU)
  add_executable(deckboy-liquid-gpu-runtime-check tools/liquid_gpu_runtime_check.cpp)
  target_include_directories(deckboy-liquid-gpu-runtime-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-liquid-gpu-runtime-check PRIVATE /W4)
  else()
    target_compile_options(deckboy-liquid-gpu-runtime-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME liquid-gpu-runtime COMMAND deckboy-liquid-gpu-runtime-check)
endif()
if(BUILD_TESTING AND (DECKBOY_EXPERIMENTAL_LIQUID_LIGHT OR DECKBOY_EXPERIMENTAL_LIQUID_GENERATORS))
  add_executable(deckboy-liquid-generators-check tools/liquid_generators_check.cpp)
  target_include_directories(deckboy-liquid-generators-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-liquid-generators-check PRIVATE /W4)
  else()
    target_compile_options(deckboy-liquid-generators-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/liquid-generators-test")
  add_test(NAME liquid-generators COMMAND deckboy-liquid-generators-check "${CMAKE_CURRENT_BINARY_DIR}/liquid-generators-test")
endif()
if(BUILD_TESTING AND DECKBOY_EXPERIMENTAL_VOLUMETRIC_FIRESIDE)
  find_package(Threads REQUIRED)
  add_executable(deckboy-fireside-volume-check tools/fireside_volume_check.cpp)
  target_include_directories(deckboy-fireside-volume-check PRIVATE native)
  target_link_libraries(deckboy-fireside-volume-check PRIVATE Threads::Threads)
  if(MSVC)
    target_compile_options(deckboy-fireside-volume-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-fireside-volume-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/fireside-volume-test")
  add_test(NAME fireside-volume COMMAND deckboy-fireside-volume-check "${CMAKE_CURRENT_BINARY_DIR}/fireside-volume-test")
endif()
if(BUILD_TESTING AND DECKBOY_EXPERIMENTAL_BEAT_LOOK_MORPH)
  find_package(Threads REQUIRED)
  add_executable(deckboy-beat-look-morph-check tools/beat_look_morph_check.cpp)
  target_include_directories(deckboy-beat-look-morph-check PRIVATE native)
  target_link_libraries(deckboy-beat-look-morph-check PRIVATE Threads::Threads)
  if(MSVC)
    target_compile_options(deckboy-beat-look-morph-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-beat-look-morph-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME beat-look-morph COMMAND deckboy-beat-look-morph-check)
  add_executable(deckboy-liquid-preset-look-check tools/liquid_preset_look_check.cpp)
  target_include_directories(deckboy-liquid-preset-look-check PRIVATE native)
  target_link_libraries(deckboy-liquid-preset-look-check PRIVATE Threads::Threads)
  if(MSVC)
    target_compile_options(deckboy-liquid-preset-look-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-liquid-preset-look-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME liquid-preset-look COMMAND deckboy-liquid-preset-look-check)
endif()
if(BUILD_TESTING AND DECKBOY_EXPERIMENTAL_MUSICAL_BUS)
  find_package(Threads REQUIRED)
  foreach(test musical_feature_bus musical_pcm_bridge musical_worker musical_runtime)
    add_executable(deckboy-${test}-check tools/${test}_check.cpp)
    target_compile_definitions(deckboy-${test}-check PRIVATE DECKBOY_EXPERIMENTAL_MUSICAL_BUS=1)
    target_include_directories(deckboy-${test}-check PRIVATE native)
    target_link_libraries(deckboy-${test}-check PRIVATE Threads::Threads)
    add_test(NAME ${test} COMMAND deckboy-${test}-check)
  endforeach()
  add_executable(deckboy-musical-chladni-check tools/musical_chladni_check.cpp)
  target_include_directories(deckboy-musical-chladni-check PRIVATE native)
  target_compile_definitions(deckboy-musical-chladni-check PRIVATE DECKBOY_EXPERIMENTAL_MUSICAL_BUS=1)
  target_link_libraries(deckboy-musical-chladni-check PRIVATE Threads::Threads)
  add_test(NAME musical_chladni_off COMMAND deckboy-musical-chladni-check)
  add_test(NAME musical_chladni_live COMMAND deckboy-musical-chladni-check --live)
  add_test(NAME musical_chladni_no_env_override COMMAND ${CMAKE_COMMAND} -E env DECKBOY_EXPERIMENTAL_MUSICAL_MAP=chladni-glow $<TARGET_FILE:deckboy-musical-chladni-check>)
  add_executable(deckboy-musical-route-check tools/musical_route_check.cpp)
  target_include_directories(deckboy-musical-route-check PRIVATE native)
  target_compile_definitions(deckboy-musical-route-check PRIVATE DECKBOY_EXPERIMENTAL_MUSICAL_BUS=1)
  target_link_libraries(deckboy-musical-route-check PRIVATE Threads::Threads)
  add_test(NAME musical_route COMMAND deckboy-musical-route-check)
  add_executable(deckboy-musical-multi-route-check tools/musical_multi_route_check.cpp)
  target_include_directories(deckboy-musical-multi-route-check PRIVATE native)
  target_compile_definitions(deckboy-musical-multi-route-check PRIVATE DECKBOY_EXPERIMENTAL_MUSICAL_BUS=1)
  target_link_libraries(deckboy-musical-multi-route-check PRIVATE Threads::Threads)
  add_test(NAME musical_multi_route COMMAND deckboy-musical-multi-route-check)
  # Source-route focused native check: CPU pixels and GPU plan parameters.
  add_executable(deckboy-musical-source-route-check tools/musical_source_routes_check.cpp)
  target_include_directories(deckboy-musical-source-route-check PRIVATE native)
  target_compile_definitions(deckboy-musical-source-route-check PRIVATE DECKBOY_EXPERIMENTAL_MUSICAL_BUS=1 DECKBOY_EXPERIMENTAL_LIQUID_GENERATORS=1)
  target_link_libraries(deckboy-musical-source-route-check PRIVATE Threads::Threads)
  add_test(NAME musical_source_route COMMAND deckboy-musical-source-route-check)
endif()
# Separate optional game process, never allocated/launched by the Desk.
# Opt-in builds share a one-time process gate; default builds unchanged.
option(DECKBOY_ENABLE_PIXELLANDIA "Build the opt-in standalone Pixellandia experience" OFF)
if(DECKBOY_ENABLE_PIXELLANDIA)
  target_compile_definitions(deckboy-native PRIVATE DECKBOY_PIXELLANDIA_SESSION_GATE=1)
  if(WIN32)
    target_link_libraries(deckboy-native PRIVATE shell32)
  endif()
  add_subdirectory(native/pixellandia)
endif()
# Private MCP fixtures, independent of the shipping Deckboy target. Only Linux
# has actually run the inherited-pipe and hard-link owner fixture tests.
if(BUILD_TESTING AND DECKBOY_EXPERIMENTAL_MCP_LOOK_APP AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
  find_package(Threads REQUIRED)
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  add_executable(deckboy-mcp-look-session-check tools/mcp_look_session_check.cpp)
  target_include_directories(deckboy-mcp-look-session-check PRIVATE native)
  target_link_libraries(deckboy-mcp-look-session-check PRIVATE Threads::Threads)
  add_test(NAME mcp-look-session COMMAND deckboy-mcp-look-session-check)
  if(Python3_Interpreter_FOUND)
    add_executable(deckboy-mcp-look-host tools/mcp_look_host.cpp)
    add_executable(deckboy-mcp-owner-check tools/mcp_owner_preset_check.cpp)
    add_executable(deckboy-mcp-app-fixture tools/mcp_app_bridge_fixture.cpp)
    foreach(t deckboy-mcp-look-host deckboy-mcp-owner-check deckboy-mcp-app-fixture)
      target_include_directories(${t} PRIVATE native)
      target_link_libraries(${t} PRIVATE Threads::Threads)
    endforeach()
    add_test(NAME mcp-look-owner COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/run_mcp_owner_check.py $<TARGET_FILE:deckboy-mcp-owner-check>)
    add_test(NAME mcp-look-stdio COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_mcp_look.py $<TARGET_FILE:deckboy-mcp-look-host>)
    add_test(NAME mcp-look-app-fixture COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_mcp_app_bridge.py $<TARGET_FILE:deckboy-mcp-app-fixture>)
    set_tests_properties(mcp-look-owner mcp-look-stdio mcp-look-app-fixture PROPERTIES TIMEOUT 30)
  endif()
endif()
option(DECKBOY_SANITIZE_BROADCAST_CHECK "Instrument the transport regression target with ASan and UBSan" OFF)
if(BUILD_TESTING)
  find_package(Threads REQUIRED)
  add_executable(deckboy-incident-trail-check tools/incident_trail_check.cpp)
  target_include_directories(deckboy-incident-trail-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-incident-trail-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-incident-trail-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME incident-trail COMMAND deckboy-incident-trail-check)
  # Art-Net pixel ingress and real loopback transport routing.
  add_executable(deckboy-dmx-pixels-check tools/dmx_pixels_check.cpp)
  target_include_directories(deckboy-dmx-pixels-check PRIVATE native)
  target_link_libraries(deckboy-dmx-pixels-check PRIVATE Threads::Threads)
  if(WIN32)
    target_compile_definitions(deckboy-dmx-pixels-check PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(deckboy-dmx-pixels-check PRIVATE ws2_32 iphlpapi)
  endif()
  if(MSVC)
    target_compile_options(deckboy-dmx-pixels-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-dmx-pixels-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME dmx-pixels COMMAND deckboy-dmx-pixels-check)
  set_tests_properties(dmx-pixels PROPERTIES TIMEOUT 15)
  # Real GPU timestamp ring policy and render headroom model, with a fake
  # asynchronous backend: no graphics device is required for these checks.
  add_executable(deckboy-render-budget-check tools/render_budget_check.cpp)
  target_include_directories(deckboy-render-budget-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-render-budget-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-render-budget-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME render-budget COMMAND deckboy-render-budget-check)
  add_test(NAME render-budget-env-unset COMMAND ${CMAKE_COMMAND} -E env --unset=DECKBOY_GPU_TIMING $<TARGET_FILE:deckboy-render-budget-check> --telemetry-disabled)
  add_test(NAME render-budget-env-empty COMMAND ${CMAKE_COMMAND} -E env DECKBOY_GPU_TIMING= $<TARGET_FILE:deckboy-render-budget-check> --telemetry-disabled)
  add_test(NAME render-budget-env-zero COMMAND ${CMAKE_COMMAND} -E env DECKBOY_GPU_TIMING=0 $<TARGET_FILE:deckboy-render-budget-check> --telemetry-disabled)
  add_test(NAME render-budget-env-one COMMAND ${CMAKE_COMMAND} -E env DECKBOY_GPU_TIMING=1 $<TARGET_FILE:deckboy-render-budget-check> --telemetry-enabled)
  add_test(NAME render-budget-env-prefix COMMAND ${CMAKE_COMMAND} -E env DECKBOY_GPU_TIMING=1x $<TARGET_FILE:deckboy-render-budget-check> --telemetry-enabled)
  add_test(NAME render-budget-env-not-prefix COMMAND ${CMAKE_COMMAND} -E env DECKBOY_GPU_TIMING=01 $<TARGET_FILE:deckboy-render-budget-check> --telemetry-disabled)
  # The queued Linux MIDI wire path and shared MSC/MMC parser, no MIDI device.
  add_executable(deckboy-show-control-check tools/show_control_check.cpp)
  target_include_directories(deckboy-show-control-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-show-control-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-show-control-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME show-control COMMAND deckboy-show-control-check)
  # Standalone show codec: deliberately no main.cpp or engine sources.
  add_executable(deckboy-show-file-check tools/show_file_check.cpp
    native/core/show_file.cpp native/core/utils.cpp native/core/paths.cpp)
  target_include_directories(deckboy-show-file-check PRIVATE native "${CMAKE_CURRENT_BINARY_DIR}/generated")
  add_dependencies(deckboy-show-file-check deckboy_generate_version)
  target_link_libraries(deckboy-show-file-check PRIVATE Threads::Threads)
  if(DECKBOY_SDL_TARGET)
    target_link_libraries(deckboy-show-file-check PRIVATE ${DECKBOY_SDL_TARGET})
  else()
    target_include_directories(deckboy-show-file-check PRIVATE ${DECKBOY_SDL_INCLUDE_DIRS})
    target_link_libraries(deckboy-show-file-check PRIVATE ${DECKBOY_SDL_LINK_LIBS})
  endif()
  if(WIN32)
    target_compile_definitions(deckboy-show-file-check PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    target_link_libraries(deckboy-show-file-check PRIVATE advapi32)
  endif()
  if(MSVC)
    target_compile_options(deckboy-show-file-check PRIVATE /W3 /w14456 /w14457 /w14458 /w14189 /EHsc /utf-8)
  else()
    target_compile_options(deckboy-show-file-check PRIVATE -Wall -Wextra -Wshadow)
  endif()
  add_test(NAME show-file COMMAND deckboy-show-file-check "${CMAKE_CURRENT_BINARY_DIR}/show-file-check")
  add_executable(deckboy-matte-identity-check tools/matte_identity_check.cpp
    native/core/show_file.cpp native/core/utils.cpp native/core/paths.cpp native/engine/isf.cpp)
  target_include_directories(deckboy-matte-identity-check PRIVATE native "${CMAKE_CURRENT_BINARY_DIR}/generated")
  add_dependencies(deckboy-matte-identity-check deckboy_generate_version)
  target_link_libraries(deckboy-matte-identity-check PRIVATE Threads::Threads)
  if(DECKBOY_SDL_TARGET)
    target_link_libraries(deckboy-matte-identity-check PRIVATE ${DECKBOY_SDL_TARGET})
  else()
    target_include_directories(deckboy-matte-identity-check PRIVATE ${DECKBOY_SDL_INCLUDE_DIRS})
    target_link_libraries(deckboy-matte-identity-check PRIVATE ${DECKBOY_SDL_LINK_LIBS})
  endif()
  if(WIN32)
    target_compile_definitions(deckboy-matte-identity-check PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    target_link_libraries(deckboy-matte-identity-check PRIVATE advapi32)
  endif()
  add_test(NAME matte-identity COMMAND deckboy-matte-identity-check "${CMAKE_CURRENT_BINARY_DIR}/matte-identity-check"
    "${CMAKE_CURRENT_SOURCE_DIR}/tools/isf_tests/imported_texture.png")
  set_tests_properties(matte-identity PROPERTIES TIMEOUT 30)
  add_executable(deckboy-shader-bundle-check tools/shader_bundle_check.cpp
    native/core/show_file.cpp native/core/utils.cpp native/core/paths.cpp native/engine/isf.cpp
    native/engine/isf_bundle_assets.cpp)
  target_include_directories(deckboy-shader-bundle-check PRIVATE native "${CMAKE_CURRENT_BINARY_DIR}/generated")
  add_dependencies(deckboy-shader-bundle-check deckboy_generate_version)
  target_link_libraries(deckboy-shader-bundle-check PRIVATE Threads::Threads)
  if(DECKBOY_SDL_TARGET)
    target_link_libraries(deckboy-shader-bundle-check PRIVATE ${DECKBOY_SDL_TARGET})
  else()
    target_include_directories(deckboy-shader-bundle-check PRIVATE ${DECKBOY_SDL_INCLUDE_DIRS})
    target_link_libraries(deckboy-shader-bundle-check PRIVATE ${DECKBOY_SDL_LINK_LIBS})
  endif()
  if(WIN32)
    target_compile_definitions(deckboy-shader-bundle-check PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    target_link_libraries(deckboy-shader-bundle-check PRIVATE advapi32)
  endif()
  if(DECKBOY_ISF)
    target_compile_definitions(deckboy-shader-bundle-check PRIVATE DECKBOY_ISF=1)
    target_link_libraries(deckboy-shader-bundle-check PRIVATE glslang SPIRV spirv-cross-hlsl spirv-cross-msl spirv-cross-glsl spirv-cross-core)
    if(TARGET glslang-default-resource-limits)
      target_compile_definitions(deckboy-shader-bundle-check PRIVATE DECKBOY_ISF_RESOURCE_LIMITS=1)
      target_link_libraries(deckboy-shader-bundle-check PRIVATE glslang-default-resource-limits)
    endif()
  endif()
  add_test(NAME shader-bundle COMMAND deckboy-shader-bundle-check "${CMAKE_CURRENT_BINARY_DIR}/shader-bundle-check"
    "${CMAKE_CURRENT_SOURCE_DIR}/tools/isf_tests/imported_texture.fs")
  set_tests_properties(shader-bundle PROPERTIES TIMEOUT 90)
  add_test(NAME matte-desk-bundle COMMAND deckboy-native --matte-bundle-check)
  set_tests_properties(matte-desk-bundle PROPERTIES TIMEOUT 60
    ENVIRONMENT "DECKBOY_STATE_DIR=${CMAKE_CURRENT_BINARY_DIR}/matte-desk-bundle-state;SDL_AUDIODRIVER=dummy")
  # Offline operator parity check; same real codec, no playback engine.
  add_executable(deckboy-show-parity-check tools/show_parity_check.cpp
    native/core/show_file.cpp native/core/utils.cpp native/core/paths.cpp)
  target_include_directories(deckboy-show-parity-check PRIVATE native "${CMAKE_CURRENT_BINARY_DIR}/generated")
  add_dependencies(deckboy-show-parity-check deckboy_generate_version)
  target_link_libraries(deckboy-show-parity-check PRIVATE Threads::Threads)
  if(DECKBOY_SDL_TARGET)
    target_link_libraries(deckboy-show-parity-check PRIVATE ${DECKBOY_SDL_TARGET})
  else()
    target_include_directories(deckboy-show-parity-check PRIVATE ${DECKBOY_SDL_INCLUDE_DIRS})
    target_link_libraries(deckboy-show-parity-check PRIVATE ${DECKBOY_SDL_LINK_LIBS})
  endif()
  if(WIN32)
    target_compile_definitions(deckboy-show-parity-check PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    target_link_libraries(deckboy-show-parity-check PRIVATE advapi32)
  endif()
  if(MSVC)
    target_compile_options(deckboy-show-parity-check PRIVATE /W3 /w14456 /w14457 /w14458 /w14189 /EHsc /utf-8)
  else()
    target_compile_options(deckboy-show-parity-check PRIVATE -Wall -Wextra -Wshadow)
  endif()
  add_test(NAME show-parity-display COMMAND deckboy-show-parity-check --self-test "${CMAKE_CURRENT_BINARY_DIR}/show-parity-check")

  # Pure signal analysis; the same source is linked into the desk and Mini.
  add_executable(deckboy-scopes-check tools/scopes_check.cpp native/core/scopes.cpp)
  target_include_directories(deckboy-scopes-check PRIVATE native)
  target_link_libraries(deckboy-scopes-check PRIVATE Threads::Threads)
  if(MSVC)
    target_compile_options(deckboy-scopes-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-scopes-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME scopes COMMAND deckboy-scopes-check)
  # An HDR picture made SDR on the processor: the fast way against the reference.
  add_executable(deckboy-hdr-convert-check tools/hdr_convert_check.cpp)
  target_include_directories(deckboy-hdr-convert-check PRIVATE native)
  target_link_libraries(deckboy-hdr-convert-check PRIVATE Threads::Threads)
  if(MSVC)
    target_compile_options(deckboy-hdr-convert-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-hdr-convert-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME hdr_convert COMMAND deckboy-hdr-convert-check)
  # The mask raster against geometry: areas, edges, order, the save format.
  add_executable(deckboy-masks-check tools/masks_check.cpp)
  target_include_directories(deckboy-masks-check PRIVATE native)
  target_link_libraries(deckboy-masks-check PRIVATE Threads::Threads)
  if(MSVC)
    target_compile_options(deckboy-masks-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-masks-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME masks COMMAND deckboy-masks-check)
  if(DECKBOY_EXPERIMENTAL_REGION_MASKS)
    add_executable(deckboy-region-masks-check tools/region_masks_check.cpp)
    target_include_directories(deckboy-region-masks-check PRIVATE native)
    target_compile_definitions(deckboy-region-masks-check PRIVATE DECKBOY_EXPERIMENTAL_REGION_MASKS=1)
    target_link_libraries(deckboy-region-masks-check PRIVATE Threads::Threads)
    if(MSVC)
      target_compile_options(deckboy-region-masks-check PRIVATE /W4 /WX)
    else()
      target_compile_options(deckboy-region-masks-check PRIVATE -Wall -Wextra -Wshadow -Werror)
    endif()
    add_test(NAME region-masks COMMAND deckboy-region-masks-check)
    add_executable(deckboy-visual-region-tracker-check tools/visual_region_tracker_check.cpp)
    target_include_directories(deckboy-visual-region-tracker-check PRIVATE native)
    target_link_libraries(deckboy-visual-region-tracker-check PRIVATE Threads::Threads)
    if(MSVC)
      target_compile_options(deckboy-visual-region-tracker-check PRIVATE /W4 /WX)
    else()
      target_compile_options(deckboy-visual-region-tracker-check PRIVATE -Wall -Wextra -Wshadow -Werror)
    endif()
    add_test(NAME visual-region-tracker COMMAND deckboy-visual-region-tracker-check)
    add_executable(deckboy-visual-region-runtime-check tools/visual_region_runtime_check.cpp)
    target_include_directories(deckboy-visual-region-runtime-check PRIVATE native)
    target_link_libraries(deckboy-visual-region-runtime-check PRIVATE Threads::Threads)
    if(MSVC)
      target_compile_options(deckboy-visual-region-runtime-check PRIVATE /W4 /WX)
    else()
      target_compile_options(deckboy-visual-region-runtime-check PRIVATE -Wall -Wextra -Wshadow -Werror)
    endif()
    add_test(NAME visual-region-runtime COMMAND deckboy-visual-region-runtime-check)
  endif()
  # Object audio: the gains a sound gets from each speaker (core/object_audio.hpp).
  add_executable(deckboy-object-audio-check tools/object_audio_check.cpp)
  target_include_directories(deckboy-object-audio-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-object-audio-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-object-audio-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME object-audio COMMAND deckboy-object-audio-check)
  # Neon Drift: over its whole world, nothing clips (engine/neon_drift.hpp).
  add_executable(deckboy-neon-drift-check tools/neon_drift_check.cpp)
  target_include_directories(deckboy-neon-drift-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-neon-drift-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-neon-drift-check PRIVATE -O2 -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME neon_drift COMMAND deckboy-neon-drift-check)
  add_executable(deckboy-optical-lab-check tools/optical_lab_check.cpp)
  target_include_directories(deckboy-optical-lab-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-optical-lab-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-optical-lab-check PRIVATE -O2 -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME optical_lab COMMAND deckboy-optical-lab-check)
  if(DECKBOY_ISF)
    add_executable(deckboy-optical-lab-gpu-check tools/optical_lab_gpu_check.cpp native/engine/isf.cpp)
    target_include_directories(deckboy-optical-lab-gpu-check PRIVATE native)
    target_compile_definitions(deckboy-optical-lab-gpu-check PRIVATE DECKBOY_ISF=1)
    target_link_libraries(deckboy-optical-lab-gpu-check PRIVATE Threads::Threads glslang SPIRV
        spirv-cross-hlsl spirv-cross-msl spirv-cross-glsl spirv-cross-core)
    if(TARGET glslang-default-resource-limits)
      target_link_libraries(deckboy-optical-lab-gpu-check PRIVATE glslang-default-resource-limits)
      target_compile_definitions(deckboy-optical-lab-gpu-check PRIVATE DECKBOY_ISF_RESOURCE_LIMITS=1)
    endif()
    add_test(NAME optical_lab_gpu COMMAND deckboy-optical-lab-gpu-check)
  endif()
  # Opt-in actual device regression: a headless/unsupported backend must fail,
  # not pretend to have proved graphics correctness. Works with the software
  # Vulkan driver as well, but physical show-rate acceptance is separate.
  option(DECKBOY_OPTICAL_DEVICE_CHECK "Build the actual Optical Laboratory GPU-source regression" OFF)
  if(DECKBOY_OPTICAL_DEVICE_CHECK)
    add_executable(deckboy-optical-lab-device-check tools/optical_lab_device_check.cpp
      native/engine/gpu_effects.cpp native/engine/isf.cpp native/core/utils.cpp)
    target_include_directories(deckboy-optical-lab-device-check PRIVATE native
      "${CMAKE_CURRENT_BINARY_DIR}/generated" ${DECKBOY_SDL_INCLUDE_DIRS})
    target_link_libraries(deckboy-optical-lab-device-check PRIVATE Threads::Threads
      ${DECKBOY_SDL_TARGET} ${DECKBOY_SDL_LINK_LIBS})
    target_link_directories(deckboy-optical-lab-device-check PRIVATE ${DECKBOY_SDL_LINK_DIRS})
    add_dependencies(deckboy-optical-lab-device-check deckboy_generate_version)
    if(WIN32)
      target_compile_definitions(deckboy-optical-lab-device-check PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
      target_link_libraries(deckboy-optical-lab-device-check PRIVATE d3d11 dxgi advapi32)
    endif()
    add_test(NAME optical_lab_device COMMAND deckboy-optical-lab-device-check)
    add_executable(deckboy-gpu-output-lifecycle-check tools/gpu_output_lifecycle_check.cpp
      native/engine/gpu_effects.cpp native/engine/isf.cpp native/core/utils.cpp)
    target_include_directories(deckboy-gpu-output-lifecycle-check PRIVATE native
      "${CMAKE_CURRENT_BINARY_DIR}/generated" ${DECKBOY_SDL_INCLUDE_DIRS})
    target_link_libraries(deckboy-gpu-output-lifecycle-check PRIVATE Threads::Threads
      ${DECKBOY_SDL_TARGET} ${DECKBOY_SDL_LINK_LIBS})
    target_link_directories(deckboy-gpu-output-lifecycle-check PRIVATE ${DECKBOY_SDL_LINK_DIRS})
    add_dependencies(deckboy-gpu-output-lifecycle-check deckboy_generate_version)
    if(WIN32)
      target_compile_definitions(deckboy-gpu-output-lifecycle-check PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
      target_link_libraries(deckboy-gpu-output-lifecycle-check PRIVATE d3d11 dxgi advapi32)
    endif()
    add_test(NAME gpu-output-lifecycle COMMAND deckboy-gpu-output-lifecycle-check)
    set_tests_properties(gpu-output-lifecycle PROPERTIES TIMEOUT 90)
  endif()
  # Real GPU regression is opt-in; unsupported devices must not pass.
  option(DECKBOY_FLOW_MOSH_DEVICE_CHECK "Build actual Flow Mosh device regression" OFF)
  if(DECKBOY_FLOW_MOSH_DEVICE_CHECK)
    add_executable(deckboy-flow-mosh-device-check tools/flow_mosh_device_check.cpp
      native/engine/gpu_effects.cpp native/engine/deep_effects.cpp native/engine/isf.cpp native/core/utils.cpp)
    target_include_directories(deckboy-flow-mosh-device-check PRIVATE native
      "${CMAKE_CURRENT_BINARY_DIR}/generated" ${DECKBOY_SDL_INCLUDE_DIRS})
    target_link_libraries(deckboy-flow-mosh-device-check PRIVATE Threads::Threads
      ${DECKBOY_SDL_TARGET} ${DECKBOY_SDL_LINK_LIBS})
    target_link_directories(deckboy-flow-mosh-device-check PRIVATE ${DECKBOY_SDL_LINK_DIRS})
    add_dependencies(deckboy-flow-mosh-device-check deckboy_generate_version)
    if(WIN32)
      target_compile_definitions(deckboy-flow-mosh-device-check PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
      target_link_libraries(deckboy-flow-mosh-device-check PRIVATE d3d11 dxgi advapi32)
    endif()
    add_test(NAME flow-mosh-device COMMAND deckboy-flow-mosh-device-check)
    set_tests_properties(flow-mosh-device PROPERTIES TIMEOUT 90)
  endif()
  add_executable(deckboy-flow-mosh-fm1-check tools/flow_mosh_fm1_check.cpp)
  target_include_directories(deckboy-flow-mosh-fm1-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-flow-mosh-fm1-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-flow-mosh-fm1-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME flow-mosh-fm1 COMMAND deckboy-flow-mosh-fm1-check)
  add_executable(deckboy-mosh-rack-check tools/mosh_rack_check.cpp)
  target_include_directories(deckboy-mosh-rack-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-mosh-rack-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-mosh-rack-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME mosh-rack COMMAND deckboy-mosh-rack-check)
  # A program that never answers, for check_stuck_media_tool.py.
  add_executable(deckboy-silent-tool tools/silent_tool.cpp)
  target_link_libraries(deckboy-silent-tool PRIVATE Threads::Threads)
  # Row pictures: clipped thumbnails must not enqueue work or draw.
  add_executable(deckboy-row-picture-visibility-check tools/row_picture_visibility_check.cpp)
  target_include_directories(deckboy-row-picture-visibility-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-row-picture-visibility-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-row-picture-visibility-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME row-picture-visibility COMMAND deckboy-row-picture-visibility-check)
  # The multiview's layouts: every window placed, inside, none overlapping.
  add_executable(deckboy-multiview-layout-check tools/multiview_layout_check.cpp)
  target_include_directories(deckboy-multiview-layout-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-multiview-layout-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-multiview-layout-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME multiview_layout COMMAND deckboy-multiview-layout-check)
  # Motion: how much moved and where, from made-up frames.
  add_executable(deckboy-motion-check tools/motion_check.cpp)
  target_include_directories(deckboy-motion-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-motion-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-motion-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME motion COMMAND deckboy-motion-check)
  # The AI upscale job's plan: sizes, models and refusals (core/upscale_job.hpp).
  add_executable(deckboy-upscale-check tools/upscale_check.cpp)
  target_include_directories(deckboy-upscale-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-upscale-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-upscale-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME upscale COMMAND deckboy-upscale-check)
  # The encoder's decisions: what a clip becomes, the check on a finished copy,
  # the reasons it gives (core/media_encode.hpp).
  add_executable(deckboy-media-encode-check tools/media_encode_check.cpp)
  target_include_directories(deckboy-media-encode-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-media-encode-check PRIVATE /W4 /WX)
    # core/mounts.hpp reads one environment variable.
    target_compile_definitions(deckboy-media-encode-check PRIVATE _CRT_SECURE_NO_WARNINGS)
  else()
    target_compile_options(deckboy-media-encode-check PRIVATE -Wall -Wextra -Wshadow -Werror)
    # core/file_look.hpp asks the drives on threads of its own.
    find_package(Threads REQUIRED)
    target_link_libraries(deckboy-media-encode-check PRIVATE Threads::Threads)
  endif()
  add_test(NAME media_encode COMMAND deckboy-media-encode-check)
  # The theme creatures: flocks, the pointer, the cat and the mouse, in fake time.
  add_executable(deckboy-creatures-check tools/creatures_check.cpp)
  target_include_directories(deckboy-creatures-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-creatures-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-creatures-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME creatures COMMAND deckboy-creatures-check)
  # The lesson characters' vocal-tract voice (core/vocal_tract.hpp).
  add_executable(deckboy-voice-check tools/voice_check.cpp)
  target_include_directories(deckboy-voice-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-voice-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-voice-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME voice COMMAND deckboy-voice-check)
  # The computer's own voices, rendered offline: no output device is opened.
  # A machine with no voices passes; a voice that is listed must speak.
  add_executable(deckboy-system-voice-check tools/system_voice_check.cpp
    native/platform/system_voice.cpp)
  target_include_directories(deckboy-system-voice-check PRIVATE native)
  target_link_libraries(deckboy-system-voice-check PRIVATE Threads::Threads)
  if(APPLE)
    target_sources(deckboy-system-voice-check PRIVATE native/platform/system_voice_mac.mm)
    deckboy_target_link_frameworks(deckboy-system-voice-check AVFoundation Foundation)
    # its .mm is built with ARC (set for deckboy-native above), which needs the
    # Objective-C runtime at the link: Foundation brings it
    target_link_libraries(deckboy-system-voice-check PRIVATE objc)
  endif()
  if(WIN32)
    target_link_libraries(deckboy-system-voice-check PRIVATE sapi ole32)
    target_compile_definitions(deckboy-system-voice-check PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
  endif()
  if(MSVC)
    target_compile_options(deckboy-system-voice-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-system-voice-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME system_voice COMMAND deckboy-system-voice-check)
  set_tests_properties(system_voice PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77)
  add_executable(deckboy-spoken-countdown-check tools/spoken_countdown_check.cpp)
  target_include_directories(deckboy-spoken-countdown-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-spoken-countdown-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-spoken-countdown-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME spoken_countdown COMMAND deckboy-spoken-countdown-check)
  # translate(): the rules for strings built at run time, and format().
  add_executable(deckboy-i18n-check tools/i18n_check.cpp native/core/i18n.cpp)
  target_include_directories(deckboy-i18n-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-i18n-check PRIVATE /W4 /WX)
    # As the app: i18n.cpp reads its test switch with getenv.
    target_compile_definitions(deckboy-i18n-check PRIVATE _CRT_SECURE_NO_WARNINGS)
  else()
    target_compile_options(deckboy-i18n-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME i18n COMMAND deckboy-i18n-check)
  # The MIDI map: matching, knobs, encoders, holds, pickup, OSC, the saved form.
  add_executable(deckboy-midi-map-check tools/midi_map_check.cpp)
  target_include_directories(deckboy-midi-map-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-midi-map-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-midi-map-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME midi_map COMMAND deckboy-midi-map-check)
  # What an ATEM or NDI trigger may run, DECK's inner command included.
  add_executable(deckboy-integration-command-check tools/integration_command_check.cpp)
  target_include_directories(deckboy-integration-command-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-integration-command-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-integration-command-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME integration_command COMMAND deckboy-integration-command-check)
  # Which plugin files a show may name.
  add_executable(deckboy-plugin-path-check tools/plugin_path_check.cpp)
  target_include_directories(deckboy-plugin-path-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-plugin-path-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-plugin-path-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME plugin_path COMMAND deckboy-plugin-path-check)
  # Which paths in a show name another computer, and what is done with them.
  add_executable(deckboy-known-computers-check tools/known_computers_check.cpp)
  target_include_directories(deckboy-known-computers-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-known-computers-check PRIVATE /W4 /WX)
    target_compile_definitions(deckboy-known-computers-check PRIVATE _CRT_SECURE_NO_WARNINGS)
  else()
    target_compile_options(deckboy-known-computers-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME known_computers COMMAND deckboy-known-computers-check)
  add_executable(deckboy-operator-lock-check tools/operator_lock_check.cpp)
  target_include_directories(deckboy-operator-lock-check PRIVATE native)
  target_link_libraries(deckboy-operator-lock-check PRIVATE Threads::Threads)
  if(WIN32)
    target_compile_definitions(deckboy-operator-lock-check PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(deckboy-operator-lock-check PRIVATE ws2_32 iphlpapi)
  endif()
  if(MSVC)
    target_compile_options(deckboy-operator-lock-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-operator-lock-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME operator-lock COMMAND deckboy-operator-lock-check)
  set_tests_properties(operator-lock PROPERTIES TIMEOUT 15)

  # The Draw source: strokes to pixels, replay, the flipbook, the show file.
  add_executable(deckboy-drawing-check tools/drawing_check.cpp)
  target_include_directories(deckboy-drawing-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-drawing-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-drawing-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME drawing COMMAND deckboy-drawing-check)
  # Bug Swat, the Motion lesson's game: every bug's rule, from made-up movement.
  add_executable(deckboy-bugswat-check tools/bugswat_check.cpp)
  target_include_directories(deckboy-bugswat-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-bugswat-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-bugswat-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME bugswat COMMAND deckboy-bugswat-check)
  # A deck as a record: the platter under a motor and a hand, and its sound.
  add_executable(deckboy-vinyl-check tools/vinyl_check.cpp)
  target_include_directories(deckboy-vinyl-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-vinyl-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-vinyl-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME vinyl COMMAND deckboy-vinyl-check)
  # A control record read from a simulated pickup: followed, held, lifted.
  add_executable(deckboy-control-record-check tools/control_record_check.cpp)
  target_include_directories(deckboy-control-record-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-control-record-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-control-record-check PRIVATE -O2 -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME control-record COMMAND deckboy-control-record-check)
  # A video OUT is an exclusive frame boundary, independently of its clock.
  add_executable(deckboy-outpoint-frame-bounds-check tools/outpoint_frame_bounds_check.cpp)
  target_include_directories(deckboy-outpoint-frame-bounds-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-outpoint-frame-bounds-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-outpoint-frame-bounds-check PRIVATE -O2 -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME outpoint-frame-bounds COMMAND deckboy-outpoint-frame-bounds-check)
  # Bound startup probing only for an explicitly formatted file PCM FIFO.
  add_executable(deckboy-recording-audio-input-check tools/recording_audio_input_check.cpp)
  target_include_directories(deckboy-recording-audio-input-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-recording-audio-input-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-recording-audio-input-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME recording-audio-input COMMAND deckboy-recording-audio-input-check)
  add_executable(deckboy-record-file-audio-startup-check tools/record_file_audio_startup_check.cpp)
  target_include_directories(deckboy-record-file-audio-startup-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-record-file-audio-startup-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-record-file-audio-startup-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME record-file-audio-startup COMMAND deckboy-record-file-audio-startup-check)
  set_tests_properties(scopes PROPERTIES TIMEOUT 30)
  if(DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU)
    add_executable(deckboy-pickup-gpu-dry-check tools/pickup_gpu_dry_check.cpp)
    target_include_directories(deckboy-pickup-gpu-dry-check PRIVATE native)
    target_link_libraries(deckboy-pickup-gpu-dry-check PRIVATE Threads::Threads)
    target_compile_definitions(deckboy-pickup-gpu-dry-check PRIVATE DECKBOY_EXPERIMENTAL_PICKUP_TUBE=1 DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU=1)
    if(MSVC)
      target_compile_options(deckboy-pickup-gpu-dry-check PRIVATE /W4 /WX)
    else()
      target_compile_options(deckboy-pickup-gpu-dry-check PRIVATE -Wall -Wextra -Wshadow -Werror)
      if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        target_compile_options(deckboy-pickup-gpu-dry-check PRIVATE -Wno-restrict)
      endif()
    endif()
    add_test(NAME pickup-gpu-dry COMMAND deckboy-pickup-gpu-dry-check)
  endif()
  if(DECKBOY_EXPERIMENTAL_PICKUP_GPU_TESTS)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    add_executable(deckboy-pickup-gpu-plan-check tools/pickup_gpu_plan_check.cpp)
    target_include_directories(deckboy-pickup-gpu-plan-check PRIVATE native)
    if(MSVC)
      target_compile_options(deckboy-pickup-gpu-plan-check PRIVATE /W4 /WX)
    else()
      target_compile_options(deckboy-pickup-gpu-plan-check PRIVATE -Wall -Wextra -Wshadow -Werror)
    endif()
    add_test(NAME pickup-gpu-plan COMMAND deckboy-pickup-gpu-plan-check)
    add_test(NAME pickup-gpu-pack COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/build_pickup_gpu_shaders.py --check)
  endif()
  if(DECKBOY_EXPERIMENTAL_PICKUP_TUBE)
    foreach(t deckboy-pickup-tube-check deckboy-pickup-tube-disabled-check)
      add_executable(${t} tools/pickup_tube_check.cpp)
      target_include_directories(${t} PRIVATE native)
      target_link_libraries(${t} PRIVATE Threads::Threads)
      if(MSVC)
        target_compile_options(${t} PRIVATE /W4 /WX)
      else()
        target_compile_options(${t} PRIVATE -Wall -Wextra -Wshadow -Werror)
        if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
          target_compile_options(${t} PRIVATE -Wno-restrict)
        endif()
      endif()
    endforeach()
    target_compile_definitions(deckboy-pickup-tube-check PRIVATE DECKBOY_EXPERIMENTAL_PICKUP_TUBE=1)
    add_test(NAME pickup-tube COMMAND deckboy-pickup-tube-check)
    add_test(NAME pickup-tube-disabled COMMAND deckboy-pickup-tube-disabled-check)
  endif()
  if(DECKBOY_EXPERIMENTAL_STATIC_RENDER_BAKE)
    add_executable(deckboy-static-render-bake-check tools/static_render_bake_check.cpp)
    target_include_directories(deckboy-static-render-bake-check PRIVATE native)
    target_link_libraries(deckboy-static-render-bake-check PRIVATE Threads::Threads)
    add_test(NAME static-render-bake COMMAND deckboy-static-render-bake-check)
  endif()
  if(DECKBOY_EXPERIMENTAL_SHOT_BAKE_CACHE_TESTS)
    # Private shot/effect-group bake prototype: pure in-memory lifecycle, no GPU or UI.
    add_executable(deckboy-shot-bake-cache-check tools/shot_bake_cache_check.cpp)
    target_include_directories(deckboy-shot-bake-cache-check PRIVATE native)
    target_link_libraries(deckboy-shot-bake-cache-check PRIVATE Threads::Threads)
    if(MSVC)
      target_compile_options(deckboy-shot-bake-cache-check PRIVATE /W4 /WX)
    else()
      target_compile_options(deckboy-shot-bake-cache-check PRIVATE -O2 -Wall -Wextra -Wshadow -Werror)
    endif()
    add_test(NAME shot-bake-cache COMMAND deckboy-shot-bake-cache-check)
    set_tests_properties(shot-bake-cache PROPERTIES TIMEOUT 15)
  endif()
  if(DECKBOY_EXPERIMENTAL_RSMPS_STYLIZE_TESTS)
    add_executable(deckboy-rsmps-stylize-oracle-check tools/rsmps_stylize_check.cpp)
    add_executable(deckboy-rsmps-stylize-disabled-check tools/rsmps_stylize_check.cpp)
    add_executable(deckboy-rsmps-gpu-oracle-check tools/rsmps_gpu_oracle_check.cpp)
    add_executable(deckboy-rsmps-gpu-dry-check tools/rsmps_gpu_dry_check.cpp)
    add_executable(deckboy-rsmps-runtime-off-check tools/rsmps_gpu_runtime_check.cpp)
    add_executable(deckboy-rsmps-runtime-on-check tools/rsmps_gpu_runtime_check.cpp)
    target_compile_definitions(deckboy-rsmps-runtime-on-check PRIVATE DECKBOY_EXPERIMENTAL_RSMPS=1 DECKBOY_EXPERIMENTAL_RSMPS_GPU=1)
    target_compile_definitions(deckboy-rsmps-stylize-oracle-check PRIVATE DECKBOY_EXPERIMENTAL_RSMPS=1 DECKBOY_EXPERIMENTAL_RSMPS_CPU_ORACLE=1)
    target_compile_definitions(deckboy-rsmps-gpu-dry-check PRIVATE DECKBOY_EXPERIMENTAL_RSMPS=1)
    foreach(rsmps_test deckboy-rsmps-stylize-oracle-check deckboy-rsmps-stylize-disabled-check deckboy-rsmps-gpu-oracle-check deckboy-rsmps-gpu-dry-check deckboy-rsmps-runtime-off-check deckboy-rsmps-runtime-on-check)
      target_include_directories(${rsmps_test} PRIVATE native)
      target_link_libraries(${rsmps_test} PRIVATE Threads::Threads)
      if(MSVC)
        target_compile_options(${rsmps_test} PRIVATE /W4 /WX)
      else()
        target_compile_options(${rsmps_test} PRIVATE -Wall -Wextra -Wshadow -Werror)
        if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
          target_compile_options(${rsmps_test} PRIVATE -Wno-restrict)
        endif()
      endif()
    endforeach()
    add_test(NAME rsmps-stylize-oracle COMMAND deckboy-rsmps-stylize-oracle-check)
    add_test(NAME rsmps-stylize-disabled COMMAND deckboy-rsmps-stylize-disabled-check)
    add_test(NAME rsmps-gpu-oracle COMMAND deckboy-rsmps-gpu-oracle-check)
    add_test(NAME rsmps-gpu-dry COMMAND deckboy-rsmps-gpu-dry-check)
    add_test(NAME rsmps-runtime-off COMMAND deckboy-rsmps-runtime-off-check)
    add_test(NAME rsmps-runtime-on COMMAND deckboy-rsmps-runtime-on-check)
  endif()
  # Per-output owner identity and resource retirement without a GPU/window.
  add_executable(deckboy-output-cache-lifecycle-check tools/output_cache_lifecycle_check.cpp
    native/platform/st2110_output.cpp native/platform/ptp_client.cpp
    native/core/subprocess.cpp native/core/paths.cpp)
  target_include_directories(deckboy-output-cache-lifecycle-check PRIVATE native "${CMAKE_CURRENT_BINARY_DIR}/generated")
  add_dependencies(deckboy-output-cache-lifecycle-check deckboy_generate_version)
  target_compile_definitions(deckboy-output-cache-lifecycle-check PRIVATE DECKBOY_INPROC_DECODE=1)
  target_link_libraries(deckboy-output-cache-lifecycle-check PRIVATE Threads::Threads)
  if(DECKBOY_SDL_TARGET)
    target_link_libraries(deckboy-output-cache-lifecycle-check PRIVATE ${DECKBOY_SDL_TARGET})
  else()
    target_include_directories(deckboy-output-cache-lifecycle-check PRIVATE ${DECKBOY_SDL_INCLUDE_DIRS})
    target_link_libraries(deckboy-output-cache-lifecycle-check PRIVATE ${DECKBOY_SDL_LINK_LIBS})
  endif()
  if(WIN32)
    target_compile_definitions(deckboy-output-cache-lifecycle-check PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(deckboy-output-cache-lifecycle-check PRIVATE ws2_32 iphlpapi)
  endif()
  add_test(NAME output-cache-lifecycle COMMAND deckboy-output-cache-lifecycle-check)
  set_tests_properties(output-cache-lifecycle PROPERTIES TIMEOUT 15)
  # The GPU analyser against the CPU one, bin for bin, on a real renderer.
  # Needs a GPU (or WARP) and a window, so CI runs it as a step, not a CTest.
  add_executable(deckboy-scopes-gpu-check tools/scopes_gpu_check.cpp native/engine/gpu_scopes.cpp
                 native/core/scopes.cpp)
  target_include_directories(deckboy-scopes-gpu-check PRIVATE native)
  if(DECKBOY_SDL_TARGET)
    target_link_libraries(deckboy-scopes-gpu-check PRIVATE Threads::Threads ${DECKBOY_SDL_TARGET})
  else()
    target_include_directories(deckboy-scopes-gpu-check PRIVATE ${DECKBOY_SDL_INCLUDE_DIRS})
    target_link_libraries(deckboy-scopes-gpu-check PRIVATE Threads::Threads ${DECKBOY_SDL_LINK_LIBS})
  endif()
  if(MSVC)
    target_compile_options(deckboy-scopes-gpu-check PRIVATE /W4 /WX)
    target_compile_definitions(deckboy-scopes-gpu-check PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
  else()
    target_compile_options(deckboy-scopes-gpu-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  # Which way of putting a full-screen output on a second screen gets its
  # frames shown on that screen's own clock (tools/output_flip_lab.cpp). It
  # takes a screen over for about two minutes, so it is run by hand, never by
  # CI. Windows only; elsewhere the file is an empty main.
  if(WIN32)
    add_executable(deckboy-output-flip-lab tools/output_flip_lab.cpp)
    target_link_libraries(deckboy-output-flip-lab PRIVATE d3d11 dxgi dwmapi ole32 uuid gdi32)
    target_compile_definitions(deckboy-output-flip-lab PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    if(MSVC)
      target_compile_options(deckboy-output-flip-lab PRIVATE /W4)
    endif()
  endif()
  add_executable(deckboy-mini-hud-check tools/mini_hud_check.cpp)
  target_include_directories(deckboy-mini-hud-check PRIVATE native)
  target_link_libraries(deckboy-mini-hud-check PRIVATE Threads::Threads)
  if(WIN32)
    target_compile_definitions(deckboy-mini-hud-check PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
  endif()
  add_test(NAME mini-hud COMMAND deckboy-mini-hud-check "${CMAKE_CURRENT_BINARY_DIR}/mini-hud-state")
  set_tests_properties(mini-hud PROPERTIES TIMEOUT 15)
  # Mini's phone control: the pairing code, keys, lockouts and what a phone
  # may send (native/mini/mini_phone.hpp), without a network or a window.
  add_executable(deckboy-mini-phone-check tools/mini_phone_check.cpp)
  target_include_directories(deckboy-mini-phone-check PRIVATE native)
  if(WIN32)
    target_compile_definitions(deckboy-mini-phone-check PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
  endif()
  add_test(NAME mini-phone COMMAND deckboy-mini-phone-check "${CMAKE_CURRENT_BINARY_DIR}/mini-phone-state")
  set_tests_properties(mini-phone PROPERTIES TIMEOUT 15)
  # The folder listing the desk's media browser and Mini's share
  # (native/core/media_browser.hpp), on a real folder made for the run.
  add_executable(deckboy-media-browser-check tools/media_browser_check.cpp)
  target_include_directories(deckboy-media-browser-check PRIVATE native)
  if(WIN32)
    target_compile_definitions(deckboy-media-browser-check PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
  endif()
  add_test(NAME media-browser COMMAND deckboy-media-browser-check "${CMAKE_CURRENT_BINARY_DIR}/media-browser-state")
  set_tests_properties(media-browser PROPERTIES TIMEOUT 15)
  # The desk's SYNC line as Mini and Pocket read it (native/core/follow_sync.hpp).
  add_executable(deckboy-follow-sync-check tools/follow_sync_check.cpp)
  target_include_directories(deckboy-follow-sync-check PRIVATE native)
  add_test(NAME follow-sync COMMAND deckboy-follow-sync-check)
  set_tests_properties(follow-sync PROPERTIES TIMEOUT 15)
  # The tracker's music mode (native/core/music_tracker.hpp, music_engine.hpp,
  # poop_import.hpp): songs written and read back, and played into memory.
  add_executable(deckboy-music-tracker-check tools/music_tracker_check.cpp)
  target_include_directories(deckboy-music-tracker-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-music-tracker-check PRIVATE /W3 /EHsc /utf-8)
  else()
    target_compile_options(deckboy-music-tracker-check PRIVATE -Wall -Wextra -Wshadow -Werror)
    # GCC 12 at -O2 reports std::string operator+ on temporaries as an
    # overlapping memcpy (GCC bug 105651, fixed in 13): a false alarm in the
    # standard library's own code that -Werror turned into a failed build.
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 13)
      target_compile_options(deckboy-music-tracker-check PRIVATE -Wno-restrict)
    endif()
  endif()
  add_test(NAME music-tracker COMMAND deckboy-music-tracker-check ${CMAKE_SOURCE_DIR}/data/demos/tracker-demo.poop
           ${CMAKE_SOURCE_DIR}/data/demos/tracker-collage.poop)
  set_tests_properties(music-tracker PROPERTIES TIMEOUT 60)
  # The clip editor's sums: the notes found in a take, a stretch for each,
  # and how loud each one is to the ear (native/core/music_clip.hpp).
  add_executable(deckboy-music-clip-check tools/music_clip_check.cpp)
  target_include_directories(deckboy-music-clip-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-music-clip-check PRIVATE /W3 /EHsc /utf-8)
  else()
    target_compile_options(deckboy-music-clip-check PRIVATE -Wall -Wextra -Wshadow -Werror)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 13)
      target_compile_options(deckboy-music-clip-check PRIVATE -Wno-restrict)
    endif()
  endif()
  add_test(NAME music-clip COMMAND deckboy-music-clip-check)
  set_tests_properties(music-clip PROPERTIES TIMEOUT 60)
  # Two VST3s of Deckboy's own whose every sample is known (tools/test_vst3),
  # so hosting is checked on a runner with no plugins. Laid out as each platform
  # lays a VST3 out: a bare module on Windows, a bundle elsewhere. Point
  # DECKBOY_VST3_PATH at <build>/test-vst3 to use them. Never packaged.
  if(VST3_INCLUDE_DIR)
    foreach(_vst3_kind IN ITEMS 0 1)
      if(_vst3_kind EQUAL 0)
        set(_vst3_name "DeckboyTestDelay")
      else()
        set(_vst3_name "DeckboyTestSynth")
      endif()
      add_library(${_vst3_name} MODULE tools/test_vst3/test_plugin.cpp)
      target_include_directories(${_vst3_name} SYSTEM PRIVATE ${VST3_INCLUDE_DIR})
      target_compile_definitions(${_vst3_name} PRIVATE DECKBOY_TEST_VST3_SYNTH=${_vst3_kind})
      if(WIN32)
        set(_vst3_dir "${CMAKE_CURRENT_BINARY_DIR}/test-vst3")
        set(_vst3_suffix ".vst3")
        target_compile_definitions(${_vst3_name} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
      elseif(APPLE)
        set(_vst3_dir "${CMAKE_CURRENT_BINARY_DIR}/test-vst3/${_vst3_name}.vst3/Contents/MacOS")
        set(_vst3_suffix "")
      else()
        set(_vst3_arch "x86_64-linux")
        if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
          set(_vst3_arch "aarch64-linux")
        endif()
        set(_vst3_dir "${CMAKE_CURRENT_BINARY_DIR}/test-vst3/${_vst3_name}.vst3/Contents/${_vst3_arch}")
        set(_vst3_suffix ".so")
      endif()
      set_target_properties(${_vst3_name} PROPERTIES
        PREFIX "" SUFFIX "${_vst3_suffix}" CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON
        # The generator expression keeps Visual Studio from adding /Release.
        LIBRARY_OUTPUT_DIRECTORY "$<1:${_vst3_dir}>")
    endforeach()
  endif()
  # What a tracker channel goes through on its way out: effects, sends, the
  # master, and a VST3 that is late, slow, missing or crashes
  # (native/core/music_mixer.hpp, native/platform/music_rack.hpp).
  add_executable(deckboy-music-mixer-check tools/music_mixer_check.cpp native/platform/audio_plugin.cpp)
  target_include_directories(deckboy-music-mixer-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-music-mixer-check PRIVATE /W3 /EHsc /utf-8)
  endif()
  if(WIN32)
    target_compile_definitions(deckboy-music-mixer-check PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(deckboy-music-mixer-check PRIVATE shell32 ole32)
  elseif(APPLE)
    target_link_libraries(deckboy-music-mixer-check PRIVATE "-framework CoreFoundation")
  else()
    target_link_libraries(deckboy-music-mixer-check PRIVATE ${CMAKE_DL_LIBS})
  endif()
  if(VST3_INCLUDE_DIR)
    target_include_directories(deckboy-music-mixer-check SYSTEM PRIVATE ${VST3_INCLUDE_DIR})
    target_compile_definitions(deckboy-music-mixer-check PRIVATE DECKBOY_HAS_VST3=1)
    add_dependencies(deckboy-music-mixer-check DeckboyTestDelay DeckboyTestSynth)
    add_test(NAME music-mixer COMMAND deckboy-music-mixer-check ${CMAKE_CURRENT_BINARY_DIR}/test-vst3)
  else()
    add_test(NAME music-mixer COMMAND deckboy-music-mixer-check)
  endif()
  set_tests_properties(music-mixer PROPERTIES TIMEOUT 60)
  # Unicode's bidi conformance files against native/core/bidi.cpp. CI fetches
  # BidiTest.txt and BidiCharacterTest.txt for the Unicode version the tables
  # were generated from and runs this; see tools/bidi_check.cpp.
  # A child must not inherit another child's pipe (see the tool's header).
  add_executable(deckboy-spawn-race-check tools/spawn_race_check.cpp native/core/subprocess.cpp native/core/paths.cpp)
  target_include_directories(deckboy-spawn-race-check PRIVATE native)
  find_package(Threads REQUIRED)
  target_link_libraries(deckboy-spawn-race-check PRIVATE Threads::Threads)
  if(WIN32)
    target_compile_definitions(deckboy-spawn-race-check PRIVATE NOMINMAX)
  endif()
  add_test(NAME spawn-race COMMAND deckboy-spawn-race-check)
  # Headless encode-capacity decision/progress regression; no encoder load in CTest.
  add_executable(deckboy-encode-capacity-check tools/encode_capacity_check.cpp native/core/subprocess.cpp native/core/paths.cpp)
  target_include_directories(deckboy-encode-capacity-check PRIVATE native)
  target_link_libraries(deckboy-encode-capacity-check PRIVATE Threads::Threads)
  if(WIN32)
    target_compile_definitions(deckboy-encode-capacity-check PRIVATE NOMINMAX)
  endif()
  add_test(NAME encode-capacity COMMAND deckboy-encode-capacity-check)
  set_tests_properties(encode-capacity PROPERTIES TIMEOUT 15)


  add_executable(deckboy-bidi-check tools/bidi_check.cpp native/core/bidi.cpp)
  target_include_directories(deckboy-bidi-check PRIVATE native)

  add_executable(deckboy-broadcast-check
    tools/broadcast_check.cpp
    native/platform/ptp_client.cpp
    native/platform/st2110_output.cpp
    native/platform/nmos_node.cpp
    native/platform/nmos_mdns.cpp
    native/platform/decklink.cpp)
  target_include_directories(deckboy-broadcast-check PRIVATE native)
  target_link_libraries(deckboy-broadcast-check PRIVATE Threads::Threads)
  if(DECKBOY_SANITIZE_BROADCAST_CHECK AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(deckboy-broadcast-check PRIVATE -fsanitize=address,undefined
      -fno-sanitize-recover=undefined -fno-omit-frame-pointer)
    target_link_options(deckboy-broadcast-check PRIVATE -fsanitize=address,undefined)
  endif()
  if(WIN32)
    target_compile_definitions(deckboy-broadcast-check PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(deckboy-broadcast-check PRIVATE ws2_32 iphlpapi)
  endif()
  add_test(NAME broadcast COMMAND deckboy-broadcast-check)
  set_tests_properties(broadcast PROPERTIES TIMEOUT 30)
  # Destination syntax and sACN fallback only: this check opens no sockets.
  add_executable(deckboy-dmx-destination-check tools/dmx_destination_check.cpp)
  target_include_directories(deckboy-dmx-destination-check PRIVATE native)
  if(WIN32)
    target_compile_definitions(deckboy-dmx-destination-check PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(deckboy-dmx-destination-check PRIVATE ws2_32 iphlpapi)
  endif()
  if(MSVC)
    target_compile_options(deckboy-dmx-destination-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-dmx-destination-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME dmx-destination COMMAND deckboy-dmx-destination-check)
  set_tests_properties(dmx-destination PROPERTIES TIMEOUT 15)
  add_executable(deckboy-nmos-mdns-check tools/nmos_mdns_check.cpp
    native/platform/nmos_mdns.cpp native/platform/nmos_node.cpp)
  target_include_directories(deckboy-nmos-mdns-check PRIVATE native)
  target_link_libraries(deckboy-nmos-mdns-check PRIVATE Threads::Threads)
  if(WIN32)
    target_compile_definitions(deckboy-nmos-mdns-check PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(deckboy-nmos-mdns-check PRIVATE ws2_32 iphlpapi)
  endif()
  if(DECKBOY_SANITIZE_BROADCAST_CHECK AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(deckboy-nmos-mdns-check PRIVATE -fsanitize=address,undefined
      -fno-sanitize-recover=undefined -fno-omit-frame-pointer)
    target_link_options(deckboy-nmos-mdns-check PRIVATE -fsanitize=address,undefined)
  endif()
  add_test(NAME nmos-mdns-packets COMMAND deckboy-nmos-mdns-check)
  add_test(NAME nmos-mdns-loopback COMMAND deckboy-nmos-mdns-check --loopback)
  set_tests_properties(nmos-mdns-packets nmos-mdns-loopback PROPERTIES TIMEOUT 15)
  add_test(NAME nmos-registration-loopback COMMAND deckboy-nmos-mdns-check --registration)
  set_tests_properties(nmos-registration-loopback PROPERTIES TIMEOUT 30)
endif()

if(BUILD_TESTING)
  # The DJ decks' crossfader law and isolator EQ on sine waves: header-only.
  add_executable(deckboy-dj-mix-check tools/dj_mix_check.cpp)
  target_include_directories(deckboy-dj-mix-check PRIVATE native)
  add_test(NAME dj-mix COMMAND deckboy-dj-mix-check)
endif()

if(BUILD_TESTING)
  # The DJ decks' tempo finder on made-up tracks with known answers: header-only.
  add_executable(deckboy-tempo-detect-check tools/tempo_detect_check.cpp)
  target_include_directories(deckboy-tempo-detect-check PRIVATE native)
  add_test(NAME tempo-detect COMMAND deckboy-tempo-detect-check)
endif()

if(BUILD_TESTING)
  # Beat-held TAKE identity and cancellation without an SDL clock or media.
  add_executable(deckboy-quantised-take-check tools/quantised_take_check.cpp)
  target_include_directories(deckboy-quantised-take-check PRIVATE native)
  add_test(NAME quantised-take COMMAND deckboy-quantised-take-check)
endif()

if(BUILD_TESTING)
  # A scoreboard feed's shapes (JSON, XML, CSV, lines) read into named fields,
  # and {{...}} filled in a lower third's words: core/score_feed.hpp alone.
  add_executable(deckboy-score-feed-check tools/score_feed_check.cpp)
  target_include_directories(deckboy-score-feed-check PRIVATE native)
  add_test(NAME score-feed COMMAND deckboy-score-feed-check)

  if(DECKBOY_HTTPS)
    # The desk's own certificate for HTTPS, and the relay (with --serve, which
    # tools/check_https.py drives with Python's TLS client).
    add_executable(deckboy-web-tls-check tools/web_tls_check.cpp native/core/web_tls.cpp)
    target_include_directories(deckboy-web-tls-check PRIVATE native)
    target_compile_definitions(deckboy-web-tls-check PRIVATE DECKBOY_HTTPS=1)
    target_link_libraries(deckboy-web-tls-check PRIVATE mbedtls mbedx509 mbedcrypto)
    if(WIN32)
      target_link_libraries(deckboy-web-tls-check PRIVATE ws2_32)
    else()
      find_package(Threads REQUIRED)
      target_link_libraries(deckboy-web-tls-check PRIVATE Threads::Threads)
    endif()
    add_test(NAME web-tls COMMAND deckboy-web-tls-check)
  endif()

  # Domain-only parameter contract: no main.cpp, media engine or shader compiler.
  add_executable(deckboy-numeric-params-check tools/numeric_params_check.cpp native/core/utils.cpp)
  add_dependencies(deckboy-numeric-params-check deckboy_generate_version)
  target_include_directories(deckboy-numeric-params-check PRIVATE native "${CMAKE_CURRENT_BINARY_DIR}/generated" ${DECKBOY_SDL_INCLUDE_DIRS})
  target_link_libraries(deckboy-numeric-params-check PRIVATE Threads::Threads ${DECKBOY_SDL_TARGET} ${DECKBOY_SDL_LINK_LIBS})
  target_link_directories(deckboy-numeric-params-check PRIVATE ${DECKBOY_SDL_LINK_DIRS})
  if(MSVC)
    target_compile_definitions(deckboy-numeric-params-check PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    target_compile_options(deckboy-numeric-params-check PRIVATE /W3 /we4456 /we4457 /we4458 /we4189)
  else()
    target_compile_options(deckboy-numeric-params-check PRIVATE -Wall -Wextra -Wshadow)
  endif()
  add_test(NAME numeric_params COMMAND deckboy-numeric-params-check)

  # Luminance matte reference and prepared asset retention are CPU-only
  # tests of the exact production contract; GPU playout is separately gated.
  add_executable(deckboy-matte-reference-check tools/matte_wipe_check.cpp)
  target_include_directories(deckboy-matte-reference-check PRIVATE native)
  add_test(NAME matte-reference COMMAND deckboy-matte-reference-check)
  add_executable(deckboy-matte-asset-check tools/matte_asset_check.cpp native/engine/isf.cpp)
  target_include_directories(deckboy-matte-asset-check PRIVATE native)
  target_link_libraries(deckboy-matte-asset-check PRIVATE Threads::Threads)
  if(MSVC)
    target_compile_definitions(deckboy-matte-asset-check PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
  endif()
  add_test(NAME matte-asset COMMAND deckboy-matte-asset-check "${CMAKE_CURRENT_SOURCE_DIR}/tools/isf_tests/imported_texture.png")
  set_tests_properties(matte-reference matte-asset PROPERTIES TIMEOUT 15)

  # The shader import boundary works with compiler support off, too. No SDL or GPU.
  add_executable(deckboy-isf-parser-check tools/isf_parser_check.cpp native/engine/isf.cpp)
  target_include_directories(deckboy-isf-parser-check PRIVATE native)
  target_link_libraries(deckboy-isf-parser-check PRIVATE Threads::Threads)
  if(MSVC)
    target_compile_definitions(deckboy-isf-parser-check PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
  endif()
  add_test(NAME isf-parser COMMAND deckboy-isf-parser-check "${CMAKE_CURRENT_BINARY_DIR}/isf-parser-oversize.fs"
    "${CMAKE_CURRENT_SOURCE_DIR}/tools/isf_tests/imported_texture.fs")
  set_tests_properties(isf-parser PROPERTIES TIMEOUT 15)
  add_executable(deckboy-isf-cache-check tools/isf_cache_check.cpp)
  target_include_directories(deckboy-isf-cache-check PRIVATE native)
  target_link_libraries(deckboy-isf-cache-check PRIVATE Threads::Threads)
  add_test(NAME isf-cache COMMAND deckboy-isf-cache-check)
  set_tests_properties(isf-cache PROPERTIES TIMEOUT 15)
endif()

# Silent multitrack fixture runner, also usable by CI without an audio device.
if(BUILD_TESTING AND DECKBOY_INPROC_DECODE_ACTIVE)
  add_executable(deckboy-audio-decode-check tools/audio_decode_check.cpp
    native/engine/libav_decoder.cpp native/engine/hap_decoder.cpp)
  target_include_directories(deckboy-audio-decode-check PRIVATE native
    "${CMAKE_CURRENT_BINARY_DIR}/generated" ${DECKBOY_AVCODEC_INCLUDE_DIR} ${DECKBOY_SDL_INCLUDE_DIRS})
  target_compile_definitions(deckboy-audio-decode-check PRIVATE DECKBOY_INPROC_DECODE=1)
  add_dependencies(deckboy-audio-decode-check deckboy_generate_version)   # constants.hpp includes the generated version (a parallel build raced it)
  target_link_libraries(deckboy-audio-decode-check PRIVATE
    ${DECKBOY_SDL_TARGET} ${DECKBOY_SDL_LINK_LIBS}
    ${DECKBOY_AVCODEC_LIBRARY} ${DECKBOY_AVFORMAT_LIBRARY} ${DECKBOY_AVUTIL_LIBRARY}
    ${DECKBOY_AVFILTER_LIBRARY} ${DECKBOY_SWSCALE_LIBRARY} ${DECKBOY_SWRESAMPLE_LIBRARY})
  if(WIN32)
    target_compile_definitions(deckboy-audio-decode-check PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    target_link_libraries(deckboy-audio-decode-check PRIVATE d3d11 dxgi)
  elseif(APPLE)
    target_link_libraries(deckboy-audio-decode-check PRIVATE "-framework CoreVideo")
  endif()
  if(MSVC)
    target_compile_options(deckboy-audio-decode-check PRIVATE /EHsc /utf-8)
  endif()
  # The scratch copy and the deck that plays it, on a clip it makes itself.
  add_executable(deckboy-scratch-deck-check tools/scratch_deck_check.cpp
    native/engine/scratch_deck.cpp native/engine/scratch_copy.cpp
    native/engine/direction_inproc.cpp
    native/engine/libav_decoder.cpp native/engine/hap_decoder.cpp)
  target_include_directories(deckboy-scratch-deck-check PRIVATE native
    "${CMAKE_CURRENT_BINARY_DIR}/generated" ${DECKBOY_AVCODEC_INCLUDE_DIR} ${DECKBOY_SDL_INCLUDE_DIRS})
  target_compile_definitions(deckboy-scratch-deck-check PRIVATE DECKBOY_INPROC_DECODE=1)
  add_dependencies(deckboy-scratch-deck-check deckboy_generate_version)
  target_link_libraries(deckboy-scratch-deck-check PRIVATE
    ${DECKBOY_SDL_TARGET} ${DECKBOY_SDL_LINK_LIBS}
    ${DECKBOY_AVCODEC_LIBRARY} ${DECKBOY_AVFORMAT_LIBRARY} ${DECKBOY_AVUTIL_LIBRARY}
    ${DECKBOY_AVFILTER_LIBRARY} ${DECKBOY_SWSCALE_LIBRARY} ${DECKBOY_SWRESAMPLE_LIBRARY})
  if(WIN32)
    target_compile_definitions(deckboy-scratch-deck-check PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    target_link_libraries(deckboy-scratch-deck-check PRIVATE d3d11 dxgi)
  elseif(APPLE)
    target_link_libraries(deckboy-scratch-deck-check PRIVATE "-framework CoreVideo")
  endif()
  if(MSVC)
    target_compile_options(deckboy-scratch-deck-check PRIVATE /EHsc /utf-8)
  endif()
  add_test(NAME scratch-deck COMMAND deckboy-scratch-deck-check "${CMAKE_CURRENT_BINARY_DIR}/scratch-deck-check")
endif()

# Cue-local loop timeline arithmetic, independent of decoder or device.
if(BUILD_TESTING)
  add_executable(deckboy-loop-region-check tools/loop_region_check.cpp)
  target_include_directories(deckboy-loop-region-check PRIVATE native)
  add_test(NAME loop-region COMMAND deckboy-loop-region-check)
  # Every picture once, in order, from an output into a recording.
  add_executable(deckboy-record-frame-queue-check tools/record_frame_queue_check.cpp)
  target_include_directories(deckboy-record-frame-queue-check PRIVATE native)
  add_test(NAME record-frame-queue COMMAND deckboy-record-frame-queue-check)
  # A late tick costs no picture; a lost refresh costs one.
  add_executable(deckboy-cadence-correction-check tools/cadence_correction_check.cpp)
  target_include_directories(deckboy-cadence-correction-check PRIVATE native)
  add_test(NAME cadence-correction COMMAND deckboy-cadence-correction-check)
  # A clip taken up again after a restart is put where it should be.
  add_executable(deckboy-resume-catch-up-check tools/resume_catch_up_check.cpp)
  target_include_directories(deckboy-resume-catch-up-check PRIVATE native)
  add_test(NAME resume-catch-up COMMAND deckboy-resume-catch-up-check)
  find_package(Threads REQUIRED)
  add_executable(deckboy-record-room-check tools/record_room_check.cpp)
  target_include_directories(deckboy-record-room-check PRIVATE native)
  target_link_libraries(deckboy-record-room-check PRIVATE Threads::Threads)
  add_test(NAME record-room COMMAND deckboy-record-room-check)
  add_executable(deckboy-loop-seam-commit-check tools/loop_seam_commit_check.cpp)
  target_include_directories(deckboy-loop-seam-commit-check PRIVATE native)
  target_link_libraries(deckboy-loop-seam-commit-check PRIVATE Threads::Threads)
  add_test(NAME loop-seam-commit COMMAND deckboy-loop-seam-commit-check)
  set_tests_properties(loop-seam-commit PROPERTIES TIMEOUT 15)
endif()
if(BUILD_TESTING AND DECKBOY_INPROC_DECODE_ACTIVE)
  add_executable(deckboy-loop-region-decode-check tools/loop_region_decode_check.cpp
    native/engine/libav_decoder.cpp native/engine/hap_decoder.cpp)
  target_include_directories(deckboy-loop-region-decode-check PRIVATE native
    "${CMAKE_CURRENT_BINARY_DIR}/generated" ${DECKBOY_AVCODEC_INCLUDE_DIR} ${DECKBOY_SDL_INCLUDE_DIRS})
  target_compile_definitions(deckboy-loop-region-decode-check PRIVATE DECKBOY_INPROC_DECODE=1)
  add_dependencies(deckboy-loop-region-decode-check deckboy_generate_version)
  target_link_libraries(deckboy-loop-region-decode-check PRIVATE Threads::Threads
    ${DECKBOY_SDL_TARGET} ${DECKBOY_SDL_LINK_LIBS}
    ${DECKBOY_AVCODEC_LIBRARY} ${DECKBOY_AVFORMAT_LIBRARY} ${DECKBOY_AVUTIL_LIBRARY}
    ${DECKBOY_AVFILTER_LIBRARY} ${DECKBOY_SWSCALE_LIBRARY} ${DECKBOY_SWRESAMPLE_LIBRARY})
  if(WIN32)
    target_compile_definitions(deckboy-loop-region-decode-check PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    target_link_libraries(deckboy-loop-region-decode-check PRIVATE d3d11 dxgi)
  elseif(APPLE)
    target_link_libraries(deckboy-loop-region-decode-check PRIVATE "-framework CoreVideo")
  endif()
  if(MSVC)
    target_compile_options(deckboy-loop-region-decode-check PRIVATE /EHsc /utf-8)
  endif()
  find_program(DECKBOY_REGION_TEST_FFMPEG ffmpeg)
  if(DECKBOY_REGION_TEST_FFMPEG)
    add_test(NAME loop-region-decode COMMAND "${CMAKE_COMMAND}"
      "-DFFMPEG=${DECKBOY_REGION_TEST_FFMPEG}"
      "-DCHECKER=$<TARGET_FILE:deckboy-loop-region-decode-check>"
      "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/loop-region-decode-fixtures"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/tools/run_loop_region_decode.cmake")
    set_tests_properties(loop-region-decode PROPERTIES TIMEOUT 90)
  endif()
endif()

if(BUILD_TESTING)
  add_executable(deckboy-karasoka-check tools/karasoka_check.cpp)
  target_include_directories(deckboy-karasoka-check PRIVATE native)
  if(MSVC)
    target_compile_options(deckboy-karasoka-check PRIVATE /W4 /WX)
  else()
    target_compile_options(deckboy-karasoka-check PRIVATE -Wall -Wextra -Wshadow -Werror)
  endif()
  add_test(NAME karasoka COMMAND deckboy-karasoka-check)
endif()

if(BUILD_TESTING)
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  add_test(NAME karasoka-catalogues COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_karasoka_catalogues.py")
  add_test(NAME karasoka-table-art COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_karasoka_table.py")
  add_test(NAME karasoka-portraits COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_karasoka_portraits.py")
endif()
