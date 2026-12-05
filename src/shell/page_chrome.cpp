#include "shell/page_chrome.h"

#include "shell/icon_factory.h"
#include "shell/theme.h"

#include <QAbstractItemView>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QSplitter>
#include <QSplitterHandle>
#include <QStyle>
#include <QTableWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QVariant>

namespace tw {
namespace ui {
namespace {

// 横竖通用五圆点抓手分割条（..... / ⋮），1:1 还原工业软件分栏拖拽条。
class DottedSplitterHandle final : public QSplitterHandle
{
public:
    DottedSplitterHandle(Qt::Orientation orientation, QSplitter *parent)
        : QSplitterHandle(orientation, parent)
    {
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        QSplitterHandle::paintEvent(event);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::workbench().chromeDisabled);
        const qreal cx = width() / 2.0;
        const qreal cy = height() / 2.0;
        for (int i = -2; i <= 2; ++i) {
            if (orientation() == Qt::Vertical)
                p.drawEllipse(QPointF(cx + i * 5.0, cy), 1.1, 1.1);
            else
                p.drawEllipse(QPointF(cx, cy + i * 5.0), 1.1, 1.1);
        }
    }
};

class DottedSplitter final : public QSplitter
{
public:
    explicit DottedSplitter(Qt::Orientation orientation, QWidget *parent = nullptr)
        : QSplitter(orientation, parent)
    {
    }

protected:
    QSplitterHandle *createHandle() override
    {
        return new DottedSplitterHandle(orientation(), this);
    }
};

} // namespace

QLabel *makeLabel(const QString &text, const char *role, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setProperty("role", QString::fromLatin1(role));
    label->setWordWrap(true);
    return label;
}

void setRole(QWidget *widget, const char *role)
{
    if (!widget)
        return;
    const QString next = QString::fromLatin1(role);
    if (widget->property("role").toString() == next)
        return;
    widget->setProperty("role", next);
    if (QStyle *s = widget->style()) {
        s->unpolish(widget);
        s->polish(widget);
    }
    widget->update();
}

QFrame *makeCard(QWidget *parent)
{
    auto *card = new QFrame(parent);
    card->setProperty("role", QStringLiteral("card"));
    return card;
}

QFrame *makeToolbar(QWidget *parent)
{
    auto *bar = new QFrame(parent);
    bar->setProperty("role", QStringLiteral("toolbar"));
    return bar;
}

QPushButton *makeActionButton(const QString &text, const QString &iconKey, QWidget *parent)
{
    const Theme &theme = Theme::workbench();
    auto *btn = new QPushButton(text, parent);
    if (!iconKey.isEmpty()) {
        btn->setIcon(IconFactory::icon(iconKey, theme.primary, theme.primary,
                                       theme.disabledText, theme.accent));
        btn->setIconSize(QSize(15, 15));
    }
    return btn;
}

QSplitter *makeSplitter(Qt::Orientation orientation, QWidget *parent)
{
    auto *splitter = new DottedSplitter(orientation, parent);
    splitter->setChildrenCollapsible(false);
    splitter->setHandleWidth(6);
    return splitter;
}

void configureDataTable(QTableWidget *table, const QStringList &headers)
{
    if (!table)
        return;
    table->setColumnCount(headers.size());
    table->setHorizontalHeaderLabels(headers);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setAlternatingRowColors(false);
    table->setShowGrid(true);
    table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    table->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    table->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    table->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setDefaultSectionSize(28);
    table->horizontalHeader()->setHighlightSections(false);
    table->horizontalHeader()->setStretchLastSection(false);
    table->horizontalHeader()->setDefaultAlignment(Qt::AlignVCenter | Qt::AlignLeft);
    for (int c = 0; c < headers.size(); ++c)
        table->horizontalHeader()->setSectionResizeMode(c, QHeaderView::Interactive);
}

QFrame *makeTableRow(const QStringList &columns, const QList<int> &widths,
                     bool header, bool alternate)
{
    auto *row = new QFrame;
    row->setProperty("role", QString::fromLatin1(header ? "tableHeader"
                                                        : (alternate ? "tableRowAlt" : "tableRow")));
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(12, 6, 12, 6);
    layout->setSpacing(14);

    for (int i = 0; i < columns.size(); ++i) {
        const char *role = header
            ? "fieldLabel"
            : (i == 1 ? "code" : (i == columns.size() - 1 ? "value" : "pageSubtitle"));
        auto *lbl = makeLabel(columns.at(i), role);
        if (!header && i == columns.size() - 1)
            lbl->setTextInteractionFlags(Qt::TextSelectableByMouse);
        if (i < widths.size() && widths.at(i) > 0) {
            lbl->setWordWrap(false);
            lbl->setFixedWidth(widths.at(i));
        }
        layout->addWidget(lbl, (i < widths.size() && widths.at(i) > 0) ? 0 : 1);
    }
    return row;
}

namespace {

const char *tonePropertyName(ToastTone tone)
{
    switch (tone) {
    case ToastTone::Success: return "success";
    case ToastTone::Warning: return "warning";
    case ToastTone::Error:   return "error";
    case ToastTone::Info:
    default:                 return "info";
    }
}

QString toneIconKey(ToastTone tone)
{
    switch (tone) {
    case ToastTone::Success: return QStringLiteral("check-circle");
    case ToastTone::Warning: return QStringLiteral("alert-triangle");
    case ToastTone::Error:   return QStringLiteral("x-circle");
    case ToastTone::Info:
    default:                 return QStringLiteral("info-circle");
    }
}

} // namespace

QFrame *showToast(QWidget *anchor, ToastTone tone, const QString &message, int durationMs)
{
    QWidget *host = anchor ? anchor->window() : nullptr;
    if (!host)
        return nullptr;

    const Theme &theme = Theme::workbench();
    auto *toast = new QFrame(host);
    toast->setObjectName(QStringLiteral("twToast"));
    toast->setProperty("role", QStringLiteral("toast"));
    toast->setProperty("tone", QString::fromLatin1(tonePropertyName(tone)));
    toast->setAttribute(Qt::WA_StyledBackground, true);
    toast->setAttribute(Qt::WA_DeleteOnClose, true);

    auto *lay = new QHBoxLayout(toast);
    lay->setContentsMargins(12, 8, 8, 8);
    lay->setSpacing(8);

    auto *iconLbl = new QLabel(toast);
    iconLbl->setFixedSize(18, 18);
    iconLbl->setPixmap(IconFactory::pixmap(toneIconKey(tone), 18, theme.primary, 2.0, theme.accent));
    lay->addWidget(iconLbl, 0, Qt::AlignVCenter);

    auto *textLbl = makeLabel(message, "toastText", toast);
    textLbl->setMaximumWidth(400);
    lay->addWidget(textLbl, 1, Qt::AlignVCenter);

    auto *closeBtn = new QToolButton(toast);
    closeBtn->setProperty("role", QStringLiteral("toastClose"));
    closeBtn->setText(QStringLiteral("×"));
    closeBtn->setFocusPolicy(Qt::NoFocus);
    closeBtn->setCursor(Qt::PointingHandCursor);
    QObject::connect(closeBtn, &QToolButton::clicked, toast, &QWidget::close);
    lay->addWidget(closeBtn, 0, Qt::AlignTop);

    toast->adjustSize();
    const int margin = 14;
    const int yOffset = host->height() > 140 ? 78 : 12;
    const int x = qMax(margin, host->width() - toast->width() - margin);
    toast->move(x, yOffset);
    toast->show();
    toast->raise();

    if (durationMs > 0) {
        QPointer<QFrame> guard(toast);
        QTimer::singleShot(durationMs, host, [guard]() {
            if (guard)
                guard->close();
        });
    }
    return toast;
}

QFrame *makeInfoBar(ToastTone tone, const QString &text, QWidget *parent)
{
    const Theme &theme = Theme::workbench();
    auto *bar = new QFrame(parent);
    bar->setProperty("role", QStringLiteral("infoBar"));
    bar->setProperty("tone", QString::fromLatin1(tonePropertyName(tone)));
    bar->setAttribute(Qt::WA_StyledBackground, true);

    auto *lay = new QHBoxLayout(bar);
    lay->setContentsMargins(10, 6, 10, 6);
    lay->setSpacing(8);

    auto *iconLbl = new QLabel(bar);
    iconLbl->setFixedSize(16, 16);
    iconLbl->setPixmap(IconFactory::pixmap(toneIconKey(tone), 16, theme.primary, 2.0, theme.accent));
    lay->addWidget(iconLbl, 0, Qt::AlignTop);

    auto *textLbl = makeLabel(text, "infoBarText", bar);
    lay->addWidget(textLbl, 1, Qt::AlignVCenter);
    return bar;
}

QFrame *makeEmptyState(const QString &iconKey, const QString &title, const QString &description,
                       const QString &actionText, std::function<void()> onAction,
                       QWidget *parent)
{
    const Theme &theme = Theme::workbench();
    auto *card = new QFrame(parent);
    card->setProperty("role", QStringLiteral("emptyState"));
    card->setAttribute(Qt::WA_StyledBackground, true);

    auto *lay = new QVBoxLayout(card);
    lay->setContentsMargins(24, 28, 24, 28);
    lay->setSpacing(8);
    lay->setAlignment(Qt::AlignCenter);

    if (!iconKey.isEmpty()) {
        auto *iconLbl = new QLabel(card);
        iconLbl->setAlignment(Qt::AlignCenter);
        iconLbl->setPixmap(IconFactory::pixmap(iconKey, 40, theme.primary, 2.0, theme.accent));
        lay->addWidget(iconLbl, 0, Qt::AlignHCenter);
    }

    auto *titleLbl = makeLabel(title, "emptyStateTitle", card);
    titleLbl->setAlignment(Qt::AlignCenter);
    lay->addWidget(titleLbl);

    if (!description.isEmpty()) {
        auto *descLbl = makeLabel(description, "emptyStateDesc", card);
        descLbl->setAlignment(Qt::AlignCenter);
        descLbl->setMaximumWidth(420);
        lay->addWidget(descLbl, 0, Qt::AlignHCenter);
    }

    if (!actionText.isEmpty()) {
        auto *btn = new QPushButton(actionText, card);
        setRole(btn, "primary");
        if (onAction)
            QObject::connect(btn, &QPushButton::clicked, card, [cb = std::move(onAction)]() { cb(); });
        lay->addSpacing(4);
        lay->addWidget(btn, 0, Qt::AlignHCenter);
    }
    return card;
}

} // namespace ui
} // namespace tw
