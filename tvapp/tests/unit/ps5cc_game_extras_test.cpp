// ps5cc - Tests of the game extras window: the rest of a packing that was cut off.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ps5cc/game_extras.hpp"
#include "ps5cc_spy_source.hpp"
#include "ui/theme.hpp"

#include <gtest/gtest.h>

#include <string>

namespace
{

using hui::Action;
using hui::Direction;
using namespace hui::ps5cc;
using hui::ps5cc::testing::SpySource;

struct Window
{
    Window()
    {
        extras.init(hui::ui::themes()[0]);
        spy.hold = {"extras_post", "extras_open", "extras_versions", "extras_lz4_plan"};
        data = spy.now();
        game.id = "PPSA00030";
        game.name = "Testspiel";
    }
    void open(const std::string &lz4)
    {
        extras.open_game(game, feedback);
        data.extras = ExtrasState{};
        data.extras.id = game.id;
        data.extras.seq = 1;
        data.extras.lz4 = lz4;
        extras.absorb(data);
        run(0.5f);
    }
    void run(float seconds)
    {
        for (int i = 0, n = static_cast<int>(seconds * 60.0f); i < n; ++i)
            extras.update(1.0f / 60.0f);
    }
    void press(Action action)
    {
        hui::InputFrame input;
        input.connected = true;
        input.pressed = input.held = hui::action_bit(action);
        extras.handle(input, feedback);
        run(0.3f);
    }
    void nav(Direction direction)
    {
        hui::InputFrame input;
        input.connected = true;
        input.nav = direction;
        extras.handle(input, feedback);
        run(0.2f);
    }

    SpySource spy;
    GameExtras extras;
    Game game;
    Snapshot data;
    hui::ui::Feedback feedback;
};

std::string packed(const char *kind, bool left)
{
    return std::string(
               R"({"ok":true,"packed":true,"can":true,"free_bytes":900000000000,"pack":{"kind":")") +
           kind +
           R"(","logical_bytes":1000,"stored_bytes":500,"unpack_need":2000,"originals_left":)" +
           (left ? "true" : "false") + "}}";
}

// Goes down `row` rows, presses X, then takes the second button of a question (or the first).
std::string answer(const std::string &lz4, int row, bool yes)
{
    Window w;
    w.open(lz4);
    for (int i = 0; i < row; ++i)
        w.nav(Direction::down);
    w.press(Action::confirm);
    if (yes)
        w.nav(Direction::right);
    w.press(Action::confirm);
    return w.spy.last("extras_post");
}

} // namespace

// The row is there only while originals of a cut-off packing are; nothing goes before the question
// is answered with "Löschen"; a zstd set says that its programs are to be signed as well.
TEST(GameExtras, TheOriginalsGoOnlyAfterTheQuestion)
{
    for (const char *kind : {"lz4", "zstd"})
    {
        const std::string want =
            std::string("extras_post|library/lz4|{\"id\":\"PPSA00030\",") +
            "\"kind\":\"finish\",\"sign\":" + (std::string(kind) == "zstd" ? "true" : "false") +
            "}";
        int found = -1;
        for (int row = 0; row < 16 && found < 0; ++row)
            if (answer(packed(kind, true), row, true) == want)
                found = row;
        ASSERT_GE(found, 0) << kind;
        EXPECT_EQ(answer(packed(kind, true), found, false).find("finish"), std::string::npos);
        for (int row = 0; row < 16; ++row)
            EXPECT_EQ(answer(packed(kind, false), row, true).find("finish"), std::string::npos)
                << row;
    }
}

// A game without an index: the packing builds it by itself, so the row must not ask for it (seen at
// a console, 26.12.2026). Every other reason stays the console's own sentence.
TEST(GameExtras, AMissingIndexIsBuiltByThePackingAndNotAskedFor)
{
    const std::string missing =
        R"({"ok":true,"valid":false,"error":"Der AMPR-Index (ampr_emu.index) fehlt: Bitte zuerst bauen."})";
    const std::string other = R"({"ok":true,"valid":false,"error":"Anderer Grund."})";
    const std::string without = R"({"ok":true,"can":true,"has_index":false,"packed":false})";
    const std::string with = R"({"ok":true,"can":true,"has_index":true,"packed":false})";
    const std::string builds = "Der AMPR-Index des Spiels wird zuerst gebaut.";
    EXPECT_EQ(lz4_plan_text(missing, without), builds);
    EXPECT_EQ(lz4_plan_text(other, with), "Anderer Grund.");
    EXPECT_EQ(lz4_plan_text(other, ""), "Anderer Grund.");
    EXPECT_EQ(lz4_plan_text(other, R"({"ok":true,"can":false,"why":"x"})"), "Anderer Grund.");
    EXPECT_EQ(lz4_plan_text("", without), "Wird berechnet …");
    const std::string ready = lz4_plan_text(
        R"({"ok":true,"valid":true,"pack_files":79,"pack_bytes":883712416,"est_s":15})", with);
    EXPECT_EQ(ready.rfind("79 Dateien (", 0), 0u) << ready;
}
