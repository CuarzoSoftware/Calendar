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

    /// Reads them (the defaults if there's no file yet).
    void Load() noexcept;

    /**
     * @brief Changes them: @p change runs on the data, then it's saved and the views follow
     *        (onChanged). Undoable as @p name ("Undo Move Event").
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
