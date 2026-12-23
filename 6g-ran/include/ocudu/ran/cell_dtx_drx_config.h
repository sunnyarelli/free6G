// SPDX-FileCopyrightText: Copyright (C) 2026 OCUDU contributors
// SPDX-License-Identifier: BSD-3-Clause-Open-MPI
// Portions of this file may implement 3GPP specifications, which may be subject to additional licensing requirements.

#pragma once

#include "ocudu/adt/expected.h"
#include "ocudu/adt/span.h"
#include "ocudu/ran/slot_point.h"
#include "ocudu/ran/subcarrier_spacing.h"
#include <chrono>
#include <cstdint>
#include <string>

namespace ocudu {

/// Duration expressed in units of 1/32 ms, the granularity of the cell DTX/DRX timers in TS 38.331.
using cell_dtx_drx_duration = std::chrono::duration<unsigned, std::ratio<1, 32000>>;

/// Parts of cell-level energy saving controlled by the pattern. See "cellDTX-DRX-ConfigType" in TS 38.331.
enum class cell_dtx_drx_type : uint8_t {
  /// Only cell DTX: the UE need not monitor PDCCH outside the Active Period.
  dtx,
  /// Only cell DRX: the UE does not send SR, configured grant PUSCH or CSI on PUCCH outside the Active Period.
  drx,
  /// Both cell DTX and cell DRX.
  dtx_drx
};

/// \brief Periodic cell DTX/DRX pattern of a serving cell (Rel-18 network energy saving).
///
/// Maps onto \e CellDTX-DRX-Config-r18 in TS 38.331. The Active Period follows TS 38.321, Section 5.34: the
/// onDurationTimer starts cellDTX-DRX-SlotOffset after the beginning of every subframe satisfying
/// [(SFN x 10) + subframe number] modulo cycle = start_offset.
struct cell_dtx_drx_config {
  /// Whether cell DTX, cell DRX or both are configured.
  cell_dtx_drx_type type = cell_dtx_drx_type::dtx_drx;
  /// Pattern period. See "cellDTX-DRX-CycleStartOffset". Values: {10, 20, 32, 40, 60, 64, 70, 80, 128, 160, 256, 320,
  /// 512, 640, 1024, 1280, 2048, 2560, 5120, 10240} ms.
  std::chrono::milliseconds cycle{40};
  /// Subframe where the cycle starts. Values: {0, ..., cycle - 1} ms.
  std::chrono::milliseconds start_offset{0};
  /// Active duration at the beginning of each cycle. See "cellDTX-DRX-onDurationTimer". Values: {1, ..., 31}/32 ms, or
  /// {1, 2, 3, 4, 5, 6, 8, 10, 20, 30, 40, 50, 60, 80, 100, 200, 300, 400, 500, 600, 800, 1000, 1200, 1600} ms.
  cell_dtx_drx_duration on_duration{std::chrono::milliseconds{8}};
  /// Delay before the onDurationTimer starts. See "cellDTX-DRX-SlotOffset". Values: {0, ..., 31}/32 ms.
  cell_dtx_drx_duration slot_offset{0};
  /// Initial activation status. See "cellDTX-DRX-ActivationStatus".
  bool activated = true;

  bool operator==(const cell_dtx_drx_config& other) const
  {
    return type == other.type and cycle == other.cycle and start_offset == other.start_offset and
           on_duration == other.on_duration and slot_offset == other.slot_offset and activated == other.activated;
  }
  bool operator!=(const cell_dtx_drx_config& other) const { return not(*this == other); }
};

namespace cell_dtx_drx_helper {

/// Valid cycle values as per TS 38.331, "cellDTX-DRX-CycleStartOffset".
span<const std::chrono::milliseconds> valid_cycle_values();

/// Valid millisecond onDurationTimer values as per TS 38.331, "cellDTX-DRX-onDurationTimer".
span<const std::chrono::milliseconds> valid_on_duration_ms_values();

/// Whether \c d is a value \e cellDTX-DRX-onDurationTimer can signal.
bool is_valid_on_duration(cell_dtx_drx_duration d);

/// \brief Checks the pattern against the value ranges of TS 38.331.
///
/// Also rejects patterns whose Active Period covers the whole cycle, since they save nothing.
error_type<std::string> validate(const cell_dtx_drx_config& cfg);

/// Whether the pattern configures cell DTX.
inline bool is_dtx_configured(const cell_dtx_drx_config& cfg)
{
  return cfg.type == cell_dtx_drx_type::dtx or cfg.type == cell_dtx_drx_type::dtx_drx;
}

/// Whether the pattern configures cell DRX.
inline bool is_drx_configured(const cell_dtx_drx_config& cfg)
{
  return cfg.type == cell_dtx_drx_type::drx or cfg.type == cell_dtx_drx_type::dtx_drx;
}

/// \brief Whether the slot starts inside the Active Period of the pattern, as per TS 38.321, Section 5.34.
///
/// The activation status is not considered here. The pattern must have passed \c validate.
bool is_in_active_period(const cell_dtx_drx_config& cfg, slot_point slot);

/// \brief Fraction of slots of a full hyper frame (1024 radio frames) that fall in the Active Period.
///
/// Gives an upper bound on how much UE-specific transmission (cell DTX) or reception (cell DRX) time stays enabled.
double active_slot_ratio(const cell_dtx_drx_config& cfg, subcarrier_spacing scs);

} // namespace cell_dtx_drx_helper

} // namespace ocudu
