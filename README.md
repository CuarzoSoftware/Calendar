# Calendar

A calendar for the [Cuarzo](https://github.com/CuarzoSoftware/Cuarzo) desktop, modeled after the
macOS Calendar (Big Sur and Monterey). Made with Kay and Marco. Its alerts are shown (in
[Gazette](https://github.com/CuarzoSoftware/Gazette)) even while it's closed, by a
[Taskd](https://github.com/CuarzoSoftware/Taskd) task.

## What it does

- **Views**: Day (with the day's events and a month beside it), Week, Month and Year, with today's
  date in red and the current time as a red line.
- **Events**: double-click a day or a time to make one, drag over the hours for a longer one; drag
  events to move them, their bottom edge to change their length. Double-click an event to edit its
  title, location, calendar, dates and times, all-day, repeat (every day, week, month or year,
  until a date), alert and notes.
- **Repeating events**: changing or deleting one occurrence asks whether only that one or all the
  future ones.
- **Calendars**: Home, Work, Family and School at first. Show or hide each one (its checkbox), add,
  rename (double-click), delete or recolor them (right-click).
- **Search** (Ctrl + F): events by title, location or notes.
- Everything can be undone (Ctrl + Z).

Its menus (File, Edit, View, Window, Help) are in the global menu bar (Heaven), with Calendar's
shortcuts (⌘ is Ctrl): Ctrl + 1 to 4 for the views, Ctrl + T for today, Ctrl + ← and → for the
previous and next day, week, month or year.

In Shelf's dock its icon shows today's date.

## Alerts

Calendars and events are saved to `$XDG_DATA_HOME/cz-calendar/calendar.conf` (`CZ_CALENDAR_FILE`
names another file). The task `cz-calendar-alerts.so`, installed in Taskd's tasks directory, runs in
`cz-taskd` for the whole session: it watches that file, waits for the next alert (a wall-clock
alarm, right after suspends and clock changes) and sends a notification with Snooze and Close
buttons. Clicking it opens the event in Calendar. Alerts missed while the session was off are
shown when it starts, if their events haven't ended yet.

## Building

Calendar is built with the Cuarzo tree (`subprojects/cz-calendar`, option `with_calendar`, which also
builds Taskd). The app can be left out (option `app`: the task alone).

```bash
$ cz-calendar
$ cz-calendar --show-event ID --date TIME   # What a notification's click runs
```

Only one instance runs: launching it again shows the window of the one running.

For tests, `CALENDAR_COMMANDS="view-month,today"` runs commands (by id, see
`CalendarWindow::addCommands()`) a second apart, and `meson test` checks the dates, the repeats
and the alerts' times (`tests/model-tests.cpp`).
