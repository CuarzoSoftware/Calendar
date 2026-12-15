#ifndef CL_THEME_H
#define CL_THEME_H

#include <CZ/Core/CZColorScheme.h>
#include <CZ/skia/core/SkCanvas.h>
#include <CZ/skia/core/SkColor.h>
#include <CZ/skia/core/SkFont.h>
#include <string>
#include <string_view>

/**
 * How Calendar looks, like macOS Monterey's (light and dark), and the helpers its views draw with.
 */
namespace CL::Theme
{

/// Colors of a color scheme.
struct Colors
{
    SkColor background;     ///< Of the views
    SkColor weekend;        ///< Weekend columns
    SkColor grid;           ///< Lines of the grids
    SkColor allDayLine;     ///< Under the all-day strip
    SkColor label;          ///< Text
    SkColor secondary;      ///< Weekday names
    SkColor tertiary;       ///< Days of other months, hour labels
    SkColor red;            ///< Today, the current time (systemRed)
    SkColor accent;         ///< Selected sidebar rows (Calendar's red)
    SkColor sidebarLabel;   ///< Calendar names
    SkColor sidebarHeader;  ///< "On This Computer"
    SkColor rangeBand;      ///< The days shown, in the mini month
    SkColor yearHeat[3];    ///< Days with events in the year view (few to many)
};

const Colors &ColorsOf(CZ::CZColorScheme scheme) noexcept;
inline bool IsDark(CZ::CZColorScheme scheme) noexcept { return scheme == CZ::CZColorScheme::Dark; }

/// An event's background (its calendar's color, translucent over the view's background).
SkColor EventFill(SkColor color, CZ::CZColorScheme scheme) noexcept;
/// An event's text over its background (its color, darker; lighter in dark mode).
SkColor EventText(SkColor color, CZ::CZColorScheme scheme) noexcept;
/// @p a over @p b, by @p t (0: b, 1: a).
SkColor Mix(SkColor a, SkColor b, float t) noexcept;

enum class Weight { Regular, Medium, Semibold, Bold, Heavy };

/// The UI font ("Inter") at @p size points.
SkFont Font(float size, Weight weight = Weight::Regular) noexcept;

enum class Align { Left, Center, Right };

float TextWidth(std::string_view text, const SkFont &font) noexcept;

/// Draws @p text at the baseline @p y (x: its left, center or right edge). Returns its width.
float DrawText(SkCanvas &c, std::string_view text, float x, float y, const SkFont &font, SkColor color, Align align = Align::Left) noexcept;

/// @p text cut to @p maxWidth with "…".
std::string Elide(std::string_view text, const SkFont &font, float maxWidth) noexcept;

/// The baseline centering @p font's capitals in [@p top, @p top + @p height].
float CenterBaseline(const SkFont &font, float top, float height) noexcept;

void FillRect(SkCanvas &c, const SkRect &rect, SkColor color) noexcept;
void FillRRect(SkCanvas &c, const SkRect &rect, float radius, SkColor color) noexcept;
void FillCircle(SkCanvas &c, float cx, float cy, float radius, SkColor color) noexcept;
void Line(SkCanvas &c, float x0, float y0, float x1, float y1, SkColor color, float width = 1.f) noexcept;

}

#endif // CL_THEME_H
