// ps5cc - Tests of Dateien's "Ergebnisse", "Größte Dateien" and the QR code for the browser.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Stufe 2 of the file manager (20.12.2026); the QR code opens the browser's file manager on what is
// picked.

#include "ps5cc/files_results.hpp"
#include "ps5cc/files_search.hpp"
#include "ps5cc/pages.hpp"
#include "ps5cc/qr_code.hpp"
#include "ps5cc_spy_source.hpp"
#include "ui/theme.hpp"

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

namespace
{

using hui::Action;
using hui::Direction;
using namespace hui::ps5cc;
using hui::ps5cc::testing::SpySource;

constexpr std::int64_t kNoon = 1797768000; // 20.12.2026, 12:00 UTC (a Sunday)

HistoryEntry job(const char *kind, const char *result, const char *first, int items)
{
    HistoryEntry e;
    e.kind = kind;
    e.result = result;
    e.first = first;
    e.items = items;
    e.title = std::to_string(items) + " Einträge";
    return e;
}

TEST(FilesStage2, WhenSaysTodayYesterdayOrTheDate)
{
    EXPECT_EQ(fs_when(kNoon - 3600, kNoon, 60), "heute 12:00");
    EXPECT_EQ(fs_when(kNoon - 86400, kNoon, 60), "gestern 13:00");
    EXPECT_EQ(fs_when(kNoon - 3 * 86400, kNoon, 0), "17.12. 12:00");
    // the local day decides: 23:30 UTC is already tomorrow at UTC+1
    EXPECT_EQ(fs_when(kNoon + 11 * 3600 + 1800, kNoon + 12 * 3600, 60), "heute 00:30");
}

TEST(FilesStage2, ResultLabelsSayHowAJobEnded)
{
    HistoryEntry e = job("files_copy", "done", "Urlaubsfoto.jpg", 3);
    EXPECT_EQ(fs_result_label(e), "Kopiert: Urlaubsfoto.jpg und 2 weitere");
    EXPECT_EQ(fs_result_state(e), "Kopiert");
    EXPECT_FALSE(fs_result_bad(e));
    e.skipped = 2;
    e.kind = "files_move";
    EXPECT_EQ(fs_result_label(e), "Verschoben, 2 übersprungen");
    e.skipped = 0;
    e.error = "Ein Eintrag fehlte.";
    EXPECT_EQ(fs_result_label(e), "Verschoben, teilweise");
    e = job("files_copy", "failed", "Sammlung.zip", 1);
    EXPECT_EQ(fs_result_label(e), "Kopieren gescheitert");
    EXPECT_TRUE(fs_result_bad(e));
    EXPECT_EQ(fs_result_names(e), "Sammlung.zip");
    e = job("files_delete", "cancelled", "alt.log", 5);
    EXPECT_EQ(fs_result_label(e), "Löschen abgebrochen");
    // a line written before the names were kept: its title
    e = job("files_delete", "done", "", 3);
    EXPECT_EQ(fs_result_label(e), "Gelöscht: 3 Einträge");
}

TEST(FilesStage2, ResultTargetIsWhereTheJobWrote)
{
    HistoryEntry e = job("files_copy", "done", "a", 1);
    e.from = "/data";
    e.dest = "/mnt/usb0";
    EXPECT_EQ(fs_result_target(e), "/mnt/usb0");
    e.kind = "files_delete";
    EXPECT_EQ(fs_result_target(e), "/data"); // a delete: the folder it took from
    e = job("files_move", "done", "a", 1);
    e.detail = "nach /mnt/usb0/Archiv"; // an older line
    EXPECT_EQ(fs_result_target(e), "/mnt/usb0/Archiv");
    e.detail = "3 Einträge";
    EXPECT_EQ(fs_result_target(e), "");
}

TEST(FilesStage2, LargestWalksTheDriveOfTheFolderNeverTheWholeSystem)
{
    std::vector<FsPlace> places(4);
    places[0].path = "/mnt/usb0";
    places[0].label = "usb0";
    places[1].path = "/data";
    places[1].label = "Daten der Konsole";
    places[2].path = "/";
    places[2].label = "Systembereich";
    places[3].path = "/data/Bilder"; // a pinned place inside another: the longer one wins
    places[3].label = "Bilder";
    EXPECT_EQ(fs_largest_area("/mnt/usb0/homebrew/x", places), "/mnt/usb0");
    EXPECT_EQ(fs_largest_area("/data/Bilder/Urlaub", places), "/data/Bilder");
    EXPECT_EQ(fs_largest_area("/mnt/usb00", places), "/data"); // not inside usb0
    EXPECT_EQ(fs_largest_area("/system/common", places), "/data");
    EXPECT_EQ(fs_largest_area("", places), "/data");
    EXPECT_EQ(fs_area_label("/data", places), "Daten der Konsole");
    EXPECT_EQ(fs_area_label("/data/homebrew", places), "Dieser Ordner: /data/homebrew");
}

TEST(FilesStage2, CommonFolderOfThePickedEntries)
{
    EXPECT_EQ(fs_common_folder({"/data/a", "/data/b"}), "/data");
    EXPECT_EQ(fs_common_folder({"/data/a", "/data/x/b"}), "");
    EXPECT_EQ(fs_common_folder({"/a"}), "/");
    EXPECT_EQ(fs_common_folder({}), "");
}

TEST(FilesStage2, SentencesAreCutAtSpaces)
{
    EXPECT_EQ(fs_cut_lines("Im Ziel ist nicht genug Platz: gebraucht 244 MB, frei 120 MB.", 29),
              (std::vector<std::string>{"Im Ziel ist nicht genug", "Platz: gebraucht 244 MB, frei",
                                        "120 MB."}));
    // a path longer than a line is cut between characters, never inside one
    const auto lines = fs_cut_lines("in /mnt/usb0/ÄÄÄÄÄÄ", 8);
    ASSERT_EQ(lines.size(), 3u);
    EXPECT_EQ(lines[0], "in");
    EXPECT_EQ(lines[1], "/mnt/usb");
    EXPECT_EQ(lines[2], "0/ÄÄÄÄÄÄ");
    EXPECT_TRUE(fs_cut_lines("", 10).empty());
    EXPECT_EQ(fs_cut_lines("  zwei   Leerzeichen ", 40),
              (std::vector<std::string>{"zwei Leerzeichen"}));
}

TEST(FilesStage2, QrCodeReadFromTheAppsSvg)
{
    const QrCode q =
        parse_qr(R"(<svg viewBox="0 0 37 37"><path d="M4 4h7v1h-7zM5 6h1v1h-1z"/></svg>)");
    EXPECT_EQ(q.size, 37);
    ASSERT_EQ(q.runs.size(), 2u);
    EXPECT_EQ(q.runs[0].x, 4);
    EXPECT_EQ(q.runs[0].w, 7);
    EXPECT_EQ(q.runs[1].y, 6);
    EXPECT_TRUE(parse_qr("").empty());
}

// The files page fed by hand: `data` is what it was last told.
struct Rig
{
    Rig() : page(make_files_page())
    {
        set_keyboard_language("de"); // an earlier test may have left another
        page->init(hui::ui::themes()[0]);
        data = spy.now();
        data.fs_list = FsList{};
        data.fs_list.seq = 0;
        data.fs_results = FsResults{};
        data.fs_largest = FsLargest{};
        data.fs_handoff = FsHandoff{};
        FsPlace usb;
        usb.label = "usb0";
        usb.path = "/mnt/usb0";
        usb.writable = true;
        FsPlace internal;
        internal.label = "Daten der Konsole";
        internal.path = "/data";
        internal.writable = true;
        FsPlace whole;
        whole.label = "Systembereich";
        whole.path = "/";
        data.fs_places = {usb, internal, whole};
        data.fs_bookmarks.clear();
        data.fs_job = FsJob{};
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
    void nav(Direction direction, int times = 1)
    {
        for (int i = 0; i < times; ++i)
        {
            hui::InputFrame input;
            input.connected = true;
            input.nav = direction;
            page->handle(input, feedback);
            run(0.15f);
        }
    }
    void folder(const std::string &path,
                const std::vector<std::pair<std::string, std::string>> &entries)
    {
        FsList l;
        l.loaded = true;
        l.seq = ++seq;
        l.path = path;
        l.parent = path == "/" ? "" : fs_parent_of(path);
        l.writable = true;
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
    // The page's menu (Triangle), down to the row: in a writable folder without a clipboard,
    // "Ergebnisse" is the tenth row, "Größte Dateien" the eleventh.
    void page_menu(int row)
    {
        press(Action::north);
        nav(Direction::down, row);
    }
    int count(const std::string &call) const
    {
        int n = 0;
        for (const std::string &c : spy.calls)
            n += c == call ? 1 : 0;
        return n;
    }

    SpySource spy;
    std::unique_ptr<Page> page;
    Snapshot data;
    hui::ui::Feedback feedback;
    std::uint64_t seq = 2000;
};

// "Ergebnisse" asks the console; X on a job shows it whole, and from there its folder opens.
TEST(FilesStage2, ResultsShowAJobAndOpenItsFolder)
{
    Rig rig;
    rig.spy.hold = {"files_open", "files_results"};
    rig.open();
    rig.folder("/data", {{"a.txt", "file"}});
    rig.page_menu(9);
    rig.press(Action::confirm);
    EXPECT_EQ(rig.spy.last("files_results"), "files_results");
    ASSERT_TRUE(rig.page->modal()); // the menu, "wird geladen …"
    HistoryEntry copied = job("files_copy", "done", "Urlaubsfoto.jpg", 3);
    copied.from = "/data/Bilder";
    copied.dest = "/mnt/usb0/Sicherung";
    HistoryEntry failed = job("files_copy", "failed", "Sammlung.zip", 1);
    failed.from = "/mnt/usb0";
    failed.dest = "/ntfs0";
    failed.error = "Im Ziel ist nicht genug Platz: gebraucht 244 MB, frei 120 MB.";
    rig.data.fs_results.seq = 1;
    rig.data.fs_results.rows = {copied, failed};
    rig.tell();
    // the focus on the newest job; the second is the failed one
    rig.nav(Direction::down);
    rig.press(Action::confirm);
    ASSERT_TRUE(rig.page->modal()); // its rows, the focus on "Ziel öffnen"
    rig.press(Action::confirm);
    EXPECT_EQ(rig.spy.last("files_open"), "files_open|/ntfs0");
    EXPECT_FALSE(rig.page->modal());
    // "Quelle öffnen" comes after it
    rig.page_menu(9);
    rig.press(Action::confirm);
    rig.press(Action::confirm); // the first job
    rig.nav(Direction::down);
    rig.press(Action::confirm);
    EXPECT_EQ(rig.spy.last("files_open"), "files_open|/data/Bilder");
}

// The first "Größte Dateien" after the app started walks the drive of the open folder; X on a file
// shows it in its folder, on a folder opens it.
TEST(FilesStage2, LargestStartsOnTheDriveAndOpensWhatItFound)
{
    Rig rig;
    rig.spy.hold = {"files_open", "files_largest", "files_largest_cancel"};
    rig.open();
    rig.folder("/mnt/usb0/homebrew", {{"a.elf", "file"}});
    rig.page_menu(10);
    rig.press(Action::confirm);
    EXPECT_EQ(rig.spy.last("files_largest"), "files_largest|"); // the state first
    rig.data.fs_largest.seq = 1;
    rig.data.fs_largest.loaded = true;
    rig.data.fs_largest.state = "idle";
    rig.tell();
    EXPECT_EQ(rig.spy.last("files_largest"), "files_largest|/mnt/usb0");
    // walking: "Abbrechen" has the focus
    rig.data.fs_largest.seq = 2;
    rig.data.fs_largest.state = "running";
    rig.data.fs_largest.path = "/mnt/usb0";
    rig.data.fs_largest.files = 1200;
    rig.tell();
    rig.press(Action::confirm);
    EXPECT_EQ(rig.spy.last("files_largest_cancel"), "files_largest_cancel");
    ASSERT_TRUE(rig.page->modal()); // the menu stays, to show how it ended
    // done: the focus on the largest file
    FsLargestRow big;
    big.path = "/mnt/usb0/Spiele/gross.ffpkg";
    big.size = 21000000000ull;
    FsLargestRow dir;
    dir.path = "/mnt/usb0/Archiv";
    dir.size = 30000000000ull;
    dir.files = 40;
    rig.data.fs_largest.seq = 3;
    rig.data.fs_largest.state = "done";
    rig.data.fs_largest.files_top = {big};
    rig.data.fs_largest.dirs_top = {dir};
    rig.tell();
    rig.press(Action::confirm);
    EXPECT_EQ(rig.spy.last("files_open"), "files_open|/mnt/usb0/Spiele");
    EXPECT_FALSE(rig.page->modal());
    // the folders: "Ordner zeigen" after the rows, then the first folder opens
    rig.page_menu(10);
    rig.press(Action::confirm);
    EXPECT_EQ(rig.count("files_largest|/mnt/usb0"), 1); // walked once: no second start
    rig.nav(Direction::down);                           // past the line: "Ordner zeigen"
    rig.press(Action::confirm);
    rig.press(Action::confirm);
    EXPECT_EQ(rig.spy.last("files_open"), "files_open|/mnt/usb0/Archiv");
}

// "Bereich: …" offers the drives and the open folder, never "/".
TEST(FilesStage2, LargestAreaNeverTheWholeSystem)
{
    Rig rig;
    rig.spy.hold = {"files_open", "files_largest"};
    rig.open();
    rig.folder("/data/homebrew", {{"a.elf", "file"}});
    rig.data.fs_largest.seq = 5;
    rig.data.fs_largest.loaded = true;
    rig.data.fs_largest.state = "done";
    rig.data.fs_largest.path = "/data";
    rig.tell();
    rig.page_menu(10);
    rig.press(Action::confirm);
    // no rows: the focus on "Ordner zeigen", then "Bereich: Daten der Konsole"
    rig.nav(Direction::down);
    rig.press(Action::confirm);
    ASSERT_TRUE(rig.page->modal());
    // usb0, Daten der Konsole (the focus), "Dieser Ordner: /data/homebrew"; "/" is not there
    rig.nav(Direction::down);
    rig.press(Action::confirm);
    EXPECT_EQ(rig.spy.last("files_largest"), "files_largest|/data/homebrew");
    ASSERT_TRUE(rig.page->modal()); // the menu again, walking
    for (const std::string &c : rig.spy.calls)
        EXPECT_NE(c, "files_largest|/");
}

// "Am Handy oder PC laden …" (last in the menu of an entry): the picked entries of the folder, or
// the entry itself; X and O close the window.
TEST(FilesStage2, QrCodeForTheBrowser)
{
    Rig rig;
    rig.spy.hold = {"files_open", "files_handoff"};
    rig.open();
    rig.folder("/data/Downloads", {{"a.zip", "file"}, {"b.img", "file"}, {"Fotos", "dir"}});
    rig.nav(Direction::down); // the first entry ("Übergeordneter Ordner" is the first row)
    rig.press(Action::west);
    rig.nav(Direction::up); // the menu wraps: the last row
    rig.press(Action::confirm);
    EXPECT_EQ(rig.spy.last("files_handoff"), "files_handoff|/data/Downloads|Fotos");
    ASSERT_TRUE(rig.page->modal());
    rig.data.fs_handoff.seq = 1;
    rig.data.fs_handoff.path = "/data/Downloads";
    rig.data.fs_handoff.url = "http://konsole:8086/#fm=0123456789";
    rig.data.fs_handoff.svg = R"(<svg viewBox="0 0 37 37"><path d="M4 4h7v1h-7z"/></svg>)";
    rig.tell();
    rig.press(Action::back);
    EXPECT_FALSE(rig.page->modal());
    // two picked: both names
    rig.press(Action::north);
    rig.nav(Direction::down, 2); // "Alle auswählen"
    rig.press(Action::confirm);
    rig.press(Action::west);
    rig.nav(Direction::up);
    rig.press(Action::confirm);
    EXPECT_EQ(rig.spy.last("files_handoff"), "files_handoff|/data/Downloads|Fotos,a.zip,b.img");
    rig.press(Action::confirm);
    EXPECT_FALSE(rig.page->modal());
}

} // namespace
