#include <App/App.h>
#include <App/CalendarWindow.h>
#include <CZ/Marco/MApp.h>
#include <CZ/Heaven/Client/HNClient.h>
#include <CZ/Core/CZBus.h>
#include <CZ/Core/CZTimer.h>
#include <systemd/sd-bus.h>
#include <cstdio>
#include <deque>

using namespace CZ;

namespace CL::App
{

static constexpr const char *BusName { "org.cuarzo.Calendar" };
static constexpr const char *BusPath { "/org/cuarzo/Calendar" };
static constexpr size_t MaxUndo { 100 };

struct Snapshot
{
    std::string name;
    Store store;
};

static Store s_store;
static std::deque<Snapshot> s_undo, s_redo;
static std::unique_ptr<CalendarWindow> s_window;
static std::shared_ptr<CZBus> s_bus;
static sd_bus_slot *s_object { nullptr };

Store &Data() noexcept
{
    return s_store;
}

static void Save() noexcept
{
    if (!s_store.save(Store::DefaultPath()))
        fprintf(stderr, "cz-calendar: can't save %s\n", Store::DefaultPath().c_str());
}

void Load() noexcept
{
    if (!s_store.load(Store::DefaultPath()))
    {
        s_store = Store::Defaults();
        Save();
    }

    // Events of a calendar that's gone: in the first one
    if (s_store.calendars.empty())
        s_store.calendars = Store::Defaults().calendars;

    for (Event &e : s_store.events)
        if (!s_store.calendar(e.calendar))
            e.calendar = s_store.calendars.front().id;
}

CZSignal<> &OnChanged() noexcept
{
    static CZSignal<> signal;
    return signal;
}

void Edit(const std::string &name, const std::function<void(Store&)> &change) noexcept
{
    s_undo.push_back({ name, s_store });

    if (s_undo.size() > MaxUndo)
        s_undo.pop_front();

    s_redo.clear();
    change(s_store);
    Save();
    OnChanged().notify();
}

void EditQuietly(const std::function<void(Store&)> &change) noexcept
{
    change(s_store);
    Save();
    OnChanged().notify();
}

bool CanUndo() noexcept { return !s_undo.empty(); }
bool CanRedo() noexcept { return !s_redo.empty(); }
std::string UndoName() noexcept { return s_undo.empty() ? "Undo" : "Undo " + s_undo.back().name; }
std::string RedoName() noexcept { return s_redo.empty() ? "Redo" : "Redo " + s_redo.back().name; }

void Undo() noexcept
{
    if (s_undo.empty())
        return;

    s_redo.push_back({ s_undo.back().name, s_store });
    s_store = std::move(s_undo.back().store);
    s_undo.pop_back();
    Save();
    OnChanged().notify();
}

void Redo() noexcept
{
    if (s_redo.empty())
        return;

    s_undo.push_back({ s_redo.back().name, s_store });
    s_store = std::move(s_redo.back().store);
    s_redo.pop_back();
    Save();
    OnChanged().notify();
}

CalendarWindow &Window() noexcept
{
    if (!s_window)
    {
        s_window = std::make_unique<CalendarWindow>();
        s_window->onMappedChanged.subscribe(s_window.get(), []{
            // Closed: quits (like a single window app; the alerts keep working through cz-taskd)
            if (!s_window->mapped())
                CZTimer::OneShot(0, [](CZTimer*){ MApp::Get()->exit(); });
        });
    }

    return *s_window;
}

std::shared_ptr<HNClientAPI::HNClient> Heaven() noexcept
{
    static std::shared_ptr<HNClientAPI::HNClient> client;
    static bool tried { false };

    if (!tried)
    {
        tried = true;
        client = HNClientAPI::HNClient::GetOrMake();

        if (client)
        {
            client->setName("Calendar");

            // How the bar knows which windows are Calendar's
            auto app { MApp::Get() };
            client->setPrivateHandle(app->privateHandle());
            app->onPrivateHandleChanged.subscribe(app.get(), []{
                if (auto heaven { Heaven() })
                {
                    heaven->setPrivateHandle(MApp::Get()->privateHandle());
                    heaven->commit();
                }
            });
            client->onQuit.subscribe(app.get(), []{ MApp::Get()->exit(); });
            client->commit();
        }
    }

    return client;
}

/* ---------------------------------------- Single instance ---------------------------------------- */

static int ShowMethod(sd_bus_message *m, void *, sd_bus_error *)
{
    const char *event { "" };
    int64_t date { 0 };
    sd_bus_message_read(m, "sx", &event, &date);
    const std::string id { event ? event : "" };

    // From the event loop (not inside the bus callback)
    CZTimer::OneShot(0, [id, date](CZTimer*){ Window().present(id, date); });
    return sd_bus_reply_method_return(m, "");
}

static const sd_bus_vtable CalendarVTable[] {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Show", "sx", "", ShowMethod, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END
};

void InitBus() noexcept
{
    s_bus = CZBus::GetOrMakeUser();

    if (!s_bus)
        return;

    if (sd_bus_add_object_vtable(s_bus->bus(), &s_object, BusPath, BusName, CalendarVTable, nullptr) >= 0)
        sd_bus_request_name(s_bus->bus(), BusName, 0);
}

bool ShowInRunning(const std::string &event, Time date) noexcept
{
    sd_bus *bus { nullptr };

    if (sd_bus_open_user(&bus) < 0)
        return false;

    sd_bus_message *call { nullptr };
    sd_bus_error error SD_BUS_ERROR_NULL;
    bool done { false };

    if (sd_bus_message_new_method_call(bus, &call, BusName, BusPath, BusName, "Show") >= 0 &&
        sd_bus_message_set_auto_start(call, false) >= 0 &&
        sd_bus_message_append(call, "sx", event.c_str(), int64_t(date)) >= 0)
        done = sd_bus_call(bus, call, 2000000, &error, nullptr) >= 0;

    sd_bus_error_free(&error);
    sd_bus_message_unref(call);
    sd_bus_flush_close_unref(bus);
    return done;
}

int FirstWeekDay() noexcept
{
    return 0;
}

}
