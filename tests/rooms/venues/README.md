# Concert venues, through their PA

Rooms the tests fit, never compiled into the plugin: `tools/test.sh` and CI fail when these come out above 1.25 on the whole (1 = as close as a second recording of the room), and `tools/improve.sh` learns from them. Two more from the same set are in `factory/`.

| File | Venue | Length | Source file |
|---|---|---|---|
| `acustica_outdoors` | Plaça de la palmera, Figueres (outdoors) | 0.86 s | `train/0000_02_acusticaOutdoors_d1_orig.wav` |
| `lleida_cafe` | Cafè del Teatre, Lleida | 0.69 s | `train/0020_03_lleidaCafe_d1_orig.wav` |
| `saragossa_armas` | Las Armas, Saragossa | 0.47 s | `train/0040_04_saragossaArmas_d1_orig.wav` |
| `barcelona_p62` | Paral·lel 62, Barcelona | 0.68 s | `train/0060_05_barcelonaP62_d1_orig.wav` |
| `alicante_magma` | Magma, Alicante | 0.40 s | `train/0080_07_alicanteMagma_d1_orig.wav` |
| `madrid_riviera` | La Riviera, Madrid | 0.40 s | `train/0100_08_madridRiviera_d1_orig.wav` |
| `granada_el_tren` | El Tren, Granada | 0.39 s | `train/0120_11_granadaElTren_d1_orig.wav` |
| `gijon_acapulco` | Acapulco, Gijón | 0.41 s | `train/0140_14_gijonAcapulco_d1_orig.wav` |
| `murcia_rem` | REM, Murcia | 0.36 s | `train/0160_15_murciaRem_d1_orig.wav` |
| `bilbo_antzokia` | Antzokia, Bilbo | 0.87 s | `train/0180_18_bilboAntzokia_d1_orig.wav` |
| `cordoba_hangar` | Hangar, Córdoba | 0.30 s | `train/0220_20_cordobaHangar_d1_orig.wav` |
| `almeria_berlin` | Berlin Club, Almeria | 0.28 s | `train/0240_21_almeriaBerlin_d1_orig.wav` |
| `sevilla_sala_x` | Sala X, Sevilla | 0.67 s | `train/0280_23_sevillaSalaX_d1_orig.wav` |
| `vilafranca_auditori` | Auditori Municipal Maria Rosa Juncosa, Vilafranca del Penedès | 0.54 s | `train/0300_24_vilafrancaAuditori_d1_orig.wav` |
| `cornella` | Sala Ramon Romagosa, Cornellà de Llobregat | 0.42 s | `train/0320_25_cornella_d1_orig.wav` |
| `barcelona_apolo1` | Apolo, Barcelona | 0.59 s | `train/0360_27_barcelonaApolo1_d1_orig.wav` |
| `valencia_moon_new_pa` | Moon, València | 0.75 s | `train/0380_28_valenciaMoonNewPA_d1_orig.wav` |
| `murcia_mamba` | Mamba!, Murcia | 0.76 s | `train/0400_29_murciaMamba_d1_orig.wav` |
| `sevilla_custom` | Custom, Sevilla | 0.65 s | `train/0420_30_sevillaCustom_d1_orig.wav` |
| `madrid_eslava` | Teatro Eslava, Madrid | 1.04 s | `train/0440_31_madridEslava_d1_orig.wav` |
| `santiago_capitol` | Capitol, A Coruña | 0.57 s | `train/0460_32_santiagoCapitol_d1_orig.wav` |
| `gijon_albeniz` | Teatro Albeniz, Gijon | 0.65 s | `train/0480_33_gijonAlbeniz_d1_orig.wav` |
| `vitoria_jimmy_jazz` | Jimmy Jazz, Gasteiz | 0.41 s | `train/0500_34_vitoriaJimmyJazz_d1_orig.wav` |
| `saragossa_oasis` | Sala Oasis, Saragossa | 0.67 s | `train/0520_35_saragossaOasis_d1_orig.wav` |
| `vilafranca_auditori_outdoors` | Auditori Municipal Maria Rosa Juncosa, Vilafranca del Penedès (outdoors) | 0.22 s | `train/0540_36_vilafrancaAuditoriOutdoors_d1_orig.wav` |
| `labisbal_outdoors` | Museu de la Terracota, La Bisbal (outdoors) | 0.38 s | `train/0560_37_labisbalOutdoors_d1_orig.wav` |
| `k2p1` | Fòrum de Barcelona, Barcelona (outdoors) | 0.38 s | `train/0583_40_K2p1_d1_orig.wav` |
| `k2p3` | Fòrum de Barcelona, Barcelona (outdoors) | 0.38 s | `train/0583_41_K2p3_d1_orig.wav` |

**PaRIRset**: Gusó and Serra, *CrowdioSet and PaRIRset: Two Datasets Towards Live Music Source Separation*, https://doi.org/10.57967/hf/9774, [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/). One recording for every venue in the set (the first `d1_orig` of each), but for `monocicle`, 0.1 s outdoors, which the fitter refuses, and the two in `factory/`.

## What was changed

- The start cut to 3 ms before the sound arrives (the first sample within 20 dB of the peak), with a 1 ms fade in: the 60 to 100 ms of silence in the recordings would have become pre-delay.
- The peak set to -1 dB, 16-bit WAV with triangular dither, at the rate of the source (44.1 kHz). The source is 16-bit too.
