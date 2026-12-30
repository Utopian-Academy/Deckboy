# Deckboy 🎬

<div align="center">

[![Download](https://img.shields.io/endpoint?url=https%3A%2F%2Fraw.githubusercontent.com%2FUtopian-Academy%2FDeckboy%2Fbadges%2Fversion.json%3Frefresh%3D0.99.428-current&cacheSeconds=300&label=download&color=blue&logo=github)](https://github.com/Utopian-Academy/Deckboy/releases/latest)
[![Downloads](https://img.shields.io/endpoint?url=https%3A%2F%2Fraw.githubusercontent.com%2FUtopian-Academy%2FDeckboy%2Fbadges%2Fdownloads.json%3Frefresh%3D0.99.428-current&cacheSeconds=300&label=downloads&color=brightgreen&logo=github)](https://github.com/Utopian-Academy/Deckboy/releases)
[![Stars](https://img.shields.io/endpoint?url=https%3A%2F%2Fraw.githubusercontent.com%2FUtopian-Academy%2FDeckboy%2Fbadges%2Fstars.json%3Frefresh%3D0.99.421-current&cacheSeconds=300&label=stars&color=yellow&logo=github)](https://github.com/Utopian-Academy/Deckboy/stargazers)
[![Discord](https://img.shields.io/discord/1560690462766006362?label=discord&logo=discord&logoColor=white&color=5865F2)](https://discord.gg/AZzsE4AZWx)

[![Windows, macOS, Linux](https://img.shields.io/badge/runs%20on-Windows%20%C2%B7%20macOS%20%C2%B7%20Linux-blue)](https://github.com/Utopian-Academy/Deckboy/releases/latest)
[![License: GPL-3.0](https://img.shields.io/badge/license-GPL--3.0-blue)](LICENSE)
[![Built with SDL3](https://img.shields.io/badge/built%20with-SDL3-blue)](https://libsdl.org)

[![Mentioned in Awesome NDI](https://img.shields.io/badge/mentioned%20in-awesome%20NDI-fc60a8?logo=awesomelists&logoColor=white)](https://github.com/florisporro/awesome-ndi)
[![Mentioned in Awesome SDL](https://img.shields.io/badge/mentioned%20in-awesome%20SDL-fc60a8?logo=awesomelists&logoColor=white)](https://github.com/RobLoach/awesome-sdl)
[![Mentioned in Awesome Streaming Tools](https://img.shields.io/badge/mentioned%20in-awesome%20streaming%20tools-fc60a8?logo=awesomelists&logoColor=white)](https://github.com/juancarlospaco/awesome-streaming-tools)
[![Mentioned in Awesome Video](https://img.shields.io/badge/mentioned%20in-awesome%20video-fc60a8?logo=awesomelists&logoColor=white)](https://awesome.video/resource/190336)

</div>

## Video playback and show control.

Deckboy puts videos, slides and live sources in a running order. Choose the next
cue on your desk and take it to the audience when you're ready. Send the programme
to screens, broadcast outputs or streams, and record it while it plays.

Free and open source, for Windows, macOS and Linux.

**[⬇ Download](https://github.com/Utopian-Academy/Deckboy/releases/latest)** &nbsp;·&nbsp; **[▶ See Deckboy in action](https://utopian-academy.github.io/Deckboy/trailer.html)** &nbsp;·&nbsp; **[♡ Community & help](https://utopian-academy.github.io/Deckboy/community.html)**

[![What you press and what the audience sees: the Deckboy 0.99.433 desk beside its two screens. A cue goes to the side screen only, a Lower Third to the main screen, then layer styles, Super Ripple, Melt, a MULTI-OUT group with the Test Clock and a MOSAIC. Tap to watch the tour with its music](docs/images/readme/light/tour-433.gif)](https://utopian-academy.github.io/Deckboy/images/readme/release-432/tour-432.mp4)

<sub>What you press, and what the audience sees, from one run of v0.99.433. [Tap the picture to watch it with its music](https://utopian-academy.github.io/Deckboy/images/readme/release-432/tour-432.mp4). Footage: [Tears of Steel](https://mango.blender.org/), Blender Foundation, [CC BY 3.0](https://creativecommons.org/licenses/by/3.0/).</sub>

**If Deckboy is useful to you, ⭐ star this repository** (top right): it is how the next
operator finds it, and how you find it again.

### The music tracker plays people

The tracker has a **music mode**, in the style of PoopTracker: every note plays a stretch of a
video, its picture and its sound. Below, its page scrolls past the playing row while the output
shows what each note sets off. The demo song, **Deckboy Collage**, is the Deckboy theme played
by musicians on film.

<a href="https://utopian-academy.github.io/Deckboy/images/readme/tracker/deckboy-collage.mp4"><img src="docs/images/readme/tracker/deckboy-collage.gif" width="300" alt="Deckboy's music tracker playing Deckboy Collage: the pattern scrolls above the output, where each note sets off a film of a real player. Tap to watch it with sound"></a>

<sub>Recorded from Deckboy itself. [Tap the picture to watch it with sound](https://utopian-academy.github.io/Deckboy/images/readme/tracker/deckboy-collage.mp4). Players on film, from Wikimedia Commons: concert marimba, Evert Van Eynde ([CC BY 3.0](https://creativecommons.org/licenses/by/3.0/)); Ecuadorian marimba, KijadaStudio (CC BY 3.0); bombarde and tabor, Soinuenea Fundazioa ([CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)); ophicleide, St Cecilia's Hall (CC BY 3.0); tabla, tabladrumsonline (CC BY 3.0); metronome, Daniel Eriksson (CC BY 4.0); typewriter, Sounds of Changes (CC BY 3.0); log xylophone, RelanceK; taiko, OtharLuin; and a pool break (all three [CC0](https://creativecommons.org/publicdomain/zero/1.0/)). Cut to single notes and hits and sequenced for Deckboy; no endorsement implied. [Full credits](data/demos/collage-clean/CREDITS.txt).</sub>

### What's new in 0.99.438

[Release notes and downloads](https://github.com/Utopian-Academy/Deckboy/releases/tag/v0.99.438)

The biggest Deckboy yet. **The music tracker plays people** (above), with a mixer, VST3
instruments and a clip editor. **A deck can be a turntable**, picture and sound together. **The
media encoder starts from the job**, and checks every copy against its original. **A sound can
stand in the room** and move across it.

<table>
<tr>
<td width="50%"><img src="docs/images/readme/release-438/mixer.jpg" width="420" alt="The music tracker's mixer: a fader, a meter and the picture of its player for every channel"><br><b>The tracker's mixer.</b> A fader, pan, sends, effects and VST3 plugins on every channel, for sound and for picture.</td>
<td width="50%"><img src="docs/images/readme/release-438/turntables.jpg" width="420" alt="Eight records on turntable decks: black, red, marbled, splattered, split, smoky, Dr. Pixel in pixel art and one with the clip playing on it"><br><b>Turntables.</b> Hold the record, pull it back, let it go. The clip and its sound follow your hand.</td>
</tr>
<tr>
<td width="50%"><img src="docs/images/readme/release-438/encoder.jpg" width="420" alt="The new media encoder page: pick what the copy is for, and compare it with the original in one picture"><br><b>The encoder, rebuilt.</b> Pick what the copy is for and compare the two. Every copy is checked before a cue uses it.</td>
<td width="50%"><img src="docs/images/readme/release-438/room.jpg" width="420" alt="A cue's sound placed in a room seen from above, between four speakers"><br><b>Sound in the room.</b> Place a cue between your speakers and move it, by hand, by remote or over ADM-OSC.</td>
</tr>
<tr>
<td width="50%"><img src="docs/images/readme/release-438/neon-drift.jpg" width="420" alt="Neon Drift in six looks, with its own objects and with yours"><br><b>Neon Drift.</b> A flight through an endless neon space, with your own colours, pictures, logo and 3D models.</td>
<td width="50%"><img src="docs/images/readme/release-438/scores.jpg" width="420" alt="A live score, LIONS 21 - 14 BEARS, in a lower third"><br><b>Live scores.</b> A scoreboard's feed drives the words in lower thirds and text cues.</td>
</tr>
</table>

- **DJ decks.** Each track's tempo is found from its sound and synced to the VJ tempo. The crossfader
  works on sound too, and every deck has bass, mid and treble, each with a KILL.
- **Sharper pictures.** Clips and stills shown bigger or smaller than they are now scale smoothly
  (**hard pixels** brings the old look back for pixel art). **Live upscale** uses an NVIDIA RTX or Intel
  graphics card on Windows, and **AI upscale** makes a bigger copy of a clip with Real-ESRGAN.
- **HDR.** An HDR output keeps the highlights of every HDR clip, on macOS and Linux too, and a phone's
  portrait HDR video plays the right way up, in the right colours.
- **Pocket as a backup.** A phone carries the show, plays along dark and silent, and takes over if the
  desk stops. Pocket also sends over NDI, with NDI's own library added by you.
- **Up to 24 channels** from one file. **HTTPS** for the Web Monitor and the phone remote. A **routing
  map**. **Goto** as an end action. Syphon in on macOS. Shaders from Shadertoy, and two new ones.
- **Your own face.** The companion on the desk takes your eyes, mouth, colour and lines.
- **Steadier.** A network drive that drops out no longer freezes the desk, plugins open without holding
  up the show, and Undo leaves the faders where they are.

Built and checked, but not yet tried on the real thing: a control record on a turntable, a DJ
controller's jog wheels, a venue's scoreboard, a sound placed in a room of speakers, Pocket as a
backup or over NDI on a phone, Syphon in from another Mac app, HDR on a Mac's or a Linux computer's
own HDR screen, an output beside a desk whose screens run at different rates, and the new Companion
buttons in Companion itself. If you have any of these,
[tell us how it went](https://github.com/Utopian-Academy/Deckboy/discussions).

### What's new in 0.99.437

[Release notes and downloads](https://github.com/Utopian-Academy/Deckboy/releases/tag/v0.99.437)

0.99.437 puts **the Sutekh Time Tunneller on the graphics card**, and gives **each of its 29
machines its own controls**: a short set of four to six, and every number the machine sets
unfolding below. 50 is the machine as built. Travel takes a random route through the machines.

<a href="https://utopian-academy.github.io/Deckboy/images/readme/release-437/sutekh.mp4"><img src="docs/images/readme/release-437/sutekh.gif" width="720" alt="The Sutekh Time Tunneller travelling through its machines, ending on the Chromascope as a glowing white DECKBOY title fades in"></a>

- **Glow and Blur spread into see-through areas** of text, lower thirds, timers, PNGs and clips
  with alpha such as ProRes 4444. Text cues and lower thirds take effects and layer styles, and
  a style can **go round the letters**, not only the box.
- **Light Sweep**: a band of light that crosses the solid parts of a picture, over and over or
  once from the take.

### What's new in 0.99.436

[Release notes and downloads](https://github.com/Utopian-Academy/Deckboy/releases/tag/v0.99.436)


0.99.436 adds **the Sutekh Time Tunneller**, a video synthesiser that travels through 29 machines
of video synthesis, from 1962 to 2026. Each machine is one signal chain set a different way, so
between two machines the picture is part of each and never cuts. It is under SOURCE > MADE BY DECKBOY.

<a href="https://utopian-academy.github.io/Deckboy/images/readme/release-436/sutekh.mp4"><img src="docs/images/readme/release-436/sutekh.gif" width="720" alt="The Sutekh Time Tunneller moving slowly from one 1970s video synthesiser to the next: a diagonal weave of cyan stripes becomes an orange and yellow checkerboard tunnel, and back"></a>

Three short films of the Tunneller, in three old television styles (click to play):

<a href="https://utopian-academy.github.io/Deckboy/images/readme/release-436/promo-1-howlround.mp4"><img src="docs/images/readme/release-436/promo-1-howlround.jpg" width="240" alt="Howlround: the 1976 Chromaton machine in colour feedback under a glowing DECKBOY title"></a> <a href="https://utopian-academy.github.io/Deckboy/images/readme/release-436/promo-2-regeneration.mp4"><img src="docs/images/readme/release-436/promo-2-regeneration.jpg" width="240" alt="Regeneration: the Paik/Abe, Chromascope and Videomancer machines, then a card of six Tunneller machines"></a> <a href="https://utopian-academy.github.io/Deckboy/images/readme/release-436/promo-3-telerecording.mp4"><img src="docs/images/readme/release-436/promo-3-telerecording.jpg" width="240" alt="Telerecording: DECKBOY, Episode 436, a recovered telerecording, then the ANIMAC, GROOVE and Rutt/Etra machines in black and white"></a>

- **Swirl** has two new modes. **Strata** has cut-out layers in 3D, flown through.
  Each layer has a ragged hole, its own strong colour and a black edge.
  The layers tilt and turn. The tunnel winds so the eye sits off-centre.
  **Paint** is thick marbled colour that twists into the eye. Colours come from the palette.
- **Deckboy Mini** can be run from a phone. Pair it from the card on its screen, then use GO, the
  cue list, blackout and the volume on the phone. On a Raspberry Pi's console, Mini now plays films
  at their full rate: 1080p at 23.976 and 29.97 fps, and 720p at 59.94 fps.
- **The playlist** marks the cue that is **ON AIR**, the cue that **TAKE** fires next, and a cue on
  **STANDBY**.
- **A camera or window cue** keeps the last picture on the output until its first frame comes, and
  says so when no picture comes. **In a big show**, choosing a cue no longer holds the desk.
- **The Pro Player** selects a clip on one click and edits a cell on a double-click, and each player
  has a sound meter. **REPORT A PROBLEM** makes the report file and opens the form for you.

### What's new in 0.99.435

[Release notes and downloads](https://github.com/Utopian-Academy/Deckboy/releases/tag/v0.99.435)

0.99.435 adds **an output with no screen**, for NDI and other feeds. Under Hardware display, choose
**NO SCREEN (feeds only)**, or ADD OUTPUT → **NDI OUTPUT (no screen)**: the output opens no window,
and sends its picture over NDI (or Spout, DeckLink, ST 2110) at its own size and rate, exactly one
frame per period, with receivers told the same rate.

It also fixes lip sync after a pause in the sound. When the computer is busy for a moment, or the
sound device glitches, the sound stops while the picture runs on. The picture was then up to 150 ms
ahead of the sound and came back at 5 ms a second: a 70 ms pause left the sound 50-60 ms late for
about 7 seconds, at the edge of what EBU R37 allows. Now the picture lines up with the sound again within a quarter of a second.

### What's new in 0.99.434

[Release notes and downloads](https://github.com/Utopian-Academy/Deckboy/releases/tag/v0.99.434)

0.99.434 adds the **A/V Sync** card and the **A/V SYNC** analyser, for lip sync. The card shows one
white frame and plays a 1 kHz beep together, once a second, then an ident tone on L and on R. The
analyser, in Scopes, pairs each flash with its beep and shows the gap against EBU R37 and
ITU-R BT.1359. On the card itself it is a self-check of Deckboy. To measure a whole chain, play the
card at the source and the feed that comes back on the analyser's playlist (a capture card, NDI, or a
camera and a microphone), with CALIBRATE to take the input's own offset out. Deckboy Pocket measures
the room: its camera on the screen and its microphone on the speaker.

<a href="https://utopian-academy.github.io/Deckboy/images/readme/release-434/avsync.mp4"><img src="docs/images/readme/release-434/avsync.gif" width="720" alt="The A/V Sync card on an output, flashing once a second, beside the A/V SYNC analyser on the desk reading the gap between flash and beep on the EBU R37 and ITU-R BT.1359 scale"></a>

It carries everything new in [0.99.433](https://github.com/Utopian-Academy/Deckboy/releases/tag/v0.99.433) and [0.99.432](https://github.com/Utopian-Academy/Deckboy/releases/tag/v0.99.432).

**0.99.433** fixes two places where a moving picture stopped. A pattern on one output's own cue, or in
a group, stood still after its dissolve. A cue with effects (Super Ripple, Melt) or a moving pattern
stopped during the transition out of it. Now both keep moving.

**0.99.432** adds group cues, one output per cue and the Pro Player layout. New controls help you run
the show, check its health and give the crew the information they need.

<table>
<tr>
<td width="50%"><a href="https://utopian-academy.github.io/Deckboy/images/readme/release-432/pro-player.mp4"><img src="docs/images/readme/release-432/small/pro-player.gif" width="360" alt="The Pro Player: preview a cue, then TAKE it to program"></a><br>The Pro Player: preview, then TAKE to program.</td>
<td width="50%"><a href="https://utopian-academy.github.io/Deckboy/images/readme/release-432/groups.mp4"><img src="docs/images/readme/release-432/small/groups.gif" width="360" alt="Group cues: a MOSAIC of four pictures, then a TIMELINE group, each from one GO"></a><br>Group cues: a MOSAIC, then a TIMELINE, from one GO.</td>
</tr>
<tr>
<td width="50%"><a href="https://utopian-academy.github.io/Deckboy/images/readme/release-432/styles.mp4"><img src="docs/images/readme/release-432/small/styles.gif" width="360" alt="Layer styles on a picture: border, glow, shadow and round corners, then a spin"></a><br>Layer styles on a picture, then a spin.</td>
<td width="50%"><a href="https://utopian-academy.github.io/Deckboy/images/readme/release-432/ripple.mp4"><img src="docs/images/readme/release-432/small/ripple.gif" width="360" alt="Super Ripple on a clip, then in chrome and gold"></a><br>Super Ripple on a clip, in chrome and gold.</td>
</tr>
<tr>
<td width="50%"><a href="https://utopian-academy.github.io/Deckboy/images/readme/release-432/playlist.mp4"><img src="docs/images/readme/release-432/small/playlist.gif" width="360" alt="A playlist with row pictures and section headings"></a><br>Row pictures and section headings.</td>
<td width="50%"><a href="https://utopian-academy.github.io/Deckboy/images/readme/release-432/info.mp4"><img src="docs/images/readme/release-432/small/info.gif" width="360" alt="The INFO panel over the program monitor"></a><br>INFO over the program monitor.</td>
</tr>
</table>

**Cues and running order**

- Group cues play up to eight cues from one GO. Select cues, right-click and select **make group**.
  Play them in sequence, in layers, in a mosaic, at separate start times or across separate outputs.
- One output per cue lets a cue play on one output while the other outputs keep their pictures.
  Choose the output in the cue's OUTPUT section. PLAY, PAUSE and STOP act on the whole playlist.
- Each output can have its own transition: the main screen dissolves while a confidence screen cuts.
  Set it in Settings > Video Outputs > Screen, OUTPUT TRANSITION.
- Separators add headings such as ACT 2 or INTERVAL. They never play. GO and NEXT go past them.
- Delays add WAIT cues. A WAIT keeps the picture and sound on air, then takes the next cue
  after the time you set.
- Row pictures show a video's first frame, an image, a pattern, a live source or a sound waveform.
  Right-click a cue to use a picture from a file or the current frame.

**Pro Player**

- The Pro Player layout puts a cue table above large PREVIEW and PROGRAM pictures.
  The table shows comments, sections, lengths, loops, holds, continues and fades.
- Preview the selected cue with its own sound on a separate sound output. Set IN and OUT before
  you take it. TAKE starts the cue at IN.
- Each player has frame steps, fades and speed controls. Speed can change the pitch or keep it.
  The program scrub must be armed before use.

**Picture**

- Layer styles add borders, shadows, glows, rounded corners, a bevel and colour or gradient overlays.
  Each style has its own switch and controls. Every number can have an oscillator.
- Style sizes follow the picture's size, so the same style works on a small picture-in-picture
  and a full screen.
- Super Ripple makes the picture flow like smoke and shine like liquid metal. Set the speed,
  swirl size, smoke, gloss and wave. Keep the picture's colours, or use chrome or gold.
  It runs on the graphics card.

**Controls**

- Game controllers run the desk without setup. Use a gamepad or a supported flight stick.
  Settings > Control > CONTROLLERS lets you use the ready-made map, turn it off or make your own.
- Editable keyboard shortcuts let each action have two keys. Save profiles, import or export them,
  and press Ctrl+/ to see the keys in use.

**Crew and sound**

- Crew pages show a countdown or the running order on a tablet or phone. Turn them on in
  Settings > Network > PHONE & TABLET, then open `/crew`.
- The spoken countdown says the time left through a sound device you choose. Use the SPOKEN chip
  above the monitor. Set the voice, device, volume and numbers in Settings > Audio.

**Show health**

- INFO above the program monitor shows picture, output and control health. Lights mark what works,
  what needs a look and what will stop the show. Amber and red lines say why.
- Click a line to open its settings. INFO also reports recent gaps in a playlist's sound.

### A closer look

<table>
<tr>
<td width="50%"><b>Picture scopes</b><br><a href="https://utopian-academy.github.io/Deckboy/images/readme/release-434/picture-scopes.mp4"><img src="docs/images/readme/release-434/picture-scopes-small.gif" width="420" alt="Deckboy 0.99.434 picture scopes: SMPTE bars landing in the vectorscope's target boxes, then Tears of Steel under the waveform, RGB parade, vectorscope, diamond and false colour"></a><br>Waveform, parade, vectorscope, diamond, histogram and false colour, live on the output's own signal.</td>
<td width="50%"><b>Lights by name</b><br><img src="docs/images/readme/light/dmx-by-fixture.gif" width="300" alt="The DMX cue inspector changing the level and colour of named fixtures"><br>Fixture levels and colours in the cue list.</td>
</tr>
<tr>
<td width="50%"><b>Live input, cued</b><br><img src="docs/images/readme/light/mic-inspector.gif" width="320" alt="A Mic cue's gain and moving level meter, using Deckboy's built-in test signal"><br>A Mic cue's gain and meter, shown with the built-in test signal.</td>
<td width="50%"><b>The phone controller</b><br><a href="https://utopian-academy.github.io/Deckboy/#phone-demo"><img src="docs/images/readme/phone-controller-poster.png" width="195" alt="The current Deckboy phone controller with TAKE, transport, fader, cues and DASH"></a><br><a href="https://utopian-academy.github.io/Deckboy/#phone-demo">Watch it select and take cues.</a></td>
</tr>
<tr>
<td width="50%"><b>Deckboy Pocket</b><br><img src="docs/images/readme/pocket/pocket-shells.gif" width="200" alt="Deckboy Pocket on a phone playing Lumia while its shell changes: Grape Soda, Broadcast, Toybox, Arcade Cab, Synth, Brass, Neon Night and Field Kit"><br>The show on a phone, in 25 rendered shells. Android: see <a href="#download">Download</a>.</td>
<td width="50%"><b>Rendered skins</b><br><img src="docs/images/readme/skins/skins.gif" width="420" alt="The Deckboy desk in twelve of its 25 rendered skins, from Walnut to Ice"><br>The desk in 25 skins, rendered in Blender.</td>
</tr>
</table>

<details>
<summary><b>The current desk in three themes</b></summary>

**Gameboy**

![Deckboy 0.99.419 running the layers and titles example in the Gameboy theme](docs/images/readme/release-419/example-02-gameboy.png)

**Dark**

![The same Deckboy desk in the Dark theme](docs/images/readme/release-419/example-02-dark.png)

**Virtual Boy**

![The same Deckboy desk in the red Virtual Boy theme](docs/images/readme/release-419/example-02-virtual-boy.png)

</details>

<details>
<summary><b>All 25 rendered skins, and Pocket in its shells</b></summary>

![The Deckboy desk in each of its 25 rendered skins, with their names](docs/images/readme/skins/skins-grid.jpg)

![Deckboy Pocket upright in six shells: Grape Soda, Broadcast, Toybox, Arcade Cab, Synth and Neon Night](docs/images/readme/pocket/pocket-six.png)

![Deckboy Pocket on its side in three shells: Grape Soda, Arcade Cab and Broadcast](docs/images/readme/pocket/pocket-wide-three.png)

</details>

[All screenshots, GIFs and clips](https://utopian-academy.github.io/Deckboy/press.html#images)
are real app captures. Desk, crossfades, effects and scopes: published v0.99.419.
Other captures retain their original versions in the [media notes](docs/images/readme/README.md).

New to Deckboy? Choose **EXAMPLE SHOWS** on the startup screen, read the notes on each
cue and make the show your own.

### Everything is a cue

A clip. A still. A slide. A live camera. A window on the machine. A web page.
An NDI source, an SRT feed, an SDI input. A test card, a countdown, a lower
third, an audio file, a line-up tone. A line of code you type while it is on
the screen. In Deckboy every one of those is the same kind of object, sitting
on the same cue list, and it behaves the same way: same transport, same fades,
same seventeen transitions, same effect rack, same remote control, recorded the
same way on the way out.

So a show can run

```
VIDEO → SLIDE → LIVE CAMERA → WEB PAGE → SRT FEED → TEST CARD → VIDEO
```

with one operator, one spacebar and no alt-tab, because none of those is a
special case. The usual way to do that is a media player, a slide program, a
browser, a capture utility, a streaming tool and a pattern generator, each with
its own idea of what happens when you press play — and a projector that shows
the seams between them.

The other half of the same idea: every **destination** is the same kind of
object too. A screen, NDI, SRT, RTMP, Blackmagic SDI, SMPTE ST 2110 — several
at once, while it records, each with its own warp, feather and area of
interest. Driven from a Stream Deck, Bitfocus Companion, OSC, MIDI, MIDI Show Control
from the lighting desk, Art-Net or LTC timecode.

Anything that can make a picture or a sound becomes a cue. Anything that needs
to receive the show becomes an output.

It hosts **your own VST3 effects and instruments** in a cue's audio chain, and runs on a
machine with **no sound card at all** — a rack PC feeding a video wall still
opens, plays and puts a picture out.

Windows, macOS and Linux from one show file. No account, no licence server, no
telemetry, and no second licence for the spare machine in the flight case —
which is not true of most of what it gets compared to.

### Questions operators ask

**Why not VLC or OBS?** VLC plays files and OBS mixes scenes. Deckboy runs a cue
list: you see the next cue on the desk, then you take it, with a fade or a
transition, from the keyboard, a presentation clicker, a Stream Deck or the
lighting desk. Video, slides, cameras, streams and test signals are all cues in
the same list. The outputs include NDI, Blackmagic SDI and SMPTE ST 2110, with
warp and edge blend on each one.
[More in the FAQ](https://utopian-academy.github.io/Deckboy/faq.html#why-not-vlc-or-obs).

**One machine is a single point of failure.** Yes. For a show that must not
stop, run two. Deckboy is free, so the backup machine needs no second licence.
The same show file opens on Windows, macOS and Linux. Both machines can follow
the same timecode, or take the same Companion, OSC or MIDI triggers.
[More in the FAQ](https://utopian-academy.github.io/Deckboy/faq.html#backup).

**Can it play PowerPoint?** Yes. A `.pptx`, `.ppt`, `.key` or `.odp` file becomes
one cue for each slide, with the speaker notes. Deckboy uses the slide program
on the machine to convert it: PowerPoint or LibreOffice on Windows, Keynote or
LibreOffice on a Mac, LibreOffice on Linux. LibreOffice is free. A PDF needs
nothing extra.
[More in the FAQ](https://utopian-academy.github.io/Deckboy/faq.html#powerpoint).

**Can it look different?** There are 72 themes, from plain dark greys to bright
colours. You can scale the whole interface, resize the panels and fold the
inspector's sections away. Deckboy Mini plays a list from the terminal, with no
desk at all.

**[deckboy website](https://utopian-academy.github.io/Deckboy/)** — what it does, and where to download it. · **[How it compares](https://utopian-academy.github.io/Deckboy/compare.html)** to Mitti, PlaybackPro, QLab, Millumin, vMix, SimplePlay, PlayDeck, ProVideoPlayer, Resolume and Inkue. · **[Manual](https://utopian-academy.github.io/Deckboy/manual.html)** — all of it, 35 chapters. · **[FAQ](https://utopian-academy.github.io/Deckboy/faq.html)** · **[Where latency hides](https://utopian-academy.github.io/Deckboy/latency.html)** — the four stages of a live chain, in frames and milliseconds

---

## Community & help

<picture>
  <source media="(prefers-reduced-motion: reduce)" srcset="art/readme/deckbot-smooth-mobile-still.svg">
  <img src="art/readme/deckbot-smooth-mobile.svg" width="196" height="102" align="right" alt="Deckbot does the floss with a glowing terminal smile. Her speech bubble cycles through 144 sayings, including Sissy that take!">
</picture>

Questions, bugs, production stories, or ideas? [Visit the community page](https://utopian-academy.github.io/Deckboy/community.html) or [read the support guide](SUPPORT.md), join [GitHub Discussions](https://github.com/Utopian-Academy/Deckboy/discussions), or [contribute](CONTRIBUTING.md). For security issues, please use [private reporting](SECURITY.md), not public issues.

Deckboy is free software. If it helps you run a show, share your experience, report a bug, improve the docs, or tell another operator about it. That's how the project grows.

<sub>Deckbot animation made with [Pizza Cat](https://github.com/suchipizza/pizza-cat) by Noémie Rakotomalala.</sub>

---

## Download

**[Try the example shows](data/demos/starter-pack/README.md)** — five shows that
work up one step at a time: a picture on a screen, a running order, layers and
titles, looks and effects, and a 39-second show run from one button with original
music. Open the `.deckboy` files and follow the cue notes.

The features below describe the current source. Packaged builds and their
version-specific changes are listed on the [releases page](https://github.com/Utopian-Academy/Deckboy/releases).

Every release ships an installer **and** a portable build for each platform.
Both bundle the application, FFmpeg and its runtime libraries for ordinary file
playback. NDI uses the separately installed NDI runtime; SDI uses compatible
Blackmagic hardware and Desktop Video. Office slide conversion uses PowerPoint,
Keynote or LibreOffice on the machine. [Full requirements](https://utopian-academy.github.io/Deckboy/specs.html#system).

| Platform | Installer | Portable |
|---|---|---|
| **Windows** | `…-windows-x64-setup.exe` — Start Menu, uninstaller, `.deckboy` file association | `…-windows-x64.zip` |
| **macOS** (Apple Silicon) | `…-macos-arm64.dmg` — drag to Applications | `…-macos-arm64.zip` |
| **macOS** (Intel) | `…-macos-x86_64.dmg` | `…-macos-x86_64.zip` |
| **Linux** | `…-x86_64.AppImage` — one file, `chmod +x` and run; or `…-x86_64.flatpak` | `…-linux-x86_64.tar.gz` |
| **Android** (Deckboy Pocket) | `Deckboy-Pocket-…-android-arm64.apk` — open it on the phone and allow the install | — |

**Deckboy Mini** comes inside all of those, and on its own as a small download
of about 12 to 18 MB: `Deckboy-Mini-…-windows-x64.zip`, `…-macos-arm64.zip`,
`…-macos-x86_64.zip`, `…-linux-x86_64.tar.gz`, and `…-linux-arm64.tar.gz` for a
Raspberry Pi (64-bit) or any ARM64 Linux.

Both control surfaces ship with every release, so neither needs a build:
**Stream Deck** (`…streamDeckPlugin` — double-click it) and **Bitfocus
Companion** (`Deckboy-companion-module-….zip` — unzip it, then point
Companion's *developer modules path* at the folder containing it;
`INSTALL.txt` inside has the three steps). The Companion module requires
**Companion 5**.

→ **[Latest release](https://github.com/Utopian-Academy/Deckboy/releases/latest)**

Or from a package manager, which follows each new release:

```powershell
# Windows (Scoop)
scoop bucket add deckboy https://github.com/Utopian-Academy/scoop-deckboy
scoop install deckboy/deckboy
```

```sh
# macOS (Homebrew)
brew install --cask utopian-academy/deckboy/deckboy
```

<details>
<summary><b>"Unknown developer" warnings — what to do</b></summary>

Deckboy's Windows builds are unsigned and macOS builds are ad-hoc signed.
Neither carries a verified publisher signature, so the OS may warn when you
first open a download.

- **macOS** — if it says the app is damaged, clear the quarantine flag once:

      xattr -dr com.apple.quarantine /Applications/Deckboy.app

  Install from the `.dmg` into Applications rather than running from Downloads;
  that is also what avoids Gatekeeper's App Translocation sandbox.
- **Windows** — SmartScreen may say "Windows protected your PC". Click
  **More info → Run anyway**.
- **Linux** — the AppImage runs on **Ubuntu 22.04 and anything newer**, which
  is what a lot of venue machines are still on. Graphics, display server, audio
  and the C/C++ runtime deliberately come from the host: they have to match the
  machine actually running, and a bundled libGL cannot load your GPU driver.
  The build checks that floor on every run rather than trusting it.

</details>

Deckboy checks interface labels at startup and automatically tries another
rendering path when needed. The [FAQ](https://utopian-academy.github.io/Deckboy/faq.html#interface-text)
explains the renderer log and how to select software rendering on a Mac.

---

## What it is

Deckboy is a native desktop application for video engineers, AV technicians and
live operators who need a reliable way to organise media, trigger cues, loop
content and send video to production displays.

That is the job it is built around, and it is built on a stubborn principle:
**Seize the means of playback ♡**

No subscription ♡ No account ♡ No telemetry ♡ Nothing phones home. And no licence
server that can refuse to start the show at 19:55 because it could not reach the
internet. The machine you carried into the venue is the machine that plays the
show.

### What can be a cue

| | |
|---|---|
| **Video** &middot; **Image** &middot; **Audio** | files, hardware-decoded, trimmed and faded |
| **Slides** | a PDF, PowerPoint or Keynote deck, one cue per slide, with the notes |
| **Browser** | a URL rendered into the programme, not a browser window on your desktop |
| **Window** &middot; **Screen** &middot; **Camera** | captured live, at the window's own full resolution |
| **NDI** &middot; **SRT / RTMP / RTSP / UDP** &middot; **DeckLink** &middot; **Spout** | somebody else's signal, taken in as a cue |
| **Pattern** &middot; **Test card** &middot; **Tone** | generated on the spot, no file needed |
| **Timer** &middot; **Lower Third** | a stage countdown, full screen or over the programme, and a Lower Third in 52 looks |
| **Video synth** &middot; **Code** | an oscillator with feedback, or an expression you type live |

Every row takes the same fades, the same transitions, the same effect rack, the
same trigger from a Stream Deck, and is recorded the same way on the way out.
[Chapter 5 of the manual](https://utopian-academy.github.io/Deckboy/manual.html#cue-types)
is the full table, source by source.

### Which makes it a very good video Swiss army knife

That is not a second feature list. It is what falls out of the first one. If a
camera is a cue and SDI is an output, the machine is a converter. If a stream
is a cue and NDI is an output, it is a bridge. If a test card is a cue, it is a
pattern generator that proves the real chain instead of a test box's.

The same box speaks NDI, SDI, SMPTE ST 2110, SRT, RTMP, Spout, LTC timecode,
OSC, Art-Net and NMOS — so the machine you brought for playout usually solves
the other five problems on the day as well.

- **Convert media** that will not play well, in place, without leaving the app
- **Inspect any file** — codec, raster, frame rate, channels, duration — by importing it
- **Generate test patterns** and a test card to prove a chain end to end
- **Capture** a camera, a window or a screen and treat it as a cue
- **Bridge formats** — bring a camera, capture card or stream in and send the
  programme out as SDI, ST 2110 or a stream, and record it
- **Normalize loudness** to a chosen −16, −23 or −24 LUFS target before playout
- **Generate LTC timecode** on its own routable output

### Where it gets used

Live events • Corporate presentations • Churches • Schools & universities •
Museums & installations • Digital signage • Projection • LED walls • Streaming

And the jobs in between: bench-testing a screen before anyone arrives, proving a
cable or converter with a real test card, getting a camera or a stream onto
SDI, restreaming to SRT or RTMP, or making a client's unplayable file
playable on site, minutes before doors.

### Deckboy Mini

**For a screen nobody has to run:** a foyer loop, a backstage monitor, a kiosk that
starts with the computer. `deckboy-mini` ships beside Deckboy: point
it at clips or a folder and it plays them fullscreen through the same engine as
the desk, in name order, holding stills, looping if you ask. It answers the
desk's remote commands on the desk's port, so Companion drives it as deck 1,
and the whole show runs from the keyboard in its terminal, over SSH too:
reorder, rename and remove cues, save and open playlists (M3U8), pick the
display and the sound device, and the keys a media player has — frame step,
speed, A-B loop, mute, sound track and subtitles. It keeps a media player's
running-order habits too: find a cue by name, queue the one to play next, stop
after this cue, shuffle, a clock that counts down, and a crossfade between
cues. It opens `.pls` lists as well as M3U8. On a Raspberry Pi it plays
through the board's own video decoder; `tools/linux_build.sh --mini` builds it
there. Its own [miniature manual](https://utopian-academy.github.io/Deckboy/manual.html#deckboy-mini)
has every key and command. Mini comes inside every download, and on its own as
a small download for Windows, macOS, Linux and the Raspberry Pi (64-bit) on the
[releases page](https://github.com/Utopian-Academy/Deckboy/releases/latest).

```
deckboy-mini ~/Videos --display 2 --loop
```

In Windows PowerShell, start it as `.\deckboy-mini` from its folder; PowerShell does not
run a program from the current folder by its bare name. Or drop files onto `deckboy-mini.exe`.

![Deckboy Mini run from the keyboard in its terminal: a boot sequence, then an LCD-green status panel with five cues and the NEXT line; cue 3 is queued to play next, a search for logo takes cue 5, the clock switches to time left, shuffle, crossfade and stop-after-this-cue switch on, and the help pages end on the running order](docs/images/readme/light/mini-terminal.gif)

---

## Features

The full list is long, because so much can be a cue. It lives on its own page: **[all features](FEATURES.md)**, in nine groups:

- Playback & cues
- Sources — everything that can be a cue
- Outputs — everywhere a cue can go
- Presenting from slides
- Broadcast / IP video
- Audio
- Show control
- Effects & mixing
- Interface

## Built for operators, not data harvesters

Deckboy collects nothing and sends nothing to its developers. **No telemetry,
no usage reporting, no crash upload, no account.** Crash logs are written to a
file next to the app for you to read or forward, and they stay there.

There is an update check, and it is **off by default**. Switched on, it asks
GitHub's releases API whether a newer version exists — nothing about you goes
with the question, and finding one never installs anything without you saying
so. A machine sitting on a venue's network should do nothing nobody asked it
to.

It is deliberately network-active — NDI discovery, PTP, NMOS registration, OSC,
Companion control and streaming all talk to the network by design. Every one of
those goes to your own LAN or to a destination you configured.

---

## Platforms

One show file opens on Windows, macOS and Linux, and nearly everything above
runs on all three. The exception: texture sharing with Resolume, TouchDesigner
or OBS is Spout, on Windows only.

Hardware decode is used wherever the platform provides it — D3D11VA, Video
Toolbox, VAAPI — and on Windows and macOS the picture never touches system
memory on the way to the screen: roughly ten times less CPU for 4K, which is
CPU your machine gets to spend on everything else.

---

## Documentation

- [Code map](docs/CODEMAP.md) — file inventory, data flow, threading model
- [Packaging guide](docs/PACKAGING.md)
- [Changelog](CHANGES.md)
- [ST 2110 feasibility](docs/ST2110_FEASIBILITY.md)

The changelog is the authoritative record of what landed and, just as
importantly, what each feature deliberately does not do.

---

## Bug squashers

People whose reports made Deckboy better. Thank you.

- [aestetiskdatabehandling](https://github.com/Utopian-Academy/Deckboy/discussions/13): on Windows,
  command-line flags printed nothing. Fixed in 0.99.430.
- [anholyheal-prog](https://github.com/Utopian-Academy/Deckboy/discussions/15): a camera,
  window or browser source put green lines on the output at every take. Their screenshot
  and logs showed where.
- [alexbritodev](https://github.com/Utopian-Academy/Deckboy/discussions/15): asked the
  questions (only on the switch? output or preview?) that narrowed it down.
- [visualcrespo-coder](https://github.com/Utopian-Academy/Deckboy/discussions/63): looked for Goto
  under End Action, where the manual said it was. The app had no such choice.
- [mrx-arafat](https://github.com/Utopian-Academy/Deckboy/discussions/63): answered with where
  the goto target was, and that it needs auto next.

---

## Friends of Deckboy

- [AV Tools Pro](https://avtoolspro.com/) — free AV design calculators:
  projector throw and brightness, AVoIP and Dante/AES67 bandwidth, video wall
  and LED pixel pitch, cable, rack and PoE planning

---

## Roadmap

**Picture:**

- HDR the rest of the way: HDR over SDI shown on a real DeckLink card (it is
  built, not yet tested on one), HDR in over SDI, and HDR over NDI (which needs
  NDI's separately licensed Advanced SDK)
- The 24-hour lip sync test, passed on Windows, run on macOS and Linux too

**Turntables and scoreboards:**

- A control record on a real turntable, and a real venue's scoreboard: both are
  built, and tried so far with simulated signals

**Learning:**

- The site's Video School, grown into a library of useful video knowledge: cable
  types and their connectors, the standards and the codes on the spec sheet,
  EDID, and what each one actually is and does

**Deckboy Pocket:**

- Pocket on iPhone and iPad (Android is out now), playing to a screen over
  USB-C HDMI or AirPlay

**Platform:**

- Hardware-paced ST 2110 output for narrow-model compliance

---

## License

Deckboy is free software under the **GNU General Public License v3.0 or later**.

Copyright © 2026 Deckboy Contributors. The full text is in [LICENSE](LICENSE).

Shader support builds on two libraries fetched at build time, both compatible with the GPL-3.0: [glslang](https://github.com/KhronosGroup/glslang) (Khronos Group; BSD-3-Clause with Apache-2.0 and other permissive parts, see its LICENSE.txt) and [SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross) (Khronos Group; Apache-2.0). Deckboy's builds link them statically. HTTPS uses [Mbed TLS](https://github.com/Mbed-TLS/mbedtls) (Apache-2.0 or GPL-2.0-or-later). All three notices are in [data/licenses](data/licenses) and in every download.

Bundled components keep their own licences — ffmpeg ships with its LGPL/GPL
notice beside the binary, and the NDI and DeckLink SDKs are loaded at runtime
rather than distributed.

NDI® is a registered trademark of Vizrt NDI AB.

---

## Contributing

Deckboy is built in the open and contributions are welcome — code, bug reports,
documentation, testing, or production feedback from a real show.

The best open-source tools are built by the communities that use them.

---

## Project status

Actively developed, on all three platforms. Windows, macOS and Linux build from
the same source and every commit is checked by CI in both full and
reduced-feature configurations — macOS as a self-contained app bundle, Linux as
a portable tarball and an AppImage.
