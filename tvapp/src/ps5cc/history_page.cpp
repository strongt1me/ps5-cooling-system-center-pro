// ps5cc - The Verlauf page (Kühlung -> Verlauf, 08.12.2026): the long-term history the app keeps,
// processor and main chip over up to 24 hours, with the highest values since the last reset.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later
//
// As the browser's card "Langzeitverlauf" (web/app.js, loadHistory): the curve breaks where the
// console was asleep or off, the peaks stand above it, and □ resets it after the question every
// delete asks (it removes history.csv's readings and the peaks for good). Before 08.12.2026 only
// the browser had it (audit U-8).

#include "ps5cc/long_history.hpp"
#include "ps5cc/look.hpp"
#include "ps5cc/pages.hpp"
#include "ps5cc/playtime_rules.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace hui::ps5cc
{

namespace
{

using gfx::Color;
using gfx::Rect;

constexpr float kChartTop = kTop + 118.0f;

// "23,4" hours with a German decimal comma
std::string hours(std::int64_t ms)
{
    const std::int64_t tenths = (ms + 180000) / 360000; // a tenth of an hour, rounded
    return std::to_string(tenths / 10) + "," + std::to_string(tenths % 10);
}

class HistoryPage final : public Page
{
  public:
    void init(const ui::Theme &theme) override
    {
        theme_ = theme;
        chart_.style.theme = theme;
        chart_.style.legend = ui::LegendPlacement::top;
        chart_.style.readout = true;
        chart_.style.axis.ticks = 4;
        chart_.style.axis.from_zero = false;
        chart_.style.axis.include_low = 40.0f; // as the browser: at least 40 to 80 °C
        chart_.style.axis.include_high = 80.0f;
        chart_.style.axis.unit = " °C";
        chart_.style.area_alpha = 0.22f;
        chart_.title = "Prozessor und Hauptchip";
        chart_.set_active(true);
        chart_.set_bounds({kLeftX, kChartTop, 1824.0f - kLeftX, kBottom - kChartTop - 70.0f});
        ask_.init(theme);
    }

    void absorb(const Snapshot &data) override
    {
        tz_ = data.config.tz_offset_min;
        const LongHistory &h = data.long_history;
        loaded_ = h.loaded;
        peak_cpu_ = h.peak_cpu;
        peak_soc_ = h.peak_soc;
        peak_fan_ = h.peak_fan;
        peak_at_ = h.peak_cpu_at_ms;
        newest_ = h.t_ms.empty() ? 0 : h.t_ms.back();
        // the chart starts its drawing again on new series: only when the readings changed
        const std::string key = std::to_string(h.t_ms.size()) + ":" +
                                (h.t_ms.empty() ? std::string() : std::to_string(h.t_ms.back())) +
                                ":" + std::to_string(h.t_ms.empty() ? 0 : h.t_ms.front()) + ":" +
                                std::to_string(tz_);
        if (key == shown_key_)
            return;
        shown_key_ = key;
        shown_ = history_chart(h);
        std::vector<std::string> labels;
        for (const std::int64_t at : shown_.step_ms)
            labels.push_back(play_clock(at / 1000, tz_));
        chart_.set_labels(labels);
        chart_.set_series({{"Prozessor", shown_.cpu, kWarning}, {"Hauptchip", shown_.soc, kBlue}},
                          !started_);
        if (!started_ && !shown_.step_ms.empty())
            chart_.set_focus(static_cast<int>(shown_.step_ms.size()) - 1); // at now
        started_ = !shown_.step_ms.empty();
    }

    void enter() override
    {
        chart_.enter();
        if (!shown_.step_ms.empty())
            chart_.set_focus(static_cast<int>(shown_.step_ms.size()) - 1);
    }

    bool modal() const override
    {
        return ask_.is_open();
    }

    void handle(const InputFrame &input, ui::Feedback &feedback) override
    {
        if (ask_.is_open())
        {
            // only "Löschen" in the question resets it
            if (ask_.handle(input, feedback))
                source().system_post("history", "{}");
            return;
        }
        if (input.is_pressed(Action::west))
        {
            if (shown_.readings == 0 && peak_cpu_ < 0)
            {
                feedback.play(audio::Cue::error, 1.0f, 0.0f, 0.6f); // nothing to delete
                return;
            }
            ask_.open("Temperaturverlauf löschen?",
                      {DeleteAsk::line("history.csv", "Messwerte der letzten 24 Stunden"),
                       "Höchstwerte von Prozessor, Hauptchip und Lüfter"},
                      {"Die Lüftereinstellungen bleiben."}, feedback,
                      "Der gespeicherte Langzeitverlauf wird gelöscht:");
            return;
        }
        chart_.handle(input, feedback);
    }

    void update(float dt) override
    {
        chart_.update(dt);
        ask_.update(dt);
    }

    void draw(ui::Canvas &canvas) const override
    {
        gfx::DrawList &list = canvas.list;
        const ui::Fonts &fonts = canvas.fonts;
        ui::Painter paint(list, fonts, theme_);
        const float left = kLeftX + 8.0f;
        const float width = 1824.0f - kLeftX - 16.0f;
        if (!loaded_)
        {
            ui::text(list, fonts.semibold, "Wird geladen …", left, kTop + 50.0f, 26.0f, kMuted);
            return;
        }
        // how long it reaches back, and the peaks since the last reset
        const std::int64_t span = shown_.last_ms - shown_.first_ms;
        std::string range;
        if (shown_.readings == 0)
            range = "Noch keine Aufzeichnung";
        else if (span >= 3600000)
            range = "Letzte " + hours(span) + " Stunden";
        else
            range = "Letzte " + std::to_string(span / 60000 + 1) + " Minuten";
        ui::text(list, fonts.display, range, left, kTop + 44.0f, 40.0f, kInk);
        const auto peak = [](int v, const char *unit)
        { return v >= 0 ? std::to_string(v) + unit : std::string("--"); };
        // one sentence, no " · ": "Lüfter {0}" as a pattern of its own would take other rows too
        const std::string peaks = "Höchstwerte: Prozessor " + peak(peak_cpu_, " °C") +
                                  ", Hauptchip " + peak(peak_soc_, " °C") + ", Lüfter " +
                                  peak(peak_fan_, " %");
        ui::text(list, fonts.semibold, ui::fit_label(paint, peaks, 26.0f, width * 0.58f),
                 left + width, kTop + 44.0f, 26.0f, kInk, gfx::Align::right);
        // no thousands point: "1.140" would read as 1.14 in English (at most 1440 a day)
        std::string second = std::to_string(shown_.readings) + " Messwerte";
        if (shown_.gaps == 1)
            second += " · eine Lücke (Ruhemodus oder aus)";
        else if (shown_.gaps > 1)
            second += " · " + std::to_string(shown_.gaps) + " Lücken (Ruhemodus oder aus)";
        if (shown_.step_min > 1)
            second += " · je " + std::to_string(shown_.step_min) + " Minuten der höchste Wert";
        // the peaks reach back further than the chart: a day that is not the newest one is named
        if (peak_at_ > 0 && peak_cpu_ >= 0)
            second +=
                " · Prozessor am heißesten " +
                (newest_ > 0 && play_day(peak_at_ / 1000, tz_) != play_day(newest_ / 1000, tz_)
                     ? "am " + play_date(peak_at_ / 1000, tz_) + " "
                     : std::string()) +
                "um " + play_clock(peak_at_ / 1000, tz_) + " Uhr";
        ui::text(list, fonts.regular, ui::fit_label(paint, second, 21.0f, width), left,
                 kTop + 84.0f, 21.0f, kMuted);
        if (shown_.readings == 0)
        {
            paint.panel(chart_.bounds());
            ui::text(list, fonts.regular,
                     "Die App schreibt jede Minute einen Messwert; nach einem Neustart oder "
                     "dem Zurücksetzen beginnt die Kurve neu.",
                     chart_.bounds().cx(), chart_.bounds().cy(), 22.0f, kMuted, gfx::Align::center);
        }
        else
            chart_.draw(canvas);
        ui::text(list, fonts.regular,
                 ui::fit_label(paint,
                               "Ein Messwert je Minute, bis zu 24 Stunden. Links und rechts "
                               "wählt die Zeit.",
                               19.0f, width),
                 left, kBottom - 24.0f, 19.0f, kMuted);
    }

    void draw_overlay(ui::Canvas &canvas) const override
    {
        ask_.draw(canvas);
    }

    int hints(ui::Hint *out) const override
    {
        out[0] = {ui::Button::square, "Zurücksetzen"};
        return 1;
    }

  private:
    ui::Theme theme_;
    ui::LineChart chart_;
    DeleteAsk ask_; // asked before the history goes
    HistoryChart shown_;
    std::string shown_key_;
    bool loaded_ = false;
    bool started_ = false;
    int tz_ = 0;
    int peak_cpu_ = -1, peak_soc_ = -1, peak_fan_ = -1;
    std::int64_t peak_at_ = 0, newest_ = 0;
};

} // namespace

std::unique_ptr<Page> make_history_page()
{
    return std::make_unique<HistoryPage>();
}

} // namespace hui::ps5cc
