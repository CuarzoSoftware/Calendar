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

SkFont Font(float size, Weight weight) noexcept
{
    static std::map<Weight, sk_sp<SkTypeface>> faces;
    auto &face { faces[weight] };

    if (!face)
    {
        int w { SkFontStyle::kNormal_Weight };

        switch (weight)
        {
        case Weight::Medium:   w = SkFontStyle::kMedium_Weight; break;
        case Weight::Semibold: w = SkFontStyle::kSemiBold_Weight; break;
        case Weight::Bold:     w = SkFontStyle::kBold_Weight; break;
        case Weight::Heavy:    w = SkFontStyle::kExtraBold_Weight; break;
        default: break;
        }

        // Inter (Kay's font), else the system's sans-serif: a face of its own either way, its
        // metrics are what text is centered with (Skia's empty default face has none)
        if (auto app { AKApp::Get() })
        {
            const SkFontStyle style { w, SkFontStyle::kNormal_Width, SkFontStyle::kUpright_Slant };
            auto fonts { app->fontManager() };

            for (const char *family : { "Inter", "sans-serif" })
                if (!face)
                    face = fonts->matchFamilyStyle(family, style);

            if (!face)
                face = fonts->legacyMakeTypeface(nullptr, style);
        }
    }

    SkFont font { face, size };
    font.setEdging(SkFont::Edging::kSubpixelAntiAlias);
    font.setSubpixel(true);
    font.setHinting(SkFontHinting::kSlight);
    return font;
}

/* ------------------------------------------- Text ------------------------------------------- */

/// A part of a text: in the font given, or (emoji, other scripts...) in the ones that have it.
struct Run
{
    std::string_view text;
    bool fallback;
};

static std::vector<Run> RunsOf(std::string_view text, const SkFont &font) noexcept
{
    std::vector<Run> runs;

    for (size_t pos = 0; pos < text.size(); )
    {
        SkUnichar c { -1 };
        const size_t next { AKNextCharacter(text, pos, &c) };

        // Missing, or several code points (emojis, joined when shaped)
        const bool fallback { c >= 0 && font.getTypeface() && (font.getTypeface()->unicharToGlyph(c) == 0 || next - pos > SkUTF::ToUTF8(c)) };

        if (!runs.empty() && runs.back().fallback == fallback)
            runs.back().text = { runs.back().text.data(), runs.back().text.size() + next - pos };
        else
            runs.push_back({ text.substr(pos, next - pos), fallback });

        pos = next;
    }

    return runs;
}

/// @p text with the fonts that have its characters (like Kay's texts), shaped: an emoji may be several joined.
static std::unique_ptr<skia::textlayout::Paragraph> Shape(std::string_view text, const SkFont &font, SkColor color) noexcept
{
    using namespace skia::textlayout;
    auto app { AKApp::Get() };

    if (!app)
        return nullptr;

    SkString family;
    font.getTypeface()->getFamilyName(&family);

    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setColor(color);

    TextStyle style;
    style.setFontFamilies({ family });
    style.setFontStyle(font.getTypeface()->fontStyle());
    style.setFontSize(font.getSize());
    style.setForegroundPaint(paint);

    ParagraphStyle paragraphStyle;
    paragraphStyle.setTextStyle(style);
    paragraphStyle.setMaxLines(1);

    auto builder { ParagraphBuilder::make(paragraphStyle, app->fontCollection()) };

    if (!builder)
        return nullptr;

    AKAddText(*builder, style, text);
    auto paragraph { builder->Build() };
    paragraph->layout(100000.f);
    return paragraph;
}

float TextWidth(std::string_view text, const SkFont &font) noexcept
{
    float width { 0.f };

    for (const Run &run : RunsOf(text, font))
    {
        if (run.fallback)
            if (const auto paragraph { Shape(run.text, font, SK_ColorBLACK) })
            {
                width += paragraph->getMaxIntrinsicWidth();
                continue;
            }

        width += font.measureText(run.text.data(), run.text.size(), SkTextEncoding::kUTF8);
    }

    return width;
}

float DrawText(SkCanvas &c, std::string_view text, float x, float y, const SkFont &font, SkColor color, Align align) noexcept
{
    if (align != Align::Left)
        x -= TextWidth(text, font) * (align == Align::Center ? 0.5f : 1.f);

    const float left { x };
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setColor(color);

    for (const Run &run : RunsOf(text, font))
    {
        if (run.fallback)
            if (const auto paragraph { Shape(run.text, font, color) })
            {
                paragraph->paint(&c, x, y - paragraph->getAlphabeticBaseline());
                x += paragraph->getMaxIntrinsicWidth();
                continue;
            }

        c.drawSimpleText(run.text.data(), run.text.size(), SkTextEncoding::kUTF8, x, y, font, paint);
        x += font.measureText(run.text.data(), run.text.size(), SkTextEncoding::kUTF8);
    }

    return x - left;
}

std::string Elide(std::string_view text, const SkFont &font, float maxWidth) noexcept
{
    if (maxWidth <= 0.f)
        return {};

    if (TextWidth(text, font) <= maxWidth)
        return std::string(text);

    // Where it may be cut: between characters (not inside of an emoji)
    std::vector<size_t> cuts;

    for (size_t pos = 0; pos < text.size(); pos = AKNextCharacter(text, pos))
        cuts.push_back(pos);

    for (auto cut { cuts.rbegin() }; cut != cuts.rend() && *cut > 0; ++cut)
    {
        std::string out { text.substr(0, *cut) };

        while (!out.empty() && out.back() == ' ')
            out.pop_back();

        if (!out.empty() && TextWidth(out + "…", font) <= maxWidth)
            return out + "…";
    }

    return {};
}

float CenterBaseline(const SkFont &font, float top, float height) noexcept
{
    SkFontMetrics m;
    font.getMetrics(&m);
    const float cap { m.fCapHeight > 0.f ? m.fCapHeight : -m.fAscent * 0.7f };
    return top + (height + cap) * 0.5f;
}

void FillRect(SkCanvas &c, const SkRect &rect, SkColor color) noexcept
{
    SkPaint p;
    p.setColor(color);
    c.drawRect(rect, p);
}

void FillRRect(SkCanvas &c, const SkRect &rect, float radius, SkColor color) noexcept
{
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(color);
    c.drawRRect(SkRRect::MakeRectXY(rect, radius, radius), p);
}

void FillCircle(SkCanvas &c, float cx, float cy, float radius, SkColor color) noexcept
{
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(color);
    c.drawCircle(cx, cy, radius, p);
}

void Line(SkCanvas &c, float x0, float y0, float x1, float y1, SkColor color, float width) noexcept
{
    SkPaint p;
    p.setColor(color);
    p.setStrokeWidth(width);
    p.setAntiAlias(false);
    c.drawLine(x0, y0, x1, y1, p);
}

}
