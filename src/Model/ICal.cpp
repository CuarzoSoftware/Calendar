#include <Model/ICal.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <set>

namespace CL::ICal
{

/* ------------------------------------------- Text ------------------------------------------- */

struct Line
{
    std::string name;       ///< Upper case
    std::string params;     ///< As written, e.g. "TZID=America/Santiago;X=1"
    std::string value;

    /// The value of the parameter @p key (upper case), without quotes.
    std::string param(const std::string &key) const noexcept;
};

struct Component
{
    std::string name;       ///< Upper case
    std::vector<Line> lines;
    std::vector<Component> children;

    const Line *line(const char *lineName) const noexcept
    {
        for (const Line &l : lines)
            if (l.name == lineName)
                return &l;
        return nullptr;
    }

    std::string value(const char *lineName) const noexcept
    {
        const Line *l { line(lineName) };
        return l ? l->value : std::string();
    }

    void remove(const char *lineName) noexcept
    {
        std::erase_if(lines, [lineName](const Line &l){ return l.name == lineName; });
    }

    /// Replaces the first one in its place (and removes others), or adds it.
    void set(const char *lineName, const std::string &value, const std::string &params = "") noexcept
    {
        for (size_t i = 0; i < lines.size(); i++)
            if (lines[i].name == lineName)
            {
                lines[i].value = value;
                lines[i].params = params;

                for (size_t j = lines.size() - 1; j > i; j--)
                    if (lines[j].name == lineName)
                        lines.erase(lines.begin() + long(j));
                return;
            }

        lines.push_back({ lineName, params, value });
    }
};

static std::string Upper(std::string s) noexcept
{
    for (char &c : s)
        if (c >= 'a' && c <= 'z')
            c = char(c - 32);
    return s;
}

/// Splits @p s by @p by, not inside quotes.
static std::vector<std::string> Split(const std::string &s, char by) noexcept
{
    std::vector<std::string> out { "" };
    bool quoted { false };

    for (char c : s)
    {
        if (c == '"')
            quoted = !quoted;

        if (c == by && !quoted)
            out.emplace_back();
        else
            out.back() += c;
    }

    return out;
}

std::string Line::param(const std::string &key) const noexcept
{
    for (const std::string &p : Split(params, ';'))
    {
        const size_t eq { p.find('=') };

        if (eq == std::string::npos || Upper(p.substr(0, eq)) != key)
            continue;

        std::string v { p.substr(eq + 1) };
        std::erase(v, '"');
        return v;
    }

    return {};
}

static std::string UnescapeText(const std::string &s) noexcept
{
    std::string out;

    for (size_t i = 0; i < s.size(); i++)
    {
        if (s[i] != '\\' || i + 1 == s.size())
        {
            out += s[i];
            continue;
        }

        i++;
        out += s[i] == 'n' || s[i] == 'N' ? '\n' : s[i];
    }

    return out;
}

static std::string EscapeText(const std::string &s) noexcept
{
    std::string out;

    for (char c : s)
    {
        if (c == '\n')
            out += "\\n";
        else if (c == '\\' || c == ';' || c == ',')
            (out += '\\') += c;
        else if (c != '\r')
            out += c;
    }

    return out;
}

/// The top component (VCALENDAR) of @p ics, named "" if it isn't one.
static Component ReadComponents(const std::string &ics) noexcept
{
    // Lines, unfolded (one starting with a space continues the previous one)
    std::vector<std::string> lines;

    for (size_t i = 0; i < ics.size();)
    {
        size_t end { ics.find('\n', i) };

        if (end == std::string::npos)
            end = ics.size();

        std::string line { ics.substr(i, end - i) };
        i = end + 1;

        if (!line.empty() && line.back() == '\r')
            line.pop_back();

        if (!line.empty() && (line[0] == ' ' || line[0] == '\t') && !lines.empty())
            lines.back() += line.substr(1);
        else if (!line.empty())
            lines.push_back(std::move(line));
    }

    std::vector<Component> open;

    for (const std::string &text : lines)
    {
        // name[;params]:value (a : in a quoted parameter isn't the one)
        size_t colon { std::string::npos };
        bool quoted { false };

        for (size_t i = 0; i < text.size(); i++)
        {
            if (text[i] == '"')
                quoted = !quoted;
            else if (text[i] == ':' && !quoted)
            {
                colon = i;
                break;
            }
        }

        if (colon == std::string::npos)
            continue;

        const std::string head { text.substr(0, colon) };
        const size_t semi { head.find(';') };
        Line line { Upper(head.substr(0, semi)), semi == std::string::npos ? "" : head.substr(semi + 1), text.substr(colon + 1) };

        if (line.name == "BEGIN")
        {
            if (open.size() > 16)
                return {};

            open.push_back({ Upper(line.value), {}, {} });
        }
        else if (line.name == "END")
        {
            if (open.empty() || open.back().name != Upper(line.value))
                return {};

            Component done { std::move(open.back()) };
            open.pop_back();

            if (open.empty())
                return done.name == "VCALENDAR" ? done : Component {};

            open.back().children.push_back(std::move(done));
        }
        else if (!open.empty())
            open.back().lines.push_back(std::move(line));
    }

    return {};
}

static void Write(const Component &c, std::string &out) noexcept
{
    // Lines of up to 75 bytes (never splitting an UTF-8 character)
    const auto fold { [&out](const std::string &line){
        size_t i { 0 }, width { 75 };

        while (line.size() - i > width)
        {
            size_t end { i + width };

            while (end > i + 1 && (uint8_t(line[end]) & 0xC0) == 0x80)
                end--;

            out.append(line, i, end - i);
            out += "\r\n ";
            i = end;
            width = 74;
        }

        out.append(line, i);
        out += "\r\n";
    } };

    fold("BEGIN:" + c.name);

    for (const Line &l : c.lines)
        fold(l.name + (l.params.empty() ? "" : ";" + l.params) + ":" + l.value);

    for (const Component &child : c.children)
        Write(child, out);

    fold("END:" + c.name);
}

/* ------------------------------------------- Times ------------------------------------------- */

using namespace std::chrono;

/// How a time is written.
struct Style
{
    enum Kind { Date, UTC, Zoned, Floating } kind { UTC };
    std::string tzid {};
};

/// The time zone @p tzid names ("America/Santiago", or ending in it as some apps write), nullptr: unknown.
static const time_zone *Zone(std::string tzid) noexcept
{
    try
    {
        const tzdb &db { get_tzdb() };

        while (!tzid.empty())
        {
            const auto known { [&tzid](const auto &z){ return z.name() == tzid; } };

            if (std::any_of(db.zones.begin(), db.zones.end(), known) || std::any_of(db.links.begin(), db.links.end(), known))
                return db.locate_zone(tzid);

            const size_t slash { tzid.find('/') };

            if (slash == std::string::npos)
                return nullptr;

            tzid = tzid.substr(slash + 1);
        }
    }
    catch (...) {}

    return nullptr;
}

/// The same, remembering the last one (events of a calendar are mostly in one).
static const time_zone *CachedZone(const std::string &tzid) noexcept
{
    static thread_local std::string lastId;
    static thread_local const time_zone *last { nullptr };

    if (tzid != lastId)
    {
        last = Zone(tzid);
        lastId = tzid;
    }

    return last;
}

static std::string LocalZoneName() noexcept
{
    try { return std::string(current_zone()->name()); }
    catch (...) { return {}; }
}

static bool ReadNumbers(const std::string &v, int &y, int &mo, int &d, int &h, int &mi, int &s) noexcept
{
    h = mi = s = 0;
    const int n { sscanf(v.c_str(), "%4d%2d%2dT%2d%2d%2d", &y, &mo, &d, &h, &mi, &s) };
    return (n == 3 || n == 5 || n == 6) && mo >= 1 && mo <= 12 && d >= 1 && d <= DaysInMonth(y, mo) &&
           h >= 0 && h < 24 && mi >= 0 && mi < 60 && s >= 0 && s <= 60;
}

/// The time @p value (of a property with the parameters of @p line): dates are their local midnight.
static std::optional<Time> ReadTime(const std::string &value, const Line &line, Style *style = nullptr) noexcept
{
    int y, mo, d, h, mi, s;

    if (!ReadNumbers(value, y, mo, d, h, mi, s))
        return std::nullopt;

    const Day day { y, mo, d };

    if (value.find('T') == std::string::npos)
    {
        if (style)
            *style = { Style::Date };
        return LocalTime(day);
    }

    const Time wall { DayNumber(day) * 86400 + h * 3600 + mi * 60 + s };

    if (value.back() == 'Z')
    {
        if (style)
            *style = { Style::UTC };
        return wall;
    }

    const std::string tzid { line.param("TZID") };

    if (const time_zone *zone { tzid.empty() ? nullptr : CachedZone(tzid) })
    {
        if (style)
            *style = { Style::Zoned, tzid };

        try { return Time(zone->to_sys(local_seconds { seconds { wall } }, choose::earliest).time_since_epoch().count()); }
        catch (...) {}
    }

    if (style)
        *style = { Style::Floating };
    return LocalTime(day, h * 60 + mi) + s;
}

static std::string DateText(const Day &day) noexcept
{
    char out[24];
    snprintf(out, sizeof(out), "%04d%02d%02d", day.y, day.m, day.d);
    return out;
}

/// Seconds since the epoch, taken as a wall clock time.
static std::string WallText(Time wall) noexcept
{
    const int64_t number { wall >= 0 ? wall / 86400 : -((-wall + 86399) / 86400) };
    const int second { int(wall - number * 86400) };
    char out[16];
    snprintf(out, sizeof(out), "T%02d%02d%02d", second / 3600, second / 60 % 60, second % 60);
    return DateText(FromDayNumber(number)) + out;
}

static std::string TimeText(Time time, const Style &style) noexcept
{
    switch (style.kind)
    {
    case Style::Date:
        return DateText(DayOf(time));
    case Style::Zoned:
        if (const time_zone *zone { CachedZone(style.tzid) })
            return WallText(zone->to_local(sys_seconds { seconds { time } }).time_since_epoch().count());
        break;
    case Style::Floating:
    {
        const Day day { DayOf(time) };
        return WallText(DayNumber(day) * 86400 + MinuteOf(time) * 60);
    }
    default:
        break;
    }

    return WallText(time) + "Z";
}

static std::string TimeParams(const Style &style) noexcept
{
    if (style.kind == Style::Date)
        return "VALUE=DATE";

    if (style.kind == Style::Zoned)
        return "TZID=" + (style.tzid.find_first_of(":;,") == std::string::npos ? style.tzid : "\"" + style.tzid + "\"");

    return {};
}

/// Seconds of "-P1DT2H30M".
static std::optional<Time> ReadDuration(const std::string &v) noexcept
{
    size_t i { 0 };
    Time sign { 1 }, total { 0 };

    if (i < v.size() && (v[i] == '-' || v[i] == '+'))
        sign = v[i++] == '-' ? -1 : 1;

    if (i >= v.size() || v[i++] != 'P')
        return std::nullopt;

    while (i < v.size())
    {
        if (v[i] == 'T')
        {
            i++;
            continue;
        }

        Time n { 0 };
        const size_t digits { i };

        while (i < v.size() && v[i] >= '0' && v[i] <= '9' && n < 100000000)
            n = n * 10 + (v[i++] - '0');

        if (i == digits || i >= v.size())
            return std::nullopt;

        switch (v[i++])
        {
        case 'W': total += n * 7 * 86400; break;
        case 'D': total += n * 86400; break;
        case 'H': total += n * 3600; break;
        case 'M': total += n * 60; break;
        case 'S': total += n; break;
        default: return std::nullopt;
        }
    }

    return sign * total;
}

static std::string DurationText(int minutes) noexcept
{
    const int n { std::abs(minutes) };
    std::string out { minutes < 0 ? "-P" : "P" };

    if (n >= 1440)
        out += std::to_string(n / 1440) + "D";

    if (n % 1440 || n == 0)
    {
        out += "T";

        if (n % 1440 / 60)
            out += std::to_string(n % 1440 / 60) + "H";

        if (n % 60 || n == 0)
            out += std::to_string(n % 60) + "M";
    }

    return out;
}

static std::string OffsetText(seconds offset) noexcept
{
    const long n { std::labs(long(offset.count())) };
    char out[16];
    snprintf(out, sizeof(out), "%c%02ld%02ld", offset.count() < 0 ? '-' : '+', n / 3600 % 100, n / 60 % 60);
    return out;
}

/// The definition of @p tzid for events from @p from: its changes from then on (apps know the zone by its name anyway).
static Component TimeZone(const std::string &tzid, Time from) noexcept
{
    Component out { "VTIMEZONE", { { "TZID", "", tzid } }, {} };
    const time_zone *zone { CachedZone(tzid) };

    if (!zone)
        return out;

    const sys_seconds begin { seconds { from - 366 * 86400 } };
    const sys_seconds end { begin + days { 3660 } };
    sys_info info { zone->get_info(begin) };
    seconds before { info.offset };
    std::string start { "19700101T000000" };

    for (int guard = 0; guard < 64; guard++)
    {
        out.children.push_back({ info.save != minutes { 0 } ? "DAYLIGHT" : "STANDARD", {
            { "DTSTART", "", start },
            { "TZOFFSETFROM", "", OffsetText(before) },
            { "TZOFFSETTO", "", OffsetText(info.offset) },
            { "TZNAME", "", info.abbrev } }, {} });

        if (info.end >= end)
            break;

        // Local times of changes are told in the offset before them
        before = info.offset;
        start = WallText((info.end + before).time_since_epoch().count());
        info = zone->get_info(info.end);
    }

    return out;
}

/* ------------------------------------------- Events ------------------------------------------- */

static constexpr const char *WeekDays[7] { "SU", "MO", "TU", "WE", "TH", "FR", "SA" };

/// The rule @p rule of @p e (its start already read).
static void ReadRule(const std::string &rule, Event &e, const Style &style) noexcept
{
    std::map<std::string, std::string> parts;

    for (const std::string &part : Split(rule, ';'))
        if (const size_t eq { part.find('=') }; eq != std::string::npos)
            parts[Upper(part.substr(0, eq))] = Upper(part.substr(eq + 1));

    const std::string &freq { parts["FREQ"] };

    if (freq == "DAILY")        e.repeat = Repeat::Daily;
    else if (freq == "WEEKLY")  e.repeat = Repeat::Weekly;
    else if (freq == "MONTHLY") e.repeat = Repeat::Monthly;
    else if (freq == "YEARLY")  e.repeat = Repeat::Yearly;
    else return;

    e.repeatEvery = std::clamp(atoi(parts["INTERVAL"].c_str()), 1, 1000);
    const Day first { DayOf(e.start) };

    if (!parts["BYDAY"].empty())
    {
        uint8_t days { 0 };
        int nth { atoi(parts["BYSETPOS"].c_str()) };
        const std::vector<std::string> list { Split(parts["BYDAY"], ',') };

        for (const std::string &item : list)
        {
            if (item.size() < 2)
                continue;

            for (int d = 0; d < 7; d++)
                if (item.compare(item.size() - 2, 2, WeekDays[d]) == 0)
                    days |= uint8_t(1 << d);

            if (item.size() > 2)
                nth = atoi(item.c_str());
        }

        if (e.repeat == Repeat::Weekly || (e.repeat == Repeat::Daily && e.repeatEvery == 1))
        {
            e.repeat = Repeat::Weekly;
            e.repeatDays = days == (1 << WeekDay(first)) ? 0 : days;
        }
        else if (list.size() == 1 && days == (1 << WeekDay(first)) && nth >= -1 && nth <= 5 && nth != 0)
            e.repeatWeek = nth;
    }

    if (const std::string &until { parts["UNTIL"] }; !until.empty())
    {
        if (const auto time { ReadTime(until, Line {}) })
        {
            e.repeatUntil = DayNumber(DayOf(*time));

            // Before the occurrence of its day
            if (style.kind != Style::Date && until.find('T') != std::string::npos && MinuteOf(*time) < MinuteOf(e.start))
                e.repeatUntil--;
        }
    }
    else if (const int count { std::min(atoi(parts["COUNT"].c_str()), 5000) }; count > 0)
    {
        int n { 0 };
        Event series { e };
        series.exceptions.clear();
        ForEachStart(series, e.start, [&](Time start, Time){
            e.repeatUntil = DayNumber(DayOf(start));
            return ++n < count;
        });
    }
}

static std::string RuleText(const Event &e) noexcept
{
    static constexpr const char *names[] { "", "DAILY", "WEEKLY", "MONTHLY", "YEARLY" };
    std::string out { std::string("FREQ=") + names[int(e.repeat)] };
    const Day first { DayOf(e.start) };

    if (e.repeatEvery > 1)
        out += ";INTERVAL=" + std::to_string(e.repeatEvery);

    if (e.repeat == Repeat::Weekly && e.repeatDays)
    {
        std::string days;

        for (int d = 0; d < 7; d++)
            if (e.repeatDays & (1 << d))
                days += (days.empty() ? "" : ",") + std::string(WeekDays[d]);

        out += ";BYDAY=" + days;
    }
    else if (e.repeatWeek && (e.repeat == Repeat::Monthly || e.repeat == Repeat::Yearly))
    {
        if (e.repeat == Repeat::Yearly)
            out += ";BYMONTH=" + std::to_string(first.m);

        out += ";BYDAY=" + std::to_string(e.repeatWeek) + WeekDays[WeekDay(first)];
    }

    if (e.repeatUntil)
    {
        const Day last { FromDayNumber(e.repeatUntil) };
        out += ";UNTIL=" + (e.allDay ? DateText(last) : TimeText(LocalTime(last, 1439) + 59, { Style::UTC }));
    }

    return out;
}

/// An alarm that shows (Apple's apps write ones that do nothing, too).
static bool IsAlarm(const Component &c) noexcept
{
    return c.name == "VALARM" && c.line("TRIGGER") && Upper(c.value("ACTION")) != "NONE";
}

struct Read
{
    Event event;
    Style style;
    std::string recurrenceId;       ///< As written
    std::set<int64_t> deleted;      ///< EXDATE
    bool cancelled { false };
};

static std::optional<Read> ReadEvent(const Component &c) noexcept
{
    const Line *start { c.line("DTSTART") };

    if (!start)
        return std::nullopt;

    Read out;
    Event &e { out.event };
    const auto startTime { ReadTime(start->value, *start, &out.style) };

    if (!startTime)
        return std::nullopt;

    e.title = UnescapeText(c.value("SUMMARY"));
    e.location = UnescapeText(c.value("LOCATION"));
    e.notes = UnescapeText(c.value("DESCRIPTION"));
    e.start = *startTime;
    e.allDay = out.style.kind == Style::Date;
    e.end = e.allDay ? LocalTime(AddDays(DayOf(e.start), 1)) : e.start;

    if (const Line *end { c.line("DTEND") })
        e.end = ReadTime(end->value, *end).value_or(e.end);
    else if (const auto duration { ReadDuration(c.value("DURATION")) })
        e.end = e.allDay ? LocalTime(AddDays(DayOf(e.start), *duration / 86400)) : e.start + *duration;

    if (e.allDay)
        e.end = std::max(e.end, LocalTime(AddDays(DayOf(e.start), 1)));

    e.end = std::max(e.end, e.start);

    if (const Line *id { c.line("RECURRENCE-ID") })
    {
        out.recurrenceId = id->value;

        if (const auto time { ReadTime(id->value, *id) })
            e.occurrenceOf = DayNumber(DayOf(*time));
    }
    else if (const Line *rule { c.line("RRULE") })
        ReadRule(rule->value, e, out.style);

    for (const Line &l : c.lines)
        if (l.name == "EXDATE")
            for (const std::string &value : Split(l.value, ','))
                if (const auto time { ReadTime(value, l) })
                    out.deleted.insert(DayNumber(DayOf(*time)));

    for (const Component &alarm : c.children)
    {
        if (!IsAlarm(alarm))
            continue;

        const Line &trigger { *alarm.line("TRIGGER") };

        if (const auto before { ReadDuration(trigger.value) })
        {
            const Time from { Upper(trigger.param("RELATED")) == "END" ? e.end - e.start : 0 };
            e.alert = int((from + *before) / 60);
        }
        else if (const auto time { ReadTime(trigger.value, trigger) })
            e.alert = int((*time - e.start) / 60);

        if (e.alert)
            break;
    }

    out.cancelled = Upper(c.value("STATUS")) == "CANCELLED";
    return out;
}

/// The UID of the first event of @p top: the resource's one.
static std::string MainUid(const Component &top) noexcept
{
    for (const Component &c : top.children)
        if (c.name == "VEVENT")
            return c.value("UID");

    return {};
}

/**
 * What tells the event @p c from the others of its resource: its RECURRENCE-ID, none for the series
 * (or only event). A resource should have one event (and its occurrences), but some have more:
 * "@UID" before, for those.
 */
static std::string KeyOf(const Component &c, const std::string &mainUid) noexcept
{
    const std::string uid { c.value("UID") };
    const std::string id { c.value("RECURRENCE-ID") };
    return uid == mainUid ? id : "@" + uid + (id.empty() ? "" : "#" + id);
}

static std::string EventId(const std::string &href, const std::string &key) noexcept
{
    return key.empty() ? href : href + "#" + key;
}

std::vector<Event> Parse(const std::string &ics, const std::string &href, const std::string &calendar) noexcept
{
    std::vector<Event> events;
    std::map<std::string, std::set<int64_t>> changed; // By UID
    std::vector<std::string> uids; // Of events
    const Component top { ReadComponents(ics) };
    const std::string mainUid { MainUid(top) };

    for (const Component &c : top.children)
    {
        if (c.name != "VEVENT")
            continue;

        auto read { ReadEvent(c) };

        if (!read)
            continue;

        if (read->event.occurrenceOf)
            changed[c.value("UID")].insert(read->event.occurrenceOf);

        if (read->cancelled)
            continue;

        uids.push_back(c.value("UID"));
        read->event.id = EventId(href, KeyOf(c, mainUid));
        read->event.calendar = calendar;
        read->event.exceptions.assign(read->deleted.begin(), read->deleted.end());
        events.push_back(std::move(read->event));
    }

    for (size_t i = 0; i < events.size(); i++)
        if (Event &e { events[i] }; e.repeat != Repeat::None)
            for (int64_t day : changed[uids[i]])
                if (std::find(e.exceptions.begin(), e.exceptions.end(), day) == e.exceptions.end())
                    e.exceptions.push_back(day);

    return events;
}

static void AddZone(Component &top, const Style &style, Time from) noexcept
{
    if (style.kind != Style::Zoned)
        return;

    for (const Component &c : top.children)
        if (c.name == "VTIMEZONE" && c.value("TZID") == style.tzid)
            return;

    top.children.insert(top.children.begin(), TimeZone(style.tzid, from));
}

/// Writes @p e over @p c (an event that was @p old, or a new one).
static void WriteEvent(Component &top, Component &c, const Event &e, const Read *old, const std::set<int64_t> &changedDays) noexcept
{
    const Event none;
    const Event &o { old ? old->event : none };
    const bool repeats { e.repeat != Repeat::None };
    const std::string now { TimeText(Now(), { Style::UTC }) };
    bool touched { !old };

    const auto text { [&](const char *name, const std::string &value, const std::string &before){
        if (value == before && old)
            return;

        if (value.empty())
            c.remove(name);
        else
            c.set(name, EscapeText(value));

        touched = true;
    } };

    if (old && e.location != o.location)
        c.remove("X-APPLE-STRUCTURED-LOCATION"); // Where the old one was

    text("SUMMARY", e.title, o.title);
    text("LOCATION", e.location, o.location);
    text("DESCRIPTION", e.notes, o.notes);

    // Times: in the zone they were. Repeating ones need one (to follow its clock changes)
    Style style { old ? old->style : Style {} };

    if (e.allDay)
        style = { Style::Date };
    else if (style.kind == Style::Date)
        style = { Style::UTC };

    if (repeats && style.kind == Style::UTC && (!old || o.repeat == Repeat::None || o.allDay != e.allDay))
        if (const std::string zone { LocalZoneName() }; !zone.empty() && CachedZone(zone))
            style = { Style::Zoned, zone };

    const bool moved { !old || e.start != o.start || e.end != o.end || e.allDay != o.allDay || style.kind != old->style.kind };

    if (moved)
    {
        c.set("DTSTART", TimeText(e.start, style), TimeParams(style));
        c.set("DTEND", TimeText(e.end, style), TimeParams(style));
        c.remove("DURATION");
        AddZone(top, style, e.start);
        touched = true;
    }

    if (e.repeat != o.repeat || e.repeatEvery != o.repeatEvery || e.repeatDays != o.repeatDays ||
        e.repeatWeek != o.repeatWeek || e.repeatUntil != o.repeatUntil || (repeats && e.allDay != o.allDay))
    {
        if (repeats)
            c.set("RRULE", RuleText(e));
        else
            c.remove("RRULE");

        touched = true;
    }

    // Deleted occurrences (the changed ones aren't: they have an event here)
    std::set<int64_t> deleted;

    if (repeats)
        for (int64_t day : e.exceptions)
            if (!changedDays.contains(day))
                deleted.insert(day);

    if (deleted != (old ? old->deleted : std::set<int64_t>{}) || (moved && !deleted.empty()))
    {
        c.remove("EXDATE");

        for (int64_t day : deleted)
            c.lines.push_back({ "EXDATE", TimeParams(style),
                                TimeText(LocalTime(FromDayNumber(day), e.allDay ? 0 : MinuteOf(e.start)), style) });

        touched = true;
    }

    if (e.alert != o.alert)
    {
        const auto alarm { std::find_if(c.children.begin(), c.children.end(), IsAlarm) };

        if (!e.alert)
            std::erase_if(c.children, IsAlarm);
        else if (alarm != c.children.end())
        {
            alarm->set("TRIGGER", DurationText(*e.alert));
            alarm->remove("ACKNOWLEDGED"); // The old time's
        }
        else
            c.children.push_back({ "VALARM", {
                { "ACTION", "", "DISPLAY" },
                { "DESCRIPTION", "", "Reminder" },
                { "TRIGGER", "", DurationText(*e.alert) } }, {} });

        touched = true;
    }

    if (!touched)
        return;

    c.set("DTSTAMP", now);
    c.set("LAST-MODIFIED", now);

    if (old)
        c.set("SEQUENCE", std::to_string(atoi(c.value("SEQUENCE").c_str()) + 1));
}

std::string Update(const std::string &ics, const std::string &uid, const std::vector<Event> &events) noexcept
{
    Component top { ReadComponents(ics) };

    if (top.name.empty())
        top = { "VCALENDAR", { { "VERSION", "", "2.0" }, { "PRODID", "", "-//Cuarzo//Calendar//EN" }, { "CALSCALE", "", "GREGORIAN" } }, {} };

    const auto suffix { [](const std::string &id) -> std::string {
        const size_t hash { id.find('#') };
        return hash == std::string::npos ? "" : id.substr(hash + 1);
    } };

    const auto find { [&](const std::string &key) -> const Event * {
        for (const Event &e : events)
            if (suffix(e.id) == key)
                return &e;
        return nullptr;
    } };

    const std::string mainUid { MainUid(top) };

    // Gone ones (the ones that aren't events for Calendar stay)
    std::erase_if(top.children, [&](const Component &c){
        if (c.name != "VEVENT")
            return false;

        const auto read { ReadEvent(c) };
        return read && read->cancelled == bool(find(KeyOf(c, mainUid)));
    });

    // The UID and the zone of the ones there
    const std::string id { mainUid.empty() ? uid : mainUid };
    std::set<std::string> there;
    std::optional<Component> series;

    for (const Component &c : top.children)
    {
        if (c.name != "VEVENT")
            continue;

        there.insert(KeyOf(c, mainUid));

        if (KeyOf(c, mainUid).empty())
            series = c;
    }

    std::map<std::string, std::set<int64_t>> changedDays; // By UID

    for (const Event &e : events)
    {
        if (there.contains(suffix(e.id)))
            continue;

        std::string recurrenceId { suffix(e.id) }, eventUid { id };

        if (recurrenceId.starts_with('@'))
        {
            const size_t hash { recurrenceId.find('#') };
            eventUid = recurrenceId.substr(1, hash == std::string::npos ? hash : hash - 1);
            recurrenceId = hash == std::string::npos ? "" : recurrenceId.substr(hash + 1);
        }

        // An occurrence changed now: as the series, until it's written
        if (series && !recurrenceId.empty() && eventUid == id)
        {
            Component c { *series };

            for (const char *name : { "RRULE", "RDATE", "EXDATE", "EXRULE", "RECURRENCE-ID" })
                c.remove(name);

            const Line *start { series->line("DTSTART") };
            c.lines.push_back({ "RECURRENCE-ID", start ? start->params : "", recurrenceId });
            top.children.push_back(std::move(c));
            continue;
        }

        Component c { "VEVENT", { { "UID", "", eventUid }, { "CREATED", "", TimeText(Now(), { Style::UTC }) } }, {} };

        if (!recurrenceId.empty())
            c.lines.push_back({ "RECURRENCE-ID", "", recurrenceId });

        c.lines.push_back({ "X-NEW", "", "" });
        top.children.push_back(std::move(c));
    }

    for (const Component &c : top.children)
        if (const Line *l { c.name == "VEVENT" ? c.line("RECURRENCE-ID") : nullptr })
            if (const auto time { ReadTime(l->value, *l) })
                changedDays[c.value("UID")].insert(DayNumber(DayOf(*time)));

    // Aside: writing one may add a time zone to the top
    std::vector<Component> children { std::move(top.children) };
    top.children.clear();

    for (const Component &c : children)
        if (c.name == "VTIMEZONE")
            top.children.push_back(c);

    for (Component &c : children)
    {
        if (c.name == "VTIMEZONE")
            continue;

        if (c.name == "VEVENT")
        {
            const bool isNew { c.line("X-NEW") != nullptr };
            c.remove("X-NEW");
            const auto read { isNew ? std::nullopt : ReadEvent(c) };
            const Event *e { find(KeyOf(c, id)) };

            if (e && (isNew || (read && !read->cancelled)))
                WriteEvent(top, c, *e, read ? &*read : nullptr, changedDays[c.value("UID")]);
        }

        top.children.push_back(std::move(c));
    }

    std::string out;
    Write(top, out);
    return out;
}

std::string OccurrenceId(const std::string &ics, const std::string &href, Time start) noexcept
{
    const Component top { ReadComponents(ics) };

    for (const Component &c : top.children)
        if (c.name == "VEVENT" && !c.line("RECURRENCE-ID"))
            if (const auto read { ReadEvent(c) })
                return href + "#" + TimeText(start, read->style);

    return {};
}

std::string Copy(const std::string &ics, const std::string &eventId, const std::string &uid) noexcept
{
    Component top { ReadComponents(ics) };
    const std::string mainUid { MainUid(top) };
    const size_t hash { eventId.find('#') };
    const std::string key { hash == std::string::npos ? "" : eventId.substr(hash + 1) };

    if (top.name.empty())
        return {};

    std::erase_if(top.children, [&](const Component &c){ return c.name == "VEVENT" && KeyOf(c, mainUid) != key; });

    for (Component &c : top.children)
    {
        if (c.name != "VEVENT")
            continue;

        for (const char *name : { "RECURRENCE-ID", "SEQUENCE", "ORGANIZER", "ATTENDEE" })
            c.remove(name);

        c.set("UID", uid);
        c.set("CREATED", TimeText(Now(), { Style::UTC }));
    }

    std::string out;
    Write(top, out);
    return out;
}

std::string CopyAll(const std::string &ics) noexcept
{
    Component top { ReadComponents(ics) };
    std::map<std::string, std::string> uids;

    if (top.name.empty())
        return {};

    for (Component &c : top.children)
    {
        if (c.name != "VEVENT")
            continue;

        for (const char *name : { "SEQUENCE", "ORGANIZER", "ATTENDEE" })
            c.remove(name);

        std::string &uid { uids[c.value("UID")] };

        if (uid.empty())
            uid = Store::NewId();

        c.set("UID", uid);
    }

    std::string out;
    Write(top, out);
    return out;
}

}
