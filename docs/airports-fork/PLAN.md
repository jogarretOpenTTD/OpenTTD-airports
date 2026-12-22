# OpenTTD airports fork – plan

Personal fork of vanilla OpenTTD. Goal: airports built tile by tile like a railway,
with runways of any length, many gates, hangars, cargo stands and realistic taxiing.
Nothing from this fork is submitted to the official OpenTTD project.

## Decisions so far

- Base: vanilla OpenTTD (not JGR's Patch Pack).
- Player-built ("modular") airports live alongside the classic ready-made airports.
  A station has either a classic airport or a modular one, never both.
- Runways: length is whatever the player builds.
  - Each aircraft gets a minimum runway length from its size/speed.
  - Landing aircraft touch down near the threshold, brake, and leave at the first
    usable exit taxiway. Takeoff roll is as long as the aircraft needs, not the whole runway.
- Gates have a type from day one (passenger / cargo). Cargo stands come in a later version.
- Hangars are ordinary pieces; any number per airport. Behaviour (servicing, buying
  aircraft) comes after version 1.
- Graphics: version 1 uses the base-set airport sprites. Later, pieces can be skinned with
  objects from "OpenGFX+ Airports as Objects" (GPL v2, 27 single-tile objects, see notes below).
- Windows builds come from the "Airports fork - Windows build" GitHub Actions workflow.

## Version 1 steps

1. Buildable pieces: runway, taxiway, gate. Build/remove, drawing, save/load. No aircraft behaviour. (done)
2–4 were built together, because landing alone isn't playable (done, first pass):
   - Approach to a fix 8 tiles out on the extended centre line, hold if the runway is busy.
   - Touchdown at the threshold, brake, leave at the first runway tile at least the aircraft's
     "runway need" from the threshold that has a taxiway/gate beside it (else the far end).
   - Gate assignment (nearest free passenger gate), Dijkstra route over taxiways (runways cost 4,
     gates only as destination), one aircraft per tile, runways entered only when nobody uses them.
   - Takeoff from the runway end with the shortest taxi route; lift-off after the runway need.
   - Runway need = clamp(max speed km/h / 160, 2, 12) tiles; a runway must be need + 1 long.
     Aircraft with no long-enough runway circle over the airport.

Known gaps after the first pass: opposite-direction traffic on a single-lane taxiway can deadlock
(no segment reservation yet); aircraft must be bought at a classic airport (no modular hangars);
helicopters can't use modular airports.

Left out of version 1: hangar behaviour, helicopters, cargo stands, NewGRF skins.

## Technical notes

- Modular airport tiles are ordinary airport station tiles with bit 7 of m4 set.
  m4 bits 0..2 = piece kind, bit 3 = runway axis, bit 4 = gate type. See `src/modular_airport.h`.
  Their m5 (gfx) is APT_APRON so older code that inspects gfx sees a plain tile.
- `Airport::modular` marks a station's airport as player-built; `Airport::GetSpec()` then
  returns `AirportSpec::modular` (no depots, dummy FTA). `airport.type` is set to AT_SMALL
  only so code that bypasses GetSpec() gets a valid spec.
- Savegame version `ModularAirports` (370) adds `airport.modular`; `ModularAirportAircraft` (371)
  adds the `modular_*` aircraft fields.
- Runway crossings: m4 bit 5 on a runway tile means it belongs to runways along both axes.
- Headless testing: `openttd -v "null:ticks=N,render,shotevery=M" -s null -m null -g -G 1 -d misc=5`
  with `scripts/game_start.scr` using `dbg_airport_piece` and `dbg_air_test`; `[modapt]` lines log
  every phase change.
- Aircraft movement plan: keep `AircraftController()`'s physics (it steers towards one
  `AirportMovingData` target with flags such as Land/Brake/Takeoff) and feed it targets
  computed from the modular airport's tile graph instead of the fixed FTA tables.
- The classic code assumes every landing airport has a hangar (to find the ground height);
  modular airports must use a runway tile's height instead.

## OpenGFX+ Airports as Objects (v0.3, zooks, GPL v2)

27 objects, all 1×1, class label `AIOB`. Names are only "Airport Objects",
"Airport hangars", "Airport Runways", so mapping graphics to pieces is manual.
Contains terminals, jet bridges, towers, radar, helipads, hangars, runway tiles
(centre line / threshold), apron tiles; mostly in normal and snow variants.
No taxiway centre-line graphics.

## Version 2 (night of 2026-12-15)

- One flow direction per airport (`airport.modular_wind`, random N/E/S/W when built): all aircraft
  land and take off the same way. The longest runway is the arrival runway; other runways long
  enough for an aircraft are used for departures; with one runway it does both.
- Taxi routes are reserved before moving (`Aircraft::modular_path`), up to the point just before
  the route next enters a runway; entering a runway needs that runway to be free. A plane waiting
  on a runway steps off it if it can. This removed the head-on deadlocks.
- Runway need = clamp(speed/160, 2, 9) tiles (jumbo ~5, supersonic 9; runway must be need + 1).
  Takeoff roll = max(need, 30%..85% of the runway by heaviness = capacity); landing roll 20%..50%.
- Hangars (piece 4): any number; door faces a neighbouring taxiable piece when built. Aircraft can
  be bought there, are serviced there, and wait inside until a route out is reserved.
- Terminals (piece 5): Airports as Objects buildings; gates next to a terminal get a jet bridge.
- airports_fork.grf (media/baseset): taxiway centre lines, hold-short bars, runway tyre marks,
  terminal/jet bridge/tower sprites, loaded at SPR_MODAIRPORT_BASE.
- Savegame version 372 (`ModularAirportsV2`).

Ideas not done yet: player choice of arrival/departure runways, wind changes, cargo stands,
animated jet bridges/service vehicles, control tower piece (sprites are already in the GRF).

## Version 3 (2026-12-16) – towards an Atlanta-size hub

Long-term goal (Josh): build something like Atlanta Hartsfield – 5 parallel runways, long concourses,
150+ aircraft, queues of departures on the taxiways, people movers between concourses.

- Performance: per-tick traffic snapshot per airport (tile holders, flow direction, runway users,
  claimed gates) and cached taxi-distance fields per goal (invalidated by `modular_layout_version`).
  Waiting aircraft retry every few ticks, staggered. ~8 ms/tick with 120 aircraft on two hubs.
- Departure queues: aircraft follow the one ahead when it goes the same way (same goal, or driving on
  along our route) and nothing on the stretch comes the other way; queued aircraft stop only on clear
  taxiway (not next to a runway, gate or hangar door).
- Runway roles: parallel group of the longest runway; 1 runway: both; 2: longest arrivals; 3+: outer two
  arrivals, inner departures; other directions: departures.
- Landing clearance: in-trail behind an aircraft about to touch down or rolling out (not to the far
  end), only with a free exit; landed aircraft take reserved tiles from departures to clear the runway
  and may always step off onto free taxiway.
- Concourse piece (6): 16 roof-trim variants in airports_fork.grf; gates next to it get jet bridges.
- Perimeter fence: `airport.modular_fenced`, toggled with the Fence button. Savegame version 373.

Wishlist: ready-made terminal designs based on real airports; set runway roles by hand; built-in
people mover, then real passenger transfers between concourses; service vehicles; new hangar designs.

## v4: smoother running and cargo stands

- Watchdog for waiting aircraft (not saved; restarts after loading):
  - after 600 ticks of waiting, try another free gate, hangar or departure runway;
  - deadlock check: when aircraft wait for each other in a circle for 150 ticks, one drives through;
  - after 2,400 ticks while nothing at the airport moves, or 10,000 ticks regardless, drive through.
- "Is lost" news when an aircraft has no route at all to a gate, hangar or runway.
- Cargo stands: Cargo button (hotkey 0). Freighters and mail planes park at cargo stands, passenger
  planes at gates; when an airport has none of the right kind, either kind is used. No jet bridges.
- Test suite in `tools/airport_tests/` (seven scenarios) and a showcase-save builder.
- Measured on the big_hub scenario (20,000 ticks): v3 logic 40 landings / 44 take-offs, v4 50 / 66.
- Known rough edge: the busy west side of the showcase hub and the single-taxiway regional airport
  still knot up; the watchdog untangles them, so aircraft occasionally drive through each other.

## v5: one plane per runway, turnarounds, town passengers, wind shifts

- A runway takes one aircraft at a time: no landing until the one before has turned off and nobody
  is taking off.
- Turnaround at gates: about a day for small aircraft up to four days for the biggest (saved in
  `modular_hold` while parked; counts down during loading too).
- Player-built airports draw passengers (population / 300 a day) and mail (a quarter of that) from
  their town wherever the houses are; buses, trains and cargodist transfers add to that.
- Wind shifts about every 60 days; aircraft on final or rolling keep going, others switch ends.
- New hangar building from Fake Airport Objects (Quast65, GPL v2+). Credits in `CREDITS-airports.md`.

## v6: hubs, ready-made airports, service vehicles

- Hub mode (Hub button): click cycles a departure wave every 15, 30, 60 days, then off. Aircraft
  finishing their turnaround keep boarding at the gate until the wave (two days); one in six ignore
  the waves. Saved as `airport.modular_hub` (days, 0 = not a hub), savegame version 374.
- Ready-made airports (Ready-made button, dropdown): Atlanta-style hub (60 x 26, five parallel runways,
  seven concourses, international terminal, cargo apron, four hangars, tower; hub every 30 days, fenced)
  and a regional airport (28 x 5). Built from normal pieces by `CmdBuildAirportTemplate`.
- Terminal styles: control tower and cargo building (bits 5-6 of m4 on terminal pieces).
- Service vehicles (fuel truck, baggage train, catering) drive up to parked aircraft and leave before
  the turnaround ends; scenery only, drawn with the gate tile.
- Runway threshold stripes next to each runway end.
- Capacity work: brisk rollouts to the exit, landing clearance as the aircraft ahead turns off (with
  go-arounds on short final), holding aircraft head in as soon as the runway is free and first come is
  first served, takeoff and landing rolls capped at three times what an aircraft needs on very long runways.
- Fix: player-built airports counted as "short strip" small airports, so fast jets could crash while braking.

## v7: the busy-hub round

- Departures: each aircraft picks the departure runway entry with the shortest taxi plus queue, and may
  enter a departure runway at an intersection when enough runway is left for its full takeoff run.
- Arrivals: Atlanta-style runway roles with five or more parallel runways (second and third take off, the
  rest land); idle departure runways take arrivals; holding aircraft head in as soon as the runway frees
  up, in the order they started holding, each in its own holding slot; next aircraft may start final as
  the one ahead nears its exit (go-around if the runway isn't clear on short final).
- Taxiing: keep-right lanes on two-lane taxiways; crossing a runway is allowed behind an aircraft rolling
  away or ahead of one still far out on final.
- Line maintenance: at airports with a hangar, aircraft are serviced at the gate during their turnaround,
  instead of all queueing for the hangars.
- Pushback: a tug pushes aircraft back out of the gate. Cargo stands get cargo trains; freighters turn
  around 50% longer.
- Hub info in the airport window (gates, cargo stands, aircraft parked, next departure wave) and a
  floating "Departure wave: N flights" over the hub when a wave starts.
- Ready-made Los Angeles-style airport: two runway pairs around a horseshoe of terminals (75 gates).
- Ready-made airports clear and level a one-tile edge too, and refuse to start if the company can't move
  enough earth right now (terraform limit) instead of leaving half an airport.

## v8: true bank operation

- Hub departure waves start when about 85% of the passenger gates are taken (remote and cargo stands
  don't count), or at the hub's time limit (15, 30, 60 or 120 days, Hub button). About 1 in 6 aircraft
  ignore waves. The airport window shows gates taken and when the next wave is due. (Save version 375.)
- Hubs keep arrivals circling when no stand of the right kind is free.
- Gates by size: widebodies prefer gates at the main terminal, smaller jets the concourses; remote stands
  (with an apron bus) are used when the gates are full. The Atlanta-style layout has 14 remote stands.
- Aircraft park nose-in towards the building and push back with the tug; the jet bridge is shorter and
  extends to the aircraft while it is parked.
- Look: plain asphalt taxiways with lane centre lines only (no grid on wide areas), concrete only at the
  stands; fence only along the airport's outer edge; no trees can grow inside an airport.
- Runways: take-off rolls use the full rule again (heavy jets roll about 85% of the runway); planes waiting
  to cross a runway get a gap in the arrivals; landing order favours the plane closest to the runway.
- Demo: no supersonic aircraft; hub limit 120 days.
- Not done yet: the plane train along the concourses and the rail link into the airport station.
- Known limit: in the demo the hub lands about 9 aircraft per 1000 ticks, so waves still mostly go on the
  time limit with ~40–55% of the gates taken. Arrival-runway throughput is the next thing to improve.

## v9: hub throughput and nicer concourses

- Landing aircraft brake for the first usable exit (about the runway they need) and roll out faster;
  the Atlanta-style arrival runways have an exit every four tiles.
- Big hubs (five or more parallel runways): the outermost runways land, the inner ones take off, and
  departure runways no longer take landings (they lie between the arrival runways and the gates).
- Departures wait briefly for aircraft that are queuing to cross their runway.
- Hub banks: gates already assigned to aircraft taxiing in count as taken, and a wave starts at 80% (was 85%), so banks fill and leave on their own.
- Concourses redrawn: concrete ground floor, glass upper floor, white fascia with company stripe,
  roof with a skylight ridge and rooftop plant.
- Rail link: a station next to the airport joins it (with a big enough "station spread" setting; the
  Atlanta-style hub needs 64), so passengers change between trains and planes. The demo has a railway
  from the hub over the river into Cartborough. Test command: `dbg_rail_link x1 y1 x2 y2` (and `dbg_towns`).
- Plane train along the concourses: not drawn; the real one runs underground, so the rail link is
  the visible people mover for now.

## v10: one-way taxiways, LAX, landmarks

- One-way taxiways: a new "One-way" button; drag a straight line in the direction aircraft should go
  (white arrows). Routing never drives against them. Console: `dbg_airport_piece x1 y1 x2 y2 13`.
- Crossing a runway now costs a little extra in taxi routing, so end-around taxiways get used when they
  are not a long way round. The Atlanta-style layout has one-way end-arounds at both ends.
- Departures line up at the runway end or the first entries (where at least 60% of the runway lies
  ahead), not halfway down. Landing roll lengths are unchanged: longer rolls cost about a fifth of the
  hub's landings in testing (the experiment is saved in a git stash).
- Los Angeles-style layout redone after LAX: horseshoe open to the east with five piers on each arm,
  the international terminal with two long concourses at the west end, the midfield satellite concourse,
  remote stands, cargo and hangars at the east end, and the Theme Building and control tower inside the
  horseshoe (new landmark pieces). About 170 gates, 64 x 36.
- Main terminals redrawn as one long glass building with barrel skylights, joining up with concourses.
- Fixed: crash on the Hub button (callback not registered for network commands).

## v11: runway use, two Atlantas, departure board, fire station, de-icing

- Runway use: a "Runway use" button; click a runway to cycle automatic / landings only / takeoffs only / both
  (stored on the runway's tiles). Ready-made airports can set it too.
- Ready-made "Atlanta-style hub, no runway crossings": the inner runways land, the outer ones take off;
  one-way loops around the runway ends, one-way lane pairs along the terminals and between concourses.
  The original Atlanta layout stays (busier, with crossings).
- Departure metering: aircraft wait at the gate while too many are taxiing out (eight per departure runway);
  a departure wave releases aircraft even if they then wait for a slot.
- Departures choose between runways by the whole queue for each runway.
- Departure board in the airport window: the next flights out with destination and status, and how many
  aircraft are arriving.
- Fire station (button and in the ready-made airports): about every 45 days an arriving aircraft declares an
  emergency, lands first, and two fire trucks drive out to the runway exit and follow it to its gate.
- De-icing pads (button; in the Atlanta layouts): in sub-arctic games from November to March departing
  aircraft stop at a free pad for a day while trucks spray them.
- Test commands: `dbg_airport_piece ... 23` builds the no-crossings Atlanta; new test scenario
  `atlanta_no_crossings`.

## v12: taxiing together, departures from the end, LAX roads

- Taxiing aircraft reserve only six tiles ahead (more to get off a runway, or the whole stretch when someone
  comes the other way), so they follow each other closely instead of one at a time. In the demo the hub's
  landings went from about 170 to over 230 per 18000 ticks.
- Departures enter the runway only at its end (95% of it ahead). "Line up and wait": the next departure may
  roll onto the runway end while the one ahead is still rolling away, and starts its roll once that one lifts off.
- Atlanta-style layout: a taxiway along each takeoff runway for the departure line.
- LAX layout: the east end of the horseshoe is open for a road loop past both terminal arms, with bus stops at
  the kerb joined to the airport; hangars and fire station in the north-east corner, cargo in the south-east.
- Stations near a big player-built airport (within the station spread setting of its edge) may join it whatever
  the airport's size, so rail stations and bus stops work without raising the setting.
- Fire engines drawn as fire engines (cab, ladder, light bar, wheels); cargo stands marked in white; no
  "departure wave" pop-ups.

## v13: Atlanta landside and cargo, crossing streams, calmer markings, spacing

- Atlanta-style layout (62 x 32): main terminal at the west end where the west lanes were (concourse T's gates
  join it), with a road from the west edge and bus stops at the kerb; cargo areas moved out of the middle to
  beyond the outer north runway and beyond the outermost south runway, reached by the end-around loops (which
  now start/end there); the old cargo row became remote stands (21 in all).
- Crossing streams: after a departure rolls past, the next departure waits (up to 120 ticks) while a line of
  aircraft crosses behind it.
- Aircraft in a line keep a tile free behind the one ahead, and don't stop nose to tail with an aircraft
  standing just past their reserved stretch, so they no longer overlap.
- Taxiways running alongside a runway no longer show hold-short bars on every tile; only taxiways leading onto
  the runway do.
- `dbg_rail_link` joins a player-built airport within 3 tiles of its first end.
