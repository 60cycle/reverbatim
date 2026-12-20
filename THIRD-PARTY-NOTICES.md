# Third-party components

Reverbatim's own code is licensed under the GNU General Public License, version 3 or later (`LICENSE`).
A built plugin also contains the components below, so a binary is distributed as a whole under the
GNU Affero General Public License, version 3 (`LICENSE-AGPL-3.0`).

The fit and the reverb (`core/`, `fit/`, `dsp/`) use no third-party code.

## Linked into the plugin

| Component | Version | Licence | Source |
|---|---|---|---|
| JUCE framework, with the change in `plugin/patches/` | 8.0.15 | AGPL-3.0 | https://github.com/juce-framework/JUCE |
| VST 3 SDK (bundled with JUCE) | as bundled | MIT, © Steinberg Media Technologies GmbH | https://github.com/steinbergmedia/vst3sdk |
| Audio Unit SDK (bundled with JUCE; macOS builds only) | as bundled | Apache-2.0, © Apple Inc. | https://github.com/apple/AudioUnitSDK |
| HarfBuzz (bundled with JUCE) | as bundled | Old MIT | https://github.com/harfbuzz/harfbuzz |
| SheenBidi (bundled with JUCE) | as bundled | Apache-2.0 | https://github.com/Tehreer/SheenBidi |
| libpng (bundled with JUCE) | as bundled | libpng / zlib | http://www.libpng.org |
| IJG JPEG library (bundled with JUCE) | as bundled | Independent JPEG Group licence | https://www.ijg.org |
| zlib (bundled with JUCE) | as bundled | zlib | https://zlib.net |
| FLAC (bundled with JUCE) | as bundled | BSD-3-Clause, © Xiph.Org Foundation | https://xiph.org/flac |
| Ogg Vorbis (bundled with JUCE) | as bundled | BSD-3-Clause, © Xiph.Org Foundation | https://xiph.org/vorbis |
| Figtree typeface, Latin subset (in the editor page) | variable | SIL OFL 1.1 (`Figtree-OFL.txt`, in the source under `ui/`), © 2022 The Figtree Project Authors | https://github.com/erikdkennedy/figtree |
| Microsoft WebView2 loader (Windows builds only) | 1.0.1901.177 | Microsoft WebView2 SDK licence | https://www.nuget.org/packages/Microsoft.Web.WebView2 |

This software is based in part on the work of the Independent JPEG Group.

## Impulse responses in the plugin

The spaces that come with Reverbatim (`factory/` in the source). All five were changed: the silence before the sound cut, the level set, and stored as 24-bit WAV; more in `factory/README.md`. A fit made from one contains its first 50 to 120 ms.

| Space | From | Authors | Licence |
|---|---|---|---|
| Theatre, Chamber Hall, Concert Hall | [Open Database of Spatial Room Impulse Responses at Detmold University of Music](https://doi.org/10.5281/zenodo.4116247) | Sebastià V. Amengual Garí, Banu Sahin, Dusty Eddy, Malte Kob | [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) |
| Small Club, Church | [PaRIRset](https://doi.org/10.57967/hf/9774) | Enric Gusó, Xavier Serra | [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/) |

## Samples in the plugin

The dry loops behind the play button (`sample/` in the source); more in `sample/README.md`.

| Sample | From | Author | Licence |
|---|---|---|---|
| Piano, Drums | [Versilian Community Sample Library](https://github.com/sgossner/VCSL), single notes and hits | Versilian Studios and contributors | [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/) |
| Vocal | [Missing Person](https://ccmixter.org/files/orrisroot/55876), its first two lines | Orrisroot | [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/) |
