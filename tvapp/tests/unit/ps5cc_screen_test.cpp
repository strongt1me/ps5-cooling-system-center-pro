// ps5cc - Tests of the screen itself with a source a test can steer: which game the X button starts
// after the list was rebuilt, and what a game switch does when the console answers twice.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later

#include "concept_fixture.hpp"
#include "concepts/concepts.hpp"
#include "ps5cc_spy_source.hpp"

#include <memory>
#include <string>
#include <vector>

namespace
{

using hui::Action;
using hui::Direction;
using hui::ps5cc::Game;
using hui::ps5cc::Notice;
using hui::ps5cc::Snapshot;
using hui::ps5cc::testing::SpySource;

class Ps5ccScreen : public hui::testing::ConceptFixture
{
  protected:
    // One of the invented games under another id and name: everything else (it can be started,
    // where it lies) stays as the screen knows it.
    Game game(const char *id, const char *name)
    {
        Game g = pattern_;
        g.id = id;
        g.name = name;
        return g;
    }

    // The screen on its page "Spiele" with the focus in the list of games, told this list and this
    // running game ("" for none).
    std::unique_ptr<hui::app::Concept> open_games()
    {
        const Snapshot first = spy_.now();
        EXPECT_GE(first.games.size(), 3u);
        if (first.games.size() >= 3)
            pattern_ = first.games[2];
        spy_.change = [this](Snapshot &d)
        {
            // the invented source is one for all tests: one before this may have left it without
            // its connection
            d.link = hui::ps5cc::Link::online;
            d.link_detail.clear();
            d.status.valid = true;
            d.status.game_id = running_;
            d.status.game_name = running_.empty() ? std::string() : std::string("Läuft");
            if (!games_.empty())
            {
                d.games = games_;
                d.games_loaded = true;
            }
        };
        std::unique_ptr<hui::app::Concept> design = hui::concepts::make_ps5cc(context_);
        design->enter();
        send(*design, idle(), 1.5f);
        send(*design, press(Action::page_next), 1.0f);
        return design;
    }

    void tell(hui::app::Concept &design, float seconds = 0.4f)
    {
        spy_.touch();
        send(design, idle(), seconds);
    }

    SpySource spy_;
    Game pattern_;
    std::vector<Game> games_;
    std::string running_;
};

// Two entries with the same name (the PS4 and the PS5 version, an original and its copy): after the
// list was rebuilt the focus is on the game it was on, and X starts that one (audit 04.12.2026: it
// went to the first of the two).
TEST_F(Ps5ccScreen, FocusStaysOnTheGameNotOnItsName)
{
    spy_.hold = {"launch"};
    const std::unique_ptr<hui::app::Concept> design = open_games();
    games_ = {game("PPSA00010", "Alpha"), game("PPSA00011", "Beta"), game("CUSA00020", "Twin"),
              game("PPSA00012", "Gamma"), game("PPSA00020", "Twin"), game("PPSA00013", "Delta")};
    tell(*design);
    for (int i = 0; i < 4; ++i)
        send(*design, nav(Direction::down), 0.2f);
    send(*design, press(Action::confirm), 0.2f);
    ASSERT_EQ(spy_.last("launch"), "launch|PPSA00020"); // the fifth row
    // a game appears above: the first "Twin" is now where the focus was, the marked one a row lower
    games_.insert(games_.begin(), game("PPSA00001", "Aaa"));
    tell(*design);
    send(*design, press(Action::confirm), 0.2f);
    EXPECT_EQ(spy_.last("launch"), "launch|PPSA00020");
    // one goes above: again the marked one, now a row higher than the other "Twin" was
    games_.erase(games_.begin(), games_.begin() + 2);
    tell(*design);
    send(*design, press(Action::confirm), 0.2f);
    EXPECT_EQ(spy_.last("launch"), "launch|PPSA00020");
    EXPECT_EQ(spy_.count("launch"), 3);
    expect_drawable(*design);
}

// A start while another game runs: that one is closed once, the new one started when the status no
// longer names it. Says the console "another game runs" a second time for the same pair (the game
// is still there, behind this app), nothing is closed or announced again and the start is tried
// again a little later, not at once (audit 04.12.2026).
TEST_F(Ps5ccScreen, GameSwitchClosesOnceAndRetriesLater)
{
    spy_.hold = {"launch", "close_game", "quit_app"};
    running_ = "PPSA00010";
    const std::unique_ptr<hui::app::Concept> design = open_games();
    Notice n;
    n.kind = Notice::Kind::other_running;
    n.running_id = "PPSA00010";
    n.running_name = "Alpha";
    n.target_id = "PPSA00011";
    n.target_name = "Beta";
    spy_.notices.push_back(n);
    send(*design, idle(), 0.5f);
    EXPECT_EQ(spy_.count("close_game"), 1);
    EXPECT_EQ(spy_.last("close_game"), "close_game|PPSA00010");
    EXPECT_EQ(spy_.count("launch"), 0); // the status still names the game that is closing
    running_.clear();
    tell(*design, 0.3f);
    ASSERT_EQ(spy_.count("launch"), 1);
    EXPECT_EQ(spy_.last("launch"), "launch|PPSA00011");
    // the same answer again
    spy_.notices.push_back(n);
    send(*design, idle(), 1.0f);
    EXPECT_EQ(spy_.count("close_game"), 1);
    EXPECT_EQ(spy_.count("launch"), 1);
    send(*design, idle(), 1.6f);
    EXPECT_EQ(spy_.count("launch"), 2);
    EXPECT_EQ(spy_.last("launch"), "launch|PPSA00011");
    // and no more after that by itself
    send(*design, idle(), 5.0f);
    EXPECT_EQ(spy_.count("launch"), 2);
    EXPECT_EQ(spy_.count("close_game"), 1);
    // another pair is a new switch
    n.running_id = "PPSA00012";
    n.running_name = "Gamma";
    running_ = "PPSA00012";
    spy_.notices.push_back(n);
    tell(*design, 0.5f);
    EXPECT_EQ(spy_.count("close_game"), 2);
    EXPECT_EQ(spy_.last("close_game"), "close_game|PPSA00012");
    expect_drawable(*design);
}

} // namespace
