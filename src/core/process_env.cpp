#include "core/process_env.h"

#include <QCoreApplication>
#include <QDir>

namespace tw {
namespace {

void restoreOrRemove(QProcessEnvironment &env, const QString &key, const QString &origKey)
{
    if (!env.contains(origKey))
        return;
    const QString orig = env.value(origKey);
    if (orig.isEmpty())
        env.remove(key);
    else
        env.insert(key, orig);
    env.remove(origKey);
}

QString stripDirFromPathList(const QString &pathList, const QString &dirToRemove)
{
    if (pathList.isEmpty() || dirToRemove.isEmpty())
        return pathList;
    const QString cleanTarget = QDir::cleanPath(dirToRemove);
    QStringList kept;
    const QStringList parts = pathList.split(QLatin1Char(':'), Qt::SkipEmptyParts);
    for (const QString &part : parts) {
        if (QDir::cleanPath(part) != cleanTarget)
            kept.append(part);
    }
    return kept.join(QLatin1Char(':'));
}

} // namespace

QProcessEnvironment cleanHostProcessEnvironment()
{
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    const QString bundledAppDir = env.value(QStringLiteral("TENGWANGGE_BUNDLED_APP_DIR")).trimmed();

    if (!bundledAppDir.isEmpty()) {
        restoreOrRemove(env, QStringLiteral("LD_LIBRARY_PATH"),
                        QStringLiteral("TENGWANGGE_ORIG_LD_LIBRARY_PATH"));
        restoreOrRemove(env, QStringLiteral("QT_PLUGIN_PATH"),
                        QStringLiteral("TENGWANGGE_ORIG_QT_PLUGIN_PATH"));
        restoreOrRemove(env, QStringLiteral("QT_QPA_PLATFORM_PLUGIN_PATH"),
                        QStringLiteral("TENGWANGGE_ORIG_QT_QPA_PLATFORM_PLUGIN_PATH"));
        env.remove(QStringLiteral("TENGWANGGE_BUNDLED_APP_DIR"));
    }

    // 兜底：若仍残留 <exe>/../lib（例如直接手设 LD_LIBRARY_PATH 启动便携包二进制），亦自动剔除
    if (QCoreApplication::instance()) {
        const QString bundledLib = QDir::cleanPath(
            QCoreApplication::applicationDirPath() + QStringLiteral("/../lib"));
        if (env.contains(QStringLiteral("LD_LIBRARY_PATH"))) {
            const QString cleaned = stripDirFromPathList(
                env.value(QStringLiteral("LD_LIBRARY_PATH")), bundledLib);
            if (cleaned.isEmpty())
                env.remove(QStringLiteral("LD_LIBRARY_PATH"));
            else
                env.insert(QStringLiteral("LD_LIBRARY_PATH"), cleaned);
        }
    }
    return env;
}

} // namespace tw
