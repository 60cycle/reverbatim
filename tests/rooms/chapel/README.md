# St. Nicholas Chapel, Aachen Cathedral

Rooms the tests fit, never compiled into the plugin: `tools/test.sh` and CI fail when these come out above 1.25 on the whole (1 = as close as a second recording of the room), and `tools/improve.sh` learns from them. A late-Gothic two-storey hall chapel of about 3050 m³, two rooms coupled, 4.6 s at mid frequencies: twice as long as anything in `factory/`.

| File | Source | Receiver | Source file |
|---|---|---|---|
| `s1_r2` | main hall | main hall | `Nikolauskapelle_Source1_BRIR/S1-Do_R2.wav` |
| `s2_r10` | apse, ground floor | main hall | `Nikolauskapelle_Source2_BRIR/S2-Do_R10.wav` |
| `s3_r4` | gallery, above the apse | main hall | `Nikolauskapelle_Source3_BRIR/S3-Do_R4.wav` |

Of the 46 positions measured, the one in the middle for each source by how closely Reverbatim fits it (a fit was made of all 46: from 0.94 to 1.70, 1.16 on the whole).

**Data**: Martin Zerwas and Selin Kayku, *Room acoustic measurement, decay analysis and simulation data — St. Nicholas Chapel, Aachen Cathedral*, version 1.2, https://doi.org/10.5281/zenodo.20428705, [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). The article it goes with: M. Zerwas and S. Kayku, Acta Acustica (forthcoming).

## What was changed

- Made stereo from the four B-format channels (FuMa, W at 1/√2): two virtual cardioids, 45° to the left and to the right of the microphone's front, `L/R = 0.7071 W + 0.3536 X ± 0.3536 Y`.
- The start cut to 3 ms before the sound arrives (the first sample within 20 dB of the peak), with a 1 ms fade in.
- The end cut at 5 s with a 20 ms fade out: the tail is in its noise by then, about 78 dB down.
- The peak set to -1 dB, 16-bit WAV with triangular dither, at the rate of the source (48 kHz).
