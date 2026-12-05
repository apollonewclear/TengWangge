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
    ThemeMode mode = ThemeMode::Light;
    UiDensity density = UiDensity::Standard;
    Theme theme = Theme::light(UiDensity::Standard);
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
    Theme t;
    applyDensity(t, density);
    return t;
}

Theme Theme::dark(UiDensity density)
{
    Theme t;
    t.chrome = QColor(0x1c, 0x20, 0x26);
    t.chromeRaised = QColor(0x23, 0x28, 0x30);
    t.chromeHover = QColor(0x2a, 0x30, 0x3b);
    t.chromeSelected = QColor(0x1f, 0x33, 0x4a);
    t.chromeSelectedBorder = QColor(0x3b, 0x6e, 0xa5);
    t.chromeBorder = QColor(0x30, 0x36, 0x3f);
    t.chromeText = QColor(0xe6, 0xed, 0xf3);
    t.chromeMuted = QColor(0x9a, 0xa4, 0xb2);
    t.chromeDisabled = QColor(0x5c, 0x66, 0x73);
    t.accent = QColor(0xf5, 0x9e, 0x42);
    t.teal = QColor(0x2b, 0xb8, 0xc8);
    t.emerald = QColor(0x34, 0xc7, 0x7b);

    t.surface = QColor(0x16, 0x19, 0x1f);
    t.panel = QColor(0x1e, 0x22, 0x2a);
    t.panelAlt = QColor(0x25, 0x2a, 0x34);
    t.selectionSoft = QColor(0x1c, 0x30, 0x48);
    t.dangerSoft = QColor(0x3a, 0x1e, 0x20);
    t.lockBg = QColor(0x38, 0x28, 0x14);
    t.lockBorder = QColor(0xb8, 0x76, 0x1c);
    t.lockText = QColor(0xf6, 0xbd, 0x60);
    t.successSoft = QColor(0x16, 0x30, 0x24);
    t.successBorder = QColor(0x2d, 0x6a, 0x4f);
    t.dangerBorder = QColor(0x8a, 0x32, 0x32);
    t.onPrimary = QColor(0xff, 0xff, 0xff);
    t.border = QColor(0x36, 0x3d, 0x49);
    t.borderSoft = QColor(0x2a, 0x30, 0x3a);
    t.text = QColor(0xe6, 0xed, 0xf3);
    t.textMuted = QColor(0x9a, 0xa4, 0xb2);
    t.disabledText = QColor(0x63, 0x6d, 0x7a);
    t.primary = QColor(0x4a, 0x9e, 0xff);
    t.primaryHover = QColor(0x66, 0xae, 0xff);
    t.danger = QColor(0xf2, 0x5c, 0x54);

    t.statusIdle = QColor(0x9a, 0xa4, 0xb2);
    t.statusInfo = QColor(0x58, 0xa6, 0xff);
    t.statusBusy = QColor(0xf5, 0x9e, 0x42);
    t.statusSuccess = QColor(0x3f, 0xb9, 0x50);
    t.statusError = QColor(0xf8, 0x51, 0x49);

    t.logInfo = QColor(0xe6, 0xed, 0xf3);
    t.logSuccess = QColor(0x3f, 0xb9, 0x50);
    t.logWarning = QColor(0xf5, 0x9e, 0x42);
    t.logError = QColor(0xf8, 0x51, 0x49);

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
