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
			if (from_end >= 2 && from_end <= 4) DrawGroundSprite(SPR_MODAIRPORT_TYRE_MARKS + to_underlying(axis), PAL_NONE);
			break;
		}

		case AirportPiece::Taxiway:
			/* Centre lines towards every neighbour aircraft can reach, and hold-short bars before runways. */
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
				DrawGroundSprite(SPR_MODAIRPORT_TAXILINE + to_underlying(dir), PAL_NONE);
				if (p == AirportPiece::Runway) DrawGroundSprite(SPR_MODAIRPORT_HOLDSHORT + to_underlying(dir), PAL_NONE);
			}
			break;

		case AirportPiece::Gate:
			/* Cargo stands get their own markings. */
			if (GetGateType(tile) == GateType::Cargo) DrawGroundSprite(SPR_MODAIRPORT_CARGO_STAND, PAL_NONE);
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
	const uint8_t GATE = to_underlying(AirportPiece::Gate);
	const uint8_t HGR = to_underlying(AirportPiece::Hangar);
	const uint8_t TERM = to_underlying(AirportPiece::Terminal);
	const uint8_t CONC = to_underlying(AirportPiece::Concourse);
	const uint8_t CARGO_STAND = GATE | AIRPORT_PIECE_CARGO_FLAG;
	const uint8_t TOWER = TERM | (to_underlying(TerminalStyle::Tower) << AIRPORT_PIECE_STYLE_SHIFT);
	const uint8_t CARGO_BLDG = TERM | (to_underlying(TerminalStyle::CargoBuilding) << AIRPORT_PIECE_STYLE_SHIFT);

	std::vector<AirportTemplateOp> ops;
	switch (t) {
		case AirportTemplate::AtlantaStyle: {
			/* Inspired by Atlanta: two runway pairs north and south of a field of parallel concourses, a fifth
			 * runway further south; about a third of the real gates, so it fits a normal map. */
			width = 60;
			height = 26;
			const uint8_t L = 1, R = 58;
			const uint8_t connectors[] = {1, 9, 17, 25, 33, 41, 49, 58};
			/* Built from north to south, so every piece joins what is already there. */
			auto row = [&](uint8_t y, uint8_t piece) { ops.push_back({L, y, R, y, piece}); };
			auto links = [&](uint8_t y) { for (uint8_t x : connectors) ops.push_back({x, y, x, y, TWY}); };
			/* The arrival runways get an exit every four tiles, so landing aircraft clear them quickly. */
			const uint8_t extra_exits[] = {5, 13, 21, 29, 37, 45, 53};
			auto exits = [&](uint8_t y) { for (uint8_t x : extra_exits) ops.push_back({x, y, x, y, TWY}); };
			/* North pair: arrivals on the outer runway, departures on the inner one. */
			row(0, RWY); links(1); exits(1); row(2, TWY); links(3);
			row(4, RWY); links(5); row(6, TWY); row(7, TWY);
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
			/* Control tower. */
			ops.push_back({58, 8, 58, 8, TOWER});
			/* Remote stands on the apron east of the terminals, used when the gates are full; buses serve them. */
			ops.push_back({42, 8, 48, 8, GATE});
			ops.push_back({50, 8, 56, 8, GATE});
			/* South side: two lanes, then the south pair and a fifth runway. */
			row(14, TWY); row(15, TWY);
			for (uint8_t x : {50, 52, 54, 56}) ops.push_back({x, 13, x, 13, HGR});
			/* Cargo apron: stands on the lane, the cargo buildings behind them. */
			ops.push_back({42, 13, 48, 13, CARGO_STAND});
			ops.push_back({42, 12, 48, 12, CARGO_BLDG});
			links(16); row(17, RWY); links(18); row(19, TWY); links(20);
			row(21, RWY); links(22); row(23, TWY); links(24); exits(24); row(25, RWY);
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

		case AirportTemplate::LosAngelesStyle: {
			/* Inspired by Los Angeles: a runway pair north and south (outer ones land, inner ones take off) and
			 * a horseshoe of terminals between them, open to the east, with a cargo apron and hangars. */
			width = 56;
			height = 33;
			const uint8_t L = 1, R = 54;
			const uint8_t connectors[] = {1, 9, 17, 25, 33, 41, 49, 54};
			auto row = [&](uint8_t y, uint8_t piece) { ops.push_back({L, y, R, y, piece}); };
			auto links = [&](uint8_t y) { for (uint8_t x : connectors) ops.push_back({x, y, x, y, TWY}); };
			/* North runway pair. */
			row(0, RWY); links(1); row(2, TWY); links(3);
			row(4, RWY); links(5); row(6, TWY); row(7, TWY);
			/* Two-lane taxiways down the west and east sides of the terminal area. */
			ops.push_back({5, 8, 6, 26, TWY});
			ops.push_back({46, 8, 47, 26, TWY});
			/* North arm of the horseshoe: gates on the inside, along the inner taxiway. */
			ops.push_back({10, 8, 43, 8, TERM});
			ops.push_back({10, 9, 43, 9, GATE});
			ops.push_back({7, 10, 45, 10, TWY});
			/* West end: the international terminal. */
			ops.push_back({7, 12, 8, 20, TERM});
			ops.push_back({9, 12, 9, 20, GATE});
			ops.push_back({10, 11, 10, 21, TWY});
			ops.push_back({7, 22, 45, 22, TWY});
			ops.push_back({28, 11, 28, 11, TOWER});
			/* South arm: gates on the outside, along the south taxiways. */
			ops.push_back({12, 23, 43, 23, TERM});
			row(25, TWY); row(26, TWY);
			ops.push_back({12, 24, 43, 24, GATE});
			for (uint8_t x : {49, 51, 53}) ops.push_back({x, 24, x, 24, HGR});
			/* Cargo apron by the west taxiways. */
			ops.push_back({4, 12, 4, 20, CARGO_STAND});
			ops.push_back({3, 12, 3, 20, CARGO_BLDG});
			/* South runway pair. */
			links(27); row(28, RWY); links(29); row(30, TWY); links(31); row(32, RWY);
			break;
		}

		default:
			width = height = 0;
			break;
	}
	return ops;
}
