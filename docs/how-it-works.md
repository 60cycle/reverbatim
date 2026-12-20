# How it works

A convolution reverb plays an IR back exactly, but the IR is a recording: it cannot be made longer, darker or larger
while it rings, move or climb in pitch, make way for what you play, or be frozen. An algorithmic reverb can do all of
that, but making one sound like a particular room is slow hand tuning.

Reverbatim does both. The first 40 to 250 ms, longer for a longer decay, it plays the IR exactly as recorded: past
the point where a room's echoes blur into a dense tail (its mixing time), and until the network that follows has
come round. From there a feedback delay network takes over, fitted by measurement to decay like the IR in every
octave, to have its tone in every third octave and its width in every octave, and to be as dense as it. Every control
then works on the fit ([the manual](manual.md#the-controls) lists them).

## The fit

1. **Measure the IR.** Per octave from 31 Hz to 16 kHz: the decay time (T60, from Schroeder's backward integration,
   with the noise floor found by Lundeby's method) and the level of the tail; per third octave, the energy of the
   tail; the echo density (Abel and Huang) that marks the mixing time, and the correlation of the two channels, per
   octave: a real room is nearly mono in the bass and wide above.
2. **Lay out the reverb.** A 16-line feedback delay network: Hadamard mixing, and an octave graphic EQ in each line
   that sets its decay per octave (Jot's method, with a cascade graphic EQ after Välimäki and Liski, solved by damped
   least squares so that it holds at any attenuation). The lines add up to as many seconds as the decay lasts. That
   is several times what Schroeder's rule asks, and it is what makes the tail sound like a room: with less, the
   network's resonances stand apart and it rings, which the measurement shows (the spectrum of such a tail is two to
   four times as peaky as a room's). The early part lasts until twice the shortest line, so the network is under way
   when it takes over, and the two cross at equal power. Where the network is still building up, as in a long decay,
   the recording goes on under it, as loud as the network falls short, until 250 ms at most.
3. **Measure the reverb the same way and correct it.** Render it, measure it with the same code, and correct the
   decay targets, the width and the output tone by what is still off: the tone per third octave where a third octave
   holds enough of the tail to have a level of its own, per octave below that. A few passes.
4. **Do so for eight networks,** whose lines differ a little, and keep the one that comes closest to this IR. With
   that a fit takes 2 to 15 seconds, the most for a long IR.

## How close it comes

Everything is judged by numbers. Each fit is measured as it is made: the line under the chart gives its match in a
word and a number (click it for the five numbers below), and `reverbatim fit` prints the same (`--detail` for the
parts). `reverbatim check` prints all the numbers for an IR, band by band, and the tests hold them to limits.

| Match | In a word |
|---|---|
| up to 1 | as close as a second recording |
| up to 1.3 | very close |
| up to 1.8 | close |
| up to 2.5 | near |
| above | far off: mostly a reverb that is no room, such as an effect |

A tail is noise, so two recordings of the same room are never the same, and no reverb can be asked to come closer
than that. The **match** is in that unit: 1 is as close as a second recording of the room, 2 twice as far off. It is
measured another way than the passes of the fit measure (`fit/Match.h`), and put together from five numbers:

| | What it compares |
|---|---|
| **tone** | the level in every third octave, on each side, for every 10 dB of the decay |
| **hand-over** | the level per octave in the first 90 ms after the network takes over |
| **stereo** | the correlation of the two sides in every octave |
| **density** | how closely the echoes follow each other |
| **ringing** | whether single resonances stand out of the tail more than in the IR (0: no) |

The tests check this yardstick first: that it says 1 for a second take, and that it finds a decay that is too long,
a width that is wrong, a dip, holes and ringing. Then they hold the fits against it and against IRs whose answer is
known: the five rooms that come with Reverbatim at 1.1 or better on the whole (now 0.96); 28 concert venues, a chapel
of 4.6 s, 41 spaces from the OpenAIR library (churches, halls, caves, a tunnel, a minster, from 0.2 to 9 s) and 16
offices, lecture rooms and a hotel room, in `tests/rooms/`, at 1.25 or better for each of the four (now 1.08, 1.12,
1.09 and 1.16; `tools/test.sh`, and CI); for the synthetic halls and rooms, the decay within 5% in every octave (10%
for IRs made to be difficult), and the decay curves within 1 dB, or no further from the IR than a second recording
would be, where that is more.

## It improves itself

```
tools/improve.sh 60 ~/my-impulse-responses     # minutes, and folders of your own with WAV or AIFF files, if you like
```

This changes the constants the fitter goes by (`fit/Tuning.inc`), fits every IR again, and keeps what brings the fits
closer. The IRs are dealt into three groups. A change has to help the group it was found with and a second one, by
more than chance would. The third has no say on the way, and is the exam at the end: if those IRs did not come closer
as well, nothing is changed. Most runs end like that, as the constants are near their best; the large steps came from
what the measurement showed the network could not do. A longer early part does not count as better: it is always
closer, being the IR itself, but no control acts on it.

When it has found something, it makes the fits in `factory/` anew and runs the tests, and puts everything back if
one fails. It commits nothing. It always learns from the rooms in `factory/` and `tests/rooms/`; the more IRs
besides, and the more kinds of them, the better. Yours stay where they are.
