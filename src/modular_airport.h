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
#include "map_func.h"

/** The kinds of piece a modular airport is built from. Stored in the map, do not renumber. */
enum class AirportPiece : uint8_t {
	None    = 0, ///< Not a modular airport piece.
	Runway  = 1, ///< Runway; has an axis.
	Taxiway = 2, ///< Taxiway / apron; connects to all neighbouring pieces.
	Gate    = 3, ///< Gate (aircraft stand) where aircraft load and unload.
	Hangar  = 4, ///< Hangar; aircraft are bought, serviced and stored here. Has an entrance side.
	Terminal = 5, ///< Terminal building; not passable. Gates next to it get a jet bridge.
	Concourse = 6, ///< Concourse: building pieces that join into one long building; not passable. Gates next to it get a jet bridge.
	End,         ///< End marker.
};

/** What an aircraft is doing at a modular airport. Saved, do not renumber. */
enum class ModularPhase : uint8_t {
	None        = 0, ///< Not (yet) using a modular airport.
	Approach    = 1, ///< Flying to the final approach fix, or holding.
	Final       = 2, ///< Descending towards the runway threshold.
	Rollout     = 3, ///< Braking along the runway towards an exit.
	TaxiIn      = 4, ///< Taxiing to a gate.
	AtGate      = 5, ///< Parked at a gate (loading/unloading).
	TaxiOut     = 6, ///< Taxiing to the departure runway.
	TakeoffRoll = 7, ///< Accelerating along the runway.
	Climb       = 8, ///< Airborne, climbing away from the runway.
	InHangar    = 9, ///< Inside a hangar.
	TaxiToHangar = 10, ///< Taxiing to a hangar.
};

/** Look of a terminal piece. Stored in the map, do not renumber. */
enum class TerminalStyle : uint8_t {
	Terminal = 0, ///< Passenger terminal, with jet bridges to neighbouring gates.
	Tower = 1, ///< Control tower.
	CargoBuilding = 2, ///< Cargo terminal building.
	Landmark = 3, ///< A landmark building (see #AirportLandmark), stored in the direction bits.
};

/** Landmark buildings, for #TerminalStyle::Landmark. Stored in the map, do not renumber. */
enum class AirportLandmark : uint8_t {
	LaxTower = 0, ///< A tall control tower with a flared crown, like Los Angeles'.
	ThemeBuilding = 1, ///< A white saucer on crossed arches, like Los Angeles' Theme Building.
	FireStation = 2, ///< The airport fire station: its trucks meet aircraft that declare an emergency.
	HangarBody = 3, ///< Part of a big hangar without a door: its back, or the wall between two doors.
	End,
};

/** Command parameter: for a landmark, which one, in bits 3-4 of the piece byte. */
static constexpr uint8_t AIRPORT_PIECE_LANDMARK_SHIFT = 3;

/**
 * Is this the hangar of a municipal airport (owned by no company)? Every company may buy, keep and service
 * its aircraft there.
 * @param tile The tile.
 * @return True for such a hangar.
 */
bool IsMunicipalHangarTile(TileIndex tile);

/** Ready-made player-built airports. */
enum class AirportTemplate : uint8_t {
	AtlantaStyle, ///< Five parallel runways, seven concourses, cargo apron, hangars: a big hub.
	Regional, ///< One runway, a terminal with twelve gates, a cargo corner and a hangar.
	LosAngelesStyle, ///< Two pairs of parallel runways around a horseshoe of terminals with piers, like LAX.
	AtlantaNoCrossings, ///< Like AtlantaStyle, but landing on the inner runways and taking off from the outer ones: no runway crossings, long taxis.
	Midfield, ///< Two parallel runways, landing on one and taking off from the other, with two concourses between them: a big city's airport.
	Memphis, ///< Memphis (MEM), after the real airport.
	Louisville, ///< Louisville (SDF), after the real airport.
	Indianapolis, ///< Indianapolis (IND), after the real airport.
	Chicago, ///< Chicago O'Hare (ORD), after the real airport.
	DallasFortWorth, ///< Dallas/Fort Worth (DFW), after the real airport.
	Denver, ///< Denver (DEN), after the real airport.
	NewYorkJfk, ///< New York JFK, after the real airport.
	SanFrancisco, ///< San Francisco (SFO), after the real airport.
	Seattle, ///< Seattle-Tacoma (SEA), after the real airport.
	LasVegas, ///< Las Vegas Harry Reid (LAS), after the real airport.
	Orlando, ///< Orlando (MCO), after the real airport.
	Charlotte, ///< Charlotte Douglas (CLT), after the real airport.
	End,
};

/** Flag on the template number of #CmdBuildAirportTemplate: build it turned a quarter, its rows becoming columns (x and y swapped). */
static constexpr uint8_t AIRPORT_TEMPLATE_TRANSPOSED = 0x80;
/** Flag on the template number of #CmdBuildAirportTemplate: build it mirrored, east and west swapped (after turning). */
static constexpr uint8_t AIRPORT_TEMPLATE_MIRRORED = 0x40;

/** One step of building a ready-made airport: a rectangle of pieces, relative to its north corner. */
struct AirportTemplateOp {
	uint8_t x1, y1, x2, y2; ///< Rectangle (inclusive); runways must be one tile wide.
	uint8_t piece; ///< Piece, as passed to the build command (with cargo flag and style).
};

/** A template op with this piece value (plus the RunwayRole) sets the use of the runway at (x1, y1). */
static constexpr uint8_t AIRPORT_TEMPLATE_ROLE_OP = 0xF0;
/** A template op with this piece value builds a straight road from (x1, y1) to (x2, y2). */
static constexpr uint8_t AIRPORT_TEMPLATE_ROAD_OP = 0xE0;
/** A template op with this piece value builds drive-through bus stops from (x1, y1) to (x2, y2), joined to the airport. */
static constexpr uint8_t AIRPORT_TEMPLATE_BUS_OP = 0xE1;
/** Template op: make the taxiway tile at (x1, y1) one way, towards DiagDirection (piece & 3). */
static constexpr uint8_t AIRPORT_TEMPLATE_DIR_OP = 0xD0;

std::vector<AirportTemplateOp> GetAirportTemplate(AirportTemplate t, uint &width, uint &height);

/** Command parameter: terminal style, shifted into bits 5-6 of the piece byte. */
static constexpr uint8_t AIRPORT_PIECE_STYLE_SHIFT = 5;

/** Command parameter: on a taxiway, this style value builds a one-way taxiway in the direction of the drag. */
static constexpr TerminalStyle AIRPORT_PIECE_ONE_WAY_STYLE = TerminalStyle::Tower;
/** Command parameter: on a taxiway, this style value builds a de-icing pad. */
static constexpr TerminalStyle AIRPORT_PIECE_DEICING_STYLE = TerminalStyle::CargoBuilding;
/** Command parameter: on a taxiway, this style value builds a holding ramp. */
static constexpr TerminalStyle AIRPORT_PIECE_HOLDING_STYLE = TerminalStyle::Landmark;

/** Command parameter flag: build the cargo variant of a gate (a cargo stand). */
static constexpr uint8_t AIRPORT_PIECE_CARGO_FLAG = 0x80;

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
 *  bits 3..4 : hangar / terminal: direction of the entrance / front (DiagDirection)
 *  bit  5    : runway crossing: this runway tile belongs to runways along both axes
 *  bit  6    : taxiway: one-way; bits 3..4 then hold the direction of travel (DiagDirection)
 *  bits 4, 6 : runway (not a crossing): the use the player chose (RunwayRole; bit 4 low, bit 6 high)
 *  bit  5    : taxiway: a de-icing pad
 */

/** What a runway is used for. Stored in the map, do not renumber. */
enum class RunwayRole : uint8_t {
	Automatic = 0, ///< Decided by the airport's layout.
	Landing = 1, ///< Landings only.
	Takeoff = 2, ///< Takeoffs only.
	Both = 3, ///< Landings and takeoffs.
};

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
 * Is this runway tile a crossing of two runways?
 * @param t Tile to query.
 * @pre IsModularAirportTile(t)
 * @return \c true iff runways along both axes share this tile.
 */
inline bool IsRunwayCrossing(Tile t)
{
	assert(IsModularAirportTile(t));
	return GetAirportPiece(t) == AirportPiece::Runway && HasBit(t.m4(), 5);
}

/**
 * Turn a runway tile into a crossing of runways along both axes.
 * @param t Tile to change.
 * @pre IsModularAirportTile(t) && GetAirportPiece(t) == AirportPiece::Runway
 */
inline void MakeRunwayCrossing(Tile t)
{
	assert(IsModularAirportTile(t) && GetAirportPiece(t) == AirportPiece::Runway);
	SetBit(t.m4(), 5);
}

/**
 * Is \a t a runway tile, running along \a axis, of station \a sid?
 * @param t Tile to check.
 * @param sid Station.
 * @param axis Axis the runway must run along (crossings run along both).
 * @return \c true iff it is.
 */
inline bool IsRunwayAlong(TileIndex t, StationID sid, Axis axis)
{
	if (!IsValidTile(t) || !IsModularAirportTile(t) || GetStationIndex(t) != sid) return false;
	if (GetAirportPiece(t) != AirportPiece::Runway) return false;
	return GetRunwayAxis(t) == axis || IsRunwayCrossing(t);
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
 * The airline area of a gate: 0 for any airline, 1-3 for the vehicle group the airport set the area aside for.
 * @param t Gate tile.
 * @pre IsModularAirportTile(t) && GetAirportPiece(t) == AirportPiece::Gate
 * @return The area.
 */
inline uint8_t GetGateArea(Tile t)
{
	return GB(t.m4(), 5, 2);
}

/**
 * Set the airline area of a gate.
 * @param t Gate tile.
 * @param area 0 for any airline, else 1-3.
 * @pre IsModularAirportTile(t) && GetAirportPiece(t) == AirportPiece::Gate
 */
inline void SetGateArea(Tile t, uint8_t area)
{
	SB(t.m4(), 5, 2, area);
}

/**
 * Which landmark is this?
 * @param t Tile to query.
 * @pre IsModularAirportTile(t) && GetAirportPiece(t) == AirportPiece::Terminal && GetTerminalStyle(t) == TerminalStyle::Landmark
 * @return The landmark.
 */
inline AirportLandmark GetAirportLandmark(Tile t)
{
	assert(IsModularAirportTile(t));
	return static_cast<AirportLandmark>(GB(t.m4(), 3, 2));
}

/**
 * Get the side a hangar's entrance (or a terminal's front) faces.
 * @param t Tile to query.
 * @return The direction.
 */
inline DiagDirection GetAirportPieceDirection(Tile t)
{
	assert(IsModularAirportTile(t));
	return static_cast<DiagDirection>(GB(t.m4(), 3, 2));
}

/**
 * Make a tile a modular airport piece.
 * @param t Tile to change.
 * @param o Owner.
 * @param sid Station the piece belongs to.
 * @param piece The kind of piece.
 * @param axis Axis of a runway (ignored for other pieces).
 */
inline void MakeModularAirportTile(Tile t, Owner o, StationID sid, AirportPiece piece, Axis axis, DiagDirection dir = DiagDirection::NE, GateType gate_type = GateType::Passenger, TerminalStyle style = TerminalStyle::Terminal)
{
	MakeAirport(t, o, sid, 0, WaterClass::Invalid); // gfx 0 = APT_APRON, a harmless plain tile for code that looks at it.
	t.m4() = 0;
	SetBit(t.m4(), 7);
	SB(t.m4(), 0, 3, to_underlying(piece));
	if (piece == AirportPiece::Hangar || piece == AirportPiece::Terminal) {
		SB(t.m4(), 3, 2, to_underlying(dir));
		if (piece == AirportPiece::Terminal) SB(t.m4(), 5, 2, to_underlying(style));
	} else {
		SB(t.m4(), 3, 1, to_underlying(axis));
		SB(t.m4(), 4, 1, to_underlying(gate_type));
	}
}

/**
 * Get the look of a terminal piece.
 * @param t Tile to query.
 * @pre IsModularAirportTile(t) && GetAirportPiece(t) == AirportPiece::Terminal
 * @return The style.
 */
inline TerminalStyle GetTerminalStyle(Tile t)
{
	return static_cast<TerminalStyle>(GB(t.m4(), 5, 2));
}

/**
 * Can aircraft drive onto this piece at all?
 * @param piece The piece.
 * @return \c true for runways, taxiways, gates and hangars.
 */
inline bool IsTaxiablePiece(AirportPiece piece)
{
	return piece != AirportPiece::Terminal && piece != AirportPiece::Concourse && piece != AirportPiece::None;
}

/**
 * Is this piece a building that gates can attach a jet bridge to?
 * @param piece The piece.
 * @return \c true for terminals and concourses.
 */
inline bool IsTerminalBuilding(AirportPiece piece)
{
	return piece == AirportPiece::Terminal || piece == AirportPiece::Concourse;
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

/** A runway of a modular airport: a straight line of runway tiles. */
struct ModularRunway {
	TileIndex start; ///< End with the lowest coordinate.
	Axis axis;       ///< Axis along which the runway runs.
	uint length;     ///< Length in tiles.

	/**
	 * Get a tile of the runway.
	 * @param i Index counted from #start.
	 * @return The tile.
	 */
	TileIndex GetTile(uint i) const { return this->start + static_cast<int>(i) * TileOffsByAxis(this->axis); }

	/**
	 * Does the runway contain \a t?
	 * @param t Tile to check.
	 * @return \c true iff \a t is one of the runway's tiles.
	 */
	bool Contains(TileIndex t) const
	{
		if (this->axis == Axis::X) {
			return TileY(t) == TileY(this->start) && TileX(t) >= TileX(this->start) && TileX(t) < TileX(this->start) + this->length;
		}
		return TileX(t) == TileX(this->start) && TileY(t) >= TileY(this->start) && TileY(t) < TileY(this->start) + this->length;
	}
};

std::vector<ModularRunway> FindModularRunways(const struct Station *st);
void UpdateModularAirportHangars(struct Station *st);
std::optional<ModularRunway> FindModularRunwayAt(TileIndex tile, Axis axis);

void DrawModularAirportTile(TileInfo *ti);
void DrawModularApproachLights(const TileInfo *ti);

/**
 * Is this tile part of a hangar building: a hangar door, or a wall or back of a big hangar?
 * @param t Tile to query, of any kind.
 * @param sid The airport.
 * @return \c true for hangar parts.
 */
inline bool IsModularHangarPart(Tile t, StationID sid)
{
	if (!IsModularAirportTileOf(t, sid)) return false;
	if (GetAirportPiece(t) == AirportPiece::Hangar) return true;
	return GetAirportPiece(t) == AirportPiece::Terminal && GetTerminalStyle(t) == TerminalStyle::Landmark && GetAirportLandmark(t) == AirportLandmark::HangarBody;
}

/**
 * Is this hangar door part of a big hangar (joined to other hangar parts)?
 * @param t The hangar tile.
 * @param sid The airport.
 * @return \c true for a big hangar.
 */
inline bool IsModularBigHangar(Tile t, StationID sid)
{
	for (DiagDirection d : EnumRange(DiagDirection::End)) {
		TileIndex n = TileAddByDiagDir(t, d);
		if (IsValidTile(n) && IsModularHangarPart(n, sid)) return true;
	}
	return false;
}
extern bool _modular_show_build_markings;
bool IsModularApproachActive(TileIndex threshold, DiagDirection dir);
void MarkModularApproachActive(TileIndex threshold, DiagDirection dir);

/**
 * Is this taxiway one-way?
 * @param t Tile to query, a modular airport tile.
 * @return \c true iff it is a taxiway aircraft may only drive along in one direction.
 */
inline bool IsOneWayTaxiway(Tile t)
{
	assert(IsModularAirportTile(t));
	return GB(t.m4(), 0, 3) == to_underlying(AirportPiece::Taxiway) && HasBit(t.m4(), 6) && !HasBit(t.m4(), 5);
}

/**
 * Direction of travel on a one-way taxiway.
 * @param t Tile to query.
 * @pre IsOneWayTaxiway(t)
 * @return The direction aircraft drive in.
 */
inline DiagDirection GetOneWayDirection(Tile t)
{
	assert(IsOneWayTaxiway(t));
	return static_cast<DiagDirection>(GB(t.m4(), 3, 2));
}

/**
 * Make a taxiway one-way, or two-way again.
 * @param t Tile to change, a taxiway piece.
 * @param dir Direction of travel, or DiagDirection::Invalid for two-way.
 */
inline void SetOneWayTaxiway(Tile t, DiagDirection dir)
{
	assert(IsModularAirportTile(t));
	if (dir == DiagDirection::Invalid) {
		ClrBit(t.m4(), 6);
		SB(t.m4(), 3, 2, 0);
	} else {
		SetBit(t.m4(), 6);
		SB(t.m4(), 3, 2, to_underlying(dir));
	}
}

/**
 * What did the player choose to use this runway tile's runway for?
 * @param t Tile to query, a runway piece.
 * @return The role (automatic for crossings).
 */
inline RunwayRole GetRunwayTileRole(Tile t)
{
	assert(IsModularAirportTile(t));
	if (HasBit(t.m4(), 5)) return RunwayRole::Automatic; // A crossing belongs to two runways.
	return static_cast<RunwayRole>(GB(t.m4(), 4, 1) | (GB(t.m4(), 6, 1) << 1));
}

/**
 * Is this taxiway tile a de-icing pad?
 * @param t Tile to query, a modular airport tile.
 * @return \c true iff it is a de-icing pad.
 */
inline bool IsDeicingPad(Tile t)
{
	assert(IsModularAirportTile(t));
	return GB(t.m4(), 0, 3) == to_underlying(AirportPiece::Taxiway) && HasBit(t.m4(), 5) && !HasBit(t.m4(), 6);
}

/**
 * Is this taxiway tile a holding ramp, where departures wait out of the way when their gate is needed?
 * Stored as both the one-way and the de-icing bit set.
 * @param t Tile to query.
 * @pre IsModularAirportTile(t)
 * @return \c true for a holding ramp.
 */
inline bool IsHoldingPad(Tile t)
{
	assert(IsModularAirportTile(t));
	return GB(t.m4(), 0, 3) == to_underlying(AirportPiece::Taxiway) && HasBit(t.m4(), 5) && HasBit(t.m4(), 6);
}

/**
 * Make a taxiway tile a holding ramp, or not.
 * @param t Tile to change.
 * @param pad Whether it is a holding ramp.
 * @pre IsModularAirportTile(t)
 */
inline void SetHoldingPad(Tile t, bool pad)
{
	assert(IsModularAirportTile(t));
	if (!pad) {
		if (IsHoldingPad(t)) ClrBit(t.m4(), 5), ClrBit(t.m4(), 6);
		return;
	}
	SetBit(t.m4(), 5);
	SetBit(t.m4(), 6);
	SB(t.m4(), 3, 2, 0);
}

/**
 * Make a taxiway tile a de-icing pad, or a plain taxiway again.
 * @param t Tile to change, a taxiway piece.
 * @param pad Whether it is a de-icing pad.
 */
inline void SetDeicingPad(Tile t, bool pad)
{
	assert(IsModularAirportTile(t));
	AssignBit(t.m4(), 5, pad);
}

/**
 * Set the use of a runway tile.
 * @param t Tile to change, a runway piece that is not a crossing.
 * @param role The role.
 */
inline void SetRunwayTileRole(Tile t, RunwayRole role)
{
	assert(IsModularAirportTile(t));
	SB(t.m4(), 4, 1, to_underlying(role) & 1);
	SB(t.m4(), 6, 1, to_underlying(role) >> 1);
}

void ShowModularGateBoard(TileIndex tile);
void ShowModularAirportBoard(StationID st);

#endif /* MODULAR_AIRPORT_H */
