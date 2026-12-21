// ps5cc - Test source: the invented data with a hand on it. It passes every call on to the source
// it wraps, writes down what the screen asked for, and lets a test change what the screen is told.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "ps5cc/data.hpp"

#include <deque>
#include <functional>
#include <string>
#include <type_traits>
#include <vector>

namespace hui::ps5cc::testing
{

// Installs itself as the source for its lifetime (set_source) and gives the old one back after.
//
//     SpySource spy;
//     spy.change = [](Snapshot &d) { d.status.game_id = "PPSA00001"; };
//     ... drive the screen or a page ...
//     EXPECT_EQ(spy.count("launch"), 1);
class SpySource final : public Source
{
  public:
    SpySource() : inner_(source())
    {
        set_source(this);
    }
    ~SpySource() override
    {
        set_source(&inner_);
    }
    SpySource(const SpySource &) = delete;
    SpySource &operator=(const SpySource &) = delete;

    // Applied to every snapshot before the screen gets it; call touch() after replacing it.
    std::function<void(Snapshot &)> change;
    // Every call but fetch, poll_notice and watch, oldest first: "name|argument|argument".
    std::vector<std::string> calls;
    // Notices the screen gets before those of the wrapped source.
    std::deque<Notice> notices;
    // The document of the last save_payload_profiles.
    std::vector<PayloadProfile> profiles;
    // Calls of these names are written down and not passed on: the invented data does not react.
    std::vector<std::string> hold;

    // The next fetch hands out a snapshot although the wrapped source has nothing new.
    void touch()
    {
        ++serial_;
    }
    // The snapshot as the screen gets it now.
    Snapshot now()
    {
        Snapshot out;
        std::uint64_t seen = 0;
        fetch(out, seen);
        return out;
    }
    int count(const std::string &name) const
    {
        int n = 0;
        for (const std::string &c : calls)
            if (c == name || c.rfind(name + "|", 0) == 0)
                ++n;
        return n;
    }
    // The last call of that name ("" when there was none).
    std::string last(const std::string &name) const
    {
        for (auto it = calls.rbegin(); it != calls.rend(); ++it)
            if (*it == name || it->rfind(name + "|", 0) == 0)
                return *it;
        return {};
    }

    bool fetch(Snapshot &out, std::uint64_t &seen) override
    {
        if (inner_.fetch(cache_, inner_seen_))
            ++serial_;
        if (seen == serial_)
            return false;
        out = cache_;
        if (change)
            change(out);
        seen = serial_;
        return true;
    }
    bool poll_notice(Notice &out) override
    {
        if (!notices.empty())
        {
            out = notices.front();
            notices.pop_front();
            return true;
        }
        return inner_.poll_notice(out);
    }
    void tick(float dt) override
    {
        inner_.tick(dt);
    }
    void watch(Watch page) override
    {
        inner_.watch(page);
    }
    void debug_cycle_link() override
    {
        inner_.debug_cycle_link();
    }
    void set_target(int celsius) override
    {
        calls.push_back(std::string("set_target") + "|" + note(celsius));
        if (held("set_target"))
            return;
        inner_.set_target(celsius);
    }
    void launch(const std::string &id) override
    {
        calls.push_back(std::string("launch") + "|" + note(id));
        if (held("launch"))
            return;
        inner_.launch(id);
    }
    void close_game(const std::string &id) override
    {
        calls.push_back(std::string("close_game") + "|" + note(id));
        if (held("close_game"))
            return;
        inner_.close_game(id);
    }
    void remount_game(const std::string &id, const std::string &action) override
    {
        calls.push_back(std::string("remount_game") + "|" + note(id) + "|" + note(action));
        if (held("remount_game"))
            return;
        inner_.remount_game(id, action);
    }
    void cancel_job(JobKind kind) override
    {
        calls.push_back(std::string("cancel_job") + "|" + note(kind));
        if (held("cancel_job"))
            return;
        inner_.cancel_job(kind);
    }
    void open_web_ui() override
    {
        calls.push_back(std::string("open_web_ui"));
        if (held("open_web_ui"))
            return;
        inner_.open_web_ui();
    }
    void open_kraken_page() override
    {
        calls.push_back(std::string("open_kraken_page"));
        if (held("open_kraken_page"))
            return;
        inner_.open_kraken_page();
    }
    void reload() override
    {
        calls.push_back(std::string("reload"));
        if (held("reload"))
            return;
        inner_.reload();
    }
    void retry() override
    {
        calls.push_back(std::string("retry"));
        if (held("retry"))
            return;
        inner_.retry();
    }
    void save_config(const std::string &patch) override
    {
        calls.push_back(std::string("save_config") + "|" + note(patch));
        if (held("save_config"))
            return;
        inner_.save_config(patch);
    }
    void save_game_rule(const GameRule &rule) override
    {
        calls.push_back(std::string("save_game_rule") + "|" + note(rule));
        if (held("save_game_rule"))
            return;
        inner_.save_game_rule(rule);
    }
    void remove_game_rule(const std::string &title_id) override
    {
        calls.push_back(std::string("remove_game_rule") + "|" + note(title_id));
        if (held("remove_game_rule"))
            return;
        inner_.remove_game_rule(title_id);
    }
    void hide_suggestion(const std::string &title_id) override
    {
        calls.push_back(std::string("hide_suggestion") + "|" + note(title_id));
        if (held("hide_suggestion"))
            return;
        inner_.hide_suggestion(title_id);
    }
    void selftest(bool start) override
    {
        calls.push_back(std::string("selftest") + "|" + note(start));
        if (held("selftest"))
            return;
        inner_.selftest(start);
    }
    void power(const std::string &action) override
    {
        calls.push_back(std::string("power") + "|" + note(action));
        if (held("power"))
            return;
        inner_.power(action);
    }
    void start_payload(const PayloadFile &file) override
    {
        calls.push_back(std::string("start_payload") + "|" + note(file));
        if (held("start_payload"))
            return;
        inner_.start_payload(file);
    }
    void copy_payload_file(const PayloadFile &file, bool replace) override
    {
        calls.push_back(std::string("copy_payload_file") + "|" + note(file) +
                        (replace ? "|replace" : ""));
        if (held("copy_payload_file"))
            return;
        inner_.copy_payload_file(file, replace);
    }
    void delete_payload_file(const PayloadFile &file) override
    {
        calls.push_back(std::string("delete_payload_file") + "|" + note(file));
        if (held("delete_payload_file"))
            return;
        inner_.delete_payload_file(file);
    }
    void save_payload_profiles(const std::vector<PayloadProfile> &profiles_in,
                               const std::string &startup) override
    {
        calls.push_back("save_payload_profiles|" + std::to_string(profiles_in.size()) + "|" +
                        startup);
        profiles = profiles_in;
        if (held("save_payload_profiles"))
            return;
        inner_.save_payload_profiles(profiles_in, startup);
    }
    void run_payload_profile(const std::string &id) override
    {
        calls.push_back(std::string("run_payload_profile") + "|" + note(id));
        if (held("run_payload_profile"))
            return;
        inner_.run_payload_profile(id);
    }
    void stop_payload_profile() override
    {
        calls.push_back(std::string("stop_payload_profile"));
        if (held("stop_payload_profile"))
            return;
        inner_.stop_payload_profile();
    }
    void kill_payload(int pid) override
    {
        calls.push_back(std::string("kill_payload") + "|" + note(pid));
        if (held("kill_payload"))
            return;
        inner_.kill_payload(pid);
    }
    void store_action(const std::string &action, const std::string &id) override
    {
        calls.push_back(std::string("store_action") + "|" + note(action) + "|" + note(id));
        if (held("store_action"))
            return;
        inner_.store_action(action, id);
    }
    std::uint64_t request_plan(Tool tool, const std::string &id) override
    {
        calls.push_back(std::string("request_plan") + "|" + note(tool) + "|" + note(id));
        if (held("request_plan"))
            return 0;
        return inner_.request_plan(tool, id);
    }
    void start_tool(Tool tool, const std::string &id, const std::string &body) override
    {
        calls.push_back(std::string("start_tool") + "|" + note(tool) + "|" + note(id) + "|" +
                        note(body));
        if (held("start_tool"))
            return;
        inner_.start_tool(tool, id, body);
    }
    std::uint64_t convert_check(const std::string &body) override
    {
        calls.push_back(std::string("convert_check") + "|" + note(body));
        if (held("convert_check"))
            return 0;
        return inner_.convert_check(body);
    }
    void convert_queue(const std::string &body) override
    {
        calls.push_back(std::string("convert_queue") + "|" + note(body));
        if (held("convert_queue"))
            return;
        inner_.convert_queue(body);
    }
    std::uint64_t orig_plan(const std::string &id) override
    {
        calls.push_back(std::string("orig_plan") + "|" + note(id));
        if (held("orig_plan"))
            return 0;
        return inner_.orig_plan(id);
    }
    std::uint64_t orig_check(const std::string &id, const std::string &dest) override
    {
        calls.push_back(std::string("orig_check") + "|" + note(id) + "|" + note(dest));
        if (held("orig_check"))
            return 0;
        return inner_.orig_check(id, dest);
    }
    void package_action(const std::string &action, const std::string &id) override
    {
        calls.push_back(std::string("package_action") + "|" + note(action) + "|" + note(id));
        if (held("package_action"))
            return;
        inner_.package_action(action, id);
    }
    void split_package(const std::string &id, const std::string &target, int part_mb) override
    {
        calls.push_back(std::string("split_package") + "|" + note(id) + "|" + note(target) + "|" +
                        note(part_mb));
        if (held("split_package"))
            return;
        inner_.split_package(id, target, part_mb);
    }
    void kraken_post(const std::string &json) override
    {
        calls.push_back(std::string("kraken_post") + "|" + note(json));
        if (held("kraken_post"))
            return;
        inner_.kraken_post(json);
    }
    void ps4handover_post(const std::string &json) override
    {
        calls.push_back(std::string("ps4handover_post") + "|" + note(json));
        if (held("ps4handover_post"))
            return;
        inner_.ps4handover_post(json);
    }
    void dumpforge_fetch() override
    {
        calls.push_back(std::string("dumpforge_fetch"));
        if (held("dumpforge_fetch"))
            return;
        inner_.dumpforge_fetch();
    }
    void disc_post(const std::string &route, const std::string &json) override
    {
        calls.push_back(std::string("disc_post") + "|" + note(route) + "|" + note(json));
        if (held("disc_post"))
            return;
        inner_.disc_post(route, json);
    }
    void usb_eject(const std::string &mount) override
    {
        calls.push_back(std::string("usb_eject") + "|" + note(mount));
        if (held("usb_eject"))
            return;
        inner_.usb_eject(mount);
    }
    void usb_eject_rearm() override
    {
        calls.push_back(std::string("usb_eject_rearm"));
        if (held("usb_eject_rearm"))
            return;
        inner_.usb_eject_rearm();
    }
    void playtime_reset() override
    {
        calls.push_back(std::string("playtime_reset"));
        if (held("playtime_reset"))
            return;
        inner_.playtime_reset();
    }
    void fan_trace_save() override
    {
        calls.push_back(std::string("fan_trace_save"));
        if (held("fan_trace_save"))
            return;
        inner_.fan_trace_save();
    }
    void saves_post(const std::string &route, const std::string &json) override
    {
        calls.push_back(std::string("saves_post") + "|" + note(route) + "|" + note(json));
        if (held("saves_post"))
            return;
        inner_.saves_post(route, json);
    }
    void backup_delete(const std::string &path) override
    {
        calls.push_back(std::string("backup_delete") + "|" + note(path));
        if (held("backup_delete"))
            return;
        inner_.backup_delete(path);
    }
    void extras_open(const std::string &id) override
    {
        calls.push_back(std::string("extras_open") + "|" + note(id));
        if (held("extras_open"))
            return;
        inner_.extras_open(id);
    }
    void extras_post(const std::string &route, const std::string &json) override
    {
        calls.push_back(std::string("extras_post") + "|" + note(route) + "|" + note(json));
        if (held("extras_post"))
            return;
        inner_.extras_post(route, json);
    }
    void extras_versions(const std::string &lib) override
    {
        calls.push_back(std::string("extras_versions") + "|" + note(lib));
        if (held("extras_versions"))
            return;
        inner_.extras_versions(lib);
    }
    void extras_lz4_plan(const std::string &id, int level, const std::string &profile,
                         const std::string &format) override
    {
        calls.push_back(std::string("extras_lz4_plan") + "|" + note(id) + "|" + note(level) + "|" +
                        note(profile) + "|" + note(format));
        if (held("extras_lz4_plan"))
            return;
        inner_.extras_lz4_plan(id, level, profile, format);
    }
    void library_tools_fetch() override
    {
        calls.push_back(std::string("library_tools_fetch"));
        if (held("library_tools_fetch"))
            return;
        inner_.library_tools_fetch();
    }
    void system_post(const std::string &route, const std::string &json) override
    {
        calls.push_back(std::string("system_post") + "|" + note(route) + "|" + note(json));
        if (held("system_post"))
            return;
        inner_.system_post(route, json);
    }
    void risky_measure() override
    {
        calls.push_back(std::string("risky_measure"));
        if (held("risky_measure"))
            return;
        inner_.risky_measure();
    }
    void library_tools_post(const std::string &route, const std::string &json) override
    {
        calls.push_back(std::string("library_tools_post") + "|" + note(route) + "|" + note(json));
        if (held("library_tools_post"))
            return;
        inner_.library_tools_post(route, json);
    }
    void klog_record(bool on) override
    {
        calls.push_back(std::string("klog_record") + "|" + note(on));
        if (held("klog_record"))
            return;
        inner_.klog_record(on);
    }
    void set_username(const std::string &name) override
    {
        calls.push_back(std::string("set_username") + "|" + note(name));
        if (held("set_username"))
            return;
        inner_.set_username(name);
    }
    void apply_avatar(const std::string &file) override
    {
        calls.push_back(std::string("apply_avatar") + "|" + note(file));
        if (held("apply_avatar"))
            return;
        inner_.apply_avatar(file);
    }
    void apply_own_avatar(const std::string &path) override
    {
        calls.push_back(std::string("apply_own_avatar") + "|" + note(path));
        if (held("apply_own_avatar"))
            return;
        inner_.apply_own_avatar(path);
    }
    void restore_avatar() override
    {
        calls.push_back(std::string("restore_avatar"));
        if (held("restore_avatar"))
            return;
        inner_.restore_avatar();
    }
    void account_action(const std::string &action, const std::string &name, int slot) override
    {
        calls.push_back(std::string("account_action") + "|" + note(action) + "|" + note(name) +
                        "|" + note(slot));
        if (held("account_action"))
            return;
        inner_.account_action(action, name, slot);
    }
    void klog_save(const std::string &text) override
    {
        calls.push_back(std::string("klog_save") + "|" + note(text));
        if (held("klog_save"))
            return;
        inner_.klog_save(text);
    }
    void klog_files_clear() override
    {
        calls.push_back(std::string("klog_files_clear"));
        if (held("klog_files_clear"))
            return;
        inner_.klog_files_clear();
    }
    void files_open(const std::string &path) override
    {
        calls.push_back(std::string("files_open") + "|" + note(path));
        if (held("files_open"))
            return;
        inner_.files_open(path);
    }
    void files_post(const std::string &route, const std::string &json) override
    {
        calls.push_back(std::string("files_post") + "|" + note(route) + "|" + note(json));
        if (held("files_post"))
            return;
        inner_.files_post(route, json);
    }
    void files_conflict(const std::string &choice) override
    {
        calls.push_back(std::string("files_conflict") + "|" + note(choice));
        if (held("files_conflict"))
            return;
        inner_.files_conflict(choice);
    }
    void files_delete(const std::vector<std::string> &paths) override
    {
        calls.push_back(std::string("files_delete") + "|" + note(paths));
        if (held("files_delete"))
            return;
        inner_.files_delete(paths);
    }
    void files_view(const std::string &path) override
    {
        calls.push_back(std::string("files_view") + "|" + note(path));
        if (held("files_view"))
            return;
        inner_.files_view(path);
    }
    void files_size(const std::string &path) override
    {
        calls.push_back(std::string("files_size") + "|" + note(path));
        if (held("files_size"))
            return;
        inner_.files_size(path);
    }
    void files_write(const std::string &path, const std::string &text) override
    {
        calls.push_back(std::string("files_write") + "|" + note(path) + "|" + note(text));
        if (held("files_write"))
            return;
        inner_.files_write(path, text);
    }
    void files_picture(const std::string &path, int quarters) override
    {
        calls.push_back(std::string("files_picture") + "|" + note(path) + "|" + note(quarters));
        if (held("files_picture"))
            return;
        inner_.files_picture(path, quarters);
    }
    void files_search(const std::string &path, const std::string &term) override
    {
        calls.push_back(std::string("files_search") + "|" + note(path) + "|" + note(term));
        if (held("files_search"))
            return;
        inner_.files_search(path, term);
    }
    void files_results() override
    {
        calls.push_back(std::string("files_results"));
        if (held("files_results"))
            return;
        inner_.files_results();
    }
    void files_largest(const std::string &path) override
    {
        calls.push_back(std::string("files_largest") + "|" + note(path));
        if (held("files_largest"))
            return;
        inner_.files_largest(path);
    }
    void files_largest_cancel() override
    {
        calls.push_back(std::string("files_largest_cancel"));
        if (held("files_largest_cancel"))
            return;
        inner_.files_largest_cancel();
    }
    void files_handoff(const std::string &path, const std::vector<std::string> &names) override
    {
        calls.push_back(std::string("files_handoff") + "|" + note(path) + "|" + note(names));
        if (held("files_handoff"))
            return;
        inner_.files_handoff(path, names);
    }
    void set_backdrop(const std::string &area, BackdropMode mode) override
    {
        calls.push_back(std::string("set_backdrop") + "|" + note(area) + "|" + note(mode));
        if (held("set_backdrop"))
            return;
        inner_.set_backdrop(area, mode);
    }
    void delete_backdrop(const std::string &area) override
    {
        calls.push_back(std::string("delete_backdrop") + "|" + note(area));
        if (held("delete_backdrop"))
            return;
        inner_.delete_backdrop(area);
    }
    void quit_app() override
    {
        calls.push_back(std::string("quit_app"));
        if (held("quit_app"))
            return;
        inner_.quit_app();
    }
    void selfupdate_action(const std::string &action) override
    {
        calls.push_back("selfupdate " + action);
        inner_.selfupdate_action(action);
    }
    void selfupdate_copies(const std::string &action, const std::vector<std::string> &ids,
                           const std::vector<std::string> &skip) override
    {
        std::string call = "selfupdate " + action;
        for (const std::string &id : ids)
            call += " " + id;
        for (const std::string &id : skip)
            call += " -" + id;
        calls.push_back(call);
        inner_.selfupdate_copies(action, ids, skip);
    }

  private:
    bool held(const char *name) const
    {
        for (const std::string &h : hold)
            if (h == name)
                return true;
        return false;
    }
    static std::string note(const std::string &v)
    {
        return v;
    }
    static std::string note(int v)
    {
        return std::to_string(v);
    }
    static std::string note(bool v)
    {
        return v ? "1" : "0";
    }
    // a payload file by where it lies and its name: "usb:nanodns_v0.4.elf"
    static std::string note(const PayloadFile &v)
    {
        return v.source + ":" + v.name;
    }
    static std::string note(const std::vector<std::string> &v)
    {
        std::string out;
        for (const std::string &one : v)
            out += (out.empty() ? "" : ",") + one;
        return out;
    }
    template <typename T> static std::string note(const T &v)
    {
        if constexpr (std::is_enum_v<T>)
            return std::to_string(static_cast<int>(v));
        else
            return "?";
    }

    Source &inner_;
    Snapshot cache_;
    std::uint64_t inner_seen_ = 0;
    std::uint64_t serial_ = 1;
};

} // namespace hui::ps5cc::testing
