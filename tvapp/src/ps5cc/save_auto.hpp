// ps5cc - What the "keep" of the automatic backup takes away at the next backup of each game.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later
//
// After an automatic backup the app deletes the older automatic ones of that game beyond the
// newest `keep` (src/savebackup.c, sa_prune): only those of this console, on the drive it backs up
// to, holding that one game alone; ProsperoEden's two ids count as one series. Lowering the number
// deletes nothing at once, but at the next backup of each game - the page names how many will go
// (audit 08.12.2026, U-28). The app also leaves out backups of accounts it does not know; the list
// does not say whose they are, so the count here is the most that can go. No OpenGL here: the unit
// tests use it.

#pragma once

#include "ps5cc/data.hpp"

#include <algorithm>
#include <string>
#include <vector>

namespace hui::ps5cc
{

// ProsperoEden runs as PPSA99008 or as its mirror PPSA99016: one series (savebackup.c SV_PE_ID).
inline std::string auto_series_id(const std::string &id)
{
    return id == "PPSA99016" ? std::string("PPSA99008") : id;
}

// The automatic backups of this console per drive and game, as the app counts them; ordered by
// drive, then by name.
inline std::vector<AutoSeries> auto_series(const std::vector<SaveBackup> &backups)
{
    std::vector<AutoSeries> out;
    for (const SaveBackup &b : backups)
    {
        if (b.kind != "auto" || !b.this_console || b.mount.empty() || b.titles.empty())
            continue;
        const std::string id = auto_series_id(b.titles.front().id);
        const bool alone = std::all_of(b.titles.begin(), b.titles.end(), [&](const SaveTitle &t)
                                       { return auto_series_id(t.id) == id; });
        if (!alone || id.empty())
            continue;
        auto at = std::find_if(out.begin(), out.end(), [&](const AutoSeries &s)
                               { return s.mount == b.mount && s.id == id; });
        if (at == out.end())
        {
            AutoSeries s;
            s.mount = b.mount;
            s.id = id;
            s.name = b.titles.front().name.empty() ? id : b.titles.front().name;
            out.push_back(s);
            at = out.end() - 1;
        }
        ++at->count;
    }
    std::sort(out.begin(), out.end(), [](const AutoSeries &a, const AutoSeries &c)
              { return a.mount != c.mount ? a.mount < c.mount : a.name < c.name; });
    return out;
}

// How many of a series go at its next automatic backup when `keep` stay (0 = all stay): the new
// backup counts as one of the kept.
inline int auto_gone(int count, int keep)
{
    return keep <= 0 ? 0 : std::max(0, count + 1 - keep);
}

// The series on `target` that lose backups with `keep`, and how many each.
inline std::vector<AutoSeries> auto_losses(const std::vector<AutoSeries> &series,
                                           const std::string &target, int keep)
{
    std::vector<AutoSeries> out;
    for (const AutoSeries &s : series)
    {
        const int gone = s.mount == target ? auto_gone(s.count, keep) : 0;
        if (gone <= 0)
            continue;
        AutoSeries x = s;
        x.count = gone;
        out.push_back(x);
    }
    return out;
}

// The whole number that goes with `keep` on `target`.
inline int auto_total_gone(const std::vector<AutoSeries> &series, const std::string &target,
                           int keep)
{
    int n = 0;
    for (const AutoSeries &s : auto_losses(series, target, keep))
        n += s.count;
    return n;
}

} // namespace hui::ps5cc
