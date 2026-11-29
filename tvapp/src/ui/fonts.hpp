// ps5-homebrew-ui - The font set every screen draws with.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "gfx/draw_list.hpp"
#include "gfx/font.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace hui::ui
{

// A loaded font and the GL texture holding its atlas.
struct FontRef
{
    const gfx::Font *font = nullptr;
    std::uint32_t texture = 0;

    float measure(std::string_view text, float size, float tracking = 0.0f) const
    {
        return font->measure(text, size, tracking);
    }
};

struct Fonts
{
    FontRef regular;  // Inter Regular: body text
    FontRef semibold; // Inter SemiBold: titles, labels, buttons
    FontRef display;  // Montserrat Medium: wide geometric headlines
    FontRef mono;     // DejaVu Sans Mono: numbers that must not jump, terminals
    FontRef pixel;    // Press Start 2P: an 8x8 bitmap face (the Pixel theme)
    FontRef hand;     // Patrick Hand: handwriting (the Sketch theme)
};

// Draws one line with its baseline at y; x is the left edge, centre or right
// edge depending on align. Returns the width.
inline float text(gfx::DrawList &list, const FontRef &font, std::string_view value, float x,
                  float baseline, float size, gfx::Color color, gfx::Align align = gfx::Align::left,
                  float tracking = 0.0f)
{
    return list.text(*font.font, font.texture, value, x, baseline, size, color, align, tracking);
}

// The capital of one letter below U+0800 (the two-byte range of UTF-8): Latin-1 (ß stays), Latin
// Extended-A (Polish, Czech, ...), Greek and Cyrillic. Anything else comes back as it is.
constexpr std::uint32_t capital_of(std::uint32_t cp)
{
    if (cp >= 0xE0 && cp <= 0xFE && cp != 0xF7) // à..þ (not ÷)
        return cp - 0x20;
    if (cp == 0xFF) // ÿ
        return 0x178;
    if (cp == 0x131) // dotless i: its capital is the one-byte I, left as it is
        return cp;
    if ((cp >= 0x100 && cp <= 0x137) || (cp >= 0x14A && cp <= 0x177)) // pairs, small letter odd
        return (cp & 1u) ? cp - 1 : cp;
    if ((cp >= 0x139 && cp <= 0x148) || (cp >= 0x179 && cp <= 0x17E)) // pairs, small letter even
        return (cp & 1u) ? cp : cp - 1;
    if (cp == 0x3C2) // final sigma
        return 0x3A3;
    if (cp >= 0x3B1 && cp <= 0x3CB) // α..ϋ
        return cp - 0x20;
    if (cp == 0x3AC) // ά
        return 0x386;
    if (cp >= 0x3AD && cp <= 0x3AF) // έ ή ί
        return cp - 0x25;
    if (cp == 0x3CC) // ό
        return 0x38C;
    if (cp == 0x3CD || cp == 0x3CE) // ύ ώ
        return cp - 0x3F;
    if (cp >= 0x430 && cp <= 0x44F) // а..я
        return cp - 0x20;
    if (cp >= 0x450 && cp <= 0x45F) // ѐ..џ (ё among them)
        return cp - 0x50;
    return cp;
}

// The text in capitals, nothing translated: ASCII and every two-byte letter capital_of() knows.
// (app) Split from upper() for a name's initials, which are no text for the dictionaries; a
// Russian game kept its small first letter (review of 28.11.2026).
inline std::string capitals(std::string_view value)
{
    std::string result(value);
    for (std::size_t i = 0; i < result.size(); ++i)
    {
        const unsigned char c = static_cast<unsigned char>(result[i]);
        if (c >= 'a' && c <= 'z')
        {
            result[i] = static_cast<char>(c - 'a' + 'A');
            continue;
        }
        if ((c & 0xE0u) != 0xC0u || i + 1 >= result.size())
            continue;
        const unsigned char d = static_cast<unsigned char>(result[i + 1]);
        if ((d & 0xC0u) != 0x80u)
            continue;
        const std::uint32_t cp = ((c & 0x1Fu) << 6) | (d & 0x3Fu);
        const std::uint32_t up = capital_of(cp); // stays below U+0800: two bytes again
        result[i] = static_cast<char>(0xC0u | (up >> 6));
        result[i + 1] = static_cast<char>(0x80u | (up & 0x3Fu));
        ++i; // the second byte is done
    }
    return result;
}

// Upper case for small tracked labels ("CONTINUE PLAYING"): see capitals().
// (app) It was ASCII only, so a German heading read "4. PRüFUNG DANACH" and a Russian one stayed
// in small letters (review of 21.11.2026).
// (app) The text is translated first (the fonts' text filter, gfx::filter_text), then put in
// capitals: a dictionary holds "3. Wohin?", and the filter at drawing only saw "3. WOHIN?", so a
// heading stayed German unless its capitals stood in the dictionary as well (22.11.2026). Without
// a filter, or inside a RawText, the text comes back as it is.
inline std::string upper(std::string_view value)
{
    return capitals(gfx::filter_text(value));
}

// Draws word-wrapped text from its first baseline at y, at most max_lines
// lines (the last one ends in an ellipsis if text remains). Returns the
// baseline after the last line drawn.
inline float paragraph(gfx::DrawList &list, const FontRef &font, std::string_view value, float x,
                       float y, float size, float width, float line_height, gfx::Color color,
                       int max_lines = 99, gfx::Align align = gfx::Align::left)
{
    const std::vector<std::string> lines = font.font->wrap(value, size, width);
    int drawn = 0;
    for (const std::string &line : lines)
    {
        const bool last =
            drawn + 1 == max_lines && lines.size() > static_cast<std::size_t>(max_lines);
        if (last)
            text(list, font, font.font->fit(line + " \xE2\x80\xA6", size, width), x, y, size, color,
                 align);
        else
            text(list, font, line, x, y, size, color, align);
        y += line_height;
        if (++drawn >= max_lines)
            break;
    }
    return y;
}

} // namespace hui::ui
