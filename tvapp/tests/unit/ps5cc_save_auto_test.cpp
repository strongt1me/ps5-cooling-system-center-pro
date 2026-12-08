// ps5cc - Tests for what the "keep" of the automatic backup takes away at the next backups.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ps5cc/save_auto.hpp"

#include <gtest/gtest.h>

namespace
{

using hui::ps5cc::auto_gone;
using hui::ps5cc::auto_losses;
using hui::ps5cc::auto_series;
using hui::ps5cc::auto_total_gone;
using hui::ps5cc::AutoSeries;
using hui::ps5cc::SaveBackup;
using hui::ps5cc::SaveTitle;

SaveBackup backup(const char *kind, const char *mount, std::vector<const char *> ids,
                  bool here = true)
{
    SaveBackup b;
    b.kind = kind;
    b.mount = mount;
    b.this_console = here;
    for (const char *id : ids)
    {
        SaveTitle t;
        t.id = id;
        t.name = std::string("Spiel ") + id;
        b.titles.push_back(t);
    }
    return b;
}

TEST(Ps5ccSaveAuto, TheNewBackupCountsAsOneOfTheKept)
{
    EXPECT_EQ(auto_gone(4, 3), 2); // 4 there, 1 new, 3 stay
    EXPECT_EQ(auto_gone(2, 3), 0);
    EXPECT_EQ(auto_gone(3, 3), 1);
    EXPECT_EQ(auto_gone(9, 0), 0); // 0 = all stay
    EXPECT_EQ(auto_gone(0, 1), 0);
}

TEST(Ps5ccSaveAuto, CountsOnlyAutomaticOnesOfThisConsoleWithOneGame)
{
    std::vector<SaveBackup> list = {
        backup("auto", "/mnt/usb0", {"PPSA01325"}),
        backup("auto", "/mnt/usb0", {"PPSA01325", "PPSA01325"}), // two accounts, one game
        backup("auto", "/mnt/usb0", {"PPSA01325"}, false),       // another console
        backup("backup", "/mnt/usb0", {"PPSA01325"}),            // by hand
        backup("undo", "/mnt/usb0", {"PPSA01325"}),
        backup("auto", "/mnt/usb0", {"PPSA01325", "PPSA04311"}), // two games: never thinned out
        backup("auto", "/user", {"PPSA01325"}),                  // another drive
    };
    const std::vector<AutoSeries> s = auto_series(list);
    ASSERT_EQ(s.size(), 2u);
    EXPECT_EQ(s[0].mount, "/mnt/usb0");
    EXPECT_EQ(s[0].id, "PPSA01325");
    EXPECT_EQ(s[0].count, 2);
    EXPECT_EQ(s[1].mount, "/user");
    EXPECT_EQ(s[1].count, 1);
}

TEST(Ps5ccSaveAuto, ProsperoEdenIsOneSeries)
{
    std::vector<SaveBackup> list = {backup("auto", "/mnt/usb0", {"PPSA99008"}),
                                    backup("auto", "/mnt/usb0", {"PPSA99016"})};
    const std::vector<AutoSeries> s = auto_series(list);
    ASSERT_EQ(s.size(), 1u);
    EXPECT_EQ(s[0].id, "PPSA99008");
    EXPECT_EQ(s[0].count, 2);
}

TEST(Ps5ccSaveAuto, LossesOnlyOnTheTarget)
{
    std::vector<SaveBackup> list;
    for (int i = 0; i < 5; ++i)
        list.push_back(backup("auto", "/mnt/usb0", {"PPSA01325"}));
    for (int i = 0; i < 2; ++i)
        list.push_back(backup("auto", "/mnt/usb0", {"PPSA04311"}));
    for (int i = 0; i < 6; ++i)
        list.push_back(backup("auto", "/user", {"PPSA01325"}));
    const std::vector<AutoSeries> s = auto_series(list);
    const std::vector<AutoSeries> loss = auto_losses(s, "/mnt/usb0", 2);
    ASSERT_EQ(loss.size(), 2u); // 5 -> 4 go, 2 -> 1 goes; the six on /user are not touched
    EXPECT_EQ(auto_total_gone(s, "/mnt/usb0", 2), 5);
    EXPECT_EQ(auto_total_gone(s, "/mnt/usb0", 10), 0);
    EXPECT_EQ(auto_total_gone(s, "/mnt/usb0", 0), 0);
    EXPECT_EQ(auto_total_gone(s, "/user", 1), 6);
    EXPECT_TRUE(auto_losses(s, "/mnt/ext0", 1).empty());
}

} // namespace
