#pragma once

#include "tools/compare/compare_engine.h"

#include <QString>
#include <QVector>

#include <functional>

namespace tw {
namespace cmp {

struct RemoteTarget
{
    QString host;
    int port = 22;
    QString user;
    QString password; // 仅内存使用，绝不落盘或打印日志
    QString keyPath;
    QString remotePath;

    bool isValid(QString *error = nullptr) const;
    QString displayLabel() const;
};

struct RemoteFsEntry
{
    QString name;
    QString path;
    bool isDir = false;
    bool isSymlink = false;
    qint64 size = 0;
    QString mtime;
};

// 测试 SSH 连通性（若提供 remotePath 则同时校验路径存在性）。
bool testRemoteConnection(const RemoteTarget &target, QString *messageOut,
                          int timeoutMs = 15000);

// 浏览远程服务器目录内容（用于 Web 与 Qt 远程文件/目录选择器）。
bool listRemoteDirectory(const RemoteTarget &target,
                         QString *resolvedPathOut,
                         QString *parentPathOut,
                         QVector<RemoteFsEntry> *entriesOut,
                         QString *errorOut,
                         int timeoutMs = 15000);

// 读取远程文本文件（自动探测 UTF-8 / GB18030 / UTF-16 编码，上限 4 MiB）。
bool readRemoteTextFile(const RemoteTarget &target,
                        QString *contentOut,
                        TextEncoding *detectedEncodingOut = nullptr,
                        QString *errorOut = nullptr,
                        int timeoutMs = 20000);

// 支持「本地 ↔ 远程」与「远程 ↔ 远程」文件夹递归比对，复用统一的 FolderCompareResult 模型。
FolderCompareResult compareFoldersMixed(
    bool leftIsRemote,
    const QString &leftLocalDir,
    const RemoteTarget &leftRemote,
    bool rightIsRemote,
    const QString &rightLocalDir,
    const RemoteTarget &rightRemote,
    const FolderCompareOptions &options = {},
    const std::function<bool()> &isCanceled = {},
    QString *errorOut = nullptr);

} // namespace cmp
} // namespace tw
