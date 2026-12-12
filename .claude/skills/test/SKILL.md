---
name: test
description: Run Reverbatim's tests and the table of how close the fits come to their IRs, and say what changed since the last run. Use when asked to test, to check a change to the fit or the reverb, or how good the matching is.
argument-hint: "[plugin | match | each]"
---

# Testing Reverbatim

Arguments: `$ARGUMENTS`.

1. Run `tools/test.sh` from the repository root, in the background where it can take a while:
   - nothing given: `tools/test.sh` (the fit and the reverb, a minute or two, then the table)
   - `plugin`: `tools/test.sh plugin` (also the plugin itself, offline; needs `third_party/JUCE8` and builds JUCE the first time)
   - `match`: `tools/test.sh match`, the table only; `each`: `EACH=1 tools/test.sh match`, a line for every IR
   - The table covers `factory/` and `tests/rooms/` (28 concert venues, a chapel of 4.6 s), and fails when a folder of them comes out above 1.25 or a room is not fitted.
   - With `REVERBATIM_IRS` set in the environment (folders separated by `:`, WAV or AIFF), a second table covers those IRs, and fails nothing. If the user names a folder of IRs, pass it that way.
2. Report:
   - Every `FAIL` line, with its number, and what that check is about (a `FAIL` in the table names the folder of rooms). Read the check in `tests/roundtrip.cpp` or `plugin/test/main.cpp` before saying why it fails. Never loosen a limit to make a test pass: find what moved.
   - The table: the `= all` line and the groups. 1 is as close as a second recording of the room, so below about 1.1 nothing is to be heard. Compare with "the last time", which the script prints: say what moved by more than 0.02, and in which column (tone, hand-over, stereo, density, ringing).
   - A table that got worse while the tests pass is still worth saying first.
3. Leave the build folder (`build-test`) as it is: the next run compares with it.
