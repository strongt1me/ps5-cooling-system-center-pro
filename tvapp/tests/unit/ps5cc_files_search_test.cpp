// ps5cc - Tests for the search rule of the Dateien area: the same names as on the console.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ps5cc/files_search.hpp"

#include <gtest/gtest.h>

namespace hui::ps5cc
{
namespace
{

TEST(FilesSearch, PartOfTheNameWithoutCase)
{
    EXPECT_TRUE(fs_name_matches("notiz", "Meine NOTIZEN.txt"));
    EXPECT_TRUE(fs_name_matches("TXT", "notizen.txt"));
    EXPECT_TRUE(fs_name_matches("(1)", "datei (1).txt"));
    EXPECT_FALSE(fs_name_matches("notizx", "notiz.txt"));
    EXPECT_TRUE(fs_name_matches("", "alles"));
}

TEST(FilesSearch, WildcardsMatchTheWholeName)
{
    EXPECT_TRUE(fs_name_matches("*.pkg", "Spiel.PKG"));
    EXPECT_FALSE(fs_name_matches("*.pkg", "spiel.pkg.bak"));
    EXPECT_TRUE(fs_name_matches("PPSA?????", "PPSA04933"));
    EXPECT_FALSE(fs_name_matches("PPSA?????", "PPSA04933.exfat"));
    EXPECT_TRUE(fs_name_matches("a*b*c", "aXXbYYc"));
    EXPECT_FALSE(fs_name_matches("a.b", "axb")); // a dot is a dot
}

TEST(FilesSearch, UmlautsWithoutCase)
{
    EXPECT_TRUE(fs_name_matches("\xC3\xA4pfel", "\xC3\x84pfel-\xC3\x9C"
                                                "bersicht.txt")); // äpfel / Äpfel-Übersicht
    EXPECT_TRUE(fs_name_matches("\xC3\xBC"
                                "ber",
                                "\xC3\x9C"
                                "ber.txt")); // über / Über
}

TEST(FilesSearch, ParentOfAPath)
{
    EXPECT_EQ(fs_parent_of("/data/a/b.txt"), "/data/a");
    EXPECT_EQ(fs_parent_of("/data"), "/");
    // "Pfad öffnen" of a game: its folder, or the one its image lies in
    EXPECT_EQ(fs_folder_of_game("/data/homebrew/PPSA00010"), "/data/homebrew/PPSA00010");
    EXPECT_EQ(fs_folder_of_game("/mnt/usb0/homebrew/Alpha v1.0"), "/mnt/usb0/homebrew/Alpha v1.0");
    EXPECT_EQ(fs_folder_of_game("/mnt/usb0/homebrew/Alpha v1.0.FFPKG"), "/mnt/usb0/homebrew");
    EXPECT_EQ(fs_folder_of_game("/data/Alpha.exfat"), "/data");
    EXPECT_EQ(fs_parent_of("/ntfs0/x"), "/ntfs0");
}

TEST(FilesSearch, SystemArea)
{
    EXPECT_TRUE(fs_system_path("/"));
    EXPECT_TRUE(fs_system_path("/user/app"));
    EXPECT_TRUE(fs_system_path("/mnt"));
    EXPECT_TRUE(fs_system_path("/mnt/sandbox"));
    EXPECT_TRUE(fs_system_path("/dataX"));
    EXPECT_TRUE(fs_system_path("/mnt/usb"));
    EXPECT_FALSE(fs_system_path("/data"));
    EXPECT_FALSE(fs_system_path("/data/homebrew"));
    EXPECT_FALSE(fs_system_path("/mnt/usb0"));
    EXPECT_FALSE(fs_system_path("/mnt/usb12/x"));
    EXPECT_FALSE(fs_system_path("/mnt/ext1/games"));
    EXPECT_FALSE(fs_system_path("/ntfs0"));
}

TEST(FilesSearch, ModeAsText)
{
    EXPECT_EQ(fs_mode_text(0755), "rwxr-xr-x (755)");
    EXPECT_EQ(fs_mode_text(0644), "rw-r--r-- (644)");
    EXPECT_EQ(fs_mode_text(0700), "rwx------ (700)");
    EXPECT_EQ(fs_mode_text(0), "--------- (000)");
    EXPECT_EQ(fs_mode_text(04777), "rwxrwxrwx (777)"); // only the nine access bits
}

// "Pfad eingeben" (20.12.2026): made plain as the web page does it.
TEST(FilesSearch, TypedPath)
{
    EXPECT_EQ(fs_typed_path("  /data//homebrew/./PPSA00001-app/ "), "/data/homebrew/PPSA00001-app");
    EXPECT_EQ(fs_typed_path("/"), "/");
    EXPECT_EQ(fs_typed_path("///"), "/");
    EXPECT_EQ(fs_typed_path("/a/.."), "/");
    EXPECT_EQ(fs_typed_path("/a/b/../c"), "/a/c");
    EXPECT_EQ(fs_typed_path("/../.."), "/");
    EXPECT_EQ(fs_typed_path("/mnt/usb0/Ordner mit Leerzeichen"),
              "/mnt/usb0/Ordner mit Leerzeichen");
    EXPECT_EQ(fs_typed_path("/data/Bilder/..."), "/data/Bilder/..."); // three dots are a name
    // not from the root: refused
    EXPECT_EQ(fs_typed_path("data"), "");
    EXPECT_EQ(fs_typed_path(""), "");
    EXPECT_EQ(fs_typed_path("   "), "");
    EXPECT_EQ(fs_typed_path("./data"), "");
}

// A name of a pinned folder, as src/fm_bookmarks.inc takes it.
TEST(FilesSearch, BookmarkLabel)
{
    EXPECT_EQ(fs_bookmark_label("  Bilder "), "Bilder");
    EXPECT_EQ(fs_bookmark_label(""), "");
    EXPECT_EQ(fs_bookmark_label("   "), "");
    EXPECT_EQ(fs_bookmark_label(std::string(40, 'a')), std::string(40, 'a'));
    EXPECT_EQ(fs_bookmark_label(std::string(41, 'a')), "");
    // characters, not bytes: 40 umlauts are 80 bytes and still allowed
    std::string umlauts;
    for (int i = 0; i < 40; ++i)
        umlauts += "\xC3\x84";
    EXPECT_EQ(fs_bookmark_label(umlauts), umlauts);
    EXPECT_EQ(fs_bookmark_label(umlauts + "\xC3\x84"), "");
    EXPECT_EQ(fs_bookmark_label("Zeile\nzwei"), "");
    EXPECT_EQ(fs_bookmark_label("Tab\tdrin"), "");
}

} // namespace
} // namespace hui::ps5cc
