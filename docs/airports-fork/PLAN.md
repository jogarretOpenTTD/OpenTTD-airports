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
