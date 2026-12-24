#include "tools/compare/remote_target_dialog.h"

#include <QApplication>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace tw {
namespace {

QString &lastHost() { static QString s; return s; }
int &lastPort() { static int p = 22; return p; }
QString &lastUser() { static QString s; return s; }
QString &lastKey() { static QString s; return s; }

} // namespace

RemoteTargetDialog::RemoteTargetDialog(Mode mode, const cmp::RemoteTarget &initial, QWidget *parent)
    : QDialog(parent)
    , m_mode(mode)
{
    setWindowTitle(mode == Mode::Directory
                       ? QStringLiteral("选择远程服务器目录 (SSH)")
                       : QStringLiteral("选择远程服务器文件 (SSH)"));
    resize(680, 520);

    auto *root = new QVBoxLayout(this);
    root->setSpacing(10);

    auto *form = new QFormLayout;
    auto *hostRow = new QHBoxLayout;
    m_hostEdit = new QLineEdit(initial.host.isEmpty() ? lastHost() : initial.host);
    m_hostEdit->setPlaceholderText(QStringLiteral("远程服务器 IP 或域名，如 192.168.1.10"));
    m_portSpin = new QSpinBox;
    m_portSpin->setRange(1, 65535);
    m_portSpin->setValue(initial.port > 0 ? initial.port : lastPort());
    m_portSpin->setFixedWidth(84);
    hostRow->addWidget(m_hostEdit, 1);
    hostRow->addWidget(new QLabel(QStringLiteral("端口:")));
    hostRow->addWidget(m_portSpin);
    form->addRow(QStringLiteral("远程主机:"), hostRow);

    auto *credRow = new QHBoxLayout;
    m_userEdit = new QLineEdit(initial.user.isEmpty() ? lastUser() : initial.user);
    m_userEdit->setPlaceholderText(QStringLiteral("用户名（如 nusp / root）"));
    m_passEdit = new QLineEdit(initial.password);
    m_passEdit->setEchoMode(QLineEdit::Password);
    m_passEdit->setPlaceholderText(QStringLiteral("密码（仅内存使用，免密登录可留空）"));
    credRow->addWidget(m_userEdit, 1);
    credRow->addWidget(new QLabel(QStringLiteral("密码:")));
    credRow->addWidget(m_passEdit, 1);
    form->addRow(QStringLiteral("登录凭据:"), credRow);

    auto *keyRow = new QHBoxLayout;
    m_keyEdit = new QLineEdit(initial.keyPath.isEmpty() ? lastKey() : initial.keyPath);
    m_keyEdit->setPlaceholderText(QStringLiteral("私钥路径（可选，如 ~/.ssh/id_rsa）"));
    auto *testBtn = new QPushButton(QStringLiteral("测试连接"));
    auto *browseBtn = new QPushButton(QStringLiteral("浏览远程目录"));
    keyRow->addWidget(m_keyEdit, 1);
    keyRow->addWidget(testBtn);
    keyRow->addWidget(browseBtn);
    form->addRow(QStringLiteral("SSH 私钥:"), keyRow);

    auto *pathRow = new QHBoxLayout;
    m_upBtn = new QPushButton(QStringLiteral("↑ 上一级"));
    m_upBtn->setEnabled(false);
    m_pathEdit = new QLineEdit(initial.remotePath);
    m_pathEdit->setPlaceholderText(QStringLiteral("远程绝对路径（留空点击“浏览”打开远程主目录）"));
    pathRow->addWidget(m_upBtn);
    pathRow->addWidget(m_pathEdit, 1);
    form->addRow(QStringLiteral("远程路径:"), pathRow);

    root->addLayout(form);

    m_statusLabel = new QLabel(QStringLiteral("支持 SSH 密钥免密或临时密码（密码绝不落盘或写入命令行）"));
    m_statusLabel->setWordWrap(true);
    root->addWidget(m_statusLabel);

    m_tree = new QTreeWidget;
    m_tree->setHeaderLabels({QStringLiteral("名称"), QStringLiteral("类型"), QStringLiteral("大小"), QStringLiteral("修改时间")});
    m_tree->setRootIsDecorated(false);
    m_tree->setAlternatingRowColors(true);
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    root->addWidget(m_tree, 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(
        mode == Mode::Directory ? QStringLiteral("选择此远程目录") : QStringLiteral("加载此远程文件"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    root->addWidget(buttons);

    connect(testBtn, &QPushButton::clicked, this, &RemoteTargetDialog::testConnection);
    connect(browseBtn, &QPushButton::clicked, this, [this]() { browsePath(); });
    connect(m_upBtn, &QPushButton::clicked, this, [this]() {
        if (!m_parentPath.isEmpty()) browsePath(m_parentPath);
    });
    connect(m_pathEdit, &QLineEdit::returnPressed, this, [this]() { browsePath(); });
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, &RemoteTargetDialog::onItemDoubleClicked);
    connect(m_tree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *item, int) {
        if (!item) return;
        const bool isDir = item->data(0, Qt::UserRole + 1).toBool();
        if (m_mode == Mode::File && !isDir)
            m_pathEdit->setText(item->data(0, Qt::UserRole).toString());
    });
    connect(buttons, &QDialogButtonBox::accepted, this, &RemoteTargetDialog::acceptIfValid);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

cmp::RemoteTarget RemoteTargetDialog::currentInput() const
{
    cmp::RemoteTarget t;
    t.host = m_hostEdit->text().trimmed();
    t.port = m_portSpin->value();
    t.user = m_userEdit->text().trimmed();
    t.password = m_passEdit->text();
    t.keyPath = m_keyEdit->text().trimmed();
    t.remotePath = m_pathEdit->text().trimmed();
    return t;
}

cmp::RemoteTarget RemoteTargetDialog::target() const
{
    return currentInput();
}

void RemoteTargetDialog::testConnection()
{
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QString msg;
    const bool ok = cmp::testRemoteConnection(currentInput(), &msg);
    QApplication::restoreOverrideCursor();
    m_statusLabel->setText(ok ? (QStringLiteral("✓ ") + msg) : (QStringLiteral("✗ ") + msg));
}

void RemoteTargetDialog::browsePath(const QString &overridePath)
{
    cmp::RemoteTarget t = currentInput();
    if (!overridePath.isEmpty())
        t.remotePath = overridePath;

    QApplication::setOverrideCursor(Qt::WaitCursor);
    QString curPath;
    QString parPath;
    QVector<cmp::RemoteFsEntry> entries;
    QString err;
    const bool ok = cmp::listRemoteDirectory(t, &curPath, &parPath, &entries, &err);
    QApplication::restoreOverrideCursor();

    if (!ok) {
        m_statusLabel->setText(QStringLiteral("✗ ") + err);
        return;
    }

    lastHost() = t.host;
    lastPort() = t.port;
    lastUser() = t.user;
    lastKey() = t.keyPath;

    m_pathEdit->setText(curPath);
    m_parentPath = parPath;
    m_upBtn->setEnabled(!m_parentPath.isEmpty());
    m_tree->clear();

    for (const auto &e : entries) {
        auto *item = new QTreeWidgetItem(m_tree);
        item->setText(0, e.isDir ? (e.name + QLatin1Char('/')) : e.name);
        item->setText(1, e.isDir ? QStringLiteral("目录") : QStringLiteral("文件"));
        item->setText(2, e.isDir ? QStringLiteral("-") : QString::number(e.size));
        item->setText(3, e.mtime);
        item->setData(0, Qt::UserRole, e.path);
        item->setData(0, Qt::UserRole + 1, e.isDir);
    }
    m_statusLabel->setText(QStringLiteral("✓ 已加载远程目录：%1（共 %2 项）").arg(curPath).arg(entries.size()));
}

void RemoteTargetDialog::onItemDoubleClicked(QTreeWidgetItem *item, int)
{
    if (!item) return;
    const QString path = item->data(0, Qt::UserRole).toString();
    const bool isDir = item->data(0, Qt::UserRole + 1).toBool();
    if (isDir) {
        browsePath(path);
    } else if (m_mode == Mode::File) {
        m_pathEdit->setText(path);
        acceptIfValid();
    }
}

void RemoteTargetDialog::acceptIfValid()
{
    const cmp::RemoteTarget t = currentInput();
    QString err;
    if (!t.isValid(&err)) {
        m_statusLabel->setText(QStringLiteral("✗ ") + err);
        return;
    }
    if (t.remotePath.isEmpty()) {
        m_statusLabel->setText(QStringLiteral("✗ 请先选择或输入远程路径"));
        return;
    }
    lastHost() = t.host;
    lastPort() = t.port;
    lastUser() = t.user;
    lastKey() = t.keyPath;
    accept();
}

} // namespace tw
