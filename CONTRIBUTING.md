# Building and testing Reverbatim

## Layout

- `core/`, `fit/`, `dsp/`: the measurement, the fit and the reverb, in plain C++17 with no third-party code.
- `plugin/`: the JUCE 8 plugin around them; `ui/index.html` is the whole editor, compiled into the binary.
- `tools/`: the command-line tools, `test.sh` and `improve.sh`.
- `factory/`, `sample/`, `tests/rooms/`: the recordings, each folder with a README giving their source and licence.

## Building

```
git clone --depth 1 --branch 8.0.15 https://github.com/juce-framework/JUCE third_party/JUCE8
git -C third_party/JUCE8 apply ../../plugin/patches/juce8-linux-webview.patch
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
ninja -C build
```

Every build copies `Reverbatim.vst3` into `~/.vst3`; `-DREVERBATIM_COPY_PLUGIN=OFF` keeps it in the build folder.
`-DREVERBATIM_LTO=OFF` makes rebuilds much faster while developing, and `-DREVERBATIM_DEV=ON` shows at the top of the
window what the plugin takes right now, as a share of one core. On Linux the editor needs `libwebkit2gtk-4.1-dev` and
`libgtk-3-dev` to build, and the update check `libcurl4-openssl-dev`.

## The command-line tools and the tests

Without JUCE (`-DREVERBATIM_PLUGIN=OFF`) the fit and the reverb build on their own, with a command-line tool and the
tests:

```
build/reverbatim check my-hall.wav             # fit, render and compare, band by band
build/reverbatim fit my-hall.wav -o hall.json  # the fit, as the plugin stores it, and how close it came (--detail: of what)
build/reverbatim render hall.json -o model.wav --decay 1.5
build/reverbatim process hall.json dry.wav -o wet.wav --mix 0.3
build/reverbatim-tune factory tests/rooms/* ~/irs --each  # how close the fits of many IRs come, a line for each
build/reverbatim-tests                         # IRs with a known answer, and the rooms in factory/
ninja -C build reverbatim-plugin-test && build/plugin/reverbatim-plugin-test   # the plugin itself, offline
```

`tools/test.sh` runs the tests and the table of how close the fits come, as CI does.
[How close it comes](docs/how-it-works.md#how-close-it-comes) says what the numbers mean, and
[it improves itself](docs/how-it-works.md#it-improves-itself) how `tools/improve.sh` tunes the fitter.

After a change to the fit, the spaces in `factory/` have to be made anew: [`factory/README.md`](factory/README.md)
says how.

## Recordings

Every recording in the repository is named, with its source and licence, in the README beside it, and
`plugin/check-audio.sh` fails when one is not. A new one also goes into `THIRD-PARTY-NOTICES.md`, and only under a
licence that lets anyone pass it on, also commercially.

## Releases

A tag `vX.Y.Z` starts `.github/workflows/release.yml`, which checks the tag against `CMakeLists.txt` and
`CHANGELOG.md`, builds Linux, macOS and Windows, and creates a draft release with one zip per system. Publishing the
draft is done by hand.
