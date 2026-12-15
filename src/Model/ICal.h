#ifndef CL_ICAL_H
#define CL_ICAL_H

#include <Model/Store.h>

/**
 * Events as iCalendar text (RFC 5545), what CalDAV servers keep: one resource per event, with its
 * changed occurrences (RECURRENCE-ID) beside it.
 *
 * Calendar knows less than the format has (attendees, several alarms, rules like "the last work
 * day of the month"...): Update() changes only the properties of what changed, and leaves the rest
 * of the text as it was.
 */
namespace CL::ICal
{

/**
 * The events of the resource @p href, of the calendar @p calendar: the event (its id is @p href)
 * and its changed occurrences (@p href, # and their RECURRENCE-ID), each an exception of it too.
 * Cancelled ones aren't returned. Repeating rules Event can't tell are approximated.
 */
std::vector<Event> Parse(const std::string &ics, const std::string &href, const std::string &calendar) noexcept;

/**
 * The text @p ics with its events being @p events (all the ones of the resource, with the ids
 * Parse() gives them): changed, added, or removed (the ones that aren't there).
 *
 * @param ics Empty: a new resource.
 * @param uid The UID of new events.
 */
std::string Update(const std::string &ics, const std::string &uid, const std::vector<Event> &events) noexcept;

/**
 * The id of the occurrence starting at @p start of the series of the resource @p href, with the
 * text @p ics: what an event must have to be that occurrence, changed.
 */
std::string OccurrenceId(const std::string &ics, const std::string &href, Time start) noexcept;

/**
 * A new resource with the event @p eventId of @p ics only, as another event (its UID: @p uid).
 * Without its people (ORGANIZER, ATTENDEE): servers would send them invitations for it.
 */
std::string Copy(const std::string &ics, const std::string &eventId, const std::string &uid) noexcept;

/// The whole resource @p ics (an event with its changed occurrences) as another: with new UIDs, and without its people (see Copy()).
std::string CopyAll(const std::string &ics) noexcept;

}

#endif // CL_ICAL_H
