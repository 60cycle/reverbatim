# Offices, lecture rooms and a hotel

Rooms the tests fit, never compiled into the plugin: `tools/test.sh` and CI fail when these come out above 1.25 on the whole (1 = as close as a second recording of the room), and `tools/improve.sh` learns from them. The small rooms and rooms of work the other folders have none of, from a hotel room of 0.4 s to a lecture room of 1.2 s. Mono, at 16 kHz, and a second long: what they say about the fit stops at 8 kHz, and at the width.

Two positions of the loudspeaker in each room, heard by the first microphone (`MicID01`, of 31). The stairwell of the set (L227, 2.0 to 2.3 s) is left out: its files end at 1 s, about 30 dB down, and a fit cannot tell that from a room.

| File | Room | Size | T60 at 1 kHz | Source file |
|---|---|---|---|---|
| `c236_s1` | VUT FIT C236, meeting room | 7.0 × 4.1 × 3.6 m | 0.97 s | `VUT_FIT_C236/MicID01/SpkID01_20190503_S/01/RIR/IR_sweep_15s_45Hzto22kHz_FS16kHz.v00.wav` |
| `c236_s2` | VUT FIT C236, meeting room | 7.0 × 4.1 × 3.6 m | 0.98 s | `VUT_FIT_C236/MicID01/SpkID02_20190503_S/01/RIR/IR_sweep_15s_45Hzto22kHz_FS16kHz.v00.wav` |
| `d105_s2` | VUT FIT D105, lecture room | 17.2 × 22.8 × 6.9 m | 1.11 s | `VUT_FIT_D105/MicID01/SpkID02_20170901_S/01/RIR/IR_sweep_15s_45Hzto22kHz_FS16kHz.v00.wav` |
| `d105_s3` | VUT FIT D105, lecture room | 17.2 × 22.8 × 6.9 m | 1.12 s | `VUT_FIT_D105/MicID01/SpkID03_20170901_S/01/RIR/IR_sweep_15s_45Hzto22kHz_FS16kHz.v00.wav` |
| `e112_s2` | VUT FIT E112, lecture room | 11.5 × 20.1 × 4.8 m | 1.16 s | `VUT_FIT_E112/MicID01/SpkID02_20170824_S/01/RIR/IR_sweep_15s_45Hzto22kHz_FS16kHz.v00.wav` |
| `e112_s3` | VUT FIT E112, lecture room | 11.5 × 20.1 × 4.8 m | 1.18 s | `VUT_FIT_E112/MicID01/SpkID03_20170824_S/01/RIR/IR_sweep_15s_45Hzto22kHz_FS16kHz.v00.wav` |
| `hotel_conference_s1` | Hotel Skalský Dvůr, conference room | 28.2 × 11.1 × 3.3 m | 1.11 s | `Hotel_SkalskyDvur_ConferenceRoom2/MicID01/SpkID01_20170906_S/01/RIR/IR_sweep_15s_45Hzto22kHz_FS16kHz.v00.wav` |
| `hotel_conference_s2` | Hotel Skalský Dvůr, conference room | 28.2 × 11.1 × 3.3 m | 1.08 s | `Hotel_SkalskyDvur_ConferenceRoom2/MicID01/SpkID02_20170906_S/01/RIR/IR_sweep_15s_45Hzto22kHz_FS16kHz.v00.wav` |
| `hotel_room_s1` | Hotel Skalský Dvůr, hotel room | 4.4 × 2.8 × 2.6 m | 0.46 s | `Hotel_SkalskyDvur_Room112/MicID01/SpkID01_20170906_S/01/RIR/IR_sweep_15s_45Hzto22kHz_FS16kHz.v00.wav` |
| `hotel_room_s2` | Hotel Skalský Dvůr, hotel room | 4.4 × 2.8 × 2.6 m | 0.39 s | `Hotel_SkalskyDvur_Room112/MicID01/SpkID02_20170906_S/01/RIR/IR_sweep_15s_45Hzto22kHz_FS16kHz.v00.wav` |
| `l207_s1` | VUT FIT L207, office | 4.6 × 6.9 × 3.1 m | 0.60 s | `VUT_FIT_L207/MicID01/SpkID01_20171223_S/01/RIR/IR_sweep_15s_45Hzto22kHz_FS16kHz.v00.wav` |
| `l207_s2` | VUT FIT L207, office | 4.6 × 6.9 × 3.1 m | 0.64 s | `VUT_FIT_L207/MicID01/SpkID02_20171227_S/01/RIR/IR_sweep_15s_45Hzto22kHz_FS16kHz.v00.wav` |
| `l212_s1` | VUT FIT L212, office | 7.5 × 4.6 × 3.1 m | 0.70 s | `VUT_FIT_L212/MicID01/SpkID01_20170818_T/01/RIR/IR_sweep_15s_45Hzto22kHz_FS16kHz.v00.wav` |
| `l212_s2` | VUT FIT L212, office | 7.5 × 4.6 × 3.1 m | 0.70 s | `VUT_FIT_L212/MicID01/SpkID02_20170820_T/01/RIR/IR_sweep_15s_45Hzto22kHz_FS16kHz.v00.wav` |
| `q301_s1` | VUT FIT Q301, office | 10.7 × 6.9 × 2.6 m | 0.50 s | `VUT_FIT_Q301/MicID01/SpkID01_20170910_T/01/RIR/IR_sweep_15s_45Hzto22kHz_FS16kHz.v00.wav` |
| `q301_s4` | VUT FIT Q301, office | 10.7 × 6.9 × 2.6 m | 0.56 s | `VUT_FIT_Q301/MicID01/SpkID04_20170915_S/01/RIR/IR_sweep_15s_45Hzto22kHz_FS16kHz.v00.wav` |

**Data**: BUT Speech@FIT Reverb Database, release 19_06 (`BUT_ReverbDB_rel_19_06_RIR-Only.tgz`), Brno University of Technology, https://speech.fit.vut.cz/software/but-speech-fit-reverb-database, [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) by that page; the archive's `read_me.txt` gives the [Apache License 2.0](https://www.apache.org/licenses/LICENSE-2.0). The files here are used and passed on under the CC BY 4.0 that the download page gives. The article it goes with: I. Szöke, M. Skácel, L. Mošner, J. Paliesek and J. Černocký, *Building and evaluation of a real room impulse response dataset*, IEEE Journal of Selected Topics in Signal Processing 13(4), 2019, https://arxiv.org/abs/1811.06795.

## What was changed

- The start cut to 3 ms before the sound arrives (the first sample within 20 dB of the peak), with a 1 ms fade in. Most start there already.
- The end cut where the tail reaches its noise, with a 20 ms fade out: in the hotel room's two, `l207_s1` and `q301_s1`. The others reach the end of the file first.
- The peak set to -1 dB, 16-bit WAV with triangular dither, at the rate of the source (16 kHz). The source is 16-bit too.
