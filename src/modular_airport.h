/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file modular_airport.h Player-built (modular) airports: pieces placed tile by tile. */

#ifndef MODULAR_AIRPORT_H
#define MODULAR_AIRPORT_H

#include "station_map.h"
#include "tile_cmd.h"

/** The kinds of piece a modular airport is built from. Stored in the map, do not renumber. */
enum class AirportPiece : uint8_t {
	None    = 0, ///< Not a modular airport piece.
	Runway  = 1, ///< Runway; has an axis.
	Taxiway = 2, ///< Taxiway / apron; connects to all neighbouring pieces.
	Gate    = 3, ///< Gate (aircraft stand) where aircraft load and unload.
	End,         ///< End marker.
};

/** Type of gate; decides which aircraft may use it. Stored in the map, do not renumber. */
enum class GateType : uint8_t {
	Passenger = 0, ///< Passenger gate.
	Cargo     = 1, ///< Cargo stand (later version).
};

/*
 * Map layout for modular airport tiles (station tiles of type airport), byte m4:
 *  bit  7    : 1 = this airport tile is a modular airport piece
 *  bits 0..2 : AirportPiece
 *  bit  3    : runway axis (Axis::X / Axis::Y)
 *  bit  4    : gate type (GateType)
 */

/**
 * Is this airport tile a piece of a modular airport?
 * @param t Tile to check.
 * @return \c true iff it is a modular airport tile.
 */
inline bool IsModularAirportTile(Tile t)
{
	return IsAirportTile(t) && HasBit(t.m4(), 7);
}

/**
 * Get the kind of piece of a modular airport tile.
 * @param t Tile to query.
 * @pre IsModularAirportTile(t)
 * @return The piece.
 */
inline AirportPiece GetAirportPiece(Tile t)
{
	assert(IsModularAirportTile(t));
	return static_cast<AirportPiece>(GB(t.m4(), 0, 3));
}

/**
 * Get the axis of a runway piece.
 * @param t Tile to query.
 * @pre IsModularAirportTile(t) && GetAirportPiece(t) == AirportPiece::Runway
 * @return The axis of the runway.
 */
inline Axis GetRunwayAxis(Tile t)
{
	assert(IsModularAirportTile(t));
	return static_cast<Axis>(GB(t.m4(), 3, 1));
}

/**
 * Get the type of a gate piece.
 * @param t Tile to query.
 * @pre IsModularAirportTile(t) && GetAirportPiece(t) == AirportPiece::Gate
 * @return The gate type.
 */
inline GateType GetGateType(Tile t)
{
	assert(IsModularAirportTile(t));
	return static_cast<GateType>(GB(t.m4(), 4, 1));
}

/**
 * Make a tile a modular airport piece.
 * @param t Tile to change.
 * @param o Owner.
 * @param sid Station the piece belongs to.
 * @param piece The kind of piece.
 * @param axis Axis of a runway (ignored for other pieces).
 */
inline void MakeModularAirportTile(Tile t, Owner o, StationID sid, AirportPiece piece, Axis axis)
{
	MakeAirport(t, o, sid, 0, WaterClass::Invalid); // gfx 0 = APT_APRON, a harmless plain tile for code that looks at it.
	t.m4() = 0;
	SetBit(t.m4(), 7);
	SB(t.m4(), 0, 3, to_underlying(piece));
	SB(t.m4(), 3, 1, to_underlying(axis));
	SB(t.m4(), 4, 1, to_underlying(GateType::Passenger));
}

/**
 * Is \a t a modular airport piece of station \a sid?
 * @param t Tile to check.
 * @param sid Station to check against.
 * @return \c true iff the tile is a modular airport piece of that station.
 */
inline bool IsModularAirportTileOf(TileIndex t, StationID sid)
{
	return IsValidTile(t) && IsModularAirportTile(t) && GetStationIndex(t) == sid;
}

void DrawModularAirportTile(TileInfo *ti);

#endif /* MODULAR_AIRPORT_H */
