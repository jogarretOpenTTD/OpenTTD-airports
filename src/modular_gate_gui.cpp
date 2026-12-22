/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file modular_gate_gui.cpp The flight board that pops up when you click a gate of a player-built airport. */

#include "stdafx.h"
#include "aircraft.h"
#include "cargotype.h"
#include "company_base.h"
#include "engine_base.h"
#include "group.h"
#include "modular_airport.h"
#include "station_base.h"
#include "station_map.h"
#include "strings_func.h"
#include "timer/timer.h"
#include "timer/timer_window.h"
#include "timer/timer_game_tick.h"
#include "vehicle_gui.h"
#include "window_func.h"
#include "window_gui.h"
#include "zoom_func.h"

#include "table/strings.h"

#include "safeguards.h"

/** Widgets of the gate board. */
enum ModularGateBoardWidgets : WidgetID {
	WID_MGB_CAPTION, ///< Caption: gate and airport.
	WID_MGB_PANEL, ///< The board.
};

/**
 * A two-letter airline code for an aircraft, from its group's name or else its company's: the real code for the
 * airlines everybody knows, otherwise the initials.
 * @param v The aircraft.
 * @return The code.
 */
static std::string ModularAirlineCode(const Aircraft *v)
{
	static const std::pair<const char *, const char *> known[] = {
		{"Delta", "DL"}, {"American", "AA"}, {"United", "UA"}, {"Southwest", "WN"}, {"Alaska", "AS"}, {"FedEx", "FX"},
		{"UPS", "5X"}, {"British", "BA"}, {"Lufthansa", "LH"}, {"Japan", "JL"}, {"Korean", "KE"}, {"Emirates", "EK"},
		{"LATAM", "LA"}, {"LAN", "LA"}, {"Air France", "AF"}, {"KLM", "KL"}, {"Qatar", "QR"}, {"Turkish", "TK"},
		{"Air Canada", "AC"}, {"Aeromexico", "AM"}, {"Cathay", "CX"}, {"Cargolux", "CV"}, {"JetBlue", "B6"},
		{"Spirit", "NK"}, {"Frontier", "F9"}, {"Hawaiian", "HA"}, {"Virgin", "VS"},
	};
	/* The livery it flies in says most (a demo company may fly several airlines' colours), then its group, then
	 * its company. */
	std::vector<std::string> names;
	StringID livery = GetCargoSubtypeText(v);
	if (livery != STR_EMPTY && livery != INVALID_STRING_ID) names.push_back(GetString(livery));
	const Group *g = Group::GetIfValid(v->group_id);
	if (g != nullptr && !g->name.empty()) names.push_back(g->name);
	names.push_back(GetString(STR_COMPANY_NAME, v->owner));
	for (const std::string &n : names) {
		for (const auto &[key, code] : known) {
			if (n.find(key) != std::string::npos) return code;
		}
	}
	const std::string &name = names.back();
	std::string code;
	bool start = true;
	for (char c : name) {
		if (start && std::isalpha(static_cast<unsigned char>(c))) code += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
		start = (c == ' ');
		if (code.size() == 2) break;
	}
	if (code.size() < 2) code += "X";
	return code;
}

/**
 * The flight number shown for an aircraft: its airline code and a number that stays the same for that aircraft.
 * @param v The aircraft.
 * @return For example "DL 1423".
 */
static std::string ModularFlightNumber(const Aircraft *v)
{
	uint n = 100 + (v->unitnumber * 73u + v->owner.base() * 311u) % 8900u;
	return fmt::format("{} {}", ModularAirlineCode(v), n);
}

/**
 * Where the aircraft flies next after this airport: the next station in its orders that isn't this one.
 * @param v The aircraft.
 * @param here The airport.
 * @return The station, or StationID::Invalid().
 */
static StationID ModularNextDestination(const Aircraft *v, StationID here)
{
	uint n = v->GetNumOrders();
	if (n == 0) return StationID::Invalid();
	for (uint i = 1; i <= n; i++) {
		const Order *o = v->GetOrder(static_cast<VehicleOrderID>((v->cur_real_order_index + i) % n));
		if (o == nullptr || !o->IsType(OT_GOTO_STATION)) continue;
		StationID s = o->GetDestination().ToStationID();
		if (s != here) return s;
	}
	return StationID::Invalid();
}

/**
 * Where the aircraft came from: the last station before this one in its orders.
 * @param v The aircraft.
 * @param here The airport.
 * @return The station, or StationID::Invalid().
 */
static StationID ModularPreviousStop(const Aircraft *v, StationID here)
{
	uint n = v->GetNumOrders();
	if (n == 0) return StationID::Invalid();
	for (uint i = 1; i <= n; i++) {
		const Order *o = v->GetOrder(static_cast<VehicleOrderID>((v->cur_real_order_index + n - i) % n));
		if (o == nullptr || !o->IsType(OT_GOTO_STATION)) continue;
		StationID s = o->GetDestination().ToStationID();
		if (s != here) return s;
	}
	return StationID::Invalid();
}

/**
 * The name of a gate or cargo stand: its number among the airport's gates (or stands), in map order.
 * @param st The airport.
 * @param tile The gate.
 * @return For example "Gate 12".
 */
static std::string ModularGateLabel(const Station *st, TileIndex tile)
{
	if (!IsValidTile(tile) || !IsTileType(tile, TileType::Station) || !IsModularAirportTile(tile) || GetAirportPiece(tile) != AirportPiece::Gate) return {};
	bool cargo = GetGateType(tile) == GateType::Cargo;
	uint number = 0;
	for (TileIndex t : st->airport) {
		if (!IsTileType(t, TileType::Station) || GetStationIndex(t) != st->index || !IsModularAirportTile(t) || GetAirportPiece(t) != AirportPiece::Gate) continue;
		if ((GetGateType(t) == GateType::Cargo) != cargo) continue;
		number++;
		if (t == tile) break;
	}
	return fmt::format("{} {}", cargo ? "Stand" : "Gate", number);
}

/** The board: the flight at the gate, or the one on its way to it. */
struct ModularGateBoardWindow : Window {
	TileIndex tile; ///< The gate.
	VehicleID shown = VehicleID::Invalid(); ///< The aircraft on the board, to open it with a click.
	std::vector<std::pair<std::string, TextColour>> lines; ///< What the board says.
	std::string gate_name; ///< "Gate 12" or "Cargo stand 3".

	ModularGateBoardWindow(WindowDesc &desc, TileIndex tile) : Window(desc), tile(tile)
	{
		this->Refresh();
		this->InitNested(tile.base());
	}

	/** Work out what the board says. */
	void Refresh()
	{
		this->lines.clear();
		this->shown = VehicleID::Invalid();
		if (!IsValidTile(this->tile) || !IsTileType(this->tile, TileType::Station) || !IsModularAirportTile(this->tile) || GetAirportPiece(this->tile) != AirportPiece::Gate) {
			this->gate_name = "Gate";
			this->lines.emplace_back("This gate is gone.", TextColour::Grey);
			return;
		}
		const Station *st = Station::GetByTile(this->tile);
		bool cargo = GetGateType(this->tile) == GateType::Cargo;
		/* Number the gates (or cargo stands) of the airport in map order. */
		uint number = 0;
		for (TileIndex t : st->airport) {
			if (!IsTileType(t, TileType::Station) || GetStationIndex(t) != st->index || !IsModularAirportTile(t) || GetAirportPiece(t) != AirportPiece::Gate) continue;
			if ((GetGateType(t) == GateType::Cargo) != cargo) continue;
			number++;
			if (t == this->tile) break;
		}
		this->gate_name = fmt::format("{} {}", cargo ? "Cargo stand" : "Gate", number);

		const Aircraft *parked = nullptr;
		const Aircraft *coming = nullptr;
		for (const Aircraft *a : Aircraft::Iterate()) {
			if (!a->IsNormalAircraft() || a->targetairport != st->index && a->modular_phase != to_underlying(ModularPhase::AtGate)) continue;
			ModularPhase phase = static_cast<ModularPhase>(a->modular_phase);
			if (phase == ModularPhase::AtGate && TileVirtXY(a->x_pos, a->y_pos) == this->tile) parked = a;
			if ((phase == ModularPhase::TaxiIn || phase == ModularPhase::Rollout) && a->modular_target == this->tile) coming = a;
		}

		auto station_name = [](StationID s) { return Station::IsValidID(s) ? GetString(STR_STATION_NAME, s) : std::string{"-"}; };
		auto plane_line = [&](const Aircraft *a) {
			return fmt::format("{}   {}", ModularFlightNumber(a), GetString(STR_ENGINE_NAME, PackEngineNameDParam(a->engine_type, EngineNameContext::Generic)));
		};

		if (parked != nullptr) {
			this->shown = parked->index;
			this->lines.emplace_back(plane_line(parked), TextColour::Yellow);
			this->lines.emplace_back(fmt::format("{} {}", cargo ? "Next stop:" : "To:", station_name(ModularNextDestination(parked, st->index))), TextColour::White);
			std::string status;
			TextColour colour = TextColour::Green;
			if (parked->modular_gate_ready != 0) {
				uint days = static_cast<uint>((TimerGameTick::counter - parked->modular_gate_ready) / Ticks::DAY_TICKS);
				status = days > 0 ? fmt::format("Delayed {} day{}: waiting for room on the taxiways", days, days == 1 ? "" : "s") : "Ready: waiting for room on the taxiways";
				colour = TextColour::Orange;
			} else if (st->airport.modular_hub != 0 && !parked->modular_wave_released && !cargo) {
				status = "Boarding: leaves with the next departure bank";
			} else {
				status = cargo ? "Loading" : "Boarding";
			}
			this->lines.emplace_back(status, colour);
		} else if (coming != nullptr) {
			this->shown = coming->index;
			this->lines.emplace_back(plane_line(coming), TextColour::Yellow);
			this->lines.emplace_back(fmt::format("From: {}", station_name(ModularPreviousStop(coming, st->index))), TextColour::White);
			this->lines.emplace_back(coming->modular_phase == to_underlying(ModularPhase::Rollout) ? "Landed" : "Arriving: taxiing in", TextColour::LightBlue);
		} else {
			this->lines.emplace_back("Free", TextColour::Grey);
		}
		if (this->shown != VehicleID::Invalid()) this->lines.emplace_back("Click for the aircraft", TextColour::Grey);
	}

	std::string GetWidgetString(WidgetID widget, StringID stringid) const override
	{
		if (widget == WID_MGB_CAPTION) {
			const Station *st = IsValidTile(this->tile) && IsTileType(this->tile, TileType::Station) ? Station::GetByTile(this->tile) : nullptr;
			std::string name = st != nullptr ? GetString(STR_STATION_NAME, st->index) : std::string{};
			return GetString(STR_JUST_RAW_STRING, fmt::format("{} - {}", this->gate_name, name));
		}
		return this->Window::GetWidgetString(widget, stringid);
	}

	void UpdateWidgetSize(WidgetID widget, Dimension &size, [[maybe_unused]] const Dimension &padding, [[maybe_unused]] Dimension &fill, [[maybe_unused]] Dimension &resize) override
	{
		if (widget != WID_MGB_PANEL) return;
		/* Room for four lines of a long flight; the board doesn't resize as flights come and go. */
		size.width = std::max<uint>(size.width, ScaleGUITrad(280));
		size.height = WidgetDimensions::scaled.frametext.Vertical() + 4 * (GetCharacterHeight(FontSize::Normal) + WidgetDimensions::scaled.vsep_normal);
	}

	void DrawWidget(const Rect &r, WidgetID widget) const override
	{
		if (widget != WID_MGB_PANEL) return;
		Rect ir = r.Shrink(WidgetDimensions::scaled.frametext);
		for (const auto &[text, colour] : this->lines) {
			DrawString(ir, text, colour);
			ir.top += GetCharacterHeight(FontSize::Normal) + WidgetDimensions::scaled.vsep_normal;
		}
	}

	void OnClick([[maybe_unused]] Point pt, WidgetID widget, [[maybe_unused]] int click_count) override
	{
		if (widget != WID_MGB_PANEL) return;
		const Vehicle *v = Vehicle::GetIfValid(this->shown);
		if (v != nullptr) ShowVehicleViewWindow(v);
	}

	/** Keep the board up to date. */
	const IntervalTimer<TimerWindow> refresh_interval = {std::chrono::seconds(1), [this](auto) {
		this->Refresh();
		this->SetDirty();
	}};
};

static constexpr std::initializer_list<NWidgetPart> _nested_modular_gate_board_widgets = {
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_CLOSEBOX, Colours::Grey),
		NWidget(WWT_CAPTION, Colours::Grey, WID_MGB_CAPTION), SetStringTip(STR_JUST_RAW_STRING, STR_TOOLTIP_WINDOW_TITLE_DRAG_THIS),
	EndContainer(),
	NWidget(WWT_PANEL, Colours::Grey, WID_MGB_PANEL), SetToolTip(STR_GATE_BOARD_TOOLTIP), EndContainer(),
};

static WindowDesc _modular_gate_board_desc(
	WindowPosition::Automatic, "modular_gate_board", 0, 0,
	WindowClass::ModularGateBoard, WindowClass::None,
	{},
	_nested_modular_gate_board_widgets
);

/**
 * Show the flight board of a gate of a player-built airport.
 * @param tile The gate.
 */
void ShowModularGateBoard(TileIndex tile)
{
	if (BringWindowToFrontById(WindowClass::ModularGateBoard, tile.base()) != nullptr) return;
	new ModularGateBoardWindow(_modular_gate_board_desc, tile);
}

/** Widgets of the airport board. */
enum ModularAirportBoardWidgets : WidgetID {
	WID_MAB_CAPTION, ///< Caption: the airport.
	WID_MAB_PANEL, ///< The board.
};

/** Departures and arrivals of a whole player-built airport, like the screens in the terminal. */
struct ModularAirportBoardWindow : Window {
	static constexpr uint ROWS = 10; ///< Flights shown each way.
	struct Row {
		std::string flight, place, where, status;
		TextColour colour = TextColour::White;
		VehicleID vehicle = VehicleID::Invalid();
	};
	std::vector<Row> departures, arrivals;

	ModularAirportBoardWindow(WindowDesc &desc, StationID st) : Window(desc)
	{
		this->Refresh(st);
		this->InitNested(st.base());
	}

	void Refresh(StationID sid)
	{
		this->departures.clear();
		this->arrivals.clear();
		const Station *st = Station::GetIfValid(sid);
		if (st == nullptr) return;
		auto station_name = [](StationID s) { return Station::IsValidID(s) ? GetString(STR_STATION_NAME, s) : std::string{"-"}; };
		struct Item { uint64_t key; Row row; };
		std::vector<Item> dep, arr;
		for (const Aircraft *a : Aircraft::Iterate()) {
			if (!a->IsNormalAircraft()) continue;
			ModularPhase phase = static_cast<ModularPhase>(a->modular_phase);
			TileIndex here = TileVirtXY(a->x_pos, a->y_pos);
			bool on_field = IsValidTile(here) && st->airport.Contains(here);
			Row r;
			r.flight = ModularFlightNumber(a);
			r.vehicle = a->index;
			if (on_field && (phase == ModularPhase::AtGate || phase == ModularPhase::TaxiOut || phase == ModularPhase::TakeoffRoll)) {
				/* Where to: its current order once it has left the gate, else the next one. */
				StationID to = ModularNextDestination(a, st->index);
				if (phase != ModularPhase::AtGate && a->current_order.IsType(OT_GOTO_STATION) && a->current_order.GetDestination().ToStationID() != st->index) {
					to = a->current_order.GetDestination().ToStationID();
				}
				r.place = station_name(to);
				uint64_t key;
				/* Like a terminal screen: the flights at their gates first (the longest there first, as they leave
				 * soonest), then a few taxiing out. Those taking off have gone. */
				if (phase == ModularPhase::TakeoffRoll) continue;
				if (phase == ModularPhase::TaxiOut) {
					r.status = "Taxiing out"; r.colour = TextColour::Green; key = UINT64_MAX / 2;
				} else {
					r.where = ModularGateLabel(st, here);
					uint64_t at_gate = static_cast<uint64_t>(std::max<int64_t>(0, a->current_order_time));
					key = UINT32_MAX - std::min<uint64_t>(at_gate, UINT32_MAX - 4);
					if (a->modular_gate_ready != 0) {
						uint days = static_cast<uint>((TimerGameTick::counter - a->modular_gate_ready) / Ticks::DAY_TICKS);
						r.status = days > 0 ? fmt::format("Delayed {}d", days) : "Ready";
						r.colour = TextColour::Orange;
					} else if (st->airport.modular_hub != 0 && !a->modular_wave_released && (!IsValidCargoType(a->cargo_type) || IsCargoInClass(a->cargo_type, CargoClass::Passengers))) {
						r.status = "Next bank";
						r.colour = TextColour::White;
					} else {
						r.status = (IsValidCargoType(a->cargo_type) && !IsCargoInClass(a->cargo_type, CargoClass::Passengers)) ? "Loading" : "Boarding";
						r.colour = TextColour::Green;
					}
				}
				dep.push_back({key, r});
			} else if (a->targetairport == st->index && phase != ModularPhase::AtGate && phase != ModularPhase::InHangar && phase != ModularPhase::TaxiToHangar && phase != ModularPhase::TaxiOut) {
				r.place = station_name(ModularPreviousStop(a, st->index));
				uint64_t key;
				switch (phase) {
					case ModularPhase::TaxiIn: r.where = ModularGateLabel(st, a->modular_target); r.status = "Landed"; r.colour = TextColour::LightBlue; key = 2; break;
					case ModularPhase::Rollout: r.status = "Landed"; r.colour = TextColour::LightBlue; key = 2; break;
					case ModularPhase::Final: r.status = "Final approach"; r.colour = TextColour::Yellow; key = 0; break;
					case ModularPhase::Approach: r.status = a->modular_hold != 0 ? "Holding" : "Approaching"; r.colour = a->modular_hold != 0 ? TextColour::Orange : TextColour::Yellow; key = 1; break;
					default: {
						/* Still on its way: nearest first. */
						uint d = DistanceManhattan(here, st->xy);
						r.status = "En route"; r.colour = TextColour::White; key = 4 + d;
						break;
					}
				}
				arr.push_back({key, r});
			}
		}
		std::ranges::sort(dep, {}, &Item::key);
		std::ranges::sort(arr, {}, &Item::key);
		uint taxiing = 0;
		for (const Item &it : dep) {
			if (this->departures.size() >= ROWS) break;
			if (it.key == UINT64_MAX / 2 && ++taxiing > 3 && dep.size() > ROWS) continue;
			this->departures.push_back(it.row);
		}
		/* A mix, like the screens: every aircraft on final, a few holding or approaching, a few landed, then the next
		 * ones still on their way. Taxiing out is capped the same way on the departures side. */
		std::map<uint64_t, uint> per;
		auto bucket = [](uint64_t key) { return std::min<uint64_t>(key, 4); };
		for (const Item &it : arr) {
			if (this->arrivals.size() >= ROWS) break;
			uint b = static_cast<uint>(bucket(it.key));
			if (b == 1 || b == 2) {
				if (per[b] >= 3) continue;
				per[b]++;
			}
			this->arrivals.push_back(it.row);
		}
	}

	std::string GetWidgetString(WidgetID widget, StringID stringid) const override
	{
		if (widget == WID_MAB_CAPTION) {
			return GetString(STR_JUST_RAW_STRING, fmt::format("Departures and arrivals - {}", Station::IsValidID(this->window_number) ? GetString(STR_STATION_NAME, this->window_number) : std::string{}));
		}
		return this->Window::GetWidgetString(widget, stringid);
	}

	int LineHeight() const { return GetCharacterHeight(FontSize::Normal) + WidgetDimensions::scaled.vsep_normal; }

	void UpdateWidgetSize(WidgetID widget, Dimension &size, [[maybe_unused]] const Dimension &padding, [[maybe_unused]] Dimension &fill, [[maybe_unused]] Dimension &resize) override
	{
		if (widget != WID_MAB_PANEL) return;
		size.width = std::max<uint>(size.width, ScaleGUITrad(520));
		size.height = WidgetDimensions::scaled.frametext.Vertical() + (2 * ROWS + 3) * this->LineHeight();
	}

	void DrawWidget(const Rect &r, WidgetID widget) const override
	{
		if (widget != WID_MAB_PANEL) return;
		Rect ir = r.Shrink(WidgetDimensions::scaled.frametext);
		int w = ir.Width();
		/* Columns: flight, from/to, gate, status. */
		int c1 = ir.left, c2 = ir.left + w * 18 / 100, c3 = ir.left + w * 62 / 100, c4 = ir.left + w * 75 / 100;
		auto section = [&](const char *title, const char *place, const std::vector<Row> &rows) {
			DrawString(c1, c2 - 4, ir.top, title, TextColour::Yellow);
			DrawString(c2, c3 - 4, ir.top, place, TextColour::Grey);
			ir.top += this->LineHeight();
			if (rows.empty()) {
				DrawString(c1, ir.right, ir.top, "-", TextColour::Grey);
				ir.top += this->LineHeight();
			}
			for (const Row &row : rows) {
				DrawString(c1, c2 - 4, ir.top, row.flight, TextColour::White);
				DrawString(c2, c3 - 4, ir.top, row.place, TextColour::White);
				DrawString(c3, c4 - 4, ir.top, row.where, TextColour::LightBlue);
				DrawString(c4, ir.right, ir.top, row.status, row.colour);
				ir.top += this->LineHeight();
			}
		};
		section("Departures", "To", this->departures);
		ir.top += this->LineHeight() / 2;
		section("Arrivals", "From", this->arrivals);
	}

	void OnClick(Point pt, WidgetID widget, [[maybe_unused]] int click_count) override
	{
		if (widget != WID_MAB_PANEL) return;
		/* Which row: the same walk as drawing. */
		const NWidgetBase *nw = this->GetWidget<NWidgetBase>(WID_MAB_PANEL);
		int y = pt.y - nw->pos_y - WidgetDimensions::scaled.frametext.top;
		int lh = this->LineHeight();
		int row = y / lh - 1;
		const Row *hit = nullptr;
		if (row >= 0 && row < static_cast<int>(this->departures.size())) hit = &this->departures[row];
		int arr_top = (1 + static_cast<int>(std::max<size_t>(this->departures.size(), 1))) * lh + lh / 2 + lh;
		int arow = (y - arr_top) / lh;
		if (hit == nullptr && y >= arr_top && arow < static_cast<int>(this->arrivals.size())) hit = &this->arrivals[arow];
		if (hit != nullptr) {
			const Vehicle *v = Vehicle::GetIfValid(hit->vehicle);
			if (v != nullptr) ShowVehicleViewWindow(v);
		}
	}

	const IntervalTimer<TimerWindow> refresh_interval = {std::chrono::seconds(1), [this](auto) {
		this->Refresh(static_cast<StationID>(this->window_number));
		this->SetDirty();
	}};
};

static constexpr std::initializer_list<NWidgetPart> _nested_modular_airport_board_widgets = {
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_CLOSEBOX, Colours::Grey),
		NWidget(WWT_CAPTION, Colours::Grey, WID_MAB_CAPTION), SetStringTip(STR_JUST_RAW_STRING, STR_TOOLTIP_WINDOW_TITLE_DRAG_THIS),
	EndContainer(),
	NWidget(WWT_PANEL, Colours::Grey, WID_MAB_PANEL), SetToolTip(STR_AIRPORT_BOARD_TOOLTIP), EndContainer(),
};

static WindowDesc _modular_airport_board_desc(
	WindowPosition::Automatic, "modular_airport_board", 0, 0,
	WindowClass::ModularAirportBoard, WindowClass::None,
	{},
	_nested_modular_airport_board_widgets
);

/**
 * Show the departures and arrivals board of a player-built airport.
 * @param st The airport.
 */
void ShowModularAirportBoard(StationID st)
{
	if (BringWindowToFrontById(WindowClass::ModularAirportBoard, st.base()) != nullptr) return;
	new ModularAirportBoardWindow(_modular_airport_board_desc, st);
}
