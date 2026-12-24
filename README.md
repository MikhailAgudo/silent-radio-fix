# Silent Radio Fix 0.1 (log only)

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
| SILENT | Its quest is running but nothing has played for 60 seconds |
| RACING? | Skipping through tracks far too fast |
| FROZEN? | On the same track for 45 minutes |
| OFF | Switched off by the game or the story; left alone |
| TUNED | The station your Pip-Boy is set to |
| STILL ON | The same station 10 seconds later, to show whether its sound values moved |
| SHARED | Two or more running stations use the same frequency, which can break playback |

Under each scene, a `radio action` line gives its raw `soundID`, `soundDone` and `failTimer`.

Time spent paused does not count.

## Test the logic without the game

`g++ -std=c++20 tests/tracker_test.cpp -o tracker_test && ./tracker_test`

## License

GPL-3.0, because it links CommonLibF4. If you share the DLL, share this source with it.
