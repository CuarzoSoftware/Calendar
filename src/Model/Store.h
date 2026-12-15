#ifndef CL_STORE_H
#define CL_STORE_H

#include <Model/Date.h>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

/**
 * The calendars and their events, shared by the app (cz-calendar, which edits them) and its task
 * (cz-calendar-alerts, loaded by cz-taskd, which shows their alerts while the app isn't running).
 *
 * They're saved to one text file, `$XDG_DATA_HOME/cz-calendar/calendar.conf`, replaced as a whole
 * on each save (written aside, then renamed over it): the task watches it and reads it again.
 *
 * Calendars of Internet accounts (CalDAV) aren't in that file (only whether they're shown, and
 * their color if changed): see Model/Remote.h. Their events' ids are the URLs of their resources
 * in the server.
 */
namespace CL
{

/// How an event repeats.
enum class Repeat { None, Daily, Weekly, Monthly, Yearly };

const char *RepeatName(Repeat repeat) noexcept;        ///< "Every Week"
const char *RepeatSummary(Repeat repeat) noexcept;     ///< "Repeats Weekly"

struct Calendar
{
    std::string id;
    std::string name;
    uint32_t color { 0xFF4FACF2 };  ///< ARGB
    bool visible { true };           ///< Its events are shown (its box checked in the sidebar)

    /* Of an Internet account only */

    std::string account {};          ///< SVAccount::id, empty: on this computer
    std::string url {};              ///< Its collection in the server (ends in /)
    uint32_t serverColor { 0 };      ///< The color it has there (color: the one chosen here, or this)
    bool readOnly { false };         ///< Its events can't be changed

    bool remote() const noexcept { return !account.empty(); }
    bool operator==(const Calendar &) const noexcept = default;
};

struct Event
{
    std::string id;
    std::string calendar;           ///< Calendar::id
    std::string title;
    std::string location;
    std::string notes;

    /**
     * Its first occurrence. All-day events start at the local midnight of their first day and end
     * at the one after their last day.
     */
    Time start { 0 }, end { 0 };
    bool allDay { false };

    Repeat repeat { Repeat::None };
    int64_t repeatUntil { 0 };              ///< The last day it may repeat on (DayNumber()), 0: never ends
    std::vector<int64_t> exceptions;        ///< Days of occurrences deleted (DayNumber() of their start)

    /* More of how it repeats (events of other apps: Calendar's editor has no fields for these) */

    int repeatEvery { 1 };                  ///< Every this many days, weeks, months or years
    uint8_t repeatDays { 0 };               ///< Weekly: on these week days (bit 0: Sunday), 0: on its start's
    int repeatWeek { 0 };                   ///< Monthly, yearly: on the nth week day of the month (-1: the last), 0: on its start's date

    /// A changed occurrence of a repeating event (its series has an exception that day): the day it was on.
    int64_t occurrenceOf { 0 };

    /// Made from this event (its id): what Calendar doesn't know of it is kept (remote calendars). Not saved.
    std::string madeFrom;

    /**
     * Its alert, in minutes from its start (negative: before). All-day events count from the local
     * midnight of their day: 9 × 60 is "On day of event (9 AM)", -15 × 60 "1 day before (9 AM)".
     */
    std::optional<int> alert;

    int64_t days() const noexcept;          ///< All-day events: how many days
    bool operator==(const Event &) const noexcept = default;
};

/// An event on a date (repeating ones have one per time they repeat).
struct Occurrence
{
    const Event *event { nullptr };
    Time start { 0 }, end { 0 };
};

/// The choices of the alert menu (minutes, as Event::alert), for timed and all-day events.
struct AlertChoice { int minutes; const char *title; };
const std::vector<AlertChoice> &AlertChoices(bool allDay) noexcept;
std::string AlertName(const std::optional<int> &alert, bool allDay) noexcept;   ///< "15 minutes before"

/// The standard calendar colors (red, orange, yellow, green, blue, purple, brown).
struct ColorChoice { uint32_t color; const char *name; };
const std::vector<ColorChoice> &ColorChoices() noexcept;

/**
 * Calls @p fn with the start of each occurrence of @p event starting at @p from or later, in order,
 * until it returns false (or the event stops repeating).
 */
void ForEachStart(const Event &event, Time from, const std::function<bool(Time start, Time end)> &fn) noexcept;

/**
 * @p event, moved from a date that was @p oldStart, repeats on its new one: a weekly event on
 * Mondays and Wednesdays moved from a Monday to a Tuesday repeats on Tuesdays and Wednesdays.
 */
void RepeatFromStart(Event &event, Time oldStart) noexcept;

/**
 * The days @p days (occurrences of @p event deleted) once one of its occurrences moved from the
 * day @p from to @p to, and the ones repeating with it (see RepeatFromStart()).
 */
std::vector<int64_t> MoveExceptions(const Event &event, const std::vector<int64_t> &days, int64_t from, int64_t to) noexcept;

/// Which @p day is of its week day in its month (1: the first Tuesday), see Event::repeatWeek.
inline int WeekOfMonth(const Day &day) noexcept { return (day.d - 1) / 7 + 1; }

/// When the alert of the occurrence of @p event starting at @p start fires.
Time AlertTime(const Event &event, Time start) noexcept;

/// The next alert of @p event after @p after (exclusive): when it fires, and its occurrence.
struct PendingAlert { Time fire; Occurrence occurrence; };
std::optional<PendingAlert> NextAlert(const Event &event, Time after) noexcept;

/// An event resource of a remote calendar: an event and its changed occurrences, as the server has it.
struct Resource
{
    std::string calendar;           ///< Calendar::id
    std::string etag;               ///< Its version in the server, empty: not there yet
    std::string ics;                ///< Its iCalendar text
};

class Store
{
public:
    std::vector<Calendar> calendars;
    std::vector<Event> events;
    std::map<std::string, Resource> resources;  ///< Of the remote calendars, by URL (HrefOf() their events' ids)

    /// How a remote calendar is shown, by its id (kept while it isn't loaded, too).
    struct Shown { bool visible { true }; std::optional<uint32_t> color; };
    std::map<std::string, Shown> shown;

    /// The order the user gave to the remote calendars (ids), within each account. Others go after them.
    std::vector<std::string> order;

    /// Keeps the order the remote calendars have now (and of the ones not loaded).
    void keepOrder() noexcept;

    /**
     * Puts the calendar @p id before @p before, one of the same account (empty or not there: after
     * all of them).
     */
    void placeCalendar(const std::string &id, const std::string &before) noexcept;

    /// `$XDG_DATA_HOME/cz-calendar/calendar.conf` (`CZ_CALENDAR_FILE` instead, if set).
    static std::filesystem::path DefaultPath() noexcept;

    /// The calendars a new user starts with (Home, Work, Family, School), no events.
    static Store Defaults() noexcept;

    /// Reads @p path. False (nothing changed) if it can't be read.
    bool load(const std::filesystem::path &path) noexcept;

    /// Writes the calendars on this computer in @p path (replacing it once written).
    bool save(const std::filesystem::path &path) const noexcept;

    Calendar *calendar(const std::string &id) noexcept;
    const Calendar *calendar(const std::string &id) const noexcept;
    Event *event(const std::string &id) noexcept;
    const Event *event(const std::string &id) const noexcept;

    /// The color of @p event's calendar.
    uint32_t colorOf(const Event &event) const noexcept;

    /**
     * The occurrences overlapping [@p from, @p to), by start (all-day ones first on the same
     * start), of the visible calendars only if @p visibleOnly.
     */
    std::vector<Occurrence> occurrences(Time from, Time to, bool visibleOnly = true) const noexcept;

    /// A new unique id.
    static std::string NewId() noexcept;

    /// A new unique id for an event of @p calendar (Calendar::id): the URL it'll have, if it's a remote one.
    std::string newEventId(const std::string &calendar) const noexcept;

    /// The resource an event of a remote calendar is in: its id, without the occurrence it changes.
    static std::string HrefOf(const std::string &eventId) noexcept { return eventId.substr(0, eventId.find('#')); }

    /// @p event can be changed (it's not of a read-only calendar).
    bool editable(const Event &event) const noexcept;

    /**
     * The changed occurrences of the series @p seriesId from @p fromDay on (DayNumber()) become
     * events of their own, in @p calendar, or (if it's empty) are removed.
     */
    void detachOccurrences(const std::string &seriesId, int64_t fromDay, const std::string &calendar) noexcept;
};

/// Writes @p data in @p path: aside, then renamed over it (readers see the old file or the new one, whole).
bool WriteFile(const std::filesystem::path &path, const std::string &data) noexcept;

/// For values of one line ("\n" for line breaks), and back.
std::string Escape(const std::string &value) noexcept;
std::string Unescape(const std::string &value) noexcept;

}

#endif // CL_STORE_H
