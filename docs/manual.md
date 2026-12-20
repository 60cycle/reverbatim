# Using Reverbatim

Everything on the screen, and what Reverbatim keeps where. The [README](../README.md) says how to install it, and
[how it works](how-it-works.md) how the fit is made.

## The controls

From the first 40 to 250 ms on (longer for a longer decay) the IR plays as recorded; after that a feedback delay
network fitted to the IR takes over. Every control works on that fit:

| Group | Control | What it does |
|---|---|---|
| **Decay** | **Decay** | the decay time of every octave, times 0.25 to 4 |
| | **Low decay** | the decay time of the bass, times 0.5 to 2: in full up to 125 Hz, less and less up to 1 kHz |
| | **Damping** | shorter (or longer) decay above 1 kHz, per octave |
| **Motion** | **Depth**, **Rate** | slow modulation of the delay lines, against metallic ringing (off by default, which keeps the fit exact) |
| | **Shimmer** | part of the tail climbs an octave with every pass through the network, again and again as it rings (off by default) |
| **Space** | **Pre-delay** | added to the IR's own |
| | **Size** | longer or shorter delay lines: a larger or smaller space, same decay |
| **Tone & width** | **Low cut**, **High cut** | take the bass or the treble out of the reverb, 12 dB per octave (off by default) |
| | **Width** | from mono to twice as wide; what a mono listener hears stays the same |
| **Ducking** | **Amount** | dips the reverb by up to 24 dB while the input plays (off by default) |
| | **Shorten** | shortens the decay itself while the input plays, by up to 90% at 1 kHz: what rang before is gone, where Amount lets it come back (off by default) |
| | **Release** | how long both take to let go |
| **Balance** | **Early**, **Late** | the level of the recorded early part and of the fitted tail |
| | **Mix** | dry / wet, at the same loudness all the way: the wet is brought to the level of the dry, and the two cross at equal power |
| | **Freeze** | holds the tail as it is |

The first three groups are the reverb itself, the last three how it sits with the input. All of them can be turned
or automated while the reverb rings: the tail that is there follows, without clicks.

A knob shows its value while the pointer is on it, and a group its switch, its die and, once a knob is away from the
fit, its reset arrow; the switch of a group that is off always shows.

Each group has a switch: off, it plays as fitted, and its knobs keep their place for when it is on again. The arrow in
a group puts its knobs back to the fit, and **Reset** does so for every group and turns them all on.

The die in a group gives its knobs random values, and **Random** does so for every group that is on: within a range
that stays usable, and more often near the fit than far from it. Mix, Freeze and the switches stay as they are.

Drag a knob or scroll over it (with Shift for small steps), double-click it for the fit's value, or click its number
and type one: `1.5`, `20 ms`, `8k`, `off`. The line under the chart says what the control under the pointer does.

## The chart

The chart shows how long the IR rings in each octave (dots) and how long the algorithmic reverb does (line), as the
controls set it. The layers under the line are what plays as it dies away, one for every 10 dB. Pull the line by its
rings to change it: 125 Hz moves Low decay, 1 kHz moves Decay, 8 kHz moves Damping. Shimmer and Shorten are not in
it: the one moves sound from octave to octave, the other comes and goes with the input.

The line under the chart gives the fit's match in a word and a number; click it for what the number is made of.
[How close it comes](how-it-works.md#how-close-it-comes) says what they mean.

## A/B

The **IR | Algorithmic** switch plays either the algorithmic reverb or the original IR itself, by convolution, at
its own timing and at the same level relative to the fit, so you can hear how close the fit is. Both run while the
window is open and the switch crossfades, so either side has its tail when you switch to it. Mix, Pre-delay,
Tone & width and Ducking's Amount and Release act on both sides; the other controls only on the algorithmic reverb.

## Spaces and fits

Reverbatim comes with five spaces, in the menu at the top left: **Small Club**, **Theatre**, **Chamber Hall**,
**Concert Hall** and **Church**. They are recordings of real rooms under licences that let them be passed on;
[`factory/README.md`](../factory/README.md) says whose they are and what was changed.

Drop an IR onto the window, or click **Load IR…**: WAV, AIFF, FLAC or Ogg, mono or stereo, up to 30 s. The reverb
is mono in (the two input channels are summed), stereo out.

A fit of your own is stored in the project, and also kept on this computer so that any instance can load it again
from the same menu:

- Linux: `~/.config/Reverbatim/fits`
- Windows: `%APPDATA%\Reverbatim\fits`
- macOS: `~/Library/Reverbatim/fits`

Reverbatim knows an IR by its audio, not by the name of its file. Drop the same one again and its saved fit is there
at once. Drop another one of the same name, or the same file after an edit, and it is saved beside the first, as
"Hall 2". Reverbatim does not watch the original file: changing or deleting it changes nothing.

A project stores the fit, which includes the IR's start (the part played as recorded, 250 ms at most), but not the
rest of the IR. For A/B, the whole IR is kept in that folder next to its fit (`<name>.ir.wav`): a project opened on
a computer without it plays the algorithmic reverb, and offers no IR to compare. It never compares with another IR
that happens to have the same name. The spaces that come with Reverbatim have their IR everywhere.

A project keeps its fit as it was made, also when a later version of Reverbatim fits better: an update never changes
a mix. Where the IR of such a fit is on the computer, **Fit again** appears beside its name and makes it anew, when
you ask. A saved fit chosen from the menu is made anew by itself, as no project depends on it: the old one plays
until the new one is there.

A project whose fit was made with a newer Reverbatim, in a format this one cannot read, says so and keeps the fit as
it is, also when you save the project, until you choose another.

## The introduction and the sample

The first time it opens with nothing loaded, Reverbatim shows how it works, in five steps and with sound. It plays
beside your project and changes nothing in it. **?** at the top right shows it again; an empty file `introduced`,
beside the `fits` folder, is how Reverbatim knows that you have seen it.

The play button at the top plays a short dry sample in place of the input, to try a reverb without a track: piano,
drums or a vocal, chosen beside the button while it plays. It stops when you close the window, and is never in an
offline render. [`sample/README.md`](../sample/README.md) says where they are from.

## What it costs

It takes under 1% of one core of a current desktop processor at 48 kHz, a little over with Depth, Shimmer and
Shorten all on, and next to nothing once the input and the tail are silent. While the window is open the IR for A/B
runs beside it, for about 1.5% more (a few seconds of IR). It adds no latency.

The editor is drawn by the system's web view: WebView2 on Windows, WebKitGTK on Linux (`libwebkit2gtk-4.1` or
`-4.0`). Where it is missing the plugin still works, with a plainer window.
