#ifndef CL_VIEWS_H
#define CL_VIEWS_H

#include <Model/Store.h>
#include <CZ/AK/Nodes/AKCanvas.h>
#include <CZ/Core/CZTimer.h>
#include <chrono>
#include <map>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace CL
{

class CalendarWindow;

enum class ViewMode { Day, Week, Month, Year };

/// The occurrence selected (an event, on one of its dates).
struct Selection
{
    std::string event;
    Time start { 0 };
    bool operator==(const Selection &) const noexcept = default;
    explicit operator bool() const noexcept { return !event.empty(); }
    bool is(const Occurrence &o) const noexcept { return o.event && o.event->id == event && o.start == start; }
};

/**
 * A view of the calendar drawn with Skia (see AKCanvas), of the window's date and selection.
 * Clicks select, double clicks open (or make) events, drags move them: through the window.
 */
class CalView : public CZ::AKCanvas
{
public:
    CalView(CalendarWindow &window, CZ::AKNode *parent) noexcept;

    /// The data, the date or the selection changed.
    virtual void reload() noexcept { redraw(); }

    /// Where @p occurrence was last drawn (its first piece), if it was.
    std::optional<SkRect> rectOf(const Selection &occurrence) const noexcept
    {
        for (const Hit &hit : m_hits)
            if (hit.occurrence == occurrence)
                return hit.rect;
        return std::nullopt;
    }

protected:
    CalendarWindow &w;

    /// Clicked a place where something is (an event, a "more" line...), laid out by draw().
    struct Hit
    {
        SkRect rect;
        Selection occurrence; // Resolved when used (the data may have changed since it was drawn)
    };

    const Hit *hitAt(const SkPoint &p) const noexcept;
    std::vector<Hit> m_hits;

    /// Draws a mini month (sidebar, year view): its days from @p top, @p cell wide and @p row tall.
    struct MiniStyle
    {
        float cell, row, digitSize, letterSize;
        bool letters { true };
        bool heat { false };    ///< Days with events colored (year view)
        bool band { false };    ///< The days the main view shows, shaded (sidebar)
    };
    void drawMiniMonth(SkCanvas &c, int y, int m, float x, float top, const MiniStyle &style) noexcept;

    /// The day of a mini month drawn at @p x, @p top under @p p (if any).
    std::optional<Day> miniDayAt(int y, int m, float x, float top, const MiniStyle &style, const SkPoint &p) const noexcept;
};

/// Month: six weeks of days, with their events (macOS's Month view).
class MonthView final : public CalView
{
public:
    using CalView::CalView;
    void reload() noexcept override;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;
    void pointerScrollEvent(const CZ::CZPointerScrollEvent &e) override;

private:
    static constexpr float HeaderHeight { 28.f }, LineHeight { 18.f }, DayLabelHeight { 26.f };
    Day firstDay() const noexcept;
    std::optional<Day> dayAt(const SkPoint &p) const noexcept;
    std::vector<std::pair<SkRect, Day>> m_more; // "N more…" lines

    // Dragging an event to another day
    Selection m_dragging;
    std::optional<Day> m_dragFrom, m_dragTo;
    SkPoint m_pressPos {};
    bool m_dragged { false };
    float m_scroll { 0.f };
};

/// Week or Day: the hours of a few days, with their events (macOS's Week and Day views).
class WeekView final : public CalView
{
public:
    WeekView(CalendarWindow &window, int days, CZ::AKNode *parent) noexcept;
    void reload() noexcept override;

    /// Scrolls to show @p minute (of the day) near the top.
    void scrollToMinute(int minute) noexcept;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;
    void pointerScrollEvent(const CZ::CZPointerScrollEvent &e) override;
    void layoutEvent(const CZ::CZLayoutEvent &e) override;

private:
    static constexpr float Gutter { 60.f }, HeaderHeight { 32.f }, LaneHeight { 20.f };
    int m_days;
    Day firstDay() const noexcept;
    float hourHeight() const noexcept;
    float gridTop() const noexcept;     // Below the all-day strip
    float columnWidth() const noexcept;
    float allDayHeight() const noexcept;
    int allDayLanes() const noexcept;

    /// The time at @p p (snapped to 15 minutes) and its day.
    std::optional<std::pair<Day, int>> slotAt(const SkPoint &p) const noexcept;
    std::optional<Day> allDayAt(const SkPoint &p) const noexcept;

    float m_scrollY { -1.f };   // -1: not placed yet (8 AM, or the current time)
    int m_lanes { 1 };          // Of the all-day strip (computed by draw())

    enum class Drag { None, Create, Move, Resize, MoveAllDay };
    Drag m_drag { Drag::None };
    Selection m_dragOcc;
    Time m_dragOccStart { 0 }, m_dragOccEnd { 0 };
    SkPoint m_pressPos {};
    Day m_pressDay {}, m_dragDay {};
    int m_pressMinute { 0 }, m_dragMinute { 0 }, m_grabOffset { 0 };
    bool m_dragged { false };
};

/// Year: twelve months (macOS's Year view), days with events tinted.
class YearView final : public CalView
{
public:
    using CalView::CalView;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerScrollEvent(const CZ::CZPointerScrollEvent &e) override;

private:
    struct Placed { int m; float x, top; SkRect title; };
    std::vector<Placed> m_months;
    MiniStyle m_style {};
    float m_scroll { 0.f };
};

/// The month at the bottom of the sidebar: its days pick the date.
class MiniMonth final : public CalView
{
public:
    MiniMonth(CalendarWindow &window, CZ::AKNode *parent) noexcept;
    void reload() noexcept override;
    static constexpr float Height { 156.f };

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;

private:
    MiniStyle style() const noexcept;
    float left() const noexcept;
    int m_y { 2026 }, m_m { 1 };    // Shown (follows the date, the arrows browse)
    Day m_followed {};
};

/**
 * The calendars, in the sidebar: their boxes show or hide their events, and dragging them orders
 * them or moves them to another account. The ones being synced have a spinner.
 */
class CalendarList final : public CalView
{
public:
    CalendarList(CalendarWindow &window, CZ::AKNode *parent) noexcept;
    void reload() noexcept override;

    /// The calendar selected (new events go to it).
    const std::string &selected() const noexcept { return m_selected; }
    void select(const std::string &id) noexcept;

    /// Where the row of calendar @p index is (to edit its name over it).
    SkRect rowRect(size_t index) const noexcept;
    static constexpr float RowHeight { 28.f }, Top { 30.f };

    std::function<void(const std::string &id, const CZ::CZPointerButtonEvent &e)> onContextMenu;
    std::function<void(const std::string &id)> onRename;

    /// Dropped in @p account (empty: this computer), before its calendar @p before (empty: after the last).
    std::function<void(const std::string &id, const std::string &account, const std::string &before)> onMove;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;
    void pointerScrollEvent(const CZ::CZPointerScrollEvent &e) override;

private:
    std::optional<size_t> rowAt(const SkPoint &p) const noexcept;

    /// Top of the row of calendar @p index (not scrolled). Each account's follow a header.
    float rowTop(size_t index) const noexcept;
    std::string m_selected;
    float m_scroll { 0.f };

    void drawRow(SkCanvas &c, const Calendar &cal, const SkRect &row, bool selected) noexcept;

    /* Dragging */

    /// Where it'd go: before the calendar at @p index (or after the last one of @p account).
    struct Drop { std::string account; size_t index; };
    std::optional<Drop> dropAt(const SkPoint &p) const noexcept;
    void endDrag() noexcept;

    std::string m_pressed;      // The calendar pressed
    SkPoint m_pressPos {};
    bool m_dragging { false };
    CZ::CZTimer m_dragScroll;   // While it's over the top or bottom

    /* Spinners */

    using Clock = std::chrono::steady_clock;
    struct Spin { Clock::time_point since, last; };
    static constexpr std::chrono::milliseconds SpinDelay { 250 }, SpinMin { 900 };

    void updateSpins() noexcept;
    bool spinning(const std::string &id) const noexcept;
    std::map<std::string, Spin> m_spins; // Shown after SpinDelay, until SpinMin at least (no blinks)
    int m_spinStep { 0 };
    CZ::CZTimer m_spinTimer;
};

/// The title over the views ("December 2026") and ‹ Today › at its right.
class HeaderBar final : public CalView
{
public:
    using CalView::CalView;
    static constexpr float Height { 54.f };

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;
    void pointerLeaveEvent(const CZ::CZPointerLeaveEvent &e) override;

private:
    SkRect buttonRect(int index) const noexcept; // 0: ‹, 1: Today, 2: ›
    int m_hover { -1 }, m_pressed { -1 };
};

/// At the right of the Day view: the selected event's details, or the day's events.
class DayInspector final : public CalView
{
public:
    using CalView::CalView;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
};

/// The events found by the search field, at the right of the views.
class SearchResults final : public CalView
{
public:
    using CalView::CalView;
    void setQuery(const std::string &query) noexcept;
    const std::string &query() const noexcept { return m_query; }
    void reload() noexcept override;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerScrollEvent(const CZ::CZPointerScrollEvent &e) override;

private:
    static constexpr float RowHeight { 52.f };
    std::string m_query;
    std::vector<Selection> m_results;
    float m_scroll { 0.f };
};

}

#endif // CL_VIEWS_H
