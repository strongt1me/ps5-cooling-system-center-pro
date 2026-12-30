// ps5cc - Tests of the network places in the file manager (21.12.2026): window, answers, menu.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ps5cc/files_net.hpp"
#include "ps5cc/files_search.hpp"
#include "ps5cc/pages.hpp"
#include "ps5cc_spy_source.hpp"
#include "ui/theme.hpp"

#include <gtest/gtest.h>

#include <memory>
#include <string>

namespace
{

using hui::Action;
using hui::Direction;
using namespace hui::ps5cc;
using hui::ps5cc::testing::SpySource;

// The files page fed by hand: the places with one share, the cursor on it.
struct Rig
{
    Rig() : page(make_files_page())
    {
        set_keyboard_language("de"); // an earlier test may have left another
        spy.hold = {"files_open", "files_post", "files_delete"};
        page->init(hui::ui::themes()[0]);
        data = spy.now();
        data.fs_job = FsJob{}; // the tour of an earlier test may have left a job
        data.fs_net = FsNet{};
        data.fs_bookmarks.clear();
        FsPlace p;
        p.label = "NAS (SMB · Spiele)";
        p.path = "/smb/NAS";
        p.fs = "smb";
        data.fs_places = {p};
        list({}, {});
        page->enter();
        run(0.5f);
    }
    // A folder has been read (or refused).
    void list(const std::string &path, const std::string &code)
    {
        data.fs_list = FsList{};
        data.fs_list.loaded = true;
        data.fs_list.seq = ++seq;
        data.fs_list.path = path;
        data.fs_list.code = code;
        data.fs_list.error = code.empty() ? "" : "Kennwort?";
        tell();
    }
    void tell()
    {
        page->absorb(data);
        run(0.1f);
        step(hui::InputFrame{}, 0.3f); // a window that waits opens with the next frame
    }
    void answer(const std::string &action, bool ok = true)
    {
        FsNet &n = data.fs_net;
        n = FsNet{};
        n.seq = ++seq;
        n.request = request_of(posted());
        n.action = action;
        n.ok = ok;
        n.code = ok ? "" : "smb_login";
        n.error = ok ? "" : "Nein.";
        n.name = "NAS";
        n.path = "/smb/NAS";
        n.server = "10.0.0.2";
        n.share = action == "read" ? "Spiele" : "";
        n.user = "ich";
        n.has_password = true;
        if (action == "shares")
            n.shares = {"a", "b", "c", "d", "e", "f"};
        tell();
    }
    // As the console's side marks its answer: by the body of the request.
    static std::size_t request_of(const std::string &call)
    {
        const std::string head = "files_post|network|";
        return std::hash<std::string>{}(call.size() > head.size() ? call.substr(head.size())
                                                                  : call);
    }
    void run(float seconds)
    {
        for (int i = 0, n = static_cast<int>(seconds * 60.0f); i < n; ++i)
            page->update(1.0f / 60.0f);
    }
    void step(hui::InputFrame input, float seconds)
    {
        input.connected = true;
        page->handle(input, feedback);
        run(seconds);
    }
    void press(Action action)
    {
        hui::InputFrame input;
        input.pressed = input.held = hui::action_bit(action);
        step(input, 0.3f);
    }
    void down(int n = 1)
    {
        for (int i = 0; i < n; ++i)
        {
            hui::InputFrame input;
            input.nav = Direction::down;
            step(input, 0.15f);
        }
    }
    // The place's menu, its row n, then X.
    void choose(int n)
    {
        press(Action::west);
        down(n);
        press(Action::confirm);
    }
    std::string posted() const
    {
        return spy.last("files_post");
    }

    SpySource spy;
    std::unique_ptr<Page> page;
    Snapshot data;
    std::uint64_t seq = 1000;
    hui::ui::Feedback feedback;
};

const char *const kRead = "files_post|network|{\"action\":\"read\",\"name\":\"NAS\"}";

TEST(FilesNet, Paths)
{
    EXPECT_TRUE(is_net_path("/smb/NAS"));
    EXPECT_TRUE(is_net_path("/smb/NAS/a"));
    EXPECT_FALSE(is_net_path("/smbx/NAS"));
    EXPECT_FALSE(is_net_path("/data/smb/NAS"));
    EXPECT_EQ(net_name_of("/smb/Mein NAS/a/b"), "Mein NAS");
    EXPECT_EQ(net_name_of("/smb/NAS"), "NAS");
    EXPECT_EQ(net_name_of("/data"), "");
    EXPECT_FALSE(fs_system_path("/smb/NAS/a"));
    EXPECT_TRUE(fs_system_path("/smbx"));
}

// A password left as it is, is not sent: the console uses the one it knows.
TEST(FilesNet, PasswordInTheRequest)
{
    NetForm f;
    f.server = "nas";
    f.user = "a\"b";
    f.has_password = true;
    EXPECT_EQ(net_request(f, "save").find("password"), std::string::npos);
    EXPECT_NE(net_request(f, "save").find("\"user\":\"a\\\"b\""), std::string::npos);
    EXPECT_EQ(net_password_text(f), "unverändert");
    f.typed_password = true;
    f.password = "x\\y";
    EXPECT_NE(net_request(f, "save").find("\"password\":\"x\\\\y\""), std::string::npos);
    EXPECT_EQ(net_password_text(f), "********");
    f = NetForm{};
    EXPECT_NE(net_request(f, "shares").find("\"password\":\"\""), std::string::npos);
    EXPECT_EQ(net_password_text(f), "keins");
}

TEST(FilesNet, TypingShowsOnlyTheLastCharacter)
{
    EXPECT_EQ(net_typing_text(""), "");
    EXPECT_EQ(net_typing_text("a"), "a");
    EXPECT_EQ(net_typing_text("abc"), "**c");
    EXPECT_EQ(net_typing_text("äöü"), "**ü");
}

TEST(FilesNet, BackToTheFolderOnlyInTheSameShare)
{
    NetForm f;
    f.go = "/Filme";
    f.kind = f.saved_kind = "smb";
    f.server = f.saved_server = "nas";
    f.share = f.saved_share = "a";
    EXPECT_EQ(net_target(f, "/smb/B"), "/smb/B/Filme");
    f.share = "b";
    EXPECT_EQ(net_target(f, "/smb/B"), "/smb/B");
}

// "Verbindung bearbeiten …": read, the shares looked for, a share of the second page chosen,
// opened.
TEST(FilesNet, EditFindChoose)
{
    Rig rig;
    rig.choose(0);
    EXPECT_EQ(rig.posted(), kRead);
    ASSERT_TRUE(rig.page->modal());
    rig.answer("read");
    rig.down(6); // over the fields and the checkbox to "Freigaben suchen"
    rig.press(Action::confirm);
    EXPECT_EQ(rig.posted(),
              "files_post|network|{\"action\":\"shares\",\"kind\":\"smb\",\"old\":\"NAS\","
              "\"server\":\"10.0.0.2\","
              "\"name\":\"NAS\",\"user\":\"ich\",\"share\":\"Spiele\",\"remember\":false}");
    rig.answer("shares");
    rig.down(5); // five shares, then "Weitere Freigaben …"
    rig.press(Action::confirm);
    hui::InputFrame up;
    up.nav = Direction::up;
    rig.step(up, 0.15f);
    rig.press(Action::confirm);
    EXPECT_NE(rig.posted().find("\"action\":\"save\""), std::string::npos);
    EXPECT_NE(rig.posted().find("\"share\":\"f\""), std::string::npos) << rig.posted();
    EXPECT_EQ(rig.posted().find("password"), std::string::npos);
    rig.answer("save");
    EXPECT_EQ(rig.spy.last("files_open"), "files_open|/smb/NAS");
    EXPECT_FALSE(rig.page->modal());
}

// Given up while the console is asked: its answer opens nothing.
TEST(FilesNet, ClosedWindowIgnoresTheAnswer)
{
    Rig rig;
    rig.choose(0);
    rig.answer("read");
    rig.down(7); // "Speichern und öffnen"
    rig.press(Action::confirm);
    EXPECT_NE(rig.posted().find("\"action\":\"save\""), std::string::npos);
    rig.press(Action::back);
    const int opened = rig.spy.count("files_open");
    rig.answer("save");
    EXPECT_EQ(rig.spy.count("files_open"), opened);
    EXPECT_FALSE(rig.page->modal());
}

// Given up while the shares are looked for, and the window opened once more: the late answer
// belongs to the first one (review 30.12.2026). It came before the connection was read and emptied
// the form.
TEST(FilesNet, ALateAnswerIsNotTakenForTheNextWindow)
{
    Rig rig;
    rig.choose(0);
    rig.answer("read");
    rig.down(6);
    rig.press(Action::confirm);
    const std::string shares = rig.posted();
    ASSERT_NE(shares.find("\"action\":\"shares\""), std::string::npos);
    rig.press(Action::back);
    ASSERT_FALSE(rig.page->modal());
    rig.choose(0);
    ASSERT_EQ(rig.posted(), kRead);
    rig.data.fs_net = FsNet{};
    rig.data.fs_net.seq = ++rig.seq;
    rig.data.fs_net.request = Rig::request_of(shares);
    rig.data.fs_net.action = "shares";
    rig.data.fs_net.ok = true;
    rig.data.fs_net.shares = {"a", "b"};
    rig.tell();
    rig.answer("read"); // its own answer still counts: the form is filled and can be saved
    rig.down(7);
    rig.press(Action::confirm);
    EXPECT_NE(rig.posted().find("\"action\":\"save\""), std::string::npos) << rig.posted();
    EXPECT_NE(rig.posted().find("\"server\":\"10.0.0.2\""), std::string::npos) << rig.posted();
}

// Refused: the window stays, with the keyboard for the password one press away.
TEST(FilesNet, RefusedStaysOpen)
{
    Rig rig;
    rig.choose(0);
    rig.answer("read");
    rig.down(7);
    rig.press(Action::confirm);
    rig.answer("save", false);
    ASSERT_TRUE(rig.page->modal());
    const int asked = rig.spy.count("files_post");
    rig.press(Action::confirm); // the password's row: the keyboard, nothing is sent
    EXPECT_EQ(rig.spy.count("files_post"), asked);
    EXPECT_TRUE(rig.page->modal());
    rig.press(Action::back); // back to the window, not out of it
    rig.step(hui::InputFrame{}, 0.3f);
    EXPECT_TRUE(rig.page->modal());
    rig.press(Action::back);
    EXPECT_FALSE(rig.page->modal());
}

// A share whose password is missing asks for it, and leads back to the folder.
TEST(FilesNet, MissingPasswordAsks)
{
    Rig rig;
    rig.list("/smb/NAS/Filme", "smb_login");
    EXPECT_EQ(rig.posted(), kRead);
    ASSERT_TRUE(rig.page->modal());
    rig.answer("read");
    rig.down(5); // from the password to "Speichern und öffnen", over the checkbox and the reason
    rig.press(Action::confirm);
    EXPECT_NE(rig.posted().find("\"action\":\"save\""), std::string::npos) << rig.posted();
    EXPECT_NE(rig.posted().find("\"password\":\"\""), std::string::npos);
    rig.answer("save");
    // the server of the answer to "read" is the saved one: the folder from before
    EXPECT_EQ(rig.spy.last("files_open"), "files_open|/smb/NAS/Filme");
}

// "Art" goes on to FTP: no shares to look for, and a start folder that may stay empty.
TEST(FilesNet, FtpServer)
{
    Rig rig;
    rig.choose(0);
    rig.answer("read");
    hui::InputFrame up;
    up.nav = Direction::up;
    rig.step(up, 0.2f); // from "Adresse" to "Art"
    rig.press(Action::confirm);
    rig.down(7); // server, name, user, password, folder, checkbox, "Speichern und öffnen"
    rig.press(Action::confirm);
    EXPECT_NE(rig.posted().find("\"action\":\"save\",\"kind\":\"ftp\",\"old\":\"NAS\""),
              std::string::npos)
        << rig.posted();
    EXPECT_NE(rig.posted().find("\"share\":\"\""), std::string::npos); // a share is no folder
    rig.data.fs_net = FsNet{};
    rig.data.fs_net.seq = ++rig.seq;
    rig.data.fs_net.request = Rig::request_of(rig.posted());
    rig.data.fs_net.action = "save";
    rig.data.fs_net.ok = true;
    rig.data.fs_net.path = "/ftp/NAS";
    rig.tell();
    EXPECT_EQ(rig.spy.last("files_open"), "files_open|/ftp/NAS");
}

TEST(FilesNet, Kinds)
{
    EXPECT_EQ(net_kind_of("/ftp/Keller/a"), "ftp");
    EXPECT_EQ(net_kind_of("/smb"), "smb");
    EXPECT_EQ(net_kind_of("/ftpx/a"), "");
    EXPECT_EQ(net_kind_of("/data"), "");
    EXPECT_EQ(net_name_of("/ftp/Keller/a"), "Keller");
    EXPECT_EQ(net_name_of("/ftp"), "");
    EXPECT_EQ(net_next_kind("smb"), "ftp");
    EXPECT_EQ(net_next_kind("ftp"), "dav");
    EXPECT_EQ(net_next_kind("dav"), "smb");
    EXPECT_EQ(net_kind_of("/dav/Cloud/a"), "dav");
    EXPECT_EQ(net_kind_of("/davx/a"), "");
    EXPECT_STREQ(net_kind_label("dav"), "WebDAV");
    EXPECT_FALSE(fs_system_path("/dav/Cloud"));
    EXPECT_TRUE(fs_system_path("/davx"));
    EXPECT_EQ(net_next_kind("?"), "smb");
    EXPECT_FALSE(fs_system_path("/ftp/Keller"));
    EXPECT_TRUE(fs_system_path("/ftpx"));
    NetForm f;
    f.kind = "ftp";
    f.saved_kind = "smb";
    f.go = "/Filme";
    EXPECT_EQ(net_target(f, "/ftp/B"), "/ftp/B"); // another kind: the old folder is not in it
}

// "Verbindung entfernen" asks first and deletes no file.
TEST(FilesNet, RemoveAsks)
{
    Rig rig;
    rig.choose(1);
    ASSERT_TRUE(rig.page->modal());
    EXPECT_EQ(rig.spy.count("files_post"), 0);
    rig.press(Action::back);
    EXPECT_EQ(rig.spy.count("files_post"), 0);
    rig.choose(1);
    hui::InputFrame right;
    right.nav = Direction::right;
    rig.step(right, 0.2f);
    rig.press(Action::confirm);
    EXPECT_EQ(rig.posted(), "files_post|network|{\"action\":\"remove\",\"name\":\"NAS\"}");
    EXPECT_EQ(rig.spy.count("files_delete"), 0);
}

} // namespace
