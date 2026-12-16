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
			/* The base set's taxiway-line sprites include grass edges, so use plain apron for now.
			 * A proper centre-line overlay comes later. */
			return SPR_AIRPORT_APRON;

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
			if (from_end >= 1 && from_end <= 3) DrawGroundSprite(SPR_MODAIRPORT_TYRE_MARKS + to_underlying(axis), PAL_NONE);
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
