#include <Model/Remote.h>
#include <Model/ICal.h>
#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <set>
#include <sstream>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace CL
{

fs::path AccountsDir() noexcept
{
    return Store::DefaultPath().parent_path() / "accounts";
}

fs::path SyncRequestPath() noexcept
{
    return AccountsDir() / "sync-now";
}

/// `[section]` lines then `key=value` ones, like the calendar's file.
static bool ReadSections(const fs::path &path, const std::function<void(const std::string &section)> &begin,
                         const std::function<void(const std::string &key, const std::string &value)> &value) noexcept
{
    std::ifstream in { path };

    if (!in)
        return false;

    std::string line;

    while (std::getline(in, line))
    {
        if (line.empty() || line[0] == '#')
            continue;

        if (line[0] == '[' && line.back() == ']')
            begin(line.substr(1, line.size() - 2));
        else if (const size_t eq { line.find('=') }; eq != std::string::npos)
            value(line.substr(0, eq), Unescape(line.substr(eq + 1)));
    }

    return true;
}

/// iCalendar lines end in \r\n: the files keep \n only (Escape()), so here they're put back.
static std::string WithReturns(const std::string &s) noexcept
{
    std::string out;
    out.reserve(s.size() + 64);

    for (size_t i = 0; i < s.size(); i++)
    {
        if (s[i] == '\n' && (i == 0 || s[i - 1] != '\r'))
            out += '\r';
        out += s[i];
    }

    return out;
}

/* ------------------------------------------- Cache ------------------------------------------- */

bool RemoteCache::load(const std::string &account) noexcept
{
    RemoteCache loaded;
    std::string section;
    Item *item { nullptr };
    const bool read { ReadSections(AccountsDir() / (account + ".conf"), [&](const std::string &name){
        section = name;
        item = nullptr;

        if (section == "calendar")
        {
            loaded.calendars.emplace_back();
            loaded.calendars.back().calendar.account = account;
        }
    }, [&](const std::string &key, const std::string &value){
        if (section == "calendar")
        {
            Entry &e { loaded.calendars.back() };

            if (key == "id")             e.calendar.id = value;
            else if (key == "url")       e.calendar.url = value;
            else if (key == "name")      e.calendar.name = value;
            else if (key == "readonly")  e.calendar.readOnly = value == "1";
            else if (key == "ctag")      e.ctag = value;
            else if (key == "color")
                e.calendar.color = e.calendar.serverColor = 0xFF000000 | uint32_t(strtoul(value.c_str(), nullptr, 16));
        }
        else if (section == "resource")
        {
            if (key == "href")
                item = &loaded.resources[value];
            else if (!item)
                return;
            else if (key == "calendar")  item->calendar = value;
            else if (key == "etag")      item->etag = value;
            else if (key == "replaced")  item->replaced.push_back(value);
            else if (key == "ics")       item->ics = WithReturns(value);
        }
    }) };

    if (read)
        *this = std::move(loaded);

    return read;
}

bool RemoteCache::save(const std::string &account) const noexcept
{
    std::ostringstream out;
    out << "# Cuarzo Calendar: the calendars of an Internet account, as its server has them\n";

    for (const Entry &e : calendars)
    {
        char color[8];
        snprintf(color, sizeof(color), "%06X", e.calendar.serverColor & 0xFFFFFF);
        out << "\n[calendar]\n"
            << "id=" << Escape(e.calendar.id) << '\n'
            << "url=" << Escape(e.calendar.url) << '\n'
            << "name=" << Escape(e.calendar.name) << '\n'
            << "color=" << color << '\n'
            << "readonly=" << (e.calendar.readOnly ? 1 : 0) << '\n'
            << "ctag=" << Escape(e.ctag) << '\n';
    }

    for (const auto &[href, r] : resources)
    {
        out << "\n[resource]\n"
            << "href=" << Escape(href) << '\n'
            << "calendar=" << Escape(r.calendar) << '\n'
            << "etag=" << Escape(r.etag) << '\n';

        for (const std::string &etag : r.replaced)
            out << "replaced=" << Escape(etag) << '\n';

        out << "ics=" << Escape(r.ics) << '\n';
    }

    return WriteFile(AccountsDir() / (account + ".conf"), out.str());
}

void RemoteCache::Remove(const std::string &account) noexcept
{
    std::error_code ec;

    for (const char *suffix : { ".conf", ".outbox", ".lock", ".problem" })
        fs::remove(AccountsDir() / (account + suffix), ec);
}

std::vector<std::string> RemoteCache::Accounts() noexcept
{
    std::vector<std::string> out;
    std::error_code ec;

    for (fs::directory_iterator it { AccountsDir(), ec }, end; !ec && it != end; it.increment(ec))
        if (it->path().extension() == ".conf" && it->path().filename().string()[0] != '.')
            out.push_back(it->path().stem().string());

    std::sort(out.begin(), out.end());
    return out;
}

const RemoteCache::Entry *RemoteCache::calendar(const std::string &id) const noexcept
{
    for (const Entry &e : calendars)
        if (e.calendar.id == id)
            return &e;

    return nullptr;
}

void SetProblem(const std::string &account, const std::string &text) noexcept
{
    WriteFile(AccountsDir() / (account + ".problem"), text);
}

std::string TakeProblem(const std::string &account) noexcept
{
    const fs::path path { AccountsDir() / (account + ".problem") };
    std::ifstream in { path };
    std::stringstream text;

    if (!in)
        return {};

    text << in.rdbuf();
    std::error_code ec;
    fs::remove(path, ec);
    return text.str();
}

/* ------------------------------------------ Syncing ------------------------------------------ */

fs::path SyncingDir() noexcept
{
    const char *runtime { getenv("XDG_RUNTIME_DIR") };
    return runtime && runtime[0] == '/' ? fs::path(runtime) / "cz-calendar" : fs::path();
}

void SetSyncing(const std::string &account, const std::set<std::string> &calendars) noexcept
{
    const fs::path dir { SyncingDir() };

    if (dir.empty())
        return;

    const fs::path path { dir / (account + ".syncing") };

    if (calendars.empty())
    {
        std::error_code ec;
        fs::remove(path, ec);
        return;
    }

    std::string text { "pid=" + std::to_string(getpid()) + "\n" };

    for (const std::string &id : calendars)
        text += "calendar=" + Escape(id) + "\n";

    WriteFile(path, text);
}

std::set<std::string> Syncing() noexcept
{
    std::set<std::string> out;
    std::error_code ec;
    const fs::path dir { SyncingDir() };

    if (dir.empty())
        return out;

    for (fs::directory_iterator it { dir, ec }, end; !ec && it != end; it.increment(ec))
    {
        if (it->path().extension() != ".syncing")
            continue;

        bool alive { false };

        ReadSections(it->path(), [](const std::string &){}, [&](const std::string &key, const std::string &value){
            if (key == "pid")
                if (const pid_t pid { pid_t(strtol(value.c_str(), nullptr, 10)) }; pid > 0)
                    alive = kill(pid, 0) == 0 || errno == EPERM;

            if (key == "calendar" && alive)
                out.insert(value);
        });
    }

    return out;
}

/* ------------------------------------------- Outbox ------------------------------------------- */

std::vector<RemoteChange> ReadOutbox(const std::string &account) noexcept
{
    std::vector<RemoteChange> out;

    ReadSections(AccountsDir() / (account + ".outbox"), [&](const std::string &){
        out.emplace_back();
    }, [&](const std::string &key, const std::string &value){
        if (out.empty())
            return;

        RemoteChange &c { out.back() };

        if (key == "id")             c.id = value;
        else if (key == "href")      c.href = value;
        else if (key == "calendar")  c.calendar = value;
        else if (key == "etag")      c.etag = value;
        else if (key == "remove")    c.remove = value == "1";
        else if (key == "name")      c.name = value;
        else if (key == "color")     c.color = 0xFF000000 | uint32_t(strtoul(value.c_str(), nullptr, 16));
        else if (key == "ics")       c.ics = WithReturns(value);
    });

    std::erase_if(out, [](const RemoteChange &c){ return c.id.empty() || c.href.empty(); });
    return out;
}

bool EditOutbox(const std::string &account, const std::function<void(std::vector<RemoteChange>&)> &edit) noexcept
{
    std::error_code ec;
    fs::create_directories(AccountsDir(), ec);

    const int lock { open((AccountsDir() / (account + ".lock")).c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600) };

    if (lock < 0)
        return false;

    flock(lock, LOCK_EX);

    std::vector<RemoteChange> changes { ReadOutbox(account) };
    edit(changes);

    const fs::path path { AccountsDir() / (account + ".outbox") };
    bool done { true };

    if (changes.empty())
        fs::remove(path, ec);
    else
    {
        std::ostringstream out;
        out << "# Cuarzo Calendar: changes to be sent to the account's server\n";

        for (const RemoteChange &c : changes)
        {
            out << "\n[change]\n"
                << "id=" << Escape(c.id) << '\n'
                << "href=" << Escape(c.href) << '\n'
                << "calendar=" << Escape(c.calendar) << '\n'
                << "etag=" << Escape(c.etag) << '\n';

            if (c.name)
                out << "name=" << Escape(*c.name) << '\n';

            if (c.color)
            {
                char color[8];
                snprintf(color, sizeof(color), "%06X", *c.color & 0xFFFFFF);
                out << "color=" << color << '\n';
            }

            if (c.remove)
                out << "remove=1\n";
            else if (!c.ofCalendar())
                out << "ics=" << Escape(c.ics) << '\n';
        }

        done = WriteFile(path, out.str());
    }

    close(lock); // Unlocks it
    return done;
}

bool QueueChange(const std::string &account, RemoteChange change) noexcept
{
    return EditOutbox(account, [&change](std::vector<RemoteChange> &changes){
        for (const RemoteChange &c : changes)
            if (c.href == change.href)
            {
                change.etag = c.etag; // Over the version the earlier one changed

                if (!change.name)
                    change.name = c.name;

                if (!change.color)
                    change.color = c.color;
            }

        std::erase_if(changes, [&change](const RemoteChange &c){ return c.href == change.href; });
        changes.push_back(std::move(change));
    });
}

/* -------------------------------------------- Store -------------------------------------------- */

void LoadRemote(Store &store) noexcept
{
    std::set<std::string> gone;

    for (const Calendar &c : store.calendars)
        if (c.remote())
            gone.insert(c.id);

    std::erase_if(store.events, [&gone](const Event &e){ return gone.contains(e.calendar); });
    std::erase_if(store.calendars, [](const Calendar &c){ return c.remote(); });
    store.resources.clear();

    for (const std::string &account : RemoteCache::Accounts())
    {
        RemoteCache cache;

        if (!cache.load(account))
            continue;

        for (const RemoteChange &c : ReadOutbox(account))
        {
            if (c.remove)
            {
                cache.resources.erase(c.href);
                continue;
            }

            if (c.ofCalendar())
            {
                for (RemoteCache::Entry &e : cache.calendars)
                    if (e.calendar.id == c.calendar)
                    {
                        e.calendar.name = c.name.value_or(e.calendar.name);
                        e.calendar.color = e.calendar.serverColor = c.color.value_or(e.calendar.serverColor);
                    }

                continue;
            }

            RemoteCache::Item &item { cache.resources[c.href] };
            item.calendar = c.calendar;
            item.ics = c.ics;
        }

        // As the user ordered them, then the others as the server has them
        std::stable_sort(cache.calendars.begin(), cache.calendars.end(), [&store](const RemoteCache::Entry &a, const RemoteCache::Entry &b){
            return std::find(store.order.begin(), store.order.end(), a.calendar.id) < std::find(store.order.begin(), store.order.end(), b.calendar.id);
        });

        for (const RemoteCache::Entry &entry : cache.calendars)
        {
            Calendar c { entry.calendar };

            if (const auto it { store.shown.find(c.id) }; it != store.shown.end())
            {
                c.visible = it->second.visible;
                c.color = it->second.color.value_or(c.serverColor);
            }

            store.calendars.push_back(std::move(c));
        }

        for (auto &[href, item] : cache.resources)
        {
            if (!cache.calendar(item.calendar))
                continue;

            for (Event &e : ICal::Parse(item.ics, href, item.calendar))
                store.events.push_back(std::move(e));

            store.resources[href] = std::move(static_cast<Resource&>(item));
        }
    }
}

std::map<std::string, std::vector<RemoteChange>> RemoteChanges(const Store &before, Store &after,
                                                               std::map<std::string, std::string> &removed) noexcept
{
    // The events of each remote resource
    const auto group { [](const Store &store){
        std::map<std::string, std::vector<Event>> out;
        std::set<std::string> remote;

        for (const Calendar &c : store.calendars)
            if (c.remote())
                remote.insert(c.id);

        for (const Event &e : store.events)
            if (remote.contains(e.calendar))
                out[Store::HrefOf(e.id)].push_back(e);

        return out;
    } };

    const auto was { group(before) };
    auto is { group(after) };
    std::map<std::string, std::vector<RemoteChange>> changes;

    // Renamed, or another color: for everyone who has them (a read-only one's color is only changed here)
    for (Calendar &c : after.calendars)
    {
        const Calendar *old { before.calendar(c.id) };

        if (!c.remote() || c.readOnly || !old || (old->name == c.name && old->color == c.color))
            continue;

        RemoteChange change { Store::NewId(), c.url, c.id, {}, {} };

        if (old->name != c.name)
            change.name = c.name;

        if (old->color != c.color)
            change.color = c.serverColor = c.color;

        changes[c.account].push_back(std::move(change));
    }

    const auto hasSeries { [](const std::string &href, const std::vector<Event> &events){
        return std::any_of(events.begin(), events.end(), [&href](const Event &e){ return e.id == href; });
    } };

    // A series deleted: its changed occurrences too (not other events in the same resource: "#@")
    for (const auto &[href, events] : was)
        if (const auto it { is.find(href) }; it != is.end() && hasSeries(href, events) && !hasSeries(href, it->second))
        {
            const auto ofSeries { [&href](const Event &e){ return Store::HrefOf(e.id) == href && !e.id.starts_with(href + "#@"); } };
            std::erase_if(after.events, ofSeries);
            std::erase_if(it->second, ofSeries);

            if (it->second.empty())
                is.erase(it);
        }

    // Deleted
    for (const auto &[href, events] : was)
    {
        if (is.contains(href))
            continue;

        const Calendar *c { before.calendar(events.front().calendar) };

        if (c->readOnly)
            continue; // Never (the editor doesn't let them be changed)

        RemoteChange change { Store::NewId(), href, c->id, {}, {}, true };

        if (const auto r { before.resources.find(href) }; r != before.resources.end())
        {
            change.etag = r->second.etag;
            removed[href] = r->second.ics;
        }

        after.resources.erase(href);
        changes[c->account].push_back(std::move(change));
    }

    for (const auto &[href, events] : is)
    {
        if (const auto it { was.find(href) }; it != was.end() && it->second == events)
            continue;

        const Calendar *c { after.calendar(events.front().calendar) };

        if (c->readOnly)
            continue;

        Resource &r { after.resources[href] };
        r.calendar = c->id;

        std::string uid { href.substr(href.rfind('/') + 1) };

        if (uid.ends_with(".ics"))
            uid.resize(uid.size() - 4);

        // New here: back from being deleted, or made from another
        if (r.ics.empty())
        {
            const std::string &from { events.front().madeFrom };
            const std::string fromHref { Store::HrefOf(from) };

            if (const auto it { removed.find(href) }; it != removed.end())
                r.ics = it->second;
            else if (const auto source { before.resources.find(fromHref) }; !from.empty() && source != before.resources.end())
                r.ics = ICal::Copy(source->second.ics, from, uid);
            else if (const auto gone { removed.find(fromHref) }; !from.empty() && gone != removed.end())
                r.ics = ICal::Copy(gone->second, from, uid);
        }

        r.ics = ICal::Update(r.ics, uid, events);
        changes[c->account].push_back({ Store::NewId(), href, c->id, r.etag, r.ics, false });
    }

    return changes;
}

}
