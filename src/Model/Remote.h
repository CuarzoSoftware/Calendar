#ifndef CL_REMOTE_H
#define CL_REMOTE_H

#include <Model/Store.h>
#include <set>

/**
 * The calendars of Internet accounts (CalDAV), kept on this computer so they're there offline.
 *
 * In `accounts/` beside the calendar's file, each account (SVAccount::id) has:
 *
 * - `<id>.conf`: its calendars and events as the server last had them. Only the task writes it
 *   (Task/Syncer.h, in cz-taskd, so it's up to date even while Calendar isn't running).
 * - `<id>.outbox`: the changes made in Calendar not in the server yet. The app adds them, the
 *   task sends them and takes them out.
 *
 * What Calendar shows is the first with the second applied over it (LoadRemote()). An event
 * changed in both places: the server's wins (the change made here is dropped).
 */
namespace CL
{

/// Where they're kept.
std::filesystem::path AccountsDir() noexcept;

/// An account's calendars and events, as its server has them.
struct RemoteCache
{
    struct Entry
    {
        Calendar calendar;
        std::string ctag;                   ///< Changes whenever something in it does
    };

    struct Item : Resource
    {
        std::vector<std::string> replaced;  ///< ETags it had before changes sent from here ("": none, it was new)
    };

    std::vector<Entry> calendars;
    std::map<std::string, Item> resources;  ///< By URL

    bool load(const std::string &account) noexcept;
    bool save(const std::string &account) const noexcept;
    static void Remove(const std::string &account) noexcept;

    /// The accounts with one.
    static std::vector<std::string> Accounts() noexcept;

    const Entry *calendar(const std::string &id) const noexcept;
};

/// A change made here, to be sent.
struct RemoteChange
{
    std::string id;                         ///< Unique
    std::string href;
    std::string calendar;                   ///< Calendar::id
    std::string etag;                       ///< The version it changes, empty: it's new
    std::string ics;                        ///< What it becomes
    bool remove { false };                  ///< Deletes it

    /* Of the calendar itself instead (href is its URL), any of them */

    std::optional<std::string> name {};
    std::optional<uint32_t> color {};       ///< ARGB

    bool ofCalendar() const noexcept { return name || color; }
};

/// A change of a calendar that the server refused, to be told once (the app takes it). Empty: none.
void SetProblem(const std::string &account, const std::string &text) noexcept;
std::string TakeProblem(const std::string &account) noexcept;

/// The changes of @p account to be sent, oldest first.
std::vector<RemoteChange> ReadOutbox(const std::string &account) noexcept;

/// Changes them: @p edit runs on them while no one else (the app, the task) can.
bool EditOutbox(const std::string &account, const std::function<void(std::vector<RemoteChange> &changes)> &edit) noexcept;

/// Adds @p change to them (instead of an earlier one of the same event, if it's still there).
bool QueueChange(const std::string &account, RemoteChange change) noexcept;

/// Puts the remote calendars and their events in @p store (instead of the ones it has).
void LoadRemote(Store &store) noexcept;

/**
 * The changes made to the remote calendars (names and colors) and events of @p before, now
 * @p after, by account. Updates @p after's resources.
 *
 * @param removed The text of the resources deleted: kept here, and used if they come back (undo).
 */
std::map<std::string, std::vector<RemoteChange>> RemoteChanges(const Store &before, Store &after,
                                                               std::map<std::string, std::string> &removed) noexcept;

/**
 * The calendars being synced right now (Calendar::id), told by the task in a file per account of
 * SyncingDir() (in `$XDG_RUNTIME_DIR`: it doesn't outlive the session). None if the task is gone.
 */
std::filesystem::path SyncingDir() noexcept;
void SetSyncing(const std::string &account, const std::set<std::string> &calendars) noexcept;
std::set<std::string> Syncing() noexcept;

/// The file the app touches to ask the task to sync now.
std::filesystem::path SyncRequestPath() noexcept;

}

#endif // CL_REMOTE_H
