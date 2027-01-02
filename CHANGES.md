# CHANGES - Incremental Updates (March-October 2026)

## 2026-12-30 - v0.99.438 (the tracker plays people; DJ decks and turntables; the encoder rebuilt; sound placed in the room; Neon Drift; live scores)

The biggest Deckboy yet.

- **Mosh Rack:** three serial motion bays, 143 variations across 13 families,
  five refresh modes, automatic cut handling and 30 Deckboy presets. The rack
  can use the processor when the GPU path is unavailable. MPEG-2 is now an
  additional prepared Datamosh look.

- **The music tracker plays people.** Every note sets off a film clip with its own sound. It has a mixer, VST3 instruments and a clip editor. [Watch it with sound](https://utopian-academy.github.io/Deckboy/images/readme/tracker/deckboy-collage.mp4).
- **A deck can be a turntable.** Hold the record, pull it back, let it go. Picture and sound follow your hand.
- **The media encoder is rebuilt.** Say what the copy is for. Every copy is checked against its original before a cue uses it.
- **A sound can stand in the room.** Place a cue between your speakers and move it.
- **DJ decks.** Tempo and sync, a crossfader for sound, and bass, mid and treble with a KILL each.
- **Also new:** Neon Drift, live scores, live and AI upscaling, HDR fixes, up to 24 channels from one file, HTTPS, a routing map, Goto as an end action, Syphon in on macOS, and Pocket as a backup.
- **Experiments to play with.** Six new moving pictures, four new effects, sound that moves a control, a look that morphs on the beat, and a mask that follows a marker. Each waits until you pick it.

**Check your old shows once:** pictures now scale smoothly. If a cue needs its hard pixels, set its scaling row to hard pixels.

**A new show machine:** open your show on it once by hand before you leave it to start by itself. If the show uses files on a server, Windows Deckboy asks once whether to look there. A portable copy unpacked into a new folder counts as a new machine. One that already runs your shows keeps going after the update without a question.

**Not tried on the real thing yet:** a graphics driver that really hangs (a pretend one, on purpose, is what it was tested with), Pocket as a backup or over NDI on a phone, a control record on a turntable, touch, jog wheels and DJ controllers, sound placed in a room with real speakers, a venue's scoreboard, Syphon in from a real app, live upscale on an Intel card, an HDR screen on macOS or Linux, and two screens at different refresh rates. If you have any of these, [tell us how it went](https://github.com/Utopian-Academy/Deckboy/discussions).

### Karasoka Lumiso
- **A card pocket and a little table game.** Complete lessons to unlock their guest bosses, then win for a chance at their cards. Bosses scale with progress; three cards are ultra rare. Hidden discoveries still award cards. Choose five cards and play the edge-capture game from **Menu > Lessons > Card Pocket**. Every card has the same total edge strength; position and the edges facing each other decide captures. A complete collection opens the master table.

### Playback and recording handoff
- Recording keeps the opening pictures while the encoder starts and drains the last pictures after STOP.
- Lumia with Ripple and Glow can stay on the graphics card on SDR Direct3D 11, including during a beat-look morph.

### Tracker
- New: **RENDER shows how far it is**, in percent on its button and in the `MUSIC` answer. A long song at full size takes minutes, and the button only lit up.
- New: **the music tracker's clip editor.** Pressing an instrument's **REGION** opens its whole file: a waveform with a strip of pictures, where its start, hit, end and loop are dragged and heard, and the tile's framing is dragged on the picture (with keys, to move as it plays). **FIND** finds every note or hit in a long take, each cut from just before its hit to before the next, and **MAKE** turns them into instruments, tuned. **LEVEL** and **LEVEL ALL** bring instruments to one loudness, to the ear. Remote: `MUSIC CLIP`. See MANUAL §11a, The clip editor.
- Fixed: **plugin-only tracker instruments audition from the keyboard and Play/Play from start even without a decoded clip.** An optional clip can still load independently; ordinary sample instruments still wait for decoded audio.
- Fixed: **a late-loading tracker instrument can no longer leave an expired or sub-sample note stuck.** Notes with no audible sample interval are skipped; valid held notes and retriggers retain their timing.
- Fixed: **RENDER skips and names a VST3 that refuses both its offline and realtime setup, deactivation or reactivation.** It is no longer added to the render rack or included in its latency calculation. A plug-in that supports realtime fallback still renders normally.
- Fixed: **VST3s that refuse initialization, setup or activation are closed only through their completed stages.** Optional failed controllers are released without terminating an uninitialized object, and only successful connection directions are disconnected. A partially opened plug-in can no longer receive invalid stop/deactivate calls just because its processor interface exists.
- Fixed: a tracker or cue plugin returned by a parameter probe can no longer erase an in-flight open, trigger another open of the same kind or be lost if the first worker fails. Redundant instances are closed outside the opener lock.
- Fixed: **close VST3 plug-ins in lifecycle order.** Split processor/controller connections are disconnected and the controller handler is cleared before either object is terminated. This also keeps single-object plug-ins from receiving a handler call after termination.
- Fixed: **adding a VST3 no longer freezes the desk.** A plugin opens on a thread of its own: the desk, the outputs and the remote carry on, its slot says "loading" until it is ready, and the song plays without it until then. One that is still loading after four seconds is named, in case it is waiting on a window of its own. The same for a plugin on a cue's own sound, and for RENDER: it opens its plugins on its own thread too, gives up on one that has not opened after a minute, says so by name and makes the song without it. The slot holds its plugin from the moment you choose it, so knobs turned while it loads are kept, the plugin you chose last is the one you get, and one still loading when you start a new song stays out of it. New remote answers: `MUSIC FX` and `AUDIOFX` say which plugin is loading, and `PARAM` takes a value for one that is.
- Changed: **the tracker's RENDER gives way to the show.** It and its ffmpeg now take only the processor time that is left over, so a live output keeps more of its frames while a song renders at full size. Measured on 4 cores with no graphics card: 32 frames a second beside a render, where it was 18 (46 with none running). The file is the same, and on a busy computer it takes longer to make.
- New: **the tracker has a music mode.** SHOW | MUSIC beside the TILES and TRACKER tabs switches it. SHOW is the master tracker as before. MUSIC is a tracker in the style of PoopTracker and FastTracker 2, where each note plays a stretch of a video or a sound file: pitched by speed, with a hit point that lands on the beat, loops, an ADSR envelope, pan, reverb and the FT2 effects, plus three for the picture (punch, invert and grow). Songs and `.poop` files from PoopTracker open in it. See MANUAL §11a.
- New: **a demo song**, *Steel Circuit*: **DEMO** in the music tracker (remote: `MUSIC DEMO`) opens it, ready to play and take apart.
- New: **a second demo song**, *Deckboy Collage*: the Deckboy theme played by musicians on film, each clip one real note or hit with its own sound (two marimbas, a bombarde, a log xylophone, an ophicleide, a taiko, a tabor, tabla and more), ending on a pool break. It's `data/demos/tracker-collage.poop`; open it with **OPEN** in the music tracker. Clips are public domain, CC0 and CC BY, credited in `data/demos/collage-clean/CREDITS.txt` and `data/demos/collage-colour/CREDITS.txt`.
- New: **a lesson for the music tracker**, *The tracker*, in Prof. Video's list: the Deckboy Collage song is its practice show. You play it, give its tune to another player by changing one digit, write a note of your own, and play the pattern again to hear the difference, with Madame Hex, a bandleader who counts in hexadecimal. A second lesson, *The mixer*, puts a low pass on the bass, gives its frequency a letter the pattern turns, adds a kaleidoscope to its picture, and writes the turn into the pattern. A song opened from a `.poop` now gets its `CREDITS.txt` beside the clips it unpacks.
- New: **Tracker** in a playlist's source list plays the song on air, picture and sound, 9:16 in the middle of the output or filling it. RENDER writes the song to an MP4, once through, with its last notes ringing out. Remote: `TRACKER MODE SHOW|MUSIC` and `MUSIC`. Where the outputs draw generated sources on the graphics card, the song is drawn there too: its clip frames go to the card once and each moment is drawn as textured tiles.
- New: **the music tracker has a mixer.** MIX puts a mixing desk in the pattern's place: for every channel a fader with a meter, pan, mute and solo, its effects and what it feeds each send, then the send tracks and the master. FX keeps the pattern on the screen and shows the cursor's channel under it. A chain takes up to eight of Deckboy's audio effects or your own **VST3 plugins**, live and in RENDER; a plugin that holds the sound back does not put its channel late, and one that crashes, falls behind or is not installed is named while the song plays on. A song that uses none of it sounds exactly as it did. Remote: `MUSIC FX`, `GAIN`, `PAN`, `SEND`, `SENDS`, `VIEW`. See MANUAL §11a.
- New: **every channel of the music tracker has its own picture effects.** PICTURE beside SOUND, under the pattern or in the mixer, is a chain of up to six of the cue's picture effects for that channel's tile alone, live, on the outputs and in RENDER, drawn on the graphics card where it has them. ~ makes a knob move in time with the song. Remote: `MUSIC PIC`.
- New: **the music tracker plays VST3 instruments.** VST, over the instruments, lists the synths on this computer; one picked joins the song's instruments and the pattern's notes play it, live and in RENDER, through the effects and the fader of its channel. Its knobs are under the instruments and saved with the song. A synth that holds its sound back is played early to match, and one that is missing or crashes is named while the song plays on. Remote: `MUSIC INST ADD PLUGIN`, `INST <n> PLUGIN`, `PARAMS`, `PARAM`.
- New: **the pattern turns knobs.** Right-click a knob of a channel's sound or picture effects, a fader, a send, the master or a plugin instrument and give it one of eight letters; that letter in the effect column then turns it on its row, live, on the outputs and in RENDER. With EDIT on, dragging the knob while the song plays writes it down, and Ctrl+I slides from one value to another. The knob goes back to where you set it when the song stops. Remote: `MUSIC KNOB`, `MUSIC SLIDE`.
- Fixed: **a Tracker cue's AUDIO FX now treat its song.** The chain was offered and saved but never ran. The song goes through it after the cue's gain and before the limiter, as a clip's sound does, plugins included. A song on a cue with an empty chain sounds exactly as it did.
- Fixed: a plugin that looks ahead (a linear-phase EQ, a look-ahead limiter) gives its sound back late. Deckboy now asks each plugin by how much and holds the picture back to match, so the two stay together.
- Fixed: in several languages the dashboard's **TRACKER** tab read as a GPS tracker, and the trackers' **PATTERN** (the music mixer's way back to the page, and the step tracker's pattern view) read as the desk's test pattern. They now use the trackers' own words; the desk's PATTERN cue is unchanged.
- Changed: **the tracker takes the whole window.** On a laptop all six channels of a song are in sight, where three were; the letters come down a little before a channel is hidden, and the monitor gives the pattern its room. A red frame stands round the pattern while EDIT is on. The mixer's meters and faders have decibel marks.
- Changed: the clip editor shows the picture you are framing sharp, up to 360 lines (it was 90).
- A plugin installed as both `.vst3` and `.dll` under one name opens as the `.vst3`.

### The media encoder
- New: **the Encoder page starts from the job**: play smoothly, keep transparency, jump and reverse, send to an editor, a small file, or sound only. The format, quality and the rest follow, and each can still be set by hand. See MANUAL §6.
- New: **every copy is checked against its original before a cue uses it**: length, frames, frame rate, size, ten-bit, HDR, transparency, sound tracks, and the picture and sound at five moments. One that fails is thrown away and the page says why in plain words.
- New: **the way back.** A cue that was given a copy has USE ORIGINAL on the page and ORIGINAL in its inspector, saved with the show. Remote: `ENCODEBACK`.
- New: **PLAY SMOOTHLY proves it**: the copy is timed on this computer, and when it is not smooth an easier one is made (eight bits, then a smaller picture). The page shows how fast the clip plays now and after. `STATUS ENCODER` has it as `plays=`.
- New: **before and after**, from a real trial of a few seconds, with the expected size, the time it will take and the room on the drive. COMPARE puts the two in one large picture with a line that follows the pointer.
- New: a cue that plays a copy is converted from its first file, never from the copy.
- New: **only clips that are slow on this computer are flagged.** A heavy-looking clip is timed when nothing is playing, instead of being called poor for its codec.
- New: HDR to SDR as Deckboy shows it, ten-bit kept where the format can, and fit, bars, fill or stretch when the shape changes.
- New: the graphics card encodes with Intel, AMD, Apple and (on Linux) VAAPI cards as well as NVIDIA, and the CPU takes over when a card refuses.
- New: settings for one clip, your own presets, and **watched folders** that convert whatever lands in them.
- Remote: `ENCODEGOAL`, `ENCODESET`, `ENCODEBACK` and `ENCODECANCEL`; `ENCODEPRESET` takes your own presets; `STATUS ENCODER` adds the time left and what came of the last jobs. The older verbs work as before.
- Fixed: a clip that broke off half way was taken as converted, and the cue changed to the half file.
- Fixed: two clips with the same name overwrote each other's copy, and both cues played the last one.
- Fixed: a cue that was on air changed file under itself when its copy was ready.
- Fixed: converting to a sound file, a GIF or a PNG sequence put that in the video cue's place; a PNG sequence was always reported as failed.
- Fixed: only the first sound track was kept in formats that hold more, clips with an odd width or height failed, and RGB clips came back with shifted colours.
- Fixed: a waiting job took the settings on the page when it started, not those it was queued with.
- Better: a clip being converted on the processor (H.264, H.265, ProRes and the rest) keeps to half of the processor while a deck plays, and has all of it again when the deck stops. At a low priority alone it still cost a laptop's output frames.
- Changed: while a show plays, an H.264 copy uses half the processor's threads. With nothing playing it uses them all, as before.

### Turntables
- New: **a deck can be a turntable.** In the Clip Grid, TURNTABLE on a deck's picture puts a record there. Hold it with the mouse, a finger or a DJ controller's jog wheel, pull it back, push it on, spin it back and let go: the clip's picture and sound follow it both ways, from one place, with the pitch following the speed. Push the platter's edge to bend the speed. Remote: `TURNTABLE`. See MANUAL, *Turntables*.
- New: **a turntable deck can follow a control record.** NEEDLE beside the platter picks the sound input, SET UP listens to the record and finds its make and direction, and a scope shows what the needle hears. Lift the needle and the clip plays on; INTERNAL takes over at any time. Relative only: the needle's place on the record is not read. **Tested with a simulated record only; no real turntable has been tried.** Remote: `TURNTABLE A NEEDLE`.
- New: **the records have looks**, one per deck, saved with the show: black, colour, marble, splatter, split, smoke, your own picture, or the clip playing on the record itself; a label with the clip's name, rings, a target or your picture; ten ready-made ones.
- Clips that can only be played forwards get a scratch copy (Motion JPEG, at most 1920 pixels on the longest side) in `_converted/` the first time they are live on a turntable.
- New in the MIDI map: a **jog wheel** way of reading, whose steps add up into `{value}`, and a ready-made map for the platters of the Pioneer DDJ-400 and DDJ-FLX4 (from published numbers, not yet tried on one).

### Object audio
- New: **a cue can stand in the room.** The named outputs are speakers in a square room seen from above, and a cue's **room** (AUDIO section) places it there: every speaker its playlist is patched to plays it, louder the nearer it is, at the same total level wherever it stands (distance-based amplitude panning). Drag it in the inspector's room, where each speaker brightens with its share; **spread** takes it from a point to a side of the room. The first cue turned on lays the outputs out, the first pair in front and the rest behind; **lay out speakers** does it again. The room has a size in metres (`SPEAKER ROOM <width> <depth>`, 10 by 10 until set), and the sharing is worked out in metres. Remote: `OBJECT ON|OFF|AT <x> <y> [<seconds>]|X|Y|AED|AZIM|DIST|SPREAD|STOP` (a number of seconds glides it there), `OBJECT PLAYLIST <n> ...` for the cue playing on playlist n, and `SPEAKER [<name> AT <x> <y>|<name> OFF|LAYOUT|ROOM]`. See MANUAL, "Object audio".
- New: **each speaker plays in its own time**: held back by its extra distance from the cue at the speed of sound, so the nearest speaker is heard first and the ear places the sound there. The nearest is not delayed, keeping the sound in step with the picture; the others follow by up to 100 ms. A move crossfades each delay over 30 ms, so it never clicks or bends in pitch. The inspector shows each speaker's delay. `SPEAKER DELAY OFF` shares by level alone.
- New: **ADM-OSC.** `/adm/obj/<n>/xyz`, `/x`, `/y`, `/aed`, `/azim`, `/dist` and `/w` on the OSC port place the cue playing on playlist n, so an L-ISA or Spacemap controller or a performer tracker can move it. Moves at a tracker's rate are saved once they stop.
- Improved: **a gain change in the patch or a cue's matrix glides across one buffer instead of stepping**, so moving a sound, or changing a crosspoint while it plays, no longer clicks.

### HDR
- Changed: **HDR video that the processor makes SDR takes under half the time it did.** That is every HDR clip on macOS and Linux, and on Windows HLG video and phone clips filmed upright; at 4K the conversion alone used to take longer than a 30 fps frame lasts. The picture is the same to within one step in 255.
- Fixed: **HDR video decoded by the processor keeps its highlights on an HDR output.** On macOS and Linux, and on Windows for HLG video and any clip the graphics card does not decode, an HDR output showed the clip's SDR picture: everything above SDR white clipped at 203 nits, and the dark greys too bright (0.5 nits sent at 1.5). It now gets the picture in linear light, made in the same pass as the SDR picture: measured on Windows, through Direct3D 11 and through SDL's Vulkan renderer (the one an HDR output uses on Linux), every grey from 0.5 to 4000 nits arrives at its own brightness, PQ and HLG. HDR stream feeds (a stream cue's **HDR input**) too. A clip with a grade, a key or effects keeps its SDR picture.
- Fixed (Windows): **an HLG clip or one filmed upright no longer holds up the output as it opens.** The processor makes those pictures, but the clip was opened on the graphics connection the output draws with, so a TAKE could freeze the picture for a moment.
- Fixed: **a rotated HDR clip** (a phone's portrait HDR10 or HLG video) is no longer dim and grey. The desk decodes it through the ffmpeg program, which turns it upright, and it arrived as 8-bit with the HDR curve still in it, on every output. It is now converted like any HDR clip: right on an SDR output, highlights kept on an HDR one.
- Better: 4K HDR clips play at more of their frame rate where they are turned into SDR on the processor (every phone HLG clip): the next frame is decoded and brought off the graphics card while the one before it is converted, instead of in turn, and the big buffers are used again rather than made new for each frame.
- Fixed: **an HDR clip keeps its HDR with an effect or a transition on it, on Windows, macOS and Linux.** Any effect, and the cue's own brightness, contrast, saturation, hue or key, used to be worked out on an ordinary 8-bit SDR copy of the clip: highlights of 4,000 nits left at about 160, and a smooth ramp in steps. Every effect now has a high-precision version for HDR clips: those drawn by the graphics card, those drawn by the processor, and the experiments. On an SDR output the highlights are rolled off once, softly, and an SDR clip looks exactly as it did. Portal, Shatter, Clouds, Ghastly and the mattes keep it too, and so does a take in the middle of another transition. Where a graphics card can't do it the clip plays in SDR, and the desk and the show log say so. (With Diver.)
- Fixed: **after a cut, the picture that waits for the next cue keeps its own look.** When a camera, a window or a slow clip took a moment to send its first picture, the one before it stayed up, as it should, but in the next cue's effects and geometry: with Invert on a camera's cue, a red slide went out blue for up to a second.
- Fixed: a take soon after a cut no longer freezes the clip it leaves. With a transition time set on the playlist, a second take within that time of a cut started from a still of the clip instead of the clip playing on.
- Fixed (Windows): **an HDR clip keeps its HDR on its way out, whatever the transition.** Dissolves, dips, wipes, Portal, Shatter, Clouds, Ghastly and the luminance mattes all carry it, with its look on. The last five showed the leaving clip in SDR, mattes fell back to a dissolve on an HDR output, and some HDR clips dropped to SDR, or stood still, in every transition. (The shaders for those five are Diver's.)
- Better (Windows): HDR phone clips, HLG and upright ones, are turned into their picture on the graphics card, where Deckboy has seen the card do it right. It tries that once for each graphics driver, in a program of its own, so a driver that falls over takes no show with it.
- Better (Windows): **the graphics card's effects are ready sooner.** They used to be made on your computer, which took many seconds on a slow one and could push a 60 fps HDR clip down to half its frames meanwhile. They now come ready-made with Deckboy, so nothing waits for them, from the first start on. (With Diver.)
- Fixed: an HDR clip that had to drop to every second frame goes back to all of them when the computer has time again. It stayed at half until the next TAKE, and after an output opened it could lose its even pace.
- Better: a 60 fps HDR clip that the computer cannot convert whole settles on every second frame, an even 30, instead of whichever frames were ready. On a 30 Hz output nothing is lost by it.
- Better: portrait HDR clips from a phone are turned upright inside Deckboy, as they are converted, and play as smoothly as landscape ones. A second program used to turn every frame first, which left a 4K 60 fps clip short of an even 30. A mirrored clip, or one that is not a plain quarter turn, still goes through it.

### Picture
- New: **live upscale.** A video cue's new **live upscale** row sends the picture through the graphics card's own video upscaler as it plays, whenever an output draws it bigger than its own size. On Windows: NVIDIA's RTX Video Super Resolution (RTX cards; turn on Video Super Resolution in the NVIDIA app) and Intel's video super resolution (Xe graphics and later). Deckboy checks on a test picture that the card really changes it, and the row says what is happening: upscaling and by how much, not needed, or why not. On a card that falls behind, the clip plays without it until its next take, and a message says so. 8-bit SDR video without effects. Remote: `LIVEUPSCALE ON|OFF|STATUS|PROBE`. `--live-upscale-check` asks every graphics card in the computer.
- Changed: **video and pictures drawn bigger or smaller than their own size are scaled smoothly.** They were drawn with hard pixels: a 640x360 clip on a 1080p output showed 3x3 blocks, and a 4K clip on a 1080p output shimmered. A picture shown at its own size is unchanged. **A look that changes in shows you already have:** a cue that relied on the blocks (pixel art) needs its new **scaling** row set to **hard pixels**. Remote: `SCALING SMOOTH|HARD|STATUS`.
- Fixed: reversed, bounced and scratched clips keep their colours. The copy Deckboy makes to play a clip backwards gave an HD clip slightly wrong greens and reds, and an SD clip lost its darkest levels.
- Fixed: **ProRes, 10-bit, 4:2:2 and 4:4:4 clips keep their finest detail across the whole picture.** At its own size, such a clip slid by half a pixel from the left edge to the right as the processor changed its format, so one-pixel lines were sharp on the left and grey in the middle and on the right. Ordinary 8-bit 4:2:0 clips were never touched by it.
- Fixed: **Crystallise and Reaction Bloom draw the same pattern on every computer.** Linux and Mac could place the crystals differently from Windows.
- Fixed: **a still picture has the scaling row too** (smooth or hard pixels). Pixel art is mostly stills, and only videos had it.
- New: **Luminance matte**, a transition that wipes through a picture's brightness: the light parts change first, or the dark ones. Use the moving field that comes with it, a PNG or JPEG of your own, or a shader. Its edge can be hard or soft, and the matte can fit, fill or stretch. It needs an output drawn by the graphics card; where it can't run you get an ordinary dissolve. It isn't in RENDER yet. Remote: `MATTE`.
- New effect: **Flow Mosh**, a datamosh you can steer live: the held picture is carried along by the movement in the clip, until you let the clip back in. It runs on the graphics card, and is marked experimental. Its operator is off at first: *Confidence Fracture* breaks the picture where the movement is hard to follow, and *Chromatic Slip* pulls the colours apart along it, each with a strength and a shape that can move by themselves (**~**). Remote: `FX ADD flow_mosh`, `FX MOSHOP`, `FX MOSHLFO`.

### AI upscale
- New: **a sharper, bigger copy of a video cue**, made by Real-ESRGAN in the encoder queue. `UPSCALE 2|3|4 [GENERAL|ANIMATION]` on the selected cue: **general** is for film and camera pictures, **animation** for drawn ones. The copy arrives as a new cue right after the original, which keeps its own file, with the original's sound. It is never made bigger than 3840x2160, and a job the drive has no room for is refused before it starts. Real-ESRGAN's realesrgan-ncnn-vulkan goes in an `upscaler` folder beside Deckboy (or `DECKBOY_UPSCALER`); `UPSCALE STATUS` says whether it was found.

### Pocket
- New: **Pocket as a backup.** MENU > SYNC > BACKUP makes the phone a backup that fits in your pocket. It carries the show: it fetches the desk's playlists (never its settings or passphrases) and a copy of every cue's file, plays in step with its output dark and its sound silent, and takes over where it is if the desk is quiet for a second (0.5, 2 or 4) or its connection drops. It stays live until RE-ARM, which it takes only once the desk leads again; DRILL rehearses it and TAKE OVER does it by hand. The desk's Phones list shows each backup and whether it carries the whole show. Remote: `SYNC FOLLOW <desk> BACKUP|OUTPUT`, `SYNC DRILL`, `SYNC LIVE`, `SYNC REARM`, `SYNC TAKEOVER <ms>`. See MANUAL, *Following a desk*.
- New: **Pocket sends over NDI.** Add NDI's library for Android once (MENU > OUTPUT > NDI > ADD NDI LIBRARY: pick `libndi.so` from the `arm64-v8a` folder of NDI's free SDK); Deckboy does not carry it. Pocket checks it is a 64-bit ARM library, keeps a private read-only copy and loads it. NDI: ON sends the program at 1280x720 (or 1920x1080, or the program's size) at its frame rate with the sound, reading the picture back only while a receiver is connected, and compressing on a thread of its own. Black under BLACK, black and silent while a backup is dark. The receivers and the switcher's tally show on the phone. Remote: `NDI ...`. See MANUAL §26, *NDI*.
- Fixed: a backup phone keeps clips of the same name from different folders apart, and a copy that fails to arrive leaves the last good one in place.
- Fixed: Pocket keeps a desk show's running order: it steps over disarmed cues and separators, and follows pre-waits, post-waits and continues.
- Fixed: the desk sends at most three clips to phones at a time, so many phones asking at once no longer slow it.
- Fixed: the Android version of Pocket has the NDI output in it (NDI's own library is still yours to add), and a library that does not fit no longer replaces one that works.
- Fixed: Pocket ends a cue the way the desk does. A cue with no end action held where the desk went on.
- Fixed: Pocket refuses a number that isn't one, which could leave it black.
- Fixed: **a Pocket that stands by for a desk saves a whole copy of the show**, with links to its own copies of the files, and can open it again after a restart with the desk gone.

### Shaders
- New: **a shader can listen.** One that asks for `audioFFT`, ISF's own way, gets the sound's spectrum from the live input or the playing playlist.
- New shader: **Spectrum Prism**, two rings of light, one for each side of the sound.
- New: **a show and its shaders travel together.** A show bundle now takes each shader and the pictures it uses along, and opens with them on another computer, whichever system it runs.
- Changed: a shader that asks for passes Deckboy can't draw is refused by name, instead of showing the wrong picture.
- New: **code from Shadertoy plays as a cue.** Save the Image tab of a shader as a `.frag` or `.glsl` file and load it like any other shader. The picture, the time, the frame count and the date work; its channels, the mouse and extra passes do not yet, and Deckboy names what is missing.
- New: **a shader can bring its own pictures**: up to four PNG or JPEG stills named in its header (`IMPORTED`), kept in the shader's own folder, each up to 2048 pixels a side.
- New shader: **Beam Lab**, glowing scan lines bent by three coils, after the raster art of the 1970s: offset, twist, number of lines, glow, two colours, and a slow slip that runs either way. Speed 0 holds it still.
- New shader: **Scan Relief**, glowing lines that climb over a moving landscape, in the manner of the Rutt/Etra scan processor: depth, number of lines, their width, speed and colours.
- Fixed: a shader's own clock belongs to its cue. The desk's small copy, a second output or another deck no longer moves its frame count on, and a cue taken again starts from its first frame.
- Fixed: a shader file loaded again while it is still being read shows the newest version on every deck, and a long evening of edits no longer fills the graphics card's memory with old versions.
- Changed: a shader file is read up to 1 MB. Inputs after the 32nd stay at the shader's own settings.

### Neon Drift
- New: **Neon Drift**, under SOURCE > MADE BY DECKBOY. A flight in 3D through an endless neon space: dark cubes, slabs and pillars with glowing edges and screens, neon frames and triangles, lanterns of lit window panes in brass, spiral discs, marbled balls, rings, crystals, brass cages with a lit core, striped pills, stars, drums, arrows and lamps, each turning on its own axis, with striped ribbons winding round the path. Nothing ever touches the camera, a ribbon or another thing.
- **view** is flat (a lens, 60 to 130 degrees across with **lens**) or **360**: the whole sphere round the camera on one frame (equirectangular), for domes, VR headsets and 360 players. **look** turns the camera round the path (0 ahead, 180 behind). Also **speed**, **density**, **size**, **spin**, **ribbons**, **wind** (how much the path winds), **bank**, **glow**, **colour**, **brightness** and **detail**. Each number has a ~ control.
- Drawn on the graphics card (Direct3D, Metal or Vulkan), like the other generated sources. Where there is no card it is drawn on the CPU, at a lower raster, and on a slow processor such as a Raspberry Pi 3's that raster drops further while frames come slowly, so the picture keeps moving.
- New: **your own things fly past too.** **picture** puts a picture or a clip on panels of its own, and **picture on** adds it to the cubes' screens, the lanterns' panes and the ribbons. **logo** cuts a logo out by its see-through parts (or its corner colour) and flies it as a solid. **models** adds up to four 3D models (OBJ, STL, glTF or GLB). A clip plays up to 20 seconds and loops.
- New: **colours** picks a colour set (club, ice, sunset, acid, mono, candy) or **yours**: seven colours, each picked with the colour picker. **objects** picks which kinds fly past (everything, shapes, lights, toys, or only yours), and a number for each kind sets how many: 0 none, 50 as built, 100 twice as many.
- Remote: `NEONDRIFT` (`STATUS`, `VIEW FLAT|360`, a control and a value, `LFO`, `PALETTE`, `PAINT`, `OBJECTS`, `MIX`, `PICTUREON`, and `PICTURE`, `LOGO` and `MODEL`, which take a file path only from this computer). Companion: Neon Drift add, view, set, colour set, one of your colours, object set, how many of one kind, where your picture shows, and your picture, logo or model.

### Lower thirds
- New: **live scores in lower thirds and text cues.** Write a field in double braces, such as `LIONS {{Home Score}} - {{Away Score}} BEARS`, and the words on air carry its current value from a scoreboard feed: a file (read again when it changes) or an http or https address (read twice a second). It reads the shapes scoreboard readers like OSO and ScoreSight write: JSON (flat, nested, or ScoreSight's name and text list), XML, CSV and plain `name = value` lines. Names ignore case and spaces, and away, guest and visitor stand for each other, as do clock and time. If the feed stops or a file is caught half-written, the last scores stay on air. The show file keeps the source. Remote: `SCOREFEED` (`FILE`, `URL`, `OFF`, `SET`, `CLEAR`, `FIELDS`, `TEXT`). See MANUAL §16.
- Fixed: **a scoreboard feed caught half-written keeps its last complete values.** Incomplete JSON, XML and CSV snapshots no longer put partial scores on air, escaped JSON team names keep their accents and Unicode characters, and a late reply from the old address cannot overwrite a newly selected feed. Reading a scoreboard file happens off the show thread, so a stalled share does not hold the desk. Oversized files are refused instead of truncated.

### DJ decks
- New: **the crossfader on sound.** The **SOUND** button under the VJ bar sets what the crossfader does to deck A's and deck B's sound: **off** (both at full, as before), **smooth** (an even-loudness fade) or **cut** (full until the last tenth of the fader). Saved with the show. Remote: `VJ SOUND [OFF|SMOOTH|CUT]`.
- New: **each playlist's EQ**: bass, mid and treble, from -6 to +6 dB in 3 dB steps, and a KILL for each, in the inspector. It works on clips, sounds and the music tracker's song. A playlist whose EQ was never moved passes its sound untouched. Saved with the show. Remote: `DECKEQ`.
- New: **a track's tempo.** A clip or a sound has a **tempo** row: click it and Deckboy finds the track's beats per minute and its first beat from its sound, and keeps them with the cue. **-** and **+** halve and double it, since the sound cannot tell 87 from 174. Remote: `TEMPO DETECT`, `TEMPO SET <bpm>`, `TEMPO HALF|DOUBLE`.
- New: **sync.** The **sync** row sets the cue's speed so it plays at the VJ tempo (tap, typed BPM or Ableton Link), with its pitch kept. Remote: `TEMPO SYNC`.
- New: **a sound cue shows its speed** under PLAYBACK, as a clip always did.
- New: **beat-aligned takes.** In VJ mode with QUANTISE on, a track with a tempo starts on the beat of its own bar that matches the desk's, so two synced decks' bars fall together. Remote: `TEMPO` reports where the last take started it.

### Outputs
- New: **the routing map.** ROUTES draws every playlist, every output with the playlists it carries, and where each output goes, on one card over the desk. A playlist that reaches nothing and an output nothing reaches stand out. Open it from a playlist's routing menu, or with `ROUTES [OPEN|CLOSE|TOGGLE]`; plain `ROUTES` answers with the map as text. See MANUAL §12.
- Changed (Windows): **an output that Windows flips straight to its screen no longer waits in its present.** It draws only once its last frame is on its screen and skips the desk's passes between, so it keeps its screen's own clock beside a desk on another screen's (59.94 beside 60), instead of the two taking turns waiting. An output Windows composes with the desktop presents as before. STATUS: `ready_skips=`. `DECKBOY_PRESENT_WHEN_READY=0` turns it off.
- Fixed: **quitting right after STOP no longer leaves a half-made copy beside the recording.** A finished recording is rewritten once, so that every editor and browser can open it. Quitting now waits up to four seconds for that. If it takes longer, the recording stays as it was recorded, which plays, and the copy is removed.
- Fixed: **a busy moment no longer costs a playing clip a picture.** When the computer was a few thousandths of a second late for one picture, Deckboy skipped the next and then held one to come back, though the screen still had pictures waiting and had missed nothing. A 4K60 clip lost about three a second that way beside a recording. Now only a picture the screen really missed is made up for. (Measured by Diver.)
- Fixed: the second or two that a screen is dark while it changes its refresh rate (`VIDEO HZ`) no longer counts as frames the output missed, and no longer brings up the missing frames warning. STATUS has those as `switch_missed`. Any gap of a quarter second or more in what an output shows is written to the log with what was going on: the screen changing mode, a take, or neither.
- Fixed (Windows): **the taskbar no longer sits over a live output.** An output that opened on its screen without taking the keyboard could keep the taskbar on top of the show. Windows is now told that the output fills its screen, and if a taskbar still comes up over it, the output goes back on top. The screen your desk is on is left alone.
- Fixed: **changing a screen's rate (`VIDEO HZ`) switches it once, in place.** The output used to leave full screen, change size and come back, and could then do it again, so the screen went dark two or three times. Going back to the screen's own rate is one change too, and is counted in `switch_missed` like the first.
- Fixed: a screen that is already at the rate you ask for is left as it is. It used to be sent through a change of mode, and counted as one.
- Better: a 60 fps HDR clip on an output at 30 Hz or less turns only the frames the screen will show into its colours, from its first frame on. All sixty a second went through the processor at the TAKE.
- New: when an output waits a quarter of a second or more for a picture, the log says what held it up.
- Fixed: **an output that opens, or is rebuilt on another screen, leaves the clip on air alone.** Its decoder was closed and opened again for the new output, so the picture stood and the sound stopped for that long. The clip now plays on while the next decoder gets ready, and goes over to it between two frames.
- Fixed: **Deckboy no longer stands still while the graphics card's programs are made.** The first effect, generator or shader on an output could hold the desk and every output for a moment, on some computers for seconds. They are made in the background now, ahead of the TAKE when the cue is already in the show.
- Fixed (Windows): `missed` in STATUS, and the warning about missing frames, count only refreshes that had no new picture. A pass that was late but covered by the frame already waiting counts as `hitches` alone.
- Fixed (Linux, Raspberry Pi): a 10-bit clip no longer freezes the output on its last picture.
- Fixed (Windows): **an output has room for a frame that waits.** The library Deckboy opens its windows with gave each one two pictures, one on the screen and one being drawn, so a frame that was ready early had nowhere to stand and 4K60 clips lost one now and then. An output has four now, and the desk three.
- New: **a graphics driver that stops answering no longer takes the show with it.** Each clip has its own way to the graphics card. If the driver never comes back from one, the desk, the other clips, TAKE, STOP and quitting go on, and the clip starts again where it should be. A graphics card that Windows resets is set up again in place. If it hangs in an output's own drawing, on Windows, Deckboy waits ten seconds for it and then starts itself again with the same show, the outputs open and the clips where they would be by then: the room sees the last picture, then a few seconds of black. The third time in half an hour it goes on without the graphics card. A driver that takes Windows down with it still ends the show.
- Fixed (Windows): **the screen saver stays away while an output is on.** Deckboy asked only for the screens to stay on, and a screen saver could still come up over the show.
- Fixed: the first moments of an output opened later in the evening no longer count the time it was closed as one long missed frame.
- New: the log names the graphics card and its driver, and what each output, decoder and encoder took to start.
- Fixed (Windows): **an output that Windows draws together with the desktop keeps two frames on their way to the screen**, as the desk does. With one, a frame that was ready a moment too late waited a whole extra refresh, and 60 fps HDR clips played at about 58.
- Fixed: removing or moving a playlist, or undoing that, no longer leaves another playlist's picture or effects on an output.
- New: `CHECK DISPLAYS` lists every output, the screen it was saved for and the screen it would use now, and says when two screens share a name. It changes nothing.
- Fixed (macOS and Linux): an output that no screen shows (a stream, or the desk's monitor while the output is off) no longer runs ahead of a slow graphics card. With a picture heavier than the card could draw in time, unfinished frames piled up, the picture fell behind, and in the end Deckboy could close.
- Fixed (macOS and Linux): an output or a playlist that is removed takes all of its graphics memory with it.

### Web Monitor and phone control
- New: **encryption (HTTPS).** **Settings → Network → WEB MONITOR → Encryption** serves the Web Monitor, phone control and the crew pages over HTTPS on a port of their own (8443 unless you change it), so a phone's passphrase and its commands are encrypted on the network. The addresses and QR codes become `https://`, a phone on the network that asks over plain HTTP is sent to HTTPS, and a command sent over plain HTTP from the network is refused. The certificate is the desk's own (a browser warns once; the fingerprint on the HTTPS port row is how to check it), or one you give it, such as `tailscale cert` makes, which phones already trust. Its key stays in the desk's settings folder, never in the show file. Remote, from this computer only: `WEBMONITOR HTTPS [ON|OFF|PORT|CERT|OWN]`. See MANUAL §22. Mbed TLS (Apache-2.0) does the encryption.
- Fixed: **phone control comes back by itself after a Wi-Fi drop.** It could need a restart of the desk.

### The face
- New: **make the little companion yours.** **Settings → System → FACE** sets its eyes (bars, dots, wide, sleepy), mouth (smile, grin, flat, oh), size (60% to 150%, never past what fits), colour (the theme's or one of ten), its stars, how much it moves (still to lively), whether it tires over the hours and reacts to pokes, and what it talks about: the tips, lines you write for it, both in turn, or nothing. It starts as the familiar face, and **Start again** puts it back. The face is the desk's setting, never the show's, and changes nothing about playback, routing or outputs. Remote: `FACE`. See MANUAL §21.

### Cue endings
- Fixed: **a trim set the moment a clip is imported stays.** IN and OUT given before Deckboy had read the clip's length were lost, and the clip played whole.
- New: **Goto is an end action.** Click END ACTION (or press X) until it reads goto, and set the cue in the **goto target** row right under it: its number, id or part of its name. The row shows the cue it found. Works on clips, sounds, pictures, patterns, live sources and composites. Remote: `ENDACTION GOTO <cue>`. Thank you to visualcrespo-coder, who looked for it where the manual said it was (discussion #63).
- Changed: the goto target row has moved up, from under next xfade to right under the end action, and sound cues, stills and composites have it too. It says when the end action will not go there, and when no cue answers to it.
- Changed: an end action of inherit shows what it comes to, for example *inherit (hold last)*.
- A goto with no target, or whose cue is gone, keeps the last picture up and says so. It never plays another cue instead. CHECK lists both.
- Fixed: the end action row on a picture, a pattern, a live source and a composite did nothing when clicked.
- Shows you already have play as they did: an auto next with a goto target still goes to it, and any other end action still does not.
- **A look that changes in shows you already have: STOP now fades a cue that has a fade out**, picture and sound, over the cue's own fade out. It used to cut to black. A second STOP cuts, and PLAY during the fade brings the cue back. The STOP button, the S key, STOPALL, a target cue, Companion and MIDI all do the same. A cue with no fade out stops at once, as before, and CLEAR and PANIC do not wait for a fade.
- Fixed: **a disarmed cue no longer stops the playlist.** Auto next, goto, a continue, shuffle, SKIP, the arrow keys and a clicker step over it, in both directions and in groups. They used to land on it, do nothing and stay there.
- Fixed: a loop that has played its repeats, or was let out by Devamp, goes on to the next cue when its hold is off, as it would with no loop. It used to go to black and stop the playlist.
- Fixed: **repeats** works on pictures, patterns, live sources and composites, where the row did nothing, and `LOOPCOUNT` works on sounds and those too. On a cue with no repeats it now answers with an error. A number turns loop on; with loop off the row reads *once*.
- Fixed: **STOPALL stops a group that plays in layers.** STOPALL, a Stop all target cue and Ctrl+Shift+Space passed over a playlist whose group plays as layers, a mosaic or a timeline, or whose only cue plays on an output of its own. PAUSEALL and RESUMEALL did too. The playlist's own STOP worked.
- New: **a clip whose decoder stops giving pictures picks itself up.** It starts again where it should be by now, and if it stops once more, in software. If that fails too, the playlist goes on to its next cue, and a loop is tried again every five seconds. It used to stop there, dark, until somebody came.
- Fixed: a computer that stood still for a few seconds no longer has its clip taken for dead and stopped.
- Fixed: **a TAKE no longer waits for a clip that is still being opened**, from a slow drive for example.
- Better: `--soak` ends with `SOAK FAILED`, and exit code 1, when a clip stalled or nothing played for ten seconds. A show with one cue goes round.
- Fixed: **a clip with an out point ends on the last frame before it**, in a hold, after a seek to the end and on a loop's last pass. It could show one frame more.
- Changed: **DEVAMP lets the loop finish cleanly**, to the end of the clip or its out point, also when the next pass is already prepared.

### The desk
- New (Windows): **Deckboy asks before it looks for a show's files on a computer it doesn't know**, once, when you open the show. NO leaves out only those cues, and RELINK asks again. It never asks mid-show, about a mapped drive, or about shows this computer already had open. A show that starts by itself plays everything else and marks those cues WAITING. Remote, from the desk itself: `COMPUTERS`. See MANUAL, *Files on another computer*.
- Fixed: **a helper program that hangs no longer holds up the desk.** Its time limit and Cancel stop it, and anything it started, even when it has closed its own output.
- Fixed: the tails of letters such as g and y were cut off by a pixel in many labels.
- Fixed: a message no longer covers the X that closes Settings.
- Fixed: **the offer to convert a show to HAP no longer opens over a live desk.** It came up in the middle of the window when a second video went on air, and took the next click. It now waits until nothing is playing.
- Fixed: **a network drive that drops out no longer freezes the desk.** The check for missing files, TAKE and the encoder page asked the drive from the same thread that runs the show, and a lost share does not answer. They now ask on the side; the drive is reported as `the drive stopped answering`, a TAKE of a clip on it is refused after a quarter of a second, and an encode on it fails while the queue goes on.
- Fixed: **nor does one that drops out under the clip on air.** The next TAKE, and STOP, waited for the lost drive to give its last read back, with every output standing still. Clips on a network drive are now read on a thread that can be left behind. Choosing another sound track of a clip on a silent drive is refused, not waited for.
- Fixed: a share is known by the system's own list of mounts, whatever folder it is mounted in.
- Fixed: a file with two video tracks plays the first in every decoder. The in-process one took the biggest, at the first one's size.
- Recordings no longer stall at the start with ffmpeg 6.1, the version Ubuntu 24.04 installs: every take there was an empty file.
- Fixed: **the recording stays put if its post-take rewrite cannot be installed.** The finished copy is renamed over the original without deleting it first, keeps every picture and sound track and the recording timecode, and stays beside the recording if the original changed or is locked. Rapid take restarts get distinct names and refuse to overwrite existing files.
- A clip in Motion JPEG converts its colours with one scaler for the whole clip, not a new one for every frame.
- Fixed: **New Show and Open Show ask before they empty a desk that is playing or not saved.** A double click on NEW was enough to end a show. Enter and Escape both answer Cancel. New Show no longer holds the desk still for a second or two either.
- Fixed: **Undo leaves the faders where they are.** Ctrl+Z after renaming a cue also put the crossfader, the decks' EQ and KILLs, a playlist's level, the master volume and the dimmer back where they stood at the rename, on air. Moving a fader is not an edit, and Undo no longer touches one.
- Fixed: in Lao, Persian and Sorani, IMPORT, SOURCE, PATTERN and CLEAR in the bottom bar were cut to English letters ("I...", "P..."). They read whole, in the desk's language.
- Fixed: buttons in capitals stay in capitals in every language with capital letters. A row could read "BEARBEITEN folgen Laden".
- Fixed: the program monitor's PROGRAM button covered INFO on a narrow monitor, and INFO's words were dark over the face's eyes.
- Fixed: **a path the computer can't look up no longer ends Deckboy**: a file name that is too long, a folder nobody may read, a network drive that has gone away. A command that goes wrong now answers ERR.
- Fixed: a remote that sends "nan" or a word where a number belongs is answered with ERR. `VJ MIX`, `MATRIX SET`, `TIMER SET` and others took it as 0 and said OK; `TIMER SET 1:30` set one second.
- Fixed: a script that opens a new connection for every command could be turned away without a word after 32 of them in a second, and more than eight at once made some answer a second late.
- New: CHECK, before doors, also finds a tracker instrument whose clip is gone, a plugin the song needs that isn't on this computer, a turntable whose picture is missing, and a scoreboard that has gone quiet. INFO has a scoreboard line while a show uses one.
- Changed: on a laptop's screen INFO is one readable list, the worst first, instead of three columns of cut-off words; the LIVE sign no longer hides under INFO; and buttons and labels across the desk are as wide as their words need, in every language.
- Fixed: when a playlist is removed while clips are still being read, every clip keeps its own length, size and sound details.
- Fixed: FIND, FINDNEXT and FINDTAKE go by the list as it is now. After an edit they could take a different cue; with no match, FINDTAKE answers with an error.
- Fixed: a watched folder stays with its own playlist when another one is removed, and a clip you undid does not come back.
- Fixed: recordings of broadcast streams (`.ts`) obey their in point, loop and jumps in picture and sound alike.
- Fixed: **picture-in-picture cues in shows from before 0.99.397 are on the output again.** They loaded and played, and nothing drew them.
- Fixed: **a recording holds every picture once.** When two pictures came close together one was lost, and the one after was written twice: beside a 4K60 output that was 14 doubled and 7 left out in 390 frames, and a 24, 25 or 50 fps clip played on a 60 Hz output was worse. They now wait their turn, two deep at 50 and 60, and the sound waits with them. The log says at the end of a take how many were doubled or left out.
- Fixed: **the first two seconds of a recording.** An encoder takes a moment to get going: on a busy machine, from a cold disk, or with a virus scanner looking at it, a second or more. Eight pictures could wait for it and the rest were thrown away, then others were written twice to make up the count: 45 of 360 in one take. They wait for it now, up to three seconds of them, and their sound with them.
- Fixed: a take stopped while its encoder was still behind lost the pictures that were waiting. The encoder gets them first now, in the background, and the desk doesn't wait for it.
- Fixed: the sound of an **HDR recording** was up to a quarter of a second out of step with its picture. It is now within a frame, as it is for the others.
- Fixed: when the encoder could not keep up for a moment, the sound of the pictures it refused was lost.
- New: **a recording says when the disk is running out, and stops in time.** It warns once with ten minutes of room left at the rate it is growing, or under 2 GB, and stops just before the disk is full, so the file is closed whole. Before, the encoder failed on its last write and Deckboy started a new, empty take every second and a half. The rewrite after a take is skipped when there is no room for a second copy.
- Fixed: choosing a clip's first sound track plays the first track, also when the file marks another language as its default; and a clip with several tracks shows the channels and sample rate of the one that plays.
- Fixed: STOP pressed at the moment a clip opens always stops it.
- Fixed: a network drive that has gone silent holds up nothing but itself: clips on other drives still open.
- Fixed: **SEEK +10 and SEEK -10 move from the playhead.** They went to 0:10, and so did Companion's "+10 s" button.
- Fixed: **NDI triggers fire on Windows**, and on their own switch.
- Fixed: Tally's **When taken off air** changes again when you click it.
- Fixed: one vMix panel that stops reading no longer stalls the others.
- Fixed: the sound input's CLIP light can be cleared: click the gain, or change it.
- Fixed: a show, a MIDI map or Mini's list is replaced whole or not at all if the computer stops while it is written. The file of paired phones can be read by its owner alone.
- Fixed: a playlist you remove lets go of its motion clip.
- Fixed: a damaged oscillator in a show file is dropped, instead of moving another control. `SUBTITLE` answers ERR when it did nothing.
- Fixed: a damaged Keynote file is refused in words, instead of becoming a wrong PDF.
- Stream Deck: the transport keys show what the focused playlist is doing, a key shows its tick only once Deckboy has said OK, and a key can carry a passphrase for a locked desk. Keys without settings no longer send the others back to this computer.
- New: **Settings > Control > Other machines may.** Set it to **RUN THE SHOW ONLY** and phones, panels, Companion and other desks can take, stop and set levels, but not change the show. It goes back to **RUN AND EDIT** when Deckboy closes. Remote, from this computer only: `SHOWLOCK ON|OFF|STATUS`.
- New: **a short diary of what happened**, for finding out afterwards why something went wrong: takes, stops, missed frames, clips that stalled, refused commands. It is off until you ask, stays in memory, and holds no names. `INCIDENT ON`, then `INCIDENT READ`.
- New: `CHECK PERFORMANCE` says how much of each output's time a frame takes. Start Deckboy with `DECKBOY_GPU_TIMING=1` to have the graphics card timed too. What it can't measure, it calls unknown.
- Fixed: the line under the timeline named I and O for the trims. They are Ctrl+I and Ctrl+O, and the line now names the keys as you have set them.
- Fixed: a tip from a desk button no longer shows on top of the dashboard or another window that covers it.
- Fixed: rows scrolled out of sight no longer cost time: their pictures are drawn when they come into view.
- Fixed: **a TAKE held for the beat takes the cue you asked for**, even when you look at another one, move the playlist or delete it in the meantime. STOP cancels it.

### Lighting desks and show control
- Changed: **ATEM and NDI triggers, and trusted controllers, run a tighter list of commands.** A trigger runs transport and playlist commands only, with or without `DECK n` in front. The settings for who may control the desk, the passphrases, and commands that read or write a file they name (a watch folder's too) stay with this computer. With a Companion passphrase set, plain lines over UDP from other machines are refused. The vMix and HyperDeck ports answer panels, not web pages. So do they for a show: a script cue, dashboard button or MIDI row can't change who controls the computer or fake a click.
- Fixed: **Deckboy quits with a HyperDeck controller connected.** A switcher that stayed connected and said nothing kept it from closing.
- New: a DMX cue's **CHECK** looks at where it would send, without sending, and says when the address can't work.
- Fixed (Linux): MIDI Show Control and MIDI Machine Control are read by the same code as on Windows and macOS: cue numbers with a point keep it, only commands for this device number count, and a locate uses its own frame rate.

### Companion 1.3.0
- New buttons for a playlist's EQ (a kill and back on one key), a track's tempo and sync, the VJ crossfader's sound, turntables (hold the record while the key is down), the music tracker (play, loop and stop its song, mute, solo, faders, pan, sends, tempo, an effect on or off), scores set by hand, end actions with Goto, AI upscale, live upscale, the encoder (convert, what the copies are for, presets, pause, cancel, back to the original), placing a sound in the room, the routing map, a scopes screen's panel, one Sutekh machine's LFO, and the little companion.
- New lights and readouts: a killed band, a held record, the song playing, VJ mode and its sound, and each track's tempo. Ready-made **DJ**, **Music tracker**, **Room** and **Encoder** keys.
- Every button you have already keeps working. Encryption (HTTPS) does not touch this connection.
- `STATUS` says more: `vj`, `vj_mix`, `vj_sound`, `vj_bpm` and `music` for the desk, and `eq_low`, `eq_mid`, `eq_high`, `turntable`, `needle` and `cue_bpm` for each playlist.

### Sources
- New (macOS): **a Syphon/Spout source cue receives a Syphon server**, as it receives a Spout sender on Windows. Name the server as `SYPHON LIST` spells it ("App - Server"), or leave the name empty for the first one; a server that is not running yet is taken when it starts, and again if it restarts. Syphon's client code is built in from its own sources (BSD licence, its notice in the app).
- New: `SYPHON LIST` (or `SPOUT LIST`) answers with the app feeds a source cue can name right now: Syphon servers on the Mac, Spout senders on Windows.
- New: **the Optical Laboratory**, light as it behaves: the colours of a soap film, the fringes of two beams that meet, and a sample between two polarisers. It is under **MADE BY DECKBOY**, runs on cue time, forwards, backwards or both, and the same seed always gives the same picture. It is new and marked experimental: try it on your screens before a show.
- New: **Art-Net Pixels**, a source that shows a small picture sent by a lighting desk or pixel mapper, up to 64 x 64. You say which computer may send it and which universes it uses, with `ARTNET PIXELS SET`, each time Deckboy starts. While it is on, Art-Net does not fire cues.

### Experiments
Each of these does nothing until you pick it, and an old show looks as it did. They are new, so try them on your own screens before a show.
- New generators: **Ferrofluid**, **Ink Flow**, **Liquid Light**, **Filament Trails** and **Endless Gates**, soft moving backdrops with the same seven controls. And **Volumetric Fireside**, the hearth with flames you can see through.
- New effects: **tape physical**, a worn tape down to its head switch; **pickup tube**, a 1960s tube camera with its trails; **kuwahara**, the picture as a painting; and **infinite zoom**, the picture inside itself.
- New: **the sound can move a control.** Settings > Audio > Musical modulation sends the bass, kick, mids or highs to an effect, or to a liquid generator's rows.
- New: **morph to a saved look over 4, 8 or 16 beats**, from a look's button on the dashboard.
- New: **a mask that follows something bright, or a red, green or blue marker,** in a live clip (**tracker**, at the end of MASK).
- New: a practice run of projector calibration at the end of Settings > Video Outputs > Geometry, on a simulated wall. It uses no camera.
- New: RENDER can work out a still image's simple effects once and reuse them.
- New: an AI assistant on this computer that speaks MCP can suggest an effect look, through the small program in `data/assistant`. It can't touch the show, and you save or refuse what it suggests.
- Changed: an effect that only the graphics card can draw says so in the inspector when it is left out, and RENDER refuses a cue with flow mosh instead of leaving the effect out.

### Audio
- Changed: **plugins open from this computer's plugin folders only**: the ones the picker lists, `DECKBOY_VST3_PATH` included. A plugin kept anywhere else counts as not installed until its folder is in that list.
- New: **up to 24 channels from one file.** A multichannel track kept whole, or a file's mono tracks played as one source, can now bring in up to 24 channels (it was eight), each routable on its own row of the cue's matrix: a 24-track recording, a 22.2 or 7.1.4 mix. Remote: `MATRIX SET <source 1-24> <dest> <0-100>`.
- Fixed: **the matrix's cells show their level** in the default colours. A full cell was filled with the same colour as an empty one, so a routed crosspoint looked unrouted.
- New: `deckboy --encode-capacity-check record h264 1920x1080 60 12000` makes two short test encodes and says how fast this computer does them. It is a test of the encoder alone, not of a whole show.
- Fixed: a recording on Linux or macOS that can't connect its sound stops with the reason, instead of writing a file with none.
- Fixed: a turntable's control record starts again from its own position when the sound input is opened again.

### Swirl
- New: **Echo**, a fourth Swirl mode, after James's spiral clip: rings of strong colour laid down again and again, each one shrinking and turning into the eye, so they sweep into smooth spiral sheets with a fine lit line for every ring. Each sheet casts a shadow on the ones behind it and the deeper ones darken, so the eye reads as a tunnel. The colour walks through the palette and slowly round the wheel. Flow brings a second and third eye in now and then, folding the bands round them in marbled curls; twist sets how tightly the arms wind, zoom the size of the rings, speed how fast they fall. Echo is drawn per pixel with soft edges, at the output's full size on the graphics card (like Lumia, Illusion and the Tunneller), and on the CPU where there is no card, at up to 960 pixels across and stretched smoothly. Its picture is not made of cells, so **pixels** does not apply to it. Remote: `SWIRL MODE 3`. Companion: Echo in **Swirl: mode** and a SWIRL ECHO preset.
- New: **Swirl's Strata and Paint are drawn on the graphics card** too, like Echo, with the same picture as on the CPU, cell for cell. The original Swirl mode stays on the CPU.

### The Sutekh Time Tunneller
- New: **each machine's own controls move by remote.** `SUTEKH LFO <machine> <control> ON|OFF|SHAPE|RATE|DEPTH|PHASE|SYNC [value]` sets the **~** on one machine's control, the way `SUTEKH SET` sets its value: for example `SUTEKH LFO Scanimate bend ON`, then `SUTEKH LFO Scanimate bend RATE 0.25`. The global controls keep `SUTEKH LFO <control>`.
- Fixed: its blocks take their colour from the same point on the graphics card and on the processor, so both draw the same picture.

### Scopes
- New: **each scopes screen picks its own panel.** An output set to SCOPES has **Scope panel** under **Shows**: DESK (the same panels as the desk) or one panel filling the screen alone (waveform, parade, vector, diamond, histogram or false colour). Two scopes screens can now show the waveform and the vectorscope at once. Saved with the show. Remote: `OUTPUT SCOPES [DESK|WAVEFORM|PARADE|VECTOR|DIAMOND|HISTOGRAM|FALSECOLOUR]`. Every screen still measures the one signal SOURCE picks.

### Deckboy Mini
- New: **A browses for files** in Mini's terminal. The folder takes the list's place in the panel: arrows pick, typing narrows it (every word you type must be in the name), Enter opens a folder or adds a file and stays there, Left or Backspace goes up a folder, and Esc closes. Tab switches to typing a path, as A did before. Mini opens where you last browsed, or where the picked cue's file is.
- The desk's media browser and Mini's now list a folder with the same code, so both show it the same way.
- Fixed: **animated patterns move in Mini.** Swirl, Neon Drift and the other moving patterns showed one still picture for the length of each take. They are now drawn on their own thread, as in Pocket, so a pattern a slow machine cannot keep up with changes less often and the remote and the keys stay live.

### Installers
- Changed: Deckboy for Mac plays with FFmpeg 8.1.4, and encryption uses Mbed TLS 3.6.6. A downloaded update is checked against the digest GitHub publishes for it, besides its size.
- New: **the installers share one look**: Dr. Pixel, Deckboy and Prof. Video on a dot-matrix screen, on Windows, Mac and Linux.
- Fixed: Prof. Video has his moustache in every picture. The site and the Pocket zine showed him without it.
- New: Windows setup follows the system's dark setting, and shows the three of them while it downloads and installs. That part of the window was empty.
- Fixed: the Mac disk image's window was too short, so it opened with scroll bars and cut off the README's name.
- Fixed: Linux software centres showed Deckboy as version 0.99.357. A package now carries its own version.
- Fixed: the play mark in the small icons did not look like a triangle. From 32 pixels up they are now the painted cartridge.
- Fixed: Pocket's icon was a plain block on Android home screens with themed icons, and lost its corners in round ones.

### Tips and manual
- Fixed: the tips on the transport's `|<`, `<<` and `>>` buttons named the Home, Left and Right keys. Left and Right take the previous and the next cue, and Home does nothing there. The buttons have no key.
- Fixed: the colour tag's tip on a video cue named C, which clears the show. The key is K.
- Fixed: Companion's help and its connection error said Settings > Network > REMOTE. The setting is Settings > Control > **Listen on**, with the port, the passphrase and the trusted controllers beside it.
- Fixed: the manual's keys for the output window and for Open, and what the end action Stop does with hold on.

### Video School
- New: **Video School** on the website: a short history of video in eight stops, four labs that run in the page, and a field guide to cables, EDID and spec sheets, with Dr. Pixel and Prof. Video. It is free, and nothing you do there is sent anywhere.
- New: **a 12-week course, Video signal engineering,** for anyone who wants the arithmetic. Sampling, colour, codecs, timing, networks, measurement and the tracker, with eight labs, worked problems and a 90-second show to finish. Each module has an exercise in Deckboy that you read on its own scopes: a filter flattening the finest stripe, the luma equation drawn by a test pattern, a stream sent to yourself and counted.

## 2026-12-20 - v0.99.437 (the Time Tunneller on the graphics card, its machines' own controls, see-through glow and styles, Light Sweep)

### The Sutekh Time Tunneller
- New: **the Tunneller is drawn on the graphics card** (Direct3D, Metal or Vulkan), like the other generated sources. Where there is no card it is drawn on the CPU, now with about 40% less work a frame: at 1080p on four cores, 33 ms became 19 ms. Both draw the same picture.
- New: **each machine has its own controls.** A MACHINE section under the Tunneller shows the machine on screen (or pick one with - and +), its short set of four to six controls, RESET MACHINE, and ALL SETTINGS, which unfolds every number the machine sets. 50 is the machine exactly as built. Each control has its ~. A journey blends one machine's settings into the next. Remote: `SUTEKH SET <machine> <control> <0-100>`, `SUTEKH RESET <machine|ALL>`, `SUTEKH KNOBS <machine>`. Companion 1.2.7 has two new actions for them.
- New: **travel takes a random route.** Each lap visits the machines in a new order, and each change of machine swirls its own way. The desk and the output take the same route. The "now" line and `SUTEKH STATUS` name the two machines it is between.
- Fixed: the beam, the figure and the sprites keep their size from one journey to the next, so arriving at a machine no longer jumps.
- Fixed: the figure blends between shapes (a disc into a triangle, a triangle into a square) and the echoes slide between frames, so a journey no longer jumps where the shape or the echo gap changed.

### Effects and layer styles
- New: **Glow and Blur spread into the see-through parts of a picture**: text cues, lower thirds, a timer on a transparent backdrop, a PNG, and a clip with alpha such as ProRes 4444 or QuickTime Animation. A picture with no see-through parts looks exactly as before.
- New: **text cues and lower thirds take effects and layer styles.**
- New: **layer styles can go round what is in the picture**, such as a title's letters, not only round its box. The new **goes round** row picks auto, the box or the shape. Auto follows the shape when the picture has see-through parts. Remote: `STYLE SHAPE AUTO|BOX|SHAPE`.
- New: **Light Sweep**, a band of light that crosses the picture, inside its solid parts only. Speed, width, angle, softness, the pause between sweeps and a tint, and it runs over and over or once from the take.
- Fixed: a clip with alpha keeps its see-through parts. Where the graphics card's decoder would drop the alpha, Deckboy decodes that clip in software. On a Mac, ProRes 4444 keeps the card's decoder.
- **A look that changes in shows you already have:** a keyed clip, a PNG, a text cue or a lower third with a border, glow or shadow now draws it round the shape, not round the picture's box, and Glow and Blur on it spread into its see-through parts. To keep the box on one cue, set its **goes round** row to **the box** (remote: `STYLE SHAPE BOX`). To bring back the whole old look, for glow, blur and styles on every cue, start Deckboy with `DECKBOY_OLD_ALPHA_LOOK=1`.

## 2026-12-18 - v0.99.436 (the Sutekh Time Tunneller; Swirl's Strata and Paint; phone control for Mini; full-rate video on a Raspberry Pi)

> **Downloaded 0.99.436 on 18 December before 21:50 UTC? Please download it again.**
> That first build of 0.99.436 had the old Swirl Strata, the Folded mode and the cue name on the TAKE button. This build fixes them. It has the same version number, so Deckboy's update check will not tell you: install this one over it. Your shows are not changed.
> To check which build you have: in a Swirl cue, open MODE. The first build lists Folded. This build lists Paint.
> **How to replace it:** Windows installer: run the new `setup.exe`, which installs over the old one. Windows zip, Linux `.tar.gz` or AppImage: delete the old folder or file, then put the new one in its place. macOS: drag the new Deckboy to Applications and choose Replace. Flatpak: `flatpak install --reinstall Deckboy-0.99.436-x86_64.flatpak`. winget and the Pocket phone app are not affected.

### Desk
- Fixed: **in the Pro Player, a click selects a clip.** One click on any part of a row, its title included, selects it and puts it in PREVIEW. Before, a click on the title, comment, section or a fade opened its editor, so choosing a clip started renaming it. Double-click a cell to change it. Take, loop, hold and continue still act on one click.
- New: **the Pro Player has sound meters.** A meter across the top of each player's panel shows its sound, L above R: green to -18 dB, amber to -6 dB, red above, with a white mark for the peak. PROGRAM shows the program's sound; PREVIEW shows its own player's sound.
- Fixed: quitting Deckboy within ten seconds of opening a show made the next start skip that show and say it had closed Deckboy. A normal quit now clears the crash guard's mark; a real crash still leaves it.
- Fixed: in a big show, every click held the desk. Choosing a cue counts as a change, and 300 ms after any change the autosave wrote the whole show on the desk's own thread: about 1 s for 5000 cues, measured as 700-800 ms per cue chosen. The autosave now writes a copy on its own thread. Walking a 5000-cue show now takes at most 162 ms a cue (was 3.4 s), the same as a 100-cue show. A Save, opening another show and quitting still wait for it.
- Fixed: a Swirl's row picture now changes with its mode, zoom, flow, centre, bands and palette, not only with its speed, twist, pixels and colour.
- New: two Swirl modes. **Strata** has cut-out layers in 3D, flown through. Each layer has a ragged hole, its own strong colour and a black edge. The layers tilt and turn in 3D. The tunnel winds so the eye sits off-centre. Twist turns each layer's cut a little more than the one in front. Flow sets how much the layers tilt and the tunnel winds. Zoom sets the hole size. Speed sets the flight speed. **Paint** is thick marbled colour that twists into the eye. Twist sets how hard it spins near the eye. Flow sets how much the paint runs. Zoom sets the size of the marbling. Speed sets how fast it moves. Colours come from the palette. Choose them with Swirl's **mode** row. Each number has a ~ control. Remote: `SWIRL MODE` (1 Strata, 2 Paint). A show saved with Folded opens with Paint. The mode is stored as a number. The original Swirl mode keeps its look.
- New: **the Sutekh Time Tunneller**, under SOURCE > MADE BY DECKBOY. A video synthesiser that travels through 29 machines of video synthesis, 1962 to 2026: ANIMAC, Slater, Scanimate, Siegel PCS, Paik/Abe, VIDIUM, CVI Quantizer, Beck DVS, GROOVE, Sandin IP, Rutt/Etra, Jones Colorizer, Video Weaver, EMS Spectre, Jones Digitizer, Chromaton 14, Atari Video Music, Jones Frame Buffer, Chromachron, Chromascope, Fairlight CVI, SoundScope, LZX, Milkymist, Video Scope, Ming Mecca, Video Equations, Waveblitter and Videomancer. Each is one signal chain set differently, so between two machines the picture is part of each and never cuts. **machine** picks where it stands; **travel** sends it from machine to machine by itself, between **from** and **to**, round again or **there and back**; **linger** holds it at each one; **glide** sets how long a change of machine takes. Also **speed**, **scale**, **colour**, **feedback**, **listens** (the scopes draw the programme's own waveform), **brightness** and **detail**, each with a ~. While it moves, the section shows where it is now. Remote: `SUTEKH`.
- Fixed: a live source's row picture (a video synth on air, NDI, a camera) went blank and blinked after about three minutes on air.
- Fixed: a show could load "not a number" or infinity into a cue. A value that went bad once while the desk ran was saved that way and came back on every open: a cue's position, rotation, pause points and markers, effect and oscillator settings, drawings, slices, layer styles, motion zones and audio effects. Such a value now loads as the setting's default. Numbers read from an SVG mask and a MIDI map are checked the same way.
- Fixed: the Frame Count pattern's time readout froze on a negative number after 24.8 days of play.
- Fixed: an oscillator that was switched off lost its limits when the show was saved, if nothing else on it had changed. This applied to the oscillators on a cue's geometry, a Tone, Moire, Lumia and Illusion cue, masks and slices. The limits now stay.
- Fixed: the A/V Sync card, and the pop of the Pocket test card, slowly went out of sync with their own picture when the sound card's clock ran a little fast or slow. Their sound now stays on the picture's clock and is corrected in the silence between bursts, so the tone never clicks.
- Fixed: the text mode of the video synth could glitch differently on two outputs that showed the same frame.
- Fixed: when a show opened, the HyperDeck, vMix, Web Monitor and OSCQuery servers closed their sockets while their threads still used them.
- Fixed: scheduled starts when the computer's clock jumps. In the hour that repeats when daylight saving ends, a cue scheduled in that hour fired twice, and a time sync that set the clock back could fire a cue again. After the clock jumps forward (daylight saving starts, or the computer wakes from sleep), each playlist now takes only its latest cue that came due, not every cue it skipped. A cue scheduled for 00:00:00 now fires.
- Fixed: an effect whose oscillator was running with limits set came back wrong when the show was opened. The limits were lost, the next oscillator was off, and the effect's later settings had moved. Shows saved by earlier versions are mended as they open.
- Fixed: the LTC output's channel and the device's channel count were not saved, so LTC came back on channel 1 of a stereo device.
- Fixed: a Tone cue's sweep range, sweep length and identify time were not saved.
- Fixed: a sampler pattern of rests forgot the length chosen for it.
- Fixed: when a clip's timeline strip was rebuilt, Deckboy could stop the helper program it had just finished with a second time, after the system might have given its number to another program.
- Fixed: a clip whose file was cut short while it played (a drive pulled, a share dropped, a file still being copied) froze on its last frame and still said Playing until its full length had passed. After four seconds with no picture and no sound, the desk now takes the playlist off with its MEDIA LOST warning, and Mini says why in its log and moves on, so a looping installation tries the clip again.
- New: **Slices expose corner-pin and mesh-point coordinates**, with a scrolling properties panel, mouse-wheel navigation and visible scroll buttons. The controls remain reachable when oscillator rows are expanded.
- New: **Recording uses an available graphics-card encoder** for H.264 and HEVC: NVENC, QuickSync or AMF on Windows and Linux, and VideoToolbox on macOS. Deckboy checks each encoder with a test frame in the background. A take switches to CPU encoding if the hardware encoder refuses it; ProRes and DNxHR use the CPU. The render log names the encoder used.
- Fixed: **Live edits follow the cue everywhere it plays**, including its own output and group layers. Out points, audio tracks, speed, sound and look update while the cue is on air. Looping clips use the edited out point immediately.
- Fixed: **Undo includes remote show edits**, with a run of fader values grouped into one step. Restoring an audio track, sound switch, speed, direction or file also restores the live playback setting. Takes and transport keep their live state.
- Fixed: **NDI sending, receiving and discovery share runtime detection**, including the NDI Tools installation folders.
- New: **Folder imports and watch folders include MIDI files and presentations**, alongside video, audio and pictures.
- Fixed: **Presentation import finds LibreOffice across more installation locations**, including PATH, Windows installer registration, portable copies, Linux package locations and an explicit `DECKBOY_SOFFICE` path. `--devices` lists the available presentation converters.
- Fixed: **Media-tool discovery runs in the background with bounded waits.** The Encoder tab reports progress while ffmpeg is being checked and gives a reason when it cannot answer.
- Fixed: **Remote controls validate their arguments**, including on/off words, speed and pan ranges, and complete, finite numeric values.
- Fixed: **Audio plugins receive batches of control changes across successive audio blocks**, preserving settings when many controls move together.
- Fixed: **The Dashboard takes its own clicks when opened over Settings.**
- Fixed: **a camera, window or app source that sends no picture says so.** Until its first frame, a source showed green stripes with no words, which looked like broken video or a graphics fault. It now shows a dark card reading **WAITING FOR** and the source's name, and after 5 seconds with nothing, **NO PICTURE FROM** it, with **IS IT ON, AND NOT IN USE BY ANOTHER APP?** The row keeps the source's icon instead of a picture of the card. An OBS Virtual Camera that OBS has not started sends nothing, for example.
- Fixed: **taking a camera, window or app source on air no longer puts a card on the output while it starts.** The output and preview hold the last cue's picture until the source sends its first frame, as they do for a clip. The NO PICTURE card still comes up if nothing arrives.
- Fixed: **the render log says why a source has no picture**: once per take, how long it waited, whether the capture stopped, and what ffmpeg reported (a camera that is not there, one that is busy). Before, a failed capture left no trace in any log.
- New: **REPORT A PROBLEM makes the report for you.** It saves one file, "Deckboy report" with the date, on your Desktop, with the version, the system, the graphics renderer and the end of Deckboy's logs; shows it selected in a window; and opens the report form on GitHub already holding the log lines that usually say what went wrong. Drag the file into the form and press Submit. Nothing leaves the computer until you do.
- New: **The playlist says what is up and what fires next, in words.** The cue on air wears a red **ON AIR** tag and a red frame; the cue **TAKE** will fire wears a green **NEXT** tag and a green frame; a cue armed for **GO** wears an amber **STANDBY** tag. Before, only shades of the theme told a live cue from a selected one.
- Fixed: **phone control's address prefers Wi-Fi.** On a computer on both a wired network and Wi-Fi, the QR code and the phone server used the wired address, which a phone on the Wi-Fi cannot reach, so pairing failed.

### Pocket
- Fixed: **a tap while you type does not press the control under the text.** Setting the remote passphrase (MENU > PHONE), a tap to finish, or any tap after Android's Back had put the keyboard away, went through to the button underneath, such as < MENU, and the PHONE page was gone. A tap on the text brings the keyboard back; a tap anywhere else keeps what you typed, as Enter does. The same goes for the desk address and every name.

### Mini
- Fixed: **on a Raspberry Pi, films play at their full rate.** When Mini runs full screen on the Pi's console (no desktop), the hardware decoder's picture goes straight to the display's own video layer, and Mini's text and cards are drawn on a layer above it. Before, the Pi 3's graphics chip had to redraw every frame, so a 1080p 23.976 film showed about 20 frames a second and a 720p 59.94 clip about 30. Measured on a Pi 3: 24.0 and 59.6, at about a fifth of the CPU. Mini's Pi download now carries Raspberry Pi's own FFmpeg, whose decoder can hand its frames over. During a crossfade or a fade, Mini draws as before. `DECKBOY_VIDEO_LAYER=0` turns the layer off, and `DECKBOY_ZERO_COPY=0` turns off the hand-over too.
- New: **phone control.** A phone on the same network runs Mini the way the desk's phone page runs the desk: what is on air, its time and what plays next, a big GO, the cue before and after, 10 seconds back and on, stop, blackout (held), loop, mute, the volume, shuffle, stop after this cue, crossfade, and the cue list (tap: standby or next; hold: take it now). It is **off until you turn it on**: Shift+I turns it on and off and Mini remembers it, `--phone` turns it on for a run and `--no-phone` keeps it off. Turning it off never stops the show. A phone pairs from a **pairing card** on the output: a QR code, a six-letter code and the address. The card shows only when nothing is playing: I (which turns phone control on), a TV remote's MENU key, `PAIR SHOW`, or Pair another phone on a paired phone; at start only with `--pair-card first` or `always`. The code works only while the card is up and only once; the phone then keeps a key of its own. A paired phone can list and forget phones; `PHONES FORGET ALL`, or a `deckboy-forget-phones` file on the SD card's boot partition, forgets them all. Private networks only. Options `--phone`, `--no-phone`, `--phone-port`, `--pair-card never|first|always`. Remote: `PAIR`, `PHONES`.
- Fixed: **a short clip plays even when the decoder is slow to open.** On a Raspberry Pi, a clip's clock ran while its decoder was still opening, so a short first clip could end before a frame was shown.

## 2026-12-12 - v0.99.435 (an output with no screen, for NDI and other feeds; lip sync comes back at once after a pause in the sound)

### Desk
- New: **an output with no screen.** Settings > Video Outputs > Screen > Hardware display has a first choice, **NO SCREEN (feeds only)**. The output opens no window on any display; it draws its picture off-screen and sends it to whatever is on for it: NDI and the NDI key, Spout, DeckLink, ST 2110 or a stream. What it Shows still applies. It has its own size (720p, 1080p, 2160p or custom; 1080p to start) and its own rate (23.98 to 60, or the show's Refresh rate, or 60), and it draws and sends exactly one frame per period of that rate, with NDI receivers told the same rate. **ADD OUTPUT** offers **NDI OUTPUT (no screen)**: an output with no screen, NDI on and the output on, in one press. Choosing a display puts it on a screen again. Remote: `DISPLAY NONE [WxH] [rate|AUTO]`, `DISPLAY <n>`; STATUS says `display=none`. Before, NDI from an output needed its window open (window off: no frames), and a windowless Stream output sent NDI at whatever rate the desk ran (46-52 frames a second, unevenly) while telling receivers 30.
- Fixed: after a pause in the sound, lip sync now comes back at once. When the machine is busy for a moment, or the sound device glitches, the picture runs on while the sound stops. Before, the picture was then up to 150 ms off the sound and came back at 5 ms a second: a 70 ms pause left the sound 50-60 ms late for about 7 seconds, at the edge of what EBU R37 allows (60 ms late). Now, if the picture stays more than 30 ms off the sound for a quarter of a second, it lines up with the sound again. Steady playback is unchanged (60 s on a real sound card, no realignment). STATUS shows the count as `av_steps=`, and how far off the picture was at the last one as `av_last_step_ms=`; the log says `av step` each time. A heavily loaded machine whose picture and sound clocks drift apart faster than the gentle steering can follow now realigns every few seconds at about 35 ms, where before it drifted to 150 ms and then jumped.

## 2026-12-12 - v0.99.434 (the A/V Sync card and the A/V SYNC analyser)

### Desk
- New: the **A/V Sync** test pattern, a broadcast flash-and-beep card for lip sync. Once a second the whole picture is white for one frame (three frames every tenth second) while a 1 kHz burst plays on both channels for the same time, at -18 dBFS. Then L plays a 500 Hz ident tone and R a 2 kHz tone, and the L and R boxes light while each plays. The card also shows timecode, a frame count, one cell per frame with the current one lit, a sweep, and the EBU R37 / ITU-R BT.1359 tolerance scale. A new A/V Sync cue has its sound on. Remote: `PATTERN ADD av-sync`.
- New: the **A/V SYNC** analyser, in the scopes footer beside SOUND. It pairs each flash in the focused playlist's picture with the 1 kHz burst in its sound and shows the gap: + is sound late. The median of the last 30 readings, each reading on a -200 to +200 ms scale with the EBU R37 and ITU-R BT.1359 bands, the verdict, and when a flash and a burst were last seen and heard. **MEASURE AGAIN** clears it. It reads the A/V Sync card, or any feed that carries a flash with a 1 kHz beep (a capture card, NDI, a camera and microphone). Accurate to about one frame. It says what it is measuring: the A/V Sync card on the same playlist is a SELF-CHECK of Deckboy; a feed that comes back (a capture card, NDI, a camera and microphone) is the chain. **CALIBRATE** keeps the median of a source known to be in sync, through that input alone, as the input's own offset and takes it off every reading after (saved with the show); UNCALIBRATE forgets it. Remote: `SCOPES BIG avsync`, `SCOPES AVSYNC [ON|OFF|RESET|CALIBRATE [OFF]]`.
- Fixed: a cue's **AUDIO** switch (in the inspector, on the cue row, and `CUEAUDIO`) did nothing to a cue that was playing. OFF left it sounding and ON left it silent until the cue was taken again; only its gain changed live. The switch now acts at once, and the clip carries on from where it was. This also applies to a cue playing on an output of its own.
- Fixed: the "NDI Runtime required" and "Blackmagic Desktop Video required" prompts were drawn under the Settings window, where their toggles are. Pressing **NDI SENDING** or **DECKLINK** on a computer without the runtime only greyed the screen around Settings, and the hidden prompt took the next click. The prompt is now on top and, for NDI, gives the reason the runtime did not load.
- Fixed: NDI is also found where the NDI installer says it put it (`NDI_RUNTIME_DIR_V6` / `V5`, and NDI 6 Tools' own runtime folder) on Windows, and in `/usr/local/lib` and the NDI SDK for Apple folder on macOS for sending, as it already was for receiving.

### Deckboy Pocket
- New: **A/V SYNC** (MENU > OUTPUT > A/V SYNC) measures the room, the way a hardware analyser's phone app is used. With a CAMERA cue live it reads the camera's picture as it arrives and the phone's microphone as it hears: point the camera at the screen and the phone at the speaker while the source plays the A/V Sync card. The same analyser as the desk's, with CALIBRATE. With any other cue live it measures that cue as Pocket plays it. A/V Sync cues on Pocket have their sound on. Remote (on the phone): `AVSYNC [ON|OFF|RESET|CALIBRATE [OFF]]`.

## 2026-12-12 - v0.99.433 (patterns in groups and on one output keep moving; the outgoing cue keeps playing with its effects)

### Desk
- Fixed: a moving pattern, timer, video synth or tone on one output's own cue, or in a group (MULTI-OUT, LAYERS, MOSAIC, TIMELINE), stopped moving when its transition ended, and the output showed a still picture until the next take. Only the playlist's own cue was animated each frame. Video cues were not affected. (0.99.432)
- Fixed: a cue with effects or a grade (Super Ripple, Melt, any effect), a moving pattern, a video synth or a timer stopped moving for the length of the transition out of it, and the next cue came in over a still picture. Now it keeps playing through every transition style, with its effects still running and no change at the take. An effect drawn on the graphics card continues there. Only plain video and audio cues did this before (0.99.418). Live inputs (camera, capture, NDI, streams, a browser) still hold their last picture. (0.99.432)

## 2026-12-11 - v0.99.432 (group cues; one output per cue; each output its own transition; the Pro Player; layer styles; Super Ripple; game controllers; editable shortcuts; crew pages; spoken countdown; INFO)

### Desk
- New: **group cues**. Select two or more cues, right-click and select "make group". A group row is added, with the selected cues under it. A group plays its cues from one GO, and GO, NEXT and SKIP go past the cues in the group. In the inspector's GROUP section, "plays" can be SEQUENCE, LAYERS, MOSAIC, TIMELINE or MULTI-OUT. SEQUENCE plays the cues in order, one after the other. LAYERS plays them all at the same time, one over another, with the first cue on top. MOSAIC plays them all at the same time, side by side, and "layout" can be GRID, 2-UP, 70/30 or QUAD. TIMELINE plays each cue at its own start time, one over another, with the first cue on top. In the GROUP section, drag a cue's bar to change when it starts, or type the time in "starts at". Each cue's row shows its start, for example +2.0s. MULTI-OUT plays cue 1 on output 1, cue 2 on output 2 and so on. A group plays up to 8 cues. If there are more cues than places or outputs, the extra cues are not shown, and a message tells you. With a transition, the picture before dissolves into the group, and the group dissolves into the cue after it. A group ends when its longest cue ends. Then the group holds, or, with CONTINUE set to FOLLOW, it goes on to the cue after the group. Right-click a group to fold it, open it or ungroup it. Alt+G makes a group of the selected cues. On a group, Alt+G ungroups it. Remote: `CUEGROUP [STATUS] | MAKE [<first> <last>] | UNGROUP | MODE SEQUENCE|LAYERS|MOSAIC|TIMELINE|MULTIOUT | LAYOUT GRID|2UP|7030|QUAD | START <seconds> | FOLD | OPEN`.
- New: **one output per cue**. In the cue's OUTPUT section, set it to PLAYLIST'S (the default: every output its playlist feeds) or to one output. OUTPUT steps through only the outputs that show the cue's playlist. A cue set to one output plays only on that output, and the other outputs continue to show what they had. The playlist row shows the output, for example "OUT 2". If the routing changes so that the output no longer shows the cue's playlist, the row shows a red OUT 2! and the cue plays nowhere. A cue for PLAYLIST'S takes its playlist's outputs back. When a cue on one output ends and does not loop or hold, that output goes black. STOP, PLAY and PAUSE act on all the outputs of the playlist together, and CLEAR stops everything. The running order continues from the last cue taken, on any output. The sound of a cue on one output goes to the playlist's sound device and into that output's recording, stream and NDI. A cue on one output does not advance by itself (auto-next) in this version. Remote: `CUEOUTPUT [PLAYLIST'S | <output>]` (ALL is also accepted); STATUS shows `lanes="output:cue"`.
- New: **each output its own transition**. In Settings > Video Outputs > Screen, OUTPUT TRANSITION is PLAYLIST'S (the take's transition, as before) or a style and a length of its own, which then wins on that output: the main screen can dissolve while a confidence screen cuts. Sound follows the take. Remote: `OUTPUT TRANSITION [PLAYLIST | <style> [<seconds>] | <seconds>]`.
- New: the caption under the monitor picks which output the monitor shows: the playlist's output, or any one output, so an output with its own transition can be watched from the desk. Remote: `OUTPUT MONITOR [<n> | PLAYLIST]`.
- New: **hold, run and cut a transition**. While a transition runs, a strip along the bottom of the program monitor shows how far it has gone, with HOLD and CUT. HOLD stops the transition with the two pictures mixed. If the outgoing cue was playing, it continues to play at that mix and its sound stays at the same level. RUN continues the transition from that point. CUT finishes it immediately, and the sound of the outgoing cue fades out in 30 ms. Shift+Enter also does a CUT; with no transition running, it is a TAKE as before. Remote: `TBAR [STATUS] | HOLD | RUN | CUT` (the same verb as Pocket), and `CUT`.
- New: **layer styles** on every picture cue, video included. The STYLE section of the inspector has a border, a drop shadow, an outer glow, rounded corners, an inner shadow, an inner glow, a bevel, a colour overlay and a gradient overlay, each with its own switch, sizes, strengths and colours. Sizes are a share of the picture's short side, so a style looks the same on a small picture-in-picture and a full screen. Every number can have an oscillator. Remote: `STYLE`.
- New: the **Pro Player** desk layout. A cue table (Take, number, title, comment, section, length, loop, hold, continue, fades) over two big pictures side by side: PREVIEW (blue) and PROGRAM (red). TAKE, END ALL and GO TO 10 / 20 / 30 sit between them. LEFT is the largest clock, with PLAYED and LENGTH beside it. Each player's controls are on its own side under a small picture. In the table, the preview row is blue and the program row red. The preview plays the selected cue with its own sound on an output you choose for it (never the program's), with IN and OUT you can set; TAKE starts the cue at its IN. Each player has GO TO IN / OUT, a frame step, fades and SPEED from 0.0001x to 10x, as tape (the pitch follows) or keeping the pitch. The program has a scrub that you arm first. Every cue has new Comment and Section fields; a cue under a separator shows its section. Remote: `PROPLAYER`.
- New: **game controllers**. A gamepad (Xbox, PlayStation, the Nintendo Switch Pro Controller and other gamepads that SDL knows) or a flight stick runs the desk with no setup. On a gamepad, A is GO and B is STOP. On a Nintendo pad, A is the button on the right, as on the Switch. The left face button plays or pauses, and the top face button is TAKE. The D-pad up and down move the selection (hold to repeat), and left and right select the playlist. LB and RB skip back and on. LT is CUT. Hold RT to stop a transition with the two pictures mixed (HOLD), and release it to RUN. The right stick moves the master level. Start takes all the playlists, and Back held for 1 second is BLACKOUT. There are also maps for the Logitech Extreme 3D Pro, the Logitech/Saitek X56 stick and throttle, the Saitek X52 and X52 Pro and the Thrustmaster T.16000M, from the button numbers that the makers publish. On a throttle, the lever crossfades. On a flight stick, the FLY button lets the stick move the picture on air, and a second push puts the picture back. Each controller's buttons are in the MIDI map, so LEARN and the monitor work with them. Settings > Control > CONTROLLERS lists the connected controllers. For each one, select ready-made, off or my own. My own copies its map into the computer's map, where you can change each button. Rumble on GO makes the gamepad that pressed GO buzz. Remote: `CONTROLLERS [LIST] | MAP <n> READY|OFF|OWN | RUMBLE ON|OFF`, `FLY ON|OFF|TOGGLE | X|Y|TURN <-1..1>`. `MASTERVOL +N` and `MASTERVOL -N` change the level by N.
- New: **editable keyboard shortcuts**. Settings > Control > KEYBOARD SHORTCUTS shows the desk's keys in groups: GO, SELECT, CUES, EDIT, SHOW FILE, OUTPUT and DESK. Click a key, then press the new key. Each action can have two keys. To remove a key, click it again while it waits for a key. The keys that Deckboy had before are the Factory profile, which does not change. Your first change makes a profile called "My keys". NEW, RENAME, DELETE and RESET ALL work on profiles. EXPORT writes a text file that you can read and edit, and IMPORT adds a file as a profile. When you give an action a key that another action has, the key moves and the other action has no key. A cue's hotkey on that key also moves. UNDO puts it back. Esc, the keys in text fields and the frame steps do not change. The panic key (stop every deck) can move, and on its new key it also works when a dialog is open. The profile is a desk setting. Ctrl+/ shows the keys of the profile that is in use. Remote: `SHORTCUTS LIST | PROFILE [<name>|FACTORY] | SET <action> <1|2> <key|NONE> | NEW <name> | RENAME <name> | DELETE | RESET | EXPORT <file> | IMPORT <file>`.
- New: **crew pages** for a stage manager's tablet or a crew member's phone, on the same web server as phone control and behind the same passphrase. Turn them on in Settings > Network > PHONE & TABLET > Crew pages, then open `/crew`. COUNTDOWN shows the time left on the cue on air in large numbers, in real seconds at any speed, with its name, the next cue and the clock. The numbers turn amber at 10 seconds and red at 5 seconds. PLAYLIST shows the running order with the cue on air, the next cue, separators and waits. API lists every remote command and lets you try the commands that phone control allows. COUNTDOWN and PLAYLIST only show information, so they work when phone control is off. Remote: `CREW [STATUS] | ON | OFF`.
- New: **INFO over the program monitor**. Click INFO above the monitor, or press Shift+I, to see the show's health in three columns: PICTURE (the renderer, the decode of each playlist, the free disk space for recordings), OUTPUTS (each output's refresh against its screen and its faults, the recording, the sound device of each playlist) and CONTROL (MIDI, game controllers, remote clients, phone control, OSC, timecode chase, the desks that follow this one). Each line has a light: green works, amber needs a look, red will stop the show, grey is off. Amber and red say why. Click a line to open its settings. When a line is red and the panel is closed, the INFO button is red. Shift+I or Esc closes the panel, and Shift+I can be changed in KEYBOARD SHORTCUTS. The lines show only what the desk measures. Remote: `INFO [OPEN | CLOSE | TOGGLE]` gives every line as text.
- New: the **spoken countdown**. The desk says the time left on the cue on air ("ten ... five, four, three, two, one") on a sound device of its own, for headphones or a stage manager's speaker. Turn it on and off with the **SPOKEN** chip beside OUTPUT, above the monitor. Set it up in Settings > Audio > SPOKEN COUNTDOWN: the voice (a lesson character, CUSTOM pitch, size and breath, or one of the computer's own voices: Windows speech voices, macOS voices, or espeak-ng on Linux), the sound device, the volume and the numbers to say. TRY IT says "three, two, one". A seek past a number does not say it late, and a paused cue says nothing. The setup is kept with the computer, not the show. Remote: `SPOKEN STATUS | ON | OFF | VOICE | VOICES | DEVICE | VOLUME | NUMBERS | PITCH | SIZE | BREATH | TRY`.
- New: **row pictures**. Each playlist row shows a picture at its left: a video's first frame, a picture itself, a pattern drawn small, or what a live source showed while it was on air. A sound shows its waveform, and other cues show their kind's icon. Rows in the narrow playlist of the default layout now show a picture too. Right-click a cue and select "picture: from a file..." or "picture: this frame" to give it its own picture. The picture is kept in a Thumbnails folder beside the show, and BUNDLE takes it along. "picture: automatic" goes back. Settings > System > APPEARANCE > Row pictures turns them off. Remote: `CUEPICTURE [STATUS] | AUTO | FILE <path> | FRAME | ROWS [ON|OFF]`.
- New: **separators and delays** in the playlist. Right-click a cue and select "add separator above" or "add separator below" to add a heading, for example ACT 2 or INTERVAL. A separator is shown between two lines in its colour tag. It never plays: GO, NEXT, SKIP, the continues, auto-next and shuffle go past it, and a TAKE with a separator selected takes the cue after it. "add delay before..." and "add delay after..." add a WAIT cue of the number of seconds you type. A WAIT keeps the picture and sound that are on air, then takes the next cue automatically. Remote: `SEPARATOR [ABOVE|BELOW] <text>`, `WAIT [BEFORE|AFTER] <seconds>`.
- New: the **Colour** source (SOURCE > MADE BY DECKBOY) fills the picture with one colour. Set the colour with hue (0-360), saturation and brightness (0-100%), or from the colour picker: the palette, the screen, a hex value or a name. Each of the three can have an LFO. Remote: `FILL STATUS | HUE | SATURATION | BRIGHTNESS | SET <colour> | LFO`.
- New: **still of this frame**. Right-click a video cue to keep the frame it is on as a PNG in a `Stills` folder beside the show. An image cue of that picture goes in after the video. The frame is the one on the playhead when the cue is on air or in the preview; otherwise it is the frame a TAKE opens on. The picture is read from the file at its full size, without the cue's effects. A reversed or bounced cue gives the frame that is on the screen. Remote: `STILL`.
- New: two projectors one above the other. `VIDEO BLEND STACK <output> <overlap>` sets the areas and blends of the focused output (on top) and `<output>` (below) together, as `VIDEO BLEND PAIR` does side by side. Either overlap can now be given as a share of the picture, e.g. `10%`, as well as in projector pixels.
- New: choose all mono tracks in a media file as one multichannel source, or keep the channels of a selected surround track. Route up to eight source channels with the cue matrix, with a stereo mix at the desk.
- New: **this desk's name** (Settings > Network > THIS DESK) is the name that other machines see for this computer. NMOS shows it as the node and in each sender's name, OSC Query and the phone and web monitor pages use it as their title, FOLLOW sends it to the leading desk, and STATUS reports it (`desk="..."`, and `deskName` in STATUS JSON). If you do not set a name, all these keep their old names. NDI names do not change, because switchers route by them. The NMOS node keeps its ID when you rename the desk, so controllers do not lose it. The name is a desk setting, so a show does not bring one with it. Remote: `DESKNAME [<name> | CLEAR]`.
- New: **the subtitles' look**. In a video cue's CAPTIONS section, LOOK sets the size of the words, the place (BOTTOM or TOP), the distance from that edge, the style (BOX, OUTLINE or SHADOW) and the colour (white, yellow or any colour from the colour picker). The size and the distance are a percentage of the picture's height, so a cue looks the same on a 720p screen and on a 4K wall, and each can have an LFO. The subtitles are now part of the cue's picture: when you make the picture smaller or move it, the subtitles move with it, and they fade with the cue. A line that is wider than the picture becomes smaller. The program monitor shows the subtitles also when no output is on. A cue from an older show keeps the look that it had: a box, white, 4.5% high, 6% from the bottom. Remote: `SUBTITLE LOOK [SIZE <1-20> | PLACE BOTTOM|TOP | EDGE <0-45> | STYLE BOX|OUTLINE|SHADOW | COLOUR <colour>]`.
- New: **wiggle on any picture.** GEOMETRY has a WIGGLE switch: the picture bobs and tilts a little, like the Arcade Lower Third. It works on the desk and on Pocket (PLACE > WIGGLE). Remote: `WIGGLE [ON|OFF|TOGGLE]`.
- New: the **Bounce** animation for a Text cue: the words sit at a slight angle, rock and hop, like the Arcade Lower Third. Remote: `TEXTCUE ANIM bounce`.
- New: **spin**. An oscillator on an angle can turn it round and round with no jump: one whole turn each cycle. Under the oscillator on a cue's rotation, and on an effect setting that is an angle (Kaleidoscope rotation, Colour hue turn, Channel offset angle, Blur angle, Schlieren knife angle, Relight light angle, Time cube turn), select SPIN RIGHT or SPIN LEFT. Rate and the tempo lock still set how fast it turns. On these angles any oscillator now goes round past the end instead of stopping there. Remote: `GEOLFO ROTATION SPIN [RIGHT|LEFT]`, `FX LFO <n> <A-D> SPIN [RIGHT|LEFT]`.
- New: **thirteen more oscillator shapes**: Wander (glides between random values), Pulse (a square with a short or long ON part), Bounce, Spring (jumps, overshoots and settles), Heartbeat, Breathe, Stairs, Rise, Fall, Stutter (random on and off), Chaos (never repeats: calm stretches and wild bursts), Once (one swell when the cue is taken, then still; on the tempo lock, once at the start of each cycle) and Clock (follows the time of day, like a clock hand). Pulse, Spring, Stairs, Stutter and Clock have one more setting on the oscillator row. On the desk, the shape cell now opens a list instead of stepping through the shapes. Remote: `FX LFO <n> <slot> SHAPE <name>` and `... AMOUNT <0-100>`.
- New: an **Illusion** drift field can turn as a whole. ROTATION turns the field round its centre (0-360 degrees); select SPIN RIGHT or SPIN LEFT under its oscillator to turn it round and round with no jump. A **Moire** source's TURN has SPIN too. Remote: `ILLUSION ROTATION <0-360>`.
- New: the MIDI **Port** is a list of the MIDI inputs that are connected now. A port that is set but not connected shows "(not connected)". Select "type a name..." to type a name.
- New: a **Monitor** row in MIDI CONTROL opens the MIDI and OSC monitor.
- New: `OUTPUT HEALTH` gives the health of every output in one line, for example `1=LIVE 2=ERROR`.
- New: `VIDEO WARP MOVE <corner> <dx> <dy>` also takes a share of the output's picture, for example `1.5%`.
- New: `PHONE PAIR LINK [<page>]` makes a new one-time pairing code that lasts two minutes and replies with the join address. `PHONE PAIR SPENT` says whether it was used. Both work only from this computer.
- New: the **Super Ripple** effect. The picture turns molten and flows like smoke: pulled along a billowing, swirling flow, lit like liquid metal, with a slow wave rolling through. SPEED sets how fast it flows, SIZE how big the swirls are, SMOKE how much it billows, GLOSS the highlights and WAVE the swell. Colour can be the picture's own, chrome or gold. It runs on the graphics card. Remote: `FX ADD super_ripple`.
- New: INFO tells you when a playlist's sound ran out. If the sound device asks for sound and there is none ready, the room hears a short gap. The playlist's sound line turns amber and says how many gaps there were in the last minute. STATUS gives each playlist's total (`underruns=`).
- New: **five lessons** for this version: The heist (group cues), Two screens (one output per cue), Roll the tape (the Pro Player), The glamour shot (layer styles) and Count it aloud (the spoken countdown). Each one has a new guest.
- Changed: **desk settings** now belong to the computer, not to the show. These are the settings for how the desk looks, sounds and works: theme, language, sound effects, UI scale, layout, clock, hover tips, the space bar and the GO guard. Also this computer's MIDI controller, monitor device, recordings folder and captions model, and network control: the web remote, the web monitor, OSC Query, the vMix API, NMOS, trusted controllers and the Companion passphrase. Opening a show does not change them, NEW keeps them, and shows do not save them. A show that you get from someone else cannot change your language or open your computer to network control. The first start with this version takes them from the show it opens, so nothing on the desk changes. SAVE AS MY DEFAULTS now keeps only the show settings. Settings > System > DEFAULTS > RESET DESK SETTINGS sets them back to the factory settings and does not change the show. Remote: `DESKSETTINGS [STATUS] | RESET`.
- Changed: **numbers move smoothly when you drag them.** Drag a number in the inspector and it now moves in small steps for every setting, not only geometry, fades and effects: for example position, crop, brightness, contrast, saturation, hue, speed (in steps of 0.01x, not 0.25x), in and out points, transitions, waits, sound gain, pan and fades, the key, oscillator rate and depth, the video synth, Text, Timer, Tone, Sting and Voice. The - and + buttons keep their steps. Numbers that count something (an output, a loop count, a channel, a port) still move one at a time.
- Changed: **Settings has a Control tab**, after Audio. MIDI CONTROL (from Audio) and REMOTE CONTROL, OSC QUERY / FEEDBACK, vMix API and TALLY TRIGGERS (from Network) are together on it.
- Changed: with many cues selected, a setting that is not the same on all of them (for example the X and Y size) reads "mixed" in the inspector.
- Changed: the greeting is now "Ahoy hoy, it's Deckboy!".
- Changed: `VIDEO BLEND` with no value now sends its values back in the reply. Before, it showed them only in a toast.
- Changed: in Settings > Video Outputs, the test card has two buttons: CARD ON Output 1 (the selected output) and CARD ON ALL. Each button says what a press does.
- Changed: the test card says each output's name once (OUTPUT 2, or its new name), the screen it is on, and which playlists feed it. When an output shows more than one playlist, each has its layer letter, A at the bottom, for example "SHOWS  A: Deck 1  B: Deck 2 (top)". The fps and missed-frames line is gone; INFO and STATUS still show them.
- Changed: the splash screen at start is now chosen at random every time. Before, the first start of each new version showed the Deckboy wordmark.
- Changed: a lesson's card moves so that it does not cover the picture, or a button or cue that it names.
- Changed: a multiview window that shows an output shows only the output's name, for example OUTPUT 2 or SCHOOL HALL.
- Fixed: **UNDO after adding a cue.** UNDO did nothing after you added most kinds of cue or dropped files on the list. Now you can undo every add. A drop of many files is one step. A file that a watch folder adds is its own step, so UNDO removes the file and keeps your last edit. From the remote, DMXCUE NEW, SCRIPTCUE NEW, TCCUE NEW, NETCUE NEW, MIDICUE NEW, FADE NEW and TARGET NEW now give the cue the same colour as the menu does.
- Fixed an issue where a video file with its own subtitle track came in without its subtitles. The track is now found when the file is added or when a cue's file is replaced.
- Fixed an issue where the desk stopped for several seconds when you took a cue whose file has its own subtitle track. The subtitles are now read in the background: the cue starts at once and its subtitles show when they are ready. On a large file on a hard disk this can take 10 seconds or more.
- Fixed an issue where the time left on a cue with a SPEED or TAPE SPEED other than 1x was wrong: at 2x it showed two times the real time left, and counted down two seconds each second. The REMAINING plate, the playlist row, the Control window and the clicker footer on an output now show the time left in real seconds. Pocket's REMAINING chip has the same fix.
- Fixed an issue where a memo, MIDI, DMX or other control cue with a continue went to the cue after the cue on air, not to the cue after itself. When the control cue was after the cue on air, its continue did not fire. Also, after a TAKE of a control cue, the selection now moves to the next cue, so that the next TAKE does not fire the same control cue again.
- Fixed an issue where a Lower Third with Wiggle on, or with the Arcade look, stopped wiggling when it began to move out, so it jumped as it left. It now wiggles until it is gone.
- Fixed an issue where, with a border on, a cue's outer glow was hidden under the border and its drop shadow started inside it. Both are now cast by the bordered shape.
- Fixed an issue where, with two or more cues selected, GEOMETRY and the colour rows showed the first cue's values as if all the cues had them. Width, height, offsets, rotation, mode, crops, brightness, contrast, saturation and hue now show "mixed" where the selected cues differ.
- Fixed an issue where the list in the Rundown layout did not scroll with the mouse wheel. The wheel now moves the list one row a notch, and the next TAKE brings it back to the cue on air.
- Fixed an issue where the Surf section of the inspector started folded when a Surf cue was selected.
- Fixed an issue where the shortcut sheet (Ctrl+/) showed Home / End. These keys work only in the tracker.
- Fixed an issue where, in the Backwards, ROT13 and other cypher languages, some text was shown normally: VOLUME at the top, cue and source names, and any label made of a translated word and more. Under a cypher every word on the desk and on Pocket is now changed once, names included.
- Fixed an issue where the DASH action menu was in English in every language. Its groups and actions are now translated; a saved DASH keeps working whatever the language.
- Fixed an issue where 47 right-click menu items were in English in every language: make group, ungroup, fold, open, the row-picture items, separators and delays, and the older SOURCE menu labels. They are now translated.
- Fixed an issue where the lesson step that asks you to press a ~ passed only for an effect's oscillator. Any ~ now passes: position, a source's own control or a tone.
- Fixed an issue where a phone page lost its desk when the desk's address changed. The page now finds the desk again.
- Fixed an issue where a multiview window for an output or a playlist showed a cut when the output did a transition. A window for an output now shows that output's picture as it goes out, with its transitions, layers, masks and effects (before warp and edge blend, like PROGRAMME). The playlist pictures in the Console, Rundown, Clip Grid and Pro Player layouts show the transition too.
- Fixed an issue where, on Windows, an output set to a fixed size (for example VIDEO 1920X1080) left full screen every time you clicked the desk, and after three times in 15 seconds stayed out of full screen for 30 seconds. An output of a fixed size now stays full screen, with its picture scaled to the screen, and the screen's display mode does not change. Only a refresh rate that you set changes the display mode.
- Fixed an issue where a playlist taken out of the room and back in while a clip played stayed silent until the next cue.
- Fixed an issue where some translated text showed "?" in place of letters, in 32 languages (in German, for example, FORWARD read "VORW?RTS"). These lines are translated again.
- Fixed an issue where the suggestion to convert to HAP came back in every show. Once you close it, or convert, it does not come back on this computer.
- Fixed an issue where CARD ON ALL could not turn the test cards off. Now it turns every card off when any output shows one, and turns them on when none does.
- Fixed an issue where, after the Scopes lesson, the program monitor stayed on BOTH, also in the lessons after it. A lesson now gives back the monitor view that you had.
- Fixed an issue where three lesson pointers pointed at the wrong control: SOURCE instead of the item in its menu, the clock instead of STOP in Stage timers, and the vectorscope instead of FALSE COLOUR in Scopes.

### Deckboy Mini
- New: **Mini speaks your language.** It follows the computer's language; `--language <code>` or the remote's `LANGUAGE <code>` picks another. The terminal panel, its key pages and its messages are translated; in a right-to-left language the terminal stays in English (most terminals cannot join or order those letters), and the status bar on the output shows the language properly. The Mini downloads carry only Mini's own lines of each language, so they stay small.
- New: **game controllers**. A gamepad runs Mini: A is GO and B is STOP (on a Nintendo pad, A is the button on the right). The left face button plays or pauses, and the top face button takes the selected cue. The D-pad up and down select a cue (hold to repeat), and left and right take the cue before or after the cue on air. LB and RB go 10 seconds back or on. Back held for 1 second turns BLACKOUT on or off. On a flight stick, button 1 is GO, button 2 is STOP and the hat is the D-pad. Mini's map cannot be changed. Remote: `PADS`.

### Deckboy Pocket
- New: **the sampler** (MENU > SAMPLER: ON). The list becomes 64 pads in four banks, A to D, one pad for each cue. Tap a pad to put its cue on air. MODE sets each pad to ONE (plays once, then the loop that was on air comes back), LOOP (plays until you tap it again) or HOLD (plays while you hold it). A tap waits for the next beat. BPM sets the tempo and TAP sets it from your taps; the tempo follows Ableton Link when Link is on. PATTERN shows a step pattern of 1, 2, 4 or 8 bars, one step for each beat. Pick a pad for a step, or REST. REC keeps the pads that you tap as the pattern plays, and UNDO takes back the last pass. There are 16 patterns, saved with the show. SONG can now have pattern rows (ADD PATTERN) as well as playlists. Remote: `SAMPLER [ON|OFF|PADS|PATTERN]`, `PAD <n> [UP]`, `PADMODE <n> ONE|LOOP|HOLD`, `BPM`, `TAPTEMPO`, `QUANTISE OFF|BEAT|BAR`, `PATTERN [<1-16>] [PLAY|STOP|REC|CLEAR|UNDO|BARS <n>|STEP <beat> <pad|REST>]`, `SONGPATTERN <1-16>`.
- New: the **Magic 8 Ball** (MENU > ADD > MAGIC 8 BALL). Ask it a question and shake the phone: the ball churns, the die floats up, and it answers. There are twenty answers, all sassy, and it never gives the same one twice in a row. Taking the cue asks again too.
- New: **layer styles show on Pocket** (and in Deckboy Mini). A cue styled on the desk (border, shadow, glow, rounded corners, inner styles, overlays) now looks the same on the phone, on its HDMI screen and in Mini; before, it played there plain. The styles fade with the picture during a transition.
- New: **text cues on Pocket**. MENU > ADD > TEXT adds one and opens the keyboard for its words; " / " starts a new line. WORDS on the cue's sheet changes them, also while it is on air. Remote: `ADD TEXT [words]`, `WORDS <cue> <words>`.
- New: **game controllers**. A gamepad or a flight stick runs Pocket. On a gamepad, A is GO and B is STOP (on a Nintendo pad, A is the button on the right). The left face button plays or pauses, and the top face button takes the selected cue. The D-pad up and down select a cue (hold to repeat), left is BACK and right is GO. LB and RB go 10 seconds back or on. Start opens MENU. Back held for 1 second turns BLACK on or off. On a flight stick, button 1 is GO, button 2 is STOP and the hat is the D-pad. While HAPTICS is on, GO makes the gamepad buzz. While Pocket follows a desk, the controller cannot do GO, BACK or TAKE, the same as the screen. Remote: `PADS`.
- New: **CLEAR** for the left button (MENU > SKIN > LEFT BUTTON). It stops whatever is going out, like the desk's CLEAR.
- New: Pocket's language list has the cyphers that the desk has: ROT13, Atbash, 1337, Morse, Alienese II and Backwards.
- Changed: a slider for a setting with a very wide range, such as an LED tile size (8 to 8192), now gives the small values more room. 128 is about 40% along it, not at the left end.
- Fixed an issue where Pocket's face spoke English when Pocket was set to another language. Every line the face says is now in Pocket's language.
- Fixed an issue where a rendered shell on its side looked smeared above and below, under the status bar and the gesture bar. The landscape shells now have real plastic there.
- Fixed an issue where, on a rendered shell on its side, the left button's word was printed higher than MENU. The two buttons and their words now line up with the shell.
- Fixed an issue where the SYNTH list on a cue's SET page had a blank button.

### Integrations
- Companion module 1.2.2: actions for the layer styles (a style on or off, its numbers, its colours, clear), Wiggle, rotation spin, and the Pro Player's PREVIEW and PROGRAM players. The Illusion action can set its rotation, and the LFO settings list has the amount and spin.
- Companion module 1.2.1: an action whose text field is empty (Say, Character, Effect choice, Shader file and input, Lumia value, Pad controls, Code, Sequence) writes a warning in Companion's log instead of doing nothing. A playlist, output or window number shows only when the chosen option uses it, and stops at the desk's own limit (16 playlists, 16 outputs, 24 multiview windows). The effect LFO action uses the same setting list as the other LFO actions, and the Lumia actions name each control as the desk does.
- Fixed three issues with the NDI tally trigger (Settings > Network > TALLY TRIGGERS > NDI receiver). The first cut to the output after a receiver connected did not take the cue. A switcher that connected with the output already on program took the cue; now that is the switcher's starting state, and only a cut takes. A receiver that disconnected while on program ran the "when taken off air" action, so a network fault could stop a clip on air; now a receiver that joins or leaves does not count as a cut.

## 2026-11-27 - v0.99.431 (Surf in the SOURCE menu; the SOURCE menu balanced)

### Desk
- Fixed an issue where Surf was not in the SOURCE menu, so the desk could add it only with the remote command `PATTERN ADD surf`. It is now in SOURCE > MADE BY DECKBOY.
- Changed: the SOURCE menu has three more sections: SHADERS, TEXT AND TIMERS, and SYNTHS AND VOICE. Its columns are now balanced, so the menu has less empty space.

## 2026-11-27 - v0.99.430 (Deckboy Pocket for Android; backup desk and phone outputs; desk layouts; rendered skins; Surf, Illusion, Mega Ripple, Breath)

### Deckboy Pocket (new)
- New: **Deckboy Pocket** runs a show from an Android phone (Android 10 or later, 64-bit). It uses the same engine as the desk. It opens and saves the desk's `.deckboy` show files.
- The APK is on the release page. Pocket is not in Google Play. Android asks once for permission to install it. iOS is not available.
- Sources: video, pictures and sound from the phone. PATTERN gives the desk's test signals. SYNTH gives Swirl, Lumia, Illusion, Fireside, Portal, Moire, Surf and the Video Synth. Each setting is on the cue's SET page.
- Camera: the phone's cameras, with zoom across the lenses, tap to focus, manual focus, exposure, LOCK and the flashlight. The microphone gives the camera's sound.
- Pocket decodes pictures itself and reduces them to the output size as it reads them. A picture that it cannot read shows "Could not read ...".
- Text cues show their words at the cue's size, alignment and colour. The desk's typewriter, fades and crawls are not available on Pocket.
- Output: connect a USB-C to HDMI adapter for a full-size output at its own resolution. Or use the phone's screen, full screen, with ghost controls. MAP sets the output's corners to fit a screen.
- OUTPUT > AREA sets the part of the picture that the output shows. Drag its edges on the picture, or set LEFT, TOP, RIGHT and BOTTOM in output pixels. AREA also has MIRROR H, MIRROR V, TURN, MATTE and DELAY. These are the show's output settings, so a show is the same on the desk and on Pocket. Remote: `AREA`.
- T-bar: tap RIGHT on the pad for GO. Hold RIGHT to move the transition by hand. Release it to stop the transition with the two pictures mixed. Hold LEFT to move it back. If you move it all the way back, the take is cancelled and the cue that was on air continues. GO completes a stopped transition. A bar at the bottom of the picture shows the position. Remote: `TBAR`, `TBAR HOLD`, `TBAR MOVE <seconds>`, `TBAR RUN`.
- PLACE: drag the picture to move it, pinch to resize it and twist to turn it. Drag an edge handle to crop that edge. Double-tap to reset.
- XY pad: the X and Y number panels have an XY key beside OK. One finger sets X and Y together. CANCEL restores both values. KEYS returns to the keypad.
- LFOs: each number that can move has a `~`, as on the desk, with LOWEST and HIGHEST. Four more sources follow the phone: TILT (lean left and right, +/-45 degrees), TURN (rotate like a steering wheel, +/-180 degrees), SHAKE (rises with a shake, then settles) and MIC (the sound level in the room). TILT and TURN move the value in both directions. SHAKE and MIC only increase it. The sensors are on only while a cue on air uses them. Android asks for the microphone the first time MIC is used. On the desk these sources read zero (`phone-tilt`, `phone-turn`, `phone-shake`, `phone-mic`). Remote: `LFO <cue> <setting> ON|OFF [shape] [rate] [depth]`; the shape can be `tilt`, `turn`, `shake` or `mic`.
- Songs: make playlists in MENU > SHOW (NEW, RENAME, DELETE), then put them in order on the SONG page. Each step is a playlist and a repeat count. LOOP SONG starts again at the top. The parts join with the playlist's transition, with no black between them. Remote: `SONG`, `SONG ADD <playlist> [times]`, `SONG REMOVE <step>`, `SONG CLEAR`, `SONG PLAY`, `SONG STOP`, `SONG LOOP ON|OFF`, `SHOW PLAYLIST NEW [name]|RENAME <name>|DELETE`, `SET <cue> END HOLD|LOOP|NEXT [seconds]`.
- Tour of tricks: a new Pocket opens with a playlist that shows its features. Each cue goes on after 8 seconds with a different transition. MENU > SHOW > OPEN > TOUR OF TRICKS opens it again. Remote: `SHOW TOUR`.
- Language: MENU > PHONE > LANGUAGE. PHONE'S uses the phone's language. You can also select any language that Deckboy has. Pocket uses the phone's fonts for scripts such as Japanese, Chinese, Korean, Arabic and Hindi. Names of cues, shows, playlists and addresses stay as typed. Remote: `LANGUAGE [<code> | PHONE]`.
- Screens: Pocket fits screens of all shapes, upright or on its side. On a small screen that is almost square, such as a flip phone's cover screen, Pocket shows a compact face: a large picture, ON and NEXT, and large BACK and GO buttons. The list is in MENU > LIST.
- 25 rendered shells (MENU > PHONE > SHELL). The left button can be BLACK, PLAY/PAUSE, MUTE, PLAY NEXT, STOP AFTER, SHUFFLE, FULL SCREEN or IDENTIFY (MENU > PHONE > LEFT BUTTON).
- Pocket keeps the phone awake during a show. The face goes to sleep after 5 minutes without a touch.
- Remote control: port 5510, with many of the desk's commands. By default, Pocket accepts commands only from the phone itself (over USB with `adb forward`). MENU > PHONE > REMOTE CONTROL > FROM THE NETWORK accepts private LAN and Tailscale addresses. It needs a passphrase of 8 characters or more: send `AUTH <passphrase>` first. Five incorrect passphrases close the connection. `PLACE <cue>` reports a cue's scale, position, turn, crop, flips and fit. `VIEW SHEET <cue> CALC <label>` opens a number's panel. `SNAP <file>` writes a screenshot to Pocket's own folder.
- The guide is an eight-page zine. Read it online at docs/pocket-zine.html, or print it on one sheet and fold it.

### Following a desk
- New: a desk can **lead** (Settings > Network > Lead other machines). Deckboy Mini (`--follow`, or `SYNC FOLLOW <address>`) and Deckboy Pocket (MENU > SYNC) follow it on the same network. They take, pause, seek and black out with the desk, on the desk's clock.
- New: **backup desk** (Settings > Network > Follow a desk, BACKUP). A second desk follows each playlist of the first. It plays in step with all outputs black and the sound off. A frame around its window shows this. If the primary stops for 1 second (or 0.5, 2 or 4), the backup takes over at the same position and stays live until you press RE-ARM. It can cut an ATEM to its own input when it takes over. DRILL starts a practice takeover. If the primary stops leading or closes normally, the backup does not take over. Test result on one PC: when the primary process was stopped, the backup was live in 0.35 to 1.1 seconds, within 1.5 frames of the primary's position. An ATEM cut that cannot be sent is cancelled after 3 seconds, when the link drops, or by RE-ARM.
- New: FLEET. A desk set to FLEET plays along, live, and follows the primary's blackout.
- New: **phones as outputs** (Settings > Video Outputs > Phones). The list shows each phone's number, name and state: in step, frames off, battery, MISSING or fetching. PLAYS selects what the phone shows: the focused playlist, a specified playlist, or nothing. The show saves this choice by the phone's name. IDENTIFY shows the phone's number on its screen. Phones also show in the tally of the Operator, Showpiece and Compact layouts.
- A phone that does not have a cue's media gets it from the desk, shows the progress, and then plays in step. It can get only the media of the show's cues. Test result: a 30-second 720p clip arrived and played in 0.6 seconds over USB.
- New: **a phone as a playlist**. Set PLAYS to **Its own list**. The phone's cue list then shows on the desk as a playlist with the phone's name. GO, TAKE, STOP, PLAY and PAUSE on that playlist control the phone. The desk's BLACK also blacks out the phone. The playlist's monitor shows the phone's picture about four times a second, with the live cue and its remaining time. Changes to the list on the phone show on the desk within 1 second. You edit the list only on the phone. When the phone is not connected, its rows are grey and the header shows "phone away".
- Remote: `FOLLOW`, `TIME`, `SYNC LEAD ON|OFF`, `SYNC STATUS`, `SYNC FOLLOW <address> [BACKUP|FLEET]`, `SYNC STOP`, `SYNC DRILL`, `SYNC REARM`, `SYNC TAKEOVER <ms>`, `OUTPUT PHONES`, `OUTPUT PHONE <name|number> PLAYS FOCUS|DARK|OWN|<playlist>`, `OUTPUT PHONE <name|number> IDENTIFY`. Deckboy Mini: `SYNC FOLLOW`, `SYNC STOP`, `SYNC STATUS`.

### Desk layouts
- New: **Layout** (Settings > System > APPEARANCE > Layout). A layout sets where the parts of the desk are. The theme and the skin set how they look, so all themes work with all layouts. The show saves the layout. Remote: `LAYOUT CLASSIC|OPERATOR|SHOWPIECE|RUNDOWN|THEATRE|CLIPGRID|CUESTACK|CONSOLE|COMPACT`, `LAYOUT SHOW|EDIT`.
- **Classic**: the desk as before.
- **Operator**: LIVE and NEXT monitors, with a countdown on LIVE. One running order shows the live, next and played rows. GO shows the cue that it plays. It also has BACK, HOLD and SKIP with their keys, the transition time (CUT, 1, 2 or 4 s), hot cues F1-F8, and a status row with the tally of each output. BLACK needs a half-second hold and is at the far end from GO.
- **Showpiece**: the programme fills the window behind smoked-glass panels. The panels show the timecode, the beat, BPM and Link, the playlist faders, and each moving oscillator on the live cue as a wave. GO is a dial whose ring counts down the live cue. The cues are a filmstrip along the bottom.
- **Rundown**: preview and programme, a multiview of the other playlists and outputs, CUT, AUTO and FADE TO BLACK, and transport controls for the live clip. The rundown is back-timed: it shows when each item goes on air and when the show ends. Item states are ON AIR, PREVIEW, READY, MISSING, SKIPPED and DONE.
- **Theatre**: GO, and the standby cue with its number, name, pre-wait, action, post-wait, next action and notes. The cue list uses dense rows. The side panel shows each running cue with its own STOP, and PANIC.
- **Clip Grid**: for VJs, with the arrangement of DJ software. Deck A and deck B each have a live picture, progress, remaining time, transport and a channel fader. The mixer between them has the output, BPM, the beat, TAP, LINK, QUANTISE and the crossfader. The clips are below, one row for each playlist. A column number fires that clip on all playlists. With QUANTISE on, the whole column starts on one beat.
- **Cue Stack**: GO, the standby cue with its pre-wait and next action, and a countdown for the running cue. Large rows show pre-wait, action, post-wait and continue. The stage manager's notes show for the standby cue and the cues after it. It also has BACK, PAUSE ALL and PANIC.
- **Console**: a vision mixer with monitors, a PROGRAM bus, a PRESET bus, the next transition and its time, CUT, AUTO and FTB. With two or more playlists, each playlist has its own M/E bank. FTB is one control for the whole desk.
- **Compact**: for a 1366 x 768 laptop. One playlist, the live monitor, a tray with INSPECT, NEXT and OUTPUTS, and GO at the bottom.
- All layouts except Classic have SHOW and EDIT. SHOW hides the edit controls and the bottom bar. EDIT shows them again.
- Drag the dividers between the main panels to change their size. The show saves the sizes as fractions of the window. Remote: `LAYOUT SPLIT <divider> <0-1>`, `LAYOUT SPLIT RESET`.

### Skins
- New: **20 skins**. A skin sets the shape of panels and buttons (round, pill, cut corner or hand-drawn), their edges, light and shadow, a surface texture and a typeface. The skins are Console HD, Studio, Brushed, Bakelite, Arcade, Paper, Synth, Toybox, Phosphor, Field, Switcher, VCR, Test Gear, Modular, Membrane, Rack, Pocket Grey, Pocket Clear, Rubber Hose and Goo. Select one in Settings, as for a theme.
- Each skin scales with the UI scale (checked at 0.75x, 1x and 2x). The cue colour stripe, selection glow, scrollbars, toasts, tips, menus, dropdown lists and settings tabs use the skin's shape.
- Pocket Grey and Pocket Clear have holographic and vinyl stickers.
- Twelve typefaces for the skins are included, each with its licence in `data/fonts` (SIL Open Font License; Luckiest Guy: Apache 2.0).
- The existing themes do not change.
- New: **24 rendered skins**, first in the Theme list, in the materials of Pocket's shells. Their panels, recesses, key caps, desk surface and stickers are rendered in Blender and then fitted to each part at its size. They work in all layouts, at all UI scales and in all window sizes. A key keeps its own colour, so a lit tally is a lit key.
  - Fourteen solid: Broadcast, Bakelite, Hi-Fi, Synth, Space Age, Field Kit, Arcade Cab, Swiss, Neon Night, Ceramic, Carbon, Toybox, Brass, Concrete.
  - Ten in frosted clear plastic: Grape Soda, Lime Jelly, Orange Soda, Cherry Jelly, Ocean Jelly, Ice, Smoke, Glow, Crystal Pink, Teal Insides. One circuit board is visible through all the panels. Small LEDs on it flash. They stop while an output is live.
  - Walnut: walnut veneer with a satin finish.
- For theme authors: `style_` lines in `theme.txt` set the shape and finish (manual, chapter 21). `style_kit <folder>` selects a kit in `data/desk-kits`.

### Sources
- New: **Surf** (SOURCE > MADE BY DECKBOY, from 0.99.431; in 0.99.430 only on Pocket and by `PATTERN ADD surf`). A side view of the sea, made by a fluid simulation. Waves come in, rise over the shallows and break on the sand. Each Surf has its own beach. NEW BEACH makes a different one. Objects that you throw in move with the water and wash up: a duck, a beach ball, a rubber chicken, a toaster, a watermelon, a traffic cone, a bottle, a surfboard, a critter, a surprise, or one of your cues (a picture or logo with its transparency, a video's first frame, or a text cue's words). Throw objects in with the THROW IN buttons, by dragging a cue onto the monitor, or with a Target cue set to "Throw into Surf". Settings: WAVE HEIGHT, PERIOD, WIND, SKY (day, sunset, night) and THROWS IN, each with an LFO. On Pocket, hold the picture while it is on air to throw things in. Processor time at 1080p: about 6 ms. Remote: `SURF DROP <thing|cue number|cue name> [x%]`, `SURF CLEAR`, `SURF BEACH`, `SURF THINGS`.
- Surf has music. Set MUSIC to ON in the SURF section (on Pocket, on the SET page). The music loops and follows the sky: one recording for day and sunset, one for night, with a 2-second crossfade. It uses the cue's level, pan and fades. Remote: `SURF MUSIC ON|OFF`, `SURF SKY DAY|SUNSET|NIGHT`.
- Warning: the new beach is haunted.
- New: **Illusion** (SOURCE > MADE BY DECKBOY). Six optical illusions: **Drift** (rows of shapes that seem to turn), **Ouchi** (a disc of tiles that seems to float), **Cafe wall** (straight rows that look tilted), **Vanish** (dots that disappear while you look at the centre), **Grid** (dark dots that seem to flicker) and **Dancer** (a silhouette that seems to turn in either direction). Each number has an LFO. It runs on the graphics card at 60 fps at 4K (Direct3D 11 and 12; Metal and Vulkan not yet tested), or on the processor in about 12 ms for a 4K frame. Remote: `ILLUSION`.

### Effects
- New: **Mega Ripple**. Rain drops make rings on water that spread, cross and reflect from the edges. The picture shows through the water. It bends where the surface slopes, shines where the surface faces the light, and is brighter where the rings focus it. Under the water the picture can FLOW and MELT. Settings: RIPPLE, RAIN, CALM, DROP SIZE, FLOW, MELT, SHINE, and colour (the picture's own, chrome or gold). `RIPPLE DROP [n]` drops 1 to 8 large rings on cue; other counts are refused with a reason. It runs on the graphics card, at about 2 ms for a 1080p frame (Direct3D 11 and 12 match the processor's picture within two levels).
- New: **Breath**. The picture expands and contracts slowly and unevenly. PACE sets one breath every 12 to 2.5 seconds. FLOW sets the drift. At its default of 35%, the edges of a 1080p picture move about 2 pixels. It runs on the graphics card (Direct3D 11 and 12 match the processor's picture within one level).
- New: **Critter Brush**, a tool in the Draw source. A stroke puts down small animated pixel creatures. There are 18 designs. CRITTER sets them to change together (every 1 to 8 seconds), to change at each stroke, or to use one design. WRITE WORDS writes text with them. DOODLE draws a loop automatically. The brush size sets the creature height. A full 1080p screen of large creatures takes about 3.5 ms a frame. It is not yet available for finger drawing on Pocket. Remote: `DRAW CRITTER TOGETHER|ALTERNATE|<name>`, `DRAW EVERY <s>`, `DRAW WRITE <words>`, `DRAW DOODLE`.
- New: **saved effect chains**. In a cue's EFFECTS section, **save chain...** saves the cue's effects, settings, LFOs and motion driver with a name. **load chain** puts a saved chain on the selected cues in any show. A click replaces the chain. **+ add** (or Shift-click) adds it at the end. Each is one undo step. Chains are text files in the settings folder (`effect-chains`), so updates keep them and you can copy them to other computers. Ten starter chains are included. Remote: `FX SAVE <name>`, `FX LOAD <name> [ADD]`, `FX PRESETS`.
- Changed: a drag on an effect's amount or setting moves it 1% a step (hold Shift for smaller steps). Before, it moved 5%. The - and + buttons still move 5%.

### LFOs and values
- New: each number of a pattern or synth has a `~` (LFO): Swirl, Portal, Fireside, Moire, the Video Synth and the test signals. Lumia and Illusion had this already. The show saves the LFOs, and Pocket shows them.
- New: each LFO on the desk has LOWEST and HIGHEST, to limit its movement to part of its range.
- Changed: a drag on a source's number moves it in 250 steps across its range (one step every 2 pixels). Scale moves 0.5% a step, rotation 0.25 degrees, fades 0.05 seconds. The - and + buttons do not change.
- Fixed an issue where an LFO on a pattern's number, a Video Synth number, or a picture's position, size or turn ran at 120 BPM and did not follow the show's tempo, Link or sound.
- Fixed an issue where Swirl and the Video Synth jumped when their speed changed, for example with an LFO on the speed. A constant speed gives the same picture as before.

### Show control
- New: after a TAKE, the next cue is selected, so the next TAKE plays it. This applies to Enter, the TAKE button, and GO from a lighting desk over MSC (a GO with no cue number plays the next cue). Disarmed cues are skipped. Companion's `TAKE` does not change the selection. To turn this off: Settings > System > SHOW FLOW > **TAKE selects next**.
- New: the Space key can do TAKE (Settings > System > SHOW FLOW > **Space key**). Shift+Space then plays and pauses. The default is still PLAY/PAUSE.
- New: rename a playlist: right-click its tab or its name. Rename an output with RENAME in Settings > Video Outputs. A blank name restores the default. Remote: `NAME <text>`, `DECK <n> NAME <text>`, `OUTPUT NAME <text>`.
- New: **Mirror** for an output (Settings > Video Outputs > Screen, under Orientation): off, horizontal, vertical or both. Use it for rear projection or a mirror in the light path. Remote: `VIDEO OUTPUT FLIP OFF|H|V|BOTH|NEXT`. STATUS reports `flip=`.
- New: warp corner selection. TL, TR, BR and BL at the right end of the warp toolbar select a corner. Tab selects the next corner (Shift+Tab the previous one). The arrow keys move the corner, Shift ten steps at a time. Use this for a corner behind the toolbar.

### Clickers and keys
- Fixed an issue where a presenter clicker that sends arrow keys (for example a D'San Perfect Cue) did nothing. Right and Left now take the next and previous cue with the transition, as Page Down and Page Up do. This also works when a full-screen output has the keyboard and while the shortcuts sheet is open. In the tracker, Right and Left are GO and BACK.
- The clicker's blank button (B, blackout) also works when a full-screen output has the keyboard.
- Changed: to step a paused video one frame, use Shift+Right and Shift+Left (Ctrl: 10 frames; Alt: 1 second). Plain arrow keys did this before.

### Streaming and recording
- Fixed an issue where no stream or recording started with ffmpeg 9.1, and a camera did not open on Linux. ffmpeg 9.1 refuses `-thread_queue_size` on an input. Deckboy now checks the ffmpeg version once and omits that option where it is refused. Older versions of ffmpeg are not affected.
- Fixed an issue where Deckboy on Windows could stop responding when a stream or recording stopped or retried after its encoder failed to start.
- Changed: when a stream or recording stops, Deckboy shows the encoder's reason, for example "stream video stopped -- the encoder said: Connection refused". The reason shows in Settings, STATUS and Companion. Each output's encoder log is in the state folder (`logs/stream-1.log`).

### Web Monitor and phone control
- Fixed an issue where viewers of the Web Monitor could block phone control. The connection limit counted all connections, so eight viewers or idle browser connections stopped all replies. The limit now counts live pictures only (Settings > Network > Web Monitor > **Viewers at once**, default 8). Test result: phone control replied in 0.01 s with 12 viewers and 24 idle connections.
- Fixed an issue where phones could not connect to the web server after the computer's address changed (a different Wi-Fi network, a new DHCP lease, or waking from sleep), or when the network came up after Deckboy started. The server now checks the address every 3 seconds and moves to a new address, with a message that shows it.
- Security: incorrect passphrases are counted for each device, for the Web Monitor and phone control. Before, the Web Monitor had no limit, so the shared passphrase could be guessed there. A paired phone is never locked out.

### Graphics card
- Fixed an issue where 0.99.428 and 0.99.429 ran all effects, transitions and Lumia on the processor on Linux and on Windows with the Direct3D 12 renderer. A 4K show with effects could drop frames. Windows with Direct3D 11 and macOS were not affected. On Direct3D 12, all 25 GPU effects and Lumia now run on the graphics card and match the processor's picture. Vulkan is not yet tested.

### Pictures and video
- Fixed an issue where a portrait photo from a phone (stored sideways with a rotation flag) showed stretched. It now shows in its correct shape. Add again a photo that was stretched before.
- Fixed an issue where a picture whose width is not a multiple of 16 (for example a JPEG 200 pixels wide) could crash Deckboy.
- The desk now decodes a picture itself when its ffmpeg cannot.

### Command line
- Fixed an issue where command-line flags (`--devices`, `--version`, `--help` and others) showed nothing when run from Command Prompt or PowerShell on Windows. The output now shows in that window. Output sent to a pipe or a file is not affected.

### Interface and localisation
- New: Lithuanian (Lietuvių). Deckboy has 38 languages.
- Changed: Deckboy's greeting is "Ahoy hoy! I am Deckboy." on the desk and on Pocket. Languages with their own greeting keep it.
- Fixed an issue where the inspector's rows were drawn over the controls below them when its header filled its area.
- Fixed an issue where the APPEARANCE card in Settings > System was one row too short, and RECORDING's Render row was under the WATCH FOLDER heading.

### Lessons
- Fixed an issue where Caroline Polkadot's mouth did not move while she sang in the Datamosh lesson.
- Fixed an issue where RESTART was missing from the cards of lessons with many steps, such as Draw. VOICE and RESTART now share the row when there is no space beside VOICE.

### Integrations
- Companion module 1.2.0: new actions for Surf (drop, beach, clear, music, sky), Mega Ripple drop, output Mirror, desk layout and playlist names. No actions were removed or renamed.
- Each release is now posted to the Deckboy Discord automatically.
- The comparison page now includes Cue2.

## 2026-11-16 - v0.99.429 (Lumia moves smoothly)

### Shows
- Fixed: on Windows, 0.99.428 closed while opening a show saved by an older version when a cue's path had a letter outside plain English (an accent, for example). Deckboy opens the last show at start, so it then closed at every start. Such a path is now read correctly and the cue finds its file. 0.99.427 opened the same shows.
- New: a show that closed Deckboy while it opened is not reopened at the next start. Deckboy opens the default show instead and says which show it left out. Open that one from OPEN.
- If Deckboy stops on an error it did not expect, it now writes where it stopped to deckboy-crash.log, as it already did for other crashes.

### Sources
- Fixed: Lumia's lines shook from one frame to the next when shimmer was above 0, and a new Lumia cue starts with shimmer at 30. Now shimmer makes the lines waver smoothly, on the outputs, on the desk and in a render. At shimmer 0 nothing changes.

### Lessons
- Fixed: the Sound lesson's song was silent until it looped, 40 seconds in. Any sound file taken the moment it was imported did the same. It now starts as soon as Deckboy has read the file.
- In the Datamosh lesson, Caroline always sings in the Experimental voice: with CHIP she sings the lyrics, as with WORDS. OFF is still silent.
- Fixed: Caroline's singing could be cut into pieces several times a second, depending on the sound card. She now stays in time with the video without cuts.
- Fixed: setting lesson voices to OFF let the line being said go on for up to 5 seconds. A change of voice now stops it at once.
- The Datamosh lesson now waits until you have watched the music video to the end before the effect, so you see the clean cuts first.
- Fixed: in "When it goes wrong", the PANIC step went by on its own, so PANIC was never pressed. It now waits for PANIC.
- Fixed: "Keeping time" said TAKE starts the stage timer and Space holds it. A timer runs on its own START and STOP, apart from playback, so the clock never ran and the hold step went by on its own. The lesson now says START and STOP, and waits for each.
- Fixed: a lesson card could sit on the control it pointed at, or on the one beside it (in "Transitions", the card covered the transition time it asked for). The card now keeps clear of the control and the rows next to it. A walk through every lesson found 65 such steps; now none.
- New: RESTART on a lesson card starts the lesson again from its first step, with a fresh practice show. Companion: `TUTORIAL RESTART`.
- New: click a progress dot on a lesson card to go to that step, back or forward. Companion: `TUTORIAL STEP <n>`.
- The VOICE choice on a lesson card is now small underlined words after the progress dots. Fixed: it was a button drawn over the progress dots, and with a short label (CHIP, OFF) the last dot stuck out past its right edge.

### Companion
- The Companion module is now 1.1.0. It is 1.0.10 renumbered: Bitfocus counts a new feature (the LFO listen setting) as a minor version.

### Packaging
- Fixed: 0.99.428 came out with no Flatpak. This release has one again.

## 2026-11-15 - v0.99.428 (4K effects and transitions on the graphics card; Render to file; Shader, Lumia and Voice sources; Ableton Link; Melt and Circuit Bend)

### Themes
- New theme: **Rainbow Road**. The whole desk turns slowly round the colour wheel, one lap every two minutes. Each colour keeps its brightness, so every label stays as readable as in any other theme. Any theme can do it: `hue_cycle <seconds>` in its `theme.txt`.

### Screens
- New: **Screens > STAGE**, a projection simulator and blend planner. A room with the screen, the programme on it, each projector's picture, overlaps and cone of light; turn round it with the mouse. The planner takes the screen's size and the projectors' pixels, lumens, throw ratio, overlap and number, and gives the row's pixels, each picture's size, the throw distance and the screen's brightness (lux, nits, foot-lamberts), with the best fit when the pictures cannot cover the screen exactly, and the same with one projector more or less. One button sets the outputs' areas and edge blends to match. The plan is kept with the show.
- New: `VIDEO BLEND ROW <first output> <how many> <overlap px>` blends a row of three or more projectors, as `VIDEO BLEND PAIR` does two.

### Phone remote
- New **PAD** on the phone page: drag one finger on a square and two controls move together, such as an effect's glow and blur, a deck's opacity, or Lumia's flow and prism. Stack several effects on the pad and they all follow. **HOLD** springs every control back when you let go; **LATCH** leaves them where you left them. It uses the same pairing and passphrase as the rest of the page, and the desk lets go by itself if the phone goes quiet. Companion: `PAD <deck> SET <x 0-1> <y 0-1>`, `PAD <deck> RELEASE`, `PAD <deck> MODE HOLD|LATCH`, `PAD <deck> ASSIGN <slot> <X> <Y>` (a control is `OPACITY`, `FX<n>.AMOUNT`, `FX<n>.A` to `F`, or `NUM.<name>` such as `NUM.lumia.flow`), `PAD <deck> REMOVE <slot>`, `PAD <deck> CHIP <slot> ON|OFF` and `PAD <deck> LIST`.

### VJ mode
- **Ableton Link.** A LINK button in the VJ bar joins the Link session on the network. Deckboy follows the tempo and the bar of Live, Traktor, Rekordbox and any other Link app. It shows "LINK: 3 peers". A tempo set by a peer updates the BPM here; TAP and a typed BPM are offered to the session. The LFOs and the quantised takes use the session's beats. Saved with the show. Tested with Ableton Live 12 on Windows: Deckboy joined Live's session and a tempo set in Deckboy moved Live's. Live on Windows shows its LINK button only when its audio driver type is ASIO. The build option is `ENABLE_LINK` (on by default); Link is vendored in `native/extras/link`.
- **Quantise length.** A take can wait for the next beat, 1 bar, 2 bars or 4 bars (four beats a bar), or not wait. The QUANTISE button steps through them. Before, a take could only wait for the next beat. With Link, bars follow the session.
- A four-beat light shows the beat of the bar, and while a take is held the bar says "TAKE waits for the bar: 0.9 s".
- Companion: `VJ LINK <on|off|status>` and `VJ QUANTISE <beat|1|2|4|off>` (`on` and `off` work as before).
- Fixed: the blend, TAP and tempo buttons in the VJ bar drew but could not be clicked. The desk cleared its list of clickable buttons right after the bar added to it.

### Render to a file
- New: **RENDER TO FILE** (MENU > RECORDING). It makes a file frame by frame: each frame is drawn when the last is written, so a 4K60 file comes out perfect on a laptop that cannot play it live. It is not a screen recording. Choose this cue, cues N to M, or an output's whole show; 1080p, 4K or the output's size; 25, 30, 50 or 60 frames a second; ProRes 4444 with alpha, H.264 or PNG frames. A bar shows `frame 1,368 of 3,600`, the frames a second and the time left.
- The show's clock steps by exact frames while it renders: generated sources, LFOs, effects and video files all use it, and a video file is read at the render's rate with no dropped frames. The same render gives the same file twice. Not frame-exact yet, so the dialog refuses them and says why: live inputs, browser pages, timers, rotation and the size and position oscillators, Text mode, the motion puppet and Audioprint. Masks, slices, a layer's corner pin and the output's crossfader are refused with a reason. Not drawn: sound.
- Transitions are drawn between the cues of a range or a whole show, each cue's own style and length (crossfade, dips, push, wipe, iris, portal, shatter, clouds, ghastly), frame-exact. An output's whole show draws every layer of the output with its opacity, blend and rect. Both give the same bytes twice.
- Companion: `RENDER START <CUE|CUES a-b|OUTPUT> <1080P|4K|OUTPUT> <25|30|50|60> <PRORES|H264|PNG> <file>`, `RENDER STATUS`, `RENDER CANCEL`, `RENDER DIALOG`.

### Playback
- Fixed: importing a MIDI file made a sound cue instead of a MIDI file cue wherever the computer's ffmpeg can read MIDI files (ffmpeg-full builds can, and the Windows download carries one).
- New: **direction** on a video cue: **forward**, **reverse** or **bounce** (there and back, no frame shown twice at the turns). Deckboy makes a reversed or bounced copy of the cue's trimmed range once, in the background, and plays it; until then the cue plays forwards and the row shows how far the copy has got. A new trim makes a new copy. The sound is reversed too. A clip whose every frame is a whole picture (ProRes, HAP, DNxHR, MJPEG, PNG...) gets a lossless copy in seconds, in its own codec; others (H.264, H.265...) are encoded, and choosing reverse says which. Companion: `DIRECTION [FORWARD|REVERSE|BOUNCE|STATUS]`.

### Deckboy Mini
- Fixed: resizing the terminal left copies of the status panel down the window. The panel now draws on a screen of its own, from the top, and clears once when the size changes.

### Long runs
- Fixed: every take leaked a timer handle and a little memory on Windows (the decoder threads' SDL state was never freed). A list of one short clip looping all day lost about two handles a second. Measured with `tools/check_mini_soak.py`.

### Sources
- New: a **MIDI File** cue can play Deckboy's own synth. Its **port** row steps through the MIDI ports, then **DECKBOY SYNTH**: the file's notes play every synth on air (the chip synth or a hosted instrument live on another playlist, and any video synth), as the play row does. The chip plays one note at a time; an instrument plays chords. Stop, a scrub back or a loop lets go of the file's own notes, not the ones you play. Companion: `MIDIFILE PORT SYNTH`, and `CHIP ADD [NES|FDS]` adds a chip synth cue.
- Fixed: after you removed a playlist (or undid that), a MIDI File cue playing on a later playlist could send a burst of its notes at once or skip some, and STOP could silence the wrong port.
- New source: **Voice**. SOURCE > MADE BY DECKBOY > **Voice (typed text, spoken)** adds a cue that says typed text with the vocal-tract voice of the lesson characters. Pick one of the sixteen characters or CUSTOM (pitch, throat size, breath), and WORDS or SOUNDS (the character's own noises instead of the words). Its display can be **TRACT**: the vocal tract itself (throat, tongue, lips and nose), moving with the speech. It ends by itself when the speech does; with LOOP on it says the line again and again ("shoo be doo wop"), and a repeat count (3x) works too. A new line is made in the background and kept, so a retake starts at once. Companion: `VOICE SAY <text>`, `VOICE CHARACTER <name>|CUSTOM`, `VOICE MODE WORDS|SOUNDS`, `VOICE PITCH|SIZE|BREATH`, `VOICE STATUS`.
- Fixed: a Sting cue's pitch, length, sweep and body were never saved with the show, so every Sting came back as the default one. They are saved now; a Sting saved before keeps the defaults.
- Fixed: a Sting cue set to LOOP struck once, and then the cue went round in silence. Each pass strikes again now.
- New source: **Shader**. SOURCE > MADE BY DECKBOY > **Shader (.fs)...** runs an ISF shader (the `.fs` format of isf.video) on the graphics card. The shader's own inputs become the cue's controls: a float is a number row with the **~** oscillator, a colour opens the colour picker, a bool is a switch, a long is a choice, a point is two numbers. Buttons: LOAD .FS, SHADER FOLDER, EDIT. Deckboy ships seven of its own (plasma, lava lamp, starfield, scanline sunset, pixel rain, dream machine, circuit bend) and lists the ones in your shader folder. Companion: `SHADER [STATUS]`, `SHADER LOAD <path>` (from the Deckboy computer only, as it reads a file at the path it is given), `SHADER SET <input> <value...>`, `SHADER LFO <input> ...`.
- Shaders are compiled when first used, with glslang (GLSL to SPIR-V) and SPIRV-Cross (SPIR-V to HLSL for Direct3D 11 and MSL for Metal; Vulkan takes SPIR-V). Both are fetched at build time (`DECKBOY_ISF`, on by default). One pass and no image inputs for now: other shaders are refused with the reason shown on the cue, with the line of a compile error. Direct3D 12 outputs cannot run shaders yet. Tested on Direct3D 11; the Metal and Vulkan versions are written but not yet run.
- New source: **Lumia**. Laser light through moving water, a prism and a tube of mirrors, like the light-art machines of the 1960s and 70s. Controls in four groups: water (flow, water, ripple size, second jet), prism (lasers, prism, split, focus, shimmer), mirrors (tube, mandala or none; 0 to 12 mirrors, panel angle, top / bottom, spin) and light (lens, glow, brightness, trail). Every number has an LFO, and it can listen to the programme sound. Add it from SOURCE > MADE BY DECKBOY. Companion: `LUMIA`.
- Lumia is made on the graphics card when every output can draw it there. Tested on Direct3D 11, Direct3D 12 and Vulkan; the Metal (macOS) version is written but not yet run. Only the small trace of light is worked out on the CPU, so a 4K output costs about what a 1080p one does: 1080p 12 ms and 4K 18 ms a frame at most, from 16 ms and 31 ms. A grade, a key or effects on the cue keep it on the CPU, as before. `DECKBOY_CPU_SOURCES=1` keeps every source on the CPU.

### Effects
- New: three ~ shapes follow one band of the sound each: **audio-low** (up to 250 Hz: the kick, the bass), **audio-mid** (250 Hz to 4 kHz: voices, the snare) and **audio-high** (above 4 kHz: hi-hats, cymbals). Each band is measured against its own loudest moment of the last few seconds, so a quiet hi-hat moves its control as far as a loud kick moves its own.
- New: every audio ~ (audio, audio-low, -mid, -high and audio-pitch) can listen to a live input. Its middle cell steps through **auto** (the live input while Settings > AUDIO INPUT has one open, otherwise the playlist, as before), **playlist** and **live input**. With no input open in Settings, Deckboy opens one to listen only: nothing it hears goes to the speakers, a stream or a recording. Companion: `FX LFO <n> <A-G> listen auto|playlist|input`; STATUS JSON reports `audioHeard`.
- Fixed: `FX LFO` refused `phase`, `sync` and `beats`, which HELP and the Companion module offered.
- Fixed: DATAMOSH smeared some of a clip's hard cuts and not others (6 of the 11 in the Datamosh lesson's clip). Every hard cut smears now.
- Fixed: with ffmpeg 9, DATAMOSH never finished making its moshable copy, so turning it on did nothing and the Datamosh lesson stopped at its MOSH step.
- DATAMOSH deinterlaces an interlaced clip in its moshable copy, so the smear does not comb.
- Fixed: Render to file drew a cue with DATAMOSH on, or set to play in reverse or bounce, as the plain file played forwards. It draws what the deck plays now, and says to wait while that copy is still being made.
- New effect: **Stereogram**. It turns any cue into a random-dot stereogram that shows the picture in 3D when you look through the screen. Bright parts come forward. A video or a camera becomes moving 3D; a Text cue becomes a hidden message. Controls: depth, repeat width, colour and dots move, each with an LFO. It runs on the graphics card, so a 4K video with it stays at 60 fps; without a graphics card that can run it, it costs about 1.2 ms a 1080p frame and 4 ms at 4K on the processor.
- Melt: a new material, **liquid**, and the one a new Melt starts on: the picture turns to glossy molten plastic that sags in rounded lumps, bends through them like thick glass, and catches white highlights and oil-slick rainbow colour, while anything that moves leaves melting ghosts. Controls in liquid: flow, lumps, refraction, reform and gloss.
- New effect: **Melt**. The picture holds and drips run out of it: a few channels run, the material pinches into thin necks with glossy heads, and drips run in surges. Controls: drip, drips, pinch, set (how fast drips harden away) and sheen, each with an LFO, and two choices: direction (down, up, sideways) and material (bright: bright things drip over the dark, as text and logos do; whole picture: everything is wax).
- New effect: **Tape**. VHS from its causes: tape age (dropouts, colour fizz), head wear (softness, streaky noise), tracking (a rolling noise band), deck age (wobble, the bend at the top of the frame, hum bars), colour drift (colour smeared, late, drifting in hue) and copies (generation loss), each with an LFO, plus tape speed (SP, LP, EP) and interference (phone, dimmer, radio). The same tape plays the same way twice.
- New effect: **Circuit Bend**, after a circuit-bent video enhancer. Bands (brightness as a few loud false colours), drift (the colours turn over time), bleed (colour floods past edges in blocks), ringing (fine stripes after every edge) and tears (lines slip sideways), each with an LFO. It runs on the graphics card too (Direct3D 11 and 12, Vulkan, Metal), matching the processor's picture to within one level.
- New shipped shader **deckboy_circuit_bend**: the same bend as a source, on a picture of its own (colour bars, a ramp, drifting blobs or noise).
- Melt and Tape run on the graphics card (Direct3D 11 and 12, Vulkan, Metal). A 4K video with either holds 60 fps and stays zero-copy; on the processor they took 64 ms and 30 ms a 4K frame. Tape on the processor (a computer without a graphics card, or a stack with an effect the card cannot run) now takes 8 ms a 4K frame: from 2560 wide it runs at half size and is drawn back up.
- Effects can have **choices**: a setting from a list, shown as a dropdown row. Companion: `FX CHOICE <n> <A|B> <name>`.
- **Chladni** has three styles. **Original** is the effect as before. **Sand** is real sand: each grain keeps the colour of the picture where it started, runs to the still lines and shakes where the plate moves. Change the note and the sand pours into the new figure. A grain slider sets the grain size from 1 to 16 pixels, so the sand can be fine or blocky. **Fluid** puts the picture under water on the plate: waves ring in the plate's figure, bend the picture and focus the light. Settle sets how long the old waves last after the note changes.
- Effects can have up to six controls. Each one has its own LFO, and Companion's FX PARAM accepts A to F (FX LFO accepts A to G, where E is the amount).
- An effect that was bypassed kept its LFOs only until the show was saved. It keeps them now.

### Importing slides and files
- Slides imported on Windows were one pixel short at some sizes: a 16:9 PowerPoint deck imported at 1920 wide came in at 1919x1079, and the output stretched every slide to fit, which softened fine lines and text. Pages now come in at the exact size. Measured on a 109-slide test-pattern deck: the average difference from an ideal render fell from 4.5 to 0.6 (of 255), and on the worst slide from 80.6 to 2.4.
- On Windows, a file whose name uses characters outside the system's language (for example Japanese on an English Windows) would not import, as media or as slides. Deckboy now handles file names in any script.
- A PowerPoint file that needs a password to open used to wait three minutes and then blame Protected View. Deckboy now says at once that it needs a password, and how to remove it or export a PDF.
- Keynote files on Windows and Linux: Deckboy tries LibreOffice when it is installed (it reads Keynote files up to about 2013). Otherwise, or when that fails, it says why: Apple keeps the Keynote format secret on purpose, a malicious lock-in tactic. And it gives the best route: open the file in Keynote on iCloud.com (free, in any browser), download a PDF, and import that. Before, it failed with no reason.
- An empty file says it is empty, and a damaged PDF says it may be damaged, instead of an error code alone.

### Desk monitor
- The monitor shows the whole composited output while that output is off: every playlist, layer, Lower Third and effect, as the output would draw it. Before, an output that was off left the monitor showing only the selected playlist, so in a lesson you could not see the picture you were building. It is drawn on the graphics card at no more than 1280x720 and sent nowhere.
- Faster: with a 1080p clip and two effects on the desk, the desk's update went from 10.5 ms to 1.3 ms (95th percentile) and Deckboy's CPU from 276% to 38% of one core. Two playlists cost a little more than before (13% to 23%), because both are now drawn.

### Live captions
- Quicker: words now show about a second after they are said (1.1-1.4 s), down from 2.1-2.5 s, and the first words of a sentence in 1.5 s instead of 3. The engine starts its next pass as soon as it can, instead of waiting a fixed second after each one; it still rests at least 40% of the time, so a show's CPU is safe. Measured with the base English model, the engine on 8 threads of a 32-thread PC; a slower computer waits longer, in proportion to its passes.

### Scopes
- Added a **SPECTROGRAM** to the SOUND scopes: frequency up the side (log scale, 25 Hz to 20 kHz),
  the last 8 seconds across with the newest on the right, and level as colour from -96 dBFS to 0.
  It is a 4096-point FFT with a Hann window, 47 columns a second. The **SPECTROGRAM** button in
  the SPECTRUM panel's title row switches to it (it takes the whole column, and **SPECTRUM** takes
  you back; the loudness meter keeps running). The analysis runs only while that view is up.
  `SCOPES SOUND SPECTROGRAM [ON|OFF]` and `SCOPES SOUND SPECTRUM` pick the view, and
  `SCOPES SOUND` now reports `spectro=<Hz>/<dB>` for the loudest row of the newest column.
- Added `tools/make_spectrogram_picture.py`: it writes a WAV whose spectrogram draws a picture of
  your own (a PNG, or a word). Import it and open the panel to see it.
- The picture scopes can go on an output. Set an output's **Shows** to **SCOPES** and it draws the waveform, parade, vectorscope, diamond and histogram full screen, for a colourist or a camera shader on a display of their own. The scopes run while it is on, whatever the desk's monitor shows. Companion: `VIDEO OUTPUT ADD SCOPES` and `VIDEO OUTPUT TYPE SCOPES`.
- Scopes over NDI: turn NDI on for a SCOPES output, and any NDI monitor on the network shows the scopes. A stream, a recording or the Web Monitor can carry them too, with the SCOPES output as its Source.
- A multiview window can show the scopes, on the desk's MULTI monitor and on any output that shows the multiview. Choose **the picture scopes** in the window's menu. Companion: `MULTIVIEW WINDOW <n> SCOPES`.

### Outputs and lessons
- Video Outputs: the output picker is a list of the outputs by name. Before, each click moved to the next output. ADD OUTPUT is now beside the picker.
- After you removed an output, the outputs after it kept their old numbers ("Output 3", "Output 4") while the playlist tag, the routing chips and Companion called them 1 and 2. An output with its default name now takes its new number. A name you chose does not change.
- **Fireside** is a room now. The fireplace stands on a wooden floor with a stone hearth in front of it (it used to float half way up a brick wall). Logs burn in it with taller flames. The mantel has candles and a clock (its hands show how long the cue has run), and a painting hangs above it. A rug, an armchair and a log basket stand on the floor, and the firelight flickers over all of it. Intensity, sparks and the window views work as before.
- In a lesson, an open menu no longer goes under the lesson card. The card moves beside the menu. Before, in Coach Marv's lesson, the card covered SOURCE's Video Synth row.

### Performance: effects on the graphics card
- 25 picture effects now run on the GPU: invert, posterise, solarise, levels, curves, strobe, scanlines, threshold, colour, colour replace, vignette, grain, channel offset, mirror, luma key, edges, polar warp, luma displace, lightspeed, ripple, kaleidoscope, mosaic, blur, glow and sharpen.
- A layer's stack runs on the GPU when every effect in it has a GPU version and the output runs on Direct3D 11, Direct3D 12, Metal or Vulkan. Any other stack, renderer or GPU fault uses the CPU, as before. The CPU result is the reference: the GPU result matches it (mean difference 0.00 of 255).
- On Windows (Direct3D 11), a cue with GPU effects stays zero-copy: the decoded video does not come back to the CPU. This includes 10-bit SDR video.
- A layer's effects now run at the size the layer is drawn. A 4K clip in a quarter-size picture-in-picture costs about a sixteenth of what it did.
- Measured on a 4K output (RTX 4070 Laptop): a 4K base with four mixed-format layers, two effects on each layer, eight on the base and LFOs on all of them, holds 60 fps. Fifteen mixed-format layers with two effects each: 106 ms -> 53 ms a frame (the rest is the CPU decoding a dozen software codecs). Eight effects on the 4K base: 130 ms -> 8 ms a frame.
- `DECKBOY_CPU_EFFECTS=1` keeps every effect on the CPU.
- Known limit: Metal (macOS) is not yet tested on a Mac. If its shaders do not build, the effects run on the CPU.

### Transitions
- Fixed: the Portal, Shatter, Clouds and Ghastly transitions dropped frames at 4K. They now hold 60 fps, like a crossfade. At 4K the outgoing picture took 46-55 ms a frame and now takes 3.4-5.8 ms. They now draw on the GPU; the picture is the same.
- An outgoing cue's effects stay on through the transition, on the GPU too.
- `DECKBOY_CPU_TRANSITIONS=1` keeps these four transitions on the CPU.

### Outputs
- Turning an output on, or moving it to another screen, no longer changes the video size. With a fixed size (`VIDEO 1920X1080`) it used to switch the whole show to the screen's own size ("auto native"), which changed the size of every output, recording and stream in the middle of a show. The fixed-size picture is now shown scaled to the screen.

### Recording
- Fixed: recording a 4K output made about a third of the output's frames late. A recording that copies an output now takes that output's finished picture instead of drawing the whole show a second time. At 4K the output stays at 60 fps while it records.
- This applies when neither the recording nor the output it copies adds anything of its own (time overlay, opacity, matte, overlay, live captions or key+fill), and the recording sends nowhere else. Otherwise the recording draws its own picture, as before. `DECKBOY_RECORD_OWN_COMPOSITE=1` always draws its own.
- Fixed: turning a window output off and on during a recording, while the show had a fixed video size, made the recording fall further behind every second, and RECORD OFF then stopped responding. A take now keeps the size it started at; a picture that changes shape is letterboxed into it.

### Colour and key
- Fixed: colour controls (brightness, contrast, saturation, hue) on a 4K cue dropped the output to about 9 fps. A 4K frame took 114 ms and now takes 17 ms.
- Fixed: the chroma key on a 4K cue dropped the output below 30 fps (42 ms a frame, now 17 ms).
- The picture is exactly the same as before.

### Desk
- Fixed: the desk and the outputs held for up to 60 ms at a TAKE, most on the first TAKE of a video.
- Fixed: opening the scopes held the desk for about 50 ms the first time.
- Fixed: the first RECORD held the desk while it looked for hardware encoders.
- Fixed: adding an effect to a playing cue held the frame for about 30 ms.

### Slide import
- The import card has a CANCEL button (Esc works too). It stops the import and drops what was made.
- The card shows the step it is on and how long it has run.
- A OneDrive "online only" deck is downloaded first, with its progress on the card. If OneDrive cannot download it, the import says so at once.
- Fixed: a PowerPoint deck import waited a minute and failed when OneDrive was not running.
- Fixed: importing a deck closed a PowerPoint window you already had open.

### Masks
- The inspector's MASK section has two new rows: **remove** takes the mask off the cue (it stays in the show), and **delete** removes it from the show and from every cue that uses it. Undo brings a deleted mask back.
- Fixed: undo skipped an edit made right after another edit when neither changed the number of cues, such as a deleted mask or a changed fade.

### Linux
- The GPU effects and the GPU scopes now run on Vulkan.

### Interface translations
- About 17,000 more translated lines across the full languages. Full languages are now about 81% complete.
- Typed command words (CLICK, SLICE, DRAW, ON/OFF/TOGGLE and others) stay in English in every language, because you type them.

### Remote protocol and diagnostics
- STATUS JSON reports each playlist's effect cost per frame as `fxMs`.
- `DECKBOY_FX_FULL_SIZE=1` runs layer effects at the decoded size, as before.

### Creatures
- Seven new creatures that react to each other and to you: starlings that fly as one flock and scatter from the mouse pointer, a school of koi, a snake whose body follows its head, an octopus that jets away from the pointer, an owl that turns its head to watch the pointer, bats that roost until the pointer comes near, and ants that walk in a line.
- A cat and a mouse on the same theme now play: the cat wakes, creeps up, pounces, and misses. The mouse also runs from the pointer.
- Fourteen of the new themes have them: Dusk Rose and Glacier (starlings), Matcha and Cherry Blossom (koi), Desert Dusk (snake), Deep Sea (octopus), Forest Night (owl), Darkroom, Highway at Night and Ultraviolet (bats), Sandstone and Terracotta (ants), Coffee Shop and Neon Noir (cat and mouse).
- As before, creatures only live in empty space, never over a control, and leave while an output is live.

### Splash
- The new Dr. Pixel and Prof. Video splash panels are now drawn with smooth scaling instead of nearest-neighbour scaling, which made uneven blocks on large screens.

### Lessons
- In the Datamosh lesson, Caroline Polkadot sings STAIRLIFT's song with the music video while it plays, in time with it: the lyrics with EXPERIMENTAL: WORDS, her own syllables with SOUNDS, the tune on her chip voice with CHIP, and nothing with OFF. She follows the video through a pause, a seek and a retake. Companion: `LESSONS SONG` says whether she is singing.
- New lesson: **Datamosh**, with STAIRLIFT's music video and Caroline Polkadot. What makes a clip mosh well (hard cuts, a busy picture before each one, big steady motion after it), the effect, and the wait for the moshable copy. The clip is NASA launches, balloons and drop tests and a roller coaster ride, cut on the bars of the Deckboy theme. Credits: `data/lessons/CREDITS.md`.
- The Sound lesson plays a song of its own, "Around the Mix" by the robot DJs, instead of a test tone, so you can hear the delay and the reverb on music. Made with Deckboy's own synth and voice. A Sound lesson left half way in 0.99.427 starts again with the song.

### Lesson voices
- New: the **Experimental voice**. A simulated vocal tract reads the lesson characters' lines aloud, each with their own pitch, mouth size and breath, in any language; or, as **EXPERIMENTAL: SOUNDS**, each character says their own sounds instead of the words ("rada rada rada", "gopiki kupiki gulikiki"). The **VOICE** button on every lesson card steps CHIP, EXPERIMENTAL: WORDS, EXPERIMENTAL: SOUNDS, OFF; also **Lesson voices** in MENU and `LESSONS VOICE CHIP|WORDS|SOUNDS|OFF`. The mouths move with the voice. Based on Pink Trombone's model (MIT licence).
- The guests in the lessons now have voices of their own, in the same little Game Boy synth as Dr. Pixel and Prof. Video: the lighthouse keeper low and slow, the coach gruff, the chef bouncing between octaves. A guest waits for the teacher to finish, and stage directions like *raises an eyebrow* are not spoken.
- The robot DJs speak in chopped, synthy syllables on the Game Boy's wave channel, which the synth now has: a high voice and a low one.

### Transitions
- Fixed: the Ghastly, Shatter and Clouds transitions dropped frames on a 60 Hz output, most at 4K. A 4K Shatter took 26 ms a frame and now takes 4-7 ms; Ghastly took 18-22 ms and now takes 8-10 ms. The pictures are exactly the same.
- Fixed: with no output on, the program monitor showed a cut where the transition should be. It now shows the transition the output would draw. This also made transitions look broken in the Transitions lesson, which runs with the output off.
- STATUS reports the transition the output draws, as `outgoing=<style>@<percent>` per playlist.

### Companion module 1.0.10
- New actions: a video cue's direction (forward, reverse or bounce); DATAMOSH on the selected cue; Ableton Link (join, leave or toggle); VJ quantise to the next beat or the next 1, 2 or 4 bars; Shader (load a `.fs` file, set an input, give an input an LFO); Lumia (set any control, give a control an LFO); Voice (say a text, the character, WORDS or SOUNDS, pitch, size and breath); live captions (on or off, what they listen to, which outputs show them, lines and size, make captions for a cue) and subtitles on the live cue; the phone's PAD (set, let go, HOLD or LATCH, what it moves); Render to file (open, close, cancel); edge blend for a row of projectors.
- Multiview windows can show the Scopes.
- The effect LFO actions can set what an audio shape listens to (auto, playlist or input), and their phase, sync and beats settings work now.
- Shader's load action works only when Companion runs on the Deckboy computer: Deckboy does not read a file path from another computer.

### Languages
- About 75 more interface strings are translated in every language: the About page, the tracker, the encoder's format list, the timecode, ATEM, NDI and tally rows, the keyboard help, and the playlist's drag hint.
- The About page's label column now fits the longest label in the language on screen. Long labels were cut short.
- Text the desk builds while it runs is now translated: "Deck 2", "1 of 2", "Bitrate: 6000 kbps", "Deck 1  to Out 1", the watch folder line, "added ..." toasts, and the lesson lines that name your screens. Names, paths, codecs and numbers stay as they are.
- The lesson line about a second screen names the MENU and OUTPUT buttons the way the buttons read in your language.
- Fixed: the "It ate the desk" joke said "You have Two screens" with a capital T.
- MENU and the VOLUME label are now translated in every language. The lessons that say "MENU" use the same word as the button.
- Hawaiian (ʻŌlelo Hawaiʻi) is now a full translation: the whole desk and every lesson. No speaker has reviewed it yet.

## 2026-11-07 - v0.99.427 (lessons that point everywhere, Esc that closes the right thing, 40 new themes)

### Lessons
- Fixed: in the Presets lesson, Esc closed the lesson instead of the DASH. Esc now closes whatever is open first (DASH, settings, a menu); only an Esc that nothing else wants leaves a lesson.
- Fixed: thirteen lesson steps pointed at nothing, so there was no ring to show where to click. MENU and DASH steps lost their pointer; a cue in a playlist that was not on screen had none (the pointer now goes to its tab first); the scopes steps lost theirs while a scope was shown large; and edge blend could not be found when the settings page was scrolled below it.

### Playlists
- A second playlist now appears beside the first as soon as you add it, when the window has room. Before, it hid behind a tab until you dragged the playlist column wider. If you drag the column narrower again, it stays the way you set it.

### Themes
- 40 new themes, from Amber CRT and Teletext to Risograph, Deep Sea and Synthwave. Every one passes the same readability check as the old ones: no label is hard to read, and a warning never looks like an ordinary message.

### Dashboard
- The DASH has a CLOSE button. Before, it closed only with Esc, Ctrl+D or a click outside it.

## 2026-11-07 - v0.99.426 (forty layer blend modes; Cherokee and Hawaiian; translations finished)

### Layer blend modes
- Fixed: blend modes did not reach an output. Add, multiply and every other mode looked like dissolve on the output, and the BLEND button changed only the mix monitor.
- Each layer on an output now has its own blend mode. It applies all the time, with or without the crossfader.
- 40 modes, in nine groups: mix, lighten, darken, contrast, compare, colour, key, channel and wacky. New are overlay, soft light, hard light, vivid light, linear light, pin light, hard mix, difference, exclusion, divide, dodge, burn, linear burn, average, hue, saturation, colour, luminosity, two luma keys, stencil, three channel swaps, and six experimental modes: xor, wraparound, solarise, hue-spin, thermal and crush.
- To choose a mode, click the output tag at the top of the layer's playlist, then **blend: ...**. The picker stays open, so you can try modes on the live output. Over the network: `VIDEO OUTPUT LAYERBLEND <mode>|NEXT|LIST`.
- The BLEND button in VJ mode now sets the blend of the layer that the crossfader brings in.
- Fixed: on SDL's software renderer every blend mode looked like dissolve. Fixed: screen, lighten, multiply and darken ignored the fader on Direct3D.
- Known limit: most modes are done on the processor. On an HDR output they clip highlights to SDR white.

### Interface translations
- The cue inspector and the rest of the desk are now translated in every language with a full catalogue. Moroccan Tamazight no longer mixes in French, and Kabyle shows French only for long phrases.
- More of the interface is translated in Sorani, Kurmanji, Scottish Gaelic, Zulu, Lao, Papiamento, Scots, Lumeni and Kabyle.
- Fixed: the pattern row in the inspector cut off a long word for "pattern".
- More of the interface is translated in Klingon and Sindarin, using only words from their published vocabularies. Terms with no such word stay in English.
- New: Cherokee (ᏣᎳᎩ) and Hawaiian (ʻŌlelo Hawaiʻi). Both are a start: everyday words only, and the rest of the desk stays in English until a speaker can help. Deckboy now includes a Cherokee syllabary font, so it draws on a Mac and on Linux too.
- No native speaker has reviewed these translations yet.

### Lessons
- Fixed: in three lessons (Patterns, synths and Draw; Words on screen; Two playlists and TAKE ALL), a cue added after the + went into playlist 1, and the lesson carried on as if it were in playlist 2. A new step now asks you to click the Deck 2 tab first, and the next step waits until the cue is in Deck 2.

### Companion module 1.0.10
- New actions: multiview on or off, its layout and what each window shows; Motion on or off; put a mask on or take it off, invert it, set its opacity; turn a slice on or off; open or close the Screens window; Draw undo, clear and how it plays; add a ready-made MIDI map; open the lessons; start Bug Swat.
- New presets for the multiview and Motion.

## 2026-11-06 - v0.99.425 (a MIDI map for any controller; masks; slices and the Screens window; Draw; Motion; seventeen lessons; Vietnamese, Lao and Papiamento)

### MIDI map

- Run any Deckboy command from any MIDI controller or OSC message. Keys, pads, knobs, faders, the pitch wheel, aftertouch and program changes all work.
- To open the map, go to Settings > Audio > MIDI CONTROL > OPEN THE MAP. To connect a control, press LEARN, then move the control. You can see the value of each row change live.
- A command can act on the desk, the selected cue, the cue on air in a playlist, or one named cue. A command that acts on a cue does not change your selection.
- A control can act as a knob with an exact centre, an endless encoder, a 14-bit fader, a press, a press and hold, a press and release, or a range of keys that plays the synth.
- Pickup stops a value from jumping: a knob has no effect until it reaches the current value.
- You have two maps at the same time: one on this computer, and one saved in the show.
- The ready-made maps are for the KORG nanoKONTROL2, Novation Launch Control XL, AKAI APC mini mk2 and AKAI APC40 mkII. When you add one, it turns off any built-in row that uses the same control.
- The lights on the controller follow the show. Pads show the cues on air, blackout and loops. Knob rings show values. Only the controller that a row came from lights up.
- The old fixed controls are now ordinary rows that you can change: MIDI notes take cues, CC 7 sets the master volume, and CC 20 sets the speed of the selected clip.
- Changed: normal speed on CC 20 is now at the centre of the knob. It was one third of the way up.
- The MIDI and OSC monitor now shows which row matched and what the command acted on. If nothing happened, it shows why.
- The video synth now plays from a keyboard. The pitch of a key sets the size of the pattern. Its velocity sets the amount of feedback.
- The **~** oscillator on any control can now follow a key's pitch, a key's velocity, any CC or aftertouch.
- **Chladni listens:** turn on one switch, and the Chladni figure follows the pitch of the playlist's sound. The new **audio-pitch** oscillator shape lets any control do the same.
- Fixed: on Windows, every non-English character in `STATUS JSON` and in the monitor's JSON was garbled.

### Masks

- A mask cuts the picture to a shape. You can put a mask on one cue, on one playlist on an output, or on a whole output. A mask on an output makes the cut area black, or transparent if the output sends a key signal.
- Start from one of eight shapes: circle, ellipse, heart, star, rectangle, rounded rectangle, triangle or hexagon. Or draw your own shape with the pen. Shapes can add to each other or cut from each other.
- Each show keeps a library of masks. You can use one mask in several places. When you change it, all those places change.
- The new MASK section in the inspector sets invert, soft edge (feather), grow, opacity, position, scale and rotation. You can type each value, drag it, or move it with a **~** oscillator.
- To edit the shape, press MASK beside WARP. The points show on the programme monitor. Drag a point or a handle. Click the outline to add a point. Alt-click a point or press Delete to remove it. Press P to draw with the pen.
- To put a mask on an output with no cue selected, go to Settings > Video Outputs > Matte & Overlay and use the **Output mask** row. The matte row can also use a mask.
- Export a mask as a greyscale PNG or as an SVG file.
- Import an SVG file with **import an SVG...** in the mask list. Deckboy reads paths, rectangles, circles, ellipses and polygons. A mask that you exported comes back the same.

### Slices and the Screens window

- A slice sends one part of the picture to one place on an output. Use slices for LED walls and for screens of unusual shapes. An output can have up to 16 slices.
- Each slice can show the programme or one playlist. You can crop, place, turn, flip and fade it, soften its edges, add a mask, pull its corners, or bend it with a mesh. A **~** oscillator can move its position, turn and opacity.
- To open the **Screens** window, go to Settings > Video Outputs > Geometry > SLICES. It shows which part of the picture each slice takes and where the slice goes. Drag both into place.
- The **MULTIVIEW** tab sets up the multiview: click a window, then click what it shows.
- The **LED MAP** tab numbers the LED tiles of the output. It can make one slice for each row, column or tile. Use this to correct a strip that is cabled out of order.

### Draw

- The new **Draw** source is at SOURCE > MADE BY DECKBOY. Draw on the programme monitor with a mouse or a pen. Areas with no ink are transparent, so a drawing can sit on a layer above the picture.
- The tools are brush, eraser, line, box, oval and fill. Use one of eight colours or type any colour. A **~** oscillator can move the size and the opacity.
- You can make flipbook frames, and see the frame before as a guide (onion skin). Or use **replay**, which redraws the picture stroke by stroke, then holds it.
- **Save still** adds the frame as a PNG with transparency. **Save animation** adds it as a ProRes 4444 video with transparency.
- Fixed: video with an alpha channel (ProRes 4444, QuickTime Animation and others) now plays with its transparency. It played as solid before.

### Motion

- A camera can now control Deckboy. Movement in front of it changes any control that has a **~** oscillator. The new shapes **motion**, **motion-x** and **motion-y** follow how much is moving and where.
- To set it up, go to Settings > Audio > MOTION CONTROL. It can read its own camera or the picture of a playlist. An amber MOTION chip shows while it is on.
- Octopus mode: draw up to eight zones on the camera picture. Each zone can drive a different control.
- The level and the sine frequency of a tone cue now take a **~** oscillator, so you can play a tone with your hand, like a theremin.
- **Bug Swat** is a game of five rounds that teaches Motion. Find PLAY BUG SWAT at the bottom of MOTION CONTROL. Each round asks you to set one control. SHOW ME sets it for you. The game uses a practice show and gives your show back unchanged.

### Multiview

- Each multiview window now has a **...** menu. An empty window says **+ CHOOSE WHAT IT SHOWS**. Before, you could only right-click.
- A window can now show one output, the next cue with its still, or the time of day, in addition to the programme and the playlists.
- There are four layouts: an even grid, one big window with the others beside it, one big window on top, and two big windows on top. The monitor on the desk and a multiview output use the same layout.
- A red border shows a window that is on air. A green border shows the next cue.

### Learn the basics, part two

- When LEARN THE BASICS ends, a **lesson list** opens. You can also open it at MENU > LESSONS. Follow Dr. Pixel to learn how to run a show, or Prof. Video to learn about the signal.
- There are seventeen lessons. Dr. Pixel teaches two playlists and TAKE ALL, GO from anywhere, words on screen, keeping time, presets, the multiview, what to do when it goes wrong, and taking a show on the road.
- Prof. Video teaches effects, oscillators and colour; patterns, synths and Draw; masks; warp, blend and slices; transitions; reading the scopes; sound; sending video out of the building; and Bug Swat.
- Each lesson runs in its own practice show. Most have a guest. A lesson shows DONE when you finish it.

### Languages

- New languages: Vietnamese, Lao and Papiamento (Aruba). The picker marks Lao and Papiamento as not yet reviewed.
- Deckboy now includes a Lao font, so Lao shows on every computer, Linux included.
- Both parts of the tutorial are now in every language that Deckboy offers.

### Other changes

- **Motion trails** is a new picture effect. Parts of the picture that move are drawn fresh. Parts that are still hold. A moving object leaves a trail of light or dark, or melts in blocks.
- **Panel Map:** you can now type the exact width and height of an LED tile in pixels, and change them one pixel at a time. They used to change in steps of 16, so most real tile sizes were not possible.
- **Panel Map** also has an animated version. Turn on the pattern's motion switch. A slow colour wave crosses the wall and each tile lights in turn, so a tile that is cabled out of order shows as a jump in the light.
- **Inspector:** sections now start closed, except the section that belongs to the cue (TONE on a tone, PLAYBACK on a clip). A section that you open or close stays that way until you quit.
- **Settings:** the Mascot setting is now **Splash**, ON or OFF. OFF goes straight to the desk when Deckboy starts.
- Beast mode added.
- Fixed: in Video Outputs, the AOI **CENTRE** button changed the Miami cursor and did not centre the area, and the AOI size picker changed the hover tips.
- The "missing frames" warning now appears less often. It does not appear in the first three seconds after an output opens. After the first warning, it appears again only when the number of missed frames doubles. The badge on the output still shows every missed frame.

### New network commands

- `MIDIMAP`, and `MIDIIN` now takes channels, the pitch wheel, aftertouch, program changes and OSC.
- `MASK`, `SLICE`, `SCREENS`, `DRAW`, `MOTION`, `BUGSWAT` and `LESSONS`.
- `TONECUE LFO`, and an oscillator's `ZONE` selects the Motion zone that it follows.
- `MULTIVIEW WINDOW <n> OUTPUT<n>|NEXT|CLOCK` and `MULTIVIEW LAYOUT GRID|BIG|BIGTOP|TWOTOP`.
- The manual has the details.

## 2026-11-01 - v0.99.424 (smooth playback at any frame rate, on a Mac too; seamless loops; recordings that keep up; scopes on the graphics card)

0.99.424 was first published on 31 October and withdrawn within the hour: its new frame scheduler could restart itself on a small timing wobble and repeat or skip frames again. This is 0.99.424 re-released with that fixed, and with the further fixes below, found and measured since. If you downloaded it before, download it again.

### The stage timer's look, where you can find it
- Backdrop and logo now sit at the top of the timer's settings, not twenty rows down. The backdrop has four presets (none, black, key green, key blue) and a colour chip that opens the colour picker, for an exact key colour, typed or picked from the screen.
- The inspector's preview shows the timer as it renders, logo, backdrop and digits, instead of "no still preview". Transparent shows as a checkerboard.
- The logo row shows a thumbnail, CHANGE and an X to remove it, and a logo size row.
- The font row opens a list of the fonts on this computer, each drawing the clock in its own face, instead of a file dialog. Type to search it; Deckboy's own face is first, and a font file that is not installed is still at the end (End jumps there). Page Up, Page Down, Home and End now work in every dropdown.

### A colour to key out, on every overlay cue
- Text, Lower Third and image cues have the timer's backdrop row: none, black, key green, key blue, and a colour chip for any colour. The colour fills the layer behind the cue on every output, recording and stream, and fades with it. Transparent stays the default, so existing shows look exactly as they did.
- `BACKDROP [transparent | #rrggbb | name]` sets it over the network, on the selected text, Lower Third, image or timer cue.

### Lower Third, everywhere
- The app, the starter-pack demos and the manual now say "Lower Third": the SOURCE menu, new cues' names, the DASH button, toasts, tips and network replies. The layers demo's playlist was called "Name strap".

### Scopes cost less
- With the scopes open, Deckboy uses about a fifth less CPU (measured at 1080p and 4K), and the scopes update a little faster. Only the panels on screen are uploaded, and the SOUND panel no longer runs the picture analysis it does not show.

### Scopes on the graphics card: every picture at 4K60 (Windows)
- On Windows the graphics card now measures the scopes, on the output's own frame where it already is. A 4K 60 fps output is measured on every picture: 61 updates a second with under one core busy, where it managed about 21 a second on more than three cores. A 1080p output keeps up at 60 on 0.8 cores. Measured on a 32-thread laptop with an RTX 4070 Laptop GPU.
- The readings are the same as the processor's, bin for bin; a check holds the two side by side on every 8-bit colour. Waveform, parade, vectorscope, diamond, histogram and false colour are all measured this way.
- Still on the processor: the 4:2:2 signal an SDI or ST 2110 output sends, the HDR picture, and macOS and Linux. Their own graphics paths are next.
- `DECKBOY_CPU_SCOPES=1` makes the processor measure instead, to compare.

### Lock to the screen
- A video cue can now play at the screen's own rate when its frame rate is a hair off it: 59.94 fps on a 60 Hz screen, 60 on 59.94, 23.976 on 24 Hz, 29.97 on 60. Turn on **lock to screen** in the cue's PLAYBACK settings, or send `LOCKSCREEN on`. The cue then plays up to 0.2% fast or slow, so its cadence never breaks: at 59.94 on 60 every frame is shown exactly once, where unlocked one frame stays up for two refreshes about every 17 seconds. The sound follows, as on a tape machine: 1.7 cents sharp at 0.1%. Measured on Windows with 59.94 fps on a 60 Hz screen for three minutes: no frame held or dropped. It locks a few seconds after the take. Off by default; a screen more than 0.2% off, or a cue at another speed, plays as before.
- `STATUS` reports, for each playlist, `screen_lock=` (the speed the cue plays at), `screen_lock_state=` (off, waiting, holding, locked or out_of_reach) and `cadence_skips=` and `cadence_holds=`, the frames dropped and held to keep time.

### Fixed
- An output that could not keep up with its screen said nothing. Its rate is now judged against the screen's own refresh, so an output running at 57 on a 60 Hz screen counts every frame it misses instead of looking smooth. The OUTPUT badge above the programme monitor turns to a warning while frames are being missed. Three missed in five seconds tells you which output, how many and at what refresh, once a minute at most. The test card shows "fps of" the screen's rate and the frames missed, and `STATUS` reports `missed=` and `target_hz=` for each output.
- 29 of the 16.7 million 8-bit colours read one luma step low on the waveform and histogram: 17 in BT.709, 12 in BT.2020. Each sat exactly on a step's edge. The 8-bit analysis now works in whole numbers and puts every colour in its exact bin, and is faster for it: a 4K frame on six processor threads takes 23 ms instead of 41.
- A looping video froze its output for about a tenth of a second, five or six frames, every time it went round, on any output that is not Direct3D 11: every Mac and Linux output, and a Windows output set to the GPU renderer. That freeze is gone. Measured on Windows; macOS and Linux share the change but have not yet been measured on a real screen.
- A playing video made an output on the GPU renderer miss 50 to 70 frames a minute at 1080p60 on Windows. In testing it now misses 0 to 15 a minute (the default Direct3D 11 output: 0 to 3). Each frame also costs less on every output that is not Direct3D 11 with hardware decoding: every Mac and Linux output, and on Windows any cue with colour or key effects. The Windows figures are measured; macOS and Linux share the change but have not yet been measured on a real screen.
- Clips whose frame rate does not match the screen now play with an even cadence. 24 fps on a 60 Hz screen is a steady 3:2, 25 fps the regular 2-3 pattern that pair allows, 30 fps holds every frame for two refreshes, 50 fps runs 1-1-1-1-2, and 60 fps on a 59.94 Hz screen drops a single frame about every 17 seconds (none, with the cue locked to the screen: above). Before, a screen at or near the clip's rate could repeat a frame and then skip one, again and again: on an output using the GPU renderer, up to one frame in six never reached the screen while the output itself reported no missed frames. Each clip in a playlist gets its own cadence. The picture stays within a frame of the playback clock, as before.
- A looping clip broke at every loop: the last picture held, the first frames of the next pass were skipped, and the sound dropped out. Loops are now seamless in both picture and sound, including clips trimmed with in and out points, sound-only cues, and clips whose frame rate differs from the screen's. A looping cue also no longer fades out and back in at the loop point.
- Repeats did nothing: a cue set to play three times went round for ever. It now plays that many times, then holds its last frame or moves on, as it would without the loop.
- Recordings made through the GPU renderer came out as one frozen picture, or started with half a second frozen and then fell back to a slower capture. They now record every frame from the start. The GPU renderer is the default on macOS and Linux and an option on Windows; measured on Windows, and macOS and Linux share the change.
- Stopping a recording froze every output for about a third of a second, and so did every automatic roll onto a new file during a long recording. The file is now finished in the background while the outputs carry on, and quitting Deckboy still waits for every recording to be finished.
- On a Mac, an output did not wait for its screen. It presented about 100 times a second on a 60 Hz screen and timed its frames by that, so a 60 fps clip missed about 140 refreshes a minute, and a 60 fps recording caught a new picture only every other frame. Deckboy now waits for each screen's own refresh before it presents. Measured on an M4 MacBook Air: 60 presents a second and no refreshes missed in a minute, on the built-in screen and an external one, and recordings catch 56 new pictures a second of 60 (measured with the Mac's sound card unused). Deckboy Mini waits for the screen the same way.
- On the GPU renderer (the default on a Mac and on Linux, and an option on Windows), handing each video frame to the graphics card now and then held the output for up to 14 ms, sometimes 60: a missed refresh. Frames now reuse their upload buffers, and those holds are gone. Measured on Windows.
- A recording or stream of a cue playing at a tape speed (a fade cue's SPEED, or a cue locked to the screen) dulled its high frequencies and added a faint warble: recorded at 0.1% to 0.2% fast, a 10 kHz tone carried a sideband only 23 dB under it. The recording now gets the same resampling the room hears: that sideband is 56 dB or more under the tone. Measured on Windows.
- A ProRes recording at 60 fps came out as an empty file: the encoder stopped after the first few frames while the take ran on, and the recording reported it was dropping frames. It records every frame now.
- Recording at 4K made the outputs drop frames: handing each frame to the encoder took longer than a frame lasts at 60 fps. It takes about a quarter of that now.
- On a long recording the sound slowly fell out of step with the picture: when the sound card's clock ran fast against the computer's, the sound drifted later and later (about 67 ms an hour on a measured card), and when it ran slow, short gaps of silence appeared once the difference grew past 60 ms. While there is sound, a recording now keeps time by the sound card, so the sound is exactly what was played and stays in step with the picture.
- Recordings had their picture about a tenth of a second behind their sound (three frames at 30 fps), outside the EBU R37 lip-sync window. Picture and sound now line up within a frame.
- The program monitor's DECODE reading no longer flips to WARM each time a looping clip goes round, or when you edit the cue that is playing. It keeps the last rate until the next reading.
- A stage timer's logo was drawn with red and blue swapped.
- Importing a PowerPoint, Keynote or PDF can no longer leave Deckboy on the import card for ever. A converter still busy after three minutes (often PowerPoint waiting on a prompt it cannot show, such as Protected View or sign-in), or a PDF renderer silent for ninety seconds, is stopped, and the toast says what happened and what to try.
- Every slide import now writes its steps to the show log: which file, whether it was converted and by what, and how many pages it rendered, or where it stopped.
- Ctrl+Shift+Space (stop every deck) now works from anywhere in Deckboy: with Settings, the shortcuts sheet, a text field or a menu open, and while an output or the Monitors window has the focus. Before, any of those took the keys first and nothing stopped. It also stops every deck the way the deck's own STOP does, fades included, and stops whatever was waiting to start a deck again: a pre-wait or a continue counting down, a running sequence and the dashboard's tracker. Before, a deck could start again a few seconds after you stopped everything.
- On Windows, drawing the desk could hold up the outputs: the desk waited for Windows to take its last picture before it drew the next one, and an output waiting behind it missed a refresh. The desk no longer waits. Measured on Windows: the longest the desk held up the outputs went from 16 ms to about 1 ms.
- Deckboy now tells you when Windows is showing an output at a different rate from its screen's (see Known issues), once per output, and `STATUS` reports, for each output, `paced_hz=` (the rate its frames are actually shown at) beside `target_hz=` (its screen's), and on Windows `compositor_hz=`, the rate Windows draws the desktop at.

### Companion module 1.0.9
- With a Companion passphrase set in Deckboy, the module never sent the passphrase you entered, so that Deckboy could not be controlled from Companion 5. It now sends it.
- A wrong or missing passphrase no longer makes the connection status flick between OK, Bad config and Connection failure every few seconds. It stays on the passphrase message until you change the connection's settings, and the module stops trying the refused passphrase, so it no longer counts towards Deckboy's limit on wrong attempts.
- The connection turns green only once Deckboy answers.
- The Device field on **Output limiter on / off** and **Output effects: bypass all** takes variables.
- **Run dashboard tile** says in the log why it sent nothing when the tile number is not valid.

### Known issues
- Outputs on the GPU renderer still miss a few screen refreshes a minute (above). macOS and Linux use the same kind of renderer.
- Playback on Linux has not yet been measured on a real screen. On macOS it was measured with the sound card unused, so sound in playback and recordings on a Mac is not yet measured.
- On Windows, an output on a screen whose refresh rate differs from the rate Windows draws the desktop at (usually your main screen's) is shown at the desktop's rate, not its own: beside a 60 Hz main screen, a 59.94 Hz screen drops or repeats a frame about every 15 seconds, and the further apart the two rates, the more often. Deckboy warns you when this is happening. Until it is fixed (it is on the roadmap), run the screens at the same refresh rate. The manual's "Screens at different refresh rates" says how.
- The first recording of a session holds every output for about 70 ms (four frames at 60 fps) as it starts. Later recordings in the session do not.

## 2026-10-30 - v0.99.423 (colour pickers that grab from any window; a tour that fits your screens; step 6 fixed)

### Colour pickers for the effects
- Every effect row that takes a colour now has a colour chip: colour's tint colour, colour replace's from and to, strobe's flash and the edges line. Click it to open a picker beside the inspector.
- PICK FROM SCREEN takes a colour from anywhere on any screen: another app's window, a web page, a logo, or one of Deckboy's own outputs. A magnifier follows the pointer. Click to take a colour, Enter takes the pixel under the pointer, the arrow keys move one pixel, and Esc cancels. On a Mac it is the system's own magnifier (macOS 10.15 and later); on Linux it reads X11 directly, or uses the desktop's picker on Wayland.
- Type a colour as a hex, as R G B, as hue degrees, or by name: the 148 CSS colour names and 214 RAL Classic colours (RAL 3020, 3020 or traffic red).
- Your own colour tables (a brand palette, or Pantone if you hold its values) go in Deckboy's colours folder as CSV, one name and hex a line. The picker names the folder on your machine. Deckboy ships no Pantone values.
- Strobe flashes to any colour and edges draw in any colour. Shows saved before this flash and draw white, exactly as they did.
- Colour and colour replace take the hue of what you pick, so the picture keeps its own shading. A grey has no hue, and the picker says so rather than guessing.
- `FX COLOUR <n> #rrggbb` sets an effect's colour over the network; `FX COLOUR <n> <A-D> #rrggbb` sets a hue from a colour. `FX GET` reports the colour.

### LEARN THE BASICS fits your screens
- With two or more screens, the practice show's picture goes on a screen the desk is not on, and Dr. Pixel names it. It used to open on the desk's own screen and say "One screen, so the output took all of it".
- With mirrored screens, step 1 says how to set them to extend on your system (Win+P on Windows).
- Plug a screen in during the tour and the picture moves onto it. Pull one out or mirror them and Dr. Pixel says so; if the picture lands on the desk's screen at any step, a key or a click gives the desk back, and he says why.

### Fixed
- LEARN THE BASICS no longer sticks on step 6, CROSSFADE TO IT, when the cues are videos: the second clip played, and the tour still asked for TAKE, with SHOW ME no help.
- A tour resumed at step 6 now says to make a cue live first, and only a crossfade to a different cue passes it. Taking the same cue twice used to count, and the first TAKE after resuming was ignored without a word.

### Companion module 1.0.8 (and 1.0.7)
- 1.0.8: a new "Effect colour" action, with Companion's own colour picker. It sets what a strobe flashes to or the edges line, or the colour Colour tints toward or Colour Replace changes from or to. Needs this Deckboy.
- Seek with an empty Seconds field sends nothing. It used to send a bare SEEK, which Deckboy refused.
- "Cue is live" and "Cue is selected" now stay off when the Cue field is blank. Before, a blank field matched any playlist with nothing live, so the button lit.
- Dropdowns no longer turn into expression fields by themselves.
- Buttons are re-checked only when something they show changes. While a cue plays, only the time-remaining warning is re-checked.

## 2026-10-30 - v0.99.422 (named outputs and a patch; fades that ramp speed, like tape, and effect knobs; remove any playlist mid-show; nine basic effects; INSTALL & RESTART that shows it is working)

### Settings
- Fixed: buttons in Settings that did nothing, or did something else, when pressed:
  - **Video Outputs > Streaming**, both cards: START STREAMING did nothing, and the other SRT
    and RTMP buttons changed presenter-view, prompter and other settings instead (one added a
    playlist). Seen from v0.99.349.
  - **Network**: the ATEM switcher's address and input, the **HyperDeck emulation** switch, and
    NMC's port and its send-to or accept-from address did nothing. With conversions queued in
    the encoder, they cancelled, moved or held one instead. Seen from v0.99.335.
  - **Audio > Live captions**: **Show on** OUT 2 to OUT 5 started downloading a speech model
    instead of showing the captions on that output. Seen from v0.99.414.
  - **System > Defaults**: RESET DEFAULTS did nothing. `DEFAULTS RESET` over the network worked.
    Seen from v0.99.414.
- **System > Defaults** says what it does. Its buttons are **SAVE AS MY DEFAULTS** and **FORGET MY
  DEFAULTS** (it read RESET DEFAULTS, which looked like a reset of the open show); both change
  only what NEW starts from, and the card says that nothing on it changes the show that is open.
  The second press to forget is asked for on the button itself. Over the network it is
  `DEFAULTS FORGET`; `RESET` still works.

### Selection
- Fixed: removing a playlist stopped every playlist in the show. Now only the one removed
  stops; the others keep playing and move up a place, and outputs, fades, recordings and
  streams follow them. Ctrl+Z puts it back where it was, again without stopping the others;
  undoing it used to give the restored playlist the cue of the one after it and could put an
  output back on the playlist it showed before.
- Fixed: when a cue ended and the playlist moved on to the next one, the next cue was selected
  together with the one that had ended, so the inspector read "2 cues" and the next change (a
  gain, a trim) applied to both. Moving on at a cue's end, SKIP, PREV, jump to the live cue, FIND,
  a scheduled or timecode take and moving a cue to another playlist now select that one cue alone.
  STATUS JSON lists the cues an inspector edit would change as `editSelection`.

### Outputs
- Fixed: turning off an ST 2110 output could, very rarely, hang the desk while its sender stopped.
  Seen once in a test, not on a show.
- Fixed: after an output was turned off, the programme monitor went on showing its last frame
  rate (`OUTPUT 60.0`), and STATUS reported it too. An output that is off now reads OFF, and a
  rate is only shown while the output is actually presenting frames.
- Esc pressed on a full-screen output now brings back the desk at the first press, as it does
  when nothing else is open. With Settings or another panel open on the desk behind it, that
  first Esc used to close the panel instead, and the output stayed in front.

### The desk
- The splash says whether a newer Deckboy is out: a line in the boot log ("asking GitHub for a
  newer deck... up to date", "... is out!", or "switched off"), and a line under the startup
  choices that checks now when the check is off, or opens **Settings > System > Updates** when
  there is something newer. The check still never runs during a show, and stays off unless you
  turn it on.
- The window title names the show: its file name, **New show** before it has one, and
  **Practice show** during the tour. It adds **not saved** when changes are not reaching the
  file, for example when the show's folder cannot be written; ordinary autosaving does not
  show it.
- **INSTALL & RESTART** shows at once that it was pressed: the button reads INSTALLING..., and a
  card over the desk says which version is going in, that the installer is starting and then that
  Deckboy is closing, and how it comes back. The window used to stay exactly as it was for a
  second or more, then close. While the card is up the desk takes no clicks or keys, and if a
  deck starts in that time (a schedule, timecode, a GO over the network), Deckboy stays open and
  calls the install off. `UPDATE INSTALL` answers ERR with the reason when it cannot install.
- The animal that keeps a job company (checking for an update, downloading or installing one, an
  import, slides converting, a loudness pass) is any of the twelve, picked as the job starts.
  Each job always brought the same one, so the eel was only ever seen on updates. And each now
  moves in its own way, where all twelve used to walk the same walk: the frog sits and hops, the
  mouse and the lizard dart and freeze, the crab scuttles sideways, the fish swims up and down,
  the dolphin leaps, the moth flutters about, the cat and the hedgehog stop for a while, and the
  snail barely moves at all.
- The **OUTPUT** chip above the programme preview is a switch. Off, a click turns the output on.
  On, a click offers **TURN OFF** and **VIDEO OUTPUTS** and never turns it off by itself, so a
  stray click cannot cut the picture. With several outputs it opens Video Outputs.
- Fixed: **Loop**, **Hold** and **end action** could contradict each other. Loop read off on a
  cue whose end action was Loop, and Hold read on under Auto next. The switches now show what the
  cue will do, and changing one changes the others to match. A loop with Hold set shows both:
  Hold is what it does once DEVAMP lets it finish.
- Fixed: a tracker step set to wait for its cues to end waited for ever on a cue whose end action
  was Loop while its Loop switch read off.

### Guided tour
- Dr. Pixel is a tad cuter: round lenses with big eyes behind them, and a blush. Professor Video
  stays as he was, unless you click him.
- The teachers talk: each line is said aloud the first time it comes up, in a babble of little
  Game Boy blips (Dr. Pixel high, the Professor low), with their mouths moving, and they blink.
  The **Sound effects** switch turns the voices off.
- The crossfade step asks for what it checks: press + until transition shows a time.
- Fixed: a tour picked up again after its output step carried on with the output off, so the
  BLACK lesson passed with nothing on screen to see. It now goes back to TURN THE OUTPUT ON
  first, says so, and then carries on from where you left it.

### Audio
- A **fade cue** can ramp a deck's **speed, like tape**: the pitch follows, so a ramp to 0.25x
  sounds like a record slowing down, and the picture slows with it. From 0.25x to 4x; set it with
  **to** as for any fade, over any time, on any curve. The next cue taken on that deck starts at
  its own speed. Recordings and streams carry the same, and it works through ASIO too. `FADE
  WHAT speed` and `FADE TO <0.25-4>x` over the network.
- Added **OUTPUTS** and **PATCH** (Settings > Audio). Name the channels of your interfaces once
  (FOH 1-2, SUB 3, PRESS FEED 5-6), then send playlists to the names. A crosspoint is a level in
  dB or off: click it through off, 0, -3, -6 and -12, or drag it to any level from -48 to +6. A
  playlist with a crosspoint plays where the patch says, across every interface its names are on;
  one with none plays to its own device as before. A name on an interface that is not there, or
  past its last channel, is marked unpatched with the reason, and nothing is sent anywhere else
  instead. On a playlist in the patch, a cue's **MATRIX** sends to the names. A different
  interface means changing the names, not the cues. Through ASIO, names go on the driver's own
  channels (choose `ASIO: <driver>` as the interface). `OUTPUTS`, `PATCH` and `MATRIX SET <src>
  <output> [L|R] <level>` over the network.
- Fixed: through ASIO, a cue's **MATRIX** did nothing; its sound went to outs 1-2 whatever the grid
  said. Seen from v0.99.373.
- Fixed: with Settings open in a window about the size of a laptop screen, an empty outlined box
  was drawn over the bottom of the Audio page, where the MENU button sits underneath.
- Added **OUTPUT EFFECTS** (Settings > Audio): a chain on a playback device, after everything the
  show plays there is mixed, every playlist on it and every extra send to it. Up to four of **high
  pass**, **low pass**, **tilt**, **compressor** and **width**, each shown in its own units (80 Hz,
  darker 2.0 dB), then a **limiter**: a ceiling the mix cannot pass. It looks 1.5 ms ahead, so a peak
  is caught before it arrives, and both channels share one gain; **Limiting** shows how much it is
  taking off. **BYPASS ALL** takes the whole chain out, the limiter included, for an A/B, and shows
  in the warning colour while it does. The headphone monitor, the desk's own sounds and LTC stay out
  of it. `OUTPUTFX` and `LIMITER` over the network. Not on ASIO yet.
- Fixed: the headphone monitor and extra sends (`AUDIOALSO`) made no sound at all, while the
  settings and every report said they were sending. Seen from v0.99.374 (extra sends) and v0.99.376
  (the monitor). One that was set up and forgotten will now be heard.
- Fixed: STOP and PAUSE did not silence a tone cue. The playlist stopped or said "paused" and the
  tone went on sounding. STOP now silences it at once and darkens its card, PAUSE holds it, and
  PLAY carries on; a sting starts again from its strike after STOP. Seen from v0.89.0.
- Fixed: a loudness reading of digital silence could show a number like -1972 LUFS. It reads as
  nothing.
- Fixed: on a Mac, plugging in headphones (or anything else that became the Mac's sound output)
  could leave a playlist set to the system output playing through the old device, and only a
  restart moved it. Deckboy now checks which output the Mac is using and moves the playlist's
  sound, and the desk's own sounds, within two seconds. Unplugging moves them back.
- On every platform, the desk says `audio: now on <device>` when the system output changes and a
  playlist's sound goes with it, and warns if a playlist could not move.
- `--devices` names the output the system is playing to.

### Remote control
- Fixed: `ENDACTION` answered OK and changed nothing when the selected cue was not a video or
  audio cue, and took a word it did not know as INHERIT. It now says why it changed nothing.
- STATUS JSON reports the window's title, whether Settings is open, where the OUTPUT chip is, and
  whether each output is full screen. `KEY <name> [OUTPUT <n>]` presses a key on the desk or on an
  output's window, from this computer only, as `CLICK` does.
- `AUDIO` on its own answers with the device the focused playlist asks for, the device its sound
  is going to, the system output, and where the desk's sounds go.

### macOS
- Fixed: slides imported on a Mac, from PowerPoint, Keynote or a PDF, came in too small: each
  page sat at its own size in the middle of a white frame, so a 16:9 slide filled a quarter of
  the width. Seen from v0.89.0. Slides now fill the frame, as they do on Windows and Linux.
- The Intel Mac download opens on macOS 10.13 High Sierra and later; it needed macOS 12. Below
  10.15 it says that making captions needs 10.15, and below 12.3 that screen, window and browser
  capture need 12.3. Apple silicon Macs still need macOS 12.

### Linux
- Fixed: a PDF with a crop box, as print PDFs with bleed or printer's marks have, imported with
  everything outside the crop round each page. Pages now show the crop box, as on Windows and
  the Mac.
- Fixed: a landscape page stored portrait and turned for display imported wider than it should
  (6827 pixels for a 16:9 slide instead of 3840). It now imports at the same width as every other
  page.

### Effects
- Nine basics other video software has, at the top of the effect list: **colour replace** (one band
  of colours becomes another and keeps its shading), **blur** (even, or a streak along an angle),
  **sharpen**, **glow**, **mirror** (flips, and folds of one half onto the other), **mosaic** (with a
  gap and rounded corners, down to LED dots), **edges**, **luma key** (takes out the dark or the
  bright, so the playlist beneath shows through) and **strobe** (white, black or grey, up to ten
  flashes a second). Each arrives doing something you can see, and every parameter
  takes an LFO.
- `--effect-dump` draws transparency over a checkerboard.

- A **fade cue** can ramp an effect's knob: **an effect's knob** on the picture or **an audio
  effect's knob**, picked by its place in the stack (effect 1 is the first) and which knob
  (**amount**, or A to D). The effect is found on the cue the deck is playing when the fade fires,
  so one fade cue works on whichever cue is up; if that cue has no effect there, the fade says so
  and moves nothing. Like the colour targets, it moves the playing cue's own knob, which stays
  where the fade left it. The curves and **then stop** work as for every fade. `FADE WHAT
  effect|audiofx`, `FADE EFFECT <n>` and `FADE KNOB amount|A-D` over the network.
- A **fade cue** has **restore at end**: once the ramp lands, and the deck has stopped if **then
  stop** is on, what the fade started from is put back. A deck taken out is left ready for its
  next cue, an effect swelled up lets go, and the show keeps the values it had. Any target, any
  curve. `FADE RESTORE on|off` over the network.
- Added **colour**, with the basics at the top of the effect list: **hue turn** (every colour
  round the wheel, half a turn either way; give it an LFO and the picture cycles colours),
  **tint** and **tint colour** (the midtones take the colour, black and white stay put) and
  **wash out** (toward black and white). It arrives neutral and changes nothing until a knob
  moves.

### Scopes
- Added **SOUND** to the scopes: the focused playlist's sound, the stereo the VU meter reads, so
  no output has to be armed. **PHASE**, a goniometer with a correlation bar (-1 to +1, red below
  0, where a mono feed loses sound); **SPECTRUM** in third octaves, 25 Hz to 20 kHz, in dBFS, with
  peak holds; and **LOUDNESS EBU R 128**, momentary, short-term and integrated around the -23 LUFS
  target, with the highest true peak, red above -1 dBTP, and RESET. `SCOPES BIG sound`, and
  `SCOPES SOUND` returns the readings.
- Added **FALSE COLOUR** to the scopes: the picture with its levels painted on, in the Rec 709
  bands camera crews read on ARRI monitors (purple crushed, blue just above black, green 18% grey,
  pink skin a stop over, yellow nearly clipped, red clipped), with a key under it. The **FALSE
  COLOUR** button beside FREEZE, or `SCOPES BIG falsecolour`.

### Live captions
- Fixed: on Windows, a speech model could fail to download on a network that blocks the
  certificate-revocation check (venue, hotel and office networks often do). The certificate is
  still checked; an unreachable revocation server no longer stops the download, as in a browser,
  and a failed download now says why.
- The installer explains a speech-model download refused for its certificate in words (the
  computer's clock, or a network that blocks secure connections) instead of an internal error.

### Web Monitor
- Added **PAUSE**, **BACK 10 S** and **LIVE** to the Web Monitor's player: pause the programme or go
  back up to two minutes, then LIVE to rejoin it in step with the other screens. LIVE says how far
  behind you are. The desk keeps the two minutes in memory, about 60 MB a minute at 1080p.
  OPEN STREAM is still the live stream.

### Show control
- Added the **MIDI and OSC monitor** (Settings > Network): every MIDI, OSC, remote and phone
  message as it arrives, and what Deckboy did with it: **DID**, **NOTHING** and why, or
  **REFUSED** and why. Filters, PAUSE and CLEAR; a row can be copied as a command, and a note or
  address can be made the selected cue's trigger in one click. `INPUTMONITOR [n]` returns the rows.
- Fixed: on Linux, MIDI notes ignored a cue's own trigger note, MIDI learn and synth mode, and
  always went to cue number note + 1. They now behave as on Windows and macOS.

### Diagnostics
- On Windows, `deckboy-crash.log` names the error that ended the app when it was an uncaught C++
  exception, with its message (`thrown: .?AVbad_alloc@std@@  "bad allocation"`).
- The log says how long a MIDI output took to open, or to refuse (`MIDI out open failed after
  2047 ms: ...`), whenever that was more than a quarter of a second. The desk waits while it does,
  so a MIDI output that is slow to refuse is now asked again every 30 seconds while a MIDI cue or
  MIDI file plays, not every 2.

### Companion
- The Companion module 1.0.6 adds **Take all playlists**, **Run dashboard tile** (a tile holding a
  sequence runs it, and a second press stops it), **Run a sequence** and **Stop running
  sequences**, and for the audio routing in this release **Patch a playlist to a named output**
  (at a level or off), **Output limiter on / off** and **Output effects: bypass all**. Its help
  now covers the trusted controllers and the passphrase; it said there was no password on the
  control port.

## 2026-10-26 - v0.99.421 (every connected display in reach in Video Outputs; the tour on one screen)

### Video Outputs
- Fixed: with several displays connected, the last ones in **Connected Displays** could be cut
  off at the bottom of the Screen tab, out of reach of the scroll (seen on a Mac with a projector
  plugged in). The list now opens the Screen tab, above Display & Raster, and always has room for
  three displays, so the one an output is on and two more are in view without scrolling.

### Guided tour
- On a single screen, the step that turns the output on no longer leaves the output covering the
  desk and the tour. The output still fills the screen, and says so; any key or click puts it in
  a small window in the corner of the desk, and the tour carries on. With a second screen the
  step runs as before.

## 2026-10-25 - v0.99.420 (sequences on dashboard tiles; TAKE ALL; the haze theme; example shows that build up a step at a time; undo, outputs, STOP and interrupted dissolves fixed)

### Dashboard
- **Sequences:** a tile can run several commands in order, with waits between them:
  `SEQ DECK 1 TAKE 1 ; WAIT 2.5 ; DECK 3 TAKE 1 ; WAIT GO ; DECK 2 TAKE 2`. `WAIT GO` holds until
  the tile is pressed again. The tile shows which step it is on and fills as it goes; pressing it
  while it runs stops it. Companion's `DASH <n>` runs it the same way, and `SEQ` lists what is
  running.
- **TAKE ALL** on the bottom bar when a show has more than one playlist: the selected cue on every
  playlist at once (also Ctrl+Enter and `ALLTAKE`).

### Look
- **haze**, a new theme: deep forest greens with smoke curls and drifting wax of its own. Two new
  creature species, `wisp` and `lava`, for anyone writing a theme.
- The master fader settles on exactly 100% when dragged past it, like a desk fader's notch.

### Undo
- Fixed: Undo during a cue's pre-wait or continue could send the wrong cue to air. Undoing a
  deletion above a waiting cue moved it down a row, and the wait fired whichever cue now sat in
  its old row. The wait now fires the cue it was asked for, wherever it is, or is cancelled with
  a message if that cue has gone.
- Fixed: Undo stopped a running recording, and Redo started a second file. Starting a recording
  adds an output, and Undo rebuilt the outputs as they were before it. Undo and Redo now restore
  your edits and warp, and leave outputs, routing and recordings as they are.
- Fixed: Undo took a deck back off an output it had been layered onto since the edit.

### Transitions
- Fixed: taking a cue while a dissolve was still running snapped the picture to the cue it was
  dissolving to, then faded from there. The new transition now starts from exactly what is on
  screen. Applies to a playlist that is an output's main deck at full opacity; the picture holds
  still for the length of the new fade while the earlier cue's sound fades out as usual.

### Outputs, selection and STOP
- Fixed: removing an output while another was recording stopped that recording and started a new
  file. Each output now keeps its own window and recorder when another is removed.
- Fixed: STOP during a dissolve cleared the incoming cue but left the outgoing picture fading out
  on its own. STOP now goes to black at once.
- Fixed: adding a cue (a pattern, a title, a source and the rest) left the previous cue selected
  too, so the next change or delete applied to both. A new cue is now selected on its own, and
  SELECT over the remote always selects one cue.

### Tracker
- Fixed: a tracker step set to **when its cues end** moved on after the media's trimmed length
  instead of when its cues finished. A cue slowed down was cut off part-way, a cue at double
  speed held for its full normal-speed length, and a paused cue was replaced while paused.
  The step now waits for the cues it fired to finish (played to the end, stopped, or replaced),
  through speed changes, pauses, trims and pre-waits, then counts its post-wait. Steps with a
  fixed length keep their timer. While it waits, the tracker status reads "waiting for its cues
  to end".

### Example shows
- Rebuilt as five shows that work up one step at a time. **01 Picture on screen** teaches turning
  the output on (MENU > Video Outputs > OUTPUT ON), TAKE, the next cue and BLACK.
  **02 Running a show** is new: a cue with its own 2-second crossfade, a clip that goes to black
  at its end while the others hold their last picture, a loop and a fade-out. Then **03 Layers and
  titles**, **04 Looks and effects** and **05 One-button show**, as before.
- Fixed: the first example show told you to press N to turn the output on. N switches NDI; the
  output is turned on in MENU.
- Two 10-second clips from *Tears of Steel* (CC BY 3.0, Blender Foundation) are included, so the
  first shows put real footage on the screen.
- EXAMPLE SHOWS now copies to **Documents > Deckboy Examples**. A "Deckboy Example Shows" folder
  from 0.99.418-419 is left as it is.

### Learn the basics
- Fixed: if your show could not be saved (its folder unavailable, for example), the tour started
  anyway and an unsaved edit was lost. It now refuses, says why, and leaves your show on the desk.
- Fixed: an output that was on before the tour came back off. Outputs now return as they were,
  fullscreen or windowed.
- The tour does not start while anything is playing; stop playback first.

## 2026-10-24 - v0.99.419 (a guided tour; the warp editor shows the output being warped; steadier ASIO, scopes, crossfades and refresh rates)

**Re-released on 24 October 2026 with the guided tour.** If you downloaded 0.99.419 on
23 October, please download it again: that build does not include the tour, and because the
version number is the same, its update check will not offer this one.

### Learn the basics
- New: a guided tour, taught by Dr. Pixel and Professor Video. In nine steps it covers turning the
  output on, importing a clip, TAKE, lining up the next cue, a one-second crossfade, BLACK and
  saving. Each step dims the window except the control it is about, and moves on only once that
  control has really been used. SHOW ME does a step for you, SKIP passes it, and EXIT or Esc
  leaves. Leave half way and the next run starts at the same step.
- It runs in a practice show (`tutorial-practice.deckboy` in Deckboy's settings folder). Your own
  show is saved first and reopened at the end, with its outputs and BLACK put back as they were.
- Start it from the startup screen (LEARN THE BASICS, or L) or from MENU → LEARN THE BASICS.
- Remote control: `TUTORIAL [START|SHOWME|SKIP|EXIT|STATUS]`, and `STARTUP SHOW` to bring up the
  startup screen.

### Warp
- Fixed: with two window outputs showing the same playlist, warping the second one in the WARP
  editor warped only the output; the programme monitor kept showing the first output, flat, with
  the corner handles moving over it. While the editor is open, the monitor now shows the output
  being warped.

### ASIO
- Fixed a rare crash on ASIO output: if the audio driver stalled for more than half a second just
  as a cue's sound left the mix, Deckboy could read memory it had already freed. A cue's sound is
  now kept until the driver has certainly finished with it.

### Transitions
- Fixed: changing a playlist's volume during a transition (`VOLUME 0`, a volume fade, the
  playlist fader) changed only the incoming cue; the cue on its way out kept its old level until
  its fade ended, about 1.2 s after `VOLUME 0` in a 2-second crossfade. It now follows straight
  away, and so do the playlist's monitor and room mutes.

### Scopes
- Fixed: with a 24, 25 or 30 fps clip on a 60 Hz output, the scopes measured only about one
  picture in four, not every picture as 0.99.418 promised. They now measure each new picture:
  measured 24.6 a second for a 25 fps clip and 23.7 for 23.976 on a 60 Hz output.

### Outputs
- Fixed: an output set to 30 Hz (or 24) could switch its screen to 29.97 Hz or 59.94 Hz (or
  23.976 / 47.952), which drops a frame about every 33 seconds, and gave no warning. A set rate
  now takes only a mode of the same kind: 30 takes 30 or 60, 29.97 takes 29.97 or 59.94.

### Moire
- Fixed: an oscillator that had been set up and then switched off lost its settings (rate, depth,
  shape, drawn curve) when the show was saved with every oscillator off, so switching it back on
  gave a different look. This also applies to the oscillators on a cue's size, position, rotation
  and crop.
- Fixed: a Moire oscillator ran one frame behind a picture effect's oscillator set to the same
  rate, so the two did not switch together.

### Swirl and Fireside
- Fixed: on a tall, narrow output (such as 480x1920 or 1080x3840) a Swirl or Fireside came out
  the wrong shape, with bars or a stretch. Their reduced drawing size now keeps the output's
  proportions.

## 2026-10-21 - v0.99.418 (a Moire source; scopes at the source's own frame rate; a cue keeps playing through its transition; example shows that teach the basics)

### Moire
- New source under SOURCE > MADE BY DECKBOY: **Moire**, fine rainbow bands with grey zebra
  stripes, drawn at the output's own resolution so they beat against the screen's pixels. Six
  shapes (zone, twin, flow, saddle, ripple, shear) and four palettes (rainbow + grey, rainbow,
  the desk theme's colours, mono).
- Density, speed, warp, turn, centre, grey and hue each have a **~** oscillator, like an effect
  parameter. Speed on an oscillator changes pace smoothly, without jumps.
- `MOIRE` over the network: STATUS, every control, and `MOIRE LFO <control> ...`.
- Measured at 3840x2160 on a 60 Hz screen: 60 fps with no hitches, with three of its
  oscillators running.

### Transitions
- A cue that is playing now keeps playing through the transition out of it, and its sound
  fades out over the transition. Before, a crossfade (or any transition) out of a playing
  video froze it on its last frame and cut its sound at GO. A cue that has reached its end,
  or is paused, still holds its last frame. Applies to video and audio files without a
  grade or picture effects, on ASIO output as on any other; recordings and streams still
  take the new cue's sound at the take.

### ASIO
- Each playlist, and a cue on its way out of a transition, now reaches an ASIO interface on its
  own, and Deckboy mixes them.
- Fixed: on ASIO output with a driver buffer of 512 frames or less (ASIO4ALL's default), a cue
  went silent about half a second after it started.
- Fixed: on ASIO output, pausing a cue did not pause its sound.
- Fixed: on ASIO output, the sound of a stopped cue could play at the start of the next cue
  taken on the same playlist.

### Warp
- While the WARP editor is open, the programme monitor shows the output's picture as its
  window presents it: warped, and with its area of interest, rotation and edge blend. The
  handles sit on the picture's corners, so a dragged corner takes the picture with it.
  Closing the editor returns the monitor to the programme.
- Fixed: when the monitor was a different shape from the output, the WARP editor's handles
  and outline sat off the picture, out at the edges of the monitor.

### Scopes
- The scopes now measure every new picture once, at the source's own frame rate: a 25 fps
  clip is measured 25 times a second and a 59.94 fps clip 59.94 times, whatever the output's
  refresh (they were measured about ten times a second). A still picture is measured once
  and stays **LIVE**.
- The scopes footer shows the measuring rate, the source's frame rate and the output's refresh
  (`LIVE 25.0/s src 25.00 fps out 60.00 Hz`), and says when some pictures could not be
  measured (`41.3 of 59.9/s`).
- Measuring every picture does not cost the outputs their smoothness: the scopes read a
  picture back only when they are ready for it, and use a fixed share of the CPU. Measured
  on a 4K desk with the scopes showing: 1 output hitch in 18 seconds, on 1.4 cores.
- `SCOPES STATS` reports `picture_hz` (how often the picture changed) and `out_hz`.

### Outputs
- Fixed: a fullscreen output set to a refresh rate its screen does not have could switch the
  screen to the nearest rate instead, and play unevenly there: asked for 30 Hz on a 60 Hz
  screen that also offers 50 Hz, the screen went to 50 Hz and 30 fps material judders on it.
  An output now uses the rate it asks for, or a whole multiple of it (30 on a 60 Hz mode,
  25 on 50, 24 on 48, 72 or 120); if the screen has neither, its mode is left alone and the
  operator is told once.
- `STATUS` reports each output's window size, its render size and whether it is fullscreen
  (`window_px=3840x2160 render_px=3840x2160 fullscreen=1`), so a picture the compositor is
  scaling shows up as two different sizes.

### Swirl and Fireside
- Fixed: a Swirl set to fewer than about 400 pixels across played at around 36 fps on a 4K
  output, and a Swirl with a picture effect on it at around 39 fps on a 4K output, whatever
  its pixels. Both now play at the screen's rate (measured at 60 fps on a 60 Hz 4K screen,
  including the example shows' Swirl cues). The Swirl itself looks exactly as it did. On a
  screen taller than 1200 pixels it is now drawn at half size and scaled up, so a picture
  effect on it that is measured in pixels (grain, a blur) looks as it does on a 1080p screen,
  twice as coarse as before on 4K.
- Fixed: Fireside played at about 16 fps on a 4K output. It now plays at 60 fps on a 60 Hz 4K
  screen, and draws in about a third of the time at 1080p, where its picture is unchanged.
  On a screen taller than 1200 pixels it is drawn at half size and scaled up like the Swirl,
  so its embers are two pixels across on 4K instead of one.
- Test patterns and Deckboy's own sources fill solid areas faster.

### Example shows
- The example shows now play at the size and refresh of whatever screen they are shown on.
  They asked for a 1280x720, 30 Hz output, which switched some screens out of their own rate.
  A copy already in `Documents/Deckboy Example Shows` keeps the old setting; delete the folder
  and open EXAMPLE SHOWS again for the new copies.
- Added four example shows that teach the basics: turning an output on and taking the first cue,
  layers and titles, effects, and a one-button show with original music. Each cue carries a note in
  the inspector; start with `00-START-HERE.html`.
- **EXAMPLE SHOWS** on the startup screen (or E) opens them. The first time, they are copied
  to `Documents/Deckboy Example Shows` with their music, so they can be changed and saved;
  a copy already there is never overwritten.

### Desk
- The face's tips now come in a different order every time Deckboy opens, after its greeting,
  and none repeats until all of them have been said.
- The face speaks the desk's language: its lines are translated before it types them out, and
  it types by character, so accented letters and non-Latin scripts never break mid-word.
  All 29 full catalogues have its 74 tips, hover answers and reactions, including
  Klingon, Sindarin and Lumeni, with local sayings in its cheekier moments.
- Switching language, the face greets you with a local saying for a few seconds: Danish asks
  who took the last gammeldansk, 1337 announces that all ur cues r belong 2 us, Alienese II is
  amused by your "slideshow". Each catalogue keeps its own line under `@hello`.
- The face no longer comes back into the programme monitor while any output is on. Firing one-off
  cues such as lower thirds minutes apart leaves the monitor dark between them; the face returns
  10 seconds after the last output is turned off and nothing is playing.

### Deckboy Mini
- Fixed an issue where Deckboy Mini closed the moment it was opened without files named, as a
  double-click opens it: on Windows its window flashed and vanished. Mini now opens in a
  window with an empty list and says how to add something; drop videos, pictures or a folder
  on the window, or press A in the terminal and type a path, and the first thing it is given
  starts playing. Files named that hold nothing playable are still reported as an error.
- The Windows download's README gives Mini's commands as `.\deckboy-mini`, the form PowerShell
  needs: typed as it showed them before, PowerShell answered that `deckboy-mini` was not recognized.

### Control
- Fixed an issue where another machine could run a command reserved for this computer by
  wrapping it in `DECK <n>`, or by storing it in a dashboard slot or script cue. Every level
  of a nested command is now checked, and a slot made on this computer that runs such a
  command is refused when fired from another machine.
- A phone no longer receives the text of dashboard buttons made on the desk. It sees that a
  button is set and can press or replace it; only the actions in the phone's own menu (TAKE,
  STOP, tracker, blackout, test card, record) come through as themselves.
- Fixed a crash when opening a show file damaged in a particular way (a scene cue's slot count
  far larger than the slots written after it). The show now opens with the slots it really has.
- Fixed a crash when a dashboard slot ran itself through `DECK <n>`. Commands nested more than
  12 deep now stop with an error and the show keeps running.

### Packages
- The Windows, macOS, Linux and Mini downloads now include FFmpeg's licence notice
  (`LICENSE-ffmpeg.txt`), and the Windows download includes the licence of its bundled
  `ffmpeg.exe` build (`LICENSE-ffmpeg-exe.txt`, `README-ffmpeg-exe.txt`). A package that would
  bundle FFmpeg without its notice is no longer built.

### Windows
- The taskbar and window icon is the full Deckboy cartridge again at small sizes, as it was before
  0.99.414, in place of the flat play-screen mark.

## 2026-10-17 - v0.99.417 (the master tracker as a pattern; AV Tools Pro in the manual)

### Master tracker
- Added the **pattern view** of the master tracker: hex rows, one fixed-width cell per playlist
  (`C04 G  --`), the play bar held in the middle while the rows scroll, mute/solo, output and level
  on each column, a **SECTIONS** list, and the keyboard: arrows, Enter fires the row, Space plays,
  digits type a cue, S/F/V/O, Del, Ins, F9/F10. Changing cells from the keyboard needs **EDIT** on.
  The grid it replaces is still there behind **CLASSIC VIEW**.
- A cell's list now offers **STOP**, **FADE OUT**, **VOLUME** and **OPACITY** as well as the
  playlist's cues.
- A tracker cell can now **stop** its playlist, **fade it out** over a set time (and put its
  levels back for the next cue), or set its **volume** or **opacity**, as well as take a cue.
- Added **mute** and **solo** on a tracker column: a muted column fires nothing; when any column
  is soloed, only soloed columns fire.
- A step can **jump** to another row (GO after it goes there instead of the next step) and can
  start a named **section**. All of it is saved with the show.
- `TRACKER SET <step> <playlist> STOP|FADE <tenths>|VOLUME <%>|OPACITY <%>`, `TRACKER MUTE`,
  `TRACKER SOLO`, `TRACKER JUMP`, `TRACKER SECTION`, `TRACKER VIEW PATTERN|CLASSIC`.
- Fixed a crash when two fades on one playlist ended in the same frame and one of them stopped
  the playlist.

## 2026-10-17 - v0.99.416 (graphics over an HDR feed, HDR in and out at 4K60; two projectors that add up to one picture)

### Outputs
- Fixed an issue where two projectors blended with **Edge blend** showed a dark band down the
  middle of the overlap. The blend now fades in light at the projector's gamma (2.2 unless you
  change it): measured across a 240-pixel overlap, the two projectors together come to within 3% of
  one projector everywhere, plain or through a corner-pin or grid warp. Shows saved before this
  keep the old straight fade (**Curve: LINEAR**) until you change it.
- Added **Projector gamma** and **Black lift** to **Settings > Video Outputs > Geometry > EDGE
  BLEND**. Black lift raises the picture outside the overlap so a dark scene has no grey glow
  where both projectors' black adds up.
- Added **Pair overlap**: one number sets two outputs' areas of interest and blends together, so
  the strip both projectors show is the same strip of picture and both fade across exactly it.
  `VIDEO BLEND PAIR <output> <px>`, `VIDEO BLEND GAMMA`, `VIDEO BLEND LIFT`, `VIDEO BLEND CURVE`.
- The card is now called **EDGE BLEND** (it was **EDGE FEATHERING**).

### HDR
- Deckboy now puts graphics over an **HDR feed** and sends it on as HDR. An SRT feed in PQ or HLG
  comes in, playlists layer over it, and the output goes out as HDR over ST 2110, as an SRT or RTMP
  stream, or as a recording (and over SDI, untested on a card, below). Measured end to end on a Windows laptop (RTX 4070), with a known grey ladder from 0.5 to
  4000 nits as the feed and a white graphic laid over it: every grey arrives within one code of what
  was sent, the graphic's white lands on exactly the 203-nit code (BT.2408 graphics white), and the
  stream runs a full **60 fps at 4K and at 1080p**, in PQ and in HLG.
- Added HDR over **ST 2110-20**: an HDR output with ST 2110 on sends 10-bit 4:2:2 in its signal,
  and the SDP says `TCS=PQ` or `TCS=HLG` with `colorimetry=BT2100`. Measured on the wire, depacketised
  from the RTP: every grey of the feed and the graphic's white at the codes they were sent with.
- Added HDR over **SDI** (DeckLink, 10-bit): an HDR output sends v210 tagged Rec.2020 and PQ or HLG.
  **Not tested on a DeckLink card** -- built against the DeckLink SDK and its packing checked, but no
  card has shown it yet. Key and fill stay SDR.
- HDR does not go out over **NDI**: sending HDR needs NDI's separately licensed Advanced SDK, which
  Deckboy does not use. NDI from an HDR output stays SDR, as before.
- Fixed an issue where the ST 2110 SDP gave a frame rate of 30 while the stream was paced at the
  output's 60, so a receiver that trusted the SDP misread the stream. Both now use the output's rate.
- Added **HDR input** to stream cues: **HDR input** in the cue's inspector (SDR, PQ or HLG), or
  `STREAM HDR SDR|PQ|HLG`. A stream is never probed, so the operator says what the feed carries. On
  Windows an HDR feed keeps its highlights on an HDR output; on macOS and Linux it is converted to
  SDR the way an HDR file is there. `STREAM ADD <url>` adds a stream cue over the control port.
- HDR recordings and streams use the machine's hardware HEVC 10-bit encoder (NVIDIA NVENC, Intel
  Quick Sync or AMD AMF) when it has one that works, and on Windows the HDR picture is converted
  for the encoder on the GPU. Measured at 4K: the CPU conversion took 12-19 ms a frame; on the GPU
  the stream holds 60 fps with no CPU conversion at all.
- Added **HLG** recording: **Settings > Video Outputs > Screen > HDR signal** (or
  `OUTPUT HDR SIGNAL HLG`) records an HDR output as HLG (BT.2100, HEVC Main10, BT.2020) instead of
  HDR10. SDR material at 203 nits lands on 75% and 1000 nits on 100%; measured on a grey ladder
  from 0.5 to 4000 nits, every step within one code of the BT.2100 value.
- Added HDR **streams**: an SRT or RTMP stream that mirrors an HDR output now sends HDR, HEVC Main10
  in the output's signal (PQ or HLG), instead of SDR. Measured at the far end of an SRT link: every
  step of a 0.5-4000 nit grey ladder within one code. RTMP carries HEVC as enhanced RTMP, which the
  receiving server has to support. The Web Monitor stays H.264 SDR, which is what browsers play.
- Fixed an issue where HDR recordings came out about 0.35% too bright (a full-scale white recorded
  as code 943 instead of 940).

### Streaming and recording
- Fixed an issue where a stream or recording ran slower than it should when its rate did not divide
  the output's refresh: on a 60 Hz output a 25 fps stream went out at 20, and 50 at 30. The rate is
  now exact on average.
- Fixed an issue where a stream, or a recording set to follow the programme, ran at 30 fps whenever
  the programme was not a video clip -- a live feed, a still, a generator or a graphic -- even on a
  50 or 60 Hz output. It now runs at the output's own refresh (exact for 59.94). A video clip still
  sets the rate, as before.

## 2026-10-17 - v0.99.415 (clean lines on a warped projection)

### Outputs
- Fixed an issue where a warped output (corner pin or grid warp, as for projection onto a table or a
  wall) showed thin lines stair-stepped and moving ones crawling. A warped picture is now drawn smooth;
  an output with no warp stays pixel-sharp as before.

## 2026-10-17 - v0.99.414 (the phone as one controller, your own defaults, a Mic cue that can carry music)

The phone becomes a single screen with every control on it, reachable from anywhere through Tailscale;
new shows can start from your own setup; a Mic cue holds music steady for a whole show; and a hang that
could stop an update from installing is gone.

### Icons and installers
- New icons on every platform, drawn from the cartridge: a full-bleed icon for macOS Tahoe with the
  older sizes kept for earlier macOS, a document icon for .deckboy show files on Windows, macOS and
  Linux, Linux desktop and hicolor icons, and the window icon Deckboy itself uses. The small sizes
  have a centred, outlined play mark.
- New art for the Windows installer and the macOS disk image.

### Your defaults
- New shows can start from your own setup instead of factory settings: Settings > System > DEFAULTS >
  SAVE AS DEFAULTS keeps this show without its cues (theme, language, sounds, UI scale, network, audio,
  recording, captions, outputs and screens, decks with routing and fades, DASH, fixtures). RESET
  DEFAULTS goes back. Remote: `DEFAULTS [STATUS]|SAVE|RESET`, and `NEWSHOW`.

### Phone control
- Fixed an issue where a paired phone that opened a used pairing link (scanning the same code
  again) stayed at the login until the desk forgot it; it now connects with the key it already has.
- The passphrase alone now connects a phone. It also had to be on Settings' trusted-controller list,
  so only SCAN TO PAIR worked.
- The DECKBOY plate at the top of the phone page is readable on every theme; on some it was dark
  on dark.
- The phone page is one screen with everything on it, replacing the DECKS / TRACKER / DASH / SHOW
  tabs: TAKE, the full transport (rerack, previous, play/pause, stop, next, -10s/+10s, back/next),
  the deck's fader, a compact cue list that shows about twice as many cues (tap for standby, hold to
  take now), DASH, the tracker and the show controls.
- DASH can be edited from the phone: hold a button to rename it, change what it does or remove it,
  and + adds one.
- The "Can do" levels are gone; a paired phone or the passphrase can do everything. BLACKOUT and REC
  still fire only after a half-second hold. `PHONE LEVEL` now answers with an error saying so.
- From anywhere: with Tailscale on this computer and the phone, phone control also listens on the
  Tailscale address. Settings > Network > PHONE & TABLET > From anywhere shows it and its pairing
  code; `PHONE PAIR ANYWHERE` does the same remotely.
- Fixed an issue where the live cue's row and the now-playing panel on the phone were unreadable on
  dark themes, and a long cue name pushed its row off the side of the screen.

### Dashboard
- The master tracker is easier to find: the dashboard's header has two tabs, TILES and TRACKER,
  with the open one lit. It was a single small chip that named the view already open.

### Reliability
- Fixed an issue where Deckboy could stay running with no window after it was closed, so an update
  refused to install, saying Deckboy was running. It could happen after a long session with live
  captions on, on Windows, macOS and Linux.

### Mic cue
- A Mic cue can carry music. The input's clock and the speakers' never agree exactly; the cue used to
  drop a 10 ms block when the input ran fast (a click every few seconds on music) and run dry when it ran
  slow. It now resamples the input to the speakers' clock, by less than a hundredth of a semitone, and
  remembers each input's correction for the next take. The input-to-speaker delay is about 34 ms (was
  26-32). `MIC` reports `drift_ppm`, `underruns` and `dropped`.

### Live captions
- The macOS and Linux downloads carry the English speech model, so live captions work with no
  download. Settings > Audio > LIVE CAPTIONS has a Speech models row: one chip per model, lit when it
  is on this computer; click one to fetch it (any language, and the more accurate pair).

## 2026-10-16 - v0.99.413 (a Mic cue, a fixture patch that dips the lights when a video rolls, HDR scopes in nits)

A live microphone or line input as a cue on a deck; lights named once and set by name, with LFOs on
their level and colour and an automatic dip while a video plays; and scopes that read an HDR output
in nits instead of clipping it.

### Lighting
- Added the fixture patch: `Settings > Network > FIXTURES` names the lights (dimmer, RGB, RGBW, RGBA,
  dimmer + RGB, dimmer + temperature) at a universe and address, shows overlaps in red, and FIND
  flashes one. A DMX cue now sets fixtures by name, a level and a colour each, and both can carry
  an LFO that keeps running after GO until a later cue sets that fixture or blackout. Hand-written
  channels still work alongside. `FIXTURE`, `DMXCUE FIXTURE`, `DMXCUE LFO`, `DMXCUE LEVELS`.
- Added dip on video roll: fixtures marked for it fade down to their dip level while a video plays on
  Output 1, and come back to exactly where they were when it ends or stops. `VIDEO DIP` and its fade
  are in the FIXTURES card; `VIDEODIP`, `FIXTURE DIP`.
- Fixed an issue where a DMX, MIDI, network, timecode, script, fade, target, master, memo or
  MIDI file cue showed an EFFECTS section that could do nothing: those cues have no picture.

### Mic cue
- Added the Mic cue: a live microphone or line input played through a deck, with the deck's fades,
  routing and speakers and the cue's audio effects. `SOURCE > LIVE SOUND > Mic / line input`.
  Its row shows LIVE and the input's level before GO; the inspector picks the input, MONO L / MONO R
  / STEREO and the gain, with a colour-coded meter and a latched CLIP. STOP fades it out over its
  fade out. `MIC`, `MIC ADD`, `MIC LIST`, `MIC INPUT`, `MIC CHANNEL`, `MIC GAIN`. Measured on
  Windows; macOS and Linux untested.

### Live captions
- The Windows installer offers the speech models for live captions as ticks: English (ticked),
  any language, and the more accurate English and any-language models. Ticked ones download during
  the install; any left unticked can still be fetched later, when captions are turned on.

### Desk
- The SOURCE menu lays its columns out by section, each starting with its heading, wide enough
  that no entry is shrunk or cut short.
- Settings > Network splits its cards evenly between the two columns.
- Fixed an issue where updating with the Windows installer kept splash pictures a later release had
  removed, so they still appeared at startup.

### HDR
- Added HDR **AUTO** for an output: HDR when its screen is in HDR, SDR when it is not, following the
  screen as it changes. The HDR row steps OFF, AUTO, ON; `OUTPUT HDR AUTO`.

### Scopes
- The scopes on an HDR output now measure the HDR picture, not the SDR copy, so highlights no
  longer read clipped at 100%. The waveform and parade are marked in nits and PQ %, with a dashed
  line at SDR white, and the footer gives the peak in nits.
- Recording or scoping a 4K HDR output takes far less time from the output: the HDR frame is
  converted directly instead of through a float copy (measured: 260 ms a frame down to 55 ms, and
  the scopes do their part off the output thread).
- The scopes now measure the programme output instead of whichever output is being edited.
  **SOURCE**, beside FREEZE, picks another output, as does `SCOPES SOURCE PROGRAMME|<n>`.

## 2026-10-16 - v0.99.412 (a test card for every screen, HDR outputs, live captions, a phone controller that pairs by QR)

A test card that checks every screen 1:1 and exports as movie files, HDR window outputs and HDR10
recordings, live captions made on this computer, and phone control rebuilt as a controller for the
whole desk: scan a QR code and it connects. Plus sACN, stop-everything verbs and a double-GO guard.

### HDR video
- Fixed an issue where an HDR video (HDR10 or HLG) played black on an output using the software
  renderer, and an HLG video played dim and washed out on Windows. HDR video on an SDR output now
  has its reference white (203 nits) at SDR white, brighter highlights eased into white rather than
  clipped, and its BT.2020 colours converted to BT.709.
- Added `--devices` reporting whether each display is in HDR, with its SDR white level and headroom.
- Added HDR window outputs: `OUTPUT HDR ON|OFF|STATUS` and `OUTPUT HDR WHITE <nits>`. SDR material sits
  at 203 nits (BT.2408) and HDR video keeps its highlights; NDI, DeckLink and recordings from that
  output stay SDR. **Settings > Video Outputs > Screen > HDR** and **SDR material at**. Measured on
  Windows; macOS and Linux untested.
- Recording an HDR output now records HDR10 (HEVC Main10, BT.2020, PQ), highlights at their own
  brightness; ProRes and DNxHR HQX are tagged PQ.

### Test card
- Added a test card that checks a screen: drawn at the raster the output sends, never scaled, with
  1-pixel corner patches and a 1:1 / SCALED readout, a round circle, edge arrows, action and title
  safe, 75% bars, a grey scale and PLUGE, HDR patches from 203 to 2000 nits on an HDR output, a
  motion lane, phase blocks and a frame counter run from one clock across every output, edge-blend
  lines, and the output's number, raster, refresh, destinations and measured frame rate.
  **Settings > Video Outputs > TEST CARD** and **CARD ON ALL**; `OUTPUT TESTCARD ON|OFF|TOGGLE|ALL`.
- Added **EXPORT CARD** and `OUTPUT TESTCARD EXPORT`: the moving card as H.264 files, one per output
  of a canvas plus the whole canvas.
- Added the **Critters** pattern: pixel critters that bloom from a single pixel and shrink back,
  always at whole-number scales, so every edge stays pixel-exact.
- A test card is no longer saved with the show, and a recording keeps recording programme while one
  is up.

### Desk
- Fixed an issue where Deckboy opened slightly too tall on a 1080p Windows screen, its bottom edge
  under the taskbar. The first window now fits inside the usable area, title bar included.

### Live captions
- Added live captions: what is being said, on the chosen outputs, about two seconds behind, made on
  this computer. Listens to the live input, a deck or an output's mix; one to three rolling lines,
  top or bottom; unsure words grey until they are sure; clears after six seconds of silence; an
  optional `.srt` transcript. **Settings > Audio > LIVE CAPTIONS**, and `CAPTIONS LIVE`,
  `CAPTIONS SOURCE`, `CAPTIONS SHOW`, `CAPTIONS LINES`, `CAPTIONS POSITION`, `CAPTIONS SIZE` and
  `CAPTIONS TRANSCRIPT`.
- The Audio tab of Settings scrolls when its cards do not fit.

### Picture scopes
- When an output is sending SDI or ST 2110, the scopes now measure the Y'CbCr 4:2:2 signal it puts on
  the wire, at the depth it opened, including the overshoot at saturated edges that 4:2:2 creates and
  R 103 looks for. The footer names the signal measured. Other outputs are measured as before.
- Fixed an issue where `DECKLINK ON` answered `OK` on a computer without Blackmagic Desktop Video and
  left DeckLink off. It now says why.
- DeckLink and ST 2110 now share one Y'CbCr encoder.
- The scopes update about twice as fast on the R'G'B' frame; at 4K the EBU R 103 check now takes
  under a tenth of a second instead of almost a second.
- The R 103 verdict reads **measuring** until the full check has run, instead of showing a raw
  count as **OUT**.

### macOS
- A PowerPoint file now converts with PowerPoint for Mac, then Keynote, then LibreOffice, whichever
  is installed; before, only LibreOffice was tried. PowerPoint is given 45 seconds before Deckboy
  moves on to the next.
- The live captions helper is signed in the macOS bundles, including the Intel one.

### Show control
- Added sACN (ANSI E1.31) to the DMX cue beside Art-Net: **network** in the inspector, or
  `DMXCUE PROTOCOL SACN`. sACN universes run 1-63999 and go to their multicast group unless a host
  is set.
- Added `STOPALL`, `PAUSEALL` and `RESUMEALL`, and Target cue verbs **Stop all**, **Pause all** and
  **Resume all**, acting on every deck at once.
- Added a double-GO guard: **Settings > System > SHOW FLOW > Double-GO guard** (OFF, 250, 500 or
  1000 ms) and `GOGUARD`. A second GO on the same deck inside it is ignored. Off by default.

### Phone and tablet control
- Phone control is now a controller for the whole desk with its own card, **Settings > Network >
  PHONE & TABLET**, and works with the Web Monitor off.
- Added **SCAN TO PAIR**: a phone scans a QR code and connects with no typing. The code works once,
  for two minutes; the phone keeps its own key, and **FORGET ALL** removes every paired phone.
- Added **Can do**: GO + STOP ONLY (decks, tracker, DASH), SHOW CONTROL (+ blackout, test card) or
  FULL (+ outputs, recording), enforced by the desk.
- The phone page has a new look in the desk's theme and Deckboy's pixel face: now-playing with time
  and progress, a big GO, BACK, a TRACKER page, and a SHOW page whose risky buttons fire on a
  half-second hold.
- Added haptics on Android, and a tick on iPhone; **Haptics** in the card.
- Added `PHONE ON|OFF|STATUS|LEVEL|HAPTICS|PAIR|FORGET` and `OUTPUT <n> ON|OFF`.

### Network control
- Fixed an issue where the phone remote answered any machine on the local network with the
  passphrase, even when that machine was not in **Trusted controllers**. It now answers only this
  computer and trusted machines, like every other control port; a refused phone is named in a warning
  with **ALLOW**.
- `WEBMONITOR SHARE`, `WEBMONITOR PIN` and `WEBMONITOR CONTROL` now work only from this computer,
  like `TRUST`: another machine could share the picture on the network under a passphrase of its own
  choosing.

## 2026-10-15 - v0.99.411 (picture scopes, network control locked down, a phone remote, 52 lower thirds)

Broadcast picture scopes measured on the output itself, network control that answers only the
machines you trust, a phone remote, 52 lower-third looks, and every edit reaches the show file even
when another program is holding it.

### Web Monitor
- Added PIN-protected phone and tablet controls at `/remote`, with `GO`, `STOP`, `NEXT`, cue
  selection and `DASH` buttons.
- Added **Phone control** in **Settings > Network > Web Monitor** and `WEBMONITOR CONTROL ON|OFF`.
  Control is off by default, requires a passphrase of 8 or more characters, and accepts private
  IPv4 LAN and loopback clients. Repeated wrong passphrases lock the page out for longer each time.
- Fixed an issue where `DASH <n>` reported `OK` when its assigned command failed or was unknown.

### macOS
- Fixed an issue on macOS where clicking anywhere away from a full-screen output (the desk,
  another app) showed the menu bar over it and could take it out of full screen. The output now
  stays full screen above the menu bar wherever focus goes.

### Picture scopes
- Added picture scopes in the programme monitor: the **PROGRAM** button switches it to **SCOPES**
  or **BOTH**. Diamond, luma waveform (% and mV), RGB parade, vectorscope with 75% and 100% targets
  and the skin-tone line, and a luma histogram, with the EBU R 103 gamut verdict and **FREEZE**.
- The scopes measure the focused output's own frame at its full raster, the frame NDI, DeckLink
  and ST 2110 send.
- Added `SCOPES`.

### Network control
- Fixed an issue where, with **Listen on** set to all interfaces, Companion, OSC, OSC Query, the
  HyperDeck emulation and the vMix API accepted commands from any machine on the network. Only
  this computer and the machines in **Settings → Network → Trusted controllers** are answered
  now; anyone else is refused and named, with an **ALLOW** button beside **Last refused**.
- Added **Companion passphrase**: a Companion client on another machine must send
  `AUTH <passphrase>` first. The Companion module 1.0.5 has a **Passphrase** field for it.
- Commands that write files at a given path, fake mouse input, open `file:` addresses or change
  who is trusted are refused from other machines, including inside `DASH` buttons and script
  cues sent from them.
- Added `TRUST` and `COMPANIONPASS`.

### Lower thirds
- Added 39 lower-third looks to the inspector's look picker and `TEXTCUE LOOK`, bringing the
  catalogue to 52 looks with individual entrances and exits.
- Added a saved Wiggle option in the inspector and `TEXTCUE WIGGLE ON|OFF|TOGGLE`; Arcade keeps its
  continuous bob and tilt.
- Added right-to-left layouts and joined-letter reveals for Arabic and Persian names across the new
  looks.
- The Equalizer look follows the programme's sound when the lower third plays on a separate
  graphics playlist.
- Fixed an issue where a lower third was blank at cue time zero, or stayed visible after
  `TEXTCUE OUT`, when its entrance or exit was set to `cut`.
- Fixed an issue where rounded lower-third edges looked faceted at 4K.
- Fixed an issue where Equalizer kept its last audio level when the programme host was paused or
  stopped.

### Cue geometry
- Fixed an issue where SCALE, SCALEX and SCALEY edited only one cue when several were selected.
- Fixed an issue where SCALEX and SCALEY ignored Link aspect.
- Fixed an issue where WIDTH and HEIGHT returned nothing when called without a value.
- Fixed an issue where the left geometry mode button stepped forwards instead of back.
- Added OFFSET, OFFSETX and OFFSETY in pixels, ROTATION in degrees, and CROP, CROPLEFT, CROPRIGHT,
  CROPTOP and CROPBOTTOM in percent. Each answers with the current value when called without one.
- Geometry setters report the applied value and how many selected cues were changed or skipped;
  an invalid value answers `ERR` and changes nothing.

### Video Synth
- Added `SYNTH ADD` to create and select a Video Synth cue in the focused playlist.
- Fixed an issue where a newly added Video Synth cue could be missing from the saved show when no
  later edit was made.

### Interface
- The bottom-bar buttons and other raised controls now show they were pressed: they sink the
  moment the mouse goes down, and a ring flashes on them when you let go.
- The mouse, cat and frog busy critters are whole animals now, walking or hopping, instead of
  heads bobbing side to side. Busy critters grow out of a single cell when a job starts and
  shrink back into one when it ends.
- Fixed an issue where the loudness critter could draw over the header when its cue row was
  scrolled partly out of view.
- MENU and DASH stay pressed in, with a ring, while the settings or the dashboard they opened are
  showing.
- Added `PRESS <x> <y>|<button>|OFF` to hold the pointer down without clicking, for checking a
  control's pressed look.

### Import
- Fixed an issue where **Import** hid PDF, PowerPoint, Keynote and OpenDocument slide files until
  **All files** was chosen. They are now in the media list and under their own **Slides** filter.

### UI checks
- Added `--ui-size <width> <height>` and `--settings-scroll <pixels>` for screenshot checks at a
  set window size and settings position.

### Show files
- Fixed an issue where autosaved edits could be lost when another application briefly held the
  `.deckboy` file open. Deckboy retries saving and reports a warning if it still fails; during a
  live show it never pauses the outputs to wait.
- Fixed an issue where recent edits could be lost when Deckboy closed before the autosave delay
  expired. Closing now waits for saving and keeps the desk open if saving fails.
- Added RECOVER and KEEP SAVED when opening a show with a newer `.deckboy.saving` copy. RECOVER
  opens the copy with outputs disarmed; Enter selects RECOVER and Escape selects KEEP SAVED.
- Added `--autosave-check <dir>` to check saving, retry, closing and recovery without visible
  windows. Use a new directory and set `DECKBOY_STATE_DIR=<dir>/state`.

## 2026-10-10 - v0.99.410 (Arabic, Persian and Sorani on Windows)

Arabic, Persian and Sorani now appear in the language picker on Windows.

### Interface and localisation
- Fixed an issue where Arabic, Persian and Sorani (Kurdish) were missing
  from the language picker on Windows. `--self-check` now reports all 43
  languages on every platform.

## 2026-10-10 - v0.99.409 (right-to-left languages, script fonts everywhere, Mini watch folder, NMOS discovery)

Deckboy now reads right to left, borrows a font for any script on any Linux, keeps your outputs exactly where you put them, and Mini learns to watch a folder.

### Interface and localisation
- New languages: Persian (right to left). New, marked unreviewed in the
  picker: Kurdish (Sorani, Kurmanji), Kabyle, Standard Moroccan Tamazight
  (Tifinagh). Kabyle and Tamazight fall back to French for untranslated
  strings, not English.
- Right-to-left text (Arabic, Persian, Sorani) is laid out with the Unicode
  Bidirectional Algorithm (UAX #9), checked against Unicode's conformance
  test data on every CI build. Numbers, ports and Latin words inside a label
  keep their own direction.
- Labels in Arabic script are shaped (joined letter forms).
- Reviewed line by line: Arabic, Chinese (Simplified, Traditional), Korean,
  Brazilian Portuguese. Turkish now uses ç, ğ, ı, İ, ö, ş, ü throughout.
- Dropdown and picker items are now translated: the stream deck button
  menu, tracker step actions, output and source names, the UI scale list.
  46 strings added in 26 languages.
- A label of the form "Name (qualifier)" with no catalogue entry of its own
  is translated as two parts, e.g. "Window (full screen)".
- Alienese II cypher: the whole desk, buttons and headers included, draws in
  the cypher's own symbols from a bundled font. Digits are unchanged; output
  text is never altered.
- Presenter notes and the prompter script are always shown as written,
  whatever the desk language or cypher.
- Remote: `LANGUAGE <code>` sets the desk language; `LANGUAGE` alone replies
  with the current one.
- `tools/audit_i18n.py` counts dropdown and picker labels; coverage figures
  are lower than before because these were previously not counted.

### Fonts
- Text in scripts the bundled fonts lack (Japanese, Chinese, Korean, Hindi
  and other Indic scripts, Arabic, Thai, Amharic, Tifinagh) draws on a desk
  in any language: cue names, file names, lower thirds, subtitles. Missing
  characters come from the computer's installed fonts, ordered by interface
  language for Han characters (Japanese vs Chinese forms).
- Bundled: Noto Sans Arabic, Noto Sans Tifinagh.
- Linux: fallback fonts are found through fontconfig (loaded at run time;
  no new build dependency), so these scripts draw on Fedora, Arch, openSUSE
  and others, not only Debian, Ubuntu and Raspberry Pi OS. Without
  fontconfig, the Debian font paths are used.
- `--self-check` prints `font-discovery: fontconfig` or `fixed list`, the
  fallback font chain, and which scripts this computer can draw.

### Output (lower thirds, text, subtitles)
- Arabic and Persian lower thirds are laid out from the right of the strap;
  the Typewriter move reveals from the right; Wobble keeps joined letters
  joined. Deckboy Mini's subtitles follow the same rules.

### Sources and patterns
- SOURCE > MADE BY DECKBOY: Fireside, Portal, Swirl, Video Synth, Code, Text,
  Lower Third, Stage Timer,
  2A03 Synth, FDS Synth.
- New SOURCE > TEST SIGNALS: Test Pattern (cards and charts), Test Tone
  (line-up, pink noise, channel walk).
- PATTERN (P) lists test cards and charts only; Fireside and Swirl moved to
  SOURCE.
- Generated cues are named Fireside, Portal, Swirl or Code. The inspector's source line reads "<name>  made by
  Deckboy", and the PLAYBACK pattern picker is hidden for these cues. The
  motion row appears only for patterns that have a motion variant.
- Bottom bar: DASH and MENU moved from OUTPUT into a new DESK group.

### Outputs
- Changed: Undo (Ctrl+Z) no longer reverts output settings: display, NDI,
  stream, DeckLink, Spout and ST 2110 senders, follow display, fixed raster,
  refresh, bit depth, canvas, recording size. Cue and warp edits remain
  undoable.
- Changed: inspector pixel values refer to the output the selected cue's
  playlist plays on, not the focused output.
- Changed: the toast after choosing a display reports the new display's
  raster.
- Fixed an issue where an output's display assignment reverted to an
  earlier display after Undo, while its window stayed on the chosen screen.
- Fixed an issue where the inspector's width/height (px), fit/fill, and the
  size of new Text, Browser and PiP cues used the assigned display's
  resolution instead of the resolution the output window draws at (e.g.
  3840x2160 shown for a 1280x720 output).
- Fixed an issue where undoing OPEN or NEW wrote the previous show into the
  newly opened show's file.
- Fixed an issue where the program monitor placed Unscaled cues and
  position offsets differently from the output.

### Desk
- The watch folder (Settings > WATCH FOLDER, remote `WATCH`) now also
  requires the modification time, not only the size, to hold still between
  scans before a file is taken.
- Fixed an issue where files with no extension (README, LICENSE) in a
  dropped or watched folder were imported as image cues that could not be
  read.

### Deckboy Mini
- New: watch folder. `--watch <dir>`, Shift+W (toggle; asks for a folder the
  first time) and remote `WATCH [<dir>|ON|OFF|TOGGLE]` (the desk's
  `WATCH 1 <dir>` form is accepted). New files are appended in name order;
  a file is taken once its size and modification time are unchanged across
  two scans (2.5 s apart). Not recursive. Files already in the list are
  skipped.
- `--watch` with no files starts Mini with an empty list; the first arrival
  plays unless `--paused` is set.
- `WATCH` with no argument replies with the folder and the counters
  `scans=`, `seen=` and `taken=`.

### NMOS (IS-04 / IS-05)
- New: registry discovery over IPv4 mDNS (`_nmos-register._tcp` and
  `_nmos-registration._tcp`) when the registry URL is blank and REMOTE ON is
  set. Accepts HTTP, IS-04 v1.3, `api_auth=false`; lowest TXT `pri` first,
  ties chosen at random. A registry that stops answering is avoided for 30 s
  and discovery runs again.
- Settings shows the registry in use as `typed: <url>` or
  `found: <host:port> (mDNS)`. `NMOS STATUS` adds `registry=` and
  `registry_source=typed|mdns|searching|none`.
- With LOCAL ONLY set, neither discovery nor registration to a typed
  registry takes place.
- Not supported: unicast DNS-SD, IPv6, HTTPS, authorization, peer-to-peer.

### Known issues
- Some of the interface is still English in every language: the main
  catalogues cover about three quarters of the drawn labels, and the PATTERN
  (test card) picker is not translated yet.
- On a desk in another language, a cue named exactly like an interface label
  (e.g. "Camera", "STOP") is shown translated, and so is the name part of a
  cue named "Name (qualifier)". The cue's real name is unchanged; the English
  desk always shows it as typed.
- NMOS registry discovery has been tested against a local test registry, not
  yet against vendor registries. IPv4 only.
- On a Linux machine with no display (offscreen video driver), Deckboy Mini
  can keep running for some seconds after `QUIT`.
- On Windows, an autosave can occasionally fail to replace the show file, most
  often as Deckboy closes; the newest state is then left beside the show as
  `<show>.deckboy.saving`. If that file is newer than the show, close Deckboy
  and rename it over the show file.

## 2026-10-09 - v0.99.408 (fullscreen on macOS, Deckboy Mini runs the order your way)

### Deckboy Mini

- New: cue search. Press `/` and type to filter the list, best match first;
  `Enter` takes the selected cue.
- New: `N` queues the selected cue after the cue on air, ahead of the list.
  `E` stops at the end of the cue on air. The panel's NEXT line shows what
  will happen next.
- New: `Z` shuffles, playing every cue once before repeating; `G` enables
  crossfades from 0.5 to 2 seconds; `C` shows time remaining. Each also has
  a remote command.
- New: opens `.pls` playlists and saves them beside the original as `.m3u8`.
- Changed: `W` saves a playlist opened at launch back to that playlist.
- Fixed an issue where text did not fit on pages of the Mini booklet. Added
  pages for the new keys.

### Desk

- Changed: playlist tabs show default names without a number prefix
  (`Deck 1`, rather than `1 Deck 1`). Renamed playlists retain the prefix.

### macOS

- Changed: fullscreen output and desk windows fill the screen immediately
  without moving into a separate Space.
- Switching an output between following the display and a fixed raster or
  refresh rate is safe, including immediately after entering fullscreen.

### Packaging

- New: separate Mini downloads for Windows, macOS (Apple Silicon and Intel),
  Linux and Raspberry Pi (64-bit). Mini remains included in every full download.

## 2026-10-09 - v0.99.407 (colour checked on every platform, the desk keeps its words)

### Fonts

- Fixed an issue where interface text disappeared when a font could not be
  opened during a resize or language change. Existing lettering is retained;
  headers and buttons fall back to the plain face. The render log names the
  font that could not be opened.

### Lower thirds

- Changed: Scroll unrolls from both ends on entry and rolls up on exit, timed
  to its move.

### Desk

- Changed: after a short cue such as a lower third, the idle monitor face
  waits 10 seconds before returning gradually.

### Outputs

- Every build compares programme colour against independently decoded
  references for 8- and 10-bit SDR, in limited and full range, on Metal
  (macOS), OpenGL (Linux) and Direct3D 11 (Windows).

### Linux

- `tools/linux_build.sh --mini` builds Mini alone and limits parallel
  compilation to available memory, including on Raspberry Pi 3 while other
  software is running.

## 2026-10-08 - v0.99.406 (captions made here, triggers, MediaMTX, CHECK as one list, Mini runs a show from the keyboard)

### Captions

- New: inspector > CAPTIONS > make captions here generates captions locally,
  writes `<name>.auto.srt` beside the media, attaches it and enables it.
- Choose English or any language, with quick or more accurate recognition.
  The first use shows the speech model's download size and asks before
  fetching it; subsequent use works offline.
- whisper.cpp is bundled on Windows, macOS and Linux.
- Output captions scale to the output and use a box fitted to the line.

### Cues

- New: TRIGGERS on every cue. A hotkey (`F1`-`F10`, `F12` or number pad),
  MIDI note, OSC address, time of day or timecode point takes the cue through
  the same action as GO without moving focus. Press a key or note to learn it.
- New: memo cues show a running-order note on GO without changing playback.
- New: devamp ends a looping cue after its current pass, as if looping were
  disabled. Available from a target cue or remote `DEVAMP`.
- Changed: with multiple cues selected, gain applies the same relative change
  to each cue; normalize measures each cue separately.

### MediaMTX

- New: MediaMTX streams appear in SOURCE as one-click stream cues.
- `MEDIAMTX PUBLISH` sends the programme to MediaMTX for any number of viewers
  in browsers, vMix or recorders.

### Desk

- Changed: CHECK opens one list of show issues; selecting a line goes to the
  affected item. Added checks for disconnected playlist audio devices,
  missing cue plugins and tracker steps that fire nothing.
- Fixed an issue where clicking a cue could start a drag before the pointer
  moved.
- Changed: faders move relative to where they are grabbed; `Alt` jumps to
  the pointer.
- Changed: while the show is live, keys for audio device, display, NDI,
  timecode, clear and fullscreen require a second press.
- Undo and redo preserve playback on air.
- Fixed an issue where the idle monitor face's smirk separated over time.

### Outputs

- Area of interest width, height and position accept pixel values.
  `pixel for pixel, top-left` sends the area at its native size to the
  corner mapped by an LED processor.
- Click a grid-warp handle to select it, then type its position or move it
  one pixel at a time with the arrow keys.

### Lower thirds

- New: Split, Card, Hairline, Sparkle, Neon, Comic and Scroll. The picker
  groups clean and playful looks.

### Audio

- New: AUDIO > track selects among a file's audio tracks, including alternate
  languages and commentary. Remote: `AUDIOTRACK`. Changes to the cue on air
  take effect immediately.

### Deckboy Mini

- New: keyboard controls to load and save M3U8 playlists, move, remove and
  rename cues, select and switch outputs, and select the audio device.
  `?` shows four help pages.
- New: speed, mute, A-B loop, frame step, audio track and subtitle controls,
  including embedded subtitles.
- Mini builds independently on Raspberry Pi and uses the board's hardware
  video decoder, reducing processor use by about 40%.

### macOS

- Every bundled library targets macOS 12 Monterey or later; releases check
  compatibility file by file.
- Bundled ffmpeg gains HAP and SRT support, matching Windows.

### Interface

- Icons and buttons no longer depend on the media tools. If ffmpeg or ffprobe
  cannot start, an in-app notice names the tool and reason; the desk keeps
  running.
- Fixed an issue where prompts could cut off instructions. NDI, Blackmagic,
  WebView2, macOS first-run and HAP suggestion prompts wrap and size to fit
  their text.
- A few seconds after startup, Deckboy reads back labels from its window and
  records whether they reached the frame, plus window size and density, in
  the render log.

## 2026-10-05 - v0.99.405 (the monitor shows the show, loading at every scale)

### Desk

- Fixed an issue where the program monitor did not show a live picture with
  some decoders. It shows the picture as soon as it is available; the idle
  face returns only when nothing is live.
- Fixed an issue where timeline filmstrip and waveform loading animations
  overlapped at 150%, 200% and larger UI scales. Film cells, meter bars and
  the LOADING label now scale with the interface.

### Outputs

- Fixed an issue where Video Outputs > Geometry could not scroll down to
  Default Transition.

## 2026-10-05 - v0.99.404 (Deckboy Mini, remote takes name a real cue, first save asks where)

### Deckboy Mini

- New: `deckboy-mini`, a one-deck player bundled with the desk. Plays clips,
  stills and folders fullscreen through the same playback engine, in name
  order, with still holds and optional looping.
- Accepts the desk's remote commands on the desk's port; Companion controls
  it as deck 1.
- The terminal shows a Game Boy-green status panel with audio-reactive text.
  `H` shows a status bar on the output.
- Drop files on the output or send `ADD` remotely to append cues during play.
- Terminal keyboard controls work over SSH: select cues, type cue numbers,
  seek, change volume, add files with `Tab` path completion, or enter remote
  commands. Manual section 25.

### Remote protocol

- Changed: `TAKE <cue>` and `SELECT <cue>` from Companion, OSC, MIDI or
  Art-Net act only on existing cues. An invalid cue returns `ERR` with the
  deck and cue count, leaving the deck unchanged.

### Show files

- Changed: the first `SAVE` or `Ctrl+S` on a new show opens the save dialog;
  subsequent saves write to that file.
- Changed: `NEW` asks twice before replacing a never-saved show with cues.

### Companion

- Module 1.0.3: buttons follow Deckboy smoothly across networks, indicate a
  lost connection and reconnect automatically.
- Fixed an issue where a button naming its deck changed the focused deck.
- Fixed an issue where cue names containing quotes were displayed incorrectly.

## 2026-10-04 - v0.99.403 (lip sync for long shows, Web Monitor sources, readable themes)

### Web Monitor

- Changed: the browser player uses HLS with a shared picture/audio timeline,
  a short network buffer and automatic reconnection. Supports portrait and
  landscape phones, fullscreen controls and keyboard navigation.
- Uses native browser HLS where available, otherwise the bundled player;
  playback makes no CDN requests.
- New: Video Outputs > Source routes the programme, multiview, presenter view
  or another output to Web Monitor. Its card shows the current source.
  Remote: `WEBMONITOR SOURCE PROGRAMME|<output>`.
- Programme viewers target the same wall-clock moment, keeping phones,
  laptops and TVs within a few milliseconds while retaining sound.
- New: Low latency sends picture only, without buffering.
- New: Connections at once limits simultaneous browser requests. Default: 8,
  serving roughly 10-20 viewers.
- New: QR CODE in Web Monitor settings shows the address as a large QR code.
  Remote: `WEBMONITOR QR`. The code contains only the address; the phone
  still asks for the passphrase.
- When encoding cannot keep up, Web Monitor switches to a lighter encoder,
  then 720p, then 540p, and reports the change.

### Outputs

- Every stream and recording output gains the same Source choice.
- The multiview output follows the desk's arrangement, including windows,
  programme tile, labels and level meters, scaled to the output.
- Fixed an issue where streams, recordings and Web Monitor lacked deck audio
  on macOS and Linux. They now carry it as on Windows.
- Changed: Orientation uses a full-height control in Video Outputs.
- `VIDEO OUTPUT ADD` accepts `MULTIVIEW`, `PRESENTER` and `PROMPTER`.

### Playback

- Fixed an issue where picture and sound drifted apart during long shows,
  then caught up in a jump. Video now follows the sound card clock
  continuously, correcting differences smoothly.

### Patterns

- Swirl gains palettes (`classic`, `fire`, `ice`, `neon`, `mono`), colour
  bands, zoom, flow, a movable centre and reverse speed, in the inspector and
  remotely. Existing Swirl cues retain their appearance.

### Interface

- New: 8 splash scenes, shown in their own colours in every theme.
- Labels enforce readable contrast against the surface behind them in all
  30 bundled themes.
- Help notices use the theme highlight; warnings use its danger colour with
  a brief pulse. Notices also appear with interface animations disabled.
- `--contrast-check` renders every bundled theme with both notice kinds and
  reports insufficient contrast.
- Changed: narrow cue rows use one heading line and a full bottom line for
  their 5 toggles, growing taller as needed. Cue kind uses its icon when the
  word does not fit.
- Fixed an issue where the idle face returned only before the session's first
  cue. It now returns whenever nothing is live.
- Changed: timeline and show-loading animations use their earlier designs
  and critter positions.

## 2026-10-03 - v0.99.402 (Web Monitor network access and quality)

### Web Monitor

- Changed: network sharing selects an active private Ethernet or Wi-Fi
  address, binds only to it and reports when none is available. It no longer
  relies on the default route, which could select a VPN.
- Network sharing requires a passphrase of at least 8 characters; letters
  and symbols are accepted. Concurrent browser connections are limited.
- The firewall must allow the selected port on the private network.
  Web Monitor uses unencrypted HTTP: use a trusted LAN and do not forward
  the port to the public internet.
- New: maximum resolution of 720p, 1080p, 1440p or 2160p. Default: 1080p.
  Smaller programme pictures are not upscaled.

## 2026-10-03 - v0.99.401 (SDR colour and programme monitoring)

### Windows

- Fixed an issue where SDR colour or video range was not preserved on
  programme output. 8- and 10-bit SDR use source colour metadata while
  playing and paused; Main 10 SDR uses the cached NV12 path on D3D11 with
  its SDR transfer instead of an HDR transfer.

### Web Monitor

- Enabling Web Monitor includes programme picture and stereo sound. The
  main address opens the programme player; SOUND ON enables audio when a
  browser requires a click.
- Disabling Web Monitor also disarms the programme encoder.
- Individual output views remain at `/outputs`.

### Outputs

- Colour checks compare primary programme pixels against independently
  decoded 8- and 10-bit BT.709 SDR references, in limited and full range,
  while playing and paused.
- Checks also verify video and stereo 48 kHz audio in the web programme
  stream.
- The compositor remains SDR. Convert PQ/HLG sources to SDR before playout.

## 2026-10-02 - v0.99.400 (live looks, steady transitions, and a Swirl you can shape)

### Effects and transitions

- Changed: keying, grading and picture effects update the playing or paused
  cue immediately.
- Every transition preserves the outgoing cue's processed look, opacity,
  fit, crop, scale, rotation and layer corner pins.
- Push transitions move each picture once; wipes and iris reveal the next
  cue throughout the transition.

### Playback

- Main 10 SDR holds a steady picture between decoded frames.

### Sources and patterns

- Swirl gains live inspector controls for speed, twist, pixel density and
  colour. All 4 are saved with the show.
- Remote: `SWIRL` reports the settings; `SWIRL SPEED`, `TWIST`, `PIXELS`
  and `COLOUR` set them.
- Code sources use their editable render width and height independently of
  output resolution, and retain the last good picture during incomplete edits.

### Desk

- Changed: narrow cue rows give names and timers more room. When several
  usable columns cannot fit, decks use a full-width focused list.
- Changed: CLEAR immediately stops every deck, cancels queued takes and
  disarms output.
- Animated critters accompany timeline video/audio loading, previews, show
  opening, file conversion, imports, slide rendering and updates. Labels,
  page counts and measured progress remain visible.

### Audio and outputs

- Recordings and network outputs receive independently routed live-input
  audio.
- Programme metering shows integrated LUFS and true peak. Normalization
  offers -16, -23 and -24 LUFS targets.
- SDI sends scheduled video and audio with BT.709 conversion and 8- or
  10-bit packing.
- ST 2110 senders apply independent video and audio transport settings,
  bounded audio queues, source binding and clock reacquisition.

### Companion

- Traffic is bounded so a stalled controller cannot hold up playout.

### Release checks

- Required checks cover programme recording, every transition type, Main 10
  SDR playback, transport lifecycle and malformed clock packets.

## 2026-10-02 - v0.99.399 (text on every Mac, Windows decodes in-process, the web monitor, and a clicker that takes)

### Audio

- New: audio devices up to 128 channels per deck, with crosspoint routing
  to every channel. ASIO interfaces can be armed at 32, 64 or 128 outputs.
- Fixed an issue where deck output widths above 8 channels were not retained
  after saving and reopening a show.

### macOS

- Startup checks whether interface text reaches the screen and changes the
  drawing path automatically before showing the window if needed.
- Results are written to `deckboy-render.log`.
  `DECKBOY_RENDERER=software` forces software rendering from a terminal.

### Transitions

- Fixed an issue where a letterboxed cue snapped to full frame when a
  crossfade started. Letterbox bars now fade with the cue.
- Fixed an issue where transitions became cuts when output video used GPU
  decoding. All transition types now draw on that path.

### Desk

- Changed: `Page Down` and `Page Up` take the next and previous cues with the
  deck's transition, as TAKE does. They also work when a fullscreen output
  takes focus on the same screen.

### Web Monitor

- New: Settings > Network > Web Monitor shows any output live in a browser
  on a laptop, tablet or phone, with nothing to install.
- Starts locally; a switch enables network sharing and an optional PIN
  restricts access.
- Programme with sound provides picture and sound about 1 second behind
  the show. Any output can also stream to the `WEB` destination.
- Outputs consume no monitoring resources until someone watches.
- Remote: `WEBMONITOR`, `WEBMONITOR ON|OFF`, `SOUND ON|OFF`, `SHARE ON|OFF`,
  `PORT <n>`, `PIN <pin>|OFF`.

## 2026-10-01 - v0.99.398 (SRT feeds with their sound, grid warp, and warp you can find)

### Sources

- Fixed an issue where SRT cues played without sound. Picture and audio now
  use one connection and play together at the feed's incoming size. Channels
  imported from `.m3u` playlists also carry audio.
- New: Swirl pattern, after Pocket Test in the pattern picker. A slow spiral
  of melting pixel greens with a yellow crest, matching Deckboy's trailer,
  for holding screens or backgrounds behind lower thirds.
- Source commands accept full names with or without quotes:
  `NDICUE "WINDY (Graphics PC)"` and `NDICUE WINDY (Graphics PC)` both find
  the sender. This applies to every source verb that takes a name.

### Cues

- Fixed an issue where `CONTINUE FOLLOW` set to `from end` did not take
  the next cue when the current cue held its last frame. Hold remains the
  default.
- Fixed an issue where the desk stuttered when a MIDI file cue's
  port was held by another program. Deckboy retries every couple of seconds
  and opens the port when it becomes free.

### Remote protocol

- `STATUS` adds `audio_level=` for each deck: `0-100` on the VU scale.

### Outputs

- New: `GRID` in the warp toolbar, with `3x3` to `9x9` points. Drag points
  to map curved surfaces with smooth interpolation or folded surfaces with
  straight lines. Grid warp applies on top of the existing corner pin.
- Remote: `WARP GRID <n>`, `WARP GRID SMOOTH|STRAIGHT`,
  `WARP POINT <col> <row> <dx> <dy>`.
- The programme monitor's `WARP` button is sized for every interface scale.
  Settings > Video Outputs > Geometry adds a WARP section that opens the
  editor.
- The warp editor identifies whether it is editing the whole programme on
  an output or one layer's corner pin.

## 2026-10-01 - v0.99.397 (perspective layer mapping, levels and curves, and an arcade lower third)

### Desk

- New: Settings > About > REPORT A PROBLEM opens a GitHub issue prefilled
  with the version, platform and renderer backend. The operator can review
  and edit it; nothing is sent until they press Submit on GitHub.
- Fixed an issue where NMC IN & OUT and TALLY on Settings > Network, and
  WATCH FOLDER on Settings > System, could fall below the window with no way
  to reach them. Both tabs now scroll, as Video Outputs already did.
- Fixed an issue where the update-download indicator disappeared when
  switching away from Settings > System. It remains visible on every tab.
- Changed: File > New warns before discarding unsaved changes, including
  when the show is not live.
- Recent-show rows identify the containing folder as `in <folder>`.
- New splash scenes: beach bonfire and rooftop party, in the cycling rotation.

### Cues

- VideoSynth cues now have brightness, contrast, saturation and hue controls,
  matching Video, Image, Pattern, Browser, PiP and source cues.
- Fade cues can ramp brightness, contrast, saturation and hue, in addition
  to opacity, volume and the master dimmer.
- Adding a master cue from ADD A CUE opens the Dashboard's Tracker view
  to assign its targets.
- New: MOVE TO DECK... in a cue's right-click menu. Dragging still reorders
  cues within a deck.
- The preset picker adds TAKE DECK... and STOP DECK..., each with a picker
  of the show's playlists.
- Changed: ADD A CUE and the `PIP` remote command no longer create
  picture-in-picture cues. Existing PiP cues still load and play. A scaled
  layer from a second deck provides picture-in-picture with a full playlist.
- Fixed an issue where a master cue added remotely went to the focused deck
  when a tracker sequence was running. It now joins that sequence, as
  ADD STEP does.
- Fixed an issue where long text exceeded its available width on outputs
  and the main control-window preview. Text now fits both width and height.
- Fixed an issue where Fireside rain and snow did not fall downwards.

### Outputs

- New: layer corner-pin handles in the programme monitor. Focus a playlist
  layered on the output, press `WARP` and drag its four corners. Handles
  follow the cue's size and offset; `EDIT` switches between layer and output
  warp.
- New: Perspective layer mapping keeps straight lines straight and applies
  foreshortening without folding along the diagonal. New pins use
  Perspective; previously saved shows retain Linear mapping.
- Remote: `VIDEO OUTPUT LAYERWARP MODE linear|perspective`.
- Fixed an issue where selecting a layered playlist changed the focused
  output and programme monitor. Both remain on the layer's output, including
  while recording or streaming.

### Lower thirds and text

- New: Arcade lower third, with a pixel-font name, monospaced role, bordered
  box and hard drop shadow. A slow bob and slight tilt continue while it is
  visible, follow the cue's clock, support scrubbing and stay synchronised
  across outputs.
- New colour: `forest`, paired with a yellow accent for the Arcade look.
- Remote: `TEXTCUE BAR <colour>`, `TEXTCUE ACCENT <colour>`,
  `TEXTCUE SCALE <0.5-2>`. `LOWERTEXT` and `LOWERSUB` set the two lines
  of the lower third created by `LOWERTHIRD`.
- Fixed an issue where text edges were not clean on transparent frames,
  including lower thirds.

### Effects

- Fixed an issue where adding the first effect, grade or key to a live cue,
  or removing the last one, interrupted playback or delayed the change.
  The look now changes on the next frame; paused cues update immediately.
- New: Levels and Curves, the first two entries in the effect list. Levels
  provides midtones displayed as gamma, black point, white point and lift.
  Curves provides an S-curve or flattening on all channels or red, green or
  blue individually, with shadow lift and highlight roll-off.
- Both effects start neutral and support LFO modulation.

### Stage timer

- New: transparent backdrop and a GEOMETRY section to size and position
  the timer over another playlist's programme.
- Remote: `TIMER BACKDROP transparent | default | #rrggbb`.

## 2026-09-30 - v0.99.396 (text survives a second Mac, and a transition keeps its shape)

### macOS

- Fixed an issue where the entire interface could have no text on macOS,
  including Tahoe 26.6.1 on Apple Silicon (issues #7 and #6). Text now uses
  streaming textures, as image and video frames do. The issue persisted on
  a second Mac after the earlier Metal preference and label-cache changes.

### Diagnostics

- The GPU backend used by each window and any text-texture creation failure
  are always logged to `deckboy-render.log` in the state directory.
  No diagnostic flag or terminal is required.

### Transitions

- Fixed an issue where an outgoing cue adopted the incoming cue's scale,
  crop and offset as soon as a transition started. Each cue keeps its own
  geometry throughout; letterboxed cues no longer flash to full frame or
  the incoming cue's geometry.

### Interface

- Increased the brightness of soft text colours on nine themes: Virtual
  Boy, Famicom, Metroid, Ganon, Midna, GameCube, Super Famicom, Star Fox and
  Switch Neon. Soft labels now have greater contrast against panel tiles.

## 2026-09-27 - v0.99.393 (thirty-one languages, three new transitions, and the tracker you already owned)

### Sources

- Live-coded sources accept a fourth expression for alpha after red, green
  and blue, allowing transparent shapes over another picture.
- New editable presets: gem, gem cluster, flash, cloud and ghast.
  New expression: `noise(x, y)`.

### Effects and transitions

- New: Feedback Bloom, with hue turn, melt, zoom and swirl controls.
  Colour shifts and warping accumulate on each feedback pass, producing
  iridescent trails; best used over dark images.
- New transitions, selectable per deck or per cue: Shatter, Clouds and
  Ghastly. Shatter sends rotating shards out in waves with lit edges;
  `gems` and `glass` are aliases. Clouds rises through the frame, replacing
  the picture in its densest areas with a bright fringe. Ghastly desaturates
  to cold blue-grey, smears upwards and replaces the picture with rising wisps.

### Media

- New: SOURCE > Browse media... lists folders first, then playable files.
  Selecting a file adds it to the focused playlist and keeps the browser in
  the same folder. Type to filter.
- New: Settings > System > WATCH FOLDER. Each playlist can watch its own
  folder and import arriving files while the show runs. Imports wait for
  copying to finish; files are taken only once, and deleted cues stay deleted.

### Audio

- New: per-cue EQ band with frequency, gain, width and bell or either shelf shape.
  New bands start flat; stack three or four for a full EQ strip.
- Settings > Audio offers `44100`, `48000`, `88200`, `96000` and
  `192000 Hz`. The device, decoder, cue-chain filters and delays, and
  video clock all follow the selected rate.

### Remote protocol

- New: Settings > Network > vMix API serves the vMix HTTP API on port
  `8088` and text protocol on port `8099`, for existing Stream Deck
  plugins, Companion modules and touch panels.
- Each vMix input maps to a Deckboy cue, numbered across all playlists,
  including per-cue tally.
- New: `AVJUMP` on the control port counts stalls and playhead jumps.

### Outputs

- New: Settings > Video Outputs > Devices > KEY+FILL sends picture on one
  DeckLink card and a greyscale alpha matte on a second card selected as
  Key out. The output composites over transparency with premultiplied fill
  for hardware keyers.

### Windows

- LTC generation, LTC chase and timecode cues are now available; the required
  library is bundled.
- The encoder now offers HAP, HAP Alpha and HAP Q, with an ffmpeg build
  that supports encoding them.

### Playback

- Fixed an issue where heavy media held briefly and then rushed at the start
  of a cue. The playback clock now waits for a few decoded frames of headroom;
  the picture itself is not delayed.
- The pointer hides after `3` seconds without movement over the program
  monitor or an output window. Moving it makes it visible again.

### Interface and localisation

- Expanded the catalogues in the 31-language release to cover around 90% of
  drawn text: German, French, Spanish, Cuban Spanish, Italian, Dutch,
  Brazilian Portuguese, Polish, Danish, Finnish, Icelandic, Scots, Gaelic,
  Greek, Bulgarian, Russian, Ukrainian, Turkish, Japanese, Simplified and
  Traditional Chinese, Korean, Arabic, Hindi, Zulu, Lumeni, Klingon and
  Sindarin.
- Missing scripts use fonts installed on the machine.
  `--font-check <language>` reports whether a suitable font was found.
- Broadcast terms `TAKE`, `PROGRAM`, `NDI`, `SRT` and `OSC` remain
  English in every language.
- Navajo, Mohawk and Muscogee are marked `(unreviewed)` in the picker.
  No speaker has reviewed them; untranslated text remains English.
  Contributors can edit the plain-text language catalogues.
- Fixed an issue where language names were unreadable when the current
  language's font lacked their script. Entries now include an English name,
  for example `Japanese - 日本語`.
- Fixed an issue where the transition-style button showed garbled
  characters instead of its arrow.
- Fixed an issue where the activity indicator was hidden underneath its
  panel.

### Dashboard and documentation

- Documented the existing master tracker in manual section 11a:
  `Ctrl+D` opens the dashboard and TILES / TRACKER switches views.
  Steps run down the grid and playlists across it; each step can fire a cue
  on every playlist, with its own length, countdown and LOOP.
  `Page Up` / `Page Down` support a presenter's clicker.
- Added nine existing shortcuts to the `Ctrl+/` overlay, including
  `Ctrl+Enter` (take all decks), `Ctrl+Space` (play/pause all decks),
  `Ctrl+Shift+Space` (stop all decks) and `Ctrl+A` (select the playlist).
  The manual's key table is generated from the same list.

### Known issues

- DeckLink key-and-fill output has not yet been tested on hardware.

## 2026-09-25 - v0.99.379 (Companion module 1.0.2, and the animals stay off the picture)

### Companion

- Updated the module to `1.0.2`.
- Fixed an issue where variables were blank for playlists and outputs above
  `4`, although actions could address `16`. Every addressable playlist
  and output now has variables.
- Fixed an issue where tally and countdowns froze after a status request
  went unanswered. Polling now continues.
- Action text, including text from another module's variable, is sent as
  exactly one command.
- Added an in-module help page with connection troubleshooting.

### Interface

- Fixed an issue where theme creatures remained over the program monitor
  when a cue went live. They leave the idle monitor as soon as it is in use.

## 2026-09-25 - v0.99.378 (Presets, portals, and a lower third you can watch yourself make)

### Presets

- New: save the desk's current state and recall the whole show or selected
  parts.

### Sources and effects

- New: Portal source and transition. Neon-rimmed space blobs have transparent
  gaps for layering over another playlist; the transition opens them through
  the outgoing picture.
- New: Time cube stacks recent clip frames into a rotating volume. The front
  shows the current frame and the sides show time streaks. See-through
  renders the whole volume.
- New: geometry oscillators on width, height, X/Y offsets, rotation and all
  four crops. Controls match effect modulation: shape, rate or beats, depth,
  tempo lock and a drawable curve. Stored values stay unchanged; modulation
  applies when drawing.

### Lower thirds

- Name and role on a transparent frame, played from a separate playlist over
  another. Includes five looks, nine colours and eight entrance/exit styles.
- Fixed an issue where lower thirds were not visible in the program monitor
  or multiview when no output was armed. Both now preview them while editing.

### Outputs and audio

- New: per-output crossfader between any two entries in that output's stack.
  It uses the layer's blend mode: Dissolve fades out the outgoing side;
  other blends bring the incoming side over it.
- New: monitor one playlist on a chosen device while the room hears the
  show. A playlist can be excluded from the room and remain on the monitor.

### Dashboard

- The master tracker plays steps down the page across playlists, with
  editable dashboard buttons.

### Desk

- Fixed an issue where toggling NMC sync froze the app.
- Fixed an issue where a typo in a live-code cue closed the app.
- Fixed an issue where reading encoder status remotely conflicted with
  updates to the encode queue.
- Small windows now reduce the interface scale to fit.

### Linux

- Fixed an issue where builds in `build/linux` could not find their data
  folder.

## 2026-09-24 - v0.99.377 (Master cues as a tracker, and every button says what it is)

### Outputs

- New: `VIDEO OUTPUT LAYERWARP` sets a layer's corner pin with eight
  fractions clockwise from the top left, or disables it with `OFF`.
  Coordinates are relative to the layer's own rectangle and remain valid
  when it moves or resizes.
- Layer mapping applies to programme output, recordings, streams, NDI
  senders and secondary programme screens. Mirrored destinations composite
  the same mapped layers as their source.
- Added a programme-recording check that compares corner patches to verify
  the rendered pin.

### Dashboard

- New: Tracker view shows master-cue steps down the page and playlists
  across it. Each cell selects the cue that step fires from a list, exposing
  the sequence's existing per-playlist instructions.
- Open with `Ctrl+D`; switch TILES / TRACKER in the dashboard header.

### Interface and diagnostics

- Icon-only buttons fall back to a short label when their image is
  unavailable, including playlist `LOOP` and `ONCE`.
- New: `--image-check` checks whether the machine can draw interface icons
  and splash art. It verifies ffprobe and ffmpeg are reachable, checks that
  decoding returns a picture, and identifies the failing step.
  Complements `--font-check`.

## 2026-09-24 - v0.99.376 (Projection mapping end to end, and a monitor of your own)

### Outputs

- New: per-layer corner pins in addition to output warp, allowing several
  surfaces to be mapped from one projector. Layer corners are relative to
  the layer and retain their alignment when it moves or resizes.
- Fixed an issue where mapping controls could address a different output
  from the one showing the picture. Corner dragging, RESET, presets,
  copy/paste, edge blend, the WARP button's lit state, remote `WARP` and
  `BLEND` replies, and control-surface mapping status now use the
  destination output.

### Audio

- New: listen to one playlist on a separate monitor device while the room
  hears the show. Monitoring can follow the focused playlist or stay pinned
  to one. Switching is immediate without reopening audio devices or clicks.
- A missing named monitor device stays silent and reports its absence;
  it does not fall back to the room's device.
- Playlists can be excluded from the PA while remaining audible on the
  monitor, including playlists feeding a second screen.
- Both playlist switches are in the routing menu; choose the monitor device
  in Settings > Audio.
- Remote: `MONITOR` reads and sets monitoring and reports the audio engines'
  actual state.

## 2026-09-24 - v0.99.375 (A multiview you arrange yourself, and a window by the hearth)

### Multiview

- Changed: multiview windows can be assigned individually. Right-click a
  window to show the programme, any playlist or nothing, and to add safe
  areas (action `90%`, title `80%`) and an audio meter.
- Add or remove windows, or reset to one per playlist. Existing shows keep
  their layout until it is changed.
- Remote: `MULTIVIEW WINDOW` reads and arranges windows.

### Outputs

- The source-deck row now opens a playlist menu for direct selection.

### Sources

- Fireside adds garden, rain, snow and sea views through a window on the
  hearth wall. Choose one in the cue's FIRESIDE row; it uses the fire's
  coarse grid and leaves the fire unchanged.
- `--pattern-dump fireside:snow` renders a hearth view to a file without
  opening a window; the other views can also be dumped.

### Desk

- Changed: the `-` beside the playlist tabs arms in red on the first press
  and removes the playlist on the second.
- Fixed an issue where playlist play mode and layer level became hard to
  read in narrow columns. Each now has its own footer space.

## 2026-09-23 - v0.99.374 (Super Deckboy properly: every playlist on its own output, a walk-up sting)

### Show files

- Changed: projection mapping is stored per output, and each layer stores
  its position and blend mode. Existing shows migrate on load and retain
  their alignment and layers.
- Older Deckboy versions cannot read either change from shows saved by
  this version.

### Outputs

- Each output has its own playlist layer stack. A camera and lower thirds
  can share one output while another shows the camera clean.
- The routing menu shows each output's full stack, with an insertion point
  between each pair of layers.
- Warp and edge blend apply per output, so a playlist can feed a keystoned
  projector and a clean stream simultaneously.
- New: multiview in the control window and as a separate output type for
  another screen. Each playlist tile shows its routing and layer fader.
- Fixed an issue where recordings did not capture the programme.

### Audio and MIDI

- A cue can send the same audio to several devices simultaneously, in
  addition to the crosspoint matrix's channel routing within one interface.
- New: MIDI file source. Drop a `.mid` file into a playlist and select an
  output port. Playback follows the cue transport, including scrubbing,
  pause and loop.
- New: generated walk-up sting with pitch, length, sweep and body sliders.
  It ends automatically and can run in a cue sequence like a clip.

### Sources

- New: Text source for title cards, scrolls, crawls and wobble, animated
  from the cue transport.
- Added thirteen engineering test patterns and a free downloadable kit.

### Desk

- Playlists can be added and removed from the playlist strip, each with
  independent audio.
- The dashboard has a bar button; tiles can be deleted, and a master cue
  can be assigned to a tile in one press.
- Inspector rows accept presses across their full width.
- `show in explorer` selects the media file.
- Fixed an issue where a cold file did not start cleanly on its first play.
- `Space` controls play/pause; GO advances through standby cues.
- Restored animals in the playlist.

## 2026-09-22 - v0.99.373 (EXPERIMENTAL - a cue list that is a program, and a deck that speaks)

Pre-release: these additions have not been tested in a real show; run alongside your trusted version.

### Cues
- New: per-cue pre-wait, post-wait and continue mode. A cue can wait before
  starting and start the next cue when it begins or ends.
- New: STANDBY pointer, independent of selection. `GO` fires the standby cue
  and advances the pointer; selection determines which cue you inspect.
- New: TARGET cues start, stop, pause, resume, load, arm or disarm another
  cue on any deck.
- New: FADE cues ramp a deck's picture level, deck volume or master dimmer
  to a value over a duration. Linear, eased and S curves; optional stop at
  the end of the fade.
- New: MASTER cues fire an assigned cue on several decks at once.
- New: disarm any cue without removing it or its settings. `GO` skips
  disarmed cues; their rows are dimmed.
- New: MIDI cues send notes, control changes, program changes, MIDI Show
  Control `GO`/`STOP`/`RESUME`, or custom bytes. These complement the
  existing MIDI, MSC, OSC, Art-Net and timecode inputs.
- New: Network cues send OSC, a UDP datagram or a TCP line.
- New: Timecode cues start, stop or jam the LTC generator.
- New: DMX cues send Art-Net channel levels with a fade time, e.g. house
  lights to 20% on cue 14.
- New: Script cues run Deckboy protocol lines. One cue can fire a master,
  send MIDI, jam timecode and send a message to a media server.
- New: AUDITION plays a cue in the control window without changing outputs.
- New: PRELOAD racks a cue paused with decode running and keeps it off air,
  ready to take without decoder startup.

### Desk
- New: CHECK, beside RELINK, counts show faults and steps through them:
  missing media, goto destinations pointing to deleted cues, missing master
  or target destinations, MIDI or DMX cues unable to build a message, and
  network cues without a destination.
- Added loading indicators for jobs that previously appeared frozen.
- The playlist scrollbar can be dragged; the mouse wheel scrolls 3 rows.
- The update check reports what is blocking it.

### Outputs
- Fixed an issue where every output showed deck 1 regardless of its
  assigned deck. Outputs now show their host deck.
- Add an output and choose its deck from the Video Outputs card.

### Audio
- New: per-cue crosspoint matrix in the inspector. Route left and right
  audio to up to 64 device channels, with gain at each crosspoint.
- Sources routed to the same channel sum, allowing mono fold-down.
  Supports routing to Dante Virtual Soundcard and large ASIO interfaces.
- Cues without a matrix retain their existing routing.

### Sources and patterns
- New: TEXT source for title cards, holding slides and crawls as the deck's
  picture, rather than an overlay. Fade-in, typewriter, upward credits,
  ticker crawl and breathing motion follow cue transport, including scrub
  and pause. Text size is a percentage of the raster, preserving relative
  size between 1080 and 2160 outputs.
- Changed: FIRESIDE moves from test cards to its own SOURCE entry.
  Controls set fire intensity from embers to roaring and how much it throws
  off; the fire continues to surge and settle at every setting.
- Added 13 test patterns, also available on the LED page and in the site's
  free kit: numbered panel map with tile pixel origins, moire 1:1, dark
  detail, uniformity, banding ramps, safe areas, boresight, PLUGE, greyscale
  steps, convergence, multiburst, and 10% and 50% windows.

### Companion
- Updated the module to base 2.x.

## 2026-09-20 - v0.99.372 (a second press before the show goes dark, and Companion 5)

### Desk
- Changed: NEW requires a second press when an output is armed or a deck
  is running. The first press displays a warning banner, matching the guard
  for deleting a live cue; with nothing on air, one press still opens an
  empty show.
- NEW remains beside OPEN on the toolbar and empties both decks and disarms
  every output. `Ctrl+Z` restores the show with outputs left disarmed.

### Companion
- Updated to `@companion-module/base` 2.x and Node 22 for Companion 5.
- Presets are grouped into sections in the preset browser. Actions,
  feedbacks, variables and transport retain their existing behaviour.
- Companion 4.2 and earlier cannot load this module; use the previous
  module zip with those versions.

### Remote protocol
- Changed: `PATTERN ADD` and `PATTERN SET` return an error naming an
  unrecognised pattern ID, rather than reporting success without making
  the cue.

## 2026-09-19 - v0.99.371 (plugins at the right level, and instruments you can play)

### Audio
- Fixed an issue where hosted effects distorted and hosted instruments were
  inaudible because plugin input was above full scale and output was too
  quiet. Plugins and the cue chain now use matching full-scale levels.
- New: play hosted instruments from the computer keyboard, a MIDI keyboard
  or a network controller, using the same inputs as the built-in chip
  synth. Add a Plugin effect to a tone cue and select an instrument.
- Fixed an issue where effects, bends and plugin slots appeared in a tone
  cue's inspector but did not process its generated audio.

### Remote protocol
- New: `TONECUE` creates a chip-synth cue from a controller.

## 2026-09-19 - v0.99.370 (your own plugins, in the cue's chain)

### Audio
- New: VST3 hosting in the per-cue audio chain. Add a Plugin effect, choose
  an installed plugin and arrange it alongside built-in effects.
- Plugin parameter rows use the plugin's own names. Other plugin settings
  are saved with the show.
- Plugins open when a cue is prepared, outside audio processing. A plugin
  that exceeds its audio-block time budget is removed from the chain and
  reported to the operator.
- When a plugin is missing, its slot, name and settings are retained and
  the missing plugin is reported.
- New: `--plugins` lists installed plugins and search locations.
  `--plugin-chain-check` runs a plugin in a cue chain and measures whether
  it and its controls change the sound.
- Fixed an issue where Deckboy could not start without an audio device.
  Cues and video outputs now run; the missing device is reported once.
- Tone cues carry an audio chain. Audioprint and the Audio LFO can read
  generated cues as well as files, allowing generators to drive picture
  effects and pass through the audio chain.

### Remote protocol
- New: `AUDIOFX <slot> PLUGIN <name>` for Companion control.

### Effects
- Optimised Kaleidoscope by reusing its fold map and Pixel Sort by computing
  each sorting key once per pixel. Picture unchanged; more headroom at 4K.

### Sources
- Fixed an issue where a window cue remained black when the source window
  stopped redrawing. Capture requests a redraw, then falls back and reports
  the fallback if no picture arrives.

## 2026-09-18 - v0.99.369 (a desk you can read at a glance)

### Interface
- Fixed an issue where inspector and settings toggles used the same colour
  for on and off in half the bundled themes. Loop, hold, fade, mute and
  other two-state controls now show distinct states in every theme.
- Enlarged the playlist scrollbar and its click target to follow interface
  scale. The loop icon stays inside its button; the transition style row
  aligns with adjacent rows.
- Changed: the initial window size follows display scaling, including 125%
  and 150%, keeping the bottom bar and MENU visible without resizing.
- The MENU button retains its gear icon. The wall clock is named Eddie's
  Clock.
- Pattern creation errors now name the requested pattern instead of only
  reporting `pattern: invalid`.

### Linux
- Fixed an issue where the AppImage could not run on Ubuntu 22.04.
  All bundled libraries now target that baseline, checked on every build.

## 2026-09-18 - v0.99.368 (window cues, tidied and quickened)

### Sources
- Fixed an issue where captured windows' rounded corners and unpainted web
  page edges left white or grey pixels around dark cues. Unpainted page
  areas are black.
- Changed: window capture runs at 60 fps instead of 30 fps when the window
  is small enough to sustain the output rate, avoiding repeated frames.
- Small windows are captured at their own size rather than enlarged before
  reaching the deck. For a 960x540 window on a 4K output, combined capture
  and app CPU use fell from about 225% of one core to 45%.

### Remote protocol
- Fixed an issue where requesting a camera or window without a name returned
  `OK` but added nothing while waiting for a picker. The command now returns
  the available sources for selection from a controller or script.

### Outputs
- Windows: Spout send and receive verified end to end, both sending the
  programme to another app and taking another app's Spout output as a cue.
- macOS: Syphon sends only. Receive is explicitly described as unsupported,
  rather than pending.

### Linux
- Removed host-provided libraries from the AppImage.
- Added an application description and screenshots for software catalogues.

### Interface
- Fixed an issue where MENU appeared as an ellipsis at interface scales
  above 1x, including 150%.

## 2026-09-17 - v0.99.367 (cues that stay where they belong, and sound that bends the picture)

Includes the changes since v0.99.362.

### Sources
- Windows: browser cues render directly into the programme output without
  opening a window over the desk. Page size is independent of display
  scaling. Use the inspector to scroll, click through a cookie banner or
  open the hands-on window for login.
- `SOURCE > Window` opens the window picker beside the button.
- Windows: window capture uses the window's full-resolution picture,
  independent of display scaling. Capture follows moves and resizes,
  excludes overlapping windows and captures static pages.
- Missing source windows are reported by name instead of producing a
  dark cue.

### Effects
- New: DATABEND processes picture data through an audio delay with feedback,
  filter and wavefolder, then draws the result. Live controls require no
  media preparation.
- New: AUDIOPRINT draws the deck's waveform down the picture and displaces
  each line horizontally with the same audio signal. Combine it with
  DATABEND and an audio-following parameter for interacting sound and
  picture effects.
- Added 8 audio bends, including one driven by the picture.
- Fixed an issue where SHATTER did not break the picture immediately after
  being added. Shard size now has an immediate visible effect.

### Outputs
- All downloads include the NDI sender. Install the free NDI runtime to
  send programme output over the network.

### Recording
- Fixed an issue where recorded audio did not stay aligned with its picture
  across recording duration and frame rates.
- Recordings retain every sample played by the decks, including audio
  between video frames and the final audio when a take is stopped.
- Pocket Test recordings include the sync beep with the flash, allowing
  end-to-end sync measurement from the recording as well as live output.

### Interface
- Reduced repeated interface drawing. Idle control-window CPU use is about
  one third of its previous level.
- Renamed the settings button to MENU.
- Empty playlists show shortcuts: `I` to import, `P` for a pattern, or
  drag media into the list.

### Companion and remote protocol
- Fixed an issue where Companion LFO buttons did not drive the selected
  parameter.
- Commands that cannot run, including requests for nonexistent decks or
  features absent from the build, return an error and reason instead of
  `OK`.
- macOS and Linux: connected controllers receive command replies immediately.

### Fonts
- `--font-check` accepts a language, e.g. `--font-check ja`, and reports
  whether this machine can draw it.

## 2026-09-14 - v0.99.366 (the font check can tell letters from boxes)

### Fonts
- Fixed an issue where `--font-check` passed fonts that drew only missing
  character boxes. It now compares two equal-length strings; identical
  boxed output reports `GLYPHS NONE` and fails the check.
- New: `--font-check <language>` selects the language and the font the
  interface would use before testing. Accepts any offered language code,
  including `ja`, `ar`, `hi`, `ko` and `zh-Hans`; previously only English
  was tested.
- The check uses each language's name in its own script as the sample.
  Languages absent from bundled fonts use the system font named by their
  catalogue; Latin coverage alone no longer passes a check for another script.
- Verification caught every tested bundled face lacking the requested
  script, despite all of them drawing boxes. All 6 languages requiring a
  system face passed on a machine with those fonts installed.
- The timecode face is exempt from language checks: it keeps its counter
  and readout font instead of switching to the language's prose font.

## 2026-09-14 - v0.99.365 (a recording hears what the room hears)

### Recording and streaming
- Fixed an issue where recorded audio led the picture by the sound device's
  queued-audio duration. The lead was constant, independent of source format
  and recording start time, at roughly 7 frames before this change.
- Audio supplied to recording, streams and NDI now follows samples played
  by the device, using its reported queue depth without a fixed or
  machine-specific delay.
- At 25 fps, a clip with simultaneous once-per-second white flashes and
  tone bursts measured audio offsets of -275, -307 and -275 ms before
  (mean -286 ms), and -189, -171 and -164 ms after (mean -175 ms).
  Negative values mean audio is early.
- A second machine, using a different clip and measurement method, recovered
  157 ms versus 111 ms on the first. The correction varies with the device
  and driver queue.
- Live output is unchanged: its picture already follows played audio.
  During verification it measured 20 ms closer to sync than another player
  through the same capture rig.
- Fixed an issue where a stopped take lost its final fraction of a second
  of audio. Pending audio is released when playback ends.

### Known issues
- About 4.5 frames of recorded A/V offset remain: 4.51 frames across 9 runs
  on one machine and 4.4 on another, steady from 25 to 60 fps. GPU frame
  readback arrives several frames after drawing; recorded audio is not yet
  delayed to match.

## 2026-09-14 - v0.99.364 (a recording keeps time with itself)

### Recording
- Fixed an issue where recorded audio ran about 3.3% slow when late video
  frames were repeated to maintain constant frame rate. Each repeated
  picture also repeated its audio, causing over 2 seconds of drift per
  minute at about 1 repeated frame in 30.
- Each written frame now receives fresh, consecutive audio. Sample counts,
  frame counts, durations and dropped-frame checks had appeared correct
  despite the duplicated audio content.
- Marker-clip timing ratios before and after, where 1.0000 is exact sync:
  25 fps at 640x360, 1.0332 to 1.0025; 50 fps at 640x360, 1.0340 to 0.9990;
  60 fps at 640x360, 1.0387 to 1.0015; 25 fps at 1080p with Grain Flow and
  Caustics, 1.0331 to 1.0025. Remaining variation reflects measurement
  quantisation to frame boundaries.
- The effect was worse at 60 fps than at 25 or 30 fps. The label cache in
  v0.99.363 had already reduced late frames and repeats by lowering
  main-thread work.

### Streaming
- Streams were unaffected because they do not repeat pictures. Streaming
  now uses the same audio calculation as recording.

## 2026-09-14 - v0.99.363 (the interface stops re-drawing what has not changed)

### Interface
- Cached rendered labels by window renderer, font, text and colour.
  Unchanged labels reuse their textures; unused labels and reloaded fonts
  release the cache.
- Previously, 312 text-drawing sites recreated labels each frame, often in
  cue and settings loops at 60 fps: roughly 20,000 allocations per second.
  Text measurement was already cached; rendered text now is too.
- `--ui-profile` reports label-cache entries, memory use, hit rate and
  rasterisation failures every 5 seconds.
- Fixed right-to-left splash font setup after interface-scale changes.
  The headline font now loads with the other fonts before direction is
  configured, avoiding use of the previous, freed font. Left-to-right
  interfaces were unaffected.

### Known issues
- Missing interface text on one Mac (issue #6) remains unverified on the
  affected machine. Panels, icons, images and colours drew correctly.
  Reduced text allocation addresses a suspected cause; it is not a confirmed
  fix. macOS already switched to the supported Metal backend in v0.99.361.

## 2026-09-14 - v0.99.362 (an audio cue makes a sound)

### Audio
- Fixed an issue where AUDIO cues played silently through speakers and
  recordings while showing Playing, advancing position and valid duration,
  with a dead VU meter and no error. Audio-only cues with 1x1 probe
  dimensions are no longer rejected by video dimension rounding.
  Audio cues of every format now play and record.
- Added a 35 Hz high-pass filter to chip-synth pulse voices for DC blocking,
  matching the original chip's output stage. The offset previously consumed
  about 8% of headroom and caused thumps when notes started or stopped.
- A 12.5% duty pulse's measured mean changed from -2630 to 1.9; triangle
  bass is unchanged.

### Recording
- Fixed an issue where recording a slide, graphic, audio cue or paused clip
  repeatedly reported `RECORDING PICTURE STALLED` and put the output into
  an error state.
- The stall check now requires a picture expected to move, waits 3 seconds
  instead of 0.5 seconds, and reports once instead of every second.

## 2026-09-14 - v0.99.361 (the cue you took is the cue you see)

### macOS
- Fixed an issue where interface text was missing on macOS 26 while panels,
  icons, theme colours and the splash drew correctly. macOS now uses Metal
  instead of deprecated OpenGL; the previous backend worked on macOS 14
  and 15.

### Fonts
- New: `--font-check` opens every font at interface sizes, checks rendered
  ink and agreement between measured and drawn text, and names failed steps.
- Added per-window renderer reporting. Failed text textures are retried
  and logged.

### Playback
- Fixed an issue where taking a still cue after another live cue left the
  previous picture on the output and presenter view, while the cue name,
  notes, slide dots and both timers updated. First takes, repeated takes
  of the same cue and video playback were unaffected.
- Fixed an issue where older AVI files with packed B-frames displayed video
  about 170 ms behind audio because the first frame timestamp was 4 frames
  late.
- Fixed an issue where a bad timestamp intermittently froze the picture
  for 1–2 seconds.

### Cues
- PowerPoint `.pptx` imports retain per-slide fades, pushes, wipes, dips
  and irises with their durations, plus timed slide advances. These were
  previously lost during PDF conversion.
- Keynote decks exported as `.pptx` use the same import.

### Interface
- New: playlist scrollbar with draggable rail and thumb. Thumb size shows
  the visible proportion of the list; previously navigation was by mouse
  wheel in 36-pixel steps.
- Changed: the output's Shows control is a dropdown, exposing presenter
  view and prompter choices.
- Removed the minus sign from the timeline's REMAINING readout; playlist
  countdowns retain it to indicate counting direction.
- Fixed an issue where the first timeline ruler timestamp overlapped VIDEO.

### MIDI
- Fixed an issue where MIDI timecode quarter-frame messages were discarded
  on Windows and macOS and MTC was described as Linux-only. Any MIDI input
  can now chase timecode.

### Companion and Stream Deck
- The Companion module is included in release downloads.
- Changed: Stream Deck plugin ID from `com.deckboy.streamdeck` to
  `com.utopian-academy.deckboy` for Elgato Marketplace requirements.
  Published Marketplace IDs cannot change.
- Reassign Stream Deck keys once: install the new plugin, drag its actions
  onto the keys and remove the old plugin. Other behaviour is unchanged.

### Documentation and checks
- Added a screen check usable from a phone at a venue.
- The manual now lists all 13 existing transitions: cut, crossfade, dip to
  black, dip to white, push left/right/up/down, wipe left/right/up/down,
  and iris. No transition behaviour changed.
- Added 7 existing manual audits to CI, including 2 checks whose accepted
  issue counts can only decrease, plus a check for saved values changing
  after reload.

## 2026-09-13 - v0.99.359 (the rings come back)

### Video Synth
- Fixed an issue where Rings became a flat colour a few seconds after take:
  white on Vapor, pastel on NES and orange on Fire. Bands now persist at
  every palette, mirror and speed setting.
- Fixed an issue where the brightest posterised band clipped towards white
  instead of using the palette's top colour. Most visible on Rings,
  Diamond and Grid.

## 2026-09-13 - v0.99.358 (a synth stays a synth)

### Cues
- Fixed an issue where reopening a show changed a chip-synth cue into the
  channel-walking line-up tone, retaining its name and settings but leaving
  it unable to play notes.
- Fixed an issue where reopening a show changed Video Synth palettes EGA,
  C64, Game Boy, CGA, NES and Vapor to Mono.
- Added a source check to verify saved choices remain supported as option
  lists grow; the palette list currently has 11 entries.

### Audio
- Fixed an issue where notes always reached the first live deck when two
  decks were running. Notes now go to the focused deck.

### Remote protocol
- New: `CHIP` controls 2A03 timbre, complementing `SYNTH` for Video Synth.
  `CHIP VOICE pulse|triangle|noise`;
  `CHIP DUTY eighth|quarter|half|threequarter`;
  `CHIP NOISE short|long`; `CHIP ENV <attack> <release>`;
  `CHIP QUANTISE on|off`.
- Bare `CHIP` returns the current timbre. Changes apply during held notes.

### Interface
- Added 4 splash images, bringing the colour rotation to 27.

## 2026-09-12 - v0.99.357 (the audio chain reaches Companion)

### Companion
- New: 5 audio-chain actions: add, amount, bypass, remove and clear.
  These expose the existing `AUDIOFX` remote control alongside picture
  actions `FX ADD`, `FX AMOUNT` and `FX CLEAR`.
- Audio amounts and parameters use percentages, matching `AUDIOFX` and
  the inspector. Picture actions retain the 0–1 units used by `FX`.

## 2026-09-12 - v0.99.356 (a cue has a sound as well as a look)

### Audio
- New: per-cue audio chain directly below EFFECTS in the inspector.
  Click an effect name to choose its kind, set its amount, use `B` to
  bypass while retaining settings, and use arrows to reorder. Processing
  order changes the sound.
- Added 14 effects: High Pass, Low Pass, Tilt EQ, Compressor, Gate, Delay,
  Reverb, Width, Binaural, Picture, Placement, Seam, Frame Lock and Suspend.
- Picture: brightness opens the filter and darkness closes it; movement
  opens it further, linking the sound to the cue's picture.
- Placement: picture position sets sound position. Shrinking the picture
  reduces treble, width and level; the far ear receives delay, head shadow
  and reduced level.
- Seam: reduces treble and adds a short room over the final seconds,
  leaving level unchanged so cue fades remain independent.
- Frame Lock: stutters in grains of 1, 2 or 4 video frames, aligned to
  frame boundaries rather than musical tempo. One frame at 23.976 fps is
  41.708 ms.
- Suspend: crossfades and repeats the last moment of audio for the duration
  of a hold, retaining room tone, audience sound, rain or hum.
- The 5 cue-aware effects pass audio through unchanged and explain when
  their input is unavailable: e.g. Frame Lock on an audio cue, Seam on an
  open-ended cue, or Picture on a cue without a picture.
- Audio-chain edits apply to every selected cue, as gain, pan and mono
  already do. New effects start with audible settings; Delay and Reverb
  use sends, adding to the unchanged dry source.
- Chains save with the cue. Older shows load unchanged with no audio chain.
- New: `--audio-fx-check` tests every effect with a speech-shaped signal
  and reports level, peak, low/high spectrum changes, inter-word noise
  floor and any sound remaining after the input stops.

### Remote protocol
- New: `AUDIOFX` reads the chain; `AUDIOFX ADD <effect> [amount%]`
  appends; `AUDIOFX <slot> <amount%> [a% b% c% d%]` sets values.
  Also supports `BYPASS`, `OFF` and `CLEAR`. All numbers are percentages,
  matching the inspector.
- `HELP ALL` lists `RENAME` and includes itself in the command count.

### macOS
- Measured on an M4: 10 seconds of 4K30 video used 0.46 seconds of CPU with
  hardware decode, versus 5.48 seconds in software, about 12 times as much.
  The previous ffmpeg subprocess path achieved 20 fps at that raster.
- VideoToolbox frames pass directly into Metal textures without CPU
  download.

### Diagnostics
- New: `--decode-bench <file> [seconds] download` retains hardware decode
  but requests packed CPU frames, separating decode cost from frame
  download cost.

### Interface
- Fixed an issue where the cue inspector waveform overlapped the preview.
  The preview and waveform now occupy separate areas; the thumbnail box
  scales with the interface. At 1.5x the strip previously occupied over
  half the box.
- Waveforms now show peak as an outline and RMS as a bright body in each of
  512 buckets. Peak-only waveforms appeared nearly solid on long cues:
  an 11-minute cue placed 1.3 seconds in each bucket, whose peaks were
  within a few dB of the whole file's maximum.
- Fixed an issue where effect amount and parameter `-` and `+` buttons
  did nothing while value scrubbing worked.
- Added 13 splash scenes and JPEG support alongside PNG. The new art uses
  15 MB instead of 44 MB, with no visible difference at 1:1. At the splash
  size, PNG was larger than the source and about 3 times a high-quality
  JPEG; the art fills the background behind a translucent, tinted card.

## 2026-09-12 - v0.99.353 (zero-copy decode on macOS -- written, not yet measured)

### macOS
- New: VideoToolbox frames backed by IOSurface pass directly to Metal
  textures without CPU download, pixel conversion or re-upload. This
  removes the system-memory round trip that accounts for most of the
  cost at 4K.
- Metal devices can wrap the same surface directly. Unlike Windows, the
  decoder need not share the renderer's device or copy each frame into
  another GPU texture.
- Unsupported surface formats, including 10-bit, retain the CPU download
  path. This avoids assuming every hardware format can be wrapped, an
  assumption that previously rendered 10-bit HEVC green on Windows.
- `--decode-bench` now reports whether a frame actually avoided copying
  on macOS as well as Windows.
- Fixed a macOS link failure by linking CoreVideo.
- Subsequent M4 measurements are recorded in v0.99.356.

### Stage timer
- New: typeface mode alongside the existing seven-segment and blocky
  faces. Select a `.ttf` or `.otf` in the cue inspector, or use
  `TIMER FACE typeface` and `TIMER FONT <path>`.
- Clearing the font uses the bundled app face. Existing defaults remain
  unchanged; seven-segment and blocky render identically across machines.
- The message line uses the selected face. Typeface mode preserves mixed
  case and accents without the built-in 5x7 face's uppercase conversion
  and 40-character limit.

### Interface
- Fixed an issue where the program-monitor picture overlapped the LIVE
  badge and output caption above 100% interface scale. Picture insets now
  follow the scaled badge and caption.
- Added a recessed bezel, corner ticks and a fine dot field around the
  monitor, outside the programme picture.

## 2026-09-12 - v0.99.352 (IPTV channel lists)

### Cues
- New: import IPTV `.m3u` channel lists as one stream cue per channel.
  Cue names come from entries; group titles go into searchable cue notes.
  HLS URL playback was already supported.
- `.m3u8` files containing any `#EXT-X-` tag are treated as one HLS
  stream, rather than importing each segment as a cue. Other lists are
  read as channel lists.

## 2026-09-12 - v0.99.351 (a teleprompter)

### Outputs
- New: prompter output with large scrolling text, a fixed reading line,
  pace in lines per minute and mirroring for teleprompter glass.
  Assign its display and arm or disarm it with the show.
- With no separate script, the prompter reads live-cue notes, matching the
  presenter view. A supplied script supports talks without slides.
- The active line uses full brightness; other lines are dimmed.
  Reading markers are wedges in the margins, outside the words.
  The final line stops on the marker instead of scrolling off screen.
- Controls are available in Settings for the prompter output.

### Remote protocol
- New: `PROMPTER RUN`, `STOP`, `TOP`, `SPEED`, `SCROLL`, `SIZE`,
  `LINE`, `MIRROR` and `SCRIPT`. `SCROLL` jogs by whole lines.

### Playback
- New: in-process hardware decode on Linux through VAAPI and on macOS
  through VideoToolbox, alongside Windows D3D11VA. Machines without a
  supported hardware device fall back to software.
- Frame copying is still avoided only on Windows in this version, where
  the decoder shares the output renderer's device.
- `--decode-bench` reports the decoder actually used. `--no-hw-decode`
  or `DECKBOY_NO_HW_DECODE=1` forces software for comparison using the
  same binary and footage.
- On a 2015 Intel iGPU, VAAPI used about 10% less CPU for 1080p H.264;
  hardware decode was slower than software at 4K on the same chip.
  Results depend on the machine.

### Interface
- Fixed an issue where the cue inspector displayed `loading preview...`
  indefinitely for patterns, timers and tones with no still to load.
  The message now appears only during an active load.

### Documentation
- Added screenshots of the desk using built-in patterns and of presenter
  view. Presenter view is listed as an available feature instead of a
  roadmap item.
- Reconciled contradictory statements about signing in the README and
  roadmap.

## 2026-09-12 - v0.99.349 (arrange the presenter screen yourself)

### Presenter view
- New: ARRANGE in the program-monitor header for a focused presenter output,
  in Settings, or through `PRESENTER ARRANGE`. Move any of the 4 panels
  by dragging; resize from a corner.
- The arrangement preview preserves the output aspect ratio and snaps
  panel edges to its visible grid. Editing starts from the current named
  layout; PRESETS restores a named layout.
- Named layouts reflow when panels are disabled. Custom layouts retain
  the positions you set.
- New: `PRESENTER PANEL <live|prev|next|notes> <x> <y> <w> <h>` positions
  a panel in percentages.
- Notes now scroll beyond the former `... more below` marker. Clicker
  forward scrolls through the current build before advancing to the next
  one, with eased motion and fades at edges hiding more text.
  `NOTESTEP SCROLL <rows>` scrolls manually.
- New: Notes take adjusts the share of the screen given to notes in every
  layout. Live, previous and next pictures can each be disabled; disabling
  all 3 gives notes the full screen at the chosen text size.
- WIDE shows a large live picture, previous and next beside it, and notes
  below. FILMSTRIP puts the 3 pictures above large notes. NOTES prioritises
  text with pictures in a narrow strip.
- Every panel can be disabled independently. Notes have their own size;
  background, ink and accent are customisable. Intermediate shades follow
  these colours, retaining readable secondary ink on white backgrounds.
- Controls are in `Settings > Video Outputs > Screen`, shown only for
  presenter outputs, and available through `PRESENTER` remote commands.
- Notes split on a line of `---`. All parts through the current build
  remain visible: current text at full brightness, earlier parts dimmed,
  with scrolling to keep the current position in view.
- When enabled, `Page Down` advances through remaining builds before the
  slide; `Page Up` steps backwards. `NOTESTEP` provides remote control.
- Changed: PREVIOUS shows the slide last displayed, including after jumps,
  rather than the cue immediately above the live cue in the list.
- Added rounded cards, pill captions, build dots and a bottom slide strip
  highlighting the live slide.
- Fixed an issue where long note lines lost their final word to an ellipsis.
  Notes now wrap at their actual drawing width.

### Cues
- New: split notes into one cue per part from a cue's right-click menu or
  `SPLITNOTES`. Each cue retains the same slide and its own note chunk;
  only the first fades in, so NEXT advances without a picture blink.
  Parts become individually addressable by cue number, timecode and Companion.
- PowerPoint `.pptx` imports now read embedded speaker notes. PDFs also
  pick up notes from an adjacent PowerPoint file, including paired PDF and
  `.pptx` exports from Google Slides; no hand-written sidecar is required.
- Notes were read from 80 slides in a 109-slide deck in a fraction of a
  second, without adding a build dependency.
- Slide-import progress now shows miniature slides filling in as pages
  render, with the newest slide animated as it arrives.
- Fixed an issue where multiline notes did not survive save and reload.

### Interface
- Fixed an issue where Orientation displayed a corrupted degree sign.
  It now reads `0 deg (Normal)`.
- Encoding checks now fail the build on this class of text corruption.

## 2026-09-12 - v0.99.346 (a presenter view, and notes that come with the deck)

### Outputs
- New: presenter view output showing the live slide, next slide, live-cue
  notes and time on a separate display. Uses the existing output display
  picker, fullscreen, arming and health reporting.
- Independently show or hide the previous slide, next slide, notes, clock
  and timers. Includes 3 layouts and custom background, ink and accent
  colours.

### Cues
- New: note builds split on a line of `---`, advancing notes without
  changing the slide.
- Optionally, NEXT advances through remaining note builds before taking
  the next cue, supporting slide clickers.
- PDF imports read per-slide notes from adjacent `.pdfpc` files, as used
  by LaTeX and Beamer, or `.notes.txt` and `.notes.md` sidecars.
  `### 1` begins slide 1's notes; `---` splits builds within them.

### Documentation
- Corrected platform support: Spout output works on Windows; Spout input
  and Syphon are not built in this version.
- Clarified that macOS and Linux use CPU decode because the in-process
  hardware path is D3D11VA. VideoToolbox and VAAPI support are on the
  roadmap, rather than described as platform limitations.

## 2026-09-12 - v0.99.345 (the monitor and the preview follow the scale)

### Interface
- Fixed an issue where program-monitor and preview captions used fixed
  boxes under scaled text. PROGRAM, LIVE, output resolution, both VJ deck
  captions and preview-thumbnail captions now follow interface scale.
- Fixed an issue where the empty inspector's `No cue selected`,
  `Drop media here` and `Press A to take cue` lines overlapped at 150%.
  Their spacing no longer stays at 20 pixels as text grows.
- Restored missing labels on the colour-tag and cue ID rows.

## 2026-09-12 - v0.99.344 (rows that know what they are)

### Interface
- Added labels for Notes, cue ID and goto target.
- Changed: Loop, Hold and End action use label-left, control-right rows.
  The end-action value is separated from the `X` cycle hint.
- Unified the layout of 5 editable-row variants with the other inspector
  rows.
- Fixed an issue where the timeline header's cue name and clock overlapped
  at 150% scale. Both rows now follow their font heights.

## 2026-09-12 - v0.99.343 (a clock, a readable meter, and a licence GitHub can read)

### Interface
- New: optional wall clock at the right end of the toolbar, off by default.
  Cycle off, 24-hour, 12-hour or analogue with a second hand in
  `Settings > System > Appearance`. Its position stays fixed as other
  toolbar items appear or disappear.
- Fixed an issue where VU readings such as `-12` and `-48` were clipped
  at 150% scale. The reading column now fits its widest value; L and R
  are centred above their bars.

### Documentation and packaging
- Replaced the 19-line source-file licence notice with the full GPL-3.0
  licence text, allowing GitHub to detect the licence. Added copyright
  information to the README licence section.
- Removed 6 unused splash images, about 15 MB, including one still using
  its generator-assigned filename.
- Removed a Reddit keyword-scanning script unrelated to the product from
  the public repository.
- Corrected the landing page's NVENC-only conversion claim: Deckboy tries
  3 GPU encoders, and NVENC is unavailable on AMD, Intel and Apple machines.
- Corrected the landing page's no-installer claim. Windows has an installer
  with a Start Menu entry and uninstaller.

## 2026-09-12 - v0.99.342 (pages that finish their own sentences)

### Interface
- Fixed an issue where keyboard-shortcut descriptions were cut off and rows
  nearly touched at 150% scale. The modal and rows now follow font size;
  the key column fits the widest key label in the active font.
- Fixed an issue where the cue name overlapped SELECTED CUE and the final
  2 summary lines extended outside the panel at 150% scale.
  Panel size and layout now use the same 3 measured row heights.

### Remote protocol
- New: `SHORTCUTS SHOW|HIDE|TOGGLE` opens or closes the shortcuts page
  from Stream Deck or another control surface, alongside dashboard
  control. Previously the page was reachable only by keyboard.

## 2026-09-12 - v0.99.341 (a menu you cannot see through)

### Interface
- Fixed an issue where SOURCE ignored the theme and showed underlying text
  through its menu. Replaced the fixed dark-green, 96%-opaque background
  with fully opaque theme panel colours.
- SOURCE rows and padding now follow interface scale.

## 2026-09-12 - v0.99.340 (the cue list scales with the desktop)

### Interface
- Fixed an issue where cue names, metadata and action icons overlapped at
  150% scale because rows remained 80 pixels high. Row dimensions and
  offsets now follow interface scale.
- Cue-kind labels use their full column width. Pattern no longer truncates
  to `PA...`; Window Source and Lower Third have room for their labels.
- Fixed an issue where timeline hover tips such as `Click to seek`
  appeared over the dashboard and shortcuts modals.
- Fixed an issue where the dashboard's `Ctrl+D or Esc to close` hint
  was truncated.

## 2026-09-12 - v0.99.339 (one question per row, everywhere)

### Interface
- Changed: every settings card and inspector row uses a label on the left
  and one control on the right. Replaces full-width labelled pills, bare
  buttons, reversed label/control rows and wrapping chip grids.
- Fixed an issue where enabled controls were harder to read than disabled
  controls. Fill brightness now indicates state while ink remains dark
  on light in both states.
- Applied the same contrast rule to settings toggles, inspector rows,
  dropdowns and cue colour tags. Tag text contrast follows the swatch
  colour rather than the theme.

### Stage timer
- Added a large clock readout that turns amber and red at the cue's
  configured thresholds.
- START and RESET are direct buttons. Replaced duplicated RESET buttons
  and generic numeric rows with 4 nudges: `-1 min`, `-10 s`, `+10 s`
  and `+1 min`.

## 2026-09-12 - v0.99.338 (held cues come up, and the transitions are the ones you asked for)

### Playback
- Fixed an issue where held cues, including patterns held by default,
  remained black because fade-in used a timeline position fixed at zero.
  Visual and audio fades now run from take time, complete over the chosen
  duration and remain at full level.

### Outputs
- Fixed an issue where transitions reached only the first armed output.
  A recording made alongside a live window output could remain black
  throughout the transition. Each output now receives its own outgoing
  picture.

### Remote protocol
- Fixed an issue where transition names with separators, including
  `push-left`, silently selected a dissolve. `push-left`, `push_left`,
  `pushleft` and `Push Left` now select the same style.
- Added `dissolve` as an alias for `crossfade`.
- Invalid transition names return an error instead of selecting a dissolve.

## 2026-09-12 - v0.99.337 (a long playlist runs at full rate again)

### Interface
- Fixed an issue where frame rate fell as cues were added. A 16-cue show
  had fallen to 23 fps; longer slide decks, including a 62-slide deck,
  increased the label-rendering work.
- Labels that need smaller text now use a cached smaller font face without
  invalidating other labels. Text measurements are cached; labels that
  fit skip truncation.
- Measured: 64 cues at 1.5x desktop scale hold 60 fps.
- Fixed an issue where truncation could split a multibyte character.
  Labels now truncate at character boundaries.
- Long-label truncation now takes about 6 measurements instead of 30,
  using a halving search.

## 2026-09-11 - v0.99.336 (the cyphers say what they mean)

### Interface and localisation
- Fixed an issue where cypher labels were transformed twice. ROT13 and
  Atbash displayed plain English despite the selected setting; Morse
  displayed rows of slashes.
- All 4 cyphers now transform English once. The 14 translated languages
  were unaffected.

## 2026-09-11 - v0.99.335 (slide decks in their own process, tally from the switcher, nineteen languages)

### Cues
- Windows: PDF pages now render in a separate process with its own graphics
  device, using the same engine as Edge. Imports no longer share the
  show's graphics resources; renderer failures affect the import.
- Linux retains its separate rendering process; macOS continues to use
  CoreGraphics.
- PDF import still produces one still cue per page at full 4K width.
  The page counter updates as each page renders, including during long
  imports such as a 60-page deck.

### Triggers
- New: direct, read-only ATEM connection to follow its programme bus.
  Set the switcher address and select Deckboy's input from the ATEM's own
  source names. Going on air starts playback; Deckboy sends no switcher
  commands.
- New: NDI receiver programme tally can start playback when a receiver
  puts a Deckboy output on air, without a switcher.
- Both triggers are off by default. On leaving air, choose load next cue,
  pause, stop, clear or no action.

### Remote protocol
- HyperDeck emulation now listens on the protocol's standard port for ATEM
  Software Control, Companion's HyperDeck module and other deck clients.
- Settings displays the address to use, selected for the route towards
  the switcher. HyperDeck emulation can be disabled.
- NMC transport send/receive settings are now in a Network card and saved
  with the project: direction, port, target and source filter.
  Only fields used by the selected direction are shown.
- NMC continues to synchronise play, pause, stop and locate in either
  direction. Existing launch environment variables remain supported.

### Interface and localisation
- Added language support: English, 14 translations and 4 cyphers, for
  19 choices. Translation files map English to translated strings;
  missing entries fall back to English. Established trade terms remain
  in English where appropriate.
- Translations include Cuban Spanish, Klingon in its written form and
  Lumeni, a language created for Deckboy with its own grammar.
- Cyphers transform English without word lists and cover every label:
  ROT13, Atbash, 1337 and Morse.
- Changed: interface scale follows desktop DPI unless overridden,
  including Windows displays at 125% and 150%. The scale setting shows
  the applied value. Older shows retain their saved scale.

### Outputs
- New: per-output matte from 16:9 through 2.39:1, with bars that can dim
  instead of fully masking, plus a still-image overlay for house frames
  or station logos.
- Mattes and overlays persist through cuts, clears and panic.
  Recording, streams, NDI and the program monitor receive the same
  composited picture.

### Diagnostics
- Crash reports now include module names and offsets for every stack
  frame and write essential information first, making the report readable
  without access to the originating machine.

## 2026-09-10 - v0.99.334 (10-bit playback, a live coder that keeps up, motion mosh)

### Playback
- New: direct GPU compositing of P010 surfaces for HEVC Main 10, VP9
  Profile 2 and 10-bit AV1, matching the existing 8-bit path.
  Removes full-resolution CPU download, conversion and re-upload while
  retaining 10-bit depth.
- A 4K60 10-bit clip improved from 39.6 fps to 60 fps. A 720p 10-bit
  x265 clip also avoids the per-frame download.

### Sources
- Code sources now evaluate frames across CPU cores. At 4K, 8.3 million
  pixels previously ran the prelude and 3 channel programs on one core.
- `r` and `a` are calculated only when used. Expressions such as
  `sin(x*12+t)` avoid unused square-root and arctangent calculations.
- Measured improvements: 8.8x at 4K, from 1.2 to 10.4 fps; 8.3x at 1080p,
  from 4.8 to 39.5 fps. Output is byte-identical.
- Code cues are labelled as sources in the playlist and inspector,
  matching the SOURCE menu.

### Effects
- New: Motion Mosh, a live datamosh effect for any cue, including cameras
  and NDI feeds. Estimates motion by matching blocks between frames and
  retains the previous picture inside the effect.
- Refresh controls picture replacement; Hold sets how long the old picture
  persists; Block size ranges from visible square edges to smoother flow.
  Every parameter supports an LFO.
- Motion Mosh writes no file and needs no transcode. The existing codec
  datamosh remains available, withholding keyframes at cuts through a
  transcode. Motion Mosh measured 4.6 ms at 1080p.

### Interface
- macOS: Command now works for shortcuts and selection, including
  `Cmd+S`, `Cmd+O`, `Cmd+Z` and `Cmd-click`. Control remains supported.
- New: `Ctrl+,` toggles preferences; `Cmd+,` on macOS. Bare comma remains
  the previous-cue key.
- Fixed an issue where menu and settings toasts appeared beneath the
  panel, hiding messages such as update-download refusal reasons.
- The recording folder setting is now available in System as well as
  Video Outputs.

### Updates and packaging
- Update refusal messages now identify the blocking condition. A paused
  deck still counts as playing; any armed output blocks an update, while
  disarm acts on the focused output.
- Fixed an issue where the updater selected the Apple Silicon disk image
  on Intel Macs. Releases have included both architectures since v0.99.307.
- Excluded the recent-shows list and its absolute local paths from release
  packages.

### Remote protocol
- Added `SCALEMODE` to `HELP ALL`.

## 2026-09-09 - v0.99.333 (bug fixes: display locking, capture cards, timer, hover tips, pocket mode)

### macOS
- Fixed an issue where arming a fullscreen output put it on the control
  display and trapped keyboard focus there. Fullscreen now waits one
  event-loop tick after showing the window so macOS can assign its display.
- Fixed an issue where camera and capture cues opened blank on cards such
  as Blackmagic and ATEM Mini. Capture no longer forces 1280x720 NV12,
  which built-in cameras offered but capture cards could reject.
- Resolution and pixel format follow the device, often 1920x1080 for
  capture cards; scaling fits the cue. Frame-rate requests use the
  hardware's 15 and 30 fps modes, avoiding rejection of 29.97 fps.

### Stage timer
- Changed: duration arrows step by 5 minutes instead of 30 seconds,
  avoiding 60 clicks to set a 30-minute timer. Live nudge buttons retain
  their 1-minute steps.

### Interface
- Fixed an issue where hover tips from controls behind Settings or the
  startup dialog appeared over those panels.
- Fixed an issue where opening a show in Pocket 3 mode reset interface
  scale and touch mode to defaults instead of restoring the saved layout.

## 2026-09-07 - v0.99.332 (each show named once on the startup screen)

### Desk
- Fixed an issue where the most recent show appeared both in OPEN PREVIOUS
  and in the startup screen's 5-entry recent list.
- OPEN PREVIOUS retains the latest show; the list now shows up to 5 other
  shows without duplicating it.

## 2026-09-07 - v0.99.331 (recent shows on the splash, settings pages that line up)

### Desk
- New: startup screen list of up to 5 recent shows, newest first, with
  their folders. Click a row or press its number to open it.
- Deckboy remembers the last 8 shows. Shows on disconnected drives retain
  their place until the drive returns.

### Interface
- Settings cards and sections now size themselves to their rows and follow
  UI Scale consistently on Windows, macOS and Linux, with each platform
  showing its available hardware.
- Audio uses one column. Video Outputs scrolls when content extends below
  the view. Encoder format choices are readable in every theme with the
  selected format clearly marked.

## 2026-09-07 - v0.99.330 (packaging release)

### Packaging
- Redistributed the v0.99.329 build on all platforms so the in-app updater
  finds a newer version on each. No functional changes.

## 2026-09-07 - v0.99.329 (a clean exit on Linux)

### Linux
- Fixed an issue where quitting did not complete cleanly. Deckboy now
  returns to the desktop and reports a successful exit to waiting
  processes, including the updater.

## 2026-09-07 - v0.99.328 (packaging release)

### Packaging
- Redistributed the v0.99.327 build on all platforms so the installer
  visibility fix has a newer version to install. No functional changes.

## 2026-09-07 - v0.99.327 (the Windows installer arrives on screen)

### Windows
- Changed: the update installer opens with its window visible and ready
  for interaction.
- The updater waits for Deckboy to close before replacing the installed
  build.

## 2026-09-07 - v0.99.326 (packaging release)

### Packaging
- Redistributed the v0.99.325 build on all platforms for end-to-end
  verification of automatic installation. No functional changes.

## 2026-09-07 - v0.99.325 (one-button updates on Windows, macOS and Linux)

### Updates
- New: automatic update installation on macOS and Linux. The update button
  downloads, unpacks over the app and reopens it without manual disk-image
  copying or AppImage placement.
- Windows, macOS and Linux now download, install, relaunch and clean up
  through the updater.
- Windows: successful updates delete their downloaded setup file, about
  94 MB. Installers downloaded manually are retained.

## 2026-09-07 - v0.99.324 (INSTALL & RESTART, start to finish)

### Updates
- Changed: INSTALL & RESTART returns directly to the newly installed build
  when installation finishes, without another prompt or checkbox.

## 2026-09-07 - v0.99.323 (packaging release)

### Packaging
- Redistributed the v0.99.322 build on all platforms for end-to-end
  verification of update restart. No functional changes.

## 2026-09-07 - v0.99.322 (INSTALL & RESTART brings Deckboy back)

### Updates
- INSTALL & RESTART runs the updater separately, waits for Deckboy to
  close, installs the update and launches the newly installed build.
- Added `relaunch.log` beside the download, recording update actions
  and times for later inspection on unattended machines.

## 2026-09-07 - v0.99.321 (VJ mode fits a laptop, and geometry answers for itself)

### Interface
- VJ mode now fits a 1470-pixel-wide desktop. Its bar spans the programme
  and inspector columns, showing VJ MODE, both deck labels, crossfader,
  blend mode, TAP and tempo in full.
- Playlists receive 20% more space; the inspector uses the smaller end of
  its width range while mixing. The monitor row retains room for A and B
  previews.
- Restored all 3 heckler faces on laptop layouts, above deck A, programme
  and deck B, each with its own commentary.
- Mascot tips use readable ink against the darkened programme monitor.

### Remote protocol
- New: `SCALEMODE fit|fill|stretch|unscaled` sets cue-to-output scaling
  from Companion, a control surface or a script.
- Bare `SCALEMODE` returns the current mode.

## 2026-09-07 - v0.99.320 (the mascot speaks up, and the crossfader keeps its width)

### Interface
- Mascot tips now use ink selected for the darkened programme-monitor
  background.
- VJ mode hides tempo, TAP and blend controls as the window narrows to
  preserve usable crossfader width. Control labels remain complete.

## 2026-09-07 - v0.99.319 (INSTALL & RESTART restarts)

### Updates
- Changed: INSTALL & RESTART waits for the Windows installer to finish,
  then launches the new build from the same settings-page action.
- macOS and Linux label the button INSTALL in this version; disk images
  and AppImages still require manual placement.

## 2026-09-06 - v0.99.318 (browser cues on every platform, and a pointer of our own)

### Sources
- Browser cues render, accept clicks, typing and keys, and play on output
  on Windows, macOS and Linux. Includes `BROWSER KEY Enter` on Linux
  and the browser entry in the macOS SOURCE menu.
- Unreachable pages show a warning card naming the address. Cues without
  an address open the Video Jockey page.
- Window-source identifiers now behave consistently across platforms:
  `desktop`, `screen:N`, `window:<id>`, `title:<text>` and
  `region:X,Y,W,H`. Every platform has a window picker; unsupported
  capture sources report the limitation.
- Fixed an issue where taking a browser cue on an unfocused deck did not
  put it live on that deck.

### Interface
- New: custom pointer with a hot-pink tip, cyan tail, dark outline and
  light inner edge for visibility on dark and light backgrounds.
  Follows UI scale without per-frame cost; disable in
  `Settings > Appearance`.
- Changed: button text shrinks to fit the whole label instead of
  truncating it throughout the app.

### Patterns
- New: Frame Count test pattern, including an emoji variant.
  The whole field changes colour each tick to expose dropped or repeated
  frames and measure end-to-end frame delay, complementing Test Clock
  for checking feed synchronisation.

### Effects
- Brightness, contrast, saturation, hue and chroma key changes reach the
  output immediately on stills, patterns, live sources and playing video.

### Recording
- Recording retains a live picture throughout the take.

### Remote protocol
- The control port responds only to control clients.

## 2026-09-06 - v0.99.317 (browser cues on macOS, and one window source everywhere)

### Sources
- New: browser cues on macOS, with rendering, clicks, typing and programme
  output. Supports the same `BROWSER CLICK`, `TYPE`, `KEY`, `SCROLL`
  and `URL` commands as other platforms.
- Browser cues without an address open the Video Jockey page. Unreachable
  pages display a warning card naming the address.
- Window-source identifiers are consistent on Windows, macOS and Linux:
  `desktop`, `screen:N`, `window:<id>`, `title:<text>` and
  `region:X,Y,W,H`. Adding a window source opens the window picker on
  every platform; unsupported capture sources report the limitation.

### Patterns
- New: Frame Count, with an emoji variant. The field changes colour each
  tick to expose dropped and repeated frames.
- Photographing source and output together gives frame latency from the
  difference between their numbers. Complements Test Clock for checking
  whether feeds are synchronised.

### Effects
- Brightness, contrast, saturation, hue and chroma key changes update
  output immediately on stills, patterns, live sources and playing video.

## 2026-09-06 - v0.99.316 (browser cues you can drive, and a desk that explains itself)

### Sources
- New: interact with browser cues through the programme monitor.
  Click to dismiss consent dialogs or use page controls; use the wheel
  to scroll. Page scrollbars are hidden by default.
- Remote browser control: `BROWSER SCROLL`, `TOP`, `BOTTOM`, `CLICK`,
  `BACK`, `FORWARD`, `RELOAD` and `URL` from Companion or a network
  client.

### Interface
- All inline text editors now support a caret, arrow keys, `Home`,
  `End`, `Ctrl` word jumps, and clipboard paste, copy and cut.
  Long values scroll with the caret for editing within URLs and other text.
- Added hover tips with a short dwell for toolbar, bottom-bar, playlist
  loop/shuffle and per-cue controls. The startup mascot adds contextual
  tips for the hovered control. Disable in `Settings > Appearance`.
- Dashboard buttons now offer a menu of 34 actions across transport,
  show, audio, decks, VJ, picture and output, each with a label and glyph.
  Free-text commands remain available.
- Narrow playlists retain per-cue toggles by reducing thumbnail space
  first, then button width. Default width shows both picture and controls.
- Audio cue rows display waveforms; other cue kinds use their type icons.
- Empty VJ A, programme and B panes each show their own commentator.

### Desk
- Large imports process a few files at a time with progress reporting;
  dropped folders are scanned in the background. The window continues
  drawing and responding during imports of thousands of cues.
- Changed: SAVE overwrites the open show. SAVE AS is a separate button
  for creating a new file.

### Audio
- New: `AUDIONORM ALL` measures every file-backed cue in the deck and
  matches them to one loudness target. Waveform height follows the trim.
- Gain, pan, mono and normalise apply across both decks when both playlists
  are visible in the VJ split.

## 2026-09-06 - v0.99.315 (Pocket and touch mode, legible at any scale)

### Interface
- Fixed an issue where toolbar and bottom-bar labels were truncated at
  touch scales. IMPORT, BLACKOUT, NEW, OPEN, SAVE and BUNDLE now size
  from their font and retain complete labels at every UI scale.
- Button groups wrap onto a second row when needed, including Pocket
  mode at double scale. A button alone on a row retains its full width.
  Layout at 1x is unchanged.

## 2026-09-06 - v0.99.314 (exact at every raster width)

### Outputs
- ST 2110 picture conversion now handles every raster width, including
  odd widths, with the same accuracy as standard sizes.

### Validation
- Completed a review of less frequently changed areas, prioritised by
  change frequency: PTP, NMOS JSON and HTTP parsing, caption formats,
  motion fields, code-editor cursor handling, sockets, library loading
  and worker scheduling. All reviewed areas cleared.

## 2026-09-06 - v0.99.313 (files and links open through the platform itself)

### Interface
- Changed: Show in explorer and dependency links pass paths as arguments
  to the platform's native opener on every platform, without interpreting
  them as command text.
- Missing file-manager support is reported instead of assuming the
  request succeeded.

## 2026-09-06 - v0.99.312 (the overlay bin on the wire, and precise MMC)

### Remote protocol
- New: `OVERLAY PUSH <n>`, `OVERLAY POP` and `OVERLAY CLEAR` control
  the cue overlay bin from Companion, a surface or a script.
  Bare `OVERLAY` retains its timecode burn-in toggle.
- `STILLDUR`, `LOWERALPHA` and `OVERLAY PUSH` now explain rejected
  requests: missing arguments, unreadable numbers, no selected cue or an
  inapplicable cue type, instead of returning bare `OK`.

### MIDI
- Changed: MMC LOCATE accepts only complete timecodes, preventing partial
  requests from moving transport to an unintended frame.

## 2026-09-06 - v0.99.311 (the picture as a surface in space)

### Effects
- New: displacement mesh. Cue brightness displaces a grid out of the
  picture plane, with controls for height, tilt, yaw, spin and grid.
  Enable with `MESH ON`.
- Uses geometry rendering shared with perspective warp, without a new
  dependency, shader or depth buffer. Off by default; existing shows
  remain unchanged until enabled.

## 2026-09-06 - v0.99.310 (the dashboard responds, and clips look right)

### Interface
- Fixed an issue where dashboard tiles did not respond to clicks in all
  positions, including Add a button. The dashboard receives clicks before
  underlying controls; clicking outside closes it.
- Clip thumbnails preserve their aspect ratio, including 16:9 frames,
  and fill their slots without letterboxing or stretching.

## 2026-09-06 - v0.99.309 (you can see your clips)

### Interface
- New: video and still cues show their own picture at the start of each
  playlist row.
- Thumbnails load from cache without blocking. Missing pictures are
  requested as rows appear, with one decode at a time even in a
  thousand-cue playlist.
- Theme creatures now occupy empty playlist and inspector areas below
  their final cue or open section.
- The configured creature count is distributed across available gaps,
  rather than duplicated in each. Each group stays within its own gap
  and off controls; spider threads attach to the top of that gap.

## 2026-09-05 - v0.99.308 (a dashboard, six new effects, and every setting reachable)

### Effects
- New: Slit Scan holds a frame and refreshes a moving band, combining
  different moments in one picture.
- New: Ferrofluid turns bright areas into spikes using brightness as a
  magnetic field.
- New: Shatter divides the picture into independently sliding and rotating
  shards.
- New: Edge Ignite colours outlines from dull red to white according to
  edge strength.
- New: Relight treats brightness as height and illuminates it with a
  moving side light.
- New: Depth Split treats brightness as depth with different views for
  each eye.
- All 6 effects run within a 60 fps frame at 1080p and are covered by
  offline, animation and preview checks.

### Settings
- Added controls for the ST 2110 network interface, PTP domain, remuxing
  recordings to ordinary MP4 at stop, number of ASIO outputs to open,
  and MSC device ID. All show settings are now reachable in the app.

### Desk
- New: `Ctrl+D` opens a custom dashboard. Each tile runs a remote-protocol
  command and shares its slot with Companion's `DASH <n>`.
- The grid reflows with window size and when buttons are added or removed.
  Each tile's pencil edits label, command and glyph on one line; its
  colour chip cycles theme colours.
- Tiles drift independently and spring when fired.
- New: `DASH SHOW` opens the dashboard from a control surface.

## 2026-09-04 - v0.99.307 (streaming, stream telemetry, and audio cues you can watch)

### Streaming
- SRT, RTMP and UDP deliver continuously while the receiver is listening.
  Cue changes keep the connection open; receiver loss triggers automatic
  reconnection.
- Subsequent measurement: 30 seconds of SRT arrived as 30 seconds,
  900 packets at exactly 30 fps, with audio and video within one frame.
- New: live delivered frame rate, uptime, frames sent and frames dropped.
  Streams report when the receiver stops accepting frames.
- YouTube and Twitch destination presets set ingest URL, keyframe interval
  and bitrate together.

### Audio
- New: audio-cue pictures selectable in the inspector's AUDIO section or
  with `AUDIOVIS <mode>`: waveform, oscilloscope, Lissajous, third-octave
  spectrum, peak/RMS meters or name card.
- Lissajous plots left against right to expose polarity differences.
  The program monitor and outputs draw the same selected visualisation.
- Cues expected to have audio now report device, file or decode reasons
  for silence, even when transport and waveform appear normal.

### Cues
- Trimmed clips show green/red end caps and a range readout such as
  `TRIM 00:30.0 - 01:30.0`. The ruler uses source time instead of
  restarting at zero.
- In and out points now apply to live cues. Changing out preserves
  uninterrupted picture; changing in restarts decode while holding the
  same displayed frame. Moving out behind the playhead loops immediately.

### Effects
- Parameter readouts and `FX PARAM` now show meaningful quantities or
  choices, e.g. `100 cols`, `symbols` and `green`; other parameters
  show percentages. Values retain the 0–1 range used by LFOs.

### Interface
- Still-image timeline tiles retain their original aspect ratio, using
  the same tiled layout as other cue kinds.
- Added a slide-conversion animation: pages leave a hopper, pass a scan
  bar and land on a stack that grows with completed pages.
- Startup mascot text types with a cursor; the mascot winks one eye
  every few seconds.

### macOS
- Published both architectures: Intel for macOS 13 and later, also
  runnable on Apple Silicon; native Apple Silicon for macOS 14 and later.

### Diagnostics
- `DECKBOY_STATE_DIR` redirects all writable state, including the pointer
  to the real show, into an isolated directory for test runs.

### Remote protocol
- `HELP ALL` counts itself correctly. The remote-help audit checks
  command counts as well as names.

## 2026-09-03 - v0.99.306 (a readable About page, and a mascot you can choose)

### Interface
- Improved About-page readability across all themes, including dark themes.
- New: None mascot choice removes character art from the splash and About
  masthead. Mascot changes apply immediately without restarting, and the
  selected character is displayed.

### Remote protocol
- Fixed an issue where `SET theme`, `SET ui scale` and `SET mascot`
  changed saved settings without applying them to the running interface.

## 2026-09-03 - v0.99.305 (the dashboard: your own buttons)

### Desk
- New: dashboard slots containing a label, glyph and any accepted Deckboy
  command. Examples include panic, `VJ BLEND ember`, output arming and
  `SET title Act Two`.
- Slots save with the show. Glyphs accept symbols and emoji Deckboy can
  draw.
- Commands that fire the dashboard from a dashboard slot are refused
  to prevent loops.

### Remote protocol
- `DASH SET <n> <label> | <command> | <glyph>` defines a slot.
  Examples: slot 1 labelled Panic runs `PANIC` with a warning glyph;
  slot 2 labelled Ember runs `VJ BLEND ember` with a fire glyph;
  slot 3 labelled Act Two runs `SET title Act Two` with a clapper glyph.
- `DASH LIST` lists slots; `DASH 2` fires slot 2;
  `DASH CLEAR 3` clears slot 3.
- Companion's `DASH <n>` uses the same saved slots as on-screen buttons.

## 2026-09-03 - v0.99.304 (every project setting, over the wire)

### Remote protocol
- New: `GET` and `SET` expose all 86 named project settings to control
  surfaces and scripts, including settings previously without commands.
- `GET` lists keys; `GET <key>` reads a value;
  `SET <key> <value>` changes it.
- Clamped values report the result, e.g. `SET ptp_domain 9999` returns
  `ptp_domain = 127`. Unknown keys are rejected.

## 2026-09-03 - v0.99.303 (all six builds, everywhere)

### Packaging
- Published the v0.99.302 release across all 6 builds, including macOS,
  Linux and Windows configurations without Spout. No behaviour changes.

## 2026-09-03 - v0.99.302 (Spout input works)

### Sources
- New: Syphon/Spout source cues receive Spout senders on the local machine,
  including Resolume, OBS and another Deckboy, for mixing as ordinary cues.
- `SPOUTCUE <sender name>` adds a source. Omit the name to receive an
  available sender.
- Stopping a Spout, NDI or DeckLink cue stops capture and its processing
  cost until the cue is taken again.

## 2026-09-03 - v0.99.301 (a source says what this machine can do)

### Sources
- Adding a Syphon/Spout cue now immediately reports whether the current
  platform can receive it, using capture support information instead of a
  placeholder picture.
- Windows Spout receive and macOS Syphon receive are still planned in this
  version.
- Working window and camera sources are unchanged and show no additional
  message.

## 2026-09-03 - v0.99.3 (an output can be driven from a surface)

### Remote protocol
- New: `OUTPUT` returns the focused output's state; `OUTPUT LIST`
  lists every output and whether it is enabled.
- `OUTPUT ON|OFF|TOGGLE` controls output enable.
  `OUTPUT <n>` focuses an output.
- `OUTPUT SPOUT ON|OFF|TOGGLE` controls Spout routing;
  `OUTPUT SPOUT NAME <sender name>` sets its sender name.
  Spout now has remote control alongside NDI and DeckLink.

### Interface
- Fixed an issue where Settings did not open on the requested tab,
  including System.

## 2026-09-03 - v0.99.2 (NDI input works)

### Sources
- New: NDI source cues receive pictures directly through the NDI runtime,
  as DeckLink uses native capture.
- Add from the cue menu or with `NDICUE <source name>`.
  Loose name matching accepts names such as `Test Pattern` without
  requiring the sending machine's name.
- Cues keep searching when the source is not yet available.
- Stopping an NDI or DeckLink input cue stops capture.

## 2026-09-03 - v0.99.1 (rendered slides live with the show)

### Cues
- PowerPoint and Keynote slide renders now live in a `<show>_media`
  folder beside the show file. Cues reference these media files directly;
  copying or deleting the show folder includes its rendered slides.
- Unsaved shows render into the state folder. Saving a show leaves
  existing renders at the locations its cues already reference.

## 2026-09-03 - v0.99.0 (text mode, at full brightness)

### Effects
- Changed: coloured Text Mode uses character density for tone and ink for
  colour. Channel ratios preserve hue; each character uses the maximum
  brightness that hue can reach.
- On a test frame, average lit-pixel brightness increased from 49 to 195
  out of 255.
- Green, amber, cyan and palette phosphor inks are unchanged.

## 2026-09-03 - v0.98.1 (a dismissed suggestion stays dismissed)

### Interface
- Fixed an issue where dismissing the HAP conversion suggestion did not
  keep it dismissed across launches.

## 2026-09-03 - v0.98.0 (ten blend modes, faders you can reach the ends of)

### VJ
- 10 blend modes: `dissolve`, `add`, `screen`, `multiply`,
  `lighten`, `darken`, `subtract`, `undercut`, `infiltrate` and
  `ember`.
- Only Dissolve fades out the outgoing deck. Other modes retain it at full
  level while introducing the incoming deck.
- Lighten and Darken select the brighter or darker value per channel.
  Undercut subtracts outgoing from incoming. Infiltrate introduces the
  incoming deck through outgoing shadows; Ember uses highlights.
- Multiply responds across the full fader range from zero.
- Bare `VJ BLEND` cycles modes. Unknown names are rejected instead of
  selecting Dissolve.

### Interface
- Deck-opacity faders now support dragging as well as clicking.
- Opacity and crossfader endpoints have wider landing areas for 0/100
  and full A/full B, replacing single-pixel targets. Precision along the
  middle of the rail is unchanged.

## 2026-09-02 - v0.97.0 (NDI output verified, NDI input tells the truth)

### Outputs
- Verified NDI output frame by frame against a receiver: 3840x2160,
  correct orientation and correct colour-bar order.

### Sources
- NDI cues report input availability when added. This build relies on
  ffmpeg's `libndi_newtek` device, which ffmpeg no longer includes;
  the cue reports this instead of remaining blank.

### Remote protocol
- New: `NDICUE <source name>` adds an NDI input, completing remote
  creation commands for live source kinds.

## 2026-09-02 - v0.96.0 (Spout output, the right way up and the right colour)

### Outputs
- Fixed an issue where Spout output arrived inverted or with red and blue
  exchanged. Verified against the test card in Resolume with no receiver
  correction; feeds are usable directly in Resolume, OBS and Deckboy.
- Spout sends directly from the capture buffer without an intermediate
  texture, avoiding about 66 MB of copying per 4K frame.

## 2026-09-02 - v0.95.2 (a converter that fails now says why)

### Cues
- Presentation conversion failures now display the converter's own error,
  e.g. `PowerPoint: Exception from HRESULT: 0x80CB4002`.
- When importing 2 slide decks simultaneously, the progress card remains
  visible until both finish and shows the number of active imports.

## 2026-09-02 - v0.95.1 (the video synth reaches the text mode controls)

### Video Synth
- Fixed an issue where the Text Mode row did not reflect the effect on a
  Video Synth cue. Character-grid controls now appear and respond on these
  cues, where that row is their only entry point.

## 2026-09-02 - v0.95.0 (one text mode)

### Effects
- Changed: Text Mode uses one effect on every cue, replacing the separate
  Video Synth character-grid switch. All controls use the same effect.
- Older shows automatically convert the former switch to an effect while
  retaining its settings. Shows saved by this version still open in older
  builds.
- Sprite Sheet and Font (type anything) character sets are now available
  on every cue, previously only Video Synth. Existing shows retain their
  chosen character set.
- Turning Text Mode off and on preserves all settings.

## 2026-09-02 - v0.94.1 (type your own text into TEXT MODE)

### Effects
- Fixed an issue where Text Mode glyph and phrase edits were not retained
  on ordinary clips and Video Synth cues.
- Fixed an issue where the selected Text Mode font was used only for
  characters outside the built-in 5x7 set. It now renders ordinary letters
  as well as extended characters.

## 2026-09-02 - v0.94.0 (import a PowerPoint or a Keynote)

### Cues
- New: direct import of `.pptx`, `.ppt`, `.pps`, `.key` and `.odp`.
  Export uses PowerPoint on Windows, Keynote for `.key` on macOS, or
  LibreOffice where installed, followed by PDF page rendering.
- Each slide becomes a 3840-pixel-wide still cue that holds until the next
  take. Native application export preserves fonts, layout and image
  resolution; fine hatching remained resolved in a test-pattern deck.
- Imports using LibreOffice report the converter on completion, since it
  can substitute unavailable fonts.
- A 100-slide deck takes about 30 seconds to convert and render.
  Progress shows the startup character, slide count and a moving bar.
- Imports report unplugged drives and renamed source folders.

### Interface
- Actionable warnings remain visible longer and use distinct styling from
  confirmation messages.

### Known issues
- PDF-based imports do not retain builds, transitions or embedded video
  and audio in this version. Use a live window-capture source for
  animated presentations.

## 2026-09-02 - v0.93.1 (the picture-following wobble follows the picture)

### Effects
- Changed: Text Mode Flow wobble follows picture edges where present and
  returns to the wave in areas without an edge. Hue wobble is weighted
  by the amount of colour in each cell.
- Remote wobble modes accept `flow` and `hue`, with aliases `luma`
  and `colour`. Unknown names are rejected instead of selecting
  `drift`.
- Hand-entered character sets now indicate when a preset replaces them,
  matching the character-set row.
- Fixed an issue where glitch effects changed the background colour around
  rotated characters.

## 2026-09-02 - v0.93.0 (text that turns, and a show that keeps a spare)

### Effects
- Changed: Text Mode wobble rotates each character as a small card about
  2 axes with perspective, converging edges and visible near/far sides.
- Rotation travels across the grid as a wave. Lighting darkens characters
  edge-on and restores brightness as they face the viewer.
- One amount control; zero disables the effect and its processing cost.
- The area around rotated characters retains the background at every
  character size and angle, without exposing the source picture.
- Added a None preset position. Selecting a built-in character set
  replaces an active preset and reports the change; the row also
  indicates custom sets.
- Preset, font and custom-glyph controls now sit directly below the set
  they override, in their application order.

### Desk
- New: a `.bak` beside the show before its first overwrite, preserving
  the show as it was when opened. Existing all-or-nothing saves remain
  unchanged.

### Remote protocol
- New: `ASCII STATUS` returns the complete Text Mode state on one line:
  ink, set, preset, columns, chaos, wobble and typeface.

## 2026-09-01 - v0.92.1 (the glitch takes the picture's colour)

### Effects
- Changed: Text Mode glitch marks use the clip's own colour, including
  Picture ink.
- One third of marks reduce one colour channel for fringing. Colour is
  scaled without adding brightness, so dark source areas stay dark.

### Diagnostics
- Crash reports identify the faulting thread and whether it owns drawing.

## 2026-09-01 - v0.92.0 (curated sets, a typeface of your choosing, and wobble)

### Effects
- New: 32 Text Mode presets of symbols and emoji. Symbol sets include
  dots, stars, sparkles, music, hearts, flowers, arrows, geometry,
  blocks, box drawing, circles, weather, zodiac, chess and cards,
  runes, Greek, braille, currency, maths, dice and faces.
- Emoji presets span a dozen sets, including faces, nature, show, party,
  creatures, space and fruit.
- Presets fill the editable custom-glyph field and order symbols from
  light to heavy for brightness mapping.
- New: Font row selects the character typeface; click again for automatic.
  The selected font is tried first, with system-font fallback for
  missing characters.
- Characters unsupported by every installed font are omitted instead of
  drawn as empty boxes.
- New: Wobble tilts character cards using squash, stretch and shear, with
  an independent phase per cell.
- Wobble by modes: Drift uses position and time; Flow follows the picture's
  luma gradient; Hue uses cell colour. Zero amount has no processing cost.

## 2026-09-01 - v0.91.0 (it can tell you there is a new one)

### Updates
- New: UPDATES card in System settings checks GitHub for newer releases
  and offers a download.
- Startup checks are off by default; CHECK NOW works whether they are
  enabled or not. This is Deckboy's only automatic outgoing connection
  in this version.
- Checking, downloading and installing are separate actions. Installation
  requires its own button and restarts the app.
- Download and installation are refused while anything is live.
- Downloads are checked against the release's reported size. Incomplete
  downloads are not offered for installation.
- Completed installers are deleted at the next start, avoiding retained
  files of about 90 MB in the state folder.
- `deckboy --check-update` prints the result and exits.
- `UPDATE check|download|install|status` provides remote control.

## 2026-09-01 - v0.90.0 (type anything, including emoji)

### Effects
- Custom Text Mode glyphs accept typed or pasted letters, stars, notes,
  flowers, arrows, box drawing, dingbats and scripts supported by installed
  fonts.
- Each character is searched across multiple fonts, rendered once per
  size and cached. Mixed sets such as `A♪★b✿` are ordered from darkest
  to brightest.
- New: colour emoji where the platform has a colour emoji font.
  Windows and macOS include one; most Linux installations can add one.
  Emoji retain their own colours and ignore the ink setting.
- New: Font (type anything) glyph set forces font rendering even for
  plain letters. Entering a character absent from the built-in sets
  selects font rendering automatically.

## 2026-09-01 - v0.89.5 (picture ink means the picture)

### Effects
- Changed: Text Mode Picture ink uses each cell's source colour.
  On one held frame, 19.5% of lit source pixels and 20.1% of resulting
  glyphs were desaturated.
- Palette ink retains its quantised 16-colour appearance.

## 2026-08-31 - v0.89.4 (fold the inspector down to the effects)

### Interface
- Fixed an issue where collapsing inspector sections misplaced EFFECTS
  and TEXT MODE. They now continue directly after the preceding sections,
  whether expanded or folded.

### Remote protocol
- `SECTION playback|metadata|geometry|key|effects|timer|tone|text` folds
  the corresponding inspector section from a control surface.

## 2026-08-31 - v0.89.3 (the text mode section works on any cue, and a chaos knob)

### Effects
- Text Mode controls now apply to any cue carrying the effect, including
  clips, stills, cameras and Video Synth: columns, glyph set, shuffle,
  ink, glitch amounts, custom glyphs and phrases.
- New: Chaos row. At 0, glyphs follow cell brightness; at 1, cells can
  use any glyph in the set. Intermediate values mix the two behaviours.
- Chaos exposes the full Music & Sparkle set even in flat picture areas,
  and selects only entered characters for custom sets. Its pattern
  follows cell position rather than frame number, avoiding flicker.
- Fewer columns enlarge cells, making detailed glyphs such as notes
  easier to read.

### Remote protocol
- New: `ASCII INK`, `ASCII SET`, `ASCII SHUFFLE`, `ASCII COLS <n>`
  and `ASCII CHAOS <0..1>` control Text Mode on any cue carrying
  the effect.

## 2026-08-31 - v0.89.2 (the text mode controls drive the picture)

### Effects
- Fixed an issue where Text Mode Columns, glyph set and Ink controls did
  not change the picture on cues carrying the effect.
- Cycle GLYPHS to select Music & Sparkle.
- The inspector and rendering now share the same mapping of the effect's
  4 parameters to the character grid.

## 2026-08-31 - v0.89.1 (text mode fills the frame)

### Effects
- Fixed an issue where Text Mode did not fill the raster at every column
  count and output size. Proportional cell boundaries now place the last
  row and column exactly on the frame edge.
- Glitch marks use the same grid and remain inside their cells through
  the final row and column.

## 2026-08-31 - v0.89.0 (marks to draw with, devices that come back)

### Effects
- New: Music & Sparkle glyph set with dots, rings, arc, tilde, plus signs,
  crosses, diamonds, star, and quarter, quaver, beamed and double-beamed
  notes. Select through GLYPHS or the Text Mode glyph-set parameter,
  including LFO control.
- Custom glyphs accept typed or pasted marks and recognise alternate
  character spellings of the same symbol. Letters and marks can be mixed.
- SHUFFLE remaps which glyph represents each brightness using its seed.

### Audio and MIDI
- Decks retain the selected audio-device name when the interface is absent.
  `not found, on default` reports fallback to the system default;
  the deck returns to the selected interface when it appears.
- Disconnecting an active audio interface switches to the system default.
- The selected MIDI port saves with the show, survives restart and is
  reported by name when absent. Disconnects are reported; reconnects are
  automatic.

### Diagnostics
- New: `deckboy --devices` lists audio devices, displays, MIDI ports and
  render drivers using the names required by show files. Includes device
  rates and channel counts, and display refresh and scaling.

### Cues
- Audio cues now support in and out points in the inspector and remote
  protocol, as video clips do.
- Streams and capture inputs expose GEOMETRY, KEY and EFFECTS.
  DeckLink inputs have a full inspector and name the selected card.

### Desk
- Shows save to a temporary file beside the destination, then rename into
  place, preventing partial show files.
- Opening a show leaves its file unchanged.
- Fixed timecode readout rollover at minute boundaries.

### Remote protocol
- `IN`, `OUT` and `MIDI` report their results and reasons for
  requests they cannot complete.

## 2026-08-29 - v0.88.0 (text mode everywhere, and a language to write in)

### Effects
- New: TEXT MODE effect on clips, capture cards, cameras, browser cues
  and stills, using the Video Synth character grid, glyph sets and
  phosphor inks.
- The inspector's TEXT MODE section exposes columns, glyph set, shuffle,
  ink, custom glyphs, phrases and phrase hold.
- Columns, corruption, glyph set and ink are effect parameters with
  faders and LFO support.
- Amount mixes with the source: 1.0 replaces the picture with the grid;
  intermediate values retain the original between characters.
- Custom glyphs are ordered darkest first. Sets can use 2 characters,
  words or box-drawing marks.
- Phrases are separated by `|`, shown one at a time at changing
  positions. Phrase hold sets their dwell.
- Video Synth memory use remains flat through long-running cues and
  playback runs at full rate at 4K. Text Mode renders at 60 fps at 4K.

### Sources
- Code sources now support named values and semicolon-separated
  statements ending in channel expressions. Reused values are evaluated
  once; existing expressions without semicolons retain their meaning.
- Example: `ox = sin(t)*0.55; oy = cos(t*0.8)*0.4;`
  `d = length(cx-ox, cy-oy); glow = smoothstep(0.45, 0.0, d);`
  `glow, glow*0.35, 1-glow*0.6`.
- Added `length`, `smoothstep`, `if`, `sign`, `exp`, `log`
  and `atan`.
- The editor accepts `Shift+Enter` for new lines, sizes to its contents,
  highlights user-defined names and includes 6 statement-form examples.
  The adjacent helper uses larger, brighter text and explains functions.

### Interface
- New: VJ mode switch at the top of
  `Settings > System > SHOW FLOW`, choosing one deck and playlist or
  two decks and a crossfader.
- Creature visibility now offers Off, When idle and Always.
  When idle remains the default, keeping the interface still during shows.

### Companion and remote protocol
- `ASCII ON|OFF|TOGGLE`, `ASCII GLYPHS`, `ASCII PHRASES` and
  `ASCII HOLD` control Text Mode, with corresponding Companion actions.

## 2026-08-29 - v0.87.0 (VJ mode, a code source, and eight effects nobody has)

### VJ
- New: VJ mode combines 2 independently controlled decks on one output
  with a crossfader and tempo. Disabling it preserves existing cue-deck
  behaviour; deck levels and cue fades remain effective.
- Dissolve fades both decks over black. Add and Multiply keep the base
  deck at full level while the incoming deck follows the fader.
- Recorded red/blue test: Dissolve moved from RGB 250/0/0 through
  64/0/127 to 0/0/253; Add produced magenta and Multiply black.
- Tap tempo averages recent taps and resets after a gap over 2 seconds.
  Quantised takes wait for the next beat. At 60 BPM, measured take delay
  was 0.04 s without quantisation and 0.16–0.81 s with it.
- VJ mode shows a control band across the programme column, a distinct
  window-border colour and side-by-side playlists labelled A and B.
- The band enters over one third of a second. Badge and frame pulse to
  the beat; the fader handle leans with movement and leaves a fading
  trail. Its readout stays on a dark background; controls contract to
  preserve fader width on small windows.

### Sources
- New: Code source, a per-pixel expression editable during playback.
  Accepts one expression or 3 comma-separated RGB expressions, e.g.
  `sin(x*12+t)*0.5+0.5, sin(y*9-t)*0.5+0.5, r`.
- Variables: `x`, `y` in 0–1; `cx`, `cy` in -1–1 from the
  centre; `r` radius; `a` angle; `t` seconds.
- Functions: `sin`, `cos`, `tan`, `abs`, `floor`, `fract`,
  `sqrt`, `min`, `max`, `mod`, `pow`, `atan2`, `step`,
  `clamp`, `mix`.
- Expressions compile once and are cached by text for CPU evaluation
  across cores. No runtime GLSL compiler is bundled: D3D11, D3D12, Metal
  and OpenGL use compiled SPIR-V, DXIL or MSL formats, and a compiler would
  add tens of megabytes plus backend translation.
- Compile errors retain the last picture and appear in the inspector.
  Division or modulo by zero and square roots of negative values are
  bounded instead of producing infinities. The language has a test suite.
- The editor colours functions, values, numbers, brackets, operators and
  RGB separators. Invalid names turn red while typing, using the same
  accepted names as compilation.
- Standard caret keys and click-to-place are supported. Variable/function
  chips insert text; functions include brackets with the caret inside.
  Examples are selectable from a picker.
- The editor mascot explains the hovered name and displays compile errors.

### Effects
- EFFECTS is now available on every cue kind, including patterns, stills,
  cameras, NDI and streams. Grain, Caustics and Vignette were verified on
  a colour-bar pattern through remote commands.
- Added live per-frame chain cost against the 16.7 ms budget at 60 fps,
  measured on the current machine and raster after processing runs.
  The 12-effect limit remains; over-budget chains are identified.
- Audio remains the master clock when effects exceed the frame budget:
  sound continues in real time and picture frames are dropped to keep sync.
- New: Schlieren, using the picture as a density field for a directional
  gradient, like knife-edge imaging of shockwaves or heat. Flat areas
  remain mid-grey; knife angle selects visible gradients. 4.7 ms at 1080p.
- New: Chladni, arranging the picture along stationary lines of a vibrating
  plate, based on figures catalogued in 1787. Two mode numbers set the
  shape: integers produce classical figures and intermediate values
  simulate off-resonance drive. 7.2 ms at 1080p.
- New: Wavefront solves a wave equation seeded by picture brightness.
  Waves retain inertia, interfere and reflect from frame edges.
  14.9 ms at 1080p.
- New: Crystallise grows grains from scattered seeds at different speeds
  until they meet. Each grain's lighting follows its direction to the
  seed, producing irregular lit facets. 15.7 ms at 1080p.
- New: Night Eyes keeps brightness immediate while colour catches up
  after movement, modelling fast colour-blind rods and slower cones.
  Purkinje shifts sensitivity towards blue. 3.8 ms at 1080p.
- New: Grain Flow smears along local picture structure using line-integral
  convolution and a structure tensor, following features rather than
  crossing their edges. Flat areas are unchanged. 13.0 ms at 1080p.
- All 6 effects fit a 60 fps frame at 1080p. At 3840x2160, measured costs
  are Night Eyes 14 ms, Schlieren 17 ms, Chladni 27 ms, Grain Flow 46 ms,
  Crystallise 54 ms and Wavefront 57 ms; Caustics is 23 ms.
  Heavy 4K effects can take several frames; use one at a time on a fast
  machine and measure with `--effect-bench <token> 3840x2160`.
- New: Caustics combines refraction with light concentration and spreading
  derived from the displacement field's divergence. Four crossed waves
  use different angles and rates.
- Caustics controls: Chop spans ocean swell to puddle ripples; Swell speed
  sets rate; Focus sets light concentration, compressing highlights to
  avoid clipping to white. 1.9 ms at 1080p.
- New: Feedback with Zoom, Spin, Drift and Colour bleed.
  Zoom makes inward/outward tunnels, Spin makes spirals, Drift offsets
  trails, and Colour bleed shifts trail colour as it fades.
- Feedback uses the brighter of live picture and decayed echo instead of
  adding them, bounding brightness to the input. Over 120 passes, output
  settled within 3 levels out of 255.
- Feedback clears on take. Multiple outputs sharing a deck advance it
  only once per frame. Measured at 1.0 ms at 1080p, 5.4x faster than the
  initial version with byte-identical output.
- New: Motion Puppet Memory accumulates motion and Spring returns it to
  rest. On the same driver, mean displacement changed from 10.5 to
  25.9 grey levels per pixel. Memory 0 retains the original per-frame
  motion field and preserves older shows.
- Time-based effects animate on stills: Grain, Ripple, Caustics and
  Feedback. On static colour bars, monitor pixels changed by 9.7%, 2.0%
  and 2.8% respectively for Grain, Ripple and Caustics over 1 second.
- Video effects still follow source frame indices, preserving repeatable
  grading and recordings.
- Pixel Sort now produces identical output for the same cue and frame
  on Windows, macOS and Linux.

### Modulation
- New: LFOs on every effect parameter and Amount. Toggle `~` beside
  a parameter to expose shape, rate and depth.
- Shapes: Sine, Triangle, Saw, Ramp, Square and Sample-and-hold.
  Sample-and-hold selects one value per cycle, reproducible for the same
  cycle number.
- Tempo sync uses musical cycle lengths from one quarter to 32 beats.
  Free-running rate changes multiplicatively, from one cycle per minute
  to several per second.
- Modulation centres on the existing value without a jump when enabled.
  Values remain within 0–1; near either end, the swing becomes asymmetric.
- Preview and output share one clock sampled per frame. Effects remain
  independently measurable and headlessly renderable; cues without LFOs
  avoid modulation-copy overhead.
- Only enabled LFOs are saved. Older shows load unchanged; new shows
  remain readable by builds predating LFOs.

### Companion and remote protocol
- New: `VJ ON|OFF`, `VJ MIX <0-1>`,
  `VJ BLEND <dissolve|add|multiply>`, `VJ TAP`, `VJ BPM <n>`,
  `VJ QUANTISE <on|off>`, `VJ DECKS <a> <b>`, `VJ STATUS`
  and `VJ TOGGLE`.
- New: `CODE GET`, `CODE SET <expression>` and `CODE EDIT`.
- New: `FX LFO <n> <A-E> on|off|shape|rate|depth|phase|sync|beats [value]`,
  where E controls Amount.
- Companion adds actions for crossfader, blend, tap tempo, BPM, quantised
  takes, deck assignment, effect creation, amount, parameters, LFOs and
  code-source expressions.

### Packaging
- Tags build and publish 6 packages: `-windows-x64-setup.exe`,
  `-windows-x64.zip`, `-macos-arm64.dmg`, `-macos-arm64.zip`,
  `.AppImage` and `-linux-x86_64.tar.gz`.
- Publishing uses artifacts from tested build jobs without rebuilding.
  Packaging jobs unpack their output and run the contained binary;
  published files are the same ones that passed `--smoke`.
- Publishing requires all 6 packages and takes notes from the matching
  version heading in this changelog.
- Packaging runs on every push to main; only publishing requires a tag.

### Diagnostics and interface
- `--effect-dump` now accepts a pass count for effects with state.
- Offline animation checks sample every effect at 9 frame indices and
  verify effects declared to animate.
- Preview checks measure edge energy as well as changed pixels using a
  held half-fractal, half-colour-bar frame, eliminating seek variation.
- Text in the timeline and cue inspector stays within its margins.

## 2026-08-27 - v0.86.0 (recordings that move, effects, a faster synth)

### Recording
- Fixed an issue where recordings repeated pictures instead of retaining
  the moving output. GPU readback is flushed and drained through a bounded
  queue; forced synchronous 4K60 readback captured 896 of 902 frames.
  Repeats no longer copy a 33 MB frame.
- Recording checks now count distinct pictures in the finished file,
  rather than relying only on reported frame totals.
- Segments carry continuous SMPTE timecode: each starts at the take's
  start plus frames already written. Verified across a tenth-minute
  boundary where drop-frame numbering skips no numbers.
- Fixed an issue where normal latency in the 3-frame readback pipeline
  triggered dropped-frame alarms. The alarm now checks for stale pictures
  and separately verifies that the writer drains.
- macOS and Linux gain asynchronous GPU readback. SDL 3.4 is now required.

### Video Synth
- Reduced 4K frame time from 35–40 ms to 6.1 ms, about 6 times faster.
  CRT processing now runs before upscaling; removed an overwritten
  33 MB clear per frame.
- Recording a synth cue improved from 233 of 360 frames with 12 alarms
  to 354 frames with no alarms.

### Effects
- New: ordered per-cue chain with Invert, Posterise, Solarise, Threshold,
  Vignette, Grain, Scanlines, RGB Split, Temporal Dither and Motion Puppet.
- Temporal Dither advances a reduced-palette dither each frame, allowing
  shade integration at 60 Hz. Pausing exposes the checkerboard.
- Motion Puppet uses a driver clip's codec motion vectors to displace
  the cue, without showing the driver on output. A camera can therefore
  follow motion from another clip.
- `--motion-probe <file>` assesses drivers. A mostly static test clip
  moved 1.7% of cells with no visible effect; a rotating clip moved 50%
  with strong displacement.
- Preview applies the same grade and effect chain with or without an
  armed output. All 15 pixel effects changed a fixed, seeked-and-paused
  frame during preview checks with no output armed.
- Expanded from 6 to 40 named parameters across 18 effects:
  Invert pivot and channel spread; Vignette size/falloff; Grain size
  and shared-channel film or separate-channel video noise; Scanlines
  darkness; RGB Split angle and green split; reverse Pixel Sort;
  Ripple frequency/speed; Kaleidoscope rotation; Reaction Bloom seed
  density and white-lifting glow.
- Only parameters used by an effect appear. Parameter checks verify
  every named control changes the picture.
- New parameter defaults reproduce older shows. All 15 pre-existing
  effects rendered byte-identically against the previous implementation
  at saved-show defaults. New and old show formats remain mutually
  readable, including the 2 added parameter slots.
- Optimised effects with exact channel lookup tables, parallel rows
  except for Block Glitch, reusable workers for dependent simulation
  steps, and bulk row shifts for Block Glitch.
- All optimised results were compared byte for byte with the previous
  implementation and remained identical.
- At 4K, table-based effects take 1.5–2.6 ms; Pixel Sort, warps and
  Dye Advect take 25–70 ms, dominated by scattered reads across a
  33 MB frame. Reducing effect detail can lower cost.
- New: Dye Advect carries colour along the picture's own structure,
  perpendicular to the luma gradient. Multiple short backward steps
  follow curves and preserve edges.
- New: Reaction Bloom uses picture-seeded Gray-Scott reaction-diffusion,
  with hundreds of iterations per frame producing coral, veins and
  dividing spots associated with Turing's 1952 patterns.
  One Feed/Kill control follows active wave, labyrinth, coral, worm
  and hole presets; a new shot seeds new growth.
- New: Lightspeed combines relativistic aberration with Doppler colour
  and brightness shifts. The centre opens, edges compress, forward light
  shifts brighter/blue and side light dimmer/red. A per-frame radial
  lookup replaces per-pixel trigonometry.
- Fixed luma-channel selection so Luma Displace follows visible brightness.

### Performance
- `--effect-bench` results at 1920x1080, median of 11 frames, all within
  a 60 fps frame budget:
- Scanlines 0.65 ms; Solarise 0.64 ms; Posterise 0.67 ms;
  Temporal Dither 0.74 ms; Invert 0.78 ms; Channel Offset 0.87 ms.
- Threshold 0.93 ms; Grain 1.74 ms; Vignette 2.29 ms;
  Block Glitch 2.70 ms; Luma Displace 5.59 ms; Polar Warp 7.50 ms.
- Ripple 7.19 ms; Relativistic 8.05 ms; Pixel Sort 9.13 ms;
  Kaleidoscope 10.8 ms; Dye Advect 14.9 ms; Reaction Bloom 15.6 ms.
- `--effect-bench <token[:amt[:a[:b]]]> [WxH] [frames]` reports median
  frame cost and the proportion of a 60 fps budget.

### Cues
- New: PDF import as one ordinary image cue per page, in document order
  and named after it, e.g. `keynote 1`, `keynote 2`. Each page uses
  HOLD until the next take; it can fade, crossfade, carry effects or be
  reordered without a document renderer running during the show.
- Pages render as PNG at 3840 pixels wide into the state directory,
  leaving the source document's folder untouched.
- Rendering uses each platform's existing engine: Windows' PDF engine
  used by Edge, macOS CoreGraphics used by Preview, and Linux
  `pdftoppm` from `poppler-utils`. Missing Linux support is reported;
  no PDF library is bundled.
- Target width accounts for Windows' 96-DPI units, macOS' 72-DPI points
  and Linux's DPI-based renderer. Windows checks the first PNG width
  and corrects for applied display scaling.
- The same PDF measured 3840 pixels wide on Windows and Linux Mint
  with Poppler 24.02; heights differed by at most one pixel from rounding.
- Rendering runs in the background; a 100-page deck takes seconds.
- Keynote exports with one page per build import as one cue per stage.
  Static decks can use Deckboy's own slide transitions.
- Dropping `.pptx`, `.ppt`, `.key`, `.odp` or `.pps` explains
  supported import/capture routes.
- `Page Down` and `Page Up` take the next and previous cue, supporting
  USB keyboard clickers such as D'San Perfect Cue, Logitech and Kensington.
- Schedules start from the running show's current time; opening at 2 pm
  does not fire missed morning cues.

### Interface
- Launch now shows the first rendered splash or loading frame instead of
  an empty window.
- Copy chain/Paste chain at the foot of EFFECTS copies effects without
  geometry, fades, crop or colour. Paste applies to all selected cues
  and includes the motion driver.
- Whole-cue COPY also includes the effect chain and motion driver.
- Motion drivers have an inspector thumbnail, position, field count and
  a clickable/draggable scrub bar. Preview and output share one driver
  advancement per frame; the thumbnail reuses the decoded driver picture.
- Removing or replacing the final Motion Puppet, clearing the chain or
  pasting a chain without one also removes its driver. Bypassing retains
  the driver and its settings.
- Added typed editing for 18 Video Synth, tone and chip-synth values:
  speed, scale, feedback, zoom, audio reactivity, detail, smear, glitch,
  CRT, sprite spin, level, frequency, note, attack, release, mod depth,
  mod ratio and retrigger. `Shift` while dragging gives fine adjustment.

### Remote protocol and diagnostics
- New: `FX COPY` and `FX PASTE` for effect chains.
- `HELP` lists effect commands; `FX LIST` returns its list to the
  client instead of displaying only a toast.
- `GOEND` jumps the playing cue to its final moment.
- New: `--effect-dump <token[:amount[:a[:b]]]> <in.ppm> <out.ppm> [frame]`
  processes one picture without a window, decoder or timing dependency,
  reporting cost. The offline sweep runs all effects in seconds and
  can produce a contact sheet.
- `--inspector-scroll` reaches offscreen inspector content, alongside
  `--settings` for opening a settings tab.
- The action audit checks missing handlers, unreachable controls and
  duplicate settings IDs. Checked 257 actions with no orphans.

### Known issues
- PowerPoint PDF export flattens builds to their final state and removes
  transitions. Use a live PowerPoint window-source cue for original
  animation and clicker control.

## 2026-08-24 - v0.85.0 (program recording, audio in, the synth sources)

### Recording
- New: programme recording from RECORD in the bottom bar's OUTPUT group.
  The button pulses while armed and displays file size. Recording has its
  own destination setting, separate from the encoder queue.
- Recording raster and rate are independent of programme output and
  default to following input. `RECFORMAT 1920x1080 59.94` scales a
  4K programme on the GPU before readback, reducing transferred bytes
  to one quarter.
- Broadcast rates use exact fractions: 23.976 is 24000/1001, not 23.98.
- Constant frame rate contains `rate x elapsed` frames. Missing pictures
  repeat the last frame; inability to keep up is reported once per second
  in output health and the show log.
- Timecode can start at a specified value, time of day or zero, with
  drop-frame, non-drop and automatic rate-based selection. Drop-frame
  supports 29.97 and 59.94; at 29.97 it skips 2 timecode numbers each
  minute except every tenth. It never drops video frames. The file
  carries the SMPTE flag.
- Codecs: ProRes LT/422/HQ/4444, DNxHR LB/SQ/HQ/HQX, H.264 and HEVC,
  with corresponding containers, pixel formats and vendor tags.
- Segment by minutes or megabytes, with a 3.8 GB ceiling for FAT32.
  Fragmented recordings remain playable after a power cut; clean stop
  remuxes to ordinary MP4, as in OBS.
- Windows uses asynchronous GPU readback and disables control-window vsync
  while recording. Verified frame-exact from a 4K programme: 2160p25,
  2160p30, 2160p50, 2160p59.94, 1080p50, 1080p29.97 and ProRes HQ 1080p25.
- macOS and Linux use portable readback in this version. Measured
  frame-exact at 1080p50, 1080p59.94 and 2160p25; behind at 4K above
  30p, with the dropped-frame alarm active.

### Audio
- New: microphone and line input with device selection, gain, clipping
  indicator, mono folding and recording bitrate.
- Input routes to programme, streams and recording. Streams and recordings
  now carry live audio on Windows.
- New: ASIO driver enumeration and direct cue-audio output through a
  real-time buffered callback, using the bundled SDK. Mismatched device
  sample rates are converted instead of rejected.

### Sources
- New: tone generator with diagnostic displays and a visual on/off control.
- New: 2A03 and FDS chip voices in one SYNTH section, selectable from
  SOURCE and controlled by parameters, MIDI or the computer keyboard.
- New: Video Synth with oscillators, mirrors, feedback, glitch stack,
  hardware palettes, CRT and a 95-glyph ASCII Text Mode.
- Sprite sets load from `data/sprites`, with per-tile rotation, flip,
  jitter and chaos. A picker imports a sprite sheet or sprite folder.

### Stage timer
- Added custom colours, 6 chimes, a silent rest, event logo and message
  placeholders.

### Cues and interface
- HAP conversion suggestions now use measured benefit figures.
- Datamosh adds EXTREME and per-cue encoder overrides.
- First launch shows the green Deckboy wordmark; subsequent splash
  images rotate by theme.
- Removed redundant Source suffixes from source-type labels.

### Validation
- Windows, macOS and Linux builds and smoke checks passed.

## 2026-08-20 - v0.84.0 (datamosh, HAP, stage timer, show log)

### Effects
- New: per-cue Datamosh withholds keyframes so P-frames move the previous
  picture using their motion vectors.
- Enabling Datamosh prepares media in the background. The cue continues
  playing the original until the complete transcode is available, including
  takes during preparation.
- CLASSIC uses MPEG-4 Part 2 for persistent motion smearing.
  SUBTLE uses H.264, whose intra-coded macroblocks refresh regions and
  heal the smear within a few frames, especially on detailed pictures.

### Playback
- New: HAP playback through a bundled container parser and Snappy
  decompressor, avoiding ffmpeg's CPU expansion of DXT to RGB.
  All-intra frames allow direct seeking without decoding forward.
- Added HAP sample generation for testing; ffmpeg requires a libsnappy
  build to encode HAP.

### Stage timer
- New: Timer cue with countdown, count-up and time-of-day modes,
  amber/red thresholds, overtime, message line and progress bar.
- Seven-segment and dot-matrix digits use geometry, rendering identically
  across machines without depending on installed fonts.
- Timer run, hold, reset and nudge are independent of cue transport,
  keeping the display on air while the clock is operated.

### Desk and cues
- New: show log records takes, blocked takes, stops, reracks, panics
  and show opens with wall-clock time and elapsed milliseconds.
  Each write is flushed.
- New: scheduled starts at wall-clock times without external timecode.
  Crossing a scheduled time triggers the cue even across a long frame;
  daily schedules re-arm at midnight.
- New: named cue markers. Jumps seek without retaking or blinking the
  picture; backward stepping has tolerance to return to a just-passed
  marker.

### Media encoder
- Added 22 output formats with availability checked against the installed
  ffmpeg, per-job hold/reorder and progress reporting.
- The queue defaults to one job at a time to preserve playback resources.
  The format picker encodes the selected format.

### Interface and packaging
- Interface chrome uses Press Start 2P, with a separate readable filename
  face. Cue-row icons stay within their boxes.
- Added 4 splash scenes.
- Child processes close with Deckboy; transcodes cannot outlive the app.

## 2026-08-19 — v0.83.2 (media encoder: queue, presets, progress)

### Media encoder
- New: encoder queue with a concurrency limit, default 1.
  CONVERT ALL FLAGGED on a 31-cue show queues all 31 and runs one.
- Progress follows ffmpeg's `-progress pipe:1` and `out_time_us`
  against media duration. It remains indeterminate until the first
  update, normally about once per second.
- Added 4 presets, selectable in the tab or through `ENCODEPRESET`:
  Delivery H.264 using NVENC with libx264 fallback, Proxy 720p,
  Match Source and Datamosh.
- Datamosh uses libx264 with `-bf 0 -sc_threshold 0 -refs 1 -g 120`.
  Verified B-frames changed from 1 to 0, references to 1 and GOP from
  `IBBPBBP` to `IPPPPPP`, with regular 2.0 s keyframes.
- Normal and Datamosh encodes both retained 1200 frames and 20.000000 s,
  allowing replacement without shifting sync. Datamosh writes
  `<stem>_mosh.mp4` beside the source without replacing it.
- NVENC is excluded from Datamosh because it ignores reference/scene-cut
  controls and inserts its own IDR frames.
- Queue controls: pause/resume, cancel all and per-job cancel.
  Cancelling stops ffmpeg and deletes the partial output.
- The busy panel reuses the startup mascot, with a progress bar per job
  and contextual text.
- New: MOSH: SMOOTH / CHUNKY. Smooth uses H.264 deblocking for flowing
  edges and writes `_mosh.mp4`; Chunky uses MPEG-4 Part 2 without
  deblocking for hard edges and writes `_mosh.avi`.
- Both recipes were verified with no B-frames, `IPPPPPP` GOPs and
  matching frame counts, preserving source interchangeability.
- Added 22 formats, offered only when present in `ffmpeg -encoders`.
  Includes ProRes 422/4444, DNxHR, QuickTime RLE, VP9, AV1, FFV1,
  MJPEG, GIF, PNG sequence, WAV/MP3 stems, HAP, HAP Alpha and HAP Q.
- Quality controls are codec-specific. Bulk encoding 5 or more cues
  to a mastering codec warns about disk space first.

### Windows
- Child processes terminate with Deckboy. Verified by forcibly closing
  Deckboy during an encode: the ffmpeg process count fell from 1 to 0.

### Interface
- Encoder cards, rows and body text now follow UI Scale and theme ink
  colours. PRESET and queue text use measured label widths.
- Added beach, autumn rooftop, winter campfire and Brooklyn waterfront
  splash scenes. Greyscale masters are gamma-matched to the existing
  pool for per-theme tinting.

### Documentation
- Added implementation plans for Datamosh and HAP playback.

### Known issues
- HAP still uses ordinary CPU DXT-to-RGB decode in this version, making
  it slower than H.264 with much larger files. Fast HAP playback and
  the Datamosh effect remain planned.

## 2026-08-16 — v0.83.2 (macOS: portable state, a real CLI, a protocol that answers)

### Packaging and storage
- Separated read-only bundled themes, fonts and sounds from writable state,
  preserving macOS app signatures and supporting read-only/non-writable
  installations.
- State location order: `DECKBOY_STATE_DIR`; otherwise the data folder
  if writable and outside an app bundle; otherwise per-user application
  data. Portable Windows and Linux installations retain their behaviour.
- Per-user paths: `%APPDATA%\Deckboy`,
  `~/Library/Application Support/Deckboy` and
  `$XDG_DATA_HOME/deckboy`.
- Existing show and last-opened pointer migrate once, preserving the
  current show during an upgrade. Soak logs and `_converted` media
  also use the state directory.

### Command line
- Added `--help` listing every flag.
- Option flags work in any position:
  `--decode-bench clip.mp4 --no-inproc-decode` and
  `--no-inproc-decode --decode-bench clip.mp4` are equivalent.
- `--flag=value` and `--flag value` are both accepted.
- Unknown flags and missing operands print an error and exit with code
  `2` instead of silently opening the interface.
- A bare path opens a show or imports media. The Windows installer's
  `.deckboy` association can use `"Deckboy.exe" "%1"`.

### Remote protocol
- Every command returns `OK <VERB>`,
  `ERR unknown command: <VERB>` or `ERR <VERB>: <reason>`.
  `HELP` lists supported commands. Companion ignores acknowledgements
  and logs errors.
- Changed: `MASTERVOL` uses percentages, matching `STATE`, toasts,
  Companion, MIDI CC and OSC. `MASTERVOL 60` means 60%.
- Explicit `150%` and `1.5x` are accepted; bare fractional values
  at or below 2 retain multiplier interpretation for older scripts.
  Out-of-range values are rejected instead of clamped.
- Added `RERACK`, completing remote access to all 4 transport buttons;
  command documentation matches the implemented verbs.

### Playback
- Audio streams close before their owners, audio decode is synchronised
  with device swaps, and PiP overlay playback closes while the renderer
  is still available, giving shutdown a consistent order.

## 2026-08-09 — v0.83.1 (macOS in the field, and proper installers for all three)

First macOS field run and first release with installers for all 3 platforms.

### macOS
- Import, open, save and relink use native in-process file dialogs, shared
  across platforms, with thread-safe result handling and retained filters.
- New: `.heic` and `.heif` still imports using HEIF reconstruction.
  Verified with an iPhone camera-roll file.
- Still-image decode reports failures separately from requests superseded
  by the next cue.
- Splash controls size from measured text, retaining full labels with
  wider macOS and Linux fonts.
- Added a native app icon from the master artwork.

### Audio and remote control
- Bundled libltc in macOS and Linux portable builds so LTC works without
  a separate install. Runtime discovery checks beside the executable first.
- Verified identical OSC, Companion, HyperDeck, Art-Net and TSL tally
  behaviour on Windows, macOS and Linux.

### Packaging
- Bundled ffmpeg is reachable on macOS and Linux.
- New: macOS `.dmg` with drag-to-Applications installation. Moving out
  of Downloads avoids App Translocation; CI mounts and checks the image.
- New: Windows Inno Setup `.exe` with Start Menu entry, optional desktop
  shortcut, opt-in `.deckboy` association and uninstaller.
  Install, run and uninstall were verified.
- New: self-contained Linux AppImage for current distributions.
  Verified with a cleared environment, finding both ffmpeg and libltc.
- Packaging documentation covers builds for every format.

### Diagnostics
- Linux and macOS write symbolised `deckboy-crash.log` reports.

### Known issues
- macOS notarisation and Windows code signing are not yet available because
  the required accounts are absent. Downloaded macOS builds need a one-time
  quarantine removal with `xattr -dr com.apple.quarantine`; Windows
  displays an unknown-publisher prompt on first run.
- HEIC requires ffmpeg 7.1 or newer for HEIF demuxing. It works on macOS
  but not in Linux builds using Ubuntu 24.04's ffmpeg 6.1.

## 2026-08-08 — v0.83.0 (portable macOS bundle)

### macOS

- New: portable `Deckboy.app` in `Deckboy-<VERSION>-macos-<arch>.zip`,
  equivalent to the Windows portable zip.
- Bundles all non-system libraries, including transitive dependencies, in
  `Contents/Frameworks`; references use `@rpath` instead of build-machine
  Homebrew paths.
- Re-signs binaries ad-hoc, inside-out, after rewriting library references so
  Apple Silicon accepts their signatures.
- Stores bundled data in `Contents/Resources`, keeping `Contents/MacOS`
  code-only. Renaming the app does not affect resource discovery; build-tree
  launches are unchanged.
- Includes camera, microphone and local-network usage descriptions required by
  macOS for camera and microphone access.

### Packaging

- Excludes the build machine's last-opened show pointer and default show, as
  on Windows.
- macOS CI packages on a Mac, rejects remaining `/opt/homebrew` or
  `/usr/local` binary references and build-machine state, and runs
  `codesign --verify --deep --strict`.
- CI runs `--self-check` and `--smoke` from inside the bundle to check
  relocated libraries and bundled data.

### Known issues

- No Developer ID signing, notarisation or universal binary. Downloaded zips
  require `xattr -dr com.apple.quarantine`, as documented in the bundled
  README.
- Browser cues, Spout and D3D11VA zero-copy decode remain Windows-only.

## 2026-08-08 — v0.83.0 (NMOS IS-04/IS-05: the 2110 senders become discoverable)

### NMOS

- New: IS-04 v1.3 Node API over HTTP, exposing node, devices, sources, flows
  and senders. Receivers are an empty list; Deckboy is a source device.
- Registers resources in dependency order: node, device, source, flow, sender.
  Heartbeats run every `5 s` against the registry's default `12 s` health
  timeout.
- A heartbeat `404` triggers re-registration after a registry restart. An
  unavailable registry retries with backoff from `1 s` to `30 s`.
- New: IS-05 v1.1 Connection API with per-sender constraints, staged state,
  active state and transportfile. Controllers can stage changes before
  activating them; the transportfile matches the SDP shown in Settings.
- IS-05 `PATCH` applies `master_enable` and `transport_params` with
  `activate_immediate` to the sender before replying. Changing the multicast
  group moves the stream; paired audio follows the video base port at `+2`.
- Resource IDs use UUIDv5 with a fixed Deckboy namespace and stable per-output
  seed. Saved controller routes survive app restarts without storing IDs on
  disk; three seeds matched Python's UUIDv5 results byte for byte.
- Controls are in `Settings > Video Outputs > Devices`, below ST 2110. Remote:
  `NMOS ON|OFF|STATUS|REGISTRY|PORT|NIC`, matching the existing `ST2110`
  command.
- `LOCAL ONLY`, the default, withholds registration because the Node API
  listens only on loopback. Settings and the arming toast explain why.
- AMWA NMOS Testing Tool `IS-05-01`: `36` passed, `2` failed for unsupported
  scheduled activation, `23` receiver tests not applicable.
- Verified against the AMWA reference registry `nmos-cpp` on a separate Linux
  machine: `1` device, `2` sources, `2` flows, `2` senders, `0` receivers. LAN
  SDP retrieval through `manifest_href` and an IS-05 `PATCH` to
  `239.77.7.7:22000` were reflected in the served SDP; registry expiry was
  `12 s`.

### Outputs

- Changed: the SDP origin address uses the route to the stream's destination
  multicast group. Verified with ProtonVPN active: the LAN NIC was selected
  instead of the tunnel or loopback.
- Destination address lookups are cached with a `30 s` refresh.

### Known issues

- No mDNS or DNS-SD registry discovery, or peer-to-peer discovery. Enter the
  registry URL manually.
- Scheduled activation is unsupported: `activate_scheduled_absolute` and
  `activate_scheduled_relative` return `501`; activation is not gated by the
  PTP clock.
- No IS-05 bulk staging (`501`), receivers, IS-07, IS-08, HTTPS or IS-10
  authentication.
- ST 2110 output is not PTP-locked or narrow-model paced.
- The `IS-04-01` Node API conformance suite has not been run; it requires the
  tool's registry and unsupported DNS-SD.

## 2026-08-07 — v0.82.1 (patterns hold a flat footprint)

### Patterns

- Pocket Test caches its static layer for a bounded set of raster sizes,
  allowing output and cue preview to retain their own cached sizes.
- Animated patterns reuse their existing frame storage.
- Fixed an issue where a pattern showed a stale video surface when played
  after a hardware-decoded video cue.
- Measured at `3840x2160`: private commit was `244 MB` idle, `265 MB` during
  video, `244 MB` for static SMPTE bars, `242 MB` for animated Test Bars and
  `245–246 MB` for Pocket Test; each had a `1 MB` swing.
- Pocket Test output measured a steady `60.0 fps` at 4K, with byte-identical
  rendering.

### Cues

- Changed: the right-click menu deletes the live cue in one click. The item
  reads `delete LIVE cue` and uses a stronger red.
- Keyboard `Delete` still asks for confirmation.

## 2026-08-07 — v0.82.0 (SMPTE ST 2110 output, PTP, dual streaming, safety UI)

### Outputs

- New: SMPTE ST 2110-20 uncompressed YCbCr 4:2:2 video, in `10-bit`
  (`2 px / 5 octets`) or `8-bit`. Supports RTP Sample Row Data descriptors,
  marker-bit framing, BT.709 studio-swing conversion, multicast TTL, NIC
  pinning and SDP with exact rational frame rates.
- Verified FFmpeg reception as `yuv422p10le` and `uyvy422`, with the correct
  picture.
- ST 2110-21 pacing spreads packets across the frame interval on a separate
  sender thread, without holding the render loop.
- New: ST 2110-30 / AES67 audio at `48 kHz`, with `1 ms` L24 packets carrying
  the same audio sent to the PA. Verified reception as
  `pcm_s24be, 48000 Hz, stereo`.
- New: PTP slave (IEEE 1588 / ST 2059) follows a grandmaster on a configurable
  domain and disciplines the RTP media clock. SDP advertises `ts-refclk:ptp`
  only when locked.
- Fixed an issue where edge feathering faded across the picture instead of
  forming an edge ramp. Works with and without perspective warp.

### Streaming

- SRT and RTMP can run simultaneously, with independent destination
  configurations.
- SRT controls include caller/listener mode, latency, passphrase and stream
  ID. These merge into the URL; manually entered URL values take precedence.
- RTMPS retains its secure transport; GOP length follows encoder settings.

### Timecode

- New: `--ltc-generate` generates LTC at `24`, `25` and `30 fps`, verified by
  decoding it in Deckboy, including midnight rollover.

### Desk

- New: `BLACKOUT` button beside `CLEAR`, also available with `B`.
- Changed: `Backspace` deletes cues; `U` clears overlays.
- Changed: successive `Escape` presses return to the control window, clear
  output, then quit.
- Added ten missing bindings to the shortcuts overlay.
- The `OUTPUT` group shows animated on-air indicators for each stream type.
- Fixed an issue where `SETTINGS` could not be opened when a scrolled-away
  inspector dropdown overlapped its button.
- Restored refresh-rate, bit-depth and raster-mode controls. Removed
  approximately `1,646` lines of superseded inspector implementation and `21`
  unreachable control handlers.

### Audio

- Loudness normalization uses a look-ahead peak limiter so requested gain
  reaches the deck audio path; a `-26.8 LUFS` source requesting `+10.8 dB`
  receives that gain.
- Changed: waveforms use a dB scale with headroom, showing gain changes that
  previously saturated the linear display above approximately `-6 dBFS`.
- Waveform analysis covers the first `5 minutes` of each file.

### Patterns

- Fixed an issue where `--pattern-dump` ignored its size argument for some
  patterns.

### Fonts

- Disabled UI font kerning to keep words such as `Target URL` intact.

### Packaging

- Packages exclude build-machine state.
- Crash reports include a symbolised stack in `data/deckboy-crash.log`,
  including crashes on file-dialog threads.

### Known issues

- ST 2110 uses software timestamps and wide-model pacing; no NMOS discovery.
  Limits are stated in the interface and feasibility documentation.
- LTC generation is not yet connected to a live audio output.

## 2026-07-31 — v0.81.4 (MIDI input on every platform)

### MIDI

- Added Windows and macOS MIDI input through RtMidi. Note and CC input uses
  the same command handling and documented mappings as Linux ALSA.
- New remote command: `MIDI ON|OFF|TOGGLE`, allowing Companion to arm MIDI
  without opening Audio settings.
- `--self-check` reports `midi-runtime` and the RtMidi port count.
- MTC quarter-frame and MMC/MSC SysEx remain ALSA-only; RtMidi input exposes
  channel-voice messages only. The integration catalogue names these limits.

### Diagnostics

- `--self-check` reports the cross-platform UDP NMC bridge on every platform.
  On Windows, it binds its port and reports `nmc[on,ok]`.

## 2026-07-30 — v0.81.3 (OSC Query on Windows, the full DeckLink card)

### Remote protocol

- Added OSC Query on Windows. Verified: `OSCQUERY ON` binds TCP port `5511`;
  an HTTP GET returns the OSC Query page with mirrored `/deckboy/state`
  feedback.

### Outputs

- Fixed an issue where the DeckLink `10-BIT` toggle and NDI `KEY` control
  extended outside their panels at some font sizes.
- NDI, DeckLink, Edge Blend and AOI sections size their headers and rows
  consistently.

## 2026-07-30 — v0.81.2 (genuinely dark themes)

### Themes

- Changed: bottom-bar groups, playlist body, deck list and timeline lanes use
  `screen_tile` and `screen_fg`, introduced in v0.79.3. The `15` themes
  defining these roles now draw dark structural panels.
- Themes without these roles retain their appearance: tile falls back to
  `screen_light`, foreground to `screen_deep`. The `gameboy` theme is
  unchanged.
- The library supports bright moulded cases, dark tinted chassis and
  true-black OLED terminals.

### Audio

- Fixed an issue where mono waveforms lacked the over-scale clip tint or drew
  outside their lane at higher gain trims. Both waveform views now use the
  same drawing behaviour.

### Build

- Verified CI on Windows, macOS and Linux.
- Fixed an issue where `-DENABLE_MIDI=ON` configuration failed with a
  CONFIG-package SDL3 installation. PkgConfig discovery now runs for every
  configuration.
- Display-topology support builds with both stable SDL `3.2.x` and `3.4`.

## 2026-07-30 — v0.81.1 (theme variety, honest LTC reporting, README)

### Themes

- Reworked `25` themes into three families: moulded cases with muted shells
  and saturated LCDs, dark tinted chassis with bright text, and true-black
  OLED terminals.
- OLED themes: `dark`, `virtual-boy`, `famicom`, `captain-falcon`,
  `game-and-watch`.
- `gameboy`, `pocket`, `sp`, `advance` and `color` retain their existing
  designs.
- Case colours use low saturation because `shell_inner` fills most interface
  panels; stronger character colours are reserved for the screen.
- All `30` themes passed the theme contrast audit.

### Timecode

- `--self-check` reports `ltc-runtime: ok` when the LTC library is available
  and `missing (...)` otherwise, on every platform.
- Windows loads `ltc.dll` at runtime; the portable zip includes it.

### Build

- Fixed an issue where `ENABLE_DECKLINK=OFF` builds failed to link. Both
  enabled and disabled builds include the required DeckLink support or
  fallback.
- CI runs on pushes and pull requests to the current branch, installs SDL3 on
  all three platforms, and uses one configure step per platform.
- CI runs smoke tests alongside `--self-check`, plus a separate Companion
  module test job.

### Documentation

- Updated the README to lead with the portable zip and Companion module, use a
  consistent theme count, and identify released features as available.

## 2026-07-29 — v0.81.0 (preview locked to output, display hot-plug, Companion module)

### Program monitor

- Changed: the control preview samples the finished program composite on every
  presented output frame, at full output rate instead of the approximately
  `10 fps` hardware-frame download path.
- Downscaling before readback reduces each transfer to approximately `0.5 MB`,
  from `3–12 MB`. Synchronization was checked by capturing both windows in
  both orders against a burned-in frame counter.
- The preview is taken before warp, AOI and edge blend so warp handles remain
  over an unwarped image. With no window output armed, the existing
  decoder-frame preview remains in use.

### Outputs

- Added detection of display connections, disconnections, replacements,
  desktop rearrangements and resolution changes while Deckboy is running.
- Display changes are debounced to allow the operating system's display
  topology to settle.
- Affected outputs move to their assigned displays even while fullscreen;
  unaffected outputs remain in place.
- When a pinned display disappears, its output becomes windowed and hidden
  with health `display missing: <name>`. It restores when that display
  returns, leaving the control screen available.
- Display-change toasts name the display, total display count and number of
  outputs moved, for example
  `display connected: DELL U2720Q (2 total) — 1 output re-homed`. `RESCAN`
  forces reassignment even when the topology has not changed.

### Interface

- Fixed an issue where neighbouring controls had misaligned labels. Panels and
  labels now use the same bounds, with width-dependent padding and consistent
  ellipsis and clipping.
- Settings cards and Video Outputs sections use consistent header heights;
  `CONNECTED DISPLAYS > IDENTIFY` stays inside its header.
- Reworked About into two aligned columns beneath the wordmark, version and
  build date.
- `PROJECT` lists copyright, GPL-3.0-or-later rights, source, warranty
  disclaimer, live session ports and theme.
- `BUILT WITH` lists the platform, SDL3/FreeType, FFmpeg, SDKs enabled in this
  build, timecode, font licence and key reference.

### Patterns

- New: `Test Clock (sync + latency)`, with colour bars, an aspect-check
  circle, scrolling hue band, seconds and frame counter, and exact timecode.
  Photograph two displays to compare synchronization.
- Aliases: `testsrc1`, `sync-card`, `latency-clock`.

### Audio

- Changed: cue gain trim spans `-40..+40 dB` consistently in editing,
  normalization, waveform display, playback, saved shows and remote control. A
  `-34 LUFS` source can receive the requested `+17.8 dB`.
- Normalization measures true peak in the same analysis pass and limits boost
  to keep peaks below `-1 dBFS`. The result toast identifies peak-limited
  adjustments, for example
  `normalized: -0.9 dB (was -25.7 LUFS) - peak-limited at -0.1 dBFS`.
- Over-scale waveform columns use the theme's danger colour as a clip warning
  and respond to gain changes.
- Toasts size to their text. Normalization results remain visible for `2.6 s`,
  or `3.2 s` when peak-limited.

### Companion

- New: Bitfocus Companion module replaces the Generic TCP/UDP setup. It polls
  `STATUS` for cue tally, transport colour, output health, a connection
  watchdog and derived countdown.
- Includes transport, cue select/take/goto, seek, levels, output, find and
  raw-command actions; `9` feedbacks; approximately `70` variables; and wired
  presets.
- Parser tests use a captured Deckboy status reply.
- Configuration and connection errors explain that Deckboy defaults to
  localhost-only access.

## 2026-07-22 — v0.80.2 (waveforms show gain, normalize feedback, SKIP button)

### Transport

- New: timeline skip buttons `>|` and `<|`, keys `.` and `,`, and remote
  commands `SKIP` and `SKIPBACK`.
- `>|` takes the next playable cue immediately using the same order as
  end-of-cue advance: goto targets, shuffle, playlist loop and missing-media
  skipping.
- `<|` takes the previous playable cue in list order, ignoring goto targets
  and shuffle.

### Audio

- Changed: cue gain trim scales waveform amplitude live in the inspector
  thumbnail, video-cue audio strip, timeline audio lane, active-cue mini view
  and output-monitor overlay. Gain edits and R128 normalization update the
  visible transients.
- Normalization reports `normalize: selection has no file-backed audio` when
  no selected cue has file-backed audio.

## 2026-07-18 — v0.80.1 (fast on slow drives, a DMG sound pack)

### Desk

- Improved responsiveness with large playlists (`1,400+` cues) on slow USB and
  exFAT drives by caching resolved media paths per show after their first
  lookup.
- Changed: the missing-media scan runs in the background at startup and when
  opening a show, allowing the splash to appear immediately. The
  `N media missing (RELINK)` toast appears when scanning finishes.

### Audio

- New: DMG-style UI sound synthesis with two pulse channels at hardware duty
  cycles, a `15-bit` LFSR noise channel, `4-bit` quantized envelopes and
  NR51-style stereo placement.
- New: swung startup chiptune with an original YMCK-inspired jazz melody over
  the Giant Steps major-third cycle: `B△7 → D7 → G△7 → B♭7 → E♭△7`.
- The startup jingle respects `little bloops`; ordinary UI sounds wait until
  its final chord finishes.
- New sounds: refused-action buzzer for a take blocked by missing media,
  dive-and-whoosh for `PANIC` / `Esc`, and a dice-roll trill when shuffle is
  enabled. Existing UI sounds are unchanged.

### Cues

- Added live PiP inspector controls: source/type, `TL/TR/BL/BR` corner
  presets, `SM/BIG/70-30` size presets, `CLEAR OVERLAY`, `GEOMETRY`, `KEY` and
  `METADATA`.
- SRT, RTMP, RTSP, UDP and NDI source cues now expose `PLAYBACK` controls for
  fades, transition and style, and audio; `METADATA` includes editable URL or
  NDI source name, tag, notes and cue ID.
- Audio cues now expose the same `AUDIO` controls as video cues: gain trim,
  pan, mono downmix, output pair, independent audio fades and R128
  normalization.
- Fixed an issue where inspector sections ending in a status line could not be
  fully reached by scrolling.
- Fixed an issue where dropdown click areas persisted after changing the
  selected cue.
- The empty inspector displays `NO CUE SELECTED` once.

## 2026-07-15 — v0.80.0 (settings overhaul, stereo waveforms, panic audio, Test Bars)

### Settings

- Changed: every tab uses one dialog size, sized for the busiest tab.
- AOI edits `X / Y / WIDTH / HEIGHT` in output pixels, with `16 px` minus/plus
  nudges, click-to-type values and a `FULL` reset. The header shows the
  current rectangle, for example `1920x1080 @ 960,540`.
- AOI storage remains four edge fractions; show files remain compatible in
  both directions.
- Edge-blend values also use output pixels.
- Tabs size to their labels so `Video Outputs` reads in full.
- `Toggle Fullscreen` and `Orientation` share a row; the Display & Raster card
  uses its reserved space.
- Fixed an issue where About displayed a duplicate `v` before the version.

### Audio

- Changed: waveform channel layout follows the audio content, measured sample
  by sample from side-signal energy. Stereo content shows separate L/R lanes;
  mono content in a stereo container uses one full-height lane.
- Stereo detection also applies to older cues without channel-count metadata.
  Opening a show fills missing channel counts through a background media
  probe.
- Fixed an issue where audio continued after `PANIC` or triple-`Esc`.
  `Outputs off` now stops every deck engine and browser cue as well as
  disarming video.
- Fixed an issue where `STOP` failed to stop Audio cues. It now closes their
  decoder and audio stream as it does for video.

### Patterns

- New: `Test Bars (motion diagnostics)`, a testsrc2-style pattern with six
  saturated bars, bouncing rainbow diagonal, dissolving checker patch, sliding
  grey reference block, clock and frame counter.
- URI: `pattern://test-bars`; aliases: `testsrc`, `testsrc2`.

### Desk

- The boot console selects `8` random lines from `40` sci-fi subsystem
  messages each startup, interleaved with initialization values that always
  appear.
- Fixed an issue where the playlist-header `>LIVE` label was clipped. Its
  button sizes to the label, and marquee dots stop before it.
- New: right-click video, audio or image cues and choose `show in explorer` to
  reveal the media file. Uses Explorer `/select` on Windows, Finder reveal on
  macOS and the containing folder on Linux.

### Command line

- New: `--import <file>` imports media at launch and skips the startup menu
  and splash.
- New: `--settings [tab[.subtab]]` opens Settings at startup. Both flags
  support scripted tests and screenshots.

## 2026-07-12 — v0.79.13 (mascot tip: the trim keys)

### Interface

- Changed: the mascot's trim tip explicitly names `Ctrl+I` for the in point
  and `Ctrl+O` for the out point. Bare `I` imports media.

## 2026-07-12 — v0.79.12 (telecined and variable-rate video stay in sync)

### Playback

- Fixed an issue where audio and video drifted apart when playing telecined
  `3:2` pulldown or variable-frame-rate media, including DVD MPEG-2 and some
  phone clips.
- Frames now use their presentation timestamps, so `23.976 fps` film with soft
  pulldown in a `29.97 fps` container follows the correct timeline position
  and audio clock.
- Constant-frame-rate indexing is unchanged. Streams without timestamps retain
  sequential frame counting.

## 2026-07-12 — v0.79.11 (cue navigation: jump to current + auto-follow)

### Cues

- New: `J` and the playlist-header `>LIVE` button centre the live cue in the
  playlist, or the selected cue if nothing is live.
- New: auto-follow reveals the focused deck's live cue after take,
  auto-advance or shuffle, but scrolls only when that cue is off-screen.

## 2026-07-12 — v0.79.10 (10-bit H.265, and a clean slate on open)

### Playback

- Fixed an issue where `10-bit` H.265/HEVC Main 10 video rendered incorrectly
  when hardware decoding was used.
- True NV12 surfaces retain zero-copy playback. P010 and other surface formats
  transfer through the CPU and convert to NV12 or RGBA. `8-bit` content
  retains the fast zero-copy path.
- `--decode-bench` reports per-frame GPU and CPU counts.

### Desk

- Changed: opening a show starts with nothing live, matching a fresh launch.
  Timeline and preview agree, the startup mascot appears, and the operator
  takes the first cue explicitly.
- The selected cue is preserved for preparation.

## 2026-07-12 — v0.79.9 (mascot tips: bigger, plainer, clearer)

### Interface

- Changed: mascot tips use larger plain text across the full width below the
  face, replacing the speech box with short, jargon-free lines.

## 2026-07-12 — v0.79.8 (mascot: per-element Balatro-style drift)

### Interface

- Added a subtle oscillating tilt around the startup face's centre, on top of
  its overall hover.
- Each eye and the mouth drift and breathe at separate phases, producing
  slightly offset motion inspired by Balatro's card animations.

## 2026-07-12 — v0.79.7 (startup mascot in the empty program monitor)

### Program monitor

- New: a hovering startup face and rotating operator tips occupy the empty
  program monitor until the first clip loads. The face then remains hidden for
  the rest of the session.
- The BMO-style face uses glowing, theme-tinted eyes and mouth directly on a
  darkened screen, including on OLED themes.
- Continuous animation includes two-dimensional hover, eased squish-blinks,
  slow gaze drift, a breathing smile and twinkling orbiting stars, without
  abrupt state changes.
- Tips cover import, the timeline grip, themes, relink, per-cue audio and
  shortcuts.

## 2026-07-12 — v0.79.6 (denser timeline filmstrip; consistent thumbnail aspect)

### Timeline

- Changed: filmstrips show `9` stills per clip, up from `5`, for denser
  coverage in enlarged timeline lanes.
- Fixed an issue where thumbnails distorted when the lane size changed. Each
  tile now uses an aspect-preserving centre crop within its own column.

## 2026-07-12 — v0.79.5 (settings on terminal themes)

### Interface

- Fixed an issue where Settings content was difficult to read on terminal
  themes.
- The content frame uses the theme's tile fill, dark on OLED themes and
  unchanged on light themes. The `Mappings` label uses `screen_fg`.
- Card titles retain bright text on dark title plates; hints use
  `screen_ink_soft`; buttons retain dark text on bright or mid-tone fills.

## 2026-07-12 — v0.79.4 (resizable timeline; dialog readability; sharper thumbnails)

### Interface

- New: a draggable grip between the program monitor and timeline transfers
  height between preview and timeline lanes. The monitor retains a usable
  minimum height; the grip appears only when resizing is possible.
- The split is session-only, matching the existing pane splitters.
- Fixed an issue where startup, the `New show / Open previous / Open saved`
  menu, keyboard shortcuts and the Settings title were difficult to read on
  terminal themes.
- These labels now use `screen_fg`, `screen_fg_soft` and `screen_ink_soft`;
  the boot console uses the tile fill. OLED themes show bright text on dark
  panels; light themes retain their appearance.

### Timeline

- Doubled filmstrip thumbnail resolution to `256x144` and added linear
  filtering for enlarged lanes.

## 2026-07-12 — v0.79.3 (terminal/OLED themes; manual rewrite)

### Themes

- New roles: `screen_fg` for primary body text, `screen_fg_soft` for secondary
  tile text and `screen_tile` for interactive tile fill. They support
  true-black backgrounds with bright text and theme accents.
- Fallbacks are `screen_deep`, `screen_dark` and `screen_light`, respectively.
  Themes without the new keys remain byte-identical.
- Reworked all `25` dark-cased themes as OLED terminals with matching accents:
  green `dark`; red `virtual-boy`, `famicom`, `mario`; amber `metroid`; teal
  `n64`, `wave-race`; violet `gamecube`, `super-famicom`; blue `star-fox`,
  `switch-neon`, `captain-falcon`; magenta `ganon`; pink `kirby`, `peach`;
  gold `zelda`; yellow `pikachu`; lime `piranha-plant`; cyan `dolphin`; ice
  `ice-climber`; white `r-o-b`; and grey-green `game-and-watch`, among others.
- Light-cased `gameboy`, `pocket`, `sp`, `advance` and `color` themes are
  unchanged.
- Inspector labels, playlist, timeline, header and footer text, cue rows,
  toolbar and quick-row buttons, and section headers use the new roles.
- The inspector body uses `shell_inner` to keep labels readable.
- The contrast audit covers the new roles; all themes passed.

### Documentation

- Rewrote the manual for SDL3, Windows-first operation and in-process decode.
- Covers cue types, inspector, outputs and geometry, per-cue and multichannel
  audio, missing-media relink, timecode, themes, remote control, soak testing
  and the full keyboard reference.

## 2026-07-11 — v0.79.2 (soak harness; shuffle seeding; inspector readability)

### Diagnostics

- New: `--soak [minutes]` loops the loaded show, or generated patterns when no
  show is loaded, through the normal app loop and then quits.
- Logs RSS, decode-stall and missing-media counters once per minute to stdout
  and `deckboy-soak.log`. Does not save the test's looped state into the show.
- Default duration is `24 h`, intended for long runs on show hardware.
  Example: `Deckboy.exe --soak 720` runs for `12 h`.

### Cues

- Changed: shuffle uses a freshly seeded uniform random distribution for a
  different order each launch.

### Interface

- Fixed an issue where cue-inspector text was difficult to read on some
  themes. Its body now uses the contrast-audited `shell_inner` fill; theme
  colours and case designs are unchanged.

## 2026-07-11 — v0.79.1 (mid-show media loss hardening)

### Cues

- Fixed an issue where taking a cue could interrupt output when its media
  disappeared mid-show, such as after unplugging a drive or losing a network
  share. The take is refused with `MEDIA MISSING`; the existing output stays
  visible.
- Auto-advance skips missing cues with a toast for each skip. The search is
  bounded so an entirely missing, looped playlist cannot spin indefinitely.
- Each take checks the disk and updates `MISSING` badges and the toolbar
  `RELINK` count. Restoring a drive clears the warning on the next take
  without reopening the show.
- A decoder stall caused by a missing file reports
  `MEDIA LOST (RELINK when restored)`.

## 2026-07-11 — v0.79.0 (multichannel audio output routing)

### Audio

- New: `Settings > AUDIO OUTPUT > Outs` selects `2/4/6/8` device channels per
  deck and reopens that deck's audio device.
- With more than two channels open, the cue inspector's `AUDIO > outs` row
  routes post-gain, pan and mono stereo audio to `1-2`, `3-4`, `5-6` or `7-8`.
- Gain, fades, delay and VU metering remain stereo; unused device outputs
  receive silence. A/V timing, backpressure and sync-pop pacing account for
  the selected channel count.
- SDL folds additional pairs down when the device has fewer physical outputs
  than requested, allowing laptop preparation before venue routing.
- Remote: `AUDIOOUTS <pair>` sets the selected cue's output pair, numbered
  from `1`.
- Per-cue routing and per-deck channel counts persist in the show; save/load
  round trips are covered by smoke tests.

## 2026-07-11 — v0.78.16 (missing media: detection + relink)

### Cues

- New: opening a show checks all file-backed cues. Missing files receive a red
  `MISSING` badge and a toolbar `RELINK n` button beside `BUNDLE`.
- `RELINK` opens a folder picker and recursively searches for matching
  filenames. An exact file-size match takes precedence when several files
  share a name.
- Relinking updates cue paths and reports `relinked X, Y still missing`.
- Clicking `RELINK` first checks the disk again, clearing warnings for a
  restored drive without requiring folder selection.
- Smoke tests cover the missing-media scan and relink round trip.

## 2026-07-11 — v0.78.15 (audio fade envelopes on every waveform)

### Audio

- Added audio fade envelopes to the timeline audio lane, program-monitor
  strip, cue-panel thumbnails and cue-panel strips.
- Envelopes use the cue's explicit audio fades when set, otherwise its visual
  fades, anchored to the in/out points to match playback.

## 2026-07-11 — v0.78.14 (AUDIO section; deck fader named; independent audio fades)

### Audio

- New: collapsible `AUDIO` inspector section in both layouts, containing
  enable, gain, pan, mono, audio fades and normalization, alongside the
  existing `GEOMETRY` and `OVERLAYS` sections.
- Changed: `volume` is named `deck fader`. It controls the deck's live
  playback level with `+` / `-` and is not saved per cue; per-cue gain trim
  remains in `AUDIO`.
- New: per-cue `a-fade in` and `a-fade out`, set to follow the visual fade by
  default, none, or an explicit duration in seconds.
- Audio fades can duck sound before a long video tail or retain it through a
  fast visual cut. Settings persist, retain backward compatibility and have
  smoke-test save/load coverage.

## 2026-07-11 — v0.78.13 (readability lives in the themes)

### Themes

- Changed: readability is defined by theme colours; removed the renderer-side
  contrast override introduced in v0.78.12.
- Adjusted `shell_inner` in `26` affected themes to a light tint of each
  theme's own hue, meeting the required ink contrast ratios while retaining
  console styling.
- Reworked `dark` with graphite panels, light rows and near-black text.
- Adjusted `gamecube` selected-row purple and two `screen_light` tones.
- Added a theme contrast audit for the interface's actual ink/fill pairs and
  minimum ratios, to run after theme edits.

### Interface

- Retained the headline-sized startup wordmark from v0.78.12 and the smaller
  version tag on the subtitle line.

## 2026-07-10 — v0.78.12 (theme readability guard; startup headline)

### Themes

- Added automatic WCAG-style contrast adjustment for the interface's ink/fill
  pairs: `4.5:1` for light text on deep fills, `3:1` for dark text on light
  fills, with proportional thresholds for accents and secondary text.
- Only the lightness of a failing tone changes; hue is preserved and compliant
  themes remain unchanged.

### Interface

- Changed: the startup `Deckboy` headline uses a `42 pt` pixel font that
  follows UI scale.

## 2026-07-10 — v0.78.11 (A/V delay offset)

### Audio

- New: `Settings > Audio > A/V delay`, from `0–1000 ms` in `10 ms` steps,
  delays all deck audio to align the display and PA chain.
- Changes apply live without restarting playback. The A/V master clock remains
  on the undelayed timeline; VU meters follow the delayed audio heard at the
  device.
- Pocket Test's sync pop uses the same delay. Adjust it until the beacon flash
  and pop coincide at the end of the chain.
- Saved with the show as `audio_delay_ms`.

## 2026-07-10 — v0.78.10 (per-cue loudness normalize)

### Audio

- New: per-cue loudness normalization through the audio-section button or
  remote `AUDIONORM`.
- Measures the file's EBU R128 integrated loudness in the background and sets
  gain trim for a `-16 LUFS` target. The resulting trim remains manually
  adjustable.
- A completion toast reports measured loudness and applied trim.

## 2026-07-10 — v0.78.9 (per-cue audio: gain, pan, mono)

### Audio

- New: audio controls for every cue with audio: gain trim from `-24` to
  `+12 dB`, stereo-balance pan with centre snap, and mono downmix.
- Scrubbable inspector rows sit below the audio toggle. Changes apply live
  without restarting decode; VU meters and Pocket Test's sync pop follow them.
- New remote commands: `AUDIOGAIN <dB>`, `AUDIOPAN <-1..1>`,
  `AUDIOMONO <0|1>`, with the same behaviour as the inspector.
- Settings persist per cue and remain compatible with older shows. `--smoke`
  verifies the save/load round trip.

## 2026-07-10 — v0.78.8 (Pocket Test: the ball bounces; patterns run at display rate)

### Patterns

- Changed: pattern updates follow the selected display's refresh rate, or the
  project's explicit output refresh when set. Animation advances once per
  display frame.
- Pocket Test caches its static grid, bars, grayscale, ramp, PLUGE/detail
  patches, border and crosshair per raster. Its island scene renders at
  `640x360` with nearest-neighbour sampling; dynamic elements update each
  frame.
- Changed: the centre circle is a ball moving slowly across the full frame at
  constant velocity, bouncing like a DVD logo.
- The ball reveals the underlying island scene, including sky, beach and
  characters. It serves as a smooth-motion/judder reference and burn-in rover.
- The A/V sync beacon stays at the ball's twelve o'clock position; the
  alignment crosshair remains at frame centre.

## 2026-07-09 — v0.78.7 (Pocket Test: PM5544 edition; pattern policy pass)

### Patterns

- Rebuilt Pocket Test with a full-frame crosshatch grid, `75%` colour bars and
  grayscale staircase at the top, and ramp, PLUGE, fine-detail and shimmer
  patches at the bottom.
- Added a slow diagonal grid sweep and Emerald-style ID box showing version,
  raster, clock and scene.
- The island scene occupies the centre circle, in Test Card F style, retaining
  crossfaded day, sunset, night and storm scenes. The beacon flashes at twelve
  o'clock during the `80 ms` sync-pop window; the crosshair stays at frame
  centre.
- Changed: pattern motion is slow, smooth and diagonal. Crosshatch moves one
  cell per `8 s` at `45°`; checkerboard moves one period per `10 s`; SMPTE
  bars use a `12 s` diagonal sweep instead of scan lines.
- Changed: solid-colour patterns remain static, including when loading older
  shows that requested motion.

## 2026-07-09 — v0.78.6 (Pocket Test: audible for real, strobe defused)

### Patterns

- Fixed an issue where existing Pocket Test cues remained silent after
  loading. Older cues are made audible once; new cues expose the audio toggle
  and start with audio enabled. Subsequent per-cue muting persists.
- Changed: the `?` block uses a single-pixel checkerboard with phase inversion
  at `30 Hz`, replacing the full-square `30 Hz` flash to reduce the
  photosensitivity hazard. Dropped or doubled frames remain visible as
  freezing or beating.

### Diagnostics

- New: `--sync-pop-test` exercises the actual sync-pop playback path against
  the default audio device and reports `PASS` or `FAIL`.
- Verified the synthesized sync-pop path end to end on a real device: `PASS`.

## 2026-07-09 — v0.78.5 (Pocket Test field notes: audio, scaling, Emerald)

### Patterns

- Pocket Test defaults to audio on. Its sync pop follows the visible buoy lamp
  even when transport state changes; `STOP` with dark output silences it.
- Changed: scenes crossfade over `1.4 s` instead of cutting between palettes.
  Card borders and labels remain fully visible above the blend.
- All patterns render pixel-for-pixel at the live program-output raster,
  checked on every rebuild. Switching displays retargets them automatically.
- Added a skiff moving across the ocean at constant speed, `4 s` per screen,
  over the existing `10%` fence ticks for judder checks.
- Restyled Pocket Test after GBA Pokémon Emerald: white windows, dark-grey
  outlines and text, teal bevels, light text shadows, red names and continue
  cursor.
- The battle-style status panel's HP bar drains green to yellow to red across
  each `14 s` scene. Its EXP bar fills each second in step with the sync pop.

## 2026-07-09 — v0.78.4 (internal)

- Internal changes.

## 2026-07-09 — v0.78.3 (Pocket Test A/V sync pop)

### Patterns

- New: Pocket Test A/V sync signal, the first pattern-cue audio. A bobbing
  buoy flashes its lamp for `80 ms` at the start of each second, accompanied
  by a `1 kHz` pop in the same window.
- Compare the flash and pop at the end of the playback chain to measure its
  A/V offset.
- The pop follows deck volume, master gain and cue fades, drives the VU
  meters, and can be muted with the cue's audio toggle.

## 2026-07-09 — v0.78.2 (Pocket Test goes diegetic)

### Patterns

- Changed: Pocket Test embeds its measurement instruments in the island scene
  without changing their values.
- Colour bars appear on a beach billboard; the grayscale staircase becomes
  stone steps at the right edge; the banding ramp is a sky banner.
- Black-crush checks use cave eyes at `2%` and `4%` on black. White-clipping
  checks use cloud patches at `98%` and `96%`.
- The flicker reference is a `?` block at approximately `30 Hz`; a beach TV
  shows single-pixel checkerboard and stripe detail.
- A runner crosses at constant speed past fence posts spaced at exactly `10%`
  of the frame width.
- The Pokémon-style dialog retains version, raster, clock, scene messages such
  as `A WILD NIGHT APPEARED!`, blinking continue cursor and chunky Game Boy
  borders.
- The scene and rainbow footer remain fully visible; border, safe-area and
  crosshair guides are unchanged.
- Smoke tests verify `75%` red, `2%` cave eyes and the `96%` cloud patch.

## 2026-07-09 — v0.78.1 (Pocket Test is a real test card)

### Patterns

- Added broadcast test instruments over the island backdrop of auto-cycling
  `pocket-test`. The `pocket-day`, `pocket-sunset`, `pocket-night` and
  `pocket-storm` variants remain plain backgrounds.
- Added a single-pixel checkerboard border and corner marks for pixel mapping,
  crop and overscan checks; scaling turns the border grey.
- Added dashed `90%` and `80%` safe-area guides and a centre crosshair.
- Instrument strip: `75%` colour bars, `11-step` grayscale, continuous banding
  ramp, PLUGE-style `0/2/4%` black patches and `100/98/96%` white patches.
- Fine-detail and interlace checks use single-pixel checkerboard and stripe
  patches. A roughly `30 Hz` flicker box tests dropped/doubled frames; a
  full-width constant-speed motion lane with `10%` ticks tests judder.
- A built-in `3x5` pixel-font plate shows build version, actual raster,
  running clock and scene name.
- New: `--pattern-dump <pattern-id> <out.ppm> [WxH] [t]` renders any pattern
  frame to PPM for inspection or documentation.
- `--smoke` checks that instruments appear on the test card and remain absent
  from the scene variants.

## 2026-07-09 — v0.78.0 (in-process GPU decode — zero-copy video)

### Playback

- Changed: file-backed Video and Audio cues decode in-process through FFmpeg
  libraries instead of two FFmpeg subprocess pipes per deck.
- Windows D3D11VA decodes NV12 video on the program-output GPU device and
  copies decoded textures directly into the output texture. Frames avoid CPU
  download, colour conversion, approximately `41–83 MB/s` of pipe transfer and
  GPU re-upload, reducing transport cost on devices such as the fanless Pocket
  3.
- Live SRT/NDI streams, source capture, stills, thumbnails, waveform analysis,
  media probing and stream encoding retain the FFmpeg command-line path.
- Files with rotation metadata retain command-line decoding for automatic
  rotation.
- Chroma-key and colour-control cues, and codecs without hardware decoding,
  decode in-process to CPU frames. An in-process open failure automatically
  falls back to command-line decoding.
- `--no-inproc-decode` forces command-line decoding for the session. Build
  with `-DDECKBOY_INPROC_DECODE=OFF` for a command-line-only binary.
- The first frame is decoded before accepting a file. Runs of corrupt packets
  end playback as EOF; a stalled decoder reracks the deck dark and reports a
  toast. `--smoke` includes a corrupt-file test.
- Frame buffering, backpressure, the audio-master clock, seeking, EOF and
  looping retain their behaviour. Audio remains `16-bit / 48 kHz` stereo, with
  the same tempo-preserving speed control.
- Decode thread counts are capped to leave render capacity on four-thread
  CPUs. Both decode paths skip unnecessary scaling; textures upload only when
  the frame changes.
- Windows enables thread-safe D3D11 device access so rendering and decode can
  share the GPU device.

### Diagnostics

- New: `--decode-bench <file> [seconds] [cli]` measures throughput through the
  actual playback engine for before/after comparisons.

### Packaging

- The portable zip includes FFmpeg library DLLs and `LICENSE-ffmpeg.txt`.

## 2026-07-08 — v0.77.0 (SDL3 migration)

### Build

- Migrated the app and SDL_ttf from SDL `2.32` to `3.4`, providing D3D11
  texture import for future in-process zero-copy video decoding.
- Retained integer-based layout and existing display-index behaviour through
  the migration.
- The zip ships one SDL3 runtime.
- Verified a clean build, successful `--self-check`, `--smoke` with zero
  failures, and live control/output checks using an HDMI dongle with video,
  audio and VU meters active.

### Outputs

- Changed: vsync is set per renderer. Program outputs synchronize to their
  display; stream-only outputs and offscreen deck decoding run without vsync
  throttling.

### Windows

- SDL3 now handles mixed-DPI displays natively, replacing the previous
  per-monitor DPI hint.

### Audio

- Migrated to SDL3 audio streams. Each deck retains its own logical device on
  the selected output; UI sounds use a separate device on the default output.
- LTC input uses a recording stream resampled to `48 kHz`, mono, signed
  `16-bit` audio.

## 2026-07-05 — v0.76.31 (Media Encoder, splash system, multi-select, audio hot-swap)

### Media Encoder

- New: built-in media converter and `Settings > Encoder` tab.
- Import flags media that cannot play or may play poorly, including `10-bit`
  HEVC, AV1, ProRes and material above `1080p`. A contextual `CONVERT` button
  appears in the inspector.
- Batch conversion creates H.264 MP4 copies using the GPU with a libx264
  fallback, stores them in `_converted/` beside the show and repoints the
  cues. Original files are preserved.

### Interface

- Grayscale scene splashes cycle at startup and take the active theme's tint.
  The default `gameboy` theme uses the branded `DECKBOY` wordmark splash.
- Changed: the main cue list uses a bottom-only rubber-band scroll limit that
  returns when the wheel stops.

### Themes

- Renamed sci-fi colourways after Nintendo characters, including Luigi, Kirby,
  Mario, Pikachu, Star Fox, Game & Watch, Peach, Ganon, R.O.B., Waluigi and
  Midna.
- Generated themes use near-black `#050505` backgrounds.
- The theme is saved per show; a new show resets to the default skin.

### Cues

- New: `Ctrl+A` selects all cues. Hold, loop, fade and audio row toggles apply
  to the whole selection.
- New: `SELECTED CUE > RESET` restores inspector settings to deck defaults
  across the selection, preserving media, names and metadata.

### Audio

- Changed: switching audio devices replaces the device while playback
  continues.

### Outputs

- Fixed an issue where the fullscreen button required more than one click to
  re-arm after a new show or relaunch.

## 2026-07-04 — v0.76.30 (Save/Save As, theme library, output black-on-disable)

### Desk

- Changed: toolbar `SAVE` and `Ctrl+S` prompt for a file location and save the
  show only. `BUNDLE` still exports media; `Ctrl+Shift+S` remains explicit
  Save As.
- Dropping a folder recursively imports supported video, image and audio files
  in name order. Audio files become Audio cues.
- Cue-list scrolling stops at the final cue in both the deck list and overlay
  bin.

### Themes

- Added `24` themes: Tritium, Cerenkov, Ion, Amber CRT, Plasma, Halon, Nebula,
  Infrared, Hazard, Cryo, Toxic, Cobalt, Ultraviolet, Quasar, Voidsteel,
  Crimson Protocol, Virtual Boy, Famicom, Super Famicom, N64, GameCube, Switch
  Neon, Hyrule and Metroid.
- The Appearance dropdown discovers `data/themes/<name>/theme.txt`
  automatically.
- The chosen theme is saved with the show and restored after restart.
  `DECKBOY_THEME` still overrides it at startup; older shows without a theme
  retain the current selection.

### Outputs

- Changed: disabling an output, creating a show, switching displays or
  quitting sends a black frame, preventing displays and capture devices from
  retaining the previous session's final picture.

### Interface

- Inspector value editors select the existing value on entry: click, type,
  then `Enter` to replace it.
- The transport button shows pause while playing and play while paused.
- Added click-to-seek on the audio timeline, matching the video lane.

## 2026-07-03 — v0.76.29 (Extended boot sequence)

### Interface

- Expanded the splash console to approximately `24` scrolling lines.
- Displays theme, fonts, raster, display count, audio buffer, decks, cues,
  Companion port, NDI state and wall-clock/audio-crystal synchronization
  values.
- Interleaves fictional subsystem messages for a `1.21 GW` flux capacitor,
  Heisenberg compensators, dilithium matrix, gremlin containment and spline
  reticulation.
- Order and timing vary each boot, including quick bursts and occasional
  half-second pauses, while finishing within the approximately `5 s` splash.
- `Enter`, `Esc` or a click skips immediately.

## 2026-07-03 — v0.76.28 (richer boot console)

### Interface

- Expanded the line-by-line boot console with version, raster, display count,
  shelved decks/cues, active Companion port and NDI runtime state.
- Retained startup tasks and added fictional checks such as rubber-chicken
  calibration.

## 2026-07-03 — v0.76.27 (Window picker, boot log, layer fader)

### Sources

- New: adding a Window Source cue opens a picker listing all visible window
  titles and `Entire Desktop`.

### Interface

- Added a retro BIOS-style startup log, revealing raster, displays, decks,
  cues, Companion port and NDI runtime line by line, interleaved with
  fictional diagnostics such as `RUBBER CHICKEN ... CALIBRATED`.

### Outputs

- Changed: the playlist-footer opacity control is labelled `LAYER n%` in dark
  text. It controls the deck's compositing weight when several decks share an
  output.
- The fader is hidden for single-deck shows and appears when a second deck
  exists.

### Known issues

- Window capture matches titles exactly through gdigrab. Re-select windows
  after title changes, such as when a browser changes tabs.

## 2026-07-03 — v0.76.26 (transport verbs, cameras, full-speed in background)

### Windows

- Changed: Deckboy opts out of Windows 11 EcoQoS and timer-resolution
  coalescing at startup. Decode and audio timing retain their `4 ms` cadence
  while another app has focus.

### Transport

- `PAUSE` freezes playback in place and remains resumable.
- `RERACK` returns to the start and holds the first frame.
- `STOP` darkens the deck, reracks it and releases decoders and capture
  devices, including turning off a stopped webcam's light. `PLAY` after `STOP`
  reopens playback.

### Sources

- New: DirectShow camera input on Windows, including webcams, HDMI capture
  sticks and Blackmagic WDM devices.
- Adding a Camera/Capture cue lists devices in a picker, or selects
  automatically when exactly one is available. `TAKE` starts capture; `STOP`
  releases the device.

### Audio

- Empty waveform-analysis results are cached to prevent repeated analysis.
- Live sources show `live audio`; cues without audio show `no audio track`.
  Waveform analysis runs only for file-backed video and audio cues.

### Patterns

- Changed: the picker lists base patterns only; the motion toggle controls
  animation.
- Combined four Pocket scene variants into the cycling Pocket Test. Older
  pattern IDs still load.
- Crosshatch grids remain aligned to the centre crosshair at every raster.
- Added the input sequence `↑ ↑ ↓ ↓ ← → ← → B A Start`.

### Interface

- The deck opacity strip below the playlist is labelled `OPACITY n%`.

### Diagnostics

- Added automated checks for duplicate action IDs, unhandled quick actions,
  buttons without handlers and configuration fields written but never used by
  the app. All checks were clean for this release.

### Known issues

- DirectShow devices allow exclusive access only. Simultaneous live preview
  and program capture of the same device require shared capture, which is not
  yet implemented.

## 2026-07-03 — v0.76.25 (the master volume fader drives the audio)

### Audio

- Fixed an issue where the header master-volume fader did not change playback
  levels. Master gain now applies across all decks in addition to cue volume,
  whether changed through the fader, `MASTERVOL`, show loading or undo.
- The master fader supports dragging as well as clicking.
- Fixed an issue where saved boost levels did not restore at their saved
  value. The supported range is `0–2`.

### Interface

- Added clean cityscape splash art for both mascots, without an embedded
  dialog.

## 2026-07-03 — v0.76.24 (settings readability pass)

### Settings

- Fixed an issue where settings controls invoked another control's action or
  failed to respond. Video Outputs sub-tabs, Allow Remote, Stream Key,
  Processing, Mascot, UI Scale, Pocket 3 and Identify now have distinct
  actions.
- Added a pixel-font `SETTINGS` title.
- Main tabs and Video Outputs sub-tabs use cartridge-shelf styling: active
  tabs sit at full height against the content frame; inactive tabs are
  recessed.
- Cards and sections use consistent dark label plates with light text. The
  visual redesign preserves control positions and behaviour.

### Interface

- Added cityscape splash art for both mascot choices, showing Deckbot and
  Deckgirl rigging a dot-matrix wall above the skyline.

## 2026-07-03 — v0.76.23 (value scrubbing, math shorthand)

### Cues

- New: drag inspector value cells horizontally to scrub width, height,
  offsets, rotation, crop, fades, volume, speed and other quick rows with
  minus/plus controls.
- A click still opens exact entry. Width and height scrubbing respects the
  aspect-ratio link.

### Interface

- Numeric entry accepts `x` as multiplication and ignores `px` units:
  `1920x2`, `960px * 2` and `3840/2` are valid expressions.
- Applies to every numeric field; four new smoke checks cover the shorthand.

## 2026-07-03 — v0.76.22 (fades off by default, pixel commands)

### Cues

- Changed: new imports default to fades off. Cue-row fade icons and inspector
  rows toggle between `0` and the deck's default fade duration.
- Existing shows retain saved deck settings.
  `Settings > System > Show Flow > FADE IN / FADE OUT` sets defaults for
  future imports into an existing deck.
- Added three end-to-end smoke checks for fade-in and fade-out ramps, using
  the actual playback clock and visual gain applied to output opacity.

### Remote protocol

- New: `WIDTH <px>` and `HEIGHT <px>` size cues in pixels from Companion or
  OSC and respect the inspector's aspect-ratio link.
- Existing `SCALE`, `SCALEX` and `SCALEY` factor commands are unchanged.

## 2026-07-03 — v0.76.21 (pixel-based geometry editing with aspect link)

### Cues

- Changed: `GEOMETRY > width / height` shows and edits rendered output size in
  pixels. Clicking a value opens an exact pixel prompt, such as `Width (px)`.
- Show storage retains per-cue scale factors derived from each cue's base
  rendered size.
- New: `link aspect`, enabled by default and saved with the show. Editing or
  nudging width scales height proportionally, and vice versa; disable it for
  independent dimensions.
- Multi-selection applies the requested pixel dimension to each cue, allowing
  cues with different source sizes to share a width such as `960 px`.

## 2026-07-02 — v0.76.20 (fullscreen that stays put, display identify)

### Outputs

- Fixed an issue where fullscreen output minimized when the control window
  received focus.
- Changed: display-native outputs use borderless fullscreen by default.
  Exclusive fullscreen is reserved for explicitly selected fixed rasters or
  refresh rates, avoiding unnecessary display-mode switches and their blanking
  or mixed-DPI placement effects.
- Recovery logs identify what triggered an output move.

## 2026-07-02 — v0.76.19 (engine and display robustness)

### Playback

- Fixed an issue where importing media or deleting other cues could disturb
  the live cue. Playback retains a snapshot of the loaded cue; edits to that
  cue, including fades, still apply immediately.
- Audio fade and gain changes are synchronized with audio decoding to avoid
  concurrent-access faults.
- Changed: audio is the A/V master clock. Video re-anchors when drift exceeds
  approximately two frames, maintaining synchronization on long clips and
  variable-frame-rate sources.

### Outputs

- Changed: display assignments persist by name, allowing outputs to return to
  the intended monitor after hot-plugging, reboot or display-number changes.
- Connecting or disconnecting a display preserves outputs left windowed with
  `Esc`; affected outputs recover individually.

### Remote protocol

- Fixed an issue where HyperDeck transport or clip replies could misinterpret
  a cue named `playing`. Replies use a consistent transport and clip snapshot.

### Interface

- Empty timeline lanes no longer draw grid lines beneath
  `take or select a cue...`. Time graduations use theme ink and appear only
  over an actual timeline.
- Inspector rows share one label-column width, aligning their value boxes.
- Fixed an issue where descenders were clipped in the `LOOP | ORDER` footer
  and empty inspector at scaled or HiDPI font sizes. Text heights now follow
  the active font.
- Cue-row icons use filled fade wedges, thicker pause bars and a solid speaker
  horn for readability at `20 px`.

## 2026-06-20 — v0.76.18 (new app/taskbar icon)

### Windows

- Added a pixel-art handheld-cartridge app icon with a green play triangle.
- Embedded the multi-resolution `16–256 px` icon in `Deckboy.exe` and applied
  it to live windows, Explorer, `Alt+Tab` and pinned taskbar entries.
- Build-time icon generation survives a fresh CMake configuration; the icon
  can be regenerated from its master image.

## 2026-06-20 — v0.76.17 (stills hold, high-refresh loop)

### Playback

- Fixed an issue where Image, Pattern, Browser or Composite cues faded away
  when set to pause on their final frame. They now hold at full opacity after
  their duration.
- Pausing mid-cue preserves the current fade state.
- Changed: still-type cues default to no fade-out. Explicit per-cue fade-outs
  remain supported.

### Outputs

- Raised the main loop's timing floor to `240 Hz`, allowing stills and
  transitions to follow native `144/165/240 Hz` display rates through vsync.

## 2026-06-17 — v0.76.16 (resizable control window, F11 fullscreen, mascot dropdown)

### Interface

- New: resizable control window with a minimum size of `1500x900`. Layout
  adapts while resizing or maximizing.
- New: `F11` toggles control-window fullscreen and reports `fullscreen` or
  `windowed`.
- Changed: mascot selection uses a dropdown, matching Theme and UI Scale.

## 2026-06-17 — v0.76.15 (layout chrome scales, dependency prompts, touch mode)

### Interface

- Changed: header and button heights, panel padding, gaps and spacing scale
  with the UI setting, allowing panels and the bottom bar to grow with their
  fonts.
- New: mouse and touch interaction modes, with mouse as the default. The
  Pocket 3 preset selects touch mode alongside `2.0x` scale.
- Touch mode suppresses splitter and context-menu hover highlights to avoid
  highlights remaining after a drag or tap.

### Dependencies

- Missing-runtime prompts now appear for every operator-initiated path:
  interface toggles, hotkeys and OSC/Companion `NDI` and `DECKLINK` commands.
- Loading a show remains silent when its configured runtimes are unavailable.

## 2026-06-17 — v0.76.14 (mascot swap, dependency prompts, UI scale, portable zip)

### Interface

- New: `Settings > APPEARANCE > MASCOT` switches between Deckbot and Deckgirl
  and saves the choice per show.
- Mascot assets are loaded in `.mp4`, `.gif`, then `.png` order, allowing
  animated replacements.
- New: `Settings > APPEARANCE > UI SCALE`, with `1.00x` default, `1.25x`,
  `1.50x` and `2.00x`. Fonts reload at the scaled point size for sharp text on
  4K and Pocket 3 displays.
- New: `Pocket 3 / Touch` preset toggles `2.0x` scale for `8-inch, 1920x1200`
  handhelds.

### Dependencies

- Enabling a backend with a missing runtime offers a link to its official
  vendor download page. No prompts run at startup and no installers download
  automatically.
- Covers NDI Output and `N`, DeckLink Output and Blackmagic Desktop Video, and
  Browser cue creation with WebView2 on Windows.

### Packaging

- New: portable `Deckboy-<VERSION>-windows-x64.zip`, ready to unzip and run.
- Includes the executable, its vcpkg DLLs, FFmpeg, ffprobe, app-local MSVC
  runtime DLLs, `data/`, `LICENSE` and `README.txt` describing optional NDI,
  DeckLink and WebView2 installation.
- No separate Visual C++ Redistributable installation is required.

## 2026-06-16 — v0.76.13 (GPU video upload — NV12 fast path)

### Playback

- Changed: live video uses NV12 by default, reducing pipe bandwidth and CPU
  memory traffic by approximately `62%` compared with RGBA. The GPU performs
  YUV-to-RGB conversion during rendering.
- Chroma-key and colour-control cues retain RGBA decoding for CPU effects.
- Changed: live video scaling uses `fast_bilinear`, at approximately one-third
  the cost of bicubic with no visible difference on moving video at deck
  output sizes. Stills and thumbnails retain nearest-neighbour sampling.
- All six frame-upload paths recreate textures when format or size changes and
  use the corresponding upload format.

### Known issues

- Enabling chroma key or colour controls on a cue already decoding as NV12
  takes effect at the next `TAKE`.
- For effects that must be switched live, enable at least one effect parameter
  before `TAKE` so decoding starts in RGBA.

## 2026-04-24 — v0.76.12 (full networking stack on Windows)

### Windows

- Added Winsock2 support across the networking stack.
- Companion TCP/UDP control includes OSC parsing, subscriber tracking and
  feedback broadcasts.
- OSC Query serves HTTP endpoint discovery and state queries.
- ATEM tally and Art-Net DMX UDP bridges accept transport and lighting
  triggers.
- NMC UDP accepts play, stop and seek and broadcasts transport state to
  followers.
- NDI metadata can trigger cues; the TCP HyperDeck server accepts
  Blackmagic-compatible hardware controllers.

### Timecode

- Added Windows LTC input using libltc `1.3.2`, built as `ltc.dll` and
  discovered alongside the existing Linux/macOS library candidates.
- SDL audio capture provides PCM input on every platform.

### MIDI

- ALSA MIDI input remains Linux-only; other platforms use the cross-platform
  RtMidi backend.

## 2026-04-24 — v0.76.11 (DeckLink UI, NDI on Windows, Spout output, RtMidi)

### Outputs

- New: DeckLink controls in `Video Outputs`: enable, connected-device picker
  with SDI/HDMI/4K capability labels, output modes from `720p` through 4K at
  standard frame rates, and a `10-bit` toggle.
- Changing the DeckLink device or mode reinitializes output with the new
  configuration.
- Added Windows NDI output, including audio.
- Added Windows Spout2 output for receivers such as OBS, Resolume and
  TouchDesigner. Includes enable and sender-name controls, output routing,
  on-demand sender creation and saved show settings; requires the SpoutLibrary
  DLL.
- Added Windows SRT/RTMP output through FFmpeg, receiving raw video on
  `pipe:0`.

### Sources

- Added Windows desktop-region capture for Window Source cues through FFmpeg's
  gdigrab.

### MIDI

- Added cross-platform RtMidi `6.0.0` input with device enumeration, port
  opening/closing and polling.
- Handles CC, Note On, Note Off and Program Change. Note On with velocity `0`
  is treated as Note Off.

### Build

- Added NDI 6 SDK search paths for Windows and Linux.
- Spout2 is installed with `spout2:x64-windows`, detected by CMake and enabled
  only in builds with Spout support.
- RtMidi is detected from vcpkg and linked statically on Windows, requiring no
  additional DLL.

## 2026-04-11 — v0.76.10 (audio-lane loading animation)

### Timeline

- Added an audio-lane loading animation while waveform peaks are being
  computed, matching the video filmstrip's frame, dimming overlay and pulsing
  `LOADING` label.
- An animated `9-bar` EQ replaces the filmstrip cells. Bars use offset sine
  phases with squared envelopes, brighter peaks and `2 px` highlight caps.

## 2026-04-11 — v0.76.9 (settings text that fits at every font size)

### Settings

- Changed: card rows follow the active font height at `1x`, Retina sizes and
  intermediate UI scales.
- Covers `SAFETY / TIMECODE`, `SHOW FLOW`, `CUE TOOLS`,
  `PLAYLIST PREFERENCES`, `APPEARANCE`, `AUDIO OUTPUT`, `MIDI CONTROL`,
  `REMOTE CONTROL`, `OSC QUERY/FEEDBACK`, `DISCOVERY / NOTES`,
  `INTEGRATION ADAPTERS` and About's `RUNTIME` rows.
- Edge Blending, Area of Interest and the empty-deck
  `I import / B browser / P pattern` hint use the same font-based spacing.

### Interface

- Fixed an issue where text descenders were clipped inside short controls,
  including modal titles, `AOI RESET` and inspector-thumbnail labels.
- Text centres on the control's midline and expands its clipping area to fit
  the font.

## 2026-04-11 — v0.76.8 (correct probe of audio-first mp4s, duplicate cues allowed)

### Cues

- Fixed an issue where MP4 files imported as audio-only cues when their audio
  stream appeared before the video stream.
- Changed: the same media can be added to a deck more than once, allowing
  separate in/out points or repeated assets in a playlist.
- The cue list and toast identify duplicates; deduplication remains a
  media-library concern.

## 2026-04-11 — v0.76.7 (video cues fade in playlists)

### Playback

- Fixed an issue where playlist video cues ignored their fade-in and fade-out
  settings. Mixed Browser and Video playlists now apply fades consistently.
- Cue fade-in remains the visible transition on playlist advance; looping cues
  suppress the fade ramp on each repeat.

### Audio

- Fixed an issue where auto-advancing video cues stopped audio abruptly
  despite an audio fade-out. Audio now ramps to silence at cue end.

## 2026-04-10 — v0.76.6 (audio thread hardening, camera factory per platform)

### Audio

- Fixed an issue where short FFmpeg pipe reads could split an audio sample.
  Reads now process complete two-byte samples and retain an odd trailing byte
  for the next read.

### Sources

- Camera capture selects v4l2 on Linux and the matching platform scaffold
  elsewhere: `mediafoundation` on Windows, `avfoundation` on macOS, consistent
  with the capture catalogue.
- Windows smoke tests verify gdigrab window-capture support, available since
  v0.76.1.

### Linux

- Fixed an issue where stopping a child process could leave a reader blocked
  when the process had already exited. The read pipe now closes before process
  termination.

## 2026-04-07 — v0.76.5 (rapid takes, and TAKE without a pause)

### Playback

- Improved rapid video `TAKE` handling. Decoder shutdown terminates the
  process before waiting for reader threads and releasing its handle, allowing
  pipe reads to finish at EOF.
- The same shutdown order applies to image loading, thumbnails and timeline
  filmstrips.
- Removed the synchronous media probe from `TAKE`; playback reuses dimensions
  measured during import.

## 2026-04-06 — v0.76.4 (fade in/out on the output path)

### Outputs

- Fixed an issue where cue fade-in and fade-out did not reach every output.
- Browser, Video, Image, Pattern and source-capture cues now combine deck
  opacity with the cue's current visual fade. Output alpha is deck opacity
  multiplied by fade gain and `255`.

## 2026-04-04 — v0.76.3 (GPU decode, TSL/tally, SRT/NDI input, audio buffer tuning)

### Playback

- Added automatic GPU video decoding with `-hwaccel auto`: DXVA2/D3D11VA on
  Windows and NVDEC/VAAPI on Linux when available, with automatic software
  fallback.

### Tally

- New: TSL `3.1` UDP output sends program and preview tally when deck activity
  changes.
- Configure in `Settings > Network > Tally / TSL`, with target and port
  controls. Default port: `5800`. Available on every platform.

### Sources

- Video cues accept `srt://host:port` media URLs through FFmpeg built with
  `--enable-libsrt`.
- Live `srt://`, `rtmp://`, `rtsp://` and `udp://` URLs skip media probing and
  seeking.
- Added NDI input through FFmpeg's `libndi_newtek` device using
  `ndi://NDI_Source_Name`, with Windows NDI SDK library discovery.

### Audio

- Added buffer-size selection: `256/512/1024/2048` samples, default `1024`.
  Smaller buffers reduce latency; larger buffers favour stability.

## 2026-04-04 — v0.76.2 (browser cue duration, Area of Interest crop)

### Cues

- Fixed an issue where Browser cues lost their still duration, preventing
  playlist fade-out and auto-advance.

### Outputs

- New: per-output Area of Interest crop in
  `Settings > Output > Area of Interest`.
- Left, right, top and bottom edges use fractions from `0–1`, adjusted in `5%`
  steps. Includes reset and saved show settings.
- Crop is applied when drawing the composite into the output window.

## 2026-04-01 — v0.76.1 (browser cues on Windows, SOURCE menu, filmstrip)

### Windows

- Added Browser cues using the installed Edge or Chrome browser, without a
  separate Chromium download.
- Launches the browser in `--app=` mode at the requested size and captures its
  desktop region through FFmpeg gdigrab, corresponding to Linux's Xvfb capture
  workflow.

### Sources

- Moved `Browser / URL Cue` into the `SOURCE` dropdown alongside Window,
  Camera and Syphon, retaining the three-group button layout.

### Interface

- Fixed an issue where button labels were offset from their painted
  backgrounds. Labels now centre within the same snapped bounds.
- Fixed an issue where `Select or import a cue` clipped its descenders in the
  empty inspector.
- Fixed an issue where timeline grid lines extended outside the filmstrip.
  Each draw is clipped to the filmstrip bounds.

## 2026-03-31 — v0.76.0 (audio waveform, VU meter, text overflow, version flow)

### Audio

- Failed waveform analyses retry on the next run instead of retaining an empty
  cached result.
- Fixed an issue where the VU meter did not return to zero when the focused
  deck stopped.

### Interface

- Fixed an issue where labels crossed their control boundaries, including
  `LIVE`, `STREAM`, `DECODE`, `WARP` and the dB scale. Text clips to the same
  bounds as the painted panel.

### Build

- Changes to the version file take effect on the next `cmake --build` without
  reconfiguration.
- Fixed an issue where the app selected a build-output data directory instead
  of the project root. Root discovery skips known build-directory names before
  checking for data.

## 2026-03-29 (the previous show is the one you were in)

### Desk

- Fixed an issue where `Open Previous Show` did not open the last show used.
  Startup now offers the most recently opened or saved `.deckboy` path,
  recorded in `data/last_project.txt`.
- Repaired media paths in the saved default show so its clips load.

## 2026-03-29 (cue inspector text stays in its box)

### Interface

- Fixed an issue where inspector text escaped its row while scrolling. Text is
  clipped to both the control bounds and the scroll viewport.
- Increased row heights and spacing between rows, sections, labels, values and
  edit controls.

## 2026-03-29 (timeline scrubbing, and a roomier cue list)

### Timeline

- New: hold and drag the progress bar to scrub continuously until release.
  Clicking still seeks immediately, matching the existing tooltip.

### Interface

- Increased vertical space in cue rows and inspector controls.
- Cue names use the smaller font to accommodate longer names.

## 2026-03-29 (the Deckboy icon on every window)

### Windows

- Applied the embedded Deckboy icon to large and small app-window icons.
- Taskbar and title-bar icons now match the executable regardless of
  Explorer's cached icon.

## 2026-03-29 (the program monitor owns its area)

### Program monitor

- Fixed an issue where a second preview strip appeared at some layout widths.
  The program monitor fills its area, and the unused preview no longer decodes
  in the background.
- Output, decode and stream badges shrink in narrow layouts and omit counts
  when necessary to keep clear of `WARP`.

## 2026-03-29 (background analysis stays in the background)

### Diagnostics

- Media-probe and waveform-analysis failures now report a toast without
  propagating into the main loop.

### Windows

- Fixed an issue where waveform analysis produced no peaks. Analysis now
  drains FFmpeg's PCM output.

## 2026-03-29 (a seek holds the picture)

### Playback

- Fixed an issue where transport jumps, progress-bar seeks and
  `goto -20s/-30s` flashed black while waiting for the requested frame.
- Seeking holds the last visible frame until its replacement is ready. An
  explicit hard-clear seek remains available.

## 2026-03-29 (calmer output display switching)

### Outputs

- Improved display switching on multi-monitor setups by using one fullscreen
  re-entry sequence and delaying resize until the window has left fullscreen.
- Enabled window outputs rebuild on the selected display at the next update,
  preventing recovery and fullscreen transitions from competing over the move.
- Output teardown clears pending transitions before creating the replacement
  output.

## 2026-03-29 (Windows launches like a normal app)

### Windows

- Changed: `Deckboy.exe` launches as a GUI application without a blank
  terminal window.
- `--version`, `--self-check` and `--smoke` retain their existing behaviour
  through the GUI executable.

## 2026-03-29 (keyboard focus hygiene)

### Interface

- Changed: transport hotkeys respond only in the main control window.
- Output windows still accept `Esc` for fullscreen escape and emergency
  disarm.
- Fixed an issue where inline editors could miss typed input. Opening an
  editor raises the control window before text entry, including cue-token
  entry with `Ctrl+G`.

## 2026-03-28 (the app is called Deckboy)

### Packaging

- Changed: executable names are `Deckboy` and `Deckboy.exe`.
- Build artifacts use `Deckboy-linux-*`, `Deckboy-macos-*` and
  `Deckboy-windows-*`.

### Interface

- Startup, splash, About and Settings display `Deckboy` with the generated
  build version.

## 2026-03-28 (version flow groundwork)

### Build

- Added one repository-wide version value, read by CMake at configuration time
  to keep the app and build metadata aligned.
- CI checks that each pushed `v*` release tag matches the repository version
  before Linux, macOS and Windows builds.

### Command line

- New: `Deckboy --version` prints the SemVer release-tag version.
- `--self-check` includes the version near the top of its output.

## 2026-03-28 (playback fixes + browser backend seam)

### Timeline

- Fixed an issue where the final filmstrip tile sampled beyond the clip. The
  last sample now falls inside its duration.
- Fixed an issue where a completed cached filmstrip left its placeholder
  visible.
- Added an animated loading state to the audio lane, matching the video
  filmstrip.

### Patterns

- Fixed an issue where animated engineering patterns failed to update on some
  outputs. Motion-enabled patterns and Pocket Test variants now publish each
  regenerated frame.
- Crosshatch and checkerboard motion loops wrap cleanly; `crosshatch-motion`
  drifts on one axis in preview and output.
- Changed: new Pattern cues default to `hold` instead of inheriting playlist
  auto-advance.
- Smoke tests verify that static checkerboard frames are opaque.

### Audio

- Fixed an issue where the focused-deck VU meter remained raised after a cue
  stopped supplying audio. It now decays to zero.

### Browser

- Separated browser lifecycle and phased startup into a dedicated backend for
  platform-specific implementations.

## 2026-03-26 (DeckLink SDI output + SRT subtitles)

### Outputs

- Added DeckLink SDI output in SDK-enabled builds, with `22` modes covering
  `720p`, `1080i`, `1080p` and `2160p` at standard frame rates.
- Each output saves its device ID, mode and `10-bit` choice with the show.
  BGRA output frames convert to UYVY for DeckLink, alongside streaming and NDI
  on the same output.
- Remote: `DECKLINK ON/OFF/TOGGLE`, `DECKLINK DEVICE <id>`,
  `DECKLINK MODE <token>`, `DECKLINK 10BIT ON/OFF/TOGGLE`.
- Builds without the DeckLink SDK retain a fallback on every platform.

### Subtitles

- New: external `.srt` subtitles and embedded subtitle tracks. The first
  embedded subtitle stream, `0:s:0`, is detected automatically and cached on
  take.
- Embedded tracks are extracted with `ffmpeg -map <streamId> -f srt`.
- Subtitles draw centred at the bottom of the output with a drop shadow and
  translucent background bar.
- Remote: `SUBTITLE ON/OFF/TOGGLE`, `SUBTITLE FILE <path>`, `SUBTITLE CLEAR`.
- Subtitle path, stream ID and enabled state persist per cue.

## 2026-03-26 (Companion module + status snapshot)

### Companion

- New: Bitfocus Companion module with a TCP connection that polls
  `STATUS JSON` at a configurable interval.
- Includes `35` actions for transport, cue navigation, deck focus, seek,
  volume, blackout, transitions, cue properties, overlays, outputs, NDI,
  streaming, timecode, panic, shuffle, fullscreen and raw commands.
- Includes `13` boolean feedbacks covering deck playing/paused/stopped state,
  blackout, output health, NDI enabled/receivers, streaming, output enabled,
  test card and deck focus.
- Includes more than `50` variables for global state; focused-deck transport,
  cue, position, volume and timecode; decks `1–4`; and focused-output health,
  NDI, stream and FPS.
- Includes more than `30` drag-and-drop presets grouped under Transport, Cue
  Navigation, Deck Selection, Master, Output, Status and Transitions.

### Remote protocol

- JSON and text status now include `masterDimmer` (`0–100`), `blackout`
  (boolean) and `masterVolume` (`0–200`), supporting Companion feedback and
  level variables.

## 2026-03-25 (splash redesign, animation, and readable settings)

### Interface

- Reworked the splash with full-bleed background art beneath the existing
  `760x430` framed card and translucent backing. Boot-console and sparkle
  animations remain.
- Added program-monitor corner sparkles during playback, floating idle
  particles and a timeline playhead sparkle.
- Active blackout uses a pulsing red border glow; header sparkles span the
  available width.
- The inspector header shows an activity sparkle when a cue is selected,
  doubled during playback. Path and URL text wraps to two clipped lines.
- Fixed an issue where `VIDEO` and `AUDIO` timeline labels were truncated.

### Settings

- Improved readability across all five tabs, with clearance between card
  subtitles and their first controls.
- Expanded System labels: `FI` to `FADE IN`, `FO` to `FADE OUT`, `AUD` to
  `AUDIO`, `P-BEGIN` to `PAUSE BEGIN`, `P-END` to `PAUSE END`, `NEXT X` to
  `NEXT TRANSITION`, and `PLAYLIST PREFS` to `PLAYLIST PREFERENCES`.
- Changed System toggle rows from four controls per row to two.
- Renamed Network's `NDI TRIG` to `NDI TRIGGER`.
- Reworked Video Outputs into two columns. Dropdowns include labels such as
  `Hardware Display:` and `Resolution:`; NDI source name uses a dropdown;
  edge-blend labels sit above controls; fullscreen and orientation occupy
  full-width rows.
- About shows complete runtime information and ellipsizes dynamic paths. Audio
  information ellipsizes instead of overflowing.
- Retained standard abbreviations `TC`, `SFX`, `NDI` and `OSC`.

## 2026-03-16 (visual overhaul: beveled panels, scanlines, generation themes)

### Themes

- Changed: approximately `774` colour references use a palette built at
  startup and on theme changes.
- The default DMG theme separates grey-green shell colours
  `C4CFA1/A5B088/5A6B4A` from LCD colours `9BBC0F/8BAC0F/306230/0F380F`, with
  distinct secondary ink, button and delete-button bezel colours.
- Added Game Boy generation themes: `pocket` with silver-grey LCD, `color`
  with vivid green and indigo shell, `advance` with washed-out screen and
  indigo shell, and `sp` with a bright backlit screen and metallic silver
  shell.

### Interface

- Added panel bevels with top-left highlights and bottom-right shadows.
  Accents brighter than the fill appear raised; darker accents appear
  recessed.
- Added a procedural `1x4` scanline overlay for a CRT/dot-matrix appearance.
  Theme key `scanline_alpha` controls opacity; `0` disables it.

## 2026-03-16 (responsive cue rows and imports)

### Cues

- Changed: large imports create usable placeholder cues immediately and probe
  metadata in the background. Rows display `probing...` until results arrive.
- Cached cue tokens, kind labels, ellipsized names and metadata lines update
  when their inputs change, reducing repeated text measurement.
- Reduced per-cue memory padding by approximately `40 bytes` without changing
  the saved show format.

### Interface

- Time, timecode and inspector-number formatting no longer allocates memory
  each frame.
- All waveform displays share one peak-lookup path.

## 2026-03-15 (steadier remote control, one palette, one inspector)

### Remote protocol

- Improved thread safety for Companion/OSC TCP connections. Client-list
  updates are synchronized without holding the lock during socket waits.
- Socket polling uses a `100 ms` timeout for responsiveness.

### Interface

- All drawing uses a pre-converted palette rebuilt at startup and after theme
  changes.
- Docked and floating inspectors share `15` layout and row operations, keeping
  inset, fonts, ellipsis and spacing behaviour consistent.

### Documentation

- Added an audit roadmap for remaining optimization and cleanup work.

## 2026-03-15 (one subprocess API across platforms)

### Platform support

- Unified subprocess handling across platforms, with inherited, discarded,
  piped or merged standard streams and detached execution.
- Added common presets for piped stdout, silent detached execution and
  combined-output capture.
- Existing subprocess callers retain their behaviour through compatibility
  wrappers.

## 2026-03-15 (Deckboy 0.60 audit + cleanup pass)

### Interface

- Changed: every text prompt uses inline editing, including `Ctrl+G`, cue
  renumbering from Settings or `Ctrl+Shift+R`, MIDI port, Companion/OSC port,
  OSC Query port, OSC feedback rate, Art-Net port, canvas size and Browser cue
  creation.

### Cues

- Removed deck-level auto-advance from stored state as well as the interface,
  keeping keyboard and interface behaviour consistent. Older `auto_advance`
  fields remain harmless when loaded.
- Removed unfinished `LOWER 3RD`, `SCENE` and `PIP` creation controls from the
  bottom `MEDIA` group. `G`, `M`, `Shift+P` and remote add commands report
  that creation is unavailable.
- Existing Lower Third, PiP and Composite cues still load, inspect, save and
  render.

### Known issues

- Portability review found no need for an architecture rewrite, but Unix-only
  subprocess/FIFO paths, Linux-only browser and source capture, and
  Windows/macOS runtime backends remain unfinished.

## 2026-03-15 (Deckboy 0.60 branch, first composite cue cut)

### Cues

- New: Composite cues, saved with the show and created through `MEDIA > SCENE`
  or `M`.
- Stores `2-UP`, `70/30` or `QUAD` layout, per-slot sources, scene audio-slot
  selection and background colour.
- Inspector `PLAYBACK` controls hold, duration, fades and end action; `SCENE`
  controls layout, sources and audio slot; `OVERLAYS` attaches Lower Third and
  PiP bin items.
- Taking a Composite cue displays its authored scene placeholder in Program,
  Preview and Output.

### Known issues

- Live slot rendering from media, browser and source inputs is not yet
  implemented.

## 2026-03-15 (Composite cue architecture spec)

### Documentation

- Added the Composite cue architecture specification.
- Recommends Composite scenes within Deckboy's single-primary-cue model
  instead of a generic live-layer system.
- Covers cue and slot data, playback and rendering integration, audio and
  transport rules, inspector and monitor editing, rollout phases and explicit
  exclusions.

## 2026-03-13 (copy and paste cue settings, longer default fades)

### Cues

- New: `Ctrl+C` copies the selected cue's playback, geometry and key settings;
  `Ctrl+V` applies them to the selection while preserving each cue's media,
  name and identity.
- Added `COPY` and `PASTE` buttons to the inspector summary.
- Changed: new decks and cues default to `1.5 s` fades, up from `0.5 s`.

### Outputs

- New: `Ctrl+Shift+C` copies the focused deck's warp and edge-blend settings;
  `Ctrl+Shift+V` pastes them.
- Added `COPY` and `PASTE` beside `SAVE` in the warp editor.
- Warp preset naming now uses inline editing.

## 2026-03-13 (attached overlays + self-contained PIP sources)

### Overlays

- New: primary cues can attach one Lower Third and one PiP from `OVERLAY BIN`
  through the `OVERLAYS` inspector section.
- Attachments fire on `TAKE` only and do not participate in the main cue's
  next/loop sequencing.
- PiP sources are self-contained: `Media File / Still`, `Browser URL`,
  `Window Source`, `Camera Source` or `Syphon/Spout Source`.
- Older cue-linked PiP entries still load as `Legacy Cue Link`; live PiP
  resolves its configured source.
- Manually taking a Lower Third or PiP from the bin replaces the active
  overlay of the same kind, using the same playback behaviour as attachments.

## 2026-03-13 (overlay bin split, PIP presets, sequencing)

### Overlays

- Changed: the rundown and `OVERLAY BIN` occupy separate columns with
  independent mouse-wheel scrolling.
- Lower Third and PiP cues appear in the bin, which remains hidden until an
  overlay exists.
- Main-list next badges, keyboard next/previous and end-of-cue advance skip
  overlay-only entries.
- PiP `PLAYBACK` places `SET TARGET CUE` first, followed by
  `TL / TR / BL / BR` corner presets and `SM / BIG / 70/30` size presets
  before manual geometry.

## 2026-03-13 (cue row controls, inspector and bottom bar)

### Interface

- Inspector empty states use framed cards.
- Program-monitor `OUTPUT / DECODE / STREAM` indicators have room for their
  numbers and separate labels from values. `WARP` and `-30 / -20 / -10`
  transport controls use roomier, aligned labels.
- Reworked the bottom bar with larger `MEDIA / TRANSPORT / OUTPUT` tiles and
  group labels inside their panels.
- Removed floating Source and Pattern selectors; added `LOWER 3RD` alongside
  `IMPORT`, `SOURCE` and `PATTERN`.

### Cues

- Added row toggles for fade-in, fade-out, loop, hold on last frame and cue
  audio.
- Loop, hold and fade toggles apply to still, source, browser, pattern and
  lower-third cues as well as video and audio.
- Source type selection moved to the inspector for Window, Camera and
  Syphon/Spout cue creation.

### Overlays

- `Clear` immediately removes active Lower Thirds. Edit their `title` and
  `sub` in the inspector.
- New: PiP overlay cue through `MEDIA > PIP` or `Shift+P`, with independent
  silent playback.
- PiP includes a target cue-token editor, geometry, colour and key controls,
  and the target cue's thumbnail in preview.

### Settings

- Reorganized System, Audio and Network. Theme and UI feedback are under
  `System > Appearance`; audio-device selection is under `Audio`; network and
  integration controls use larger cards.
- `System > Appearance > UI MOTION` is always-on feedback instead of a toggle.
  Older shows load with motion enabled.

## 2026-03-12 (NMC transport sync runtime)

### Remote protocol

- Added NMC UDP transport and locate synchronization behind the existing `NMC`
  adapter toggle.
- One mode runs at a time: input applies received transport and locate
  messages to the focused deck; output broadcasts its play, pause, stop and
  locate changes.
- Configure with `DECKBOY_NMC_MODE=input|output`, `DECKBOY_NMC_PORT`,
  `DECKBOY_NMC_HOST` for the output target, `DECKBOY_NMC_SOURCE` for sender
  filtering, and `DECKBOY_NMC_LOCATE_MS` for rolling locate cadence.
- `--self-check` reports `nmc-sync-runtime`; route status reports `nmc[ok]`.

## 2026-03-12 (NDI metadata trigger runtime)

### NDI

- Added metadata-trigger reception from a discovered NDI source. `libndi`
  loads at runtime without requiring SDK headers during the build.
- Accepted metadata enters remote-command handling as `NDIEVENT`, with the
  same behaviour as Companion, OSC and ATEM commands.
- Accepts raw Deckboy commands and XML `command`, `cmd`, `action` or `event`
  attributes/elements.
- XML `cue` and `goto` attributes map to `GOTO ...`; `group` maps to
  `GROUP ... FIRE`.
- `--self-check` reports `ndi-trigger-runtime: ok/missing`; route status
  reports `ndi-trigger[ok]`.
- `DECKBOY_NDI_TRIGGER_SOURCE` restricts reception to a named source.
  `DECKBOY_NDI_LIB` overrides the runtime library path.

## 2026-03-12 (LTC ingest)

### Timecode

- Added LTC input using a runtime-loaded libltc library and the default SDL
  audio-capture device.
- Decoded timecode feeds the existing chase and trigger handling through
  `LTCEXT`, sharing the MTC quarter-frame input route.
- `--self-check` reports `ltc-runtime: ok/missing`; route status reports
  `ltc[ok]`.
- `DECKBOY_LTC_LIB` overrides the library path; `DECKBOY_LTC_DEVICE` selects a
  capture device by name.

## 2026-03-12 (bundled show export)

### Desk

- New: toolbar `BUNDLE` and `Ctrl+Shift+E` export a `.deckboy` show with a
  sibling `<show>_media/` folder.
- Media is copied and cue paths become relative, allowing the show and media
  to move together.
- Decode, thumbnails, preview and waveform analysis resolve file-backed cues
  relative to the current show folder, without depending on original absolute
  paths.

## 2026-03-10 (SRT stream stability)

### Streaming

- Fixed an issue where a stalled SRT stream or missing listener blocked the
  interface. Video writes now run separately from rendering through explicit
  process pipes.
- FFmpeg stream processes no longer inherit Deckboy's control and listener
  sockets during startup or shutdown.
- Missing listeners and reconnects report retry or recovering state.
- Documented local loopback setup: `OUTPUT ON` arms output, `STREAMING: ON`
  starts network transmission, and an external listener such as `ffplay`
  displays it.

## 2026-03-10 (portability prep + docs refresh)

### Build

- CMake prefers exported `SDL2` and `SDL2_ttf` configuration packages, with
  pkg-config and manual-lookup fallbacks.
- Centralized optional macOS framework linking and isolated Unix-only
  subprocess declarations.
- Socket sending supports platforms without `MSG_NOSIGNAL`.

### Platform support

- Added executable-location discovery on Linux, macOS and Windows.
- Sans and monospace font lookup includes macOS and Windows system fonts
  alongside project-local overrides.

### Documentation

- Documented executable-root discovery on all three platforms and current
  build/runtime readiness.

## 2026-03-06 (Phase 4 inline editing + floating panel workspace)

### Workspace

- Panel presentation and visibility now persist with the existing workspace
  model.
- New status-strip `PANELS` row: `PGM[D/F]`, `INS[D/F]`, `OUT[D/F/H]`,
  `RTG[D/F/H]`, `MSC[D/F/H]`.
- New: `Deckboy Panels` floating workspace for detached operational panels,
  each with a `DOCK` return control.
- Panel headers and cue rows show focused Deck, Output and Cue badges in
  addition to the global status strip.

### Interface

- Inline editing now covers custom output raster, refresh rate, canvas size
  and view offset; stream URL and bitrate; output alpha and delay; NDI source
  and key names; cue goto target, notes, Browser URL and ID.
- Extended text clipping and sizing improvements to quit confirmation, startup
  dialog, splash headings, About, and advanced-output and routing headers.

## 2026-03-06 (Phase 3 workflow polish + selector cleanup)

### Interface

- Changed: audio output device, output display, stream protocol and
  mirror-source selectors use non-blocking dropdowns, replacing the blocking
  list picker.
- Program / Transport uses explicit `CURRENT`, `NEXT`, `TRANSPORT`, `TIMELINE`
  and `REMAIN` labels.
- The Program summary and playlist rows use one next-cue selection rule.
- The default workspace allocates more room to Program / Transport.
- Long labels ellipsize within their controls across Decks-window tracker
  columns, playlist headers and rows, Master Scene programmer and lists,
  Program/Preview labels, thumbnail placeholders, details footer, Settings
  title/tabs/output summary and dropdowns.

## 2026-03-06 (Phase 2 operational panel split)

### Workspace

- Split the control window into operational panels: `Deck Playlist`,
  `Program / Transport`, `Cue Inspector`, `Output Panels`, `Routing Matrix`
  and `Master Scene`.
- Deck Playlist follows the focused deck. Program / Transport includes
  current/next cue summaries, focused Deck/Output route, Program and Preview
  monitors, progress, remaining time and stack view.
- Cue Inspector and Routing Matrix each have one panel; outputs use a
  repeating panel list; Master Scene occupies the right-hand column.
- Docked and floating panels share their frame styling and track their actual
  bounds.
- Output Panels and Routing Matrix are scrollable and non-blocking. Output
  controls include focus, recover, disarm and FPS display.
- Program now uses the full panel width because Cue Inspector occupies its own
  panel.
- Playback, routing, OSC, Companion, shortcuts and output-safety behaviour are
  unchanged.

## 2026-03-06 (workspace foundation: panel registry + persistence)

### Workspace

- Added workspace and focus tracking for Program / Transport, Preview, Cue
  Inspector, Routing, Master Scene, Preferences, Deck Playlist and Output
  panels.
- The operational strip always shows `WORKSPACE ...` and
  `FOCUS: DECK ... | OUTPUT ... | CUE ...`.
- Workspace state is saved separately in `data/deckboy.workspace`, preserving
  show-file compatibility.
- Saves panel visibility; docked, floating or modal presentation; panel
  bounds; control and Decks-window geometry; focused panel and
  Deck/Output/Cue; and Master Scene sidebar/programmer state.
- Startup restores geometry and focus; updates save automatically. Smoke tests
  cover serialization.

## 2026-03-06 (operator terminology normalization)

### Interface and documentation

- Changed: `Master Scene` becomes `Master Cue`; `MASTER SCENES` becomes
  `MASTER CUES`; `Create Standard` becomes `Create Window`.
- Changed: `Camera` and `Syphon/Spout` become `Camera Source` and
  `Syphon/Spout Source`; `lower-third / graphic` becomes `Lower Third`;
  `Decks panel` and `tracker window` become `Decks window`.
- The Master Cue sidebar uses `MC#`, `<MC`, `MC>`, `TAKE` and the
  `Master Cue Name` rename prompt.
- Compatibility names remain unchanged: `GROUP`, `SCENE`, `.deckboy`,
  `DECKBOY_*`, `/deckboy/*` and `deckboy-native`.

## 2026-03-05 (audio inspector metadata section)

### Cues

- Reorganized the Audio cue inspector into `PLAYBACK` for transport/audio
  behaviour, `METADATA` for tag, notes, cue ID and pause points, and `ROUTING`
  below.
- Loop, hold and end controls use consistent panel rows; pause points align
  with other metadata.

## 2026-03-05 (inspector metadata sections for lower-third, browser and source cues)

### Cues

- Lower Third inspectors use boxed `PLAYBACK` and `METADATA` sections.
- Still, Pattern, Browser and source-cue inspectors separate playback from
  metadata and source rows, matching the rest of the inspector.
- Message, information, edit, status, action and tag rows use shared
  alignment.
- Fixed an issue where Lower Third `CLEAR OVERLAY` was not clickable.

## 2026-03-05 (inspector sections, routing alignment, control styling)

### Cues

- Added boxed, collapsible `PLAYBACK`, `GEOMETRY`, `KEY` and `ROUTING`
  sections with aligned labels and minus/plus controls.

### Outputs

- Routing controls use compact table rows. Deck label, output selector, layer
  selector and assign/link action align in the output strip.

### Interface

- Bottom-bar buttons use stronger top bands and title fonts sized to fit.
- Buttons and dropdowns share panel styling and bounded text rendering.

## 2026-03-05 (grid layout cleanup: safer spacing, a clearer control window)

### Interface

- Unified vertical, horizontal, grid and table layouts, bounded text, panels,
  buttons and dropdowns.
- The control window uses an `8 px` grid, `16 px` panel padding, `12 px` gaps,
  `2 px` frames, `40 px` bottom-bar buttons and a `56 px` header.
- The header separates title, output/timecode and controls. Content reserves
  selector and bottom-control space before allocating columns.
- Deck headers, footers and cue-row text ellipsize within their bounds.
- Bottom-bar buttons have consistent widths within
  `MEDIA / TRANSPORT / OUTPUT`, labelled
  `IMPORT / SOURCE / PATTERN / TAKE / STOP / PLAY / CLEAR / PREFS`.
- The program area uses a clearer title, time and progress hierarchy with one
  monitor frame; stack and inspector spacing follow the shared layout sizes.

## 2026-03-05 (output activation: explicit health, recover and disarm)

### Outputs

- Added explicit health states: `OFF`, `ARMED`, `LIVE`, `RECOVERING` and
  `ERROR`, each retaining the reason for its latest transition.
- Output chips show health and reason, while keeping the focused output
  highlighted.
- New: per-chip `REC` recovers or re-arms the output; `OFF` disarms it.
- Health tracks fullscreen enable/recovery, stream startup, write/audio
  failures and unavailable NDI runtimes or senders.
- Escaping fullscreen reports `ARMED` with a reason. Pressing `ON` again on a
  stream output restarts transmission.

### Remote protocol

- Text `STATUS` adds `health=` and optional `health_reason="..."`.
- `STATUS JSON` adds per-output `health` and `healthReason`.

## 2026-03-05 (toggleable per-output FPS counter)

### Outputs

- New: per-output rolling FPS measurement, controlled by `FPS ON/OFF` in the
  output strip.
- Each output chip shows an `xx.xfps` readout that updates while rendering.

## 2026-03-05 (browser diagnostics, cue-panel refactor, regression smoke)

### Browser

- Added live startup diagnostics in the cue panel's `state` row:
  `starting xvfb`, `starting browser`, `starting capture`, `live` or
  `failed: <reason>`.
- Failure reasons include `url missing`, `browser not found`,
  `xvfb launch failed`, `browser launch failed` and `capture start failed`.

### Interface

- Source, URL and notes controls share consistent labelled-value, edit and
  status rows.

### Diagnostics

- Added smoke checks for Decks-window visibility: hidden with one deck unless
  manually opened, visible with two or more.
- Added checks for transition gain when stopping or taking from a paused deck,
  and for browser-status labels.

## 2026-03-05 (browser cue take/capture reliability)

### Browser

- Changed: Browser capture uses the same platform capture planning as source
  and window capture, matching the working FFmpeg `x11grab` arguments.
- Fixed an issue where a failed capture left a Browser cue black without an
  explanation. Startup now stops and reports `browser capture failed`.

## 2026-03-05 (browser cue URL editing in the cue panel)

### Browser

- New: cue-panel `url > edit` control, matching the right-side editing flow
  for still, pattern and source cues.
- Accepts a URL or local file path and converts it to a browser-safe URL.
- Editing the live cue's URL reloads it immediately.

## 2026-03-05 (transport continuity: no black flash)

### Transport

- Fixed an issue where `STOP` flashed output black while rewinding. The
  visible frame remains until frame `0` is decoded.
- Fixed an issue where `TAKE` from a paused or stopped deck flashed black. The
  outgoing transition frame retains full gain.
- Stop and rewind preserve the visible picture while decoding restarts.

## 2026-03-05 (Decks window visibility)

### Workspace

- Changed: the Decks window starts hidden for a single-deck show and opens
  when the show reaches two decks.
- The header `decks` button toggles it; manually closing it keeps it closed.
- `New` and `Open` reset manual visibility and re-evaluate it from the deck
  count.
- Hidden Decks windows do not render.

## 2026-03-05 (UI de-clutter + non-blocking dropdowns)

### Interface

- Changed: `PATTERN` and `SOURCE` actions run immediately without a blocking
  dialog.
- Added non-blocking dropdowns with outside-click dismissal, `Esc`, selection,
  mouse-wheel scrolling, `Up/Down/Enter` navigation, type-to-filter and
  `Backspace`. Only visible rows render.
- Bottom-bar `Source: … v` and `Pattern: … v` selectors set defaults.
  `PATTERN` or `P` adds the selected pattern; `SOURCE` adds the selected
  `window`, `camera` or `syphon|spout` source.
- Pattern type and transition style use cue-panel dropdowns. Source editing
  uses inline entry with plain-language prompts.
- Source aliases: `focused` or `recommended` for windows; `default` for camera
  and Syphon. Multi-selection resolves aliases according to each cue's type.
- Added optional UI art packs, preferring `data/ui/deckboy_ui_pack_v3` and
  falling back to `v2`. Covers header, output chips, cue icons, monitor frame
  and splash; mascot art remains on the splash.
- Bottom controls are grouped under `MEDIA / TRANSPORT / OUTPUT`, with
  reserved layout space and compact selectors above them.

### Diagnostics

- New: `DECKBOY_UI_PROFILE=1` logs UI frames over `50 ms`,
  event/update/layout/render timings, popup open/close events, item counts and
  popup render counts.

## 2026-03-05 (output activation stability)

### Outputs

- Fixed an issue where arming output repeatedly exited and re-entered
  fullscreen on some SDL/display-driver combinations.
- Display-mismatch recovery now requires a non-fullscreen window and valid
  display index.
- Non-fullscreen auto-recovery runs only shortly after an explicit fullscreen
  request. Hidden, minimized and wrong-display recovery remains active, with
  throttled retries.
- Recovery can apply display settings while preserving fullscreen state.
- Enable, recover and fullscreen actions verify entry into fullscreen and
  report a toast if it fails.

## 2026-03-05 (integration runtime: ATEM bridge, MTC ingest, Art-Net triggers)

### Remote protocol

- New: ATEM UDP trigger bridge on port `9910`, overridden by
  `DECKBOY_ATEM_BRIDGE_PORT`. Incoming payloads enter command handling as
  `ATEMEVENT ...`.
- Accepts `CUT`, `AUTO`, `TAKE`, `PLAY`, `STOP`, `NEXT`, `PREV`, `CLEAR`,
  `PANIC`, `SCENE <n>` and `DECKBOY <command>`.
- New: Art-Net trigger bridge parses `ArtDMX` on the configured port and emits
  edge-triggered `ARTNETEVENT ...` commands.
- Default channels: `1 TAKE`, `2 PLAY`, `3 STOP`, `4 GO`, `5 NEXT`, `6 PREV`,
  `7 CLEAR`, `8 PANIC`. Value changes on channel `9` issue `TAKE <value>`;
  channel `10` issues `GROUP <value> FIRE`.
- `Network > INTEGRATION ADAPTERS` shows ATEM and Art-Net UDP ports. Editing
  the Art-Net port restarts its listener.

### Timecode

- Added ALSA MTC quarter-frame decoding into `MTCEXT <seconds> <fps>`.
- Applies to chase-enabled decks, or the focused deck otherwise.

## 2026-03-05 (integration adapter foundation)

### Integrations

- Added an integration backend catalogue and route planner.
- Added backward-compatible saved settings for ATEM, NDI trigger, NMC, MTC,
  LTC, Art-Net and the Art-Net port.
- New: `Settings > Network > INTEGRATION ADAPTERS`, with six individual
  toggles, Art-Net port entry and an all-adapters toggle.

### Remote protocol

- New commands: `ATEM`, `NDITRIGGER`, `NMC`, `MTC`, `LTC`, `ARTNET`,
  `ARTNETPORT`, `INTEGRATIONS`.
- OSC endpoints: `/atem`, `/ndi/trigger`, `/nmc`, `/mtc`, `/ltc`, `/artnet`,
  `/artnet/port`, `/integration`.
- `STATUS` and `STATUS JSON` include an integration-route summary. OSC
  feedback publishes `/deckboy/integration/*`.

### Diagnostics

- `--self-check` adds `integration-backends` and `integration-route-defaults`.

## 2026-03-05 (runtime egress route wrappers)

### Outputs

- Changed: streaming and NDI sends require a supported backend in the active
  output route.
- Streaming stops when its route becomes inactive or unsupported.

### Remote protocol

- Output status adds `backend=...` in text `STATUS` and `backendRoute` in
  `STATUS JSON`.

## 2026-03-05 (capture/output backend planning APIs)

### Sources

- Added executable capture plans for Linux `x11grab` window capture, `v4l2`
  camera capture and desktop fallback for app textures.
- Added Windows and macOS scaffold plans with explicit availability reasons.
- Source-capture command construction now follows the selected platform plan.

### Outputs

- Added route planning for the active `window`, `stream`, `ndi` and `decklink`
  backend chain.

### Diagnostics

- `--self-check` adds `capture-plan-defaults` and `output-route-defaults`.

## 2026-03-05 (official Stream Deck + Companion profile package)

### Companion

- Added an official Stream Deck profile package for Bitfocus Companion's
  `Generic TCP/UDP` connection.
- Includes setup documentation, a canonical JSON key map and a CSV main-page
  layout.
- Pages cover Main transport, Deck focus, Output control and Master Cue
  control.
- README and manual Companion sections link directly to the package.

## 2026-03-05 (warp mode: linear vs perspective)

### Outputs

- New: saved warp modes `linear` and `perspective`. Linear is the default,
  including for older shows.
- Linear retains quad geometry; perspective uses tessellated projective
  mapping for corner pinning. Orientation and edge blend are unchanged.
- `Video Outputs > Advanced` adds `Mode Linear` and `Mode Perspective`; the
  status toast reports warp enabled state and mode.

### Remote protocol

- New: `VIDEO WARP MODE LINEAR|PERSPECTIVE|NEXT|PREV`, with direct aliases
  `VIDEO WARP LINEAR|PERSPECTIVE`.
- Deck status adds `warp_mode`; `STATUS JSON` adds `warpMode`; OSC feedback
  adds `/deckboy/deck/<n>/warp_mode`.

## 2026-03-05 (output parity: span/duplicate, orientation, test cards)

### Outputs

- Added per-output `span` or `duplicate` layout, `0/90/180/270°` orientation
  and test-card enable state. Settings persist with defaults for older shows.
- With canvas mode enabled, span uses the host deck's view offsets; duplicate
  uses origin `0,0`.
- Window, NDI, stream and delayed output use the same view region and
  orientation. Test cards render through the compositor.
- `Video Outputs` adds `Span / Duplicate`, `Rotate 0°/90°/180°/270°`,
  focused-output `Test Card ON/OFF` and `All Cards ON/OFF`.

### Remote protocol

- New: `VIDEO OUTPUT LAYOUT SPAN|DUPLICATE|NEXT|PREV`.
- New: `VIDEO OUTPUT ORIENTATION 0|90|180|270|NEXT|PREV|RESET`.
- New: `VIDEO OUTPUT TESTCARD ON|OFF|TOGGLE|ALL ON|OFF`.
- `STATUS` and `STATUS JSON` expose `layout`, `orientation` and `test_card`.
- OSC feedback adds `/deckboy/output/<n>/layout`,
  `/deckboy/output/<n>/orientation` and `/deckboy/output/<n>/testcard`.

## 2026-03-05 (multi-select inspector parity)

### Cues

- New: multi-selection inspector with `mixed` values, grouped Playback,
  Geometry, Key and Routing controls, and controls enabled according to
  compatible cue types.
- Quick edits apply across the selection: trim in/out/clear, cue timecode mark
  set/clear, loop, hold, pause begin, audio, transition-to-next, fades,
  transition duration/style and end action.
- Batch geometry covers scale mode, X/Y scale, offsets, rotation and crop.
  Batch keying covers enable, colour, tolerance and softness.
- Batch colour covers brightness, contrast, saturation and hue. Also supports
  Lower Third alpha, still duration, repeats and speed.
- Mixed selections derive toggle changes from the first eligible cue, even
  when the focused cue is incompatible.

## 2026-03-05 (OSC Query + OSC feedback mirror)

### Remote protocol

- New: optional OSC Query HTTP server. `/` browses endpoints; `/oscquery.json`
  provides endpoint documentation and live state; `/state.json` provides live
  status.
- New: optional value-based OSC feedback under `/deckboy/deck/*` and
  `/deckboy/output/*`, sent to subscribers.
- Feedback rate is configurable from `40–2000 ms`, default `120 ms`. Existing
  `/deckboy/state` JSON feedback remains.
- Network settings control Query enable/port and feedback enable/rate.
  Changing the Companion/OSC port restarts its listener immediately.
- Commands: `OSCQUERY ON|OFF`, `OSCQUERYPORT <port>`, `OSCFEEDBACK ON|OFF`,
  `OSCFEEDBACKRATE <ms>`, with matching OSC addresses.
- Saved keys: `osc_query_enabled`, `osc_query_port`, `osc_feedback_mirror`,
  `osc_feedback_rate_ms`. Ports and feedback intervals are clamped to valid
  ranges.

## 2026-03-05 (playlist preferences: deck-level timebase and defaults)

### Cues

- New: saved per-deck playlist defaults for `24/25/29.97/30 fps` timebase,
  starting timecode offset, fade duration and non-movie duration.
- Default new-cue flags include loop, fade-in, fade-out, audio, pause begin,
  pause end and transition-to-next.
- `Prefs > System > PLAYLIST PREFS` edits the focused deck's timebase, start,
  fade and still defaults, with direct flag toggles and an
  SMPTE/start-timecode/timing summary.
- Defaults apply to media import and Browser, source, Lower Third and Pattern
  cue creation.

## 2026-03-05 (capture/output backend catalogs)

### Platform support

- Added catalogues of planned capture backends: Linux `x11grab`, macOS
  ScreenCaptureKit and Windows DXGI for windows; Linux `v4l2`, macOS
  AVFoundation and Windows Media Foundation for cameras; Syphon/Spout for app
  textures.
- Output catalogue includes SDL windows, FFmpeg streams, SDK-enabled NDI and
  optional DeckLink.
- `--self-check` reports `capture-backends` and `output-backends` for
  readiness checks across all three platforms.

## 2026-03-05 (cue metadata, toggles and deck opacity)

### Cues

- Added saved `cue_id`, `audio enabled`, `pause at beginning`,
  `transition to next` and `goto target` fields, appended for compatibility.
- Cue IDs are uppercased and limited to `6` characters. Rows show the ID, then
  cue number, then index as fallback.
- Pause-at-beginning loads without autoplay on take. Transition-to-next
  selects transition timing or a cut for auto-advance and goto.
- Goto resolves cue ID, cue number or name token at cue end. Disabling cue
  audio skips audio decoding.
- New: `Shift+click` range selection and `Ctrl/Cmd+click` selection toggling.
- Batch editing covers notes, cue IDs, loop/hold, fades, colour tags and the
  new playback toggles.
- Video inspectors add `pause in`, `audio`, `next xfade` and `goto` rows.

### Outputs

- Added saved deck playlist opacity (`0–100%`), automatic fade enable and fade
  duration.
- Opacity scales the deck's composited contribution, with optional animation
  to the target.
- The deck footer has a clickable/draggable opacity rail; `Alt+click` snaps to
  `0%` or `100%`.

### Remote protocol

- New: `PAUSEBEGIN`, `PAUSEEND`, `CUEAUDIO`, `NEXTTRANS`, `CUEGOTO`,
  `CUEIDSHORT`.
- New opacity aliases: `PLAYLISTOPACITY / DECKOPACITY / DECKDIM`.
- New fade aliases: `PLAYLISTAUTOFADE / DECKAUTOFADE` and
  `PLAYLISTFADE / DECKFADE`.
- Each command has an OSC path.

## 2026-03-05 (UI clarity: header, stack, routing table, splash)

### Interface

- The header shows per-deck live summaries such as `D1 LIVE ...`, show
  filename and Companion/timecode state.
- Output chips show index, target type, armed/live state, stronger focus
  highlighting and an inline `ON/OFF` control.
- Deck headers show `Deck N`, routed output, layer token and audio device.
- Cue rows use fixed token, type, name and duration/state columns. Long names
  truncate with hover tooltips.
- Program shows focused-output name, raster and refresh, with
  `STACK VIEW (Output X)` listing deck/layer occupancy top to bottom and a
  larger progress bar containing time text.
- Cue settings have collapsible Playback, Geometry, Key and Routing sections;
  routing adds output previous/next, layer minus/plus and assign/unassign.
- Video Outputs routing is an editable `Deck | Output | Layer | Assigned`
  table, with output navigation, layer adjustment and link/unlink per row.
- Master Cue rows show the indexed scene name over its deck-slot summary, with
  a larger `TAKE` button.
- Added a startup splash with boot messages and `press ENTER to start`,
  skipped by `Enter`, `Esc` or click. Character art stays on the splash; About
  uses text, logo and runtime information.

### Documentation

- Added notes on layout components, palette tuning, cue-type icons and
  routing-table actions.

## 2026-03-05 (output FX: alpha, delay, overlay, colour space)

### Outputs

- New focused-output controls in `Video Outputs`: `Overlay ON/OFF` for time/ID
  display, `Alpha` from `0–100%`, `Delay` from `0–5000 ms`, `Color` as
  `AUTO/BT709/SRGB`, and `Delay +100`.
- Alpha dims the finished composite. The output overlay switches independently
  of the deck overlay.
- NDI and streaming use the output's delayed-frame queue or live frame; window
  output remains immediate.
- Stream metadata uses BT.709 matrix, primaries and transfer for `BT709`;
  `SRGB` uses BT.709 matrix/primaries with `iec61966-2-1` transfer.

### Remote protocol

- New: `VIDEO OUTPUT ALPHA|DELAY|OVERLAY|COLORSPACE ...`.
- Alpha percent, delay milliseconds, overlay state and colour-space token
  appear in both status formats and persist per output.

## 2026-03-05 (live source cues)

### Sources

- Added live Window Source capture through Linux FFmpeg `x11grab` and Camera
  capture through `v4l2`.
- Syphon/Spout cues use desktop capture on Linux while native backends remain
  planned.
- `Take` with autoplay starts capture; `Play` starts or restarts it; `Pause`
  stops capture while holding the frame; `Stop` stops capture and restores the
  source slate.
- Deck status shows `Live Source` or `Source Ready`.
- Hover tips identify live source cues; toasts distinguish loaded, live and
  unavailable sources.

## 2026-03-05 (output operations flow + source cue scaffold)

### Outputs

- Added `Create Standard` for window output and `Create Stream`, plus direct
  `Set Window` and `Set Stream` controls in Video Outputs.
- A focused-output signal-flow line shows deck layers, output and display.

### Sources

- New cue types: `Window Source`, `Camera` and `Syphon/Spout`, created through
  `SOURCE` or `Preferences > System > Add Source Cue...`.
- Commands: `SOURCE WINDOW|CAMERA|SYPHON ...`; aliases: `WINDOWSOURCE`,
  `CAMERACUE`, `SYPHONCUE`, `SPOUTCUE`, with OSC mappings for each.
- Saved type tokens: `window_source`, `camera`, `syphon`.
- Source cues currently render a generated placeholder and participate in
  normal transport, routing, save/load and status.

## 2026-03-05 (NDI is per-output)

### NDI

- Changed: NDI belongs to outputs. `N`, `NDI ...`, `NDINAME`, `NDIKEY...` and
  Video Outputs controls act on the focused output.
- Each output sends fill video, optional key video and mixed stereo audio from
  its assigned deck stack.
- Older deck NDI settings migrate to outputs that have no NDI configuration.
  Legacy deck fields remain in the show format for compatibility.
- NDI status appears only on output entities.

### Documentation

- Updated NDI instructions to focus an output first: `VIDEO OUTPUT <n>`, then
  `NDI ...`.

## 2026-03-05 (UI declutter + output workflow clarity)

### Interface

- The empty control view uses text-only prompts: `Insert cartridge`,
  `Drop media here`, `Press A to take cue`.
- `Video Outputs > Routing In Main Strip` is informational.
- `Show Advanced / Hide Advanced` reveals or hides refresh, bit depth, canvas
  and warp controls.
- Renamed the secondary window `Deckboy Decks`, with a `DECKS` header above
  its deck list and playlists.

## 2026-03-05 (demo show generator + layout presets)

### Demo shows

- Added repeatable demo generation in `data/demos/`.
- `demo_70_30_4pip_bg_5deck.deckboy`: five decks with a full background and
  four right-column PiPs. Master cues: `Open - BG + 4 PiP`, `BG Only`,
  `PiP Motion Sweep`.
- `demo_quad_2x2_4pip_bg_5deck.deckboy`: five decks with a full background and
  four PiPs in a `2x2` grid. Master cues: `Quad Open`, `Quad Motion`.
- `demo_program_preview_clean_3deck.deckboy`: three decks with program
  background, preview PiP and corner bug. Master cues:
  `Program + Preview + Bug`, `Program + Bug`, `Program Clean`.

## 2026-03-05 (safety, output quality, master-cue speedups)

### Desk

- New: a startup lock prevents a second app instance and reports a terminal
  message. `--allow-multi-instance` bypasses the lock.

### Outputs

- Changed: arming or re-arming a window output changes global fixed sizing to
  display-native sizing.
- Repeating `VIDEO OUTPUT ON` applies the same sizing before recovery; toasts
  report `auto native`.

### Master cues

- Clicking a programmer row outside its buttons assigns that deck's selected
  cue.
- Scrolling over a row cycles its cue directly, without a popup.

## 2026-03-05 (panic timing, cue find, timecode follower)

### Desk

- New: `Preferences > Audio > Panic fade (sec)` and `Panic auto restore`.
- Panic fade profiles use the selected duration; automatic restore returns the
  dimmer after the deck action.
- Remote: `PANICFADE <seconds>`, `PANICAUTORESTORE ON|OFF|TOGGLE`.

### Cues

- New: `FIND <token>`, `FINDNEXT`, `FINDPREV`, `FINDTAKE <token>`.
- New: `RENUMBER [prefix] [start]` and `RENUMBER CLEAR`, with aliases `AUTOID`
  and `CUEAUTOID`.
- Cue tokens accept `FIRST`, `LAST`, `NEXT`, `PREV`, `SEL`, `ACT`, relative
  `+N/-N` offsets and cue-number prefixes.
- Added `FINDCLEAR / FINDRESET`, `FINDSTATUS`, `CUEFIND*` aliases,
  `STATUS CUES / STATE CUES` and `STATUS FIND / STATE FIND`.
- Find status includes token/cursor metadata and per-deck `selected_num`,
  `selected_id`, `active_num` and `active_id`.
- OSC: `/find`, `/find/next`, `/find/prev`, `/find/take`, `/find/clear`,
  `/renumber`.

### Timecode

- Added saved per-deck jam-sync and freewheel-duration settings in
  `Preferences > Audio`.
- Remote: `TIMECODE JAM ON|OFF`, `TIMECODE FREEWHEEL <seconds>`; OSC:
  `/timecode/jam i`, `/timecode/freewheel f`.
- A running deck in chase holds when external timecode has been absent longer
  than the freewheel duration.
- With `TC JAM OFF`, incoming timecode inside the freewheel window does not
  reset the running clock. `TIMECODE SET ...` always forces a jam.

### Settings

- Grouped Audio into `System + UI`, `Playback Semantics`,
  `Safety + Timecode Follower` and `Cue Tools (menu-first)`.
- Cue Tools includes `Find Cue...`, `Next`, `Prev`, `Find+Take`,
  `Renumber...`, `Clear Numbers` and `Clear Find`.

### Remote protocol

- Text status includes panic profile, fade and restore, plus per-deck `tc_jam`
  and `tc_freewheel_s`.
- JSON includes top-level panic fields and per-deck `timecodeJam` and
  `timecodeFreewheelSeconds`.

## 2026-03-04 (playback semantics)

### Transport

- New: `Preferences > Audio > Jump Mode`, set to `Trigger` or `Load`, and
  `Jump Transition ON/OFF`.
- `Take` and `Goto` trigger playback in Trigger mode, or load without autoplay
  in Load mode. Jump Transition chooses cue/deck transition timing or a cut.
- New: `Preferences > Audio > Panic Profile`, with `Outputs Off`,
  `Fade+Pause`, `Fade+Rewind`, `Fade+LoadNext`, plus `Run Panic`.
- Outputs Off disarms all outputs. Fade profiles dim first, then pause, rewind
  or load the next cue.
- Settings persist as `jump_mode`, `jump_transition` and `panic_profile`.

### Remote protocol

- New: `JUMPMODE TRIGGER|LOAD|TOGGLE`, `JUMPTRANSITION ON|OFF|TOGGLE`,
  `PANICPROFILE <name>|NEXT|PREV`.
- `PANIC` runs the chosen profile; `PANIC <profile>` applies a one-time
  override.

## 2026-03-04 (a bigger, clearer decks workspace)

### Workspace

- Changed: one operating workflow replaces the mode split.
- The Decks window opens at `1560x920`, minimum `1260x700`, in Game Boy green
  with star accents.
- Enlarged tracker rows, deck-name columns, deck cards, per-deck headers,
  transport buttons and playlist cue rows.
- Main transport is labelled `Play/Pause`; deck cards use `Take` and `Stop`
  without a competing Go button.

### Master cues

- Added inline slot programming: `-` and `+` cycle each deck slot's cue.
- Middle-click and Ctrl interactions cycle cues instead of opening a picker.

## 2026-03-04 (an always-on master-cue sidebar)

### Master cues

- Changed: the Master Cue sidebar is wider and permanently visible, with a
  fixed `Master Cues` badge in the output strip.
- `Name` renames the focused Master Cue; `CapSel` captures each deck's
  selected cue; `CapAct` captures each deck's active cue.
- `Prog+ / Prog-` expands or collapses a programmer row per deck with `Sel`,
  `Act`, `Byp`, `-` and `+`.

### Workspace

- Enlarged Decks-window tracker, headers, deck cards, buttons and cue rows.
- Expanded labels to `selected`, `active`, `layer`, `state` and `timecode`.
- Added the hint `click cue to select, right-click cue to take`.

### Outputs

- Changed: choosing the focused output's display switches fixed raster sizing
  to display-native. The toast reports `auto native`.

### Patterns

- Expanded Pocket Test into a platform-adventure scene with automatic
  `pocket-test` cycling and selectable `pocket-day`, `pocket-sunset`,
  `pocket-night` and `pocket-storm` variants.
- Added animated crab, jumping fish, parrot, turtle, dinosaur-style enemy and
  puff friend alongside the explorer, coin line and signal strip.

## 2026-03-04 (deck/output separation + stream outputs)

### Outputs

- Changed: window outputs default to `OFF` in new shows and newly created
  outputs. Output windows start hidden; loaded shows open disarmed regardless
  of saved enable state.
- `Preferences > Video` adds focused-output `Enabled`, which opens fullscreen
  on the selected display, plus `Prev / Next / Rescan` display assignment and
  a live display label.
- `F` enables the focused window output; remote: `VIDEO OUTPUT ON|OFF|TOGGLE`.
- `Esc` leaves fullscreen on the active output, falling back to a fullscreen
  output sharing the control display. That output remains intentionally
  windowed until explicitly re-armed.
- Three `Esc` presses within approximately `0.9 s` disarm all outputs. Re-arm
  with `F` on the output or `VIDEO OUTPUT ON`.
- Recovery restores display placement, raises hidden/minimized windows and
  reapplies fullscreen. Repeating `VIDEO OUTPUT ON` triggers recovery; `F`
  reasserts fullscreen instead of toggling to windowed.
- A `1 Hz` background check recovers enabled outputs that move off target.
- Display hot-plug and `Rescan` refresh valid assignments and reapply
  placement. Clicking a `Connected Displays` row assigns the focused output.

### Routing

- Route labels use `Deck 1`, `Output 2`, `None`, `Background` and `Layer N`.
- Route Editor layer controls use `-` and `+`, `Ctrl` for tenfold steps,
  `Shift` to reverse, and explicit `Assign / Unassign`, without a blocking
  popup.
- Added a Deck × Output matrix in Video settings. Row labels focus decks,
  column headers focus outputs, and cells assign routes.
- `MOVE / ADD` selects single-output routing or fan-out. Assigned cells adjust
  layers with click `+1`, `Shift+click -1`, and `Ctrl` for tenfold steps.
- Main controls include `Add Output`, `Link / Unlink`, `Layer- / Layer+`, and
  `Focused Route: Deck N -> Output N Background/Layer N/Not Linked`.

### Streaming

- Added independent FFmpeg-backed streams per output. Video settings control
  enable, `SRT / RTMP`, URL and bitrate.
- Remote: `VIDEO STREAM ON|OFF|TOGGLE`, `VIDEO STREAM SRT|RTMP`,
  `VIDEO STREAM URL ...`, `VIDEO STREAM BITRATE ...`.
- Streams combine H.264 video and stereo AAC. Audio follows the output's deck
  assignments, falling back to the host deck when no assignments exist.
- Outputs save window/stream type, mirror-source output, stream enable,
  protocol, URL and bitrate.
- Protocol names are normalized, bitrate is clamped to `500–50000 kbps`, and
  default URLs follow output index and protocol.

### Master cues

- Changed: group presets are presented as Master Cues, with default names
  `Master Cue 1`, `Master Cue 2` and matching prompts/toasts.
- Added `MASTER` and `MASTERCUE` aliases alongside `GROUP`.
- Saved Master Cues contain one cue-ID or bypass slot per deck and retain the
  focused Master Cue.
- Commands: `GROUP ADD`, `GROUP ADDEMPTY`, `GROUP SELECT`, `GROUP NAME`,
  `GROUP DELETE`, `GROUP SET <deck> <cue-token|SEL|ACTIVE|BYPASS>`,
  `GROUP BYPASS`, `GROUP CAPTURE SEL|ACTIVE`, `GROUP FIRE [index]`.
- `Ctrl+Shift+G` fires the focused Master Cue; `Ctrl+Shift+N` captures
  selected cues into a new one; `Ctrl+Shift+[` and `Ctrl+Shift+]` change
  focus.
- Rows show deck slots and a fire action. Click assigns the selected cue;
  `Shift+click` assigns the active cue; middle-click or `Ctrl+click` opens a
  picker; right-click bypasses the slot.

### Workspace

- The main window emphasizes program and outputs; the Decks window holds
  playlists and per-deck `Take / Go / Stop`.
- Deck headers show transport, timecode value/FPS, chase/free and run/hold
  state. The main panel shows focused-deck number, name and timecode.
- The tracker pages around the focused deck and reserves playlist-grid height
  so lower deck columns remain visible.
- The Decks window is always shown, with larger default and minimum
  dimensions.
- Added compact LSDJ-style tracker rows, `sel` and `act` cue-number columns
  and focused-deck highlighting.
- Main-header `New / Open / Save / SaveAs` controls manage the show. Save
  writes the active path immediately; SaveAs writes when a path is selected.
- An application quit event or closing the main window exits immediately.
  Closing Decks hides it; closing an output disarms that output.

### Cues

- `I` and `O` set trim-in and trim-out at the playhead, snapped to the cue's
  frame rate. `Shift+I` imports; `Shift+O` toggles the time overlay.
- While paused, `Left/Right` moves one frame, `Shift` five frames, `Ctrl` ten
  frames and `Alt` `1.0 s`, all frame-snapped.
- Output respects independent X/Y scale and `Fit / Fill / Stretch / Unscaled`.
- `off X / off Y` adjust by `1 px`. `scale X`, `scale Y`, `off X`, `off Y` and
  `rot` accept typed expressions with `+`, `-`, `*`, `/` and parentheses.

### Patterns

- Added a Pattern picker and per-cue `pattern` row. `-` and `+` cycle base
  types; the centre toggles supported motion.
- Added `smpte-bars-motion`, `crosshatch-motion`, `checkerboard-motion` and
  `full-*-motion`, with frame updates for every animated type.
- Remote: `PATTERN SET <type>`, `PATTERN LIST`, `PATTERN <type> MOTION`.
- Reworked Pocket Test as a deterministic tropical scene with sky, ocean and
  beach gradients, procedural palms, island silhouette, animated coins, retro
  explorer and bottom signal-reference strip.

### Remote protocol

- Text `STATUS` adds `OUTPUT ...` rows with `type`, `host`, `display`,
  `layers`, `mirror`, stream state, URL and bitrate.
- `STATUS JSON` adds `focusedOutput`, `outputCount` and `outputs[]`.

## March 2025 — the foundations

Deckboy's single-file prototype was rebuilt as a modular application.

### Platform support

- Established eight modules for core, media, rendering, control, interface,
  platform, NDI and browser support, with public APIs, a CMake build strategy,
  feature gates and a documented dependency graph.
- Added `55` dependency-free shared utilities for strings, timecode, colour
  conversion, field parsing and JSON escaping.
- Centralized FFmpeg and capture-process management.
- Added optional RtMidi input across platforms, `10-bit` DeckLink SDI output,
  Syphon/Spout texture sharing and native browser rendering, each with
  fallback behaviour when its SDK is absent.

### Build

- Added platform abstraction and GitHub Actions builds for Linux, macOS and
  Windows.
- Build with `cmake .. && make -j4`.
- Optional configuration: `-DENABLE_MIDI=ON`, `-DENABLE_SIPHON=ON`,
  `-DENABLE_SPOUT=ON`, `-DENABLE_DECKLINK=ON -DDECKLINK_SDK=/path/to/sdk`.
- Established GPL compliance and licensing.

### Diagnostics

- `./deckboy-native --self-check` reports the project root, sans/mono/pixel
  font availability, FFmpeg, ffprobe and NDI SDK status.
- Reports `ndi-sdk: not built (set DECKBOY_NDI_SDK or install SDK headers)`
  when NDI was not compiled.
- Reports UI sounds using a separate SDL audio device when available, and the
  default Companion TCP/UDP port `5510`.
