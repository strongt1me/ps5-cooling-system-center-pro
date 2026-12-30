// ps5cc - The Dateien area: the console's folders and drives, copying, moving, deleting, renaming,
// a new folder or text file, pinned folders, a typed path, pictures shown whole.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later
//
// As the web app's file manager (src/filemgr.c): looking is allowed everywhere, changing only below
// the drives and /data, and the console says which with writable. The X button opens a folder or
// shows a text file; Square opens what an entry allows (pick, copy, cut, rename, delete, measure);
// Triangle the rest (paste here, new folder, pick all or none, the order, cancel the job). Names
// are typed on the kit's keyboard. Delete asks first and names what goes (user, 06.11.2026).
// Uploading from a computer and downloading to one stay in the web app.

#include "ps5cc/file_picture.hpp"
#include "ps5cc/files_edit.hpp"
#include "ps5cc/files_net.hpp"
#include "ps5cc/files_results.hpp"
#include "ps5cc/files_search.hpp"
#include "ps5cc/i18n.hpp"
#include "ps5cc/look.hpp"
#include "ps5cc/pages.hpp"
#include "ps5cc/playtime_rules.hpp"
#include "ps5cc/qr_code.hpp"
#include "core/tween.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <initializer_list>
#include <set>
#include <string>
#include <vector>

namespace hui::ps5cc
{

namespace
{
std::string g_keyboard_language = "de";
} // namespace

void set_keyboard_language(const std::string &lang)
{
    g_keyboard_language = lang;
}

// The keyboard with the letters of the language on a page of their own: German ä ö ü ß (also for
// English, as before), the accents of French, Italian and Spanish, å ä ö of Swedish, and the
// Cyrillic letters (audit 08.12.2026: only ä ö ü ß were there, so a Russian name could not be
// typed at all).
std::vector<ui::KeyboardLayout> german_layouts()
{
    // pairs of small and capital letter, the rest of a row filled with signs of the old German page
    struct Letter
    {
        const char *small;
        const char *capital;
    };
    const auto keys = [](std::initializer_list<Letter> letters)
    {
        std::vector<ui::KeyboardKey> row;
        for (const Letter &l : letters)
        {
            ui::KeyboardKey k;
            k.text = l.small;
            if (l.capital != nullptr)
                k.shifted = l.capital;
            row.push_back(k);
        }
        return row;
    };
    const auto wide = [](ui::KeyKind kind, int span)
    {
        ui::KeyboardKey k;
        k.kind = kind;
        k.span = span;
        return k;
    };
    ui::KeyboardLayout extra;
    extra.columns = 10;
    const std::string &lang = g_keyboard_language;
    // The rows are written as the keys stand on screen; the formatter would put one key per line.
    // clang-format off
    if (lang == "fr")
    {
        extra.name = "éàç";
        extra.add_row(keys({{"é", "É"}, {"è", "È"}, {"ê", "Ê"}, {"ë", "Ë"}, {"à", "À"},
                            {"â", "Â"}, {"ç", "Ç"}, {"î", "Î"}, {"ï", "Ï"}, {"ô", "Ô"}}));
        extra.add_row(keys({{"û", "Û"}, {"ù", "Ù"}, {"ü", "Ü"}, {"ÿ", "Ÿ"}, {"œ", "Œ"},
                            {"æ", "Æ"}, {"-", nullptr}, {"_", nullptr}, {"(", nullptr},
                            {")", nullptr}}));
    }
    else if (lang == "it")
    {
        extra.name = "àèé";
        extra.add_row(keys({{"à", "À"}, {"è", "È"}, {"é", "É"}, {"ì", "Ì"}, {"í", "Í"},
                            {"ò", "Ò"}, {"ó", "Ó"}, {"ù", "Ù"}, {"ú", "Ú"}, {"î", "Î"}}));
        extra.add_row(keys({{"-", nullptr}, {"_", nullptr}, {"(", nullptr}, {")", nullptr},
                            {"&", nullptr}, {"+", nullptr}}));
    }
    else if (lang == "es")
    {
        extra.name = "ñáé";
        extra.add_row(keys({{"ñ", "Ñ"}, {"á", "Á"}, {"é", "É"}, {"í", "Í"}, {"ó", "Ó"},
                            {"ú", "Ú"}, {"ü", "Ü"}, {"¿", nullptr}, {"¡", nullptr}, {"-", nullptr}}));
        extra.add_row(keys({{"_", nullptr}, {"(", nullptr}, {")", nullptr}, {"&", nullptr},
                            {"+", nullptr}}));
    }
    else if (lang == "sv")
    {
        extra.name = "åäö";
        extra.add_row(keys({{"å", "Å"}, {"ä", "Ä"}, {"ö", "Ö"}, {"é", "É"}, {"-", nullptr},
                            {"_", nullptr}, {"(", nullptr}, {")", nullptr}, {"&", nullptr},
                            {"+", nullptr}}));
    }
    else if (lang == "ru")
    {
        extra.name = "абв";
        extra.columns = 12;
        extra.add_row(keys({{"й", "Й"}, {"ц", "Ц"}, {"у", "У"}, {"к", "К"}, {"е", "Е"},
                            {"н", "Н"}, {"г", "Г"}, {"ш", "Ш"}, {"щ", "Щ"}, {"з", "З"},
                            {"х", "Х"}, {"ъ", "Ъ"}}));
        extra.add_row(keys({{"ф", "Ф"}, {"ы", "Ы"}, {"в", "В"}, {"а", "А"}, {"п", "П"},
                            {"р", "Р"}, {"о", "О"}, {"л", "Л"}, {"д", "Д"}, {"ж", "Ж"},
                            {"э", "Э"}, {"ё", "Ё"}}));
        extra.add_row(keys({{"я", "Я"}, {"ч", "Ч"}, {"с", "С"}, {"м", "М"}, {"и", "И"},
                            {"т", "Т"}, {"ь", "Ь"}, {"б", "Б"}, {"ю", "Ю"}, {"-", nullptr},
                            {"_", nullptr}, {".", nullptr}}));
    }
    else
    {
        extra.name = "äöü";
        extra.add_row(keys({{"ä", "Ä"}, {"ö", "Ö"}, {"ü", "Ü"}, {"ß", nullptr}, {"-", nullptr},
                            {"_", nullptr}, {"(", nullptr}, {")", nullptr}, {"&", nullptr},
                            {"+", nullptr}}));
    }
    // clang-format on
    extra.add_row({wide(ui::KeyKind::shift, 2), wide(ui::KeyKind::layout, 1),
                   wide(ui::KeyKind::space, 3), wide(ui::KeyKind::backspace, 2),
                   wide(ui::KeyKind::done, 2)});
    return {ui::KeyboardLayout::letters(), extra, ui::KeyboardLayout::symbols()};
}

namespace
{

using gfx::Color;
using gfx::Rect;

const Rect kPanel{200.0f, 92.0f, 1520.0f, 864.0f};

constexpr int kPlaceTag = 100;          // + index into the places
constexpr int kBookmarkTag = 600;       // + index into the pinned folders (shown after the places)
constexpr int kUpTag = 99;              // ".." up one folder
constexpr int kEntryTag = 1000;         // + index into entries_ (sorted)
constexpr int kJumpRows = 8;            // L2 / R2: a page of rows at a time
constexpr std::size_t kDeleteShown = 5; // names the delete question lists; the rest is counted
constexpr float kBarH = 50.0f;          // the path bar above the list
// The page has no sub-tabs: it starts level with the sidebar's top (user, 30.10.2026).
constexpr float kFilesTop = kTabY;

const Color kFolderInk = Color::rgb(0x6f9dff);
const Color kFileInk = Color::rgb(0xaab4d4);

enum class Glyph
{
    folder,
    file,
    link,
    up,
    drive,
    picked,
    unpicked, // a box without a check: the selection mode shows one before every entry
    bookmark, // a folder pinned among the places (20.12.2026): a star, as in the browser
};

// The row's sign, drawn with the kit's shapes like the sidebar's icons (29.10.2026: the list looked
// bare).
void draw_glyph(gfx::DrawList &list, Glyph glyph, float cx, float cy, float s, Color ink)
{
    const float x = cx - s * 0.5f;
    const float y = cy - s * 0.5f;
    const float t = std::max(2.0f, s * 0.08f);
    const Color clear{ink.r, ink.g, ink.b, 0.0f};
    switch (glyph)
    {
    case Glyph::folder:
        list.rounded_rect({x + s * 0.04f, y + s * 0.18f, s * 0.4f, s * 0.2f}, s * 0.06f, ink);
        list.rounded_rect({x + s * 0.04f, y + s * 0.28f, s * 0.92f, s * 0.56f}, s * 0.1f, ink);
        break;
    case Glyph::link:
        list.rounded_rect({x + s * 0.04f, y + s * 0.18f, s * 0.4f, s * 0.2f}, s * 0.06f, ink);
        list.bordered_rect({x + s * 0.04f, y + s * 0.28f, s * 0.92f, s * 0.56f}, s * 0.1f, clear, t,
                           ink);
        list.line(x + s * 0.36f, y + s * 0.7f, x + s * 0.64f, y + s * 0.46f, t, ink);
        list.line(x + s * 0.48f, y + s * 0.46f, x + s * 0.64f, y + s * 0.46f, t, ink);
        list.line(x + s * 0.64f, y + s * 0.46f, x + s * 0.64f, y + s * 0.6f, t, ink);
        break;
    case Glyph::file:
        list.bordered_rect({x + s * 0.18f, y + s * 0.06f, s * 0.64f, s * 0.88f}, s * 0.1f, clear, t,
                           ink);
        for (int i = 0; i < 3; ++i)
        {
            const float ly = y + s * (0.36f + 0.17f * static_cast<float>(i));
            list.line(x + s * 0.34f, ly, x + s * (i == 2 ? 0.54f : 0.66f), ly, t * 0.9f, ink);
        }
        break;
    case Glyph::up:
        list.line(cx, y + s * 0.24f, cx, y + s * 0.86f, t * 1.2f, ink);
        list.line(cx, y + s * 0.2f, x + s * 0.24f, y + s * 0.48f, t * 1.2f, ink);
        list.line(cx, y + s * 0.2f, x + s * 0.76f, y + s * 0.48f, t * 1.2f, ink);
        break;
    case Glyph::drive:
        list.bordered_rect({x + s * 0.04f, y + s * 0.26f, s * 0.92f, s * 0.48f}, s * 0.12f, clear,
                           t, ink);
        list.circle(x + s * 0.76f, cy, s * 0.07f, ink);
        list.line(x + s * 0.2f, cy, x + s * 0.5f, cy, t, ink);
        break;
    case Glyph::bookmark:
        list.star(cx, cy + s * 0.02f, s * 0.44f, ink);
        break;
    case Glyph::unpicked:
        list.bordered_rect({x + s * 0.1f, y + s * 0.1f, s * 0.8f, s * 0.8f}, s * 0.2f, clear,
                           t * 1.3f, ink);
        break;
    case Glyph::picked:
        list.rounded_rect({x + s * 0.06f, y + s * 0.06f, s * 0.88f, s * 0.88f}, s * 0.22f,
                          Color::rgb(0x3880ff));
        list.line(x + s * 0.28f, y + s * 0.52f, x + s * 0.44f, y + s * 0.68f, t * 1.3f,
                  Color::rgb(0xffffff));
        list.line(x + s * 0.44f, y + s * 0.68f, x + s * 0.74f, y + s * 0.34f, t * 1.3f,
                  Color::rgb(0xffffff));
        break;
    }
}

enum MenuTag
{
    kPick = 1,
    kCopy,
    kCut,
    kRename,
    kDelete,
    kMeasure,
    kView,
    kEdit,
    kEject,
    kPaste = 20,
    kForget,
    kNewFolder,
    kPickAll,
    kPickNone,
    kSort,
    kCancel,
    kReload,
    kPickMode,
    kMeasureAll,
    kMeasureStop,
    kConflictReplace = 40,
    kConflictKeep,
    kConflictSkip,
    kConflictCancel,
    kLineBefore = 60,
    kLineAfter,
    kLineDelete,
    kKeepEditing = 70,
    kDiscard,
    kSearch = 80, // the search (25.11.2026): also the keyboard's mode while the term is typed
    kSearchDeep,
    kSearchEnd,
    kGoto,
    kPerms = 90, // access rights (11.12.2026): the menu of choices, then one of them
    kPerm777,
    kPerm755,
    kPerm644,
    kPermDeep,
    kPermUndo, // the last change of this entry, back (11.12.2026)
    // Stufe 1 of the file manager (20.12.2026): pinned folders, a new text file, a typed path; the
    // last three are also the keyboard's modes
    kBmAdd = 100,
    kBmRemove,
    kBmRename,
    kNewFile,
    kPath,
    // Stufe 2 (20.12.2026): the results of the file manager's jobs, the largest files and folders,
    // a QR code that opens the browser's file manager on what is picked (to download it there)
    kResults = 110,
    kLargest,
    kResOpenDest,
    kResOpenFrom,
    kLgDirs,
    kLgArea,
    kLgRescan,
    kLgCancel,
    kQr,
    // Stufe 3 (21.12.2026): what a file is for - a payload, a package, an image of an NTFS drive
    kPlStart = 130,
    kPlAdd,
    kPlWithAdd,
    kPlGo,
    kPlReplace,
    kPlKeep,
    kPkgInfo,
    kPkgInstall,
    kPkgGo,
    kImgOpen,
    kImgClose,
    kClose,
    // Stufe 4 (21.12.2026): a ZIP or 7z looked at and unpacked; the target is also typed
    kArcLook = 150,
    kArcOut,
    kArcDest,
    kArcDel,
    kArcNames,
    kArcGo,
    // Network shares (21.12.2026): the window for a connection; its fields are also typed
    kNetNew = 170,
    kNetEdit,
    kNetRemove,
    kNetKind,
    kNetServer,
    kNetName,
    kNetUser,
    kNetPassword,
    kNetShare,
    kNetRemember,
    kNetFind,
    kNetSave,
    kNetMore,
    kNetMenu,        // open_ask_: the window comes (back)
    kNetRow = 200,   // + the row: a share the server has
    kResRow = 2000,  // + the row: a job of "Ergebnisse"
    kLgRow = 3000,   // + the row: a file or folder of "Größte Dateien"
    kAreaRow = 4000, // + the row: where "Größte Dateien" walks
};

enum Dialog
{
    kNone,
    kName,
    kViewer,
    kEditor,
    kPicture, // a PNG or JPEG shown whole: zoomed, moved, turned (20.12.2026)
    kQrDlg,   // the QR code for the browser (20.12.2026)
};

// The menus built anew when the console answers (the others show what the page knew when they
// opened).
enum MenuMode
{
    kMenuPlain,
    kMenuResults,
    kMenuResDetail,
    kMenuLargest,
    kMenuArea,
    kMenuPkg,
    kMenuArc,
    kMenuNet,
};

constexpr std::size_t kLargestShown = 8; // rows of "Größte Dateien": the menu does not scroll
constexpr float kMenuWidth = 560.0f;
constexpr float kWideMenu = 680.0f;    // "Ergebnisse" and "Größte Dateien"
constexpr std::size_t kMenuChars = 40; // characters of a menu row that holds a sentence

constexpr float kPicturePanStep = 120.0f;     // a press of the D-pad moves the picture this far
constexpr float kPictureStickSpeed = 1100.0f; // the left stick moves it up to this far a second

constexpr std::size_t kSharesShown = 5; // rows of a server's shares at a time

constexpr int kArcShown = 2000; // entries of an archive the page asks for

constexpr int kEditLineMode = 90; // name_mode_ of the keyboard when it edits one line of the editor
constexpr int kEditRows = 18;     // lines on the editor's page

std::string json_text(const std::string &s)
{
    std::string out = "\"";
    for (const char c : s)
    {
        if (c == '"' || c == '\\')
            out += '\\';
        if (static_cast<unsigned char>(c) >= 0x20)
            out += c;
    }
    return out + "\"";
}

std::string join(const std::string &folder, const std::string &name)
{
    return folder == "/" ? "/" + name : folder + "/" + name;
}

std::string base_of(const std::string &path)
{
    const std::size_t s = path.find_last_of('/');
    return s == std::string::npos ? path : path.substr(s + 1);
}

class FilesPage final : public Page
{
  public:
    void init(const ui::Theme &theme) override
    {
        theme_ = theme;
        list_.style.theme = theme;
        list_.style.panel = true;
        list_.style.row_height = 76.0f;
        list_.style.title_size = 23.0f;
        list_.style.subtitle_size = 18.0f;
        list_.style.value_size = 20.0f;
        list_.style.highlight.kind = ui::HighlightKind::bar;
        list_.style.badge_column = true;
        list_.style.value_width = 130.0f; // the badges line up
        list_.style.leading_width = 40.0f;
        list_.leading =
            [this](ui::Canvas &canvas, const Rect &box, const ui::ListItem &item, int, float)
        { draw_glyph(canvas.list, glyph_of(item), box.cx(), box.cy(), 34.0f, ink_of(item)); };
        list_.set_bounds(
            {kLeftX, kFilesTop + kBarH + 14.0f, kLeftW, kBottom - kFilesTop - kBarH - 14.0f});

        info_.style.theme = theme;
        info_.style.panel = false;
        info_.style.label_size = 20.0f;
        info_.style.value_size = 21.0f;
        info_.style.row_height = 40.0f;
        info_.style.max_lines = 1;
        info_.set_bounds({kRightX + 30.0f, kFilesTop + 158.0f, kRightW - 60.0f,
                          220.0f}); // under the sign and the line

        menu_.style.theme = solid_theme(theme);
        menu_.style.width = kMenuWidth;
        menu_.style.scrim = 0.35f;
        menu_.set_bounds({kMargin, 40.0f, 1824.0f - kMargin, 920.0f});

        ask_.init(theme);

        keys_.style.theme = theme;
        keys_.style.bindings = ui::KeyboardBindings::standard();
        keys_.style.space_label = "Leerzeichen"; // "Leer" reads "Empty"
        keys_.style.done_label = "Fertig";
        keys_.style.max_length = 120;
        keys_.set_layouts(german_layouts());
        keys_.set_bounds({kPanel.x + 120.0f, kPanel.y + 330.0f, kPanel.w - 240.0f, 420.0f});
        keys_.on_text = [this](std::string_view utf8) { name_.append(utf8); };
        keys_.on_backspace = [this]
        {
            // one UTF-8 character
            while (!name_.empty() && (static_cast<unsigned char>(name_.back()) & 0xC0) == 0x80)
                name_.pop_back();
            if (!name_.empty())
                name_.pop_back();
        };
    }

    void absorb(const Snapshot &data) override
    {
        places_ = data.fs_places;
        bookmarks_ = data.fs_bookmarks;
        ntfs_kraken_ = data.fs_ntfs_kraken;
        note_eject(data.usb_eject);
        job_ = data.fs_job;
        // the clipboard after "Hier einfügen" (audit 30.11.2026 abends, as the browser): forgotten
        // once its job is done; a refused paste keeps it, to paste again elsewhere. A copy too
        // waits for the end since 13.12.2026: it counts and checks the room in the job now
        // (12.12.2026), so "nicht genug Platz" or "Abbrechen" while it counts came after the
        // clipboard was gone (paste_wait_step, files_edit.hpp)
        if (paste_wait_ != 0 && job_.dest == paste_dest_ &&
            job_.kind == (clip_move_ ? "move" : "copy"))
        {
            // an end after the paste (younger than the one there was then): a job that ran between
            // two polls; the end of an earlier job into the same folder is not this paste's (second
            // review 30.11.2026 abends)
            const float since = clock_ - paste_clock_;
            const bool new_end =
                job_.finished_ago_s >= 0 &&
                (paste_base_ago_ < 0 || static_cast<float>(job_.finished_ago_s) + 1.0f <
                                            static_cast<float>(paste_base_ago_) + since);
            const bool seen = job_.active || new_end;
            bool clear = false;
            paste_wait_ = paste_wait_step(paste_wait_, seen, job_.active, job_.finished_ago_s,
                                          job_.state, clear);
            if (clear)
                clip_paths_.clear();
        }
        // No job came: the console refused the paste, the clipboard stays. The job is looked at
        // first and the time runs from the last thing that can delay it - the console counts the
        // tree before it answers, and a question about names waits for the user: with the 20 s
        // from the paste, a move answered later ran to its end while the clipboard still said
        // "Ausgeschnitten" (audit 04.12.2026).
        if (paste_wait_ == 1 && (conflict_ask_ || conflict_menu_))
            paste_deadline_ = clock_ + kPasteWait;
        if (paste_wait_ == 1 && clock_ > paste_deadline_)
            paste_wait_ = 0;
        if (data.fs_conflict.seq != conflict_seq_)
        {
            conflict_seq_ = data.fs_conflict.seq;
            conflict_names_ = data.fs_conflict.names;
            conflict_dest_ = data.fs_conflict.dest;
            conflict_ask_ = !conflict_names_.empty();
        }
        sizes_ = data.fs_sizes;
        tz_ = data.config.tz_offset_min;
        // The entry under the cursor, by its path: when the rows move under it (hits that keep
        // coming in, a folder read again) the cursor follows the entry, not the row number
        // (audit 26.11.2026).
        std::string focus_path;
        if (const FsEntry *was = focused_entry())
            focus_path = path_of(*was);
        if (data.fs_search.seq != search_seq_)
        {
            search_seq_ = data.fs_search.seq;
            search_ = data.fs_search;
            if (search_.state != "running")
                search_sent_ = false; // the console has answered: nothing is under way that this
                                      // page does not know of
            if (search_deep_ && !search_q_.empty())
                sort_entries();
        }
        const bool new_list = data.fs_list.seq != list_seq_;
        if (data.fs_list.seq != list_seq_)
        {
            list_seq_ = data.fs_list.seq;
            const bool same = data.fs_list.path == shown_path_;
            folder_ = data.fs_list;
            if (!same)
            {
                shown_path_ = folder_.path;
                end_search();
                picked_.clear();
                pick_mode_ = false;
                stop_measure();
                list_.set_focus(0);
                focus_path.clear();
            }
            else if (deep_on() && !search_q_.empty() && search_.state != "running" &&
                     search_.state != "cancelled" &&
                     !search_sent_) // a search the person stopped is not started again
            {
                // the same folder read again (a job ended, a rename, "Aktualisieren"): the hits are
                // of the state before it, so the console searches again (the deleted hit stayed in
                // the list)
                search_sent_ = true;
                source().files_search(folder_.path, search_q_);
            }
            // a read that failed says nothing about the entries, and a cut list not everything
            if (same && folder_.error.empty() && !folder_.truncated)
                forget_gone_picks();
            sort_entries();
        }
        if (dialog_ == kEditor && edit_loading_ && data.fs_view.seq != view_seq_)
        {
            // only the answer for this file counts: one for another (asked before, arriving late)
            // is let go
            const bool mine = view_matches(data.fs_view, edit_path_);
            view_seq_ = data.fs_view.seq;
            edit_loading_ = !mine;
            const FsView &v = data.fs_view;
            if (mine && !v.error.empty())
                edit_error_ = v.error;
            else if (mine && (v.truncated || v.text.size() > kEditMaxBytes))
                edit_error_ = "Diese Datei ist zu groß für den Editor (über 64 KiB).";
            else if (mine)
            {
                edit_text_ = split_edit_text(v.text);
                if (!edit_text_.error.empty())
                    edit_error_ = edit_text_.error;
                else
                {
                    edit_before_ = edit_text_.lines;
                    edit_ready_ = true;
                    update_marks();
                }
            }
        }
        if (data.fs_write.seq != write_seq_)
        {
            write_seq_ = data.fs_write.seq;
            if (edit_saving_ && dialog_ == kEditor)
            {
                edit_saving_ = false;
                if (data.fs_write.ok)
                {
                    saved_name_ = base_of(edit_path_);
                    saved_t_ = clock_;
                    dialog_ = kNone;
                    source().files_open(folder_.path); // the size and the time are new
                }
                else
                    edit_error_ = data.fs_write.error;
            }
        }
        if (dialog_ == kViewer && !arc_view_ && data.fs_view.seq != view_seq_)
        {
            view_seq_ = data.fs_view.seq;
            if (view_matches(data.fs_view,
                             view_path_)) // an answer for another file, arriving late, is let go
            {
                view_ = data.fs_view;
                view_lines_ = split_lines(view_.text);
                view_top_ = 0;
            }
        }
        if (dialog_ != kViewer)
            view_seq_ = data.fs_view.seq;
        if (data.fs_picture.seq != picture_seq_)
        {
            picture_seq_ = data.fs_picture.seq;
            if (dialog_ == kPicture && data.fs_picture.path == picture_path_)
                picture_info_ = data.fs_picture;
        }
        // "Neue Textdatei": the file made opens in the editor; a name taken brings the keyboard
        // back with it
        if (data.fs_made.seq != made_seq_)
        {
            made_seq_ = data.fs_made.seq;
            if (made_wait_ && dialog_ == kNone && data.fs_made.folder == folder_.path)
            {
                made_wait_ = false;
                if (!data.fs_made.error.empty() || data.fs_made.path.empty())
                {
                    open_name(kNewFile);
                    name_ = data.fs_made.name;
                    name_error_ = data.fs_made.error;
                    keys_.set_length(static_cast<int>(name_.size()));
                }
                else
                    open_editor(data.fs_made.path);
            }
        }
        absorb_stage2(data);
        absorb_net(data.fs_net);
        if (new_list && folder_.code == "smb_login" && net_.busy.empty() && !modal())
        {
            // the password of the share is missing or no longer right: the window asks for it
            path_step_ = 0;
            read_net(folder_.path, folder_.error);
            open_ask_ = kNetMenu;
        }
        rebuild();
        if (new_list && path_step_ != 0)
            follow_typed_path();
        if (!focus_path.empty() && came_from_.empty())
        {
            const FsEntry *now = focused_entry();
            if (now == nullptr || path_of(*now) != focus_path)
                focus_entry_at(focus_path);
        }
    }

    void enter() override
    {
        list_.enter();
        if (!entered_)
        {
            entered_ = true;
            source().files_open({});
        }
    }

    void show_folder(const std::string &path, ui::Feedback &feedback) override
    {
        entered_ = true; // not the places: this folder
        end_search();
        open(path, feedback);
    }

    bool modal() const override
    {
        return menu_.is_open() || dialog_ != kNone || ask_.is_open();
    }

    void handle(const InputFrame &input, ui::Feedback &feedback) override
    {
        if (ask_.is_open())
        {
            // "Löschen" (the second button) is the only way to delete; back, "Abbrechen" and
            // anything else leave everything as it was
            if (ask_.handle(input, feedback))
            {
                if (!net_remove_.empty())
                {
                    leave_drive(net_path_);
                    source().files_post("network", "{\"action\":\"remove\",\"name\":" +
                                                       json_text(net_remove_) + "}");
                }
                else
                    source().files_delete(delete_paths_);
                picked_.clear();
                pick_mode_ = false;
                key_.clear();
                rebuild();
            }
            if (!ask_.is_open())
            {
                delete_paths_.clear();
                net_remove_.clear();
            }
            return;
        }
        if (conflict_ask_ && !menu_.is_open() && dialog_ == kNone)
        {
            conflict_ask_ = false;
            open_conflict_menu(feedback);
        }
        if (!net_open_.empty())
        {
            // the connection is saved: the window goes, the share opens
            if (menu_.is_open() && menu_mode_ == kMenuNet)
                menu_.close(feedback);
            menu_mode_ = kMenuPlain;
            const std::string to = net_open_;
            net_open_.clear();
            if (to == folder_.path)
                source().files_open(to);
            else
                open(to, feedback);
            return;
        }
        if (open_ask_ != 0 && !menu_.is_open() && dialog_ == kNone)
        {
            const int ask = open_ask_;
            open_ask_ = 0;
            if (ask == kPlReplace)
                open_replace_menu(feedback);
            else if (ask == kArcOut)
                open_unpack_menu(arc_row(kArcDest), feedback);
            else if (ask == kNetMenu)
                open_net_menu(net_focus_, feedback);
            else
                open_package_menu(feedback);
        }
        if (menu_.is_open())
        {
            const ui::Event event = menu_.handle(input, feedback);
            if (menu_mode_ == kMenuNet && event != ui::Event::activated && !menu_.is_open())
                net_ = NetForm{}; // given up: the password is not kept
            if (event == ui::Event::activated)
                run(menu_.items()[static_cast<std::size_t>(menu_.focus())].tag, feedback);
            // closed without an answer (back): the copy or move is given up
            if (conflict_menu_ && !menu_.is_open())
            {
                conflict_menu_ = false;
                paste_wait_ = 0; // no job will come, the clipboard stays
                source().files_conflict({});
            }
            if (!menu_.is_open())
                menu_mode_ = kMenuPlain; // run() set it again when it opened another
            return;
        }
        if (dialog_ == kName)
        {
            keys_.set_length(static_cast<int>(name_.size()));
            const ui::Event event = keys_.handle(input, feedback);
            if (event == ui::Event::cancelled)
            {
                if (name_mode_ == kEditLineMode)
                    cancel_line_edit();
                dialog_ = name_mode_ == kEditLineMode ? kEditor : kNone;
                if (name_mode_ == kArcDest)
                    open_ask_ = kArcOut; // back to the menu it was typed for
                if (net_field(name_mode_))
                    open_ask_ = kNetMenu;
                forget_typed_password();
                feedback.play(audio::Cue::back);
            }
            else if (event == ui::Event::activated)
                submit_name(feedback);
            return;
        }
        if (dialog_ == kViewer)
        {
            const int page = 18;
            if (arc_view_ && input.is_pressed(Action::confirm) && arc_can_unpack())
            {
                dialog_ = kNone;
                arc_dest_ = arc_.dest;
                open_unpack_menu(arc_row(kArcGo), feedback);
                return;
            }
            if (input.is_pressed(Action::back) || input.is_pressed(Action::confirm))
            {
                dialog_ = kNone;
                feedback.play(audio::Cue::back);
            }
            else if (input.nav == Direction::down)
                view_top_ = std::min(view_top_ + 1,
                                     std::max(0, static_cast<int>(view_lines_.size()) - page));
            else if (input.nav == Direction::up)
                view_top_ = std::max(0, view_top_ - 1);
            return;
        }
        if (dialog_ == kEditor)
        {
            handle_editor(input, feedback);
            return;
        }
        if (dialog_ == kPicture)
        {
            handle_picture(input, feedback);
            return;
        }
        if (dialog_ == kQrDlg)
        {
            if (input.is_pressed(Action::back) || input.is_pressed(Action::confirm))
            {
                dialog_ = kNone;
                feedback.play(audio::Cue::back);
            }
            return;
        }
        if (input.is_pressed(Action::back) && pick_mode_)
        {
            // O ends the selection first (what is checked stays checked), the next O goes back
            pick_mode_ = false;
            feedback.play(audio::Cue::back);
            return;
        }
        if (input.is_pressed(Action::back) && !search_q_.empty())
        {
            // O ends the search first: the folder is shown whole again
            end_search();
            sort_entries();
            key_.clear();
            rebuild();
            feedback.play(audio::Cue::back);
            return;
        }
        if (input.is_pressed(Action::back) && !folder_.path.empty())
        {
            go_back(feedback);
            return;
        }
        if (jump(input, feedback))
            return;
        const int before = list_.focus();
        const ui::Event event = list_.handle(input, feedback);
        if (list_.focus() != before)
            refresh_info();
        if (event == ui::Event::activated)
        {
            activate(feedback);
            return;
        }
        if (input.is_pressed(Action::west))
        {
            open_entry_menu(feedback);
            return;
        }
        if (input.is_pressed(Action::north))
            open_page_menu(feedback);
    }

    void update(float dt) override
    {
        clock_ += dt;
        if (!gone_mount_.empty())
        {
            // the drive the page was in is gone: back to the places, and what was cut or copied
            // from it is gone with it
            if (inside(clip_root_, gone_mount_))
                clip_paths_.clear();
            gone_mount_.clear();
            history_.clear();
            picked_.clear();
            pick_mode_ = false;
            source().files_open({});
        }
        list_.update(dt);
        info_.update(dt);
        menu_.update(dt);
        ask_.update(dt);
        step_measure();
        if (dialog_ == kName)
            keys_.update(dt);
        if (dialog_ == kPicture)
            update_picture(dt);
        if (dialog_ != kNone)
            faded_ = dialog_; // what the overlay shows while it fades out
        shown_.target = dialog_ != kNone ? 1.0f : 0.0f;
        shown_.update(dt, 14.0f);
    }

    void draw(ui::Canvas &canvas) const override
    {
        gfx::DrawList &list = canvas.list;
        const ui::Fonts &fonts = canvas.fonts;
        ui::Painter paint(list, fonts, theme_);
        const std::string where = folder_.path.empty() ? "Orte" : folder_.path;
        draw_path_bar(canvas, paint);
        list_.draw(canvas);

        const Rect card{kRightX, kFilesTop, kRightW, kBottom - kFilesTop};
        paint.panel(card);
        const FsEntry *e = focused_entry();
        const FsPlace *pl = focused_place();
        const FsBookmark *bm = focused_bookmark();
        // names stay as they are: a folder "Spiele" is no word of the app
        const std::string title = e != nullptr           ? i18n::as_is(e->name)
                                  : pl != nullptr        ? pl->label
                                  : bm != nullptr        ? i18n::as_is(bm->label)
                                  : folder_.path.empty() ? base_or_root(where)
                                                         : i18n::as_is(base_or_root(where));
        // a large sign beside the name, then what it is
        const Glyph sign = e != nullptr    ? entry_glyph(*e)
                           : pl != nullptr ? Glyph::drive
                           : bm != nullptr ? Glyph::bookmark
                                           : Glyph::folder;
        const Rect tile{card.x + 30.0f, card.y + 30.0f, 84.0f, 84.0f};
        list.rounded_rect(tile, 20.0f, Color::rgb(0x3880ff, 0.14f));
        draw_glyph(list, sign, tile.cx(), tile.cy(), 50.0f,
                   sign == Glyph::file       ? kFileInk
                   : sign == Glyph::bookmark ? kWarning
                                             : kFolderInk);
        ui::text(list, fonts.display, ui::fit_label(paint, title, 30.0f, card.w - 180.0f),
                 tile.x + tile.w + 24.0f, card.y + 70.0f, 30.0f, kInk);
        ui::text(list, fonts.regular,
                 ui::fit_label(paint, card_subtitle(e, pl, where), 19.0f, card.w - 180.0f),
                 tile.x + tile.w + 24.0f, card.y + 102.0f, 19.0f, kMuted);
        list.line(card.x + 30.0f, card.y + 140.0f, card.x + card.w - 30.0f, card.y + 140.0f, 1.0f,
                  Color::rgb(0x3880ff, 0.18f));
        info_.draw(canvas);

        float y = card.y + 400.0f;
        // the places, while a Kraken Mount sent by hand mounts NTFS sticks itself (19.12.2026)
        if (folder_.path.empty() && ntfs_kraken_)
            y = note_card(canvas, paint, card, y, "NTFS-Laufwerke bei Kraken Mount",
                          "Ein selbst geladenes Kraken Mount h\xC3\xA4ngt NTFS-Laufwerke gerade "
                          "selbst ein. Damit nicht zwei Programme auf einen Stick schreiben, "
                          "zeigt die App sie erst wieder, wenn es beendet ist.",
                          kWarning);
        if (!folder_.path.empty() && !folder_.writable)
            y = !folder_.read_only_why.empty()
                    ? note_card(canvas, paint, card, y, "Nur lesbar", folder_.read_only_why,
                                kWarning)
                    : note_card(canvas, paint, card, y, "Nur ansehen",
                                "Gesperrt: \xE2\x80\x9E/\xE2\x80\x9C selbst, "
                                "/dev, /proc, Verknüpfungen und "
                                "nicht eingesteckte Laufwerke",
                                kWarning);
        // the system area may be changed since 11.12.2026 (user: "wirklich alles"); the page says
        // that a mistake there can cost games, saves or the console
        if (!folder_.path.empty() && folder_.system && folder_.writable)
            y = note_card(
                canvas, paint, card, y, "Systembereich der Konsole",
                "Hier l\xC3\xA4sst sich alles \xC3\xA4ndern. Ein Fehlgriff kann Spiele, Apps, "
                "Spielst\xC3\xA4nde oder die Konsole selbst unbrauchbar machen \xE2\x80\x93 "
                "bitte vorsichtig arbeiten.",
                kWarning);
        if (!clip_paths_.empty())
            y = note_card(canvas, paint, card, y,
                          std::string(clip_move_ ? "Ausgeschnitten: " : "Kopiert: ") +
                              std::to_string(clip_paths_.size()) +
                              (clip_paths_.size() == 1 ? " Eintrag" : " Einträge"),
                          clip_from_.empty() ? std::string("Mehr → Hier einfügen")
                                             : "aus " + clip_from_ + " · Mehr → Hier einfügen",
                          kBlue);
        if (pick_mode_ || !picked_.empty())
            y = note_card(canvas, paint, card, y,
                          picked_.empty() ? std::string("Nichts ausgewählt")
                                          : std::to_string(picked_.size()) + " ausgewählt",
                          pick_mode_
                              ? std::string("X-Taste setzt den Haken · O-Taste beendet die Auswahl")
                              : std::string("Quadrat-Taste: Kopieren, Ausschneiden, Löschen …"),
                          kBlue);
        if (!search_q_.empty())
            y = note_card(canvas, paint, card, y,
                          "Suche: \xE2\x80\x9E" + search_q_ + "\xE2\x80\x9C", search_note(), kBlue);
        if (measuring())
            y = note_card(canvas, paint, card, y, "Größen werden gemessen",
                          std::to_string(measure_done_) + " von " + std::to_string(measure_total_) +
                              " · Mehr: Messen beenden",
                          kBlue);
        if (eject_.running)
            y = note_card(canvas, paint, card, y, "Wird ausgeworfen …",
                          eject_.mount +
                              " · Bitte noch nicht abziehen, bis „Ausgeworfen“ erscheint.",
                          kWarning);
        else if (!eject_note_.empty() && clock_ - eject_note_t_ < 12.0f)
            y = note_card(canvas, paint, card, y,
                          eject_note_ok_ ? "Ausgeworfen" : "Nicht ausgeworfen", eject_note_,
                          eject_note_ok_ ? kGood : kCritical);
        else if (pl != nullptr && pl->image)
            y = note_card(canvas, paint, card, y, "Abbild schließen",
                          "Quadrat-Taste · die Datei bleibt, wie sie ist", kBlue);
        else if (pl != nullptr && is_net_path(pl->path))
            y = note_card(canvas, paint, card, y,
                          pl->fs == "smb"   ? "Netzwerkfreigabe"
                          : pl->fs == "dav" ? "WebDAV-Server"
                                            : "FTP-Server",
                          "Quadrat-Taste · Verbindung bearbeiten oder entfernen", kBlue);
        else if (pl != nullptr && pl->ejectable && pl->fs == "ntfs")
            y = note_card(canvas, paint, card, y, "Sicher auswerfen",
                          "Quadrat-Taste · schreibt Ausstehendes auf den Stick, dann abziehen",
                          kBlue);
        else if (pl != nullptr && pl->ejectable)
            y = eject_.available
                    ? note_card(canvas, paint, card, y, "Sicher auswerfen",
                                "Quadrat-Taste · vor dem Abziehen des Laufwerks", kBlue)
                    : note_card(
                          canvas, paint, card, y, "Auswerfen nicht möglich",
                          "ShadowMountPlus läuft, ist aber älter als 1.7beta10 oder antwortet "
                          "nicht. Aktualisieren oder beenden: Ohne ShadowMountPlus wirft die "
                          "App selbst aus.",
                          kWarning);
        if (bm != nullptr)
            y = note_card(canvas, paint, card, y, "Lesezeichen",
                          "Quadrat-Taste \xC2\xB7 umbenennen oder l\xC3\xB6sen", kBlue);
        if (!saved_name_.empty() && clock_ - saved_t_ < 6.0f)
            y = note_card(canvas, paint, card, y, "Gespeichert", saved_name_, kGood);

        // the job at the bottom
        const float jy = kBottom - 200.0f;
        if (job_.active ||
            (job_.finished_ago_s >= 0 && job_.finished_ago_s < 60 && !job_.kind.empty()))
        {
            list.line(card.x + 30.0f, jy, card.x + card.w - 30.0f, jy, 1.0f,
                      Color::rgb(0x3880ff, 0.18f));
            const char *what = job_.kind == "move"     ? "Verschieben"
                               : job_.kind == "delete" ? "Löschen"
                               : job_.kind == "unpack" ? "Entpacken"
                                                       : "Kopieren";
            if (job_.active && job_.state == "counting")
            {
                // copy and move count what they take first, in the job (12.12.2026: 205,000
                // files on a USB stick took the request past the two minutes this page waited,
                // and the screen stood still); no percent yet: the total is what is counted. A
                // delete counts first when its plan ran out of time (more than 8 s of counting)
                ui::text(list, fonts.semibold,
                         std::string(job_.kind == "delete" ? "Löschen: zähle Dateien …"
                                     : job_.kind == "move" ? "Verschieben: zähle Dateien …"
                                                           : "Kopieren: zähle Dateien …"),
                         card.x + 30.0f, jy + 40.0f, 22.0f, kInk);
                ui::text(list, fonts.regular,
                         ui::fit_label(paint, format_job_route(job_.kind, job_.from, job_.dest),
                                       16.0f, card.w - 60.0f),
                         card.x + 30.0f, jy + 64.0f, 16.0f, kMuted);
                std::string amount = std::to_string(job_.files_total) + " Dateien gezählt";
                if (job_.folders_total > 0)
                    amount += " · " + std::to_string(job_.folders_total) + " Ordner";
                if (job_.bytes_total > 0)
                    amount += " · " + format_bytes(job_.bytes_total);
                ui::text(list, fonts.regular, ui::fit_label(paint, amount, 18.0f, card.w - 60.0f),
                         card.x + 30.0f, jy + 100.0f, 18.0f, kMuted);
                // fitted like the lines around it: the French sentence is wider than the card
                ui::text(
                    list, fonts.regular,
                    ui::fit_label(paint,
                                  job_.kind == "delete"
                                      ? "Danach beginnt das Löschen."
                                      : "Danach prüft die Konsole den Platz im Ziel und beginnt.",
                                  18.0f, card.w - 60.0f),
                    card.x + 30.0f, jy + 126.0f, 18.0f, kMuted);
                ui::text(list, fonts.regular,
                         ui::fit_label(paint, job_.current, 18.0f, card.w - 60.0f), card.x + 30.0f,
                         jy + 150.0f, 18.0f, kMuted);
            }
            else if (job_.active)
            {
                ui::text(list, fonts.semibold,
                         ui::fit_label(paint,
                                       format_job_title(job_.kind, job_.items_done, job_.items) +
                                           " · " + std::to_string(job_.percent) + " %",
                                       22.0f, card.w - 60.0f),
                         card.x + 30.0f, jy + 40.0f, 22.0f, kInk);
                // from where to where
                ui::text(list, fonts.regular,
                         ui::fit_label(paint, format_job_route(job_.kind, job_.from, job_.dest),
                                       16.0f, card.w - 60.0f),
                         card.x + 30.0f, jy + 64.0f, 16.0f, kMuted);
                const Rect bar{card.x + 30.0f, jy + 80.0f, card.w - 60.0f, 12.0f};
                list.rounded_rect(bar, 6.0f, Color::rgb(0x3880ff, 0.18f));
                list.rounded_rect(
                    {bar.x, bar.y,
                     bar.w * static_cast<float>(std::clamp(job_.percent, 0, 100)) / 100.0f, bar.h},
                    6.0f, kBlue);
                std::string amount = format_job_amount(
                    job_.kind, job_.files_done, job_.files_total, job_.folders_done,
                    job_.bytes_total > 0
                        ? format_bytes(job_.bytes_done) + " von " + format_bytes(job_.bytes_total)
                        : std::string());
                // how fast, and how long it still takes (the app measures it)
                if (job_.rate_bps > 0)
                    amount += " · " + format_rate(job_.rate_bps);
                if (job_.eta_s > 0)
                    amount += " · noch ca. " + format_eta(job_.eta_s);
                ui::text(list, fonts.regular, ui::fit_label(paint, amount, 18.0f, card.w - 60.0f),
                         card.x + 30.0f, jy + 122.0f, 18.0f, kMuted);
                ui::text(list, fonts.regular,
                         ui::fit_label(paint, job_.current, 18.0f, card.w - 60.0f), card.x + 30.0f,
                         jy + 150.0f, 18.0f, kMuted);
            }
            else
            {
                const bool ok = job_.state == "done";
                ui::text(list, fonts.semibold,
                         std::string(what) + (ok                          ? " fertig"
                                              : job_.state == "cancelled" ? " abgebrochen"
                                                                          : " fehlgeschlagen"),
                         card.x + 30.0f, jy + 40.0f, 22.0f, ok ? kGood : kWarning);
                paragraph(canvas, !job_.error.empty() ? job_.error : job_.note, card.x + 30.0f,
                          jy + 76.0f, card.w - 60.0f, kMuted, 3);
            }
        }
    }

    void draw_overlay(ui::Canvas &canvas) const override
    {
        const float amount = shown_.value;
        if (amount <= 0.01f)
        {
            menu_.draw(canvas);
            ask_.draw(canvas);
            return;
        }
        gfx::DrawList &list = canvas.list;
        const ui::Fonts &fonts = canvas.fonts;
        list.rounded_rect({0.0f, 0.0f, 1920.0f, 1080.0f}, 0.0f, kNavy.with_alpha(0.78f * amount));
        list.push_opacity(amount);
        const Rect panel{kPanel.x, kPanel.y + 24.0f * (1.0f - amount), kPanel.w, kPanel.h};
        ui::Painter paint(list, fonts, theme_);
        solid_floor(list, panel, theme_.radius_card);
        solid_floor(list, panel, theme_.radius_card);
        paint.panel(panel);
        ui::HintLayout layout;
        layout.size = 34.0f;
        layout.text_size = 21.0f;
        layout.cy = panel.y + panel.h - 42.0f;
        const ui::GlyphStyle glyphs = ui::GlyphStyle::dark();
        const Dialog shown = dialog_ != kNone ? dialog_ : faded_;
        if (shown == kName)
        {
            const bool line_mode = name_mode_ == kEditLineMode;
            ui::text(list, fonts.display,
                     line_mode ? "Zeile " + std::to_string(edit_line_ + 1) + " ändern"
                               : std::string(name_title()),
                     panel.x + 40.0f, panel.y + 66.0f, 36.0f, kInk);
            ui::text(list, fonts.regular,
                     ui::fit_label(paint, line_mode ? edit_path_ : name_subtitle(), 21.0f,
                                   panel.w - 80.0f),
                     panel.x + 40.0f, panel.y + 104.0f, 21.0f, kMuted);
            const Rect field{panel.x + 120.0f, panel.y + 160.0f, panel.w - 240.0f, 84.0f};
            list.rounded_rect(field, 14.0f, Color::rgb(0x3880ff, 0.12f));
            const std::string typed = line_mode                    ? edit_display(name_)
                                      : name_mode_ == kNetPassword ? net_typing_text(name_)
                                                                   : name_;
            const std::string shown = ui::fit_label(paint, typed, 32.0f, field.w - 60.0f);
            ui::text(list, fonts.semibold, shown, field.x + 28.0f, field.y + 54.0f, 32.0f, kInk);
            if (std::fmod(clock_, 1.0f) < 0.6f)
            {
                const float cx = field.x + 30.0f + fonts.semibold.font->measure(shown, 32.0f);
                list.rounded_rect({cx, field.y + 22.0f, 3.0f, 40.0f}, 1.5f, kBlue);
            }
            if (!name_error_.empty())
                ui::text(list, fonts.regular, name_error_, field.x, field.y + field.h + 36.0f,
                         21.0f, kCritical);
            keys_.draw(canvas);
            const ui::Hint hints[] = {{ui::Button::square, "Zeichen löschen"},
                                      {ui::Button::triangle, "Leerzeichen"},
                                      {ui::Button::circle, "Abbrechen"}};
            ui::draw_hints(list, fonts, glyphs, hints, 3, panel.x + 40.0f, false, layout);
        }
        else if (shown == kEditor)
        {
            draw_editor(canvas, paint, panel, layout, glyphs);
        }
        else if (shown == kPicture)
        {
            draw_picture(canvas, paint, panel, layout, glyphs);
        }
        else if (shown == kQrDlg)
        {
            draw_qr(canvas, paint, panel, layout, glyphs);
        }
        else
        {
            ui::text(list, fonts.display,
                     ui::fit_label(paint, base_of(view_.path), 36.0f, panel.w - 80.0f),
                     panel.x + 40.0f, panel.y + 66.0f, 36.0f, kInk);
            std::string about = view_.path;
            if (arc_view_ && view_.seq != 0 && view_.error.empty())
                about = arc_files() + " · " + format_bytes(arc_.bytes) + " · gepackt " +
                        format_bytes(arc_.packed);
            if (view_.truncated)
                about += " · nur der Anfang";
            ui::text(list, fonts.regular, ui::fit_label(paint, about, 21.0f, panel.w - 80.0f),
                     panel.x + 40.0f, panel.y + 104.0f, 21.0f, kMuted);
            if (view_.seq == 0 || (view_.path.empty() && view_.error.empty()))
                ui::text(list, fonts.semibold, "Wird geladen …", panel.x + panel.w * 0.5f,
                         panel.y + 420.0f, 30.0f, kInk, gfx::Align::center);
            else if (!view_.error.empty())
                paragraph(canvas, view_.error, panel.x + 40.0f, panel.y + 200.0f, panel.w - 80.0f,
                          kCritical, 4);
            else
            {
                float y = panel.y + 160.0f;
                for (int i = view_top_;
                     i < static_cast<int>(view_lines_.size()) && y < panel.y + panel.h - 90.0f; ++i)
                {
                    const auto n = static_cast<std::size_t>(i);
                    const float side = arc_view_ ? 200.0f : 0.0f; // the sizes of an archive's files
                    ui::text(list, fonts.regular,
                             ui::fit_label(paint, view_lines_[n], 20.0f, panel.w - 80.0f - side),
                             panel.x + 40.0f, y, 20.0f, kInk.with_alpha(0.9f));
                    if (arc_view_ && n < arc_.entries.size())
                        ui::text(list, fonts.regular,
                                 arc_.entries[n].type == "file" ? format_bytes(arc_.entries[n].size)
                                 : arc_.entries[n].type == "link" ? std::string("Verknüpfung")
                                                                  : std::string(),
                                 panel.x + panel.w - 40.0f, y, 20.0f, kMuted, gfx::Align::right);
                    y += 30.0f;
                }
            }
            const ui::Hint hints[] = {{ui::Button::circle, "Schließen"},
                                      {ui::Button::cross, "Entpacken"}};
            ui::draw_hints(list, fonts, glyphs, hints, arc_view_ && arc_can_unpack() ? 2 : 1,
                           panel.x + 40.0f, false, layout);
            if (arc_view_ && !arc_.why.empty() && view_.seq != 0)
                ui::text(list, fonts.regular,
                         ui::fit_label(paint, arc_.why, 21.0f, panel.w - 320.0f),
                         panel.x + panel.w - 40.0f, panel.y + panel.h - 36.0f, 21.0f, kCritical,
                         gfx::Align::right);
        }
        list.pop_opacity();
        menu_.draw(canvas);
        ask_.draw(canvas);
    }

    // The line editor: the lines with their numbers, the focused one lit, a mark before every line
    // that was changed or put in (user, 13.11.2026: a controller types one line at a time).
    void draw_editor(ui::Canvas &canvas, ui::Painter &paint, const Rect &panel,
                     const ui::HintLayout &layout, const ui::GlyphStyle &glyphs) const
    {
        gfx::DrawList &list = canvas.list;
        const ui::Fonts &fonts = canvas.fonts;
        ui::text(list, fonts.display,
                 ui::fit_label(paint, "Bearbeiten: " + base_of(edit_path_), 36.0f, panel.w - 80.0f),
                 panel.x + 40.0f, panel.y + 66.0f, 36.0f, kInk);
        std::string about = edit_path_;
        if (edit_ready_)
        {
            about += " · Zeilen: " + std::to_string(edit_text_.lines.size());
            if (edit_changed_ > 0)
                about += " · geändert: " + std::to_string(edit_changed_);
        }
        ui::text(list, fonts.regular, ui::fit_label(paint, about, 21.0f, panel.w - 80.0f),
                 panel.x + 40.0f, panel.y + 104.0f, 21.0f, kMuted);
        if (edit_loading_)
            ui::text(list, fonts.semibold, "Wird geladen …", panel.x + panel.w * 0.5f,
                     panel.y + 420.0f, 30.0f, kInk, gfx::Align::center);
        else if (!edit_ready_)
            paragraph(canvas, edit_error_, panel.x + 40.0f, panel.y + 200.0f, panel.w - 80.0f,
                      kCritical, 4);
        else
        {
            const float row_h = 34.0f;
            const float top = panel.y + 140.0f;
            const int count = static_cast<int>(edit_text_.lines.size());
            for (int r = 0; r < kEditRows; ++r)
            {
                const int i = edit_top_ + r;
                if (i >= count)
                    break;
                const float y0 = top + static_cast<float>(r) * row_h;
                const Rect row{panel.x + 28.0f, y0, panel.w - 56.0f, row_h - 3.0f};
                if (i == edit_focus_)
                {
                    list.rounded_rect(row, 8.0f, Color::rgb(0x3880ff, 0.22f));
                    list.bordered_rect(row, 8.0f, {0.0f, 0.0f, 0.0f, 0.0f}, 1.5f, kBlue);
                }
                if (edit_marks_[static_cast<std::size_t>(i)])
                    list.rounded_rect({row.x + 8.0f, row.y + 7.0f, 6.0f, row.h - 14.0f}, 3.0f,
                                      kWarning);
                ui::text(list, fonts.regular, std::to_string(i + 1), row.x + 92.0f, y0 + 23.0f,
                         17.0f, kMuted, gfx::Align::right);
                ui::text(list, fonts.regular,
                         ui::fit_label(paint,
                                       edit_display(edit_text_.lines[static_cast<std::size_t>(i)]),
                                       20.0f, row.w - 130.0f),
                         row.x + 108.0f, y0 + 23.0f, 20.0f, kInk.with_alpha(0.92f));
            }
        }
        if (edit_ready_ && !edit_error_.empty())
            ui::text(list, fonts.regular, ui::fit_label(paint, edit_error_, 20.0f, panel.w - 80.0f),
                     panel.x + 40.0f, panel.y + panel.h - 84.0f, 20.0f, kCritical);
        if (edit_saving_)
            ui::text(list, fonts.semibold, "Wird gespeichert …", panel.x + panel.w * 0.5f,
                     panel.y + panel.h - 84.0f, 26.0f, kInk, gfx::Align::center);
        const ui::Hint hints[] = {{ui::Button::cross, "Zeile ändern"},
                                  {ui::Button::square, "Zeilen"},
                                  {ui::Button::triangle, "Speichern"},
                                  {ui::Button::circle, "Schließen"}};
        ui::draw_hints(list, fonts, glyphs, hints, 4, panel.x + 40.0f, false, layout);
    }

    int hints(ui::Hint *out) const override
    {
        int n = 0;
        if (const FsEntry *e = focused_entry())
        {
            if (pick_mode_ && pickable(*e))
                out[n++] = {ui::Button::cross, "Haken setzen"};
            else if (!e->full.empty() && e->type != "dir")
                out[n++] = {ui::Button::cross,
                            "Ordner öffnen"}; // a hit: X opens its folder (activate)
            else if (e->type == "dir" || e->type == "dirlink")
                out[n++] = {ui::Button::cross, "Öffnen"};
            else if (e->type == "file")
                out[n++] = {ui::Button::cross, "Ansehen"};
            out[n++] = {ui::Button::square, "Aktionen"};
        }
        else if (const FsPlace *p = focused_place())
        {
            out[n++] = {ui::Button::cross, "Öffnen"};
            if (p->ejectable)
                out[n++] = {ui::Button::square, "Auswerfen"};
            else if (p->image)
                out[n++] = {ui::Button::square, "Schließen"};
            else if (is_net_path(p->path))
                out[n++] = {ui::Button::square, "Verbindung"};
        }
        else if (focused_bookmark() != nullptr)
        {
            out[n++] = {ui::Button::cross, "Öffnen"};
            out[n++] = {ui::Button::square, "Lesezeichen"};
        }
        else if (focused_tag() == kUpTag)
            out[n++] = {ui::Button::cross, "Öffnen"};
        out[n++] = {ui::Button::triangle, "Mehr"};
        if (pick_mode_)
            out[n++] = {ui::Button::circle, "Auswahl beenden"};
        return n;
    }

  private:
    // ---------------------------------------------------------------- the search

    // The path of an entry: a hit of the search below folders carries it, the rest lie in the
    // folder.
    std::string path_of(const FsEntry &e) const
    {
        return e.full.empty() ? join(folder_.path, e.name) : e.full;
    }

    // What the checks remember: the name in the folder, the whole path of a hit.
    static const std::string &key_of(const FsEntry &e)
    {
        return e.full.empty() ? e.name : e.full;
    }

    // The same folder read again: an entry that went meanwhile (deleted or renamed by a job, at
    // the PC) is no longer chosen. "3 ausgewählt" counted it, and the next copy or delete named
    // it (review of 22.12.2026). The hits of a search in the folders below are paths: they go
    // with their search.
    void forget_gone_picks()
    {
        // "Mehrere auswählen" with nothing ticked yet is on by the person's wish: it stays
        if (picked_.empty())
            return;
        for (auto it = picked_.begin(); it != picked_.end();)
        {
            const bool there = (!it->empty() && it->front() == '/') ||
                               std::any_of(folder_.entries.begin(), folder_.entries.end(),
                                           [&](const FsEntry &e) { return key_of(e) == *it; });
            it = there ? std::next(it) : picked_.erase(it);
        }
        if (picked_.empty())
            pick_mode_ = false;
    }

    // A password that was typed does not stay in the keyboard's line when the keyboard shuts: the
    // next field starts from its own text, this one would lie there until then (review of
    // 22.12.2026).
    void forget_typed_password()
    {
        if (name_mode_ != kNetPassword)
            return;
        std::fill(name_.begin(), name_.end(), '\0');
        name_.clear();
        keys_.set_length(0);
    }

    // "Auch Unterordner" counts only where the console searches: never in "/" (the switch stays as
    // chosen there, the list is only filtered; before, the card said "Die Suche beginnt …" for
    // good).
    bool deep_on() const
    {
        return search_deep_ && folder_.path != "/";
    }

    // Are the rows the console's hits (and not the open folder filtered)?
    bool search_deep_shown() const
    {
        return deep_on() && !search_q_.empty() && !search_.state.empty() &&
               search_.path == folder_.path && search_.q == search_q_;
    }

    // The search ends: the term goes, a search of the console that still runs is stopped.
    // "Auch Unterordner" stays as chosen.
    void end_search()
    {
        stop_console_search();
        search_q_.clear();
        const std::uint64_t seq = search_.seq;
        search_ = FsSearch{};
        search_.seq = seq;
        picked_.clear();
    }

    // The console's search is stopped when one runs or was just asked for: also before its first
    // answer (the page knew nothing of it yet and sent no stop; the console then walked the whole
    // drive).
    void stop_console_search()
    {
        if (search_.state == "running" || search_sent_)
            source().files_search(search_.path.empty() ? folder_.path : search_.path, {});
        search_sent_ = false;
    }

    // A hit's folder opened, with the focus on the hit (the search ends with the new folder). By
    // value: the entry the path came from is gone once the rows are built anew.
    void go_to(std::string full, ui::Feedback &feedback)
    {
        came_from_ = full;
        const std::string parent = fs_parent_of(full);
        if (parent == folder_.path)
        {
            // the hit lies in the open folder itself: no new list comes for it, so the search ends
            // here and the row gets the focus (before, X and "Ordner öffnen" did nothing on such a
            // hit)
            end_search();
            sort_entries();
            key_.clear();
            rebuild(); // focus_came_from() puts the cursor on the hit
            feedback.play(audio::Cue::select);
            return;
        }
        open(parent, feedback);
    }

    // The quiet line of the search's note on the card: sentences with " · " between them (each is
    // translated on its own).
    std::string search_note() const
    {
        const std::string sep = " \xC2\xB7 ";
        if (!deep_on())
            return std::to_string(entries_.size()) + " von " +
                   std::to_string(folder_.entries.size()) + " Einträgen in diesem Ordner" + sep +
                   "Mehr: Auch Unterordner";
        if (!search_deep_shown())
            return "Die Suche beginnt …";
        if (search_.state == "failed")
            return search_.error.empty() ? std::string("Die Suche ging nicht.") : search_.error;
        if (search_.state == "running")
            return std::to_string(entries_.size()) + " Treffer bisher" + sep +
                   std::to_string(search_.scanned) + " Einträge geprüft";
        std::string out = std::to_string(entries_.size()) + " Treffer" + sep + "in " +
                          folder_.path + " und darunter";
        if (search_.truncated)
            out += sep + "Es gibt mehr; bitte genauer suchen.";
        if (search_.state == "cancelled")
            out += sep + "Abgebrochen.";
        if (!search_.error.empty())
            out += sep + search_.error;
        return out;
    }

    // ---------------------------------------------------------------- what is focused

    int focused_tag() const
    {
        const int i = list_.focus();
        if (i < 0 || i >= static_cast<int>(list_.items().size()))
            return -1;
        return list_.items()[static_cast<std::size_t>(i)].tag;
    }

    const FsEntry *focused_entry() const
    {
        const int i = focused_tag() - kEntryTag;
        return i >= 0 && i < static_cast<int>(entries_.size())
                   ? &entries_[static_cast<std::size_t>(i)]
                   : nullptr;
    }

    const FsPlace *focused_place() const
    {
        const int i = focused_tag() - kPlaceTag;
        return folder_.path.empty() && focused_tag() < kBookmarkTag && i >= 0 &&
                       i < static_cast<int>(places_.size())
                   ? &places_[static_cast<std::size_t>(i)]
                   : nullptr;
    }

    // A pinned folder among the places (20.12.2026): opened like a place, never a drive.
    const FsBookmark *focused_bookmark() const
    {
        const int i = focused_tag() - kBookmarkTag;
        return folder_.path.empty() && focused_tag() < kEntryTag && i >= 0 &&
                       i < static_cast<int>(bookmarks_.size())
                   ? &bookmarks_[static_cast<std::size_t>(i)]
                   : nullptr;
    }

    bool pinned(const std::string &path) const
    {
        return std::any_of(bookmarks_.begin(), bookmarks_.end(),
                           [&](const FsBookmark &b) { return b.path == path; });
    }

    // Is "path" the folder "mount" or in it?
    static bool inside(const std::string &path, const std::string &mount)
    {
        return !mount.empty() &&
               (path == mount || path.compare(0, mount.size() + 1, mount + "/") == 0);
    }

    // The USB drive the focused place is, or the one the open folder is on: what "Sicher auswerfen"
    // acts on.
    const FsPlace *drive_here() const
    {
        if (const FsPlace *p = focused_place())
            return p->ejectable ? p : nullptr;
        for (const FsPlace &p : places_)
        {
            if (p.ejectable && inside(folder_.path, p.path))
                return &p;
        }
        return nullptr;
    }

    // Ejecting needs ShadowMountPlus 1.7beta10 or newer when one runs (without it the app ejects
    // itself), and only one drive at a time.
    bool can_eject(const FsPlace &p) const
    {
        if (p.fs == "ntfs") // written out and let go by the app itself, no ShadowMountPlus
            return p.ejectable && !job_.active;
        return p.ejectable && eject_.available && !eject_.running;
    }

    // Before a drive is ejected: when the open folder lies on it, back to the places (what is
    // picked, the way back and what was cut or copied from the drive are let go), so that the page
    // reads nothing from the drive while ShadowMountPlus cuts it off.
    void leave_drive(const std::string &mount)
    {
        if (inside(clip_root_, mount))
            clip_paths_.clear();
        if (!inside(folder_.path, mount))
            return;
        history_.clear();
        picked_.clear();
        pick_mode_ = false;
        source().files_open({});
    }

    // The end of an eject (this page's or another page's) is shown on the card for a while; a
    // drive that went away takes the open folder with it.
    void note_eject(const UsbEject &now)
    {
        if (eject_.running && !now.running && !now.message.empty())
        {
            eject_note_ = now.message;
            eject_note_ok_ = now.state == "done";
            eject_note_t_ = clock_;
            if (eject_note_ok_ && inside(folder_.path, now.mount))
                gone_mount_ = now.mount;
        }
        eject_ = now;
    }

    // The picked entries, or the focused one when none is picked: what copy, cut and delete act on.
    std::vector<const FsEntry *> targets() const
    {
        std::vector<const FsEntry *> out;
        for (const FsEntry &e : entries_)
        {
            if (picked_.count(key_of(e)))
                out.push_back(&e);
        }
        if (out.empty())
        {
            if (const FsEntry *e = focused_entry())
                out.push_back(e);
        }
        return out;
    }

    static bool pickable(const FsEntry &e)
    {
        return e.type == "dir" || e.type == "file";
    }

    // ---------------------------------------------------------------- actions

    void open(const std::string &path, ui::Feedback &feedback)
    {
        feedback.play(audio::Cue::select);
        if (history_.size() >= 64)
            history_.erase(history_.begin());
        history_.push_back(folder_.path); // where O leads back to
        source().files_open(path);
    }

    // O: back where the user was before opening this folder (a place opened from Orte goes back to
    // Orte, not to /mnt), with the focus on the folder just left (user, 30.10.2026). Without a way
    // back: up one folder.
    void go_back(ui::Feedback &feedback)
    {
        while (!history_.empty() && history_.back() == folder_.path)
            history_.pop_back();
        std::string target = folder_.parent;
        if (!history_.empty())
        {
            target = history_.back();
            history_.pop_back();
        }
        came_from_ = folder_.path;
        source().files_open(target);
        feedback.play(audio::Cue::back);
    }

    // The row "Übergeordneter Ordner": always the folder above.
    void go_up(ui::Feedback &feedback)
    {
        came_from_ = folder_.path;
        while (!history_.empty() && history_.back() == folder_.parent)
            history_.pop_back();
        source().files_open(folder_.parent);
        feedback.play(audio::Cue::back);
    }

    void activate(ui::Feedback &feedback)
    {
        if (const FsPlace *p = focused_place())
        {
            open(p->path, feedback);
            return;
        }
        if (const FsBookmark *b = focused_bookmark())
        {
            open(b->path, feedback);
            return;
        }
        if (focused_tag() == kUpTag)
        {
            go_up(feedback);
            return;
        }
        const FsEntry *e = focused_entry();
        if (pick_mode_ && e != nullptr && pickable(*e))
        {
            // the selection mode (user, 13.11.2026): X sets or takes away the check and goes to the
            // next row, so that many entries are checked one after the other
            if (!picked_.erase(key_of(*e)))
                picked_.insert(key_of(*e));
            feedback.play(audio::Cue::select);
            key_.clear();
            rebuild();
            const int next = list_.focus() + 1;
            if (next < static_cast<int>(list_.items().size()) &&
                list_.items()[static_cast<std::size_t>(next)].tag >= kEntryTag)
                list_.set_focus(next, false);
            refresh_info();
            return;
        }
        if (e != nullptr && !e->full.empty() && e->type != "dir")
            go_to(e->full, feedback); // a hit: its folder, with the focus on it
        else if (e != nullptr && (e->type == "dir" || e->type == "dirlink"))
            open(path_of(*e), feedback);
        else if (e != nullptr && e->type == "file")
            show(path_of(*e), feedback);
        else
            feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.6f);
    }

    void show(const std::string &path, ui::Feedback &feedback)
    {
        if (is_picture_name(base_of(path)) || other_picture(base_of(path)))
        {
            show_picture(path, feedback);
            return;
        }
        feedback.play(audio::Cue::select);
        dialog_ = kViewer;
        view_ = FsView{};
        view_lines_.clear();
        view_path_ = path;
        arc_view_ = false;
        source().files_view(path);
    }

    // Every menu of the page opens beside the card; the ones with a time or a size at the end of
    // their rows are wider (20.12.2026: "Kopiert: Urlaubsfoto.jpg und 2 weitere" was cut).
    void show_menu(ui::Feedback &feedback, float width = kMenuWidth)
    {
        menu_.style.width = width;
        menu_.open({kRightX, kFilesTop, kRightW, 80.0f}, feedback);
    }

    static ui::MenuItem item(const std::string &label, int tag, bool disabled = false,
                             bool danger = false)
    {
        ui::MenuItem m;
        m.label = label;
        m.tag = tag;
        m.disabled = disabled;
        m.danger = danger;
        return m;
    }

    void open_entry_menu(ui::Feedback &feedback)
    {
        const FsEntry *e = focused_entry();
        if (e == nullptr)
        {
            if (const FsPlace *p = focused_place(); p != nullptr && p->image)
            {
                eject_path_ = p->path;
                menu_.set_items({item("Abbild schließen", kImgClose)});
                show_menu(feedback);
                return;
            }
            if (const FsPlace *p = focused_place(); p != nullptr && is_net_path(p->path))
            {
                net_path_ = p->path;
                menu_.set_items({item("Verbindung bearbeiten …", kNetEdit),
                                 item("Verbindung entfernen", kNetRemove, false, true)});
                show_menu(feedback);
                return;
            }
            if (const FsPlace *p = focused_place(); p != nullptr && p->ejectable)
            {
                open_place_menu(*p, feedback);
                return;
            }
            if (const FsBookmark *b = focused_bookmark())
            {
                open_bookmark_menu(*b, feedback);
                return;
            }
            feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.6f);
            return;
        }
        menu_entry_ = *e;
        const std::vector<const FsEntry *> t = targets();
        // Copies, taken now: "Kopieren", "Ausschneiden" and "Löschen" act on what the menu was
        // opened for. Before, they took what lay under the cursor's row number when the item was
        // chosen, and hits that came in meanwhile had moved another entry there (audit 26.11.2026).
        menu_targets_.clear();
        menu_paths_.clear();
        for (const FsEntry *x : t)
        {
            menu_targets_.push_back(*x);
            menu_paths_.push_back(path_of(*x));
        }
        const bool all_writable = std::all_of(t.begin(), t.end(), [](const FsEntry *x)
                                              { return x->writable && pickable(*x); });
        const std::string count = t.size() > 1 ? " (" + std::to_string(t.size()) + ")" : "";
        std::vector<ui::MenuItem> items;
        if (e->type == "file")
            add_open_items(items, e->name);
        if (!e->full.empty())
            items.push_back(item("Ordner öffnen", kGoto));
        if (pickable(*e))
            items.push_back(item(picked_.count(key_of(*e)) ? "Abwählen" : "Auswählen", kPick));
        if (pick_mode_)
            items.push_back(item("Auswahl beenden", kPickMode));
        if (e->type == "file")
            items.push_back(item("Ansehen", kView));
        const bool ntfs = is_ntfs_path(path_of(*e)); // NTFS: add and delete, never change
        if (e->type == "file" && is_text_name(e->name))
            items.push_back(item("Bearbeiten", kEdit, !edit_refusal(*e).empty() || ntfs));
        if (e->type == "dir")
            items.push_back(item("Größe messen", kMeasure));
        if (e->type == "dir" || e->type == "dirlink")
        {
            // pinning asks nothing and changes no file (20.12.2026)
            bm_path_ = path_of(*e);
            items.push_back(pinned(bm_path_) ? item("Lesezeichen l\xC3\xB6sen", kBmRemove)
                                             : item("Als Lesezeichen anheften", kBmAdd));
        }
        items.push_back(
            item("Kopieren" + count, kCopy,
                 !std::all_of(t.begin(), t.end(), [](const FsEntry *x) { return pickable(*x); })));
        items.push_back(item("Ausschneiden" + count, kCut, !all_writable));
        items.push_back(item("Umbenennen", kRename, !e->writable || !pickable(*e) || ntfs));
        if (e->type == "file" || e->type == "dir")
            items.push_back(item("Berechtigungen", kPerms, !e->writable || !pickable(*e) || ntfs));
        items.push_back(item("Löschen" + count, kDelete, !all_writable || job_.active, true));
        // downloading is the browser's: a QR code opens it on these entries (20.12.2026). Last in
        // the menu, so that the rows above keep their places (up from the top reaches it).
        items.push_back(
            item("Am Handy oder PC laden \xE2\x80\xA6", kQr,
                 !std::all_of(t.begin(), t.end(), [](const FsEntry *x) { return pickable(*x); })));
        menu_.set_items(items);
        show_menu(feedback);
    }

    // The access rights of one entry (11.12.2026, a user's suggestion: an app's folder that
    // neither the copy nor FTP could replace until its rights were changed). Three common
    // choices, for a folder also everything in it; the warning stands in the menu itself, and a
    // choice acts at once (nothing is asked twice).
    void open_perm_menu(ui::Feedback &feedback)
    {
        perm_path_ = path_of(menu_entry_);
        ui::MenuItem sep;
        sep.separator = true;
        std::vector<ui::MenuItem> items;
        if (menu_entry_.mode >= 0)
            items.push_back(item("Jetzt: " + fs_mode_text(menu_entry_.mode), 0, true));
        // the app keeps the old rights of its last change: offered for the entry it was made on,
        // as the folder list names it (read anew after every change). Nothing is remembered here:
        // after a change with too many entries the app has nothing to give back. A hit of the
        // search lies in another folder and may have the same name.
        std::string undo_old;
        if (!folder_.undo_name.empty() && folder_.undo_name == menu_entry_.name &&
            menu_entry_.full.empty())
            undo_old = folder_.undo_old;
        if (!undo_old.empty())
            items.push_back(item("R\xC3\xBC"
                                 "ckg\xC3\xA4ngig \xC2\xB7 zur\xC3\xBC"
                                 "ck auf " +
                                     undo_old,
                                 kPermUndo));
        items.push_back(item("777 \xC2\xB7 alle d\xC3\xBC"
                             "rfen alles",
                             kPerm777));
        items.push_back(item("755 \xC2\xB7 nur der Besitzer schreibt", kPerm755));
        items.push_back(item("644 \xC2\xB7 wie 755, nichts ausf\xC3\xBC"
                             "hrbar",
                             kPerm644));
        if (menu_entry_.type == "dir")
        {
            ui::MenuItem deep = item("Auch f\xC3\xBC"
                                     "r alles darin",
                                     kPermDeep);
            deep.checkable = true;
            items.push_back(deep);
        }
        items.push_back(sep);
        items.push_back(item("Vorsicht: Falsche Rechte k\xC3\xB6nnen", 0, true));
        items.push_back(item("Apps, Spiele oder Spielst\xC3\xA4nde", 0, true));
        items.push_back(item("unbrauchbar machen.", 0, true));
        menu_.set_items(items);
        show_menu(feedback);
        menu_.set_focus(menu_entry_.mode >= 0 ? 1 : 0);
    }

    void send_perm_undo()
    {
        source().files_post("chmod/undo", "{\"path\":" + json_text(perm_path_) + "}");
    }

    void send_perm(int tag)
    {
        bool deep = false;
        for (const ui::MenuItem &m : menu_.items())
        {
            if (m.tag == kPermDeep)
                deep = m.checked;
        }
        const char *mode = tag == kPerm777 ? "777" : tag == kPerm755 ? "755" : "644";
        source().files_post("chmod", "{\"path\":" + json_text(perm_path_) + ",\"mode\":\"" + mode +
                                         "\",\"recursive\":" + (deep ? "true" : "false") + "}");
    }

    // A pinned folder among the places: a new name, or let go (nothing on the console changes, so
    // nothing is asked).
    void open_bookmark_menu(const FsBookmark &b, ui::Feedback &feedback)
    {
        bm_path_ = b.path;
        bm_label_ = b.label;
        std::vector<ui::MenuItem> items;
        items.push_back(item("Lesezeichen umbenennen", kBmRename));
        items.push_back(item("Lesezeichen l\xC3\xB6sen", kBmRemove));
        menu_.set_items(items);
        show_menu(feedback);
    }

    // A USB drive in the list of places: the one action it has besides opening.
    void open_place_menu(const FsPlace &p, ui::Feedback &feedback)
    {
        eject_path_ = p.path;
        std::vector<ui::MenuItem> items;
        items.push_back(item("Sicher auswerfen", kEject, !can_eject(p)));
        menu_.set_items(items);
        show_menu(feedback);
    }

    // Names the target already has: as the Prospero Manager asks, replace or keep both (or leave
    // them out).
    void open_conflict_menu(ui::Feedback &feedback)
    {
        const std::string what =
            conflict_names_.size() == 1
                ? "\xE2\x80\x9E" + conflict_names_[0] + "\xE2\x80\x9C gibt es im Ziel schon"
                : std::to_string(conflict_names_.size()) + " Namen gibt es im Ziel schon";
        ui::MenuItem sep;
        sep.separator = true;
        std::vector<ui::MenuItem> items;
        // on an NTFS stick nothing is replaced: "Beide behalten" puts the new one beside it (the
        // copy's target, not the folder shown by now)
        const bool ntfs = is_ntfs_path(conflict_dest_.empty() ? folder_.path : conflict_dest_);
        items.push_back(item(what, 0, true));
        items.push_back(sep);
        if (!ntfs)
            items.push_back(item("Ersetzen", kConflictReplace));
        items.push_back(item("Beide behalten", kConflictKeep));
        items.push_back(item("\xC3\x9C"
                             "berspringen",
                             kConflictSkip));
        items.push_back(item("Abbrechen", kConflictCancel));
        menu_.set_items(items);
        show_menu(feedback);
        menu_.set_focus(ntfs ? 2 : 3);
        conflict_menu_ = true;
    }

    void open_page_menu(ui::Feedback &feedback)
    {
        const bool inside = !folder_.path.empty();
        const char *const orders[] = {"Name", "Größe", "Datum"};
        std::vector<ui::MenuItem> items;
        if (!clip_paths_.empty())
        {
            items.push_back(
                item("Hier einfügen (" + std::to_string(clip_paths_.size()) + ")", kPaste,
                     !inside || !folder_.writable ||
                         (!clip_from_.empty() && folder_.path == clip_from_) || job_.active));
            items.push_back(item("Ablage leeren", kForget));
        }
        items.push_back(item("Neuer Ordner", kNewFolder, !inside || !folder_.writable));
        // an empty text file, opened in the editor at once; not on an NTFS stick (its files are
        // never changed there, the file would stay empty)
        items.push_back(item("Neue Textdatei", kNewFile,
                             !inside || !folder_.writable || is_ntfs_path(folder_.path)));
        items.push_back(item("Alle auswählen", kPickAll, !inside || entries_.empty()));
        items.push_back(item("Keine auswählen", kPickNone, picked_.empty()));
        items.push_back(item(pick_mode_ ? "Auswahl beenden" : "Mehrere auswählen", kPickMode,
                             !inside || entries_.empty()));
        items.push_back(
            item("Alle Größen messen", kMeasureAll, !inside || !has_dirs() || measuring()));
        if (measuring())
            items.push_back(item("Messen beenden", kMeasureStop));
        items.push_back(item(std::string("Sortieren nach: ") + orders[sort_], kSort, !inside));
        if (inside)
        {
            bm_path_ = folder_.path;
            items.push_back(pinned(bm_path_) ? item("Lesezeichen l\xC3\xB6sen", kBmRemove)
                                             : item("Ordner bei den Orten anheften", kBmAdd));
        }
        items.push_back(item("Pfad eingeben \xE2\x80\xA6", kPath));
        if (!inside) // where the shares are listed
            items.push_back(item("Netzwerk verbinden …", kNetNew));
        items.push_back(item("Ergebnisse", kResults));
        items.push_back(item("Gr\xC3\xB6\xC3\x9Fte Dateien", kLargest));
        if (job_.active)
            items.push_back(item("Auftrag abbrechen", kCancel, false, true));
        if (const FsPlace *p = drive_here())
        {
            eject_path_ = p->path;
            items.push_back(item("Sicher auswerfen", kEject, !can_eject(*p)));
        }
        for (const FsPlace &p : places_)
            if (p.image && this->inside(folder_.path, p.path))
            {
                eject_path_ = p.path;
                items.push_back(item("Abbild schließen", kImgClose));
            }
        items.push_back(item(search_q_.empty() ? "Suchen …" : "Suche ändern …", kSearch, !inside));
        items.push_back(item(std::string("Auch Unterordner: ") + (search_deep_ ? "an" : "aus"),
                             kSearchDeep, !inside || folder_.path == "/"));
        if (!search_q_.empty())
            items.push_back(item("Suche beenden", kSearchEnd));
        items.push_back(item("Aktualisieren", kReload));
        menu_.set_items(items);
        show_menu(feedback);
    }

    std::string paths_json(const std::vector<std::string> &paths) const
    {
        std::string out;
        for (const std::string &p : paths)
            out += (out.empty() ? "" : ",") + json_text(p);
        return "[" + out + "]";
    }

    void run(int tag, ui::Feedback &feedback)
    {
        feedback.play(audio::Cue::select);
        switch (tag)
        {
        case kPick:
            if (!picked_.erase(key_of(menu_entry_)))
            {
                picked_.insert(key_of(menu_entry_));
                pick_mode_ = true; // "Auswählen" starts the selection: the boxes appear
            }
            break;
        case kPickMode:
            pick_mode_ = !pick_mode_;
            break;
        case kEdit:
            open_editor(path_of(menu_entry_));
            break;
        case kMeasureAll:
            start_measure();
            break;
        case kMeasureStop:
            stop_measure();
            break;
        case kLineBefore:
            insert_line(edit_focus_, feedback);
            break;
        case kLineAfter:
            insert_line(edit_focus_ + 1, feedback);
            break;
        case kLineDelete:
            if (edit_text_.lines.size() > 1 && edit_focus_ >= 0 &&
                edit_focus_ < static_cast<int>(edit_text_.lines.size()))
            {
                edit_text_.lines.erase(edit_text_.lines.begin() + edit_focus_);
                edit_focus_ = std::min(edit_focus_, static_cast<int>(edit_text_.lines.size()) - 1);
                scroll_to_focus();
                update_marks();
            }
            break;
        case kKeepEditing:
            break;
        case kDiscard:
            dialog_ = kNone;
            break;
        case kView:
            show(path_of(menu_entry_), feedback);
            break;
        case kMeasure:
            source().files_size(path_of(menu_entry_));
            break;
        case kGoto:
            go_to(path_of(menu_entry_), feedback);
            break;
        case kSearch:
            open_name(kSearch, feedback);
            break;
        case kSearchDeep:
            search_deep_ = !search_deep_;
            picked_.clear();
            if (deep_on() && !search_q_.empty())
            {
                search_sent_ = true;
                source().files_search(folder_.path, search_q_);
            }
            else if (!search_deep_)
                stop_console_search();
            sort_entries();
            break;
        case kSearchEnd:
            end_search();
            sort_entries();
            break;
        case kCopy:
        case kCut:
            paste_wait_ =
                0; // an earlier paste's job must not clear this new clipboard (review 01.12.2026)
            clip_move_ = tag == kCut;
            clip_paths_ = menu_paths_;
            // "aus …" and the bar on pasting where they came from belong to the folder the entries
            // lie in: hits from several folders have none (before, it was the folder searched, and
            // pasting there was refused although the files came from below it)
            clip_root_ = folder_.path;
            clip_from_.clear();
            for (std::size_t i = 0; i < clip_paths_.size(); ++i)
            {
                const std::string parent = fs_parent_of(clip_paths_[i]);
                if (i == 0)
                    clip_from_ = parent;
                else if (parent != clip_from_)
                {
                    clip_from_.clear();
                    break;
                }
            }
            picked_.clear();
            pick_mode_ = false;
            break;
        case kRename:
            open_name(kRename, feedback);
            break;
        case kPerms:
            open_perm_menu(feedback);
            break;
        case kPerm777:
        case kPerm755:
        case kPerm644:
            send_perm(tag);
            feedback.play(audio::Cue::select);
            break;
        case kPermUndo:
            send_perm_undo();
            feedback.play(audio::Cue::select);
            break;
        case kDelete:
            // asks first (user, 06.11.2026); what is picked stays picked until it is confirmed
            open_delete_dialog(feedback);
            break;
        case kPaste:
            source().files_post(clip_move_ ? "move" : "copy",
                                "{\"paths\":" + paths_json(clip_paths_) +
                                    ",\"dest\":" + json_text(folder_.path) + "}");
            // kept until the job has started (a copy) or is done (a move): see absorb
            paste_wait_ = 1;
            paste_dest_ = folder_.path;
            paste_clock_ = clock_;
            paste_deadline_ = clock_ + kPasteWait;
            paste_base_ago_ = job_.finished_ago_s; // no job runs now (the item is grey then): this
                                                   // is the last end, or -1
            break;
        case kForget:
            paste_wait_ = 0;
            clip_paths_.clear();
            break;
        case kNewFolder:
            open_name(kNewFolder, feedback);
            break;
        case kNewFile:
        case kPath:
        case kBmRename:
            open_name(tag, feedback);
            break;
        case kBmAdd:
        case kBmRemove:
            source().files_post("bookmark", std::string("{\"action\":\"") +
                                                (tag == kBmAdd ? "add" : "remove") +
                                                "\",\"path\":" + json_text(bm_path_) + "}");
            break;
        case kPickAll:
            for (const FsEntry &e : entries_)
            {
                if (pickable(e))
                    picked_.insert(key_of(e));
            }
            break;
        case kPickNone:
            picked_.clear();
            break;
        case kSort:
            sort_ = (sort_ + 1) % 3;
            sort_entries();
            break;
        case kCancel:
            source().files_post("job/cancel", "{}");
            break;
        case kEject:
            // nothing is asked twice: the app refuses while one of its jobs runs and says which.
            // As under System → Speicher, which reads nothing from the drive (21.11.2026): the
            // eject is queued FIRST, which marks it as pending at once, so that nothing the worker
            // does after the requests already queued asks the app about the drives (no places
            // before the eject, none while it runs); then the page lets go of the drive. What was
            // queued for the open folder (a size, a list) is answered first, and the app waits for
            // it before it asks the console.
            if (is_ntfs_path(eject_path_))
            {
                // an NTFS stick: the app writes out what is pending and lets it go at once
                leave_drive(eject_path_);
                source().files_post("eject", "{\"path\":\"" + eject_path_ + "\"}");
                break;
            }
            source().usb_eject(eject_path_);
            leave_drive(eject_path_);
            break;
        case kConflictReplace:
        case kConflictKeep:
        case kConflictSkip:
        case kConflictCancel:
            conflict_menu_ = false;
            if (tag == kConflictCancel)
                paste_wait_ = 0; // given up: no job will come, the clipboard stays
            else if (paste_wait_ == 1)
                paste_deadline_ = clock_ + kPasteWait; // the job starts only now
            source().files_conflict(tag == kConflictReplace ? "replace"
                                    : tag == kConflictKeep  ? "keep"
                                    : tag == kConflictSkip  ? "skip"
                                                            : "");
            break;
        case kReload:
            // not from the drive that is being ejected (the app refuses such a read anyway)
            if (!(eject_.running && inside(folder_.path, eject_.mount)))
                source().files_open(folder_.path);
            break;
        case kResults:
            open_results_menu(feedback);
            break;
        case kResOpenDest:
        case kResOpenFrom:
        {
            const std::string to =
                tag == kResOpenDest ? fs_result_target(res_pick_) : res_pick_.from;
            if (!to.empty())
                open(to, feedback);
            break;
        }
        case kLargest:
            open_largest_menu(feedback, true);
            break;
        case kLgDirs:
            lg_dirs_ = !lg_dirs_;
            open_largest_menu(feedback, false);
            break;
        case kLgArea:
            open_area_menu(feedback);
            break;
        case kLgRescan:
            start_largest(lg_.path.empty() ? first_area() : lg_.path);
            open_largest_menu(feedback, false);
            break;
        case kLgCancel:
            source().files_largest_cancel();
            open_largest_menu(feedback, false);
            break;
        case kQr:
            open_qr(feedback);
            break;
        case kPlStart:
        case kPlAdd:
        case kPlGo:
        case kPlReplace:
        case kPlKeep:
        case kPkgInfo:
        case kPkgInstall:
        case kPkgGo:
        case kImgOpen:
        case kImgClose:
            run_open(tag, feedback);
            break;
        case kArcLook:
        case kArcOut:
        case kArcDest:
        case kArcNames:
        case kArcGo:
            run_archive(tag, feedback);
            break;
        case kNetNew:
        case kNetEdit:
        case kNetRemove:
        case kNetKind:
        case kNetServer:
        case kNetName:
        case kNetUser:
        case kNetPassword:
        case kNetShare:
        case kNetFind:
        case kNetSave:
        case kNetMore:
            run_net(tag, feedback);
            break;
        case kClose:
            break;
        default:
            run_row(tag, feedback);
            break;
        }
        key_.clear();
        rebuild();
    }

    // A row of the menus that list what the console answered: the tag says which row.
    void run_row(int tag, ui::Feedback &feedback)
    {
        if (tag >= kAreaRow)
        {
            const auto i = static_cast<std::size_t>(tag - kAreaRow);
            if (i < area_paths_.size())
                start_largest(area_paths_[i]);
            open_largest_menu(feedback, false);
        }
        else if (tag >= kLgRow)
        {
            // a file: its folder with the focus on it; a folder: opened
            const auto i = static_cast<std::size_t>(tag - kLgRow);
            if (i >= lg_row_paths_.size())
                return;
            if (lg_rows_dirs_)
                open(lg_row_paths_[i], feedback);
            else
                go_to(lg_row_paths_[i], feedback);
        }
        else if (tag >= kResRow)
        {
            const auto i = static_cast<std::size_t>(tag - kResRow);
            if (i < res_.rows.size())
            {
                res_pick_ = res_.rows[i];
                open_result_detail(feedback);
            }
        }
        else if (tag >= kNetRow && tag < kEntryTag)
        {
            // a share of the server: that is the one, saved and opened
            const auto i = static_cast<std::size_t>(tag - kNetRow);
            keep_remember();
            if (i < net_.shares.size())
                net_.share = net_.shares[i];
            net_focus_ = tag;
            ask_net("save", "Verbindung wird geprüft …", feedback);
        }
    }

    // ---------------------------------------------------------------- Stufe 3 (21.12.2026)

    // What a file is for, first in its menu.
    static void add_open_items(std::vector<ui::MenuItem> &items, const std::string &name)
    {
        const auto ends = [&](const std::string &with)
        {
            return name.size() > with.size() &&
                   std::equal(with.rbegin(), with.rend(), name.rbegin(), [](char a, char b)
                              { return a == std::tolower(static_cast<unsigned char>(b)); });
        };
        if (ends(".elf"))
        {
            items.push_back(item("Payload starten", kPlStart));
            items.push_back(item("Zu Payloads hinzufügen", kPlAdd));
        }
        else if (ends(".pkg") || ends(".fpkg"))
        {
            items.push_back(item("PKG-Infos", kPkgInfo));
            items.push_back(item("Installieren", kPkgInstall));
        }
        else if (ends(".img"))
            items.push_back(item("Als NTFS-Abbild öffnen", kImgOpen));
        else if (fs_is_archive(name))
        {
            items.push_back(item("Inhalt ansehen", kArcLook));
            items.push_back(item("Entpacken", kArcOut));
        }
    }

    // ---------------------------------------------------------------- Stufe 4 (21.12.2026)

    void ask_archive(int limit)
    {
        source().files_post("archive",
                            "{\"path\":" + json_text(arc_path_) +
                                (arc_dest_.empty() ? "" : ",\"dest\":" + json_text(arc_dest_)) +
                                ",\"limit\":" + std::to_string(limit) + "}");
        arc_wait_ = true;
    }

    bool arc_can_unpack() const
    {
        return arc_.seq != 0 && arc_.error.empty() && arc_.can_unpack &&
               arc_.files + arc_.folders > 0;
    }

    std::string arc_files() const
    {
        std::string s = std::to_string(arc_.files) + (arc_.files == 1 ? " Datei" : " Dateien");
        if (arc_.folders > 0)
            s += " in " + std::to_string(arc_.folders) +
                 (arc_.folders == 1 ? " Ordner" : " Ordnern");
        return s;
    }

    void run_archive(int tag, ui::Feedback &feedback)
    {
        for (const ui::MenuItem &m : menu_.items())
            if (m.tag == kArcDel)
                arc_del_ = m.checked;
        switch (tag)
        {
        case kArcLook:
        case kArcOut:
            arc_path_ = path_of(menu_entry_);
            arc_dest_.clear();
            arc_del_ = false;
            arc_names_ = 0;
            arc_ = FsArchive{};
            ask_archive(tag == kArcLook ? kArcShown : 0);
            if (tag == kArcOut)
            {
                open_unpack_menu(2, feedback);
                break;
            }
            dialog_ = kViewer;
            arc_view_ = true;
            view_ = FsView{};
            view_.path = arc_path_;
            view_lines_.clear();
            break;
        case kArcDest:
            open_name(kArcDest);
            break;
        case kArcNames:
            // on an NTFS stick nothing is replaced
            arc_names_ = (arc_names_ + 1) % (is_ntfs_path(arc_dest_) ? 3 : 4);
            open_unpack_menu(arc_row(kArcNames), feedback);
            break;
        case kArcGo:
        {
            static const char *const kChoice[] = {"", "keep", "skip", "replace"};
            std::string json = "{\"path\":" + json_text(arc_path_) +
                               ",\"dest\":" + json_text(arc_dest_) +
                               ",\"delete_after\":" + (arc_del_ ? "true" : "false");
            if (arc_names_ != 0)
                json += std::string(",\"conflict\":\"") + kChoice[arc_names_] + "\"";
            source().files_post("unpack", json + "}");
            break;
        }
        default:
            break;
        }
    }

    void open_unpack_menu(int focus, ui::Feedback &feedback)
    {
        menu_mode_ = kMenuArc;
        std::vector<ui::MenuItem> items = unpack_items();
        focus = std::min(focus, static_cast<int>(items.size()) - 1);
        open_menu(std::move(items), focus, feedback);
    }

    // the row with this tag, or the last one
    int arc_row(int tag) const
    {
        const std::vector<ui::MenuItem> items = unpack_items();
        for (std::size_t i = 0; i < items.size(); ++i)
            if (items[i].tag == tag)
                return static_cast<int>(i);
        return static_cast<int>(items.size()) - 1;
    }

    std::vector<ui::MenuItem> unpack_items() const
    {
        std::vector<ui::MenuItem> items;
        if (arc_.seq == 0 || !arc_.error.empty())
        {
            if (arc_.seq == 0)
                items.push_back(item("Das Archiv wird gelesen …", 0, true));
            else
                sentence(items, arc_.error, true);
            items.push_back(separator());
            items.push_back(item("Schließen", kClose));
            return items;
        }
        items.push_back(item(arc_files(), 0, true));
        const bool short_of = !arc_wait_ && arc_.dest_error.empty() && arc_.free_bytes < arc_.bytes;
        items.push_back(item("Entpackt " + format_bytes(arc_.bytes) +
                                 (arc_wait_ || !arc_.dest_error.empty()
                                      ? std::string()
                                      : " · frei " + format_bytes(arc_.free_bytes)),
                             0, true, short_of));
        if (!arc_wait_ && !arc_.dest_error.empty())
            sentence(items, arc_.dest_error, true);
        if (!arc_.why.empty())
            sentence(items, arc_.why, true);
        items.push_back(separator());
        ui::MenuItem dest = item("Ziel: " + shorten_path(arc_dest_), kArcDest);
        dest.shortcut = "ändern";
        items.push_back(dest);
        // what goes is named (every delete names it): the archive, with all its parts
        const std::string arc_name = shorten_name(base_of(arc_path_));
        ui::MenuItem del = item(arc_.parts > 1 ? "Archiv danach löschen: " + arc_name + " (alle " +
                                                     std::to_string(arc_.parts) + " Teile)"
                                               : "Archiv danach löschen: " + arc_name,
                                kArcDel);
        del.checkable = true;
        del.checked = arc_del_;
        items.push_back(del);
        static const char *const kWords[] = {
            "Vorhandene Namen: erfragen", "Vorhandene Namen: beide behalten",
            "Vorhandene Namen: überspringen", "Vorhandene Namen: ersetzen"};
        items.push_back(item(kWords[arc_names_], kArcNames));
        items.push_back(separator());
        items.push_back(item("Entpacken starten", kArcGo, !arc_can_unpack()));
        return items;
    }

    // The typed target: the menu comes back with the room there is.
    void submit_dest(ui::Feedback &feedback)
    {
        const std::string path = fs_typed_path(name_);
        if (path.empty() || path == "/")
        {
            name_error_ = path.empty() ? "Der Pfad muss mit / beginnen."
                                       : "Bitte einen Ordner angeben, nicht nur „/“.";
            feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.6f);
            return;
        }
        dialog_ = kNone;
        open_ask_ = kArcOut;
        if (path != arc_dest_)
        {
            arc_dest_ = path;
            if (arc_names_ == 3 && is_ntfs_path(path))
                arc_names_ = 0;
            ask_archive(0);
        }
        feedback.play(audio::Cue::select);
    }

    // The console's answer (Snapshot::fs_archive): into the open menu or the open view.
    void absorb_archive(const FsArchive &a)
    {
        if (a.seq == arc_seq_)
            return;
        arc_seq_ = a.seq;
        if (a.path != arc_path_ || a.asked != arc_dest_)
            return; // about a file or a target asked for before
        const bool first = arc_.seq == 0;
        arc_ = a;
        arc_wait_ = false;
        arc_dest_ = a.dest.empty() ? arc_dest_ : a.dest;
        if (dialog_ == kViewer && arc_view_)
        {
            view_.seq = a.seq;
            view_.error = a.error;
            view_.truncated = a.total > static_cast<int>(a.entries.size());
            view_lines_.clear();
            for (const FsArcEntry &e : a.entries)
                view_lines_.push_back(e.type == "dir" ? e.name + "/" : e.name);
            if (view_lines_.empty() && a.error.empty())
                view_lines_.emplace_back("Das Archiv ist leer.");
            view_top_ = 0;
        }
        else if (menu_.is_open() && menu_mode_ == kMenuArc)
        {
            for (const ui::MenuItem &m : menu_.items())
                if (m.tag == kArcDel)
                    arc_del_ = m.checked;
            const int tag = menu_.items()[static_cast<std::size_t>(menu_.focus())].tag;
            std::vector<ui::MenuItem> items = unpack_items();
            int focus = arc_row(kArcGo);
            for (std::size_t i = 0; !first && i < items.size(); ++i)
                if (tag != 0 && items[i].tag == tag)
                    focus = static_cast<int>(i);
            menu_.set_items(std::move(items));
            menu_.set_focus(focus);
        }
    }

    // ---------------------------------------------------------------- Netzwerk (21.12.2026)

    static bool net_field(int mode)
    {
        return mode == kNetServer || mode == kNetName || mode == kNetUser || mode == kNetPassword ||
               mode == kNetShare;
    }

    void run_net(int tag, ui::Feedback &feedback)
    {
        keep_remember();
        switch (tag)
        {
        case kNetNew:
            net_ = NetForm{};
            net_focus_ = kNetServer;
            open_net_menu(net_focus_, feedback);
            break;
        case kNetEdit:
            read_net(net_path_, {});
            open_net_menu(net_focus_, feedback);
            break;
        case kNetRemove:
            net_remove_ = net_name_of(net_path_);
            ask_.open("Verbindung entfernen?", {DeleteAsk::line(net_remove_)},
                      {net_kind_of(net_path_) == "smb" ? "Auf dem PC oder NAS ändert sich nichts."
                                                       : "Auf dem Server ändert sich nichts."},
                      feedback, "Diese Verbindung wird entfernt, mit ihrem gemerkten Kennwort:", {},
                      "Entfernen");
            break;
        case kNetKind:
            net_focus_ = tag;
            net_.kind = net_next_kind(net_.kind);
            net_.share = net_.kind == net_.saved_kind ? net_.saved_share : "";
            net_.asked = false;
            net_.error.clear();
            open_net_menu(tag, feedback);
            break;
        case kNetFind:
            net_focus_ = tag;
            ask_net("shares", "Die Freigaben werden gesucht …", feedback);
            break;
        case kNetSave:
            net_focus_ = tag;
            ask_net("save", "Verbindung wird geprüft …", feedback);
            break;
        case kNetMore:
            net_from_ =
                net_from_ + kSharesShown < net_.shares.size() ? net_from_ + kSharesShown : 0;
            open_net_menu(tag, feedback);
            break;
        default:
            net_focus_ = tag; // a field: typed, then the window comes back
            open_name(tag);
            break;
        }
    }

    // The checkbox flips in the menu itself: taken over before anything else happens.
    void keep_remember()
    {
        if (menu_mode_ != kMenuNet)
            return;
        for (const ui::MenuItem &m : menu_.items())
            if (m.tag == kNetRemember)
                net_.remember = m.checked;
    }

    // A saved connection, to change it or (with `error`) because its password is asked for.
    void read_net(const std::string &path, const std::string &error)
    {
        net_ = NetForm{};
        net_.old = net_.name = net_name_of(path);
        net_.kind = net_.saved_kind = net_kind_of(path);
        net_.go = path.substr(std::min(path.size(), net_.old.size() + 5));
        net_.error = error;
        net_.busy = "Wird gelesen …";
        net_focus_ = error.empty() ? kNetServer : kNetPassword;
        post_net("{\"action\":\"read\",\"name\":" + json_text(net_.old) + "}");
    }

    // Remembers what was asked: an answer to an earlier window (closed meanwhile, a slow server)
    // was taken for this one's (review 30.12.2026).
    void post_net(const std::string &body)
    {
        net_asked_ = std::hash<std::string>{}(body);
        source().files_post("network", body);
    }

    void ask_net(const char *action, const char *busy, ui::Feedback &feedback)
    {
        net_.error.clear();
        net_.busy = busy;
        post_net(net_request(net_, action));
        open_net_menu(net_focus_, feedback);
    }

    void open_net_menu(int tag, ui::Feedback &feedback)
    {
        menu_mode_ = kMenuNet;
        std::vector<ui::MenuItem> items = net_items();
        const int focus = row_of(items, tag);
        open_menu(std::move(items), focus, feedback);
    }

    static int row_of(const std::vector<ui::MenuItem> &items, int tag)
    {
        for (std::size_t i = 0; i < items.size(); ++i)
            if (items[i].tag == tag)
                return static_cast<int>(i);
        return 0;
    }

    // One field of the window: "Name: NAS", changed with the keyboard.
    ui::MenuItem net_row(const char *what, const std::string &value, const char *none,
                         int tag) const
    {
        ui::MenuItem m =
            item(what + (value.empty() ? none : i18n::as_is(DeleteAsk::shorten(value, 40))), tag,
                 !net_.busy.empty());
        m.shortcut = "ändern";
        return m;
    }

    std::vector<ui::MenuItem> net_items() const
    {
        std::vector<ui::MenuItem> items;
        const bool smb = net_.kind == "smb";
        items.push_back(
            item(std::string("Art: ") + net_kind_label(net_.kind), kNetKind, !net_.busy.empty()));
        items.back().shortcut = "ändern";
        items.push_back(net_row("Adresse: ", net_.server, "–", kNetServer));
        items.push_back(net_row("Name: ", net_.name, "–", kNetName));
        items.push_back(net_row("Benutzer: ", net_.user,
                                smb                  ? "Gast"
                                : net_.kind == "dav" ? "keiner"
                                                     : "anonymous",
                                kNetUser));
        items.push_back(net_row("Kennwort: ", "", net_password_text(net_).c_str(), kNetPassword));
        if (!smb)
            items.push_back(net_row("Startordner: ", net_.share, "/", kNetShare));
        else if (!net_.asked)
            items.push_back(net_row("Freigabe: ", net_.share, "–", kNetShare));
        ui::MenuItem keep =
            item("Kennwort auf der Konsole merken", kNetRemember, !net_.busy.empty());
        keep.checkable = true;
        keep.checked = net_.remember;
        items.push_back(keep);
        items.push_back(separator());
        if (!net_.error.empty())
        {
            sentence(items, net_.error, true);
            items.push_back(separator());
        }
        if (!net_.busy.empty())
        {
            items.push_back(item(net_.busy, 0, true));
            return items;
        }
        if (net_.asked)
        {
            const std::size_t n = net_.shares.size();
            items.push_back(item(n == 1 ? std::string("1 Freigabe gefunden")
                                        : std::to_string(n) + " Freigaben gefunden",
                                 0, true));
            for (std::size_t i = net_from_; i < n && i < net_from_ + kSharesShown; ++i)
                items.push_back(item(i18n::as_is(DeleteAsk::shorten(net_.shares[i], 40)),
                                     kNetRow + static_cast<int>(i)));
            if (n > kSharesShown)
                items.push_back(item("Weitere Freigaben …", kNetMore));
            return items;
        }
        if (smb)
            items.push_back(item("Freigaben suchen", kNetFind, net_.server.empty()));
        items.push_back(item("Speichern und öffnen", kNetSave,
                             net_.server.empty() || (smb && net_.share.empty())));
        items.push_back(separator());
        sentence(items,
                 smb ? "Von der Freigabe wird nur gelesen. Ein gemerktes Kennwort liegt "
                       "unverschlüsselt auf der Konsole."
                     : "Kennwort und Dateien gehen unverschlüsselt durchs Netz: nur im Heimnetz "
                       "benutzen. Vom Server wird nur gelesen.",
                 false);
        return items;
    }

    // What was typed for a field: back to the window. Another server or user has other shares.
    void submit_net(ui::Feedback &feedback)
    {
        std::string text = name_;
        if (name_mode_ != kNetPassword)
        {
            while (!text.empty() && text.back() == ' ')
                text.pop_back();
            text.erase(0, std::min(text.size(), text.find_first_not_of(' ')));
        }
        else // left empty, the one the console knows stays
            net_.typed_password = !text.empty() || !net_.has_password;
        std::string &to = name_mode_ == kNetServer     ? net_.server
                          : name_mode_ == kNetName     ? net_.name
                          : name_mode_ == kNetUser     ? net_.user
                          : name_mode_ == kNetPassword ? net_.password
                                                       : net_.share;
        to = text;
        std::fill(text.begin(), text.end(), '\0');
        if (name_mode_ != kNetName)
        {
            net_.asked = false;
            net_.error.clear();
        }
        forget_typed_password();
        dialog_ = kNone;
        open_ask_ = kNetMenu;
        feedback.play(audio::Cue::select);
    }

    // The console's answer (Snapshot::fs_net): into the window it was asked from.
    void absorb_net(const FsNet &n)
    {
        if (n.seq == net_seq_)
            return;
        net_seq_ = n.seq;
        if (n.action == "remove" || net_.busy.empty() || n.request != net_asked_)
            return; // the window was closed meanwhile, or it asked something else since
        keep_remember();
        net_.busy.clear();
        if (!n.ok)
        {
            net_.error = n.error;
            if (n.code == "smb_login")
                net_focus_ = net_.user.empty() ? kNetUser : kNetPassword;
        }
        else if (n.action == "read")
        {
            net_.server = net_.saved_server = n.server;
            net_.share = net_.saved_share = n.share;
            net_.user = n.user;
            net_.remember = n.remember;
            // refused or not kept: the old one is of no use
            net_.kind = net_.saved_kind = n.kind;
            net_.has_password = n.has_password && !n.user.empty() && net_.error.empty();
        }
        else if (n.action == "shares")
            take_shares(n);
        else
        {
            net_open_ = net_target(net_, n.path);
            net_ = NetForm{};
            return; // handle() closes the window and opens the share
        }
        if (menu_.is_open() && menu_mode_ == kMenuNet)
        {
            std::vector<ui::MenuItem> items = net_items();
            const int focus = row_of(items, net_focus_);
            menu_.set_items(std::move(items));
            menu_.set_focus(focus);
        }
    }

    void take_shares(const FsNet &n)
    {
        net_.server = n.server;
        if (!n.share.empty())
            net_.share = n.share; // it was in the address (//NAS/Spiele)
        net_.shares = n.shares;
        net_.asked = !n.shares.empty();
        net_from_ = 0;
        net_focus_ = net_.asked ? kNetRow : kNetShare;
        for (std::size_t i = 0; i < n.shares.size(); ++i)
            if (n.shares[i] == net_.share)
            {
                net_from_ = i / kSharesShown * kSharesShown;
                net_focus_ = kNetRow + static_cast<int>(i);
            }
        if (!net_.asked)
            net_.error = "Verbindung steht, aber der Server zeigt keine Freigaben. Bitte den Namen "
                         "der Freigabe eintragen.";
    }

    void send_payload(const char *action, bool replace = false)
    {
        source().files_post("payload", "{\"path\":" + json_text(open_path_) + ",\"action\":\"" +
                                           action + "\"" + (replace ? ",\"replace\":true}" : "}"));
    }

    void run_open(int tag, ui::Feedback &feedback)
    {
        switch (tag)
        {
        case kPlStart:
            open_path_ = path_of(menu_entry_);
            pl_then_start_ = false;
            // not from an NTFS stick, an image or a share: the console says to copy it first
            if (is_ntfs_path(open_path_) || is_net_path(open_path_))
                send_payload("start");
            else
                open_start_menu(feedback);
            break;
        case kPlAdd:
            open_path_ = path_of(menu_entry_);
            pl_then_start_ = false;
            send_payload("add");
            break;
        case kPlGo:
            for (const ui::MenuItem &m : menu_.items())
                if (m.tag == kPlWithAdd)
                    pl_then_start_ = m.checked;
            send_payload(pl_then_start_ ? "add" : "start"); // added first: the answer starts it
            break;
        case kPlReplace:
            send_payload("add", true);
            break;
        case kPlKeep:
            if (pl_then_start_)
                send_payload("start");
            pl_then_start_ = false;
            break;
        case kPkgInfo:
        case kPkgInstall:
            open_path_ = path_of(menu_entry_);
            pkg_install_ = tag == kPkgInstall;
            pkg_ = FsOpen{};
            source().files_post("package", "{\"path\":" + json_text(open_path_) + "}");
            // "Installieren" goes ahead with the answer; only a refusal is shown
            if (tag == kPkgInfo)
                open_package_menu(feedback);
            break;
        case kPkgGo:
            source().files_post("package_install", pkg_.id);
            break;
        case kImgOpen:
            open_path_ = path_of(menu_entry_);
            img_from_ = folder_.path;
            source().files_post("image",
                                "{\"path\":" + json_text(open_path_) + ",\"action\":\"open\"}");
            break;
        case kImgClose:
            leave_drive(eject_path_);
            source().files_post("image",
                                "{\"path\":" + json_text(eject_path_) + ",\"action\":\"close\"}");
            break;
        default:
            break;
        }
    }

    // "Payload starten?": asked, since a payload runs with every right.
    void open_start_menu(ui::Feedback &feedback)
    {
        std::vector<ui::MenuItem> items;
        items.push_back(item(base_of(open_path_), 0, true));
        items.push_back(item("Ein Payload läuft mit vollen Rechten.", 0, true));
        items.push_back(item("Nur aus sicherer Quelle starten.", 0, true));
        items.push_back(separator());
        ui::MenuItem add = item("Vorher zu Payloads hinzufügen", kPlWithAdd);
        add.checkable = true;
        items.push_back(add);
        items.push_back(item("Starten", kPlGo));
        items.push_back(item("Abbrechen", kClose));
        menu_.set_items(items);
        show_menu(feedback);
        menu_.set_focus(6); // "Abbrechen"
    }

    void open_replace_menu(ui::Feedback &feedback)
    {
        std::vector<ui::MenuItem> items;
        items.push_back(item(base_of(open_path_), 0, true));
        items.push_back(item("gibt es bei den Payloads schon.", 0, true));
        items.push_back(item("Ersetzen überschreibt die alte Datei.", 0, true));
        items.push_back(separator());
        items.push_back(item("Ersetzen", kPlReplace, false, true));
        items.push_back(item("Vorhandene behalten", kPlKeep));
        menu_.set_items(items);
        show_menu(feedback);
        menu_.set_focus(5);
    }

    void open_package_menu(ui::Feedback &feedback)
    {
        menu_mode_ = kMenuPkg;
        std::vector<ui::MenuItem> items = package_items();
        const int focus = package_focus(items);
        open_menu(std::move(items), focus, feedback);
    }

    static int package_focus(const std::vector<ui::MenuItem> &items)
    {
        // "Installieren", or "Schließen" while it cannot be installed
        const int last = static_cast<int>(items.size()) - 1;
        return last > 0 && items[static_cast<std::size_t>(last - 1)].tag == kPkgGo &&
                       !items[static_cast<std::size_t>(last - 1)].disabled
                   ? last - 1
                   : last;
    }

    std::vector<ui::MenuItem> package_items() const
    {
        std::vector<ui::MenuItem> items;
        if (pkg_.seq == 0)
        {
            items.push_back(item("Die Konsole prüft das Paket …", 0, true));
            items.push_back(separator());
            items.push_back(item("Schließen", kClose));
            return items;
        }
        if (!pkg_.ok)
            sentence(items, pkg_.error, true);
        else
        {
            const char *const type = pkg_.type == "update" ? "Update"
                                     : pkg_.type == "dlc"  ? "Zusatzinhalt"
                                     : pkg_.type == "base" ? "Spiel"
                                                           : "Paket";
            items.push_back(item(pkg_.name.empty() ? base_of(pkg_.path) : pkg_.name, 0, true));
            items.push_back(item((pkg_.title_id.empty() ? "" : pkg_.title_id + " · ") + type +
                                     (pkg_.plat == 5   ? " · PS5"
                                      : pkg_.plat == 4 ? " · PS4"
                                                       : ""),
                                 0, true));
            items.push_back(item((pkg_.version.empty() ? "" : "Version " + pkg_.version + " · ") +
                                     format_bytes(pkg_.size),
                                 0, true));
            ui::MenuItem on = item("Auf der Konsole", 0, true);
            on.shortcut = pkg_.installed == 1
                              ? (pkg_.installed_version.empty() ? std::string("installiert")
                                                                : pkg_.installed_version)
                          : pkg_.installed == 0 ? "nicht installiert"
                                                : "unbekannt";
            items.push_back(on);
            if (!pkg_.warning.empty())
                sentence(items, pkg_.warning, false);
            if (!pkg_.blocked.empty())
                sentence(items, pkg_.blocked, true);
        }
        items.push_back(separator());
        if (pkg_.ok)
        {
            ui::MenuItem go = item("Installieren", kPkgGo, !pkg_.can_install);
            go.shortcut = "Pakete";
            items.push_back(go);
        }
        items.push_back(item("Schließen", kClose));
        return items;
    }

    // The console's answer about a file (Snapshot::fs_open).
    void absorb_open(const FsOpen &o)
    {
        if (o.seq == open_seq_)
            return;
        open_seq_ = o.seq;
        if (o.path != open_path_)
            return; // about a file asked for before
        if (o.kind == "payload")
        {
            if (!o.ok && o.code == "exists")
                open_ask_ = kPlReplace;
            else
            {
                // added, or there already: it starts now; a copy that failed starts nothing
                if (pl_then_start_ && (o.ok || o.code == "already_there"))
                    send_payload("start");
                pl_then_start_ = false;
            }
        }
        else if (o.kind == "image")
        {
            // into the image, unless the user has gone elsewhere meanwhile
            if (o.ok && !o.place.empty() && folder_.path == img_from_ && !modal())
            {
                history_.push_back(folder_.path);
                source().files_open(o.place);
            }
        }
        else if (o.kind == "package")
        {
            pkg_ = o;
            if (pkg_install_)
            {
                pkg_install_ = false;
                if (o.ok && o.can_install)
                    source().files_post("package_install", o.id);
                else
                    open_ask_ = kPkgInfo;
            }
            else if (menu_.is_open() && menu_mode_ == kMenuPkg)
            {
                std::vector<ui::MenuItem> items = package_items();
                const int focus = package_focus(items);
                menu_.set_items(std::move(items));
                menu_.set_focus(focus);
            }
        }
    }

    // ---------------------------------------------------------------- Stufe 2 (20.12.2026)

    // The console's answers for "Ergebnisse", "Größte Dateien" and the QR code; an open menu that
    // shows them is built anew (set_items keeps its focus).
    void absorb_stage2(const Snapshot &data)
    {
        absorb_open(data.fs_open);
        absorb_archive(data.fs_archive);
        if (data.fs_results.seq != res_seq_)
        {
            res_seq_ = data.fs_results.seq;
            res_ = data.fs_results;
            const bool was_waiting = res_wait_;
            res_wait_ = false;
            if (menu_.is_open() && menu_mode_ == kMenuResults)
            {
                menu_.set_items(results_items());
                if (was_waiting)
                    menu_.set_focus(results_focus());
            }
        }
        if (data.fs_largest.seq != lg_seq_)
        {
            lg_seq_ = data.fs_largest.seq;
            lg_ = data.fs_largest;
            // the first time after the app started: the drive of the folder open now
            if (lg_wait_ && lg_.loaded)
            {
                lg_wait_ = false;
                if (lg_.state.empty() || lg_.state == "idle")
                    start_largest(fs_largest_area(folder_.path, places_));
            }
            if (menu_.is_open() && menu_mode_ == kMenuLargest)
                show_largest_items();
        }
        if (data.fs_handoff.seq != qr_seq_)
        {
            qr_seq_ = data.fs_handoff.seq;
            if (dialog_ == kQrDlg && qr_wait_ && data.fs_handoff.path == qr_folder_)
            {
                qr_wait_ = false;
                qr_ = data.fs_handoff;
                qr_code_ = parse_qr(qr_.svg);
            }
        }
    }

    static ui::MenuItem separator()
    {
        ui::MenuItem m;
        m.separator = true;
        return m;
    }

    // Lines of a sentence: translated first (the dictionary looks up each drawn row), then cut.
    static void sentence(std::vector<ui::MenuItem> &items, const std::string &text, bool danger)
    {
        const std::string shown(gfx::filter_text(text));
        for (const std::string &line : fs_cut_lines(shown, kMenuChars))
            items.push_back(item(line, 0, true, danger));
    }

    void open_menu(std::vector<ui::MenuItem> items, int focus, ui::Feedback &feedback)
    {
        menu_.set_items(std::move(items));
        show_menu(feedback, kWideMenu);
        menu_.set_focus(focus);
    }

    // "Ergebnisse": the file manager's last jobs from the app's history, the newest first; X on one
    // shows it whole.
    void open_results_menu(ui::Feedback &feedback)
    {
        res_wait_ = true;
        source().files_results();
        menu_mode_ = kMenuResults;
        open_menu(results_items(), results_focus(), feedback);
    }

    std::vector<ui::MenuItem> results_items() const
    {
        std::vector<ui::MenuItem> items;
        items.push_back(item("Auftr\xC3\xA4ge des Dateimanagers", 0, true));
        items.push_back(separator());
        const auto now = static_cast<std::int64_t>(std::time(nullptr));
        if (res_.seq == 0)
            items.push_back(item("Wird geladen \xE2\x80\xA6", 0, true));
        else if (res_.failed)
            items.push_back(item("Der Verlauf lie\xC3\x9F sich nicht laden.", 0, true, true));
        else if (res_.rows.empty())
            items.push_back(item("Noch keine Auftr\xC3\xA4ge.", 0, true));
        for (std::size_t i = 0; i < res_.rows.size() && i < kResultsShown; ++i)
        {
            const HistoryEntry &e = res_.rows[i];
            ui::MenuItem m =
                item(fs_result_label(e), kResRow + static_cast<int>(i), false, fs_result_bad(e));
            m.shortcut = fs_when(e.t, now, tz_);
            items.push_back(m);
        }
        items.push_back(separator());
        items.push_back(item("Alle Vorg\xC3\xA4nge: Spiele, Reiter Auftr\xC3\xA4ge", 0, true));
        return items;
    }

    int results_focus() const
    {
        return res_.rows.empty() ? 0 : 2;
    }

    // One job whole: what, where from and to, how much and how long, what went wrong; then its
    // folders.
    void open_result_detail(ui::Feedback &feedback)
    {
        const HistoryEntry &e = res_pick_;
        std::vector<ui::MenuItem> items;
        ui::MenuItem head = item(fs_result_state(e), 0, true, fs_result_bad(e));
        head.shortcut = fs_when(e.t, static_cast<std::int64_t>(std::time(nullptr)), tz_);
        items.push_back(head);
        items.push_back(item(fs_result_names(e), 0, true));
        std::string amount;
        if (e.bytes > 0)
            amount = format_bytes(e.bytes);
        if (e.ms >= 1000)
            amount +=
                (amount.empty() ? "" : " \xC2\xB7 ") + play_duration(static_cast<int>(e.ms / 1000));
        if (!amount.empty())
            items.push_back(item(amount, 0, true));
        const std::string dest = fs_result_target(e);
        if (e.kind == "files_delete")
        {
            if (!e.from.empty())
                items.push_back(item("im Ordner " + e.from, 0, true));
        }
        else if (!e.from.empty() && !dest.empty() && e.from.size() + dest.size() + 10 <= kMenuChars)
            items.push_back(item("von " + e.from + " nach " + dest, 0, true));
        else
        {
            if (!e.from.empty())
                items.push_back(item("von " + e.from, 0, true));
            if (!dest.empty())
                items.push_back(item("nach " + dest, 0, true));
        }
        if (!e.error.empty() || !e.note.empty())
            items.push_back(separator());
        if (!e.error.empty())
            sentence(items, e.error, true);
        if (!e.note.empty())
            sentence(items, e.note, false);
        const int first = static_cast<int>(items.size()) + 1;
        items.push_back(separator());
        if (!dest.empty())
            items.push_back(item(e.kind == "files_delete" ? "Ordner \xC3\xB6"
                                                            "ffnen"
                                                          : "Ziel \xC3\xB6"
                                                            "ffnen",
                                 kResOpenDest));
        if (e.kind != "files_delete" && !e.from.empty())
            items.push_back(item("Quelle \xC3\xB6"
                                 "ffnen",
                                 kResOpenFrom));
        if (static_cast<int>(items.size()) == first)
            items.pop_back(); // nothing to open: no line under the words
        menu_mode_ = kMenuResDetail;
        open_menu(items, std::min(first, static_cast<int>(items.size()) - 1), feedback);
    }

    // "Größte Dateien": the console walks a drive (or a folder) once and keeps the largest files
    // and folders until it walks again or the app starts anew. ask: the page asks for the state
    // (the first opening walks the drive of the folder open now).
    void open_largest_menu(ui::Feedback &feedback, bool ask)
    {
        if (ask)
        {
            lg_wait_ = true;
            source().files_largest({});
        }
        menu_mode_ = kMenuLargest;
        lg_focus_state_.clear();
        show_largest_items();
        show_menu(feedback, kWideMenu);
        menu_.set_focus(lg_focus_index_);
    }

    std::string first_area() const
    {
        return fs_largest_area(folder_.path, places_);
    }

    void start_largest(const std::string &path)
    {
        source().files_largest(path);
        // shown at once; the console's answer follows
        lg_.state = "running";
        lg_.path = path;
        lg_.files = 0;
        lg_.folders = 0;
        lg_.elapsed_s = 0;
        lg_.current.clear();
        lg_.error.clear();
        lg_.files_top.clear();
        lg_.dirs_top.clear();
        lg_wait_ = false;
    }

    // The menu's rows from lg_: the focus goes to the first that can be chosen whenever the state
    // changes (running -> done), else it stays where it is.
    void show_largest_items()
    {
        std::vector<ui::MenuItem> items;
        int focus = 0;
        lg_row_paths_.clear();
        lg_rows_dirs_ = lg_dirs_;
        const std::string area =
            lg_.path.empty() ? std::string() : fs_area_label(lg_.path, places_);
        if (!lg_.loaded && lg_.state.empty())
        {
            items.push_back(item("Gr\xC3\xB6\xC3\x9Fte Dateien", 0, true));
            items.push_back(separator());
            items.push_back(item("Wird geladen \xE2\x80\xA6", 0, true));
        }
        else if (lg_.state == "running")
        {
            items.push_back(item("Gr\xC3\xB6\xC3\x9Fte Dateien: " + area, 0, true));
            items.push_back(separator());
            items.push_back(
                item("Durchsuche \xE2\x80\xA6 " + std::to_string(lg_.files) + " Dateien", 0, true));
            items.push_back(item(std::to_string(lg_.folders) + " Ordner \xC2\xB7 seit " +
                                     play_duration(std::max(lg_.elapsed_s, 1)),
                                 0, true));
            if (!lg_.current.empty())
                items.push_back(item(lg_.current, 0, true));
            items.push_back(item("Dauert auf einer vollen SSD", 0, true));
            items.push_back(item("bis zu einer Minute.", 0, true));
            items.push_back(separator());
            focus = static_cast<int>(items.size());
            items.push_back(item("Abbrechen", kLgCancel));
        }
        else
        {
            const bool done = lg_.state == "done";
            std::string head = area.empty() ? std::string("Gr\xC3\xB6\xC3\x9Fte Dateien") : area;
            if (done && lg_dirs_)
                head += " \xC2\xB7 Ordner";
            if (done && lg_.done_at > 0)
                head += " \xC2\xB7 Stand " +
                        fs_when(lg_.done_at, static_cast<std::int64_t>(std::time(nullptr)), tz_);
            items.push_back(item(head, 0, true));
            items.push_back(separator());
            if (lg_.state == "cancelled" || lg_.state == "failed")
                sentence(items,
                         !lg_.error.empty() ? lg_.error
                         : lg_.state == "cancelled"
                             ? std::string("Abgebrochen.")
                             : std::string("Das Durchsuchen ist gescheitert."),
                         lg_.state == "failed");
            const std::vector<FsLargestRow> &rows = lg_dirs_ ? lg_.dirs_top : lg_.files_top;
            for (std::size_t i = 0; done && i < rows.size() && i < kLargestShown; ++i)
            {
                if (lg_row_paths_.empty())
                    focus = static_cast<int>(items.size());
                ui::MenuItem m = item(lg_dirs_ ? rows[i].path : base_of(rows[i].path),
                                      kLgRow + static_cast<int>(i));
                m.shortcut = format_bytes(rows[i].size);
                items.push_back(m);
                lg_row_paths_.push_back(rows[i].path);
            }
            if (done && rows.empty())
                items.push_back(
                    item(lg_dirs_ ? "Hier liegen keine Ordner." : "Hier liegen keine Dateien.", 0,
                         true));
            if (done && !lg_.error.empty())
                sentence(items, lg_.error, false);
            items.push_back(separator());
            if (lg_row_paths_.empty())
                focus = static_cast<int>(items.size());
            if (done)
                items.push_back(item(lg_dirs_ ? "Dateien zeigen" : "Ordner zeigen", kLgDirs));
            ui::MenuItem where =
                item("Bereich: " + (area.empty() ? fs_area_label(first_area(), places_) : area),
                     kLgArea);
            where.shortcut = "wechseln";
            items.push_back(where);
            items.push_back(item("Neu durchsuchen", kLgRescan));
        }
        const bool moved = lg_.state != lg_focus_state_ || lg_dirs_ != lg_focus_dirs_;
        lg_focus_state_ = lg_.state;
        lg_focus_dirs_ = lg_dirs_;
        // the row the focus is on, by what it does: a line more or less above it (the folder the
        // walk is in comes and goes) must not move it onto another one
        int keep = -1;
        const std::vector<ui::MenuItem> &was = menu_.items();
        if (!moved && menu_.focus() >= 0 && menu_.focus() < static_cast<int>(was.size()))
        {
            const int tag = was[static_cast<std::size_t>(menu_.focus())].tag;
            for (std::size_t i = 0; tag != 0 && i < items.size(); ++i)
                if (items[i].tag == tag)
                    keep = static_cast<int>(i);
        }
        menu_.set_items(std::move(items));
        if (moved || keep < 0)
        {
            lg_focus_index_ = focus;
            menu_.set_focus(focus);
        }
        else
            menu_.set_focus(keep);
    }

    // Where "Größte Dateien" walks: the drives and places but "/" (the whole system is not walked),
    // and the folder open now.
    void open_area_menu(ui::Feedback &feedback)
    {
        area_paths_.clear();
        std::vector<ui::MenuItem> items;
        items.push_back(item("Wo suchen?", 0, true));
        items.push_back(separator());
        int focus = 2;
        bool here_listed = false;
        for (const FsPlace &p : places_)
        {
            if (p.path.empty() || p.path == "/")
                continue;
            if (p.path == lg_.path)
                focus = static_cast<int>(items.size());
            here_listed = here_listed || p.path == folder_.path;
            ui::MenuItem m = item(p.label.empty() ? p.path : p.label,
                                  kAreaRow + static_cast<int>(area_paths_.size()));
            items.push_back(m);
            area_paths_.push_back(p.path);
        }
        if (!folder_.path.empty() && folder_.path != "/" && !here_listed)
        {
            if (folder_.path == lg_.path)
                focus = static_cast<int>(items.size());
            items.push_back(item("Dieser Ordner: " + folder_.path,
                                 kAreaRow + static_cast<int>(area_paths_.size())));
            area_paths_.push_back(folder_.path);
        }
        menu_mode_ = kMenuArea;
        open_menu(items, focus, feedback);
    }

    // "Am Handy oder PC laden …": the console keeps the folder and the names under a short key; the
    // QR code opens the browser's file manager there with them picked. Entries of several folders
    // (hits of the search below folders) cannot be picked together: then only the one the menu
    // was opened for.
    void open_qr(ui::Feedback &feedback)
    {
        const std::string folder = fs_common_folder(menu_paths_);
        qr_names_.clear();
        if (!folder.empty())
        {
            qr_folder_ = folder;
            for (const std::string &p : menu_paths_)
                qr_names_.push_back(base_of(p));
            qr_one_dir_ = menu_targets_.size() == 1 && menu_targets_[0].type == "dir";
        }
        else
        {
            qr_folder_ = fs_parent_of(path_of(menu_entry_));
            qr_names_.push_back(base_of(path_of(menu_entry_)));
            qr_one_dir_ = menu_entry_.type == "dir";
        }
        qr_ = FsHandoff{};
        qr_code_ = QrCode{};
        qr_wait_ = true;
        dialog_ = kQrDlg;
        feedback.play(audio::Cue::select);
        source().files_handoff(qr_folder_, qr_names_);
    }

    void draw_qr(ui::Canvas &canvas, ui::Painter &paint, const Rect &panel,
                 const ui::HintLayout &layout, const ui::GlyphStyle &glyphs) const
    {
        gfx::DrawList &list = canvas.list;
        const ui::Fonts &fonts = canvas.fonts;
        const std::size_t n = qr_names_.size();
        ui::text(list, fonts.display, "Am Handy oder PC herunterladen", panel.x + 40.0f,
                 panel.y + 66.0f, 36.0f, kInk);
        const std::string what = n == 1 ? qr_names_[0] : std::to_string(n) + " Eintr\xC3\xA4ge";
        ui::text(list, fonts.regular,
                 ui::fit_label(paint, what + " \xC2\xB7 aus " + qr_folder_, 21.0f, panel.w - 80.0f),
                 panel.x + 40.0f, panel.y + 104.0f, 21.0f, kMuted);
        const float side = 600.0f;
        const Rect box{panel.x + 70.0f, panel.y + 160.0f, side, side};
        const float tx = box.x + side + 80.0f;
        const float tw = panel.x + panel.w - 40.0f - tx;
        if (!qr_.error.empty())
        {
            list.rounded_rect(box, 18.0f, Color::rgb(0x3880ff, 0.10f));
            paragraph(canvas, qr_.error, box.x + 40.0f, box.cy() - 20.0f, side - 80.0f, kCritical,
                      4);
        }
        else if (qr_code_.empty())
        {
            list.rounded_rect(box, 18.0f, Color::rgb(0x3880ff, 0.10f));
            ui::text(list, fonts.regular, "Wird vorbereitet \xE2\x80\xA6", box.cx(),
                     box.cy() + 8.0f, 24.0f, kMuted, gfx::Align::center);
        }
        else
        {
            // dark on white, as a camera expects it; its quiet zone is part of the viewBox
            list.rounded_rect(box, 18.0f, Color::rgb(0xffffff));
            const float cell = side / static_cast<float>(qr_code_.size);
            for (const QrCode::Run &r : qr_code_.runs)
                list.rounded_rect({box.x + static_cast<float>(r.x) * cell,
                                   box.y + static_cast<float>(r.y) * cell,
                                   static_cast<float>(r.w) * cell + 0.5f, cell + 0.5f},
                                  0.0f, Color::rgb(0x0b1430));
        }
        // each line on its own: the dictionary looks up every drawn line
        const std::string picked = n > 1         ? "die Eintr\xC3\xA4ge ausgew\xC3\xA4hlt."
                                   : qr_one_dir_ ? "der Ordner ausgew\xC3\xA4hlt."
                                                 : "die Datei ausgew\xC3\xA4hlt.";
        // the numbers apart from the sentences: each sentence is looked up on its own
        const std::pair<const char *, std::string> steps[] = {
            {"1", "Den Code mit der Kamera scannen."},
            {"2", "Der Dateimanager \xC3\xB6"
                  "ffnet sich im Browser"},
            {"", "bei " + qr_folder_ + ", " + picked},
            {"3", "\xE2\x80\x9EHerunterladen \xE2\x80\xA6\xE2\x80\x9C w\xC3\xA4hlen."}};
        float ty = box.y + 60.0f;
        for (const auto &[number, line] : steps)
        {
            ui::text(list, fonts.regular, number, tx, ty, 29.0f, kInk);
            ui::text(list, fonts.regular, ui::fit_label(paint, line, 29.0f, tw - 36.0f), tx + 36.0f,
                     ty, 29.0f, kInk);
            ty += 58.0f;
        }
        ty += 60.0f;
        if (!qr_.url.empty())
        {
            ui::text(list, fonts.regular, "Ohne Kamera: am PC eingeben", tx, ty, 22.0f, kMuted);
            ty += 40.0f;
            ui::text(list, fonts.semibold, ui::fit_label(paint, qr_.url, 26.0f, tw), tx, ty, 26.0f,
                     kInk);
        }
        ty = box.y + side - 104.0f;
        const char *const notes[] = {
            "Handy oder PC m\xC3\xBCssen im selben Netz sein wie die Konsole.",
            "Mehrere Eintr\xC3\xA4ge: vorher ausw\xC3\xA4hlen, dann hier.",
            "Der Code gilt 30 Minuten."};
        for (const char *line : notes)
        {
            ui::text(list, fonts.regular, ui::fit_label(paint, line, 22.0f, tw), tx, ty, 22.0f,
                     kMuted);
            ty += 36.0f;
        }
        const ui::Hint hints[] = {{ui::Button::circle, "Schlie\xC3\x9F"
                                                       "en"}};
        ui::draw_hints(list, fonts, glyphs, hints, 1, panel.x + 40.0f, false, layout);
    }

    // Delete asks first (user, 06.11.2026; it used to fire at once): the question names what goes -
    // the names, folder or file, where they lie - and the focus opens on "Abbrechen".
    void open_delete_dialog(ui::Feedback &feedback)
    {
        // what the menu was opened for (open_entry_menu), not what lies under the cursor now
        const std::vector<FsEntry> &t = menu_targets_;
        if (t.empty() || menu_paths_.size() != t.size())
            return;
        delete_paths_.clear();
        std::vector<std::string> names;
        bool any_folder = false;
        for (std::size_t i = 0; i < t.size(); ++i)
        {
            const FsEntry &e = t[i];
            const std::string &full = menu_paths_[i];
            delete_paths_.push_back(full);
            const bool folder = e.type == "dir";
            any_folder = any_folder || folder;
            if (names.size() >= kDeleteShown)
                continue;
            std::string what = folder ? "Ordner" : format_bytes(e.size);
            const auto s = sizes_.find(full);
            if (folder && s != sizes_.end() && !s->second.failed)
                what += " \xC2\xB7 " + format_bytes(s->second.bytes);
            // a hit of the search below folders is named by its whole path: hits of the same name
            // ("param.json") could not be told apart, and the note only named the folder searched
            names.push_back(e.full.empty() ? DeleteAsk::line(e.name, what)
                                           : "\xE2\x80\x9E" + shorten_path(full) +
                                                 "\xE2\x80\x9C \xC2\xB7 " + what);
        }
        if (t.size() > names.size())
            names.push_back("und " + std::to_string(t.size() - names.size()) + " weitere");
        std::vector<std::string> notes{search_deep_shown()
                                           ? "Gefunden in " + folder_.path + " und darunter"
                                           : "Ordner: " + folder_.path};
        const bool system = std::any_of(delete_paths_.begin(), delete_paths_.end(),
                                        [](const std::string &p) { return fs_system_path(p); });
        const std::string warn =
            std::string("Das lässt sich nicht rückgängig machen.") +
            (any_folder ? "\nOrdner werden mit allem gelöscht, was darin liegt." : "") +
            (system ? "\nSystembereich der Konsole: Ein Fehlgriff kann\nSpiele, Apps, "
                      "Spielst\xC3\xA4nde oder die Konsole\nselbst unbrauchbar machen."
                    : "");
        ask_.open(t.size() > 1         ? std::to_string(t.size()) + " Einträge löschen?"
                  : t[0].type == "dir" ? "Ordner löschen?"
                                       : "Datei löschen?",
                  names, notes, feedback, "Das wird endgültig gelöscht:", warn);
    }

    // A path as one line of the delete question: too long a one keeps its beginning and, longer,
    // its end (the game's folder and the file's name tell which hit it is), with "…" between.
    // A file's name in a menu row that says more than the name: its start and its end.
    static std::string shorten_name(const std::string &name)
    {
        constexpr std::size_t kMax = 34;
        if (name.size() <= kMax)
            return name;
        std::size_t head = 12;
        std::size_t tail = name.size() - 20;
        while (head > 0 && (static_cast<unsigned char>(name[head]) & 0xC0) == 0x80)
            --head;
        while (tail < name.size() && (static_cast<unsigned char>(name[tail]) & 0xC0) == 0x80)
            ++tail;
        return name.substr(0, head) + "\xE2\x80\xA6" + name.substr(tail);
    }

    static std::string shorten_path(const std::string &path)
    {
        constexpr std::size_t kMax = 58;
        if (path.size() <= kMax)
            return path;
        std::size_t head = 16;
        std::size_t tail = path.size() - 40;
        while (head > 0 && (static_cast<unsigned char>(path[head]) & 0xC0) == 0x80)
            --head;
        while (tail < path.size() && (static_cast<unsigned char>(path[tail]) & 0xC0) == 0x80)
            ++tail;
        return path.substr(0, head) + "\xE2\x80\xA6" + path.substr(tail);
    }

    void open_name(int mode, ui::Feedback &feedback)
    {
        (void)feedback;
        open_name(mode);
    }

    void open_name(int mode)
    {
        name_mode_ = mode;
        name_error_.clear();
        name_ = mode == kRename    ? menu_entry_.name
                : mode == kSearch  ? search_q_
                : mode == kNewFile ? std::string("Neue Textdatei.txt")
                : mode == kPath    ? (folder_.path.empty() || folder_.path == "/" ? std::string("/")
                                                                                  : folder_.path + "/")
                : mode == kBmRename    ? bm_label_
                : mode == kArcDest     ? arc_dest_
                : mode == kNetServer   ? net_.server
                : mode == kNetName     ? net_.name
                : mode == kNetUser     ? net_.user
                : mode == kNetPassword ? net_.password
                : mode == kNetShare    ? net_.share
                                       : std::string("Neuer Ordner");
        // a path may be long; a name of a pinned folder is checked for its 40 characters on Fertig
        const bool path = mode == kPath || mode == kArcDest;
        keys_.style.max_length = path                                         ? 1000
                                 : mode == kNetServer || mode == kNetPassword ? 250
                                 : mode == kNetName                           ? 40
                                                                              : 120;
        std::vector<ui::KeyboardLayout> layouts = german_layouts(); // the language may have changed
        if (net_field(mode))
            keys_.set_shift(ui::KeyboardShift::off); // names and passwords as they are
        if (path)
        {
            // a path needs "/" often and capitals seldom: the signs come right after the letters
            // (one press of R2), and shift starts off
            std::swap(layouts[1], layouts[2]);
            keys_.set_shift(ui::KeyboardShift::off);
        }
        keys_.set_layouts(std::move(layouts));
        keys_.set_layout(0);
        keys_.set_length(static_cast<int>(name_.size()));
        keys_.set_active(true);
        keys_.enter();
        dialog_ = kName;
    }

    const char *name_title() const
    {
        switch (name_mode_)
        {
        case kRename:
            return "Umbenennen";
        case kSearch:
            return "Suchen";
        case kNewFile:
            return "Neue Textdatei";
        case kPath:
            return "Pfad eingeben";
        case kBmRename:
            return "Lesezeichen umbenennen";
        case kArcDest:
            return "Ziel zum Entpacken";
        case kNetServer:
            return net_.kind == "smb" ? "Adresse (PC oder NAS)" : "Adresse des Servers";
        case kNetName:
            return "Name bei den Orten";
        case kNetUser:
            return "Benutzer";
        case kNetPassword:
            return "Kennwort";
        case kNetShare:
            return net_.kind == "smb" ? "Freigabe" : "Startordner";
        default:
            return "Neuer Ordner";
        }
    }

    std::string name_subtitle() const
    {
        const std::string sep = " \xC2\xB7 ";
        switch (name_mode_)
        {
        case kSearch:
            return std::string(deep_on() ? "In " + folder_.path + " und darunter"
                                         : "In " + folder_.path) +
                   sep + "Teil des Namens; * und ? als Platzhalter";
        case kNewFile:
            return "Ordner: " + folder_.path + sep + "leer anlegen, dann bearbeiten";
        case kPath:
            return "Ordner oder Datei" + sep + "eine Datei \xC3\xB6" + "ffnet ihren Ordner";
        case kArcDest:
            return base_of(arc_path_) + sep + "fehlt der Ordner, wird er angelegt";
        case kNetServer:
            return net_.kind == "smb"   ? "zum Beispiel 192.168.1.20 oder der Name des Geräts"
                   : net_.kind == "dav" ? "zum Beispiel http://192.168.1.20:5005"
                                        : "zum Beispiel 192.168.1.20 oder 192.168.1.20:2121";
        case kNetName:
            return "zum Beispiel NAS; leer: wie die Adresse";
        case kNetUser:
            return net_.kind == "smb"   ? "leer: Anmeldung als Gast"
                   : net_.kind == "dav" ? "leer: ohne Anmeldung"
                                        : "leer: Anmeldung als „anonymous“";
        case kNetPassword:
            return net_.has_password && !net_.typed_password ? "leer: das bisherige bleibt"
                                                             : "das Kennwort dieses Benutzers";
        case kNetShare:
            return net_.kind == "smb" ? "der Name der Freigabe, wie ihn der PC oder das NAS zeigt"
                                      : "zum Beispiel /Spiele; leer: der oberste Ordner";
        case kBmRename:
            return "Ordner: " + bm_path_ + sep + "h\xC3\xB6" + "chstens 40 Zeichen";
        default:
            return "Ordner: " + folder_.path;
        }
    }

    // "Pfad eingeben" (20.12.2026, as the web page): the folder opens; a file opens its folder with
    // the focus on it; a path that is neither brings the keyboard back with the console's words,
    // and the page stays where it was.
    void submit_path(ui::Feedback &feedback)
    {
        const std::string path = fs_typed_path(name_);
        if (path.empty())
        {
            name_error_ = "Der Pfad muss mit / beginnen.";
            feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.6f);
            return;
        }
        dialog_ = kNone;
        if (path == folder_.path)
        {
            feedback.play(audio::Cue::select);
            return;
        }
        typed_text_ = name_;
        typed_path_ = path;
        path_from_ = folder_.path;
        path_error_.clear();
        path_step_ = 1;
        end_search();
        open(path, feedback);
    }

    // The next step after a typed path, once a list has come.
    void follow_typed_path()
    {
        const std::string parent = fs_parent_of(typed_path_);
        if (path_step_ == 1)
        {
            if (folder_.path != typed_path_)
                return;
            if (folder_.error.empty())
            {
                path_step_ = 0; // the folder is open
                return;
            }
            // not a folder that opens: perhaps a file, in the folder above (no way back is noted:
            // O leads to where the path was typed)
            path_error_ = folder_.error;
            path_step_ = 2;
            came_from_ = typed_path_;
            source().files_open(parent);
            return;
        }
        if (path_step_ == 2)
        {
            if (folder_.path != parent)
                return;
            const std::string name = base_of(typed_path_);
            for (const FsEntry &e : folder_.entries)
            {
                if (e.name == name)
                {
                    path_step_ = 0; // the file is here: focus_came_from() put the cursor on it
                    return;
                }
            }
            came_from_.clear();
            path_step_ = 3;
            source().files_open(path_from_);
            return;
        }
        if (path_step_ == 3 && folder_.path == path_from_)
        {
            path_step_ = 0;
            open_name(kPath);
            name_ = typed_text_;
            name_error_ = path_error_.empty() ? std::string("Ordner nicht gefunden.") : path_error_;
            keys_.set_length(static_cast<int>(name_.size()));
        }
    }

    void submit_name(ui::Feedback &feedback)
    {
        if (name_mode_ == kEditLineMode)
        {
            if (edit_line_ >= 0 && edit_line_ < static_cast<int>(edit_text_.lines.size()))
                edit_text_.lines[static_cast<std::size_t>(edit_line_)] =
                    name_ + (edit_cr_ ? std::string(1, static_cast<char>(13)) : std::string());
            edit_new_line_ = false;
            update_marks();
            dialog_ = kEditor;
            feedback.play(audio::Cue::select);
            return;
        }
        if (name_mode_ == kSearch)
        {
            // an empty term ends the search; with "Auch Unterordner" the console searches below
            if (name_.empty())
                end_search();
            else
            {
                search_q_ = name_;
                picked_.clear();
                if (deep_on())
                {
                    search_sent_ = true;
                    source().files_search(folder_.path, search_q_);
                }
            }
            sort_entries();
            key_.clear();
            rebuild();
            list_.set_focus(0);
            dialog_ = kNone;
            feedback.play(audio::Cue::select);
            return;
        }
        if (name_mode_ == kPath)
        {
            submit_path(feedback);
            return;
        }
        if (name_mode_ == kArcDest)
        {
            submit_dest(feedback);
            return;
        }
        if (net_field(name_mode_))
        {
            submit_net(feedback);
            return;
        }
        if (name_mode_ == kBmRename)
        {
            const std::string label = fs_bookmark_label(name_);
            if (label.empty())
            {
                name_error_ = "Bitte einen Namen mit h\xC3\xB6"
                              "chstens 40 Zeichen eingeben.";
                feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.6f);
                return;
            }
            source().files_post("bookmark",
                                "{\"action\":\"rename\",\"path\":" + json_text(bm_path_) +
                                    ",\"label\":" + json_text(label) + "}");
            dialog_ = kNone;
            feedback.play(audio::Cue::select);
            return;
        }
        if (name_.empty() || name_ == "." || name_ == ".." ||
            name_.find('/') != std::string::npos || name_.find('\\') != std::string::npos)
        {
            name_error_ = "Ein Name darf nicht leer sein und kein / oder \\ enthalten.";
            feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.6f);
            return;
        }
        if (name_mode_ == kRename)
            source().files_post("rename", "{\"path\":" + json_text(path_of(menu_entry_)) +
                                              ",\"name\":" + json_text(name_) + "}");
        else if (name_mode_ == kNewFile)
        {
            // the answer (Snapshot::fs_made) opens the editor, or brings the keyboard back
            made_wait_ = true;
            source().files_post("newfile", "{\"path\":" + json_text(folder_.path) +
                                               ",\"name\":" + json_text(name_) + "}");
        }
        else
            source().files_post("mkdir", "{\"path\":" + json_text(folder_.path) +
                                             ",\"name\":" + json_text(name_) + "}");
        dialog_ = kNone;
        feedback.play(audio::Cue::select);
    }

    // ---------------------------------------------------------------- the picture

    // Pictures the browser shows and this page does not decode (the decoder knows PNG and JPEG).
    static bool other_picture(const std::string &name)
    {
        const std::size_t dot = name.find_last_of('.');
        if (dot == std::string::npos)
            return false;
        std::string ext = name.substr(dot + 1);
        for (char &c : ext)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return ext == "gif" || ext == "webp" || ext == "bmp" || ext == "ico";
    }

    void show_picture(const std::string &path, ui::Feedback &feedback)
    {
        feedback.play(audio::Cue::select);
        dialog_ = kPicture;
        picture_path_ = path;
        picture_info_ = FsPicture{};
        picture_info_.path = path;
        picture_quarters_ = 0;
        fit_picture(true);
        if (!is_picture_name(base_of(path)))
        {
            picture_info_.error = "In der Vollbild-App lassen sich PNG- und JPEG-Bilder ansehen. "
                                  "Dieses Bild zeigt der Browser.";
            return;
        }
        file_picture().want(path, 0);
        source().files_picture(path, 0);
    }

    void close_picture(ui::Feedback &feedback)
    {
        dialog_ = kNone;
        file_picture().drop(); // the pixels and the texture are let go
        feedback.play(audio::Cue::back);
    }

    // The fitted size, in the middle; at once when a picture opens, smoothly after that.
    void fit_picture(bool at_once)
    {
        picture_zoom_ = 1.0f;
        picture_x_ = 0.0f;
        picture_y_ = 0.0f;
        if (at_once)
        {
            zoom_shown_.snap(1.0f);
            pan_x_shown_.snap(0.0f);
            pan_y_shown_.snap(0.0f);
        }
    }

    bool picture_ready() const
    {
        const PictureShown s = file_picture().shown();
        return picture_info_.error.empty() && s.path == picture_path_ && s.texture != 0;
    }

    static Rect picture_box(const Rect &panel)
    {
        return {panel.x + 40.0f, panel.y + 128.0f, panel.w - 80.0f, panel.h - 128.0f - 92.0f};
    }

    // R2 and L2 zoom, the D-pad and the left stick move, Triangle turns, Square fits, Circle (and
    // X, as in the text viewer) closes.
    void handle_picture(const InputFrame &input, ui::Feedback &feedback)
    {
        if (input.is_pressed(Action::back) || input.is_pressed(Action::confirm))
        {
            close_picture(feedback);
            return;
        }
        picture_stick_x_ = 0.0f;
        picture_stick_y_ = 0.0f;
        if (!picture_ready())
            return;
        if (input.is_pressed(Action::north))
        {
            picture_quarters_ = (picture_quarters_ + 1) % 4;
            fit_picture(false);
            file_picture().want(picture_path_, picture_quarters_);
            source().files_picture(picture_path_, picture_quarters_);
            feedback.play(audio::Cue::select);
            return;
        }
        if (input.is_pressed(Action::west))
        {
            fit_picture(false);
            feedback.play(audio::Cue::focus);
            return;
        }
        if (input.is_pressed(Action::jump_next) || input.is_pressed(Action::jump_prev))
        {
            const bool in = input.is_pressed(Action::jump_next);
            const float next =
                std::clamp(picture_zoom_ * (in ? 1.25f : 0.8f), 1.0f, kPictureMaxZoom);
            if (std::fabs(next - picture_zoom_) < 1e-4f)
            {
                feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.4f);
                return;
            }
            // about the middle of the box: what is in the middle stays there
            const float k = next / picture_zoom_;
            picture_x_ *= k;
            picture_y_ *= k;
            picture_zoom_ = next;
            feedback.play(audio::Cue::focus);
            return;
        }
        if (!input.nav_from_stick)
        {
            // the view moves the way the D-pad points: the picture moves the other way
            if (input.nav == Direction::left)
                picture_x_ += kPicturePanStep;
            else if (input.nav == Direction::right)
                picture_x_ -= kPicturePanStep;
            else if (input.nav == Direction::up)
                picture_y_ += kPicturePanStep;
            else if (input.nav == Direction::down)
                picture_y_ -= kPicturePanStep;
        }
        picture_stick_x_ = input.stick_x;
        picture_stick_y_ = input.stick_y;
    }

    void update_picture(float dt)
    {
        picture_x_ -= picture_stick_x_ * kPictureStickSpeed * dt;
        picture_y_ -= picture_stick_y_ * kPictureStickSpeed * dt;
        // never further than the picture's edge: the box stays filled where the picture is larger
        const PictureShown s = file_picture().shown();
        if (s.path == picture_path_ && s.width > 0 && s.height > 0)
        {
            const Rect box = picture_box(kPanel);
            const float scale = picture_fit(box.w, box.h, s.width, s.height) * picture_zoom_;
            const float lx = picture_pan_limit(box.w, static_cast<float>(s.width) * scale);
            const float ly = picture_pan_limit(box.h, static_cast<float>(s.height) * scale);
            picture_x_ = std::clamp(picture_x_, -lx, lx);
            picture_y_ = std::clamp(picture_y_, -ly, ly);
        }
        zoom_shown_.target = picture_zoom_;
        pan_x_shown_.target = picture_x_;
        pan_y_shown_.target = picture_y_;
        zoom_shown_.update(dt, 16.0f);
        pan_x_shown_.update(dt, 16.0f);
        pan_y_shown_.update(dt, 16.0f);
    }

    void draw_picture(ui::Canvas &canvas, ui::Painter &paint, const Rect &panel,
                      const ui::HintLayout &layout, const ui::GlyphStyle &glyphs) const
    {
        gfx::DrawList &list = canvas.list;
        const ui::Fonts &fonts = canvas.fonts;
        ui::text(list, fonts.display,
                 ui::fit_label(paint, base_of(picture_path_), 36.0f, panel.w - 80.0f),
                 panel.x + 40.0f, panel.y + 66.0f, 36.0f, kInk);
        const PictureShown s = file_picture().shown();
        const bool ready = picture_ready();
        std::string about = picture_path_;
        const std::string sep = " \xC2\xB7 ";
        if (picture_info_.width > 0 && picture_info_.height > 0)
            about += sep + std::to_string(picture_info_.width) + " \xC3\x97 " +
                     std::to_string(picture_info_.height) + " Pixel";
        if (picture_info_.size > 0)
            about += sep + format_bytes(picture_info_.size);
        if (ready)
            about +=
                sep + std::to_string(static_cast<int>(std::lround(picture_zoom_ * 100.0f))) + " %";
        ui::text(list, fonts.regular, ui::fit_label(paint, about, 21.0f, panel.w - 80.0f),
                 panel.x + 40.0f, panel.y + 104.0f, 21.0f, kMuted);
        const Rect box = picture_box(panel);
        list.rounded_rect(box, 14.0f, kNavy.with_alpha(0.7f));
        if (!picture_info_.error.empty())
            paragraph(canvas, picture_info_.error, box.x + 40.0f, box.y + 80.0f, box.w - 80.0f,
                      kCritical, 4);
        else if (!ready && dialog_ == kPicture)
            ui::text(list, fonts.semibold, "Wird geladen \xE2\x80\xA6", box.cx(), box.cy() + 10.0f,
                     30.0f, kInk, gfx::Align::center);
        else if (ready)
        {
            const float scale = picture_fit(box.w, box.h, s.width, s.height) * zoom_shown_.value;
            const float w = static_cast<float>(s.width) * scale;
            const float h = static_cast<float>(s.height) * scale;
            list.push_clip(box);
            list.image(s.texture,
                       {box.cx() - w * 0.5f + pan_x_shown_.value,
                        box.cy() - h * 0.5f + pan_y_shown_.value, w, h},
                       gfx::kFullUv, Color::rgb(0xffffff));
            list.pop_clip();
            if (s.quarters != picture_quarters_)
                ui::text(list, fonts.semibold, "Wird gedreht \xE2\x80\xA6", box.cx(),
                         box.y + box.h - 24.0f, 22.0f, kInk, gfx::Align::center);
        }
        // a picture that cannot be shown can only be closed: no keys that do nothing
        const ui::Hint hints[] = {{ui::Button::l2, "Kleiner"},
                                  {ui::Button::r2, "Gr\xC3\xB6\xC3\x9F"
                                                   "er"},
                                  {ui::Button::dpad, "Verschieben"},
                                  {ui::Button::triangle, "Drehen"},
                                  {ui::Button::square, "Einpassen"},
                                  {ui::Button::circle, "Schlie\xC3\x9F"
                                                       "en"}};
        // ... and one that is still loading too (review of 22.12.2026)
        if (picture_info_.error.empty() && ready)
            ui::draw_hints(list, fonts, glyphs, hints, 6, panel.x + 40.0f, false, layout);
        else
            ui::draw_hints(list, fonts, glyphs, hints + 5, 1, panel.x + 40.0f, false, layout);
    }

    // ---------------------------------------------------------------- the line editor

    void open_editor(const std::string &path)
    {
        edit_path_ = path;
        edit_text_ = EditText{};
        edit_text_.lines = {std::string()};
        edit_before_.clear();
        edit_marks_ = {false};
        edit_changed_ = 0;
        edit_error_.clear();
        edit_loading_ = true;
        edit_ready_ = false;
        edit_saving_ = false;
        edit_new_line_ = false;
        edit_focus_ = 0;
        edit_top_ = 0;
        dialog_ = kEditor;
        source().files_view(path);
    }

    bool dirty() const
    {
        return edit_ready_ && edit_text_.lines != edit_before_;
    }

    void update_marks()
    {
        edit_marks_ = edit_marks(edit_text_.lines, edit_before_);
        edit_changed_ = static_cast<int>(std::count(edit_marks_.begin(), edit_marks_.end(), true));
        if (edit_changed_ == 0 && edit_text_.lines.size() != edit_before_.size())
            edit_changed_ = 1; // lines taken out leave no mark, but the text is changed
    }

    void scroll_to_focus()
    {
        if (edit_focus_ < edit_top_)
            edit_top_ = edit_focus_;
        else if (edit_focus_ >= edit_top_ + kEditRows)
            edit_top_ = edit_focus_ - kEditRows + 1;
    }

    void handle_editor(const InputFrame &input, ui::Feedback &feedback)
    {
        if (edit_saving_)
            return; // the answer of the app is on its way
        if (!edit_ready_)
        {
            // loading, or the file cannot be edited: O (or X) leaves
            if (input.is_pressed(Action::back) ||
                (!edit_loading_ && input.is_pressed(Action::confirm)))
            {
                dialog_ = kNone;
                feedback.play(audio::Cue::back);
            }
            return;
        }
        const int count = static_cast<int>(edit_text_.lines.size());
        if (input.is_pressed(Action::back))
        {
            if (dirty())
                open_discard_menu(feedback);
            else
            {
                dialog_ = kNone;
                feedback.play(audio::Cue::back);
            }
            return;
        }
        int to = edit_focus_;
        if (input.nav == Direction::down)
            to = std::min(count - 1, edit_focus_ + 1);
        else if (input.nav == Direction::up)
            to = std::max(0, edit_focus_ - 1);
        else if (input.is_pressed(Action::jump_next))
            to = std::min(count - 1, edit_focus_ + kEditRows - 1);
        else if (input.is_pressed(Action::jump_prev))
            to = std::max(0, edit_focus_ - (kEditRows - 1));
        if (to != edit_focus_)
        {
            edit_focus_ = to;
            scroll_to_focus();
            feedback.play(audio::Cue::focus);
            return;
        }
        if (input.is_pressed(Action::confirm))
            open_line_edit(edit_focus_, feedback);
        else if (input.is_pressed(Action::west))
            open_line_menu(feedback);
        else if (input.is_pressed(Action::north))
            save_editor(feedback);
    }

    void open_line_edit(int index, ui::Feedback &feedback)
    {
        std::string line = edit_text_.lines[static_cast<std::size_t>(index)];
        edit_cr_ = !line.empty() &&
                   line.back() == static_cast<char>(13); // a CR of mixed line endings is kept
        if (edit_cr_)
            line.pop_back();
        if (line.size() > kEditMaxLineBytes)
        {
            edit_error_ = "Diese Zeile ist zu lang für die Tastatur (über 400 Zeichen).";
            feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.6f);
            return;
        }
        edit_error_.clear();
        edit_line_ = index;
        name_mode_ = kEditLineMode;
        name_error_.clear();
        name_ = line;
        keys_.style.max_length = static_cast<int>(kEditMaxLineBytes);
        keys_.set_layouts(german_layouts()); // the language may have changed
        keys_.set_layout(0);
        keys_.set_length(static_cast<int>(name_.size()));
        keys_.set_active(true);
        keys_.enter();
        dialog_ = kName;
    }

    // The keyboard was left with O: a line put in and never typed into goes again.
    void cancel_line_edit()
    {
        if (edit_new_line_ && edit_line_ >= 0 &&
            edit_line_ < static_cast<int>(edit_text_.lines.size()) && edit_text_.lines.size() > 1)
        {
            edit_text_.lines.erase(edit_text_.lines.begin() + edit_line_);
            edit_focus_ = std::min(edit_focus_, static_cast<int>(edit_text_.lines.size()) - 1);
            scroll_to_focus();
            update_marks();
        }
        edit_new_line_ = false;
    }

    void insert_line(int at, ui::Feedback &feedback)
    {
        if (edit_text_.lines.size() >= kEditMaxLines)
        {
            edit_error_ = "Zu viele Zeilen für den Editor (über 4000).";
            feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.6f);
            return;
        }
        at = std::clamp(at, 0, static_cast<int>(edit_text_.lines.size()));
        edit_text_.lines.insert(edit_text_.lines.begin() + at, std::string());
        edit_focus_ = at;
        scroll_to_focus();
        update_marks();
        edit_new_line_ = true;
        open_line_edit(at, feedback);
    }

    void open_line_menu(ui::Feedback &feedback)
    {
        std::vector<ui::MenuItem> items;
        items.push_back(item("Zeile davor einfügen", kLineBefore));
        items.push_back(item("Zeile danach einfügen", kLineAfter));
        items.push_back(item("Zeile löschen", kLineDelete, edit_text_.lines.size() <= 1));
        menu_.set_items(items);
        show_menu(feedback);
    }

    // O with unsaved changes: the focus is on "Weiter bearbeiten".
    void open_discard_menu(ui::Feedback &feedback)
    {
        ui::MenuItem sep;
        sep.separator = true;
        std::vector<ui::MenuItem> items;
        items.push_back(item("Änderungen verwerfen?", 0, true));
        items.push_back(sep);
        items.push_back(item("Weiter bearbeiten", kKeepEditing));
        items.push_back(item("Verwerfen", kDiscard, false, true));
        menu_.set_items(items);
        show_menu(feedback);
        menu_.set_focus(2);
    }

    void save_editor(ui::Feedback &feedback)
    {
        if (!dirty())
        {
            edit_error_ = "Es gibt nichts zu speichern.";
            feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.6f);
            return;
        }
        const std::string text = join_edit_text(edit_text_);
        if (text.size() > kEditMaxBytes)
        {
            edit_error_ = "Die Datei wäre größer als 64 KiB.";
            feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.6f);
            return;
        }
        edit_error_.clear();
        edit_saving_ = true;
        feedback.play(audio::Cue::select);
        source().files_write(edit_path_, text);
    }

    // ---------------------------------------------------------------- "Alle Größen messen"

    bool has_dirs() const
    {
        return std::any_of(entries_.begin(), entries_.end(),
                           [](const FsEntry &e) { return e.type == "dir"; });
    }

    bool measuring() const
    {
        return !measure_current_.empty() || !measure_queue_.empty();
    }

    void stop_measure()
    {
        measure_queue_.clear();
        measure_current_.clear();
    }

    // The folders that have no size yet, one after the other (the app counts each for at most 8
    // seconds); when all have one, all again.
    void start_measure()
    {
        std::vector<std::string> all;
        std::vector<std::string> todo;
        for (const FsEntry &e : entries_)
        {
            if (e.type != "dir")
                continue;
            const std::string full = path_of(e); // a hit below folders has its own path
            all.push_back(full);
            const auto it = sizes_.find(full);
            if (it == sizes_.end() || it->second.failed)
                todo.push_back(full);
        }
        stop_measure();
        measure_queue_ = todo.empty() ? all : todo;
        measure_total_ = static_cast<int>(measure_queue_.size());
        measure_done_ = 0;
    }

    void step_measure()
    {
        if (!measure_current_.empty())
        {
            const auto it = sizes_.find(measure_current_);
            if (it != sizes_.end() && it->second.seq > measure_seq_before_)
            {
                ++measure_done_;
                measure_current_.clear();
                if (measure_queue_.empty() && sort_ == 1)
                {
                    const FsEntry *was = focused_entry();
                    const std::string name = was != nullptr ? was->name : std::string();
                    sort_entries(); // by size: the folders now have one
                    key_.clear();   // and the rows (their tags are indexes) are built again at once
                    rebuild();
                    focus_entry_named(name); // the cursor stays on the entry it was on
                }
            }
        }
        if (measure_current_.empty() && !measure_queue_.empty())
        {
            measure_current_ = measure_queue_.front();
            measure_queue_.erase(measure_queue_.begin());
            const auto it = sizes_.find(measure_current_);
            measure_seq_before_ = it != sizes_.end() ? it->second.seq : 0;
            source().files_size(measure_current_);
        }
    }

    // ---------------------------------------------------------------- list

    static std::vector<std::string> split_lines(const std::string &text)
    {
        std::vector<std::string> out;
        std::size_t start = 0;
        while (start < text.size() && out.size() < 5000)
        {
            std::size_t end = text.find('\n', start);
            if (end == std::string::npos)
                end = text.size();
            std::string line = text.substr(start, end - start);
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            for (char &c : line)
                c = c == '\t' ? ' ' : c;
            out.push_back(std::move(line));
            start = end + 1;
        }
        return out;
    }

    // Folders first, then by the chosen order (size and date: the biggest and newest first), as the
    // web page.
    void sort_entries()
    {
        const bool hits = search_deep_shown();
        if (hits)
            entries_ = search_.hits;
        else
        {
            entries_.clear();
            for (const FsEntry &e : folder_.entries)
            {
                if (fs_name_matches(search_q_, e.name) ||
                    (!e.title.empty() && fs_name_matches(search_q_, e.title)))
                    entries_.push_back(e);
            }
        }
        const int order = sort_;
        // without regard to upper and lower case (ASCII), as the console orders a folder
        const auto name_before = [](const std::string &a, const std::string &b)
        {
            const std::size_t n = std::min(a.size(), b.size());
            for (std::size_t i = 0; i < n; ++i)
            {
                const unsigned char ca = static_cast<unsigned char>(a[i]);
                const unsigned char cb = static_cast<unsigned char>(b[i]);
                const unsigned char la =
                    ca >= 'A' && ca <= 'Z' ? static_cast<unsigned char>(ca + 32) : ca;
                const unsigned char lb =
                    cb >= 'A' && cb <= 'Z' ? static_cast<unsigned char>(cb + 32) : cb;
                if (la != lb)
                    return la < lb;
            }
            return a.size() < b.size();
        };
        // a folder counts with the size it was measured at, when it was ("Alle Größen messen")
        const auto size_of = [this](const FsEntry &e) -> std::uint64_t
        {
            if (e.type != "dir")
                return e.size;
            const auto it = sizes_.find(path_of(e));
            return it != sizes_.end() && !it->second.failed ? it->second.bytes : 0;
        };
        std::stable_sort(entries_.begin(), entries_.end(),
                         [order, hits, &size_of, &name_before](const FsEntry &a, const FsEntry &b)
                         {
                             const bool da = a.type == "dir" || a.type == "dirlink";
                             const bool db = b.type == "dir" || b.type == "dirlink";
                             if (da != db)
                                 return da;
                             if (order == 1 && size_of(a) != size_of(b))
                                 return size_of(a) > size_of(b);
                             if (order == 2 && a.mtime != b.mtime)
                                 return a.mtime > b.mtime;
                             // a folder comes in the console's own order (by name); hits come in
                             // the order of the walk and are put by name here (the bar said "nach
                             // Name")
                             return hits && a.name != b.name ? name_before(a.name, b.name) : false;
                         });
    }

    std::vector<ui::ListItem> items() const
    {
        std::vector<ui::ListItem> out;
        if (folder_.path.empty())
        {
            for (std::size_t i = 0; i < places_.size(); ++i)
            {
                const FsPlace &p = places_[i];
                ui::ListItem item;
                item.title = p.label;
                item.subtitle = p.path + (p.writable      ? ""
                                          : !p.fs.empty() ? " · nur lesbar"
                                                          : " · nur ansehen");
                if (p.free_bytes >= 0 && p.writable)
                    item.value = format_bytes(static_cast<std::uint64_t>(p.free_bytes)) + " frei";
                item.tag = kPlaceTag + static_cast<int>(i);
                out.push_back(item);
            }
            // the pinned folders after the drives, once the drives are read (20.12.2026)
            for (std::size_t i = 0; !out.empty() && i < bookmarks_.size(); ++i)
            {
                const FsBookmark &b = bookmarks_[i];
                ui::ListItem item;
                item.title = i18n::as_is(b.label);
                item.subtitle = b.path + " \xC2\xB7 Lesezeichen";
                item.tag = kBookmarkTag + static_cast<int>(i);
                out.push_back(item);
            }
            if (out.empty())
            {
                ui::ListItem n;
                n.title = "Wird gelesen …";
                n.disabled = true;
                n.tag = -1;
                out.push_back(n);
            }
            return out;
        }
        ui::ListItem up;
        up.title = "Übergeordneter Ordner";
        up.subtitle = folder_.parent.empty() ? "zurück zu den Orten" : folder_.parent;
        up.tag = kUpTag;
        out.push_back(up);
        if (!folder_.error.empty())
        {
            ui::ListItem n;
            n.title = folder_.error;
            n.disabled = true;
            n.tag = -1;
            out.push_back(n);
            return out;
        }
        for (std::size_t i = 0; i < entries_.size(); ++i)
        {
            const FsEntry &e = entries_[i];
            ui::ListItem item;
            const bool folder = e.type == "dir" || e.type == "dirlink";
            // the game of a folder or image named after a title ID next to the name: "PPSA01325"
            // alone says nothing
            item.title = i18n::as_is(e.title.empty() ? e.name : e.name + " \xC2\xB7 " + e.title);
            std::string sub = std::string(folder ? "Ordner · " : "") + play_date(e.mtime, tz_) +
                              ", " + play_clock(e.mtime, tz_) + " Uhr";
            if (e.type == "dirlink")
                sub += " · Verknüpfung zu einem Ordner";
            else if (e.type == "link")
                sub += " · Verknüpfung";
            else if (e.type == "other")
                sub += " · Gerät oder Sonderdatei";
            if (!e.full.empty())
                sub = "Ordner: " + fs_parent_of(e.full) + " \xC2\xB7 " + sub;
            item.subtitle = sub;
            const std::string full = path_of(e);
            auto s = sizes_.find(full);
            if (e.type == "file")
                item.value = format_bytes(e.size);
            else if (s != sizes_.end())
                item.value = s->second.failed
                                 ? "?"
                                 : format_bytes(s->second.bytes) + (s->second.partial ? "+" : "");
            // picked: the sign turns into a check (glyph_of), no badge
            if (picked_.count(key_of(e)) == 0 && !clip_paths_.empty() &&
                std::find(clip_paths_.begin(), clip_paths_.end(), full) != clip_paths_.end())
                item.badge = clip_move_ ? "AUSGESCHNITTEN" : "KOPIERT";
            item.tag = kEntryTag + static_cast<int>(i);
            out.push_back(item);
        }
        if (entries_.empty())
        {
            ui::ListItem n;
            n.title = search_q_.empty() ? "Der Ordner ist leer"
                      : !deep_on()      ? "Kein Eintrag in diesem Ordner passt zur Suche."
                      : search_deep_shown() && search_.state != "running" ? "Kein Treffer."
                                                                          : "Noch kein Treffer …";
            n.disabled = true;
            n.tag = -1;
            out.push_back(n);
        }
        if (folder_.truncated && !search_deep_shown())
        {
            ui::ListItem n;
            n.title = "Nur die ersten " + std::to_string(entries_.size()) + " von " +
                      std::to_string(folder_.total);
            n.disabled = true;
            n.tag = -1;
            out.push_back(n);
        }
        return out;
    }

    void rebuild()
    {
        std::vector<ui::ListItem> next = items();
        std::string key = folder_.path;
        for (const ui::ListItem &i : next)
            key += '\n' + i.title + '\t' + i.subtitle + '\t' + i.value + '\t' + i.badge;
        for (const std::string &name : picked_)
            key += "\n+" + name;
        if (key != key_)
        {
            key_ = std::move(key);
            // the places keep the focus on their row when a drive comes or goes above it
            const int keep =
                refocus_by(list_, next,
                           [](const ui::ListItem &i)
                           {
                               if (i.tag < kPlaceTag || i.tag >= kEntryTag)
                                   return std::string();
                               return i.title + '\t' + i.subtitle.substr(0, i.subtitle.find(" · "));
                           });
            list_.set_items(next);
            list_.set_focus(keep);
            focus_came_from();
        }
        refresh_info();
    }

    // The row of the entry with this name (after the order of the rows changed).
    void focus_entry_named(const std::string &name)
    {
        if (name.empty())
            return;
        const std::vector<ui::ListItem> &rows = list_.items();
        for (std::size_t i = 0; i < rows.size(); ++i)
        {
            const int tag = rows[i].tag;
            if (tag >= kEntryTag && tag - kEntryTag < static_cast<int>(entries_.size()) &&
                entries_[static_cast<std::size_t>(tag - kEntryTag)].name == name)
            {
                list_.set_focus(static_cast<int>(i));
                return;
            }
        }
    }

    // The row of the entry with this path (after rows came in or went above it).
    void focus_entry_at(const std::string &path)
    {
        const std::vector<ui::ListItem> &rows = list_.items();
        for (std::size_t i = 0; i < rows.size(); ++i)
        {
            const int tag = rows[i].tag;
            if (tag >= kEntryTag && tag - kEntryTag < static_cast<int>(entries_.size()) &&
                path_of(entries_[static_cast<std::size_t>(tag - kEntryTag)]) == path)
            {
                list_.set_focus(static_cast<int>(i), false);
                return;
            }
        }
    }

    // After going up: the row of the folder we came out of, once the parent's list is here.
    void focus_came_from()
    {
        if (came_from_.empty() || came_from_ == folder_.path)
            return;
        const std::vector<ui::ListItem> &rows = list_.items();
        for (std::size_t i = 0; i < rows.size(); ++i)
        {
            const int tag = rows[i].tag;
            std::string path;
            if (tag >= kEntryTag && tag - kEntryTag < static_cast<int>(entries_.size()))
                path = path_of(entries_[static_cast<std::size_t>(tag - kEntryTag)]);
            else if (tag >= kPlaceTag && tag < kBookmarkTag &&
                     tag - kPlaceTag < static_cast<int>(places_.size()))
                path = places_[static_cast<std::size_t>(tag - kPlaceTag)].path;
            else if (tag >= kBookmarkTag && tag < kEntryTag &&
                     tag - kBookmarkTag < static_cast<int>(bookmarks_.size()))
                path = bookmarks_[static_cast<std::size_t>(tag - kBookmarkTag)].path;
            if (!path.empty() && path == came_from_)
            {
                list_.set_focus(static_cast<int>(i));
                came_from_.clear();
                return;
            }
        }
        if (folder_.path.empty() ? !places_.empty() : !entries_.empty())
            came_from_.clear(); // the list is here and the folder is not in it
    }

    void refresh_info()
    {
        std::vector<ui::DetailItem> rows;
        if (const FsEntry *e = focused_entry())
        {
            const char *kind = e->type == "dir"       ? "Ordner"
                               : e->type == "dirlink" ? "Verknüpfung zu einem Ordner"
                               : e->type == "link"    ? "Verknüpfung"
                               : e->type == "other"   ? "Gerät oder Sonderdatei"
                                                      : "Datei";
            rows.push_back({"Art", kind});
            if (!e->title.empty())
                rows.push_back({"Spiel", i18n::as_is(e->title)});
            const std::string full = path_of(*e);
            if (!e->full.empty())
                rows.push_back({"Liegt in", fs_parent_of(e->full)});
            auto s = sizes_.find(full);
            if (e->type == "file")
                rows.push_back({"Größe", format_bytes(e->size)});
            else if (s != sizes_.end() && !s->second.failed)
                rows.push_back({"Größe", (s->second.partial ? "mindestens " : "") +
                                             format_bytes(s->second.bytes) + " · " +
                                             std::to_string(s->second.files) + " Dateien"});
            rows.push_back(
                {"Geändert", play_date(e->mtime, tz_) + ", " + play_clock(e->mtime, tz_) + " Uhr"});
            // on an NTFS stick a file is never changed or renamed, only deleted; a stick Windows
            // did not close is read-only (audit 23.11.2026)
            const bool ntfs = is_ntfs_path(full);
            rows.push_back(
                {"Ändern", !e->writable ? (ntfs || is_net_path(full) ? "nur lesbar" : "nur ansehen")
                           : ntfs && e->type == "file" ? "nur löschen"
                                                       : "erlaubt"});
        }
        else if (const FsBookmark *b = focused_bookmark())
        {
            rows.push_back({"Ordner", b->path});
            rows.back().middle = true;
            rows.push_back({"Art", "Lesezeichen"});
        }
        else if (const FsPlace *p = focused_place())
        {
            rows.push_back({"Ordner", p->path});
            rows.back().middle = true; // a path: its end tells it apart
            if (p->free_bytes >= 0)
                rows.push_back({"Frei", format_bytes(static_cast<std::uint64_t>(p->free_bytes))});
            rows.push_back({"Ändern", p->writable      ? "erlaubt"
                                      : !p->fs.empty() ? "nur lesbar"
                                                       : "nur ansehen"});
        }
        else if (!folder_.path.empty())
        {
            rows.push_back({"Einträge", std::to_string(folder_.entries.size())});
            // no free space in the system area: there it is that of this part of the console only,
            // for "/" itself a small, nearly full area (20.12.2026: a user read "804 KB" as "the
            // PS5 is full"); the SSD's room is at "Interne SSD (/data)"
            if (folder_.free_bytes >= 0 && !folder_.system)
                rows.push_back(
                    {"Frei", format_bytes(static_cast<std::uint64_t>(folder_.free_bytes))});
            rows.push_back({"Ändern", folder_.writable      ? "erlaubt"
                                      : !folder_.fs.empty() ? "nur lesbar"
                                                            : "nur ansehen"});
        }
        std::string key;
        for (const ui::DetailItem &r : rows)
            key += r.label + '\t' + r.value + '\n';
        if (key == info_key_)
            return;
        info_key_ = key;
        info_.set_items(rows);
    }

    static Glyph entry_glyph(const FsEntry &e)
    {
        if (e.type == "dir")
            return Glyph::folder;
        if (e.type == "dirlink" || e.type == "link")
            return Glyph::link;
        return Glyph::file;
    }

    Glyph glyph_of(const ui::ListItem &item) const
    {
        if (item.tag == kUpTag)
            return Glyph::up;
        if (item.tag >= kBookmarkTag && item.tag < kEntryTag)
            return Glyph::bookmark;
        if (item.tag >= kPlaceTag && item.tag < kEntryTag)
            return Glyph::drive;
        const int i = item.tag - kEntryTag;
        if (i >= 0 && i < static_cast<int>(entries_.size()))
        {
            const FsEntry &e = entries_[static_cast<std::size_t>(i)];
            if (picked_.count(key_of(e)) != 0)
                return Glyph::picked;
            return pick_mode_ && pickable(e) ? Glyph::unpicked : entry_glyph(e);
        }
        return Glyph::file;
    }

    Color ink_of(const ui::ListItem &item) const
    {
        const Glyph g = glyph_of(item);
        if (item.tag < 0)
            return {0.0f, 0.0f, 0.0f, 0.0f}; // "Wird gelesen", "leer": no sign
        if (g == Glyph::bookmark)
            return kWarning;
        return g == Glyph::file || g == Glyph::up ? kFileInk : kFolderInk;
    }

    static std::string base_or_root(const std::string &path)
    {
        const std::size_t cut = path.find_last_of('/');
        if (cut == std::string::npos || cut + 1 >= path.size())
            return path;
        return path.substr(cut + 1);
    }

    std::string card_subtitle(const FsEntry *e, const FsPlace *pl, const std::string &where) const
    {
        if (e != nullptr)
            return path_of(*e);
        if (pl != nullptr)
            return pl->path;
        if (const FsBookmark *b = focused_bookmark())
            return b->path;
        if (focused_tag() == kUpTag)
            return folder_.parent.empty() ? "zurück zu den Orten" : "hoch nach " + folder_.parent;
        return where;
    }

    // Where we are: the folders from the root, the last one bright; on the right how many and in
    // which order, and that L2 and R2 turn the pages.
    void draw_path_bar(ui::Canvas &canvas, ui::Painter &paint) const
    {
        gfx::DrawList &list = canvas.list;
        const ui::Fonts &fonts = canvas.fonts;
        const Rect bar{kLeftX, kFilesTop, kLeftW, kBarH};
        list.rounded_rect(bar, bar.h * 0.5f, Color::rgb(0x0b1430, 0.72f));
        list.bordered_rect(bar, bar.h * 0.5f, {0.0f, 0.0f, 0.0f, 0.0f}, 1.0f,
                           Color::rgb(0x3880ff, 0.28f));
        const float base = bar.y + bar.h * 0.5f + 7.0f;
        draw_glyph(list, folder_.path.empty() ? Glyph::drive : Glyph::folder, bar.x + 32.0f,
                   bar.y + bar.h * 0.5f, 24.0f, kFolderInk);

        // right: count · order, then the L2 R2 glyphs
        const char *order = sort_ == 1 ? "Größe" : sort_ == 2 ? "Datum" : "Name";
        const std::string right =
            folder_.path.empty() ? std::to_string(places_.size()) + " Orte"
            : !search_q_.empty() ? std::to_string(entries_.size()) + " Treffer · nach " + order
                                 : std::to_string(entries_.size()) + " Einträge · nach " + order;
        const ui::GlyphStyle glyphs = ui::GlyphStyle::dark();
        const float r2w = ui::button_width(ui::Button::r2, 30.0f);
        const float l2w = ui::button_width(ui::Button::l2, 30.0f);
        float rx = bar.x + bar.w - 22.0f;
        const float jump_w = fonts.regular.measure("Blättern", 18.0f);
        ui::text(list, fonts.regular, "Blättern", rx, base - 1.0f, 18.0f, kMuted,
                 gfx::Align::right);
        rx -= jump_w + 10.0f + r2w;
        ui::draw_button(list, fonts, glyphs, ui::Button::r2, rx, bar.y + bar.h * 0.5f, 30.0f);
        rx -= 6.0f + l2w;
        ui::draw_button(list, fonts, glyphs, ui::Button::l2, rx, bar.y + bar.h * 0.5f, 30.0f);
        rx -= 26.0f;
        ui::text(list, fonts.regular, right, rx, base - 1.0f, 18.0f, kMuted, gfx::Align::right);
        const float right_w = fonts.regular.measure(right, 18.0f);

        // left: the crumbs, dropped from the front with "…" when they do not fit
        std::vector<std::string> parts;
        if (folder_.path.empty())
            parts.push_back("Orte");
        else
        {
            parts.push_back("Orte");
            std::size_t from = 1;
            while (from < folder_.path.size())
            {
                const std::size_t to = folder_.path.find('/', from);
                const std::string part = folder_.path.substr(
                    from, to == std::string::npos ? std::string::npos : to - from);
                // a share stands beside the console's folders: "Orte > NAS"
                if (!part.empty() && !(from == 1 && is_net_path(folder_.path)))
                    parts.push_back(i18n::as_is(part));
                if (to == std::string::npos)
                    break;
                from = to + 1;
            }
        }
        const float left = bar.x + 58.0f;
        const float room = rx - right_w - 30.0f - left;
        const auto width_of = [&](std::size_t first)
        {
            float w = first > 0 ? fonts.regular.measure("…", 20.0f) + 30.0f : 0.0f;
            for (std::size_t i = first; i < parts.size(); ++i)
                w +=
                    fonts.semibold.measure(parts[i], 20.0f) + (i + 1 < parts.size() ? 30.0f : 0.0f);
            return w;
        };
        std::size_t first = 0;
        while (first + 1 < parts.size() && width_of(first) > room)
            ++first;
        float x = left;
        const auto chevron = [&](float at)
        {
            const float cy = bar.y + bar.h * 0.5f;
            list.line(at + 10.0f, cy - 6.0f, at + 16.0f, cy, 2.0f, kMuted);
            list.line(at + 16.0f, cy, at + 10.0f, cy + 6.0f, 2.0f, kMuted);
        };
        if (first > 0)
        {
            ui::text(list, fonts.regular, "…", x, base, 20.0f, kMuted);
            x += fonts.regular.measure("…", 20.0f);
            chevron(x);
            x += 30.0f;
        }
        for (std::size_t i = first; i < parts.size(); ++i)
        {
            const bool last = i + 1 == parts.size();
            const std::string shown =
                last ? ui::fit_label(paint, parts[i], 20.0f, std::max(room - (x - left), 40.0f))
                     : parts[i];
            ui::text(list, last ? fonts.semibold : fonts.regular, shown, x, base, 20.0f,
                     last ? kInk : kMuted);
            x += (last ? fonts.semibold : fonts.regular).measure(shown, 20.0f);
            if (!last)
            {
                chevron(x);
                x += 30.0f;
            }
        }
    }

    // A small framed note on the right card: a bold line and a quiet one.
    float note_card(ui::Canvas &canvas, ui::Painter &paint, const Rect &card, float y,
                    const std::string &title, const std::string &text, Color accent) const
    {
        gfx::DrawList &list = canvas.list;
        // up to four lines of the quiet text (a long note was cut after the first and lost its
        // point; the reason an NTFS stick is read-only says what to do at the PC, 23.11.2026)
        const float text_w = card.w - 60.0f - 48.0f;
        std::vector<std::string> lines = canvas.fonts.regular.font->wrap(text, 18.0f, text_w);
        // up to five lines, and never into the job's area at the bottom (only while it is shown):
        // what is cut ends in "…"; with no room for a line the title stays alone (audit 23.11.2026:
        // a French reason needs five, a stack of notes reached the job, and a note with no room
        // left vanished with its title)
        const bool job_shown = job_.active || (job_.finished_ago_s >= 0 &&
                                               job_.finished_ago_s < 60 && !job_.kind.empty());
        const float limit = job_shown ? kBottom - 214.0f : kBottom - 14.0f;
        if (limit - y < 56.0f)
            return y;
        const float room = limit - y - 68.0f;
        const std::size_t max_rows =
            room < 24.0f ? 0 : std::min<std::size_t>(5, static_cast<std::size_t>(room / 24.0f));
        if (lines.size() > max_rows)
        {
            lines.resize(max_rows);
            if (!lines.empty())
                lines.back() = ui::fit_body(paint, lines.back() + "\xE2\x80\xA6", 18.0f, text_w);
        }
        const float h =
            lines.empty() && !text.empty()
                ? 56.0f
                : 68.0f + 24.0f * static_cast<float>(std::max<std::size_t>(lines.size(), 1));
        const Rect box{card.x + 30.0f, y, card.w - 60.0f, h};
        list.rounded_rect(box, 16.0f, accent.with_alpha(0.12f));
        list.rounded_rect({box.x, box.y + 14.0f, 4.0f, box.h - 28.0f}, 2.0f, accent);
        ui::text(list, canvas.fonts.semibold, ui::fit_label(paint, title, 22.0f, box.w - 48.0f),
                 box.x + 24.0f, box.y + 38.0f, 22.0f, kInk);
        float ty = box.y + 70.0f;
        for (const std::string &line : lines)
        {
            ui::text(list, canvas.fonts.regular, line, box.x + 24.0f, ty, 18.0f, kMuted);
            ty += 24.0f;
        }
        return box.y + box.h + 14.0f;
    }

    // L2 / R2: a page of rows up or down; held, it goes on after a moment, like the D-pad.
    bool jump(const InputFrame &input, ui::Feedback &feedback)
    {
        const bool down = input.is_held(Action::jump_next);
        const bool up = input.is_held(Action::jump_prev);
        if (!down && !up)
        {
            jump_since_ = -1.0f;
            return false;
        }
        const bool fresh =
            input.is_pressed(Action::jump_next) || input.is_pressed(Action::jump_prev);
        if (fresh)
        {
            jump_since_ = clock_;
            jump_next_ = clock_ + 0.35f;
        }
        else if (jump_since_ < 0.0f || clock_ < jump_next_)
            return true;
        else
            jump_next_ = clock_ + 0.09f;
        const int count = static_cast<int>(list_.items().size());
        const int from = list_.focus();
        const int to =
            std::clamp(from + (down ? kJumpRows : -kJumpRows), 0, std::max(count - 1, 0));
        if (to == from)
        {
            if (fresh)
                feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.4f);
            return true;
        }
        list_.set_focus(to, false);
        feedback.play(audio::Cue::focus);
        refresh_info();
        return true;
    }

    float paragraph(ui::Canvas &canvas, const std::string &text, float x, float y, float width,
                    Color ink, int max_lines) const
    {
        int lines = 0;
        for (const std::string &line : canvas.fonts.regular.font->wrap(text, 21.0f, width))
        {
            if (++lines > max_lines)
                break;
            ui::text(canvas.list, canvas.fonts.regular, line, x, y, 21.0f, ink);
            y += 29.0f;
        }
        return y;
    }

    ui::Theme theme_;
    ui::ListView list_;
    ui::DetailList info_;
    ui::Menu menu_;
    DeleteAsk ask_;                         // asked before every delete
    std::vector<std::string> delete_paths_; // what that question is about
    std::uint64_t conflict_seq_ = 0;
    std::vector<std::string> conflict_names_;
    std::string conflict_dest_;
    bool conflict_ask_ = false;  // a question is waiting to be asked
    bool conflict_menu_ = false; // the menu on screen is that question
    std::string perm_path_;      // the entry the rights menu was opened for
    ui::Keyboard keys_;
    tween::Spring shown_;
    float clock_ = 0.0f;
    float jump_since_ = -1.0f; // L2 / R2 held since, -1 when neither
    float jump_next_ = 0.0f;
    std::string key_;
    std::string info_key_ = "\x01";
    bool entered_ = false;

    std::vector<FsPlace> places_;
    std::vector<FsBookmark> bookmarks_; // the pinned folders, shown after the places
    std::string bm_path_;               // the folder the open menu pins, lets go of or renames
    std::string bm_label_;              // its name now (the keyboard starts with it)
    bool ntfs_kraken_ = false; // NTFS sticks are with a Kraken Mount sent by hand (19.12.2026)
    FsList folder_;
    std::uint64_t list_seq_ = 0;
    std::string shown_path_ = "\x01";
    std::vector<FsEntry> entries_; // folder_.entries in the chosen order
    FsJob job_;
    std::map<std::string, FsSize> sizes_;
    int tz_ = 0;
    int sort_ = 0;                 // name, size, date
    std::set<std::string> picked_; // names in this folder (whole paths of search hits)
    bool pick_mode_ = false;       // the boxes are shown and X sets a check (user, 13.11.2026)

    // The search (user, 25.11.2026): the term filters the open folder; with "Auch Unterordner" the
    // console searches below it and its hits are the rows (entries_ with full paths).
    std::string search_q_;
    bool search_deep_ = false;
    FsSearch search_;
    std::uint64_t search_seq_ = 0;

    // "Alle Größen messen": the folders still to do, the one the app counts now
    std::vector<std::string> measure_queue_;
    std::string measure_current_;
    std::uint64_t measure_seq_before_ = 0;
    int measure_total_ = 0;
    int measure_done_ = 0;

    // The line editor
    std::string edit_path_;
    std::string
        view_path_; // the file the viewer asked for: a late answer for another one is let go
    EditText edit_text_;
    std::vector<std::string> edit_before_; // the lines as the file had them
    std::vector<bool> edit_marks_;         // changed or put in, by line
    int edit_changed_ = 0;
    int edit_focus_ = 0;
    int edit_top_ = 0;
    int edit_line_ = 0; // the line the keyboard works on
    bool edit_loading_ = false;
    bool edit_ready_ = false;
    bool edit_saving_ = false;
    bool edit_new_line_ = false; // the keyboard works on a line that was just put in
    bool edit_cr_ = false;       // that line had a CR at its end (mixed line endings)
    std::string edit_error_;
    std::uint64_t write_seq_ = 0;
    std::string saved_name_;
    float saved_t_ = -100.0f;

    UsbEject eject_;         // the last eject (GET /api/v1/storage/eject)
    std::string eject_path_; // the drive the open menu would eject
    std::string eject_note_; // how the last eject ended, shown for a while
    bool eject_note_ok_ = false;
    float eject_note_t_ = -100.0f;
    std::string gone_mount_; // a drive just ejected: its folders are left at the next update

    bool clip_move_ = false;
    int paste_wait_ = 0;       // after "Hier einfügen": 1 until its job is seen, 2 while it runs
    std::string paste_dest_;   // where it was pasted
    float paste_clock_ = 0.0f; // clock_ at the paste
    // how long a paste waits for its job: the console counts the tree inside the request (the
    // app's own limit there is 120 s)
    static constexpr float kPasteWait = 150.0f;
    float paste_deadline_ = 0.0f; // clock_ after which a paste without a job is given up
    int paste_base_ago_ = -1;     // finished_ago_s of the last job at the paste (-1: none)
    std::string clip_from_;
    std::vector<std::string> clip_paths_;
    std::string came_from_;            // the folder just left with O, until its row has the focus
    std::vector<std::string> history_; // the folders opened from, for O ("" = Orte)

    Dialog dialog_ = kNone;
    Dialog faded_ = kNone; // the last dialog shown: drawn while the overlay fades out
    FsEntry menu_entry_;
    std::vector<FsEntry>
        menu_targets_; // what the entry menu was opened for (copies: the rows may move under it)
    std::vector<std::string> menu_paths_; // ... and their paths as they were then
    std::string clip_root_; // the folder open when something was cut or copied (its drive may go)
    bool search_sent_ = false; // a search was asked of the console and has not answered yet
    int name_mode_ = kNewFolder;
    std::string name_;
    std::string name_error_;
    FsView view_;
    std::uint64_t view_seq_ = 0;
    std::vector<std::string> view_lines_;
    int view_top_ = 0;

    // "Neue Textdatei": the answer that opens the editor
    std::uint64_t made_seq_ = 0;
    bool made_wait_ = false;

    // "Pfad eingeben": 1 the typed folder is asked for, 2 the folder above it (a file?), 3 back
    // where it was typed (then the keyboard again)
    int path_step_ = 0;
    std::string typed_text_; // as typed, for the keyboard again
    std::string typed_path_; // made plain
    std::string path_from_;  // the folder open when it was typed ("" = Orte)
    std::string path_error_; // the console's words about the typed path

    // Stufe 3 (21.12.2026)
    std::string open_path_; // the file the last question of a payload, package or image was about
    std::uint64_t open_seq_ = 0;
    int open_ask_ = 0;           // a menu for the next input: kPlReplace, kPkgInfo or kArcOut
    bool pl_then_start_ = false; // the payload is added first, then started
    bool pkg_install_ = false;   // "Installieren" from the menu: goes ahead with the answer
    FsOpen pkg_;
    std::string img_from_; // the folder the image was opened from

    // Stufe 4 (21.12.2026)
    std::string arc_path_; // the archive looked at or to be unpacked
    std::string arc_dest_; // "" until the console has named one
    FsArchive arc_;
    std::uint64_t arc_seq_ = 0;
    bool arc_wait_ = false; // asked for the room of another target
    bool arc_view_ = false; // the viewer shows what an archive holds
    bool arc_del_ = false;  // "Archiv danach löschen"
    int arc_names_ = 0;     // taken names: ask, keep both, skip, replace

    // Network shares (21.12.2026)
    NetForm net_;
    int net_focus_ = kNetServer; // the row the window opens on
    std::size_t net_from_ = 0;   // the first share shown
    std::uint64_t net_seq_ = 0;
    std::size_t net_asked_ = 0; // std::hash of the request the window waits for
    std::string net_path_;      // the place its menu was opened for
    std::string net_remove_;    // ... and the connection the question is about
    std::string net_open_;      // saved: opened with the next input

    // Stufe 2 (20.12.2026)
    MenuMode menu_mode_ = kMenuPlain;
    FsResults res_;
    std::uint64_t res_seq_ = 0;
    bool res_wait_ = false; // "Ergebnisse" asked the console and has no answer yet
    HistoryEntry res_pick_; // the job shown whole
    FsLargest lg_;
    std::uint64_t lg_seq_ = 0;
    bool lg_wait_ = false; // the state was asked for: when it is "idle", the page starts a walk
    bool lg_dirs_ = false; // the folders, not the files
    bool lg_rows_dirs_ = false;
    std::vector<std::string> lg_row_paths_; // what the menu's rows stand for
    std::vector<std::string> area_paths_;   // ... and the rows of "Wo suchen?"
    std::string lg_focus_state_;            // the state the focus was put for
    int lg_focus_index_ = 0;
    bool lg_focus_dirs_ = false;
    FsHandoff qr_;
    QrCode qr_code_;
    std::uint64_t qr_seq_ = 0;
    bool qr_wait_ = false;
    bool qr_one_dir_ = false;
    std::string qr_folder_;
    std::vector<std::string> qr_names_;

    // The picture (kPicture)
    std::string picture_path_;
    FsPicture picture_info_;
    std::uint64_t picture_seq_ = 0;
    int picture_quarters_ = 0;
    float picture_zoom_ = 1.0f; // 1 = fitted
    float picture_x_ = 0.0f;    // moved from the middle, in pixels of the screen
    float picture_y_ = 0.0f;
    float picture_stick_x_ = 0.0f;
    float picture_stick_y_ = 0.0f;
    tween::Spring zoom_shown_;
    tween::Spring pan_x_shown_;
    tween::Spring pan_y_shown_;
};

} // namespace

std::unique_ptr<Page> make_files_page()
{
    return std::make_unique<FilesPage>();
}

} // namespace hui::ps5cc
