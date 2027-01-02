# Deckboy local MCP look prototype (every switch starts OFF)
This is an isolated, bounded native-effect look lab. It is **not** a generic
remote control adapter or an integrated Deckboy show controller. A real MCP
stdio client can inspect a scratch look, append safe native effects, request
a single synthetic test-pattern PNG (separate image switch), and propose a
save (RAM-only). There is no network listener; no GUI, LAN, camera, capture,
audio or file access. No tool accepts a path, arbitrary command, URL,
live cue, OSC address or shell command.

## Why a separate boundary
Exact private Deckboy 988f source and blob evidence in the accompanying
audit: app_network.ipp controlPeerAllowed trusts 127/8 before trusted-list
checks, companionAuthLine permits local auth without passphrase, and existing
remote dispatcher's FX ADD/PARAM modify selected cue effects and can refresh
a live cue. Existing STATUS and snapshot controls are general operational
features, not an MCP least-privilege policy. Never forward raw MCP text as
Companion/OSC/TCP commands, even from localhost. Existing preset save can
overwrite if explicitly told; its ordinary save reads selected cue and
driver path, and ordinary preset load pushes a project undo snapshot.
The MCP-facing draft must never call those generic routes directly.

## Try the actual independent implementation
At repository root with a C++20 compiler:
```sh
g++ -std=c++20 -O2 -pthread tools/mcp_look_host.cpp -o tools/mcp_look_host
python3 tools/check_mcp_look.py tools/mcp_look_host
g++ -std=c++20 -O2 -pthread tools/mcp_look_session_check.cpp -o /tmp/mcp_look_check
/tmp/mcp_look_check
```
Default invocation of data/assistant/deckboy_look_mcp.py advertises no tools. A
local user can deliberately launch with --read for inspect-only,
--build for bounded scratch editing, --preview-image for a synthetic
native test-pattern PNG, --save-proposal for a RAM-only save proposal
(requires --build). These are startup switches outside MCP and cannot
be raised from a request. No listener, auto-discovery or persistent
credentials; stdio keeps this prototype isolated from browser/DNS rebinding.

MCP protocol: JSON-RPC initialization/list/tools call and ping only, no
resources, arbitrary commands, tool-provided paths, prompts or sampling.
64 KiB request limit, strict duplicate-key/argument validation, 20 tool
requests/s, eight allowlisted stateless native CPU effects, amount 0–0.8,
revision checks, 192×108 bounded synthetic image. Unknown tools and extra
arguments rejected. Host receives only typed tokens/numbers over a private
subprocess pipe. Its own native validation rejects malformed and unsupported
requests. Reset or owner policy revoke clears scratch and pending proposal.

## Required integrated App acceptance (not implemented here)
1. Settings > Control: separate session-only default-off MCP read, build,
   preview image, save proposal permissions. Local direct UI only; no remote
   trust inheritance, no passphrase/paths returned. Read-only default when
   explicitly launched. Never reuse OSC, Companion or phone credentials.
2. If Streamable HTTP is needed for interoperability, use fresh dedicated
   exact IPv4 127.0.0.1 bind and peer recheck (never all interfaces, no remote
   network setting inheritance), fixed exact Host and Origin allowlist,
   no CORS/wildcard/redirect, reject absent/incorrect capability token,
   rotate per session with OS CSPRNG and do not log secrets. Limit clients,
   request size, concurrency, lifetime; stop and clear queue on revoke/exit.
   Bind and malformed-peer tests remain required. **No HTTP listener exists
   in this prototype.** Prefer local stdio until these gates qualify.
3. Publish a sanitized main-thread read snapshot, not general STATUS JSON:
   explicit operator-selected visual cue/effect identifiers, no absolute
   paths, media names, live content, address, credentials, notes or logs.
   User-visible snapshot inclusion is a distinct policy decision.
4. Native App preview must consume a clone of the selected explicitly shared
   offscreen cue only; prohibit capture/live input, camera, microphone,
   desktop/program/screens and browser source. Separate user preview image
   toggle, one bounded image, no unsolicited streaming or saving. The current
   standalone native fixture is synthetic only.
5. Save proposal is immutable draft revision + local project edit revision
   + human-readable effect list/name. On local direct approval only, recheck
   revision, show lock, current selected cue offline status, metadata and
   compiled effect allowlist. For a new preset, serialize only draft effects,
   never driver/file paths. Atomic create-exclusive under user preset directory
   with existing name/slug collision checked, no overwrite/replace. No
   user/project data copied out. Record exact created preset identity and
   one owner undo record; undo only this newly created unchanged preset,
   never existing files, never global destructive action. A changed preset,
   stale project or failed transaction is refused without side effects.
   For cue application use the real pushUndoSnapshot once and refuse any
   on-air cue. Neither owner accept nor undo is exposed to MCP.
6. Actual integrated main-thread queue, shutdown/drain/revoke races, UI
   translations, RTL/font/layout, Windows/Linux/macOS linked acceptance and
   live-show unchanged/default-off must pass before shipping. No active
   diagnostics across network paths.

Inspired by Lumen Lab's local MCP ideas, inspected GPL-3.0
github.com/grahamton/Lumen-Lab at commit
62be6d0b976814bec6681a7f19ae320b6b9580c2. Its Rust MCP server binds
127.0.0.1 and checks local Host/Origin. This Deckboy implementation is
independently written; no Lumen Lab source copied or external provider.
