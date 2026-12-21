// ps5cc - The older copies of the app the update also replaces (selfcopies.c of the app).
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later
//
// GET /api/v1/update names every older copy of the app in an autoloader's folder (a USB stick or
// the console's data) and the copies the Payload Manager installed from the app's source. The
// update question lists those older than the new version; the new version replaces the chosen ones
// about 20 s after its start. Copies nobody decided about are asked for once by the running version
// ("Ersetzen" / "Nicht ersetzen"). The words are the web app's (web/app.js alCheck, alPending), so
// both faces share one dictionary.

#pragma once

#include "ps5cc/data.hpp"

#include <string>
#include <vector>

namespace hui::ps5cc
{

// Reads the copies' fields of GET /api/v1/update into u: copies, copies_target, copies_pending,
// copies_scanning, copies_job, self_size, self_kept. Leaves them as they are when json is no
// object.
void read_self_copies(const std::string &json, SelfUpdate &u);

// The copies the update to u.latest also replaces: those found for that version.
std::vector<SelfCopy> copies_for_update(const SelfUpdate &u);
// Whether the search for those copies is done: it follows the search for the version, so the
// update window waits for it a few seconds and its boxes are there.
bool copies_scanned(const SelfUpdate &u);

// The copies the running version asks about: older than it, not declined, nothing running.
std::vector<SelfCopy> copies_pending(const SelfUpdate &u);

// One short line for a dialog: "USB-Stick usb0 · PS5_Cooling_System_Center_v2.15.2.elf",
// "Daten der Konsole · cooling.elf (v2.14.0)" (the name stays) or
// "Payload Manager · Kopie aus der Quelle der App, v2.15.2". A long file name is cut in its middle.
std::string copy_line(const SelfCopy &c);
// The muted line under it in a dialog's box, the web page's words: what happens to autoload.txt, or
// that the Payload Manager loads the version target itself.
std::string copy_detail(const SelfCopy &c, const std::string &target);

// The ids of the copies, in their order.
std::vector<std::string> copy_ids(const std::vector<SelfCopy> &copies);

// Whether one of the copies lies in an autoloader's folder (the app writes those itself, with its
// own ELF).
bool any_autoloader(const std::vector<SelfCopy> &copies);
// One of them was added to the Payload Manager by hand: the app's source is entered there for it.
bool any_local(const std::vector<SelfCopy> &copies);

// The body of POST /api/v1/update: {"action": action, "copies": ids, "skip": skip}. "install" and
// "copies_replace" name the ticked boxes in "copies" and the unticked ones in "skip" (those stay; a
// copy that was not shown is asked about later); "copies_skip" names the copies shown (none: all).
std::string copies_body(const std::string &action, const std::vector<std::string> &ids,
                        const std::vector<std::string> &skip);

} // namespace hui::ps5cc
