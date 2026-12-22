// ps5cc - The Pakete page (Spiele → Pakete): the packages the console app found, installing them,
// the queue.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later
//
// As the web app's Pakete tab: ✕ installs the package in focus at once (the console app checks
// everything again and says no in words when something is in the way), □ puts it into the queue or
// takes it out, △ opens the rest (search again, start or stop the queue, cancel the install, split
// the package into parts: the drive, then the size of a part). Sending one from the PC stays in the
// web app.

#include "ps5cc/covers.hpp"
#include "ps5cc/look.hpp"
#include "ps5cc/pages.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <string>
#include <vector>

namespace hui::ps5cc
{

int install_percent(const PackageInstall &j)
{
    if (j.state == "preparing" || j.state == "starting")
        return j.index_total > 0.0
                   ? std::min(99, static_cast<int>(j.index_read * 100.0 / j.index_total))
                   : -1;
    return j.bytes_total > 0.0 ? j.percent : -1;
}

namespace
{

using gfx::Color;
using gfx::Rect;

// Where the card's lower part (queue, install, search) starts: under the details, above the toasts
// in the corner.
constexpr float kStatusY = kTop + 470.0f;

enum MenuTag
{
    kScan = 1,
    kQueueGo,
    kInstallCancel,
    kQueueRetry,
    kQueueClear,
    kQueueClearAll,
    kQueueTitle,
    kSplit,
    kSplitCancel,
    kDriveBase = 100, // + index into the drives
    kSizeBase = 200,  // + index into kSizes
};

// The numbers of a version ("01.002.000" -> 1, 2, 0), to sort a title's updates.
std::vector<int> version_numbers(const std::string &version)
{
    std::vector<int> out = {0};
    for (const char c : version)
    {
        if (c == '.')
            out.push_back(0);
        else if (c >= '0' && c <= '9' && out.back() < 100000000)
            out.back() = out.back() * 10 + (c - '0');
    }
    return out;
}

// The part sizes the web app offers, in MB.
struct PartSize
{
    int mb;
    const char *label;
};
constexpr PartSize kSizes[] = {
    {4095, "4 GB · FAT32-Stick"},
    {23552, "23 GB · Blu-ray 25 GB"},
    {47104, "46 GB · Blu-ray 50 GB"},
    {1024, "1 GB"},
    {2048, "2 GB"},
    {8192, "8 GB"},
    {16384, "16 GB"},
};

const char *split_state(const PackageSplit &j)
{
    if (j.state == "splitting")
        return "wird aufgeteilt";
    if (j.state == "verifying")
        return "wird geprüft";
    if (j.state == "done")
        return "aufgeteilt";
    if (j.state == "failed")
        return "Aufteilen gescheitert";
    if (j.state == "cancelled")
        return "Aufteilen abgebrochen";
    return "";
}

const char *kind_label(const std::string &kind)
{
    if (kind == "update")
        return "Update";
    if (kind == "dlc")
        return "Zusatzinhalt";
    return "Spiel";
}

const char *plat_label(int plat)
{
    return plat == 5 ? "PS5" : plat == 4 ? "PS4" : "unbekannt";
}

const char *queue_badge(const std::string &state)
{
    if (state == "waiting")
        return "WARTET";
    if (state == "running")
        return "LÄUFT";
    if (state == "done")
        return "FERTIG";
    if (state == "failed" || state == "skipped" || state == "cancelled")
        return "FEHLER";
    return "";
}

const char *install_state(const PackageInstall &j)
{
    if (j.cancelling)
        return "wird abgebrochen …";
    if (j.state == "starting" && j.index_total > 0.0)
        return "wird eingelesen";
    if (j.state == "preparing" || j.state == "starting")
        return "wird vorbereitet …";
    if (j.state == "installing")
        return "wird installiert";
    if (j.state == "finishing")
        return "wird abgeschlossen …";
    if (j.state == "done")
        return j.verified ? "installiert" : "fertig, nicht bestätigt";
    if (j.state == "failed")
        return "gescheitert";
    if (j.state == "cancelled")
        return "abgebrochen";
    return "";
}

std::string remain_text(int seconds)
{
    if (seconds < 0)
        return {};
    if (seconds < 60)
        return "noch " + std::to_string(std::max(seconds, 1)) + " s";
    return "noch " + std::to_string((seconds + 30) / 60) + " min";
}

class PackagesPage final : public Page
{
  public:
    void init(const ui::Theme &theme) override
    {
        theme_ = theme;
        list_.style.theme = theme;
        list_.style.panel = true;
        list_.style.header_rule = true; // title and line, as the forms (user, 29.10.2026)
        list_.style.row_height = 80.0f;
        list_.style.title_size = 24.0f;
        list_.style.subtitle_size = 18.0f;
        list_.style.value_size = 20.0f;
        list_.style.header_size = 18.0f;
        list_.style.highlight.kind = ui::HighlightKind::bar;
        list_.style.badge_column = true;
        list_.style.value_width = 130.0f; // the badges line up
        list_.style.leading_width = 76.0f;
        list_.leading =
            [this](ui::Canvas &canvas, const Rect &row, const ui::ListItem &item, int, float)
        {
            const Package *p = package_of(item);
            if (p == nullptr)
                return;
            const float side = std::min(56.0f, row.h - 20.0f);
            draw_icon(canvas, {row.x + 16.0f, row.y + (row.h - side) * 0.5f, side, side}, *p);
        };
        list_.set_bounds({kLeftX, kTop + 10.0f, kLeftW, kBottom - kTop - 10.0f});

        info_.style.theme = theme;
        info_.style.panel = false;
        info_.style.label_size = 20.0f;
        info_.style.value_size = 21.0f;
        info_.style.row_height = 40.0f;
        info_.style.max_lines = 1;
        info_.set_bounds({kRightX + 30.0f, kTop + 170.0f, kRightW - 60.0f, 300.0f});

        bar_.style.theme = theme;
        bar_.style.height = 14.0f;
        bar_.style.sheen = true;
        bar_.style.text_size = 20.0f;
        bar_.style.percent_space = true;
        bar_.set_bounds({kRightX + 30.0f, kStatusY + 62.0f, kRightW - 60.0f, 48.0f});

        split_bar_.style = bar_.style;
        split_bar_.set_bounds(bar_.bounds());

        menu_.style.theme = solid_theme(theme);
        menu_.style.width = 520.0f;
        menu_.style.scrim = 0.35f;
        menu_.set_bounds({kMargin, 40.0f, 1824.0f - kMargin, 920.0f});
    }

    void absorb(const Snapshot &data) override
    {
        packages_ = data.packages;
        scan_ = data.package_scan;
        job_ = data.package_install;
        queue_ = data.package_queue;
        drives_ = data.package_drives;
        split_ = data.package_split;
        rebuild();
        split_bar_.style.mode = ui::ProgressMode::determinate;
        split_bar_.style.percent = true;
        split_bar_.style.status = split_.state == "failed"      ? ui::Status::danger
                                  : split_.state == "cancelled" ? ui::Status::warning
                                  : split_.active               ? ui::Status::accent
                                                                : ui::Status::success;
        std::string split_label = "„" + split_.name + "“ " + split_state(split_);
        if (split_.active && split_.parts > 0)
            split_label += " · Teil " + std::to_string(std::max(split_.part, 1)) + " von " +
                           std::to_string(split_.parts);
        split_bar_.label = split_label;
        split_bar_.set_value(std::clamp(static_cast<float>(split_.percent) / 100.0f, 0.0f, 1.0f));
        const int percent = install_percent(job_);
        const bool known = percent >= 0;
        bar_.style.mode =
            job_.active && !known ? ui::ProgressMode::indeterminate : ui::ProgressMode::determinate;
        bar_.style.percent = known;
        bar_.style.status =
            job_.state == "failed"      ? ui::Status::danger
            : job_.state == "cancelled" ? ui::Status::warning
            : job_.active               ? ui::Status::accent
            : job_.state == "done" && !job_.verified
                ? ui::Status::warning // done, but the console did not confirm the end
                : ui::Status::success;
        // the state through the dictionary on its own: joined to the game's name it matched no
        // entry (review of 21.11.2026)
        std::string label =
            "„" + job_.name + "“ " + std::string(gfx::filter_text(install_state(job_)));
        const std::string remain = job_.active ? remain_text(job_.remain_s) : std::string();
        if (job_.state == "starting" && job_.index_total > 0.0 && !job_.cancelling)
            label +=
                " · " + format_bytes(job_.index_read) + " von " + format_bytes(job_.index_total);
        if (!remain.empty())
            label += " · " + remain;
        // no network: the console reads the package itself and shows how far it is only in its own
        // notifications (pkginstall.c, 30.11.2026); said in the line below the bar (draw), which
        // stays empty while the job runs: at the bar it was cut off (audit 30.11.2026 abends)
        bar_.label = label;
        bar_.set_value(known ? std::clamp(static_cast<float>(percent) / 100.0f, 0.0f, 1.0f)
                             : (job_.state == "done" ? 1.0f : 0.0f));
    }

    void enter() override
    {
        list_.enter();
    }

    bool modal() const override
    {
        return menu_.is_open();
    }

    void handle(const InputFrame &input, ui::Feedback &feedback) override
    {
        if (menu_.is_open())
        {
            if (menu_.handle(input, feedback) == ui::Event::activated)
                run(menu_.items()[static_cast<std::size_t>(menu_.focus())].tag, feedback);
            return;
        }
        const int before = list_.focus();
        const ui::Event event = list_.handle(input, feedback);
        if (list_.focus() != before)
        {
            remember_focus();
            refresh_info();
        }
        const Package *p = focused();
        if (event == ui::Event::activated)
        {
            if (p == nullptr || job_.active)
            {
                feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.6f);
                return;
            }
            feedback.play(audio::Cue::select);
            source().package_action("install", p->id);
            return;
        }
        if (input.is_pressed(Action::west))
        {
            if (p == nullptr)
            {
                feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.6f);
                return;
            }
            const PackageQueueItem *q = queued(p->id);
            if (q != nullptr && q->state == "running")
            {
                feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.6f);
                return;
            }
            feedback.play(audio::Cue::select);
            source().package_action(
                q != nullptr && q->state == "waiting" ? "queue_remove" : "queue_add", p->id);
            return;
        }
        if (input.is_pressed(Action::north))
            open_menu(feedback);
    }

    void update(float dt) override
    {
        list_.update(dt);
        info_.update(dt);
        bar_.update(dt);
        split_bar_.update(dt);
        menu_.update(dt);
        // The worker fetches the picture in focus before the others.
        if (const Package *p = focused())
            covers().prefer(package_key(p->id));
    }

    void draw(ui::Canvas &canvas) const override
    {
        list_.draw(canvas);

        gfx::DrawList &list = canvas.list;
        const ui::Fonts &fonts = canvas.fonts;
        const Rect card{kRightX, kTop + 10.0f, kRightW, kBottom - kTop - 10.0f};
        ui::Painter paint(list, fonts, theme_);
        paint.panel(card);

        const Package *p = focused();
        float title_w = card.w - 60.0f;
        if (p != nullptr)
        {
            draw_icon(canvas, {card.x + card.w - 30.0f - 96.0f, card.y + 30.0f, 96.0f, 96.0f}, *p);
            title_w -= 116.0f;
        }
        const std::string title = p != nullptr ? p->name : "Pakete";
        float y = card.y + 66.0f;
        int lines = 0;
        for (const std::string &line : fonts.display.font->wrap(title, 32.0f, title_w))
        {
            if (++lines > 2)
                break;
            ui::text(list, fonts.display, line, card.x + 30.0f, y, 32.0f, kInk);
            y += 42.0f;
        }
        if (p == nullptr)
        {
            float ty = card.y + 120.0f;
            for (const std::string &line :
                 fonts.regular.font->wrap("Pakete (.pkg) auf USB-Speichern, M.2 und in /data/pkg. "
                                          "Vom PC senden geht in der Browser-App.",
                                          21.0f, card.w - 60.0f))
            {
                ui::text(list, fonts.regular, line, card.x + 30.0f, ty, 21.0f, kMuted);
                ty += 29.0f;
            }
        }
        else
        {
            info_.draw(canvas);
        }

        // The bottom of the card: the install that runs (or the last one), the queue, a search.
        const float line_y = kStatusY;
        list.line(card.x + 30.0f, line_y, card.x + card.w - 30.0f, line_y, 1.0f,
                  Color::rgb(0x3880ff, 0.18f));
        // a halt names the app's whole refusal: fitted to the card (audit 30.11.2026 abends)
        ui::text(list, fonts.semibold, ui::fit_label(paint, queue_line(), 21.0f, card.w - 60.0f),
                 card.x + 30.0f, line_y + 38.0f, 21.0f, queue_.halted ? kWarning : kMuted);
        if (showing_split())
        {
            split_bar_.draw(canvas);
            const std::string why = !split_.error.empty() ? split_.error : split_.note;
            if (!why.empty() && !split_.active)
                reason(canvas, paint, why, card, split_.state == "failed" ? kCritical : kMuted);
        }
        else if (job_.state != "idle")
        {
            bar_.draw(canvas);
            const std::string why = !job_.error.empty() ? job_.error : job_.note;
            if (!why.empty() && !job_.active)
                reason(canvas, paint, why, card, job_.state == "failed" ? kCritical : kMuted);
            else if (job_.active && job_.direct && !(job_.bytes_total > 0.0 && job_.percent >= 0))
                reason(canvas, paint, "Den Fortschritt zeigen die Benachrichtigungen der PS5.",
                       card, kMuted);
        }
        else if (scan_.scanning)
        {
            std::string text = "Die Suche läuft … " + std::to_string(scan_.parsed) + " gelesen";
            ui::text(list, fonts.regular, text, card.x + 30.0f, kStatusY + 100.0f, 21.0f, kBlue);
        }
    }

    void draw_overlay(ui::Canvas &canvas) const override
    {
        menu_.draw(canvas);
    }

    int hints(ui::Hint *out) const override
    {
        int n = 0;
        const Package *p = focused();
        if (p != nullptr && !job_.active)
            out[n++] = {ui::Button::cross, "Installieren"};
        if (p != nullptr)
        {
            const PackageQueueItem *q = queued(p->id);
            out[n++] = {ui::Button::square, q != nullptr && q->state == "waiting"
                                                ? "Aus der Warteschlange"
                                                : "In die Warteschlange"};
        }
        out[n++] = {ui::Button::triangle, "Mehr"};
        return n;
    }

  private:
    const Package *package_of(const ui::ListItem &item) const
    {
        if (item.header || item.tag < 0 || item.tag >= static_cast<int>(packages_.size()))
            return nullptr;
        return &packages_[static_cast<std::size_t>(item.tag)];
    }

    const Package *focused() const
    {
        const int i = list_.focus();
        if (i < 0 || i >= static_cast<int>(list_.items().size()))
            return nullptr;
        return package_of(list_.items()[static_cast<std::size_t>(i)]);
    }

    // What names a package from one search to the next: its ids are new with every search, where
    // it lies is not.
    static std::string row_key(const Package &p)
    {
        return p.drive + '\n' + p.file + '\n' + p.content_id;
    }

    void remember_focus()
    {
        const Package *p = focused();
        focus_key_ = p != nullptr ? row_key(*p) : std::string();
    }

    // The newest entry of the queue for a package (an old finished one stays listed until it is
    // cleared).
    const PackageQueueItem *queued(const std::string &id) const
    {
        const PackageQueueItem *found = nullptr;
        for (const PackageQueueItem &q : queue_.items)
        {
            if (q.id == id)
                found = &q;
        }
        return found;
    }

    // The package's own picture once it is loaded, a tile with its kind until then or without one.
    void draw_icon(ui::Canvas &canvas, const Rect &box, const Package &p) const
    {
        const CoverShown pic = p.has_icon ? covers().texture_of(package_key(p.id)) : CoverShown{};
        const float shown = pic.texture == 0 ? 0.0f : pic.alpha;
        if (shown < 1.0f)
        {
            const Color tint = p.kind == "update" ? Color::rgb(0x168f68)
                               : p.kind == "dlc"  ? Color::rgb(0x7f56d9)
                               : p.plat == 4      ? Color::rgb(0x2f5fb3)
                                                  : Color::rgb(0x3880ff);
            canvas.list.rounded_rect(box, box.w * 0.22f, tint.with_alpha(0.85f * (1.0f - shown)));
            const char *mark = p.kind == "update" ? "UP"
                               : p.kind == "dlc"  ? "DLC"
                               : p.plat == 4      ? "P4"
                                                  : "P5";
            const float size = box.w * 0.34f;
            ui::text(canvas.list, canvas.fonts.semibold, mark, box.x + box.w * 0.5f,
                     box.y + box.h * 0.5f + size * 0.36f, size,
                     Color::rgb(0xffffff).with_alpha(1.0f - shown), gfx::Align::center);
        }
        if (shown > 0.0f)
            canvas.list.image(pic.texture, box, gfx::kFullUv, Color{1.0f, 1.0f, 1.0f, shown},
                              box.w * 0.22f);
    }

    // The split shows in the card's bottom while it runs, and afterwards as long as no install
    // has anything to say.
    bool showing_split() const
    {
        return split_.active || (split_.state != "idle" && job_.state == "idle");
    }

    // The packages of a package's title in the order of their installation, as the web app's button
    // "Alle … Pakete dieses Titels in die Warteschlange": the game, then the updates (the older
    // first), then the add-ons. Empty with fewer than two complete ones, or when all of them wait
    // already.
    std::vector<std::string> title_group(const Package &p) const
    {
        const auto order = [](const Package &k)
        {
            return k.kind == "base" ? 0 : k.kind == "update" ? 1 : k.kind == "dlc" ? 2 : 3;
        };
        std::vector<const Package *> all;
        bool some_left = false;
        if (!p.title_id.empty() && p.title_id != "UNKNOWN")
        {
            for (const Package &k : packages_)
            {
                if (k.title_id != p.title_id || k.parts_found < k.parts_total || order(k) > 2)
                    continue;
                all.push_back(&k);
                const PackageQueueItem *q = queued(k.id);
                some_left =
                    some_left || q == nullptr || (q->state != "waiting" && q->state != "running");
            }
        }
        if (all.size() < 2 || !some_left)
            return {};
        std::stable_sort(all.begin(), all.end(),
                         [&](const Package *a, const Package *b)
                         {
                             if (order(*a) != order(*b))
                                 return order(*a) < order(*b);
                             return a->kind == "update"
                                        ? version_numbers(a->version) < version_numbers(b->version)
                                        : a->name < b->name;
                         });
        std::vector<std::string> ids;
        for (const Package *k : all)
            ids.push_back(k->id);
        return ids;
    }

    // As the web app's canSplit: a single file of at least 128 MB, nothing else running.
    bool can_split(const Package &p) const
    {
        return p.parts_total == 0 && p.size >= (128ull << 20) && !split_.active && !job_.active &&
               !queue_.running && !scan_.scanning;
    }

    // A reason under the bar: up to three lines, the last one ended with "…" when there is more (it
    // showed only its first line, cut mid-sentence).
    void reason(ui::Canvas &canvas, const ui::Painter &paint, const std::string &why,
                const Rect &card, Color ink) const
    {
        const float w = card.w - 60.0f;
        const std::vector<std::string> lines = canvas.fonts.regular.font->wrap(why, 19.0f, w);
        float y = kStatusY + 150.0f;
        for (std::size_t i = 0; i < lines.size() && i < 3; ++i)
        {
            std::string line = lines[i];
            if (i == 2 && lines.size() > 3)
                line = ui::fit_body(paint, line + " " + lines[3], 19.0f, w);
            ui::text(canvas.list, canvas.fonts.regular, line, card.x + 30.0f, y, 19.0f, ink);
            y += 25.0f;
        }
    }

    std::string queue_line() const
    {
        if (queue_.items.empty())
            return "Warteschlange: leer";
        std::string text = "Warteschlange: " + std::to_string(queue_.waiting) + " wartend";
        if (queue_.done > 0)
            text += " · " + std::to_string(queue_.done) + " fertig";
        if (queue_.failed > 0)
            text += " · " + std::to_string(queue_.failed) + " mit Fehler";
        if (queue_.running)
            text += queue_.pause_requested ? " · hält nach diesem an" : " · läuft";
        else if (queue_.halted && !queue_.halt_reason.empty())
            text += " · angehalten: " + queue_.halt_reason;
        return text;
    }

    void open_menu(ui::Feedback &feedback)
    {
        std::vector<ui::MenuItem> items;
        const auto add = [&](const char *label, int tag, bool danger = false)
        {
            ui::MenuItem m;
            m.label = label;
            m.tag = tag;
            m.danger = danger;
            items.push_back(m);
        };
        add(scan_.scanning ? "Suche läuft …" : "Neu suchen", kScan);
        items.back().disabled = scan_.scanning;
        // the item does what it says: the queue can start or end by itself while the menu is
        // open, and the press read the state anew and did the opposite (audit 04.12.2026)
        menu_queue_pause_ = queue_.running;
        if (queue_.running)
            add(queue_.pause_requested ? "Hält nach diesem Paket an" : "Warteschlange anhalten",
                kQueueGo);
        else
            add(queue_.halted ? "Warteschlange fortsetzen" : "Warteschlange starten", kQueueGo);
        items.back().disabled = queue_.pause_requested || (!queue_.running && queue_.waiting == 0);
        if (job_.active &&
            (job_.can_cancel || job_.cancelling)) // without a network it cannot be stopped: left
                                                  // out, as in the browser
        {
            add(job_.cancelling ? "Wird abgebrochen …" : "Installation abbrechen", kInstallCancel,
                true);
            items.back().disabled = job_.cancelling;
        }
        if (queue_.failed > 0)
            add("Fehlgeschlagene wiederholen", kQueueRetry);
        if (queue_.done > 0)
            add("Erledigte entfernen", kQueueClear);
        // as the browser's "Alle entfernen": only while nothing runs; it takes entries off the
        // list and deletes no file, so it does not ask
        if (!queue_.running && !queue_.items.empty())
            add("Alle entfernen", kQueueClearAll);
        menu_title_ids_.clear();
        if (const Package *p = focused())
        {
            const std::vector<std::string> group = title_group(*p);
            if (!group.empty())
            {
                for (const std::string &id : group)
                    menu_title_ids_ += (menu_title_ids_.empty() ? "" : ",") + id;
                add(("Alle " + std::to_string(group.size()) + " Pakete dieses Titels").c_str(),
                    kQueueTitle);
                items.back().shortcut = "Warteschlange"; // the web app's words are too long here
            }
        }
        if (split_.active)
            add("Aufteilen abbrechen", kSplitCancel, true);
        else if (const Package *p = focused())
        {
            add("Aufteilen …", kSplit);
            items.back().disabled = !can_split(*p);
            if (p->parts_total > 0)
                items.back().shortcut = "schon geteilt";
            else if (p->size < (128ull << 20))
                items.back().shortcut = "unter 128 MB";
            else if (job_.active)
                items.back().shortcut = "Installation läuft";
            else if (queue_.running)
                items.back().shortcut = "Warteschlange läuft";
            else if (scan_.scanning)
                items.back().shortcut = "Suche läuft";
        }
        menu_.set_items(items);
        menu_.open({kRightX, kTop + 10.0f, kRightW, 80.0f}, feedback);
    }

    // Splitting, first step: where the parts go. A drive without room for all of them is shown,
    // with the reason, and cannot be chosen.
    void open_drives(ui::Feedback &feedback)
    {
        const Package *p = focused();
        if (p == nullptr)
            return;
        split_id_ = p->id;
        split_size_ = p->size;
        std::vector<ui::MenuItem> items;
        for (std::size_t i = 0; i < drives_.size(); ++i)
        {
            const PackageDrive &d = drives_[i];
            ui::MenuItem m;
            m.label = d.label.empty() ? d.mount : d.label;
            m.tag = kDriveBase + static_cast<int>(i);
            const bool room = d.free_bytes >= p->size + (256ull << 20);
            m.shortcut = room ? format_bytes(d.free_bytes) + " frei" : "zu wenig Platz";
            m.disabled = !room;
            items.push_back(m);
        }
        if (items.empty())
        {
            feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.6f);
            return;
        }
        menu_.set_items(items);
        menu_.open({kRightX, kTop + 10.0f, kRightW, 80.0f}, feedback);
    }

    // Second step: how big a part may be. Sizes that give one part or more than 256 are refused, as
    // the app would.
    void open_sizes(ui::Feedback &feedback)
    {
        std::vector<ui::MenuItem> items;
        for (std::size_t i = 0; i < std::size(kSizes); ++i)
        {
            const std::uint64_t part = static_cast<std::uint64_t>(kSizes[i].mb) << 20;
            const std::uint64_t parts = (split_size_ + part - 1) / part;
            ui::MenuItem m;
            m.label = kSizes[i].label;
            m.tag = kSizeBase + static_cast<int>(i);
            m.disabled = parts < 2 || parts > 256;
            m.shortcut = parts < 2     ? "passt in einen Teil"
                         : parts > 256 ? "zu viele Teile"
                                       : std::to_string(parts) + " Teile";
            items.push_back(m);
        }
        menu_.set_items(items);
        menu_.open({kRightX, kTop + 10.0f, kRightW, 80.0f}, feedback);
    }

    // Each fires at once – nothing is asked twice (user, 27.10.2026).
    void run(int tag, ui::Feedback &feedback)
    {
        if (tag == kSplit)
        {
            open_drives(feedback);
            return;
        }
        if (tag >= kDriveBase && tag < kSizeBase)
        {
            const std::size_t i = static_cast<std::size_t>(tag - kDriveBase);
            if (i >= drives_.size())
                return;
            split_target_ = drives_[i].mount;
            open_sizes(feedback);
            return;
        }
        if (tag >= kSizeBase)
        {
            const std::size_t i = static_cast<std::size_t>(tag - kSizeBase);
            if (i >= std::size(kSizes))
                return;
            feedback.play(audio::Cue::select);
            source().split_package(split_id_, split_target_, kSizes[i].mb);
            return;
        }
        feedback.play(audio::Cue::select);
        switch (tag)
        {
        case kScan:
            source().package_action("scan", {});
            break;
        case kQueueGo:
            source().package_action(menu_queue_pause_ ? "queue_pause" : "queue_start", {});
            break;
        case kInstallCancel:
            source().package_action("install_cancel", {});
            break;
        case kQueueRetry:
            source().package_action("queue_retry", {});
            break;
        case kQueueClear:
            source().package_action("queue_clear", {});
            break;
        case kQueueClearAll:
            source().package_action("queue_clear_all", {});
            break;
        case kQueueTitle:
            source().package_action("queue_add", menu_title_ids_);
            break;
        case kSplitCancel:
            source().package_action("split_cancel", {});
            break;
        default:
            break;
        }
    }

    static ui::ListItem note(std::string title, std::string subtitle)
    {
        ui::ListItem n;
        n.title = std::move(title);
        n.subtitle = std::move(subtitle);
        n.disabled = true;
        n.tag = -1;
        return n;
    }

    std::vector<ui::ListItem> items() const
    {
        std::vector<ui::ListItem> out;
        if (!scan_.loaded)
            return {note("Wird geladen …", "Die App liest die Liste der Pakete.")};
        if (packages_.empty())
        {
            if (scan_.scanning || !scan_.ever)
                return {
                    note("Die Suche läuft …",
                         "USB-Speicher, M.2 und /data/pkg werden nach .pkg-Dateien durchsucht.")};
            return {note(
                "Keine Pakete gefunden",
                "Leg .pkg-Dateien auf einen USB-Speicher oder nach /data/pkg; Mehr → Neu suchen.")};
        }
        // By drive, in the order the app found them.
        std::vector<std::string> drives;
        for (const Package &p : packages_)
        {
            if (std::find(drives.begin(), drives.end(), p.drive_label) == drives.end())
                drives.push_back(p.drive_label);
        }
        for (const std::string &drive : drives)
        {
            ui::ListItem h;
            h.title = drive;
            h.header = true;
            h.tag = -1;
            out.push_back(h);
            for (std::size_t i = 0; i < packages_.size(); ++i)
            {
                const Package &p = packages_[i];
                if (p.drive_label != drive)
                    continue;
                ui::ListItem item;
                item.title = p.name.empty() ? p.file : p.name;
                item.subtitle = std::string(kind_label(p.kind)) + " · " + p.version + " · " +
                                plat_label(p.plat) + " · " + p.title_id;
                item.value = format_bytes(p.total > 0 ? p.total : p.size);
                if (const PackageQueueItem *q = queued(p.id))
                    item.badge = queue_badge(q->state);
                if (item.badge.empty() && p.parts_total > 0 && p.parts_found < p.parts_total)
                    item.badge = "TEILE " + std::to_string(p.parts_found) + "/" +
                                 std::to_string(p.parts_total);
                item.tag = static_cast<int>(i);
                out.push_back(item);
            }
        }
        return out;
    }

    // Rebuilt only when what the list shows changed: a refill restarts its animation.
    void rebuild()
    {
        std::vector<ui::ListItem> next = items();
        std::string key;
        for (const ui::ListItem &i : next)
            key += '\n' + i.title + '\t' + i.subtitle + '\t' + i.value + '\t' + i.badge;
        if (key == key_)
        {
            refresh_info();
            return;
        }
        key_ = std::move(key);
        const int keep = list_.focus();
        list_.set_items(next);
        const int count = static_cast<int>(next.size());
        int focus = std::clamp(keep, 0, std::max(count - 1, 0));
        // On the same package, wherever it stands now: a search that ends while the page is open
        // puts rows above it or takes them away, and the focus stayed on the row number - the X
        // button then installed another package than the one that was marked (review 04.12.2026).
        if (!focus_key_.empty())
        {
            for (int i = 0; i < count; ++i)
            {
                const Package *p = package_of(next[static_cast<std::size_t>(i)]);
                if (p != nullptr && row_key(*p) == focus_key_)
                {
                    focus = i;
                    break;
                }
            }
        }
        while (focus < count && next[static_cast<std::size_t>(focus)].header)
            ++focus; // a section title is never where the focus rests
        list_.set_focus(focus < count ? focus : 0);
        remember_focus();
        refresh_info();
    }

    void refresh_info()
    {
        std::vector<ui::DetailItem> rows;
        std::string key;
        if (const Package *p = focused())
        {
            rows.push_back({"Art", std::string(kind_label(p->kind)) + " · " + plat_label(p->plat)});
            rows.push_back({"Version", p->version});
            rows.push_back({"Titel-ID", p->title_id});
            rows.push_back({"Größe", format_bytes(p->total > 0 ? p->total : p->size)});
            if (p->parts_total > 0)
                rows.push_back(
                    {"Teile",
                     std::to_string(p->parts_found) + " von " + std::to_string(p->parts_total) +
                         (p->parts_found < p->parts_total ? " gefunden – es fehlen Teile" : "")});
            rows.push_back({"Ort", p->drive_label});
            if (const PackageQueueItem *q = queued(p->id))
            {
                std::string state = queue_badge(q->state);
                state = state == "WARTET"   ? "wartet"
                        : state == "LÄUFT"  ? "wird installiert"
                        : state == "FERTIG" ? (q->verified ? "erledigt" : "fertig, nicht bestätigt")
                                            : "Fehler";
                rows.push_back(
                    {"Warteschlange", q->message.empty() ? state : state + " – " + q->message});
            }
        }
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
    ui::ProgressBar split_bar_;
    ui::Menu menu_;
    std::string key_;
    std::string focus_key_; // the package the focus is on (row_key): it stays on it over a refill
    std::string info_key_ = "\x01";

    std::vector<Package> packages_;
    PackageScan scan_;
    PackageInstall job_;
    PackageQueue queue_;
    std::vector<PackageDrive> drives_;
    PackageSplit split_;
    std::string split_id_; // the package the drive and size menus are about
    std::uint64_t split_size_ = 0;
    std::string split_target_;
    std::string menu_title_ids_;    // the packages the open menu's "Alle … dieses Titels" puts in
    bool menu_queue_pause_ = false; // what the open menu's queue item says: pause (else start)
};

} // namespace

std::unique_ptr<Page> make_packages_page()
{
    return std::make_unique<PackagesPage>();
}

} // namespace hui::ps5cc
