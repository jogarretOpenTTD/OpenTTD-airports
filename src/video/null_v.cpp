/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file null_v.cpp The video driver that doesn't blit. */

#include "../stdafx.h"
#include "../core/string_consumer.hpp"
#include "../gfx_func.h"
#include "../landscape.h"
#include "../map_func.h"
#include "../aircraft.h"
#include "../openttd.h"
#include "../timer/timer_game_calendar.h"
#include "../screenshot.h"
#include "../blitter/factory.hpp"
#include "../saveload/saveload_func.h"
#include "../timer/timer_game_tick.h"
#include "../window_func.h"
#include "null_v.h"

#include "../safeguards.h"

/** Factory for the null video driver. */
static FVideoDriver_Null iFVideoDriver_Null;

std::optional<std::string_view> VideoDriver_Null::Start(const StringList &parm)
{
#ifdef _MSC_VER
	/* Disable the MSVC assertion message box. */
	_set_error_mode(_OUT_TO_STDERR);
	_CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
	_CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
#endif

	this->UpdateAutoResolution();

	this->ticks = GetDriverParamInt(parm, "ticks", 1000);
	this->shot_every = GetDriverParamInt(parm, "shotevery", 0);
	_screen.width  = _screen.pitch = _cur_resolution.width;
	_screen.height = _cur_resolution.height;
	_screen.dst_ptr = nullptr;
	ScreenSizeChanged();

	/* Airports fork: 'null:render' keeps a real blitter so console screenshots work in headless test runs. */
	if (GetDriverParamBool(parm, "render")) {
		this->render = true;
		BlitterFactory::SelectBlitter("8bpp-optimized");
		this->AfterBlitterChange();
		return std::nullopt;
	}

	/* Do not render, nor blit */
	Debug(Facility::Misc, Severity::Error, "Forcing blitter 'null'...");
	BlitterFactory::SelectBlitter("null");
	return std::nullopt;
}

/**
 * Airports fork: with 'render', give the game a real (invisible) screen buffer to draw windows into.
 * @return Always true.
 */
bool VideoDriver_Null::AfterBlitterChange()
{
	if (!this->render) return true;
	Blitter *blitter = BlitterFactory::GetCurrentBlitter();
	this->screen_buffer.assign(static_cast<size_t>(_screen.width) * _screen.height * std::max(1, blitter->GetScreenDepth() / 8), 0);
	_screen.pitch = _screen.width;
	_screen.dst_ptr = this->screen_buffer.data();
	blitter->PostResize();
	return true;
}

void VideoDriver_Null::Stop() { }

void VideoDriver_Null::MakeDirty(int, int, int, int) {}

void VideoDriver_Null::MainLoop()
{
	uint i;

	for (i = 0; i < this->ticks; i++) {
		::GameLoop();
		::InputLoop();
		::UpdateWindows();
		/* Airports fork: periodic whole-map screenshots for headless test runs. */
		if (this->shot_every != 0 && i != 0 && i % this->shot_every == 0) {
			Debug(Facility::Misc, Severity::Error, "[null] tick {} counter {} date {} paused {} aircraft {}", i, TimerGameTick::counter, TimerGameCalendar::date.base(), _pause_mode.Any(), Aircraft::GetNumItems());
			for (const Aircraft *a : Aircraft::Iterate()) {
				if (!a->IsNormalAircraft()) continue;
				Debug(Facility::Misc, Severity::Error, "[null]   aircraft {} state {} phase {} pos {} target {} tile {}x{} z {} speed {} stopped {} order {} goal {}x{} path {} next {}x{}", a->unitnumber, a->state, a->modular_phase, a->pos, a->targetairport.base(), a->x_pos / 16, a->y_pos / 16, a->z_pos, a->cur_speed, a->vehstatus.Test(VehState::Stopped), to_underlying(a->current_order.GetType()), IsValidTile(a->modular_target) ? TileX(a->modular_target) : 0, IsValidTile(a->modular_target) ? TileY(a->modular_target) : 0, a->modular_path.size(), a->modular_path.empty() ? 0 : TileX(a->modular_path.front()), a->modular_path.empty() ? 0 : TileY(a->modular_path.front()));
				Debug(Facility::Misc, Severity::Error, "[null]   detail {} group {} cargo {} load {}/{} hold {} finished {} otime {} hstate {}", a->unitnumber, a->group_id.base(), a->cargo_type, a->cargo.StoredCount(), a->cargo_cap, a->modular_hold, a->vehicle_flags.Test(VehicleFlag::LoadingFinished), a->current_order_time, a->modular_hold_state);
			}
			{
				/* Closest two aircraft on the ground at the same airport, to check that queues never overlap. */
				int best = INT32_MAX;
				for (const Aircraft *a : Aircraft::Iterate()) {
					if (!a->IsNormalAircraft() || a->vehstatus.Test(VehState::Hidden) || a->z_pos > GetSlopePixelZ(a->x_pos, a->y_pos) + 1) continue;
					for (const Aircraft *b : Aircraft::Iterate()) {
						if (b->index <= a->index || !b->IsNormalAircraft() || b->vehstatus.Test(VehState::Hidden) || b->z_pos > GetSlopePixelZ(b->x_pos, b->y_pos) + 1) continue;
						int d = std::max(std::abs(a->x_pos - b->x_pos), std::abs(a->y_pos - b->y_pos));
						if (d < 12) Debug(Facility::Misc, Severity::Error, "[null] close pair {} phase {} at {},{} and {} phase {} at {},{}", a->unitnumber, a->modular_phase, a->x_pos, a->y_pos, b->unitnumber, b->modular_phase, b->x_pos, b->y_pos);
						best = std::min(best, std::max(std::abs(a->x_pos - b->x_pos), std::abs(a->y_pos - b->y_pos)));
					}
				}
				Debug(Facility::Misc, Severity::Error, "[null] closest ground aircraft {} px", best);
			}
			if (Map::Size() <= 256 * 256) MakeScreenshot(SC_WORLD, fmt::format("shot_{:06}", i)); // Whole-map shots of big maps take too much memory.
		}
		this->DrainCommandQueue(); // Airports fork: lets console screenshots work in headless test runs.
		/* Airports fork: with 'render', frames of the screen every N ticks from tick M, for checking motion. */
		if (this->render && !this->screen_buffer.empty()) {
			static const char *frames = std::getenv("OPENTTD_NULL_FRAMES"); // "<path prefix>,<every>,<from>"
			if (frames != nullptr) {
				std::string spec = frames;
				auto c1 = spec.find(','), c2 = spec.rfind(',');
				uint every = c1 == std::string::npos ? 0 : ParseInteger<uint>(spec.substr(c1 + 1, c2 - c1 - 1)).value_or(0);
				uint from = c2 == std::string::npos ? 0 : ParseInteger<uint>(spec.substr(c2 + 1)).value_or(0);
				if (every != 0 && i >= from && (i - from) % every == 0) {
					if (FILE *f = std::fopen(fmt::format("{}{:05}.raw", spec.substr(0, c1), i).c_str(), "wb"); f != nullptr) {
						std::string header = fmt::format("{} {} {}\n", _screen.width, _screen.height, BlitterFactory::GetCurrentBlitter()->GetScreenDepth());
						std::fwrite(header.data(), 1, header.size(), f);
						std::fwrite(this->screen_buffer.data(), 1, this->screen_buffer.size(), f);
						std::fclose(f);
					}
				}
			}
		}
	}

	/* Airports fork: with 'render', the screen as drawn, windows and all, for checking windows in headless runs. */
	if (this->render && !this->screen_buffer.empty()) {
		if (const char *path = std::getenv("OPENTTD_NULL_SCREEN_DUMP"); path != nullptr) {
			if (FILE *f = std::fopen(path, "wb"); f != nullptr) {
				std::string header = fmt::format("{} {} {}\n", _screen.width, _screen.height, BlitterFactory::GetCurrentBlitter()->GetScreenDepth());
				std::fwrite(header.data(), 1, header.size(), f);
				std::fwrite(this->screen_buffer.data(), 1, this->screen_buffer.size(), f);
				std::fclose(f);
			}
		}
	}

	/* If requested, make a save just before exit. The normal exit-flow is
	 * not triggered from this driver, so we have to do this manually. */
	if (_settings_client.gui.autosave_on_exit) {
		DoExitSave();
	}
}

bool VideoDriver_Null::ChangeResolution(int, int) { return false; }

bool VideoDriver_Null::ToggleFullscreen(bool) { return false; }
