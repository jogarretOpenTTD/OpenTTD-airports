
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
- Found: arrivals queue for a very long time on the west end-arounds (north cargo row and south loop feed
  single one-way columns at x=2). Next: a second arrivals end-around in the east.
