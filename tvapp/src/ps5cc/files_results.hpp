// ps5cc - The words of Dateien's "Ergebnisse", "Größte Dateien" and the QR code for the browser.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Stufe 2 of the file manager's tools taken over from BFpilot (ItsBlurf, MIT; only the ideas, the
// code is new), 20.12.2026. Kept apart from the page so that the tests reach them without a screen.

#pragma once

#include "ps5cc/data.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace hui::ps5cc
{

// "heute 14:02", "gestern 21:08", "17.12. 09:30" for t (seconds since 1970) seen at now.
std::string fs_when(std::int64_t t, std::int64_t now, int tz_min);

// A job of "Ergebnisse" in one menu line: "Kopiert: Urlaubsfoto.jpg und 2 weitere", "Verschoben,
// 2 übersprungen", "Kopieren gescheitert", "Löschen abgebrochen".
std::string fs_result_label(const HistoryEntry &e);
// How it ended, without the names: "Kopiert", "Verschoben, 2 übersprungen", "Kopiert, teilweise",
// "Kopieren gescheitert", "Löschen abgebrochen".
std::string fs_result_state(const HistoryEntry &e);
// Failed: the line is drawn in the danger colour.
bool fs_result_bad(const HistoryEntry &e);
// The names of a job: "Urlaubsfoto.jpg und 2 weitere", or the older lines' "3 Einträge".
std::string fs_result_names(const HistoryEntry &e);
// The folder the job wrote to (copy, move) or took from (delete); "" when the line does not say.
std::string fs_result_target(const HistoryEntry &e);

// The drive (or pinned place) a folder lies on, as "Größte Dateien" walks it at first: the longest
// place that holds it, never "/" (the whole system is not walked); "/data" when none does.
std::string fs_largest_area(const std::string &folder, const std::vector<FsPlace> &places);
// What the area is called in the menu: the place's label, else "Dieser Ordner: <path>".
std::string fs_area_label(const std::string &path, const std::vector<FsPlace> &places);

// A ZIP or 7z by its name, also a part of one ("x.7z.001", "x.z01").
bool fs_is_archive(const std::string &name);

// The folder a QR code opens: the one all paths lie in; "" when they lie in several.
std::string fs_common_folder(const std::vector<std::string> &paths);

// A text cut into lines of at most `width` characters (code points), at spaces where it can: the
// menu draws one line per row and cannot wrap. Give it the text as the dictionary rewrites it
// (gfx::filter_text), so that a translated sentence is cut, not the German one.
std::vector<std::string> fs_cut_lines(const std::string &text, std::size_t width);

} // namespace hui::ps5cc
