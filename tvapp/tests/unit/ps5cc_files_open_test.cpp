// ps5cc - Tests of what a file of the file manager is for (21.12.2026): a payload started or added,
// a package looked at and installed, an image of an NTFS drive opened and closed.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ps5cc/files_search.hpp"
#include "ps5cc/pages.hpp"
#include "ps5cc_spy_source.hpp"
#include "ui/theme.hpp"

#include <gtest/gtest.h>

#include <memory>
#include <string>

namespace
{

using hui::Action;
using hui::Direction;
using namespace hui::ps5cc;
using hui::ps5cc::testing::SpySource;

// The files page fed by hand, with one file in /data under the cursor.
struct Rig
{
    explicit Rig(const std::string &file, const std::string &folder = "/data")
        : page(make_files_page())
    {
        set_keyboard_language("de"); // an earlier test may have left another
        spy.hold = {"files_open", "files_post"};
        page->init(hui::ui::themes()[0]);
        data = spy.now();
        data.fs_job = FsJob{}; // the tour of an earlier test may have left a job
        data.fs_open = FsOpen{};
        FsPlace usb;
        usb.label = "usb0";
        usb.path = "/mnt/usb0";
        data.fs_places = {usb};
        data.fs_bookmarks.clear();
        data.fs_list = FsList{};
        page->absorb(data);
        page->enter();
        run(0.5f);
        FsEntry e;
        e.name = file;
        e.type = "file";
        e.writable = true;
        data.fs_list.loaded = true;
        data.fs_list.seq = 1000;
        data.fs_list.path = folder;
        data.fs_list.parent = "/";
        data.fs_list.writable = true;
        data.fs_list.entries = {e};
        data.fs_list.total = 1;
        tell();
        nav(Direction::down); // over "Übergeordneter Ordner"
    }
    void tell()
    {
        page->absorb(data);
        run(0.1f);
    }
    void answer(const std::string &kind, bool ok, const std::string &code = {})
    {
        data.fs_open.kind = kind;
        data.fs_open.path = data.fs_list.path + "/" + data.fs_list.entries[0].name;
        data.fs_open.ok = ok;
        data.fs_open.code = code;
        ++data.fs_open.seq;
        tell();
        step(hui::InputFrame{}, 0.3f); // a menu that waits opens with the next frame
    }
    void run(float seconds)
    {
        for (int i = 0, n = static_cast<int>(seconds * 60.0f); i < n; ++i)
            page->update(1.0f / 60.0f);
    }
    void step(hui::InputFrame input, float seconds)
    {
        input.connected = true;
        page->handle(input, feedback);
        run(seconds);
    }
    void press(Action action)
    {
        hui::InputFrame input;
        input.pressed = input.held = hui::action_bit(action);
        step(input, 0.3f);
    }
    void nav(Direction direction)
    {
        hui::InputFrame input;
        input.nav = direction;
        step(input, 0.15f);
    }
    // The menu's row n (rows that cannot be chosen take no step), then X.
    void choose(int n)
    {
        press(Action::west);
        for (int i = 0; i < n; ++i)
            nav(Direction::down);
        press(Action::confirm);
    }
    std::string posted() const
    {
        return spy.last("files_post");
    }

    SpySource spy;
    std::unique_ptr<Page> page;
    Snapshot data;
    hui::ui::Feedback feedback;
};

// "Payload starten" asks, with "Abbrechen" under the cursor.
TEST(FilesOpen, StartAsksFirst)
{
    Rig rig("tool.elf");
    rig.choose(0);
    ASSERT_TRUE(rig.page->modal());
    EXPECT_EQ(rig.spy.count("files_post"), 0);
    rig.press(Action::confirm); // "Abbrechen"
    EXPECT_FALSE(rig.page->modal());
    EXPECT_EQ(rig.spy.count("files_post"), 0);
    rig.choose(0);
    rig.nav(Direction::up); // "Starten"
    rig.press(Action::confirm);
    EXPECT_EQ(rig.posted(),
              "files_post|payload|{\"path\":\"/data/tool.elf\",\"action\":\"start\"}");
}

// With the check it is added first and starts with the answer; a copy that fails starts nothing.
TEST(FilesOpen, AddedThenStarted)
{
    for (const bool ok : {true, false})
    {
        Rig rig("tool.elf");
        rig.choose(0);
        rig.nav(Direction::up);
        rig.nav(Direction::up); // "Vorher zu Payloads hinzufügen"
        rig.press(Action::confirm);
        rig.nav(Direction::down);
        rig.press(Action::confirm);
        EXPECT_EQ(rig.posted(),
                  "files_post|payload|{\"path\":\"/data/tool.elf\",\"action\":\"add\"}");
        rig.answer("payload", ok, ok ? "" : "copy_failed");
        EXPECT_EQ(rig.spy.count("files_post"), ok ? 2 : 1);
        if (ok)
        {
            EXPECT_EQ(rig.posted(),
                      "files_post|payload|{\"path\":\"/data/tool.elf\",\"action\":\"start\"}");
        }
    }
}

// A name that is taken: asked, "Vorhandene behalten" under the cursor; replacing says so.
TEST(FilesOpen, TakenNameAsks)
{
    Rig rig("tool.elf");
    rig.choose(1);
    rig.answer("payload", false, "exists");
    ASSERT_TRUE(rig.page->modal());
    rig.press(Action::confirm); // kept: nothing more is sent
    EXPECT_EQ(rig.spy.count("files_post"), 1);
    rig.choose(1);
    rig.answer("payload", false, "exists");
    rig.nav(Direction::up);
    rig.press(Action::confirm);
    EXPECT_EQ(
        rig.posted(),
        "files_post|payload|{\"path\":\"/data/tool.elf\",\"action\":\"add\",\"replace\":true}");
}

// "Installieren" goes ahead with the answer; what the console refuses is shown, nothing starts.
TEST(FilesOpen, PackageInstalledOrRefused)
{
    Rig rig("game.pkg");
    rig.choose(1);
    EXPECT_EQ(rig.posted(), "files_post|package|{\"path\":\"/data/game.pkg\"}");
    rig.data.fs_open.id = "0123456789abcdef";
    rig.data.fs_open.can_install = true;
    rig.answer("package", true);
    EXPECT_EQ(rig.posted(), "files_post|package_install|0123456789abcdef");
    EXPECT_FALSE(rig.page->modal());

    rig.choose(1);
    rig.data.fs_open.can_install = false;
    rig.data.fs_open.blocked = "Zu wenig Platz.";
    rig.answer("package", true);
    EXPECT_TRUE(rig.page->modal());
    rig.press(Action::confirm); // "Schließen": "Installieren" is grey
    EXPECT_FALSE(rig.page->modal());
    EXPECT_EQ(rig.spy.count("files_post"), 3);
}

// "PKG-Infos" waits with its menu open and offers the install when the answer is there.
TEST(FilesOpen, PackageInfos)
{
    Rig rig("game.fpkg");
    rig.choose(0);
    ASSERT_TRUE(rig.page->modal());
    rig.data.fs_open.id = "0123456789abcdef";
    rig.data.fs_open.can_install = true;
    rig.answer("package", true);
    ASSERT_TRUE(rig.page->modal());
    rig.press(Action::confirm);
    EXPECT_EQ(rig.posted(), "files_post|package_install|0123456789abcdef");
}

// An image opens as a place; there Square closes it, and nothing offers to eject it.
TEST(FilesOpen, ImageOpenedAndClosed)
{
    Rig rig("disk.img");
    rig.choose(0);
    EXPECT_EQ(rig.posted(), "files_post|image|{\"path\":\"/data/disk.img\",\"action\":\"open\"}");
    rig.data.fs_open.place = "/ntfs7";
    rig.answer("image", true);
    EXPECT_EQ(rig.spy.last("files_open"), "files_open|/ntfs7");
    FsPlace p;
    p.label = "Abbild: disk.img";
    p.path = "/ntfs7";
    p.fs = "ntfs";
    p.image = true;
    rig.data.fs_places = {p};
    rig.data.fs_list = FsList{};
    rig.data.fs_list.loaded = true;
    rig.data.fs_list.seq = 1001; // the places
    rig.tell();
    rig.press(Action::west);
    ASSERT_TRUE(rig.page->modal());
    rig.press(Action::confirm);
    EXPECT_EQ(rig.posted(), "files_post|image|{\"path\":\"/ntfs7\",\"action\":\"close\"}");
}

// From an NTFS stick nothing is asked: the console says to copy the file first.
TEST(FilesOpen, NtfsIsLeftToTheConsole)
{
    Rig rig("tool.elf", "/ntfs0");
    rig.choose(0);
    EXPECT_FALSE(rig.page->modal());
    EXPECT_EQ(rig.spy.count("files_post"), 1);
}

} // namespace
