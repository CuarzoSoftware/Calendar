#ifndef CL_THEME_H
#define CL_THEME_H

#include <CZ/AK/AKDraw.h>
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

enum class Weight { Regular = 400, Medium = 500, Semibold = 600, Bold = 700, Heavy = 800 };

/// The UI font ("Inter") at @p size points.
inline SkFont Font(float size, Weight weight = Weight::Regular) noexcept { return CZ::AKDraw::Font(size, int(weight)); }

using CZ::AKDraw::Align;
using CZ::AKDraw::TextWidth;
using CZ::AKDraw::DrawText;
using CZ::AKDraw::Elide;
using CZ::AKDraw::CenterBaseline;
using CZ::AKDraw::FillRect;
using CZ::AKDraw::FillRRect;
using CZ::AKDraw::FillCircle;
using CZ::AKDraw::Line;

}

#endif // CL_THEME_H
