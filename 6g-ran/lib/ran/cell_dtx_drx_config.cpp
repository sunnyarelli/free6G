// SPDX-FileCopyrightText: Copyright (C) 2026 OCUDU contributors
// SPDX-License-Identifier: BSD-3-Clause-Open-MPI
// Portions of this file may implement 3GPP specifications, which may be subject to additional licensing requirements.

#include "ocudu/ran/cell_dtx_drx_config.h"
#include "ocudu/adt/to_array.h"
#include <algorithm>

using namespace ocudu;

namespace {

/// Number of subframes in a hyper frame, the period of [(SFN x 10) + subframe number].
constexpr unsigned nof_subframes_per_hyper_frame = NOF_SFNS * NOF_SUBFRAMES_PER_FRAME;

/// Internal time unit of 1/64 ms, fine enough for the slot boundaries of every numerology up to 960 kHz.
constexpr unsigned ticks_per_ms = 64;

/// Converts a duration in 1/32 ms into internal ticks.
constexpr uint64_t to_ticks(cell_dtx_drx_duration d)
{
  return static_cast<uint64_t>(d.count()) * (ticks_per_ms / 32);
}

} // namespace

span<const std::chrono::milliseconds> cell_dtx_drx_helper::valid_cycle_values()
{
  using msec = std::chrono::milliseconds;
  static constexpr auto values =
      to_array<msec>({msec{10},   msec{20},   msec{32},   msec{40},   msec{60},   msec{64},   msec{70},
                      msec{80},   msec{128},  msec{160},  msec{256},  msec{320},  msec{512},  msec{640},
                      msec{1024}, msec{1280}, msec{2048}, msec{2560}, msec{5120}, msec{10240}});
  return values;
}

span<const std::chrono::milliseconds> cell_dtx_drx_helper::valid_on_duration_ms_values()
{
  using msec = std::chrono::milliseconds;
  static constexpr auto values =
      to_array<msec>({msec{1},   msec{2},   msec{3},   msec{4},   msec{5},   msec{6},    msec{8},    msec{10},
                      msec{20},  msec{30},  msec{40},  msec{50},  msec{60},  msec{80},   msec{100},  msec{200},
                      msec{300}, msec{400}, msec{500}, msec{600}, msec{800}, msec{1000}, msec{1200}, msec{1600}});
  return values;
}

bool cell_dtx_drx_helper::is_valid_on_duration(cell_dtx_drx_duration d)
{
  // subMilliSeconds INTEGER (1..31).
  if (d.count() >= 1 and d.count() <= 31) {
    return true;
  }
  if (d.count() % 32 != 0) {
    return false;
  }
  const auto ms_values = valid_on_duration_ms_values();
  return std::find(ms_values.begin(), ms_values.end(), std::chrono::milliseconds{d.count() / 32}) != ms_values.end();
}

error_type<std::string> cell_dtx_drx_helper::validate(const cell_dtx_drx_config& cfg)
{
  const auto cycles = valid_cycle_values();
  if (std::find(cycles.begin(), cycles.end(), cfg.cycle) == cycles.end()) {
    return make_unexpected("Invalid cell DTX/DRX cycle " + std::to_string(cfg.cycle.count()) + "ms");
  }
  if (cfg.start_offset.count() < 0 or cfg.start_offset >= cfg.cycle) {
    return make_unexpected("Invalid cell DTX/DRX start offset " + std::to_string(cfg.start_offset.count()) +
                           "ms. It must be below the cycle of " + std::to_string(cfg.cycle.count()) + "ms");
  }
  if (not is_valid_on_duration(cfg.on_duration)) {
    return make_unexpected("Invalid cell DTX/DRX on-duration of " + std::to_string(cfg.on_duration.count()) + "/32 ms");
  }
  if (cfg.slot_offset.count() > 31) {
    return make_unexpected("Invalid cell DTX/DRX slot offset of " + std::to_string(cfg.slot_offset.count()) +
                           "/32 ms. Values: {0, ..., 31}");
  }
  if (cfg.slot_offset + cfg.on_duration >= cell_dtx_drx_duration{cfg.cycle}) {
    return make_unexpected("Cell DTX/DRX Active Period (slot offset plus on-duration) covers the whole " +
                           std::to_string(cfg.cycle.count()) + "ms cycle");
  }
  return {};
}

bool cell_dtx_drx_helper::is_in_active_period(const cell_dtx_drx_config& cfg, slot_point slot)
{
  const unsigned cycle  = static_cast<unsigned>(cfg.cycle.count());
  const unsigned offset = static_cast<unsigned>(cfg.start_offset.count());

  // Subframe within the hyper frame, as used by the start condition of TS 38.321, Section 5.34.
  const unsigned subframe = slot.sfn() * NOF_SUBFRAMES_PER_FRAME + slot.subframe_index();
  // Start of the slot relative to the beginning of its subframe.
  const uint64_t slot_ticks = static_cast<uint64_t>(slot.subframe_slot_index()) * (ticks_per_ms >> slot.numerology());

  const uint64_t window_begin = to_ticks(cfg.slot_offset);
  const uint64_t window_end   = window_begin + to_ticks(cfg.on_duration);

  auto starts_window_covering_slot = [&](unsigned start_subframe) {
    const unsigned elapsed_subframes =
        (subframe + nof_subframes_per_hyper_frame - start_subframe) % nof_subframes_per_hyper_frame;
    const uint64_t elapsed = static_cast<uint64_t>(elapsed_subframes) * ticks_per_ms + slot_ticks;
    return elapsed >= window_begin and elapsed < window_end;
  };

  // Subframe of the last cycle start in a hyper frame. The SFN wraps every 1024 frames, so for cycles that do not
  // divide 10240 the gap between this start and the first one of the next hyper frame is shorter than the cycle.
  const unsigned last_start_in_hyper_frame = offset + cycle * ((nof_subframes_per_hyper_frame - 1 - offset) / cycle);

  // Most recent cycle start at or before the current subframe.
  const unsigned latest_start = subframe >= offset ? subframe - (subframe - offset) % cycle : last_start_in_hyper_frame;
  if (starts_window_covering_slot(latest_start)) {
    return true;
  }

  // The slot offset can push the window of the previous start past the most recent start. With a valid pattern the
  // window is shorter than the cycle, so at most the previous start can still cover the slot.
  const unsigned previous_start = latest_start >= offset + cycle ? latest_start - cycle : last_start_in_hyper_frame;
  return starts_window_covering_slot(previous_start);
}

double cell_dtx_drx_helper::active_slot_ratio(const cell_dtx_drx_config& cfg, subcarrier_spacing scs)
{
  const unsigned   numerology = to_numerology_value(scs);
  const slot_point first{numerology, 0};
  const unsigned   nof_slots = first.nof_slots_per_hyper_system_frame();

  unsigned nof_active = 0;
  for (unsigned i = 0; i != nof_slots; ++i) {
    if (is_in_active_period(cfg, first + i)) {
      ++nof_active;
    }
  }
  return static_cast<double>(nof_active) / nof_slots;
}
