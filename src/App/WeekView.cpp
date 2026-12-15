#include <App/Views.h>
#include <App/CalendarWindow.h>
#include <App/App.h>
#include <App/Theme.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/Core/Events/CZPointerMoveEvent.h>
#include <CZ/Core/Events/CZPointerScrollEvent.h>
#include <CZ/Core/Events/CZLayoutEvent.h>
#include <CZ/skia/core/SkRRect.h>
#include <linux/input-event-codes.h>
#include <algorithm>
#include <cmath>

using namespace CZ;

namespace CL
{

static constexpr int SnapMinutes { 15 };

WeekView::WeekView(CalendarWindow &window, int days, AKNode *parent) noexcept : CalView(window, parent), m_days(days) {}

void WeekView::reload() noexcept
{
    redraw();
}

Day WeekView::firstDay() const noexcept
{
    return m_days == 1 ? w.date() : WeekStart(w.date(), App::FirstWeekDay());
}

float WeekView::columnWidth() const noexcept
{
    return std::max(1.f, (size().width() - Gutter) / float(m_days));
}

int WeekView::allDayLanes() const noexcept
{
    return std::clamp(m_lanes, 1, 5);
}

float WeekView::allDayHeight() const noexcept
{
    return float(allDayLanes()) * LaneHeight + 4.f;
}

float WeekView::gridTop() const noexcept
{
    return HeaderHeight + allDayHeight() + 3.f;
}

float WeekView::hourHeight() const noexcept
{
    // Twelve hours shown at a time (Calendar's default), never too cramped
    return std::max(36.f, std::floor((size().height() - gridTop()) / 12.f));
}

void WeekView::scrollToMinute(int minute) noexcept
{
    m_scrollY = std::max(0.f, float(minute) / 60.f * hourHeight());
    redraw();
}

void WeekView::layoutEvent(const CZLayoutEvent &e)
{
    CalView::layoutEvent(e);
    redraw();
}

std::optional<std::pair<Day, int>> WeekView::slotAt(const SkPoint &p) const noexcept
{
    if (p.x() < Gutter || p.y() < gridTop())
        return std::nullopt;

    const int col { std::clamp(int((p.x() - Gutter) / columnWidth()), 0, m_days - 1) };
    const float y { p.y() - gridTop() + m_scrollY };
    int minute { int(std::floor(y / hourHeight() * 60.f / float(SnapMinutes))) * SnapMinutes };
    minute = std::clamp(minute, 0, 24 * 60 - SnapMinutes);
    return std::pair { AddDays(firstDay(), col), minute };
}

std::optional<Day> WeekView::allDayAt(const SkPoint &p) const noexcept
{
    if (p.x() < Gutter || p.y() < HeaderHeight || p.y() >= HeaderHeight + allDayHeight())
        return std::nullopt;

    return AddDays(firstDay(), std::clamp(int((p.x() - Gutter) / columnWidth()), 0, m_days - 1));
}

// The lines of @p text fitting @p width (words wrapped, the last one cut with "…")
static std::vector<std::string> Wrap(const std::string &text, const SkFont &font, float width, size_t maxLines) noexcept
{
    std::vector<std::string> lines;
    std::string line;
    size_t i { 0 };

    while (i < text.size() && lines.size() < maxLines)
    {
        size_t end { text.find(' ', i) };
        end = end == std::string::npos ? text.size() : end;
        const std::string word { text.substr(i, end - i) };
        const std::string candidate { line.empty() ? word : line + " " + word };

        if (Theme::TextWidth(candidate, font) <= width || line.empty())
        {
            line = candidate;
            i = end + 1;
            continue;
        }

        lines.push_back(line);
        line.clear();
    }

    if (!line.empty() && lines.size() < maxLines)
        lines.push_back(line);

    if (!lines.empty())
    {
        const bool more { i < text.size() };
        std::string &last { lines.back() };

        if (more || Theme::TextWidth(last, font) > width)
            last = Theme::Elide(more ? last + " " + text.substr(i) : last, font, width);
    }

    return lines;
}

void WeekView::draw(SkCanvas &c, const SkSize &size)
{
    const auto scheme { colorScheme() };
    const auto &colors { Theme::ColorsOf(scheme) };
    const Store &store { App::Data() };
    const Day first { firstDay() };
    const int64_t firstNumber { DayNumber(first) };
    const float colW { columnWidth() };
    const Time now { Now() };

    m_hits.clear();
    c.clear(colors.background);
    setOpaque();

    const Time from { LocalTime(first) }, to { LocalTime(AddDays(first, m_days)) };
    const auto occurrences { store.occurrences(from, to) };

    /* All-day strip: lanes across the days */

    struct Bar { const Occurrence *o; int a, b, lane; };
    std::vector<Bar> bars;
    std::vector<std::vector<bool>> used(static_cast<size_t>(m_days));

    for (const Occurrence &o : occurrences)
    {
        const int64_t a { DayNumber(DayOf(o.start)) }, b { DayNumber(DayOf(std::max(o.start, o.end - 1))) };

        if (!o.event->allDay && b == a)
            continue; // Timed, within a day: in the grid

        if (!o.event->allDay)
            continue; // Timed across days: in the grid of each day

        Bar bar { &o, int(std::max(a, firstNumber) - firstNumber), int(std::min(b, firstNumber + m_days - 1) - firstNumber), 0 };

        for (int lane = 0; ; lane++)
        {
            bool free { true };

            for (int d = bar.a; d <= bar.b && free; d++)
                free = lane >= int(used[d].size()) || !used[d][lane];

            if (!free)
                continue;

            for (int d = bar.a; d <= bar.b; d++)
            {
                if (int(used[d].size()) <= lane)
                    used[d].resize(lane + 1, false);
                used[d][lane] = true;
            }

            bar.lane = lane;
            break;
        }

        bars.push_back(bar);
    }

    int lanes { 1 };

    for (const auto &u : used)
        lanes = std::max(lanes, int(u.size()));

    if (lanes != m_lanes)
        m_lanes = lanes; // The strip's height follows (this draw uses it already)

    const float stripTop { HeaderHeight };
    const float stripH { allDayHeight() };
    const float top { gridTop() };
    const float hourH { hourHeight() };
    const float gridH { std::max(0.f, size.height() - top) };
    const float maxScroll { std::max(0.f, hourH * 24.f - gridH) };

    // First shown: around now if today is shown, else at 8 AM
    if (m_scrollY < 0.f)
    {
        const int64_t todayNumber { DayNumber(w.today()) };
        const bool todayShown { todayNumber >= firstNumber && todayNumber < firstNumber + m_days };
        m_scrollY = todayShown ? float(std::max(0, MinuteOf(now) - 120)) / 60.f * hourH : 8.f * hourH;
    }

    m_scrollY = std::clamp(m_scrollY, 0.f, maxScroll);

    /* The grid (scrolled) */

    c.save();
    c.clipRect(SkRect::MakeLTRB(0.f, top, size.width(), size.height()));

    for (int d = 0; d < m_days; d++)
    {
        const int wd { WeekDay(AddDays(first, d)) };

        if (m_days > 1 && (wd == 0 || wd == 6))
            Theme::FillRect(c, SkRect::MakeXYWH(Gutter + colW * float(d), top, colW, gridH), colors.weekend);
    }

    const auto yOf { [&](int minute){ return top - m_scrollY + float(minute) / 60.f * hourH; } };

    for (int h = 1; h < 24; h++)
    {
        const float y { std::round(yOf(h * 60)) + 0.5f };
        Theme::Line(c, Gutter, y, size.width(), y, colors.grid);
    }

    for (int d = 0; d <= m_days; d++)
    {
        const float x { std::round(Gutter + colW * float(d)) + 0.5f };
        Theme::Line(c, x, top, x, size.height(), colors.grid);
    }

    // Timed events, per day: overlapping ones side by side
    const SkFont timeFont { Theme::Font(11.f) };
    const SkFont titleFont { Theme::Font(11.f, Theme::Weight::Bold) };
    const SkFont placeFont { Theme::Font(11.f) };

    struct Block { const Occurrence *o; int startMin, endMin; int col { 0 }, cols { 1 }; };

    for (int d = 0; d < m_days; d++)
    {
        const Day day { AddDays(first, d) };
        const Time dayStart { LocalTime(day) }, dayEnd { LocalTime(AddDays(day, 1)) };
        std::vector<Block> blocks;

        for (const Occurrence &o : occurrences)
        {
            // Timed ones touching the day (one crossing midnight: in both days)
            const bool touches { (o.end > dayStart && o.start < dayEnd) || (o.start == o.end && o.start >= dayStart && o.start < dayEnd) };

            if (o.event->allDay || !touches)
                continue;

            const int startMin { o.start <= dayStart ? 0 : MinuteOf(o.start) };
            const int endMin { o.end >= dayEnd ? 24 * 60 : std::max(startMin + SnapMinutes, MinuteOf(o.end)) };
            blocks.push_back({ &o, startMin, endMin });
        }

        // Clusters of overlapping events, columns within each
        std::sort(blocks.begin(), blocks.end(), [](const Block &a, const Block &b){
            return a.startMin != b.startMin ? a.startMin < b.startMin : a.endMin > b.endMin;
        });

        for (size_t i = 0; i < blocks.size(); )
        {
            size_t j { i };
            int clusterEnd { blocks[i].endMin };
            std::vector<int> columnEnds;

            for (; j < blocks.size() && blocks[j].startMin < clusterEnd; j++)
            {
                clusterEnd = std::max(clusterEnd, blocks[j].endMin);
                size_t col { 0 };

                while (col < columnEnds.size() && columnEnds[col] > blocks[j].startMin)
                    col++;

                if (col == columnEnds.size())
                    columnEnds.push_back(0);

                columnEnds[col] = blocks[j].endMin;
                blocks[j].col = int(col);
            }

            for (size_t k = i; k < j; k++)
                blocks[k].cols = int(columnEnds.size());

            i = j;
        }

        // While moving or resizing one: drawn where it'd go instead
        for (const Block &b : blocks)
        {
            const Occurrence &o { *b.o };
            const bool dragged { m_dragged && (m_drag == Drag::Move || m_drag == Drag::Resize) && m_dragOcc.is(o) };
            const SkColor color { store.colorOf(*o.event) };
            const bool selected { w.selection().is(o) };
            const float width { colW / float(b.cols) };
            const float x { Gutter + colW * float(d) + width * float(b.col) + 1.f };
            const SkRect r { SkRect::MakeLTRB(x, yOf(b.startMin) + 1.f, x + width - 3.f, std::max(yOf(b.endMin) - 1.f, yOf(b.startMin) + 15.f)) };

            if (dragged)
            {
                Theme::FillRRect(c, r, 4.f, Theme::EventFill(color, scheme) & 0x80FFFFFF);
                continue;
            }

            Theme::FillRRect(c, r, 4.f, selected ? color : Theme::EventFill(color, scheme));

            if (!selected)
            {
                c.save();
                c.clipRRect(SkRRect::MakeRectXY(r, 4.f, 4.f), true);
                Theme::FillRect(c, SkRect::MakeXYWH(r.left(), r.top(), 3.f, r.height()), color);
                c.restore();
            }

            const SkColor text { selected ? SK_ColorWHITE : Theme::EventText(color, scheme) };
            const float textX { r.left() + 7.f }, textW { r.width() - 10.f };
            const std::string title { o.event->title.empty() ? "New Event" : o.event->title };

            c.save();
            c.clipRect(r);

            if (r.height() < 30.f)
            {
                // One line: the title (and the place)
                std::string line { title };
                const float baseline { Theme::CenterBaseline(titleFont, r.top(), std::min(r.height(), 16.f)) };
                const float tw { Theme::DrawText(c, Theme::Elide(line, titleFont, textW), textX, baseline, titleFont, text) };

                if (!o.event->location.empty() && tw + 20.f < textW)
                    Theme::DrawText(c, Theme::Elide(o.event->location, placeFont, textW - tw - 6.f), textX + tw + 6.f, baseline, placeFont, text);
            }
            else
            {
                float y { r.top() + 14.f };
                const size_t lineCount { size_t(std::max(1.f, (r.height() - 4.f) / 14.f)) };

                // Long enough: the start time first
                if (r.height() >= 44.f)
                {
                    Theme::DrawText(c, Theme::Elide(FormatShortTime(o.start), timeFont, textW), textX, y, timeFont, text);
                    y += 14.f;
                }

                const size_t titleLines { std::max<size_t>(1, lineCount - (r.height() >= 44.f ? 1 : 0)) };

                for (const auto &line : Wrap(title, titleFont, textW, titleLines))
                {
                    Theme::DrawText(c, line, textX, y, titleFont, text);
                    y += 14.f;
                }

                if (!o.event->location.empty() && y < r.bottom() - 2.f)
                    Theme::DrawText(c, Theme::Elide(o.event->location, placeFont, textW), textX, y, placeFont, text);
            }

            c.restore();
            m_hits.push_back({ r, { o.event->id, o.start } });
        }
    }

    // Moving, resizing or making one: where it'd be
    if (m_dragged && m_drag != Drag::None && m_drag != Drag::MoveAllDay)
    {
        int a { 0 }, b { 0 };
        Day day { m_dragDay };
        SkColor color { App::Data().calendar(w.defaultCalendar()) ? App::Data().calendar(w.defaultCalendar())->color : 0xFF4FACF2 };

        if (m_drag == Drag::Create)
        {
            a = std::min(m_pressMinute, m_dragMinute);
            b = std::max(m_pressMinute, m_dragMinute) + SnapMinutes;
            day = m_pressDay;
        }
        else if (const auto o { w.resolve(m_dragOcc) })
        {
            color = store.colorOf(*o->event);
            const int length { int((o->end - o->start) / 60) };

            if (m_drag == Drag::Move)
            {
                a = m_dragMinute - m_grabOffset;
                b = a + length;
            }
            else
            {
                day = DayOf(o->start);
                a = MinuteOf(o->start);
                b = std::max(a + SnapMinutes, m_dragMinute + SnapMinutes);
            }
        }

        const int64_t d { DayNumber(day) - firstNumber };

        if (d >= 0 && d < m_days)
        {
            const float x { Gutter + colW * float(d) + 1.f };
            const SkRect r { SkRect::MakeLTRB(x, yOf(a) + 1.f, x + colW - 3.f, std::max(yOf(b) - 1.f, yOf(a) + 15.f)) };
            Theme::FillRRect(c, r, 4.f, color);
            const SkFont font { Theme::Font(11.f) };
            Theme::DrawText(c, FormatShortTime(((a % 1440) + 1440) % 1440), r.left() + 7.f, r.top() + 14.f, font, SK_ColorWHITE);
        }
    }

    // Now: a red line (strong over today), with a dot at today's left
    const int64_t todayIndex { DayNumber(DayOf(now)) - firstNumber };
    const float nowY { std::round(yOf(MinuteOf(now))) + 0.5f };

    if (todayIndex >= 0 && todayIndex < m_days)
    {
        Theme::Line(c, Gutter, nowY, size.width(), nowY, (colors.red & 0x00FFFFFF) | 0x80000000);
        const float x0 { Gutter + colW * float(todayIndex) };
        Theme::Line(c, x0, nowY, x0 + colW, nowY, colors.red, 1.5f);
        Theme::FillCircle(c, x0, nowY, 4.f, colors.red);
    }

    // Hours, at the left (not over the current time's label)
    const SkFont hourFont { Theme::Font(11.f) };
    const bool nowShown { todayIndex >= 0 && todayIndex < m_days };

    for (int h = 1; h < 24; h++)
    {
        const float y { yOf(h * 60) };

        if (nowShown && std::abs(y - nowY) < 12.f)
            continue;

        Theme::DrawText(c, FormatHour(h), Gutter - 8.f, y + 4.f, hourFont, colors.tertiary, Theme::Align::Right);
    }

    if (nowShown)
        Theme::DrawText(c, FormatTime(now), Gutter - 8.f, nowY + 4.f, Theme::Font(11.f, Theme::Weight::Medium), colors.red, Theme::Align::Right);

    c.restore();

    /* Header (fixed): the days, today's number in a red circle */

    Theme::FillRect(c, SkRect::MakeXYWH(0.f, 0.f, size.width(), top), colors.background);

    for (int d = 0; d < m_days; d++)
    {
        const int wd { WeekDay(AddDays(first, d)) };

        if (m_days > 1 && (wd == 0 || wd == 6))
            Theme::FillRect(c, SkRect::MakeXYWH(Gutter + colW * float(d), stripTop, colW, stripH), colors.weekend);
    }

    const SkFont dayFont { Theme::Font(15.f) };
    const SkFont todayFont { Theme::Font(15.f, Theme::Weight::Semibold) };

    for (int d = 0; d < m_days; d++)
    {
        const Day day { AddDays(first, d) };
        const int wd { WeekDay(day) };
        const bool weekend { wd == 0 || wd == 6 };
        const std::string name { m_days == 1 ? WeekDayName(wd) : WeekDayShort(wd) };
        const std::string number { std::to_string(day.d) };
        const float cx { Gutter + colW * (float(d) + 0.5f) };
        const float baseline { Theme::CenterBaseline(dayFont, 0.f, HeaderHeight) };
        const SkColor color { weekend && m_days > 1 ? colors.secondary : colors.label };

        if (day == w.today())
        {
            const float nameW { Theme::TextWidth(name + " ", dayFont) };
            const float circleW { std::max(26.f, Theme::TextWidth(number, todayFont) + 12.f) };
            const float left { cx - (nameW + circleW) * 0.5f };
            Theme::DrawText(c, name, left, baseline, dayFont, color);
            const SkRect pill { SkRect::MakeXYWH(left + nameW, HeaderHeight * 0.5f - 13.f, circleW, 26.f) };
            Theme::FillRRect(c, pill, 13.f, colors.red);
            Theme::DrawText(c, number, pill.centerX(), baseline, todayFont, SK_ColorWHITE, Theme::Align::Center);
        }
        else
            Theme::DrawText(c, name + " " + number, cx, baseline, dayFont, color, Theme::Align::Center);
    }

    // All-day strip
    const SkFont allDayFont { Theme::Font(11.f) };
    Theme::DrawText(c, "all-day", Gutter - 8.f, stripTop + 15.f, allDayFont, colors.tertiary, Theme::Align::Right);

    for (int d = 0; d <= m_days; d++)
    {
        const float x { std::round(Gutter + colW * float(d)) + 0.5f };
        Theme::Line(c, x, stripTop, x, stripTop + stripH, colors.grid);
    }

    Theme::Line(c, Gutter, stripTop + 0.5f, size.width(), stripTop + 0.5f, colors.grid);
    Theme::FillRect(c, SkRect::MakeXYWH(0.f, stripTop + stripH, size.width(), 3.f), colors.allDayLine);

    const SkFont barFont { Theme::Font(11.f, Theme::Weight::Semibold) };
    const SkFont moreFont { Theme::Font(11.f, Theme::Weight::Medium) };

    for (const Bar &bar : bars)
    {
        if (bar.lane >= allDayLanes())
            continue;

        const Occurrence &o { *bar.o };
        const bool movingThis { m_dragged && m_drag == Drag::MoveAllDay && m_dragOcc.is(o) };
        const int shift { movingThis ? int(DayNumber(m_dragDay) - DayNumber(m_pressDay)) : 0 };
        const int a { std::clamp(bar.a + shift, 0, m_days - 1) }, b { std::clamp(bar.b + shift, 0, m_days - 1) };
        const SkColor color { store.colorOf(*o.event) };
        const bool selected { w.selection().is(o) || movingThis };
        const float y { stripTop + 2.f + LaneHeight * float(bar.lane) };
        const SkRect r { SkRect::MakeLTRB(Gutter + colW * float(a) + 2.f, y, Gutter + colW * float(b + 1) - 3.f, y + LaneHeight - 3.f) };
        Theme::FillRRect(c, r, 4.f, selected ? color : Theme::EventFill(color, scheme));
        const std::string title { o.event->title.empty() ? "New Event" : o.event->title };
        Theme::DrawText(c, Theme::Elide(title, barFont, r.width() - 12.f), r.left() + 6.f, Theme::CenterBaseline(barFont, r.top(), r.height()),
                        barFont, selected ? SK_ColorWHITE : Theme::EventText(color, scheme));
        m_hits.push_back({ r, { o.event->id, o.start } });
    }

    // More than fit in the strip
    for (int d = 0; d < m_days; d++)
        if (int(used[d].size()) > allDayLanes())
        {
            const int extra { int(std::count(used[d].begin() + allDayLanes(), used[d].end(), true)) };
            Theme::DrawText(c, "+" + std::to_string(extra), Gutter + colW * float(d + 1) - 6.f, stripTop + stripH - 4.f, moreFont, colors.secondary, Theme::Align::Right);
        }
}

void WeekView::pointerButtonEvent(const CZPointerButtonEvent &e)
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
        m_drag = Drag::None;

        if (const Hit *hit { hitAt(p) })
        {
            w.select(hit->occurrence);

            if (twice)
            {
                w.openEvent(hit->occurrence, *this, hit->rect);
                return;
            }

            const auto o { w.resolve(hit->occurrence) };

            if (!o)
                return;

            m_dragOcc = hit->occurrence;
            m_dragOccStart = o->start;
            m_dragOccEnd = o->end;

            if (o->event->allDay)
            {
                if (const auto day { allDayAt(p) })
                {
                    m_drag = Drag::MoveAllDay;
                    m_pressDay = m_dragDay = *day;
                }
            }
            else if (const auto slot { slotAt(p) })
            {
                // The bottom edge resizes, the rest moves
                m_drag = p.y() > hit->rect.bottom() - 5.f ? Drag::Resize : Drag::Move;
                m_pressDay = m_dragDay = slot->first;
                m_pressMinute = m_dragMinute = slot->second;
                const int startMinute { int((o->start - LocalTime(slot->first)) / 60) };
                m_grabOffset = std::max(0, slot->second - startMinute) / SnapMinutes * SnapMinutes;
            }

            grabPointer(true);
            return;
        }

        w.select({});

        if (const auto day { allDayAt(p) })
        {
            if (twice)
            {
                const int64_t d { DayNumber(*day) - DayNumber(firstDay()) };
                const SkRect r { SkRect::MakeXYWH(Gutter + columnWidth() * float(d), HeaderHeight, columnWidth(), allDayHeight()) };
                w.createEvent(LocalTime(*day), LocalTime(AddDays(*day, 1)), true, *this, r);
            }
            return;
        }

        if (const auto slot { slotAt(p) })
        {
            m_drag = Drag::Create;
            m_pressDay = m_dragDay = slot->first;
            m_pressMinute = m_dragMinute = slot->second;
            m_dragOcc = {};

            if (twice)
            {
                // An hour from the half hour clicked
                m_drag = Drag::None;
                const int minute { slot->second / 30 * 30 };
                const Time start { LocalTime(slot->first, minute) };
                const int64_t d { DayNumber(slot->first) - DayNumber(firstDay()) };
                const float y { gridTop() - m_scrollY + float(minute) / 60.f * hourHeight() };
                w.createEvent(start, start + 3600, false, *this, SkRect::MakeXYWH(Gutter + columnWidth() * float(d), y, columnWidth(), hourHeight()));
                return;
            }

            grabPointer(true);
        }

        return;
    }

    // Released
    grabPointer(false);
    const Drag drag { m_drag };
    const bool dragged { m_dragged };
    m_drag = Drag::None;
    m_dragged = false;
    redraw();

    if (!dragged)
        return;

    if (drag == Drag::Create)
    {
        const int a { std::min(m_pressMinute, m_dragMinute) }, b { std::max(m_pressMinute, m_dragMinute) + SnapMinutes };
        const int64_t d { DayNumber(m_pressDay) - DayNumber(firstDay()) };
        const float y { gridTop() - m_scrollY + float(a) / 60.f * hourHeight() };
        w.createEvent(LocalTime(m_pressDay, a), LocalTime(m_pressDay, b), false, *this,
                      SkRect::MakeXYWH(Gutter + columnWidth() * float(d), y, columnWidth(), float(b - a) / 60.f * hourHeight()));
        return;
    }

    const auto o { w.resolve(m_dragOcc) };

    if (!o)
        return;

    if (drag == Drag::Move)
    {
        const Time start { LocalTime(m_dragDay, m_dragMinute - m_grabOffset) };

        if (start != o->start)
            w.moveOccurrence(m_dragOcc, start, start + (o->end - o->start));
    }
    else if (drag == Drag::Resize)
    {
        const Time end { std::max(o->start + SnapMinutes * 60, LocalTime(m_dragDay, m_dragMinute + SnapMinutes)) };

        if (end != o->end)
            w.moveOccurrence(m_dragOcc, o->start, end);
    }
    else if (drag == Drag::MoveAllDay)
    {
        const int64_t delta { DayNumber(m_dragDay) - DayNumber(m_pressDay) };

        if (delta != 0)
        {
            const Day day { AddDays(DayOf(o->start), delta) };
            w.moveOccurrence(m_dragOcc, LocalTime(day), LocalTime(AddDays(day, o->event->days())));
        }
    }
}

void WeekView::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    CalView::pointerMoveEvent(e);

    if (m_drag == Drag::None)
        return;

    const SkPoint p { pointerPos() };

    if (!m_dragged && std::hypot(p.x() - m_pressPos.x(), p.y() - m_pressPos.y()) < 4.f)
        return;

    m_dragged = true;

    if (m_drag == Drag::MoveAllDay)
    {
        const SkPoint inStrip { p.x(), HeaderHeight + 2.f };

        if (const auto day { allDayAt(inStrip) }; day && !(*day == m_dragDay))
        {
            m_dragDay = *day;
            redraw();
        }

        return;
    }

    // Kept inside the grid while dragging
    const SkPoint inGrid { std::clamp(p.x(), Gutter, size().width() - 1.f), std::clamp(p.y(), gridTop(), size().height() - 1.f) };

    if (const auto slot { slotAt(inGrid) })
    {
        if (m_drag == Drag::Create)
            m_dragMinute = slot->second; // Same day
        else
        {
            m_dragDay = slot->first;
            m_dragMinute = slot->second;
        }

        redraw();
    }
}

void WeekView::pointerScrollEvent(const CZPointerScrollEvent &e)
{
    CalView::pointerScrollEvent(e);

    const float dy { e.axesDiscrete.y() != 0 ? float(e.axesDiscrete.y()) * hourHeight() * 0.75f : e.axes.y() };
    m_scrollY = std::max(0.f, m_scrollY + dy);

    // Sideways (touchpads): the previous or next week
    if (e.hasX && std::abs(e.axes.x()) > 40.f && std::abs(e.axes.x()) > std::abs(e.axes.y()) * 2.f)
        w.step(e.axes.x() > 0.f ? 1 : -1);

    redraw();
}

}
