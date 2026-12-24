# Silent Radio Fix 0.1.1 (log only)

An F4SE plugin for Fallout 4 1.11.240 that finds every scene-based radio station,
vanilla or modded, and logs which ones have gone silent.
This version only watches. It never starts, stops or changes a station.

## Needs

- Fallout 4 1.11.240
- F4SE 0.7.9
- Address Library for F4SE Plugins (1.11.240 or All In One)

## Build

Push to `main` or open a pull request. GitHub Actions runs the logic tests, builds the DLL and attaches it to the run as `SilentRadioFix`.

## Install

Install the downloaded zip with your mod manager, or copy its `F4SE` folder into `Fallout 4\Data`.
Start the game through F4SE.

## Log

`Documents\My Games\Fallout4\F4SE\SilentRadioFix.log` (older sessions are kept as `.1.log` to `.3.log`)

| Word | Meaning |
| --- | --- |
| ALIVE | Playing normally |
| STUCK | You are tuned in and it is marked as playing, but nothing has run or moved for about 8 seconds |
| SILENT | It was heard earlier or you are tuned in, but nothing has been active for 60 seconds |
| IDLE | Nothing is active and it has not been heard since the save loaded; it may be waiting for its cue |
| RACING? | Skipping through tracks far too fast; this seems normal when nobody is listening |
| FROZEN? | On the same track for 45 minutes |
| OFF | Switched off by the game or the story; left alone |
| TUNED | The station your Pip-Boy is set to |
| STILL ON | The same station 10 seconds later, to show whether its sound values moved |
| NOW | What the tuned station is doing, logged whenever it changes |
| LEFT | You tuned away or switched the radio off, and how long the plugin had watched that station |
| SHARED | Two or more running stations use the same frequency, which can break playback |

Under each active scene, a `radio action` line gives the raw `soundID`, `soundDone` and `failTimer` for the current phase.

Time spent paused does not count, and that includes time with the Pip-Boy open.

## Test the logic without the game

`g++ -std=c++20 tests/tracker_test.cpp -o tracker_test && ./tracker_test`

## License

GPL-3.0, because it links CommonLibF4. If you share the DLL, share this source with it.
