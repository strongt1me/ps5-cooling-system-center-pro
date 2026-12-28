// ps5cc - The game tools' plans: what the console app answers before a copy, a conversion, a move,
// a check or a delete.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The rules are the web app's (web/app.js: cpBlocked, cvBlocked, mvBlocked, the unpack and delete
// dialogs), so both faces refuse the same targets with the same words; the console app checks
// everything again at the start.

#pragma once

#include "ps5cc/data.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct cJSON;

namespace hui::ps5cc
{

// One destination file or folder on a drive (copy: per mode; convert: per mode and format).
struct PlanDest
{
    bool present = false;
    std::string path;
    bool exists = false;
    bool unfinished = false; // a leftover of this app, replaced at the start
    std::uint64_t unfinished_bytes = 0;
    int enough_space = -1; // -1: not said, 0 or 1
    bool path_too_long = false;
    // copy into Kraken-Games: Kraken Mount's list does not name the folder
    bool not_searched = false;
    bool config_old = false; // ... because it is still the app's own list with the old name
};

// The kinds of target, as the console names them: homebrew (ShadowMountPlus finds it), backup (kept
// only) and, since 27.11.2026, kraken (<drive>/Kraken-Games: Kraken Mount finds it). The numbers
// stay as they were (0 homebrew, 1 backup); the form shows them as A ShadowMountPlus, B Kraken
// Mount, C backup (kModeOrder).
constexpr int kModes = 3;
constexpr int kOps = 4; // ffpfsc, ffpkg, exfat, fpkg
constexpr int kModeHomebrew = 0;
constexpr int kModeBackup = 1;
constexpr int kModeKraken = 2;
constexpr const char *kModeKeys[kModes] = {"homebrew", "backup", "kraken"};
constexpr int kModeOrder[kModes] = {kModeHomebrew, kModeKraken, kModeBackup};
constexpr const char *kOpKeys[kOps] = {"ffpfsc", "ffpkg", "exfat", "fpkg"};

// The debug FPKG (written by Dump Forge, 14.11.2026) is one format with four compression levels;
// the console app knows each level as an op of its own.
constexpr int kOpFpkg = 3;
constexpr int kLevels = 4;
constexpr const char *kLevelOps[kLevels] = {"fpkg", "fpkg-bal", "fpkg-min", "fpkg-raw"};
constexpr const char *kLevelNames[kLevels] = {"Schnell", "Ausgewogen", "Kleinste", "Unkomprimiert"};
constexpr int kLevelRaw = 3; // stored: nothing is compressed
// The same levels of the PS4 package of a PS4 game (Dump Forge 0.7.1, 22.12.2026: zlib).
constexpr const char *kPs4LevelOps[kLevels] = {"ps4pkg", "ps4pkg-bal", "ps4pkg-min", "ps4pkg-raw"};

// Packing the game into LZ4 or zstd asset packs while an exFAT or ffpkg image is written
// (19.11.2026): Dump Forge does it. The levels are the ones the page offers (the middle one first,
// as the packing window of a game does); zstd is read by AMPR EMU NG only, LZ4 by it or by the
// original APR-EMU.
constexpr int kPackNone = 0;
constexpr int kPackLz4 = 1;
constexpr int kPackZstd = 2;
constexpr int kLz4Levels = 3;
constexpr int kLz4LevelValues[kLz4Levels] = {9, 3, 12};
constexpr int kZstdLevels = 4;
constexpr int kZstdLevelValues[kZstdLevels] = {5, 1, 9, 19};

// "Original danach" (18.11.2026): what becomes of the game's original once a copy, a conversion or
// an unpack has been written and checked. The console app does it after the check, never before.
constexpr int kOrigKeep = 0; // the default: nothing is sent
constexpr int kOrigDelete = 1;
constexpr int kOrigMove = 2;
constexpr int kOrigWays = 3;
constexpr const char *kOrigKeys[kOrigWays] = {"keep", "delete", "move"};

// A place the plan offers: a drive (copy, convert, image unpack) or a folder of ShadowMountPlus
// (move, unpack).
struct PlanDrive
{
    std::string mount; // what the start is given: the mount, or for move and unpack the folder
    std::string label; // the drive's name, or the folder
    std::string drive; // move and unpack: the drive the folder is on
    std::string fs;
    std::uint64_t free_bytes = 0;
    bool enough_space = true;
    bool fat32_too_big = false;
    bool fat32_too_big_ffpkg = false;
    bool source_here = false;
    bool here = false;          // move: the game lies in this folder now
    bool exists = false;        // image unpack: the folder exists; move/unpack: the folder exists
    bool path_too_long = false; // image unpack
    std::string path;           // image unpack: the folder it would write
    std::string target;         // move and unpack: what the result would be called
    bool target_exists = false;
    std::array<PlanDest, kModes> copy{};
    std::array<std::array<PlanDest, kOps>, kModes> convert{};
};

struct StreamRisk
{
    bool risky = false;
    bool big_data = false;
    std::uint64_t data_bytes = 0;
    std::uint64_t container_bytes = 0;
    std::vector<std::string> containers;
    std::string stream_dir;
    std::uint64_t stream_dir_bytes = 0;
};

// Plain ELF executables of a folder game (fsign.c): the console does not start them. A conversion,
// and packing into a new folder, write them as FSELF; the plan names them beforehand.
struct UnsignedExec
{
    std::uint64_t count = 0;        // the ones that can be signed
    std::uint64_t refused = 0;      // the ones with an odd header: left as they are
    std::vector<std::string> files; // the first few
};

// Dump Forge, the engine of the debug FPKG: built into the app, so always there; its version.
struct Engine
{
    bool known = false; // the plan said anything about it
    bool installed = false;
    bool running = false;
    std::string version;
};

// A DLC the game's dlc_emu.ini lists ([PSAC] with its data folder, [PSAL] a licence alone): with
// the format FPKG, Dump Forge 0.6.1 can build a package of its own for it (30.11.2026).
struct PlanDlc
{
    std::string content_id, name, section;
    bool data = false; // a folder with files: the package carries them; else the licence alone
    std::uint64_t bytes = 0;
    std::string blocked; // why it cannot be built now ("" when it can): shown greyed out
};

constexpr int kDlcMax = 64; // more is not shown (the console app sends at most this many)

struct Plan
{
    Tool tool = Tool::copy;
    bool ok = false;
    std::string error; // why there is no plan
    std::string id, name, source, kind;
    bool running = false, busy = false, other_busy = false;
    std::uint64_t size_bytes = 0;
    std::uint64_t files = 0;
    std::uint64_t skipped = 0;
    std::vector<PlanDrive> drives;
    // ---- convert ----
    bool ps4 = false;
    std::uint64_t raw_bytes = 0;
    std::uint64_t ffpkg_bytes = 0;
    std::string ffpkg_error;
    std::string
        fpkg_error; // no debug FPKG: packs that could not be looked at, or both kinds of packs
    // Packing the game on its way into an exFAT or ffpkg image: "pack_ok" says it can be offered,
    // "pack_error" why it cannot (a PS4 game, packs already, not readable). An older console app
    // says neither, and then the choice is not shown.
    bool pack_ok = false;
    std::string pack_error;
    // A game in AMPR packs ("zstd" / "lz4"): Kraken Mount takes no package with packs in it, so
    // Dump Forge decodes them while it writes the debug FPKG; the package then holds the unpacked
    // game, this big (0: not known, an image).
    std::string fpkg_unpack;
    std::uint64_t fpkg_unpack_bytes = 0;
    std::vector<std::string> ops; // the formats the console app knows by name, in its order
    // A PS4 game whose console app offers "ps4pkg" (14.12.2026): its package is the PS4 package
    // with the trophies, not the debug FPKG. It is the format kOpFpkg on this screen (ops holds
    // "fpkg" for it; the targets are the FPKG's), with no DLC; op_key(p, c) names it. It has the
    // levels when the console app says so (an older one stores the package).
    bool ps4pkg = false;
    bool ps4pkg_levels = false;
    // The source is marked as a PS4 update, which fpkg_error says. A game that was dumped with its
    // update installed is marked the same: the switch "Das ist das ganze Spiel" (PlanChoice::whole)
    // lifts the reason, and the app tells Dump Forge so (whole_game, 28.12.2026).
    bool ps4_update = false;
    StreamRisk stream;
    UnsignedExec unsigned_exec;
    Engine dumpforge;         // the format "fpkg"
    std::vector<PlanDlc> dlc; // the format "fpkg": what can get a package of its own
    std::string dlc_note;     // ... or why none can (a game in AMPR packs)
    // ---- move and unpack (ShadowMountPlus) ----
    std::string op, image_type;
    // ---- image unpack, check, repair ----
    bool damaged = false;
    std::string format, why, note;
    bool can_check = false, can_unpack = false;
    std::uint64_t image_bytes = 0;
    std::string repair_state = "na"; // na, fine, fixable, broken
    std::string repair_why;
    std::uint64_t repair_declared = 0, repair_actual = 0;
    bool checked = false; // a last check exists
    bool check_clean = false;
    std::int64_t check_when = 0;
    std::uint64_t check_files = 0, check_bad_files = 0;
    std::string check_container;
    std::vector<std::string> check_bad;
    // ---- delete ----
    std::string path, version, keeps, confirm; // the delete plan's "note" is read into note above
    std::vector<std::string> items;
    bool can_delete = false;
};

// What the person chose in a plan's dialog.
struct PlanChoice
{
    int mode = -1; // copy and convert: 0 homebrew, 1 backup, -1 not chosen yet
    int op = -1;   // convert: index into kOpKeys
    int level = 0; // convert, format fpkg: index into kLevelOps
    // convert, formats exFAT and ffpkg: pack the game into LZ4 or zstd packs while the image is
    // written (kPackNone, kPackLz4, kPackZstd), with the level (an index into kLz4LevelValues or
    // kZstdLevelValues). The runtime is AMPR EMU NG (Dump Forge 0.6.0 no longer carries the
    // original APR-EMU). Only counts where packing() says so.
    int pack = kPackNone;
    int pack_level = 0;
    int drive = -1; // index into Plan::drives
    bool ampr = false;
    // convert, the PS4 package of a source marked as an update: the person says it is the whole
    // game with its update installed. Only counts where whole_game() says so.
    bool whole = false;
    // convert: check the result the quick way (structure and a sample), no checksum file
    bool quick = false;
    // unpack, only when the app has no "Original danach" plan (an older one): the old switch; else
    // the way of `orig` below takes its place
    bool delete_source = false;
    // copy, convert, unpack: what becomes of the original afterwards (kOrigKeep, kOrigDelete,
    // kOrigMove) and, for a move, the absolute folder it goes to (orig_dest_of)
    int orig = kOrigKeep;
    std::string orig_dest;
    // the original the person saw (OrigPlan::path): sent along, so that the app refuses when the
    // title lies somewhere else by the time the job starts
    std::string orig_path;
    // convert: the template of the result's name ({titel} {id} {version} {quelle}); empty: the name
    // of the source
    std::string name;
    // convert, format FPKG: the content ids of the DLC that get a package of their own beside the
    // game's (Plan::dlc order); empty: the game's package alone
    std::vector<std::string> dlc;
};

// The template the name row offers (what the console names a game: title, id, version).
constexpr const char *kNameTemplate = "{titel} [{id}] v{version}";

// One line of the check before a conversion starts (POST /api/v1/library/convert/check): level is
// "ok", "warn" or "error".
struct CheckRow
{
    std::string id, level, text, hint;
};

// The whole answer: red rows stop the start and the queue, a yellow "busy" row only the start.
struct ConvertCheck
{
    bool ok = false;
    std::string error; // why there is no answer
    std::vector<CheckRow> rows;
    bool can_start = false;
    bool can_queue = false;
    std::string target; // the full path of the result
    std::string stem;   // its name without the ending
};

// One entry of the queue of conversions (GET /api/v1/library/convert/queue): state is "waiting",
// "running", "done", "failed" or "cancelled".
struct QueueItem
{
    int qid = 0;
    std::string id, name, op, mode, mount, target, state, message;
    std::string pack; // "lz4" or "zstd" when the entry packs the game while it writes the image
    int pack_level = 0;
    int dlc = 0; // format FPKG: how many DLC packages follow the game's
    std::uint64_t output_bytes = 0;
    double elapsed_s = 0.0;
    std::vector<std::string> hints; // what Dump Forge said about the entry's job (as Job::hints)
};

struct ConvertQueue
{
    bool ok = false;
    bool running = false; // the queue starts entries
    int running_id = 0;
    std::vector<QueueItem> items;
    int open = 0; // waiting or running
    int done = 0;
    int failed = 0; // failed or cancelled
};

// A step of a conversion as the job card shows it: the name and what stands under it ("16:06 · 51
// %", "noch offen").
struct StageText
{
    std::string label, detail, state;
};

// The tools a game offers, in menu order, from the library's flags.
std::vector<Tool> tools_for(const Game &game);
const char *tool_label(Tool tool);
// True when the game lies as an image file the console app can read itself.
bool is_image(const Game &game);
// The job card a started tool shows up on.
JobKind job_of(Tool tool);

// The answer of a plan route; a reply that failed becomes ok = false with its message.
Plan parse_plan(Tool tool, const PlanReply &reply);

// Why this drive cannot be chosen ("" when it can).
std::string drive_blocked(const Plan &plan, const PlanChoice &choice, const PlanDrive &drive);
// Why nothing can start at all ("" when something can).
std::string run_blocked(const Plan &plan);
// Where the result lands with this choice ("" when it is not complete).
std::string target_of(const Plan &plan, const PlanChoice &choice);
// The chosen drive's own destination entry, or null.
const PlanDest *dest_of(const Plan &plan, const PlanChoice &choice);
// True when the start may be pressed.
bool ready(const Plan &plan, const PlanChoice &choice);
// The choice the dialog opens with, as the web app picks it.
PlanChoice first_choice(const Plan &plan, const Game *game);
// The op the console app is given for this choice ("ffpfsc", "fpkg-min" ...); "" when none is
// chosen.
std::string op_key(const PlanChoice &choice);
// The same for this plan: "ps4pkg" (or one of its levels) for the format kOpFpkg of a PS4 game
// (Plan::ps4pkg).
std::string op_key(const Plan &plan, const PlanChoice &choice);
// True for the console app's ops of a package: the debug FPKG ("fpkg", "fpkg-bal", "fpkg-min",
// "fpkg-raw") and the PS4 package ("ps4pkg" and its levels).
bool is_fpkg_op(const std::string &op);
// True when the result gets smaller than the game (ffpfsc and a compressed package): the step is
// "Komprimieren".
bool squeezes(const std::string &op);
// The op in words for the queue: "FPKG · schnell", the others as they are; with `pack` ("lz4" or
// "zstd") "exfat · LZ4-Packs".
std::string op_label(const std::string &op, const std::string &pack = {});
// ---- packing while an image is written (19.11.2026) ----
// True for the formats that can pack on the way: exFAT and ffpkg.
bool pack_op(int op);
// True when the console app speaks of packing for this game at all (an older one does not).
bool pack_known(const Plan &plan);
// True when this choice packs: a packing format, a game that can be packed, and a way chosen.
bool packing(const Plan &plan, const PlanChoice &choice);
// The words the console app takes: "lz4", "zstd" (kPackNone: "").
const char *pack_key(int pack);
// The level of the choice as a number for the console app (LZ4 9, 3 or 12; zstd 5, 1, 9 or 19).
int pack_level_value(const PlanChoice &choice);
// "LZ4-Packs", "zstd-Packs" for "lz4", "zstd"; "" for anything else.
std::string pack_label(const std::string &pack);
// Whether the choice sends "whole_game": the PS4 package of a source the plan calls an update, with
// the switch on. The package's reason (fpkg_error) does not hold then.
bool whole_game(const Plan &plan, const PlanChoice &choice);
// The switch went on while no format was chosen: the package was greyed out, and it may be the only
// one the plan offers (a row with one option cannot be stepped). The package is taken then, at its
// first level. True when the choice changed.
bool choose_whole_game(const Plan &plan, PlanChoice &choice);
// The body of the start's POST, exactly as the web app sends it.
std::string start_body(const Plan &plan, const PlanChoice &choice);
// Why a compressed image may stutter, one sentence each; empty when nothing speaks against it.
std::vector<std::string> stream_reasons(const Plan &plan);
// The names of the unsigned executables, comma-separated, with "…" when there are more than shown;
// "" when none.
std::string unsigned_names(const UnsignedExec &u);
// "exFAT", "FAT32", "UFS" for the console's file system names.
std::string fs_label(const std::string &fs);

// ---- the check before a conversion, the queue and the steps (13.11.2026) ----
// The answer of the check; a reply that failed becomes ok = false with its message.
ConvertCheck parse_check(const CheckReply &reply);
// The body of the check's POST for this choice; "" while format, kind or drive is not chosen yet.
std::string check_body(const Plan &plan, const PlanChoice &choice);
// The body that puts the conversion into the queue (as the start's, plus the action).
std::string queue_add_body(const Plan &plan, const PlanChoice &choice);
// {"action": ..., "qid": ...} for remove, retry, start, stop and clear (qid only where it is not
// 0).
std::string queue_action_body(const std::string &action, int qid = 0);
ConvertQueue parse_queue(const std::string &json);
// "1 Hinweis von Dump Forge", "3 Hinweise von Dump Forge": what the card of a conversion says when
// Dump Forge said something about the job that the person should hear; "" for none.
std::string hints_count_text(std::size_t n);
// The sentences for the window of them: up to three with a blank line between, more of them
// numbered and without one - the window has 16 lines, and seven sentences with blank lines lost
// their end (28.12.2026).
std::string hints_body(const std::vector<std::string> &said);
// The sentences of "hints" in a job or a queue entry of the app (an array of texts; anything else
// in it is left out).
std::vector<std::string> hint_list(const cJSON *owner);
// "0:42", "16:06", "1:02:11" (the time of a step).
std::string duration_text(double ms);
// The steps of a conversion's job with their times; empty when the app sent none.
std::vector<StageText> stage_texts(const Job &job);
// The words under the "Warteschlange" line: "2 offen · 1 fertig · 1 mit Fehler".
std::string queue_summary(const ConvertQueue &queue);
// The queue's list shows an entry's words in one line. When that line cuts them (an error that
// ends with a path), the focused entry's words are written out below the list: the lines to keep
// free for them, 0 when the row shows them whole. width is what the words measure in the row's
// size, room what the row has for them, wrapped the lines they take below the list.
// Eight lines hold the longest message the console sends (640 bytes) unless it is all capitals;
// the list keeps four of its rows then.
inline constexpr int kQueueDetailMax = 8;
int queue_detail_lines(float width, float room, std::size_t wrapped);

// ---- "Original danach" (18.11.2026) ----
// A drive the original may be moved to.
struct OrigDrive
{
    std::string mount; // "/mnt/usb0"
    std::string label; // "usb0", "Interne SSD", "M.2-Erweiterung"
    std::string kind;  // "internal", "m2", "usb"
    std::uint64_t free_bytes = 0;
    std::string default_dest; // the folder offered on this drive: "/mnt/usb0/PS5-Sicherung/Spiele"
};

// GET /api/v1/library/orig/plan?id=: where the original lies, which ways the app allows and the
// drives for a move.
struct OrigPlan
{
    bool ok = false;
    std::string error; // why there is no plan (an older app, an unknown title)
    std::string id, name;
    std::string path, kind; // the original: its path, "folder", "image", "installed" or "other"
    std::string mount, label;
    std::uint64_t size_bytes = 0;
    bool can_delete = false;
    std::string delete_why; // why not, when it cannot be
    bool can_move = false;
    std::string move_why;
    std::string default_folder; // "PS5-Sicherung/Spiele"
    bool kraken_running =
        false; // Kraken Mount on: "Behalten" may make it take the result as the source
    std::vector<OrigDrive> drives;
};

// What the person chose in the rows "Original danach", "Datenträger" and "Ordner".
struct OrigChoice
{
    int after = kOrigKeep;
    int drive = -1; // index into OrigPlan::drives
    std::string
        folder; // typed: under the drive ("Sicherung/Spiele") or absolute; "": the drive's own
};

// GET /api/v1/library/orig/check?id=&dest=: is this folder fit for the original?
struct OrigCheck
{
    bool ok = false;   // an answer came
    std::string error; // why not
    std::string level; // "ok" or "error"
    bool can_move = false;
    std::string text; // one German sentence, for the check line
    std::string dest, target;
    std::uint64_t free_bytes = 0;
    std::uint64_t need_bytes = 0;
    bool smp_searches = false; // ShadowMountPlus searches this folder
};

// One entry of GET /api/v1/library/orig/status: kind is "convert", "copy" or "unpack", mode
// "delete" or "move", state "waiting", "running", "done", "failed" or "skipped".
struct OrigItem
{
    std::string id, name, kind, mode, state, message, target;
    std::int64_t updated_ms = 0;
    std::int64_t armed_ms =
        0; // when the choice was noted (the console's monotonic clock); 0: an older app
};

struct OrigStatus
{
    bool ok = false;
    bool active = false;
    std::vector<OrigItem> items; // newest first
};

OrigPlan parse_orig_plan(const OrigReply &reply);
OrigCheck parse_orig_check(const OrigReply &reply);
OrigStatus parse_orig_status(const std::string &json);

// Keep, and for a move the first drive that is not the original's own and has room for it (else
// the first that is not its own, else the first).
OrigChoice first_orig_choice(const OrigPlan &plan);
// Why this way (kOrigDelete, kOrigMove) cannot be chosen: the plan's own words; "" when it can.
std::string orig_way_blocked(const OrigPlan &plan, int way);
// The way the person lands on after pressing left or right: the one wanted, or when the plan
// refuses it the next one in that direction that is allowed ("Behalten" always is).
int orig_next_way(const OrigPlan &plan, int wanted, bool forward);
// The folder the original would go to, absolute: the typed folder (under the drive, or absolute
// when it starts with a "/"), else the drive's own proposal; "" while no drive is chosen.
std::string orig_dest_of(const OrigPlan &plan, const OrigChoice &choice);
// The same as the row "Ordner" shows it: under the drive ("PS5-Sicherung/Spiele"), or the whole
// path when it lies elsewhere.
std::string orig_folder_text(const OrigPlan &plan, const OrigChoice &choice);
// True when the result of this tool and choice lands in a folder ShadowMountPlus searches: a copy
// or a conversion as "A · Spielbar mit ShadowMountPlus" (the folder homebrew; "B · Spielbar mit
// Kraken Mount" goes to Kraken-Games, which it does not search), an unpack always.
bool result_in_search_folder(Tool tool, const PlanChoice &choice);
// The note for "Behalten" when original and result both lie in a searched folder; "" otherwise
// (and for every other way).
std::string orig_keep_note(Tool tool, const PlanChoice &choice);
// The second line of that note while Kraken Mount runs ("" otherwise, and where there is no note).
std::string orig_keep_kraken_note(Tool tool, const PlanChoice &choice, const OrigPlan &plan);
// The hand-over to Kraken Mount (14.12.2026): a PS4 package built for Kraken Mount. Kraken Mount
// takes it in only once no other tool has the title registered; "Verschieben" or "Löschen" lets the
// original go, and the console app asks Kraken Mount to look again right after.
bool kraken_handover(const Plan &plan, const PlanChoice &choice);
// Whether the dialog picks "Verschieben" for it by itself, as long as the person has not chosen a
// way: only while Kraken Mount runs. With it off the game would be gone from the home screen
// without anyone having chosen that (review of 16.12.2026).
bool handover_moves(const Plan &plan, const PlanChoice &choice, const OrigPlan &orig);
// Why the start (and the queue) must not go ahead because of the original; "" when nothing speaks
// against it. A check that has not arrived yet is the caller's business (it waits).
std::string orig_blocked(const OrigPlan &plan, const PlanChoice &choice, const OrigCheck &check);
// "Gelöscht wird „Name“ (9,4 GB) aus /data/homebrew/PPSA23000. Spielstände bleiben."
std::string orig_delete_warning(const OrigPlan &plan);
// The lines under the name in the question that comes before a delete: where it lies, what stays.
std::vector<std::string> orig_delete_notes(const OrigPlan &plan);
// The entry of the status that belongs to a job: the newest one of this kind ("copy", "convert",
// "unpack") for this title id (when the job knows it), else for this name; null when none. With the
// job's start (started_ms, the console's monotonic clock; 0: not known) only an entry chosen at
// that start counts: an older job's entry of the same game is not this job's (review 30.11.2026).
const OrigItem *orig_status_for(const OrigStatus &status, const std::string &kind,
                                const std::string &id, const std::string &name,
                                std::int64_t started_ms = 0);
// The words a job card adds for its original: the entry's message; "" when there is none, or while
// the job still runs and the entry only waits (the card has the progress then).
std::string orig_card_text(const OrigItem &item, bool job_active);

} // namespace hui::ps5cc
