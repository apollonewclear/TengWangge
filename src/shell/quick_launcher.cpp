#include "shell/quick_launcher.h"

#include "shell/icon_factory.h"
#include "shell/page_chrome.h"
#include "shell/theme.h"

#include <QFontMetrics>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QPainter>
#include <QShowEvent>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

namespace tw {
namespace {

enum PaletteRole {
    CommandIdRole = Qt::UserRole + 1,
    IconKeyRole,
    CategoryRole,
    SummaryRole,
    ShortcutRole,
    AvailableRole,
    IsCommandRole,
};

constexpr int kRowHeight = 52;

class CommandPaletteDelegate final : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override
    {
        return QSize(0, kRowHeight);
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        const Theme &theme = Theme::workbench();
        const bool selected = option.state & QStyle::State_Selected;
        const bool hovered = option.state & QStyle::State_MouseOver;
        const bool avail = index.data(AvailableRole).toBool();
        const bool isCmd = index.data(IsCommandRole).toBool();

        const QRect rect = option.rect;
        const QRect card = rect.adjusted(6, 2, -6, -2);

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);

        if (selected) {
            painter->setPen(QPen(theme.chromeSelectedBorder, 1));
            painter->setBrush(theme.chromeSelected);
            painter->drawRoundedRect(card, 7, 7);
            painter->setPen(Qt::NoPen);
            painter->setBrush(isCmd ? theme.accent : theme.primary);
            painter->drawRoundedRect(QRectF(card.left() + 1, card.top() + 8, 3.0, card.height() - 16), 1.5, 1.5);
        } else if (hovered) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(theme.chromeHover);
            painter->drawRoundedRect(card, 7, 7);
        }

        // 左侧 32x32 图标底座卡片
        const QRect iconBox(card.left() + 10, card.top() + (card.height() - 32) / 2, 32, 32);
        painter->setPen(QPen(theme.borderSoft, 1));
        painter->setBrush(theme.chromeRaised);
        painter->drawRoundedRect(iconBox, 7, 7);

        const QString iconKey = index.data(IconKeyRole).toString();
        const qreal dpr = painter->device() ? painter->device()->devicePixelRatioF() : 2.0;
        const QColor mainC = !avail ? theme.disabledText : (isCmd ? theme.accent : theme.primary);
        const QColor accC = !avail ? theme.disabledText : (isCmd ? theme.primary : theme.accent);
        const QPixmap px = IconFactory::pixmap(iconKey, 18, mainC, dpr, accC);
        painter->drawPixmap(iconBox.left() + 7, iconBox.top() + 7, px);

        // 右侧快捷键帽（如 Ctrl+4 / Ctrl+Shift+T）
        const QString shortcut = index.data(ShortcutRole).toString();
        int rightEdge = card.right() - 10;
        if (!shortcut.isEmpty()) {
            QFont keyFont(theme.monoFamily);
            keyFont.setPixelSize(11);
            const QFontMetrics kfm(keyFont);
            const int kw = kfm.horizontalAdvance(shortcut) + 14;
            const QRect keyRect(rightEdge - kw, card.top() + (card.height() - 22) / 2, kw, 22);
            painter->setPen(QPen(theme.border, 1));
            painter->setBrush(theme.panel);
            painter->drawRoundedRect(keyRect, 5, 5);
            painter->setFont(keyFont);
            painter->setPen(theme.textMuted);
            painter->drawText(keyRect, Qt::AlignCenter, shortcut);
            rightEdge = keyRect.left() - 8;
        }

        // 第一行：粗体标题 + 分类胶囊徽章
        const int textLeft = iconBox.right() + 11;
        const int topLineY = card.top() + 6;

        QFont titleFont = option.font;
        titleFont.setPixelSize(13);
        titleFont.setBold(true);
        const QFontMetrics tfm(titleFont);
        const QString title = index.data(Qt::DisplayRole).toString();

        const QString cat = index.data(CategoryRole).toString();
        QFont catFont = option.font;
        catFont.setPixelSize(10);
        catFont.setBold(false);
        const QFontMetrics cfm(catFont);
        const int catW = cat.isEmpty() ? 0 : (cfm.horizontalAdvance(cat) + 12);

        const int maxTitleW = qMax(40, rightEdge - textLeft - (catW > 0 ? catW + 8 : 0));
        const QString elidedTitle = tfm.elidedText(title, Qt::ElideRight, maxTitleW);
        const int actualTitleW = tfm.horizontalAdvance(elidedTitle);

        painter->setFont(titleFont);
        painter->setPen(avail ? theme.text : theme.disabledText);
        painter->drawText(QRect(textLeft, topLineY, actualTitleW + 2, 19),
                          Qt::AlignLeft | Qt::AlignVCenter, elidedTitle);

        if (!cat.isEmpty()) {
            const QRect catRect(textLeft + actualTitleW + 8, topLineY + 1, catW, 17);
            painter->setPen(QPen(isCmd ? theme.lockBorder : theme.chromeSelectedBorder, 1));
            painter->setBrush(isCmd ? theme.lockBg : theme.selectionSoft);
            painter->drawRoundedRect(catRect, 4, 4);
            painter->setFont(catFont);
            painter->setPen(isCmd ? theme.lockText : theme.primary);
            painter->drawText(catRect, Qt::AlignCenter, cat);
        }

        // 第二行：柔和副标题简介
        QFont subFont = option.font;
        subFont.setPixelSize(11);
        subFont.setBold(false);
        const QFontMetrics sfm(subFont);
        const QString summary = index.data(SummaryRole).toString();
        const QRect subRect(textLeft, topLineY + 20, qMax(40, rightEdge - textLeft), 16);
        painter->setFont(subFont);
        painter->setPen(theme.textMuted);
        painter->drawText(subRect, Qt::AlignLeft | Qt::AlignVCenter,
                          sfm.elidedText(summary, Qt::ElideRight, subRect.width()));

        painter->restore();
    }
};

bool matchesCommand(const QuickLauncherDialog::CommandItem &cmd, const QString &query)
{
    const QString trimmed = query.trimmed();
    if (trimmed.isEmpty())
        return true;
    const QStringList terms = trimmed.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (const QString &term : terms) {
        bool hit = cmd.title.contains(term, Qt::CaseInsensitive)
                || cmd.id.contains(term, Qt::CaseInsensitive)
                || cmd.summary.contains(term, Qt::CaseInsensitive)
                || QStringLiteral("命令").contains(term, Qt::CaseInsensitive);
        if (!hit) {
            for (const QString &kw : cmd.keywords) {
                if (kw.contains(term, Qt::CaseInsensitive)) {
                    hit = true;
                    break;
                }
            }
        }
        if (!hit)
            return false;
    }
    return true;
}

} // namespace

QuickLauncherDialog::QuickLauncherDialog(QWidget *parent)
    : QDialog(parent, Qt::Dialog | Qt::FramelessWindowHint)
{
    const Theme &theme = Theme::workbench();
    setObjectName(QStringLiteral("quickLauncher"));
    setWindowTitle(QStringLiteral("全局命令面板 (Ctrl+K)"));
    resize(600, 440);

    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    auto *frame = new QFrame(this);
    frame->setObjectName(QStringLiteral("quickLauncherFrame"));
    frame->setAttribute(Qt::WA_StyledBackground, true);
    auto *layout = new QVBoxLayout(frame);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // ---- 顶部 46px 悬浮搜索头 ----
    auto *searchRowWrap = new QFrame(frame);
    searchRowWrap->setObjectName(QStringLiteral("quickLauncherHeader"));
    searchRowWrap->setFixedHeight(48);
    auto *searchRow = new QHBoxLayout(searchRowWrap);
    searchRow->setContentsMargins(14, 6, 12, 6);
    searchRow->setSpacing(8);

    auto *searchIcon = new QLabel(searchRowWrap);
    searchIcon->setFixedSize(18, 18);
    searchIcon->setPixmap(IconFactory::pixmap(QStringLiteral("search"), 18, theme.primary, 2.0, theme.accent));
    searchRow->addWidget(searchIcon);

    m_query = new QLineEdit(searchRowWrap);
    m_query->setObjectName(QStringLiteral("quickLauncherInput"));
    m_query->setPlaceholderText(QStringLiteral("输入工具名、拼音首字母 (wjdb / ptbs) 或全局命令 (深色 / 紧凑 / 侧栏)..."));
    m_query->setClearButtonEnabled(true);
    m_query->setAccessibleName(QStringLiteral("快速搜索工具与命令"));
    m_query->installEventFilter(this);
    searchRow->addWidget(m_query, 1);

    auto *escTag = new QLabel(QStringLiteral("ESC"), searchRowWrap);
    escTag->setObjectName(QStringLiteral("quickLauncherKeycap"));
    searchRow->addWidget(escTag);
    layout->addWidget(searchRowWrap);

    // ---- 中部双行富样式列表 ----
    m_list = new QListWidget(frame);
    m_list->setObjectName(QStringLiteral("quickLauncherList"));
    m_list->setItemDelegate(new CommandPaletteDelegate(m_list));
    m_list->setMouseTracking(true);
    m_list->setUniformItemSizes(true);
    m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setFrameShape(QFrame::NoFrame);
    layout->addWidget(m_list, 1);

    // ---- 底部极简快捷键提示栏 ----
    auto *footer = new QFrame(frame);
    footer->setObjectName(QStringLiteral("quickLauncherFooter"));
    footer->setFixedHeight(30);
    auto *footLay = new QHBoxLayout(footer);
    footLay->setContentsMargins(14, 0, 14, 0);
    footLay->addWidget(ui::makeLabel(QStringLiteral("↑↓ 选择  ·  ↵ 执行  ·  Ctrl+0 工具中心  ·  Esc 关闭"), "hint", footer));
    footLay->addStretch(1);
    m_countLbl = ui::makeLabel(QString(), "hint", footer);
    footLay->addWidget(m_countLbl);
    layout->addWidget(footer);

    outer->addWidget(frame);

    connect(m_query, &QLineEdit::textChanged, this, [this](const QString &) { rebuildList(); });
    connect(m_list, &QListWidget::itemActivated, this, [this](QListWidgetItem *) { acceptCurrent(); });
    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem *) { acceptCurrent(); });
}

void QuickLauncherDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    if (QWidget *p = parentWidget()) {
        const QPoint topLeft = p->mapToGlobal(QPoint(0, 0));
        const int x = topLeft.x() + (p->width() - width()) / 2;
        const int y = topLeft.y() + qBound(48, p->height() * 14 / 100, 110);
        move(x, y);
    }
    m_query->setFocus();
}

void QuickLauncherDialog::setTools(const QVector<ToolInfo> &tools, const QVector<bool> &available)
{
    m_tools = tools;
    m_available = available;
    m_selectedIndex = -1;
    m_selectedCommandId.clear();
    m_query->clear();
    rebuildList();
    m_query->setFocus();
}

void QuickLauncherDialog::setCommands(const QVector<CommandItem> &commands)
{
    m_commands = commands;
    rebuildList();
}

void QuickLauncherDialog::setQuery(const QString &query)
{
    m_query->setText(query);
}

int QuickLauncherDialog::matchedCount() const
{
    return m_list->count();
}

bool QuickLauncherDialog::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_query && event->type() == QEvent::KeyPress) {
        auto *ke = static_cast<QKeyEvent *>(event);
        if (ke->key() == Qt::Key_Down && m_list->count() > 0) {
            const int next = qMin(m_list->count() - 1, m_list->currentRow() + 1);
            m_list->setCurrentRow(next);
            return true;
        }
        if (ke->key() == Qt::Key_Up && m_list->count() > 0) {
            const int prev = qMax(0, m_list->currentRow() - 1);
            m_list->setCurrentRow(prev);
            return true;
        }
        if (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter) {
            acceptCurrent();
            return true;
        }
    }
    return QDialog::eventFilter(watched, event);
}

void QuickLauncherDialog::rebuildList()
{
    const QString kw = m_query->text().trimmed();
    m_list->clear();

    for (int i = 0; i < m_tools.size(); ++i) {
        const ToolInfo &info = m_tools.at(i);
        const bool avail = (i < m_available.size()) ? m_available.at(i) : true;
        if (!info.matchesQuery(kw))
            continue;
        auto *item = new QListWidgetItem(info.title);
        item->setData(Qt::UserRole, i);
        item->setData(IconKeyRole, info.iconKey);
        item->setData(CategoryRole, info.effectiveCategory());
        item->setData(SummaryRole, avail ? (info.summary.isEmpty() ? info.id : info.summary)
                                         : QStringLiteral("当前模块不可用"));
        if (i < 9)
            item->setData(ShortcutRole, QStringLiteral("Ctrl+%1").arg(i + 1));
        item->setData(AvailableRole, avail);
        item->setData(IsCommandRole, false);
        item->setSizeHint(QSize(0, kRowHeight));
        m_list->addItem(item);
    }

    for (const CommandItem &cmd : m_commands) {
        if (!matchesCommand(cmd, kw))
            continue;
        auto *item = new QListWidgetItem(cmd.title);
        item->setData(Qt::UserRole, -1);
        item->setData(CommandIdRole, cmd.id);
        item->setData(IconKeyRole, cmd.iconKey.isEmpty() ? QStringLiteral("overview") : cmd.iconKey);
        item->setData(CategoryRole, QStringLiteral("全局命令"));
        item->setData(SummaryRole, cmd.summary);
        item->setData(ShortcutRole, cmd.shortcutHint);
        item->setData(AvailableRole, true);
        item->setData(IsCommandRole, true);
        item->setSizeHint(QSize(0, kRowHeight));
        m_list->addItem(item);
    }

    if (m_list->count() > 0)
        m_list->setCurrentRow(0);
    if (m_countLbl)
        m_countLbl->setText(QStringLiteral("共 %1 项").arg(m_list->count()));
}

void QuickLauncherDialog::acceptCurrent()
{
    QListWidgetItem *cur = m_list->currentItem();
    if (!cur)
        return;
    m_selectedIndex = cur->data(Qt::UserRole).toInt();
    m_selectedCommandId = cur->data(CommandIdRole).toString();
    accept();
}

} // namespace tw
