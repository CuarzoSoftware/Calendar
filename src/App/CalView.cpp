#include <App/Views.h>
#include <App/CalendarWindow.h>
#include <App/App.h>
#include <App/Theme.h>
#include <map>

using namespace CZ;

namespace CL
{

CalView::CalView(CalendarWindow &window, AKNode *parent) noexcept : AKCanvas(parent), w(window) {}

const CalView::Hit *CalView::hitAt(const SkPoint &p) const noexcept
{
    // Last drawn on top
    for (auto it = m_hits.rbegin(); it != m_hits.rend(); ++it)
        if (it->rect.contains(p.x(), p.y()))
            return &*it;

    return nullptr;
}

void CalView::drawMiniMonth(SkCanvas &c, int y, int m, float x, float top, const MiniStyle &s) noexcept
{
    const auto &colors { Theme::ColorsOf(colorScheme()) };
    const int first { App::FirstWeekDay() };
    const SkFont letterFont { Theme::Font(s.letterSize, Theme::Weight::Medium) };
    const SkFont digitFont { Theme::Font(s.digitSize, Theme::Weight::Regular) };
    const SkFont todayFont { Theme::Font(s.digitSize, Theme::Weight::Bold) };

    if (s.letters)
    {
        for (int i = 0; i < 7; i++)
            Theme::DrawText(c, WeekDayLetter(first + i), x + s.cell * (float(i) + 0.5f), Theme::CenterBaseline(letterFont, top, s.row),
                            letterFont, colors.secondary, Theme::Align::Center);
        top += s.row;
    }

    const Day start { WeekStart({ y, m, 1 }, first) };
    const auto [shownFrom, shownTo] { w.shownRange() };
    const int64_t bandFrom { DayNumber(shownFrom) }, bandTo { DayNumber(shownTo) };

    // Events per day (year view)
    std::map<int64_t, int> counts;

    if (s.heat)
    {
        const Day monthFirst { y, m, 1 };
        const Day monthEnd { AddMonths(monthFirst, 1) };

        for (const Occurrence &o : App::Data().occurrences(LocalTime(monthFirst), LocalTime(monthEnd)))
        {
            const int64_t a { std::max(DayNumber(DayOf(o.start)), DayNumber(monthFirst)) };
            const int64_t b { std::min(DayNumber(DayOf(std::max(o.start, o.end - 1))), DayNumber(monthEnd) - 1) };

            for (int64_t d = a; d <= b; d++)
                counts[d]++;
        }
    }

    const float radius { std::min(s.cell, s.row) * 0.5f - 0.5f };

    for (int row = 0; row < 6; row++)
    {
        const float rowTop { top + s.row * float(row) };
        const int64_t rowFirst { DayNumber(start) + row * 7 };

        // The days the main view shows: a band behind them
        if (s.band)
        {
            const int64_t a { std::max(rowFirst, bandFrom) }, b { std::min(rowFirst + 7, bandTo) };

            if (a < b)
                Theme::FillRRect(c, SkRect::MakeLTRB(x + s.cell * float(a - rowFirst) + 1.f, rowTop + 0.5f,
                                                     x + s.cell * float(b - rowFirst) - 1.f, rowTop + s.row - 0.5f), s.row * 0.5f, colors.rangeBand);
        }

        for (int col = 0; col < 7; col++)
        {
            const Day day { FromDayNumber(rowFirst + col) };
            const bool inMonth { day.m == m };

            if (!inMonth && s.heat)
                continue; // The year view shows the month's days only

            const float cx { x + s.cell * (float(col) + 0.5f) };
            const float cy { rowTop + s.row * 0.5f };
            const std::string digits { std::to_string(day.d) };
            SkColor color { inMonth ? colors.label : colors.tertiary };

            if (day == w.today())
            {
                Theme::FillCircle(c, cx, cy, radius, colors.red);
                Theme::DrawText(c, digits, cx, Theme::CenterBaseline(todayFont, rowTop, s.row), todayFont, SK_ColorWHITE, Theme::Align::Center);
                continue;
            }

            if (s.heat)
                if (const auto it { counts.find(DayNumber(day)) }; it != counts.end())
                {
                    const int level { it->second >= 4 ? 2 : it->second >= 2 ? 1 : 0 };
                    Theme::FillCircle(c, cx, cy, radius, colors.yearHeat[level]);
                    color = Theme::IsDark(colorScheme()) ? SK_ColorWHITE : colors.label;
                }

            if (!s.heat && day == w.date() && inMonth)
                Theme::FillCircle(c, cx, cy, radius, Theme::IsDark(colorScheme()) ? 0x40FFFFFF : 0x22000000);

            Theme::DrawText(c, digits, cx, Theme::CenterBaseline(digitFont, rowTop, s.row), digitFont, color, Theme::Align::Center);
        }
    }
}

std::optional<Day> CalView::miniDayAt(int y, int m, float x, float top, const MiniStyle &s, const SkPoint &p) const noexcept
{
    if (s.letters)
        top += s.row;

    if (p.x() < x || p.x() >= x + s.cell * 7.f || p.y() < top || p.y() >= top + s.row * 6.f)
        return std::nullopt;

    const int col { int((p.x() - x) / s.cell) };
    const int row { int((p.y() - top) / s.row) };
    const Day day { AddDays(WeekStart({ y, m, 1 }, App::FirstWeekDay()), row * 7 + col) };

    if (s.heat && day.m != m)
        return std::nullopt;

    return day;
}

}
