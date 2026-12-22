# airports_fork.grf

Extra sprites for player-built airports in this fork, loaded at `SPR_MODAIRPORT_BASE`.

- Taxiway centre lines, hold-short bars and runway tyre marks are drawn by `make_airports_grf.py`.
- Terminal, jet bridge and control tower graphics come from **OpenGFX+ Airports as Objects** v0.3
  by zooks, based on OpenGFX+ Airports by the OpenGFX+ team. Licensed under the GNU GPL v2.

Rebuild with `python3 make_airports_grf.py <aao_sprites.pkl> src/table/palettes.h ../airports_fork.grf`,
where the pickle holds the decoded sprites of the Airports as Objects GRF.
