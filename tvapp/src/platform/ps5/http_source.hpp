// ps5cc - The console app's data over HTTP (127.0.0.1:8086), on a thread of its own.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "ps5cc/data.hpp"

#include <atomic>
#include <deque>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

struct cJSON;

namespace hui::ps5cc
{

class HttpSource final : public Source
{
  public:
    // Starts the worker thread (1 MiB stack). Call once.
    void start();

    bool fetch(Snapshot &out, std::uint64_t &seen) override;
    bool poll_notice(Notice &out) override;
    void set_target(int celsius) override;
    void launch(const std::string &id) override;
    void close_game(const std::string &id) override;
    void remount_game(const std::string &id, const std::string &action) override;
    void cancel_job(JobKind kind) override;
    void open_web_ui() override;
    void open_kraken_page() override;
    void reload() override;
    void retry() override;
    void watch(Watch page) override;
    void save_config(const std::string &patch) override;
    void save_game_rule(const GameRule &rule) override;
    void remove_game_rule(const std::string &title_id) override;
    void hide_suggestion(const std::string &title_id) override;
    void selftest(bool start) override;
    void power(const std::string &action) override;
    void start_payload(const PayloadFile &file) override;
    void copy_payload_file(const PayloadFile &file, bool replace) override;
    void delete_payload_file(const PayloadFile &file) override;
    void save_payload_profiles(const std::vector<PayloadProfile> &profiles,
                               const std::string &startup) override;
    void run_payload_profile(const std::string &id) override;
    void stop_payload_profile() override;
    void kill_payload(int pid) override;
    void store_action(const std::string &action, const std::string &id) override;
    std::uint64_t convert_check(const std::string &body) override;
    void convert_queue(const std::string &body) override;
    std::uint64_t orig_plan(const std::string &id) override;
    std::uint64_t orig_check(const std::string &id, const std::string &dest) override;
    void set_backdrop(const std::string &area, BackdropMode mode) override;
    void package_action(const std::string &action, const std::string &id) override;
    void split_package(const std::string &id, const std::string &target, int part_mb) override;
    void kraken_post(const std::string &json) override;
    void ps4handover_post(const std::string &json) override;
    void emu_post(const std::string &json) override;
    void dumpforge_fetch() override;
    void disc_post(const std::string &route, const std::string &json) override;
    void usb_eject(const std::string &mount) override;
    void usb_eject_rearm() override;
    void delete_backdrop(const std::string &area) override;
    void playtime_reset() override;
    void fan_trace_save() override;
    void saves_post(const std::string &route, const std::string &json) override;
    void backup_delete(const std::string &path) override;
    void extras_open(const std::string &id) override;
    void extras_post(const std::string &route, const std::string &json) override;
    void extras_versions(const std::string &lib) override;
    void extras_lz4_plan(const std::string &id, int level, const std::string &profile,
                         const std::string &format) override;
    void library_tools_fetch() override;
    void library_tools_post(const std::string &route, const std::string &json) override;
    void system_post(const std::string &route, const std::string &json) override;
    void risky_measure() override;
    void klog_record(bool on) override;
    void set_username(const std::string &name) override;
    void apply_avatar(const std::string &file) override;
    void apply_own_avatar(const std::string &path) override;
    void restore_avatar() override;
    void account_action(const std::string &action, const std::string &name, int slot) override;
    void klog_save(const std::string &text) override;
    void klog_files_clear() override;
    void files_open(const std::string &path) override;
    void files_post(const std::string &route, const std::string &json) override;
    void files_conflict(const std::string &choice) override;
    void files_delete(const std::vector<std::string> &paths) override;
    void files_view(const std::string &path) override;
    void files_size(const std::string &path) override;
    void files_write(const std::string &path, const std::string &text) override;
    void files_search(const std::string &path, const std::string &term) override;
    void files_picture(const std::string &path, int quarters) override;
    void files_results() override;
    void files_largest(const std::string &path) override;
    void files_largest_cancel() override;
    void files_handoff(const std::string &path, const std::vector<std::string> &names) override;
    void quit_app() override;
    void selfupdate_action(const std::string &action) override;
    void selfupdate_copies(const std::string &action, const std::vector<std::string> &ids,
                           const std::vector<std::string> &skip) override;
    std::uint64_t request_plan(Tool tool, const std::string &id) override;
    void start_tool(Tool tool, const std::string &id, const std::string &body) override;

    // The workers; public only for the thread entries.
    void run();
    // Plans and starts of the game tools: a plan measures a whole game and may take a minute, so it
    // has a thread of its own and the temperatures keep coming meanwhile.
    void run_tools();
    // The download of KrakenMount / Dump Forge (minutes): a thread of its own, so that plans,
    // checks and starts of the tool thread do not wait behind it (audit 15.11.2026).
    void run_engine_fetch(const std::string &id, const std::string &body);
    // One POST of the Extras window (route below /api/v1/). The check for a newer AMPR EMU NG asks
    // GitHub and takes up to three minutes: that one runs on a thread of its own, the status poll
    // (temperatures, target, power) does not wait behind it (audit 01.12.2026).
    void run_extras_post(const std::string &route, const std::string &text);

  private:
    struct Request
    {
        enum class Kind
        {
            target,
            launch,
            close,
            remount,
            cancel,
            web,
            reload,
            config,
            rule,
            suggest_hide,
            selftest,
            power,
            payload_start,
            payload_kill,
            payload_post, // value: 0 copy, 1 delete, 2 profiles, 3 run, 4 stop; id: the name shown
            store,
            backdrop,
            package,
            disc,
            eject,
            playtime_reset,
            trace_save,
            saves,
            backup_delete,
            extras_post,
            extras_versions,
            extras_plan,
            lib_tools,
            lib_tools_post,
            sys_post,
            selfupd_post,
            risky,
            klog_record,
            profile_name,
            avatar_apply,
            avatar_restore,
            account_post,
            klog_save,
            klog_clear,
            fs_open,
            fs_post,
            fs_delete,
            fs_view,
            fs_size,
            fs_write,
            fs_search,
            fs_picture, // id: the path; value: quarter turns
            fs_results,
            fs_largest,        // id: the path to walk, "" to ask for the state
            fs_largest_cancel, //
            fs_handoff,        // id: the folder; text: the names as a JSON array
            orig_plan,         // id: the title; value: the ticket
            orig_check,        // id: the title; text: the folder; value: the ticket
        } kind;
        int value = 0;
        std::string id;
        std::string text;  // a JSON body, or the store's action
        std::string extra; // a second text: the pack format of the plan
    };

    struct ToolRequest
    {
        bool start = false; // false: the plan
        int kind = 0; // 0: a plan or a start; 1: the check before a conversion; 2: the queue of
                      // conversions; 3: KrakenMount or Dump Forge (id: "kraken" or "dumpforge")
        Tool tool = Tool::copy;
        std::string id;
        std::string body;
        std::uint64_t ticket = 0;
    };

    void push(Request request);
    void handle_tool(const ToolRequest &request);
    void handle_engine(
        const ToolRequest &request); // KrakenMount / Dump Forge (a tool request of kind 3)
    void handle_engine_now(const ToolRequest &request);
    void engine_post(const std::string &which, const std::string &json);
    void notice(Notice::Kind kind, std::string title, std::string body = {});
    void set_link(Link link, std::string detail);
    bool connect_phase();
    void handle(const Request &request);
    bool poll_status();
    void poll_library();
    // game folders ShadowMountPlus is registering ("pending" in /api/v1/library, 11.12.2026): said
    // once each, and once more when one is still not registered after two minutes; while there are
    // any, the list's mark is asked every 2 s instead of 5 s (12.12.2026; worker thread only)
    struct PendingGame
    {
        std::string id;
        std::string name;
        std::int64_t born_us = 0; // monotonic time the folder last changed (now - age_s)
        bool stuck_told = false;
    };
    std::vector<PendingGame> pending_games_;
    bool library_pending_ = false;
    void check_pending_stuck(std::int64_t now);
    std::string library_stamp_; // the last mark of GET /api/v1/library/stamp (worker thread only)
    // "backdrops_gen" of GET /api/v1/status (worker thread only): -1 = an app without it
    double backdrops_gen_ = -1;
    void poll_jobs();
    void read_storage_job(const cJSON *root, Job &job);
    void read_delete_job(const cJSON *root, Job &job);
    void poll_history();
    void poll_selfupdate();
    void poll_config();
    void poll_selftest();
    void poll_rules();
    void poll_suggestions();
    void poll_payloads();
    void poll_profiles(bool status_only);
    void poll_store();
    void poll_log();
    void poll_klog();
    void fetch_cover();
    bool poll_backdrops();                               // false: the app did not answer
    void poll_packages(bool scan, bool by_hand = false); // by_hand: a refusal is said
    void poll_package_install();
    void poll_package_split();
    void poll_package_queue();
    void poll_kraken();
    // KrakenMount: the games an old PS4Mount registered (GET /api/v1/ps4handover); true while their
    // hand-over runs.
    bool poll_ps4handover();
    // Emulatoren: GET /api/v1/emu into data_.emu (refresh 1 at the page's opening reads an old
    // catalog again); true while something loads or runs there.
    bool poll_emu(int refresh);
    void poll_dumpforge();
    void poll_storage();
    bool read_usb_eject(UsbEject &out); // GET /api/v1/storage/eject; false when it did not answer
    void poll_usb_eject();              // ... and into data_ (Dateien shows the end of an eject)
    std::string status_raw_;            // the last /status answer, for System (worker thread only)
    void poll_system_extra(bool first);
    int qr_rounds_ = 0; // System rounds since the QR code was last asked for (worker thread only)
    void poll_playtime();
    void poll_curve();
    bool poll_long_history();
    void poll_saves();
    void poll_save_job();
    void poll_game_backups();
    void poll_extras(const std::string &id);
    void poll_library_tools();
    void poll_klog_record();
    void poll_profile();
    void poll_own_pictures();
    void poll_klog_files();
    void open_file(const std::string &what, const std::string &json);
    void look_into_archive(const std::string &json);
    void ask_network(const std::string &json);
    void install_from_files(const std::string &id);
    void poll_fs_places();
    void fetch_picture(const std::string &path, int quarters);
    void poll_fs_list(const std::string &path);
    void poll_fs_job();
    void poll_fs_search();
    void poll_fs_largest();
    void poll_fs_results();
    void poll_disc();
    void poll_dump();
    void poll_dumps(bool scan);
    void fetch_backdrop();
    std::string game_name(const std::string &id);

    std::mutex mutex_;
    Snapshot data_;
    std::string pending_conflict_route_; // the copy or move the app refused for names in the way
                                         // (under mutex_)
    std::string pending_conflict_json_;
    std::deque<Notice> notices_;
    std::deque<Request> requests_;
    std::string extras_id_;     // the game whose extras window is open (under mutex_)
    std::mutex emu_poll_mutex_; // the data thread and the tool thread both ask
    std::deque<ToolRequest> tool_requests_;
    std::uint64_t next_ticket_ = 0;
    // ShadowMountPlus keeps reporting its last job for ever: one that ended is shown only when it
    // ran in this session.
    std::atomic<std::int64_t> storage_seen_{0};
    // An eject was asked for and has not been seen to end: the Dateien page asks the app for
    // nothing about the drives meanwhile (no places, no job), as the System page does not
    // (21.11.2026; the console cuts the drive off with a forced unmount that asks nobody).
    // 0 none, 1 asked for (the request waits in the queue), 2 sent: only a state read after it was
    // sent may say "it is over"
    std::atomic<int> eject_pending_{0};
    // Until when (sys::monotonic_us) the System page does not ask for the drives after an eject:
    // the app sends no command to any drive for a minute after one either (drivetemp.c,
    // 03.12.2026: their temperature goes to the drives as SCSI commands)
    std::atomic<std::int64_t> drives_quiet_until_us_{0};
    std::atomic<unsigned> queue_seq_{
        0}; // counts actions on the convert queue (twice each): a list fetched across one is older
    std::string store_force_id_; // worker thread only: the store entry whose next "install"
                                 // replaces a foreign file
    std::atomic<bool> engine_fetching_{
        false};                            // a download of KrakenMount / Dump Forge is on its way
    std::atomic<bool> ng_fetching_{false}; // the check for a new AMPR EMU NG version is on its way
    std::mutex
        kraken_poll_mutex_; // one question about KrakenMount at a time: the newer answer wins
    // The drives of the last answer about Kraken Mount, mount -> "USB 1" (under
    // kraken_poll_mutex_): the old PS4Mount games name their drive by its mount, as the web page
    // shows them by label.
    std::vector<std::pair<std::string, std::string>> kraken_drive_labels_;
    std::atomic<bool> jobs_wanted_{false}; // a tool started: ask for the jobs at once
    // A backup's delete was started: until then (monotonic us) the list is asked again every two
    // seconds while no delete runs. A small backup is gone before the jobs are ever seen running,
    // and its row stayed until the page was left (review 04.12.2026).
    std::atomic<std::int64_t> backups_recheck_until_{0};
    bool orig_status_missing_ = false; // an older app has no /library/orig/status (worker only)
    bool jobs_cards_missing_ = false;  // an older app has no /api/v1/jobs/cards (worker only)
    bool leaving_for_delete_ = false;  // the app ends itself for a delete (worker thread only)
    bool leaving_for_storage_ = false; // ... or for a move or an unpack of ShadowMountPlus
    std::atomic<bool> library_wanted_{false}; // a job ended: games may have moved or gone
    std::atomic<Watch> watching_{Watch::none};
    std::atomic<bool> config_wanted_{true};
    // The language: the console's system language (read once per connection) and the one whose
    // dictionary the screen has; worker thread only.
    void poll_language();
    int console_language_ = -1;
    bool console_language_read_ = false;
    std::string language_loaded_ = "de";
    std::int64_t language_retry_us_ = 0; // after a failed download: not before this time
    std::int64_t system_retry_us_ = 0;   // after a failed /api/v1/system: not before this time
    bool console_tz_known_ = false;      // the console named its own time zone
    int console_tz_min_ = 0;             // its clock minus UTC (locale.local_offset_min)
    std::atomic<bool> retry_{false};
    bool online_ = false;
    bool payload_sent_ = false;
    // the app went away while it ran: its own copy is sent only after kRestartGraceUs
    bool lost_app_ = false;
    // the running app's version was compared with the one this tile carries
    bool update_checked_ = false;
    bool awaiting_update_ = false; // the tile sent its own app over an older one and waits for it
    std::int64_t starting_since_us_ = 0;
    bool send_payload();      // the embedded ELF to the loader; false when the loader is not there
    bool replace_older_app(); // an older app runs and is idle: send ours; true when it was sent
    int status_failures_ = 0;
    bool reported_silence_ = false;
};

} // namespace hui::ps5cc
