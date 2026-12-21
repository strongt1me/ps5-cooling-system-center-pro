// ps5cc - Tests of a ZIP or 7z in the file manager (21.12.2026): looked at, target, unpacked.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ps5cc/files_results.hpp"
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

// The files page fed by hand, with one archive in /data under the cursor.
struct Rig
{
    Rig() : page(make_files_page())
    {
        set_keyboard_language("de"); // an earlier test may have left another
        spy.hold = {"files_open", "files_post", "files_conflict"};
        page->init(hui::ui::themes()[0]);
        data = spy.now();
        data.fs_job = FsJob{}; // the tour of an earlier test may have left a job
        data.fs_archive = FsArchive{};
        data.fs_bookmarks.clear();
        data.fs_list = FsList{};
        page->absorb(data);
        page->enter();
        run(0.5f);
        FsEntry e;
        e.name = "a.zip";
        e.type = "file";
        e.writable = true;
        data.fs_list.loaded = true;
        data.fs_list.seq = 1000;
        data.fs_list.path = "/data";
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
        step(hui::InputFrame{}, 0.3f); // a menu that waits opens with the next frame
    }
    void answer(const std::string &asked, bool can = true)
    {
        FsArchive &a = data.fs_archive;
        a.path = "/data/a.zip";
        a.asked = asked;
        a.dest = asked.empty() ? "/data/a" : asked;
        a.files = 2;
        a.total = 2;
        a.bytes = 10;
        a.free_bytes = 100;
        a.can_unpack = can;
        a.why = can ? "" : "Kennwort";
        a.entries = {{"x/1.txt", "file", 5}, {"x/2.txt", "file", 5}};
        ++a.seq;
        tell();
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
    // The menu's row n, then X.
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

const char *const kAsk = "files_post|archive|{\"path\":\"/data/a.zip\",\"limit\":0}";

TEST(FilesArchive, Names)
{
    for (const char *yes : {"a.zip", "A.ZIP", "a.7z", "a.7z.001", "a.zip.002", "a.z01"})
        EXPECT_TRUE(fs_is_archive(yes)) << yes;
    for (const char *no : {".zip", "a.rar", "a.001", "a.zip1", "a.z1", "azip", "", "12", "a.7z.01"})
        EXPECT_FALSE(fs_is_archive(no)) << no;
}

// "Entpacken" reads the archive first; then "Entpacken starten" is under the cursor.
TEST(FilesArchive, Unpack)
{
    Rig rig;
    rig.choose(1);
    EXPECT_EQ(rig.posted(), kAsk);
    ASSERT_TRUE(rig.page->modal());
    rig.answer("");
    rig.press(Action::confirm);
    EXPECT_EQ(rig.posted(), "files_post|unpack|{\"path\":\"/data/a.zip\",\"dest\":\"/data/a\","
                            "\"delete_after\":false}");
    EXPECT_FALSE(rig.page->modal());
}

// The check and the choice for taken names go along, and stay while the menu is built anew.
TEST(FilesArchive, ChoicesAreSent)
{
    Rig rig;
    rig.choose(1);
    rig.answer("");
    rig.nav(Direction::up);
    rig.nav(Direction::up); // "Archiv danach löschen"
    rig.press(Action::confirm);
    rig.nav(Direction::down);
    rig.press(Action::confirm); // beide behalten
    rig.press(Action::confirm); // überspringen
    rig.nav(Direction::down);
    rig.press(Action::confirm);
    EXPECT_EQ(rig.posted(), "files_post|unpack|{\"path\":\"/data/a.zip\",\"dest\":\"/data/a\","
                            "\"delete_after\":true,\"conflict\":\"skip\"}");
}

// With a password nothing starts.
TEST(FilesArchive, PasswordStartsNothing)
{
    Rig rig;
    rig.choose(1);
    rig.answer("", false);
    rig.press(Action::confirm);
    EXPECT_EQ(rig.spy.count("files_post"), 1);
}

// Looked at: X goes on to unpacking; an answer about another file is let go.
TEST(FilesArchive, LookThenUnpack)
{
    Rig rig;
    rig.choose(0);
    EXPECT_EQ(rig.posted(), "files_post|archive|{\"path\":\"/data/a.zip\",\"limit\":2000}");
    rig.data.fs_archive.path = "/data/other.zip";
    ++rig.data.fs_archive.seq;
    rig.tell();
    rig.answer("");
    rig.press(Action::confirm);
    ASSERT_TRUE(rig.page->modal());
    rig.press(Action::confirm);
    EXPECT_EQ(rig.spy.count("files_post"), 2);
    EXPECT_EQ(rig.posted().rfind("files_post|unpack|", 0), 0u);
}

// The keyboard for the target: given up it brings the menu back, with the target as it was.
TEST(FilesArchive, TargetGivenUp)
{
    Rig rig;
    rig.choose(1);
    rig.answer("");
    for (int i = 0; i < 3; ++i)
        rig.nav(Direction::up); // "Ziel"
    rig.press(Action::confirm);
    ASSERT_TRUE(rig.page->modal());
    rig.press(Action::back);
    rig.step(hui::InputFrame{}, 0.3f);
    ASSERT_TRUE(rig.page->modal());
    for (int i = 0; i < 3; ++i)
        rig.nav(Direction::down);
    rig.press(Action::confirm);
    EXPECT_EQ(rig.posted(), "files_post|unpack|{\"path\":\"/data/a.zip\",\"dest\":\"/data/a\","
                            "\"delete_after\":false}");
}

} // namespace
