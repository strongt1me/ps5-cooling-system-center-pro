// ps5cc - The search of Dateien: which names a term finds, as the console and the web page decide
// it. Copyright (C) 2026 strongt1me SPDX-License-Identifier: GPL-3.0-or-later
//
// 25.11.2026 (user): the folder is filtered while the term is typed; with "Auch Unterordner" the
// console searches below it (POST /api/v1/files/search, src/fm_search.inc). The rule is the same in
// all three places: a term without * and ? matches a part of the name, with them the whole name
// (*.pkg, PPSA?????); upper and lower case are the same (ASCII and the Latin letters with accents).
#pragma once

#include <string>
#include <string_view>

namespace hui::ps5cc
{

// Does the name match the term? An empty term matches everything.
bool fs_name_matches(std::string_view term, std::string_view name);

// The folder a path lies in ("/data/a/b.txt" -> "/data/a", "/x" -> "/").
std::string fs_parent_of(std::string_view path);

// The folder to show for a game: its own, or the one its image file lies in (as the web app's
// "Pfad öffnen").
std::string fs_folder_of_game(const std::string &path);

// Is the path in the console's system area (all but /data, /mnt/usbN, /mnt/extN, /ntfsN), where
// the page warns before changes (as system_area in src/filemgr.c, 11.12.2026)?
bool fs_system_path(std::string_view path);

// Access bits as text and number ("rwxr-xr-x (755)"; 11.12.2026, the rights of an entry).
std::string fs_mode_text(int mode);

// A typed path made plain, as the web page's "Pfad eingeben" (20.12.2026): spaces around it go,
// "//" is one "/", "." goes and ".." takes the folder before it; "" when it does not start with
// "/". "  /data//homebrew/./x/ " -> "/data/homebrew/x", "/a/.." -> "/".
std::string fs_typed_path(std::string_view typed);

// A name for a pinned folder, as src/fm_bookmarks.inc takes it: spaces around it go; it must have
// 1 to 40 characters and no control characters. "" when it is not such a name.
std::string fs_bookmark_label(std::string_view typed);

} // namespace hui::ps5cc
