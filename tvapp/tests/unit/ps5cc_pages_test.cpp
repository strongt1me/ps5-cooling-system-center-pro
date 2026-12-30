// ps5cc - Tests of single pages with a source a test can steer: what a page sends when the data
// changed under an open menu, after a save the console refused, and between two saves.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ps5cc/kraken_texts.hpp"
#include "ps5cc/pages.hpp"
#include "ps5cc_spy_source.hpp"
#include "ui/glyphs.hpp"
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

// A page fed by hand: `data` is what it was last told, tell() tells it again.
struct Rig
{
    explicit Rig(std::unique_ptr<Page> made) : page(std::move(made))
    {
        page->init(hui::ui::themes()[0]);
        data = spy.now();
    }
    void open()
    {
        page->absorb(data);
        page->enter();
        run(0.5f);
    }
    void tell()
    {
        page->absorb(data);
        run(0.1f);
    }
    void run(float seconds)
    {
        for (int i = 0, n = static_cast<int>(seconds * 60.0f); i < n; ++i)
            page->update(1.0f / 60.0f);
    }
    void press(Action action, float seconds = 0.3f)
    {
        hui::InputFrame input;
        input.connected = true;
        input.pressed = input.held = hui::action_bit(action);
        page->handle(input, feedback);
        run(seconds);
    }
    void nav(Direction direction, float seconds = 0.2f)
    {
        hui::InputFrame input;
        input.connected = true;
        input.nav = direction;
        page->handle(input, feedback);
        run(seconds);
    }
    // A frame without input: what a page does by itself when it is asked for its input.
    void idle(float seconds = 0.1f)
    {
        hui::InputFrame input;
        input.connected = true;
        page->handle(input, feedback);
        run(seconds);
    }
    // Down the list until the hint row offers this (false: it never did).
    bool down_to(const std::string &label, int most = 60)
    {
        for (int i = 0; i < most && !offers(label); ++i)
            nav(Direction::down, 0.1f);
        return offers(label);
    }
    // True when the page's hint row offers this.
    bool offers(const std::string &label) const
    {
        hui::ui::Hint hints[8];
        const int n = page->hints(hints);
        for (int i = 0; i < n; ++i)
            if (hints[i].label != nullptr && label == hints[i].label)
                return true;
        return false;
    }

    SpySource spy;
    std::unique_ptr<Page> page;
    Snapshot data;
    hui::ui::Feedback feedback;
};

// A save the console refused: the settings did not change, and the row showed what was asked for.
// It shows what holds again, so the same step asks for the same value (audit 04.12.2026).
TEST(SettingsPage, ARefusedSaveLeavesNoValueStanding)
{
    Rig rig(make_settings_page());
    rig.spy.hold = {"save_config"};
    ASSERT_TRUE(rig.data.config.valid);
    rig.data.config_round = 1;
    rig.open();
    rig.nav(Direction::down);        // "Betriebsart"
    rig.nav(Direction::right, 1.0f); // the next one; saved after a moment
    ASSERT_EQ(rig.spy.count("save_config"), 1);
    const std::string first = rig.spy.last("save_config");
    EXPECT_NE(first.find("\"profile\""), std::string::npos) << first;
    // the answer came, the settings are the old ones
    rig.data.config_round = 2;
    rig.tell();
    rig.nav(Direction::right, 1.0f);
    ASSERT_EQ(rig.spy.count("save_config"), 2);
    EXPECT_EQ(rig.spy.last("save_config"), first);
    // without an answer in between the row keeps the choice: a second step goes on from it
    rig.tell();
    rig.nav(Direction::left, 1.0f);
    ASSERT_EQ(rig.spy.count("save_config"), 3);
    EXPECT_NE(rig.spy.last("save_config"), first);
}

// "Warteschlange starten" does what it says, although the queue started by itself while the menu
// was open: the press read the state anew and paused it (audit 04.12.2026).
TEST(PackagesPage, TheQueueItemDoesWhatItSaid)
{
    Rig rig(make_packages_page());
    rig.spy.hold = {"package_action"};
    rig.data.package_queue.running = false;
    rig.data.package_queue.pause_requested = false;
    rig.data.package_queue.waiting = 2;
    rig.open();
    rig.press(Action::north);
    ASSERT_TRUE(rig.page->modal());
    rig.nav(Direction::down); // "Neu suchen", then the queue
    rig.data.package_queue.running = true;
    rig.tell();
    rig.press(Action::confirm);
    EXPECT_EQ(rig.spy.last("package_action"), "package_action|queue_start|");
    // and the other way round
    rig.spy.calls.clear();
    rig.press(Action::north);
    ASSERT_TRUE(rig.page->modal());
    rig.nav(Direction::down);
    rig.data.package_queue.running = false;
    rig.tell();
    rig.press(Action::confirm);
    EXPECT_EQ(rig.spy.last("package_action"), "package_action|queue_pause|");
}

// The profiles go to the console as one whole document. What the page has just sent holds against
// the console's old list until the console reports it: a second save built on the old list dropped
// the first (audit 04.12.2026).
TEST(PayloadsPage, ASecondSaveBuildsOnTheFirst)
{
    Rig rig(make_payloads_page());
    rig.spy.hold = {"save_payload_profiles"};
    ASSERT_GE(rig.data.payload_profiles.size(), 2u);
    const std::string first_id = rig.data.payload_profiles[0].id;
    const std::string second_id = rig.data.payload_profiles[1].id;
    rig.data.profile_startup = first_id;
    rig.open();
    for (int i = 0; i < 3; ++i)
        rig.press(Action::jump_next); // "Payload-Profile"
    const auto startup_item = [&]()
    {
        rig.press(Action::north);
        ASSERT_TRUE(rig.page->modal());
        rig.nav(Direction::down);
        rig.nav(Direction::down); // "Beim Start der App ausführen" / "Nicht mehr …"
        rig.press(Action::confirm);
    };
    rig.nav(Direction::down); // the second profile
    startup_item();
    ASSERT_EQ(rig.spy.count("save_payload_profiles"), 1);
    EXPECT_EQ(rig.spy.last("save_payload_profiles"), "save_payload_profiles|2|" + second_id);
    // the console's list is still the old one
    rig.tell();
    startup_item();
    ASSERT_EQ(rig.spy.count("save_payload_profiles"), 2);
    EXPECT_EQ(rig.spy.last("save_payload_profiles"), "save_payload_profiles|2|");
    // the console has caught up with the page; what it says from now on counts again
    rig.data.profile_startup.clear();
    rig.tell();
    rig.data.profile_startup = second_id; // set in the browser
    rig.tell();
    startup_item();
    ASSERT_EQ(rig.spy.count("save_payload_profiles"), 3);
    EXPECT_EQ(rig.spy.last("save_payload_profiles"), "save_payload_profiles|2|");
}

// A USB file whose name the internal folder already has (05.12.2026): the Square button asks first,
// "Abbrechen" (which has the focus) sends nothing, "Ersetzen" copies with `replace`. A USB file
// with a new name is copied at once, as before.
TEST(PayloadsPage, AUsbFileReplacesTheInternalOneOnlyAfterTheQuestion)
{
    Rig rig(make_payloads_page());
    rig.spy.hold = {"copy_payload_file"};
    rig.open();
    ASSERT_TRUE(rig.down_to("Intern ersetzen"));
    rig.press(Action::west);
    ASSERT_TRUE(rig.page->modal());
    rig.press(Action::confirm); // "Abbrechen"
    EXPECT_FALSE(rig.page->modal());
    EXPECT_EQ(rig.spy.count("copy_payload_file"), 0);
    rig.press(Action::west);
    ASSERT_TRUE(rig.page->modal());
    rig.press(Action::back);
    EXPECT_FALSE(rig.page->modal());
    EXPECT_EQ(rig.spy.count("copy_payload_file"), 0);
    rig.press(Action::west);
    rig.nav(Direction::right);
    rig.press(Action::confirm); // "Ersetzen"
    EXPECT_FALSE(rig.page->modal());
    ASSERT_EQ(rig.spy.count("copy_payload_file"), 1);
    EXPECT_EQ(rig.spy.last("copy_payload_file"), "copy_payload_file|usb:nanodns_v0.4.elf|replace");
}

// A USB file with a name of its own goes in at once, without `replace`.
TEST(PayloadsPage, AUsbFileWithANewNameIsCopiedAtOnce)
{
    Rig rig(make_payloads_page());
    rig.spy.hold = {"copy_payload_file"};
    rig.open();
    ASSERT_TRUE(rig.down_to("Intern kopieren"));
    rig.press(Action::west);
    EXPECT_FALSE(rig.page->modal());
    ASSERT_EQ(rig.spy.count("copy_payload_file"), 1);
    EXPECT_EQ(rig.spy.last("copy_payload_file"), "copy_payload_file|usb:ps5debug_v1.0b5.elf");
}

// A backdrop the console refused or never got: the row showed the choice for ever. After 8 s it
// shows what holds, and the X button asks for the same again (audit 04.12.2026).
TEST(StoragePage, ABackdropChoiceWithoutAnswerIsGivenUp)
{
    Rig rig(make_storage_page());
    rig.spy.hold = {"set_backdrop"};
    ASSERT_TRUE(rig.data.backdrops_loaded);
    rig.open();
    for (int i = 0; i < 12 && !rig.offers("Aufklappen"); ++i)
        rig.nav(Direction::down);
    ASSERT_TRUE(rig.offers("Aufklappen"));
    rig.press(Action::confirm);
    rig.nav(Direction::down); // the first area
    rig.press(Action::confirm);
    ASSERT_EQ(rig.spy.count("set_backdrop"), 1);
    const std::string first = rig.spy.last("set_backdrop");
    // nine seconds in which the console goes on reporting the old state
    for (int i = 0; i < 9; ++i)
    {
        rig.run(1.0f);
        rig.tell();
    }
    rig.press(Action::confirm);
    ASSERT_EQ(rig.spy.count("set_backdrop"), 2);
    EXPECT_EQ(rig.spy.last("set_backdrop"), first);
    // until then the choice holds against the old state: the next press goes on from it
    rig.tell();
    rig.press(Action::confirm);
    ASSERT_EQ(rig.spy.count("set_backdrop"), 3);
    EXPECT_NE(rig.spy.last("set_backdrop"), first);
}

// The ids of the packages are new with every search. The focus stays on the package it was on,
// wherever that stands after the search: it stayed on the row number, and the X button installed
// the package that had moved there (audit 04.12.2026).
TEST(PackagesPage, FocusStaysOnThePackageOverANewSearch)
{
    Rig rig(make_packages_page());
    rig.spy.hold = {"package_action"};
    const auto package = [](const char *id, const char *file)
    {
        Package p;
        p.id = id;
        p.name = file;
        p.file = file;
        p.drive = "/mnt/usb0";
        p.drive_label = "usb0";
        p.title_id = "PPSA00040";
        p.content_id = std::string("EP0000-PPSA00040_00-") + file;
        p.version = "01.00";
        p.kind = "base";
        p.plat = 5;
        p.size = 1u << 30;
        return p;
    };
    rig.data.package_scan.loaded = true;
    rig.data.package_scan.ever = true;
    rig.data.package_scan.scanning = false;
    rig.data.package_install = PackageInstall();
    rig.data.package_queue = PackageQueue();
    rig.data.packages = {package("1", "alpha.pkg"), package("2", "beta.pkg"),
                         package("3", "gamma.pkg")};
    rig.open();
    rig.nav(Direction::down);
    rig.nav(Direction::down);
    rig.press(Action::confirm);
    ASSERT_EQ(rig.spy.last("package_action"), "package_action|install|3"); // "gamma.pkg"
    // a new search: one more package above, every id another one
    rig.data.packages = {package("1", "aaa.pkg"), package("2", "alpha.pkg"),
                         package("3", "beta.pkg"), package("4", "gamma.pkg")};
    rig.tell();
    rig.press(Action::confirm);
    EXPECT_EQ(rig.spy.last("package_action"), "package_action|install|4");
    // and one where the packages above it are gone
    rig.data.packages = {package("7", "gamma.pkg"), package("8", "zeta.pkg")};
    rig.tell();
    rig.press(Action::confirm);
    EXPECT_EQ(rig.spy.last("package_action"), "package_action|install|7");
}

// Before the console accepts a very big package it reads the package's index, for minutes: the bar
// shows how much of it is there, and none of it is taken for the package itself (21.12.2026).
TEST(PackagesPage, TheBarShowsTheReadingBeforeTheInstallation)
{
    PackageInstall j;
    j.state = "starting";
    j.active = true;
    j.bytes_total = 212315237113.0;
    j.percent = 0;
    EXPECT_EQ(install_percent(j), -1); // nothing known: no "0 %"
    j.index_total = 381709049.0;
    EXPECT_EQ(install_percent(j), 0);
    j.index_read = 190854525.0;
    EXPECT_EQ(install_percent(j), 50);
    j.index_read = j.index_total;
    EXPECT_EQ(install_percent(j), 99); // not done before the console says so
    j.state = "installing";
    j.percent = 12;
    EXPECT_EQ(install_percent(j), 12);
    j.bytes_total = 0.0;
    EXPECT_EQ(install_percent(j), -1);
}

// "Alle … Pakete dieses Titels in die Warteschlange", as on the web page: the game, its updates
// with the older first, then the add-ons; packages of other titles and incomplete ones stay out.
TEST(PackagesPage, AllPackagesOfATitleGoIntoTheQueue)
{
    Rig rig(make_packages_page());
    rig.spy.hold = {"package_action"};
    const auto package =
        [](const char *id, const char *title, const char *kind, const char *version)
    {
        Package p;
        p.id = id;
        p.name = std::string(title) + kind + version;
        p.file = p.name + ".pkg";
        p.drive = "/mnt/usb0";
        p.drive_label = "usb0";
        p.title_id = title;
        p.version = version;
        p.kind = kind;
        p.plat = 5;
        p.size = 1u << 30;
        return p;
    };
    rig.data.package_scan.loaded = true;
    rig.data.package_scan.ever = true;
    rig.data.package_scan.scanning = false;
    rig.data.package_install = PackageInstall();
    rig.data.package_queue = PackageQueue();
    Package part = package("9", "PPSA00040", "dlc", "01.00");
    part.parts_total = 3;
    part.parts_found = 2;
    rig.data.packages = {
        package("1", "PPSA00040", "dlc", "01.00"),   package("2", "PPSA00040", "update", "01.10"),
        package("3", "PPSA00040", "update", "01.9"), package("4", "PPSA00040", "base", "01.00"),
        package("5", "PPSA00041", "base", "01.00"),  part};
    rig.open();
    // the last entry is "Aufteilen …", the one above it the title's (the menu wraps)
    rig.press(Action::north);
    ASSERT_TRUE(rig.page->modal());
    rig.nav(Direction::up);
    rig.nav(Direction::up);
    rig.press(Action::confirm);
    EXPECT_EQ(rig.spy.last("package_action"), "package_action|queue_add|4,3,2,1");
    // a title with one package has no such entry
    rig.spy.calls.clear();
    for (int i = 0; i < 4; ++i)
        rig.nav(Direction::down);
    rig.press(Action::north);
    ASSERT_TRUE(rig.page->modal());
    rig.nav(Direction::up);
    rig.nav(Direction::up);
    rig.press(Action::confirm);
    EXPECT_NE(rig.spy.last("package_action").substr(0, 24), "package_action|queue_add");
}

// "Pfad öffnen" of a game: the file manager starts with that folder, not with its places.
TEST(FilesPage, OpensTheFolderOfAGame)
{
    Rig rig(make_files_page());
    rig.spy.hold = {"files_open"};
    rig.page->show_folder("/mnt/usb0/homebrew", rig.feedback);
    rig.open();
    EXPECT_EQ(rig.spy.count("files_open"), 1);
    EXPECT_EQ(rig.spy.last("files_open"), "files_open|/mnt/usb0/homebrew");
}

// "Dumpen starten" only when the console runs no other game, whichever it is: with a game from
// the library running the button promised a dump the app then refused (audit 04.12.2026).
TEST(DiscPage, DumpAndStartOnlyWithNoOtherGameRunning)
{
    Rig rig(make_disc_page());
    rig.spy.hold = {"launch", "disc_post"};
    ASSERT_FALSE(rig.data.games.empty());
    Game g = rig.data.games[0];
    g.id = "PPSA00030";
    g.name = "Disc Game";
    g.platform = "PS5";
    g.disc = "in";
    g.can_launch = true;
    g.dump.clear();
    g.dump_mounted = false;
    rig.data.games = {g};
    rig.data.games_loaded = true;
    rig.data.dump.loaded = true;
    rig.data.dump.settings.valid = true;
    rig.data.dump.settings.target = "/mnt/usb0";
    rig.data.dump.queue = DumpQueue();
    rig.data.dump.job = DumpJob();
    rig.data.status.game_id.clear();
    rig.open();
    ASSERT_TRUE(rig.down_to("Dumpen starten", 12));
    // a game that is not on this page runs
    rig.data.status.game_id = "PPSA00099";
    rig.tell();
    EXPECT_TRUE(rig.offers("Starten"));
    EXPECT_FALSE(rig.offers("Dumpen starten"));
    rig.press(Action::confirm);
    EXPECT_EQ(rig.spy.last("launch"), "launch|PPSA00030");
    EXPECT_EQ(rig.spy.count("disc_post"), 0);
    // none runs
    rig.data.status.game_id.clear();
    rig.tell();
    ASSERT_TRUE(rig.offers("Dumpen starten"));
    rig.press(Action::confirm);
    EXPECT_EQ(rig.spy.last("disc_post"),
              "disc_post|dump|{\"action\":\"queue_launch\",\"id\":\"PPSA00030\"}");
    EXPECT_EQ(rig.spy.count("launch"), 1);
}

// A game in the queue gets settings of its own, as at the web app's entry: X opens them, a change
// is sent after a moment, "Wie die Dump-Einstellungen" takes them back (08.12.2026, U-10).
TEST(DiscPage, AGameInTheQueueHasSettingsOfItsOwn)
{
    Rig rig(make_disc_page());
    rig.spy.hold = {"disc_post"};
    rig.data.dump.loaded = true;
    rig.data.dump.settings.valid = true;
    rig.data.dump.settings.target = "/mnt/usb0";
    rig.data.dump.job = DumpJob();
    DumpQueueItem q;
    q.id = "PPSA00030";
    q.name = "Disc Game";
    q.state = "pending";
    rig.data.dump.queue = DumpQueue();
    rig.data.dump.queue.items = {q};
    rig.open();
    ASSERT_TRUE(rig.down_to("Einstellungen", 20));
    rig.press(Action::confirm);
    ASSERT_TRUE(rig.page->modal());
    rig.press(Action::confirm, 1.2f); // "Programmdateien entschlüsseln" on, sent after a moment
    ASSERT_EQ(rig.spy.count("disc_post"), 1);
    EXPECT_EQ(rig.spy.last("disc_post"),
              "disc_post|dump|{\"action\":\"queue_set\",\"id\":\"PPSA00030\",\"options\":{"
              "\"decrypt\":true,\"fself\":false,\"backport\":false,\"ps4_backport_level\":4,"
              "\"ps5_backport_level\":1,\"ps4_split\":3}}");
    // the app made it the game's own: the row to take it back is there now
    rig.data.dump.queue.items[0].custom = true;
    rig.data.dump.queue.items[0].decrypt = true;
    rig.tell();
    for (int i = 0; i < 12; ++i)
    {
        rig.nav(Direction::down, 0.1f);
        rig.idle();
    }
    rig.press(Action::confirm);
    ASSERT_EQ(rig.spy.count("disc_post"), 2);
    EXPECT_EQ(rig.spy.last("disc_post"),
              "disc_post|dump|{\"action\":\"queue_set\",\"id\":\"PPSA00030\",\"reset\":true}");
    EXPECT_FALSE(rig.page->modal());
    // while the queue runs nothing of it changes
    rig.data.dump.queue.active = true;
    rig.data.dump.queue.current = 0;
    rig.tell();
    EXPECT_FALSE(rig.offers("Einstellungen"));
}

// "Ansehen und einspielen" asks the console what a ZIP is, and the menu opens with the answer.
// Not when the page was left meanwhile: the answer of an earlier visit opened a menu over the page
// the moment it was shown again (audit 04.12.2026).
TEST(SavesPage, AnAnswerFromAnEarlierVisitOpensNoMenu)
{
    Rig rig(make_saves_page());
    rig.spy.hold = {"saves_post"};
    ASSERT_FALSE(rig.data.saves.zips.empty());
    rig.data.saves.plan = SaveImportPlan();
    rig.data.saves.job = SaveJob();
    rig.open();
    // the ZIP files are in the part "Andere Konsole" (22.12.2026): the fourth row of the start
    for (int i = 0; i < 3; ++i)
        rig.nav(Direction::down, 0.1f);
    rig.press(Action::confirm);
    ASSERT_TRUE(rig.down_to("Ansehen und einspielen"));
    rig.press(Action::confirm);
    ASSERT_EQ(rig.spy.count("saves_post"), 1);
    EXPECT_EQ(rig.spy.last("saves_post").rfind("saves_post|import/plan|", 0), 0u);
    // the page stays open: the answer opens the menu
    const SaveZip zip = rig.data.saves.zips.front();
    SaveImportPlan plan;
    plan.key = zip.mount + "|" + zip.name;
    plan.ready = true;
    plan.answer = 1;
    plan.importable = false;
    plan.why = "foreign";
    rig.data.saves.plan = plan;
    rig.tell();
    rig.idle();
    ASSERT_TRUE(rig.page->modal());
    rig.press(Action::back);
    ASSERT_FALSE(rig.page->modal());
    // asked again, and the page is left before the answer comes
    rig.data.saves.plan = SaveImportPlan();
    rig.tell();
    rig.press(Action::confirm);
    ASSERT_EQ(rig.spy.count("saves_post"), 2);
    EXPECT_FALSE(rig.page->modal());
    rig.page->enter(); // shown again
    rig.data.saves.plan = plan;
    rig.tell();
    rig.idle();
    EXPECT_FALSE(rig.page->modal());
    // the answer is there all the same: X shows it at once, without asking again
    rig.press(Action::confirm);
    EXPECT_TRUE(rig.page->modal());
    EXPECT_EQ(rig.spy.count("saves_post"), 2);
}

// A look at a ZIP that failed (a slow drive, no answer) is asked for again with the next press, and
// the old refusal does not open the menu meanwhile (review 30.12.2026: it stayed "unreadable").
TEST(SavesPage, AZipThatCouldNotBeReadIsLookedAtAgain)
{
    Rig rig(make_saves_page());
    rig.spy.hold = {"saves_post"};
    rig.data.saves.plan = SaveImportPlan();
    rig.data.saves.job = SaveJob();
    rig.open();
    for (int i = 0; i < 3; ++i)
        rig.nav(Direction::down, 0.1f);
    rig.press(Action::confirm);
    ASSERT_TRUE(rig.down_to("Ansehen und einspielen"));
    rig.press(Action::confirm);
    ASSERT_EQ(rig.spy.count("saves_post"), 1);
    const SaveZip zip = rig.data.saves.zips.front();
    SaveImportPlan plan;
    plan.key = zip.mount + "|" + zip.name;
    plan.ready = true;
    plan.answer = 1;
    plan.error = "Die App hat nicht rechtzeitig geantwortet.";
    rig.data.saves.plan = plan;
    rig.tell();
    rig.idle();
    ASSERT_TRUE(rig.page->modal());
    rig.press(Action::back);
    rig.press(Action::confirm);
    EXPECT_EQ(rig.spy.count("saves_post"), 2);
    rig.idle();
    EXPECT_FALSE(rig.page->modal()); // still the old answer
    plan.answer = 2;
    plan.error.clear();
    plan.why = "foreign";
    rig.data.saves.plan = plan;
    rig.tell();
    rig.idle();
    EXPECT_TRUE(rig.page->modal());
}

// The automatic backup after a game ends (07.12.2026): its row on the start opens its menu (since
// 22.12.2026, as "Einstellen" in the web app); on or off goes at once (nothing is confirmed twice),
// and the last of the counts that stay sends 0 ("all").
TEST(SavesPage, TheAutomaticBackupSwitchesAtOnceAndSetsWhatStays)
{
    Rig rig(make_saves_page());
    ASSERT_TRUE(rig.data.saves.automatic.known);
    ASSERT_TRUE(rig.data.saves.automatic.enabled);
    rig.data.saves.job = SaveJob();
    // keep 10: 1, 3, 5, [10], 20, 50, 100, all - four steps down to "all" (the menu wraps round)
    rig.data.saves.automatic.keep = 10;
    rig.data.saves.automatic.keep_max = 100;
    rig.open();
    ASSERT_TRUE(rig.down_to("Einstellen"));
    rig.press(Action::confirm);
    ASSERT_TRUE(rig.page->modal());
    rig.press(Action::confirm);
    ASSERT_EQ(rig.spy.count("saves_post"), 1);
    EXPECT_EQ(rig.spy.last("saves_post"), "saves_post|auto|{\"enabled\":false}");
    EXPECT_FALSE(rig.page->modal());
    // Square: on/off, the drive, how many stay; the last of the counts keeps them all
    rig.press(Action::west);
    ASSERT_TRUE(rig.page->modal());
    rig.nav(Direction::down);
    rig.nav(Direction::down);
    rig.press(Action::confirm);
    ASSERT_TRUE(rig.page->modal());
    for (int i = 0; i < 4; ++i)
        rig.nav(Direction::down, 0.1f);
    rig.press(Action::confirm);
    ASSERT_EQ(rig.spy.count("saves_post"), 2);
    EXPECT_EQ(rig.spy.last("saves_post"), "saves_post|auto|{\"keep\":0}");
}

// ProsperoEden's saves are plain files: they can be picked for a backup, and nothing else is
// offered here (deleting them or a ZIP of them is the file manager's).
TEST(SavesPage, TheEmulatorsSavesHaveNoDeleteAndNoZip)
{
    Rig rig(make_saves_page());
    rig.data.saves.job = SaveJob();
    rig.open();
    rig.press(Action::confirm); // "Jetzt sichern"
    bool found = false;
    for (int i = 0; i < 40 && !found; ++i)
    {
        found = rig.offers("Auswählen") && !rig.offers("Aktionen");
        if (!found)
            rig.nav(Direction::down, 0.1f);
    }
    ASSERT_TRUE(found);
    rig.press(Action::west);
    EXPECT_FALSE(rig.page->modal());
    EXPECT_EQ(rig.spy.count("saves_post"), 0);
    rig.press(Action::confirm);
    EXPECT_TRUE(rig.offers("Abwählen"));
}

// The start of the page (the user's draft D, 22.12.2026): X opens a part, O goes back to the start;
// reading out a ZIP is offered in "Andere Konsole" only, not where this console's backups are made.
TEST(SavesPage, TheStartOpensThePartsAndOGoesBack)
{
    Rig rig(make_saves_page());
    rig.data.saves.job = SaveJob();
    rig.open();
    EXPECT_TRUE(rig.offers("Öffnen"));
    EXPECT_FALSE(rig.offers("Zur Übersicht"));
    rig.press(Action::confirm); // "Jetzt sichern": the games to pick
    EXPECT_TRUE(rig.offers("Zur Übersicht"));
    ASSERT_TRUE(rig.down_to("Aktionen"));
    rig.press(Action::west);
    ASSERT_TRUE(rig.page->modal());
    rig.press(Action::back);
    rig.press(Action::back); // to the start
    EXPECT_FALSE(rig.offers("Zur Übersicht"));
    EXPECT_TRUE(rig.offers("Öffnen"));
    for (int i = 0; i < 3; ++i)
        rig.nav(Direction::down, 0.1f);
    rig.press(Action::confirm); // "Andere Konsole"
    ASSERT_TRUE(rig.offers("Auswählen"));
    rig.press(Action::west); // this one alone, or the drive
    EXPECT_TRUE(rig.page->modal());
    rig.press(Action::back);
    rig.press(Action::back);
    EXPECT_TRUE(rig.offers("Öffnen"));
    EXPECT_EQ(rig.spy.count("saves_post"), 0);
}

// Ticks in "Zurückspielen" (user, 22.12.2026, as in "Jetzt sichern"): X ticks games of one backup,
// X on the backup opens its menu, and the ticked ones go back in one job.
TEST(SavesPage, TickedGamesOfABackupGoBackInOneJob)
{
    Rig rig(make_saves_page());
    rig.data.saves.job = SaveJob();
    rig.data.saves.game_running = false;
    rig.open();
    rig.nav(Direction::down, 0.1f);
    rig.press(Action::confirm); // "Zurückspielen"
    // the first game row, then the next game row of the same backup if there is one
    ASSERT_TRUE(rig.down_to("Auswählen"));
    rig.press(Action::confirm);
    EXPECT_TRUE(rig.offers("Abwählen"));
    rig.press(Action::west); // the backup's menu: one ticked
    ASSERT_TRUE(rig.page->modal());
    rig.press(Action::confirm);
    ASSERT_EQ(rig.spy.count("saves_post"), 1);
    const std::string one = rig.spy.last("saves_post");
    EXPECT_EQ(one.rfind("saves_post|restore|{\"path\":", 0), 0u);
    EXPECT_NE(one.find("\"user\":"), std::string::npos);
    EXPECT_NE(one.find("\"confirm\":true"), std::string::npos);
    EXPECT_FALSE(rig.page->modal());
    rig.data.saves.job = SaveJob();
    rig.tell();
    // all games of a backup with several: "Alle Spiele dieser Sicherung auswählen" (the focus
    // starts there while none is ticked), then the first entry puts them back
    bool several = false;
    for (int i = 0; i < 40 && !several; ++i)
    {
        rig.nav(Direction::down, 0.1f);
        rig.press(Action::west);
        ASSERT_TRUE(rig.page->modal());
        rig.press(Action::confirm);
        if (rig.page->modal())
            rig.press(Action::back);
        rig.press(Action::west);
        ASSERT_TRUE(rig.page->modal());
        rig.press(Action::confirm);
        if (rig.page->modal())
            rig.press(Action::back);
        const std::string last = rig.spy.last("saves_post");
        several = last.rfind("saves_post|restore|", 0) == 0 &&
                  last.find("\"titles\":[") != std::string::npos;
    }
    ASSERT_TRUE(several);
    EXPECT_NE(rig.spy.last("saves_post").find("\"confirm\":true"), std::string::npos);
}

// A backup of many games shows its first twelve and a row that shows them all (22.12.2026): the
// list has no page keys, and the next backup was as many rows away as the backup has games.
TEST(SavesPage, ABigBackupShowsItsFirstGamesAndARowForTheRest)
{
    Rig rig(make_saves_page());
    rig.data.saves.job = SaveJob();
    rig.data.saves.game_running = false;
    SaveBackup big;
    big.created = 2000000000;
    big.path = "/mnt/usb0/PS5-Sicherung/Spielstände/2033-05-18_05-33-20";
    big.mount = "/mnt/usb0";
    big.label = "usb0";
    big.kind = "backup";
    big.this_console = true;
    for (int i = 0; i < 20; ++i)
    {
        SaveTitle t;
        t.uid = "18161531";
        t.id = "PPSA" + std::to_string(10000 + i);
        t.name = "Spiel " + std::to_string(i + 1);
        t.platform = "PS5";
        big.titles.push_back(t);
    }
    rig.data.saves.backups.insert(rig.data.saves.backups.begin(), big);
    rig.open();
    rig.nav(Direction::down, 0.1f);
    rig.press(Action::confirm); // "Zurückspielen": the focus is on the big backup
    int games = 0;
    for (int i = 0; i < 30 && !rig.offers("Alle zeigen"); ++i)
    {
        rig.nav(Direction::down, 0.1f);
        games += rig.offers("Auswählen") ? 1 : 0;
    }
    ASSERT_TRUE(rig.offers("Alle zeigen"));
    EXPECT_EQ(games, 12);
    rig.press(Action::confirm); // every game is a row now, the focus is on the thirteenth
    int rest = 0;
    for (int i = 0; i < 30 && rig.offers("Auswählen"); ++i)
    {
        ++rest;
        rig.nav(Direction::down, 0.1f);
    }
    EXPECT_EQ(rest, 8);
    EXPECT_FALSE(rig.offers("Alle zeigen"));
    EXPECT_EQ(rig.spy.count("saves_post"), 0);
}

// Ticks in "Andere Konsole": X ticks titles, Mehr reads out the ticked ones in one job to the
// drive.
TEST(SavesPage, TickedTitlesAreReadOutInOneJob)
{
    Rig rig(make_saves_page());
    rig.data.saves.job = SaveJob();
    rig.data.saves.game_running = false;
    rig.open();
    for (int i = 0; i < 3; ++i)
        rig.nav(Direction::down, 0.1f);
    rig.press(Action::confirm); // "Andere Konsole"
    ASSERT_TRUE(rig.offers("Auswählen"));
    rig.press(Action::confirm);
    rig.nav(Direction::down, 0.1f);
    rig.press(Action::confirm);
    rig.press(Action::north);
    ASSERT_TRUE(rig.page->modal());
    rig.press(Action::confirm);
    ASSERT_EQ(rig.spy.count("saves_post"), 1);
    const std::string sent = rig.spy.last("saves_post");
    EXPECT_EQ(sent.rfind("saves_post|export|{\"titles\":[", 0), 0u);
    EXPECT_NE(sent.find("\"mount\":"), std::string::npos);
}

// A game that lies on a drive twice (as a folder and as an image) has two rows with one title id.
// The focus stays on the copy it was on when the list is refilled, and "Spiel löschen" names that
// copy: it jumped onto the first row of the id, and the question was about the other one (audit
// 04.12.2026).
TEST(KrakenPage, FocusStaysOnTheCopyNotOnItsTitleId)
{
    Rig rig(make_kraken_page());
    rig.spy.hold = {"kraken_post"};
    const auto game = [](const char *id, const char *name, const char *path)
    {
        KrakenGame g;
        g.title_id = id;
        g.name = name;
        g.version = "01.00";
        g.path = path;
        g.kind = "folder";
        g.packing = "plain";
        g.drive = "usb0";
        g.status = "ready";
        g.size = 1u << 30;
        return g;
    };
    rig.data.kraken = KrakenState();
    rig.data.kraken.loaded = true;
    rig.data.kraken.running = true;
    rig.data.ps4handover = Ps4Handover(); // no old PS4Mount games above them
    KrakenGame copy = game("PPSA00051", "Twin", "/mnt/krakenmount/Twin");
    copy.image = "/mnt/usb0/Twin.ffpkg";
    rig.data.kraken.games = {game("PPSA00050", "Alpha", "/mnt/usb0/Alpha"),
                             game("PPSA00051", "Twin", "/mnt/usb0/Twin"),
                             game("PPSA00052", "Beta", "/mnt/usb0/Beta"), copy};
    rig.open();
    for (int i = 0; i < 3; ++i)
        rig.nav(Direction::down);
    // a game appears above: the list is filled anew
    rig.data.kraken.games.insert(rig.data.kraken.games.begin(),
                                 game("PPSA00049", "Aaa", "/mnt/usb0/Aaa"));
    rig.tell();
    rig.press(Action::west); // "Aktionen"
    ASSERT_TRUE(rig.page->modal());
    rig.nav(Direction::down); // "Neu aufbauen", then "Spiel löschen"
    rig.press(Action::confirm);
    ASSERT_TRUE(rig.page->modal()); // the question; "Abbrechen" has the focus
    EXPECT_EQ(rig.spy.count("kraken_post"), 0);
    rig.nav(Direction::right);
    rig.press(Action::confirm);
    EXPECT_EQ(rig.spy.last("kraken_post"),
              "kraken_post|{\"action\":\"delete\",\"id\":\"PPSA00051\","
              "\"path\":\"/mnt/krakenmount/Twin\"}");
}

// Kraken Mount rests (0.6.4 and later closes its ports for rest mode and opens them again after
// the console woke): it runs, so the page's menu must not start it - a second copy would be sent
// beside it. Switched off, the same entry starts it (28.12.2026).
TEST(KrakenPage, ARestingKrakenMountIsNotStartedAgain)
{
    const auto post_of_first_entry = [](bool starting, bool resting)
    {
        Rig rig(make_kraken_page());
        rig.spy.hold = {"kraken_post"};
        KrakenState k;
        k.loaded = true;
        k.embedded_version = "0.6.5";
        k.starting = starting;
        k.resting = resting;
        rig.data.kraken = k;
        rig.data.ps4handover = Ps4Handover();
        rig.open();
        rig.press(Action::north); // the page's menu; its first entry starts or ends Kraken Mount
        EXPECT_TRUE(rig.page->modal());
        rig.press(Action::confirm);
        EXPECT_EQ(rig.spy.count("kraken_post"), 1);
        return rig.spy.last("kraken_post");
    };
    const std::string start = "kraken_post|{\"action\":\"start\"}";
    const std::string stop = "kraken_post|{\"action\":\"stop\"}";
    // as the web page's switch, which is on for the first three: the app answers what can be done
    EXPECT_EQ(post_of_first_entry(true, true), stop); // it rests (the app sets "starting" too)
    EXPECT_EQ(post_of_first_entry(false, true), stop);
    EXPECT_EQ(post_of_first_entry(true, false), stop); // it starts
    EXPECT_EQ(post_of_first_entry(false, false), start);
}

// The words for each state, the web page's own. "Resting" comes with "starting" set (the app does
// that for a page that does not know the field), so it has to win.
TEST(KrakenPage, SaysWhatKrakenMountDoesWhileItDoesNotAnswer)
{
    const auto has = [](const std::string &text, const char *part)
    { return text.find(part) != std::string::npos; };
    KrakenState k;
    k.loaded = true;
    k.embedded_version = "0.6.5";

    EXPECT_EQ(kraken_status_line(k), "Kraken Mount · ausgeschaltet · eingebaut: 0.6.5");
    EXPECT_EQ(kraken_pause_note(k), "");
    EXPECT_EQ(kraken_empty_list(k), "Kraken Mount ist ausgeschaltet");
    EXPECT_EQ(kraken_empty_log(k), "Kraken Mount läuft nicht: kein Protokoll.");

    k.starting = true;
    EXPECT_EQ(kraken_status_line(k), "Kraken Mount · startet gleich … · eingebaut: 0.6.5");
    EXPECT_EQ(kraken_pause_note(k), "Kraken Mount startet. Das dauert einige Sekunden.");
    EXPECT_EQ(kraken_empty_list(k), "Kraken Mount startet …");
    EXPECT_EQ(kraken_empty_log(k), "Das Protokoll ist leer.");

    k.resting = true;
    EXPECT_EQ(kraken_status_line(k), "Kraken Mount · ruht (Ruhemodus) · eingebaut: 0.6.5");
    EXPECT_TRUE(has(kraken_pause_note(k), "Kraken Mount ruht: "));
    EXPECT_TRUE(has(kraken_pause_note(k), "Seite „Payloads“ beenden"));
    EXPECT_FALSE(has(kraken_pause_note(k), "startet"));
    EXPECT_EQ(kraken_empty_list(k), "Kraken Mount ruht");
    EXPECT_EQ(kraken_empty_log(k), "Das Protokoll ist leer.");

    k.resting = k.starting = false;
    k.running = true;
    k.version = "0.6.5";
    EXPECT_EQ(kraken_pause_note(k), "");
    EXPECT_EQ(kraken_empty_list(k), "Keine Spiele gefunden");
    EXPECT_FALSE(has(kraken_status_line(k), "ausgeschaltet"));
}

// Two games an old PS4Mount registered, both ready to go; Kraken Mount runs. Set by hand: the
// invented data moves its own when the tour of the design hands them over.
Ps4Handover old_games()
{
    Ps4Handover h;
    h.loaded = true;
    h.kraken_running = true;
    for (const char *id : {"CUSA00001", "CUSA00002"})
    {
        Ps4HandoverTitle t;
        t.title_id = id;
        t.name = std::string("Game ") + id;
        t.drive = "usb0";
        t.size = 1u << 30;
        t.updates = 1;
        t.patch = true;
        t.dlc = 2;
        t.files = 4;
        t.ready = true;
        h.titles.push_back(t);
    }
    return h;
}

// The old PS4Mount games (13.12.2026): the row under them hands them all over at once, without a
// question (nothing is deleted); the triangle menu has the same entry.
// The hand-over asks first (14.12.2026): the console unregisters the old tiles and PS4Mount's hold
// folders go. "Abbrechen" has the focus and sends nothing; "Übergeben" sends one request.
TEST(KrakenPage, HandsTheOldPs4MountGamesOverAfterTheQuestion)
{
    Rig rig(make_kraken_page());
    rig.spy.hold = {"ps4handover_post"};
    rig.data.ps4handover = old_games();
    rig.open();
    EXPECT_FALSE(
        rig.offers("Aktionen")); // the focus is on the first old game, not on one of Kraken Mount
    ASSERT_TRUE(rig.down_to("An Kraken Mount übergeben"));
    rig.press(Action::confirm);
    ASSERT_TRUE(rig.page->modal()); // the question
    rig.press(Action::confirm);     // "Abbrechen"
    EXPECT_FALSE(rig.page->modal());
    EXPECT_EQ(rig.spy.count("ps4handover_post"), 0);
    rig.press(Action::confirm);
    ASSERT_TRUE(rig.page->modal());
    rig.nav(Direction::right); // "Übergeben"
    rig.press(Action::confirm);
    EXPECT_FALSE(rig.page->modal());
    ASSERT_EQ(rig.spy.count("ps4handover_post"), 1);
    // the games the question named, not "all" (review 14.12.2026)
    EXPECT_EQ(rig.spy.last("ps4handover_post"),
              "ps4handover_post|{\"ids\":[\"CUSA00001\",\"CUSA00002\"]}");
    // a second press right after it is refused: the job's own state is not there yet, and a second
    // POST would only be answered "läuft schon"; no question opens either
    rig.press(Action::confirm);
    EXPECT_FALSE(rig.page->modal());
    EXPECT_EQ(rig.spy.count("ps4handover_post"), 1);
    // the same from the menu, once the lock after the press has run out: its second entry asks too
    rig.run(4.5f);
    rig.press(Action::north);
    ASSERT_TRUE(rig.page->modal());
    rig.nav(Direction::down);
    rig.press(Action::confirm);
    ASSERT_TRUE(rig.page->modal()); // the question
    EXPECT_EQ(rig.spy.count("ps4handover_post"), 1);
    rig.nav(Direction::right);
    rig.press(Action::confirm);
    EXPECT_FALSE(rig.page->modal());
    EXPECT_EQ(rig.spy.count("ps4handover_post"), 2);
}

// Without Kraken Mount, or while a hand-over runs, the row refuses; the menu's entry too.
TEST(KrakenPage, TheHandOverWaitsForKrakenMountAndForItself)
{
    Rig rig(make_kraken_page());
    rig.spy.hold = {"ps4handover_post"};
    rig.data.ps4handover = old_games();
    rig.data.ps4handover.kraken_running = false;
    rig.open();
    for (int i = 0; i < 8 && rig.spy.count("ps4handover_post") == 0; ++i)
    {
        rig.nav(Direction::down, 0.1f);
        rig.press(Action::confirm, 0.1f);
        if (rig.page->modal()) // the page menu of a row that is no button
            rig.press(Action::back, 0.1f);
    }
    EXPECT_EQ(rig.spy.count("ps4handover_post"), 0);
    EXPECT_FALSE(rig.offers("An Kraken Mount übergeben"));
    rig.data.ps4handover.kraken_running = true;
    rig.data.ps4handover.job_running = true;
    rig.data.ps4handover.total = 2;
    rig.tell();
    rig.press(Action::north);
    ASSERT_TRUE(rig.page->modal());
    rig.nav(Direction::down);
    rig.press(Action::confirm);
    EXPECT_EQ(rig.spy.count("ps4handover_post"), 0);
}

// Nothing to say about old PS4Mount games: no section, the first game of Kraken Mount has the
// focus. Results alone keep the section (and the button stays away).
TEST(KrakenPage, TheSectionComesOnlyWithSomethingToSay)
{
    Rig rig(make_kraken_page());
    rig.data.ps4handover = Ps4Handover();
    rig.data.ps4handover.loaded = true;
    rig.open();
    EXPECT_TRUE(rig.offers("Aktionen"));
    Ps4HandoverResult r;
    r.title_id = "CUSA00001";
    r.ok = true;
    r.message = "Verschoben.";
    rig.data.ps4handover.results = {r};
    rig.tell();
    EXPECT_TRUE(rig.data.ps4handover.shown());
    EXPECT_FALSE(rig.down_to("An Kraken Mount übergeben", 12));
}

// While a profile runs, a line "Läuft: …" stands above the list: the focus stays on the profile X
// was pressed on, so X stops it, and after its end X does not start the neighbour (review of
// 16.12.2026).
TEST(PayloadsPage, TheFocusStaysOnTheProfileThatRuns)
{
    for (int which = 0; which < 2; ++which)
    {
        Rig rig(make_payloads_page());
        rig.spy.hold = {"run_payload_profile", "stop_payload_profile"};
        rig.data.profile_run = {};
        ASSERT_GE(rig.data.payload_profiles.size(), 2u);
        rig.open();
        for (int i = 0; i < 3; ++i)
            rig.press(Action::jump_next);
        for (int i = 0; i < which; ++i)
            rig.nav(Direction::down);
        rig.press(Action::confirm);
        const std::string id = rig.data.payload_profiles[static_cast<std::size_t>(which)].id;
        ASSERT_EQ(rig.spy.last("run_payload_profile"), "run_payload_profile|" + id);
        rig.data.profile_run.running = true;
        rig.data.profile_run.id = id;
        rig.data.profile_run.name = "x";
        rig.data.profile_run.step = 1;
        rig.data.profile_run.total = 3;
        rig.tell();
        EXPECT_TRUE(rig.offers("Anhalten")) << which;
        rig.press(Action::confirm);
        EXPECT_EQ(rig.spy.count("stop_payload_profile"), 1) << which;
        rig.data.profile_run.running = false;
        rig.tell();
        rig.spy.calls.clear();
        rig.press(Action::confirm);
        EXPECT_EQ(rig.spy.last("run_payload_profile"), "run_payload_profile|" + id);
    }
}

// "Anhalten" in the menu of a profile that ends while the menu is open starts nothing (review
// 30.12.2026).
TEST(PayloadsPage, StopInTheMenuNeverStarts)
{
    Rig rig(make_payloads_page());
    rig.spy.hold = {"run_payload_profile", "stop_payload_profile"};
    ASSERT_FALSE(rig.data.payload_profiles.empty());
    const std::string id = rig.data.payload_profiles[0].id;
    rig.data.profile_run = {};
    rig.open();
    for (int i = 0; i < 3; ++i)
        rig.press(Action::jump_next);
    rig.press(Action::confirm);
    ASSERT_EQ(rig.spy.last("run_payload_profile"), "run_payload_profile|" + id);
    rig.data.profile_run.running = true;
    rig.data.profile_run.id = id;
    rig.data.profile_run.name = "x";
    rig.data.profile_run.step = 1;
    rig.data.profile_run.total = 3;
    rig.tell();
    rig.spy.calls.clear();
    rig.press(Action::north);
    ASSERT_TRUE(rig.page->modal());
    rig.data.profile_run.running = false;
    rig.tell();
    rig.press(Action::confirm);
    EXPECT_EQ(rig.spy.count("run_payload_profile"), 0);
    EXPECT_EQ(rig.spy.count("stop_payload_profile"), 0);
    // opened again the item says "Ausführen", and does it
    rig.press(Action::north);
    rig.press(Action::confirm);
    EXPECT_EQ(rig.spy.count("run_payload_profile"), 1);
}

// The same for the profile of the start: chosen elsewhere while the menu was open, "Beim Start der
// App ausführen" took it away again (second look 30.12.2026).
TEST(PayloadsPage, TheStartProfileInTheMenuIsNotTurnedRound)
{
    Rig rig(make_payloads_page());
    rig.spy.hold = {"save_payload_profiles"};
    ASSERT_FALSE(rig.data.payload_profiles.empty());
    rig.data.profile_run = {};
    rig.data.profile_startup.clear();
    rig.open();
    for (int i = 0; i < 3; ++i)
        rig.press(Action::jump_next);
    rig.press(Action::north);
    ASSERT_TRUE(rig.page->modal());
    rig.data.profile_startup = rig.data.payload_profiles[0].id;
    rig.tell();
    rig.nav(Direction::down, 0.1f);
    rig.nav(Direction::down, 0.1f);
    rig.press(Action::confirm);
    EXPECT_EQ(rig.spy.count("save_payload_profiles"), 0);
    // opened again the item says what it does now
    rig.press(Action::north);
    rig.nav(Direction::down, 0.1f);
    rig.nav(Direction::down, 0.1f);
    rig.press(Action::confirm);
    EXPECT_EQ(rig.spy.count("save_payload_profiles"), 1);
}

// The menu of a running disc game offers its add-ons alone, as the browser's "Nur DLC"; without a
// running game under the focus the entry is not there (review of 16.12.2026).
TEST(DiscPage, OnlyTheAddOnsOfTheRunningGame)
{
    for (const bool runs : {true, false})
    {
        Rig rig(make_disc_page());
        rig.spy.hold = {"launch", "disc_post"};
        ASSERT_FALSE(rig.data.games.empty());
        Game g = rig.data.games[0];
        g.id = "PPSA00030";
        g.name = "Disc Game";
        g.platform = "PS5";
        g.disc = "in";
        g.can_launch = true;
        g.dump.clear();
        g.dump_mounted = runs;
        rig.data.games = {g};
        rig.data.games_loaded = true;
        rig.data.dump.loaded = true;
        rig.data.dump.settings.valid = true;
        rig.data.dump.settings.target = "/mnt/usb0";
        rig.data.dump.queue = DumpQueue();
        rig.data.dump.job = DumpJob();
        rig.data.status.game_id = runs ? "PPSA00030" : "";
        rig.open();
        ASSERT_TRUE(rig.down_to(runs ? "Dumpen" : "Dumpen starten", 12));
        bool found = false;
        for (int row = 0; row < 5 && !found; ++row)
        {
            rig.press(Action::north);
            ASSERT_TRUE(rig.page->modal());
            for (int i = 0; i < row; ++i)
                rig.nav(Direction::down, 0.1f);
            rig.press(Action::confirm);
            if (rig.page->modal())
                rig.press(Action::back); // a window of another entry, or a disabled one
            found = rig.spy.last("disc_post") ==
                    "disc_post|dump|{\"action\":\"dlc_only\",\"id\":\"PPSA00030\"}";
        }
        EXPECT_EQ(found, runs);
    }
}

} // namespace
