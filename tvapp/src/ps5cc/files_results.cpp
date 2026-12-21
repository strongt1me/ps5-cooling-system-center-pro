// ps5cc - The words of Dateien's "Ergebnisse", "Größte Dateien" and the QR code for the browser.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ps5cc/files_results.hpp"

#include "ps5cc/files_search.hpp"
#include "ps5cc/playtime_rules.hpp"

#include <cctype>

namespace hui::ps5cc
{

namespace
{

// "Kopiert", "Verschoben", "Gelöscht" for a job that ended well; "Kopieren" … for the others.
const char *done_word(const std::string &kind)
{
    return kind == "files_move"     ? "Verschoben"
           : kind == "files_delete" ? "Gel\xC3\xB6scht"
           : kind == "files_unpack" ? "Entpackt"
                                    : "Kopiert";
}

const char *verb(const std::string &kind)
{
    return kind == "files_move"     ? "Verschieben"
           : kind == "files_delete" ? "L\xC3\xB6schen"
           : kind == "files_unpack" ? "Entpacken"
                                    : "Kopieren";
}

bool inside(const std::string &path, const std::string &root)
{
    if (root == "/")
        return !path.empty() && path[0] == '/';
    return path == root || (path.size() > root.size() && path.compare(0, root.size(), root) == 0 &&
                            path[root.size()] == '/');
}

std::size_t code_points(const std::string &s)
{
    std::size_t n = 0;
    for (const char c : s)
        n += (static_cast<unsigned char>(c) & 0xC0) != 0x80 ? 1 : 0;
    return n;
}

} // namespace

std::string fs_when(std::int64_t t, std::int64_t now, int tz_min)
{
    const std::int64_t day = play_day(t, tz_min), today = play_day(now, tz_min);
    const std::string clock = play_clock(t, tz_min);
    if (day == today)
        return "heute " + clock;
    if (day == today - 1)
        return "gestern " + clock;
    // "17.12." of the date, without the year
    return play_date(t, tz_min).substr(0, 6) + " " + clock;
}

std::string fs_result_names(const HistoryEntry &e)
{
    if (e.first.empty())
        return e.title;
    if (e.items > 1)
        return e.first + " und " + std::to_string(e.items - 1) + " weitere";
    return e.first;
}

bool fs_result_bad(const HistoryEntry &e)
{
    return e.result == "failed";
}

std::string fs_result_state(const HistoryEntry &e)
{
    if (e.result == "failed")
        return std::string(verb(e.kind)) + " gescheitert";
    if (e.result == "cancelled")
        return std::string(verb(e.kind)) + " abgebrochen";
    if (e.skipped > 0)
        return std::string(done_word(e.kind)) + ", " + std::to_string(e.skipped) +
               " \xC3\xBC"
               "bersprungen";
    if (!e.error.empty())
        return std::string(done_word(e.kind)) + ", teilweise";
    return done_word(e.kind);
}

std::string fs_result_label(const HistoryEntry &e)
{
    // a job that went well names what it took; the others say how they ended
    if (e.result == "done" && e.skipped <= 0 && e.error.empty())
        return std::string(done_word(e.kind)) + ": " + fs_result_names(e);
    return fs_result_state(e);
}

std::string fs_result_target(const HistoryEntry &e)
{
    if (e.kind == "files_delete")
        return e.from;
    if (!e.dest.empty())
        return e.dest;
    // lines before 20.12.2026: "nach /mnt/usb0"
    if (e.detail.rfind("nach /", 0) == 0)
        return e.detail.substr(5);
    return {};
}

std::string fs_largest_area(const std::string &folder, const std::vector<FsPlace> &places)
{
    std::string best;
    for (const FsPlace &p : places)
    {
        if (p.path.empty() || p.path == "/")
            continue;
        if (inside(folder, p.path) && p.path.size() > best.size())
            best = p.path;
    }
    return best.empty() ? "/data" : best;
}

std::string fs_area_label(const std::string &path, const std::vector<FsPlace> &places)
{
    for (const FsPlace &p : places)
    {
        if (p.path == path && !p.label.empty())
            return p.label;
    }
    return "Dieser Ordner: " + path;
}

std::string fs_common_folder(const std::vector<std::string> &paths)
{
    std::string folder;
    for (std::size_t i = 0; i < paths.size(); ++i)
    {
        const std::string parent = fs_parent_of(paths[i]);
        if (i == 0)
            folder = parent;
        else if (parent != folder)
            return {};
    }
    return folder;
}

bool fs_is_archive(const std::string &name)
{
    std::string s = name;
    for (char &c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    std::size_t digits = 0;
    while (digits < s.size() && s[s.size() - 1 - digits] >= '0' && s[s.size() - 1 - digits] <= '9')
        ++digits;
    const auto ends = [&s](const char *with)
    {
        const std::string w = with;
        return s.size() > w.size() && s.compare(s.size() - w.size(), w.size(), w) == 0;
    };
    if (digits == 2 || digits == 3)
    {
        s.resize(s.size() - digits);
        return ends(".z") || (digits == 3 && (ends(".zip.") || ends(".7z.")));
    }
    return digits == 0 && (ends(".zip") || ends(".7z"));
}

std::vector<std::string> fs_cut_lines(const std::string &text, std::size_t width)
{
    std::vector<std::string> out;
    std::string line;
    std::size_t at = 0;
    while (at <= text.size())
    {
        std::size_t end = text.find(' ', at);
        if (end == std::string::npos)
            end = text.size();
        std::string word = text.substr(at, end - at);
        at = end + 1;
        if (word.empty())
            continue;
        // a word longer than a line (a path) is cut between code points
        while (code_points(word) > width)
        {
            if (!line.empty())
            {
                out.push_back(line);
                line.clear();
            }
            std::size_t cut = 0, n = 0;
            while (cut < word.size() && n < width)
            {
                ++cut;
                while (cut < word.size() && (static_cast<unsigned char>(word[cut]) & 0xC0) == 0x80)
                    ++cut;
                ++n;
            }
            out.push_back(word.substr(0, cut));
            word.erase(0, cut);
        }
        if (word.empty())
            continue;
        if (line.empty())
            line = word;
        else if (code_points(line) + 1 + code_points(word) <= width)
            line += " " + word;
        else
        {
            out.push_back(line);
            line = word;
        }
    }
    if (!line.empty())
        out.push_back(line);
    return out;
}

} // namespace hui::ps5cc
