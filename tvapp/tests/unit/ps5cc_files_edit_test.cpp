// ps5cc - Tests for the line editor of the Dateien area: which files may be edited, and that a text
// taken apart into lines and put together again is the same bytes.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ps5cc/files_edit.hpp"
#include "ps5cc/pages.hpp"
#include "ui/glyphs.hpp"
#include "ui/theme.hpp"

#include <gtest/gtest.h>

namespace
{

using namespace hui::ps5cc;

std::string round_trip(const std::string &text)
{
    return join_edit_text(split_edit_text(text));
}

FsEntry file(const char *name, std::uint64_t size, bool writable)
{
    FsEntry e;
    e.name = name;
    e.type = "file";
    e.size = size;
    e.writable = writable;
    return e;
}

hui::ui::ListItem row(const char *title, int tag, bool header = false)
{
    hui::ui::ListItem i;
    i.title = title;
    i.tag = tag;
    i.header = header;
    return i;
}

std::string row_id(const hui::ui::ListItem &i)
{
    return i.header || i.tag < 0 ? std::string() : i.title;
}

// The lists with indexes as tags: the focus follows the row when one above it goes or comes.
TEST(Refocus, FollowsTheRowWhenTagsShift)
{
    hui::ui::ListView list;
    list.set_items({row("GELADEN", -1, true), row("alpha", 0), row("beta", 1), row("gamma", 2)});
    list.set_focus(3); // gamma
    // alpha ended: gamma is now the second row and carries tag 1
    EXPECT_EQ(refocus_by(list, {row("GELADEN", -1, true), row("beta", 0), row("gamma", 1)}, row_id),
              2);
    // a row came above it
    EXPECT_EQ(refocus_by(list,
                         {row("GELADEN", -1, true), row("aaa", 0), row("alpha", 1), row("beta", 2),
                          row("gamma", 3)},
                         row_id),
              4);
    // the row itself is gone: the same place, clamped
    EXPECT_EQ(refocus_by(list, {row("GELADEN", -1, true), row("alpha", 0)}, row_id), 1);
    EXPECT_EQ(refocus_by(list, {}, row_id), 0);
}

TEST(Refocus, OfEqualNamesTheNearestOne)
{
    hui::ui::ListView list;
    list.set_items({row("pause", 0), row("x", 1), row("pause", 2), row("y", 3)});
    list.set_focus(2);
    EXPECT_EQ(refocus_by(list, {row("pause", 0), row("pause", 1), row("y", 2)}, row_id), 1);
    list.set_focus(0);
    EXPECT_EQ(refocus_by(list, {row("x", 0), row("pause", 1), row("y", 2)}, row_id), 1);
    // a note is nobody's row: by place, although a row with the same text exists further down
    list.set_items({row("Noch nichts", -1), row("a", 0)});
    list.set_focus(0);
    EXPECT_EQ(refocus_by(list, {row("b", 0), row("Noch nichts", -1), row("a", 1)}, row_id), 0);
}

TEST(FilesEdit, TextNamesFollowTheWebList)
{
    for (const char *n : {"config.ini", "a.TXT", "x.json", "run.sh", "playlist.m3u", ".gitignore"})
        EXPECT_TRUE(is_text_name(n)) << n;
    for (const char *n : {"eboot.bin", "readme", "image.png", "archive.zip", "dot.", "ini"})
        EXPECT_FALSE(is_text_name(n)) << n;
}

TEST(FilesEdit, RefusalsNameTheReason)
{
    EXPECT_EQ(edit_refusal(file("a.ini", 100, true)), "");
    EXPECT_EQ(edit_refusal(file("a.ini", kEditMaxBytes, true)), "");
    EXPECT_NE(edit_refusal(file("a.ini", kEditMaxBytes + 1, true)), "");
    EXPECT_NE(edit_refusal(file("a.ini", 100, false)), "");
    EXPECT_NE(edit_refusal(file("a.bin", 100, true)), "");
    FsEntry dir = file("a.ini", 0, true);
    dir.type = "dir";
    EXPECT_NE(edit_refusal(dir), "");
}

TEST(FilesEdit, ExactRoundTrips)
{
    for (const char *t : {"", "\n", "a", "a\n", "a\nb", "a\nb\n", "\n\n", "a\n\nb\n", "a\r\nb\r\n",
                          "a\r\nb", "a\r\n\r\nb\r\n", "a\nb\r\nc\n", "x\r", "tab\tin\tline\n",
                          "umlaut \xC3\xA4\xC3\xB6\xC3\xBC\n"})
        EXPECT_EQ(round_trip(t), t) << "text: " << t;
}

TEST(FilesEdit, LinesWithoutLineEndings)
{
    const EditText t = split_edit_text("one\r\ntwo\r\nthree\r\n");
    ASSERT_EQ(t.lines.size(), 3u);
    EXPECT_EQ(t.lines[0], "one");
    EXPECT_EQ(t.lines[2], "three");
    EXPECT_TRUE(t.crlf);
    EXPECT_TRUE(t.final_newline);
    const EditText u = split_edit_text("one\ntwo");
    ASSERT_EQ(u.lines.size(), 2u);
    EXPECT_FALSE(u.crlf);
    EXPECT_FALSE(u.final_newline);
    // mixed endings: not CRLF, the CR stays in its line
    const EditText m = split_edit_text("a\r\nb\n");
    EXPECT_FALSE(m.crlf);
    EXPECT_EQ(m.lines[0], "a\r");
}

TEST(FilesEdit, EditedLinesKeepTheRest)
{
    EditText t = split_edit_text("[fan]\r\nmode=auto\r\ntarget=77\r\n");
    t.lines[1] = "mode=manual";
    t.lines.insert(t.lines.begin() + 2, "speed=40");
    EXPECT_EQ(join_edit_text(t), "[fan]\r\nmode=manual\r\nspeed=40\r\ntarget=77\r\n");
    t.lines.erase(t.lines.begin());
    EXPECT_EQ(join_edit_text(t), "mode=manual\r\nspeed=40\r\ntarget=77\r\n");
}

TEST(FilesEdit, NoTextAndTooManyLinesAreRefused)
{
    EXPECT_FALSE(split_edit_text(std::string("ab\0cd", 5)).error.empty());
    std::string many;
    for (std::size_t i = 0; i <= kEditMaxLines; ++i)
        many += "x\n";
    EXPECT_FALSE(split_edit_text(many).error.empty());
    std::string fits;
    for (std::size_t i = 0; i < kEditMaxLines; ++i)
        fits += "x\n";
    EXPECT_TRUE(split_edit_text(fits).error.empty());
}

TEST(FilesEdit, DisplayShowsTabsAsSpacesAndNoCr)
{
    EXPECT_EQ(edit_display("a\tb\r"), "a    b");
    EXPECT_EQ(edit_display(""), "");
}

TEST(FilesEdit, OnlyTheAnswerForTheOpenFileIsTaken)
{
    FsView v;
    v.path = "/mnt/usb0/a.ini";
    EXPECT_TRUE(view_matches(v, "/mnt/usb0/a.ini"));
    EXPECT_FALSE(view_matches(v, "/mnt/usb0/b.ini"));
    EXPECT_FALSE(view_matches(v, ""));
    EXPECT_FALSE(view_matches(FsView{}, "")); // nothing asked, nothing taken
}

// NTFS sticks (23.11.2026): /ntfs0 ... /ntfs7 and what is below them, nothing else that only looks
// alike
TEST(FilesEdit, KnowsTheNtfsSticks)
{
    EXPECT_TRUE(is_ntfs_path("/ntfs0"));
    EXPECT_TRUE(is_ntfs_path("/ntfs7/Filme/a.mkv"));
    EXPECT_FALSE(is_ntfs_path("/ntfs8"));
    EXPECT_FALSE(is_ntfs_path("/ntfs"));
    EXPECT_FALSE(is_ntfs_path("/ntfs01"));
    EXPECT_FALSE(is_ntfs_path("/ntfs0x/a"));
    EXPECT_FALSE(is_ntfs_path("/mnt/usb0/ntfs0"));
    EXPECT_FALSE(is_ntfs_path(""));
}

TEST(FilesEdit, MarksOnlyWhatChanged)
{
    const std::vector<std::string> before{"a", "b", "c", "d"};
    EXPECT_EQ(edit_marks(before, before), (std::vector<bool>{false, false, false, false}));
    EXPECT_EQ(edit_marks({"a", "B", "c", "d"}, before),
              (std::vector<bool>{false, true, false, false}));
    // a line put in marks only itself
    EXPECT_EQ(edit_marks({"a", "b", "x", "c", "d"}, before),
              (std::vector<bool>{false, false, true, false, false}));
    // a line taken out marks nothing that is left
    EXPECT_EQ(edit_marks({"a", "c", "d"}, before), (std::vector<bool>{false, false, false}));
    EXPECT_EQ(edit_marks({}, before), std::vector<bool>{});
}

// The page itself (not only the helpers): an answer for a file the page did not ask for must not
// open the editor or the viewer, and the page stays usable (no overlay, its hints fit the hint row)
// whatever the data and the buttons do.
TEST(FilesPage, AnAnswerNobodyAskedForOpensNothing)
{
    const std::unique_ptr<Page> page = make_files_page();
    ASSERT_FALSE(hui::ui::themes().empty());
    page->init(hui::ui::themes()[0]);
    Snapshot data;
    std::uint64_t seen = 0;
    source().fetch(data, seen);
    page->absorb(data);
    page->enter();
    ASSERT_FALSE(page->modal());
    data.fs_view.seq = 42;
    data.fs_view.path = "/data/not-asked-for.txt";
    data.fs_view.text = "secret\n";
    page->absorb(data);
    EXPECT_FALSE(page->modal());
    hui::ui::Hint hints[8];
    EXPECT_LE(page->hints(hints), 4);
    // a few frames and buttons do not change that (the selection and the editor are opened from the
    // list, not by a stray answer)
    hui::ui::Feedback feedback;
    for (int i = 0; i < 20; ++i)
    {
        hui::InputFrame input;
        input.pressed = input.held = hui::action_bit(hui::Action::back);
        page->handle(input, feedback);
        page->update(0.05f);
    }
    EXPECT_FALSE(page->modal());
    EXPECT_LE(page->hints(hints), 4);
}

// The clipboard after "Hier einfügen" (review 13.12.2026): forgotten only when the job is done.
TEST(Ps5ccPasteWait, ForgottenOnlyWhenDone)
{
    bool clear = true;
    // not seen yet: waits, keeps
    EXPECT_EQ(paste_wait_step(1, false, false, -1, "idle", clear), 1);
    EXPECT_FALSE(clear);
    // seen running (counting, copying): waits for the end, keeps
    EXPECT_EQ(paste_wait_step(1, true, true, -1, "counting", clear), 2);
    EXPECT_FALSE(clear);
    EXPECT_EQ(paste_wait_step(2, true, true, -1, "copying", clear), 2);
    EXPECT_FALSE(clear);
    // done: forgotten
    EXPECT_EQ(paste_wait_step(2, true, false, 0, "done", clear), 0);
    EXPECT_TRUE(clear);
    // cancelled (also while counting), failed (no room): kept, to paste again
    EXPECT_EQ(paste_wait_step(2, true, false, 0, "cancelled", clear), 0);
    EXPECT_FALSE(clear);
    EXPECT_EQ(paste_wait_step(2, true, false, 1, "failed", clear), 0);
    EXPECT_FALSE(clear);
    // a job that ran between two polls: seen and ended in one step
    EXPECT_EQ(paste_wait_step(1, true, false, 0, "done", clear), 0);
    EXPECT_TRUE(clear);
    EXPECT_EQ(paste_wait_step(1, true, false, 0, "cancelled", clear), 0);
    EXPECT_FALSE(clear);
    // nothing pasted: nothing happens
    EXPECT_EQ(paste_wait_step(0, true, false, 0, "done", clear), 0);
    EXPECT_FALSE(clear);
}

} // namespace
