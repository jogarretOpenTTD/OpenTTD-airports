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
				/* Keep the markings calm on wide taxiway areas: no line between two taxiway tiles that both have
				 * taxiway on either side of the line, so only lane centre lines and real junctions show. */
				if (p == AirportPiece::Taxiway) {
					auto is_taxi = [sid](TileIndex t) { return IsModularAirportTileOf(t, sid) && GetAirportPiece(t) == AirportPiece::Taxiway; };
					DiagDirection l = ChangeDiagDir(dir, DiagDirDiff::Left90);
					DiagDirection r = ChangeDiagDir(dir, DiagDirDiff::Right90);
					if (is_taxi(TileAddByDiagDir(tile, l)) && is_taxi(TileAddByDiagDir(tile, r)) &&
							is_taxi(TileAddByDiagDir(n, l)) && is_taxi(TileAddByDiagDir(n, r))) continue;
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
			 * runway further south; about a third of the real gates, so it fits a normal map. */
			width = 62;
			height = 34;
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
			/* Between the north runways: one way each side of the middle, out to the end-arounds. */
			ops.push_back({29, 2, L, 2, ONE_WAY});
			ops.push_back({30, 2, R, 2, ONE_WAY});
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
			/* Between the south runways, like the north: one way each side of the middle. */
			ops.push_back({29, 19, L, 19, ONE_WAY});
			ops.push_back({30, 19, R, 19, ONE_WAY});
			links(20);
			auto plain_links = [&](uint8_t y) { for (uint8_t x : connectors) ops.push_back({x, y, x, y, TWY}); };
			row(21, RWY); plain_links(22); row(23, TWY); plain_links(24);
			for (uint8_t x : extra_exits) ops.push_back({x, 24, x, 24, TWY});
			row(25, RWY);
			/* One-way end-around taxiways past the ends of the departure runways, like Atlanta's: aircraft that
			 * landed on an outer runway reach the terminals without crossing a runway, and traffic never meets
			 * head-on. North: both ends lead from the arrival side (row 2) down to the terminal lanes (row 6).
			 * South: landed aircraft go west along row 23 and up the west end-around; the east end-around takes
			 * departures down to the south runways. */
			ops.push_back({0, 2, 0, 6, ONE_WAY});
			ops.push_back({59, 2, 59, 6, ONE_WAY});
			ops.push_back({59, 15, 59, 23, ONE_WAY});
			ops.push_back({58, 23, 1, 23, ONE_WAY});
			ops.push_back({0, 23, 0, 15, ONE_WAY});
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
			ops.push_back({35, 3, 35, 3, TWY});
			ops.push_back({35, 3, 35, 3, static_cast<uint8_t>(AIRPORT_TEMPLATE_DIR_OP | to_underlying(DiagDirection::NW))});
			ops.push_back({30, 3, 30, 3, static_cast<uint8_t>(AIRPORT_TEMPLATE_DIR_OP | to_underlying(DiagDirection::NW))});
			ops.push_back({60, 3, 60, 3, static_cast<uint8_t>(AIRPORT_TEMPLATE_DIR_OP | to_underlying(DiagDirection::NW))});
			ops.push_back({12, 1, 24, 1, CARGO_STAND});
			ops.push_back({8, 0, 30, 0, CARGO_BLDG});
			/* More cargo stands further along, not at the building, for the busy times. */
			ops.push_back({32, 1, 50, 1, CARGO_STAND});
			ops.push_back({2, 2, 2, 6, ONE_WAY});
			/* South cargo area, beyond the outermost south runway and its grass strip, on the loop that runs west
			 * to the end-around; one link from the runway, east of the stands. */
			ops.push_back({61, 27, 61, 31, ONE_WAY});
			ops.push_back({60, 31, 3, 31, ONE_WAY});
			ops.push_back({2, 31, 2, 27, ONE_WAY});
			ops.push_back({56, 30, 56, 30, TWY});
			ops.push_back({38, 32, 52, 32, CARGO_STAND});
			ops.push_back({36, 33, 58, 33, CARGO_BLDG});
			ops.push_back({20, 32, 36, 32, CARGO_STAND});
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
			/* Maintenance base out by the north cargo area: a big hangar, a door every other tile. */
			ops.push_back({52, 0, 59, 1, HGR});
			/* Holding ramps beside the cargo taxiways, just before the stands, where freighters wait for a stand. */
			ops.push_back({26, 1, 30, 1, HOLDPAD});
			ops.push_back({53, 32, 57, 32, HOLDPAD});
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
