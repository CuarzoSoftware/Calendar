#include <App/Theme.h>
#include <CZ/AK/AKApp.h>
#include <CZ/AK/AKEmoji.h>
#include <CZ/skia/core/SkFontMgr.h>
#include <CZ/skia/core/SkFontMetrics.h>
#include <CZ/skia/core/SkPaint.h>
#include <CZ/skia/core/SkRRect.h>
#include <CZ/skia/core/SkTypeface.h>
#include <CZ/skia/modules/skparagraph/include/ParagraphBuilder.h>
#include <CZ/skia/src/base/SkUTF.h>
#include <algorithm>
#include <map>
#include <memory>
#include <vector>

using namespace CZ;

namespace CL::Theme
{

const Colors &ColorsOf(CZColorScheme scheme) noexcept
{
    static const Colors light {
        .background    = 0xFFFFFFFF,
        .weekend       = 0xFFF5F5F5,
        .grid          = 0xFFE5E5E5,
        .allDayLine    = 0xFFD9D9D9,
        .label         = 0xFF1D1D1F,
        .secondary     = 0xFF808080,
        .tertiary      = 0xFFB0B0B0,
        .red           = 0xFFFF3B30,
        .accent        = 0xFFD45E49,
        .sidebarLabel  = 0xFF3B3B3B,
        .sidebarHeader = 0xFFA0A0A0,
        .rangeBand     = 0x14000000,
        .yearHeat      = { 0xFFFCE9A9, 0xFFF9BE6F, 0xFFF0843F } };

    static const Colors dark {
        .background    = 0xFF1E1E1E,
        .weekend       = 0xFF262626,
        .grid          = 0xFF363636,
        .allDayLine    = 0xFF4A4A4A,
        .label         = 0xFFEDEDED,
        .secondary     = 0xFF9A9A9A,
        .tertiary      = 0xFF6A6A6A,
        .red           = 0xFFFF453A,
        .accent        = 0xFFC0503E,
        .sidebarLabel  = 0xFFE0E0E0,
        .sidebarHeader = 0xFF7A7A7A,
        .rangeBand     = 0x1CFFFFFF,
        .yearHeat      = { 0xFF6B5A24, 0xFF8F5A26, 0xFFB5502A } };

    return IsDark(scheme) ? dark : light;
}

SkColor Mix(SkColor a, SkColor b, float t) noexcept
{
    t = std::clamp(t, 0.f, 1.f);
    const auto ch { [t](U8CPU x, U8CPU y){ return U8CPU(float(x) * t + float(y) * (1.f - t) + 0.5f); } };
    return SkColorSetARGB(ch(SkColorGetA(a), SkColorGetA(b)), ch(SkColorGetR(a), SkColorGetR(b)),
                          ch(SkColorGetG(a), SkColorGetG(b)), ch(SkColorGetB(a), SkColorGetB(b)));
}

SkColor EventFill(SkColor color, CZColorScheme scheme) noexcept
{
    return IsDark(scheme) ? Mix(color, ColorsOf(scheme).background, 0.32f) : Mix(color, SK_ColorWHITE, 0.24f);
}

SkColor EventText(SkColor color, CZColorScheme scheme) noexcept
{
    return IsDark(scheme) ? Mix(SK_ColorWHITE, color, 0.45f) : Mix(SK_ColorBLACK, color, 0.27f);
}

}
