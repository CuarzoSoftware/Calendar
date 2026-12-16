#include <App/CalendarWindow.h>
#include <Model/ICal.h>
#include <CZ/AK/Nodes/AKFormRow.h>
#include <CZ/AK/Nodes/AKFormSection.h>
#include <CZ/Marco/Nodes/MPopUpButton.h>
#include <App/InfoPopover.h>
#include <App/App.h>
#include <CZ/Marco/Roles/MHelpTag.h>
#include <CZ/Marco/Nodes/MMenuAction.h>
#include <CZ/AK/AKTheme.h>
#include <CZ/AK/Nodes/AKCoreTextEditor.h>
#include <CZ/Core/Utils/CZProcess.h>
#include <CZ/Core/Events/CZKeyboardKeyEvent.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/Core/Events/CZLayoutEvent.h>
#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon-names.h>
#include <xkbcommon/xkbcommon.h>
#include <CZ/Core/CZKeymap.h>
#include <CZ/Core/CZCore.h>
#include <algorithm>

using namespace CZ;

namespace CL
{

static constexpr float ModesWidth { 256.f }; // Day | Week | Month | Year
static constexpr float ToolbarHeight { 38.f };

/* ------------------------------------------ Window ------------------------------------------ */

CalendarWindow::CalendarWindow() noexcept
{
    setTitle("Calendar");
    setColor(CZAdaptiveColor(0)); // Transparent: the sidebar shows the background blur
    layout().setFlexDirection(YGFlexDirectionRow);
    layout().setWidth(1040.f);
    layout().setHeight(720.f);
    setMinSize(SkISize::Make(760, 460));
    setKeyboardFocusable(true);

    m_today = Today();
    m_date = m_today;

    // Today and the current time line follow the clock
    m_clock.setCallback([this](CZTimer *timer){
        const Day today { Today() };

        if (!(today == m_today))
        {
            m_today = today;
            reloadViews();
        }
        else
        {
            weekView.redraw();
            dayView.redraw();
        }

        timer->start(30000);
    });
    m_clock.start(30000);

    buildSidebar();
    buildToolbar();

    main.layout().setFlex(1.f);
    main.layout().setFlexDirection(YGFlexDirectionColumn);
    main.layout().setHeightPercent(100.f);
    main.setColor(AKTheme::WindowBackground);
    main.enableChildrenClipping(false); // The sidebar's shadow is drawn just outside its left edge
    sidebarShadow.enableDiminishOpacityOnInactive(true);

    header.layout().setHeight(HeaderBar::Height);
    header.layout().setFlexShrink(0.f);
    header.userCaps.add(UCWindowMove);

    viewArea.layout().setFlex(1.f);
    views.layout().setFlex(1.f);

    for (AKNode *view : { static_cast<AKNode*>(&monthView), static_cast<AKNode*>(&weekView), static_cast<AKNode*>(&dayBox), static_cast<AKNode*>(&yearView) })
        view->layout().setFlex(1.f);

    dayView.layout().setFlex(55.f);
    inspector.layout().setFlex(45.f);
    inspector.layout().setMaxWidth(380.f);

    searchLine.setColor(AKTheme::OpaqueSeparator);
    searchLine.layout().setWidth(1.f);
    searchResults.layout().setWidth(280.f);
    searchLine.setVisible(false);
    searchResults.setVisible(false);

    App::OnChanged().subscribe(this, [this]{
        if (!m_selectCalendar.empty() && App::Data().calendar(m_selectCalendar))
        {
            calendars.select(m_selectCalendar);
            m_selectCalendar.clear();
        }

        reloadViews();
    });
    App::OnProblem().subscribe(this, [this](const std::string &account, const std::string &text){
        problem("“" + account + "” couldn’t be updated.", text);
    });

    setKeepsKeyboardFocus(true);
    MDialog::SetDefaultIcon("calendar_month", AKTheme::SystemRed);

    addCommands();
    updateViews();
    reloadViews();
    setKeyboardFocus(true);
}

CalendarWindow::~CalendarWindow() noexcept
{
    if (m_popover)
        m_popover->commit();

    m_popover.reset();
    showDialog(nullptr);
}

void CalendarWindow::buildSidebar() noexcept
{
    sidebar.setWidth(220.f);
    sidebar.setWidthRange(160.f, 300.f);
    sidebar.header.layout().setHeight(ToolbarHeight);
    sidebar.header.layout().setAlignItems(YGAlignCenter);
    sidebar.header.layout().setGap(YGGutterColumn, 2.f);
    sidebarButton.layout().setMargin(YGEdgeLeft, 14.f);
    sidebarButton.setChecked(true);
    sidebarButton.onClick.subscribe(this, [this](const auto &){ setSidebarShown(false); });
    inboxButton.onClick.subscribe(this, [this](const auto &){ /* No invitations: nothing to show */ });
    inboxButton.setEnabled(false);
    MHelpTag::Set(&sidebarButton, "Hide Calendar List");
    MHelpTag::Set(&inboxButton, "Notifications");

    sidebar.content.layout().setFlex(1.f);
    calendars.onContextMenu = [this](const std::string &id, const CZPointerButtonEvent &e){ showCalendarMenu(id, e); };
    calendars.onRename = [this](const std::string &id){ later([this, id]{ renameCalendar(id); }); };
    calendars.onMove = [this](const std::string &id, const std::string &account, const std::string &before){
        later([=, this]{ moveCalendar(id, account, before); });
    };

    renameField.layout().setPositionType(YGPositionTypeAbsolute);
    renameField.setVisible(false);
    renameField.onSubmit.subscribe(this, [this](const std::string &){ later([this]{ finishRename(true); }); });
    renameField.onCancel.subscribe(this, [this]{ later([this]{ finishRename(false); }); });
    renameField.editor.onEditingFinished.subscribe(this, [this]{ later([this]{ finishRename(true); }); });
}

void CalendarWindow::buildToolbar() noexcept
{
    toolbar.userCaps.add(UCWindowMove);
    toolbar.layout().setHeight(ToolbarHeight);
    toolbar.layout().setFlexShrink(0.f);
    toolbar.layout().setAlignItems(YGAlignCenter);
    toolbar.layout().setPadding(YGEdgeHorizontal, 10.f);
    toolbar.layout().setGap(YGGutterColumn, 4.f);

    // Where the sidebar's are: they don't move when it's shown or hidden
    windowButtonsBox.layout().setMargin(YGEdgeLeft, MSidebar::HeaderPadding - 10.f);
    windowButtonsBox.layout().setMargin(YGEdgeRight, 8.f);
    windowButtonsBox.setVisible(false);
    sidebarButton2.setVisible(false);
    sidebarButton2.onClick.subscribe(this, [this](const auto &){ setSidebarShown(true); });
    MHelpTag::Set(&sidebarButton2, "Show Calendar List");

    addButton.layout().setMargin(YGEdgeLeft, 14.f);
    addButton.onClick.subscribe(this, [this](const auto &){ later([this]{ newEventFromToolbar(); }); });
    MHelpTag::Set(&addButton, "Create a New Event", "⌃N");

    toolbarSpacer.layout().setFlex(1.f);
    toolbarSpacer.userCaps.add(UCWindowMove);
    searchField.layout().setFlexShrink(0.f); // Its width is set by placeModes()
    searchField.onTextChanged.subscribe(this, [this](const std::string &text){
        const bool shown { !text.empty() };
        searchResults.setVisible(shown);
        searchLine.setVisible(shown);
        searchResults.setQuery(text);
    });

    // Centered over the views (placed by placeModes())
    modes.layout().setPositionType(YGPositionTypeAbsolute);
    modes.layout().setWidth(ModesWidth);
    modes.setSelectedIndex(size_t(m_mode));
    modes.onSelected.subscribe(this, [this](size_t index){ setMode(ViewMode(index)); });
    toolbar.onLayoutChanged.subscribe(this, [this](const CZLayoutEvent &){ placeModes(); });
}

void CalendarWindow::placeModes() noexcept
{
    const float width { toolbar.layout().calculatedWidth() }; // Its new one (worldRect() is still the old)

    // Too narrow to center them: they move to the left and the search field gets smaller
    const float left { addButton.layout().calculatedLeft() + addButton.layout().calculatedWidth() + 12.f };
    const float searchWidth { std::clamp(width - 10.f - 12.f - left - ModesWidth, 90.f, 200.f) };
    const float right { width - 10.f - searchWidth - 12.f - ModesWidth };
    searchField.layout().setWidth(searchWidth);
    modes.layout().setPosition(YGEdgeLeft, std::max(left, std::min(right, (width - ModesWidth) * 0.5f)));
    modes.layout().setPosition(YGEdgeTop, (ToolbarHeight - AKSegmentedControl::Height) * 0.5f);
}

void CalendarWindow::setSidebarShown(bool shown) noexcept
{
    m_sidebarShown = shown;
    sidebar.setVisible(shown);
    sidebarShadow.setVisible(shown);
    windowButtonsBox.setVisible(!shown);
    sidebarButton2.setVisible(!shown);
}

/* ---------------------------------------- What's shown ---------------------------------------- */

void CalendarWindow::setMode(ViewMode mode) noexcept
{
    if (m_popover)
        m_popover->setMapped(false);

    m_mode = mode;
    modes.setSelectedIndex(size_t(mode));
    updateViews();
    reloadViews();
}

void CalendarWindow::updateViews() noexcept
{
    monthView.setVisible(m_mode == ViewMode::Month);
    weekView.setVisible(m_mode == ViewMode::Week);
    dayBox.setVisible(m_mode == ViewMode::Day);
    yearView.setVisible(m_mode == ViewMode::Year);
}

void CalendarWindow::reloadViews() noexcept
{
    for (CalView *view : std::initializer_list<CalView*>{ &monthView, &weekView, &dayView, &inspector, &yearView, &miniMonth, &calendars, &header })
        view->reload();

    if (searchResults.visible())
        searchResults.reload();
}

void CalendarWindow::setDate(const Day &day) noexcept
{
    m_date = day;
    reloadViews();
}

void CalendarWindow::step(int direction) noexcept
{
    switch (m_mode)
    {
    case ViewMode::Day:   setDate(AddDays(m_date, direction)); break;
    case ViewMode::Week:  setDate(AddDays(m_date, 7 * direction)); break;
    case ViewMode::Month: setDate(AddMonths(m_date, direction)); break;
    case ViewMode::Year:  setDate(AddMonths(m_date, 12 * direction)); break;
    }
}

void CalendarWindow::goToToday() noexcept
{
    setDate(Today());

    if (m_mode == ViewMode::Week || m_mode == ViewMode::Day)
    {
        weekView.scrollToMinute(std::max(0, MinuteOf(Now()) - 120));
        dayView.scrollToMinute(std::max(0, MinuteOf(Now()) - 120));
    }
}

std::pair<Day, Day> CalendarWindow::shownRange() const noexcept
{
    const int first { App::FirstWeekDay() };

    switch (m_mode)
    {
    case ViewMode::Day:
        return { m_date, AddDays(m_date, 1) };
    case ViewMode::Week:
        return { WeekStart(m_date, first), AddDays(WeekStart(m_date, first), 7) };
    case ViewMode::Month:
    {
        const Day start { WeekStart({ m_date.y, m_date.m, 1 }, first) };
        return { start, AddDays(start, 42) };
    }
    default:
        return { Day { m_date.y, 1, 1 }, Day { m_date.y + 1, 1, 1 } };
    }
}

void CalendarWindow::showDay(const Day &day, ViewMode mode) noexcept
{
    m_date = day;
    setMode(mode);
}

void CalendarWindow::present(const std::string &event, Time date) noexcept
{
    if (!mapped())
        setMapped(true);

    activate();

    if (event.empty())
        return;

    const Event *e { App::Data().event(event) };

    if (!e)
        return;

    const Time start { date != 0 ? date : e->start };

    if (m_mode == ViewMode::Year)
        m_mode = ViewMode::Day;

    m_selection = { event, start };
    showDay(DayOf(start), m_mode);

    if (m_mode == ViewMode::Week || m_mode == ViewMode::Day)
    {
        weekView.scrollToMinute(std::max(0, MinuteOf(start) - 60));
        dayView.scrollToMinute(std::max(0, MinuteOf(start) - 60));
    }

    // Its popover, like Calendar's when a notification is clicked (asked by another app: no grab)
    openWhereDrawn(m_selection, false, false);
}

void CalendarWindow::openWhereDrawn(const Selection &selection, bool editTitle, bool grab, int tries) noexcept
{
    // Once the view shown drew it (its rect is known then), beside it
    CZTimer::OneShot(40, [this, selection, editTitle, grab, tries](CZTimer*){
        if (!(m_selection == selection))
            return;

        CalView *view { m_mode == ViewMode::Month ? static_cast<CalView*>(&monthView)
                      : m_mode == ViewMode::Week  ? static_cast<CalView*>(&weekView)
                                                  : static_cast<CalView*>(&dayView) };

        if (const auto rect { view->rectOf(selection) })
            openEventNow(selection, *view, *rect, editTitle, grab);
        else if (tries > 0)
            openWhereDrawn(selection, editTitle, grab, tries - 1);
        else // Not in view (e.g. hidden calendar): under the toolbar's + button
            openEventNow(selection, addButton, SkRect::MakeWH(float(addButton.worldRect().width()), float(addButton.worldRect().height())), editTitle, grab);
    });
}

/* ------------------------------------------ Selection ------------------------------------------ */

void CalendarWindow::select(const Selection &selection) noexcept
{
    if (selection == m_selection)
        return;

    m_selection = selection;

    // The calendar of the event selected: where new events go next
    if (const auto o { resolve(selection) })
        calendars.select(o->event->calendar);

    reloadViews();
}

std::optional<Occurrence> CalendarWindow::resolve(const Selection &selection) const noexcept
{
    if (!selection)
        return std::nullopt;

    const Event *e { App::Data().event(selection.event) };

    if (!e)
        return std::nullopt;

    if (e->repeat == Repeat::None)
        return Occurrence { e, e->start, e->end };

    std::optional<Occurrence> found;
    ForEachStart(*e, selection.start, [&](Time start, Time end){
        if (start == selection.start)
            found = Occurrence { e, start, end };
        return false;
    });

    return found;
}

/* ------------------------------------------- Events ------------------------------------------- */

std::string CalendarWindow::defaultCalendar() const noexcept
{
    const Store &store { App::Data() };

    if (const Calendar *c { store.calendar(calendars.selected()) }; c && !c->readOnly)
        return c->id;

    for (const Calendar &c : store.calendars)
        if (!c.readOnly)
            return c.id;

    return {};
}

void CalendarWindow::openEvent(const Selection &selection, AKNode &view, const SkRect &rect, bool editTitle, bool grab) noexcept
{
    // Never while a press is being delivered: the window unmaps its popups once the views had it
    AKNode *anchor { &view };
    later([this, selection, anchor, rect, editTitle, grab]{ openEventNow(selection, *anchor, rect, editTitle, grab); });
}

void CalendarWindow::openEventNow(const Selection &selection, AKNode &view, const SkRect &rect, bool editTitle, bool grab) noexcept
{
    const auto o { resolve(selection) };

    if (!o)
        return;

    if (m_popover)
    {
        m_popover->commit();
        m_popover->setMapped(false);
    }

    m_popover = std::make_unique<InfoPopover>(*this, *o, editTitle);
    InfoPopover *popover { m_popover.get() };

    // Closed (clicked outside, Escape, Enter): its edits applied, then it goes
    popover->onMappedChanged.subscribe(this, [this, popover]{
        if (popover->mapped())
            return;

        // Not now: this is told while Marco updates its surfaces, and committing may show a
        // dialog (a repeating event) or change others
        later([this, popover]{
            if (m_popover.get() != popover || popover->mapped())
                return;

            popover->commit();
            m_popover.reset();
        });
    });

    // Only the part of it in view (e.g. an event scrolled half out, or taller than the view): a
    // rect out of the window would be placed anywhere (a negative one means the whole window)
    SkRect visible { rect };

    if (!visible.intersect(SkRect::MakeWH(view.worldRect().width(), view.worldRect().height())))
        visible = SkRect::MakeXYWH(std::clamp(rect.centerX(), 0.f, float(view.worldRect().width())),
                                   std::clamp(rect.centerY(), 0.f, float(view.worldRect().height())), 1.f, 1.f);

    // In the window's coordinates
    SkIRect r { visible.roundOut() };
    r.fRight = std::max(r.fRight, r.fLeft + 1);
    r.fBottom = std::max(r.fBottom, r.fTop + 1);
    r.offset(view.worldRect().x() - worldRect().x(), view.worldRect().y() - worldRect().y());

    SkIRect window { SkIRect::MakeWH(int(layout().calculatedWidth()), int(layout().calculatedHeight())) };
    if (!r.intersect(window))
        r = SkIRect::MakeXYWH(window.width() / 2, window.height() / 2, 1, 1);

    popover->open(*this, r, grab);
}

void CalendarWindow::createEvent(Time start, Time end, bool allDay, AKNode &view, const SkRect &rect) noexcept
{
    Event e;
    e.calendar = defaultCalendar();
    e.id = App::Data().newEventId(e.calendar);
    e.title = "New Event";
    e.start = start;
    e.end = end;
    e.allDay = allDay;

    App::Edit("New Event", [e](Store &store){ store.events.push_back(e); });
    const Selection selection { e.id, e.start };
    m_selection = selection;
    reloadViews();
    openEvent(selection, view, rect, true);
}

void CalendarWindow::newEventFromToolbar() noexcept
{
    // On the date shown: at the next hour today, else at 9 AM
    Time start;

    if (m_date == m_today)
        start = LocalTime(m_today, (MinuteOf(Now()) / 60 + 1) * 60);
    else
        start = LocalTime(m_date, 9 * 60);

    if (DayOf(start) != m_date && m_date == m_today)
        start = LocalTime(m_today, 23 * 60);

    if (m_mode == ViewMode::Year)
        setMode(ViewMode::Day);

    Event e;
    e.calendar = defaultCalendar();
    e.id = App::Data().newEventId(e.calendar);
    e.title = "New Event";
    e.start = start;
    e.end = start + 3600;

    App::Edit("New Event", [e](Store &store){ store.events.push_back(e); });
    m_selection = { e.id, e.start };
    reloadViews();

    if (m_mode == ViewMode::Week || m_mode == ViewMode::Day)
    {
        weekView.scrollToMinute(std::max(0, MinuteOf(start) - 60));
        dayView.scrollToMinute(std::max(0, MinuteOf(start) - 60));
    }

    // Beside the new event, like Calendar's (not under the + button)
    openWhereDrawn(m_selection, true, true);
}

void CalendarWindow::changeOccurrence(const Selection &selection, const std::string &name, std::function<void(Event&)> change,
                                      std::function<void(const Selection&)> then) noexcept
{
    const auto o { resolve(selection) };

    if (!o || !App::Data().editable(*o->event))
        return;

    const std::string id { o->event->id };

    // The event as it is on that date, changed
    Event changed { *o->event };
    changed.start = o->start;
    changed.end = o->end;
    change(changed);
    RepeatFromStart(changed, o->start);

    // An event's id tells where it is in its account: another calendar, another event. And a
    // changed occurrence of a series that now repeats is a series of its own
    const bool moved { changed.calendar != o->event->calendar };

    if (moved || (changed.occurrenceOf != 0 && changed.repeat != Repeat::None))
    {
        changed.madeFrom = id;
        changed.id = App::Data().newEventId(changed.calendar);
        changed.occurrenceOf = 0;
    }

    const auto done { [this, then](const Selection &result){
        m_selection = result;
        reloadViews();

        if (then)
            then(result);
    } };

    if (o->event->repeat == Repeat::None)
    {
        App::Edit(name, [id, changed](Store &store){
            if (Event *e { store.event(id) })
                *e = changed;
        });
        done({ changed.id, changed.start });
        return;
    }

    const Time occurrenceStart { o->start }, seriesStart { o->event->start };
    const int64_t occurrenceDay { DayNumber(DayOf(o->start)) };

    ask("You're changing a repeating event.", "Do you want to change only this occurrence of the event, or this and all future occurrences?",
        { "Cancel", "All Future Events", "Only This Event" }, [=, this](size_t button){
        if (button == 0)
            return;

        if (button == 2)
        {
            // Only this one: an event of its own, and a hole in the series
            Event single { changed };

            // In an Internet account it stays in the series, as its changed occurrence
            if (const auto r { App::Data().resources.find(id) }; !moved && r != App::Data().resources.end())
            {
                single.id = ICal::OccurrenceId(r->second.ics, id, occurrenceStart);
                single.occurrenceOf = occurrenceDay;
            }
            else
            {
                single.id = App::Data().newEventId(single.calendar);
                single.madeFrom = id;
            }

            single.repeat = Repeat::None;
            single.repeatUntil = 0;
            single.repeatEvery = 1;
            single.repeatDays = 0;
            single.repeatWeek = 0;
            single.exceptions.clear();

            App::Edit(name, [id, occurrenceDay, single](Store &store){
                if (Event *e { store.event(id) })
                    e->exceptions.push_back(occurrenceDay);
                store.events.push_back(single);
            });
            done({ single.id, single.start });
            return;
        }

        // This and the following ones: the series ends before it, a new one starts with it
        const bool whole { occurrenceStart == seriesStart };
        Event next { changed };

        if (!whole)
        {
            next.madeFrom = id;
            next.id = App::Data().newEventId(next.calendar);
        }

        App::Edit(name, [id, whole, occurrenceDay, next { next }](Store &store) mutable {
            Event *e { store.event(id) };

            if (!e)
                return;

            // Occurrences deleted from then on stay deleted (a day later if it's moved a day later)
            std::vector<int64_t> deleted;

            for (int64_t day : e->exceptions)
                if (whole || day > occurrenceDay)
                    deleted.push_back(day);

            next.exceptions = MoveExceptions(*e, deleted, occurrenceDay, DayNumber(DayOf(next.start)));

            // Occurrences changed before are told by their date in the series: not any more
            const bool sameDates { next.id == id && e->start == next.start && e->allDay == next.allDay && e->repeat == next.repeat };

            if (!sameDates)
            {
                store.detachOccurrences(id, whole ? INT64_MIN : occurrenceDay + 1, next.calendar);
                e = store.event(id);
            }

            if (whole)
            {
                *e = next;
                return;
            }

            e->repeatUntil = occurrenceDay - 1;
            store.events.push_back(next);
        });

        done({ next.id, changed.start });
    });
}

void CalendarWindow::moveOccurrence(const Selection &selection, Time start, Time end) noexcept
{
    changeOccurrence(selection, "Move Event", [start, end](Event &e){
        e.start = start;
        e.end = end;
    });
}

void CalendarWindow::deleteSelection() noexcept
{
    const auto o { resolve(m_selection) };

    if (!o || !App::Data().editable(*o->event))
        return;

    if (m_popover)
        m_popover->setMapped(false);

    const std::string id { o->event->id };

    if (o->event->repeat == Repeat::None)
    {
        App::Edit("Delete Event", [id](Store &store){ std::erase_if(store.events, [&id](const Event &e){ return e.id == id; }); });
        m_selection = {};
        reloadViews();
        return;
    }

    const bool first { o->start == o->event->start };
    const int64_t day { DayNumber(DayOf(o->start)) };

    ask("You're deleting an event.", "Do you want to delete all future occurrences of this event, or only the selected occurrence?",
        { "Cancel", "Delete All Future", "Delete Only This Event" }, [this, id, first, day](size_t button){
        if (button == 0)
            return;

        App::Edit("Delete Event", [=](Store &store){
            Event *e { store.event(id) };

            if (!e)
                return;

            if (button == 2)
                e->exceptions.push_back(day);
            else if (first)
                std::erase_if(store.events, [&id](const Event &x){ return x.id == id; });
            else
            {
                e->repeatUntil = day - 1;
                store.detachOccurrences(id, day, {}); // The changed ones too
            }
        });

        m_selection = {};
        reloadViews();
    });
}

/* ----------------------------------------- Calendars ----------------------------------------- */

void CalendarWindow::problem(const std::string &title, const std::string &message) noexcept
{
    later([this, title, message]{
        auto d { std::make_unique<MDialog>(title, message) };
        d->addButton("OK", MDialog::Role::Default);
        showDialog(std::move(d));
    });
}

void CalendarWindow::newCalendarIn(const std::vector<std::pair<std::string, std::string>> &accounts) noexcept
{
    auto dialog { std::make_unique<MDialog>("New Calendar", "In an Internet account, it’s made in its server and shown on all your devices.") };
    MDialog *d { dialog.get() };

    auto &name { d->own(std::make_unique<AKTextInput>("Name", &d->content)) };
    auto &section { d->own(std::make_unique<AKFormSection>("", &d->content)) };
    auto &row { d->own(std::make_unique<AKFormRow>("Location", &section.card)) };

    // Where the selected calendar is
    std::vector<std::string> places { "On This Computer" };
    size_t place { 0 };
    const Calendar *selected { App::Data().calendar(calendars.selected()) };

    for (const auto &[id, title] : accounts)
    {
        if (selected && selected->account == id)
            place = places.size();

        places.push_back(title);
    }

    auto &where { d->own(std::make_unique<MPopUpButton>(places, &row.trailing)) };
    where.setSelectedIndex(place);
    section.updateSeparators();

    d->addButton("Cancel", MDialog::Role::Cancel);
    auto &create { d->addButton("Create", MDialog::Role::Default, [this, accounts, &name, &where]{
        if (name.text().empty())
            return false;

        const auto &colors { ColorChoices() };
        Calendar cal;
        cal.id = Store::NewId();
        cal.name = name.text();
        cal.color = colors[App::Data().calendars.size() % colors.size()].color;
        const size_t index { where.selectedIndex() };

        later([this, cal, account { index > 0 && index <= accounts.size() ? accounts[index - 1].first : std::string() }]{
            setSidebarShown(true);

            if (account.empty())
            {
                App::Edit("New Calendar", [cal](Store &store){ store.calendars.insert(
                    std::find_if(store.calendars.begin(), store.calendars.end(), [](const Calendar &c){ return c.remote(); }), cal); });
                calendars.select(cal.id);
                return;
            }

            App::CreateRemoteCalendar(account, cal.name, cal.color, [this, name { cal.name }](const std::string &error, const std::string &id){
                if (error.empty())
                    m_selectCalendar = id;
                else
                    problem("The calendar “" + name + "” couldn’t be created.", error);
            });
        });
        return true;
    }) };
    create.setEnabled(false);
    name.onTextChanged.subscribe(d, [&create](const std::string &text){ create.setEnabled(!text.empty()); });
    name.onSubmit.subscribe(d, [this, d](const std::string &){ later([this, d]{ if (this->dialog() == d && d->mapped()) d->accept(); }); });

    showDialog(std::move(dialog));
    name.focus();
}

void CalendarWindow::newCalendar() noexcept
{
    if (const auto accounts { App::Accounts() }; !accounts.empty())
    {
        newCalendarIn(accounts);
        return;
    }

    const auto &colors { ColorChoices() };
    Calendar cal;
    cal.id = Store::NewId();
    cal.name = "Untitled";
    cal.color = colors[App::Data().calendars.size() % colors.size()].color;

    App::Edit("New Calendar", [cal](Store &store){ store.calendars.push_back(cal); });
    calendars.select(cal.id);
    setSidebarShown(true);
    later([this, id { cal.id }]{ renameCalendar(id); });
}

void CalendarWindow::renameCalendar(const std::string &id) noexcept
{
    const Store &store { App::Data() };

    if (const Calendar *c { store.calendar(id) }; !c || c->readOnly)
        return;

    size_t index { 0 };

    while (index < store.calendars.size() && store.calendars[index].id != id)
        index++;

    if (index == store.calendars.size())
        return;

    m_renaming = id;
    const SkRect row { calendars.rowRect(index) };
    renameField.layout().setPosition(YGEdgeLeft, 38.f);
    renameField.layout().setPosition(YGEdgeTop, row.top());
    renameField.layout().setWidth(std::max(60.f, row.right() - 38.f));
    renameField.setText(store.calendars[index].name);
    renameField.setVisible(true);
    renameField.focus();
    renameField.editor.selectAll();
}

void CalendarWindow::finishRename(bool keep) noexcept
{
    if (m_renaming.empty())
        return;

    const std::string id { m_renaming };
    const std::string name { renameField.text() };
    m_renaming.clear();
    renameField.setVisible(false);
    setKeyboardFocus(true);

    if (!keep || name.empty())
        return;

    if (const Calendar *cal { App::Data().calendar(id) }; cal && cal->name != name)
        App::Edit("Rename Calendar", [id, name](Store &store){
            if (Calendar *c { store.calendar(id) })
                c->name = name;
        });
}

/// @p id is the only calendar on this computer.
static bool onlyLocal(const std::string &id) noexcept
{
    const auto &all { App::Data().calendars };
    return std::none_of(all.begin(), all.end(), [&id](const Calendar &c){ return !c.remote() && c.id != id && !App::Busy(c.id); });
}

void CalendarWindow::moveCalendar(const std::string &id, const std::string &account, const std::string &before) noexcept
{
    const Store &store { App::Data() };
    const Calendar *cal { store.calendar(id) };

    if (!cal || App::Busy(id))
        return;

    // Another place in the list
    if (cal->account == account)
    {
        Store placed;
        placed.calendars = store.calendars;
        placed.placeCalendar(id, before);

        if (placed.calendars != store.calendars)
            App::Edit("Move Calendar", [id, before](Store &store){ store.placeCalendar(id, before); });

        return;
    }

    if (cal->readOnly)
        return;

    if (!cal->remote() && onlyLocal(id))
    {
        problem("This calendar can't be moved.", "There must be at least one calendar on this computer.");
        return;
    }

    const std::string from { cal->remote() ? App::AccountName(cal->account) : "" }, to { account.empty() ? "" : App::AccountName(account) };
    std::string message;

    if (to.empty())
        message = "It’s kept only on this computer, and deleted from “" + from + "” on all your devices.";
    else if (from.empty())
        message = "It’s kept in the account’s server with all its events, and shown on all the devices that use it.";
    else
        message = "It’s moved with all its events, and deleted from “" + from + "” on all your devices.";

    if (std::any_of(store.resources.begin(), store.resources.end(), [&id](const auto &r){
            return r.second.calendar == id && r.second.ics.find("\nATTENDEE") != std::string::npos; }))
        message += " Some events have guests: they aren’t kept, and the server may tell them the events were cancelled.";

    message += " This can’t be undone.";

    ask("Do you want to move the calendar “" + cal->name + "” to " + (to.empty() ? "this computer" : "“" + to + "”") + "?", message,
        { "Cancel", "Move" }, [this, id, account, before, name { cal->name }](size_t button){
        if (button != 1)
            return;

        App::MoveCalendar(id, account, before, [this, id, name, selected { calendars.selected() == id }](const std::string &error, const std::string &now){
            if (now != id)
            {
                // Still selected (the first one is, once the original is gone)
                if (selected && (calendars.selected() == id || calendars.selected() == App::Data().calendars.front().id))
                    calendars.select(now);
                reloadViews();
            }

            if (!error.empty())
                problem(now == id ? "The calendar “" + name + "” couldn’t be moved." : "The calendar “" + name + "” is in both places.", error);
        });
    });
}

void CalendarWindow::deleteCalendar(const std::string &id) noexcept
{
    const Store &store { App::Data() };
    const Calendar *cal { store.calendar(id) };

    if (!cal || cal->readOnly)
        return;

    if (cal->remote())
    {
        ask("Are you sure you want to delete the calendar “" + cal->name + "”?",
            "It’s deleted with all its events from “" + App::AccountName(cal->account) + "”, on all your devices. This can’t be undone.",
            { "Cancel", "Delete" }, [this, id, name { cal->name }](size_t button){
            if (button != 1)
                return;

            App::DeleteRemoteCalendar(id, [this, name](const std::string &error, const std::string &){
                if (!error.empty())
                    problem("The calendar “" + name + "” couldn’t be deleted.", error);
            });
        });
        return;
    }

    if (onlyLocal(id))
    {
        problem("This calendar can't be deleted.", "There must be at least one calendar on this computer.");
        return;
    }

    const size_t count { size_t(std::count_if(store.events.begin(), store.events.end(), [&id](const Event &e){ return e.calendar == id; })) };
    const std::string message { count == 0 ? std::string("It has no events.") :
        "Its " + std::to_string(count) + (count == 1 ? " event is" : " events are") + " deleted too." };

    ask("Are you sure you want to delete the calendar “" + cal->name + "”?", message, { "Cancel", "Delete" }, [this, id](size_t button){
        if (button != 1)
            return;

        App::Edit("Delete Calendar", [id](Store &store){
            std::erase_if(store.events, [&id](const Event &e){ return e.calendar == id; });
            std::erase_if(store.calendars, [&id](const Calendar &c){ return c.id == id; });
        });
    });
}

void CalendarWindow::showCalendarMenu(const std::string &id, const CZPointerButtonEvent &e) noexcept
{
    // After the press reached the window (it unmaps its popups on press)
    const SkPoint p { calendars.pointerPos() };
    std::shared_ptr<CZInputEvent> press { std::static_pointer_cast<CZInputEvent>(e.copy()) };
    later([this, id, p, press]{ showCalendarMenuNow(id, p, *press); });
}

void CalendarWindow::showCalendarMenuNow(const std::string &id, SkPoint p, const CZInputEvent &e) noexcept
{
    const Calendar *cal { App::Data().calendar(id) };

    if (!cal || App::Busy(id))
        return;

    m_menu.clear();

    if (cal->remote())
        m_menu.addAction("Refresh", []{ App::Refresh(); });

    if (!cal->readOnly)
    {
        m_menu.addAction("Rename", [this, id]{ later([this, id]{ renameCalendar(id); }); });
        m_menu.addAction("Delete", [this, id]{ later([this, id]{ deleteCalendar(id); }); });
    }

    m_menu.addDivider();

    for (const auto &choice : ColorChoices())
    {
        auto &action { m_menu.addAction(choice.name, [id, color { choice.color }]{
            App::Edit("Change Color", [id, color](Store &store){
                if (Calendar *c { store.calendar(id) })
                    c->color = color;
            });
        }) };
        action.setChecked(cal->color == choice.color);
    }

    // The account's own color, not one of those
    if (cal->remote() && cal->color != cal->serverColor)
        m_menu.addAction("Account’s Color", [id]{
            App::Edit("Change Color", [id](Store &store){
                if (Calendar *c { store.calendar(id) })
                    c->color = c->serverColor;
            });
        });

    // At the pointer
    m_menu.popupAt(*this, p + SkPoint::Make(calendars.worldRect().x(), calendars.worldRect().y()), &e);
}

/* ------------------------------------------ Dialogs ------------------------------------------ */

/* ------------------------------------------ Commands ------------------------------------------ */

void CalendarWindow::addCommands() noexcept
{
    const auto hasSelection { [this]{ return bool(resolve(m_selection)); } };
    const auto canDelete { [this]{ const auto o { resolve(m_selection) }; return o && App::Data().editable(*o->event); } };

    m_commands.add("new-event", "New Event", "⌃N", [this]{ newEventFromToolbar(); });
    m_commands.add("new-calendar", "New Calendar", "⌥⌃N", [this]{ newCalendar(); });
    m_commands.add("close", "Close", "⌃W", [this]{ setMapped(false); });

    m_commands.add("undo", "Undo", "⌃Z", []{ App::Undo(); }, []{ return App::CanUndo(); }).dynamicTitle = []{ return App::UndoName(); };
    m_commands.add("redo", "Redo", "⇧⌃Z", []{ App::Redo(); }, []{ return App::CanRedo(); }).dynamicTitle = []{ return App::RedoName(); };
    m_commands.add("delete", "Delete", "⌫", [this]{ deleteSelection(); }, canDelete);
    m_commands.add("get-info", "Get Info", "⌃I", [this]{
        if (const auto o { resolve(m_selection) })
            openEvent(m_selection, header, SkRect::MakeXYWH(17.f, 8.f, 200.f, 40.f));
    }, hasSelection);
    m_commands.add("find", "Find", "⌃F", [this]{ searchField.editor.setKeyboardFocus(true); });

    m_commands.add("view-day", "Day", "⌃1", [this]{ setMode(ViewMode::Day); }, {}, [this]{ return m_mode == ViewMode::Day; });
    m_commands.add("view-week", "Week", "⌃2", [this]{ setMode(ViewMode::Week); }, {}, [this]{ return m_mode == ViewMode::Week; });
    m_commands.add("view-month", "Month", "⌃3", [this]{ setMode(ViewMode::Month); }, {}, [this]{ return m_mode == ViewMode::Month; });
    m_commands.add("view-year", "Year", "⌃4", [this]{ setMode(ViewMode::Year); }, {}, [this]{ return m_mode == ViewMode::Year; });
    m_commands.add("today", "Go to Today", "⌃T", [this]{ goToToday(); });
    m_commands.add("previous", "Previous", "⌃←", [this]{ step(-1); });
    m_commands.add("next", "Next", "⌃→", [this]{ step(1); });
    m_commands.add("sidebar", "Show Calendar List", "", [this]{ setSidebarShown(!m_sidebarShown); }, {}, [this]{ return m_sidebarShown; });

    m_commands.add("refresh", "Refresh Calendars", "⌃R", []{ App::Refresh(); });

    m_commands.add("minimize", "Minimize", "⌃M", [this]{ setMinimized(); });
    m_commands.add("zoom-window", "Zoom", "", [this]{ setMaximized(!maximized()); });
    m_commands.add("help", "Calendar Help", "", []{ CZProcess::SpawnDetached({ "xdg-open", "https://github.com/CuarzoSoftware/Calendar#readme" }); });

    // Escape: nothing selected
    m_commands.add("deselect", "Deselect", "Esc", [this]{ select({}); });

    m_commands.setMenuBar({
        { "File", { "new-event", "new-calendar", "-", "close" } },
        { "Edit", { "undo", "redo", "-", "delete", "-", "get-info", "-", "find" } },
        { "View", { "view-day", "view-week", "view-month", "view-year", "-", "today", "previous", "next", "-", "refresh", "-", "sidebar" } },
        { "Window", { "minimize", "zoom-window" } },
        { "Help", { "help" } } });
}

void CalendarWindow::command(const std::string &id) noexcept
{
    m_commands.run(id);
}

void CalendarWindow::keyboardKeyEvent(const CZKeyboardKeyEvent &e)
{
    MToplevel::keyboardKeyEvent(e);

    if (!e.isPressed || m_commands.handleKey(e))
        return;

    // Typing in a field: the keys are its own
    if (dynamic_cast<AKCoreTextEditor*>(scene().keyboardFocus()))
        return;

    const uint32_t code { e.code };
    auto keymap { CZCore::Get()->keymap() };
    const bool ctrl { keymap && keymap->ctrl() }, alt { keymap && keymap->alt() };

    // Arrows alone: the previous or next day, week, month or year
    if (!ctrl && !alt && (code == KEY_LEFT || code == KEY_RIGHT))
        step(code == KEY_LEFT ? -1 : 1);
}

}
