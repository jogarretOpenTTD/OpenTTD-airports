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
	TileIndex t = TileAddByDiagDir(tile, dir);
	return IsModularAirportTileOf(t, GetStationIndex(tile)) && GetAirportPiece(t) == AirportPiece::Runway && GetRunwayAxis(t) == axis;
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
			Axis axis = GetRunwayAxis(tile);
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

	DrawGroundSprite(GetModularAirportGroundSprite(ti->tile), PAL_NONE);
}
