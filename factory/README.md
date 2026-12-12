# The spaces Reverbatim comes with

Each is an impulse response (`.wav`) and the fit made from it (`.json`), both compiled into the plugin. Their names in the menu, and the credit shown when the pointer is on the name of the loaded one, are in `plugin/Source/FitLibrary.cpp`.

| Files | Recording | T60 at 1 kHz | Source file |
|---|---|---|---|
| `small_club` | Dabadaba, San Sebastián, through its PA | 0.5 s | PaRIRset, `train/0200_19_donostiDabadaba_d1_orig.wav` |
| `theatre` | Sommertheater, Detmold, dummy head | 1.0 s | Detmold, `SetA_SingleSources/Data/SommerTheater/DummyHead/C1S1R4.wav` |
| `chamber_hall` | Brahmssaal, Detmold, dummy head | 1.2 s | Detmold, `SetA_SingleSources/Data/Brahmssaal/DummyHead/C1S1R6.wav` |
| `concert_hall` | Konzerthaus, Detmold, dummy head | 1.6 s | Detmold, `SetC_DenseKH_LSOrchestra/Data/DummyHead/S4R372.wav` |
| `church` | Sanagustin Kulturgunea, Azpeitia, a former church, through its PA | 2.0 s | PaRIRset, `train/0260_22_azpeitiaSanagustin_d1_orig.wav` |

- **Detmold**: Amengual Garí, Sahin, Eddy and Kob, *Open Database of Spatial Room Impulse Responses at Detmold University of Music*, https://doi.org/10.5281/zenodo.4116247, [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).
- **PaRIRset**: Gusó and Serra, https://doi.org/10.57967/hf/9774, [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/).

## What was changed

- The start cut to 3 ms before the sound arrives, with a 1 ms fade in: the silence in the recordings (58 to 95 ms) would have become pre-delay.
- The end of the three Detmold recordings cut with a fade, near where they reach their noise: at 1.3 s (theatre), 1.5 s (chamber hall) and 1.42 s (concert hall).
- The left channel of the church raised by 4.7 dB: it was that much quieter from the first sound to the end of the tail.
- The peak set to -1 dB, 24-bit WAV at the rate of the source.

The church ends after 0.9 s, about 38 dB down, as its source does. The fitted reverb carries on from there, so in the A/B its tail is the longer one.

## After a change to the fit

`tools/improve.sh` does this by itself. By hand: raise `kFitterVersion` in `fit/Fit.h`: that is how Reverbatim knows that a saved fit can be made better. Then build `reverbatim` and make these anew:

```
for f in factory/*.wav; do build/reverbatim fit $f -o ${f%.wav}.json; done
```

The plugin test checks that each fit belongs to its IR, plays its decay and is of this version, and that a space fitted now comes out as it is here. An IR may only be added here if its licence lets anyone pass it on, also commercially: no NC, and nothing that is only "free to use".
