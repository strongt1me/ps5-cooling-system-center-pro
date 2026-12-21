// ps5cc - Tests for the older copies of the app that the update also replaces.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ps5cc/self_copies.hpp"

#include <cstddef>
#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace
{

using hui::ps5cc::any_autoloader;
using hui::ps5cc::any_local;
using hui::ps5cc::copies_body;
using hui::ps5cc::copies_for_update;
using hui::ps5cc::copies_pending;
using hui::ps5cc::copies_scanned;
using hui::ps5cc::copy_detail;
using hui::ps5cc::copy_ids;
using hui::ps5cc::copy_line;
using hui::ps5cc::read_self_copies;
using hui::ps5cc::SelfCopy;
using hui::ps5cc::SelfUpdate;

// The answer of GET /api/v1/update as selfupdate.c writes it (only the copies' fields).
const char *const kAnswer = R"json({
  "current": "2.15.2", "latest": "2.16.0",
  "copies": [
    {"id": "/mnt/usb0/ps5_autoloader/PS5_Cooling_System_Center_v2.15.2.elf", "kind": "autoloader",
     "place": "USB-Stick usb0", "dir": "/mnt/usb0/ps5_autoloader",
     "name": "PS5_Cooling_System_Center_v2.15.2.elf", "version": "2.15.2", "line": 2,
     "rename": true, "new_name": "PS5_Cooling_System_Center_v2.16.0.elf", "slot": "",
     "declined": false},
    {"id": "/data/ps5_autoloader/cooling.elf", "kind": "autoloader", "place": "Daten der Konsole",
     "dir": "/data/ps5_autoloader", "name": "cooling.elf", "version": "2.14.0", "line": 0,
     "rename": false, "new_name": "cooling.elf", "slot": "", "declined": true},
    {"id": "pldmgr:repo/ps5-cooling-system-center-pro@1a2b3c", "kind": "pldmgr",
     "place": "Payload Manager", "dir": "", "name": "", "version": "2.15.2", "line": 0,
     "rename": false, "new_name": "", "slot": "repo/ps5-cooling-system-center-pro@1a2b3c",
     "declined": false},
    {"kind": "autoloader", "place": "ohne Kennung"}
  ],
  "copies_target": "2.16.0", "copies_pending": false, "copies_scanning": true,
  "copies_job": {"state": "failed", "seq": 3, "at": 1766300000, "text": "", "done": 0, "total": 0,
                 "message": "Nicht ersetzt: Payload Manager (busy)"},
  "self_size": 26903584, "self_kept": true
})json";

SelfUpdate parsed(const std::string &json)
{
    SelfUpdate u;
    u.current = "2.15.2";
    u.latest = "2.16.0";
    read_self_copies(json, u);
    return u;
}

TEST(Ps5ccSelfCopies, ReadsEveryField)
{
    const SelfUpdate u = parsed(kAnswer);
    ASSERT_EQ(u.copies.size(), 3U); // the entry without an id is no copy
    const SelfCopy &usb = u.copies[0];
    EXPECT_EQ(usb.id, "/mnt/usb0/ps5_autoloader/PS5_Cooling_System_Center_v2.15.2.elf");
    EXPECT_EQ(usb.kind, "autoloader");
    EXPECT_EQ(usb.place, "USB-Stick usb0");
    EXPECT_EQ(usb.dir, "/mnt/usb0/ps5_autoloader");
    EXPECT_EQ(usb.version, "2.15.2");
    EXPECT_EQ(usb.line, 2);
    EXPECT_TRUE(usb.rename);
    EXPECT_EQ(usb.new_name, "PS5_Cooling_System_Center_v2.16.0.elf");
    EXPECT_FALSE(usb.declined);
    EXPECT_TRUE(u.copies[1].declined);
    EXPECT_EQ(u.copies[2].slot, "repo/ps5-cooling-system-center-pro@1a2b3c");
    EXPECT_EQ(u.copies_target, "2.16.0");
    EXPECT_FALSE(u.copies_pending);
    EXPECT_TRUE(u.copies_scanning);
    EXPECT_EQ(u.copies_job.state, "failed");
    EXPECT_DOUBLE_EQ(u.copies_job.seq, 3.0);
    EXPECT_DOUBLE_EQ(u.copies_job.at, 1766300000.0);
    EXPECT_EQ(u.copies_job.message, "Nicht ersetzt: Payload Manager (busy)");
    EXPECT_DOUBLE_EQ(u.self_size, 26903584.0);
    EXPECT_TRUE(u.self_kept);
}

TEST(Ps5ccSelfCopies, AnAnswerWithoutCopiesIsIdle)
{
    const SelfUpdate u = parsed(R"({"current": "2.15.2"})");
    EXPECT_TRUE(u.copies.empty());
    EXPECT_EQ(u.copies_job.state, "idle");
    EXPECT_FALSE(u.copies_pending);
    EXPECT_DOUBLE_EQ(u.self_size, 0.0);
}

TEST(Ps5ccSelfCopies, NoObjectLeavesTheCopiesAlone)
{
    SelfUpdate u = parsed(kAnswer);
    read_self_copies("not json", u);
    read_self_copies("[1, 2]", u);
    EXPECT_EQ(u.copies.size(), 3U);
}

TEST(Ps5ccSelfCopies, TheUpdateListsOnlyCopiesFoundForItsVersion)
{
    SelfUpdate u = parsed(kAnswer);
    EXPECT_EQ(copies_for_update(u).size(), 3U); // the declined one too: the question decides anew
    u.copies_target = "2.15.2";                 // a search for the running version
    EXPECT_TRUE(copies_for_update(u).empty());
    u.latest.clear();
    u.copies_target.clear();
    EXPECT_TRUE(copies_for_update(u).empty());
}

TEST(Ps5ccSelfCopies, TheUpdateWindowWaitsForTheSearchOfItsVersion)
{
    SelfUpdate u = parsed(kAnswer);
    EXPECT_FALSE(copies_scanned(u)); // the answer says a search runs
    u.copies_scanning = false;
    EXPECT_TRUE(copies_scanned(u));
    u.copies_target = "2.15.2"; // the last search was for the running version: not yet
    EXPECT_FALSE(copies_scanned(u));
}

TEST(Ps5ccSelfCopies, TheRunningVersionAsksOnlyAboutUndecidedCopies)
{
    SelfUpdate u = parsed(kAnswer);
    EXPECT_TRUE(copies_pending(u).empty()); // the app does not ask (copies_pending false)
    u.copies_pending = true;
    EXPECT_TRUE(copies_pending(u).empty()); // found for 2.16.0, but 2.15.2 runs
    u.current = "2.16.0";
    const std::vector<SelfCopy> pending = copies_pending(u);
    ASSERT_EQ(pending.size(), 2U); // "Nicht ersetzen" for the console's copy
    EXPECT_EQ(pending[0].place, "USB-Stick usb0");
    EXPECT_EQ(pending[1].kind, "pldmgr");
    u.copies_job.state = "running";
    EXPECT_TRUE(copies_pending(u).empty());
}

TEST(Ps5ccSelfCopies, ACopyAddedByHandComesFromTheAppsSource)
{
    SelfUpdate u = parsed(kAnswer);
    EXPECT_FALSE(any_local(u.copies)); // an app before 21.12.2026 does not send the field
    u = parsed(R"json({"copies": [
      {"id": "pldmgr:local/ps5_cooling_system_center", "kind": "pldmgr", "place": "Payload Manager",
       "name": "PS5_Cooling_System_Center_v2.10.0.elf", "version": "2.10.0", "line": 17,
       "slot": "local/ps5_cooling_system_center", "local": true}]})json");
    ASSERT_EQ(u.copies.size(), 1U);
    EXPECT_TRUE(any_local(u.copies));
    EXPECT_FALSE(any_autoloader(u.copies)); // the app needs no file of its own for it
    EXPECT_EQ(copy_line(u.copies[0]), "Payload Manager \xC2\xB7 von Hand hinzugefügt, v2.10.0");
    EXPECT_EQ(copy_detail(u.copies[0], "2.16.0"),
              "wird durch v2.16.0 aus der Quelle der App ersetzt, gleicher Platz im Autoloader");
    u.copies[0].line = 0;
    EXPECT_EQ(copy_detail(u.copies[0], "2.16.0"),
              "wird durch v2.16.0 aus der Quelle der App ersetzt; steht dort nicht im Autoloader");
}

TEST(Ps5ccSelfCopies, LinesAreShortAndSplitAtTheDot)
{
    const SelfUpdate u = parsed(kAnswer);
    EXPECT_EQ(copy_line(u.copies[0]),
              "USB-Stick usb0 \xC2\xB7 PS5_Cooling_System_Center_v2.15.2.elf");
    EXPECT_EQ(copy_line(u.copies[1]), "Daten der Konsole \xC2\xB7 cooling.elf (v2.14.0)");
    EXPECT_EQ(copy_line(u.copies[2]),
              "Payload Manager \xC2\xB7 Kopie aus der Quelle der App, v2.15.2");
    SelfCopy longer = u.copies[1];
    longer.name = "eine_sehr_lange_Datei_mit_Ümlauten_und_noch_mehr_Text_v2.14.0.elf";
    const std::string line = copy_line(longer);
    EXPECT_LT(line.size(), std::string("Daten der Konsole \xC2\xB7 ").size() + 60U);
    EXPECT_NE(line.find("\xE2\x80\xA6"), std::string::npos);
    EXPECT_NE(line.find("v2.14.0.elf (v2.14.0)"), std::string::npos); // the end stays
}

TEST(Ps5ccSelfCopies, ACutNeverSplitsACharacter)
{
    SelfCopy c;
    c.kind = "autoloader";
    c.place = "Testordner";
    c.rename = true;
    // "ä" (2 bytes) at every place around the cut points
    for (int shift = 0; shift < 4; ++shift)
    {
        c.name = std::string(static_cast<std::size_t>(20 + shift), 'a') +
                 "\xC3\xA4\xC3\xA4\xC3\xA4\xC3\xA4\xC3\xA4\xC3\xA4\xC3\xA4\xC3\xA4\xC3\xA4"
                 "\xC3\xA4\xC3\xA4\xC3\xA4\xC3\xA4\xC3\xA4\xC3\xA4\xC3\xA4.elf";
        const std::string line = copy_line(c);
        for (std::size_t i = 0; i + 1 < line.size(); ++i)
        {
            const auto lead = static_cast<unsigned char>(line[i]);
            if (lead == 0xC3U)
                EXPECT_EQ(static_cast<unsigned char>(line[i + 1]) & 0xC0U, 0x80U) << line;
        }
        const auto first = static_cast<unsigned char>(line[line.find("\xE2\x80\xA6") + 3]);
        EXPECT_NE(first & 0xC0U, 0x80U) << line;
    }
}

TEST(Ps5ccSelfCopies, KindsAndIds)
{
    const SelfUpdate u = parsed(kAnswer);
    EXPECT_TRUE(any_autoloader(u.copies));
    const std::vector<SelfCopy> manager(u.copies.begin() + 2, u.copies.end());
    EXPECT_FALSE(any_autoloader(manager));
    const std::vector<std::string> ids = copy_ids(u.copies);
    ASSERT_EQ(ids.size(), 3U);
    EXPECT_EQ(ids[2], "pldmgr:repo/ps5-cooling-system-center-pro@1a2b3c");
}

TEST(Ps5ccSelfCopies, TheLineUnderTheBoxSaysWhatHappensToAutoloadTxt)
{
    SelfUpdate u = parsed(kAnswer);
    EXPECT_EQ(copy_detail(u.copies[0], "2.16.0"), "autoload.txt: Zeile 2 bekommt den neuen Namen");
    EXPECT_EQ(copy_detail(u.copies[1], "2.16.0"),
              "steht nicht in autoload.txt, wird also nicht geladen");
    u.copies[1].line = 3;
    EXPECT_EQ(copy_detail(u.copies[1], "2.16.0"), "autoload.txt bleibt, wie sie ist (Zeile 3)");
    EXPECT_EQ(copy_detail(u.copies[2], "2.16.0"),
              "Der Payload Manager lädt v2.16.0 selbst und prüft die Prüfsumme");
}

TEST(Ps5ccSelfCopies, TheBodiesNameTheCopies)
{
    EXPECT_EQ(copies_body("install", {"/a \"b\".elf", "pldmgr:repo/x"}, {}),
              R"({"action":"install","copies":["/a \"b\".elf","pldmgr:repo/x"]})");
    // every box unticked: an empty list, so the new version replaces nothing and asks nothing
    EXPECT_EQ(copies_body("install", {}, {}), R"({"action":"install","copies":[]})");
    EXPECT_EQ(copies_body("copies_replace", {"/b.elf"}, {}),
              R"({"action":"copies_replace","copies":["/b.elf"]})");
    // the unticked ones of "Ersetzen" are declined
    EXPECT_EQ(copies_body("copies_replace", {"/b.elf"}, {"pldmgr:repo/x"}),
              R"({"action":"copies_replace","copies":["/b.elf"],"skip":["pldmgr:repo/x"]})");
    // the update names the unticked ones too: only those stay, a copy not shown is asked about
    EXPECT_EQ(copies_body("install", {"/b.elf"}, {"/c.elf"}),
              R"({"action":"install","copies":["/b.elf"],"skip":["/c.elf"]})");
    // "Nicht ersetzen" names the copies shown; without any, all of the last search
    EXPECT_EQ(copies_body("copies_skip", {"/a.elf"}, {"/c.elf"}),
              R"({"action":"copies_skip","copies":["/a.elf"]})");
    EXPECT_EQ(copies_body("copies_skip", {}, {}), R"({"action":"copies_skip"})");
}

} // namespace
