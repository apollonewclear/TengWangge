#include "shell/ai_copilot_panel.h"

#include "shell/markdown_renderer.h"
#include "shell/page_chrome.h"
#include "shell/theme.h"

#include <waitingspinnerwidget.h>

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QStorageInfo>
#include <QSysInfo>
#include <QTextBrowser>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace tw {

AiCopilotPanel::AiCopilotPanel(PlatformServices *platform, QWidget *parent)
    : QFrame(parent)
    , m_platform(platform)
{
    setObjectName(QStringLiteral("aiCopilotPanel"));
    setAttribute(Qt::WA_StyledBackground, true);
    setMinimumWidth(310);
    setMaximumWidth(520);

    m_net = new QNetworkAccessManager(this);
    m_networkTimeoutTimer = new QTimer(this);
    m_networkTimeoutTimer->setSingleShot(true);
    connect(m_networkTimeoutTimer, &QTimer::timeout, this, [this]() {
        if (!m_busy || !m_activeReply)
            return;
        m_networkTimedOut = true;
        m_activeReply->abort();
    });

    m_renderTimer = new QTimer(this);
    m_renderTimer->setSingleShot(true);
    m_renderTimer->setInterval(65);
    connect(m_renderTimer, &QTimer::timeout, this, [this]() {
        renderConversation(false);
    });

    m_streamTimer = new QTimer(this);
    m_streamTimer->setInterval(36);
    connect(m_streamTimer, &QTimer::timeout, this, [this]() {
        if (!m_busy || m_messages.isEmpty()) {
            m_streamTimer->stop();
            return;
        }
        const int step = qMax(42, m_streamTarget.size() / 7);
        m_streamCursor = qMin(m_streamTarget.size(), m_streamCursor + step);
        m_messages.last().markdown = m_streamTarget.left(m_streamCursor);
        m_messages.last().cachedHtml.clear();
        renderConversation(false);
        if (m_streamCursor >= m_streamTarget.size()) {
            m_streamTimer->stop();
            finishResponse();
        }
    });

    buildUi();
    loadEngineConfig();
    updateModeBadge();
    clearConversation();
}

AiCopilotPanel::~AiCopilotPanel()
{
    if (m_activeReply) {
        m_activeReply->disconnect(this);
        m_activeReply->abort();
        m_activeReply->deleteLater();
    }
}

void AiCopilotPanel::buildUi()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // 顶栏
    auto *header = new QFrame(this);
    header->setObjectName(QStringLiteral("aiCopilotHeader"));
    header->setFixedHeight(38);
    auto *headLay = new QHBoxLayout(header);
    headLay->setContentsMargins(10, 4, 8, 4);
    headLay->setSpacing(6);

    auto *spinnerHost = new QWidget(header);
    spinnerHost->setFixedSize(20, 20);
    m_spinner = new WaitingSpinnerWidget(spinnerHost, true, false);
    m_spinner->setNumberOfLines(10);
    m_spinner->setLineLength(4);
    m_spinner->setLineWidth(2);
    m_spinner->setInnerRadius(3);
    m_spinner->setRevolutionsPerSecond(1.4);
    m_spinner->setColor(QColor(0x38, 0xBD, 0xF8));

    auto *title = new QLabel(QStringLiteral("✦ AI 运维副驾"), header);
    QFont tf = title->font();
    tf.setBold(true);
    tf.setPixelSize(13);
    title->setFont(tf);

    m_contextBadge = new QLabel(QStringLiteral("@概览"), header);
    m_contextBadge->setObjectName(QStringLiteral("aiContextBadge"));

    m_settingsBtn = new QToolButton(header);
    m_settingsBtn->setObjectName(QStringLiteral("splitPaneBtn"));
    m_settingsBtn->setText(QStringLiteral("⚙"));
    m_settingsBtn->setToolTip(QStringLiteral("切换内置离线专家引擎 / 在线 OpenAI 兼容大模型 (Ollama/DeepSeek/Qwen)"));
    m_settingsBtn->setFixedSize(24, 24);

    m_clearBtn = new QToolButton(header);
    m_clearBtn->setObjectName(QStringLiteral("splitPaneBtn"));
    m_clearBtn->setText(QStringLiteral("⌫"));
    m_clearBtn->setToolTip(QStringLiteral("清空对话记录"));
    m_clearBtn->setFixedSize(24, 24);

    m_closeBtn = new QToolButton(header);
    m_closeBtn->setObjectName(QStringLiteral("splitPaneBtn"));
    m_closeBtn->setText(QStringLiteral("×"));
    m_closeBtn->setToolTip(QStringLiteral("收起 AI 运维副驾 (Ctrl+J)"));
    m_closeBtn->setFixedSize(24, 24);

    headLay->addWidget(spinnerHost);
    headLay->addWidget(title);
    headLay->addWidget(m_contextBadge);
    headLay->addStretch(1);
    headLay->addWidget(m_settingsBtn);
    headLay->addWidget(m_clearBtn);
    headLay->addWidget(m_closeBtn);
    root->addWidget(header);

    // 主体区
    auto *body = new QWidget(this);
    auto *bodyLay = new QVBoxLayout(body);
    bodyLay->setContentsMargins(10, 8, 10, 10);
    bodyLay->setSpacing(7);

    auto *subRow = new QHBoxLayout;
    m_modeBadge = new QLabel(QStringLiteral("● 引擎：内置离线麒麟专家 + MD4C Markdown"), body);
    m_modeBadge->setProperty("role", QStringLiteral("hint"));
    subRow->addWidget(m_modeBadge);
    subRow->addStretch(1);
    bodyLay->addLayout(subRow);

    // 快捷提示胶囊行
    auto *chipRow = new QHBoxLayout;
    chipRow->setSpacing(5);
    auto makeChip = [&](const QString &label, const QString &prompt) {
        auto *b = new QPushButton(label, body);
        b->setProperty("role", QStringLiteral("aiChip"));
        b->setCursor(Qt::PointingHandCursor);
        connect(b, &QPushButton::clicked, this, [this, prompt]() { submitPrompt(prompt); });
        chipRow->addWidget(b);
    };
    makeChip(QStringLiteral("▸ 巡检脚本"), QStringLiteral("生成麒麟系统负载、内存与僵尸进程巡检 Bash 脚本"));
    makeChip(QStringLiteral("◆ 日志统计"), QStringLiteral("生成 Python3 日志 ERROR/WARN 聚合统计脚本"));
    makeChip(QStringLiteral("✦ 诊断当前"), QStringLiteral("结合当前工具上下文与本机状态给出运维诊断报告"));
    chipRow->addStretch(1);
    bodyLay->addLayout(chipRow);

    m_chatView = new QTextBrowser(body);
    m_chatView->setObjectName(QStringLiteral("aiChatView"));
    m_chatView->setOpenExternalLinks(false);
    bodyLay->addWidget(m_chatView, 1);

    // 代码联动动作条（当 AI 输出包含可执行脚本时自动启用一键注入！）
    m_actionBar = new QFrame(body);
    m_actionBar->setObjectName(QStringLiteral("aiActionBar"));
    auto *actLay = new QHBoxLayout(m_actionBar);
    actLay->setContentsMargins(6, 5, 6, 5);
    actLay->setSpacing(5);

    m_injectScriptBtn = new QPushButton(QStringLiteral("✦ 一键写入「自定义脚本」"), m_actionBar);
    m_injectScriptBtn->setObjectName(QStringLiteral("aiCopilot.injectScriptBtn"));
    m_injectScriptBtn->setProperty("role", QStringLiteral("primary"));
    m_injectScriptBtn->setToolTip(QStringLiteral("将 AI 生成的脚本通过 Intent 总线直接写入「自定义脚本」并自动开启语法高亮"));

    m_sendCompareBtn = new QPushButton(QStringLiteral("◫ 分屏对比"), m_actionBar);
    m_sendCompareBtn->setObjectName(QStringLiteral("aiCopilot.sendCompareBtn"));

    m_copyCodeBtn = new QPushButton(QStringLiteral("复制代码"), m_actionBar);
    m_copyCodeBtn->setObjectName(QStringLiteral("aiCopilot.copyCodeBtn"));

    actLay->addWidget(m_injectScriptBtn, 1);
    actLay->addWidget(m_sendCompareBtn);
    actLay->addWidget(m_copyCodeBtn);
    m_actionBar->hide();
    bodyLay->addWidget(m_actionBar);

    // 底部输入栏
    auto *inputRow = new QHBoxLayout;
    inputRow->setSpacing(6);
    m_inputEdit = new QLineEdit(body);
    m_inputEdit->setObjectName(QStringLiteral("aiCopilot.inputEdit"));
    m_inputEdit->setPlaceholderText(QStringLiteral("输入运维问题或要生成的脚本需求 (Enter 发送)..."));
    m_inputEdit->setMinimumHeight(30);

    m_sendBtn = new QPushButton(QStringLiteral("发送"), body);
    m_sendBtn->setObjectName(QStringLiteral("aiCopilot.sendBtn"));
    m_sendBtn->setProperty("role", QStringLiteral("primary"));
    m_sendBtn->setMinimumHeight(30);

    m_stopBtn = new QPushButton(QStringLiteral("■ 停止"), body);
    m_stopBtn->setObjectName(QStringLiteral("aiCopilot.stopBtn"));
    m_stopBtn->setProperty("role", QStringLiteral("danger"));
    m_stopBtn->setToolTip(QStringLiteral("终止当前流式生成"));
    m_stopBtn->setMinimumHeight(30);
    m_stopBtn->hide();

    inputRow->addWidget(m_inputEdit, 1);
    inputRow->addWidget(m_sendBtn);
    inputRow->addWidget(m_stopBtn);
    bodyLay->addLayout(inputRow);

    root->addWidget(body, 1);

    // 连接
    connect(m_closeBtn, &QToolButton::clicked, this, &AiCopilotPanel::closeRequested);
    connect(m_clearBtn, &QToolButton::clicked, this, [this]() {
        if (m_busy)
            stopGeneration();
        clearConversation();
    });
    connect(m_settingsBtn, &QToolButton::clicked, this, &AiCopilotPanel::openEngineSettingsDialog);
    connect(m_stopBtn, &QPushButton::clicked, this, &AiCopilotPanel::stopGeneration);

    auto sendCurrent = [this]() {
        const QString text = m_inputEdit->text().trimmed();
        if (text.isEmpty() || m_busy)
            return;
        m_inputEdit->clear();
        submitPrompt(text);
    };
    connect(m_sendBtn, &QPushButton::clicked, this, sendCurrent);
    connect(m_inputEdit, &QLineEdit::returnPressed, this, sendCurrent);

    connect(m_injectScriptBtn, &QPushButton::clicked, this, &AiCopilotPanel::injectLatestCodeToCustomScripts);
    connect(m_copyCodeBtn, &QPushButton::clicked, this, [this]() {
        if (m_latestCode.code.isEmpty())
            return;
        if (QClipboard *cb = QApplication::clipboard())
            cb->setText(m_latestCode.code);
        ui::showToast(window(), ui::ToastTone::Success, QStringLiteral("已复制 AI 脚本代码到剪贴板"), 1800);
    });
    connect(m_sendCompareBtn, &QPushButton::clicked, this, [this]() {
        if (!m_platform || m_latestCode.code.isEmpty())
            return;
        QVariantMap payload;
        payload.insert(QStringLiteral("leftText"), m_latestCode.code);
        payload.insert(QStringLiteral("rightText"), QString());
        payload.insert(QStringLiteral("leftLabel"), m_latestCode.title);
        payload.insert(QStringLiteral("rightLabel"), QStringLiteral("待对照修改版"));
        m_platform->servicesFor(QStringLiteral("ai-copilot"))
            .dispatchIntent(QStringLiteral("compare"), QStringLiteral("compare.texts"), payload, true);
    });
}

void AiCopilotPanel::setActiveToolContext(const QString &toolId, const QString &toolTitle)
{
    m_activeToolId = toolId;
    m_activeToolTitle = toolTitle.isEmpty() ? QStringLiteral("概览") : toolTitle;
    if (m_contextBadge)
        m_contextBadge->setText(QStringLiteral("@%1").arg(m_activeToolTitle));
}

void AiCopilotPanel::setContextProvider(std::function<QString()> provider)
{
    m_contextProvider = std::move(provider);
}

void AiCopilotPanel::clearConversation()
{
    if (m_busy)
        return;
    m_messages.clear();
    m_latestCode = ExtractedCode();
    if (m_actionBar)
        m_actionBar->hide();

    ChatMessage welcome;
    welcome.role = QStringLiteral("assistant");
    welcome.isGreeting = true;
    welcome.markdown = QStringLiteral(
        "### ✦ 你好，我是滕王阁 AI 运维副驾\n"
        "当前已融合 **MD4C 高速 Markdown 引擎**、**QSourceHighliter 多语言语法高亮** 与 **实时业务上下文感知**：\n"
        "- **生成与修复脚本**：输入需求自动编写 Bash / Python3 脚本，或一键诊断「自定义脚本」报错并注入新脚本；\n"
        "- **实时上下文诊断**：自动读取当前激活工具状态、本机指标与平台日志输出结构化排障方案；\n"
        "- **在线大模型扩展**：点击右上角 `⚙` 可随时接入本地 Ollama / DeepSeek / Qwen 流式接口。");
    m_messages.append(welcome);
    renderConversation(true);
}

void AiCopilotPanel::refreshTheme()
{
    if (m_spinner)
        m_spinner->setColor(Theme::workbench().primary);
    for (ChatMessage &m : m_messages)
        m.cachedHtml.clear();
    renderConversation(false);
}

void AiCopilotPanel::scheduleRender()
{
    if (m_renderTimer && !m_renderTimer->isActive())
        m_renderTimer->start();
}

void AiCopilotPanel::renderConversation(bool forceBottom)
{
    const bool dark = (Theme::activeMode() == ThemeMode::Dark);
    const QString userCardBg = dark ? QStringLiteral("#172544") : QStringLiteral("#EEF2FF");
    const QString userBorder = dark ? QStringLiteral("#38BDF8") : QStringLiteral("#818CF8");
    const QString aiCardBg = dark ? QStringLiteral("#111827") : QStringLiteral("#FFFFFF");
    const QString aiBorder = dark ? QStringLiteral("#1E293B") : QStringLiteral("#CBD5E1");
    const QString labelCol = dark ? QStringLiteral("#38BDF8") : QStringLiteral("#4F46E5");
    const QString aiLabelCol = dark ? QStringLiteral("#C084FC") : QStringLiteral("#7C3AED");

    QScrollBar *sb = m_chatView->verticalScrollBar();
    const bool wasAtBottom = !sb || sb->maximum() == 0 || (sb->value() >= sb->maximum() - 28);
    const int prevScroll = sb ? sb->value() : 0;

    QString combined;
    const int lastIdx = m_messages.size() - 1;
    for (int i = 0; i < m_messages.size(); ++i) {
        const ChatMessage &m = m_messages.at(i);
        const bool isUser = (m.role == QLatin1String("user"));
        const bool canCache = (i < lastIdx) || !m_busy;
        if (!canCache || m.cachedHtml.isEmpty()) {
            const QString bodyHtml = MarkdownRenderer::toBodyHtml(m.markdown);
            const QString cardHtml = QStringLiteral(
                "<div style='background-color:%1; border:1px solid %2; padding:8px 10px; margin-bottom:8px;'>"
                "<div style='font-size:11px; font-weight:700; color:%3; margin-bottom:4px;'>%4</div>"
                "%5</div>")
                .arg(isUser ? userCardBg : aiCardBg,
                     isUser ? userBorder : aiBorder,
                     isUser ? labelCol : aiLabelCol,
                     isUser ? QStringLiteral("▸ 运维意图") : QStringLiteral("✦ TengWangge AI"),
                     bodyHtml);
            if (canCache)
                m.cachedHtml = cardHtml;
            combined += cardHtml;
        } else {
            combined += m.cachedHtml;
        }
    }

    m_chatView->setHtml(MarkdownRenderer::wrapDocumentHtml(combined, dark));
    if (sb)
        sb->setValue((forceBottom || wasAtBottom) ? sb->maximum() : qMin(prevScroll, sb->maximum()));
}

void AiCopilotPanel::submitPrompt(const QString &prompt)
{
    const QString clean = prompt.trimmed();
    if (clean.isEmpty() || m_busy)
        return;

    m_messages.append(ChatMessage{QStringLiteral("user"), clean, false, QString()});
    m_messages.append(ChatMessage{QStringLiteral("assistant"), QStringLiteral("_正在思考与采集上下文..._"), false, QString()});
    renderConversation(true);

    m_busy = true;
    m_networkTimedOut = false;
    m_sendBtn->setEnabled(false);
    m_sendBtn->hide();
    m_stopBtn->show();
    m_inputEdit->setEnabled(false);
    m_actionBar->hide();
    m_spinner->start();

    if (m_engineMode == EngineMode::OnlineOpenAiCompatible)
        startOnlineResponse(clean);
    else
        startOfflineResponse(clean);
}

void AiCopilotPanel::stopGeneration()
{
    if (!m_busy)
        return;
    m_streamTimer->stop();
    if (m_renderTimer)
        m_renderTimer->stop();
    m_networkTimeoutTimer->stop();
    if (m_activeReply) {
        m_activeReply->disconnect(this);
        m_activeReply->abort();
        m_activeReply->deleteLater();
        m_activeReply.clear();
    }
    if (!m_messages.isEmpty()) {
        QString &lastMd = m_messages.last().markdown;
        if (lastMd == QStringLiteral("_正在思考与采集上下文..._") || lastMd.trimmed().isEmpty())
            lastMd = QStringLiteral("> _已手动停止本次生成。_");
        else
            lastMd += QStringLiteral("\n\n> _[已手动停止生成]_");
        m_messages.last().cachedHtml.clear();
        renderConversation(false);
    }
    finishResponse();
}

void AiCopilotPanel::startOfflineResponse(const QString &prompt)
{
    m_streamTarget = buildOfflineExpertMarkdown(prompt);
    m_streamCursor = 0;
    m_streamTimer->start();
}

void AiCopilotPanel::startOnlineResponse(const QString &prompt)
{
    QNetworkRequest req{QUrl(m_apiEndpoint)};
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    const QString effectiveKey = !m_apiKey.trimmed().isEmpty()
                                     ? m_apiKey.trimmed()
                                     : qEnvironmentVariable("TENGWANGGE_AI_API_KEY").trimmed();
    if (!effectiveKey.isEmpty()) {
        req.setRawHeader("Authorization", QStringLiteral("Bearer %1").arg(effectiveKey).toUtf8());
    }

    QJsonArray msgs;
    QJsonObject sysMsg;
    sysMsg.insert(QStringLiteral("role"), QStringLiteral("system"));
    QString sysPrompt = QStringLiteral(
        "你是滕王阁(TengWangge)国产麒麟Linux桌面平台的AI智能运维副驾。用户当前所在模块：%1。"
        "请用简明专业的简体中文Markdown回答，优先提供可直接执行的 ```bash 或 ```python 脚本。")
        .arg(m_activeToolTitle);
    const QString liveCtx = m_contextProvider ? m_contextProvider().trimmed() : QString();
    if (!liveCtx.isEmpty()) {
        sysPrompt += QStringLiteral("\n\n[当前模块实时上下文]\n%1").arg(liveCtx);
    }
    sysMsg.insert(QStringLiteral("content"), sysPrompt);
    msgs.append(sysMsg);

    // 滑动上下文窗口：剔除初始欢迎语，最多保留最近 10 条且总计不超过 12,000 字符，避免超出本地小模型上下文限制
    constexpr int kMaxHistoryMsgs = 10;
    constexpr int kMaxHistoryChars = 12000;
    QVector<int> selectedIndices;
    int totalChars = 0;
    for (int i = m_messages.size() - 2; i >= 0 && selectedIndices.size() < kMaxHistoryMsgs; --i) {
        const ChatMessage &m = m_messages.at(i);
        if (m.isGreeting)
            continue;
        if (!selectedIndices.isEmpty() && totalChars + m.markdown.size() > kMaxHistoryChars)
            break;
        selectedIndices.prepend(i);
        totalChars += m.markdown.size();
    }
    for (int idx : selectedIndices) {
        QJsonObject o;
        o.insert(QStringLiteral("role"), m_messages.at(idx).role);
        o.insert(QStringLiteral("content"), m_messages.at(idx).markdown);
        msgs.append(o);
    }

    QJsonObject body;
    body.insert(QStringLiteral("model"), m_apiModel);
    body.insert(QStringLiteral("stream"), true);
    body.insert(QStringLiteral("messages"), msgs);

    m_sseBuffer.clear();
    m_messages.last().markdown.clear();
    QNetworkReply *reply = m_net->post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
    m_activeReply = reply;
    m_networkTimeoutTimer->start(m_networkTimeoutMs);

    connect(reply, &QNetworkReply::readyRead, this, [this, reply]() {
        m_networkTimeoutTimer->start(m_networkTimeoutMs);
        m_sseBuffer.append(reply->readAll());
        int nl = -1;
        bool updated = false;
        while ((nl = m_sseBuffer.indexOf('\n')) >= 0) {
            QByteArray line = m_sseBuffer.left(nl).trimmed();
            m_sseBuffer.remove(0, nl + 1);
            if (!line.startsWith("data:"))
                continue;
            const QByteArray payload = line.mid(5).trimmed();
            if (payload == "[DONE]")
                continue;
            const QJsonDocument doc = QJsonDocument::fromJson(payload);
            if (!doc.isObject())
                continue;
            const QJsonArray choices = doc.object().value(QStringLiteral("choices")).toArray();
            if (!choices.isEmpty()) {
                const QJsonObject choice = choices.first().toObject();
                QString delta = choice.value(QStringLiteral("delta")).toObject().value(QStringLiteral("content")).toString();
                if (delta.isEmpty())
                    delta = choice.value(QStringLiteral("message")).toObject().value(QStringLiteral("content")).toString();
                if (!delta.isEmpty() && !m_messages.isEmpty()) {
                    m_messages.last().markdown += delta;
                    m_messages.last().cachedHtml.clear();
                    updated = true;
                }
            }
        }
        if (updated)
            scheduleRender();
    });

    connect(reply, &QNetworkReply::finished, this, [this, reply, prompt]() {
        m_networkTimeoutTimer->stop();
        if (m_renderTimer)
            m_renderTimer->stop();
        const bool failed = (reply->error() != QNetworkReply::NoError);
        const QString errStr = m_networkTimedOut
                                   ? QStringLiteral("连接或流式响应超过 %1 秒超时").arg(m_networkTimeoutMs / 1000.0, 0, 'f', 1)
                                   : reply->errorString();
        const QByteArray rest = reply->readAll();
        reply->deleteLater();
        m_activeReply.clear();

        if (!failed && m_messages.last().markdown.isEmpty() && !rest.isEmpty()) {
            const QJsonDocument doc = QJsonDocument::fromJson(rest);
            const QJsonArray choices = doc.object().value(QStringLiteral("choices")).toArray();
            if (!choices.isEmpty()) {
                m_messages.last().markdown = choices.first().toObject()
                                                 .value(QStringLiteral("message")).toObject()
                                                 .value(QStringLiteral("content")).toString();
            }
        }

        if (m_messages.last().markdown.trimmed().isEmpty()) {
            // 在线接口不可达或首包超时时自动无感回退到内置离线专家引擎，保证离线环境 100% 可用
            m_messages.last().markdown =
                QStringLiteral("> **提示**：在线模型接口（`%1`）暂不可达（%2），已自动切换内置离线麒麟专家引擎为您生成方案：\n\n")
                    .arg(m_apiEndpoint, errStr)
                + buildOfflineExpertMarkdown(prompt);
        } else if (failed) {
            m_messages.last().markdown += QStringLiteral("\n\n> _[流式传输中断：%1]_").arg(errStr);
        }
        m_messages.last().cachedHtml.clear();
        renderConversation(false);
        finishResponse();
    });
}

void AiCopilotPanel::finishResponse()
{
    m_busy = false;
    if (m_renderTimer)
        m_renderTimer->stop();
    m_networkTimeoutTimer->stop();
    m_spinner->stop();
    m_stopBtn->hide();
    m_sendBtn->show();
    m_sendBtn->setEnabled(true);
    m_inputEdit->setEnabled(true);
    renderConversation(false);

    if (m_messages.size() >= 2) {
        const QString userPrompt = m_messages.at(m_messages.size() - 2).markdown;
        const QString aiReply = m_messages.last().markdown;
        m_latestCode = extractCodeBlock(aiReply, userPrompt);
        m_actionBar->setVisible(!m_latestCode.code.trimmed().isEmpty());
    }
    emit responseCompleted();
}

bool AiCopilotPanel::injectLatestCodeToCustomScripts()
{
    if (!m_platform || m_latestCode.code.trimmed().isEmpty())
        return false;
    QVariantMap payload;
    payload.insert(QStringLiteral("name"), m_latestCode.title);
    payload.insert(QStringLiteral("category"), QStringLiteral("AI 生成"));
    payload.insert(QStringLiteral("description"), QStringLiteral("由 AI 运维副驾一键生成并注入"));
    payload.insert(QStringLiteral("interpreter"), m_latestCode.interpreter);
    payload.insert(QStringLiteral("code"), m_latestCode.code);
    m_platform->servicesFor(QStringLiteral("ai-copilot"))
        .dispatchIntent(QStringLiteral("custom-scripts"), QStringLiteral("script.create_from_ai"), payload, false);
    return true;
}

AiCopilotPanel::ExtractedCode AiCopilotPanel::extractCodeBlock(const QString &markdown, const QString &promptHint)
{
    ExtractedCode best;
    int bestScore = -1;
    int pos = 0;
    while (pos < markdown.size()) {
        const int startFence = markdown.indexOf(QStringLiteral("```"), pos);
        if (startFence < 0)
            break;
        const int firstNl = markdown.indexOf(QLatin1Char('\n'), startFence + 3);
        if (firstNl < 0)
            break;
        const QString langTag = markdown.mid(startFence + 3, firstNl - (startFence + 3)).trimmed().toLower();
        const int endFence = markdown.indexOf(QStringLiteral("```"), firstNl + 1);
        if (endFence < 0)
            break;

        const QString body = markdown.mid(firstNl + 1, endFence - (firstNl + 1)).trimmed();
        pos = endFence + 3;
        if (body.isEmpty())
            continue;

        const bool isPy = (langTag == QLatin1String("python") || langTag == QLatin1String("python3")
                           || langTag == QLatin1String("py"));
        const bool isShell = (langTag == QLatin1String("bash") || langTag == QLatin1String("sh")
                              || langTag == QLatin1String("shell") || langTag == QLatin1String("zsh"));
        const bool isDataFmt = (langTag == QLatin1String("json") || langTag == QLatin1String("ini")
                                || langTag == QLatin1String("yaml") || langTag == QLatin1String("yml")
                                || langTag == QLatin1String("toml") || langTag == QLatin1String("xml")
                                || langTag == QLatin1String("csv") || langTag == QLatin1String("diff")
                                || langTag == QLatin1String("html") || langTag == QLatin1String("md")
                                || langTag == QLatin1String("markdown"));

        int score = 0;
        QString interp = QStringLiteral("bash");
        if (isPy) {
            score = 3;
            interp = QStringLiteral("python3");
        } else if (isShell) {
            score = 3;
            interp = QStringLiteral("bash");
        } else if (!isDataFmt) {
            score = 1;
            if (body.startsWith(QLatin1String("import ")) || body.startsWith(QLatin1String("from "))
                || body.contains(QLatin1String("#!/usr/bin/env python"))) {
                interp = QStringLiteral("python3");
            }
        }

        // 优先选择高分可执行脚本块；同分且均为可执行脚本时取最后一段完整实现
        if (score > 0 && score >= bestScore) {
            bestScore = score;
            best.code = body + QLatin1Char('\n');
            best.interpreter = interp;
        }
    }

    if (!best.code.isEmpty()) {
        QString shortHint = promptHint.trimmed();
        if (shortHint.size() > 16)
            shortHint = shortHint.left(16) + QStringLiteral("…");
        best.title = shortHint.isEmpty() ? QStringLiteral("AI 运维脚本") : QStringLiteral("AI：%1").arg(shortHint);
    }
    return best;
}

QString AiCopilotPanel::buildOfflineExpertMarkdown(const QString &prompt) const
{
    const QString lower = prompt.toLower();

    // 采集本机实时快照
    const QString osName = QSysInfo::prettyProductName();
    const QString arch = QSysInfo::currentCpuArchitecture();
    const QString host = QSysInfo::machineHostName();
    const QStorageInfo rootDisk(QStringLiteral("/"));
    QString diskSummary = QStringLiteral("未知");
    if (rootDisk.isValid() && rootDisk.bytesTotal() > 0) {
        const double freeGb = double(rootDisk.bytesAvailable()) / (1024.0 * 1024.0 * 1024.0);
        const double totalGb = double(rootDisk.bytesTotal()) / (1024.0 * 1024.0 * 1024.0);
        diskSummary = QStringLiteral("可用 %1 GB / 总计 %2 GB").arg(freeGb, 0, 'f', 1).arg(totalGb, 0, 'f', 1);
    }

    int errLogCount = 0;
    QString latestErr;
    if (m_platform) {
        const auto entries = m_platform->log()->entries();
        for (const LogEntry &e : entries) {
            if (e.level == LogLevel::Error || e.level == LogLevel::Warning) {
                ++errLogCount;
                latestErr = e.message;
            }
        }
    }

    const QString liveCtx = m_contextProvider ? m_contextProvider().trimmed() : QString();

    if (!liveCtx.isEmpty()
        && (prompt.contains(QStringLiteral("报错")) || prompt.contains(QStringLiteral("修复"))
            || prompt.contains(QStringLiteral("失败")) || prompt.contains(QStringLiteral("诊断"))
            || prompt.contains(QStringLiteral("当前")) || prompt.contains(QStringLiteral("冲突"))
            || prompt.contains(QStringLiteral("差异")) || prompt.contains(QStringLiteral("崩溃"))
            || prompt.contains(QStringLiteral("上下文"))
            || lower.contains(QLatin1String("stderr"))
            || lower.contains(QLatin1String("exit")))) {
        return QStringLiteral(
            "### ✦ 当前模块实时上下文诊断（%1）\n"
            "已采集到当前工作区实时上下文摘要：\n\n"
            "```text\n%2\n```\n\n"
            "| 排查重点 | 建议动作 |\n"
            "| --- | --- |\n"
            "| 1. 语法与依赖校验 | 先执行 `bash -n` / `python3 -m py_compile` 确认无语法或解释器缺失 |\n"
            "| 2. 路径与权限校验 | 检查工作目录、文件属主与 `PATH`（平台已自动隔离便携包库路径） |\n"
            "| 3. 诊断探测脚本 | 点击下方写入并运行以下环境自检脚本定位根因 |\n\n"
            "```bash\n"
            "#!/usr/bin/env bash\n"
            "set -euo pipefail\n"
            "echo \"[1/3] 当前用户与工作目录：$(id -un) @ $(pwd)\"\n"
            "echo \"[2/3] 常用解释器与工具探测：\"\n"
            "for bin in bash python3 gdb tar unzip; do\n"
            "  printf '  %-10s -> %s\\n' \"$bin\" \"$(command -v \"$bin\" 2>/dev/null || echo '未安装')\"\n"
            "done\n"
            "echo \"[3/3] 最近内核/磁盘空间状态：\"\n"
            "df -h . | tail -n 1\n"
            "```\n\n"
            "> 如需深度代码级修复，可在右上角 `⚙` 切换在线大模型（已自动随请求携带上述上下文）。")
            .arg(m_activeToolTitle, liveCtx.left(1200));
    }

    if (lower.contains(QLatin1String("python")) || prompt.contains(QStringLiteral("日志"))) {
        return QStringLiteral(
            "### ◆ Python 3 日志错误聚合分析方案\n"
            "针对当前模块（`%1`），为您生成零依赖 Python 3 日志扫描与 JSON 聚合脚本，支持传入目标目录：\n\n"
            "| 检查项 | 说明 |\n"
            "| --- | --- |\n"
            "| 扫描范围 | 递归扫描 `.log` / `.txt` 文件（默认 `/var/log` 或首个参数） |\n"
            "| 统计维度 | `ERROR` / `WARN` / `FATAL` / `SIGSEGV` 命中频次 Top 10 |\n\n"
            "```python\n"
            "import json, os, re, sys\n"
            "from collections import Counter\n\n"
            "root = sys.argv[1] if len(sys.argv) > 1 else '.'\n"
            "pattern = re.compile(r'\\b(ERROR|WARN|WARNING|FATAL|SIGSEGV)\\b', re.I)\n"
            "file_hits = Counter()\n"
            "level_hits = Counter()\n\n"
            "for dirpath, _, files in os.walk(root):\n"
            "    for fn in files:\n"
            "        if not fn.endswith(('.log', '.txt', '.out')):\n"
            "            continue\n"
            "        full = os.path.join(dirpath, fn)\n"
            "        try:\n"
            "            with open(full, 'r', encoding='utf-8', errors='ignore') as f:\n"
            "                for line in f:\n"
            "                    m = pattern.search(line)\n"
            "                    if m:\n"
            "                        level_hits[m.group(1).upper()] += 1\n"
            "                        file_hits[full] += 1\n"
            "        except OSError:\n"
            "            pass\n\n"
            "print(json.dumps({\n"
            "    'scan_root': os.path.abspath(root),\n"
            "    'levels': dict(level_hits),\n"
            "    'top_files': file_hits.most_common(10),\n"
            "}, ensure_ascii=False, indent=2))\n"
            "```\n\n"
            "点击下方 **「✦ 一键写入自定义脚本」** 即可载入并执行。").arg(m_activeToolTitle);
    }

    if (lower.contains(QLatin1String("sigsegv")) || lower.contains(QLatin1String("core"))
        || prompt.contains(QStringLiteral("崩溃"))) {
        return QStringLiteral(
            "### ✦ Linux Core 转储 (`SIGSEGV`) 自动化排障指南\n"
            "结合 **崩溃分析** 模块流程，建议按以下三步快速锁定空指针/越界现场：\n"
            "1. **核验 Build-ID 符号匹配**：确认可执行文件与 `debuginfo` 未发生版本漂移；\n"
            "2. **提取全线程栈 (`thread apply all bt full`)**：区分崩溃主现场与等待锁线程；\n"
            "3. **一键批处理采样脚本**：\n\n"
            "```bash\n"
            "#!/usr/bin/env bash\n"
            "set -euo pipefail\n"
            "CORE_FILE=\"${1:-/var/crash/core}\"\n"
            "BIN_FILE=\"${2:-}\"\n"
            "echo \"[1] 系统 core_pattern 配置：$(cat /proc/sys/kernel/core_pattern 2>/dev/null || echo N/A)\"\n"
            "if [[ -f \"${CORE_FILE}\" ]]; then\n"
            "  file \"${CORE_FILE}\"\n"
            "  if [[ -n \"${BIN_FILE}\" ]] && command -v gdb >/dev/null 2>&1; then\n"
            "    gdb -batch -ex 'bt 15' -ex 'info registers' \"${BIN_FILE}\" \"${CORE_FILE}\"\n"
            "  fi\n"
            "else\n"
            "  echo \"提示：传入 core 路径与程序路径可执行 gdb 批处理，当前展示 ulimit -c：$(ulimit -c)\"\n"
            "fi\n"
            "```");
    }

    if (prompt.contains(QStringLiteral("达梦")) || prompt.contains(QStringLiteral("金仓"))
        || lower.contains(QLatin1String("dm8")) || lower.contains(QLatin1String("sql"))) {
        return QStringLiteral(
            "### ◆ 国产数据库（达梦 DM8 / 人大金仓 KingbaseES）健康体检脚本\n"
            "自动探测默认监听端口（达梦 `5236` / 金仓 `54321`）、服务进程与数据目录磁盘余量：\n\n"
            "```bash\n"
            "#!/usr/bin/env bash\n"
            "set -euo pipefail\n"
            "echo \"=== [1] 达梦(dmserver) / 金仓(kingbase) 进程探测 ===\"\n"
            "ps -ef | grep -E 'dmserver|kingbase' | grep -v grep || echo \"当前未检测到运行中的 dmserver/kingbase 进程\"\n"
            "echo \"\"\n"
            "echo \"=== [2] 数据库默认端口监听检查 (5236 / 54321) ===\"\n"
            "ss -tlnp 2>/dev/null | grep -E ':5236|:54321' || echo \"5236 / 54321 端口当前未处于 LISTEN 状态\"\n"
            "echo \"\"\n"
            "echo \"=== [3] 存储挂载点空间检查 ===\"\n"
            "df -h /\n"
            "```");
    }

    // 默认：全量主机实时态势诊断 + 麒麟巡检 Bash 脚本（附带当前业务模块上下文）
    const QString ctxBlock = liveCtx.isEmpty()
                                 ? QString()
                                 : QStringLiteral("\n**当前模块实时摘要**：\n```text\n%1\n```\n").arg(liveCtx.left(600));
    return QStringLiteral(
        "### ✦ 本机实时态势快照与全量巡检脚本\n\n"
        "| 遥测维度 | 实时采集值 |\n"
        "| --- | --- |\n"
        "| 主机与系统 | `%1` · `%2` (`%3`) |\n"
        "| 根分区余量 | `%4` |\n"
        "| 当前焦点模块 | `%5` |\n"
        "| 平台告警计数 | `%6 条` %7 |\n"
        "%8\n"
        "已为您生成适配麒麟 KylinSec / openEuler 的一键健康巡检脚本：\n\n"
        "```bash\n"
        "#!/usr/bin/env bash\n"
        "set -euo pipefail\n"
        "echo \"[1/4] 系统与内核：$(uname -srm)\"\n"
        "echo \"[2/4] 负载与运行时长：$(uptime)\"\n"
        "echo \"[3/4] CPU 占用 Top 5 进程：\"\n"
        "ps -eo pid,user,%cpu,%mem,comm --sort=-%cpu 2>/dev/null | head -n 6 || ps aux | head -n 6\n"
        "echo \"[4/4] 僵尸进程(Z)与根分区余量：\"\n"
        "ZOMBIES=$(ps -eo stat | grep -c '^Z' || true)\n"
        "echo \"僵尸进程数：${ZOMBIES}\"\n"
        "df -h / | head -n 5\n"
        "```\n\n"
        "> 点击下方 **「✦ 一键写入自定义脚本」** 即可自动打开语法高亮编辑器并一键运行。")
        .arg(host, osName, arch, diskSummary, m_activeToolTitle)
        .arg(errLogCount)
        .arg(latestErr.isEmpty() ? QStringLiteral("（运行平稳）") : QStringLiteral("（最近：%1）").arg(latestErr.left(28)),
             ctxBlock);
}

QString AiCopilotPanel::configFilePath() const
{
    if (!m_platform)
        return {};
    const QString cfgDir = m_platform->paths().configDir();
    if (cfgDir.isEmpty() || !tw::DataPaths::rootProblem(m_platform->paths().root()).isEmpty())
        return {};
    return QDir(cfgDir).filePath(QStringLiteral("ai_copilot.ini"));
}

void AiCopilotPanel::loadEngineConfig()
{
    const QString path = configFilePath();
    if (path.isEmpty() || !QFile::exists(path))
        return;
    QSettings s(path, QSettings::IniFormat);
    const QString modeStr = s.value(QStringLiteral("engine/mode")).toString();
    if (modeStr == QLatin1String("online"))
        m_engineMode = EngineMode::OnlineOpenAiCompatible;
    else if (modeStr == QLatin1String("offline"))
        m_engineMode = EngineMode::OfflineExpert;

    const QString ep = s.value(QStringLiteral("engine/endpoint")).toString().trimmed();
    if (!ep.isEmpty())
        m_apiEndpoint = ep;
    const QString mdl = s.value(QStringLiteral("engine/model")).toString().trimmed();
    if (!mdl.isEmpty())
        m_apiModel = mdl;
}

void AiCopilotPanel::saveEngineConfig() const
{
    const QString path = configFilePath();
    if (path.isEmpty())
        return;
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSettings s(path, QSettings::IniFormat);
    s.clear();
    s.setValue(QStringLiteral("engine/mode"),
               m_engineMode == EngineMode::OnlineOpenAiCompatible
                   ? QStringLiteral("online")
                   : QStringLiteral("offline"));
    s.setValue(QStringLiteral("engine/endpoint"), m_apiEndpoint);
    s.setValue(QStringLiteral("engine/model"), m_apiModel);
    // 安全红线：绝不将 API Key 写入磁盘配置文件
    s.sync();
    QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
}

void AiCopilotPanel::updateModeBadge()
{
    if (!m_modeBadge)
        return;
    m_modeBadge->setText(m_engineMode == EngineMode::OnlineOpenAiCompatible
                             ? QStringLiteral("● 引擎：在线流式 LLM (%1) + MD4C").arg(m_apiModel)
                             : QStringLiteral("● 引擎：内置离线麒麟专家 + MD4C Markdown"));
}

void AiCopilotPanel::setEngineConfig(EngineMode mode, const QString &endpoint, const QString &model,
                                     const QString &apiKey, bool persist)
{
    m_engineMode = mode;
    if (!endpoint.trimmed().isEmpty())
        m_apiEndpoint = endpoint.trimmed();
    if (!model.trimmed().isEmpty())
        m_apiModel = model.trimmed();
    m_apiKey = apiKey;
    updateModeBadge();
    if (persist)
        saveEngineConfig();
}

void AiCopilotPanel::openEngineSettingsDialog()
{
    QDialog dlg(window());
    dlg.setWindowTitle(QStringLiteral("AI 运维副驾引擎配置"));
    dlg.setMinimumWidth(450);
    auto *lay = new QVBoxLayout(&dlg);

    auto *form = new QFormLayout;
    auto *modeCombo = new QComboBox(&dlg);
    modeCombo->addItem(QStringLiteral("内置离线麒麟专家引擎（零配置 · 内网隔离环境可用）"),
                       static_cast<int>(EngineMode::OfflineExpert));
    modeCombo->addItem(QStringLiteral("在线 OpenAI 兼容流式大模型 (Ollama / DeepSeek / Qwen)"),
                       static_cast<int>(EngineMode::OnlineOpenAiCompatible));
    modeCombo->setCurrentIndex(m_engineMode == EngineMode::OnlineOpenAiCompatible ? 1 : 0);

    auto *urlEdit = new QLineEdit(m_apiEndpoint, &dlg);
    auto *modelEdit = new QLineEdit(m_apiModel, &dlg);
    auto *keyEdit = new QLineEdit(m_apiKey, &dlg);
    keyEdit->setEchoMode(QLineEdit::Password);
    keyEdit->setPlaceholderText(
        QStringLiteral("支持环境变量 TENGWANGGE_AI_API_KEY；仅驻留内存，绝不落盘"));

    form->addRow(QStringLiteral("推理引擎"), modeCombo);
    form->addRow(QStringLiteral("API 地址"), urlEdit);
    form->addRow(QStringLiteral("模型名称"), modelEdit);
    form->addRow(QStringLiteral("API Key"), keyEdit);
    lay->addLayout(form);

    auto *btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    lay->addWidget(btns);

    if (dlg.exec() == QDialog::Accepted) {
        setEngineConfig(static_cast<EngineMode>(modeCombo->currentData().toInt()),
                        urlEdit->text(), modelEdit->text(), keyEdit->text(), true);
    }
}

} // namespace tw
