// ps5cc - Network shares and servers in the file manager (21.12.2026): what the window for one
// holds and sends. Copyright (C) 2026 strongt1me SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <vector>

namespace hui::ps5cc
{

// A path on a share or a server (/smb, /ftp, /dav, then <name>): the app only reads there.
bool is_net_path(const std::string &path);

// "smb", "ftp" or "dav"; "" for any other path.
std::string net_kind_of(const std::string &path);

// "/smb/NAS/Filme" -> "NAS"; "" for any other path.
std::string net_name_of(const std::string &path);

// The kinds in the order the window goes through them, and what it calls them.
std::string net_next_kind(const std::string &kind);
const char *net_kind_label(const std::string &kind);

// The window "Netzwerk verbinden": what was typed, and what the console said.
struct NetForm
{
    std::string kind = "smb";
    std::string old; // the saved connection that is changed; "" for a new one
    std::string go;  // the folder opened afterwards, below the share ("/Filme")
    std::string server;
    std::string name;
    std::string user;
    std::string password;
    std::string share; // ftp, dav: the folder it starts in
    std::string saved_kind;
    std::string saved_server; // as the connection was, to know whether `go` is still in it
    std::string saved_share;
    bool typed_password = false; // else the console keeps using the one it knows
    bool has_password = false;   // the console knows one
    bool remember = false;
    bool asked = false; // the console has named the shares
    std::vector<std::string> shares;
    std::string error;
    std::string busy; // what is under way, shown in the window
};

// The body of POST /api/v1/files/network ("shares" or "save").
std::string net_request(const NetForm &form, const std::string &action);

// How the password is shown: never as it is, not even its length.
std::string net_password_text(const NetForm &form);

// While it is typed: stars, and the last character so that a slip on the keyboard is seen.
std::string net_typing_text(const std::string &password);

// The folder to open once the connection is saved: the one from before only in the same share.
std::string net_target(const NetForm &form, const std::string &path);

} // namespace hui::ps5cc
