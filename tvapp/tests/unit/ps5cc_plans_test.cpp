// ps5cc - Tests for the game tools' plans: parsing the console app's answers, the rules, the start
// bodies.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/save_file.hpp"
#include "gfx/font.hpp"
#include "ps5cc/plans.hpp"
#include "third_party/cjson/cJSON.h"

#include <gtest/gtest.h>

namespace
{

using hui::ps5cc::CheckReply;
using hui::ps5cc::Game;
using hui::ps5cc::Plan;
using hui::ps5cc::PlanChoice;
using hui::ps5cc::PlanReply;
using hui::ps5cc::Tool;

PlanReply reply(Tool tool, const char *json)
{
    PlanReply r;
    r.tool = tool;
    r.id = "PPSA01325";
    r.ok = true;
    r.json = json;
    return r;
}

// gamecopy.c's answer, shortened: the internal SSD too small, the source's own USB disk, a free M.2
// and a FAT32 stick.
constexpr const char *kCopy = R"({"ok":true,"title_id":"PPSA01325","name":"ASTRO BOT",
  "source":"/mnt/usb0/homebrew/PPSA01325","kind":"folder","size_bytes":31200000000,"files":2312,
  "largest_bytes":6000000000,"skipped":2,"running":false,"busy":false,"other_busy":false,"targets":[
  {"mount":"/data","label":"Interne SSD","fs":"ufs","free_bytes":24000000000,"source_here":false,
   "fat32_too_big":false,"enough_space":false,
   "homebrew":{"path":"/data/homebrew/PPSA01325","exists":false,"enough_space":false},
   "backup":{"path":"/data/PS5-Sicherung/Spiele/PPSA01325","exists":false,"enough_space":false}},
  {"mount":"/mnt/usb0","label":"USB-Laufwerk 1","fs":"exfatfs","free_bytes":1210000000000,"source_here":true,
   "fat32_too_big":false,"enough_space":true,
   "homebrew":{"path":"/mnt/usb0/homebrew/PPSA01325","exists":true,"enough_space":true},
   "backup":{"path":"/mnt/usb0/PS5-Sicherung/Spiele/PPSA01325","exists":false,"enough_space":true}},
  {"mount":"/mnt/ext0","label":"M.2-Laufwerk","fs":"exfatfs","free_bytes":640000000000,"source_here":false,
   "fat32_too_big":false,"enough_space":true,
   "homebrew":{"path":"/mnt/ext0/homebrew/PPSA01325","exists":false,"enough_space":true},
   "backup":{"path":"/mnt/ext0/PS5-Sicherung/Spiele/PPSA01325","exists":false,"unfinished":true,
             "unfinished_bytes":2100000000,"enough_space":true}},
  {"mount":"/mnt/usb1","label":"USB-Stick","fs":"msdosfs","free_bytes":59000000000,"source_here":false,
   "fat32_too_big":true,"enough_space":true}]})";

TEST(Ps5ccPlans, FileSystemNamesAreShownAsThePageShowsThem)
{
    EXPECT_EQ(hui::ps5cc::fs_label("exfatfs"), "exFAT");
    EXPECT_EQ(hui::ps5cc::fs_label("msdosfs"), "FAT32");
    // a USB drive the app may not ask yet whether it is FAT32 (shortly after an eject)
    EXPECT_EQ(hui::ps5cc::fs_label("exfatfs?"), "exFAT/FAT32?");
    EXPECT_EQ(hui::ps5cc::fs_label("nullfs"), "UFS");
    EXPECT_EQ(hui::ps5cc::fs_label("zfs"), "zfs");
}

TEST(Ps5ccPlans, CopyPlanIsParsed)
{
    const Plan p = hui::ps5cc::parse_plan(Tool::copy, reply(Tool::copy, kCopy));
    ASSERT_TRUE(p.ok);
    EXPECT_EQ(p.id, "PPSA01325");
    EXPECT_EQ(p.name, "ASTRO BOT");
    EXPECT_EQ(p.files, 2312u);
    EXPECT_EQ(p.skipped, 2u);
    ASSERT_EQ(p.drives.size(), 4u);
    EXPECT_EQ(p.drives[2].label, "M.2-Laufwerk");
    EXPECT_TRUE(p.drives[2].copy[1].unfinished);
    EXPECT_EQ(p.drives[2].copy[1].unfinished_bytes, 2100000000u);
    EXPECT_EQ(p.drives[1].copy[0].path, "/mnt/usb0/homebrew/PPSA01325");
    EXPECT_FALSE(p.drives[3].copy[0].present);
}

TEST(Ps5ccPlans, CopyRefusesAsTheWebApp)
{
    const Plan p = hui::ps5cc::parse_plan(Tool::copy, reply(Tool::copy, kCopy));
    PlanChoice c;
    EXPECT_EQ(hui::ps5cc::drive_blocked(p, c, p.drives[3]),
              "FAT32 nimmt keine Datei über 4 GB auf");
    EXPECT_EQ(hui::ps5cc::drive_blocked(p, c, p.drives[0]),
              "Zu wenig Platz: Die Kopie braucht 29,1 GB"); // binary units since 21.11.2026
    // The drive is fine as such; only "playable" would land on the original.
    EXPECT_EQ(hui::ps5cc::drive_blocked(p, c, p.drives[1]), "");
    c.mode = 0;
    EXPECT_EQ(hui::ps5cc::drive_blocked(p, c, p.drives[1]), "Hier liegt das Original");
    c.mode = 1;
    EXPECT_EQ(hui::ps5cc::drive_blocked(p, c, p.drives[1]), "");
}

TEST(Ps5ccPlans, CopyStartsOnlyWithModeAndDrive)
{
    const Plan p = hui::ps5cc::parse_plan(Tool::copy, reply(Tool::copy, kCopy));
    PlanChoice c = hui::ps5cc::first_choice(p, nullptr);
    EXPECT_EQ(c.drive, 2); // the first drive that is not the source's and has room
    EXPECT_EQ(c.mode, -1); // as on the web page, "playable or backup" is the person's choice
    EXPECT_FALSE(hui::ps5cc::ready(p, c));
    c.mode = 1;
    EXPECT_TRUE(hui::ps5cc::ready(p, c));
    EXPECT_EQ(hui::ps5cc::target_of(p, c), "/mnt/ext0/PS5-Sicherung/Spiele/PPSA01325");
    EXPECT_EQ(hui::ps5cc::start_body(p, c),
              R"({"id":"PPSA01325","target":"/mnt/ext0","mode":"backup"})");
}

TEST(Ps5ccPlans, CopyRunRefusals)
{
    PlanReply r = reply(Tool::copy, R"({"title_id":"X","running":true,"busy":true})");
    EXPECT_EQ(
        hui::ps5cc::run_blocked(hui::ps5cc::parse_plan(Tool::copy, r)),
        "Das Spiel läuft gerade. Bitte erst beenden: Es schreibt womöglich in seinen Ordner.");
    r.json = R"({"title_id":"X","other_busy":true})";
    EXPECT_EQ(hui::ps5cc::run_blocked(hui::ps5cc::parse_plan(Tool::copy, r)),
              "Es läuft gerade eine Konvertierung. Kopieren, Konvertieren und Verschieben laufen "
              "nicht gleichzeitig.");
}

constexpr const char *kConvert = R"({"ok":true,"title_id":"CUSA05041","name":"Two Point Hospital",
  "source":"/mnt/usb0/homebrew/CUSA05041","kind":"folder","ps4":true,"stem":"CUSA05041","raw_bytes":12800000000,
  "stream_risk":{"risky":true,"data_bytes":52000000000,"big_data":true,"container_bytes":9000000000,
                 "containers":["a.pak","b.pak"],"stream_dir":"streaming","stream_dir_bytes":3000000000},
  "ffpkg_bytes":13100000000,"ffpkg_error":"Ein Ordner hat zu viele Einträge.","files":800,
  "ops":["ffpfsc","zip","ffpkg","exfat"],"running":false,"busy":false,"other_busy":false,"targets":[
  {"mount":"/mnt/usb1","label":"USB-Stick","fs":"msdosfs","free_bytes":59000000000,"source_here":false,
   "fat32_too_big":true,"fat32_too_big_ffpkg":true,"enough_space":true},
  {"mount":"/mnt/ext0","label":"M.2-Laufwerk","fs":"exfatfs","free_bytes":640000000000,"source_here":false,
   "fat32_too_big":false,"fat32_too_big_ffpkg":false,"enough_space":true,
   "homebrew":{"dir":"/mnt/ext0/homebrew","ffpfsc":{"path":"/mnt/ext0/homebrew/CUSA05041.ffpfsc","exists":true},
               "ffpkg":{"path":"/mnt/ext0/homebrew/CUSA05041.ffpkg","exists":false},
               "exfat":{"path":"/mnt/ext0/homebrew/CUSA05041.exfat","exists":false,"enough_space":true}},
   "backup":{"dir":"/mnt/ext0/PS5-Sicherung/Spiele",
             "ffpfsc":{"path":"/mnt/ext0/PS5-Sicherung/Spiele/CUSA05041.ffpfsc","exists":false,"enough_space":true}}}]})";

TEST(Ps5ccPlans, ConvertKeepsOnlyKnownFormatsAndSkipsABrokenFfpkg)
{
    const Plan p = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, kConvert));
    ASSERT_TRUE(p.ok);
    EXPECT_TRUE(p.ps4);
    ASSERT_EQ(p.ops.size(), 3u);
    EXPECT_EQ(p.ops[1], "ffpkg");
    Game g;
    g.ampr_emu = true;
    const PlanChoice c = hui::ps5cc::first_choice(p, &g);
    EXPECT_EQ(c.op, 0);    // ffpfsc
    EXPECT_EQ(c.drive, 1); // the FAT32 stick is skipped
    EXPECT_TRUE(c.ampr);
}

TEST(Ps5ccPlans, ConvertRulesFollowTheFormat)
{
    const Plan p = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, kConvert));
    PlanChoice c;
    c.mode = 0;
    c.op = 0;
    c.drive = 1;
    EXPECT_EQ(hui::ps5cc::drive_blocked(p, c, p.drives[1]), "Dort gibt es diese Datei schon");
    c.op = 2;
    EXPECT_EQ(hui::ps5cc::drive_blocked(p, c, p.drives[1]), "");
    EXPECT_EQ(hui::ps5cc::target_of(p, c), "/mnt/ext0/homebrew/CUSA05041.exfat");
    EXPECT_TRUE(hui::ps5cc::ready(p, c));
    c.op = 1; // ffpkg is known to fail for this folder
    EXPECT_FALSE(hui::ps5cc::ready(p, c));
}

TEST(Ps5ccPlans, ConvertBodyHasNoAmprIndexForAPs4Title)
{
    const Plan p = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, kConvert));
    PlanChoice c;
    c.mode = 0;
    c.op = 2;
    c.drive = 1;
    c.ampr = true;
    EXPECT_EQ(
        hui::ps5cc::start_body(p, c),
        R"({"id":"CUSA05041","op":"exfat","target":"/mnt/ext0","mode":"homebrew","ampr_index":false,"verify":"full","name":""})");
}

// A PS4 folder (13.12.2026, tests on the Slim): Ziel B on every drive, the M.2 expansion too; A and
// C only on a USB or M.2 drive.
constexpr const char *kConvertPs4Drives = R"({"ok":true,"title_id":"CUSA05041","name":"Two Point",
  "source":"/mnt/usb0/homebrew/CUSA05041","kind":"folder","ps4":true,"stem":"CUSA05041","raw_bytes":1000,
  "ops":["exfat"],"running":false,"busy":false,"other_busy":false,"targets":[
  {"mount":"/user","label":"Speicher der Konsole","fs":"ufs","free_bytes":90000000000,"enough_space":true},
  {"mount":"/mnt/usb1","label":"USB-Laufwerk","fs":"exfatfs","free_bytes":90000000000,"enough_space":true},
  {"mount":"/mnt/ext0","label":"M.2-Laufwerk","fs":"exfatfs","free_bytes":90000000000,"enough_space":true}]})";

TEST(Ps5ccPlans, Ps4DrivesFollowTheKind)
{
    const Plan p = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, kConvertPs4Drives));
    ASSERT_EQ(p.drives.size(), 3u);
    PlanChoice c;
    c.op = 2;
    c.mode = hui::ps5cc::kModeKraken;
    EXPECT_EQ(hui::ps5cc::drive_blocked(p, c, p.drives[0]), "");
    EXPECT_EQ(hui::ps5cc::drive_blocked(p, c, p.drives[1]), "");
    EXPECT_EQ(hui::ps5cc::drive_blocked(p, c, p.drives[2]), "");
    for (const int mode : {hui::ps5cc::kModeHomebrew, hui::ps5cc::kModeBackup})
    {
        c.mode = mode;
        EXPECT_EQ(hui::ps5cc::drive_blocked(p, c, p.drives[0]),
                  "PS4-Abbild für A/C nur auf USB oder M.2");
        EXPECT_EQ(hui::ps5cc::drive_blocked(p, c, p.drives[1]), "");
        EXPECT_EQ(hui::ps5cc::drive_blocked(p, c, p.drives[2]), "");
    }
}

// A PS4 game copied for ShadowMountPlus (A): never onto the console's own storage, as the
// conversion; B and C may (review 14.12.2026).
constexpr const char *kCopyPs4 = R"({"ok":true,"title_id":"CUSA05041","name":"Two Point",
  "source":"/mnt/usb0/homebrew/CUSA05041","kind":"folder","size_bytes":1000,"files":3,
  "largest_bytes":500,"skipped":0,"running":false,"busy":false,"other_busy":false,"targets":[
  {"mount":"/data","label":"Interne SSD","fs":"ufs","free_bytes":90000000000,"source_here":false,
   "fat32_too_big":false,"enough_space":true,
   "homebrew":{"path":"/data/homebrew/CUSA05041","exists":false,"enough_space":true},
   "backup":{"path":"/data/PS5-Sicherung/Spiele/CUSA05041","exists":false,"enough_space":true}},
  {"mount":"/mnt/ext0","label":"M.2-Laufwerk","fs":"exfatfs","free_bytes":90000000000,"source_here":false,
   "fat32_too_big":false,"enough_space":true,
   "homebrew":{"path":"/mnt/ext0/homebrew/CUSA05041","exists":false,"enough_space":true},
   "backup":{"path":"/mnt/ext0/PS5-Sicherung/Spiele/CUSA05041","exists":false,"enough_space":true}}]})";

TEST(Ps5ccPlans, CopyOfAPs4GameForShadowMountPlusNeedsAPluggedInDrive)
{
    const Plan p = hui::ps5cc::parse_plan(Tool::copy, reply(Tool::copy, kCopyPs4));
    ASSERT_EQ(p.drives.size(), 2u);
    PlanChoice c;
    c.mode = hui::ps5cc::kModeHomebrew;
    EXPECT_EQ(hui::ps5cc::drive_blocked(p, c, p.drives[0]),
              "Ein PS4-Spiel für ShadowMountPlus nur auf USB oder M.2");
    EXPECT_EQ(hui::ps5cc::drive_blocked(p, c, p.drives[1]), "");
    c.mode = hui::ps5cc::kModeBackup;
    EXPECT_EQ(hui::ps5cc::drive_blocked(p, c, p.drives[0]), "");
    c.mode = hui::ps5cc::kModeKraken;
    EXPECT_EQ(hui::ps5cc::drive_blocked(p, c, p.drives[0]), "");
}

TEST(Ps5ccPlans, ConvertBodyAsksForTheQuickCheck)
{
    const Plan p = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, kConvert));
    PlanChoice c;
    c.mode = 0;
    c.op = 2;
    c.drive = 1;
    c.quick = true;
    EXPECT_EQ(
        hui::ps5cc::start_body(p, c),
        R"({"id":"CUSA05041","op":"exfat","target":"/mnt/ext0","mode":"homebrew","ampr_index":false,"verify":"quick","name":""})");
}

TEST(Ps5ccPlans, ConvertBodyCarriesTheNameTemplate)
{
    const Plan p = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, kConvert));
    PlanChoice c;
    c.mode = 0;
    c.op = 2;
    c.drive = 1;
    c.name = hui::ps5cc::kNameTemplate;
    EXPECT_EQ(
        hui::ps5cc::start_body(p, c),
        R"({"id":"CUSA05041","op":"exfat","target":"/mnt/ext0","mode":"homebrew","ampr_index":false,"verify":"full","name":"{titel} [{id}] v{version}"})");
    // the check asks with the same choice
    EXPECT_EQ(
        hui::ps5cc::check_body(p, c),
        R"({"id":"CUSA05041","op":"exfat","target":"/mnt/ext0","mode":"homebrew","name":"{titel} [{id}] v{version}"})");
    // and the queue takes the start's body plus its action
    const std::string add = hui::ps5cc::queue_add_body(p, c);
    EXPECT_NE(add.find(R"("action":"add")"), std::string::npos);
    EXPECT_NE(add.find(R"("op":"exfat")"), std::string::npos);
    EXPECT_NE(add.find(R"("name":"{titel} [{id}] v{version}")"), std::string::npos);
}

TEST(Ps5ccPlans, NoCheckUntilFormatKindAndDriveAreChosen)
{
    const Plan p = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, kConvert));
    PlanChoice c;
    EXPECT_EQ(hui::ps5cc::check_body(p, c), "");
    c.op = 2;
    c.drive = 1;
    EXPECT_EQ(hui::ps5cc::check_body(p, c), "") << "the kind (mode) is missing";
    c.mode = 1;
    EXPECT_NE(hui::ps5cc::check_body(p, c), "");
    c.drive = 9;
    EXPECT_EQ(hui::ps5cc::check_body(p, c), "") << "a drive that is not in the plan";
}

TEST(Ps5ccPlans, ConvertIsNotBlockedByARunningGameOrJobHere)
{
    // These are the check's rows now (a busy job still lets the conversion wait in the queue).
    Plan p = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, kConvert));
    p.running = true;
    p.busy = true;
    p.other_busy = true;
    EXPECT_EQ(hui::ps5cc::run_blocked(p), "");
    p.ops.clear();
    EXPECT_EQ(hui::ps5cc::run_blocked(p), "Für dieses Spiel bietet die App kein Format an.");
}

TEST(Ps5ccPlans, TheCheckIsParsedWithItsLevels)
{
    CheckReply r;
    r.ok = true;
    r.json =
        R"({"ok":true,"can_start":false,"can_queue":true,"target":"/mnt/usb0/homebrew/X.ffpfsc","stem":"X",
      "checks":[{"id":"source","level":"ok","text":"Quelle lesbar: 12481 Dateien"},
                {"id":"exists","level":"warn","text":"Gelb","hint":"Ein Hinweis"},
                {"id":"fat32","level":"error","text":"Rot"},
                {"id":"x","level":"weird","text":"Unbekannte Stufe"},
                {"id":"empty","level":"ok","text":""}]})";
    const hui::ps5cc::ConvertCheck c = hui::ps5cc::parse_check(r);
    ASSERT_TRUE(c.ok);
    EXPECT_FALSE(c.can_start);
    EXPECT_TRUE(c.can_queue);
    EXPECT_EQ(c.target, "/mnt/usb0/homebrew/X.ffpfsc");
    ASSERT_EQ(c.rows.size(), 4u) << "a row without text is dropped";
    EXPECT_EQ(c.rows[1].level, "warn");
    EXPECT_EQ(c.rows[1].hint, "Ein Hinweis");
    EXPECT_EQ(c.rows[2].level, "error");
    EXPECT_EQ(c.rows[3].level, "ok") << "a level the screen does not know is read as a note";

    CheckReply bad;
    bad.error = "Die App hat nicht rechtzeitig geantwortet.";
    const hui::ps5cc::ConvertCheck f = hui::ps5cc::parse_check(bad);
    EXPECT_FALSE(f.ok);
    EXPECT_EQ(f.error, "Die App hat nicht rechtzeitig geantwortet.");
    EXPECT_TRUE(f.rows.empty());
    EXPECT_FALSE(f.can_start);

    CheckReply garbage;
    garbage.ok = true;
    garbage.json = "nicht json";
    EXPECT_FALSE(hui::ps5cc::parse_check(garbage).ok);
}

TEST(Ps5ccPlans, TheQueueIsParsedAndCounted)
{
    const hui::ps5cc::ConvertQueue q = hui::ps5cc::parse_queue(
        R"({"ok":true,"running":true,"running_id":2,"items":[
      {"qid":1,"id":"PPSA01","name":"A","op":"ffpfsc","mode":"homebrew","mount":"/mnt/usb0","target":"/mnt/usb0/homebrew/A.ffpfsc","state":"done","output_bytes":21700000000,"elapsed_s":2460},
      {"qid":2,"id":"PPSA02","name":"B","op":"ffpfsc","state":"running"},
      {"qid":3,"id":"PPSA03","name":"C","op":"exfat","state":"waiting"},
      {"qid":4,"id":"PPSA04","name":"D","op":"ffpkg","state":"failed","message":"Die Quelle hat sich geändert."},
      {"qid":5,"id":"PPSA05","name":"E","op":"ffpkg","state":"cancelled"},
      {"qid":0,"id":"X","name":"ohne qid","state":"waiting"}]})");
    ASSERT_TRUE(q.ok);
    EXPECT_TRUE(q.running);
    EXPECT_EQ(q.running_id, 2);
    ASSERT_EQ(q.items.size(), 5u) << "an entry without a number is dropped";
    EXPECT_EQ(q.open, 2);
    EXPECT_EQ(q.done, 1);
    EXPECT_EQ(q.failed, 2) << "failed and cancelled count together";
    EXPECT_EQ(q.items[0].output_bytes, 21700000000ull);
    EXPECT_EQ(q.items[3].message, "Die Quelle hat sich geändert.");
    EXPECT_EQ(hui::ps5cc::queue_summary(q), "2 offen · 1 fertig · 2 mit Fehler");
    EXPECT_FALSE(hui::ps5cc::parse_queue("kaputt").ok);
    EXPECT_EQ(hui::ps5cc::queue_summary(hui::ps5cc::ConvertQueue{}), "0 offen");
}

// What Dump Forge said about a conversion (28.12.2026): the sentences of "hints" in a job and in a
// queue entry, and the words of the job's card for their number.
TEST(Ps5ccPlans, HintsOfDumpForgeAreReadAndCounted)
{
    EXPECT_EQ(hui::ps5cc::hints_count_text(0), "") << "nothing said, nothing shown";
    EXPECT_EQ(hui::ps5cc::hints_count_text(1), "1 Hinweis von Dump Forge");
    EXPECT_EQ(hui::ps5cc::hints_count_text(2), "2 Hinweise von Dump Forge");
    EXPECT_EQ(hui::ps5cc::hints_count_text(7), "7 Hinweise von Dump Forge");

    EXPECT_EQ(hui::ps5cc::hints_body({}), "");
    EXPECT_EQ(hui::ps5cc::hints_body({"A."}), "A.");
    EXPECT_EQ(hui::ps5cc::hints_body({"A.", "B.", "C."}), "A.\n\nB.\n\nC.");
    EXPECT_EQ(hui::ps5cc::hints_body({"A.", "B.", "C.", "D."}), "1. A.\n2. B.\n3. C.\n4. D.")
        << "many: no blank lines, or the window cuts the last ones";

    cJSON *job = cJSON_Parse(
        R"({"ok":true,"state":"done","hints":["Erster Satz.","",7,null,"Zweiter Satz."]})");
    ASSERT_NE(job, nullptr);
    const std::vector<std::string> said = hui::ps5cc::hint_list(job);
    cJSON_Delete(job);
    ASSERT_EQ(said.size(), 2u) << "only texts, and no empty one";
    EXPECT_EQ(said[0], "Erster Satz.");
    EXPECT_EQ(said[1], "Zweiter Satz.");

    cJSON *none = cJSON_Parse(R"({"ok":true,"hints":"kein Feld"})");
    ASSERT_NE(none, nullptr);
    EXPECT_TRUE(hui::ps5cc::hint_list(none).empty()) << "a text is not a list";
    cJSON_Delete(none);
    EXPECT_TRUE(hui::ps5cc::hint_list(nullptr).empty());

    const hui::ps5cc::ConvertQueue q = hui::ps5cc::parse_queue(
        R"({"ok":true,"running":false,"running_id":0,"items":[
      {"qid":1,"id":"PPSA01","name":"A","op":"fpkg","state":"done","hints":["Dump Forge warnt: x."]},
      {"qid":2,"id":"PPSA02","name":"B","op":"fpkg","state":"waiting"}]})");
    ASSERT_TRUE(q.ok);
    ASSERT_EQ(q.items.size(), 2u);
    ASSERT_EQ(q.items[0].hints.size(), 1u);
    EXPECT_EQ(q.items[0].hints[0], "Dump Forge warnt: x.");
    EXPECT_TRUE(q.items[1].hints.empty());
}

// A line of the queue that the list's one row cannot show whole is written out under the list
// (22.12.2026: an error that ends with the path of a package to delete by hand).
TEST(Ps5ccPlans, AQueueLineTooLongForItsRowIsWrittenOut)
{
    using hui::ps5cc::kQueueDetailMax;
    using hui::ps5cc::queue_detail_lines;
    // words the row shows whole get no lines below the list, whatever they would wrap to
    EXPECT_EQ(queue_detail_lines(0.0f, 1100.0f, 0), 0);
    EXPECT_EQ(queue_detail_lines(1100.0f, 1100.0f, 1), 0);
    EXPECT_EQ(queue_detail_lines(900.0f, 1100.0f, 3), 0);
    // words the row cuts: the lines they take, one at least, and no more than the queue gives up
    EXPECT_EQ(queue_detail_lines(1100.5f, 1100.0f, 1), 1);
    EXPECT_EQ(queue_detail_lines(2600.0f, 1100.0f, 2), 2);
    EXPECT_EQ(queue_detail_lines(1200.0f, 1100.0f, 0), 1);
    EXPECT_EQ(queue_detail_lines(9000.0f, 1100.0f, static_cast<std::size_t>(kQueueDetailMax)),
              kQueueDetailMax);
    EXPECT_EQ(queue_detail_lines(9000.0f, 1100.0f, 40), kQueueDetailMax);

    // With the app's own face: the longest message the console sends (640 bytes with the end),
    // a sentence and a path of folder names, fits the lines the queue gives up, in the window's
    // width and the size it is written in.
    hui::gfx::Font regular;
    std::string data;
    ASSERT_TRUE(hui::save::read_file(HUI_SOURCE_DIR "/assets/fonts/inter-regular.huifont", &data));
    ASSERT_TRUE(regular.load(data)) << regular.error();
    std::string longest = "Dump Forge meldete „fertig“, aber das Feld CONTENT_ID der param.sfo "
                          "ist fehlerhaft. Das Paket ließ sich nicht entfernen: ";
    while (longest.size() < 639)
        longest += "/PS5-Sicherung/Spiele/Mein Spiel 2026 (Update 01.05)";
    longest.resize(639);
    const std::size_t taken = regular.wrap(longest, 19.0f, 1440.0f).size();
    EXPECT_GE(taken, 3u);
    EXPECT_LE(taken, static_cast<std::size_t>(kQueueDetailMax));
    // and a sentence of ordinary length is one the row shows whole
    EXPECT_LT(regular.measure("Fertig und geprüft: 12,0 GB in 41:00.", 18.0f), 1100.0f);
}

TEST(Ps5ccPlans, QueueActionsAreBuiltAsTheAppExpectsThem)
{
    EXPECT_EQ(hui::ps5cc::queue_action_body("start"), R"({"action":"start"})");
    EXPECT_EQ(hui::ps5cc::queue_action_body("remove", 7), R"({"action":"remove","qid":7})");
    EXPECT_EQ(hui::ps5cc::queue_action_body("clear"), R"({"action":"clear"})");
}

TEST(Ps5ccPlans, StepTimesAreWrittenAsMinutesAndHours)
{
    EXPECT_EQ(hui::ps5cc::duration_text(0), "0:00");
    EXPECT_EQ(hui::ps5cc::duration_text(-5), "0:00");
    EXPECT_EQ(hui::ps5cc::duration_text(42000), "0:42");
    EXPECT_EQ(hui::ps5cc::duration_text(41500), "0:42") << "rounded to the second";
    EXPECT_EQ(hui::ps5cc::duration_text(966000), "16:06");
    EXPECT_EQ(hui::ps5cc::duration_text(3599000), "59:59");
    EXPECT_EQ(hui::ps5cc::duration_text(3731000), "1:02:11");
}

TEST(Ps5ccPlans, TheStepsOfAJobHaveNamesTimesAndShare)
{
    hui::ps5cc::Job job;
    job.op = "ffpfsc";
    job.total = 200.0;
    job.done = 102.0;
    job.stages = {{"scan", "done", 42000.0},
                  {"write", "now", 966000.0},
                  {"verify", "todo", 0.0},
                  {"rename", "todo", 0.0}};
    std::vector<hui::ps5cc::StageText> t = hui::ps5cc::stage_texts(job);
    ASSERT_EQ(t.size(), 4u);
    EXPECT_EQ(t[0].label, "Vermessen");
    EXPECT_EQ(t[0].detail, "0:42");
    EXPECT_EQ(t[1].label, "Komprimieren");
    EXPECT_EQ(t[1].detail, "16:06 · 51 %");
    EXPECT_EQ(t[2].label, "Prüfen");
    EXPECT_EQ(t[2].detail, "noch offen");
    EXPECT_EQ(t[3].label, "Umbenennen");
    // an uncompressed format writes, it does not compress
    job.op = "exfat";
    EXPECT_EQ(hui::ps5cc::stage_texts(job)[1].label, "Schreiben");
    // where the job ended
    job.stages = {{"scan", "done", 42000.0},
                  {"write", "done", 1870000.0},
                  {"verify", "stopped", 91000.0},
                  {"rename", "todo", 0.0}};
    t = hui::ps5cc::stage_texts(job);
    EXPECT_EQ(t[1].detail, "31:10");
    EXPECT_EQ(t[2].detail, "1:31 · hier beendet");
    // the app sent none (an older console app): no steps
    job.stages.clear();
    EXPECT_TRUE(hui::ps5cc::stage_texts(job).empty());
}

// The debug FPKG (Dump Forge): one format, four levels; the engine is built into the app.
constexpr const char *kConvertFpkg =
    R"({"ok":true,"title_id":"PPSA02664","name":"Alex Kidd in Miracle World DX",
  "source":"/mnt/ext1/etaHEN/games/Alex Kidd.exfat","kind":"image","ps4":false,"raw_bytes":4871608285,
  "files":1,"ops":["ffpfsc","fpkg"],"dumpforge":{"ok":true,"installed":true,"version":"0.7.3","source":"built_in","built_in_version":"0.7.3","running":false},
  "running":false,"busy":false,"other_busy":false,"targets":[
  {"mount":"/mnt/usb1","label":"USB-Stick","fs":"msdosfs","free_bytes":59000000000,"source_here":false,
   "fat32_too_big":true,"fat32_too_big_ffpkg":true,"enough_space":true,
   "homebrew":{"dir":"/mnt/usb1/homebrew","fpkg":{"path":"/mnt/usb1/FPKG-Games/Alex.pkg","exists":false,"enough_space":true}}},
  {"mount":"/mnt/ext0","label":"M.2-Laufwerk","fs":"exfatfs","free_bytes":640000000000,"source_here":false,
   "fat32_too_big":false,"fat32_too_big_ffpkg":false,"enough_space":true,
   "homebrew":{"dir":"/mnt/ext0/homebrew","fpkg":{"path":"/mnt/ext0/FPKG-Games/Alex.pkg","exists":false,"enough_space":true}},
   "backup":{"dir":"/mnt/ext0/PS5-Sicherung/Spiele","fpkg":{"path":"/mnt/ext0/PS5-Sicherung/Spiele/Alex.pkg","exists":true,"enough_space":true}}}]})";

TEST(Ps5ccPlans, TheDebugFpkgIsAFormatWithFourLevelsAndAnEngine)
{
    const Plan p = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, kConvertFpkg));
    ASSERT_TRUE(p.ok);
    ASSERT_EQ(p.ops.size(), 2u);
    EXPECT_EQ(p.ops[1], "fpkg");
    EXPECT_TRUE(p.dumpforge.known);
    EXPECT_TRUE(p.dumpforge.installed);
    EXPECT_FALSE(p.dumpforge.running);
    EXPECT_EQ(p.dumpforge.version, "0.7.3");

    // each level is an op of its own for the console app
    PlanChoice c;
    c.mode = 0;
    c.op = hui::ps5cc::kOpFpkg;
    c.drive = 1;
    EXPECT_EQ(hui::ps5cc::op_key(c), "fpkg");
    c.level = 1;
    EXPECT_EQ(hui::ps5cc::op_key(c), "fpkg-bal");
    c.level = 2;
    EXPECT_EQ(hui::ps5cc::op_key(c), "fpkg-min");
    c.level = 3;
    EXPECT_EQ(hui::ps5cc::op_key(c), "fpkg-raw");
    c.op = 0;
    EXPECT_EQ(hui::ps5cc::op_key(c), "ffpfsc");
    c.op = -1;
    EXPECT_EQ(hui::ps5cc::op_key(c), "");

    EXPECT_TRUE(hui::ps5cc::is_fpkg_op("fpkg-min"));
    EXPECT_FALSE(hui::ps5cc::is_fpkg_op("ffpkg"));
    EXPECT_TRUE(hui::ps5cc::squeezes("ffpfsc"));
    EXPECT_TRUE(hui::ps5cc::squeezes("fpkg"));
    EXPECT_TRUE(hui::ps5cc::squeezes("fpkg-bal"));
    EXPECT_FALSE(hui::ps5cc::squeezes("fpkg-raw"));
    EXPECT_FALSE(hui::ps5cc::squeezes("exfat"));
    EXPECT_EQ(hui::ps5cc::op_label("fpkg-bal"), "FPKG · Ausgewogen");
    EXPECT_EQ(hui::ps5cc::op_label("fpkg-raw"), "FPKG · Unkomprimiert");
    EXPECT_EQ(hui::ps5cc::op_label("exfat"), "exfat") << "the other ops stay as the app names them";
}

TEST(Ps5ccPlans, TheDebugFpkgBodyCarriesTheLevelAndNoAmprIndex)
{
    const Plan p = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, kConvertFpkg));
    PlanChoice c;
    c.mode = 0;
    c.op = hui::ps5cc::kOpFpkg;
    c.level = 2;
    c.drive = 1;
    c.ampr = true;
    c.quick = true;
    EXPECT_EQ(
        hui::ps5cc::start_body(p, c),
        R"({"id":"PPSA02664","op":"fpkg-min","target":"/mnt/ext0","mode":"homebrew","ampr_index":false,"verify":"quick","name":""})");
    EXPECT_EQ(
        hui::ps5cc::check_body(p, c),
        R"({"id":"PPSA02664","op":"fpkg-min","target":"/mnt/ext0","mode":"homebrew","name":""})");
    EXPECT_EQ(hui::ps5cc::target_of(p, c), "/mnt/ext0/FPKG-Games/Alex.pkg");
    EXPECT_NE(hui::ps5cc::queue_add_body(p, c).find(R"("op":"fpkg-min")"), std::string::npos);
}

// The PS4 package of a PS4 game (14.12.2026): the console app offers "ps4pkg"; on this screen it is
// the format kOpFpkg with no DLC, its targets are the FPKG's. This plan is an older app's, which
// knows no levels of it.
constexpr const char *kConvertPs4Pkg =
    R"({"ok":true,"title_id":"CUSA12345","name":"PS4 Test",
  "source":"/mnt/usb0/homebrew/PS4 Test.exfat","kind":"image","ps4":false,"raw_bytes":5017370624,
  "files":1,"ops":["ps4pkg"],"dumpforge":{"ok":true,"installed":true,"folder":"/data/PS5-Cooling-Center/dumpforge","running":false},
  "dlc":[{"content_id":"EP0000-CUSA12345_00-DLC0000000000001","name":"DLC","data":true,"bytes":1000}],
  "running":false,"busy":false,"other_busy":false,"targets":[
  {"mount":"/mnt/usb1","label":"USB-Stick","fs":"msdosfs","free_bytes":59000000000,"source_here":false,
   "fat32_too_big":true,"fat32_too_big_ffpkg":true,"enough_space":true,
   "kraken":{"dir":"/mnt/usb1/Kraken-Games","fpkg":{"path":"/mnt/usb1/Kraken-Games/PS4 Test.pkg","exists":false,"enough_space":true}}},
  {"mount":"/data","label":"Interne SSD","fs":"ufs","free_bytes":640000000000,"source_here":false,
   "fat32_too_big":false,"fat32_too_big_ffpkg":false,"enough_space":true,
   "kraken":{"dir":"/data/Kraken-Games","fpkg":{"path":"/data/Kraken-Games/PS4 Test.pkg","exists":false,"enough_space":true}},
   "backup":{"dir":"/data/PS5-Sicherung/Spiele","fpkg":{"path":"/data/PS5-Sicherung/Spiele/PS4 Test.pkg","exists":false,"enough_space":true}}}]})";

TEST(Ps5ccPlans, ThePs4PackageOfAPs4GameTakesThePlaceOfTheFpkg)
{
    const Plan p = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, kConvertPs4Pkg));
    ASSERT_TRUE(p.ok);
    ASSERT_EQ(p.ops.size(), 1u);
    EXPECT_EQ(p.ops[0], "fpkg");
    EXPECT_TRUE(p.ps4pkg);
    EXPECT_FALSE(hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, kConvertFpkg)).ps4pkg);

    PlanChoice c = hui::ps5cc::first_choice(p, nullptr);
    EXPECT_EQ(c.op, hui::ps5cc::kOpFpkg);
    EXPECT_EQ(c.drive, 1) << "the FAT32 stick cannot take a stored package over 4 GB";
    c.mode = hui::ps5cc::kModeKraken;
    EXPECT_EQ(hui::ps5cc::op_key(p, c), "ps4pkg");
    c.level = 3;
    EXPECT_EQ(hui::ps5cc::op_key(p, c), "ps4pkg") << "no levels";
    EXPECT_EQ(hui::ps5cc::op_key(c), "fpkg-raw") << "without the plan: the FPKG's";

    // stored: a FAT32 drive is turned away, as for the level "Unkomprimiert"
    c.level = 0;
    EXPECT_EQ(hui::ps5cc::drive_blocked(p, c, p.drives[0]),
              "FAT32 nimmt keine Datei über 4 GB auf");
    // no image ShadowMountPlus mounts: the PS4 rule for A and C does not hold (the console's own
    // storage as a backup)
    c.mode = hui::ps5cc::kModeBackup;
    EXPECT_EQ(hui::ps5cc::drive_blocked(p, c, p.drives[1]), "");
    c.mode = hui::ps5cc::kModeKraken;
    EXPECT_TRUE(hui::ps5cc::ready(p, c));
    EXPECT_EQ(hui::ps5cc::target_of(p, c), "/data/Kraken-Games/PS4 Test.pkg");

    // no DLC in the body, even when one is ticked
    c.dlc.push_back("EP0000-CUSA12345_00-DLC0000000000001");
    EXPECT_EQ(
        hui::ps5cc::start_body(p, c),
        R"({"id":"CUSA12345","op":"ps4pkg","target":"/data","mode":"kraken","ampr_index":false,"verify":"full","name":""})");
    EXPECT_EQ(hui::ps5cc::check_body(p, c),
              R"({"id":"CUSA12345","op":"ps4pkg","target":"/data","mode":"kraken","name":""})");
    EXPECT_NE(hui::ps5cc::queue_add_body(p, c).find(R"("op":"ps4pkg")"), std::string::npos);

    EXPECT_TRUE(hui::ps5cc::is_fpkg_op("ps4pkg"));
}

// Its four levels since Dump Forge 0.7.1 (22.12.2026): the console app says "ps4pkg_levels".
// A PS4 game dumped with its update installed is marked as an update: the package is greyed out
// until the person says it is the whole game, and then check, start and queue carry "whole_game"
// (Dump Forge 0.7.3, 28.12.2026).
TEST(Ps5ccPlans, AWholePs4GameMarkedAsAnUpdateNeedsThePersonsWord)
{
    std::string json = kConvertPs4Pkg;
    const std::string mark = R"("ops":["ps4pkg"],)";
    const std::size_t at = json.find(mark);
    ASSERT_NE(at, std::string::npos);
    json.insert(at, R"("ps4_update":true,"fpkg_error":"Das ist ein PS4-Update.",)");
    const Plan p = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, json.c_str()));
    ASSERT_TRUE(p.ok);
    EXPECT_TRUE(p.ps4pkg);
    EXPECT_TRUE(p.ps4_update);
    const Plan plain = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, kConvertPs4Pkg));
    EXPECT_FALSE(plain.ps4_update);

    PlanChoice c = hui::ps5cc::first_choice(p, nullptr);
    EXPECT_EQ(c.op, -1) << "its only format is greyed out";
    EXPECT_FALSE(c.whole) << "never switched on by the app";
    // The switch takes the package when nothing could be chosen (it may be the only format, and
    // such a row cannot be stepped): never without the switch, never for a plain game, never over
    // a format that is chosen already.
    {
        PlanChoice s = c;
        EXPECT_FALSE(hui::ps5cc::choose_whole_game(p, s)) << "the switch is off";
        s.whole = true;
        EXPECT_FALSE(hui::ps5cc::choose_whole_game(plain, s)) << "no mark in the plan";
        EXPECT_EQ(s.op, -1);
        EXPECT_TRUE(hui::ps5cc::choose_whole_game(p, s));
        EXPECT_EQ(s.op, hui::ps5cc::kOpFpkg);
        EXPECT_EQ(s.level, 0);
        EXPECT_TRUE(hui::ps5cc::whole_game(p, s));
        EXPECT_FALSE(hui::ps5cc::choose_whole_game(p, s)) << "chosen already";
        Plan copy = p;
        copy.tool = Tool::copy;
        PlanChoice t = c;
        t.whole = true;
        EXPECT_FALSE(hui::ps5cc::choose_whole_game(copy, t));
    }
    c.op = hui::ps5cc::kOpFpkg;
    c.mode = hui::ps5cc::kModeKraken;
    c.drive = 1;
    EXPECT_FALSE(hui::ps5cc::whole_game(p, c));
    EXPECT_FALSE(hui::ps5cc::ready(p, c)) << "an update alone is no package";
    EXPECT_EQ(hui::ps5cc::start_body(p, c).find("whole_game"), std::string::npos);
    EXPECT_EQ(hui::ps5cc::check_body(p, c).find("whole_game"), std::string::npos);

    c.whole = true;
    EXPECT_TRUE(hui::ps5cc::whole_game(p, c));
    EXPECT_TRUE(hui::ps5cc::ready(p, c));
    EXPECT_EQ(
        hui::ps5cc::start_body(p, c),
        R"({"id":"CUSA12345","op":"ps4pkg","target":"/data","mode":"kraken","ampr_index":false,"verify":"full","name":"","whole_game":true})");
    EXPECT_EQ(
        hui::ps5cc::check_body(p, c),
        R"({"id":"CUSA12345","op":"ps4pkg","target":"/data","mode":"kraken","name":"","whole_game":true})");
    EXPECT_NE(hui::ps5cc::queue_add_body(p, c).find(R"("whole_game":true)"), std::string::npos);

    // the word counts only where the plan found the mark: a plain game never sends it
    EXPECT_FALSE(hui::ps5cc::whole_game(plain, c));
    EXPECT_TRUE(hui::ps5cc::ready(plain, c));
    EXPECT_EQ(hui::ps5cc::start_body(plain, c).find("whole_game"), std::string::npos);
    EXPECT_EQ(hui::ps5cc::check_body(plain, c).find("whole_game"), std::string::npos);
    // ... and only for the package: another tool's plan with the same choice does not
    Plan other = p;
    other.tool = Tool::copy;
    EXPECT_FALSE(hui::ps5cc::whole_game(other, c));
}

TEST(Ps5ccPlans, ThePs4PackageHasTheFourLevelsWhenTheAppKnowsThem)
{
    std::string body = kConvertPs4Pkg;
    body.insert(1, R"("ps4pkg_levels":true,)");
    const Plan p = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, body.c_str()));
    ASSERT_TRUE(p.ok);
    EXPECT_TRUE(p.ps4pkg);
    EXPECT_TRUE(p.ps4pkg_levels);
    PlanChoice c = hui::ps5cc::first_choice(p, nullptr);
    c.mode = hui::ps5cc::kModeKraken;
    EXPECT_EQ(hui::ps5cc::op_key(p, c), "ps4pkg") << "the fast level first";
    const char *ops[] = {"ps4pkg", "ps4pkg-bal", "ps4pkg-min", "ps4pkg-raw"};
    const char *labels[] = {"PS4-PKG · Schnell", "PS4-PKG · Ausgewogen", "PS4-PKG · Kleinste",
                            "PS4-PKG · Unkomprimiert"};
    for (int l = 0; l < hui::ps5cc::kLevels; ++l)
    {
        c.level = l;
        EXPECT_EQ(hui::ps5cc::op_key(p, c), ops[l]);
        EXPECT_EQ(hui::ps5cc::op_label(ops[l]), labels[l]);
        EXPECT_TRUE(hui::ps5cc::is_fpkg_op(ops[l]));
        EXPECT_EQ(hui::ps5cc::squeezes(ops[l]), l != hui::ps5cc::kLevelRaw);
        // Dump Forge lays a compressed one out in full size first: FAT32 is turned away at any
        EXPECT_EQ(hui::ps5cc::drive_blocked(p, c, p.drives[0]),
                  "FAT32 nimmt keine Datei über 4 GB auf");
    }
    c.level = 7;
    EXPECT_EQ(hui::ps5cc::op_key(p, c), "ps4pkg") << "a level that is none";
}

// The hand-over to Kraken Mount (14.12.2026): only the PS4 package built for Kraken Mount asks for
// the original to be let go; a backup of it, an FPKG of a PS5 game and a copy do not.
TEST(Ps5ccPlans, OnlyAPs4PackageForKrakenMountHandsTheOriginalOver)
{
    const Plan p = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, kConvertPs4Pkg));
    const Plan fpkg = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, kConvertFpkg));
    ASSERT_TRUE(p.ok);
    ASSERT_TRUE(fpkg.ok);
    PlanChoice c = hui::ps5cc::first_choice(p, nullptr);
    c.op = hui::ps5cc::kOpFpkg;
    c.mode = hui::ps5cc::kModeKraken;
    EXPECT_TRUE(hui::ps5cc::kraken_handover(p, c));
    c.mode = hui::ps5cc::kModeBackup;
    EXPECT_FALSE(hui::ps5cc::kraken_handover(p, c)) << "a backup is not played by Kraken Mount";
    c.mode = hui::ps5cc::kModeKraken;
    EXPECT_FALSE(hui::ps5cc::kraken_handover(fpkg, c)) << "a PS5 game's FPKG";
    c.op = 0;
    EXPECT_FALSE(hui::ps5cc::kraken_handover(p, c)) << "another format";
    Plan copy = p;
    copy.tool = Tool::copy;
    c.op = hui::ps5cc::kOpFpkg;
    EXPECT_FALSE(hui::ps5cc::kraken_handover(copy, c)) << "a copy";
}

// "Verschieben" is picked by itself for that hand-over only while Kraken Mount runs, and only when
// the original can be moved (review of 16.12.2026).
TEST(Ps5ccPlans, TheHandOverMovesTheOriginalOnlyWhileKrakenMountRuns)
{
    const Plan p = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, kConvertPs4Pkg));
    PlanChoice c = hui::ps5cc::first_choice(p, nullptr);
    c.op = hui::ps5cc::kOpFpkg;
    c.mode = hui::ps5cc::kModeKraken;
    hui::ps5cc::OrigPlan o;
    o.ok = true;
    o.can_move = true;
    o.drives.emplace_back();
    o.kraken_running = true;
    EXPECT_TRUE(hui::ps5cc::handover_moves(p, c, o));
    o.kraken_running = false;
    EXPECT_FALSE(hui::ps5cc::handover_moves(p, c, o)) << "Kraken Mount is off";
    o.kraken_running = true;
    o.can_move = false;
    EXPECT_FALSE(hui::ps5cc::handover_moves(p, c, o)) << "the original cannot be moved";
    o.can_move = true;
    c.mode = hui::ps5cc::kModeBackup;
    EXPECT_FALSE(hui::ps5cc::handover_moves(p, c, o)) << "a backup";
}

// A game in AMPR packs: Dump Forge decodes the packs while it writes the package ("fpkg_unpack"),
// and the room the package needs is the unpacked game's, not the image's (18.11.2026).
TEST(Ps5ccPlans, AGameInAmprPacksIsUnpackedWhileItBecomesADebugFpkg)
{
    std::string json = kConvertFpkg;
    json.insert(json.find(R"("ops":)"), R"("fpkg_unpack":"zstd","fpkg_unpack_bytes":31800000000,)");
    const Plan p = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, json.c_str()));
    const Plan plain = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, kConvertFpkg));
    ASSERT_TRUE(p.ok);
    EXPECT_EQ(p.fpkg_unpack, "zstd");
    EXPECT_EQ(p.fpkg_unpack_bytes, 31800000000ull);
    EXPECT_TRUE(p.fpkg_error.empty()) << "the packs are no reason against the format any more";
    EXPECT_TRUE(plain.fpkg_unpack.empty());

    PlanChoice c;
    c.mode = 0;
    c.op = hui::ps5cc::kOpFpkg;
    c.level = 0;
    c.drive = 1;
    EXPECT_TRUE(hui::ps5cc::ready(p, c)) << "it can be chosen and started";
    EXPECT_EQ(hui::ps5cc::first_choice(p, nullptr).op, 0);

    // the drive's room is named after the unpacked game when the console app says the drive is too
    // small for it
    Plan tight = p;
    tight.drives[1].enough_space = false;
    EXPECT_EQ(hui::ps5cc::drive_blocked(tight, c, tight.drives[1]),
              "Zu wenig Platz: Nötig sind bis zu " + hui::ps5cc::format_bytes(31800000000ull));

    // the usual way: the drive-wide figure says yes, the target of this format says no (the room
    // of the drive is the best case); the text still names the unpacked game
    Plan per_target = p;
    per_target.drives[1].enough_space = true;
    per_target.drives[1].convert[0][static_cast<std::size_t>(hui::ps5cc::kOpFpkg)].enough_space = 0;
    EXPECT_EQ(hui::ps5cc::drive_blocked(per_target, c, per_target.drives[1]),
              "Zu wenig Platz: Nötig sind bis zu " + hui::ps5cc::format_bytes(31800000000ull));
}

// Packs that could not be looked at, or both kinds of packs: the console app says "fpkg_error" and
// the debug FPKG is neither the first choice nor startable (17.11.2026).
TEST(Ps5ccPlans, AGameWhosePacksCannotBeHandledCannotBecomeADebugFpkg)
{
    std::string json = kConvertFpkg;
    json.insert(json.find(R"("ops":)"), R"("fpkg_error":"Es enthält zstd- und LZ4-Packs.",)");
    const Plan packed = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, json.c_str()));
    const Plan plain = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, kConvertFpkg));
    ASSERT_TRUE(packed.ok);
    EXPECT_EQ(packed.fpkg_error, "Es enthält zstd- und LZ4-Packs.");
    EXPECT_TRUE(plain.fpkg_error.empty());
    ASSERT_EQ(packed.ops.size(), 2u) << "fpkg stays in the list; the page shows it with the reason";

    PlanChoice c;
    c.mode = 0;
    c.op = hui::ps5cc::kOpFpkg;
    c.level = 0;
    c.drive = 1;
    EXPECT_TRUE(hui::ps5cc::ready(plain, c));
    EXPECT_FALSE(hui::ps5cc::ready(packed, c));
    c.level = 3; // a level does not get around it
    EXPECT_FALSE(hui::ps5cc::ready(packed, c));

    // the first choice is the first format that can be chosen: ffpfsc stays, even if fpkg were
    // first
    EXPECT_EQ(hui::ps5cc::first_choice(packed, nullptr).op, 0);
}

TEST(Ps5ccPlans, ACompressedFpkgMayGoToAFat32DriveButAnUncompressedOneMayNot)
{
    const Plan p = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, kConvertFpkg));
    PlanChoice c;
    c.mode = 0;
    c.op = hui::ps5cc::kOpFpkg;
    c.drive = 0;
    // it gets smaller than the game: the check names the drive, the list does not turn it away
    EXPECT_EQ(hui::ps5cc::drive_blocked(p, c, p.drives[0]), "");
    c.level = hui::ps5cc::kLevelRaw;
    EXPECT_EQ(hui::ps5cc::drive_blocked(p, c, p.drives[0]),
              "FAT32 nimmt keine Datei über 4 GB auf");
    // ffpfsc stays as it was
    c.op = 0;
    EXPECT_EQ(hui::ps5cc::drive_blocked(p, c, p.drives[0]),
              "FAT32 nimmt keine Datei über 4 GB auf");
    // a target that exists is refused for the FPKG as for the others
    c.op = hui::ps5cc::kOpFpkg;
    c.level = 0;
    c.mode = 1;
    c.drive = 1;
    EXPECT_EQ(hui::ps5cc::drive_blocked(p, c, p.drives[1]), "Dort gibt es diese Datei schon");
}

TEST(Ps5ccPlans, TheStepOfACompressedFpkgIsCalledCompressing)
{
    hui::ps5cc::Job job;
    job.total = 100.0;
    job.stages = {{"scan", "done", 1000.0},
                  {"write", "now", 5000.0},
                  {"verify", "todo", 0.0},
                  {"rename", "todo", 0.0}};
    job.op = "fpkg";
    EXPECT_EQ(hui::ps5cc::stage_texts(job)[1].label, "Komprimieren");
    job.op = "fpkg-raw";
    EXPECT_EQ(hui::ps5cc::stage_texts(job)[1].label, "Schreiben");
}

// ---- packing the game while an exFAT or ffpkg image is written (19.11.2026, Dump Forge) ----

// A PS5 game folder that is not in packs yet: exFAT and ffpkg can pack it on the way. The first
// target is a FAT32 stick, the second an exFAT M.2 drive.
constexpr const char *kConvertPack =
    R"({"ok":true,"title_id":"PPSA13001","name":"Arkanoid","source":"/mnt/usb0/homebrew/PPSA13001",
  "kind":"folder","ps4":false,"stem":"PPSA13001","raw_bytes":4182000000,"ffpkg_bytes":4264000000,
  "pack_ok":true,"files":812,"ops":["exfat","ffpkg","ffpfsc","fpkg"],
  "dumpforge":{"ok":true,"installed":true,"version":"0.5.6","folder":"/data/PS5-Cooling-Center/dumpforge","running":false},
  "running":false,"busy":false,"other_busy":false,"targets":[
  {"mount":"/mnt/usb1","label":"USB-Stick","fs":"msdosfs","free_bytes":59000000000,"source_here":false,
   "fat32_too_big":true,"fat32_too_big_ffpkg":true,"enough_space":true,
   "homebrew":{"dir":"/mnt/usb1/homebrew","exfat":{"path":"/mnt/usb1/homebrew/PPSA13001.exfat","exists":false,"enough_space":true},
               "ffpkg":{"path":"/mnt/usb1/homebrew/PPSA13001.ffpkg","exists":false,"enough_space":true}}},
  {"mount":"/mnt/ext0","label":"M.2-Laufwerk","fs":"exfatfs","free_bytes":640000000000,"source_here":false,
   "fat32_too_big":false,"fat32_too_big_ffpkg":false,"enough_space":true,
   "homebrew":{"dir":"/mnt/ext0/homebrew","exfat":{"path":"/mnt/ext0/homebrew/PPSA13001.exfat","exists":false,"enough_space":true},
               "ffpkg":{"path":"/mnt/ext0/homebrew/PPSA13001.ffpkg","exists":false,"enough_space":true}}}]})";

// The console lists the exFAT image first (28.12.2026): the window starts on it, the format a game
// plays from without anything being unpacked. The compressed image was first until then.
TEST(Ps5ccPlans, TheConvertWindowStartsOnTheExfatImage)
{
    const Plan p = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, kConvertPack));
    ASSERT_TRUE(p.ok);
    ASSERT_EQ(p.ops.size(), 4u);
    EXPECT_EQ(p.ops[0], "exfat");
    EXPECT_EQ(hui::ps5cc::first_choice(p, nullptr).op, 2); // the index into kOpKeys: exfat
}

PlanChoice exfat_choice()
{
    PlanChoice c;
    c.mode = 0;
    c.op = 2; // exfat
    c.drive = 1;
    return c;
}

TEST(Ps5ccPlans, PackingIsOfferedWhenTheAppSaysSoAndCanBeRefusedWithAReason)
{
    const Plan p = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, kConvertPack));
    ASSERT_TRUE(p.ok);
    EXPECT_TRUE(p.pack_ok);
    EXPECT_TRUE(p.pack_error.empty());
    EXPECT_TRUE(hui::ps5cc::pack_known(p));

    // a game that cannot be packed: the reason is there, the choice is known but not ok
    std::string json = kConvertPack;
    json.replace(json.find(R"("pack_ok":true)"), 14,
                 R"("pack_ok":false,"pack_error":"Das Spiel liegt schon in zstd-Packs.")");
    const Plan no = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, json.c_str()));
    EXPECT_FALSE(no.pack_ok);
    EXPECT_EQ(no.pack_error, "Das Spiel liegt schon in zstd-Packs.");
    EXPECT_TRUE(hui::ps5cc::pack_known(no)) << "shown greyed out, with the reason";

    // an older console app says nothing: no rows
    json = kConvertPack;
    json.erase(json.find(R"("pack_ok":true,)"), 15);
    const Plan old = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, json.c_str()));
    EXPECT_FALSE(old.pack_ok);
    EXPECT_FALSE(hui::ps5cc::pack_known(old));
}

TEST(Ps5ccPlans, OnlyExfatAndFfpkgCanPack)
{
    EXPECT_TRUE(hui::ps5cc::pack_op(1));  // ffpkg
    EXPECT_TRUE(hui::ps5cc::pack_op(2));  // exfat
    EXPECT_FALSE(hui::ps5cc::pack_op(0)); // ffpfsc: the compression is inside already
    EXPECT_FALSE(hui::ps5cc::pack_op(hui::ps5cc::kOpFpkg));
    EXPECT_FALSE(hui::ps5cc::pack_op(-1));

    const Plan p = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, kConvertPack));
    PlanChoice c = exfat_choice();
    EXPECT_FALSE(hui::ps5cc::packing(p, c)) << "nothing chosen";
    c.pack = hui::ps5cc::kPackLz4;
    EXPECT_TRUE(hui::ps5cc::packing(p, c));
    EXPECT_TRUE(hui::ps5cc::ready(p, c)) << "a game that can be packed starts with a way chosen";
    c.op = 1;
    EXPECT_TRUE(hui::ps5cc::packing(p, c));
    c.op = 0;
    EXPECT_FALSE(hui::ps5cc::packing(p, c)) << "a choice made for exFAT does not follow to ffpfsc";
    c.op = hui::ps5cc::kOpFpkg;
    EXPECT_FALSE(hui::ps5cc::packing(p, c));
    // a game that cannot be packed never packs, whatever was chosen before
    std::string json = kConvertPack;
    json.replace(json.find(R"("pack_ok":true)"), 14, R"("pack_ok":false)");
    const Plan no = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, json.c_str()));
    c = exfat_choice();
    c.pack = hui::ps5cc::kPackZstd;
    EXPECT_FALSE(hui::ps5cc::packing(no, c));
    EXPECT_FALSE(hui::ps5cc::ready(no, c)) << "a way chosen for a game that cannot take it";
    // an image has no rows of packing: the plan of a file never says it can
    const Plan image = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, kConvertFpkg));
    c = exfat_choice();
    c.pack = hui::ps5cc::kPackLz4;
    EXPECT_FALSE(hui::ps5cc::packing(image, c));
}

TEST(Ps5ccPlans, ThePackingBodiesCarryTheWayTheLevelAndTheRuntime)
{
    const Plan p = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, kConvertPack));
    PlanChoice c = exfat_choice();
    // not packed: the bodies are the ones of before
    EXPECT_EQ(
        hui::ps5cc::start_body(p, c),
        R"({"id":"PPSA13001","op":"exfat","target":"/mnt/ext0","mode":"homebrew","ampr_index":false,"verify":"full","name":""})");
    c.pack = hui::ps5cc::kPackLz4; // the first level is 9, the runtime AMPR EMU NG
    EXPECT_EQ(
        hui::ps5cc::start_body(p, c),
        R"({"id":"PPSA13001","op":"exfat","target":"/mnt/ext0","mode":"homebrew","ampr_index":false,"verify":"full","name":"","pack":"lz4","pack_level":9,"pack_runtime":"ng"})");
    EXPECT_EQ(
        hui::ps5cc::check_body(p, c),
        R"({"id":"PPSA13001","op":"exfat","target":"/mnt/ext0","mode":"homebrew","name":"","pack":"lz4","pack_level":9,"pack_runtime":"ng"})");
    c.pack_level = 1;
    c.op = 1; // ffpkg
    const std::string lz4 = hui::ps5cc::start_body(p, c);
    EXPECT_NE(lz4.find(R"("op":"ffpkg")"), std::string::npos);
    EXPECT_NE(lz4.find(R"("pack_level":3)"), std::string::npos);
    // the runtime is always AMPR EMU NG (Dump Forge 0.6.0 no longer carries the original APR-EMU)
    EXPECT_NE(lz4.find(R"("pack_runtime":"ng")"), std::string::npos);
    EXPECT_EQ(lz4.find("ampr_emu"), std::string::npos);
    c.pack_level = 2;
    EXPECT_NE(hui::ps5cc::start_body(p, c).find(R"("pack_level":12)"), std::string::npos);

    // zstd: its own four levels, no runtime to choose (AMPR EMU NG only)
    c.pack = hui::ps5cc::kPackZstd;
    const int zstd_levels[] = {5, 1, 9, 19};
    for (int l = 0; l < hui::ps5cc::kZstdLevels; ++l)
    {
        c.pack_level = l;
        const std::string body = hui::ps5cc::start_body(p, c);
        EXPECT_NE(body.find(R"("pack":"zstd","pack_level":)" + std::to_string(zstd_levels[l])),
                  std::string::npos)
            << body;
        EXPECT_EQ(body.find("pack_runtime"), std::string::npos) << "zstd names no runtime";
    }
    // a level out of the list falls back to the first, never past the array
    c.pack_level = 99;
    EXPECT_EQ(hui::ps5cc::pack_level_value(c), 5);
    c.pack = hui::ps5cc::kPackLz4;
    c.pack_level = -1;
    EXPECT_EQ(hui::ps5cc::pack_level_value(c), 9);

    // the queue takes the start's body plus its action, packing included
    c.pack_level = 0;
    const std::string add = hui::ps5cc::queue_add_body(p, c);
    EXPECT_NE(add.find(R"("action":"add")"), std::string::npos);
    EXPECT_NE(add.find(R"("pack":"lz4")"), std::string::npos);

    // another format: nothing about packing goes out, however it was chosen before
    c.op = 0;
    EXPECT_EQ(hui::ps5cc::start_body(p, c).find("pack"), std::string::npos);
    EXPECT_EQ(hui::ps5cc::check_body(p, c).find("pack"), std::string::npos);
}

TEST(Ps5ccPlans, PackingWritesTheAmprIndexItself)
{
    const Plan p = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, kConvertPack));
    PlanChoice c = exfat_choice();
    c.ampr = true;
    EXPECT_NE(hui::ps5cc::start_body(p, c).find(R"("ampr_index":true)"), std::string::npos);
    c.pack = hui::ps5cc::kPackZstd;
    EXPECT_NE(hui::ps5cc::start_body(p, c).find(R"("ampr_index":false)"), std::string::npos)
        << "Dump Forge writes the index of an image with packs itself";
}

TEST(Ps5ccPlans, AnImageWithPacksGetsSmallerSoAFat32DriveIsNotTurnedAway)
{
    const Plan p = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, kConvertPack));
    PlanChoice c = exfat_choice();
    c.drive = 0; // the FAT32 stick
    EXPECT_EQ(hui::ps5cc::drive_blocked(p, c, p.drives[0]),
              "FAT32 nimmt keine Datei über 4 GB auf");
    c.pack = hui::ps5cc::kPackLz4;
    EXPECT_EQ(hui::ps5cc::drive_blocked(p, c, p.drives[0]), "")
        << "the check names the drive (a warning), the list does not turn it away";
    c.op = 0; // ffpfsc: no packing, the old rule
    EXPECT_EQ(hui::ps5cc::drive_blocked(p, c, p.drives[0]),
              "FAT32 nimmt keine Datei über 4 GB auf");
}

TEST(Ps5ccPlans, TheQueueAndTheStepsSayThatTheGameIsPacked)
{
    const hui::ps5cc::ConvertQueue q = hui::ps5cc::parse_queue(
        R"({"ok":true,"running":true,"running_id":1,"items":[
      {"qid":1,"id":"PPSA13001","name":"A","op":"exfat","state":"running","pack":"lz4","pack_level":9,"pack_runtime":"ng"},
      {"qid":2,"id":"PPSA13002","name":"B","op":"ffpkg","state":"waiting","pack":"zstd","pack_level":19},
      {"qid":3,"id":"PPSA13003","name":"C","op":"exfat","state":"waiting"}]})");
    ASSERT_EQ(q.items.size(), 3u);
    EXPECT_EQ(q.items[0].pack, "lz4");
    EXPECT_EQ(q.items[0].pack_level, 9);
    EXPECT_EQ(q.items[1].pack, "zstd");
    EXPECT_EQ(q.items[1].pack_level, 19);
    EXPECT_TRUE(q.items[2].pack.empty());
    EXPECT_EQ(hui::ps5cc::op_label("exfat", "lz4"), "exfat · LZ4-Packs");
    EXPECT_EQ(hui::ps5cc::op_label("ffpkg", "zstd"), "ffpkg · zstd-Packs");
    EXPECT_EQ(hui::ps5cc::op_label("exfat", ""), "exfat");
    EXPECT_EQ(hui::ps5cc::op_label("exfat", "gzip"), "exfat")
        << "a kind this screen does not know is left out";
    EXPECT_EQ(hui::ps5cc::pack_label("lz4"), "LZ4-Packs");
    EXPECT_EQ(hui::ps5cc::pack_label("zstd"), "zstd-Packs");
    EXPECT_EQ(hui::ps5cc::pack_label(""), "");
    EXPECT_STREQ(hui::ps5cc::pack_key(hui::ps5cc::kPackNone), "");
    EXPECT_STREQ(hui::ps5cc::pack_key(hui::ps5cc::kPackLz4), "lz4");
    EXPECT_STREQ(hui::ps5cc::pack_key(hui::ps5cc::kPackZstd), "zstd");

    hui::ps5cc::Job job;
    job.total = 100.0;
    job.op = "exfat";
    job.stages = {{"scan", "done", 1000.0},
                  {"write", "now", 5000.0},
                  {"verify", "todo", 0.0},
                  {"rename", "todo", 0.0}};
    EXPECT_EQ(hui::ps5cc::stage_texts(job)[1].label, "Schreiben");
    job.pack = "lz4";
    EXPECT_EQ(hui::ps5cc::stage_texts(job)[0].label, "Vermessen");
    EXPECT_EQ(hui::ps5cc::stage_texts(job)[1].label, "Packen");
}

TEST(Ps5ccPlans, StreamRiskReasonsInWords)
{
    const Plan p = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, kConvert));
    const std::vector<std::string> why = hui::ps5cc::stream_reasons(p);
    ASSERT_EQ(why.size(), 3u);
    EXPECT_EQ(why[0], "Es hat sehr viele Daten (48,4 GB)."); // binary units
    EXPECT_EQ(why[1], "Es enthält große Streaming-Container (a.pak, b.pak, zusammen 8,4 GB).");
    EXPECT_EQ(why[2], "Es hat einen Streaming-Ordner („streaming“, 2,8 GB).");
}

TEST(Ps5ccPlans, UnsignedExecutablesAreReadAndNamed)
{
    // an answer without the field (an older console app): nothing to say
    const Plan none = hui::ps5cc::parse_plan(Tool::convert, reply(Tool::convert, kConvert));
    EXPECT_EQ(none.unsigned_exec.count, 0u);
    EXPECT_EQ(none.unsigned_exec.refused, 0u);
    EXPECT_EQ(hui::ps5cc::unsigned_names(none.unsigned_exec), "");

    const Plan p = hui::ps5cc::parse_plan(
        Tool::convert,
        reply(
            Tool::convert,
            R"({"ok":true,"title_id":"PPSA01325","name":"X","kind":"folder","ops":["ffpfsc"],"targets":[],
                  "unsigned_exec":{"count":6,"refused":1,"capped":false,"bytes":148000000,
                  "files":["eboot.bin","sce_module/a.prx","sce_module/b.prx","fakelib/c.sprx","d.sprx","e.sprx","f.sprx","g.sprx"]}})"));
    ASSERT_TRUE(p.ok);
    EXPECT_EQ(p.unsigned_exec.count, 6u);
    EXPECT_EQ(p.unsigned_exec.refused, 1u);
    EXPECT_EQ(p.unsigned_exec.files.size(), 8u);
    // four names, then "…" when there are more executables than named
    EXPECT_EQ(hui::ps5cc::unsigned_names(p.unsigned_exec),
              "eboot.bin, sce_module/a.prx, sce_module/b.prx, fakelib/c.sprx, …");
    Plan few = p;
    few.unsigned_exec.count = 4;
    EXPECT_EQ(hui::ps5cc::unsigned_names(few.unsigned_exec),
              "eboot.bin, sce_module/a.prx, sce_module/b.prx, fakelib/c.sprx");
    // only executables that cannot be signed: no names, no "…"
    Plan odd;
    odd.unsigned_exec.refused = 2;
    EXPECT_EQ(hui::ps5cc::unsigned_names(odd.unsigned_exec), "");
}

constexpr const char *kStorage = R"({"ok":true,"op":"move","title_id":"PPSA01862",
  "source":"/mnt/usb0/homebrew/PPSA01862.ffpfs","source_dir":"/mnt/usb0/homebrew","source_type":"image",
  "image_type":"pfs","size_bytes":22000000000,"running":false,"destinations":[
  {"path":"/mnt/usb0/homebrew","drive":"USB-Laufwerk 1","fs":"exfatfs","free_bytes":1,"exists":true,"here":true,
   "enough_space":true,"fat32_too_big":false,"target":"/mnt/usb0/homebrew/PPSA01862.ffpfs","target_exists":true},
  {"path":"/mnt/ext0/homebrew","drive":"M.2-Laufwerk","fs":"exfatfs","free_bytes":640000000000,"exists":true,
   "here":false,"enough_space":true,"fat32_too_big":false,"target":"/mnt/ext0/homebrew/PPSA01862.ffpfs",
   "target_exists":false},
  {"path":"/data/homebrew","drive":"Interne SSD","fs":"ufs","free_bytes":1000,"exists":false,"here":false,
   "enough_space":false,"fat32_too_big":false,"target":"/data/homebrew/PPSA01862.ffpfs","target_exists":false}]})";

TEST(Ps5ccPlans, MoveAndUnpackRules)
{
    const Plan move = hui::ps5cc::parse_plan(Tool::move, reply(Tool::move, kStorage));
    ASSERT_EQ(move.drives.size(), 3u);
    EXPECT_EQ(move.drives[1].mount, "/mnt/ext0/homebrew");
    EXPECT_EQ(move.drives[1].drive, "M.2-Laufwerk");
    PlanChoice c = hui::ps5cc::first_choice(move, nullptr);
    EXPECT_EQ(c.drive, 1);
    EXPECT_EQ(hui::ps5cc::drive_blocked(move, c, move.drives[0]), "Hier liegt das Spiel schon");
    EXPECT_EQ(hui::ps5cc::drive_blocked(move, c, move.drives[2]),
              "Zu wenig Platz: Nötig sind mindestens 20,5 GB");
    EXPECT_EQ(hui::ps5cc::target_of(move, c), "/mnt/ext0/homebrew/PPSA01862.ffpfs");
    c.delete_source = true; // only an unpack deletes its source
    EXPECT_EQ(
        hui::ps5cc::start_body(move, c),
        R"({"id":"PPSA01862","op":"move","target":"/mnt/ext0/homebrew","delete_source":false})");

    const Plan unpack = hui::ps5cc::parse_plan(Tool::unpack, reply(Tool::unpack, kStorage));
    EXPECT_EQ(hui::ps5cc::drive_blocked(unpack, c, unpack.drives[0]),
              "Dort gibt es den Ordner PPSA01862 schon");
    EXPECT_EQ(
        hui::ps5cc::start_body(unpack, c),
        R"({"id":"PPSA01862","op":"unpack","target":"/mnt/ext0/homebrew","delete_source":true})");
}

TEST(Ps5ccPlans, ImageUnpackPlanAndInfo)
{
    const char *plan =
        R"({"ok":true,"id":"PPSA03860","name":"Lantern Pass","image":"/mnt/usb0/homebrew/L.ffpfsc",
      "size_bytes":18500000000,"files":900,"largest_bytes":1,"damaged":true,"busy":false,"targets":[
      {"mount":"/mnt/ext0","label":"M.2","fs":"exfatfs","path":"/mnt/ext0/homebrew/PPSA03860","free_bytes":9,
       "exists":false,"enough_space":false,"fat32_too_big":false,"path_too_long":false,"source_here":false}]})";
    const Plan p = hui::ps5cc::parse_plan(Tool::image_unpack, reply(Tool::image_unpack, plan));
    EXPECT_EQ(p.source, "/mnt/usb0/homebrew/L.ffpfsc");
    EXPECT_EQ(hui::ps5cc::run_blocked(p), "Das Abbild ist beschädigt: ein Ordner darin lässt sich "
                                          "nicht lesen. Zuerst „Abbild prüfen“.");
    EXPECT_EQ(hui::ps5cc::drive_blocked(p, PlanChoice{}, p.drives[0]),
              "Nicht genug Platz: nötig sind 17,5 GB.");

    const char *info =
        R"({"ok":true,"id":"PPSA03860","name":"Lantern Pass","format":"ffpfsc","image_bytes":5,
      "can_check":true,"can_unpack":true,"repair":{"state":"fixable","declared":100,"actual":120},
      "last_check":{"when":1792800000,"clean":false,"files":3,"bad_files":1,"container":"Block 7 defekt.",
                    "bad":[{"path":"data/a.bin","offset":4096}]}})";
    const Plan repair = hui::ps5cc::parse_plan(Tool::image_repair, reply(Tool::image_repair, info));
    EXPECT_EQ(repair.repair_state, "fixable");
    EXPECT_EQ(repair.repair_actual, 120u);
    EXPECT_TRUE(hui::ps5cc::ready(repair, PlanChoice{}));
    EXPECT_EQ(hui::ps5cc::start_body(repair, PlanChoice{}),
              R"({"kind":"repair","id":"PPSA03860","target":""})");
    const Plan check = hui::ps5cc::parse_plan(Tool::image_check, reply(Tool::image_check, info));
    EXPECT_TRUE(check.checked);
    EXPECT_FALSE(check.check_clean);
    ASSERT_EQ(check.check_bad.size(), 1u);
    EXPECT_EQ(check.check_bad[0], "data/a.bin");
}

TEST(Ps5ccPlans, RepairRefusesWhatIsFine)
{
    const Plan p = hui::ps5cc::parse_plan(
        Tool::image_repair,
        reply(Tool::image_repair, R"({"id":"X","format":"ffpfsc","repair":{"state":"fine"}})"));
    EXPECT_EQ(hui::ps5cc::run_blocked(p), "Nichts zu reparieren: Die Größe der Datei stimmt.");
    EXPECT_FALSE(hui::ps5cc::ready(p, PlanChoice{}));
}

TEST(Ps5ccPlans, DeletePlanCarriesItsToken)
{
    const char *json =
        R"({"ok":true,"kind":"smp","id":"PPSA01325","name":"ASTRO BOT","path":"/mnt/usb0/x.ffpkg",
      "version":"01.008.000","size_bytes":31200000000,"items":["Die Abbilddatei","Der Eintrag"],"keeps":"",
      "can_delete":true,"confirm":"4f9c2a17"})";
    const Plan p = hui::ps5cc::parse_plan(Tool::erase, reply(Tool::erase, json));
    ASSERT_EQ(p.items.size(), 2u);
    EXPECT_EQ(p.kind, "smp");
    EXPECT_TRUE(hui::ps5cc::ready(p, PlanChoice{}));
    EXPECT_EQ(hui::ps5cc::start_body(p, PlanChoice{}),
              R"({"kind":"game","id":"PPSA01325","confirm":"4f9c2a17"})");

    const Plan no = hui::ps5cc::parse_plan(
        Tool::erase,
        reply(
            Tool::erase,
            R"({"id":"X","can_delete":false,"why":"Das Spiel läuft gerade. Bitte erst beenden.","confirm":""})"));
    EXPECT_EQ(hui::ps5cc::run_blocked(no), "Das Spiel läuft gerade. Bitte erst beenden.");
    EXPECT_FALSE(hui::ps5cc::ready(no, PlanChoice{}));
}

TEST(Ps5ccPlans, AFailedReplyKeepsTheMessage)
{
    PlanReply r;
    r.tool = Tool::copy;
    r.ok = false;
    r.error = "Das Spiel ist nicht in der Liste.";
    const Plan p = hui::ps5cc::parse_plan(Tool::copy, r);
    EXPECT_FALSE(p.ok);
    EXPECT_EQ(hui::ps5cc::run_blocked(p), "Das Spiel ist nicht in der Liste.");

    r.ok = true;
    r.json = "{nicht json";
    EXPECT_EQ(hui::ps5cc::parse_plan(Tool::copy, r).error, "Die Antwort der App ist nicht lesbar.");
}

TEST(Ps5ccPlans, TheMenuShowsWhatTheGameAllows)
{
    Game installed;
    installed.format = "pkg";
    installed.path = "/user/app/X";
    ASSERT_EQ(hui::ps5cc::tools_for(installed).size(), 1u);
    EXPECT_EQ(hui::ps5cc::tools_for(installed)[0], Tool::erase);

    Game folder;
    folder.format = "folder";
    folder.path = "/mnt/usb0/homebrew/X";
    folder.can_copy = folder.can_convert = folder.can_move = true;
    const std::vector<Tool> f = hui::ps5cc::tools_for(folder);
    ASSERT_EQ(f.size(), 4u);
    EXPECT_EQ(f[0], Tool::copy);
    EXPECT_EQ(f[3], Tool::erase);

    Game image;
    image.format = "ffpfsc";
    image.path = "/mnt/usb0/homebrew/X.ffpfsc";
    image.can_copy = image.can_unpack = true;
    const std::vector<Tool> i = hui::ps5cc::tools_for(image);
    const std::vector<Tool> want = {Tool::copy,        Tool::unpack,       Tool::image_unpack,
                                    Tool::image_check, Tool::image_repair, Tool::erase};
    EXPECT_EQ(i, want);
    EXPECT_EQ(hui::ps5cc::job_of(Tool::unpack), hui::ps5cc::JobKind::storage);
    EXPECT_EQ(hui::ps5cc::job_of(Tool::erase), hui::ps5cc::JobKind::deletion);
}

} // namespace
