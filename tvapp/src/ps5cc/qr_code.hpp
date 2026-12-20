// ps5cc - The console app's QR codes (/api/v1/qr, /api/v1/files/handoff) as filled squares.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdlib>
#include <string>
#include <vector>

namespace hui::ps5cc
{

// The app's SVG is one path of "Mx yhWv1h-Wz" runs in a square viewBox (src/qr.c); the screen draws
// each run as one rectangle. Shared by System (the browser's address) and Dateien (a folder with
// its entries picked, 20.12.2026).
struct QrCode
{
    int size = 0;
    struct Run
    {
        int x, y, w;
    };
    std::vector<Run> runs;
    bool empty() const
    {
        return size <= 0 || runs.empty();
    }
};

inline QrCode parse_qr(const std::string &svg)
{
    QrCode q;
    const std::size_t vb = svg.find("viewBox=");
    if (vb != std::string::npos)
    {
        // viewBox="0 0 N N" (or with escaped quotes): the third number is the side
        char *end = nullptr;
        const char *p = svg.c_str() + vb + 8;
        while (*p != '\0' && (*p < '0' || *p > '9'))
            ++p;
        std::strtol(p, &end, 10);
        std::strtol(end, &end, 10);
        q.size = static_cast<int>(std::strtol(end, &end, 10));
    }
    std::size_t at = svg.find(" d=");
    while (at != std::string::npos && (at = svg.find('M', at)) != std::string::npos)
    {
        const char *p = svg.c_str() + at + 1;
        char *end = nullptr;
        const long x = std::strtol(p, &end, 10);
        const long y = std::strtol(end, &end, 10);
        if (end == nullptr || *end != 'h')
            break;
        const long w = std::strtol(end + 1, &end, 10);
        q.runs.push_back({static_cast<int>(x), static_cast<int>(y), static_cast<int>(w)});
        at = static_cast<std::size_t>(end - svg.c_str());
    }
    return q;
}

} // namespace hui::ps5cc
