// ps5cc - What the console app reports, and where it comes from.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "ps5cc/backdrops.hpp"

#include <array>
#include <map>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace hui::ps5cc
{

// Whether the app on the console (the payload with its web server on port
// 8086) answers. The tile starts it when it does not.
enum class Link : std::uint8_t
{
    starting, // not answering yet: the payload was sent, waiting for it
    online,
    failed, // did not answer within the time allowed
};

struct Status
{
    bool valid = false;
    int cpu_c = -1;
    int soc_c = -1;
    int gpu_c = -1; // -1 when the console has no reading (only the Pro has one)
    int hottest_c = -1;
    float fan_pct = -1.0f; // one decimal; negative without a reading
    bool automatic = true;
    bool safety = false;
    int guard = 0; // 0 idle, 1 over-temperature, 2 regulation silent
    // The over-temperature shutdown (control.overheat): off unless the person switched it on.
    bool oh_enabled = false;
    int oh_state = 0; // 0 idle, 1 counting, 2 warning (the last seconds), 3 shutting down
    int oh_rule = 0;  // 0 none, 1 fast, 2 slow
    int oh_left_s = -1;
    int oh_hot_c = -1;
    int oh_last_rule = 0; // the last time the protection switched the console off; 0 = never
    int oh_last_hot_c = -1;
    bool night = false;
    int target_c = 0; // the target in force (a game's rule or the night target included)
    std::string game_state;
    std::string game_name;
    std::string game_id;
    bool game_foreground = false;
};

struct Game
{
    std::string id;
    std::string name;
    std::string platform;
    std::string version;
    std::string format;
    std::string system_ver;  // the firmware the game asks for (param.json; PS4 titles: param.sfo),
                             // "" when unknown
    std::string backport_fw; // PS5 with a backport applied: the firmware it carries (SDK of the
                             // eboot.bin), else ""
    std::string run_sdk;    // the SDK the game is built with: the eboot.bin's when the app read it,
                            // else the param.json's; "" when unknown (23.11.2026)
    std::string console_fw; // the console's firmware, from the same answer of the app
    std::string path;
    std::string
        cover; // where the app serves its cover ("/api/v1/library/cover?id=…"), "" when none
    std::string last_played; // ISO date as the app sends it, empty when never
    std::uint64_t size_bytes = 0;
    std::uint64_t played_s = 0;
    bool can_launch = true;
    // What the game tools may do with it (GET /api/v1/library): copy and convert are the console
    // app's own, move and unpack go through ShadowMountPlus.
    bool can_copy = false;
    bool can_convert = false;
    bool can_move = false;
    bool can_unpack = false;
    bool can_remount = false; // ShadowMountPlus can take it out and put it back (1.7beta10)
    bool smp_mounted = false; // ShadowMountPlus has it mounted now (anyone's mount: its own set-up,
                              // Kraken Mount, the app)
    // The app mounted it itself (the button) and nobody started it: the one place for a prepared
    // runtime is taken, every other launch is refused until the app lets go (smphold.c: at once
    // when a start fails, else after 30 s); GET /api/v1/library "app_mounted", 14.11.2026
    bool app_mounted = false;
    bool hold_paused = false; // its 30 s wait stands still (a game plays or a job of the app works)
    // Another mounter wants this title too ("Kraken Mount"): both write /user/app/<ID> and mount
    // /system_ex/app/<ID> (GET /api/v1/library: "conflicts", 14.11.2026); "" when none does
    std::string conflict_with;
    bool ampr_emu = false; // mods.ampr_emu: the conversion builds the AMPR index first by default
    // The game lies in AMPR packs, whatever its format (mods.zstd / mods.lz4, 17.11.2026): "zstd",
    // "lz4" or ""
    std::string packing;
    std::string disc; // installed from disc: "in" (the disc is in the drive) or "out"; "" otherwise
    bool dump_mounted = false; // the game runs (mounted), so it can be dumped
    std::string dump;          // a dump of it lies on a drive: "done", "unfinished", ""
};

// The app's two tiles (and their ids before 1.74.1, src/titleid.h): titles of their own, never
// games to list or start. Both sources skip them, so the PC preview shows what the console shows.
inline bool is_own_tile(const std::string &id)
{
    return id == "FAKE86921" || id == "FAKE86922" || id == "PPSA86921" || id == "PPSA86922";
}

enum class JobKind : std::uint8_t
{
    copy,
    convert,
    image,
    storage,  // a move or unpack by ShadowMountPlus
    deletion, // a game being deleted
    count,
};

// One step of a conversion (GET /api/v1/library/convert "stages"): state is "todo", "now", "done"
// or "stopped".
struct JobStage
{
    std::string id; // "scan", "write", "verify", "rename"
    std::string state;
    double ms = 0.0; // how long it took, or has taken so far
};

struct Job
{
    bool active = false;   // running now
    bool finished = false; // ended in this session: done, failed or cancelled
    std::string state;     // as the app says it ("scanning", "running", "done", ...)
    std::string id;        // the game's title id ("" when the app did not say); "Original danach"
    std::int64_t started_ms =
        0;              // copy, convert: when it began (the console's monotonic clock; 0: not said)
    std::string name;   // the game
    std::string detail; // where to, or what is being done
    double done = 0.0;
    double total = 0.0; // 0: unknown
    std::string error;
    bool cancellable = true; // a delete cannot be stopped; ShadowMountPlus says whether its job can
    std::string op;          // convert: "ffpfsc", "ffpkg" or "exfat"
    std::vector<JobStage> stages; // convert: the steps with the time each took
    int queue_id = 0;             // convert: the entry of the queue it runs for, else 0
    // convert: "lz4" or "zstd" while the game is packed on its way into an exFAT or ffpkg image
    // (Dump Forge, 19.11.2026); "" otherwise. Its bar then only estimates how far the writing has
    // come: the card shows a percentage, never "x of y GB".
    std::string pack;
    int pack_level = 0;
    std::string pack_runtime; // LZ4 only: "ng" or "ampr_emu"
    // convert, packing: how far the measure pass (Dump Forge's first pass over the game, the one
    // that took nearly three minutes on a 6 GB game) has come, in the app's own count (an
    // estimate, not the game's bytes). 0 for measure_total: no figure yet, the card says only that
    // the game is measured.
    double measure_done = 0.0;
    double measure_total = 0.0;
    // convert, format FPKG: the DLC packages Dump Forge builds after the game's package
    // (30.11.2026). dlc_state: "waiting", "running", "done", "failed" or "cancelled"; dlc_total 0:
    // none.
    int dlc_total = 0, dlc_done = 0, dlc_built = 0;
    std::string dlc_state, dlc_message;
};

// The game tools of Spiele → Bibliothek, in the order of their menu.
enum class Tool : std::uint8_t
{
    copy,
    convert,
    move,         // ShadowMountPlus
    unpack,       // ShadowMountPlus: an image into a dump folder
    image_unpack, // the console app's own reader: an image into a folder
    image_check,
    image_repair,
    erase,
    count,
};

// The answer to a plan request, as it came: parsed by ps5cc/plans.hpp.
struct PlanReply
{
    std::uint64_t ticket = 0; // the number request_plan() returned
    Tool tool = Tool::copy;
    std::string id;
    bool ok = false;
    std::string error; // the app's message when ok is false
    std::string json;
};

// The answer to the check before a conversion starts (POST /api/v1/library/convert/check): parsed
// by ps5cc/plans.hpp.
struct CheckReply
{
    std::uint64_t ticket = 0; // the number convert_check() returned
    bool ok = false;
    std::string error;
    std::string json;
};

// The answers to "Original danach" (18.11.2026): GET /api/v1/library/orig/plan (what may become of
// the original) and GET /api/v1/library/orig/check (is this folder fit to move it to); parsed by
// ps5cc/plans.hpp.
struct OrigReply
{
    std::uint64_t ticket = 0; // the number orig_plan() or orig_check() returned
    bool ok = false;
    std::string error; // the app's message when ok is false
    std::string json;
};

// How many of the newest entries of the jobs' history the snapshot carries (the app keeps more).
constexpr std::size_t kHistoryShown = 20;
// How many of the file manager's jobs "Ergebnisse" shows (the menu has room for about this many).
constexpr std::size_t kResultsShown = 8;

struct HistoryEntry
{
    std::int64_t t = 0; // seconds since 1970
    std::string kind;
    std::string title;
    std::string detail;
    std::string result; // done, failed, cancelled
    std::string
        error; // what went wrong; with "done" a part did not (a DLC package): shown as "teilweise"
    std::uint64_t bytes = 0;
    std::int64_t ms = 0; // how long it took
    // The file manager's jobs since 20.12.2026 (src/filemgr.c job_thread): the first entry's name,
    // how many there were, the folders, what was left out and the job's note. Older lines have
    // none of it ("3 Einträge", "nach …").
    std::string first;
    int items = 0;
    std::string from;
    std::string dest;
    int skipped = 0;
    std::string note;
};

// The cooling settings of GET /api/v1/config that the Settings page edits.
struct Config
{
    bool valid = false;
    std::string mode = "automatic";  // "automatic" or "observe"
    std::string profile = "comfort"; // "comfort" (Leise), "balanced", "cool"
    int target_min_c = 50;
    int target_max_c = 91;
    int safety_temp_c = 78;
    int safety_min_c = 72;
    int safety_max_c = 95;
    bool night_enabled = false;
    int night_start_min = 23 * 60;
    int night_end_min = 7 * 60;
    int night_target_c = 75;
    int tz_offset_min = 0;  // minutes east of UTC: the console's zone, else the web page's
    int target_temp_c = 68; // what a game profile remembers
    int warning_cpu_c = 85; // 40..110; the chip's own limit is 5 °C more (config.c)
    // the limit is never below the target + 2 °C (automatic mode)
    bool warning_follows_target = true;
    int fan_cap_pct = 100;             // 30..100: the fan's ceiling in normal operation, 100 = none
    int warning_countdown_s = 120;     // 30..900
    int fan_reapply_sec = 15;          // 1..300: the fan value is set again this often
    int telemetry_retention_days = 90; // 7..365: the long-term history keeps so many days
    // The over-temperature shutdown (off from the factory). The limits come from the app, which
    // keeps them (config.c); these are its defaults.
    bool overheat_shutdown = false;
    int overheat_fast_c = 95;  // 90..100
    int overheat_fast_s = 15;  // 10..60
    int overheat_slow_c = 85;  // 80..90
    int overheat_slow_min = 5; // 1..30
    bool lightbar_enabled = false;
    // a game waiting in the background is paused at the home screen (bgpause.c)
    bool bg_pause = true;
    // the browser app opens over the whole TV (webfull.c)
    bool web_fullscreen = false;
    // the microphone key pressed twice shows CPU temperature and fan speed (micbutton.c); the key
    // keeps its old name ps_button_status
    bool mic_status = true;
    // once a day the app looks on GitHub for a newer version (selfupdate.c; only a hint)
    bool update_check = true;
    int lightbar_warn_c = 70; // 55..90: yellow from here
    int lightbar_hot_c = 80;  // 56..95: red from here, always above yellow
    // The fullscreen app's language: "" follows the console, else de, en, es, fr, it, ru.
    std::string tv_language;
    // The version of ShadowMountPlus the person named: "" not asked yet, "auto", "old" (up
    // to 1.7beta11), "v2" (from 1.7beta12).
    std::string smp_version;
};

// GET /api/v1/update: the app's own update from its GitHub releases (selfupdate.c, 08.12.2026).
// Only what is installed is replaced: the app and the tiles that exist on the console.
struct SelfUpdateFile
{
    std::string name;
    std::string kind; // "app", "tile_fullscreen", "tile_browser"
    double size = 0.0;
    bool install = false;
};
// An older copy of the app the update also replaces (selfcopies.c, 20.12.2026): in an autoloader's
// folder (USB stick or the console's data) or a copy the Payload Manager installed from its source.
struct SelfCopy
{
    std::string id;
    std::string kind; // "autoloader", "pldmgr"
    std::string place, dir, name, version;
    int line = 0;          // its line in autoload.txt, 0 = not in it
    bool rename = false;   // the name carries the version: it gets the new one (new_name)
    std::string new_name;  // the name after the replacement ("" for the Payload Manager)
    std::string slot;      // the Payload Manager's entry
    bool local = false;    // added there by hand: replaced by the copy from the app's source
    bool declined = false; // "Nicht ersetzen" for the running version
};
// Replacing the older copies: right after the new version's start, or asked for later.
struct SelfCopiesJob
{
    std::string state = "idle"; // idle, running, done, failed
    double seq = 0.0;           // counts every finished replacement since the app's start
    double at = 0.0;            // unix seconds of the end
    std::string text, message;  // what it does now; the result ("Ersetzt: … · Nicht ersetzt: …")
    double done = 0.0, total = 0.0;
};
struct SelfUpdate
{
    bool valid = false;
    bool enabled = true;
    bool checking = false;
    bool newer = false;
    bool dismissed = false; // "Später" for this version, a day long
    std::string current, latest, url, check_error;
    double checked_at = 0.0; // unix seconds, 0 = never
    std::vector<SelfUpdateFile> files;
    // "what is new": the points under "Highlights" of the release text, German and English
    std::vector<std::string> highlights_de, highlights_en;
    bool fullscreen_tile = false; // FAKE86921 is installed (it is replaced once this app has ended)
    std::string state = "idle";   // idle, downloading, checking_files, installing, waiting,
                                  // restarting, done, failed, cancelled
    std::string file, message;
    double done = 0.0, total = 0.0;
    std::uint64_t ask_round = 0; // grows when a page asks for the update window
    // the older copies of the app (selfcopies.c): older than copies_target, the new version while
    // one is offered, else the running one
    std::vector<SelfCopy> copies;
    std::string copies_target;
    bool copies_pending =
        false; // the running version asks about them (none declined, nothing runs)
    bool copies_scanning = false;
    SelfCopiesJob copies_job;
    double self_size = 0.0; // the app's own ELF the folders need, when it must be loaded again
    bool self_kept = false; // the update left it: nothing to load
};

// GET /api/v1/games: a cooling profile kept for one game (Phase 8).
struct GameRule
{
    std::string title_id;
    std::string title_name;
    int target_c = 68;
    std::string profile = "comfort"; // comfort, balanced, cool
};

// What a group of a game's measured sessions shows (GET /api/v1/cooling/suggestions): per hour of
// play the minutes above the target and the clear fan jumps (at least 10 points), the hottest
// point that is typical for it and the mean fan speed. -1 where there is nothing to say.
struct CoolStats
{
    int n = 0; // sessions
    int over_min_h = -1;
    int jumps_h = -1;
    int hot_c = -1;
    int fan_avg = -1;
};

// One game in that answer: a suggested profile, or the effect of the one that is kept.
struct CoolSuggestion
{
    std::string id;
    std::string name;
    std::string state; // suggest, effect, measuring, collecting, fine
    int n = 0;         // measured sessions in the window
    int over_n = 0;    // ... of them often above the target
    int warn_n = 0;    // ... with the temperature warning
    CoolStats now;     // the sessions without a profile
    std::string kind;  // peaks (often above the target) or jumpy (the fan jumps often)
    std::string profile;
    int target_c = 0;
    bool hidden = false;
    bool has_rule = false;
    std::string rule_profile;
    int rule_target_c = 0;
    CoolStats before; // without the kept profile
    CoolStats after;  // with it
};

// GET /api/v1/fan/selftest
struct SelfTest
{
    std::string state = "idle";   // idle, requested, running, finished
    std::string verdict = "none"; // none, responds, no_response, aborted, not_possible
    std::string why;
    int baseline_pct = 0;
    int peak_pct = 0;
    int rise_pct = 0;
    int threshold_c = 0;
    int hottest_c = 0;
    int elapsed_s = 0;
    int limit_s = 0;
    std::vector<int> samples; // fan speed, one per second from the start
};

// One .elf the app can send to the loader (GET /api/v1/payload-files).
struct PayloadFile
{
    std::string source; // "internal" or "usb"
    std::string mount;  // usb: "/mnt/usb0"
    std::string dir;    // "" or "payloads"
    std::string name;
    std::string where; // "Intern", "USB-Speicher 1"
    std::uint64_t size = 0;
    std::int64_t mtime = 0;
    bool valid = true;
    std::string why; // why it is not valid
};

// GET /api/v1/payload-profiles: a named sequence of payload files with pauses ("!2000" = 2 s).
struct PayloadProfile
{
    std::string id; // a-z0-9-_
    std::string name;
    std::vector<std::string> items;
};

// GET /api/v1/payload-profiles/status
struct ProfileRunResult
{
    std::string item;
    bool ok = false;
    std::string message;
};
struct ProfileRun
{
    bool running = false;
    std::string id, name;
    int step = 0, total = 0;
    std::vector<ProfileRunResult> results;
};

// GET /api/v1/payloads
struct RunningPayload
{
    int pid = 0;
    std::string name;
    int memory_mb = 0;
    bool self = false;
    std::string file; // the file it was started from, when the console app started it ("" unknown)
};

// GET /api/v1/paystore
struct StoreItem
{
    std::string id;
    std::string name;
    std::string filename;
    std::string version;
    std::string category;
    std::string description;
    std::string installed_version; // "" when not downloaded
    std::string installed_file;    // the downloaded file's name
    bool update = false;           // a newer version than the one downloaded
    bool name_taken = false;       // a file of that name exists that the store did not load
    std::string owner;             // GitHub account of the source, "" when it is not on GitHub
    bool avatar = false;           // the console app has that account's picture
};

// The texture key of a developer picture in covers() (games use their title id).
inline std::string avatar_key(const std::string &owner)
{
    return "avatar:" + owner;
}

struct StoreJob
{
    std::string state = "idle"; // idle, running, done, failed, cancelled
    std::string id;
    std::string name;
    std::string error;
    double done = 0.0;
    double total = 0.0;
};

// One package of the last search (GET /api/v1/packages).
struct Package
{
    std::string id; // valid for the last search only
    std::string name;
    std::string file;
    std::string drive;       // the drive's mount ("/mnt/usb0", "/user")
    std::string drive_label; // "USB-Speicher 1", from the list's drives
    std::string title_id;
    std::string content_id;
    std::string version;
    std::string kind; // base, update, dlc
    int plat = 0;     // 5 PS5, 4 PS4, 0 unknown
    std::uint64_t size = 0;
    std::uint64_t total = 0; // a split package: all of it (size: the parts found)
    int parts_total = 0;     // 0 for a single file
    int parts_found = 0;
    bool has_icon = false;
};

// The texture key of a package's picture in covers().
inline std::string package_key(const std::string &id)
{
    return "pkg:" + id;
}

struct PackageScan
{
    bool loaded = false;
    bool ever = false; // searched at least once since the app started
    bool scanning = false;
    int parsed = 0;
    std::string current; // the file being read
};

// GET /api/v1/packages: a drive a package can be split onto.
struct PackageDrive
{
    std::string mount;
    std::string label;
    std::uint64_t free_bytes = 0;
};

// GET /api/v1/packages/job: splitting a package into parts (pkgsplit.c).
struct PackageSplit
{
    std::string state = "idle"; // idle, splitting, verifying, done, failed, cancelled
    bool active = false;
    bool can_cancel = false;
    std::string phase;
    std::string name;
    int parts = 0;
    int part = 0;
    int percent = 0;
    std::string error;
    std::string note;
};

// GET /api/v1/packages/install/job
struct PackageInstall
{
    // idle, preparing, starting, installing, finishing, done, failed, cancelled
    std::string state = "idle";
    bool active = false;
    bool can_cancel = false;
    bool cancelling = false;
    std::string name;
    std::string version;
    std::string error;
    std::string note;
    double bytes_total = 0.0;
    double bytes_done = 0.0;
    double index_total = 0.0; // read before the console accepts the package; 0: not known
    double index_read = 0.0;
    int percent = -1;      // -1 unknown
    int remain_s = -1;     // -1 unknown
    bool direct = false;   // no network: the console reads the package itself, no figures, no stop
    bool verified = false; // done: the console itself confirmed the end
};

// The bar while the package installs: percent of the package, or, before the console has accepted
// it, of the index it reads first (hundreds of MB of a very big one); -1 while neither is known.
int install_percent(const PackageInstall &j); // packages_page.cpp

struct PackageQueueItem
{
    std::string id;
    std::string name;
    std::string version;
    std::string kind;
    std::string state; // waiting, running, done, failed, skipped, cancelled
    std::string message;
    std::uint64_t size = 0;
    bool verified = false; // done: confirmed
};

// GET /api/v1/packages/queue
struct PackageQueue
{
    bool running = false;
    bool pause_requested = false;
    bool halted = false;
    std::string halt_reason;
    int waiting = 0;
    int done = 0;
    int failed = 0; // failed, skipped and cancelled
    std::vector<PackageQueueItem> items;
};

// ---- Phase 4 (29.10.2026): Spielzeit, Spielstände, Sicherungen, as the web app's tabs of the same
// names ----

// One game session (GET /api/v1/playtime, "sessions"); -1 = not measured.
struct PlaySession
{
    std::string id;
    std::string name;       // from "titles", or the id
    std::int64_t start = 0; // s since 1970
    std::int64_t end = 0;
    int play = 0; // seconds in front
    int cpu_max = -1;
    int soc_max = -1;
    int fan_avg = -1;
    int flags = 0; // 1 safety mode, 2 warning, 4 end estimated
    // measured since 28.11.2026, only while the automatic mode regulates; -1 in older sessions
    int auto_s = -1; // seconds under the automatic mode
    int over_s = -1; // ... of them above the target
    int jumps = -1;  // clear fan jumps (at least 10 points)
};

struct Playtime
{
    bool loaded = false;
    bool enabled = true;
    std::int64_t now = 0;              // the console's clock, s
    int total = 0;                     // sessions ever recorded
    int kept = 0;                      // how many are kept
    bool live = false;                 // a game runs now
    PlaySession current;               // its session so far
    std::string live_state;            // front, back, gone
    std::vector<PlaySession> sessions; // oldest first
};

// A save folder of one game of one user (GET /api/v1/saves).
struct SaveSlot
{
    std::string slot; // the name after sdimg_ (SaveData, sce_sdmemory …)
    std::uint64_t bytes = 0;
    std::int64_t mtime = 0;
};

struct SaveTitle
{
    std::string uid;
    std::string id;
    std::string name;
    std::string platform; // PS5, PS4, ProsperoEden
    bool installed = true;
    bool emulator = false; // ProsperoEden's plain files: backed up and put back only (07.12.2026)
    int files = 0;
    std::uint64_t bytes = 0;
    std::int64_t mtime = 0;
    std::vector<SaveSlot> slots; // what "Als ZIP auslesen" can take (PS5 and PS4 titles)
};

struct SaveUser
{
    std::string uid;
    std::string name;
    bool emulator = false; // the made-up user of ProsperoEden's saves
    std::uint64_t bytes = 0;
    std::vector<SaveTitle> titles;
};

struct SaveDrive
{
    std::string mount;
    std::string label;
    std::uint64_t free_bytes = 0;
};

struct SaveBackup
{
    std::int64_t created = 0;
    std::string path;
    std::string mount; // the drive's mount, as the automatic backup's target names it
    std::string label; // the drive
    std::string kind;  // backup, auto (after a game ended), undo (the state before a restore)
    std::uint64_t bytes = 0;
    bool this_console = true;
    std::vector<std::string> user_names;
    std::vector<SaveTitle> titles;
};

// A ZIP of a save in the ZIP folder of a drive (PS5-Sicherung/Spielstand-ZIP): what a stick brings
// from another console, or what this console wrote there.
struct SaveZip
{
    std::string mount; // the drive
    std::string label;
    std::string name;
    std::uint64_t bytes = 0;
    std::int64_t created = 0;
};

struct SaveImportUser
{
    std::string uid;
    std::string name;
    bool has_title = false; // saves of this title are there: the present state is backed up first
    bool has_slot = false;  // this very save is there: it is replaced
};

// What POST /api/v1/saves/import/plan said of one ZIP: nothing is written by asking.
struct SaveImportPlan
{
    std::string key; // "<drive>|<file name>" of the ZIP it answers
    bool ready = false;
    std::string error; // the ZIP could not be read at all
    bool importable = false;
    std::string why; // when not
    std::string title_id;
    std::string platform;
    std::string slot;
    std::string title_name;
    int files = 0;
    std::uint64_t bytes = 0;
    std::uint64_t image_bytes = 0;
    bool converted = false; // a save of the newer image layout, made as the classic one here
    std::vector<SaveImportUser> users;
};

struct SaveJob
{
    bool active = false;
    bool can_cancel = false;
    std::string state; // idle scanning copying verifying applying done failed cancelled
    std::string kind;  // backup verify restore delete
    std::string phase;
    int percent = 0;
    int files_done = 0;
    int files_total = 0;
    std::string current;
    std::string error;
    std::string note;
    std::string path;
    std::string undo;
    int ok_files = 0;
    int elapsed_s = 0;
    int finished_ago_s = -1;
    int part = 0; // several games in one job (22.12.2026): this one of parts, 0 for one alone
    int parts = 0;
    std::string part_title; // ... and its title id ("" for one alone)
};

// The automatic backup after a game ends (GET /api/v1/saves → "auto", 07.12.2026).
struct SaveAuto
{
    bool known = false; // the app sent it (an older app does not)
    bool enabled = false;
    std::string target = "/user";
    int keep = 10; // the newest automatic backups of a game that stay; 0 = all
    int keep_max = 100;
    std::string watching;       // the game running now, backed up when it ends
    bool watching_known = true; // false: it ran already when the backup began, backed up anyway
    std::vector<std::string> pending; // ended, waiting for their backup
    std::int64_t last_when = 0;
    std::string last_id;
    std::string last_result; // done, unchanged, failed, cancelled, waiting (a game started
                             // meanwhile: queued again)
    std::string last_text;
};

// The automatic backups of one game on one drive (save_auto.hpp): what a lower "keep" thins out.
struct AutoSeries
{
    std::string mount;
    std::string id;
    std::string name;
    int count = 0;
};

struct Saves
{
    bool loaded = false;
    std::string error;
    bool game_running = false;
    std::string game_id;
    int unfinished = 0;
    std::vector<SaveUser> users;
    std::vector<SaveDrive> drives;
    std::vector<SaveBackup> backups; // newest first
    std::vector<SaveZip> zips;       // newest first, every drive
    SaveImportPlan plan;             // the last answer; kept across polls
    SaveJob job;
    SaveAuto automatic;
    // counted from every backup the app lists, before the list above is cut to the newest
    std::vector<AutoSeries> auto_series;
};

// A game backup of the app (GET /api/v1/library/backups, folder PS5-Sicherung/Spiele).
struct GameBackup
{
    std::string path;
    std::string name;
    std::string drive;
    std::string type;
    std::uint64_t size_bytes = 0;
    std::int64_t modified = 0;
    bool unfinished = false;
    bool sums = false;
};

struct GameBackups
{
    bool loaded = false;
    std::string error;
    std::vector<GameBackup> backups;
};

// ---- Phase 6 (29.10.2026): the game extras of the web app's per-game window (AMPR index, APR-EMU,
// PlayGo, plugins, LZ4 packs, recording), the library's duplicate images and cover cache, the
// kernel-log recording. The answers are kept as the console sent them (JSON) and read by the dialog
// itself: there are many fields, and most are shown once.

struct ExtrasState
{
    std::string id;        // the game the window is open for
    std::uint64_t seq = 0; // grows with every answer
    std::string ampr_job, image_job, ampr, image, emu_ampr, emu_playgo, lz4, trace, plugins;
};

struct ExtrasVersions
{
    std::uint64_t seq = 0;
    std::string lib;  // ampr, playgo
    std::string json; // GET /api/v1/ampr-emu or /api/v1/playgo
};

struct ExtrasLz4Plan
{
    std::uint64_t seq = 0;
    std::string id;   // the game it was asked for
    std::string json; // GET /api/v1/library/lz4/plan
};

// The System area (Phase 7, 30.10.2026): the console app's answers as they come, read by the page
// with cJSON. Only fetched while System is open.
struct SystemData
{
    std::uint64_t seq = 0;
    std::string system;   // GET /api/v1/system
    std::string status;   // GET /api/v1/status (the same answer the dashboard reads)
    std::string health;   // GET /api/v1/cooling-health
    std::string config;   // GET /api/v1/config (probe_mask, probe_revert_*)
    std::string channels; // GET /api/v1/channels
    std::string diag;     // GET /api/v1/controller/diag
    std::string drives;   // GET /api/v1/drives, "" while the drive probe is off
    std::string qr;       // GET /api/v1/qr: url and svg
    std::string risky;    // GET /api/v1/sensors/risky, on "Jetzt messen"
};

struct LibraryTools
{
    std::uint64_t seq = 0;
    std::string duplicates; // GET /api/v1/library/duplicates
};

// GET /api/v1/klog/files: what lies in the console's kernel-log folder.
struct KlogFile
{
    std::string name;
    std::string kind; // "rec" (Aufnahme) or "save" (Auszug)
    std::uint64_t size = 0;
    std::int64_t mtime = 0;
    bool active = false; // the recording that runs
};

struct KlogRecord
{
    bool loaded = false;
    bool recording = false;
    std::string file;
    std::string reason;
    std::uint64_t bytes = 0;
    std::uint64_t max_bytes = 0;
    int lines = 0;
    int elapsed_s = 0;
};

// ---- Phase 5 (29.10.2026): Dateien, as the web app's file manager (src/filemgr.c,
// /api/v1/files/*) ---- Changes only below the drives and /data (the console says so with
// writable); looking is allowed everywhere.

struct FsPlace
{
    std::string label;
    std::string path;
    std::int64_t free_bytes = -1;
    bool writable = false;
    bool ejectable = false; // a USB drive: "Sicher auswerfen" (POST /api/v1/storage/eject)
    // "ntfs" for an NTFS stick (/ntfs0 ... /ntfs7, ntfsvol.c, 23.11.2026): its own eject (POST
    // /api/v1/files/eject), nothing replaced, renamed or edited there; read_only_why when the
    // stick can only be read (Windows did not close it cleanly ...)
    std::string fs;
    std::string read_only_why;
    // "smb" for a network share (/smb/<name>, 21.12.2026), "ftp", "dav" for a server: read, its
    // connection is changed or removed in its menu (files_net.hpp) an image of an NTFS drive the
    // user opened (POST /api/v1/files/image, 21.12.2026): read-only, closed instead of ejected
    bool image = false;
};

// A folder the user pinned among the places (GET /api/v1/files/places "bookmarks", POST
// /api/v1/files/bookmark, 20.12.2026). Kept apart from the drives: "Sicher auswerfen", the
// drive of the open folder and the way up never take one for a drive.
struct FsBookmark
{
    std::string label;
    std::string path;
};

struct FsEntry
{
    std::string name;
    std::string type; // dir, file, dirlink, link, other
    std::uint64_t size = 0;
    std::int64_t mtime = 0;
    int mode = -1; // the access bits (0755 ...); -1 when the app did not say (NTFS, older app)
    bool writable = false;
    // a hit of the search below folders: its whole path (it lies somewhere below the open folder);
    // "" for an entry of the open folder itself
    std::string full;
    // the game a folder or image named after a title ID belongs to ("Lantern Pass" for PPSA01325;
    // "" when none is known; 25.11.2026)
    std::string title;
};

// The search of Dateien below a folder (GET /api/v1/files/search, 25.11.2026): the console walks
// the folder and everything below it; the hits come with their whole path.
struct FsSearch
{
    std::uint64_t seq = 0;     // goes up with every answer
    std::string state;         // "", running, done, cancelled, failed
    std::string path;          // the folder searched
    std::string q;             // the term
    std::uint64_t scanned = 0; // entries looked at
    std::string current;       // the folder it is in now
    bool truncated = false;    // more than the 2000 hits kept
    std::string error;
    std::vector<FsEntry> hits; // name = the last part of full
};

struct FsList
{
    bool loaded = false;
    std::uint64_t seq = 0; // grows with every answer
    std::string path;      // "" = the places
    std::string parent;
    std::string error;
    std::string code; // of the error: "smb_login" asks for the password of a share
    bool writable = false;
    std::int64_t free_bytes = -1;
    int total = 0;
    bool truncated = false;
    std::string fs;            // "ntfs" on an NTFS stick, "smb", "ftp", "dav": network
    std::string read_only_why; // why it can only be read (both)
    // the console's system area (all but /data, USB, M.2, NTFS): changes are allowed there since
    // 11.12.2026, and the page warns
    bool system = false;
    // the app's remembered rights change of an entry in this folder ("chmod_undo", 11.12.2026):
    // its name and its rights before; empty when there is none
    std::string undo_name;
    std::string undo_old;
    std::vector<FsEntry> entries;
};

struct FsJob
{
    bool active = false;
    std::string state; // idle counting copying deleting done failed cancelled
    std::string kind;  // copy move delete unpack
    std::string dest;
    std::string from; // the folder all entries come from; "" when from several
    std::string current;
    std::string error;
    std::string note;
    int percent = 0;
    int items = 0;      // entries chosen (files or folders)
    int items_done = 0; // of those, finished
    std::uint64_t bytes_total = 0;
    std::uint64_t bytes_done = 0;
    int files_total = 0;
    int files_done = 0;
    int folders_total = 0; // folders the job's own count found (counting)
    int folders_done = 0;  // folders a delete has removed
    int finished_ago_s = -1;
    std::uint64_t rate_bps = 0; // bytes per second of a copy or move, 0 when not known yet
    int eta_s = 0;              // seconds left at that speed, 0 when not known
};

// Names the target of a copy or move already has (the app refused with them, 409 "exists"): the
// screen asks what to do (replace, keep both, skip) and the answer goes back through
// Source::files_conflict.
struct FsConflict
{
    std::uint64_t seq = 0; // goes up with every new question and every answer
    std::vector<std::string> names;
    bool move = false;
    bool unpack = false; // the names are taken by what an archive holds (21.12.2026)
    std::string dest;    // where the copy goes (the folder shown may be another one by the time the
                         // console has checked, up to 2 min)
};

// A text file's beginning (GET /api/v1/files/view).
struct FsView
{
    std::uint64_t seq = 0;
    std::string path;
    std::string text;
    std::string error;
    bool truncated = false;
    std::uint64_t size = 0;
};

// The answer to a saved text file (POST /api/v1/files/write): the editor stays open until it is
// here.
struct FsWrite
{
    std::uint64_t seq = 0;
    std::string path;
    bool ok = false;
    std::string error;
};

// The answer to "Neue Textdatei" (POST /api/v1/files/newfile, 20.12.2026): the empty file made,
// which the editor opens next, or why the console refused.
struct FsMade
{
    std::uint64_t seq = 0;
    std::string folder; // where it was asked for
    std::string name;
    std::string path; // the file made; "" when refused
    std::string error;
};

// The answer to what a file is for (21.12.2026): "payload" (POST files/payload, only when a file of
// that name is among the payloads already, code "exists", or the file was added), "package" (POST
// files/package and the plan of its install) or "image" (POST files/image: its place).
struct FsOpen
{
    std::uint64_t seq = 0;
    std::string kind;
    std::string path; // the file it was asked for
    bool ok = false;
    std::string code;  // the console's word for a refusal
    std::string error; // ... and its sentence
    std::string place; // image: where it opened ("/ntfs7")
    std::string id;    // package: for package_action
    std::string name;
    std::string title_id;
    std::string version;
    std::string type; // base, update, dlc
    int plat = 0;
    std::uint64_t size = 0;
    int parts = 0;
    int installed = -1; // 1 on the console, 0 not, -1 unknown
    std::string installed_version;
    bool can_install = false;
    std::string blocked;
    std::string warning;
};

// What a ZIP or 7z holds and where it would be unpacked to (GET /api/v1/files/archive, 21.12.2026).
struct FsArcEntry
{
    std::string name; // with its folders
    std::string type; // file, dir, link (left out when unpacking)
    std::uint64_t size = 0;
};

struct FsArchive
{
    std::uint64_t seq = 0;
    std::string path;  // the file it was asked for
    std::string asked; // the target it was asked with; "" = the console's own choice
    std::string error; // it could not be read
    int files = 0;
    int folders = 0;
    int links = 0;
    int parts = 1;           // the files the archive is made of ("Archiv danach löschen" takes all)
    std::uint64_t bytes = 0; // unpacked
    std::uint64_t packed = 0;
    bool can_unpack = false;
    std::string why; // ... and why not (a password)
    std::string dest;
    std::string dest_error;
    std::uint64_t free_bytes = 0; // at the target
    int total = 0;                // entries; the list may hold fewer
    std::vector<FsArcEntry> entries;
};

// What the console said about a network share (/api/v1/files/network, 21.12.2026): the connection
// as it is saved ("read"), the shares of a server ("shares"), saved and where it lies ("save").
struct FsNet
{
    std::uint64_t seq = 0;
    std::string action;
    bool ok = false;
    std::string code; // "smb_login": the user or the password
    std::string error;
    std::string kind = "smb"; // or "ftp", "dav"
    std::string name;
    std::string path;
    std::string server;
    std::string share;
    std::string user;
    bool remember = false;
    bool has_password = false;
    std::vector<std::string> shares;
};

// A picture shown whole (PNG and JPEG through GET /api/v1/files/view, 20.12.2026). The pixels are
// with file_picture() (file_picture.hpp); this says how far it got.
struct FsPicture
{
    std::uint64_t seq = 0;
    std::string path;
    std::string error;
    int width = 0; // of the file's picture
    int height = 0;
    std::uint64_t size = 0; // bytes of the file
};

// A folder measured (GET /api/v1/files/size): at most 8 s of counting, partial = at least this
// much.
struct FsSize
{
    // goes up with every measuring of this path ("Alle Größen messen" waits for it)
    std::uint64_t seq = 0;
    std::uint64_t bytes = 0;
    int files = 0;
    bool partial = false;
    bool failed = false;
};

// "Ergebnisse" of Dateien (20.12.2026): the file manager's copy, move and delete jobs from the
// app's history (GET /api/v1/jobs/history, kind files_*), newest first.
struct FsResults
{
    std::uint64_t seq = 0; // goes up with every answer
    bool failed = false;   // the app did not answer
    std::vector<HistoryEntry> rows;
};

// One line of "Größte Dateien": a file (files = 0) or a folder with everything below it.
struct FsLargestRow
{
    std::string path;
    std::uint64_t size = 0;
    int files = 0;
};

// "Größte Dateien" (GET /api/v1/files/largest, 20.12.2026): the console walks one drive or folder
// once and keeps the 50 largest files and folders until it walks again or the app restarts.
struct FsLargest
{
    std::uint64_t seq = 0;
    bool loaded = false; // the console has answered at least once
    std::string state;   // idle, running, done, cancelled, failed
    std::string path;    // what was walked
    std::uint64_t files = 0;
    std::uint64_t folders = 0;
    std::string current; // the folder it is in now
    int elapsed_s = 0;
    std::int64_t done_at = 0; // seconds since 1970, when it ended
    bool truncated = false;
    std::string error; // why it failed, or a note with "done"
    std::vector<FsLargestRow> files_top;
    std::vector<FsLargestRow> dirs_top;
};

// "Am Handy oder PC laden …" (POST /api/v1/files/handoff, 20.12.2026): the console keeps the folder
// and the names for 30 min under a short key; the QR code opens the browser's file manager there,
// with the names picked, where they can be downloaded.
struct FsHandoff
{
    std::uint64_t seq = 0;
    std::string path; // the folder asked for
    std::vector<std::string> names;
    std::string url; // with #fm=<key>
    std::string svg; // the QR code of url
    std::string error;
};

// A drive of the console (GET /api/v1/system, "volumes"); USB drives can be ejected (29.10.2026).
struct Volume
{
    std::string label;
    std::string path;
    std::uint64_t total_bytes = 0;
    std::uint64_t used_bytes = 0;
    std::uint64_t free_bytes = 0;
    bool ejectable = false;
};

// The last eject of a USB drive (GET /api/v1/storage/eject), through ShadowMountPlus or, when none
// runs, by the app itself: only while no job of the app runs.
struct UsbEject
{
    bool loaded = false;
    bool available = false; // ShadowMountPlus 1.7beta10 or newer runs, or no ShadowMountPlus at all
    bool blocked = false;   // the last eject did not come back (a crash): off until it is allowed
                            // again (in the browser)
    bool running = false;
    std::string state; // "" never, running, done, failed
    std::string mount;
    std::string message;
};

// One game of Kraken Mount (KrakenMount, GET /api/v1/kraken: "kraken":{"games":[...]}).
struct KrakenGame
{
    std::string title_id;
    std::string name;
    std::string version;
    std::string path; // the .pkg or the game folder
    // Kraken Mount 0.4.2: an image game (.exfat, .ffpkg, .ffpfs, .ffpfsc) is a folder in its own
    // mount
    // (/mnt/krakenmount/...); image is then the image file on the drive, else ""
    std::string image;
    std::string kind;    // "pkg" or "folder"
    std::string packing; // folder: "plain", "zstd", "lz4"
    std::string drive;   // the label of its drive
    std::string status;  // pending, checking, building, ready, error, duplicate
    std::string error;
    // ShadowMountPlus or an old PS4Mount registration holds this title too (GET /api/v1/kraken:
    // "conflicts"): "ShadowMountPlus" or "PS4Mount (alt)"; "" when none does
    std::string conflict_with;
    std::uint64_t size = 0;
    std::uint64_t cache_size = 0;
    bool running = false; // a session of this game is live
    // A rebuild was asked for and has not started yet (Kraken Mount 0.3.2, #115): Rebuild stays
    // off.
    bool rebuild_queued = false;
    // The PlayGo stub (Kraken Mount 0.3.1): playgo = the game's eboot.bin imports PlayGo,
    // playgo_off = the stub is off for it, playgo_known = the answer carries the fields (an older
    // Kraken Mount has none: no switch then).
    bool playgo = false;
    bool playgo_off = false;
    bool playgo_known = false;
};

// Dump Forge (quer3q), the engine of the debug FPKG format, as the console app reported it last
// (GET /api/v1/dumpforge). epoch counts the answers: a dialog that waits for the download sees a
// new one.
struct DumpForgeState
{
    std::uint64_t epoch = 0;
    bool installed = false;
    bool fetching = false;
    std::string version;
};

// The texture key of a Kraken Mount game's picture in covers().
inline std::string kraken_key(const std::string &title_id)
{
    return "krm:" + title_id;
}

// KrakenMount: Kraken Mount (quer3q) as the app started it, and what it reports.
struct KrakenState
{
    bool loaded = false;
    bool running = false;  // it answers on its port
    bool starting = false; // sent to the loader a moment ago
    bool stopping = false; // told to quit and still answering for a few seconds
    bool fetching = false; // a newer release is being downloaded
    bool busy = false;     // it scans or builds
    bool paused = false;   // a game runs: it waits
    std::string waiting; // "kstuff" or "shadowmount": since v0.2.0 it mounts nothing before kstuff
                         // is loaded and while ShadowMountPlus runs
    bool low_space = false;
    // the running one is not the version the next start takes: off and on again
    bool restart_needed = false;
    // a copy without the app's port change answers on ShadowMountPlus's port: off and on again
    bool smp_port_taken = false;
    std::string version; // the running one
    std::string embedded_version;
    std::string fetched_version;
    std::string fetch_result; // what the last "neue Fassung laden" said (stays on the page, as in
                              // the browser)
    std::vector<KrakenGame> games;
    std::vector<std::string> log;       // the last lines of its log
    std::vector<std::string> scanpaths; // the folders it searches (empty: its own defaults)
    // ShadowMountPlus's folders while it does not run (kraken.c, 28.11.2026): "running", "gone"
    // or "unknown"; the list "app" (Kraken-Games), "app_smp" (with homebrew and etaHEN/games),
    // "old", "hand", "default" (its own defaults) or "unknown"; seconds until the app adds them
    // (-1: not waiting)
    // its settings came with the last answer (scanpaths is then theirs)
    bool settings_known = false;
    std::string smp;
    std::string smp_list;
    int smp_in_s = -1;
};

// PS4Mount left the app (13.12.2026): Kraken Mount plays PS4 games itself. A game PS4Mount
// registered before stays on the home screen until the next restart of the console, then its tile
// no longer starts. GET /api/v1/ps4handover lists them; the hand-over moves the game, its updates
// and its add-ons on their drive into Kraken-Games (a folder of their own each), where Kraken Mount
// registers the game anew.
struct Ps4HandoverTitle
{
    std::string title_id;
    std::string name;
    std::string pkg;        // the game's package
    std::string drive;      // the drive it lies on
    std::string target;     // the folder it goes to ("/mnt/usb0/Kraken-Games/<name> [<id>]")
    std::string why;        // why it cannot go now ("" when it can)
    std::uint64_t size = 0; // all its packages together
    bool patch = false;     // with an update
    int updates = 0;
    int dlc = 0;
    int files = 0;        // all its packages
    bool running = false; // the game runs right now
    bool ready = false;   // its package is there to move
};

struct Ps4HandoverResult
{
    std::string title_id;
    bool ok = false;
    std::string message;
};

struct Ps4Handover
{
    bool loaded = false;
    bool stale = false;          // the console did not answer the last time: the state may be old
    bool kraken_running = false; // the hand-over needs Kraken Mount
    std::vector<Ps4HandoverTitle> titles;
    // the hand-over of all of them ("job")
    bool job_running = false;
    int total = 0;
    int done = 0;
    std::string current;
    std::vector<Ps4HandoverResult> results;

    // The card is there while there is anything to say.
    bool shown() const
    {
        return !titles.empty() || job_running || !results.empty();
    }
};

// One emulator of the catalog (Emulatoren, 09.12.2026; GET /api/v1/emu: "apps":[...]). The catalog
// is the one of the ProsperoStore (category "emulators"); an emulator is loaded into the homebrew
// folder, ShadowMountPlus puts its tile on the home screen, and it is started from this page or
// from the tile.
struct EmuApp
{
    std::string id;       // the catalog's record: the title ID, sometimes with a suffix
    std::string title_id; // PPSAxxxxx
    std::string name;
    std::string author;
    std::string version;           // the catalog's
    std::string installed_version; // what lies on the drive, "" when nothing does
    std::string description;
    std::string sandbox; // "stays", "leaves" (the emulator leaves the sandbox: it needs a service)
                         // or "unclear"
    // "none" (not installed), "queued", "downloading", "unpacking", "pending" (loaded, the tile not
    // made yet), "ready", "update" (a newer one is in the catalog), "running", "deleting", "error"
    std::string state = "none";
    std::string drive; // where it lies: "Interne SSD", "USB 1", "M.2" ... ("" when not loaded)
    std::string
        path; // its folder; "" for a title installed as a package, which this page does not delete
    std::string error;
    std::string left; // the old version's folder while files of the person are still in it, else ""
    std::uint64_t size = 0;
    float progress = 0.0f; // 0..1 while it downloads or unpacks
};

// A place new emulators can be loaded to: the internal SSD, a USB drive, M.2.
struct EmuPlace
{
    std::string name; // "Interne SSD", "USB 1", "M.2"
    std::uint64_t free_bytes = 0;
};

// Emulatoren: the catalog as the app read and verified it, and what lies on the drives.
struct EmuState
{
    bool loaded = false;
    bool offline = false;         // the catalog could not be reached: the last one is shown
    std::string catalog_date;     // when it was read
    std::string error;            // why it could not be read, "" when it could
    std::string place;            // where new ones are loaded: "Interne SSD", "USB 1", ...
    std::uint64_t free_bytes = 0; // free there
    std::vector<EmuPlace> places;
    std::vector<EmuApp> apps;
};

// The texture key of an emulator's picture in covers().
inline std::string emu_key(const std::string &id)
{
    return "emu:" + id;
}

// The drive and its images (GET /api/v1/disc, disc.c).
struct DiscImage
{
    std::string name;
    std::string serial;
    std::string crc32;
    std::uint64_t size = 0;
    bool verified = false;
};

struct DiscState
{
    bool loaded = false;
    bool has_drive = true; // false: the console has no drive, the Disc tab is not shown
    bool enabled = false;
    bool auto_dump = false;
    std::string drive; // ok, none, unknown
    bool present = false;
    bool has_title = false;
    bool dumpable = false;
    std::string type; // "PS2-DVD", "PS5-Disc", ...
    std::string serial;
    std::string name;
    std::string title_state; // ok, generic, wait, none
    std::uint64_t image_bytes = 0;
    // the image being made
    std::string job_state = "idle"; // idle, running, verifying, done, failed, cancelled
    std::string job_name;
    std::string job_error;
    std::string job_note;
    double job_done = 0.0;
    double job_total = 0.0;
    int job_eta_s = 0;
    std::vector<std::string> events;
    std::vector<DiscImage> images;
    std::string dir;
    bool redump = false; // a usable Redump list lies on the console
};

struct DumpTarget
{
    std::string mount;
    std::string label;
    std::string fs;
    std::uint64_t free_bytes = 0;
    bool console = false;
};

// The dump settings of GET /api/v1/dump.
struct DumpSettings
{
    bool valid = false;
    std::string target;
    std::string subdir;
    bool folder_titles = true;
    bool dump_dlc = true;
    bool verify = true;
    bool decrypt = true;
    bool fself = true;
    bool backport = false;
    bool decrypt_supported = true;
    int ps4_split = 3; // 3 separate, 1 only the game, 2 only the update, 0 in one folder
    int ps4_backport_level = 4;
    int ps5_backport_level = 1;
};

struct DumpQueueItem
{
    std::string id;
    std::string name;
    std::string state; // pending, waiting_disc, launching, settling, dumping, done, failed, skipped
    std::string message;
    bool disc_out = false; // a disc game whose disc is not in the drive
    bool custom = false;   // settings of its own
    bool dumped = false;   // a finished dump of it lies on a drive
    // What this game is dumped with: its own settings, or the dump settings when it has none
    // (dump_queue.c sends both the same way; 08.12.2026, U-10).
    bool decrypt = false;
    bool fself = false;
    bool backport = false;
    int ps4_backport_level = 4; // 1..6: SDK 5.05 .. 11.00
    int ps5_backport_level = 1; // 1..10: SDK 1.00 .. 10.00
    int ps4_split = 3;          // 3 apart, 1 game only, 2 update only, 0 one folder
};

struct DumpQueue
{
    bool active = false;
    int current = -1;
    int delay = 30;
    int wait = 0;
    int max = 64;
    bool replace = true;
    bool interrupted = false;
    std::vector<DumpQueueItem> items;
};

struct DumpJob
{
    std::string state = "idle"; // idle, running, done, failed, cancelled
    bool active = false;
    bool verify = false;
    std::string name;
    std::string title_id;
    std::string stage;
    std::string kind; // game, dlc
    std::string drive;
    std::string dest;
    std::string folder;
    std::string error;
    std::string note;
    double done_bytes = 0.0;
    double total_bytes = 0.0;
    double checked_bytes = 0.0;
    double rate = 0.0;
    int eta_s = 0;
};

// GET /api/v1/dump
struct DumpState
{
    bool loaded = false;
    DumpSettings settings;
    std::vector<DumpTarget> targets;
    DumpQueue queue;
    DumpJob job;
};

// One dump of GET /api/v1/dumps: only those the Disc tab made.
struct DumpEntry
{
    std::string mount;
    std::string dir;
    std::string folder;
    std::string title_id;
    std::string title;
    std::string state; // done, running, failed, aborted, ""
    std::string kind;  // game, dlc, patch
    std::uint64_t bytes = 0;
    bool decrypt = false;
    bool fself = false;
    bool backport = false;
};

struct DumpList
{
    bool loaded = false;
    bool scanning = false;
    bool ever = false;
    std::vector<DumpEntry> dumps;
};

// GET /api/v1/logs/tail
struct LogEntry
{
    std::int64_t t_ms = 0;
    std::string level; // INFO, WARN, ERROR
    std::string code;
    std::string message;
};

// GET /api/v1/klog
struct KlogLine
{
    std::int64_t n = 0; // the line's number; never given out twice
    std::int64_t t_ms = 0;
    std::string text;
};

// Which page is open, so the HTTP source asks for its data often (and for nothing else's).
enum class Watch : std::uint8_t
{
    none,
    jobs,
    settings,
    payloads,
    logs,
    packages,
    kraken,
    emulators, // Emulatoren (09.12.2026)
    disc,
    storage,
    playtime,
    saves,
    backups,
    files,
    profile,
    curve,
    history, // Kühlung -> Verlauf (08.12.2026)
};

// GET /api/v1/fan/curve (16.11.2026): what the automatic mode asks of the fan at each temperature,
// and the temperature of now; the page Lüfterkurve draws it.
struct FanCurve
{
    bool loaded = false;
    bool automatic = true;
    std::string profile; // comfort, balanced, cool
    int target_c = 0;
    int safety_c = 0;
    int cap_pct = 100;
    float now_c = -1.0f;    // the controller's average, -1 = none
    int fan_pct = -1;       // what the fan really runs at, -1 = unknown
    std::vector<int> temps; // one per degree
    std::vector<int> wish;  // percent asked for at that temperature, 0 = nothing
};

// GET /api/v1/history (08.12.2026, U-8): the long-term history the app keeps, one reading a minute
// for up to 24 hours, and the highest values since the last reset; the page Kühlung -> Verlauf
// draws it, as the browser's card "Langzeitverlauf".
struct LongHistory
{
    bool loaded = false;
    std::vector<std::int64_t> t_ms; // ms since 1970, oldest first
    std::vector<int> cpu_c;         // -1 = no reading
    std::vector<int> soc_c;
    std::vector<int> fan_pct;
    int peak_cpu = -1; // -1 = none yet
    int peak_soc = -1;
    int peak_fan = -1;
    std::int64_t peak_cpu_at_ms = 0; // when the processor was hottest, 0 = unknown
};

// GET /api/v1/system "user" and the console: the Profil page.
struct ProfileInfo
{
    bool loaded = false;
    bool valid = false; // a user is signed in
    std::string username;
    std::string uid_hex;
    std::string console_name;
    std::string model;
    int name_max = 16;
    bool can_rename = false;
};

// GET /api/v1/profile/account/status: the offline account and the fake sign-in of the signed-in
// user.
// One user of the console, as OffAct lists them (slots 1..16 with a name): the offline account is
// activated for one of them.
struct AccountSlot
{
    int slot = 0;
    std::string name;
    bool active = false; // account id and type "np" are set
};

struct AccountInfo
{
    bool loaded = false;
    bool activated = false;  // one of the users is activated as the offline account
    bool fakesignin = false; // auth.dat exists
    std::string username;    // the name of the first activated one
    std::vector<AccountSlot> slots;
};

// /avatars/index.json: a built-in profile picture (web/avatars, thumbnails in /avatars/t).
struct AvatarChoice
{
    std::string file;
    std::string label;
};

// A picture of one's own on the console (JPG or PNG in /data/PS5-Cooling-Center/Avatars, at the
// root of a USB drive or in its Avatars folder), offered as a profile picture.
struct OwnPicture
{
    std::string path; // the full path on the console
    std::string name;
    std::string where; // "usb0", "Konsole"
    std::uint64_t size = 0;
};

inline std::string own_picture_key(const std::string &path)
{
    return "ownpic:" + path;
}

// The texture keys of the Profil page's pictures in covers().
inline std::string avatar_choice_key(const std::string &file)
{
    return "avatarpick:" + file;
}
inline std::string credit_key(const std::string &file)
{
    return "credit:" + file;
}
inline std::string profile_picture_key(int revision)
{
    return "profilepic:" + std::to_string(revision);
}

// Something an action came back with, for the screen to show once.
struct Notice
{
    enum class Kind : std::uint8_t
    {
        info,
        success,
        error,
        other_running, // launch refused: another game runs (running_* / target_*)
        leaving,       // launch booked for after this app has ended: the screen ends the app
        job_started,   // a game tool's job was accepted: `job` names its card
    };
    Kind kind = Kind::info;
    std::string title;
    std::string body;
    std::string running_id, running_name, target_id, target_name;
    JobKind job = JobKind::count;
};

// Everything the screen shows, copied out of the source in one piece.
struct Snapshot
{
    Link link = Link::starting;
    std::string link_detail; // why it failed, or what it is waiting for
    // The language the screen is in ("de" until a dictionary arrived) and its dictionary: the
    // browser's /lang/<xx>.json from the app, then the fullscreen app's own
    // /app0/assets/lang/<xx>.json. A new pointer means a new language; it stays the same while the
    // language does.
    std::string language = "de";
    std::shared_ptr<const std::vector<std::pair<std::string, std::string>>> dictionary;
    int console_language = -1; // locale.language of /api/v1/system; -1 until it was read
    std::string
        app_version; // app_version of /api/v1/system, shown after the title; "" until it was read
    // The version of the app this tile carries (its embedded ELF's mark); "" when unknown. Older
    // than app_version: the tile's own pages lack what the running app has (25.11.2026).
    std::string tile_version;
    Status status;
    std::vector<Game> games;
    bool games_loaded = false;
    std::array<Job, static_cast<std::size_t>(JobKind::count)> jobs{};
    std::vector<HistoryEntry> history;
    Config config;
    // counts the saves of the settings that have come back (kept or refused, the settings read
    // again after either): the form shows what holds from then on, not what was asked for
    std::uint64_t config_round = 0;
    std::vector<GameRule> game_rules;
    std::string active_rule; // the title id whose profile is in force, "" for none
    bool rules_loaded = false;
    std::vector<CoolSuggestion>
        suggestions;           // per game: a suggested profile, or a kept one's effect
    int suggest_min_after = 2; // sessions with a profile before its effect is shown
    bool suggestions_loaded = false;
    SelfTest selftest;
    std::vector<PayloadFile> payload_files;
    std::vector<PayloadProfile> payload_profiles;
    std::string profile_startup; // the id run a little after the app has started, "" for none
    bool profiles_loaded = false;
    ProfileRun profile_run;
    bool payload_files_loaded = false;
    std::vector<RunningPayload> running;
    std::vector<StoreItem> store;
    bool store_loaded = false;
    bool store_fetching = false;
    std::string store_error;
    StoreJob store_job;
    std::vector<LogEntry> log;      // oldest first
    std::vector<KlogLine> klog;     // oldest first, at most kKlogKeep
    bool klog_lost = false;         // lines went by faster than they were fetched
    PlanReply plan;                 // the last plan that came back
    CheckReply convert_check;       // the last check of a conversion that came back
    std::string convert_queue_json; // the last answer of GET/POST /api/v1/library/convert/queue (""
                                    // until one came)
    OrigReply orig_plan;            // the last "Original danach" plan that came back
    OrigReply orig_check;           // the last check of a folder for the original that came back
    std::string orig_status_json;   // GET /api/v1/library/orig/status while the jobs page is open
    std::vector<Package> packages;
    PackageScan package_scan;
    PackageInstall package_install;
    std::vector<PackageDrive> package_drives;
    PackageSplit package_split;
    PackageQueue package_queue;
    KrakenState kraken;
    Ps4Handover ps4handover; // the games an old PS4Mount registered (KrakenMount, 13.12.2026)
    EmuState emu;
    DumpForgeState dumpforge;
    DiscState disc;
    DumpState dump;
    DumpList dumps;
    ExtrasState extras;
    ExtrasVersions extras_versions;
    ExtrasLz4Plan extras_lz4_plan;
    LibraryTools library_tools;
    SystemData system_data;
    KlogRecord klog_record;
    ProfileInfo profile;
    AccountInfo account;
    std::vector<AvatarChoice> avatars;
    std::vector<OwnPicture> own_pictures;
    bool own_pictures_loaded = false;
    int avatar_revision = 0; // goes up with every picture applied: a new texture key
    bool avatar_busy = false;
    std::vector<KlogFile> klog_files;
    bool klog_files_loaded = false;
    std::vector<FsPlace> fs_places;
    // a Kraken Mount sent by hand mounts NTFS sticks itself: the app shows none meanwhile, and the
    // places say why (/api/v1/files/places ntfs_kraken, src/kraken.c ntfs_foreign_look, 19.12.2026)
    bool fs_ntfs_kraken = false;
    std::vector<FsBookmark> fs_bookmarks; // the user's pinned folders, in their order
    FsList fs_list;
    FsJob fs_job;
    FsConflict fs_conflict;
    FsView fs_view;
    FsWrite fs_write;
    FsMade fs_made;
    FsOpen fs_open;
    FsArchive fs_archive;
    FsNet fs_net;
    FsPicture fs_picture;
    FsSearch fs_search;
    FsResults fs_results;
    FsLargest fs_largest;
    FsHandoff fs_handoff;
    std::map<std::string, FsSize> fs_sizes; // by path
    Playtime playtime;
    FanCurve fan_curve;
    LongHistory long_history;
    Saves saves;
    GameBackups game_backups;
    std::vector<Volume> volumes;
    bool volumes_loaded = false;
    UsbEject usb_eject;
    SelfUpdate selfupdate;
    std::vector<BackdropSetting> backdrops; // GET /api/v1/backdrops, in the sidebar's order
    bool backdrops_loaded = false;
    std::uint64_t serial = 0; // grows whenever anything above changes
};

constexpr std::size_t kKlogKeep = 1000;

// Where the data comes from: the console app over HTTP on the PS5, invented
// data on the PC (previews, tests). Every call returns at once; the work
// happens elsewhere and shows up in the next snapshot.
class Source
{
  public:
    virtual ~Source() = default;
    // Copies the data when it changed since `seen` (and updates it).
    virtual bool fetch(Snapshot &out, std::uint64_t &seen) = 0;
    // One notice per call, oldest first.
    virtual bool poll_notice(Notice &out) = 0;
    // Advances invented data; the HTTP source runs on its own thread.
    virtual void tick(float dt)
    {
        (void)dt;
    }
    virtual void set_target(int celsius) = 0;
    virtual void launch(const std::string &id) = 0;
    virtual void close_game(const std::string &id) = 0;
    // One game "unmount", "mount" or "remount" through ShadowMountPlus; the answer comes as a
    // notice.
    virtual void remount_game(const std::string &id, const std::string &action) = 0;
    virtual void cancel_job(JobKind kind) = 0;
    virtual void open_web_ui() = 0;
    // Kraken Mount's own web page (127.0.0.1:8097) in the console's browser (30.11.2026).
    virtual void open_kraken_page() = 0;
    virtual void reload() = 0;
    virtual void retry() = 0;
    // The page that is open: its data is asked for often (jobs every second, the logs while they
    // are read).
    virtual void watch(Watch page) = 0;
    // PUT /api/v1/config with these fields only ({"profile":"cool"}).
    virtual void save_config(const std::string &patch) = 0;
    // PUT /api/v1/games: keep the current setting for a game, or forget a game's profile.
    virtual void save_game_rule(const GameRule &rule) = 0;
    virtual void remove_game_rule(const std::string &title_id) = 0;
    // POST /api/v1/cooling/suggestions {"title_id":…,"hide":true}: the game's suggestion is not
    // shown again (until it suggests something else).
    virtual void hide_suggestion(const std::string &title_id) = 0;
    virtual void selftest(bool start) = 0;
    // POST /api/v1/power: "standby", "reboot", "off" or "safemode".
    virtual void power(const std::string &action) = 0;
    virtual void start_payload(const PayloadFile &file) = 0;
    // POST /api/v1/payload-files/copy (a USB file into the internal folder; over a file of the same
    // name only with `replace`, which the page sets after its question) and /delete (an internal
    // file).
    virtual void copy_payload_file(const PayloadFile &file, bool replace) = 0;
    virtual void delete_payload_file(const PayloadFile &file) = 0;
    // POST /api/v1/payload-profiles: the whole document; /run and /stop.
    virtual void save_payload_profiles(const std::vector<PayloadProfile> &profiles,
                                       const std::string &startup) = 0;
    virtual void run_payload_profile(const std::string &id) = 0;
    virtual void stop_payload_profile() = 0;
    virtual void kill_payload(int pid) = 0;
    // POST /api/v1/paystore: "refresh", "install", "start", "cancel" (id where it needs one).
    virtual void store_action(const std::string &action, const std::string &id) = 0;
    // A game tool's plan for one game; it arrives as Snapshot::plan with the ticket returned here.
    // Plans can take a minute (the console app measures the whole game), so they never wait behind
    // the status.
    virtual std::uint64_t request_plan(Tool tool, const std::string &id) = 0;
    // Starts the tool with this POST body (ps5cc/plans.hpp builds it). Accepted: a job_started
    // notice; refused: an error notice with the app's message.
    virtual void start_tool(Tool tool, const std::string &id, const std::string &body) = 0;
    // The check before a conversion starts (everything that speaks for or against it, in one list):
    // POST /api/v1/library/convert/check with this body (ps5cc/plans.hpp builds it); the answer
    // arrives as Snapshot::convert_check with the ticket returned here. Only the newest one
    // matters.
    virtual std::uint64_t convert_check(const std::string &body) = 0;
    // The queue of conversions: "" asks for the list, else a POST body (add, remove, retry, start,
    // stop, clear); the answer is always the list, as Snapshot::convert_queue_json. A refusal comes
    // as an error notice.
    virtual void convert_queue(const std::string &body) = 0;
    // "Original danach": what may become of the game's original after a copy, a conversion or an
    // unpack (GET /api/v1/library/orig/plan?id=): arrives as Snapshot::orig_plan with the ticket
    // returned here. Asked once when a tool's dialog opens.
    virtual std::uint64_t orig_plan(const std::string &id) = 0;
    // Whether this folder is fit to move the original to (GET /api/v1/library/orig/check): arrives
    // as Snapshot::orig_check with the ticket returned here. Only the newest one matters.
    virtual std::uint64_t orig_check(const std::string &id, const std::string &dest) = 0;
    // The Pakete page: "scan", "install" (id), "install_cancel", "queue_add" / "queue_remove" (id),
    // "queue_start", "queue_pause", "queue_retry", "queue_clear" (the finished ones).
    virtual void package_action(const std::string &action, const std::string &id) = 0;
    // POST /api/v1/packages/split: into parts of part_mb on the drive target ("split_cancel" as a
    // package_action stops it).
    virtual void split_package(const std::string &id, const std::string &target, int part_mb) = 0;
    // KrakenMount: a JSON body for POST /api/v1/kraken (start, stop, rescan, rebuild, rebuild_all,
    // playgo, delete, fetch); the answer's message comes back as a notice.
    virtual void kraken_post(const std::string &json) = 0;
    // KrakenMount, the old PS4Mount games: a JSON body for POST /api/v1/ps4handover ({"all":true}
    // hands them all over); the answer's message comes back as a notice, the progress as
    // Snapshot::ps4handover.
    virtual void ps4handover_post(const std::string &json) = 0;
    // Emulatoren: a JSON body for POST /api/v1/emu (load, cancel, start, delete, place, refresh);
    // the answer's message comes back as a notice. "start" answers with the title ID, which the
    // source then launches like a game.
    virtual void emu_post(const std::string &json)
    {
        (void)json;
    }
    // Dump Forge fetched from GitHub for the format "FPKG" (POST /api/v1/dumpforge
    // {"action":"fetch"}); it takes a while. The answer arrives as a notice and as
    // Snapshot::dumpforge.
    virtual void dumpforge_fetch() = 0;
    // The Disc page: a JSON body for POST /api/v1/<route>, route "disc", "dump", "dumps/scan" or
    // "dumps/delete"; the answer's message comes back as a notice.
    virtual void disc_post(const std::string &route, const std::string &json) = 0;
    // A USB drive ejected ("/mnt/usb0") through ShadowMountPlus, or by the app itself when none
    // runs; the app refuses while one of its jobs runs.
    virtual void usb_eject(const std::string &mount) = 0;
    // POST /api/v1/storage/eject {"action":"rearm"}: ejecting allowed again after an eject that did
    // not come back.
    virtual void usb_eject_rearm() = 0;
    // Spielzeit: the recorded sessions forgotten (the running one keeps counting).
    virtual void playtime_reset() = 0;
    // POST /api/v1/fan/trace/save: the recording of the fan regulation (the last 30 minutes) into a
    // file on the console; the answer comes as a notice.
    virtual void fan_trace_save() = 0;
    // Spielstände: POST /api/v1/saves/<route> (backup, delete, verify, restore, cancel) with a JSON
    // body.
    virtual void saves_post(const std::string &route, const std::string &json) = 0;
    // Sicherungen: a game backup deleted at once (plan, then the delete with its one-time word).
    virtual void backup_delete(const std::string &path) = 0;
    // Dateien: open a folder ("" = the places), POST /api/v1/files/<route> (mkdir, rename, copy,
    // move, job/cancel), delete paths at once (plan, then the delete with its one-time word), view
    // a text file, measure a folder. Extras of a game: open the window ("" closes it; while open
    // the console is asked again and again), POST /api/v1/<route> with a JSON body, the versions of
    // APR-EMU (ampr) or PlayGo, the plan of an LZ4 pack.
    virtual void extras_open(const std::string &id) = 0;
    virtual void extras_post(const std::string &route, const std::string &json) = 0;
    virtual void extras_versions(const std::string &lib) = 0;
    // format: "lz4" or "zstd" (the zstd packs of AMPR EMU NG take a level 1 to 22 and no profile)
    virtual void extras_lz4_plan(const std::string &id, int level, const std::string &profile,
                                 const std::string &format) = 0;
    // The library's duplicate images and cover cache: fetch both, or POST /api/v1/<route>.
    virtual void library_tools_fetch() = 0;
    // System: a POST of the console app ("cooling-health") and one reading of the risky sensors.
    virtual void system_post(const std::string &route, const std::string &json) = 0;
    virtual void risky_measure() = 0;
    virtual void library_tools_post(const std::string &route, const std::string &json) = 0;
    // The kernel log recorded into a file (on) or not (off).
    virtual void klog_record(bool on) = 0;
    // POST /api/v1/profile/username; a built-in picture (/avatars/<file>) made into the console's
    // files, sent and applied as the web page does; the picture before it back.
    virtual void set_username(const std::string &name) = 0;
    virtual void apply_avatar(const std::string &file) = 0;
    // The same with a picture of one's own, by its path on the console.
    virtual void apply_own_avatar(const std::string &path) = 0;
    virtual void restore_avatar() = 0;
    // POST /api/v1/profile/account/<action>: "activate" (needs the name), "fakesignin" (the app
    // sends np-fake-signin to the loader) and "restore" (everything back).
    // slot: the user's place for "activate" (1-16; 0: by the name alone, as before 01.12.2026 - two
    // users of the same name were not to be told apart)
    virtual void account_action(const std::string &action, const std::string &name, int slot) = 0;
    // POST /api/v1/klog/save (the text as it is, a few MB at most) and /klog/files/clear (all but
    // the recording that runs).
    virtual void klog_save(const std::string &text) = 0;
    virtual void klog_files_clear() = 0;
    virtual void files_open(const std::string &path) = 0;
    virtual void files_post(const std::string &route, const std::string &json) = 0;
    // The answer to a FsConflict: "replace", "keep", "skip", or "" to give the copy or move up.
    virtual void files_conflict(const std::string &choice) = 0;
    virtual void files_delete(const std::vector<std::string> &paths) = 0;
    virtual void files_view(const std::string &path) = 0;
    virtual void files_size(const std::string &path) = 0;
    // POST /api/v1/files/write: the text replaces a text file (up to 64 KiB); the answer is
    // Snapshot::fs_write.
    virtual void files_write(const std::string &path, const std::string &text) = 0;
    // A PNG or JPEG shown whole, turned clockwise by quarter turns: fetched and decoded by the
    // worker into file_picture() (a turn of the same picture is not fetched again); the answer is
    // Snapshot::fs_picture.
    virtual void files_picture(const std::string &path, int quarters) = 0;
    // The search below a folder (POST /api/v1/files/search, then asked again while it runs; the
    // answer is Snapshot::fs_search); an empty term stops a search that runs.
    virtual void files_search(const std::string &path, const std::string &term) = 0;
    // "Ergebnisse": the history read again (Snapshot::fs_results).
    virtual void files_results() = 0;
    // "Größte Dateien": an empty path asks for the state; a path starts walking it (the old list
    // goes); asked again every 0.7 s while it runs (Snapshot::fs_largest).
    virtual void files_largest(const std::string &path) = 0;
    virtual void files_largest_cancel() = 0;
    // The QR code for the browser: the folder and the entries picked (Snapshot::fs_handoff).
    virtual void files_handoff(const std::string &path, const std::vector<std::string> &names) = 0;
    // POST /api/v1/backdrops: which picture an area shows. "custom" needs the user's picture
    // (uploaded in the browser).
    virtual void set_backdrop(const std::string &area, BackdropMode mode) = 0;
    // POST /api/v1/backdrops {area, delete:true}: the area's own picture deleted (the page asked
    // first).
    virtual void delete_backdrop(const std::string &area) = 0;
    // Ends the app on the console (the preview only says so).
    virtual void quit_app() = 0;
    // The app's own update: "check", "install", "later", "cancel" go to POST /api/v1/update;
    // "ask" only opens the update window (selfupdate.ask_round).
    virtual void selfupdate_action(const std::string &action) = 0;
    // The older copies of the app (selfcopies.c): "install" with the copies the new version
    // replaces (none: it replaces nothing and asks nothing), "copies_replace" with the copies to
    // replace now, "copies_skip" (no ids): they stay as they are. skip: the unticked ones of a
    // "copies_replace", which the app then remembers as declined.
    virtual void selfupdate_copies(const std::string &action, const std::vector<std::string> &ids,
                                   const std::vector<std::string> &skip) = 0;
    // Preview only: steps the link through starting / failed / online so
    // the tour can photograph those screens.
    virtual void debug_cycle_link()
    {
    }
};

// The source the screen uses. The PS5 entry point installs the HTTP source;
// without one the invented data is used (PC preview, unit tests).
Source &source();
void set_source(Source *source);

// "47,8 GB", "512 MB" (German decimal comma).
std::string format_bytes(std::uint64_t bytes);
// "82 MB/s", "6,4 MB/s", "340 KB/s": the speed of a copy.
std::string format_rate(std::uint64_t bytes_per_second);
// "40 Sek.", "12 Min.", "1 Std. 05 Min.": what is left.
std::string format_eta(int seconds);
// "Kopiere 1 von 2 Dateien/Ordnern" (the one being worked on is items_done + 1), "Kopiere 1
// Datei/Ordner"; kind is copy, move or delete; without a count the plain "Kopieren".
std::string format_job_title(const std::string &kind, int items_done, int items);
// "von /mnt/usb0/neu nach /mnt/ext1"; "Ziel: …" when the entries come from several folders; for a
// delete "Ordner: …".
std::string format_job_route(const std::string &kind, const std::string &from,
                             const std::string &dest);
// "17 von 40 Dateien"; a delete adds the folders it has removed ("· 3 Ordner gelöscht"), and one of
// only empty folders shows just those ("200 Ordner gelöscht", test 13.12.2026: it stood on "0 von 0
// Dateien" for ten minutes). lead replaces the files part when given (bytes of a copy).
std::string format_job_amount(const std::string &kind, int files_done, int files_total,
                              int folders_done, const std::string &lead = "");
// "2,9 h", "35 min", "–" for nothing.
std::string format_playtime(std::uint64_t seconds);
// A PS5 game whose param.json asks for a newer firmware than the console's (newer): whether it
// starts is decided by the SDK it is built with, and that fits when it is not newer than the
// console (fits). Seen 23.11.2026: param.json 13.60, eboot.bin SDK 12.00, console 12.00, runs
// without a backport. Both false when it is not newer or something is unknown.
struct FwFit
{
    bool newer = false;
    bool fits = false;
};
FwFit fw_fit(const Game &g);
// "46,3" for 46.3 (German decimal comma; "46.3" once English is the language, see
// set_decimal_point).
std::string format_decimal(float value, int decimals);
// The decimal sign of every number the app formats: ',' (the default) or '.'; the app sets it when
// the language changes (English '.', the others ',').
void set_decimal_point(char sign);
// "23:00" for 1380 minutes after midnight (wraps at a day).
std::string format_clock(int minutes);
// "14:03:07" for a time in ms since 1970, shifted by tz_offset_min.
std::string format_time_of_day(std::int64_t ms, int tz_offset_min);
// "27.10.2026" for seconds since 1970.
std::string format_date(std::int64_t seconds);
// Appends the lines newer than the last one in `ring`, keeps at most `keep`; true when anything was
// added.
bool klog_append(std::vector<KlogLine> &ring, const std::vector<KlogLine> &fresh, std::size_t keep);

} // namespace hui::ps5cc
