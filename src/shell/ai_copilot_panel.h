#pragma once

#include "core/platform_services.h"

#include <QFrame>
#include <QPointer>
#include <QString>
#include <QVector>

#include <functional>

class QLabel;
class QLineEdit;
class QNetworkAccessManager;
class QNetworkReply;
class QPushButton;
class QTextBrowser;
class QTimer;
class QToolButton;
class WaitingSpinnerWidget;

namespace tw {

// AI 智能运维副驾侧边栏（双引擎：内置离线麒麟专家引擎 + 在线 OpenAI/Ollama/DeepSeek SSE 流式引擎）
// 集成外部开源组件：
//   - MD4C (CommonMark + GFM 高速 Markdown 渲染)
//   - QtWaitingSpinner (平滑旋转微加载器)
//   - Qt5::Network (SSE 增量流式接收)
class AiCopilotPanel : public QFrame
{
    Q_OBJECT

public:
    enum class EngineMode {
        OfflineExpert,
        OnlineOpenAiCompatible,
    };

    struct ChatMessage
    {
        QString role; // "user" / "assistant"
        QString markdown;
        bool isGreeting = false;
        mutable QString cachedHtml;
    };

    struct ExtractedCode
    {
        QString title;
        QString interpreter; // "bash" / "python3"
        QString code;
    };

    explicit AiCopilotPanel(PlatformServices *platform, QWidget *parent = nullptr);
    ~AiCopilotPanel() override;

    void setActiveToolContext(const QString &toolId, const QString &toolTitle);
    void setContextProvider(std::function<QString()> provider);
    void submitPrompt(const QString &prompt);
    void stopGeneration();
    void refreshTheme();
    void clearConversation();

    bool isBusy() const { return m_busy; }
    int messageCount() const { return m_messages.size(); }
    ExtractedCode latestExtractedCode() const { return m_latestCode; }
    bool injectLatestCodeToCustomScripts();

    EngineMode engineMode() const { return m_engineMode; }
    QString apiEndpoint() const { return m_apiEndpoint; }
    QString apiModel() const { return m_apiModel; }
    void setEngineConfig(EngineMode mode, const QString &endpoint, const QString &model,
                         const QString &apiKey = QString(), bool persist = true);
    void setNetworkTimeoutMs(int timeoutMs) { m_networkTimeoutMs = qMax(50, timeoutMs); }
    static ExtractedCode extractCodeBlock(const QString &markdown, const QString &promptHint);

signals:
    void closeRequested();
    void responseCompleted();

private:
    void buildUi();
    void renderConversation(bool forceBottom = false);
    void scheduleRender();
    void startOfflineResponse(const QString &prompt);
    void startOnlineResponse(const QString &prompt);
    void finishResponse();
    void openEngineSettingsDialog();
    void loadEngineConfig();
    void saveEngineConfig() const;
    void updateModeBadge();
    QString configFilePath() const;
    QString buildOfflineExpertMarkdown(const QString &prompt) const;

    QPointer<PlatformServices> m_platform;
    QString m_activeToolId;
    QString m_activeToolTitle = QStringLiteral("概览");
    std::function<QString()> m_contextProvider;

    EngineMode m_engineMode = EngineMode::OfflineExpert;
    QString m_apiEndpoint = QStringLiteral("http://127.0.0.1:11434/v1/chat/completions");
    QString m_apiModel = QStringLiteral("qwen2.5-coder:7b");
    QString m_apiKey;

    QVector<ChatMessage> m_messages;
    ExtractedCode m_latestCode;
    bool m_busy = false;

    // 离线流式打字机与在线 SSE 状态
    QString m_streamTarget;
    int m_streamCursor = 0;
    QTimer *m_streamTimer = nullptr;
    QTimer *m_renderTimer = nullptr;
    QTimer *m_networkTimeoutTimer = nullptr;
    int m_networkTimeoutMs = 20000;
    bool m_networkTimedOut = false;
    QNetworkAccessManager *m_net = nullptr;
    QPointer<QNetworkReply> m_activeReply;
    QByteArray m_sseBuffer;

    // UI 控件
    WaitingSpinnerWidget *m_spinner = nullptr;
    QLabel *m_contextBadge = nullptr;
    QLabel *m_modeBadge = nullptr;
    QToolButton *m_settingsBtn = nullptr;
    QToolButton *m_clearBtn = nullptr;
    QToolButton *m_closeBtn = nullptr;
    QTextBrowser *m_chatView = nullptr;
    QFrame *m_actionBar = nullptr;
    QPushButton *m_injectScriptBtn = nullptr;
    QPushButton *m_sendCompareBtn = nullptr;
    QPushButton *m_copyCodeBtn = nullptr;
    QLineEdit *m_inputEdit = nullptr;
    QPushButton *m_sendBtn = nullptr;
    QPushButton *m_stopBtn = nullptr;
};

} // namespace tw
