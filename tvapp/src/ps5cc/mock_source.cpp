// ps5cc - Invented data for the PC preview and the unit tests, and the source registry.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/save_file.hpp"
#include "ps5cc/covers.hpp"
#include "ps5cc/data.hpp"
#include "ps5cc/file_picture.hpp"
#include "ps5cc/files_edit.hpp"
#include "ps5cc/files_net.hpp"
#include "ps5cc/files_search.hpp"
#include "ps5cc/i18n.hpp"
#include "ps5cc/plans.hpp"
#include "ps5cc/save_auto.hpp"
#include "third_party/cjson/cJSON.h"

#include <algorithm>
#include <map>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <memory>
#include <string>
#include <deque>
#include <vector>

namespace hui::ps5cc
{

namespace
{

constexpr const char *kSmbReadOnly = "Von einer Netzwerkfreigabe wird nur gelesen.";
constexpr const char *kFtpReadOnly = "Vom Server wird nur gelesen.";

// the reason the second NTFS stick of the pictures can only be read (as ntfsvol.c words it)
// The common case for a USB stick (the one about hibernation exists only on a disk Windows starts
// from).
constexpr const char *kNtfsNotRemoved = "Das Laufwerk wurde nicht sauber getrennt (am PC ohne "
                                        "„Sicher entfernen“ oder an der PS5 mitten im "
                                        "Schreiben abgezogen). Damit die PS5 darauf schreiben "
                                        "kann: an einem Windows-PC prüfen lassen, „Sicher "
                                        "entfernen“ wählen und wieder an die PS5 stecken.";

// A diagonal two-colour gradient with a soft light, different for every seed. No artwork of any
// real game.
std::vector<std::uint8_t> invented_cover(std::size_t seed)
{
    static constexpr std::uint8_t kPalette[][3] = {
        {0x2b, 0x3a, 0x8c}, {0xc0, 0x4b, 0xd6}, {0x0c, 0x8f, 0x7a}, {0xf0, 0x99, 0x3b},
        {0x3a, 0x5b, 0xd9}, {0xd8, 0x5a, 0x30}, {0x53, 0x4a, 0xb7}, {0x1d, 0x9e, 0x75}};
    const std::uint8_t *a = kPalette[seed % 8];
    const std::uint8_t *b = kPalette[(seed * 3 + 5) % 8];
    const float lx = 0.25f + 0.5f * static_cast<float>((seed * 37) % 100) / 100.0f;
    std::vector<std::uint8_t> out(static_cast<std::size_t>(kCoverSize) * kCoverSize * 4u);
    for (int y = 0; y < kCoverSize; ++y)
    {
        for (int x = 0; x < kCoverSize; ++x)
        {
            const float u = static_cast<float>(x) / kCoverSize;
            const float v = static_cast<float>(y) / kCoverSize;
            const float t = std::clamp((u + v) * 0.5f, 0.0f, 1.0f);
            const float dx = u - lx;
            const float dy = v - 0.3f;
            const float light = std::max(0.0f, 1.0f - std::sqrt(dx * dx + dy * dy) * 2.2f) * 0.45f;
            std::uint8_t *p = out.data() + (static_cast<std::size_t>(y) * kCoverSize + x) * 4u;
            for (int c = 0; c < 3; ++c)
            {
                const float base =
                    static_cast<float>(a[c]) * (1.0f - t) + static_cast<float>(b[c]) * t;
                p[c] = static_cast<std::uint8_t>(std::min(255.0f, base + light * 255.0f));
            }
            p[3] = 255;
        }
    }
    return out;
}

struct MockGame
{
    const char *id;
    const char *name;
    const char *platform;
    const char *version;
    const char *format;
    double gigabytes;
    double hours;
};

// The console's own list as it looked on 27.10.2026, with a few made-up ones
// to reach a realistic length.
// The PS4 folder that is marked as an update (the plan's "ps4_update"), and the reason the console
// app gives for it (fpkgprogress.h).
constexpr const char *kWholeGameId = "CUSA31007";
constexpr const char *kUpdateWhy =
    "Das ist ein PS4-Update. Ein PS4-Paket entsteht nur aus dem Spiel selbst. Liegt hier das ganze "
    "Spiel mit installiertem Update, schalte „Das ist das ganze Spiel“ ein.";

constexpr MockGame kGames[] = {
    {"PPSA02433", "Crash Bandicoot 4: It's About Time", "PS5", "01.000.002", "exfat", 47.8, 2.9},
    {"PPSA06240", "Neon Courier", "PS5", "01.000.010", "folder", 0.06, 0.03},
    {"PPSA01325", "ASTRO BOT", "PS5", "01.008.000", "ffpkg", 31.2, 14.5},
    {"PPSA01862", "Maneater", "PS5", "01.000.004", "ffpfs", 22.0, 6.1},
    {"CUSA44880", "Moorhuhn Remake", "PS4", "01.02", "fpkg", 1.4, 0.8},
    {"PPSA04311", "LEGO Batman: Legacy of the Dark Knight", "PS5", "01.000.000", "fpkg", 31.8, 0.5},
    {"PPSA05522", "Asterix & Obelix Heroes", "PS5", "01.000.001", "ffpkg", 6.4, 3.2},
    {"PPSA07788", "Double Dragon Revive", "PS5", "01.000.003", "exfat", 9.7, 1.1},
    {"PPSA09912", "Arcade Game Zone", "PS5", "01.000.000", "folder", 2.3, 0.4},
    {"CUSA05041", "Two Point Hospital", "PS4", "01.15", "folder", 12.6, 22.0},
    {"PPSA13001", "Arkanoid – Eternal Battle", "PS5", "01.000.002", "folder", 4.1, 0.2},
    {"PPSA11420", "Styx: Blades of Greed", "PS5", "01.000.001", "exfat", 28.9, 5.7},
    {"PPSA03860", "Lantern Pass", "PS5", "01.002.000", "ffpfsc", 18.5, 9.4},
    {"PPSA06620", "Harbor Lights", "PS5", "01.000.000", "folder", 7.9, 1.6},
    {"PPSA07001", "Sky Drifters", "PS5", "01.010.000", "ffpkg", 41.0, 33.8},
    {"CUSA12100", "Pixel Garden", "PS4", "01.00", "fpkg", 0.9, 4.4},
    {"PPSA08455", "Iron Tide", "PS5", "01.003.001", "exfat", 55.2, 12.0},
    {"PPSA09001", "Northwind Rally", "PS5", "01.000.004", "ffpfsc", 24.3, 7.2},
    {"PPSA09330", "Quiet Orbit", "PS5", "01.000.000", "folder", 3.3, 0.0},
    {"CUSA20220", "Brick Breakers HD", "PS4", "01.04", "ps4mount", 0.7, 1.9},
    {"PPSA06330", "Neon Harbor", "PS5", "01.002.000", "fpkgmount", 0.4, 0.0},
    {"PPSA10777", "Echo Valley", "PS5", "01.001.000", "ffpkg", 15.0, 2.2},
    {"PPSA12345", "Starlight Express Tour", "PS5", "01.000.000", "exfat", 11.1, 0.7},
    // A PS4 game that was dumped with its update installed: its param.sfo says "update", so the
    // plan greys the PS4 package out until the person says it is the whole game (kWholeGameId).
    {"CUSA31007", "Lighthouse Keeper", "PS4", "01.03", "folder", 5.2, 0.0},
    // The console app lists the app's own tiles too (they lie in /data/homebrew); the source drops
    // them, as http_source.cpp does.
    {"FAKE86921", "PS5 Cooling & System Center", "PS5", "01.000.010", "folder", 0.06, 0.0},
    {"FAKE86922", "PS5 Cooling & System Center (Browser)", "PS5", "01.00", "folder", 0.01, 0.0},
};

// A pattern of a QR code's shape as the app's SVG has it (one path of runs): three finder squares
// and invented modules. `escaped` puts \" for the quotes, as inside a JSON string.
std::string invented_qr(unsigned seed, bool escaped)
{
    const int n = 29;
    std::string path;
    for (int y = 0; y < n; ++y)
    {
        for (int x = 0; x < n; ++x)
        {
            const auto finder = [&](int fx, int fy)
            {
                const int dx = x - fx, dy = y - fy;
                if (dx < 0 || dy < 0 || dx > 6 || dy > 6)
                    return -1;
                return (dx == 0 || dy == 0 || dx == 6 || dy == 6 ||
                        (dx >= 2 && dx <= 4 && dy >= 2 && dy <= 4))
                           ? 1
                           : 0;
            };
            int on = finder(0, 0);
            if (on < 0)
                on = finder(n - 7, 0);
            if (on < 0)
                on = finder(0, n - 7);
            if (on < 0)
            {
                seed = seed * 1103515245u + 12345u;
                on = ((seed >> 16) & 3) == 0 || ((seed >> 18) & 1) == 0 ? 1 : 0;
            }
            if (on == 1)
                path += "M" + std::to_string(x + 4) + " " + std::to_string(y + 4) + "h1v1h-1z";
        }
    }
    const std::string q = escaped ? "\\\"" : "\"";
    return "<svg viewBox=" + q + "0 0 37 37" + q + "><path d=" + q + path + q + "/></svg>";
}

class MockSource final : public Source
{
  public:
    MockSource()
    {
        data_.link = Link::online;
        for (const MockGame &m : kGames)
        {
            if (is_own_tile(m.id))
                continue;
            Game g;
            g.id = m.id;
            g.name = m.name;
            g.platform = m.platform;
            g.version = m.version;
            g.format = m.format;
            const std::string format = m.format;
            const bool folder = format == "folder";
            const bool installed =
                format == "fpkg" || format == "ps4mount" || format == "fpkgmount";
            g.path = installed
                         ? std::string("/user/app/") + m.id
                         : std::string("/mnt/usb0/homebrew/") + m.id + (folder ? "" : "." + format);
            // The library's rules (library.c): copy a folder or an image file, convert a folder or
            // an uncompressed image, move and unpack through ShadowMountPlus.
            g.can_copy = !installed;
            g.can_convert = folder || format == "exfat" || format == "ffpkg" || format == "ffpfs";
            g.can_move = !installed;
            g.can_unpack = !installed && !folder;
            g.can_remount = !installed;
            // One game is mounted and does not run: the case that keeps every other launch from
            // starting ("Device busy"), so the preview shows its mark
            g.smp_mounted = !installed && std::string(m.id) == "PPSA06240";
            g.app_mounted = g.smp_mounted;
            // ASTRO BOT lies at ShadowMountPlus as an image and at Kraken Mount as a .pkg (the
            // case of 14.11.2026): both want its tile
            if (std::string(m.id) == "PPSA01325")
                g.conflict_with = "Kraken Mount";
            g.ampr_emu = std::string(m.id) == "PPSA01325";
            // games in AMPR packs, in an image or in a folder
            if (std::string(m.id) == "PPSA05522" || std::string(m.id) == "PPSA06620" ||
                std::string(m.id) == "PPSA01325")
                g.packing = "zstd";
            else if (std::string(m.id) == "PPSA02433" || std::string(m.id) == "PPSA09912")
                g.packing = "lz4";
            // the firmware a game asks for; one with a backport (the firmware it carries), a PS4
            // title
            const std::string mid = m.id;
            if (mid == "PPSA02433" || mid == "PPSA10777")
                g.system_ver = "12.00";
            else if (mid == "PPSA01325" || mid == "PPSA12345")
            {
                g.system_ver = "10.60";
                g.backport_fw = "4.00";
            }
            else if (mid == "PPSA01862")
                g.system_ver = "5.00";
            // newer than the console (12.00): one built with SDK 12.00, which starts (as
            // Marsupilami 2 at the Pro, 23.11.2026), one with SDK 13.00, which does not
            else if (mid == "PPSA06330")
            {
                g.system_ver = "13.60";
                g.run_sdk = "12.00";
            }
            else if (mid == "PPSA07788")
            {
                g.system_ver = "13.20";
                g.run_sdk = "13.00";
            }
            else if (mid == "CUSA44880" || mid == "CUSA05041" || mid == "CUSA20220")
                g.system_ver = "9.00";
            g.console_fw = "12.00";
            g.size_bytes = static_cast<std::uint64_t>(m.gigabytes * 1e9);
            g.played_s = static_cast<std::uint64_t>(m.hours * 3600.0);
            g.last_played = m.hours > 0.0 ? "2026-10-27T10:29:26Z" : "";
            // Two games installed from disc: one with its disc in the drive and running, one
            // without its disc.
            if (g.id == "PPSA03860")
            {
                g.disc = "in";
                g.dump_mounted = true;
            }
            if (g.id == "CUSA12100")
                g.disc = "out";
            data_.games.push_back(g);
        }
        data_.games_loaded = true;
        // Invented covers for every other game, so the preview shows covers next to initials.
        for (std::size_t i = 0; i < data_.games.size(); i += 2)
            covers().deliver(data_.games[i].id, invented_cover(i));
        data_.status.game_id = "PPSA02433";
        data_.status.game_name = "Crash Bandicoot 4: It's About Time";
        data_.status.game_state = "im Spiel";
        data_.status.game_foreground = false;
        data_.status.target_c = 75;
        // A move by ShadowMountPlus that crawls through the whole preview; the app's own kinds stay
        // free for the tools.
        Job &move = data_.jobs[static_cast<std::size_t>(JobKind::storage)];
        move.active = true;
        move.state = "transferring";
        move.name = "Maneater";
        move.detail = "Verschieben → /mnt/ext0/homebrew";
        move.total = 22.0e9;
        move.done = move.total * 0.42;
        // filled field by field: HistoryEntry has more members since 20.12.2026
        const auto hist = [](std::int64_t t, const char *kind, const char *title,
                             const char *detail, const char *result, const char *error,
                             std::uint64_t bytes)
        {
            HistoryEntry e;
            e.t = t;
            e.kind = kind;
            e.title = title;
            e.detail = detail;
            e.result = result;
            e.error = error;
            e.bytes = bytes;
            return e;
        };
        data_.history = {
            hist(1793098000, "convert", "Maneater", "ffpfs → /mnt/usb0/exfat", "done", "",
                 22000000000ull),
            hist(1793095000, "convert", "Lantern Pass", "zu fpkg · USB-Laufwerk", "done",
                 "DLC-Pakete: 1 von 2 gebaut.", 31000000000ull),
            hist(1793091000, "copy", "Double Dragon Revive", "→ USB-Laufwerk", "done", "",
                 9700000000ull),
            hist(1793080000, "image", "Lantern Pass", "Abbild geprüft", "done", "", 18500000000ull),
            hist(1793070000, "convert", "Iron Tide", "exFAT → ffpkg", "cancelled", "", 0),
            hist(1793060000, "copy", "Sky Drifters", "→ Interne SSD", "failed",
                 "Das Ziel ist voll.", 0),
        };
        // A queue of conversions with something in it: one finished, one that stopped because the
        // source changed, one waiting (the queue is stopped; the tour starts it).
        {
            QueueItem done;
            done.qid = 1;
            done.id = "PPSA03860";
            done.name = "Lantern Pass";
            done.op = "ffpfsc";
            done.mode = "homebrew";
            done.mount = "/mnt/usb0";
            done.target = "/mnt/usb0/homebrew/Lantern Pass [PPSA03860] v01.002.000.ffpfsc";
            done.state = "done";
            done.output_bytes = 12900000000ull;
            done.elapsed_s = 2460.0;
            QueueItem failed = done;
            failed.qid = 2;
            failed.id = "PPSA11420";
            failed.name = "Styx: Blades of Greed";
            failed.target = "/mnt/usb0/homebrew/Styx_ Blades of Greed.ffpfsc";
            failed.state = "failed";
            failed.output_bytes = 0;
            failed.elapsed_s = 0.0;
            failed.message =
                "Die Quelle hat sich während des Konvertierens geändert (Dateien sind "
                "gelöscht worden, oder Größe und Zeit stimmen nicht mehr). Das Ergebnis "
                "wurde nicht übernommen.";
            QueueItem waiting = done;
            waiting.qid = 3;
            waiting.id = "PPSA08455";
            waiting.name = "Iron Tide";
            waiting.target = "/mnt/usb0/homebrew/Iron Tide.ffpfsc";
            waiting.state = "waiting";
            waiting.output_bytes = 0;
            waiting.elapsed_s = 0.0;
            queue_ = {done, failed, waiting};
            queue_next_ = 4;
            sync_queue();
        }
        data_.config.valid = true;
        data_.config.mode = "automatic";
        data_.config.profile = "comfort";
        data_.config.safety_temp_c = 82;
        data_.config.night_enabled = true;
        data_.config.night_start_min = 23 * 60;
        data_.config.night_end_min = 7 * 60;
        data_.config.night_target_c = 80;
        data_.config.tz_offset_min = 60;
        data_.config.target_temp_c = 68;
        data_.config.warning_cpu_c = 85;
        data_.config.warning_follows_target = true;
        data_.config.fan_cap_pct = 100;
        data_.config.warning_countdown_s = 120;
        data_.config.overheat_shutdown = false;
        data_.config.overheat_fast_c = 95;
        data_.config.overheat_fast_s = 15;
        data_.config.overheat_slow_c = 85;
        data_.config.overheat_slow_min = 5;
        data_.config.lightbar_enabled = true;
        data_.config.bg_pause = true;
        data_.config.mic_status = true;
        data_.config.update_check = true;
        data_.config.fan_reapply_sec = 15;
        // the app's own update: up to date until "Jetzt suchen" finds a newer one (PC preview)
        {
            SelfUpdate &u = data_.selfupdate;
            u.valid = true;
            u.checked_at = 1765190000.0;
            u.fullscreen_tile = true;
            u.url = "https://github.com/strongt1me/ps5-cooling-system-center-pro/releases";
        }
        data_.config.telemetry_retention_days = 90;
        data_.config.lightbar_warn_c = 70;
        data_.config.lightbar_hot_c = 80;
        data_.game_rules = {{"PPSA01284", "ASTRO BOT", 72, "balanced"},
                            {"PPSA02433", "Crash Bandicoot 4: It's About Time", 66, "cool"}};
        data_.active_rule = "PPSA02433";
        data_.rules_loaded = true;
        // For a picture of the drive temperatures: PS5CC_DEMO_DRIVES=1 switches the drive probe on
        // (probe mask 29) and lists the drives of a console with a USB SSD, a stick and an M.2.
        // Read before the fill_* calls: fill_system() builds the drive list once.
        if (const char *demo = std::getenv("PS5CC_DEMO_DRIVES"))
            demo_drives_ = std::atoi(demo) != 0;
        fill_suggestions();
        fill_backdrops();
        fill_packages();
        fill_kraken();
        fill_handover();
        fill_emulators();
        fill_disc();
        fill_volumes();
        fill_phase4();
        fill_files();
        fill_payloads();
        fill_store();
        fill_logs();
        refresh_status();
        data_.console_language = 4; // German, as the owner's console
        data_.app_version = "2.17.9";
        data_.tile_version = "2.17.9";
        // the update's own idea of the running version: the one above (tools/release.sh sets it)
        data_.selfupdate.current = data_.selfupdate.latest = data_.app_version;
        load_language();
        // For a picture of the countdown banner: PS5CC_DEMO_OVERHEAT=1 counting, 2 the last
        // seconds, 3 shutting down.
        if (const char *demo = std::getenv("PS5CC_DEMO_OVERHEAT"))
            demo_overheat_ = std::clamp(std::atoi(demo), 0, 3);
        // For a picture of a copy that is still counting its files: PS5CC_DEMO_FSCOUNT=1
        if (const char *demo = std::getenv("PS5CC_DEMO_FSCOUNT"); demo && std::atoi(demo) == 1)
        {
            FsJob &j = data_.fs_job;
            j.active = true;
            j.state = "counting";
            j.kind = "copy";
            j.from = "/mnt/usb0";
            j.dest = "/mnt/ext1/Sicherung";
            j.items = 3;
            j.files_total = 128734;
            j.folders_total = 2412;
            j.bytes_total = static_cast<std::uint64_t>(21.4e9);
            j.current = "/mnt/usb0/daten";
        }
        // For a picture of the places while a Kraken Mount sent by hand mounts NTFS sticks itself
        // (19.12.2026): PS5CC_DEMO_NTFSKRAKEN=1 takes the NTFS places away and says why
        if (const char *demo = std::getenv("PS5CC_DEMO_NTFSKRAKEN"); demo && std::atoi(demo) == 1)
        {
            data_.fs_ntfs_kraken = true;
            data_.fs_places.erase(std::remove_if(data_.fs_places.begin(), data_.fs_places.end(),
                                                 [](const FsPlace &p) { return p.fs == "ntfs"; }),
                                  data_.fs_places.end());
        }
        // For pictures of what Dump Forge said about a conversion (28.12.2026):
        // PS5CC_DEMO_DFHINTS=1 has a package that was just built, with two hints, and gives the
        // queue's finished entry one
        if (const char *demo = std::getenv("PS5CC_DEMO_DFHINTS"); demo && std::atoi(demo) == 1)
        {
            Job &conv = data_.jobs[static_cast<std::size_t>(JobKind::convert)];
            conv = Job{};
            conv.finished = true;
            conv.state = "done";
            conv.id = "PPSA03860";
            conv.name = "Lantern Pass";
            conv.op = "fpkg";
            conv.detail = "→ /mnt/usb0/Kraken-Games/Lantern Pass [PPSA03860].pkg";
            conv.total = conv.done = 12900000000.0;
            conv.hints = {
                "Die PlayGo-Aufteilung des Spiels wurde nicht übernommen, das Paket bekommt "
                "eine neu erzeugte. Grund laut Dump Forge: playgo-hash-table.dat is damaged.",
                "sce_sys/pic2.png ist kein 8-Bit-RGBA-PNG, wie es die Konsole erwartet."};
            fill_stages(conv);
            if (!queue_.empty())
            {
                queue_[0].op = "fpkg";
                queue_[0].target = "/mnt/usb0/Kraken-Games/Lantern Pass [PPSA03860].pkg";
                queue_[0].hints = {conv.hints[0]};
                sync_queue();
            }
        }
    }

    // For pictures of another language: PS5CC_LANG=en and
    // PS5CC_LANG_FILES=web/lang/en.json:assets/lang/en.json (the browser's dictionary, then the
    // fullscreen app's own), as the console app and /app0 would give them.
    void load_language()
    {
        const char *lang = std::getenv("PS5CC_LANG");
        const char *files = std::getenv("PS5CC_LANG_FILES");
        if (lang == nullptr || files == nullptr || std::string(lang) == "de")
            return;
        auto entries = std::make_shared<std::vector<i18n::Entry>>();
        std::string list = files;
        for (std::size_t from = 0; from <= list.size();)
        {
            const std::size_t colon = list.find(':', from);
            const std::string path =
                list.substr(from, colon == std::string::npos ? std::string::npos : colon - from);
            std::string text;
            if (!path.empty() && save::read_file(path, &text, 8u << 20))
                i18n::parse_dictionary(text, entries.get());
            if (colon == std::string::npos)
                break;
            from = colon + 1;
        }
        data_.config.tv_language = lang;
        data_.language = lang;
        data_.dictionary = std::move(entries);
    }

    bool fetch(Snapshot &out, std::uint64_t &seen) override
    {
        if (seen == data_.serial)
            return false;
        out = data_;
        seen = data_.serial;
        return true;
    }

    bool poll_notice(Notice &out) override
    {
        if (notices_.empty())
            return false;
        out = notices_.front();
        notices_.pop_front();
        return true;
    }

    void tick(float dt) override
    {
        clock_ += dt;
        second_ += dt;
        tick_packages(dt);
        tick_selfupdate(dt);
        tick_handover(dt);
        tick_saves(dt);
        if (pending_target_ > 0 && clock_ >= target_at_)
        {
            data_.status.target_c = pending_target_;
            char text[64];
            std::snprintf(text, sizeof(text), "Zieltemperatur %d °C übernommen", pending_target_);
            notice(Notice::Kind::success, text);
            pending_target_ = 0;
            changed();
        }
        if (largest_at_ > 0.0f && clock_ >= largest_at_)
        {
            largest_at_ = 0.0f;
            finish_largest();
        }
        if (data_.usb_eject.running && clock_ >= eject_at_)
        {
            UsbEject &e = data_.usb_eject;
            e.running = false;
            e.state = "done";
            e.message = "usb0 ist ausgeworfen und kann abgezogen werden. Manche Laufwerke meldet "
                        "die Konsole nach einigen Sekunden von selbst wieder an, andere erst nach "
                        "erneutem Einstecken.";
            data_.volumes.erase(std::remove_if(data_.volumes.begin(), data_.volumes.end(),
                                               [&](const Volume &v) { return v.path == e.mount; }),
                                data_.volumes.end());
            data_.fs_places.erase(std::remove_if(data_.fs_places.begin(), data_.fs_places.end(),
                                                 [&](const FsPlace &p)
                                                 { return p.path == e.mount; }),
                                  data_.fs_places.end());
            changed();
        }
        if (!closing_.empty() && clock_ >= close_at_)
        {
            notice(Notice::Kind::success, "„" + data_.status.game_name + "“ wurde beendet.");
            data_.status.game_id.clear();
            data_.status.game_name.clear();
            data_.status.game_state = "kein Spiel";
            closing_.clear();
            changed();
        }
        if (check_at_ > 0.0f && clock_ >= check_at_)
        {
            check_at_ = 0.0f;
            data_.convert_check.ticket = check_ticket_;
            data_.convert_check.ok = true;
            data_.convert_check.error.clear();
            data_.convert_check.json = make_check(check_body_);
            changed();
        }
        if (plan_at_ > 0.0f && clock_ >= plan_at_)
        {
            plan_at_ = 0.0f;
            data_.plan = make_plan(plan_tool_, plan_id_);
            data_.plan.ticket = plan_ticket_;
            changed();
        }
        // "Original danach": the plan for the original and the check of a folder
        if (orig_plan_at_ > 0.0f && clock_ >= orig_plan_at_)
        {
            orig_plan_at_ = 0.0f;
            data_.orig_plan = make_orig_plan(orig_plan_id_);
            data_.orig_plan.ticket = orig_plan_ticket_;
            changed();
        }
        if (orig_check_at_ > 0.0f && clock_ >= orig_check_at_)
        {
            orig_check_at_ = 0.0f;
            data_.orig_check = make_orig_check(orig_check_id_, orig_check_dest_);
            data_.orig_check.ticket = orig_check_ticket_;
            changed();
        }
        tick_orig();
        if (second_ >= 1.0f)
        {
            second_ = 0.0f;
            for (std::size_t i = 0; i < data_.jobs.size(); ++i)
            {
                Job &job = data_.jobs[i];
                if (!job.active || job.total <= 0.0)
                    continue;
                // The move of the opening screen crawls; the jobs started from the tools finish
                // within the preview.
                const bool crawl =
                    i == static_cast<std::size_t>(JobKind::storage) && job.name == "Maneater";
                job.done = std::fmin(job.total, job.done + job.total * (crawl ? 0.002 : 0.04));
                // an image that packs the game measures it first (Dump Forge's stage "measure"),
                // and the app gives that pass a figure of its own
                if (!job.pack.empty() && job.active)
                {
                    job.state = job.done < job.total * 0.10 ? "scanning" : "writing";
                    job.measure_total = job.state == "scanning" ? job.total * 0.10 : 0.0;
                    job.measure_done = job.state == "scanning" ? job.done : 0.0;
                }
                if (job.done >= job.total)
                {
                    job.active = false;
                    job.finished = true;
                    job.state = "done";
                    orig_job_done(i == static_cast<std::size_t>(JobKind::copy)      ? "copy"
                                  : i == static_cast<std::size_t>(JobKind::convert) ? "convert"
                                  : i == static_cast<std::size_t>(JobKind::storage) ? "unpack"
                                                                                    : "",
                                  job.id);
                    notice(Notice::Kind::success, "„" + job.name + "“ fertig");
                    for (QueueItem &q : queue_)
                    {
                        if (q.state == "running" && q.qid == job.queue_id)
                        {
                            q.state = "done";
                            q.elapsed_s = 2460.0;
                            q.output_bytes = 21700000000ull;
                            q.hints = job.hints; // the entry keeps what Dump Forge said
                        }
                    }
                    sync_queue();
                }
                if (i == static_cast<std::size_t>(JobKind::convert))
                    fill_stages(job);
            }
            // The queue starts its next entry when no conversion runs.
            Job &conv = data_.jobs[static_cast<std::size_t>(JobKind::convert)];
            if (queue_run_ && !conv.active)
            {
                for (QueueItem &q : queue_)
                {
                    if (q.state != "waiting")
                        continue;
                    q.state = "running";
                    const Game *g = find(q.id);
                    conv = Job{};
                    conv.active = true;
                    conv.state = q.pack.empty() ? "writing" : "scanning";
                    conv.id = q.id;
                    conv.name = q.name;
                    conv.op = q.op;
                    conv.pack = q.pack;
                    conv.pack_level = q.pack_level;
                    conv.queue_id = q.qid;
                    conv.detail = "→ " + q.target;
                    conv.total = g != nullptr ? static_cast<double>(g->size_bytes) : 1e9;
                    conv.done = conv.total * (q.pack.empty() ? 0.07 : 0.02);
                    if (!q.pack.empty())
                    {
                        conv.measure_total = conv.total * 0.10;
                        conv.measure_done = conv.done;
                    }
                    fill_stages(conv);
                    sync_queue();
                    break;
                }
            }
            refresh_status();
            step_selftest();
            step_store();
            add_klog_lines(2);
            changed();
        }
    }

    void watch(Watch page) override
    {
        (void)page;
    }

    void save_config(const std::string &patch) override
    {
        // the language choice is kept, as the app does (the preview has no other dictionary to
        // switch to)
        if (cJSON *root = cJSON_Parse(patch.c_str()))
        {
            const cJSON *lang = cJSON_GetObjectItemCaseSensitive(root, "tv_language");
            if (cJSON_IsString(lang) && lang->valuestring != nullptr)
            {
                data_.config.tv_language = lang->valuestring;
                changed();
            }
            {
                // the protection's own settings, kept as the app keeps them (switched off from the
                // factory)
                const auto take = [&](const char *key, int *to)
                {
                    const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, key);
                    if (cJSON_IsNumber(item))
                        *to = static_cast<int>(item->valuedouble);
                };
                int on = data_.config.overheat_shutdown ? 1 : 0;
                take("overheat_shutdown", &on);
                data_.config.overheat_shutdown = on != 0;
                take("overheat_fast_c", &data_.config.overheat_fast_c);
                take("overheat_fast_s", &data_.config.overheat_fast_s);
                take("overheat_slow_c", &data_.config.overheat_slow_c);
                take("overheat_slow_min", &data_.config.overheat_slow_min);
                changed();
            }
            // the switches on System → Konsole (App-Aktualisierung, Weitere Einstellungen): kept
            // in the configuration and in what the System area reads, as the app keeps them
            const auto flag = [&](const char *key, bool *to)
            {
                const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, key);
                if (!cJSON_IsNumber(item))
                    return;
                *to = item->valuedouble != 0.0;
                sync_system_config();
                changed();
            };
            flag("update_check", &data_.config.update_check);
            flag("ps_button_status", &data_.config.mic_status);
            flag("bg_pause", &data_.config.bg_pause);
            flag("web_fullscreen", &data_.config.web_fullscreen);
            const cJSON *serial = cJSON_GetObjectItemCaseSensitive(root, "serial_full");
            if (cJSON_IsNumber(serial))
            {
                serial_full_ = serial->valuedouble != 0.0;
                show_serial();
                changed();
            }
            const cJSON *smp = cJSON_GetObjectItemCaseSensitive(root, "smp_version");
            if (cJSON_IsString(smp) && smp->valuestring != nullptr)
            {
                data_.config.smp_version = smp->valuestring;
                sync_system_config();
                changed();
            }
            cJSON_Delete(root);
        }
        notice(Notice::Kind::success, "Gespeichert");
    }

    void save_game_rule(const GameRule &rule) override
    {
        // as the app: a kept profile turns the game's suggestion into its effect, measured from now
        // on
        for (CoolSuggestion &s : data_.suggestions)
        {
            if (s.id != rule.title_id)
                continue;
            s.state = "measuring";
            s.has_rule = true;
            s.rule_profile = rule.profile;
            s.rule_target_c = rule.target_c;
            s.before = s.now;
            s.after = CoolStats{};
        }
        for (GameRule &r : data_.game_rules)
        {
            if (r.title_id == rule.title_id)
            {
                r = rule;
                notice(Notice::Kind::success, "Spielprofil gespeichert", rule.title_name);
                changed();
                return;
            }
        }
        data_.game_rules.push_back(rule);
        notice(Notice::Kind::success, "Spielprofil gespeichert", rule.title_name);
        changed();
    }

    void hide_suggestion(const std::string &title_id) override
    {
        for (CoolSuggestion &s : data_.suggestions)
        {
            if (s.id == title_id)
                s.hidden = true;
        }
        notice(Notice::Kind::success, "Vorschlag ausgeblendet");
        changed();
    }

    void remove_game_rule(const std::string &title_id) override
    {
        std::erase_if(data_.game_rules, [&](const GameRule &r) { return r.title_id == title_id; });
        if (data_.active_rule == title_id)
            data_.active_rule.clear();
        notice(Notice::Kind::success, "Spielprofil entfernt");
        changed();
    }

    void selftest(bool start) override
    {
        SelfTest &t = data_.selftest;
        if (!start)
        {
            if (t.state == "running")
            {
                t.state = "finished";
                t.verdict = "aborted";
                t.why = "Abgebrochen.";
                changed();
            }
            return;
        }
        t = SelfTest{};
        t.state = "running";
        t.limit_s = 30;
        t.threshold_c = 45;
        t.hottest_c = 52;
        t.baseline_pct = 20;
        t.samples = {20};
        changed();
    }

    void power(const std::string &action) override
    {
        notice(Notice::Kind::info, "Befehl angenommen",
               "Vorschau am PC: „" + action + "“ wird nicht ausgeführt.");
    }

    void start_payload(const PayloadFile &file) override
    {
        notice(Notice::Kind::success, "„" + file.name + "“ gestartet",
               "An den ELF-Loader gesendet.");
    }

    void copy_payload_file(const PayloadFile &file, bool replace) override
    {
        for (PayloadFile &f : data_.payload_files)
        {
            if (f.source == "internal" && f.name == file.name)
            {
                if (!replace)
                {
                    notice(Notice::Kind::error, "Kopieren nicht möglich",
                           "Im internen Speicher liegt schon eine Datei mit diesem Namen.");
                    return;
                }
                f.size = file.size;
                f.mtime = file.mtime;
                notice(Notice::Kind::success, "„" + file.name + "“ ersetzt");
                changed();
                return;
            }
        }
        PayloadFile copy = file;
        copy.source = "internal";
        copy.mount.clear();
        copy.where = "Intern";
        data_.payload_files.insert(data_.payload_files.begin(), copy);
        notice(Notice::Kind::success, "„" + file.name + "“ kopiert");
        changed();
    }

    void delete_payload_file(const PayloadFile &file) override
    {
        std::erase_if(data_.payload_files, [&](const PayloadFile &f)
                      { return f.source == "internal" && f.name == file.name; });
        notice(Notice::Kind::success, "„" + file.name + "“ gelöscht");
        changed();
    }

    void save_payload_profiles(const std::vector<PayloadProfile> &profiles,
                               const std::string &startup) override
    {
        data_.payload_profiles = profiles;
        data_.profile_startup = startup;
        notice(Notice::Kind::success, "Profile gespeichert");
        changed();
    }

    void run_payload_profile(const std::string &id) override
    {
        for (const PayloadProfile &p : data_.payload_profiles)
        {
            if (p.id != id)
                continue;
            ProfileRun &r = data_.profile_run;
            r = ProfileRun{};
            r.running = true;
            r.id = p.id;
            r.name = p.name;
            r.total = static_cast<int>(p.items.size());
            r.step = 1;
            if (!p.items.empty())
                r.results.push_back({p.items.front(), true, "gesendet"});
            notice(Notice::Kind::success, "Profil gestartet");
            changed();
            return;
        }
    }

    void stop_payload_profile() override
    {
        data_.profile_run.running = false;
        notice(Notice::Kind::info, "Profil wird angehalten");
        changed();
    }

    void kill_payload(int pid) override
    {
        for (std::size_t i = 0; i < data_.running.size(); ++i)
        {
            if (data_.running[i].pid != pid)
                continue;
            notice(Notice::Kind::info, "Payload beendet");
            data_.running.erase(data_.running.begin() + static_cast<std::ptrdiff_t>(i));
            changed();
            return;
        }
    }

    void store_action(const std::string &action, const std::string &id) override
    {
        if (action == "refresh")
        {
            notice(Notice::Kind::info, "Liste wird neu geladen");
            return;
        }
        const StoreItem *item = nullptr;
        for (const StoreItem &s : data_.store)
        {
            if (s.id == id)
                item = &s;
        }
        if (item == nullptr)
            return;
        if (action == "start")
        {
            notice(Notice::Kind::success, "„" + item->name + "“ gestartet");
            return;
        }
        if (action == "delete")
        {
            // as paystore.c: the file and its entry in the store's index go
            for (StoreItem &s : data_.store)
            {
                if (s.id == id)
                {
                    notice(Notice::Kind::success, "„" + s.installed_file + "“ gelöscht");
                    s.installed_file.clear();
                    s.installed_version.clear();
                    s.update = false;
                }
            }
            changed();
            return;
        }
        if (action == "install")
        {
            data_.store_job.state = "running";
            data_.store_job.id = item->id;
            data_.store_job.name = item->name;
            data_.store_job.total = 4.2e6;
            data_.store_job.done = 0.0;
            changed();
        }
    }

    std::uint64_t request_plan(Tool tool, const std::string &id) override
    {
        plan_ticket_ += 1;
        plan_tool_ = tool;
        plan_id_ = id;
        // As long as a small game takes to measure on the console, so the "wird vermessen" state
        // shows too.
        plan_at_ = clock_ + 0.6f;
        return plan_ticket_;
    }

    // ---- "Original danach" (18.11.2026): the plan for the original, the check of a folder ----
    std::uint64_t orig_plan(const std::string &id) override
    {
        orig_plan_ticket_ += 1;
        orig_plan_id_ = id;
        orig_plan_at_ = clock_ + 0.3f;
        return orig_plan_ticket_;
    }

    std::uint64_t orig_check(const std::string &id, const std::string &dest) override
    {
        orig_check_ticket_ += 1;
        orig_check_id_ = id;
        orig_check_dest_ = dest;
        orig_check_at_ = clock_ + 0.15f;
        return orig_check_ticket_;
    }

    // ---- the check before a conversion and the queue (13.11.2026) ----
    std::uint64_t convert_check(const std::string &body) override
    {
        check_ticket_ += 1;
        check_body_ = body;
        check_at_ = clock_ + 0.15f;
        return check_ticket_;
    }

    void convert_queue(const std::string &body) override
    {
        if (body.empty())
        {
            sync_queue();
            return;
        }
        cJSON *root = cJSON_Parse(body.c_str());
        const auto text = [&](const char *key) -> std::string
        {
            const cJSON *i = cJSON_GetObjectItemCaseSensitive(root, key);
            return cJSON_IsString(i) && i->valuestring != nullptr ? i->valuestring : "";
        };
        const std::string action = text("action");
        const cJSON *q = cJSON_GetObjectItemCaseSensitive(root, "qid");
        const int qid = cJSON_IsNumber(q) ? static_cast<int>(q->valuedouble) : 0;
        if (action == "add")
        {
            const Game *g = find(text("id"));
            QueueItem item;
            item.qid = queue_next_++;
            item.id = text("id");
            item.name = g != nullptr ? g->name : item.id;
            item.op = text("op");
            item.mode = text("mode");
            item.mount = text("target");
            item.state = "waiting";
            item.pack = text("pack");
            {
                const cJSON *pl = cJSON_GetObjectItemCaseSensitive(root, "pack_level");
                item.pack_level = cJSON_IsNumber(pl) ? static_cast<int>(pl->valuedouble) : 0;
            }
            std::string stem, err;
            expand_name(text("name"), g, stem, err);
            const bool fpkg_item = is_fpkg_op(item.op);
            item.target = item.mount +
                          (item.mode == "backup"                ? "/PS5-Sicherung/Spiele/"
                           : item.mode == "kraken" || fpkg_item ? "/Kraken-Games/"
                                                                : "/homebrew/") +
                          stem + "." + (fpkg_item ? std::string("pkg") : item.op);
            queue_.push_back(item);
            queue_run_ = true;
            orig_add("convert", g, text("orig_after"), text("orig_dest"));
        }
        else if (action == "start")
            queue_run_ = true;
        else if (action == "stop")
            queue_run_ = false;
        else if (action == "clear")
        {
            queue_.erase(std::remove_if(queue_.begin(), queue_.end(), [](const QueueItem &i)
                                        { return i.state != "waiting" && i.state != "running"; }),
                         queue_.end());
        }
        else if (action == "remove" || action == "retry")
        {
            for (std::size_t i = 0; i < queue_.size(); ++i)
            {
                if (queue_[i].qid != qid || queue_[i].state == "running")
                    continue;
                if (action == "remove")
                    queue_.erase(queue_.begin() + static_cast<std::ptrdiff_t>(i));
                else
                {
                    queue_[i].state = "waiting";
                    queue_[i].message.clear();
                    queue_run_ = true;
                }
                break;
            }
        }
        cJSON_Delete(root);
        sync_queue();
    }

    // The name of a result from the template, as the console app's cvname.c does it.
    static bool expand_name(const std::string &tpl, const Game *g, std::string &out,
                            std::string &err)
    {
        const std::string title = g != nullptr ? g->name : "Spiel";
        const std::string id = g != nullptr ? g->id : "";
        const std::string version = g != nullptr ? g->version : "";
        const std::string source = g != nullptr ? g->id : "";
        std::string t = tpl.empty() ? "{quelle}" : tpl;
        out.clear();
        for (std::size_t i = 0; i < t.size(); ++i)
        {
            if (t[i] == '{')
            {
                const std::size_t end = t.find('}', i);
                if (end == std::string::npos)
                {
                    err = "In der Vorlage fehlt ein „}“.";
                    return false;
                }
                const std::string key = t.substr(i + 1, end - i - 1);
                if (key == "titel" || key == "title")
                    out += title;
                else if (key == "id")
                    out += id;
                else if (key == "version")
                    out += version;
                else if (key == "quelle" || key == "source")
                    out += source;
                else
                {
                    err = "Die Vorlage kennt „{" + key +
                          "}“ nicht. Es gibt {titel}, {id}, {version} und {quelle}.";
                    return false;
                }
                i = end;
            }
            else
            {
                const char c = t[i];
                out += (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' ||
                        c == '<' || c == '>' || c == '|')
                           ? '_'
                           : c;
            }
        }
        while (!out.empty() && (out.back() == ' ' || out.back() == '.'))
            out.pop_back();
        if (out.empty())
        {
            err = "Der Name ist leer.";
            return false;
        }
        return true;
    }

    // The console app's check (gameconvert.c: ps5tm_gameconvert_check), reduced to what the preview
    // can say.
    std::string make_check(const std::string &body) const
    {
        cJSON *req = cJSON_Parse(body.c_str());
        const auto text = [&](const char *key) -> std::string
        {
            const cJSON *i = cJSON_GetObjectItemCaseSensitive(req, key);
            return cJSON_IsString(i) && i->valuestring != nullptr ? i->valuestring : "";
        };
        const Game *g = find(text("id"));
        const std::string op = text("op"), mount = text("target"), mode = text("mode");
        // packing the game on its way into an exFAT or ffpkg image (the request says "lz4" or
        // "zstd")
        const std::string pack = text("pack");
        const bool packing = !pack.empty();
        const double size = g != nullptr ? static_cast<double>(g->size_bytes) : 0.0;
        const double raw = size * 1.02;
        const bool folder = g != nullptr && g->format == "folder";
        cJSON *root = cJSON_CreateObject();
        cJSON *rows = cJSON_AddArrayToObject(root, "checks");
        bool errors = false;
        const auto add = [&](const char *id, const char *level, const std::string &t,
                             const std::string &hint = {})
        {
            cJSON *o = cJSON_CreateObject();
            cJSON_AddStringToObject(o, "id", id);
            cJSON_AddStringToObject(o, "level", level);
            cJSON_AddStringToObject(o, "text", t.c_str());
            if (!hint.empty())
                cJSON_AddStringToObject(o, "hint", hint.c_str());
            cJSON_AddItemToArray(rows, o);
            if (std::string(level) == "error")
                errors = true;
        };
        const auto gb = [](double bytes)
        {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%.1f GB", bytes / 1e9);
            for (char &c : buf)
            {
                if (c == '.')
                    c = ','; // as the app writes it (ps5tm_decimal)
            }
            return std::string(buf);
        };
        add("source", "ok",
            folder ? "Quelle lesbar: 2312 Dateien, als exFAT-Abbild " + gb(raw)
                   : "Abbild-Datei lesbar: " + gb(raw));
        // a dump with a damaged picture under sce_sys (gameconvert.c: the artwork
        // check, 22.11.2026)
        if (g != nullptr && g->id == "PPSA06620")
            add("artwork", "warn", "Kein gültiges PNG: sce_sys/pic2.png",
                "Das Bild wird unverändert übernommen und kann auf dem Startbildschirm fehlen. "
                "Im Ordner sce_sys liegt dieselbe Grafik als pic2.dds.");
        if (g != nullptr && g->id == data_.status.game_id)
            add("running", "error", "Das Spiel läuft gerade.",
                "Beende das Spiel, dann geht es weiter.");
        // the PS4 package of a source marked as an update: refused, unless the request says it
        // is the whole game (gameconvert.c: whole_game)
        if (g != nullptr && g->id == kWholeGameId && op.rfind("ps4pkg", 0) == 0)
        {
            if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(req, "whole_game")))
                add("whole_game", "ok",
                    "Das ganze Spiel mit installiertem Update: Im Paket steht es als Spiel, nicht "
                    "als Update.");
            else
                add("fpkg", "error", "Ein PS4-Paket ist bei diesem Spiel nicht möglich.",
                    kUpdateWhy);
        }
        if (packing && g != nullptr && (!g->packing.empty() || g->platform == "PS4"))
            add("pack", "error", "Packen ist bei diesem Spiel nicht möglich.",
                g->platform == "PS4"
                    ? "PS4-Spiele haben keine AMPR-Packs: Packen geht nur bei PS5-Spielen."
                : g->packing == "lz4"
                    ? "Das Spiel liegt schon in LZ4-Packs. Erst entpacken (Knopf bei den "
                      "Asset-Packs des Spiels), dann konvertieren."
                    : "Das Spiel liegt schon in zstd-Packs. Erst entpacken (Knopf bei den "
                      "Asset-Packs des Spiels), dann konvertieren.");
        else if (packing)
            add("pack", "warn",
                std::string("Das Spiel wird beim Schreiben in ") +
                    (pack == "lz4" ? "LZ4" : "zstd") + "-Packs gepackt.",
                "Dump Forge liest die Quelle zweimal (erst messen, dann schreiben): Das dauert "
                "länger als ohne Packen. Das Original bleibt unverändert.");
        if (g != nullptr && !g->packing.empty() && op.rfind("fpkg", 0) == 0)
            add("unpack", "warn",
                std::string("Die AMPR-Packs (") + (g->packing == "lz4" ? "LZ4" : "zstd") +
                    ") werden vor dem Umwandeln ausgepackt: Das Paket enthält das ungepackte "
                    "Spiel" +
                    (folder ? " (" + gb(size * 1.6) + ")."
                            : ", wie groß es wird, weiß erst Dump Forge."),
                "Das dauert länger als bei einem Spiel ohne Packs. Das Original bleibt "
                "unverändert.");
        std::string stem, err;
        std::string target;
        const MockDrive *drive = nullptr;
        for (const MockDrive &m : kDrives)
        {
            if (mount == m.mount)
                drive = &m;
        }
        const bool fpkg = is_fpkg_op(op);
        const char *ext = fpkg            ? ".pkg"
                          : op == "exfat" ? ".exfat"
                          : op == "ffpkg" ? ".ffpkg"
                                          : ".ffpfsc";
        if (fpkg || packing)
        {
            add("engine", "ok",
                packing ? "Dump Forge 0.7.4 schreibt das Abbild"
                        : "Dump Forge 0.7.4 schreibt das Paket");
        }
        if (drive == nullptr)
            add("drive", "error", "Dieses Ziel gibt es nicht.");
        else if (!expand_name(text("name"), g, stem, err))
            add("name", "error", err);
        else
        {
            target = mount +
                     (mode == "backup"           ? "/PS5-Sicherung/Spiele/"
                      : mode == "kraken" || fpkg ? "/Kraken-Games/"
                                                 : "/homebrew/") +
                     stem + ext;
            add("name", "ok",
                "Name der Ausgabe: " + stem + ext + " (" +
                    std::to_string(stem.size() + std::string(ext).size()) + " von 239 Bytes)");
            if (stem == "Taken")
                add("exists", "error", "Am Ziel gibt es " + stem + ext + " schon.",
                    "Ändere den Namen oder wähle einen anderen Ordner.");
            if (drive->free_gb * 1e9 < raw + 256e6)
                add("space", "error",
                    std::string("Auf ") + drive->label +
                        " ist nicht genug Platz: " + gb(drive->free_gb * 1e9) +
                        " frei, gebraucht werden bis zu " + gb(raw + 256e6) + ".",
                    "Wähle ein anderes Laufwerk oder schaffe Platz.");
            else
                add("space", "ok",
                    std::string("Platz auf ") + drive->label + ": " + gb(drive->free_gb * 1e9) +
                        " frei, gebraucht höchstens " + gb(raw));
            if (std::string(drive->fs) == "msdosfs" && raw > 4.29e9 && packing)
                add("fat32", "warn",
                    "Das Ziel ist mit FAT32 formatiert und nimmt keine Datei über 4 GB auf. Das "
                    "Abbild wird kleiner als das Spiel (" +
                        gb(raw) + "), aber wie viel, weiß erst Dump Forge.",
                    "Wähle ein Laufwerk mit exFAT, wenn das Abbild über 4 GB wird.");
            else if (std::string(drive->fs) == "msdosfs" && raw > 4.29e9)
                add("fat32", "error",
                    "Das Ziel ist mit FAT32 formatiert und nimmt keine Datei über 4 GB auf. Das "
                    "Abbild wird " +
                        gb(raw) + " groß.",
                    "Wähle ein Laufwerk mit exFAT.");
        }
        // The move by ShadowMountPlus that crawls through the whole preview does not count here
        // (the console app would name it).
        bool busy = false;
        for (std::size_t i = 0; i < data_.jobs.size(); ++i)
        {
            if (data_.jobs[i].active && i != static_cast<std::size_t>(JobKind::deletion) &&
                i != static_cast<std::size_t>(JobKind::storage))
                busy = true;
        }
        if (data_.jobs[static_cast<std::size_t>(JobKind::convert)].active)
            add("busy", "warn", "Es läuft gerade eine Konvertierung. Der Start geht erst danach.",
                "In die Warteschlange gestellt, beginnt der Auftrag danach von selbst.");
        else if (busy)
            add("busy", "warn", "Es läuft gerade ein anderer Auftrag. Der Start geht erst danach.",
                "In die Warteschlange gestellt, beginnt der Auftrag danach von selbst.");
        const bool have_target = !target.empty();
        cJSON_AddBoolToObject(root, "ok", 1);
        cJSON_AddBoolToObject(root, "can_queue", !errors && have_target);
        cJSON_AddBoolToObject(root, "can_start", !errors && have_target && !busy);
        cJSON_AddStringToObject(root, "target", target.c_str());
        cJSON_AddStringToObject(root, "stem", stem.c_str());
        cJSON_AddNumberToObject(root, "name_bytes", static_cast<double>(stem.size()));
        cJSON_AddNumberToObject(root, "name_limit", 239);
        cJSON_Delete(req);
        char *out = cJSON_PrintUnformatted(root);
        std::string json = out != nullptr ? out : "{}";
        cJSON_free(out);
        cJSON_Delete(root);
        return json;
    }

    void sync_queue()
    {
        cJSON *root = cJSON_CreateObject();
        cJSON_AddBoolToObject(root, "ok", 1);
        cJSON_AddBoolToObject(root, "running", queue_run_);
        int running_id = 0, open = 0, done = 0, failed = 0;
        cJSON *items = cJSON_AddArrayToObject(root, "items");
        for (const QueueItem &q : queue_)
        {
            cJSON *o = cJSON_CreateObject();
            cJSON_AddNumberToObject(o, "qid", q.qid);
            cJSON_AddStringToObject(o, "id", q.id.c_str());
            cJSON_AddStringToObject(o, "name", q.name.c_str());
            cJSON_AddStringToObject(o, "op", q.op.c_str());
            cJSON_AddStringToObject(o, "mode", q.mode.c_str());
            cJSON_AddStringToObject(o, "mount", q.mount.c_str());
            cJSON_AddStringToObject(o, "target", q.target.c_str());
            cJSON_AddStringToObject(o, "state", q.state.c_str());
            if (!q.pack.empty())
            {
                cJSON_AddStringToObject(o, "pack", q.pack.c_str());
                cJSON_AddNumberToObject(o, "pack_level", q.pack_level);
            }
            if (!q.message.empty())
                cJSON_AddStringToObject(o, "message", q.message.c_str());
            if (!q.hints.empty()) // what Dump Forge said about the entry's job
            {
                cJSON *said = cJSON_AddArrayToObject(o, "hints");
                for (const std::string &hint : q.hints)
                    cJSON_AddItemToArray(said, cJSON_CreateString(hint.c_str()));
            }
            if (q.output_bytes > 0)
                cJSON_AddNumberToObject(o, "output_bytes", static_cast<double>(q.output_bytes));
            if (q.elapsed_s > 0.0)
                cJSON_AddNumberToObject(o, "elapsed_s", q.elapsed_s);
            cJSON_AddItemToArray(items, o);
            if (q.state == "running")
                running_id = q.qid;
            if (q.state == "waiting" || q.state == "running")
                ++open;
            else if (q.state == "done")
                ++done;
            else
                ++failed;
        }
        cJSON_AddNumberToObject(root, "running_id", running_id);
        cJSON_AddNumberToObject(root, "open", open);
        cJSON_AddNumberToObject(root, "done", done);
        cJSON_AddNumberToObject(root, "failed", failed);
        char *out = cJSON_PrintUnformatted(root);
        data_.convert_queue_json = out != nullptr ? out : "";
        cJSON_free(out);
        cJSON_Delete(root);
        changed();
    }

    // The steps of the running conversion, from how far the invented job has come (the preview runs
    // a thousand times faster than the console).
    static void fill_stages(Job &job)
    {
        job.stages.clear();
        const double frac = job.total > 0.0 ? job.done / job.total : 0.0;
        const double scan = job.pack.empty() ? 0.04 : 0.10; // measuring takes longer when packing
        const double write = std::clamp((frac - scan) / (0.76 - scan), 0.0, 1.0);
        const double verify = std::clamp((frac - 0.76) / 0.21, 0.0, 1.0);
        const double rename = std::clamp((frac - 0.97) / 0.03, 0.0, 1.0);
        const bool over = !job.active && job.state == "done";
        const auto stage = [&](const char *id, double ms, bool began, bool next_began)
        {
            JobStage s;
            s.id = id;
            s.ms = ms;
            s.state = !began ? "todo" : (next_began || over) ? "done" : "now";
            job.stages.push_back(s);
        };
        stage("scan", 42000.0, true, frac > scan);
        stage("write", 1870000.0 * write, frac > scan, frac > 0.76);
        stage("verify", 483000.0 * verify, frac > 0.76, frac > 0.97);
        const bool dlc = job.dlc_total > 0;
        stage("rename", 3000.0 * rename, frac > 0.97, dlc && frac > 0.985);
        // the DLC packages come after the game's package (format FPKG): a step of their own
        if (dlc)
            stage("dlc", 60000.0 * std::clamp((frac - 0.985) / 0.015, 0.0, 1.0), frac > 0.985,
                  false);
        // the DLC packages come after the game's package (format FPKG): waiting, then one after
        // another
        if (job.dlc_total > 0)
        {
            const double part = std::clamp((frac - 0.985) / 0.015, 0.0, 1.0);
            job.dlc_done = std::min(job.dlc_total, static_cast<int>(part * job.dlc_total));
            job.dlc_built = over ? job.dlc_total : job.dlc_done;
            job.dlc_state = over ? "done" : frac > 0.985 ? "running" : "waiting";
        }
    }

    void start_tool(Tool tool, const std::string &id, const std::string &body) override
    {
        const Game *game = find(id);
        const std::string name = game != nullptr ? game->name : id;
        const JobKind kind = tool == Tool::copy                           ? JobKind::copy
                             : tool == Tool::convert                      ? JobKind::convert
                             : tool == Tool::move || tool == Tool::unpack ? JobKind::storage
                             : tool == Tool::erase                        ? JobKind::deletion
                                                                          : JobKind::image;
        Job &job = data_.jobs[static_cast<std::size_t>(kind)];
        if (job.active)
        {
            // What the console app answers with 409 while one of its kind runs.
            notice(Notice::Kind::error, "Nicht gestartet",
                   "Es läuft schon ein Auftrag dieser Art. Bitte danach noch einmal.");
            return;
        }
        job = Job{};
        job.active = true;
        job.state = "running";
        job.id = id;
        job.name = name;
        job.total = game != nullptr ? static_cast<double>(game->size_bytes) : 1e9;
        job.cancellable = kind != JobKind::deletion;
        switch (tool)
        {
        case Tool::copy:
            job.detail = "→ usb1";
            job.total *= 2.0; // written and read back
            break;
        case Tool::convert:
        {
            job.detail = "→ /mnt/ext0/homebrew/" + id + ".ffpfsc";
            job.op = "ffpfsc";
            job.state = "writing";
            // an image that packs the game on its way: the kind of packs, the format and the target
            // come from the request; it measures the game first
            cJSON *req = cJSON_Parse(body.c_str());
            const auto field = [&](const char *key) -> std::string
            {
                const cJSON *i = cJSON_GetObjectItemCaseSensitive(req, key);
                return cJSON_IsString(i) && i->valuestring != nullptr ? i->valuestring : "";
            };
            // DLC packages after the game's package (format FPKG): as many as the request names
            job.dlc_total = cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(req, "dlc"));
            if (!field("pack").empty())
            {
                const cJSON *pl = cJSON_GetObjectItemCaseSensitive(req, "pack_level");
                job.pack = field("pack");
                job.pack_level = cJSON_IsNumber(pl) ? static_cast<int>(pl->valuedouble) : 0;
                job.op = field("op");
                job.state = "scanning";
                job.detail = "→ " + field("target") + "/homebrew/" + id + "." + job.op;
            }
            cJSON_Delete(req);
            break;
        }
        case Tool::move:
            job.detail = "Verschieben → /mnt/ext0/homebrew";
            break;
        case Tool::unpack:
            job.detail = "Entpacken → /mnt/ext0/homebrew/" + id;
            break;
        case Tool::image_check:
            job.detail = "Prüfen";
            break;
        case Tool::image_repair:
            job.detail = "Reparieren";
            break;
        case Tool::image_unpack:
            job.detail = "Entpacken";
            break;
        case Tool::erase:
            job.detail = "Wird gelöscht";
            break;
        case Tool::count:
            break;
        }
        job.done = job.total * (job.pack.empty() ? 0.07 : 0.02); // measuring a game takes longer
        if (!job.pack.empty())
        {
            job.measure_total = job.total * 0.10;
            job.measure_done = job.done;
        }
        if (kind == JobKind::convert)
            fill_stages(job);
        // What the start said about the original (only copy, convert and unpack carry it)
        if (tool == Tool::copy || tool == Tool::convert || tool == Tool::unpack)
        {
            cJSON *request = cJSON_Parse(body.c_str());
            const auto text = [&](const char *key) -> std::string
            {
                const cJSON *i = cJSON_GetObjectItemCaseSensitive(request, key);
                return cJSON_IsString(i) && i->valuestring != nullptr ? i->valuestring : "";
            };
            orig_add(tool == Tool::copy      ? "copy"
                     : tool == Tool::convert ? "convert"
                                             : "unpack",
                     game, text("orig_after"), text("orig_dest"));
            cJSON_Delete(request);
        }
        Notice n;
        n.kind = Notice::Kind::job_started;
        n.title = std::string(tool_label(tool)) + " gestartet";
        n.body = "„" + name + "“";
        n.job = kind;
        notices_.push_back(n);
        changed();
    }

    void set_target(int celsius) override
    {
        pending_target_ = celsius;
        target_at_ = clock_ + 0.3f;
    }

    void launch(const std::string &id) override
    {
        const Game *game = find(id);
        const std::string name = game != nullptr ? game->name : id;
        if (!data_.status.game_id.empty() && data_.status.game_id != id)
        {
            Notice n;
            n.kind = Notice::Kind::other_running;
            n.title = "Ein anderes Spiel läuft";
            n.running_id = data_.status.game_id;
            n.running_name = data_.status.game_name;
            n.target_id = id;
            n.target_name = name;
            notices_.push_back(n);
            return;
        }
        notice(Notice::Kind::success, "„" + name + "“ wird gestartet");
    }

    void remount_game(const std::string &id, const std::string &action) override
    {
        for (Game &g : data_.games)
        {
            if (g.id != id)
                continue;
            g.smp_mounted = action != "unmount";
            g.app_mounted = g.smp_mounted;
            notice(Notice::Kind::success, g.name,
                   action == "unmount" ? "Ausgehängt."
                   : action == "remount"
                       ? "Neu eingehängt. Die App hängt es nach 30 Sekunden selbst wieder aus, "
                         "damit andere Spiele und Kacheln starten. Scheitert ein anderer Start, "
                         "gibt sie es sofort frei: dann einfach noch einmal starten."
                       : "Eingehängt. Die App hängt es nach 30 Sekunden selbst wieder aus, damit "
                         "andere Spiele und Kacheln starten. Scheitert ein anderer Start, gibt sie "
                         "es sofort frei: dann einfach noch einmal starten.");
            changed();
            return;
        }
    }

    void close_game(const std::string &id) override
    {
        if (data_.status.game_id != id)
            return;
        closing_ = id;
        close_at_ = clock_ + 1.5f; // silent like the console source: the screen says it itself
    }

    void cancel_job(JobKind kind) override
    {
        Job &job = data_.jobs[static_cast<std::size_t>(kind)];
        if (!job.active)
            return;
        job.active = false;
        job.finished = true;
        job.state = "cancelled";
        orig_job_stopped(kind == JobKind::copy      ? "copy"
                         : kind == JobKind::convert ? "convert"
                         : kind == JobKind::storage ? "unpack"
                                                    : "",
                         job.id);
        notice(Notice::Kind::info, "Auftrag abgebrochen", job.name);
        changed();
    }

    void open_web_ui() override
    {
        notice(Notice::Kind::info, "Weboberfläche", "Öffnet sich auf der Konsole im Browser.");
    }

    void open_kraken_page() override
    {
        notice(Notice::Kind::info, "Weboberfläche von Kraken Mount",
               "Wird im Browser der Konsole geöffnet.");
    }

    void reload() override
    {
        notice(Notice::Kind::info, "Daten werden neu geladen");
        changed();
    }

    void retry() override
    {
        data_.link = Link::starting;
        data_.link_detail = "Warte auf die App …";
        changed();
    }

    void split_package(const std::string &id, const std::string &target, int part_mb) override
    {
        (void)target;
        PackageSplit &j = data_.package_split;
        for (const Package &k : data_.packages)
        {
            if (k.id != id)
                continue;
            j = PackageSplit{};
            j.state = "splitting";
            j.active = true;
            j.can_cancel = true;
            j.name = k.name;
            j.phase = "Teile schreiben";
            const std::uint64_t part = static_cast<std::uint64_t>(part_mb) << 20;
            j.parts = static_cast<int>((k.size + part - 1) / part);
            j.part = 1;
            j.percent = 12;
            notice(Notice::Kind::info, "Paket wird aufgeteilt");
            changed();
            return;
        }
    }

    void package_action(const std::string &action, const std::string &id) override
    {
        if (action == "split_cancel")
        {
            data_.package_split.active = false;
            data_.package_split.state = "cancelled";
            notice(Notice::Kind::info, "Aufteilen wird abgebrochen");
            changed();
            return;
        }
        if (action == "queue_add" && id.find(',') != std::string::npos)
        {
            for (std::size_t from = 0; from <= id.size();) // all packages of a title
            {
                const std::size_t to = std::min(id.find(',', from), id.size());
                package_action(action, id.substr(from, to - from));
                from = to + 1;
            }
            return;
        }
        PackageInstall &job = data_.package_install;
        PackageQueue &q = data_.package_queue;
        const Package *pkg = nullptr;
        for (const Package &k : data_.packages)
        {
            if (k.id == id)
                pkg = &k;
        }
        if (action == "scan")
        {
            data_.package_scan.scanning = true;
            data_.package_scan.parsed = 0;
            scan_left_ = 2.0f;
        }
        else if (action == "install" && pkg != nullptr)
        {
            if (job.active)
            {
                notice(Notice::Kind::error, "Installation nicht gestartet",
                       "Es läuft schon eine Installation. Warte, bis sie fertig ist.");
                return;
            }
            if (pkg->parts_total > 0 && pkg->parts_found < pkg->parts_total)
            {
                notice(Notice::Kind::error, "Installation nicht gestartet",
                       "Es fehlen Teile dieses Pakets: " + std::to_string(pkg->parts_found) +
                           " von " + std::to_string(pkg->parts_total) + " gefunden.");
                return;
            }
            job = PackageInstall{};
            job.state = "installing";
            job.active = true;
            job.can_cancel = true;
            job.name = pkg->name;
            job.version = pkg->version;
            job.bytes_total = static_cast<double>(pkg->total > 0 ? pkg->total : pkg->size);
            job.percent = 0;
            notice(Notice::Kind::success, "Installation gestartet");
        }
        else if (action == "install_cancel" && job.active)
        {
            job.active = false;
            job.state = "cancelled";
            notice(Notice::Kind::info, "Installation abgebrochen");
        }
        else if (action == "queue_add" && pkg != nullptr)
        {
            for (const PackageQueueItem &i : q.items)
            {
                if (i.id == id && (i.state == "waiting" || i.state == "running"))
                {
                    notice(Notice::Kind::info, "Schon in der Warteschlange");
                    return;
                }
            }
            PackageQueueItem i;
            i.id = pkg->id;
            i.name = pkg->name;
            i.version = pkg->version;
            i.kind = pkg->kind;
            i.state = "waiting";
            i.size = pkg->size;
            q.items.push_back(i);
            notice(Notice::Kind::success, "In die Warteschlange gelegt");
        }
        else if (action == "queue_remove")
        {
            std::erase_if(q.items, [&](const PackageQueueItem &i)
                          { return i.id == id && i.state != "running"; });
        }
        else if (action == "queue_start")
        {
            q.running = true;
            q.halted = false;
        }
        else if (action == "queue_pause")
        {
            q.pause_requested = true;
        }
        else if (action == "queue_retry")
        {
            for (PackageQueueItem &i : q.items)
            {
                if (i.state == "failed" || i.state == "skipped" || i.state == "cancelled")
                    i.state = "waiting";
            }
        }
        else if (action == "queue_clear")
        {
            std::erase_if(q.items, [](const PackageQueueItem &i) { return i.state == "done"; });
        }
        else if (action == "queue_clear_all" && !q.running)
        {
            q.items.clear();
        }
        count_queue();
        changed();
    }

    // Enough of Kraken Mount for the preview: starting and stopping it, building and deleting
    // games.
    void kraken_post(const std::string &json) override
    {
        KrakenState &k = data_.kraken;
        const auto has = [&](const char *text) { return json.find(text) != std::string::npos; };
        std::string msg;
        if (has("\"start\""))
        {
            k.running = true;
            k.starting = false;
            k.version = "0.6.5";
            data_.ps4handover.kraken_running = true;
            msg = "Kraken Mount 0.6.5 wird gestartet. Das dauert einige Sekunden.";
        }
        else if (has("\"stop\""))
        {
            k.running = false;
            data_.ps4handover.kraken_running = false;
            msg = "Kraken Mount wird beendet.";
        }
        else if (has("\"rescan\""))
            msg = "Kraken Mount sucht neu.";
        else if (has("\"rebuild_all\""))
            msg = "Kraken Mount baut alle Spiele neu auf.";
        else if (has("\"rebuild\""))
            msg = "Das Spiel wird neu aufgebaut.";
        else if (has("\"delete\""))
        {
            for (std::size_t i = 0; i < k.games.size(); ++i)
            {
                if (has(("\"" + k.games[i].title_id + "\"").c_str()))
                {
                    k.games.erase(k.games.begin() + static_cast<std::ptrdiff_t>(i));
                    break;
                }
            }
            msg = "Das Spiel ist gelöscht.";
        }
        if (!msg.empty())
            notice(Notice::Kind::success, "KrakenMount", msg);
        changed();
    }

    // The old PS4Mount games: "all" starts their hand-over, which moves one game every 1.5 s in
    // the preview (tick_handover).
    void ps4handover_post(const std::string &json) override
    {
        Ps4Handover &h = data_.ps4handover;
        const bool all = json.find("\"all\"") != std::string::npos;
        if (!all && json.find("\"ids\"") == std::string::npos)
            return;
        if (h.job_running)
        {
            notice(Notice::Kind::error, "Alte PS4Mount-Spiele", "Die Übergabe läuft schon.");
            return;
        }
        if (!h.kraken_running)
        {
            notice(Notice::Kind::error, "Alte PS4Mount-Spiele", "Zuerst Kraken Mount einschalten.");
            return;
        }
        // as the app (ps4old.c): every game asked for ("all", or named in "ids") that does not run
        // goes into the job, one whose package is not there too (it gets a red result); "current"
        // is a title id
        handover_queue_.clear();
        for (const Ps4HandoverTitle &t : h.titles)
            if (!t.running && (all || json.find("\"" + t.title_id + "\"") != std::string::npos))
                handover_queue_.push_back(t.title_id);
        if (handover_queue_.empty())
        {
            notice(Notice::Kind::error, "Alte PS4Mount-Spiele",
                   "Kein Spiel lässt sich gerade übergeben (Paket nicht erreichbar oder Spiel "
                   "läuft).");
            return;
        }
        h.results.clear();
        h.total = static_cast<int>(handover_queue_.size());
        h.done = 0;
        h.job_running = true;
        h.current = handover_queue_.front();
        handover_left_ = 1.5f;
        notice(Notice::Kind::success, "Alte PS4Mount-Spiele", "Die Übergabe läuft.");
        changed();
    }

    void tick_handover(float dt)
    {
        Ps4Handover &h = data_.ps4handover;
        if (!h.job_running || (handover_left_ -= dt) > 0.0f)
            return;
        handover_left_ = 1.5f;
        if (!handover_queue_.empty())
        {
            const std::string id = handover_queue_.front();
            handover_queue_.erase(handover_queue_.begin());
            const auto next =
                std::find_if(h.titles.begin(), h.titles.end(),
                             [&](const Ps4HandoverTitle &t) { return t.title_id == id; });
            Ps4HandoverResult r;
            r.title_id = id;
            if (next != h.titles.end() && next->ready)
            {
                // the game lies in Kraken-Games now: Kraken Mount registers it anew
                KrakenGame g;
                g.title_id = next->title_id;
                g.name = next->name;
                g.version = "01.00";
                g.kind = "ps4pkg";
                g.drive = next->drive;
                g.status = "pending";
                g.size = next->size;
                g.path = next->target + "/" + next->title_id + ".pkg";
                data_.kraken.games.push_back(g);
                r.ok = true;
                r.message = std::to_string(next->files) + " Paket(e) nach " + next->target +
                            " verschoben. Kraken Mount meldet das Spiel gleich an.";
                h.titles.erase(next);
            }
            else
            {
                r.ok = false;
                r.message = next != h.titles.end() ? next->why : std::string();
            }
            h.results.push_back(r);
            ++h.done;
        }
        h.current = handover_queue_.empty() ? std::string() : handover_queue_.front();
        if (handover_queue_.empty())
        {
            h.job_running = false;
            h.current.clear();
        }
        changed();
    }

    // Emulatoren: what the page does with an answer from the console app, as far as the preview
    // shows it
    void emu_post(const std::string &json) override
    {
        EmuState &e = data_.emu;
        const auto has = [&](const std::string &text)
        { return json.find(text) != std::string::npos; };
        EmuApp *app = nullptr;
        for (EmuApp &a : e.apps)
            if (has("\"" + a.id + "\""))
                app = &a;
        std::string msg;
        if (has("\"load\"") && app != nullptr)
        {
            app->state = "downloading";
            app->progress = 0.05f;
            app->drive = e.place;
            msg = app->name + " wird geladen.";
        }
        else if (has("\"cancel\"") && app != nullptr)
        {
            app->state = "none";
            app->progress = 0.0f;
            app->drive.clear();
            msg = "Das Laden ist abgebrochen.";
        }
        else if (has("\"start\"") && app != nullptr)
        {
            app->state = "running";
            msg = app->name + " wird gestartet.";
        }
        else if (has("\"delete\"") && app != nullptr)
        {
            app->state = "deleting";
            msg = app->name + " wird gelöscht.";
        }
        else if (has("\"place\""))
        {
            for (const EmuPlace &p : e.places)
                if (has("\"" + p.name + "\""))
                {
                    e.place = p.name;
                    e.free_bytes = p.free_bytes;
                }
        }
        else if (has("\"refresh\""))
            msg = "Der Katalog ist gelesen.";
        if (!msg.empty())
            notice(Notice::Kind::success, "Emulatoren", msg);
        changed();
    }

    void extras_open(const std::string &id) override
    {
        ExtrasState &e = data_.extras;
        if (id.empty())
        {
            e = ExtrasState{};
            changed();
            return;
        }
        e.id = id;
        ++e.seq;
        e.ampr_job = R"({"ok":true,"state":"idle","active":false})";
        e.image_job = R"({"ok":true,"state":"idle","active":false})";
        // a zstd pack whose tables do not fit AMPR EMU NG 0.4.0 (indexlimit.c): the preview shows
        // the warning
        e.ampr =
            R"({"ok":true,"has_index":true,"files":18342,"mtime":1793100000,"can_build":true,"why":"","format":"exfat","index_place":"image",)"
            R"("index_check":{"kind":"zstd","ng_version":"0.4.0","files":1300000,"chunks":600000,"volumes":20,)"
            R"("ids":1300000,"need_bytes":52000000,"room_bytes":62914560,"headroom_bytes":-3000000,)"
            R"("limit_bytes":50331648,"paged":true,"over":true,"state":"over"}})";
        e.image = R"({"ok":true,"can_check":true,"format":"exfat"})";
        e.emu_ampr =
            R"({"ok":true,"place":"game","place_choice":true,"format":"exfat","can_change":true,"why":"","packed":false,)"
            R"("installed":{"present":true,"known":true,"label":"0.4.2.1 test-pack","has_orig":true},"emus":{}})";
        e.emu_playgo =
            R"({"ok":true,"place":"game","can_change":true,"why":"","installed":{"present":false},"emus":{}})";
        e.lz4 =
            R"({"ok":true,"can":true,"why":"","ampr_import":1,"has_index":true,"free_bytes":240000000000,"packed":false,)"
            R"("profiles":[{"id":"builtin-lantern","name":"Lantern Pass","where":"builtin","tested":true}],"own_profile":"",)"
            R"("suggest":{"id":"builtin-lantern","label":"Getestetes Profil für dieses Spiel","tested":true}})";
        e.trace =
            R"({"ok":true,"can":true,"why":"","enabled":false,"sessions":0,"journal_new":false,"game_running":false,)"
            R"("profile":"PPSA01325-mitschnitt.toml","busy":false,"msg":""})";
        e.plugins =
            R"({"ok":true,"can":true,"why":"","state":"update","files":[)"
            R"({"name":"cheats.prx","project":"Cheat-Plugin","state":"older","version":"1.2"},)"
            R"({"name":"fps.prx","project":"FPS-Anzeige","state":"current","version":"0.3"}]})";
        changed();
    }

    void extras_post(const std::string &route, const std::string &json) override
    {
        if (route == "library/ampr")
            data_.extras.ampr_job =
                R"({"ok":true,"state":"running","active":true,"kind":"index","phase":"Dateien werden gelesen","files":6120})";
        // AMPR EMU NG built in: the app answers with the advice about update_emulators (unless it
        // was switched off before, with "yes" to the question)
        if (route == "ampr-emu/smp-update")
        {
            smp_update_off_ = json.find("false") != std::string::npos;
            sync_system_config();
            notice(
                Notice::Kind::success, "Extras",
                smp_update_off_
                    ? "Die automatische Fakelib-Aktualisierung in ShadowMountPlus ist abgeschaltet."
                    : "Die automatische Fakelib-Aktualisierung in ShadowMountPlus ist wieder "
                      "eingeschaltet.");
            changed();
            return;
        }
        if (route == "library/emu" && json.find("-ng") != std::string::npos)
            data_.extras.ampr_job =
                smp_update_off_
                    ? R"({"ok":true,"state":"done","active":false,"kind":"emu","lib":"ampr","op":"apply","id":"PPSA01325",)"
                      R"("warn":"AMPR EMU NG: Das Aktualisieren der fakelib ist in ShadowMountPlus schon abgeschaltet )"
                      R"((update_emulators=0).","warn_key":"update_emulators","warn_level":1})"
                    : R"({"ok":true,"state":"done","active":false,"kind":"emu","lib":"ampr","op":"apply","id":"PPSA01325",)"
                      R"("warn":"AMPR EMU NG: Schalte in ShadowMountPlus das Aktualisieren der fakelib ab (update_emulators=0), )"
                      R"(sonst ersetzt ShadowMountPlus die Datei beim Spielstart.","warn_key":"update_emulators","warn_level":2})";
        notice(Notice::Kind::success, "Extras", "Auftrag angenommen.");
        changed();
    }

    void extras_versions(const std::string &lib) override
    {
        ExtrasVersions &v = data_.extras_versions;
        ++v.seq;
        v.lib = lib;
        v.json =
            lib == "playgo"
                ? R"({"ok":true,"versions":[{"name":"libScePlayGo.sprx-0.3","label":"0.3","valid":true,"bundled":true,"sha256":"b1"}]})"
                : std::string(R"({"ok":true,"emus":{"update_emulators":)") +
                      (smp_update_off_ ? "false" : "true") +
                      R"(,"key":"update_emulators","format":"flat","warning":"","smp_version":")" +
                      data_.config.smp_version +
                      R"("},"ng_release":{"version":"0.5.4","missing":0,"busy":false},"versions":[{"name":"libSceAmpr.sprx-0.5.4-ng","label":"NG 0.5.4","ng":true,"pack":true,)"
                      R"("valid":true,"bundled":true,"sha256":"n3"},{"name":"libSceAmpr.sprx-0.5.4-ng-debug","label":"NG 0.5.4 debug","ng":true,"pack":true,)"
                      R"("debug":true,"valid":true,"bundled":true,"sha256":"n4"},{"name":"libSceAmpr.sprx-0.5.3-ng","label":"NG 0.5.3","ng":true,"pack":true,)"
                      R"("valid":true,"bundled":true,"sha256":"n1"},{"name":"libSceAmpr.sprx-0.5.3-ng-debug","label":"NG 0.5.3 debug","ng":true,"pack":true,)"
                      R"("debug":true,"valid":true,"bundled":true,"sha256":"n2"},{"name":"libSceAmpr.sprx-0.4.2.1-test-debug-pack","label":"0.4.2.1 test-debug-pack",)"
                      R"("pack":true,"debug":true,"valid":true,"bundled":true,"sha256":"a2"},{"name":"libSceAmpr.sprx-0.4.2.1-test-nopack","label":"0.4.2.1",)"
                      R"("valid":true,"bundled":true,"sha256":"a3"},{"name":"libSceAmpr.sprx-0.4.2.1-test-pack","label":"0.4.2.1 test-pack","pack":true,)"
                      R"("valid":true,"bundled":true,"sha256":"a1"}]})";
        changed();
    }

    void extras_lz4_plan(const std::string &id, int level, const std::string &profile,
                         const std::string &format) override
    {
        (void)profile;
        ExtrasLz4Plan &l = data_.extras_lz4_plan;
        ++l.seq;
        l.id = id;
        const bool zstd = format == "zstd";
        l.json =
            std::string(
                zstd
                    ? R"({"ok":true,"valid":true,"pack_files":905,"pack_bytes":29700000000,"loose_files":6,)"
                    : R"({"ok":true,"valid":true,"pack_files":812,"pack_bytes":29000000000,"loose_files":44,)") +
            R"("loose_bytes":1200000000,"chunks":118000,)" +
            R"("unsigned_exec":{"count":4,"refused":0,"capped":false,"bytes":148000000,"files":["eboot.bin","sce_module/libgame.prx"]},"est_s":)" +
            std::to_string(zstd ? (level >= 19  ? 21000
                                   : level >= 9 ? 2600
                                   : level == 1 ? 480
                                                : 900)
                                : (level == 12  ? 4200
                                   : level == 3 ? 900
                                                : 1860)) +
            "}";
        changed();
    }

    // What GET /api/v1/drives answers with the probe on: the internal SSD and the M.2 without a
    // reading (the console gives none), a USB SSD with its temperature, a stick that reports none
    static std::string demo_drives_json()
    {
        return R"({"ok":true,"enabled":true,"kind":"drive_telemetry","m2_present":true,"drives":[)"
               R"({"device":"ssd0.user","da_index":-1,"kind":"internal_ssd","label":"Interne SSD","mount":"/user",)"
               R"("total_bytes":842000000000,"used_bytes":82000000000,"free_bytes":760000000000,"temp_valid":false,)"
               R"("temp_sensor":"not_exposed","temp_note":"Interne SSD: kein direkter Temperatursensor in diesem Kontext exponiert."},)"
               R"({"device":"/dev/ssd1.user","da_index":-1,"kind":"m2_expansion","label":"M.2-Erweiterung 2","mount":"/mnt/ext1",)"
               R"("total_bytes":512089718784,"used_bytes":1917976576,"free_bytes":510171742208,"temp_valid":true,"temp_c":56,)"
               R"("temp_sensor":"m2_ctl","temp_note":"Vom M.2-Laufwerk selbst gemeldet (über den Systemtreiber)."},)"
               R"({"device":"/dev/da1s1","da_index":1,"kind":"block_da","label":"usb0","mount":"/mnt/usb0",)"
               R"("total_bytes":512075235328,"used_bytes":408195497984,"free_bytes":103879737344,"temp_valid":true,"temp_c":45,)"
               R"("temp_sensor":"ata_smart","temp_note":"Vom Laufwerk selbst gemeldet."},)"
               R"({"device":"/dev/da2s1","da_index":2,"kind":"block_da","label":"usb1","mount":"/mnt/usb1",)"
               R"("total_bytes":62908268544,"used_bytes":9898819584,"free_bytes":53009448960,"temp_valid":false,)"
               R"("temp_sensor":"not_reported","temp_note":"Dieses Laufwerk meldet keine Temperatur (viele USB-Gehäuse tun das nicht)."}],)"
               R"("count":4,"raw_da_count":2,"temp_capable_count":2})";
    }

    // The raw config the System page reads (probe mask, ShadowMountPlus version and its automatic
    // fakelib update)
    std::string system_config_json() const
    {
        return std::string(std::string(R"({"probe_mask":)") + (demo_drives_ ? "93" : "13") +
                           R"(,"probe_revert_in_s":0,"probe_revert_mask":0,"smp_version":")") +
               data_.config.smp_version + R"(","smp_update_emulators":)" +
               (smp_update_off_ ? "false" : "true") + R"(,"update_check":)" +
               (data_.config.update_check ? "1" : "0") + R"(,"ps_button_status":)" +
               (data_.config.mic_status ? "1" : "0") + R"(,"bg_pause":)" +
               (data_.config.bg_pause ? "1" : "0") + R"(,"web_fullscreen":)" +
               (data_.config.web_fullscreen ? "1" : "0") + "}";
    }

    // the System page's serial number: shortened ("serial_full":false) or, with the whole number,
    // as the console app answers (an invented number)
    void show_serial()
    {
        std::string &s = data_.system_data.system;
        const std::string from = "\"serial_masked\":\"••••8023\",";
        const std::size_t a = s.find(from);
        const std::size_t b = s.find("\"firmware_raw\"");
        if (a == std::string::npos || b == std::string::npos || b < a)
            return;
        s.replace(a, b - a,
                  from + (serial_full_ ? "\"serial_full\":true,\"serial\":\"XFJ12345678023\","
                                       : "\"serial_full\":false,"));
        ++data_.system_data.seq;
    }

    void sync_system_config()
    {
        data_.system_data.config = system_config_json();
        ++data_.system_data.seq;
    }

    void delete_backdrop(const std::string &area) override
    {
        for (BackdropSetting &b : data_.backdrops)
        {
            if (b.id != area)
                continue;
            b.custom = false;
            if (b.mode == BackdropMode::custom)
                b.mode = BackdropMode::standard;
        }
        backdrops().apply(data_.backdrops);
        notice(Notice::Kind::success, "Hintergrund", "Das eigene Bild ist gelöscht.");
        changed();
    }

    void system_post(const std::string &route, const std::string &json) override
    {
        (void)json;
        if (route == "jobs/history/clear")
        {
            data_.history.clear();
            notice(Notice::Kind::success, "Verlauf", "Der Verlauf ist geleert.");
            changed();
            return;
        }
        if (route == "history")
        {
            // the readings and the peaks go; the next reading comes a minute later
            data_.long_history = LongHistory();
            data_.long_history.loaded = true;
            notice(Notice::Kind::success, "System", "Verlauf zurückgesetzt.");
            changed();
            return;
        }
        if (route == "cooling-health")
            notice(Notice::Kind::success, "System", "Der Vergleich beginnt neu.");
        else
            notice(Notice::Kind::success, "System", "Erledigt.");
        changed();
    }

    void risky_measure() override
    {
        SystemData &d = data_.system_data;
        d.risky =
            R"({"ok":true,"load":{"cpu_valid":true,"cpu_pct":34,"game_pct":28,"system_pct":6,"cpu_mhz_valid":true,"cpu_mhz":3850,)"
            R"("cpu_mode_valid":true,"cpu_mode":"Spiel"},"power":{"valid":true,"live_w":196.0,"total_w":204.0,)"
            R"("rails":[{"name":"GFX","w":121.5,"v":0.86,"a":141.3},{"name":"CPU","w":31.0,"v":0.95,"a":32.6}]},)"
            R"("top_threads":[{"name":"GameRender","own":"PPSA01325","pct":22},{"name":"ps5tm-http","own":"ps5tm","pct":1}]})";
        ++d.seq;
        changed();
    }

    void library_tools_fetch() override
    {
        LibraryTools &l = data_.library_tools;
        ++l.seq;
        l.duplicates =
            R"({"ok":true,"images":5,"groups":[{"title_id":"PPSA01325","name":"Lantern Pass","sources":[)"
            R"({"path":"/mnt/usb0/homebrew/Lantern Pass.ffpfsc","size":31200000000,"folder":false,"set_aside":false,"smp_uses":true,"mounted":true},)"
            R"({"path":"/mnt/ext1/homebrew/Lantern Pass.exfat","size":41000000000,"folder":false,"set_aside":false,"smp_uses":false,"mounted":false}]}],)"
            R"("aside":[{"path":"/mnt/usb0/homebrew/Iron Tide.exfat.off","title_id":"CUSA18842","size":22000000000}]})";
        changed();
    }

    void library_tools_post(const std::string &route, const std::string &json) override
    {
        (void)route;
        (void)json;
        notice(Notice::Kind::success, "Bibliothek", "Erledigt.");
        changed();
    }

    void klog_record(bool on) override
    {
        KlogRecord &r = data_.klog_record;
        r.loaded = true;
        r.recording = on;
        r.file = on ? "klog-2026-10-29_1205.txt" : r.file;
        r.bytes = on ? 182000 : r.bytes;
        r.max_bytes = 64ull * 1024 * 1024;
        r.lines = on ? 1840 : r.lines;
        changed();
    }

    void klog_save(const std::string &text) override
    {
        KlogFile f;
        f.name = "auszug-2026-10-31_2010.log";
        f.kind = "save";
        f.size = text.size();
        f.mtime = 1793476200;
        data_.klog_files.insert(data_.klog_files.begin(), f);
        notice(Notice::Kind::success, "Auszug gespeichert", f.name);
        changed();
    }

    void set_username(const std::string &name) override
    {
        data_.profile.username = name;
        notice(Notice::Kind::success, "Name geändert",
               "Im Startmenü erscheint er nach einem Benutzerwechsel.");
        changed();
    }

    void account_action(const std::string &action, const std::string &name, int slot) override
    {
        AccountInfo &a = data_.account;
        a.loaded = true;
        if (action == "activate")
        {
            for (AccountSlot &s : a.slots)
            {
                if (slot > 0 ? s.slot == slot : s.name == name)
                    s.active = true;
            }
            a.activated = true;
            a.username = name;
            notice(Notice::Kind::success, "Offline-Konto aktiviert",
                   "Die Konsole zeigt jetzt diesen Namen.");
        }
        else if (action == "fakesignin")
        {
            a.fakesignin = true;
            notice(Notice::Kind::success, "Fake-Anmeldung gesendet",
                   "Die Meldung der Konsole erscheint gleich.");
        }
        else
        {
            a.fakesignin = false;
            notice(Notice::Kind::success, "Fake-Anmeldung zurückgesetzt");
        }
        changed();
    }

    void apply_avatar(const std::string &file) override
    {
        (void)file;
        ++data_.avatar_revision;
        notice(Notice::Kind::success, "Profilbild übernommen",
               "Im Startmenü erscheint es nach einem Benutzerwechsel.");
        changed();
    }

    void apply_own_avatar(const std::string &path) override
    {
        (void)path;
        ++data_.avatar_revision;
        notice(Notice::Kind::success, "Profilbild übernommen",
               "Im Startmenü erscheint es nach einem Benutzerwechsel.");
        changed();
    }

    void restore_avatar() override
    {
        ++data_.avatar_revision;
        notice(Notice::Kind::success, "Vorheriges Profilbild zurückgeholt");
        changed();
    }

    void klog_files_clear() override
    {
        std::erase_if(data_.klog_files, [](const KlogFile &f) { return !f.active; });
        notice(Notice::Kind::success, "Ordner geleert");
        changed();
    }

    void files_open(const std::string &path) override
    {
        FsList &l = data_.fs_list;
        l = FsList{};
        l.loaded = true;
        l.path = path;
        ++fs_seq_;
        l.seq = fs_seq_;
        auto it = fs_tree_.find(path);
        if (!path.empty() && it == fs_tree_.end())
            l.error = "Der Ordner lässt sich nicht lesen.";
        else if (it != fs_tree_.end())
        {
            l.entries = it->second;
            l.total = static_cast<int>(l.entries.size());
            // everything may be changed since 11.12.2026 but an NTFS stick Windows left half
            // closed; the system area is marked, the page warns there
            l.writable =
                path.rfind("/ntfs1", 0) != 0 && path.rfind("/ntfs7", 0) != 0 && !is_net_path(path);
            l.system = fs_system_path(path);
            // "/" itself lies on a small, nearly full system area (804 KB free on a user's console)
            l.free_bytes = path == "/" ? 823296 : static_cast<std::int64_t>(247e9);
            const std::size_t slash = path.find_last_of('/');
            l.parent = path == "/" ? "" : slash == 0 ? "/" : path.substr(0, slash);
            if (is_net_path(path))
            {
                l.fs = net_kind_of(path);
                l.free_bytes = -1;
                l.read_only_why = l.fs == "smb" ? kSmbReadOnly : kFtpReadOnly;
                if (path == "/" + l.fs + "/" + net_name_of(path))
                    l.parent = "";
            }
            if (is_ntfs_path(path))
            {
                l.fs = "ntfs";
                if (path.size() == 6)
                    l.parent = ""; // a stick's root has no folder above it
                if (path.rfind("/ntfs1", 0) == 0)
                    l.read_only_why = kNtfsNotRemoved;
            }
        }
        changed();
    }

    void files_conflict(const std::string &choice) override
    {
        data_.fs_conflict.names.clear();
        ++data_.fs_conflict.seq;
        if (!choice.empty())
            files_post(data_.fs_conflict.unpack ? "unpack"
                       : data_.fs_conflict.move ? "move"
                                                : "copy",
                       "{\"conflict\":\"" + choice + "\"}");
        changed();
    }

    void files_post(const std::string &route, const std::string &json) override
    {
        if ((route == "copy" || route == "move") && json.find("\"conflict\"") == std::string::npos)
        {
            // the app refuses with the names in the way, the screen asks
            data_.fs_conflict.names = {"eboot.bin", "sce_sys"};
            data_.fs_conflict.move = route == "move";
            data_.fs_conflict.unpack = false;
            const std::size_t at = json.find("\"dest\":\"");
            data_.fs_conflict.dest = at == std::string::npos
                                         ? ""
                                         : json.substr(at + 8, json.find('"', at + 8) - (at + 8));
            ++data_.fs_conflict.seq;
            changed();
            return;
        }
        if (route == "archive")
            mock_archive(json);
        else if (route == "network")
            mock_network(json);
        else if (route == "unpack")
        {
            FsJob &j = data_.fs_job;
            j = FsJob{};
            j.active = true;
            j.state = "copying";
            j.kind = route;
            j.from = "/data/Downloads";
            j.dest = "/data/Downloads/Sammlung";
            j.items = 1;
            j.current = "Bilder/aufnahme-02.jpg";
            j.percent = 37;
            j.files_total = 128;
            j.files_done = 41;
            j.bytes_total = static_cast<std::uint64_t>(1.29e9);
            j.bytes_done = static_cast<std::uint64_t>(0.48e9);
            j.rate_bps = static_cast<std::uint64_t>(210e6);
            j.eta_s = 4;
        }
        else if (route == "copy" || route == "move")
        {
            FsJob &j = data_.fs_job;
            j = FsJob{};
            j.active = true;
            j.state = "copying";
            j.kind = route;
            j.from = "/mnt/usb0/neu";
            j.dest = "/mnt/ext1";
            j.items = 2;
            j.items_done = 0;
            j.current = "eboot.bin";
            j.percent = 37;
            j.bytes_total = static_cast<std::uint64_t>(3.2e9);
            j.bytes_done = static_cast<std::uint64_t>(1.18e9);
            j.rate_bps = static_cast<std::uint64_t>(82.4e6);
            j.eta_s = 24;
        }
        else if (route == "chmod")
        {
            notice(Notice::Kind::success, "Berechtigungen",
                   json.find("\"recursive\":true") != std::string::npos
                       ? "Rechte gesetzt, dazu f\xC3\xBCr 214 Eintr\xC3\xA4ge darin."
                       : "Rechte gesetzt.");
            // the folder list names the entry and its old rights, as the app's does
            for (const FsEntry &e : data_.fs_list.entries)
                if (e.mode >= 0 && json.find("/" + e.name + "\"") != std::string::npos)
                {
                    char old[8];
                    std::snprintf(old, sizeof(old), "%03o", static_cast<unsigned>(e.mode) & 0777u);
                    data_.fs_list.undo_name = e.name;
                    data_.fs_list.undo_old = old;
                    data_.fs_list.seq = ++fs_seq_;
                }
        }
        else if (route == "chmod/undo")
        {
            data_.fs_list.undo_name.clear();
            data_.fs_list.undo_old.clear();
            data_.fs_list.seq = ++fs_seq_;
            notice(Notice::Kind::success, "Berechtigungen",
                   "Alte Rechte 755 wiederhergestellt, dazu f\xC3\xBCr 214 Eintr\xC3\xA4ge darin.");
        }
        else if (route == "mkdir")
            notice(Notice::Kind::success, "Dateien", "Der Ordner ist angelegt.");
        else if (route == "bookmark" || route == "newfile")
        {
            // {"action":"add|rename|remove","path":…,"label":…} and {"path":folder,"name":…}, as
            // src/fm_bookmarks.inc and handle_newfile answer them
            std::string action, path, label, name;
            if (cJSON *req = cJSON_Parse(json.c_str()))
            {
                const auto text = [&](const char *key)
                {
                    const cJSON *v = cJSON_GetObjectItemCaseSensitive(req, key);
                    return cJSON_IsString(v) && v->valuestring != nullptr
                               ? std::string(v->valuestring)
                               : std::string();
                };
                action = text("action");
                path = text("path");
                label = text("label");
                name = text("name");
                cJSON_Delete(req);
            }
            if (route == "newfile")
                mock_newfile(path, name);
            else
                mock_bookmark(action, path, label);
        }
        else if (route == "payload" || route == "package" || route == "image")
            mock_open(route, json);
        else if (route == "package_install")
            notice(Notice::Kind::success, "Das Paket wird installiert",
                   "Fortschritt: Spiele, Reiter Pakete");
        else if (route == "eject")
        {
            // {"path":"/ntfs0"}: written out and let go at once
            const std::size_t at = json.find("/ntfs");
            const std::string path = at == std::string::npos ? std::string() : json.substr(at, 6);
            data_.fs_places.erase(std::remove_if(data_.fs_places.begin(), data_.fs_places.end(),
                                                 [&](const FsPlace &p) { return p.path == path; }),
                                  data_.fs_places.end());
            notice(Notice::Kind::success, "Ausgeworfen",
                   path.substr(1) + " kann jetzt abgezogen werden.");
        }
        changed();
    }

    void files_delete(const std::vector<std::string> &paths) override
    {
        notice(Notice::Kind::info, "Dateien",
               std::to_string(paths.size()) + " Eintrag/Einträge werden gelöscht.");
        changed();
    }

    void files_view(const std::string &path) override
    {
        FsView &v = data_.fs_view;
        v = FsView{};
        v.seq = ++fs_seq_;
        v.path = path;
        v.text = path == mock_empty_   ? std::string()
                 : !mock_text_.empty() ? mock_text_
                                       : "[general]\nautomount = 1\nscan_interval = 30\nbackport = "
                                         "auto\n\n[paths]\n/mnt/usb0/homebrew\n"
                                         "/mnt/ext1/homebrew\n/data/homebrew\n";
        v.size = v.text.size();
        changed();
    }

    void files_size(const std::string &path) override
    {
        FsSize s;
        s.seq = data_.fs_sizes[path].seq + 1;
        s.bytes = static_cast<std::uint64_t>(41.7e9);
        s.files = 1284;
        data_.fs_sizes[path] = s;
        changed();
    }

    // The search below a folder: the made-up tree walked as the console walks it.
    void files_search(const std::string &path, const std::string &term) override
    {
        FsSearch s;
        s.seq = data_.fs_search.seq + 1;
        s.path = path;
        s.q = term;
        if (term.empty())
        {
            s.state = "cancelled";
            data_.fs_search = std::move(s);
            changed();
            return;
        }
        s.state = "done";
        std::vector<std::string> todo{path};
        while (!todo.empty())
        {
            const std::string dir = todo.back();
            todo.pop_back();
            const auto it = fs_tree_.find(dir);
            if (it == fs_tree_.end())
                continue;
            for (const FsEntry &e : it->second)
            {
                ++s.scanned;
                const std::string full = (dir == "/" ? "" : dir) + "/" + e.name;
                if (fs_name_matches(term, e.name) ||
                    (!e.title.empty() && fs_name_matches(term, e.title)))
                {
                    FsEntry hit = e;
                    hit.full = full;
                    s.hits.push_back(std::move(hit));
                }
                if (e.type == "dir")
                    todo.push_back(full);
            }
        }
        data_.fs_search = std::move(s);
        changed();
    }

    // "Ergebnisse" (20.12.2026): the file manager's jobs as the app's history keeps them, the
    // newest a few minutes old
    void files_results() override
    {
        const std::int64_t now = static_cast<std::int64_t>(std::time(nullptr));
        const auto job = [](std::int64_t t, const char *kind, const char *result, const char *first,
                            int items, const char *from, const char *dest, double gb,
                            std::int64_t ms)
        {
            HistoryEntry e;
            e.t = t;
            e.kind = kind;
            e.result = result;
            e.first = first;
            e.items = items;
            e.title = std::to_string(items) + (items == 1 ? " Eintrag" : " Eintr\xC3\xA4ge");
            e.from = from;
            e.dest = dest;
            e.bytes = static_cast<std::uint64_t>(gb * 1073741824.0);
            e.ms = ms;
            return e;
        };
        FsResults r;
        r.seq = data_.fs_results.seq + 1;
        r.rows.push_back(job(now - 600, "files_copy", "done", "Urlaubsfoto.jpg", 3, "/data/Bilder",
                             "/mnt/usb0/Sicherung", 2.4, 72000));
        HistoryEntry moved = job(now - 1900, "files_move", "done", "etaHEN-2.5C", 12,
                                 "/mnt/usb0/homebrew", "/data/homebrew", 0.86, 4000);
        moved.skipped = 2;
        moved.note = "2 Eintr\xC3\xA4ge gab es im Ziel schon; sie blieben unver\xC3\xA4ndert.";
        r.rows.push_back(moved);
        HistoryEntry failed = job(now - 7300, "files_copy", "failed", "Sammlung.zip", 1,
                                  "/mnt/usb0", "/ntfs0", 0.0, 1000);
        failed.error = "Im Ziel ist nicht genug Platz: gebraucht 244 MB, frei 120 MB.";
        r.rows.push_back(failed);
        r.rows.push_back(job(now - 86400 - 3000, "files_delete", "done", "alt-1.log", 5,
                             "/mnt/usb0/logs", "", 0.31, 800));
        r.rows.push_back(job(now - 86400 - 4000, "files_copy", "cancelled", "Werkzeuge.7z", 1,
                             "/mnt/usb0", "/ntfs0/Programme", 0.0, 9000));
        r.rows.push_back(job(now - 86400 - 8000, "files_move", "done", "Spielstand-Kopien", 1,
                             "/data", "/mnt/usb0/Archiv", 0.82, 22000));
        data_.fs_results = std::move(r);
        changed();
    }

    // "Größte Dateien": walking takes two seconds here; the lists are made up for /data and for
    // anything else
    void files_largest(const std::string &path) override
    {
        if (!path.empty())
        {
            FsLargest l;
            l.loaded = true;
            l.state = "running";
            l.path = path;
            l.files = 96512;
            l.folders = 8904;
            l.elapsed_s = 21;
            l.current = path + "/homebrew/PPSA00001-app/sce_sys";
            largest_at_ = clock_ + 2.0f;
            set_largest(std::move(l));
            return;
        }
        // asked for the state: what the console has (idle before the first walk)
        FsLargest l = data_.fs_largest;
        if (!l.loaded)
        {
            l.loaded = true;
            l.state = "idle";
        }
        set_largest(std::move(l));
    }

    void files_largest_cancel() override
    {
        if (data_.fs_largest.state != "running")
            return;
        FsLargest l;
        l.loaded = true;
        l.state = "cancelled";
        l.path = data_.fs_largest.path;
        l.error = "Abgebrochen.";
        largest_at_ = 0.0f;
        set_largest(std::move(l));
    }

    void files_handoff(const std::string &path, const std::vector<std::string> &names) override
    {
        FsHandoff h;
        h.seq = data_.fs_handoff.seq + 1;
        h.path = path;
        h.names = names;
        h.url = "http://192.168.1.20:8086/#fm=3f9c2a71d0";
        h.svg = invented_qr(11, false);
        data_.fs_handoff = std::move(h);
        changed();
    }

    void set_largest(FsLargest l)
    {
        l.seq = data_.fs_largest.seq + 1;
        data_.fs_largest = std::move(l);
        changed();
    }

    void finish_largest()
    {
        const std::string path = data_.fs_largest.path;
        const bool data = path == "/data";
        FsLargest l;
        l.loaded = true;
        l.state = "done";
        l.path = path;
        l.files = data ? 182340 : 4210;
        l.folders = data ? 8904 : 312;
        l.elapsed_s = data ? 38 : 3;
        l.done_at = static_cast<std::int64_t>(std::time(nullptr));
        const auto row = [&](const char *rel, double gb, int files)
        {
            FsLargestRow r;
            r.path = path + rel;
            r.size = static_cast<std::uint64_t>(gb * 1073741824.0); // as format_bytes counts
            r.files = files;
            return r;
        };
        l.files_top = {row("/Downloads/backup-ntfs.img", 30.0, 0),
                       row("/homebrew/PPSA00001-app.ffpkg", 21.4, 0),
                       row("/Downloads/Beispielspiel.pkg", 6.8, 0),
                       row("/Bilder/aufnahme-01.mp4", 3.9, 0),
                       row("/Kraken-Games/PPSA00002-app.exfat", 3.1, 0),
                       row("/PS5-Sicherung/Sicherung-12-12.tar", 1.8, 0),
                       row("/Bilder/aufnahme-02.mp4", 1.2, 0),
                       row("/Downloads/Sammlung.zip", 0.24, 0)};
        l.dirs_top = {row("/Downloads", 39.8, 1204), row("/homebrew", 28.9, 3120),
                      row("/Bilder", 5.6, 412),      row("/homebrew/PPSA00003", 5.1, 2870),
                      row("/Kraken-Games", 3.1, 1),  row("/homebrew/etaHEN", 2.2, 96),
                      row("/PS5-Sicherung", 1.8, 1), row("/Downloads/Treiber", 0.9, 41)};
        set_largest(std::move(l));
    }

    void files_write(const std::string &path, const std::string &text) override
    {
        FsWrite w;
        w.seq = data_.fs_write.seq + 1;
        w.path = path;
        w.ok = true;
        data_.fs_write = std::move(w);
        mock_text_ = text; // what the next view shows
        if (path == mock_empty_)
            mock_empty_.clear();
        changed();
    }

    // The pictures of /data/Bilder, painted here: a sunset, a screen of the app, both made up.
    void files_picture(const std::string &path, int quarters) override
    {
        FsPicture info;
        info.path = path;
        std::shared_ptr<const PictureRgba> base = file_picture().original(path);
        if (!is_picture_name(path))
            info.error = "Die Datei ist kein lesbares PNG- oder JPEG-Bild.";
        else if (base == nullptr)
        {
            auto made = std::make_shared<PictureRgba>(mock_picture(path));
            base = made;
            file_picture().keep(path, base);
        }
        if (base != nullptr)
        {
            info.width = base->width;
            info.height = base->height;
            const std::string folder = fs_parent_of(path);
            for (const FsEntry &e : fs_tree_[folder])
                if (folder + "/" + e.name == path)
                    info.size = e.size;
            if (file_picture().wanted(path, quarters))
                file_picture().deliver(path, quarters, rotate_rgba(*base, quarters));
        }
        info.seq = data_.fs_picture.seq + 1;
        data_.fs_picture = std::move(info);
        changed();
    }

    static PictureRgba mock_picture(const std::string &path)
    {
        const bool screen = path.find(".png") != std::string::npos;
        PictureRgba p;
        p.width = screen ? 1280 : 1600;
        p.height = screen ? 720 : 1000;
        p.rgba.resize(static_cast<std::size_t>(p.width) * p.height * 4u);
        const auto mix = [](float a, float b, float t) { return a + (b - a) * t; };
        for (int y = 0; y < p.height; ++y)
        {
            const float v = static_cast<float>(y) / static_cast<float>(p.height);
            for (int x = 0; x < p.width; ++x)
            {
                const float u = static_cast<float>(x) / static_cast<float>(p.width);
                float r = 0.0f;
                float g = 0.0f;
                float b = 0.0f;
                if (screen)
                {
                    // a dark page with a bar on the left and three cards
                    r = 0.03f;
                    g = 0.05f;
                    b = 0.12f + 0.08f * v;
                    if (u < 0.18f)
                    {
                        r = 0.05f;
                        g = 0.08f;
                        b = 0.18f;
                    }
                    for (int c = 0; c < 3; ++c)
                    {
                        const float cx = 0.24f + 0.25f * static_cast<float>(c);
                        if (u > cx && u < cx + 0.22f && v > 0.2f && v < 0.62f)
                        {
                            r = 0.11f;
                            g = 0.2f;
                            b = 0.42f + 0.1f * static_cast<float>(c);
                        }
                    }
                    if (v > 0.07f && v < 0.1f && u > 0.24f && u < 0.6f)
                        r = g = b = 0.9f;
                }
                else
                {
                    // sky from blue to orange, a sun, hills in front
                    const float t = std::min(1.0f, v * 1.4f);
                    r = mix(0.16f, 0.98f, t);
                    g = mix(0.22f, 0.55f, t);
                    b = mix(0.52f, 0.28f, t);
                    const float dx = (u - 0.62f) * 1.6f;
                    const float dy = v - 0.55f;
                    if (dx * dx + dy * dy < 0.012f)
                    {
                        r = 1.0f;
                        g = 0.86f;
                        b = 0.5f;
                    }
                    const float hill =
                        0.62f + 0.08f * std::sin(u * 7.0f) + 0.04f * std::sin(u * 19.0f);
                    if (v > hill)
                    {
                        r = 0.08f;
                        g = 0.1f + 0.06f * (1.0f - v);
                        b = 0.16f;
                    }
                }
                std::uint8_t *px = p.rgba.data() + (static_cast<std::size_t>(y) * p.width + x) * 4u;
                px[0] = static_cast<std::uint8_t>(std::clamp(r, 0.0f, 1.0f) * 255.0f);
                px[1] = static_cast<std::uint8_t>(std::clamp(g, 0.0f, 1.0f) * 255.0f);
                px[2] = static_cast<std::uint8_t>(std::clamp(b, 0.0f, 1.0f) * 255.0f);
                px[3] = 255;
            }
        }
        return p;
    }

    // /api/v1/files/network (21.12.2026): without a user the server refuses.
    void mock_network(const std::string &json)
    {
        FsNet n;
        n.request = std::hash<std::string>{}(json);
        std::string old;
        if (cJSON *req = cJSON_Parse(json.c_str()))
        {
            const auto text = [&](const char *key)
            {
                const cJSON *v = cJSON_GetObjectItemCaseSensitive(req, key);
                return cJSON_IsString(v) ? std::string(v->valuestring) : std::string();
            };
            n.action = text("action");
            if (const std::string kind = text("kind"); !kind.empty())
                n.kind = kind;
            n.name = text("name");
            n.server = text("server");
            n.share = text("share");
            n.user = text("user");
            old = text("old");
            cJSON_Delete(req);
        }
        const std::string who = n.action == "save" || n.action == "shares" ? old : n.name;
        std::string gone;
        for (const FsPlace &p : data_.fs_places)
            if (is_net_path(p.path) && net_name_of(p.path) == who)
                gone = p.path;
        n.ok = true;
        if (n.action == "read")
        {
            n.path = gone;
            n.kind = net_kind_of(gone);
            n.server = n.kind == "ftp"   ? "192.168.1.20:2121"
                       : n.kind == "dav" ? "192.168.1.20:5005"
                                         : "192.168.1.20";
            n.share = n.kind == "smb" ? "Spiele" : "/Sicherung";
            n.user = "spieler";
            n.remember = n.has_password = true;
        }
        else if (n.action == "remove")
            std::erase_if(data_.fs_places, [&](const FsPlace &p) { return p.path == gone; });
        else if (n.user.empty() && n.kind == "smb")
        {
            n.ok = false;
            n.code = "smb_login";
            n.error = "Der Server lässt keine Gäste zu. Bitte Benutzer und Kennwort eintragen.";
        }
        else if (n.action == "shares")
            n.shares = {"Spiele", "Filme", "Sicherung"};
        else
        {
            if (n.name.empty())
                n.name = n.server;
            n.path = "/" + n.kind + "/" + n.name;
            fs_tree_[n.path] = fs_tree_["/smb/NAS"];
            std::erase_if(data_.fs_places,
                          [&](const FsPlace &p) { return p.path == gone || p.path == n.path; });
            data_.fs_places.insert(data_.fs_places.end() - 1, mock_share(n.name, n.share, n.kind));
        }
        n.seq = data_.fs_net.seq + 1;
        data_.fs_net = std::move(n);
    }

    static FsPlace mock_share(const std::string &name, const std::string &share,
                              const std::string &kind = "smb")
    {
        FsPlace p;
        const std::string what = kind == "smb" ? "SMB" : kind == "dav" ? "WebDAV" : "FTP";
        p.label = name + " (" + what + (share.empty() ? "" : " · " + share) + ")";
        p.path = "/" + kind + "/" + name;
        p.fs = kind;
        p.read_only_why = kind == "smb" ? kSmbReadOnly : kFtpReadOnly;
        return p;
    }

    // GET /api/v1/files/archive (21.12.2026): the 7z of the demo has a password.
    void mock_archive(const std::string &json)
    {
        FsArchive a;
        bool list = false;
        if (cJSON *req = cJSON_Parse(json.c_str()))
        {
            const cJSON *p = cJSON_GetObjectItemCaseSensitive(req, "path");
            const cJSON *d = cJSON_GetObjectItemCaseSensitive(req, "dest");
            const cJSON *n = cJSON_GetObjectItemCaseSensitive(req, "limit");
            a.path = cJSON_IsString(p) ? p->valuestring : "";
            a.asked = cJSON_IsString(d) ? d->valuestring : "";
            list = cJSON_IsNumber(n) && n->valuedouble > 0;
            cJSON_Delete(req);
        }
        if (data_.fs_job.kind == "unpack")
        {
            // the tour looks at the next archive: the one before is done
            data_.fs_job.active = false;
            data_.fs_job.state = "done";
            data_.fs_job.finished_ago_s = 1;
            data_.fs_job.note = "Das Archiv wurde gelöscht.";
        }
        const std::size_t dot = a.path.find_last_of('.');
        a.dest = a.asked.empty() ? a.path.substr(0, dot) : a.asked;
        a.files = 128;
        a.folders = 12;
        a.total = 141;
        a.bytes = static_cast<std::uint64_t>(1.29e9);
        a.packed = static_cast<std::uint64_t>(2.56e8);
        a.free_bytes = static_cast<std::uint64_t>(247e9);
        a.can_unpack = a.path.rfind(".7z") == std::string::npos;
        if (!a.can_unpack)
            a.why = "Das Archiv ist mit einem Kennwort geschützt. Solche Archive entpackt die App "
                    "nicht.";
        if (list)
        {
            const auto add = [&a](const char *name, const char *type, double size)
            { a.entries.push_back({name, type, static_cast<std::uint64_t>(size)}); };
            add("Bilder", "dir", 0);
            for (int i = 1; i < 30; ++i)
                add(("Bilder/aufnahme-" + std::to_string(i) + ".jpg").c_str(), "file", 2.9e6 + i);
            add("Musik/titel.flac", "file", 3.1e7);
            add("liesmich.txt", "file", 0);
            add("verweis", "link", 0);
        }
        a.seq = data_.fs_archive.seq + 1;
        data_.fs_archive = std::move(a);
    }

    // POST /api/v1/files/newfile: an empty file, or the name is taken.
    // What a file is for (21.12.2026), as HttpSource::open_file answers.
    void mock_open(const std::string &what, const std::string &json)
    {
        FsOpen o;
        o.kind = what;
        o.ok = true;
        std::string action;
        bool replace = false;
        if (cJSON *req = cJSON_Parse(json.c_str()))
        {
            const cJSON *p = cJSON_GetObjectItemCaseSensitive(req, "path");
            const cJSON *a = cJSON_GetObjectItemCaseSensitive(req, "action");
            o.path = cJSON_IsString(p) ? p->valuestring : "";
            action = cJSON_IsString(a) ? a->valuestring : "";
            replace = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(req, "replace"));
            cJSON_Delete(req);
        }
        const std::string name = o.path.substr(o.path.find_last_of('/') + 1);
        if (what == "image" && action == "close")
        {
            std::erase_if(data_.fs_places, [&](const FsPlace &p) { return p.path == o.path; });
            return;
        }
        if (what == "payload" && action == "start")
        {
            notice(Notice::Kind::success, "„" + name + "“ gestartet",
                   "An den ELF-Loader gesendet.");
            return;
        }
        if (what == "payload" && !replace)
        {
            o.ok = false;
            o.code = "exists";
        }
        else if (what == "payload")
            notice(Notice::Kind::success, "„" + name + "“ ersetzt");
        else if (what == "image")
        {
            if (!data_.fs_job.active)
                data_.fs_job = FsJob{};
            FsPlace p;
            p.label = "Abbild: " + name;
            p.path = o.place = "/ntfs7";
            p.fs = "ntfs";
            p.image = true;
            p.read_only_why = "Ein Abbild wird nur gelesen.";
            std::erase_if(data_.fs_places, [&](const FsPlace &x) { return x.path == p.path; });
            data_.fs_places.push_back(p);
            fs_tree_["/ntfs7"] = fs_tree_["/ntfs0"];
        }
        else
        {
            o.id = "0123456789abcdef";
            o.name = "Lantern Pass";
            o.title_id = "PPSA00001";
            o.version = "01.000.000";
            o.type = "base";
            o.plat = 5;
            o.size = static_cast<std::uint64_t>(6.8e9);
            o.installed = 1;
            o.installed_version = "01.000.000";
            o.can_install = true;
        }
        o.seq = data_.fs_open.seq + 1;
        data_.fs_open = std::move(o);
    }

    void mock_newfile(const std::string &folder, const std::string &name)
    {
        FsMade m;
        m.folder = folder;
        m.name = name;
        std::vector<FsEntry> &list = fs_tree_[folder];
        const auto taken = std::find_if(list.begin(), list.end(),
                                        [&](const FsEntry &e) { return e.name == name; });
        if (taken != list.end())
            m.error = taken->type == "dir" ? "Einen Ordner dieses Namens gibt es hier schon."
                                           : "Eine Datei dieses Namens gibt es hier schon.";
        else
        {
            FsEntry e;
            e.name = name;
            e.type = "file";
            e.mtime = 1793275200;
            e.mode = 0644;
            e.writable = true;
            list.push_back(e);
            m.path = folder == "/" ? "/" + name : folder + "/" + name;
            mock_text_.clear();
            mock_empty_ = m.path; // the editor opens it empty
        }
        m.seq = data_.fs_made.seq + 1;
        data_.fs_made = std::move(m);
        if (data_.fs_made.error.empty() && data_.fs_list.path == folder)
            files_open(folder);
    }

    // POST /api/v1/files/bookmark: the whole list back, as the app answers.
    void mock_bookmark(const std::string &action, const std::string &path, const std::string &label)
    {
        std::vector<FsBookmark> &list = data_.fs_bookmarks;
        const auto at = std::find_if(list.begin(), list.end(),
                                     [&](const FsBookmark &b) { return b.path == path; });
        if (action == "add" && at == list.end())
        {
            FsBookmark b;
            b.path = path;
            b.label = !label.empty() ? label
                      : path == "/"  ? "/"
                                     : path.substr(path.find_last_of('/') + 1);
            list.push_back(b);
        }
        else if (action == "rename" && at != list.end())
            at->label = label;
        else if (action == "remove" && at != list.end())
            list.erase(at);
    }

    void fan_trace_save() override
    {
        notice(Notice::Kind::success, "Regelaufzeichnung",
               "Regelaufzeichnung gespeichert: "
               "/data/PS5-Cooling-Center/regelaufzeichnung-20261116-141500.csv");
    }

    // 22 hours of the long-term history: a quiet evening, two hours of a game in the night with
    // the hottest minute at 81 °C, and the console asleep for about three hours (the gap).
    void fill_long_history()
    {
        LongHistory &h = data_.long_history;
        h = LongHistory();
        h.loaded = true;
        const std::int64_t start = 1796630400000; // 07.12.2026, 08:00 UTC
        for (int m = 0; m < 22 * 60; ++m)
        {
            if (m >= 600 && m < 780)
                continue; // asleep
            const bool game = m >= 840 && m < 960;
            const double wave = std::sin(m * 0.05) * 2.0 + std::sin(m * 0.013) * 3.0;
            int cpu = static_cast<int>(std::lround((game ? 74.0 : 61.0) + wave));
            if (m == 905)
                cpu = 81;
            const int soc = cpu - 5 + (m % 7 == 0 ? 1 : 0);
            h.t_ms.push_back(start + static_cast<std::int64_t>(m) * 60000);
            h.cpu_c.push_back(cpu);
            h.soc_c.push_back(soc);
            h.fan_pct.push_back(game ? 52 + m % 9 : 30 + m % 6);
            h.peak_cpu = std::max(h.peak_cpu, cpu);
            h.peak_soc = std::max(h.peak_soc, soc);
            h.peak_fan = std::max(h.peak_fan, h.fan_pct.back());
            if (cpu == h.peak_cpu)
                h.peak_cpu_at_ms = h.t_ms.back();
        }
    }

    // The curve of the balanced profile at a target of 66 °C and a limit of 85 °C, as the app
    // computes it (fan.c band_duty).
    void fill_fan_curve()
    {
        FanCurve &c = data_.fan_curve;
        c.loaded = true;
        c.automatic = true;
        c.profile = "balanced";
        c.target_c = 66;
        c.safety_c = 85;
        c.cap_pct = 100;
        c.now_c = 68.9f;
        c.fan_pct = 41;
        for (int t = 52; t <= 85; ++t)
        {
            const int t100 = t * 100;
            const int start = 6600, top = 1000 * 7 / 4 * 1;
            int w = 0;
            if (t100 <= start - 1000)
                w = 0;
            else if (t100 < start)
                w = 23 + (33 - 23) * (t100 - (start - 1000)) / 1000;
            else if (t100 >= start + top)
                w = 100;
            else
                w = 33 + (100 - 33) * (t100 - start) / top;
            c.temps.push_back(t);
            c.wish.push_back(w);
        }
    }

    void playtime_reset() override
    {
        data_.playtime.sessions.clear();
        data_.playtime.total = 0;
        notice(Notice::Kind::success, "Spielzeit", "Der Verlauf ist gelöscht.");
        changed();
    }

    void saves_post(const std::string &route, const std::string &json) override
    {
        if (route == "auto")
        {
            // as the app: each field that is sent changes, the rest stays
            SaveAuto &a = data_.saves.automatic;
            if (json.find("\"enabled\":true") != std::string::npos)
                a.enabled = true;
            if (json.find("\"enabled\":false") != std::string::npos)
                a.enabled = false;
            if (const std::size_t t = json.find("\"target\":\""); t != std::string::npos)
                a.target = json.substr(t + 10, json.find('"', t + 10) - t - 10);
            if (const std::size_t k = json.find("\"keep\":"); k != std::string::npos)
                a.keep = std::atoi(json.c_str() + k + 7);
            changed();
            return;
        }
        if (route == "export/delete")
        {
            // as the app: only the file of that name on that drive (the mount is part of the
            // request)
            auto &z = data_.saves.zips;
            z.erase(std::remove_if(z.begin(), z.end(),
                                   [&](const SaveZip &x)
                                   {
                                       return json.find("\"name\":\"" + x.name + "\"") !=
                                                  std::string::npos &&
                                              json.find("\"mount\":\"" + x.mount + "\"") !=
                                                  std::string::npos;
                                   }),
                    z.end());
            data_.saves.plan = SaveImportPlan{};
            notice(Notice::Kind::success, "Spielstände", "Die ZIP-Datei ist gelöscht.");
            changed();
            return;
        }
        if (route == "import/plan")
        {
            // what the ZIP is: the third one is a save of the newer layout, the last one is no save
            // this console can take
            const auto field = [&](const char *key)
            {
                const std::string k = std::string("\"") + key + "\":\"";
                const std::size_t a = json.find(k);
                if (a == std::string::npos)
                    return std::string();
                const std::size_t b = json.find('"', a + k.size());
                return json.substr(a + k.size(), b == std::string::npos ? 0 : b - a - k.size());
            };
            SaveImportPlan p;
            p.key = field("from") + "|" + field("name");
            p.ready = true;
            const std::string name = field("name");
            p.title_id = name.substr(0, 9);
            p.platform = p.title_id.rfind("CUSA", 0) == 0 ? "PS4" : "PS5";
            p.slot =
                name.size() > 11 && name[9] == '_' ? name.substr(10, name.find('_', 10) - 10) : "";
            p.title_name = p.title_id == "PPSA01325"   ? "Lantern Pass"
                           : p.title_id == "CUSA18842" ? "Iron Tide"
                                                       : "Arcade Game Zone";
            p.files = 3;
            p.bytes = 1051532;
            p.image_bytes = 3145728;
            p.converted = p.title_id == "PPSA19015";
            p.importable = p.title_id != "PPSA07777";
            if (!p.importable)
                p.why = "Dieser Spielstand hat ein Abbildformat, das die App nicht anlegen kann.";
            p.users = {{"10000001", "Mira", true, p.title_id == "PPSA01325"},
                       {"10000002", "Jonas", false, false}};
            p.answer = ++save_plan_answers_;
            data_.saves.plan = std::move(p);
            changed();
            return;
        }
        SaveJob &j = data_.saves.job;
        if (route == "cancel" && j.active && j.parts > 1)
        {
            // a job of several games stopped: the games before stay done, and the card says so
            j.active = j.can_cancel = false;
            j.state = "cancelled";
            j.finished_ago_s = 0;
            if (j.part > 1)
                j.error = "Fertig sind " + std::to_string(j.part - 1) + " von " +
                          std::to_string(j.parts) +
                          (j.kind == "export"
                               ? " Spielen; die ZIP-Dateien fertiger Spiele bleiben liegen."
                               : " Spielen; die übrigen sind unverändert.");
            changed();
            return;
        }
        j = SaveJob{};
        sv_ids_.clear();
        j.active = j.can_cancel = route != "cancel";
        j.kind = route;
        j.state = route == "cancel" ? "cancelled" : "copying";
        j.phase = route == "verify" ? "Sicherung prüfen" : "Spielstände kopieren und prüfen";
        j.percent = 42;
        j.files_done = 17;
        j.files_total = 40;
        j.current = "CUSA18842/savedata0/sce_sys/param.sfo";
        j.elapsed_s = 12;
        // several games in one job: the first of them is under way
        const std::size_t list = json.find("\"titles\":[");
        if (list != std::string::npos)
        {
            const std::size_t end = json.find(']', list);
            j.part = 1;
            j.parts =
                static_cast<int>(std::count(json.begin() + static_cast<std::ptrdiff_t>(list),
                                            end == std::string::npos
                                                ? json.end()
                                                : json.begin() + static_cast<std::ptrdiff_t>(end),
                                            '"')) /
                    2 -
                1; // the quotes of the key itself
            // "uid/TITLEID": the titles in their order, the first one is under way
            for (std::size_t at = json.find('/', list);
                 at != std::string::npos && (end == std::string::npos || at < end) &&
                 at + 10 <= json.size();
                 at = json.find('/', at + 1))
                sv_ids_.push_back(json.substr(at + 1, 9));
            if (!sv_ids_.empty())
                j.part_title = sv_ids_.front();
            sv_left_ = 2.0f;
        }
        changed();
    }

    // A job of several games (PC preview): each game takes two seconds, then the job is done. The
    // second game of a restore leaves a note, as the console's does.
    void tick_saves(float dt)
    {
        SaveJob &j = data_.saves.job;
        if (!j.active || j.parts < 2 || (sv_left_ -= dt) > 0.0f)
            return;
        sv_left_ = 2.0f;
        if (j.part < j.parts)
        {
            ++j.part;
            if (static_cast<std::size_t>(j.part) <= sv_ids_.size())
                j.part_title = sv_ids_[static_cast<std::size_t>(j.part) - 1];
            j.percent = 8;
            j.files_done = 3;
            changed();
            return;
        }
        j.active = j.can_cancel = false;
        j.state = "done";
        j.percent = 100;
        j.finished_ago_s = 0;
        if (j.kind == "restore" && sv_ids_.size() > 1)
            j.note = "[" + sv_ids_[1] +
                     "] 2 Datei(en), die es in der Sicherung nicht gab, wurden entfernt; sie "
                     "liegen in der Sicherung vor dem Zurückspielen.";
        changed();
    }

    void backup_delete(const std::string &path) override
    {
        auto &b = data_.game_backups.backups;
        b.erase(
            std::remove_if(b.begin(), b.end(), [&](const GameBackup &x) { return x.path == path; }),
            b.end());
        notice(Notice::Kind::info, "Sicherung", "Die Sicherung wird gelöscht.");
        changed();
    }

    void usb_eject_rearm() override
    {
        data_.usb_eject.blocked = false;
        data_.usb_eject.available = true;
        notice(Notice::Kind::success, "Auswerfen", "Das Auswerfen ist wieder erlaubt.");
        changed();
    }

    void usb_eject(const std::string &mount) override
    {
        UsbEject &e = data_.usb_eject;
        e.running = true;
        e.state = "running";
        e.mount = mount;
        e.message =
            "usb0 wird ausgeworfen … Bitte noch nicht abziehen, bis „ausgeworfen“ erscheint.";
        eject_at_ = clock_ + 1.5f;
        changed();
    }

    void disc_post(const std::string &route, const std::string &json) override
    {
        const auto has = [&](const char *text) { return json.find(text) != std::string::npos; };
        DiscState &d = data_.disc;
        DumpState &m = data_.dump;
        std::string msg;
        if (route == "disc")
        {
            if (has("\"enable\""))
                d.enabled = true;
            else if (has("\"disable\""))
                d.enabled = false;
            else if (has("\"settings\""))
                d.auto_dump = has("\"auto_dump\":true");
            else if (has("\"dump\""))
            {
                d.job_state = "running";
                d.job_name = d.name;
                d.job_total = static_cast<double>(d.image_bytes);
                d.job_done = d.job_total * 0.3;
                d.job_eta_s = 240;
                msg = "Das Abbild wird angelegt.";
            }
            else if (has("\"cancel\""))
                d.job_state = "cancelled";
        }
        else if (route == "dump")
        {
            if (has("\"start\"") || has("\"dlc_only\""))
            {
                m.job = DumpJob{};
                m.job.state = "running";
                m.job.active = true;
                m.job.verify = m.settings.verify;
                m.job.name = "Lantern Pass";
                m.job.title_id = "PPSA03860";
                m.job.stage = "Kopieren";
                m.job.kind = has("\"dlc_only\"") ? "dlc" : "game";
                m.job.drive = "usb0";
                m.job.dest = m.settings.subdir;
                m.job.folder = "PPSA03860_Lantern_Pass";
                m.job.total_bytes = 18.5e9;
                m.job.done_bytes = 6.1e9;
                m.job.rate = 92e6;
                m.job.eta_s = 135;
                msg = "Der Dump hat begonnen.";
            }
            else if (has("\"cancel\""))
            {
                m.job.active = false;
                m.job.state = "cancelled";
            }
            else if (has("\"queue_add\""))
            {
                DumpQueueItem i;
                i.id = has("CUSA12100") ? "CUSA12100" : "PPSA03860";
                i.name = i.id == "CUSA12100" ? "Pixel Garden" : "Lantern Pass";
                i.state = "pending";
                i.disc_out = i.id == "CUSA12100";
                m.queue.items.push_back(i);
                msg = "In die Warteschlange gelegt.";
            }
            else if (has("\"queue_remove\""))
            {
                for (std::size_t i = 0; i < m.queue.items.size(); ++i)
                {
                    if (has(("\"" + m.queue.items[i].id + "\"").c_str()))
                    {
                        m.queue.items.erase(m.queue.items.begin() + static_cast<std::ptrdiff_t>(i));
                        break;
                    }
                }
            }
            else if (has("\"queue_set\""))
            {
                // the app's rule: options of its own, or none ("reset") and the dump settings
                for (DumpQueueItem &q : m.queue.items)
                {
                    if (!has(("\"" + q.id + "\"").c_str()))
                        continue;
                    q.custom = !has("\"reset\":true");
                    q.decrypt = q.custom ? has("\"decrypt\":true") : m.settings.decrypt;
                    q.fself = q.decrypt && (q.custom ? has("\"fself\":true") : m.settings.fself);
                    q.backport =
                        q.decrypt && (q.custom ? has("\"backport\":true") : m.settings.backport);
                    if (const std::size_t k = json.find("\"ps4_split\":");
                        q.custom && k != std::string::npos)
                        q.ps4_split = std::atoi(json.c_str() + k + 12);
                    else if (!q.custom)
                        q.ps4_split = m.settings.ps4_split;
                }
                msg = "Gespeichert.";
            }
            else if (has("\"queue_clear\""))
                m.queue.items.clear();
            else if (has("\"queue_start\""))
            {
                m.queue.active = !m.queue.items.empty();
                m.queue.current = 0;
            }
            else if (has("\"queue_stop\""))
                m.queue.active = false;
            else if (has("\"settings\""))
            {
                m.settings.verify = has("\"verify\":true");
                m.settings.decrypt = has("\"decrypt\":true");
                m.settings.fself = has("\"fself\":true");
                m.settings.backport = has("\"backport\":true");
            }
            else if (has("\"queue_settings\""))
                m.queue.replace = has("\"replace\":true");
        }
        else if (route == "dumps/delete" && !data_.dumps.dumps.empty())
        {
            data_.dumps.dumps.erase(data_.dumps.dumps.begin());
            msg = "Der Dump ist gelöscht.";
        }
        if (!msg.empty())
            notice(Notice::Kind::success, route == "disc" ? "Laufwerk" : "Dump", msg);
        changed();
    }

    void set_backdrop(const std::string &area, BackdropMode mode) override
    {
        for (BackdropSetting &b : data_.backdrops)
        {
            if (b.id != area)
                continue;
            if (mode == BackdropMode::custom && !b.custom)
            {
                notice(Notice::Kind::error, "Kein eigenes Bild",
                       "Öffne zuerst die Browser-App aus dieser App (Options → Weboberfläche im "
                       "Browser öffnen) und lade es dort hoch: System → Hintergründe der "
                       "Vollbild-App.");
                changed();
                return;
            }
            b.mode = mode;
        }
        backdrops().apply(data_.backdrops);
        changed();
    }

    void quit_app() override
    {
        notice(Notice::Kind::info, "Beenden", "In der Vorschau am PC gibt es nichts zu beenden.");
    }

    // The update as the app runs it (selfupdate.c), quicker: a search finds v2.16.0 and three older
    // copies of the app (selfcopies.c), an install loads the three files, checks them and
    // "restarts"; the new version then replaces the copies chosen with the update.
    void selfupdate_action(const std::string &action) override
    {
        SelfUpdate &u = data_.selfupdate;
        if (action == "ask")
            ++u.ask_round;
        else if (action == "check")
        {
            u.checking = true;
            su_left_ = 1.0f;
        }
        else if (action == "later")
            u.dismissed = true;
        else if (action == "cancel")
        {
            u.state = "cancelled";
            u.message = "Abgebrochen.";
        }
        else if (action == "install" && u.newer)
        {
            // without a choice (an older page): the new version asks about the copies itself
            su_choice_given_ = false;
            su_choice_.clear();
            u.state = "downloading";
            u.done = 0.0;
            u.total = 0.0;
            for (const SelfUpdateFile &f : u.files)
                u.total += f.install ? f.size : 0.0;
            u.file = u.files.empty() ? "" : u.files.front().name;
            notice(Notice::Kind::success, "Aktualisierung", "Die Aktualisierung läuft.");
        }
        changed();
    }

    // The older copies: "install" with the chosen ones, "copies_replace" now, "copies_skip".
    void selfupdate_copies(const std::string &action, const std::vector<std::string> &ids,
                           const std::vector<std::string> &skip) override
    {
        SelfUpdate &u = data_.selfupdate;
        if (action == "install")
        {
            selfupdate_action("install");
            su_choice_given_ = true;
            su_choice_ = ids;
            return;
        }
        if (action == "copies_skip")
        {
            // the copies shown stay (none named: all of them), as in selfupdate.c
            for (SelfCopy &c : u.copies)
                if (ids.empty() || std::find(ids.begin(), ids.end(), c.id) != ids.end())
                    c.declined = true;
            u.copies_pending = false;
            notice(Notice::Kind::success, "Aktualisierung",
                   "Die älteren Kopien bleiben, wie sie sind.");
        }
        else if (action == "copies_replace" && !ids.empty())
        {
            for (SelfCopy &c : u.copies)
                if (std::find(skip.begin(), skip.end(), c.id) != skip.end())
                    c.declined = true;
            start_copies_job(ids, 0.0f);
            notice(Notice::Kind::success, "Aktualisierung", "Ersetzt die älteren Kopien der App …");
        }
        changed();
    }

    // The copies a check finds: a stick with the autoloader, the console's own folder, the Payload
    // Manager's copy that was added there by hand (invented).
    void fill_copies(SelfUpdate &u)
    {
        u.copies.clear();
        SelfCopy usb;
        usb.id = "/mnt/usb0/ps5_autoloader/PS5_Cooling_System_Center_v2.15.2.elf";
        usb.kind = "autoloader";
        usb.place = "USB-Stick usb0";
        usb.dir = "/mnt/usb0/ps5_autoloader";
        usb.name = "PS5_Cooling_System_Center_v2.15.2.elf";
        usb.version = "2.15.2";
        usb.line = 2;
        usb.rename = true;
        usb.new_name = "PS5_Cooling_System_Center_v" + u.latest + ".elf";
        u.copies.push_back(usb);
        SelfCopy data;
        data.id = "/data/ps5_autoloader/cooling.elf";
        data.kind = "autoloader";
        data.place = "Daten der Konsole";
        data.dir = "/data/ps5_autoloader";
        data.name = "cooling.elf";
        data.version = "2.14.0";
        data.line = 3;
        data.new_name = "cooling.elf";
        u.copies.push_back(data);
        SelfCopy pm;
        pm.id = "pldmgr:local/ps5_cooling_system_center";
        pm.kind = "pldmgr";
        pm.place = "Payload Manager";
        pm.name = "PS5_Cooling_System_Center_v2.10.0.elf";
        pm.version = "2.10.0";
        pm.line = 9;
        pm.slot = "local/ps5_cooling_system_center";
        pm.local = true;
        u.copies.push_back(pm);
        u.copies_target = u.latest;
        u.self_size = 26903584.0;
    }

    void start_copies_job(const std::vector<std::string> &ids, float wait)
    {
        SelfUpdate &u = data_.selfupdate;
        cj_ids_ = ids;
        cj_step_ = 0;
        cj_left_ = wait;
        u.copies_pending = false;
        u.copies_job.state = "running";
        u.copies_job.text = "Ersetzt gleich die älteren Kopien …";
        u.copies_job.done = 0.0;
        u.copies_job.total = 0.0;
    }

    // Steps: the wait after the start, the app's own file from GitHub, the Payload Manager. Its
    // first try finds it busy, so the one copy stays and the app asks about it.
    void tick_copies(float dt)
    {
        SelfUpdate &u = data_.selfupdate;
        SelfCopiesJob &j = u.copies_job;
        if (j.state != "running")
            return;
        const auto chosen = [&](const SelfCopy &c)
        { return std::find(cj_ids_.begin(), cj_ids_.end(), c.id) != cj_ids_.end(); };
        bool folders = false;
        bool manager = false;
        for (const SelfCopy &c : u.copies)
        {
            folders = folders || (chosen(c) && c.kind != "pldmgr");
            manager = manager || (chosen(c) && c.kind == "pldmgr");
        }
        if (cj_step_ == 0 && (cj_left_ -= dt) <= 0.0f)
        {
            cj_step_ = folders ? 1 : 2;
            j.text = folders ? "Lädt PS5_Cooling_System_Center_v" + u.current + ".elf von GitHub …"
                             : "Payload Manager lädt v" + u.current + " …";
            j.total = folders ? u.self_size : 0.0;
            j.done = 0.0;
            cj_left_ = folders ? 3.0f : 1.5f;
        }
        else if (cj_step_ == 1)
        {
            j.done = std::min(j.total, j.done + j.total * dt / 3.0);
            if ((cj_left_ -= dt) <= 0.0f)
            {
                cj_step_ = manager ? 2 : 3;
                j.text = "Payload Manager lädt v" + u.current + " …";
                j.total = 0.0;
                cj_left_ = manager ? 1.5f : 0.0f;
            }
        }
        else if (cj_step_ == 2 && (cj_left_ -= dt) <= 0.0f)
            cj_step_ = 3;
        if (cj_step_ != 3)
        {
            changed();
            return;
        }
        std::string done;
        std::string failed;
        std::vector<SelfCopy> left;
        for (const SelfCopy &c : u.copies)
        {
            if (!chosen(c))
            {
                left.push_back(c);
                continue;
            }
            if (c.kind == "pldmgr" && !pm_tried_)
            {
                pm_tried_ = true;
                failed +=
                    std::string(failed.empty() ? "" : " \xC2\xB7 ") + "Nicht ersetzt: " + c.place +
                    " (Der Payload Manager ist gerade mit einer anderen Installation beschäftigt.)";
                left.push_back(c);
                continue;
            }
            done += std::string(done.empty() ? "" : " \xC2\xB7 ") + c.place +
                    (c.kind != "pldmgr" && c.rename ? " (jetzt " + c.new_name + ")" : "");
        }
        u.copies = left;
        j.message = done.empty()
                        ? failed
                        : "Ersetzt: " + done + (failed.empty() ? "" : " \xC2\xB7 " + failed);
        j.state = failed.empty() ? "done" : "failed";
        j.text.clear();
        j.seq += 1.0;
        j.at = 1765190000.0 + static_cast<double>(clock_);
        u.copies_target = u.current;
        u.copies_pending = false;
        for (const SelfCopy &c : u.copies)
            u.copies_pending = u.copies_pending || !c.declined;
        changed();
    }

    void tick_selfupdate(float dt)
    {
        SelfUpdate &u = data_.selfupdate;
        tick_copies(dt);
        if (u.checking && (su_left_ -= dt) <= 0.0f)
        {
            u.checking = false;
            u.latest = "2.16.0";
            u.newer = true;
            u.dismissed = false;
            u.checked_at += 60.0;
            fill_copies(u);
            u.files = {{"PS5_Cooling_System_Center_v2.16.0.elf", "app", 26903584.0, true},
                       {"FAKE86921.zip", "tile_fullscreen", 83812352.0, true},
                       {"FAKE86922.zip", "tile_browser", 45704806.0, true}};
            u.highlights_de = {
                "Lüfterkurve je Spiel: die App merkt sich die Einstellung für jedes Spiel.",
                "Schnellere Suche im Dateimanager, auch auf USB-Laufwerken.",
                "Die Kühlungsseite zeigt die Temperatur der letzten Stunde."};
            u.highlights_en = {"Fan curve per game: the app remembers the setting for every game.",
                               "Faster search in the file manager, also on USB drives.",
                               "The cooling page shows the temperature of the last hour."};
            changed();
        }
        if (u.state == "downloading")
        {
            u.done = std::min(u.total, u.done + u.total * dt / 4.0);
            if (u.done >= u.total)
            {
                u.state = "checking_files";
                su_left_ = 1.0f;
            }
            changed();
        }
        else if ((u.state == "checking_files" || u.state == "installing" ||
                  u.state == "restarting") &&
                 (su_left_ -= dt) <= 0.0f)
        {
            if (u.state == "checking_files")
                u.state = "installing";
            else if (u.state == "installing")
            {
                u.state = "restarting";
                u.message = "Die neue Version startet …";
            }
            else
            {
                u.state = "done";
                u.current = u.latest;
                data_.app_version = u.latest;
                u.newer = false;
                u.message.clear();
                // the new version: the copies chosen with the update about 20 s after its start
                // (here 2 s), none chosen: it asks nothing; no choice: it asks
                if (su_choice_given_ && !su_choice_.empty())
                    start_copies_job(su_choice_, 2.0f);
                else if (su_choice_given_)
                    for (SelfCopy &c : u.copies)
                        c.declined = true;
                else
                    u.copies_pending = !u.copies.empty();
                u.copies_target = u.current;
            }
            su_left_ = 1.0f;
            changed();
        }
    }

    void debug_cycle_link() override
    {
        switch (data_.link)
        {
        case Link::online:
            data_.link = Link::starting;
            data_.link_detail = "Die App wird gestartet (ELF an Port 9021 gesendet) …";
            break;
        case Link::starting:
            data_.link = Link::failed;
            data_.link_detail = "127.0.0.1:8086 antwortet nach 30 s nicht.";
            break;
        case Link::failed:
            data_.link = Link::online;
            data_.link_detail.clear();
            break;
        }
        changed();
    }

  private:
    struct MockDrive
    {
        const char *mount, *label, *fs;
        double free_gb;
    };
    // One of each case the dialogs know: too little room, the source's own drive, a good one,
    // FAT32.
    // Labels as the console app names its drives (sysinfo.c): usb0, usb1 like the console itself.
    static constexpr MockDrive kDrives[] = {{"/data", "Interne SSD", "ufs", 24.0},
                                            {"/mnt/usb0", "usb0", "exfatfs", 1210.0},
                                            {"/mnt/ext0", "M.2-Erweiterung", "exfatfs", 640.0},
                                            {"/mnt/usb1", "usb1", "msdosfs", 59.0}};

    // Every plan goes through JSON and ps5cc/plans.cpp, as the console app's answers do.
    PlanReply make_plan(Tool tool, const std::string &id) const
    {
        PlanReply reply;
        reply.tool = tool;
        reply.id = id;
        const Game *g = find(id);
        if (g == nullptr)
        {
            reply.error = "Das Spiel ist nicht in der Liste.";
            return reply;
        }
        const double size = static_cast<double>(g->size_bytes);
        const double largest = std::min(size, 6.2e9);
        const bool folder = g->format == "folder";
        const bool running = g->id == data_.status.game_id;
        const std::string leaf = folder ? g->id : g->id + "." + g->format;
        cJSON *root = cJSON_CreateObject();
        cJSON_AddBoolToObject(root, "ok", 1);
        cJSON_AddStringToObject(
            root, tool == Tool::erase || tool >= Tool::image_unpack ? "id" : "title_id",
            g->id.c_str());
        cJSON_AddStringToObject(root, "name", g->name.c_str());
        cJSON_AddBoolToObject(root, "running", running);
        const auto job_active = [this](JobKind kind)
        { return data_.jobs[static_cast<std::size_t>(kind)].active; };
        const auto drive_base = [&](cJSON *d, const MockDrive &m)
        {
            cJSON_AddStringToObject(d, "mount", m.mount);
            cJSON_AddStringToObject(d, "label", m.label);
            cJSON_AddStringToObject(d, "base", m.mount);
            cJSON_AddStringToObject(d, "fs", m.fs);
            cJSON_AddNumberToObject(d, "free_bytes", m.free_gb * 1e9);
            cJSON_AddBoolToObject(d, "source_here",
                                  g->path.rfind(std::string(m.mount) + "/", 0) == 0);
        };
        const auto fat32 = [](const MockDrive &m, double file)
        { return std::string(m.fs) == "msdosfs" && file > 4.29e9; };
        switch (tool)
        {
        case Tool::copy:
        {
            cJSON_AddStringToObject(root, "source", g->path.c_str());
            cJSON_AddStringToObject(root, "kind", folder ? "folder" : "file");
            cJSON_AddNumberToObject(root, "size_bytes", size);
            cJSON_AddNumberToObject(root, "files", folder ? 2312 : 1);
            cJSON_AddNumberToObject(root, "largest_bytes", largest);
            cJSON_AddNumberToObject(root, "skipped", 0);
            cJSON_AddBoolToObject(root, "busy", job_active(JobKind::copy));
            // The preview starts every kind beside the others; the console app keeps copy and
            // convert apart.
            cJSON_AddBoolToObject(root, "other_busy", 0);
            cJSON *targets = cJSON_AddArrayToObject(root, "targets");
            for (const MockDrive &m : kDrives)
            {
                cJSON *d = cJSON_CreateObject();
                drive_base(d, m);
                cJSON_AddBoolToObject(d, "fat32_too_big", fat32(m, largest));
                cJSON_AddBoolToObject(d, "enough_space", m.free_gb * 1e9 >= size);
                for (int mode = 0; mode < kModes; ++mode)
                {
                    cJSON *o = cJSON_AddObjectToObject(d, kModeKeys[mode]);
                    const std::string path = std::string(m.mount) +
                                             (mode == kModeHomebrew ? "/homebrew/"
                                              : mode == kModeKraken ? "/Kraken-Games/"
                                                                    : "/PS5-Sicherung/Spiele/") +
                                             leaf;
                    const bool leftover = mode == 1 && std::string(m.mount) == "/mnt/ext0";
                    cJSON_AddStringToObject(o, "path", path.c_str());
                    cJSON_AddBoolToObject(o, "exists", path == g->path);
                    cJSON_AddBoolToObject(o, "unfinished", leftover);
                    cJSON_AddNumberToObject(o, "unfinished_bytes", leftover ? 2.1e9 : 0.0);
                    cJSON_AddBoolToObject(o, "enough_space", m.free_gb * 1e9 >= size);
                    cJSON_AddBoolToObject(o, "path_too_long", 0);
                }
                cJSON_AddItemToArray(targets, d);
            }
            break;
        }
        case Tool::convert:
        {
            const bool ps4 = g->platform == "PS4" && folder;
            const double raw = size * 1.02;
            const double ffpkg = folder ? size * 1.04 : 0.0;
            cJSON_AddStringToObject(root, "source", g->path.c_str());
            cJSON_AddStringToObject(root, "kind", folder ? "folder" : "file");
            cJSON_AddBoolToObject(root, "ps4", ps4);
            cJSON_AddStringToObject(root, "stem", g->id.c_str());
            cJSON_AddStringToObject(root, "version", g->version.c_str());
            cJSON_AddNumberToObject(root, "raw_bytes", raw);
            cJSON *risk = cJSON_AddObjectToObject(root, "stream_risk");
            const bool big = size > 30e9;
            cJSON_AddBoolToObject(risk, "risky", big);
            cJSON_AddNumberToObject(risk, "data_bytes", size);
            cJSON_AddBoolToObject(risk, "big_data", big);
            cJSON_AddNumberToObject(risk, "container_bytes", big ? size * 0.4 : 0.0);
            cJSON *names = cJSON_AddArrayToObject(risk, "containers");
            if (big)
                cJSON_AddItemToArray(names, cJSON_CreateString("streaming.pak"));
            cJSON_AddStringToObject(risk, "stream_dir", "");
            cJSON_AddNumberToObject(risk, "stream_dir_bytes", 0);
            cJSON_AddNumberToObject(root, "ffpkg_bytes", ffpkg);
            // packing on the way into an exFAT or ffpkg image (gameconvert.c: pack_why): a PS5
            // folder that does not lie in packs yet
            if (folder)
            {
                cJSON_AddBoolToObject(root, "pack_ok", !ps4 && g->packing.empty());
                if (ps4)
                    cJSON_AddStringToObject(
                        root, "pack_error",
                        "PS4-Spiele haben keine AMPR-Packs: Packen geht nur bei PS5-Spielen.");
                else if (g->packing == "lz4")
                    cJSON_AddStringToObject(root, "pack_error",
                                            "Das Spiel liegt schon in LZ4-Packs. Erst entpacken "
                                            "(Knopf bei den Asset-Packs des Spiels), dann "
                                            "konvertieren.");
                else if (g->packing == "zstd")
                    cJSON_AddStringToObject(root, "pack_error",
                                            "Das Spiel liegt schon in zstd-Packs. Erst entpacken "
                                            "(Knopf bei den Asset-Packs des Spiels), dann "
                                            "konvertieren.");
            }
            // a game in AMPR packs: Dump Forge decodes them while it writes the debug FPKG
            // (gameconvert.c: fpkg_unpack); an image does not tell how big it gets
            if (!g->packing.empty() && !ps4)
            {
                cJSON_AddStringToObject(root, "fpkg_unpack", g->packing.c_str());
                cJSON_AddNumberToObject(root, "fpkg_unpack_bytes", folder ? size * 1.6 : 0.0);
            }
            // plain ELF executables (fsign.c): a big PS5 folder game has a few, a very big one has
            // one that cannot be signed too
            cJSON *unsig = cJSON_AddObjectToObject(root, "unsigned_exec");
            const bool plain = folder && !ps4 && size > 20e9;
            cJSON_AddNumberToObject(unsig, "count", plain ? 4 : 0);
            cJSON_AddNumberToObject(unsig, "refused", plain && size > 60e9 ? 1 : 0);
            cJSON_AddBoolToObject(unsig, "capped", 0);
            cJSON_AddNumberToObject(unsig, "bytes", plain ? 148000000.0 : 0.0);
            cJSON *unames = cJSON_AddArrayToObject(unsig, "files");
            if (plain)
            {
                cJSON_AddItemToArray(unames, cJSON_CreateString("eboot.bin"));
                cJSON_AddItemToArray(unames, cJSON_CreateString("sce_module/libgame.prx"));
                cJSON_AddItemToArray(unames, cJSON_CreateString("fakelib/libSceAgc.sprx"));
                cJSON_AddItemToArray(unames, cJSON_CreateString("sce_module/libhelper.prx"));
            }
            cJSON_AddNumberToObject(root, "files", folder ? 2312 : 1);
            cJSON *ops = cJSON_AddArrayToObject(root, "ops");
            // the console's order (gameconvert.c): the exFAT image first, the compressed one last
            if (folder)
            {
                cJSON_AddItemToArray(ops, cJSON_CreateString("exfat"));
                cJSON_AddItemToArray(ops, cJSON_CreateString("ffpkg"));
            }
            cJSON_AddItemToArray(ops, cJSON_CreateString("ffpfsc"));
            // a PS4 game: the PS4 package with its trophies, at the same four levels (Dump Forge
            // 0.7.1)
            cJSON_AddItemToArray(ops, cJSON_CreateString(ps4 ? "ps4pkg" : "fpkg"));
            if (ps4)
                cJSON_AddBoolToObject(root, "ps4pkg_levels", 1);
            if (ps4 && g->id == kWholeGameId)
            {
                cJSON_AddBoolToObject(root, "ps4_update", 1);
                cJSON_AddStringToObject(root, "fpkg_error", kUpdateWhy);
            }
            // DLC the game's dlc_emu.ini lists (gameconvert.c: dlc): two with data, one a licence
            // alone. A game in AMPR packs gets none, only the reason (the console does the same).
            if (!ps4 && !g->packing.empty())
                cJSON_AddStringToObject(
                    root, "dlc_note",
                    "Die dlc_emu.ini nennt 3 DLC, aber das Spiel liegt in AMPR-Packs: "
                    "Eigene DLC-Pakete baut Dump Forge nur aus einem ungepackten Spiel.");
            else if (!ps4)
            {
                cJSON *dlc = cJSON_AddArrayToObject(root, "dlc");
                const struct
                {
                    const char *label, *name, *section;
                    double bytes;
                } kDlc[] = {{"BONUSLEVELS00001", "Bonus-Level-Paket", "PSAC", 2576980378.0},
                            {"COSTUMESET000002", "Kostüm-Set", "PSAC", 356515840.0},
                            {"SOUNDTRACK000003", "Soundtrack", "PSAL", 0.0}};
                for (const auto &d : kDlc)
                {
                    cJSON *one = cJSON_CreateObject();
                    const std::string cid = "EP9000-" + g->id + "_00-" + d.label;
                    cJSON_AddStringToObject(one, "content_id", cid.c_str());
                    cJSON_AddStringToObject(one, "name", d.name);
                    cJSON_AddStringToObject(one, "section", d.section);
                    cJSON_AddBoolToObject(one, "data", d.bytes > 0);
                    cJSON_AddNumberToObject(one, "bytes", d.bytes);
                    // a licence alone of a game with an icon: built from a helper folder with Dump
                    // Forge 0.6.1 (gameconvert.c, dlc_helper_make); nothing is greyed out
                    if (d.bytes <= 0)
                        cJSON_AddBoolToObject(one, "helper", 1);
                    cJSON_AddItemToArray(dlc, one);
                }
            }
            cJSON *engine = cJSON_AddObjectToObject(root, "dumpforge");
            cJSON_AddBoolToObject(engine, "installed", 1);
            cJSON_AddStringToObject(engine, "version", "0.7.4");
            cJSON_AddBoolToObject(engine, "running", 0);
            cJSON_AddBoolToObject(root, "busy", job_active(JobKind::convert));
            cJSON_AddBoolToObject(root, "other_busy", 0);
            cJSON *targets = cJSON_AddArrayToObject(root, "targets");
            for (const MockDrive &m : kDrives)
            {
                // The console's own storage is in the list for a PS4 folder too since 13.12.2026,
                // but only for Ziel B (Kraken Mount); the page greys it out for A and C, as the
                // app's check does (with ShadowMountPlus a PS4 title from there brings the console
                // down).
                cJSON *d = cJSON_CreateObject();
                drive_base(d, m);
                cJSON_AddBoolToObject(d, "fat32_too_big", fat32(m, raw));
                cJSON_AddBoolToObject(d, "fat32_too_big_ffpkg",
                                      fat32(m, ffpkg > 0.0 ? ffpkg : raw));
                cJSON_AddBoolToObject(d, "enough_space", m.free_gb * 1e9 >= raw);
                for (int mode = 0; mode < kModes; ++mode)
                {
                    cJSON *o = cJSON_AddObjectToObject(d, kModeKeys[mode]);
                    const std::string dir =
                        std::string(m.mount) + (mode == kModeHomebrew ? "/homebrew"
                                                : mode == kModeKraken ? "/Kraken-Games"
                                                                      : "/PS5-Sicherung/Spiele");
                    cJSON_AddStringToObject(o, "dir", dir.c_str());
                    for (const char *op : kOpKeys)
                    {
                        cJSON *t = cJSON_AddObjectToObject(o, op);
                        const bool fp = std::string(op) == "fpkg";
                        const std::string path =
                            (fp && mode == kModeHomebrew ? std::string(m.mount) + "/Kraken-Games"
                                                         : dir) +
                            "/" + g->id + (fp ? ".pkg" : std::string(".") + op);
                        cJSON_AddStringToObject(t, "path", path.c_str());
                        cJSON_AddBoolToObject(t, "exists", path == g->path);
                        cJSON_AddBoolToObject(t, "unfinished", 0);
                        cJSON_AddNumberToObject(t, "unfinished_bytes", 0);
                        cJSON_AddBoolToObject(t, "enough_space", m.free_gb * 1e9 >= raw);
                    }
                }
                cJSON_AddItemToArray(targets, d);
            }
            break;
        }
        case Tool::move:
        case Tool::unpack:
        {
            const bool unpack = tool == Tool::unpack;
            const std::size_t slash = g->path.find_last_of('/');
            const std::string here = g->path.substr(0, slash);
            cJSON_AddStringToObject(root, "op", unpack ? "unpack" : "move");
            cJSON_AddStringToObject(root, "source", g->path.c_str());
            cJSON_AddStringToObject(root, "source_dir", here.c_str());
            cJSON_AddStringToObject(root, "source_type", folder ? "folder" : "image");
            cJSON_AddStringToObject(root, "image_type",
                                    g->format == "ffpfsc" ? "pfsc" : g->format.c_str());
            cJSON_AddNumberToObject(root, "size_bytes", size);
            cJSON *dests = cJSON_AddArrayToObject(root, "destinations");
            for (const MockDrive &m : kDrives)
            {
                cJSON *d = cJSON_CreateObject();
                const std::string path = std::string(m.mount) + "/homebrew";
                const std::string target =
                    path + "/" + (unpack ? g->id : g->path.substr(slash + 1));
                cJSON_AddStringToObject(d, "path", path.c_str());
                cJSON_AddStringToObject(d, "drive", m.label);
                cJSON_AddStringToObject(d, "fs", m.fs);
                cJSON_AddNumberToObject(d, "free_bytes", m.free_gb * 1e9);
                cJSON_AddBoolToObject(d, "exists", 1);
                cJSON_AddBoolToObject(d, "here", path == here);
                cJSON_AddBoolToObject(d, "enough_space",
                                      path == here && !unpack ? 1 : m.free_gb * 1e9 >= size);
                cJSON_AddBoolToObject(d, "fat32_too_big", fat32(m, largest));
                cJSON_AddStringToObject(d, "target", target.c_str());
                cJSON_AddBoolToObject(d, "target_exists", target == g->path);
                cJSON_AddItemToArray(dests, d);
            }
            break;
        }
        case Tool::image_unpack:
        {
            cJSON_AddStringToObject(root, "image", g->path.c_str());
            cJSON_AddNumberToObject(root, "size_bytes", size);
            cJSON_AddNumberToObject(root, "files", 2312);
            cJSON_AddNumberToObject(root, "largest_bytes", largest);
            cJSON_AddBoolToObject(root, "damaged", 0);
            cJSON_AddBoolToObject(root, "busy", job_active(JobKind::image));
            cJSON *targets = cJSON_AddArrayToObject(root, "targets");
            for (const MockDrive &m : kDrives)
            {
                cJSON *d = cJSON_CreateObject();
                drive_base(d, m);
                const std::string path = std::string(m.mount) + "/homebrew/" + g->id;
                cJSON_AddStringToObject(d, "path", path.c_str());
                cJSON_AddBoolToObject(d, "exists", 0);
                cJSON_AddBoolToObject(d, "enough_space", m.free_gb * 1e9 >= size + 268435456.0);
                cJSON_AddBoolToObject(d, "fat32_too_big", fat32(m, largest));
                cJSON_AddBoolToObject(d, "path_too_long", 0);
                cJSON_AddItemToArray(targets, d);
            }
            break;
        }
        case Tool::image_check:
        case Tool::image_repair:
        {
            cJSON_AddStringToObject(root, "format", g->format.c_str());
            cJSON_AddNumberToObject(root, "image_bytes", size);
            cJSON_AddBoolToObject(root, "can_check", 1);
            cJSON_AddBoolToObject(root, "can_unpack", 1);
            cJSON *repair = cJSON_AddObjectToObject(root, "repair");
            if (g->format != "ffpfsc")
            {
                cJSON_AddStringToObject(repair, "state", "na");
            }
            else if (g->id == "PPSA03860")
            {
                cJSON_AddStringToObject(repair, "state", "fixable");
                cJSON_AddNumberToObject(repair, "declared", size);
                cJSON_AddNumberToObject(repair, "actual", size + 65536.0);
            }
            else
            {
                cJSON_AddStringToObject(repair, "state", "fine");
            }
            cJSON *last = cJSON_AddObjectToObject(root, "last_check");
            cJSON_AddNumberToObject(last, "when", 1792800000);
            cJSON_AddBoolToObject(last, "clean", 1);
            cJSON_AddNumberToObject(last, "files", 2312);
            cJSON_AddNumberToObject(last, "bad_files", 0);
            cJSON_AddArrayToObject(last, "bad");
            break;
        }
        case Tool::erase:
        {
            const bool ps4mount = g->format == "ps4mount";
            const bool installed = g->format == "fpkg" || ps4mount || g->format == "fpkgmount";
            cJSON_AddStringToObject(root, "kind",
                                    ps4mount    ? "ps4mount"
                                    : installed ? "installed"
                                                : "smp");
            if (ps4mount)
                cJSON_AddStringToObject(root, "note",
                                        "Die Anmeldung wird entfernt; die PKG-Dateien bleiben "
                                        "liegen.");
            cJSON_AddStringToObject(root, "path", g->path.c_str());
            cJSON_AddStringToObject(root, "format", g->format.c_str());
            cJSON_AddStringToObject(root, "version", g->version.c_str());
            cJSON_AddNumberToObject(root, "size_bytes", size);
            cJSON *items = cJSON_AddArrayToObject(root, "items");
            const std::string what = (folder ? "Der Spielordner " : "Die Abbilddatei ") + g->path;
            if (ps4mount)
            {
                cJSON_AddItemToArray(items,
                                     cJSON_CreateString("die alte Anmeldung von PS4Mount in der "
                                                        "Bibliothek"));
            }
            else
            {
                cJSON_AddItemToArray(
                    items, cJSON_CreateString(installed ? "Das installierte Spiel (über die "
                                                          "Deinstallation der Konsole)"
                                                        : what.c_str()));
                cJSON_AddItemToArray(items,
                                     cJSON_CreateString("Die Kachel auf dem Startbildschirm"));
            }
            if (!installed)
                cJSON_AddItemToArray(items, cJSON_CreateString("Der Eintrag bei ShadowMountPlus"));
            cJSON_AddBoolToObject(root, "saves_kept", 1);
            cJSON_AddBoolToObject(root, "can_delete", !running);
            if (running)
                cJSON_AddStringToObject(root, "why", "Das Spiel läuft gerade. Bitte erst beenden.");
            cJSON_AddStringToObject(root, "confirm", "4f9c2a17");
            break;
        }
        case Tool::count:
            break;
        }
        char *text = cJSON_PrintUnformatted(root);
        reply.json = text != nullptr ? text : "{}";
        cJSON_free(text);
        cJSON_Delete(root);
        reply.ok = true;
        return reply;
    }

    // The plan for the original (GET /api/v1/library/orig/plan): where it lies, which ways the app
    // allows and the drives for a move. A game that runs is not touched.
    OrigReply make_orig_plan(const std::string &id) const
    {
        OrigReply reply;
        const Game *g = find(id);
        if (g == nullptr)
        {
            reply.error = "Das Spiel ist nicht in der Liste.";
            return reply;
        }
        const bool installed =
            g->format == "fpkg" || g->format == "ps4mount" || g->format == "fpkgmount";
        if (installed)
        {
            reply.error = "Ein installiertes Spiel hat kein Original, das sich bewegen ließe.";
            return reply;
        }
        const bool running = g->id == data_.status.game_id;
        const bool folder = g->format == "folder";
        cJSON *root = cJSON_CreateObject();
        cJSON_AddBoolToObject(root, "ok", 1);
        cJSON_AddStringToObject(root, "id", g->id.c_str());
        cJSON_AddStringToObject(root, "name", g->name.c_str());
        cJSON *source = cJSON_AddObjectToObject(root, "source");
        cJSON_AddStringToObject(source, "path", g->path.c_str());
        cJSON_AddStringToObject(source, "kind", folder ? "folder" : "image");
        cJSON_AddNumberToObject(source, "size_bytes", static_cast<double>(g->size_bytes));
        for (const MockDrive &m : kDrives)
        {
            if (g->path.rfind(std::string(m.mount) + "/", 0) == 0)
            {
                cJSON_AddStringToObject(source, "mount", m.mount);
                cJSON_AddStringToObject(source, "label", m.label);
            }
        }
        const char *why = "Das Spiel läuft gerade. Bitte erst beenden.";
        cJSON_AddBoolToObject(root, "can_delete", !running);
        cJSON_AddStringToObject(root, "delete_why", running ? why : "");
        cJSON_AddBoolToObject(root, "can_move", !running);
        cJSON_AddStringToObject(root, "move_why", running ? why : "");
        cJSON_AddStringToObject(root, "default_folder", "PS5-Sicherung/Spiele");
        cJSON_AddBoolToObject(root, "kraken_running", true);
        cJSON *drives = cJSON_AddArrayToObject(root, "drives");
        for (const MockDrive &m : kDrives)
        {
            const std::string mount = m.mount;
            cJSON *d = cJSON_CreateObject();
            cJSON_AddStringToObject(d, "mount", m.mount);
            cJSON_AddStringToObject(d, "label", m.label);
            cJSON_AddStringToObject(d, "kind",
                                    mount == "/data"                  ? "internal"
                                    : mount.rfind("/mnt/ext", 0) == 0 ? "m2"
                                                                      : "usb");
            cJSON_AddNumberToObject(d, "free_bytes", m.free_gb * 1e9);
            cJSON_AddStringToObject(d, "default_dest", (mount + "/PS5-Sicherung/Spiele").c_str());
            cJSON_AddItemToArray(drives, d);
        }
        char *text = cJSON_PrintUnformatted(root);
        reply.json = text != nullptr ? text : "{}";
        cJSON_free(text);
        cJSON_Delete(root);
        reply.ok = true;
        return reply;
    }

    // The check of a folder for the original (GET /api/v1/library/orig/check), with the refusals
    // the console app has: a folder ShadowMountPlus searches, FAT32, no room, the original's own
    // folder.
    OrigReply make_orig_check(const std::string &id, const std::string &dest) const
    {
        OrigReply reply;
        const Game *g = find(id);
        if (g == nullptr)
        {
            reply.error = "Das Spiel ist nicht in der Liste.";
            return reply;
        }
        const MockDrive *drive = nullptr;
        for (const MockDrive &m : kDrives)
        {
            if (dest == m.mount || dest.rfind(std::string(m.mount) + "/", 0) == 0)
                drive = &m;
        }
        const double size = static_cast<double>(g->size_bytes);
        const auto gb = [](double bytes)
        {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%.1f GB", bytes / 1e9);
            for (char &c : buf)
            {
                if (c == '.')
                    c = ',';
            }
            return std::string(buf);
        };
        const std::size_t slash = g->path.find_last_of('/');
        const std::string here = g->path.substr(0, slash);
        const std::string leaf = g->path.substr(slash + 1);
        std::string level = "ok", text;
        bool searches = false;
        if (drive == nullptr)
        {
            level = "error";
            text = "Der Zielordner liegt auf keinem Laufwerk der Konsole (interne SSD, "
                   "M.2-Erweiterung oder USB).";
        }
        else if (dest.find("/homebrew") != std::string::npos ||
                 dest.find("/games") != std::string::npos)
        {
            level = "error";
            searches = true;
            text = "ShadowMountPlus sucht in diesem Ordner nach Spielen und würde das Spiel dort "
                   "wieder einbinden. Bitte einen Ordner wählen, den es nicht durchsucht, zum "
                   "Beispiel " +
                   std::string(drive->mount) + "/PS5-Sicherung/Spiele.";
        }
        else if (dest == here)
        {
            level = "error";
            text = "Das Original liegt schon in diesem Ordner.";
        }
        else if (std::string(drive->fs) == "msdosfs" && size > 4.29e9)
        {
            level = "error";
            text = "Das Ziel ist mit FAT32 formatiert und nimmt keine Datei über 4 GB auf. Dieses "
                   "Spiel hat größere.";
        }
        else if (drive->free_gb * 1e9 < size)
        {
            level = "error";
            text = "Auf dem Ziel ist nicht genug Platz: frei " + gb(drive->free_gb * 1e9) +
                   ", gebraucht " + gb(size) + ".";
        }
        else
        {
            text = "Das Original „" + g->name + "“ (" + gb(size) + ") wird nach " + dest + "/" +
                   leaf + " verschoben. Frei auf dem Ziel: " + gb(drive->free_gb * 1e9) + ".";
        }
        cJSON *root = cJSON_CreateObject();
        cJSON_AddBoolToObject(root, "ok", 1);
        cJSON_AddStringToObject(root, "level", level.c_str());
        cJSON_AddBoolToObject(root, "can_move", level == "ok");
        cJSON_AddStringToObject(root, "text", text.c_str());
        cJSON_AddStringToObject(root, "dest", dest.c_str());
        cJSON_AddStringToObject(root, "target", (dest + "/" + leaf).c_str());
        cJSON_AddNumberToObject(root, "free_bytes", drive != nullptr ? drive->free_gb * 1e9 : 0.0);
        cJSON_AddNumberToObject(root, "need_bytes", size);
        cJSON_AddBoolToObject(root, "smp_searches", searches);
        char *out = cJSON_PrintUnformatted(root);
        reply.json = out != nullptr ? out : "{}";
        cJSON_free(out);
        cJSON_Delete(root);
        reply.ok = true;
        return reply;
    }

    // ---- what becomes of the original (GET /api/v1/library/orig/status) ----
    // An entry starts "waiting" with the job; when the job is done it runs for a moment and ends
    // "done" (a move names where the original went).
    struct MockOrig
    {
        OrigItem item;
        float run_until = 0.0f;
        std::uint64_t bytes = 0;
        std::string dest;
    };

    void orig_add(const char *kind, const Game *g, const std::string &after,
                  const std::string &dest)
    {
        if (g == nullptr || (after != "delete" && after != "move"))
            return;
        MockOrig m;
        m.item.id = g->id;
        m.item.name = g->name;
        m.item.kind = kind;
        m.item.mode = after;
        m.item.state = "waiting";
        m.item.message = after == "delete"
                             ? "Das Original wird nach dem Prüfen des Ergebnisses gelöscht."
                             : "Das Original wird nach dem Prüfen des Ergebnisses verschoben.";
        // as the app: the full path the original goes to, its own name last
        m.item.target = after == "move" ? dest + "/" + g->path.substr(g->path.find_last_of('/') + 1)
                                        : std::string();
        m.item.updated_ms = static_cast<std::int64_t>(clock_ * 1000.0f);
        m.bytes = g->size_bytes;
        m.dest = dest;
        orig_items_.insert(orig_items_.begin(), std::move(m));
        if (orig_items_.size() > 8)
            orig_items_.pop_back();
        sync_orig_status();
    }

    void orig_job_done(const std::string &kind, const std::string &id)
    {
        for (MockOrig &m : orig_items_)
        {
            if (m.item.kind != kind || m.item.id != id || m.item.state != "waiting")
                continue;
            m.item.state = "running";
            m.item.message =
                m.item.mode == "delete"
                    ? "Das Original „" + m.item.name + "“ wird gelöscht …"
                    : "Das Original „" + m.item.name + "“ wird nach " + m.dest + " verschoben …";
            m.item.updated_ms = static_cast<std::int64_t>(clock_ * 1000.0f);
            m.run_until = clock_ + 2.5f;
        }
        sync_orig_status();
    }

    void orig_job_stopped(const std::string &kind, const std::string &id)
    {
        for (MockOrig &m : orig_items_)
        {
            if (m.item.kind != kind || m.item.id != id || m.item.state != "waiting")
                continue;
            m.item.state = "skipped";
            m.item.message = "Das Original bleibt: Der Auftrag wurde abgebrochen.";
            m.item.updated_ms = static_cast<std::int64_t>(clock_ * 1000.0f);
        }
        sync_orig_status();
    }

    void tick_orig()
    {
        bool any = false;
        for (MockOrig &m : orig_items_)
        {
            if (m.item.state != "running" || clock_ < m.run_until)
                continue;
            m.item.state = "done";
            m.item.message =
                m.item.mode == "delete"
                    ? "Das Original „" + m.item.name + "“ wurde gelöscht."
                    : "Das Original „" + m.item.name + "“ liegt jetzt in " + m.dest + ".";
            m.item.updated_ms = static_cast<std::int64_t>(clock_ * 1000.0f);
            any = true;
        }
        if (any)
            sync_orig_status();
    }

    void sync_orig_status()
    {
        cJSON *root = cJSON_CreateObject();
        cJSON_AddBoolToObject(root, "ok", 1);
        bool active = false;
        cJSON *items = cJSON_AddArrayToObject(root, "items");
        for (const MockOrig &m : orig_items_)
        {
            active = active || m.item.state == "waiting" || m.item.state == "running";
            cJSON *o = cJSON_CreateObject();
            cJSON_AddStringToObject(o, "id", m.item.id.c_str());
            cJSON_AddStringToObject(o, "name", m.item.name.c_str());
            cJSON_AddStringToObject(o, "kind", m.item.kind.c_str());
            cJSON_AddStringToObject(o, "mode", m.item.mode.c_str());
            cJSON_AddStringToObject(o, "state", m.item.state.c_str());
            cJSON_AddStringToObject(o, "message", m.item.message.c_str());
            if (!m.item.target.empty())
                cJSON_AddStringToObject(o, "target", m.item.target.c_str());
            cJSON_AddNumberToObject(o, "updated_ms", static_cast<double>(m.item.updated_ms));
            cJSON_AddItemToArray(items, o);
        }
        cJSON_AddBoolToObject(root, "active", active);
        char *out = cJSON_PrintUnformatted(root);
        data_.orig_status_json = out != nullptr ? out : "";
        cJSON_free(out);
        cJSON_Delete(root);
        changed();
    }

    const Game *find(const std::string &id) const
    {
        for (const Game &g : data_.games)
        {
            if (g.id == id)
                return &g;
        }
        return nullptr;
    }

    void refresh_status()
    {
        Status &s = data_.status;
        const double t = static_cast<double>(clock_);
        const bool playing = !s.game_id.empty();
        s.valid = true;
        s.cpu_c = static_cast<int>(std::lround((playing ? 71.0 : 52.0) + 1.6 * std::sin(t * 0.21)));
        s.soc_c =
            static_cast<int>(std::lround((playing ? 64.0 : 47.0) + 1.2 * std::sin(t * 0.17 + 1.0)));
        s.gpu_c =
            static_cast<int>(std::lround((playing ? 66.0 : 46.0) + 1.4 * std::sin(t * 0.13 + 2.0)));
        s.hottest_c = std::max(s.cpu_c, std::max(s.soc_c, s.gpu_c));
        s.fan_pct = static_cast<float>(
            std::round(((playing ? 46.3 : 20.4) + 2.2 * std::sin(t * 0.09)) * 10.0) / 10.0);
        s.automatic = true;
        s.oh_enabled = demo_overheat_ > 0 || data_.config.overheat_shutdown;
        s.oh_state = demo_overheat_;
        s.oh_rule = demo_overheat_ == 1 ? 2 : demo_overheat_ > 1 ? 1 : 0;
        s.oh_left_s = demo_overheat_ == 1   ? 215
                      : demo_overheat_ == 2 ? 8
                      : demo_overheat_ == 3 ? 0
                                            : -1;
        s.oh_hot_c = demo_overheat_ == 1 ? 86 : demo_overheat_ > 1 ? 96 : -1;
    }

    // Two drives with a handful of packages: a PS5 game with its update and add-on, a PS4 game, a
    // split package with a part missing; one already waits in the queue.
    void fill_packages()
    {
        struct Seed
        {
            const char *id, *name, *drive, *label, *title, *version, *kind;
            int plat;
            double gb;
            int parts, found;
        };
        static const Seed kSeeds[] = {
            {"a1f04c2e9b7d3016", "Lantern Pass", "/mnt/usb0", "usb0", "PPSA04211", "01.000", "base",
             5, 38.2, 0, 0},
            {"b2e15d3fac8e4127", "Lantern Pass", "/mnt/usb0", "usb0", "PPSA04211", "01.020",
             "update", 5, 4.6, 0, 0},
            {"c3d26e40bd9f5238", "Lantern Pass – Nordwind-Paket", "/mnt/usb0", "usb0", "PPSA04211",
             "01.000", "dlc", 5, 1.1, 0, 0},
            {"d4c37f51ce0a6349", "Iron Tide", "/mnt/usb0", "usb0", "CUSA18842", "01.000", "base", 4,
             22.7, 0, 0},
            {"e5b48062df1b745a", "Sky Drifters", "/user", "Interne SSD", "PPSA07730", "01.000",
             "base", 5, 61.0, 3, 2},
            {"f6a59173e02c856b", "Paper Harbor", "/user", "Interne SSD", "PPSA02954", "01.003",
             "base", 5, 12.4, 0, 0},
        };
        data_.packages.clear();
        for (const Seed &s : kSeeds)
        {
            Package k;
            k.id = s.id;
            k.name = s.name;
            k.drive = s.drive;
            k.drive_label = s.label;
            k.title_id = s.title;
            k.content_id = std::string("EP0000-") + s.title + "_00-0000000000000000";
            k.version = s.version;
            k.kind = s.kind;
            k.plat = s.plat;
            k.total = static_cast<std::uint64_t>(s.gb * 1e9);
            k.parts_total = s.parts;
            k.parts_found = s.found;
            k.size = s.parts > 0 ? k.total / static_cast<std::uint64_t>(s.parts) *
                                       static_cast<std::uint64_t>(s.found)
                                 : k.total;
            k.file =
                std::string(s.title) + "-" + s.version + (s.parts > 0 ? ".pkg (geteilt)" : ".pkg");
            data_.packages.push_back(k);
        }
        data_.package_drives = {{"/mnt/usb0", "usb0", 182ull << 30},
                                {"/mnt/ext1", "M.2-Speicher", 640ull << 30},
                                {"/data", "Interne SSD", 9ull << 30}};
        data_.package_scan.loaded = true;
        data_.package_scan.ever = true;
        data_.package_scan.parsed = static_cast<int>(data_.packages.size());
        PackageQueueItem waiting;
        waiting.id = "f6a59173e02c856b";
        waiting.name = "Paper Harbor";
        waiting.version = "01.003";
        waiting.kind = "base";
        waiting.state = "waiting";
        data_.package_queue.items = {waiting};
        count_queue();
    }

    void count_queue()
    {
        PackageQueue &q = data_.package_queue;
        q.waiting = q.done = q.failed = 0;
        for (const PackageQueueItem &i : q.items)
        {
            q.waiting += i.state == "waiting" ? 1 : 0;
            q.done += i.state == "done" ? 1 : 0;
            q.failed +=
                i.state == "failed" || i.state == "skipped" || i.state == "cancelled" ? 1 : 0;
        }
    }

    // A search takes two seconds; an install about eight, then the queue takes the next one.
    void tick_packages(float dt)
    {
        if (scan_left_ > 0.0f)
        {
            scan_left_ -= dt;
            data_.package_scan.parsed =
                static_cast<int>(data_.packages.size() * (1.0f - scan_left_ / 2.0f));
            if (scan_left_ <= 0.0f)
            {
                data_.package_scan.scanning = false;
                data_.package_scan.parsed = static_cast<int>(data_.packages.size());
            }
            changed();
        }
        PackageInstall &job = data_.package_install;
        if (job.active)
        {
            job.bytes_done = std::min(job.bytes_total, job.bytes_done + job.bytes_total * dt / 8.0);
            job.percent = job.bytes_total > 0.0
                              ? static_cast<int>(job.bytes_done * 100.0 / job.bytes_total)
                              : -1;
            job.remain_s = static_cast<int>((job.bytes_total - job.bytes_done) /
                                            std::max(job.bytes_total / 8.0, 1.0));
            if (job.bytes_done >= job.bytes_total)
            {
                job.active = false;
                job.state = "done";
                job.verified = true;
                job.percent = 100;
                notice(Notice::Kind::success, "„" + job.name + "“ installiert");
                for (PackageQueueItem &i : data_.package_queue.items)
                {
                    if (i.state == "running")
                    {
                        i.state = "done";
                        i.verified = true;
                    }
                }
                count_queue();
            }
            changed();
        }
        PackageQueue &q = data_.package_queue;
        if (q.running && !job.active)
        {
            const auto next =
                std::find_if(q.items.begin(), q.items.end(),
                             [](const PackageQueueItem &i) { return i.state == "waiting"; });
            if (next == q.items.end() || q.pause_requested)
            {
                q.running = false;
                q.pause_requested = false;
            }
            else
            {
                next->state = "running";
                job = PackageInstall{};
                job.state = "installing";
                job.active = true;
                job.can_cancel = true;
                job.name = next->name;
                job.version = next->version;
                job.bytes_total = 12.4e9;
                job.percent = 0;
            }
            count_queue();
            changed();
        }
    }

    // The profile suggestions (GET /api/v1/cooling/suggestions): two games with a suggestion (often
    // above the target; a fan that jumps often), the two kept profiles with their effect (measured)
    // and while it is measured, one game that needs nothing.
    void fill_suggestions()
    {
        const auto stats = [](int n, int over, int jumps, int hot, int fan)
        {
            CoolStats s;
            s.n = n;
            s.over_min_h = over;
            s.jumps_h = jumps;
            s.hot_c = hot;
            s.fan_avg = fan;
            return s;
        };
        std::vector<CoolSuggestion> list;
        CoolSuggestion a;
        a.id = "CUSA18842";
        a.name = "Iron Tide";
        a.state = "suggest";
        a.n = 5;
        a.over_n = 4;
        a.warn_n = 1;
        a.now = stats(5, 14, 9, 81, 44);
        a.kind = "peaks";
        a.profile = "cool";
        a.target_c = 68;
        list.push_back(a);
        CoolSuggestion b;
        b.id = "PPSA07001";
        b.name = "Sky Drifters";
        b.state = "suggest";
        b.n = 4;
        b.over_n = 1;
        b.now = stats(4, 3, 24, 74, 37);
        b.kind = "jumpy";
        b.profile = "comfort";
        b.target_c = 68;
        list.push_back(b);
        CoolSuggestion c;
        c.id = "PPSA01284";
        c.name = "ASTRO BOT";
        c.state = "effect";
        c.n = 8;
        c.has_rule = true;
        c.rule_profile = "balanced";
        c.rule_target_c = 72;
        c.before = stats(5, 16, 21, 82, 41);
        c.after = stats(3, 4, 8, 78, 47);
        list.push_back(c);
        CoolSuggestion d;
        d.id = "PPSA02433";
        d.name = "Crash Bandicoot 4: It's About Time";
        d.state = "measuring";
        d.n = 4;
        d.has_rule = true;
        d.rule_profile = "cool";
        d.rule_target_c = 66;
        d.before = stats(3, 2, 19, 72, 35);
        d.after = stats(1, 1, 6, 71, 33);
        list.push_back(d);
        CoolSuggestion e;
        e.id = "PPSA01325";
        e.name = "Lantern Pass";
        e.state = "fine";
        e.n = 6;
        e.now = stats(6, 0, 3, 68, 33);
        list.push_back(e);
        data_.suggestions = std::move(list);
        data_.suggest_min_after = 2;
        data_.suggestions_loaded = true;
    }

    // Kraken Mount runs with four games: a .pkg also at ShadowMountPlus, a zstd folder that runs, a
    // .pkg being built, an image.
    void fill_kraken()
    {
        KrakenState &k = data_.kraken;
        k.loaded = k.running = true;
        k.version = "0.6.5";
        k.embedded_version = "0.6.5";
        struct Seed
        {
            const char *id, *name, *version, *kind, *packing, *drive, *status;
            double gb;
            bool live;
        };
        static const Seed kSeeds[] = {
            {"PPSA01325", "Lantern Pass", "01.002", "pkg", "", "usb0", "ready", 24.8, false},
            {"PPSA04311", "Harbor Lights", "01.000", "folder", "zstd", "Interne SSD", "ready", 11.2,
             true},
            {"PPSA07720", "Pixel Garden", "01.001", "pkg", "", "usb1", "building", 8.1, false},
            // Kraken Mount 0.4.2: an image game (a folder in its own mount of the image)
            {"PPSA09105", "Quiet Orbit", "01.000", "folder", "plain", "usb0", "ready", 14.6, false},
        };
        for (const Seed &s : kSeeds)
        {
            KrakenGame g;
            g.title_id = s.id;
            g.name = s.name;
            g.version = s.version;
            g.kind = s.kind;
            g.packing = s.packing;
            g.drive = s.drive;
            g.status = s.status;
            g.size = static_cast<std::uint64_t>(s.gb * 1e9);
            g.cache_size = static_cast<std::uint64_t>(s.gb * 4e6);
            g.path = std::string(g.kind == "pkg" ? "/mnt/usb0/homebrew/" : "/data/homebrew/") +
                     s.name + (g.kind == "pkg" ? ".pkg" : "");
            if (std::string(s.id) == "PPSA09105")
            {
                g.image = "/mnt/usb0/Kraken-Games/Quiet Orbit.exfat";
                g.path = "/mnt/krakenmount/Quiet_Orbit_5c1e9a07";
            }
            g.running = s.live;
            if (std::string(s.id) == "PPSA01325")
                g.conflict_with = "ShadowMountPlus";
            // the PlayGo switch: one game imports PlayGo, one has the stub off already
            g.playgo_known = true;
            g.playgo = std::string(s.id) == "PPSA01325";
            g.playgo_off = std::string(s.id) == "PPSA04311";
            k.games.push_back(g);
        }
        // ShadowMountPlus does not run in the preview: the app gave Kraken Mount homebrew and
        // etaHEN/games too (kraken.c, 28.11.2026)
        k.scanpaths = {"/data/Kraken-Games", "/data/homebrew", "/data/etaHEN/games"};
        k.settings_known = true;
        k.smp = "gone";
        k.smp_list = "app_smp";
        k.log = {"[10:12:01] scan: 3 games, 0 errors",
                 "[10:12:02] build PPSA07720: pkg 8.1 GB, extracting sce_sys ...",
                 "[10:12:08] PPSA01325 registered", "[10:12:09] ready"};
    }

    // Three games an old PS4Mount registered (13.12.2026): one with an update and three add-ons,
    // one with two updates, one whose drive is not there.
    void fill_handover()
    {
        Ps4Handover &h = data_.ps4handover;
        h.loaded = true;
        h.kraken_running = data_.kraken.running;
        struct Seed
        {
            const char *id, *name, *drive, *mount;
            double gb;
            int updates, dlc;
            bool ready;
            const char *why;
        };
        static const Seed kSeeds[] = {
            {"CUSA20220", "Brick Breakers HD", "usb0", "/mnt/usb0", 1.3, 1, 3, true, ""},
            {"CUSA18842", "Tidebreaker", "usb0", "/mnt/usb0", 23.4, 2, 0, true, ""},
            {"CUSA05530", "Moorhen Racer", "usb1", "/mnt/usb1", 14.1, 0, 0, false,
             "Das Laufwerk mit dem Spiel ist nicht angeschlossen."},
        };
        for (const Seed &s : kSeeds)
        {
            Ps4HandoverTitle t;
            t.title_id = s.id;
            t.name = s.name;
            t.drive = s.drive;
            const std::string folder = std::string(s.name) + " [" + s.id + "]";
            t.pkg = std::string(s.mount) + "/PS4/" + folder + ".pkg";
            t.target = std::string(s.mount) + "/Kraken-Games/" + folder;
            t.why = s.why;
            t.size = static_cast<std::uint64_t>(s.gb * 1e9);
            t.updates = s.updates;
            t.patch = s.updates > 0;
            t.dlc = s.dlc;
            t.files = 1 + s.updates + s.dlc;
            t.ready = s.ready;
            h.titles.push_back(t);
        }
    }

    // Emulatoren: real entries of the catalog (names, makers, sizes as listed), their texts
    // shortened and cleaned of foreign brands
    void fill_emulators()
    {
        EmuState &e = data_.emu;
        e.loaded = true;
        e.catalog_date = "09.12.2026";
        e.places = {{"Interne SSD", 312ull * 1000000000ull},
                    {"usb0", 118ull * 1000000000ull},
                    {"M.2", 412ull * 1000000000ull}};
        e.place = "Interne SSD";
        e.free_bytes = e.places[0].free_bytes;
        struct Seed
        {
            const char *id, *name, *author, *version, *installed, *sandbox, *state, *drive, *text;
            std::uint64_t size;
            float progress;
        };
        static const Seed kSeeds[] = {
            {"PPSA99131", "PSP5", "tsuramatsu1", "v1.000.100", "v1.000.100", "leaves", "ready",
             "Interne SSD", "Native PSP port for the ps5 based on PPSSPP.", 39569154ull, 0.0f},
            {"PPSA99203", "PS5SX2", "Sword", "vk-285-355", "vk-285-340", "leaves", "update", "usb0",
             "PCSX2 port for PS5 that runs PS2 games natively with a Vulkan renderer, up to 6x "
             "resolution and settings from your phone. Bring your own BIOS and games.",
             32199065ull, 0.0f},
            {"PPSA92280", "Capy Mobile", "Khalifa Al-Khatri", "0.5.0", "0.5.0", "stays", "running",
             "Interne SSD", "Java phone games (J2ME) on the PS5: a native homebrew emulator app.",
             1040281ull, 0.0f},
            {"PPSA99169", "RetroArch", "Mihawk", "4.7.0-beta-4", "", "leaves", "downloading", "M.2",
             "Native RetroArch port for PS5 with cores for NES, SNES, GBA, Genesis, arcade, PSP, "
             "GameCube/Wii and PS2, with a menu for the controller, save states and shaders.",
             1558895879ull, 0.42f},
            {"PPSA99922", "Snes9x PS5", "MisterTemaki", "v2.12", "v2.12", "unclear", "pending",
             "Interne SSD", "Snes9x (SNES) as a native PS5 app.", 26644290ull, 0.0f},
            {"PPSA68091", "Ruffle Flash", "AZiZ", "v1.3.0", "", "stays", "none", "",
             "PS5 Port of Ruffle Flash Emulator.", 13652893ull, 0.0f},
            {"PPSA99808", "PICO-8 for PS5", "RafaelNGP", "0.1.2", "", "leaves", "none", "",
             "Unofficial loader that runs your own copy of the PICO-8 Linux build as a native PS5 "
             "app.",
             1558254ull, 0.0f},
            {"PPSA98510", "SwanStationPS5", "AngelXex", "1.6.6", "", "leaves", "none", "",
             "SwanStationPS5 is a PlayStation 1 emulator that runs all games using SwanStation "
             "core.",
             19486774ull, 0.0f},
            {"PPSA99064", "Mupen64Plus PS5", "TheRealRetro", "0.7.5", "", "unclear", "none", "",
             "N64 emulator (mupen64plus-core 2.6.0) as a native PS5 home-screen app: "
             "dynarec, DualSense rumble, cover shelf, save states, auto-updates.",
             22729542ull, 0.0f},
            {"PPSA99186", "ForgeNX", "KernelForgeLabs", "v6.000.000", "", "leaves", "none", "",
             "An independent emulator for PS5 based on ProsperoEden, featuring a redesigned "
             "launcher, customizable themes, and game library navigation.",
             35136245ull, 0.0f},
        };
        std::size_t seed = 40;
        for (const Seed &s : kSeeds)
        {
            EmuApp a;
            a.id = s.id;
            a.name = s.name;
            a.author = s.author;
            a.version = s.version;
            a.installed_version = s.installed;
            a.sandbox = s.sandbox;
            a.state = s.state;
            a.drive = s.drive;
            a.title_id = s.id;
            if (!a.drive.empty())
                a.path = std::string("/data/homebrew/") + s.id;
            a.description = s.text;
            a.size = s.size;
            a.progress = s.progress;
            e.apps.push_back(a);
            covers().deliver(emu_key(a.id), invented_cover(seed++));
        }
    }

    // Dateien: three places and a few folders under the USB drive.
    void fill_files()
    {
        const auto place = [](const char *label, const char *path, double free_gb, bool writable)
        {
            FsPlace p;
            p.label = label;
            p.path = path;
            p.free_bytes = free_gb < 0 ? -1 : static_cast<std::int64_t>(free_gb * 1e9);
            p.writable = writable;
            p.ejectable = std::string(path).rfind("/mnt/usb", 0) == 0; // as the console says it
            return p;
        };
        // two NTFS sticks (23.11.2026): one Windows closed cleanly, one it left in Fast Startup
        FsPlace ntfs0 = place("ntfs0 (NTFS · BACKUP)", "/ntfs0", 812.6, true);
        ntfs0.fs = "ntfs";
        ntfs0.ejectable = true;
        FsPlace ntfs1 = place("ntfs1 (NTFS)", "/ntfs1", -1, false);
        ntfs1.fs = "ntfs";
        ntfs1.ejectable = true;
        ntfs1.read_only_why = kNtfsNotRemoved;
        data_.fs_places = {place("usb0", "/mnt/usb0", 247.1, true),
                           place("Daten der Konsole", "/data", 612.4, true),
                           ntfs0,
                           ntfs1,
                           mock_share("NAS", "Spiele"),
                           place("Systembereich", "/", -1, true)};
        const auto entry =
            [](const char *name, const char *type, double mb, int days, bool writable)
        {
            FsEntry e;
            e.name = name;
            e.type = type;
            e.size = static_cast<std::uint64_t>(mb * 1e6);
            e.mtime = 1793275200 - static_cast<std::int64_t>(days) * 86400;
            e.mode = std::string(type) == "dir" ? 0755 : 0644;
            e.writable = writable;
            return e;
        };
        fs_tree_["/mnt/usb0"] = {entry("homebrew", "dir", 0, 2, true),
                                 entry("ps4", "dir", 0, 1, true),
                                 entry("PS5-Sicherung", "dir", 0, 5, true),
                                 entry("payloads", "dir", 0, 9, true),
                                 entry("shadowmount.ini", "file", 0.002, 3, true),
                                 entry("Lantern Pass.ffpfsc", "file", 31200, 6, true),
                                 entry("notes.txt", "file", 0.004, 12, true)};
        fs_tree_["/mnt/usb0/homebrew"] = {entry("PPSA01325", "dir", 0, 2, true),
                                          entry("CUSA05041", "dir", 0, 4, true),
                                          entry("PPSA08455.exfat", "file", 55200, 6, true)};
        // the games of folders and images named after a title ID, as the console reads them from
        // param.json
        fs_tree_["/mnt/usb0/homebrew"][0].title = "ASTRO BOT";
        fs_tree_["/mnt/usb0/homebrew"][1].title = "Two Point Hospital";
        fs_tree_["/mnt/usb0/homebrew"][2].title = "Iron Tide";
        fs_tree_["/ntfs0"] = {entry("Filme", "dir", 0, 14, true),
                              entry("Spiele-Backup", "dir", 0, 3, true),
                              entry("System Volume Information", "dir", 0, 40, false),
                              entry("liesmich.txt", "file", 0.001, 40, true)};
        for (FsEntry &e : fs_tree_["/ntfs0"])
            e.mode = -1;                               // NTFS: the app names no rights
        fs_tree_["/mnt/usb0/homebrew"][0].mode = 0700; // a folder only its owner may open
        fs_tree_["/ntfs0/Spiele-Backup"] = {entry("PPSA01325", "dir", 0, 3, true),
                                            entry("Lantern Pass.ffpfsc", "file", 31200, 3, true)};
        fs_tree_["/ntfs0/Spiele-Backup"][0].title = "ASTRO BOT";
        fs_tree_["/smb/NAS"] = {entry("Filmabend", "dir", 0, 2, false),
                                entry("Homebrew", "dir", 0, 1, false),
                                entry("PS5-Sicherung", "dir", 0, 5, false),
                                entry("Beispielspiel 2.ffpkg", "file", 31200, 6, false),
                                entry("Beispielspiel.pkg", "file", 7301, 3, false),
                                entry("liesmich.txt", "file", 0.002, 9, false),
                                entry("Sammlung.7z", "file", 48, 4, false)};
        for (FsEntry &e : fs_tree_["/smb/NAS"])
            e.mode = -1; // a share: the app names no rights
        fs_tree_["/ntfs1"] = {entry("Fotos", "dir", 0, 60, false),
                              entry("Urlaub 2026.zip", "file", 2140, 61, false)};
        // what was downloaded (20.12.2026: "Größte Dateien" and the QR code for the browser)
        fs_tree_["/data/Downloads"] = {entry("backup-ntfs.img", "file", 32212, 9, true),
                                       entry("beispiel-payload.elf", "file", 0.81, 1, true),
                                       entry("Beispielspiel.pkg", "file", 7340, 1, true),
                                       entry("notizen.txt", "file", 0.002, 3, true),
                                       entry("Sammlung.zip", "file", 256, 4, true),
                                       entry("Urlaubsfoto.jpg", "file", 3.3, 0, true),
                                       entry("Werkzeuge.7z", "file", 48, 5, true)};
        fs_tree_["/data"] = {
            entry("Bilder", "dir", 0, 1, true), entry("Downloads", "dir", 0, 0, true),
            entry("homebrew", "dir", 0, 1, true), entry("PS5-Cooling-Center", "dir", 0, 0, false)};
        // pictures to look at (20.12.2026), and two folders pinned among the places
        fs_tree_["/data/Bilder"] = {entry("Abendhimmel.jpg", "file", 3.4, 1, true),
                                    entry("Bildschirmfoto.png", "file", 1.2, 2, true),
                                    entry("Animation.gif", "file", 0.8, 3, true)};
        FsBookmark pictures;
        pictures.label = "Bilder";
        pictures.path = "/data/Bilder";
        FsBookmark backup;
        backup.label = "Spiele-Backup";
        backup.path = "/ntfs0/Spiele-Backup";
        data_.fs_bookmarks = {pictures, backup};
        fs_tree_["/"] = {entry("data", "dir", 0, 0, true), entry("mnt", "dir", 0, 0, true),
                         entry("system", "dir", 0, 30, true), entry("user", "dir", 0, 0, true)};
    }

    // Spielzeit, Spielstände and Sicherungen: a few weeks of play, two users with saves, two
    // backups of games.
    void fill_phase4()
    {
        fill_fan_curve();
        fill_long_history();
        Playtime &p = data_.playtime;
        p.loaded = true;
        p.now = 1793275200; // 29.10.2026 12:00 UTC
        struct Seed
        {
            const char *id, *name;
            int days_ago, hour, minutes, cpu;
        };
        static const Seed kSeeds[] = {
            {"PPSA01325", "Lantern Pass", 0, 9, 95, 71},
            {"CUSA18842", "Iron Tide", 1, 20, 140, 68},
            {"PPSA01325", "Lantern Pass", 2, 18, 60, 70},
            {"PPSA04311", "Harbor Lights", 3, 21, 45, 66},
            {"CUSA18842", "Iron Tide", 4, 19, 210, 69},
            {"PPSA01325", "Lantern Pass", 6, 17, 30, 70},
            {"CUSA12100", "Pixel Garden", 8, 15, 25, 58},
            {"CUSA18842", "Iron Tide", 9, 22, 120, 72},
            {"PPSA04311", "Harbor Lights", 11, 20, 80, 67},
            {"PPSA01325", "Lantern Pass", 12, 19, 150, 71},
            {"CUSA12100", "Pixel Garden", 20, 16, 40, 57},
        };
        for (const Seed &s : kSeeds)
        {
            PlaySession x;
            x.id = s.id;
            x.name = s.name;
            x.start =
                p.now - static_cast<std::int64_t>(s.days_ago) * 86400 - 12 * 3600 + s.hour * 3600;
            x.end = x.start + s.minutes * 60 + 300;
            x.play = s.minutes * 60;
            x.cpu_max = s.cpu;
            x.soc_max = s.cpu - 3;
            x.fan_avg = 34;
            // measured under the automatic mode: hotter sessions spend longer above the target
            x.auto_s = x.play;
            x.over_s = s.cpu >= 70 ? x.play * (s.cpu - 66) / 30 : 0;
            x.jumps = x.play / 600 + (s.cpu >= 70 ? 4 : 1);
            p.sessions.insert(p.sessions.begin(), x);
        }
        p.total = static_cast<int>(p.sessions.size());
        p.kept = 2000;
        p.live = true;
        p.live_state = "front";
        p.current.id = "CUSA18842";
        p.current.name = "Iron Tide";
        p.current.start = p.now - 2400;
        p.current.play = 2280;
        p.current.cpu_max = 69;
        p.current.soc_max = 66;
        p.current.auto_s = 2280;
        p.current.over_s = 120;
        p.current.jumps = 5;

        Saves &s = data_.saves;
        s.loaded = true;
        struct Title
        {
            const char *uid, *id, *name, *platform;
            double mb;
            bool installed;
        };
        static const Title kTitles[] = {
            {"10000001", "PPSA01325", "Lantern Pass", "PS5", 48.2, true},
            {"10000001", "PPSA04311", "Harbor Lights", "PS5", 12.5, true},
            {"10000001", "CUSA18842", "Iron Tide", "PS4", 3.1, true},
            {"10000002", "CUSA12100", "Pixel Garden", "PS4", 0.8, false},
        };
        for (const char *uid : {"10000001", "10000002"})
        {
            SaveUser u;
            u.uid = uid;
            u.name = std::string(uid) == "10000001" ? "Mira" : "Jonas";
            for (const Title &x : kTitles)
            {
                if (std::string(x.uid) != uid)
                    continue;
                SaveTitle st;
                st.uid = uid;
                st.id = x.id;
                st.name = x.name;
                st.platform = x.platform;
                st.installed = x.installed;
                st.bytes = static_cast<std::uint64_t>(x.mb * 1e6);
                st.mtime = p.now - 86400;
                st.slots.push_back(
                    {std::string(x.platform) == "PS4" ? "save" : "SaveData", st.bytes, st.mtime});
                if (std::string(x.id) == "PPSA01325")
                    st.slots.push_back({"sce_sdmemory", 6291456, st.mtime});
                u.bytes += st.bytes;
                u.titles.push_back(st);
            }
            s.users.push_back(u);
        }
        {
            // ProsperoEden's saves: plain files, one title of a made-up user (07.12.2026)
            SaveUser pe;
            pe.uid = "00000000";
            pe.name = "ProsperoEden";
            pe.emulator = true;
            SaveTitle st;
            st.uid = pe.uid;
            st.id = "PPSA99008";
            st.name = "ProsperoEden";
            st.platform = "ProsperoEden";
            st.emulator = true;
            st.files = 37;
            st.bytes = 4718592;
            st.mtime = p.now - 7200;
            pe.bytes = st.bytes;
            pe.titles.push_back(st);
            s.users.push_back(pe);
        }
        s.automatic.known = true;
        s.automatic.enabled = true;
        s.automatic.target = "/mnt/usb0";
        s.automatic.keep = 3;
        s.automatic.last_when = p.now - 1800;
        s.automatic.last_id = "PPSA04311";
        s.automatic.last_result = "done";
        s.automatic.last_text = "Gesichert: 3 Datei(en), 12 MB.";
        SaveDrive usb;
        usb.mount = "/mnt/usb0";
        usb.label = "usb0";
        usb.free_bytes = static_cast<std::uint64_t>(247e9);
        SaveDrive ssd;
        ssd.mount = "/user";
        ssd.label = "Interne SSD";
        ssd.free_bytes = static_cast<std::uint64_t>(612e9);
        s.drives = {usb, ssd};
        SaveBackup b;
        b.created = p.now - 3 * 86400;
        b.path = "/mnt/usb0/PS5-Sicherung/Spielstände/2026-10-26_1830";
        b.mount = "/mnt/usb0";
        b.label = "usb0";
        b.kind = "backup";
        b.bytes = static_cast<std::uint64_t>(63.8e6);
        b.user_names = {"Mira"};
        for (const Title &x : kTitles)
        {
            if (std::string(x.uid) != "10000001")
                continue;
            SaveTitle st;
            st.uid = x.uid;
            st.id = x.id;
            st.name = x.name;
            st.platform = x.platform;
            st.bytes = static_cast<std::uint64_t>(x.mb * 1e6);
            b.titles.push_back(st);
        }
        SaveBackup au = b;
        au.created = p.now - 1800;
        au.path = "/mnt/usb0/PS5-Sicherung/Spielstände/2026-10-29_1800_auto_PPSA04311";
        au.kind = "auto";
        au.titles.erase(au.titles.begin());
        au.titles.resize(1);
        au.bytes = au.titles[0].bytes;
        s.backups.push_back(au);
        // three older automatic ones of the same game: with "keep 3" the next backup thins out two
        for (int i = 1; i <= 3; ++i)
        {
            SaveBackup older = au;
            older.created = au.created - i * 86400;
            older.path = "/mnt/usb0/PS5-Sicherung/Spielstände/2026-10-2" + std::to_string(9 - i) +
                         "_1800_auto_PPSA04311";
            s.backups.push_back(older);
        }
        s.backups.push_back(b);
        SaveBackup undo = b;
        undo.created = p.now - 9 * 86400;
        undo.path = "/mnt/usb0/PS5-Sicherung/Spielstände/2026-10-20_2110-vorher";
        undo.kind = "undo";
        undo.titles.resize(1);
        undo.bytes = undo.titles[0].bytes;
        s.backups.push_back(undo);
        // the oldest one holds the whole console of that day: more games than the list shows at
        // first, most of them no longer on the console
        SaveBackup whole = b;
        whole.created = p.now - 12 * 86400;
        whole.path = "/mnt/usb0/PS5-Sicherung/Spielstände/2026-10-17_0915";
        for (const char *more :
             {"Glass Meridian", "Northwind Rally", "Salt and Ember", "Quiet Orbit", "Mossy Hollow",
              "Neon Ferry", "Violet Engine", "Drift Signal", "Amber Vault", "Tidal Runner",
              "Paper Comet", "Hollow Pines", "Signal Coast"})
        {
            SaveTitle st;
            st.uid = "10000001";
            st.id = "PPSA0" + std::to_string(5100 + 37 * static_cast<int>(whole.titles.size()));
            st.name = more;
            st.platform = "PS5";
            st.installed = false;
            st.bytes = static_cast<std::uint64_t>((4 + 3 * whole.titles.size()) * 1e6);
            whole.titles.push_back(st);
        }
        whole.bytes = 0;
        for (const SaveTitle &t : whole.titles)
            whole.bytes += t.bytes;
        s.backups.push_back(whole);
        s.auto_series = auto_series(s.backups);
        const struct
        {
            const char *name;
            double mb;
            int ago_h;
        } kZips[] = {{"PPSA19015_sce_sdmemory_20261119-100716.zip", 1.05, 2},
                     {"PPSA01325_SaveData_20261118-210501.zip", 48.2, 20},
                     {"PPSA01325_sce_sdmemory_20261118-210501.zip", 6.3, 20},
                     {"CUSA18842_save_20261115-164012.zip", 3.1, 90},
                     {"PPSA07777_SaveData_20261112-083000.zip", 0.4, 160}};
        for (const auto &x : kZips)
        {
            SaveZip z;
            z.mount = "/mnt/usb0";
            z.label = "usb0";
            z.name = x.name;
            z.bytes = static_cast<std::uint64_t>(x.mb * 1e6);
            z.created = p.now - static_cast<std::int64_t>(x.ago_h) * 3600;
            s.zips.push_back(z);
        }

        GameBackups &g = data_.game_backups;
        g.loaded = true;
        GameBackup a;
        a.path = "/mnt/usb0/PS5-Sicherung/Spiele/PPSA01325_Lantern_Pass";
        a.name = "Lantern Pass";
        a.drive = "usb0";
        a.type = "Ordner";
        a.size_bytes = static_cast<std::uint64_t>(41.7e9);
        a.modified = p.now - 5 * 86400;
        a.sums = true;
        GameBackup c = a;
        c.path = "/mnt/usb0/PS5-Sicherung/Spiele/CUSA18842_Iron_Tide";
        c.name = "Iron Tide";
        c.size_bytes = static_cast<std::uint64_t>(22.7e9);
        c.modified = p.now - 12 * 86400;
        c.sums = false;
        c.unfinished = true;
        g.backups = {a, c};
    }

    // The internal SSD, a USB drive that can be ejected, the M.2 drive that cannot.
    void fill_volumes()
    {
        struct Seed
        {
            const char *label, *path;
            double total_gb, free_gb;
            bool eject;
        };
        static const Seed kSeeds[] = {
            {"Interne SSD", "/user", 1840.0, 612.4, false},
            {"usb0", "/mnt/usb0", 2000.4, 247.1, true},
            {"M.2-Erweiterung", "/mnt/ext1", 1000.2, 388.6, false},
        };
        for (const Seed &s : kSeeds)
        {
            Volume v;
            v.label = s.label;
            v.path = s.path;
            v.total_bytes = static_cast<std::uint64_t>(s.total_gb * 1e9);
            v.free_bytes = static_cast<std::uint64_t>(s.free_gb * 1e9);
            v.used_bytes = v.total_bytes - v.free_bytes;
            v.ejectable = s.eject;
            data_.volumes.push_back(v);
        }
        data_.volumes_loaded = true;
        data_.usb_eject.loaded = data_.usb_eject.available = true;
        fill_system();
    }

    // System: what the console app answers, invented but shaped like it (PS5 Pro, WLAN, a 4K
    // television).
    void fill_system()
    {
        SystemData &d = data_.system_data;
        d.system =
            R"({"ok":true,"model":"CFI-7021 B01Y","serial_masked":"••••8023","firmware_raw":"0x12000043","firmware_version":"12.00",)"
            R"("firmware_group":"12.00-12.70","app_version":"2.1.0","firmware_reported":"12.000.043","uptime_sec":7425,)"
            R"("network":{"probed":true,"up":true,"kind":"wlan","ip":"192.168.1.20","ssid":"Heimnetz-5G","signal_pct":86,"band_ghz":5,"link_mbit":866},)"
            R"("display":{"name":"Wohnzimmer-TV","width":3840,"height":2160,"refresh_hz":60,"hdr":true},)"
            R"("controller":{"in_use":true,"press_age_s":4,"battery_pct":80,"charging":false,"from_log":true,"restored":false,"age_s":30},)"
            R"("console_name":"PS5-054","locale":{"language":4,"time_zone":61,"timezone_offset_min":3600,"utc_offset_raw":3600,"summer_time":false,"local_offset_min":60,"region_code":"EU"},)"
            R"("memory":{"rss_mb":297.8,"kernel_mb":314,"wire_mb":411.8,"swap_mb":0,"pt_cpu_used":4996,"pt_cpu_total":9216,"pt_gpu_used":141,"pt_gpu_total":9216,)"
            R"("processes":[{"name":"PPSA01325 eboot.bin","used_mb":10480,"total_mb":13312},{"name":"NPXS40087 SceShellUI.elf","used_mb":612,"total_mb":1024},)"
            R"({"name":"ps5tm.elf","used_mb":298,"total_mb":512},{"name":"shadowmountplus.elf","used_mb":42,"total_mb":64}]},)"
            R"("power_state":{"mode":"BIG_APP","idle_s":12,"age_s":3}})";
        show_serial();
        d.status =
            R"({"ok":true,"temperatures":{"hottest_c":71,"gpu_valid":true,"gpu_c":66},)"
            R"("load":{"cores":[38,41,22,57,12,9,30,25],"cpus":[40,36,44,38,20,24,61,53,14,10,8,10,33,27,26,24],"system_cpu_mask":49152,)"
            R"("cpu_mode":"Spiel",)"
            R"("live_clocks":{"gfx_mhz":2350,"gfx_limit_mhz":2350,"mem_mhz":2250,"fabric_mhz":1600},"soc_power_valid":true,"soc_power_w":182.4},)"
            R"("power":{"valid":true,"live_w":196.0,"gpu_w":121.5,"mem_w":18.2,"rails":[{"name":"GFX","w":121.5,"v":0.86,"a":141.3}]},)"
            R"("fps":{"state":"aus"},"adapters":{"tile":"installed"},"messages":{"tile":"Die Kachel ist auf dem Startbildschirm."}})";
        d.health =
            R"({"ok":true,"weeks":6,"verdict_ready":true,"weeks_usable":5,"weeks_needed":4,"since_ms":1790000000000,)"
            R"("older_weeks":4,"delta_c":1.4,"baseline_c":69.8,"current_c":71.2})";
        d.config = system_config_json();
        d.channels =
            R"({"ok":true,"channel_count":8,"channels":[[61,62,63],[58,59,59],[66,66,67],[52,52,53],[70,71,71],[49,49,50],[63,64,64],[55,55,56]]})";
        d.diag =
            R"({"ok":true,"host_test":false,"scepad":{"init":true,"open":true,"read_state":true,"get_handle":true,"set_lightbar":true,)"
            R"("reset_lightbar":true,"set_process_privilege":true},"hid":{"resolved":true,"dev_hid_present":true,)"
            R"("dev_bluetooth_hid_present":true,"hidcontrol_get_battery_state":true,"hidcontrol_init":true,"bluetoothhid_init":false}})";
        d.drives = demo_drives_ ? demo_drives_json() : std::string();
        d.qr = R"({"ok":true,"url":"http://192.168.1.20:8086/","svg":")" + invented_qr(7, true) +
               R"("})";
        ++d.seq;
    }

    // A console with a drive: a PS2-DVD in it, one image made earlier, one dump of the Disc tab on
    // the USB drive.
    void fill_disc()
    {
        DiscState &d = data_.disc;
        d.loaded = d.has_drive = d.enabled = true;
        d.drive = "ok";
        d.present = d.has_title = d.dumpable = true;
        d.type = "PS2-DVD";
        d.serial = "SLES-50330";
        d.name = "Harbor Racer (Europe)";
        d.title_state = "ok";
        d.image_bytes = static_cast<std::uint64_t>(3.9e9);
        d.dir = "/data/PS5-Cooling-Center/disc";
        d.redump = true;
        d.events = {"Disc eingelegt: PS2-DVD, SLES-50330", "Laufwerk eingeschaltet"};
        DiscImage img;
        img.name = "Quiet Orbit (Europe).iso";
        img.serial = "SLES-51002";
        img.crc32 = "5A1C93E4";
        img.size = static_cast<std::uint64_t>(4.2e9);
        img.verified = true;
        d.images = {img};

        DumpState &m = data_.dump;
        m.loaded = true;
        m.settings.valid = true;
        m.settings.target = "/mnt/usb0";
        m.settings.subdir = "homebrew";
        DumpTarget ssd;
        ssd.mount = "/user";
        ssd.label = "Interne SSD";
        ssd.fs = "nullfs";
        ssd.free_bytes = static_cast<std::uint64_t>(1.83e12);
        ssd.console = true;
        DumpTarget usb;
        usb.mount = "/mnt/usb0";
        usb.label = "usb0";
        usb.fs = "exfatfs";
        usb.free_bytes = static_cast<std::uint64_t>(247e9);
        m.targets = {ssd, usb};
        DumpQueueItem q;
        q.id = "CUSA12100";
        q.name = "Pixel Garden";
        q.state = "pending";
        q.disc_out = true;
        // settings of its own: decrypted and signed, the dump settings leave both off
        q.custom = q.decrypt = q.fself = true;
        q.ps4_split = 1;
        m.queue.items = {q};

        DumpList &l = data_.dumps;
        l.loaded = l.ever = true;
        DumpEntry e;
        e.mount = "/mnt/usb0";
        e.dir = "homebrew";
        e.folder = "CUSA12100-app0_Pixel_Garden";
        e.title_id = "CUSA12100";
        e.title = "Pixel Garden";
        e.state = "done";
        e.kind = "game";
        e.bytes = static_cast<std::uint64_t>(0.9e9);
        e.decrypt = e.fself = true;
        l.dumps = {e};
    }

    // Every area on the tile's own picture; Spiele has one of the user's as well (set aside).
    void fill_backdrops()
    {
        static const char *const kLabels[kBackdropAreas] = {
            "Kühlung", "Spiele", "Dateimanager", "Payloads", "System", "Profil", "Protokoll"};
        data_.backdrops.clear();
        for (int i = 0; i < kBackdropAreas; ++i)
        {
            BackdropSetting b;
            b.id = backdrop_name(i);
            b.label = kLabels[i];
            b.custom = i == 1;
            b.stamp = b.custom ? "1793098000-412000" : "";
            data_.backdrops.push_back(b);
        }
        data_.backdrops_loaded = true;
        backdrops().apply(data_.backdrops);
    }

    void fill_payloads()
    {
        struct File
        {
            const char *source, *mount, *where, *name;
            double mb;
            bool valid;
        };
        static constexpr File kFiles[] = {
            {"internal", "", "Intern", "ShadowMountPlus_1.7beta7.elf", 2.5, true},
            {"internal", "", "Intern", "ShadowMountPlus_1.7beta10.elf", 3.6, true},
            {"internal", "", "Intern", "PKG-Manager_v1.5.1.elf", 2.0, true},
            {"internal", "", "Intern", "pldmgr_v0.6.3.elf", 2.8, true},
            {"internal", "", "Intern", "nanodns_v0.4.elf", 0.13, true},
            {"internal", "", "Intern", "kaputt.elf", 0.0, false},
            {"usb", "/mnt/usb0", "usb0", "ps5debug_v1.0b5.elf", 1.1, true},
            // the same name as an internal one: the page offers to replace it
            {"usb", "/mnt/usb0", "usb0", "nanodns_v0.4.elf", 0.14, true},
        };
        for (const File &f : kFiles)
        {
            PayloadFile p;
            p.source = f.source;
            p.mount = f.mount;
            p.where = f.where;
            p.name = f.name;
            p.size = static_cast<std::uint64_t>(f.mb * 1e6);
            p.mtime = 1792448650;
            p.valid = f.valid;
            if (!f.valid)
                p.why = "kein ELF (falscher Anfang)";
            data_.payload_files.push_back(p);
        }
        data_.payload_files_loaded = true;
        data_.payload_profiles = {
            {"start",
             "Nach dem Start",
             {"ShadowMountPlus_1.7beta10.elf", "!2000", "nanodns_v0.4.elf"}},
            {"pkg", "Pakete installieren", {"PKG-Manager_v1.5.1.elf"}},
        };
        data_.profile_startup = "start";
        data_.profiles_loaded = true;
        data_.klog_files = {{"aufnahme-2026-10-30_2214.log", "rec", 4200000, 1793398440, false},
                            {"auszug-2026-10-29_1931.log", "save", 86000, 1793302260, false}};
        data_.klog_files_loaded = true;
        data_.own_pictures = {
            {"/mnt/usb0/Profilbilder/urlaub.jpg", "urlaub.jpg", "usb0", 2400000},
            {"/data/PS5-Cooling-Center/Profilbilder/katze.png", "katze.png", "Konsole", 880000}};
        data_.own_pictures_loaded = true;
        data_.profile.loaded = true;
        data_.profile.valid = true;
        data_.profile.username = "Spieler1";
        data_.profile.uid_hex = "1EA2F4D9";
        data_.profile.console_name = "PS5-054";
        data_.profile.model = "PS5 Pro (CFI-7021)";
        data_.profile.name_max = 16;
        data_.profile.can_rename = true;
        data_.account.loaded = true;
        data_.account.activated = true;
        data_.account.username = "Spieler1";
        data_.account.slots = {{1, "Spieler1", true}, {3, "Gast", false}};
        data_.avatars = {
            {"01-neon-portraet.jpg", "Neon-Porträt"}, {"02-neon-fuchs.jpg", "Neon-Fuchs"},
            {"03-neon-roboter.jpg", "Neon-Roboter"},  {"04-neon-pilz.jpg", "Neon-Pilz"},
            {"05-blau-astronaut.jpg", "Astronaut"},   {"06-blau-katze.jpg", "Katze"},
            {"07-gruen-drache.jpg", "Drache"},        {"08-gold-loewe.jpg", "Löwe"}};
        data_.running = {{236, "PS5 Cooling & System Center - Pro (diese App)", 25, true, ""},
                         {194, "shadowmountplus.elf", 101, false, "ShadowMountPlus_1.7beta10.elf"},
                         {121, "nanodns.elf", 2, false, ""},
                         {114, "elfldr.elf", 15, false, ""},
                         {112, "ftpsrv.elf", 3, false, ""},
                         {111, "klogsrv.elf", 2, false, ""},
                         {106, "kstuff.elf", 4, false, ""}};
    }

    void fill_store()
    {
        struct Item
        {
            const char *id, *name, *version, *category, *description, *installed;
            bool update;
            const char *owner; // invented accounts: a picture for some, none for others
            bool avatar;
        };
        static constexpr Item kItems[] = {
            {"shadowmountplus", "ShadowMountPlus", "1.7beta7", "Utilities & Tools",
             "Ein automatischer Mounter für Spiele-Abbilder im Hintergrund.", "1.7beta7", false,
             "mountsmith", true},
            {"pldmgr", "pldmgr", "v0.6.4", "Utilities & Tools",
             "Payloads verwalten und automatisch laden.", "v0.6.3", true, "loadkeeper", true},
            {"ps5upload", "ps5upload", "v8.4.0", "Networking & Servers",
             "Schnelle Übertragung vom Rechner auf die PS5 (braucht die PC-App).", "", false,
             "uplinker", true},
            {"ftpsrv", "ftpsrv", "v0.15", "Networking & Servers", "FTP-Server auf Port 2121.", "",
             false, "portwright", false},
            {"kstuff", "kstuff", "v1.6.7", "System & Jailbreak", "Kernel-Hilfen für den Jailbreak.",
             "", false, "", false},
            {"elfldr", "elfldr", "v0.21", "Loaders", "Der ELF-Loader auf Port 9021.", "", false,
             "portwright", false},
        };
        std::size_t seed = 3;
        for (const Item &i : kItems)
        {
            StoreItem s;
            s.id = i.id;
            s.name = i.name;
            s.filename = std::string(i.name) + "_" + i.version + ".elf";
            s.version = i.version;
            s.category = i.category;
            s.description = i.description;
            s.installed_version = i.installed;
            if (!s.installed_version.empty())
                s.installed_file = s.filename;
            s.update = i.update;
            s.owner = i.owner;
            s.avatar = i.avatar;
            if (s.avatar)
                covers().deliver(avatar_key(s.owner), invented_cover(seed++));
            data_.store.push_back(s);
        }
        data_.store_loaded = true;
    }

    void fill_logs()
    {
        static constexpr const char *kLog[][3] = {
            {"INFO", "target_temp_changed", "Zieltemperatur auf 75 °C gesetzt."},
            {"INFO", "library_after_exit",
             "Start von Crash Bandicoot 4 (PPSA02433) vorgemerkt, sobald FAKE86921 beendet ist."},
            {"INFO", "playtime_session", "Spielzeit: Titel PPSA02433 – Sitzung beginnt."},
            {"WARN", "fan_threshold_overridden",
             "Die Konsole hat die Lüftereinstellung auf 91 °C gesetzt. Zurückgestellt auf 80 °C."},
            {"INFO", "fan_threshold_applied",
             "An die Konsole übergeben: 78 °C – Durchschnitt 71,4 °C, gewünschte Drehzahl 46 %."},
            {"ERROR", "paystore_fetch_failed",
             "Die Liste der Payloads ließ sich nicht laden (Zeitüberschreitung)."},
            {"INFO", "paystore_fetched",
             "Payload-Liste geladen: 34 Payloads."}, /* as src/paystore.c writes it */
        };
        std::int64_t t = 1793114617243;
        for (const auto &line : kLog)
        {
            data_.log.push_back({t, line[0], line[1], line[2]});
            t += 41000;
        }
        add_klog_lines(40);
    }

    void add_klog_lines(int count)
    {
        static constexpr const char *kLines[] = {
            "icc_fan_get_fan_manual_duty: duty: 0000",
            "[dce-ft:1131 Info]<236>0x0: opened",
            "[dce-ft:1303 Info]<236>0x0: closed",
            "[SceShellUI] I/PSM.UI : SceneQ : Loaded[0.00msec] : SplashScreen.FAKE86921 : "
            "SplashScreen",
            "[SceLncService] launchApp(PPSA02433)",
            "[AvControl] Waiting for the pstate event : done",
            "[Syscore Umd] Set memory pstate (hasRunningGame=1, hasRunningMiniApp=0, "
            "isSplashDisplayed=0)",
        };
        std::vector<KlogLine> fresh;
        for (int i = 0; i < count; ++i)
        {
            ++klog_n_;
            fresh.push_back({klog_n_, 1793116465587 + klog_n_ * 480, kLines[klog_n_ % 7]});
        }
        klog_append(data_.klog, fresh, kKlogKeep);
    }

    void step_selftest()
    {
        SelfTest &t = data_.selftest;
        if (t.state != "running")
            return;
        ++t.elapsed_s;
        const int pct = std::min(20 + t.elapsed_s * 4, 62);
        t.samples.push_back(pct);
        t.peak_pct = std::max(t.peak_pct, pct);
        t.rise_pct = t.peak_pct - t.baseline_pct;
        if (t.elapsed_s >= 12)
        {
            t.state = "finished";
            t.verdict = "responds";
            t.why = "Der Lüfter reagiert.";
        }
    }

    void step_store()
    {
        StoreJob &job = data_.store_job;
        if (job.state != "running")
            return;
        job.done = std::min(job.total, job.done + job.total * 0.18);
        if (job.done >= job.total)
        {
            job.state = "done";
            for (StoreItem &s : data_.store)
            {
                if (s.id == job.id)
                {
                    s.installed_version = s.version;
                    s.update = false;
                }
            }
            notice(Notice::Kind::success, "„" + job.name + "“ geladen");
        }
    }

    void notice(Notice::Kind kind, std::string title, std::string body = {})
    {
        Notice n;
        n.kind = kind;
        n.title = std::move(title);
        n.body = std::move(body);
        notices_.push_back(n);
    }

    void changed()
    {
        ++data_.serial;
    }

    Snapshot data_;
    float scan_left_ = 0.0f;
    std::deque<Notice> notices_;
    float clock_ = 0.0f;
    float su_left_ = 0.0f;               // the self-update's next step (PC preview)
    bool su_choice_given_ = false;       // the update came with a choice about the older copies
    std::vector<std::string> su_choice_; // ... the copies the new version replaces
    std::vector<std::string> cj_ids_;    // the copies the running replacement takes
    int cj_step_ = 0;                    // 0 wait, 1 the app's file, 2 Payload Manager, 3 end
    float cj_left_ = 0.0f;
    bool pm_tried_ = false;           // the Payload Manager is busy at its first try (PC preview)
    float handover_left_ = 0.0f;      // the next game the hand-over of the old PS4Mount games moves
    float sv_left_ = 0.0f;            // the next game of a saves job of several games (PC preview)
    std::vector<std::string> sv_ids_; // ... and the title ids of its games, in their order
    int save_plan_answers_ = 0;       // SaveImportPlan::answer
    std::vector<std::string> handover_queue_; // title ids the running hand-over still takes
    float second_ = 0.0f;
    int pending_target_ = 0;
    float target_at_ = 0.0f;
    std::string closing_;
    float close_at_ = 0.0f;
    float eject_at_ = 0.0f;
    std::map<std::string, std::vector<FsEntry>> fs_tree_;
    float largest_at_ = 0.0f; // when "Größte Dateien" is done walking (0: it is not walking)
    std::uint64_t fs_seq_ = 0;
    std::string mock_text_;  // the text a save put in (the next view shows it)
    std::string mock_empty_; // a text file just made: its view is empty
    std::int64_t klog_n_ = 51400;
    std::uint64_t plan_ticket_ = 0;
    Tool plan_tool_ = Tool::copy;
    std::string plan_id_;
    float plan_at_ = 0.0f;
    std::uint64_t check_ticket_ = 0;
    std::string check_body_;
    float check_at_ = 0.0f;
    std::vector<QueueItem>
        queue_; // the queue of conversions (invented; a few entries stand in it from the start)
    bool queue_run_ = false;
    int queue_next_ = 1;
    std::uint64_t orig_plan_ticket_ = 0;
    std::string orig_plan_id_;
    float orig_plan_at_ = 0.0f;
    std::uint64_t orig_check_ticket_ = 0;
    std::string orig_check_id_, orig_check_dest_;
    float orig_check_at_ = 0.0f;
    std::vector<MockOrig> orig_items_; // newest first
    int demo_overheat_ = 0;            // PS5CC_DEMO_OVERHEAT: 0 none
    bool demo_drives_ = false;    // PS5CC_DEMO_DRIVES: the drive probe is on, with invented drives
    bool serial_full_ = false;    // the System page shows the serial number whole
    bool smp_update_off_ = false; // "Ja" to the ShadowMountPlus question was given
};

Source *g_source = nullptr;

} // namespace

Source &source()
{
    if (g_source == nullptr)
    {
        static MockSource mock;
        g_source = &mock;
    }
    return *g_source;
}

void set_source(Source *source)
{
    g_source = source;
}

static char g_decimal_point = ',';

void set_decimal_point(char sign)
{
    g_decimal_point = sign;
}

std::string format_decimal(float value, int decimals)
{
    char text[32];
    std::snprintf(text, sizeof(text), "%.*f", decimals, static_cast<double>(value));
    for (char &c : text)
    {
        if (c == '.')
            c = g_decimal_point;
    }
    return text;
}

// Binary units, as the browser and the app's own messages count them (1 GB = 1024^3 bytes): the
// same size reads the same on both surfaces (review of 21.11.2026: a 1 TB stick showed "931 GB" in
// the browser and "1,00 TB" here).
std::string format_bytes(std::uint64_t bytes)
{
    const double b = static_cast<double>(bytes);
    constexpr double kK = 1024.0, kM = kK * 1024.0, kG = kM * 1024.0, kT = kG * 1024.0;
    if (b >= kT)
        return format_decimal(static_cast<float>(b / kT), 2) + " TB";
    if (b >= kG)
        return format_decimal(static_cast<float>(b / kG), 1) + " GB";
    if (b >= kM)
        return format_decimal(static_cast<float>(b / kM), 0) + " MB";
    if (b >= kK)
        return format_decimal(static_cast<float>(b / kK), 0) + " KB";
    return std::to_string(bytes) + " B";
}

std::string format_rate(std::uint64_t bytes_per_second)
{
    const double b = static_cast<double>(bytes_per_second);
    constexpr double kM = 1024.0 * 1024.0; // binary, as format_bytes
    if (b >= kM)
        return format_decimal(static_cast<float>(b / kM), b >= 10.0 * kM ? 0 : 1) + " MB/s";
    return std::to_string(std::max<std::uint64_t>(1, bytes_per_second / 1024)) + " KB/s";
}

std::string format_eta(int seconds)
{
    if (seconds <= 0)
        return "";
    if (seconds < 60)
        return std::to_string(seconds) + " Sek.";
    const int h = seconds / 3600;
    const int m = (seconds % 3600) / 60;
    if (h == 0)
        return std::to_string(m) + " Min.";
    return std::to_string(h) + " Std. " + (m < 10 ? "0" : "") + std::to_string(m) + " Min.";
}

std::string format_job_title(const std::string &kind, int items_done, int items)
{
    const char *verb = kind == "move" ? "Verschiebe" : kind == "delete" ? "Lösche" : "Kopiere";
    if (kind == "unpack")
        return "Entpacken"; // always one archive
    if (items <= 0)
        return kind == "move" ? "Verschieben" : kind == "delete" ? "Löschen" : "Kopieren";
    if (items == 1)
        return std::string(verb) + " 1 Datei/Ordner";
    return std::string(verb) + " " + std::to_string(std::min(items_done + 1, items)) + " von " +
           std::to_string(items) + " Dateien/Ordnern";
}

std::string format_job_route(const std::string &kind, const std::string &from,
                             const std::string &dest)
{
    if (kind == "delete")
        return from.empty() ? "" : "Ordner: " + from;
    if (dest.empty())
        return "";
    return from.empty() ? "Ziel: " + dest : "von " + from + " nach " + dest;
}

std::string format_job_amount(const std::string &kind, int files_done, int files_total,
                              int folders_done, const std::string &lead)
{
    const std::string gone = kind == "delete" && folders_done > 0
                                 ? std::to_string(folders_done) + " Ordner gelöscht"
                                 : std::string();
    if (lead.empty() && files_total <= 0 && !gone.empty())
        return gone;
    const std::string files = lead.empty() ? std::to_string(files_done) + " von " +
                                                 std::to_string(files_total) + " Dateien"
                                           : lead;
    return gone.empty() ? files : files + " · " + gone;
}

namespace
{
// "13.60" -> 1360; -1 when it is no firmware number
int fw_number(const std::string &v)
{
    const std::size_t dot = v.find('.');
    if (dot == std::string::npos || dot == 0 || dot > 2 || v.size() != dot + 3)
        return -1;
    int n = 0;
    for (std::size_t i = 0; i < v.size(); i++)
    {
        if (i == dot)
            continue;
        if (v[i] < '0' || v[i] > '9')
            return -1;
        n = n * 10 + (v[i] - '0');
    }
    return n;
}
} // namespace

FwFit fw_fit(const Game &g)
{
    FwFit fit;
    const int need = fw_number(g.system_ver), console = fw_number(g.console_fw);
    if (g.platform == "PS4" || need < 0 || console < 0 || need <= console)
        return fit;
    fit.newer = true;
    const int sdk = fw_number(g.run_sdk);
    fit.fits = sdk >= 0 && sdk <= console;
    return fit;
}

std::string format_playtime(std::uint64_t seconds)
{
    if (seconds == 0)
        return "–";
    if (seconds < 3600)
        return std::to_string((seconds + 59) / 60) + " min";
    return format_decimal(static_cast<float>(seconds) / 3600.0f, 1) + " h";
}

std::string format_clock(int minutes)
{
    const int m = ((minutes % 1440) + 1440) % 1440;
    char text[8];
    std::snprintf(text, sizeof(text), "%02d:%02d", m / 60, m % 60);
    return text;
}

std::string format_time_of_day(std::int64_t ms, int tz_offset_min)
{
    const std::int64_t s = ms / 1000 + static_cast<std::int64_t>(tz_offset_min) * 60;
    const std::int64_t day = ((s % 86400) + 86400) % 86400;
    char text[12];
    std::snprintf(text, sizeof(text), "%02d:%02d:%02d", static_cast<int>(day / 3600),
                  static_cast<int>(day / 60 % 60), static_cast<int>(day % 60));
    return text;
}

std::string format_date(std::int64_t seconds)
{
    // Civil date from days since 1970 (Howard Hinnant's algorithm): no time zone database on the
    // console.
    std::int64_t z = (seconds >= 0 ? seconds : seconds - 86399) / 86400 + 719468;
    const std::int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const std::int64_t doe = z - era * 146097;
    const std::int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const std::int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const std::int64_t mp = (5 * doy + 2) / 153;
    const int d = static_cast<int>(doy - (153 * mp + 2) / 5 + 1);
    const int m = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);
    const int y = static_cast<int>(yoe + era * 400 + (m <= 2 ? 1 : 0));
    char text[16];
    std::snprintf(text, sizeof(text), "%02d.%02d.%04d", d, m, y);
    return text;
}

bool klog_append(std::vector<KlogLine> &ring, const std::vector<KlogLine> &fresh, std::size_t keep)
{
    const std::int64_t last = ring.empty() ? 0 : ring.back().n;
    bool added = false;
    for (const KlogLine &line : fresh)
    {
        if (line.n <= last)
            continue;
        ring.push_back(line);
        added = true;
    }
    if (ring.size() > keep)
        ring.erase(ring.begin(), ring.begin() + static_cast<std::ptrdiff_t>(ring.size() - keep));
    return added;
}

} // namespace hui::ps5cc
