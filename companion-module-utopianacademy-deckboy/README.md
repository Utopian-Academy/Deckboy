# companion-module-utopianacademy-deckboy

Bitfocus Companion module for [Deckboy](https://github.com/Utopian-Academy/Deckboy).

This checkout documents module 1.3.0. The latest released Deckboy bundle may
contain an earlier module; the new controls described here are source features,
not an announcement of released availability.

This replaces the older *Generic TCP/UDP* recipe in [`docs/streamdeck/`](../docs/streamdeck/).
That recipe could only push commands one way, so a Stream Deck key never knew
whether the cue it fired actually went live. This module polls Deckboy's
`STATUS` reply, so buttons carry **tally, transport state, output health and a
countdown**.

---

## Install

Until this is published in Companion's module store, it loads as a developer
module — and every [Deckboy release](https://github.com/Utopian-Academy/Deckboy/releases/latest)
ships it ready to run, with its dependencies already inside. Nothing to build.

1. Download **`Deckboy-companion-module-<version>.zip`** from the latest release.
2. Unzip it somewhere permanent — not Downloads, because Companion reads it every
   time it starts.
3. In Companion, set **Settings → Developer modules path** to the folder that
   *contains* the unzipped `Deckboy-companion-module-<version>` folder.
4. Restart Companion, then add a connection and search for **Deckboy**.

The zip carries an `INSTALL.txt` with the same steps.

### From source

If you are working on the module itself:

```
npm install         # once, to pull @companion-module/base
npm test            # parser and wiring tests, no Companion needed
```

Needs **Node 26** — the manifest declares the `node26` runtime, as Bitfocus's
module template v2.1 does, and `@companion-module/base` 2.x declares
`engines.node ^22.20 || ^26.5`.

Then point the developer modules path at the folder that *contains* this one.

## Connect

| Field | Default | Notes |
|-------|---------|-------|
| Deckboy IP address | `127.0.0.1` | The machine running Deckboy |
| Port | `5510` | Must match Settings → Control → Companion / OSC port |
| Status poll interval | `250 ms` | Lower = smoother countdowns |

> **Deckboy listens on localhost only until you set Settings → Control →
> Listen on to ALL INTERFACES.** Until then only a Companion instance on the same machine can
> connect — a remote Companion will sit at "connection refused". The module says
> so in its error status rather than leaving you guessing.
>
> On Windows, also check that the port isn't inside a WinNAT excluded range
> (`netsh int ipv4 show excludedportrange protocol=tcp`). Deckboy toasts
> `COMPANION PORT n UNAVAILABLE` when this bites.

## Actions

Transport (`Take`, `GO`, `Play`, `Pause`, `Stop`, `Rerack`, `Skip ±`), cue
selection (`Select`/`Take` by number, `Goto` by id or name), `Seek`, levels
(master volume, master dimmer, deck fader), `Loop`, `Shuffle`, output control
(`on/off`, `fullscreen`, `send to display`), `Clear`, `Blackout`, `PANIC`, and
find (`set token`, `next`, `previous`, `take match`). The 1.3.0 source also includes the DJ
decks' EQ, tempo and sync, turntables, the music tracker's mixer, scores by
hand, end actions and AI upscaling. Every action is in
[`companion/HELP.md`](companion/HELP.md).

Every deck-targeted action takes a **Deck** number, where `0` means "whichever
deck has focus"; a button that names its deck acts on that deck regardless of
what the operator last touched. Deckboy runs one deck, or two crossfaded into one programme in
VJ mode, so in practice that is deck 1, or 1 and 2. A different deck on each
output — multi-deck, multi-output playback — is coming in Super Deckboy, and the
module already addresses decks by number so it will not need to change.

Anything not covered has a **Custom command** action that sends a raw Deckboy
command — the full vocabulary is in the manual under
[Remote Control](https://utopian-academy.github.io/Deckboy/manual.html#remote-control).

## Feedbacks

| Feedback | Use |
|----------|-----|
| Deck transport state | Green while playing, amber while paused |
| Deck has a cue live | Red on the Take button while something is on air |
| Specific cue is live | Per-cue **tally** — red on the button that is on air |
| Specific cue is selected | Green on the previewed/next cue |
| Deck remaining below threshold | The "wrap it up" warning |
| Output armed | Green while the output is on |
| Output health | Catch an output that lost its display or dropped fullscreen |
| Blackout active | Red while blacked out |
| VJ mode / crossfader sound | What the VJ bar is doing |
| DJ: an EQ band is killed | Red while that band is out |
| Turntable state | Held, a turntable, or following a control record |
| Music tracker is playing | Green while the song or a pattern plays |
| Deckboy unreachable | The surface shows the desk is deaf, not silently dead |

## Variables

Global: `connected`, `version`, `focused_deck`, `deck_count`, `output_count`,
`master_volume`, `master_dimmer`, `blackout`, `panic_profile`, `find_token`,
`find_matches`, `vj`, `vj_mix`, `vj_sound`, `vj_bpm`, `tracker`.

Per deck (1–16): `deckN_name`, `deckN_status`, `deckN_cue`, `deckN_cue_id`,
`deckN_selected`, `deckN_active`, `deckN_position`, `deckN_duration`,
`deckN_remaining`, `deckN_remaining_seconds`, `deckN_volume`, `deckN_raster`,
`deckN_audio_device`, `deckN_timecode`, `deckN_eq_low`, `deckN_eq_mid`,
`deckN_eq_high`, `deckN_bpm`, `deckN_turntable`.

Per output (1–16; every output carries the same programme, or a presenter view):
`outputN_name`, `outputN_enabled`, `outputN_health`,
`outputN_type`, `outputN_display`, `outputN_fps`.

`deckN_remaining` is derived by the module (Deckboy reports position and
duration, not remaining) — it is what most operators actually want on a button:

```
$(deckboy:deck1_cue)
$(deckboy:deck1_remaining)
```

## Presets

Drag-and-drop buttons that arrive with their feedbacks already wired:
**Transport** (take/go/pause/stop/rerack/skip/select), **Status** (now-playing
with countdown, connection watchdog), **Output** (on-off, fullscreen, clear,
blackout, PANIC), **Cues** (a cue button with tally — duplicate it and change
the cue number), **DJ** (EQ kills, sync, hold the record), **Music tracker** and
**Sutekh and Swirl**.

## Licence

MIT. The module is also published at
[bitfocus/companion-module-utopianacademy-deckboy](https://github.com/bitfocus/companion-module-utopianacademy-deckboy).
