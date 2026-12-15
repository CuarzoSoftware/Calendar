// Checks of the calendar's model: dates, parsing, recurrence, alerts, saving and loading
#include <Model/Store.h>
#include <Model/ICal.h>
#include <Model/Remote.h>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <unistd.h>

using namespace CL;

static int failures { 0 };

#define CHECK(cond) do { if (!(cond)) { printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

int main()
{
    // Fixed zone with DST (US rules), so results don't depend on the machine's
    setenv("TZ", "America/New_York", 1);
    tzset();

    /* Days */
    CHECK(DayNumber({ 1970, 1, 1 }) == 0);
    CHECK(FromDayNumber(DayNumber({ 2026, 12, 15 })) == (Day { 2026, 12, 15 }));
    CHECK(FromDayNumber(DayNumber({ 1969, 12, 31 })) == (Day { 1969, 12, 31 }));
    CHECK(WeekDay({ 2026, 12, 15 }) == 2); // Tuesday
    CHECK(WeekDay({ 1970, 1, 1 }) == 4);
    CHECK(WeekDay({ 1969, 12, 28 }) == 0);
    CHECK(DaysInMonth(2024, 2) == 29 && DaysInMonth(2026, 2) == 28 && DaysInMonth(2000, 2) == 29 && DaysInMonth(1900, 2) == 28);
    CHECK(AddMonths({ 2026, 1, 31 }, 1) == (Day { 2026, 2, 28 }));
    CHECK(AddMonths({ 2026, 1, 15 }, -1) == (Day { 2025, 12, 15 }));
    CHECK(WeekStart({ 2026, 12, 15 }) == (Day { 2026, 12, 13 }));
    CHECK(WeekStart({ 2026, 12, 15 }, 1) == (Day { 2026, 12, 14 }));

    /* Local times */
    const Time t { LocalTime({ 2026, 12, 15 }, 10 * 60 + 30) };
    CHECK(DayOf(t) == (Day { 2026, 12, 15 }) && MinuteOf(t) == 630);
    CHECK(DayOf(LocalTime({ 2026, 12, 15 }, 1440 + 60)) == (Day { 2026, 12, 16 }));
    CHECK(DayOf(LocalTime({ 2026, 12, 15 }, -60)) == (Day { 2026, 12, 14 }));
    CHECK(MinuteOf(LocalTime({ 2026, 12, 15 }, -60)) == 23 * 60);

    /* Formatting and parsing */
    CHECK(FormatTime(0) == "12:00 AM" && FormatTime(12 * 60) == "12:00 PM" && FormatTime(21 * 60 + 41) == "9:41 PM");
    CHECK(FormatShortTime(10 * 60) == "10 AM" && FormatShortTime(10 * 60 + 30) == "10:30 AM");
    CHECK(FormatHour(12) == "Noon" && FormatHour(0) == "12 AM" && FormatHour(13) == "1 PM");
    CHECK(FormatDate({ 2026, 12, 15 }) == "Dec 15, 2026");
    CHECK(FormatNumericDate({ 2026, 1, 5 }) == "05-01-2026");
    CHECK(ParseDate("15-12-2026") == (Day { 2026, 12, 15 }));
    CHECK(ParseDate("15/12/2026") == (Day { 2026, 12, 15 }));
    CHECK(ParseDate("5.1.26") == (Day { 2026, 1, 5 }));
    CHECK(ParseDate("2026-12-15") == (Day { 2026, 12, 15 }));
    CHECK(!ParseDate("30-02-2026") && !ParseDate("12/15/2026") && !ParseDate("hello"));
    CHECK(ParseTime("9:41 AM") == 9 * 60 + 41 && ParseTime("9:41pm") == 21 * 60 + 41 && ParseTime("21:41") == 21 * 60 + 41);
    CHECK(ParseTime("12 AM") == 0 && ParseTime("12pm") == 12 * 60 && ParseTime("noon") == 12 * 60 && ParseTime("930") == 9 * 60 + 30);
    CHECK(!ParseTime("25:00") && !ParseTime("13 PM") && !ParseTime("x"));

    /* Recurrence */
    Event weekly;
    weekly.id = "w";
    weekly.start = LocalTime({ 2026, 3, 2 }, 9 * 60); // Monday, before the DST change (Mar 8)
    weekly.end = weekly.start + 3600;
    weekly.repeat = Repeat::Weekly;

    std::vector<Time> starts;
    ForEachStart(weekly, weekly.start, [&](Time s, Time){ starts.push_back(s); return starts.size() < 3; });
    CHECK(starts.size() == 3);
    CHECK(DayOf(starts[1]) == (Day { 2026, 3, 9 }) && MinuteOf(starts[1]) == 9 * 60); // Still 9 AM after DST
    CHECK(DayOf(starts[2]) == (Day { 2026, 3, 16 }));

    // Jumps far ahead without stepping from the start
    starts.clear();
    ForEachStart(weekly, LocalTime({ 2030, 1, 1 }), [&](Time s, Time){ starts.push_back(s); return false; });
    CHECK(starts.size() == 1 && DayOf(starts[0]) == (Day { 2030, 1, 7 }));

    // Exceptions and an end
    weekly.exceptions = { DayNumber({ 2026, 3, 9 }) };
    weekly.repeatUntil = DayNumber({ 2026, 3, 23 });
    starts.clear();
    ForEachStart(weekly, 0, [&](Time s, Time){ starts.push_back(s); return true; });
    CHECK(starts.size() == 3); // Mar 2, 16, 23

    Event monthly;
    monthly.start = LocalTime({ 2026, 1, 31 }, 8 * 60);
    monthly.end = monthly.start + 1800;
    monthly.repeat = Repeat::Monthly;
    starts.clear();
    ForEachStart(monthly, 0, [&](Time s, Time){ starts.push_back(s); return starts.size() < 3; });
    CHECK(starts.size() == 3 && DayOf(starts[1]) == (Day { 2026, 3, 31 }) && DayOf(starts[2]) == (Day { 2026, 5, 31 })); // No Feb 31, Apr 31

    Event yearly;
    yearly.start = LocalTime({ 2024, 2, 29 });
    yearly.end = LocalTime({ 2024, 3, 1 });
    yearly.allDay = true;
    yearly.repeat = Repeat::Yearly;
    starts.clear();
    ForEachStart(yearly, LocalTime({ 2024, 3, 1 }), [&](Time s, Time){ starts.push_back(s); return false; });
    CHECK(starts.size() == 1 && DayOf(starts[0]) == (Day { 2028, 2, 29 }));

    // All-day across the DST change: whole days
    Event allDay;
    allDay.start = LocalTime({ 2026, 3, 7 });
    allDay.end = LocalTime({ 2026, 3, 9 });
    allDay.allDay = true;
    CHECK(allDay.days() == 2);
    allDay.repeat = Repeat::Weekly;
    ForEachStart(allDay, allDay.start + 1, [&](Time s, Time e){
        CHECK(DayOf(s) == (Day { 2026, 3, 14 }) && DayOf(e) == (Day { 2026, 3, 16 }) && MinuteOf(e) == 0);
        return false;
    });

    /* Occurrences in a range (overlapping ones too) */
    Store store { Store::Defaults() };
    Event a;
    a.id = "a";
    a.calendar = "home";
    a.start = LocalTime({ 2026, 12, 14 }, 23 * 60);
    a.end = LocalTime({ 2026, 12, 15 }, 1 * 60);
    store.events.push_back(a);
    Event b { a };
    b.id = "b";
    b.calendar = "work";
    b.start = LocalTime({ 2026, 12, 15 });
    b.end = LocalTime({ 2026, 12, 16 });
    b.allDay = true;
    store.events.push_back(b);

    auto day { store.occurrences(LocalTime({ 2026, 12, 15 }), LocalTime({ 2026, 12, 16 })) };
    CHECK(day.size() == 2 && day[0].event->id == "b"); // All-day first
    store.calendar("work")->visible = false;
    CHECK(store.occurrences(LocalTime({ 2026, 12, 15 }), LocalTime({ 2026, 12, 16 })).size() == 1);
    CHECK(store.occurrences(LocalTime({ 2026, 12, 15 }), LocalTime({ 2026, 12, 16 }), false).size() == 2);
    CHECK(store.occurrences(LocalTime({ 2026, 12, 16 }), LocalTime({ 2026, 12, 17 })).empty());

    /* Alerts */
    Event alerted { a };
    alerted.alert = -15;
    auto next { NextAlert(alerted, 0) };
    CHECK(next && next->fire == a.start - 15 * 60);
    CHECK(!NextAlert(alerted, a.start - 15 * 60)); // Not repeating: none after it

    alerted.repeat = Repeat::Daily;
    next = NextAlert(alerted, a.start - 15 * 60);
    CHECK(next && next->fire == LocalTime({ 2026, 12, 15 }, 23 * 60 - 15) && next->occurrence.start == LocalTime({ 2026, 12, 15 }, 23 * 60));

    Event allDayAlert { b };
    allDayAlert.alert = 9 * 60 - 1440; // 1 day before (9 AM)
    next = NextAlert(allDayAlert, 0);
    CHECK(next && next->fire == LocalTime({ 2026, 12, 14 }, 9 * 60));

    CHECK(AlertName(-15, false) == "15 minutes before" && AlertName(std::nullopt, false) == "None");
    CHECK(AlertName(9 * 60, true) == "On day of event (9 AM)" && AlertName(-180, false) == "3 hours before");

    /* Saving and loading */
    const std::filesystem::path file { std::filesystem::temp_directory_path() / ("cz-calendar-test-" + std::to_string(getpid()) + ".conf") };
    store.events[0].title = "Line 1\nLine 2 \\ back";
    store.events[0].notes = "Notes";
    store.events[0].alert = -30;
    store.events[0].repeat = Repeat::Weekly;
    store.events[0].exceptions = { 5, 7 };
    store.events[0].repeatUntil = 99999;
    CHECK(store.save(file));

    Store loaded;
    CHECK(loaded.load(file));
    CHECK(loaded.calendars.size() == 4 && loaded.events.size() == 2);
    CHECK(loaded.calendars[1].visible == false && loaded.calendars[0].color == 0xFF4FACF2);
    const Event &e { loaded.events[0] };
    CHECK(e.title == "Line 1\nLine 2 \\ back" && e.notes == "Notes" && e.alert == -30 && e.repeat == Repeat::Weekly);
    CHECK(e.exceptions.size() == 2 && e.exceptions[1] == 7 && e.repeatUntil == 99999 && e.start == a.start && e.end == a.end);
    CHECK(loaded.events[1].allDay && !loaded.events[1].alert);
    std::filesystem::remove(file);

    CHECK(!loaded.load("/nonexistent/calendar.conf") && loaded.events.size() == 2); // Unchanged

    /* More recurrence */
    {
        Event e;
        e.id = "x";
        e.start = LocalTime({ 2026, 12, 1 }, 600); // Tuesday
        e.end = e.start + 3600;
        const auto days { [&e](int n){
            std::string out;
            ForEachStart(e, 0, [&](Time start, Time){ out += std::to_string(DayOf(start).m) + "/" + std::to_string(DayOf(start).d) + " "; return --n > 0; });
            return out;
        } };
        e.repeat = Repeat::Weekly;
        e.repeatDays = (1 << 2) | (1 << 4); // Tue, Thu
        CHECK(days(4) == "12/1 12/3 12/8 12/10 ");
        e.repeatEvery = 2;
        CHECK(days(4) == "12/1 12/3 12/15 12/17 ");
        e.start = LocalTime({ 2026, 12, 2 }, 600);
        RepeatFromStart(e, LocalTime({ 2026, 12, 1 }, 600));
        CHECK(e.repeatDays == ((1 << 3) | (1 << 4)));
        e.start = LocalTime({ 2026, 12, 8 }, 600);
        e.repeat = Repeat::Monthly;
        e.repeatEvery = 1;
        e.repeatDays = 0;
        e.repeatWeek = 2;
        CHECK(days(3) == "12/8 1/12 2/9 ");
        e.repeatWeek = -1;
        e.start = LocalTime({ 2026, 12, 29 }, 600);
        CHECK(days(3) == "12/29 1/26 2/23 ");
        e.repeat = Repeat::Daily;
        e.repeatWeek = 0;
        e.repeatEvery = 3;
        CHECK(days(3) == "12/29 1/1 1/4 ");
    }

    /* iCalendar */
    const std::string href { "https://dav.example.com/cal/abc.ics" };
    const std::string ics {
        "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Other//EN\r\n"
        "BEGIN:VTIMEZONE\r\nTZID:America/Santiago\r\nBEGIN:STANDARD\r\nDTSTART:19700101T000000\r\nTZOFFSETFROM:-0300\r\nTZOFFSETTO:-0400\r\nEND:STANDARD\r\nEND:VTIMEZONE\r\n"
        "BEGIN:VEVENT\r\nUID:abc\r\nSUMMARY:Team\\, weekly\r\nDESCRIPTION:One line\\nan\r\n other\r\n"
        "DTSTART;TZID=America/Santiago:20261207T100000\r\nDTEND;TZID=America/Santiago:20261207T110000\r\n"
        "RRULE:FREQ=WEEKLY;BYDAY=MO,WE;COUNT=6\r\nEXDATE;TZID=America/Santiago:20261209T100000\r\n"
        "ATTENDEE;CN=\"Doe: J\":mailto:j@example.com\r\nX-KEEP;A=1:yes\r\nSEQUENCE:3\r\n"
        "BEGIN:VALARM\r\nACTION:DISPLAY\r\nTRIGGER:-PT15M\r\nEND:VALARM\r\nEND:VEVENT\r\n"
        "BEGIN:VEVENT\r\nUID:abc\r\nRECURRENCE-ID;TZID=America/Santiago:20261214T100000\r\nSUMMARY:Moved\r\n"
        "DTSTART;TZID=America/Santiago:20261214T150000\r\nDURATION:PT30M\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n" };
    auto parsed { ICal::Parse(ics, href, "c") };
    CHECK(parsed.size() == 2);

    if (parsed.size() == 2)
    {
        const Event &m { parsed[0] };
        CHECK(m.id == href && m.title == "Team, weekly" && m.notes == "One line\nanother" && m.alert == -15);
        CHECK(m.start == 1796648400 && m.end - m.start == 3600); // 13:00 UTC, 8 AM in New York
        CHECK(m.repeat == Repeat::Weekly && m.repeatDays == ((1 << 1) | (1 << 3)) && FromDayNumber(m.repeatUntil) == (Day { 2026, 12, 23 }));
        CHECK(m.exceptions.size() == 2);
        CHECK(parsed[1].id == href + "#20261214T100000" && parsed[1].end - parsed[1].start == 1800 && parsed[1].repeat == Repeat::None);

        // Nothing changed: the same text
        CHECK(ICal::Update(ics, "abc", parsed) == ics.substr(0, ics.find("DESCRIPTION")) + "DESCRIPTION:One line\\nanother\r\n" + ics.substr(ics.find("DTSTART;TZID=America/Santiago:20261207")));

        // A new title and alert: the rest stays
        auto edited { parsed };
        edited[0].title = "Weekly; team";
        edited[0].alert = -60;
        std::string out { ICal::Update(ics, "abc", edited) };
        CHECK(out.find("SUMMARY:Weekly\\; team\r\n") != std::string::npos && out.find("TRIGGER:-PT1H\r\n") != std::string::npos);
        CHECK(out.find("ATTENDEE;CN=\"Doe: J\":mailto:j@example.com\r\nX-KEEP;A=1:yes\r\nSEQUENCE:4") != std::string::npos);
        CHECK(out.find("COUNT=6") != std::string::npos && out.find("SUMMARY:Moved") != std::string::npos);
        CHECK(ICal::Parse(out, href, "c") == edited);

        // One more deleted, one hour later: in its zone
        edited = parsed;
        edited[0].exceptions.push_back(DayNumber({ 2026, 12, 16 }));
        edited[0].start += 3600;
        edited[0].end += 3600;
        out = ICal::Update(ics, "abc", edited);
        CHECK(out.find("DTSTART;TZID=America/Santiago:20261207T110000\r\n") != std::string::npos);
        CHECK(out.find("EXDATE;TZID=America/Santiago:20261216T110000\r\n") != std::string::npos);
        CHECK(out.find("EXDATE;TZID=America/Santiago:20261214") == std::string::npos);

        // The changed occurrence deleted: its day is a deleted one
        edited = parsed;
        edited.pop_back();
        out = ICal::Update(ics, "abc", edited);
        CHECK(out.find("SUMMARY:Moved") == std::string::npos && out.find("EXDATE;TZID=America/Santiago:20261214T100000") != std::string::npos);
        // And back (undo)
        CHECK(ICal::Parse(ICal::Update(out, "abc", parsed), href, "c").size() == 2);
    }

    // New ones: timed, all-day, repeating
    {
        Event e;
        e.id = href;
        e.calendar = "c";
        e.title = "Ñandú " + std::string(100, 'x') + "é";
        e.start = LocalTime({ 2026, 12, 15 }, 600);
        e.end = e.start + 1800;
        e.alert = 0;
        std::string out { ICal::Update("", "abc", { e }) };
        CHECK(out.find("UID:abc\r\n") != std::string::npos && out.find("DTSTART:20261215T150000Z\r\n") != std::string::npos);
        CHECK(ICal::Parse(out, href, "c") == std::vector<Event> { e });
        size_t longest { 0 };
        for (size_t i = 0, n; (n = out.find("\r\n", i)) != std::string::npos; i = n + 2)
            longest = std::max(longest, n - i);
        CHECK(longest <= 75);

        e.allDay = true;
        e.start = LocalTime({ 2026, 12, 15 });
        e.end = LocalTime({ 2026, 12, 18 });
        e.alert = 9 * 60 - 1440;
        out = ICal::Update("", "abc", { e });
        CHECK(out.find("DTSTART;VALUE=DATE:20261215\r\n") != std::string::npos && out.find("DTEND;VALUE=DATE:20261218\r\n") != std::string::npos);
        CHECK(out.find("TRIGGER:-PT15H\r\n") != std::string::npos);
        CHECK(ICal::Parse(out, href, "c") == std::vector<Event> { e });

        e.allDay = false;
        e.end = e.start + 3600;
        e.repeat = Repeat::Monthly;
        e.repeatWeek = 3;
        e.repeatUntil = DayNumber({ 2027, 6, 30 });
        e.exceptions = { DayNumber({ 2027, 1, 19 }) };
        out = ICal::Update("", "abc", { e });
        CHECK(out.find("BEGIN:VTIMEZONE") != std::string::npos && out.find("RRULE:FREQ=MONTHLY;BYDAY=3TU;UNTIL=20270701T035959Z") != std::string::npos);
        CHECK(ICal::Parse(out, href, "c") == std::vector<Event> { e });
    }

    // An occurrence changed here stays in its series, with what the series has
    {
        auto events { ICal::Parse(ics, href, "c") };
        Event one { events[0] };
        one.start = LocalTime({ 2026, 12, 16 }, 9 * 60); // At 8 AM in New York, now at 9
        CHECK(ICal::OccurrenceId(ics, href, one.start - 3600) == href + "#20261216T100000");
        one.id = href + "#20261216T100000";
        one.end = one.start + 3600;
        one.repeat = Repeat::None;
        one.repeatDays = 0;
        one.repeatUntil = 0;
        one.exceptions.clear();
        one.occurrenceOf = DayNumber({ 2026, 12, 16 });
        events[0].exceptions.push_back(one.occurrenceOf);
        events.push_back(one);
        const std::string out { ICal::Update(ics, "abc", events) };
        const std::string last { out.substr(out.rfind("BEGIN:VEVENT")) };
        CHECK(last.find("RECURRENCE-ID;TZID=America/Santiago:20261216T100000\r\n") != std::string::npos);
        CHECK(last.find("DTSTART;TZID=America/Santiago:20261216T110000\r\n") != std::string::npos);
        CHECK(last.find("ATTENDEE") != std::string::npos && last.find("RRULE") == std::string::npos && last.find("TRIGGER:-PT15M") != std::string::npos);
        CHECK(out.find("EXDATE;TZID=America/Santiago:20261216") == std::string::npos);
        CHECK(ICal::Parse(out, href, "c").size() == 3);

        const std::string copy { ICal::Copy(ics, href, "new") };
        CHECK(copy.find("UID:new\r\n") != std::string::npos && copy.find("X-KEEP;A=1:yes") != std::string::npos);
        CHECK(copy.find("ATTENDEE") == std::string::npos && copy.find("RECURRENCE-ID") == std::string::npos);

        // Moved from Monday to Tuesday: only the Mondays deleted move
        Event e;
        e.repeat = Repeat::Weekly;
        e.repeatDays = (1 << 1) | (1 << 3);
        const int64_t monday { DayNumber({ 2026, 12, 14 }) };
        CHECK(MoveExceptions(e, { monday + 2, monday + 7 }, monday, monday + 1) == (std::vector<int64_t> { monday + 2, monday + 8 }));
    }

    // Two events in one resource (not allowed, but there are)
    {
        const std::string two { "BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nUID:a\r\nSUMMARY:A\r\nDTSTART;VALUE=DATE:20261225\r\nRRULE:FREQ=YEARLY\r\nEND:VEVENT\r\n"
                                "BEGIN:VEVENT\r\nUID:b\r\nSUMMARY:B\r\nDTSTART;VALUE=DATE:20261218\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n" };
        auto events { ICal::Parse(two, href, "c") };
        CHECK(events.size() == 2 && events[0].id == href && events[1].id == href + "#@b" && events[0].exceptions.empty());
        CHECK(ICal::Update(two, "x", events) == two);
        events[1].title = "C";
        CHECK(ICal::Parse(ICal::Update(two, "x", events), href, "c") == events);
        const std::string one { ICal::Update(two, "x", { events[1] }) };
        CHECK(one.find("UID:a") == std::string::npos && one.find("SUMMARY:C") != std::string::npos);
    }

    CHECK(ICal::Parse("garbage", href, "c").empty() && ICal::Parse("BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\n", href, "c").empty());

    /* Remote calendars: the cache, changes and the outbox */
    {
        const std::filesystem::path dir { std::filesystem::temp_directory_path() / ("cz-calendar-remote-" + std::to_string(getpid())) };
        setenv("CZ_CALENDAR_FILE", (dir / "calendar.conf").c_str(), 1);

        RemoteCache cache;
        cache.calendars.push_back({ { "acc|1", "Work", 0xFFFF0000, true, "acc", "https://dav.example.com/cal/", 0xFFFF0000, false }, "tag" });
        RemoteCache::Item item;
        item.calendar = "acc|1";
        item.etag = "\"1\"";
        item.ics = ics;
        cache.resources[href] = item;
        CHECK(cache.save("acc"));

        Store store { Store::Defaults() };
        store.shown["acc|1"] = { false, 0xFF00FF00 };
        LoadRemote(store);
        CHECK(store.calendars.size() == 5 && !store.calendars.back().visible && store.calendars.back().color == 0xFF00FF00 && store.events.size() == 2);
        CHECK(store.resources[href].ics == ics);

        std::map<std::string, std::string> removed;
        Store after { store };
        CHECK(RemoteChanges(store, after, removed).empty());

        after.event(href)->title = "Changed";
        Event added;
        added.calendar = "acc|1";
        added.id = after.newEventId(added.calendar);
        added.start = LocalTime({ 2026, 12, 15 }, 600);
        added.end = added.start + 60;
        after.events.push_back(added);
        auto changes { RemoteChanges(store, after, removed) };
        CHECK(changes["acc"].size() == 2);
        for (auto &c : changes["acc"])
            CHECK(QueueChange("acc", c));

        Store again;
        LoadRemote(again);
        CHECK(again.events.size() == 3 && again.event(href)->title == "Changed" && again.event(added.id));

        // Deleting the series deletes its changed occurrences; undoing brings back all of it
        Store gone { after };
        std::erase_if(gone.events, [&](const Event &e){ return e.id == href; });
        changes = RemoteChanges(after, gone, removed);
        CHECK(changes["acc"].size() == 1 && changes["acc"][0].remove && gone.events.size() == 1);
        QueueChange("acc", changes["acc"][0]);
        CHECK(ReadOutbox("acc").size() == 2);
        Store back { gone };
        back.events = after.events;
        changes = RemoteChanges(gone, back, removed);
        CHECK(changes["acc"].size() == 1 && changes["acc"][0].ics.find("X-KEEP") != std::string::npos);
        QueueChange("acc", changes["acc"][0]);
        CHECK(ReadOutbox("acc").size() == 2 && ReadOutbox("acc")[1].etag == "\"1\"");

        // A calendar renamed, then recolored: one change, shown until it's sent
        Store renamed { back };
        renamed.calendar("acc|1")->name = "Job";
        changes = RemoteChanges(back, renamed, removed);
        CHECK(changes["acc"].size() == 1 && changes["acc"][0].name == "Job" && !changes["acc"][0].color);
        QueueChange("acc", changes["acc"][0]);
        Store recolored { renamed };
        recolored.calendar("acc|1")->color = 0xFF0000FF;
        changes = RemoteChanges(renamed, recolored, removed);
        CHECK(changes["acc"].size() == 1 && recolored.calendar("acc|1")->serverColor == 0xFF0000FF);
        QueueChange("acc", changes["acc"][0]);
        CHECK(ReadOutbox("acc").size() == 3 && ReadOutbox("acc")[2].name == "Job" && ReadOutbox("acc")[2].color == 0xFF0000FF);
        Store shown;
        LoadRemote(shown);
        CHECK(shown.calendars.size() == 1 && shown.calendars[0].name == "Job" && shown.calendars[0].color == 0xFF0000FF && shown.events.size() == 3);

        // Only what's on this computer is in its file
        CHECK(back.save(Store::DefaultPath()));
        Store file;
        CHECK(file.load(Store::DefaultPath()) && file.calendars.size() == 4 && file.events.empty() && file.shown["acc|1"].color == 0xFF00FF00);

        // The order the user gives them, also once reloaded
        {
            RemoteCache ordered;
            for (const char *id : { "acc|1", "acc|2", "acc|3" })
            {
                ordered.calendars.emplace_back();
                ordered.calendars.back().calendar.id = id;
                ordered.calendars.back().calendar.account = "acc";
            }
            CHECK(ordered.save("acc"));
            const auto ids { [](const Store &s){ std::string out; for (const Calendar &c : s.calendars) out += c.id + " "; return out; } };
            Store s;
            s.calendars = { { "a", "A" }, { "b", "B" }, { "c", "C" } };
            LoadRemote(s);
            CHECK(ids(s) == "a b c acc|1 acc|2 acc|3 " && s.order.empty());
            s.placeCalendar("c", "a");
            CHECK(ids(s) == "c a b acc|1 acc|2 acc|3 " && s.order.empty());
            s.placeCalendar("c", "");
            CHECK(ids(s) == "a b c acc|1 acc|2 acc|3 ");
            s.placeCalendar("acc|3", "acc|1");
            CHECK(ids(s) == "a b c acc|3 acc|1 acc|2 ");
            s.placeCalendar("acc|3", "acc|2");
            CHECK(ids(s) == "a b c acc|1 acc|3 acc|2 ");
            CHECK(s.save(Store::DefaultPath()));
            Store r;
            CHECK(r.load(Store::DefaultPath()) && r.order.size() == 3);
            LoadRemote(r);
            CHECK(ids(r) == "a b c acc|1 acc|3 acc|2 ");
        }

        // What's being synced
        setenv("XDG_RUNTIME_DIR", dir.c_str(), 1);
        CHECK(Syncing().empty());
        SetSyncing("acc", { "acc|1", "acc|2" });
        CHECK(Syncing() == (std::set<std::string> { "acc|1", "acc|2" }));
        SetSyncing("acc", {});
        CHECK(Syncing().empty());
        WriteFile(SyncingDir() / "acc.syncing", "pid=999999999\ncalendar=acc|1\n"); // The task crashed
        CHECK(Syncing().empty());

        // A whole resource, as another
        {
            const std::string text { "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nBEGIN:VEVENT\r\nUID:u\r\nDTSTART:20261201T100000Z\r\nDTEND:20261201T110000Z\r\nRRULE:FREQ=DAILY\r\n"
                "SUMMARY:S\r\nX-KEPT:1\r\nATTENDEE:mailto:b@c.d\r\nEND:VEVENT\r\nBEGIN:VEVENT\r\nUID:u\r\nRECURRENCE-ID:20261202T100000Z\r\n"
                "DTSTART:20261202T120000Z\r\nDTEND:20261202T130000Z\r\nSUMMARY:Later\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n" };
            const std::string copy { ICal::CopyAll(text) };
            CHECK(copy.find("ATTENDEE") == std::string::npos && copy.find("UID:u\r") == std::string::npos);
            CHECK(copy.find("X-KEPT:1") != std::string::npos && copy.find("RECURRENCE-ID:20261202T100000Z") != std::string::npos);
            CHECK(ICal::Parse(copy, "h", "c").size() == 2 && ICal::CopyAll("").empty());
        }

        RemoteCache::Remove("acc");
        CHECK(RemoteCache::Accounts().empty());
        std::filesystem::remove_all(dir);
    }

    if (failures == 0)
        printf("All model checks passed\n");

    return failures == 0 ? 0 : 1;
}
