// ps5cc - What the KrakenMount page says about Kraken Mount's state.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The same words as the web page's (web/app.js fpRender). Apart from the page, so that a test can
// read them (ps5cc_pages_test.cpp): "ausgeschaltet" stood there while Kraken Mount rested or
// started (28.12.2026).

#pragma once

#include "ps5cc/data.hpp"

#include <cstddef>
#include <string>

namespace hui::ps5cc
{

// The line under the page's title.
inline std::string kraken_status_line(const KrakenState &k)
{
    // parts divided by " · ": the translator looks each one up (a version number inside a part
    // is a value of a pattern)
    if (!k.loaded)
        return "Wird gefragt …";
    std::string s = "Kraken Mount";
    if (!k.running)
        return s +
               (k.resting    ? " · ruht (Ruhemodus)"
                : k.starting ? " · startet gleich …"
                             : " · ausgeschaltet") +
               " · eingebaut: " + k.embedded_version;
    if (!k.version.empty())
        s += " " + k.version;
    if (k.stopping)
        return s + " · wird beendet …"; // switched off a moment ago: it answers for a few
                                        // seconds more
    if (k.waiting == "shadowmount")
        return s + " · wartet auf ShadowMountPlus";
    if (k.waiting == "kstuff")
        return s + " · wartet auf kstuff";
    if (k.busy)
        return s + " · arbeitet gerade …";
    if (k.paused)
        return s + " · ein Spiel läuft";
    // The count comes first and the line does not end with "Spiele": the translator would take
    // the whole line for the pattern
    // "{0} Spiele" (the version number and all), and a Russian plural is chosen by the digits
    // of {0} (audit 15.11.2026).
    const std::size_t n = k.games.size();
    s = std::to_string(n) + (n == 1 ? " Spiel" : " Spiele") + " · " + s;
    // what the web page says in its note: the cache of the games is built on the internal
    // storage, and that one is nearly full
    if (k.low_space)
        s += " · wenig Platz auf der internen SSD";
    // it runs on from before an update of the app, or was sent by hand (the app never stops it
    // itself): the web page says the same in its note
    if (k.restart_needed)
        s += " · Eine andere Fassung als die eingebaute läuft noch: Zum Wechsel Kraken Mount "
             "aus- und wieder einschalten.";
    // a copy without the app's port change answers on ShadowMountPlus's port (loaded with an
    // older app, or sent by hand): the app's own start moves it (the web page says the same)
    else if (k.smp_port_taken)
        s += " · Kraken Mount antwortet auf dem Port von ShadowMountPlus (eine Fassung ohne "
             "die Änderung der App). Zum Wechsel Kraken Mount aus- und wieder einschalten.";
    return s;
}

// The note while it does not answer although it is there: it rests (0.6.4 and later closes its
// ports for rest mode) or starts. Empty: it runs, or it is switched off.
inline std::string kraken_pause_note(const KrakenState &k)
{
    if (k.running)
        return {};
    if (k.resting)
        return "Kraken Mount ruht: Es hat seine Seite für den Ruhemodus geschlossen und öffnet sie "
               "etwa zehn Sekunden nach dem Aufwachen der Konsole wieder. Bleibt es dabei, Kraken "
               "Mount auf der Seite „Payloads“ beenden und danach wieder einschalten.";
    if (k.starting)
        return "Kraken Mount startet. Das dauert einige Sekunden.";
    return {};
}

// What the list says while it has no games to show.
inline std::string kraken_empty_list(const KrakenState &k)
{
    return !k.loaded    ? "Wird gefragt …"
           : k.resting  ? "Kraken Mount ruht"
           : k.starting ? "Kraken Mount startet …"
           : !k.running ? "Kraken Mount ist ausgeschaltet"
                        : "Keine Spiele gefunden";
}

// ... and its log while it has no lines: a copy that rests or starts is there.
inline std::string kraken_empty_log(const KrakenState &k)
{
    return k.running || k.starting || k.resting ? "Das Protokoll ist leer."
                                                : "Kraken Mount läuft nicht: kein Protokoll.";
}

} // namespace hui::ps5cc
