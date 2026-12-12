# The samples Reverbatim plays

The dry loops behind the play button, compiled into the plugin: mono, 48 kHz. The introduction plays the piano.

| File | What | From |
|---|---|---|
| `piano.flac` | an upright piano, 6 s | single notes of the [Versilian Community Sample Library](https://github.com/sgossner/VCSL) (VCSL) |
| `drums.flac` | kick, snare and hi-hat, 6 s | single hits of VCSL |
| `vocal.flac` | the first two lines of a song, 9.6 s | [Missing Person](https://ccmixter.org/files/orrisroot/55876) by Orrisroot, the dry FLAC |

All are [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/).

`make.sh` makes them anew (needs curl and ffmpeg). It fetches the notes and hits itself. The song you download from its page, and give to it; without it, `vocal.flac` stays as it is:

```
sample/make.sh orrisroot_-_Missing_Person.flac
```

What a loop needs here:

- Dry, with every sound damped: what rings on is the reverb.
- Gaps between the sounds, to hear the tail. In the piano under 1 s, so that Freeze always has something to hold in the introduction.
- Silence at its end, where it starts again.
- About as loud as the others (-24 LUFS), with its peak at -5 dB at most.

Another one also needs its name in `ui/index.html` (`SAMPLES`), in the order of `FitLibrary::sample`.
