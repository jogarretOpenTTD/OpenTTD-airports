
## v14 — arrivals first

- When 6+ aircraft are circling for an airport, every runway the player left on automatic takes landings too, even at
  big hubs; departures wait on the ground. Showcase: peak circling 43 → 14 planes, 183 landings / 84 takeoffs per 18k ticks.
- Station window: operations over the last 30 days (landings, takeoffs, busiest day, average and longest time from
  approach to touchdown). Not saved; it rebuilds as the game runs.

## v15 — approach lights, tighter departure lines

- Runway ends: green/red threshold light bar. Approach lights (white barrettes, amber crossbar) run up to 3 tiles
  out over open ground and the airport's own taxiways; the sequenced flasher runs towards the runway while an
  aircraft is on final. GRF now 106 sprites.
- Aircraft lined up for the same runway wait a tile apart centre to centre (no free tile between); elsewhere the
  one-tile gap stays, because closing it everywhere caused more jams.
- Classic Atlanta (now 62 x 34): grass strips between the outer runways and the cargo taxiways, with one link
  each, so arrivals turn off towards the terminals instead of crawling round the cargo loops; the taxiways
  between each runway pair run one way each side of the middle (no head-on meetings).
- Taking turns at merges: aircraft let in one that has waited much longer for the same tile.
- Squeezing past (watchdog) reserves only a few tiles, not its whole route.
- Waiting aircraft turn to face along the taxiway.
- Showcase: squeezes 98 -> 28 per 18k ticks, hub landings 208, takeoffs 304 (all airports).

## v16 — no overlaps, real taxiway markings

- Stuck aircraft first look for a free way round (or pull over beside, out of the other's way) instead of
  squeezing through; at hubs squeezing waits twice as long. Aircraft don't stop wingtip to wingtip beside one
  waiting on the next lane. Showcase per 18k ticks: squeezes 28 -> 5, close pairs 7 -> 2, hub landings 201,
  takeoffs 288.
- Taxiway markings after Atlanta: bends are one smooth curve, junctions get curved fillets, stands get lead-in
  lines, and dark shoulders where the pavement meets grass. GRF now 114 sprites.
- Tried and dropped: one-way alleys between concourses (cost ~20% throughput).

## v17 — holding ramps, big hangars, landside road

- Holding ramp: new taxiway style (Holding button; stored as one-way + de-icing bits together). A departure that
  is only waiting (wave or metering) gives up its gate when an arrival has none, waits on a free holding ramp and
  leaves when metering allows.
- Big hangars: a hangar area at least 2 x 2 is one building with a door every other tile on the taxiway side; the
  rest are HangarBody landmarks. Widebodies prefer big hangars, small aircraft single ones.
- Heavy checks: servicing stays at the gate; every 8th gate service the aircraft visits a hangar instead.
- One-way arrows show only while the airport toolbar is open.
- Cargo buildings redrawn as warehouses (ribbed sheds with roll-up doors, roof-lights).
- Classic Atlanta: road loop to the international terminal kerb (bus stops), remote stands along it, tower and
  fire station on the airside edge, de-icing pads south; maintenance base (big hangar 8 x 2, holding ramps) by the
  north cargo area. A south base was tried and dropped: its traffic jammed the arrivals' end-around.
- Console: dbg_airport_map x1 y1 x2 y2 prints a letter map.
- Showcase per 18k ticks: hub landings 193, takeoffs 296, squeezes 8, close pairs 2, peak circling 14.

## v18 — no standoffs, real big hangars, size grouping

- Classic Atlanta: connectors across the runway pairs are one way towards the terminals (north pair south,
  south pair north); the far-east north connector runs north for the cargo area and maintenance base. New
  template op AIRPORT_TEMPLATE_DIR_OP sets a single tile's one-way direction.
- Big hangars: clicking a wall or back opens the depot window of the nearest door; tile info says hangar. A door
  rolls up with a tail showing while an aircraft is inside (sprites 163-194; GRF now 195 sprites).
- Gates: light pull (4 tiles per neighbour) towards parking beside aircraft of the same size; terminal (widebody)
  gates draw two jet bridges.
- No-crossings Atlanta: remote stands, holding ramps, de-icing, tower, fire station on the airside edge; road loop
  with bus stop to the international terminal; cargo and an 8 x 2 big hangar on the south side.
- Los Angeles: 3 x 5 big hangar (doors every other tile) with holding ramps beside it.
- Single-tile bus stops in templates take the axis of the road they sit in.
- Showcase per 18k ticks: hub landings 188, takeoffs 259, squeezes 0, close pairs 0, peak circling 24.

## v19 — widebody jet bridges

- Any gate with a widebody parked shows two jet bridges from the building to its front and second doors, angled
  along the side of the aircraft facing the viewer (sprites 195-206: pulled in, half out, docked x 4 directions;
  GRF now 207 sprites). Other aircraft keep the single bridge.
- Classic Atlanta: the main terminal is one tile wide with a lane in front of concourse T, so concourse T's west
  gates (boxed in before) can be reached.

## v20 — bug fixes from play-testing

- Classic Atlanta's north maintenance base and the east half of the north cargo row could not be reached (only
  left): the north cargo row is now one way west, with one-way links up from the runway at x 30 and at the east
  end (where the far-east connector comes up). Planes built in those hangars no longer report the airport lost.
- Holding ramps beside the cargo taxiways (north x 26-30, south x 53-57); field-side ramps were tried and jammed the
  north crossing. Arrivals with no free gate can wait on a holding ramp.
- Freighters: turnaround x4 + 2 days (they linger at the stands); not held for the passenger departure banks.
- Hangar doors roll up while an aircraft goes in or out, not only while one is inside.
- No loading percentages over aircraft at player-built airports.
- Showcase: 21 mail planes (was 6); stale 108 118 targets fixed.
- Console: dbg_airport_route x1 y1 x2 y2 prints a taxi route.
- Tried and dropped: runway tile cost 8 (stalled crossings), one-way exit links on the south pair (more jams).
- Showcase per 18k ticks: hub landings 217, takeoffs 285, squeezes 20, close pairs 14.

## v21 — freight hub, fair runway, closer lines

- Cargo buildings: one joined freight hub (merged by neighbours, company band, roof units, docks on both sides);
  the landside strip is a truck yard with trailers, some with big-rig cabs (sprites 209-336; GRF now 337 sprites).
  Classic Atlanta: longer buildings (north x 8-30, south x 36-58) and remote cargo stands (north x 32-50 row 1,
  south x 20-36 row 32).
- Takeoff: first come, first served onto a runway (modular_ready_tick), so nobody cuts in front of the aircraft
  waiting at the end; skipped for an aircraft that waits on us, or after 300 ticks.
- Departure lines for the same runway may queue beside the runway and past stands (no gaps where those are).
- Holding ramps: departures leave after at most 3 days; freighter turnaround x3 + 1 day.
- Fire engines face the way they drive (sprites 207-208). Service vehicles arrive sooner, leave later, and stay
  while the aircraft is still loading.
- Merge courtesy stops after 2 x MODULAR_MERGE_TURN of own waiting (was a gridlock source).
- Note: runs are chaotic; the same build gives very different jam counts with a different start (-G 21 vs 22).
  Judge changes over at least two starts.

## v22 — airline areas, smoother ground handling

- Airline areas: new "Airline" toolbar button. Pick one of your aircraft groups (an airline), drag over gates: that
  group's aircraft prefer those gates; other aircraft keep away from them while they have other gates; aircraft
  of a group with an area prefer it over open gates. Up to three areas per airport (gate m4 bits 5-6; station
  airport.modular_area_group[3], saveload version ModularAirportsAirlineAreas). Markings (red, light blue, purple)
  show on the gates while building; the station window lists the areas.
- Pushback: aircraft back straight out (also at remote stands, by the way they stand), wait if someone is
  right behind, unless that one waits for them.
- No line-up-and-wait: an aircraft enters the runway only when it can roll at once.
- Wind no longer shifts (MODULAR_WIND_CHANGES = false): each shift sent everyone to the other runway ends.
- Fire trucks redraw the screen around them (smooth movement). Single jet bridges plain grey, not company colour.
- Classic Atlanta: a second northbound crossing (x 35) to the north cargo area.
- Never squeeze out of a hangar (a long wait inside made aircraft drive out through others and pile up).
- Delta demo (WAS, not in the repo): groups Delta / Southwest / Other US airlines / International (+ Delta
  widebodies), FedEx, UPS, Cargo international; areas: Other US = concourse C, Southwest = D, International = F
  and the international terminal.

## v23 — OpenTTD 16.0, municipal airports, big-city airport

- Rebased on the OpenTTD 16.0 release (was the development code of 14 Dec 2026). The fork's savegame versions
  are renumbered after 16.0's last one, so v22 saves don't load; v23 builds load any vanilla save up to 16.0.
- Gates are let go first come, first served (Aircraft::modular_gate_ready): with long lines to the runways the
  departure metering held aircraft at their gates, and whoever the game checked first got each freed slot, so
  some aircraft (Southwest, freighters) never left. Nobody waits at a gate more than 3 days for metering.
  ModularAircraftHoldsAtGate(v, query) no longer changes anything when windows ask.
- Jet bridges reach only as far as the aircraft's door: shorter for regional jets, a little longer for
  narrowbodies (sprites 338-341; GRF now 342 sprites), two bridges for widebodies as before.
- Fire trucks move a pixel at a time, finish the step they are on before re-routing (no turning back),
  and follow at taxiing pace a tile or two behind instead of dashing and stopping.
- Municipal airports: MakeModularAirportMunicipal(st) hands a player-built airport to no company (like an
  oil rig). Every company may fly there, buy aircraft in its hangars and service them there (vehicle_cmd,
  order_cmd, FindNearestHangar, depot and build windows); a shared hangar lists only your own aircraft.
  Grey fences and buildings.
- Ready-made "big-city airport" (Midfield, 46 x 16): land on the north runway, take off from the south one, two
  concourses (72 gates) from a main terminal at the west end, 18 remote stands, cargo, hangar, holding ramps,
  tower, fire station. Any ready-made airport can be built turned a quarter (AIRPORT_TEMPLATE_TRANSPOSED,
  also in the toolbar menu), for runways the other way, and mirrored (AIRPORT_TEMPLATE_MIRRORED, east and west
  swapped). Test scenarios "midfield" and "mirrored".
- USA scenario (built from Josh's map with local tools, not in the repo): the player's and AI infrastructure
  removed, 73 municipal airports named after the real ones, runways the real way (on that map east is -x and
  north is -y, so E-W runways run along x): hubs ATL (Atlanta, mirrored so the main terminal is at the west end),
  LAX (Los Angeles, mirrored), ORD (no crossings), DFW (no crossings, turned), DEN (Los Angeles, turned);
  big-city airports for JFK, EWR and 20 more; regional airports for the rest.

## v24 — real airport layouts, airline hangars, longer turnarounds

- Turnarounds: 2-6 days at a gate (was 1-4), freighters three times that plus 2 days (was plus 1). The 3-day cap
  on waiting at the gate for room on the taxiways is gone: once delays passed 3 days it let everyone out at once,
  which filled the taxiways and locked the arrivals in. Delta demo after the start-up wave: ~115 at gates, ~10
  taxiing in, ~30 waiting to take off.
- Airline hangars at municipal airports: a company may build its own hangars (and taxiways to them) next to or
  on a municipal airport (they join it, owned by the company, in its colours) and take down only its own pieces.
  Aircraft are bought only in a company's own hangars; the airport's own hangars are for maintenance only.
  Aircraft use their own airline's or the airport's hangars, never another airline's.
- Aircraft that find every gate busy step off the runway towards the middle of the airport (not onto the lane
  beyond an inner runway, from where there was no way back without crossing the landing runway).
- Twelve ready-made airports after the real ones, generated by tools/airport_tests/real_airports.py (which also
  prints them as text): Memphis (FedEx World Hub), Louisville (UPS Worldport), Indianapolis (FedEx), Chicago
  O'Hare, Dallas/Fort Worth, Denver, New York JFK, San Francisco, Seattle-Tacoma, Las Vegas, Orlando, Charlotte.
  All tested with 40 airliners and 10 freighters: no lost or stuck aircraft. ORD, DFW, DEN and CLT run departure
  waves. Test scenarios memphis, denver, san_francisco. dbg_airport_piece 100 + template (+32 turned, +64 mirrored).
- The toolbar's ready-made menu lists every airport as designed, turned a quarter, and mirrored.
- USA scenario: the real layouts at their cities, each turned and mirrored to face the real way; JFK on land won
  from the bay south-east of New York, Newark to the west; median airport 22 tiles from its city.

## v25 — tidy takeoff lines, hangar waiting ramps, Atlanta closer to the real one, airlines demo

- Takeoff lines stay single file: an aircraft waiting behind one bound for the same runway is just queueing, so it no
  longer counts as stuck and never detours or squeezes past into the next lane (which bunched lines up side by side,
  facing every way). Delta demo: squeezes 61 -> ~40 over the same stretch, no overlaps.
- Fire trucks: the screen is wiped around a truck when it gets home and disappears (a red bit used to stay behind),
  and a wider area round it as it moves.
- Freighters spend 25% less time at their stands.
- Waiting for the hangar: an aircraft going in for a heavy check first parks on a free holding ramp within a few
  tiles of the hangar for 1-3 days, then rolls in (hold states 5-7). Ramps next to hangars are kept for this if the
  airport has others. Heavy checks every 5th visit, and the (unsaved) count starts somewhere different for each
  aircraft after loading, so some go from the start.
- Atlanta: the south cargo complex now lies between the south runway pair and the fifth runway, as at the real
  airport; the fifth runway is for takeoffs (departures reach it down the east end-around, freighters push straight
  onto its taxiway; arrivals from two runways merging into the west end-around locked each other in). North of the
  airfield cargo to the west and a longer maintenance base (12 tiles, 6 doors) to the east, its holding ramps at the
  east end, just before the doors on the one-way taxiway.
- Saves: a municipal airport may have tiles owned by airlines (their hangars), which the savegame check rejected.
- USA demos (built with local tools): WAS 0.2 (57415332) instead of 0.1 in both; the error pause from add-ons missing
  where they were built is cleared. "Airlines Demo": seven airline companies with no AI - Delta (ATL, JFK, MSP, DTW,
  SLC, LAX), American (DFW, CLT, MIA, PHL), United (ORD, DEN, SFO, IAH, EWR), Southwest (LAS, DEN, PHX, BWI),
  Alaska (SEA), FedEx (MEM, IND), UPS (SDF) - each with its own hangars at its hubs and 9-25 aircraft in its WAS
  livery on hub-and-spoke routes (105 in all).

## v26 — going round, holding ramps that work, cargo by airline, longer maintenance

- Going round: an aircraft held up behind one standing still (not the one ahead in a line for the same runway, not
  one that waits for it, and only after both have stood a moment) takes a free parallel lane past it and rejoins its
  route just beyond, up to six tiles on and four extra tiles of driving.
- Takeoff lines keep the mouth of every runway crossing clear, so aircraft crossing to and from the gates get through.
- Holding ramps were never built by any ready-made airport: building a holding ramp over taxiway counted as "already
  built". Fixed; every real-layout airport now has its ramps. Aircraft wait on one only if it is close (12 taxi tiles)
  and on their side of the runways: with the ramps finally there, departures drove across two runways to wait and back
  again, and Atlanta's gates emptied.
- Taxiway markings: strips up to four lanes wide show a centre line on every lane; only wider aprons stay plain.
- Cargo by airline: freighters in a group (FedEx, UPS, ...) prefer stands beside their own group's aircraft and keep
  away from another group's; ungrouped freighters go anywhere.
- Maintenance: 4-7.5 days parked by the hangar, then 2 days inside for the heavy check (hold state 8).
- Cargo buildings draw a truck yard only where a road comes up behind them; otherwise they are all warehouse
  (sprites 342-405).
- Atlanta: an eight-stand parking apron before the maintenance hangar; holding ramps on the aprons at both ends of
  the south cargo complex.
- Crash fix: the per-tick traffic snapshot is rebuilt when a vehicle was deleted during the tick.

## v27 — Atlanta's flow, much longer maintenance, faster with a thousand aircraft

- Atlanta is laid out for traffic landing and taking off towards the west: the template now sets the airport's wind to
  match (turned and mirrored copies too). With the wind the other way the departures queued at the west end, right
  where landed aircraft came off the end-around, and the two blocked each other. The lanes between each runway pair
  run one way west all along, to the west end-around; the north east end-around is gone (it fed arrivals into the
  departure queue); the south cargo apron taxiway runs east, to the fifth runway's threshold. Delta demo after ~300
  days: 115 at gates (113 in v26), 10 aircraft stopped on the taxiways (23).
  Tried and dropped: no mid-field runway crossings (every arrival round the end-around: 76 at gates), and none at the
  east end only (94).
- Maintenance: 12-19 days parked by the hangar, then 5 days inside. A heavy check only where the aircraft may use a
  hangar (its airline's or the airport's); one already sent where there is none goes on with its orders.
- Speed with ~1400 aircraft: runway roles cached per airport (were worked out for every aircraft choosing a runway),
  route lengths read from the cached distance tables instead of planning each route, and the count of aircraft
  queuing for each runway entry made once a tick per airport. About 2.5x faster in that game.
- USA demo (local tools): ~1400 aircraft in 13 airlines - Delta, American, United, Southwest, Alaska, FedEx, UPS, and
  overseas British Airways, Lufthansa (Europe), Japan Airlines, Korean Air (Asia), Emirates (Middle East), LATAM
  (South America) - from big airports in the corners: London Heathrow, Tokyo Haneda, Dubai, Sao Paulo. Each airline
  takes over the airport's maintenance base at its main hubs and has two hangars at its other hubs.

## v28 — longer landings, Atlanta's maintenance apron by the hangar's west end, FedEx in one place

- Landing roll: about a fifth of the runway for small jets, over a third for heavies (never less than twice the
  runway the aircraft needs), instead of braking for the first exit. Costs arrival rate: Delta demo ~45-55 circling at
  busy times (was ~16). Tried: a third to a half of the runway (worse), letting the next arrival start final when the
  one ahead had rolled 8 tiles (go-arounds and close pairs).
- Runway exits never onto a one-way lane running alongside the runway.
- Atlanta: maintenance apron (9 ramps) west of the hangar where cargo stands were; a one-way lane east along the
  north runway from the link at x 35 to the hangar doors, so aircraft park, then come round and roll in. The old
  ramps at the east end are gone. Service ramps within 14 tiles of a hangar (was 8), chosen by distance to it.
- Holding ramps draw as parking boxes: no lines between ramps or from lanes into them.
- Freighters of a group go towards the nearest stand their airline already uses at the airport, wherever it is.
- Fire trucks follow an aircraft at a steady distance (speed eases with the gap) instead of stopping at every tile.
- Delta demo (local tools): no rail line; delivered about 200 days in.

## v29 — two-lane end-arounds, gate boards

- Atlanta: a second, outer lane on each west end-around; the inner one feeds the lane beside the runway's taxiway, the
  outer one the lane on the gate side. Delta demo (300+ days): landings 218 -> 232, circling 54 -> 43, a few more
  taxiing in. Without the mid-field crossings (all arrivals round the two lanes) only ~15 circle but ~50 queue on
  the ground; the limit is the takeoff rate, so the crossings stay.
- Gate board: clicking a gate or cargo stand opens a small board (one per gate): flight number (airline code from
  the livery, group or company), aircraft type, destination (next station in its orders) or origin for arrivals,
  and status: boarding / loading, leaves with the next departure bank, delayed N days waiting for room on the
  taxiways, landed, taxiing in, free. Click it for the aircraft. Refreshes every second.
- Null video driver with 'render': OPENTTD_NULL_SCREEN_DUMP=<file> writes the drawn screen (windows and all) at
  exit, for checking windows in headless runs.

## v30 — departures roll sooner, airport departures and arrivals board

- A departure may start its takeoff roll once the one ahead on the same runway is 10 tiles down it (it no longer waits
  for it to lift off and climb away). Delta demo, ~300 days: 83 aircraft at gates (65), 31 circling (43), landings
  232 -> 252, takeoffs 271 -> 278, 2 close pairs (13).
  Tried and dropped: "line up and wait" on the runway behind a rolling departure, alone or with the above - aircraft
  standing on the runway kept the crossings and landings out (29 at gates, 69 circling, 71 close pairs).
- Departures and arrivals board: clicking a terminal or concourse building of a player-built airport opens the
  airport's screens: ten departures (at the gates, longest there first, then a few taxiing out: flight, to, gate,
  boarding / loading / next bank / ready / delayed Nd) and ten arrivals (final approach, a few holding or approaching,
  a few landed with their gate, then the nearest en route). Click a flight for the aircraft. The station window is
  still a click on any other airport tile away.

## v31 — apron buses and stair trucks at remote stands

- Stair trucks: at a remote passenger stand (no building beside it) a yellow stair truck stands at the aircraft's
  front door on its left, facing the fuselage; it drives up after the aircraft parks and backs away just before it
  leaves. Drawn with the gate, like the other service vehicles. Replaces the old bus that appeared beside the stand.
- Apron buses (scenery, not real vehicles): when a passenger aircraft parks at a remote stand, a bus comes out of
  the nearest terminal or concourse door and drives airside along the back edge of the stand rows (the apron
  service road behind the aircraft noses) to a bay beside the aircraft, waits while passengers get off, goes back in
  at the door, and comes again for boarding (service progress 0-110 and 150-246). They never use a public road; they
  use a taxiway only where there is no other way (at ATL, the one tile at the terminal corner). They keep to a lane
  by the edge of the apron, cut corners on the diagonal, slow for turns, ease in and out of stops and queue behind
  each other. They are drawn with the game's own Foster MkII Superbus sprites, recoloured white. Not saved: they
  come back after loading a game.
- Sprite 414-421 stair truck in the 8 directions (406-413, a home-made bus, are no longer used).
- Null video driver with 'render': OPENTTD_NULL_FRAMES=<prefix>,<every>,<from> writes screen frames, for checking
  motion in headless runs.

## v32 — departures keep their runway

- A departure keeps the runway (and entry) it was given until it takes off. The stuck-watchdog used to send queued
  aircraft to another runway (about 800 switches in 24000 ticks at ATL), which had them turn round and cut across
  other lines. Now only a wind change, or there being no way at all to the runway, changes it.
- To keep the lines even without switching, the first choice weighs the aircraft already queuing more heavily
  (MODULAR_QUEUE_PENALTY 12 -> 30). Measured on the Delta save over 24000 ticks against v30: no runway switches
  (798 before), takeoffs 277 (278), landings 248 (252), aircraft circling near ATL 16-22 (13-22). A plain lock with
  the old weighting left 24-37 circling, and locking only near the runway kept ~500 switches and did worse.

## v33 — baggage trains at every gate

- Every parked aircraft gets a baggage train (a yellow tug and three carts with bags under a blue canopy; freighters
  get cargo containers on dollies): it comes out of the terminal (or cargo building) beside the aircraft, parks by
  the hold while bags come off, goes back in, and comes again for loading. At gates on a building it stays on its
  stand: out alongside the aircraft on the side facing the viewer, back round behind the tail. At remote stands it
  drives airside from the nearest door like the buses. Carts follow the tug's track. Scenery only, not saved.
- They replace the old static baggage/cargo train sprite next to the aircraft.
- What is drawn on a tile is now listed once per tick (drawing had listed every bus and cart for every tile drawn).
- Sprites 422-429 tug, 430-437 baggage cart, 438-445 container dolly, 8 directions each.

## v34 — cargo apron life

- Cargo shuttles: a tug with four or five dollies (containers, netted pallets, now and then an empty one) comes out
  of a warehouse door, drives along the row of empty cargo stands in the lane by the building, and goes in at
  another door in the same row. About one for every ten warehouse doors, three at most, one to a row of stands (several
  nose to tail looked like a wall of dollies). They keep off taxiways and away from parked aircraft.
- Freighters at a warehouse: a main-deck loader at the stand on the side facing the viewer, lifting containers up to
  the door and lowering again; the cargo train beside it is shorter (two dollies). Cargo trains arrive with empty
  dollies to unload and leave loaded, and the other way round for loading.
- Parked cargo: about a third of the empty cargo stands at a warehouse have a short group of two or three dollies
  on the apron side, clear of the lane; which ones changes now and then. (A first try with two full rows on every
  stand was far too busy.)
- Containers drawn darker with an orange stripe so they show on the white stand markings.
- Sprites 446-453 pallet dolly, 454-461 empty dolly, 462-485 main-deck loader at three lift heights.

## v35 — arrivals keep off the departure lines; runway lock taken out again

- The ATL jams (aircraft piling up at the midfield crossing of the north departure runway, some sitting there for
  10000 ticks): arrivals crossing the departure runway turned along the taxiway right beside it - the departure
  line - and crawled along with the queue at the takeoff rate, so the crossing behind them filled up. On the way to
  a gate or hangar, driving along a two-way taxiway right beside a runway now costs extra in the route planner
  (MODULAR_DEPARTURE_LINE_COST), so arrivals cross it to the next lane. Departures (goal: a runway) are unaffected.
- The v32 runway lock is out again. On the Delta save over 12000 ticks (from day 200): lock + this fix 19 aircraft
  squeezing past a deadlock, 22 close pairs; no lock + this fix none and 1, with landings 100 (97) and takeoffs 81
  (81). Locking only near the runway, or letting a long wait break the lock, did not help (9 squeezes each, ~155
  switches). Runway switches are back (~290 in 12000 ticks).
- Baggage and cargo trains redraw where their carts were, too: moving carts left smears behind.

## v36 — ATL north end, maintenance mostly the hub airline's, slower loader

- ATL north end: cargo stands along the whole front of the north cargo buildings (x 8-30; the holding pads in front
  of the building are gone), and the maintenance apron runs from x 32 right up to the hangar (x 45; the four cargo
  stands out there had no building). Freighters waiting for a stand use the apron too.
- At a hub, aircraft of other airlines than the hub's main one (the top-level group with most aircraft heading there,
  worked out daily) take a heavy check there only about one time in four, so the maintenance apron is mostly the
  hub airline's (about 80% Delta on the Delta save).
- Main-deck loader: each lift step lasts 100 ticks (was 24, which looked frantic on fast forward), and its tile is
  redrawn only when the lift moves.
- Delta save (local fleet script, not committed): passenger aircraft cut by a quarter (155 -> 114: Delta 96 -> 68,
  Delta Connection 12 -> 9, Southwest 15 -> 11, United and American 2 each fewer; international unchanged) and every
  freighter doubled (23 -> 46).
