// ps5cc - Tests for the translation: exact texts, patterns, inner values, segments, edges, plurals.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ps5cc/i18n.hpp"
#include "ui/fonts.hpp"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace
{

namespace gfx = hui::gfx;
using hui::ps5cc::i18n::as_is;
using hui::ps5cc::i18n::console_language;
using hui::ps5cc::i18n::Entry;
using hui::ps5cc::i18n::plural_word;
using hui::ps5cc::i18n::Translator;

Translator english()
{
    Translator t;
    t.load("en", std::vector<Entry>{
                     {"Kühlung", "Cooling"},
                     {"Dateien", "files"},
                     {"Spiele", "Games"},
                     {"Nicht lesbar: {0}", "Not readable: {0}"},
                     {"{0} {1} gelöscht", "{0} {1} deleted"},
                     {"Kopiere {0} nach {1}", "Copying {0} to {1}"},
                     {"{0} Dateien", "{0} {0|file|files}"},
                     {"Fertig: {0} GB in {1} s", "Done: {0} GB in {1} s"},
                     {"Satz mit Punkt {0}.", "Sentence with stop {0}."},
                 });
    return t;
}

TEST(I18n, ExactAndMiss)
{
    Translator t = english();
    EXPECT_EQ(t.translate("Kühlung"), "Cooling");
    EXPECT_EQ(t.translate("Nicht im Wörterbuch"), "Nicht im Wörterbuch");
    EXPECT_EQ(t.translate("68 °C"), "68 °C");
    EXPECT_EQ(t.translate(""), "");
}

TEST(I18n, PatternsAndInnerValues)
{
    Translator t = english();
    EXPECT_EQ(t.translate("Nicht lesbar: /data/x"), "Not readable: /data/x");
    EXPECT_EQ(t.translate("3 Dateien gelöscht"), "3 files deleted");
    EXPECT_EQ(t.translate("Kopiere Spiel nach usb0"), "Copying Spiel to usb0");
    // the app writes numbers the German way; English gets a point, other languages keep the comma
    EXPECT_EQ(t.translate("Fertig: 12,5 GB in 30 s"), "Done: 12.5 GB in 30 s");
    Translator fr;
    fr.load("fr", std::vector<Entry>{{"Fertig: {0} GB in {1} s", "Fini : {0} Go en {1} s"}});
    EXPECT_EQ(fr.translate("Fertig: 12,5 GB in 30 s"), "Fini : 12,5 Go en 30 s");
}

TEST(I18n, ValueNeverSpansASeparator)
{
    Translator t;
    t.load("en", std::vector<Entry>{
                     {"{0} Min.", "{0} min"},
                     {"Stand vor {0} Min.", "As of {0} min ago"},
                     {"{0} Zusatzinhalte", "{0} add-ons"},
                     {"Spiel und {0} Zusatzinhalte", "Game and {0} add-ons"},
                     {"{0} Payloads", "{0} payloads"},
                     {"{0} Ordner", "{0} folder(s)"},
                     {"Ordner", "Folder"},
                 });
    // "{0} Min." and "{0} Zusatzinhalte" must not take "6 Payloads · Stand vor 40" as their value:
    // each piece is translated for itself
    EXPECT_EQ(t.translate("6 Payloads · Stand vor 40 Min."), "6 payloads · As of 40 min ago");
    EXPECT_EQ(t.translate("CUSA10001 · Spiel und 2 Zusatzinhalte"),
              "CUSA10001 · Game and 2 add-ons");
    // nor end at one: the delete question's line names a folder, it does not count folders
    // (the name's quotation marks become English ones, see GermanQuotesTakeTheMarksOfTheLanguage)
    EXPECT_EQ(t.translate("„homebrew“ · Ordner"), "“homebrew” · Folder");
    EXPECT_EQ(t.translate("3 Ordner"), "3 folder(s)");
    // a value without a separator still matches as before
    EXPECT_EQ(t.translate("12 Min."), "12 min");
}

// The notes of a job stand one after the other: each sentence reads as it does alone, whatever
// short pattern would find a word in the middle (review of 22.12.2026).
TEST(I18n, SentencesOfAChainAreLookedUpBeforeAPatternTakesAWord)
{
    Translator t;
    t.load("en", std::vector<Entry>{
                     {"{0} · {1} Einträge{2}", "{0} · {1} entries{2}"},
                     {"{0} · {1} frei{2}", "{0} · {1} free{2}"},
                     {"Seit dem Zählen fehlen Einträge; sie sind nicht in der Datei.",
                      "Since counting, entries are missing; they are not in the file."},
                     {"Bei {0} Spielen gab es keinen Stand.", "{0} games had no state."},
                     {"Weitere Hinweise stehen im Protokoll.", "Further notes are in the log."},
                 });
    EXPECT_EQ(t.translate("Weitere Hinweise stehen im Protokoll. · Seit dem Zählen fehlen "
                          "Einträge; sie sind nicht in der Datei."),
              "Further notes are in the log. · Since counting, entries are missing; they are not "
              "in the file.");
    EXPECT_EQ(t.translate("Bei 2 Spielen gab es keinen Stand. · Weitere Hinweise stehen im "
                          "Protokoll."),
              "2 games had no state. · Further notes are in the log.");
    // what such a pattern is for stays as it was
    EXPECT_EQ(t.translate("usb0 · 12 Einträge"), "usb0 · 12 entries");
    EXPECT_EQ(t.translate("usb0 · 30 GB frei"), "usb0 · 30 GB free");
}

TEST(I18n, Plurals)
{
    Translator t = english();
    EXPECT_EQ(t.translate("1 Dateien"), "1 file");
    EXPECT_EQ(t.translate("7 Dateien"), "7 files");
    EXPECT_EQ(plural_word("ru", "1", {"a", "b", "c"}), "a");
    EXPECT_EQ(plural_word("ru", "22", {"a", "b", "c"}), "b");
    EXPECT_EQ(plural_word("ru", "12", {"a", "b", "c"}), "c");
    EXPECT_EQ(plural_word("ru", "1,5", {"a", "b", "c"}), "b");
    EXPECT_EQ(plural_word("fr", "0", {"x", "y"}), "x");
    EXPECT_EQ(plural_word("en", "0", {"x", "y"}), "y");
}

TEST(I18n, SegmentsEdgesAndMarks)
{
    Translator t = english();
    EXPECT_EQ(t.translate("Kühlung · Spiele"), "Cooling · Games");
    EXPECT_EQ(t.translate("  Kühlung · "), "  Cooling · ");
    EXPECT_EQ(t.translate("Kühlung:"), "Cooling:");
    EXPECT_EQ(t.translate("Kühlung\nSpiele"), "Cooling\nGames");
    // a value that ends in a full stop does not double the sentence's own
    EXPECT_EQ(t.translate("Satz mit Punkt Ende."), "Sentence with stop Ende.");
}

TEST(I18n, ChainsAreLookedUpLinkByLink)
{
    Translator t;
    t.load("en", std::vector<Entry>{{"Pause {0} s", "Wait {0} s"},
                                    {"Kopiere {0} nach {1}", "Copying {0} to {1}"}});
    EXPECT_EQ(t.translate("a.elf \xE2\x86\x92 Pause 2 s \xE2\x86\x92 b.elf"),
              "a.elf \xE2\x86\x92 Wait 2 s \xE2\x86\x92 b.elf");
    // a wrapped line keeps its arrow at the end or the start
    EXPECT_EQ(t.translate("a.elf \xE2\x86\x92 Pause 2 s \xE2\x86\x92"),
              "a.elf \xE2\x86\x92 Wait 2 s \xE2\x86\x92");
    EXPECT_EQ(t.translate("\xE2\x86\x92 Pause 1.5 s"), "\xE2\x86\x92 Wait 1.5 s");
    // a pattern with the arrow inside its value still wins over the chain
    EXPECT_EQ(t.translate("Kopiere x \xE2\x86\x92 y nach z"), "Copying x \xE2\x86\x92 y to z");
    // names alone stay as they are
    EXPECT_EQ(t.translate("a.elf \xE2\x86\x92 b.elf"), "a.elf \xE2\x86\x92 b.elf");
}

TEST(I18n, ApplyKeepsItsViewAndOffWithoutDictionary)
{
    Translator t = english();
    const std::string german = "Spiele";
    EXPECT_EQ(t.apply(german), "Games");
    EXPECT_EQ(t.apply(german), "Games");
    t.frame();
    Translator off;
    off.load("de", {});
    EXPECT_FALSE(off.active());
    EXPECT_EQ(off.apply(german).data(), german.data());
}

// A share called "Spiele" is found on its server under that name only (21.12.2026).
TEST(I18n, ANameAsItIsStaysInEveryLanguage)
{
    Translator t;
    t.load("en", {{"Spiele", "Games"}, {"Freigabe: {0}", "Share: {0}"}});
    EXPECT_EQ(t.apply("Freigabe: Spiele"), "Share: Games");
    const std::string shown(t.apply("Freigabe: " + as_is("Spiele")));
    EXPECT_EQ(shown, "Share: " + as_is("Spiele"));
    EXPECT_EQ(t.apply(shown), shown); // measured, then drawn: a second time through the filter
    EXPECT_EQ(t.apply(as_is("Spiele")), as_is("Spiele"));
}

TEST(I18n, FilterReachesFontsAndCountsChanges)
{
    Translator t = english();
    const unsigned before = gfx::text_filter_generation();
    gfx::set_text_filter(&t);
    EXPECT_NE(gfx::text_filter_generation(), before); // kept layouts see the new dictionary
    EXPECT_EQ(gfx::filter_text("Spiele"), "Games");
    gfx::set_text_filter(nullptr);
    EXPECT_EQ(gfx::filter_text("Spiele"), "Spiele");
}

TEST(I18n, ATranslationIsNotTranslatedAgain)
{
    Translator t;
    t.load("en", std::vector<Entry>{{"Profil", "Profile"}, {"Profile", "Profiles"}});
    EXPECT_EQ(t.translate("Profil"), "Profile");
    EXPECT_EQ(t.translate("Profile"), "Profile"); // drawn again after fitting: stays
    EXPECT_EQ(t.translate("Profile..."), "Profile...");

    gfx::set_text_filter(&t);
    {
        const gfx::RawText raw; // pieces of a text already rewritten go through as given
        EXPECT_EQ(gfx::filter_text("Profil"), "Profil");
    }
    EXPECT_EQ(gfx::filter_text("Profil"), "Profile");
    gfx::set_text_filter(nullptr);
}

// Headings in capitals (form steps, labels of caps themes): ui::upper translates first, so the
// dictionary needs the text as written in the code, not its capitals (22.11.2026: "3. WOHIN?"
// stayed German in the English fullscreen app).
TEST(I18n, CapitalsAreTranslatedBeforeTheyBecomeCapitals)
{
    Translator t;
    t.load("en", std::vector<Entry>{{"3. Wohin?", "3. Where to?"},
                                    {"4. Prüfung danach", "4. Check afterwards"},
                                    {"{0} Titel", "{0} titles"}});
    gfx::set_text_filter(&t);
    EXPECT_EQ(hui::ui::upper("3. Wohin?"), "3. WHERE TO?");
    EXPECT_EQ(hui::ui::upper("4. Prüfung danach"), "4. CHECK AFTERWARDS");
    EXPECT_EQ(hui::ui::upper("12 Titel"), "12 TITLES");
    EXPECT_EQ(hui::ui::upper("Nicht im Wörterbuch"), "NICHT IM WÖRTERBUCH");
    {
        const gfx::RawText raw; // a text already rewritten stays as it is
        EXPECT_EQ(hui::ui::upper("3. Wohin?"), "3. WOHIN?");
    }
    gfx::set_text_filter(nullptr);
    EXPECT_EQ(hui::ui::upper("3. Wohin?"), "3. WOHIN?");
}

// A header in normal case finds its own pattern before the general "{0} von {1}" (review of
// 22.11.2026: the running payload profile read "LÄUFT: AUTOSTART (SCHRITT 1 OF 3)").
TEST(I18n, AHeaderFindsItsOwnPatternBeforeAGeneralOne)
{
    Translator t;
    t.load("en", std::vector<Entry>{
                     {"{0} von {1}", "{0} of {1}"},
                     {"Läuft: {0} (Schritt {1} von {2})", "Running: {0} (step {1} of {2})"}});
    gfx::set_text_filter(&t);
    EXPECT_EQ(hui::ui::upper("Läuft: Autostart (Schritt 1 von 3)"),
              "RUNNING: AUTOSTART (STEP 1 OF 3)");
    gfx::set_text_filter(nullptr);
}

// A name the code put between German quotation marks takes those of the language, also where no
// entry took the text (review of 28.11.2026: "Проверить образ · „ASTRO BOT“").
TEST(I18n, GermanQuotesTakeTheMarksOfTheLanguage)
{
    using hui::ps5cc::i18n::localize_quotes;
    EXPECT_EQ(localize_quotes("ru", "Проверить образ · „ASTRO BOT“"),
              "Проверить образ · «ASTRO BOT»");
    EXPECT_EQ(localize_quotes("en", "„A“ and “B”"), "“A” and “B”"); // an English pair stays
    EXPECT_EQ(localize_quotes("fr", "„A“ · 2 GB"), "« A » · 2 GB");
    EXPECT_EQ(localize_quotes("sv", "„A“, „B“"), "”A”, ”B”");
    EXPECT_EQ(localize_quotes("es", "„A“"), "«A»");
    EXPECT_EQ(localize_quotes("de", "„A“"), "„A“");
    // no pair: the mark stays
    EXPECT_EQ(localize_quotes("ru", "„A ohne Ende"), "„A ohne Ende");
    EXPECT_EQ(localize_quotes("ru", "„A „B“"), "„A «B»");

    Translator t;
    t.load("ru", std::vector<Entry>{{"Abbild prüfen", "Проверить образ"}});
    EXPECT_EQ(t.translate("Abbild prüfen · „ASTRO BOT“"), "Проверить образ · «ASTRO BOT»");
    EXPECT_EQ(t.translate("„ASTRO BOT“ · 29,1 GB"), "«ASTRO BOT» · 29,1 GB"); // nothing else found
}

TEST(I18n, ConsoleLanguage)
{
    EXPECT_EQ(console_language(4), "de");
    EXPECT_EQ(console_language(1), "en");
    EXPECT_EQ(console_language(18), "en");
    EXPECT_EQ(console_language(20), "es");
    EXPECT_EQ(console_language(22), "fr");
    EXPECT_EQ(console_language(5), "it");
    EXPECT_EQ(console_language(8), "ru");
    EXPECT_EQ(console_language(13), "sv");
    EXPECT_EQ(console_language(0), "en");
}

} // namespace
