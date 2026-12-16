#include <Task/Syncer.h>
#include <Model/Remote.h>
#include <CZ/Services/SVCalDAV.h>
#include <algorithm>
#include <set>

using namespace CZ;
using namespace CL;

using Result = SVAccountSync::Result;

/* ---------------------------------------- In the worker ---------------------------------------- */

static uint32_t ColorOf(const std::string &hex) noexcept
{
    return hex.size() == 7 ? 0xFF000000 | uint32_t(strtoul(hex.c_str() + 1, nullptr, 16)) : 0xFF4FACF2;
}

static bool Contains(const std::vector<std::string> &list, const std::string &value) noexcept
{
    return std::find(list.begin(), list.end(), value) != list.end();
}

/// Has the calendar @p id read again.
static void Forget(RemoteCache &cache, const std::string &id) noexcept
{
    for (auto &entry : cache.calendars)
        if (entry.calendar.id == id)
            entry.ctag.clear();
}

/// Sends the new name or color of a calendar. False: the server can't be used now.
static bool SendCalendar(const std::string &account, const RemoteChange &change, SVCalDAV &dav, RemoteCache &cache, Result &result) noexcept
{
    const auto it { std::find_if(cache.calendars.begin(), cache.calendars.end(), [&change](const auto &e){ return e.calendar.id == change.calendar; }) };

    if (it == cache.calendars.end())
        return true; // Gone

    char color[8] {};

    if (change.color)
        snprintf(color, sizeof(color), "#%06X", *change.color & 0xFFFFFF);

    // One by one: some servers only have names
    for (const bool naming : { true, false })
    {
        if (naming ? !change.name : !change.color)
            continue;

        const auto r { dav.updateCalendar(change.href, naming ? *change.name : "", naming ? "" : color) };

        if (r.ok())
        {
            if (naming)
                it->calendar.name = *change.name;
            else
                it->calendar.color = it->calendar.serverColor = *change.color;
        }
        else if (r.temporary())
            return result.fail(r);
        else
        {
            const std::string text { std::string("The server didn't let the ") + (naming ? "name" : "color") + " of “" + it->calendar.name + "” be changed." };
            result.log.push_back(text + " It answered " + std::to_string(r.status));
            SetProblem(account, text);
        }
    }

    return true;
}

/// Sends the changes made here. False: the server can't be used now.
static bool Send(const std::string &account, SVCalDAV &dav, RemoteCache &cache, Result &result) noexcept
{
    for (const RemoteChange &change : ReadOutbox(account))
    {
        const auto it { cache.resources.find(change.href) };
        const bool exists { it != cache.resources.end() };

        // Over the version it's known to have here, or one only changes sent from here replaced
        const bool current { exists ? it->second.etag == change.etag || Contains(it->second.replaced, change.etag) : change.etag.empty() };
        std::string dropped;

        if (change.ofCalendar())
        {
            if (!SendCalendar(account, change, dav, cache, result))
                return false;
        }
        else if (change.remove && !exists)
        {
            // Never sent, or already gone
        }
        else if (!current)
            dropped = "it changed in the server too";
        else if (change.remove)
        {
            const auto r { dav.deleteEvent(change.href, it->second.etag) };

            if (r.ok() || r.gone())
                cache.resources.erase(it);
            else if (r.temporary())
                return result.fail(r);
            else
                dropped = r.status == 412 ? "it changed in the server too" : "the server answered " + std::to_string(r.status);
        }
        else
        {
            const auto r { dav.putEvent(change.href, change.ics, exists ? it->second.etag : "") };

            if (r.ok())
            {
                RemoteCache::Item &item { cache.resources[change.href] };

                for (const std::string &etag : { change.etag, item.etag })
                    if (!Contains(item.replaced, etag))
                        item.replaced.push_back(etag);

                item.calendar = change.calendar;
                item.ics = change.ics;
                item.etag = r.etag;

                // Servers that change what they're given don't tell its ETag
                if (item.etag.empty())
                {
                    if (const auto *entry { cache.calendar(change.calendar) })
                        for (auto &resource : dav.fetchEvents(entry->calendar.url, { change.href }))
                            if (resource.href == change.href)
                            {
                                item.etag = resource.etag;
                                item.ics = resource.data;
                            }

                    if (item.etag.empty())
                        Forget(cache, change.calendar);
                }
            }
            else if (r.temporary())
                return result.fail(r);
            else
                dropped = r.status == 412 ? "it changed in the server too" : "the server answered " + std::to_string(r.status);
        }

        if (!dropped.empty())
        {
            result.log.push_back("A change of " + change.href + " was dropped: " + dropped);

            // As the server has it
            if (exists)
                it->second.etag.clear();

            Forget(cache, change.calendar);
        }

        // Kept in the cache first: in between, what Calendar shows is the same
        if (!cache.save(account))
            return result.fail("Can't write the calendars' files");

        EditOutbox(account, [&change](std::vector<RemoteChange> &changes){
            // Changed again meanwhile: that one has another id
            std::erase_if(changes, [&change](const RemoteChange &c){ return c.id == change.id; });
        });
    }

    return true;
}

/// Reads what changed in the server.
static bool Receive(const std::string &account, const std::string &home, SVCalDAV &dav, RemoteCache &cache, Result &result) noexcept
{
    std::string error;
    const std::vector<SVCalDAVCalendar> calendars { dav.calendars(home, &error) };

    if (!error.empty())
    {
        result.unauthorized = error.ends_with(" 401");
        return result.fail(error);
    }

    // The calendars
    std::vector<RemoteCache::Entry> entries;
    std::vector<std::string> tags;

    for (const SVCalDAVCalendar &c : calendars)
    {
        if (!c.events)
            continue;

        RemoteCache::Entry entry;
        entry.calendar.account = account;
        entry.calendar.id = account + "|" + c.url;
        entry.calendar.url = c.url.ends_with('/') ? c.url : c.url + "/";
        entry.calendar.name = c.name;
        entry.calendar.color = entry.calendar.serverColor = ColorOf(c.color);
        entry.calendar.readOnly = c.readOnly;

        if (const auto *old { cache.calendar(entry.calendar.id) })
            entry.ctag = old->ctag;

        entries.push_back(std::move(entry));
        tags.push_back(c.ctag.empty() ? c.syncToken : c.ctag);
    }

    const auto same { [](const RemoteCache::Entry &a, const RemoteCache::Entry &b){
        return a.calendar.id == b.calendar.id && a.calendar.name == b.calendar.name &&
               a.calendar.serverColor == b.calendar.serverColor && a.calendar.readOnly == b.calendar.readOnly;
    } };

    bool changed { !std::equal(entries.begin(), entries.end(), cache.calendars.begin(), cache.calendars.end(), same) };
    cache.calendars = std::move(entries);
    changed |= std::erase_if(cache.resources, [&cache](const auto &r){ return !cache.calendar(r.second.calendar); }) > 0;

    if (changed && !cache.save(account))
        return result.fail("Can't write the calendars' files");

    // Their events, of the ones where something changed
    const auto upToDate { [&](size_t i){ return !tags[i].empty() && cache.calendars[i].ctag == tags[i]; } };
    std::set<std::string> syncing;

    for (size_t i = 0; i < cache.calendars.size(); i++)
        if (!upToDate(i))
            syncing.insert(cache.calendars[i].calendar.id);

    for (size_t i = 0; i < cache.calendars.size(); i++)
    {
        RemoteCache::Entry &entry { cache.calendars[i] };

        if (upToDate(i))
            continue;

        SetSyncing(account, syncing);
        syncing.erase(entry.calendar.id);

        const std::vector<SVCalDAVResource> there { dav.eventTags(entry.calendar.url, &error) };

        if (!error.empty())
            return result.fail(error, entry.calendar.name);

        std::set<std::string> hrefs;
        std::vector<std::string> wanted;

        for (const SVCalDAVResource &r : there)
        {
            hrefs.insert(r.href);
            const auto it { cache.resources.find(r.href) };

            if (it == cache.resources.end() || it->second.etag != r.etag)
                wanted.push_back(r.href);
        }

        const size_t gone { std::erase_if(cache.resources, [&](const auto &r){
            return r.second.calendar == entry.calendar.id && !hrefs.contains(r.first);
        }) };

        size_t read { 0 };

        for (SVCalDAVResource &r : dav.fetchEvents(entry.calendar.url, wanted, &error))
        {
            cache.resources[r.href] = { { entry.calendar.id, std::move(r.etag), std::move(r.data) }, {} };
            read++;
        }

        // What came is kept, the rest is asked for again
        if (error.empty())
            entry.ctag = tags[i];

        if ((gone || read || !tags[i].empty()) && !cache.save(account))
            error = "Can't write the calendars' files";

        if (gone || read)
            result.log.push_back(entry.calendar.name + ": " + std::to_string(read) + " events read, " + std::to_string(gone) + " removed");

        if (!error.empty())
            return result.fail(error, entry.calendar.name);
    }

    return true;
}

/// Syncs @p account (in a worker thread).
static void Sync(const SVAccount &account, const std::string &password, const std::atomic<bool> &cancel, Result &result) noexcept
{
    const std::string &id { account.id };
    SVCalDAV dav { account.username, password };
    dav.setCancelFlag(&cancel);

    RemoteCache cache;
    cache.load(id);

    // Calendar shows it: all of them until it's known which ones changed
    std::set<std::string> syncing;

    for (const auto &entry : cache.calendars)
        syncing.insert(entry.calendar.id);

    SetSyncing(id, syncing);
    result.ok = Send(id, dav, cache, result) && Receive(id, account.calendarHome, dav, cache, result);
    SetSyncing(id, {});
}

/* -------------------------------------- In the main thread -------------------------------------- */

static SVAccountSync::Client Client(TDTask &task) noexcept
{
    // Before anything looks for them
    std::error_code ec;
    std::filesystem::create_directories(AccountsDir(), ec);

    return {
        .appId = Syncer::AppId,
        .content = "Calendars",
        .service = SVAccount::Calendars,
        .stored = []{ return RemoteCache::Accounts(); },
        .remove = [](const std::string &id){ RemoteCache::Remove(id); },
        .pending = [](const std::string &id){ return !ReadOutbox(id).empty(); },
        .idle = [](const std::string &id){ SetSyncing(id, {}); },
        .sync = Sync,
        .log = [&task](CZLogLevel level, const std::string &text){ task.log()(level, "{}", text); }
    };
}

Syncer::Syncer(TDTask &task, std::function<void()> onChanged) noexcept :
    m_onChanged(std::move(onChanged)), m_sync(Client(task)), m_monitor(AccountsDir(), [this](TDFileMonitor*){ filesChanged(); })
{}

void Syncer::filesChanged() noexcept
{
    if (m_onChanged)
        m_onChanged();

    // Calendar asks for it, or it changed something
    std::error_code ec;
    m_sync.filesChanged(std::filesystem::remove(SyncRequestPath(), ec));
}
