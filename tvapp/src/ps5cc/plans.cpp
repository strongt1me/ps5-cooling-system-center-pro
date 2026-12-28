// ps5cc - The game tools' plans: parsing, the rules that refuse a target, the bodies that start a
// job.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ps5cc/plans.hpp"

#include "third_party/cjson/cJSON.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace hui::ps5cc
{

namespace
{

// The room an image unpack keeps free beside the files (imgjob.c, IJ_RESERVE).
constexpr std::uint64_t kUnpackReserve = 256ull * 1024ull * 1024ull;

std::string str(const cJSON *object, const char *name)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, name);
    return cJSON_IsString(item) && item->valuestring != nullptr ? item->valuestring : "";
}

double num(const cJSON *object, const char *name)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, name);
    return cJSON_IsNumber(item) && item->valuedouble > 0.0 ? item->valuedouble : 0.0;
}

std::uint64_t bytes(const cJSON *object, const char *name)
{
    return static_cast<std::uint64_t>(num(object, name));
}

bool flag(const cJSON *object, const char *name)
{
    return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(object, name));
}

// The web app tests "enough_space === false": a missing field is not a refusal.
int tri(const cJSON *object, const char *name)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, name);
    return cJSON_IsBool(item) ? (cJSON_IsTrue(item) ? 1 : 0) : -1;
}

PlanDest parse_dest(const cJSON *object, const char *path_key)
{
    PlanDest d;
    if (!cJSON_IsObject(object))
        return d;
    d.present = true;
    d.path = str(object, path_key);
    d.exists = flag(object, "exists");
    d.unfinished = flag(object, "unfinished");
    d.unfinished_bytes = bytes(object, "unfinished_bytes");
    d.enough_space = tri(object, "enough_space");
    d.path_too_long = flag(object, "path_too_long");
    d.not_searched = flag(object, "not_searched");
    d.config_old = flag(object, "config_old");
    return d;
}

std::string base_name(const std::string &path)
{
    const std::size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string quoted(const std::string &text)
{
    return "„" + text + "“";
}

std::string json_text(cJSON *root)
{
    char *text = cJSON_PrintUnformatted(root);
    std::string out = text != nullptr ? text : "{}";
    cJSON_free(text);
    cJSON_Delete(root);
    return out;
}

bool chosen(const Plan &plan, const PlanChoice &choice)
{
    return choice.drive >= 0 && choice.drive < static_cast<int>(plan.drives.size());
}

// What the console app is told about the original (the fields stay out for "Behalten").
void add_orig(cJSON *root, const PlanChoice &c)
{
    if (c.orig == kOrigDelete)
    {
        cJSON_AddStringToObject(root, "orig_after", kOrigKeys[kOrigDelete]);
        if (!c.orig_path.empty())
            cJSON_AddStringToObject(root, "orig_path", c.orig_path.c_str());
    }
    else if (c.orig == kOrigMove)
    {
        cJSON_AddStringToObject(root, "orig_after", kOrigKeys[kOrigMove]);
        cJSON_AddStringToObject(root, "orig_dest", c.orig_dest.c_str());
        if (!c.orig_path.empty())
            cJSON_AddStringToObject(root, "orig_path", c.orig_path.c_str());
    }
}

// What a request says about packing: nothing at all when the game is not packed (the bodies of
// before stay as they were), else the way, the level and for LZ4 the runtime.
void add_pack(cJSON *root, const Plan &p, const PlanChoice &c)
{
    if (!packing(p, c))
        return;
    cJSON_AddStringToObject(root, "pack", pack_key(c.pack));
    cJSON_AddNumberToObject(root, "pack_level", pack_level_value(c));
    // LZ4 packs get AMPR EMU NG: Dump Forge 0.6.0 no longer carries the original APR-EMU
    if (c.pack == kPackLz4)
        cJSON_AddStringToObject(root, "pack_runtime", "ng");
}

// The DLC that get a package of their own: only with the format FPKG and only when some are chosen
// (the bodies of before stay as they were).
void add_dlc(cJSON *root, const PlanChoice &c)
{
    if (c.op != kOpFpkg || c.dlc.empty())
        return;
    cJSON *list = cJSON_AddArrayToObject(root, "dlc");
    for (const std::string &id : c.dlc)
        cJSON_AddItemToArray(list, cJSON_CreateString(id.c_str()));
}

// Spaces at both ends and slashes at the end are not part of a folder.
std::string trimmed_folder(std::string text)
{
    while (!text.empty() && (text.back() == ' ' || text.back() == '/'))
        text.pop_back();
    std::size_t from = 0;
    while (from < text.size() && text[from] == ' ')
        ++from;
    return text.substr(from);
}

} // namespace

bool is_image(const Game &game)
{
    const std::string &f = game.format;
    return !f.empty() && f != "folder" && f != "pkg" && f != "fpkg" && f != "fpkgmount" &&
           !game.path.empty() && game.path[0] == '/';
}

std::vector<Tool> tools_for(const Game &game)
{
    std::vector<Tool> out;
    if (game.can_copy)
        out.push_back(Tool::copy);
    if (game.can_convert)
        out.push_back(Tool::convert);
    if (game.can_move)
        out.push_back(Tool::move);
    if (game.can_unpack)
        out.push_back(Tool::unpack);
    if (is_image(game))
    {
        out.push_back(Tool::image_unpack);
        out.push_back(Tool::image_check);
        // Repaired is only a compressed image whose size disagrees with its header (imgjob.c).
        if (game.format == "ffpfsc")
            out.push_back(Tool::image_repair);
    }
    out.push_back(Tool::erase);
    return out;
}

const char *tool_label(Tool tool)
{
    switch (tool)
    {
    case Tool::copy:
        return "Kopieren";
    case Tool::convert:
        return "Konvertieren";
    case Tool::move:
        return "Verschieben";
    case Tool::unpack:
        return "Entpacken";
    case Tool::image_unpack:
        return "In einen Ordner entpacken";
    case Tool::image_check:
        return "Abbild prüfen";
    case Tool::image_repair:
        return "Abbild reparieren";
    case Tool::erase:
        return "Löschen";
    case Tool::count:
        break;
    }
    return "";
}

JobKind job_of(Tool tool)
{
    switch (tool)
    {
    case Tool::copy:
        return JobKind::copy;
    case Tool::convert:
        return JobKind::convert;
    case Tool::move:
    case Tool::unpack:
        return JobKind::storage;
    case Tool::erase:
        return JobKind::deletion;
    default:
        return JobKind::image;
    }
}

std::string fs_label(const std::string &fs)
{
    if (fs == "exfatfs" || fs == "exfat")
        return "exFAT";
    if (fs == "msdosfs")
        return "FAT32";
    // a USB drive the app may not ask yet whether it is FAT32 (shortly after an eject)
    if (fs == "exfatfs?")
        return "exFAT/FAT32?";
    if (fs == "ufs" || fs == "nullfs")
        return "UFS";
    return fs;
}

Plan parse_plan(Tool tool, const PlanReply &reply)
{
    Plan p;
    p.tool = tool;
    p.id = reply.id;
    if (!reply.ok)
    {
        p.error = reply.error.empty() ? "Die App hat nicht geantwortet." : reply.error;
        return p;
    }
    cJSON *root = cJSON_Parse(reply.json.c_str());
    if (!cJSON_IsObject(root))
    {
        cJSON_Delete(root);
        p.error = "Die Antwort der App ist nicht lesbar.";
        return p;
    }
    p.ok = true;
    const std::string id = str(root, "title_id");
    if (!id.empty())
        p.id = id;
    else if (!str(root, "id").empty())
        p.id = str(root, "id");
    p.name = str(root, "name");
    p.source = str(root, "source");
    p.kind = str(root, "kind");
    p.running = flag(root, "running");
    p.busy = flag(root, "busy");
    p.other_busy = flag(root, "other_busy");
    p.size_bytes = bytes(root, "size_bytes");
    p.files = bytes(root, "files");
    p.skipped = bytes(root, "skipped");

    p.ps4 = flag(root, "ps4");
    p.raw_bytes = bytes(root, "raw_bytes");
    p.ffpkg_bytes = bytes(root, "ffpkg_bytes");
    p.ffpkg_error = str(root, "ffpkg_error");
    p.fpkg_error = str(root, "fpkg_error");
    p.pack_ok = flag(root, "pack_ok");
    p.pack_error = str(root, "pack_error");
    p.fpkg_unpack = str(root, "fpkg_unpack");
    p.fpkg_unpack_bytes = bytes(root, "fpkg_unpack_bytes");
    // DLC that can get a package of their own (format FPKG): only entries with a content id
    const cJSON *dlc_item = nullptr;
    cJSON_ArrayForEach(dlc_item, cJSON_GetObjectItemCaseSensitive(root, "dlc"))
    {
        PlanDlc d;
        d.content_id = str(dlc_item, "content_id");
        if (d.content_id.empty() || static_cast<int>(p.dlc.size()) >= kDlcMax)
            continue;
        d.name = str(dlc_item, "name");
        d.section = str(dlc_item, "section");
        d.data = flag(dlc_item, "data");
        d.blocked = str(dlc_item, "blocked");
        d.bytes = bytes(dlc_item, "bytes");
        p.dlc.push_back(std::move(d));
    }
    p.dlc_note = str(root, "dlc_note");
    const cJSON *item = nullptr;
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(root, "ops"))
    {
        // Only formats this screen knows by name: the value is text like any other.
        if (!cJSON_IsString(item) || item->valuestring == nullptr)
            continue;
        for (const char *key : kOpKeys)
        {
            if (std::string(item->valuestring) == key)
                p.ops.push_back(key);
        }
        // the PS4 package of a PS4 game: the place of the format FPKG (its targets are under
        // "fpkg")
        if (std::string(item->valuestring) == "ps4pkg" &&
            std::find(p.ops.begin(), p.ops.end(), "fpkg") == p.ops.end())
        {
            p.ops.emplace_back("fpkg");
            p.ps4pkg = true;
            p.ps4pkg_levels = flag(root, "ps4pkg_levels");
            p.ps4_update = flag(root, "ps4_update");
        }
    }
    const cJSON *engine = cJSON_GetObjectItemCaseSensitive(root, "dumpforge");
    if (cJSON_IsObject(engine))
    {
        p.dumpforge.known = true;
        p.dumpforge.installed = flag(engine, "installed");
        p.dumpforge.running = flag(engine, "running");
        p.dumpforge.version = str(engine, "version");
    }
    const cJSON *risk = cJSON_GetObjectItemCaseSensitive(root, "stream_risk");
    p.stream.risky = flag(risk, "risky");
    p.stream.big_data = flag(risk, "big_data");
    p.stream.data_bytes = bytes(risk, "data_bytes");
    p.stream.container_bytes = bytes(risk, "container_bytes");
    p.stream.stream_dir = str(risk, "stream_dir");
    p.stream.stream_dir_bytes = bytes(risk, "stream_dir_bytes");
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(risk, "containers"))
    {
        if (cJSON_IsString(item) && item->valuestring != nullptr)
            p.stream.containers.push_back(item->valuestring);
    }

    const cJSON *unsig = cJSON_GetObjectItemCaseSensitive(root, "unsigned_exec");
    p.unsigned_exec.count = bytes(unsig, "count");
    p.unsigned_exec.refused = bytes(unsig, "refused");
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(unsig, "files"))
    {
        if (cJSON_IsString(item) && item->valuestring != nullptr)
            p.unsigned_exec.files.push_back(item->valuestring);
    }

    p.op = str(root, "op");
    p.image_type = str(root, "image_type");

    p.damaged = flag(root, "damaged");
    p.format = str(root, "format");
    p.why = str(root, "why");
    p.note = str(root, "note");
    p.can_check = flag(root, "can_check");
    p.can_unpack = flag(root, "can_unpack");
    p.image_bytes = bytes(root, "image_bytes");
    if (p.source.empty())
        p.source = str(root, "image");
    const cJSON *repair = cJSON_GetObjectItemCaseSensitive(root, "repair");
    if (cJSON_IsObject(repair))
    {
        p.repair_state = str(repair, "state");
        p.repair_why = str(repair, "why");
        p.repair_declared = bytes(repair, "declared");
        p.repair_actual = bytes(repair, "actual");
    }
    const cJSON *last = cJSON_GetObjectItemCaseSensitive(root, "last_check");
    if (cJSON_IsObject(last))
    {
        p.checked = true;
        p.check_clean = flag(last, "clean");
        p.check_when = static_cast<std::int64_t>(num(last, "when"));
        p.check_files = bytes(last, "files");
        p.check_bad_files = bytes(last, "bad_files");
        p.check_container = str(last, "container");
        cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(last, "bad"))
        {
            const std::string path = str(item, "path");
            if (!path.empty())
                p.check_bad.push_back(path);
        }
    }

    p.path = str(root, "path");
    p.version = str(root, "version");
    p.keeps = str(root, "keeps");
    p.confirm = str(root, "confirm");
    p.can_delete = flag(root, "can_delete");
    if (tool == Tool::erase)
    {
        // The delete plan says what kind of thing it is ("installed", "smp", "ps4mount") and why it
        // refuses.
        p.why = str(root, "why");
        cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(root, "items"))
        {
            if (cJSON_IsString(item) && item->valuestring != nullptr)
                p.items.push_back(item->valuestring);
        }
    }

    // Copy, convert and the image unpack list drives ("targets"); move and unpack list folders
    // ("destinations").
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(root, "targets"))
    {
        PlanDrive d;
        d.mount = str(item, "mount");
        d.label = str(item, "label");
        if (d.label.empty())
            d.label = d.mount;
        d.fs = str(item, "fs");
        d.free_bytes = bytes(item, "free_bytes");
        d.enough_space = flag(item, "enough_space");
        d.fat32_too_big = flag(item, "fat32_too_big");
        const cJSON *ffpkg = cJSON_GetObjectItemCaseSensitive(item, "fat32_too_big_ffpkg");
        d.fat32_too_big_ffpkg = cJSON_IsBool(ffpkg) ? cJSON_IsTrue(ffpkg) : d.fat32_too_big;
        d.source_here = flag(item, "source_here");
        d.exists = flag(item, "exists");
        d.path_too_long = flag(item, "path_too_long");
        d.path = str(item, "path");
        for (int m = 0; m < kModes; ++m)
        {
            const cJSON *mode = cJSON_GetObjectItemCaseSensitive(item, kModeKeys[m]);
            if (tool == Tool::copy)
            {
                d.copy[static_cast<std::size_t>(m)] = parse_dest(mode, "path");
                continue;
            }
            for (int o = 0; o < kOps; ++o)
                d.convert[static_cast<std::size_t>(m)][static_cast<std::size_t>(o)] =
                    parse_dest(cJSON_GetObjectItemCaseSensitive(mode, kOpKeys[o]), "path");
        }
        if (!d.mount.empty())
            p.drives.push_back(std::move(d));
    }
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(root, "destinations"))
    {
        PlanDrive d;
        d.mount = str(item, "path");
        d.label = d.mount;
        d.drive = str(item, "drive");
        d.fs = str(item, "fs");
        d.free_bytes = bytes(item, "free_bytes");
        d.exists = flag(item, "exists");
        d.here = flag(item, "here");
        d.enough_space = flag(item, "enough_space");
        d.fat32_too_big = flag(item, "fat32_too_big");
        d.target = str(item, "target");
        d.target_exists = flag(item, "target_exists");
        if (!d.mount.empty())
            p.drives.push_back(std::move(d));
    }
    cJSON_Delete(root);
    return p;
}

namespace
{
bool starts_with(const std::string &s, const char *prefix)
{
    return s.rfind(prefix, 0) == 0;
}

// A PS4 game, the console's rules already in the choice (as the web page). Ziel B: every drive
// (Slim, 13.12.2026: a PS4 image from the console's own storage, a PS4 image and a PS4 folder from
// the M.2 expansion all ran). A and C with the image of a PS4 folder: only a USB or M.2 drive
// (gameconvert.c ps4); the console's own storage is in the list for B only.
std::string ps4_blocked(const Plan &p, const PlanChoice &c, const PlanDrive &d, bool convert)
{
    if (c.mode == kModeKraken)
        return "";
    // the PS4 package is no image ShadowMountPlus mounts (gameconvert.c)
    if (convert && c.op != kOpFpkg && (p.ps4 || starts_with(p.id, "CUSA")) &&
        !starts_with(d.mount, "/mnt/usb") && !starts_with(d.mount, "/mnt/ext"))
        return "PS4-Abbild für A/C nur auf USB oder M.2";
    // Copy to A (ShadowMountPlus): a PS4 game it mounts from the console's own storage crashes the
    // console, the same rule as the conversion (gamecopy.c, review 14.12.2026).
    if (!convert && c.mode == kModeHomebrew && (p.ps4 || starts_with(p.id, "CUSA")) &&
        !starts_with(d.mount, "/mnt/usb") && !starts_with(d.mount, "/mnt/ext"))
        return "Ein PS4-Spiel für ShadowMountPlus nur auf USB oder M.2";
    return "";
}
} // namespace

std::string drive_blocked(const Plan &p, const PlanChoice &c, const PlanDrive &d)
{
    switch (p.tool)
    {
    case Tool::copy:
    {
        const std::string room = "Zu wenig Platz: Die Kopie braucht " + format_bytes(p.size_bytes);
        if (d.fat32_too_big)
            return "FAT32 nimmt keine Datei über 4 GB auf";
        if (!d.enough_space)
            return room;
        // The drive-wide figure is the best case over both destinations; what counts is the one
        // chosen (its own unfinished leftover is removed first and gives its room back only to it).
        if (c.mode < 0 || c.mode >= kModes)
            return "";
        const PlanDest &dest = d.copy[static_cast<std::size_t>(c.mode)];
        if (dest.present)
        {
            if (dest.enough_space == 0)
                return room;
            if (dest.path_too_long)
                return "Ein Pfad im Spiel würde dort zu lang";
            if (dest.path == p.source)
                return "Hier liegt das Original";
            if (dest.exists)
                return "Dort gibt es diesen Ordner schon";
        }
        return ps4_blocked(p, c, d, false);
    }
    case Tool::convert:
    {
        const bool ffpkg = c.op == 1;
        // A compressed FPKG gets smaller than the game, and so does an image with packs: the check
        // names a FAT32 drive, it is not turned away here.
        // (not so a PS4 package: Dump Forge lays it out in the game's full size first, a compressed
        // one too)
        const bool squeezed_fpkg =
            (c.op == kOpFpkg && c.level != kLevelRaw && !p.ps4pkg) || packing(p, c);
        const std::uint64_t need = ffpkg && p.ffpkg_bytes > 0 ? p.ffpkg_bytes
                                   : c.op == kOpFpkg && p.fpkg_unpack_bytes > 0
                                       ? p.fpkg_unpack_bytes
                                       : p.raw_bytes;
        const std::string room = "Zu wenig Platz: Nötig sind bis zu " + format_bytes(need);
        if (!squeezed_fpkg && (ffpkg ? d.fat32_too_big_ffpkg : d.fat32_too_big))
            return "FAT32 nimmt keine Datei über 4 GB auf";
        if (!d.enough_space)
            return room;
        if (c.mode < 0 || c.mode >= kModes || c.op < 0 || c.op >= kOps)
            return "";
        const PlanDest &t =
            d.convert[static_cast<std::size_t>(c.mode)][static_cast<std::size_t>(c.op)];
        if (t.present)
        {
            if (t.enough_space == 0)
                return room;
            if (t.exists)
                return "Dort gibt es diese Datei schon";
        }
        return ps4_blocked(p, c, d, true);
    }
    case Tool::move:
    case Tool::unpack:
    {
        const bool unpack = p.tool == Tool::unpack;
        if (!unpack && d.here)
            return "Hier liegt das Spiel schon";
        if (d.fat32_too_big)
            return "FAT32 nimmt keine Datei über 4 GB auf";
        if (!d.enough_space)
            return "Zu wenig Platz: Nötig sind mindestens " + format_bytes(p.size_bytes);
        if (d.target_exists)
            return unpack ? "Dort gibt es den Ordner " + p.id + " schon"
                          : "Dort gibt es schon " + quoted(base_name(p.source));
        return "";
    }
    case Tool::image_unpack:
        if (d.exists)
            return "Dort gibt es den Ordner schon.";
        if (!d.enough_space)
            return "Nicht genug Platz: nötig sind " + format_bytes(p.size_bytes + kUnpackReserve) +
                   ".";
        if (d.fat32_too_big)
            return "FAT32 nimmt keine Dateien über 4 GB.";
        if (d.path_too_long)
            return "Ein Pfad im Abbild wäre dort zu lang.";
        return "";
    default:
        return "";
    }
}

std::string run_blocked(const Plan &p)
{
    if (!p.ok)
        return p.error;
    switch (p.tool)
    {
    case Tool::copy:
        if (p.running)
            return "Das Spiel läuft gerade. Bitte erst beenden: Es schreibt womöglich in seinen "
                   "Ordner.";
        if (p.busy)
            return "Es läuft schon eine Kopie.";
        if (p.other_busy)
            return "Es läuft gerade eine Konvertierung. Kopieren, Konvertieren und Verschieben "
                   "laufen nicht gleichzeitig.";
        return "";
    case Tool::convert:
        // A running game or another job is not said here: the check before the start names it (and
        // a busy job still lets the conversion wait in the queue).
        if (p.ops.empty())
            return "Für dieses Spiel bietet die App kein Format an.";
        return "";
    case Tool::move:
    case Tool::unpack:
        return p.running ? "Das Spiel läuft gerade. Bitte erst beenden." : "";
    case Tool::image_unpack:
        if (p.damaged)
            return "Das Abbild ist beschädigt: ein Ordner darin lässt sich nicht lesen. Zuerst "
                   "„Abbild prüfen“.";
        if (p.busy)
            return "Es läuft schon ein Vorgang an einem Abbild.";
        return "";
    case Tool::image_check:
        if (!p.can_check)
            return !p.why.empty()    ? p.why
                   : !p.note.empty() ? p.note
                                     : "Dieses Abbild lässt sich nicht prüfen.";
        return "";
    case Tool::image_repair:
        if (p.repair_state == "fixable")
            return "";
        if (p.repair_state == "fine")
            return "Nichts zu reparieren: Die Größe der Datei stimmt.";
        if (p.repair_state == "broken")
            return "Nicht reparierbar" +
                   (p.repair_why.empty() ? std::string(".") : ": " + p.repair_why);
        return !p.why.empty() ? p.why : "Repariert wird nur ein komprimiertes Abbild (ffpfsc).";
    case Tool::erase:
        return p.can_delete ? "" : (p.why.empty() ? "Das lässt sich gerade nicht löschen." : p.why);
    case Tool::count:
        break;
    }
    return "";
}

const PlanDest *dest_of(const Plan &p, const PlanChoice &c)
{
    if (!chosen(p, c) || c.mode < 0 || c.mode >= kModes)
        return nullptr;
    const PlanDrive &d = p.drives[static_cast<std::size_t>(c.drive)];
    const PlanDest *dest = nullptr;
    if (p.tool == Tool::copy)
        dest = &d.copy[static_cast<std::size_t>(c.mode)];
    else if (p.tool == Tool::convert && c.op >= 0 && c.op < kOps)
        dest = &d.convert[static_cast<std::size_t>(c.mode)][static_cast<std::size_t>(c.op)];
    return dest != nullptr && dest->present ? dest : nullptr;
}

std::string target_of(const Plan &p, const PlanChoice &c)
{
    switch (p.tool)
    {
    case Tool::copy:
    case Tool::convert:
    {
        const PlanDest *dest = dest_of(p, c);
        return dest != nullptr ? dest->path : "";
    }
    case Tool::move:
    case Tool::unpack:
    case Tool::image_unpack:
    {
        if (!chosen(p, c))
            return "";
        const PlanDrive &d = p.drives[static_cast<std::size_t>(c.drive)];
        if (p.tool == Tool::image_unpack)
            return d.path;
        if (p.tool == Tool::unpack)
            return d.target;
        return d.mount + "/" + base_name(p.source);
    }
    default:
        return "";
    }
}

bool ready(const Plan &p, const PlanChoice &c)
{
    if (!run_blocked(p).empty())
        return false;
    switch (p.tool)
    {
    case Tool::copy:
    case Tool::convert:
    case Tool::move:
    case Tool::unpack:
    case Tool::image_unpack:
        if (!chosen(p, c) ||
            !drive_blocked(p, c, p.drives[static_cast<std::size_t>(c.drive)]).empty())
            return false;
        if (p.tool == Tool::convert &&
            (c.op < 0 || (c.op == 1 && !p.ffpkg_error.empty()) ||
             (c.op == kOpFpkg && !p.fpkg_error.empty() && !whole_game(p, c))))
            return false;
        // a packing way chosen for a game that cannot be packed: nothing starts (the row is shown
        // greyed out, so this only holds against a choice made before the plan changed)
        if (p.tool == Tool::convert && c.pack != kPackNone && pack_op(c.op) && !p.pack_ok)
            return false;
        return !target_of(p, c).empty();
    case Tool::erase:
        return !p.confirm.empty();
    default:
        return true;
    }
}

PlanChoice first_choice(const Plan &p, const Game *game)
{
    PlanChoice c;
    if (p.tool == Tool::convert)
    {
        for (const std::string &op : p.ops)
        {
            if ((op == "ffpkg" && !p.ffpkg_error.empty()) ||
                (op == "fpkg" && !p.fpkg_error.empty()))
                continue;
            for (int o = 0; o < kOps; ++o)
            {
                if (op == kOpKeys[o] && c.op < 0)
                    c.op = o;
            }
        }
        c.ampr = game != nullptr && game->ampr_emu;
    }
    // Copy and convert as the web app: the first drive that is not the source's and has room;
    // convert then any with room. The others start on the first drive that can be chosen at all.
    for (std::size_t i = 0; i < p.drives.size() && c.drive < 0; ++i)
    {
        const PlanDrive &d = p.drives[i];
        if (p.tool == Tool::copy || p.tool == Tool::convert)
        {
            if (!d.source_here && d.enough_space && !d.fat32_too_big)
                c.drive = static_cast<int>(i);
        }
        else if (drive_blocked(p, c, d).empty())
        {
            c.drive = static_cast<int>(i);
        }
    }
    for (std::size_t i = 0; i < p.drives.size() && c.drive < 0 && p.tool == Tool::convert; ++i)
    {
        if (p.drives[i].enough_space && !p.drives[i].fat32_too_big)
            c.drive = static_cast<int>(i);
    }
    return c;
}

bool whole_game(const Plan &p, const PlanChoice &c)
{
    return p.tool == Tool::convert && p.ps4pkg && p.ps4_update && c.whole && c.op == kOpFpkg;
}

bool choose_whole_game(const Plan &p, PlanChoice &c)
{
    if (p.tool != Tool::convert || !p.ps4pkg || !p.ps4_update || !c.whole || c.op >= 0)
        return false;
    for (const std::string &op : p.ops)
    {
        if (op != kOpKeys[kOpFpkg])
            continue;
        c.op = kOpFpkg;
        c.level = 0;
        return true;
    }
    return false;
}

std::string start_body(const Plan &p, const PlanChoice &c)
{
    cJSON *root = cJSON_CreateObject();
    const std::string drive = chosen(p, c) ? p.drives[static_cast<std::size_t>(c.drive)].mount : "";
    const char *mode = c.mode >= 0 && c.mode < kModes ? kModeKeys[c.mode] : "";
    switch (p.tool)
    {
    case Tool::copy:
        cJSON_AddStringToObject(root, "id", p.id.c_str());
        cJSON_AddStringToObject(root, "target", drive.c_str());
        cJSON_AddStringToObject(root, "mode", mode);
        add_orig(root, c);
        break;
    case Tool::convert:
        cJSON_AddStringToObject(root, "id", p.id.c_str());
        cJSON_AddStringToObject(root, "op", op_key(p, c).c_str());
        cJSON_AddStringToObject(root, "target", drive.c_str());
        cJSON_AddStringToObject(root, "mode", mode);
        // The AMPR index is a PS5 thing and only goes into an image built from a folder (Dump Forge
        // writes its own).
        cJSON_AddBoolToObject(root, "ampr_index",
                              p.kind == "folder" && !p.ps4 && c.ampr && c.op != kOpFpkg &&
                                  !packing(p, c));
        cJSON_AddStringToObject(root, "verify", c.quick ? "quick" : "full");
        cJSON_AddStringToObject(root, "name", c.name.c_str());
        add_pack(root, p, c);
        if (!p.ps4pkg)
            add_dlc(root, c);
        if (whole_game(p, c)) // only then: every other body stays as it was
            cJSON_AddBoolToObject(root, "whole_game", 1);
        add_orig(root, c);
        break;
    case Tool::move:
    case Tool::unpack:
        cJSON_AddStringToObject(root, "id", p.id.c_str());
        cJSON_AddStringToObject(root, "op", p.tool == Tool::unpack ? "unpack" : "move");
        cJSON_AddStringToObject(root, "target", drive.c_str());
        // the old switch stays for an app that has no "Original danach" plan; with one, the way of
        // orig_after takes its place (the app still accepts both)
        cJSON_AddBoolToObject(root, "delete_source", p.tool == Tool::unpack && c.delete_source);
        if (p.tool == Tool::unpack)
            add_orig(root, c);
        break;
    case Tool::image_unpack:
    case Tool::image_check:
    case Tool::image_repair:
        cJSON_AddStringToObject(root, "kind",
                                p.tool == Tool::image_unpack  ? "unpack"
                                : p.tool == Tool::image_check ? "check"
                                                              : "repair");
        cJSON_AddStringToObject(root, "id", p.id.c_str());
        cJSON_AddStringToObject(root, "target", p.tool == Tool::image_unpack ? drive.c_str() : "");
        break;
    case Tool::erase:
        cJSON_AddStringToObject(root, "kind", "game");
        cJSON_AddStringToObject(root, "id", p.id.c_str());
        cJSON_AddStringToObject(root, "confirm", p.confirm.c_str());
        break;
    case Tool::count:
        break;
    }
    return json_text(root);
}

std::string unsigned_names(const UnsignedExec &u)
{
    std::string out;
    std::size_t shown = 0;
    for (const std::string &n : u.files)
    {
        if (shown++ == 4)
            break;
        out += (out.empty() ? "" : ", ") + n;
    }
    if (!out.empty() && u.count > 4)
        out += ", …";
    return out;
}

std::vector<std::string> stream_reasons(const Plan &p)
{
    std::vector<std::string> out;
    if (!p.stream.risky)
        return out;
    if (p.stream.big_data)
        out.push_back("Es hat sehr viele Daten (" + format_bytes(p.stream.data_bytes) + ").");
    if (p.stream.container_bytes > 0)
    {
        std::string names;
        for (const std::string &n : p.stream.containers)
            names += (names.empty() ? "" : ", ") + n;
        out.push_back("Es enthält große Streaming-Container (" + names + ", zusammen " +
                      format_bytes(p.stream.container_bytes) + ").");
    }
    if (!p.stream.stream_dir.empty())
        out.push_back("Es hat einen Streaming-Ordner (" + quoted(p.stream.stream_dir) + ", " +
                      format_bytes(p.stream.stream_dir_bytes) + ").");
    return out;
}

ConvertCheck parse_check(const CheckReply &reply)
{
    ConvertCheck c;
    if (!reply.ok)
    {
        c.error = reply.error.empty() ? "Die App hat nicht geantwortet." : reply.error;
        return c;
    }
    cJSON *root = cJSON_Parse(reply.json.c_str());
    if (!cJSON_IsObject(root))
    {
        cJSON_Delete(root);
        c.error = "Die Antwort der App ist nicht lesbar.";
        return c;
    }
    c.ok = true;
    c.can_start = flag(root, "can_start");
    c.can_queue = flag(root, "can_queue");
    c.target = str(root, "target");
    c.stem = str(root, "stem");
    const cJSON *item = nullptr;
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(root, "checks"))
    {
        CheckRow row;
        row.id = str(item, "id");
        row.level = str(item, "level");
        row.text = str(item, "text");
        row.hint = str(item, "hint");
        // Only the three levels this screen knows by name: anything else is read as a note.
        if (row.level != "ok" && row.level != "warn" && row.level != "error")
            row.level = "ok";
        if (!row.text.empty())
            c.rows.push_back(std::move(row));
    }
    cJSON_Delete(root);
    return c;
}

bool pack_op(int op)
{
    return op == 1 || op == 2; // ffpkg, exfat
}

bool pack_known(const Plan &p)
{
    return p.pack_ok || !p.pack_error.empty();
}

bool packing(const Plan &p, const PlanChoice &c)
{
    return c.pack != kPackNone && pack_op(c.op) && p.pack_ok && p.kind == "folder" && !p.ps4;
}

const char *pack_key(int pack)
{
    return pack == kPackLz4 ? "lz4" : pack == kPackZstd ? "zstd" : "";
}

int pack_level_value(const PlanChoice &c)
{
    if (c.pack == kPackZstd)
        return kZstdLevelValues[c.pack_level >= 0 && c.pack_level < kZstdLevels ? c.pack_level : 0];
    return kLz4LevelValues[c.pack_level >= 0 && c.pack_level < kLz4Levels ? c.pack_level : 0];
}

std::string pack_label(const std::string &pack)
{
    return pack == "lz4" ? "LZ4-Packs" : pack == "zstd" ? "zstd-Packs" : std::string();
}

std::string op_key(const PlanChoice &c)
{
    if (c.op < 0 || c.op >= kOps)
        return {};
    if (c.op == kOpFpkg)
        return kLevelOps[c.level >= 0 && c.level < kLevels ? c.level : 0];
    return kOpKeys[c.op];
}

std::string op_key(const Plan &p, const PlanChoice &c)
{
    if (p.ps4pkg && c.op == kOpFpkg)
        return kPs4LevelOps[p.ps4pkg_levels && c.level >= 0 && c.level < kLevels ? c.level : 0];
    return op_key(c);
}

bool is_fpkg_op(const std::string &op)
{
    return op.rfind("fpkg", 0) == 0 || op.rfind("ps4pkg", 0) == 0;
}

bool squeezes(const std::string &op)
{
    return op == "ffpfsc" ||
           (is_fpkg_op(op) && op != kLevelOps[kLevelRaw] && op != kPs4LevelOps[kLevelRaw]);
}

std::string op_label(const std::string &op, const std::string &pack)
{
    // (A job of an older console app that knows no levels says "ps4pkg" for its stored package and
    // reads as "Schnell" here: the queue has no plan to tell it by. App and tile come together.)
    for (int l = 0; l < kLevels; ++l)
    {
        // as the dictionaries have the names ("Schnell", "Ausgewogen" ...): a lower-case form is
        // found in none of them
        if (op == kLevelOps[l])
            return std::string("FPKG · ") + kLevelNames[l];
        if (op == kPs4LevelOps[l])
            return std::string("PS4-PKG · ") + kLevelNames[l];
    }
    const std::string packs = pack_label(pack);
    return packs.empty() ? op : op + " · " + packs;
}

std::string check_body(const Plan &p, const PlanChoice &c)
{
    if (!chosen(p, c) || c.op < 0 || c.op >= kOps || c.mode < 0 || c.mode >= kModes)
        return {};
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "id", p.id.c_str());
    cJSON_AddStringToObject(root, "op", op_key(p, c).c_str());
    cJSON_AddStringToObject(root, "target",
                            p.drives[static_cast<std::size_t>(c.drive)].mount.c_str());
    cJSON_AddStringToObject(root, "mode", kModeKeys[c.mode]);
    cJSON_AddStringToObject(root, "name", c.name.c_str());
    add_pack(root, p, c);
    if (!p.ps4pkg)
        add_dlc(root, c);
    if (whole_game(p, c))
        cJSON_AddBoolToObject(root, "whole_game", 1);
    return json_text(root);
}

std::string queue_add_body(const Plan &p, const PlanChoice &c)
{
    cJSON *root = cJSON_Parse(start_body(p, c).c_str());
    if (!cJSON_IsObject(root))
    {
        cJSON_Delete(root);
        root = cJSON_CreateObject();
    }
    cJSON_AddStringToObject(root, "action", "add");
    return json_text(root);
}

std::string queue_action_body(const std::string &action, int qid)
{
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "action", action.c_str());
    if (qid != 0)
        cJSON_AddNumberToObject(root, "qid", qid);
    return json_text(root);
}

ConvertQueue parse_queue(const std::string &json)
{
    ConvertQueue q;
    cJSON *root = cJSON_Parse(json.c_str());
    if (!cJSON_IsObject(root))
    {
        cJSON_Delete(root);
        return q;
    }
    q.ok = true;
    q.running = flag(root, "running");
    q.running_id = static_cast<int>(num(root, "running_id"));
    const cJSON *item = nullptr;
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(root, "items"))
    {
        QueueItem it;
        it.qid = static_cast<int>(num(item, "qid"));
        it.id = str(item, "id");
        it.name = str(item, "name");
        it.op = str(item, "op");
        it.mode = str(item, "mode");
        it.mount = str(item, "mount");
        it.target = str(item, "target");
        it.state = str(item, "state");
        it.message = str(item, "message");
        it.pack = str(item, "pack");
        it.pack_level = static_cast<int>(num(item, "pack_level"));
        it.dlc = static_cast<int>(num(item, "dlc"));
        it.output_bytes = bytes(item, "output_bytes");
        it.elapsed_s = num(item, "elapsed_s");
        it.hints = hint_list(item);
        if (it.qid == 0 || it.name.empty())
            continue;
        if (it.state == "waiting" || it.state == "running")
            ++q.open;
        else if (it.state == "done")
            ++q.done;
        else
            ++q.failed;
        q.items.push_back(std::move(it));
    }
    cJSON_Delete(root);
    return q;
}

std::string hints_count_text(std::size_t n)
{
    return n == 0   ? std::string()
           : n == 1 ? std::string("1 Hinweis von Dump Forge")
                    : std::to_string(n) + " Hinweise von Dump Forge";
}

std::string hints_body(const std::vector<std::string> &said)
{
    const bool many = said.size() > 3;
    std::string out;
    for (std::size_t i = 0; i < said.size(); ++i)
    {
        if (i > 0)
            out += many ? "\n" : "\n\n";
        out += many ? std::to_string(i + 1) + ". " + said[i] : said[i];
    }
    return out;
}

std::vector<std::string> hint_list(const cJSON *owner)
{
    std::vector<std::string> out;
    const cJSON *said = nullptr;
    cJSON_ArrayForEach(said, cJSON_GetObjectItemCaseSensitive(owner, "hints"))
    {
        if (cJSON_IsString(said) && said->valuestring != nullptr && said->valuestring[0] != 0)
            out.emplace_back(said->valuestring);
    }
    return out;
}

std::string duration_text(double ms)
{
    const long total = ms > 0.0 ? static_cast<long>(ms / 1000.0 + 0.5) : 0;
    const long h = total / 3600;
    const long m = (total % 3600) / 60;
    const long s = total % 60;
    char buf[32];
    if (h > 0)
        std::snprintf(buf, sizeof(buf), "%ld:%02ld:%02ld", h, m, s);
    else
        std::snprintf(buf, sizeof(buf), "%ld:%02ld", m, s);
    return buf;
}

std::vector<StageText> stage_texts(const Job &job)
{
    std::vector<StageText> out;
    const int pct = job.total > 0.0
                        ? static_cast<int>(std::clamp(job.done * 100.0 / job.total, 0.0, 100.0))
                        : 0;
    for (const JobStage &s : job.stages)
    {
        StageText t;
        t.state = s.state;
        if (s.id == "scan")
            t.label = "Vermessen";
        else if (s.id == "write")
            t.label = !job.pack.empty()  ? "Packen"
                      : squeezes(job.op) ? "Komprimieren"
                                         : "Schreiben";
        else if (s.id == "verify")
            t.label = "Prüfen";
        else if (s.id == "rename")
            t.label = "Umbenennen";
        else if (s.id == "dlc")
            t.label = "DLC-Pakete";
        else
            t.label = s.id;
        if (s.id == "dlc")
        {
            // the packages counted, not the time: "2 von 3" while it runs, "3 gebaut", "1 von 3
            // gebaut"
            const std::string of = " von " + std::to_string(job.dlc_total);
            t.detail = s.state == "now"
                           ? std::to_string(std::min(job.dlc_done + 1, job.dlc_total)) + of
                       : s.state == "done"    ? std::to_string(job.dlc_built) + " gebaut"
                       : s.state == "stopped" ? std::to_string(job.dlc_built) + of + " gebaut"
                                              : "noch offen";
            out.push_back(std::move(t));
            continue;
        }
        if (s.state == "done")
            t.detail = duration_text(s.ms);
        else if (s.state == "now")
        {
            t.detail = duration_text(s.ms);
            if (s.id == "write" || s.id == "verify")
                t.detail += " · " + std::to_string(pct) + " %";
        }
        else if (s.state == "stopped")
            t.detail = duration_text(s.ms) + " · hier beendet";
        else
            t.detail = "noch offen";
        out.push_back(std::move(t));
    }
    return out;
}

std::string queue_summary(const ConvertQueue &q)
{
    std::string text = std::to_string(q.open) + " offen";
    if (q.done > 0)
        text += " · " + std::to_string(q.done) + " fertig";
    if (q.failed > 0)
        text += " · " + std::to_string(q.failed) + " mit Fehler";
    return text;
}

int queue_detail_lines(float width, float room, std::size_t wrapped)
{
    if (width <= room)
        return 0;
    return static_cast<int>(
        std::clamp<std::size_t>(wrapped, 1, static_cast<std::size_t>(kQueueDetailMax)));
}

// ---- "Original danach" (18.11.2026) ----

OrigPlan parse_orig_plan(const OrigReply &reply)
{
    OrigPlan p;
    if (!reply.ok)
    {
        p.error = reply.error.empty() ? "Die App hat nicht geantwortet." : reply.error;
        return p;
    }
    cJSON *root = cJSON_Parse(reply.json.c_str());
    if (!cJSON_IsObject(root))
    {
        cJSON_Delete(root);
        p.error = "Die Antwort der App ist nicht lesbar.";
        return p;
    }
    if (cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(root, "ok")))
    {
        p.error = str(root, "message");
        if (p.error.empty())
            p.error = "Die App kennt dieses Spiel nicht.";
        cJSON_Delete(root);
        return p;
    }
    p.ok = true;
    p.id = str(root, "id");
    p.name = str(root, "name");
    const cJSON *source = cJSON_GetObjectItemCaseSensitive(root, "source");
    p.path = str(source, "path");
    p.kind = str(source, "kind");
    p.mount = str(source, "mount");
    p.label = str(source, "label");
    p.size_bytes = bytes(source, "size_bytes");
    p.can_delete = flag(root, "can_delete");
    p.delete_why = str(root, "delete_why");
    p.can_move = flag(root, "can_move");
    p.move_why = str(root, "move_why");
    p.default_folder = str(root, "default_folder");
    p.kraken_running = flag(root, "kraken_running");
    const cJSON *item = nullptr;
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(root, "drives"))
    {
        OrigDrive d;
        d.mount = str(item, "mount");
        d.label = str(item, "label");
        if (d.label.empty())
            d.label = d.mount;
        d.kind = str(item, "kind");
        d.free_bytes = bytes(item, "free_bytes");
        d.default_dest = str(item, "default_dest");
        if (d.default_dest.empty() && !p.default_folder.empty())
            d.default_dest = trimmed_folder(d.mount) + "/" + trimmed_folder(p.default_folder);
        if (!d.mount.empty())
            p.drives.push_back(std::move(d));
    }
    cJSON_Delete(root);
    return p;
}

OrigCheck parse_orig_check(const OrigReply &reply)
{
    OrigCheck c;
    if (!reply.ok)
    {
        c.error = reply.error.empty() ? "Die App hat nicht geantwortet." : reply.error;
        return c;
    }
    cJSON *root = cJSON_Parse(reply.json.c_str());
    if (!cJSON_IsObject(root))
    {
        cJSON_Delete(root);
        c.error = "Die Antwort der App ist nicht lesbar.";
        return c;
    }
    if (cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(root, "ok")))
    {
        c.error = str(root, "message");
        if (c.error.empty())
            c.error = "Die App hat den Ordner nicht geprüft.";
        cJSON_Delete(root);
        return c;
    }
    c.ok = true;
    c.level = str(root, "level");
    // Only the two levels this screen knows by name; anything else holds the start back.
    if (c.level != "ok" && c.level != "error")
        c.level = "error";
    c.can_move = flag(root, "can_move");
    c.text = str(root, "text");
    c.dest = str(root, "dest");
    c.target = str(root, "target");
    c.free_bytes = bytes(root, "free_bytes");
    c.need_bytes = bytes(root, "need_bytes");
    c.smp_searches = flag(root, "smp_searches");
    cJSON_Delete(root);
    return c;
}

OrigStatus parse_orig_status(const std::string &json)
{
    OrigStatus s;
    cJSON *root = cJSON_Parse(json.c_str());
    if (!cJSON_IsObject(root))
    {
        cJSON_Delete(root);
        return s;
    }
    s.ok = true;
    s.active = flag(root, "active");
    const cJSON *item = nullptr;
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(root, "items"))
    {
        if (s.items.size() >= 8) // the app sends at most eight
            break;
        OrigItem it;
        it.id = str(item, "id");
        it.name = str(item, "name");
        it.kind = str(item, "kind");
        it.mode = str(item, "mode");
        it.state = str(item, "state");
        it.message = str(item, "message");
        it.target = str(item, "target");
        it.updated_ms = static_cast<std::int64_t>(num(item, "updated_ms"));
        it.armed_ms = static_cast<std::int64_t>(num(item, "armed_ms"));
        if (it.kind.empty() || (it.id.empty() && it.name.empty()))
            continue;
        s.items.push_back(std::move(it));
    }
    cJSON_Delete(root);
    return s;
}

std::string orig_way_blocked(const OrigPlan &plan, int way)
{
    if (way == kOrigDelete && !plan.can_delete)
        return plan.delete_why.empty() ? "Das Original lässt sich nicht löschen." : plan.delete_why;
    if (way == kOrigMove)
    {
        if (!plan.can_move)
            return plan.move_why.empty() ? "Das Original lässt sich nicht verschieben."
                                         : plan.move_why;
        if (plan.drives.empty())
            return "Es gibt keinen Datenträger, auf den sich das Original verschieben ließe.";
    }
    return "";
}

int orig_next_way(const OrigPlan &plan, int wanted, bool forward)
{
    int way = std::clamp(wanted, 0, kOrigWays - 1);
    for (int i = 0; i < kOrigWays; ++i)
    {
        if (orig_way_blocked(plan, way).empty())
            return way;
        way = (way + (forward ? 1 : kOrigWays - 1)) % kOrigWays;
    }
    return kOrigKeep;
}

OrigChoice first_orig_choice(const OrigPlan &plan)
{
    OrigChoice c;
    // The first drive other than the original's own that has room for it: a move to the same drive
    // would only be a rename, and the app's own check names it.
    for (std::size_t i = 0; i < plan.drives.size() && c.drive < 0; ++i)
    {
        const OrigDrive &d = plan.drives[i];
        if (d.mount != plan.mount && d.free_bytes >= plan.size_bytes)
            c.drive = static_cast<int>(i);
    }
    for (std::size_t i = 0; i < plan.drives.size() && c.drive < 0; ++i)
    {
        if (plan.drives[i].mount != plan.mount)
            c.drive = static_cast<int>(i);
    }
    if (c.drive < 0 && !plan.drives.empty())
        c.drive = 0;
    return c;
}

std::string orig_dest_of(const OrigPlan &plan, const OrigChoice &choice)
{
    if (choice.drive < 0 || choice.drive >= static_cast<int>(plan.drives.size()))
        return {};
    const OrigDrive &d = plan.drives[static_cast<std::size_t>(choice.drive)];
    const std::string folder = trimmed_folder(choice.folder);
    if (folder.empty())
        return d.default_dest;
    if (folder[0] == '/')
        return folder;
    return trimmed_folder(d.mount) + "/" + folder;
}

std::string orig_folder_text(const OrigPlan &plan, const OrigChoice &choice)
{
    const std::string dest = orig_dest_of(plan, choice);
    if (dest.empty())
        return {};
    const OrigDrive &d = plan.drives[static_cast<std::size_t>(choice.drive)];
    const std::string base = trimmed_folder(d.mount) + "/";
    if (dest.size() > base.size() && dest.compare(0, base.size(), base) == 0)
        return dest.substr(base.size());
    return dest;
}

bool result_in_search_folder(Tool tool, const PlanChoice &choice)
{
    switch (tool)
    {
    case Tool::copy:
        return choice.mode == 0;
    case Tool::convert:
        return choice.mode == 0 && choice.op != kOpFpkg;
    case Tool::unpack:
        return true;
    default:
        return false;
    }
}

bool kraken_handover(const Plan &plan, const PlanChoice &choice)
{
    return plan.tool == Tool::convert && plan.ps4pkg && choice.op == kOpFpkg &&
           choice.mode == kModeKraken;
}

bool handover_moves(const Plan &plan, const PlanChoice &choice, const OrigPlan &orig)
{
    return kraken_handover(plan, choice) && orig.kraken_running &&
           orig_way_blocked(orig, kOrigMove).empty();
}

std::string orig_keep_note(Tool tool, const PlanChoice &choice)
{
    if (choice.orig != kOrigKeep || !result_in_search_folder(tool, choice))
        return {};
    return "Ergebnis und Original liegen beide in einem Ordner, den ShadowMountPlus durchsucht: "
           "Er meldet dasselbe Spiel zweimal.";
}

std::string orig_keep_kraken_note(Tool tool, const PlanChoice &choice, const OrigPlan &plan)
{
    if (!plan.kraken_running || orig_keep_note(tool, choice).empty())
        return {};
    return "Kraken Mount läuft: Es kann das Ergebnis statt des Originals als Quelle des Spiels "
           "nehmen, denn beide haben dieselbe Titel-ID.";
}

std::string orig_blocked(const OrigPlan &plan, const PlanChoice &choice, const OrigCheck &check)
{
    if (!plan.ok || choice.orig == kOrigKeep)
        return {};
    if (choice.orig == kOrigDelete)
        return orig_way_blocked(plan, kOrigDelete);
    const std::string why = orig_way_blocked(plan, kOrigMove);
    if (!why.empty())
        return why;
    if (choice.orig_dest.empty())
        return "Wähle Datenträger und Ordner für das Original.";
    if (!check.ok)
        return check.error.empty() ? "Der Ordner für das Original ist noch nicht geprüft."
                                   : check.error;
    if (check.level != "ok" || !check.can_move)
        return check.text.empty() ? "Dorthin lässt sich das Original nicht verschieben."
                                  : check.text;
    return {};
}

std::string orig_delete_warning(const OrigPlan &plan)
{
    return "Gelöscht wird " + quoted(plan.name) +
           (plan.size_bytes > 0 ? " (" + format_bytes(plan.size_bytes) + ")" : std::string()) +
           (plan.path.empty() ? std::string() : " aus " + plan.path) + ". Spielstände bleiben.";
}

std::vector<std::string> orig_delete_notes(const OrigPlan &plan)
{
    std::vector<std::string> notes;
    if (!plan.path.empty())
        notes.push_back(plan.path);
    notes.push_back("Spielstände bleiben erhalten.");
    return notes;
}

const OrigItem *orig_status_for(const OrigStatus &status, const std::string &kind,
                                const std::string &id, const std::string &name,
                                std::int64_t started_ms)
{
    for (const OrigItem &item : status.items)
    {
        if (item.kind != kind)
            continue;
        if (!id.empty() ? item.id == id : (!name.empty() && item.name == name))
        {
            // the choice is noted right before its job begins (a queue entry: when it starts); a
            // minute either way is room enough, and an older job's entry lies far before
            if (started_ms > 0 && item.armed_ms > 0 &&
                (item.armed_ms + 60000 < started_ms || item.armed_ms > started_ms + 60000))
                return nullptr;
            return &item;
        }
    }
    return nullptr;
}

std::string orig_card_text(const OrigItem &item, bool job_active)
{
    if (item.message.empty() || (job_active && item.state == "waiting"))
        return {};
    // The card has one line and names the game in its title row already: what is being done or
    // done with the original in a few words, with the place (the app's sentence repeated the name
    // and lost the place at the end: "… liegt jetzt in /mnt/ext0/PS5-Sich…", review of 28.11.2026).
    // Waiting, refused or failed keeps the app's words: there the reason is the point.
    const bool move = item.mode == "move";
    const std::string arrow = " \xE2\x86\x92 ";
    // the folder it goes to: the app's target is the full path, ending in the original's own name
    std::string where = item.target;
    const std::size_t slash = where.rfind('/');
    if (slash != std::string::npos && slash > 0)
        where.resize(slash);
    if (item.state == "done")
    {
        if (!move)
            return "Original gelöscht";
        if (!where.empty())
            return "Original verschoben" + arrow + where;
    }
    if (item.state == "running")
    {
        if (!move)
            return "Original wird gelöscht \xE2\x80\xA6";
        return where.empty() ? "Original wird verschoben \xE2\x80\xA6"
                             : "Original wird verschoben" + arrow + where;
    }
    return item.message;
}

} // namespace hui::ps5cc
