# Vendored: QR Code generator (Project Nayuki)

Source: https://github.com/nayuki/QR-Code-generator  (C++ edition, `cpp/`)

| | |
|---|---|
| Upstream tag | `v1.8.0` |
| Licence | MIT (header of each file) |
| Copied | 2026-10-04 |
| Files | `qrcodegen/qrcodegen.hpp`, `qrcodegen/qrcodegen.cpp` |
| SHA-256 | `.hpp b779c3b156cf7a57ce789d6fee4fc991ccc2913774d26c909d22bb8f26b2a793` |
| | `.cpp 1f3b3fcdac6954c32cf583ccd02ec9b5901f756a38c461acedc70be4a77d3757` |

Used by the Web Monitor's QR code (Settings). Same rule as above: byte-identical
to upstream, so a re-sync is a plain copy and the hashes above can be checked.

## Fetched at build time (not vendored)

`DECKBOY_ISF` (CMakeLists.txt, default ON) fetches these with FetchContent at pinned release tags. Nothing of them is copied into this repository.

| Library | Tag | Licence | Used for |
|---|---|---|---|
| glslang (KhronosGroup/glslang) | 16.2.0 | BSD-3-Clause, Apache-2.0 and other permissive parts | GLSL to SPIR-V for shader cues |
| SPIRV-Cross (KhronosGroup/SPIRV-Cross) | vulkan-sdk-1.4.350.1 | Apache-2.0 | SPIR-V to HLSL (Direct3D 11) and MSL (Metal) |

Both are compatible with GPL-3.0-or-later. Only their library targets are built (no tools, tests or optimiser).
---

# Vendored: Ableton Link (and the Asio it ships with)

Source: https://github.com/Ableton/link  (master, shallow clone, no release tag in the clone)

| | |
|---|---|
| Upstream commit | `4f5be9939bd6d016758f021aa91f44440171ef2d` (2026-11-10) |
| Asio | `modules/asio-standalone` submodule at `8806a6803cde7054c3049d3666d3ec36786568c5`, ASIO_VERSION 1.38.2 |
| Licence | Link: GPL-2.0-or-later (`link/LICENSE.md`, `link/GNU-GPL-v2.0.md`), which Deckboy's GPL-3.0 may carry. Asio: Boost Software Licence 1.0 (`link/asio/LICENSE_1_0.txt`) |
| Copied | 2026-11-14 |
| Where | `native/extras/link/include` (Link's `include/`, minus `ableton/test`), `native/extras/link/asio/include` (Asio's `include/`, minus `Makefile.am`) |
| Tree hash | SHA-256 of `find . -type f | sort | xargs sha256sum` run in `native/extras/link`: `4ed8d565c9c50a9db604b1a2d38a60d5955674be3395a3cde9c74f33ab140e3a` |

Header-only. Only `native/platform/link_session.cpp` includes it, with the
platform macros and the Asio namespace that Link's own CMake sets (see the
`ENABLE_LINK` block in CMakeLists.txt). Byte-identical to upstream apart from
the two paths left out. Asio's inline namespace is `link_asio_1_38_2`, so it
cannot clash with any other Asio in the process.
