#ifndef CL_STORE_H
#define CL_STORE_H

#include <Model/Date.h>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

/**
 * The calendars and their events, shared by the app (cz-calendar, which edits them) and its task
 * (cz-calendar-alerts, loaded by cz-taskd, which shows their alerts while the app isn't running).
 *
 * They're saved to one text file, `$XDG_DATA_HOME/cz-calendar/calendar.conf`, replaced as a whole
 * on each save (written aside, then renamed over it): the task watches it and reads it again.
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

    /**
     * Its alert, in minutes from its start (negative: before). All-day events count from the local
     * midnight of their day: 9 × 60 is "On day of event (9 AM)", -15 × 60 "1 day before (9 AM)".
     */
    std::optional<int> alert;

    int64_t days() const noexcept;          ///< All-day events: how many days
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

/// When the alert of the occurrence of @p event starting at @p start fires.
Time AlertTime(const Event &event, Time start) noexcept;

/// The next alert of @p event after @p after (exclusive): when it fires, and its occurrence.
struct PendingAlert { Time fire; Occurrence occurrence; };
std::optional<PendingAlert> NextAlert(const Event &event, Time after) noexcept;

class Store
{
public:
    std::vector<Calendar> calendars;
    std::vector<Event> events;

    /// `$XDG_DATA_HOME/cz-calendar/calendar.conf` (`CZ_CALENDAR_FILE` instead, if set).
    static std::filesystem::path DefaultPath() noexcept;

    /// The calendars a new user starts with (Home, Work, Family, School), no events.
    static Store Defaults() noexcept;

    /// Reads @p path. False (nothing changed) if it can't be read.
    bool load(const std::filesystem::path &path) noexcept;

    /// Writes @p path (replacing it once written).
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
};

}

#endif // CL_STORE_H
