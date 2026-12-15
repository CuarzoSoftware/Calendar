#include <Task/Syncer.h>
#include <Model/Remote.h>
#include <CZ/Services/SVCalDAV.h>
#include <algorithm>
#include <set>

using namespace CZ;
using namespace CL;

static constexpr UInt32 PeriodMs { 5 * 60 * 1000 };
static constexpr UInt32 RetryMs { 60 * 1000 }; // With changes to send

struct Syncer::Result
{
    bool ok { false };
    bool unauthorized { false };
    std::string error;
    std::vector<std::string> log; // Things to tell
};

/* ---------------------------------------- In the worker ---------------------------------------- */

static uint32_t ColorOf(const std::string &hex) noexcept
{
    return hex.size() == 7 ? 0xFF000000 | uint32_t(strtoul(hex.c_str() + 1, nullptr, 16)) : 0xFF4FACF2;
}

static bool Contains(const std::vector<std::string> &list, const std::string &value) noexcept
{
    return std::find(list.begin(), list.end(), value) != list.end();
}

/// Something that may work later (else the server refused it for good).
static bool Temporary(const SVCalDAV::Response &r) noexcept
{
    return r.status == 0 || r.status == 401 || r.status == 407 || r.status == 408 || r.status == 429 || r.status >= 500;
}

/// Has the calendar @p id read again.
static void Forget(RemoteCache &cache, const std::string &id) noexcept
{
    for (auto &entry : cache.calendars)
        if (entry.calendar.id == id)
            entry.ctag.clear();
}

/// Sends the new name or color of a calendar. False: the server can't be used now.
static bool SendCalendar(const std::string &account, const RemoteChange &change, SVCalDAV &dav, RemoteCache &cache, Syncer::Result &result) noexcept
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

        if (r.status >= 200 && r.status < 300)
        {
            if (naming)
                it->calendar.name = *change.name;
            else
                it->calendar.color = it->calendar.serverColor = *change.color;
        }
        else if (Temporary(r))
        {
            result.unauthorized = r.status == 401;
            result.error = r.error.empty() ? "The server answered " + std::to_string(r.status) : r.error;
            return false;
        }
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
static bool Send(const std::string &account, SVCalDAV &dav, RemoteCache &cache, Syncer::Result &result) noexcept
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

            if ((r.status >= 200 && r.status < 300) || r.status == 404 || r.status == 410)
                cache.resources.erase(it);
            else if (Temporary(r))
            {
                result.unauthorized = r.status == 401;
                result.error = r.error.empty() ? "The server answered " + std::to_string(r.status) : r.error;
                return false;
            }
            else
                dropped = r.status == 412 ? "it changed in the server too" : "the server answered " + std::to_string(r.status);
        }
        else
        {
            const auto r { dav.putEvent(change.href, change.ics, exists ? it->second.etag : "") };

            if (r.status >= 200 && r.status < 300)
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
            else if (Temporary(r))
            {
                result.unauthorized = r.status == 401;
                result.error = r.error.empty() ? "The server answered " + std::to_string(r.status) : r.error;
                return false;
            }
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
        {
            result.error = "Can't write the calendars' files";
            return false;
        }

        EditOutbox(account, [&change](std::vector<RemoteChange> &changes){
            // Changed again meanwhile: that one has another id
            std::erase_if(changes, [&change](const RemoteChange &c){ return c.id == change.id; });
        });
    }

    return true;
}

/// Reads what changed in the server.
static bool Receive(const std::string &account, const std::string &home, SVCalDAV &dav, RemoteCache &cache, Syncer::Result &result) noexcept
{
    std::string error;
    const std::vector<SVCalDAVCalendar> calendars { dav.calendars(home, &error) };

    if (!error.empty())
    {
        result.unauthorized = error.ends_with(" 401");
        result.error = error;
        return false;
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
    {
        result.error = "Can't write the calendars' files";
        return false;
    }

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
        {
            result.error = entry.calendar.name + ": " + error;
            return false;
        }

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
        {
            result.error = entry.calendar.name + ": " + error;
            return false;
        }
    }

    return true;
}

/* -------------------------------------- In the main thread -------------------------------------- */

Syncer::Syncer(TDTask &task, std::function<void()> onChanged) noexcept :
    m_task(task), m_onChanged(std::move(onChanged)),
    m_worker(std::make_unique<CZBusWorker>(CZBusWorker::User))
{
    std::error_code ec;
    std::filesystem::create_directories(AccountsDir(), ec);

    // Left by one that crashed
    for (const SVAccount &account : m_accounts->accounts())
        SetSyncing(account.id, {});

    m_monitor = std::make_unique<TDFileMonitor>(AccountsDir(), [this](TDFileMonitor*){ filesChanged(); });

    m_timer.setCallback([this](CZTimer*){ sync(false); });

    m_accounts->onChanged.subscribe(this, [this]{
        m_passwords.clear();
        sync(true);
    });

    sync(true);
}

Syncer::~Syncer() noexcept
{
    m_quit = true; // Requests stop
    m_worker.reset();
}

void Syncer::filesChanged() noexcept
{
    if (m_onChanged)
        m_onChanged();

    std::error_code ec;

    // Calendar asks for it, or it changed something
    if (std::filesystem::remove(SyncRequestPath(), ec))
        sync(true);
    else
        for (const SVAccount &account : m_accounts->accounts())
            if (!m_busy.contains(account.id) && !ReadOutbox(account.id).empty())
            {
                sync(false);
                break;
            }
}

void Syncer::sync(bool now) noexcept
{
    m_timer.start(PeriodMs);

    if (now)
        m_stopped.clear();

    const bool allowed { m_accounts->access(AppId) == SVAccounts::Access::Allowed };
    const auto used { [&](const SVAccount &a){ return allowed && a.type == SVAccount::Type::CalDAV && a.uses(SVAccount::Calendars); } };

    // Accounts removed, or that Calendar can't use any more
    for (const std::string &id : RemoteCache::Accounts())
        if (const SVAccount *account { m_accounts->find(id) }; (!account || !used(*account)) && !m_busy.contains(id))
        {
            m_task.log()(CZInfo, "Calendars of the account {} removed", id);
            RemoteCache::Remove(id);
        }

    for (const SVAccount &account : m_accounts->accounts())
    {
        if (!used(account) || m_stopped.contains(account.id))
            continue;

        if (const auto it { m_busy.find(account.id) }; it != m_busy.end())
        {
            it->second = true;
            continue;
        }

        m_busy[account.id] = false;

        if (const auto it { m_passwords.find(account.id) }; it != m_passwords.end())
        {
            syncAccount(account, it->second);
            continue;
        }

        std::weak_ptr<int> alive { m_alive };
        m_accounts->password(account.id, AppId, [this, alive, id { account.id }](std::optional<std::string> password){
            if (alive.expired())
                return;

            const SVAccount *account { m_accounts->find(id) };

            if (!password || !account)
            {
                m_busy.erase(id);
                m_stopped[id] = true; // Not again until something changes: the keyring may ask each time
                m_task.log()(CZWarning, "The password of the account {} couldn't be read", id);
                return;
            }

            m_passwords[id] = *password;
            syncAccount(*account, *password);
        });
    }
}

void Syncer::syncAccount(const SVAccount &account, const std::string &password) noexcept
{
    m_worker->run([this, id { account.id }, home { account.calendarHome }, username { account.username }, password](sd_bus*) -> std::function<void()> {
        auto result { std::make_shared<Result>() };
        SVCalDAV dav { username, password };
        dav.setCancelFlag(&m_quit);

        RemoteCache cache;
        cache.load(id);

        // Calendar shows it: all of them until it's known which ones changed
        std::set<std::string> syncing;

        for (const auto &entry : cache.calendars)
            syncing.insert(entry.calendar.id);

        SetSyncing(id, syncing);
        result->ok = Send(id, dav, cache, *result) && Receive(id, home, dav, cache, *result);
        SetSyncing(id, {});

        return [this, id, result]{ done(id, *result); };
    });
}

void Syncer::done(const std::string &id, const Result &result) noexcept
{
    const bool again { m_busy[id] };
    m_busy.erase(id);

    for (const std::string &line : result.log)
        m_task.log()(CZInfo, "{}", line);

    if (result.unauthorized)
    {
        m_task.log()(CZWarning, "The server rejected the password of the account {}", id);
        m_passwords.erase(id);
        m_stopped[id] = true;
        return;
    }

    if (!result.ok)
        m_task.log()(CZWarning, "The account {} couldn't be synced: {}", id, result.error);

    // Removed or turned off meanwhile
    const SVAccount *account { m_accounts->find(id) };

    if (!account || !account->uses(SVAccount::Calendars) || m_accounts->access(AppId) != SVAccounts::Access::Allowed || (again && result.ok))
        sync(false);
    else if (!result.ok && !ReadOutbox(id).empty())
        m_timer.start(RetryMs);
    else if (result.ok && !ReadOutbox(id).empty())
        sync(false); // Changed while it was syncing
}
