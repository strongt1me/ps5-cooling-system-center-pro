// ps5cc - The console screen of PS5 Cooling & System Center: cooling, games, jobs, settings,
// payloads, logs.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Built from the components of ps5-homebrew-ui (BlackBearReloaded, GPL-3.0-or-later).
// The data comes from the app on the console through ps5cc::source(): HTTP on
// the PS5, invented values on the PC.

#include "concepts/concepts.hpp"

#include "core/tween.hpp"
#include "ps5cc/app_update.hpp"
#include "ps5cc/backdrops.hpp"
#include "ps5cc/covers.hpp"
#include "ps5cc/data.hpp"
#include "ps5cc/delete_ask.hpp"
#include "ps5cc/files_search.hpp"
#include "ps5cc/game_extras.hpp"
#include "ps5cc/game_tools.hpp"
#include "ps5cc/i18n.hpp"
#include "ps5cc/look.hpp"
#include "ps5cc/pages.hpp"
#include "ps5cc/self_copies.hpp"
#include "ui/components.hpp"
#include "ui/glyphs.hpp"
#include "ui/motion.hpp"
#include "ui/widgets.hpp"

#include <algorithm>
#include <cmath>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace hui::concepts
{

namespace
{

using gfx::Color;
using gfx::Rect;
using ps5cc::JobKind;
using ps5cc::Link;

using ps5cc::kBlue;
using ps5cc::kBottom;
using ps5cc::kCritical;
using ps5cc::kGood;
using ps5cc::kInk;
using ps5cc::kLeftW;
using ps5cc::kLeftX;
using ps5cc::kMargin;
using ps5cc::kMuted;
using ps5cc::kNavy;
using ps5cc::kNavyHigh;
using ps5cc::kRailW;
using ps5cc::kRightW;
using ps5cc::kRightX;
using ps5cc::kTabH;
using ps5cc::kTabY;
using ps5cc::kTop;
using ps5cc::kWarning;
constexpr int kTargetMin = 50;
constexpr int kTargetMax = 91;
constexpr float kApplyDelay = 0.6f;
// a game asked to close is gone in seconds; past this the start is dropped
constexpr float kSwitchWaitSeconds = 30.0f;
constexpr int kChartPoints = 25; // one every 5 s: two minutes
constexpr float kChartStep = 5.0f;
constexpr float kPi = 3.14159265f;

// The sidebar's pages, in the order of the browser app's sidebar.
enum Area
{
    kAreaCooling = 0,
    kAreaGames = 1,
    kAreaEmulators = 2, // Emulatoren (09.12.2026), directly under Spiele
    kAreaFiles = 3,
    kAreaPayloads = 4,
    kAreaSystem = 5,
    kAreaProfile = 6,
    kAreaLogs = 7,
    kAreas = 8,
};

// The rail's bottom entry while a newer version of the app waits (it opens the update window).
constexpr int kNavUpdate = 100;

// The picture behind an area is stored per slot of the browser app's seven areas (backdrops.hpp);
// Emulatoren has none of its own yet and shows the one of Spiele.
constexpr int backdrop_slot(int area)
{
    return area == kAreaEmulators  ? static_cast<int>(kAreaGames)
           : area > kAreaEmulators ? area - 1
                                   : area;
}

// What the content area shows: an area and, where it has sub-tabs, which one.
enum View
{
    kCooling,
    kSettings,
    kCurve,   // Kühlung -> Lüfterkurve (16.11.2026)
    kHistory, // Kühlung -> Verlauf (08.12.2026)
    kGames,
    kPackages,
    kKraken,
    kEmulators, // Emulatoren (09.12.2026)
    kDisc,
    kJobs,
    kPayloads,
    kLogs,
    kPlaytime,
    kSaves,
    kBackups,
    kFiles,       // Dateien (29.10.2026)
    kStorage,     // System → Speicher, the first part of the System area (29.10.2026)
    kProfile,     // Profil and Danke (Phase 10, 31.10.2026)
    kPlaceholder, // an area without a page of its own
};

// The pages that live in src/ps5cc/*_page.cpp.
enum PageIndex
{
    kPageSettings = 0,
    kPagePayloads = 1,
    kPageLogs = 2,
    kPagePackages = 3,
    kPageDisc = 4,
    kPageStorage = 5,
    kPagePlaytime = 6,
    kPageSaves = 7,
    kPageBackups = 8,
    kPageFiles = 9,
    kPageProfile = 10,
    kPageKraken = 11,
    kPageCurve = 12,
    kPageHistory = 13,
    kPageEmulators = 14,
    kPageCount = 15,
};

// The sidebar's icons, drawn with the kit's shapes (no artwork files): one per area.
// An arrow down into a tray: "load the new version".
void draw_update_icon(gfx::DrawList &list, const Rect &box, Color ink)
{
    const float s = std::min(box.w, box.h);
    const float cx = box.cx();
    const float y = box.cy() - s * 0.5f;
    const float t = std::max(3.0f, s * 0.12f);
    list.rounded_rect({cx - t * 0.5f, y + s * 0.04f, t, s * 0.5f}, t * 0.5f, ink);
    list.triangle({cx - s * 0.26f, y + s * 0.42f, s * 0.52f, s * 0.28f}, ink, 0.0f, kPi);
    list.rounded_rect({cx - s * 0.42f, y + s * 0.82f, s * 0.84f, t}, t * 0.5f, ink);
    list.rounded_rect({cx - s * 0.42f, y + s * 0.64f, t, s * 0.28f}, t * 0.5f, ink);
    list.rounded_rect({cx + s * 0.42f - t, y + s * 0.64f, t, s * 0.28f}, t * 0.5f, ink);
}

void draw_area_icon(gfx::DrawList &list, int area, const Rect &box, Color ink)
{
    const float s = std::min(box.w, box.h);
    const float x = box.cx() - s * 0.5f;
    const float y = box.cy() - s * 0.5f;
    const float cx = box.cx();
    const float cy = box.cy();
    const float t = std::max(2.0f, s * 0.09f);
    const Color clear{ink.r, ink.g, ink.b, 0.0f};
    switch (area)
    {
    case kAreaCooling: // a fan: three blades round a hub (29.10.2026: the old ring and dot read as
                       // a record button)
        for (int i = 0; i < 3; ++i)
        {
            const float a = static_cast<float>(i) * kPi * 2.0f / 3.0f - kPi * 0.5f;
            // each blade leans off the radius, so the three read as turning
            const float bx = cx + std::cos(a + 0.35f) * s * 0.22f;
            const float by = cy + std::sin(a + 0.35f) * s * 0.22f;
            list.rotated_rect({bx - s * 0.17f, by - s * 0.12f, s * 0.34f, s * 0.24f}, s * 0.12f,
                              a + 1.1f, ink);
        }
        list.circle(cx, cy, s * 0.1f, ink);
        list.ring(cx, cy, s * 0.48f, t * 0.8f, ink);
        break;
    case kAreaGames: // a controller: body, d-pad, two buttons
        list.bordered_rect({x + s * 0.02f, y + s * 0.24f, s * 0.96f, s * 0.54f}, s * 0.27f, clear,
                           t, ink);
        list.line(x + s * 0.2f, cy + s * 0.01f, x + s * 0.4f, cy + s * 0.01f, t, ink);
        list.line(x + s * 0.3f, cy - s * 0.09f, x + s * 0.3f, cy + s * 0.11f, t, ink);
        list.circle(x + s * 0.68f, cy - s * 0.05f, s * 0.06f, ink);
        list.circle(x + s * 0.8f, cy + s * 0.07f, s * 0.06f, ink);
        break;
    case kAreaEmulators: // a handheld: the body, its screen, a d-pad and two buttons below
        list.bordered_rect({x + s * 0.2f, y + s * 0.02f, s * 0.6f, s * 0.96f}, s * 0.12f, clear, t,
                           ink);
        list.bordered_rect({x + s * 0.3f, y + s * 0.12f, s * 0.4f, s * 0.34f}, s * 0.04f, clear,
                           t * 0.8f, ink);
        list.line(x + s * 0.3f, y + s * 0.68f, x + s * 0.46f, y + s * 0.68f, t * 0.9f, ink);
        list.line(x + s * 0.38f, y + s * 0.6f, x + s * 0.38f, y + s * 0.76f, t * 0.9f, ink);
        list.circle(x + s * 0.6f, y + s * 0.62f, s * 0.045f, ink);
        list.circle(x + s * 0.69f, y + s * 0.72f, s * 0.045f, ink);
        break;
    case kAreaFiles: // two folders: one outlined behind, one in front
        list.bordered_rect({x + s * 0.24f, y + s * 0.1f, s * 0.72f, s * 0.54f}, s * 0.09f, clear,
                           t * 0.8f, ink);
        list.rounded_rect({x + s * 0.04f, y + s * 0.3f, s * 0.32f, s * 0.16f}, s * 0.05f, ink);
        list.rounded_rect({x + s * 0.04f, y + s * 0.38f, s * 0.74f, s * 0.52f}, s * 0.09f, ink);
        break;
    case kAreaPayloads: // a rocket: body with a window, two fins, the flame
        list.bordered_rect({x + s * 0.32f, y + s * 0.02f, s * 0.36f, s * 0.74f}, s * 0.18f, clear,
                           t, ink);
        list.circle(cx, y + s * 0.32f, s * 0.08f, ink);
        list.rotated_rect({x + s * 0.1f, y + s * 0.56f, s * 0.3f, s * 0.15f}, s * 0.075f, -0.9f,
                          ink);
        list.rotated_rect({x + s * 0.6f, y + s * 0.56f, s * 0.3f, s * 0.15f}, s * 0.075f, 0.9f,
                          ink);
        list.triangle({cx - s * 0.1f, y + s * 0.8f, s * 0.2f, s * 0.18f}, ink, 0.0f, kPi);
        break;
    case kAreaSystem: // a gear: eight teeth, a ring, the hole
        for (int i = 0; i < 8; ++i)
        {
            const float a = static_cast<float>(i) * kPi * 0.25f;
            const float tx = cx + std::cos(a) * s * 0.36f;
            const float ty = cy + std::sin(a) * s * 0.36f;
            list.rotated_rect({tx - s * 0.08f, ty - s * 0.08f, s * 0.16f, s * 0.16f}, s * 0.03f, a,
                              ink);
        }
        list.ring(cx, cy, s * 0.33f, s * 0.14f, ink);
        list.ring(cx, cy, s * 0.13f, t, ink);
        break;
    case kAreaProfile: // a person in a circle
        list.ring(cx, cy, s * 0.47f, t * 0.8f, ink);
        list.circle(cx, y + s * 0.38f, s * 0.14f, ink);
        list.rounded_rect({x + s * 0.25f, y + s * 0.6f, s * 0.5f, s * 0.22f}, s * 0.11f, ink);
        break;
    default: // the log: a clipboard with lines (user's choice, 29.10.2026)
        list.bordered_rect({x + s * 0.16f, y + s * 0.1f, s * 0.68f, s * 0.86f}, s * 0.1f, clear, t,
                           ink);
        list.rounded_rect({x + s * 0.34f, y + s * 0.02f, s * 0.32f, s * 0.16f}, s * 0.06f, ink);
        for (int i = 0; i < 3; ++i)
        {
            const float ly = y + s * (0.4f + 0.18f * static_cast<float>(i));
            list.circle(x + s * 0.32f, ly, s * 0.04f, ink);
            list.line(x + s * 0.42f, ly, x + s * 0.68f, ly, t * 0.8f, ink);
        }
        break;
    }
}

enum MenuTag
{
    kMenuWeb = 1,
    kMenuReload = 2,
    kMenuQuit = 3,
    kMenuStandby = 4,
    kMenuReboot = 5,
    kMenuOff = 6,
    kMenuSafe = 7,
    kMenuLanguage = 8,
    kMenuUpdate = 9,
};

// The languages the language list offers, in its order: "" follows the console's own setting.
constexpr const char *kLanguages[] = {"", "de", "en", "es", "fr", "it", "ru", "sv"};

const char *language_name(const std::string &code)
{
    // Each in its own language: whoever cannot read the current one still finds theirs.
    if (code == "de")
        return "Deutsch";
    if (code == "en")
        return "English";
    if (code == "es")
        return "Español";
    if (code == "fr")
        return "Français";
    if (code == "it")
        return "Italiano";
    if (code == "ru")
        return "Русский";
    if (code == "sv")
        return "Svenska";
    return "";
}

constexpr const char *kTechniques[] = {
    "Live temperatures and fan speed from the app's API",
    "Target temperature with the D-pad, applied after a short pause",
    "Games list with start and details, jobs with progress and cancel",
};

const char *job_title(JobKind kind)
{
    switch (kind)
    {
    case JobKind::copy:
        return "Kopieren";
    case JobKind::convert:
        return "Konvertieren";
    case JobKind::image:
        return "Abbild";
    case JobKind::storage:
        return "Verschieben · Entpacken";
    case JobKind::deletion:
        return "Löschen";
    case JobKind::count:
        break;
    }
    return "";
}

const char *history_kind(const std::string &kind)
{
    if (kind == "copy")
        return "Kopieren";
    if (kind == "convert")
        return "Konvertieren";
    if (kind == "image")
        return "Abbild";
    if (kind == "move")
        return "Verschieben";
    if (kind == "unpack")
        return "Entpacken";
    if (kind == "delete")
        return "Löschen";
    if (kind == "install")
        return "Installieren";
    // The kinds the app writes besides those (the browser's HV_KIND names them all): a dump and a
    // disc image stood there as "Auftrag" (review 04.12.2026).
    if (kind == "dump")
        return "Dumpen";
    if (kind == "disc")
        return "Disc-Abbild";
    if (kind == "split")
        return "Paket teilen";
    if (kind.rfind("files_", 0) == 0)
        return "Dateimanager";
    if (kind.rfind("saves_", 0) == 0)
        return "Spielstände";
    if (kind.rfind("img_", 0) == 0)
        return "Abbild";
    return "Auftrag";
}

const char *format_label(const std::string &format)
{
    if (format == "folder")
        return "Ordner";
    if (format == "exfat")
        return "exFAT";
    if (format == "ffpkg")
        return "ffpkg";
    if (format == "ffpfs")
        return "ffpfs";
    if (format == "ffpfsc")
        return "ffpfsc";
    if (format == "fpkg" || format == "pkg")
        return "Installiert";
    // installed as far as the system knows, but still registered by PS4Mount, which left the app on
    // 13.12.2026 (http_source: "ps4mount"); KrakenMount hands such games over to Kraken Mount
    if (format == "ps4mount")
        return "PS4Mount (alt)";
    // played from the .pkg by Kraken Mount (http_source: "fpkgmount")
    if (format == "fpkgmount")
        return "KrakenMount";
    return format.c_str();
}

// "zstd gepackt" / "LZ4 gepackt": the game lies in AMPR packs, whatever its format (17.11.2026)
std::string packing_label(const std::string &packing)
{
    return packing == "zstd" ? "zstd gepackt" : packing == "lz4" ? "LZ4 gepackt" : std::string();
}

// "2026-10-27T10:29:26Z" -> "27.10.2026"
std::string german_date(const std::string &iso)
{
    if (iso.size() < 10)
        return "noch nie";
    return iso.substr(8, 2) + "." + iso.substr(5, 2) + "." + iso.substr(0, 4);
}

Color temp_color(int celsius)
{
    if (celsius >= 85)
        return kCritical;
    if (celsius >= 75)
        return kWarning;
    return kInk;
}

ui::Theme make_theme()
{
    ui::Theme t = ui::default_theme();
    t.id = "ps5cc";
    t.name = "PS5CC";
    t.family = "PS5 Cooling & System Center";
    t.summary = "Deep navy panels with a blue edge, as in the web app";
    t.backdrop.mode = gfx::BackdropMode::gradient;
    t.backdrop.colors[0] = kNavy;
    t.backdrop.colors[1] = kNavyHigh;
    t.page = kNavy;
    t.page_text = kInk;
    t.page_text_muted = kMuted;
    // The area's picture shows through the panels (29.10.2026; more of it on the user's wish the
    // same evening); the list rows and the focus stay solid enough to read.
    t.surface = Color::rgb(0x0f1a38, 0.62f);
    t.surface_high = Color::rgb(0x1a2850, 0.76f);
    t.text = kInk;
    t.text_muted = kMuted;
    t.primary = kBlue;
    t.on_primary = Color::rgb(0xffffff);
    t.secondary = Color::rgb(0x1a2850);
    t.on_secondary = kInk;
    t.accent = kBlue;
    t.outline = Color::rgb(0x3880ff, 0.34f);
    t.focus = Color::rgb(0x6aa2ff);
    t.shadow = Color::rgb(0x000000, 0.55f);
    t.light = Color::rgb(0x9fbfff, 0.10f);
    t.danger = kCritical;
    t.success = kGood;
    t.warning = kWarning;
    t.style = ui::SurfaceStyle::soft;
    t.corner = ui::Corner::round;
    t.radius = 12.0f;
    t.radius_card = 20.0f;
    t.border = 1.5f;
    t.pill_chips = true;
    t.heading = ui::FontRole::display;
    t.label = ui::FontRole::semibold;
    t.caps = false;
    t.sounds = audio::SoundSet::glass;
    t.dark = true;
    return t;
}

class Ps5cc final : public app::Concept
{
  public:
    explicit Ps5cc(app::Context &context) : context_(context), theme_(make_theme())
    {
        // Every text the fonts measure and draw passes the translation (German until a dictionary
        // arrives).
        gfx::set_text_filter(&translator_);
        // PC preview: PS5CC_MISSES=<file> lists the texts the dictionary lacked when the design
        // ends.
        translator_.record_misses(std::getenv("PS5CC_MISSES") != nullptr);
        // The sidebar of the browser app, as a rail: icons only while the content has the focus,
        // icons and labels (drawn over the content, which stays where it is) while it is being
        // steered.
        nav_.style.theme = theme_;
        nav_.style.collapsed_width = kRailW;
        nav_.style.expanded_width = 390.0f; // 330 cut "Файловый менеджер" and "Gestor de archivos"
        nav_.style.row_height = 76.0f;
        nav_.style.gap = 10.0f;
        nav_.style.icon_size = 34.0f;
        nav_.style.text_size = 25.0f;
        nav_.style.expanded = false;
        nav_.icon = [](ui::Canvas &canvas, const Rect &box, const ui::NavEntry &entry, int,
                       float focus, Color ink)
        {
            if (entry.tag == kNavUpdate) // orange like the web page's button, unless it is lit
                draw_update_icon(canvas.list, box, focus > 0.5f ? ink : ps5cc::kWarning);
            else
                draw_area_icon(canvas.list, entry.tag, box, ink);
        };
        {
            const char *const labels[kAreas] = {"Kühlung",  "Spiele", "Emulatoren", "Dateimanager",
                                                "Payloads", "System", "Profil",     "Protokoll"};
            std::vector<ui::NavEntry> entries;
            for (int i = 0; i < kAreas; ++i)
            {
                ui::NavEntry e;
                e.label = labels[i];
                e.tag = i;
                entries.push_back(e);
            }
            nav_.set_entries(entries);
        }
        nav_.set_bounds({kMargin, kTabY, 0.0f, kBottom - kTabY});
        nav_.set_current(kAreaCooling, true);
        nav_.set_focus(kAreaCooling, true);
        nav_.set_focused(false);

        ps5cc::style_subtabs(cooling_tabs_, theme_, 4);
        cooling_tabs_.set_tabs({{"Übersicht"}, {"Einstellungen"}, {"Lüfterkurve"}, {"Verlauf"}});
        cooling_tabs_.set_active(0, true);
        set_game_tabs(false);
        games_tabs_.set_active(0, true);

        pages_ = {
            ps5cc::make_settings_page(), ps5cc::make_payloads_page(), ps5cc::make_logs_page(),
            ps5cc::make_packages_page(), ps5cc::make_disc_page(),     ps5cc::make_system_page(),
            ps5cc::make_playtime_page(), ps5cc::make_saves_page(),    ps5cc::make_backups_page(),
            ps5cc::make_files_page(),    ps5cc::make_profile_page(),  ps5cc::make_kraken_page(),
            ps5cc::make_fancurve_page(), ps5cc::make_history_page(),  ps5cc::make_emulators_page()};
        for (const std::unique_ptr<ps5cc::Page> &page : pages_)
            page->init(theme_);

        gauge_.style.theme = theme_;
        gauge_.style.sweep = 4.712389f;
        gauge_.style.start_angle = -2.3561945f;
        gauge_.style.thickness = 22.0f;
        gauge_.style.percent = false;
        gauge_.style.status = ui::Status::accent;
        gauge_.center = [this](ui::Canvas &canvas, const Rect &inner, float value)
        {
            (void)value;
            const std::string pct = fan_text();
            ui::text(canvas.list, canvas.fonts.display, pct, inner.x + inner.w * 0.5f,
                     inner.y + inner.h * 0.5f + 22.0f, 64.0f, kInk, gfx::Align::center);
            ui::text(canvas.list, canvas.fonts.regular, "Lüfterdrehzahl", inner.x + inner.w * 0.5f,
                     inner.y + inner.h * 0.5f + 66.0f, 22.0f, kMuted, gfx::Align::center);
        };

        chart_.style.theme = theme_;
        chart_.style.readout = false;
        chart_.style.legend = ui::LegendPlacement::top;
        chart_.style.axis.ticks = 4;
        chart_.style.axis.from_zero = false;
        // Up to the highest target (91 °C): a scale fitted to the data put 72 °C at the top and
        // looked too hot.
        chart_.style.axis.include_low = 20.0f;
        chart_.style.axis.include_high = 91.0f;
        chart_.title = "Verlauf der letzten 2 Minuten";
        std::vector<std::string> labels(kChartPoints);
        labels.front() = "–2 min";
        labels[kChartPoints / 2] = "–1 min";
        labels.back() = "jetzt";
        chart_.set_labels(labels);
        chart_.set_active(false);
        chart_.set_bounds({kLeftX, kTop + 270.0f, kLeftW, kBottom - kTop - 270.0f});
        gauge_.set_bounds({kRightX + kRightW * 0.5f - 150.0f, kTop + 80.0f, 300.0f, 300.0f});

        games_.style.theme = theme_;
        games_.style.row_height = 84.0f;
        games_.style.leading_width = 76.0f;
        games_.style.title_size = 26.0f;
        games_.style.subtitle_size = 19.0f;
        games_.style.value_size = 22.0f;
        games_.style.panel = true;
        games_.style.highlight.kind = ui::HighlightKind::bar;
        games_.style.badge_column = true;
        games_.style.value_width = 110.0f; // the badges line up
        games_.leading = [this](ui::Canvas &canvas, const Rect &row, const ui::ListItem &item,
                                int index, float focus)
        {
            (void)focus;
            const std::string id = index >= 0 && index < static_cast<int>(data_.games.size())
                                       ? data_.games[static_cast<std::size_t>(index)].id
                                       : std::string();
            draw_cover(canvas, {row.x + 18.0f, row.y + 12.0f, 60.0f, 60.0f}, id, item.title, 24.0f);
        };
        games_.set_bounds({kLeftX, kTop + 10.0f, kLeftW, kBottom - kTop - 10.0f});

        game_info_.style.theme = theme_;
        game_info_.style.panel = false;
        game_info_.style.label_size = 20.0f;
        game_info_.style.value_size = 22.0f;
        game_info_.style.row_height = 44.0f;
        game_info_.style.max_lines = 1; // as details_: a wrapped value can make the rows pendulum
        // room for "Benötigte PS4-Firmware" and its translations (audit 08.12.2026: cut in every
        // language); the values are short
        game_info_.style.label_share = 0.52f;
        game_info_.set_bounds({kRightX + 36.0f, kTop + 250.0f, kRightW - 72.0f, 300.0f});

        details_.style.theme = theme_;
        details_.style.panel = false;
        // One line per value: wrapped, the path put the content right at the height that needs a
        // scrollbar, the scrollbar narrowed the rows, the path rewrapped, and the sheet jumped up
        // and down every frame (console, 27.10.2026).
        details_.style.max_lines = 1;
        sheet_.style.theme = ps5cc::solid_theme(theme_);
        sheet_.style.size = 720.0f;
        // the rows ended at x 1860: inside the 96 px safe area now (1920 - 36 padding - 60 = 1824)
        sheet_.style.edge_inset = 60.0f;
        sheet_.style.footer = 120.0f;
        sheet_.content = [this](ui::Canvas &canvas, const Rect &area, float opacity)
        {
            (void)area;
            (void)opacity;
            details_.draw(canvas);
        };

        for (std::size_t i = 0; i < bars_.size(); ++i)
        {
            bars_[i].style.theme = theme_;
            bars_[i].style.height = 16.0f;
            bars_[i].style.sheen = true;
            bars_[i].style.text_size = 22.0f;
            bars_[i].style.percent_space = true;
            const Rect r = job_rect(static_cast<int>(i));
            bars_[i].set_bounds({r.x + 32.0f, r.y + 62.0f, r.w - 64.0f, 52.0f});
        }
        tools_.init(theme_, context_.fonts);
        extras_.init(theme_);
        tools_.on_extras = [this](const ps5cc::Game &g, ui::Feedback &feedback)
        { extras_.open_game(g, feedback); };
        tools_.on_library = [this](ui::Feedback &feedback) { extras_.open_library(feedback); };
        tools_.on_path = [this](const std::string &path, ui::Feedback &feedback)
        {
            nav_.set_current(kAreaFiles);
            nav_.set_focus(kAreaFiles, true);
            // an image is a file: its folder is shown, as in the web app
            pages_[kPageFiles]->show_folder(ps5cc::fs_folder_of_game(path), feedback);
            switched();
        };
        extras_.toast = [this](ui::StatusKind kind, const std::string &title,
                               const std::string &body) { toasts_.push(kind, title, body); };
        tools_.toast = [this](ui::StatusKind kind, const std::string &title,
                              const std::string &body) { toasts_.push(kind, title, body); };
        job_focus_amount_.snap(job_rect(0));
        history_.style.theme = theme_;
        history_.style.row_height = 78.0f;
        history_.style.title_size = 22.0f;
        history_.style.subtitle_size = 18.0f;
        history_.style.value_size = 20.0f;
        history_.style.panel = true;
        history_.style.highlight.kind = ui::HighlightKind::none;
        history_.style.entrance_step = 0.0f;
        history_.set_active(false);
        history_.set_bounds({kRightX, kTop + 54.0f, kRightW, kBottom - kTop - 54.0f});
        history_ask_.init(theme_);

        menu_.style.theme = ps5cc::solid_theme(theme_);
        menu_.style.width = 560.0f;
        menu_.style.scrim = 0.35f;
        {
            ui::MenuItem web;
            web.label = "Weboberfläche im Browser öffnen";
            web.tag = kMenuWeb;
            ui::MenuItem reload;
            reload.label = "Neu laden";
            reload.tag = kMenuReload;
            // Bilingual on purpose: it must be found in a language one cannot read.
            ui::MenuItem language;
            language.label = "Sprache / Language";
            language.tag = kMenuLanguage;
            ui::MenuItem line;
            line.separator = true;
            ui::MenuItem quit;
            quit.label = "App beenden";
            quit.tag = kMenuQuit;
            // Power-Optionen: fired directly (do_power).
            const auto power = [](const char *label, int tag, bool danger)
            {
                ui::MenuItem item;
                item.label = label;
                item.tag = tag;
                item.danger = danger;
                item.shortcut = tag == kMenuStandby ? "Power-Optionen" : "";
                return item;
            };
            menu_.set_items(
                {web, reload, language, quit, line, power("Ruhemodus", kMenuStandby, false),
                 power("Neu starten", kMenuReboot, false), power("Ausschalten", kMenuOff, true),
                 power("Abgesicherter Modus", kMenuSafe, true)});
        }

        // what Dump Forge said about a conversion (dfhints.h of the console app, 28.12.2026): □ on
        // the job's card once the job has ended
        hints_dialog_.style.theme = ps5cc::solid_theme(theme_);
        hints_dialog_.style.frosted = false;
        hints_dialog_.style.width = 1180.0f;
        hints_dialog_.style.body_size = 23.0f;
        hints_dialog_.style.body_lines = 16;
        link_dialog_.style.theme = ps5cc::solid_theme(theme_);
        link_dialog_.style.dismissable = false;
        link_dialog_.style.frosted = false;
        link_dialog_.style.scrim = 0.85f;
        // the app's own update (selfupdate.c): the question once per new version, the progress
        // as a band at the top while it runs
        upd_dialog_.style.theme = ps5cc::solid_theme(theme_);
        upd_dialog_.style.frosted = false;
        upd_dialog_.style.width = 1100.0f; // what is new, the files and three notes
        upd_dialog_.style.body_lines = 17;
        // the boxes of the older copies: compact, the window already holds what is new and the
        // files
        upd_dialog_.style.check_height = 56.0f;
        upd_dialog_.style.check_gap = 10.0f; // the focus ring stays clear of the next box's text
        upd_dialog_.style.check_box = 28.0f;
        upd_dialog_.style.check_label_size = 23.0f;
        upd_dialog_.style.check_detail_size = 19.0f;
        upd_banner_.style.theme = ps5cc::solid_theme(theme_);
        upd_banner_.style.dismissable = false;
        upd_banner_.style.kind = ui::StatusKind::info;
        upd_banner_.style.body_lines = 1;
        upd_banner_.set_bounds({kMargin, 70.0f, 1824.0f - kMargin, 0.0f});
        // The over-temperature protection's countdown: stays on top of every page while it counts
        // (it is not answered: the console either cools down or is switched off).
        oh_banner_.style.theme = ps5cc::solid_theme(theme_);
        oh_banner_.style.dismissable = false;
        oh_banner_.style.look = ui::BannerLook::filled;
        oh_banner_.style.body_lines = 2;
        oh_banner_.set_bounds({kMargin, 70.0f, 1824.0f - kMargin, 0.0f});
        toasts_.style.theme = ps5cc::solid_theme(theme_);
        toasts_.style.width = 560.0f;
        toasts_.style.anchor = ui::ToastAnchor::bottom_right;
        toasts_.style.margin = 0.0f;
        // a refusal names its reason, and nothing of it may be cut: two lines were not enough
        // (user, 10.12.2026: why a drive was not ejected could not be read)
        toasts_.style.body_lines = 10;
        // Above the hint row, inside the safe area: the toasts never cover the page's titles.
        toasts_.set_bounds({kMargin, kTop, 1824.0f - kMargin, 940.0f - kTop});
        menu_.set_bounds({kMargin, 40.0f, 1824.0f - kMargin, 920.0f});

        // Every language at once, the chosen one ticked: one press picks it (user, 02.11.2026).
        language_menu_.style = menu_.style;
        language_menu_.style.close_on_check = true;
        language_menu_.style.wrap = false;
        {
            std::vector<ui::MenuItem> items;
            for (const char *code : kLanguages)
            {
                ui::MenuItem item;
                item.label = *code == '\0' ? "Automatisch" : language_name(code);
                item.checkable = true;
                items.push_back(item);
            }
            language_menu_.set_items(std::move(items));
        }
        language_menu_.set_bounds(menu_.bounds());

        loader_.style.theme = theme_;
        loader_.style.layout = ui::LoadingLayout::center;
        loader_.style.indicator = ui::LoadingIndicator::bar;
        loader_.style.tip_label = "Hinweis";
        loader_.title = "PS5 Cooling & System Center";
        loader_.subtitle = "Die App wird gestartet …";
        loader_.set_tips({"Die Oberfläche holt alle Werte von der App auf der Konsole (Port 8086).",
                          "Die volle Weboberfläche gibt es weiter am Handy oder PC.",
                          "L1 und R1 wechseln die Seite, L2 und R2 die Ansicht; das Touchpad "
                          "öffnet die Seitenleiste.",
                          "Options öffnet das Menü mit der Weboberfläche und den Power-Optionen."});

        for (ui::Chip &chip : chips_)
        {
            chip.style.theme = theme_;
            chip.style.leading_dot = true;
            chip.style.height = 42.0f;
            chip.style.text_size = 20.0f;
        }
    }

    const app::ConceptInfo &info() const override
    {
        static const app::ConceptInfo kInfo{
            "ps5cc",
            "PS5 Cooling & System Center",
            "Cooling, games and jobs of the console app, full screen with the controller",
            "src/concepts/ps5cc.cpp",
            audio::SoundSet::glass,
            kBlue,
            kTechniques,
        };
        return kInfo;
    }

    void enter() override
    {
        age_ = 0.0f;
        games_.enter();
    }

    ~Ps5cc() override
    {
        gfx::set_text_filter(nullptr);
        if (const char *path = std::getenv("PS5CC_MISSES"))
        {
            if (std::FILE *f = std::fopen(path, "a"))
            {
                for (const std::string &miss : translator_.misses())
                    std::fprintf(f, "%s\n", miss.c_str());
                std::fclose(f);
            }
        }
    }
    Ps5cc(const Ps5cc &) = delete;
    Ps5cc &operator=(const Ps5cc &) = delete;

    void update(const InputFrame &input, float dt, app::Feedback &feedback) override
    {
        age_ += dt;
        clock_ += dt;
        placeholder_age_ += dt;
        ps5cc::Source &src = ps5cc::source();
        src.tick(dt);
        translator_.frame();
        if (src.fetch(data_, seen_))
        {
            if (data_.dictionary != dictionary_)
            {
                dictionary_ = data_.dictionary;
                ps5cc::set_decimal_point(data_.language == "en" ? '.' : ',');
                ps5cc::set_keyboard_language(data_.language);
                translator_.load(data_.language,
                                 dictionary_ ? *dictionary_ : std::vector<ps5cc::i18n::Entry>{});
                gfx::set_text_filter(&translator_); // lay out kept text again, now translated
            }
            show_language();
            absorb();
        }
        sample_chart(dt);

        ps5cc::Notice notice;
        while (src.poll_notice(notice))
            show_notice(notice, feedback);
        // The console app launches the game once this app has gone (it is a title of its own and
        // would count as the running game); a moment for the toast first.
        if (switch_total_ > 0.0f)
            switch_total_ -= dt;
        if (switch_wait_ > 0.0f)
        {
            switch_wait_ -= dt;
            if (switch_retry_in_ > 0.0f)
                switch_retry_in_ -= dt;
            if (data_.status.valid && data_.status.game_id != running_id_ &&
                switch_retry_in_ <= 0.0f)
            {
                switch_wait_ = 0.0f;
                src.launch(switch_target_);
            }
            else if (switch_wait_ <= 0.0f)
            {
                switch_total_ = 0.0f;
                toasts_.push(ui::StatusKind::danger, "Das laufende Spiel ist nicht beendet",
                             "Bitte über die PS-Taste schließen und dann noch einmal starten.");
            }
        }
        if (leave_in_ > 0.0f)
        {
            leave_in_ -= dt;
            if (leave_in_ <= 0.0f)
                src.quit_app();
        }

        if (input.is_pressed(Action::r3))
            src.debug_cycle_link();
        update_link(input, feedback);
        update_selfupdate(dt, feedback);

        if (data_.link == Link::online)
            route(input, feedback);
        // The worker fetches the cover of the game in focus before the others.
        if (const ps5cc::Game *g = focused_game())
            ps5cc::covers().prefer(g->id);

        if (pending_target_ > 0)
        {
            apply_in_ -= dt;
            if (apply_in_ <= 0.0f)
                apply_target();
        }

        nav_.update(dt);
        cooling_tabs_.update(dt);
        games_tabs_.update(dt);
        nav_veil_.target = nav_focus_ ? 1.0f : 0.0f;
        if (!nav_focus_ && nav_veil_.value < 0.02f)
            nav_.style.theme = theme_;
        nav_veil_.update(dt, 16.0f);
        gauge_.update(dt);
        chart_.update(dt);
        games_.update(dt);
        game_info_.update(dt);
        details_.update(dt);
        sheet_.update(dt);
        tools_.update(dt);
        extras_.update(dt);
        history_ask_.update(dt);
        for (ui::ProgressBar &bar : bars_)
            bar.update(dt);
        history_.update(dt);
        {
            // Every page asks for the cover of its focused row; only the page in front is heard.
            const ps5cc::Page *front = current_page();
            for (const std::unique_ptr<ps5cc::Page> &page : pages_)
            {
                ps5cc::covers().listen(page.get() == front);
                page->update(dt);
            }
            ps5cc::covers().listen(true);
        }
        menu_.update(dt);
        language_menu_.update(dt);
        link_dialog_.update(dt);
        upd_dialog_.update(dt);
        hints_dialog_.update(dt);
        update_overheat(feedback);
        oh_banner_.update(dt);
        upd_banner_.update(dt);
        // A notification waits while a window or menu is open: it lies under it (drawn before
        // the overlays) and its time does not run, so it is read once the window has closed
        // (audit 08.12.2026: toasts covered menu rows, the QR code and the window's hints).
        if (!overlay_open())
            toasts_.update(dt, feedback);
        loader_.update(dt);
        for (ui::Chip &chip : chips_)
            chip.update(dt);
        job_focus_amount_.target(job_rect(job_focus_));
        job_focus_amount_.update(dt, 18.0f);
        target_bump_.update(dt, 8.0f);
        target_refusal_.update(dt, 9.0f);
    }

    // A window, a menu or a page's own dialog is open (the notifications wait under it).
    bool overlay_open() const
    {
        const ps5cc::Page *page = current_page();
        return sheet_.is_open() || link_dialog_.is_open() || upd_dialog_.is_open() ||
               hints_dialog_.is_open() || tools_.modal() || extras_.modal() ||
               history_ask_.is_open() || menu_.is_open() || language_menu_.is_open() ||
               (page != nullptr && page->modal());
    }

    void draw(app::Frame &frame) const override
    {
        frame.backdrop = theme_.backdrop;
        frame.backdrop.time = clock_;
        const ps5cc::Page *page = current_page();
        frame.glass = sheet_.visible() || link_dialog_.visible() || upd_dialog_.visible() ||
                      hints_dialog_.visible() || tools_.visible() || extras_.visible() ||
                      history_ask_.is_open() || (page != nullptr && page->modal());

        ui::Canvas canvas{frame.scene, context_.fonts, 0, clock_};
        draw_area_picture(canvas);
        draw_header(canvas);
        switch (view())
        {
        case kCooling:
            draw_cooling(canvas);
            break;
        case kGames:
            draw_games(canvas);
            break;
        case kJobs:
            draw_jobs(canvas);
            break;
        case kPlaceholder:
            draw_placeholder(canvas);
            break;
        default:
            if (page != nullptr)
                page->draw(canvas);
            break;
        }
        draw_nav(canvas);
        draw_footer(canvas);

        ui::Canvas top{frame.overlay, context_.fonts, frame.glass_texture, clock_};
        toasts_.draw(top);
        if (page != nullptr)
            page->draw_overlay(top);
        sheet_.draw(top);
        tools_.draw_overlay(top);
        extras_.draw_overlay(top);
        history_ask_.draw(top);
        if (oh_banner_.visible())
            oh_banner_.draw(top);
        else if (upd_banner_.visible())
            upd_banner_.draw(top);
        menu_.draw(top);
        language_menu_.draw(top);
        if (loader_.visible())
            loader_.draw(top);
        upd_dialog_.draw(top);
        hints_dialog_.draw(top);
        link_dialog_.draw(top);
    }

    std::span<const app::TourStep> tour() const override
    {
        // PC preview, PS5CC_DEMO_DFHINTS=1 (mock_source.cpp): what Dump Forge said about a
        // conversion - the job's card, the window □ opens, the queue's entry. A tour of its own,
        // so the long one keeps its times.
        static constexpr app::TourStep kHints[] = {
            {1.0f, 0, Direction::none},
            // Spiele, then its last tab: Aufträge
            {0.5f, action_bit(Action::page_next)},
            {0.3f, action_bit(Action::jump_next)},
            {0.3f, action_bit(Action::jump_next)},
            {0.3f, action_bit(Action::jump_next)},
            {0.3f, action_bit(Action::jump_next)},
            {0.3f, action_bit(Action::jump_next)},
            {0.3f, action_bit(Action::jump_next)},
            {0.3f, action_bit(Action::jump_next)},
            {0.6f, 0, Direction::none},
            {0.2f, 0, Direction::down},
            {0.9f, 0, Direction::none, "hinweise-karte"},
            {0.3f, action_bit(Action::west)},
            {0.9f, 0, Direction::none, "hinweise-fenster"},
            {0.3f, action_bit(Action::confirm)},
            {0.4f, 0, Direction::none},
            {0.3f, action_bit(Action::north)},
            {0.9f, 0, Direction::none, "hinweise-warteschlange"},
            {0.3f, action_bit(Action::back)},
            {0.5f},
        };
        if (const char *demo = std::getenv("PS5CC_DEMO_DFHINTS"); demo && std::atoi(demo) == 1)
            return kHints;
        static constexpr app::TourStep kTour[] = {
            {1.4f, 0, Direction::none, "kuehlung"},
            {0.25f, 0, Direction::right},
            {0.25f, 0, Direction::right},
            {0.2f, 0, Direction::none, "ziel-aendern"},
            {0.2f, action_bit(Action::confirm)},
            {0.9f, 0, Direction::none, "ziel-uebernommen"},
            {0.5f, action_bit(Action::jump_next)},
            {1.0f, 0, Direction::none, "einstellungen"},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::right},
            {0.9f, 0, Direction::none, "einstellung-geaendert"},
            // Phase 8: warnings, the light bar, the game profiles, then the night mode and the test
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.6f, 0, Direction::none, "einstellungen-warnungen"},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.6f, 0, Direction::none, "einstellungen-lichtleiste"},
            // (the app's own update, the mic button display and the background pause moved to
            // System → Konsole, 12.12.2026: their steps are there)
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.6f, 0, Direction::none, "einstellungen-spielprofile"},
            // the suggestions from the measured sessions (28.11.2026), then a kept profile's effect
            {0.2f, 0, Direction::down},
            {0.8f, 0, Direction::none, "einstellungen-vorschlag"},
            {0.2f, 0, Direction::down},
            {0.8f, 0, Direction::none, "einstellungen-vorschlag-leise"},
            {0.2f, 0, Direction::down},
            {0.8f, 0, Direction::none, "einstellungen-wirkung"},
            {0.2f, 0, Direction::down},
            {0.8f, 0, Direction::none, "einstellungen-wirkung-gemessen"},
            // the over-temperature protection (02.12.2026): off from the factory, then switched on
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.8f, 0, Direction::none, "einstellungen-uebertemperatur"},
            {0.3f, action_bit(Action::confirm)},
            {0.9f, 0, Direction::none, "einstellungen-uebertemperatur-an"},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.6f, 0, Direction::none, "einstellungen-experte"},
            {0.2f, 0, Direction::down},
            {0.6f, 0, Direction::none, "einstellungen-aufbewahren"},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {4.0f, 0, Direction::none, "selbsttest"},
            // Lüfterkurve (16.11.2026): the curve with the cursor at the temperature of now, then
            // moved right
            {0.5f, action_bit(Action::jump_next)},
            {1.4f, 0, Direction::none, "luefterkurve"},
            {0.2f, 0, Direction::right},
            {0.2f, 0, Direction::right},
            {0.2f, 0, Direction::right},
            {0.6f, 0, Direction::none, "luefterkurve-cursor"},
            // Verlauf (08.12.2026): the long-term history at now, the cursor in the night's game,
            // the question before it is reset
            {0.5f, action_bit(Action::jump_next)},
            {1.6f, 0, Direction::none, "verlauf"},
            {0.15f, 0, Direction::left},
            {0.15f, 0, Direction::left},
            {0.15f, 0, Direction::left},
            {0.15f, 0, Direction::left},
            {0.15f, 0, Direction::left},
            {0.15f, 0, Direction::left},
            {0.15f, 0, Direction::left},
            {0.15f, 0, Direction::left},
            {0.6f, 0, Direction::none, "verlauf-cursor"},
            {0.3f, action_bit(Action::west)},
            {0.8f, 0, Direction::none, "verlauf-loeschen"},
            {0.4f, action_bit(Action::back)},
            {0.3f, action_bit(Action::page_next)},
            {0.9f, 0, Direction::down},
            {0.35f, 0, Direction::down},
            {0.8f, 0, Direction::none, "spiele"},
            // Neon Courier (second row) is mounted and does not run: its row is marked, the info
            // names why it matters, and its menu says "Aushängen" frees the other launches
            {0.2f, 0, Direction::up},
            {0.6f, 0, Direction::none, "spiele-eingehaengt"},
            {0.4f, action_bit(Action::west)},
            {0.7f, 0, Direction::none, "aktionen-eingehaengt"},
            {0.3f, action_bit(Action::back)},
            // (Here the tour opened Konvertieren of Neon Courier for the check without Dump Forge.
            // Dump Forge is part of the app and always there, so that picture left on 27.12.2026;
            // the wait keeps the times of the pictures after it.)
            {4.942f, 0, Direction::none},
            {0.3f, 0, Direction::down},
            // the running game (Crash, first row) has "Spiel beenden" on top of its menu
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            {0.4f, action_bit(Action::west)},
            {0.7f, 0, Direction::none, "aktionen-laufend"},
            // Konvertieren of the running game: the check names it in red (and the name row with
            // the template, then the keyboard)
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.9f, 0, Direction::none},
            // "Ziel" is the row below the format (the two rows of Dump Forge that stood between
            // them left on 27.12.2026; the wait keeps the times of the tour as they were)
            {0.4f, 0, Direction::none},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::right},
            {0.8f, 0, Direction::none, "plan-konvertieren-laeuft"},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.2f, 0, Direction::right},
            {0.7f, 0, Direction::none, "plan-konvertieren-name"},
            {0.2f, 0, Direction::right},
            {0.8f, 0, Direction::none, "name-tastatur"},
            {0.3f, action_bit(Action::back)},
            {0.3f, action_bit(Action::back)},
            {0.2f, 0, Direction::down},
            {0.35f, 0, Direction::down},
            {0.2f, action_bit(Action::north)},
            {0.9f, 0, Direction::none, "details"},
            {0.2f, action_bit(Action::back)},
            // the firmware a game asks for is newer than the console's (23.11.2026): Neon Harbor
            // (KrakenMount, SDK 12.00) starts, Double Dragon Revive (SDK 13.00) does not; back to
            // ASTRO BOT after
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.2f, action_bit(Action::north)},
            {0.9f, 0, Direction::none, "details-sdk-passt"},
            {0.2f, action_bit(Action::back)},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.2f, action_bit(Action::north)},
            {0.9f, 0, Direction::none, "details-sdk-zu-neu"},
            {0.2f, action_bit(Action::back)},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.6f, action_bit(Action::confirm)},
            {0.9f, 0, Direction::none, "spielwechsel"},
            {0.2f, action_bit(Action::back)},
            // The game tools on ASTRO BOT (an ffpkg image): the menu, then each plan.
            {0.4f, action_bit(Action::west)},
            {0.7f, 0, Direction::none, "aktionen-menue"},
            // the menu wraps: two up are "Aushängen" near its end, with "Einhängen" (or "Neu
            // einhängen" for a mounted game) above
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            {6.0f, 0, Direction::none,
             "aktionen-einhaengen"}, // after the notices of the start have gone
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, action_bit(Action::confirm)},
            {0.4f, 0, Direction::none, "plan-laedt"},
            {0.5f, 0, Direction::right},
            {0.7f, 0, Direction::none, "plan-kopieren"},
            // 27.11.2026: B, "Spielbar mit Kraken Mount" (Kraken-Games), and back to A
            {0.4f, 0, Direction::right},
            {0.7f, 0, Direction::none, "plan-kopieren-kraken"},
            {0.4f, 0, Direction::left},
            // "Original danach" (18.11.2026): down past the drives to the row, then each way: the
            // delete asks first (back leaves it), a move with a good folder, the keyboard for the
            // folder, a drive without room (red, the start is held back)
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.6f, 0, Direction::none, "kopieren-original"},
            {0.2f, 0, Direction::right},
            {0.7f, 0, Direction::none, "kopieren-original-loeschen"},
            {0.3f, action_bit(Action::north)},
            {0.8f, 0, Direction::none, "kopieren-original-frage"},
            {0.3f, action_bit(Action::back)},
            {0.2f, 0, Direction::right},
            {0.9f, 0, Direction::none, "kopieren-original-verschieben"},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "kopieren-original-ordner"},
            {0.3f, action_bit(Action::back)},
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::left},
            {0.2f, 0, Direction::left},
            {0.8f, 0, Direction::none, "kopieren-original-fehler"},
            {0.2f, action_bit(Action::back)},
            {0.4f, action_bit(Action::west)},
            {0.3f, 0, Direction::down},
            {0.2f, action_bit(Action::confirm)},
            // the focus is on "Format". The rows of Dump Forge below it ("Neue Fassung laden",
            // which loaded a newer one from GitHub, and "Anleitung") left on 27.12.2026: the app
            // uses only the Dump Forge it carries. The waits stand for their steps and keep the
            // times of the tour as they were.
            {1.2f, 0, Direction::none},
            {0.8f, 0, Direction::none, "plan-konvertieren"},
            // the debug FPKG: the format with a level (the wait also holds the two frames the
            // pictures of the rows that left took)
            {3.342f, 0, Direction::none},
            {0.2f, 0, Direction::right},
            {0.2f, 0, Direction::right},
            {0.8f, 0, Direction::none, "plan-konvertieren-fpkg"},
            // DLC as packages of their own: this game lies in AMPR packs, so the row below the
            // format says why there are none (focused: its reason)
            {0.4f, 0, Direction::none},
            {0.2f, 0, Direction::down},
            {0.8f, 0, Direction::none, "plan-konvertieren-dlc"},
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::left},
            {0.2f, 0, Direction::left},
            {0.8f, 0, Direction::none},
            // down to "4. Prüfung danach" (the target and the drives in between: six rows below the
            // format), then "Schnell"
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::right},
            {0.8f, 0, Direction::none, "plan-konvertieren-pruefung"},
            // "Original danach" under the name: kept (the note about the folder ShadowMountPlus
            // searches), then moved: the conversion starts with the original to go afterwards
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.8f, 0, Direction::none, "plan-konvertieren-original"},
            {0.2f, 0, Direction::right},
            {0.2f, 0, Direction::right},
            {0.9f, 0, Direction::none, "plan-konvertieren-verschieben"},
            {0.2f, action_bit(Action::north)},
            {1.2f, 0, Direction::none, "auftrag-laeuft"},
            // the steps of the conversion with their times, then its queue (one finished, one that
            // stopped, one waiting) and its start
            {0.8f, 0, Direction::none, "auftrag-stufen"},
            {0.3f, action_bit(Action::north)},
            {0.9f, 0, Direction::none, "warteschlange"},
            // the entry that failed: its words are longer than the list's one line and are written
            // out below it (the wait after it is shorter by these two steps)
            {0.2f, 0, Direction::down},
            {0.6f, 0, Direction::none, "warteschlange-fehler"},
            // the queue closed: when the conversion is through the card says what becomes of the
            // original (first while it is moved, then when it has been)
            {0.3f, action_bit(Action::back)},
            {20.7f, 0, Direction::none, "auftrag-original-laeuft"},
            {3.5f, 0, Direction::none, "auftrag-original-fertig"},
            {0.3f, action_bit(Action::north)},
            {0.6f, 0, Direction::none},
            {0.3f, action_bit(Action::north)},
            {28.0f, 0, Direction::none, "warteschlange-laeuft"},
            {0.3f, action_bit(Action::back)},
            // from Aufträge back to Bibliothek: seven tabs since PS4 PKG von USB left (13.12.2026;
            // one step too few leaves the tour on Spielzeit, and every picture after it with it).
            // The wait in place of the eighth keeps the times of the pictures after it.
            {0.3f, action_bit(Action::jump_prev)},
            {0.3f, action_bit(Action::jump_prev)},
            {0.3f, action_bit(Action::jump_prev)},
            {0.3f, action_bit(Action::jump_prev)},
            {0.3f, action_bit(Action::jump_prev)},
            {0.3f, action_bit(Action::jump_prev)},
            {0.3f, action_bit(Action::jump_prev)},
            {0.3f, 0, Direction::none},
            {0.5f, action_bit(Action::west)},
            {0.3f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, action_bit(Action::confirm)},
            {1.0f, 0, Direction::none, "plan-verschieben"},
            {0.2f, action_bit(Action::back)},
            {0.4f, action_bit(Action::west)},
            {0.3f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, action_bit(Action::confirm)},
            {1.0f, 0, Direction::none, "plan-entpacken"},
            // "Abbild danach löschen" is the row "Original danach" now: down past the drives to it,
            // then "Löschen" and "Verschieben"
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::right},
            {0.7f, 0, Direction::none, "entpacken-original-loeschen"},
            {0.2f, 0, Direction::right},
            {0.9f, 0, Direction::none, "entpacken-original-verschieben"},
            {0.2f, action_bit(Action::back)},
            {0.4f, action_bit(Action::west)},
            {0.3f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, action_bit(Action::confirm)},
            {1.0f, 0, Direction::none, "abbild-pruefen"},
            {0.2f, action_bit(Action::back)},
            {0.4f, action_bit(Action::west)},
            {0.3f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, action_bit(Action::confirm)},
            // Löschen asks first: the plan, the names, the focus on "Abbrechen"; back leaves it
            {1.2f, 0, Direction::none, "loeschen-rueckfrage"},
            {0.4f, action_bit(Action::back)},
            {0.3f, action_bit(Action::jump_prev)},
            {0.3f, action_bit(Action::jump_prev)},
            {0.3f, action_bit(Action::jump_prev)},
            {0.3f, action_bit(Action::jump_prev)},
            {0.3f, action_bit(Action::jump_prev)},
            {0.3f, action_bit(Action::jump_prev)},
            {0.3f, action_bit(Action::jump_prev)},
            // A PS4 title (Two Point Hospital, a folder): for A and C only USB and M.2, the
            // console's own storage is greyed out.
            {0.4f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.4f, action_bit(Action::west)},
            {0.3f, 0, Direction::down},
            {0.2f, action_bit(Action::confirm)},
            {1.0f, 0, Direction::none, "plan-ps4"},
            // the PS4 package with its trophies: its first and its last level, then back
            {0.2f, 0, Direction::right},
            {0.2f, 0, Direction::right},
            {0.2f, 0, Direction::right},
            {0.8f, 0, Direction::none, "plan-ps4-pkg"},
            {0.2f, 0, Direction::right},
            {0.2f, 0, Direction::right},
            {0.2f, 0, Direction::right},
            {0.8f, 0, Direction::none, "plan-ps4-pkg-unkomprimiert"},
            {0.2f, 0, Direction::left},
            {0.2f, 0, Direction::left},
            {0.2f, 0, Direction::left},
            {0.2f, 0, Direction::left},
            {0.2f, 0, Direction::left},
            {0.2f, 0, Direction::left},
            // exFAT and ffpkg of a PS4 title: the row of packing is greyed out, with the reason
            {0.2f, 0, Direction::right},
            {0.2f, 0, Direction::down},
            {0.7f, 0, Direction::none, "plan-packen-ps4"},
            // The PS4 title as Ziel A: the console's own storage is greyed out with the reason; as
            // Ziel B (13.12.2026) every drive is offered, the M.2 expansion too
            // (B is chosen since the PS4 package was looked at above: one to the left)
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::left},
            {0.8f, 0, Direction::none, "plan-ps4-homebrew"},
            {0.2f, 0, Direction::right},
            {0.8f, 0, Direction::none, "plan-ps4-kraken"},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.6f, 0, Direction::none, "plan-ps4-kraken-m2-frei"},
            {0.2f, action_bit(Action::back)},
            // Lighthouse Keeper, the last of the list: a PS4 game dumped with its update installed
            // is marked as an update. The PS4 package is greyed out with the reason; the switch
            // "Das ist das ganze Spiel" under the format makes it free. Then back to where the
            // tour stood.
            {0.3f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.4f, action_bit(Action::west)},
            {0.3f, 0, Direction::down},
            {0.2f, action_bit(Action::confirm)},
            {1.0f, 0, Direction::none},
            {0.2f, 0, Direction::right},
            {0.2f, 0, Direction::right},
            {0.2f, 0, Direction::right},
            {0.8f, 0, Direction::none, "plan-ps4-ganzes-spiel-aus"},
            {0.2f, 0, Direction::down},
            {0.2f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "plan-ps4-ganzes-spiel-an"},
            {0.2f, action_bit(Action::back)},
            {0.3f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            // Arcade Game Zone (a PS5 folder that lies in LZ4 packs already): the row of packing is
            // greyed out with the reason
            {0.3f, 0, Direction::up},
            {0.4f, action_bit(Action::west)},
            {0.3f, 0, Direction::down},
            {0.2f, action_bit(Action::confirm)},
            {0.9f, 0, Direction::none},
            // the exFAT image is the first format since 28.12.2026: the two steps to it are waits
            {0.2f, 0, Direction::none},
            {0.2f, 0, Direction::none},
            {0.2f, 0, Direction::down},
            {0.8f, 0, Direction::none, "plan-packen-gepackt"},
            {0.3f, action_bit(Action::back)},
            // Arkanoid (a PS5 folder that is not in packs): exFAT can pack it while it is written;
            // no packs, LZ4 with its level (the runtime is always AMPR EMU NG since Dump Forge
            // 0.6.0, there is no row for it any more), zstd with its levels
            {0.3f, 0, Direction::down},
            {0.3f, 0, Direction::down},
            {0.4f, action_bit(Action::west)},
            {0.3f, 0, Direction::down},
            {0.2f, action_bit(Action::confirm)},
            {0.9f, 0, Direction::none},
            // the exFAT image is the first format since 28.12.2026: the two steps to it are waits
            {0.2f, 0, Direction::none},
            {0.2f, 0, Direction::none},
            {0.2f, 0, Direction::down},
            {0.8f, 0, Direction::none, "plan-packen-aus"},
            {0.2f, 0, Direction::right},
            {0.8f, 0, Direction::none, "plan-packen-lz4"},
            {0.2f, 0, Direction::right},
            {0.8f, 0, Direction::none, "plan-packen-zstd"},
            // back to LZ4, the target "A": the check (the packing warns, Dump Forge is there).
            // Three rows down (the level, the AMPR index, the target); the two waits stand for the
            // rows of Dump Forge that left on 27.12.2026
            {0.2f, 0, Direction::left},
            {0.15f, 0, Direction::none},
            {0.15f, 0, Direction::none},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.2f, 0, Direction::right},
            {0.9f, 0, Direction::none, "plan-packen-pruefung"},
            // started: the card measures the game first, then says how far the packing and writing
            // have come, with the steps
            {0.2f, action_bit(Action::north)},
            {0.6f, 0, Direction::none, "auftrag-packen-vermessen"},
            {2.4f, 0, Direction::none, "auftrag-packen-schreibt"},
            // back to Bibliothek (seven tabs, a wait for the eighth as above), the same game with
            // zstd into the queue
            {0.2f, action_bit(Action::jump_prev)},
            {0.2f, action_bit(Action::jump_prev)},
            {0.2f, action_bit(Action::jump_prev)},
            {0.2f, action_bit(Action::jump_prev)},
            {0.2f, action_bit(Action::jump_prev)},
            {0.2f, action_bit(Action::jump_prev)},
            {0.2f, action_bit(Action::jump_prev)},
            {0.2f, 0, Direction::none},
            {0.4f, action_bit(Action::west)},
            {0.3f, 0, Direction::down},
            {0.2f, action_bit(Action::confirm)},
            {0.9f, 0, Direction::none},
            // the exFAT image is the first format since 28.12.2026: the two steps to it are waits
            {0.2f, 0, Direction::none},
            {0.2f, 0, Direction::none},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::right},
            {0.2f, 0, Direction::right},
            {0.15f, 0, Direction::none},
            {0.15f, 0, Direction::none},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.2f, 0, Direction::right},
            {0.9f, 0, Direction::none, "plan-packen-zstd-pruefung"},
            {0.3f, action_bit(Action::west)},
            {0.9f, 0, Direction::none, "warteschlange-packen"},
            {0.3f, action_bit(Action::back)},
            {0.3f, 0, Direction::up},
            // the extras of the focused game (a folder), its APR-EMU versions, the LZ4 settings;
            // the library tools
            {0.6f, action_bit(Action::back)},
            {0.6f, action_bit(Action::back)},
            {0.6f, action_bit(Action::west)},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.6f, 0, Direction::none, "spiel-menue"},
            {0.3f, action_bit(Action::confirm)},
            {0.9f, 0, Direction::none, "extras"},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "extras-versionen"},
            // AMPR EMU NG built in: with the automatic fakelib update of ShadowMountPlus on, the
            // app asks first whether to switch it off; "Ja" changes the setting and the NG file
            // goes in (the first row is "Ablage" when the game is an image: one down to NG)
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "extras-ng-version"},
            {0.3f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "extras-ng-frage"},
            {0.3f, action_bit(Action::confirm)},
            {1.0f, 0, Direction::none, "extras-ng-hinweis"},
            // the settings of the zstd packs (AMPR EMU NG): the sixth action of the page, and the
            // focus came back to the second one
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.7f, 0, Direction::none, "extras-lz4-zstd"},
            {0.3f, action_bit(Action::confirm)},
            {0.9f, 0, Direction::none, "extras-zstd-einstellungen"},
            {0.3f, action_bit(Action::back)},
            {0.3f, action_bit(Action::back)},
            // an image: the extras entry names only what works there
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            {0.4f, action_bit(Action::west)},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.6f, 0, Direction::none, "spiel-menue-abbild"},
            {0.3f, action_bit(Action::back)},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.4f, action_bit(Action::west)},
            {0.2f, 0, Direction::up},
            {0.3f, action_bit(Action::confirm)},
            {0.9f, 0, Direction::none, "bibliothek-werkzeuge"},
            {0.3f, action_bit(Action::back)},
            // Spiele → Spielzeit, then Spielstände (a game picked off with the X button, the
            // triangle menu), then Pakete.
            {0.5f, action_bit(Action::jump_next)},
            {1.0f, 0, Direction::none, "spielzeit"},
            // the history asks before it goes
            {0.4f, action_bit(Action::north)},
            {0.2f, 0, Direction::up}, // the menu opens on "Neu laden", below the red row
            {0.3f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "spielzeit-loeschen"},
            {0.4f, action_bit(Action::back)},
            {0.5f, action_bit(Action::jump_next)},
            {1.0f, 0, Direction::none, "spielstaende"},
            // the start (22.12.2026): four tiles, the newest backups. "Jetzt sichern": a game
            // picked off with the X button, the triangle menu and its drive.
            {0.3f, action_bit(Action::confirm)},
            {0.7f, 0, Direction::none, "spielstaende-sichern"},
            {0.3f, action_bit(Action::confirm)},
            {0.4f, action_bit(Action::north)},
            {0.7f, 0, Direction::none, "spielstaende-menue"},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.7f, 0, Direction::none, "spielstaende-ziel"},
            {0.3f, action_bit(Action::back)},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            // the emulator's saves (ProsperoEden), then back to the start
            {0.6f, 0, Direction::none, "spielstaende-emulator"},
            {0.3f, action_bit(Action::back)},
            // the automatic backup: its menu with the choice of how many stay (07.12.2026)
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.6f, 0, Direction::none, "spielstaende-automatik"},
            {0.4f, action_bit(Action::confirm)},
            {0.7f, 0, Direction::none, "spielstaende-automatik-menue"},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.7f, 0, Direction::none, "spielstaende-automatik-behalten"},
            {0.3f, action_bit(Action::back)},
            // the newest backup on the start: X opens "Zurückspielen" on it (22.12.2026), where
            // the games of each backup are ticked with X and put back from the backup's menu
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.6f, 0, Direction::none, "spielstaende-zuletzt"},
            {0.3f, action_bit(Action::confirm)},
            {0.7f, 0, Direction::none, "spielstaende-zurueck"},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.7f, 0, Direction::none, "spielstaende-zurueck-auswahl"},
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            {0.3f, action_bit(Action::confirm)},
            {0.7f, 0, Direction::none, "spielstaende-zurueck-menue"},
            {0.3f, action_bit(Action::back)},
            {0.3f, action_bit(Action::back)},
            // "Zurückspielen": every backup
            {0.3f, action_bit(Action::confirm)},
            {0.7f, 0, Direction::none, "spielstaende-sicherungen"},
            {0.3f, action_bit(Action::back)},
            // "Andere Konsole": a game read out as ZIP files, then the ZIP files of the drives:
            // look at one (✕), the menu with the users, one the console turns into the classic
            // layout, one it cannot take (the card says why)
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.7f, 0, Direction::none, "spielstaende-andere-konsole"},
            // two games ticked with X, then Mehr: "Ausgewählte auslesen"
            {0.3f, action_bit(Action::confirm)},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.4f, action_bit(Action::north)},
            {0.7f, 0, Direction::none, "spielstaende-zip-auslesen"},
            {0.3f, action_bit(Action::back)},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.6f, 0, Direction::none, "spielstaende-zip"},
            {0.3f, action_bit(Action::confirm)},
            {0.9f, 0, Direction::none, "spielstaende-zip-menue"},
            {0.3f, action_bit(Action::back)},
            {0.2f, 0, Direction::up},
            {0.3f, action_bit(Action::confirm)},
            {0.9f, 0, Direction::none, "spielstaende-zip-umgewandelt"},
            {0.3f, action_bit(Action::back)},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.9f, 0, Direction::none, "spielstaende-zip-abgelehnt"},
            // its menu offers only "ZIP-Datei löschen": closed here, then back to the start, else
            // the next tab press goes to the menu
            {0.3f, action_bit(Action::back)},
            {0.3f, action_bit(Action::back)},
            // "Zurückspielen" once more: the oldest backup holds more games than the list shows
            // at first (its last row shows them all), then the two games ticked above go back in
            // one job: the card while the first one runs, and what it says at the end
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            {0.3f, action_bit(Action::confirm)},
            {0.12f, 0, Direction::down},
            {0.12f, 0, Direction::down},
            {0.12f, 0, Direction::down},
            {0.12f, 0, Direction::down},
            {0.12f, 0, Direction::down},
            {0.12f, 0, Direction::down},
            {0.12f, 0, Direction::down},
            {0.12f, 0, Direction::down},
            {0.12f, 0, Direction::down},
            {0.12f, 0, Direction::down},
            {0.12f, 0, Direction::down},
            {0.12f, 0, Direction::down},
            {0.12f, 0, Direction::down},
            {0.12f, 0, Direction::down},
            {0.12f, 0, Direction::down},
            {0.12f, 0, Direction::down},
            {0.12f, 0, Direction::down},
            {0.12f, 0, Direction::down},
            {0.12f, 0, Direction::down},
            {0.12f, 0, Direction::down},
            {0.12f, 0, Direction::down},
            {0.12f, 0, Direction::down},
            {0.12f, 0, Direction::down},
            {0.12f, 0, Direction::down},
            {0.12f, 0, Direction::down},
            {0.12f, 0, Direction::down},
            {0.12f, 0, Direction::down},
            {0.7f, 0, Direction::none, "spielstaende-alle-zeigen"},
            {0.12f, 0, Direction::up},
            {0.12f, 0, Direction::up},
            {0.12f, 0, Direction::up},
            {0.12f, 0, Direction::up},
            {0.12f, 0, Direction::up},
            {0.12f, 0, Direction::up},
            {0.12f, 0, Direction::up},
            {0.12f, 0, Direction::up},
            {0.12f, 0, Direction::up},
            {0.12f, 0, Direction::up},
            {0.12f, 0, Direction::up},
            {0.12f, 0, Direction::up},
            {0.12f, 0, Direction::up},
            {0.12f, 0, Direction::up},
            {0.12f, 0, Direction::up},
            {0.12f, 0, Direction::up},
            {0.12f, 0, Direction::up},
            {0.12f, 0, Direction::up},
            {0.12f, 0, Direction::up},
            {0.3f, action_bit(Action::confirm)},
            {0.3f, action_bit(Action::confirm)},
            {0.9f, 0, Direction::none, "spielstaende-serie-laeuft"},
            {4.5f, 0, Direction::none, "spielstaende-serie-fertig"},
            {0.3f, action_bit(Action::back)},
            // Spiele → Pakete: the list, an install started with ✕, one more into the queue with □,
            // the △ menu.
            {0.5f, action_bit(Action::jump_next)},
            {1.0f, 0, Direction::none, "pakete"},
            {0.3f, action_bit(Action::confirm)},
            {3.5f, 0, Direction::none, "paket-installation"},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::west)},
            {0.8f, 0, Direction::none, "paket-warteschlange"},
            {0.3f, action_bit(Action::north)},
            {0.8f, 0, Direction::none, "pakete-menue"},
            // Aufteilen, once the install has ended: last in the menu (it wraps), then the drive,
            // then the size of a part
            {0.3f, action_bit(Action::back)},
            {3.0f, 0, Direction::none},
            {0.3f, action_bit(Action::north)},
            {0.2f, 0, Direction::up},
            {0.3f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "paket-aufteilen-ziel"},
            {0.3f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "paket-aufteilen-groesse"},
            {0.3f, action_bit(Action::back)},
            // Spiele → KrakenMount: the old PS4Mount games on top (13.12.2026), then the list of
            // Kraken Mount, □ on a game, △.
            {0.5f, action_bit(Action::jump_next)},
            {1.0f, 0, Direction::none, "fpkg"},
            // the third old game cannot go (its drive is missing), then the row that hands them
            // over and the triangle menu with the same entry
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.6f, 0, Direction::none, "fpkg-alt-nicht-erreichbar"},
            {0.2f, 0, Direction::down},
            {0.6f, 0, Direction::none, "fpkg-alt-uebergeben"},
            {0.4f, action_bit(Action::north)},
            {0.7f, 0, Direction::none, "fpkg-alt-menue"},
            {0.3f, action_bit(Action::back)},
            // handed over (the preview moves one game every 1.5 s): running, then the results
            {0.3f, action_bit(Action::confirm)},
            {0.6f, 0, Direction::none, "fpkg-alt-laeuft"},
            {3.0f, 0, Direction::none, "fpkg-alt-fertig"},
            {0.2f, 0, Direction::down},
            {0.6f, 0, Direction::none, "fpkg-alt-ergebnis"},
            // past the second result and the section's title to the first game of Kraken Mount
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            // the first game (Lantern Pass) is also at ShadowMountPlus: "KONFLIKT"; the second is a
            // game folder: the info says that folders are ShadowMountPlus's business
            {0.2f, 0, Direction::down},
            {0.6f, 0, Direction::none, "fpkg-ordner"},
            {0.2f, 0, Direction::up},
            {0.3f, action_bit(Action::west)},
            {0.7f, 0, Direction::none, "fpkg-aktionen"},
            {0.3f, action_bit(Action::back)},
            {0.4f, action_bit(Action::north)},
            {0.7f, 0, Direction::none, "fpkg-mehr"},
            {0.3f, action_bit(Action::back)},
            // Kraken Mount 0.4.2: the fourth game is an image ("Abbild (exfat)"); its Quelle and
            // the delete question name the image file, not Kraken Mount's mount of it
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.6f, 0, Direction::none, "fpkg-abbild"},
            {0.3f, action_bit(Action::west)},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.7f, 0, Direction::none, "fpkg-abbild-loeschen"},
            {0.3f, action_bit(Action::back)},
            // a game handed over from PS4Mount: Kraken Mount lists it as "PS4-PKG"
            {0.2f, 0, Direction::down},
            {0.6f, 0, Direction::none, "fpkg-ps4-pkg"},
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            // Spiele → Disc (the preview has a drive): the list, a running disc game dumped with ✕,
            // △ and the settings.
            {0.5f, action_bit(Action::jump_next)},
            {1.0f, 0, Direction::none, "disc"},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.9f, 0, Direction::none, "disc-dump"},
            {0.4f, action_bit(Action::north)},
            {0.7f, 0, Direction::none, "disc-menue"},
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            {0.2f, 0,
             Direction::up}, // wraps to the end: Ereignisse, Größen, neu suchen, Dump-Einstellungen
            {0.3f, action_bit(Action::confirm)},
            {0.9f, 0, Direction::none, "disc-einstellungen"},
            // the row "Ordner": ✕ opens the keyboard (16.11.2026), ○ closes it again
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "disc-ordner"},
            {0.3f, action_bit(Action::back)},
            {0.3f, action_bit(Action::back)},
            // a game in the queue: ✕ opens its own settings (08.12.2026)
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.9f, 0, Direction::none, "disc-spiel-einstellungen"},
            {0.3f, action_bit(Action::back)},
            {0.5f, action_bit(Action::jump_next)},
            {1.0f, 0, Direction::none, "sicherungen"},
            {0.3f, action_bit(Action::west)},
            {0.7f, 0, Direction::none, "sicherungen-menue"},
            {0.3f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "sicherungen-loeschen"},
            {0.4f, action_bit(Action::back)},
            {0.5f, action_bit(Action::jump_next)},
            {1.0f, 0, Direction::none, "auftraege"},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, action_bit(Action::west)},
            {0.8f, 0, Direction::none, "abgebrochen"},
            {0.5f, action_bit(Action::menu)},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "sprachen"},
            {0.3f, action_bit(Action::back)},
            {0.5f, action_bit(Action::menu)},
            {0.8f, 0, Direction::none, "optionen"},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "ausschalten"},
            // Emulatoren (09.12.2026), directly under Spiele: the catalog's list in two sections,
            // one that needs an update, one that loads (the bar), one whose tile is still being
            // made, one to load, △ with the places, and the question before a delete.
            {0.5f, action_bit(Action::page_next)},
            {5.0f}, // the notices of the step before fade out
            {1.0f, 0, Direction::none, "emulatoren"},
            {0.2f, 0, Direction::down},
            {0.6f, 0, Direction::none, "emulatoren-update"},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.6f, 0, Direction::none, "emulatoren-laedt"},
            {0.3f, action_bit(Action::west)},
            {0.7f, 0, Direction::none, "emulatoren-aktionen"},
            {0.3f, action_bit(Action::back)},
            {0.2f, 0, Direction::down},
            {0.6f, 0, Direction::none, "emulatoren-wartet"},
            {0.3f, action_bit(Action::west)},
            {0.7f, 0, Direction::none, "emulatoren-wartet-aktionen"},
            {0.3f, action_bit(Action::back)},
            {0.2f, 0, Direction::down},
            {0.6f, 0, Direction::none, "emulatoren-katalog"},
            {0.4f, action_bit(Action::north)},
            {0.7f, 0, Direction::none, "emulatoren-mehr"},
            {0.3f, action_bit(Action::back)},
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            {0.3f, action_bit(Action::west)},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "emulatoren-loeschen"},
            {0.3f, action_bit(Action::back)},
            // L2 / R2 turn a page of the list
            {0.3f, action_bit(Action::jump_next)},
            {0.9f, 0, Direction::none, "emulatoren-geblaettert"},
            {0.3f, action_bit(Action::jump_prev)},
            {0.5f, action_bit(Action::page_next)},
            {0.9f, 0, Direction::none, "dateien"},
            // a network share (21.12.2026): its place and menu, the shares of its server, the share
            // itself, a new connection; then removed, so that the rows below stay where they were
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.9f, 0, Direction::none, "dateien-netz-ort"},
            {0.3f, action_bit(Action::west)},
            {0.5f},
            {0.9f, 0, Direction::none, "dateien-netz-menue"},
            {0.3f, action_bit(Action::confirm)},
            {0.5f},
            {0.9f, 0, Direction::none, "dateien-netz-bearbeiten"},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.5f},
            {0.9f, 0, Direction::none, "dateien-netz-freigaben"},
            {0.3f, action_bit(Action::back)},
            {0.5f},
            {0.3f, action_bit(Action::confirm)},
            {0.5f},
            {0.9f, 0, Direction::none, "dateien-netz-ordner"},
            {0.3f, action_bit(Action::back)},
            {0.5f},
            {0.3f, action_bit(Action::north)},
            {0.5f},
            {0.15f, 0, Direction::down},
            {0.7f, 0, Direction::none, "dateien-netz-mehr"},
            {0.3f, action_bit(Action::confirm)},
            {0.5f},
            {0.9f, 0, Direction::none, "dateien-netz-neu"},
            {0.3f, action_bit(Action::confirm)},
            {0.5f},
            {0.7f, 0, Direction::none, "dateien-netz-adresse"},
            {0.3f, action_bit(Action::back)},
            {0.5f},
            {0.15f, 0, Direction::up},
            {0.3f, action_bit(Action::confirm)},
            {0.5f},
            {0.9f, 0, Direction::none, "dateien-netz-ftp"},
            {0.3f, action_bit(Action::confirm)},
            {0.5f},
            {0.9f, 0, Direction::none, "dateien-netz-webdav"},
            {0.3f, action_bit(Action::back)},
            {0.5f},
            {0.3f, action_bit(Action::west)},
            {0.5f},
            {0.15f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.5f},
            {0.9f, 0, Direction::none, "dateien-netz-entfernen"},
            {0.15f, 0, Direction::right},
            {0.3f, action_bit(Action::confirm)},
            {0.5f},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            // Stufe 3 (21.12.2026), in /data/Downloads: a payload started and added (its name is
            // taken), a package looked at, an image opened and closed (that ends at the places)
            {0.15f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.9f},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.9f},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.4f, action_bit(Action::west)},
            {0.7f, 0, Direction::none, "dateien-elf-menue"},
            {0.3f, action_bit(Action::confirm)},
            {0.7f, 0, Direction::none, "dateien-payload-starten"},
            {0.4f, action_bit(Action::back)},
            {0.4f, action_bit(Action::west)},
            {0.15f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.9f},
            {0.7f, 0, Direction::none, "dateien-payload-ersetzen"},
            {0.4f, action_bit(Action::back)},
            {0.15f, 0, Direction::down},
            {0.4f, action_bit(Action::west)},
            {0.3f, action_bit(Action::confirm)},
            {0.9f},
            {0.7f, 0, Direction::none, "dateien-pkg-infos"},
            {0.4f, action_bit(Action::back)},
            // Stufe 4 (21.12.2026): a ZIP looked at, its target typed, and unpacked; a 7z with a
            // password
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.4f, action_bit(Action::west)},
            {0.7f, 0, Direction::none, "dateien-zip-menue"},
            {0.3f, action_bit(Action::confirm)},
            {0.7f, 0, Direction::none, "dateien-zip-inhalt"},
            {0.3f, action_bit(Action::confirm)},
            {0.7f, 0, Direction::none, "dateien-zip-entpacken"},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.3f, action_bit(Action::confirm)},
            {0.7f, 0, Direction::none, "dateien-zip-ziel"},
            {0.4f, action_bit(Action::back)},
            {0.3f},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.7f, 0, Direction::none, "dateien-zip-namen"},
            {0.15f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.7f, 0, Direction::none, "dateien-zip-laeuft"},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.4f, action_bit(Action::west)},
            {0.3f, action_bit(Action::confirm)},
            {0.7f, 0, Direction::none, "dateien-7z-kennwort"},
            {0.4f, action_bit(Action::back)},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.4f, action_bit(Action::west)},
            {0.7f, 0, Direction::none, "dateien-img-menue"},
            {0.3f, action_bit(Action::confirm)},
            {0.9f},
            {0.7f, 0, Direction::none, "dateien-abbild-offen"},
            {0.4f, action_bit(Action::north)},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.7f, 0, Direction::none, "dateien-abbild-schliessen"},
            {0.3f, action_bit(Action::confirm)},
            {0.9f},
            // Stufe 2 of the file manager (20.12.2026), in /data/Downloads: the two new rows of
            // the menu (after "Pfad eingeben …"); "Ergebnisse" and two jobs whole; "Größte
            // Dateien" walking, then its files, its folders and where it walks; the QR code
            // for the browser (last in the menu of an entry). Then back to usb0 among the places
            {0.15f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.9f},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.9f},
            {0.4f, action_bit(Action::north)},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.6f, 0, Direction::none, "dateien-menue-stufe2"},
            {0.3f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "dateien-ergebnisse"},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "dateien-ergebnis-fehler"},
            {0.3f, action_bit(Action::back)},
            {0.4f},
            {0.4f, action_bit(Action::north)},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.5f},
            {0.15f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "dateien-ergebnis-uebersprungen"},
            {0.3f, action_bit(Action::back)},
            {0.4f},
            {0.4f, action_bit(Action::north)},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "dateien-groesste-laeuft"},
            {2.0f},
            {0.3f, 0, Direction::none, "dateien-groesste-dateien"},
            // the line between the rows and the actions takes no step
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "dateien-groesste-ordner"},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.7f, 0, Direction::none, "dateien-groesste-bereich"},
            {0.3f, action_bit(Action::back)},
            {0.4f},
            {0.15f, 0, Direction::down},
            {0.3f, action_bit(Action::west)},
            {0.15f, 0, Direction::up},
            {0.6f, 0, Direction::none, "dateien-qr-menue"},
            {0.3f, action_bit(Action::confirm)},
            {0.9f, 0, Direction::none, "dateien-qr"},
            {0.3f, action_bit(Action::back)},
            {0.4f},
            {0.3f, action_bit(Action::back)},
            {0.6f},
            {0.3f, action_bit(Action::back)},
            {0.6f},
            {0.15f, 0, Direction::up},
            {0.2f},
            // the games of folders named after a title ID (25.11.2026): usb0, then homebrew, the
            // focus on PPSA01325; O twice back to Orte (the focus on usb0)
            {0.3f, action_bit(Action::confirm)},
            {0.9f},
            {0.15f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.9f},
            {0.15f, 0, Direction::down},
            {0.8f, 0, Direction::none, "dateien-spieltitel"},
            // the rights of that folder (11.12.2026): its menu, "Berechtigungen" (the sixth row),
            // then "Auch für alles darin" ticked; O closes the menu without a change
            {0.3f, action_bit(Action::west)},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "dateien-berechtigungen"},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.7f, 0, Direction::none, "dateien-berechtigungen-alles"},
            // 644 for everything in it, then the menu again: "Rückgängig" stands on top
            {0.15f, 0, Direction::up},
            {0.3f, action_bit(Action::confirm)},
            {0.8f},
            {0.3f, action_bit(Action::west)},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "dateien-berechtigungen-rueckgaengig"},
            {0.3f, action_bit(Action::back)},
            {0.4f},
            {0.3f, action_bit(Action::back)},
            {0.6f},
            {0.3f, action_bit(Action::back)},
            {0.6f},
            // the system area (11.12.2026): "Systembereich" (the fifth place) opened, the warning
            // beside the list; O back to Orte, the focus up again on usb0
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.9f, 0, Direction::none, "dateien-systembereich"},
            {0.3f, action_bit(Action::back)},
            {0.6f},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.2f},
            // the search (25.11.2026): usb0 opened, in the menu (it wraps: up from the top is the
            // bottom) "Auch Unterordner" on, then "Suchen …" and "p" typed; the console's hits
            // below the drive and the menu with the search; O ends the search, O again back to Orte
            // (the focus on usb0 for the steps below)
            {0.3f, action_bit(Action::confirm)},
            {0.9f},
            {0.4f, action_bit(Action::north)},
            {0.4f},
            {0.15f, 0, Direction::up},
            {0.1f},
            {0.15f, 0, Direction::up},
            {0.1f},
            {0.3f, action_bit(Action::confirm)},
            {0.4f, action_bit(Action::north)},
            {0.4f},
            {0.15f, 0, Direction::up},
            {0.1f},
            {0.15f, 0, Direction::up},
            {0.1f},
            {0.15f, 0, Direction::up},
            {0.1f},
            {0.3f, action_bit(Action::confirm)},
            {0.5f},
            {0.15f, 0, Direction::down},
            {0.1f},
            {0.15f, 0, Direction::right},
            {0.1f},
            {0.15f, 0, Direction::right},
            {0.1f},
            {0.15f, 0, Direction::right},
            {0.1f},
            {0.15f, 0, Direction::right},
            {0.1f},
            {0.15f, 0, Direction::right},
            {0.1f},
            {0.15f, 0, Direction::right},
            {0.1f},
            {0.15f, 0, Direction::right},
            {0.1f},
            {0.15f, 0, Direction::right},
            {0.1f},
            {0.15f, 0, Direction::right},
            {0.1f},
            {0.3f, action_bit(Action::confirm)},
            {0.7f, 0, Direction::none, "dateien-suche-tastatur"},
            {0.15f, 0, Direction::down},
            {0.1f},
            {0.15f, 0, Direction::down},
            {0.1f},
            {0.15f, 0, Direction::down},
            {0.1f},
            {0.3f, action_bit(Action::confirm)},
            {0.9f, 0, Direction::none, "dateien-suche"},
            {0.4f, action_bit(Action::north)},
            {0.4f},
            {0.15f, 0, Direction::up},
            {0.1f},
            {0.15f, 0, Direction::up},
            {0.1f},
            {0.5f, 0, Direction::none, "dateien-suche-mehr"},
            {0.3f, action_bit(Action::back)},
            {0.4f, action_bit(Action::back)},
            {0.5f},
            {0.4f, action_bit(Action::back)},
            {0.6f},
            // the file manager's tools of 20.12.2026: the pinned folder "Bilder" after the drives
            // and its menu; opened, a picture shown whole, zoomed and moved, turned; a GIF the
            // browser shows
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.7f, 0, Direction::none, "dateien-lesezeichen"},
            {0.3f, action_bit(Action::west)},
            {0.6f, 0, Direction::none, "dateien-lesezeichen-menue"},
            {0.3f, action_bit(Action::back)},
            {0.3f, action_bit(Action::confirm)},
            {0.9f},
            {0.15f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.9f, 0, Direction::none, "dateien-bild"},
            {0.2f, action_bit(Action::jump_next)},
            {0.2f, action_bit(Action::jump_next)},
            {0.2f, action_bit(Action::jump_next)},
            {0.15f, 0, Direction::right},
            {0.15f, 0, Direction::right},
            {0.15f, 0, Direction::up},
            {0.7f, 0, Direction::none, "dateien-bild-zoom"},
            {0.3f, action_bit(Action::north)},
            {0.8f, 0, Direction::none, "dateien-bild-gedreht"},
            {0.4f, action_bit(Action::back)},
            {0.5f},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.7f, 0, Direction::none, "dateien-bild-gif"},
            {0.4f, action_bit(Action::back)},
            {0.5f},
            // "Neue Textdatei" after "Neuer Ordner": the keyboard (its cursor still on "Fertig"
            // from the search), then the empty file in the editor
            {0.4f, action_bit(Action::north)},
            {0.6f, 0, Direction::none, "dateien-menue-neu"},
            {0.15f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.7f, 0, Direction::none, "dateien-neue-textdatei"},
            {0.3f, action_bit(Action::confirm)},
            {0.9f, 0, Direction::none, "dateien-neue-textdatei-editor"},
            {0.4f, action_bit(Action::back)},
            {0.5f},
            // "Pfad eingeben …" (sixth from the end of the menu, "Ergebnisse" and "Größte Dateien"
            // follow it): "/data/Bilder/" less seven characters opens /data; "/dat" is nothing:
            // the keyboard again with the console's words
            {0.4f, action_bit(Action::north)},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.3f, action_bit(Action::confirm)},
            {0.7f, 0, Direction::none, "dateien-pfad"},
            {0.1f, action_bit(Action::west)},
            {0.1f, action_bit(Action::west)},
            {0.1f, action_bit(Action::west)},
            {0.1f, action_bit(Action::west)},
            {0.1f, action_bit(Action::west)},
            {0.1f, action_bit(Action::west)},
            {0.1f, action_bit(Action::west)},
            {0.3f, action_bit(Action::confirm)},
            {0.9f, 0, Direction::none, "dateien-pfad-ordner"},
            {0.4f, action_bit(Action::north)},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.3f, action_bit(Action::confirm)},
            {0.3f},
            {0.1f, action_bit(Action::west)},
            {0.1f, action_bit(Action::west)},
            {0.3f, action_bit(Action::confirm)},
            {1.0f, 0, Direction::none, "dateien-pfad-fehler"},
            {0.3f, action_bit(Action::back)},
            {0.4f},
            // "homebrew" pinned from its menu (after "Bilder" and "Downloads"); back at the places,
            // the cursor on "Bilder", then up to usb0 for the steps below
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.3f, action_bit(Action::west)},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.6f, 0, Direction::none, "dateien-anheften"},
            {0.3f, action_bit(Action::confirm)},
            {0.4f, action_bit(Action::back)},
            {0.6f},
            {0.4f, action_bit(Action::back)},
            {0.8f, 0, Direction::none, "dateien-lesezeichen-neu"},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.3f},
            // a USB drive among the places: □ offers "Sicher auswerfen" (the eject itself is shown
            // under System, Speicher); O closes the menu again
            {0.3f, action_bit(Action::west)},
            {0.7f, 0, Direction::none, "dateien-auswerfen"},
            {0.3f, action_bit(Action::back)},
            // NTFS sticks (23.11.2026): ntfs0 with its own eject, opened; ntfs1 can only be read
            // and says why; then back to usb0 for the steps below
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.7f, 0, Direction::none, "dateien-ntfs"},
            {0.3f, action_bit(Action::west)},
            {0.7f, 0, Direction::none, "dateien-ntfs-auswerfen"},
            {0.3f, action_bit(Action::back)},
            {0.3f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "dateien-ntfs-ordner"},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::west)},
            {0.7f, 0, Direction::none, "dateien-ntfs-aktionen"},
            {0.3f, action_bit(Action::back)},
            {0.3f, action_bit(Action::back)},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "dateien-ntfs-lesbar"},
            {0.3f, action_bit(Action::back)},
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            {0.3f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "dateien-ordner"},
            {0.3f, action_bit(Action::jump_next)},
            {0.7f, 0, Direction::none, "dateien-blaettern"},
            {0.3f, action_bit(Action::jump_prev)},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::west)},
            {0.7f, 0, Direction::none, "dateien-aktionen"},
            {0.3f, action_bit(Action::confirm)},
            {0.7f, 0, Direction::none, "dateien-ausgewaehlt"},
            // the selection mode: X sets a check and goes on to the next row; then back to where it
            // was
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.3f, action_bit(Action::confirm)},
            {0.7f, 0, Direction::none, "dateien-haken"},
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            {0.3f, action_bit(Action::confirm)},
            {0.3f, action_bit(Action::confirm)},
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            {0.3f, action_bit(Action::west)},
            {0.3f, action_bit(Action::confirm)},
            {0.3f, action_bit(Action::back)}, // O ends the selection mode
            {0.4f, action_bit(Action::north)},
            {0.3f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "dateien-neuer-ordner"},
            {0.3f, action_bit(Action::back)},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "dateien-ansehen"},
            {0.3f, action_bit(Action::back)},
            // the line editor: "Bearbeiten" in the menu of a text file, one line at a time on the
            // keyboard
            {0.3f, action_bit(Action::west)},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.9f, 0, Direction::none, "dateien-bearbeiten"},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "dateien-zeile"},
            // the keyboard opens on "Fertig": Triangle types a space into the line, then
            // "Fertig" takes it back into the file (which is then changed)
            {0.3f, action_bit(Action::north)},
            {0.3f, action_bit(Action::confirm)},
            {0.7f, 0, Direction::none, "dateien-geaendert"},
            {0.3f, action_bit(Action::west)},
            {0.7f, 0, Direction::none, "dateien-zeilen"},
            {0.3f, action_bit(Action::back)},
            {0.3f, action_bit(Action::back)},
            {0.7f, 0, Direction::none, "dateien-verwerfen"},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            // "Alle Größen messen": the folders of this one, one after the other
            {0.3f, action_bit(Action::north)},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down}, // past "Neue Textdatei" (20.12.2026)
            {0.7f, 0, Direction::none, "dateien-mehr"},
            {0.3f, action_bit(Action::confirm)},
            {1.0f, 0, Direction::none, "dateien-groessen"},
            // O in a folder: up again, the focus on the place it came from
            {0.3f, action_bit(Action::back)},
            {0.8f, 0, Direction::none, "dateien-zurueck"},
            // copy an entry, paste it where the name is taken: the app refuses, the screen asks
            {0.3f, action_bit(Action::confirm)},
            {0.7f, 0, Direction::none, "dateien-ordner-2"},
            // Löschen asks first and names what goes; back leaves everything as it was
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::west)},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "dateien-loeschen"},
            {0.3f, action_bit(Action::back)},
            {0.4f, 0, Direction::up},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::west)},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.3f, action_bit(Action::confirm)},
            {0.5f, 0, Direction::none, "dateien-ziel"},
            {0.3f, action_bit(Action::north)},
            {0.3f, action_bit(Action::confirm)},
            {0.9f, 0, Direction::none, "dateien-vorhanden"},
            {0.3f, action_bit(Action::confirm)},
            {0.9f, 0, Direction::none, "dateien-auftrag"},
            {0.3f, action_bit(Action::back)},
            {0.3f, action_bit(Action::back)},
            {0.3f, action_bit(Action::back)},
            {0.5f, action_bit(Action::page_next)},
            {1.0f, 0, Direction::none, "payloads"},
            {0.4f, action_bit(Action::jump_next)},
            {0.2f, 0, Direction::down},
            {0.8f, 0, Direction::none, "payloads-laufend"},
            {0.2f, action_bit(Action::west)},
            {0.8f, 0, Direction::none, "payload-beendet"},
            {0.4f, action_bit(Action::jump_next)},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {1.2f, 0, Direction::none, "payload-store"},
            // Phase 9: the profiles, their menu and the editor
            {0.4f, action_bit(Action::jump_next)},
            {0.2f, 0, Direction::down},
            {0.9f, 0, Direction::none, "payload-profile"},
            {0.3f, action_bit(Action::north)},
            {0.7f, 0, Direction::none, "payload-profil-menue"},
            {0.3f, action_bit(Action::back)},
            {0.3f, action_bit(Action::west)},
            {0.9f, 0, Direction::none, "payload-profil-bearbeiten"},
            {0.3f, action_bit(Action::back)},
            {0.5f, action_bit(Action::page_next)},
            {1.0f, 0, Direction::none, "system"},
            // System → Konsole: the serial number, shortened first, then whole with X, then
            // shortened again
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.7f, 0, Direction::none, "system-seriennummer"},
            {0.3f, action_bit(Action::confirm)},
            {0.9f, 0, Direction::none, "system-seriennummer-voll"},
            {0.3f, action_bit(Action::confirm)},
            {0.6f},
            // System → Konsole → App-Aktualisierung (12.12.2026, before in the cooling settings):
            // the switch, then "Jetzt suchen" finds a newer one, the question opens
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.6f, 0, Direction::none, "system-aktualisierung"},
            {0.2f, 0, Direction::down},
            // the app's own update (08.12.2026): "Jetzt suchen" finds a newer one, the question
            // opens on its own, "Aktualisieren" shows the band; then it has ended
            {0.6f, 0, Direction::none, "system-aktualisierung-suchen"},
            // System → Konsole → Weitere Einstellungen (12.12.2026, before in the cooling settings)
            {0.2f, 0, Direction::down},
            {0.6f, 0, Direction::none, "system-weitere-mikrofon"},
            {0.2f, 0, Direction::down},
            {0.6f, 0, Direction::none, "system-weitere-pausieren"},
            {0.2f, 0, Direction::down},
            {0.6f, 0, Direction::none, "system-weitere-vollbild"},
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            {0.3f, 0, Direction::up},
            {0.3f, action_bit(Action::confirm)},
            {1.8f, 0, Direction::none, "aktualisierung-frage"},
            // up from the buttons: the boxes of the older copies; confirm unticks the last one
            {0.2f, 0, Direction::up},
            {0.3f, action_bit(Action::confirm)},
            {0.6f, 0, Direction::none, "aktualisierung-kaestchen"},
            {0.2f, 0, Direction::down},
            // "Später": the header names the new version and the rail's bottom entry stays
            {0.2f, 0, Direction::right},
            {0.3f, action_bit(Action::confirm)},
            {1.0f, 0, Direction::none, "aktualisierung-hinweis"},
            // without the rail: Options, "Jetzt aktualisieren" is the first item
            {0.3f, action_bit(Action::menu)},
            {0.8f, 0, Direction::none, "aktualisierung-options"},
            {0.3f, action_bit(Action::back)},
            {0.4f, action_bit(Action::touch)},
            // from System (the rail's sixth entry) to its bottom entry: three steps, no knock at
            // the end
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.9f, 0, Direction::none, "aktualisierung-seitenleiste"},
            {0.3f, action_bit(Action::confirm)},
            {1.0f},
            {0.3f, action_bit(Action::confirm)},
            {1.5f, 0, Direction::none, "aktualisierung-laeuft"},
            {8.0f},
            // the new version replaces the older copies (the preview's Payload Manager is busy the
            // first time), then asks about the one that stayed; "Ersetzen" replaces it
            {1.0f, 0, Direction::none, "aktualisierung-kopien-laeuft"},
            {4.0f, 0, Direction::none, "aktualisierung-kopien-frage"},
            {0.3f, action_bit(Action::confirm)},
            {2.2f, 0, Direction::none, "aktualisierung-kopien-fertig"},
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            // System → ShadowMountPlus (version and the automatic fakelib update)
            {0.4f, action_bit(Action::jump_next)},
            {0.9f, 0, Direction::none, "system-shadowmountplus"},
            {0.3f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "system-shadowmountplus-auswahl"},
            {0.3f, action_bit(Action::back)},
            {0.5f},
            {0.2f, 0, Direction::down},
            {0.6f, 0, Direction::none, "system-shadowmountplus-fakelib"},
            {0.2f, 0, Direction::up},
            // System → Speicher (the drives page inside System)
            {0.4f, action_bit(Action::jump_next)},
            {0.9f, 0, Direction::none, "system-speicher"},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.6f, 0, Direction::none, "speicher-auswerfen"},
            {2.0f, 0, Direction::none, "speicher-ausgeworfen"},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            {0.7f, 0, Direction::none, "speicher-covers"},
            // The area pictures, folded in: opened with X, Kühlung switched off (its picture goes)
            // and back.
            {0.2f, 0, Direction::down},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "hintergrundbilder"},
            {0.2f, 0, Direction::down},
            {0.3f, action_bit(Action::confirm)},
            {1.0f, 0, Direction::none, "hintergrund-aus"},
            {0.3f, action_bit(Action::confirm)},
            {0.6f},
            // System → Kühlleistung, Zusatzabfragen (the first switched with X), Experte (and
            // further down in it)
            {0.4f, action_bit(Action::jump_next)},
            {0.9f, 0, Direction::none, "system-kuehlleistung"},
            {0.4f, action_bit(Action::jump_next)},
            {0.9f, 0, Direction::none, "system-abfragen"},
            {0.3f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "system-abfrage-geschaltet"},
            // the switch for the commands to USB drives (the seventh row), then back to the first
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.8f, 0, Direction::none, "system-abfrage-usb"},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.15f, 0, Direction::up},
            {0.4f, action_bit(Action::jump_next)},
            {0.9f, 0, Direction::none, "system-experte"},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.8f, 0, Direction::none, "system-experte-grafik"},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.15f, 0, Direction::down},
            {0.8f, 0, Direction::none, "system-experte-laufwerke"},
            {0.5f, action_bit(Action::page_next)},
            {0.5f, action_bit(Action::page_next)},
            {1.0f, 0, Direction::none, "protokoll"},
            {0.4f, action_bit(Action::jump_next)},
            {1.5f, 0, Direction::none, "kernel-log"},
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            {0.6f, 0, Direction::none, "kernel-log-angehalten"},
            {0.3f, action_bit(Action::north)},
            {0.6f, 0, Direction::none, "kernel-log-aufnahme"},
            {0.3f, action_bit(Action::north)},
            // what the console keeps of the kernel log: save an excerpt, the files, empty the
            // folder
            {0.4f, action_bit(Action::jump_next)},
            {0.8f, 0, Direction::none, "protokoll-gespeichert"},
            // Profil (one area up): the built-in pictures and the name, then Danke
            {0.5f, action_bit(Action::page_prev)},
            {1.2f, 0, Direction::none, "profil"},
            {0.4f, action_bit(Action::jump_next)},
            {1.0f, 0, Direction::none, "profil-konto"},
            {0.4f, action_bit(Action::confirm)},
            {0.8f, 0, Direction::none, "profil-konto-auswahl"},
            {0.4f, action_bit(Action::back)},
            {0.4f, action_bit(Action::jump_next)},
            {1.2f, 0, Direction::none, "profil-danke"},
            {0.4f, action_bit(Action::jump_prev)},
            {0.4f, action_bit(Action::jump_prev)},
            {0.5f, action_bit(Action::page_next)},
            {0.4f, action_bit(Action::touch)},
            {0.2f, 0, Direction::up},
            {0.2f, 0, Direction::up},
            {0.8f, 0, Direction::none, "seitenleiste"},
            {0.4f, action_bit(Action::confirm)},
            {0.9f, 0, Direction::none, "seitenleiste-gewaehlt"},
            {0.4f, action_bit(Action::page_next)},
            {0.5f, action_bit(Action::r3)},
            {1.3f, 0, Direction::none, "laden"},
            {0.2f, action_bit(Action::r3)},
            {1.0f, 0, Direction::none, "fehler"},
            {0.2f, action_bit(Action::r3)},
            {0.6f, action_bit(Action::page_next)},
            {0.8f},
        };
        return kTour;
    }

  private:
    // ---------------------------------------------------------------- data

    // Spiele's sub-tabs: Disc only on a console with a drive (as the web app, 29.10.2026). The view
    // shown stays when the tab comes or goes; was it Disc itself, the library takes its place.
    void set_game_tabs(bool disc)
    {
        const View shown = game_views_.empty() ? kGames : view_of_game_tab();
        // (PS4 PKG von USB went with PS4Mount on 13.12.2026: Kraken Mount plays PS4 games itself)
        game_views_ = {kGames, kPlaytime, kSaves, kPackages, kKraken};
        std::vector<ui::TabItem> tabs = {
            {"Bibliothek"}, {"Spielzeit"}, {"Spielstände"}, {"Pakete"}, {"KrakenMount"}};
        if (disc)
        {
            game_views_.push_back(kDisc);
            tabs.push_back({"Disc"});
        }
        game_views_.push_back(kBackups);
        tabs.push_back({"Sicherungen"});
        game_views_.push_back(kJobs);
        tabs.push_back({"Aufträge"});
        disc_tab_ = disc;
        // eight tabs do not fit at the usual width: each as wide as its word, the row scrolls if it
        // must (29.10.2026)
        ps5cc::style_subtabs(games_tabs_, theme_, static_cast<int>(tabs.size()));
        games_tabs_.style.width = ui::TabWidth::fit;
        // in a longer language the row is cut: a tab cut in half ("Copies de s") is left out, R2
        // says there is more
        games_tabs_.style.whole_only = true;
        games_tabs_.set_bounds(
            {kLeftX + 56.0f, ps5cc::kTabY, 1824.0f - kLeftX - 112.0f, ps5cc::kTabH});
        games_tabs_.set_tabs(tabs);
        games_tabs_.set_active(game_tab_of(shown), true);
    }

    View view_of_game_tab() const
    {
        return game_views_[static_cast<std::size_t>(
            std::clamp(games_tabs_.active(), 0, static_cast<int>(game_views_.size()) - 1))];
    }

    int game_tab_of(View v) const
    {
        for (std::size_t i = 0; i < game_views_.size(); ++i)
        {
            if (game_views_[i] == v)
                return static_cast<int>(i);
        }
        return 0;
    }

    // The tile carries an older app than the one running: copied the new ELF but not the new tile.
    // Its pages then lack what the app can do (a user missed the file search
    // in 1.96.0, 25.11.2026).
    bool tile_older() const
    {
        return !data_.tile_version.empty() && !data_.app_version.empty() &&
               ps5cc::compare_versions(data_.tile_version, data_.app_version) == -1;
    }

    void absorb()
    {
        if (tile_older() && told_tile_ != data_.tile_version + "/" + data_.app_version)
        {
            told_tile_ = data_.tile_version + "/" + data_.app_version;
            toasts_.push(ui::StatusKind::warning, "Kachel aus dem Release neu kopieren",
                         "Kachel " + data_.tile_version + " \xC2\xB7 App " + data_.app_version);
        }
        if (data_.disc.loaded && data_.disc.has_drive != disc_tab_)
        {
            const bool here = nav_.current() == kAreaGames;
            set_game_tabs(data_.disc.has_drive);
            if (here)
                switched();
        }
        const ps5cc::Status &s = data_.status;
        if (s.valid && s.fan_pct >= 0.0f)
            gauge_.set_value(std::clamp(s.fan_pct / 100.0f, 0.0f, 1.0f), !gauge_started_);
        gauge_started_ = gauge_started_ || s.valid;
        if (pending_target_ == 0 && s.target_c > 0)
            target_ = s.target_c;

        if (data_.games_loaded && games_key() != shown_games_)
            rebuild_games();
        // What became of the original after a copy, a conversion or an unpack: the cards say it
        if (data_.orig_status_json != orig_status_json_)
        {
            orig_status_json_ = data_.orig_status_json;
            orig_status_ = ps5cc::parse_orig_status(orig_status_json_);
        }
        rebuild_jobs();
        if (data_.convert_queue_json != queue_json_)
        {
            queue_json_ = data_.convert_queue_json;
            queue_ = ps5cc::parse_queue(queue_json_);
        }
        rebuild_history();
        rebuild_chips();
        if (sheet_.is_open())
            fill_details();
        tools_.absorb(data_);
        extras_.absorb(data_);
        for (const std::unique_ptr<ps5cc::Page> &page : pages_)
            page->absorb(data_);
    }

    View view() const
    {
        switch (nav_.current())
        {
        case kAreaCooling:
            return cooling_tabs_.active() == 0   ? kCooling
                   : cooling_tabs_.active() == 1 ? kSettings
                   : cooling_tabs_.active() == 2 ? kCurve
                                                 : kHistory;
        case kAreaGames:
            return game_views_[static_cast<std::size_t>(
                std::clamp(games_tabs_.active(), 0, static_cast<int>(game_views_.size()) - 1))];
        case kAreaEmulators:
            return kEmulators;
        case kAreaPayloads:
            return kPayloads;
        case kAreaLogs:
            return kLogs;
        case kAreaSystem:
            return kStorage;
        case kAreaFiles:
            return kFiles;
        case kAreaProfile:
            return kProfile;
        default:
            return kPlaceholder;
        }
    }

    // The sub-tabs the screen itself owns (Payloads and Protokoll keep theirs on their page).
    const ui::TabBar *own_subtabs() const
    {
        if (nav_.current() == kAreaCooling)
            return &cooling_tabs_;
        if (nav_.current() == kAreaGames)
            return &games_tabs_;
        return nullptr;
    }

    ps5cc::Page *current_page() const
    {
        switch (view())
        {
        case kSettings:
            return pages_[kPageSettings].get();
        case kCurve:
            return pages_[kPageCurve].get();
        case kHistory:
            return pages_[kPageHistory].get();
        case kPayloads:
            return pages_[kPagePayloads].get();
        case kLogs:
            return pages_[kPageLogs].get();
        case kPackages:
            return pages_[kPagePackages].get();
        case kKraken:
            return pages_[kPageKraken].get();
        case kEmulators:
            return pages_[kPageEmulators].get();
        case kDisc:
            return pages_[kPageDisc].get();
        case kStorage:
            return pages_[kPageStorage].get();
        case kPlaytime:
            return pages_[kPagePlaytime].get();
        case kProfile:
            return pages_[kPageProfile].get();
        case kSaves:
            return pages_[kPageSaves].get();
        case kBackups:
            return pages_[kPageBackups].get();
        case kFiles:
            return pages_[kPageFiles].get();
        default:
            return nullptr;
        }
    }

    void sample_chart(float dt)
    {
        if (!data_.status.valid)
            return;
        chart_clock_ += dt;
        if (!temp_points_.empty() && chart_clock_ < kChartStep)
            return;
        chart_clock_ = 0.0f;
        const float temp = static_cast<float>(data_.status.hottest_c);
        const float fan = std::max(0.0f, data_.status.fan_pct);
        if (temp_points_.empty())
        {
            // Nothing measured before the app opened: a flat start, not invented history.
            temp_points_.assign(kChartPoints, temp);
            fan_points_.assign(kChartPoints, fan);
        }
        else
        {
            temp_points_.pop_front();
            temp_points_.push_back(temp);
            fan_points_.pop_front();
            fan_points_.push_back(fan);
        }
        ui::ChartSeries t{"Temperatur °C", {temp_points_.begin(), temp_points_.end()}, kWarning};
        ui::ChartSeries f{"Lüfter %", {fan_points_.begin(), fan_points_.end()}, kBlue};
        chart_.set_series({t, f}, !chart_started_);
        chart_started_ = true;
    }

    // What the game rows show, and which game each row is: a job that ends can change a name, a
    // format or the order without changing how many games there are, and X acts on data_.games at
    // the focused row.
    std::string games_key() const
    {
        std::string key = data_.status.game_id;
        for (const ps5cc::Game &g : data_.games)
            key += '\n' + g.id + '\t' + g.name + '\t' + g.platform + '\t' + g.version + '\t' +
                   g.format + '\t' + g.packing + '\t' + g.system_ver + '\t' + g.backport_fw + '\t' +
                   std::to_string(g.size_bytes) + '\t' + std::to_string(g.played_s) +
                   (g.can_launch ? "+" : "-") + (holds_launch(g) ? "H" : "h") + g.conflict_with;
        return key;
    }

    // A game the app mounted through ShadowMountPlus that does not run keeps its one place for a
    // prepared runtime: every other launch (a game, a tile) is refused with "Device busy"
    // (reproduced on the console, 14.11.2026). The app lets go by itself: at once when a start
    // fails, before a start from the app, else after 30 s. Shown on its row, so that nobody
    // thinks something is broken. Only for what the app mounted (app_mounted): smp_mounted also
    // says that ShadowMountPlus's own set-up or Kraken Mount put a game there, and neither blocks.
    bool holds_launch(const ps5cc::Game &g) const
    {
        return g.can_remount && g.smp_mounted && g.app_mounted && g.id != data_.status.game_id;
    }

    // " · FW 13.60": what the game asks for; with a backport the firmware the backport carries
    // (11.2026)
    static std::string fw_label(const ps5cc::Game &g)
    {
        const std::string &fw = !g.backport_fw.empty() ? g.backport_fw : g.system_ver;
        if (fw.empty())
            return {};
        return std::string(" · ") + (g.platform == "PS4" ? "PS4-FW " : "FW ") + fw;
    }

    static void add_fw_rows(std::vector<ui::DetailItem> &items, const ps5cc::Game &g)
    {
        // newer than the console and nothing says it starts anyway: as the browser's warning,
        // "13.60 (Konsole 12.00)" (audit 23.11.2026)
        const ps5cc::FwFit fit = ps5cc::fw_fit(g);
        if (!g.system_ver.empty())
            items.push_back({g.platform == "PS4" ? "Benötigte PS4-Firmware" : "Benötigte Firmware",
                             fit.newer && !fit.fits && g.backport_fw.empty()
                                 ? g.system_ver + " (Konsole " + g.console_fw + ")"
                                 : g.system_ver});
        if (!g.backport_fw.empty())
            items.push_back({"Backport-Firmware", g.backport_fw});
    }

    void rebuild_games()
    {
        std::vector<ui::ListItem> items;
        for (const ps5cc::Game &g : data_.games)
        {
            ui::ListItem item;
            item.title = g.name;
            // the size before the firmware: a long line is cut at its end (audit 08.12.2026)
            item.subtitle = g.platform + " · v" + g.version + " · " + format_label(g.format) +
                            " · " + ps5cc::format_bytes(g.size_bytes) + fw_label(g);
            item.value = ps5cc::format_playtime(g.played_s);
            // AMPR packs: a coloured pill like the browser's (green zstd, blue LZ4; 17.11.2026)
            if (g.packing == "zstd")
            {
                item.chip = "zstd";
                item.chip_color = Color::rgb(0x2ecc71);
            }
            else if (g.packing == "lz4")
            {
                item.chip = "LZ4";
                item.chip_color = Color::rgb(0x3987e5);
            }
            if (g.id == data_.status.game_id)
                item.badge = "LÄUFT";
            else if (holds_launch(g))
                item.badge = "EINGEHÄNGT";
            item.disabled = !g.can_launch;
            items.push_back(item);
        }
        if (items.empty())
        {
            ui::ListItem none;
            none.title = "Keine Spiele gefunden";
            none.subtitle = "Die App hat keine Spiele in der Bibliothek der Konsole gefunden.";
            none.disabled = true;
            items.push_back(none);
        }
        // The focus follows the game, not its name: two entries can carry the same title (the PS4
        // and the PS5 version, an original and its copy), and the rows have no tag to tell them
        // apart - the first of them won, and X started the other game (audit 04.12.2026). Of
        // several rows with the same id the one nearest to the old place.
        int focus = -1;
        const int keep = games_.focus();
        if (keep >= 0 && keep < static_cast<int>(row_game_ids_.size()) &&
            !row_game_ids_[static_cast<std::size_t>(keep)].empty())
        {
            const std::string &was = row_game_ids_[static_cast<std::size_t>(keep)];
            for (std::size_t i = 0; i < data_.games.size(); ++i)
                if (data_.games[i].id == was &&
                    (focus < 0 || std::abs(static_cast<int>(i) - keep) < std::abs(focus - keep)))
                    focus = static_cast<int>(i);
        }
        if (focus < 0)
            focus = ps5cc::refocus(games_, items);
        row_game_ids_.clear();
        for (const ps5cc::Game &g : data_.games)
            row_game_ids_.push_back(g.id);
        games_.set_items(items);
        games_.set_focus(focus);
        shown_games_ = games_key();
        fill_game_info();
    }

    const ps5cc::Game *focused_game() const
    {
        const int i = games_.focus();
        if (i < 0 || i >= static_cast<int>(data_.games.size()))
            return nullptr;
        return &data_.games[static_cast<std::size_t>(i)];
    }

    void fill_game_info()
    {
        const ps5cc::Game *g = focused_game();
        if (g == nullptr)
        {
            game_info_.set_items({});
            return;
        }
        std::vector<ui::DetailItem> items;
        items.push_back({"Titel-ID", g->id});
        // What needs a look comes first, the list shows six rows: a mounted game that does not run
        // keeps other launches from starting. (Titles that two mounters want are shown on the page
        // KrakenMount only, not in the library.)
        if (holds_launch(*g))
            items.push_back({"Eingehängt", "wird gleich ausgehängt"});
        items.push_back({"Version", g->version});
        items.push_back({"Format", format_label(g->format)});
        if (!g->packing.empty())
            items.push_back({"Gepackt", packing_label(g->packing)});
        add_fw_rows(items, *g);
        items.push_back({"Größe", ps5cc::format_bytes(g->size_bytes)});
        items.push_back({"Spielzeit", ps5cc::format_playtime(g->played_s)});
        game_info_.set_items(items);
    }

    void fill_details()
    {
        const ps5cc::Game *g = focused_game();
        if (g == nullptr)
            return;
        sheet_.set_title(g->name);
        std::vector<ui::DetailItem> items;
        items.push_back({"Titel-ID", g->id});
        items.push_back({"Plattform", g->platform});
        items.push_back({"Version", g->version});
        items.push_back({"Format", format_label(g->format)});
        // a game an old PS4Mount registered: its tile no longer starts after the next restart of
        // the console, the page KrakenMount hands it over (one line: the whole sentence would be
        // cut)
        if (g->format == "ps4mount")
            items.push_back({"Übergabe", "im Bereich KrakenMount"});
        if (!g->packing.empty())
            items.push_back({"Gepackt", packing_label(g->packing)});
        add_fw_rows(items, *g);
        // The param.json asks for a newer firmware than the console's: what decides is the SDK the
        // game is built with (23.11.2026)
        const ps5cc::FwFit fit = ps5cc::fw_fit(*g);
        if (fit.newer && g->backport_fw.empty() && !g->run_sdk.empty())
            items.push_back({"Gebaut mit SDK",
                             g->run_sdk + (fit.fits ? " · startet auf FW " : " · neuer als FW ") +
                                 g->console_fw});
        items.push_back({"Größe", ps5cc::format_bytes(g->size_bytes)});
        items.push_back({"Spielzeit", ps5cc::format_playtime(g->played_s)});
        items.push_back({"Zuletzt gespielt", german_date(g->last_played)});
        items.push_back({"Speicherort", g->path});
        items.back().middle = true; // a path: its end tells it apart
        // a game built for a newer firmware than the console's (and no backport) is not called
        // startable right under the line that says so (audit 08.12.2026)
        items.push_back({"Starten", !g->can_launch ? "nicht möglich"
                                    : fit.newer && !fit.fits && g->backport_fw.empty()
                                        ? "wohl nicht (Firmware zu alt)"
                                        : "möglich"});
        // The data changes every second (temperatures); refilling unchanged rows reset the list
        // each time.
        std::string key = g->name;
        for (const ui::DetailItem &item : items)
            key += '\n' + item.label + '\t' + item.value;
        if (key == details_key_)
            return;
        details_key_ = std::move(key);
        details_.set_items(items);
        details_.set_bounds(sheet_.content_rect());
    }

    void rebuild_jobs()
    {
        for (std::size_t i = 0; i < bars_.size(); ++i)
        {
            const ps5cc::Job &job = data_.jobs[i];
            ui::ProgressBar &bar = bars_[i];
            // an image that packs the game: its measure pass has a bar of its own as soon as the
            // app has a figure for it
            const bool measuring = is_measuring(job);
            const bool known = measuring || job.total > 0.0;
            bar.style.mode = job.active && !known ? ui::ProgressMode::indeterminate
                                                  : ui::ProgressMode::determinate;
            bar.style.percent = known;
            bar.style.status = job.state == "failed"      ? ui::Status::danger
                               : job.state == "cancelled" ? ui::Status::warning
                               : job.active               ? ui::Status::accent
                                                          : ui::Status::success;
            bar.label = job_state_text(job);
            // "Original danach": the app's own line about the original of this job, after the
            // words of the job itself; an original that could not be deleted or moved turns the bar
            // amber
            const char *kind = i == static_cast<std::size_t>(JobKind::copy)      ? "copy"
                               : i == static_cast<std::size_t>(JobKind::convert) ? "convert"
                               : i == static_cast<std::size_t>(JobKind::storage) ? "unpack"
                                                                                 : "";
            if (const ps5cc::OrigItem *orig =
                    kind[0] != 0 ? ps5cc::orig_status_for(orig_status_, kind, job.id, job.name,
                                                          job.started_ms)
                                 : nullptr)
            {
                const std::string text = ps5cc::orig_card_text(*orig, job.active);
                if (!text.empty())
                    bar.label += (bar.label.empty() ? "" : " · ") + text;
                if (orig->state == "failed" && !job.active)
                    bar.style.status = ui::Status::warning;
            }
            bar.set_value(measuring ? static_cast<float>(std::clamp(
                                          job.measure_done / job.measure_total, 0.0, 1.0))
                          : known   ? static_cast<float>(std::clamp(job.done / job.total, 0.0, 1.0))
                                    : 0.0f);
        }
    }

    // The measure pass of an image that packs the game, with a figure from the app.
    static bool is_measuring(const ps5cc::Job &job)
    {
        return job.active && job.state == "scanning" && !job.pack.empty() &&
               job.measure_total > 0.0;
    }

    static std::string job_state_text(const ps5cc::Job &job)
    {
        if (job.active)
        {
            if (job.state == "scanning")
            {
                if (is_measuring(job))
                    // no figure of its own: the bar shows it, and a second one ran ahead of the
                    // bar's animated count
                    return "wird für die Packs vermessen · " + ps5cc::pack_label(job.pack);
                return job.pack.empty() ? "wird vermessen"
                                        : "Das Spiel wird für die Packs vermessen …";
            }
            if (job.dlc_state == "running") // the game's package is done; the DLC packages follow
                return "DLC-Pakete werden gebaut · " +
                       std::to_string(std::min(job.dlc_done + 1, job.dlc_total)) + " von " +
                       std::to_string(job.dlc_total);
            if (job.state == "verifying")
                return "wird geprüft";
            if (job.total > 0.0)
            {
                // An image that packs the game: the bar only estimates how far the writing has
                // come, so no "x of y GB" (the sizes would not be the game's)
                if (!job.pack.empty())
                    return std::to_string(static_cast<int>(
                               std::lround(std::clamp(job.done * 100.0 / job.total, 0.0, 100.0)))) +
                           " % · wird gepackt und geschrieben · " + ps5cc::pack_label(job.pack);
                return ps5cc::format_bytes(static_cast<std::uint64_t>(job.done)) + " von " +
                       ps5cc::format_bytes(static_cast<std::uint64_t>(job.total));
            }
            return "läuft";
        }
        if (job.state == "done" && job.dlc_state == "failed")
            return job.dlc_message.empty() ? "fertig · DLC-Pakete gescheitert"
                                           : "fertig · " + job.dlc_message;
        if (job.state == "done" && job.dlc_state == "cancelled")
            return "fertig · DLC-Pakete abgebrochen";
        if (job.state == "done")
            return "fertig";
        if (job.state == "failed")
            return job.error.empty() ? "gescheitert" : "gescheitert: " + job.error;
        if (job.state == "cancelled")
            return "abgebrochen";
        return "";
    }

    void rebuild_history()
    {
        std::vector<ui::ListItem> items;
        for (const ps5cc::HistoryEntry &e : data_.history)
        {
            if (items.size() >= 12)
                break;
            ui::ListItem item;
            item.title = std::string(history_kind(e.kind)) + " · " + e.title;
            item.subtitle = e.detail;
            // "done" with an error: a part did not (the game's package built, a DLC package not),
            // as in the browser (review 30.11.2026)
            const bool partial = e.result == "done" && !e.error.empty();
            item.value = partial                   ? "teilweise"
                         : e.result == "done"      ? "fertig"
                         : e.result == "cancelled" ? "abgebrochen"
                                                   : "gescheitert";
            item.swatch = partial                   ? kWarning
                          : e.result == "done"      ? kGood
                          : e.result == "cancelled" ? kWarning
                                                    : kCritical;
            items.push_back(item);
        }
        if (items.empty())
        {
            ui::ListItem none;
            none.title = "Noch keine Aufträge";
            none.subtitle = "Kopieren, Konvertieren und Prüfen erscheinen hier.";
            items.push_back(none);
        }
        history_.set_items(items);
    }

    void rebuild_chips()
    {
        const ps5cc::Status &s = data_.status;
        chips_[0].label = s.automatic ? "Automatik" : "Beobachten";
        chips_[0].style.dot = s.automatic ? ui::Status::success : ui::Status::neutral;
        chips_[1].label = s.safety ? "Sicherheitsmodus aktiv" : "Sicherheitsmodus aus";
        chips_[1].style.dot = s.safety ? ui::Status::danger : ui::Status::neutral;
        chips_[2].label = s.guard == 1   ? "Wächter: volle Kühlung"
                          : s.guard == 2 ? "Wächter: Regelung reagiert nicht"
                                         : "Wächter bereit";
        chips_[2].style.dot = s.guard != 0 ? ui::Status::danger : ui::Status::success;
        chips_[3].label = s.night ? "Nachtmodus aktiv" : "Nachtmodus aus";
        chips_[3].style.dot = s.night ? ui::Status::accent : ui::Status::neutral;
    }

    // The countdown banner of the over-temperature protection (control.overheat): from the first
    // second it counts, red for the last ten. The texts are the browser's, so both read the same
    // dictionary.
    void update_overheat(app::Feedback &feedback)
    {
        const ps5cc::Status &s = data_.status;
        const int state = s.valid && s.oh_enabled ? std::clamp(s.oh_state, 0, 3) : 0;
        if (state >= 1)
        {
            const int left = std::max(0, s.oh_left_s);
            const std::string hot = std::to_string(s.oh_hot_c);
            oh_banner_.style.kind = state >= 2 ? ui::StatusKind::danger : ui::StatusKind::warning;
            // the red one has no icon: the circle with a cross of "danger" reads as a close button
            oh_banner_.style.icon_size = state >= 2 ? 0.0f : 40.0f;
            oh_banner_.title = "Übertemperaturschutz";
            if (state >= 3)
                oh_banner_.body = "Die Konsole wird jetzt ausgeschaltet.";
            else if (state == 2)
                oh_banner_.body = "Die Konsole wird in " + std::to_string(left) +
                                  " s ausgeschaltet (heißester Sensor " + hot + " °C).";
            else if (left < 60)
                oh_banner_.body = "Zu heiß: " + hot + " °C. Ohne Abkühlung wird die Konsole in " +
                                  std::to_string(left) + " s ausgeschaltet.";
            else
                oh_banner_.body = "Zu heiß: " + hot + " °C. Ohne Abkühlung wird die Konsole in " +
                                  std::to_string((left + 59) / 60) + " Min. ausgeschaltet.";
        }
        if ((state >= 1) != oh_banner_.is_shown())
        {
            if (state >= 1)
                oh_banner_.show(feedback);
            else
                oh_banner_.hide(feedback);
        }
    }

    std::string fan_text() const
    {
        if (!data_.status.valid || data_.status.fan_pct < 0.0f)
            return "–";
        return ps5cc::format_decimal(data_.status.fan_pct, 1) + " %";
    }

    // --------------------------------------------------------------- input

    void update_link(const InputFrame &input, app::Feedback &feedback)
    {
        if (data_.link != shown_link_)
        {
            if (data_.link == Link::starting)
            {
                link_dialog_.dismiss();
                loader_.show(feedback);
                loader_.set_progress(-1.0f);
            }
            else if (data_.link == Link::failed)
            {
                loader_.hide();
                ui::DialogContent content;
                content.icon = ui::StatusKind::danger;
                content.title = "Die App antwortet nicht";
                content.body =
                    data_.link_detail + "\nIst der Jailbreak mit ELF-Loader (Port 9021) geladen?";
                content.buttons = {{"Erneut versuchen", ui::ButtonKind::primary}, {"Beenden"}};
                link_dialog_.open(content, feedback);
            }
            else
            {
                loader_.hide();
                link_dialog_.dismiss();
            }
            shown_link_ = data_.link;
        }
        if (data_.link == Link::starting)
            loader_.subtitle =
                data_.link_detail.empty() ? "Die App wird gestartet …" : data_.link_detail;
        if (link_dialog_.is_open() && link_dialog_.handle(input, feedback) == ui::Event::activated)
        {
            if (link_dialog_.choice() == 0)
                ps5cc::source().retry();
            else
                ps5cc::source().quit_app();
        }
    }

    // ------------------------------------------------------------ self-update

    static bool selfupdate_running(const ps5cc::SelfUpdate &u)
    {
        return u.state == "downloading" || u.state == "checking_files" || u.state == "installing" ||
               u.state == "waiting" || u.state == "restarting";
    }

    static std::string megabytes(double bytes)
    {
        return ps5cc::format_decimal(static_cast<float>(bytes / 1048576.0), 1) + " MB";
    }

    void open_selfupdate(app::Feedback &feedback)
    {
        upd_dialog_.open(selfupdate_content(), feedback);
        upd_asked_ = data_.selfupdate.latest;
        upd_kind_ = UpdAsk::update;
    }

    // The update window's text and boxes (and the style it needs to stay on the screen).
    ui::DialogContent selfupdate_content()
    {
        const ps5cc::SelfUpdate &u = data_.selfupdate;
        ui::DialogContent content;
        content.icon = ui::StatusKind::info;
        content.title = "Neue Version v" + u.latest;
        // short lines: the translation looks each drawn line up
        // "what is new" from the release text (user, 10.12.2026): German, else English, which no
        // dictionary changes
        const bool german = data_.language.empty() || data_.language == "de";
        const std::vector<std::string> &news =
            german ? (u.highlights_de.empty() ? u.highlights_en : u.highlights_de)
                   : (u.highlights_en.empty() ? u.highlights_de : u.highlights_en);
        std::string facts = "Installiert ist v" + u.current + ".\n";
        for (const ps5cc::SelfUpdateFile &f : u.files)
        {
            if (!f.install)
                continue;
            const char *what = f.kind == "app"               ? "App"
                               : f.kind == "tile_fullscreen" ? "Vollbild-Kachel"
                                                             : "Browser-Kachel";
            facts += std::string(what) + " · " + megabytes(f.size) + "\n";
        }
        facts += "Jede Datei wird mit der Prüfsumme von GitHub verglichen.\n";
        if (u.fullscreen_tile)
            facts += "Die Vollbild-Kachel wird ersetzt, sobald diese App geschlossen ist.\n";
        facts += "Danach startet die App neu (etwa 10 Sekunden).";
        // the older copies of the app the new version replaces right after its start
        // (selfcopies.c): one box each, ticked, as on the web page (user, 21.12.2026)
        const std::vector<ps5cc::SelfCopy> copies = ps5cc::copies_for_update(u);
        content.checks = copy_checks(copies, u.latest);
        const int fact_lines = static_cast<int>(std::count(facts.begin(), facts.end(), '\n')) + 1;
        // the window must stay on the screen: the boxes take their room first, then the facts, and
        // what is new gets the rest (the blank line before the boxes goes first)
        int room = copies.empty() ? kUpdateLines - 1 : body_room(content.checks.size(), false);
        bool gap = !copies.empty();
        if (!copies.empty())
            room -= fact_lines + 2;
        std::size_t points = news.size();
        if (!copies.empty() && room < static_cast<int>(points) + 2)
        {
            gap = false;
            ++room;
        }
        if (!copies.empty())
            points = std::min(points, static_cast<std::size_t>(std::max(0, room - 2)));
        std::string body;
        if (points > 0)
        {
            body += "Neu in v" + u.latest + ":\n";
            for (std::size_t i = 0; i < points; ++i)
                body += "\xE2\x80\xA2 " + news[i] + "\n";
            body += "\n";
        }
        body += facts;
        if (!copies.empty())
            body += std::string(gap ? "\n\n" : "\n") + "Auch ersetzen (gleich nach dem Neustart):";
        content.body = body;
        content.buttons = {{"Jetzt aktualisieren", ui::ButtonKind::primary}, {"Später"}};
        // with boxes every line stays one line (a long one is cut): wrapping would push the last
        // lines, the heading of the boxes among them, out of the planned room
        upd_dialog_.style.body_cut = !copies.empty();
        upd_dialog_.style.body_lines =
            copies.empty() ? 17 : static_cast<int>(std::count(body.begin(), body.end(), '\n')) + 1;
        return content;
    }

    // The update window's room for text, in lines of its body: more would push it off the screen.
    static constexpr int kUpdateLines = 18;
    // Seconds the update window waits for the search of the older copies: at most, and when the
    // search has not even started (it starts right after the search for the version).
    static constexpr float kCopiesWait = 15.0f;
    static constexpr float kCopiesLate = 2.0f;
    // At most this many boxes: past it the last one stands for the rest.
    static constexpr std::size_t kMaxChecks = 5;

    // The body lines left beside `boxes` boxes (and the note under them).
    int body_room(std::size_t boxes, bool note) const
    {
        const ui::DialogStyle &st = upd_dialog_.style;
        const float line = st.body_size * st.body_line;
        float used = 0.0f;
        if (boxes > 0)
        {
            const auto n = static_cast<float>(boxes);
            used += n * st.check_height + (n - 1.0f) * st.check_gap + st.padding * 0.5f;
        }
        if (note)
            used += 2.0f * st.check_detail_size * st.body_line + st.padding * 0.5f;
        return static_cast<int>((static_cast<float>(kUpdateLines + 1) * line - used) / line);
    }

    // One ticked box per copy: the place and the file, under it what happens to autoload.txt.
    // The ids of each box go to upd_rows_ in the same order.
    std::vector<ui::DialogCheck> copy_checks(const std::vector<ps5cc::SelfCopy> &copies,
                                             const std::string &target)
    {
        std::vector<ui::DialogCheck> checks;
        upd_rows_.clear();
        const std::size_t singles = copies.size() <= kMaxChecks ? copies.size() : kMaxChecks - 1;
        for (std::size_t i = 0; i < singles; ++i)
        {
            ui::DialogCheck check;
            check.label = ps5cc::copy_line(copies[i]);
            check.detail = ps5cc::copy_detail(copies[i], target);
            checks.push_back(check);
            upd_rows_.push_back({copies[i].id});
        }
        if (copies.size() > singles)
        {
            ui::DialogCheck rest;
            rest.label = "Weitere Kopien: " + std::to_string(copies.size() - singles);
            std::vector<std::string> ids;
            for (std::size_t i = singles; i < copies.size(); ++i)
            {
                const ps5cc::SelfCopy &c = copies[i];
                if (!rest.detail.empty())
                    rest.detail += " · "; // the translation looks each place up
                rest.detail += c.kind == "pldmgr" ? std::string("Payload Manager") : c.place;
                ids.push_back(c.id);
            }
            checks.push_back(rest);
            upd_rows_.push_back(ids);
        }
        return checks;
    }

    // The ids of the ticked boxes (on) and of the others (off).
    void ticked(std::vector<std::string> *on, std::vector<std::string> *off) const
    {
        const std::vector<ui::DialogCheck> &checks = upd_dialog_.checks();
        for (std::size_t i = 0; i < checks.size() && i < upd_rows_.size(); ++i)
        {
            std::vector<std::string> &into = checks[i].on ? *on : *off;
            into.insert(into.end(), upd_rows_[i].begin(), upd_rows_[i].end());
        }
    }

    // After the update (or when a search finds them): the running version asks once about the older
    // copies nobody decided about, as the web page's note does ("Ersetzen" / "Nicht ersetzen").
    void open_copies_ask(const std::vector<ps5cc::SelfCopy> &copies, app::Feedback &feedback)
    {
        const ps5cc::SelfUpdate &u = data_.selfupdate;
        ui::DialogContent content;
        content.icon = ui::StatusKind::info;
        content.title = "Ältere Kopien ersetzen?";
        content.body = "Die App läuft jetzt in v" + u.current + ".\n";
        content.body += "Diese Kopien sind älter und würden beim\n";
        content.body += "nächsten Jailbreak wieder geladen:";
        content.checks = copy_checks(copies, u.current);
        // the app writes the autoloaders' folders itself, with its own file from GitHub
        if (ps5cc::any_autoloader(copies) && !u.self_kept)
            content.note =
                "Für die Autoloader-Ordner lädt die App ihre Datei\n" +
                (u.self_size > 0.0
                     ? "noch einmal von GitHub (" + megabytes(u.self_size) + ") und prüft sie."
                     : std::string("noch einmal von GitHub und prüft sie."));
        if (ps5cc::any_local(copies))
            content.note += std::string(content.note.empty() ? "" : "\n") +
                            "Der Payload Manager lädt die neue Version selbst.\n"
                            "Dafür wird dort die Quelle des Cooling Centers\n"
                            "hinzugefügt. Spätere Updates laufen dann darüber.";
        content.buttons = {{"Ersetzen", ui::ButtonKind::primary}, {"Nicht ersetzen"}};
        upd_dialog_.style.body_cut = false;
        upd_dialog_.style.body_lines = 17;
        upd_dialog_.open(content, feedback);
        upd_kind_ = UpdAsk::copies;
    }

    // The rail's bottom entry while a newer version waits (10.12.2026), where the web page has its
    // button; the rail's last entry is pinned to the bottom only while this one is it.
    void update_nav_entry()
    {
        const ps5cc::SelfUpdate &u = data_.selfupdate;
        const bool running = selfupdate_running(u);
        const bool shown = u.valid && (u.newer || running);
        const bool have = static_cast<int>(nav_.entries().size()) > kAreas;
        if (shown != have)
        {
            std::vector<ui::NavEntry> entries = nav_.entries();
            if (shown)
            {
                ui::NavEntry e;
                e.label = "Jetzt aktualisieren";
                e.action = true;
                e.tag = kNavUpdate;
                entries.push_back(e);
            }
            else
                entries.pop_back();
            nav_.style.footer = shown;
            nav_.set_entries(std::move(entries));
        }
        if (shown)
            nav_.entry(kAreas).disabled = running; // no pill: the label needs the room
        // The same entry heads the Options menu: the rail opens with the touchpad only, Options
        // works from every page (user, 10.12.2026). Never changed while the menu is open.
        const bool in_menu = !menu_.items().empty() && menu_.items().front().tag == kMenuUpdate;
        if (shown != in_menu && !menu_.is_open())
        {
            std::vector<ui::MenuItem> items = menu_.items();
            if (shown)
            {
                ui::MenuItem item;
                item.label = "Jetzt aktualisieren";
                item.shortcut = "v" + u.latest;
                item.tag = kMenuUpdate;
                ui::MenuItem line;
                line.separator = true;
                items.insert(items.begin(), {item, line});
            }
            else
                items.erase(items.begin(), items.begin() + 2);
            menu_.set_items(std::move(items));
        }
        if (shown && in_menu && !menu_.is_open())
        {
            ui::MenuItem &item = menu_.item(0);
            item.disabled = running;
            item.shortcut = "v" + u.latest;
        }
    }

    void update_selfupdate(float dt, app::Feedback &feedback)
    {
        update_nav_entry();
        const ps5cc::SelfUpdate &u = data_.selfupdate;
        if (u.ask_round != upd_round_)
        {
            upd_round_ = u.ask_round;
            upd_want_ = u.valid && u.newer && !selfupdate_running(u) && !upd_dialog_.is_open();
        }
        if (upd_want_ && (upd_dialog_.is_open() || !u.newer || selfupdate_running(u)))
            upd_want_ = false;
        // once per new version, on its own: only when nothing else is open and the app is idle
        const bool by_itself = u.valid && u.enabled && u.newer && !u.dismissed &&
                               upd_asked_ != u.latest && (u.state == "idle" || u.state == "done") &&
                               data_.link == Link::online && data_.status.valid && !overlay_open();
        // the search for the older copies follows the search for the version: the window waits for
        // it (a few seconds at most), so its boxes are there
        if (upd_want_ || by_itself)
        {
            upd_wait_ += dt;
            const bool scanned = ps5cc::copies_scanned(u) ||
                                 (!u.copies_scanning && upd_wait_ >= kCopiesLate) ||
                                 upd_wait_ >= kCopiesWait;
            if (scanned)
            {
                upd_want_ = false;
                upd_wait_ = 0.0f;
                open_selfupdate(feedback);
            }
        }
        else
            upd_wait_ = 0.0f;
        // the search ended after the window opened without boxes: they join it
        if (upd_dialog_.is_open() && upd_kind_ == UpdAsk::update && upd_rows_.empty() &&
            upd_asked_ == u.latest && ps5cc::copies_scanned(u) &&
            !ps5cc::copies_for_update(u).empty())
            upd_dialog_.set_content(selfupdate_content());
        // the older copies the running version asks about: once per version and set of copies, on
        // its own, when nothing else is open (the update question comes first)
        const std::vector<ps5cc::SelfCopy> pending = ps5cc::copies_pending(u);
        if (!pending.empty() && u.valid && !(u.newer && !u.dismissed) && !selfupdate_running(u) &&
            data_.link == Link::online && data_.status.valid && !overlay_open())
        {
            std::string key = u.current;
            for (const ps5cc::SelfCopy &c : pending)
                key += "\n" + c.id;
            if (key != copies_asked_)
            {
                copies_asked_ = key;
                open_copies_ask(pending, feedback);
            }
        }
        // the band: what the update does now, or the replacing of the older copies
        const bool running = selfupdate_running(u);
        const ps5cc::SelfCopiesJob &cj = u.copies_job;
        const bool copies_running = !running && cj.state == "running";
        if (copies_running)
        {
            upd_banner_.title = "Ersetzt die älteren Kopien der App …";
            upd_banner_.body =
                cj.total > 0.0
                    ? cj.text + " \xC2\xB7 " +
                          std::to_string(static_cast<int>(cj.done * 100.0 / cj.total)) + " %"
                    : cj.text;
        }
        if (running)
        {
            upd_banner_.title = "Aktualisierung auf v" + u.latest;
            if (u.state == "downloading")
                upd_banner_.body =
                    u.total > 0.0
                        ? "Lädt " + u.file + " … " +
                              std::to_string(static_cast<int>(u.done * 100.0 / u.total)) + " %"
                        : "Lädt …";
            else if (u.state == "checking_files")
                upd_banner_.body = "Prüft die Dateien …";
            else if (u.state == "installing")
                upd_banner_.body = "Ersetzt die Kacheln …";
            else
                upd_banner_.body = u.message;
        }
        if ((running || copies_running) != upd_banner_.is_shown())
        {
            if (running || copies_running)
                upd_banner_.show(feedback);
            else
                upd_banner_.hide(feedback);
        }
        // an end that is not the restart: said once
        if (u.state != upd_state_)
        {
            if ((u.state == "failed" || u.state == "cancelled") && !upd_state_.empty() &&
                !u.message.empty())
                toasts_.push(u.state == "failed" ? ui::StatusKind::danger : ui::StatusKind::info,
                             "Aktualisierung", u.message);
            upd_state_ = u.state;
        }
        // the replacing's result, once: seen running here, now ended (the console app also says it
        // in a notification when the choice came with the update)
        if (cj.state != copies_state_ || cj.seq != copies_seq_)
        {
            if (copies_state_ == "running" && (cj.state == "done" || cj.state == "failed") &&
                !cj.message.empty())
                toasts_.push(cj.state == "failed" ? ui::StatusKind::danger
                                                  : ui::StatusKind::success,
                             "Aktualisierung", cj.message);
            copies_state_ = cj.state;
            copies_seq_ = cj.seq;
        }
    }

    void route(const InputFrame &input, app::Feedback &feedback)
    {
        ps5cc::Source &src = ps5cc::source();
        if (upd_dialog_.is_open())
        {
            if (upd_dialog_.handle(input, feedback) == ui::Event::activated)
            {
                const int choice = upd_dialog_.choice();
                std::vector<std::string> on;
                std::vector<std::string> off;
                ticked(&on, &off);
                // "Ersetzen" with no box ticked is "Nicht ersetzen"; the unticked ones are declined
                if (upd_kind_ == UpdAsk::copies)
                {
                    if (choice == 0 && !on.empty())
                        src.selfupdate_copies("copies_replace", on, off);
                    else
                    {
                        // the copies shown stay; one found later is asked about
                        std::vector<std::string> shown = on;
                        shown.insert(shown.end(), off.begin(), off.end());
                        src.selfupdate_copies("copies_skip", shown, {});
                    }
                }
                // with boxes: the ticked copies go along, the unticked ones stay (a copy that was
                // not shown is asked about by the new version)
                else if (choice == 0 && !upd_rows_.empty())
                    src.selfupdate_copies("install", on, off);
                else
                    src.selfupdate_action(choice == 0 ? "install" : "later");
            }
            return;
        }
        if (extras_.modal())
        {
            extras_.handle(input, feedback);
            return;
        }
        if (tools_.modal())
        {
            tools_.handle(input, feedback);
            return;
        }
        if (hints_dialog_.is_open())
        {
            (void)hints_dialog_.handle(input, feedback); // one button, ○ closes it as well
            return;
        }
        if (history_ask_.is_open())
        {
            // only "Löschen" in the question empties the history
            if (history_ask_.handle(input, feedback))
                src.system_post("jobs/history/clear", "{}");
            return;
        }
        if (sheet_.is_open())
        {
            sheet_.handle(input, feedback);
            return;
        }
        ps5cc::Page *page = current_page();
        if (page != nullptr && page->modal())
        {
            page->handle(input, feedback);
            return;
        }
        if (language_menu_.is_open())
        {
            if (language_menu_.handle(input, feedback) == ui::Event::changed)
                choose_language(src, language_menu_.focus());
            return;
        }
        if (menu_.is_open())
        {
            if (menu_.handle(input, feedback) == ui::Event::activated)
            {
                const int tag = menu_.items()[static_cast<std::size_t>(menu_.focus())].tag;
                if (tag == kMenuUpdate)
                    src.selfupdate_action("ask");
                else if (tag == kMenuWeb)
                    src.open_web_ui();
                else if (tag == kMenuReload)
                    src.reload();
                else if (tag == kMenuQuit)
                    src.quit_app();
                else if (tag >= kMenuStandby && tag <= kMenuSafe)
                    do_power(tag, feedback);
                else if (tag == kMenuLanguage)
                    open_languages(feedback);
            }
            return;
        }
        if (input.is_pressed(Action::menu))
        {
            menu_.open({1824.0f - 60.0f, 44.0f, 60.0f, 64.0f}, feedback);
            return;
        }
        if (input.is_pressed(Action::page_prev) || input.is_pressed(Action::page_next))
        {
            step_area(input.is_pressed(Action::page_next) ? 1 : -1, input, feedback);
            return;
        }
        if (input.is_pressed(Action::touch))
        {
            set_nav_focus(!nav_focus_, feedback);
            return;
        }
        if (nav_focus_)
        {
            route_nav(input, feedback);
            return;
        }
        // The screen's own sub-tabs; Payloads and Protokoll switch theirs on the page.
        if (input.is_pressed(Action::jump_prev) || input.is_pressed(Action::jump_next))
        {
            ui::TabBar *tabs = const_cast<ui::TabBar *>(own_subtabs());
            if (tabs != nullptr)
            {
                if (tabs->step(input.is_pressed(Action::jump_next) ? 1 : -1, input, feedback) ==
                    ui::Event::changed)
                    switched();
                return;
            }
        }
        // The sidebar opens with the touchpad only: left belongs to the page (user, 31.10.2026).
        const View v = view();

        switch (v)
        {
        case kCooling:
            route_cooling(input, feedback);
            break;
        case kGames:
            route_games(input, feedback);
            break;
        case kJobs:
            route_jobs(input, feedback);
            break;
        case kPlaceholder:
            if (input.is_pressed(Action::confirm))
                src.open_web_ui();
            break;
        default:
            if (page != nullptr)
                page->handle(input, feedback);
            break;
        }
    }

    void set_nav_focus(bool focus, app::Feedback &feedback)
    {
        if (focus == nav_focus_)
            return;
        nav_focus_ = focus;
        nav_.set_focused(focus);
        nav_.set_expanded(focus);
        // Opened over the page it covers it fully (user, 30.10.2026); folded back it is a
        // see-through panel again, once it has slid in (see update()).
        if (focus)
            nav_.style.theme = ps5cc::solid_theme(theme_);
        if (focus)
            nav_.set_focus(nav_.current(), true);
        feedback.play(focus ? audio::Cue::open : audio::Cue::back);
    }

    void route_nav(const InputFrame &input, app::Feedback &feedback)
    {
        if (input.nav == Direction::right && !input.nav_repeat)
        {
            set_nav_focus(false, feedback);
            return;
        }
        const int before = nav_.current();
        const ui::Event event = nav_.handle(input, feedback);
        if (event == ui::Event::activated)
        {
            // read before the rail loses the focus: it then points at the current page again
            const bool update =
                nav_.entries()[static_cast<std::size_t>(nav_.focus())].tag == kNavUpdate;
            set_nav_focus(false, feedback);
            if (update)
                ps5cc::source().selfupdate_action("ask");
            else if (nav_.current() != before)
                switched();
        }
        else if (event == ui::Event::cancelled)
        {
            set_nav_focus(false, feedback);
        }
    }

    // L1/R1: the previous or next page of the sidebar, from anywhere.
    void step_area(int direction, const InputFrame &input, app::Feedback &feedback)
    {
        const int next = nav_.current() + direction;
        if (next < 0 || next >= kAreas)
        {
            if (!input.nav_repeat)
                feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.6f);
            return;
        }
        nav_.set_current(next);
        nav_.set_focus(next, !nav_focus_);
        feedback.play(audio::Cue::tab);
        switched();
    }

    void switched()
    {
        const View v = view();
        ps5cc::source().watch(v == kJobs        ? ps5cc::Watch::jobs
                              : v == kSettings  ? ps5cc::Watch::settings
                              : v == kCurve     ? ps5cc::Watch::curve
                              : v == kHistory   ? ps5cc::Watch::history
                              : v == kPayloads  ? ps5cc::Watch::payloads
                              : v == kLogs      ? ps5cc::Watch::logs
                              : v == kPackages  ? ps5cc::Watch::packages
                              : v == kKraken    ? ps5cc::Watch::kraken
                              : v == kEmulators ? ps5cc::Watch::emulators
                              : v == kDisc      ? ps5cc::Watch::disc
                              : v == kStorage   ? ps5cc::Watch::storage
                              : v == kPlaytime  ? ps5cc::Watch::playtime
                              : v == kSaves     ? ps5cc::Watch::saves
                              : v == kBackups   ? ps5cc::Watch::backups
                              : v == kFiles     ? ps5cc::Watch::files
                              : v == kProfile   ? ps5cc::Watch::profile
                                                : ps5cc::Watch::none);
        if (ps5cc::Page *page = current_page())
            page->enter();
        if (v == kGames)
            games_.enter();
        if (v == kCooling)
            chart_.enter();
        placeholder_age_ = 0.0f;
    }

    void route_cooling(const InputFrame &input, app::Feedback &feedback)
    {
        if (input.nav == Direction::left || input.nav == Direction::right)
        {
            const int next = target_ + (input.nav == Direction::right ? 1 : -1);
            if (next < kTargetMin || next > kTargetMax)
            {
                if (!input.nav_repeat)
                    feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.6f);
                target_refusal_.trigger();
                return;
            }
            target_ = next;
            pending_target_ = next;
            apply_in_ = kApplyDelay;
            target_bump_.trigger();
            feedback.play(audio::Cue::slider, 1.0f, 0.0f,
                          0.8f + 0.01f * static_cast<float>(next - 50));
            return;
        }
        if (input.is_pressed(Action::confirm) && pending_target_ > 0)
        {
            apply_target();
            feedback.play(audio::Cue::select);
        }
    }

    void apply_target()
    {
        ps5cc::source().set_target(pending_target_);
        applied_target_ = pending_target_;
        pending_target_ = 0;
    }

    void route_games(const InputFrame &input, app::Feedback &feedback)
    {
        const int before = games_.focus();
        const ui::Event event = games_.handle(input, feedback);
        if (games_.focus() != before)
            fill_game_info();
        const ps5cc::Game *g = focused_game();
        if (event == ui::Event::activated && g != nullptr)
        {
            ps5cc::source().launch(g->id);
            return;
        }
        if (input.is_pressed(Action::north) && g != nullptr)
        {
            fill_details();
            sheet_.open(feedback);
            return;
        }
        // □: the game tools, as the buttons under each card of the web app (□ is the kit's "more
        // for this item").
        if (input.is_pressed(Action::west) && g != nullptr)
            tools_.open_menu(*g, g->id == data_.status.game_id, feedback);
    }

    void route_jobs(const InputFrame &input, app::Feedback &feedback)
    {
        if (input.nav == Direction::up || input.nav == Direction::down)
        {
            const int next = job_focus_ + (input.nav == Direction::down ? 1 : -1);
            if (next >= 0 && next < static_cast<int>(JobKind::count))
            {
                job_focus_ = next;
                feedback.play(audio::Cue::focus);
            }
            else if (!input.nav_repeat)
            {
                feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.6f);
            }
            return;
        }
        // X: the history of the jobs emptied, as with the browser's button - after the question
        // that says how much goes (review of 21.11.2026: the full-screen app could show the history
        // but not empty it)
        if (input.is_pressed(Action::confirm))
        {
            if (data_.history.empty())
            {
                feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.6f);
                return;
            }
            // the snapshot holds the newest twenty only, the app keeps up to 500 and all of them go
            const std::size_t n = data_.history.size();
            history_ask_.open("Verlauf leeren?",
                              {n == 1                      ? std::string("1 Eintrag")
                               : n >= ps5cc::kHistoryShown ? std::string("Alle Einträge")
                                                           : std::to_string(n) + " Einträge"},
                              {"Aufträge, die gerade laufen, bleiben."}, feedback,
                              "Aus dem Verlauf der Aufträge wird gelöscht:");
            return;
        }
        // △ on the conversion's card: its queue (several games one after the other)
        if (input.is_pressed(Action::north) && job_focus_ == static_cast<int>(JobKind::convert))
        {
            tools_.open_queue(feedback);
            return;
        }
        if (input.is_pressed(Action::west))
        {
            const ps5cc::Job &job = data_.jobs[static_cast<std::size_t>(job_focus_)];
            if (!job.active)
            {
                // a conversion that has ended and that Dump Forge said something about: □ shows
                // what it said (while the job runs □ cancels it, the card names the count)
                if (!job.hints.empty())
                {
                    open_hints(job, feedback);
                    return;
                }
                feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.6f);
                return;
            }
            if (!job.cancellable)
            {
                feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.6f);
                toasts_.push(ui::StatusKind::info, "Lässt sich nicht abbrechen",
                             static_cast<JobKind>(job_focus_) == JobKind::deletion
                                 ? "Ein Löschen, das begonnen hat, läuft bis zum Ende."
                                 : "ShadowMountPlus lässt diesen Auftrag gerade nicht abbrechen.");
                return;
            }
            // No second question (user, 27.10.2026): □ cancels at once.
            feedback.play(audio::Cue::select);
            ps5cc::source().cancel_job(static_cast<JobKind>(job_focus_));
        }
    }

    // What Dump Forge said about a conversion: each sentence in the language of the app (a dialog
    // looks its lines up as they are drawn, and a wrapped sentence matches no entry).
    void open_hints(const ps5cc::Job &job, app::Feedback &feedback)
    {
        ui::DialogContent content;
        content.icon = ui::StatusKind::warning;
        content.title =
            job.hints.size() == 1 ? "Hinweis von Dump Forge" : "Hinweise von Dump Forge";
        std::vector<std::string> said;
        for (const std::string &hint : job.hints)
            said.emplace_back(gfx::filter_text(hint));
        content.body = "„" + job.name + "“\n\n" + ps5cc::hints_body(said);
        content.note =
            "Der Auftrag bricht deswegen nicht ab.\nOb das Ergebnis läuft, zeigt ein Test.";
        content.buttons = {{"Schließen", ui::ButtonKind::primary}};
        hints_dialog_.open(content, feedback);
    }

    // □ on a job's card: its hints once a conversion has ended with some, else "Abbrechen".
    const char *jobs_square_label() const
    {
        const ps5cc::Job &job = data_.jobs[static_cast<std::size_t>(job_focus_)];
        return !job.active && !job.hints.empty() ? "Hinweise" : "Abbrechen";
    }

    // Power-Optionen fire at once – nothing is asked twice (user, 27.10.2026).
    void do_power(int tag, app::Feedback &feedback)
    {
        const char *action = tag == kMenuStandby  ? "standby"
                             : tag == kMenuReboot ? "reboot"
                             : tag == kMenuOff    ? "off"
                                                  : "safemode";
        const char *what = tag == kMenuStandby  ? "Ruhemodus"
                           : tag == kMenuReboot ? "Neustart"
                           : tag == kMenuOff    ? "Ausschalten"
                                                : "Abgesicherter Modus";
        feedback.play(audio::Cue::select);
        toasts_.push(ui::StatusKind::info, what, "Die Konsole bekommt den Auftrag.");
        ps5cc::source().power(action);
    }

    // The language entry of the menu names the choice; "automatic" also names what the console
    // gave.
    void show_language()
    {
        const std::string &setting = data_.config.tv_language;
        const std::string shown =
            setting.empty() ? "Automatisch (" + std::string(language_name(data_.language)) + ")"
                            : std::string(language_name(setting));
        for (int i = 0; i < static_cast<int>(menu_.items().size()); ++i)
        {
            if (menu_.items()[static_cast<std::size_t>(i)].tag == kMenuLanguage)
                menu_.item(i).shortcut = shown;
        }
        for (int i = 0; i < static_cast<int>(std::size(kLanguages)); ++i)
            language_menu_.item(i).checked = setting == kLanguages[i];
        language_menu_.item(0).shortcut = language_name(data_.language);
    }

    // The list opens on the language in use, so confirm alone keeps it.
    void open_languages(app::Feedback &feedback)
    {
        show_language();
        language_menu_.open({1824.0f - 60.0f, 44.0f, 60.0f, 64.0f}, feedback);
        for (int i = 0; i < static_cast<int>(std::size(kLanguages)); ++i)
        {
            if (language_menu_.items()[static_cast<std::size_t>(i)].checked)
                language_menu_.set_focus(i);
        }
    }

    // One press picks it (nothing asked: user, 27.10.2026); the app keeps it in its settings.
    void choose_language(ps5cc::Source &src, int index)
    {
        const std::string chosen = kLanguages[static_cast<std::size_t>(index)];
        if (chosen != data_.config.tv_language)
        {
            data_.config.tv_language = chosen;
            src.save_config("{\"tv_language\":\"" + chosen + "\"}");
        }
        show_language(); // the menu flipped the tick; it belongs on the choice
    }

    void show_notice(const ps5cc::Notice &n, app::Feedback &feedback)
    {
        if (n.kind == ps5cc::Notice::Kind::other_running)
        {
            // A start the user asked for while another game runs: that one is closed and the new
            // one started, without a question (user, 27.10.2026). The start follows once the status
            // no longer names the closed game.
            // The same answer again while this switch is under way: the game being closed is
            // still there, but the status did not name it (it runs behind this app), so the
            // start went out at once. It is tried again a little later, without closing and
            // announcing a second time (audit 04.12.2026).
            if (switch_total_ > 0.0f && n.target_id == switch_target_ &&
                n.running_id == running_id_)
            {
                switch_wait_ = switch_total_;
                switch_retry_in_ = 2.0f;
                return;
            }
            running_id_ = n.running_id;
            switch_target_ = n.target_id;
            switch_wait_ = kSwitchWaitSeconds;
            switch_total_ = kSwitchWaitSeconds;
            switch_retry_in_ = 0.0f;
            ps5cc::source().close_game(n.running_id);
            toasts_.push(ui::StatusKind::info, "Spiel wird gewechselt",
                         "„" + n.running_name + "“ wird beendet, danach startet „" + n.target_name +
                             "“.");
            feedback.play(audio::Cue::select);
            return;
        }
        if (n.kind == ps5cc::Notice::Kind::job_started)
        {
            // Straight to the job's card, as the web app's dialog turns into the job's progress:
            // what runs, how far, and □ to cancel. Only from the library itself; elsewhere the
            // toast says where to look.
            const bool here = view() == kGames;
            toasts_.push(ui::StatusKind::success, n.title,
                         n.body + (here ? "" : " · Fortschritt unter Spiele → Aufträge"));
            if (here && n.job != JobKind::count)
            {
                games_tabs_.set_active(game_tab_of(kJobs));
                job_focus_ = static_cast<int>(n.job);
                feedback.play(audio::Cue::tab);
                switched();
            }
            return;
        }
        if (n.kind == ps5cc::Notice::Kind::leaving)
        {
            toasts_.push(ui::StatusKind::success, n.title, n.body);
            if (leave_in_ <= 0.0f)
                leave_in_ = 1.2f;
            return;
        }
        const ui::StatusKind kind = n.kind == ps5cc::Notice::Kind::success ? ui::StatusKind::success
                                    : n.kind == ps5cc::Notice::Kind::error ? ui::StatusKind::danger
                                                                           : ui::StatusKind::info;
        // a long text stays long enough to be read
        const float seconds = std::clamp(static_cast<float>(n.body.size()) / 18.0f, 4.0f, 15.0f);
        toasts_.push(kind, n.title, n.body, seconds);
    }

    // ---------------------------------------------------------------- draw

    void draw_initials(ui::Canvas &canvas, const Rect &box, const std::string &name,
                       float size) const
    {
        const Color fill = ui::Avatar::color_of(name, 0.55f, 0.55f);
        canvas.list.rounded_rect(box, box.w * 0.22f, fill);
        ui::text(canvas.list, canvas.fonts.semibold, ui::Avatar::initials_of(name),
                 box.x + box.w * 0.5f, box.y + box.h * 0.5f + size * 0.36f, size,
                 Color::rgb(0xffffff), gfx::Align::center);
    }

    // The game's cover once the worker has brought it, faded in over the initials it replaces.
    void draw_cover(ui::Canvas &canvas, const Rect &box, const std::string &id,
                    const std::string &name, float size) const
    {
        const ps5cc::CoverShown cover =
            id.empty() ? ps5cc::CoverShown{} : ps5cc::covers().texture_of(id);
        const float alpha = cover.texture == 0                 ? 0.0f
                            : context_.settings.reduced_motion ? 1.0f
                                                               : cover.alpha;
        if (alpha < 1.0f)
            draw_initials(canvas, box, name, size);
        if (alpha > 0.0f)
            canvas.list.image(cover.texture, box, gfx::kFullUv, Color{1.0f, 1.0f, 1.0f, alpha},
                              box.w * 0.22f);
    }

    // The area's picture behind everything (user, 29.10.2026), dimmed so text stays readable:
    // darker on the left (sidebar, titles) and at the top and bottom (title line, hint row), the
    // picture showing most on the right.
    void draw_area_picture(ui::Canvas &canvas) const
    {
        const std::uint32_t tex = ps5cc::backdrops().texture(backdrop_slot(nav_.current()));
        if (tex == 0)
            return;
        gfx::DrawList &list = canvas.list;
        const Rect screen{0.0f, 0.0f, 1920.0f, 1080.0f};
        list.image(tex, screen, gfx::kFullUv, Color{1.0f, 1.0f, 1.0f, 1.0f}, 0.0f);
        list.gradient_rect_h(screen, 0.0f, kNavy.with_alpha(0.80f), kNavy.with_alpha(0.12f));
        list.gradient_rect({0.0f, 0.0f, 1920.0f, 200.0f}, 0.0f, kNavy.with_alpha(0.75f),
                           kNavy.with_alpha(0.0f));
        list.gradient_rect({0.0f, 860.0f, 1920.0f, 220.0f}, 0.0f, kNavy.with_alpha(0.0f),
                           kNavy.with_alpha(0.85f));
    }

    void panel(ui::Canvas &canvas, const Rect &r) const
    {
        ui::Painter paint(canvas.list, canvas.fonts, theme_);
        paint.panel(r);
    }

    void draw_header(ui::Canvas &canvas) const
    {
        gfx::DrawList &list = canvas.list;
        const ui::Fonts &fonts = canvas.fonts;
        // The app's name heads the sidebar column; the page's name follows it on the same line.
        const float brand = ui::text(list, fonts.semibold, "PS5 COOLING & SYSTEM CENTER", kMargin,
                                     52.0f, 18.0f, kBlue, gfx::Align::left, 3.0f);
        const float pro =
            ui::text(list, fonts.display, "Pro", kMargin + brand + 14.0f, 53.0f, 22.0f, kInk);
        // The app's version follows the title, small and muted (it was only on the System page).
        float ver = 0.0f;
        if (!data_.app_version.empty())
        {
            ver = 12.0f + ui::text(list, fonts.regular, "v" + data_.app_version,
                                   kMargin + brand + 14.0f + pro + 12.0f, 53.0f, 18.0f, kMuted);
            // the tile is older than the app: its pages lack what the app has (25.11.2026)
            if (tile_older())
                ver += 8.0f + ui::text(list, fonts.semibold, "Kachel " + data_.tile_version,
                                       kMargin + brand + 14.0f + pro + ver + 12.0f, 53.0f, 18.0f,
                                       kWarning);
        }
        // a newer version waits (10.12.2026): "v2.9.0 → v2.10.0", also with the rail closed
        if (!data_.app_version.empty() && data_.selfupdate.valid && data_.selfupdate.newer)
        {
            ver += 8.0f + ui::text(list, fonts.semibold, "\xE2\x86\x92 v" + data_.selfupdate.latest,
                                   kMargin + brand + 14.0f + pro + ver + 20.0f, 53.0f, 18.0f,
                                   kWarning);
            // where the button is without the rail: the Options menu (10.12.2026)
            ver +=
                8.0f + ui::text(list, fonts.regular, "(Options-Taste)",
                                kMargin + brand + 14.0f + pro + ver + 20.0f, 53.0f, 18.0f, kMuted);
        }
        const int area = nav_.current();
        if (area >= 0 && area < static_cast<int>(nav_.entries().size()))
        {
            const float x = kMargin + brand + 14.0f + pro + ver + 22.0f;
            list.rounded_rect({x, 38.0f, 2.0f, 20.0f}, 1.0f, Color::rgb(0x3880ff, 0.4f));
            ui::text(list, fonts.semibold, nav_.entries()[static_cast<std::size_t>(area)].label,
                     x + 22.0f, 53.0f, 22.0f, kInk);
        }

        if (const ui::TabBar *tabs = own_subtabs())
        {
            tabs->draw(canvas);
            ps5cc::draw_subtab_glyphs(canvas, *tabs);
        }

        // What runs on the console right now, top right on the title line.
        const ps5cc::Status &s = data_.status;
        ui::Painter paint(list, fonts, theme_);
        const std::string name =
            ui::fit_label(paint, s.game_name.empty() ? "Kein Spiel" : s.game_name, 22.0f, 640.0f);
        const float w =
            ui::text(list, fonts.semibold, name, 1824.0f, 53.0f, 22.0f, kInk, gfx::Align::right);
        ui::text(list, fonts.regular, s.game_name.empty() ? "Startbildschirm ·" : "Im Spiel ·",
                 1824.0f - w - 10.0f, 53.0f, 18.0f, kMuted, gfx::Align::right);
    }

    void draw_cooling(ui::Canvas &canvas) const
    {
        gfx::DrawList &list = canvas.list;
        const ui::Fonts &fonts = canvas.fonts;
        const ps5cc::Status &s = data_.status;

        struct TempTile
        {
            const char *label;
            const char *note;
            int value;
        };
        const TempTile tiles[] = {
            {"Prozessor", "CPU", s.cpu_c},
            {"Hauptchip", "SoC", s.soc_c},
            {"Grafik", s.gpu_c < 0 ? "nur PS5 Pro" : "GPU", s.gpu_c},
        };
        const float tile_w = (kLeftW - 2.0f * 24.0f) / 3.0f;
        for (int i = 0; i < 3; ++i)
        {
            const float in = tween::stagger(age_, i);
            const Rect r{kLeftX + static_cast<float>(i) * (tile_w + 24.0f),
                         kTop + 10.0f + 30.0f * (1.0f - in), tile_w, 236.0f};
            list.push_opacity(in);
            panel(canvas, r);
            ui::text(list, fonts.semibold, tiles[i].label, r.x + 30.0f, r.y + 50.0f, 24.0f, kInk);
            ui::text(list, fonts.regular, tiles[i].note, r.x + r.w - 30.0f, r.y + 50.0f, 20.0f,
                     kMuted, gfx::Align::right);
            char value[16];
            if (tiles[i].value >= 0)
                std::snprintf(value, sizeof(value), "%d", tiles[i].value);
            else
                std::snprintf(value, sizeof(value), "–");
            const Color ink = tiles[i].value >= 0 ? temp_color(tiles[i].value) : kMuted;
            const float w =
                ui::text(list, fonts.display, value, r.x + 30.0f, r.y + 168.0f, 104.0f, ink);
            if (tiles[i].value >= 0)
                ui::text(list, fonts.display, "°C", r.x + 40.0f + w, r.y + 168.0f, 40.0f, kMuted);
            // How close to 100 °C, as a thin line along the bottom.
            const float level =
                tiles[i].value >= 0
                    ? std::clamp(static_cast<float>(tiles[i].value) / 100.0f, 0.0f, 1.0f)
                    : 0.0f;
            const Rect track{r.x + 30.0f, r.y + r.h - 34.0f, r.w - 60.0f, 8.0f};
            list.rounded_rect(track, 4.0f, Color::rgb(0x1a2850));
            list.rounded_rect({track.x, track.y, track.w * level, track.h}, 4.0f, ink);
            list.pop_opacity();
        }

        chart_.draw(canvas);

        // ---- right column: fan gauge, target, states ----
        const Rect fan_box{kRightX, kTop + 10.0f, kRightW, 380.0f};
        panel(canvas, fan_box);
        ui::text(list, fonts.semibold, "Lüfter", fan_box.x + 30.0f, fan_box.y + 50.0f, 24.0f, kInk);
        ui::text(list, fonts.regular, s.automatic ? "Automatik" : "Beobachten",
                 fan_box.x + fan_box.w - 30.0f, fan_box.y + 50.0f, 20.0f, kMuted,
                 gfx::Align::right);
        gauge_.draw(canvas);

        const Rect target_box{kRightX, kTop + 414.0f, kRightW, 214.0f};
        panel(canvas, target_box);
        ui::text(list, fonts.semibold, "Zieltemperatur", target_box.x + 30.0f, target_box.y + 50.0f,
                 24.0f, kInk);
        const char *state = pending_target_ > 0 ? "wird übernommen …"
                            : data_.status.target_c > 0 && data_.status.target_c != target_
                                ? "wartet auf die App"
                                : "übernommen";
        ui::text(list, fonts.regular, state, target_box.x + target_box.w - 30.0f,
                 target_box.y + 50.0f, 20.0f, pending_target_ > 0 ? kWarning : kMuted,
                 gfx::Align::right);
        char target[16];
        std::snprintf(target, sizeof(target), "%d °C", target_);
        const float cx =
            target_box.x + target_box.w * 0.5f + ui::shake(target_refusal_.value, clock_);
        const float pop = 1.0f + 0.06f * target_bump_.value;
        ui::text(list, fonts.display, target, cx, target_box.y + 150.0f, 76.0f * pop, kInk,
                 gfx::Align::center);
        const ui::GlyphStyle glyphs = ui::GlyphStyle::dark();
        ui::draw_button(list, fonts, glyphs, ui::Button::dpad, target_box.x + 40.0f,
                        target_box.y + 124.0f, 46.0f);
        ui::text(list, fonts.regular, "50 – 91", target_box.x + target_box.w - 30.0f,
                 target_box.y + 134.0f, 20.0f, kMuted, gfx::Align::right);

        // States as chips, wrapped into rows under the target.
        const Rect states{kRightX, kTop + 652.0f, kRightW, kBottom - kTop - 652.0f};
        panel(canvas, states);
        ui::Painter paint(list, fonts, theme_);
        float x = states.x + 26.0f;
        float y = states.y + 24.0f;
        for (ui::Chip &chip : chips_)
        {
            const float w = chip.width(paint);
            if (x + w > states.x + states.w - 26.0f)
            {
                x = states.x + 26.0f;
                y += 54.0f;
            }
            chip.set_bounds({x, y, w, 42.0f});
            chip.draw(canvas);
            x += w + 12.0f;
        }
    }

    void draw_games(ui::Canvas &canvas) const
    {
        gfx::DrawList &list = canvas.list;
        const ui::Fonts &fonts = canvas.fonts;
        if (!data_.games_loaded)
        {
            panel(canvas, games_.bounds());
            ui::text(list, fonts.semibold, "Spiele werden geladen …", kLeftX + 40.0f, kTop + 90.0f,
                     28.0f, kMuted);
        }
        else
        {
            games_.draw(canvas);
        }

        const Rect card{kRightX, kTop + 10.0f, kRightW, kBottom - kTop - 10.0f};
        panel(canvas, card);
        const ps5cc::Game *g = focused_game();
        if (g == nullptr)
            return;
        draw_cover(canvas, {card.x + 36.0f, card.y + 36.0f, 150.0f, 150.0f}, g->id, g->name, 56.0f);
        float y = card.y + 70.0f;
        const float text_x = card.x + 212.0f;
        const float text_w = card.w - 248.0f;
        int lines = 0;
        for (const std::string &line : fonts.display.font->wrap(g->name, 34.0f, text_w))
        {
            if (++lines > 3)
                break;
            ui::text(list, fonts.display, line, text_x, y, 34.0f, kInk);
            y += 44.0f;
        }
        const bool running = g->id == data_.status.game_id;
        ui::text(list, fonts.semibold, running ? "Läuft gerade" : g->platform, text_x, y + 8.0f,
                 22.0f, running ? kGood : kMuted);
        game_info_.draw(canvas);

        const ui::Hint hints[] = {{ui::Button::cross, running ? "Nach vorn holen" : "Starten"},
                                  {ui::Button::triangle, "Details"},
                                  {ui::Button::square, "Aktionen"}};
        ui::HintLayout layout;
        layout.size = 36.0f;
        layout.text_size = 22.0f;
        layout.cy = card.y + card.h - 44.0f;
        // longer words (fr, ru) would leave the card: the same row, smaller
        if (ui::measure_hints(fonts, hints, 3, layout) > card.w - 72.0f)
        {
            layout.size = 30.0f;
            layout.text_size = 18.0f;
        }
        ui::draw_hints(list, fonts, ui::GlyphStyle::dark(), hints, 3, card.x + 36.0f, false,
                       layout);
    }

    // Five cards, one per kind of job: copy, convert, image, ShadowMountPlus, delete.
    static Rect job_rect(int index)
    {
        constexpr float kGap = 16.0f;
        const float h = (kBottom - kTop - 10.0f - 4.0f * kGap) / 5.0f;
        return {kLeftX, kTop + 10.0f + static_cast<float>(index) * (h + kGap), kLeftW, h};
    }

    void draw_jobs(ui::Canvas &canvas) const
    {
        gfx::DrawList &list = canvas.list;
        const ui::Fonts &fonts = canvas.fonts;
        // The focus: a ring that glides between the job panels.
        const Rect ring = job_focus_amount_.value();
        list.bordered_rect({ring.x - 5.0f, ring.y - 5.0f, ring.w + 10.0f, ring.h + 10.0f}, 22.0f,
                           Color::rgb(0x3880ff, 0.10f), 3.0f, Color::rgb(0x6aa2ff, 0.9f));
        ui::Painter paint(list, fonts, theme_);
        for (int i = 0; i < static_cast<int>(JobKind::count); ++i)
        {
            const Rect r = job_rect(i);
            const ps5cc::Job &job = data_.jobs[static_cast<std::size_t>(i)];
            panel(canvas, r);
            // Title and game on one line, the bar under them: five cards fit the page.
            const float w = ui::text(list, fonts.semibold, job_title(static_cast<JobKind>(i)),
                                     r.x + 32.0f, r.y + 46.0f, 24.0f, kInk);
            const float x = r.x + 32.0f + w + 22.0f;
            if (!job.active && !job.finished)
            {
                ui::text(list, fonts.regular, "Kein Auftrag", x, r.y + 46.0f, 22.0f, kMuted);
                if (i == static_cast<int>(JobKind::convert) && queue_.open > 0)
                    ui::text(list, fonts.regular, "Warteschlange: " + ps5cc::queue_summary(queue_),
                             r.x + r.w - 32.0f, r.y + 46.0f, 22.0f, kWarning, gfx::Align::right);
                continue;
            }
            // What Dump Forge said about the conversion (28.12.2026): how many sentences, at the
            // right end of the title line; □ shows them once the job has ended.
            float said_w = 0.0f;
            if (!job.hints.empty())
            {
                const std::string said = ps5cc::hints_count_text(job.hints.size());
                said_w = fonts.regular.font->measure(said, 22.0f) + 28.0f;
                ui::text(list, fonts.regular, said, r.x + r.w - 32.0f, r.y + 46.0f, 22.0f, kWarning,
                         gfx::Align::right);
            }
            // The phase is translated on its own: joined to a game name it would match no entry.
            const std::string detail =
                job.detail.empty() ? "" : "  " + std::string(gfx::filter_text(job.detail));
            ui::text(list, fonts.regular,
                     ui::fit_label(paint, job.name + detail, 22.0f, r.x + r.w - 32.0f - x - said_w),
                     x, r.y + 46.0f, 22.0f, kMuted);
            bars_[static_cast<std::size_t>(i)].draw(canvas);
            if (i == static_cast<int>(JobKind::convert) && !job.stages.empty())
                draw_stages(canvas, r, job);
        }

        ui::text(list, fonts.semibold, "Verlauf", kRightX, kTop + 36.0f, 26.0f, kInk);
        history_.draw(canvas);
    }

    // The steps of a conversion under its bar, each with the time it took: a dot (the check marks
    // are not in the font), the name and the time, "noch offen" for what has not begun, "hier
    // beendet" where it stopped.
    void draw_stages(ui::Canvas &canvas, const Rect &r, const ps5cc::Job &job) const
    {
        gfx::DrawList &list = canvas.list;
        const ui::Fonts &fonts = canvas.fonts;
        ui::Painter paint(list, fonts, theme_);
        const std::vector<ps5cc::StageText> steps = ps5cc::stage_texts(job);
        if (steps.empty())
            return;
        // Each cell is as wide as its text needs ("Komprimieren 31:10 · 51 %" more than "Vermessen
        // 0:42"); what is left over is shared out evenly, and when the texts are wider than the
        // card (a longer language) every cell shrinks alike and the times get "…".
        const float span = r.w - 64.0f;
        std::vector<float> need;
        float total = 0.0f;
        // five steps with their times (an image packed by Dump Forge, the DLC packages) did not fit
        // at 18 px and lost the times: a smaller size first, "…" only when that does not do either
        // (review 30.11.2026)
        float fs = 18.0f;
        for (int pass = 0; pass < 2; ++pass)
        {
            need.clear();
            total = 0.0f;
            for (const ps5cc::StageText &s : steps)
            {
                const float n = 18.0f + fonts.semibold.font->measure(s.label, fs) + 6.0f +
                                fonts.regular.font->measure(s.detail, fs) + 14.0f;
                need.push_back(n);
                total += n;
            }
            if (total <= span)
                break;
            fs = 15.0f;
        }
        const float spare = (span - total) / static_cast<float>(steps.size());
        const float scale = total > span ? span / total : 1.0f;
        float cursor = r.x + 32.0f;
        for (std::size_t k = 0; k < steps.size(); ++k)
        {
            const ps5cc::StageText &s = steps[k];
            const float cell = total > span ? need[k] * scale : need[k] + spare;
            const float x0 = cursor;
            cursor += cell;
            const Color tone = s.state == "done"      ? kGood
                               : s.state == "stopped" ? kCritical
                               : s.state == "now"     ? Color::rgb(0x6aa2ff)
                                                      : kMuted;
            list.rounded_rect({x0, r.y + 122.0f, 12.0f, 12.0f}, 6.0f, tone);
            const float w = ui::text(list, fonts.semibold, s.label, x0 + 18.0f, r.y + 134.0f, fs,
                                     s.state == "todo" ? kMuted : kInk);
            const float room = cell - 18.0f - w - 6.0f - 4.0f;
            if (room > 30.0f)
                ui::text(list, fonts.regular, ui::fit_label(paint, s.detail, fs, room),
                         x0 + 18.0f + w + 6.0f, r.y + 134.0f, fs, kMuted);
        }
    }

    // Dateien, System, Profil: their pages come later; until then the web interface has them.
    void draw_placeholder(ui::Canvas &canvas) const
    {
        gfx::DrawList &list = canvas.list;
        const ui::Fonts &fonts = canvas.fonts;
        const float in = context_.settings.reduced_motion
                             ? 1.0f
                             : tween::stagger(placeholder_age_, 0, 0.0f, 0.35f);
        const Rect card{kLeftX, kTop + 10.0f + 24.0f * (1.0f - in), 1824.0f - kLeftX,
                        kBottom - kTop - 10.0f};
        list.push_opacity(in);
        panel(canvas, card);
        const int area = nav_.current();
        const float cx = card.x + card.w * 0.5f;
        draw_area_icon(list, area, {cx - 60.0f, card.y + 150.0f, 120.0f, 120.0f},
                       Color::rgb(0x3880ff, 0.85f));
        const char *title = area == kAreaFiles    ? "Dateimanager"
                            : area == kAreaSystem ? "System"
                                                  : "Profil";
        const char *what =
            area == kAreaFiles
                ? "Ordner der Konsole und der Laufwerke ansehen, kopieren, verschieben und löschen."
            : area == kAreaSystem
                ? "Konsole, Speicherplatz, Netzwerk, Langzeitverlauf und Expertenansichten."
                : "Anzeigename, Profilbild und die Sicherung der Einstellungen.";
        ui::text(list, fonts.display, title, cx, card.y + 350.0f, 48.0f, kInk, gfx::Align::center);
        ui::text(list, fonts.regular, what, cx, card.y + 400.0f, 24.0f, kMuted, gfx::Align::center);
        ui::text(list, fonts.semibold,
                 "Kommt in einer der nächsten Fassungen – bis dahin in der Weboberfläche.", cx,
                 card.y + 480.0f, 26.0f, kInk, gfx::Align::center);
        const ui::Hint hints[] = {{ui::Button::cross, "Weboberfläche im Browser öffnen"}};
        ui::HintLayout layout;
        layout.size = 40.0f;
        layout.text_size = 24.0f;
        layout.cy = card.y + 560.0f;
        const float hw = ui::measure_hints(fonts, hints, 1, layout);
        ui::draw_hints(list, fonts, ui::GlyphStyle::dark(), hints, 1, cx - hw * 0.5f, false,
                       layout);
        ui::text(
            list, fonts.regular,
            "Oder jederzeit: Options → „Weboberfläche im Browser öffnen“, am Handy oder PC die "
            "Adresse der Konsole mit Port 8086.",
            cx, card.y + 640.0f, 20.0f, kMuted, gfx::Align::center);
        list.pop_opacity();
    }

    // The rail; expanded over the content while it has the focus, with a veil that sets the content
    // back.
    void draw_nav(ui::Canvas &canvas) const
    {
        if (nav_veil_.value > 0.01f)
            canvas.list.rounded_rect({kMargin + kRailW, kTabY - 10.0f, 1824.0f - kMargin - kRailW,
                                      kBottom - kTabY + 10.0f},
                                     0.0f, kNavy.with_alpha(0.72f * nav_veil_.value));
        nav_.draw(canvas);
    }

    void draw_footer(ui::Canvas &canvas) const
    {
        gfx::DrawList &list = canvas.list;
        const ui::GlyphStyle glyphs = ui::GlyphStyle::dark();
        ui::Hint hints[6];
        int count = 0;
        if (nav_focus_)
        {
            hints[count++] = {ui::Button::dpad, "Seite wählen"};
            hints[count++] = {ui::Button::cross, "Öffnen"};
            hints[count++] = {ui::Button::circle, "Zurück"};
        }
        else
        {
            hints[count++] = {ui::Button::l1, "Seiten", ui::Button::r1};
            if (own_subtabs() != nullptr)
                hints[count++] = {ui::Button::l2, "Ansicht", ui::Button::r2};
            switch (view())
            {
            case kCooling:
                hints[count++] = {ui::Button::dpad, "Zieltemperatur"};
                hints[count++] = {ui::Button::cross, "Sofort übernehmen"};
                break;
            case kGames:
                hints[count++] = {ui::Button::cross, "Starten"};
                hints[count++] = {ui::Button::triangle, "Details"};
                hints[count++] = {ui::Button::square, "Aktionen"};
                break;
            case kJobs:
                hints[count++] = {ui::Button::dpad, "Auswählen"};
                hints[count++] = {ui::Button::square, jobs_square_label()};
                if (!data_.history.empty())
                    hints[count++] = {ui::Button::cross, "Verlauf leeren"};
                if (job_focus_ == static_cast<int>(JobKind::convert))
                    hints[count++] = {ui::Button::triangle, "Warteschlange"};
                break;
            case kPlaceholder:
                hints[count++] = {ui::Button::cross, "Weboberfläche"};
                break;
            default:
                if (const ps5cc::Page *page = current_page())
                    count += page->hints(hints + count);
                break;
            }
            if (count < 6)
                hints[count++] = {ui::Button::touchpad, "Seitenleiste"};
        }
        list.line(kMargin, 966.0f, 1824.0f, 966.0f, 1.0f, Color::rgb(0x3880ff, 0.18f));
        ui::draw_hints(list, canvas.fonts, glyphs, hints, count, kMargin, false);
        const ui::Hint menu[] = {{ui::Button::options, "Menü"}};
        ui::draw_hints(list, canvas.fonts, glyphs, menu, 1, 1824.0f, true);
    }

    app::Context &context_;
    ui::Theme theme_;
    ps5cc::i18n::Translator translator_;
    std::shared_ptr<const std::vector<ps5cc::i18n::Entry>> dictionary_;
    ps5cc::Snapshot data_;
    std::string queue_json_; // the queue of conversions as last parsed
    ps5cc::ConvertQueue queue_;
    std::string orig_status_json_; // what became of the originals, as last parsed
    ps5cc::OrigStatus orig_status_;
    std::uint64_t seen_ = 0;
    std::string told_tile_; // the tile/app pair the "copy the tile again" toast was shown for
    Link shown_link_ = Link::online;
    float age_ = 0.0f;
    float clock_ = 0.0f;

    ui::SideNav nav_;
    bool nav_focus_ = false;
    tween::Spring nav_veil_;
    ui::TabBar cooling_tabs_;
    ui::TabBar games_tabs_;
    std::vector<View> game_views_; // what each of Spiele's sub-tabs shows
    bool disc_tab_ = false;
    float placeholder_age_ = 0.0f;
    ui::ProgressRing gauge_;
    bool gauge_started_ = false;
    ui::LineChart chart_;
    bool chart_started_ = false;
    float chart_clock_ = 0.0f;
    std::deque<float> temp_points_;
    std::deque<float> fan_points_;
    // mutable: their places are laid out where they are drawn (they wrap by the measured width of
    // their text, which only the painter knows); nothing else of them changes there
    mutable std::array<ui::Chip, 4> chips_;

    int target_ = 75;
    int pending_target_ = 0;
    int applied_target_ = 0;
    float apply_in_ = 0.0f;
    ui::Pulse target_bump_;
    ui::Pulse target_refusal_;

    ui::ListView games_;
    ui::DetailList game_info_;
    ui::DetailList details_;
    std::string details_key_; // what details_ shows, to skip refilling it unchanged
    ui::Sheet sheet_;
    std::string shown_games_ = "\x01";      // games_key() of what the rows show
    std::vector<std::string> row_game_ids_; // the title id behind each row of games_, for the focus

    std::array<ui::ProgressBar, static_cast<std::size_t>(JobKind::count)> bars_;
    ui::ListView history_;
    ps5cc::DeleteAsk history_ask_; // asked before the history of the jobs is emptied
    int job_focus_ = 0;
    ui::SpringRect job_focus_amount_;

    std::array<std::unique_ptr<ps5cc::Page>, kPageCount> pages_;
    ui::Menu menu_;
    ui::Menu language_menu_;    // Options → Sprache / Language
    std::string switch_target_; // game to start once running_id_ has closed
    float switch_wait_ = 0.0f;  // seconds left to wait for that
    float switch_total_ = 0.0f; // seconds left of the whole switch (it outlasts the start request)
    float switch_retry_in_ = 0.0f; // the start is not asked again before this has run out
    std::string running_id_;
    float leave_in_ = 0.0f; // seconds until the app ends itself for a booked launch
    ui::Dialog link_dialog_;
    ui::ToastStack toasts_;
    ui::Banner oh_banner_;    // the over-temperature countdown
    ui::Dialog upd_dialog_;   // "Neue Version": Aktualisieren / Später
    ui::Dialog hints_dialog_; // what Dump Forge said about a conversion (□ on its ended job)
    ui::Banner upd_banner_;   // the update's progress
    std::string upd_asked_;   // the version the window was shown for on its own
    bool upd_want_ = false;   // "Jetzt suchen" found one: the window waits for the copies' search
    float upd_wait_ = 0.0f;   // seconds the window has waited for the search of the copies
    // what the update window asks: the update, or the older copies after it
    enum class UpdAsk : std::uint8_t
    {
        update,
        copies,
    };
    UpdAsk upd_kind_ = UpdAsk::update;
    std::vector<std::vector<std::string>> upd_rows_; // the copies behind each box of the window
    std::string copies_asked_; // the version and copies asked about on their own
    std::string copies_state_; // the replacing's last state seen
    double copies_seq_ = 0.0;
    std::string upd_state_; // the update's last state seen
    std::uint64_t upd_round_ = 0;
    ui::LoadingScreen loader_;
    ps5cc::GameTools tools_;
    ps5cc::GameExtras extras_;
};

} // namespace

std::unique_ptr<app::Concept> make_ps5cc(app::Context &context)
{
    return std::make_unique<Ps5cc>(context);
}

} // namespace hui::concepts
