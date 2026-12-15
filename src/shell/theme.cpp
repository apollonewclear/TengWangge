#include "shell/theme.h"

#include <QFile>

static void initShellResources()
{
    Q_INIT_RESOURCE(tengwangge_shell);
}

namespace tw {
namespace {

struct ActiveThemeState
{
    ThemeMode mode = ThemeMode::Dark;
    UiDensity density = UiDensity::Standard;
    Theme theme = Theme::dark(UiDensity::Standard);
};

ActiveThemeState &themeState()
{
    static ActiveThemeState s;
    return s;
}

void applyDensity(Theme &t, UiDensity density)
{
    if (density == UiDensity::Compact) {
        t.fontPixelSize = 12;
        t.rowHeight = 21;
        t.btnPadV = 2;
    } else {
        t.fontPixelSize = 13;
        t.rowHeight = 24;
        t.btnPadV = 3;
    }
}

} // namespace

Theme Theme::light(UiDensity density)
{
    // Frosted Daylight AI — 极昼科技风（冷白冰晶画布 + 电光靛蓝/紫罗兰 AI 语义色）
    Theme t;
    t.chrome = QColor(0xf1, 0xf5, 0xf9);
    t.chromeRaised = QColor(0xff, 0xff, 0xff);
    t.chromeHover = QColor(0xe2, 0xe8, 0xf0);
    t.chromeSelected = QColor(0xe0, 0xe7, 0xff);
    t.chromeSelectedBorder = QColor(0x81, 0x8c, 0xf8);
    t.chromeBorder = QColor(0xcb, 0xd5, 0xe1);
    t.chromeText = QColor(0x0f, 0x17, 0x2a);
    t.chromeMuted = QColor(0x47, 0x55, 0x69);
    t.chromeDisabled = QColor(0x94, 0xa3, 0xb8);
    t.accent = QColor(0x8b, 0x5c, 0xf6);
    t.teal = QColor(0x0d, 0x94, 0x88);
    t.emerald = QColor(0x10, 0xb9, 0x81);

    t.surface = QColor(0xf8, 0xfa, 0xfc);
    t.panel = QColor(0xff, 0xff, 0xff);
    t.panelAlt = QColor(0xf1, 0xf5, 0xf9);
    t.selectionSoft = QColor(0xee, 0xf2, 0xff);
    t.border = QColor(0xcb, 0xd5, 0xe1);
    t.borderSoft = QColor(0xe2, 0xe8, 0xf0);
    t.text = QColor(0x0f, 0x17, 0x2a);
    t.textMuted = QColor(0x47, 0x55, 0x69);
    t.disabledText = QColor(0x94, 0xa3, 0xb8);
    t.primary = QColor(0x4f, 0x46, 0xe5);
    t.primaryHover = QColor(0x43, 0x38, 0xca);
    t.onPrimary = QColor(0xff, 0xff, 0xff);
    applyDensity(t, density);
    return t;
}

Theme Theme::dark(UiDensity density)
{
    // Obsidian Aurora AI — 深空黑曜石次世代科技风（深空靛黑画布 + 霓虹天青 #38BDF8 + 极光紫 #A855F7）
    Theme t;
    t.chrome = QColor(0x09, 0x0d, 0x16);
    t.chromeRaised = QColor(0x11, 0x18, 0x27);
    t.chromeHover = QColor(0x18, 0x23, 0x38);
    t.chromeSelected = QColor(0x16, 0x26, 0x46);
    t.chromeSelectedBorder = QColor(0x38, 0xbd, 0xf8);
    t.chromeBorder = QColor(0x1e, 0x29, 0x3b);
    t.chromeText = QColor(0xf1, 0xf5, 0xf9);
    t.chromeMuted = QColor(0x94, 0xa3, 0xb8);
    t.chromeDisabled = QColor(0x47, 0x55, 0x69);
    t.accent = QColor(0xa8, 0x55, 0xf7);
    t.teal = QColor(0x2d, 0xd4, 0xbf);
    t.emerald = QColor(0x10, 0xb9, 0x81);

    t.surface = QColor(0x0b, 0x0f, 0x19);
    t.panel = QColor(0x11, 0x18, 0x27);
    t.panelAlt = QColor(0x0e, 0x14, 0x22);
    t.selectionSoft = QColor(0x17, 0x25, 0x44);
    t.dangerSoft = QColor(0x3b, 0x18, 0x24);
    t.lockBg = QColor(0x36, 0x24, 0x12);
    t.lockBorder = QColor(0xd9, 0x77, 0x06);
    t.lockText = QColor(0xfb, 0xbf, 0x24);
    t.successSoft = QColor(0x0f, 0x2e, 0x24);
    t.successBorder = QColor(0x10, 0xb9, 0x81);
    t.dangerBorder = QColor(0xe1, 0x1d, 0x48);
    t.onPrimary = QColor(0xff, 0xff, 0xff);
    t.border = QColor(0x1e, 0x29, 0x3b);
    t.borderSoft = QColor(0x17, 0x20, 0x33);
    t.text = QColor(0xf1, 0xf5, 0xf9);
    t.textMuted = QColor(0x94, 0xa3, 0xb8);
    t.disabledText = QColor(0x47, 0x55, 0x69);
    t.primary = QColor(0x38, 0xbd, 0xf8);
    t.primaryHover = QColor(0x7d, 0xd3, 0xfc);
    t.danger = QColor(0xf4, 0x3f, 0x5e);

    t.statusIdle = QColor(0x94, 0xa3, 0xb8);
    t.statusInfo = QColor(0x38, 0xbd, 0xf8);
    t.statusBusy = QColor(0xfb, 0xbf, 0x24);
    t.statusSuccess = QColor(0x10, 0xb9, 0x81);
    t.statusError = QColor(0xf4, 0x3f, 0x5e);

    t.logInfo = QColor(0xe2, 0xe8, 0xf0);
    t.logSuccess = QColor(0x34, 0xd3, 0x99);
    t.logWarning = QColor(0xfb, 0xbf, 0x24);
    t.logError = QColor(0xfb, 0x71, 0x85);

    applyDensity(t, density);
    return t;
}

const Theme &Theme::workbench()
{
    return themeState().theme;
}

void Theme::setActive(ThemeMode mode, UiDensity density)
{
    ActiveThemeState &s = themeState();
    s.mode = mode;
    s.density = density;
    s.theme = (mode == ThemeMode::Dark) ? Theme::dark(density) : Theme::light(density);
}

ThemeMode Theme::activeMode()
{
    return themeState().mode;
}

UiDensity Theme::activeDensity()
{
    return themeState().density;
}

QColor Theme::statusColor(StatusState state) const
{
    switch (state) {
    case StatusState::Idle: return statusIdle;
    case StatusState::Info: return statusInfo;
    case StatusState::Busy: return statusBusy;
    case StatusState::Success: return statusSuccess;
    case StatusState::Error: return statusError;
    }
    return statusIdle;
}

QColor Theme::logColor(LogLevel level) const
{
    switch (level) {
    case LogLevel::Info: return logInfo;
    case LogLevel::Success: return logSuccess;
    case LogLevel::Warning: return logWarning;
    case LogLevel::Error: return logError;
    }
    return logInfo;
}

QPalette Theme::palette() const
{
    QPalette pal;
    pal.setColor(QPalette::Window, surface);
    pal.setColor(QPalette::WindowText, text);
    pal.setColor(QPalette::Base, panel);
    pal.setColor(QPalette::AlternateBase, panelAlt);
    pal.setColor(QPalette::ToolTipBase, panel);
    pal.setColor(QPalette::ToolTipText, text);
    pal.setColor(QPalette::Text, text);
    pal.setColor(QPalette::Button, panel);
    pal.setColor(QPalette::ButtonText, text);
    pal.setColor(QPalette::BrightText, onPrimary);
    pal.setColor(QPalette::Link, primary);
    pal.setColor(QPalette::Highlight, primary);
    pal.setColor(QPalette::HighlightedText, onPrimary);
#if QT_VERSION >= QT_VERSION_CHECK(5, 12, 0)
    pal.setColor(QPalette::PlaceholderText, textMuted);
#endif
    pal.setColor(QPalette::Disabled, QPalette::WindowText, disabledText);
    pal.setColor(QPalette::Disabled, QPalette::Text, disabledText);
    pal.setColor(QPalette::Disabled, QPalette::ButtonText, disabledText);
    pal.setColor(QPalette::Disabled, QPalette::Base, panelAlt);
    pal.setColor(QPalette::Disabled, QPalette::Button, panelAlt);
    return pal;
}

QMap<QString, QString> Theme::tokens() const
{
    QMap<QString, QString> map;
    auto color = [&map](const char *name, const QColor &value) {
        map.insert(QString::fromLatin1(name), value.name(QColor::HexRgb));
    };
    color("chrome", chrome);
    color("chromeRaised", chromeRaised);
    color("chromeHover", chromeHover);
    color("chromeSelected", chromeSelected);
    color("chromeSelectedBorder", chromeSelectedBorder);
    color("chromeBorder", chromeBorder);
    color("chromeText", chromeText);
    color("chromeMuted", chromeMuted);
    color("chromeDisabled", chromeDisabled);
    color("accent", accent);
    color("teal", teal);
    color("emerald", emerald);
    color("surface", surface);
    color("panel", panel);
    color("panelAlt", panelAlt);
    color("selectionSoft", selectionSoft);
    color("dangerSoft", dangerSoft);
    color("lockBg", lockBg);
    color("lockBorder", lockBorder);
    color("lockText", lockText);
    color("successSoft", successSoft);
    color("successBorder", successBorder);
    color("dangerBorder", dangerBorder);
    color("onPrimary", onPrimary);
    color("border", border);
    color("borderSoft", borderSoft);
    color("text", text);
    color("textMuted", textMuted);
    color("disabledText", disabledText);
    color("primary", primary);
    color("primaryHover", primaryHover);
    color("danger", danger);
    color("statusIdle", statusIdle);
    color("statusInfo", statusInfo);
    color("statusBusy", statusBusy);
    color("statusSuccess", statusSuccess);
    color("statusError", statusError);
    map.insert(QStringLiteral("fontFamily"), fontFamily);
    map.insert(QStringLiteral("monoFamily"), monoFamily);
    map.insert(QStringLiteral("fontSize"), QString::number(fontPixelSize));
    map.insert(QStringLiteral("rowHeight"), QString::number(rowHeight));
    map.insert(QStringLiteral("btnPadV"), QString::number(btnPadV));
    return map;
}

QString Theme::expand(const QString &templateText, const QMap<QString, QString> &tokens)
{
    QString result = templateText;
    for (auto it = tokens.constBegin(); it != tokens.constEnd(); ++it)
        result.replace(QLatin1Char('@') + it.key() + QLatin1Char('@'), it.value());
    return result;
}

QString Theme::styleSheet() const
{
    initShellResources();
    QFile file(QStringLiteral(":/tengwangge/theme.qss"));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    return expand(QString::fromUtf8(file.readAll()), tokens());
}

} // namespace tw
