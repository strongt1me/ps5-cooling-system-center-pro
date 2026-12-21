// ps5cc - Network shares in the file manager (21.12.2026): what the window for one holds and sends.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ps5cc/files_net.hpp"

#include <array>
#include <cstddef>

namespace hui::ps5cc
{

namespace
{

// each of three letters: a name begins at the same place in every path
constexpr std::array<const char *, 3> kKinds = {"smb", "ftp", "dav"};

std::string quoted(const std::string &s)
{
    std::string out = "\"";
    for (const char c : s)
    {
        if (c == '"' || c == '\\')
            out += '\\';
        if (static_cast<unsigned char>(c) >= 0x20)
            out += c;
    }
    return out + "\"";
}

} // namespace

std::string net_kind_of(const std::string &path)
{
    for (const char *kind : kKinds)
    {
        const std::string root = std::string("/") + kind;
        if (path == root || path.compare(0, 5, root + "/") == 0)
            return kind;
    }
    return {};
}

bool is_net_path(const std::string &path)
{
    return !net_kind_of(path).empty();
}

std::string net_next_kind(const std::string &kind)
{
    for (std::size_t i = 0; i < kKinds.size(); ++i)
        if (kind == kKinds[i])
            return kKinds[(i + 1) % kKinds.size()];
    return kKinds[0];
}

const char *net_kind_label(const std::string &kind)
{
    return kind == "ftp" ? "FTP" : kind == "dav" ? "WebDAV" : "SMB (Windows-Freigabe, NAS)";
}

std::string net_name_of(const std::string &path)
{
    if (path.size() < 6 || !is_net_path(path))
        return {};
    const std::size_t end = path.find('/', 5);
    return path.substr(5, end == std::string::npos ? end : end - 5);
}

std::string net_request(const NetForm &form, const std::string &action)
{
    std::string out = "{\"action\":" + quoted(action) + ",\"kind\":" + quoted(form.kind) +
                      ",\"old\":" + quoted(form.old) + ",\"server\":" + quoted(form.server) +
                      ",\"name\":" + quoted(form.name) + ",\"user\":" + quoted(form.user) +
                      ",\"share\":" + quoted(form.share) +
                      ",\"remember\":" + (form.remember ? "true" : "false");
    if (form.typed_password || !form.has_password)
        out += ",\"password\":" + quoted(form.password);
    return out + "}";
}

std::string net_password_text(const NetForm &form)
{
    if (form.typed_password)
        return form.password.empty() ? "keins" : "********";
    return form.has_password ? "unverändert" : "keins";
}

std::string net_typing_text(const std::string &password)
{
    std::size_t last = password.size();
    while (last > 0 && (static_cast<unsigned char>(password[last - 1]) & 0xC0) == 0x80)
        --last;
    if (last > 0)
        --last; // the first byte of the last character
    std::string out;
    for (std::size_t i = 0; i < last; ++i)
        if ((static_cast<unsigned char>(password[i]) & 0xC0) != 0x80)
            out += '*';
    return out + password.substr(last);
}

std::string net_target(const NetForm &form, const std::string &path)
{
    const bool same = form.kind == form.saved_kind && form.server == form.saved_server &&
                      form.share == form.saved_share;
    return same ? path + form.go : path;
}

} // namespace hui::ps5cc
