// SPDX-FileCopyrightText: Copyright (C) 2026 OCUDU contributors
// SPDX-License-Identifier: BSD-3-Clause-Open-MPI
// Portions of this file may implement 3GPP specifications, which may be subject to additional licensing requirements.

#include "ocudu/ran/cell_dtx_drx_config.h"
#include <gtest/gtest.h>
#include <vector>

using namespace ocudu;
using namespace std::chrono_literals;

namespace {

cell_dtx_drx_config make_pattern(std::chrono::milliseconds cycle,
                                 std::chrono::milliseconds offset,
                                 cell_dtx_drx_duration     on_duration,
                                 cell_dtx_drx_duration     slot_offset = cell_dtx_drx_duration{0},
                                 cell_dtx_drx_type         type        = cell_dtx_drx_type::dtx_drx)
{
  cell_dtx_drx_config cfg;
  cfg.type         = type;
  cfg.cycle        = cycle;
  cfg.start_offset = offset;
  cfg.on_duration  = on_duration;
  cfg.slot_offset  = slot_offset;
  return cfg;
}

/// Builds a slot from its SFN, subframe and slot index within the subframe.
slot_point make_slot(unsigned numerology, unsigned sfn, unsigned subframe, unsigned slot_in_subframe = 0)
{
  return slot_point{numerology, sfn, subframe, slot_in_subframe};
}

} // namespace

TEST(cell_dtx_drx_validation_test, default_pattern_is_valid)
{
  ASSERT_TRUE(cell_dtx_drx_helper::validate(cell_dtx_drx_config{}).has_value());
}

TEST(cell_dtx_drx_validation_test, all_signalled_values_are_accepted)
{
  for (auto cycle : cell_dtx_drx_helper::valid_cycle_values()) {
    for (auto on : cell_dtx_drx_helper::valid_on_duration_ms_values()) {
      if (on >= cycle) {
        continue;
      }
      EXPECT_TRUE(cell_dtx_drx_helper::validate(make_pattern(cycle, cycle - 1ms, on)).has_value())
          << "cycle=" << cycle.count() << " on=" << on.count();
    }
  }
  for (unsigned sub_ms = 1; sub_ms != 32; ++sub_ms) {
    EXPECT_TRUE(
        cell_dtx_drx_helper::validate(make_pattern(10ms, 0ms, cell_dtx_drx_duration{sub_ms}, cell_dtx_drx_duration{31}))
            .has_value());
  }
}

TEST(cell_dtx_drx_validation_test, out_of_range_values_are_rejected)
{
  // Cycle not in the list.
  EXPECT_FALSE(cell_dtx_drx_helper::validate(make_pattern(30ms, 0ms, 8ms)).has_value());
  // Start offset at the cycle.
  EXPECT_FALSE(cell_dtx_drx_helper::validate(make_pattern(40ms, 40ms, 8ms)).has_value());
  // On-durations that cannot be signalled.
  EXPECT_FALSE(cell_dtx_drx_helper::validate(make_pattern(40ms, 0ms, 7ms)).has_value());
  EXPECT_FALSE(cell_dtx_drx_helper::validate(make_pattern(40ms, 0ms, cell_dtx_drx_duration{0})).has_value());
  EXPECT_FALSE(cell_dtx_drx_helper::validate(make_pattern(40ms, 0ms, cell_dtx_drx_duration{33})).has_value());
  // Slot offset above 31/32 ms.
  EXPECT_FALSE(cell_dtx_drx_helper::validate(make_pattern(40ms, 0ms, 8ms, cell_dtx_drx_duration{32})).has_value());
}

TEST(cell_dtx_drx_validation_test, pattern_without_non_active_period_is_rejected)
{
  EXPECT_FALSE(cell_dtx_drx_helper::validate(make_pattern(10ms, 0ms, 10ms)).has_value());
  // The slot offset pushes the end of the on-duration to the next cycle start.
  EXPECT_FALSE(cell_dtx_drx_helper::validate(
                   make_pattern(10ms, 0ms, cell_dtx_drx_duration{31 * 10 + 1}, cell_dtx_drx_duration{31}))
                   .has_value());
  EXPECT_TRUE(cell_dtx_drx_helper::validate(make_pattern(10ms, 0ms, 8ms, cell_dtx_drx_duration{31})).has_value());
}

TEST(cell_dtx_drx_validation_test, type_helpers)
{
  EXPECT_TRUE(cell_dtx_drx_helper::is_dtx_configured(make_pattern(40ms, 0ms, 8ms, {}, cell_dtx_drx_type::dtx)));
  EXPECT_FALSE(cell_dtx_drx_helper::is_drx_configured(make_pattern(40ms, 0ms, 8ms, {}, cell_dtx_drx_type::dtx)));
  EXPECT_FALSE(cell_dtx_drx_helper::is_dtx_configured(make_pattern(40ms, 0ms, 8ms, {}, cell_dtx_drx_type::drx)));
  EXPECT_TRUE(cell_dtx_drx_helper::is_drx_configured(make_pattern(40ms, 0ms, 8ms, {}, cell_dtx_drx_type::drx)));
  EXPECT_TRUE(cell_dtx_drx_helper::is_dtx_configured(make_pattern(40ms, 0ms, 8ms)));
  EXPECT_TRUE(cell_dtx_drx_helper::is_drx_configured(make_pattern(40ms, 0ms, 8ms)));
}

TEST(cell_dtx_drx_active_period_test, millisecond_on_duration_at_15khz)
{
  const auto cfg = make_pattern(40ms, 5ms, 8ms);

  // [(SFN x 10) + subframe] mod 40 = 5 starts an 8 ms Active Period: subframes 5 to 12 of each 40 ms cycle.
  EXPECT_FALSE(cell_dtx_drx_helper::is_in_active_period(cfg, make_slot(0, 0, 4)));
  EXPECT_TRUE(cell_dtx_drx_helper::is_in_active_period(cfg, make_slot(0, 0, 5)));
  EXPECT_TRUE(cell_dtx_drx_helper::is_in_active_period(cfg, make_slot(0, 1, 2)));
  EXPECT_FALSE(cell_dtx_drx_helper::is_in_active_period(cfg, make_slot(0, 1, 3)));
  EXPECT_FALSE(cell_dtx_drx_helper::is_in_active_period(cfg, make_slot(0, 4, 4)));
  EXPECT_TRUE(cell_dtx_drx_helper::is_in_active_period(cfg, make_slot(0, 4, 5)));
  EXPECT_TRUE(cell_dtx_drx_helper::is_in_active_period(cfg, make_slot(0, 1020, 9)));
}

TEST(cell_dtx_drx_active_period_test, slot_offset_delays_the_on_duration_at_30khz)
{
  // The timer starts 16/32 ms into the subframe and runs for 1 ms, i.e. from 0.5 ms to 1.5 ms.
  const auto cfg = make_pattern(20ms, 0ms, 1ms, cell_dtx_drx_duration{16});

  EXPECT_FALSE(cell_dtx_drx_helper::is_in_active_period(cfg, make_slot(1, 0, 0, 0)));
  EXPECT_TRUE(cell_dtx_drx_helper::is_in_active_period(cfg, make_slot(1, 0, 0, 1)));
  EXPECT_TRUE(cell_dtx_drx_helper::is_in_active_period(cfg, make_slot(1, 0, 1, 0)));
  EXPECT_FALSE(cell_dtx_drx_helper::is_in_active_period(cfg, make_slot(1, 0, 1, 1)));
  EXPECT_TRUE(cell_dtx_drx_helper::is_in_active_period(cfg, make_slot(1, 2, 0, 1)));
}

TEST(cell_dtx_drx_active_period_test, sub_millisecond_on_duration_at_120khz)
{
  // 120 kHz slots last 4/32 ms, so an 8/32 ms on-duration covers two slots.
  const auto cfg = make_pattern(10ms, 3ms, cell_dtx_drx_duration{8});

  unsigned nof_active = 0;
  for (unsigned slot = 0; slot != 8; ++slot) {
    nof_active += cell_dtx_drx_helper::is_in_active_period(cfg, make_slot(3, 7, 3, slot)) ? 1 : 0;
  }
  EXPECT_EQ(nof_active, 2U);
  EXPECT_TRUE(cell_dtx_drx_helper::is_in_active_period(cfg, make_slot(3, 7, 3, 1)));
  EXPECT_FALSE(cell_dtx_drx_helper::is_in_active_period(cfg, make_slot(3, 7, 3, 2)));
}

TEST(cell_dtx_drx_active_period_test, active_period_crosses_the_hyper_frame_boundary)
{
  // The cycle starts in subframe 10235, so the Active Period continues past SFN 1023 into SFN 0.
  const auto cfg = make_pattern(10240ms, 10235ms, 10ms);

  EXPECT_FALSE(cell_dtx_drx_helper::is_in_active_period(cfg, make_slot(0, 1023, 4)));
  EXPECT_TRUE(cell_dtx_drx_helper::is_in_active_period(cfg, make_slot(0, 1023, 5)));
  EXPECT_TRUE(cell_dtx_drx_helper::is_in_active_period(cfg, make_slot(0, 1023, 9)));
  EXPECT_TRUE(cell_dtx_drx_helper::is_in_active_period(cfg, make_slot(0, 0, 0)));
  EXPECT_TRUE(cell_dtx_drx_helper::is_in_active_period(cfg, make_slot(0, 0, 4)));
  EXPECT_FALSE(cell_dtx_drx_helper::is_in_active_period(cfg, make_slot(0, 0, 5)));
}

TEST(cell_dtx_drx_active_period_test, cycle_not_dividing_the_hyper_frame)
{
  // 10240 is not a multiple of 60: the last cycle of the hyper frame starts in subframe 10200 and the next one starts
  // 40 ms later, in SFN 0. The earlier Active Period, delayed by the slot offset, still covers the start of SFN 0.
  const auto cfg = make_pattern(60ms, 0ms, 50ms, cell_dtx_drx_duration{31});

  EXPECT_TRUE(cell_dtx_drx_helper::is_in_active_period(cfg, make_slot(0, 1020, 1)));
  EXPECT_TRUE(cell_dtx_drx_helper::is_in_active_period(cfg, make_slot(0, 1023, 9)));
  // Covered only by the Active Period that started in subframe 10200.
  EXPECT_TRUE(cell_dtx_drx_helper::is_in_active_period(cfg, make_slot(0, 0, 0)));
  EXPECT_TRUE(cell_dtx_drx_helper::is_in_active_period(cfg, make_slot(0, 5, 0)));
  EXPECT_FALSE(cell_dtx_drx_helper::is_in_active_period(cfg, make_slot(0, 5, 1)));
  EXPECT_FALSE(cell_dtx_drx_helper::is_in_active_period(cfg, make_slot(0, 5, 9)));
}

TEST(cell_dtx_drx_active_period_test, matches_brute_force_timer_model)
{
  // Runs the onDurationTimer as written in TS 38.321, Section 5.34, over two hyper frames and compares slot by slot.
  // Time is counted in 1/32 ms from the start of the first hyper frame.
  const unsigned numerology     = 1;
  const unsigned ticks_per_slot = 32U >> numerology;
  const unsigned slots_per_hfn  = slot_point{numerology, 0}.nof_slots_per_hyper_system_frame();

  for (const auto& cfg : {make_pattern(60ms, 17ms, 20ms, cell_dtx_drx_duration{9}),
                          make_pattern(70ms, 69ms, 1ms, cell_dtx_drx_duration{31}),
                          make_pattern(32ms, 0ms, cell_dtx_drx_duration{5}, cell_dtx_drx_duration{20}),
                          make_pattern(20ms, 19ms, 10ms),
                          make_pattern(60ms, 0ms, 50ms, cell_dtx_drx_duration{31})}) {
    // Instants at which the timer is (re)started: cellDTX-DRX-SlotOffset after each subframe meeting the condition.
    std::vector<long> timer_starts;
    for (unsigned sf = 0; sf != 2 * 10240; ++sf) {
      if ((sf % 10240) % cfg.cycle.count() == static_cast<unsigned>(cfg.start_offset.count())) {
        timer_starts.push_back(static_cast<long>(sf) * 32 + cfg.slot_offset.count());
      }
    }

    size_t next_start = 0;
    long   last_start = -1;
    for (unsigned i = 0; i != 2 * slots_per_hfn; ++i) {
      const long now = static_cast<long>(i) * ticks_per_slot;
      while (next_start != timer_starts.size() and timer_starts[next_start] <= now) {
        last_start = timer_starts[next_start++];
      }
      // In the first hyper frame, a start from the end of the previous (not simulated) hyper frame can still be
      // running, so only compare once the model has seen a full cycle.
      if (now < cfg.cycle.count() * 32L) {
        continue;
      }
      // A restart extends the timer, so it runs while the most recent start is less than the on-duration ago.
      const bool expected_active = last_start >= 0 and now < last_start + static_cast<long>(cfg.on_duration.count());
      ASSERT_EQ(cell_dtx_drx_helper::is_in_active_period(cfg, slot_point{numerology, i % slots_per_hfn}),
                expected_active)
          << "slot " << i << " cycle=" << cfg.cycle.count();
    }
  }
}

TEST(cell_dtx_drx_active_period_test, active_slot_ratio)
{
  // 40 divides 10240, so exactly 8 of every 40 ms are active.
  EXPECT_DOUBLE_EQ(cell_dtx_drx_helper::active_slot_ratio(make_pattern(40ms, 0ms, 8ms), subcarrier_spacing::kHz15),
                   0.2);
  EXPECT_DOUBLE_EQ(cell_dtx_drx_helper::active_slot_ratio(make_pattern(40ms, 0ms, 8ms), subcarrier_spacing::kHz30),
                   0.2);
  // 170 full 60 ms cycles plus a 40 ms one, each with 6 active subframes.
  EXPECT_DOUBLE_EQ(cell_dtx_drx_helper::active_slot_ratio(make_pattern(60ms, 0ms, 6ms), subcarrier_spacing::kHz15),
                   171.0 * 6 / 10240);
}
