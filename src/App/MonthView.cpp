#include <App/Views.h>
#include <App/CalendarWindow.h>
#include <App/App.h>
#include <App/Theme.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/Core/Events/CZPointerMoveEvent.h>
#include <CZ/Core/Events/CZPointerScrollEvent.h>
#include <linux/input-event-codes.h>
#include <algorithm>
#include <cmath>

using namespace CZ;

namespace CL
{

void MonthView::reload() noexcept
{
    redraw();
}

Day MonthView::firstDay() const noexcept
{
    return WeekStart({ w.date().y, w.date().m, 1 }, App::FirstWeekDay());
}

std::optional<Day> MonthView::dayAt(const SkPoint &p) const noexcept
{
    const SkSize s { size() };
    const float rowH { (s.height() - HeaderHeight) / 6.f }, colW { s.width() / 7.f };

    if (p.y() < HeaderHeight || rowH <= 0.f)
        return std::nullopt;

    const int row { std::clamp(int((p.y() - HeaderHeight) / rowH), 0, 5) };
    const int col { std::clamp(int(p.x() / colW), 0, 6) };
    return AddDays(firstDay(), row * 7 + col);
}

void MonthView::draw(SkCanvas &c, const SkSize &size)
{
    const auto scheme { colorScheme() };
    const auto &colors { Theme::ColorsOf(scheme) };
    const Store &store { App::Data() };
    const int firstWeekDay { App::FirstWeekDay() };
    const float colW { size.width() / 7.f };
    const float rowH { (size.height() - HeaderHeight) / 6.f };
    const Day first { firstDay() };
    const int64_t firstNumber { DayNumber(first) };

    m_hits.clear();
    m_more.clear();

    c.clear(colors.background);
    setOpaque();

    // Weekend columns
    for (int col = 0; col < 7; col++)
    {
        const int wd { (firstWeekDay + col) % 7 };

        if (wd == 0 || wd == 6)
            Theme::FillRect(c, SkRect::MakeXYWH(colW * float(col), HeaderHeight, colW, size.height() - HeaderHeight), colors.weekend);
    }

    // Weekday names, right aligned with the day numbers
    const SkFont weekdayFont { Theme::Font(13.f) };

    for (int col = 0; col < 7; col++)
        Theme::DrawText(c, WeekDayShort(firstWeekDay + col), colW * float(col + 1) - 8.f, Theme::CenterBaseline(weekdayFont, 4.f, HeaderHeight - 4.f),
                        weekdayFont, colors.label, Theme::Align::Right);

    // Lines
    for (int row = 0; row <= 6; row++)
        Theme::Line(c, 0.f, std::round(HeaderHeight + rowH * float(row)) + 0.5f, size.width(), std::round(HeaderHeight + rowH * float(row)) + 0.5f, colors.grid);

    for (int col = 1; col < 7; col++)
        Theme::Line(c, std::round(colW * float(col)) + 0.5f, HeaderHeight, std::round(colW * float(col)) + 0.5f, size.height(), colors.grid);

    // Day numbers ("Dec 1" on the first of a month, today in a red circle)
    const SkFont dayFont { Theme::Font(13.f) };
    const SkFont todayFont { Theme::Font(13.f, Theme::Weight::Semibold) };

    for (int i = 0; i < 42; i++)
    {
        const Day day { FromDayNumber(firstNumber + i) };
        const float right { colW * float(i % 7 + 1) - 8.f };
        const float top { HeaderHeight + rowH * float(i / 7) };
        const float baseline { top + 18.f };
        const bool inMonth { day.m == w.date().m };
        const SkColor color { inMonth ? colors.label : colors.tertiary };
        const std::string digits { std::to_string(day.d) };

        float numberLeft { right - Theme::TextWidth(digits, dayFont) };

        if (day == w.today())
        {
            const float width { std::max(22.f, Theme::TextWidth(digits, todayFont) + 12.f) };
            const SkRect pill { SkRect::MakeXYWH(right + 5.f - width, top + 3.f, width, 22.f) };
            Theme::FillRRect(c, pill, 11.f, colors.red);
            Theme::DrawText(c, digits, pill.centerX(), baseline, todayFont, SK_ColorWHITE, Theme::Align::Center);
            numberLeft = pill.left() + 1.f;
        }
        else
            Theme::DrawText(c, digits, right, baseline, dayFont, color, Theme::Align::Right);

        if (day.d == 1)
            Theme::DrawText(c, std::string(MonthShort(day.m)) + " ", numberLeft - 3.f, baseline, dayFont, color, Theme::Align::Right);
    }

    /* Events: bars (all-day and longer than a day) in lanes across the days, then timed ones */

    const Time from { LocalTime(first) }, to { LocalTime(AddDays(first, 42)) };
    const auto occurrences { store.occurrences(from, to) };
    const int maxLanes { std::max(1, int((rowH - DayLabelHeight - 3.f) / LineHeight)) };
    const SkFont barFont { Theme::Font(11.f, Theme::Weight::Semibold) };
    const SkFont itemFont { Theme::Font(11.f) };
    const SkFont boldItemFont { Theme::Font(11.f, Theme::Weight::Semibold) };

    for (int row = 0; row < 6; row++)
    {
        const int64_t rowFirst { firstNumber + row * 7 };
        const float rowTop { HeaderHeight + rowH * float(row) };

        struct Item { const Occurrence *o; int a, b; bool bar; int lane { -1 }; };
        std::vector<Item> items;

        for (const Occurrence &o : occurrences)
        {
            const int64_t a { DayNumber(DayOf(o.start)) };
            const int64_t b { DayNumber(DayOf(std::max(o.start, o.end - 1))) };

            if (b < rowFirst || a >= rowFirst + 7)
                continue;

            items.push_back({ &o, int(std::max(a, rowFirst) - rowFirst), int(std::min(b, rowFirst + 6) - rowFirst), o.event->allDay || b > a });
        }

        // Lanes: bars first (longest first), then timed events in the lowest free lane of their day
        std::stable_sort(items.begin(), items.end(), [](const Item &x, const Item &y){
            if (x.bar != y.bar) return x.bar;
            if (x.bar && (x.b - x.a) != (y.b - y.a)) return (x.b - x.a) > (y.b - y.a);
            return x.o->start < y.o->start;
        });

        std::vector<std::vector<bool>> used(7);

        for (Item &item : items)
        {
            for (int lane = 0; ; lane++)
            {
                bool free { true };

                for (int d = item.a; d <= item.b && free; d++)
                    free = lane >= int(used[d].size()) || !used[d][lane];

                if (!free)
                    continue;

                for (int d = item.a; d <= item.b; d++)
                {
                    if (int(used[d].size()) <= lane)
                        used[d].resize(lane + 1, false);
                    used[d][lane] = true;
                }

                item.lane = lane;
                break;
            }
        }

        // Days with more than fit: the last lane says "N more…"
        int visibleLanes[7], hidden[7] {};

        for (int d = 0; d < 7; d++)
        {
            const int count { int(std::count(used[d].begin(), used[d].end(), true)) };
            const int deepest { int(used[d].size()) };
            visibleLanes[d] = deepest > maxLanes ? maxLanes - 1 : maxLanes;
            (void)count;
        }

        for (const Item &item : items)
            for (int d = item.a; d <= item.b; d++)
                if (item.lane >= visibleLanes[d])
                    hidden[d]++;

        for (const Item &item : items)
        {
            const Occurrence &o { *item.o };
            const SkColor color { store.colorOf(*o.event) };
            const bool selected { w.selection().is(o) };
            const float y { rowTop + DayLabelHeight + LineHeight * float(item.lane) };
            const std::string title { o.event->title.empty() ? "New Event" : o.event->title };

            if (item.bar)
            {
                // Its days whose lane shows, in runs
                for (int d = item.a; d <= item.b; )
                {
                    if (item.lane >= visibleLanes[d]) { d++; continue; }

                    int e { d };

                    while (e + 1 <= item.b && item.lane < visibleLanes[e + 1])
                        e++;

                    const SkRect r { SkRect::MakeLTRB(colW * float(d) + 3.f, y, colW * float(e + 1) - 3.f, y + LineHeight - 2.f) };
                    Theme::FillRRect(c, r, 4.f, selected ? color : Theme::EventFill(color, scheme));
                    std::string text { title };

                    if (!o.event->allDay && d == item.a - 0 && DayNumber(DayOf(o.start)) == rowFirst + d)
                        text = FormatShortTime(o.start) + "  " + title;

                    c.save();
                    c.clipRect(r);
                    Theme::DrawText(c, Theme::Elide(text, barFont, r.width() - 12.f), r.left() + 6.f, Theme::CenterBaseline(barFont, r.top(), r.height()),
                                    barFont, selected ? SK_ColorWHITE : Theme::EventText(color, scheme));
                    c.restore();
                    m_hits.push_back({ r, { o.event->id, o.start } });
                    d = e + 1;
                }

                continue;
            }

            if (item.lane >= visibleLanes[item.a])
                continue;

            // A timed event: dot, title, time at the right
            const SkRect r { SkRect::MakeLTRB(colW * float(item.a) + 3.f, y, colW * float(item.a + 1) - 3.f, y + LineHeight - 2.f) };
            const std::string time { FormatShortTime(o.start) };
            const float timeW { Theme::TextWidth(time, itemFont) };
            const bool showTime { r.width() > timeW + 60.f };
            const float baseline { Theme::CenterBaseline(itemFont, r.top(), r.height()) };

            if (selected)
                Theme::FillRRect(c, r, 4.f, color);
            else
                Theme::FillCircle(c, r.left() + 7.f, r.centerY(), 3.5f, color);

            const SkColor textColor { selected ? SK_ColorWHITE : colors.label };
            const float titleW { r.width() - 20.f - (showTime ? timeW + 8.f : 0.f) };
            Theme::DrawText(c, Theme::Elide(title, selected ? boldItemFont : itemFont, titleW), r.left() + 15.f, baseline,
                            selected ? boldItemFont : itemFont, textColor);

            if (showTime)
                Theme::DrawText(c, time, r.right() - 5.f, baseline, itemFont, selected ? SK_ColorWHITE : colors.secondary, Theme::Align::Right);

            m_hits.push_back({ r, { o.event->id, o.start } });
        }

        const SkFont moreFont { Theme::Font(11.f, Theme::Weight::Medium) };

        for (int d = 0; d < 7; d++)
        {
            if (hidden[d] == 0)
                continue;

            const float y { rowTop + DayLabelHeight + LineHeight * float(visibleLanes[d]) };
            const SkRect r { SkRect::MakeLTRB(colW * float(d) + 3.f, y, colW * float(d + 1) - 3.f, y + LineHeight - 2.f) };
            Theme::DrawText(c, std::to_string(hidden[d]) + " more…", r.left() + 15.f, Theme::CenterBaseline(moreFont, r.top(), r.height()), moreFont, colors.secondary);
            m_more.push_back({ r, FromDayNumber(rowFirst + d) });
        }
    }

    // Dragging an event: where it'd go
    if (m_dragged && m_dragTo)
    {
        const int64_t i { DayNumber(*m_dragTo) - firstNumber };

        if (i >= 0 && i < 42)
        {
            SkPaint outline;
            outline.setAntiAlias(true);
            outline.setStyle(SkPaint::kStroke_Style);
            outline.setStrokeWidth(2.f);
            outline.setColor(Theme::ColorsOf(scheme).red);
            c.drawRect(SkRect::MakeXYWH(colW * float(i % 7) + 1.f, HeaderHeight + rowH * float(i / 7) + 1.f, colW - 2.f, rowH - 2.f), outline);
        }
    }
}

void MonthView::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    CalView::pointerButtonEvent(e);

    if (e.button != BTN_LEFT)
        return;

    const SkPoint p { pointerPos() };

    if (e.pressed)
    {
        const bool twice { doubleClick() };
        m_pressPos = p;
        m_dragged = false;

        for (const auto &[rect, day] : m_more)
            if (rect.contains(p.x(), p.y()))
            {
                w.showDay(day, ViewMode::Day);
                return;
            }

        if (const Hit *hit { hitAt(p) })
        {
            w.select(hit->occurrence);

            if (twice)
            {
                w.openEvent(hit->occurrence, *this, hit->rect);
                return;
            }

            m_dragging = hit->occurrence;
            m_dragFrom = dayAt(p);
            m_dragTo = m_dragFrom;
            grabPointer(true);
            return;
        }

        w.select({});

        if (const auto day { dayAt(p) })
        {
            if (twice)
            {
                // A new all-day event on it
                const SkSize s { size() };
                const float rowH { (s.height() - HeaderHeight) / 6.f }, colW { s.width() / 7.f };
                const int64_t i { DayNumber(*day) - DayNumber(firstDay()) };
                const SkRect cell { SkRect::MakeXYWH(colW * float(i % 7), HeaderHeight + rowH * float(i / 7), colW, rowH) };
                w.createEvent(LocalTime(*day), LocalTime(AddDays(*day, 1)), true, *this, cell);
            }
            else if (day->m != w.date().m)
                w.setDate(*day); // A day of another month: that month
        }

        return;
    }

    // Released
    grabPointer(false);
    const Selection dragging { m_dragging };
    const bool moved { m_dragged && m_dragFrom && m_dragTo && !(*m_dragFrom == *m_dragTo) };
    const int64_t delta { moved ? DayNumber(*m_dragTo) - DayNumber(*m_dragFrom) : 0 };
    m_dragging = {};
    m_dragged = false;
    m_dragFrom.reset();
    m_dragTo.reset();
    redraw();

    if (!moved)
        return;

    if (const auto o { w.resolve(dragging) })
    {
        // The same time on another day
        const Event &event { *o->event };
        const Time start { event.allDay ? LocalTime(AddDays(DayOf(o->start), delta)) : LocalTime(AddDays(DayOf(o->start), delta), MinuteOf(o->start)) };
        const Time end { event.allDay ? LocalTime(AddDays(DayOf(o->start), delta + event.days())) : start + (o->end - o->start) };
        w.moveOccurrence(dragging, start, end);
    }
}

void MonthView::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    CalView::pointerMoveEvent(e);

    if (!m_dragging)
        return;

    const SkPoint p { pointerPos() };

    if (!m_dragged && std::hypot(p.x() - m_pressPos.x(), p.y() - m_pressPos.y()) < 5.f)
        return;

    m_dragged = true;
    const auto day { dayAt(p) };

    if (day && (!m_dragTo || !(*day == *m_dragTo)))
    {
        m_dragTo = day;
        redraw();
    }
}

void MonthView::pointerScrollEvent(const CZPointerScrollEvent &e)
{
    CalView::pointerScrollEvent(e);

    // A wheel notch, or a swipe's worth of touchpad scrolling: a month
    if (e.axesDiscrete.y() != 0)
    {
        w.step(e.axesDiscrete.y() > 0 ? 1 : -1);
        return;
    }

    m_scroll += e.axes.y();

    if (std::abs(m_scroll) >= 60.f)
    {
        w.step(m_scroll > 0.f ? 1 : -1);
        m_scroll = 0.f;
    }
}

}
