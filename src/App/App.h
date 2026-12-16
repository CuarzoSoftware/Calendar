#ifndef CL_APP_H
#define CL_APP_H

#include <Model/Store.h>
#include <CZ/Core/CZSignal.h>
#include <functional>
#include <memory>
#include <string>

namespace CZ::HNClientAPI { class HNClient; }

namespace CL
{

class CalendarWindow;

/// The app: its calendars and events (saved on each change, with undo), and its window.
namespace App
{
    /// The calendars and events.
    Store &Data() noexcept;

    /// Reads them (the defaults if there's no file yet), and follows the Internet accounts' ones.
    void Load() noexcept;

    /// Frees the window and what follows the files, before the app (MApp) is.
    void Unload() noexcept;

    /// Asks the user to let Calendar use their Internet accounts, if it has any (once: see SVAccounts).
    void AskForAccounts() noexcept;

    /// The name of an Internet account (Calendar::account), as System Settings shows it.
    std::string AccountName(const std::string &account) noexcept;

    /// The Internet accounts calendars can be made in: their ids and names.
    std::vector<std::pair<std::string, std::string>> Accounts() noexcept;

    /**
     * Makes a calendar in the Internet account @p account, or deletes one with its events: in the
     * server right away (not undoable). @p done: why it failed, or nothing and the calendar's id.
     */
    void CreateRemoteCalendar(const std::string &account, const std::string &name, uint32_t color,
                              std::function<void(const std::string &error, const std::string &id)> done) noexcept;
    void DeleteRemoteCalendar(const std::string &id, std::function<void(const std::string &error, const std::string &id)> done) noexcept;

    /**
     * Moves a calendar with its events to the account @p account (empty: to this computer), before
     * its calendar @p before (empty: the last one). Not undoable. CalDAV has no such thing: it's
     * copied, and the original is only deleted once all of it is there. @p done as above (an
     * error: the original is still where it was).
     */
    void MoveCalendar(const std::string &id, const std::string &account, const std::string &before,
                      std::function<void(const std::string &error, const std::string &id)> done) noexcept;

    /// It's being moved or deleted: it can't be changed meanwhile.
    bool Busy(const std::string &calendar) noexcept;

    /// It's being synced (by the task), moved or deleted.
    bool Syncing(const std::string &calendar) noexcept;

    /// What Syncing() returns changed.
    CZ::CZSignal<> &OnSyncingChanged() noexcept;

    /// The server of an account (its name) refused a change: told to the user.
    CZ::CZSignal<const std::string &, const std::string &> &OnProblem() noexcept;

    /// Tells the problems there are since the last time.
    void CheckProblems() noexcept;

    /// Asks for the Internet accounts' calendars to be synced now (by the task, in cz-taskd).
    void Refresh() noexcept;

    /**
     * @brief Changes them: @p change runs on the data, then it's saved and the views follow
     *        (onChanged). Undoable as @p name ("Undo Move Event"). Changes of the Internet accounts'
     *        events are left to be sent to their servers (see Model/Remote.h).
     */
    void Edit(const std::string &name, const std::function<void(Store &store)> &change) noexcept;

    /// A change of what's shown only (e.g. a calendar's box): saved, not undoable.
    void EditQuietly(const std::function<void(Store &store)> &change) noexcept;

    bool CanUndo() noexcept;
    bool CanRedo() noexcept;
    std::string UndoName() noexcept;
    std::string RedoName() noexcept;
    void Undo() noexcept;
    void Redo() noexcept;

    /// The data changed (edited, undone): views show it again.
    CZ::CZSignal<> &OnChanged() noexcept;

    /// The window (made on first use).
    CalendarWindow &Window() noexcept;

    /// Shows the "About Calendar" window (the bar's "About" item).
    void About(const std::string &activationToken) noexcept;

    /// The menu bar's connection (Heaven), nullptr: no menu bar.
    std::shared_ptr<CZ::HNClientAPI::HNClient> Heaven() noexcept;

    /// Owns `org.cuarzo.Calendar` on the session bus, so launching it again shows this one (see main()).
    void InitBus() noexcept;

    /// Asks the instance already running to show @p event (empty: just come forward). False: none runs.
    bool ShowInRunning(const std::string &event, Time date) noexcept;

    /// Weeks start on (0: Sunday).
    int FirstWeekDay() noexcept;
}

}

#endif // CL_APP_H
