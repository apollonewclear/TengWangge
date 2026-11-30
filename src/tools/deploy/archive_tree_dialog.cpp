#include "tools/deploy/archive_tree_dialog.h"

#include "shell/page_chrome.h"
#include "shell/theme.h"

#include <QBrush>
#include <QComboBox>
#include <QHBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

namespace tw {
namespace {

constexpr int kRoleRelPath = Qt::UserRole;
constexpr int kRoleIsDir = Qt::UserRole + 1;

} // namespace

ArchiveTreeDialog::ArchiveTreeDialog(Mode mode, const QVector<Source> &sources, QWidget *parent)
    : QDialog(parent)
    , m_mode(mode)
    , m_sources(sources)
    , m_filterTimer(new QTimer(this))
{
    m_filterTimer->setSingleShot(true);
    m_filterTimer->setInterval(120);
    connect(m_filterTimer, &QTimer::timeout, this, &ArchiveTreeDialog::applyFilter);

    if (mode == Mode::PreviewOnly)
        setWindowTitle(QStringLiteral("压缩包解压内容预检"));
    else if (mode == Mode::PickDirectory)
        setWindowTitle(QStringLiteral("从解压结果选择源目录"));
    else
        setWindowTitle(QStringLiteral("从解压结果选择源文件"));
    resize(740, 520);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(10, 8, 10, 8);
    root->setSpacing(6);

    // ---- 顶部：来源解压步骤 + 实时搜索框 ----
    auto *topRow = new QHBoxLayout;
    topRow->setContentsMargins(0, 0, 0, 0);
    topRow->setSpacing(6);

    if (m_sources.size() > 1) {
        QLabel *srcLbl = ui::makeLabel(QStringLiteral("来源解压:"), "fieldLabel");
        srcLbl->setWordWrap(false);
        m_sourceCombo = new QComboBox;
        for (const Source &s : m_sources)
            m_sourceCombo->addItem(s.label);
        m_sourceCombo->setMinimumWidth(210);
        topRow->addWidget(srcLbl);
        topRow->addWidget(m_sourceCombo);
        connect(m_sourceCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this](int) { rebuildTreeForCurrentSource(); });
    }

    m_searchEdit = new QLineEdit;
    m_searchEdit->setPlaceholderText(mode == Mode::PickDirectory
                                         ? QStringLiteral("输入目录名关键字实时过滤...")
                                         : QStringLiteral("输入目录或文件名关键字实时过滤（如 conf、.ini、bin）..."));
    m_searchEdit->setClearButtonEnabled(true);
    QPushButton *expandBtn = new QPushButton(QStringLiteral("展开一层"));
    QPushButton *collapseBtn = new QPushButton(QStringLiteral("全部折叠"));

    topRow->addWidget(m_searchEdit, 1);
    topRow->addWidget(expandBtn);
    topRow->addWidget(collapseBtn);
    root->addLayout(topRow);

    // ---- 汇总提示 ----
    m_summaryLabel = ui::makeLabel(QStringLiteral("—"), "hint");
    m_summaryLabel->setWordWrap(false);
    root->addWidget(m_summaryLabel);

    // ---- 目录树 ----
    m_tree = new QTreeWidget;
    m_tree->setHeaderLabels({QStringLiteral("目录 / 文件名"), QStringLiteral("类型"), QStringLiteral("内含文件数")});
    m_tree->setAlternatingRowColors(true);
    m_tree->setUniformRowHeights(true);
    m_tree->setIndentation(18);
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tree->header()->setSectionResizeMode(1, QHeaderView::Fixed);
    m_tree->setColumnWidth(1, 68);
    m_tree->header()->setSectionResizeMode(2, QHeaderView::Fixed);
    m_tree->setColumnWidth(2, 86);
    root->addWidget(m_tree, 1);

    // ---- 底部选中预览与确定/取消 ----
    auto *bottomRow = new QHBoxLayout;
    bottomRow->setContentsMargins(0, 0, 0, 0);
    bottomRow->setSpacing(6);

    m_selectedLabel = ui::makeLabel(QStringLiteral("未选择"), "code");
    m_selectedLabel->setWordWrap(false);
    m_selectedLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_selectedLabel->setMinimumWidth(0);

    m_okBtn = ui::makeActionButton(
        mode == Mode::PreviewOnly ? QStringLiteral("关闭") : QStringLiteral("选择此路径"),
        mode == Mode::PreviewOnly ? QStringLiteral("info") : QStringLiteral("save"));
    QPushButton *cancelBtn = new QPushButton(QStringLiteral("取消"));

    bottomRow->addWidget(m_selectedLabel, 1);
    if (mode != Mode::PreviewOnly)
        bottomRow->addWidget(cancelBtn);
    bottomRow->addWidget(m_okBtn);
    root->addLayout(bottomRow);

    connect(m_searchEdit, &QLineEdit::textChanged, this, [this](const QString &) {
        m_filterTimer->start();
    });
    connect(expandBtn, &QPushButton::clicked, this, [this]() {
        m_tree->expandToDepth(2);
    });
    connect(collapseBtn, &QPushButton::clicked, this, [this]() {
        m_tree->collapseAll();
        if (m_tree->topLevelItemCount() > 0)
            m_tree->topLevelItem(0)->setExpanded(true);
    });
    connect(m_tree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *, QTreeWidgetItem *) {
        updateSelectionState();
    });
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *, int) {
        if (m_mode != Mode::PreviewOnly)
            acceptCurrent();
    });
    connect(m_okBtn, &QPushButton::clicked, this, [this]() {
        if (m_mode == Mode::PreviewOnly)
            accept();
        else
            acceptCurrent();
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    rebuildTreeForCurrentSource();
}

void ArchiveTreeDialog::setSearchText(const QString &text)
{
    m_searchEdit->setText(text);
    applyFilter();
}

int ArchiveTreeDialog::visibleLeafCountForTest() const
{
    int count = 0;
    std::function<void(QTreeWidgetItem *)> walk = [&](QTreeWidgetItem *it) {
        if (!it || it->isHidden())
            return;
        if (it->childCount() == 0)
            ++count;
        for (int i = 0; i < it->childCount(); ++i)
            walk(it->child(i));
    };
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
        walk(m_tree->topLevelItem(i));
    return count;
}

void ArchiveTreeDialog::rebuildTreeForCurrentSource()
{
    const Theme &theme = Theme::workbench();
    m_tree->setUpdatesEnabled(false);
    m_tree->clear();

    const int srcIdx = m_sourceCombo ? m_sourceCombo->currentIndex() : 0;
    if (srcIdx < 0 || srcIdx >= m_sources.size()) {
        m_tree->setUpdatesEnabled(true);
        return;
    }

    const Source &src = m_sources.at(srcIdx);
    const dep::ArchiveInspectResult &info = src.inspect;
    if (!info.ok) {
        m_summaryLabel->setText(QStringLiteral("无法预检压缩包：%1").arg(info.error));
        m_tree->setUpdatesEnabled(true);
        updateSelectionState();
        return;
    }

    m_summaryLabel->setText(
        QStringLiteral("压缩包：%1  |  共 %2 个文件，%3 个目录%4")
            .arg(src.label)
            .arg(info.fileCount)
            .arg(info.allSubDirs.size())
            .arg(m_mode == Mode::PickDirectory ? QStringLiteral("（仅展示目录节点，双击即可选中）") : QString()));

    // 预统计每个目录下的文件总数（包含子目录）
    QHash<QString, int> dirFileCounts;
    for (const QString &rel : info.allFiles) {
        const QStringList parts = rel.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        QString acc;
        for (int i = 0; i < parts.size() - 1; ++i) {
            acc = acc.isEmpty() ? parts.at(i) : (acc + QLatin1Char('/') + parts.at(i));
            dirFileCounts[acc] += 1;
        }
    }

    // 根节点（代表解压根目录）
    auto *rootNode = new QTreeWidgetItem(m_tree);
    rootNode->setText(0, src.baseExpr.isEmpty() ? QStringLiteral("（解压根目录）")
                                                : QStringLiteral("%1  （解压根目录）").arg(src.baseExpr));
    rootNode->setText(1, QStringLiteral("目录"));
    rootNode->setTextAlignment(1, Qt::AlignCenter);
    rootNode->setText(2, QString::number(info.fileCount));
    rootNode->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
    rootNode->setData(0, kRoleRelPath, QString());
    rootNode->setData(0, kRoleIsDir, true);
    rootNode->setForeground(0, QBrush(theme.primary));

    QHash<QString, QTreeWidgetItem *> dirNodes;
    auto ensureDir = [&](const QString &dirPath) -> QTreeWidgetItem * {
        if (dirPath.isEmpty())
            return rootNode;
        if (dirNodes.contains(dirPath))
            return dirNodes.value(dirPath);

        const QStringList parts = dirPath.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        QString acc;
        QTreeWidgetItem *parent = rootNode;
        for (const QString &part : parts) {
            acc = acc.isEmpty() ? part : (acc + QLatin1Char('/') + part);
            if (!dirNodes.contains(acc)) {
                auto *node = new QTreeWidgetItem(parent);
                node->setText(0, part + QLatin1Char('/'));
                node->setText(1, QStringLiteral("目录"));
                node->setTextAlignment(1, Qt::AlignCenter);
                node->setText(2, QString::number(dirFileCounts.value(acc, 0)));
                node->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
                node->setData(0, kRoleRelPath, acc);
                node->setData(0, kRoleIsDir, true);
                node->setForeground(0, QBrush(theme.primary));
                dirNodes.insert(acc, node);
            }
            parent = dirNodes.value(acc);
        }
        return parent;
    };

    for (const QString &d : info.allSubDirs)
        ensureDir(d);

    if (m_mode != Mode::PickDirectory) {
        for (const QString &rel : info.allFiles) {
            const int slash = rel.lastIndexOf(QLatin1Char('/'));
            const QString dirPart = (slash > 0) ? rel.left(slash) : QString();
            const QString fileName = (slash >= 0) ? rel.mid(slash + 1) : rel;
            QTreeWidgetItem *parent = ensureDir(dirPart);
            auto *fileItem = new QTreeWidgetItem(parent);
            fileItem->setText(0, fileName);
            fileItem->setText(1, QStringLiteral("文件"));
            fileItem->setTextAlignment(1, Qt::AlignCenter);
            fileItem->setData(0, kRoleRelPath, rel);
            fileItem->setData(0, kRoleIsDir, false);
        }
    }

    rootNode->setExpanded(true);
    m_tree->setCurrentItem(rootNode);
    m_tree->setUpdatesEnabled(true);

    if (!m_searchEdit->text().trimmed().isEmpty())
        applyFilter();
    updateSelectionState();
}

void ArchiveTreeDialog::applyFilter()
{
    const QString kw = m_searchEdit->text().trimmed();
    m_tree->setUpdatesEnabled(false);
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
        filterRecursive(m_tree->topLevelItem(i), kw);
    if (kw.isEmpty() && m_tree->topLevelItemCount() > 0) {
        m_tree->collapseAll();
        m_tree->topLevelItem(0)->setExpanded(true);
    }
    m_tree->setUpdatesEnabled(true);
}

bool ArchiveTreeDialog::filterRecursive(QTreeWidgetItem *item, const QString &kw)
{
    if (!item)
        return false;
    if (kw.isEmpty()) {
        item->setHidden(false);
        for (int i = 0; i < item->childCount(); ++i)
            filterRecursive(item->child(i), kw);
        return true;
    }

    const QString rel = item->data(0, kRoleRelPath).toString();
    const bool selfMatch = rel.contains(kw, Qt::CaseInsensitive)
        || item->text(0).contains(kw, Qt::CaseInsensitive);

    bool childMatched = false;
    for (int i = 0; i < item->childCount(); ++i) {
        if (filterRecursive(item->child(i), kw))
            childMatched = true;
    }

    const bool visible = selfMatch || childMatched;
    item->setHidden(!visible);
    if (childMatched)
        item->setExpanded(true);
    return visible;
}

void ArchiveTreeDialog::updateSelectionState()
{
    if (m_mode == Mode::PreviewOnly) {
        QTreeWidgetItem *cur = m_tree->currentItem();
        const QString rel = cur ? cur->data(0, kRoleRelPath).toString() : QString();
        m_selectedLabel->setText(rel.isEmpty() ? QStringLiteral("当前位置：解压根目录")
                                               : QStringLiteral("当前路径：%1").arg(rel));
        m_okBtn->setEnabled(true);
        return;
    }

    const int srcIdx = m_sourceCombo ? m_sourceCombo->currentIndex() : 0;
    const QString baseExpr = (srcIdx >= 0 && srcIdx < m_sources.size()) ? m_sources.at(srcIdx).baseExpr : QString();
    QTreeWidgetItem *cur = m_tree->currentItem();
    if (!cur) {
        m_selectedExpr.clear();
        m_selectedLabel->setText(QStringLiteral("请在上方目录树中选择一项"));
        m_okBtn->setEnabled(false);
        return;
    }

    const bool isDir = cur->data(0, kRoleIsDir).toBool();
    const QString rel = cur->data(0, kRoleRelPath).toString();
    const bool valid = (m_mode == Mode::PickDirectory) ? isDir : !isDir;
    if (!valid) {
        m_selectedExpr.clear();
        m_selectedLabel->setText(m_mode == Mode::PickDirectory
                                     ? QStringLiteral("请选择一个目录节点")
                                     : QStringLiteral("请选择一个具体文件节点（不可选目录）"));
        m_okBtn->setEnabled(false);
        return;
    }

    if (rel.isEmpty())
        m_selectedExpr = baseExpr;
    else if (baseExpr.isEmpty())
        m_selectedExpr = rel;
    else
        m_selectedExpr = baseExpr + QLatin1Char('/') + rel;

    m_selectedLabel->setText(QStringLiteral("已选：%1").arg(m_selectedExpr));
    m_okBtn->setEnabled(!m_selectedExpr.isEmpty());
}

void ArchiveTreeDialog::acceptCurrent()
{
    updateSelectionState();
    if (m_okBtn->isEnabled() && !m_selectedExpr.isEmpty())
        accept();
}

} // namespace tw
