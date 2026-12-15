#include <App/InfoPopover.h>
#include <App/CalendarWindow.h>
#include <App/App.h>
#include <CZ/AK/AKTheme.h>
#include <CZ/AK/AKApp.h>
#include <CZ/AK/Input/AKPointer.h>
#include <CZ/AK/Input/AKKeyboard.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/Core/Events/CZKeyboardKeyEvent.h>
#include <linux/input-event-codes.h>

using namespace CZ;

namespace CL
{

/* ----------------------------------------- PlainField ----------------------------------------- */

PlainField::PlainField(const std::string &placeholderText, float fontSize, AKNode *parent) noexcept : AKContainer(YGFlexDirectionRow, false, parent)
{
    layout().setFlexShrink(1.f);
    editor.setEditable(true);
    editor.setFontSize(fontSize);
    editor.setTextColor(AKTheme::Label);
    editor.layout().setFlex(1.f);
    editor.layout().setMinWidth(4.f);

    placeholder.setText(placeholderText);
    placeholder.setFontSize(fontSize);
    placeholder.setTextColor(AKTheme::TertiaryLabel);
    placeholder.layout().setPositionType(YGPositionTypeAbsolute);
    placeholder.layout().setPosition(YGEdgeLeft, 0.f);
    placeholder.layout().setPosition(YGEdgeTop, 0.f);
    const SkRegion empty;
    placeholder.setInputRegion(&empty);

    editor.onTextChanged.subscribe(this, [this]{ placeholder.setVisible(editor.text().empty()); });
}

void PlainField::setText(const std::string &text) noexcept
{
    editor.setText(text);
    placeholder.setVisible(text.empty());
}

void PlainField::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKContainer::pointerButtonEvent(e);

    if (e.pressed && e.button == BTN_LEFT)
        editor.setKeyboardFocus(true);
}

void ClickableRow::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKContainer::pointerButtonEvent(e);

    if (!e.pressed && e.button == BTN_LEFT && onClick)
        onClick();
}

/* ----------------------------------------- InfoPopover ----------------------------------------- */

static constexpr float Width { 320.f };

InfoPopover::InfoPopover(CalendarWindow &window, const Occurrence &o, bool editTitle) noexcept :
    w(window),
    m_occurrence { o.event->id, o.start },
    m_original(*o.event)
{
    // The event as it is on this date
    m_original.start = o.start;
    m_original.end = o.end;
    m_readOnly = !App::Data().editable(m_original);
    m_span = m_original.allDay ? 0 : DayNumber(DayOf(m_original.end)) - DayNumber(DayOf(m_original.start));

    // The rows in a scroll view, which is as tall as they are (see onUpdate()) but may shrink: the
    // compositor makes the popover shorter if it'd go past the screen (ResizeY, see open())
    content.layout().setWidth(Width);
    content.layout().setPadding(YGEdgeAll, 0.f);
    content.layout().setFlexShrink(1.f);
    content.layout().setMinHeight(0.f);
    scroll.layout().setFlexGrow(0.f);
    scroll.layout().setFlexShrink(1.f);
    scroll.layout().setMinHeight(0.f);
    body.layout().setWidthPercent(100.f);
    body.layout().setFlexShrink(0.f);
    body.layout().setGap(YGGutterRow, 8.f);
    body.layout().setPadding(YGEdgeHorizontal, 6.f);
    body.layout().setPadding(YGEdgeVertical, 4.f);

    titleRow.layout().setAlignItems(YGAlignCenter);
    titleRow.layout().setGap(YGGutterColumn, 8.f);
    title.layout().setFlex(1.f);
    title.editor.setFontStyle(SkFontStyle(SkFontStyle::kMedium_Weight, SkFontStyle::kNormal_Width, SkFontStyle::kUpright_Slant));
    calendar.layout().setFlexShrink(0.f);
    calendar.layout().setMaxWidth(120.f);

    for (AKNode *line : { static_cast<AKNode*>(&line1), static_cast<AKNode*>(&line2) })
    {
        line->layout().setHeight(1.f);
        line->layout().setMargin(YGEdgeHorizontal, -6.f);
    }

    // The dates: a summary until clicked, then the fields
    summary.layout().setGap(YGGutterRow, 3.f);
    summaryDate.setFontSize(13.f);
    summaryDate.setTextColor(AKTheme::Label);
    summaryMore.setFontSize(13.f);
    summaryMore.setTextColor(AKTheme::Label);
    const SkRegion empty;
    summaryDate.setInputRegion(&empty);
    summaryMore.setInputRegion(&empty);
    summary.onClick = [this]{ setExpanded(true); };

    fields.layout().setFlexDirection(YGFlexDirectionColumn);
    fields.layout().setPadding(YGEdgeAll, 10.f);
    fields.layout().setGap(YGGutterRow, 6.f);
    fields.layout().setMargin(YGEdgeHorizontal, -6.f);

    allDay.setParent(&fieldRow("all-day:"));

    auto &starts { fieldRow("starts:") };
    startDate.setParent(&starts);
    startTime.setParent(&starts);
    startTimeRow = &starts;

    auto &ends { fieldRow("ends:") };
    endDate.setParent(&ends);
    endTime.setParent(&ends);

    for (AKTextInput *input : { &startDate, &endDate, &endRepeatDate })
        input->layout().setWidth(96.f);

    for (AKTextInput *input : { &startTime, &endTime })
        input->layout().setWidth(82.f);

    repeat.setParent(&fieldRow("repeat:"));
    endRepeatRow = &fieldRow("end repeat:");
    endRepeat.setParent(endRepeatRow);
    endRepeatDate.setParent(endRepeatRow);
    alert.setParent(&fieldRow("alert:"));

    notes.editor.setMultiline(true);
    notes.editor.setWrapWidth(Width - 12.f);
    notes.editor.setMaxLines(8);

    /* Changes */

    allDay.onToggled.subscribe(this, [this](bool on){
        startTime.setVisible(!on);
        endTime.setVisible(!on);
        updateEndDate();
        updateAlertChoices();
        updateSummary();
    });

    repeat.onSelected.subscribe(this, [this](size_t){
        endRepeatRow->setVisible(repeat.selectedIndex() != 0);
        updateSummary();
    });

    endRepeat.onSelected.subscribe(this, [this](size_t index){
        endRepeatDate.setVisible(index == 1);

        if (index == 1 && endRepeatDate.text().empty())
            endRepeatDate.setText(FormatNumericDate(AddMonths(DayOf(m_original.start), 1)));
    });

    alert.onSelected.subscribe(this, [this](size_t){ updateSummary(); });

    // A start moved: the end keeps the length
    const auto startChanged { [this]{
        const auto day { ParseDate(startDate.text()) };
        const auto minute { ParseTime(startTime.text()) };

        if (!day || (!allDay.checked() && !minute))
            return;

        const Time length { m_original.end - m_original.start };
        const Time start { allDay.checked() ? LocalTime(*day) : LocalTime(*day, *minute) };

        if (allDay.checked())
            endDate.setText(FormatNumericDate(AddDays(*day, m_original.days() - 1)));
        else
        {
            // The same day (11:59 PM at the latest), unless it already ended on another
            const Time end { m_span > 0 ? start + length : std::min(start + length, LocalTime(*day, 24 * 60 - 1)) };
            m_span = DayNumber(DayOf(end)) - DayNumber(*day);
            endDate.setText(FormatNumericDate(DayOf(end)));
            endTime.setText(FormatTime(end));
        }

        updateSummary();
    } };

    startDate.onSubmit.subscribe(this, [startChanged](const std::string &){ startChanged(); });
    startTime.onSubmit.subscribe(this, [startChanged](const std::string &){ startChanged(); });
    endDate.onSubmit.subscribe(this, [this](const std::string &){ updateSummary(); });
    endTime.onSubmit.subscribe(this, [this](const std::string &){ updateSummary(); });

    // Enter in the title (or the location): done
    title.editor.onSubmit.subscribe(this, [this]{ w.later([this]{ setMapped(false); }); });
    location.editor.onSubmit.subscribe(this, [this]{ w.later([this]{ setMapped(false); }); });

    fill();
    setExpanded(editTitle);

    // Shown only
    if (m_readOnly)
    {
        for (PlainField *field : { &title, &location, &notes })
        {
            field->setInputRegion(&empty);
            field->editor.setInputRegion(&empty);
        }

        for (AKTextInput *input : { &startDate, &startTime, &endDate, &endTime, &endRepeatDate })
        {
            input->setInputRegion(&empty);
            input->editor.setInputRegion(&empty);
        }

        for (AKPopUpButton *button : std::initializer_list<AKPopUpButton*>{ &calendar, &repeat, &endRepeat, &alert })
            button->setEnabled(false);

        allDay.setEnabled(false);
    }

    if (editTitle)
        w.later([this]{
            title.editor.setKeyboardFocus(true);
            title.editor.selectAll();
        });
}

InfoPopover::~InfoPopover() noexcept
{
    m_nodes.clear();
}

AKContainer &InfoPopover::fieldRow(const std::string &label) noexcept
{
    auto &row { make<AKContainer>(YGFlexDirectionRow, false, &fields) };
    row.layout().setAlignItems(YGAlignCenter);
    row.layout().setGap(YGGutterColumn, 6.f);
    row.layout().setMinHeight(24.f);

    // Right aligned labels ("starts:", "ends:"...)
    auto &box { make<AKContainer>(YGFlexDirectionRow, false, &row) };
    box.layout().setWidth(78.f);
    box.layout().setFlexShrink(0.f);
    box.layout().setJustifyContent(YGJustifyFlexEnd);
    auto &text { make<AKText>(label, &box) };
    text.setFontSize(13.f);
    text.setTextColor(AKTheme::SecondaryLabel);
    return row;
}

void InfoPopover::fill() noexcept
{
    const Store &store { App::Data() };
    const Event &e { m_original };

    title.setText(e.title);
    location.setText(e.location);
    notes.setText(e.notes);

    std::vector<std::string> names;
    size_t selected { 0 };
    m_calendarIds.clear();

    for (const Calendar &c : store.calendars)
    {
        // The ones it can go to
        if (c.id != e.calendar && (c.readOnly || m_readOnly))
            continue;

        if (c.id == e.calendar)
            selected = names.size();

        names.push_back(c.name);
        m_calendarIds.push_back(c.id);
    }

    calendar.setItems(names, selected);

    allDay.setChecked(e.allDay);
    startDate.setText(FormatNumericDate(DayOf(e.start)));
    startTime.setText(FormatTime(e.start));
    endDate.setText(FormatNumericDate(e.allDay ? DayOf(e.end - 1) : DayOf(e.end)));
    endTime.setText(FormatTime(e.end));
    startTime.setVisible(!e.allDay);
    endTime.setVisible(!e.allDay);
    updateEndDate();

    repeat.setSelectedIndex(size_t(e.repeat));
    endRepeatRow->setVisible(e.repeat != Repeat::None);
    endRepeat.setSelectedIndex(e.repeatUntil != 0 ? 1 : 0);
    endRepeatDate.setVisible(e.repeatUntil != 0);

    if (e.repeatUntil != 0)
        endRepeatDate.setText(FormatNumericDate(FromDayNumber(e.repeatUntil)));

    updateAlertChoices();
    updateSummary();
}

void InfoPopover::updateAlertChoices() noexcept
{
    // The alert kept if the new list has it
    std::optional<int> current;

    if (alert.selectedIndex() != AKPopUpButton::None && alert.selectedIndex() > 0 && alert.selectedIndex() - 1 < m_alertMinutes.size())
        current = m_alertMinutes[alert.selectedIndex() - 1];
    else if (m_alertMinutes.empty())
        current = m_original.alert; // First fill

    std::vector<std::string> items { "None" };
    m_alertMinutes.clear();
    size_t selected { 0 };

    for (const auto &choice : AlertChoices(allDay.checked()))
    {
        if (current && *current == choice.minutes)
            selected = items.size();

        items.push_back(choice.title);
        m_alertMinutes.push_back(choice.minutes);
    }

    // One of the other kind (or custom): kept, as it was
    if (current && selected == 0)
    {
        selected = items.size();
        items.push_back(AlertName(current, allDay.checked()));
        m_alertMinutes.push_back(*current);
    }

    alert.setItems(items, selected);
}

void InfoPopover::updateEndDate() noexcept
{
    // Timed events end the day they start: only all-day ones have an end date to type
    const bool timed { !allDay.checked() };
    endDate.setVisible(!timed);
    endTime.layout().setMargin(YGEdgeLeft, timed ? 96.f + 6.f : 0.f); // Under the start time

    if (timed)
        if (const auto day { ParseDate(startDate.text()) })
            endDate.setText(FormatNumericDate(AddDays(*day, m_span)));
}

void InfoPopover::updateSummary() noexcept
{
    const auto startDay { ParseDate(startDate.text()) };
    const auto endDay { ParseDate(endDate.text()) };
    std::string text;

    if (startDay)
    {
        text = FormatDate(*startDay);

        if (allDay.checked())
        {
            if (endDay && !(*endDay == *startDay))
                text += " to " + FormatDate(*endDay);
        }
        else
        {
            text += "  " + startTime.text() + " to " + endTime.text();

            if (endDay && !(*endDay == *startDay))
                text = FormatDate(*startDay) + " " + startTime.text() + " to " + FormatDate(*endDay) + " " + endTime.text();
        }
    }

    summaryDate.setText(text);

    std::string more;

    if (repeat.selectedIndex() > 0)
        more = RepeatSummary(Repeat(repeat.selectedIndex()));

    if (alert.selectedIndex() > 0)
        more += (more.empty() ? "Alert " : ", alert ") + alert.selectedText();

    summaryMore.setText(more);
    summaryMore.setVisible(!more.empty());
}

void InfoPopover::setExpanded(bool expanded) noexcept
{
    m_expanded = expanded;
    summary.setVisible(!expanded);
    fields.setVisible(expanded);

    // Sized by its content again (Marco keeps a popup at the size it was given): it grows, and
    // is placed again (sliding up if it doesn't fit below)
    layout().setWidthAuto();
    layout().setHeightAuto();
}

bool FieldsScroll::eventFilter(const CZEvent &event, CZObject &target) noexcept
{
    if (event.type() == CZEvent::Type::KeyboardKey)
        return AKContainer::eventFilter(event, target);

    return AKScroll::eventFilter(event, target);
}

void InfoPopover::onUpdate() noexcept
{
    // The scroll view doesn't take its content's size by itself: it's given the rows' height (laid
    // out first, as they are now), so the popover is sized by them (see MPopover::onUpdate())
    scene().root()->layout().calculate();
    const SkScalar height { body.layout().calculatedHeight() };

    if (scroll.layout().height().unit != YGUnitPoint || scroll.layout().height().value != height)
        scroll.layout().setHeight(height);

    MPopover::onUpdate();
}

void InfoPopover::open(MToplevel &window, const SkIRect &rect, bool grab) noexcept
{
    setMapped(false);
    setParent(&window);
    setAnchorRect(rect);

    // At the right of the event, like Calendar's (at its left if there's no room)
    setAnchor(Anchor::Right);
    setGravity(Gravity::Right);
    setConstraintAdjustment(SlideY | FlipX | SlideX | ResizeY); // Shorter (scrolling) if it doesn't fit
    setOffset(SkIPoint::Make(6, 0));

    // A grab, with the latest input event (the click or key that opened it): without one a popup
    // never gets the keyboard, and its fields can't be typed in
    auto app { AKApp::Get() };
    const CZInputEvent *latest { nullptr };

    if (app && grab)
    {
        const CZInputEvent &button = app->pointer().history().button;
        const CZInputEvent &key = app->keyboard().history().key;

        // The most recent one (Wayland timestamps, the same clock for both)
        latest = Int32(key.ms - button.ms) > 0 ? &key : &button;
    }

    setGrab(latest);
    setMapped(true);
}

void InfoPopover::commit() noexcept
{
    if (m_committed)
        return;

    m_committed = true;

    if (m_readOnly)
        return;

    if (!App::Data().event(m_occurrence.event))
        return; // Deleted meanwhile

    // What the fields say (invalid dates or times: unchanged)
    Event e { m_original };
    e.title = title.text();
    e.location = location.text();
    e.notes = notes.text();

    if (calendar.selectedIndex() < m_calendarIds.size())
        e.calendar = m_calendarIds[calendar.selectedIndex()];

    e.allDay = allDay.checked();

    const auto startDay { ParseDate(startDate.text()) };
    const auto endDay { ParseDate(endDate.text()) };
    const auto startMinute { ParseTime(startTime.text()) };
    const auto endMinute { ParseTime(endTime.text()) };

    if (e.allDay && startDay && endDay)
    {
        e.start = LocalTime(*startDay);
        e.end = LocalTime(AddDays(DayNumber(*endDay) >= DayNumber(*startDay) ? *endDay : *startDay, 1));
    }
    else if (e.allDay && startDay)
    {
        e.start = LocalTime(*startDay);
        e.end = LocalTime(AddDays(*startDay, 1));
    }
    else if (!e.allDay && startDay && startMinute)
    {
        // Timed events start and end on the same day, unless it already ended on another one (or
        // at its end: 12 AM)
        const bool toMidnight { m_span == 1 && MinuteOf(m_original.end) == 0 };
        const int64_t span { toMidnight && endMinute && *endMinute != 0 ? 0 : m_span };
        const Time dayEnd { LocalTime(AddDays(*startDay, 1)) };
        e.start = LocalTime(*startDay, *startMinute);
        e.end = endMinute ? LocalTime(AddDays(*startDay, span), *endMinute) : e.start + 3600;

        if (e.end < e.start || (e.end == e.start && m_original.end != m_original.start))
            e.end = std::min(e.start + 3600, dayEnd);

        // The fields have no seconds
        if (!m_original.allDay && e.start / 60 == m_original.start / 60)
            e.start = m_original.start;

        if (!m_original.allDay && e.end / 60 == m_original.end / 60)
            e.end = m_original.end;
    }
    else if (!e.allDay && m_original.allDay)
    {
        // Was all-day, now timed with bad times: 9 to 10 AM
        e.start = LocalTime(DayOf(m_original.start), 9 * 60);
        e.end = e.start + 3600;
    }

    e.repeat = repeat.selectedIndex() < 5 ? Repeat(repeat.selectedIndex()) : Repeat::None;
    e.repeatUntil = 0;

    // Another choice: how it repeated in detail (e.g. every two weeks) goes
    if (e.repeat != m_original.repeat)
    {
        e.repeatEvery = 1;
        e.repeatDays = 0;
        e.repeatWeek = 0;
    }

    if (e.repeat != Repeat::None && endRepeat.selectedIndex() == 1)
        if (const auto until { ParseDate(endRepeatDate.text()) })
            e.repeatUntil = DayNumber(*until);

    e.alert.reset();

    if (alert.selectedIndex() > 0 && alert.selectedIndex() - 1 < m_alertMinutes.size())
        e.alert = m_alertMinutes[alert.selectedIndex() - 1];

    const Event &o { m_original };
    const bool changed { e.title != o.title || e.location != o.location || e.notes != o.notes || e.calendar != o.calendar ||
                         e.allDay != o.allDay || e.start != o.start || e.end != o.end || e.repeat != o.repeat ||
                         e.repeatUntil != o.repeatUntil || e.alert != o.alert };

    if (!changed)
        return;

    w.changeOccurrence(m_occurrence, "Edit Event", [e](Event &event){
        const std::string id { event.id };
        const auto exceptions { event.exceptions };
        event = e;
        event.id = id;
        event.exceptions = exceptions;
    });
}

}
