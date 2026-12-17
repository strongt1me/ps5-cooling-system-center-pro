// ps5cc - The pages after cooling, games and jobs: settings, packages, payloads, logs, storage.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Each page owns its components and its own overlay (a confirmation); the screen
// (src/concepts/ps5cc.cpp) owns the header, the tab bar, the hint row and the menu.

#pragma once

#include "core/input.hpp"
#include "ps5cc/data.hpp"
#include "ps5cc/delete_ask.hpp"
#include "ps5cc/look.hpp"
#include "ui/components.hpp"
#include "ui/glyphs.hpp"

#include <algorithm>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

namespace hui::ps5cc
{

class Page
{
  public:
    virtual ~Page() = default;
    virtual void init(const ui::Theme &theme) = 0;
    // New data from the source (every second or so): rebuild only what changed.
    virtual void absorb(const Snapshot &data) = 0;
    // The page was switched to.
    virtual void enter()
    {
    }
    // The file manager: a folder to show when the page is switched to ("Pfad öffnen" of a game).
    virtual void show_folder(const std::string &path, ui::Feedback &feedback)
    {
        (void)path;
        (void)feedback;
    }
    // True while the page shows an overlay of its own: it then gets the input first and the frame
    // its glass.
    virtual bool modal() const
    {
        return false;
    }
    virtual void handle(const InputFrame &input, ui::Feedback &feedback) = 0;
    virtual void update(float dt) = 0;
    virtual void draw(ui::Canvas &canvas) const = 0;
    virtual void draw_overlay(ui::Canvas &canvas) const
    {
        (void)canvas;
    }
    // The page's own hints for the hint row (at most four: the screen has room for six in all); the
    // screen adds L1/R1 before and Options after.
    virtual int hints(ui::Hint *out) const = 0;
};

// The sub-tabs of a page (L2/R2): one look for every page, in the row above the content.
inline void style_subtabs(ui::TabBar &tabs, const ui::Theme &theme, int count)
{
    tabs.style.theme = theme;
    tabs.style.kind = ui::TabKind::segmented;
    tabs.style.width = ui::TabWidth::fill;
    tabs.style.text_size = 22.0f;
    tabs.style.height = 52.0f;
    tabs.set_bounds({kLeftX + 56.0f, kTabY, 280.0f * static_cast<float>(count), kTabH});
}

// The L2 and R2 glyphs beside the sub-tabs.
inline void draw_subtab_glyphs(ui::Canvas &canvas, const ui::TabBar &tabs)
{
    const gfx::Rect &r = tabs.bounds();
    const ui::GlyphStyle glyphs = ui::GlyphStyle::dark();
    const float cy = r.y + r.h * 0.5f;
    ui::draw_button(canvas.list, canvas.fonts, glyphs, ui::Button::l2,
                    r.x - 14.0f - ui::button_width(ui::Button::l2, 38.0f), cy, 38.0f);
    // R2 follows the last tab, not the bounds: a bar sized by its labels (TabWidth::fit) ends
    // before them
    float right = r.x + r.w;
    if (!tabs.tabs().empty())
    {
        const gfx::Rect last =
            tabs.tab_rect(canvas.fonts, static_cast<int>(tabs.tabs().size()) - 1);
        right = std::min(right, last.x + last.w);
    }
    ui::draw_button(canvas.list, canvas.fonts, glyphs, ui::Button::r2, right + 14.0f, cy, 38.0f);
}

// Where the focus goes when a list is refilled: on the same row (same tag and title) if it is still
// there, so rows inserted or removed above it cannot slide another action under X; otherwise the
// same place, clamped.
inline int refocus(const ui::ListView &list, const std::vector<ui::ListItem> &next)
{
    const int keep = list.focus();
    const std::vector<ui::ListItem> &old = list.items();
    if (keep >= 0 && keep < static_cast<int>(old.size()))
    {
        const ui::ListItem &was = old[static_cast<std::size_t>(keep)];
        for (std::size_t i = 0; i < next.size(); ++i)
            if (next[i].tag == was.tag && next[i].title == was.title)
                return static_cast<int>(i);
    }
    return std::clamp(keep, 0, std::max(static_cast<int>(next.size()) - 1, 0));
}

// As refocus, for lists whose tags are indexes into their source and so shift when a row above goes
// or comes (a payload that ended, a queue entry that is done): `id` names a row by what it shows,
// "" for a row that is nobody's (a section title, a note). Of several rows with the same name the
// one nearest to the old place; without one the same place, clamped (audit of 01.12.2026).
template <typename Id>
int refocus_by(const ui::ListView &list, const std::vector<ui::ListItem> &next, Id id)
{
    const int keep = list.focus();
    const std::vector<ui::ListItem> &old = list.items();
    int best = -1;
    if (keep >= 0 && keep < static_cast<int>(old.size()))
    {
        const std::string was = id(old[static_cast<std::size_t>(keep)]);
        if (!was.empty())
            for (std::size_t i = 0; i < next.size(); ++i)
                if (id(next[i]) == was &&
                    (best < 0 || std::abs(static_cast<int>(i) - keep) < std::abs(best - keep)))
                    best = static_cast<int>(i);
    }
    return best >= 0 ? best : std::clamp(keep, 0, std::max(static_cast<int>(next.size()) - 1, 0));
}

// A footer text in one line, or in two when one is not enough (the second one fitted): `y` is where
// the single line stands, two lines sit around it - the first 10 px above, the second a step below
// that (audit 01.12.2026).
inline void footer_lines(ui::Canvas &canvas, const ui::Painter &paint, const std::string &text,
                         float x, float y, float width, float size, gfx::Color ink)
{
    const std::vector<std::string> rows = canvas.fonts.semibold.font->wrap(text, size, width);
    if (rows.size() <= 1)
    {
        ui::text(canvas.list, canvas.fonts.semibold, rows.empty() ? std::string() : rows[0], x, y,
                 size, ink);
        return;
    }
    std::string rest;
    for (std::size_t i = 1; i < rows.size(); ++i)
        rest += (rest.empty() ? "" : " ") + rows[i];
    const float step = size + 8.0f;
    ui::text(canvas.list, canvas.fonts.semibold, rows[0], x, y - 10.0f, size, ink);
    ui::text(canvas.list, canvas.fonts.semibold, ui::fit_label(paint, rest, size, width), x,
             y - 10.0f + step, size, ink);
}

// The on-screen keyboard's pages: letters, the letters of the language (ä ö ü ß, accents, å,
// Cyrillic), symbols (files_page.cpp). Set again each time a keyboard opens: the language comes
// with the dictionary, after the pages were built.
std::vector<ui::KeyboardLayout> german_layouts();
// The language the keyboard is for ("de", "en", "fr" …); set when the dictionary changes.
void set_keyboard_language(const std::string &lang);

std::unique_ptr<Page> make_settings_page();
std::unique_ptr<Page> make_payloads_page();
std::unique_ptr<Page> make_packages_page();
std::unique_ptr<Page> make_kraken_page();
std::unique_ptr<Page> make_emulators_page();
// Kühlung -> Lüfterkurve (16.11.2026): the curve of the automatic mode as a picture, and the
// recording of the regulation.
std::unique_ptr<Page> make_fancurve_page();
// Kühlung -> Verlauf (08.12.2026): the long-term history of the last 24 hours and its peaks.
std::unique_ptr<Page> make_history_page();
std::unique_ptr<Page> make_disc_page();
std::unique_ptr<Page> make_storage_page();
// System (Phase 7): Konsole, Speicher (the storage page inside it), Kühlleistung, Zusatzabfragen,
// Experte.
std::unique_ptr<Page> make_system_page();
std::unique_ptr<Page> make_playtime_page();
std::unique_ptr<Page> make_saves_page();
std::unique_ptr<Page> make_backups_page();
std::unique_ptr<Page> make_files_page();
std::unique_ptr<Page> make_logs_page();
std::unique_ptr<Page> make_profile_page();

} // namespace hui::ps5cc
