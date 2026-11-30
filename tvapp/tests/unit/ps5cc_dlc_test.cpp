// ps5cc - Tests for the DLC packages of a conversion (format FPKG, Dump Forge 0.6.1, 30.11.2026):
// the plan's list, the request body, the step of the job, the queue entry.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ps5cc/plans.hpp"

#include <gtest/gtest.h>

namespace
{

using hui::ps5cc::Job;
using hui::ps5cc::Plan;
using hui::ps5cc::PlanChoice;
using hui::ps5cc::PlanReply;
using hui::ps5cc::Tool;

PlanReply reply(const char *json)
{
    PlanReply r;
    r.tool = Tool::convert;
    r.id = "PPSA01325";
    r.ok = true;
    r.json = json;
    return r;
}

// gameconvert.c's answer, shortened: a PS5 folder with three DLC (one without a content id is left
// out)
constexpr const char *kPlan = R"({"ok":true,"title_id":"PPSA01325","name":"ASTRO BOT",
  "source":"/data/homebrew/PPSA01325","kind":"folder","ps4":false,"stem":"PPSA01325","raw_bytes":31200000000,
  "files":2312,"ops":["ffpfsc","fpkg"],"running":false,"busy":false,"other_busy":false,
  "dlc":[{"content_id":"EP9000-PPSA01325_00-BONUSLEVELS00001","name":"Bonus-Level-Paket","section":"PSAC","data":true,"bytes":2576980378},
         {"content_id":"","name":"kaputt"},
         {"content_id":"EP9000-PPSA01325_00-SOUNDTRACK000003","name":"","section":"PSAL","data":false,"bytes":0,
          "blocked":"Dump Forge 0.6.1 baut ein DLC nur mit Lizenz bei diesem Spiel nicht."}],
  "targets":[{"mount":"/mnt/ext0","label":"M.2-Laufwerk","fs":"exfatfs","free_bytes":640000000000,"source_here":false,
   "fat32_too_big":false,"enough_space":true,
   "kraken":{"dir":"/mnt/ext0/Kraken-Games","fpkg":{"path":"/mnt/ext0/Kraken-Games/PPSA01325.pkg","exists":false}}}]})";

TEST(Ps5ccDlc, PlanListsTheDlcWithAContentId)
{
    const Plan p = hui::ps5cc::parse_plan(Tool::convert, reply(kPlan));
    ASSERT_TRUE(p.ok);
    ASSERT_EQ(p.dlc.size(), 2u);
    EXPECT_EQ(p.dlc[0].content_id, "EP9000-PPSA01325_00-BONUSLEVELS00001");
    EXPECT_EQ(p.dlc[0].name, "Bonus-Level-Paket");
    EXPECT_TRUE(p.dlc[0].data);
    EXPECT_EQ(p.dlc[0].bytes, 2576980378u);
    EXPECT_EQ(p.dlc[1].section, "PSAL");
    EXPECT_FALSE(p.dlc[1].data);
    EXPECT_TRUE(p.dlc[0].blocked.empty());
    EXPECT_EQ(p.dlc[1].blocked,
              "Dump Forge 0.6.1 baut ein DLC nur mit Lizenz bei diesem Spiel nicht.");
    EXPECT_TRUE(p.dlc_note.empty());
}

TEST(Ps5ccDlc, PlanOfAPackedGameSaysWhy)
{
    const Plan p = hui::ps5cc::parse_plan(
        Tool::convert,
        reply(
            R"({"ok":true,"title_id":"PPSA01325","name":"X","source":"/data/homebrew/PPSA01325","kind":"folder",
                  "ops":["fpkg"],"dlc_note":"Die dlc_emu.ini nennt 2 DLC, aber das Spiel liegt in AMPR-Packs.","targets":[]})"));
    EXPECT_TRUE(p.dlc.empty());
    EXPECT_EQ(p.dlc_note, "Die dlc_emu.ini nennt 2 DLC, aber das Spiel liegt in AMPR-Packs.");
}

TEST(Ps5ccDlc, BodyCarriesTheChosenDlcOnlyWithTheFormatFpkg)
{
    const Plan p = hui::ps5cc::parse_plan(Tool::convert, reply(kPlan));
    PlanChoice c;
    c.mode = 2; // Kraken Mount
    c.op = hui::ps5cc::kOpFpkg;
    c.drive = 0;
    const std::string none = hui::ps5cc::start_body(p, c);
    EXPECT_EQ(none.find("\"dlc\""), std::string::npos) << none;
    c.dlc = {"EP9000-PPSA01325_00-SOUNDTRACK000003"};
    const std::string one = hui::ps5cc::start_body(p, c);
    EXPECT_NE(one.find(R"("dlc":["EP9000-PPSA01325_00-SOUNDTRACK000003"])"), std::string::npos)
        << one;
    // the queue sends the same
    EXPECT_NE(
        hui::ps5cc::queue_add_body(p, c).find(R"("dlc":["EP9000-PPSA01325_00-SOUNDTRACK000003"])"),
        std::string::npos);
    // another format: the DLC stay home, whatever was ticked before
    c.op = 0;
    EXPECT_EQ(hui::ps5cc::start_body(p, c).find("\"dlc\""), std::string::npos);
}

TEST(Ps5ccDlc, TheConsolesDlcStepCountsPackages)
{
    // the console sends the DLC packages as a fifth step "dlc" (gameconvert.c, 30.11.2026); its
    // words are the packages, not the time
    Job job;
    job.op = "fpkg";
    hui::ps5cc::JobStage s;
    s.id = "rename";
    s.state = "done";
    s.ms = 3000.0;
    job.stages.push_back(s);
    s.id = "dlc";
    s.state = "todo";
    s.ms = 0.0;
    job.stages.push_back(s);
    job.dlc_total = 3;
    job.dlc_state = "waiting";
    auto t = hui::ps5cc::stage_texts(job);
    ASSERT_EQ(t.size(), 2u);
    EXPECT_EQ(t[0].label, "Umbenennen");
    EXPECT_EQ(t[1].label, "DLC-Pakete");
    EXPECT_EQ(t[1].detail, "noch offen");
    job.stages[1].state = "now";
    job.dlc_state = "running";
    job.dlc_done = 1;
    t = hui::ps5cc::stage_texts(job);
    EXPECT_EQ(t[1].state, "now");
    EXPECT_EQ(t[1].detail, "2 von 3");
    job.stages[1].state = "stopped";
    job.dlc_state = "failed";
    job.dlc_built = 2;
    t = hui::ps5cc::stage_texts(job);
    EXPECT_EQ(t[1].state, "stopped");
    EXPECT_EQ(t[1].detail, "2 von 3 gebaut");
    job.stages[1].state = "done";
    job.dlc_state = "done";
    job.dlc_built = 3;
    t = hui::ps5cc::stage_texts(job);
    EXPECT_EQ(t[1].state, "done");
    EXPECT_EQ(t[1].detail, "3 gebaut");
    // only one step runs at a time: rename ended where the DLC began
    int now = 0;
    job.stages[1].state = "now";
    for (const auto &x : hui::ps5cc::stage_texts(job))
        now += x.state == "now" ? 1 : 0;
    EXPECT_EQ(now, 1);
}

TEST(Ps5ccDlc, TheQueueEntrySaysHowMany)
{
    const auto q = hui::ps5cc::parse_queue(
        R"({"ok":true,"running":true,"running_id":4,"items":[
          {"qid":4,"id":"PPSA01325","name":"ASTRO BOT","op":"fpkg","mode":"kraken","mount":"/mnt/ext0",
           "target":"/mnt/ext0/Kraken-Games/PPSA01325.pkg","state":"running","dlc":2}]})");
    ASSERT_EQ(q.items.size(), 1u);
    EXPECT_EQ(q.items[0].dlc, 2);
}

} // namespace
