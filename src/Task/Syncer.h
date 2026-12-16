#ifndef CL_SYNCER_H
#define CL_SYNCER_H

#include <CZ/Services/SVAccountSync.h>
#include <CZ/Taskd/TDFileMonitor.h>
#include <CZ/Taskd/TDTask.h>
#include <functional>

/**
 * Keeps the calendars of the Internet accounts (CalDAV) up to date, both ways (see
 * Model/Remote.h): sends the changes made in Calendar, then reads what changed in the servers.
 *
 * It syncs every few minutes, when Calendar changes something or asks for it, and when the
 * accounts change. Only with accounts that have Calendars on, and only if the user lets Calendar
 * use them (Calendar asks: it never does).
 *
 * When to sync each account is decided by CZ::SVAccountSync: here is how.
 */
class Syncer final
{
public:
    /// @p onChanged: the calendars' files changed.
    Syncer(CZ::TDTask &task, std::function<void()> onChanged) noexcept;

    /// The app accounts are used as (SVAccounts::access()).
    static constexpr const char *AppId { "org.cuarzo.Calendar" };

private:
    void filesChanged() noexcept;

    std::function<void()> m_onChanged;
    CZ::SVAccountSync m_sync;
    CZ::TDFileMonitor m_monitor;
};

#endif // CL_SYNCER_H
