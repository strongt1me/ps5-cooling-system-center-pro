// ps5cc - The older copies of the app that the update also replaces.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ps5cc/self_copies.hpp"

#include "third_party/cjson/cJSON.h"

#include <cstddef>

namespace hui::ps5cc
{
namespace
{

std::string str(const cJSON *object, const char *name)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, name);
    return cJSON_IsString(item) && item->valuestring != nullptr ? item->valuestring : "";
}

double num(const cJSON *object, const char *name)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, name);
    return cJSON_IsNumber(item) && item->valuedouble > 0.0 ? item->valuedouble : 0.0;
}

bool flag(const cJSON *object, const char *name)
{
    return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(object, name));
}

// The first and last characters of a long name around "…", cut between whole UTF-8 characters.
std::string short_name(const std::string &name)
{
    constexpr std::size_t kMax = 44;
    constexpr std::size_t kHead = 24;
    constexpr std::size_t kTail = 17;
    if (name.size() <= kMax)
        return name;
    const auto continuation = [&](std::size_t i)
    { return (static_cast<unsigned char>(name[i]) & 0xC0U) == 0x80U; };
    std::size_t head = kHead;
    while (head > 0 && continuation(head))
        --head;
    std::size_t tail = name.size() - kTail;
    while (tail < name.size() && continuation(tail))
        ++tail;
    return name.substr(0, head) + "\xE2\x80\xA6" + name.substr(tail);
}

} // namespace

void read_self_copies(const std::string &json, SelfUpdate &u)
{
    cJSON *root = cJSON_Parse(json.c_str());
    if (!cJSON_IsObject(root))
    {
        cJSON_Delete(root);
        return;
    }
    u.copies.clear();
    const cJSON *item = nullptr;
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(root, "copies"))
    {
        SelfCopy c;
        c.id = str(item, "id");
        if (c.id.empty())
            continue;
        c.kind = str(item, "kind");
        c.place = str(item, "place");
        c.dir = str(item, "dir");
        c.name = str(item, "name");
        c.version = str(item, "version");
        c.line = static_cast<int>(num(item, "line"));
        c.rename = flag(item, "rename");
        c.new_name = str(item, "new_name");
        c.slot = str(item, "slot");
        c.local = flag(item, "local");
        c.declined = flag(item, "declined");
        u.copies.push_back(c);
    }
    u.copies_target = str(root, "copies_target");
    u.copies_pending = flag(root, "copies_pending");
    u.copies_scanning = flag(root, "copies_scanning");
    const cJSON *job = cJSON_GetObjectItemCaseSensitive(root, "copies_job");
    u.copies_job = SelfCopiesJob{};
    if (cJSON_IsObject(job))
    {
        const std::string state = str(job, "state");
        if (!state.empty())
            u.copies_job.state = state;
        u.copies_job.seq = num(job, "seq");
        u.copies_job.at = num(job, "at");
        u.copies_job.text = str(job, "text");
        u.copies_job.message = str(job, "message");
        u.copies_job.done = num(job, "done");
        u.copies_job.total = num(job, "total");
    }
    u.self_size = num(root, "self_size");
    u.self_kept = flag(root, "self_kept");
    cJSON_Delete(root);
}

std::vector<SelfCopy> copies_for_update(const SelfUpdate &u)
{
    if (u.latest.empty() || u.copies_target != u.latest)
        return {};
    return u.copies;
}

bool copies_scanned(const SelfUpdate &u)
{
    return !u.copies_scanning && !u.latest.empty() && u.copies_target == u.latest;
}

std::vector<SelfCopy> copies_pending(const SelfUpdate &u)
{
    std::vector<SelfCopy> out;
    if (!u.copies_pending || u.current.empty() || u.copies_target != u.current ||
        u.copies_job.state == "running")
        return out;
    for (const SelfCopy &c : u.copies)
        if (!c.declined)
            out.push_back(c);
    return out;
}

std::string copy_line(const SelfCopy &c)
{
    if (c.local)
        return "Payload Manager \xC2\xB7 von Hand hinzugefügt, v" + c.version;
    if (c.kind == "pldmgr")
        return "Payload Manager \xC2\xB7 Kopie aus der Quelle der App, v" + c.version;
    std::string line = c.place + " \xC2\xB7 " + short_name(c.name);
    if (!c.rename)
        line += " (v" + c.version + ")";
    return line;
}

std::string copy_detail(const SelfCopy &c, const std::string &target)
{
    if (c.local)
        return "wird durch v" + target + " aus der Quelle der App ersetzt" +
               (c.line > 0 ? ", gleicher Platz im Autoloader" : "; steht dort nicht im Autoloader");
    if (c.kind == "pldmgr")
        return "Der Payload Manager lädt v" + target + " selbst und prüft die Prüfsumme";
    if (c.line <= 0)
        return "steht nicht in autoload.txt, wird also nicht geladen";
    const std::string line = std::to_string(c.line);
    return c.rename ? "autoload.txt: Zeile " + line + " bekommt den neuen Namen"
                    : "autoload.txt bleibt, wie sie ist (Zeile " + line + ")";
}

std::vector<std::string> copy_ids(const std::vector<SelfCopy> &copies)
{
    std::vector<std::string> ids;
    ids.reserve(copies.size());
    for (const SelfCopy &c : copies)
        ids.push_back(c.id);
    return ids;
}

bool any_autoloader(const std::vector<SelfCopy> &copies)
{
    for (const SelfCopy &c : copies)
        if (c.kind != "pldmgr")
            return true;
    return false;
}

bool any_local(const std::vector<SelfCopy> &copies)
{
    for (const SelfCopy &c : copies)
        if (c.local)
            return true;
    return false;
}

std::string copies_body(const std::string &action, const std::vector<std::string> &ids,
                        const std::vector<std::string> &skip)
{
    cJSON *root = cJSON_CreateObject();
    if (root == nullptr)
        return {};
    cJSON_AddStringToObject(root, "action", action.c_str());
    if (action != "copies_skip" || !ids.empty())
    {
        cJSON *list = cJSON_AddArrayToObject(root, "copies");
        for (const std::string &id : ids)
            cJSON_AddItemToArray(list, cJSON_CreateString(id.c_str()));
    }
    if (action != "copies_skip" && !skip.empty())
    {
        cJSON *list = cJSON_AddArrayToObject(root, "skip");
        for (const std::string &id : skip)
            cJSON_AddItemToArray(list, cJSON_CreateString(id.c_str()));
    }
    char *text = cJSON_PrintUnformatted(root);
    std::string body = text != nullptr ? text : "";
    cJSON_free(text);
    cJSON_Delete(root);
    return body;
}

} // namespace hui::ps5cc
