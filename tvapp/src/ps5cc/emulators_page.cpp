// ps5cc - The Emulatoren page: the emulators of the catalog, loaded, started and deleted.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later
//
// As the web app's tab of the same name (09.12.2026). The catalog is the one of the ProsperoStore
// (category "emulators"); the app loads an emulator into the homebrew folder on the drive the user
// picked, ShadowMountPlus puts its tile on the home screen, and it is started from there or from
// here. L2 / R2 turn a page of the list. Cross loads, starts or cancels what the row says, square
// opens what one emulator allows (start, update, delete after a question that names it: tile and
// folder go), triangle the rest (where new ones are loaded, read the catalog again). Nothing is
// asked twice; only deleting asks first (user, 06.11.2026).

#include "core/held_step.hpp"
#include "core/tween.hpp"
#include "ps5cc/covers.hpp"
#include "ps5cc/look.hpp"
#include "ps5cc/pages.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace hui::ps5cc
{

namespace
{

using gfx::Color;
using gfx::Rect;

constexpr int kJumpRows = 8; // L2 / R2: a page of rows, as in the file manager

enum MenuTag
{
    // the emulator's (square)
    kEmuStart = 1,
    kEmuLoad,
    kEmuUpdate,
    kEmuCancel,
    kEmuDelete,
    // the page's (triangle)
    kPageRefresh = 20,
    kPagePlace = 40, // + index of the place
};

struct StateText
{
    const char *text;
    const char *badge;
    Color color;
};

StateText state_of(const EmuApp &a)
{
    if (a.state == "running")
        return {"Läuft", "LÄUFT", kGood};
    if (a.state == "ready")
        return {"Bereit zum Start", "BEREIT", kGood};
    if (a.state == "update")
        return {"Eine neuere Fassung ist im Katalog", "UPDATE", kWarning};
    if (a.state == "downloading")
        return {"Wird geladen …", "LÄDT", kWarning};
    if (a.state == "unpacking")
        return {"Wird entpackt …", "ENTPACKT", kWarning};
    if (a.state == "queued")
        return {"Wartet auf den Auftrag davor", "WARTET", kMuted};
    if (a.state == "pending")
        return {"Die Kachel wird gleich angelegt …", "WARTET", kWarning};
    if (a.state == "deleting")
        return {"Wird gelöscht …", "LÖSCHT", kWarning};
    if (a.state == "error")
        return {"Fehlgeschlagen", "FEHLER", kCritical};
    return {"Nicht geladen", "", kMuted};
}

bool busy(const EmuApp &a)
{
    return a.state == "downloading" || a.state == "unpacking" || a.state == "queued";
}

bool installed(const EmuApp &a)
{
    return a.state == "ready" || a.state == "update" || a.state == "running" ||
           a.state == "pending" || a.state == "deleting";
}

bool startable(const EmuApp &a)
{
    return a.state == "ready" || a.state == "update";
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

class EmulatorsPage final : public Page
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
        list_.style.value_width = 130.0f; // the sizes line up
        list_.style.leading_width = 80.0f;
        list_.leading =
            [this](ui::Canvas &canvas, const Rect &row, const ui::ListItem &item, int, float)
        {
            const float side = std::min(60.0f, row.h - 20.0f);
            const Rect box{row.x + 16.0f, row.y + (row.h - side) * 0.5f, side, side};
            if (const EmuApp *a = app_of(item))
                draw_icon(canvas, box, *a, 1.0f);
        };
        list_.set_bounds({kLeftX, kTop + 10.0f, kLeftW, kBottom - kTop - 10.0f});

        info_.style.theme = theme;
        info_.style.panel = false;
        info_.style.label_size = 20.0f;
        info_.style.value_size = 21.0f;
        info_.style.row_height = 40.0f;
        info_.style.max_lines = 1;
        info_.set_bounds({kRightX + 30.0f, kTop + 170.0f, kRightW - 60.0f, 290.0f});

        bar_.style.theme = theme;
        bar_.style.height = 14.0f;
        bar_.style.sheen = true;
        bar_.style.text_size = 20.0f;
        bar_.style.percent_space = true;
        bar_.style.mode = ui::ProgressMode::determinate;
        bar_.style.percent = true;
        // below the longest text above it (three lines of description, two about the sandbox),
        // above the footer line
        bar_.set_bounds({kRightX + 30.0f, kBottom - 164.0f, kRightW - 60.0f, 48.0f});

        menu_.style.theme = solid_theme(theme);
        menu_.style.width = 620.0f;
        menu_.style.scrim = 0.35f;
        menu_.set_bounds({kMargin, 40.0f, 1824.0f - kMargin, 920.0f});
        ask_.init(theme);
    }

    void absorb(const Snapshot &data) override
    {
        state_ = data.emu;
        rebuild();
    }

    void enter() override
    {
        list_.enter();
    }

    bool modal() const override
    {
        return menu_.is_open() || ask_.is_open();
    }

    void handle(const InputFrame &input, ui::Feedback &feedback) override
    {
        if (ask_.is_open())
        {
            // only "Löschen" in the question deletes
            if (ask_.handle(input, feedback))
                source().emu_post("{\"action\":\"delete\",\"id\":" + json_text(menu_id_) + "}");
            return;
        }
        if (menu_.is_open())
        {
            if (menu_.handle(input, feedback) == ui::Event::activated)
                run(menu_.items()[static_cast<std::size_t>(menu_.focus())].tag, feedback);
            return;
        }
        if (const int turn = jumps_.step(input, dt_); turn != 0)
        {
            jump(turn, feedback);
            return;
        }
        const int before = list_.focus();
        const ui::Event event = list_.handle(input, feedback);
        if (list_.focus() != before)
        {
            if (const EmuApp *now = focused())
                focus_id_ = now->id;
            refresh_info();
            refresh_bar();
        }
        const EmuApp *a = focused();
        if (event == ui::Event::activated && a != nullptr)
        {
            // what the row says: start what lies there, cancel what loads, load what does not
            menu_id_ = a->id;
            menu_name_ = a->name;
            if (busy(*a))
                run(kEmuCancel, feedback);
            else if (startable(*a))
                run(kEmuStart, feedback);
            else if (a->state == "none" || a->state == "error")
                run(kEmuLoad, feedback);
            else
                feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.6f);
            return;
        }
        if (input.is_pressed(Action::west))
        {
            if (a == nullptr)
                feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.6f);
            else
                open_emu_menu(*a, feedback);
            return;
        }
        if (input.is_pressed(Action::north))
            open_page_menu(feedback);
    }

    void update(float dt) override
    {
        dt_ = dt;
        list_.update(dt);
        info_.update(dt);
        bar_.update(dt);
        menu_.update(dt);
        ask_.update(dt);
        if (const EmuApp *a = focused())
            covers().prefer(emu_key(a->id));
    }

    void draw(ui::Canvas &canvas) const override
    {
        list_.draw(canvas);
        gfx::DrawList &list = canvas.list;
        const ui::Fonts &fonts = canvas.fonts;
        const Rect card{kRightX, kTop + 10.0f, kRightW, kBottom - kTop - 10.0f};
        ui::Painter paint(list, fonts, theme_);
        paint.panel(card);

        const EmuApp *a = focused();
        float title_w = card.w - 60.0f;
        if (a != nullptr)
        {
            draw_icon(canvas, {card.x + card.w - 30.0f - 96.0f, card.y + 30.0f, 96.0f, 96.0f}, *a,
                      1.0f);
            title_w -= 116.0f;
        }
        const std::string title = a != nullptr ? a->name : std::string("Emulatoren");
        float y = card.y + 66.0f;
        int lines = 0;
        for (const std::string &line : fonts.display.font->wrap(title, 32.0f, title_w))
        {
            if (++lines > 2)
                break;
            ui::text(list, fonts.display, line, card.x + 30.0f, y, 32.0f, kInk);
            y += 42.0f;
        }
        if (a != nullptr)
        {
            const StateText st = state_of(*a);
            ui::text(list, fonts.semibold, st.text, card.x + 30.0f, card.y + 140.0f, 22.0f,
                     st.color);
            info_.draw(canvas);
            // the note about files left behind needs room: the description gives way to it
            const int shown = a->left.empty() ? 3 : a->error.empty() ? 2 : 0;
            float below = paragraph(canvas, a->description, card.x + 30.0f, card.y + 470.0f,
                                    card.w - 60.0f, kMuted, shown);
            if (a->sandbox == "leaves")
                below = paragraph(canvas,
                                  "Laut Katalog verlässt dieser Emulator die Sandbox der Konsole.",
                                  card.x + 30.0f, below + 10.0f, card.w - 60.0f, kWarning, 2);
            // while it is deleted the field names the step it is in, which is no fault
            if (!a->error.empty())
                below = paragraph(canvas, a->error, card.x + 30.0f, below + 10.0f, card.w - 60.0f,
                                  a->state == "deleting" ? kMuted : kCritical, 2);
            // games or save games an update could not take over: where they are
            if (!a->left.empty() && !busy(*a))
                paragraph(canvas, "Eigene Dateien liegen noch in " + a->left + ".", card.x + 30.0f,
                          below + 10.0f, card.w - 60.0f, kWarning, 3);
            if (busy(*a))
                bar_.draw(canvas);
        }
        else
        {
            paragraph(
                canvas,
                "Spiele-Emulatoren und Spielemaschinen aus dem Katalog des ProsperoStore. "
                "Du lädst einen Emulator hier herunter, ShadowMountPlus legt seine Kachel an. "
                "Starten und löschen kannst du ihn auf dieser Seite.",
                card.x + 30.0f, card.y + 130.0f, card.w - 60.0f, kMuted, 5);
        }
        const float line_y = kBottom - 96.0f;
        list.line(card.x + 30.0f, line_y, card.x + card.w - 30.0f, line_y, 1.0f,
                  Color::rgb(0x3880ff, 0.18f));
        footer_lines(canvas, paint, status_line(), card.x + 30.0f, line_y + 40.0f, card.w - 60.0f,
                     21.0f, state_.offline ? kWarning : kMuted);
    }

    void draw_overlay(ui::Canvas &canvas) const override
    {
        menu_.draw(canvas);
        ask_.draw(canvas);
    }

    int hints(ui::Hint *out) const override
    {
        int n = 0;
        if (const EmuApp *a = focused())
        {
            if (busy(*a))
                out[n++] = {ui::Button::cross, "Abbrechen"};
            else if (startable(*a))
                out[n++] = {ui::Button::cross, "Starten"};
            else if (a->state == "none" || a->state == "error")
                out[n++] = {ui::Button::cross, "Herunterladen"};
            out[n++] = {ui::Button::square, "Aktionen"};
        }
        out[n++] = {ui::Button::triangle, "Mehr"};
        out[n++] = {ui::Button::l2, "Blättern", ui::Button::r2};
        return n;
    }

  private:
    const EmuApp *app_of(const ui::ListItem &item) const
    {
        if (item.header || item.tag < 0 || item.tag >= static_cast<int>(state_.apps.size()))
            return nullptr;
        return &state_.apps[static_cast<std::size_t>(item.tag)];
    }

    const EmuApp *focused() const
    {
        const int i = list_.focus();
        if (i < 0 || i >= static_cast<int>(list_.items().size()))
            return nullptr;
        return app_of(list_.items()[static_cast<std::size_t>(i)]);
    }

    // L2 / R2: a page of rows up or down; held, the steps go on and get faster.
    void jump(int direction, ui::Feedback &feedback)
    {
        const int count = static_cast<int>(list_.items().size());
        const int from = list_.focus();
        list_.set_focus(std::clamp(from + direction * kJumpRows, 0, std::max(count - 1, 0)), false);
        if (list_.focus() == from)
        {
            if (!jumps_.repeating())
                feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.4f);
            return;
        }
        if (const EmuApp *now = focused())
            focus_id_ = now->id;
        refresh_info();
        refresh_bar();
        feedback.play(audio::Cue::focus);
    }

    // The picture of the catalog; until it is there, a tile in a colour of the title with its first
    // letters.
    void draw_icon(ui::Canvas &canvas, const Rect &box, const EmuApp &a, float alpha) const
    {
        const CoverShown pic = covers().texture_of(emu_key(a.id));
        const float shown = pic.texture == 0 ? 0.0f : pic.alpha;
        if (shown < 1.0f)
        {
            canvas.list.rounded_rect(
                box, box.w * 0.22f,
                Color::rgb(0x2b4a9a).with_alpha(0.85f * alpha * (1.0f - shown)));
            std::string letters;
            for (const char c : a.name)
            {
                if (letters.size() >= 2)
                    break;
                if (c != ' ' && c != '-')
                    letters += c;
            }
            const float size = box.w * 0.34f;
            ui::text(canvas.list, canvas.fonts.semibold, letters, box.x + box.w * 0.5f,
                     box.y + box.h * 0.5f + size * 0.36f, size,
                     Color::rgb(0xffffff).with_alpha(alpha * (1.0f - shown)), gfx::Align::center);
        }
        if (shown > 0.0f)
            canvas.list.image(pic.texture, box, gfx::kFullUv,
                              Color{1.0f, 1.0f, 1.0f, shown * alpha}, box.w * 0.22f);
    }

    float paragraph(ui::Canvas &canvas, const std::string &text, float x, float y, float width,
                    Color ink, int max_lines) const
    {
        // the kit's paragraph ends a cut text with an ellipsis (it draws one line for 0, so not
        // then)
        if (max_lines <= 0)
            return y;
        return ui::paragraph(canvas.list, canvas.fonts.regular, text, x, y, 21.0f, width, 29.0f,
                             ink, max_lines);
    }

    bool unreadable() const
    {
        return !state_.loaded && (state_.offline || !state_.error.empty());
    }

    std::string status_line() const
    {
        // parts divided by " · ": the translator looks each one up
        if (!state_.loaded)
            return unreadable()
                       ? "Der Katalog ließ sich nicht lesen. · Unter „Mehr“ noch einmal lesen"
                       : "Der Katalog wird gelesen …";
        std::string s = "Neue Emulatoren: " + state_.place;
        if (state_.free_bytes != 0)
            s += " · " + format_bytes(state_.free_bytes) + " frei";
        if (state_.offline)
            return s + " · Katalog nicht erreichbar, der letzte wird gezeigt";
        return s + " · Katalog vom " + state_.catalog_date + " · Quelle: ProsperoStore";
    }

    // ---------------------------------------------------------------- menus

    void open_emu_menu(const EmuApp &a, ui::Feedback &feedback)
    {
        menu_id_ = a.id;
        menu_name_ = a.name;
        std::vector<ui::MenuItem> items;
        const auto add =
            [&](const std::string &label, int tag, bool disabled = false, bool danger = false)
        {
            ui::MenuItem m;
            m.label = label;
            m.tag = tag;
            m.disabled = disabled;
            m.danger = danger;
            items.push_back(m);
        };
        if (installed(a))
        {
            // not offered while there is no tile yet (or it goes): the menu opens on its first row,
            // which must do something
            if (startable(a) || a.state == "running")
                add("Starten", kEmuStart, a.state == "running");
            if (a.state == "update")
                add("Aktualisieren", kEmuUpdate);
            // only what lies in a folder is deleted here: a title installed as a package stays as
            // it is
            if (!a.path.empty() || a.state == "pending" || a.state == "deleting")
                add("Löschen", kEmuDelete, a.state == "running" || a.state == "deleting", true);
        }
        else if (busy(a))
            add("Abbrechen", kEmuCancel);
        else
            add("Herunterladen", kEmuLoad);
        menu_.set_items(items);
        menu_.open({kRightX, kTop + 10.0f, kRightW, 160.0f}, feedback);
    }

    void open_page_menu(ui::Feedback &feedback)
    {
        std::vector<ui::MenuItem> items;
        for (std::size_t i = 0; i < state_.places.size(); ++i)
        {
            const EmuPlace &p = state_.places[i];
            ui::MenuItem m;
            m.label = "Speicherort: " + p.name + " · " + format_bytes(p.free_bytes) + " frei";
            m.shortcut = p.name == state_.place ? "gewählt" : "";
            m.tag = kPagePlace + static_cast<int>(i);
            items.push_back(m);
        }
        ui::MenuItem sep;
        sep.separator = true;
        items.push_back(sep);
        ui::MenuItem refresh;
        refresh.label = "Katalog jetzt lesen";
        refresh.tag = kPageRefresh;
        items.push_back(refresh);
        menu_.set_items(items);
        menu_.open({kRightX, kTop + 10.0f, kRightW, 80.0f}, feedback);
    }

    void run(int tag, ui::Feedback &feedback)
    {
        feedback.play(audio::Cue::select);
        switch (tag)
        {
        case kEmuStart:
            source().emu_post("{\"action\":\"start\",\"id\":" + json_text(menu_id_) + "}");
            break;
        case kEmuLoad:
        case kEmuUpdate:
            source().emu_post("{\"action\":\"load\",\"id\":" + json_text(menu_id_) + "}");
            break;
        case kEmuCancel:
            source().emu_post("{\"action\":\"cancel\",\"id\":" + json_text(menu_id_) + "}");
            break;
        case kEmuDelete:
        {
            std::vector<std::string> names;
            // no size: the catalog knows the download, not what the person put into the folder
            // since
            names.push_back(DeleteAsk::line(menu_name_, std::string()));
            std::vector<std::string> notes;
            notes.push_back("Die Kachel verschwindet vom Startbildschirm.");
            notes.push_back("Der Ordner des Emulators geht weg, mit allem darin.");
            notes.push_back("Auch Spiele und Spielstände, die dort liegen.");
            notes.push_back("Was in anderen Ordnern liegt, bleibt.");
            ask_.open("Emulator löschen?", names, notes, feedback);
            break;
        }
        case kPageRefresh:
            source().emu_post("{\"action\":\"refresh\"}");
            break;
        default:
            if (tag >= kPagePlace && tag - kPagePlace < static_cast<int>(state_.places.size()))
                source().emu_post(
                    "{\"action\":\"place\",\"name\":" +
                    json_text(state_.places[static_cast<std::size_t>(tag - kPagePlace)].name) +
                    "}");
            break;
        }
    }

    // ---------------------------------------------------------------- list

    std::vector<ui::ListItem> items() const
    {
        std::vector<ui::ListItem> out;
        const auto section = [&](const char *title, bool loaded_ones)
        {
            bool first = true;
            for (std::size_t i = 0; i < state_.apps.size(); ++i)
            {
                const EmuApp &a = state_.apps[i];
                const bool mine = a.state != "none" && a.state != "error";
                if (mine != loaded_ones)
                    continue;
                if (first)
                {
                    ui::ListItem h;
                    h.title = title;
                    h.header = true;
                    h.tag = -1;
                    out.push_back(h);
                    first = false;
                }
                const StateText st = state_of(a);
                ui::ListItem item;
                item.title = a.name;
                // what lies on a drive says where (the version is in the details): with all three
                // the row was cut off
                item.subtitle = a.drive.empty() ? a.author + " · Version " + a.version
                                                : a.author + " · " + a.drive;
                item.value = format_bytes(a.size);
                item.badge = st.badge;
                if (a.sandbox == "leaves")
                {
                    item.chip = "Sandbox";
                    item.chip_color = kWarning;
                }
                item.tag = static_cast<int>(i);
                out.push_back(item);
            }
        };
        section("Auf der Konsole", true);
        section("Zum Herunterladen", false);
        if (out.empty())
        {
            ui::ListItem n;
            n.title = state_.loaded  ? "Der Katalog ist leer"
                      : unreadable() ? "Der Katalog ließ sich nicht lesen."
                                     : "Der Katalog wird gelesen …";
            n.disabled = true;
            n.tag = -1;
            out.push_back(n);
        }
        return out;
    }

    void rebuild()
    {
        std::vector<ui::ListItem> next = items();
        std::string key;
        for (const ui::ListItem &i : next)
            key += '\n' + i.title + '\t' + i.subtitle + '\t' + i.value + '\t' + i.badge;
        if (key != key_)
        {
            key_ = std::move(key);
            // the focus stays on the same emulator (by its title id): the rows carry an index that
            // shifts when the sections change
            int focus =
                std::clamp(list_.focus(), 0, std::max(static_cast<int>(next.size()) - 1, 0));
            if (!focus_id_.empty())
                for (std::size_t i = 0; i < next.size(); ++i)
                {
                    const EmuApp *a = app_of(next[i]);
                    if (a != nullptr && a->id == focus_id_)
                    {
                        focus = static_cast<int>(i);
                        break;
                    }
                }
            list_.set_items(next);
            list_.set_focus(focus);
            if (const EmuApp *a = focused())
                focus_id_ = a->id;
        }
        refresh_info();
        refresh_bar();
    }

    // The bar of the focused emulator: how much of it is on the drive. The words of the state stand
    // above it already.
    void refresh_bar()
    {
        const EmuApp *a = focused();
        if (a == nullptr || !busy(*a))
            return;
        bar_.style.status = ui::Status::accent;
        const float done = std::clamp(a->progress, 0.0f, 1.0f);
        bar_.label = format_bytes(static_cast<std::uint64_t>(static_cast<double>(a->size) * done)) +
                     " von " + format_bytes(a->size);
        bar_.set_value(done);
    }

    void refresh_info()
    {
        std::vector<ui::DetailItem> rows;
        if (const EmuApp *a = focused())
        {
            rows.push_back({"Titel-ID", a->title_id.empty() ? a->id : a->title_id});
            rows.push_back({"Entwickler", a->author});
            rows.push_back({"Katalog", a->version});
            rows.push_back({"Geladen", a->installed_version.empty() ? "-" : a->installed_version});
            rows.push_back({"Größe", format_bytes(a->size)});
            rows.push_back({"Laufwerk", a->drive.empty() ? "-" : a->drive});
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
    ui::ProgressBar bar_;
    ui::Menu menu_;
    DeleteAsk ask_;
    EmuState state_;
    std::string key_;
    std::string focus_id_;
    std::string info_key_ = "\x01";
    std::string menu_id_;
    std::string menu_name_;
    HeldStep jumps_; // L2 / R2
    float dt_ = 0.0f;
};

} // namespace

std::unique_ptr<Page> make_emulators_page()
{
    return std::make_unique<EmulatorsPage>();
}

} // namespace hui::ps5cc
