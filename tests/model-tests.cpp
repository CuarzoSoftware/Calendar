// Checks of the calendar's model: dates, parsing, recurrence, alerts, saving and loading
#include <Model/Store.h>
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

    if (failures == 0)
        printf("All model checks passed\n");

    return failures == 0 ? 0 : 1;
}
