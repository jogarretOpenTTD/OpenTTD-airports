/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file aircraft.h Base for aircraft. */

#ifndef AIRCRAFT_H
#define AIRCRAFT_H

#include "station_map.h"
#include "vehicle_base.h"

/**
 * Base values for flight levels above ground level for 'normal' flight and holding patterns.
 * Due to speed and direction, the actual flight level may be higher.
 */
static constexpr int AIRCRAFT_MIN_FLYING_ALTITUDE = 120; ///< Minimum flying altitude above tile.
static constexpr int AIRCRAFT_MAX_FLYING_ALTITUDE = 360; ///< Maximum flying altitude above tile.
static constexpr int PLANE_HOLD_MAX_FLYING_ALTITUDE = 150; ///< holding flying altitude above tile of planes.
static constexpr int HELICOPTER_HOLD_MAX_FLYING_ALTITUDE = 184; ///< holding flying altitude above tile of helicopters.

struct Aircraft;

/** An aircraft can be one of those types. */
enum AircraftSubType : uint8_t {
	AIR_HELICOPTER = 0, ///< an helicopter
	AIR_AIRCRAFT   = 2, ///< an airplane
	AIR_SHADOW     = 4, ///< shadow of the aircraft
	AIR_ROTOR      = 6, ///< rotor of an helicopter
};

/** Flags for air vehicles; shared with disaster vehicles. */
enum class VehicleAirFlag : uint8_t {
	DestinationTooFar = 0, ///< Next destination is too far away.

	/* The next two flags are to prevent stair climbing of the aircraft. The idea is that the aircraft
	 * will ascend or descend multiple flight levels at a time instead of following the contours of the
	 * landscape at a fixed altitude. This only has effect when there are more than 15 height levels. */
	InMaximumHeightCorrection = 1, ///< The vehicle is currently lowering its altitude because it hit the upper bound.
	InMinimumHeightCorrection = 2, ///< The vehicle is currently raising its altitude because it hit the lower bound.

	HelicopterDirectDescent = 3, ///< The helicopter is descending directly at its destination (helipad or in front of hangar)
};

/** Bitset of \c VehicleAirFlag elements. */
using VehicleAirFlags = EnumBitSet<VehicleAirFlag, uint8_t>;

static const int ROTOR_Z_OFFSET         = 5;    ///< Z Offset between helicopter- and rotorsprite.

void HandleAircraftEnterHangar(Aircraft *v);
void GetAircraftSpriteSize(EngineID engine, uint &width, uint &height, int &xoffs, int &yoffs, EngineImageType image_type);
void UpdateAirplanesOnNewStation(const Station *st);
void UpdateAircraftCache(Aircraft *v, bool update_range = false);

void AircraftLeaveHangar(Aircraft *v, Direction exit_dir);
void AircraftNextAirportPos_and_Order(Aircraft *v);
bool ModularAircraftHoldsAtGate(const Aircraft *v, bool query = false);
/** Where an airport fire truck is: world pixel position and heading. */
struct ModularFireTruckView { int x, y; bool along_x; bool positive; };
void GetModularFireTrucks(std::vector<ModularFireTruckView> &out);
static constexpr uint MODULAR_LOADER_STEP_TICKS = 100; ///< Ticks between steps of a main-deck loader's lift.

struct ModularApronBusView {
	enum class Sprite : uint8_t { Bus, Tug, Cart, Container, Pallet, Empty };
	int x, y;
	Direction dir;
	Sprite sprite;
};
const std::vector<ModularApronBusView> &GetModularApronBusesAt(TileIndex t);

/** Operations of a player-built airport over the last 30 days. */
struct ModularAirportStats {
	uint landings; ///< Aircraft that landed.
	uint takeoffs; ///< Aircraft that took off.
	uint average_wait; ///< Average ticks from the start of the approach to touchdown.
	uint longest_wait; ///< Longest such wait, in ticks.
	uint busiest_day; ///< Most landings and takeoffs in a single day.
};
ModularAirportStats GetModularAirportStats(StationID st);

/** Is this a widebody (a heavy aircraft), for gates, hangars and jet bridges? */
bool IsModularWidebody(const Aircraft *v);
int GetModularServiceProgress(const Aircraft *v);
int GetModularTicksToNextWave(const struct Station *st);
void SetAircraftPosition(Aircraft *v, int x, int y, int z);

void GetAircraftFlightLevelBounds(const Vehicle *v, int *min, int *max);
template <class T>
int GetAircraftFlightLevel(T *v, bool takeoff = false);

/** Variables that are cached to improve performance and such. */
struct AircraftCache {
	uint32_t cached_max_range_sqr = 0; ///< Cached squared maximum range.
	uint16_t cached_max_range = 0; ///< Cached maximum range.
};

/**
 * Aircraft, helicopters, rotors and their shadows belong to this class.
 */
struct Aircraft final : public SpecializedVehicle<Aircraft, VehicleType::Aircraft> {
	uint16_t crashed_counter = 0; ///< Timer for handling crash animations.
	uint8_t pos = 0; ///< Next desired position of the aircraft.
	uint8_t previous_pos = 0; ///< Previous desired position of the aircraft.
	StationID targetairport = StationID::Invalid(); ///< Airport to go to next.
	uint8_t state = 0; ///< State of the airport. @see AirportMovementStates
	Direction last_direction = Direction::Invalid;
	uint8_t number_consecutive_turns = 0; ///< Protection to prevent the aircraft of making a lot of turns in order to reach a specific point.
	uint8_t turn_counter = 0; ///< Ticks between each turn to prevent > 45 degree turns.

	/* Player-built (modular) airports, see modular_airport.h. */
	uint8_t modular_phase = 0; ///< What the aircraft is doing at a modular airport (#ModularPhase).
	TileIndex modular_runway = INVALID_TILE; ///< Threshold tile of the runway used to land or take off.
	DiagDirection modular_runway_dir = DiagDirection::Invalid; ///< Direction of travel along that runway.
	TileIndex modular_target = INVALID_TILE; ///< Gate the aircraft is assigned to, or the runway exit while rolling out.
	TileIndex modular_next = INVALID_TILE; ///< Unused since savegame version 372; kept for loading older saves.
	std::vector<TileIndex> modular_path; ///< Reserved taxi route still to drive; the first entry is the tile being moved onto.
	uint8_t modular_hold = 0; ///< Holding pattern leg while waiting to land.
	uint16_t modular_wait = 0; ///< NOSAVE: Ticks spent waiting on the ground for the way to clear (watchdog).
	VehicleID modular_waits_for = VehicleID::Invalid(); ///< NOSAVE: The aircraft in the way while waiting (watchdog deadlock check).
	TileIndex modular_pushback_from = INVALID_TILE; ///< NOSAVE: Gate the aircraft is being pushed back from by a tug.
	uint64_t modular_hold_since = 0; ///< NOSAVE: When it parked on its holding ramp.
	uint64_t modular_ready_tick = 0; ///< NOSAVE: When it first asked to line up on its takeoff runway; first come, first served.
	TileIndex modular_door_tile = INVALID_TILE; ///< NOSAVE: Hangar door the aircraft is passing through, so it is redrawn open and then closed.
	uint8_t modular_line_checks = 0; ///< NOSAVE: Services at the gate since the last heavy check in a hangar.
	TileIndex modular_hold_pad = INVALID_TILE; ///< NOSAVE: Holding ramp the departure waits on, out of the way, when its gate was needed.
	uint8_t modular_hold_state = 0; ///< NOSAVE: 0 not holding; departures 1 heading for the holding ramp, 2 waiting on it; arrivals 3, 4 the same; into a hangar 5 heading for a ramp next to it, 6 waiting there, 7 done waiting, 8 inside for a heavy check.
	TileIndex modular_deice_pad = INVALID_TILE; ///< NOSAVE: De-icing pad the aircraft is heading for or standing on.
	uint16_t modular_deice_ticks = 0; ///< NOSAVE: Ticks left being sprayed on the pad.
	uint8_t modular_deice_state = 0; ///< NOSAVE: 0 not decided, 1 heading for a pad, 2 being sprayed, 3 done or not needed.
	TileIndex modular_face_tile = INVALID_TILE; ///< NOSAVE: The next tile on its way, so it can face along the taxiway while it waits.
	TileIndex modular_wait_tile = INVALID_TILE; ///< NOSAVE: The tile it waits to enter, so a long wait gets its turn at a merge.
	bool modular_emergency = false; ///< NOSAVE: Declared an emergency: lands first, fire trucks meet it.
	uint64_t modular_gate_ready = 0; ///< NOSAVE: When it was ready to leave its gate but had to wait for room on the taxiways; first come, first served.
	bool modular_wave_released = false; ///< NOSAVE: A departure wave let this aircraft go; it may still wait for a free taxiway (metering).
	VehicleAirFlags flags{}; ///< Aircraft flags. @see VehicleAirFlags

	AircraftCache acache{};

	Aircraft(VehicleID index) : SpecializedVehicleBase(index) {}
	/** We want to 'destruct' the right class. */
	~Aircraft() override { this->PreDestructor(); }

	void MarkDirty() override;
	void UpdateDeltaXY() override;
	ExpensesType GetExpenseType(bool income) const override { return income ? ExpensesType::AircraftRevenue : ExpensesType::AircraftRun; }
	bool IsPrimaryVehicle() const override                  { return this->IsNormalAircraft(); }
	void GetImage(Direction direction, EngineImageType image_type, VehicleSpriteSeq *result) const override;
	int GetDisplaySpeed() const override    { return this->cur_speed; }
	int GetDisplayMaxSpeed() const override { return this->vcache.cached_max_speed; }
	int GetSpeedOldUnits() const            { return this->vcache.cached_max_speed * 10 / 128; }
	int GetCurrentMaxSpeed() const override { return this->GetSpeedOldUnits(); }
	Money GetRunningCost() const override;

	bool IsInDepot() const override
	{
		assert(this->IsPrimaryVehicle());
		return this->vehstatus.Test(VehState::Hidden) && IsHangarTile(this->tile);
	}

	bool Tick() override;
	void OnNewCalendarDay() override;
	void OnNewEconomyDay() override;
	uint Crash(bool flooded = false) override;
	TileIndex GetOrderStationLocation(StationID station) override;
	TileIndex GetCargoTile() const override { return this->First()->tile; }
	ClosestDepot FindClosestDepot() override;

	/**
	 * Check if the aircraft type is a normal flying device; eg
	 * not a rotor or a shadow
	 * @return Returns true if the aircraft is a helicopter/airplane and
	 * false if it is a shadow or a rotor
	 */
	inline bool IsNormalAircraft() const
	{
		/* To be fully correct the commented out functionality is the proper one,
		 * but since value can only be 0 or 2, it is sufficient to only check <= 2
		 * return (this->subtype == AIR_HELICOPTER) || (this->subtype == AIR_AIRCRAFT); */
		return this->subtype <= AIR_AIRCRAFT;
	}

	/**
	 * Get the range of this aircraft.
	 * @return Range in tiles or 0 if unlimited range.
	 */
	uint16_t GetRange() const
	{
		return this->acache.cached_max_range;
	}
};

void GetRotorImage(const Aircraft *v, EngineImageType image_type, VehicleSpriteSeq *result);

Station *GetTargetAirportIfValid(const Aircraft *v);
void HandleMissingAircraftOrders(Aircraft *v);

#endif /* AIRCRAFT_H */
