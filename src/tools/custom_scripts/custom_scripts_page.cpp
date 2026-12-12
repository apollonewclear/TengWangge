#include "tools/custom_scripts/custom_scripts_page.h"

#include "core/process_env.h"
#include "shell/elided_label.h"
#include "shell/page_chrome.h"
#include "shell/theme.h"

#include <qsourcehighliter.h>

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QResizeEvent>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QStyledItemDelegate>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryFile>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextCodec>
#include <QTextCursor>
#include <QTimer>
#include <QUuid>
#include <QVBoxLayout>

#ifdef Q_OS_UNIX
#include <csignal>
#include <unistd.h>
#endif

namespace tw {
namespace {

constexpr int kMaxCapturedOutputChars = 512 * 1024;

class ScriptSubprocess final : public QProcess
{
public:
    using QProcess::QProcess;

protected:
    void setupChildProcess() override
    {
#ifdef Q_OS_UNIX
        // 置于独立进程组，便于在停止/超时时整组回收脚本派生的后台子进程
        ::setpgid(0, 0);
#endif
    }
};

void signalProcessTree(QProcess *proc, bool forceKill)
{
    if (!proc || proc->state() == QProcess::NotRunning)
        return;
#ifdef Q_OS_UNIX
    const qint64 pid = proc->processId();
    if (pid > 0)
        ::kill(-static_cast<pid_t>(pid), forceKill ? SIGKILL : SIGTERM);
#endif
    if (forceKill)
        proc->kill();
    else
        proc->terminate();
}

std::unique_ptr<QTextDecoder> makeLocaleDecoder()
{
    const QTextCodec *codec = QTextCodec::codecForLocale();
    if (!codec)
        codec = QTextCodec::codecForName("UTF-8");
    return codec ? std::unique_ptr<QTextDecoder>(codec->makeDecoder()) : nullptr;
}

class CodeEditorWithLineNumbers final : public QPlainTextEdit
{
public:
    explicit CodeEditorWithLineNumbers(QWidget *parent = nullptr)
        : QPlainTextEdit(parent)
        , m_gutter(new Gutter(this))
    {
        connect(this, &QPlainTextEdit::blockCountChanged, this, [this](int) { updateGutterWidth(); });
        connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect &rect, int dy) {
            if (dy != 0)
                m_gutter->scroll(0, dy);
            else
                m_gutter->update(0, rect.y(), m_gutter->width(), rect.height());
            if (rect.contains(viewport()->rect()))
                updateGutterWidth();
        });
        connect(this, &QPlainTextEdit::cursorPositionChanged, this, [this]() { m_gutter->update(); });
        updateGutterWidth();
    }

    int gutterWidth() const
    {
        int digits = 2;
        int maxLines = qMax(1, blockCount());
        while (maxLines >= 100) {
            maxLines /= 10;
            ++digits;
        }
        return 12 + fontMetrics().horizontalAdvance(QLatin1Char('9')) * digits;
    }

    void paintGutter(QPaintEvent *event)
    {
        const Theme &theme = Theme::workbench();
        QPainter painter(m_gutter);
        painter.fillRect(event->rect(), theme.panelAlt);
        painter.setPen(theme.borderSoft);
        painter.drawLine(m_gutter->width() - 1, event->rect().top(),
                         m_gutter->width() - 1, event->rect().bottom());

        QTextBlock block = firstVisibleBlock();
        int blockNumber = block.blockNumber();
        int top = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
        int bottom = top + qRound(blockBoundingRect(block).height());
        const int curBlock = textCursor().blockNumber();

        QFont f = font();
        f.setPixelSize(11);
        painter.setFont(f);

        while (block.isValid() && top <= event->rect().bottom()) {
            if (block.isVisible() && bottom >= event->rect().top()) {
                painter.setPen(blockNumber == curBlock ? theme.primary : theme.textMuted);
                painter.drawText(0, top, m_gutter->width() - 6, fontMetrics().height(),
                                 Qt::AlignRight | Qt::AlignVCenter, QString::number(blockNumber + 1));
            }
            block = block.next();
            top = bottom;
            bottom = top + qRound(blockBoundingRect(block).height());
            ++blockNumber;
        }
    }

    void refreshGutter()
    {
        updateGutterWidth();
        if (m_gutter)
            m_gutter->update();
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QPlainTextEdit::resizeEvent(event);
        const QRect cr = contentsRect();
        m_gutter->setGeometry(QRect(cr.left(), cr.top(), gutterWidth(), cr.height()));
    }

private:
    class Gutter final : public QWidget
    {
    public:
        explicit Gutter(CodeEditorWithLineNumbers *ed)
            : QWidget(ed), m_ed(ed) {}
        QSize sizeHint() const override { return QSize(m_ed->gutterWidth(), 0); }
    protected:
        void paintEvent(QPaintEvent *event) override { m_ed->paintGutter(event); }
    private:
        CodeEditorWithLineNumbers *m_ed;
    };

    void updateGutterWidth()
    {
        setViewportMargins(gutterWidth(), 0, 0, 0);
    }

    Gutter *m_gutter = nullptr;
};

bool isSensitiveEnvKey(const QString &key)
{
    const QString up = key.toUpper();
    return up.contains(QLatin1String("PASS")) || up.contains(QLatin1String("PWD"))
        || up.contains(QLatin1String("SECRET")) || up.contains(QLatin1String("TOKEN"))
        || up.contains(QLatin1String("KEY"));
}

QString generateScriptId()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces).left(12);
}

QJsonObject itemToJson(const CustomScriptItem &it)
{
    QJsonObject o;
    o.insert(QStringLiteral("id"), it.id);
    o.insert(QStringLiteral("name"), it.name);
    o.insert(QStringLiteral("category"), it.category);
    o.insert(QStringLiteral("description"), it.description);
    o.insert(QStringLiteral("interpreter"), it.interpreter);
    o.insert(QStringLiteral("useFile"), it.useFile);
    o.insert(QStringLiteral("scriptContent"), it.scriptContent);
    o.insert(QStringLiteral("scriptPath"), it.scriptPath);
    o.insert(QStringLiteral("workingDir"), it.workingDir);
    o.insert(QStringLiteral("defaultArgs"), it.defaultArgs);
    o.insert(QStringLiteral("envVars"), it.envVars);
    o.insert(QStringLiteral("timeoutSec"), it.timeoutSec);
    o.insert(QStringLiteral("lastStatus"), it.lastStatus);
    o.insert(QStringLiteral("lastExitCode"), it.lastExitCode);
    o.insert(QStringLiteral("lastElapsedMs"), static_cast<double>(it.lastElapsedMs));
    o.insert(QStringLiteral("lastRunAt"), it.lastRunAt);
    return o;
}

CustomScriptItem itemFromJson(const QJsonObject &o)
{
    CustomScriptItem it;
    it.id = o.value(QStringLiteral("id")).toString();
    if (it.id.isEmpty())
        it.id = generateScriptId();
    it.name = o.value(QStringLiteral("name")).toString(QStringLiteral("未命名功能"));
    it.category = o.value(QStringLiteral("category")).toString(QStringLiteral("自定义"));
    it.description = o.value(QStringLiteral("description")).toString();
    it.interpreter = o.value(QStringLiteral("interpreter")).toString(QStringLiteral("bash"));
    it.useFile = o.value(QStringLiteral("useFile")).toBool(false);
    it.scriptContent = o.value(QStringLiteral("scriptContent")).toString();
    it.scriptPath = o.value(QStringLiteral("scriptPath")).toString();
    it.workingDir = o.value(QStringLiteral("workingDir")).toString();
    it.defaultArgs = o.value(QStringLiteral("defaultArgs")).toString();
    it.envVars = o.value(QStringLiteral("envVars")).toString();
    it.timeoutSec = qBound(0, o.value(QStringLiteral("timeoutSec")).toInt(120), 86400);
    it.lastStatus = o.value(QStringLiteral("lastStatus")).toString();
    it.lastExitCode = o.value(QStringLiteral("lastExitCode")).toInt(0);
    it.lastElapsedMs = static_cast<qint64>(o.value(QStringLiteral("lastElapsedMs")).toDouble(0));
    it.lastRunAt = o.value(QStringLiteral("lastRunAt")).toString();
    return it;
}

QVector<CustomScriptItem> buildSampleScripts()
{
    QVector<CustomScriptItem> list;

    CustomScriptItem s1;
    s1.id = QStringLiteral("sample-sys-health");
    s1.name = QStringLiteral("系统负载与磁盘速查");
    s1.category = QStringLiteral("巡检");
    s1.description = QStringLiteral("一键检查主机名、内核、运行时间、内存与磁盘使用率");
    s1.interpreter = QStringLiteral("bash");
    s1.useFile = false;
    s1.timeoutSec = 30;
    s1.scriptContent = QStringLiteral(
        "#!/usr/bin/env bash\n"
        "set -euo pipefail\n"
        "echo \"[1/3] 主机与内核信息\"\n"
        "uname -a\n"
        "echo \"\"\n"
        "echo \"[2/3] 内存与负载\"\n"
        "uptime || true\n"
        "free -h 2>/dev/null || vm_stat 2>/dev/null | head -n 6 || true\n"
        "echo \"\"\n"
        "echo \"[3/3] 磁盘空间概览\"\n"
        "df -h / | head -n 5\n"
        "echo \"巡检完成！\"\n");
    list.append(s1);

    CustomScriptItem s2;
    s2.id = QStringLiteral("sample-port-check");
    s2.name = QStringLiteral("监听端口与进程体检");
    s2.category = QStringLiteral("诊断");
    s2.description = QStringLiteral("按关键字过滤当前监听端口或进程（支持传参指定关键字）");
    s2.interpreter = QStringLiteral("bash");
    s2.useFile = false;
    s2.defaultArgs = QStringLiteral("ssh");
    s2.timeoutSec = 30;
    s2.scriptContent = QStringLiteral(
        "#!/usr/bin/env bash\n"
        "KEYWORD=\"${1:-ssh}\"\n"
        "echo \"正在按关键字 [${KEYWORD}] 体检进程...\"\n"
        "ps -ef | grep -i -- \"${KEYWORD}\" | grep -v grep | head -n 15 || echo \"未匹配到相关进程\"\n"
        "echo \"体检结束。\"\n");
    list.append(s2);

    CustomScriptItem s3;
    s3.id = QStringLiteral("sample-py-summary");
    s3.name = QStringLiteral("Python 环境与 JSON 校验");
    s3.category = QStringLiteral("运维");
    s3.description = QStringLiteral("使用 Python 3 输出当前运行环境、时间戳与结构化 JSON 摘要");
    s3.interpreter = QStringLiteral("python3");
    s3.useFile = false;
    s3.timeoutSec = 30;
    s3.scriptContent = QStringLiteral(
        "import json, os, platform, sys, time\n"
        "info = {\n"
        "    'python': sys.version.split()[0],\n"
        "    'platform': platform.platform(),\n"
        "    'cwd': os.getcwd(),\n"
        "    'args': sys.argv[1:],\n"
        "    'timestamp': time.strftime('%Y-%m-%d %H:%M:%S'),\n"
        "}\n"
        "print(json.dumps(info, ensure_ascii=False, indent=2))\n");
    list.append(s3);

    return list;
}

} // namespace

CustomScriptsPage::CustomScriptsPage(const ToolServices &services, const QString &dataDir,
                                     QWidget *dialogParent, QWidget *parent)
    : QWidget(parent)
    , m_services(services)
    , m_dataDir(dataDir)
    , m_dialogParent(dialogParent)
{
    setObjectName(QStringLiteral("customScriptsPage"));

    m_tickTimer = new QTimer(this);
    m_tickTimer->setInterval(200);
    connect(m_tickTimer, &QTimer::timeout, this, &CustomScriptsPage::onElapsedTick);

    m_timeoutTimer = new QTimer(this);
    m_timeoutTimer->setSingleShot(true);
    connect(m_timeoutTimer, &QTimer::timeout, this, &CustomScriptsPage::onTimeout);

    buildUi();
    loadFromDisk();
    loadHistoryFromDisk();
    rebuildList();
    refreshHistoryTable();
    if (!m_items.isEmpty())
        selectScriptById(m_items.first().id);
    else
        loadEditorFromIndex(-1);
    updateControls();
}

CustomScriptsPage::~CustomScriptsPage()
{
    abort();
}

void CustomScriptsPage::buildUi()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(10, 8, 10, 8);
    root->setSpacing(8);

    auto *mainSplit = ui::makeSplitter(Qt::Horizontal, this);

    // ==================== 左侧：自定义功能列表 ====================
    auto *leftPanel = new QWidget(mainSplit);
    leftPanel->setMinimumWidth(205);
    auto *leftLay = new QVBoxLayout(leftPanel);
    leftLay->setContentsMargins(0, 0, 4, 0);
    leftLay->setSpacing(6);

    auto *leftTopBar = new QHBoxLayout;
    leftTopBar->setSpacing(4);
    m_newBtn = new QPushButton(QStringLiteral("+ 新建"), leftPanel);
    m_newBtn->setObjectName(QStringLiteral("customScripts.newBtn"));
    m_newBtn->setProperty("role", QStringLiteral("primary"));
    m_newBtn->setToolTip(QStringLiteral("手动新增一个自定义脚本功能"));

    m_importBtn = new QPushButton(QStringLiteral("导入脚本"), leftPanel);
    m_importBtn->setObjectName(QStringLiteral("customScripts.importBtn"));
    m_importBtn->setToolTip(QStringLiteral("从本地选择 .sh / .py 脚本文件直接新增为功能"));

    m_sampleBtn = new QPushButton(QStringLiteral("示例"), leftPanel);
    m_sampleBtn->setObjectName(QStringLiteral("customScripts.sampleBtn"));
    m_sampleBtn->setToolTip(QStringLiteral("加载 3 个开箱即用的运维/巡检示例脚本"));

    m_revertSampleBtn = new QPushButton(QStringLiteral("回退"), leftPanel);
    m_revertSampleBtn->setObjectName(QStringLiteral("customScripts.revertSampleBtn"));
    m_revertSampleBtn->setToolTip(QStringLiteral("恢复加载示例前的自定义功能列表"));
    m_revertSampleBtn->setEnabled(false);

    leftTopBar->addWidget(m_newBtn);
    leftTopBar->addWidget(m_importBtn);
    leftTopBar->addWidget(m_sampleBtn);
    leftTopBar->addWidget(m_revertSampleBtn);
    leftLay->addLayout(leftTopBar);

    auto *filterRow = new QHBoxLayout;
    filterRow->setSpacing(4);
    m_searchEdit = new QLineEdit(leftPanel);
    m_searchEdit->setObjectName(QStringLiteral("customScripts.searchEdit"));
    m_searchEdit->setPlaceholderText(QStringLiteral("搜索功能名、分类或说明..."));
    m_searchEdit->setClearButtonEnabled(true);

    m_catFilterCombo = new QComboBox(leftPanel);
    m_catFilterCombo->setObjectName(QStringLiteral("customScripts.catFilter"));
    m_catFilterCombo->setMinimumWidth(88);
    m_catFilterCombo->addItems(QStringList{QStringLiteral("全部分类"), QStringLiteral("自定义"),
                                           QStringLiteral("AI 生成"), QStringLiteral("巡检"),
                                           QStringLiteral("运维"), QStringLiteral("诊断")});
    filterRow->addWidget(m_searchEdit, 1);
    filterRow->addWidget(m_catFilterCombo, 0);
    leftLay->addLayout(filterRow);

    m_scriptList = new QListWidget(leftPanel);
    m_scriptList->setObjectName(QStringLiteral("customScripts.list"));
    m_scriptList->setContextMenuPolicy(Qt::CustomContextMenu);
    m_scriptList->setAlternatingRowColors(true);
    m_scriptList->setSpacing(2);
    leftLay->addWidget(m_scriptList, 1);

    auto *leftBottomBar = new QHBoxLayout;
    leftBottomBar->setSpacing(4);
    m_dupBtn = new QPushButton(QStringLiteral("复制"), leftPanel);
    m_dupBtn->setObjectName(QStringLiteral("customScripts.dupBtn"));
    m_delBtn = new QPushButton(QStringLiteral("删除"), leftPanel);
    m_delBtn->setObjectName(QStringLiteral("customScripts.delBtn"));
    m_delBtn->setProperty("role", QStringLiteral("danger"));
    m_importListBtn = new QPushButton(QStringLiteral("导入清单"), leftPanel);
    m_importListBtn->setObjectName(QStringLiteral("customScripts.importListBtn"));
    m_importListBtn->setToolTip(QStringLiteral("从 JSON 功能清单批量合并导入团队共享脚本"));
    m_exportListBtn = new QPushButton(QStringLiteral("导出清单"), leftPanel);
    m_exportListBtn->setObjectName(QStringLiteral("customScripts.exportListBtn"));
    leftBottomBar->addWidget(m_dupBtn);
    leftBottomBar->addWidget(m_delBtn);
    leftBottomBar->addStretch(1);
    leftBottomBar->addWidget(m_importListBtn);
    leftBottomBar->addWidget(m_exportListBtn);
    leftLay->addLayout(leftBottomBar);

    // ==================== 右侧：配置区 + 实时执行过程与结果区 ====================
    auto *rightPanel = new QWidget(mainSplit);
    rightPanel->setMinimumWidth(420);
    auto *rightLay = new QVBoxLayout(rightPanel);
    rightLay->setContentsMargins(4, 0, 0, 0);
    rightLay->setSpacing(6);

    // 顶部动作栏
    auto *actionHeader = new QHBoxLayout;
    actionHeader->setSpacing(6);
    m_titleLabel = new ElidedLabel(rightPanel);
    m_titleLabel->setObjectName(QStringLiteral("customScripts.titleLabel"));
    m_titleLabel->setFullText(QStringLiteral("请先新建或选择一个脚本功能"));
    m_titleLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    QFont tf = m_titleLabel->font();
    tf.setBold(true);
    tf.setPixelSize(14);
    m_titleLabel->setFont(tf);

    m_catBadge = new QLabel(QStringLiteral("自定义"), rightPanel);
    m_catBadge->setProperty("role", QStringLiteral("hint"));

    m_runBtn = new QPushButton(QStringLiteral("▶ 执行脚本"), rightPanel);
    m_runBtn->setObjectName(QStringLiteral("customScripts.runBtn"));
    m_runBtn->setProperty("role", QStringLiteral("primary"));

    m_stopBtn = new QPushButton(QStringLiteral("■ 停止"), rightPanel);
    m_stopBtn->setObjectName(QStringLiteral("customScripts.stopBtn"));
    m_stopBtn->setProperty("role", QStringLiteral("danger"));
    m_stopBtn->setEnabled(false);

    m_saveBtn = new QPushButton(QStringLiteral("保存"), rightPanel);
    m_saveBtn->setObjectName(QStringLiteral("customScripts.saveBtn"));

    m_compareBtn = new QPushButton(QStringLiteral("分屏对比输出"), rightPanel);
    m_compareBtn->setObjectName(QStringLiteral("customScripts.compareBtn"));
    m_compareBtn->setToolTip(QStringLiteral("将本次执行输出与上次输出发送到右侧「文件对比」分屏对照"));
    m_compareBtn->setEnabled(false);

    actionHeader->addWidget(m_titleLabel, 1);
    actionHeader->addWidget(m_catBadge);
    actionHeader->addWidget(m_runBtn);
    actionHeader->addWidget(m_stopBtn);
    actionHeader->addWidget(m_saveBtn);
    actionHeader->addWidget(m_compareBtn);
    rightLay->addLayout(actionHeader);

    auto *rightSplit = ui::makeSplitter(Qt::Vertical, rightPanel);

    // 上半区：配置 Tab + 历史 Tab
    m_topTabs = new QTabWidget(rightSplit);
    m_topTabs->setObjectName(QStringLiteral("customScripts.topTabs"));

    auto *configTab = new QWidget(m_topTabs);
    auto *cfgLay = new QVBoxLayout(configTab);
    cfgLay->setContentsMargins(8, 8, 8, 6);
    cfgLay->setSpacing(6);

    auto *formGrid = new QGridLayout;
    formGrid->setHorizontalSpacing(8);
    formGrid->setVerticalSpacing(5);

    m_nameEdit = new QLineEdit(configTab);
    m_nameEdit->setObjectName(QStringLiteral("customScripts.nameEdit"));
    m_nameEdit->setPlaceholderText(QStringLiteral("例如：检查核心进程状态"));

    m_categoryCombo = new QComboBox(configTab);
    m_categoryCombo->setObjectName(QStringLiteral("customScripts.categoryCombo"));
    m_categoryCombo->setEditable(true);
    m_categoryCombo->addItems(QStringList{QStringLiteral("自定义"), QStringLiteral("AI 生成"),
                                          QStringLiteral("巡检"), QStringLiteral("运维"),
                                          QStringLiteral("诊断")});

    m_interpCombo = new QComboBox(configTab);
    m_interpCombo->setObjectName(QStringLiteral("customScripts.interpCombo"));
    m_interpCombo->addItem(QStringLiteral("Bash (bash)"), QStringLiteral("bash"));
    m_interpCombo->addItem(QStringLiteral("Shell (sh)"), QStringLiteral("sh"));
    m_interpCombo->addItem(QStringLiteral("Python 3 (python3)"), QStringLiteral("python3"));
    m_interpCombo->addItem(QStringLiteral("直接执行文件"), QStringLiteral("direct"));

    m_timeoutSpin = new QSpinBox(configTab);
    m_timeoutSpin->setObjectName(QStringLiteral("customScripts.timeoutSpin"));
    m_timeoutSpin->setRange(0, 86400);
    m_timeoutSpin->setValue(120);
    m_timeoutSpin->setSuffix(QStringLiteral(" 秒"));
    m_timeoutSpin->setSpecialValueText(QStringLiteral("不限"));

    m_descEdit = new QLineEdit(configTab);
    m_descEdit->setObjectName(QStringLiteral("customScripts.descEdit"));
    m_descEdit->setPlaceholderText(QStringLiteral("简短描述该功能的用途与注意事项"));

    m_argsEdit = new QLineEdit(configTab);
    m_argsEdit->setObjectName(QStringLiteral("customScripts.argsEdit"));
    m_argsEdit->setPlaceholderText(QStringLiteral("可选运行参数，空格分隔（支持引号），如：--env prod \"my arg\""));

    m_envVarsEdit = new QLineEdit(configTab);
    m_envVarsEdit->setObjectName(QStringLiteral("customScripts.envVarsEdit"));
    m_envVarsEdit->setPlaceholderText(QStringLiteral("可选环境变量，分号分隔，如：APP_ENV=prod;LANG=zh_CN.UTF-8"));

    auto *workDirWrap = new QWidget(configTab);
    auto *workDirLay = new QHBoxLayout(workDirWrap);
    workDirLay->setContentsMargins(0, 0, 0, 0);
    workDirLay->setSpacing(4);
    m_workDirEdit = new QLineEdit(workDirWrap);
    m_workDirEdit->setObjectName(QStringLiteral("customScripts.workDirEdit"));
    m_workDirEdit->setPlaceholderText(QStringLiteral("留空则使用当前工作目录"));
    m_browseWorkDirBtn = new QPushButton(QStringLiteral("浏览"), workDirWrap);
    workDirLay->addWidget(m_workDirEdit, 1);
    workDirLay->addWidget(m_browseWorkDirBtn);

    formGrid->addWidget(new QLabel(QStringLiteral("功能名称")), 0, 0);
    formGrid->addWidget(m_nameEdit, 0, 1);
    formGrid->addWidget(new QLabel(QStringLiteral("分类")), 0, 2);
    formGrid->addWidget(m_categoryCombo, 0, 3);
    formGrid->addWidget(new QLabel(QStringLiteral("解释器")), 0, 4);
    formGrid->addWidget(m_interpCombo, 0, 5);

    formGrid->addWidget(new QLabel(QStringLiteral("运行参数")), 1, 0);
    formGrid->addWidget(m_argsEdit, 1, 1);
    formGrid->addWidget(new QLabel(QStringLiteral("工作目录")), 1, 2);
    formGrid->addWidget(workDirWrap, 1, 3);
    formGrid->addWidget(new QLabel(QStringLiteral("超时")), 1, 4);
    formGrid->addWidget(m_timeoutSpin, 1, 5);

    formGrid->addWidget(new QLabel(QStringLiteral("功能说明")), 2, 0);
    formGrid->addWidget(m_descEdit, 2, 1, 1, 2);
    formGrid->addWidget(new QLabel(QStringLiteral("环境变量")), 2, 3);
    formGrid->addWidget(m_envVarsEdit, 2, 4, 1, 2);
    formGrid->setColumnStretch(1, 2);
    formGrid->setColumnStretch(3, 2);
    formGrid->setColumnStretch(5, 1);
    cfgLay->addLayout(formGrid);

    // 脚本来源切换行
    auto *srcModeRow = new QHBoxLayout;
    srcModeRow->setSpacing(10);
    m_inlineRadio = new QRadioButton(QStringLiteral("内联脚本代码"), configTab);
    m_inlineRadio->setObjectName(QStringLiteral("customScripts.inlineRadio"));
    m_inlineRadio->setChecked(true);
    m_fileRadio = new QRadioButton(QStringLiteral("外部脚本文件"), configTab);
    m_fileRadio->setObjectName(QStringLiteral("customScripts.fileRadio"));
    m_loadFileBtn = new QPushButton(QStringLiteral("从文件载入代码"), configTab);
    m_loadFileBtn->setToolTip(QStringLiteral("读取本地脚本文件内容填入下方编辑器"));

    srcModeRow->addWidget(new QLabel(QStringLiteral("脚本来源：")));
    srcModeRow->addWidget(m_inlineRadio);
    srcModeRow->addWidget(m_fileRadio);
    srcModeRow->addStretch(1);
    srcModeRow->addWidget(m_loadFileBtn);
    cfgLay->addLayout(srcModeRow);

    m_fileRow = new QWidget(configTab);
    auto *fileRowLay = new QHBoxLayout(m_fileRow);
    fileRowLay->setContentsMargins(0, 0, 0, 0);
    fileRowLay->setSpacing(6);
    m_scriptPathEdit = new QLineEdit(m_fileRow);
    m_scriptPathEdit->setObjectName(QStringLiteral("customScripts.scriptPathEdit"));
    m_scriptPathEdit->setPlaceholderText(QStringLiteral("选择或输入外部脚本路径（.sh / .py / 可执行文件）"));
    m_browseScriptBtn = new QPushButton(QStringLiteral("选择文件"), m_fileRow);
    fileRowLay->addWidget(new QLabel(QStringLiteral("脚本路径")));
    fileRowLay->addWidget(m_scriptPathEdit, 1);
    fileRowLay->addWidget(m_browseScriptBtn);
    m_fileRow->hide();
    cfgLay->addWidget(m_fileRow);

    m_scriptEditor = new CodeEditorWithLineNumbers(configTab);
    m_scriptEditor->setObjectName(QStringLiteral("customScripts.scriptEditor"));
    QFont monoFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    monoFont.setPixelSize(12);
    m_scriptEditor->setFont(monoFont);
    m_scriptEditor->setTabStopDistance(QFontMetricsF(monoFont).horizontalAdvance(QLatin1Char(' ')) * 4);
    m_scriptEditor->setPlaceholderText(QStringLiteral("#!/usr/bin/env bash\necho \"开始执行自定义脚本...\"\n"));
    m_highlighter = new QSourceHighlite::QSourceHighliter(
        m_scriptEditor->document(),
        Theme::activeMode() == ThemeMode::Dark ? QSourceHighlite::QSourceHighliter::Themes::AiCyberDark
                                               : QSourceHighlite::QSourceHighliter::Themes::AiDaylight);
    m_highlighter->setCurrentLanguage(QSourceHighlite::QSourceHighliter::CodeBash);
    cfgLay->addWidget(m_scriptEditor, 1);

    m_topTabs->addTab(configTab, QStringLiteral("功能与脚本配置"));

    // Tab 2：执行历史
    m_historyTable = new QTableWidget(0, 5, m_topTabs);
    m_historyTable->setObjectName(QStringLiteral("customScripts.historyTable"));
    m_historyTable->setHorizontalHeaderLabels(
        QStringList{QStringLiteral("执行时间"), QStringLiteral("功能名称"),
                    QStringLiteral("执行状态"), QStringLiteral("退出码"), QStringLiteral("耗时")});
    m_historyTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_historyTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_historyTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_historyTable->verticalHeader()->setVisible(false);
    m_historyTable->horizontalHeader()->setStretchLastSection(true);
    m_historyTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_historyTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_historyTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_historyTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    m_historyTable->setItemDelegateForColumn(2, ui::makeStatusPillDelegate(m_historyTable));
    m_topTabs->addTab(m_historyTable, QStringLiteral("执行历史 (0)"));

    // 下半区：实时执行过程与返回结果面板
    auto *outPanel = new QWidget(rightSplit);
    auto *outLay = new QVBoxLayout(outPanel);
    outLay->setContentsMargins(0, 4, 0, 0);
    outLay->setSpacing(4);

    auto *outHeader = new QHBoxLayout;
    outHeader->setSpacing(5);
    auto *outTitle = new QLabel(QStringLiteral("执行输出"), outPanel);
    QFont otf = outTitle->font();
    otf.setBold(true);
    outTitle->setFont(otf);

    m_runStateLabel = new QLabel(QStringLiteral("● 就绪"), outPanel);
    m_runStateLabel->setObjectName(QStringLiteral("customScripts.runStateLabel"));
    m_exitCodeLabel = new QLabel(QStringLiteral("退出码：-"), outPanel);
    m_exitCodeLabel->setObjectName(QStringLiteral("customScripts.exitCodeLabel"));
    m_exitCodeLabel->setProperty("role", QStringLiteral("hint"));
    m_elapsedLabel = new QLabel(QStringLiteral("耗时：-"), outPanel);
    m_elapsedLabel->setObjectName(QStringLiteral("customScripts.elapsedLabel"));
    m_elapsedLabel->setProperty("role", QStringLiteral("hint"));

    m_outputFilterCombo = new QComboBox(outPanel);
    m_outputFilterCombo->setObjectName(QStringLiteral("customScripts.outputFilter"));
    m_outputFilterCombo->addItems(QStringList{QStringLiteral("全部"), QStringLiteral("仅标准输出"),
                                              QStringLiteral("仅错误输出")});

    m_aiDiagnoseBtn = new QPushButton(QStringLiteral("✦ AI 诊断"), outPanel);
    m_aiDiagnoseBtn->setObjectName(QStringLiteral("customScripts.aiDiagnoseBtn"));
    m_aiDiagnoseBtn->setToolTip(QStringLiteral("将当前脚本代码、退出码与输出日志发送给 AI 副驾进行故障根因诊断"));
    m_aiDiagnoseBtn->setEnabled(false);

    m_clearOutBtn = new QPushButton(QStringLiteral("清空"), outPanel);
    m_copyOutBtn = new QPushButton(QStringLiteral("复制"), outPanel);
    m_copyOutBtn->setToolTip(QStringLiteral("复制当前执行输出到剪贴板"));
    m_exportOutBtn = new QPushButton(QStringLiteral("导出"), outPanel);
    m_exportOutBtn->setToolTip(QStringLiteral("导出完整执行结果日志文件"));

    outHeader->addWidget(outTitle);
    outHeader->addWidget(m_runStateLabel);
    outHeader->addWidget(m_exitCodeLabel);
    outHeader->addWidget(m_elapsedLabel);
    outHeader->addStretch(1);
    outHeader->addWidget(m_outputFilterCombo);
    outHeader->addWidget(m_aiDiagnoseBtn);
    outHeader->addWidget(m_clearOutBtn);
    outHeader->addWidget(m_copyOutBtn);
    outHeader->addWidget(m_exportOutBtn);
    outLay->addLayout(outHeader);

    m_outputView = new QPlainTextEdit(outPanel);
    m_outputView->setObjectName(QStringLiteral("customScripts.outputView"));
    m_outputView->setReadOnly(true);
    m_outputView->setMaximumBlockCount(4000);
    m_outputView->setFont(monoFont);
    m_outputView->setPlaceholderText(QStringLiteral("点击上方「▶ 执行脚本」后，此处将实时流式展示执行过程、标准输出、错误输出与最终退出结果..."));
    outLay->addWidget(m_outputView, 1);

    rightSplit->addWidget(m_topTabs);
    rightSplit->addWidget(outPanel);
    rightSplit->setStretchFactor(0, 5);
    rightSplit->setStretchFactor(1, 4);
    rightSplit->setSizes({330, 250});
    rightLay->addWidget(rightSplit, 1);

    mainSplit->addWidget(leftPanel);
    mainSplit->addWidget(rightPanel);
    mainSplit->setStretchFactor(0, 0);
    mainSplit->setStretchFactor(1, 1);
    mainSplit->setSizes({216, 860});
    root->addWidget(mainSplit, 1);

    // ==================== 信号连接 ====================
    connect(m_newBtn, &QPushButton::clicked, this, &CustomScriptsPage::createNewScript);
    connect(m_importBtn, &QPushButton::clicked, this, &CustomScriptsPage::importScriptFile);
    connect(m_sampleBtn, &QPushButton::clicked, this, &CustomScriptsPage::loadSample);
    connect(m_revertSampleBtn, &QPushButton::clicked, this, &CustomScriptsPage::revertSample);
    connect(m_dupBtn, &QPushButton::clicked, this, &CustomScriptsPage::duplicateCurrentScript);
    connect(m_delBtn, &QPushButton::clicked, this, &CustomScriptsPage::deleteCurrentScript);
    connect(m_importListBtn, &QPushButton::clicked, this, &CustomScriptsPage::importScriptsJson);
    connect(m_exportListBtn, &QPushButton::clicked, this, &CustomScriptsPage::exportScriptsJson);

    connect(m_searchEdit, &QLineEdit::textChanged, this, &CustomScriptsPage::rebuildList);
    connect(m_catFilterCombo, &QComboBox::currentTextChanged, this, &CustomScriptsPage::rebuildList);
    connect(m_scriptList, &QListWidget::currentRowChanged, this, [this](int row) {
        if (m_loadingEditor)
            return;
        if (row < 0) {
            loadEditorFromIndex(-1);
            return;
        }
        if (QListWidgetItem *it = m_scriptList->item(row)) {
            const int idx = indexById(it->data(Qt::UserRole).toString());
            if (commitEditorToCurrent() && !m_sampleActive)
                saveToDisk();
            loadEditorFromIndex(idx);
        }
    });
    connect(m_scriptList, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QListWidgetItem *it = m_scriptList->itemAt(pos);
        if (!it)
            return;
        m_scriptList->setCurrentItem(it);
        QMenu menu(this);
        QAction *runAct = menu.addAction(QStringLiteral("▶ 执行该功能"));
        runAct->setEnabled(!m_running);
        QAction *dupAct = menu.addAction(QStringLiteral("复制功能"));
        QAction *delAct = menu.addAction(QStringLiteral("删除功能"));
        delAct->setEnabled(!m_running);
        QAction *chosen = menu.exec(m_scriptList->mapToGlobal(pos));
        if (chosen == runAct)
            runCurrentScript();
        else if (chosen == dupAct)
            duplicateCurrentScript();
        else if (chosen == delAct)
            deleteCurrentScript();
    });

    connect(m_runBtn, &QPushButton::clicked, this, &CustomScriptsPage::runCurrentScript);
    connect(m_stopBtn, &QPushButton::clicked, this, &CustomScriptsPage::stopCurrentScript);
    connect(m_saveBtn, &QPushButton::clicked, this, [this]() {
        if (!commitEditorToCurrent())
            return;
        QString err;
        if (saveToDisk(&err)) {
            rebuildList();
            m_services.showStatus(StatusState::Success, QStringLiteral("已保存自定义脚本配置"));
            ui::showToast(this, ui::ToastTone::Success, QStringLiteral("已保存脚本配置"), 1800);
        } else {
            m_services.showStatus(StatusState::Error, QStringLiteral("保存失败：%1").arg(err));
        }
    });
    connect(m_compareBtn, &QPushButton::clicked, this, &CustomScriptsPage::compareOutputInSplit);

    connect(m_inlineRadio, &QRadioButton::toggled, this, &CustomScriptsPage::updateSourceModeUi);
    connect(m_interpCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int) { refreshSyntaxTheme(); });
    connect(m_browseScriptBtn, &QPushButton::clicked, this, &CustomScriptsPage::browseScriptFile);
    connect(m_browseWorkDirBtn, &QPushButton::clicked, this, &CustomScriptsPage::browseWorkingDir);
    connect(m_loadFileBtn, &QPushButton::clicked, this, &CustomScriptsPage::loadFileIntoInlineEditor);

    connect(m_historyTable, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) {
        if (row >= 0)
            showHistoryRecord(row);
    });

    connect(m_outputFilterCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &CustomScriptsPage::renderFilteredOutput);
    connect(m_aiDiagnoseBtn, &QPushButton::clicked, this, &CustomScriptsPage::diagnoseWithAi);
    connect(m_clearOutBtn, &QPushButton::clicked, this, &CustomScriptsPage::clearOutput);
    connect(m_copyOutBtn, &QPushButton::clicked, this, &CustomScriptsPage::copyOutput);
    connect(m_exportOutBtn, &QPushButton::clicked, this, &CustomScriptsPage::exportOutput);
}

QString CustomScriptsPage::storageFilePath() const
{
    return QDir(m_dataDir).filePath(QStringLiteral("scripts.json"));
}

QString CustomScriptsPage::historyFilePath() const
{
    return QDir(m_dataDir).filePath(QStringLiteral("history.json"));
}

void CustomScriptsPage::loadHistoryFromDisk()
{
    m_history.clear();
    QFile f(historyFilePath());
    if (!f.exists() || !f.open(QIODevice::ReadOnly))
        return;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject())
        return;
    const QJsonArray arr = doc.object().value(QStringLiteral("records")).toArray();
    for (const QJsonValue &v : arr) {
        if (!v.isObject())
            continue;
        const QJsonObject o = v.toObject();
        ScriptRunRecord r;
        r.runTime = o.value(QStringLiteral("runTime")).toString();
        r.scriptId = o.value(QStringLiteral("scriptId")).toString();
        r.scriptName = o.value(QStringLiteral("scriptName")).toString();
        r.status = o.value(QStringLiteral("status")).toString();
        r.exitCode = o.value(QStringLiteral("exitCode")).toInt(0);
        r.elapsedMs = static_cast<qint64>(o.value(QStringLiteral("elapsedMs")).toDouble(0));
        r.fullLog = o.value(QStringLiteral("fullLog")).toString();
        r.stdoutText = o.value(QStringLiteral("stdoutText")).toString();
        r.stderrText = o.value(QStringLiteral("stderrText")).toString();
        m_history.append(r);
        if (m_history.size() >= 30)
            break;
    }
}

void CustomScriptsPage::saveHistoryToDisk() const
{
    if (m_dataDir.isEmpty())
        return;
    QDir().mkpath(m_dataDir);
    constexpr int kMaxPersistedLogChars = 16 * 1024;
    QJsonArray arr;
    for (const ScriptRunRecord &r : m_history) {
        QJsonObject o;
        o.insert(QStringLiteral("runTime"), r.runTime);
        o.insert(QStringLiteral("scriptId"), r.scriptId);
        o.insert(QStringLiteral("scriptName"), r.scriptName);
        o.insert(QStringLiteral("status"), r.status);
        o.insert(QStringLiteral("exitCode"), r.exitCode);
        o.insert(QStringLiteral("elapsedMs"), static_cast<double>(r.elapsedMs));
        o.insert(QStringLiteral("fullLog"), r.fullLog.left(kMaxPersistedLogChars));
        o.insert(QStringLiteral("stdoutText"), r.stdoutText.left(kMaxPersistedLogChars));
        o.insert(QStringLiteral("stderrText"), r.stderrText.left(kMaxPersistedLogChars));
        arr.append(o);
    }
    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("records"), arr);
    QSaveFile sf(historyFilePath());
    if (!sf.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return;
    sf.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
    if (sf.commit())
        QFile::setPermissions(historyFilePath(), QFileDevice::ReadOwner | QFileDevice::WriteOwner);
}

void CustomScriptsPage::persistPendingEdits()
{
    if (m_sampleActive)
        return;
    if (commitEditorToCurrent())
        saveToDisk();
}

void CustomScriptsPage::loadFromDisk()
{
    m_items.clear();
    QFile f(storageFilePath());
    if (!f.exists() || !f.open(QIODevice::ReadOnly))
        return;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject())
        return;
    const QJsonArray arr = doc.object().value(QStringLiteral("scripts")).toArray();
    for (const QJsonValue &v : arr) {
        if (v.isObject())
            m_items.append(itemFromJson(v.toObject()));
    }
}

bool CustomScriptsPage::saveToDisk(QString *error) const
{
    if (m_dataDir.isEmpty())
        return false;
    QDir().mkpath(m_dataDir);
    QJsonArray arr;
    for (const CustomScriptItem &it : m_items)
        arr.append(itemToJson(it));
    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("scripts"), arr);

    QSaveFile sf(storageFilePath());
    if (!sf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error)
            *error = sf.errorString();
        return false;
    }
    sf.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!sf.commit()) {
        if (error)
            *error = sf.errorString();
        return false;
    }
    QFile::setPermissions(storageFilePath(), QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return true;
}

int CustomScriptsPage::indexById(const QString &id) const
{
    for (int i = 0; i < m_items.size(); ++i) {
        if (m_items.at(i).id == id)
            return i;
    }
    return -1;
}

void CustomScriptsPage::syncCategoryFilterOptions()
{
    if (!m_catFilterCombo)
        return;
    const QString prev = m_catFilterCombo->currentText();
    QStringList cats{QStringLiteral("全部分类"), QStringLiteral("自定义"), QStringLiteral("AI 生成"),
                     QStringLiteral("巡检"), QStringLiteral("运维"), QStringLiteral("诊断")};
    for (const CustomScriptItem &it : m_items) {
        const QString c = it.category.trimmed();
        if (!c.isEmpty() && !cats.contains(c))
            cats.append(c);
    }
    const QSignalBlocker blocker(m_catFilterCombo);
    m_catFilterCombo->clear();
    m_catFilterCombo->addItems(cats);
    const int idx = m_catFilterCombo->findText(prev);
    m_catFilterCombo->setCurrentIndex(idx >= 0 ? idx : 0);
}

void CustomScriptsPage::rebuildList()
{
    syncCategoryFilterOptions();
    const QString keepId = (m_currentIndex >= 0 && m_currentIndex < m_items.size())
                               ? m_items.at(m_currentIndex).id
                               : QString();
    const QString kw = m_searchEdit ? m_searchEdit->text().trimmed() : QString();
    const QString catFilter = m_catFilterCombo ? m_catFilterCombo->currentText() : QStringLiteral("全部分类");

    const QSignalBlocker blocker(m_scriptList);
    m_scriptList->clear();
    int restoreRow = -1;
    for (const CustomScriptItem &it : m_items) {
        if (catFilter != QStringLiteral("全部分类") && it.category != catFilter)
            continue;
        if (!kw.isEmpty()) {
            const bool match = it.name.contains(kw, Qt::CaseInsensitive)
                || it.category.contains(kw, Qt::CaseInsensitive)
                || it.description.contains(kw, Qt::CaseInsensitive)
                || it.interpreter.contains(kw, Qt::CaseInsensitive);
            if (!match)
                continue;
        }
        QString statusTag;
        if (it.lastStatus == QStringLiteral("成功"))
            statusTag = QStringLiteral("  [成功]");
        else if (it.lastStatus == QStringLiteral("失败") || it.lastStatus == QStringLiteral("超时"))
            statusTag = QStringLiteral("  [%1]").arg(it.lastStatus);
        const QString line = QStringLiteral("%1\n[%2 · %3]%4")
                                 .arg(it.name, it.category, it.interpreter, statusTag);
        auto *rowItem = new QListWidgetItem(line);
        rowItem->setData(Qt::UserRole, it.id);
        rowItem->setToolTip(it.description.isEmpty() ? it.name : it.description);
        rowItem->setSizeHint(QSize(210, 44));
        m_scriptList->addItem(rowItem);
        if (it.id == keepId)
            restoreRow = m_scriptList->count() - 1;
    }
    if (restoreRow >= 0)
        m_scriptList->setCurrentRow(restoreRow);
}

void CustomScriptsPage::loadEditorFromIndex(int index)
{
    m_loadingEditor = true;
    m_currentIndex = (index >= 0 && index < m_items.size()) ? index : -1;

    if (m_currentIndex < 0) {
        m_titleLabel->setFullText(QStringLiteral("请先新建或选择一个脚本功能"));
        m_catBadge->setText(QString());
        m_nameEdit->clear();
        m_categoryCombo->setCurrentText(QStringLiteral("自定义"));
        m_interpCombo->setCurrentIndex(0);
        m_timeoutSpin->setValue(120);
        m_descEdit->clear();
        m_argsEdit->clear();
        m_envVarsEdit->clear();
        m_workDirEdit->clear();
        m_inlineRadio->setChecked(true);
        m_scriptPathEdit->clear();
        m_scriptEditor->clear();
    } else {
        const CustomScriptItem &it = m_items.at(m_currentIndex);
        m_titleLabel->setFullText(it.name);
        m_catBadge->setText(QStringLiteral("[%1 · %2]").arg(it.category, it.interpreter));
        m_nameEdit->setText(it.name);
        m_categoryCombo->setCurrentText(it.category);
        const int interpIdx = m_interpCombo->findData(it.interpreter);
        m_interpCombo->setCurrentIndex(interpIdx >= 0 ? interpIdx : 0);
        m_timeoutSpin->setValue(it.timeoutSec);
        m_descEdit->setText(it.description);
        m_argsEdit->setText(it.defaultArgs);
        m_envVarsEdit->setText(it.envVars);
        m_workDirEdit->setText(it.workingDir);
        m_fileRadio->setChecked(it.useFile);
        m_inlineRadio->setChecked(!it.useFile);
        m_scriptPathEdit->setText(it.scriptPath);
        m_scriptEditor->setPlainText(it.scriptContent);
    }

    m_loadingEditor = false;
    refreshSyntaxTheme();
    updateSourceModeUi();
    updateControls();
}

bool CustomScriptsPage::commitEditorToCurrent()
{
    if (m_currentIndex < 0 || m_currentIndex >= m_items.size())
        return false;
    CustomScriptItem &it = m_items[m_currentIndex];
    const QString newName = m_nameEdit->text().trimmed();
    it.name = newName.isEmpty() ? QStringLiteral("未命名功能") : newName;
    const QString cat = m_categoryCombo->currentText().trimmed();
    it.category = cat.isEmpty() ? QStringLiteral("自定义") : cat;
    it.interpreter = m_interpCombo->currentData().toString();
    if (it.interpreter.isEmpty())
        it.interpreter = QStringLiteral("bash");
    it.timeoutSec = m_timeoutSpin->value();
    it.description = m_descEdit->text().trimmed();
    it.defaultArgs = m_argsEdit->text();
    it.envVars = m_envVarsEdit->text().trimmed();
    it.workingDir = m_workDirEdit->text().trimmed();
    it.useFile = m_fileRadio->isChecked();
    it.scriptPath = m_scriptPathEdit->text().trimmed();
    it.scriptContent = m_scriptEditor->toPlainText();

    m_titleLabel->setFullText(it.name);
    m_catBadge->setText(QStringLiteral("[%1 · %2]").arg(it.category, it.interpreter));
    return true;
}

void CustomScriptsPage::updateSourceModeUi()
{
    const bool useFile = m_fileRadio && m_fileRadio->isChecked();
    if (m_fileRow)
        m_fileRow->setVisible(useFile);
    if (m_scriptEditor)
        m_scriptEditor->setVisible(!useFile);
    if (m_loadFileBtn)
        m_loadFileBtn->setVisible(!useFile);
}

void CustomScriptsPage::updateControls()
{
    const bool hasItem = (m_currentIndex >= 0 && m_currentIndex < m_items.size());
    m_runBtn->setEnabled(hasItem && !m_running);
    m_stopBtn->setEnabled(m_running);
    m_saveBtn->setEnabled(hasItem && !m_running);
    m_dupBtn->setEnabled(hasItem && !m_running);
    m_delBtn->setEnabled(hasItem && !m_running);
    m_newBtn->setEnabled(!m_running);
    m_importBtn->setEnabled(!m_running);
    if (m_importListBtn)
        m_importListBtn->setEnabled(!m_running);
    m_sampleBtn->setEnabled(!m_running);
    m_revertSampleBtn->setEnabled(!m_running && m_sampleActive);
    m_compareBtn->setEnabled(!m_curFullLog.isEmpty());
    if (m_aiDiagnoseBtn)
        m_aiDiagnoseBtn->setEnabled(!m_running && !m_curFullLog.isEmpty());

    m_nameEdit->setEnabled(hasItem && !m_running);
    m_categoryCombo->setEnabled(hasItem && !m_running);
    m_interpCombo->setEnabled(hasItem && !m_running);
    m_timeoutSpin->setEnabled(hasItem && !m_running);
    m_descEdit->setEnabled(hasItem && !m_running);
    m_argsEdit->setEnabled(hasItem && !m_running);
    if (m_envVarsEdit)
        m_envVarsEdit->setEnabled(hasItem && !m_running);
    m_workDirEdit->setEnabled(hasItem && !m_running);
    m_browseWorkDirBtn->setEnabled(hasItem && !m_running);
    m_inlineRadio->setEnabled(hasItem && !m_running);
    m_fileRadio->setEnabled(hasItem && !m_running);
    m_scriptPathEdit->setEnabled(hasItem && !m_running);
    m_browseScriptBtn->setEnabled(hasItem && !m_running);
    m_loadFileBtn->setEnabled(hasItem && !m_running);
    m_scriptEditor->setEnabled(hasItem && !m_running);
}

QString CustomScriptsPage::addScript(const CustomScriptItem &item, bool select)
{
    commitEditorToCurrent();
    CustomScriptItem copy = item;
    if (copy.id.isEmpty())
        copy.id = generateScriptId();
    if (copy.name.trimmed().isEmpty())
        copy.name = QStringLiteral("自定义功能 %1").arg(m_items.size() + 1);
    m_items.append(copy);
    saveToDisk();
    if (select) {
        if (m_catFilterCombo && m_catFilterCombo->currentIndex() > 0
            && m_catFilterCombo->currentText() != copy.category) {
            const QSignalBlocker blocker(m_catFilterCombo);
            m_catFilterCombo->setCurrentIndex(0);
        }
        if (m_searchEdit && !m_searchEdit->text().isEmpty()) {
            const QSignalBlocker blocker(m_searchEdit);
            m_searchEdit->clear();
        }
    }
    rebuildList();
    if (select)
        selectScriptById(copy.id);
    return copy.id;
}

bool CustomScriptsPage::selectScriptById(const QString &id)
{
    const int idx = indexById(id);
    if (idx < 0)
        return false;
    if (idx != m_currentIndex)
        persistPendingEdits();
    loadEditorFromIndex(idx);
    const QSignalBlocker blocker(m_scriptList);
    for (int r = 0; r < m_scriptList->count(); ++r) {
        if (m_scriptList->item(r)->data(Qt::UserRole).toString() == id) {
            m_scriptList->setCurrentRow(r);
            break;
        }
    }
    return true;
}

void CustomScriptsPage::createNewScript()
{
    CustomScriptItem it;
    it.id = generateScriptId();
    it.name = QStringLiteral("新脚本功能 %1").arg(m_items.size() + 1);
    it.category = QStringLiteral("自定义");
    it.interpreter = QStringLiteral("bash");
    it.useFile = false;
    it.timeoutSec = 120;
    it.scriptContent = QStringLiteral(
        "#!/usr/bin/env bash\n"
        "set -euo pipefail\n"
        "echo \"开始执行：%1\"\n"
        "date '+%Y-%m-%d %H:%M:%S'\n").arg(it.name);
    addScript(it, true);
    m_topTabs->setCurrentIndex(0);
    m_nameEdit->setFocus();
    m_nameEdit->selectAll();
}

void CustomScriptsPage::duplicateCurrentScript()
{
    if (m_currentIndex < 0 || m_currentIndex >= m_items.size())
        return;
    commitEditorToCurrent();
    CustomScriptItem copy = m_items.at(m_currentIndex);
    copy.id = generateScriptId();
    copy.name += QStringLiteral(" (副本)");
    copy.lastStatus.clear();
    copy.lastRunAt.clear();
    addScript(copy, true);
}

void CustomScriptsPage::deleteCurrentScript()
{
    if (m_running || m_currentIndex < 0 || m_currentIndex >= m_items.size())
        return;
    const QString name = m_items.at(m_currentIndex).name;
    m_items.removeAt(m_currentIndex);
    saveToDisk();
    const int nextIdx = m_items.isEmpty() ? -1 : qMin(m_currentIndex, m_items.size() - 1);
    m_currentIndex = nextIdx;
    rebuildList();
    if (nextIdx >= 0)
        selectScriptById(m_items.at(nextIdx).id);
    else
        loadEditorFromIndex(-1);
    m_services.showStatus(StatusState::Info, QStringLiteral("已删除自定义功能：%1").arg(name));
}

void CustomScriptsPage::importScriptFile()
{
    const QString path = QFileDialog::getOpenFileName(
        m_dialogParent ? m_dialogParent.data() : this,
        QStringLiteral("导入脚本文件为新功能"), QString(),
        QStringLiteral("脚本文件 (*.sh *.py *.bash);;所有文件 (*)"));
    if (path.isEmpty())
        return;
    const QFileInfo fi(path);
    CustomScriptItem it;
    it.id = generateScriptId();
    it.name = fi.completeBaseName();
    it.category = QStringLiteral("自定义");
    it.description = QStringLiteral("导入自 %1").arg(path);
    it.interpreter = fi.suffix().compare(QStringLiteral("py"), Qt::CaseInsensitive) == 0
                         ? QStringLiteral("python3")
                         : QStringLiteral("bash");
    it.useFile = true;
    it.scriptPath = path;
    it.workingDir = fi.absolutePath();
    QFile f(path);
    if (f.open(QIODevice::ReadOnly))
        it.scriptContent = QString::fromUtf8(f.readAll());
    addScript(it, true);
    m_services.showStatus(StatusState::Success, QStringLiteral("已导入脚本功能：%1").arg(it.name));
}

int CustomScriptsPage::importScriptsJsonFile(const QString &path, QString *error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = f.errorString();
        return -1;
    }
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error)
            *error = pe.error != QJsonParseError::NoError ? pe.errorString() : QStringLiteral("JSON 根节点必须是对象");
        return -1;
    }
    const QJsonArray arr = doc.object().value(QStringLiteral("scripts")).toArray();
    if (arr.isEmpty()) {
        if (error)
            *error = QStringLiteral("清单中未包含 scripts 脚本数组");
        return 0;
    }

    commitEditorToCurrent();
    int added = 0;
    QString firstAddedId;
    for (const QJsonValue &v : arr) {
        if (!v.isObject())
            continue;
        CustomScriptItem it = itemFromJson(v.toObject());
        if (indexById(it.id) >= 0)
            it.id = generateScriptId();
        m_items.append(it);
        if (firstAddedId.isEmpty())
            firstAddedId = it.id;
        ++added;
    }
    if (added > 0) {
        saveToDisk();
        rebuildList();
        if (!firstAddedId.isEmpty())
            selectScriptById(firstAddedId);
    }
    return added;
}

void CustomScriptsPage::importScriptsJson()
{
    if (m_running)
        return;
    const QString path = QFileDialog::getOpenFileName(
        m_dialogParent ? m_dialogParent.data() : this,
        QStringLiteral("导入自定义功能清单 (JSON)"), QString(),
        QStringLiteral("JSON 文件 (*.json);;所有文件 (*)"));
    if (path.isEmpty())
        return;
    QString err;
    const int added = importScriptsJsonFile(path, &err);
    if (added < 0) {
        m_services.showStatus(StatusState::Error, QStringLiteral("导入清单失败：%1").arg(err));
    } else if (added == 0) {
        m_services.showStatus(StatusState::Info, QStringLiteral("清单内没有可导入的功能项"));
    } else {
        m_services.showStatus(StatusState::Success, QStringLiteral("已批量导入 %1 个脚本功能").arg(added));
        ui::showToast(this, ui::ToastTone::Success, QStringLiteral("已合并导入 %1 个自定义脚本").arg(added), 2000);
    }
}

void CustomScriptsPage::exportScriptsJson()
{
    commitEditorToCurrent();
    const QString path = QFileDialog::getSaveFileName(
        m_dialogParent ? m_dialogParent.data() : this,
        QStringLiteral("导出自定义功能清单"), QStringLiteral("tengwangge_custom_scripts.json"),
        QStringLiteral("JSON 文件 (*.json)"));
    if (path.isEmpty())
        return;
    QJsonArray arr;
    for (const CustomScriptItem &it : m_items)
        arr.append(itemToJson(it));
    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("scripts"), arr);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        m_services.showStatus(StatusState::Error, QStringLiteral("导出失败：%1").arg(f.errorString()));
        return;
    }
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    m_services.showStatus(StatusState::Success, QStringLiteral("已导出 %1 个功能到 %2").arg(m_items.size()).arg(path));
}

void CustomScriptsPage::browseScriptFile()
{
    const QString path = QFileDialog::getOpenFileName(
        m_dialogParent ? m_dialogParent.data() : this,
        QStringLiteral("选择外部脚本文件"), m_scriptPathEdit->text(),
        QStringLiteral("脚本文件 (*.sh *.py *.bash);;所有文件 (*)"));
    if (!path.isEmpty())
        m_scriptPathEdit->setText(path);
}

void CustomScriptsPage::browseWorkingDir()
{
    const QString dir = QFileDialog::getExistingDirectory(
        m_dialogParent ? m_dialogParent.data() : this,
        QStringLiteral("选择工作目录"), m_workDirEdit->text());
    if (!dir.isEmpty())
        m_workDirEdit->setText(dir);
}

void CustomScriptsPage::loadFileIntoInlineEditor()
{
    const QString path = QFileDialog::getOpenFileName(
        m_dialogParent ? m_dialogParent.data() : this,
        QStringLiteral("从文件载入脚本代码"), QString(),
        QStringLiteral("脚本文件 (*.sh *.py *.bash);;所有文件 (*)"));
    if (path.isEmpty())
        return;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        m_services.showStatus(StatusState::Error, QStringLiteral("无法读取文件：%1").arg(f.errorString()));
        return;
    }
    m_scriptEditor->setPlainText(QString::fromUtf8(f.readAll()));
    m_services.showStatus(StatusState::Success, QStringLiteral("已载入脚本代码：%1").arg(QFileInfo(path).fileName()));
}

void CustomScriptsPage::loadSample()
{
    if (m_running)
        return;
    commitEditorToCurrent();
    if (!m_sampleActive) {
        m_preSampleItems = m_items;
        m_preSampleSelectedId = (m_currentIndex >= 0 && m_currentIndex < m_items.size())
                                    ? m_items.at(m_currentIndex).id
                                    : QString();
    }
    m_sampleActive = true;
    const QVector<CustomScriptItem> samples = buildSampleScripts();
    for (const CustomScriptItem &s : samples) {
        if (indexById(s.id) < 0)
            m_items.prepend(s);
    }
    rebuildList();
    selectScriptById(samples.first().id);
    updateControls();
    m_services.showStatus(StatusState::Success,
                          QStringLiteral("已加载 3 个示例脚本功能（点击「▶ 执行脚本」即可体验，点「回退」可恢复原状）"));
}

void CustomScriptsPage::revertSample()
{
    if (m_running || !m_sampleActive)
        return;
    m_items = m_preSampleItems;
    m_sampleActive = false;
    m_preSampleItems.clear();
    saveToDisk();
    rebuildList();
    if (!m_preSampleSelectedId.isEmpty() && selectScriptById(m_preSampleSelectedId)) {
        // restored
    } else if (!m_items.isEmpty()) {
        selectScriptById(m_items.first().id);
    } else {
        loadEditorFromIndex(-1);
    }
    updateControls();
    m_services.showStatus(StatusState::Info, QStringLiteral("已回退示例，恢复原有自定义功能列表"));
}

QStringList CustomScriptsPage::splitCommandArgs(const QString &raw)
{
    QStringList args;
    QString cur;
    bool inSingle = false;
    bool inDouble = false;
    bool escaped = false;
    for (int i = 0; i < raw.size(); ++i) {
        const QChar ch = raw.at(i);
        if (escaped) {
            cur.append(ch);
            escaped = false;
            continue;
        }
        if (ch == QLatin1Char('\\') && !inSingle) {
            escaped = true;
            continue;
        }
        if (ch == QLatin1Char('\'') && !inDouble) {
            inSingle = !inSingle;
            continue;
        }
        if (ch == QLatin1Char('"') && !inSingle) {
            inDouble = !inDouble;
            continue;
        }
        if (ch.isSpace() && !inSingle && !inDouble) {
            if (!cur.isEmpty()) {
                args.append(cur);
                cur.clear();
            }
            continue;
        }
        cur.append(ch);
    }
    if (!cur.isEmpty())
        args.append(cur);
    return args;
}

bool CustomScriptsPage::runCurrentScript()
{
    if (m_running || m_currentIndex < 0 || m_currentIndex >= m_items.size())
        return false;
    commitEditorToCurrent();
    saveToDisk();

    const CustomScriptItem &it = m_items.at(m_currentIndex);

    QString targetPath;
    m_tempScript.reset();
    if (it.useFile) {
        if (it.scriptPath.isEmpty() || !QFileInfo::exists(it.scriptPath)) {
            m_services.showStatus(StatusState::Error, QStringLiteral("外部脚本文件不存在：%1").arg(it.scriptPath));
            return false;
        }
        targetPath = it.scriptPath;
    } else {
        if (it.scriptContent.trimmed().isEmpty()) {
            m_services.showStatus(StatusState::Error, QStringLiteral("脚本内容为空，请先输入脚本代码"));
            return false;
        }
        const QString ext = (it.interpreter == QLatin1String("python3"))
                                ? QStringLiteral(".py")
                                : QStringLiteral(".sh");
        auto tmp = std::make_unique<QTemporaryFile>(QDir::tempPath() + QStringLiteral("/tw_script_XXXXXX") + ext);
        tmp->setAutoRemove(true);
        if (!tmp->open()) {
            m_services.showStatus(StatusState::Error, QStringLiteral("无法创建临时脚本文件：%1").arg(tmp->errorString()));
            return false;
        }
        tmp->write(it.scriptContent.toUtf8());
        tmp->flush();
        tmp->close();
        QFile::setPermissions(tmp->fileName(),
                              QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        targetPath = tmp->fileName();
        m_tempScript = std::move(tmp);
    }

    QString program;
    QStringList args;
    const QStringList userArgs = splitCommandArgs(it.defaultArgs);
    if (it.interpreter == QLatin1String("direct")) {
        program = targetPath;
        args = userArgs;
    } else if (it.interpreter == QLatin1String("sh")) {
        program = QStringLiteral("/bin/sh");
        args << targetPath << userArgs;
    } else if (it.interpreter == QLatin1String("python3")) {
        program = QStringLiteral("python3");
        args << QStringLiteral("-u") << targetPath << userArgs;
    } else {
        program = QStringLiteral("bash");
        args << targetPath << userArgs;
    }

    if (!m_curFullLog.isEmpty())
        m_prevRunOutput = m_curFullLog;

    m_running = true;
    m_userStopped = false;
    m_timedOut = false;
    m_outputTruncated = false;
    m_runningScriptId = it.id;
    m_runningScriptName = it.name;
    m_curStdout.clear();
    m_curStderr.clear();
    m_curFullLog.clear();
    m_chunks.clear();
    m_stdoutDecoder = makeLocaleDecoder();
    m_stderrDecoder = makeLocaleDecoder();
    m_outputView->clear();

    m_lock = m_services.lockNavigation(QStringLiteral("正在执行脚本：%1").arg(it.name));
    m_services.showStatus(StatusState::Busy, QStringLiteral("正在执行「%1」...").arg(it.name), 0);
    m_services.logInfo(QStringLiteral("开始执行自定义脚本「%1」（%2）").arg(it.name, program));

    const QString nowStr = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    appendChunk(QStringLiteral("meta"),
                QStringLiteral("=== [%1] 开始执行：%2 ===\n命令：%3 %4\n工作目录：%5\n\n")
                    .arg(nowStr, it.name, program, args.join(QLatin1Char(' ')),
                         it.workingDir.isEmpty() ? QDir::currentPath() : it.workingDir));

    m_runStateLabel->setText(QStringLiteral("● 运行中..."));
    m_exitCodeLabel->setText(QStringLiteral("退出码：-"));
    m_elapsedLabel->setText(QStringLiteral("耗时：0.0 s"));

    auto *proc = new ScriptSubprocess(this);
    m_process = proc;
    // 从干净的宿主机环境出发（剥离便携包 LD_LIBRARY_PATH / QT_PLUGIN_PATH），再叠加用户自定义环境变量
    QProcessEnvironment env = tw::cleanHostProcessEnvironment();
    QString normEnv = it.envVars;
    normEnv.replace(QLatin1Char('\n'), QLatin1Char(';'));
    for (const QString &entry : normEnv.split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
        const int eq = entry.indexOf(QLatin1Char('='));
        if (eq > 0) {
            const QString k = entry.left(eq).trimmed();
            const QString v = entry.mid(eq + 1);
            if (!k.isEmpty())
                env.insert(k, v);
        }
    }
    proc->setProcessEnvironment(env);
    if (!it.workingDir.isEmpty() && QDir(it.workingDir).exists())
        proc->setWorkingDirectory(it.workingDir);

    connect(proc, &QProcess::readyReadStandardOutput, this, &CustomScriptsPage::onProcessReadyStdout);
    connect(proc, &QProcess::readyReadStandardError, this, &CustomScriptsPage::onProcessReadyStderr);
    connect(proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
            this, &CustomScriptsPage::onProcessFinished);
    connect(proc, &QProcess::errorOccurred, this, &CustomScriptsPage::onProcessError);

    m_elapsed.restart();
    m_tickTimer->start();
    if (it.timeoutSec > 0)
        m_timeoutTimer->start(it.timeoutSec * 1000);

    updateControls();
    emit scriptStarted(it.id);
    proc->start(program, args);
    return true;
}

void CustomScriptsPage::stopCurrentScript()
{
    if (!m_running || !m_process)
        return;
    m_userStopped = true;
    appendChunk(QStringLiteral("meta"), QStringLiteral("\n[操作] 正在停止脚本进程树...\n"));
    signalProcessTree(m_process.data(), false);
    QPointer<QProcess> guard = m_process;
    QTimer::singleShot(1500, this, [guard]() {
        if (guard && guard->state() != QProcess::NotRunning)
            signalProcessTree(guard.data(), true);
    });
}

void CustomScriptsPage::abort()
{
    m_tickTimer->stop();
    m_timeoutTimer->stop();
    if (m_process) {
        m_userStopped = true;
        m_process->disconnect(this);
        if (m_process->state() != QProcess::NotRunning) {
            signalProcessTree(m_process.data(), false);
            if (!m_process->waitForFinished(800)) {
                signalProcessTree(m_process.data(), true);
                m_process->waitForFinished(500);
            }
        }
        m_process->deleteLater();
        m_process.clear();
    }
    m_stdoutDecoder.reset();
    m_stderrDecoder.reset();
    m_tempScript.reset();
    m_running = false;
    m_lock.release();
}

void CustomScriptsPage::onProcessReadyStdout()
{
    if (!m_process)
        return;
    const QByteArray raw = m_process->readAllStandardOutput();
    if (raw.isEmpty())
        return;
    const QString text = m_stdoutDecoder ? m_stdoutDecoder->toUnicode(raw) : QString::fromLocal8Bit(raw);
    if (text.isEmpty())
        return;
    if (m_curStdout.size() < kMaxCapturedOutputChars)
        m_curStdout += text.left(kMaxCapturedOutputChars - m_curStdout.size());
    appendChunk(QStringLiteral("stdout"), text);
}

void CustomScriptsPage::onProcessReadyStderr()
{
    if (!m_process)
        return;
    const QByteArray raw = m_process->readAllStandardError();
    if (raw.isEmpty())
        return;
    const QString text = m_stderrDecoder ? m_stderrDecoder->toUnicode(raw) : QString::fromLocal8Bit(raw);
    if (text.isEmpty())
        return;
    if (m_curStderr.size() < kMaxCapturedOutputChars)
        m_curStderr += text.left(kMaxCapturedOutputChars - m_curStderr.size());
    appendChunk(QStringLiteral("stderr"), text);
}

void CustomScriptsPage::onElapsedTick()
{
    if (!m_running)
        return;
    m_elapsedLabel->setText(QStringLiteral("耗时：%1 s").arg(m_elapsed.elapsed() / 1000.0, 0, 'f', 1));
}

void CustomScriptsPage::onTimeout()
{
    if (!m_running || !m_process)
        return;
    m_timedOut = true;
    appendChunk(QStringLiteral("stderr"), QStringLiteral("\n[超时] 脚本执行超过设定时限，已自动终止进程树。\n"));
    signalProcessTree(m_process.data(), true);
}

void CustomScriptsPage::onProcessError(QProcess::ProcessError error)
{
    if (!m_running)
        return;
    if (error == QProcess::FailedToStart) {
        const QString errMsg = m_process ? m_process->errorString() : QStringLiteral("启动进程失败");
        appendChunk(QStringLiteral("stderr"), QStringLiteral("[错误] 无法启动解释器或脚本：%1\n").arg(errMsg));
        finishExecution(QStringLiteral("失败"), -1, QStringLiteral("启动失败：%1").arg(errMsg));
    }
}

void CustomScriptsPage::onProcessFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    if (!m_running)
        return;
    onProcessReadyStdout();
    onProcessReadyStderr();

    QString status;
    if (m_timedOut)
        status = QStringLiteral("超时");
    else if (m_userStopped)
        status = QStringLiteral("已取消");
    else if (exitStatus == QProcess::NormalExit && exitCode == 0)
        status = QStringLiteral("成功");
    else
        status = QStringLiteral("失败");

    finishExecution(status, exitCode,
                    QStringLiteral("执行结束：%1（退出码 %2）").arg(status).arg(exitCode));
}

void CustomScriptsPage::finishExecution(const QString &status, int exitCode, const QString &summaryLine)
{
    m_tickTimer->stop();
    m_timeoutTimer->stop();
    const qint64 elapsedMs = m_elapsed.elapsed();

    if (m_process) {
        m_process->deleteLater();
        m_process.clear();
    }
    m_stdoutDecoder.reset();
    m_stderrDecoder.reset();
    m_tempScript.reset();
    m_running = false;
    m_lock.release();

    m_lastRunStatus = status;
    m_lastExitCode = exitCode;

    const QString endBanner = QStringLiteral("\n=== [%1] %2 · 耗时 %3 ms ===\n")
                                  .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")),
                                       summaryLine)
                                  .arg(elapsedMs);
    appendChunk(QStringLiteral("result"), endBanner);

    m_runStateLabel->setText(QStringLiteral("● %1").arg(status));
    m_exitCodeLabel->setText(QStringLiteral("退出码：%1").arg(exitCode));
    m_elapsedLabel->setText(QStringLiteral("耗时：%1 ms").arg(elapsedMs));

    const QString runAt = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    const int idx = indexById(m_runningScriptId);
    if (idx >= 0) {
        m_items[idx].lastStatus = status;
        m_items[idx].lastExitCode = exitCode;
        m_items[idx].lastElapsedMs = elapsedMs;
        m_items[idx].lastRunAt = runAt;
        saveToDisk();
        rebuildList();
    }

    ScriptRunRecord rec;
    rec.runTime = runAt;
    rec.scriptId = m_runningScriptId;
    rec.scriptName = m_runningScriptName;
    rec.status = status;
    rec.exitCode = exitCode;
    rec.elapsedMs = elapsedMs;
    rec.fullLog = m_curFullLog;
    rec.stdoutText = m_curStdout;
    rec.stderrText = m_curStderr;
    m_history.prepend(rec);
    while (m_history.size() > 30)
        m_history.removeLast();
    saveHistoryToDisk();
    refreshHistoryTable();

    const bool ok = (status == QStringLiteral("成功"));
    if (ok) {
        m_services.showStatus(StatusState::Success,
                              QStringLiteral("「%1」执行成功（耗时 %2 ms）").arg(m_runningScriptName).arg(elapsedMs));
        m_services.logSuccess(QStringLiteral("自定义脚本「%1」执行成功（退出码 0，耗时 %2 ms）")
                                  .arg(m_runningScriptName).arg(elapsedMs));
    } else if (status == QStringLiteral("已取消")) {
        m_services.showStatus(StatusState::Info, QStringLiteral("「%1」已手动停止").arg(m_runningScriptName));
        m_services.logWarning(QStringLiteral("自定义脚本「%1」已停止").arg(m_runningScriptName));
    } else {
        m_services.showStatus(StatusState::Error,
                              QStringLiteral("「%1」执行%2（退出码 %3）").arg(m_runningScriptName, status).arg(exitCode));
        m_services.logError(QStringLiteral("自定义脚本「%1」执行%2（退出码 %3）")
                                .arg(m_runningScriptName, status).arg(exitCode));
    }

    updateControls();
    emit scriptFinished(m_runningScriptId, ok, exitCode);
}

void CustomScriptsPage::appendChunk(const QString &channel, const QString &text)
{
    QString effectiveText = text;
    const bool isStreamChannel = (channel == QLatin1String("stdout") || channel == QLatin1String("stderr"));
    if (isStreamChannel) {
        if (m_outputTruncated)
            return;
        if (m_curFullLog.size() + effectiveText.size() > kMaxCapturedOutputChars) {
            const int remain = qMax(0, kMaxCapturedOutputChars - m_curFullLog.size());
            effectiveText = effectiveText.left(remain);
            m_outputTruncated = true;
        }
    }

    if (!effectiveText.isEmpty()) {
        m_chunks.append(OutputChunk{channel, effectiveText});
        m_curFullLog += effectiveText;
    }

    const int filterIdx = m_outputFilterCombo ? m_outputFilterCombo->currentIndex() : 0;
    const bool passFilter = !(filterIdx == 1 && channel != QLatin1String("stdout"))
                         && !(filterIdx == 2 && channel != QLatin1String("stderr"));

    const Theme &theme = Theme::workbench();
    if (passFilter && !effectiveText.isEmpty()) {
        QTextCursor cursor = m_outputView->textCursor();
        cursor.movePosition(QTextCursor::End);
        QTextCharFormat fmt;
        if (channel == QLatin1String("stderr")) {
            fmt.setForeground(theme.danger);
        } else if (channel == QLatin1String("meta")) {
            fmt.setForeground(theme.textMuted);
        } else if (channel == QLatin1String("result")) {
            fmt.setFontWeight(QFont::Bold);
            fmt.setForeground(m_lastRunStatus == QStringLiteral("成功") ? theme.emerald : theme.danger);
        } else {
            fmt.setForeground(theme.text);
        }
        cursor.insertText(effectiveText, fmt);
        m_outputView->setTextCursor(cursor);
        m_outputView->ensureCursorVisible();
    }

    if (isStreamChannel && m_outputTruncated) {
        const QString notice = QStringLiteral(
            "\n[保护机制] 单次输出已超过 512 KB 上限，后续输出已自动截断以保护界面响应（进程仍继续运行直至结束）。\n");
        m_chunks.append(OutputChunk{QStringLiteral("meta"), notice});
        m_curFullLog += notice;
        if (filterIdx == 0) {
            QTextCursor cursor = m_outputView->textCursor();
            cursor.movePosition(QTextCursor::End);
            QTextCharFormat fmt;
            fmt.setForeground(theme.logWarning);
            cursor.insertText(notice, fmt);
            m_outputView->setTextCursor(cursor);
            m_outputView->ensureCursorVisible();
        }
    }
}

void CustomScriptsPage::renderFilteredOutput()
{
    const Theme &theme = Theme::workbench();
    const int filterIdx = m_outputFilterCombo ? m_outputFilterCombo->currentIndex() : 0;
    m_outputView->clear();
    QTextCursor cursor = m_outputView->textCursor();
    for (const OutputChunk &c : m_chunks) {
        if (filterIdx == 1 && c.channel != QLatin1String("stdout"))
            continue;
        if (filterIdx == 2 && c.channel != QLatin1String("stderr"))
            continue;
        QTextCharFormat fmt;
        if (c.channel == QLatin1String("stderr"))
            fmt.setForeground(theme.danger);
        else if (c.channel == QLatin1String("meta"))
            fmt.setForeground(theme.textMuted);
        else if (c.channel == QLatin1String("result")) {
            fmt.setFontWeight(QFont::Bold);
            fmt.setForeground(m_lastRunStatus == QStringLiteral("成功") ? theme.emerald : theme.danger);
        } else {
            fmt.setForeground(theme.text);
        }
        cursor.insertText(c.text, fmt);
    }
    m_outputView->setTextCursor(cursor);
}

void CustomScriptsPage::refreshHistoryTable()
{
    const QSignalBlocker blocker(m_historyTable);
    m_historyTable->setRowCount(m_history.size());
    for (int i = 0; i < m_history.size(); ++i) {
        const ScriptRunRecord &r = m_history.at(i);
        m_historyTable->setItem(i, 0, new QTableWidgetItem(r.runTime));
        m_historyTable->setItem(i, 1, new QTableWidgetItem(r.scriptName));
        m_historyTable->setItem(i, 2, new QTableWidgetItem(r.status));
        m_historyTable->setItem(i, 3, new QTableWidgetItem(QString::number(r.exitCode)));
        m_historyTable->setItem(i, 4, new QTableWidgetItem(QStringLiteral("%1 ms").arg(r.elapsedMs)));
    }
    m_topTabs->setTabText(1, QStringLiteral("执行历史 (%1)").arg(m_history.size()));
}

void CustomScriptsPage::showHistoryRecord(int row)
{
    if (m_running || row < 0 || row >= m_history.size())
        return;
    const ScriptRunRecord &r = m_history.at(row);
    m_chunks.clear();
    m_chunks.append(OutputChunk{QStringLiteral("stdout"), r.fullLog});
    m_curFullLog = r.fullLog;
    m_lastRunStatus = r.status;
    m_lastExitCode = r.exitCode;
    m_runStateLabel->setText(QStringLiteral("● %1（历史记录）").arg(r.status));
    m_exitCodeLabel->setText(QStringLiteral("退出码：%1").arg(r.exitCode));
    m_elapsedLabel->setText(QStringLiteral("耗时：%1 ms").arg(r.elapsedMs));
    renderFilteredOutput();
    updateControls();
}

void CustomScriptsPage::compareOutputInSplit()
{
    if (m_curFullLog.isEmpty())
        return;
    QVariantMap payload;
    payload.insert(QStringLiteral("leftText"), m_prevRunOutput);
    payload.insert(QStringLiteral("rightText"), m_curFullLog);
    payload.insert(QStringLiteral("leftLabel"),
                   m_prevRunOutput.isEmpty() ? QStringLiteral("上次输出（无）") : QStringLiteral("上次执行输出"));
    payload.insert(QStringLiteral("rightLabel"),
                   QStringLiteral("本次执行输出：%1").arg(m_runningScriptName.isEmpty() ? m_titleLabel->fullText() : m_runningScriptName));
    m_services.dispatchIntent(QStringLiteral("compare"), QStringLiteral("compare.texts"), payload, true);
}

void CustomScriptsPage::clearOutput()
{
    m_chunks.clear();
    m_curFullLog.clear();
    m_outputView->clear();
    updateControls();
}

void CustomScriptsPage::copyOutput()
{
    if (QClipboard *cb = QApplication::clipboard())
        cb->setText(m_outputView->toPlainText());
    ui::showToast(this, ui::ToastTone::Info, QStringLiteral("已复制执行输出到剪贴板"), 1800);
}

void CustomScriptsPage::exportOutput()
{
    if (m_curFullLog.isEmpty())
        return;
    const QString path = QFileDialog::getSaveFileName(
        m_dialogParent ? m_dialogParent.data() : this,
        QStringLiteral("导出脚本执行结果"), QStringLiteral("script_output.log"),
        QStringLiteral("日志文件 (*.log *.txt);;所有文件 (*)"));
    if (path.isEmpty())
        return;
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        m_services.showStatus(StatusState::Error, QStringLiteral("导出失败：%1").arg(f.errorString()));
        return;
    }
    f.write(m_curFullLog.toUtf8());
    m_services.showStatus(StatusState::Success, QStringLiteral("已导出执行结果：%1").arg(path));
}

QString CustomScriptsPage::currentOutputText() const
{
    return m_outputView ? m_outputView->toPlainText() : QString();
}

QString CustomScriptsPage::aiContextSummary() const
{
    if (m_currentIndex < 0 || m_currentIndex >= m_items.size())
        return QStringLiteral("当前未选中任何自定义脚本。");
    const CustomScriptItem &it = m_items.at(m_currentIndex);
    QStringList envKeyNames;
    for (const QString &entry : it.envVars.split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
        const int eq = entry.indexOf(QLatin1Char('='));
        if (eq > 0) {
            const QString k = entry.left(eq).trimmed();
            const QString v = entry.mid(eq + 1);
            envKeyNames.append(isSensitiveEnvKey(k) ? QStringLiteral("%1=***").arg(k)
                                                    : QStringLiteral("%1=%2").arg(k, v));
        }
    }
    QString out = QStringLiteral("脚本名称：%1\n解释器：%2\n分类：%3\n参数：%4\n环境变量：%5\n最近状态：%6（退出码 %7）")
                      .arg(it.name, it.interpreter, it.category,
                           it.defaultArgs.isEmpty() ? QStringLiteral("无") : it.defaultArgs,
                           envKeyNames.isEmpty() ? QStringLiteral("无") : envKeyNames.join(QStringLiteral("; ")),
                           m_lastRunStatus.isEmpty() ? QStringLiteral("未执行") : m_lastRunStatus)
                      .arg(m_lastExitCode);
    const QString codeSnippet = (it.useFile ? QStringLiteral("外部脚本：%1").arg(it.scriptPath)
                                            : m_scriptEditor->toPlainText().left(900));
    if (!codeSnippet.trimmed().isEmpty())
        out += QStringLiteral("\n--- 脚本片段 ---\n%1").arg(codeSnippet);
    if (!m_curStderr.trimmed().isEmpty())
        out += QStringLiteral("\n--- 错误输出 (stderr) ---\n%1").arg(m_curStderr.right(700));
    else if (!m_curStdout.trimmed().isEmpty())
        out += QStringLiteral("\n--- 标准输出 (stdout) ---\n%1").arg(m_curStdout.right(500));
    return out;
}

void CustomScriptsPage::diagnoseWithAi()
{
    if (m_running || m_curFullLog.isEmpty())
        return;
    const QString name = m_runningScriptName.isEmpty() ? m_titleLabel->fullText() : m_runningScriptName;
    const QString prompt = (m_lastRunStatus == QStringLiteral("成功"))
                               ? QStringLiteral("请结合当前「%1」脚本与本次执行输出，分析巡检结果并给出优化建议").arg(name)
                               : QStringLiteral("自定义脚本「%1」执行报错（状态：%2，退出码 %3），请结合脚本与 stderr 诊断根因并给出修复方案")
                                     .arg(name, m_lastRunStatus)
                                     .arg(m_lastExitCode);
    QVariantMap payload;
    payload.insert(QStringLiteral("prompt"), prompt);
    m_services.dispatchIntent(QStringLiteral("ai-copilot"), QStringLiteral("ai.ask"), payload, false);
}

void CustomScriptsPage::refreshSyntaxTheme()
{
    if (m_highlighter) {
        m_highlighter->setTheme(Theme::activeMode() == ThemeMode::Dark
                                    ? QSourceHighlite::QSourceHighliter::Themes::AiCyberDark
                                    : QSourceHighlite::QSourceHighliter::Themes::AiDaylight);
        const QString interp = m_interpCombo ? m_interpCombo->currentData().toString() : QStringLiteral("bash");
        if (interp == QLatin1String("python3"))
            m_highlighter->setCurrentLanguage(QSourceHighlite::QSourceHighliter::CodePython);
        else
            m_highlighter->setCurrentLanguage(QSourceHighlite::QSourceHighliter::CodeBash);
        m_highlighter->rehighlight();
    }
    if (auto *codeEd = dynamic_cast<CodeEditorWithLineNumbers *>(m_scriptEditor))
        codeEd->refreshGutter();
    if (m_outputView && !m_chunks.isEmpty())
        renderFilteredOutput();
}

} // namespace tw
