#include <Model/Store.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>
#include <sstream>
#include <unistd.h>
#include <fcntl.h>

namespace fs = std::filesystem;

namespace CL
{

const char *RepeatName(Repeat repeat) noexcept
{
    switch (repeat)
    {
    case Repeat::Daily:   return "Every Day";
    case Repeat::Weekly:  return "Every Week";
    case Repeat::Monthly: return "Every Month";
    case Repeat::Yearly:  return "Every Year";
    default:              return "None";
    }
}

const char *RepeatSummary(Repeat repeat) noexcept
{
    switch (repeat)
    {
    case Repeat::Daily:   return "Repeats Daily";
    case Repeat::Weekly:  return "Repeats Weekly";
    case Repeat::Monthly: return "Repeats Monthly";
    case Repeat::Yearly:  return "Repeats Yearly";
    default:              return "";
    }
}

static const char *RepeatKey(Repeat repeat) noexcept
{
    switch (repeat)
    {
    case Repeat::Daily:   return "daily";
    case Repeat::Weekly:  return "weekly";
    case Repeat::Monthly: return "monthly";
    case Repeat::Yearly:  return "yearly";
    default:              return "none";
    }
}

static Repeat RepeatFromKey(const std::string &key) noexcept
{
    if (key == "daily")   return Repeat::Daily;
    if (key == "weekly")  return Repeat::Weekly;
    if (key == "monthly") return Repeat::Monthly;
    if (key == "yearly")  return Repeat::Yearly;
    return Repeat::None;
}

int64_t Event::days() const noexcept
{
    return std::max<int64_t>(1, DayNumber(DayOf(end - 1)) - DayNumber(DayOf(start)) + 1);
}

const std::vector<AlertChoice> &AlertChoices(bool allDay) noexcept
{
    static const std::vector<AlertChoice> timed {
        { 0, "At time of event" }, { -5, "5 minutes before" }, { -10, "10 minutes before" },
        { -15, "15 minutes before" }, { -30, "30 minutes before" }, { -60, "1 hour before" },
        { -120, "2 hours before" }, { -1440, "1 day before" }, { -2880, "2 days before" } };

    static const std::vector<AlertChoice> days {
        { 9 * 60, "On day of event (9 AM)" }, { 9 * 60 - 1440, "1 day before (9 AM)" },
        { 9 * 60 - 2880, "2 days before (9 AM)" }, { 9 * 60 - 7 * 1440, "1 week before" } };

    return allDay ? days : timed;
}

std::string AlertName(const std::optional<int> &alert, bool allDay) noexcept
{
    if (!alert)
        return "None";

    for (const auto &choice : AlertChoices(allDay))
        if (choice.minutes == *alert)
            return choice.title;

    if (allDay)
        return "Custom";

    const int before { -*alert };

    if (before > 0 && before % 60 == 0)
        return std::to_string(before / 60) + (before == 60 ? " hour before" : " hours before");

    if (before > 0)
        return std::to_string(before) + " minutes before";

    return std::to_string(-before) + " minutes after";
}

const std::vector<ColorChoice> &ColorChoices() noexcept
{
    static const std::vector<ColorChoice> colors {
        { 0xFFE73359, "Red" }, { 0xFFEE8735, "Orange" }, { 0xFFF5C445, "Yellow" }, { 0xFF7BD34C, "Green" },
        { 0xFF4FACF2, "Blue" }, { 0xFFB260D3, "Purple" }, { 0xFF8B7251, "Brown" } };
    return colors;
}

/* ---------------------------------------- Recurrence ---------------------------------------- */

void ForEachStart(const Event &event, Time from, const std::function<bool(Time, Time)> &fn) noexcept
{
    const Day first { DayOf(event.start) };
    const int minute { event.allDay ? 0 : MinuteOf(event.start) };
    const Time duration { event.end - event.start };
    const int64_t days { event.days() };

    const auto occurrence { [&](const Day &day) -> std::pair<Time, Time> {
        const Time start { LocalTime(day, minute) };
        // All-day: whole local days (a DST change in between makes one 23 or 25 hours)
        return { start, event.allDay ? LocalTime(AddDays(day, days)) : start + duration };
    } };

    if (event.repeat == Repeat::None)
    {
        if (event.start >= from)
            fn(event.start, event.end);
        return;
    }

    const int64_t firstNumber { DayNumber(first) };
    const auto excluded { [&](int64_t number){
        return std::find(event.exceptions.begin(), event.exceptions.end(), number) != event.exceptions.end();
    } };
    const auto ended { [&](int64_t number){ return event.repeatUntil != 0 && number > event.repeatUntil; } };

    // Jumps close to @p from (a day earlier, for time zone slack), then steps
    const int64_t fromNumber { DayNumber(DayOf(from)) - 1 };

    const int every { std::max(1, event.repeatEvery) };

    // False: stops (the event ended, or @p fn had enough)
    const auto visit { [&](int64_t number){
        if (ended(number))
            return false;

        if (number < firstNumber || excluded(number))
            return true;

        const auto [start, end] { occurrence(FromDayNumber(number)) };
        return start < from || fn(start, end);
    } };

    if (event.repeat == Repeat::Daily)
    {
        int64_t k { std::max<int64_t>(0, (fromNumber - firstNumber) / every) };

        for (int guard = 0; guard < 100000; guard++, k++)
            if (!visit(firstNumber + k * every))
                return;

        return;
    }

    if (event.repeat == Repeat::Weekly)
    {
        // Weeks start on Mondays here (what the interval counts from, RFC 5545's default)
        const int64_t week { DayNumber(WeekStart(first, 1)) };
        const int days { event.repeatDays ? event.repeatDays : 1 << WeekDay(first) };
        int64_t k { std::max<int64_t>(0, (fromNumber - week) / (7 * every)) };

        for (int guard = 0; guard < 20000; guard++, k++)
            for (int d = 0; d < 7; d++)
                if (days & (1 << ((d + 1) % 7)) && !visit(week + k * 7 * every + d))
                    return;

        return;
    }

    // Monthly and yearly: on the same day of the month (months without it are skipped, like Feb
    // 30), or on the same week day of it (e.g. the second Tuesday)
    const int stepMonths { (event.repeat == Repeat::Monthly ? 1 : 12) * every };
    const Day fromDay { FromDayNumber(fromNumber) };
    int64_t k { std::max<int64_t>(0, ((fromDay.y - first.y) * 12 + (fromDay.m - first.m)) / stepMonths - 1) };

    for (int guard = 0; guard < 20000; guard++, k++)
    {
        const int total { first.y * 12 + (first.m - 1) + int(k) * stepMonths };
        Day day { total / 12, total % 12 + 1, first.d };
        const int last { DaysInMonth(day.y, day.m) };

        if (event.repeatWeek > 0)
            day.d = 1 + (WeekDay(first) - WeekDay({ day.y, day.m, 1 }) + 7) % 7 + (event.repeatWeek - 1) * 7;
        else if (event.repeatWeek < 0)
            day.d = last - (WeekDay({ day.y, day.m, last }) - WeekDay(first) + 7) % 7;

        if (day.d > last)
        {
            if (ended(DayNumber({ day.y, day.m, last })))
                return;

            continue;
        }

        if (!visit(DayNumber(day)))
            return;
    }
}

void RepeatFromStart(Event &event, Time oldStart) noexcept
{
    const Day from { DayOf(oldStart) }, to { DayOf(event.start) };

    if (from == to)
        return;

    if (event.repeatDays)
        event.repeatDays = uint8_t((event.repeatDays & ~(1 << WeekDay(from))) | (1 << WeekDay(to)));

    if (event.repeatWeek)
        event.repeatWeek = event.repeatWeek < 0 && to.d + 7 > DaysInMonth(to.y, to.m) ? -1 : WeekOfMonth(to);
}

std::vector<int64_t> MoveExceptions(const Event &event, const std::vector<int64_t> &days, int64_t from, int64_t to) noexcept
{
    std::vector<int64_t> out;

    for (int64_t day : days)
    {
        // Every day: they're the same days. On several week days: only the one moved changes
        const bool moves { event.repeat != Repeat::Daily && (event.repeatDays == 0 || WeekDay(FromDayNumber(day)) == WeekDay(FromDayNumber(from))) };
        out.push_back(moves ? day + to - from : day);
    }

    return out;
}

Time AlertTime(const Event &event, Time start) noexcept
{
    if (!event.alert)
        return 0;

    // All-day: a time of the local day (e.g. 9 AM), even across a DST change
    if (event.allDay)
        return LocalTime(DayOf(start), *event.alert);

    return start + Time(*event.alert) * 60;
}

std::optional<PendingAlert> NextAlert(const Event &event, Time after) noexcept
{
    if (!event.alert)
        return std::nullopt;

    // Occurrences whose alert may come after @p after start after this (an alert is at most a
    // week before its start, and all-day ones up to a day later)
    const Time from { after - Time(std::max(0, *event.alert)) * 60 - 2 * 86400 };
    const Time limit { std::max(after, event.start) + 5 * 366 * 86400 };
    std::optional<PendingAlert> found;

    ForEachStart(event, from, [&](Time start, Time end){
        if (start > limit)
            return false;

        const Time fire { AlertTime(event, start) };

        if (fire > after)
        {
            found = PendingAlert { fire, { &event, start, end } };
            return false;
        }

        return true;
    });

    return found;
}

/* ------------------------------------------- Store ------------------------------------------- */

fs::path Store::DefaultPath() noexcept
{
    if (const char *file { getenv("CZ_CALENDAR_FILE") }; file && file[0])
        return file;

    const char *data { getenv("XDG_DATA_HOME") };
    const char *home { getenv("HOME") };
    const fs::path base { data && data[0] == '/' ? fs::path(data) : fs::path(home ? home : "/tmp") / ".local/share" };
    return base / "cz-calendar" / "calendar.conf";
}

Store Store::Defaults() noexcept
{
    Store store;
    store.calendars = {
        { "home", "Home", 0xFF4FACF2, true },
        { "work", "Work", 0xFFE73359, true },
        { "family", "Family", 0xFF7BD34C, true },
        { "school", "School", 0xFFF5C445, true } };
    return store;
}

std::string Escape(const std::string &value) noexcept
{
    std::string out;

    for (char c : value)
    {
        if (c == '\\')
            out += "\\\\";
        else if (c == '\n')
            out += "\\n";
        else if (c != '\r')
            out += c;
    }

    return out;
}

std::string Unescape(const std::string &value) noexcept
{
    std::string out;

    for (size_t i = 0; i < value.size(); i++)
    {
        if (value[i] == '\\' && i + 1 < value.size())
        {
            out += value[i + 1] == 'n' ? '\n' : value[i + 1];
            i++;
        }
        else
            out += value[i];
    }

    return out;
}

bool Store::load(const fs::path &path) noexcept
{
    std::ifstream in { path };

    if (!in)
        return false;

    Store loaded;
    enum { None, InCalendar, InEvent, InShown, InOrder } section { None };
    std::string shownId;
    std::string line;

    while (std::getline(in, line))
    {
        if (line.empty() || line[0] == '#')
            continue;

        if (line == "[calendar]")
        {
            loaded.calendars.emplace_back();
            section = InCalendar;
            continue;
        }

        if (line == "[event]")
        {
            loaded.events.emplace_back();
            section = InEvent;
            continue;
        }

        if (line == "[remote]")
        {
            shownId.clear();
            section = InShown;
            continue;
        }

        if (line == "[order]")
        {
            section = InOrder;
            continue;
        }

        const size_t eq { line.find('=') };

        if (eq == std::string::npos)
            continue;

        const std::string key { line.substr(0, eq) };
        const std::string value { Unescape(line.substr(eq + 1)) };
        const auto number { [&value]() -> int64_t { return strtoll(value.c_str(), nullptr, 10); } };

        if (section == InCalendar)
        {
            Calendar &c { loaded.calendars.back() };

            if (key == "id")           c.id = value;
            else if (key == "name")    c.name = value;
            else if (key == "color")   c.color = 0xFF000000 | uint32_t(strtoul(value.c_str(), nullptr, 16));
            else if (key == "visible") c.visible = value != "0";
        }
        else if (section == InOrder)
        {
            if (key == "id")
                loaded.order.push_back(value);
        }
        else if (section == InShown)
        {
            if (key == "id")
                loaded.shown[shownId = value];
            else if (shownId.empty())
                continue;
            else if (key == "visible")
                loaded.shown[shownId].visible = value != "0";
            else if (key == "color")
                loaded.shown[shownId].color = 0xFF000000 | uint32_t(strtoul(value.c_str(), nullptr, 16));
        }
        else if (section == InEvent)
        {
            Event &e { loaded.events.back() };

            if (key == "id")              e.id = value;
            else if (key == "calendar")   e.calendar = value;
            else if (key == "title")      e.title = value;
            else if (key == "location")   e.location = value;
            else if (key == "notes")      e.notes = value;
            else if (key == "start")      e.start = number();
            else if (key == "end")        e.end = number();
            else if (key == "allday")     e.allDay = value == "1";
            else if (key == "repeat")     e.repeat = RepeatFromKey(value);
            else if (key == "until")      e.repeatUntil = number();
            else if (key == "every")      e.repeatEvery = std::max(1, int(number()));
            else if (key == "days")       e.repeatDays = uint8_t(number() & 0x7F);
            else if (key == "week")       e.repeatWeek = int(number());
            else if (key == "alert")      e.alert = int(number());
            else if (key == "except")
            {
                std::stringstream list { value };
                std::string item;

                while (std::getline(list, item, ','))
                    if (!item.empty())
                        e.exceptions.push_back(strtoll(item.c_str(), nullptr, 10));
            }
        }
    }

    // Events without an id, or ending before they start, are dropped (a damaged file)
    std::erase_if(loaded.events, [](const Event &e){ return e.id.empty() || e.end < e.start; });
    std::erase_if(loaded.calendars, [](const Calendar &c){ return c.id.empty(); });

    *this = std::move(loaded);
    return true;
}

bool Store::save(const fs::path &path) const noexcept
{
    std::ostringstream out;
    out << "# Cuarzo Calendar (cz-calendar): calendars and events. Times in seconds since the epoch\n";

    char color[8];

    for (const Calendar &c : calendars)
    {
        if (c.remote())
            continue;

        snprintf(color, sizeof(color), "%06X", c.color & 0xFFFFFF);
        out << "\n[calendar]\n"
            << "id=" << Escape(c.id) << '\n'
            << "name=" << Escape(c.name) << '\n'
            << "color=" << color << '\n'
            << "visible=" << (c.visible ? 1 : 0) << '\n';
    }

    for (const auto &[id, s] : shown)
    {
        out << "\n[remote]\n"
            << "id=" << Escape(id) << '\n'
            << "visible=" << (s.visible ? 1 : 0) << '\n';

        if (s.color)
        {
            snprintf(color, sizeof(color), "%06X", *s.color & 0xFFFFFF);
            out << "color=" << color << '\n';
        }
    }

    if (!order.empty())
    {
        out << "\n[order]\n";

        for (const std::string &id : order)
            out << "id=" << Escape(id) << '\n';
    }

    for (const Event &e : events)
    {
        if (const Calendar *c { calendar(e.calendar) }; c && c->remote())
            continue;

        out << "\n[event]\n"
            << "id=" << Escape(e.id) << '\n'
            << "calendar=" << Escape(e.calendar) << '\n'
            << "title=" << Escape(e.title) << '\n'
            << "start=" << e.start << '\n'
            << "end=" << e.end << '\n'
            << "allday=" << (e.allDay ? 1 : 0) << '\n';

        if (!e.location.empty()) out << "location=" << Escape(e.location) << '\n';
        if (!e.notes.empty())    out << "notes=" << Escape(e.notes) << '\n';
        if (e.repeat != Repeat::None) out << "repeat=" << RepeatKey(e.repeat) << '\n';
        if (e.repeatUntil != 0)  out << "until=" << e.repeatUntil << '\n';
        if (e.repeatEvery > 1)   out << "every=" << e.repeatEvery << '\n';
        if (e.repeatDays)        out << "days=" << int(e.repeatDays) << '\n';
        if (e.repeatWeek)        out << "week=" << e.repeatWeek << '\n';
        if (e.alert)             out << "alert=" << *e.alert << '\n';

        if (!e.exceptions.empty())
        {
            out << "except=";

            for (size_t i = 0; i < e.exceptions.size(); i++)
                out << (i ? "," : "") << e.exceptions[i];

            out << '\n';
        }
    }

    return WriteFile(path, out.str());
}

bool WriteFile(const fs::path &path, const std::string &data) noexcept
{
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);

    const fs::path temp { path.parent_path() / ("." + path.filename().string() + "." + std::to_string(getpid()) + ".tmp") };
    const int fd { open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600) };

    if (fd < 0)
        return false;

    size_t written { 0 };

    while (written < data.size())
    {
        const ssize_t n { write(fd, data.data() + written, data.size() - written) };

        if (n <= 0)
        {
            close(fd);
            fs::remove(temp, ec);
            return false;
        }

        written += size_t(n);
    }

    fsync(fd);
    close(fd);
    fs::rename(temp, path, ec);

    if (ec)
    {
        fs::remove(temp, ec);
        return false;
    }

    return true;
}

Calendar *Store::calendar(const std::string &id) noexcept
{
    for (Calendar &c : calendars)
        if (c.id == id)
            return &c;

    return nullptr;
}

const Calendar *Store::calendar(const std::string &id) const noexcept
{
    return const_cast<Store*>(this)->calendar(id);
}

Event *Store::event(const std::string &id) noexcept
{
    for (Event &e : events)
        if (e.id == id)
            return &e;

    return nullptr;
}

const Event *Store::event(const std::string &id) const noexcept
{
    return const_cast<Store*>(this)->event(id);
}

void Store::keepOrder() noexcept
{
    std::vector<std::string> now;

    for (const Calendar &c : calendars)
        if (c.remote())
            now.push_back(c.id);

    for (std::string &id : order)
        if (std::find(now.begin(), now.end(), id) == now.end())
            now.push_back(std::move(id));

    order = std::move(now);
}

void Store::placeCalendar(const std::string &id, const std::string &before) noexcept
{
    const auto from { std::find_if(calendars.begin(), calendars.end(), [&id](const Calendar &c){ return c.id == id; }) };

    if (from == calendars.end() || id == before)
        return;

    const Calendar moved { std::move(*from) };
    auto to { calendars.erase(from) };
    const auto inAccount { [&moved](const Calendar &c){ return c.account == moved.account; } };

    to = std::find_if(calendars.begin(), calendars.end(), [&](const Calendar &c){ return inAccount(c) && c.id == before; });

    if (to == calendars.end())
        to = std::find_if(calendars.rbegin(), calendars.rend(), inAccount).base();

    // None of its account: after the others (the ones on this computer, before)
    if (to == calendars.begin() && moved.remote() && before.empty())
        to = calendars.end();

    const bool remote { moved.remote() };
    calendars.insert(to, moved);

    if (remote)
        keepOrder();
}

uint32_t Store::colorOf(const Event &event) const noexcept
{
    const Calendar *c { calendar(event.calendar) };
    return c ? c->color : 0xFF8E8E93;
}

std::vector<Occurrence> Store::occurrences(Time from, Time to, bool visibleOnly) const noexcept
{
    std::vector<Occurrence> out;

    for (const Event &e : events)
    {
        if (visibleOnly)
            if (const Calendar *c { calendar(e.calendar) }; c && !c->visible)
                continue;

        // Ones starting before @p from may still overlap it: as early as their length
        const Time length { std::max<Time>(e.end - e.start, 0) + 2 * 86400 };

        ForEachStart(e, from - length, [&](Time start, Time end){
            if (start >= to)
                return false;

            if (end > from || (start >= from && end == start))
                out.push_back({ &e, start, end });

            return true;
        });
    }

    std::stable_sort(out.begin(), out.end(), [](const Occurrence &a, const Occurrence &b){
        if (a.event->allDay != b.event->allDay)
            return a.event->allDay;

        if (a.start != b.start)
            return a.start < b.start;

        return (a.end - a.start) > (b.end - b.start); // Longer first
    });

    return out;
}

std::string Store::newEventId(const std::string &calendarId) const noexcept
{
    const Calendar *c { calendar(calendarId) };
    return c && c->remote() ? c->url + NewId() + ".ics" : NewId();
}

bool Store::editable(const Event &event) const noexcept
{
    const Calendar *c { calendar(event.calendar) };
    return !c || !c->readOnly;
}

void Store::detachOccurrences(const std::string &seriesId, int64_t fromDay, const std::string &calendar) noexcept
{
    const auto detached { [&](const Event &e){ return e.occurrenceOf >= fromDay && e.occurrenceOf != 0 && e.id != seriesId && HrefOf(e.id) == seriesId; } };

    if (calendar.empty())
    {
        std::erase_if(events, detached);
        return;
    }

    for (Event &e : events)
        if (detached(e))
        {
            e.madeFrom = e.id;
            e.calendar = calendar;
            e.id = newEventId(calendar);
            e.occurrenceOf = 0;
        }
}

std::string Store::NewId() noexcept
{
    static std::mt19937_64 random { std::random_device{}() ^ uint64_t(Now()) };
    char id[40];
    snprintf(id, sizeof(id), "%016llx%08llx", (unsigned long long)random(), (unsigned long long)(random() & 0xFFFFFFFF));
    return id;
}

}
