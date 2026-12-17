# Airport tests

Headless checks for player-built airports. Each scenario builds a layout with the debug console
commands (`dbg_airport_piece`, `dbg_air_test`), runs the game without a window, and checks that
aircraft keep landing and taking off in every 5,000-tick window, that nothing crashes, and that
setup didn't fail.

    tools/airport_tests/run_tests.py <path to openttd> [scenario ...] [--log-dir DIR]

| Scenario | What it checks |
| --- | --- |
| small_crossing | Single gate pair, crossing runway |
| single_runway_queue | 16 planes, 4 gates: departure queues |
| dead_end_gates | Gates on a one-lane stub: arrivals meet departures head-on |
| own_hangar | Planes bought in a player-built hangar, two player-built airports |
| cargo | Mail planes must park at cargo stands, passenger planes at gates |
| no_gate | An airport without gates: aircraft are reported lost, no crash |
| hub_waves | A hub: most pushbacks must happen in departure waves |
| ready_made | The ready-made Atlanta-style hub with three ready-made regional airports |
| big_hub | Three-runway hub plus a regional airport, 36 planes |

`make_showcase.sh <openttd> <out.sav> [ticks]` builds the showcase save from `showcase.scr`.

Debug output: `-d misc=5` logs phase changes (`[modapt] t <tick> aircraft ...`), watchdog actions and
lost aircraft; `-d misc=6` adds why each waiting aircraft waits.
