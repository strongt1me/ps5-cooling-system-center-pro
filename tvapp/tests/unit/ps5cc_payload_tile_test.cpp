// ps5cc - Tests for the marks of payload tiles: the known payloads, the initials of the others.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ps5cc/payload_tile.hpp"

#include <gtest/gtest.h>

namespace
{

using hui::ps5cc::payload_tile;

TEST(Ps5ccPayloadTile, KnownPayloadsKeepTheirMark)
{
    EXPECT_EQ(payload_tile("ShadowMountPlus_1.7beta10.elf").label, "SM");
    EXPECT_EQ(payload_tile("etaHEN-2.0b.elf").label, "eH");
}

TEST(Ps5ccPayloadTile, OthersGetTheirInitials)
{
    EXPECT_EQ(payload_tile("my-tool_v1.2.elf").label, "MT");
    EXPECT_EQ(payload_tile("lonely.elf").label, "Lo");
    EXPECT_EQ(payload_tile("--.elf").label, "?");
}

// A name in Cyrillic or with an umlaut got "?", a second letter beyond ASCII half a character
// (review of 28.11.2026).
TEST(Ps5ccPayloadTile, LettersBeyondAsciiStayWhole)
{
    EXPECT_EQ(payload_tile("über-loader.elf").label, "ÜL");
    EXPECT_EQ(payload_tile("утилита.elf").label, "Ут");
    EXPECT_EQ(payload_tile("xй.elf").label, "Xй");
}

} // namespace
