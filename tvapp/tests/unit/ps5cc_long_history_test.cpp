// ps5cc - Tests for the long-term history as the page Kühlung -> Verlauf draws it.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ps5cc/long_history.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>

namespace
{

using hui::ps5cc::history_chart;
using hui::ps5cc::HistoryChart;
using hui::ps5cc::LongHistory;

constexpr std::int64_t kMin = 60000;
constexpr std::int64_t kStart = 1796000000000; // some day in 2026

void add(LongHistory &h, std::int64_t minute, int cpu, int soc)
{
    h.t_ms.push_back(kStart + minute * kMin);
    h.cpu_c.push_back(cpu);
    h.soc_c.push_back(soc);
    h.fan_pct.push_back(40);
}

TEST(Ps5ccLongHistory, NothingRecordedIsAnEmptyChart)
{
    const HistoryChart c = history_chart(LongHistory());
    EXPECT_EQ(c.readings, 0);
    EXPECT_TRUE(c.cpu.empty());
    EXPECT_TRUE(c.step_ms.empty());
}

TEST(Ps5ccLongHistory, AShortRecordingKeepsEveryMinute)
{
    LongHistory h;
    for (int m = 0; m < 30; ++m)
        add(h, m, 60 + m % 5, 55);
    const HistoryChart c = history_chart(h);
    EXPECT_EQ(c.step_min, 1);
    ASSERT_EQ(c.cpu.size(), 30u);
    EXPECT_FLOAT_EQ(c.cpu[4], 64.0f);
    EXPECT_EQ(c.gaps, 0);
    EXPECT_EQ(c.step_ms[3], kStart + 3 * kMin);
}

TEST(Ps5ccLongHistory, ADayBecomesTenMinuteStepsWithTheirHighestReading)
{
    LongHistory h;
    for (int m = 0; m < 1440; ++m)
        add(h, m, m == 125 ? 88 : 62, 58);
    const HistoryChart c = history_chart(h);
    EXPECT_EQ(c.step_min, 10);
    ASSERT_EQ(c.cpu.size(), 144u);
    EXPECT_FLOAT_EQ(c.cpu[12], 88.0f); // the peak stays on the curve
    EXPECT_FLOAT_EQ(c.cpu[13], 62.0f);
    EXPECT_EQ(c.readings, 1440);
}

TEST(Ps5ccLongHistory, APauseOfTheConsoleIsAGap)
{
    LongHistory h;
    for (int m = 0; m < 20; ++m)
        add(h, m, 65, 60);
    for (int m = 80; m < 100; ++m) // an hour asleep
        add(h, m, 70, 61);
    add(h, 100, -1, 62); // a reading without the processor
    const HistoryChart c = history_chart(h);
    EXPECT_EQ(c.gaps, 1);
    EXPECT_EQ(c.step_min, 1);
    ASSERT_EQ(c.cpu.size(), 101u);
    EXPECT_FALSE(std::isnan(c.cpu[19]));
    EXPECT_TRUE(std::isnan(c.cpu[20]));
    EXPECT_TRUE(std::isnan(c.cpu[79]));
    EXPECT_FALSE(std::isnan(c.cpu[80]));
    EXPECT_TRUE(std::isnan(c.cpu[100]));
    EXPECT_FLOAT_EQ(c.soc[100], 62.0f);
}

} // namespace
