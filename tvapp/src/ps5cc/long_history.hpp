// ps5cc - The long-term history as the page Kühlung -> Verlauf draws it: steps of a few minutes,
// the highest reading of each, and the gaps where the console was off.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The app keeps one reading a minute for up to 24 hours (GET /api/v1/history, src/history.c). A
// cursor that walks 1440 points one by one would take minutes from one end to the other, so the
// page shows at most `max_steps` steps; each holds the highest reading inside it (the peaks the
// page names must be on the curve). A step without a reading is a gap (NaN, the chart breaks
// there). More than five minutes between two readings is a pause of the console - sleep or off -
// counted as the browser counts it (web/app.js, loadHistory). No OpenGL here: the unit tests use
// it.

#pragma once

#include "ps5cc/data.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <vector>

namespace hui::ps5cc
{

struct HistoryChart
{
    std::int64_t first_ms = 0; // the first reading
    std::int64_t last_ms = 0;  // the last one
    int step_min = 1;          // minutes a step covers
    int gaps = 0;              // pauses of more than five minutes between two readings
    int readings = 0;
    std::vector<std::int64_t> step_ms; // where each step begins
    std::vector<float> cpu;            // the highest reading of each step, NaN = none
    std::vector<float> soc;
};

inline HistoryChart history_chart(const LongHistory &h, int max_steps = 144)
{
    HistoryChart c;
    const std::size_t n = std::min({h.t_ms.size(), h.cpu_c.size(), h.soc_c.size()});
    c.readings = static_cast<int>(n);
    if (n == 0 || max_steps <= 0)
        return c;
    c.first_ms = h.t_ms.front();
    c.last_ms = std::max(h.t_ms[n - 1], c.first_ms);
    for (std::size_t i = 1; i < n; ++i)
    {
        if (h.t_ms[i] - h.t_ms[i - 1] > 5 * 60000)
            ++c.gaps;
    }
    const std::int64_t span_min = (c.last_ms - c.first_ms) / 60000 + 1;
    c.step_min = static_cast<int>(std::max<std::int64_t>(
        1, (span_min + max_steps - 1) / static_cast<std::int64_t>(max_steps)));
    const std::int64_t step_ms = static_cast<std::int64_t>(c.step_min) * 60000;
    const int steps = static_cast<int>((c.last_ms - c.first_ms) / step_ms + 1);
    const float none = std::numeric_limits<float>::quiet_NaN();
    c.cpu.assign(static_cast<std::size_t>(steps), none);
    c.soc.assign(static_cast<std::size_t>(steps), none);
    for (int i = 0; i < steps; ++i)
        c.step_ms.push_back(c.first_ms + static_cast<std::int64_t>(i) * step_ms);
    const auto keep_high = [](float &slot, int value)
    {
        if (value < 0)
            return; // no reading of this sensor
        const float v = static_cast<float>(value);
        if (!(slot >= v)) // NaN or lower
            slot = v;
    };
    for (std::size_t i = 0; i < n; ++i)
    {
        const std::int64_t at = (h.t_ms[i] - c.first_ms) / step_ms;
        if (at < 0 || at >= steps)
            continue; // out of order: the app sorts its list, a reading here would be a fault
        keep_high(c.cpu[static_cast<std::size_t>(at)], h.cpu_c[i]);
        keep_high(c.soc[static_cast<std::size_t>(at)], h.soc_c[i]);
    }
    return c;
}

} // namespace hui::ps5cc
