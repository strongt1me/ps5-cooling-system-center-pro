// ps5-homebrew-ui - Components: shared helpers and the gliding focus highlight.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ui/components/component.hpp"

#include "gfx/font.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

namespace hui::ui
{

using gfx::Color;
using gfx::Rect;

const Theme &default_theme()
{
    return themes()[0];
}

void play_cue(Feedback &feedback, const ComponentStyle &style, audio::Cue cue, float x, float pitch,
              float gain)
{
    if (cue == audio::Cue::count)
        return;
    audio::CueEvent event;
    event.cue = cue;
    event.pitch = pitch;
    event.pan = style.sounds.pan && x >= 0.0f ? pan_for_x(x) : 0.0f;
    event.gain = gain * style.sounds.gain;
    event.set = style.sounds.set;
    feedback.cues.push_back(event);
}

Event refuse(Feedback &feedback, const ComponentStyle &style, const InputFrame &input, Pulse &pulse,
             float x)
{
    if (input.nav_repeat)
        return Event::refused;
    play_cue(feedback, style, style.sounds.refuse, x, 1.0f, 0.6f);
    if (style.sounds.rumble > 0.0f)
        feedback.rumble(0.25f * style.sounds.rumble, 0.05f);
    if (!style.reduced_motion)
        pulse.trigger();
    return Event::refused;
}

namespace
{

// Where each character starts (UTF-8), so no cut lands inside one: a lead byte left alone draws as
// "?".
std::vector<std::size_t> char_starts(std::string_view text)
{
    std::vector<std::size_t> starts;
    starts.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i)
        if ((static_cast<unsigned char>(text[i]) & 0xc0) != 0x80)
            starts.push_back(i);
    return starts;
}

// The most of `count` characters, but never all of them, for which fits() holds; 0 when it holds
// for none. Halved instead of tried one by one: this runs for every cut line in every frame, and
// one message of 640 bytes took 12 ms that way, on a PC.
template <typename Fits> int most_kept(int count, Fits fits)
{
    int low = 0;
    int high = std::max(count - 1, 0);
    while (low < high)
    {
        const int middle = (low + high + 1) / 2;
        if (fits(middle))
            low = middle;
        else
            high = middle - 1;
    }
    // kerning can make a text with one more character a hair narrower
    for (int step = 1; step <= 2 && low + step < count; ++step)
    {
        if (fits(low + step))
        {
            low += step;
            step = 0;
        }
    }
    return low;
}

// The text, or as many whole characters of it as fit with "..." behind them.
template <typename Measure> std::string fit(std::string_view text, float width, Measure measure)
{
    text = gfx::filter_text(text); // cut the translation, not the original
    const gfx::RawText raw;
    if (measure(text) <= width)
        return std::string(text);
    const std::vector<std::size_t> starts = char_starts(text);
    const auto cut = [&](int keep)
    {
        std::string out(text.substr(0, starts[static_cast<std::size_t>(keep)]));
        while (!out.empty() && out.back() == ' ')
            out.pop_back();
        return out + "...";
    };
    if (starts.empty())
        return "...";
    return cut(most_kept(static_cast<int>(starts.size()),
                         [&](int keep) { return measure(cut(keep)) <= width; }));
}

} // namespace

std::string fit_label(const Painter &paint, std::string_view text, float size, float width)
{
    return fit(text, width, [&](std::string_view s) { return paint.label_width(s, size); });
}

std::string fit_body(const Painter &paint, std::string_view text, float size, float width)
{
    return fit(text, width, [&](std::string_view s) { return paint.body_width(s, size); });
}

std::string fit_body_middle(const Painter &paint, std::string_view text, float size, float width)
{
    if (paint.body_width(text, size) <= width)
        return std::string(text);
    const std::vector<std::size_t> starts = char_starts(text);
    const int count = static_cast<int>(starts.size());
    // a third from the front, the rest from the end: in a path the end tells it apart
    const auto cut = [&](int keep)
    {
        const int front = keep / 3;
        const int back = keep - front;
        std::string out(text.substr(0, starts[static_cast<std::size_t>(front)]));
        out += "...";
        if (back > 0)
            out += text.substr(starts[static_cast<std::size_t>(count - back)]);
        return out;
    };
    const int keep =
        most_kept(count, [&](int kept) { return paint.body_width(cut(kept), size) <= width; });
    return keep > 1 ? cut(keep) : fit_body(paint, text, size, width);
}

void Highlight::snap(const Rect &r)
{
    x_.snap(r.x);
    y_.snap(r.y);
    w_.snap(r.w);
    h_.snap(r.h);
}

void Highlight::target(const Rect &r)
{
    x_.target = r.x;
    y_.target = r.y;
    w_.target = r.w;
    h_.target = r.h;
}

void Highlight::update(float dt, const ComponentStyle &style)
{
    // A highlight must feel immediate whatever the theme's pace, and a hard
    // bounce on a focus ring reads as a glitch: both are clamped.
    const float omega = std::max(style.omega(), 18.0f);
    const float damping = std::max(style.damping(), 0.78f);
    x_.update(dt, omega, damping);
    y_.update(dt, omega, damping);
    w_.update(dt, omega, damping);
    h_.update(dt, omega, damping);
    refusal_.update(dt, 9.0f);
}

Rect Highlight::rect(float time) const
{
    return {x_.value + shake(refusal_.value, time, 10.0f), y_.value, w_.value, h_.value};
}

float Highlight::coverage(const Rect &item) const
{
    const float dx = std::fabs(x_.value - item.x) / std::max(item.w, 1.0f);
    const float dy = std::fabs(y_.value - item.y) / std::max(item.h, 1.0f);
    return tween::clamp01(1.0f - std::max(dx, dy));
}

Color Highlight::text_color(const ComponentStyle &style, const HighlightStyle &look, float focus)
{
    return text_color(style, look, focus, style.theme.text);
}

Color Highlight::text_color(const ComponentStyle &style, const HighlightStyle &look, float focus,
                            Color resting)
{
    if (look.kind != HighlightKind::fill)
        return resting;
    const Color plate = look.color.a > 0.0f ? look.color : style.theme.primary;
    const Color on = look.color.a > 0.0f ? Painter::on(plate) : style.theme.on_primary;
    return gfx::mix(resting, on, tween::clamp01(focus));
}

void Highlight::draw(Canvas &canvas, const ComponentStyle &style, const HighlightStyle &look,
                     float amount) const
{
    if (look.kind == HighlightKind::none || amount <= 0.001f)
        return;
    const Theme &theme = style.theme;
    const Rect r = rect(canvas.time).inset(-look.grow);
    Painter paint(canvas.list, canvas.fonts, theme, canvas.glass);
    const float radius = look.radius >= 0.0f ? std::min(look.radius, std::min(r.w, r.h) * 0.5f)
                                             : paint.control_radius(r);
    const float idle =
        look.breathe && !style.reduced_motion ? 0.82f + 0.18f * breathe(canvas.time) : 1.0f;
    const Color focus = look.color.a > 0.0f ? look.color : theme.focus;

    switch (look.kind)
    {
    case HighlightKind::ring:
        paint.focus_ring(r, radius, amount);
        break;
    case HighlightKind::fill:
    {
        const Color plate = look.color.a > 0.0f ? look.color : theme.primary;
        canvas.list.push_opacity(amount);
        paint.surface(r, radius, plate, theme.outline, 1.0f);
        canvas.list.pop_opacity();
        break;
    }
    case HighlightKind::tint:
        paint.fill(r, radius, focus.with_alpha(0.2f * amount * idle));
        paint.stroke(r, radius, std::max(theme.border, 1.5f), focus.with_alpha(0.75f * amount));
        break;
    case HighlightKind::bar:
        paint.fill(r, radius, focus.with_alpha(0.12f * amount));
        paint.fill({r.x, r.y + 8.0f, look.thickness, r.h - 16.0f},
                   theme.corner == Corner::round ? look.thickness * 0.5f : 0.0f,
                   focus.with_alpha(amount));
        break;
    case HighlightKind::underline:
        paint.fill({r.x, r.y + r.h - look.thickness, r.w, look.thickness},
                   theme.corner == Corner::round ? look.thickness * 0.5f : 0.0f,
                   focus.with_alpha(amount));
        break;
    case HighlightKind::glow:
        canvas.list.glow(r, radius, 26.0f, focus.with_alpha(0.5f * amount * idle));
        paint.fill(r, radius, gfx::mix(theme.surface, focus, 0.14f).with_alpha(amount));
        paint.stroke(r, radius, 2.0f, focus.with_alpha(amount));
        break;
    case HighlightKind::none:
        break;
    }
}

} // namespace hui::ui
