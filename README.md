# Silent Radio Fix 0.3.2

An F4SE plugin for Fallout 4 1.11.240 that finds every scene-based radio station,
vanilla or modded, and restarts the one you are tuned to when it is stuck.
To only watch and log, set `Mode=log` in the INI.

## Needs

- Fallout 4 1.11.240
- F4SE 0.7.9
- Address Library for F4SE Plugins (1.11.240 or All In One)

## Build

Push to `main` or open a pull request. GitHub Actions runs the logic tests, builds the DLL and attaches it to the run as `SilentRadioFix`.

## Install

Install the downloaded zip with your mod manager, or copy its `F4SE` folder into `Fallout 4\Data`.
Start the game through F4SE.

## Settings

`Data\F4SE\Plugins\SilentRadioFix.ini`, read when the game starts.

| Setting | Meaning |
| --- | --- |
| `Mode` | `fix` restarts the station you are tuned to when it is stuck, and is the default. `log` only watches. |
| `MaxAttempts` | How often one station may be restarted before it is left alone until the next load |
| `Ignore` | Quest names of stations that are never restarted |
| `AlwaysOn` | Quest names of stations that are started again even if their broadcast has ended |

A station that is stuck partway through its broadcast is always repaired. One whose broadcast has ended is
left alone unless it is in `AlwaysOn`, or was heard earlier and is built from repeating scenes, because the
story may have finished with it.

A repair starts only while you are tuned to the station. It sends `StopScene` and then `StartScene`,
the same commands you can type in the console. Nothing is stored in the save by the plugin itself.

## Log

`Documents\My Games\Fallout4\F4SE\SilentRadioFix.log` (older sessions are kept as `.1.log` to `.3.log`)

| Word | Meaning |
| --- | --- |
| ALIVE | Playing normally |
| STUCK | You are tuned in and it is marked as playing, but nothing has run or moved for about 12 seconds, or 30 if it has played since you tuned in |
| SILENT | It was heard earlier or you are tuned in, but nothing has been active for 60 seconds. After tuning in, the game gets about 12 seconds to start it first |
| IDLE | Nothing is active and it has not been heard since the save loaded; it may be waiting for its cue |
| RACING? | Skipping through tracks far too fast while you are tuned in |
| FROZEN? | On the same track for 45 minutes while you are tuned in |
| OFF | Switched off by the game or the story; left alone |
| TUNED | The station your Pip-Boy is set to |
| STILL ON | The same station 10 seconds later, to show whether its sound values moved |
| NOW | What the tuned station is doing, logged whenever it changes |
| LEFT | You tuned away or switched the radio off, and how long the plugin had watched that station |
| REPAIR, REPAIRED | A restart was started, failed or worked |
| COMMAND | The exact command sent to the game |
| GONE | The game removed these scenes, usually because the story shut the station down. They are not read any more |
| MOVED | The game built these scenes again. They are still watched |
| SHARED | Two or more running stations use the same frequency, which can break playback |

Stations nobody is tuned to skip and stall in ways that are normal for them, so only going quiet, starting and
being switched on or off is logged for those.

Under each active scene, a `radio action` line gives the `soundID`, `soundDone` and `failTimer` for the current phase.
`status` is 0 for stopped, 1 for running and 2 for complete. `raw` is the whole byte it was read from.

Time spent paused does not count, and that includes time with the Pip-Boy open.

## Test the logic without the game

```bash
for name in tracker policy settings; do g++ -std=c++20 "tests/${name}_test.cpp" -o "${name}_test"; done
./tracker_test && ./policy_test && ./settings_test mod/F4SE/Plugins/SilentRadioFix.ini
```

## License

GPL-3.0, because it links CommonLibF4. If you share the DLL, share this source with it.
