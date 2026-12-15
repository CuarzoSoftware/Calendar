#ifndef CL_INFOPOPOVER_H
#define CL_INFOPOPOVER_H

#include <App/Views.h>
#include <CZ/Marco/Roles/MPopover.h>
#include <CZ/Marco/Nodes/MPopUpButton.h>
#include <CZ/AK/Nodes/AKCheckBox.h>
#include <CZ/AK/Nodes/AKContainer.h>
#include <CZ/AK/Nodes/AKCoreTextEditor.h>
#include <CZ/AK/Nodes/AKRoundSolidColor.h>
#include <CZ/AK/Nodes/AKScroll.h>
#include <CZ/AK/Nodes/AKSolidColor.h>
#include <CZ/AK/Nodes/AKText.h>
#include <CZ/AK/Nodes/AKTextInput.h>
#include <CZ/AK/AKTheme.h>
#include <functional>
#include <memory>
#include <vector>

namespace CL
{

/// A borderless text field with a placeholder (the popover's title, location and notes).
class PlainField final : public CZ::AKContainer
{
public:
    PlainField(const std::string &placeholder, float fontSize, CZ::AKNode *parent = nullptr) noexcept;
    CZ::AKCoreTextEditor editor { "", this };
    CZ::AKText placeholder { "", this };
    void setText(const std::string &text) noexcept;
    const std::string &text() const noexcept { return editor.text(); }

protected:
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
};

/// A row of the popover that's clicked (its date summary: shows the fields).
class ClickableRow final : public CZ::AKContainer
{
public:
    using AKContainer::AKContainer;
    std::function<void()> onClick;

protected:
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
};

/**
 * @brief The Info popover of an event (macOS Calendar's): its title and calendar, location, dates
 *        (all-day, starts, ends, repeat, end repeat, alert) and notes.
 *
 * Edits are applied when it closes (one undo step). For a repeating event, the window asks
 * whether they're for that date only or every one (CalendarWindow::changeOccurrence()).
 */
/// A scroll view that leaves the keys alone (AKScroll scrolls with the arrows, which the fields use)
class FieldsScroll final : public CZ::AKScroll
{
public:
    using AKScroll::AKScroll;
protected:
    bool eventFilter(const CZ::CZEvent &event, CZ::CZObject &target) noexcept override;
};

class InfoPopover final : public CZ::MPopover
{
public:
    InfoPopover(CalendarWindow &window, const Occurrence &occurrence, bool editTitle) noexcept;
    ~InfoPopover() noexcept;

    /// Opens it beside @p rect (window coordinates).
    /// Opens it beside @p rect, grabbing the keyboard with the latest input event if @p grab
    /// (not when opened for another app, e.g. a notification clicked: the compositor would refuse
    /// the grab, closing it).
    void open(CZ::MToplevel &window, const SkIRect &rect, bool grab = true) noexcept;

    /// Applies what was edited (once).
    void commit() noexcept;

    const Selection &occurrence() const noexcept { return m_occurrence; }

private:
    void fill() noexcept;
    void updateSummary() noexcept;
    void updateEndDate() noexcept;
    void updateAlertChoices() noexcept;
    void setExpanded(bool expanded) noexcept;
    void onUpdate() noexcept override;
    CZ::AKContainer &fieldRow(const std::string &label) noexcept;
    template <class T, class... Args>
    T &make(Args&&... args) noexcept
    {
        auto node { std::make_unique<T>(std::forward<Args>(args)...) };
        T &ref { *node };
        m_nodes.emplace_back(std::move(node));
        return ref;
    }

    CalendarWindow &w;
    Selection m_occurrence;
    Event m_original;   // As it was, with the occurrence's times
    bool m_committed { false }, m_expanded { false };
    bool m_readOnly { false };  // Of a calendar whose events can't be changed
    int64_t m_span { 0 };       // Days a timed event ends after it starts (made elsewhere: here they end the same day)
    std::vector<std::unique_ptr<CZ::AKNode>> m_nodes;
    std::vector<std::string> m_calendarIds;

    // Everything scrolls if the compositor makes it shorter than its content (taller than the screen)
    FieldsScroll scroll { &content };
    CZ::AKContainer body { YGFlexDirectionColumn, false, &scroll };

    CZ::AKContainer titleRow { YGFlexDirectionRow, false, &body };
    PlainField title { "New Event", 20.f, &titleRow };
    CZ::MPopUpButton calendar { {}, &titleRow };
    PlainField location { "Add Location", 13.f, &body };
    CZ::AKSolidColor line1 { CZ::AKTheme::Separator, &body };

    ClickableRow summary { YGFlexDirectionColumn, false, &body };
    CZ::AKText summaryDate { "", &summary };
    CZ::AKText summaryMore { "", &summary };

    CZ::AKRoundSolidColor fields { 0x1A808080, CZ::CZBorderRadius::Make(6), &body };
    CZ::AKCheckBox allDay { "", false };
    CZ::AKTextInput startDate { "dd-mm-yyyy" }, startTime { "9:00 AM" }, endDate { "dd-mm-yyyy" }, endTime { "10:00 AM" };
    CZ::MPopUpButton repeat { { "None", "Every Day", "Every Week", "Every Month", "Every Year" } };
    CZ::MPopUpButton endRepeat { { "Never", "On Date" } };
    CZ::AKTextInput endRepeatDate { "dd-mm-yyyy" };
    CZ::MPopUpButton alert { {} };
    CZ::AKContainer *startTimeRow { nullptr }, *endRepeatRow { nullptr };
    std::vector<int> m_alertMinutes; // Of alert's items (after "None")

    CZ::AKSolidColor line2 { CZ::AKTheme::Separator, &body };
    PlainField notes { "Add Notes", 13.f, &body };
};

}

#endif // CL_INFOPOPOVER_H
