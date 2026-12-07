#pragma once

#include "core/data_paths.h"
#include "core/log_buffer.h"
#include "core/log_file_sink.h"
#include "core/navigation_gate.h"
#include "core/status_board.h"

#include <QObject>
#include <QPointer>
#include <QString>
#include <QVariantMap>

namespace tw {

class ToolServices;

// 跨工具结构化协作意图（Intent Bus）：
// 允许任意工具在不直接依赖目标工具头文件的前提下，向目标工具发送文本、路径或结构化数据，
// 并可选在右侧分屏中直接打开目标工具进行对照处理。
struct ToolIntent
{
    QString fromToolId;
    QString targetToolId;
    QString action;
    QVariantMap payload;
    bool openInSplit = false;
};

// 平台级共享状态：日志、各工具状态、导航锁、数据目录。
// 不依赖任何 Widgets，可以在没有图形环境的测试里直接构造。
class PlatformServices : public QObject
{
    Q_OBJECT

public:
    explicit PlatformServices(const DataPaths &paths, QObject *parent = nullptr);

    LogBuffer *log() { return &m_log; }
    LogFileSink *fileSink() { return &m_fileSink; }
    StatusBoard *status() { return &m_status; }
    NavigationGate *gate() { return &m_gate; }
    const DataPaths &paths() const { return m_paths; }

    // 给某个工具的带作用域句柄；toolId 为空表示平台自身。
    ToolServices servicesFor(const QString &toolId);

    // 请求跳转到指定工具/页面（外壳在未锁定状态下响应）。
    void requestNavigation(const QString &fromToolId, const QString &targetToolId,
                           const QString &targetPageId = QString());

    // 派发跨工具协作意图（可切换主视图或在右侧分屏打开目标工具并投递数据）。
    void dispatchIntent(const ToolIntent &intent);

signals:
    void navigationRequested(const QString &fromToolId, const QString &targetToolId,
                             const QString &targetPageId);
    void intentDispatched(const tw::ToolIntent &intent);

private:
    DataPaths m_paths;
    LogBuffer m_log;
    LogFileSink m_fileSink;
    StatusBoard m_status;
    NavigationGate m_gate;
};

// 工具拿到的服务句柄。所有写入都自动带上工具标识，工具无法冒充别的工具，
// 也拿不到别的工具的数据目录。句柄可以按值复制，平台销毁后调用是空操作。
class ToolServices
{
public:
    ToolServices() = default;
    ToolServices(PlatformServices *platform, const QString &toolId);

    bool valid() const { return !m_platform.isNull(); }
    QString toolId() const { return m_toolId; }

    void log(LogLevel level, const QString &message) const;
    void logInfo(const QString &message) const { log(LogLevel::Info, message); }
    void logSuccess(const QString &message) const { log(LogLevel::Success, message); }
    void logWarning(const QString &message) const { log(LogLevel::Warning, message); }
    void logError(const QString &message) const { log(LogLevel::Error, message); }

    void showStatus(StatusState state, const QString &text,
                    int timeoutMs = StatusBoard::UseDefaultTimeout) const;
    void clearStatus() const;

    // 持有期间工具和页面导航被锁定；释放（或析构）后恢复。
    NavigationLock lockNavigation(const QString &reason) const;

    // 本工具独占的数据目录与配置文件路径，按需创建。
    QString dataDir(QString *error = nullptr) const;
    QString settingsFile(QString *error = nullptr) const;

    // 受控跳转请求：不直接依赖 MainWindow 或目标工具。
    void requestNavigation(const QString &targetToolId,
                           const QString &targetPageId = QString()) const;

    // 跨工具协作意图：向目标工具发送结构化数据（例如发送到“文件对比”并排对比）。
    void dispatchIntent(const QString &targetToolId, const QString &action,
                        const QVariantMap &payload = QVariantMap(),
                        bool openInSplit = false) const;

private:
    QPointer<PlatformServices> m_platform;
    QString m_toolId;
};

} // namespace tw
