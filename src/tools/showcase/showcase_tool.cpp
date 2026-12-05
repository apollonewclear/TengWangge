#include "tools/showcase/showcase_tool.h"

#include "shell/page_chrome.h"
#include "shell/theme.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPixmap>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QResizeEvent>
#include <QSplitter>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidget>

namespace tw {
namespace {

struct ShowcaseStep
{
    QString title;
    QString desc;
    double ratioAt = 0.0;
};

struct ShowcaseChapter
{
    QString title;
    QString subtitle;
    int durationSec = 30;
    QString shotFile;
    QString audioFile;
    QString narration;
    QStringList tags;
    QString tip;
    QString jumpToolId;
    QString jumpPageId;
    QVector<ShowcaseStep> steps;
};

QVector<ShowcaseChapter> buildChapters()
{
    return {
        {
            QStringLiteral("平台总览与工作台"),
            QStringLiteral("双架构免源码 · 全局快捷导航"),
            29,
            QStringLiteral("shots/01_welcome.png"),
            QStringLiteral("audio/ch01_overview.wav"),
            QStringLiteral("欢迎使用滕王阁桌面工具箱平台。滕王阁专为国产麒麟桌面环境打造，支持 x86_64 与 ARM64 双架构免源码便携部署，解压即用、无需管理员权限。界面采用左侧工具导航栏、顶部命令面板与底部实时日志联动设计，按下 Ctrl 加 K 即可快速检索并切换任意工具模块。"),
            {QStringLiteral("麒麟 x86_64"), QStringLiteral("麒麟 ARM64"), QStringLiteral("免源码解压即用"), QStringLiteral("Ctrl+K 快捷启动")},
            QStringLiteral("在任意页面按下 Ctrl+K 即可唤出全局命令搜索框；按下 F6 可在导航栏、主工作区与底部日志之间快速切换焦点。"),
            QStringLiteral("welcome"),
            QStringLiteral("overview"),
            {
                {QStringLiteral("1. 解压即用启动"), QStringLiteral("执行 ./TengWangge.sh 即可启动，无需 root；可选 ./install_desktop.sh 创建桌面图标。"), 0.0},
                {QStringLiteral("2. 工具导航与命令面板"), QStringLiteral("通过左侧导航栏或 Ctrl+K 快速切换文件对比、平台部署、系统信息等模块。"), 0.35},
                {QStringLiteral("3. 实时日志与状态联动"), QStringLiteral("耗时任务后台异步执行，底部日志支持按级别/关键字过滤并一键导出。"), 0.70}
            }
        },
        {
            QStringLiteral("文件与目录多维对比"),
            QStringLiteral("文本 · 三方合并 · INI · 目录 MD5"),
            32,
            QStringLiteral("shots/02_compare.png"),
            QStringLiteral("audio/ch02_compare.wav"),
            QStringLiteral("文件与目录对比模块提供四大专业比对视图。文本对比支持并排差异高亮、行内细粒度定位与单块一键复制；三方合并支持基准、本地与远端自动合并及冲突裁决；配置对比按 INI 节与键进行语义比对并完整保留注释；目录对比支持递归扫描、MD5 校验、GBK 与 UTF8 自动编码识别及差异报告导出。"),
            {QStringLiteral("文本并排 Diff"), QStringLiteral("三方冲突合并"), QStringLiteral("INI 语义对比"), QStringLiteral("目录 MD5 校验")},
            QStringLiteral("对比老系统 GBK 或 UTF-16 配置文件时无需手动转码，系统自动识别编码并完整保留原有注释行。"),
            QStringLiteral("compare"),
            QStringLiteral("text"),
            {
                {QStringLiteral("1. 文本并排差异比对"), QStringLiteral("行内字符级高亮与同步滚动，支持逐块向左/向右一键复制。"), 0.0},
                {QStringLiteral("2. 三方合并与冲突裁决"), QStringLiteral("加载 Base/Local/Remote 三方文件，无冲突自动合并，冲突块一键选择保留方。"), 0.33},
                {QStringLiteral("3. INI 语义与目录 MD5 对比"), QStringLiteral("按 [Section]+Key 对比配置并保留注释；目录视图递归核验 MD5 并导出报告。"), 0.66}
            }
        },
        {
            QStringLiteral("平台部署 · 多级流程编排"),
            QStringLiteral("树形大流程 · 共享变量 · 压缩包浏览"),
            27,
            QStringLiteral("shots/03_deploy_config.png"),
            QStringLiteral("audio/ch03_deploy_plan.wav"),
            QStringLiteral("平台部署配置页支持多方案管理与多层级树形流程编排。您可以自由组合解压压缩包、拷贝目录、拷贝文件、原子迁移目录和新建目录等步骤，并通过方案级共享环境变量实现多步骤参数联动。点击浏览压缩包结构，还能在解压前以树形视图预览并精准勾选所需目录或文件。"),
            {QStringLiteral("多层级流程组"), QStringLiteral("解压/拷贝/迁移/建目录"), QStringLiteral("${VAR} 共享变量"), QStringLiteral("压缩包树形浏览")},
            QStringLiteral("点击左侧「示例」可一键生成完整可运行的演示方案；支持 Ctrl+C / Ctrl+V 复制粘贴整个大流程或子步骤。"),
            QStringLiteral("deploy"),
            QStringLiteral("config"),
            {
                {QStringLiteral("1. 编排大流程与嵌套子步骤"), QStringLiteral("按阶段划分大流程（解压、迁移、配置修改、SQL 升级），支持任意多层嵌套。"), 0.0},
                {QStringLiteral("2. 配置方案级共享环境变量"), QStringLiteral("在「环境变量」中定义 ${NODE_HOST} 等共享参数，跨多配置文件自动一致。"), 0.35},
                {QStringLiteral("3. 免解压浏览压缩包目录树"), QStringLiteral("点击「浏览压缩包结构」直接以树形视图筛选勾选目标目录或文件。"), 0.68}
            }
        },
        {
            QStringLiteral("平台部署 · 全格式配置修改与总表"),
            QStringLiteral("INI/CONF · Hosts · 多层级 XML · 总 CSV"),
            35,
            QStringLiteral("shots/04_deploy_rules.png"),
            QStringLiteral("audio/ch04_deploy_config.wav"),
            QStringLiteral("配置文件修改引擎全面支持 INI、CONF、Key-Value、hosts 映射以及任意深度的多层级 XML 节点与属性修改。内置特权文件原位覆写策略，修改 root 或达梦用户文件时完整保留属主权限；支持自动保编码读写与并排 Diff 预览。点击顶部配置总表，还可以在一张总表单中集中编辑全部配置文件，或通过总 CSV 一键导入与导出。"),
            {QStringLiteral("INI/CONF key=value"), QStringLiteral("/etc/hosts TAB 映射"), QStringLiteral("多层级 XML @属性"), QStringLiteral("配置总表 + 总 CSV")},
            QStringLiteral("修改深层 XML 时点击「从原文件读取键」自动生成带条件/序号的精准路径；在「配置总表」中可一键导入/导出总 CSV。"),
            QStringLiteral("deploy"),
            QStringLiteral("config"),
            {
                {QStringLiteral("1. 全格式规则与原文件读取"), QStringLiteral("支持 INI/CONF、/etc/hosts、任意深层 XML（[attr=\"v\"]/@属性）与注释行插入。"), 0.0},
                {QStringLiteral("2. 特权原位覆写与保编码读写"), QStringLiteral("支持 root/dmdba 等属主原位覆写保权限，自动识别并保持 GBK/UTF-8 原编码。"), 0.34},
                {QStringLiteral("3. 全方案配置总表与总 CSV"), QStringLiteral("在一张总表单集中编辑全部配置步骤，支持一键导出/导入总 CSV 与空白示例模板。"), 0.68}
            }
        },
        {
            QStringLiteral("平台部署 · 数据库脚本批量执行"),
            QStringLiteral("达梦 DM8 disql · 人大金仓 ksql · Shell"),
            31,
            QStringLiteral("shots/03_deploy_config.png"),
            QStringLiteral("audio/ch05_deploy_sql.wav"),
            QStringLiteral("数据库脚本批量执行模块深度适配国产达梦 DM8 的 disql、人大金仓 ksql、Shell 包装脚本与 SQLite。支持多数据源统一管理、按自然版本号智能排序海量 SQL 文件、执行前自动扫描 DROP 与 TRUNCATE 等高危语句，并支持配置执行后 SQL 断言校验与配对回退脚本。"),
            {QStringLiteral("达梦 DM8 disql"), QStringLiteral("人大金仓 ksql"), QStringLiteral("Shell + disql"), QStringLiteral("自然版本号排序")},
            QStringLiteral("批量导入大量 SQL 时点击「自然版本号排序」，可确保 V1.0.2.sql 正确排在 V1.0.10.sql 之前执行。"),
            QStringLiteral("deploy"),
            QStringLiteral("config"),
            {
                {QStringLiteral("1. 维护方案级数据源"), QStringLiteral("支持达梦 DM8 disql、金仓 ksql、Shell 与 SQLite，密码仅存内存会话态。"), 0.0},
                {QStringLiteral("2. 批量导入与高危扫描"), QStringLiteral("导入目录内全部 .sql/.sh 并按版本号排序，提前预警 DROP/TRUNCATE 风险。"), 0.35},
                {QStringLiteral("3. 执行后断言校验与回退"), QStringLiteral("配置验证 SQL 核验库表结果，并绑定配对回退脚本保障可逆上线。"), 0.70}
            }
        },
        {
            QStringLiteral("执行监控、结果校验与一键回退"),
            QStringLiteral("预检 · 实时流程图 · 事务回退 · 跨文件校验"),
            30,
            QStringLiteral("shots/05_deploy_execute.png"),
            QStringLiteral("audio/ch06_deploy_exec_verify.wav"),
            QStringLiteral("在执行监控页，点击执行前预检即可提前发现路径、权限与变量风险。执行过程中，流程图实时展示各步骤状态与日志输出，覆盖前自动生成备份，随时支持按步或全量事务级精准回退。部署完成后，前往结果校验页即可一键核验全量文件 MD5、配置落盘值及跨文件共享变量一致性。"),
            {QStringLiteral("执行前静态预检"), QStringLiteral("可视化流程图"), QStringLiteral("按步/全量精准回退"), QStringLiteral("跨文件一致性校验")},
            QStringLiteral("覆盖前自动无损备份原始字节，即便是 root 属主文件或新建目录，也能按逆序精准恢复。"),
            QStringLiteral("deploy"),
            QStringLiteral("execute"),
            {
                {QStringLiteral("1. 执行前静态预检"), QStringLiteral("一键排查压缩包缺失、目录无写权限、root 密码与未定义变量风险。"), 0.0},
                {QStringLiteral("2. 流程图监控与精准回退"), QStringLiteral("实时展示大流程进度与日志，任意步骤支持一键事务级回退。"), 0.35},
                {QStringLiteral("3. 全量 MD5 与一致性校验"), QStringLiteral("在「结果校验」页核验 MD5、配置落盘值及跨文件共享变量一致性。"), 0.70}
            }
        },
        {
            QStringLiteral("系统信息巡检与双架构现场交付"),
            QStringLiteral("环境巡检 · SHA-256 核验 · 双架构部署包"),
            33,
            QStringLiteral("shots/07_sysinfo.png"),
            QStringLiteral("audio/ch07_sysinfo_delivery.wav"),
            QStringLiteral("系统信息模块可一键巡检本机操作系统、内核版本、CPU 内存、磁盘与网络状态，辅助现场环境排障。全平台所有功能均已通过自动化单元测试，并同步产出 x86_64 全量版、轻量版与 ARM64 全量版三套免源码部署包，附带 SHA256 校验与中文输入法插件，助力高效、可靠、可回退的现场交付。"),
            {QStringLiteral("系统硬件/网络巡检"), QStringLiteral("x86_64 全量/轻量"), QStringLiteral("ARM64 全量包"), QStringLiteral("SHA-256 校验")},
            QStringLiteral("每次版本更新均同步产出 x86_64 与 ARM64 免源码包并内置 fcitx-qt5 中文输入法插件，解压即可投入现场使用。"),
            QStringLiteral("sysinfo"),
            QStringLiteral("system"),
            {
                {QStringLiteral("1. 本机系统与硬件巡检"), QStringLiteral("快速查看麒麟 OS 版本、架构、CPU 内存与磁盘容量，辅助环境排障。"), 0.0},
                {QStringLiteral("2. 双架构免源码统一交付"), QStringLiteral("同步提供 x86_64（全量/轻量）与 ARM64（全量）免源码便携包。"), 0.36},
                {QStringLiteral("3. SHA-256 核验与一键启动"), QStringLiteral("现场执行 sha256sum -c 校验后解压运行 ./TengWangge.sh 即可上线。"), 0.70}
            }
        }
    };
}

QString findShowcaseAssetDir()
{
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        QDir(appDir).filePath(QStringLiteral("../share/showcase")),
        QDir(appDir).filePath(QStringLiteral("share/showcase")),
        QDir(appDir).filePath(QStringLiteral("../../../resources/showcase")),
        QDir(appDir).filePath(QStringLiteral("../../../../resources/showcase")),
        QDir::current().filePath(QStringLiteral("resources/showcase"))
    };
    for (const QString &cand : candidates) {
        const QString clean = QDir::cleanPath(cand);
        if (QFileInfo::exists(QDir(clean).filePath(QStringLiteral("audio/ch01_overview.wav")))
            || QFileInfo::exists(QDir(clean).filePath(QStringLiteral("index.html")))) {
            return clean;
        }
    }
    return QString();
}

QString findAudioPlayerExecutable()
{
#ifdef Q_OS_MAC
    const QString afplay = QStandardPaths::findExecutable(QStringLiteral("afplay"));
    if (!afplay.isEmpty())
        return afplay;
#endif
    static const QStringList kPlayers = {
        QStringLiteral("paplay"),
        QStringLiteral("aplay"),
        QStringLiteral("pw-play"),
        QStringLiteral("play")
    };
    for (const QString &name : kPlayers) {
        const QString exe = QStandardPaths::findExecutable(name);
        if (!exe.isEmpty())
            return exe;
    }
    return QString();
}

QString formatSec(int sec)
{
    if (sec < 0)
        sec = 0;
    return QStringLiteral("%1:%2")
        .arg(sec / 60, 2, 10, QLatin1Char('0'))
        .arg(sec % 60, 2, 10, QLatin1Char('0'));
}

} // namespace

class ShowcasePage : public QWidget
{
public:
    explicit ShowcasePage(const ToolServices &services, QWidget *parent = nullptr)
        : QWidget(parent)
        , m_services(services)
        , m_chapters(buildChapters())
        , m_assetDir(findShowcaseAssetDir())
        , m_playerExe(findAudioPlayerExecutable())
    {
        auto *root = new QVBoxLayout(this);
        root->setContentsMargins(8, 6, 8, 6);
        root->setSpacing(6);

        // 顶部操作栏
        auto *topRow = new QHBoxLayout;
        topRow->setSpacing(6);
        m_titleLbl = ui::makeLabel(QStringLiteral("功能导览与语音演示"), "paneTitle");
        m_autoTourBtn = ui::makeActionButton(QStringLiteral("一键全程语音演示"), QStringLiteral("play"));
        m_jumpToolBtn = ui::makeActionButton(QStringLiteral("前往该工具体验"), QStringLiteral("arrow_right"));
        m_openWebBtn = ui::makeActionButton(QStringLiteral("浏览器打开完整演示页"), QStringLiteral("export"));
        m_openWebBtn->setToolTip(QStringLiteral("在系统浏览器中打开独立离线 HTML5 交互演示页（适合大屏汇报与培训）"));
        topRow->addWidget(m_titleLbl, 1);
        topRow->addWidget(m_autoTourBtn);
        topRow->addWidget(m_jumpToolBtn);
        topRow->addWidget(m_openWebBtn);
        root->addLayout(topRow);

        QSplitter *splitter = ui::makeSplitter(Qt::Horizontal, this);

        // 左侧：章节目录
        auto *leftPane = new QWidget;
        auto *leftLay = new QVBoxLayout(leftPane);
        leftLay->setContentsMargins(0, 0, 4, 0);
        leftLay->setSpacing(4);
        leftLay->addWidget(ui::makeLabel(QStringLiteral("演示章节（共 7 章）"), "fieldLabel"));
        m_chapterList = new QListWidget;
        m_chapterList->setMinimumWidth(210);
        for (int i = 0; i < m_chapters.size(); ++i) {
            const ShowcaseChapter &ch = m_chapters.at(i);
            auto *item = new QListWidgetItem(
                QStringLiteral("%1. %2\n    %3 (%4)")
                    .arg(i + 1)
                    .arg(ch.title, ch.subtitle, formatSec(ch.durationSec)));
            m_chapterList->addItem(item);
        }
        leftLay->addWidget(m_chapterList, 1);
        leftPane->setMaximumWidth(270);

        // 中间：截图舞台 + 同步字幕
        auto *centerPane = new QWidget;
        auto *centerLay = new QVBoxLayout(centerPane);
        centerLay->setContentsMargins(4, 0, 4, 0);
        centerLay->setSpacing(6);

        m_shotFrame = new QFrame;
        m_shotFrame->setFrameShape(QFrame::StyledPanel);
        auto *shotLay = new QVBoxLayout(m_shotFrame);
        shotLay->setContentsMargins(6, 6, 6, 6);
        m_shotLabel = new QLabel(QStringLiteral("正在加载界面截图..."));
        m_shotLabel->setAlignment(Qt::AlignCenter);
        m_shotLabel->setMinimumHeight(240);
        shotLay->addWidget(m_shotLabel, 1);
        centerLay->addWidget(m_shotFrame, 1);

        auto *subFrame = new QFrame;
        subFrame->setFrameShape(QFrame::StyledPanel);
        auto *subLay = new QVBoxLayout(subFrame);
        subLay->setContentsMargins(10, 8, 10, 8);
        subLay->setSpacing(4);
        m_audioStatusLbl = ui::makeLabel(QStringLiteral("语音解说字幕（点击下方「播放语音」开始播报）"), "fieldLabel");
        m_subtitleLbl = new QLabel;
        m_subtitleLbl->setWordWrap(true);
        subLay->addWidget(m_audioStatusLbl);
        subLay->addWidget(m_subtitleLbl);
        centerLay->addWidget(subFrame);

        // 右侧：分步操作演示与技巧提示
        auto *rightPane = new QWidget;
        auto *rightLay = new QVBoxLayout(rightPane);
        rightLay->setContentsMargins(4, 0, 0, 0);
        rightLay->setSpacing(6);
        rightLay->addWidget(ui::makeLabel(QStringLiteral("操作演示步骤（随语音自动高亮）"), "fieldLabel"));
        m_stepsList = new QListWidget;
        m_stepsList->setWordWrap(true);
        rightLay->addWidget(m_stepsList, 1);

        rightLay->addWidget(ui::makeLabel(QStringLiteral("核心能力与现场提示"), "fieldLabel"));
        m_tagsLbl = new QLabel;
        m_tagsLbl->setWordWrap(true);
        m_tipLbl = ui::makeLabel(QString(), "hint");
        m_tipLbl->setWordWrap(true);
        rightLay->addWidget(m_tagsLbl);
        rightLay->addWidget(m_tipLbl);
        rightPane->setMinimumWidth(250);
        rightPane->setMaximumWidth(330);

        splitter->addWidget(leftPane);
        splitter->addWidget(centerPane);
        splitter->addWidget(rightPane);
        splitter->setStretchFactor(0, 0);
        splitter->setStretchFactor(1, 1);
        splitter->setStretchFactor(2, 0);
        root->addWidget(splitter, 1);

        // 底部语音播放控制栏
        auto *ctrlRow = new QHBoxLayout;
        ctrlRow->setSpacing(6);
        m_prevBtn = new QPushButton(QStringLiteral("上一章"));
        m_playStopBtn = ui::makeActionButton(QStringLiteral("播放语音"), QStringLiteral("play"));
        m_nextBtn = new QPushButton(QStringLiteral("下一章"));
        m_progress = new QProgressBar;
        m_progress->setRange(0, 100);
        m_progress->setValue(0);
        m_progress->setTextVisible(false);
        m_progress->setFixedHeight(10);
        m_timeLbl = ui::makeLabel(QStringLiteral("00:00 / 00:00"), "code");
        m_autoNextChk = new QCheckBox(QStringLiteral("自动连播下一章"));
        m_autoNextChk->setChecked(true);
        ctrlRow->addWidget(m_prevBtn);
        ctrlRow->addWidget(m_playStopBtn);
        ctrlRow->addWidget(m_nextBtn);
        ctrlRow->addWidget(m_progress, 1);
        ctrlRow->addWidget(m_timeLbl);
        ctrlRow->addWidget(m_autoNextChk);
        root->addLayout(ctrlRow);

        m_tickTimer = new QTimer(this);
        m_tickTimer->setInterval(200);
        connect(m_tickTimer, &QTimer::timeout, this, &ShowcasePage::onTick);

        connect(m_chapterList, &QListWidget::currentRowChanged, this, [this](int row) {
            if (row >= 0 && row < m_chapters.size() && row != m_curIdx)
                selectChapter(row, m_isPlaying);
        });
        connect(m_prevBtn, &QPushButton::clicked, this, [this]() {
            selectChapter((m_curIdx - 1 + m_chapters.size()) % m_chapters.size(), m_isPlaying);
        });
        connect(m_nextBtn, &QPushButton::clicked, this, [this]() {
            selectChapter((m_curIdx + 1) % m_chapters.size(), m_isPlaying);
        });
        connect(m_playStopBtn, &QPushButton::clicked, this, [this]() {
            if (m_isPlaying)
                stopAudio();
            else
                playCurrentAudio();
        });
        connect(m_autoTourBtn, &QPushButton::clicked, this, [this]() {
            m_autoNextChk->setChecked(true);
            selectChapter(0, true);
        });
        connect(m_jumpToolBtn, &QPushButton::clicked, this, [this]() {
            if (m_curIdx < 0 || m_curIdx >= m_chapters.size())
                return;
            stopAudio();
            const ShowcaseChapter &ch = m_chapters.at(m_curIdx);
            if (!ch.jumpToolId.isEmpty())
                m_services.requestNavigation(ch.jumpToolId, ch.jumpPageId);
        });
        connect(m_openWebBtn, &QPushButton::clicked, this, [this]() {
            if (m_assetDir.isEmpty()) {
                m_services.showStatus(StatusState::Error, QStringLiteral("未找到演示资源目录 share/showcase"));
                return;
            }
            const QString htmlPath = QDir(m_assetDir).filePath(QStringLiteral("index.html"));
            if (!QFileInfo::exists(htmlPath)) {
                m_services.showStatus(StatusState::Error, QStringLiteral("未找到离线演示页：%1").arg(htmlPath));
                return;
            }
            QDesktopServices::openUrl(QUrl::fromLocalFile(htmlPath));
            m_services.showStatus(StatusState::Success, QStringLiteral("已在浏览器中打开完整语音演示页"));
        });

        selectChapter(0, false);
    }

    ~ShowcasePage() override
    {
        stopAudio();
    }

    void stopAudio()
    {
        m_isPlaying = false;
        m_tickTimer->stop();
        if (m_playerProc) {
            m_playerProc->disconnect(this);
            if (m_playerProc->state() != QProcess::NotRunning) {
                m_playerProc->terminate();
                if (!m_playerProc->waitForFinished(300))
                    m_playerProc->kill();
            }
            m_playerProc->deleteLater();
            m_playerProc = nullptr;
        }
        m_playStopBtn->setText(QStringLiteral("播放语音"));
        if (m_curIdx >= 0 && m_curIdx < m_chapters.size()) {
            m_audioStatusLbl->setText(QStringLiteral("语音解说字幕（已就绪，点击「播放语音」开始播报）"));
        }
    }

protected:
    void resizeEvent(QResizeEvent *e) override
    {
        QWidget::resizeEvent(e);
        updateScaledPixmap();
    }

private:
    void selectChapter(int idx, bool autoPlay)
    {
        stopAudio();
        m_curIdx = idx;
        if (m_chapterList->currentRow() != idx)
            m_chapterList->setCurrentRow(idx);

        const ShowcaseChapter &ch = m_chapters.at(idx);
        m_titleLbl->setText(QStringLiteral("第 %1 / %2 章 · %3")
                                .arg(idx + 1)
                                .arg(m_chapters.size())
                                .arg(ch.title));
        m_subtitleLbl->setText(ch.narration);
        m_tagsLbl->setText(QStringLiteral("亮点标签：%1").arg(ch.tags.join(QStringLiteral("  ·  "))));
        m_tipLbl->setText(QStringLiteral("技巧提示：%1").arg(ch.tip));
        m_progress->setValue(0);
        m_timeLbl->setText(QStringLiteral("00:00 / %1").arg(formatSec(ch.durationSec)));

        m_stepsList->clear();
        for (const ShowcaseStep &st : ch.steps) {
            auto *it = new QListWidgetItem(QStringLiteral("%1\n%2").arg(st.title, st.desc));
            m_stepsList->addItem(it);
        }
        if (m_stepsList->count() > 0)
            m_stepsList->setCurrentRow(0);

        m_currentPixmap = QPixmap();
        if (!m_assetDir.isEmpty()) {
            const QString imgPath = QDir(m_assetDir).filePath(ch.shotFile);
            if (QFileInfo::exists(imgPath))
                m_currentPixmap.load(imgPath);
        }
        updateScaledPixmap();

        if (autoPlay)
            playCurrentAudio();
    }

    void updateScaledPixmap()
    {
        if (m_currentPixmap.isNull()) {
            m_shotLabel->setPixmap(QPixmap());
            m_shotLabel->setText(QStringLiteral("界面示意图（请确认 share/showcase/shots 目录存在）"));
            return;
        }
        const QSize avail = m_shotLabel->size();
        if (avail.width() < 40 || avail.height() < 40)
            return;
        m_shotLabel->setPixmap(m_currentPixmap.scaled(avail, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }

    void playCurrentAudio()
    {
        if (m_curIdx < 0 || m_curIdx >= m_chapters.size())
            return;
        stopAudio();

        const ShowcaseChapter &ch = m_chapters.at(m_curIdx);
        const QString wavPath = m_assetDir.isEmpty() ? QString() : QDir(m_assetDir).filePath(ch.audioFile);
        if (wavPath.isEmpty() || !QFileInfo::exists(wavPath)) {
            m_services.showStatus(StatusState::Error, QStringLiteral("未找到中文语音文件：%1").arg(ch.audioFile));
            return;
        }
        if (m_playerExe.isEmpty()) {
            m_services.showStatus(StatusState::Error, QStringLiteral("未检测到系统音频播放器（paplay / aplay / afplay），可点击右上角在浏览器中播放"));
            return;
        }

        m_playerProc = new QProcess(this);
        connect(m_playerProc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
                this, [this](int exitCode, QProcess::ExitStatus status) {
                    const bool normalDone = m_isPlaying && status == QProcess::NormalExit && exitCode == 0;
                    stopAudio();
                    m_progress->setValue(100);
                    if (normalDone && m_autoNextChk->isChecked() && m_curIdx + 1 < m_chapters.size()) {
                        selectChapter(m_curIdx + 1, true);
                    }
                });

        m_playerProc->start(m_playerExe, {wavPath});
        if (!m_playerProc->waitForStarted(1500)) {
            stopAudio();
            m_services.showStatus(StatusState::Error, QStringLiteral("启动音频播放器失败：%1").arg(m_playerExe));
            return;
        }

        m_isPlaying = true;
        m_elapsed.restart();
        m_tickTimer->start();
        m_playStopBtn->setText(QStringLiteral("停止播报"));
        m_audioStatusLbl->setText(QStringLiteral("正在播报中文语音解说（第 %1 / %2 章）...").arg(m_curIdx + 1).arg(m_chapters.size()));
    }

    void onTick()
    {
        if (!m_isPlaying || m_curIdx < 0 || m_curIdx >= m_chapters.size())
            return;
        const ShowcaseChapter &ch = m_chapters.at(m_curIdx);
        const int elapsedSec = static_cast<int>(m_elapsed.elapsed() / 1000);
        const double ratio = ch.durationSec > 0
            ? qMin(1.0, static_cast<double>(m_elapsed.elapsed()) / (ch.durationSec * 1000.0))
            : 0.0;
        m_progress->setValue(static_cast<int>(ratio * 100.0));
        m_timeLbl->setText(QStringLiteral("%1 / %2").arg(formatSec(qMin(elapsedSec, ch.durationSec)), formatSec(ch.durationSec)));

        int activeStep = 0;
        for (int i = 0; i < ch.steps.size(); ++i) {
            if (ratio >= ch.steps.at(i).ratioAt)
                activeStep = i;
        }
        if (activeStep < m_stepsList->count() && m_stepsList->currentRow() != activeStep)
            m_stepsList->setCurrentRow(activeStep);
    }

    ToolServices m_services;
    QVector<ShowcaseChapter> m_chapters;
    QString m_assetDir;
    QString m_playerExe;
    int m_curIdx = -1;
    bool m_isPlaying = false;
    QPixmap m_currentPixmap;
    QProcess *m_playerProc = nullptr;
    QTimer *m_tickTimer = nullptr;
    QElapsedTimer m_elapsed;

    QLabel *m_titleLbl = nullptr;
    QPushButton *m_autoTourBtn = nullptr;
    QPushButton *m_jumpToolBtn = nullptr;
    QPushButton *m_openWebBtn = nullptr;
    QListWidget *m_chapterList = nullptr;
    QFrame *m_shotFrame = nullptr;
    QLabel *m_shotLabel = nullptr;
    QLabel *m_audioStatusLbl = nullptr;
    QLabel *m_subtitleLbl = nullptr;
    QListWidget *m_stepsList = nullptr;
    QLabel *m_tagsLbl = nullptr;
    QLabel *m_tipLbl = nullptr;
    QPushButton *m_prevBtn = nullptr;
    QPushButton *m_playStopBtn = nullptr;
    QPushButton *m_nextBtn = nullptr;
    QProgressBar *m_progress = nullptr;
    QLabel *m_timeLbl = nullptr;
    QCheckBox *m_autoNextChk = nullptr;
};

ToolInfo ShowcaseTool::info() const
{
    ToolInfo ti;
    ti.id = QStringLiteral("showcase");
    ti.title = QStringLiteral("功能导览");
    ti.summary = QStringLiteral("全功能语音操作演示中心（7 大章节中文解说、实机截图与一键工具跳转）");
    ti.iconKey = QStringLiteral("showcase");
    ti.category = QStringLiteral("平台导航");
    ti.keywords = QStringList{QStringLiteral("gndl"), QStringLiteral("tour"), QStringLiteral("demo"),
                              QStringLiteral("audio"), QStringLiteral("语音"), QStringLiteral("演示")};
    ti.order = 15;
    return ti;
}

bool ShowcaseTool::initialize(const ToolContext &context, QString *error)
{
    (void)error;
    m_context = context;
    return true;
}

QVector<ToolPage> ShowcaseTool::createPages()
{
    m_page = new ShowcasePage(m_context.services);
    QVector<ToolPage> pages;
    pages.append({PageInfo{QStringLiteral("tour"), QStringLiteral("语音导览与演示"),
                           QStringLiteral("7 大模块中文语音解说与操作演示"), QStringLiteral("info")},
                  m_page});
    return pages;
}

void ShowcaseTool::activated()
{
    m_context.services.showStatus(StatusState::Info, QStringLiteral("点击「一键全程语音演示」即可收听全平台功能介绍"));
}

void ShowcaseTool::deactivated()
{
    if (m_page)
        m_page->stopAudio();
}

void ShowcaseTool::shutdown()
{
    if (m_page)
        m_page->stopAudio();
}

} // namespace tw
