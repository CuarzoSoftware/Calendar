/*
 * cz-calendar-alerts: the alerts of Calendar's events, shown even while Calendar isn't running.
 *
 * A task of cz-taskd (installed in its tasks directory): it reads the events Calendar saves
 * (Store::DefaultPath()), sets a wall clock alarm (TDAlarm) to the next alert, and shows each one
 * as a desktop notification (Gazette) with Snooze and Close buttons; clicking it shows the event
 * in Calendar. When the file changes (Calendar saved), it's read again and the alarm moved.
 *
 * Alerts missed while the computer was off or asleep are shown once it's back, if their event
 * hasn't ended yet. What was last shown is kept in its state directory, so restarting cz-taskd
 * doesn't show them again.
 *
 * It also keeps the calendars of the Internet accounts up to date (Syncer), so their events and
 * alerts are there while Calendar isn't running.
 */

#include <Model/Remote.h>
#include <Task/Syncer.h>
#include <CZ/Taskd/TDTask.h>
#include <CZ/Taskd/TDAlarm.h>
#include <CZ/Taskd/TDFileMonitor.h>
#include <CZ/Services/SVNotificationsClient.h>
#include <CZ/Core/Utils/CZProcess.h>
#include <CZ/Core/CZTimer.h>
#include <chrono>
#include <fstream>
#include <map>

using namespace CZ;
using namespace CL;

static constexpr Time SnoozeSeconds { 5 * 60 };

class AlertsTask final : public CZObject
{
public:
    explicit AlertsTask(TDTask &task) noexcept : m_task(task)
    {
        m_alarm.setCallback([this](TDAlarm*){ fire(); });
        m_alarm.onClockChanged = [this](TDAlarm*){ fire(); }; // Set ahead: alerts passed meanwhile show now

        m_notifications->onActionInvoked.subscribe(this, [this](UInt32 id, const std::string &action){ actionInvoked(id, action); });
        m_notifications->onClosed.subscribe(this, [this](UInt32 id, SVNotification::CloseReason){ m_shown.erase(id); m_tokens.erase(id); });
        m_notifications->onActivationToken.subscribe(this, [this](UInt32 id, const std::string &token){ m_tokens[id] = token; });

        readState();
        reload();
    }

    ~AlertsTask() noexcept
    {
        writeState();
    }

private:
    struct Shown
    {
        std::string event;
        Time start;
    };

    /* Events */

    void reload() noexcept
    {
        Store store;

        if (!store.load(m_path))
            store = {}; // No file (yet): no events

        LoadRemote(store);

        m_store = std::move(store);
        m_task.log()(CZInfo, "{} events in {}", m_store.events.size(), m_path.string());
        fire();
    }

    /// Shows the alerts due since the last ones, then sets the alarm to the next one.
    void fire() noexcept
    {
        const Time now { Now() };

        // First run: nothing older than now is shown (only what's ahead)
        if (m_fired == 0)
            m_fired = now;

        if (now > m_fired)
        {
            for (const Event &event : m_store.events)
                for (Time after { m_fired }; ; )
                {
                    const auto alert { NextAlert(event, after) };

                    if (!alert || alert->fire > now)
                        break;

                    // Missed (e.g. asleep): only if the event isn't over
                    if (alert->occurrence.end > now || alert->occurrence.end == alert->occurrence.start)
                        notify(event, alert->occurrence.start, alert->occurrence.end);

                    after = alert->fire;
                }

            m_fired = now;
            writeState();
        }

        schedule();
    }

    void schedule() noexcept
    {
        std::optional<Time> next;

        for (const Event &event : m_store.events)
            if (const auto alert { NextAlert(event, m_fired) })
                if (!next || alert->fire < *next)
                    next = alert->fire;

        if (!next)
        {
            m_alarm.stop();
            m_task.log()(CZInfo, "No alerts ahead");
            return;
        }

        m_alarm.start(std::chrono::system_clock::time_point(std::chrono::seconds(*next)));
        m_task.log()(CZInfo, "Next alert: {} {}", FormatDate(DayOf(*next)), FormatTime(*next));
    }

    /* Notifications */

    static std::string When(const Event &event, Time start, Time end) noexcept
    {
        const int64_t days { DayNumber(DayOf(start)) - DayNumber(Today()) };
        const Day day { DayOf(start) };
        std::string date;

        if (days == 0)
            date = "Today";
        else if (days == 1)
            date = "Tomorrow";
        else if (days == -1)
            date = "Yesterday";
        else if (days > 1 && days < 7)
            date = WeekDayName(WeekDay(day));
        else
            date = std::string(MonthShort(day.m)) + " " + std::to_string(day.d);

        if (event.allDay)
            return "All day, " + date;

        std::string text { date + ", " + FormatTime(start) };

        if (end > start)
            text += " to " + (DayOf(end) == day ? FormatTime(end) : std::string(MonthShort(DayOf(end).m)) + " " + std::to_string(DayOf(end).d) + ", " + FormatTime(end));

        return text;
    }

    void notify(const Event &event, Time start, Time end) noexcept
    {
        SVNotification n;
        n.appName = "Calendar";
        n.appIcon = "xfcalendar";
        n.desktopEntry = "org.cuarzo.Calendar";
        n.summary = event.title.empty() ? "New Event" : event.title;
        n.body = When(event, start, end);

        if (!event.location.empty())
            n.body += "\n" + event.location;

        n.actions = { { "default", "Show" }, { "snooze", "Snooze" }, { "close", "Close" } };
        n.timeoutMs = 0; // Stays until closed (an alert, not a banner)

        m_task.log()(CZInfo, "Alert: {} ({})", n.summary, n.body);

        const std::string id { event.id };
        auto self { m_self }; // The task may be unloaded before the reply
        m_notifications->send(n, [self, id, start](UInt32 notificationId){
            if (notificationId == 0)
            {
                if (auto task { self.lock() })
                    task->m_task.log()(CZWarning, "No notifications daemon: an alert wasn't shown");
                return;
            }

            if (auto task { self.lock() })
                task->m_shown[notificationId] = { id, start };
        });
    }

    // The activation token Gazette sent for a notification's action (the app's window comes forward)
    std::vector<std::string> tokenEnv(UInt32 notificationId) noexcept
    {
        std::vector<std::string> env;

        if (const auto it { m_tokens.find(notificationId) }; it != m_tokens.end())
        {
            env.emplace_back("XDG_ACTIVATION_TOKEN=" + it->second);
            m_tokens.erase(it);
        }

        return env;
    }

    void actionInvoked(UInt32 notificationId, const std::string &action) noexcept
    {
        const auto it { m_shown.find(notificationId) };

        if (it == m_shown.end())
            return;

        const Shown shown { it->second };
        m_shown.erase(it);

        if (action == "default")
        {
            // Calendar shows it (the running one, or a new one)
            CZProcess::SpawnDetached({ "cz-calendar", "--show-event", shown.event, "--date", std::to_string(shown.start) }, tokenEnv(notificationId));
            return;
        }

        if (action == "snooze")
        {
            // Again in a few minutes (while the event still exists)
            std::erase_if(m_snoozes, [](const auto &alarm){ return !alarm->running(); }); // Done ones
            auto &snooze { m_snoozes.emplace_back(std::make_unique<TDAlarm>()) };
            snooze->setCallback([this, shown](TDAlarm*){
                if (const Event *event { m_store.event(shown.event) })
                    notify(*event, shown.start, shown.start + (event->end - event->start));
            });
            snooze->start(std::chrono::system_clock::now() + std::chrono::seconds(SnoozeSeconds));
        }
    }

    /* State */

    void readState() noexcept
    {
        std::ifstream in { m_task.stateDir() / "state" };
        std::string line;

        while (std::getline(in, line))
            if (line.starts_with("fired="))
                m_fired = strtoll(line.c_str() + 6, nullptr, 10);
    }

    void writeState() const noexcept
    {
        std::ofstream out { m_task.stateDir() / "state", std::ios::trunc };
        out << "fired=" << m_fired << '\n';
    }

public:
    std::weak_ptr<AlertsTask> m_self;

private:
    TDTask &m_task;
    const std::filesystem::path m_path { Store::DefaultPath() };
    Store m_store;
    Time m_fired { 0 }; // Alerts up to this time were shown
    TDAlarm m_alarm;
    std::shared_ptr<SVNotificationsClient> m_notifications { SVNotificationsClient::GetOrMake() };
    std::map<UInt32, Shown> m_shown; // Notifications shown, by id
    std::map<UInt32, std::string> m_tokens; // Activation tokens for their next action (Gazette)
    std::vector<std::unique_ptr<TDAlarm>> m_snoozes; // Snoozed alerts (done ones dropped on the next)

    // Calendar saved: read again (the next alert may have changed)
    TDFileMonitor m_monitor { m_path, [this](TDFileMonitor*){ reload(); } };

    // The Internet accounts' calendars
    Syncer m_syncer { m_task, [this]{ reload(); } };
};

static bool Load(TDTask &task)
{
    if (!SVNotificationsClient::GetOrMake())
    {
        task.log()(CZError, "No session bus: alerts can't be shown");
        return false;
    }

    auto alerts { std::make_shared<AlertsTask>(task) };
    alerts->m_self = alerts;
    task.setData(alerts);
    return true;
}

static void Unload(TDTask &)
{
    // AlertsTask saves its state when destroyed (right after this)
}

CZ_TASKD_TASK("org.cuarzo.Calendar", "Shows the alerts of Calendar's events and syncs its Internet accounts", Load, Unload);
