# The Deckboy theme through the tracker's mixer

`deckboy-theme-mixed.poop` is Deckboy Collage v8 (the version from #67 that ends on the pool-ball
hit) with a mix already in it: a room and an echo on two sends, effects on the channels' sound and
picture, and knobs the pattern turns. The twelve clips it needs are inside the file, with their
credits in `CREDITS.txt`; nothing else is needed. This branch is #80's plus this folder. It is for
trying the mix with VST3s, not for merging.

## Load and render

Deckboy has to be built from this branch or #80: older builds refuse the MIX section.

```
TRACKER MODE MUSIC
MUSIC IMPORT <path>/theme-mix/deckboy-theme-mixed.poop
MUSIC LOADED                      (wait for loaded=12)
MUSIC RENDER <path>/out.mp4 42 1080x1920
MUSIC                             (render="rendered ..." when it is done)
```

Render 42 seconds and no more or less: the last hit rings out in an empty pattern put there for it,
and past that the song would start again. As it is, the file measures -16.7 LUFS.

## Putting VST3s in

`--plugins` lists what the machine has. A strip is a channel (1-6), `S1`, `S2` or `MASTER`.

```
MUSIC FX S1 1 PLUGIN <name>       (in the room's place)
MUSIC FX S1 1 100                 (all of it)
MUSIC FX S1 1 PARAMS              (its controls, then PARAM <name> <0-100>)
MUSIC FX 3 ADD plugin 100         (a new slot at the end of the bass)
MUSIC FX 3                        (state=running, latency and load, or what is wrong)
```

| Strip | What plays there | Now on it |
|---|---|---|
| 1 | marimbas and bombarde: the tune | room, echo in the break, fader by letter V |
| 2 | log xylophone, in the break | room |
| 3 | ophicleide: the bass | low pass, opened by letter J |
| 4 | taiko: the kick | compressor |
| 5 | tabor and tabla | room |
| 6 | metronome, typewriter, pool break | high pass |
| S1, S2 | the room and the echo | Reverb; Delay, then a low pass |

- On a send, set the plugin itself to fully wet: a send only adds to what the channels already play.
- Add after the bass's low pass, not before: letter J turns slot 1 of channel 3, and a slot moved
  with `MOVE` keeps its letter. `MUSIC KNOB <channel>` says what each letter turns.
- Letters can turn a plugin's first four controls too: `MUSIC KNOB 1 J fx1.a`.
- The tune should stay in front, and the notes, the players and the ending as they are.
