/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file modular_airport.cpp Player-built (modular) airports: drawing of pieces. */

#include "stdafx.h"
#include "modular_airport.h"
#include "landscape.h"
#include "viewport_func.h"
#include "station_base.h"
#include "table/sprites.h"
#include "timer/timer_game_tick.h"
#include "tile_map.h"
#include <map>

#include "safeguards.h"

/**
 * Is the neighbour of \a tile in direction \a dir a runway piece with axis \a axis of the same airport?
 * @param tile Tile to look from.
 * @param dir Direction to look in.
 * @param axis Axis the runway must have.
 * @return \c true iff it continues the runway.
 */
static bool HasRunwayNeighbour(TileIndex tile, DiagDirection dir, Axis axis)
{
	return IsRunwayAlong(TileAddByDiagDir(tile, dir), GetStationIndex(tile), axis);
}

/**
 * Find the runway along \a axis through \a tile.
 * @param tile A runway tile.
 * @param axis The axis of the runway (a crossing tile belongs to two runways).
 * @return The runway, if \a tile is a runway tile along that axis.
 */
std::optional<ModularRunway> FindModularRunwayAt(TileIndex tile, Axis axis)
{
	if (!IsValidTile(tile) || !IsModularAirportTile(tile)) return std::nullopt;
	StationID sid = GetStationIndex(tile);
	if (!IsRunwayAlong(tile, sid, axis)) return std::nullopt;

	TileIndexDiff delta = TileOffsByAxis(axis);
	TileIndex start = tile;
	while (IsRunwayAlong(start - delta, sid, axis) && DistanceManhattan(start - delta, start) == 1) start -= delta;
	uint length = 1;
	while (IsRunwayAlong(start + static_cast<int>(length) * delta, sid, axis) && DistanceManhattan(start + static_cast<int>(length) * delta, start) == length) length++;
	return ModularRunway{start, axis, length};
}

/**
 * Find all runways of a modular airport. Runways of a single tile are ignored.
 * @param st The station.
 * @return The runways.
 */
std::vector<ModularRunway> FindModularRunways(const Station *st)
{
	std::vector<ModularRunway> result;
	if (st->airport.IsEmpty() || !st->airport.modular) return result;

	for (TileIndex t : st->airport) {
		if (!IsModularAirportTileOf(t, st->index) || GetAirportPiece(t) != AirportPiece::Runway) continue;
		for (Axis axis : {Axis::X, Axis::Y}) {
			if (!IsRunwayAlong(t, st->index, axis)) continue;
			/* Only count each runway from its start tile. */
			TileIndex prev = t - TileOffsByAxis(axis);
			if (IsRunwayAlong(prev, st->index, axis) && DistanceManhattan(prev, t) == 1) continue;
			std::optional<ModularRunway> rwy = FindModularRunwayAt(t, axis);
			if (rwy.has_value() && rwy->length >= 2) result.push_back(*rwy);
		}
	}
	return result;
}

/**
 * Rebuild the list of hangar tiles of a modular airport from the map.
 * @param st The station.
 */
void UpdateModularAirportHangars(Station *st)
{
	st->airport.modular_hangars.clear();
	st->airport.modular_layout_version++;
	if (st->airport.IsEmpty() || !st->airport.modular) return;
	for (TileIndex t : st->airport) {
		if (IsModularAirportTileOf(t, st->index) && GetAirportPiece(t) == AirportPiece::Hangar) st->airport.modular_hangars.push_back(t);
	}
}

/**
 * Choose the ground sprite of a modular airport piece.
 * @param tile The tile.
 * @return Sprite to draw.
 */
static SpriteID GetModularAirportGroundSprite(TileIndex tile)
{
	switch (GetAirportPiece(tile)) {
		case AirportPiece::Runway: {
			/* A crossing shows the runway along X running through. */
			Axis axis = IsRunwayCrossing(tile) ? Axis::X : GetRunwayAxis(tile);
			DiagDirection fwd = AxisToDiagDir(axis);
			bool is_end = !HasRunwayNeighbour(tile, fwd, axis) || !HasRunwayNeighbour(tile, ReverseDiagDir(fwd), axis);
			if (axis == Axis::X) return is_end ? SPR_AIRPORT_RUNWAY_END : SPR_AIRPORT_RUNWAY_EXIT_B;
			return is_end ? SPR_NSRUNWAY_END : SPR_NSRUNWAY1;
		}

		case AirportPiece::Taxiway:
			/* Plain asphalt like the runways; the concrete apron pattern is only for the stands. */
			return SPR_MODAIRPORT_ASPHALT;

		case AirportPiece::Gate:
			return SPR_AIRPORT_AIRCRAFT_STAND;

		case AirportPiece::Hangar:
		case AirportPiece::Terminal:
		case AirportPiece::Concourse:
			return SPR_AIRPORT_APRON;

		default:
			return SPR_AIRPORT_APRON;
	}
}

bool _modular_show_build_markings = false; ///< Show markings only builders need, like one-way arrows: while the airport toolbar is open.

/** Approach lighting runs this many tiles out from each runway end, over open ground. */
static constexpr uint MODULAR_APPROACH_LIGHT_TILES = 3;
static std::map<uint32_t, uint64_t> _modular_active_approaches; ///< Threshold tile * 4 + landing direction -> last tick an aircraft was on final. Not saved.

/**
 * Note that an aircraft is on final to a runway: the sequenced flashers run, so redraw the approach lights.
 * @param threshold The runway end it lands at.
 * @param dir Direction of the landing, along the runway.
 */
void MarkModularApproachActive(TileIndex threshold, DiagDirection dir)
{
	_modular_active_approaches[threshold.base() * 4 + to_underlying(dir)] = TimerGameTick::counter;
	if (TimerGameTick::counter % 4 != 0) return;
	TileIndexDiff back = TileOffsByDiagDir(ReverseDiagDir(dir));
	TileIndex t = threshold;
	for (uint k = 0; k < MODULAR_APPROACH_LIGHT_TILES; k++) {
		if (DistanceManhattan(t, t + back) != 1 || !IsValidTile(t + back)) break;
		t += back;
		MarkTileDirtyByTile(t);
	}
}

/**
 * Is an aircraft on final to this runway end?
 * @param threshold The runway end.
 * @param dir Direction of the landing.
 * @return Whether the approach lights should flash.
 */
bool IsModularApproachActive(TileIndex threshold, DiagDirection dir)
{
	auto it = _modular_active_approaches.find(threshold.base() * 4 + to_underlying(dir));
	return it != _modular_active_approaches.end() && it->second <= TimerGameTick::counter && it->second + 8 >= TimerGameTick::counter;
}

/**
 * Draw approach lights on open ground in line with a runway end of a player-built airport, with the
 * sequenced flashers running towards the runway while an aircraft is on final.
 * @param ti Open ground tile being drawn.
 */
void DrawModularApproachLights(const TileInfo *ti)
{
	if (ti->tileh != SLOPE_FLAT) return;
	for (DiagDirection d : EnumRange(DiagDirection::End)) {
		TileIndexDiff step = TileOffsByDiagDir(d);
		TileIndex t = ti->tile;
		for (uint k = 1; k <= MODULAR_APPROACH_LIGHT_TILES; k++) {
			TileIndex n = t + step;
			if (!IsValidTile(n) || DistanceManhattan(t, n) != 1) break;
			t = n;
			/* Lights run on across open ground and over the airport's own taxiways beyond the end. */
			if (IsTileType(t, TileType::Clear)) continue;
			if (IsModularAirportTile(t) && GetAirportPiece(t) == AirportPiece::Taxiway) continue;
			Axis axis = DiagDirToAxis(d);
			if (!IsModularAirportTile(t) || GetAirportPiece(t) != AirportPiece::Runway || IsRunwayCrossing(t) || GetRunwayAxis(t) != axis) break;
			std::optional<ModularRunway> rwy = FindModularRunwayAt(t, axis);
			if (!rwy.has_value() || rwy->length < 4) break;
			DrawGroundSprite(SPR_MODAIRPORT_APPROACH_LIGHTS + to_underlying(axis), PAL_NONE);
			if (IsModularApproachActive(t, d)) {
				/* The flash runs from the outermost light towards the runway, then pauses a beat. */
				uint lit = MODULAR_APPROACH_LIGHT_TILES - static_cast<uint>((TimerGameTick::counter / 4) % (MODULAR_APPROACH_LIGHT_TILES + 1));
				if (lit == k) DrawGroundSprite(SPR_MODAIRPORT_FLASHER, PAL_NONE);
			}
			return;
		}
	}
}

/**
 * Draw a modular airport piece.
 * @param ti Tile to draw.
 */
void DrawModularAirportTile(TileInfo *ti)
{
	if (ti->tileh != SLOPE_FLAT) DrawFoundation(ti, Foundation::Leveled);

	TileIndex tile = ti->tile;
	StationID sid = GetStationIndex(tile);
	DrawGroundSprite(GetModularAirportGroundSprite(tile), PAL_NONE);

	switch (GetAirportPiece(tile)) {
		case AirportPiece::Runway: {
			/* Tyre marks in the touchdown zones: the first few tiles from each end. */
			if (IsRunwayCrossing(tile)) break;
			Axis axis = GetRunwayAxis(tile);
			std::optional<ModularRunway> rwy = FindModularRunwayAt(tile, axis);
			if (!rwy.has_value() || rwy->length < 4) break;
			uint pos = (axis == Axis::X) ? TileX(tile) - TileX(rwy->start) : TileY(tile) - TileY(rwy->start);
			uint from_end = std::min(pos, rwy->length - 1 - pos);
			/* Threshold stripes ("piano keys") next to each end, tyre marks just past them. */
			if (from_end == 1) DrawGroundSprite(SPR_MODAIRPORT_THRESHOLD + to_underlying(axis), PAL_NONE);
			/* Threshold lights along the outer edge of each end. */
			if (from_end == 0) {
				DiagDirection out = (pos == 0) ? ReverseDiagDir(AxisToDiagDir(axis)) : AxisToDiagDir(axis);
				DrawGroundSprite(SPR_MODAIRPORT_THRESHOLD_LIGHTS + to_underlying(out), PAL_NONE);
			}
			if (from_end >= 2 && from_end <= 4) DrawGroundSprite(SPR_MODAIRPORT_TYRE_MARKS + to_underlying(axis), PAL_NONE);
			break;
		}

		case AirportPiece::Taxiway: {
			DrawModularApproachLights(ti);
			if (IsOneWayTaxiway(tile) && _modular_show_build_markings) DrawGroundSprite(SPR_MODAIRPORT_ONE_WAY + to_underlying(GetOneWayDirection(tile)), PAL_NONE);
			if (IsDeicingPad(tile)) DrawGroundSprite(SPR_MODAIRPORT_DEICING_PAD, PAL_NONE);
			if (IsHoldingPad(tile)) DrawGroundSprite(SPR_MODAIRPORT_HOLDING_PAD, PAL_NONE);
			/* Shoulders where the pavement ends. */
			for (DiagDirection dir : EnumRange(DiagDirection::End)) {
				TileIndex n = TileAddByDiagDir(tile, dir);
				if (!IsValidTile(n) || !IsModularAirportTileOf(n, sid)) DrawGroundSprite(SPR_MODAIRPORT_SHOULDER + to_underlying(dir), PAL_NONE);
			}
			/* Centre lines towards every neighbour aircraft can reach, and hold-short bars before runways. A bend is
			 * drawn as one smooth curve; at junctions the lines run straight through with curved fillets for the
			 * turns, like real taxiway markings. */
			uint8_t lines = 0;
			uint8_t taxi = 0; // Lines that lead to other taxiway, not to a runway, gate or hangar.
			for (DiagDirection dir : EnumRange(DiagDirection::End)) {
				TileIndex n = TileAddByDiagDir(tile, dir);
				if (!IsModularAirportTileOf(n, sid)) continue;
				AirportPiece p = GetAirportPiece(n);
				if (!IsTaxiablePiece(p)) continue;
				if (p == AirportPiece::Hangar && ReverseDiagDir(GetAirportPieceDirection(n)) != dir) continue;
				/* Holding ramps are parking boxes, not lanes: no lines between them or from a lane into them, only
				 * the one line from a ramp out to the taxiway it is reached from. */
				if (p == AirportPiece::Taxiway && IsHoldingPad(n)) continue;
				/* Keep the markings calm on wide aprons: no line between two taxiway tiles deep inside an area of
				 * taxiway at least five tiles wide. Strips up to four lanes wide get a centre line on every lane, so the
				 * lanes aircraft pass each other on show. */
				if (p == AirportPiece::Taxiway) {
					auto is_taxi = [sid](TileIndex t) { return IsValidTile(t) && IsModularAirportTileOf(t, sid) && GetAirportPiece(t) == AirportPiece::Taxiway; };
					DiagDirection l = ChangeDiagDir(dir, DiagDirDiff::Left90);
					DiagDirection r = ChangeDiagDir(dir, DiagDirDiff::Right90);
					auto wide = [&](TileIndex t) {
						TileIndex a = TileAddByDiagDir(t, l), b = TileAddByDiagDir(t, r);
						return is_taxi(a) && is_taxi(b) && is_taxi(TileAddByDiagDir(a, l)) && is_taxi(TileAddByDiagDir(b, r));
					};
					if (wide(tile) && wide(n)) continue;
				}
				if (p == AirportPiece::Runway) {
					/* A taxiway running alongside a runway gets no markings towards it: only a taxiway that leads onto
					 * the runway (a connector, or the last tile of a parallel taxiway at a runway end) shows the centre
					 * line turning onto it and the hold-short bars. */
					auto is_taxi = [sid](TileIndex t) { return IsValidTile(t) && IsModularAirportTileOf(t, sid) && IsTaxiablePiece(GetAirportPiece(t)) && GetAirportPiece(t) != AirportPiece::Runway; };
					auto is_rwy = [sid](TileIndex t) { return IsValidTile(t) && IsModularAirportTileOf(t, sid) && GetAirportPiece(t) == AirportPiece::Runway; };
					DiagDirection l = ChangeDiagDir(dir, DiagDirDiff::Left90);
					DiagDirection r = ChangeDiagDir(dir, DiagDirDiff::Right90);
					bool alongside = is_taxi(TileAddByDiagDir(tile, l)) && is_taxi(TileAddByDiagDir(tile, r)) &&
							is_rwy(TileAddByDiagDir(n, l)) && is_rwy(TileAddByDiagDir(n, r));
					if (alongside) continue;
				}
				SetBit(lines, to_underlying(dir));
				if (p == AirportPiece::Taxiway) SetBit(taxi, to_underlying(dir));
				if (p == AirportPiece::Runway) DrawGroundSprite(SPR_MODAIRPORT_HOLDSHORT + to_underlying(dir), PAL_NONE);
			}
			{
				auto has = [lines](uint d) { return HasBit(lines, d % 4); };
				bool bend = CountBits(lines) == 2 && !(has(0) && has(2)) && !(has(1) && has(3));
				if (!bend) {
					for (uint d = 0; d < 4; d++) {
						if (has(d)) DrawGroundSprite(SPR_MODAIRPORT_TAXILINE + d, PAL_NONE);
					}
				}
				for (uint d = 0; d < 4; d++) {
					/* Fillets only between taxiways; a bend may lead into a stand or onto a runway. */
					bool pair = has(d) && has(d + 1) && (bend || (HasBit(taxi, d) && HasBit(taxi, (d + 1) % 4)));
					if (pair) DrawGroundSprite(SPR_MODAIRPORT_TAXICURVE + d, PAL_NONE);
				}
			}
			break;
		}

		case AirportPiece::Gate:
			/* Cargo stands get their own markings. */
			if (GetGateType(tile) == GateType::Cargo) DrawGroundSprite(SPR_MODAIRPORT_CARGO_STAND, PAL_NONE);
			/* While building, show which airline area a gate belongs to. */
			if (_modular_show_build_markings && GetGateArea(tile) != 0) {
				static const PaletteID area_colours[] = {PALETTE_TO_RED, PALETTE_TO_LIGHT_BLUE, PALETTE_TO_PURPLE};
				DrawGroundSprite(SPR_MODAIRPORT_AIRLINE_AREA | (1U << PALETTE_MODIFIER_COLOUR), area_colours[GetGateArea(tile) - 1]);
			}
			break;

		default:
			break;
	}
}

/**
 * The steps to build a ready-made airport. Built from the same pieces as by hand, so it stays editable.
 * @param t Which airport.
 * @param[out] width Width of its footprint, in tiles (X).
 * @param[out] height Height of its footprint, in tiles (Y).
 * @return The rectangles of pieces to build, in order.
 */
std::vector<AirportTemplateOp> GetAirportTemplate(AirportTemplate t, uint &width, uint &height)
{
	const uint8_t RWY = to_underlying(AirportPiece::Runway);
	const uint8_t TWY = to_underlying(AirportPiece::Taxiway);
	const uint8_t ONE_WAY = TWY | (to_underlying(AIRPORT_PIECE_ONE_WAY_STYLE) << AIRPORT_PIECE_STYLE_SHIFT); // Driven from (x1, y1) towards (x2, y2).
	const uint8_t GATE = to_underlying(AirportPiece::Gate);
	const uint8_t HGR = to_underlying(AirportPiece::Hangar);
	const uint8_t TERM = to_underlying(AirportPiece::Terminal);
	const uint8_t CONC = to_underlying(AirportPiece::Concourse);
	const uint8_t CARGO_STAND = GATE | AIRPORT_PIECE_CARGO_FLAG;
	const uint8_t TOWER = TERM | (to_underlying(TerminalStyle::Tower) << AIRPORT_PIECE_STYLE_SHIFT);
	const uint8_t CARGO_BLDG = TERM | (to_underlying(TerminalStyle::CargoBuilding) << AIRPORT_PIECE_STYLE_SHIFT);
	const uint8_t DEICE = TWY | (to_underlying(AIRPORT_PIECE_DEICING_STYLE) << AIRPORT_PIECE_STYLE_SHIFT);
	const uint8_t HOLDPAD = TWY | (to_underlying(AIRPORT_PIECE_HOLDING_STYLE) << AIRPORT_PIECE_STYLE_SHIFT);
	const uint8_t FIRE = TERM | (to_underlying(TerminalStyle::Landmark) << AIRPORT_PIECE_STYLE_SHIFT) | (to_underlying(AirportLandmark::FireStation) << AIRPORT_PIECE_LANDMARK_SHIFT);

	std::vector<AirportTemplateOp> ops;
	switch (t) {
		case AirportTemplate::AtlantaStyle: {
			/* Inspired by Atlanta: two runway pairs north and south of a field of parallel concourses, a fifth
			 * runway further south beyond the south cargo complex; about a third of the real gates, so it fits a
			 * normal map. */
			width = 62;
			height = 35;
			const size_t first_op = ops.size();
			const uint8_t L = 1, R = 58;
			const uint8_t connectors[] = {1, 9, 17, 25, 33, 41, 49, 58};
			/* Built from north to south, so every piece joins what is already there. */
			auto row = [&](uint8_t y, uint8_t piece) { ops.push_back({L, y, R, y, piece}); };
			/* Connectors across the runways are one way, towards the terminals, so aircraft crossing never meet
			 * nose to nose; a couple run the other way for the cargo area and the maintenance base. */
			std::vector<AirportTemplateOp> flow;
			const uint8_t SOUTH = AIRPORT_TEMPLATE_DIR_OP | to_underlying(DiagDirection::SE), NORTH = AIRPORT_TEMPLATE_DIR_OP | to_underlying(DiagDirection::NW);
			auto links = [&](uint8_t y) {
				bool north_pair = y < 8;
				for (uint8_t x : connectors) {
					ops.push_back({x, y, x, y, TWY});
					bool against = north_pair && (x == 58 || x == 33); // These two run north: to the cargo area and the hangars.
					flow.push_back({x, y, x, y, (north_pair != against) ? SOUTH : NORTH});
				}
			};
			/* The arrival runways get an exit every four tiles, so landing aircraft clear them quickly. */
			const uint8_t extra_exits[] = {5, 13, 21, 29, 37, 45, 53};
			auto exits = [&](uint8_t y) {
				for (uint8_t x : extra_exits) {
					ops.push_back({x, y, x, y, TWY});
					flow.push_back({x, y, x, y, y < 8 ? SOUTH : NORTH});
				}
			};
			/* North pair: arrivals on the outer runway, departures on the inner one. */
			row(0, RWY); links(1); exits(1);
			/* Between the north runways: one way west, out to the west end-around. Traffic lands and takes off
			 * towards the west (the template sets the wind), so the departures queue at the east end and the
			 * landed aircraft come round the west end, away from them. */
			ops.push_back({R, 2, L, 2, ONE_WAY});
			links(3);
			/* Departure lines: a taxiway right along each takeoff runway, where aircraft queue for the runway end
			 * without blocking the lanes to and from the gates. */
			row(4, RWY); row(5, TWY); row(6, TWY); row(7, TWY);
			/* Concourses T and A to E, two taxi lanes between each. */
			ops.push_back({1, 8, 2, 13, TWY});
			for (uint8_t k = 0; k < 7; k++) {
				uint8_t c = 4 + 5 * k;
				ops.push_back({c, 8, c, 13, CONC});
				ops.push_back({static_cast<uint8_t>(c - 1), 8, static_cast<uint8_t>(c - 1), 13, GATE});
				ops.push_back({static_cast<uint8_t>(c + 1), 8, static_cast<uint8_t>(c + 1), 13, GATE});
				ops.push_back({static_cast<uint8_t>(c + 2), 8, static_cast<uint8_t>(c + 3), 13, TWY});
			}
			/* International terminal (F). */
			ops.push_back({39, 8, 40, 13, TERM});
			ops.push_back({38, 8, 38, 13, GATE});
			/* East of the international terminal the field is kept clear for its road (added below); the fire
			 * station and the tower stand on the airside edge, de-icing pads on the other. */
			ops.push_back({58, 8, 58, 8, FIRE});
			ops.push_back({56, 8, 56, 8, TOWER});
			/* South side: two lanes, then the south pair and a fifth runway. */
			row(14, TWY); row(15, TWY);
			ops.push_back({48, 13, 56, 13, DEICE});
			row(16, TWY); row(17, RWY); links(18);
			/* Between the south runways, like the north: one way west, to the west end-around. */
			ops.push_back({R, 19, L, 19, ONE_WAY});
			links(20);
			auto plain_links = [&](uint8_t y) { for (uint8_t x : connectors) ops.push_back({x, y, x, y, TWY}); };
			row(21, RWY); plain_links(22); row(23, TWY);
			/* The south cargo complex, between the south pair and the fifth runway as at Atlanta: cargo buildings
			 * with stands on both sides, joined to the taxiways either side at both ends; holding ramps at the
			 * east end where freighters wait for a stand. */
			/* Aprons at both ends: taxiways round the edge, and holding ramps in the middle, two rows reached from
			 * the taxiways either side, where freighters wait for a stand and other aircraft for a gate or their
			 * departure slot. */
			for (uint8_t x1 : {1, 49}) {
				uint8_t x2 = x1 == 1 ? 9 : 58;
				uint8_t p1 = x1 == 1 ? 2 : 51, p2 = x1 == 1 ? 8 : 56;
				ops.push_back({x1, 24, x2, 24, TWY});
				ops.push_back({x1, 25, static_cast<uint8_t>(p1 - 1), 26, TWY});
				ops.push_back({static_cast<uint8_t>(p2 + 1), 25, x2, 26, TWY});
				ops.push_back({x1, 27, x2, 27, TWY});
				ops.push_back({p1, 25, p2, 26, HOLDPAD});
			}
			ops.push_back({10, 24, 48, 24, CARGO_STAND});
			ops.push_back({10, 25, 48, 26, CARGO_BLDG});
			ops.push_back({10, 27, 48, 27, CARGO_STAND});
			row(28, TWY); plain_links(29);
			row(30, RWY);
			/* One-way end-around taxiways past the ends of the departure runways, like Atlanta's: aircraft that
			 * landed on an outer runway reach the terminals without crossing a runway, and traffic never meets
			 * head-on. North: the west end leads from the arrival side (row 2) down to the terminal lanes (row 6),
			 * clear of the departures queuing at the east end. South: landed aircraft go west along row 23 and up
			 * the west end-around; the east end-around takes departures down to the fifth runway, whose
			 * threshold is at its east end. */
			ops.push_back({0, 2, 0, 6, ONE_WAY});
			ops.push_back({59, 15, 59, 27, ONE_WAY}); // Ends beside the cargo apron, which leads on to the fifth runway.
			ops.push_back({58, 23, 1, 23, ONE_WAY});
			ops.push_back({1, 28, 58, 28, ONE_WAY}); // Towards the fifth runway's threshold at the east end.
			ops.push_back({0, 23, 0, 15, ONE_WAY});
			/* Land on the south runway of the pair; the fifth runway, beyond the cargo complex, is for takeoffs:
			 * departures reach it down the east end-around without crossing anything, and the freighters at the
			 * south cargo stands push back straight onto its taxiway. Arrivals from two runways merging into the
			 * west end-around locked each other in. */
			ops.push_back({1, 21, 1, 21, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Landing))});
			ops.push_back({1, 30, 1, 30, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Takeoff))});
			ops.insert(ops.end(), flow.begin(), flow.end());
			/* Everything above is laid out with the runways from row 0; move it to make room for the cargo areas
			 * north and south of the runways and the landside road on the west. */
			for (size_t i = first_op; i < ops.size(); i++) {
				ops[i].x1 += 2; ops[i].x2 += 2;
				ops[i].y1 += 4; ops[i].y2 += 4;
			}
			/* North cargo area, beyond the outer north runway with a strip of grass between, like Atlanta's: a
			 * taxiway along it, stands and cargo buildings, and the maintenance base (below). Two one-way links up
			 * from the runway: one east of the stands, for freighters that landed, and one at the east end, where
			 * aircraft for the hangars cross over from the far-east connector. The cargo taxiway runs one way west,
			 * past the hangars and the stands, to the west end-around. */
			ops.push_back({60, 2, 3, 2, ONE_WAY});
			ops.push_back({30, 3, 30, 3, TWY});
			ops.push_back({60, 3, 60, 3, TWY});
			ops.push_back({30, 3, 30, 3, static_cast<uint8_t>(AIRPORT_TEMPLATE_DIR_OP | to_underlying(DiagDirection::NW))});
			ops.push_back({60, 3, 60, 3, static_cast<uint8_t>(AIRPORT_TEMPLATE_DIR_OP | to_underlying(DiagDirection::NW))});
			/* A lane back east along the north side of the runway, from the maintenance apron to the hangar doors:
			 * aircraft park on the apron west of the hangar, step down at x 35 and come round to roll in. It
			 * starts at the link up from the terminals, so arrivals that turn off north further west keep to the
			 * cargo taxiway. */
			ops.push_back({35, 3, 58, 3, ONE_WAY});
			ops.push_back({12, 1, 24, 1, CARGO_STAND});
			ops.push_back({8, 0, 30, 0, CARGO_BLDG});
			ops.push_back({2, 2, 2, 6, ONE_WAY});
			/* Second lanes on the west end-arounds, outside the first: arrivals coming round the runway ends no
			 * longer file down one lane, and each lane feeds a different lane of the taxiway beyond. */
			const uint8_t TO_EAST = AIRPORT_TEMPLATE_DIR_OP | to_underlying(DiagDirection::SW);
			ops.push_back({1, 6, 1, 11, ONE_WAY});
			ops.push_back({2, 11, 2, 11, TWY});
			ops.push_back({2, 11, 2, 11, TO_EAST});
			ops.push_back({1, 27, 1, 18, ONE_WAY});
			ops.push_back({2, 18, 2, 18, TWY});
			ops.push_back({2, 18, 2, 18, TO_EAST});
			/* Landside at the west end, like Atlanta's domestic terminal: the main terminal building where the
			 * west lanes were (concourse T's gates join it), with the road from outside and bus stops at the kerb. */
			ops.push_back({3, 12, 3, 17, TERM});
			ops.push_back({4, 12, 4, 17, TWY}); // A lane in front of concourse T's west gates.
			ops.push_back({0, 15, 2, 15, AIRPORT_TEMPLATE_ROAD_OP});
			ops.push_back({2, 12, 2, 17, AIRPORT_TEMPLATE_ROAD_OP});
			ops.push_back({2, 13, 2, 14, AIRPORT_TEMPLATE_BUS_OP});
			/* International terminal landside: a road in from the east end that loops past the kerb and back out. */
			ops.push_back({61, 13, 43, 13, AIRPORT_TEMPLATE_ROAD_OP});
			ops.push_back({43, 13, 43, 16, AIRPORT_TEMPLATE_ROAD_OP});
			ops.push_back({43, 16, 61, 16, AIRPORT_TEMPLATE_ROAD_OP});
			ops.push_back({43, 14, 43, 15, AIRPORT_TEMPLATE_BUS_OP});
			/* Remote stands along the airside of that road, used when the gates are full; buses serve them. */
			ops.push_back({44, 12, 55, 12, GATE});
			ops.push_back({44, 17, 51, 17, GATE});
			/* Maintenance base out by the north cargo area, like Delta TechOps: a long hangar, a door every other
			 * tile, and holding ramps at its east end, where aircraft coming along the one-way taxiway wait for their
			 * turn inside. Mixing the base into the
			 * west end sent all its traffic down the arrivals' end-around. */
			ops.push_back({46, 0, 57, 1, HGR});
			/* The maintenance apron, west of the hangar like Delta's at Atlanta: aircraft due a heavy check park here
			 * for a couple of weeks, then take the lane round to the hangar doors. */
			ops.push_back({36, 1, 44, 1, HOLDPAD});
			ops.push_back({32, 1, 35, 1, CARGO_STAND});
			/* Holding ramps beside the cargo taxiway, just before the stands, where freighters wait for a stand. */
			ops.push_back({26, 1, 30, 1, HOLDPAD});
			break;
		}

		case AirportTemplate::AtlantaNoCrossings: {
			/* Inspired by Atlanta: two runway pairs north and south of a field of parallel concourses, a fifth
			 * runway further south; about a third of the real gates, so it fits a normal map.
			 * The inner runways, next to the terminals, are for landing: landed aircraft turn off straight
			 * towards the gates and never cross a runway. The outer runways are for takeoffs; departing aircraft
			 * reach them on one-way taxiways around the ends of the landing runways. */
			width = 60;
			height = 26;
			const uint8_t L = 1, R = 58;
			const uint8_t connectors[] = {1, 9, 17, 25, 33, 41, 49, 58};
			/* Built from north to south, so every piece joins what is already there. */
			auto row = [&](uint8_t y, uint8_t piece) { ops.push_back({L, y, R, y, piece}); };
			auto links = [&](uint8_t y) { for (uint8_t x : connectors) ops.push_back({x, y, x, y, TWY}); };
			/* The landing runways get an exit every four tiles, so landing aircraft clear them quickly. */
			const uint8_t extra_exits[] = {5, 13, 21, 29, 37, 45, 53};
			auto exits = [&](uint8_t y) { for (uint8_t x : extra_exits) ops.push_back({x, y, x, y, TWY}); };
			auto role = [&](uint8_t y, RunwayRole r) { ops.push_back({L, y, L, y, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(r))}); };
			/* North pair: takeoffs on the outer runway, landings on the inner one, which only has exits towards
			 * the terminals. */
			row(0, RWY); links(1); row(2, TWY);
			row(4, RWY); links(5); exits(5); row(6, TWY); row(7, TWY);
			/* Concourses T and A to E, two taxi lanes between each. */
			ops.push_back({1, 8, 2, 13, TWY});
			for (uint8_t k = 0; k < 7; k++) {
				uint8_t c = 4 + 5 * k;
				ops.push_back({c, 8, c, 13, CONC});
				ops.push_back({static_cast<uint8_t>(c - 1), 8, static_cast<uint8_t>(c - 1), 13, GATE});
				ops.push_back({static_cast<uint8_t>(c + 1), 8, static_cast<uint8_t>(c + 1), 13, GATE});
				ops.push_back({static_cast<uint8_t>(c + 2), 8, static_cast<uint8_t>(c + 3), 13, TWY});
			}
			/* International terminal (F). */
			ops.push_back({39, 8, 40, 13, TERM});
			ops.push_back({38, 8, 38, 13, GATE});
			/* East of the international terminal: on the airside edge remote stands, holding ramps, de-icing pads,
			 * the tower and the fire station; then a road loop to the terminal kerb; on the south side the cargo
			 * buildings and stands and a big hangar. */
			ops.push_back({42, 8, 47, 8, GATE});
			ops.push_back({48, 8, 51, 8, HOLDPAD});
			ops.push_back({52, 8, 55, 8, DEICE});
			ops.push_back({56, 8, 56, 8, TOWER});
			ops.push_back({58, 8, 58, 8, FIRE});
			/* South side: two lanes, then the landing runway, and two takeoff runways further south. */
			row(14, TWY); row(15, TWY);
			ops.push_back({42, 13, 48, 13, CARGO_STAND});
			ops.push_back({42, 12, 48, 12, CARGO_BLDG});
			ops.push_back({50, 12, 57, 13, HGR});
			ops.push_back({59, 9, 41, 9, AIRPORT_TEMPLATE_ROAD_OP});
			ops.push_back({41, 9, 41, 11, AIRPORT_TEMPLATE_ROAD_OP});
			ops.push_back({41, 11, 59, 11, AIRPORT_TEMPLATE_ROAD_OP});
			ops.push_back({41, 10, 41, 10, AIRPORT_TEMPLATE_BUS_OP});
			links(16); exits(16); row(17, RWY); row(19, TWY); links(20);
			row(21, RWY); row(23, TWY); links(24); row(25, RWY);
			/* Traffic flows one way everywhere it would otherwise meet head-on: the pairs of lanes along the
			 * terminals run in opposite directions, like a roundabout, and so do the two lanes between
			 * neighbouring concourses (down on the west lane, up on the east lane). */
			ops.push_back({1, 6, 58, 6, ONE_WAY});
			ops.push_back({58, 7, 1, 7, ONE_WAY});
			ops.push_back({58, 14, 1, 14, ONE_WAY});
			ops.push_back({1, 15, 58, 15, ONE_WAY});
			ops.push_back({2, 8, 2, 13, ONE_WAY});
			ops.push_back({1, 13, 1, 8, ONE_WAY});
			for (uint8_t k = 0; k < 7; k++) {
				uint8_t c = 4 + 5 * k;
				ops.push_back({static_cast<uint8_t>(c + 2), 8, static_cast<uint8_t>(c + 2), 13, ONE_WAY});
				ops.push_back({static_cast<uint8_t>(c + 3), 13, static_cast<uint8_t>(c + 3), 8, ONE_WAY});
			}
			/* One-way loops around the runway ends, like Atlanta's end-around taxiways: north up to the outer
			 * takeoff runway, south down to the two takeoff runways. Each starts where its lane leads out. */
			ops.push_back({0, 7, 0, 0, ONE_WAY});
			ops.push_back({59, 6, 59, 0, ONE_WAY});
			ops.push_back({0, 14, 0, 25, ONE_WAY});
			ops.push_back({59, 15, 59, 25, ONE_WAY});
			/* The loops pass right behind the runway ends, where departures can line up whichever way the wind
			 * blows. The single lanes between the takeoff runways run one way only, from the west loop. */
			ops.push_back({1, 2, 58, 2, ONE_WAY});
			ops.push_back({1, 19, 58, 19, ONE_WAY});
			ops.push_back({1, 23, 58, 23, ONE_WAY});
			role(0, RunwayRole::Takeoff);
			role(4, RunwayRole::Landing);
			role(17, RunwayRole::Landing);
			role(21, RunwayRole::Takeoff);
			role(25, RunwayRole::Takeoff);
			break;
		}

		case AirportTemplate::Regional:
			/* Buildings on the north side, so they don't hide the aircraft at the gates. */
			width = 28;
			height = 5;
			ops.push_back({1, 4, 26, 4, RWY});
			for (uint8_t x : {1, 13, 26}) ops.push_back({x, 3, x, 3, TWY});
			ops.push_back({1, 2, 26, 2, TWY});
			ops.push_back({8, 1, 19, 1, GATE});
			ops.push_back({3, 1, 5, 1, CARGO_STAND});
			ops.push_back({22, 1, 22, 1, HGR});
			ops.push_back({8, 0, 19, 0, TERM});
			ops.push_back({3, 0, 5, 0, CARGO_BLDG});
			ops.push_back({20, 0, 20, 0, TOWER});
			break;

		case AirportTemplate::Midfield: {
			/* A big city's airport: the north runway for landings, the south one for takeoffs, and between
			 * them two concourses reaching east from the main terminal, the alley between them open at the east
			 * end. East of the concourses an apron joins all the taxiways; beyond it cargo, hangars and
			 * holding ramps. Arrivals cross nothing on the way in, departures nothing on the way out. */
			width = 46;
			height = 16;
			const uint8_t HANGAR_BODY = TERM | (to_underlying(TerminalStyle::Landmark) << AIRPORT_PIECE_STYLE_SHIFT) | (to_underlying(AirportLandmark::HangarBody) << AIRPORT_PIECE_LANDMARK_SHIFT);
			(void)HANGAR_BODY;
			auto rect = [&](uint8_t x1, uint8_t y1, uint8_t x2, uint8_t y2, uint8_t piece) { ops.push_back({x1, y1, x2, y2, piece}); };
			rect(2, 0, 43, 0, RWY);
			rect(2, 15, 43, 15, RWY);
			for (uint8_t x : {2, 9, 16, 23, 30, 37, 43}) {
				rect(x, 1, x, 1, TWY);
				rect(x, 14, x, 14, TWY);
			}
			/* Two-lane taxiways along both runways, and the alley between the concourses. */
			rect(2, 2, 44, 3, TWY);
			rect(2, 12, 44, 13, TWY);
			rect(7, 7, 37, 8, TWY);
			/* Main terminal at the west end, concourses A (north) and B (south) with gates on both sides. */
			rect(2, 4, 6, 11, TERM);
			rect(7, 4, 24, 4, GATE);
			rect(7, 5, 24, 5, CONC);
			rect(7, 6, 24, 6, GATE);
			rect(7, 9, 24, 9, GATE);
			rect(7, 10, 24, 10, CONC);
			rect(7, 11, 24, 11, GATE);
			/* Apron east of the concourses, with a row of remote stands on each side of the alley. */
			rect(25, 4, 37, 6, TWY);
			rect(25, 9, 37, 11, TWY);
			rect(27, 5, 35, 5, GATE);
			rect(27, 10, 35, 10, GATE);
			/* Service area: cargo stands and the cargo building, a hangar, holding ramps, tower and fire station. */
			rect(38, 4, 43, 4, CARGO_STAND);
			rect(38, 5, 43, 5, CARGO_BLDG);
			rect(38, 6, 44, 6, TWY);
			rect(38, 7, 39, 8, HGR);
			rect(40, 7, 43, 7, HOLDPAD);
			rect(40, 8, 44, 8, TWY);
			rect(44, 7, 44, 7, TWY);
			rect(38, 9, 44, 9, TWY);
			rect(38, 10, 41, 10, CARGO_STAND);
			rect(38, 11, 41, 11, CARGO_BLDG);
			rect(42, 10, 42, 10, TOWER);
			rect(43, 10, 43, 10, FIRE);
			rect(42, 11, 44, 11, TWY);
			rect(44, 4, 44, 5, TWY);
			rect(44, 10, 44, 10, TWY);
			ops.push_back({2, 0, 2, 0, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Landing))});
			ops.push_back({2, 15, 2, 15, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Takeoff))});
			break;
		}

		case AirportTemplate::Memphis:
			/* Memphis (MEM): three parallel runways; the small passenger terminal on the north side, the FedEx World Hub (four rows of cargo stands round two long sort buildings) between the middle and south runways. */
			width = 60;
			height = 28;
			ops.insert(ops.end(), {
				{1, 2, 58, 3, TWY}, {1, 7, 58, 8, TWY}, {1, 12, 58, 13, TWY}, {1, 18, 58, 19, TWY}, {1, 24, 58, 25, TWY}, {2, 0, 57, 0, RWY},
				{2, 1, 2, 1, TWY}, {9, 1, 9, 1, TWY}, {16, 1, 16, 1, TWY}, {23, 1, 23, 1, TWY}, {30, 1, 30, 1, TWY}, {37, 1, 37, 1, TWY},
				{44, 1, 44, 1, TWY}, {51, 1, 51, 1, TWY}, {57, 1, 57, 1, TWY}, {2, 10, 57, 10, RWY}, {2, 9, 2, 9, TWY}, {9, 9, 9, 9, TWY},
				{16, 9, 16, 9, TWY}, {23, 9, 23, 9, TWY}, {30, 9, 30, 9, TWY}, {37, 9, 37, 9, TWY}, {44, 9, 44, 9, TWY}, {51, 9, 51, 9, TWY},
				{57, 9, 57, 9, TWY}, {2, 11, 2, 11, TWY}, {9, 11, 9, 11, TWY}, {16, 11, 16, 11, TWY}, {23, 11, 23, 11, TWY}, {30, 11, 30, 11, TWY},
				{37, 11, 37, 11, TWY}, {44, 11, 44, 11, TWY}, {51, 11, 51, 11, TWY}, {57, 11, 57, 11, TWY}, {2, 27, 57, 27, RWY}, {2, 26, 2, 26, TWY},
				{9, 26, 9, 26, TWY}, {16, 26, 16, 26, TWY}, {23, 26, 23, 26, TWY}, {30, 26, 30, 26, TWY}, {37, 26, 37, 26, TWY}, {44, 26, 44, 26, TWY},
				{51, 26, 51, 26, TWY}, {57, 26, 57, 26, TWY}, {2, 4, 8, 6, TERM}, {9, 4, 27, 4, GATE}, {9, 6, 27, 6, GATE}, {9, 5, 27, 5, CONC},
				{28, 4, 58, 6, TWY}, {31, 5, 40, 5, GATE}, {50, 4, 53, 5, HGR}, {44, 5, 44, 5, TOWER}, {45, 5, 45, 5, FIRE}, {55, 5, 57, 5, HOLDPAD},
				{1, 14, 9, 17, TWY}, {50, 14, 58, 17, TWY}, {1, 20, 9, 23, TWY}, {50, 20, 58, 23, TWY}, {10, 14, 49, 14, CARGO_STAND}, {10, 17, 49, 17, CARGO_STAND},
				{10, 15, 49, 16, CARGO_BLDG}, {10, 20, 49, 20, CARGO_STAND}, {10, 23, 49, 23, CARGO_STAND}, {10, 21, 49, 22, CARGO_BLDG}, {52, 15, 56, 15, HOLDPAD}, {52, 21, 56, 21, HOLDPAD},
			});
			ops.push_back({2, 0, 2, 0, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Landing))});
			ops.push_back({2, 10, 2, 10, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Takeoff))});
			ops.push_back({2, 27, 2, 27, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Landing))});
			break;

		case AirportTemplate::Louisville:
			/* Louisville (SDF): two parallel runways far apart; between them the passenger terminal with two concourses at the north end and UPS Worldport, a huge sort building ringed by cargo stands, filling the rest. */
			width = 64;
			height = 27;
			ops.insert(ops.end(), {
				{1, 2, 62, 3, TWY}, {1, 23, 62, 24, TWY}, {1, 4, 62, 22, TWY}, {2, 0, 61, 0, RWY}, {2, 1, 2, 1, TWY}, {9, 1, 9, 1, TWY},
				{16, 1, 16, 1, TWY}, {23, 1, 23, 1, TWY}, {30, 1, 30, 1, TWY}, {37, 1, 37, 1, TWY}, {44, 1, 44, 1, TWY}, {51, 1, 51, 1, TWY},
				{58, 1, 58, 1, TWY}, {61, 1, 61, 1, TWY}, {2, 26, 61, 26, RWY}, {2, 25, 2, 25, TWY}, {9, 25, 9, 25, TWY}, {16, 25, 16, 25, TWY},
				{23, 25, 23, 25, TWY}, {30, 25, 30, 25, TWY}, {37, 25, 37, 25, TWY}, {44, 25, 44, 25, TWY}, {51, 25, 51, 25, TWY}, {58, 25, 58, 25, TWY},
				{61, 25, 61, 25, TWY}, {2, 8, 5, 18, TERM}, {6, 9, 17, 9, GATE}, {6, 11, 17, 11, GATE}, {6, 10, 17, 10, CONC}, {6, 15, 17, 15, GATE},
				{6, 17, 17, 17, GATE}, {6, 16, 17, 16, CONC}, {21, 8, 21, 8, TOWER}, {21, 18, 21, 18, FIRE}, {30, 8, 53, 8, CARGO_STAND}, {30, 18, 53, 18, CARGO_STAND},
				{29, 9, 29, 17, CARGO_STAND}, {54, 9, 54, 17, CARGO_STAND}, {30, 9, 53, 17, CARGO_BLDG}, {57, 10, 60, 13, HGR}, {23, 12, 26, 12, HOLDPAD}, {23, 14, 26, 14, HOLDPAD},
			});
			ops.push_back({2, 0, 2, 0, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Landing))});
			ops.push_back({2, 26, 2, 26, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Takeoff))});
			break;

		case AirportTemplate::Indianapolis:
			/* Indianapolis (IND): two parallel runways; the midfield terminal between them with concourses A and B reaching out either way, and FedEx's second-biggest hub (two cargo blocks) at the west end. */
			width = 62;
			height = 28;
			ops.insert(ops.end(), {
				{1, 2, 60, 3, TWY}, {1, 24, 60, 25, TWY}, {1, 4, 60, 23, TWY}, {2, 0, 59, 0, RWY}, {2, 1, 2, 1, TWY}, {9, 1, 9, 1, TWY},
				{16, 1, 16, 1, TWY}, {23, 1, 23, 1, TWY}, {30, 1, 30, 1, TWY}, {37, 1, 37, 1, TWY}, {44, 1, 44, 1, TWY}, {51, 1, 51, 1, TWY},
				{58, 1, 58, 1, TWY}, {59, 1, 59, 1, TWY}, {2, 27, 59, 27, RWY}, {2, 26, 2, 26, TWY}, {9, 26, 9, 26, TWY}, {16, 26, 16, 26, TWY},
				{23, 26, 23, 26, TWY}, {30, 26, 30, 26, TWY}, {37, 26, 37, 26, TWY}, {44, 26, 44, 26, TWY}, {51, 26, 51, 26, TWY}, {58, 26, 58, 26, TWY},
				{59, 26, 59, 26, TWY}, {30, 9, 35, 18, TERM}, {17, 9, 29, 9, GATE}, {17, 11, 29, 11, GATE}, {17, 10, 29, 10, CONC}, {36, 16, 48, 16, GATE},
				{36, 18, 48, 18, GATE}, {36, 17, 48, 17, CONC}, {3, 5, 13, 5, CARGO_STAND}, {3, 8, 13, 8, CARGO_STAND}, {3, 6, 13, 7, CARGO_BLDG}, {3, 13, 13, 13, CARGO_STAND},
				{3, 16, 13, 16, CARGO_STAND}, {3, 14, 13, 15, CARGO_BLDG}, {3, 20, 13, 20, CARGO_STAND}, {53, 6, 56, 9, HGR}, {53, 13, 53, 13, TOWER}, {54, 13, 54, 13, FIRE},
				{53, 17, 57, 17, HOLDPAD}, {40, 9, 47, 9, CARGO_STAND}, {40, 10, 47, 10, CARGO_BLDG},
			});
			ops.push_back({2, 0, 2, 0, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Landing))});
			ops.push_back({2, 27, 2, 27, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Takeoff))});
			break;

		case AirportTemplate::Chicago:
			/* Chicago O'Hare (ORD): four east-west runways, two north and two south (land on the inner ones, take off from the outer); the terminal core in the middle with concourses reaching out like fingers both ways, Terminal 5 to the east, cargo in the south-east. */
			width = 70;
			height = 40;
			ops.insert(ops.end(), {
				{1, 2, 68, 3, TWY}, {1, 7, 68, 8, TWY}, {1, 31, 68, 32, TWY}, {1, 36, 68, 37, TWY}, {1, 9, 68, 30, TWY}, {2, 0, 67, 0, RWY},
				{2, 1, 2, 1, TWY}, {9, 1, 9, 1, TWY}, {16, 1, 16, 1, TWY}, {23, 1, 23, 1, TWY}, {30, 1, 30, 1, TWY}, {37, 1, 37, 1, TWY},
				{44, 1, 44, 1, TWY}, {51, 1, 51, 1, TWY}, {58, 1, 58, 1, TWY}, {65, 1, 65, 1, TWY}, {67, 1, 67, 1, TWY}, {2, 5, 67, 5, RWY},
				{2, 4, 2, 4, TWY}, {9, 4, 9, 4, TWY}, {16, 4, 16, 4, TWY}, {23, 4, 23, 4, TWY}, {30, 4, 30, 4, TWY}, {37, 4, 37, 4, TWY},
				{44, 4, 44, 4, TWY}, {51, 4, 51, 4, TWY}, {58, 4, 58, 4, TWY}, {65, 4, 65, 4, TWY}, {67, 4, 67, 4, TWY}, {2, 6, 2, 6, TWY},
				{9, 6, 9, 6, TWY}, {16, 6, 16, 6, TWY}, {23, 6, 23, 6, TWY}, {30, 6, 30, 6, TWY}, {37, 6, 37, 6, TWY}, {44, 6, 44, 6, TWY},
				{51, 6, 51, 6, TWY}, {58, 6, 58, 6, TWY}, {65, 6, 65, 6, TWY}, {67, 6, 67, 6, TWY}, {2, 34, 67, 34, RWY}, {2, 33, 2, 33, TWY},
				{9, 33, 9, 33, TWY}, {16, 33, 16, 33, TWY}, {23, 33, 23, 33, TWY}, {30, 33, 30, 33, TWY}, {37, 33, 37, 33, TWY}, {44, 33, 44, 33, TWY},
				{51, 33, 51, 33, TWY}, {58, 33, 58, 33, TWY}, {65, 33, 65, 33, TWY}, {67, 33, 67, 33, TWY}, {2, 35, 2, 35, TWY}, {9, 35, 9, 35, TWY},
				{16, 35, 16, 35, TWY}, {23, 35, 23, 35, TWY}, {30, 35, 30, 35, TWY}, {37, 35, 37, 35, TWY}, {44, 35, 44, 35, TWY}, {51, 35, 51, 35, TWY},
				{58, 35, 58, 35, TWY}, {65, 35, 65, 35, TWY}, {67, 35, 67, 35, TWY}, {2, 39, 67, 39, RWY}, {2, 38, 2, 38, TWY}, {9, 38, 9, 38, TWY},
				{16, 38, 16, 38, TWY}, {23, 38, 23, 38, TWY}, {30, 38, 30, 38, TWY}, {37, 38, 37, 38, TWY}, {44, 38, 44, 38, TWY}, {51, 38, 51, 38, TWY},
				{58, 38, 58, 38, TWY}, {65, 38, 65, 38, TWY}, {67, 38, 67, 38, TWY}, {14, 11, 19, 28, TERM}, {20, 11, 35, 11, GATE}, {20, 13, 35, 13, GATE},
				{20, 12, 35, 12, CONC}, {20, 16, 33, 16, GATE}, {20, 18, 33, 18, GATE}, {20, 17, 33, 17, CONC}, {20, 21, 31, 21, GATE}, {20, 23, 31, 23, GATE},
				{20, 22, 31, 22, CONC}, {20, 26, 29, 26, GATE}, {20, 28, 29, 28, GATE}, {20, 27, 29, 27, CONC}, {4, 11, 13, 11, GATE}, {4, 13, 13, 13, GATE},
				{4, 12, 13, 12, CONC}, {6, 21, 13, 21, GATE}, {6, 23, 13, 23, GATE}, {6, 22, 13, 22, CONC}, {50, 13, 53, 26, TERM}, {54, 13, 63, 13, GATE},
				{54, 15, 63, 15, GATE}, {54, 14, 63, 14, CONC}, {54, 24, 63, 24, GATE}, {54, 26, 63, 26, GATE}, {54, 25, 63, 25, CONC}, {41, 19, 41, 19, TOWER},
				{42, 19, 42, 19, FIRE}, {56, 18, 65, 18, CARGO_STAND}, {56, 19, 65, 20, CARGO_BLDG}, {64, 9, 67, 12, HGR}, {4, 27, 9, 27, HOLDPAD}, {40, 28, 48, 28, GATE},
			});
			ops.push_back({2, 0, 2, 0, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Takeoff))});
			ops.push_back({2, 5, 2, 5, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Landing))});
			ops.push_back({2, 34, 2, 34, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Landing))});
			ops.push_back({2, 39, 2, 39, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Takeoff))});
			break;

		case AirportTemplate::DallasFortWorth:
			/* Dallas/Fort Worth (DFW): two pairs of runways either side of the International Parkway spine, which runs down the middle (taxiway bridges cross it at the ends and in the middle); the half-round terminals A, C, E on one side and B, D on the other, gates all round, cargo and the hangars at the ends. */
			width = 64;
			height = 30;
			ops.insert(ops.end(), {
				{1, 2, 62, 3, TWY}, {1, 7, 62, 8, TWY}, {1, 21, 62, 22, TWY}, {1, 26, 62, 27, TWY}, {1, 9, 62, 9, TWY}, {1, 10, 62, 10, TWY},
				{1, 11, 5, 11, TWY}, {14, 11, 22, 11, TWY}, {31, 11, 39, 11, TWY}, {48, 11, 62, 11, TWY}, {1, 12, 5, 12, TWY}, {14, 12, 22, 12, TWY},
				{31, 12, 39, 12, TWY}, {48, 12, 62, 12, TWY}, {1, 13, 5, 13, TWY}, {14, 13, 22, 13, TWY}, {31, 13, 39, 13, TWY}, {48, 13, 62, 13, TWY},
				{1, 16, 13, 16, TWY}, {22, 16, 30, 16, TWY}, {41, 16, 62, 16, TWY}, {1, 17, 13, 17, TWY}, {22, 17, 30, 17, TWY}, {41, 17, 62, 17, TWY},
				{1, 18, 13, 18, TWY}, {22, 18, 30, 18, TWY}, {41, 18, 62, 18, TWY}, {1, 19, 62, 19, TWY}, {1, 20, 62, 20, TWY}, {2, 0, 61, 0, RWY},
				{2, 1, 2, 1, TWY}, {9, 1, 9, 1, TWY}, {16, 1, 16, 1, TWY}, {23, 1, 23, 1, TWY}, {30, 1, 30, 1, TWY}, {37, 1, 37, 1, TWY},
				{44, 1, 44, 1, TWY}, {51, 1, 51, 1, TWY}, {58, 1, 58, 1, TWY}, {61, 1, 61, 1, TWY}, {2, 5, 61, 5, RWY}, {2, 4, 2, 4, TWY},
				{9, 4, 9, 4, TWY}, {16, 4, 16, 4, TWY}, {23, 4, 23, 4, TWY}, {30, 4, 30, 4, TWY}, {37, 4, 37, 4, TWY}, {44, 4, 44, 4, TWY},
				{51, 4, 51, 4, TWY}, {58, 4, 58, 4, TWY}, {61, 4, 61, 4, TWY}, {2, 6, 2, 6, TWY}, {9, 6, 9, 6, TWY}, {16, 6, 16, 6, TWY},
				{23, 6, 23, 6, TWY}, {30, 6, 30, 6, TWY}, {37, 6, 37, 6, TWY}, {44, 6, 44, 6, TWY}, {51, 6, 51, 6, TWY}, {58, 6, 58, 6, TWY},
				{61, 6, 61, 6, TWY}, {2, 24, 61, 24, RWY}, {2, 23, 2, 23, TWY}, {9, 23, 9, 23, TWY}, {16, 23, 16, 23, TWY}, {23, 23, 23, 23, TWY},
				{30, 23, 30, 23, TWY}, {37, 23, 37, 23, TWY}, {44, 23, 44, 23, TWY}, {51, 23, 51, 23, TWY}, {58, 23, 58, 23, TWY}, {61, 23, 61, 23, TWY},
				{2, 25, 2, 25, TWY}, {9, 25, 9, 25, TWY}, {16, 25, 16, 25, TWY}, {23, 25, 23, 25, TWY}, {30, 25, 30, 25, TWY}, {37, 25, 37, 25, TWY},
				{44, 25, 44, 25, TWY}, {51, 25, 51, 25, TWY}, {58, 25, 58, 25, TWY}, {61, 25, 61, 25, TWY}, {2, 29, 61, 29, RWY}, {2, 28, 2, 28, TWY},
				{9, 28, 9, 28, TWY}, {16, 28, 16, 28, TWY}, {23, 28, 23, 28, TWY}, {30, 28, 30, 28, TWY}, {37, 28, 37, 28, TWY}, {44, 28, 44, 28, TWY},
				{51, 28, 51, 28, TWY}, {58, 28, 58, 28, TWY}, {61, 28, 61, 28, TWY}, {4, 9, 15, 9, GATE}, {4, 10, 4, 13, GATE}, {15, 10, 15, 13, GATE},
				{5, 10, 14, 10, TERM}, {5, 11, 5, 13, TERM}, {14, 11, 14, 13, TERM}, {21, 9, 32, 9, GATE}, {21, 10, 21, 13, GATE}, {32, 10, 32, 13, GATE},
				{22, 10, 31, 10, TERM}, {22, 11, 22, 13, TERM}, {31, 11, 31, 13, TERM}, {38, 9, 49, 9, GATE}, {38, 10, 38, 13, GATE}, {49, 10, 49, 13, GATE},
				{39, 10, 48, 10, TERM}, {39, 11, 39, 13, TERM}, {48, 11, 48, 13, TERM}, {12, 20, 23, 20, GATE}, {12, 16, 12, 19, GATE}, {23, 16, 23, 19, GATE},
				{13, 19, 22, 19, TERM}, {13, 16, 13, 18, TERM}, {22, 16, 22, 18, TERM}, {29, 20, 42, 20, GATE}, {29, 16, 29, 19, GATE}, {42, 16, 42, 19, GATE},
				{30, 19, 41, 19, TERM}, {30, 16, 30, 18, TERM}, {41, 16, 41, 18, TERM}, {1, 14, 4, 15, TWY}, {33, 14, 35, 15, TWY}, {59, 14, 62, 15, TWY},
				{5, 14, 32, 14, AIRPORT_TEMPLATE_ROAD_OP}, {36, 14, 58, 14, AIRPORT_TEMPLATE_ROAD_OP}, {5, 15, 32, 15, AIRPORT_TEMPLATE_ROAD_OP}, {36, 15, 58, 15, AIRPORT_TEMPLATE_ROAD_OP}, {9, 11, 9, 13, AIRPORT_TEMPLATE_ROAD_OP}, {26, 11, 26, 13, AIRPORT_TEMPLATE_ROAD_OP},
				{43, 11, 43, 13, AIRPORT_TEMPLATE_ROAD_OP}, {17, 16, 17, 18, AIRPORT_TEMPLATE_ROAD_OP}, {34, 16, 34, 18, AIRPORT_TEMPLATE_ROAD_OP}, {54, 9, 60, 9, CARGO_STAND}, {54, 10, 60, 11, CARGO_BLDG}, {55, 17, 58, 18, HGR},
				{50, 17, 50, 17, TOWER}, {51, 17, 51, 17, FIRE}, {2, 17, 6, 17, HOLDPAD},
			});
			ops.push_back({2, 0, 2, 0, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Takeoff))});
			ops.push_back({2, 5, 2, 5, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Landing))});
			ops.push_back({2, 24, 2, 24, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Landing))});
			ops.push_back({2, 29, 2, 29, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Takeoff))});
			break;

		case AirportTemplate::Denver:
			/* Denver (DEN): a pinwheel of runways round the field, north-south pairs to the west and east and an east-west runway north and south; the three long midfield concourses A, B and C, and the Jeppesen terminal south of them. */
			width = 72;
			height = 50;
			ops.insert(ops.end(), {
				{2, 2, 69, 3, TWY}, {2, 46, 69, 47, TWY}, {2, 2, 3, 47, TWY}, {68, 2, 69, 47, TWY}, {7, 2, 8, 47, TWY}, {63, 2, 64, 47, TWY},
				{9, 4, 62, 45, TWY}, {14, 0, 57, 0, RWY}, {14, 1, 14, 1, TWY}, {21, 1, 21, 1, TWY}, {28, 1, 28, 1, TWY}, {35, 1, 35, 1, TWY},
				{42, 1, 42, 1, TWY}, {49, 1, 49, 1, TWY}, {56, 1, 56, 1, TWY}, {57, 1, 57, 1, TWY}, {14, 49, 57, 49, RWY}, {14, 48, 14, 48, TWY},
				{21, 48, 21, 48, TWY}, {28, 48, 28, 48, TWY}, {35, 48, 35, 48, TWY}, {42, 48, 42, 48, TWY}, {49, 48, 49, 48, TWY}, {56, 48, 56, 48, TWY},
				{57, 48, 57, 48, TWY}, {0, 6, 0, 43, RWY}, {1, 6, 1, 6, TWY}, {1, 13, 1, 13, TWY}, {1, 20, 1, 20, TWY}, {1, 27, 1, 27, TWY},
				{1, 34, 1, 34, TWY}, {1, 41, 1, 41, TWY}, {1, 43, 1, 43, TWY}, {5, 6, 5, 43, RWY}, {4, 6, 4, 6, TWY}, {4, 13, 4, 13, TWY},
				{4, 20, 4, 20, TWY}, {4, 27, 4, 27, TWY}, {4, 34, 4, 34, TWY}, {4, 41, 4, 41, TWY}, {4, 43, 4, 43, TWY}, {6, 6, 6, 6, TWY},
				{6, 13, 6, 13, TWY}, {6, 20, 6, 20, TWY}, {6, 27, 6, 27, TWY}, {6, 34, 6, 34, TWY}, {6, 41, 6, 41, TWY}, {6, 43, 6, 43, TWY},
				{66, 6, 66, 43, RWY}, {65, 6, 65, 6, TWY}, {65, 13, 65, 13, TWY}, {65, 20, 65, 20, TWY}, {65, 27, 65, 27, TWY}, {65, 34, 65, 34, TWY},
				{65, 41, 65, 41, TWY}, {65, 43, 65, 43, TWY}, {67, 6, 67, 6, TWY}, {67, 13, 67, 13, TWY}, {67, 20, 67, 20, TWY}, {67, 27, 67, 27, TWY},
				{67, 34, 67, 34, TWY}, {67, 41, 67, 41, TWY}, {67, 43, 67, 43, TWY}, {71, 6, 71, 43, RWY}, {70, 6, 70, 6, TWY}, {70, 13, 70, 13, TWY},
				{70, 20, 70, 20, TWY}, {70, 27, 70, 27, TWY}, {70, 34, 70, 34, TWY}, {70, 41, 70, 41, TWY}, {70, 43, 70, 43, TWY}, {18, 10, 53, 10, GATE},
				{18, 12, 53, 12, GATE}, {18, 11, 53, 11, CONC}, {18, 19, 53, 19, GATE}, {18, 21, 53, 21, GATE}, {18, 20, 53, 20, CONC}, {18, 28, 53, 28, GATE},
				{18, 30, 53, 30, GATE}, {18, 29, 53, 29, CONC}, {26, 37, 45, 41, TERM}, {12, 40, 12, 40, TOWER}, {13, 40, 13, 40, FIRE}, {52, 38, 55, 41, HGR},
				{56, 34, 61, 34, CARGO_STAND}, {56, 35, 61, 35, CARGO_BLDG}, {10, 34, 14, 34, HOLDPAD},
			});
			ops.push_back({14, 0, 14, 0, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Landing))});
			ops.push_back({14, 49, 14, 49, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Takeoff))});
			ops.push_back({0, 6, 0, 6, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Takeoff))});
			ops.push_back({5, 6, 5, 6, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Landing))});
			ops.push_back({66, 6, 66, 6, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Landing))});
			ops.push_back({71, 6, 71, 6, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Takeoff))});
			break;

		case AirportTemplate::NewYorkJfk:
			/* New York JFK: two pairs of parallel runways at right angles (like 4L/4R and 13L/13R), not crossing; the Central Terminal Area, a ring of terminals with gates all round its outside and the road loop and tower inside; cargo and hangars to the north-west. */
			width = 60;
			height = 48;
			ops.insert(ops.end(), {
				{1, 1, 52, 2, TWY}, {1, 1, 2, 40, TWY}, {1, 39, 52, 40, TWY}, {51, 1, 52, 40, TWY}, {3, 3, 50, 3, TWY}, {3, 4, 50, 4, TWY},
				{3, 5, 50, 5, TWY}, {3, 6, 50, 6, TWY}, {3, 7, 50, 7, TWY}, {3, 8, 50, 8, TWY}, {3, 9, 50, 9, TWY}, {3, 10, 50, 10, TWY},
				{3, 11, 50, 11, TWY}, {3, 12, 50, 12, TWY}, {3, 13, 50, 13, TWY}, {3, 14, 15, 14, TWY}, {37, 14, 50, 14, TWY}, {3, 15, 15, 15, TWY},
				{37, 15, 50, 15, TWY}, {3, 16, 15, 16, TWY}, {37, 16, 50, 16, TWY}, {3, 17, 15, 17, TWY}, {37, 17, 50, 17, TWY}, {3, 18, 15, 18, TWY},
				{37, 18, 50, 18, TWY}, {3, 19, 15, 19, TWY}, {37, 19, 50, 19, TWY}, {3, 20, 15, 20, TWY}, {37, 20, 50, 20, TWY}, {3, 21, 15, 21, TWY},
				{37, 21, 50, 21, TWY}, {3, 22, 15, 22, TWY}, {37, 22, 50, 22, TWY}, {3, 23, 15, 23, TWY}, {37, 23, 50, 23, TWY}, {3, 24, 15, 24, TWY},
				{37, 24, 50, 24, TWY}, {3, 25, 15, 25, TWY}, {37, 25, 50, 25, TWY}, {3, 26, 15, 26, TWY}, {37, 26, 50, 26, TWY}, {3, 27, 15, 27, TWY},
				{37, 27, 50, 27, TWY}, {3, 28, 15, 28, TWY}, {37, 28, 50, 28, TWY}, {3, 29, 50, 29, TWY}, {3, 30, 50, 30, TWY}, {3, 31, 50, 31, TWY},
				{3, 32, 50, 32, TWY}, {3, 33, 50, 33, TWY}, {3, 34, 50, 34, TWY}, {3, 35, 50, 35, TWY}, {3, 36, 50, 36, TWY}, {3, 37, 50, 37, TWY},
				{3, 38, 50, 38, TWY}, {2, 42, 50, 42, RWY}, {2, 41, 2, 41, TWY}, {8, 41, 8, 41, TWY}, {14, 41, 14, 41, TWY}, {20, 41, 20, 41, TWY},
				{26, 41, 26, 41, TWY}, {32, 41, 32, 41, TWY}, {38, 41, 38, 41, TWY}, {44, 41, 44, 41, TWY}, {50, 41, 50, 41, TWY}, {2, 43, 2, 43, TWY},
				{8, 43, 8, 43, TWY}, {14, 43, 14, 43, TWY}, {20, 43, 20, 43, TWY}, {26, 43, 26, 43, TWY}, {32, 43, 32, 43, TWY}, {38, 43, 38, 43, TWY},
				{44, 43, 44, 43, TWY}, {50, 43, 50, 43, TWY}, {1, 44, 52, 45, TWY}, {2, 47, 50, 47, RWY}, {2, 46, 2, 46, TWY}, {8, 46, 8, 46, TWY},
				{14, 46, 14, 46, TWY}, {20, 46, 20, 46, TWY}, {26, 46, 26, 46, TWY}, {32, 46, 32, 46, TWY}, {38, 46, 38, 46, TWY}, {44, 46, 44, 46, TWY},
				{50, 46, 50, 46, TWY}, {54, 2, 54, 36, RWY}, {53, 2, 53, 2, TWY}, {53, 8, 53, 8, TWY}, {53, 14, 53, 14, TWY}, {53, 20, 53, 20, TWY},
				{53, 26, 53, 26, TWY}, {53, 32, 53, 32, TWY}, {53, 36, 53, 36, TWY}, {55, 2, 55, 2, TWY}, {55, 8, 55, 8, TWY}, {55, 14, 55, 14, TWY},
				{55, 20, 55, 20, TWY}, {55, 26, 55, 26, TWY}, {55, 32, 55, 32, TWY}, {55, 36, 55, 36, TWY}, {56, 1, 57, 45, TWY}, {59, 2, 59, 36, RWY},
				{58, 2, 58, 2, TWY}, {58, 8, 58, 8, TWY}, {58, 14, 58, 14, TWY}, {58, 20, 58, 20, TWY}, {58, 26, 58, 26, TWY}, {58, 32, 58, 32, TWY},
				{58, 36, 58, 36, TWY}, {13, 11, 39, 11, GATE}, {13, 12, 13, 12, GATE}, {39, 12, 39, 12, GATE}, {13, 13, 13, 13, GATE}, {39, 13, 39, 13, GATE},
				{13, 14, 13, 14, GATE}, {39, 14, 39, 14, GATE}, {13, 15, 13, 15, GATE}, {39, 15, 39, 15, GATE}, {13, 16, 13, 16, GATE}, {39, 16, 39, 16, GATE},
				{13, 17, 13, 17, GATE}, {39, 17, 39, 17, GATE}, {13, 18, 13, 18, GATE}, {39, 18, 39, 18, GATE}, {13, 19, 13, 19, GATE}, {39, 19, 39, 19, GATE},
				{13, 20, 13, 20, GATE}, {39, 20, 39, 20, GATE}, {13, 21, 13, 21, GATE}, {39, 21, 39, 21, GATE}, {13, 22, 13, 22, GATE}, {39, 22, 39, 22, GATE},
				{13, 23, 13, 23, GATE}, {39, 23, 39, 23, GATE}, {13, 24, 13, 24, GATE}, {39, 24, 39, 24, GATE}, {13, 25, 13, 25, GATE}, {39, 25, 39, 25, GATE},
				{13, 26, 13, 26, GATE}, {39, 26, 39, 26, GATE}, {13, 27, 13, 27, GATE}, {39, 27, 39, 27, GATE}, {13, 28, 13, 28, GATE}, {39, 28, 39, 28, GATE},
				{13, 29, 13, 29, GATE}, {39, 29, 39, 29, GATE}, {13, 30, 13, 30, GATE}, {39, 30, 39, 30, GATE}, {13, 31, 39, 31, GATE}, {14, 12, 38, 12, TERM},
				{14, 13, 38, 13, TERM}, {14, 14, 15, 14, TERM}, {37, 14, 38, 14, TERM}, {14, 15, 15, 15, TERM}, {37, 15, 38, 15, TERM}, {14, 16, 15, 16, TERM},
				{37, 16, 38, 16, TERM}, {14, 17, 15, 17, TERM}, {37, 17, 38, 17, TERM}, {14, 18, 15, 18, TERM}, {37, 18, 38, 18, TERM}, {14, 19, 15, 19, TERM},
				{37, 19, 38, 19, TERM}, {14, 20, 15, 20, TERM}, {37, 20, 38, 20, TERM}, {14, 21, 15, 21, TERM}, {37, 21, 38, 21, TERM}, {14, 22, 15, 22, TERM},
				{37, 22, 38, 22, TERM}, {14, 23, 15, 23, TERM}, {37, 23, 38, 23, TERM}, {14, 24, 15, 24, TERM}, {37, 24, 38, 24, TERM}, {14, 25, 15, 25, TERM},
				{37, 25, 38, 25, TERM}, {14, 26, 15, 26, TERM}, {37, 26, 38, 26, TERM}, {14, 27, 15, 27, TERM}, {37, 27, 38, 27, TERM}, {14, 28, 15, 28, TERM},
				{37, 28, 38, 28, TERM}, {14, 29, 38, 29, TERM}, {14, 30, 38, 30, TERM}, {18, 16, 34, 16, AIRPORT_TEMPLATE_ROAD_OP}, {18, 26, 34, 26, AIRPORT_TEMPLATE_ROAD_OP}, {18, 16, 18, 26, AIRPORT_TEMPLATE_ROAD_OP},
				{34, 16, 34, 26, AIRPORT_TEMPLATE_ROAD_OP}, {26, 21, 26, 21, TOWER}, {5, 5, 11, 5, CARGO_STAND}, {5, 6, 11, 7, CARGO_BLDG}, {42, 4, 45, 7, HGR}, {47, 5, 47, 5, FIRE},
				{5, 34, 9, 34, HOLDPAD},
			});
			ops.push_back({2, 42, 2, 42, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Landing))});
			ops.push_back({2, 47, 2, 47, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Takeoff))});
			ops.push_back({54, 2, 54, 2, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Landing))});
			ops.push_back({59, 2, 59, 2, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Takeoff))});
			break;

		case AirportTemplate::SanFrancisco:
			/* San Francisco (SFO): two pairs of runways, landing on the pair along the bay (28L/28R) and taking off from the other (1L/1R), which stops short of them so departures never cross arrivals; the terminals in an arc on the west side with piers reaching east, the end-around taxiway round the west ends of the landing runways, cargo to the north. */
			width = 58;
			height = 38;
			ops.insert(ops.end(), {
				{1, 1, 46, 28, TWY}, {0, 26, 1, 37, TWY}, {1, 36, 46, 37, TWY}, {1, 32, 46, 33, TWY}, {2, 30, 57, 30, RWY}, {2, 29, 2, 29, TWY},
				{9, 29, 9, 29, TWY}, {16, 29, 16, 29, TWY}, {23, 29, 23, 29, TWY}, {30, 29, 30, 29, TWY}, {37, 29, 37, 29, TWY}, {44, 29, 44, 29, TWY},
				{2, 31, 2, 31, TWY}, {9, 31, 9, 31, TWY}, {16, 31, 16, 31, TWY}, {23, 31, 23, 31, TWY}, {30, 31, 30, 31, TWY}, {37, 31, 37, 31, TWY},
				{44, 31, 44, 31, TWY}, {2, 35, 57, 35, RWY}, {2, 34, 2, 34, TWY}, {9, 34, 9, 34, TWY}, {16, 34, 16, 34, TWY}, {23, 34, 23, 34, TWY},
				{30, 34, 30, 34, TWY}, {37, 34, 37, 34, TWY}, {44, 34, 44, 34, TWY}, {2, 36, 2, 36, TWY}, {9, 36, 9, 36, TWY}, {16, 36, 16, 36, TWY},
				{23, 36, 23, 36, TWY}, {30, 36, 30, 36, TWY}, {37, 36, 37, 36, TWY}, {44, 36, 44, 36, TWY}, {47, 1, 48, 28, TWY}, {52, 1, 53, 28, TWY},
				{50, 0, 50, 27, RWY}, {49, 2, 49, 2, TWY}, {49, 8, 49, 8, TWY}, {49, 14, 49, 14, TWY}, {49, 20, 49, 20, TWY}, {49, 26, 49, 26, TWY},
				{51, 2, 51, 2, TWY}, {51, 8, 51, 8, TWY}, {51, 14, 51, 14, TWY}, {51, 20, 51, 20, TWY}, {51, 26, 51, 26, TWY}, {55, 0, 55, 27, RWY},
				{54, 2, 54, 2, TWY}, {54, 8, 54, 8, TWY}, {54, 14, 54, 14, TWY}, {54, 20, 54, 20, TWY}, {54, 26, 54, 26, TWY}, {2, 3, 5, 26, TERM},
				{6, 3, 16, 3, GATE}, {6, 5, 16, 5, GATE}, {6, 4, 16, 4, CONC}, {6, 8, 20, 8, GATE}, {6, 10, 20, 10, GATE}, {6, 9, 20, 9, CONC},
				{6, 13, 22, 13, GATE}, {6, 15, 22, 15, GATE}, {6, 14, 22, 14, CONC}, {6, 18, 20, 18, GATE}, {6, 20, 20, 20, GATE}, {6, 19, 20, 19, CONC},
				{6, 23, 16, 23, GATE}, {6, 25, 16, 25, GATE}, {6, 24, 16, 24, CONC}, {30, 2, 44, 2, CARGO_STAND}, {30, 1, 44, 1, CARGO_BLDG}, {38, 22, 41, 25, HGR},
				{30, 12, 30, 12, TOWER}, {31, 12, 31, 12, FIRE}, {36, 17, 42, 17, HOLDPAD},
			});
			ops.push_back({2, 30, 2, 30, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Landing))});
			ops.push_back({2, 35, 2, 35, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Landing))});
			ops.push_back({50, 0, 50, 0, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Takeoff))});
			ops.push_back({55, 0, 55, 0, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Takeoff))});
			break;

		case AirportTemplate::Seattle:
			/* Seattle-Tacoma (SEA): three parallel runways on the west side (the two nearest the terminal for landings, the far one for takeoffs); the long main terminal on the east side with concourses A-D reaching towards the runways, the North and South satellites in front, cargo at the north end. */
			width = 60;
			height = 28;
			ops.insert(ops.end(), {
				{1, 2, 58, 3, TWY}, {1, 7, 58, 8, TWY}, {1, 12, 58, 22, TWY}, {2, 0, 57, 0, RWY}, {2, 1, 2, 1, TWY}, {9, 1, 9, 1, TWY},
				{16, 1, 16, 1, TWY}, {23, 1, 23, 1, TWY}, {30, 1, 30, 1, TWY}, {37, 1, 37, 1, TWY}, {44, 1, 44, 1, TWY}, {51, 1, 51, 1, TWY},
				{57, 1, 57, 1, TWY}, {2, 5, 57, 5, RWY}, {2, 4, 2, 4, TWY}, {9, 4, 9, 4, TWY}, {16, 4, 16, 4, TWY}, {23, 4, 23, 4, TWY},
				{30, 4, 30, 4, TWY}, {37, 4, 37, 4, TWY}, {44, 4, 44, 4, TWY}, {51, 4, 51, 4, TWY}, {57, 4, 57, 4, TWY}, {2, 6, 2, 6, TWY},
				{9, 6, 9, 6, TWY}, {16, 6, 16, 6, TWY}, {23, 6, 23, 6, TWY}, {30, 6, 30, 6, TWY}, {37, 6, 37, 6, TWY}, {44, 6, 44, 6, TWY},
				{51, 6, 51, 6, TWY}, {57, 6, 57, 6, TWY}, {2, 10, 57, 10, RWY}, {2, 9, 2, 9, TWY}, {9, 9, 9, 9, TWY}, {16, 9, 16, 9, TWY},
				{23, 9, 23, 9, TWY}, {30, 9, 30, 9, TWY}, {37, 9, 37, 9, TWY}, {44, 9, 44, 9, TWY}, {51, 9, 51, 9, TWY}, {57, 9, 57, 9, TWY},
				{2, 11, 2, 11, TWY}, {9, 11, 9, 11, TWY}, {16, 11, 16, 11, TWY}, {23, 11, 23, 11, TWY}, {30, 11, 30, 11, TWY}, {37, 11, 37, 11, TWY},
				{44, 11, 44, 11, TWY}, {51, 11, 51, 11, TWY}, {57, 11, 57, 11, TWY}, {8, 23, 46, 25, TERM}, {12, 16, 12, 22, GATE}, {14, 16, 14, 22, GATE},
				{13, 16, 13, 22, CONC}, {20, 16, 20, 22, GATE}, {22, 16, 22, 22, GATE}, {21, 16, 21, 22, CONC}, {28, 16, 28, 22, GATE}, {30, 16, 30, 22, GATE},
				{29, 16, 29, 22, CONC}, {36, 16, 36, 22, GATE}, {38, 16, 38, 22, GATE}, {37, 16, 37, 22, CONC}, {2, 15, 10, 17, GATE}, {3, 16, 9, 16, CONC},
				{44, 15, 52, 17, GATE}, {45, 16, 51, 16, CONC}, {48, 20, 57, 20, CARGO_STAND}, {48, 21, 57, 22, CARGO_BLDG}, {1, 23, 4, 26, HGR}, {5, 23, 5, 23, TOWER},
				{6, 23, 6, 23, FIRE}, {1, 20, 6, 20, HOLDPAD},
			});
			ops.push_back({2, 0, 2, 0, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Takeoff))});
			ops.push_back({2, 5, 2, 5, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Landing))});
			ops.push_back({2, 10, 2, 10, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Landing))});
			break;

		case AirportTemplate::LasVegas:
			/* Las Vegas Harry Reid (LAS): an east-west pair of runways along the south and a north-south pair along the west that cross them, as at the real airport; Terminal 1 with concourses A-C and the X-shaped D gates in the middle, Terminal 3 to the east. */
			width = 58;
			height = 48;
			ops.insert(ops.end(), {
				{9, 1, 57, 37, TWY}, {9, 1, 57, 2, TWY}, {9, 41, 57, 42, TWY}, {1, 38, 57, 39, TWY}, {1, 40, 57, 40, RWY}, {11, 39, 11, 39, TWY},
				{18, 39, 18, 39, TWY}, {25, 39, 25, 39, TWY}, {32, 39, 32, 39, TWY}, {39, 39, 39, 39, TWY}, {46, 39, 46, 39, TWY}, {53, 39, 53, 39, TWY},
				{57, 39, 57, 39, TWY}, {11, 41, 11, 41, TWY}, {18, 41, 18, 41, TWY}, {25, 41, 25, 41, TWY}, {32, 41, 32, 41, TWY}, {39, 41, 39, 41, TWY},
				{46, 41, 46, 41, TWY}, {53, 41, 53, 41, TWY}, {57, 41, 57, 41, TWY}, {1, 45, 57, 45, RWY}, {11, 44, 11, 44, TWY}, {18, 44, 18, 44, TWY},
				{25, 44, 25, 44, TWY}, {32, 44, 32, 44, TWY}, {39, 44, 39, 44, TWY}, {46, 44, 46, 44, TWY}, {53, 44, 53, 44, TWY}, {57, 44, 57, 44, TWY},
				{9, 43, 57, 44, TWY}, {7, 1, 8, 37, TWY}, {5, 0, 5, 47, RWY}, {4, 2, 4, 2, TWY}, {4, 9, 4, 9, TWY}, {4, 16, 4, 16, TWY},
				{4, 23, 4, 23, TWY}, {4, 30, 4, 30, TWY}, {4, 37, 4, 37, TWY}, {6, 2, 6, 2, TWY}, {6, 9, 6, 9, TWY}, {6, 16, 6, 16, TWY},
				{6, 23, 6, 23, TWY}, {6, 30, 6, 30, TWY}, {6, 37, 6, 37, TWY}, {2, 0, 3, 37, TWY}, {0, 0, 0, 47, RWY}, {1, 2, 1, 2, TWY},
				{1, 9, 1, 9, TWY}, {1, 16, 1, 16, TWY}, {1, 23, 1, 23, TWY}, {1, 30, 1, 30, TWY}, {1, 37, 1, 37, TWY}, {18, 4, 30, 6, TERM},
				{17, 7, 17, 14, GATE}, {19, 7, 19, 14, GATE}, {18, 7, 18, 14, CONC}, {25, 7, 25, 14, GATE}, {27, 7, 27, 14, GATE}, {26, 7, 26, 14, CONC},
				{29, 18, 45, 20, GATE}, {36, 13, 38, 27, GATE}, {30, 19, 44, 19, CONC}, {37, 14, 37, 26, CONC}, {44, 4, 52, 6, TERM}, {43, 7, 53, 7, GATE},
				{43, 9, 53, 9, GATE}, {43, 8, 53, 8, CONC}, {12, 30, 18, 30, CARGO_STAND}, {12, 31, 18, 32, CARGO_BLDG}, {50, 28, 53, 31, HGR}, {47, 32, 47, 32, TOWER},
				{48, 32, 48, 32, FIRE}, {22, 33, 28, 33, HOLDPAD},
			});
			ops.push_back({1, 40, 1, 40, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Landing))});
			ops.push_back({1, 45, 1, 45, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Takeoff))});
			ops.push_back({5, 0, 5, 0, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Landing))});
			ops.push_back({0, 0, 0, 0, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Takeoff))});
			break;

		case AirportTemplate::Orlando:
			/* Orlando (MCO): four parallel runways, two each side (land on the inner ones); the main terminal in the middle and its four X-shaped airside satellites at the corners, the new Terminal C to the south. */
			width = 64;
			height = 40;
			ops.insert(ops.end(), {
				{1, 2, 62, 3, TWY}, {1, 7, 62, 8, TWY}, {1, 31, 62, 32, TWY}, {1, 36, 62, 37, TWY}, {1, 9, 62, 30, TWY}, {2, 0, 61, 0, RWY},
				{2, 1, 2, 1, TWY}, {9, 1, 9, 1, TWY}, {16, 1, 16, 1, TWY}, {23, 1, 23, 1, TWY}, {30, 1, 30, 1, TWY}, {37, 1, 37, 1, TWY},
				{44, 1, 44, 1, TWY}, {51, 1, 51, 1, TWY}, {58, 1, 58, 1, TWY}, {61, 1, 61, 1, TWY}, {2, 5, 61, 5, RWY}, {2, 4, 2, 4, TWY},
				{9, 4, 9, 4, TWY}, {16, 4, 16, 4, TWY}, {23, 4, 23, 4, TWY}, {30, 4, 30, 4, TWY}, {37, 4, 37, 4, TWY}, {44, 4, 44, 4, TWY},
				{51, 4, 51, 4, TWY}, {58, 4, 58, 4, TWY}, {61, 4, 61, 4, TWY}, {2, 6, 2, 6, TWY}, {9, 6, 9, 6, TWY}, {16, 6, 16, 6, TWY},
				{23, 6, 23, 6, TWY}, {30, 6, 30, 6, TWY}, {37, 6, 37, 6, TWY}, {44, 6, 44, 6, TWY}, {51, 6, 51, 6, TWY}, {58, 6, 58, 6, TWY},
				{61, 6, 61, 6, TWY}, {2, 34, 61, 34, RWY}, {2, 33, 2, 33, TWY}, {9, 33, 9, 33, TWY}, {16, 33, 16, 33, TWY}, {23, 33, 23, 33, TWY},
				{30, 33, 30, 33, TWY}, {37, 33, 37, 33, TWY}, {44, 33, 44, 33, TWY}, {51, 33, 51, 33, TWY}, {58, 33, 58, 33, TWY}, {61, 33, 61, 33, TWY},
				{2, 35, 2, 35, TWY}, {9, 35, 9, 35, TWY}, {16, 35, 16, 35, TWY}, {23, 35, 23, 35, TWY}, {30, 35, 30, 35, TWY}, {37, 35, 37, 35, TWY},
				{44, 35, 44, 35, TWY}, {51, 35, 51, 35, TWY}, {58, 35, 58, 35, TWY}, {61, 35, 61, 35, TWY}, {2, 39, 61, 39, RWY}, {2, 38, 2, 38, TWY},
				{9, 38, 9, 38, TWY}, {16, 38, 16, 38, TWY}, {23, 38, 23, 38, TWY}, {30, 38, 30, 38, TWY}, {37, 38, 37, 38, TWY}, {44, 38, 44, 38, TWY},
				{51, 38, 51, 38, TWY}, {58, 38, 58, 38, TWY}, {61, 38, 61, 38, TWY}, {26, 15, 37, 21, TERM}, {8, 12, 18, 14, GATE}, {12, 10, 14, 16, GATE},
				{9, 13, 17, 13, CONC}, {13, 11, 13, 15, CONC}, {45, 12, 55, 14, GATE}, {49, 10, 51, 16, GATE}, {46, 13, 54, 13, CONC}, {50, 11, 50, 15, CONC},
				{8, 23, 18, 25, GATE}, {12, 21, 14, 27, GATE}, {9, 24, 17, 24, CONC}, {13, 22, 13, 26, CONC}, {45, 23, 55, 25, GATE}, {49, 21, 51, 27, GATE},
				{46, 24, 54, 24, CONC}, {50, 22, 50, 26, CONC}, {24, 25, 39, 27, GATE}, {25, 26, 38, 26, TERM}, {55, 10, 61, 10, CARGO_STAND}, {55, 9, 61, 9, CARGO_BLDG},
				{2, 17, 5, 20, HGR}, {31, 23, 31, 23, TOWER}, {32, 23, 32, 23, FIRE}, {56, 29, 61, 29, HOLDPAD},
			});
			ops.push_back({2, 0, 2, 0, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Takeoff))});
			ops.push_back({2, 5, 2, 5, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Landing))});
			ops.push_back({2, 34, 2, 34, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Landing))});
			ops.push_back({2, 39, 2, 39, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Takeoff))});
			break;

		case AirportTemplate::Charlotte:
			/* Charlotte Douglas (CLT): three parallel runways (land on the one each side of the terminal, take off from the far one); the long main terminal with five concourses A-E fanning out towards the runway, cargo and hangars at the ends. */
			width = 58;
			height = 28;
			ops.insert(ops.end(), {
				{1, 2, 56, 3, TWY}, {1, 4, 56, 20, TWY}, {1, 24, 56, 25, TWY}, {2, 0, 55, 0, RWY}, {2, 1, 2, 1, TWY}, {9, 1, 9, 1, TWY},
				{16, 1, 16, 1, TWY}, {23, 1, 23, 1, TWY}, {30, 1, 30, 1, TWY}, {37, 1, 37, 1, TWY}, {44, 1, 44, 1, TWY}, {51, 1, 51, 1, TWY},
				{55, 1, 55, 1, TWY}, {2, 22, 55, 22, RWY}, {2, 21, 2, 21, TWY}, {9, 21, 9, 21, TWY}, {16, 21, 16, 21, TWY}, {23, 21, 23, 21, TWY},
				{30, 21, 30, 21, TWY}, {37, 21, 37, 21, TWY}, {44, 21, 44, 21, TWY}, {51, 21, 51, 21, TWY}, {55, 21, 55, 21, TWY}, {2, 23, 2, 23, TWY},
				{9, 23, 9, 23, TWY}, {16, 23, 16, 23, TWY}, {23, 23, 23, 23, TWY}, {30, 23, 30, 23, TWY}, {37, 23, 37, 23, TWY}, {44, 23, 44, 23, TWY},
				{51, 23, 51, 23, TWY}, {55, 23, 55, 23, TWY}, {2, 27, 55, 27, RWY}, {2, 26, 2, 26, TWY}, {9, 26, 9, 26, TWY}, {16, 26, 16, 26, TWY},
				{23, 26, 23, 26, TWY}, {30, 26, 30, 26, TWY}, {37, 26, 37, 26, TWY}, {44, 26, 44, 26, TWY}, {51, 26, 51, 26, TWY}, {55, 26, 55, 26, TWY},
				{8, 17, 47, 18, TERM}, {9, 9, 9, 16, GATE}, {11, 9, 11, 16, GATE}, {10, 9, 10, 16, CONC}, {17, 6, 17, 16, GATE}, {19, 6, 19, 16, GATE},
				{18, 6, 18, 16, CONC}, {26, 5, 26, 16, GATE}, {28, 5, 28, 16, GATE}, {27, 5, 27, 16, CONC}, {35, 6, 35, 16, GATE}, {37, 6, 37, 16, GATE},
				{36, 6, 36, 16, CONC}, {43, 9, 43, 16, GATE}, {45, 9, 45, 16, GATE}, {44, 9, 44, 16, CONC}, {50, 6, 55, 6, CARGO_STAND}, {50, 7, 55, 8, CARGO_BLDG},
				{2, 6, 5, 9, HGR}, {51, 12, 51, 12, TOWER}, {52, 12, 52, 12, FIRE}, {50, 15, 55, 15, HOLDPAD},
			});
			ops.push_back({2, 0, 2, 0, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Landing))});
			ops.push_back({2, 22, 2, 22, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Landing))});
			ops.push_back({2, 27, 2, 27, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::Takeoff))});
			break;


		case AirportTemplate::LosAngelesStyle: {
			/* Inspired by Los Angeles (LAX): a runway pair north and south (outer ones land, inner ones take off)
			 * around the horseshoe of the central terminal area, open to the east. Separate terminals sit on
			 * both arms with short concourses ("piers") reaching out towards the runways; at the closed west end
			 * the international terminal with its two long concourses, and beyond it the midfield satellite
			 * concourse. Inside the horseshoe: the Theme Building and the control tower. */
			width = 64;
			height = 36;
			const uint8_t L = 2, R = 61;
			const uint8_t connectors[] = {2, 10, 18, 26, 34, 42, 50, 58, 61};
			const uint8_t extra_exits[] = {6, 14, 22, 30, 38, 46, 54};
			const uint8_t LAX_TOWER = TERM | (to_underlying(TerminalStyle::Landmark) << AIRPORT_PIECE_STYLE_SHIFT) | (to_underlying(AirportLandmark::LaxTower) << AIRPORT_PIECE_LANDMARK_SHIFT);
			const uint8_t THEME = TERM | (to_underlying(TerminalStyle::Landmark) << AIRPORT_PIECE_STYLE_SHIFT) | (to_underlying(AirportLandmark::ThemeBuilding) << AIRPORT_PIECE_LANDMARK_SHIFT);
			auto rect = [&](uint8_t x1, uint8_t y1, uint8_t x2, uint8_t y2, uint8_t piece) { ops.push_back({x1, y1, x2, y2, piece}); };
			auto runway = [&](uint8_t y) { rect(L, y, R, y, RWY); };
			auto links = [&](uint8_t y, bool exits) {
				for (uint8_t x : connectors) rect(x, y, x, y, TWY);
				if (exits) for (uint8_t x : extra_exits) rect(x, y, x, y, TWY);
			};
			/* North runway pair and its taxiways. */
			runway(0); links(1, true); rect(1, 2, 62, 2, TWY); links(3, false);
			runway(4); links(5, false); rect(1, 6, 62, 6, TWY); rect(1, 7, 62, 7, TWY);
			/* West side: two-lane taxiway down to the south, and the taxiways around the international terminal. */
			rect(1, 8, 2, 27, TWY);
			rect(3, 8, 31, 9, TWY);
			rect(3, 10, 3, 25, TWY);
			rect(7, 10, 11, 12, TWY);
			rect(7, 13, 8, 22, TWY);
			rect(7, 23, 11, 25, TWY);
			rect(3, 26, 31, 27, TWY);
			/* Midfield satellite concourse. */
			rect(5, 12, 5, 23, CONC);
			rect(4, 12, 4, 23, GATE);
			rect(6, 12, 6, 23, GATE);
			/* International terminal: the core, with a long concourse west on each side. */
			rect(24, 11, 27, 24, TERM);
			rect(12, 10, 23, 10, GATE);
			rect(12, 11, 23, 11, CONC);
			rect(12, 12, 23, 12, GATE);
			rect(12, 23, 23, 23, GATE);
			rect(12, 24, 23, 24, CONC);
			rect(12, 25, 23, 25, GATE);
			/* Apron between the concourses, with two rows of remote stands. */
			rect(9, 13, 23, 22, TWY);
			rect(11, 16, 22, 16, GATE);
			rect(11, 19, 22, 19, GATE);
			/* North arm: a terminal along the horseshoe, with five piers reaching north. */
			rect(28, 10, 31, 12, TWY);
			rect(32, 13, 54, 13, TERM);
			for (uint8_t c = 33; c <= 53; c += 5) {
				rect(c, 8, c, 12, CONC);
				rect(c - 1, 8, c - 1, 12, GATE);
				rect(c + 1, 8, c + 1, 12, GATE);
				rect(c + 2, 8, c + 3, 12, TWY);
			}
			/* East side: taxiways down from the north and south arms, hangars in the north-east corner and the
			 * cargo apron in the south-east; between them the horseshoe stays open for the road. */
			rect(57, 8, 58, 13, TWY);
			rect(57, 22, 58, 27, TWY);
			/* Maintenance: a big hangar with its doors to the east lane, holding ramps beside it. */
			rect(59, 9, 61, 13, HGR);
			rect(60, 8, 62, 8, HOLDPAD);
			rect(59, 22, 59, 27, CARGO_STAND);
			rect(60, 22, 60, 27, CARGO_BLDG);
			/* South arm: terminal along the horseshoe, five piers reaching south. */
			rect(32, 22, 54, 22, TERM);
			rect(28, 23, 31, 25, TWY);
			for (uint8_t c = 33; c <= 53; c += 5) {
				rect(c, 23, c, 27, CONC);
				rect(c - 1, 23, c - 1, 27, GATE);
				rect(c + 1, 23, c + 1, 27, GATE);
				rect(c + 2, 23, c + 3, 27, TWY);
			}
			rect(28, 26, 31, 27, TWY);
			/* Inside the horseshoe: the Theme Building and the control tower. */
			rect(40, 17, 40, 17, THEME);
			rect(47, 18, 47, 18, LAX_TOWER);
			/* Fire station in the north-east corner. */
			rect(59, 8, 59, 8, FIRE);
			/* The road into the horseshoe from the east: a loop past the terminals, with bus stops at the kerb on
			 * both arms where passengers are dropped off (joined to the airport). */
			ops.push_back({63, 17, 57, 17, AIRPORT_TEMPLATE_ROAD_OP});
			ops.push_back({57, 14, 57, 21, AIRPORT_TEMPLATE_ROAD_OP});
			ops.push_back({57, 14, 29, 14, AIRPORT_TEMPLATE_ROAD_OP});
			ops.push_back({57, 21, 29, 21, AIRPORT_TEMPLATE_ROAD_OP});
			ops.push_back({29, 14, 29, 21, AIRPORT_TEMPLATE_ROAD_OP});
			ops.push_back({40, 14, 41, 14, AIRPORT_TEMPLATE_BUS_OP});
			ops.push_back({40, 21, 41, 21, AIRPORT_TEMPLATE_BUS_OP});
			/* South runway pair. */
			rect(1, 28, 62, 28, TWY); rect(1, 29, 62, 29, TWY); links(30, false);
			runway(31); links(32, false); rect(1, 33, 62, 33, TWY); links(34, true);
			runway(35);
			break;
		}

		default:
			width = height = 0;
			break;
	}
	return ops;
}
