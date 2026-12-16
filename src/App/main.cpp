#include <App/App.h>
#include <App/CalendarWindow.h>
#include <CZ/Marco/MApp.h>
#include <CZ/Core/CZTimer.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace CZ;
using namespace CL;

int main(int argc, char **argv)
{
    MAppRequest request;
    std::string event, date;

    for (int i = 1; i < argc; i++)
    {
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h"))
        {
            printf("Usage: cz-calendar [--show-event ID [--date TIME]]\n\n"
                   "Your calendars and their events (%s).\n"
                   "Their alerts are shown by cz-taskd (the cz-calendar-alerts task), even while\n"
                   "Calendar isn't running. Running it again brings the open window forward.\n\n"
                   "  --show-event ID  Shows that event (e.g. from its notification)\n"
                   "  --date TIME      The date of a repeating event's occurrence (seconds since the epoch)\n",
                   Store::DefaultPath().c_str());
            return 0;
        }

        if (!strcmp(argv[i], "--show-event") && i + 1 < argc)
            event = argv[++i];
        else if (!strcmp(argv[i], "--date") && i + 1 < argc)
            date = argv[++i];
    }

    if (!event.empty())
    {
        request.action = "show-event";
        request.parameters = { event, date };
    }

    // Already running: that one comes forward (and shows the event)
    if (request.send("org.cuarzo.Calendar"))
        return 0;

    auto app { MApp::Make() };

    if (!app)
        return 1;

    app->setAppId("org.cuarzo.Calendar");
    App::Load();
    app->setRequestHandler(App::Handle);
    App::InitMenuBar();

    App::Window().setMapped(true);
    App::AskForAccounts();
    App::CheckProblems();

    if (!event.empty())
        App::Handle(request);

    // For scripts and tests: commands run a second apart ("view-week,next,today")
    std::vector<std::string> commands;

    if (const char *list { getenv("CALENDAR_COMMANDS") })
        for (std::string rest { list }; !rest.empty(); )
        {
            const size_t comma { std::min(rest.find(','), rest.size()) };
            commands.emplace_back(rest.substr(0, comma));
            rest.erase(0, std::min(comma + 1, rest.size()));
        }

    CZTimer commandTimer;
    size_t next { 0 };
    commandTimer.setCallback([&](CZTimer *timer){
        if (next >= commands.size())
            return;

        App::Window().command(commands[next]);

        if (++next < commands.size())
            timer->start(1000);
    });

    if (!commands.empty())
        commandTimer.start(1500);

    const int code { app->run() };
    App::Unload();
    return code;
}
