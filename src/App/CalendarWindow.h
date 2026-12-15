#ifndef CL_CALENDARWINDOW_H
#define CL_CALENDARWINDOW_H

#include <App/Views.h>
#include <CZ/Marco/Roles/MToplevel.h>
#include <CZ/Marco/Roles/MDialog.h>
#include <CZ/Marco/Roles/MMenu.h>
#include <CZ/Marco/Nodes/MSidebar.h>
#include <CZ/AK/Effects/AKEdgeShadow.h>
#include <CZ/AK/Nodes/AKContainer.h>
#include <CZ/AK/Nodes/AKSearchField.h>
#include <CZ/AK/Nodes/AKSegmentedControl.h>
#include <CZ/AK/Nodes/AKSolidColor.h>
#include <CZ/AK/Nodes/AKTextInput.h>
#include <CZ/AK/Nodes/AKToolbarButton.h>
#include <CZ/AK/Nodes/AKWindowButtonGroup.h>
#include <CZ/Core/CZTimer.h>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace CZ::HNClientAPI { class HNTopbar; class HNObject; class HNAction; class HNToggle; }

namespace CL
{

class InfoPopover;

/**
 * @brief Calendar's window, like macOS Monterey's Calendar.
 *
 * At the left, the sidebar (View > Show Calendar List): the calendars with their boxes and the
 * month. At the right, the toolbar (+, Day | Week | Month | Year, Search), the title with ‹ Today ›,
 * and the view chosen. Events are opened in the Info popover (InfoPopover).
 *
 * Its commands are in the menu bar (Heaven) with Calendar's shortcuts (⌘ as ⌃).
 */
class CalendarWindow final : public CZ::MToplevel
{
public:
    CalendarWindow() noexcept;
    ~CalendarWindow() noexcept;

    /* What's shown */

    ViewMode mode() const noexcept { return m_mode; }
    void setMode(ViewMode mode) noexcept;

    /// The date the views show (the month, week or day holding it).
    const Day &date() const noexcept { return m_date; }
    void setDate(const Day &day) noexcept;

    /// The previous or next month, week, day or year (@p direction: -1, 1).
    void step(int direction) noexcept;
    void goToToday() noexcept;

    /// Today (follows the clock: updated each minute).
    const Day &today() const noexcept { return m_today; }

    /// The first and last (exclusive) day the view shows (the band in the sidebar's month).
    std::pair<Day, Day> shownRange() const noexcept;

    /// Shows @p day in @p mode.
    void showDay(const Day &day, ViewMode mode) noexcept;

    /// Brought forward (another launch, a notification): shows @p event on @p date if given.
    void present(const std::string &event, Time date) noexcept;

    /* Selection */

    const Selection &selection() const noexcept { return m_selection; }
    void select(const Selection &selection) noexcept;

    /// The occurrence @p selection names, as the data is now (none: it's gone).
    std::optional<Occurrence> resolve(const Selection &selection) const noexcept;

    /* Events */

    /**
     * Opens @p occurrence in the Info popover, beside @p rect (in @p view's coordinates).
     * @p editTitle: its title selected for typing (a new event).
     */
    void openEvent(const Selection &occurrence, CZ::AKNode &view, const SkRect &rect, bool editTitle = false, bool grab = true) noexcept;
    void openEventNow(const Selection &occurrence, CZ::AKNode &view, const SkRect &rect, bool editTitle, bool grab) noexcept;
    void openWhereDrawn(const Selection &occurrence, bool editTitle, bool grab, int tries = 12) noexcept;

    /// Makes "New Event" from @p start to @p end in the selected calendar, and opens it beside @p rect.
    void createEvent(Time start, Time end, bool allDay, CZ::AKNode &view, const SkRect &rect) noexcept;

    /// Moves (or resizes) @p occurrence to [@p start, @p end) (asks which ones if it repeats).
    void moveOccurrence(const Selection &occurrence, Time start, Time end) noexcept;

    /// Deletes the selected event (asks which ones if it repeats).
    void deleteSelection() noexcept;

    /**
     * Applies @p change to @p occurrence's event: to all of them, or (a repeating one, if the user
     * says so) to that date only, which becomes an event of its own. @p name: what's undone.
     */
    void changeOccurrence(const Selection &occurrence, const std::string &name, std::function<void(Event &event)> change,
                          std::function<void(const Selection &changed)> then = {}) noexcept;

    /// The calendar new events go to.
    std::string defaultCalendar() const noexcept;

    /// Shows a dialog over the window (replacing the one shown).
    void dialog(std::unique_ptr<CZ::MDialog> dialog) noexcept;

    /// Runs @p fn from the event loop, soon (not from the event being handled).
    void later(std::function<void()> fn) noexcept;

    /// Runs a command by its id (menus, shortcuts; tests: CALENDAR_COMMANDS).
    void command(const std::string &id) noexcept;

protected:
    void keyboardKeyEvent(const CZ::CZKeyboardKeyEvent &e) override;
    void layoutEvent(const CZ::CZLayoutEvent &e) override;

private:
    struct Command
    {
        std::string title, shortcut;
        uint32_t key { 0 };
        bool ctrl {}, shift {}, alt {};
        std::function<void()> run;
        std::function<bool()> enabled;
        std::function<bool()> checked;
    };

    void buildToolbar() noexcept;
    void buildSidebar() noexcept;
    void addCommands() noexcept;
    void add(const std::string &id, const std::string &title, const std::string &shortcut, std::function<void()> run,
             std::function<bool()> enabled = {}, std::function<bool()> checked = {}) noexcept;
    void buildMenuBar() noexcept;
    void updateMenuBar() noexcept;
    void reloadViews() noexcept;
    void updateViews() noexcept;  // Which view is shown
    void setSidebarShown(bool shown) noexcept;
    void newCalendar() noexcept;
    void newCalendarIn(const std::vector<std::pair<std::string, std::string>> &accounts) noexcept;
    void problem(const std::string &title, const std::string &message) noexcept;
    void renameCalendar(const std::string &id) noexcept;
    void finishRename(bool keep) noexcept;
    void deleteCalendar(const std::string &id) noexcept;
    void moveCalendar(const std::string &id, const std::string &account, const std::string &before) noexcept;
    void showCalendarMenu(const std::string &id, const CZ::CZPointerButtonEvent &e) noexcept;
    void showCalendarMenuNow(const std::string &id, SkPoint pos, const CZ::CZInputEvent &press) noexcept;
    void newEventFromToolbar() noexcept;
    void ask(const std::string &title, const std::string &message, const std::vector<std::string> &buttons,
             std::function<void(size_t button)> then) noexcept;

    ViewMode m_mode { ViewMode::Month };
    Day m_date {}, m_today {};
    Selection m_selection;
    bool m_sidebarShown { true };

    /* Layout */

    CZ::MSidebar sidebar { this };
    CZ::AKToolbarButton sidebarButton { "calendar_month", &sidebar.header };
    CZ::AKToolbarButton inboxButton { "inbox", &sidebar.header };
    CalendarList calendars { *this, &sidebar.content };
    MiniMonth miniMonth { *this, &sidebar.content };
    CZ::AKTextInput renameField { "Name", &sidebar.content }; // Over a calendar's row, while renaming it
    std::string m_renaming;
    std::string m_selectCalendar; // Made in an Internet account: selected once it comes

    CZ::AKSolidColor main { 0xFFFFFFFF, this };
    CZ::AKContainer toolbar { YGFlexDirectionRow, false, &main };
    CZ::AKContainer windowButtonsBox { YGFlexDirectionRow, false, &toolbar }; // With the sidebar hidden
    CZ::AKWindowButtonGroup windowButtons { &windowButtonsBox };
    CZ::AKToolbarButton sidebarButton2 { "calendar_month", &toolbar };
    CZ::AKToolbarButton addButton { "add", &toolbar };
    CZ::AKContainer toolbarSpacer { YGFlexDirectionRow, false, &toolbar };
    CZ::AKSearchField searchField { "Search", &toolbar };
    CZ::AKSegmentedControl modes { { "Day", "Week", "Month", "Year" }, &toolbar }; // Centered (absolute)

    HeaderBar header { *this, &main };
    CZ::AKContainer viewArea { YGFlexDirectionRow, true, &main };
    CZ::AKEdgeShadow sidebarShadow { CZ::CZEdgeLeft, &main }; // Over the sidebar's trailing edge (like Retina's)
    CZ::AKContainer views { YGFlexDirectionRow, true, &viewArea };
    MonthView monthView { *this, &views };
    WeekView weekView { *this, 7, &views };
    CZ::AKContainer dayBox { YGFlexDirectionRow, false, &views };
    WeekView dayView { *this, 1, &dayBox };
    DayInspector inspector { *this, &dayBox };
    YearView yearView { *this, &views };
    CZ::AKSolidColor searchLine { 0xFFE0E0E0, &viewArea };
    SearchResults searchResults { *this, &viewArea };

    /* Commands and menus */

    std::map<std::string, Command> m_commands;
    std::vector<std::string> m_commandOrder;
    std::shared_ptr<CZ::HNClientAPI::HNTopbar> m_topbar;
    std::vector<std::shared_ptr<CZ::HNClientAPI::HNObject>> m_menuObjects;
    std::vector<std::pair<std::string, std::shared_ptr<CZ::HNClientAPI::HNAction>>> m_menuActions;
    std::vector<std::pair<std::string, std::shared_ptr<CZ::HNClientAPI::HNToggle>>> m_menuToggles;

    /* Surfaces */

    std::unique_ptr<InfoPopover> m_popover;
    std::unique_ptr<CZ::MDialog> m_dialog;
    CZ::MMenu m_menu;

    CZ::CZTimer m_clock, m_laterTimer;
    std::vector<std::function<void()>> m_later;
};

}

#endif // CL_CALENDARWINDOW_H
