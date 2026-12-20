<div align="center">

<img src="logo/icon.png" alt="" width="112">

# Reverbatim

**Any impulse response, as a reverb you can play with.**

[Download](https://github.com/60cycle/reverbatim/releases/latest) ·
[Manual](docs/manual.md) ·
[How it works](docs/how-it-works.md)

</div>

---

A free reverb plugin for Windows, macOS and Linux: VST3, and Audio Unit on macOS.

Drop in an impulse response (IR), the recording of how a room, hall, plate or reverb unit answers a single click.
Reverbatim measures how it rings and fits an algorithmic reverb to it, with no tuning by ear. You keep the sound of
the room, and get every knob a recording can't give you.

![Reverbatim with the Concert Hall loaded: the decay time in every octave over the knobs](docs/screenshot.png)

## What you get

- **The room, by measurement.** Reverbatim measures how long the IR rings in every octave, its tone in every third
  octave, its width and how dense its echoes are. It fits a reverb to those numbers, renders it, measures it the same
  way and corrects what is still off. A fit takes 2 to 15 seconds.
- **The real start, then the fit.** The first 40 to 250 ms play exactly as recorded. The fitted tail takes over
  where the room's echoes have blurred into one.
- **Knobs a recording doesn't have.** Make the reverb longer, darker, larger or wider while it rings; modulate it,
  let it shimmer up an octave, or freeze it. Every control glides, without clicks, on the tail that is already there.
- **Room for what you play.** Ducking dips the reverb, or shortens the decay itself, while the input plays.
- **Hear how close it is.** One switch plays the original IR by convolution, at the same level, so you can compare.
  The match is a number too: 1 is as close as a second recording of the same room.
- **See the decay, and draw it.** The chart puts the IR's decay per octave beside the reverb's. Pull the line to
  change the bass, the middle and the treble.
- **Five real rooms built in,** from a small club to a church. Every IR you fit is kept for any project, and an
  update never changes a mix.
- **Light.** Under 1% of one core at 48 kHz, nothing at all once it is silent, and no latency.
- **Yours, with nothing attached.** Free and open source. No account, no copy protection, nothing sent anywhere.

## Install

Grab the zip for your system from the [releases page](https://github.com/60cycle/reverbatim/releases). Each holds
the VST3 plugin; the macOS one also the Audio Unit for Logic and GarageBand. Copy the plugin to your plugin folder.

- **Windows 10/11 (64-bit):** `Reverbatim.vst3` into `C:\Program Files\Common Files\VST3`.
- **macOS 10.15 or later (Apple Silicon or Intel):** `Reverbatim.vst3` into `~/Library/Audio/Plug-Ins/VST3`,
  `Reverbatim.component` into `~/Library/Audio/Plug-Ins/Components`.
- **Linux (x86-64, glibc 2.35 or later: Ubuntu 22.04, Debian 12, Fedora 36 or newer):** `Reverbatim.vst3` into
  `~/.vst3`. The window needs WebKitGTK (`libwebkit2gtk-4.1` or `-4.0`); without it Reverbatim still plays, with a
  plainer window.

> [!IMPORTANT]
> Reverbatim is not signed with a paid Apple developer certificate, so macOS blocks it at first. Allow it once in
> the Terminal, after copying it:
>
> ```
> xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/Reverbatim.vst3
> ```
>
> For the Audio Unit, the same with the path to `Reverbatim.component`.

## Updates

Reverbatim tells you when a newer version is out: *Update x.y.z* appears in the top bar. Click it to open the release
page in your browser, and install it as the first time. Click × to skip that version; you hear about the next one.
Nothing is downloaded or installed by itself.

To find out, Reverbatim asks GitHub for the latest release, at most once a day and only while its window is open. The
request contains nothing but the installed version. What it found is kept in `update.json`, next to the `fits` folder
(see the [manual](docs/manual.md)). To turn the check off, put `{ "check": false }` in that file. On Linux the check
needs libcurl, which nearly every system has; without it there is no check.

Once you have used Reverbatim for a while (ten sessions, at least two days apart from the first), it asks once
whether it is worth a coffee on [Ko-fi](https://ko-fi.com/patrickiel). *Not now* asks again in two weeks; *Don't
show this again* or the coffee, never. The answer is kept in `60 Cycle/SupportAsk.settings` (under `~/.config` on Linux,
`~/Library/Application Support` on macOS, `%APPDATA%` on Windows) and is shared with the other 60 Cycle plugins, so
you are asked once for all of them.

## First five minutes

1. Put Reverbatim on a bus or an aux send in any host that loads VST3 or Audio Units.
   The first time, it shows how it works in five steps, with sound; **?** at the top right brings that back.
2. Choose a space from the menu at the top left, or drop an IR onto the window: WAV, AIFF, FLAC or Ogg, mono or
   stereo, up to 30 s.
3. No track at hand? The play button at the top plays a dry piano, drums or vocal through it.
4. Flip **IR | Algorithmic** to hear the original beside the fit, then turn knobs. **Reset** brings back the fit,
   **Random** throws the dice.

The [manual](docs/manual.md) goes through every control, and where your fits are kept.

## Feedback and bugs

Open an [issue](https://github.com/60cycle/reverbatim/issues). For a fit that comes out wrong, say which IR it
was, and where it can be found if it is public.

## For developers

Reverbatim is C++17. The measurement, the fit and the reverb use no third-party code and build on their own, with a
command-line tool and the tests; the plugin around them is JUCE 8, with the whole editor a web page in the system's
web view.

- [CONTRIBUTING.md](CONTRIBUTING.md) build, run and test from source
- [docs/how-it-works.md](docs/how-it-works.md) the fit, how its match is measured, and how it tunes itself
- [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md) what else is in a build, and the recordings that ship with it

## Licence

Reverbatim's own code is free software under the
[GNU General Public License, version 3 or later](LICENSE). The plugin links JUCE under its AGPLv3 option, so a built
plugin is distributed under the [GNU Affero General Public License, version 3](LICENSE-AGPL-3.0). The source is at
https://github.com/60cycle/reverbatim.

VST is a registered trademark of Steinberg Media Technologies GmbH, and Audio Units a trademark of Apple Inc.
Reverbatim is not affiliated with or endorsed by either.
