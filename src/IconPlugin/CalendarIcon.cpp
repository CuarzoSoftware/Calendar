// Calendar's icon: today's date, like the macOS Dock's. An icon plugin (see CZ/AssetBroker/ABIconPlugin.h),
// loaded by the apps that show it (e.g. the dock) and drawn in their process
#include <CZ/AssetBroker/ABIconPlugin.h>
#include <CZ/Ream/RSurface.h>
#include <CZ/Ream/RPass.h>
#include <CZ/Core/CZTimer.h>
#include <CZ/skia/core/SkCanvas.h>
#include <CZ/skia/core/SkFont.h>
#include <CZ/skia/core/SkFontMgr.h>
#include <CZ/skia/core/SkRRect.h>
#include <CZ/skia/effects/SkGradientShader.h>
#include <CZ/skia/ports/SkFontMgr_fontconfig.h>
#include <algorithm>
#include <cstring>
#include <ctime>
#include <string>

using namespace CZ;

// Today, read again each time (tzset(): the time zone may have changed)
static std::tm Today() noexcept
{
    tzset();
    const std::time_t now { std::time(nullptr) };
    std::tm day {};
    localtime_r(&now, &day);
    return day;
}

static int DayKey(const std::tm &day) noexcept
{
    return day.tm_yday + 1000 * day.tm_year;
}

class CalendarIcon final : public ABIconPluginBase
{
public:
    // Checked twice a minute: midnight, clock and time zone changes, and resuming from suspend
    CalendarIcon() noexcept : m_timer([this](CZTimer *timer){
            if (DayKey(Today()) != m_day)
                changed();

            timer->start(CheckMs);
        })
    {
        m_timer.start(CheckMs);
    }

    bool draw(RSurface &surface, const ABIconPluginRequest &request) override
    {
        auto pass { surface.beginPass(RPassCap_SkCanvas, request.device) };
        SkCanvas *c { pass ? pass->getCanvas() : nullptr };

        if (!c)
            return false;

        const std::tm day { Today() };
        m_day = DayKey(day);
        Draw(*c, surface.geometry().viewport.width(), day);
        return true; // The pass ends here
    }

private:
    static constexpr UInt32 CheckMs { 30000 };

    // The white page, the size and shape of the theme's (WhiteSur) app icons, the month in red and
    // the day of the month below it. In logical units: @p size is the icon's width and height
    static void Draw(SkCanvas &c, SkScalar size, const std::tm &day) noexcept
    {
        static constexpr const char *months[] { "JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" };

        const SkRect body { SkRect::MakeXYWH(size * 0.0625f, size * 0.0625f, size * 0.875f, size * 0.875f) };
        const SkScalar side { body.width() };
        const SkRRect page { SkRRect::MakeRectXY(body, side * 0.232f, side * 0.232f) };

        SkPaint paint;
        paint.setAntiAlias(true);

        const SkPoint ends[] { { 0.f, body.top() }, { 0.f, body.bottom() } };
        const SkColor colors[] { SkColorSetRGB(0xFF, 0xFF, 0xFF), SkColorSetRGB(0xEE, 0xEE, 0xEE) };
        paint.setShader(SkGradientShader::MakeLinear(ends, colors, nullptr, 2, SkTileMode::kClamp));
        c.drawRRect(page, paint);
        paint.setShader(nullptr);

        // Its rim
        paint.setStroke(true);
        paint.setStrokeWidth(std::max(0.5f, side / 128.f));
        paint.setColor(SkColorSetARGB(0x30, 0, 0, 0));
        SkRRect rim { page };
        rim.inset(paint.getStrokeWidth() * 0.5f, paint.getStrokeWidth() * 0.5f);
        c.drawRRect(rim, paint);
        paint.setStroke(false);

        const auto drawCentered { [&](const char *text, const SkFont &font, SkScalar baseline, SkColor color){
            const SkScalar width { font.measureText(text, strlen(text), SkTextEncoding::kUTF8) };
            paint.setColor(color);
            c.drawSimpleText(text, strlen(text), SkTextEncoding::kUTF8, body.centerX() - width * 0.5f, baseline, font, paint);
        }};

        SkFont month { Face(SkFontStyle::kSemiBold_Weight), side * 0.2f };
        month.setEdging(SkFont::Edging::kAntiAlias);
        month.setSubpixel(true);
        drawCentered(months[std::clamp(day.tm_mon, 0, 11)], month, body.top() + side * 0.29f, SkColorSetRGB(0xF2, 0x45, 0x3A));

        SkFont number { Face(SkFontStyle::kLight_Weight), side * 0.56f };
        number.setEdging(SkFont::Edging::kAntiAlias);
        number.setSubpixel(true);
        const std::string date { std::to_string(day.tm_mday) };
        drawCentered(date.c_str(), number, body.top() + side * 0.84f, SkColorSetRGB(0x2C, 0x2C, 0x2E));
    }

    // Inter (Kay's font), else the system's sans-serif (Skia's empty default face draws nothing)
    static sk_sp<SkTypeface> Face(int weight) noexcept
    {
        static const sk_sp<SkFontMgr> fonts { SkFontMgr_New_FontConfig(nullptr) };

        if (!fonts)
            return nullptr;

        const SkFontStyle style { weight, SkFontStyle::kNormal_Width, SkFontStyle::kUpright_Slant };

        for (const char *family : { "Inter", "sans-serif" })
            if (auto typeface { fonts->matchFamilyStyle(family, style) })
                return typeface;

        return fonts->legacyMakeTypeface(nullptr, style);
    }

    CZTimer m_timer;
    int m_day { -1 }; // The day last drawn (see DayKey())
};

CZ_AB_ICON_PLUGIN(CalendarIcon)
