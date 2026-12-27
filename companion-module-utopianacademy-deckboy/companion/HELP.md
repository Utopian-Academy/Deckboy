## Deckboy

Controls [Deckboy](https://github.com/Utopian-Academy/Deckboy), a free, open-source cue deck for
theatre, live events and broadcast. Buttons carry **tally, transport state, output health and a
countdown**, because the module polls Deckboy's status rather than only sending commands.

### Connect

| Field                | Default     | Notes                                                             |
| -------------------- | ----------- | ----------------------------------------------------------------- |
| Deckboy IP address   | `127.0.0.1` | The machine running Deckboy                                       |
| Port                 | `5510`      | Must match Deckboy's **Settings → Control → Companion / OSC port** |
| Status poll interval | `250 ms`    | Lower = smoother countdowns                                       |
| Passphrase           | empty       | Only if Deckboy has a **Companion passphrase** set (see Security) |

Deckboy accepts connections from its own machine only, until you open **Settings → Control** and
set **Listen on** to **ALL INTERFACES** (the REMOTE CONTROL card). To control it from Companion on
another computer, do that and add the computer under **Trusted controllers**, on the same card.

### Actions

- **Transport:** Take, GO, Play, Pause, Stop, Rerack, Skip forward / back, Seek
- **Cues:** Select or Take by number, Goto by id or name
- **Levels:** master volume, master dimmer, deck fader
- **Audio routing:** patch a playlist to a named output (Deckboy's **Settings → Audio → OUTPUTS**)
  at a level or off; the output limiter on or off; bypass a device's output effects for an A/B
- **Playback:** Loop, Shuffle
- **Outputs:** on/off, fullscreen, send to display, Clear, Blackout, PANIC
- **Show:** Take all playlists, run a dashboard tile (and the sequence on it), run or stop a sequence
- **Find:** set token, next, previous, take match
- **VJ:** VJ mode, crossfader, blend mode, tap tempo, tempo, quantised takes (the next beat, or the next 1, 2 or 4 bars), Ableton Link, deck assignment
- **Effects:** add, amount, parameter (A to F), parameter LFO, choice (Melt's direction and
  material, which includes `liquid`, and Tape's speed and interference, by name), colour (with Companion's colour picker: a
  strobe's flash, the edges line, or the hue Colour and Colour Replace use; Deckboy 0.99.423 or later),
  clear the chain; copy or paste a chain.
  An effect is added by its name: `levels`, `curves`, `colour`, `colour_replace`, `blur`,
  `sharpen`, `glow`, `mirror`, `mosaic`, `edges`, `luma_key`, `strobe`, `melt`, `tape`, `circuit_bend`, and the rest listed in the
  manual under Per-Cue Effects
- **Audio effects:** add, amount, bypass, remove, clear the chain
- **Sources:** code source expression; video synth text mode, glyphs and phrases
- **Music tracker:** play or stop its song; mute or solo a channel; a fader of its mixer; an effect
  in one of its chains on or off, sound or picture
- **Custom command:** sends any Deckboy command. The full list is in the manual under
  [Remote Control](https://utopian-academy.github.io/Deckboy/manual.html#remote-control).

Deck actions take a **Deck** number. `0` means whichever deck has focus; a button that names its
deck always acts on that deck, and leaves focus where it was.

New in 1.3.0, for the Deckboy version after 0.99.437:

- **DJ:** kill a playlist's bass, mid or treble and bring it back with the same button, set a band's
  level, or put the EQ flat. Find a track's tempo, halve, double or set it, and sync it to the VJ
  tempo. Choose what the VJ crossfader does to the sound.
- **Turntable:** make a playlist a record, hold it while a button is down and let go when it comes
  up, nudge it, change its look, and follow a control record or not (decks A and B, set up on the
  desk under NEEDLE).
- **Music tracker:** pan, sends, the song's tempo, and what the desk shows: pattern, effects or
  mixer.
- **Scores:** set a field such as Home Score by hand, over the scoreboard, and go back to the
  scoreboard.
- **End action:** what the selected cue does at its end, **Goto** a cue included.
- **AI upscale:** a sharper, bigger copy of the selected clip.
- **Encoder:** convert the selected cues or every clip that needs it, say what the copies are for, use
  a preset, pause or cancel the queue, and put a cue back on its original file.
- **Room:** place the sound on a deck in the room, at once or in a glide, and set how wide it is.
- **Live upscale:** the graphics card sharpens the selected clip as it plays.
- **Routing map**, the panel a **Scopes screen** shows, an LFO on **one Sutekh machine's own
  control**, and **the little companion** (quiet for the show, for one).

New for Deckboy 0.99.425 and later (Multiview windows can also show the Scopes):

- **Multiview:** on or off, the layout, and what each window shows.
- **Motion:** on or off.
- **Mask:** put a mask on or take it off, invert it, set its opacity. Use the mask id, for example `m1`.
- **Slice:** turn a slice on or off, on the output selected in Deckboy.
- **Screens window:** open or close it.
- **Draw:** undo, clear, and how the drawing plays.
- **MIDI map:** add a ready-made map for a controller.
- **Lessons** and **Bug Swat:** open the lesson list, or start the game.

New for Deckboy 0.99.428:

- **Direction:** play the selected video cue forward, in reverse, or bounce. Reverse and bounce play a copy that Deckboy makes first.
- **Datamosh:** flip the Datamosh look on the selected cue.
- **VJ Ableton Link:** join, leave or toggle the Link session. VJ quantise now waits for the next beat, or 1, 2 or 4 bars.
- **Shader:** load a `.fs` (ISF) file as a cue (only when Companion runs on the Deckboy computer), set an input of the selected shader cue, or give a number input an LFO.
- **Lumia:** set any control of the selected Lumia cue, or give a slider an LFO.
- **Illusion:** set any control of the selected Illusion cue (shape, form, flow, palette, sizes, colours, rotation), or give a slider an LFO.
- **Layer styles:** switch a style on the selected picture cue (border, shadow, glow, corners, inner shadow, inner glow, bevel, overlay, gradient), set its numbers or colours, or clear them all.
- **Outputs:** give an output its own transition (the playlist's, cut, or a dissolve or dip with a time), and choose which output the desk's monitor shows.
- **Group cues, spoken countdown, crew pages, INFO:** make or ungroup a group and set how it plays; switch the spoken countdown and the crew pages on or off; open, close or toggle INFO. The crew pages need a crew passphrase of 8 or more characters, set in Deckboy first; until then Deckboy refuses to switch them on.
- **A/V Sync:** add the A/V Sync test card (a white frame and a 1 kHz burst once a second, then an L and an R ident tone); show or hide the A/V SYNC analyser, which shows how far the focused playlist's sound is from its picture (+ is sound late); measure again, or keep measuring with the screen shut. Needs Deckboy 0.99.434 or later.
- **Output: no screen (feeds only):** an output with no window on any display, only feeding NDI, Spout, DeckLink or ST 2110, at its own size and rate (or put it on a screen again). Needs Deckboy 0.99.435 or later.
- **Sutekh Time Tunneller:** add a cue: a video synthesiser that travels through 29 machines of video synthesis, 1962 to 2026, and never cuts between two. For the selected Sutekh cue: go to a machine, or set where a journey starts and ends (picked by name); set Travel, Linger, Glide, Speed, Scale, Colour, Feedback, Listens or Brightness (0 to 100); there and back on or off; detail coarse, normal or fine; or give Machine or a slider an LFO. Needs Deckboy 0.99.436 or later. Set one machine's own control (0 to 100, 50 as built, by its name in the desk's MACHINE section), or reset a machine or all of them: Deckboy 0.99.437 or later.
- **Swirl:** the mode of the selected Swirl cue (Swirl, **Strata** and **Paint**, which need Deckboy 0.99.436 or later, or the new **Echo**, which needs the version after 0.99.437), its palette, or any of its numbers (speed, twist, pixels, colour, zoom, flow, centre, bands). A value outside a control's range is not sent; the log says why.
- **Wiggle:** the selected picture bobs and tilts. **Rotation: spin** turns it round and round with its oscillator.
- **Pro Player:** play, pause, go to IN or OUT, step, set the speed (0.0001x to 10x) or seek, on the Pro Player layout's PREVIEW or PROGRAM player; set the preview's IN and OUT.
- **LFO settings** include the amount (for Pulse, Spring, Stairs, Stutter and Clock) and spin (for angles).
- **Voice:** make the selected Voice cue say a text, pick its character, words or sounds, and set pitch, size and breath for the `CUSTOM` character.
- **Captions:** live captions on or off, what they listen to, which outputs show them, lines and size. Make captions for the selected cue. Subtitles on the live cue on or off.
- **Pad:** the phone's X/Y pad. Put it at a point, let go, hold or latch, and set which controls it moves.
- **Render to file:** open or close the Render window, or cancel a running render. Deckboy starts a render only from its own computer, so there is no Start action.
- **Edge blend:** set a whole row of projectors in one press.
- **Surf:** throw a beach thing or a cue in, a new beach, clear the water, music on or off, and the sky (day, sunset, night).
- **Mega Ripple:** drop rings into every Mega Ripple on air.
- **Output mirror:** mirror the focused output horizontally, vertically, both, or off.
- **Desk layout:** switch to a saved layout by name. **Rename playlist:** name the focused playlist.

Some commands work only on the Deckboy computer itself, for safety: `RENDER START`, `SUBTITLE CONVERT`, `SHADER LOAD`, and the test commands (`CLICK`, `KEY`, `TYPE`, and others). The **Custom command** action cannot run them from another computer.

Deckboy does not report Link, Direction, Pad or Shader state in its status line yet, so these have actions but no feedbacks or variables.

### Feedbacks

| Feedback                       | Use                                                      |
| ------------------------------ | -------------------------------------------------------- |
| Deck transport state           | Green while playing, amber while paused                  |
| Deck has a cue live            | Red on the Take button while something is on air         |
| Specific cue is live           | Per-cue tally: red on the button that is on air          |
| Specific cue is selected       | Green on the next cue                                    |
| Deck remaining below threshold | The "wrap it up" warning                                 |
| Output armed                   | Green while the output is on                             |
| Output health                  | Shows an output that lost its display or left fullscreen |
| Blackout active                | Red while blacked out                                    |
| VJ mode is on                  | Green while VJ mode is on                                |
| VJ crossfader's sound is       | Which of off, smooth and cut is chosen                   |
| DJ: an EQ band is killed       | Red while that band is out                               |
| Turntable state                | Held, a turntable, or set to follow a control record     |
| Music tracker is playing       | Green while the song or a pattern plays                  |
| Deckboy unreachable            | Shows the connection is down                             |

The VJ, DJ, turntable and tracker ones need the Deckboy version after 0.99.437; on an older one
they stay dark.

### Variables

Global: `connected`, `version`, `focused_deck`, `deck_count`, `output_count`, `master_volume`,
`master_dimmer`, `blackout`, `panic_profile`, `find_token`, `find_matches`, `vj`, `vj_mix`,
`vj_sound`, `vj_bpm`, `tracker`.

Per deck (1–16): `deckN_name`, `deckN_status`, `deckN_cue`, `deckN_cue_id`, `deckN_selected`,
`deckN_active`, `deckN_position`, `deckN_duration`, `deckN_remaining`,
`deckN_remaining_seconds`, `deckN_volume`, `deckN_raster`, `deckN_audio_device`, `deckN_timecode`,
`deckN_eq_low`, `deckN_eq_mid`, `deckN_eq_high`, `deckN_bpm`, `deckN_turntable`,
`deckN_room`.

Per output (1–16): `outputN_name`, `outputN_enabled`, `outputN_health`, `outputN_type`,
`outputN_display`, `outputN_fps`.

A now-playing button with a countdown:

```
$(deckboy:deck1_cue)
$(deckboy:deck1_remaining)
```

### Presets

Ready-made buttons with their feedbacks already wired: **Transport**, **Status** (now playing
with countdown, connection watchdog), **Output** (on/off, fullscreen, clear, blackout, PANIC),
**Cues** (a cue button with tally; duplicate it and change the cue number), **DJ** (EQ kills, sync
and a hold-the-record button for decks 1 and 2, tap, VJ mode), **Music tracker** (play, loop, stop,
mute, solo), and **Sutekh and Swirl**
(add a Sutekh cue, travel or stay, go to 1962 or 2026, and Swirl's four modes).

### Security

With **Listen on** set to **ALL INTERFACES**, Deckboy answers its own machine and the machines in
**Settings → Control → Trusted controllers**, and refuses anyone else (**Last refused** names them,
with an **ALLOW** button). A **Companion passphrase** adds a second lock: a client on another machine must send
it before anything is answered, and this module sends it for you when the **Passphrase** field
is filled in. Five wrong passphrases end the connection.

Anything trusted can drive the show — take cues, black the output, run PANIC. On a venue or hotel
network, keep the trusted list short, set a passphrase, and leave **Listen on** at **LOCALHOST
ONLY** when Companion runs on the same machine.

Deckboy's **Encryption (HTTPS)** setting is for its web pages: the Web Monitor, phone control and
the crew pages. This module does not use them, so it connects the same with Encryption on or off.
Its own connection is not encrypted.

### If it will not connect

1. Is **Settings → Control → Listen on** set to **ALL INTERFACES**? It starts at **LOCALHOST
   ONLY**, and Deckboy is then reachable only from its own machine.
2. Is this computer in **Trusted controllers**? A refused one shows under **Last refused**.
3. If Deckboy has a passphrase, is the same one in this connection's **Passphrase** field? The
   connection says so when it is refused.
4. Does the port match **Settings → Control → Companion / OSC port**?
5. Can the machine reach it at all? Connect to the port by hand and type `HELP`; Deckboy prints
   its whole protocol. If that fails it is the network or a firewall, not this module.
6. Deckboy's own `--devices` prints the audio devices, displays and MIDI ports it can actually
   see, which separates a Deckboy fault from a machine that cannot see its hardware.
