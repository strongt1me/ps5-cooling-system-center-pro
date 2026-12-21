// ps5cc - Tests of the file manager's tools of 20.12.2026: folders pinned among the places, a new
// text file, a typed path and a picture shown whole.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ps5cc/file_picture.hpp"
#include "ps5cc/files_search.hpp"
#include "ps5cc/pages.hpp"
#include "ps5cc_spy_source.hpp"
#include "ui/glyphs.hpp"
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

// The files page fed by hand (as in ps5cc_pages_test.cpp): `data` is what it was last told.
struct Rig
{
    Rig() : page(make_files_page())
    {
        set_keyboard_language("de"); // an earlier test may have left another
        page->init(hui::ui::themes()[0]);
        data = spy.now();
        data.fs_job = FsJob{}; // the tour of an earlier test may have left a job
        data.fs_list = FsList{};
        data.fs_list.seq = 0;
        FsPlace usb;
        usb.label = "usb0";
        usb.path = "/mnt/usb0";
        usb.writable = true;
        data.fs_places = {usb};
        FsBookmark pics;
        pics.label = "Bilder";
        pics.path = "/data/Bilder";
        data.fs_bookmarks = {pics};
    }
    void open()
    {
        page->absorb(data);
        page->enter();
        run(0.5f);
    }
    void tell()
    {
        page->absorb(data);
        run(0.1f);
    }
    void run(float seconds)
    {
        for (int i = 0, n = static_cast<int>(seconds * 60.0f); i < n; ++i)
            page->update(1.0f / 60.0f);
    }
    void press(Action action, float seconds = 0.3f)
    {
        hui::InputFrame input;
        input.connected = true;
        input.pressed = input.held = hui::action_bit(action);
        page->handle(input, feedback);
        run(seconds);
    }
    void nav(Direction direction, float seconds = 0.15f)
    {
        hui::InputFrame input;
        input.connected = true;
        input.nav = direction;
        page->handle(input, feedback);
        run(seconds);
    }
    bool offers(const std::string &label) const
    {
        hui::ui::Hint hints[8];
        const int n = page->hints(hints);
        for (int i = 0; i < n; ++i)
            if (hints[i].label != nullptr && label == hints[i].label)
                return true;
        return false;
    }
    // A folder as the console lists it.
    void folder(const std::string &path,
                const std::vector<std::pair<std::string, std::string>> &entries,
                const std::string &error = {})
    {
        FsList l;
        l.loaded = true;
        l.seq = ++seq;
        l.path = path;
        l.parent = path == "/" ? "" : fs_parent_of(path);
        l.writable = error.empty();
        l.error = error;
        for (const auto &[name, type] : entries)
        {
            FsEntry e;
            e.name = name;
            e.type = type;
            e.writable = true;
            l.entries.push_back(e);
        }
        l.total = static_cast<int>(l.entries.size());
        data.fs_list = l;
        tell();
    }
    // The keyboard's "Fertig", from wherever its cursor is: to the top row, along it to the right
    // as a held direction (that stops at the edge instead of going round), then down to the last
    // row. More steps at an edge are refused softly.
    void done()
    {
        for (int i = 0; i < 5; ++i)
            nav(Direction::up, 0.05f);
        for (int i = 0; i < 12; ++i)
        {
            hui::InputFrame input;
            input.connected = true;
            input.nav = Direction::right;
            input.nav_repeat = true;
            page->handle(input, feedback);
            run(0.05f);
        }
        for (int i = 0; i < 5; ++i)
            nav(Direction::down, 0.05f);
        press(Action::confirm);
    }

    SpySource spy;
    std::unique_ptr<Page> page;
    Snapshot data;
    hui::ui::Feedback feedback;
    std::uint64_t seq = 1000;
};

// A pinned folder comes after the drives: X opens it, Square offers a new name or to let it go,
// and letting it go asks nothing.
TEST(FilesTools, PinnedFolderAmongThePlaces)
{
    Rig rig;
    rig.spy.hold = {"files_open", "files_post"};
    rig.open();
    EXPECT_FALSE(rig.offers("Lesezeichen")); // usb0
    rig.nav(Direction::down);
    ASSERT_TRUE(rig.offers("Lesezeichen"));
    rig.press(Action::confirm);
    EXPECT_EQ(rig.spy.last("files_open"), "files_open|/data/Bilder");
    rig.press(Action::west);
    ASSERT_TRUE(rig.page->modal()); // its menu
    rig.nav(Direction::down);       // "Lesezeichen lösen"
    rig.press(Action::confirm);
    EXPECT_EQ(rig.spy.last("files_post"),
              "files_post|bookmark|{\"action\":\"remove\",\"path\":\"/data/Bilder\"}");
    EXPECT_FALSE(rig.page->modal());
}

// The menu of a folder pins it; a pinned one is let go from there.
TEST(FilesTools, PinnedFromTheFoldersMenu)
{
    Rig rig;
    rig.spy.hold = {"files_open", "files_post", "files_size"};
    rig.open();
    rig.folder("/data", {{"Bilder", "dir"}, {"homebrew", "dir"}});
    rig.nav(Direction::down); // "homebrew" (folders come in the console's order)
    rig.nav(Direction::down);
    rig.press(Action::west);
    ASSERT_TRUE(rig.page->modal());
    rig.nav(Direction::down); // "Größe messen"
    rig.nav(Direction::down); // "Als Lesezeichen anheften"
    rig.press(Action::confirm);
    EXPECT_EQ(rig.spy.last("files_post"),
              "files_post|bookmark|{\"action\":\"add\",\"path\":\"/data/homebrew\"}");
    // "Bilder" is pinned already: the same row lets it go
    rig.nav(Direction::up);
    rig.press(Action::west);
    rig.nav(Direction::down);
    rig.nav(Direction::down);
    rig.press(Action::confirm);
    EXPECT_EQ(rig.spy.last("files_post"),
              "files_post|bookmark|{\"action\":\"remove\",\"path\":\"/data/Bilder\"}");
}

// "Neue Textdatei": the file the console made opens in the editor; a name that is taken brings the
// keyboard back with the console's words.
TEST(FilesTools, NewTextFileOpensTheEditor)
{
    Rig rig;
    rig.spy.hold = {"files_open", "files_post", "files_view"};
    rig.open();
    rig.folder("/data", {{"notes.txt", "file"}});
    rig.press(Action::north);
    rig.nav(Direction::down); // "Neue Textdatei" after "Neuer Ordner"
    rig.press(Action::confirm);
    ASSERT_TRUE(rig.page->modal()); // the keyboard
    rig.done();
    EXPECT_EQ(rig.spy.last("files_post"),
              "files_post|newfile|{\"path\":\"/data\",\"name\":\"Neue Textdatei.txt\"}");
    EXPECT_FALSE(rig.page->modal());
    // taken
    rig.data.fs_made.seq = 7;
    rig.data.fs_made.folder = "/data";
    rig.data.fs_made.name = "Neue Textdatei.txt";
    rig.data.fs_made.error = "Eine Datei dieses Namens gibt es hier schon.";
    rig.tell();
    EXPECT_TRUE(rig.page->modal());
    EXPECT_EQ(rig.spy.count("files_view"), 0);
    // made
    rig.done();
    rig.data.fs_made.seq = 8;
    rig.data.fs_made.error.clear();
    rig.data.fs_made.path = "/data/Neue Textdatei.txt";
    rig.tell();
    EXPECT_TRUE(rig.page->modal()); // the editor
    EXPECT_EQ(rig.spy.last("files_view"), "files_view|/data/Neue Textdatei.txt");
    // an answer nobody waits for opens nothing more
    rig.data.fs_made.seq = 9;
    rig.tell();
    EXPECT_EQ(rig.spy.count("files_view"), 1);
}

// "Pfad eingeben": a path that is a file opens its folder; one that is nothing brings the keyboard
// back, and the page stays where it was.
TEST(FilesTools, TypedPathOfAFileAndOfNothing)
{
    Rig rig;
    rig.spy.hold = {"files_open", "files_post"};
    rig.open();
    rig.folder("/data/Bilder", {{"Abendhimmel.jpg", "file"}});
    // "Pfad eingeben …" stands before "Ergebnisse", "Größte Dateien", "Suchen …", "Auch
    // Unterordner" and "Aktualisieren": up from the top of the menu (it wraps), six rows
    rig.press(Action::north);
    for (int i = 0; i < 6; ++i)
        rig.nav(Direction::up);
    rig.press(Action::confirm);
    ASSERT_TRUE(rig.page->modal());
    // "/data/Bilder/" less seven characters: "/data/"
    for (int i = 0; i < 7; ++i)
        rig.press(Action::west, 0.05f);
    rig.done();
    EXPECT_EQ(rig.spy.last("files_open"), "files_open|/data");
    // "/data" did not open (say it was a file): its folder is asked for
    rig.folder("/data", {},
               "Der Ordner l\xC3\xA4sst sich nicht \xC3\xB6"
               "ffnen: Not a directory");
    EXPECT_EQ(rig.spy.last("files_open"), "files_open|/");
    rig.folder("/", {{"data", "file"}, {"mnt", "dir"}});
    EXPECT_FALSE(rig.page->modal()); // found: the cursor is on it
    const int opens = rig.spy.count("files_open");

    // now a path that is nothing at all
    rig.folder("/data/Bilder", {{"Abendhimmel.jpg", "file"}});
    rig.press(Action::north);
    for (int i = 0; i < 6; ++i)
        rig.nav(Direction::up);
    rig.press(Action::confirm);
    for (int i = 0; i < 7; ++i)
        rig.press(Action::west, 0.05f);
    rig.done();
    EXPECT_EQ(rig.spy.count("files_open"), opens + 1);
    rig.folder("/data", {},
               "Der Ordner l\xC3\xA4sst sich nicht \xC3\xB6"
               "ffnen: No such file");
    rig.folder("/", {{"mnt", "dir"}});
    EXPECT_EQ(rig.spy.last("files_open"), "files_open|/data/Bilder");
    rig.folder("/data/Bilder", {{"Abendhimmel.jpg", "file"}});
    EXPECT_TRUE(rig.page->modal()); // the keyboard again, with the console's words
}

// A JPEG opens the picture view: Triangle turns it, Circle closes it and lets the picture go. A
// GIF says why it is not shown and asks the console for nothing.
TEST(FilesTools, PictureViewTurnsAndLetsGo)
{
    Rig rig;
    rig.spy.hold = {"files_open", "files_post"};
    rig.open();
    rig.folder("/data/Bilder", {{"Abendhimmel.jpg", "file"}, {"Animation.gif", "file"}});
    rig.nav(Direction::down);
    rig.press(Action::confirm);
    ASSERT_TRUE(rig.page->modal());
    EXPECT_EQ(rig.spy.last("files_picture"), "files_picture|/data/Bilder/Abendhimmel.jpg|0");
    std::uint32_t texture = 0;
    int deleted = 0;
    const auto upload = [&]()
    {
        file_picture().upload_pending([&](std::uint32_t reuse, int, int, const std::uint8_t *)
                                      { return reuse != 0 ? reuse : (texture = 99); },
                                      [&](std::uint32_t) { ++deleted; });
    };
    upload();
    EXPECT_EQ(file_picture().shown().path, "/data/Bilder/Abendhimmel.jpg");
    rig.press(Action::jump_next); // zoom in, then fit again
    rig.press(Action::west);
    rig.press(Action::north);
    EXPECT_EQ(rig.spy.last("files_picture"), "files_picture|/data/Bilder/Abendhimmel.jpg|1");
    upload();
    EXPECT_EQ(file_picture().shown().quarters, 1);
    rig.press(Action::back);
    EXPECT_FALSE(rig.page->modal());
    upload();
    EXPECT_EQ(deleted, 1);
    EXPECT_EQ(file_picture().shown().texture, 0u);

    const int asked = rig.spy.count("files_picture");
    rig.nav(Direction::down);
    rig.press(Action::confirm);
    EXPECT_TRUE(rig.page->modal());
    EXPECT_EQ(rig.spy.count("files_picture"), asked);
    EXPECT_EQ(rig.spy.count("files_view"), 0); // not shown as text either
    rig.press(Action::back);
    EXPECT_FALSE(rig.page->modal());
}

} // namespace
