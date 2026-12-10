// ps5cc - The Speicher page (System): the console's drives, and a USB drive ejected safely.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later
//
// As the drives on the web app's System page: each with its free space; ✕ on a USB drive ejects it
// through ShadowMountPlus (1.7beta10), or, when none runs, the app asks the console itself
// (03.12.2026, the same checks). The app itself refuses while one of its jobs runs or
// PS4Mount plays games from the drive (src/usbeject.c), and says why; nothing is asked twice
// (user, 27.10.2026). Under the drives: the pictures
// behind the areas (the cover and metadata folder is always on and no longer shown,
// user 11.11.2026), folded in until the X button opens them (moved from Kühlung → Einstellungen,
// user 29.10.2026). Each part has its own title.

#include "ps5cc/backdrops.hpp"
#include "ps5cc/delete_ask.hpp"
#include "ps5cc/look.hpp"
#include "ps5cc/pages.hpp"
#include "third_party/cjson/cJSON.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace hui::ps5cc
{

namespace
{

using gfx::Color;
using gfx::Rect;

constexpr int kBgToggle = 1100; // the row that folds the pictures in and out
constexpr int kBgArea = 1101;   // + area
constexpr const char *kAreaLabels[kBackdropAreas] = {
    "Kühlung", "Spiele", "Dateimanager", "Payloads", "System", "Profil", "Protokoll"};
constexpr const char *kModeLabels[3] = {"Standard", "Eigenes Bild", "Aus"};

class StoragePage final : public Page
{
  public:
    void init(const ui::Theme &theme) override
    {
        theme_ = theme;
        list_.style.theme = theme;
        list_.style.panel = true;
        list_.style.row_height = 96.0f;
        list_.style.title_size = 26.0f;
        list_.style.subtitle_size = 19.0f;
        list_.style.value_size = 21.0f;
        list_.style.highlight.kind = ui::HighlightKind::bar;
        list_.style.badge_column = true;
        list_.style.header_rule = true;
        list_.style.value_width = 80.0f; // the badges line up
        list_.set_bounds({kLeftX, kTop + 10.0f, kLeftW, kBottom - kTop - 10.0f});

        info_.style.theme = theme;
        info_.style.panel = false;
        info_.style.label_size = 20.0f;
        info_.style.value_size = 21.0f;
        info_.style.row_height = 40.0f;
        info_.style.max_lines = 1;
        info_.set_bounds({kRightX + 30.0f, kTop + 130.0f, kRightW - 60.0f, 220.0f});
        ask_.init(theme);
    }

    bool modal() const override
    {
        return ask_.is_open();
    }

    void draw_overlay(ui::Canvas &canvas) const override
    {
        ask_.draw(canvas);
    }

    void absorb(const Snapshot &data) override
    {
        volumes_ = data.volumes;
        loaded_ = data.volumes_loaded;
        eject_ = data.usb_eject;
        if (data.backdrops_loaded)
        {
            for (const BackdropSetting &b : data.backdrops)
            {
                const int area = backdrop_area(b.id);
                if (area < 0)
                    continue;
                const auto a = static_cast<std::size_t>(area);
                bg_custom_[a] = b.custom;
                // a choice made here holds until the app reports it, so the row does not jump back
                // meanwhile
                const int mode = b.mode == BackdropMode::custom ? 1
                                 : b.mode == BackdropMode::off  ? 2
                                                                : 0;
                // ... but not for ever: a choice the app refused or never got is given up, and
                // the row shows what holds (audit 04.12.2026)
                if (bg_wanted_[a] >= 0 && clock_ > bg_until_[a])
                    bg_wanted_[a] = -1;
                if (bg_wanted_[a] < 0 || bg_wanted_[a] == mode)
                {
                    bg_wanted_[a] = -1;
                    bg_mode_[a] = mode;
                }
            }
            bg_loaded_ = true;
        }
        rebuild();
    }

    void enter() override
    {
        list_.enter();
    }

    void handle(const InputFrame &input, ui::Feedback &feedback) override
    {
        if (ask_.is_open())
        {
            // only "Löschen" in the question deletes the picture
            if (ask_.handle(input, feedback) && ask_area_ >= 0)
                source().delete_backdrop(backdrop_name(ask_area_));
            return;
        }
        // □ on an area with an own picture: that picture deleted, after the question (as the
        // browser's "Löschen"; review of 21.11.2026)
        if (input.is_pressed(Action::west))
        {
            const int tag = focused_tag();
            if (tag >= kBgArea && tag < kBgArea + kBackdropAreas &&
                bg_custom_[static_cast<std::size_t>(tag - kBgArea)])
            {
                ask_area_ = tag - kBgArea;
                ask_.open("Bild löschen?",
                          {DeleteAsk::line(kAreaLabels[ask_area_], "eigenes Hintergrundbild")},
                          {"Der Bereich zeigt danach wieder das Standardbild."}, feedback);
                return;
            }
        }
        const int before = list_.focus();
        const ui::Event event = list_.handle(input, feedback);
        if (list_.focus() != before)
            refresh_info();
        if (event != ui::Event::activated)
            return;
        const int tag = focused_tag();
        if (tag == kBgToggle)
        {
            feedback.play(audio::Cue::select);
            bg_open_ = !bg_open_;
            rebuild();
            return;
        }
        if (tag >= kBgArea && tag < kBgArea + kBackdropAreas)
        {
            const auto a = static_cast<std::size_t>(tag - kBgArea);
            // Standard -> Eigenes Bild -> Aus, round; without an uploaded picture "Eigenes Bild" is
            // left out
            int next = (bg_mode_[a] + 1) % 3;
            if (next == 1 && !bg_custom_[a])
                next = 2;
            feedback.play(audio::Cue::select);
            bg_mode_[a] = next;
            bg_wanted_[a] = next;
            bg_until_[a] = clock_ + 8.0f;
            source().set_backdrop(backdrop_name(tag - kBgArea), next == 1 ? BackdropMode::custom
                                                                : next == 2
                                                                    ? BackdropMode::off
                                                                    : BackdropMode::standard);
            rebuild();
            return;
        }
        const Volume *v = focused();
        if (v != nullptr && can_rearm(*v))
        {
            // blocked after an eject that did not come back: X allows it again (in the browser:
            // System -> Speicherplatz)
            feedback.play(audio::Cue::select);
            source().usb_eject_rearm();
            return;
        }
        if (v == nullptr || !can_eject(*v))
        {
            feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.6f);
            return;
        }
        feedback.play(audio::Cue::select);
        source().usb_eject(v->path);
    }

    void update(float dt) override
    {
        clock_ += dt;
        list_.update(dt);
        info_.update(dt);
        ask_.update(dt);
    }

    void draw(ui::Canvas &canvas) const override
    {
        list_.draw(canvas);
        gfx::DrawList &list = canvas.list;
        const ui::Fonts &fonts = canvas.fonts;
        const Rect card{kRightX, kTop + 10.0f, kRightW, kBottom - kTop - 10.0f};
        ui::Painter paint(list, fonts, theme_);
        paint.panel(card);
        const Volume *v = focused();
        const int tag = focused_tag();
        if (tag == kBgToggle || (tag >= kBgArea && tag < kBgArea + kBackdropAreas))
        {
            ui::text(list, fonts.display, "Hintergrundbilder", card.x + 30.0f, card.y + 66.0f,
                     32.0f, kInk);
            const float y0 =
                paragraph(canvas,
                          "Das Bild hinter jedem Bereich der App. Die X-Taste wechselt zwischen "
                          "Standard, Eigenes Bild und Aus (ein schlichter Verlauf).",
                          card.x + 30.0f, card.y + 130.0f, card.w - 60.0f, kInk, 6);
            paragraph(canvas,
                      "Eigene Bilder lädst du in der Browser-App hoch, die du von hier öffnest "
                      "(Options → Weboberfläche im Browser öffnen): System → Hintergründe der "
                      "Vollbild-App. Nur so erscheint dieser Bereich dort. Ohne hochgeladenes "
                      "Bild wird „Eigenes Bild“ übersprungen.",
                      card.x + 30.0f, y0 + 24.0f, card.w - 60.0f, kMuted, 6);
            return;
        }
        ui::text(list, fonts.display,
                 ui::fit_label(paint, v != nullptr ? v->label : "Speicher", 32.0f, card.w - 60.0f),
                 card.x + 30.0f, card.y + 66.0f, 32.0f, kInk);
        float y = card.y + 360.0f;
        if (v != nullptr)
        {
            // how full: a bar under the name, as the web app's
            const float frac =
                v->total_bytes > 0
                    ? static_cast<float>(static_cast<double>(v->used_bytes) / v->total_bytes)
                    : 0.0f;
            const Rect bar{card.x + 30.0f, card.y + 92.0f, card.w - 60.0f, 10.0f};
            list.rounded_rect(bar, 5.0f, Color::rgb(0x3880ff, 0.18f));
            list.rounded_rect({bar.x, bar.y, bar.w * std::clamp(frac, 0.0f, 1.0f), bar.h}, 5.0f,
                              frac >= 0.92f  ? kCritical
                              : frac >= 0.8f ? kWarning
                                             : kBlue);
            info_.draw(canvas);
            const char *about =
                v->ejectable    ? (eject_.available ? "Die X-Taste wirft das Laufwerk sicher aus. "
                                                      "Solange ein Auftrag der App läuft (Kopieren, "
                                                      "Konvertieren, Sichern, Dateimanager …) oder "
                                                      "PS4Mount Spiele davon spielt, lehnt die App "
                                                      "ab und sagt, was noch läuft."
                                                    : "ShadowMountPlus läuft, ist aber älter als "
                                                      "1.7beta10 oder antwortet nicht. "
                                                      "Aktualisieren oder beenden: Ohne "
                                                      "ShadowMountPlus wirft die App selbst aus.")
                : can_rearm(*v) ? "Auswerfen ist gesperrt: Beim letzten Auswerfen ist die Konsole "
                                  "oder die App abgestürzt. Die X-Taste erlaubt es wieder. "
                                  "Sicherer: die Konsole ganz ausschalten und das Laufwerk "
                                  "danach abziehen."
                                : "Dieses Laufwerk lässt sich nicht auswerfen.";
            y = paragraph(canvas, about, card.x + 30.0f, y, card.w - 60.0f,
                          v->ejectable ? kInk : kMuted, 6);
        }
        // the last eject, until the next one: what happened
        if (!eject_.state.empty() && !eject_.message.empty())
        {
            const Color ink = eject_.state == "done"      ? kGood
                              : eject_.state == "running" ? kWarning
                                                          : kCritical;
            paragraph(canvas, eject_.message, card.x + 30.0f, std::max(y + 30.0f, card.y + 600.0f),
                      card.w - 60.0f, ink, 7);
        }
    }

    int hints(ui::Hint *out) const override
    {
        int n = 0;
        const int tag = focused_tag();
        if (tag == kBgToggle)
            out[n++] = {ui::Button::cross, bg_open_ ? "Zuklappen" : "Aufklappen"};
        else if (tag >= kBgArea && tag < kBgArea + kBackdropAreas)
        {
            out[n++] = {ui::Button::cross, "Wechseln"};
            if (bg_custom_[static_cast<std::size_t>(tag - kBgArea)])
                out[n++] = {ui::Button::square, "Bild löschen"};
        }
        else if (const Volume *v = focused(); v != nullptr && can_eject(*v))
            out[n++] = {ui::Button::cross, "Auswerfen"};
        else if (v != nullptr && can_rearm(*v))
            out[n++] = {ui::Button::cross, "Wieder erlauben"};
        return n;
    }

  private:
    DeleteAsk ask_;     // asked before an area's own picture is deleted
    int ask_area_ = -1; // the area the question is about

    bool can_eject(const Volume &v) const
    {
        return v.ejectable && eject_.available && !eject_.running;
    }

    // a USB drive (usb0..usb7, ext0) while ejecting is blocked: X allows it again; the internal
    // storage never shows this
    bool can_rearm(const Volume &v) const
    {
        return eject_.blocked && (v.path.rfind("/mnt/usb", 0) == 0 || v.path == "/mnt/ext0");
    }

    int focused_tag() const
    {
        const int i = list_.focus();
        if (i < 0 || i >= static_cast<int>(list_.items().size()))
            return -1;
        return list_.items()[static_cast<std::size_t>(i)].tag;
    }

    const Volume *focused() const
    {
        const int tag = focused_tag();
        if (tag < 0 || tag >= static_cast<int>(volumes_.size()))
            return nullptr;
        return &volumes_[static_cast<std::size_t>(tag)];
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

    std::vector<ui::ListItem> items() const
    {
        std::vector<ui::ListItem> out;
        out.push_back(header("LAUFWERKE"));
        if (!loaded_)
        {
            ui::ListItem n;
            n.title = "Wird gelesen …";
            n.disabled = true;
            n.tag = -1;
            out.push_back(n);
        }
        for (std::size_t i = 0; loaded_ && i < volumes_.size(); ++i)
            out.push_back(volume_item(i));
        if (loaded_ && volumes_.empty())
        {
            ui::ListItem n;
            n.title = "Keine Laufwerke lesbar";
            n.disabled = true;
            n.tag = -1;
            out.push_back(n);
        }
        out.push_back(header("HINTERGRUNDBILDER"));
        ui::ListItem fold;
        fold.title = "Hintergrundbilder der Bereiche";
        int own = 0;
        for (const bool c : bg_custom_)
            own += c ? 1 : 0;
        fold.subtitle = std::to_string(kBackdropAreas) + " Bereiche · " +
                        (own == 0   ? std::string("kein eigenes Bild")
                         : own == 1 ? std::string("1 eigenes Bild")
                                    : std::to_string(own) + " eigene Bilder");
        fold.tag = kBgToggle;
        out.push_back(fold);
        for (int i = 0; bg_open_ && i < kBackdropAreas; ++i)
        {
            const auto a = static_cast<std::size_t>(i);
            ui::ListItem item;
            item.title = kAreaLabels[i];
            item.subtitle = bg_custom_[a] ? "Ein eigenes Bild ist hochgeladen."
                                          : "Kein eigenes Bild hochgeladen.";
            item.value = bg_loaded_ ? kModeLabels[std::clamp(bg_mode_[a], 0, 2)] : "…";
            item.tag = kBgArea + i;
            out.push_back(item);
        }
        return out;
    }

    static ui::ListItem header(const char *title)
    {
        ui::ListItem h;
        h.title = title;
        h.header = true;
        h.tag = -1;
        return h;
    }

    ui::ListItem volume_item(std::size_t i) const
    {
        {
            const Volume &v = volumes_[i];
            ui::ListItem item;
            item.title = v.label;
            item.subtitle = format_bytes(v.free_bytes) + " frei von " +
                            format_bytes(v.total_bytes) + " · " + v.path;
            const int pct = v.total_bytes > 0
                                ? static_cast<int>(100.0 * static_cast<double>(v.used_bytes) /
                                                       static_cast<double>(v.total_bytes) +
                                                   0.5)
                                : 0;
            item.value = std::to_string(pct) + " %";
            if (eject_.running && eject_.mount == v.path)
                item.badge = "WIRD AUSGEWORFEN";
            else if (v.ejectable)
                item.badge = "USB";
            item.tag = static_cast<int>(i);
            return item;
        }
    }

    // Rebuilt only when what the list shows changed: a refill restarts its animation.
    void rebuild()
    {
        std::vector<ui::ListItem> next = items();
        std::string key;
        for (const ui::ListItem &i : next)
            key += '\n' + i.title + '\t' + i.subtitle + '\t' + i.value + '\t' + i.badge;
        if (key != key_)
        {
            key_ = std::move(key);
            const int focus = refocus(list_, next);
            list_.set_items(next);
            list_.set_focus(focus);
        }
        refresh_info();
    }

    void refresh_info()
    {
        std::vector<ui::DetailItem> rows;
        if (const Volume *v = focused())
        {
            rows.push_back({"Ordner", v->path});
            rows.back().middle = true; // a path: its end tells it apart
            rows.push_back({"Belegt", format_bytes(v->used_bytes)});
            rows.push_back({"Frei", format_bytes(v->free_bytes)});
            rows.push_back({"Gesamt", format_bytes(v->total_bytes)});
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
    std::string key_;
    std::string info_key_ = "\x01";
    std::vector<Volume> volumes_;
    bool loaded_ = false;
    UsbEject eject_;
    bool bg_open_ = false;
    bool bg_loaded_ = false;
    std::array<bool, kBackdropAreas> bg_custom_{};
    std::array<int, kBackdropAreas> bg_mode_{};
    std::array<int, kBackdropAreas> bg_wanted_{-1, -1, -1, -1, -1, -1, -1};
    std::array<float, kBackdropAreas> bg_until_{}; // clock_ until which bg_wanted_ holds
    float clock_ = 0.0f;
};

} // namespace

std::unique_ptr<Page> make_storage_page()
{
    return std::make_unique<StoragePage>();
}

} // namespace hui::ps5cc
