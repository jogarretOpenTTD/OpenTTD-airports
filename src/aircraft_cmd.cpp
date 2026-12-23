/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file aircraft_cmd.cpp This file deals with aircraft and airport movements functionalities. */

#include "stdafx.h"
#include <map>
#include <set>
#include <deque>
#include <map>
#include "aircraft.h"
#include "roadstop_base.h"
#include "group.h"
#include "timer/timer_game_tick.h"
#include "viewport_func.h"
#include "texteff.hpp"
#include "modular_airport.h"
#include <queue>
#include "landscape.h"
#include "news_func.h"
#include "newgrf_engine.h"
#include "newgrf_sound.h"
#include "strings_func.h"
#include "command_func.h"
#include "window_func.h"
#include "timer/timer_game_calendar.h"
#include "timer/timer_game_economy.h"
#include "vehicle_func.h"
#include "sound_func.h"
#include "cheat_type.h"
#include "company_base.h"
#include "ai/ai.hpp"
#include "game/game.hpp"
#include "company_func.h"
#include "effectvehicle_func.h"
#include "station_base.h"
#include "station_func.h"
#include "engine_base.h"
#include "core/random_func.hpp"
#include "core/backup_type.hpp"
#include "zoom_func.h"
#include "disaster_vehicle.h"
#include "newgrf_airporttiles.h"
#include "framerate_type.h"
#include "aircraft_cmd.h"
#include "vehicle_cmd.h"
#include "script/api/script_event_types.hpp"

#include "widgets/vehicle_widget.h"

#include "table/strings.h"

#include "safeguards.h"

void Aircraft::UpdateDeltaXY()
{
	this->bounds = {{-1, -1, 0}, {2, 2, 0}, {}};

	switch (this->subtype) {
		default: NOT_REACHED();

		case AIR_AIRCRAFT:
		case AIR_HELICOPTER:
			switch (this->state) {
				default: break;
				case ENDTAKEOFF:
				case LANDING:
				case HELILANDING:
				case FLYING:
					/* Bounds are not centred on the aircraft. */
					this->bounds.extent.x = 24;
					this->bounds.extent.y = 24;
					break;
			}
			this->bounds.extent.z = 5;
			break;

		case AIR_SHADOW:
			this->bounds.extent.z = 1;
			this->bounds.origin = {};
			break;

		case AIR_ROTOR:
			this->bounds.extent.z = 1;
			break;
	}
}

static bool AirportMove(Aircraft *v, const AirportFTAClass *apc);
void ResetModularAirportState(Aircraft *v);
static bool AirportSetBlocks(Aircraft *v, const AirportFTA *current_pos, const AirportFTAClass *apc);
static bool AirportHasBlock(Aircraft *v, const AirportFTA *current_pos, const AirportFTAClass *apc);
static bool AirportFindFreeTerminal(Aircraft *v, const AirportFTAClass *apc);
static bool AirportFindFreeHelipad(Aircraft *v, const AirportFTAClass *apc);
static void CrashAirplane(Aircraft *v);

static const SpriteID _aircraft_sprite[] = {
	0x0EB5, 0x0EBD, 0x0EC5, 0x0ECD,
	0x0ED5, 0x0EDD, 0x0E9D, 0x0EA5,
	0x0EAD, 0x0EE5, 0x0F05, 0x0F0D,
	0x0F15, 0x0F1D, 0x0F25, 0x0F2D,
	0x0EED, 0x0EF5, 0x0EFD, 0x0F35,
	0x0E9D, 0x0EA5, 0x0EAD, 0x0EB5,
	0x0EBD, 0x0EC5
};

/** @copydoc IsValidImageIndex */
template <>
bool IsValidImageIndex<VehicleType::Aircraft>(uint8_t image_index)
{
	return image_index < lengthof(_aircraft_sprite);
}

/** Helicopter rotor animation states */
enum HelicopterRotorStates : uint8_t {
	HRS_ROTOR_STOPPED,
	HRS_ROTOR_MOVING_1,
	HRS_ROTOR_MOVING_2,
	HRS_ROTOR_MOVING_3,
};

/**
 * Find the nearest hangar to v
 * StationID::Invalid() is returned, if the company does not have any suitable
 * airports (like helipads only)
 * @param v vehicle looking for a hangar
 * @return the StationID if one is found, otherwise, StationID::Invalid()
 */
static StationID FindNearestHangar(const Aircraft *v)
{
	uint best = 0;
	StationID index = StationID::Invalid();
	TileIndex vtile = TileVirtXYClampedToMap(v->x_pos, v->y_pos);
	const AircraftVehicleInfo *avi = AircraftVehInfo(v->engine_type);
	uint max_range = v->acache.cached_max_range_sqr;

	/* Determine destinations where it's coming from and where it's heading to */
	const Station *last_dest = nullptr;
	const Station *next_dest = nullptr;
	if (max_range != 0) {
		if (v->current_order.IsType(OT_GOTO_STATION) ||
				(v->current_order.IsType(OT_GOTO_DEPOT) && !v->current_order.GetDepotActionType().Test(OrderDepotActionFlag::NearestDepot))) {
			last_dest = Station::GetIfValid(v->last_station_visited);
			next_dest = Station::GetIfValid(v->current_order.GetDestination().ToStationID());
		} else {
			last_dest = GetTargetAirportIfValid(v);
			std::vector<StationID> next_station;
			v->GetNextStoppingStation(next_station);
			if (!next_station.empty()) next_dest = Station::GetIfValid(next_station.back());
		}
	}

	for (const Station *st : Station::Iterate()) {
		if ((st->owner != v->owner && st->owner != OWNER_NONE) || !st->facilities.Test(StationFacility::Airport) || !st->airport.HasHangar()) continue;

		const AirportFTAClass *afc = st->airport.GetFTA();

		/* don't crash the plane if we know it can't land at the airport */
		if (afc->flags.Test(AirportFTAClass::Flag::ShortStrip) && (avi->subtype & AIR_FAST) && !_cheats.no_jetcrash.value) continue;

		/* the plane won't land at any helicopter station */
		if (!afc->flags.Test(AirportFTAClass::Flag::Airplanes) && (avi->subtype & AIR_CTOL)) continue;

		/* Check if our last and next destinations can be reached from the depot airport. */
		if (max_range != 0) {
			uint last_dist = (last_dest != nullptr && !last_dest->airport.IsEmpty()) ? DistanceSquare(st->airport.tile, last_dest->airport.tile) : 0;
			uint next_dist = (next_dest != nullptr && !next_dest->airport.IsEmpty()) ? DistanceSquare(st->airport.tile, next_dest->airport.tile) : 0;
			if (last_dist > max_range || next_dist > max_range) continue;
		}

		/* v->tile can't be used here, when aircraft is flying v->tile is set to 0 */
		uint distance = DistanceSquare(vtile, st->airport.tile);
		if (distance < best || index == StationID::Invalid()) {
			best = distance;
			index = st->index;
		}
	}
	return index;
}

void Aircraft::GetImage(Direction direction, EngineImageType image_type, VehicleSpriteSeq *result) const
{
	uint8_t spritenum = this->spritenum;

	if (IsCustomVehicleSpriteNum(spritenum)) {
		GetCustomVehicleSprite(this, direction, image_type, result);
		if (result->IsValid()) return;

		spritenum = this->GetEngine()->original_image_index;
	}

	assert(IsValidImageIndex<VehicleType::Aircraft>(spritenum));
	result->Set(to_underlying(direction) + _aircraft_sprite[spritenum]);
}

void GetRotorImage(const Aircraft *v, EngineImageType image_type, VehicleSpriteSeq *result)
{
	assert(v->subtype == AIR_HELICOPTER);

	const Aircraft *w = v->Next()->Next();
	if (IsCustomVehicleSpriteNum(v->spritenum)) {
		GetCustomRotorSprite(v, image_type, result);
		if (result->IsValid()) return;
	}

	/* Return standard rotor sprites if there are no custom sprites for this helicopter */
	result->Set(SPR_ROTOR_STOPPED + w->state);
}

static void GetAircraftIcon(EngineID engine, EngineImageType image_type, VehicleSpriteSeq *result)
{
	const Engine *e = Engine::Get(engine);
	uint8_t spritenum = e->VehInfo<AircraftVehicleInfo>().image_index;

	if (IsCustomVehicleSpriteNum(spritenum)) {
		GetCustomVehicleIcon(engine, Direction::W, image_type, result);
		if (result->IsValid()) return;

		spritenum = e->original_image_index;
	}

	assert(IsValidImageIndex<VehicleType::Aircraft>(spritenum));
	result->Set(to_underlying(Direction::W) + _aircraft_sprite[spritenum]);
}

void DrawAircraftEngine(int left, int right, int preferred_x, int y, EngineID engine, PaletteID pal, EngineImageType image_type)
{
	VehicleSpriteSeq seq;
	GetAircraftIcon(engine, image_type, &seq);

	Rect rect;
	seq.GetBounds(&rect);
	preferred_x = Clamp(preferred_x,
			left - UnScaleGUI(rect.left),
			right - UnScaleGUI(rect.right));

	seq.Draw(preferred_x, y, pal, pal == PALETTE_CRASH);

	if (!(AircraftVehInfo(engine)->subtype & AIR_CTOL)) {
		VehicleSpriteSeq rotor_seq;
		GetCustomRotorIcon(engine, image_type, &rotor_seq);
		if (!rotor_seq.IsValid()) rotor_seq.Set(SPR_ROTOR_STOPPED);
		rotor_seq.Draw(preferred_x, y - ScaleSpriteTrad(5), PAL_NONE, false);
	}
}

/**
 * Get the size of the sprite of an aircraft sprite heading west (used for lists).
 * @param engine The engine to get the sprite from.
 * @param[out] width The width of the sprite.
 * @param[out] height The height of the sprite.
 * @param[out] xoffs Number of pixels to shift the sprite to the right.
 * @param[out] yoffs Number of pixels to shift the sprite downwards.
 * @param image_type Context the sprite is used in.
 */
void GetAircraftSpriteSize(EngineID engine, uint &width, uint &height, int &xoffs, int &yoffs, EngineImageType image_type)
{
	VehicleSpriteSeq seq;
	GetAircraftIcon(engine, image_type, &seq);

	Rect rect;
	seq.GetBounds(&rect);

	width  = UnScaleGUI(rect.Width());
	height = UnScaleGUI(rect.Height());
	xoffs  = UnScaleGUI(rect.left);
	yoffs  = UnScaleGUI(rect.top);
}

/**
 * Build an aircraft.
 * @param flags    type of operation.
 * @param tile     tile of the depot where aircraft is built.
 * @param e        the engine to build.
 * @param[out] ret the vehicle that has been built.
 * @return the cost of this operation or an error.
 */
CommandCost CmdBuildAircraft(DoCommandFlags flags, TileIndex tile, const Engine *e, Vehicle **ret)
{
	const AircraftVehicleInfo *avi = &e->VehInfo<AircraftVehicleInfo>();
	const Station *st = Station::GetByTile(tile);

	/* Prevent building aircraft types at places which can't handle them */
	if (!CanVehicleUseStation(e->index, st)) return CMD_ERROR;

	/* Make sure all aircraft end up in the first tile of the hangar. */
	tile = st->airport.GetHangarTile(st->airport.GetHangarNum(tile));

	if (flags.Test(DoCommandFlag::Execute)) {
		Aircraft *v = Aircraft::Create(); // aircraft
		Aircraft *u = Aircraft::Create(); // shadow
		*ret = v;

		v->direction = Direction::SE;

		v->owner = u->owner = _current_company;

		v->tile = tile;

		uint x = TileX(tile) * TILE_SIZE + 5;
		uint y = TileY(tile) * TILE_SIZE + 3;

		v->x_pos = u->x_pos = x;
		v->y_pos = u->y_pos = y;

		u->z_pos = GetSlopePixelZ(x, y);
		v->z_pos = u->z_pos + 1;

		v->vehstatus = {VehState::Hidden, VehState::Stopped, VehState::DefaultPalette};
		u->vehstatus = {VehState::Hidden, VehState::Unclickable, VehState::Shadow};

		v->spritenum = avi->image_index;

		v->cargo_cap = avi->passenger_capacity;
		v->refit_cap = 0;
		u->refit_cap = 0;

		v->cargo_type = e->GetDefaultCargoType();
		assert(IsValidCargoType(v->cargo_type));

		CargoType mail = GetCargoTypeByLabel(CT_MAIL);
		if (IsValidCargoType(mail)) {
			u->cargo_type = mail;
			u->cargo_cap = avi->mail_capacity;
		}

		v->name.clear();
		v->last_station_visited = StationID::Invalid();
		v->last_loading_station = StationID::Invalid();

		v->acceleration = avi->acceleration;
		v->engine_type = e->index;
		u->engine_type = e->index;

		v->subtype = (avi->subtype & AIR_CTOL ? AIR_AIRCRAFT : AIR_HELICOPTER);
		v->UpdateDeltaXY();

		u->subtype = AIR_SHADOW;
		u->UpdateDeltaXY();

		v->reliability = e->reliability;
		v->reliability_spd_dec = e->reliability_spd_dec;
		v->max_age = e->GetLifeLengthInDays();

		v->pos = GetVehiclePosOnBuild(tile);

		v->state = HANGAR;
		v->previous_pos = v->pos;
		v->targetairport = GetStationIndex(tile);
		if (st->airport.modular) v->modular_phase = to_underlying(ModularPhase::InHangar);
		v->SetNext(u);

		v->SetServiceInterval(Company::Get(_current_company)->settings.vehicle.servint_aircraft);

		v->date_of_last_service = TimerGameEconomy::date;
		v->date_of_last_service_newgrf = TimerGameCalendar::date;
		v->build_year = u->build_year = TimerGameCalendar::year;

		v->sprite_cache.sprite_seq.Set(SPR_IMG_QUERY);
		u->sprite_cache.sprite_seq.Set(SPR_IMG_QUERY);

		v->random_bits = Random();
		u->random_bits = Random();

		v->vehicle_flags = {};
		if (e->flags.Test(EngineFlag::ExclusivePreview)) v->vehicle_flags.Set(VehicleFlag::BuiltAsPrototype);
		v->SetServiceIntervalIsPercent(Company::Get(_current_company)->settings.vehicle.servint_ispercent);

		v->InvalidateNewGRFCacheOfChain();

		v->cargo_cap = e->DetermineCapacity(v, &u->cargo_cap);

		v->InvalidateNewGRFCacheOfChain();

		UpdateAircraftCache(v, true);

		v->UpdatePosition();
		u->UpdatePosition();

		/* Aircraft with 3 vehicles (chopper)? */
		if (v->subtype == AIR_HELICOPTER) {
			Aircraft *w = Aircraft::Create();
			w->engine_type = e->index;
			w->direction = Direction::N;
			w->owner = _current_company;
			w->x_pos = v->x_pos;
			w->y_pos = v->y_pos;
			w->z_pos = v->z_pos + ROTOR_Z_OFFSET;
			w->vehstatus = {VehState::Hidden, VehState::Unclickable};
			w->spritenum = 0xFF;
			w->subtype = AIR_ROTOR;
			w->sprite_cache.sprite_seq.Set(SPR_ROTOR_STOPPED);
			w->random_bits = Random();
			/* Use rotor's air.state to store the rotor animation frame */
			w->state = HRS_ROTOR_STOPPED;
			w->UpdateDeltaXY();

			u->SetNext(w);
			w->UpdatePosition();
		}
	}

	return CommandCost();
}


ClosestDepot Aircraft::FindClosestDepot()
{
	const Station *st = GetTargetAirportIfValid(this);
	/* If the station is not a valid airport or if it has no hangars */
	if (st == nullptr || !CanVehicleUseStation(this, st) || !st->airport.HasHangar()) {
		/* the aircraft has to search for a hangar on its own */
		StationID station = FindNearestHangar(this);

		if (station == StationID::Invalid()) return ClosestDepot();

		st = Station::Get(station);
	}

	return ClosestDepot(st->xy, st->index);
}

static void CheckIfAircraftNeedsService(Aircraft *v)
{
	if (Company::Get(v->owner)->settings.vehicle.servint_aircraft == 0 || !v->NeedsAutomaticServicing()) return;
	if (v->IsChainInDepot()) {
		VehicleServiceInDepot(v);
		return;
	}

	/* When we're parsing conditional orders and the like
	 * we don't want to consider going to a depot too. */
	if (!v->current_order.IsType(OT_GOTO_DEPOT) && !v->current_order.IsType(OT_GOTO_STATION)) return;

	const Station *st = Station::Get(v->current_order.GetDestination().ToStationID());

	assert(st != nullptr);

	/* Player-built airports service aircraft at the gate (line maintenance): no hangar trip needed. */
	if (st->airport.modular && st->airport.HasHangar() && v->current_order.IsType(OT_GOTO_STATION)) return;

	/* only goto depot if the target airport has a depot */
	if (st->airport.HasHangar() && CanVehicleUseStation(v, st)) {
		v->current_order.MakeGoToDepot(st->index, OrderDepotTypeFlag::Service);
		SetWindowWidgetDirty(WindowClass::VehicleView, v->index, WID_VV_START_STOP);
	} else if (v->current_order.IsType(OT_GOTO_DEPOT)) {
		v->current_order.MakeDummy();
		SetWindowWidgetDirty(WindowClass::VehicleView, v->index, WID_VV_START_STOP);
	}
}

Money Aircraft::GetRunningCost() const
{
	const Engine *e = this->GetEngine();
	uint cost_factor = GetVehicleProperty(this, PROP_AIRCRAFT_RUNNING_COST_FACTOR, e->VehInfo<AircraftVehicleInfo>().running_cost);
	return GetPrice(Price::RunningAircraft, cost_factor, e->GetGRF());
}

/** Calendar day handler */
void Aircraft::OnNewCalendarDay()
{
	if (!this->IsNormalAircraft()) return;
	AgeVehicle(this);
}

/** Economy day handler */
void Aircraft::OnNewEconomyDay()
{
	if (!this->IsNormalAircraft()) return;
	EconomyAgeVehicle(this);

	if ((++this->day_counter & 7) == 0) DecreaseVehicleValue(this);

	CheckOrders(this);

	CheckVehicleBreakdown(this);
	CheckIfAircraftNeedsService(this);

	if (this->running_ticks == 0) return;

	CommandCost cost(ExpensesType::AircraftRun, this->GetRunningCost() * this->running_ticks / (CalendarTime::DAYS_IN_YEAR * Ticks::DAY_TICKS));

	this->profit_this_year -= cost.GetCost();
	this->running_ticks = 0;

	SubtractMoneyFromCompanyFract(this->owner, cost);

	SetWindowDirty(WindowClass::VehicleDetails, this->index);
	SetWindowClassesDirty(WindowClass::AircraftList);
}

static void HelicopterTickHandler(Aircraft *v)
{
	Aircraft *u = v->Next()->Next();

	if (u->vehstatus.Test(VehState::Hidden)) return;

	/* if true, helicopter rotors do not rotate. This should only be the case if a helicopter is
	 * loading/unloading at a terminal or stopped */
	if (v->current_order.IsType(OT_LOADING) || v->vehstatus.Test(VehState::Stopped)) {
		if (u->cur_speed != 0) {
			u->cur_speed++;
			if (u->cur_speed >= 0x80 && u->state == HRS_ROTOR_MOVING_3) {
				u->cur_speed = 0;
			}
		}
	} else {
		if (u->cur_speed == 0) {
			u->cur_speed = 0x70;
		}
		if (u->cur_speed >= 0x50) {
			u->cur_speed--;
		}
	}

	int tick = ++u->tick_counter;
	int spd = u->cur_speed >> 4;

	VehicleSpriteSeq seq;
	if (spd == 0) {
		u->state = HRS_ROTOR_STOPPED;
		GetRotorImage(v, EngineImageType::OnMap, &seq);
		if (u->sprite_cache.sprite_seq == seq) return;
	} else if (tick >= spd) {
		u->tick_counter = 0;
		u->state++;
		if (u->state > HRS_ROTOR_MOVING_3) u->state = HRS_ROTOR_MOVING_1;
		GetRotorImage(v, EngineImageType::OnMap, &seq);
	} else {
		return;
	}

	u->sprite_cache.sprite_seq = seq;

	u->UpdatePositionAndViewport();
}

/**
 * Set aircraft position.
 * @param v Aircraft to position.
 * @param x New X position.
 * @param y New y position.
 * @param z New z position.
 */
void SetAircraftPosition(Aircraft *v, int x, int y, int z)
{
	v->x_pos = x;
	v->y_pos = y;
	v->z_pos = z;

	v->UpdatePosition();
	v->UpdateViewport(true, false);
	if (v->subtype == AIR_HELICOPTER) {
		GetRotorImage(v, EngineImageType::OnMap, &v->Next()->Next()->sprite_cache.sprite_seq);
	}

	Aircraft *u = v->Next();

	int safe_x = Clamp(x, 0, Map::MaxX() * TILE_SIZE);
	int safe_y = Clamp(y - 1, 0, Map::MaxY() * TILE_SIZE);
	u->x_pos = x;
	u->y_pos = y - ((v->z_pos - GetSlopePixelZ(safe_x, safe_y)) >> 3);

	safe_y = Clamp(u->y_pos, 0, Map::MaxY() * TILE_SIZE);
	u->z_pos = GetSlopePixelZ(safe_x, safe_y);
	u->sprite_cache.sprite_seq.CopyWithoutPalette(v->sprite_cache.sprite_seq); // the shadow is never coloured

	u->UpdatePositionAndViewport();

	u = u->Next();
	if (u != nullptr) {
		u->x_pos = x;
		u->y_pos = y;
		u->z_pos = z + ROTOR_Z_OFFSET;

		u->UpdatePositionAndViewport();
	}
}

/**
 * Handle Aircraft specific tasks when an Aircraft enters a hangar
 * @param *v Vehicle that enters the hangar
 */
void HandleAircraftEnterHangar(Aircraft *v)
{
	v->subspeed = 0;
	v->progress = 0;

	Aircraft *u = v->Next();
	u->vehstatus.Set(VehState::Hidden);
	u = u->Next();
	if (u != nullptr) {
		u->vehstatus.Set(VehState::Hidden);
		u->cur_speed = 0;
	}

	SetAircraftPosition(v, v->x_pos, v->y_pos, v->z_pos);
}

static void PlayAircraftSound(const Vehicle *v)
{
	if (!PlayVehicleSound(v, VehicleSoundEvent::Start)) {
		SndPlayVehicleFx(AircraftVehInfo(v->engine_type)->sfx, v);
	}
}


/**
 * Update cached values of an aircraft.
 * Currently caches callback 36 max speed.
 * @param v Vehicle
 * @param update_range Update the aircraft range.
 */
void UpdateAircraftCache(Aircraft *v, bool update_range)
{
	uint max_speed = GetVehicleProperty(v, PROP_AIRCRAFT_SPEED, 0);
	if (max_speed != 0) {
		/* Convert from original units to km-ish/h */
		max_speed = (max_speed * 128) / 10;

		v->vcache.cached_max_speed = max_speed;
	} else {
		/* Use the default max speed of the vehicle. */
		v->vcache.cached_max_speed = AircraftVehInfo(v->engine_type)->max_speed;
	}

	/* Update cargo aging period. */
	v->vcache.cached_cargo_age_period = GetVehicleProperty(v, PROP_AIRCRAFT_CARGO_AGE_PERIOD, EngInfo(v->engine_type)->cargo_age_period);
	Aircraft *u = v->Next(); // Shadow for mail
	u->vcache.cached_cargo_age_period = GetVehicleProperty(u, PROP_AIRCRAFT_CARGO_AGE_PERIOD, EngInfo(u->engine_type)->cargo_age_period);

	/* Update aircraft range. */
	if (update_range) {
		v->acache.cached_max_range = Engine::Get(v->engine_type)->GetRange();
		/* Squared it now so we don't have to do it later all the time. */
		v->acache.cached_max_range_sqr = v->acache.cached_max_range * v->acache.cached_max_range;
	}
}


/**
 * Special velocities for aircraft
 */
static constexpr uint16_t SPEED_LIMIT_TAXI = 50; ///< Maximum speed of an aircraft while taxiing
static constexpr uint16_t SPEED_LIMIT_APPROACH = 230; ///< Maximum speed of an aircraft on finals
static constexpr uint16_t SPEED_LIMIT_BROKEN = 320; ///< Maximum speed of an aircraft that is broken
static constexpr uint16_t SPEED_LIMIT_ROLLOUT = 400; ///< Player-built airports: speed while rolling out towards a far exit
static constexpr uint16_t SPEED_LIMIT_HOLD = 425; ///< Maximum speed of an aircraft that flies the holding pattern
static constexpr uint16_t SPEED_LIMIT_NONE = UINT16_MAX; ///< No environmental speed limit. Speed limit is type dependent

/**
 * Sets the new speed for an aircraft
 * @param v The vehicle for which the speed should be obtained
 * @param speed_limit The maximum speed the vehicle may have.
 * @param hard_limit If true, the limit is directly enforced, otherwise the plane is slowed down gradually
 * @return The number of position updates needed within the tick
 */
static int UpdateAircraftSpeed(Aircraft *v, uint speed_limit = SPEED_LIMIT_NONE, bool hard_limit = true)
{
	/**
	 * 'acceleration' has the unit 3/8 mph/tick. This function is called twice per tick.
	 * So the speed amount we need to accelerate is:
	 *     acceleration * 3 / 16 mph = acceleration * 3 / 16 * 16 / 10 km-ish/h
	 *                               = acceleration * 3 / 10 * 256 * (km-ish/h / 256)
	 *                               ~ acceleration * 77 (km-ish/h / 256)
	 */
	uint spd = v->acceleration * 77;
	uint8_t t;

	/* Adjust speed limits by plane speed factor to prevent taxiing
	 * and take-off speeds being too low. */
	speed_limit *= _settings_game.vehicle.plane_speed;

	/* adjust speed for broken vehicles */
	if (v->vehstatus.Test(VehState::AircraftBroken)) {
		if (SPEED_LIMIT_BROKEN < speed_limit) hard_limit = false;
		speed_limit = std::min<uint>(speed_limit, SPEED_LIMIT_BROKEN);
	}

	if (v->vcache.cached_max_speed < speed_limit) {
		if (v->cur_speed < speed_limit) hard_limit = false;
		speed_limit = v->vcache.cached_max_speed;
	}

	v->subspeed = (t = v->subspeed) + (uint8_t)spd;

	/* Aircraft's current speed is used twice so that very fast planes are
	 * forced to slow down rapidly in the short distance needed. The magic
	 * value 16384 was determined to give similar results to the old speed/48
	 * method at slower speeds. This also results in less reduction at slow
	 * speeds to that aircraft do not get to taxi speed straight after
	 * touchdown. */
	if (!hard_limit && v->cur_speed > speed_limit) {
		speed_limit = v->cur_speed - std::max(1, ((v->cur_speed * v->cur_speed) / 16384) / _settings_game.vehicle.plane_speed);
	}

	spd = std::min(v->cur_speed + (spd >> 8) + (v->subspeed < t), speed_limit);

	/* updates statusbar only if speed have changed to save CPU time */
	if (spd != v->cur_speed) {
		v->cur_speed = spd;
		SetWindowWidgetDirty(WindowClass::VehicleView, v->index, WID_VV_START_STOP);
	}

	/* Adjust distance moved by plane speed setting */
	if (_settings_game.vehicle.plane_speed > 1) spd /= _settings_game.vehicle.plane_speed;

	/* Convert direction-independent speed into direction-dependent speed. (old movement method) */
	spd = v->GetOldAdvanceSpeed(spd);

	spd += v->progress;
	v->progress = (uint8_t)spd;
	return spd >> 8;
}

/**
 * Get the tile height below the aircraft.
 * This function is needed because aircraft can leave the mapborders.
 *
 * @param v The vehicle to get the height for.
 * @return The height in pixels from 'z_pos' 0.
 */
int GetTileHeightBelowAircraft(const Vehicle *v)
{
	int safe_x = Clamp(v->x_pos, 0, Map::MaxX() * TILE_SIZE);
	int safe_y = Clamp(v->y_pos, 0, Map::MaxY() * TILE_SIZE);
	return TileHeight(TileVirtXY(safe_x, safe_y)) * TILE_HEIGHT;
}

/**
 * Get the 'flight level' bounds, in pixels from 'z_pos' 0 for a particular
 * vehicle for normal flight situation.
 * When the maximum is reached the vehicle should consider descending.
 * When the minimum is reached the vehicle should consider ascending.
 *
 * @param v              The vehicle to get the flight levels for.
 * @param[out] min_level The minimum bounds for flight level.
 * @param[out] max_level The maximum bounds for flight level.
 */
void GetAircraftFlightLevelBounds(const Vehicle *v, int *min_level, int *max_level)
{
	int base_altitude = GetTileHeightBelowAircraft(v);
	if (v->type == VehicleType::Aircraft && Aircraft::From(v)->subtype == AIR_HELICOPTER) {
		base_altitude += HELICOPTER_HOLD_MAX_FLYING_ALTITUDE - PLANE_HOLD_MAX_FLYING_ALTITUDE;
	}

	/* Make sure eastbound and westbound planes do not "crash" into each
	 * other by providing them with vertical separation
	 */
	switch (v->direction) {
		case Direction::N:
		case Direction::NE:
		case Direction::E:
		case Direction::SE:
			base_altitude += 10;
			break;

		default: break;
	}

	/* Make faster planes fly higher so that they can overtake slower ones */
	base_altitude += std::min(20 * (v->vcache.cached_max_speed / 200) - 90, 0);

	if (min_level != nullptr) *min_level = base_altitude + AIRCRAFT_MIN_FLYING_ALTITUDE;
	if (max_level != nullptr) *max_level = base_altitude + AIRCRAFT_MAX_FLYING_ALTITUDE;
}

/**
 * Gets the maximum 'flight level' for the holding pattern of the aircraft,
 * in pixels 'z_pos' 0, depending on terrain below.
 *
 * @param v The aircraft that may or may not need to decrease its altitude.
 * @return Maximal aircraft holding altitude, while in normal flight, in pixels.
 */
int GetAircraftHoldMaxAltitude(const Aircraft *v)
{
	int tile_height = GetTileHeightBelowAircraft(v);

	return tile_height + ((v->subtype == AIR_HELICOPTER) ? HELICOPTER_HOLD_MAX_FLYING_ALTITUDE : PLANE_HOLD_MAX_FLYING_ALTITUDE);
}

template <class T>
int GetAircraftFlightLevel(T *v, bool takeoff)
{
	/* Aircraft is in flight. We want to enforce it being somewhere
	 * between the minimum and the maximum allowed altitude. */
	int aircraft_min_altitude;
	int aircraft_max_altitude;
	GetAircraftFlightLevelBounds(v, &aircraft_min_altitude, &aircraft_max_altitude);
	int aircraft_middle_altitude = (aircraft_min_altitude + aircraft_max_altitude) / 2;

	/* If those assumptions would be violated, aircraft would behave fairly strange. */
	assert(aircraft_min_altitude < aircraft_middle_altitude);
	assert(aircraft_middle_altitude < aircraft_max_altitude);

	int z = v->z_pos;
	if (z < aircraft_min_altitude ||
			(v->flags.Test(VehicleAirFlag::InMinimumHeightCorrection) && z < aircraft_middle_altitude)) {
		/* Ascend. And don't fly into that mountain right ahead.
		 * And avoid our aircraft become a stairclimber, so if we start
		 * correcting altitude, then we stop correction not too early. */
		v->flags.Set(VehicleAirFlag::InMinimumHeightCorrection);
		z += takeoff ? 2 : 1;
	} else if (!takeoff && (z > aircraft_max_altitude ||
			(v->flags.Test(VehicleAirFlag::InMaximumHeightCorrection) && z > aircraft_middle_altitude))) {
		/* Descend lower. You are an aircraft, not an space ship.
		 * And again, don't stop correcting altitude too early. */
		v->flags.Set(VehicleAirFlag::InMaximumHeightCorrection);
		z--;
	} else if (v->flags.Test(VehicleAirFlag::InMinimumHeightCorrection) && z >= aircraft_middle_altitude) {
		/* Now, we have corrected altitude enough. */
		v->flags.Reset(VehicleAirFlag::InMinimumHeightCorrection);
	} else if (v->flags.Test(VehicleAirFlag::InMaximumHeightCorrection) && z <= aircraft_middle_altitude) {
		/* Now, we have corrected altitude enough. */
		v->flags.Reset(VehicleAirFlag::InMaximumHeightCorrection);
	}

	return z;
}

template int GetAircraftFlightLevel(DisasterVehicle *v, bool takeoff);
template int GetAircraftFlightLevel(Aircraft *v, bool takeoff);

/**
 * Find the entry point to an airport depending on direction which
 * the airport is being approached from. Each airport can have up to
 * four entry points for its approach system so that approaching
 * aircraft do not fly through each other or are forced to do 180
 * degree turns during the approach. The arrivals are grouped into
 * four sectors dependent on the DiagDirection from which the airport
 * is approached.
 *
 * @param v   The vehicle that is approaching the airport
 * @param apc The Airport Class being approached.
 * @param rotation The rotation of the airport.
 * @return   The index of the entry point
 */
static uint8_t AircraftGetEntryPoint(const Aircraft *v, const AirportFTAClass *apc, Direction rotation)
{
	assert(v != nullptr);
	assert(apc != nullptr);

	/* In the case the station doesn't exit anymore, set target tile 0.
	 * It doesn't hurt much, aircraft will go to next order, nearest hangar
	 * or it will simply crash in next tick */
	TileIndex tile{};

	const Station *st = Station::GetIfValid(v->targetairport);
	if (st != nullptr) {
		/* Make sure we don't go to INVALID_TILE if the airport has been removed. */
		tile = !st->airport.IsEmpty() ? st->airport.tile : st->xy;
	}

	int delta_x = v->x_pos - TileX(tile) * TILE_SIZE;
	int delta_y = v->y_pos - TileY(tile) * TILE_SIZE;

	DiagDirection dir;
	if (abs(delta_y) < abs(delta_x)) {
		/* We are northeast or southwest of the airport */
		dir = delta_x < 0 ? DiagDirection::NE : DiagDirection::SW;
	} else {
		/* We are northwest or southeast of the airport */
		dir = delta_y < 0 ? DiagDirection::NW : DiagDirection::SE;
	}
	dir = ChangeDiagDir(dir, DiagDirDifference(DiagDirection::NE, DirToDiagDir(rotation)));
	return apc->entry_points[to_underlying(dir)];
}


static void MaybeCrashAirplane(Aircraft *v);

/**
 * Controls the movement of an aircraft. This function actually moves the vehicle
 * on the map and takes care of minor things like sound playback.
 * @todo    De-mystify the cur_speed values for helicopter rotors.
 * @param v The vehicle that is moved. Must be the first vehicle of the chain
 * @return  Whether the position requested by the State Machine has been reached
 */
static bool AircraftController(Aircraft *v, const AirportMovingData *target = nullptr)
{
	/* nullptr if station is invalid */
	const Station *st = Station::GetIfValid(v->targetairport);
	/* INVALID_TILE if there is no station */
	TileIndex tile = INVALID_TILE;
	Direction rotation = Direction::N;
	uint size_x = 1, size_y = 1;
	if (st != nullptr) {
		if (!st->airport.IsEmpty()) {
			tile = st->airport.tile;
			rotation = st->airport.rotation;
			size_x = st->airport.w;
			size_y = st->airport.h;
		} else {
			tile = st->xy;
		}
	}
	/* DUMMY if there is no station or no airport */
	const AirportFTAClass *afc = tile == INVALID_TILE ? GetAirport(AT_DUMMY) : st->airport.GetFTA();

	/* prevent going to INVALID_TILE if airport is deleted. */
	if (st == nullptr || st->airport.IsEmpty()) {
		/* Jump into our "holding pattern" state machine if possible */
		if (v->pos >= afc->nofelements) {
			v->pos = v->previous_pos = AircraftGetEntryPoint(v, afc, Direction::N);
		} else if (v->targetairport != v->current_order.GetDestination()) {
			/* If not possible, just get out of here fast */
			v->state = FLYING;
			UpdateAircraftCache(v);
			AircraftNextAirportPos_and_Order(v);
			/* get aircraft back on running altitude */
			SetAircraftPosition(v, v->x_pos, v->y_pos, GetAircraftFlightLevel(v));
			return false;
		}
	}

	/* Get airport moving data; player-built airports pass their own target, relative to the airport's north tile. */
	const AirportMovingData amd = (target != nullptr) ? *target : RotateAirportMovingData(afc->MovingData(v->pos), rotation, size_x, size_y);

	int x = TileX(tile) * TILE_SIZE;
	int y = TileY(tile) * TILE_SIZE;

	/* Helicopter raise */
	if (amd.flags.Test(AirportMovingDataFlag::HeliRaise)) {
		Aircraft *u = v->Next()->Next();

		/* Make sure the rotors don't rotate too fast */
		if (u->cur_speed > 32) {
			v->cur_speed = 0;
			if (--u->cur_speed == 32) {
				if (!PlayVehicleSound(v, VehicleSoundEvent::Start)) {
					SoundID sfx = AircraftVehInfo(v->engine_type)->sfx;
					/* For compatibility with old NewGRF we ignore the sfx property, unless a NewGRF-defined sound is used.
					 * The baseset has only one helicopter sound, so this only limits using plane or cow sounds. */
					if (sfx < ORIGINAL_SAMPLE_COUNT) sfx = SND_18_TAKEOFF_HELICOPTER;
					SndPlayVehicleFx(sfx, v);
				}
			}
		} else {
			u->cur_speed = 32;
			int count = UpdateAircraftSpeed(v);
			if (count > 0) {
				v->tile = TileIndex{};

				int z_dest;
				GetAircraftFlightLevelBounds(v, &z_dest, nullptr);

				/* Reached altitude? */
				if (v->z_pos >= z_dest) {
					v->cur_speed = 0;
					return true;
				}
				SetAircraftPosition(v, v->x_pos, v->y_pos, std::min(v->z_pos + count, z_dest));
			}
		}
		return false;
	}

	/* Helicopter landing. */
	if (amd.flags.Test(AirportMovingDataFlag::HeliLower)) {
		v->flags.Set(VehicleAirFlag::HelicopterDirectDescent);

		if (st == nullptr) {
			v->state = FLYING;
			UpdateAircraftCache(v);
			AircraftNextAirportPos_and_Order(v);
			return false;
		}

		/* Vehicle is now at the airport.
		 * Helicopter has arrived at the target landing pad, so the current position is also where it should land.
		 * Except for Oilrigs which are special due to being a 1x1 station, and helicopters land outside it. */
		if (st->airport.type != AT_OILRIG) {
			x = v->x_pos;
			y = v->y_pos;
			tile = TileVirtXY(x, y);
		}
		v->tile = tile;

		/* Find altitude of landing position. */
		int z = GetSlopePixelZ(x, y) + 1 + afc->delta_z;

		if (z == v->z_pos) {
			Vehicle *u = v->Next()->Next();

			/*  Increase speed of rotors. When speed is 80, we've landed. */
			if (u->cur_speed >= 80) {
				v->flags.Reset(VehicleAirFlag::HelicopterDirectDescent);
				return true;
			}
			u->cur_speed += 4;
		} else {
			int count = UpdateAircraftSpeed(v);
			if (count > 0) {
				if (v->z_pos > z) {
					SetAircraftPosition(v, v->x_pos, v->y_pos, std::max(v->z_pos - count, z));
				} else {
					SetAircraftPosition(v, v->x_pos, v->y_pos, std::min(v->z_pos + count, z));
				}
			}
		}
		return false;
	}

	/* Get distance from destination pos to current pos. */
	uint dist = abs(x + amd.x - v->x_pos) + abs(y + amd.y - v->y_pos);

	/* Need exact position? */
	if (!amd.flags.Test(AirportMovingDataFlag::ExactPosition) && dist <= (amd.flags.Test(AirportMovingDataFlag::SlowTurn) ? 8U : 4U)) return true;

	/* At final pos? */
	if (dist == 0) {
		/* Change direction smoothly to final direction. */
		DirDiff dirdiff = DirDifference(amd.direction, v->direction);
		/* if distance is 0, and plane points in right direction, no point in calling
		 * UpdateAircraftSpeed(). So do it only afterwards */
		if (dirdiff == DirDiff::Same) {
			v->cur_speed = 0;
			return true;
		}

		if (!UpdateAircraftSpeed(v, SPEED_LIMIT_TAXI)) return false;

		v->direction = ChangeDir(v->direction, LimitDirDiff(dirdiff));
		v->cur_speed >>= 1;

		SetAircraftPosition(v, v->x_pos, v->y_pos, v->z_pos);
		return false;
	}

	if (amd.flags.Test(AirportMovingDataFlag::Brake) && !amd.flags.Test(AirportMovingDataFlag::Rollout) && v->cur_speed > SPEED_LIMIT_TAXI * _settings_game.vehicle.plane_speed) {
		MaybeCrashAirplane(v);
		if (v->vehstatus.Test(VehState::Crashed)) return false;
	}

	uint speed_limit = SPEED_LIMIT_TAXI;
	bool hard_limit = true;

	if (amd.flags.Test(AirportMovingDataFlag::NoSpeedClamp)) {
		speed_limit = SPEED_LIMIT_NONE;
	}
	if (amd.flags.Test(AirportMovingDataFlag::Hold)) {
		speed_limit = SPEED_LIMIT_HOLD;
		hard_limit = false;
	}
	if (amd.flags.Test(AirportMovingDataFlag::Land)) {
		speed_limit = SPEED_LIMIT_APPROACH;
		hard_limit = false;
	}
	if (amd.flags.Test(AirportMovingDataFlag::Brake)) {
		speed_limit = amd.flags.Test(AirportMovingDataFlag::Rollout) ? SPEED_LIMIT_ROLLOUT : SPEED_LIMIT_TAXI;
		hard_limit = false;
	}

	int count = UpdateAircraftSpeed(v, speed_limit, hard_limit);
	if (count == 0) return false;

	/* If the plane will be a few subpixels away from the destination after
	 * this movement loop, start nudging it towards the exact position for
	 * the whole loop. Otherwise, heavily depending on the speed of the plane,
	 * it is possible we totally overshoot the target, causing the plane to
	 * make a loop, and trying again, and again, and again .. */
	bool nudge_towards_target = static_cast<uint>(count) + 3 > dist;

	if (v->turn_counter != 0) v->turn_counter--;

	do {

		GetNewVehiclePosResult gp;

		if (nudge_towards_target || amd.flags.Test(AirportMovingDataFlag::Land)) {
			/* move vehicle one pixel towards target */
			gp.x = (v->x_pos != (x + amd.x)) ?
					v->x_pos + ((x + amd.x > v->x_pos) ? 1 : -1) :
					v->x_pos;
			gp.y = (v->y_pos != (y + amd.y)) ?
					v->y_pos + ((y + amd.y > v->y_pos) ? 1 : -1) :
					v->y_pos;

			/* Oilrigs must keep v->tile as st->airport.tile, since the landing pad is in a non-airport tile */
			gp.new_tile = (st->airport.type == AT_OILRIG) ? st->airport.tile : TileVirtXY(gp.x, gp.y);

		} else {

			/* Turn. Do it slowly if in the air. */
			Direction newdir = GetDirectionTowards(v, x + amd.x, y + amd.y);
			if (newdir != v->direction) {
				if (amd.flags.Test(AirportMovingDataFlag::SlowTurn) && v->number_consecutive_turns < 8 && v->subtype == AIR_AIRCRAFT) {
					if (v->turn_counter == 0 || newdir == v->last_direction) {
						if (newdir == v->last_direction) {
							v->number_consecutive_turns = 0;
						} else {
							v->number_consecutive_turns++;
						}
						v->turn_counter = 2 * _settings_game.vehicle.plane_speed;
						v->last_direction = v->direction;
						v->direction = newdir;
					}

					/* Move vehicle. */
					gp = GetNewVehiclePos(v);
				} else {
					v->cur_speed >>= 1;
					v->direction = newdir;

					/* When leaving a terminal an aircraft often goes to a position
					 * directly in front of it. If it would move while turning it
					 * would need an two extra turns to end up at the correct position.
					 * To make it easier just disallow all moving while turning as
					 * long as an aircraft is on the ground. */
					gp.x = v->x_pos;
					gp.y = v->y_pos;
					gp.new_tile = gp.old_tile = v->tile;
				}
			} else {
				v->number_consecutive_turns = 0;
				/* Move vehicle. */
				gp = GetNewVehiclePos(v);
			}
		}

		v->tile = gp.new_tile;
		/* If vehicle is in the air, use tile coordinate 0. */
		if (amd.flags.Any({AirportMovingDataFlag::Takeoff, AirportMovingDataFlag::SlowTurn, AirportMovingDataFlag::Land})) v->tile = TileIndex{};

		/* Adjust Z for land or takeoff? */
		int z = v->z_pos;

		if (amd.flags.Test(AirportMovingDataFlag::Takeoff)) {
			z = GetAircraftFlightLevel(v, true);
		} else if (amd.flags.Test(AirportMovingDataFlag::Hold)) {
			/* Let the plane drop from normal flight altitude to holding pattern altitude */
			if (z > GetAircraftHoldMaxAltitude(v)) z--;
		} else if (amd.flags.All({AirportMovingDataFlag::SlowTurn, AirportMovingDataFlag::NoSpeedClamp})) {
			z = GetAircraftFlightLevel(v);
		}

		/* NewGRF airports (like a rotated intercontinental from OpenGFX+Airports) can be non-rectangular
		 * and their primary (north-most) tile does not have to be part of the airport.
		 * As such, the height of the primary tile can be different from the rest of the airport.
		 * Given we are landing/breaking, and as such are not a helicopter, we know that there has to be a hangar.
		 * We also know that the airport itself has to be completely flat (otherwise it is not a valid airport).
		 * Therefore, use the height of this hangar to calculate our z-value. */
		int airport_z = v->z_pos;
		if (amd.flags.Any({AirportMovingDataFlag::Land, AirportMovingDataFlag::Brake}) && st != nullptr) {
			if (st->airport.modular) {
				/* Player-built airports have no hangar to take the height from; all pieces are at one height. */
				airport_z = GetTileMaxPixelZ(IsValidTile(v->modular_runway) ? v->modular_runway : st->airport.tile) + 1;
			} else {
				assert(st->airport.HasHangar());
				TileIndex hangar_tile = st->airport.GetHangarTile(0);
				airport_z = GetTileMaxPixelZ(hangar_tile) + 1; // To avoid clashing with the shadow
			}
		}

		if (amd.flags.Test(AirportMovingDataFlag::Land)) {
			if (st->airport.blocks.Test(AirportBlock::Zeppeliner)) {
				/* Zeppeliner blocked the runway, abort landing */
				v->state = FLYING;
				UpdateAircraftCache(v);
				SetAircraftPosition(v, gp.x, gp.y, GetAircraftFlightLevel(v));
				v->pos = v->previous_pos;
				continue;
			}

			if (st->airport.IsEmpty()) {
				/* Airport has been removed, abort the landing procedure */
				v->state = FLYING;
				UpdateAircraftCache(v);
				AircraftNextAirportPos_and_Order(v);
				/* get aircraft back on running altitude */
				SetAircraftPosition(v, gp.x, gp.y, GetAircraftFlightLevel(v));
				continue;
			}

			/* We're not flying below our destination, right? */
			assert(airport_z <= z);
			int t = std::max(1U, dist - 4);
			int delta = z - airport_z;

			/* Only start lowering when we're sufficiently close for a 1:1 glide */
			if (delta >= t) {
				z -= CeilDiv(z - airport_z, t);
			}
			if (z < airport_z) z = airport_z;
		}

		/* We've landed. Decrease speed when we're reaching end of runway. */
		if (amd.flags.Test(AirportMovingDataFlag::Brake)) {

			if (z > airport_z) {
				z--;
			} else if (z < airport_z) {
				z++;
			}

		}

		SetAircraftPosition(v, gp.x, gp.y, z);
	} while (--count != 0);
	return false;
}

/**
 * Handle crashed aircraft \a v.
 * @param v Crashed aircraft.
 * @return \c false iff the aircraft has been deleted.
 */
static bool HandleCrashedAircraft(Aircraft *v)
{
	v->crashed_counter += 3;

	Station *st = GetTargetAirportIfValid(v);

	/* make aircraft crash down to the ground */
	if (v->crashed_counter < 500 && st == nullptr && ((v->crashed_counter % 3) == 0)) {
		int z = GetSlopePixelZ(Clamp(v->x_pos, 0, Map::MaxX() * TILE_SIZE), Clamp(v->y_pos, 0, Map::MaxY() * TILE_SIZE));
		v->z_pos -= 1;
		if (v->z_pos <= z) {
			v->crashed_counter = 500;
			v->z_pos = z + 1;
		} else {
			v->crashed_counter = 0;
		}
		SetAircraftPosition(v, v->x_pos, v->y_pos, v->z_pos);
	}

	if (v->crashed_counter < 650) {
		uint32_t r;
		if (Chance16R(1, 32, r)) {
			static const DirDiff delta[] = {
				DirDiff::Left45, DirDiff::Same, DirDiff::Same, DirDiff::Right45
			};

			v->direction = ChangeDir(v->direction, delta[GB(r, 16, 2)]);
			SetAircraftPosition(v, v->x_pos, v->y_pos, v->z_pos);
			r = Random();
			CreateEffectVehicleRel(v,
				GB(r, 0, 4) - 4,
				GB(r, 4, 4) - 4,
				GB(r, 8, 4),
				EV_EXPLOSION_SMALL);
		}
	} else if (v->crashed_counter >= 10000) {
		/*  remove rubble of crashed airplane */

		/* clear runway-in on all airports, set by crashing plane
		 * small airports use AirportBlock::AirportBusy, city airports use AirportBlock::RunwayInOut, etc.
		 * but they all share the same number */
		if (st != nullptr) {
			st->airport.blocks.Reset(AirportBlock::RunwayIn);
			st->airport.blocks.Reset(AirportBlock::RunwayInOut); // commuter airport
			st->airport.blocks.Reset(AirportBlock::RunwayIn2);    // intercontinental
		}

		delete v;

		return false;
	}

	return true;
}


/**
 * Handle smoke of broken aircraft.
 * @param v Aircraft
 * @param mode Is this the non-first call for this vehicle in this tick?
 */
static void HandleAircraftSmoke(Aircraft *v, bool mode)
{
	static constexpr DirectionIndexArray<Coord2D<int8_t>> smoke_pos{{{
		{ 5,  5},
		{ 6,  0},
		{ 5, -5},
		{ 0, -6},
		{-5, -5},
		{-6,  0},
		{-5,  5},
		{ 0,  6},
	}}};

	if (!v->vehstatus.Test(VehState::AircraftBroken)) return;

	/* Stop smoking when landed */
	if (v->cur_speed < 10) {
		v->vehstatus.Reset(VehState::AircraftBroken);
		v->breakdown_ctr = 0;
		return;
	}

	/* Spawn effect et most once per Tick, i.e. !mode */
	if (!mode && (v->tick_counter & 0x0F) == 0) {
		CreateEffectVehicleRel(v,
			smoke_pos[v->direction].x,
			smoke_pos[v->direction].y,
			2,
			EV_BREAKDOWN_SMOKE_AIRCRAFT
		);
	}
}

void HandleMissingAircraftOrders(Aircraft *v)
{
	/*
	 * We do not have an order. This can be divided into two cases:
	 * 1) we are heading to an invalid station. In this case we must
	 *    find another airport to go to. If there is nowhere to go,
	 *    we will destroy the aircraft as it otherwise will enter
	 *    the holding pattern for the first airport, which can cause
	 *    the plane to go into an undefined state when building an
	 *    airport with the same StationID.
	 * 2) we are (still) heading to a (still) valid airport, then we
	 *    can continue going there. This can happen when you are
	 *    changing the aircraft's orders while in-flight or in for
	 *    example a depot. However, when we have a current order to
	 *    go to a depot, we have to keep that order so the aircraft
	 *    actually stops.
	 */
	const Station *st = GetTargetAirportIfValid(v);
	if (st == nullptr) {
		AutoRestoreBackup cur_company(_current_company, v->owner);
		CommandCost ret = Command<Commands::SendVehicleToDepot>::Do(DoCommandFlag::Execute, v->index, DepotCommandFlag{}, {});

		if (ret.Failed()) CrashAirplane(v);
	} else if (!v->current_order.IsType(OT_GOTO_DEPOT)) {
		v->current_order.Free();
	}
}


TileIndex Aircraft::GetOrderStationLocation(StationID)
{
	/* Orders are changed in flight, ensure going to the right station. */
	if (this->state == FLYING) {
		AircraftNextAirportPos_and_Order(this);
	}

	/* Aircraft do not use dest-tile */
	return TileIndex{};
}

void Aircraft::MarkDirty()
{
	this->colourmap = PAL_NONE;
	this->UpdateViewport(true, false);
	if (this->subtype == AIR_HELICOPTER) {
		GetRotorImage(this, EngineImageType::OnMap, &this->Next()->Next()->sprite_cache.sprite_seq);
	}
	UpdateAircraftCache(this);
}


uint Aircraft::Crash(bool flooded)
{
	uint victims = Vehicle::Crash(flooded) + 2; // pilots
	this->crashed_counter = flooded ? 9000 : 0; // max 10000, disappear pretty fast when flooded

	return victims;
}

/**
 * Bring the aircraft in a crashed state, create the explosion animation, and create a news item about the crash.
 * @param v Aircraft that crashed.
 */
static void CrashAirplane(Aircraft *v)
{
	CreateEffectVehicleRel(v, 4, 4, 8, EV_EXPLOSION_LARGE);

	uint victims = v->Crash();

	v->cargo.Truncate();
	v->Next()->cargo.Truncate();
	const Station *st = GetTargetAirportIfValid(v);
	TileIndex vt = TileVirtXYClampedToMap(v->x_pos, v->y_pos);

	EncodedString headline;
	if (st == nullptr) {
		headline = GetEncodedString(STR_NEWS_PLANE_CRASH_OUT_OF_FUEL, victims);
	} else {
		headline = GetEncodedString(STR_NEWS_AIRCRAFT_CRASH, victims, st->index);
	}

	AI::NewEvent(v->owner, new ScriptEventVehicleCrashed(v->index, vt, st == nullptr ? ScriptEventVehicleCrashed::CRASH_AIRCRAFT_NO_AIRPORT : ScriptEventVehicleCrashed::CRASH_PLANE_LANDING, victims, v->owner));
	Game::NewEvent(new ScriptEventVehicleCrashed(v->index, vt, st == nullptr ? ScriptEventVehicleCrashed::CRASH_AIRCRAFT_NO_AIRPORT : ScriptEventVehicleCrashed::CRASH_PLANE_LANDING, victims, v->owner));

	NewsType newstype = NewsType::Accident;
	if (v->owner != _local_company) {
		newstype = NewsType::AccidentOther;
	}

	AddTileNewsItem(std::move(headline), newstype, vt, st != nullptr ? st->index : StationID::Invalid());

	ModifyStationRatingAround(vt, v->owner, -160, 30);
	if (_settings_client.sound.disaster) SndPlayVehicleFx(SND_12_EXPLOSION, v);
}

/**
 * Decide whether aircraft \a v should crash.
 * @param v Aircraft to test.
 */
static void MaybeCrashAirplane(Aircraft *v)
{

	Station *st = Station::Get(v->targetairport);

	uint32_t prob;
	/* Player-built airports have runways as long as the player built them; aircraft choose runways long enough. */
	if (!st->airport.modular && st->airport.GetFTA()->flags.Test(AirportFTAClass::Flag::ShortStrip) &&
			(AircraftVehInfo(v->engine_type)->subtype & AIR_FAST) &&
			!_cheats.no_jetcrash.value) {
		prob = 3276;
	} else {
		if (_settings_game.vehicle.plane_crashes == 0) return;
		prob = (0x4000 << _settings_game.vehicle.plane_crashes) / 1500;
	}

	if (GB(Random(), 0, 22) > prob) return;

	/* Crash the airplane. Remove all goods stored at the station. */
	for (GoodsEntry &ge : st->goods) {
		ge.rating = 1;
		if (ge.HasData()) ge.GetData().cargo.Truncate();
	}

	CrashAirplane(v);
}

/**
 * Aircraft arrives at a terminal. If it is the first aircraft, throw a party.
 * Start loading cargo.
 * @param v Aircraft that arrived.
 */
static void AircraftEntersTerminal(Aircraft *v)
{
	if (v->current_order.IsType(OT_GOTO_DEPOT)) return;

	Station *st = Station::Get(v->targetairport);
	v->last_station_visited = v->targetairport;

	/* Check if station was ever visited before */
	if (!st->had_vehicle_of_type.Test(StationVehicleType::Aircraft)) {
		st->had_vehicle_of_type.Set(StationVehicleType::Aircraft);
		/* show newsitem of celebrating citizens */
		AddVehicleNewsItem(
			GetEncodedString(STR_NEWS_FIRST_AIRCRAFT_ARRIVAL, st->index),
			(v->owner == _local_company) ? NewsType::ArrivalCompany : NewsType::ArrivalOther,
			v->index,
			st->index
		);
		AI::NewEvent(v->owner, new ScriptEventStationFirstVehicle(st->index, v->index));
		Game::NewEvent(new ScriptEventStationFirstVehicle(st->index, v->index));
	}

	v->BeginLoading();
}

/**
 * Aircraft touched down at the landing strip.
 * @param v Aircraft that landed.
 */
static void AircraftLandAirplane(Aircraft *v)
{
	Station *st = Station::Get(v->targetairport);

	TileIndex vt = TileVirtXY(v->x_pos, v->y_pos);

	v->UpdateDeltaXY();

	/* NewGRF airport layouts may cause the aircraft to land outside the airport. */
	if (st->TileBelongsToAirport(vt)) {
		TriggerAirportTileAnimation(st, vt, AirportAnimationTrigger::AirplaneTouchdown);
	}

	if (!PlayVehicleSound(v, VehicleSoundEvent::Touchdown)) {
		SndPlayVehicleFx(SND_17_SKID_PLANE, v);
	}
}


/**
 * Set the right pos when heading to other airports after takeoff
 * @param v The aircraft to consider.
 */
void AircraftNextAirportPos_and_Order(Aircraft *v)
{
	if (v->current_order.IsType(OT_GOTO_STATION) || v->current_order.IsType(OT_GOTO_DEPOT)) {
		v->targetairport = v->current_order.GetDestination().ToStationID();
	}

	const Station *st = GetTargetAirportIfValid(v);
	const AirportFTAClass *apc = st == nullptr ? GetAirport(AT_DUMMY) : st->airport.GetFTA();
	Direction rotation = st == nullptr ? Direction::N : st->airport.rotation;
	v->pos = v->previous_pos = AircraftGetEntryPoint(v, apc, rotation);
	ResetModularAirportState(v);
}

/**
 * Aircraft is about to leave the hangar.
 * @param v Aircraft leaving.
 * @param exit_dir The direction the vehicle leaves the hangar.
 * @note This function is called in AfterLoadGame for old savegames, so don't rely
 *       on any data to be valid, especially don't rely on the fact that the vehicle
 *       is actually on the ground inside a depot.
 */
void AircraftLeaveHangar(Aircraft *v, Direction exit_dir)
{
	v->cur_speed = 0;
	v->subspeed = 0;
	v->progress = 0;
	v->direction = exit_dir;
	v->vehstatus.Reset(VehState::Hidden);
	{
		Vehicle *u = v->Next();
		u->vehstatus.Reset(VehState::Hidden);

		/* Rotor blades */
		u = u->Next();
		if (u != nullptr) {
			u->vehstatus.Reset(VehState::Hidden);
			u->cur_speed = 80;
		}
	}

	VehicleServiceInDepot(v);
	v->LeaveUnbunchingDepot();
	SetAircraftPosition(v, v->x_pos, v->y_pos, v->z_pos);
	InvalidateWindowData(WindowClass::VehicleDepot, v->tile);
	SetWindowClassesDirty(WindowClass::AircraftList);
}

////////////////////////////////////////////////////////////////////////////////
///////////////////   AIRCRAFT MOVEMENT SCHEME  ////////////////////////////////
////////////////////////////////////////////////////////////////////////////////

/** Aircraft arrives at the terminal. @copydoc AircraftStateHandler */
static void AircraftEventHandler_EnterTerminal(Aircraft *v, const AirportFTAClass *apc)
{
	AircraftEntersTerminal(v);
	v->state = apc->layout[v->pos].heading;
}

/** Aircraft arrived in an airport hangar. @copydoc AircraftStateHandler */
static void AircraftEventHandler_EnterHangar(Aircraft *v, const AirportFTAClass *apc)
{
	VehicleEnterDepot(v);
	v->state = apc->layout[v->pos].heading;
}

/** Handle aircraft movement/decision making in an airport hangar. @copydoc AircraftStateHandler */
static void AircraftEventHandler_InHangar(Aircraft *v, const AirportFTAClass *apc)
{
	/* if we just arrived, execute EnterHangar first */
	if (v->previous_pos != v->pos) {
		AircraftEventHandler_EnterHangar(v, apc);
		return;
	}

	/* if we were sent to the depot, stay there */
	if (v->current_order.IsType(OT_GOTO_DEPOT) && v->vehstatus.Test(VehState::Stopped)) {
		v->current_order.Free();
		return;
	}

	/* Check if we should wait here for unbunching. */
	if (v->IsWaitingForUnbunching()) return;

	if (!v->current_order.IsType(OT_GOTO_STATION) &&
			!v->current_order.IsType(OT_GOTO_DEPOT))
		return;

	/* We are leaving a hangar, but have to go to the exact same one; re-enter */
	if (v->current_order.IsType(OT_GOTO_DEPOT) && v->current_order.GetDestination() == v->targetairport) {
		VehicleEnterDepot(v);
		return;
	}

	/* if the block of the next position is busy, stay put */
	if (AirportHasBlock(v, &apc->layout[v->pos], apc)) return;

	/* We are already at the target airport, we need to find a terminal */
	if (v->current_order.GetDestination() == v->targetairport) {
		/* FindFreeTerminal:
		 * 1. Find a free terminal, 2. Occupy it, 3. Set the vehicle's state to that terminal */
		if (v->subtype == AIR_HELICOPTER) {
			if (!AirportFindFreeHelipad(v, apc)) return; // helicopter
		} else {
			if (!AirportFindFreeTerminal(v, apc)) return; // airplane
		}
	} else { // Else prepare for launch.
		/* airplane goto state takeoff, helicopter to helitakeoff */
		v->state = (v->subtype == AIR_HELICOPTER) ? HELITAKEOFF : TAKEOFF;
	}
	const Station *st = Station::GetByTile(v->tile);
	AircraftLeaveHangar(v, st->airport.GetHangarExitDirection(v->tile));
	AirportMove(v, apc);
}

/** At one of the Airport's Terminals. @copydoc AircraftStateHandler */
static void AircraftEventHandler_AtTerminal(Aircraft *v, const AirportFTAClass *apc)
{
	/* if we just arrived, execute EnterTerminal first */
	if (v->previous_pos != v->pos) {
		AircraftEventHandler_EnterTerminal(v, apc);
		/* on an airport with helipads, a helicopter will always land there
		 * and get serviced at the same time - setting */
		if (_settings_game.order.serviceathelipad) {
			if (v->subtype == AIR_HELICOPTER && apc->num_helipads > 0) {
				/* an excerpt of ServiceAircraft, without the invisibility stuff */
				v->date_of_last_service = TimerGameEconomy::date;
				v->date_of_last_service_newgrf = TimerGameCalendar::date;
				v->breakdowns_since_last_service = 0;
				v->reliability = v->GetEngine()->reliability;
				SetWindowDirty(WindowClass::VehicleDetails, v->index);
			}
		}
		return;
	}

	if (v->current_order.IsType(OT_NOTHING)) return;

	/* if the block of the next position is busy, stay put */
	if (AirportHasBlock(v, &apc->layout[v->pos], apc)) return;

	/* airport-road is free. We either have to go to another airport, or to the hangar
	 * ---> start moving */

	bool go_to_hangar = false;
	switch (v->current_order.GetType()) {
		case OT_GOTO_STATION: // ready to fly to another airport
			break;
		case OT_GOTO_DEPOT:   // visit hangar for servicing, sale, etc.
			go_to_hangar = v->current_order.GetDestination() == v->targetairport;
			break;
		case OT_CONDITIONAL:
			/* In case of a conditional order we just have to wait a tick
			 * longer, so the conditional order can actually be processed;
			 * we should not clear the order as that makes us go nowhere. */
			return;
		default:  // orders have been deleted (no orders), goto depot and don't bother us
			v->current_order.Free();
			go_to_hangar = true;
	}

	if (go_to_hangar && Station::Get(v->targetairport)->airport.HasHangar()) {
		v->state = HANGAR;
	} else {
		/* airplane goto state takeoff, helicopter to helitakeoff */
		v->state = (v->subtype == AIR_HELICOPTER) ? HELITAKEOFF : TAKEOFF;
	}
	AirportMove(v, apc);
}

/** Aircraft is taking off (rolling). @copydoc AircraftStateHandler */
static void AircraftEventHandler_TakeOff(Aircraft *v, [[maybe_unused]] const AirportFTAClass *apc)
{
	PlayAircraftSound(v); // play takeoffsound for airplanes
	v->state = STARTTAKEOFF;
}

/** Aircraft is taking off (rotation). @copydoc AircraftStateHandler */
static void AircraftEventHandler_StartTakeOff(Aircraft *v, [[maybe_unused]] const AirportFTAClass *apc)
{
	v->state = ENDTAKEOFF;
	v->UpdateDeltaXY();
}

/** Aircraft has taken off. @copydoc AircraftStateHandler */
static void AircraftEventHandler_EndTakeOff(Aircraft *v, [[maybe_unused]] const AirportFTAClass *apc)
{
	v->state = FLYING;
	/* get the next position to go to, differs per airport */
	AircraftNextAirportPos_and_Order(v);
}

/** Helicopter takes off. @copydoc AircraftStateHandler */
static void AircraftEventHandler_HeliTakeOff(Aircraft *v, [[maybe_unused]] const AirportFTAClass *apc)
{
	v->state = FLYING;
	v->UpdateDeltaXY();

	/* get the next position to go to, differs per airport */
	AircraftNextAirportPos_and_Order(v);

	/* Send the helicopter to a hangar if needed for replacement */
	if (v->NeedsAutomaticServicing()) {
		AutoRestoreBackup cur_company(_current_company, v->owner);
		Command<Commands::SendVehicleToDepot>::Do(DoCommandFlag::Execute, v->index, DepotCommandFlag::Service, {});
	}
}

/** Aircraft is flying around. @copydoc AircraftStateHandler */
static void AircraftEventHandler_Flying(Aircraft *v, const AirportFTAClass *apc)
{
	Station *st = Station::Get(v->targetairport);

	/* Runway busy, not allowed to use this airstation or closed, circle. */
	if (CanVehicleUseStation(v, st) && (st->owner == OWNER_NONE || st->owner == v->owner) && !st->airport.blocks.Test(AirportBlock::AirportClosed)) {
		/* {32,FLYING,AirportBlock::Nothing,37}, {32,LANDING,N,33}, {32,HELILANDING,N,41},
		 * if it is an airplane, look for LANDING, for helicopter HELILANDING
		 * it is possible to choose from multiple landing runways, so loop until a free one is found */
		uint8_t landingtype = (v->subtype == AIR_HELICOPTER) ? HELILANDING : LANDING;
		const AirportFTA *current = apc->layout[v->pos].next.get();
		while (current != nullptr) {
			if (current->heading == landingtype) {
				/* save speed before, since if AirportHasBlock is false, it resets them to 0
				 * we don't want that for plane in air
				 * hack for speed thingy */
				uint16_t tcur_speed = v->cur_speed;
				uint16_t tsubspeed = v->subspeed;
				if (!AirportHasBlock(v, current, apc)) {
					v->state = landingtype; // LANDING / HELILANDING
					if (v->state == HELILANDING) v->flags.Set(VehicleAirFlag::HelicopterDirectDescent);
					/* it's a bit dirty, but I need to set position to next position, otherwise
					 * if there are multiple runways, plane won't know which one it took (because
					 * they all have heading LANDING). And also occupy that block! */
					v->pos = current->next_position;
					st->airport.blocks.Set(apc->layout[v->pos].blocks);
					return;
				}
				v->cur_speed = tcur_speed;
				v->subspeed = tsubspeed;
			}
			current = current->next.get();
		}
	}
	v->state = FLYING;
	v->pos = apc->layout[v->pos].next_position;
}

/** Aircraft is landing (touchdown). @copydoc AircraftStateHandler */
static void AircraftEventHandler_Landing(Aircraft *v, [[maybe_unused]] const AirportFTAClass *apc)
{
	v->state = ENDLANDING;
	AircraftLandAirplane(v);  // maybe crash airplane

	/* check if the aircraft needs to be replaced or renewed and send it to a hangar if needed */
	if (v->NeedsAutomaticServicing()) {
		AutoRestoreBackup cur_company(_current_company, v->owner);
		Command<Commands::SendVehicleToDepot>::Do(DoCommandFlag::Execute, v->index, DepotCommandFlag::Service, {});
	}
}

/** Helicopter is starting to land. @copydoc AircraftStateHandler */
static void AircraftEventHandler_HeliLanding(Aircraft *v, [[maybe_unused]] const AirportFTAClass *apc)
{
	v->state = HELIENDLANDING;
	v->UpdateDeltaXY();
}

/** Aircraft is has landed. @copydoc AircraftStateHandler */
static void AircraftEventHandler_EndLanding(Aircraft *v, const AirportFTAClass *apc)
{
	/* next block busy, don't do a thing, just wait */
	if (AirportHasBlock(v, &apc->layout[v->pos], apc)) return;

	/* if going to terminal (OT_GOTO_STATION) choose one
	 * 1. in case all terminals are busy AirportFindFreeTerminal() returns false or
	 * 2. not going for terminal (but depot, no order),
	 * --> get out of the way to the hangar. */
	if (v->current_order.IsType(OT_GOTO_STATION)) {
		if (AirportFindFreeTerminal(v, apc)) return;
	}
	v->state = HANGAR;
}

/** Helicopter has landed. @copydoc AircraftStateHandler */
static void AircraftEventHandler_HeliEndLanding(Aircraft *v, const AirportFTAClass *apc)
{
	/*  next block busy, don't do a thing, just wait */
	if (AirportHasBlock(v, &apc->layout[v->pos], apc)) return;

	/* if going to helipad (OT_GOTO_STATION) choose one. If airport doesn't have helipads, choose terminal
	 * 1. in case all terminals/helipads are busy (AirportFindFreeHelipad() returns false) or
	 * 2. not going for terminal (but depot, no order),
	 * --> get out of the way to the hangar IF there are terminals on the airport.
	 * --> else TAKEOFF
	 * the reason behind this is that if an airport has a terminal, it also has a hangar. Airplanes
	 * must go to a hangar. */
	if (v->current_order.IsType(OT_GOTO_STATION)) {
		if (AirportFindFreeHelipad(v, apc)) return;
	}
	v->state = Station::Get(v->targetairport)->airport.HasHangar() ? HANGAR : HELITAKEOFF;
}

/**
 * Signature of the aircraft handler function.
 * @param v Aircraft to handle.
 * @param apc Airport state machine.
 */
using AircraftStateHandler = void(Aircraft *v, const AirportFTAClass *apc);

/** Array of handler functions for each target of the aircraft. */
static AircraftStateHandler * const _aircraft_state_handlers[] = {
	[](Aircraft *, const AirportFTAClass *) { NOT_REACHED(); }, // TO_ALL = 0
	AircraftEventHandler_InHangar,       // HANGAR         =  1
	AircraftEventHandler_AtTerminal,     // TERM1          =  2
	AircraftEventHandler_AtTerminal,     // TERM2          =  3
	AircraftEventHandler_AtTerminal,     // TERM3          =  4
	AircraftEventHandler_AtTerminal,     // TERM4          =  5
	AircraftEventHandler_AtTerminal,     // TERM5          =  6
	AircraftEventHandler_AtTerminal,     // TERM6          =  7
	AircraftEventHandler_AtTerminal,     // HELIPAD1       =  8
	AircraftEventHandler_AtTerminal,     // HELIPAD2       =  9
	AircraftEventHandler_TakeOff,        // TAKEOFF        = 10
	AircraftEventHandler_StartTakeOff,   // STARTTAKEOFF   = 11
	AircraftEventHandler_EndTakeOff,     // ENDTAKEOFF     = 12
	AircraftEventHandler_HeliTakeOff,    // HELITAKEOFF    = 13
	AircraftEventHandler_Flying,         // FLYING         = 14
	AircraftEventHandler_Landing,        // LANDING        = 15
	AircraftEventHandler_EndLanding,     // ENDLANDING     = 16
	AircraftEventHandler_HeliLanding,    // HELILANDING    = 17
	AircraftEventHandler_HeliEndLanding, // HELIENDLANDING = 18
	AircraftEventHandler_AtTerminal,     // TERM7          = 19
	AircraftEventHandler_AtTerminal,     // TERM8          = 20
	AircraftEventHandler_AtTerminal,     // HELIPAD3       = 21
};

static void AirportClearBlock(const Aircraft *v, const AirportFTAClass *apc)
{
	/* we have left the previous block, and entered the new one. Free the previous block */
	if (apc->layout[v->previous_pos].blocks != apc->layout[v->pos].blocks) {
		Station *st = Station::Get(v->targetairport);

		if (st->airport.blocks.Test(AirportBlock::Zeppeliner) &&
				apc->layout[v->previous_pos].blocks == AirportBlock::RunwayIn) {
			return;
		}

		st->airport.blocks.Reset(apc->layout[v->previous_pos].blocks);
	}
}

static void AirportGoToNextPosition(Aircraft *v)
{
	/* if aircraft is not in position, wait until it is */
	if (!AircraftController(v)) return;

	const AirportFTAClass *apc = Station::Get(v->targetairport)->airport.GetFTA();

	AirportClearBlock(v, apc);
	AirportMove(v, apc); // move aircraft to next position
}

/* gets pos from vehicle and next orders */
static bool AirportMove(Aircraft *v, const AirportFTAClass *apc)
{
	/* error handling */
	if (v->pos >= apc->nofelements) {
		Debug(Facility::Misc, Severity::Critical, "[Ap] position {} is not valid for current airport. Max position is {}", v->pos, apc->nofelements - 1);
		assert(v->pos < apc->nofelements);
	}

	const AirportFTA *current = &apc->layout[v->pos];
	/* we have arrived in an important state (eg terminal, hangar, etc.) */
	if (current->heading == v->state) {
		uint8_t prev_pos = v->pos; // location could be changed in state, so save it before-hand
		uint8_t prev_state = v->state;
		_aircraft_state_handlers[v->state](v, apc);
		if (v->state != FLYING) v->previous_pos = prev_pos;
		if (v->state != prev_state || v->pos != prev_pos) UpdateAircraftCache(v);
		return true;
	}

	v->previous_pos = v->pos; // save previous location

	/* there is only one choice to move to */
	if (current->next == nullptr) {
		if (AirportSetBlocks(v, current, apc)) {
			v->pos = current->next_position;
			UpdateAircraftCache(v);
		} // move to next position
		return false;
	}

	/* there are more choices to choose from, choose the one that
	 * matches our heading */
	do {
		if (v->state == current->heading || current->heading == TO_ALL) {
			if (AirportSetBlocks(v, current, apc)) {
				v->pos = current->next_position;
				UpdateAircraftCache(v);
			} // move to next position
			return false;
		}
		current = current->next.get();
	} while (current != nullptr);

	Debug(Facility::Misc, Severity::Critical, "[Ap] cannot move further on Airport! (pos {} state {}) for vehicle {}", v->pos, v->state, v->index);
	NOT_REACHED();
}

/**
 * Checks whether the next block the aircraft wants to travel on is busy.
 * @param v The aircraft to consider.
 * @param current_pos The current position in the state machine the aircraft is at.
 * @param apc The airport's state machine.
 * @return \c true iff the road ahead is busy, eg. you must wait before proceeding.
 */
static bool AirportHasBlock(Aircraft *v, const AirportFTA *current_pos, const AirportFTAClass *apc)
{
	const AirportFTA *reference = &apc->layout[v->pos];
	const AirportFTA *next = &apc->layout[current_pos->next_position];

	/* same block, then of course we can move */
	if (apc->layout[current_pos->position].blocks != next->blocks) {
		const Station *st = Station::Get(v->targetairport);
		AirportBlocks blocks = next->blocks;

		/* check additional possible extra blocks */
		if (current_pos != reference && current_pos->blocks != AirportBlock::Nothing) {
			blocks.Set(current_pos->blocks);
		}

		if (st->airport.blocks.Any(blocks)) {
			v->cur_speed = 0;
			v->subspeed = 0;
			return true;
		}
	}
	return false;
}

/**
 * "reserve" a block for the plane
 * @param v airplane that requires the operation
 * @param current_pos of the vehicle in the list of blocks
 * @param apc airport on which block is requested to be set
 * @returns true on success. Eg, next block was free and we have occupied it
 */
static bool AirportSetBlocks(Aircraft *v, const AirportFTA *current_pos, const AirportFTAClass *apc)
{
	const AirportFTA *next = &apc->layout[current_pos->next_position];
	const AirportFTA *reference = &apc->layout[v->pos];

	/* if the next position is in another block, check it and wait until it is free */
	if (!apc->layout[current_pos->position].blocks.All(next->blocks)) {
		AirportBlocks blocks = next->blocks;
		/* search for all all elements in the list with the same state, and blocks != N
		 * this means more blocks should be checked/set */
		const AirportFTA *current = current_pos;
		if (current == reference) current = current->next.get();
		while (current != nullptr) {
			if (current->heading == current_pos->heading && current->blocks.Any()) {
				blocks.Set(current->blocks);
				break;
			}
			current = current->next.get();
		}

		/* if the block to be checked is in the next position, then exclude that from
		 * checking, because it has been set by the airplane before */
		if (current_pos->blocks == next->blocks) blocks.Flip(next->blocks);

		Station *st = Station::Get(v->targetairport);
		if (st->airport.blocks.Any(blocks)) {
			v->cur_speed = 0;
			v->subspeed = 0;
			return false;
		}

		if (next->blocks != AirportBlock::Nothing) {
			st->airport.blocks.Set(blocks); // occupy next block
		}
	}
	return true;
}

/**
 * Combination of aircraft state for going to a certain terminal and the
 * airport flag for that terminal block.
 */
struct MovementTerminalMapping {
	AirportMovementStates state; ///< Aircraft movement state when going to this terminal.
	AirportBlock blocks; ///< Bitmask in the airport flags that need to be free for this terminal.
};

/** A list of all valid terminals and their associated blocks. */
static const MovementTerminalMapping _airport_terminal_mapping[] = {
	{TERM1, AirportBlock::Term1},
	{TERM2, AirportBlock::Term2},
	{TERM3, AirportBlock::Term3},
	{TERM4, AirportBlock::Term4},
	{TERM5, AirportBlock::Term5},
	{TERM6, AirportBlock::Term6},
	{TERM7, AirportBlock::Term7},
	{TERM8, AirportBlock::Term8},
	{HELIPAD1, AirportBlock::Helipad1},
	{HELIPAD2, AirportBlock::Helipad2},
	{HELIPAD3, AirportBlock::Helipad3},
};

/**
 * Find a free terminal or helipad, and if available, assign it.
 * @param v Aircraft looking for a free terminal or helipad.
 * @param i First terminal to examine.
 * @param last_terminal Terminal number to stop examining.
 * @return A terminal or helipad has been found, and has been assigned to the aircraft.
 */
static bool FreeTerminal(Aircraft *v, uint8_t i, uint8_t last_terminal)
{
	assert(last_terminal <= lengthof(_airport_terminal_mapping));
	Station *st = Station::Get(v->targetairport);
	for (; i < last_terminal; i++) {
		if (!st->airport.blocks.Any(_airport_terminal_mapping[i].blocks)) {
			/* TERMINAL# HELIPAD# */
			v->state = _airport_terminal_mapping[i].state; // start moving to that terminal/helipad
			st->airport.blocks.Set(_airport_terminal_mapping[i].blocks); // occupy terminal/helipad
			return true;
		}
	}
	return false;
}

/**
 * Get the number of terminals at the airport.
 * @param apc Airport description.
 * @return Number of terminals.
 */
static uint GetNumTerminals(const AirportFTAClass *apc)
{
	uint num = 0;

	for (uint i = apc->terminals[0]; i > 0; i--) num += apc->terminals[i];

	return num;
}

/**
 * Find a free terminal, and assign it if available.
 * @param v Aircraft to handle.
 * @param apc Airport state machine.
 * @return Found a free terminal and assigned it.
 */
static bool AirportFindFreeTerminal(Aircraft *v, const AirportFTAClass *apc)
{
	/* example of more terminalgroups
	 * {0,HANGAR,AirportBlock::Nothing,1}, {0,TERMGROUP,AirportBlock::TermGroup1,0}, {0,TERMGROUP,TERM_GROUP2_ENTER_block,1}, {0,0,N,1},
	 * Heading TERMGROUP denotes a group. We see 2 groups here:
	 * 1. group 0 -- AirportBlock::TermGroup1 (check block)
	 * 2. group 1 -- TERM_GROUP2_ENTER_block (check block)
	 * First in line is checked first, group 0. If the block (AirportBlock::TermGroup1) is free, it
	 * looks at the corresponding terminals of that group. If no free ones are found, other
	 * possible groups are checked (in this case group 1, since that is after group 0). If that
	 * fails, then attempt fails and plane waits
	 */
	if (apc->terminals[0] > 1) {
		const Station *st = Station::Get(v->targetairport);
		const AirportFTA *temp = apc->layout[v->pos].next.get();

		while (temp != nullptr) {
			if (temp->heading == TERMGROUP) {
				if (!st->airport.blocks.Any(temp->blocks)) {
					/* read which group do we want to go to?
					 * (the first free group) */
					uint target_group = temp->next_position + 1;

					/* at what terminal does the group start?
					 * that means, sum up all terminals of
					 * groups with lower number */
					uint group_start = 0;
					for (uint i = 1; i < target_group; i++) {
						group_start += apc->terminals[i];
					}

					uint group_end = group_start + apc->terminals[target_group];
					if (FreeTerminal(v, group_start, group_end)) return true;
				}
			} else {
				/* once the heading isn't 255, we've exhausted the possible blocks.
				 * So we cannot move */
				return false;
			}
			temp = temp->next.get();
		}
	}

	/* if there is only 1 terminalgroup, all terminals are checked (starting from 0 to max) */
	return FreeTerminal(v, 0, GetNumTerminals(apc));
}

/**
 * Find a free helipad, and assign it if available.
 * @param v Aircraft to handle.
 * @param apc Airport state machine.
 * @return Found a free helipad and assigned it.
 */
static bool AirportFindFreeHelipad(Aircraft *v, const AirportFTAClass *apc)
{
	/* if an airport doesn't have helipads, use terminals */
	if (apc->num_helipads == 0) return AirportFindFreeTerminal(v, apc);

	/* only 1 helicoptergroup, check all helipads
	 * The blocks for helipads start after the last terminal (MAX_TERMINALS) */
	return FreeTerminal(v, MAX_TERMINALS, apc->num_helipads + MAX_TERMINALS);
}

/**
 * Handle the 'dest too far' flag and the corresponding news message for aircraft.
 * @param v The aircraft.
 * @param too_far True if the current destination is too far away.
 */
static void AircraftHandleDestTooFar(Aircraft *v, bool too_far)
{
	if (too_far) {
		if (!v->flags.Test(VehicleAirFlag::DestinationTooFar)) {
			v->flags.Set(VehicleAirFlag::DestinationTooFar);
			SetWindowWidgetDirty(WindowClass::VehicleView, v->index, WID_VV_START_STOP);
			AI::NewEvent(v->owner, new ScriptEventAircraftDestTooFar(v->index));
			if (v->owner == _local_company) {
				/* Post a news message. */
				AddVehicleAdviceNewsItem(AdviceType::AircraftDestinationTooFar, GetEncodedString(STR_NEWS_AIRCRAFT_DEST_TOO_FAR, v->index), v->index);
			}
		}
		return;
	}

	if (v->flags.Test(VehicleAirFlag::DestinationTooFar)) {
		/* Not too far anymore, clear flag and message. */
		v->flags.Reset(VehicleAirFlag::DestinationTooFar);
		SetWindowWidgetDirty(WindowClass::VehicleView, v->index, WID_VV_START_STOP);
		DeleteVehicleNews(v->index, AdviceType::AircraftDestinationTooFar);
	}
}

/**
 * Event handler loop for a single aircraft.
 * @param v Aircraft to process events for.
 * @param loop How many times has this been called during this tick.
 * @return \c true iff another loop can take place, i.e. the vehicle still exists.
 */
////////////////////////////////////////////////////////////////////////////////
///////////////   PLAYER-BUILT (MODULAR) AIRPORT MOVEMENT   ////////////////////
////////////////////////////////////////////////////////////////////////////////

static constexpr uint MODULAR_APPROACH_TILES = 8; ///< Distance of the final approach fix before the threshold.
static constexpr uint MODULAR_CLIMB_TILES = 10;   ///< Distance past the lift-off point where the aircraft leaves the airport.
static constexpr uint MODULAR_HOLD_TILES = 4;     ///< Size of the holding pattern.
static constexpr uint MODULAR_RUNWAY_TILE_COST = 4; ///< Path cost of taxiing over a runway tile (taxiway tiles cost 1).
static constexpr bool MODULAR_INTERSECTION_TAKEOFFS = false; ///< Like real hubs, departures line up at the runway end rather than at intersections.
static constexpr uint MODULAR_RUNWAY_CROSS_COST = 12; ///< Extra path cost of crossing a runway, so end-around taxiways are preferred.
static constexpr uint MODULAR_END_ENTRY_PERCENT = 95; ///< Departures enter the runway where at least this share of it lies ahead (the end and the first entries).
static constexpr uint MODULAR_METER_PER_RUNWAY = 8;
static constexpr uint16_t MODULAR_MERGE_TURN = 120; ///< Ticks of waiting at a merge after which others let the aircraft in.
static constexpr uint MODULAR_ARRIVAL_PRIORITY_STACK = 6;
static constexpr bool MODULAR_TAKEOFF_FIFO = true; // First come, first served onto the runway.
static constexpr uint MODULAR_HOLD_MAX_DAYS = 3; ///< A departure leaves its holding ramp after this long, line or no line.
/* Holding states (Aircraft::modular_hold_state) of an aircraft on its way into a hangar: to a ramp next to it, waiting there, done waiting. */
static constexpr uint8_t MODULAR_HOLD_TO_SERVICE_PAD = 5;
static constexpr uint8_t MODULAR_HOLD_AT_SERVICE_PAD = 6;
static constexpr uint8_t MODULAR_HOLD_SERVICE_DONE = 7;
static constexpr uint8_t MODULAR_HOLD_IN_HEAVY_CHECK = 8; ///< Inside the hangar for a heavy check.
static constexpr uint MODULAR_SERVICE_PAD_DAYS = 12; ///< Least days parked by the hangar before a heavy check.
static constexpr uint MODULAR_HEAVY_CHECK_DAYS = 5; ///< Days inside the hangar for a heavy check.
static constexpr uint MODULAR_SERVICE_PAD_RANGE = 14; ///< A holding ramp this close to a hangar (tiles) is a waiting area for it.
static constexpr uint MODULAR_HOLD_FOR_INBOUND = 0; ///< Non-zero: departures also give up their gates for aircraft still in the air (more taxiing, tested worse).
static constexpr uint8_t MODULAR_HEAVY_CHECK_EVERY = 5; ///< After this many services at the gate, an aircraft goes to a hangar for a heavy check. ///< With this many aircraft circling, departure runways take landings too. ///< Departure metering: at most this many aircraft taxiing out per departure runway.

/** The top-level group (airline) a group belongs to; DEFAULT_GROUP for ungrouped aircraft. */
static GroupID ModularTopGroup(GroupID g)
{
	for (int depth = 0; depth < 16 && g != DEFAULT_GROUP && g != ALL_GROUP; depth++) {
		const Group *grp = Group::GetIfValid(g);
		if (grp == nullptr) return DEFAULT_GROUP;
		if (grp->parent == GroupID::Invalid()) return g;
		g = grp->parent;
	}
	return g;
}

/**
 * The main airline at an airport: the top-level group with the most aircraft heading there. Worked out once a day.
 * @param st The airport.
 * @return That group, or DEFAULT_GROUP.
 */
static GroupID ModularHubAirline(const Station *st)
{
	static std::map<uint32_t, std::pair<uint64_t, GroupID>> cache;
	auto &[when, main] = cache[st->index.base()];
	uint64_t day = TimerGameTick::counter / Ticks::DAY_TICKS + 1;
	if (when == day) return main;
	when = day;
	std::map<uint32_t, int> count;
	for (const Aircraft *a : Aircraft::Iterate()) {
		if (!a->IsNormalAircraft() || a->targetairport != st->index) continue;
		GroupID g = ModularTopGroup(a->group_id);
		if (g != DEFAULT_GROUP) count[g.base()]++;
	}
	main = DEFAULT_GROUP;
	int best = 0;
	for (const auto &[g, n] : count) {
		if (n > best) { best = n; main = GroupID(g); }
	}
	return main;
}
static constexpr bool MODULAR_DEPARTURE_METERING = true; ///< Hold aircraft at the gate when the lines to the runways are long.
static constexpr uint MODULAR_MAX_ROUTE = 4096;   ///< Longest taxi route considered.
static constexpr uint MODULAR_MAX_ROLL_FACTOR = 3; ///< An intersection takeoff needs this many times the runway an aircraft needs ahead of it (landing rolls are at most twice the need).
static constexpr uint MODULAR_TRAIL_TILES = 5;
static constexpr uint MODULAR_CROSS_BEFORE_FINAL = 6; ///< Aircraft may cross a runway while the one landing is at least this far out. ///< The next aircraft may start its final approach when the one ahead is this close to its exit.
static constexpr size_t MODULAR_RESERVE_AHEAD = 6; ///< Taxiing aircraft reserve this many tiles ahead (more to get off a runway or past oncoming traffic).
static constexpr uint16_t MODULAR_WAIT_REROUTE = 600; ///< Watchdog: ticks waiting before trying another gate, hangar or runway.
static constexpr uint16_t MODULAR_WAIT_GHOST = 2400;   ///< Watchdog: ticks waiting before squeezing past other aircraft, if the airport is jammed.
static constexpr uint16_t MODULAR_WAIT_GHOST_ALWAYS = 10000; ///< Watchdog: ticks waiting before squeezing past other aircraft, even at a busy airport.
static constexpr uint16_t MODULAR_WAIT_DEADLOCK = 150; ///< Watchdog: ticks everyone in a circle must have waited before it counts as a deadlock.
static constexpr uint64_t MODULAR_STALL_TICKS = 400;   ///< Watchdog: an airport where no aircraft got a taxi route for this long is jammed.
static constexpr uint MODULAR_HOLDING_PAD_RANGE = 12; ///< Taxi tiles at most to a holding ramp to wait on.
static constexpr uint MODULAR_TAKEOFF_TRAIL_TILES = 10; ///< A departure may start its roll once the one ahead on the same runway is this far down it.
static constexpr uint16_t MODULAR_BYPASS_WAIT = 48;   ///< Ticks behind an aircraft standing still before going round it on another lane.
static constexpr uint16_t MODULAR_WAIT_LOST = 300;    ///< Ticks without any route before the aircraft is reported lost.

/**
 * Forget everything about using a modular airport.
 * @param v The aircraft.
 */
void ResetModularAirportState(Aircraft *v)
{
	v->modular_phase = to_underlying(ModularPhase::None);
	v->modular_runway = INVALID_TILE;
	v->modular_runway_dir = DiagDirection::Invalid;
	v->modular_target = INVALID_TILE;
	v->modular_next = INVALID_TILE;
	v->modular_hold = 0;
	v->modular_path.clear();
}

/**
 * Get the phase of an aircraft at a modular airport.
 * @param v The aircraft.
 * @return The phase.
 */
static inline ModularPhase GetModularPhase(const Aircraft *v)
{
	return static_cast<ModularPhase>(v->modular_phase);
}

/**
 * Set the phase of an aircraft at a modular airport, and the matching classic airport state.
 * The classic state is kept meaningful because other code (GUI, orders, removal checks) looks at it.
 * @param v The aircraft.
 * @param phase The new phase.
 */
/** One landing or takeoff, for the airport's operations statistics. */
struct ModularOperation {
	uint64_t tick; ///< When it happened.
	bool landing; ///< Landing, or else a takeoff.
	uint32_t wait; ///< Landings: ticks from the start of the approach to touchdown.
};
static std::map<StationID, std::deque<ModularOperation>> _modular_operations; ///< Recent operations per airport. Not saved.
static std::map<VehicleID, uint64_t> _modular_approach_start; ///< When each aircraft began its approach. Not saved.
static constexpr uint64_t MODULAR_STATS_WINDOW = 30 * Ticks::DAY_TICKS; ///< The statistics cover the last 30 days.

/** Record a landing or a takeoff at the airport under the aircraft. */
static void RecordModularOperation(const Aircraft *v, bool landing)
{
	TileIndex t = TileVirtXY(v->x_pos, v->y_pos);
	if (!IsValidTile(t) || !IsTileType(t, TileType::Station)) return;
	uint32_t wait = 0;
	if (landing) {
		auto it = _modular_approach_start.find(v->index);
		if (it != _modular_approach_start.end()) {
			wait = static_cast<uint32_t>(TimerGameTick::counter - it->second);
			_modular_approach_start.erase(it);
		}
	}
	auto &ops = _modular_operations[GetStationIndex(t)];
	ops.push_back({TimerGameTick::counter, landing, wait});
	while (!ops.empty() && ops.front().tick + MODULAR_STATS_WINDOW < TimerGameTick::counter) ops.pop_front();
}

ModularAirportStats GetModularAirportStats(StationID st)
{
	ModularAirportStats stats{};
	auto it = _modular_operations.find(st);
	if (it == _modular_operations.end()) return stats;
	uint64_t wait_sum = 0;
	for (const ModularOperation &op : it->second) {
		if (op.tick > TimerGameTick::counter || op.tick + MODULAR_STATS_WINDOW < TimerGameTick::counter) continue;
		if (!op.landing) {
			stats.takeoffs++;
			continue;
		}
		stats.landings++;
		wait_sum += op.wait;
		stats.longest_wait = std::max<uint>(stats.longest_wait, op.wait);
	}
	if (stats.landings > 0) stats.average_wait = static_cast<uint>(wait_sum / stats.landings);
	/* Busiest day: count operations per day of the window. */
	std::map<uint64_t, uint> per_day;
	for (const ModularOperation &op : it->second) per_day[op.tick / Ticks::DAY_TICKS]++;
	for (const auto &[day, n] : per_day) stats.busiest_day = std::max(stats.busiest_day, n);
	return stats;
}

static void SetModularPhase(Aircraft *v, ModularPhase phase)
{
	if (phase != ModularPhase::TaxiOut) v->modular_ready_tick = 0;
	if (to_underlying(phase) != v->modular_phase) v->modular_gate_ready = 0;
	/* A new task starts with a clean slate: time spent in a hangar or at a gate isn't time stuck in traffic. */
	if (to_underlying(phase) != v->modular_phase) {
		v->modular_wait = 0;
		v->modular_wait_tile = INVALID_TILE;
	}
	/* Into or out of a hangar: redraw it, its door rolls up while an aircraft is inside. */
	if (phase == ModularPhase::InHangar || v->modular_phase == to_underlying(ModularPhase::InHangar)) MarkTileDirtyByTile(v->tile);
	if (phase == ModularPhase::Approach && v->modular_phase != to_underlying(ModularPhase::Approach)) _modular_approach_start[v->index] = TimerGameTick::counter;
	if (phase == ModularPhase::Rollout) RecordModularOperation(v, true);
	if (phase == ModularPhase::Climb && v->modular_phase == to_underlying(ModularPhase::TakeoffRoll)) RecordModularOperation(v, false);
	Debug(Facility::Misc, Severity::Debug1, "[modapt] t {} aircraft {} phase {} -> {} at tile {}x{} z {} speed {} order {}:{}", TimerGameTick::counter, v->unitnumber, v->modular_phase, to_underlying(phase), v->x_pos / TILE_SIZE, v->y_pos / TILE_SIZE, v->z_pos, v->cur_speed, to_underlying(v->current_order.GetType()), v->current_order.GetDestination().ToStationID().base());
	v->modular_phase = to_underlying(phase);
	if (phase == ModularPhase::AtGate) {
		v->modular_wave_released = false;
		v->modular_deice_state = 0;
		v->modular_deice_pad = INVALID_TILE;
	}
	switch (phase) {
		case ModularPhase::None:
		case ModularPhase::Approach:    v->state = FLYING; break;
		case ModularPhase::Final:       v->state = LANDING; break;
		case ModularPhase::Rollout:     v->state = ENDLANDING; break;
		case ModularPhase::TaxiIn:
		case ModularPhase::AtGate:
		case ModularPhase::TaxiOut:
		case ModularPhase::TaxiToHangar: v->state = TERM1; break;
		case ModularPhase::TakeoffRoll: v->state = STARTTAKEOFF; break;
		case ModularPhase::Climb:       v->state = ENDTAKEOFF; break;
		case ModularPhase::InHangar:    v->state = HANGAR; break;
	}
	/* Waiting counters start afresh in the air: holding legs count from zero. */
	if (phase == ModularPhase::Climb || phase == ModularPhase::Approach) {
		v->modular_wait = 0;
		v->modular_waits_for = VehicleID::Invalid();
	}
}

/**
 * Is the aircraft on the ground at its modular airport, taking up the tile it is on?
 * Aircraft inside a hangar don't take up the hangar tile.
 * @param v The aircraft.
 * @return \c true iff it is in a ground phase outside a hangar.
 */
static bool IsModularGroundPhase(const Aircraft *v)
{
	switch (GetModularPhase(v)) {
		case ModularPhase::Rollout:
		case ModularPhase::TaxiIn:
		case ModularPhase::AtGate:
		case ModularPhase::TaxiOut:
		case ModularPhase::TakeoffRoll:
		case ModularPhase::TaxiToHangar:
			return true;
		default:
			return false;
	}
}

/**
 * How many runway tiles does this aircraft need at least, to take off or to stop after landing?
 * Faster aircraft need longer runways: about 5 tiles for a jumbo jet, 9 for a supersonic one.
 * The runway itself must be one tile longer.
 * @param v The aircraft.
 * @return Number of tiles.
 */
static uint GetModularRunwayNeed(const Aircraft *v)
{
	return Clamp<uint>(v->vcache.cached_max_speed / 160, 2, 9);
}

/**
 * How heavy is the aircraft, from 0 (small) to 256 (the largest jets)? Based on its capacity.
 * @param v The aircraft.
 * @return Heaviness, 0..256.
 */
static uint GetModularHeaviness(const Aircraft *v)
{
	uint cap = v->cargo_cap + (v->Next() != nullptr ? v->Next()->cargo_cap : 0);
	if (cap <= 40) return 0;
	return std::min<uint>(256, (cap - 40) * 256 / 360);
}

bool IsModularWidebody(const Aircraft *v)
{
	return GetModularHeaviness(v) >= 128;
}

/** Units of the turnaround countdown (Aircraft::modular_hold while parked), in ticks. */
static constexpr uint MODULAR_TURNAROUND_UNIT = 8;

/**
 * How long does an aircraft stay at its gate to be serviced, unloaded and boarded, at least?
 * About two days for a small plane, up to six days for the biggest jets.
 * @param v The aircraft.
 * @return The turnaround time in units of MODULAR_TURNAROUND_UNIT ticks.
 */
static uint8_t GetModularTurnaround(const Aircraft *v)
{
	uint ticks = 2 * Ticks::DAY_TICKS + 4 * Ticks::DAY_TICKS * GetModularHeaviness(v) / 256;
	/* Freighters take longer: pallets and containers, not passengers walking off. */
	if (IsValidCargoType(v->cargo_type) && !IsCargoInClass(v->cargo_type, CargoClass::Passengers)) ticks = (ticks * 3 + 2 * Ticks::DAY_TICKS) * 3 / 4;
	return static_cast<uint8_t>(std::min<uint>(255, ticks / MODULAR_TURNAROUND_UNIT));
}

/**
 * How far is the turnaround of a parked aircraft? Used to draw the service vehicles at its gate.
 * @param v The aircraft.
 * @return -1 if it isn't being serviced, else 0 (just parked) to 256 (done).
 */
int GetModularServiceProgress(const Aircraft *v)
{
	if (v->modular_phase != to_underlying(ModularPhase::AtGate)) return -1;
	/* Turnaround done but still loading (or waiting for its slot): the crews stay with the aircraft. */
	if (v->modular_hold == 0) return v->current_order.IsType(OT_LOADING) ? 220 : -1;
	uint total = GetModularTurnaround(v);
	if (total == 0) return -1;
	return static_cast<int>((total - std::min<uint>(v->modular_hold, total)) * 256 / total);
}

/**
 * How many tiles of a runway of length \a len does this aircraft roll before lifting off?
 * Heavy jets use most of the runway (about 85% for the largest); light aircraft much less.
 * Lighter aircraft often start their run at an intersection, where less runway is left.
 * @param v The aircraft.
 * @param len Runway length.
 * @return Tiles to roll.
 */
static uint GetModularTakeoffRoll(const Aircraft *v, uint len)
{
	uint frac = 77 + GetModularHeaviness(v) * 141 / 256; // 30% .. 85%, in 1/256ths.
	uint roll = std::max(GetModularRunwayNeed(v), len * frac / 256);
	return std::min(roll, len - 1);
}

/**
 * How many tiles past the threshold does this aircraft roll before it can turn off after landing?
 * @param v The aircraft.
 * @param len Runway length.
 * @return Tiles to roll.
 */
static uint GetModularLandingRoll(const Aircraft *v, uint len)
{
	/* Like a real landing: about a fifth of the runway for a small jet, over a third for a heavy one, and
	 * never less than twice what the aircraft needs. Braking to make the very first exit looked like a
	 * carrier landing. */
	uint need = GetModularRunwayNeed(v);
	uint frac = 56 + GetModularHeaviness(v) * 40 / 256; // 22% .. 37%, in 1/256ths.
	uint roll = std::max(need * 2, len * frac / 256);
	return std::min(roll, len - 1);
}

/**
 * Build a movement target for #AircraftController at absolute pixel coordinates.
 * @param st The airport the coordinates are relative to.
 * @param px Absolute x coordinate in pixels.
 * @param py Absolute y coordinate in pixels.
 * @param flags Movement flags.
 * @param dir Direction to face once there (only used with ExactPosition).
 * @return The movement target.
 */
static AirportMovingData MakeModularTarget(const Station *st, int px, int py, AirportMovingDataFlags flags, Direction dir = Direction::N)
{
	int bx = TileX(st->airport.tile) * TILE_SIZE;
	int by = TileY(st->airport.tile) * TILE_SIZE;
	return AirportMovingData{static_cast<int16_t>(px - bx), static_cast<int16_t>(py - by), flags, dir};
}

/** Pixel x coordinate of the centre of a tile. @param t The tile. @return The coordinate. */
static int TileCentreX(TileIndex t) { return TileX(t) * TILE_SIZE + TILE_SIZE / 2; }
/** Pixel y coordinate of the centre of a tile. @param t The tile. @return The coordinate. */
static int TileCentreY(TileIndex t) { return TileY(t) * TILE_SIZE + TILE_SIZE / 2; }

/**
 * The direction aircraft use a runway in, following the airport's wind: everyone lands and takes off the same way.
 * @param st The airport.
 * @param axis The runway's axis.
 * @return Direction of travel along the runway.
 */
static DiagDirection GetRunwayFlowDir(const Station *st, Axis axis)
{
	TileIndexDiffC w = TileIndexDiffCByDir(st->airport.modular_wind);
	if (axis == Axis::X) return w.x > 0 ? DiagDirection::SW : DiagDirection::NE;
	return w.y > 0 ? DiagDirection::SE : DiagDirection::NW;
}

/**
 * The threshold (start) of a runway when used in direction \a dir.
 * @param rwy The runway.
 * @param dir Direction of travel.
 * @return The first tile of the runway in that direction.
 */
static TileIndex GetRunwayThreshold(const ModularRunway &rwy, DiagDirection dir)
{
	return dir == AxisToDiagDir(rwy.axis) ? rwy.GetTile(0) : rwy.GetTile(rwy.length - 1);
}

/**
 * Position of a tile along a runway.
 * @param rwy The runway.
 * @param t A tile of the runway.
 * @return Its index, 0 .. length - 1.
 */
static uint GetRunwayIndex(const ModularRunway &rwy, TileIndex t)
{
	return rwy.axis == Axis::X ? TileX(t) - TileX(rwy.start) : TileY(t) - TileY(rwy.start);
}

/**
 * How much runway is there ahead of a tile, in the direction of travel, counting the tile itself?
 * @param rwy The runway.
 * @param from A tile of the runway (the threshold, or an intersection to take off from).
 * @param dir Direction of travel.
 * @return Tiles of runway ahead.
 */
static uint GetRunwayAhead(const ModularRunway &rwy, TileIndex from, DiagDirection dir)
{
	uint idx = GetRunwayIndex(rwy, from);
	return dir == AxisToDiagDir(rwy.axis) ? rwy.length - idx : idx + 1;
}

/**
 * The runway an aircraft is using, rebuilt from its threshold and direction.
 * @param v The aircraft.
 * @return The runway, if it still exists.
 */
static std::optional<ModularRunway> GetAircraftRunway(const Aircraft *v)
{
	if (!IsValidTile(v->modular_runway) || v->modular_runway_dir == DiagDirection::Invalid) return std::nullopt;
	return FindModularRunwayAt(v->modular_runway, DiagDirToAxis(v->modular_runway_dir));
}

/**
 * Do two runways share a tile (the same runway, or a crossing)?
 * @param a First runway.
 * @param b Second runway.
 * @return \c true iff they share a tile.
 */
static bool RunwaysOverlap(const ModularRunway &a, const ModularRunway &b)
{
	if (a.axis == b.axis) return a.start == b.start;
	for (uint i = 0; i < a.length; i++) {
		if (b.Contains(a.GetTile(i))) return true;
	}
	return false;
}

/**
 * Snapshot of the traffic at one modular airport: who stands on or has reserved which tile,
 * who uses which runway, which gates are claimed. Rebuilt once per tick when first needed and
 * kept up to date within the tick as aircraft reserve routes, so busy airports stay fast.
 */
struct ModularTraffic {
	uint64_t tick = UINT64_MAX; ///< Game tick this snapshot was built for.
	size_t vehicles = 0; ///< Vehicles in the pool when it was built: one deleted since (a crash) makes it stale.
	std::unordered_map<uint32_t, VehicleID> taken; ///< Tile -> aircraft standing on it or with it reserved.
	std::vector<std::pair<ModularRunway, VehicleID>> runway_users; ///< Aircraft landing, rolling out or taking off.
	std::unordered_map<uint32_t, VehicleID> gates; ///< Gate tile -> aircraft that claimed it.
	std::unordered_map<uint32_t, uint8_t> flow; ///< Tile -> direction its holder drives through it (0xFF: stops there).
	uint taxi_out = 0; ///< Aircraft taxiing out to take off.
	uint departure_runways = 0; ///< Runways for departures (cached per layout).
	uint32_t roles_version = UINT32_MAX; ///< Layout version #departure_runways was counted for.
};

static uint CountModularDepartureRunways(const Station *st);

/**
 * Where is an aircraft taxiing to?
 * @param a The aircraft.
 * @return Its goal tile, or INVALID_TILE.
 */
static TileIndex GetModularGoal(const Aircraft *a)
{
	switch (GetModularPhase(a)) {
		case ModularPhase::TaxiOut: return a->modular_runway;
		case ModularPhase::TaxiIn:
		case ModularPhase::TaxiToHangar: return a->modular_target;
		default: return INVALID_TILE;
	}
}

/**
 * Direction of the step from \a a to its neighbour \a b.
 * @param a From.
 * @param b To, a neighbour of \a a.
 * @return The DiagDirection as a number.
 */
static uint8_t ModularStepDir(TileIndex a, TileIndex b)
{
	for (DiagDirection d : EnumRange(DiagDirection::End)) {
		if (TileAddByDiagDir(a, d) == b) return to_underlying(d);
	}
	return 0xFF;
}

/**
 * Record the directions an aircraft drives through its current tile and reserved route.
 * @param tr The traffic snapshot.
 * @param a The aircraft.
 */
static void NoteModularFlow(struct ModularTraffic &tr, const Aircraft *a)
{
	TileIndex prev = TileVirtXY(a->x_pos, a->y_pos);
	for (TileIndex t : a->modular_path) {
		tr.flow[prev.base()] = ModularStepDir(prev, t);
		prev = t;
	}
	tr.flow[prev.base()] = 0xFF;
}

/** Traffic snapshots per station. */
static std::unordered_map<uint16_t, ModularTraffic> _modular_traffic;

/**
 * Get the up-to-date traffic snapshot of a modular airport.
 * @param st The airport.
 * @return The snapshot.
 */
static ModularTraffic &GetModularTraffic(const Station *st)
{
	ModularTraffic &tr = _modular_traffic[st->index.base()];
	if (tr.tick == TimerGameTick::counter && tr.vehicles == Vehicle::GetNumItems()) return tr;

	tr.tick = TimerGameTick::counter;
	tr.vehicles = Vehicle::GetNumItems();
	tr.taken.clear();
	tr.runway_users.clear();
	tr.gates.clear();
	tr.flow.clear();
	tr.taxi_out = 0;
	if (tr.roles_version != st->airport.modular_layout_version) {
		tr.roles_version = st->airport.modular_layout_version;
		tr.departure_runways = CountModularDepartureRunways(st);
	}
	for (const Aircraft *a : Aircraft::Iterate()) {
		if (!a->IsNormalAircraft()) continue;
		ModularPhase phase = GetModularPhase(a);
		/* Departing aircraft already head for their next airport: count them by where they are. */
		if (phase == ModularPhase::TaxiOut) {
			TileIndex here = TileVirtXY(a->x_pos, a->y_pos);
			if (IsModularAirportTileOf(here, st->index) && a->modular_hold_state == 0) tr.taxi_out++; // Not those parked on a holding ramp.
		}
		if (a->targetairport != st->index) continue;
		if (IsModularGroundPhase(a)) tr.taken[TileVirtXY(a->x_pos, a->y_pos).base()] = a->index;
		for (TileIndex t : a->modular_path) tr.taken[t.base()] = a->index;
		if (IsModularGroundPhase(a)) NoteModularFlow(tr, a);
		if (phase == ModularPhase::Final || phase == ModularPhase::Rollout || phase == ModularPhase::TakeoffRoll) {
			std::optional<ModularRunway> rwy = GetAircraftRunway(a);
			if (rwy.has_value()) tr.runway_users.emplace_back(*rwy, a->index);
		}
		if ((phase == ModularPhase::Rollout || phase == ModularPhase::TaxiIn || phase == ModularPhase::AtGate) && IsValidTile(a->modular_target)) {
			tr.gates[a->modular_target.base()] = a->index;
		}
		if (IsModularGroundPhase(a)) {
			TileIndex here = TileVirtXY(a->x_pos, a->y_pos);
			if (IsModularAirportTileOf(here, st->index) && GetAirportPiece(here) == AirportPiece::Gate) tr.gates[here.base()] = a->index;
		}
	}
	return tr;
}

/**
 * Which aircraft (other than \a self) holds a tile?
 * @param st The airport.
 * @param t The tile.
 * @param self The aircraft asking.
 * @return The other aircraft, or nullptr when the tile is free for \a self.
 */
static const Aircraft *GetModularTileHolder(const Station *st, TileIndex t, const Aircraft *self)
{
	const ModularTraffic &tr = GetModularTraffic(st);
	auto it = tr.taken.find(t.base());
	if (it == tr.taken.end() || it->second == self->index) return nullptr;
	return Aircraft::Get(it->second);
}

/**
 * Is a ground tile taken by another aircraft: standing on it, or with it in its reserved route?
 * @param st The airport.
 * @param t The tile.
 * @param self The aircraft asking; it is ignored.
 * @return \c true iff the tile is taken.
 */
static bool IsModularTileTaken(const Station *st, TileIndex t, const Aircraft *self)
{
	return GetModularTileHolder(st, t, self) != nullptr;
}

/**
 * Is a runway in use by another aircraft: landing, rolling out, taking off,
 * standing on it, or with a reserved taxi route over it?
 * @param st The airport.
 * @param rwy The runway.
 * @param self The aircraft asking; it is ignored.
 * @return \c true iff someone else uses the runway.
 */
static bool IsModularRunwayBusy(const Station *st, const ModularRunway &rwy, const Aircraft *self)
{
	const ModularTraffic &tr = GetModularTraffic(st);
	for (const auto &[other, id] : tr.runway_users) {
		if (id != self->index && RunwaysOverlap(other, rwy)) return true;
	}
	for (uint i = 0; i < rwy.length; i++) {
		auto it = tr.taken.find(rwy.GetTile(i).base());
		if (it != tr.taken.end() && it->second != self->index) return true;
	}
	return false;
}

static bool IsModularRunwayTile(TileIndex t);
static TileIndex ChooseModularRunwayExit(const Aircraft *v, const Station *st, const ModularRunway &rwy, bool strict);
static void FaceModularWayAhead(Aircraft *v);

/** Aircraft waiting to cross a runway, by the runway's start tile: since when. The tower then leaves a gap in the arrivals. */
static std::map<uint32_t, uint64_t> _modular_crossing_demand;
/** Per runway: first and last tick of the current stream of aircraft crossing it (see IsModularRunwayClearForTakeoff). */
static std::map<uint32_t, std::pair<uint64_t, uint64_t>> _modular_crossing_stream;
static constexpr uint64_t MODULAR_CROSSING_STREAM_GAP = 24; ///< A crossing stream ends when nobody crossed for this long.
static constexpr uint64_t MODULAR_CROSSING_STREAM_MAX = 120; ///< A departure waits at most this long for a crossing stream.
/** Ticks aircraft wait to cross a runway before the tower holds the next arrival to let them across. */
static constexpr uint64_t MODULAR_CROSSING_GAP_AFTER = 40;
static constexpr uint64_t MODULAR_CROSSING_GAP_MAX = 400; ///< Departures stop holding for crossing aircraft after this long, in case those wait for something else.

/**
 * May \a v start its final approach to its runway? Only one aircraft uses a runway at a time: nobody
 * else may be on final or taking off, and the aircraft before must have turned off, or be about to
 * (within a few tiles of its exit); if it hasn't by touchdown, \a v goes around.
 * @param st The airport.
 * @param rwy The runway.
 * @param v The aircraft at the final approach fix.
 * @return \c true iff it is cleared to land.
 */
static bool IsModularRunwayClearForLanding(const Station *st, const ModularRunway &rwy, const Aircraft *v)
{
	/* Aircraft have been waiting to cross: leave them a gap first. */
	auto demand = _modular_crossing_demand.find(rwy.start.base());
	if (demand != _modular_crossing_demand.end()) {
		uint64_t waited = TimerGameTick::counter - demand->second;
		if (waited > Ticks::DAY_TICKS * 10) {
			_modular_crossing_demand.erase(demand); // Stale: nobody asked for a while.
		} else if (waited >= MODULAR_CROSSING_GAP_AFTER) {
			Debug(Facility::Misc, Severity::Debug2, "[modapt] hold {}: gap for aircraft crossing runway {}x{}", v->unitnumber, TileX(rwy.start), TileY(rwy.start));
			return false;
		}
	}
	const ModularTraffic &tr = GetModularTraffic(st);
	TileIndex threshold = v->modular_runway;
	for (const auto &[other, id] : tr.runway_users) {
		if (id == v->index || !RunwaysOverlap(other, rwy)) continue;
		const Aircraft *a = Aircraft::Get(id);
		if (GetModularPhase(a) == ModularPhase::Rollout && a->modular_runway == threshold && IsValidTile(a->modular_target) &&
				a->modular_target != rwy.GetTile(0) && a->modular_target != rwy.GetTile(rwy.length - 1) &&
				DistanceManhattan(TileVirtXY(a->x_pos, a->y_pos), a->modular_target) <= MODULAR_TRAIL_TILES) {
			continue; // About to turn off: it will be gone by the time we touch down, or we go around.
		}
		Debug(Facility::Misc, Severity::Debug2, "[modapt] hold {}: runway {}x{} in use by {} phase {}", v->unitnumber, TileX(v->modular_runway), TileY(v->modular_runway), a->unitnumber, a->modular_phase);
		return false;
	}
	/* There must be a free exit to turn off at. */
	if (ChooseModularRunwayExit(v, st, rwy, true) == INVALID_TILE) {
		Debug(Facility::Misc, Severity::Debug2, "[modapt] hold {}: no free exit", v->unitnumber);
		return false;
	}

	/* Nobody may stand on or cross the runway, apart from aircraft that just landed here. */
	for (uint i = 0; i < rwy.length; i++) {
		auto it = tr.taken.find(rwy.GetTile(i).base());
		if (it == tr.taken.end() || it->second == v->index) continue;
		const Aircraft *a = Aircraft::Get(it->second);
		if (GetModularPhase(a) == ModularPhase::Rollout && a->modular_runway == threshold) continue; // Checked above.
		if (GetModularPhase(a) == ModularPhase::TaxiIn && a->modular_runway == threshold && !a->modular_path.empty() && !IsModularRunwayTile(a->modular_path.front())) continue;
		Debug(Facility::Misc, Severity::Debug2, "[modapt] hold {}: tile {}x{} taken by {} phase {}", v->unitnumber, TileX(rwy.GetTile(i)), TileY(rwy.GetTile(i)), a->unitnumber, a->modular_phase);
		return false;
	}
	return true;
}

/**
 * May \a v take off from its runway now? Nobody may be landing, rolling out or taking off on it, and
 * nobody may stand on or cross the part of the runway the takeoff roll uses (plus a margin); aircraft
 * standing further down the runway don't matter.
 * @param st The airport.
 * @param rwy The runway.
 * @param v The departing aircraft; its runway threshold and direction are set.
 * @return \c true iff it is cleared for takeoff.
 */
/**
 * First come, first served at the runway: an aircraft that reached the runway earlier, from any side, lines up first,
 * so nobody cuts in front of the one waiting at the end.
 * @param rwy The takeoff runway.
 * @param v The aircraft asking to line up.
 * @return \c true if it is \a v's turn.
 */
static bool IsModularTurnToLineUp(const ModularRunway &rwy, const Aircraft *v)
{
	if (!MODULAR_TAKEOFF_FIFO || v->modular_wait > 300) return true; // Never wait for ever on someone who can't come.
	for (const Aircraft *a : Aircraft::Iterate()) {
		if (a == v || !a->IsNormalAircraft() || a->modular_ready_tick == 0 || GetModularPhase(a) != ModularPhase::TaxiOut) continue;
		if (a->modular_runway == INVALID_TILE || !rwy.Contains(a->modular_runway)) continue;
		if (a->modular_ready_tick > v->modular_ready_tick || (a->modular_ready_tick == v->modular_ready_tick && a->index > v->index)) continue;
		if (a->modular_waits_for == v->index) continue; // It waits for us: go, or neither moves.
		Debug(Facility::Misc, Severity::Debug2, "[modapt] hold {}: {} was at the runway first", v->unitnumber, a->unitnumber);
		return false;
	}
	return true;
}

static bool IsModularRunwayClearForTakeoff(const Station *st, const ModularRunway &rwy, const Aircraft *v, bool line_up = false)
{
	/* Aircraft taxiing in have been waiting to cross: let them across between two departures. A cap on the
	 * wait keeps this from ever blocking both sides for good. */
	auto demand = _modular_crossing_demand.find(rwy.start.base());
	if (demand != _modular_crossing_demand.end()) {
		uint64_t waited = TimerGameTick::counter - demand->second;
		if (waited >= MODULAR_CROSSING_GAP_AFTER && waited < MODULAR_CROSSING_GAP_AFTER + MODULAR_CROSSING_GAP_MAX) {
			Debug(Facility::Misc, Severity::Debug2, "[modapt] hold {}: takeoff waits for aircraft crossing runway {}x{}", v->unitnumber, TileX(rwy.start), TileY(rwy.start));
			return false;
		}
	}
	/* Aircraft are crossing behind the last departure: let the whole line across before rolling (within limits). */
	if (!line_up) {
		auto stream = _modular_crossing_stream.find(rwy.start.base());
		if (stream != _modular_crossing_stream.end() && TimerGameTick::counter - stream->second.second <= MODULAR_CROSSING_STREAM_GAP &&
				TimerGameTick::counter - stream->second.first < MODULAR_CROSSING_STREAM_MAX) {
			Debug(Facility::Misc, Severity::Debug2, "[modapt] hold {}: takeoff waits for the line crossing runway {}x{}", v->unitnumber, TileX(rwy.start), TileY(rwy.start));
			return false;
		}
	}
	const ModularTraffic &tr = GetModularTraffic(st);
	for (const auto &[other, id] : tr.runway_users) {
		if (id == v->index || !RunwaysOverlap(other, rwy)) continue;
		/* "Line up and wait": the aircraft ahead is rolling away from us down the same runway. */
		const Aircraft *a = Aircraft::Get(id);
		/* Rolling: once the departure ahead is well down the same runway it is as good as airborne, so the next one
		 * starts its roll instead of waiting for it to lift off and climb away. */
		if (!line_up && GetModularPhase(a) == ModularPhase::TakeoffRoll && a->modular_runway_dir == v->modular_runway_dir &&
				rwy.Contains(TileVirtXY(a->x_pos, a->y_pos)) &&
				GetRunwayAhead(rwy, v->modular_runway, v->modular_runway_dir) >= GetRunwayAhead(rwy, TileVirtXY(a->x_pos, a->y_pos), v->modular_runway_dir) + MODULAR_TAKEOFF_TRAIL_TILES) {
			continue;
		}
		if (line_up && GetModularPhase(a) == ModularPhase::TakeoffRoll && a->modular_runway_dir == v->modular_runway_dir &&
				rwy.Contains(TileVirtXY(a->x_pos, a->y_pos)) && GetRunwayAhead(rwy, v->modular_runway, v->modular_runway_dir) > GetRunwayAhead(rwy, TileVirtXY(a->x_pos, a->y_pos), v->modular_runway_dir) + 3) {
			continue;
		}
		return false;
	}
	if (line_up) return true; // Lining up behind a departure: the roll itself waits for the full check.
	/* The roll starts where the aircraft lines up: the threshold, or an intersection further down. */
	bool forward = v->modular_runway_dir == AxisToDiagDir(rwy.axis);
	uint from = GetRunwayIndex(rwy, v->modular_runway);
	uint ahead = GetRunwayAhead(rwy, v->modular_runway, v->modular_runway_dir);
	uint used = std::min(ahead, GetModularTakeoffRoll(v, ahead) + 3);
	for (uint i = 0; i < used; i++) {
		TileIndex t = rwy.GetTile(forward ? from + i : from - i);
		auto it = tr.taken.find(t.base());
		if (it != tr.taken.end() && it->second != v->index) return false;
	}
	return true;
}

/**
 * Record, within the current tick, that \a v now uses a runway (so others see it straight away).
 * @param v The aircraft.
 * @param st The airport.
 */
static void NoteModularRunwayUser(const Aircraft *v, const Station *st)
{
	std::optional<ModularRunway> rwy = GetAircraftRunway(v);
	if (rwy.has_value()) GetModularTraffic(st).runway_users.emplace_back(*rwy, v->index);
}

/**
 * Is a gate free (not assigned to another aircraft)?
 * @param st The airport.
 * @param gate The gate tile.
 * @param self The aircraft asking; it is ignored.
 * @return \c true iff nobody else uses the gate.
 */
static bool IsModularGateFree(const Station *st, TileIndex gate, const Aircraft *self)
{
	const ModularTraffic &tr = GetModularTraffic(st);
	auto it = tr.gates.find(gate.base());
	return it == tr.gates.end() || it->second == self->index;
}

/**
 * Can an aircraft taxi directly from one tile to a neighbouring one?
 * Hangars can only be entered and left through their entrance; one-way taxiways only along their arrows.
 * @param st The airport.
 * @param a The tile it drives from.
 * @param b The neighbour it drives to.
 * @return \c true iff the move is allowed.
 */
static bool CanModularTaxiBetween(const Station *st, TileIndex a, TileIndex b)
{
	if (!IsModularAirportTileOf(a, st->index) || !IsModularAirportTileOf(b, st->index)) return false;
	if (!IsTaxiablePiece(GetAirportPiece(a)) || !IsTaxiablePiece(GetAirportPiece(b))) return false;
	if (GetAirportPiece(a) == AirportPiece::Hangar && TileAddByDiagDir(a, GetAirportPieceDirection(a)) != b) return false;
	if (GetAirportPiece(b) == AirportPiece::Hangar && TileAddByDiagDir(b, GetAirportPieceDirection(b)) != a) return false;
	/* One-way taxiways: never drive against the arrows, neither leaving nor entering. */
	DiagDirection move = DiagdirBetweenTiles(a, b);
	if (IsOneWayTaxiway(a) && move == ReverseDiagDir(GetOneWayDirection(a))) return false;
	if (IsOneWayTaxiway(b) && move == ReverseDiagDir(GetOneWayDirection(b))) return false;
	return true;
}

/**
 * Is this a tile aircraft may only start or end a route on (gates and hangars)?
 * @param t The tile.
 * @return \c true for gates and hangars.
 */
static bool IsModularEndpointOnly(TileIndex t)
{
	AirportPiece p = GetAirportPiece(t);
	return p == AirportPiece::Gate || p == AirportPiece::Hangar || (p == AirportPiece::Taxiway && IsHoldingPad(t));
}

/**
 * Is \a t a runway tile?
 * @param t The tile, a modular airport tile.
 * @return \c true iff it is a runway piece.
 */
static bool IsModularRunwayTile(TileIndex t)
{
	return GetAirportPiece(t) == AirportPiece::Runway;
}

/** Taxi distance fields per goal, per station; thrown away when the airport's layout changes. */
struct ModularDistanceCache {
	uint32_t layout_version = UINT32_MAX; ///< Airport layout these distances belong to.
	TileIndex origin = INVALID_TILE; ///< North tile of the airport area.
	uint w = 0; ///< Width of the airport area.
	uint h = 0; ///< Height of the airport area.
	std::unordered_map<uint32_t, std::vector<uint16_t>> by_goal; ///< Goal tile -> distance of every tile (UINT16_MAX = unreachable).
};
static std::unordered_map<uint16_t, ModularDistanceCache> _modular_distances;

/** Extra cost of a taxiway tile driven in the left lane of a two-lane taxiway. */
static constexpr uint MODULAR_LEFT_LANE_COST = 2;

/**
 * Is an aircraft on \a t driving in direction \a dir in the left lane of a two-lane taxiway?
 * That is: on its right runs a parallel taxiway lane (a taxiway tile beside it, and beside the next tile too).
 * @param st The airport.
 * @param t The tile.
 * @param dir Direction of travel.
 * @return \c true if it should rather use the other lane.
 */
static bool IsModularLeftLane(const Station *st, TileIndex t, DiagDirection dir)
{
	if (!IsModularAirportTileOf(t, st->index) || GetAirportPiece(t) != AirportPiece::Taxiway || IsOneWayTaxiway(t)) return false;
	TileIndex right = TileAddByDiagDir(t, ChangeDiagDir(dir, DiagDirDiff::Right90));
	TileIndex ahead = TileAddByDiagDir(t, dir);
	TileIndex ahead_right = TileAddByDiagDir(right, dir);
	auto is_lane = [&](TileIndex x) { return IsValidTile(x) && IsModularAirportTileOf(x, st->index) && GetAirportPiece(x) == AirportPiece::Taxiway && !IsOneWayTaxiway(x); };
	return is_lane(right) && is_lane(ahead) && is_lane(ahead_right);
}

/**
 * Taxi distances from every tile of a modular airport to \a goal (cached).
 * Aircraft taxi over taxiways and runways (runways are avoided where possible);
 * gates and hangars can only be the start or end of a route, never passed through.
 * @param st The airport.
 * @param goal The destination tile.
 * @param[out] cache The cache, for indexing the result.
 * @return Distance of every tile in the airport area, indexed by (y - origin y) * w + (x - origin x).
 */
static constexpr uint MODULAR_DEPARTURE_LINE_COST = 6; ///< Extra cost per tile for driving along a departure line, on the way to a gate.

/**
 * Is driving from \a n to \a t a step along a departure line: a two-way taxiway right beside a runway, going the way
 * the runway runs?
 * @param st The airport.
 * @param n Tile driven from.
 * @param t Tile driven to.
 * @param dir Direction from \a t to \a n (the search runs back from the goal).
 */
static bool IsModularDepartureLineStep(const Station *st, TileIndex n, TileIndex t, DiagDirection dir)
{
	if (GetAirportPiece(n) != AirportPiece::Taxiway || GetAirportPiece(t) != AirportPiece::Taxiway) return false;
	if (IsOneWayTaxiway(n) || IsOneWayTaxiway(t)) return false; // A lane laid out for this.
	Axis along = DiagDirToAxis(dir);
	for (DiagDirection side : EnumRange(DiagDirection::End)) {
		if (DiagDirToAxis(side) == along) continue;
		TileIndex r = TileAddByDiagDir(n, side);
		if (IsValidTile(r) && IsModularAirportTileOf(r, st->index) && GetAirportPiece(r) == AirportPiece::Runway && !IsRunwayCrossing(r) && GetRunwayAxis(r) == along) return true;
	}
	return false;
}

static const std::vector<uint16_t> &ModularTaxiDistances(const Station *st, TileIndex goal, const ModularDistanceCache *&cache)
{
	ModularDistanceCache &c = _modular_distances[st->index.base()];
	if (c.layout_version != st->airport.modular_layout_version || c.origin != st->airport.tile || c.w != st->airport.w || c.h != st->airport.h || c.by_goal.size() > 1024) {
		c.by_goal.clear();
		c.layout_version = st->airport.modular_layout_version;
		c.origin = st->airport.tile;
		c.w = st->airport.w;
		c.h = st->airport.h;
	}
	cache = &c;
	auto found = c.by_goal.find(goal.base());
	if (found != c.by_goal.end()) return found->second;

	std::vector<uint16_t> &dist = c.by_goal[goal.base()];
	dist.assign(static_cast<size_t>(c.w) * c.h, UINT16_MAX);
	auto index = [&](TileIndex t) -> int {
		int x = static_cast<int>(TileX(t)) - static_cast<int>(TileX(c.origin));
		int y = static_cast<int>(TileY(t)) - static_cast<int>(TileY(c.origin));
		if (x < 0 || y < 0 || x >= static_cast<int>(c.w) || y >= static_cast<int>(c.h)) return -1;
		return y * static_cast<int>(c.w) + x;
	};

	int gi = index(goal);
	if (gi < 0) return dist;
	const bool goal_is_runway = GetAirportPiece(goal) == AirportPiece::Runway;
	using Entry = std::pair<uint, uint32_t>;
	std::priority_queue<Entry, std::vector<Entry>, std::greater<>> queue;
	dist[gi] = 0;
	queue.emplace(0, goal.base());
	while (!queue.empty()) {
		auto [d, tb] = queue.top();
		queue.pop();
		TileIndex t{tb};
		if (dist[index(t)] < d) continue;
		if (t != goal && IsModularEndpointOnly(t)) continue;

		for (DiagDirection dir : EnumRange(DiagDirection::End)) {
			TileIndex n = TileAddByDiagDir(t, dir);
			if (!CanModularTaxiBetween(st, n, t)) continue; // The aircraft drives from n to t.
			int ni = index(n);
			if (ni < 0) continue;
			uint step = (GetAirportPiece(n) == AirportPiece::Runway) ? MODULAR_RUNWAY_TILE_COST : 1;
			/* The search runs back from the goal: an aircraft drives from n to t. Driving onto a runway
			 * sideways to cross it costs extra, so taxiways around the runway ends (end-arounds) get used
			 * when they are not a long way round. */
			if (t != goal && GetAirportPiece(t) == AirportPiece::Runway && GetAirportPiece(n) != AirportPiece::Runway &&
					!IsRunwayCrossing(t) && GetRunwayAxis(t) != DiagDirToAxis(dir)) {
				step += MODULAR_RUNWAY_CROSS_COST;
			}
			/* Keep right: on a two-lane taxiway, driving in the left lane costs extra, so the two
			 * directions use different lanes and don't meet head-on. */
			if (IsModularLeftLane(st, n, ReverseDiagDir(dir))) step += MODULAR_LEFT_LANE_COST;
			/* On the way to a gate or hangar, keep off the departure lines: driving along a taxiway right beside
			 * a runway, where departures queue for it, costs extra, so arrivals cross it to the next lane rather
			 * than join the line and crawl along at the takeoff rate (they jammed the crossings at ATL). */
			if (!goal_is_runway && IsModularDepartureLineStep(st, n, t, dir)) step += MODULAR_DEPARTURE_LINE_COST;
			uint nd = std::min<uint>(UINT16_MAX - 1, d + step);
			if (nd < dist[ni]) {
				dist[ni] = static_cast<uint16_t>(nd);
				queue.emplace(nd, n.base());
			}
		}
	}
	return dist;
}

/**
 * Plan a taxi route.
 * @param st The airport.
 * @param from Start tile.
 * @param goal Destination.
 * @return The tiles to drive over, excluding \a from and including \a goal; empty if there is no route.
 */
static std::vector<TileIndex> PlanModularRoute(const Station *st, TileIndex from, TileIndex goal)
{
	std::vector<TileIndex> route;
	if (from == goal) return route;
	const ModularDistanceCache *c;
	const std::vector<uint16_t> &dist = ModularTaxiDistances(st, goal, c);
	auto lookup = [&](TileIndex t) -> uint {
		int x = static_cast<int>(TileX(t)) - static_cast<int>(TileX(c->origin));
		int y = static_cast<int>(TileY(t)) - static_cast<int>(TileY(c->origin));
		if (x < 0 || y < 0 || x >= static_cast<int>(c->w) || y >= static_cast<int>(c->h)) return UINT16_MAX;
		return dist[y * c->w + x];
	};

	TileIndex cur = from;
	while (cur != goal && route.size() < MODULAR_MAX_ROUTE) {
		TileIndex best = INVALID_TILE;
		uint best_dist = UINT16_MAX;
		for (DiagDirection dir : EnumRange(DiagDirection::End)) {
			TileIndex n = TileAddByDiagDir(cur, dir);
			if (!CanModularTaxiBetween(st, cur, n)) continue;
			if (n != goal && IsModularEndpointOnly(n)) continue;
			uint d = lookup(n);
			if (d < best_dist) {
				best_dist = d;
				best = n;
			}
		}
		if (best == INVALID_TILE) return {};
		route.push_back(best);
		cur = best;
	}
	if (cur != goal) return {};
	return route;
}

/**
 * Length of the taxi route between two tiles.
 * @param st The airport.
 * @param from Start tile.
 * @param goal Destination.
 * @return Number of tiles, or UINT_MAX without a route.
 */
static uint ModularRouteLength(const Station *st, TileIndex from, TileIndex goal)
{
	if (from == goal) return 0;
	/* Read it from the cached distances to the goal rather than planning the whole route: with a thousand aircraft
	 * choosing runways and ramps, planning every candidate route was most of the game's time. */
	const ModularDistanceCache *c;
	const std::vector<uint16_t> &dist = ModularTaxiDistances(st, goal, c);
	int x = static_cast<int>(TileX(from)) - static_cast<int>(TileX(c->origin));
	int y = static_cast<int>(TileY(from)) - static_cast<int>(TileY(c->origin));
	if (x < 0 || y < 0 || x >= static_cast<int>(c->w) || y >= static_cast<int>(c->h)) return UINT_MAX;
	uint16_t d = dist[static_cast<size_t>(y) * c->w + x];
	return d == UINT16_MAX ? UINT_MAX : d;
}

/**
 * Debug: the taxi route between two tiles of a player-built airport.
 * @param from Start tile.
 * @param goal Destination.
 * @return The tiles of the route, empty if there is none.
 */
std::vector<TileIndex> DebugModularRoute(TileIndex from, TileIndex goal)
{
	if (!IsModularAirportTile(from)) return {};
	return PlanModularRoute(Station::GetByTile(from), from, goal);
}

/**
 * Reserve tiles of a route for \a v and let the traffic snapshot know straight away.
 * @param v The aircraft.
 * @param st The airport.
 * @param first First route tile to reserve.
 * @param last One past the last route tile to reserve.
 */
static void SetModularPath(Aircraft *v, const Station *st, std::vector<TileIndex>::const_iterator first, std::vector<TileIndex>::const_iterator last)
{
	v->modular_path.assign(first, last);
	ModularTraffic &tr = GetModularTraffic(st);
	for (TileIndex t : v->modular_path) tr.taken[t.base()] = v->index;
	NoteModularFlow(tr, v);
}

/**
 * Report an aircraft that can't find any way to its gate, hangar or runway (the "is lost" news).
 * @param v The aircraft.
 */
static void ReportModularLost(Aircraft *v)
{
	if (!v->vehicle_flags.Test(VehicleFlag::PathfinderLost)) {
		Debug(Facility::Misc, Severity::Debug1, "[modapt] t {} aircraft {} is lost (no route) phase {}", TimerGameTick::counter, v->unitnumber, v->modular_phase);
	}
	v->HandlePathfindingResult(false);
}

/**
 * Who is in the way on a runway? For the watchdog's deadlock check.
 * @param st The airport.
 * @param rwy The runway.
 * @param v The aircraft that wants to use it.
 * @return An aircraft using or standing on the runway, or INVALID_VEHICLE.
 */
static VehicleID FindModularRunwayBlocker(const Station *st, const ModularRunway &rwy, const Aircraft *v)
{
	for (const auto &[other, id] : GetModularTraffic(st).runway_users) {
		if (id != v->index && RunwaysOverlap(other, rwy)) return id;
	}
	for (uint i = 0; i < rwy.length; i++) {
		const Aircraft *h = GetModularTileHolder(st, rwy.GetTile(i), v);
		if (h != nullptr) return h->index;
	}
	return VehicleID::Invalid();
}

/**
 * Watchdog: is this aircraft part of a deadlock, a circle of aircraft each waiting for the next?
 * @param v The waiting aircraft.
 * @return \c true if following who waits for whom leads back to it.
 */
static bool IsModularDeadlocked(const Aircraft *v)
{
	const Aircraft *a = v;
	for (uint steps = 0; steps < 64; steps++) {
		if (a->modular_waits_for == VehicleID::Invalid() || a->modular_wait < MODULAR_WAIT_DEADLOCK) return false;
		const Vehicle *next = Vehicle::GetIfValid(a->modular_waits_for);
		if (next == nullptr || next->type != VehicleType::Aircraft) return false;
		a = Aircraft::From(next);
		if (a == v) return true;
	}
	return false;
}

/**
 * Watchdog last resort: may this aircraft squeeze past the aircraft in its way?
 * Only when it has waited very long and nothing at the airport is moving (a real deadlock, not
 * just a busy airport), or when it has waited so long that something must be wrong.
 * @param v The waiting aircraft.
 * @param st The airport.
 * @return \c true if it may ignore other aircraft on the ground.
 */
static bool ShouldModularSqueezePast(const Aircraft *v, const Station *st)
{
	if (v->modular_wait >= MODULAR_WAIT_GHOST_ALWAYS) return true;
	if (v->modular_wait >= MODULAR_WAIT_DEADLOCK && IsModularDeadlocked(v)) return true;
	return v->modular_wait >= MODULAR_WAIT_GHOST && TimerGameTick::counter - st->airport.modular_last_progress >= MODULAR_STALL_TICKS;
}

/**
 * May a crossing aircraft use \a crossing although \a user is on the runway? When \a user rolls away
 * from it (it already passed the crossing on its takeoff run or rollout and won't come back), or is still
 * far out on final.
 * @param user Aircraft using the runway.
 * @param rwy The runway being crossed.
 * @param crossing The tile of the runway that would be crossed.
 * @return \c true if the crossing is behind \a user.
 */
static bool IsModularBehindRunwayUser(const Aircraft *user, const ModularRunway &rwy, TileIndex crossing)
{
	ModularPhase phase = GetModularPhase(user);
	/* An aircraft still well out on final: there is time to cross first. If the crossing aircraft isn't
	 * clear by short final, the landing one goes around. */
	if (phase == ModularPhase::Final) return DistanceManhattan(TileVirtXY(user->x_pos, user->y_pos), user->modular_runway) >= MODULAR_CROSS_BEFORE_FINAL;
	if (phase != ModularPhase::TakeoffRoll && phase != ModularPhase::Rollout) return false;
	if (DiagDirToAxis(user->modular_runway_dir) != rwy.axis) return false;
	TileIndex pos = TileVirtXY(user->x_pos, user->y_pos);
	if (!rwy.Contains(pos)) return false;
	int at = static_cast<int>(GetRunwayIndex(rwy, pos));
	int cross = static_cast<int>(GetRunwayIndex(rwy, crossing));
	bool forward = user->modular_runway_dir == AxisToDiagDir(rwy.axis);
	/* At least two tiles behind it, so the crossing aircraft doesn't brush its tail. */
	return forward ? cross <= at - 2 : cross >= at + 2;
}

/**
 * Try to reserve the next stretch of a taxi route towards \a goal: up to the point just before the
 * route next enters a runway, or all the way to \a goal. When the aircraft is waiting just before a
 * runway, the stretch includes the runway tiles, but only if nobody uses that runway.
 * Departing aircraft may also queue: when the way is blocked by another aircraft heading for the
 * same runway, they reserve up to the tile behind it and wait there.
 * @param v The aircraft.
 * @param st The airport.
 * @param goal Where to go.
 * @param ghost Watchdog last resort: ignore other aircraft on the ground (but not runway traffic).
 * @return Whether a stretch was reserved (stored in the aircraft's path), or why not.
 */
enum class ModularReserve : uint8_t {
	Reserved, ///< A stretch of route was reserved.
	Blocked,  ///< There is a route, but it isn't free yet.
	NoRoute,  ///< There is no route at all: the layout doesn't connect.
};

/**
 * Is there an aircraft standing on the taxiway right beside \a t, across the way we drive into it? Two aircraft
 * waiting side by side on neighbouring lanes would overlap at the wingtips.
 * @param st The airport.
 * @param self The aircraft asking.
 * @param from The tile before.
 * @param t The tile we would stop on.
 * @return \c true if someone stands beside it.
 */
static bool IsModularBesideWaitingAircraft(const Station *st, const Aircraft *self, TileIndex from, TileIndex t)
{
	if (DistanceManhattan(from, t) != 1) return false;
	DiagDirection d = DiagdirBetweenTiles(from, t);
	for (DiagDirection side : {ChangeDiagDir(d, DiagDirDiff::Right90), ChangeDiagDir(d, DiagDirDiff::Left90)}) {
		TileIndex n = TileAddByDiagDir(t, side);
		if (!IsValidTile(n) || !IsModularAirportTileOf(n, st->index) || GetAirportPiece(n) != AirportPiece::Taxiway) continue;
		for (const Aircraft *a : Aircraft::Iterate()) {
			if (a == self || !a->IsNormalAircraft() || a->targetairport != st->index || a->cur_speed != 0) continue;
			if (TileVirtXY(a->x_pos, a->y_pos) == n && a->z_pos <= GetSlopePixelZ(a->x_pos, a->y_pos) + 1) return true;
		}
	}
	return false;
}

/**
 * Deadlock way out without driving through anyone: a route to the goal over tiles nobody holds, or else a free
 * taxiway tile beside us to pull over onto, out of the way of the aircraft that blocks us.
 * @param v The stuck aircraft.
 * @param st The airport.
 * @param goal Where it wants to go.
 * @return \c true if it found a way and reserved it.
 */
static bool TryModularDetour(Aircraft *v, const Station *st, TileIndex goal)
{
	TileIndex here = TileVirtXY(v->x_pos, v->y_pos);
	/* Breadth-first search over free taxiway, bounded so it stays cheap. */
	std::map<uint32_t, TileIndex> came_from;
	std::deque<TileIndex> open{here};
	came_from[here.base()] = INVALID_TILE;
	bool found = false;
	while (!open.empty() && came_from.size() < 3000) {
		TileIndex cur = open.front();
		open.pop_front();
		if (cur == goal) {
			found = true;
			break;
		}
		for (DiagDirection dir : EnumRange(DiagDirection::End)) {
			TileIndex n = TileAddByDiagDir(cur, dir);
			if (came_from.contains(n.base()) || !CanModularTaxiBetween(st, cur, n)) continue;
			if (n != goal && (IsModularEndpointOnly(n) || IsModularRunwayTile(n))) continue;
			if (IsModularTileTaken(st, n, v)) continue;
			came_from[n.base()] = cur;
			open.push_back(n);
		}
	}
	std::vector<TileIndex> route;
	if (found) {
		for (TileIndex t = goal; t != here; t = came_from[t.base()]) route.push_back(t);
		std::reverse(route.begin(), route.end());
		/* Only worth it if it doesn't take a huge way round. */
		if (route.size() > 3 * DistanceManhattan(here, goal) + 20) route.clear();
	}
	if (route.empty()) {
		/* Pull over: a free taxiway tile beside us that the one in our way isn't heading for. */
		const Aircraft *blocker = v->modular_waits_for != VehicleID::Invalid() ? Aircraft::GetIfValid(v->modular_waits_for) : nullptr;
		for (DiagDirection dir : EnumRange(DiagDirection::End)) {
			TileIndex n = TileAddByDiagDir(here, dir);
			if (!CanModularTaxiBetween(st, here, n) || IsModularEndpointOnly(n) || IsModularRunwayTile(n) || IsModularTileTaken(st, n, v)) continue;
			if (blocker != nullptr && std::ranges::find(blocker->modular_path, n) != blocker->modular_path.end()) continue;
			if (blocker != nullptr && GetModularGoal(blocker) == n) continue;
			if (n != goal && PlanModularRoute(st, n, goal).empty()) continue; // No trap we can't get out of.
			route.push_back(n);
			break;
		}
	}
	if (route.empty()) return false;
	SetModularPath(v, st, route.begin(), route.end());
	Debug(Facility::Misc, Severity::Debug1, "[modapt] aircraft {} phase {} takes a way round ({} tiles) after waiting {} ticks at {}x{}", v->unitnumber, v->modular_phase, route.size(), v->modular_wait, TileX(here), TileY(here));
	return true;
}

/**
 * Go round an aircraft standing still in the way, on a free parallel lane, and rejoin the route just past it.
 * Not when it is the one ahead in a line for the same runway: that is queueing.
 * @param v The waiting aircraft; its #Aircraft::modular_waits_for is the one in the way.
 * @param st The airport.
 * @param goal Where it wants to go.
 * @return \c true if it found a way round and reserved it.
 */
static bool TryModularBypass(Aircraft *v, const Station *st, TileIndex goal)
{
	const Aircraft *blocker = v->modular_waits_for != VehicleID::Invalid() ? Aircraft::GetIfValid(v->modular_waits_for) : nullptr;
	if (blocker == nullptr || blocker->cur_speed != 0 || !IsModularGroundPhase(blocker)) return false;
	/* Not when it waits for us, or has only just stopped: two aircraft going round each other in turn swap places
	 * for ever. */
	if (blocker->modular_waits_for == v->index || blocker->modular_wait < MODULAR_BYPASS_WAIT) return false;
	if (GetModularPhase(v) == ModularPhase::TaxiOut && GetModularPhase(blocker) == ModularPhase::TaxiOut && blocker->modular_runway == v->modular_runway) return false;
	TileIndex here = TileVirtXY(v->x_pos, v->y_pos);
	if (!IsModularAirportTileOf(here, st->index) || IsModularRunwayTile(here)) return false;
	std::vector<TileIndex> route = PlanModularRoute(st, here, goal);
	/* Where the one in the way stands on our route. */
	size_t b = 0;
	while (b < route.size() && b < 12 && GetModularTileHolder(st, route[b], v) != blocker) b++;
	if (b >= route.size() || b >= 12) return false;
	/* Free tiles of our route just past it, where we may rejoin. */
	std::map<uint32_t, size_t> rejoin;
	for (size_t j = b + 1; j < route.size() && j <= b + 6; j++) {
		TileIndex t = route[j];
		if (IsModularRunwayTile(t) || IsModularTileTaken(st, t, v)) break;
		if (IsModularEndpointOnly(t) && t != goal) break;
		rejoin[t.base()] = j;
	}
	if (rejoin.empty()) return false;
	/* Breadth-first over free taxiway, not over the blocked stretch of our own route. */
	std::map<uint32_t, TileIndex> came_from;
	std::deque<TileIndex> open{here};
	came_from[here.base()] = INVALID_TILE;
	TileIndex found = INVALID_TILE;
	while (!open.empty() && came_from.size() < 400) {
		TileIndex cur = open.front();
		open.pop_front();
		if (cur != here && rejoin.contains(cur.base())) {
			found = cur;
			break;
		}
		for (DiagDirection dir : EnumRange(DiagDirection::End)) {
			TileIndex n = TileAddByDiagDir(cur, dir);
			if (came_from.contains(n.base()) || !CanModularTaxiBetween(st, cur, n)) continue;
			if (IsModularRunwayTile(n) || IsModularTileTaken(st, n, v)) continue;
			if (IsModularEndpointOnly(n) && !rejoin.contains(n.base())) continue;
			if (DistanceManhattan(n, here) > 10) continue;
			came_from[n.base()] = cur;
			open.push_back(n);
		}
	}
	if (found == INVALID_TILE) return false;
	std::vector<TileIndex> path;
	for (TileIndex t = found; t != here; t = came_from[t.base()]) path.push_back(t);
	std::reverse(path.begin(), path.end());
	/* Only a short way round: a lane or two over and back. */
	if (path.size() > rejoin[found.base()] + 1 + 4) return false;
	SetModularPath(v, st, path.begin(), path.end());
	Debug(Facility::Misc, Severity::Debug1, "[modapt] aircraft {} phase {} goes round aircraft {} standing at {}x{}", v->unitnumber, v->modular_phase, blocker->unitnumber, blocker->x_pos / TILE_SIZE, blocker->y_pos / TILE_SIZE);
	return true;
}

static ModularReserve ReserveModularRoute(Aircraft *v, const Station *st, TileIndex goal, bool ghost = false)
{
	TileIndex here = TileVirtXY(v->x_pos, v->y_pos);
	std::vector<TileIndex> route = PlanModularRoute(st, here, goal);
	if (route.empty()) return ModularReserve::NoRoute;
	v->modular_face_tile = route[0];

	/* Find the end of the stretch. */
	size_t end = route.size();
	for (size_t i = 0; i < route.size(); i++) {
		TileIndex prev = (i == 0) ? here : route[i - 1];
		bool enters_runway = IsModularRunwayTile(route[i]) && !IsModularRunwayTile(prev);
		if (enters_runway && i > 0) {
			end = i;
			break;
		}
	}

	/* Look only a few tiles ahead, like trains behind signals, so aircraft can follow each other closely
	 * instead of each holding a long stretch of taxiway. Never stop on a runway, though; and when someone
	 * comes the other way further along, take the whole stretch so we don't meet head-on. */
	if (end > MODULAR_RESERVE_AHEAD && !ghost) {
		size_t horizon = MODULAR_RESERVE_AHEAD;
		while (horizon < end && IsModularRunwayTile(route[horizon - 1])) horizon++;
		const ModularTraffic &tr0 = GetModularTraffic(st);
		bool opposing = false;
		for (size_t i = horizon; i < end && !opposing; i++) {
			const Aircraft *h = GetModularTileHolder(st, route[i], v);
			if (h == nullptr) continue;
			auto f = tr0.flow.find(route[i].base());
			if (f == tr0.flow.end() || f->second == 0xFF) continue;
			TileIndex prev = route[i - 1];
			uint8_t ours = ModularStepDir(prev, route[i]);
			if (ours != 0xFF && f->second == to_underlying(ReverseDiagDir(static_cast<DiagDirection>(ours)))) opposing = true;
		}
		if (!opposing) end = horizon;
	}
	/* Squeezing past is only to get unstuck: just the next few tiles, so it doesn't lock out everyone else. */
	if (ghost && end > MODULAR_RESERVE_AHEAD) {
		size_t horizon = MODULAR_RESERVE_AHEAD;
		while (horizon < end && IsModularRunwayTile(route[horizon - 1])) horizon++;
		end = horizon;
	}

	/* Runways on the stretch must be free. A runway we drive along (or take off from) must be entirely
	 * free; one we only cross needs nobody landing or taking off on it (the crossing tile itself is checked below). */
	const ModularTraffic &tr = GetModularTraffic(st);
	for (size_t i = 0; i < end; i++) {
		if (!IsModularRunwayTile(route[i])) continue;
		for (Axis axis : {Axis::X, Axis::Y}) {
			std::optional<ModularRunway> rwy = FindModularRunwayAt(route[i], axis);
			if (!rwy.has_value() || rwy->length < 2 || rwy->Contains(here)) continue;
			bool along = (i + 1 < end && rwy->Contains(route[i + 1])) || (i > 0 && rwy->Contains(route[i - 1])) || rwy->Contains(goal);
			if (along) {
				bool takeoff_runway = GetModularPhase(v) == ModularPhase::TaxiOut && rwy->Contains(goal) && goal == v->modular_runway;
				if (takeoff_runway && v->modular_ready_tick == 0) v->modular_ready_tick = TimerGameTick::counter;
				/* An aircraft enters the runway only when it can roll straight away, so nobody sits on an active runway
				 * while others land, cross or take off; it may roll once the departure ahead is well down the runway (see
				 * IsModularRunwayClearForTakeoff). Lining up behind a rolling departure was tried: those standing on the
				 * runway kept the crossings shut and the gates emptied. */
				if (takeoff_runway ? (!IsModularRunwayClearForTakeoff(st, *rwy, v, false) || !IsModularTurnToLineUp(*rwy, v)) : IsModularRunwayBusy(st, *rwy, v)) {
					v->modular_waits_for = FindModularRunwayBlocker(st, *rwy, v);
					Debug(Facility::Misc, Severity::Debug2, "[modapt] wait {} phase {}: runway at {}x{} {} busy, blocker {}", v->unitnumber, v->modular_phase, TileX(route[i]), TileY(route[i]), takeoff_runway ? "takeoff" : "along", v->modular_waits_for == VehicleID::Invalid() ? -1 : static_cast<int>(Vehicle::Get(v->modular_waits_for)->unitnumber));
					return ModularReserve::Blocked;
				}
			} else {
				bool crossing_blocked = false;
				for (const auto &[other, id] : tr.runway_users) {
					if (id != v->index && RunwaysOverlap(other, *rwy) && !IsModularBehindRunwayUser(Aircraft::Get(id), *rwy, route[i])) {
						/* Ask the tower for a gap in the arrivals: see IsModularRunwayClearForLanding. */
						_modular_crossing_demand.try_emplace(rwy->start.base(), TimerGameTick::counter);
						crossing_blocked = true;
						v->modular_waits_for = id;
						Debug(Facility::Misc, Severity::Debug2, "[modapt] wait {} phase {}: crossing runway at {}x{} in use by {}", v->unitnumber, v->modular_phase, TileX(route[i]), TileY(route[i]), Vehicle::Get(id)->unitnumber);
						return ModularReserve::Blocked;
					}
				}
				if (!crossing_blocked) {
					_modular_crossing_demand.erase(rwy->start.base());
					/* Part of a stream of aircraft crossing behind a departure: the next one waits until they're over. */
					auto &stream = _modular_crossing_stream[rwy->start.base()];
					if (TimerGameTick::counter - stream.second > MODULAR_CROSSING_STREAM_GAP) stream.first = TimerGameTick::counter;
					stream.second = TimerGameTick::counter;
				}
			}
		}
	}

	/* Take turns at merges: don't drive into a tile that another aircraft has been waiting much longer to
	 * enter, or a busy stream could starve a joining lane for ever. Never wait on a runway for this, though. */
	if (!ghost && !IsModularRunwayTile(here) && v->modular_wait < 2 * MODULAR_MERGE_TURN) { // Courtesy has a limit: if the other can't come, go.
		for (const Aircraft *w : Aircraft::Iterate()) {
			if (w == v || !w->IsNormalAircraft() || w->targetairport != st->index || !IsValidTile(w->modular_wait_tile)) continue;
			if (w->modular_wait < MODULAR_MERGE_TURN || w->modular_wait < v->modular_wait + MODULAR_MERGE_TURN / 2) continue;
			for (size_t i = 0; i < end; i++) {
				if (route[i] != w->modular_wait_tile) continue;
				if (i > 0 && IsModularRunwayTile(route[i - 1])) break; // Don't stop on a runway either.
				Debug(Facility::Misc, Severity::Debug2, "[modapt] wait {} phase {}: lets {} (waited {}) go first at {}x{}", v->unitnumber, v->modular_phase, w->unitnumber, w->modular_wait, TileX(route[i]), TileY(route[i]));
				end = i;
				break;
			}
		}
		if (end == 0) {
			v->modular_wait_tile = route[0];
			return ModularReserve::Blocked;
		}
	}

	/* All tiles on the stretch must be free... */
	size_t blocked = end;
	const Aircraft *holder = nullptr;
	for (size_t i = 0; i < end && !ghost; i++) {
		holder = GetModularTileHolder(st, route[i], v);
		if (holder != nullptr) {
			blocked = i;
			break;
		}
	}
	if (blocked == end) {
		/* Don't stop nose to tail with someone standing just past the end of our stretch. */
		if (!ghost && end >= 2 && end < route.size() && GetModularTileHolder(st, route[end], v) != nullptr &&
				!IsModularRunwayTile(route[end - 2]) && !IsModularRunwayTile(here)) {
			end--;
		}
		SetModularPath(v, st, route.begin(), route.begin() + end);
		v->modular_waits_for = VehicleID::Invalid();
		v->modular_wait_tile = INVALID_TILE;
		return ModularReserve::Reserved;
	}
	v->modular_waits_for = holder->index;
	v->modular_wait_tile = route[blocked];

	/* Aircraft still on a runway after landing come first: take tiles that departing aircraft
	 * have reserved but not reached yet, so the runway is cleared. */
	TileIndex v_here_rwy = here;
	if (IsModularRunwayTile(v_here_rwy) && (GetModularPhase(v) == ModularPhase::TaxiIn || GetModularPhase(v) == ModularPhase::TaxiToHangar)) {
		bool stole_all = true;
		for (size_t i = blocked; i < end && stole_all; i++) {
			const Aircraft *h = GetModularTileHolder(st, route[i], v);
			if (h == nullptr) continue;
			Aircraft *hm = Aircraft::Get(h->index);
			auto it = std::ranges::find(hm->modular_path, route[i]);
			/* Only reserved tiles that the other aircraft isn't standing on or driving onto. */
			if (GetModularPhase(hm) != ModularPhase::TaxiOut || it == hm->modular_path.end() || it == hm->modular_path.begin()) {
				stole_all = false;
				break;
			}
			hm->modular_path.erase(it, hm->modular_path.end());
			GetModularTraffic(st).tick = UINT64_MAX; // Rebuild the snapshot.
		}
		if (stole_all) {
			SetModularPath(v, st, route.begin(), route.begin() + end);
			return ModularReserve::Reserved;
		}
	}

	/* ...unless we're joining a departure queue: the aircraft in the way heads for the same runway. */
	/* Follow the leader when it goes the same way: same destination, or driving on along our route. */
	TileIndex holder_goal = INVALID_TILE;
	switch (GetModularPhase(holder)) {
		case ModularPhase::TaxiOut: holder_goal = holder->modular_runway; break;
		case ModularPhase::TaxiIn:
		case ModularPhase::TaxiToHangar: holder_goal = holder->modular_target; break;
		default: break;
	}
	bool same_way = (holder_goal == goal && holder_goal != INVALID_TILE) ||
			(!holder->modular_path.empty() && blocked + 1 < route.size() && holder->modular_path.front() == route[blocked + 1]);
	if (same_way) {
		/* Everyone on the rest of the stretch must drive our way (or wait for the same goal), else we'd meet head-on. */
		const ModularTraffic &tr = GetModularTraffic(st);
		for (size_t i = blocked; i < end && same_way; i++) {
			const Aircraft *h = GetModularTileHolder(st, route[i], v);
			if (h == nullptr) continue;
			if (GetModularGoal(h) == goal) continue;
			auto f = tr.flow.find(route[i].base());
			uint8_t ours = (i + 1 < route.size()) ? ModularStepDir(route[i], route[i + 1]) : 0xFF;
			if (f == tr.flow.end() || f->second != ours) same_way = false;
		}
	}
	bool on_runway = IsModularRunwayTile(here);
	if (same_way && blocked > 0 && !IsModularRunwayTile(route[blocked - 1])) {
		/* Queue only on clear taxiway: not in a runway exit, nor in front of a gate or hangar door. Keep a tile
		 * free behind the aircraft ahead: aircraft are longer than a tile, so closer they would touch. */
		bool runway_line = GetModularPhase(v) == ModularPhase::TaxiOut && GetModularPhase(holder) == ModularPhase::TaxiOut && holder_goal == goal;
		size_t stop = (blocked >= 2 && !on_runway && !runway_line) ? blocked - 1 : blocked;
		while (stop > 0) {
			bool in_the_way = false;
			for (DiagDirection d : EnumRange(DiagDirection::End)) {
				TileIndex n = TileAddByDiagDir(route[stop - 1], d);
				if (!IsModularAirportTileOf(n, st->index)) continue;
				AirportPiece p = GetAirportPiece(n);
				/* A line for the runway may wait alongside it, and past stands: it keeps moving as aircraft take off. */
				if ((p == AirportPiece::Runway || p == AirportPiece::Gate) && !runway_line) in_the_way = true;
				if (p == AirportPiece::Hangar && TileAddByDiagDir(n, GetAirportPieceDirection(n)) == route[stop - 1]) in_the_way = true;
				/* Keep the mouth of a runway crossing clear, so aircraft crossing to and from the gates get through the line. */
				if (p == AirportPiece::Runway && runway_line) {
					TileIndex beyond = TileAddByDiagDir(n, d);
					if (IsValidTile(beyond) && IsModularAirportTileOf(beyond, st->index) && GetAirportPiece(beyond) != AirportPiece::Runway && IsTaxiablePiece(GetAirportPiece(beyond))) in_the_way = true;
				}
			}
			/* Nor wingtip to wingtip beside an aircraft waiting on the next lane. */
			if (!in_the_way && !runway_line && stop >= 2 && IsModularBesideWaitingAircraft(st, v, route[stop - 2], route[stop - 1])) in_the_way = true;
			if (!in_the_way || (on_runway && stop == 1)) break; // Getting off a runway beats everything.
			stop--;
		}
		if (stop > 0) {
			SetModularPath(v, st, route.begin(), route.begin() + stop);
			return ModularReserve::Reserved;
		}
		return ModularReserve::Blocked;
	}

	/* The aircraft in the way is waiting for a gate while we have one: hand ours over, so it moves on and clears the way. */
	if (GetModularPhase(v) == ModularPhase::TaxiIn && GetModularPhase(holder) == ModularPhase::TaxiIn && holder->modular_path.empty() &&
			(!IsValidTile(holder->modular_target) || GetAirportPiece(holder->modular_target) != AirportPiece::Gate) && goal == v->modular_target) {
		Aircraft *hm = Aircraft::Get(holder->index);
		hm->modular_target = v->modular_target;
		v->modular_target = INVALID_TILE;
		GetModularTraffic(st).tick = UINT64_MAX;
		return ModularReserve::Blocked;
	}

	Debug(Facility::Misc, Severity::Debug2, "[modapt] wait {} phase {}: tile {}x{} ({} of {}) held by {} phase {} at {}x{}", v->unitnumber, v->modular_phase, TileX(route[blocked]), TileY(route[blocked]), blocked, end, holder->unitnumber, holder->modular_phase, holder->x_pos / TILE_SIZE, holder->y_pos / TILE_SIZE);
	/* Don't block a runway while waiting: at least step off it if possible. */
	if (IsModularRunwayTile(here) && !IsModularRunwayTile(route[0]) && blocked > 0) {
		SetModularPath(v, st, route.begin(), route.begin() + 1);
		return ModularReserve::Reserved;
	}
	return ModularReserve::Blocked;
}

/**
 * Should a waiting aircraft try again this tick? Retrying is spread over ticks to keep busy airports fast.
 * @param v The aircraft.
 * @param interval Try once every this many ticks.
 * @return \c true when it's this aircraft's turn.
 */
static bool IsModularRetryTick(const Aircraft *v, uint interval)
{
	return (TimerGameTick::counter + v->index.base()) % interval == 0;
}

/**
 * Which way does an aircraft face when parked at this gate? Nose-in towards its terminal or concourse,
 * so all aircraft along a building line up.
 * @param gate The gate tile.
 * @return Direction towards the building, or Direction::Invalid for a stand without one.
 */
static Direction GetModularGateFacing(TileIndex gate)
{
	if (!IsModularAirportTile(gate) || GetAirportPiece(gate) != AirportPiece::Gate) return Direction::Invalid;
	for (DiagDirection d : EnumRange(DiagDirection::End)) {
		TileIndex n = TileAddByDiagDir(gate, d);
		if (!IsValidTile(n) || !IsModularAirportTileOf(n, GetStationIndex(gate))) continue;
		if (IsTerminalBuilding(GetAirportPiece(n))) return DiagDirToDir(d);
	}
	return Direction::Invalid;
}

/**
 * Is a departing aircraft waiting in line behind another one for the same runway?
 * @param v The aircraft.
 * @param st Its airport.
 * @param goal Where it is going.
 * @return \c true if the way ahead is held by an aircraft taxiing out to the same runway.
 */
static bool IsModularInRunwayLine(const Aircraft *v, const Station *st, TileIndex goal)
{
	if (GetModularPhase(v) != ModularPhase::TaxiOut) return false;
	TileIndex here = TileVirtXY(v->x_pos, v->y_pos);
	std::vector<TileIndex> route = PlanModularRoute(st, here, goal);
	for (size_t i = 0; i < route.size() && i < 3; i++) {
		const Aircraft *h = GetModularTileHolder(st, route[i], v);
		if (h == nullptr) continue;
		return GetModularPhase(h) == ModularPhase::TaxiOut && h->modular_runway == v->modular_runway;
	}
	return false;
}

/**
 * Move one step on the ground towards \a goal along a reserved route, waiting while the way isn't free.
 * @param v The aircraft.
 * @param st The airport.
 * @param goal Where to go.
 * @param final_dir Direction to face when arriving at \a goal, or Direction::Invalid for any.
 * @return \c true iff the aircraft has arrived at \a goal.
 */
static bool ModularTaxiTowards(Aircraft *v, const Station *st, TileIndex goal, Direction final_dir)
{
	TileIndex here = TileVirtXY(v->x_pos, v->y_pos);

	if (v->modular_path.empty()) {
		if (here == goal) {
			/* Line up exactly on the goal. */
			AirportMovingData amd = MakeModularTarget(st, TileCentreX(goal), TileCentreY(goal), {AirportMovingDataFlag::ExactPosition}, final_dir != Direction::Invalid ? final_dir : v->direction);
			return AircraftController(v, &amd);
		}
		if (v->cur_speed == 0 && !IsModularRetryTick(v, 4)) {
			if (v->modular_wait < UINT16_MAX) v->modular_wait++;
			return false;
		}
		/* Watchdog: after waiting very long, squeeze past the aircraft in the way rather than wait forever. */
		bool ghost = ShouldModularSqueezePast(v, st);
		/* Not in a line for the runway, though: waiting behind an aircraft for the same runway is just queueing.
		 * Sidestepping into the next lane made the lines bunch up side by side, facing every way. */
		if (ghost && IsModularInRunwayLine(v, st, goal)) ghost = false;
		/* Stuck: first look for a way round, or pull over to let the other pass. Squeeze past only if that fails for long. */
		if (ghost && v->modular_wait < MODULAR_WAIT_GHOST_ALWAYS && IsModularRetryTick(v, 16)) {
			if (TryModularDetour(v, st, goal)) {
				v->modular_wait = 0;
				return false;
			}
		}
		/* At big airports, where there is room to sort it out, wait longer rather than drive through another aircraft. */
		if (ghost && v->modular_wait < MODULAR_WAIT_GHOST * 2 && GetModularTraffic(st).departure_runways >= 2) ghost = false;
		ModularReserve res = ReserveModularRoute(v, st, goal, ghost);
		if (res == ModularReserve::Reserved && ghost) {
			Debug(Facility::Misc, Severity::Debug1, "[modapt] aircraft {} phase {} squeezes past after waiting {} ticks at {}x{}", v->unitnumber, v->modular_phase, v->modular_wait, v->x_pos / TILE_SIZE, v->y_pos / TILE_SIZE);
		}
		if (res != ModularReserve::NoRoute) v->HandlePathfindingResult(true);
		/* Someone standing still in the way, not queueing for our runway: go round on the next lane. */
		if (res == ModularReserve::Blocked && !ghost && v->modular_wait >= MODULAR_BYPASS_WAIT && IsModularRetryTick(v, 8) && TryModularBypass(v, st, goal)) {
			v->modular_wait = 0;
			return false;
		}
		if (res != ModularReserve::Reserved) {
			if (v->modular_wait < UINT16_MAX) v->modular_wait++;
			if (res == ModularReserve::NoRoute && v->modular_wait >= MODULAR_WAIT_LOST) ReportModularLost(v);
			v->cur_speed = 0;
			FaceModularWayAhead(v);
			/* Never wait on a runway after landing: get off onto any free taxiway and plan again from there. */
			ModularPhase phase = GetModularPhase(v);
			if (IsModularAirportTileOf(here, st->index) && IsModularRunwayTile(here) && (phase == ModularPhase::TaxiIn || phase == ModularPhase::TaxiToHangar)) {
				for (DiagDirection dir : EnumRange(DiagDirection::End)) {
					TileIndex n = TileAddByDiagDir(here, dir);
					if (CanModularTaxiBetween(st, here, n) && !IsModularRunwayTile(n) && !IsModularEndpointOnly(n) && !IsModularTileTaken(st, n, v)) {
						std::vector<TileIndex> step{n};
						SetModularPath(v, st, step.begin(), step.end());
						break;
					}
				}
			}
			if (v->modular_path.empty()) return false;
		}
	}

	v->modular_wait = 0;
	v->modular_wait_tile = INVALID_TILE;
	v->modular_waits_for = VehicleID::Invalid();
	st->airport.modular_last_progress = TimerGameTick::counter;
	TileIndex next = v->modular_path.front();
	bool last = (v->modular_path.size() == 1 && next == goal);

	/* Leaving a gate: a tug pushes the aircraft back out, nose first towards the terminal, then it taxis off. */
	ModularPhase phase = GetModularPhase(v);
	bool at_gate = IsModularAirportTileOf(here, st->index) && GetAirportPiece(here) == AirportPiece::Gate;
	if (v->modular_pushback_from == INVALID_TILE && at_gate && (phase == ModularPhase::TaxiOut || phase == ModularPhase::TaxiToHangar) &&
			DistanceManhattan(here, next) == 1 && v->x_pos == static_cast<int>(TileX(here) * TILE_SIZE + TILE_SIZE / 2) && v->y_pos == static_cast<int>(TileY(here) * TILE_SIZE + TILE_SIZE / 2)) {
		/* Straight back, the way the nose points away from, onto the ramp; it turns and taxis off from there.
		 * At a remote stand it is the way the aircraft stands. Wait if someone is right behind. */
		Direction facing = GetModularGateFacing(here);
		if (facing == Direction::Invalid && IsDiagonalDirection(v->direction)) facing = v->direction;
		if (facing != Direction::Invalid) {
			TileIndex behind = TileAddByDiagDir(here, ReverseDiagDir(DirToDiagDir(facing)));
			if (IsValidTile(behind) && IsModularAirportTileOf(behind, st->index) && GetAirportPiece(behind) == AirportPiece::Taxiway) {
				if (IsModularTileTaken(st, behind, v)) {
					/* Someone right behind. Wait for them to move on, unless they wait for us (for this gate, say):
					 * then pull out the other way, or neither would ever move. */
					const Aircraft *h = GetModularTileHolder(st, behind, v);
					bool waits_for_us = h != nullptr && (h->modular_waits_for == v->index || h->modular_target == here || GetModularPhase(h) == ModularPhase::TaxiIn);
					if (!waits_for_us) return false;
					facing = Direction::Invalid;
				}
			}
		}
		if (facing != Direction::Invalid) {
			TileIndex behind = TileAddByDiagDir(here, ReverseDiagDir(DirToDiagDir(facing)));
			if (IsValidTile(behind) && IsModularAirportTileOf(behind, st->index) && GetAirportPiece(behind) == AirportPiece::Taxiway) {
				std::vector<TileIndex> back{behind};
				SetModularPath(v, st, back.cbegin(), back.cend());
				next = behind;
				last = false;
			}
		}
		v->modular_pushback_from = here;
	}
	if (v->modular_pushback_from != INVALID_TILE) {
		int tx = TileX(next) * TILE_SIZE + TILE_SIZE / 2;
		int ty = TileY(next) * TILE_SIZE + TILE_SIZE / 2;
		v->cur_speed = 8;
		if ((TimerGameTick::counter + v->index.base()) % 3 == 0) {
			SetAircraftPosition(v, v->x_pos + Clamp(tx - v->x_pos, -1, 1), v->y_pos + Clamp(ty - v->y_pos, -1, 1), v->z_pos);
			MarkTileDirtyByTile(v->modular_pushback_from);
			MarkTileDirtyByTile(next);
		}
		if (v->x_pos != tx || v->y_pos != ty) return false;
		MarkTileDirtyByTile(v->modular_pushback_from);
		v->modular_pushback_from = INVALID_TILE;
		v->cur_speed = 0;
		v->modular_path.erase(v->modular_path.begin());
		return last;
	}

	AirportMovingDataFlags flags{};
	if (last) flags.Set(AirportMovingDataFlag::ExactPosition);
	AirportMovingData amd = MakeModularTarget(st, TileCentreX(next), TileCentreY(next), flags, (last && final_dir != Direction::Invalid) ? final_dir : v->direction);
	if (!AircraftController(v, &amd)) return false;

	v->modular_path.erase(v->modular_path.begin());
	return last;
}

/**
 * An aircraft waiting in line turns, a step at a time, to face the way it will go on, so a queue
 * lines up along the taxiway instead of standing across it as it turned in.
 * @param v The waiting aircraft.
 */
static void FaceModularWayAhead(Aircraft *v)
{
	if (!IsValidTile(v->modular_face_tile) || v->modular_pushback_from != INVALID_TILE) return;
	TileIndex here = TileVirtXY(v->x_pos, v->y_pos);
	if (DistanceManhattan(here, v->modular_face_tile) != 1) return;
	/* Only when standing still in the middle of its tile, where it can turn in place. */
	if (v->x_pos != TileCentreX(here) || v->y_pos != TileCentreY(here)) return;
	if ((TimerGameTick::counter + v->index.base()) % 8 != 0) return;
	Direction want = DiagDirToDir(DiagdirBetweenTiles(here, v->modular_face_tile));
	if (v->direction == want) return;
	DirDiff diff = DirDifference(want, v->direction);
	v->direction = ChangeDir(v->direction, (diff == DirDiff::Same) ? DirDiff::Same : (static_cast<uint>(diff) <= static_cast<uint>(DirDiff::Reverse) ? DirDiff::Right45 : DirDiff::Left45));
	SetAircraftPosition(v, v->x_pos, v->y_pos, v->z_pos);
}

/** The runways of an airport, split into arrival and departure runways. */
struct ModularRunwayRoles {
	std::vector<ModularRunway> arrivals;   ///< Runways for landing.
	std::vector<ModularRunway> departures; ///< Runways for taking off.
};

/**
 * Work out which runways are for arrivals and which for departures.
 * Runways parallel to the longest runway form the main group. With one runway it does both; with two,
 * the longest is for arrivals; with three or four, the outer two are for arrivals and the inner ones for
 * departures, like big hubs with parallel runways; with five or more, like Atlanta, the second and third
 * take off and all others land. Runways in other directions are for departures.
 * @param st The airport.
 * @return The roles.
 */
/**
 * What did the player choose to use a runway for?
 * @param rwy The runway.
 * @return The role of its first tile that is not a crossing.
 */
static RunwayRole GetModularRunwayRole(const ModularRunway &rwy)
{
	for (uint i = 0; i < rwy.length; i++) {
		TileIndex t = rwy.GetTile(i);
		if (!IsRunwayCrossing(t)) return GetRunwayTileRole(t);
	}
	return RunwayRole::Automatic;
}

static ModularRunwayRoles GetAutomaticModularRunwayRoles(const Station *st);

/**
 * Work out which runways are for arrivals and which for departures: the automatic choice (see
 * #GetAutomaticModularRunwayRoles), with the uses the player set on runways taking precedence.
 * If that leaves no runway for landing or none for taking off, the automatic choice stands.
 * @param st The airport.
 * @return The roles.
 */
static ModularRunwayRoles ComputeModularRunwayRoles(const Station *st);

/**
 * The runway roles of an airport, worked out again when its layout changes, and once a day in case the player
 * set a runway's use.
 * @param st The airport.
 * @return The roles.
 */
static const ModularRunwayRoles &GetModularRunwayRoles(const Station *st)
{
	struct Cached { uint32_t version = UINT32_MAX; uint64_t tick = 0; ModularRunwayRoles roles; };
	static std::unordered_map<uint16_t, Cached> cache;
	Cached &c = cache[st->index.base()];
	if (c.version != st->airport.modular_layout_version || TimerGameTick::counter - c.tick >= Ticks::DAY_TICKS || TimerGameTick::counter < c.tick) {
		c.version = st->airport.modular_layout_version;
		c.tick = TimerGameTick::counter;
		c.roles = ComputeModularRunwayRoles(st);
	}
	return c.roles;
}

static ModularRunwayRoles ComputeModularRunwayRoles(const Station *st)
{
	ModularRunwayRoles automatic = GetAutomaticModularRunwayRoles(st);
	bool any_set = false;
	ModularRunwayRoles roles;
	auto place = [&](const ModularRunway &rwy, bool was_arrival) {
		switch (GetModularRunwayRole(rwy)) {
			case RunwayRole::Landing: roles.arrivals.push_back(rwy); any_set = true; break;
			case RunwayRole::Takeoff: roles.departures.push_back(rwy); any_set = true; break;
			case RunwayRole::Both: roles.arrivals.push_back(rwy); roles.departures.push_back(rwy); any_set = true; break;
			default: (was_arrival ? roles.arrivals : roles.departures).push_back(rwy); break;
		}
	};
	for (const ModularRunway &rwy : automatic.arrivals) place(rwy, true);
	for (const ModularRunway &rwy : automatic.departures) {
		/* With one runway it is in both lists; don't place it twice. */
		if (std::ranges::find(automatic.arrivals, rwy.start, &ModularRunway::start) != automatic.arrivals.end()) {
			if (GetModularRunwayRole(rwy) == RunwayRole::Automatic) roles.departures.push_back(rwy);
			continue;
		}
		place(rwy, false);
	}
	if (!any_set || roles.arrivals.empty() || roles.departures.empty()) return automatic;
	return roles;
}

static ModularRunwayRoles GetAutomaticModularRunwayRoles(const Station *st)
{
	ModularRunwayRoles roles;
	std::vector<ModularRunway> runways = FindModularRunways(st);
	if (runways.empty()) return roles;

	const ModularRunway *longest = &runways[0];
	for (const ModularRunway &r : runways) if (r.length > longest->length) longest = &r;
	Axis main = longest->axis;

	std::vector<ModularRunway> group;
	for (const ModularRunway &r : runways) {
		if (r.axis == main) {
			group.push_back(r);
		} else {
			roles.departures.push_back(r);
		}
	}
	/* Sort the parallel runways across their axis. */
	std::ranges::sort(group, [main](const ModularRunway &a, const ModularRunway &b) {
		return main == Axis::X ? TileY(a.start) < TileY(b.start) : TileX(a.start) < TileX(b.start);
	});

	if (group.size() == 1) {
		roles.arrivals.push_back(group[0]);
	} else if (group.size() == 2) {
		bool first_longer = group[0].length >= group[1].length;
		roles.arrivals.push_back(group[first_longer ? 0 : 1]);
		roles.departures.push_back(group[first_longer ? 1 : 0]);
	} else if (group.size() <= 4) {
		roles.arrivals.push_back(group.front());
		roles.arrivals.push_back(group.back());
		for (size_t i = 1; i + 1 < group.size(); i++) roles.departures.push_back(group[i]);
	} else {
		/* Five or more, like Atlanta: two runways for departures, all others land. */
		for (size_t i = 0; i < group.size(); i++) (i == 0 || i + 1 == group.size() ? roles.arrivals : roles.departures).push_back(group[i]);
	}
	return roles;
}

/**
 * How many runways does this airport use for departures?
 * @param st The airport.
 * @return The number of departure runways (with one runway: one).
 */
static uint CountModularDepartureRunways(const Station *st)
{
	const ModularRunwayRoles &roles = GetModularRunwayRoles(st);
	return static_cast<uint>(std::max(roles.departures.size(), roles.arrivals.empty() ? size_t{0} : size_t{1}));
}

/**
 * Choose a runway to land on: an arrival runway long enough for the aircraft, nearest to it,
 * used in the wind direction. Like real hubs during an arrival bank, a departure runway that no
 * departing aircraft is waiting for helps out when the arrival runways are busy.
 * If no arrival runway is long enough, any runway that is.
 * @param v The aircraft.
 * @param st The airport.
 * @return \c true iff a runway was chosen.
 */
static bool ChooseModularLandingRunway(Aircraft *v, const Station *st)
{
	uint need = GetModularRunwayNeed(v) + 1;
	const ModularRunwayRoles &roles = GetModularRunwayRoles(st);

	/* Departure runways without departure demand may take arrivals too. */
	std::vector<ModularRunway> mixed = roles.arrivals;
	/* Arrivals come first: when many aircraft are circling, every runway the player didn't reserve for takeoffs
	 * takes landings, and the departures wait on the ground. */
	uint circling = 0;
	for (const Aircraft *a : Aircraft::Iterate()) {
		if (a->IsNormalAircraft() && a->targetairport == st->index && a->modular_phase == to_underlying(ModularPhase::Approach) && a->modular_hold != 0) circling++;
	}
	if (circling >= MODULAR_ARRIVAL_PRIORITY_STACK) {
		for (const ModularRunway &rwy : roles.departures) {
			if (GetModularRunwayRole(rwy) == RunwayRole::Automatic) mixed.push_back(rwy);
		}
	} else
	/* Not at the biggest hubs: their departure runways lie between the arrival runways and the gates, and
	 * landings there would block the aircraft that need to cross them. */
	for (const ModularRunway &rwy : roles.departures.size() >= 3 ? std::vector<ModularRunway>{} : roles.departures) {
		bool demand = false;
		for (const Aircraft *a : Aircraft::Iterate()) {
			if (a->targetairport != st->index || a->modular_phase != to_underlying(ModularPhase::TaxiOut) || !IsValidTile(a->modular_runway)) continue;
			if (rwy.Contains(a->modular_runway) && DiagDirToAxis(a->modular_runway_dir) == rwy.axis) {
				demand = true;
				break;
			}
		}
		/* Nor while aircraft taxiing in are waiting to cross it to their gates. */
		if (!demand && _modular_crossing_demand.contains(rwy.start.base())) demand = true;
		if (GetModularRunwayRole(rwy) != RunwayRole::Automatic) demand = true; // The player chose its use.
		if (!demand) mixed.push_back(rwy);
	}

	const ModularRunway *chosen = nullptr;
	uint best = UINT_MAX;
	for (const std::vector<ModularRunway> *list : {static_cast<const std::vector<ModularRunway> *>(&mixed), &roles.departures}) {
		for (const ModularRunway &rwy : *list) {
			if (rwy.length < need) continue;
			DiagDirection dir = GetRunwayFlowDir(st, rwy.axis);
			TileIndex threshold = GetRunwayThreshold(rwy, dir);
			TileIndexDiffC back = TileIndexDiffCByDiagDir(ReverseDiagDir(dir));
			int fx = TileCentreX(threshold) + back.x * static_cast<int>(MODULAR_APPROACH_TILES * TILE_SIZE);
			int fy = TileCentreY(threshold) + back.y * static_cast<int>(MODULAR_APPROACH_TILES * TILE_SIZE);
			/* Prefer a free runway, then the nearest one. */
			uint d = abs(fx - v->x_pos) + abs(fy - v->y_pos);
			if (IsModularRunwayBusy(st, rwy, v)) d += 1 << 20;
			if (list == &mixed && std::ranges::find(roles.arrivals, rwy.start, &ModularRunway::start) == roles.arrivals.end()) d += 1 << 16; // Arrival runways first.
			if (d < best) {
				best = d;
				chosen = &rwy;
			}
		}
		if (chosen != nullptr) break;
	}
	if (chosen == nullptr) return false;

	v->modular_runway_dir = GetRunwayFlowDir(st, chosen->axis);
	v->modular_runway = GetRunwayThreshold(*chosen, v->modular_runway_dir);
	return true;
}

/** Departure choice: one aircraft already queuing for an entry counts as this many tiles of extra taxiing. */
static constexpr uint MODULAR_QUEUE_PENALTY = 30; ///< Strong: with departures keeping their runway, the first choice has to share them out.

/**
 * Choose where to take off: a departure runway in the wind direction, entered at its threshold or at an
 * intersection further down if enough runway is left for this aircraft's full takeoff run. Among those,
 * the one with the shortest taxi route, counting the aircraft already queuing for it, so departures spread
 * over the runways and entries. If there is no departure runway, an arrival runway.
 * @param v The aircraft.
 * @param st The airport.
 * @param avoid A runway entry not to choose (the watchdog looks for another one).
 * @return \c true iff a runway was chosen.
 */
static bool ChooseModularTakeoffRunway(Aircraft *v, const Station *st, TileIndex avoid = INVALID_TILE)
{
	uint need = GetModularRunwayNeed(v) + 1;
	uint full_run = GetModularRunwayNeed(v) * MODULAR_MAX_ROLL_FACTOR + 2; // Runway ahead needed at an intersection.
	const ModularRunwayRoles &roles = GetModularRunwayRoles(st);
	TileIndex here = TileVirtXY(v->x_pos, v->y_pos);

	/* Who is queuing for which entry already? Counted once a tick per airport: with a thousand aircraft, counting
	 * for every aircraft that asks took a large part of the game's time. */
	struct Queued { uint64_t tick = UINT64_MAX; std::map<TileIndex, uint> entries; };
	static std::unordered_map<uint16_t, Queued> queued_cache;
	Queued &qc = queued_cache[st->index.base()];
	if (qc.tick != TimerGameTick::counter) {
		qc.tick = TimerGameTick::counter;
		qc.entries.clear();
		for (const Aircraft *a : Aircraft::Iterate()) {
			if (a->targetairport != st->index || a->modular_phase != to_underlying(ModularPhase::TaxiOut)) continue;
			if (IsValidTile(a->modular_runway)) qc.entries[a->modular_runway]++;
		}
	}
	std::map<TileIndex, uint> queued = qc.entries;
	if (v->modular_phase == to_underlying(ModularPhase::TaxiOut) && IsValidTile(v->modular_runway)) {
		auto self = queued.find(v->modular_runway);
		if (self != queued.end() && self->second > 0) self->second--;
	}

	for (const std::vector<ModularRunway> *list : {&roles.departures, &roles.arrivals}) {
		uint best = UINT_MAX;
		for (const ModularRunway &rwy : *list) {
			if (rwy.length < need) continue;
			DiagDirection dir = GetRunwayFlowDir(st, rwy.axis);
			TileIndex threshold = GetRunwayThreshold(rwy, dir);
			/* Aircraft already queuing for any entry of this runway: they share its taxiways. */
			uint runway_queue = 0;
			for (const auto &[t, n] : queued) {
				if (rwy.Contains(t)) runway_queue += n;
			}
			for (uint i = 0; i < rwy.length; i++) {
				TileIndex entry = rwy.GetTile(i);
				if (entry != threshold) {
					/* An intersection: a taxiway joins here, and there's enough runway ahead. */
					/* Only near the end, like real hubs where departures line up at the first couple of entries. */
					if (list != &roles.departures || GetRunwayAhead(rwy, entry, dir) < full_run) continue;
					if (!MODULAR_INTERSECTION_TAKEOFFS && GetRunwayAhead(rwy, entry, dir) * 100 < rwy.length * MODULAR_END_ENTRY_PERCENT) continue;
					bool joined = false;
					for (DiagDirection side : {ChangeDiagDir(dir, DiagDirDiff::Right90), ChangeDiagDir(dir, DiagDirDiff::Left90)}) {
						TileIndex n = TileAddByDiagDir(entry, side);
						if (IsModularAirportTileOf(n, st->index) && GetAirportPiece(n) == AirportPiece::Taxiway) joined = true;
					}
					if (!joined) continue;
				}
				if (entry == avoid) continue;
				uint d = ModularRouteLength(st, here, entry);
				if (d == UINT_MAX || d >= UINT16_MAX) continue;
				auto it = queued.find(entry);
				d += ((it == queued.end() ? 0 : it->second) + runway_queue) * MODULAR_QUEUE_PENALTY;
				if (d < best) {
					best = d;
					v->modular_runway = entry;
					v->modular_runway_dir = dir;
				}
			}
		}
		if (best != UINT_MAX) {
			qc.entries[v->modular_runway]++; // Counts for the next ones choosing this tick.
			return true;
		}
	}
	return false;
}

/**
 * Choose where to leave the runway after landing: the first runway tile, far enough from the
 * threshold for the aircraft to slow down, next to a taxiway or gate. If there is none, the far end.
 * @param v The aircraft.
 * @param st The airport.
 * @param rwy The runway landed on.
 * @return The runway tile to roll out to.
 */
static TileIndex ChooseModularRunwayExit(const Aircraft *v, const Station *st, const ModularRunway &rwy, bool strict = false)
{
	bool forward = v->modular_runway_dir == AxisToDiagDir(rwy.axis);
	DiagDirection side1 = ChangeDiagDir(v->modular_runway_dir, DiagDirDiff::Right90);
	DiagDirection side2 = ReverseDiagDir(side1);
	for (uint i = GetModularLandingRoll(v, rwy.length); i < rwy.length; i++) {
		TileIndex t = rwy.GetTile(forward ? i : rwy.length - 1 - i);
		if (IsModularTileTaken(st, t, v)) continue; // Someone is still in this exit.
		for (DiagDirection side : {side1, side2}) {
			TileIndex n = TileAddByDiagDir(t, side);
			if (!IsModularAirportTileOf(n, st->index) || GetAirportPiece(n) == AirportPiece::Runway || !IsTaxiablePiece(GetAirportPiece(n)) || IsModularTileTaken(st, n, v)) continue;
			if (!CanModularTaxiBetween(st, t, n)) continue; // Not against a one-way taxiway.
			/* Nor onto a one-way lane running alongside the runway (a service lane), only onto a link off it. */
			if (IsOneWayTaxiway(n) && DiagDirToAxis(GetOneWayDirection(n)) == rwy.axis) continue;
			return t;
		}
	}
	if (strict) return INVALID_TILE;
	return rwy.GetTile(forward ? rwy.length - 1 : 0);
}

/**
 * Does this aircraft carry freight (or mail) rather than passengers? Freighters park at cargo stands.
 * @param v The aircraft.
 * @return \c true for freighters.
 */
static bool IsModularFreighter(const Aircraft *v)
{
	return IsValidCargoType(v->cargo_type) && !IsCargoInClass(v->cargo_type, CargoClass::Passengers);
}

/** What kind of stand a gate is, by the building next to it. */
enum class ModularStandKind : uint8_t {
	Terminal, ///< Next to a terminal building: the big gates, for widebodies.
	Concourse, ///< Next to a concourse: for narrowbodies and regional jets.
	Remote, ///< No building: a remote stand on the apron, passengers go by bus.
};

/**
 * What kind of stand is this gate?
 * @param t The gate tile.
 * @return Its kind.
 */
static ModularStandKind GetModularStandKind(TileIndex t)
{
	bool concourse = false;
	for (DiagDirection d : EnumRange(DiagDirection::End)) {
		TileIndex n = TileAddByDiagDir(t, d);
		if (!IsValidTile(n) || !IsModularAirportTileOf(n, GetStationIndex(t))) continue;
		AirportPiece p = GetAirportPiece(n);
		if (p == AirportPiece::Terminal && GetTerminalStyle(n) == TerminalStyle::Terminal) return ModularStandKind::Terminal;
		if (p == AirportPiece::Concourse) concourse = true;
	}
	return concourse ? ModularStandKind::Concourse : ModularStandKind::Remote;
}

/**
 * Extra taxi distance an aircraft counts for a gate that doesn't suit it: widebodies prefer the terminal
 * gates, smaller aircraft the concourses, and everyone uses remote stands only when the gates are taken.
 * @param v The aircraft.
 * @param t The gate.
 * @return Penalty, in tiles.
 */
static uint GetModularGatePreference(const Aircraft *v, TileIndex t)
{
	bool cargo = GetGateType(t) == GateType::Cargo;
	bool wide = GetModularHeaviness(v) >= 128;
	uint pref = 0;
	if (!cargo) switch (GetModularStandKind(t)) {
		case ModularStandKind::Terminal: pref = wide ? 0 : 20; break;
		case ModularStandKind::Concourse: pref = wide ? 20 : 0; break;
		default: pref = 80; break;
	}
	/* A light pull towards parking beside aircraft of the same size, so big and small ones gather in groups. */
	int pull = 0;
	/* Airline areas: an airline's aircraft go to its own gates; the others keep away from them. */
	{
		const Station *st = Station::GetByTile(t);
		uint8_t mine = 0;
		for (uint i = 0; i < 3; i++) {
			uint16_t g = st->airport.modular_area_group[i];
			if (g == 0xFFFF || !Group::IsValidID(g)) continue;
			if (v->group_id == GroupID(g) || GroupIsInGroup(v->group_id, GroupID(g))) mine = i + 1;
		}
		uint8_t area = GetGateArea(t);
		if (area != 0 && (area > 3 || st->airport.modular_area_group[area - 1] == 0xFFFF || !Group::IsValidID(st->airport.modular_area_group[area - 1]))) area = 0; // Area of a deleted group.
		if (area != 0 && area == mine) pull -= 40;
		else if (area != 0) pull += 150;
		else if (mine != 0) pull += 60;
	}
	if (cargo) {
		/* Freighters park beside their own airline's: the same group (FedEx with FedEx, UPS with UPS), and away from
		 * another airline's line of stands. Ungrouped freighters go wherever there is room. */
		if (v->group_id == DEFAULT_GROUP) return static_cast<uint>(std::max<int>(0, 80 + pull));
		/* Towards the nearest stand the airline already uses at this airport, wherever it is, so its aircraft keep
		 * to one cargo area instead of filling whichever is nearest the runway they landed on. */
		uint nearest_own = UINT_MAX;
		for (const Aircraft *a : Aircraft::Iterate()) {
			if (a == v || !a->IsNormalAircraft() || !IsModularFreighter(a) || a->group_id == DEFAULT_GROUP) continue;
			TileIndex at = a->modular_phase == to_underlying(ModularPhase::AtGate) ? TileVirtXY(a->x_pos, a->y_pos) : a->modular_target;
			if (!IsValidTile(at) || at == t) continue;
			if (!IsModularAirportTile(at) || GetStationIndex(at) != GetStationIndex(t) || GetAirportPiece(at) != AirportPiece::Gate) continue;
			uint d = DistanceManhattan(at, t);
			if (a->group_id == v->group_id) {
				nearest_own = std::min(nearest_own, d);
			} else if (d <= 3) {
				pull += 20;
			}
		}
		if (nearest_own != UINT_MAX) pull += static_cast<int>(std::min<uint>(nearest_own, 60)) * 5 - 30;
		return static_cast<uint>(std::max<int>(0, 80 + pull));
	}
	for (DiagDirection d : EnumRange(DiagDirection::End)) {
		TileIndex n = TileAddByDiagDir(t, d);
		if (!IsValidTile(n) || !IsTileType(n, TileType::Station) || GetStationIndex(n) != GetStationIndex(t) || !IsModularAirportTile(n) || GetAirportPiece(n) != AirportPiece::Gate) continue;
		for (const Aircraft *a : Aircraft::Iterate()) {
			if (a == v || !a->IsNormalAircraft() || a->modular_phase != to_underlying(ModularPhase::AtGate) || TileVirtXY(a->x_pos, a->y_pos) != n) continue;
			pull += ((GetModularHeaviness(a) >= 128) == wide) ? -4 : 4;
			break;
		}
	}
	return static_cast<uint>(std::max<int>(0, static_cast<int>(pref) + pull));
}

/**
 * Choose a free gate: the reachable free gate (cargo stand for freighters) with the shortest taxi route from where the aircraft is.
 * @param v The aircraft.
 * @param st The airport.
 * @param avoid A gate not to choose (the watchdog looks for another one).
 * @param[out] reachable If given, set to whether any suitable gate can be reached at all, busy or not.
 * @return The gate, or INVALID_TILE if none is free.
 */
static TileIndex ChooseModularGate(const Aircraft *v, const Station *st, TileIndex avoid = INVALID_TILE, bool *reachable = nullptr)
{
	TileIndex here = TileVirtXY(v->x_pos, v->y_pos);
	/* Freighters use cargo stands and passenger aircraft use gates; only when the airport has no
	 * stand of the right type at all may they use the other type. */
	GateType wanted = IsModularFreighter(v) ? GateType::Cargo : GateType::Passenger;
	bool have_wanted = false;
	for (TileIndex t : st->airport) {
		if (IsModularAirportTileOf(t, st->index) && GetAirportPiece(t) == AirportPiece::Gate && GetGateType(t) == wanted) {
			have_wanted = true;
			break;
		}
	}
	/* Distances *to* here equal distances *from* here: taxi routes work both ways. */
	const ModularDistanceCache *c;
	const std::vector<uint16_t> &dist = ModularTaxiDistances(st, here, c);
	if (reachable != nullptr) *reachable = false;
	TileIndex best = INVALID_TILE;
	uint best_dist = UINT16_MAX;
	for (TileIndex t : st->airport) {
		if (!IsModularAirportTileOf(t, st->index) || GetAirportPiece(t) != AirportPiece::Gate) continue;
		if (have_wanted && GetGateType(t) != wanted) continue;
		if (t == avoid) continue;
		uint d = dist[(TileY(t) - TileY(c->origin)) * c->w + (TileX(t) - TileX(c->origin))];
		if (d < UINT16_MAX && reachable != nullptr) *reachable = true;
		if (d >= UINT16_MAX) continue;
		d += GetModularGatePreference(v, t);
		if (d >= best_dist) continue;
		if (!IsModularGateFree(st, t, v)) continue;
		best_dist = d;
		best = t;
	}
	return best;
}

/**
 * Choose the reachable hangar with the shortest taxi route.
 * @param v The aircraft.
 * @param st The airport.
 * @return The hangar, or INVALID_TILE if there is none.
 */
static TileIndex ChooseModularHangar(const Aircraft *v, const Station *st, TileIndex avoid = INVALID_TILE)
{
	TileIndex here = TileVirtXY(v->x_pos, v->y_pos);
	TileIndex best = INVALID_TILE;
	uint best_dist = UINT_MAX;
	bool wide = GetModularHeaviness(v) >= 128;
	for (TileIndex h : st->airport.modular_hangars) {
		if (h == avoid) continue;
		/* At a municipal airport: our own airline's hangars, or the airport's; never another airline's. */
		Owner o = GetTileOwner(h);
		if (o != v->owner && o != OWNER_NONE) continue;
		/* Widebodies need a big hangar; small aircraft leave those free if they can. */
		uint d = ModularRouteLength(st, here, h);
		if (d == UINT_MAX) continue;
		if (o == OWNER_NONE && st->owner == OWNER_NONE) d += 30; // Our own hangar first.
		bool big = IsModularBigHangar(h, st->index);
		if (wide && !big) d += 40;
		if (!wide && big) d += 10;
		if (d < best_dist) {
			best_dist = d;
			best = h;
		}
	}
	return best;
}

/**
 * Does the aircraft want to go into a hangar of this airport?
 * @param v The aircraft.
 * @param st The airport.
 * @return \c true iff its order is to go to a hangar here and the airport has one.
 */
static bool WantsModularHangar(const Aircraft *v, const Station *st)
{
	return v->current_order.IsType(OT_GOTO_DEPOT) && v->current_order.GetDestination() == st->index && st->airport.HasHangar();
}

/**
 * After landing (or leaving a gate), pick what to do next on the ground.
 * @param v The aircraft.
 * @param st The airport.
 */
static void ChooseModularGroundTask(Aircraft *v, const Station *st)
{
	v->modular_path.clear();
	v->modular_target = INVALID_TILE;
	if (WantsModularHangar(v, st)) {
		SetModularPhase(v, ModularPhase::TaxiToHangar);
	} else if (v->current_order.IsType(OT_GOTO_STATION) && v->current_order.GetDestination() == st->index) {
		SetModularPhase(v, ModularPhase::TaxiIn);
		v->modular_target = ChooseModularGate(v, st);
	} else {
		SetModularPhase(v, ModularPhase::TaxiOut);
		v->modular_runway = INVALID_TILE;
	}
}

/**
 * Drive an aircraft at (or flying to) a player-built airport.
 * @param v The aircraft.
 * @param st Its target airport, which is modular.
 */
/**
 * Is the runway empty for an aircraft about to touch down? Nobody else may be on it any more,
 * apart from aircraft already turning off.
 * @param st The airport.
 * @param v The aircraft on final.
 * @return \c true if it may land.
 */
static bool IsModularRunwayEmptyForTouchdown(const Station *st, const Aircraft *v)
{
	std::optional<ModularRunway> rwy = GetAircraftRunway(v);
	if (!rwy.has_value()) return true;
	const ModularTraffic &tr = GetModularTraffic(st);
	for (const auto &[other, id] : tr.runway_users) {
		if (id != v->index && RunwaysOverlap(other, *rwy)) return false;
	}
	for (uint i = 0; i < rwy->length; i++) {
		auto it = tr.taken.find(rwy->GetTile(i).base());
		if (it == tr.taken.end() || it->second == v->index) continue;
		const Aircraft *a = Aircraft::Get(it->second);
		if (GetModularPhase(a) == ModularPhase::TaxiIn && !a->modular_path.empty() && !IsModularRunwayTile(a->modular_path.front())) continue;
		return false;
	}
	return true;
}

/**
 * Landing sequence: is another aircraft waiting for the same runway that has held longer? It goes first,
 * so nobody circles forever while newcomers keep slipping in.
 * @param v The aircraft at the approach fix.
 * @param st The airport.
 * @return \c true if \a v must hold once more.
 */
static bool HasModularSeniorArrival(const Aircraft *v, const Station *st)
{
	if (v->modular_emergency) return false; // Priority over everyone.
	for (const Aircraft *a : Aircraft::Iterate()) {
		if (a != v && a->modular_emergency && a->targetairport == st->index && a->modular_phase == to_underlying(ModularPhase::Approach) && a->modular_runway == v->modular_runway) return true;
	}

	for (const Aircraft *a : Aircraft::Iterate()) {
		if (a == v || a->targetairport != st->index || a->modular_phase != to_underlying(ModularPhase::Approach)) continue;
		if (a->modular_runway != v->modular_runway || a->modular_wait == 0) continue;
		/* Only aircraft about as close to the runway as we are count: a senior one far out on its holding
		 * leg must not keep the runway empty while it flies back. */
		uint a_dist = DistanceManhattan(TileVirtXY(a->x_pos, a->y_pos), v->modular_runway);
		uint v_dist = DistanceManhattan(TileVirtXY(v->x_pos, v->y_pos), v->modular_runway);
		if (a_dist > v_dist + 3) continue;
		if (a->modular_wait > v->modular_wait || (a->modular_wait == v->modular_wait && a->modular_wait > 0 && a->index < v->index)) return true;
	}
	return false;
}

/**
 * Is there somewhere to park for an aircraft about to land? When every gate (and remote stand) is taken it
 * keeps circling rather than landing and blocking the taxiways during the departure wave.
 * @param v The aircraft.
 * @param st The airport.
 * @return \c true if it may land.
 */
static bool HasModularParkingFor(const Aircraft *v, const Station *st)
{
	if (v->modular_emergency) return true; // Lands first, whatever.

	if (!v->current_order.IsType(OT_GOTO_STATION) || v->current_order.GetDestination() != st->index) return true; // Going to a hangar.
	if (st->airport.modular_hub == 0) return true;
	GateType wanted = IsModularFreighter(v) ? GateType::Cargo : GateType::Passenger;
	bool any = false;
	for (TileIndex t : st->airport) {
		if (!IsModularAirportTileOf(t, st->index) || GetAirportPiece(t) != AirportPiece::Gate || GetGateType(t) != wanted) continue;
		any = true;
		if (IsModularGateFree(st, t, v)) return true;
	}
	return !any; // No stand of its kind at all: it'll use another kind.
}

/** Hub airports: the departure wave lasts this long, then the gates hold aircraft again. */
static constexpr uint MODULAR_BANK_WINDOW = Ticks::DAY_TICKS * 2;
/** Hub airports: one in this many aircraft ignores the waves and comes and goes at any time. */
static constexpr uint MODULAR_BANK_FREE_ONE_IN = 6;
/** Hub airports: a departure wave starts when this share of the gates (in 1/100) has an aircraft parked. */
static constexpr uint MODULAR_BANK_FILL_PERCENT = 80;

/**
 * Is a departure wave on at this hub?
 * @param st The airport.
 * @return \c true while aircraft may leave.
 */
static bool IsModularDepartureWave(const Station *st)
{
	return st->airport.modular_wave_last != 0 && TimerGameTick::counter - st->airport.modular_wave_last < MODULAR_BANK_WINDOW;
}

/**
 * How long until the next departure wave at a hub, at the latest? It comes earlier when the gates fill up.
 * @param st The airport.
 * @return 0 while a wave is on, else ticks until the latest time for the next one; -1 if it isn't a hub.
 */
int GetModularTicksToNextWave(const Station *st)
{
	if (!st->airport.modular || st->airport.modular_hub == 0) return -1;
	if (IsModularDepartureWave(st)) return 0;
	uint64_t cycle = static_cast<uint64_t>(std::max<uint>(st->airport.modular_hub, 5)) * Ticks::DAY_TICKS;
	uint64_t since = TimerGameTick::counter - st->airport.modular_wave_last;
	return since >= cycle ? 1 : static_cast<int>(cycle - since);
}

/**
 * Count a hub's passenger gates and the aircraft parked at them; start a departure wave when about 85% of the gates
 * are taken, or when the hub's interval has passed since the last one. Announced with a floating text.
 * Checked a few times a day.
 * @param st The airport.
 */
static void UpdateModularWave(Station *st)
{
	if (st->airport.modular_hub == 0 || (TimerGameTick::counter + st->index.base()) % 16 != 0) return;
	if (st->airport.modular_wave_checked == TimerGameTick::counter) return;
	st->airport.modular_wave_checked = TimerGameTick::counter;
	/* Gates already assigned to aircraft taxiing in count as taken: they are part of this bank. */
	std::set<uint32_t> assigned;
	for (const Aircraft *a : Aircraft::Iterate()) {
		if (a->IsNormalAircraft() && a->targetairport == st->index && a->modular_phase == to_underlying(ModularPhase::TaxiIn) && IsValidTile(a->modular_target)) assigned.insert(a->modular_target.base());
	}
	uint gates = 0, used = 0;
	for (TileIndex t : st->airport) {
		if (!IsModularAirportTileOf(t, st->index) || GetAirportPiece(t) != AirportPiece::Gate) continue;
		/* Passenger gates at a building count; remote stands and cargo stands are extra. */
		if (GetGateType(t) != GateType::Passenger || GetModularStandKind(t) == ModularStandKind::Remote) continue;
		gates++;
		if (assigned.contains(t.base())) {
			used++;
			continue;
		}
		for (const Vehicle *u : VehiclesOnTile(t)) {
			if (u->type == VehicleType::Aircraft && u->IsPrimaryVehicle() && Aircraft::From(u)->modular_phase == to_underlying(ModularPhase::AtGate)) {
				used++;
				break;
			}
		}
	}
	st->airport.modular_gates = gates;
	st->airport.modular_gates_used = used;
	if (IsModularDepartureWave(st)) return;

	uint64_t cycle = static_cast<uint64_t>(std::max<uint>(st->airport.modular_hub, 5)) * Ticks::DAY_TICKS;
	bool full = gates > 0 && used * 100 >= gates * MODULAR_BANK_FILL_PERCENT;
	bool late = TimerGameTick::counter - st->airport.modular_wave_last >= cycle;
	if (!full && !late) return;
	/* Not right after the last one: give the gates a chance to empty and fill again. */
	if (st->airport.modular_wave_last != 0 && TimerGameTick::counter - st->airport.modular_wave_last < MODULAR_BANK_WINDOW * 3) return;

	st->airport.modular_wave_last = TimerGameTick::counter;
	Debug(Facility::Misc, Severity::Debug1, "[modapt] t {} departure wave at station {}: {} of {} gates taken{}", TimerGameTick::counter, st->index, used, gates, full ? "" : " (time limit)");
	SetWindowDirty(WindowClass::StationView, st->index);
	/* No pop-up over the airport: the airport window shows the bank and its departures. */
}

/**
 * Should an aircraft stay at its gate for now: its turnaround isn't done yet, or it is at a hub
 * waiting for the next departure wave? It keeps loading meanwhile, so connecting passengers board.
 * @param v The aircraft.
 * @return \c true if it must not leave yet.
 */
static TileIndex ChooseModularHoldingPad(const Aircraft *v, const Station *st);
static bool IsModularFreighter(const Aircraft *v);

/**
 * Is an arriving aircraft of the same kind (passengers or freight) waiting for a gate at this airport?
 * @param v The departure at its gate.
 * @param st The airport.
 * @return \c true if someone landed and has no gate to go to.
 */
static bool IsModularGateNeeded(const Aircraft *v, const Station *st)
{
	bool freighter = IsModularFreighter(v);
	uint arriving = 0;
	for (const Aircraft *a : Aircraft::Iterate()) {
		if (a == v || !a->IsNormalAircraft() || a->targetairport != st->index) continue;
		ModularPhase phase = GetModularPhase(a);
		if (IsModularFreighter(a) != freighter) continue;
		bool has_gate = a->modular_target != INVALID_TILE && IsModularAirportTileOf(a->modular_target, st->index) && GetAirportPiece(a->modular_target) == AirportPiece::Gate;
		/* Landed and nowhere to go: definitely. */
		if ((phase == ModularPhase::TaxiIn || phase == ModularPhase::Rollout) && !has_gate) return true;
		if (phase == ModularPhase::Approach || phase == ModularPhase::Final) arriving++;
	}
	if (MODULAR_HOLD_FOR_INBOUND == 0 || arriving == 0) return false;
	/* Aircraft on the way in and hardly a free gate of the right kind left: make room before they land. */
	GateType wanted = freighter ? GateType::Cargo : GateType::Passenger;
	uint free = 0;
	for (TileIndex t : st->airport) {
		if (!IsModularAirportTileOf(t, st->index) || GetAirportPiece(t) != AirportPiece::Gate || GetGateType(t) != wanted) continue;
		bool used = false;
		for (const Aircraft *a : Aircraft::Iterate()) {
			if (a->IsNormalAircraft() && (a->modular_target == t || (a->targetairport == st->index && TileVirtXY(a->x_pos, a->y_pos) == t))) {
				used = true;
				break;
			}
		}
		if (!used && ++free > arriving / 2 + 1) return false;
	}
	return true;
}

/**
 * A departure that is only waiting (for the wave or for room on the taxiways) gives up its gate to an arrival
 * that needs one, and waits on a holding ramp instead.
 * @param v The departure at its gate, done loading.
 * @param st The airport.
 * @return \c true if it now leaves for a holding ramp.
 */
static bool MoveModularDepartureToHoldingPad(Aircraft *v, const Station *st)
{
	if (v->modular_hold_state != 0 || !IsModularRetryTick(v, 16)) return false;
	if (!v->vehicle_flags.Test(VehicleFlag::LoadingFinished)) return false;
	if (!IsModularGateNeeded(v, st)) return false;
	TileIndex pad = ChooseModularHoldingPad(v, st);
	if (pad == INVALID_TILE) return false;
	v->modular_hold_pad = pad;
	v->modular_hold_state = 1;
	v->modular_wave_released = true;
	Debug(Facility::Misc, Severity::Debug1, "[modapt] t {} aircraft {} gives up its gate for an arrival, holds at {}x{}", TimerGameTick::counter, v->unitnumber, TileX(pad), TileY(pad));
	return true;
}

/**
 * Is another aircraft at this airport ready to leave its gate, and waiting for room on the taxiways for longer?
 * Gates are let go first come, first served, so nobody waits for ever behind luckier aircraft.
 * @param v The aircraft asking.
 * @param st Its airport.
 * @return True if v has to let another go first.
 */
static bool IsModularGateQueueAhead(const Aircraft *v, const Station *st)
{
	if (v->modular_gate_ready == 0) return true; // Not in the queue yet: join it first.
	for (const Aircraft *a : Aircraft::Iterate()) {
		if (a == v || !a->IsNormalAircraft() || a->modular_gate_ready == 0 || a->targetairport != st->index) continue;
		if (a->modular_phase != to_underlying(ModularPhase::AtGate)) continue;
		if (a->modular_gate_ready < v->modular_gate_ready || (a->modular_gate_ready == v->modular_gate_ready && a->index < v->index)) return true;
	}
	return false;
}

/**
 * Does an aircraft at a gate of a player-built airport have to stay there for now?
 * @param v The aircraft.
 * @param query Only ask (for windows): change nothing.
 * @return True while the turnaround isn't finished, or it waits for a departure wave or room on the taxiways.
 */
bool ModularAircraftHoldsAtGate(const Aircraft *v, bool query)
{
	if (v->modular_phase != to_underlying(ModularPhase::AtGate)) return false;
	if (v->modular_hold != 0) return true;
	const Station *st = Station::GetIfValid(v->targetairport);
	if (st == nullptr || !st->airport.modular) return false;
	Aircraft *w = const_cast<Aircraft *>(v);
	/* At a hub, wait for the next departure wave (a few aircraft come and go any time). */
	if (st->airport.modular_hub != 0 && !v->modular_wave_released && v->index.base() % MODULAR_BANK_FREE_ONE_IN != 0 && !IsModularFreighter(v)) {
		if (!IsModularDepartureWave(st)) return query || !MoveModularDepartureToHoldingPad(w, st);
		if (!query) w->modular_wave_released = true; // Released by this wave, even if it has to wait below.
	}
	/* Departure metering, like real hubs: when the lines to the runways are long, wait at the gate rather
	 * than block the taxiways. The aircraft ready longest goes first, and nobody waits longer than a few days. */
	if (MODULAR_DEPARTURE_METERING) {
		if (query) return v->modular_gate_ready != 0;
		if (v->modular_gate_ready == 0) w->modular_gate_ready = std::max<uint64_t>(1, TimerGameTick::counter);
		ModularTraffic &tr = GetModularTraffic(st);
		/* No time limit: letting everyone who waited long go at once flooded the taxiways and locked in the arrivals. */
		if (tr.taxi_out >= std::max<uint>(1, tr.departure_runways) * MODULAR_METER_PER_RUNWAY || IsModularGateQueueAhead(v, st)) {
			Debug(Facility::Misc, Severity::Debug2, "[modapt] hold {}: metering, {} taxiing out", v->unitnumber, tr.taxi_out);
			return !MoveModularDepartureToHoldingPad(w, st);
		}
		tr.taxi_out++; // This one goes now: count it, so a whole wave isn't let go in the same tick.
	}
	return false;
}

/** Chance per day that the wind at a player-built airport shifts, so the runways are used the other way: 1 in this many. */
static constexpr uint MODULAR_WIND_CHANGE_DAYS = 60;
static constexpr bool MODULAR_WIND_CHANGES = false; ///< The wind stays as it was when the airport was built.

/**
 * Once a day, maybe shift the wind at a player-built airport. Aircraft on final or rolling keep going;
 * everyone else switches to the new direction (see the approach and taxi-out phases).
 * @param st The airport.
 */
static void UpdateModularWind(Station *st)
{
	if (TimerGameTick::counter % Ticks::DAY_TICKS != 0 || st->airport.modular_wind_checked == TimerGameTick::counter) return;
	st->airport.modular_wind_checked = TimerGameTick::counter;
	SetWindowDirty(WindowClass::StationView, st->index); // Hub countdown, aircraft parked.
	/* The wind no longer shifts: each change sent everyone on the ground taxiing to the other ends of the runways. */
	if (!MODULAR_WIND_CHANGES || !Chance16(1, MODULAR_WIND_CHANGE_DAYS)) return;
	static const Direction winds[] = {Direction::N, Direction::E, Direction::S, Direction::W};
	Direction old_wind = st->airport.modular_wind;
	do {
		st->airport.modular_wind = winds[GB(Random(), 0, 2)];
	} while (st->airport.modular_wind == old_wind);
	Debug(Facility::Misc, Severity::Debug1, "[modapt] t {} wind change at station {}: {} -> {}", TimerGameTick::counter, st->index, old_wind, st->airport.modular_wind);
}

/** Chance per day that an arriving aircraft at an airport with a fire station declares an emergency: 1 in this many. */
static constexpr uint MODULAR_EMERGENCY_DAYS = 45;
/** Fire truck speed in pixels per tick. */
static constexpr int MODULAR_FIRE_TRUCK_SPEED = 2;

/** An airport fire truck: scenery that drives the taxiways to meet an aircraft in trouble. */
struct ModularFireTruck {
	enum class State : uint8_t { Out, Waiting, Following, Return };
	StationID st;
	TileIndex home; ///< Taxiway tile in front of the fire station.
	VehicleID follow; ///< The aircraft in trouble.
	std::vector<TileIndex> route;
	size_t next = 0;
	int x = 0, y = 0; ///< World pixel position of the centre.
	bool along_x = true;
	bool positive = false; ///< Heading towards higher x or y (so it faces that way).
	State state = State::Out;
	uint64_t since = 0;
	uint8_t slot = 0; ///< Which truck of the pair: the second keeps a tile further back.
	TileIndex chased = INVALID_TILE; ///< Tile of the aircraft it follows, when the route was last planned.
};
static std::vector<ModularFireTruck> _modular_fire_trucks;

/**
 * Apron buses: scenery that carries passengers between the terminal and the remote stands. They stay airside: they
 * come out of the terminal onto the apron and drive along the back of the stand rows (the apron service road, behind
 * the aircraft noses), never on a public road and only on a taxiway where there is no other way. A bus drives out
 * when an aircraft parks at a remote stand, waits in the bay beside it while the passengers get off, goes back, and
 * comes again for boarding. They come out of and go back in at a terminal door. They look like the game's own buses,
 * keep to their lane, cut corners on the diagonal and ease in and out of their stops, like road vehicles.
 */
struct ModularApronBus {
	enum class State : uint8_t { Out, Parked, Back };
	enum class Kind : uint8_t { Bus, Baggage, Cargo, Shuttle }; ///< A bus; a tug with baggage carts or cargo for an aircraft; or cargo moving between warehouse doors.
	Kind kind = Kind::Bus;
	StationID st;
	TileIndex stand = INVALID_TILE; ///< The remote stand it serves.
	TileIndex stop = INVALID_TILE; ///< The apron tile at the terminal door it came from.
	std::vector<std::pair<int, int>> path; ///< Lane points to drive through, in world pixels * 256.
	size_t next = 1;
	int x = 0, y = 0; ///< Position, world pixels * 256.
	int speed = 0; ///< Pixels * 256 per tick.
	Direction dir = Direction::NE;
	State state = State::Out;
	std::deque<std::pair<int, int>> trail; ///< Where it drove, newest first, a point per pixel: the carts follow it.
	uint8_t carts = 3; ///< Carts or dollies behind the tug.
	uint8_t seed = 0; ///< Picks what each dolly carries.
	bool loaded = true; ///< Cargo dollies carry something (else they are empty).
};
static constexpr int MODULAR_TRAIN_SPACING = 4; ///< Pixels from one cart (or the tug) to the next.
static std::vector<ModularApronBus> _modular_apron_buses;

static bool ModularBusCanDrive(TileIndex t, StationID st);

/**
 * Where a cart some way behind a tug is: that far back along the tug's trail.
 * @param back Pixels behind the tug.
 * @return The position (pixels * 256) and the way the cart faces.
 */
static std::pair<std::pair<int, int>, Direction> ModularTrainCart(const ModularApronBus &b, int back);

static void CollectModularApronBuses(std::vector<ModularApronBusView> &out)
{
	for (const ModularApronBus &b : _modular_apron_buses) {
		/* Out of sight inside the terminal (driving in or out). */
		auto visible = [&b](int x, int y) { return ModularBusCanDrive(TileVirtXY(x / 256, y / 256), b.st); };
		if (b.kind == ModularApronBus::Kind::Bus) {
			if (visible(b.x, b.y)) out.push_back({b.x / 256, b.y / 256, b.dir, ModularApronBusView::Sprite::Bus});
			continue;
		}
		if (visible(b.x, b.y)) out.push_back({b.x / 256, b.y / 256, b.dir, ModularApronBusView::Sprite::Tug});
		for (int k = 1; k <= b.carts; k++) {
			auto [pos, dir] = ModularTrainCart(b, k * MODULAR_TRAIN_SPACING);
			if (!visible(pos.first, pos.second)) continue;
			using S = ModularApronBusView::Sprite;
			S spr = S::Cart;
			if (b.kind != ModularApronBus::Kind::Baggage) {
				/* Mostly containers, some netted pallets; now and then an empty dolly in a shuttle. */
				uint r = (b.seed * 7 + k * 13) % 10;
				spr = !b.loaded ? S::Empty : r < 6 ? S::Container : (r < 9 || b.kind == ModularApronBus::Kind::Cargo) ? S::Pallet : S::Empty;
			}
			out.push_back({pos.first / 256, pos.second / 256, dir, spr});
		}
	}
}

static std::unordered_map<uint32_t, std::vector<ModularApronBusView>> _modular_apron_views; ///< Per tile, what is drawn there.
static uint64_t _modular_apron_views_tick = UINT64_MAX; ///< Tick the per-tile list was made for.

/**
 * The buses, tugs and carts to draw on a tile. The list for all tiles is made once per tick, not for every tile drawn.
 * @param t The tile.
 * @return Those on it; may be empty.
 */
const std::vector<ModularApronBusView> &GetModularApronBusesAt(TileIndex t)
{
	static const std::vector<ModularApronBusView> none;
	if (_modular_apron_views_tick != TimerGameTick::counter) {
		_modular_apron_views_tick = TimerGameTick::counter;
		_modular_apron_views.clear();
		std::vector<ModularApronBusView> all;
		CollectModularApronBuses(all);
		for (const ModularApronBusView &v : all) _modular_apron_views[TileVirtXY(v.x, v.y).base()].push_back(v);
	}
	auto it = _modular_apron_views.find(t.base());
	return it == _modular_apron_views.end() ? none : it->second;
}

/** Forget all apron scenery, for a new or loaded game. */
void ResetModularApronScenery()
{
	_modular_apron_buses.clear();
	_modular_apron_views.clear();
	_modular_apron_views_tick = UINT64_MAX;
}

/** Can an apron bus drive on this tile of this airport: a stand or apron/taxiway, never a runway or building? */
static bool ModularBusCanDrive(TileIndex t, StationID st)
{
	if (!IsValidTile(t) || !IsModularAirportTileOf(t, st)) return false;
	AirportPiece p = GetAirportPiece(t);
	return p == AirportPiece::Gate || p == AirportPiece::Taxiway;
}

/** The side of a terminal or concourse this apron tile touches, or DiagDirection::Invalid if it is not at a terminal door. */
static DiagDirection ModularBusTerminalSide(TileIndex t, StationID st, bool cargo = false)
{
	for (DiagDirection d : EnumRange(DiagDirection::End)) {
		TileIndex n = TileAddByDiagDir(t, d);
		if (!IsValidTile(n) || !IsModularAirportTileOf(n, st)) continue;
		AirportPiece p = GetAirportPiece(n);
		if (cargo) {
			if (p == AirportPiece::Terminal && GetTerminalStyle(n) == TerminalStyle::CargoBuilding) return d;
		} else if (p == AirportPiece::Concourse || (p == AirportPiece::Terminal && GetTerminalStyle(n) == TerminalStyle::Terminal)) {
			return d;
		}
	}
	return DiagDirection::Invalid;
}

/**
 * The airside way between two apron tiles: along stands where it can, over taxiways only if it must.
 * @param to The tile to get to, or INVALID_TILE for the nearest terminal door.
 * @return The tiles, both ends included; empty if there is no way.
 */
/** Is this an empty cargo stand: where a shuttle may drive (it keeps off taxiways and away from parked aircraft)? */
static bool ModularShuttleCanDrive(TileIndex t, StationID st)
{
	if (!ModularBusCanDrive(t, st) || GetAirportPiece(t) != AirportPiece::Gate || GetGateType(t) != GateType::Cargo) return false;
	for (const Vehicle *v : VehiclesOnTile(t)) {
		if (v->type == VehicleType::Aircraft) return false;
	}
	return true;
}

static std::vector<TileIndex> PlanModularBusRoute(StationID st, TileIndex from, TileIndex to, bool cargo = false, bool shuttle = false)
{
	std::map<uint32_t, std::pair<int, TileIndex>> best; // tile -> (cost, came from)
	using Item = std::pair<int, uint32_t>;
	std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
	best[from.base()] = {0, INVALID_TILE};
	open.push({0, from.base()});
	TileIndex found = INVALID_TILE;
	while (!open.empty() && best.size() < 4000) {
		auto [cost, tb] = open.top();
		open.pop();
		TileIndex t{tb};
		if (cost != best[tb].first) continue;
		if (to == INVALID_TILE ? ModularBusTerminalSide(t, st, cargo) != DiagDirection::Invalid : t == to) { found = t; break; }
		for (DiagDirection d : EnumRange(DiagDirection::End)) {
			TileIndex n = TileAddByDiagDir(t, d);
			if (shuttle ? !ModularShuttleCanDrive(n, st) : !ModularBusCanDrive(n, st)) continue;
			int step = GetAirportPiece(n) == AirportPiece::Gate ? 2 : 6; // Keep off the taxiways.
			auto it = best.find(n.base());
			if (it != best.end() && it->second.first <= cost + step) continue;
			best[n.base()] = {cost + step, t};
			open.push({cost + step, n.base()});
		}
	}
	if (found == INVALID_TILE) return {};
	std::vector<TileIndex> route;
	for (TileIndex t = found; t != INVALID_TILE; t = best[t.base()].second) route.push_back(t);
	std::reverse(route.begin(), route.end());
	return route;
}

/**
 * Lane points for an airside route. Each straight piece keeps to the edge of the apron (the side away from the
 * other apron tiles, where the service road runs behind the stands): the bus with that edge on the side traffic
 * keeps to drives next to it, the other way a lane further in. Corners are cut on the diagonal. The bus finishes
 * pulled in to the edge (the bay by a stand, or the kerb at the terminal door).
 */
static std::vector<std::pair<int, int>> ModularBusLanePath(StationID st, const std::vector<TileIndex> &route, std::pair<int, int> start_nudge)
{
	std::vector<std::pair<int, int>> pts;
	size_t n = route.size();
	if (n < 2) return pts;
	int side = _settings_game.vehicle.road_side == RoadVehicleDrivingSide::Right ? 1 : -1;
	using V = std::pair<int, int>;
	auto dirv = [](TileIndex a, TileIndex b) { return V(TileX(b) > TileX(a) ? 1 : TileX(b) < TileX(a) ? -1 : 0, TileY(b) > TileY(a) ? 1 : TileY(b) < TileY(a) ? -1 : 0); };
	auto blocked = [st](TileIndex t, V e) {
		TileIndex o = TileAddWrap(t, e.first, e.second);
		return o == INVALID_TILE || !ModularBusCanDrive(o, st);
	};
	/* Per piece of route (between tile j and j + 1): its heading, the edge it keeps to, and how far over. */
	std::vector<V> head(n - 1), edge(n - 1);
	std::vector<int> off(n - 1);
	for (size_t j = 0; j + 1 < n; j++) {
		V h = dirv(route[j], route[j + 1]);
		V r(h.second, -h.first); // Right of the heading.
		int score_r = blocked(route[j], r) + blocked(route[j + 1], r);
		int score_l = blocked(route[j], V(-r.first, -r.second)) + blocked(route[j + 1], V(-r.first, -r.second));
		V e;
		if (score_r != score_l) {
			e = score_r > score_l ? r : V(-r.first, -r.second);
		} else if (j > 0 && (edge[j - 1].first * h.first + edge[j - 1].second * h.second) == 0) {
			e = edge[j - 1]; // Keep to the same edge round a straight bit with apron on both sides.
		} else {
			e = V(r.first * side, r.second * side);
		}
		head[j] = h;
		edge[j] = e;
		bool near = e == V(r.first * side, r.second * side); // The edge is on the side traffic keeps to.
		off[j] = near ? 5 : 2;
	}
	auto centre = [](TileIndex t) { return V(TileX(t) * TILE_SIZE + TILE_SIZE / 2, TileY(t) * TILE_SIZE + TILE_SIZE / 2); };
	auto px = [](int x, int y) { return V(x * 256, y * 256); };
	{
		V c = centre(route[0]);
		pts.push_back(px(c.first + start_nudge.first, c.second + start_nudge.second));
	}
	for (size_t i = 0; i < n; i++) {
		V c = centre(route[i]);
		size_t jin = i > 0 ? i - 1 : 0, jout = i + 1 < n ? i : n - 2;
		V hin = head[jin], hout = head[jout];
		V lin(c.first + edge[jin].first * off[jin], c.second + edge[jin].second * off[jin]);
		V lout(c.first + edge[jout].first * off[jout], c.second + edge[jout].second * off[jout]);
		if (i == n - 1) {
			/* Pull in to the edge and stop. */
			pts.push_back(px(lin.first - hin.first * 4, lin.second - hin.second * 4));
			pts.push_back(px(c.first + edge[jin].first * 7, c.second + edge[jin].second * 7));
		} else if (hin == hout) {
			pts.push_back(px(lin.first, lin.second));
			if (lout != lin) pts.push_back(px(lout.first + hout.first * 4, lout.second + hout.second * 4));
		} else if (hin.first == -hout.first && hin.second == -hout.second) {
			pts.push_back(px(lin.first, lin.second)); // Turning round (only at the very start).
			pts.push_back(px(lout.first, lout.second));
		} else {
			/* Where the two lanes cross, from a little before to a little after. */
			int kx = c.first + edge[jin].first * off[jin] + edge[jout].first * off[jout];
			int ky = c.second + edge[jin].second * off[jin] + edge[jout].second * off[jout];
			pts.push_back(px(kx - hin.first * 3, ky - hin.second * 3));
			pts.push_back(px(kx + hout.first * 3, ky + hout.second * 3));
		}
	}
	return pts;
}

/** Which way a bus faces when driving (dx, dy). */
static Direction ModularBusDirection(int dx, int dy, Direction old)
{
	if (dx == 0 && dy == 0) return old;
	int ax = std::abs(dx), ay = std::abs(dy);
	int sx = ax * 5 < ay * 2 ? 0 : (dx > 0 ? 1 : -1); // Within about 22 degrees of an axis counts as along it.
	int sy = ay * 5 < ax * 2 ? 0 : (dy > 0 ? 1 : -1);
	static const Direction table[3][3] = {
		/* sy = -1, 0, +1 */
		{Direction::N, Direction::NE, Direction::E},  // sx = -1
		{Direction::NW, old, Direction::SE},          // sx = 0
		{Direction::W, Direction::SW, Direction::S},  // sx = +1
	};
	return table[sx + 1][sy + 1];
}

/** Send a bus along a new airside route. @return false if there is no way. */
static bool RouteModularBus(ModularApronBus &bus, TileIndex from, TileIndex to, bool into_terminal = false)
{
	bool cargo = bus.kind == ModularApronBus::Kind::Cargo || bus.kind == ModularApronBus::Kind::Shuttle;
	std::vector<TileIndex> route = PlanModularBusRoute(bus.st, from, to, cargo, bus.kind == ModularApronBus::Kind::Shuttle);
	if (route.size() < 2) return false;
	std::pair<int, int> nudge(0, 0);
	bool fresh = bus.x == 0 && bus.y == 0;
	if (fresh) {
		/* Out of the terminal door, from inside the building. */
		DiagDirection d = ModularBusTerminalSide(route[0], bus.st, cargo);
		if (d != DiagDirection::Invalid) nudge = {TileIndexDiffCByDiagDir(d).x * 20, TileIndexDiffCByDiagDir(d).y * 20};
	}
	bus.path = ModularBusLanePath(bus.st, route, nudge);
	if (fresh) {
		bus.x = bus.path[0].first;
		bus.y = bus.path[0].second;
	} else {
		bus.path[0] = {bus.x, bus.y}; // Carry on from where it is.
	}
	if (into_terminal) {
		/* In at the terminal door rather than pulling in at the edge, right inside so the carts follow it in. */
		DiagDirection d = ModularBusTerminalSide(route.back(), bus.st, cargo);
		if (d != DiagDirection::Invalid) {
			int cx = TileX(route.back()) * TILE_SIZE + TILE_SIZE / 2, cy = TileY(route.back()) * TILE_SIZE + TILE_SIZE / 2;
			bus.path.back() = {(cx + TileIndexDiffCByDiagDir(d).x * 4) * 256, (cy + TileIndexDiffCByDiagDir(d).y * 4) * 256};
			bus.path.push_back({(cx + TileIndexDiffCByDiagDir(d).x * 23) * 256, (cy + TileIndexDiffCByDiagDir(d).y * 23) * 256});
		}
	}
	bus.next = 1;
	return true;
}

/** A point beside a parked aircraft: \a along pixels towards its nose, \a right to the side facing the viewer, * 256. */
static std::pair<int, int> ModularPlanePoint(const Aircraft *a, int along, int right)
{
	static const int8_t head[8][2] = {{-1, -1}, {-1, 0}, {-1, 1}, {0, 1}, {1, 1}, {1, 0}, {1, -1}, {0, -1}}; // N, NE, ... NW
	int hx = head[to_underlying(a->direction)][0], hy = head[to_underlying(a->direction)][1];
	if (hx != 0 && hy != 0) { hx = 0; } // Parked aircraft face along an axis; if not, near enough.
	int rx = hy, ry = -hx;
	if (rx + ry < 0) { rx = -rx; ry = -ry; } // The side facing the viewer.
	return {(a->x_pos + hx * along + rx * right) * 256, (a->y_pos + hy * along + ry * right) * 256};
}

/**
 * Send a baggage train to (or away from) a parked aircraft. It comes out alongside the aircraft on the side facing
 * the viewer and parks by the hold; afterwards it turns round behind the tail and goes back in on the other side.
 * It stays on the stand all the time.
 * @param bus The train.
 * @param a The aircraft.
 * @param out Going to the aircraft (else leaving it for the door).
 * @return false if there is no way.
 */
static bool RouteModularTrain(ModularApronBus &bus, const Aircraft *a, bool out)
{
	TileIndex stand = bus.stand;
	bool cargo = bus.kind == ModularApronBus::Kind::Cargo;
	DiagDirection door = ModularBusTerminalSide(stand, bus.st, cargo);
	if (door != DiagDirection::Invalid && bus.stop == stand) {
		/* A gate at the building: straight out of the bag room beside the aircraft and back. */
		int cx = TileX(stand) * TILE_SIZE + TILE_SIZE / 2, cy = TileY(stand) * TILE_SIZE + TILE_SIZE / 2;
		int fx = TileIndexDiffCByDiagDir(door).x, fy = TileIndexDiffCByDiagDir(door).y; // Towards the building.
		/* Out on the side facing the viewer, so the train isn't hidden behind the aircraft. */
		int rx = fy, ry = -fx;
		if (rx + ry < 0) { rx = -rx; ry = -ry; }
		auto at = [&](int along, int right) { return std::pair<int, int>((cx + fx * along + rx * right) * 256, (cy + fy * along + ry * right) * 256); };
		bus.path.clear();
		if (out) {
			bus.path = {at(22, 6), at(7, 6), at(-6, 6)};
			bus.x = bus.path[0].first; bus.y = bus.path[0].second;
			bus.trail.clear();
		} else {
			bus.path = {{bus.x, bus.y}, at(-8, 4), at(-8, -4), at(-6, -6), at(7, -6), at(23, -6)};
		}
		bus.next = 1;
		return true;
	}
	/* A remote stand: across the apron from the nearest door, like the buses, and round to the hold. */
	if (out) {
		if (!RouteModularBus(bus, bus.stop, stand)) return false;
		bus.path.pop_back(); // Not the pull-in at the edge: to the aircraft's hold instead.
		for (auto p : {ModularPlanePoint(a, 6, 6), ModularPlanePoint(a, -6, 6)}) bus.path.push_back(p);
		return true;
	}
	return RouteModularBus(bus, TileVirtXY(bus.x / 256, bus.y / 256), bus.stop, true);
}

/** The point \a back pixels behind the tug along its trail (* 256). */
static std::pair<int, int> ModularTrailPoint(const ModularApronBus &b, int back)
{
	std::pair<int, int> prev(b.x, b.y);
	int left = std::max(0, back) * 256;
	for (const auto &p : b.trail) {
		int d = std::abs(p.first - prev.first) + std::abs(p.second - prev.second);
		if (d >= left) {
			return {prev.first + static_cast<int>(static_cast<int64_t>(p.first - prev.first) * left / std::max(1, d)),
				prev.second + static_cast<int>(static_cast<int64_t>(p.second - prev.second) * left / std::max(1, d))};
		}
		left -= d;
		prev = p;
	}
	return prev; // Not that much trail yet: where the tug started, inside the building.
}

static std::pair<std::pair<int, int>, Direction> ModularTrainCart(const ModularApronBus &b, int back)
{
	std::pair<int, int> pos = ModularTrailPoint(b, back);
	std::pair<int, int> fore = ModularTrailPoint(b, back - 2), aft = ModularTrailPoint(b, back + 2);
	return {pos, ModularBusDirection(fore.first - aft.first, fore.second - aft.second, b.dir)};
}

/** Move one bus a tick. @return true when it reached the end of its path. */
static bool MoveModularApronBus(ModularApronBus &bus)
{
	if (bus.next >= bus.path.size()) { bus.speed = 0; return true; }
	/* Distance left to the end of the path, to brake in time for the stop. */
	int64_t left = std::abs(static_cast<int64_t>(bus.path[bus.next].first) - bus.x) + std::abs(static_cast<int64_t>(bus.path[bus.next].second) - bus.y);
	for (size_t i = bus.next + 1; i < bus.path.size(); i++) {
		left += std::abs(static_cast<int64_t>(bus.path[i].first) - bus.path[i - 1].first) + std::abs(static_cast<int64_t>(bus.path[i].second) - bus.path[i - 1].second);
	}
	constexpr int ACCEL = 8, BRAKE = 12;
	int target = bus.kind == ModularApronBus::Kind::Bus ? 320 : 224; // 1.25 px/tick at most; tugs a bit less.
	/* Brake to stop at the end: v^2 = 2 a d. */
	int stop_speed = static_cast<int>(std::sqrt(2.0 * BRAKE * static_cast<double>(left)));
	target = std::min(target, std::max(24, stop_speed));
	/* Slow down for corners: a sharp change of heading at the next point. */
	if (bus.next + 1 < bus.path.size() && bus.next > 0) {
		int ax = bus.path[bus.next].first - bus.path[bus.next - 1].first, ay = bus.path[bus.next].second - bus.path[bus.next - 1].second;
		int bx = bus.path[bus.next + 1].first - bus.path[bus.next].first, by = bus.path[bus.next + 1].second - bus.path[bus.next].second;
		if (static_cast<int64_t>(ax) * bx + static_cast<int64_t>(ay) * by <= 0) {
			int64_t d = std::abs(static_cast<int64_t>(bus.path[bus.next].first) - bus.x) + std::abs(static_cast<int64_t>(bus.path[bus.next].second) - bus.y);
			target = std::min(target, std::max(160, static_cast<int>(std::sqrt(2.0 * BRAKE * static_cast<double>(d))) + 160));
		}
	}
	/* Keep behind another bus ahead in the same lane. */
	int hx = 0, hy = 0;
	{
		int dx = bus.path[bus.next].first - bus.x, dy = bus.path[bus.next].second - bus.y;
		hx = dx > 0 ? 1 : dx < 0 ? -1 : 0; hy = dy > 0 ? 1 : dy < 0 ? -1 : 0;
	}
	int gap = bus.kind == ModularApronBus::Kind::Bus ? 13 : 7;
	auto keep_behind = [&](int px, int py) {
		int ox = (px - bus.x) / 256, oy = (py - bus.y) / 256;
		int ahead = ox * hx + oy * hy;
		int across = std::abs(ox * hy - oy * hx);
		if (ahead > 0 && ahead < gap && across < 2) target = 0;
	};
	for (const ModularApronBus &o : _modular_apron_buses) {
		if (&o == &bus || o.st != bus.st) continue;
		if (std::abs(o.x - bus.x) > 40 * 256 || std::abs(o.y - bus.y) > 40 * 256) continue;
		keep_behind(o.x, o.y);
		if (o.kind != ModularApronBus::Kind::Bus) {
			for (int k = 1; k <= o.carts; k++) {
				auto p = ModularTrailPoint(o, k * MODULAR_TRAIN_SPACING);
				keep_behind(p.first, p.second);
			}
		}
	}
	if (bus.speed < target) bus.speed = std::min(target, bus.speed + ACCEL);
	else bus.speed = std::max(target, bus.speed - BRAKE);
	int ox = bus.x, oy = bus.y;
	/* Where the carts are before the step: they have to be redrawn there too, or they leave smears behind. */
	std::array<std::pair<int, int>, 8> old_carts{};
	for (int k = 1; k <= bus.carts && k <= 8; k++) old_carts[k - 1] = ModularTrailPoint(bus, k * MODULAR_TRAIN_SPACING);
	int step = bus.speed;
	while (step > 0 && bus.next < bus.path.size()) {
		int gx = bus.path[bus.next].first, gy = bus.path[bus.next].second;
		int dx = gx - bus.x, dy = gy - bus.y;
		int dist = std::abs(dx) + std::abs(dy);
		/* Face along the piece of lane it is on, so it only turns where the lane does. */
		bus.dir = ModularBusDirection(gx - bus.path[bus.next - 1].first, gy - bus.path[bus.next - 1].second, bus.dir);
		if (dist <= step) {
			bus.x = gx; bus.y = gy; step -= dist; bus.next++;
		} else {
			bus.x += static_cast<int>(static_cast<int64_t>(dx) * step / dist);
			bus.y += static_cast<int>(static_cast<int64_t>(dy) * step / dist);
			step = 0;
		}
	}
	if (bus.kind != ModularApronBus::Kind::Bus && (bus.x != ox || bus.y != oy)) {
		/* Lay trail for the carts: a point about every pixel. */
		if (bus.trail.empty()) bus.trail.push_front({ox, oy});
		while (std::abs(bus.x - bus.trail.front().first) + std::abs(bus.y - bus.trail.front().second) >= 256) {
			auto f = bus.trail.front();
			int dx = bus.x - f.first, dy = bus.y - f.second;
			int d = std::abs(dx) + std::abs(dy);
			bus.trail.push_front({f.first + static_cast<int>(static_cast<int64_t>(dx) * 256 / d), f.second + static_cast<int>(static_cast<int64_t>(dy) * 256 / d)});
		}
		while (bus.trail.size() > 40) bus.trail.pop_back();
	}
	if (bus.x != ox || bus.y != oy) {
		auto dirty = [](int x, int y) {
			Point pt = RemapCoords(x / 256, y / 256, GetSlopePixelZ(x / 256, y / 256));
			MarkAllViewportsDirty(pt.x - 40, pt.y - 32, pt.x + 40, pt.y + 24);
		};
		dirty(ox, oy);
		dirty(bus.x, bus.y);
		if (bus.kind != ModularApronBus::Kind::Bus) {
			for (int k = 1; k <= bus.carts && k <= 8; k++) {
				dirty(old_carts[k - 1].first, old_carts[k - 1].second);
				auto p = ModularTrailPoint(bus, k * MODULAR_TRAIN_SPACING);
				dirty(p.first, p.second);
			}
		}
	}
	return bus.next >= bus.path.size() && bus.speed <= 24;
}

/**
 * Run the apron buses and baggage trains of one airport: send buses to aircraft at remote stands and a baggage
 * (or cargo) train to every parked aircraft, once to unload and again to load; move them; take them back in at the
 * terminal (or cargo building) when done. Once per airport per tick.
 * @param st The airport.
 */
static void UpdateModularApronBuses(Station *st)
{
	static std::map<uint32_t, uint64_t> checked;
	uint64_t &last = checked[st->index.base()];
	if (last == TimerGameTick::counter) return;
	last = TimerGameTick::counter;

	auto dirty_at = [](const ModularApronBus &bus) {
		auto one = [](int x, int y) {
			Point pt = RemapCoords(x / 256, y / 256, GetSlopePixelZ(x / 256, y / 256));
			MarkAllViewportsDirty(pt.x - 48, pt.y - 32, pt.x + 48, pt.y + 24);
		};
		one(bus.x, bus.y);
		if (bus.kind != ModularApronBus::Kind::Bus) {
			for (int k = 1; k <= bus.carts; k++) {
				auto p = ModularTrailPoint(bus, k * MODULAR_TRAIN_SPACING);
				one(p.first, p.second);
			}
		}
	};
	using Kind = ModularApronBus::Kind;
	auto key = [](TileIndex t, Kind k) { return (static_cast<uint64_t>(t.base()) << 2) | to_underlying(k); };

	/* Every few ticks: which stands want a bus or a train now? */
	if (TimerGameTick::counter % 8 == st->index.base() % 8) {
		struct Want { bool now; const Aircraft *a; };
		std::map<uint64_t, Want> want; // (stand, kind) -> wanted, and the aircraft there
		for (const Aircraft *a : Aircraft::Iterate()) {
			if (!a->IsNormalAircraft() || a->modular_phase != to_underlying(ModularPhase::AtGate)) continue;
			TileIndex t = TileVirtXY(a->x_pos, a->y_pos);
			if (!st->airport.Contains(t) || !IsModularAirportTileOf(t, st->index) || GetAirportPiece(t) != AirportPiece::Gate) continue;
			int p = GetModularServiceProgress(a);
			bool cargo = GetGateType(t) == GateType::Cargo;
			if (!cargo && GetModularStandKind(t) == ModularStandKind::Remote) {
				/* Passengers off after it parks, and on again before it leaves. */
				want[key(t, Kind::Bus)] = {(p >= 0 && p < 110) || (p > 150 && p < 246), a};
			}
			if (cargo && p >= 8 && p <= 238 && (TimerGameTick::counter + t.base() * 37) % MODULAR_LOADER_STEP_TICKS < 8) {
				MarkTileDirtyByTile(t); // The main-deck loader moves its lift (drawn with the stand).
			}
			/* Bags (or freight) off, and later on. */
			bool bags = cargo ? ((p >= 6 && p < 120) || (p > 132 && p < 236)) : ((p >= 6 && p < 100) || (p > 140 && p < 236));
			want[key(t, cargo ? Kind::Cargo : Kind::Baggage)] = {bags, a};
		}
		for (auto it = _modular_apron_buses.begin(); it != _modular_apron_buses.end(); ) {
			ModularApronBus &bus = *it;
			if (bus.st != st->index) { ++it; continue; }
			if (!ModularBusCanDrive(bus.stop, st->index) || !ModularBusCanDrive(bus.stand, st->index)) { dirty_at(bus); it = _modular_apron_buses.erase(it); continue; } // The airport changed.
			if (bus.kind == Kind::Shuttle) { ++it; continue; } // On its way from one warehouse door to another.
			auto w = want.find(key(bus.stand, bus.kind));
			bool wanted = w != want.end() && w->second.now;
			const Aircraft *plane = w != want.end() ? w->second.a : nullptr;
			if (w != want.end()) want.erase(w); // This stand has its bus or train.
			if (!wanted && bus.state != ModularApronBus::State::Back) {
				bool ok = bus.kind == Kind::Bus ? RouteModularBus(bus, TileVirtXY(bus.x / 256, bus.y / 256), bus.stop, true) : RouteModularTrain(bus, plane, false);
				if (!ok) { dirty_at(bus); it = _modular_apron_buses.erase(it); continue; }
				if (bus.kind == Kind::Cargo) bus.loaded = !bus.loaded; // What came off goes in; what went on leaves empty dollies.
				bus.state = ModularApronBus::State::Back;
			} else if (wanted && bus.state == ModularApronBus::State::Back && bus.kind == Kind::Bus) {
				if (RouteModularBus(bus, TileVirtXY(bus.x / 256, bus.y / 256), bus.stand)) bus.state = ModularApronBus::State::Out;
			}
			++it;
		}
		static std::map<uint64_t, uint64_t> no_way; // (stand, kind) -> don't look for a way again before this tick
		for (const auto &[k, w] : want) {
			if (!w.now) continue;
			if (auto nw = no_way.find(k); nw != no_way.end()) {
				if (TimerGameTick::counter < nw->second) continue;
				no_way.erase(nw);
			}
			TileIndex stand{static_cast<uint32_t>(k >> 2)};
			Kind kind = static_cast<Kind>(k & 3);
			ModularApronBus bus;
			bus.kind = kind;
			bus.st = st->index;
			bus.stand = stand;
			bus.seed = static_cast<uint8_t>(stand.base() * 31 + TimerGameTick::counter / 8);
			if (kind == Kind::Cargo) {
				/* Empty dollies come to unload; loaded ones come to load. */
				bus.loaded = GetModularServiceProgress(w.a) > 128;
				bus.carts = ModularBusTerminalSide(stand, st->index, true) != DiagDirection::Invalid ? 2 : 4; // At a building the main-deck loader takes the rest of the side.
			}
			if (kind != Kind::Bus && ModularBusTerminalSide(stand, st->index, kind == Kind::Cargo) != DiagDirection::Invalid) {
				bus.stop = stand; // Straight out of the building beside the aircraft.
			} else {
				/* The nearest door, airside. */
				std::vector<TileIndex> way = PlanModularBusRoute(st->index, stand, INVALID_TILE, kind == Kind::Cargo);
				if (way.size() < 2) { no_way[k] = TimerGameTick::counter + 2000; continue; } // No way to a door: nothing comes (look again later).
				bus.stop = way.back();
			}
			bool ok = kind == Kind::Bus ? RouteModularBus(bus, bus.stop, stand) : RouteModularTrain(bus, w.a, true);
			if (!ok) { no_way[k] = TimerGameTick::counter + 2000; continue; }
			_modular_apron_buses.push_back(std::move(bus));
		}
	}

	/* Cargo shuttles: dollies of containers and pallets moving between warehouse doors along empty cargo stands, so
	 * a cargo apron has some life between flights. About one for every ten warehouse doors, three at most, and
	 * only one to a row of stands. */
	if (TimerGameTick::counter % 32 == st->index.base() % 32) {
		static std::map<uint32_t, std::pair<uint64_t, std::vector<TileIndex>>> doors_cache; // station -> (when, cargo doors)
		auto &[when, doors] = doors_cache[st->index.base()];
		if (when == 0 || TimerGameTick::counter - when > 512) {
			when = std::max<uint64_t>(1, TimerGameTick::counter);
			doors.clear();
			for (TileIndex t : st->airport) {
				if (IsModularAirportTileOf(t, st->index) && GetAirportPiece(t) == AirportPiece::Gate && GetGateType(t) == GateType::Cargo &&
						ModularBusTerminalSide(t, st->index, true) != DiagDirection::Invalid) {
					doors.push_back(t);
				}
			}
		}
		int have = 0;
		for (const auto &b : _modular_apron_buses) if (b.st == st->index && b.kind == Kind::Shuttle) have++;
		int max = std::min<int>(3, (static_cast<int>(doors.size()) + 5) / 10);
		if (have < max && doors.size() >= 2 && InteractiveRandomRange(3) == 0) {
			TileIndex a = doors[InteractiveRandomRange(static_cast<uint32_t>(doors.size()))];
			/* One shuttle to a row of stands at a time: several nose to tail look like a wall of dollies. */
			bool row_busy = false;
			for (const auto &o : _modular_apron_buses) {
				if (o.st == st->index && o.kind == Kind::Shuttle && (TileX(o.stop) == TileX(a) || TileY(o.stop) == TileY(a))) row_busy = true;
			}
			if (row_busy) a = INVALID_TILE;
			std::vector<TileIndex> near;
			for (TileIndex t : doors) {
				if (a == INVALID_TILE) break;
				uint dist = DistanceManhattan(a, t);
				if (dist >= 3 && dist <= 14 && (TileX(a) == TileX(t) || TileY(a) == TileY(t))) near.push_back(t); // Along the same row of stands.
			}
			TileIndex b = near.empty() ? a : near[InteractiveRandomRange(static_cast<uint32_t>(near.size()))];
			if (a != INVALID_TILE && b != a && ModularShuttleCanDrive(a, st->index) && ModularShuttleCanDrive(b, st->index)) {
				ModularApronBus bus;
				bus.kind = Kind::Shuttle;
				bus.st = st->index;
				bus.stop = a;
				bus.stand = b;
				bus.carts = 4 + InteractiveRandomRange(2);
				bus.seed = static_cast<uint8_t>(InteractiveRandom());
				bus.loaded = InteractiveRandomRange(5) != 0;
				bus.state = ModularApronBus::State::Back; // Into the building at the far door, and gone.
				bool routed = RouteModularBus(bus, a, b, true);
				if (routed) _modular_apron_buses.push_back(std::move(bus));
			}
		}
	}

	/* Move them. */
	for (auto it = _modular_apron_buses.begin(); it != _modular_apron_buses.end(); ) {
		ModularApronBus &bus = *it;
		if (bus.st != st->index) { ++it; continue; }
		bool arrived = MoveModularApronBus(bus);
		if (arrived && bus.state == ModularApronBus::State::Out) bus.state = ModularApronBus::State::Parked;
		if (arrived && bus.state == ModularApronBus::State::Back) {
			/* Back in through the door. */
			dirty_at(bus);
			it = _modular_apron_buses.erase(it);
			continue;
		}
		++it;
	}
}

void GetModularFireTrucks(std::vector<ModularFireTruckView> &out)
{
	for (const ModularFireTruck &t : _modular_fire_trucks) out.push_back({t.x, t.y, t.along_x, t.positive});
}

/**
 * Find the fire station of a player-built airport, and the taxiway in front of it.
 * @param st The airport.
 * @return The taxiway tile the trucks leave from, or INVALID_TILE without a fire station.
 */
static TileIndex FindModularFireStationExit(const Station *st)
{
	for (TileIndex t : st->airport) {
		if (!IsModularAirportTileOf(t, st->index) || GetAirportPiece(t) != AirportPiece::Terminal) continue;
		if (GetTerminalStyle(t) != TerminalStyle::Landmark || GetAirportLandmark(t) != AirportLandmark::FireStation) continue;
		for (DiagDirection d : EnumRange(DiagDirection::End)) {
			TileIndex n = TileAddByDiagDir(t, d);
			if (IsModularAirportTileOf(n, st->index) && GetAirportPiece(n) == AirportPiece::Taxiway) return n;
		}
	}
	return INVALID_TILE;
}

/**
 * Send a fire truck along a new route.
 * @param truck The truck.
 * @param st The airport.
 * @param goal Where to drive to.
 */
static void RouteModularFireTruck(ModularFireTruck &truck, const Station *st, TileIndex goal)
{
	TileIndex here = TileVirtXY(truck.x, truck.y);
	truck.route = (here == goal) ? std::vector<TileIndex>{} : PlanModularRoute(st, here, goal);
	truck.next = 0;
}

/**
 * Plan a new route for a fire truck that is already moving, without turning back: it first finishes the step
 * to the tile it is driving to.
 * @param truck The truck.
 * @param st The airport.
 * @param goal Where to drive to.
 */
static void ReplanModularFireTruck(ModularFireTruck &truck, const Station *st, TileIndex goal)
{
	if (truck.next >= truck.route.size()) {
		RouteModularFireTruck(truck, st, goal);
		return;
	}
	TileIndex step = truck.route[truck.next];
	std::vector<TileIndex> route{step};
	if (step != goal) {
		std::vector<TileIndex> rest = PlanModularRoute(st, step, goal);
		route.insert(route.end(), rest.begin(), rest.end());
	}
	truck.route = std::move(route);
	truck.next = 0;
}

/**
 * Move a fire truck one tick along its route, a pixel at a time so it turns corners without losing pace.
 * @param truck The truck.
 * @param speed Pixels per tick.
 * @param stop_short Stop at a tile centre while this many tiles or fewer of the route are left (to keep back).
 * @return \c true when it has reached the end of its route.
 */
static bool MoveModularFireTruck(ModularFireTruck &truck, int speed, size_t stop_short = 0, int keep_back = -1)
{
	int ox = truck.x, oy = truck.y;
	if (keep_back >= 0 && truck.next < truck.route.size()) {
		/* Following: keep about keep_back pixels behind the end of the route (the aircraft), easing off as the gap
		 * closes and catching up when it opens, so the trucks roll along instead of stopping at every tile. */
		TileIndex g = truck.route[truck.next];
		const int ts = static_cast<int>(TILE_SIZE);
		int gap = std::abs(truck.x - (static_cast<int>(TileX(g)) * ts + ts / 2)) +
				std::abs(truck.y - (static_cast<int>(TileY(g)) * ts + ts / 2)) +
				static_cast<int>(truck.route.size() - truck.next - 1) * ts;
		int spare = gap - keep_back;
		speed = spare <= 0 ? 0 : (spare > ts ? 2 : 1);
		stop_short = 0;
	}
	for (int step = 0; step < speed; step++) {
		if (truck.next >= truck.route.size()) break;
		bool centred = truck.x % TILE_SIZE == TILE_SIZE / 2 && truck.y % TILE_SIZE == TILE_SIZE / 2;
		if (centred && truck.route.size() - truck.next <= stop_short) break;
		TileIndex goal = truck.route[truck.next];
		int gx = TileX(goal) * TILE_SIZE + TILE_SIZE / 2;
		int gy = TileY(goal) * TILE_SIZE + TILE_SIZE / 2;
		if (truck.x != gx) {
			int d = truck.x < gx ? 1 : -1;
			truck.x += d;
			truck.along_x = true;
			truck.positive = d > 0;
		} else if (truck.y != gy) {
			int d = truck.y < gy ? 1 : -1;
			truck.y += d;
			truck.along_x = false;
			truck.positive = d > 0;
		}
		if (truck.x == gx && truck.y == gy) truck.next++;
	}
	if (truck.x != ox || truck.y != oy) {
		/* Redraw the screen around the truck, before and after the step, not just its tile: the sprite reaches
		 * over the neighbouring tiles, and redrawing only part of it made the trucks look jerky. */
		auto dirty = [](int x, int y) {
			Point pt = RemapCoords(x, y, GetSlopePixelZ(x, y));
			MarkAllViewportsDirty(pt.x - 48, pt.y - 48, pt.x + 48, pt.y + 32);
		};
		dirty(ox, oy);
		dirty(truck.x, truck.y);
	}
	return truck.next >= truck.route.size();
}

/**
 * Emergencies at a player-built airport with a fire station: now and then an arriving aircraft declares
 * one; it lands first and two fire trucks drive out to meet it at the runway exit, follow it to its gate,
 * wait a while and go home. Runs every tick; once per airport per tick.
 * @param st The airport.
 */
static void UpdateModularEmergencies(Station *st)
{
	static std::map<uint32_t, uint64_t> checked;
	uint64_t &last = checked[st->index.base()];
	if (last == TimerGameTick::counter) return;
	last = TimerGameTick::counter;

	/* Move the trucks of this airport. */
	for (auto it = _modular_fire_trucks.begin(); it != _modular_fire_trucks.end(); ) {
		ModularFireTruck &truck = *it;
		if (truck.st != st->index) {
			++it;
			continue;
		}
		const Aircraft *a = Aircraft::GetIfValid(truck.follow);
		bool plane_ok = a != nullptr && a->IsNormalAircraft() && a->targetairport == st->index && a->modular_emergency;
		/* Out and home at a brisk pace; behind the aircraft at a taxiing pace, a tile or two back, so the
		 * trucks roll along with it instead of dashing and stopping. */
		bool following = truck.state == ModularFireTruck::State::Following && plane_ok;
		if (following) {
			TileIndex at = TileVirtXY(a->x_pos, a->y_pos);
			if (at != truck.chased) {
				truck.chased = at;
				ReplanModularFireTruck(truck, st, at);
			}
		}
		bool arrived = following ? MoveModularFireTruck(truck, 1, 0, (2 + truck.slot) * static_cast<int>(TILE_SIZE)) : MoveModularFireTruck(truck, MODULAR_FIRE_TRUCK_SPEED);
		switch (truck.state) {
			case ModularFireTruck::State::Out:
				if (arrived) truck.state = ModularFireTruck::State::Waiting;
				if (!plane_ok) {
					truck.state = ModularFireTruck::State::Return;
					ReplanModularFireTruck(truck, st, truck.home);
				}
				break;
			case ModularFireTruck::State::Waiting:
				if (!plane_ok) {
					truck.state = ModularFireTruck::State::Return;
					ReplanModularFireTruck(truck, st, truck.home);
				} else if (a->modular_phase == to_underlying(ModularPhase::TaxiIn) || a->modular_phase == to_underlying(ModularPhase::AtGate)) {
					truck.state = ModularFireTruck::State::Following;
				}
				break;
			case ModularFireTruck::State::Following: {
				if (!plane_ok) {
					truck.state = ModularFireTruck::State::Return;
					ReplanModularFireTruck(truck, st, truck.home);
					break;
				}
				if (a->modular_phase == to_underlying(ModularPhase::AtGate)) {
					if (truck.since == 0) truck.since = TimerGameTick::counter;
					/* Stand by at the gate for a day, then the all-clear. */
					if (TimerGameTick::counter - truck.since > Ticks::DAY_TICKS) {
						const_cast<Aircraft *>(a)->modular_emergency = false;
						truck.state = ModularFireTruck::State::Return;
						ReplanModularFireTruck(truck, st, truck.home);
					}
					break;
				}
				break; // Moved above, a tile or two behind the aircraft.
			}
			case ModularFireTruck::State::Return:
				if (arrived) {
					/* Back in the station: wipe the whole sprite off the screen, not just its tile, or a
					 * red bit of it stayed behind. */
					Point pt = RemapCoords(truck.x, truck.y, GetSlopePixelZ(truck.x, truck.y));
					MarkAllViewportsDirty(pt.x - 48, pt.y - 48, pt.x + 48, pt.y + 32);
					it = _modular_fire_trucks.erase(it);
					continue;
				}
				break;
		}
		++it;
	}

	/* Once a day, maybe an emergency. */
	if ((TimerGameTick::counter + st->index.base()) % Ticks::DAY_TICKS != 0) return;
	for (const ModularFireTruck &truck : _modular_fire_trucks) {
		if (truck.st == st->index) return; // One at a time.
	}
	if (!Chance16(1, MODULAR_EMERGENCY_DAYS)) return;
	TileIndex home = FindModularFireStationExit(st);
	if (home == INVALID_TILE) return;
	std::vector<Aircraft *> candidates;
	for (Aircraft *a : Aircraft::Iterate()) {
		if (a->IsNormalAircraft() && a->targetairport == st->index && a->modular_phase == to_underlying(ModularPhase::Approach) && IsValidTile(a->modular_runway)) candidates.push_back(a);
	}
	if (candidates.empty()) return;
	Aircraft *v = candidates[RandomRange(static_cast<uint32_t>(candidates.size()))];
	std::optional<ModularRunway> rwy = FindModularRunwayAt(v->modular_runway, DiagDirToAxis(v->modular_runway_dir));
	if (!rwy.has_value()) return;
	TileIndex exit = ChooseModularRunwayExit(v, st, *rwy);
	TileIndex meet = INVALID_TILE;
	for (DiagDirection d : EnumRange(DiagDirection::End)) {
		TileIndex n = TileAddByDiagDir(exit, d);
		if (IsValidTile(n) && IsModularAirportTileOf(n, st->index) && GetAirportPiece(n) == AirportPiece::Taxiway) {
			meet = n;
			break;
		}
	}
	if (meet == INVALID_TILE) return;

	v->modular_emergency = true;
	Debug(Facility::Misc, Severity::Debug1, "[modapt] t {} aircraft {} declares an emergency at station {}", TimerGameTick::counter, v->unitnumber, st->index);
	TileIndex centre = st->airport.GetCentreTile();
	Point pt = RemapCoords(TileX(centre) * TILE_SIZE + TILE_SIZE / 2, TileY(centre) * TILE_SIZE + TILE_SIZE / 2, GetTileMaxPixelZ(centre));
	AddTextEffect(GetEncodedString(STR_AIRPORT_EMERGENCY, v->index), pt.x, pt.y, Ticks::DAY_TICKS * 4, TextEffectMode::Rising);
	for (uint8_t slot = 0; slot < 2; slot++) {
		ModularFireTruck truck;
		truck.st = st->index;
		truck.home = home;
		truck.follow = v->index;
		truck.slot = slot;
		truck.x = TileX(home) * TILE_SIZE + TILE_SIZE / 2;
		truck.y = TileY(home) * TILE_SIZE + TILE_SIZE / 2;
		RouteModularFireTruck(truck, st, meet);
		/* The second truck waits a tile short of the first. */
		if (slot == 1 && !truck.route.empty()) truck.route.pop_back();
		_modular_fire_trucks.push_back(std::move(truck));
	}
}

/** Ticks an aircraft stands on a de-icing pad while the trucks spray it. */
static constexpr uint16_t MODULAR_DEICE_TICKS = Ticks::DAY_TICKS;

/**
 * Is it de-icing weather at this airport: winter in a sub-arctic game?
 * @return \c true from November to March in sub-arctic climates.
 */
static bool IsModularDeicingSeason()
{
	if (_settings_game.game_creation.landscape != LandscapeType::Arctic) return false;
	TimerGameCalendar::YearMonthDay ymd = TimerGameCalendar::ConvertDateToYMD(TimerGameCalendar::date);
	return ymd.month >= 10 || ymd.month <= 2; // Months count from 0.
}

/**
 * Choose a free de-icing pad for a departing aircraft: the one with the shortest taxi route.
 * @param v The aircraft.
 * @param st The airport.
 * @return The pad, or INVALID_TILE if there is none it can reach.
 */
/**
 * Choose a free holding ramp for a departure to wait on.
 * @param v The departure.
 * @param st The airport.
 * @return The nearest free holding ramp, or \c INVALID_TILE.
 */
/**
 * Is this holding ramp next to a hangar, a waiting area for aircraft going in?
 * @param st The airport.
 * @param t The holding ramp.
 * @return \c true if a hangar of the airport is within MODULAR_SERVICE_PAD_RANGE tiles.
 */
static bool IsModularServicePad(const Station *st, TileIndex t)
{
	for (TileIndex h : st->airport.modular_hangars) {
		if (DistanceManhattan(t, h) <= MODULAR_SERVICE_PAD_RANGE) return true;
	}
	return false;
}

static TileIndex ChooseModularHoldingPad(const Aircraft *v, const Station *st)
{
	TileIndex here = TileVirtXY(v->x_pos, v->y_pos);
	bool has_other_pads = false;
	for (TileIndex t : st->airport) {
		if (IsModularAirportTileOf(t, st->index) && IsHoldingPad(t) && !IsModularServicePad(st, t)) {
			has_other_pads = true;
			break;
		}
	}
	TileIndex best = INVALID_TILE;
	uint best_dist = UINT_MAX;
	for (TileIndex t : st->airport) {
		if (!IsModularAirportTileOf(t, st->index) || !IsHoldingPad(t)) continue;
		bool taken = false;
		for (const Aircraft *a : Aircraft::Iterate()) {
			if (a != v && a->IsNormalAircraft() && a->modular_hold_pad == t && a->modular_hold_state != 0) {
				taken = true;
				break;
			}
		}
		if (taken || IsModularTileTaken(st, t, v)) continue;
		/* Leave the ramps next to the hangars for aircraft waiting to go in, if the airport has others. */
		if (has_other_pads && IsModularServicePad(st, t)) continue;
		/* Only ramps on our side of the runways: crossing a runway to wait, and back again later, only adds traffic. */
		std::vector<TileIndex> route = PlanModularRoute(st, here, t);
		if (route.empty() && here != t) continue;
		bool left_runway = !IsModularRunwayTile(here), crosses = false;
		for (TileIndex r : route) {
			if (!IsModularRunwayTile(r)) left_runway = true;
			else if (left_runway) crosses = true;
		}
		if (crosses) continue;
		uint d = static_cast<uint>(route.size());
		/* Only a ramp close by: a long drive out to wait, and back, kept the taxiways full of aircraft going nowhere. */
		if (d > MODULAR_HOLDING_PAD_RANGE) continue;
		if (d < best_dist) {
			best_dist = d;
			best = t;
		}
	}
	return best;
}

/**
 * A free holding ramp close to a hangar, where an aircraft waits for its turn in the hangar.
 * @param v The aircraft.
 * @param st The airport.
 * @param hangar The hangar it is going to.
 * @return The ramp, or INVALID_TILE if there is none free within a few tiles of the hangar.
 */
static TileIndex ChooseModularServicePad(const Aircraft *v, const Station *st, TileIndex hangar)
{
	TileIndex best = INVALID_TILE;
	uint best_dist = UINT_MAX - 1;
	for (TileIndex t : st->airport) {
		if (!IsModularAirportTileOf(t, st->index) || !IsHoldingPad(t)) continue;
		if (DistanceManhattan(t, hangar) > MODULAR_SERVICE_PAD_RANGE) continue;
		bool taken = false;
		for (const Aircraft *a : Aircraft::Iterate()) {
			if (a != v && a->IsNormalAircraft() && a->modular_hold_pad == t && a->modular_hold_state != 0) {
				taken = true;
				break;
			}
		}
		uint d = ModularRouteLength(st, t, hangar);
		if (taken || IsModularTileTaken(st, t, v)) continue;
		if (d < best_dist) {
			best_dist = d;
			best = t;
		}
	}
	return best;
}

/**
 * Waiting on a holding ramp: taxi there, then wait until there is room on the way to the runway.
 * @param v The departure, taxiing out.
 * @param st The airport.
 * @return \c true while holding takes over the aircraft's movement.
 */
static bool HandleModularHolding(Aircraft *v, const Station *st)
{
	switch (v->modular_hold_state) {
		case 1:
			if (!IsModularAirportTileOf(v->modular_hold_pad, st->index) || !IsHoldingPad(v->modular_hold_pad)) {
				v->modular_hold_state = 0; // Removed meanwhile.
				return false;
			}
			if (ModularTaxiTowards(v, st, v->modular_hold_pad, Direction::Invalid)) {
				v->modular_hold_state = 2;
				v->modular_hold_since = TimerGameTick::counter;
			}
			return true;
		case 2: {
			if (!IsModularRetryTick(v, 16)) return true;
			ModularTraffic &tr = GetModularTraffic(st);
			/* Wait for room in the line to the runway, but not for ever. */
			bool long_enough = TimerGameTick::counter - v->modular_hold_since > MODULAR_HOLD_MAX_DAYS * Ticks::DAY_TICKS;
			if (!long_enough && tr.taxi_out >= std::max<uint>(1, tr.departure_runways) * MODULAR_METER_PER_RUNWAY) return true;
			tr.taxi_out++;
			v->modular_hold_state = 0;
			v->modular_hold_pad = INVALID_TILE;
			v->modular_runway = INVALID_TILE;
			Debug(Facility::Misc, Severity::Debug1, "[modapt] t {} aircraft {} leaves the holding ramp", TimerGameTick::counter, v->unitnumber);
			return false;
		}
		default:
			return false;
	}
}

static TileIndex ChooseModularDeicingPad(const Aircraft *v, const Station *st)
{
	TileIndex here = TileVirtXY(v->x_pos, v->y_pos);
	TileIndex best = INVALID_TILE;
	uint best_dist = UINT_MAX;
	for (TileIndex t : st->airport) {
		if (!IsModularAirportTileOf(t, st->index) || !IsDeicingPad(t)) continue;
		bool taken = false;
		for (const Aircraft *a : Aircraft::Iterate()) {
			if (a != v && a->modular_deice_pad == t && (a->modular_deice_state == 1 || a->modular_deice_state == 2)) {
				taken = true;
				break;
			}
		}
		if (taken) continue;
		uint d = ModularRouteLength(st, here, t);
		if (d < best_dist) {
			best_dist = d;
			best = t;
		}
	}
	return best;
}

/**
 * De-icing on the way out: in winter in sub-arctic games, departing aircraft first go to a de-icing pad
 * and wait there while trucks spray them.
 * @param v The aircraft, taxiing out.
 * @param st The airport.
 * @return \c true while de-icing takes over the aircraft's movement.
 */
static bool HandleModularDeicing(Aircraft *v, const Station *st)
{
	switch (v->modular_deice_state) {
		case 0: {
			v->modular_deice_state = 3;
			if (!IsModularDeicingSeason()) return false;
			TileIndex pad = ChooseModularDeicingPad(v, st);
			if (pad == INVALID_TILE) return false;
			v->modular_deice_pad = pad;
			v->modular_deice_state = 1;
			v->modular_runway = INVALID_TILE;
			if (v->modular_path.size() > 1) {
				v->modular_path.resize(1);
				GetModularTraffic(st).tick = UINT64_MAX;
			}
			Debug(Facility::Misc, Severity::Debug1, "[modapt] t {} aircraft {} heads for de-icing pad {}x{}", TimerGameTick::counter, v->unitnumber, TileX(pad), TileY(pad));
			return true;
		}
		case 1:
			if (ModularTaxiTowards(v, st, v->modular_deice_pad, Direction::Invalid)) {
				v->modular_deice_state = 2;
				v->modular_deice_ticks = MODULAR_DEICE_TICKS;
				MarkTileDirtyByTile(v->modular_deice_pad);
			}
			return true;
		case 2:
			if (v->modular_deice_ticks > 0) {
				v->modular_deice_ticks--;
				return true;
			}
			v->modular_deice_state = 3;
			MarkTileDirtyByTile(v->modular_deice_pad);
			Debug(Facility::Misc, Severity::Debug1, "[modapt] t {} aircraft {} de-iced", TimerGameTick::counter, v->unitnumber);
			return false;
		default:
			return false;
	}
}

static void ModularAirportGoToNextPosition(Aircraft *v, Station *st)
{
	/* Passing through a hangar door: keep it drawn rolled up while the aircraft is in it, and closed after. */
	{
		TileIndex here = TileVirtXY(v->x_pos, v->y_pos);
		TileIndex door = (IsValidTile(here) && IsModularAirportTileOf(here, st->index) && GetAirportPiece(here) == AirportPiece::Hangar) ? here : INVALID_TILE;
		if (door != v->modular_door_tile) {
			if (v->modular_door_tile != INVALID_TILE) MarkTileDirtyByTile(v->modular_door_tile);
			if (door != INVALID_TILE) MarkTileDirtyByTile(door);
			v->modular_door_tile = door;
		} else if (door != INVALID_TILE && TimerGameTick::counter % 4 == 0) {
			MarkTileDirtyByTile(door);
		}
	}
	UpdateModularWind(st);
	UpdateModularWave(st);
	UpdateModularEmergencies(st);
	UpdateModularApronBuses(st);
	switch (GetModularPhase(v)) {
		case ModularPhase::None:
			if (v->state == HANGAR) {
				/* Bought or stored in one of our hangars. */
				SetModularPhase(v, ModularPhase::InHangar);
				break;
			}
			if (ChooseModularLandingRunway(v, st)) {
				v->modular_hold = 0;
				SetModularPhase(v, ModularPhase::Approach);
			} else {
				/* No usable runway: circle over the airport. */
				TileIndex centre = TileAddXY(st->airport.tile, st->airport.w / 2, st->airport.h / 2);
				int ox = (v->modular_hold != 0) ? static_cast<int>(MODULAR_HOLD_TILES * TILE_SIZE) : 0;
				AirportMovingData amd = MakeModularTarget(st, TileCentreX(centre) + ox, TileCentreY(centre), {AirportMovingDataFlag::NoSpeedClamp, AirportMovingDataFlag::SlowTurn});
				if (AircraftController(v, &amd)) v->modular_hold ^= 1;
			}
			break;

		case ModularPhase::Approach: {
			std::optional<ModularRunway> rwy = GetAircraftRunway(v);
			if (!rwy.has_value() || rwy->length < GetModularRunwayNeed(v) + 1) {
				SetModularPhase(v, ModularPhase::None);
				break;
			}
			TileIndexDiffC back = TileIndexDiffCByDiagDir(ReverseDiagDir(v->modular_runway_dir));
			int fx = TileCentreX(v->modular_runway) + back.x * static_cast<int>(MODULAR_APPROACH_TILES * TILE_SIZE);
			int fy = TileCentreY(v->modular_runway) + back.y * static_cast<int>(MODULAR_APPROACH_TILES * TILE_SIZE);
			/* Holding, but the runway has become free and it's our turn: cut the holding leg short. */
			if (v->modular_hold != 0 && IsModularRetryTick(v, 8) && GetRunwayFlowDir(st, rwy->axis) == v->modular_runway_dir &&
					IsModularRunwayClearForLanding(st, *rwy, v) && !HasModularSeniorArrival(v, st)) {
				v->modular_hold = 0;
			}
			if (v->modular_hold != 0) {
				/* Holding: fly a leg out to the side and come back to the approach fix. Each aircraft has its own
				 * slot in the holding area (left or right, nearer or further out), so they don't all stack up. */
				uint slot = v->index.base() % 8;
				DiagDirDiff turn = (slot % 2 == 0) ? DiagDirDiff::Right90 : DiagDirDiff::Left90;
				TileIndexDiffC side = TileIndexDiffCByDiagDir(ChangeDiagDir(v->modular_runway_dir, turn));
				int out = static_cast<int>((MODULAR_HOLD_TILES + 2 * (slot / 2)) * TILE_SIZE);
				int further = static_cast<int>((slot / 2) * 2 * TILE_SIZE);
				fx += side.x * out + back.x * further;
				fy += side.y * out + back.y * further;
			}
			AirportMovingData amd = MakeModularTarget(st, fx, fy, {AirportMovingDataFlag::NoSpeedClamp, AirportMovingDataFlag::SlowTurn});
			if (!AircraftController(v, &amd)) break;

			if (v->modular_hold != 0) {
				v->modular_hold = 0;
				/* The runway in use may have changed (wind, construction) while holding. */
				if (!ChooseModularLandingRunway(v, st)) SetModularPhase(v, ModularPhase::None);
				break;
			}
			/* The wind changed: fly a holding leg and line up for the runway the other way. */
			bool wrong_way = GetRunwayFlowDir(st, rwy->axis) != v->modular_runway_dir;
			if (wrong_way || !CanVehicleUseStation(v, st) || st->airport.blocks.Test(AirportBlock::AirportClosed) || !IsModularRunwayClearForLanding(st, *rwy, v) || HasModularSeniorArrival(v, st) || !HasModularParkingFor(v, st)) {
				v->modular_hold = 1;
				if (v->modular_wait < UINT16_MAX) v->modular_wait++; // Holding legs flown: first come, first served.
				break;
			}
			v->modular_wait = 0;
			SetModularPhase(v, ModularPhase::Final);
			NoteModularRunwayUser(v, st);
			v->direction = DiagDirToDir(v->modular_runway_dir);
			break;
		}

		case ModularPhase::Final: {
			/* Short final: is the runway really empty? Otherwise go around and try again. */
			if (DistanceManhattan(TileVirtXY(v->x_pos, v->y_pos), v->modular_runway) <= 2 && !IsModularRunwayEmptyForTouchdown(st, v)) {
				Debug(Facility::Misc, Severity::Debug1, "[modapt] t {} aircraft {} goes around", TimerGameTick::counter, v->unitnumber);
				SetModularPhase(v, ModularPhase::Approach);
				v->modular_hold = 1;
				v->modular_wait = 1; // It keeps its place in the landing sequence.
				break;
			}
			MarkModularApproachActive(v->modular_runway, v->modular_runway_dir);
			AirportMovingData amd = MakeModularTarget(st, TileCentreX(v->modular_runway), TileCentreY(v->modular_runway), {AirportMovingDataFlag::Land}, DiagDirToDir(v->modular_runway_dir));
			if (!AircraftController(v, &amd)) break;

			/* Touchdown. */
			std::optional<ModularRunway> rwy = GetAircraftRunway(v);
			if (!rwy.has_value()) {
				SetModularPhase(v, ModularPhase::None);
				SetAircraftPosition(v, v->x_pos, v->y_pos, GetAircraftFlightLevel(v));
				break;
			}
			SetModularPhase(v, ModularPhase::Rollout);
			v->modular_target = ChooseModularRunwayExit(v, st, *rwy);
			AircraftLandAirplane(v);
			/* Aircraft stopping at a gate here get their service there; others visit a hangar. */
			bool gate_service = st->airport.HasHangar() && v->current_order.IsType(OT_GOTO_STATION) && v->current_order.GetDestination() == st->index;
			if (!gate_service && v->NeedsAutomaticServicing()) {
				AutoRestoreBackup cur_company(_current_company, v->owner);
				Command<Commands::SendVehicleToDepot>::Do(DoCommandFlag::Execute, v->index, DepotCommandFlag::Service, {});
			}
			break;
		}

		case ModularPhase::Rollout: {
			TileIndex exit = v->modular_target;
			/* Roll out briskly, like towards a high-speed exit, and only brake to taxi speed for the last two tiles. */
			AirportMovingDataFlags flags{AirportMovingDataFlag::Brake};
			if (DistanceManhattan(TileVirtXY(v->x_pos, v->y_pos), exit) > 2) flags.Set(AirportMovingDataFlag::Rollout);
			AirportMovingData amd = MakeModularTarget(st, TileCentreX(exit), TileCentreY(exit), flags, DiagDirToDir(v->modular_runway_dir));
			if (!AircraftController(v, &amd)) break;
			ChooseModularGroundTask(v, st);
			break;
		}

		case ModularPhase::TaxiIn: {
			if (WantsModularHangar(v, st) && v->modular_path.empty()) {
				ChooseModularGroundTask(v, st);
				break;
			}
			if (v->modular_target == INVALID_TILE || !IsModularAirportTileOf(v->modular_target, st->index) || GetAirportPiece(v->modular_target) != AirportPiece::Gate) {
				if (!v->modular_path.empty()) {
					/* Finish the step we reserved (getting off the runway). */
					TileIndex next = v->modular_path.front();
					AirportMovingData amd = MakeModularTarget(st, TileCentreX(next), TileCentreY(next), {});
					if (AircraftController(v, &amd)) v->modular_path.erase(v->modular_path.begin());
					break;
				}
				/* Not loading here after all? Then leave again. */
				if (!v->current_order.IsType(OT_GOTO_STATION) || v->current_order.GetDestination() != st->index) {
					v->modular_hold_state = 0;
					v->modular_hold_pad = INVALID_TILE;
					ChooseModularGroundTask(v, st);
					break;
				}
				/* Waiting for a gate on a holding ramp, out of everyone's way. */
				if (v->modular_hold_state == 3 || v->modular_hold_state == 4) {
					if (v->modular_hold_state == 3 && ModularTaxiTowards(v, st, v->modular_hold_pad, Direction::Invalid)) v->modular_hold_state = 4;
					if (!IsModularRetryTick(v, 16)) break;
					TileIndex gate = ChooseModularGate(v, st);
					if (gate != INVALID_TILE) {
						v->modular_target = gate;
						v->modular_hold_state = 0;
						v->modular_hold_pad = INVALID_TILE;
						Debug(Facility::Misc, Severity::Debug1, "[modapt] t {} aircraft {} leaves the holding ramp for its gate", TimerGameTick::counter, v->unitnumber);
					}
					break;
				}
				if (!IsModularRetryTick(v, 16)) break;
				bool reachable;
				v->modular_target = ChooseModularGate(v, st, INVALID_TILE, &reachable);
				if (v->modular_target == INVALID_TILE && reachable) {
					/* All gates busy: wait on a holding ramp rather than on the taxiways. */
					TileIndex pad = ChooseModularHoldingPad(v, st);
					if (pad != INVALID_TILE && !IsModularRunwayTile(TileVirtXY(v->x_pos, v->y_pos))) {
						v->modular_hold_pad = pad;
						v->modular_hold_state = 3;
						Debug(Facility::Misc, Severity::Debug1, "[modapt] t {} aircraft {} waits for a gate on the holding ramp at {}x{}", TimerGameTick::counter, v->unitnumber, TileX(pad), TileY(pad));
						break;
					}
				}
				if (v->modular_target == INVALID_TILE) {
					/* No gate it can reach at all (not just busy ones): report it as lost. */
					if (!reachable) {
						v->modular_wait += 16;
						if (v->modular_wait >= MODULAR_WAIT_LOST) ReportModularLost(v);
					}
					/* All gates busy: at least get off the runway and wait. */
					TileIndex here = TileVirtXY(v->x_pos, v->y_pos);
					if (IsModularAirportTileOf(here, st->index) && IsModularRunwayTile(here)) {
						/* Towards the middle of the airport, where the gates are: on an inner runway the far side
						 * leads only to the takeoff runway, and the way back would cross the landing runway. */
						TileIndex mid = st->airport.GetCentreTile();
						std::array<DiagDirection, 4> dirs{DiagDirection::NE, DiagDirection::SE, DiagDirection::SW, DiagDirection::NW};
						auto toward = [&](DiagDirection d) {
							TileIndexDiffC c = TileIndexDiffCByDiagDir(d);
							return c.x * (static_cast<int>(TileX(mid)) - static_cast<int>(TileX(here))) + c.y * (static_cast<int>(TileY(mid)) - static_cast<int>(TileY(here)));
						};
						std::stable_sort(dirs.begin(), dirs.end(), [&](DiagDirection a, DiagDirection b) { return toward(a) > toward(b); });
						for (DiagDirection dir : dirs) {
							TileIndex n = TileAddByDiagDir(here, dir);
							if (CanModularTaxiBetween(st, here, n) && !IsModularRunwayTile(n) && !IsModularEndpointOnly(n) && !IsModularTileTaken(st, n, v)) {
								v->modular_path = {n};
								break;
							}
						}
					}
				}
				break;
			}
			/* Watchdog: stuck for a while on the way to this gate? Try another free one. */
			if (v->modular_path.empty() && v->modular_wait > 0 && v->modular_wait % MODULAR_WAIT_REROUTE == 0) {
				TileIndex other = ChooseModularGate(v, st, v->modular_target);
				if (other != INVALID_TILE) {
					Debug(Facility::Misc, Severity::Debug1, "[modapt] aircraft {} reroutes to another gate", v->unitnumber);
					v->modular_target = other;
				}
			}
			if (ModularTaxiTowards(v, st, v->modular_target, GetModularGateFacing(v->modular_target))) {
				SetModularPhase(v, ModularPhase::AtGate);
				v->modular_hold = GetModularTurnaround(v); // Servicing, deplaning and boarding take a while.
				/* Line maintenance: at an airport with a hangar the aircraft is serviced at the gate during its
				 * turnaround, so the hangars aren't swamped by every aircraft due for a service. */
				if (st->airport.HasHangar()) {
					VehicleServiceInDepot(v);
					/* The count isn't saved: after loading, start each aircraft somewhere different in its cycle, so
					 * heavy checks are spread out from the start instead of all coming after the same number of visits. */
					if (v->modular_line_checks == 0) {
						v->modular_line_checks = 1 + v->index.base() % MODULAR_HEAVY_CHECK_EVERY;
					} else if (v->modular_line_checks < UINT8_MAX) {
						v->modular_line_checks++;
					}
				}
				AircraftEntersTerminal(v);
			}
			break;
		}

		case ModularPhase::AtGate:
			if (ModularAircraftHoldsAtGate(v)) return; // Turnaround not finished, or waiting for the departure wave.
			switch (v->current_order.GetType()) {
				case OT_GOTO_STATION:
				case OT_GOTO_DEPOT:
					break;
				case OT_CONDITIONAL:
					return; // Wait a tick so the conditional order is evaluated.
				case OT_NOTHING:
					return; // No orders: stay parked.
				default:
					v->current_order.Free();
					return;
			}
			/* Most servicing and fixing is done at the gate; every so often an aircraft goes to the hangar
			 * for a heavy check instead of flying on. */
			/* Only where it may use a hangar: its own airline's or the airport's, not another airline's. */
			/* A hub's maintenance base is mostly its own airline's: other airlines' aircraft take a heavy check
			 * there only about one time in four (otherwise elsewhere, or later). */
			if (v->modular_line_checks >= MODULAR_HEAVY_CHECK_EVERY && st->airport.modular_hub != 0 && ModularTopGroup(v->group_id) != ModularHubAirline(st) &&
					(v->index.base() + TimerGameTick::counter / Ticks::DAY_TICKS) % 4 != 0) {
				v->modular_line_checks = 1;
			}
			if (v->modular_line_checks >= MODULAR_HEAVY_CHECK_EVERY && st->airport.HasHangar() && v->current_order.IsType(OT_GOTO_STATION) &&
					ChooseModularHangar(v, st) != INVALID_TILE) {
				v->modular_line_checks = 1;
				v->current_order.MakeGoToDepot(st->index, OrderDepotTypeFlag::Service);
				SetWindowWidgetDirty(WindowClass::VehicleView, v->index, WID_VV_START_STOP);
				Debug(Facility::Misc, Severity::Debug1, "[modapt] t {} aircraft {} goes to the hangar for a heavy check", TimerGameTick::counter, v->unitnumber);
			}
			ChooseModularGroundTask(v, st);
			break;

		case ModularPhase::TaxiOut: {
			if (HandleModularHolding(v, st)) break;
			if (HandleModularDeicing(v, st)) break;
			/* The wind changed: head for the other end of a runway instead. Keep only the tile we're driving onto. */
			if (std::optional<ModularRunway> r = GetAircraftRunway(v); r.has_value() && GetRunwayFlowDir(st, r->axis) != v->modular_runway_dir) {
				v->modular_runway = INVALID_TILE;
				if (v->modular_path.size() > 1) {
					v->modular_path.resize(1);
					GetModularTraffic(st).tick = UINT64_MAX; // Rebuild the snapshot.
				}
			}
			/* Watchdog: stuck for a while on the way to this runway? Try another one. (Keeping every departure on its
			 * first runway was tried in v32: it stopped the switching but left deadlocks in place for good, and with
			 * arrivals kept off the departure lines the jams went from 19 to none in 12000 ticks without it.) */
			if (v->modular_path.empty() && v->modular_wait > 0 && v->modular_wait % MODULAR_WAIT_REROUTE == 0 && GetAircraftRunway(v).has_value()) {
				TileIndex current = v->modular_runway;
				DiagDirection current_dir = v->modular_runway_dir;
				if (!ChooseModularTakeoffRunway(v, st, current)) {
					v->modular_runway = current;
					v->modular_runway_dir = current_dir;
				} else {
					Debug(Facility::Misc, Severity::Debug1, "[modapt] aircraft {} reroutes to another runway", v->unitnumber);
				}
			}
			if (!GetAircraftRunway(v).has_value() && v->modular_path.empty() && IsModularRetryTick(v, 16) && !ChooseModularTakeoffRunway(v, st)) {
				/* No runway it can use at all: report it as lost. */
				v->modular_wait += 16;
				if (v->modular_wait >= MODULAR_WAIT_LOST) ReportModularLost(v);
				break;
			}
			if (!v->modular_path.empty() || GetAircraftRunway(v).has_value()) {
				if (ModularTaxiTowards(v, st, v->modular_runway, DiagDirToDir(v->modular_runway_dir))) {
					std::optional<ModularRunway> rwy = GetAircraftRunway(v);
					if (!rwy.has_value()) {
						v->modular_runway = INVALID_TILE;
						break;
					}
					if (!IsModularRunwayClearForTakeoff(st, *rwy, v)) break; // Hold on the threshold.
					v->modular_target = INVALID_TILE;
					SetModularPhase(v, ModularPhase::TakeoffRoll);
					NoteModularRunwayUser(v, st);
					PlayAircraftSound(v);
				}
			}
			break;
		}

		case ModularPhase::TakeoffRoll: {
			std::optional<ModularRunway> rwy = GetAircraftRunway(v);
			if (!rwy.has_value()) {
				SetModularPhase(v, ModularPhase::Climb);
				break;
			}
			bool forward = v->modular_runway_dir == AxisToDiagDir(rwy->axis);
			TileIndex far_end = rwy->GetTile(forward ? rwy->length - 1 : 0);
			AirportMovingData amd = MakeModularTarget(st, TileCentreX(far_end), TileCentreY(far_end), {AirportMovingDataFlag::NoSpeedClamp});
			bool at_end = AircraftController(v, &amd);
			/* Lift off once the aircraft has used the runway length it needs. */
			uint rolled = DistanceManhattan(TileVirtXY(v->x_pos, v->y_pos), v->modular_runway);
			if (at_end || rolled >= GetModularTakeoffRoll(v, GetRunwayAhead(*rwy, v->modular_runway, v->modular_runway_dir))) {
				SetModularPhase(v, ModularPhase::Climb);
				v->modular_target = TileVirtXY(v->x_pos, v->y_pos);
				v->UpdateDeltaXY();
			}
			break;
		}

		case ModularPhase::Climb: {
			TileIndex from = IsValidTile(v->modular_target) ? v->modular_target : TileVirtXY(v->x_pos, v->y_pos);
			TileIndexDiffC fwd = TileIndexDiffCByDiagDir(v->modular_runway_dir == DiagDirection::Invalid ? DiagDirection::NE : v->modular_runway_dir);
			int tx = TileCentreX(from) + fwd.x * static_cast<int>(MODULAR_CLIMB_TILES * TILE_SIZE);
			int ty = TileCentreY(from) + fwd.y * static_cast<int>(MODULAR_CLIMB_TILES * TILE_SIZE);
			/* Climb at full speed, like the classic airports' takeoff positions. */
			AirportMovingData amd = MakeModularTarget(st, tx, ty, {AirportMovingDataFlag::Takeoff, AirportMovingDataFlag::NoSpeedClamp});
			if (!AircraftController(v, &amd)) break;

			/* Airborne and clear of the airport: off to the next destination. */
			v->state = FLYING;
			AircraftNextAirportPos_and_Order(v);
			break;
		}

		case ModularPhase::TaxiToHangar: {
			if (!WantsModularHangar(v, st) && v->modular_path.empty()) {
				/* Orders changed. */
				v->modular_hold_state = 0;
				v->modular_hold_pad = INVALID_TILE;
				ChooseModularGroundTask(v, st);
				break;
			}
			if (v->modular_target == INVALID_TILE || !IsModularAirportTileOf(v->modular_target, st->index) || GetAirportPiece(v->modular_target) != AirportPiece::Hangar) {
				v->modular_path.clear();
				v->modular_target = ChooseModularHangar(v, st);
				if (v->modular_target == INVALID_TILE && v->current_order.IsType(OT_GOTO_DEPOT) &&
						v->current_order.GetDepotOrderType().Test(OrderDepotTypeFlag::Service) && !v->current_order.GetDepotActionType().Test(OrderDepotActionFlag::Halt)) {
					/* Only servicing, and no hangar here it may use (they all belong to other airlines): skip it. */
					v->current_order.Free();
					v->modular_hold_state = 0;
					v->modular_hold_pad = INVALID_TILE;
					ChooseModularGroundTask(v, st);
					break;
				}
				if (v->modular_target == INVALID_TILE) {
					/* No reachable hangar: report it as lost and wait. */
					if (v->modular_wait < UINT16_MAX) v->modular_wait++;
					if (v->modular_wait >= MODULAR_WAIT_LOST) ReportModularLost(v);
					break;
				}
			}
			/* Watchdog: stuck for a while on the way to this hangar? Try another one. */
			if (v->modular_path.empty() && v->modular_wait > 0 && v->modular_wait % MODULAR_WAIT_REROUTE == 0) {
				TileIndex other = ChooseModularHangar(v, st, v->modular_target);
				if (other != INVALID_TILE) v->modular_target = other;
			}
			/* Waiting for a hangar slot: first park on a holding ramp next to the hangar for a day or two, like
			 * aircraft lined up outside a maintenance base, then go in. */
			if (v->modular_hold_state == 0) {
				TileIndex pad = ChooseModularServicePad(v, st, v->modular_target);

				v->modular_hold_state = (pad != INVALID_TILE) ? MODULAR_HOLD_TO_SERVICE_PAD : MODULAR_HOLD_SERVICE_DONE;
				v->modular_hold_pad = pad;
				v->modular_path.clear();
			}
			if (v->modular_hold_state == MODULAR_HOLD_TO_SERVICE_PAD) {
				if (!IsModularAirportTileOf(v->modular_hold_pad, st->index) || !IsHoldingPad(v->modular_hold_pad)) {
					v->modular_hold_state = MODULAR_HOLD_SERVICE_DONE;
				} else if (ModularTaxiTowards(v, st, v->modular_hold_pad, Direction::Invalid)) {
					v->modular_hold_state = MODULAR_HOLD_AT_SERVICE_PAD;
					v->modular_hold_since = TimerGameTick::counter;
					Debug(Facility::Misc, Severity::Debug1, "[modapt] t {} aircraft {} waits by the hangar at {}x{}", TimerGameTick::counter, v->unitnumber, TileX(v->modular_hold_pad), TileY(v->modular_hold_pad));
				}
				break;
			}
			if (v->modular_hold_state == MODULAR_HOLD_AT_SERVICE_PAD) {
				if (TimerGameTick::counter - v->modular_hold_since < MODULAR_SERVICE_PAD_DAYS * Ticks::DAY_TICKS + (v->index.base() % 8) * Ticks::DAY_TICKS) break;
				v->modular_hold_state = MODULAR_HOLD_SERVICE_DONE;
				v->modular_hold_pad = INVALID_TILE;
				v->modular_path.clear();
				break;
			}
			Direction into = DiagDirToDir(ReverseDiagDir(GetAirportPieceDirection(v->modular_target)));
			if (ModularTaxiTowards(v, st, v->modular_target, into)) {
				v->modular_target = INVALID_TILE;
				/* In for a heavy check: it stays inside a while. */
				bool heavy = v->modular_hold_state == MODULAR_HOLD_SERVICE_DONE && v->current_order.IsType(OT_GOTO_DEPOT) && v->current_order.GetDepotOrderType().Test(OrderDepotTypeFlag::Service);
				v->modular_hold_state = heavy ? MODULAR_HOLD_IN_HEAVY_CHECK : 0;
				v->modular_hold_since = TimerGameTick::counter;
				v->modular_hold_pad = INVALID_TILE;
				SetModularPhase(v, ModularPhase::InHangar);
				v->cur_speed = 0;
				VehicleEnterDepot(v);
			}
			break;
		}

		case ModularPhase::InHangar: {
			/* Stay inside when stopped, waiting to unbunch, or without orders. */
			if (v->vehstatus.Test(VehState::Stopped)) break;
			if (v->IsWaitingForUnbunching()) break;
			if (!v->current_order.IsType(OT_GOTO_STATION) && !v->current_order.IsType(OT_GOTO_DEPOT)) break;
			if (v->current_order.IsType(OT_GOTO_DEPOT) && v->current_order.GetDestination() == st->index) {
				VehicleEnterDepot(v);
				break;
			}

			/* A heavy check takes a couple of days. */
			if (v->modular_hold_state == MODULAR_HOLD_IN_HEAVY_CHECK) {
				if (TimerGameTick::counter - v->modular_hold_since < MODULAR_HEAVY_CHECK_DAYS * Ticks::DAY_TICKS) break;
				v->modular_hold_state = 0;
			}
			/* Leave only once the way out is reserved. */
			if (!IsModularRetryTick(v, 8)) break;
			TileIndex goal;
			bool to_gate = v->current_order.IsType(OT_GOTO_STATION) && v->current_order.GetDestination() == st->index;
			if (to_gate) {
				bool reachable;
				goal = ChooseModularGate(v, st, INVALID_TILE, &reachable);
				if (goal == INVALID_TILE) {
					if (!reachable) {
						v->modular_wait += 16;
						if (v->modular_wait >= MODULAR_WAIT_LOST) ReportModularLost(v);
					}
					break;
				}
			} else {
				if (!ChooseModularTakeoffRunway(v, st)) break;
				goal = v->modular_runway;
			}
			/* Never squeeze out of a hangar: waiting inside is harmless, and a long wait there made aircraft drive
			 * out through others and pile up. */
			ModularReserve res = ReserveModularRoute(v, st, goal, false);
			if (res != ModularReserve::Reserved) {
				if (v->modular_wait < UINT16_MAX) v->modular_wait += 8;
				if (res == ModularReserve::NoRoute && v->modular_wait >= MODULAR_WAIT_LOST) ReportModularLost(v);
				break;
			}
			v->modular_wait = 0;
			st->airport.modular_last_progress = TimerGameTick::counter;
			v->HandlePathfindingResult(true);

			AircraftLeaveHangar(v, st->airport.GetHangarExitDirection(TileVirtXY(v->x_pos, v->y_pos)));
			if (to_gate) {
				v->modular_target = goal;
				SetModularPhase(v, ModularPhase::TaxiIn);
			} else {
				SetModularPhase(v, ModularPhase::TaxiOut);
			}
			break;
		}
	}
}

static bool AircraftEventHandler(Aircraft *v, int loop)
{
	if (v->vehstatus.Test(VehState::Crashed)) {
		return HandleCrashedAircraft(v);
	}

	if (v->vehstatus.Test(VehState::Stopped)) return true;

	v->HandleBreakdown();

	HandleAircraftSmoke(v, loop != 0);
	ProcessOrders(v);
	v->HandleLoading(loop != 0);

	/* Count down the turnaround at a gate of a player-built airport, also while loading. */
	if (loop == 0 && v->modular_phase == to_underlying(ModularPhase::AtGate) && v->modular_hold != 0 && TimerGameTick::counter % MODULAR_TURNAROUND_UNIT == 0) {
		v->modular_hold--;
		/* Redraw the gate while the service vehicles drive up or away. */
		int progress = GetModularServiceProgress(v);
		if (progress < 72 || progress > 184 || v->modular_hold == 0) {
			TileIndex gate = TileVirtXY(v->x_pos, v->y_pos);
			MarkTileDirtyByTile(gate);
			for (DiagDirection d : EnumRange(DiagDirection::End)) {
				TileIndex n = TileAddByDiagDir(gate, d);
				if (IsValidTile(n)) MarkTileDirtyByTile(n);
			}
		}
	}

	if (v->current_order.IsType(OT_LOADING) || v->current_order.IsType(OT_LEAVESTATION)) return true;

	if (v->state >= ENDTAKEOFF && v->state <= HELIENDLANDING) {
		/* If we are flying, unconditionally clear the 'dest too far' state. */
		AircraftHandleDestTooFar(v, false);
	} else if (v->acache.cached_max_range_sqr != 0) {
		/* Check the distance to the next destination. This code works because the target
		 * airport is only updated after take off and not on the ground. */
		Station *cur_st = Station::GetIfValid(v->targetairport);
		Station *next_st = v->current_order.IsType(OT_GOTO_STATION) || v->current_order.IsType(OT_GOTO_DEPOT) ? Station::GetIfValid(v->current_order.GetDestination().ToStationID()) : nullptr;

		if (cur_st != nullptr && !cur_st->airport.IsEmpty() && next_st != nullptr && !next_st->airport.IsEmpty()) {
			uint dist = DistanceSquare(cur_st->airport.tile, next_st->airport.tile);
			AircraftHandleDestTooFar(v, dist > v->acache.cached_max_range_sqr);
		}
	}

	if (!v->flags.Test(VehicleAirFlag::DestinationTooFar)) {
		Station *st = GetTargetAirportIfValid(v);
		if (st != nullptr && st->airport.modular && v->subtype != AIR_HELICOPTER) {
			ModularAirportGoToNextPosition(v, st);
		} else {
			if (v->modular_phase != to_underlying(ModularPhase::None)) {
				/* The player-built airport went away under us: fall back to the classic (dummy) holding pattern. */
				ResetModularAirportState(v);
				if (v->state != FLYING) v->state = FLYING;
				const AirportFTAClass *apc = st == nullptr ? GetAirport(AT_DUMMY) : st->airport.GetFTA();
				v->pos = v->previous_pos = AircraftGetEntryPoint(v, apc, Direction::N);
			}
			AirportGoToNextPosition(v);
		}
	}

	return true;
}

bool Aircraft::Tick()
{
	if (!this->IsNormalAircraft()) return true;

	PerformanceAccumulator framerate(PerformanceElement::GameLoopAircraft);

	this->tick_counter++;

	if (!this->vehstatus.Test(VehState::Stopped)) this->running_ticks++;

	if (this->subtype == AIR_HELICOPTER) HelicopterTickHandler(this);

	this->current_order_time++;

	for (uint i = 0; i != 2; i++) {
		/* stop if the aircraft was deleted */
		if (!AircraftEventHandler(this, i)) return false;
	}

	return true;
}


/**
 * Returns aircraft's target station if v->target_airport
 * is a valid station with airport.
 * @param v vehicle to get target airport for
 * @return pointer to target station, nullptr if invalid
 */
Station *GetTargetAirportIfValid(const Aircraft *v)
{
	assert(v->type == VehicleType::Aircraft);

	Station *st = Station::GetIfValid(v->targetairport);
	if (st == nullptr) return nullptr;

	return st->airport.IsEmpty() ? nullptr : st;
}

/**
 * Updates the status of the Aircraft heading or in the station
 * @param st Station been updated
 */
void UpdateAirplanesOnNewStation(const Station *st)
{
	/* only 1 station is updated per function call, so it is enough to get entry_point once */
	const AirportFTAClass *ap = st->airport.GetFTA();
	Direction rotation = st->airport.IsEmpty() ? Direction::N : st->airport.rotation;

	for (Aircraft *v : Aircraft::Iterate()) {
		if (!v->IsNormalAircraft() || v->targetairport != st->index) continue;
		assert(v->state == FLYING);

		Order *o = &v->current_order;
		/* The aircraft is heading to a hangar, but the new station doesn't have one,
		 * or the aircraft can't land on the new station. Cancel current order. */
		if (o->IsType(OT_GOTO_DEPOT) && !o->GetDepotOrderType().Test(OrderDepotTypeFlag::PartOfOrders) && o->GetDestination() == st->index &&
				(!st->airport.HasHangar() || !CanVehicleUseStation(v, st))) {
			o->MakeDummy();
			SetWindowWidgetDirty(WindowClass::VehicleView, v->index, WID_VV_START_STOP);
		}
		v->pos = v->previous_pos = AircraftGetEntryPoint(v, ap, rotation);
		UpdateAircraftCache(v);
	}

	/* Heliports don't have a hangar. Invalidate all go to hangar orders from all aircraft. */
	if (!st->airport.HasHangar()) RemoveOrderFromAllVehicles(OT_GOTO_DEPOT, st->index, true);
}
