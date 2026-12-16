#include <App/App.h>
#include <App/CalendarWindow.h>
#include <Model/ICal.h>
#include <Model/Remote.h>
#include <CZ/Services/SVAccounts.h>
#include <CZ/Services/SVCalDAV.h>
#include <CZ/Core/CZBusWorker.h>
#include <CZ/Marco/MApp.h>
#include <CZ/Marco/Roles/MAboutWindow.h>
#include <CZ/Heaven/Client/HNClient.h>
#include <CZ/Core/CZBus.h>
#include <CZ/Core/CZEventSource.h>
#include <CZ/Core/CZTimer.h>
#include <systemd/sd-bus.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <sys/epoll.h>
#include <sys/inotify.h>
#include <unistd.h>

using namespace CZ;

namespace CL::App
{

static constexpr const char *BusName { "org.cuarzo.Calendar" };
static constexpr const char *BusPath { "/org/cuarzo/Calendar" };
static constexpr const char *AppId { "org.cuarzo.Calendar" };   // For the Internet accounts
static constexpr size_t MaxUndo { 100 };

/// A change that can be undone: what it changed, before and after (not all the data: the Internet
/// accounts' events may have changed in their servers since).
struct Step
{
    struct EventChange { std::string id; std::optional<Event> before, after; };

    std::string name;
    std::vector<Calendar> calendarsBefore, calendarsAfter; // Only if they changed
    std::vector<EventChange> events;
};

static Store s_store;
static std::deque<Step> s_undo, s_redo;
static std::map<std::string, std::string> s_removed; // See RemoteChanges()
static std::unique_ptr<CalendarWindow> s_window;
static std::unique_ptr<MAboutWindow> s_about;
static std::shared_ptr<CZBus> s_bus;
static sd_bus_slot *s_object { nullptr };
static std::shared_ptr<SVAccounts> s_accounts;
static std::shared_ptr<CZEventSource> s_watch;
static std::unique_ptr<CZTimer> s_reload;
static std::unique_ptr<CZBusWorker> s_network;
static std::atomic<bool> s_quit { false };
static std::set<std::string> s_busy;        // Calendars being moved or deleted
static std::set<std::string> s_hidden;      // Moved away: not shown while the task still has them
static std::set<std::string> s_syncing;     // See Syncing()
static std::unique_ptr<CZTimer> s_syncingCheck;
static std::map<std::string, std::function<void()>> s_arriving; // Moved calendars (their new ids) the task has to bring

Store &Data() noexcept
{
    return s_store;
}

static void Save() noexcept
{
    for (const Calendar &c : s_store.calendars)
    {
        if (!c.remote())
            continue;

        if (c.visible && c.color == c.serverColor)
            s_store.shown.erase(c.id);
        else
            s_store.shown[c.id] = { c.visible, c.color == c.serverColor ? std::nullopt : std::optional(c.color) };
    }

    if (!s_store.save(Store::DefaultPath()))
        fprintf(stderr, "cz-calendar: can't save %s\n", Store::DefaultPath().c_str());
}

/// Reads the Internet accounts' calendars again (what the task wrote).
static void Reload() noexcept
{
    LoadRemote(s_store);

    std::erase_if(s_store.events, [](const Event &e){ return s_hidden.contains(e.calendar); });
    std::erase_if(s_store.calendars, [](const Calendar &c){ return s_hidden.contains(c.id); });

    for (Calendar &c : s_store.calendars)
        if (s_busy.contains(c.id))
            c.readOnly = true;
}

/// Starts or ends something that takes a while with a calendar: it can't be changed until then.
static void SetBusy(const std::string &id, bool busy) noexcept
{
    if (busy)
        s_busy.insert(id);
    else
        s_busy.erase(id);

    if (Calendar *c { s_store.calendar(id) }; c && (busy || !c->remote()))
        c->readOnly = busy;
    else if (c)
        Reload(); // As its server says

    OnSyncingChanged().notify();
    OnChanged().notify();
}

static void ReadSyncing() noexcept
{
    auto now { CL::Syncing() };

    // In case the task is gone without telling
    if (!now.empty())
        s_syncingCheck->start(5000);

    if (now == s_syncing)
        return;

    s_syncing = std::move(now);
    OnSyncingChanged().notify();
}

/// Saves what changed since @p before.
static void Commit(const Store &before) noexcept
{
    for (auto &[account, changes] : RemoteChanges(before, s_store, s_removed))
        for (RemoteChange &change : changes)
            if (!QueueChange(account, std::move(change)))
                fprintf(stderr, "cz-calendar: can't save a change in %s\n", AccountsDir().c_str());

    Save();
}

/// The Internet accounts' calendars changed (the task wrote them): reads them again.
static void WatchRemote() noexcept
{
    std::error_code ec;
    std::filesystem::create_directories(AccountsDir(), ec);

    s_reload = std::make_unique<CZTimer>([](CZTimer*){
        Reload();

        for (auto it = s_arriving.begin(); it != s_arriving.end(); )
        {
            if (!s_store.calendar(it->first))
            {
                ++it;
                continue;
            }

            const auto arrived { std::move(it->second) };
            it = s_arriving.erase(it);
            arrived();
        }

        OnChanged().notify();
        CheckProblems();
    });

    s_syncingCheck = std::make_unique<CZTimer>([](CZTimer*){ ReadSyncing(); });
    const int fd { inotify_init1(IN_NONBLOCK | IN_CLOEXEC) };

    if (fd < 0)
        return;

    inotify_add_watch(fd, AccountsDir().c_str(), IN_MOVED_TO | IN_DELETE);

    if (const auto dir { SyncingDir() }; !dir.empty())
    {
        std::filesystem::create_directories(dir, ec);
        inotify_add_watch(fd, dir.c_str(), IN_MOVED_TO | IN_DELETE);
    }

    s_watch = CZEventSource::Make(fd, EPOLLIN, CZOwn::Own, [](int fd, UInt32, CZEventSource*){
        alignas(inotify_event) char buffer[4096];
        bool changed { false }, syncing { false };

        for (ssize_t n; (n = read(fd, buffer, sizeof(buffer))) > 0; )
            for (ssize_t i = 0; i < n; )
            {
                const auto *event { reinterpret_cast<const inotify_event*>(buffer + i) };
                const std::string_view name { event->len ? event->name : "" };
                syncing |= name.ends_with(".syncing");
                changed |= name.ends_with(".conf") || name.ends_with(".problem"); // Not the changes to send: those are from here
                i += ssize_t(sizeof(inotify_event) + event->len);
            }

        if (changed)
            s_reload->start(100);

        if (syncing)
            ReadSyncing();
    });

    ReadSyncing();
}

void Load() noexcept
{
    if (!s_store.load(Store::DefaultPath()))
    {
        s_store = Store::Defaults();
        Save();
    }

    // Events of a calendar that's gone: in the first one
    if (s_store.calendars.empty())
        s_store.calendars = Store::Defaults().calendars;

    for (Event &e : s_store.events)
        if (!s_store.calendar(e.calendar))
            e.calendar = s_store.calendars.front().id;

    s_accounts = SVAccounts::GetOrMake();
    s_accounts->onChanged.subscribe(s_accounts.get(), []{
        AskForAccounts();
        OnChanged().notify(); // Their names
    });

    WatchRemote();
    Reload();
    Refresh();
}

void Unload() noexcept
{
    s_quit = true; // Requests stop
    s_network.reset();

    // Already in their servers
    for (auto &[id, arrived] : std::exchange(s_arriving, {}))
        arrived();

    s_about.reset();
    s_window.reset(); // Saves what's being edited
    s_watch.reset();
    s_reload.reset();
    s_syncingCheck.reset();
    s_accounts.reset();
}

void AskForAccounts() noexcept
{
    static bool asked { false };

    if (asked || !s_accounts || s_accounts->access(AppId) != SVAccounts::Access::Undecided)
        return;

    const auto &accounts { s_accounts->accounts() };

    if (std::none_of(accounts.begin(), accounts.end(), [](const SVAccount &a){ return a.uses(SVAccount::Calendars); }))
        return;

    asked = true;
    s_accounts->requestAccess(AppId, {}); // The task syncs them once allowed
}

std::string AccountName(const std::string &account) noexcept
{
    const SVAccount *a { s_accounts ? s_accounts->find(account) : nullptr };
    return !a ? "Internet Account" : a->description.empty() ? a->username : a->description;
}

std::vector<std::pair<std::string, std::string>> Accounts() noexcept
{
    std::vector<std::pair<std::string, std::string>> out;

    if (s_accounts && s_accounts->access(AppId) == SVAccounts::Access::Allowed)
        for (const SVAccount &a : s_accounts->accounts())
            if (a.type == SVAccount::Type::CalDAV && a.uses(SVAccount::Calendars))
                out.emplace_back(a.id, AccountName(a.id));

    return out;
}

using Login = std::pair<std::string, std::string>; // User name and password

/// The logins of @p accounts (none if one couldn't be read).
static void GetLogins(std::vector<std::string> accounts, std::vector<Login> logins, std::function<void(std::vector<Login>)> done) noexcept
{
    if (accounts.empty())
        return done(std::move(logins));

    if (!s_accounts)
        return done({});

    const std::string id { accounts.front() };
    accounts.erase(accounts.begin());

    s_accounts->password(id, AppId, [id, accounts, logins, done](std::optional<std::string> password) mutable {
        const SVAccount *account { s_accounts ? s_accounts->find(id) : nullptr };

        if (!account || !password)
            return done({});

        logins.emplace_back(account->username, *password);
        GetLogins(accounts, std::move(logins), done);
    });
}

/// Runs @p work (requests to the servers of @p accounts, returning why it failed) in another thread, then @p done.
static void InServers(const std::vector<std::string> &accounts, std::function<std::string(std::vector<SVCalDAV> &servers)> work,
                      std::function<void(const std::string &error)> done) noexcept
{
    GetLogins(accounts, {}, [work, done](std::vector<Login> logins){
        if (logins.empty())
            return done("The account's password couldn't be read.");

        if (!s_network)
            s_network = std::make_unique<CZBusWorker>(CZBusWorker::User);

        s_network->run([logins, work, done](sd_bus*) -> std::function<void()> {
            std::vector<SVCalDAV> servers;

            for (const auto &[username, password] : logins)
                servers.emplace_back(username, password).setCancelFlag(&s_quit);

            const std::string error { work(servers) };
            return [done, error]{ done(error); };
        });
    });
}

static void InServer(const std::string &account, std::function<std::string(SVCalDAV &dav)> work, std::function<void(const std::string &error)> done) noexcept
{
    InServers({ account }, [work](std::vector<SVCalDAV> &servers){ return work(servers.front()); }, std::move(done));
}

/// The URL for a new calendar in an account, empty if it can't have them.
static std::string NewCalendarUrl(const std::string &accountId) noexcept
{
    const SVAccount *account { s_accounts ? s_accounts->find(accountId) : nullptr };

    if (!account || account->calendarHome.empty())
        return {};

    return account->calendarHome + (account->calendarHome.ends_with('/') ? "" : "/") + Store::NewId() + "/";
}

static std::string HexColor(uint32_t color) noexcept
{
    char hex[8];
    snprintf(hex, sizeof(hex), "#%06X", color & 0xFFFFFF);
    return hex;
}

/// It isn't what the account's calendars are in (deleting that would delete them all).
static bool Deletable(const Calendar &c) noexcept
{
    const SVAccount *account { s_accounts ? s_accounts->find(c.account) : nullptr };
    return account && c.url.size() > 1 &&
           !(c.url.size() <= account->calendarHome.size() + 1 && account->calendarHome.starts_with(c.url.substr(0, c.url.size() - 1)));
}

/// The changes of the calendar @p id not sent yet aren't any more.
static void DropChanges(const std::string &account, const std::string &id) noexcept
{
    EditOutbox(account, [&id](std::vector<RemoteChange> &changes){
        std::erase_if(changes, [&id](const RemoteChange &c){ return c.calendar == id; });
    });
}

void CreateRemoteCalendar(const std::string &accountId, const std::string &name, uint32_t color,
                          std::function<void(const std::string &, const std::string &)> done) noexcept
{
    const std::string url { NewCalendarUrl(accountId) };

    if (url.empty())
        return done("The account is gone.", {});

    InServer(accountId, [url, name, hex { HexColor(color) }](SVCalDAV &dav){ return dav.createCalendar(url, name, hex); },
             [done, id { accountId + "|" + url }](const std::string &error){
        if (error.empty())
            Refresh(); // The task brings it
        done(error, id);
    });
}

void DeleteRemoteCalendar(const std::string &id, std::function<void(const std::string &, const std::string &)> done) noexcept
{
    const Calendar *c { s_store.calendar(id) };

    if (!c || c->readOnly)
        return done("The calendar is gone.", id);

    if (!Deletable(*c))
        return done("The server doesn't allow it.", id);

    const std::string url { c->url }, account { c->account };
    SetBusy(id, true);

    InServer(account, [url](SVCalDAV &dav){ return dav.deleteCalendar(url); }, [done, id, account](const std::string &error){
        if (error.empty())
        {
            DropChanges(account, id);
            s_hidden.insert(id);
            Refresh();
        }

        SetBusy(id, false);
        done(error, id);
    });
}

/* -------------------------------------- Moving calendars -------------------------------------- */

/// The events of a calendar in its server, as they are now.
struct Contents
{
    std::map<std::string, std::string> tags;    ///< ETags by URL
    std::vector<SVCalDAVResource> resources;
};

/// Reads all of the calendar @p url (in the worker). Returns why it failed, or can't be moved.
static std::string ReadContents(SVCalDAV &dav, const std::string &url, Contents &out) noexcept
{
    std::string error;
    std::vector<std::string> hrefs;

    for (const auto &r : dav.eventTags(url, &error))
    {
        out.tags[r.href] = r.etag;
        hrefs.push_back(r.href);
    }

    if (!error.empty())
        return error;

    // Servers that can't have them in it may answer an error: there are none
    for (const auto &r : dav.eventTags(url, nullptr, "VTODO"))
        if (!out.tags.contains(r.href))
            return "It also has reminders, which Calendar can't move.";

    out.resources = dav.fetchEvents(url, hrefs, &error);

    if (!error.empty())
        return error;

    if (out.resources.size() != hrefs.size())
        return "Not all its events could be read.";

    return {};
}

/// Deletes the calendar @p url if it's still as @p contents (in the worker).
static std::string DeleteIfSame(SVCalDAV &dav, const std::string &url, const Contents &contents) noexcept
{
    std::string error;
    std::map<std::string, std::string> tags;

    for (const auto &r : dav.eventTags(url, &error))
        tags[r.href] = r.etag;

    if (error.empty() && tags != contents.tags)
        error = "It changed in its server meanwhile.";

    return error.empty() ? dav.deleteCalendar(url) : error;
}

/// Makes a calendar with @p resources (their text, by URL), all or nothing (in the worker).
static std::string MakeCalendar(SVCalDAV &dav, const std::string &url, const std::string &name, const std::string &color,
                                const std::vector<std::pair<std::string, std::string>> &resources) noexcept
{
    std::string error { dav.createCalendar(url, name, color) };

    if (!error.empty())
        return error;

    for (const auto &[href, ics] : resources)
    {
        const auto r { dav.putEvent(href, ics, "") };

        if (r.status >= 200 && r.status < 300)
            continue;

        // Also when quitting: half a calendar isn't left there
        dav.setCancelFlag(nullptr);
        dav.deleteCalendar(url);
        return r.status == 0 ? r.error : "The server didn't take one of its events (it answered " + std::to_string(r.status) + ").";
    }

    return {};
}

/// After a move: what was done before it can't be undone (it'd bring back what was moved).
static void ForgetSteps() noexcept
{
    s_undo.clear();
    s_redo.clear();
}

/// Where the moved calendar @p id goes, once it's loaded.
static void PlaceRemote(const std::string &id, const std::string &before) noexcept
{
    s_store.keepOrder();
    std::erase(s_store.order, id);
    s_store.order.insert(std::find(s_store.order.begin(), s_store.order.end(), before), id);
}

static std::string AlsoThere(const std::string &error) noexcept
{
    return "It was copied, but the original couldn’t be deleted. " + error;
}

static void MoveToAccount(const Calendar &cal, const std::string &account, const std::string &before,
                          std::function<void(const std::string &, const std::string &)> done) noexcept
{
    const std::string url { NewCalendarUrl(account) };

    if (url.empty())
        return done("The account is gone.", cal.id);

    const std::string newId { account + "|" + url };

    // Once the task brings the new one, the old one goes (until then it's shown, as being moved)
    const auto moved { [cal, newId, before, done](const std::string &error, const std::string &left){
        if (!error.empty())
        {
            SetBusy(cal.id, false);
            return done(error, cal.id);
        }

        PlaceRemote(newId, before);

        if (!cal.visible)
            s_store.shown[newId].visible = false;

        Save();
        s_arriving[newId] = [cal, newId, left, done]{
            if (!cal.remote())
            {
                std::erase_if(s_store.events, [&cal](const Event &e){ return e.calendar == cal.id; });
                std::erase_if(s_store.calendars, [&cal](const Calendar &c){ return c.id == cal.id; });
            }
            else if (left.empty())
                s_hidden.insert(cal.id);

            ForgetSteps();
            SetBusy(cal.id, false);
            Reload();
            Save();
            OnChanged().notify();
            done(left.empty() ? "" : AlsoThere(left), newId);
        };
        Refresh();
    } };

    if (!cal.remote())
    {
        std::vector<std::pair<std::string, std::string>> resources;

        for (Event e : s_store.events)
        {
            if (e.calendar != cal.id)
                continue;

            const std::string uid { Store::NewId() };
            e.id = url + uid + ".ics";
            e.calendar = newId;
            resources.emplace_back(e.id, ICal::Update({}, uid, { e }));
        }

        InServer(account, [cal, url, resources](SVCalDAV &dav){ return MakeCalendar(dav, url, cal.name, HexColor(cal.color), resources); },
                 [moved](const std::string &error){ moved(error, {}); });
        return;
    }

    auto left { std::make_shared<std::string>() };

    InServers({ cal.account, account }, [cal, url, left](std::vector<SVCalDAV> &servers) -> std::string {
        Contents contents;
        std::vector<std::pair<std::string, std::string>> resources;

        if (const std::string error { ReadContents(servers[0], cal.url, contents) }; !error.empty())
            return error;

        for (const auto &r : contents.resources)
        {
            resources.emplace_back(url + Store::NewId() + ".ics", ICal::CopyAll(r.data));

            if (resources.back().second.empty())
                return "One of its events couldn't be read.";
        }

        if (const std::string error { MakeCalendar(servers[1], url, cal.name, HexColor(cal.serverColor), resources) }; !error.empty())
            return error;

        *left = DeleteIfSame(servers[0], cal.url, contents);
        return {};
    }, [cal, left, moved](const std::string &error){
        if (error.empty() && left->empty())
            DropChanges(cal.account, cal.id);

        moved(error, *left);
    });
}

static void MoveToComputer(const Calendar &cal, const std::string &before,
                           std::function<void(const std::string &, const std::string &)> done) noexcept
{
    auto contents { std::make_shared<Contents>() };
    auto events { std::make_shared<std::vector<Event>>() };
    const std::string newId { Store::NewId() };

    const auto copied { [=](const std::string &error){
        if (!error.empty())
        {
            SetBusy(cal.id, false);
            return done(error, cal.id);
        }

        // First here (and in its file), then it's deleted from there
        Calendar here;
        here.id = newId;
        here.name = cal.name;
        here.color = cal.color;
        here.visible = cal.visible;
        s_store.calendars.push_back(here);
        s_store.placeCalendar(newId, before);
        s_store.events.insert(s_store.events.end(), events->begin(), events->end());

        if (!s_store.save(Store::DefaultPath()))
        {
            std::erase_if(s_store.events, [&newId](const Event &e){ return e.calendar == newId; });
            std::erase_if(s_store.calendars, [&newId](const Calendar &c){ return c.id == newId; });
            SetBusy(cal.id, false);
            return done("It couldn't be saved on this computer.", cal.id);
        }

        s_hidden.insert(cal.id);
        ForgetSteps();
        Reload();
        SetBusy(newId, true);

        InServer(cal.account, [url { cal.url }, contents](SVCalDAV &dav){ return DeleteIfSame(dav, url, *contents); },
                 [=](const std::string &error){
            if (error.empty())
                DropChanges(cal.account, cal.id);
            else
                s_hidden.erase(cal.id);

            s_busy.erase(cal.id);
            Reload();
            SetBusy(newId, false);
            Refresh();
            done(error.empty() ? "" : AlsoThere(error), newId);
        });
    } };

    InServer(cal.account, [cal, contents, events, newId](SVCalDAV &dav) -> std::string {
        if (const std::string error { ReadContents(dav, cal.url, *contents) }; !error.empty())
            return error;

        for (const auto &r : contents->resources)
        {
            auto parsed { ICal::Parse(r.data, r.href, newId) };

            if (parsed.empty() && r.data.find("STATUS:CANCELLED") == std::string::npos)
                return "One of its events couldn't be read.";

            for (Event &e : parsed)
            {
                e.id = Store::NewId();
                e.occurrenceOf = 0; // On its own: its series has an exception that day
                events->push_back(std::move(e));
            }
        }

        return {};
    }, copied);
}

void MoveCalendar(const std::string &id, const std::string &account, const std::string &before,
                  std::function<void(const std::string &, const std::string &)> done) noexcept
{
    const Calendar *c { s_store.calendar(id) };

    if (!c || c->readOnly || c->account == account)
        return done("The calendar is gone.", id);

    const Calendar cal { *c };

    if (cal.remote())
    {
        if (!Deletable(cal))
            return done("The server doesn't allow it.", id);

        const auto changes { ReadOutbox(cal.account) };

        if (std::any_of(changes.begin(), changes.end(), [&id](const RemoteChange &change){ return change.calendar == id; }))
        {
            Refresh();
            return done("It has changes that aren't in its server yet. Try again once they are.", id);
        }
    }

    SetBusy(id, true);

    if (account.empty())
        MoveToComputer(cal, before, std::move(done));
    else
        MoveToAccount(cal, account, before, std::move(done));
}

bool Busy(const std::string &calendar) noexcept
{
    return s_busy.contains(calendar);
}

bool Syncing(const std::string &calendar) noexcept
{
    return s_busy.contains(calendar) || s_syncing.contains(calendar);
}

CZSignal<> &OnSyncingChanged() noexcept
{
    static CZSignal<> signal;
    return signal;
}

CZSignal<const std::string &, const std::string &> &OnProblem() noexcept
{
    static CZSignal<const std::string &, const std::string &> signal;
    return signal;
}

void CheckProblems() noexcept
{
    for (const std::string &account : RemoteCache::Accounts())
        if (const std::string text { TakeProblem(account) }; !text.empty())
            OnProblem().notify(AccountName(account), text);
}

void Refresh() noexcept
{
    if (s_accounts && !s_accounts->accounts().empty())
        WriteFile(SyncRequestPath(), "");
}

CZSignal<> &OnChanged() noexcept
{
    static CZSignal<> signal;
    return signal;
}

/// What changed since @p before.
static Step StepSince(const std::string &name, const Store &before) noexcept
{
    Step step;
    step.name = name;

    if (before.calendars != s_store.calendars)
    {
        step.calendarsBefore = before.calendars;
        step.calendarsAfter = s_store.calendars;
    }

    std::map<std::string, const Event*> old;

    for (const Event &e : before.events)
        old[e.id] = &e;

    for (const Event &e : s_store.events)
    {
        const auto it { old.find(e.id) };

        if (it == old.end())
            step.events.push_back({ e.id, std::nullopt, e });
        else
        {
            if (!(*it->second == e))
                step.events.push_back({ e.id, *it->second, e });

            old.erase(it);
        }
    }

    for (const auto &[id, e] : old)
        step.events.push_back({ id, *e, std::nullopt });

    return step;
}

/// Does @p step again, or (@p back) undoes it.
static void Apply(const Step &step, bool back) noexcept
{
    const Store before { s_store };

    if (const auto &calendars { back ? step.calendarsBefore : step.calendarsAfter }; !calendars.empty())
    {
        // The Internet accounts' ones may have changed since: only what this changed is undone
        const auto &others { back ? step.calendarsAfter : step.calendarsBefore };
        const auto find { [](const std::vector<Calendar> &list, const std::string &id) -> const Calendar * {
            const auto it { std::find_if(list.begin(), list.end(), [&id](const Calendar &c){ return c.id == id; }) };
            return it == list.end() ? nullptr : &*it;
        } };
        std::vector<Calendar> now;

        for (const Calendar &c : calendars)
            if (!c.remote())
            {
                now.push_back(c);
                now.back().readOnly = false; // It may have been busy then
            }

        const size_t firstRemote { now.size() };

        for (const Calendar &c : s_store.calendars)
            if (c.remote())
            {
                now.push_back(c);

                const Calendar *target { find(calendars, c.id) }, *other { find(others, c.id) };

                if (target && other && target->name != other->name)
                    now.back().name = target->name;

                if (target && other && target->color != other->color)
                    now.back().color = target->color;
            }

        // Their order, if it changed that
        const auto order { [&find](const std::vector<Calendar> &list, const std::vector<Calendar> &in){
            std::vector<std::string> out;

            for (const Calendar &c : list)
                if (c.remote() && find(in, c.id))
                    out.push_back(c.id);

            return out;
        } };

        const bool reordered { order(calendars, others) != order(others, calendars) };

        if (reordered)
        {
            std::vector<std::string> accounts;

            for (const Calendar &c : now)
                if (std::find(accounts.begin(), accounts.end(), c.account) == accounts.end())
                    accounts.push_back(c.account);

            const auto place { [&](const Calendar &c){
                return std::pair { std::find(accounts.begin(), accounts.end(), c.account),
                                   std::find_if(calendars.begin(), calendars.end(), [&c](const Calendar &x){ return x.id == c.id; }) };
            } };

            std::stable_sort(now.begin() + ptrdiff_t(firstRemote), now.end(), [&place](const Calendar &a, const Calendar &b){ return place(a) < place(b); });
        }

        s_store.calendars = std::move(now);

        if (reordered)
            s_store.keepOrder();
    }

    for (const auto &change : step.events)
    {
        const auto &target { back ? change.before : change.after };
        Event *e { s_store.event(change.id) };

        if (!target)
            std::erase_if(s_store.events, [&change](const Event &x){ return x.id == change.id; });
        else if (e)
            *e = *target;
        else if (s_store.calendar(target->calendar))
            s_store.events.push_back(*target);
    }

    Commit(before);
    OnChanged().notify();
}

void Edit(const std::string &name, const std::function<void(Store&)> &change) noexcept
{
    const Store before { s_store };
    change(s_store);
    Commit(before);

    s_undo.push_back(StepSince(name, before));

    if (s_undo.size() > MaxUndo)
        s_undo.pop_front();

    s_redo.clear();
    OnChanged().notify();
}

void EditQuietly(const std::function<void(Store&)> &change) noexcept
{
    change(s_store);
    Save();
    OnChanged().notify();
}

// Not while a calendar is being moved: its events could be changed
bool CanUndo() noexcept { return !s_undo.empty() && s_busy.empty(); }
bool CanRedo() noexcept { return !s_redo.empty() && s_busy.empty(); }
std::string UndoName() noexcept { return s_undo.empty() ? "Undo" : "Undo " + s_undo.back().name; }
std::string RedoName() noexcept { return s_redo.empty() ? "Redo" : "Redo " + s_redo.back().name; }

void Undo() noexcept
{
    if (!CanUndo())
        return;

    s_redo.push_back(std::move(s_undo.back()));
    s_undo.pop_back();
    Apply(s_redo.back(), true);
}

void Redo() noexcept
{
    if (!CanRedo())
        return;

    s_undo.push_back(std::move(s_redo.back()));
    s_redo.pop_back();
    Apply(s_undo.back(), false);
}

CalendarWindow &Window() noexcept
{
    if (!s_window)
    {
        s_window = std::make_unique<CalendarWindow>();
        s_window->onMappedChanged.subscribe(s_window.get(), []{
            // Closed: quits (like a single window app; the alerts keep working through cz-taskd)
            if (!s_window->mapped())
                CZTimer::OneShot(0, [](CZTimer*){ MApp::Get()->exit(); });
        });
    }

    return *s_window;
}

void About(const std::string &activationToken) noexcept
{
    if (!s_about)
    {
        s_about = std::make_unique<MAboutWindow>(MAboutWindow::Info {
            .name = "Calendar",
            .version = APP_VERSION,
            .description = "Keep track of your events, with alerts even while it's closed, and in sync with your Internet accounts.",
            .details = {
                { "Developer", "Eduardo Hopperdietzel" },
                { "Contact", "ehopperdietzel@gmail.com", "mailto:ehopperdietzel@gmail.com" },
                { "Source Code", "github.com/CuarzoSoftware/Calendar", "https://github.com/CuarzoSoftware/Calendar" },
                { "Report a Bug", "Issues on GitHub", "https://github.com/CuarzoSoftware/Calendar/issues" },
                { "License", "GNU LGPL 2.1", "https://github.com/CuarzoSoftware/Calendar/blob/main/LICENSE" },
                { "Part of", "Cuarzo Desktop", "https://github.com/CuarzoSoftware/Cuarzo" } },
            .copyright = "Copyright © 2026 Eduardo Hopperdietzel",
            .icon = "xfcalendar" });
    }

    s_about->open(activationToken);
}

std::shared_ptr<HNClientAPI::HNClient> Heaven() noexcept
{
    static std::shared_ptr<HNClientAPI::HNClient> client;
    static bool tried { false };

    if (!tried)
    {
        tried = true;
        client = HNClientAPI::HNClient::GetOrMake();

        if (client)
        {
            client->setName("Calendar");

            // How the bar knows which windows are Calendar's
            auto app { MApp::Get() };
            client->setPrivateHandle(app->privateHandle());
            app->onPrivateHandleChanged.subscribe(app.get(), []{
                if (auto heaven { Heaven() })
                {
                    heaven->setPrivateHandle(MApp::Get()->privateHandle());
                    heaven->commit();
                }
            });

            // The bar's own "About" item, in the menu with the app's name
            client->onAbout.subscribe(app.get(), []{ About(Heaven()->activationToken()); });
            client->onQuit.subscribe(app.get(), []{ MApp::Get()->exit(); });
            client->commit();
        }
    }

    return client;
}

/* ---------------------------------------- Single instance ---------------------------------------- */

static int ShowMethod(sd_bus_message *m, void *, sd_bus_error *)
{
    const char *event { "" };
    int64_t date { 0 };
    sd_bus_message_read(m, "sx", &event, &date);
    const std::string id { event ? event : "" };

    // From the event loop (not inside the bus callback)
    CZTimer::OneShot(0, [id, date](CZTimer*){ Window().present(id, date); });
    return sd_bus_reply_method_return(m, "");
}

static const sd_bus_vtable CalendarVTable[] {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Show", "sx", "", ShowMethod, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END
};

void InitBus() noexcept
{
    s_bus = CZBus::GetOrMakeUser();

    if (!s_bus)
        return;

    if (sd_bus_add_object_vtable(s_bus->bus(), &s_object, BusPath, BusName, CalendarVTable, nullptr) >= 0)
        sd_bus_request_name(s_bus->bus(), BusName, 0);
}

bool ShowInRunning(const std::string &event, Time date) noexcept
{
    sd_bus *bus { nullptr };

    if (sd_bus_open_user(&bus) < 0)
        return false;

    sd_bus_message *call { nullptr };
    sd_bus_error error SD_BUS_ERROR_NULL;
    bool done { false };

    if (sd_bus_message_new_method_call(bus, &call, BusName, BusPath, BusName, "Show") >= 0 &&
        sd_bus_message_set_auto_start(call, false) >= 0 &&
        sd_bus_message_append(call, "sx", event.c_str(), int64_t(date)) >= 0)
        done = sd_bus_call(bus, call, 2000000, &error, nullptr) >= 0;

    sd_bus_error_free(&error);
    sd_bus_message_unref(call);
    sd_bus_flush_close_unref(bus);
    return done;
}

int FirstWeekDay() noexcept
{
    return 0;
}

}
