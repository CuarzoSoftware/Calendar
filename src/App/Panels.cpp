#include <App/Views.h>
#include <App/CalendarWindow.h>
#include <App/App.h>
#include <App/Theme.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/Core/Events/CZPointerMoveEvent.h>
#include <CZ/Core/Events/CZPointerScrollEvent.h>
#include <CZ/Core/Events/CZPointerLeaveEvent.h>
#include <CZ/skia/core/SkPath.h>
#include <CZ/skia/core/SkPathBuilder.h>
#include <CZ/skia/core/SkRRect.h>
#include <linux/input-event-codes.h>
#include <algorithm>
#include <cctype>
#include <cmath>

using namespace CZ;

namespace CL
{

static void Chevron(SkCanvas &c, float cx, float cy, float size, bool right, SkColor color) noexcept
{
    SkPathBuilder b;
    const float dx { right ? size * 0.5f : -size * 0.5f };
    b.moveTo(cx - dx, cy - size);
    b.lineTo(cx + dx, cy);
    b.lineTo(cx - dx, cy + size);
    SkPaint p;
    p.setAntiAlias(true);
    p.setStyle(SkPaint::kStroke_Style);
    p.setStrokeWidth(1.6f);
    p.setStrokeCap(SkPaint::kRound_Cap);
    p.setStrokeJoin(SkPaint::kRound_Join);
    p.setColor(color);
    c.drawPath(b.detach(), p);
}

/* ------------------------------------------ YearView ------------------------------------------ */

void YearView::draw(SkCanvas &c, const SkSize &size)
{
    const auto &colors { Theme::ColorsOf(colorScheme()) };
    c.clear(colors.background);
    setOpaque();
    m_months.clear();

    // Four months a row, three rows, as big as fit
    const float marginX { 24.f }, marginY { 12.f };
    const float blockW { (size.width() - marginX * 2.f) / 4.f };
    const float blockH { (size.height() - marginY * 2.f) / 3.f };
    const float cell { std::clamp(std::min((blockW - 28.f) / 7.f, (blockH - 38.f) / 7.f), 14.f, 34.f) };
    m_style = { cell, cell, std::clamp(cell * 0.46f, 9.f, 14.f), std::clamp(cell * 0.42f, 8.f, 12.f), true, true, false };
    const SkFont monthFont { Theme::Font(std::clamp(cell * 0.75f, 13.f, 20.f), Theme::Weight::Semibold) };

    for (int m = 1; m <= 12; m++)
    {
        const int col { (m - 1) % 4 }, row { (m - 1) / 4 };
        const float x { marginX + blockW * float(col) + (blockW - cell * 7.f) * 0.5f };
        const float top { marginY + blockH * float(row) + std::max(0.f, (blockH - (28.f + cell * 7.f)) * 0.5f) };
        const SkRect title { SkRect::MakeXYWH(x, top, cell * 7.f, 26.f) };
        Theme::DrawText(c, MonthName(m), x + 4.f, top + 19.f, monthFont, colors.red);
        drawMiniMonth(c, w.date().y, m, x, top + 28.f, m_style);
        m_months.push_back({ m, x, top + 28.f, title });
    }
}

void YearView::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    CalView::pointerButtonEvent(e);

    if (e.button != BTN_LEFT || !e.pressed)
        return;

    const bool twice { doubleClick() };
    const SkPoint p { pointerPos() };

    for (const Placed &placed : m_months)
    {
        if (placed.title.contains(p.x(), p.y()))
        {
            if (twice)
                w.showDay({ w.date().y, placed.m, 1 }, ViewMode::Month);
            return;
        }

        if (const auto day { miniDayAt(w.date().y, placed.m, placed.x, placed.top, m_style, p) })
        {
            if (twice)
                w.showDay(*day, ViewMode::Day);
            else
                w.setDate(*day);
            return;
        }
    }
}

void YearView::pointerScrollEvent(const CZPointerScrollEvent &e)
{
    CalView::pointerScrollEvent(e);

    if (e.axesDiscrete.y() != 0)
    {
        w.step(e.axesDiscrete.y() > 0 ? 1 : -1);
        return;
    }

    m_scroll += e.axes.y();

    if (std::abs(m_scroll) >= 80.f)
    {
        w.step(m_scroll > 0.f ? 1 : -1);
        m_scroll = 0.f;
    }
}

/* ------------------------------------------ MiniMonth ------------------------------------------ */

MiniMonth::MiniMonth(CalendarWindow &window, AKNode *parent) noexcept : CalView(window, parent)
{
    layout().setHeight(Height);
    layout().setFlexShrink(0.f);
}

CalView::MiniStyle MiniMonth::style() const noexcept
{
    const float cell { std::clamp((size().width() - 30.f) / 7.f, 18.f, 30.f) };
    return { cell, 17.f, 11.f, 10.f, true, false, true };
}

float MiniMonth::left() const noexcept
{
    return (size().width() - style().cell * 7.f) * 0.5f;
}

void MiniMonth::reload() noexcept
{
    // Follows the window's date (until the arrows browse away, and the date changes again)
    if (!(m_followed == w.date()))
    {
        m_followed = w.date();
        m_y = w.date().y;
        m_m = w.date().m;
    }

    redraw();
}

void MiniMonth::draw(SkCanvas &c, const SkSize &size)
{
    const auto &colors { Theme::ColorsOf(colorScheme()) };
    c.clear(SK_ColorTRANSPARENT);

    const SkFont titleFont { Theme::Font(13.f, Theme::Weight::Medium) };
    const std::string title { std::string(MonthName(m_m)) + " " + std::to_string(m_y) };
    Theme::DrawText(c, title, size.width() * 0.5f, 18.f, titleFont, colors.sidebarLabel, Theme::Align::Center);
    Chevron(c, 18.f, 14.f, 4.5f, false, colors.secondary);
    Chevron(c, size.width() - 18.f, 14.f, 4.5f, true, colors.secondary);
    drawMiniMonth(c, m_y, m_m, left(), 28.f, style());
}

void MiniMonth::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    CalView::pointerButtonEvent(e);

    if (e.button != BTN_LEFT || !e.pressed)
        return;

    const SkPoint p { pointerPos() };

    if (p.y() < 26.f)
    {
        if (p.x() < 34.f || p.x() > size().width() - 34.f)
        {
            const Day shown { AddMonths({ m_y, m_m, 1 }, p.x() < 34.f ? -1 : 1) };
            m_y = shown.y;
            m_m = shown.m;
            redraw();
        }

        return;
    }

    if (const auto day { miniDayAt(m_y, m_m, left(), 28.f, style(), p) })
        w.setDate(*day);
}

/* ---------------------------------------- CalendarList ---------------------------------------- */

CalendarList::CalendarList(CalendarWindow &window, AKNode *parent) noexcept : CalView(window, parent)
{
    layout().setFlex(1.f);
}

void CalendarList::reload() noexcept
{
    const Store &store { App::Data() };

    if (!store.calendar(m_selected) && !store.calendars.empty())
        m_selected = store.calendars.front().id;

    redraw();
}

void CalendarList::select(const std::string &id) noexcept
{
    m_selected = id;
    redraw();
}

SkRect CalendarList::rowRect(size_t index) const noexcept
{
    return SkRect::MakeXYWH(11.f, Top + RowHeight * float(index) + 2.f, size().width() - 22.f, RowHeight - 4.f);
}

std::optional<size_t> CalendarList::rowAt(const SkPoint &p) const noexcept
{
    if (p.y() < Top)
        return std::nullopt;

    const size_t index { size_t((p.y() - Top) / RowHeight) };
    return index < App::Data().calendars.size() ? std::optional(index) : std::nullopt;
}

void CalendarList::draw(SkCanvas &c, const SkSize &size)
{
    const auto &colors { Theme::ColorsOf(colorScheme()) };
    const Store &store { App::Data() };
    c.clear(SK_ColorTRANSPARENT);

    const SkFont headerFont { Theme::Font(11.f, Theme::Weight::Semibold) };
    const SkFont nameFont { Theme::Font(13.f) };
    Theme::DrawText(c, "On This Computer", 17.f, 22.f, headerFont, colors.sidebarHeader);

    for (size_t i = 0; i < store.calendars.size(); i++)
    {
        const Calendar &cal { store.calendars[i] };
        const SkRect row { rowRect(i) };
        const bool selected { cal.id == m_selected };

        if (selected)
            Theme::FillRRect(c, row, 5.f, colors.accent);

        // Its box: filled with its color (checked) or outlined
        const SkRect box { SkRect::MakeXYWH(20.f, row.centerY() - 7.f, 14.f, 14.f) };
        SkPaint p;
        p.setAntiAlias(true);

        if (cal.visible)
        {
            Theme::FillRRect(c, box, 3.5f, cal.color);

            if (selected)
            {
                p.setStyle(SkPaint::kStroke_Style);
                p.setStrokeWidth(1.f);
                p.setColor(0xCCFFFFFF);
                c.drawRRect(SkRRect::MakeRectXY(box.makeInset(0.5f, 0.5f), 3.f, 3.f), p);
            }

            SkPathBuilder check;
            check.moveTo(box.left() + 3.5f, box.centerY() + 0.2f);
            check.lineTo(box.left() + 6.2f, box.bottom() - 3.5f);
            check.lineTo(box.right() - 3.2f, box.top() + 3.5f);
            SkPaint stroke;
            stroke.setAntiAlias(true);
            stroke.setStyle(SkPaint::kStroke_Style);
            stroke.setStrokeWidth(1.8f);
            stroke.setStrokeCap(SkPaint::kRound_Cap);
            stroke.setStrokeJoin(SkPaint::kRound_Join);
            stroke.setColor(SK_ColorWHITE);
            c.drawPath(check.detach(), stroke);
        }
        else
        {
            p.setStyle(SkPaint::kStroke_Style);
            p.setStrokeWidth(1.5f);
            p.setColor(selected ? SK_ColorWHITE : cal.color);
            c.drawRRect(SkRRect::MakeRectXY(box.makeInset(0.75f, 0.75f), 3.f, 3.f), p);
        }

        Theme::DrawText(c, Theme::Elide(cal.name, nameFont, row.right() - 43.f - 6.f), 43.f, Theme::CenterBaseline(nameFont, row.top(), row.height()),
                        nameFont, selected ? SK_ColorWHITE : colors.sidebarLabel);
    }
}

void CalendarList::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    CalView::pointerButtonEvent(e);

    if (!e.pressed)
        return;

    const SkPoint p { pointerPos() };
    const auto index { rowAt(p) };

    if (!index)
        return;

    const std::string id { App::Data().calendars[*index].id };

    if (e.button == BTN_RIGHT)
    {
        select(id);

        if (onContextMenu)
            onContextMenu(id, e);
        return;
    }

    if (e.button != BTN_LEFT)
        return;

    const bool twice { doubleClick() };

    // The box: shows or hides its events
    if (p.x() >= 14.f && p.x() <= 40.f)
    {
        App::EditQuietly([id](Store &store){
            if (Calendar *cal { store.calendar(id) })
                cal->visible = !cal->visible;
        });
        return;
    }

    select(id);

    if (twice && onRename)
        onRename(id);
}

/* ------------------------------------------ HeaderBar ------------------------------------------ */

SkRect HeaderBar::buttonRect(int index) const noexcept
{
    const float right { size().width() - 12.f };
    const float y { 16.f };

    switch (index)
    {
    case 2:  return SkRect::MakeXYWH(right - 24.f, y, 24.f, 22.f);
    case 1:  return SkRect::MakeXYWH(right - 24.f - 4.f - 62.f, y, 62.f, 22.f);
    default: return SkRect::MakeXYWH(right - 24.f - 4.f - 62.f - 4.f - 24.f, y, 24.f, 22.f);
    }
}

void HeaderBar::draw(SkCanvas &c, const SkSize &size)
{
    const auto scheme { colorScheme() };
    const auto &colors { Theme::ColorsOf(scheme) };
    const bool dark { Theme::IsDark(scheme) };
    c.clear(colors.background);
    setOpaque();

    // "December 2026": the month heavy, the year regular
    const Day &date { w.date() };
    const SkFont bold { Theme::Font(30.f, Theme::Weight::Bold) };
    const SkFont regular { Theme::Font(30.f, Theme::Weight::Regular) };
    std::string strong, light;

    switch (w.mode())
    {
    case ViewMode::Year:
        strong = std::to_string(date.y);
        break;
    case ViewMode::Day:
        strong = std::string(MonthName(date.m)) + " " + std::to_string(date.d) + ",";
        light = " " + std::to_string(date.y);
        break;
    default:
        strong = MonthName(date.m);
        light = " " + std::to_string(date.y);
        break;
    }

    const float baseline { 38.f };
    const float x { 17.f + Theme::DrawText(c, strong, 17.f, baseline, bold, colors.label) };

    if (!light.empty())
        Theme::DrawText(c, light, x, baseline, regular, colors.label);

    // ‹ Today ›: separate rounded bezels
    const SkFont font { Theme::Font(13.f) };

    for (int i = 0; i < 3; i++)
    {
        const SkRect r { buttonRect(i) };
        SkColor fill { dark ? 0xFF4A4A4A : 0xFFFFFFFF };

        if (m_pressed == i)
            fill = dark ? 0xFF5E5E5E : 0xFFE2E2E2;
        else if (m_hover == i)
            fill = dark ? 0xFF555555 : 0xFFF5F5F5;

        SkPaint shadow;
        shadow.setAntiAlias(true);
        shadow.setColor(dark ? 0x40000000 : 0x26000000);
        c.drawRRect(SkRRect::MakeRectXY(r.makeOffset(0.f, 0.5f), 5.5f, 5.5f), shadow);
        Theme::FillRRect(c, r, 5.f, fill);

        SkPaint border;
        border.setAntiAlias(true);
        border.setStyle(SkPaint::kStroke_Style);
        border.setStrokeWidth(0.5f);
        border.setColor(dark ? 0x30FFFFFF : 0x30000000);
        c.drawRRect(SkRRect::MakeRectXY(r.makeInset(0.25f, 0.25f), 5.f, 5.f), border);

        if (i == 1)
            Theme::DrawText(c, "Today", r.centerX(), Theme::CenterBaseline(font, r.top(), r.height()), font, colors.label, Theme::Align::Center);
        else
            Chevron(c, r.centerX(), r.centerY(), 4.5f, i == 2, colors.label);
    }
}

void HeaderBar::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    CalView::pointerButtonEvent(e);

    if (e.button != BTN_LEFT)
        return;

    const SkPoint p { pointerPos() };
    int at { -1 };

    for (int i = 0; i < 3; i++)
        if (buttonRect(i).contains(p.x(), p.y()))
            at = i;

    if (e.pressed)
    {
        m_pressed = at;
        redraw();
        return;
    }

    const int pressed { m_pressed };
    m_pressed = -1;
    redraw();

    if (pressed != at || at < 0)
        return;

    if (at == 1)
        w.goToToday();
    else
        w.step(at == 0 ? -1 : 1);
}

void HeaderBar::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    CalView::pointerMoveEvent(e);
    const SkPoint p { pointerPos() };
    int at { -1 };

    for (int i = 0; i < 3; i++)
        if (buttonRect(i).contains(p.x(), p.y()))
            at = i;

    if (at != m_hover)
    {
        m_hover = at;
        redraw();
    }
}

void HeaderBar::pointerLeaveEvent(const CZPointerLeaveEvent &e)
{
    CalView::pointerLeaveEvent(e);
    m_hover = -1;
    redraw();
}

/* ----------------------------------------- DayInspector ----------------------------------------- */

void DayInspector::draw(SkCanvas &c, const SkSize &size)
{
    const auto scheme { colorScheme() };
    const auto &colors { Theme::ColorsOf(scheme) };
    const Store &store { App::Data() };
    m_hits.clear();
    c.clear(Theme::IsDark(scheme) ? 0xFF2A2A2A : 0xFFF2F2F2);
    setOpaque();
    Theme::Line(c, 0.5f, 0.f, 0.5f, size.height(), colors.grid);

    const float pad { 20.f };
    const float width { size.width() - pad * 2.f };
    const auto selected { w.resolve(w.selection()) };

    if (selected && DayOf(selected->start) == w.date())
    {
        // The selected event's details
        const Event &e { *selected->event };
        const Calendar *cal { store.calendar(e.calendar) };
        float y { 36.f };
        const SkFont titleFont { Theme::Font(19.f, Theme::Weight::Semibold) };
        const SkFont font { Theme::Font(13.f) };
        const SkFont small { Theme::Font(12.f) };

        Theme::DrawText(c, Theme::Elide(e.title.empty() ? "New Event" : e.title, titleFont, width), pad, y, titleFont, colors.label);
        y += 24.f;

        if (cal)
        {
            Theme::FillCircle(c, pad + 5.f, y - 4.f, 5.f, cal->color);
            Theme::DrawText(c, Theme::Elide(cal->name, small, width - 16.f), pad + 16.f, y, small, colors.secondary);
            y += 24.f;
        }

        if (!e.location.empty())
        {
            Theme::DrawText(c, Theme::Elide(e.location, font, width), pad, y, font, colors.label);
            y += 22.f;
        }

        Theme::Line(c, pad, y - 8.f, size.width() - pad, y - 8.f, colors.grid);
        y += 10.f;

        std::string when { FormatDate(DayOf(selected->start)) };

        if (e.allDay)
            when += e.days() > 1 ? " to " + FormatDate(DayOf(selected->end - 1)) : "  all-day";
        else
            when += "  " + FormatTime(selected->start) + " to " + FormatTime(selected->end);

        Theme::DrawText(c, Theme::Elide(when, font, width), pad, y, font, colors.label);
        y += 20.f;

        if (e.repeat != Repeat::None)
        {
            Theme::DrawText(c, RepeatSummary(e.repeat), pad, y, font, colors.label);
            y += 20.f;
        }

        if (e.alert)
        {
            Theme::DrawText(c, Theme::Elide("Alert " + AlertName(e.alert, e.allDay), font, width), pad, y, font, colors.secondary);
            y += 20.f;
        }

        if (!e.notes.empty())
        {
            Theme::Line(c, pad, y - 6.f, size.width() - pad, y - 6.f, colors.grid);
            y += 12.f;
            size_t start { 0 };

            while (start <= e.notes.size() && y < size.height() - 10.f)
            {
                size_t end { e.notes.find('\n', start) };
                end = end == std::string::npos ? e.notes.size() : end;
                Theme::DrawText(c, Theme::Elide(e.notes.substr(start, end - start), small, width), pad, y, small, colors.secondary);
                y += 17.f;
                start = end + 1;
            }
        }

        return;
    }

    // The month, then the day's events
    const MiniStyle style { std::clamp(width / 7.f, 18.f, 32.f), 22.f, 12.f, 10.f, true, false, false };
    const float x { (size.width() - style.cell * 7.f) * 0.5f };
    const SkFont titleFont { Theme::Font(15.f, Theme::Weight::Semibold) };
    Theme::DrawText(c, std::string(MonthName(w.date().m)) + " " + std::to_string(w.date().y), x + 4.f, 32.f, titleFont, colors.label);
    drawMiniMonth(c, w.date().y, w.date().m, x, 44.f, style);

    float y { 44.f + style.row * 7.f + 26.f };
    const SkFont header { Theme::Font(12.f, Theme::Weight::Semibold) };
    Theme::DrawText(c, FormatLongDate(w.date()), pad, y, header, colors.secondary);
    y += 12.f;

    const auto day { store.occurrences(LocalTime(w.date()), LocalTime(AddDays(w.date(), 1))) };
    const SkFont font { Theme::Font(13.f) };
    const SkFont timeFont { Theme::Font(12.f) };

    if (day.empty())
        Theme::DrawText(c, "No Events", size.width() * 0.5f, y + 30.f, font, colors.tertiary, Theme::Align::Center);

    for (const Occurrence &o : day)
    {
        if (y > size.height() - 30.f)
            break;

        const SkRect r { SkRect::MakeXYWH(pad - 6.f, y + 6.f, width + 12.f, 26.f) };
        const SkColor color { store.colorOf(*o.event) };
        const bool selected { w.selection().is(o) };

        if (selected)
            Theme::FillRRect(c, r, 5.f, Theme::EventFill(color, scheme));

        Theme::FillRRect(c, SkRect::MakeXYWH(r.left() + 6.f, r.top() + 5.f, 3.f, r.height() - 10.f), 1.5f, color);
        const std::string time { o.event->allDay ? "all-day" : FormatShortTime(o.start) };
        const float baseline { Theme::CenterBaseline(font, r.top(), r.height()) };
        Theme::DrawText(c, time, r.right() - 6.f, baseline, timeFont, colors.secondary, Theme::Align::Right);
        Theme::DrawText(c, Theme::Elide(o.event->title.empty() ? "New Event" : o.event->title, font, r.width() - 90.f), r.left() + 16.f, baseline, font, colors.label);
        m_hits.push_back({ r, { o.event->id, o.start } });
        y += 28.f;
    }
}

void DayInspector::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    CalView::pointerButtonEvent(e);

    if (e.button != BTN_LEFT || !e.pressed)
        return;

    const bool twice { doubleClick() };
    const SkPoint p { pointerPos() };

    if (const Hit *hit { hitAt(p) })
    {
        w.select(hit->occurrence);

        if (twice)
            w.openEvent(hit->occurrence, *this, hit->rect);
        return;
    }

    const float width { size().width() - 40.f };
    const MiniStyle style { std::clamp(width / 7.f, 18.f, 32.f), 22.f, 12.f, 10.f, true, false, false };
    const float x { (size().width() - style.cell * 7.f) * 0.5f };

    if (const auto day { miniDayAt(w.date().y, w.date().m, x, 44.f, style, p) })
        w.setDate(*day);
}

/* ----------------------------------------- SearchResults ----------------------------------------- */

static std::string Lower(std::string s) noexcept
{
    for (char &c : s)
        c = char(tolower(static_cast<unsigned char>(c)));
    return s;
}

void SearchResults::setQuery(const std::string &query) noexcept
{
    m_query = query;
    m_scroll = 0.f;
    reload();
}

void SearchResults::reload() noexcept
{
    m_results.clear();
    const std::string q { Lower(m_query) };

    if (!q.empty())
    {
        const Store &store { App::Data() };
        const Time today { LocalTime(w.today()) };
        std::vector<Occurrence> found;

        for (const Event &e : store.events)
        {
            if (Lower(e.title).find(q) == std::string::npos && Lower(e.location).find(q) == std::string::npos &&
                Lower(e.notes).find(q) == std::string::npos)
                continue;

            // Repeating: its next date (or its first, if it ended)
            std::optional<Occurrence> shown;
            ForEachStart(e, today, [&](Time s, Time end){ shown = Occurrence { &e, s, end }; return false; });

            if (!shown)
                shown = Occurrence { &e, e.start, e.end };

            found.push_back(*shown);
        }

        std::sort(found.begin(), found.end(), [](const Occurrence &a, const Occurrence &b){ return a.start < b.start; });

        for (const Occurrence &o : found)
            m_results.push_back({ o.event->id, o.start });
    }

    redraw();
}

void SearchResults::draw(SkCanvas &c, const SkSize &size)
{
    const auto scheme { colorScheme() };
    const auto &colors { Theme::ColorsOf(scheme) };
    const Store &store { App::Data() };
    m_hits.clear();
    c.clear(Theme::IsDark(scheme) ? 0xFF262626 : 0xFFFAFAFA);
    setOpaque();

    const SkFont titleFont { Theme::Font(13.f, Theme::Weight::Semibold) };
    const SkFont font { Theme::Font(12.f) };

    if (m_results.empty())
    {
        Theme::DrawText(c, "No Results", size.width() * 0.5f, 60.f, Theme::Font(14.f), colors.tertiary, Theme::Align::Center);
        return;
    }

    const float maxScroll { std::max(0.f, RowHeight * float(m_results.size()) - size.height() + 8.f) };
    m_scroll = std::clamp(m_scroll, 0.f, maxScroll);

    for (size_t i = 0; i < m_results.size(); i++)
    {
        const float top { 4.f + RowHeight * float(i) - m_scroll };

        if (top > size.height() || top + RowHeight < 0.f)
            continue;

        const auto o { w.resolve(m_results[i]) };

        if (!o)
            continue;

        const SkRect r { SkRect::MakeXYWH(8.f, top, size.width() - 16.f, RowHeight - 4.f) };
        const SkColor color { store.colorOf(*o->event) };
        const bool selected { w.selection().is(*o) };

        if (selected)
            Theme::FillRRect(c, r, 6.f, colors.accent);

        Theme::FillRRect(c, SkRect::MakeXYWH(r.left() + 8.f, r.top() + 9.f, 3.f, r.height() - 18.f), 1.5f, color);
        const SkColor text { selected ? SK_ColorWHITE : colors.label };
        const SkColor detail { selected ? 0xDDFFFFFF : colors.secondary };
        Theme::DrawText(c, Theme::Elide(o->event->title.empty() ? "New Event" : o->event->title, titleFont, r.width() - 30.f), r.left() + 20.f, r.top() + 19.f, titleFont, text);

        std::string when { FormatDate(DayOf(o->start)) };

        if (!o->event->allDay)
            when += "  " + FormatShortTime(o->start);

        if (!o->event->location.empty())
            when += "  ·  " + o->event->location;

        Theme::DrawText(c, Theme::Elide(when, font, r.width() - 30.f), r.left() + 20.f, r.top() + 37.f, font, detail);

        if (!selected && i + 1 < m_results.size())
            Theme::Line(c, r.left() + 20.f, r.bottom() + 1.5f, r.right(), r.bottom() + 1.5f, colors.grid);

        m_hits.push_back({ r, m_results[i] });
    }
}

void SearchResults::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    CalView::pointerButtonEvent(e);

    if (e.button != BTN_LEFT || !e.pressed)
        return;

    const bool twice { doubleClick() };

    if (const Hit *hit { hitAt(pointerPos()) })
    {
        const Selection sel { hit->occurrence };
        const SkRect rect { hit->rect };

        // Its date shown, it selected
        if (const auto o { w.resolve(sel) })
            w.setDate(DayOf(o->start));

        w.select(sel);

        if (twice)
            w.openEvent(sel, *this, rect);
    }
}

void SearchResults::pointerScrollEvent(const CZPointerScrollEvent &e)
{
    CalView::pointerScrollEvent(e);
    m_scroll += e.axesDiscrete.y() != 0 ? float(e.axesDiscrete.y()) * RowHeight : e.axes.y();
    redraw();
}

}
