// ps5cc - The Settings page: how the fan is regulated, warnings, the light bar, game profiles,
// the night mode and the fan self-test.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ps5cc/delete_ask.hpp"
#include "ps5cc/look.hpp"
#include "ps5cc/pages.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace hui::ps5cc
{

namespace
{

using gfx::Color;
using gfx::Rect;

enum Row
{
    kMode = 1,
    kProfile,
    kSafety,
    kNight,
    kNightStart,
    kNightEnd,
    kNightTarget,
    kSelfTest,
    kWarnCpu,
    kWarnCountdown,
    kLightbar,
    kLightWarn,
    kLightHot,
    kFanCap,
    kWarnFollows,
    kBgPause,
    kUpdateCheck,
    kUpdateNow,
    kMicStatus,
    kReapply,
    kRetention,
    kOverheat,
    kOhFastC,
    kOhFastS,
    kOhSlowC,
    kOhSlowMin,
    kRuleSave,
    kRuleNone,
    kRuleBase = 100,    // + index of the kept game profile
    kSuggestBase = 200, // + index of the suggestion shown
};

const char *profile_word(const std::string &profile)
{
    if (profile == "cool")
        return "Kühl";
    if (profile == "balanced")
        return "Ausgewogen";
    return "Leise";
}

// "a → b" for the effect of a kept profile; "–" where a side has nothing
std::string pair(int a, int b, const char *unit)
{
    if (a < 0 || b < 0)
        return "–";
    return std::to_string(a) + " → " + std::to_string(b) + unit;
}

std::string single(int v, const char *unit)
{
    return v < 0 ? "–" : std::to_string(v) + unit;
}

// Everything a row or the right card shows of a game's answer: a change of any of it redraws them.
std::string suggestion_key(const CoolSuggestion &s)
{
    const auto stats = [](const CoolStats &c)
    {
        return std::to_string(c.n) + "," + std::to_string(c.over_min_h) + "," +
               std::to_string(c.jumps_h) + "," + std::to_string(c.hot_c) + "," +
               std::to_string(c.fan_avg);
    };
    return s.id + ":" + s.name + ":" + s.state + ":" + s.kind + ":" + s.profile + ":" +
           std::to_string(s.target_c) + (s.hidden ? ":h:" : "::") + std::to_string(s.n) + ":" +
           std::to_string(s.over_n) + ":" + std::to_string(s.warn_n) + ":" + stats(s.now) + ":" +
           stats(s.before) + ":" + stats(s.after);
}

constexpr float kSaveDelay = 0.6f;
constexpr const char *kProfiles[] = {"comfort", "balanced", "cool"};

int profile_index(const std::string &profile)
{
    for (int i = 0; i < 3; ++i)
    {
        if (profile == kProfiles[i])
            return i;
    }
    return 0;
}

bool testing(const SelfTest &t)
{
    return t.state == "running" || t.state == "requested";
}

std::string verdict_text(const SelfTest &t)
{
    if (t.state == "requested")
        return "Wird gestartet …";
    if (t.state == "running")
        return "Läuft …";
    if (t.verdict == "responds")
        return "Der Lüfter reagiert.";
    if (t.verdict == "no_response")
        return "Der Lüfter reagiert nicht.";
    if (t.verdict == "aborted")
        return "Abgebrochen";
    if (t.verdict == "not_possible")
        return "Gerade nicht möglich";
    return "Noch nicht ausgeführt";
}

Color verdict_color(const SelfTest &t)
{
    if (testing(t))
        return kBlue;
    if (t.verdict == "responds")
        return kGood;
    if (t.verdict == "no_response")
        return kCritical;
    if (t.verdict == "aborted" || t.verdict == "not_possible")
        return kWarning;
    return kMuted;
}

class SettingsPage final : public Page
{
  public:
    void init(const ui::Theme &theme) override
    {
        theme_ = theme;
        form_.style.theme = theme;
        form_.style.panel = true;
        form_.style.on_page = false;
        form_.style.on_text = "An";
        form_.style.off_text = "Aus";
        form_.style.label_ratio = 0.42f;
        form_.style.control_width = 360.0f;
        // "365 dagar" / "365 giorni" (Kühlleistung aufbewahren) need about 120 px at 24 px
        form_.style.number_width = 128.0f;
        form_.set_bounds({kLeftX, kTop + 10.0f, kLeftW, kBottom - kTop - 10.0f});
        build(Config{});

        info_.style.theme = theme;
        info_.style.panel = false;
        info_.style.label_size = 20.0f;
        info_.style.value_size = 22.0f;
        info_.style.row_height = 42.0f;
        info_.style.max_lines = 1;
        info_.set_bounds({kRightX + 30.0f, kTop + 200.0f, kRightW - 60.0f, 220.0f});

        game_info_.style = info_.style;
        // the values are short ("16 → 4 Min./Std."), the labels are not in every language
        // ("Самая высокая температура" was cut at 0.4)
        game_info_.style.label_share = 0.55f;
        game_info_.set_bounds({kRightX + 30.0f, kTop + 180.0f, kRightW - 60.0f, 260.0f});
        ask_.init(theme);

        chart_.style.theme = theme;
        chart_.style.readout = false;
        chart_.style.legend = ui::LegendPlacement::none;
        chart_.style.axis.ticks = 4;
        chart_.style.axis.from_zero = true;
        chart_.style.axis.include_high = 100.0f;
        chart_.style.axis.unit = " %";
        chart_.title = "Lüfterdrehzahl";
        chart_.set_active(false);
        chart_.set_bounds(
            {kRightX + 16.0f, kTop + 440.0f, kRightW - 32.0f, kBottom - kTop - 456.0f});
        show_test(SelfTest{});
    }

    void absorb(const Snapshot &data) override
    {
        if (data.config.valid)
            config_ = data.config;
        oh_last_rule_ = data.status.oh_last_rule;
        oh_last_hot_c_ = data.status.oh_last_hot_c;
        // The game profiles change the form's rows: rebuilt only when they or the running game
        // change, and never over an edit not yet saved.
        if (data.config.valid && pending_.empty())
        {
            std::string rules = data.status.game_id + "|" + data.status.game_name + "|" +
                                data.active_rule + "|" + (data.rules_loaded ? "1" : "0");
            for (const GameRule &r : data.game_rules)
                rules += "|" + r.title_id + ":" + r.title_name + ":" + std::to_string(r.target_c) +
                         ":" + r.profile;
            for (const CoolSuggestion &s : data.suggestions)
                rules += "|" + suggestion_key(s);
            if (rules != rules_key_)
            {
                rules_key_ = rules;
                suggestions_ = data.suggestions;
                min_after_ = data.suggest_min_after;
                game_id_ = data.status.game_id;
                game_name_ = data.status.game_name;
                rules_ = data.game_rules;
                active_rule_ = data.active_rule;
                rules_loaded_ = data.rules_loaded;
                const int keep = form_.focus_id();
                build(data.config);
                applied_.clear();
                if (keep >= 0 && form_.row(keep) != nullptr)
                    form_.focus_row(keep);
                else if (keep > kSuggestBase && form_.row(keep - 1) != nullptr)
                    form_.focus_row(keep - 1); // the last suggestion went: the one before it
                else if (keep >= kSuggestBase)
                    // the only suggestion went (kept or hidden): onto the newest profile (the one
                    // just kept shows its effect; its X button asks before anything goes)
                    form_.focus_row(rules_.empty()
                                        ? kRuleSave
                                        : kRuleBase + static_cast<int>(rules_.size()) - 1);
                else if (keep >= kRuleBase)
                    form_.focus_row(rules_.empty()
                                        ? kRuleSave
                                        : kRuleBase + static_cast<int>(rules_.size()) - 1);
            }
        }
        // a save has come back: the form shows what holds now. After a refused one that is the
        // old value - the settings did not change, so their key did not either, and the row kept
        // what was asked for (audit 04.12.2026)
        if (data.config_round != config_round_)
        {
            config_round_ = data.config_round;
            resync_ = true;
        }
        if (data.config.valid && pending_.empty() && resync_)
        {
            resync_ = false;
            applied_.clear();
        }
        if (data.config.valid && pending_.empty())
        {
            const std::string key = config_key(data.config);
            if (key != applied_)
            {
                applied_ = key;
                apply(data.config);
            }
        }
        {
            const SelfUpdate &u = data.selfupdate;
            const std::string key = u.state + "|" + u.latest + "|" + u.current + "|" +
                                    (u.newer ? "n" : "") + (u.checking ? "c" : "") + "|" +
                                    u.check_error + "|" + std::to_string(u.checked_at) + "|" +
                                    std::to_string(u.total > 0.0 ? (int)(u.done * 100.0 / u.total) : -1);
            if (key != update_key_)
            {
                update_key_ = key;
                update_ = u;
                show_update();
            }
        }
        const std::string test_key = data.selftest.state + data.selftest.verdict +
                                     std::to_string(data.selftest.samples.size()) +
                                     std::to_string(data.selftest.elapsed_s);
        if (test_key != test_key_)
        {
            test_key_ = test_key;
            show_test(data.selftest);
        }
    }

    void enter() override
    {
        form_.enter();
        chart_.enter();
    }

    bool modal() const override
    {
        return ask_.is_open();
    }

    void handle(const InputFrame &input, ui::Feedback &feedback) override
    {
        if (ask_.is_open())
        {
            // only "Löschen" in the question removes the profile (every delete asks, 06.11.2026;
            // for game profiles the user's choice of 28.11.2026)
            if (ask_.handle(input, feedback) && !ask_id_.empty())
                source().remove_game_rule(ask_id_);
            return;
        }
        // Square hides the focused suggestion (nothing is deleted, so nothing is asked)
        if (input.is_pressed(Action::west))
        {
            if (const CoolSuggestion *s = suggestion_at(form_.focus_id()); s != nullptr)
            {
                source().hide_suggestion(s->id);
                feedback.play(audio::Cue::select, 1.0f, 0.0f, 0.6f);
                return;
            }
        }
        const ui::Event event = form_.handle(input, feedback);
        if (event == ui::Event::changed)
            changed(form_.changed_id());
        else if (event == ui::Event::activated && form_.changed_id() == kSelfTest)
            source().selftest(!testing(test_));
        else if (event == ui::Event::activated && form_.changed_id() == kUpdateNow)
        {
            // a newer version: the update window (ps5cc.cpp) opens; else a search on GitHub
            if (update_running(update_))
                return;
            source().selfupdate_action(update_.newer ? "ask" : "check");
        }
        else if (event == ui::Event::activated && form_.changed_id() == kRuleSave &&
                 !game_id_.empty())
        {
            // the setting in force now, as the web page's "Aktuelle Einstellung merken"
            GameRule rule;
            rule.title_id = game_id_;
            rule.title_name = game_name_.empty() ? game_id_ : game_name_;
            rule.target_c = config_.target_temp_c;
            rule.profile = config_.profile;
            source().save_game_rule(rule);
        }
        else if (event == ui::Event::activated && form_.changed_id() >= kSuggestBase)
        {
            // the suggested setting becomes the game's profile, as "Übernehmen" on the web page
            if (const CoolSuggestion *s = suggestion_at(form_.changed_id()); s != nullptr)
            {
                GameRule rule;
                rule.title_id = s->id;
                rule.title_name = s->name.empty() ? s->id : s->name;
                rule.target_c = s->target_c;
                rule.profile = s->profile;
                source().save_game_rule(rule);
            }
        }
        else if (event == ui::Event::activated && form_.changed_id() >= kRuleBase)
        {
            // a delete: asked first, with the game and what the profile kept
            const std::size_t index = static_cast<std::size_t>(form_.changed_id() - kRuleBase);
            if (index < rules_.size())
            {
                const GameRule &r = rules_[index];
                ask_id_ = r.title_id;
                ask_.open("Profil löschen?",
                          {DeleteAsk::line(r.title_name.empty() ? r.title_id : r.title_name,
                                           std::to_string(r.target_c) + " °C · " +
                                               profile_word(r.profile))},
                          {}, feedback);
            }
        }
    }

    void update(float dt) override
    {
        form_.update(dt);
        ask_.update(dt);
        info_.update(dt);
        show_game(form_.focus_id());
        game_info_.update(dt);
        chart_.update(dt);
        if (save_in_ > 0.0f)
        {
            save_in_ -= dt;
            if (save_in_ <= 0.0f)
                save();
        }
    }

    void draw(ui::Canvas &canvas) const override
    {
        form_.draw(canvas);

        gfx::DrawList &list = canvas.list;
        const ui::Fonts &fonts = canvas.fonts;
        const Rect card{kRightX, kTop + 10.0f, kRightW, kBottom - kTop - 10.0f};
        ui::Painter paint(list, fonts, theme_);
        paint.panel(card);
        if (const CoolSuggestion *g = game_at(form_.focus_id()); g != nullptr)
        {
            draw_game(canvas, card, *g);
            return;
        }
        if (form_.focus_id() >= kOverheat && form_.focus_id() <= kOhSlowMin)
        {
            draw_overheat(canvas, card);
            return;
        }
        ui::text(list, fonts.semibold, "Lüfter-Selbsttest", card.x + 30.0f, card.y + 50.0f, 26.0f,
                 kInk);
        ui::text(list, fonts.semibold, verdict_text(test_), card.x + 30.0f, card.y + 100.0f, 30.0f,
                 verdict_color(test_));
        std::string why = test_.why;
        if (why.empty())
            why = testing(test_)
                      ? "Die Schwelle steht kurz tief; gemessen wird, ob der Lüfter schneller wird."
                      : "Prüft, ob die Lüftersteuerung wirkt – unabhängig von der Temperatur.";
        float y = card.y + 140.0f;
        int lines = 0;
        for (const std::string &line : fonts.regular.font->wrap(why, 21.0f, card.w - 60.0f))
        {
            if (++lines > 2)
                break;
            ui::text(list, fonts.regular, line, card.x + 30.0f, y, 21.0f, kMuted);
            y += 28.0f;
        }
        info_.draw(canvas);
        if (!test_.samples.empty())
            chart_.draw(canvas);
    }

    void draw_overlay(ui::Canvas &canvas) const override
    {
        ask_.draw(canvas);
    }

    int hints(ui::Hint *out) const override
    {
        out[0] = {ui::Button::dpad, "Auswählen und ändern"};
        if (form_.focus_id() == kSelfTest)
        {
            out[1] = {ui::Button::cross, testing(test_) ? "Test abbrechen" : "Test starten"};
            return 2;
        }
        if (form_.focus_id() == kRuleSave && !game_id_.empty())
        {
            out[1] = {ui::Button::cross, "Für dieses Spiel merken"};
            return 2;
        }
        if (suggestion_at(form_.focus_id()) != nullptr)
        {
            // two, not three: with the shell's own hints a third would run into "Menü"
            out[0] = {ui::Button::cross, "Übernehmen"};
            out[1] = {ui::Button::square, "Ausblenden"};
            return 2;
        }
        if (form_.focus_id() >= kRuleBase)
        {
            out[1] = {ui::Button::cross, "Spielprofil entfernen"};
            return 2;
        }
        return 1;
    }

  private:
    // The suggestion behind a row of the form, or nullptr.
    const CoolSuggestion *suggestion_at(int id) const
    {
        if (id < kSuggestBase)
            return nullptr;
        const std::size_t row = static_cast<std::size_t>(id - kSuggestBase);
        return row < shown_.size() && shown_[row] < suggestions_.size() ? &suggestions_[shown_[row]]
                                                                        : nullptr;
    }

    // What the right card shows for a focused row: a suggestion, or what was measured for a kept
    // profile (when the app has numbers for it). nullptr: the self-test.
    const CoolSuggestion *game_at(int id) const
    {
        if (const CoolSuggestion *s = suggestion_at(id); s != nullptr)
            return s;
        if (id < kRuleBase || id >= kSuggestBase)
            return nullptr;
        const std::size_t index = static_cast<std::size_t>(id - kRuleBase);
        if (index >= rules_.size())
            return nullptr;
        for (const CoolSuggestion &s : suggestions_)
        {
            if (s.id == rules_[index].title_id && s.has_rule)
                return &s;
        }
        return nullptr;
    }

    // The rows of the right card, set only when they change (set_items starts the list's entrance).
    void show_game(int focus)
    {
        const CoolSuggestion *g = game_at(focus);
        const std::string key =
            g == nullptr ? std::string() : suggestion_key(*g) + ":" + std::to_string(min_after_);
        if (key == game_key_)
            return;
        game_key_ = key;
        std::vector<ui::DetailItem> items;
        game_note_.clear();
        if (g == nullptr)
        {
            game_info_.set_items(items);
            return;
        }
        const auto add = [&](const char *label, const std::string &value)
        {
            ui::DetailItem item;
            item.label = label;
            item.value = value;
            items.push_back(std::move(item));
        };
        // green where the kept profile lowered the value (less time above the target, fewer jumps,
        // cooler); the fan speed is not judged: more of it is the price of "Kühl"
        const auto judge = [&](int before, int after)
        {
            if (before >= 0 && after >= 0 && after < before)
                items.back().color = kGood;
        };
        if (!g->has_rule)
        {
            add("Sitzungen", std::to_string(g->n) + " gemessen");
            add("Über dem Ziel", single(g->now.over_min_h, " Min. pro Std."));
            add("Lüftersprünge", single(g->now.jumps_h, " pro Std."));
            add("Heißeste Stelle", single(g->now.hot_c, " °C"));
            if (g->warn_n > 0)
                add("Warnung", // "Temperaturwarnung" ran out of the card in Russian
                    "in " + std::to_string(g->warn_n) + " von " + std::to_string(g->n));
            game_note_ = g->kind == "peaks"
                             ? "„Kühl“ reagiert früher und kräftiger: weniger Zeit über dem Ziel, "
                               "dafür ein etwas lauterer Lüfter."
                             : "„Leise“ ändert die Drehzahl in kleineren Schritten: weniger "
                               "Sprünge, das Ziel bleibt.";
        }
        else
        {
            add("Sitzungen", std::to_string(g->before.n) + " vorher · " +
                                 std::to_string(g->after.n) + " nachher");
            if (g->after.n >= min_after_ && g->before.n >= min_after_)
            {
                add("Über dem Ziel", pair(g->before.over_min_h, g->after.over_min_h, " Min./Std."));
                judge(g->before.over_min_h, g->after.over_min_h);
                add("Lüftersprünge", pair(g->before.jumps_h, g->after.jumps_h, " pro Std."));
                judge(g->before.jumps_h, g->after.jumps_h);
                add("Heißeste Stelle", pair(g->before.hot_c, g->after.hot_c, " °C"));
                judge(g->before.hot_c, g->after.hot_c);
                add("Lüfter Ø", pair(g->before.fan_avg, g->after.fan_avg, " %"));
            }
            else if (g->after.n >= min_after_)
            {
                add("Über dem Ziel", single(g->after.over_min_h, " Min./Std."));
                add("Lüftersprünge", single(g->after.jumps_h, " pro Std."));
                add("Heißeste Stelle", single(g->after.hot_c, " °C"));
                game_note_ = "Zum Vergleich fehlen Sitzungen ohne das Profil.";
            }
            else
                game_note_ = "Wird gemessen: " + std::to_string(g->after.n) + " von " +
                             std::to_string(min_after_) + " Sitzungen mit diesem Profil.";
        }
        game_info_.set_items(items);
    }

    // The right card beside the protection's rows: whether it is on, what it does with the limits
    // now set, and the last time it switched the console off. The sentences are the browser's.
    void draw_overheat(ui::Canvas &canvas, const Rect &card) const
    {
        gfx::DrawList &list = canvas.list;
        const ui::Fonts &fonts = canvas.fonts;
        ui::text(list, fonts.semibold, "Übertemperaturschutz", card.x + 30.0f, card.y + 50.0f,
                 26.0f, kInk);
        const bool on = config_.overheat_shutdown;
        ui::text(list, fonts.semibold, on ? "Eingeschaltet" : "Ausgeschaltet", card.x + 30.0f,
                 card.y + 100.0f, 30.0f, on ? kWarning : kMuted);
        const std::string note =
            on ? "Ein. Schnell: ab " + std::to_string(config_.overheat_fast_c) + " °C für " +
                     std::to_string(config_.overheat_fast_s) + " s. Langsam: ab " +
                     std::to_string(config_.overheat_slow_c) + " °C für " +
                     std::to_string(config_.overheat_slow_min) +
                     " Min., wenn der Lüfter schon voll läuft."
               : "Aus. Die App schaltet die Konsole nie von selbst aus.";
        // the last shutdown is a sentence of its own, so that each one finds its translation
        const std::string last =
            oh_last_rule_ == 0
                ? std::string()
                : "Zuletzt hat der Schutz die Konsole ausgeschaltet: " +
                      std::to_string(oh_last_hot_c_) + " °C (" +
                      (oh_last_rule_ == 2 ? "langsame Regel" : "schnelle Regel") + ").";
        float y = card.y + 150.0f;
        int lines = 0;
        for (const std::string *text : {&note, &last})
        {
            if (text->empty())
                continue;
            for (const std::string &line : fonts.regular.font->wrap(*text, 21.0f, card.w - 60.0f))
            {
                if (++lines > 10)
                    break;
                ui::text(list, fonts.regular, line, card.x + 30.0f, y, 21.0f, kMuted);
                y += 30.0f;
            }
            y += 14.0f;
        }
    }

    void draw_game(ui::Canvas &canvas, const Rect &card, const CoolSuggestion &g) const
    {
        gfx::DrawList &list = canvas.list;
        const ui::Fonts &fonts = canvas.fonts;
        ui::text(list, fonts.semibold, g.has_rule ? "Wirkung des Spielprofils" : "Vorschlag",
                 card.x + 30.0f, card.y + 50.0f, 26.0f, kInk);
        const std::string name = g.name.empty() ? g.id : g.name;
        const auto lines = fonts.semibold.font->wrap(name, 30.0f, card.w - 60.0f);
        ui::text(list, fonts.semibold, lines.empty() ? name : lines.front(), card.x + 30.0f,
                 card.y + 100.0f, 30.0f, kBlue);
        const std::string what =
            g.has_rule ? std::to_string(g.rule_target_c) + " °C · " + profile_word(g.rule_profile)
                       : std::string(profile_word(g.profile)) + " bei " +
                             std::to_string(g.target_c) + " °C";
        ui::text(list, fonts.regular, what, card.x + 30.0f, card.y + 140.0f, 22.0f, kMuted);
        game_info_.draw(canvas);
        float y = card.y + 200.0f + 42.0f * static_cast<float>(game_info_.items().size()) + 40.0f;
        int n = 0;
        for (const std::string &line : fonts.regular.font->wrap(game_note_, 21.0f, card.w - 60.0f))
        {
            if (++n > 4)
                break;
            ui::text(list, fonts.regular, line, card.x + 30.0f, y, 21.0f, kMuted);
            y += 30.0f;
        }
    }

    static std::string config_key(const Config &c)
    {
        char text[240];
        std::snprintf(
            text, sizeof(text),
            "%s|%s|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d",
            c.mode.c_str(), c.profile.c_str(), c.safety_temp_c, c.safety_min_c, c.safety_max_c,
            c.night_enabled ? 1 : 0, c.night_start_min, c.night_end_min, c.night_target_c,
            c.target_min_c, c.target_max_c, c.warning_cpu_c, c.warning_countdown_s,
            c.lightbar_enabled ? 1 : 0, c.lightbar_warn_c, c.lightbar_hot_c, c.target_temp_c,
            c.fan_cap_pct, c.warning_follows_target ? 1 : 0, c.bg_pause ? 1 : 0,
            c.overheat_shutdown ? 1 : 0, c.overheat_fast_c, c.overheat_fast_s, c.overheat_slow_c,
            c.overheat_slow_min, c.mic_status ? 1 : 0, c.fan_reapply_sec,
            c.telemetry_retention_days);
        return std::string(text) + (c.update_check ? "|u1" : "|u0");
    }

    void build(const Config &c)
    {
        form_.clear();
        form_.add_header("LÜFTERREGELUNG");
        form_.add_choice(kMode, "Modus", {"Automatik", "Beobachten"}, c.mode == "observe" ? 1 : 0)
            .description = "Beobachten: Die App misst nur, die Konsole regelt den Lüfter selbst.";
        form_
            .add_choice(kProfile, "Betriebsart", {"Leise", "Ausgewogen", "Kühl"},
                        profile_index(c.profile))
            .description = "Wie kräftig der Lüfter auf Wärme antwortet. Das Ziel bleibt.";
        ui::FormRow &safety = form_.add_slider(
            kSafety, "Sicherheitsgrenze", static_cast<float>(c.safety_temp_c),
            static_cast<float>(c.safety_min_c), static_cast<float>(c.safety_max_c), 1.0f);
        safety.unit = " °C";
        safety.description = "Darüber regelt der Lüfter ohne Rücksicht auf die Lautstärke hoch.";
        ui::FormRow &cap = form_.add_slider(kFanCap, "Obergrenze der Lüfterdrehzahl",
                                            static_cast<float>(c.fan_cap_pct), 30.0f, 100.0f, 5.0f);
        cap.unit = " %";
        cap.description =
            "Im Normalbetrieb nie schneller als das. 100 % = keine Grenze. Gilt nicht "
            "über der Sicherheitsgrenze.";
        form_.add_header("WARNUNGEN");
        ui::FormRow &warn = form_.add_slider(
            kWarnCpu, "Warnung ab", static_cast<float>(c.warning_cpu_c), 40.0f, 110.0f, 1.0f);
        warn.unit = " °C";
        warn.description = "Meldung auf dem Fernseher, wenn der Prozessor so warm wird. Der Chip "
                           "warnt 5 °C später.";
        form_.add_toggle(kWarnFollows, "Warnschwelle folgt dem Ziel", c.warning_follows_target)
            .description = "An: im Automatikbetrieb nie unter Ziel + 2 °C. Aus: genau der Wert "
                           "bei „Warnung ab“.";
        ui::FormRow &countdown =
            form_.add_slider(kWarnCountdown, "Warn-Countdown",
                             static_cast<float>(c.warning_countdown_s), 30.0f, 900.0f, 30.0f);
        countdown.format = [](float seconds)
        {
            const int v = static_cast<int>(seconds + 0.5f);
            return v % 60 == 0 ? std::to_string(v / 60) + " min" : std::to_string(v) + " s";
        };
        countdown.description = "Läuft ab dem Beginn einer Warnung; System zeigt die Restzeit.";
        form_.add_header("LICHTLEISTE");
        form_.add_toggle(kLightbar, "Lichtleiste als Temperaturampel", c.lightbar_enabled)
            .description = "Färbt das Licht des Controllers grün, gelb oder rot. Braucht die "
                           "Zusatzabfrage „Controller“ unter System.";
        ui::FormRow &yellow = form_.add_slider(
            kLightWarn, "Gelb ab", static_cast<float>(c.lightbar_warn_c), 55.0f, 90.0f, 1.0f);
        yellow.unit = " °C";
        ui::FormRow &red = form_.add_slider(
            kLightHot, "Rot ab", static_cast<float>(c.lightbar_hot_c), 56.0f, 95.0f, 1.0f);
        red.unit = " °C";
        red.description = "Liegt immer über Gelb.";
        form_.add_header("MIKROFON-TASTE");
        form_.add_toggle(kMicStatus, "Anzeige per Mikrofon-Taste", c.mic_status).description =
            "Zweimal kurz drücken: Oben links erscheinen Prozessortemperatur und Lüfterdrehzahl. "
            "Das Mikrofon ist danach wieder wie vorher.";
        form_.add_header("SPIEL IM HINTERGRUND");
        form_.add_toggle(kBgPause, "Spiel im Hintergrund pausieren", c.bg_pause).description =
            "Pausiert ein Spiel, sobald der Startbildschirm vorn ist: So starten die "
            "Kacheln der App ohne Fehlstart und Fehlermeldung.";
        // the app's own update from its GitHub releases (selfupdate.c, 08.12.2026)
        form_.add_header("AKTUALISIERUNG");
        form_.add_toggle(kUpdateCheck, "Nach neuen Versionen suchen", c.update_check).description =
            "Einmal am Tag auf GitHub nachsehen. Installiert wird nur nach „Jetzt aktualisieren“.";
        form_.add_action(kUpdateNow, "Jetzt suchen").description =
            "Ersetzt die App und nur die Kacheln, die auf der Konsole sind.";
        show_update();
        form_.add_header("SPIELPROFILE");
        {
            const std::string game = game_name_.empty() ? game_id_ : game_name_;
            ui::FormRow &save = form_.add_action(
                kRuleSave, game_id_.empty() ? "Kein Spiel läuft" : "„" + game + "“ merken");
            if (!game_id_.empty())
                save.text = std::to_string(c.target_temp_c) + " °C · " + profile_word(c.profile);
            save.disabled = game_id_.empty();
            save.description = game_id_.empty()
                                   ? "Ein Spielprofil merkt sich Ziel und Betriebsart für das "
                                     "laufende Spiel; dafür muss die Spielerkennung an sein."
                                   : "Ziel und Betriebsart von jetzt gelten künftig, sobald dieses "
                                     "Spiel läuft.";
        }
        shown_.clear();
        for (std::size_t i = 0; i < suggestions_.size(); ++i)
        {
            const CoolSuggestion &s = suggestions_[i];
            if (s.state != "suggest" || s.hidden || s.profile.empty())
                continue;
            ui::FormRow &row = form_.add_action(kSuggestBase + static_cast<int>(shown_.size()),
                                                "Vorschlag: " + (s.name.empty() ? s.id : s.name));
            row.text = std::to_string(s.target_c) + " °C · " + profile_word(s.profile);
            row.description =
                s.kind == "peaks"
                    ? "Oft über dem Ziel. X-Taste: übernehmen, Viereck: ausblenden."
                    : "Der Lüfter springt oft. X-Taste: übernehmen, Viereck: ausblenden.";
            shown_.push_back(i);
        }
        for (std::size_t i = 0; i < rules_.size(); ++i)
        {
            const GameRule &r = rules_[i];
            ui::FormRow &row = form_.add_action(kRuleBase + static_cast<int>(i),
                                                r.title_name.empty() ? r.title_id : r.title_name);
            row.text = std::to_string(r.target_c) + " °C · " + profile_word(r.profile) +
                       (r.title_id == active_rule_ ? " · aktiv" : "");
            row.description = r.title_id + " · Die X-Taste fragt, ob das Profil gelöscht wird.";
        }
        if (rules_.empty() && rules_loaded_)
            form_.add_value(kRuleNone, "Noch keine Spielprofile gespeichert", "");
        form_.add_header("NACHTMODUS");
        form_.add_toggle(kNight, "Nachtmodus", c.night_enabled).description =
            "In dieser Zeit gilt das Nachtziel statt der Zieltemperatur.";
        const auto clock = [](float minutes) { return format_clock(static_cast<int>(minutes)); };
        form_
            .add_slider(kNightStart, "Beginn", static_cast<float>(c.night_start_min), 0.0f, 1425.0f,
                        15.0f)
            .format = clock;
        form_
            .add_slider(kNightEnd, "Ende", static_cast<float>(c.night_end_min), 0.0f, 1425.0f,
                        15.0f)
            .format = clock;
        ui::FormRow &night = form_.add_slider(
            kNightTarget, "Nachtziel", static_cast<float>(c.night_target_c),
            static_cast<float>(c.target_min_c), static_cast<float>(c.target_max_c), 1.0f);
        night.unit = " °C";
        form_.add_header("ÜBERTEMPERATURSCHUTZ");
        form_.add_toggle(kOverheat, "Konsole bei Übertemperatur ausschalten", c.overheat_shutdown)
            .description = "Aus ab Werk. An: Bleibt die Konsole zu heiß, schaltet die App sie aus, "
                           "auch wenn der Lüfter nicht mehr hilft.";
        ui::FormRow &fast_c = form_.add_slider(
            kOhFastC, "Schnell: ab", static_cast<float>(c.overheat_fast_c), 90.0f, 100.0f, 1.0f);
        fast_c.unit = " °C";
        ui::FormRow &fast_s = form_.add_slider(
            kOhFastS, "… für", static_cast<float>(c.overheat_fast_s), 10.0f, 60.0f, 1.0f);
        fast_s.unit = " s";
        fast_s.description = "So lange muss der heißeste Sensor mindestens so heiß sein.";
        ui::FormRow &slow_c = form_.add_slider(
            kOhSlowC, "Langsam: ab", static_cast<float>(c.overheat_slow_c), 80.0f, 90.0f, 1.0f);
        slow_c.unit = " °C";
        ui::FormRow &slow_min = form_.add_slider(
            kOhSlowMin, "… für", static_cast<float>(c.overheat_slow_min), 1.0f, 30.0f, 1.0f);
        slow_min.unit = " min";
        slow_min.description = "Zählt nur, solange der Lüfter schon voll läuft.";
        overheat_rows(c.overheat_shutdown);
        // the browser's expert values (U-11); port and bind address stay there: this app reaches
        // the app on 8086 itself and would lose it
        form_.add_header("EXPERTE");
        ui::FormRow &reapply =
            form_.add_slider(kReapply, "Lüfterwert erneut setzen",
                             static_cast<float>(c.fan_reapply_sec), 1.0f, 300.0f, 1.0f);
        reapply.unit = " s";
        // fan.c uses fan_reapply_sec only while the readback fails; otherwise it reads every 2 s
        reapply.description = "Nur falls sich die Lüftersteuerung nicht zurücklesen lässt: so oft "
                              "sendet die App ihren Wert neu. Sonst prüft sie alle 2 s.";
        ui::FormRow &keep =
            form_.add_slider(kRetention, "Kühlleistung aufbewahren",
                             static_cast<float>(c.telemetry_retention_days), 7.0f, 365.0f, 1.0f);
        keep.unit = " Tage";
        // telemetry_retention_days trims the weekly record (thermalog.c, at least 4 weeks) and,
        // on loading, readings of history.csv older than that; the history itself holds 24 hours
        keep.description = "So lange behält die App die Kühlleistung je Woche (mindestens 4 "
                           "Wochen); ältere Wochen löscht sie von selbst.";
        form_.add_header("LÜFTER-SELBSTTEST");
        form_.add_action(kSelfTest, "Selbsttest starten").description =
            "Senkt die Schwelle für höchstens 30 s und misst, ob der Lüfter schneller wird.";
        night_rows(c.night_enabled);
    }

    void apply(const Config &c)
    {
        form_.set_choice(kMode, c.mode == "observe" ? 1 : 0);
        form_.set_choice(kProfile, profile_index(c.profile));
        if (ui::FormRow *row = form_.row(kSafety))
        {
            row->minimum = static_cast<float>(c.safety_min_c);
            row->maximum = static_cast<float>(c.safety_max_c);
        }
        form_.set_slider(kSafety, static_cast<float>(c.safety_temp_c));
        form_.set_slider(kFanCap, static_cast<float>(c.fan_cap_pct));
        form_.set_toggle(kWarnFollows, c.warning_follows_target);
        form_.set_toggle(kBgPause, c.bg_pause);
        form_.set_toggle(kUpdateCheck, c.update_check);
        form_.set_toggle(kMicStatus, c.mic_status);
        form_.set_toggle(kNight, c.night_enabled);
        form_.set_toggle(kOverheat, c.overheat_shutdown);
        form_.set_slider(kOhFastC, static_cast<float>(c.overheat_fast_c));
        form_.set_slider(kOhFastS, static_cast<float>(c.overheat_fast_s));
        form_.set_slider(kOhSlowC, static_cast<float>(c.overheat_slow_c));
        form_.set_slider(kOhSlowMin, static_cast<float>(c.overheat_slow_min));
        overheat_rows(c.overheat_shutdown);
        form_.set_slider(kNightStart, static_cast<float>(c.night_start_min));
        form_.set_slider(kNightEnd, static_cast<float>(c.night_end_min));
        if (ui::FormRow *row = form_.row(kNightTarget))
        {
            row->minimum = static_cast<float>(c.target_min_c);
            row->maximum = static_cast<float>(c.target_max_c);
        }
        form_.set_slider(kNightTarget, static_cast<float>(c.night_target_c));
        form_.set_slider(kWarnCpu, static_cast<float>(c.warning_cpu_c));
        form_.set_slider(kWarnCountdown, static_cast<float>(c.warning_countdown_s));
        form_.set_slider(kReapply, static_cast<float>(c.fan_reapply_sec));
        form_.set_slider(kRetention, static_cast<float>(c.telemetry_retention_days));
        form_.set_toggle(kLightbar, c.lightbar_enabled);
        form_.set_slider(kLightWarn, static_cast<float>(c.lightbar_warn_c));
        form_.set_slider(kLightHot, static_cast<float>(c.lightbar_hot_c));
        if (ui::FormRow *row = form_.row(kRuleSave); row != nullptr && !game_id_.empty())
            row->text = std::to_string(c.target_temp_c) + " °C · " + profile_word(c.profile);
        night_rows(c.night_enabled);
        light_rows(c.lightbar_enabled);
    }

    // The four limits are only for a person who switched the protection on.
    void overheat_rows(bool on)
    {
        form_.set_disabled(kOhFastC, !on);
        form_.set_disabled(kOhFastS, !on);
        form_.set_disabled(kOhSlowC, !on);
        form_.set_disabled(kOhSlowMin, !on);
    }

    void light_rows(bool on)
    {
        form_.set_disabled(kLightWarn, !on);
        form_.set_disabled(kLightHot, !on);
    }

    void night_rows(bool on)
    {
        form_.set_disabled(kNightStart, !on);
        form_.set_disabled(kNightEnd, !on);
        form_.set_disabled(kNightTarget, !on);
    }

    void changed(int id)
    {
        const auto number = [&](int row)
        { return std::to_string(static_cast<int>(form_.slider_value(row) + 0.5f)); };
        switch (id)
        {
        case kMode:
            pending_["mode"] = form_.choice_index(kMode) == 1 ? "\"observe\"" : "\"automatic\"";
            break;
        case kProfile:
            pending_["profile"] = std::string("\"") +
                                  kProfiles[std::clamp(form_.choice_index(kProfile), 0, 2)] + "\"";
            break;
        case kSafety:
            pending_["safety_temp_c"] = number(kSafety);
            break;
        case kNight:
            pending_["night_enabled"] = form_.toggle_value(kNight) ? "1" : "0";
            pending_["night_tz_offset_min"] = std::to_string(config_.tz_offset_min);
            night_rows(form_.toggle_value(kNight));
            break;
        case kNightStart:
            pending_["night_start_min"] = number(kNightStart);
            pending_["night_tz_offset_min"] = std::to_string(config_.tz_offset_min);
            break;
        case kNightEnd:
            pending_["night_end_min"] = number(kNightEnd);
            // the clock times are the console's: its zone goes with them, as the web page sends the
            // browser's (review 08.12.2026, U-2: without it the app counted them in UTC)
            pending_["night_tz_offset_min"] = std::to_string(config_.tz_offset_min);
            break;
        case kNightTarget:
            pending_["night_target_c"] = number(kNightTarget);
            break;
        case kWarnCpu:
            pending_["warning_cpu_c"] = number(kWarnCpu);
            break;
        case kFanCap:
            pending_["fan_cap_pct"] = number(kFanCap);
            break;
        case kWarnFollows:
            pending_["warning_follows_target"] = form_.toggle_value(kWarnFollows) ? "1" : "0";
            break;
        case kBgPause:
            pending_["bg_pause"] = form_.toggle_value(kBgPause) ? "1" : "0";
            break;
        case kUpdateCheck:
            pending_["update_check"] = form_.toggle_value(kUpdateCheck) ? "1" : "0";
            break;
        case kMicStatus:
            pending_["ps_button_status"] = form_.toggle_value(kMicStatus) ? "1" : "0";
            break;
        case kOverheat:
            pending_["overheat_shutdown"] = form_.toggle_value(kOverheat) ? "1" : "0";
            overheat_rows(form_.toggle_value(kOverheat));
            break;
        case kOhFastC:
            pending_["overheat_fast_c"] = number(kOhFastC);
            break;
        case kOhFastS:
            pending_["overheat_fast_s"] = number(kOhFastS);
            break;
        case kOhSlowC:
            pending_["overheat_slow_c"] = number(kOhSlowC);
            break;
        case kOhSlowMin:
            pending_["overheat_slow_min"] = number(kOhSlowMin);
            break;
        case kWarnCountdown:
            pending_["warning_countdown_s"] = number(kWarnCountdown);
            break;
        case kReapply:
            pending_["fan_reapply_sec"] = number(kReapply);
            break;
        case kRetention:
            pending_["telemetry_retention_days"] = number(kRetention);
            break;
        case kLightbar:
            pending_["lightbar_enabled"] = form_.toggle_value(kLightbar) ? "1" : "0";
            light_rows(form_.toggle_value(kLightbar));
            break;
        case kLightWarn:
            // red stays above yellow, as the app keeps it (config.c): it follows up
            pending_["lightbar_warn_c"] = number(kLightWarn);
            if (form_.slider_value(kLightHot) <= form_.slider_value(kLightWarn))
            {
                form_.set_slider(kLightHot, form_.slider_value(kLightWarn) + 1.0f);
                pending_["lightbar_hot_c"] = number(kLightHot);
            }
            break;
        case kLightHot:
            pending_["lightbar_hot_c"] = number(kLightHot);
            if (form_.slider_value(kLightWarn) >= form_.slider_value(kLightHot))
            {
                form_.set_slider(kLightWarn, form_.slider_value(kLightHot) - 1.0f);
                pending_["lightbar_warn_c"] = number(kLightWarn);
            }
            break;
        default:
            return;
        }
        save_in_ = kSaveDelay;
    }

    // One PUT with every field changed since the last one (the app takes a partial object, as from
    // the web page).
    void save()
    {
        if (pending_.empty())
            return;
        std::string json = "{";
        for (const auto &[key, value] : pending_)
        {
            if (json.size() > 1)
                json += ',';
            json += "\"" + key + "\":" + value;
        }
        json += "}";
        pending_.clear();
        resync_ = false; // this save's own answer brings the next look
        source().save_config(json);
    }

    static bool update_running(const SelfUpdate &u)
    {
        return u.state == "downloading" || u.state == "checking_files" || u.state == "installing" ||
               u.state == "waiting" || u.state == "restarting";
    }

    // The update row: what the last search found, and what activating it does.
    void show_update()
    {
        ui::FormRow *row = form_.row(kUpdateNow);
        if (row == nullptr)
            return;
        const SelfUpdate &u = update_;
        if (update_running(u))
        {
            row->label = "Aktualisierung läuft";
            row->text = u.state == "downloading" && u.total > 0.0
                            ? std::to_string(static_cast<int>(u.done * 100.0 / u.total)) + " %"
                            : "…";
        }
        else if (u.newer)
        {
            row->label = "Auf v" + u.latest + " aktualisieren";
            row->text = "Installiert: v" + u.current;
        }
        else
        {
            row->label = "Jetzt suchen";
            row->text = u.checking                ? "Sucht …"
                        : !u.check_error.empty()  ? "Suche fehlgeschlagen"
                        : u.checked_at > 0.0      ? "Aktuell (v" + u.current + ")"
                                                  : "";
        }
    }

    void show_test(const SelfTest &t)
    {
        test_ = t;
        if (ui::FormRow *row = form_.row(kSelfTest))
            row->label = testing(t) ? "Selbsttest abbrechen" : "Selbsttest starten";
        std::vector<ui::DetailItem> items;
        char text[48];
        std::snprintf(text, sizeof(text), "%d %%", t.baseline_pct);
        items.push_back({"Vorher", t.state == "idle" ? "–" : text});
        std::snprintf(text, sizeof(text), "%d %%", t.peak_pct);
        items.push_back({"Höchstwert", t.state == "idle" ? "–" : text});
        std::snprintf(text, sizeof(text), "+%d %%", t.rise_pct);
        items.push_back({"Anstieg", t.state == "idle" ? "–" : text});
        std::snprintf(text, sizeof(text), "%d von %d s", t.elapsed_s,
                      t.limit_s > 0 ? t.limit_s : 30);
        items.push_back({"Dauer", t.state == "idle" ? "–" : text});
        info_.set_items(items);

        if (t.samples.empty())
            return;
        std::vector<float> values(t.samples.begin(), t.samples.end());
        if (values.size() < 2)
            values.push_back(values.front());
        std::vector<std::string> labels(values.size());
        labels.front() = "0 s";
        labels.back() = std::to_string(values.size() - 1) + " s";
        chart_.set_labels(labels);
        chart_.set_series({ui::ChartSeries{"Lüfter %", values, kBlue}}, false);
    }

    SelfUpdate update_;
    std::string update_key_;
    ui::Theme theme_;
    ui::Form form_;
    ui::DetailList info_;
    ui::LineChart chart_;
    std::map<std::string, std::string> pending_; // field -> JSON value, waiting for the save
    float save_in_ = 0.0f;
    std::string applied_;            // the config the form shows
    std::uint64_t config_round_ = 0; // Snapshot::config_round as last seen
    bool resync_ = false;            // a save came back while another edit was waiting
    Config config_;                  // the last one from the app: what a game profile keeps
    std::string rules_key_;
    std::string game_id_, game_name_;
    std::vector<GameRule> rules_;
    std::vector<CoolSuggestion> suggestions_; // as the app sent them
    std::vector<std::size_t> shown_;          // the suggestion behind row kSuggestBase + i
    int min_after_ = 2;
    ui::DetailList game_info_; // the right card while a suggestion or a kept profile is focused
    std::string game_key_;
    std::string game_note_; // the sentence under it
    int oh_last_rule_ = 0;  // the protection's last shutdown (0 = never), for its card
    int oh_last_hot_c_ = -1;
    std::string active_rule_;
    bool rules_loaded_ = false;
    std::string test_key_;
    SelfTest test_;
    DeleteAsk ask_;      // asked before a game profile is removed
    std::string ask_id_; // ... the game it is about
};

} // namespace

std::unique_ptr<Page> make_settings_page()
{
    return std::make_unique<SettingsPage>();
}

} // namespace hui::ps5cc
