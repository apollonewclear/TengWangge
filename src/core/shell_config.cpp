#include "core/shell_config.h"

#include "core/tool_info.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>

namespace tw {
namespace {

constexpr QFileDevice::Permissions kPrivateFilePermissions =
    QFileDevice::ReadOwner | QFileDevice::WriteOwner;

QString rawShellIniPath(const DataPaths &paths)
{
    return QDir(paths.configDir()).filePath(QStringLiteral("shell.ini"));
}

} // namespace

ShellConfig::ShellConfig(const DataPaths &paths)
    : m_paths(paths)
{
}

bool ShellConfig::exists() const
{
    if (!DataPaths::rootProblem(m_paths.root()).isEmpty())
        return false;
    return QFileInfo::exists(rawShellIniPath(m_paths));
}

SessionState ShellConfig::load() const
{
    SessionState state;
    if (!exists())
        return state;

    QSettings settings(rawShellIniPath(m_paths), QSettings::IniFormat);
    const int width = settings.value(QStringLiteral("window/width"), 0).toInt();
    const int height = settings.value(QStringLiteral("window/height"), 0).toInt();
    if (width >= 400 && width <= 8000 && height >= 300 && height <= 8000)
        state.windowSize = QSize(width, height);

    state.logVisible = settings.value(QStringLiteral("log/visible"), false).toBool();
    const int logHeight = settings.value(QStringLiteral("log/height"), 0).toInt();
    if (logHeight >= 80 && logHeight <= 1200)
        state.logHeight = logHeight;

    state.sidebarCollapsed = settings.value(QStringLiteral("sidebar/collapsed"), false).toBool();
    state.hasPinnedOverride = settings.value(QStringLiteral("sidebar/hasPinnedOverride"), false).toBool();
    for (const QString &id : settings.value(QStringLiteral("sidebar/pinned")).toStringList()) {
        if (isValidIdentifier(id) && !state.pinnedToolIds.contains(id))
            state.pinnedToolIds.append(id);
    }
    for (const QString &id : settings.value(QStringLiteral("sidebar/recent")).toStringList()) {
        if (isValidIdentifier(id) && !state.recentToolIds.contains(id))
            state.recentToolIds.append(id);
    }

    const QString theme = settings.value(QStringLiteral("appearance/theme")).toString();
    if (theme == QLatin1String("light") || theme == QLatin1String("dark"))
        state.themeMode = theme;
    const QString density = settings.value(QStringLiteral("appearance/density")).toString();
    if (density == QLatin1String("standard") || density == QLatin1String("compact"))
        state.uiDensity = density;

    const QString toolId = settings.value(QStringLiteral("navigation/currentTool")).toString();
    if (isValidIdentifier(toolId))
        state.currentToolId = toolId;

    const QString splitId = settings.value(QStringLiteral("workspace/splitTool")).toString();
    if (isValidIdentifier(splitId))
        state.splitToolId = splitId;
    state.aiCopilotVisible = settings.value(QStringLiteral("workspace/aiCopilotVisible"), false).toBool();

    settings.beginGroup(QStringLiteral("toolPages"));
    const QStringList keys = settings.childKeys();
    for (const QString &key : keys) {
        const QString pageId = settings.value(key).toString();
        if (isValidIdentifier(key) && isValidIdentifier(pageId))
            state.toolPages.insert(key, pageId);
    }
    settings.endGroup();

    return state;
}

bool ShellConfig::save(const SessionState &state, QString *error) const
{
    const QString path = m_paths.shellConfigFile(error);
    if (path.isEmpty())
        return false;

    QSettings settings(path, QSettings::IniFormat);
    settings.clear();
    if (state.windowSize.isValid()) {
        settings.setValue(QStringLiteral("window/width"), state.windowSize.width());
        settings.setValue(QStringLiteral("window/height"), state.windowSize.height());
    }
    settings.setValue(QStringLiteral("log/visible"), state.logVisible);
    if (state.logHeight > 0)
        settings.setValue(QStringLiteral("log/height"), state.logHeight);
    settings.setValue(QStringLiteral("sidebar/collapsed"), state.sidebarCollapsed);
    settings.setValue(QStringLiteral("sidebar/hasPinnedOverride"), state.hasPinnedOverride);
    if (!state.pinnedToolIds.isEmpty())
        settings.setValue(QStringLiteral("sidebar/pinned"), state.pinnedToolIds);
    if (!state.recentToolIds.isEmpty())
        settings.setValue(QStringLiteral("sidebar/recent"), state.recentToolIds);
    if (!state.themeMode.isEmpty())
        settings.setValue(QStringLiteral("appearance/theme"), state.themeMode);
    if (!state.uiDensity.isEmpty())
        settings.setValue(QStringLiteral("appearance/density"), state.uiDensity);
    if (isValidIdentifier(state.currentToolId))
        settings.setValue(QStringLiteral("navigation/currentTool"), state.currentToolId);
    if (isValidIdentifier(state.splitToolId))
        settings.setValue(QStringLiteral("workspace/splitTool"), state.splitToolId);
    settings.setValue(QStringLiteral("workspace/aiCopilotVisible"), state.aiCopilotVisible);

    settings.beginGroup(QStringLiteral("toolPages"));
    for (auto it = state.toolPages.constBegin(); it != state.toolPages.constEnd(); ++it) {
        if (isValidIdentifier(it.key()) && isValidIdentifier(it.value()))
            settings.setValue(it.key(), it.value());
    }
    settings.endGroup();
    settings.sync();

    if (settings.status() != QSettings::NoError) {
        if (error)
            *error = QStringLiteral("无法写入会话配置：%1").arg(path);
        return false;
    }
    QFile::setPermissions(path, kPrivateFilePermissions);
    return true;
}

} // namespace tw
