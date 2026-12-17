// ps5cc - The KrakenMount page (Spiele → KrakenMount): the games of Kraken Mount.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later
//
// As the web app's tab of the same name: Kraken Mount (quer3q) is a program of its own that the app
// carries, starts and stops (src/kraken.c); it registers (F)PKG games and game folders on the home
// screen without installing them. The list is its own list. Square opens what one game allows
// (build it again, delete it after a question that names it), triangle the rest (start, stop,
// search, build all, a newer release from GitHub, its log). Starting and stopping fire at once,
// nothing is asked twice; only deleting asks first (user, 06.11.2026).
//
// PS4Mount left the app on 13.12.2026: Kraken Mount plays PS4 games itself. The games an old
// PS4Mount still registered head the list ("Alte PS4Mount-Spiele", as the web page's card) with a
// row that hands them all over to Kraken Mount; the triangle menu has the same entry. Nothing is
// deleted, so it starts at once without a question.

#include "core/tween.hpp"
#include "gfx/font.hpp"
#include "ps5cc/covers.hpp"
#include "ps5cc/look.hpp"
#include "ps5cc/pages.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

namespace hui::ps5cc
{

namespace
{

using gfx::Color;
using gfx::Rect;

const Rect kPanel{200.0f, 92.0f, 1520.0f, 864.0f};

enum MenuTag
{
    // the game's (square)
    kGameRebuild = 1,
    kGameDelete,
    kGamePlaygo,
    // the page's (triangle)
    kPageSwitch = 20,
    kPageScan,
    kPageRebuildAll,
    kPageFetch,
    kPageLog,
    kPageWeb,
    kPageHandover,
};

// The rows of the old PS4Mount games carry tags of their own, far above any index into the games
// of Kraken Mount.
constexpr int kTagTitle = 1 << 20;  // + the index into Ps4Handover::titles
constexpr int kTagResult = 2 << 20; // + the index into Ps4Handover::results
constexpr int kTagButton = 3 << 20; // "An Kraken Mount übergeben"

// One text, as the web page's dictionaries have it (they look a text up whole).
constexpr const char *kHandoverIntro =
    "PS4Mount ist nicht mehr Teil der App. Kraken Mount spielt PS4-Spiele jetzt selbst. Diese "
    "Spiele hat noch PS4Mount angemeldet; nach einem Neustart der Konsole starten ihre Kacheln "
    "nicht mehr.";

struct StateText
{
    const char *text;
    const char *badge;
    Color color;
};

StateText state_of(const KrakenGame &g)
{
    if (g.running)
        return {"Läuft", "LÄUFT", kGood};
    if (g.status == "ready")
        return {"Bereit", "BEREIT", kGood};
    if (g.status == "pending")
        return {"Wartet", "WARTET", kWarning};
    if (g.status == "checking")
        return {"Wird geprüft", "PRÜFT", kWarning};
    if (g.status == "building")
        return {"Wird aufgebaut", "BAUT", kWarning};
    if (g.status == "error")
        return {"Fehlgeschlagen", "FEHLER", kCritical};
    if (g.status == "duplicate")
        return {"Liegt schon an anderer Stelle", "DOPPELT", kMuted};
    return {"", "", kMuted};
}

std::string kind_of(const KrakenGame &g)
{
    if (g.kind == "pkg")
        return "FPKG-Datei";
    if (g.kind == "ps4pkg") // Kraken Mount 0.5.0: a PS4 game package it registers
        return "PS4-PKG";
    if (!g.image.empty())
    {
        // Kraken Mount 0.4.2: "Abbild (exfat)"; a pattern "Abbild ({0})" in the dictionaries
        const std::size_t dot = g.image.find_last_of("./");
        std::string ext =
            dot != std::string::npos && g.image[dot] == '.' ? g.image.substr(dot + 1) : "?";
        for (char &c : ext)
            if (c >= 'A' && c <= 'Z')
                c = static_cast<char>(c - 'A' + 'a');
        return "Abbild (" + ext + ")";
    }
    if (g.packing == "zstd")
        return "Spielordner (zstd)";
    if (g.packing == "lz4")
        return "Spielordner (LZ4)";
    return "Spielordner";
}

// "1 Update" / "{0} Updates" and "{0} DLC", each a part of its own for the translator.
std::string handover_contents(const Ps4HandoverTitle &t, const std::string &first)
{
    std::string out = first;
    const auto add = [&](const std::string &part) { out += (out.empty() ? "" : " · ") + part; };
    if (t.updates == 1)
        add("1 Update");
    else if (t.updates > 1)
        add(std::to_string(t.updates) + " Updates");
    else if (t.patch) // an app that does not count them yet
        add("1 Update");
    if (t.dlc > 0)
        add(std::to_string(t.dlc) + " DLC");
    return out;
}

std::string json_text(const std::string &s)
{
    std::string out = "\"";
    for (const char c : s)
    {
        if (c == '"' || c == '\\')
        {
            out += '\\';
            out += c;
        }
        else if (c == '\n')
            out += "\\n";
        else if (static_cast<unsigned char>(c) >= 0x20)
            out += c;
    }
    return out + "\"";
}

class KrakenPage final : public Page
{
  public:
    void init(const ui::Theme &theme) override
    {
        theme_ = theme;
        list_.style.theme = theme;
        list_.style.panel = true;
        list_.style.row_height = 84.0f;
        list_.style.title_size = 24.0f;
        list_.style.subtitle_size = 18.0f;
        list_.style.value_size = 20.0f;
        list_.style.highlight.kind = ui::HighlightKind::bar;
        list_.style.badge_column = true;
        list_.style.value_width = 130.0f; // the badges line up
        list_.style.leading_width = 80.0f;
        list_.leading =
            [this](ui::Canvas &canvas, const Rect &row, const ui::ListItem &item, int, float)
        {
            const float side = std::min(60.0f, row.h - 20.0f);
            const Rect box{row.x + 16.0f, row.y + (row.h - side) * 0.5f, side, side};
            if (const KrakenGame *g = game_of(item))
                draw_icon(canvas, box, kraken_key(g->title_id), false);
            else if (const Ps4HandoverTitle *t = title_of(item))
                draw_icon(canvas, box, t->title_id, true); // the library's picture of the game
            else if (const Ps4HandoverResult *r = result_of(item))
                draw_lamp(canvas, box, r->ok ? kGood : kCritical);
            else if (item.tag == kTagButton)
                draw_arrow(canvas, box, !item.disabled);
        };
        list_.set_bounds({kLeftX, kTop + 10.0f, kLeftW, kBottom - kTop - 10.0f});

        info_.style.theme = theme;
        info_.style.panel = false;
        info_.style.label_size = 20.0f;
        info_.style.value_size = 21.0f;
        info_.style.row_height = 40.0f;
        info_.style.max_lines = 1;
        info_.set_bounds({kRightX + 30.0f, kTop + 170.0f, kRightW - 60.0f,
                          424.0f}); // nine rows of 46.5 px: with a conflict and a hint all fit

        menu_.style.theme = solid_theme(theme);
        menu_.style.width = 600.0f;
        menu_.style.scrim = 0.35f;
        menu_.set_bounds({kMargin, 40.0f, 1824.0f - kMargin, 920.0f});
        ask_.init(theme);
    }

    void absorb(const Snapshot &data) override
    {
        state_ = data.kraken;
        handover_ = data.ps4handover;
        // The names of the old games are kept: a handed-over game leaves `titles` at once, and its
        // result row would read only the title id until Kraken Mount lists it (review 13.12.2026).
        for (const Ps4HandoverTitle &t : handover_.titles)
            if (!t.name.empty())
                names_[t.title_id] = t.name;
        if (handover_.job_running)
            posting_ = 0.0f; // the job's own state holds the button from here
        rebuild();
    }

    void enter() override
    {
        list_.enter();
        touched_ = false;
    }

    bool modal() const override
    {
        return menu_.is_open() || ask_.is_open() || log_open_;
    }

    void handle(const InputFrame &input, ui::Feedback &feedback) override
    {
        if (ask_.is_open())
        {
            // only "Löschen" ("Übergeben" for the hand-over) in the question does anything
            if (ask_.handle(input, feedback))
            {
                if (ask_handover_)
                {
                    // The state changed while the question was open (a job began, a game left):
                    // nothing is sent, and the press says so.
                    if (!post_handover())
                        feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.6f);
                }
                else
                    source().kraken_post("{\"action\":\"delete\",\"id\":" + json_text(menu_id_) +
                                         ",\"path\":" + json_text(menu_path_) + "}");
            }
            return;
        }
        if (menu_.is_open())
        {
            if (menu_.handle(input, feedback) == ui::Event::activated)
                run(menu_.items()[static_cast<std::size_t>(menu_.focus())].tag, feedback);
            return;
        }
        if (log_open_)
        {
            if (input.is_pressed(Action::back))
            {
                feedback.play(audio::Cue::back);
                log_open_ = false;
            }
            return;
        }
        const int before = list_.focus();
        const ui::Event event = list_.handle(input, feedback);
        if (list_.focus() != before)
        {
            touched_ = true;
            remember_focus();
            refresh_info();
        }
        // "An Kraken Mount übergeben": asks first, as the console unregisters the old tiles and
        // PS4Mount's hold folders go (14.12.2026; a disabled row refuses in the list)
        const ui::ListItem *row = focused_row();
        if (row != nullptr && row->tag == kTagButton)
        {
            if (event == ui::Event::activated)
                ask_handover(feedback);
            else if (input.is_pressed(Action::west))
                feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.6f);
            else if (input.is_pressed(Action::north))
                open_page_menu(feedback);
            return;
        }
        const KrakenGame *g = focused();
        if (event == ui::Event::activated || input.is_pressed(Action::west))
        {
            if (g == nullptr)
            {
                if (event == ui::Event::activated)
                    open_page_menu(feedback);
                else
                    feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.6f);
                return;
            }
            open_game_menu(*g, feedback);
            return;
        }
        if (input.is_pressed(Action::north))
            open_page_menu(feedback);
    }

    void update(float dt) override
    {
        list_.update(dt);
        info_.update(dt);
        menu_.update(dt);
        ask_.update(dt);
        shown_.target = log_open_ ? 1.0f : 0.0f;
        shown_.update(dt, 14.0f);
        if (posting_ > 0.0f)
        {
            posting_ = std::max(0.0f, posting_ - dt);
            if (posting_ == 0.0f)
                rebuild(); // no job came (the app refused): the row unlocks again
        }
        if (const KrakenGame *g = focused())
            covers().prefer(kraken_key(g->title_id));
        else if (const Ps4HandoverTitle *t = focused_title())
            covers().prefer(t->title_id);
    }

    void draw(ui::Canvas &canvas) const override
    {
        list_.draw(canvas);
        gfx::DrawList &list = canvas.list;
        const ui::Fonts &fonts = canvas.fonts;
        const Rect card{kRightX, kTop + 10.0f, kRightW, kBottom - kTop - 10.0f};
        ui::Painter paint(list, fonts, theme_);
        paint.panel(card);

        const KrakenGame *g = focused();
        const Ps4HandoverTitle *old = focused_title();
        const Ps4HandoverResult *result = focused_result();
        const ui::ListItem *row = focused_row();
        const bool button = row != nullptr && row->tag == kTagButton;
        float title_w = card.w - 60.0f;
        const Rect icon{card.x + card.w - 30.0f - 96.0f, card.y + 30.0f, 96.0f, 96.0f};
        if (g != nullptr)
            draw_icon(canvas, icon, kraken_key(g->title_id), false);
        else if (old != nullptr)
            draw_icon(canvas, icon, old->title_id, true);
        if (g != nullptr || old != nullptr)
            title_w -= 116.0f;
        std::string title = "KrakenMount";
        if (g != nullptr)
            title = g->name.empty() ? g->title_id : g->name;
        else if (old != nullptr)
            title = old->name.empty() ? old->title_id : old->name;
        else if (result != nullptr)
            title = name_of(result->title_id);
        else if (button)
            title = "Alte PS4Mount-Spiele";
        float y = card.y + 66.0f;
        int lines = 0;
        for (const std::string &line : fonts.display.font->wrap(title, 32.0f, title_w))
        {
            if (++lines > 2)
                break;
            ui::text(list, fonts.display, line, card.x + 30.0f, y, 32.0f, kInk);
            y += 42.0f;
        }
        if (old != nullptr)
            draw_old_game(canvas, card, *old);
        else if (result != nullptr)
            draw_result(canvas, card, *result);
        else if (button)
            draw_handover(canvas, card);
        else if (g != nullptr)
        {
            const StateText st = state_of(*g);
            ui::text(list, fonts.semibold, st.text, card.x + 30.0f, card.y + 140.0f, 22.0f,
                     st.color);
            info_.draw(canvas);
            float below = card.y + (g->conflict_with.empty() ? 590.0f : 550.0f);
            // a title an old PS4Mount registration holds too: the hand-over at the top of the list
            // ends that
            if (g->conflict_with == "PS4Mount (alt)")
                below = paragraph(canvas,
                                  "Dieses Spiel hat noch PS4Mount angemeldet. Übergib es oben "
                                  "unter „Alte PS4Mount-Spiele“ an Kraken Mount.",
                                  card.x + 30.0f, below + 10.0f, card.w - 60.0f, kWarning, 5);
            else if (!g->conflict_with.empty())
                below = paragraph(canvas,
                                  "Achtung! Lege Spiele für Kraken Mount nur in den Ordner "
                                  "Kraken-Games (auf dem internen Speicher /data/Kraken-Games, auf "
                                  "einem USB- oder M.2-Laufwerk der Ordner Kraken-Games im "
                                  "Hauptordner), dort sucht ShadowMountPlus nicht!",
                                  card.x + 30.0f, below + 10.0f, card.w - 60.0f, kWarning, 5);
            // With the warning there is no room left for the error text; the state above names it
            // and the log has it.
            if (!g->error.empty() && g->conflict_with.empty())
                paragraph(canvas, g->error, card.x + 30.0f, below + 10.0f, card.w - 60.0f, kWarning,
                          3);
            // homebrew and etaHEN/games while ShadowMountPlus does not run (28.11.2026): where the
            // warning or the error would stand
            else if (g->conflict_with.empty())
                smp_note(canvas, card.x + 30.0f, below + 10.0f, card.w - 60.0f, 3);
        }
        else
        {
            paragraph(canvas,
                      "Spielt Spiele ohne Installation, mit dem Programm Kraken Mount von "
                      "quer3q: Debug-FPKG und PS4-Pakete (.pkg), Spielordner und Abbilder "
                      "(.exfat, .ffpkg, .ffpfs, .ffpfsc). Lege sie in den Ordner Kraken-Games; "
                      "Kraken Mount meldet sie an.",
                      card.x + 30.0f, card.y + 130.0f, card.w - 60.0f, kMuted, 5);
            paragraph(canvas, roots_text(), card.x + 30.0f, card.y + 300.0f, card.w - 60.0f, kInk,
                      5);
            const float after = paragraph(
                canvas,
                "Nach einem Neustart der Konsole muss Kraken Mount laufen, damit die Spiele "
                "sichtbar bleiben. Die Ordner homebrew und etaHEN/games gibt ihm die App nur, "
                "solange ShadowMountPlus nicht läuft.",
                card.x + 30.0f, card.y + 470.0f, card.w - 60.0f, kWarning, 4);
            smp_note(canvas, card.x + 30.0f, after + 10.0f, card.w - 60.0f, 3);
        }
        const float line_y = kBottom - 96.0f;
        list.line(card.x + 30.0f, line_y, card.x + card.w - 30.0f, line_y, 1.0f,
                  Color::rgb(0x3880ff, 0.18f));
        footer_lines(canvas, paint, status_line(), card.x + 30.0f, line_y + 40.0f, card.w - 60.0f,
                     21.0f, state_.running ? kMuted : kWarning);
    }

    void draw_overlay(ui::Canvas &canvas) const override
    {
        menu_.draw(canvas);
        ask_.draw(canvas);
        const float amount = shown_.value;
        if (amount <= 0.01f)
            return;
        gfx::DrawList &list = canvas.list;
        const ui::Fonts &fonts = canvas.fonts;
        list.rounded_rect({0.0f, 0.0f, 1920.0f, 1080.0f}, 0.0f, kNavy.with_alpha(0.78f * amount));
        list.push_opacity(amount);
        const float rise = 24.0f * (1.0f - amount);
        const Rect panel{kPanel.x, kPanel.y + rise, kPanel.w, kPanel.h};
        ui::Painter paint(list, fonts, theme_);
        solid_floor(list, panel, theme_.radius_card);
        solid_floor(list, panel, theme_.radius_card);
        paint.panel(panel);
        ui::text(list, fonts.display, "Protokoll von Kraken Mount", panel.x + 40.0f,
                 panel.y + 66.0f, 36.0f, kInk);
        draw_log(canvas, {panel.x + 40.0f, panel.y + 110.0f, panel.w - 80.0f, panel.h - 200.0f});
        ui::HintLayout layout;
        layout.size = 34.0f;
        layout.text_size = 21.0f;
        layout.cy = panel.y + panel.h - 42.0f;
        const ui::Hint hints[] = {{ui::Button::circle, "Schließen"}};
        ui::draw_hints(list, fonts, ui::GlyphStyle::dark(), hints, 1, panel.x + 40.0f, false,
                       layout);
        list.pop_opacity();
    }

    int hints(ui::Hint *out) const override
    {
        int n = 0;
        if (focused() != nullptr)
            out[n++] = {ui::Button::square, "Aktionen"};
        const ui::ListItem *row = focused_row();
        if (row != nullptr && row->tag == kTagButton && !row->disabled)
            out[n++] = {ui::Button::cross, "An Kraken Mount übergeben"};
        out[n++] = {ui::Button::triangle, "Mehr"};
        return n;
    }

  private:
    const KrakenGame *game_of(const ui::ListItem &item) const
    {
        if (item.header || item.tag < 0 || item.tag >= kTagTitle ||
            item.tag >= static_cast<int>(state_.games.size()))
            return nullptr;
        return &state_.games[static_cast<std::size_t>(item.tag)];
    }

    const Ps4HandoverTitle *title_of(const ui::ListItem &item) const
    {
        const int i = item.tag - kTagTitle;
        if (item.header || i < 0 || item.tag >= kTagResult ||
            i >= static_cast<int>(handover_.titles.size()))
            return nullptr;
        return &handover_.titles[static_cast<std::size_t>(i)];
    }

    const Ps4HandoverResult *result_of(const ui::ListItem &item) const
    {
        const int i = item.tag - kTagResult;
        if (item.header || i < 0 || item.tag >= kTagButton ||
            i >= static_cast<int>(handover_.results.size()))
            return nullptr;
        return &handover_.results[static_cast<std::size_t>(i)];
    }

    const ui::ListItem *focused_row() const
    {
        const int i = list_.focus();
        if (i < 0 || i >= static_cast<int>(list_.items().size()))
            return nullptr;
        return &list_.items()[static_cast<std::size_t>(i)];
    }

    const KrakenGame *focused() const
    {
        const ui::ListItem *row = focused_row();
        return row != nullptr ? game_of(*row) : nullptr;
    }

    const Ps4HandoverTitle *focused_title() const
    {
        const ui::ListItem *row = focused_row();
        return row != nullptr ? title_of(*row) : nullptr;
    }

    const Ps4HandoverResult *focused_result() const
    {
        const ui::ListItem *row = focused_row();
        return row != nullptr ? result_of(*row) : nullptr;
    }

    // What became of a game; an app that says nothing gets the web page's words.
    static std::string result_text(const Ps4HandoverResult &r)
    {
        if (!r.message.empty())
            return r.message;
        return r.ok ? "übergeben" : "fehlgeschlagen";
    }

    // A handed-over game by its title id: Kraken Mount lists it now, or it is still an old one.
    std::string name_of(const std::string &title_id) const
    {
        for (const KrakenGame &g : state_.games)
            if (g.title_id == title_id && !g.name.empty())
                return g.name;
        for (const Ps4HandoverTitle &t : handover_.titles)
            if (t.title_id == title_id && !t.name.empty())
                return t.name;
        const auto kept = names_.find(title_id);
        return kept != names_.end() ? kept->second : title_id;
    }

    // How many of the old games can go now: their package is there and they do not run.
    int ready_count() const
    {
        int n = 0;
        for (const Ps4HandoverTitle &t : handover_.titles)
            n += t.ready && !t.running && t.why.empty() ? 1 : 0; // as the web page counts them
        return n;
    }

    bool can_hand_over() const
    {
        return handover_.loaded && handover_.kraken_running && !handover_.job_running &&
               posting_ <= 0.0f && ready_count() > 0;
    }

    // The question before the hand-over: the games that go (the first four by name) and what is
    // deleted. Short lines: the translation looks each drawn line up.
    void ask_handover(ui::Feedback &feedback)
    {
        if (!can_hand_over())
        {
            feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.6f);
            return;
        }
        std::vector<std::string> names;
        int more = 0;
        handover_ids_.clear();
        for (const Ps4HandoverTitle &t : handover_.titles)
        {
            if (!t.ready || t.running || !t.why.empty())
                continue;
            handover_ids_.push_back(t.title_id);
            if (names.size() < 4)
                names.push_back(DeleteAsk::line(t.name.empty() ? t.title_id : t.name, t.title_id));
            else
                ++more;
        }
        if (more == 1)
            names.push_back("und 1 weiteres Spiel");
        else if (more > 1)
            names.push_back("und " + std::to_string(more) + " weitere Spiele");
        std::vector<std::string> notes;
        notes.push_back("Die Konsole meldet ihre alten Kacheln ab.");
        notes.push_back("Haltordner und Merkdateien von PS4Mount werden gelöscht.");
        notes.push_back("Spiel, Updates und DLC werden nur verschoben,");
        notes.push_back("in den Ordner Kraken-Games auf ihrem Laufwerk.");
        ask_handover_ = true;
        ask_.open("An Kraken Mount übergeben?", names, notes, feedback, "Übergeben werden:", "",
                  "Übergeben");
    }

    // One request per press: the row stays locked until the job's state arrives, or a few seconds
    // when the app refuses, so a second ✕ queues no second request (review 13.12.2026).
    bool post_handover()
    {
        if (!can_hand_over() || handover_ids_.empty())
            return false;
        posting_ = 4.0f;
        // exactly the games the question named, not "all": one that became ready while it was
        // open would go unasked (review 14.12.2026)
        std::string body = "{\"ids\":[";
        for (std::size_t i = 0; i < handover_ids_.size(); ++i)
            body += (i ? "," : "") + json_text(handover_ids_[i]);
        body += "]}";
        source().ps4handover_post(body);
        rebuild();
        return true;
    }

    // What holds the hand-over back, or how far it has come ("" when it can start). The patterns
    // are the web page's ("Übergebe {0} … ({1} von {2})"), so one dictionary entry serves both.
    std::string handover_status() const
    {
        if (handover_.stale)
            return "Die Konsole antwortet gerade nicht: Der Stand kann veraltet sein.";
        if (handover_.job_running)
        {
            const std::string of = "(" + std::to_string(std::max(handover_.done, 0)) + " von " +
                                   std::to_string(std::max(handover_.total, 0)) + ")";
            if (handover_.current.empty())
                return "Übergebe … " + of;
            return "Übergebe " + name_of(handover_.current) + " … " + of;
        }
        if (!handover_.kraken_running && !handover_.titles.empty())
            return "Zuerst Kraken Mount einschalten.";
        if (ready_count() == 0 && !handover_.titles.empty())
        {
            // a game that runs has its package; it waits only for the end of the game
            const bool runs = std::any_of(handover_.titles.begin(), handover_.titles.end(),
                                          [](const Ps4HandoverTitle &t) { return t.running; });
            return runs ? "läuft gerade" : "PKG nicht erreichbar";
        }
        return {};
    }

    static bool busy(const KrakenGame &g)
    {
        return g.running || g.status == "building" || g.status == "checking";
    }

    // The picture under this key in covers(); until it is there a tile: teal "FP" for a game of
    // Kraken Mount, amber "P4" for an old PS4Mount game (key: its title id, the library's picture).
    void draw_icon(ui::Canvas &canvas, const Rect &box, const std::string &key, bool old) const
    {
        const CoverShown pic = key.empty() ? CoverShown{} : covers().texture_of(key);
        const float shown = pic.texture == 0 ? 0.0f : pic.alpha;
        if (shown < 1.0f)
        {
            canvas.list.rounded_rect(
                box, box.w * 0.22f,
                Color::rgb(old ? 0xa86f12 : 0x1f8a8a).with_alpha(0.85f * (1.0f - shown)));
            const float size = box.w * 0.34f;
            ui::text(canvas.list, canvas.fonts.semibold, old ? "P4" : "FP", box.x + box.w * 0.5f,
                     box.y + box.h * 0.5f + size * 0.36f, size,
                     Color::rgb(0xffffff).with_alpha(1.0f - shown), gfx::Align::center);
        }
        if (shown > 0.0f)
            canvas.list.image(pic.texture, box, gfx::kFullUv, Color{1.0f, 1.0f, 1.0f, shown},
                              box.w * 0.22f);
    }

    // A result of the hand-over: a round lamp, green or red, as the lamp of ShadowMountPlus's
    // folders below.
    static void draw_lamp(ui::Canvas &canvas, const Rect &box, Color core)
    {
        const float cx = box.cx(), cy = box.cy();
        canvas.list.circle(cx, cy, 16.0f, core.with_alpha(0.18f));
        canvas.list.circle(cx, cy, 11.0f, core.with_alpha(0.45f));
        canvas.list.circle(cx, cy, 8.0f, core);
        canvas.list.circle(cx - 2.0f, cy - 2.0f, 2.5f, Color::rgb(0xffffff).with_alpha(0.55f));
    }

    // The row "An Kraken Mount übergeben": an arrow on a blue tile, faint while it cannot start.
    static void draw_arrow(ui::Canvas &canvas, const Rect &box, bool live)
    {
        const float a = live ? 1.0f : 0.35f;
        canvas.list.rounded_rect(box, box.w * 0.22f, kBlue.with_alpha(0.85f * a));
        const float s = box.w;
        const float t = std::max(3.0f, s * 0.09f);
        const float cy = box.cy();
        const Color ink = Color::rgb(0xffffff).with_alpha(a);
        canvas.list.rounded_rect({box.x + s * 0.22f, cy - t * 0.5f, s * 0.42f, t}, t * 0.5f, ink);
        // a triangle pointing up, turned right about its centre: its width becomes the height
        canvas.list.triangle({box.x + s * 0.48f, cy - s * 0.12f, s * 0.4f, s * 0.24f}, ink, 0.0f,
                             1.5707964f);
    }

    // The card of an old PS4Mount game: where it lies, what goes with it, where it goes, and why it
    // cannot go now.
    void draw_old_game(ui::Canvas &canvas, const Rect &card, const Ps4HandoverTitle &t) const
    {
        const char *state = t.running  ? "läuft gerade"
                            : !t.ready ? "PKG nicht erreichbar"
                                       : "PS4Mount (alt)";
        ui::text(canvas.list, canvas.fonts.semibold, state, card.x + 30.0f, card.y + 140.0f, 22.0f,
                 !t.ready ? kCritical : kWarning);
        info_.draw(canvas);
        const float x = card.x + 30.0f, w = card.w - 60.0f;
        // five rows of the details above (as the games of Kraken Mount: 46.5 px each)
        float y = card.y + 160.0f + 5.0f * 46.5f + 34.0f;
        // the pattern "Nach: {0}" as one text: the path is wrapped after it is translated
        if (!t.target.empty())
            y = paragraph(canvas, "Nach: " + t.target, x, y, w, kInk, 2) + 8.0f;
        if (!t.why.empty())
            y = paragraph(canvas, t.why, x, y, w, kWarning, 2) + 8.0f;
        paragraph(canvas, kHandoverIntro, x, y, w, kMuted, 6); // six in Russian
    }

    void draw_result(ui::Canvas &canvas, const Rect &card, const Ps4HandoverResult &r) const
    {
        ui::text(canvas.list, canvas.fonts.semibold, r.title_id, card.x + 30.0f, card.y + 140.0f,
                 22.0f, kMuted);
        paragraph(canvas, result_text(r), card.x + 30.0f, card.y + 200.0f, card.w - 60.0f,
                  r.ok ? kGood : kCritical, 6);
    }

    // The card of the row "An Kraken Mount übergeben": what happened to PS4Mount, what the
    // hand-over does. The notes are drawn line by line as the web page's dictionaries have them
    // (each line is looked up on its own; one that is too wide wraps after it was translated).
    void draw_handover(ui::Canvas &canvas, const Rect &card) const
    {
        const std::string status = handover_status();
        if (!status.empty())
        {
            const ui::Painter paint(canvas.list, canvas.fonts, theme_);
            ui::text(canvas.list, canvas.fonts.semibold,
                     ui::fit_label(paint, status, 22.0f, card.w - 60.0f), card.x + 30.0f,
                     card.y + 140.0f, 22.0f,
                     handover_.job_running && !handover_.stale ? kGood : kWarning);
        }
        const float x = card.x + 30.0f, w = card.w - 60.0f;
        float y = card.y + (status.empty() ? 140.0f : 196.0f);
        y = paragraph(canvas, kHandoverIntro, x, y, w, kInk, 6) + 14.0f; // six in Russian
        // Each line is a dictionary entry of its own, as the web page has it; on the card (too
        // narrow for the longer ones at a readable size) a note's lines are translated one by one,
        // then flow as one paragraph, so that no word is left alone on a line.
        static const char *const kNotes[][3] = {
            {"Spiel, Updates und Zusatzinhalte werden auf ihrem Laufwerk",
             "in den Ordner Kraken-Games verschoben (ein Unterordner je Spiel).",
             "Kraken Mount meldet das Spiel dann neu an."},
            {"Updates und Zusatzinhalte (DLC) installierst du danach",
             "in der Weboberfläche von Kraken Mount (Reiter Installieren).", nullptr},
            {"Kraken Mount nutzt ein PS4-Update für ein angemeldetes Spiel nur,",
             "wenn es mit dem Spiel in einem Paket zusammengeführt ist.", nullptr},
        };
        for (const auto &note : kNotes)
        {
            std::string text;
            for (const char *line : note)
            {
                if (line != nullptr)
                    text += (text.empty() ? "" : " ") + std::string(gfx::filter_text(line));
            }
            const gfx::RawText as_given; // translated already
            y = paragraph(canvas, text, x, y, w, kMuted, 4) + 8.0f;
        }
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

    void draw_log(ui::Canvas &canvas, const Rect &box) const
    {
        // The newest lines at the bottom, as many as fit; long lines are cut, the web app shows
        // them whole.
        const float step = 27.0f;
        const int fit = static_cast<int>(box.h / step);
        const int count = static_cast<int>(state_.log.size());
        const int first = std::max(0, count - fit);
        ui::Painter paint(canvas.list, canvas.fonts, theme_);
        float y = box.y + 22.0f;
        for (int i = first; i < count; ++i)
        {
            ui::text(canvas.list, canvas.fonts.regular,
                     ui::fit_label(paint, state_.log[static_cast<std::size_t>(i)], 18.0f, box.w),
                     box.x, y, 18.0f, kInk.with_alpha(0.85f));
            y += step;
        }
        if (count == 0)
            ui::text(canvas.list, canvas.fonts.regular,
                     state_.running ? "Das Protokoll ist leer."
                                    : "Kraken Mount läuft nicht: kein Protokoll.",
                     box.x, y, 21.0f, kMuted);
    }

    // The folders Kraken Mount searches: its setting, else its defaults (the same texts as the web
    // page).
    std::string roots_text() const
    {
        if (state_.running && !state_.settings_known)
            return {}; // it did not tell its settings this time: nothing rather than a wrong text
        if (state_.scanpaths.empty())
        {
            // Not running: its setting is not known, the app writes the folder Kraken-Games at the
            // first start. Running with an empty list: its own default.
            if (!state_.running)
                return "Kraken Mount ist ausgeschaltet. Die App trägt beim ersten Start den Ordner "
                       "Kraken-Games ein: /data/Kraken-Games und der Ordner Kraken-Games auf jedem "
                       "USB- und M.2-Laufwerk.";
            return "Suchordner (Grundeinstellung von Kraken Mount): /data/homebrew, "
                   "/data/etaHEN/games, homebrew und etaHEN/games sowie der Hauptordner jedes USB- "
                   "und M.2-Laufwerks. Diese Ordner durchsucht auch ShadowMountPlus: Lege "
                   "Spiele für Kraken Mount besser in den Ordner Kraken-Games (/data/Kraken-Games "
                   "oder Kraken-Games auf dem Laufwerk) und trage ihn auf der Seite von Kraken "
                   "Mount als Suchordner ein.";
        }
        // the folders the app writes into its config (kraken.c seed_config)
        std::vector<std::string> own = {"/data/Kraken-Games"};
        for (int i = 0; i < 8; ++i)
            own.push_back("/mnt/usb" + std::to_string(i) + "/Kraken-Games");
        own.push_back("/mnt/ext0/Kraken-Games");
        own.push_back("/mnt/ext1/Kraken-Games");
        // the same list under the folder's old name (until 27.11.2026): renamed at the next start
        // of Kraken Mount by the app (kraken.c migrate_folders)
        std::vector<std::string> old = own;
        for (std::string &p : old)
            p.replace(p.size() - std::string("Kraken-Games").size(), std::string::npos,
                      "FPKG-Games");
        if (state_.scanpaths == old)
            return "Suchordner unter dem alten Namen FPKG-Games. Kraken Mount einmal aus- und "
                   "wieder einschalten: Dann benennt die App die Ordner FPKG-Games in Kraken-Games "
                   "um und stellt die Suchordner um.";
        // with homebrew and etaHEN/games while ShadowMountPlus does not run (kraken.c, 28.11.2026)
        if (state_.smp_list == "app_smp")
            return "Suchordner: /data/Kraken-Games und der Ordner Kraken-Games auf jedem USB- und "
                   "M.2-Laufwerk, dazu, solange ShadowMountPlus nicht läuft, homebrew und "
                   "etaHEN/games (intern und auf jedem Laufwerk) sowie der Hauptordner jedes "
                   "Laufwerks.";
        if (state_.scanpaths == own)
            return "Suchordner: /data/Kraken-Games und der Ordner Kraken-Games auf jedem USB- und "
                   "M.2-Laufwerk. ShadowMountPlus sucht dort nicht. Liegt dasselbe Spiel "
                   "(dieselbe Titel-ID) auch bei ShadowMountPlus, kommen sich beide doch in die "
                   "Quere; die App meldet es dann.";
        std::string out = "Suchordner: ";
        for (std::size_t i = 0; i < state_.scanpaths.size(); ++i)
            out += (i == 0 ? "" : ", ") + state_.scanpaths[i];
        return out;
    }

    // ShadowMountPlus's folders (kraken.c, 28.11.2026): whether Kraken Mount searches homebrew and
    // etaHEN/games because ShadowMountPlus does not run - the texts of the web page, the green one
    // without its second sentence (three lines at most fit here)
    std::string smp_text() const
    {
        if (!state_.running || state_.stopping)
            return {};
        // ShadowMountPlus runs and the list still has its folders: they are being given back
        // (checked first: never "läuft nicht" while it runs, review 28.11.2026)
        if (giving_back())
            return "ShadowMountPlus läuft: Die App gibt ihm homebrew und etaHEN/games gerade "
                   "zurück.";
        if (state_.smp_list == "app_smp")
            return "ShadowMountPlus läuft nicht: Kraken Mount spielt auch die Spiele aus homebrew "
                   "und etaHEN/games.";
        if (state_.smp == "gone" && state_.smp_list == "app" && state_.smp_in_s > 0)
            return "ShadowMountPlus läuft nicht: In " + std::to_string(state_.smp_in_s) +
                   " s übernimmt Kraken Mount auch homebrew und etaHEN/games.";
        if (state_.smp == "gone" && state_.smp_list == "hand")
            return "ShadowMountPlus läuft nicht. Die Suchordner von Kraken Mount wurden von Hand "
                   "geändert; die App ergänzt sie deshalb nicht.";
        if (state_.smp == "running" && state_.smp_list == "app")
            return "ShadowMountPlus läuft und hat homebrew und etaHEN/games. Läuft es nicht, "
                   "übernimmt Kraken Mount sie nach einer Minute.";
        return {};
    }

    bool giving_back() const
    {
        return state_.smp == "running" && state_.smp_list == "app_smp";
    }

    // The line about ShadowMountPlus's folders with a round lamp in front of it (user, 28.11.2026:
    // "damit man gleich darauf aufmerksam wird ... ein rundes leuchtendes Lämpchen, somit weiß der
    // Nutzer gleich, was gerade gilt"): green and breathing while Kraken Mount plays homebrew and
    // etaHEN/games, amber and blinking while it takes them over in a moment, blue while
    // ShadowMountPlus has them, grey for a list changed by hand. Drawn like the dot of a loaded
    // payload (payloads_page); the web page has the same lamp. Returns the y below the text.
    float smp_note(ui::Canvas &canvas, float x, float y, float width, int max_lines) const
    {
        const std::string text = smp_text();
        if (text.empty())
            return y;
        Color core = Color::rgb(0x6b7896);
        float glow = -1.0f; // < 0: no light around it
        if (giving_back())
        {
            core = kWarning;
            glow = 0.5f + 0.5f * std::sin(canvas.time * 6.0f);
        }
        else if (state_.smp_list == "app_smp")
        {
            core = Color::rgb(0x2fd44a);
            glow = 0.5f + 0.5f * std::sin(canvas.time * 2.6f);
        }
        else if (state_.smp == "gone" && state_.smp_list == "app")
        {
            core = kWarning;
            glow = 0.5f + 0.5f * std::sin(canvas.time * 6.0f);
        }
        else if (state_.smp == "running")
        {
            core = Color::rgb(0x3880ff);
            glow = 0.7f;
        }
        // the first line's middle: the text is drawn on its baseline
        const float cx = x + 11.0f, cy = y - 7.0f;
        if (glow >= 0.0f)
        {
            canvas.list.circle(cx, cy, 19.0f + 4.0f * glow, core.with_alpha(0.10f + 0.12f * glow));
            canvas.list.circle(cx, cy, 13.0f + 2.0f * glow, core.with_alpha(0.28f + 0.22f * glow));
            canvas.list.circle(cx, cy, 9.5f, core.with_alpha(0.6f));
        }
        canvas.list.circle(cx, cy, 7.5f, core);
        if (glow >= 0.0f) // the bright middle of a lit lamp
            canvas.list.circle(cx - 1.5f, cy - 1.5f, 2.5f, Color::rgb(0xffffff).with_alpha(0.55f));
        return paragraph(canvas, text, x + 40.0f, y, width - 40.0f, kMuted, max_lines);
    }

    std::string status_line() const
    {
        // parts divided by " · ": the translator looks each one up (a version number inside a part
        // is a value of a pattern)
        if (!state_.loaded)
            return "Wird gefragt …";
        if (state_.fetching)
            return "Eine neue Fassung wird von GitHub geladen …";
        std::string s = "Kraken Mount";
        if (!state_.running)
            return s + (state_.starting ? " · startet gleich …" : " · ausgeschaltet") +
                   " · eingebaut: " + state_.embedded_version +
                   (state_.fetch_result.empty() ? "" : " · " + state_.fetch_result);
        if (!state_.version.empty())
            s += " " + state_.version;
        if (state_.stopping)
            return s + " · wird beendet …"; // switched off a moment ago: it answers for a few
                                            // seconds more
        if (state_.waiting == "shadowmount")
            return s + " · wartet auf ShadowMountPlus";
        if (state_.waiting == "kstuff")
            return s + " · wartet auf kstuff";
        if (state_.busy)
            return s + " · arbeitet gerade …";
        if (state_.paused)
            return s + " · ein Spiel läuft";
        // The count comes first and the line does not end with "Spiele": the translator would take
        // the whole line for the pattern
        // "{0} Spiele" (the version number and all), and a Russian plural is chosen by the digits
        // of {0} (audit 15.11.2026).
        const std::size_t n = state_.games.size();
        s = std::to_string(n) + (n == 1 ? " Spiel" : " Spiele") + " · " + s;
        // what the web page says in its note: the cache of the games is built on the internal
        // storage, and that one is nearly full
        if (state_.low_space)
            s += " · wenig Platz auf der internen SSD";
        // a newer release was loaded: the next start takes it (the web page says the same). Not
        // beside the note below, which says what to do about it: the two lines of the footer hold
        // one of them whole (audit 01.12.2026)
        if (!state_.fetched_version.empty() && !state_.restart_needed && !state_.smp_port_taken)
            s += " · geladen: " + state_.fetched_version + " (wird beim Start genommen)";
        if (!state_.fetch_result.empty())
            s += " · " + state_.fetch_result;
        // it runs on from before an update (the app never stops it itself): the web page says the
        // same in its note
        if (state_.restart_needed)
            s += " · Eine ältere Fassung läuft noch: Zum Wechsel Kraken Mount aus- und wieder "
                 "einschalten.";
        // a copy without the app's port change answers on ShadowMountPlus's port (loaded with an
        // older app, or sent by hand): the app's own start moves it (the web page says the same)
        else if (state_.smp_port_taken)
            s += " · Kraken Mount antwortet auf dem Port von ShadowMountPlus (eine Fassung ohne "
                 "die Änderung der App). Zum Wechsel Kraken Mount aus- und wieder einschalten.";
        return s;
    }

    // ---------------------------------------------------------------- menus

    void open_game_menu(const KrakenGame &g, ui::Feedback &feedback)
    {
        menu_id_ = g.title_id;
        menu_path_ = g.path;
        menu_source_ = g.image.empty() ? g.path : g.image; // an image game: the file that goes
        menu_name_ = g.name.empty() ? g.title_id : g.name;
        menu_size_ = g.size;
        std::vector<ui::MenuItem> items;
        ui::MenuItem rebuild_item;
        rebuild_item.label = "Neu aufbauen";
        rebuild_item.tag = kGameRebuild;
        // Kraken Mount 0.3.2 (#115): a rebuild asked for and not started yet, or a game still
        // waiting: no second one
        rebuild_item.disabled =
            busy(g) || g.rebuild_queued || g.status == "pending" || !state_.running;
        items.push_back(rebuild_item);
        // the PlayGo stub of this game (Kraken Mount 0.3.1): shown when the game imports PlayGo or
        // the stub is off for it already, as Kraken Mount's own page does
        menu_playgo_off_ = g.playgo_off;
        if (g.playgo_known && (g.playgo || g.playgo_off))
        {
            ui::MenuItem playgo_item;
            playgo_item.label =
                g.playgo_off ? "PlayGo-Stub einschalten" : "PlayGo-Stub ausschalten";
            playgo_item.tag = kGamePlaygo;
            playgo_item.disabled = busy(g) || !state_.running;
            items.push_back(playgo_item);
        }
        ui::MenuItem del;
        del.label = "Spiel löschen";
        del.tag = kGameDelete;
        del.danger = true;
        del.disabled = busy(g) || !state_.running;
        items.push_back(del);
        menu_.set_items(items);
        menu_.open({kRightX, kTop + 10.0f, kRightW, 160.0f}, feedback);
    }

    void open_page_menu(ui::Feedback &feedback)
    {
        std::vector<ui::MenuItem> items;
        const auto add = [&](const std::string &label, int tag, bool disabled = false)
        {
            ui::MenuItem m;
            m.label = label;
            m.tag = tag;
            m.disabled = disabled;
            items.push_back(m);
        };
        // the entry does what it says here, also when the state turns while the menu is open
        // (audit 01.12.2026)
        menu_stop_ = state_.running;
        add(menu_stop_ ? "Kraken Mount beenden" : "Kraken Mount starten", kPageSwitch,
            !state_.loaded || state_.starting || state_.stopping);
        // the row at the top of the list, here too, under the list's own condition (with only
        // results left the list has no button, and neither has the menu)
        if (!handover_.titles.empty() || handover_.job_running)
            add("An Kraken Mount übergeben", kPageHandover, !can_hand_over());
        add("Jetzt suchen", kPageScan, !state_.running || state_.stopping);
        add("Alle neu aufbauen", kPageRebuildAll, !state_.running || state_.stopping);
        add("Neue Fassung von GitHub laden", kPageFetch, state_.fetching);
        // its own web page answers only while it runs (30.11.2026)
        add("Weboberfläche von Kraken Mount", kPageWeb, !state_.running || state_.stopping);
        add("Protokoll", kPageLog);
        menu_.set_items(items);
        menu_.open({kRightX, kTop + 10.0f, kRightW, 80.0f}, feedback);
    }

    void run(int tag, ui::Feedback &feedback)
    {
        feedback.play(audio::Cue::select);
        switch (tag)
        {
        case kGameRebuild:
            source().kraken_post("{\"action\":\"rebuild\",\"id\":" + json_text(menu_id_) + "}");
            break;
        case kGamePlaygo:
            source().kraken_post("{\"action\":\"playgo\",\"id\":" + json_text(menu_id_) +
                                 ",\"off\":" + (menu_playgo_off_ ? "false" : "true") + "}");
            break;
        case kGameDelete:
        {
            std::vector<std::string> names;
            names.push_back(DeleteAsk::line(menu_name_, menu_size_ != 0 ? format_bytes(menu_size_)
                                                                        : std::string()));
            std::vector<std::string> notes;
            notes.push_back("Quelle: " +
                            menu_source_); // a pattern "Quelle: {0}" in the dictionaries
            notes.push_back("Die Kachel und der Zwischenspeicher gehen mit. Spielstände bleiben.");
            ask_handover_ = false;
            ask_.open("Spiel löschen?", names, notes, feedback);
            break;
        }
        case kPageSwitch:
            source().kraken_post(menu_stop_ ? "{\"action\":\"stop\"}" : "{\"action\":\"start\"}");
            break;
        case kPageScan:
            source().kraken_post("{\"action\":\"rescan\"}");
            break;
        case kPageRebuildAll:
            source().kraken_post("{\"action\":\"rebuild_all\"}");
            break;
        case kPageFetch:
            source().kraken_post("{\"action\":\"fetch\"}");
            break;
        case kPageLog:
            log_open_ = true;
            break;
        case kPageWeb:
            source().open_kraken_page();
            break;
        case kPageHandover:
            ask_handover(feedback);
            break;
        default:
            break;
        }
    }

    // ---------------------------------------------------------------- list

    // The old PS4Mount games (13.12.2026): a section of their own above the games of Kraken Mount,
    // while there is anything to say about them. Their marks are parts of the subtitle (" · "), so
    // the translator looks each one up.
    void handover_items(std::vector<ui::ListItem> &out) const
    {
        ui::ListItem head;
        head.title = "Alte PS4Mount-Spiele";
        head.header = true;
        head.tag = -1;
        out.push_back(head);
        for (std::size_t i = 0; i < handover_.titles.size(); ++i)
        {
            const Ps4HandoverTitle &t = handover_.titles[i];
            ui::ListItem item;
            item.title = t.name.empty() ? t.title_id : t.name;
            item.subtitle =
                handover_contents(t, t.title_id + (t.drive.empty() ? "" : " · " + t.drive));
            item.value = t.size != 0 ? format_bytes(t.size) : std::string();
            if (t.running)
            {
                item.chip = "läuft gerade";
                item.chip_color = kWarning;
            }
            else if (!t.ready)
            {
                item.chip = "PKG nicht erreichbar";
                item.chip_color = kCritical;
            }
            item.tag = kTagTitle + static_cast<int>(i);
            out.push_back(item);
        }
        // the button, while there is a game left to hand over or the hand-over runs
        if (!handover_.titles.empty() || handover_.job_running)
        {
            ui::ListItem go;
            go.title = "An Kraken Mount übergeben";
            go.subtitle = handover_status();
            go.disabled = !can_hand_over();
            go.tag = kTagButton;
            out.push_back(go);
        }
        for (std::size_t i = 0; i < handover_.results.size(); ++i)
        {
            const Ps4HandoverResult &r = handover_.results[i];
            ui::ListItem item;
            item.title = name_of(r.title_id);
            item.subtitle = r.title_id + " · " + result_text(r);
            if (!r.ok)
                item.badge = "FEHLER";
            item.tag = kTagResult + static_cast<int>(i);
            out.push_back(item);
        }
        ui::ListItem games;
        games.title = "KrakenMount";
        games.header = true;
        games.tag = -1;
        out.push_back(games);
    }

    std::vector<ui::ListItem> items() const
    {
        std::vector<ui::ListItem> out;
        if (handover_.shown())
            handover_items(out);
        const std::size_t first = out.size();
        for (std::size_t i = 0; i < state_.games.size(); ++i)
        {
            const KrakenGame &g = state_.games[i];
            const StateText st = state_of(g);
            ui::ListItem item;
            item.title = g.name.empty() ? g.title_id : g.name;
            item.subtitle = g.title_id + (g.version.empty() ? "" : " · Version " + g.version) +
                            " · " + kind_of(g) + " · " + g.drive;
            item.value = g.size != 0 ? format_bytes(g.size) : std::string();
            item.badge = st.badge;
            item.tag = static_cast<int>(i);
            out.push_back(item);
        }
        if (out.size() == first)
        {
            ui::ListItem n;
            n.title = !state_.loaded    ? "Wird gefragt …"
                      : state_.starting ? "Kraken Mount startet …"
                      : !state_.running ? "Kraken Mount ist ausgeschaltet"
                                        : "Keine Spiele gefunden";
            n.disabled = true;
            n.tag = -1;
            out.push_back(n);
        }
        return out;
    }

    // What a row is, to find it again in a list filled anew: a game of Kraken Mount by its title id
    // and path, an old PS4Mount game and a result by the title id, the button by itself.
    std::string row_key(const ui::ListItem &item) const
    {
        if (const KrakenGame *g = game_of(item))
            return "k:" + g->title_id + '\t' + g->path;
        if (const Ps4HandoverTitle *t = title_of(item))
            return "t:" + t->title_id;
        if (const Ps4HandoverResult *r = result_of(item))
            return "r:" + r->title_id;
        return item.tag == kTagButton ? std::string("b") : std::string();
    }

    void remember_focus()
    {
        const ui::ListItem *row = focused_row();
        if (row == nullptr)
            return;
        focus_key_ = row_key(*row);
        if (const KrakenGame *g = game_of(*row))
        {
            focus_id_ = g->title_id;
            focus_path_ = g->path;
        }
    }

    void rebuild()
    {
        // The old games come in a request of their own, often after the games of Kraken Mount: when
        // their section appears and the person has not moved yet, the focus goes to its first row
        // instead of staying on a game below it (review 13.12.2026).
        const bool shown_now = handover_.shown();
        const bool appeared = shown_now && !handover_was_shown_;
        handover_was_shown_ = shown_now;
        std::vector<ui::ListItem> next = items();
        std::string key;
        // the button's line (how far the hand-over has come) is set in place below: the list is
        // not filled anew every two seconds while it runs
        for (const ui::ListItem &i : next)
            key += '\n' + i.title + '\t' + (i.tag == kTagButton ? std::string() : i.subtitle) +
                   '\t' + i.value + '\t' + i.badge + '\t' + i.chip;
        if (key != key_)
        {
            key_ = std::move(key);
            // The focus stays on the same GAME (by its title id): the rows carry the index into
            // state_.games as their tag, which shifts when a game appears above, and `refocus` of
            // the other pages compares the list that is already replaced here. The rows of the old
            // PS4Mount games are found again by their key.
            int focus =
                std::clamp(list_.focus(), 0, std::max(static_cast<int>(next.size()) - 1, 0));
            int by_key = -1;
            if (!focus_key_.empty() && focus_key_.rfind("k:", 0) != 0)
            {
                for (std::size_t i = 0; i < next.size() && by_key < 0; ++i)
                    if (row_key(next[i]) == focus_key_)
                        by_key = static_cast<int>(i);
                if (by_key >= 0)
                    focus = by_key;
            }
            else if (!focus_id_.empty())
            {
                // A game that lies there twice (folder and image) has two rows with one title id:
                // the row with the same path wins, else the first of that id. Before, the focus
                // jumped from the copy onto the first row, and "delete" met the other one (review
                // 04.12.2026).
                int by_id = -1;
                for (std::size_t i = 0; i < next.size(); ++i)
                {
                    const KrakenGame *g = game_of(next[i]);
                    if (g == nullptr || g->title_id != focus_id_)
                        continue;
                    if (g->path == focus_path_)
                    {
                        by_id = static_cast<int>(i);
                        break;
                    }
                    if (by_id < 0)
                        by_id = static_cast<int>(i);
                }
                if (by_id >= 0)
                    focus = by_id;
            }
            if (appeared && !touched_)
                focus = 0; // the section title: set_focus moves on to its first row
            list_.set_items(next);
            list_.set_focus(focus);
            remember_focus();
        }
        for (std::size_t i = 0; i < next.size(); ++i)
        {
            if (next[i].tag != kTagButton)
                continue;
            ui::ListItem &shown = list_.item(static_cast<int>(i));
            shown.subtitle = next[i].subtitle;
            shown.disabled = next[i].disabled;
        }
        refresh_info();
    }

    void refresh_info()
    {
        std::vector<ui::DetailItem> rows;
        if (const KrakenGame *g = focused())
        {
            rows.push_back({"Titel-ID", g->title_id});
            rows.push_back({"Version", g->version.empty() ? "-" : g->version});
            rows.push_back({"Art", kind_of(*g)});
            rows.push_back({"Laufwerk", g->drive});
            rows.push_back({"Größe", g->size != 0 ? format_bytes(g->size) : "-"});
            rows.push_back(
                {"Zwischenspeicher", g->cache_size != 0 ? format_bytes(g->cache_size) : "-"});
            rows.push_back({"Quelle", g->image.empty() ? g->path : g->image});
            rows.back().middle = true; // a path: its end tells it apart
        }
        else if (const Ps4HandoverTitle *t = focused_title())
        {
            // five rows: draw_old_game() writes below them
            rows.push_back({"Titel-ID", t->title_id});
            rows.push_back({"Laufwerk", t->drive.empty() ? "-" : t->drive});
            rows.push_back({"Größe", t->size != 0 ? format_bytes(t->size) : "-"});
            rows.push_back({"Pakete", handover_contents(*t, "Spiel")});
            rows.push_back({"PKG", t->pkg.empty() ? "-" : t->pkg});
            rows.back().middle = true;
        }
        std::string key;
        for (const ui::DetailItem &r : rows)
            key += r.label + '\t' + r.value + '\n';
        if (key == info_key_)
            return;
        info_key_ = key;
        info_.set_items(rows);
    }

    ui::Theme theme_;
    ui::ListView list_;
    ui::DetailList info_;
    ui::Menu menu_;
    DeleteAsk ask_;
    bool ask_handover_ = false; // the open question is the hand-over's, not a game's delete
    std::vector<std::string> handover_ids_; // the games that question named
    tween::Spring shown_;
    KrakenState state_;
    std::string key_;
    std::string
        focus_id_; // the game the focus is on (title id): it stays on it when the list is refilled
    std::string focus_path_; // and its path: two rows can share a title id
    std::string focus_key_;  // the row the focus is on (row_key)
    Ps4Handover handover_;   // the games an old PS4Mount registered
    std::map<std::string, std::string>
        names_;                       // title id -> name of an old game, kept after it went
    float posting_ = 0.0f;            // seconds the hand-over row stays locked after a press
    bool touched_ = false;            // the person moved the focus since the page was entered
    bool handover_was_shown_ = false; // the section of the old games was there at the last rebuild
    std::string info_key_ = "\x01";
    std::string menu_id_;
    std::string menu_path_;   // sent back to Kraken Mount as it listed it (it checks it)
    std::string menu_source_; // shown: the image file of an image game, else the path
    std::string menu_name_;
    std::uint64_t menu_size_ = 0;
    bool menu_playgo_off_ = false; // the PlayGo stub of the game in the menu is off now
    bool menu_stop_ = false;       // the page menu's first entry read "beenden" when it opened
    bool log_open_ = false;
};

} // namespace

std::unique_ptr<Page> make_kraken_page()
{
    return std::make_unique<KrakenPage>();
}

} // namespace hui::ps5cc
