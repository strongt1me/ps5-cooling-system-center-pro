// ps5cc - The game extras (Spiele → Bibliothek → Quadrat-Taste → Extras) and the library tools.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later
//
// As the web app's per-game window "LZ4-Asset-Packs & APR-EMU": the AMPR index, APR-EMU and PlayGo
// in the game, the plugins, LZ4 packs and the optimisation by recording, each with the console's
// own state and refusals. And the library's duplicate images and its cover cache. Every action
// fires at once; jobs run on the console and the window may be closed while they do.

#pragma once

#include "core/input.hpp"
#include "core/tween.hpp"
#include "ps5cc/data.hpp"
#include "ps5cc/delete_ask.hpp"
#include "ui/components.hpp"

#include <functional>
#include <string>
#include <vector>

namespace hui::ps5cc
{

// The "Plan" row of the packing view, from the console's plan and its LZ4 answer for the game.
std::string lz4_plan_text(const std::string &plan_json, const std::string &lz4_json);

class GameExtras
{
  public:
    void init(const ui::Theme &theme);
    void open_game(const Game &game, ui::Feedback &feedback);
    void open_library(ui::Feedback &feedback);
    void absorb(const Snapshot &data);
    bool modal() const;
    bool visible() const;
    void handle(const InputFrame &input, ui::Feedback &feedback);
    void update(float dt);
    void draw_overlay(ui::Canvas &canvas) const;

    // A notice for the screen's toasts (the advice after AMPR EMU NG went into a game).
    std::function<void(ui::StatusKind, const std::string &, const std::string &)> toast;

  private:
    enum View
    {
        kClosed,
        kMain,
        kVersions,
        kLz4,
        kLibrary,
    };

    void build();
    void build_main();
    void build_versions();
    void build_lz4();
    void build_library();
    void activate(int id, ui::Feedback &feedback);
    void close(ui::Feedback &feedback);
    void leave_main(View view);
    int version_row() const;
    void ask_plan();
    void ask_switch(ui::Feedback &feedback); // "ShadowMountPlus umstellen?"
    void apply_version(const std::string &name);
    std::string plan_text() const;
    // The unsigned executables of the game and what packing does with them (into a copy: FSELF).
    std::string sign_text() const;
    bool has_unsigned() const; // the plan names unsigned executables
    void refresh_sign();       // the row and the switch follow the plan and the choices
    std::string side_text() const;
    std::string job_line(float *fraction) const;
    bool image_job_active() const;
    int tz_ = 0; // minutes east of UTC for the dates

    ui::Theme theme_;
    ui::Form form_;
    tween::Spring shown_;
    View view_ = kClosed;
    Game game_;
    ExtrasState extras_;
    ExtrasVersions versions_;
    ExtrasLz4Plan plan_;
    LibraryTools library_;
    std::string lib_; // ampr or playgo, for the versions view
    bool place_backport_ =
        false; // the file goes to the backport folder (the choice "Ablage", images only)
    std::vector<std::string> version_names_;
    int version_here_ = -1;       // the one in the game, an index into version_names_
    bool versions_fresh_ = false; // the list was asked for and has not been shown yet
    int main_focus_ = 0;          // the row of the first page that led to the versions or packing
    float main_scroll_ = 0.0f;
    std::vector<bool> version_ng_; // and whether each is a build of AMPR EMU NG
    bool smp_update_on_ =
        false; // ShadowMountPlus replaces the fakelib files at the start of a game
    std::string smp_key_ = "update_emulators"; // the line of its config.ini the app changes (from
                                               // the app: by the file's format)
    std::string smp_format_;                   // "none", "flat" or "v2": what that config.ini is in
    bool smp_asked_ =
        true; // the person said which version of ShadowMountPlus runs (smp_version is not empty)
    ui::Dialog ask_;         // "ShadowMountPlus umstellen?" before an NG version goes in
    ui::Dialog ask_version_; // "Welche Version von ShadowMountPlus nutzt du?", once, before that
    DeleteAsk finish_ask_;   // "Originale entfernen?" after a packing that was cut off
    std::string pending_version_; // the version that waits for the answer
    bool zstd_ = false;           // the pack settings are for zstd packs (AMPR EMU NG), not LZ4
    std::vector<std::string> profile_ids_; // the choices of the LZ4 mode, "" = automatic
    std::vector<std::string> paths_;       // the duplicate images, by row
    std::vector<bool> aside_;              // and whether each is set aside
    std::string key_;
    std::string warned_; // the job whose advice was shown already
    float clock_ = 0.0f;
};

} // namespace hui::ps5cc
