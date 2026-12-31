#!/usr/bin/env python3
"""Give SDL's Direct3D 11 swap chains room for a queued frame.

SDL 3 makes every Direct3D 11 window two buffers. One of them is on the screen,
so the graphics card cannot begin the next picture until Windows has let go of
it, at the next refresh, and every frame has to be drawn in what is left of
that refresh. The second queued frame Deckboy asks for (applyOutputFrameLatency)
had no buffer to live in. Two laptops showed a 4K60 HDR10 clip at 56 to 59
pictures a second with the card a fifth busy, and one stretch at exactly 30
(2026-12-31).

SDL has no setting for it, so this edits vcpkg's recipe for SDL before it is
built: the number comes from the hint DECKBOY_D3D11_BUFFERS, 3 when unset.

    python tools/patch_vcpkg_sdl3.py vcpkg
"""
import pathlib
import sys

OLD = "swapChainDesc.BufferCount = 2;"
NEW = ('swapChainDesc.BufferCount = SDL_GetHint("DECKBOY_D3D11_BUFFERS") '
       '? (UINT)SDL_clamp(SDL_atoi(SDL_GetHint("DECKBOY_D3D11_BUFFERS")), 2, 8) : 3;')
MARK = "# Deckboy: swap chain buffers"


def main():
    port = pathlib.Path(sys.argv[1]) / "ports" / "sdl3" / "portfile.cmake"
    text = port.read_text(encoding="utf-8")
    if MARK in text:
        print("vcpkg's SDL is patched already")
        return 0
    start = text.index("vcpkg_from_github(")
    end = text.index("\n)", start) + 2
    edit = f"""

{MARK}
file(READ "${{SOURCE_PATH}}/src/render/direct3d11/SDL_render_d3d11.c" deckboy_d3d11)
string(FIND "${{deckboy_d3d11}}" [==[{OLD}]==] deckboy_found)
if(deckboy_found EQUAL -1)
  message(FATAL_ERROR "SDL's Direct3D 11 swap chain is not what tools/patch_vcpkg_sdl3.py expects: look at it again")
endif()
string(REPLACE [==[{OLD}]==] [==[{NEW}]==] deckboy_d3d11 "${{deckboy_d3d11}}")
file(WRITE "${{SOURCE_PATH}}/src/render/direct3d11/SDL_render_d3d11.c" "${{deckboy_d3d11}}")
"""
    port.write_text(text[:end] + edit + text[end:], encoding="utf-8", newline="\n")
    print(f"patched {port}: SDL's Direct3D 11 windows take their buffers from DECKBOY_D3D11_BUFFERS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
