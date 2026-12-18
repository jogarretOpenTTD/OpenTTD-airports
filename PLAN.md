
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
