#include "tools/deploy/deploy_engine_internal.h"

#include "core/process_env.h"

#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QTextCodec>

#include <algorithm>

namespace tw {
namespace dep {

using namespace internal;

int naturalCompare(const QString &a, const QString &b)
{
    int ia = 0;
    int ib = 0;
    while (ia < a.size() && ib < b.size()) {
        if (a.at(ia).isDigit() && b.at(ib).isDigit()) {
            int ja = ia;
            while (ja < a.size() && a.at(ja).isDigit())
                ++ja;
            int jb = ib;
            while (jb < b.size() && b.at(jb).isDigit())
                ++jb;
            const QString numA = a.mid(ia, ja - ia);
            const QString numB = b.mid(ib, jb - ib);
            // 先按去前导零后的数值长度比较，再按字典序比较，避免大数字溢出
            int za = 0;
            while (za < numA.size() - 1 && numA.at(za) == QLatin1Char('0'))
                ++za;
            int zb = 0;
            while (zb < numB.size() - 1 && numB.at(zb) == QLatin1Char('0'))
                ++zb;
            const QString sigA = numA.mid(za);
            const QString sigB = numB.mid(zb);
            if (sigA.size() != sigB.size())
                return sigA.size() < sigB.size() ? -1 : 1;
            const int cmp = QString::compare(sigA, sigB);
            if (cmp != 0)
                return cmp;
            if (numA.size() != numB.size())
                return numA.size() < numB.size() ? -1 : 1;
            ia = ja;
            ib = jb;
        } else {
            const QChar ca = a.at(ia).toLower();
            const QChar cb = b.at(ib).toLower();
            if (ca != cb)
                return ca < cb ? -1 : 1;
            ++ia;
            ++ib;
        }
    }
    if (ia == a.size() && ib == b.size())
        return QString::compare(a, b);
    return ia == a.size() ? -1 : 1;
}

QStringList naturalSortStrings(QStringList list)
{
    std::sort(list.begin(), list.end(), [](const QString &x, const QString &y) {
        return naturalCompare(x, y) < 0;
    });
    return list;
}

QMap<QString, QStringList> collectPlanVariableUsage(const DeployPlan &plan)
{
    QMap<QString, QStringList> usage;
    const QRegularExpression varRe(QStringLiteral(R"(\$\{([A-Za-z0-9_]+)\})"));
    const QVector<FlattenedStep> flat = flattenPlanSteps(plan);
    auto record = [&](const QString &text, const QString &loc) {
        auto it = varRe.globalMatch(text);
        while (it.hasNext()) {
            const QString key = it.next().captured(1);
            if (key == QLatin1String("EXTRACT_DIR"))
                continue;
            QStringList &refs = usage[key];
            if (!refs.contains(loc))
                refs.append(loc);
        }
    };
    for (const FlattenedStep &fs : flat) {
        const DeployStep &s = fs.step;
        const QString baseLoc = QStringLiteral("#%1 %2").arg(fs.hierarchyNo, QFileInfo(s.targetPath).fileName().isEmpty() ? s.name : QFileInfo(s.targetPath).fileName());
        record(s.sourcePath, baseLoc);
        record(s.targetPath, baseLoc);
        for (const ConfigModifyRule &r : s.configRules) {
            if (!r.enabled)
                continue;
            record(r.section, baseLoc);
            record(r.key, baseLoc);
            record(r.value, baseLoc);
        }
        for (const SqlScriptItem &si : s.sqlScripts) {
            if (si.enabled)
                record(si.path, baseLoc);
        }
        record(s.sqlVerifyQuery, baseLoc);
        record(s.sqlVerifyExpected, baseLoc);
        record(s.shellArgs, baseLoc);
    }
    for (const DbConnectionProfile &dp : plan.dbProfiles) {
        const QString dpLoc = QStringLiteral("数据源[%1]").arg(dp.name);
        record(dp.host, dpLoc);
        record(dp.database, dpLoc);
        record(dp.username, dpLoc);
    }
    return usage;
}

QString detectDbClientPath(DbEngineType engine, const QString &configuredPath)
{
    const QString cfg = configuredPath.trimmed();
    if (!cfg.isEmpty())
        return cfg;

    auto firstExisting = [](const QStringList &candidates) -> QString {
        for (const QString &c : candidates) {
            if (!c.isEmpty() && QFileInfo::exists(c) && QFileInfo(c).isExecutable())
                return c;
        }
        return {};
    };

    if (engine == DbEngineType::DamengDisql) {
        const QString dmHome = qEnvironmentVariable("DM_HOME");
        QStringList cands;
        if (!dmHome.isEmpty())
            cands << QDir(dmHome).filePath(QStringLiteral("bin/disql"));
        cands << QStringLiteral("/opt/dmdbms/bin/disql")
              << QStringLiteral("/home/dmdba/dmdbms/bin/disql")
              << QStringLiteral("/usr/local/dmdbms/bin/disql")
              << QStandardPaths::findExecutable(QStringLiteral("disql"));
        const QString found = firstExisting(cands);
        return found.isEmpty() ? QStringLiteral("disql") : found;
    }
    if (engine == DbEngineType::KingbaseKsql) {
        const QString kbHome = qEnvironmentVariable("KINGBASE_HOME");
        QStringList cands;
        if (!kbHome.isEmpty())
            cands << QDir(kbHome).filePath(QStringLiteral("bin/ksql"));
        cands << QStringLiteral("/opt/Kingbase/ES/V8/Server/bin/ksql")
              << QStringLiteral("/home/kingbase/Kingbase/ES/V8/Server/bin/ksql")
              << QStandardPaths::findExecutable(QStringLiteral("ksql"));
        const QString found = firstExisting(cands);
        return found.isEmpty() ? QStringLiteral("ksql") : found;
    }
    if (engine == DbEngineType::ShellDisql) {
        const QString bash = QStandardPaths::findExecutable(QStringLiteral("bash"));
        return bash.isEmpty() ? QStringLiteral("/bin/sh") : bash;
    }
    if (engine == DbEngineType::Sqlite3) {
        const QString sq = QStandardPaths::findExecutable(QStringLiteral("sqlite3"));
        return sq.isEmpty() ? QStringLiteral("sqlite3") : sq;
    }
    return {};
}

QStringList scanSqlDirectory(const QString &dirPath, bool includeShell, bool recursive)
{
    QStringList found;
    const QFileInfo fi(dirPath);
    if (!fi.exists() || !fi.isDir())
        return found;

    const QDirIterator::IteratorFlags flags = recursive
        ? QDirIterator::Subdirectories
        : QDirIterator::NoIteratorFlags;
    QDirIterator it(dirPath, QDir::Files | QDir::Readable, flags);
    while (it.hasNext()) {
        it.next();
        const QString p = it.filePath();
        const QString low = p.toLower();
        if (low.endsWith(QStringLiteral(".sql"))
            || (includeShell && low.endsWith(QStringLiteral(".sh")))) {
            found.append(normalizeCleanPath(p));
        }
    }
    return naturalSortStrings(found);
}

QStringList scanSqlRiskWarnings(const QString &filePath)
{
    QStringList warns;
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly))
        return warns;
    const QByteArray raw = f.read(1024 * 1024); // 最多扫描前 1MB
    const QString text = QString::fromUtf8(raw);
    const QString upper = text.toUpper();

    if (upper.contains(QRegularExpression(QStringLiteral(R"(\bDROP\s+DATABASE\b)"))))
        warns.append(QStringLiteral("含 DROP DATABASE 高危删库语句"));
    if (upper.contains(QRegularExpression(QStringLiteral(R"(\bDROP\s+SCHEMA\b)"))))
        warns.append(QStringLiteral("含 DROP SCHEMA 高危删模式语句"));
    if (upper.contains(QRegularExpression(QStringLiteral(R"(\bDROP\s+TABLE\b)"))))
        warns.append(QStringLiteral("含 DROP TABLE 删表语句"));
    if (upper.contains(QRegularExpression(QStringLiteral(R"(\bTRUNCATE\s+TABLE\b)"))))
        warns.append(QStringLiteral("含 TRUNCATE TABLE 清表语句"));

    // 检查无 WHERE 条件的 DELETE / UPDATE 语句
    const QStringList stmts = upper.split(QLatin1Char(';'), Qt::SkipEmptyParts);
    for (const QString &st : stmts) {
        const QString t = st.trimmed();
        if (t.contains(QRegularExpression(QStringLiteral(R"(\bDELETE\s+FROM\b)")))
            && !t.contains(QRegularExpression(QStringLiteral(R"(\bWHERE\b)")))) {
            if (!warns.contains(QStringLiteral("含无 WHERE 条件的 DELETE 全表删除语句")))
                warns.append(QStringLiteral("含无 WHERE 条件的 DELETE 全表删除语句"));
        }
        if (t.contains(QRegularExpression(QStringLiteral(R"(\bUPDATE\s+\S+\s+SET\b)")))
            && !t.contains(QRegularExpression(QStringLiteral(R"(\bWHERE\b)")))) {
            if (!warns.contains(QStringLiteral("含无 WHERE 条件的 UPDATE 全表更新语句")))
                warns.append(QStringLiteral("含无 WHERE 条件的 UPDATE 全表更新语句"));
        }
    }
    return warns;
}

bool hasDamengDisqlError(const QString &output)
{
    static const QRegularExpression dmErrCode(QStringLiteral(R"(\[-\d{3,6}\]\s*:)"));
    if (dmErrCode.match(output).hasMatch())
        return true;
    if (output.contains(QStringLiteral("附近出现错误"))
        || output.contains(QStringLiteral("登录失败"))
        || output.contains(QStringLiteral("服务器连接失败"))
        || output.contains(QStringLiteral("网络通信异常"))
        || output.contains(QStringLiteral("Invalid username or password"), Qt::CaseInsensitive)) {
        return true;
    }
    return false;
}

namespace {

bool runProcessWithEnvAndStdin(const QString &program,
                               const QStringList &args,
                               const QProcessEnvironment &env,
                               const QByteArray &stdinBytes,
                               const std::function<bool()> &isCanceled,
                               QByteArray *stdOut,
                               QByteArray *stdErr,
                               int *exitCodeOut,
                               bool *wasCanceled,
                               QString *error)
{
    QProcess proc;
    proc.setProcessEnvironment(env);
    proc.start(program, args);
    if (!proc.waitForStarted(5000)) {
        if (error)
            *error = QStringLiteral("无法启动命令 %1：%2").arg(program, proc.errorString());
        return false;
    }
    if (!stdinBytes.isEmpty()) {
        proc.write(stdinBytes);
        proc.waitForBytesWritten(3000);
    }
    proc.closeWriteChannel();

    QByteArray outBuf;
    QByteArray errBuf;
    auto drain = [&]() {
        const QByteArray co = proc.readAllStandardOutput();
        if (!co.isEmpty())
            outBuf.append(co);
        const QByteArray ce = proc.readAllStandardError();
        if (!ce.isEmpty())
            errBuf.append(ce);
    };

    while (proc.state() != QProcess::NotRunning) {
        proc.waitForReadyRead(80);
        drain();
        if (isCanceled && isCanceled()) {
            proc.terminate();
            if (!proc.waitForFinished(1000))
                proc.kill();
            proc.waitForFinished(500);
            drain();
            if (wasCanceled)
                *wasCanceled = true;
            if (error)
                *error = QStringLiteral("已取消执行命令 %1").arg(program);
            return false;
        }
        if (proc.state() != QProcess::NotRunning && proc.waitForFinished(40))
            break;
    }
    drain();

    if (stdOut)
        *stdOut = outBuf;
    if (stdErr)
        *stdErr = errBuf;
    if (exitCodeOut)
        *exitCodeOut = proc.exitCode();

    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        if (error) {
            const QString combined = QString::fromLocal8Bit(errBuf.isEmpty() ? outBuf : errBuf).trimmed();
            *error = QStringLiteral("命令 %1 执行失败（退出码 %2）%3")
                         .arg(program)
                         .arg(proc.exitCode())
                         .arg(combined.isEmpty() ? QString() : QStringLiteral("：%1").arg(combined.left(400)));
        }
        return false;
    }
    return true;
}

QProcessEnvironment buildDbProcessEnv(const DbConnectionProfile &profile,
                                      const QString &clientPath,
                                      const QVector<PlanVariable> &planVars)
{
    QProcessEnvironment env = tw::cleanHostProcessEnvironment();
    const QString host = expandPlanVariables(profile.host, QString(), planVars);
    const QString db = expandPlanVariables(profile.database, QString(), planVars);
    const QString user = expandPlanVariables(profile.username, QString(), planVars);

    env.insert(QStringLiteral("DB_HOST"), host);
    env.insert(QStringLiteral("DB_PORT"), QString::number(profile.port));
    env.insert(QStringLiteral("DB_NAME"), db);
    env.insert(QStringLiteral("DB_USER"), user);
    env.insert(QStringLiteral("DB_PWD"), profile.password);
    env.insert(QStringLiteral("DB_PASSWORD"), profile.password);
    env.insert(QStringLiteral("DB_CHARSET"), profile.charset);

    // 自动补充达梦 DM_HOME / LD_LIBRARY_PATH / DISQL_BIN，保障 disql 与调用 disql 的 shell 脚本零障碍运行
    const QString disqlBin = detectDbClientPath(DbEngineType::DamengDisql,
                                                profile.engine == DbEngineType::DamengDisql ? clientPath : QString());
    if (QFileInfo::exists(disqlBin)) {
        env.insert(QStringLiteral("DISQL_BIN"), disqlBin);
        const QDir binDir = QFileInfo(disqlBin).dir();
        QDir dmHomeDir = binDir;
        if (binDir.dirName() == QLatin1String("bin"))
            dmHomeDir.cdUp();
        if (!env.contains(QStringLiteral("DM_HOME")))
            env.insert(QStringLiteral("DM_HOME"), dmHomeDir.absolutePath());
        const QString oldPath = env.value(QStringLiteral("PATH"));
        if (!oldPath.contains(binDir.absolutePath()))
            env.insert(QStringLiteral("PATH"), binDir.absolutePath() + QLatin1Char(':') + oldPath);
        const QString oldLd = env.value(QStringLiteral("LD_LIBRARY_PATH"));
        if (!oldLd.contains(binDir.absolutePath()))
            env.insert(QStringLiteral("LD_LIBRARY_PATH"),
                       oldLd.isEmpty() ? binDir.absolutePath() : (binDir.absolutePath() + QLatin1Char(':') + oldLd));
    }

    if (profile.engine == DbEngineType::KingbaseKsql && !profile.password.isEmpty())
        env.insert(QStringLiteral("PGPASSWORD"), profile.password);

    // 注入全部方案级环境变量，供 Shell 脚本直接使用 $NODE_HOST / $APP_PORT 等
    for (const PlanVariable &pv : planVars) {
        if (!pv.key.trimmed().isEmpty())
            env.insert(pv.key.trimmed(), pv.value);
    }
    return env;
}

QString formatDamengConnLine(const DbConnectionProfile &profile, const QVector<PlanVariable> &planVars)
{
    const QString user = expandPlanVariables(profile.username, QString(), planVars);
    const QString host = expandPlanVariables(profile.host, QString(), planVars);
    QString pwd = profile.password;
    pwd.replace(QLatin1Char('"'), QStringLiteral("\\\""));
    return QStringLiteral("CONN %1/\"%2\"@%3:%4").arg(user, pwd, host).arg(profile.port);
}

bool readScriptTextAutoEncoding(const QString &filePath, const QString &preferredEnc, QString *outText, QString *outError)
{
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) {
        if (outError)
            *outError = QStringLiteral("无法读取脚本文件：%1").arg(filePath);
        return false;
    }
    QByteArray raw = f.readAll();
    f.close();
    if (raw.startsWith("\xEF\xBB\xBF"))
        raw.remove(0, 3);

    QString enc = preferredEnc.trimmed().toUpper();
    if (enc == QLatin1String("GBK") || enc == QLatin1String("GB18030")) {
        if (QTextCodec *codec = QTextCodec::codecForName("GB18030")) {
            *outText = codec->toUnicode(raw);
            return true;
        }
    }
    // 自动探测：先尝试 UTF-8 严格解码，若含非法多字节序列则回退 GB18030
    QTextCodec::ConverterState st;
    QTextCodec *utf8 = QTextCodec::codecForName("UTF-8");
    const QString decoded = utf8 ? utf8->toUnicode(raw.constData(), raw.size(), &st) : QString::fromUtf8(raw);
    if (st.invalidChars > 0) {
        if (QTextCodec *gb = QTextCodec::codecForName("GB18030")) {
            *outText = gb->toUnicode(raw);
            return true;
        }
    }
    *outText = decoded;
    return true;
}

} // namespace

namespace internal {

bool executeSingleDbScript(const DbConnectionProfile &profile,
                           const QString &scriptPath,
                           const QString &scriptEncoding,
                           bool expandVars,
                           bool stopOnError,
                           const QString &shellArgs,
                           const QString &runAsUser,
                           const QString &runAsPwd,
                           const QString &lastExtractDir,
                           const QVector<PlanVariable> &planVars,
                           const std::function<bool()> &isCanceled,
                           QString *outText,
                           bool *wasCanceled,
                           QString *outError)
{
    if (!QFileInfo::exists(scriptPath)) {
        if (outError)
            *outError = QStringLiteral("脚本文件不存在：%1").arg(scriptPath);
        return false;
    }

    const QString client = detectDbClientPath(profile.engine, profile.clientPath);
    const QProcessEnvironment env = buildDbProcessEnv(profile, client, planVars);

    // 若脚本为 .sh 或数据源类型为 ShellDisql，则按 Shell 脚本模式执行（支持内部调用 disql 及全部环境变量）
    const bool isShellMode = (profile.engine == DbEngineType::ShellDisql)
        || scriptPath.toLower().endsWith(QStringLiteral(".sh"));

    if (isShellMode) {
        const QString expandedArgs = expandPlanVariables(shellArgs.trimmed(), lastExtractDir, planVars);
        if (!isCurrentSystemUser(runAsUser)) {
            QString envPrefix;
            envPrefix += QStringLiteral("export DB_HOST=%1 DB_PORT=%2 DB_NAME=%3 DB_USER=%4 DB_PWD=%5; ")
                             .arg(shellQuote(env.value(QStringLiteral("DB_HOST"))),
                                  shellQuote(env.value(QStringLiteral("DB_PORT"))),
                                  shellQuote(env.value(QStringLiteral("DB_NAME"))),
                                  shellQuote(env.value(QStringLiteral("DB_USER"))),
                                  shellQuote(profile.password));
            if (env.contains(QStringLiteral("DM_HOME")))
                envPrefix += QStringLiteral("export DM_HOME=%1 PATH=%2:$PATH LD_LIBRARY_PATH=%2:${LD_LIBRARY_PATH:-}; ")
                                 .arg(shellQuote(env.value(QStringLiteral("DM_HOME"))),
                                      shellQuote(QDir(env.value(QStringLiteral("DM_HOME"))).filePath(QStringLiteral("bin"))));
            for (const PlanVariable &pv : planVars) {
                const QString k = pv.key.trimmed();
                if (isSafeShellIdentifier(k))
                    envPrefix += QStringLiteral("export %1=%2; ").arg(k, shellQuote(pv.value));
            }
            const QString cmd = QStringLiteral("%1bash %2 %3").arg(envPrefix, shellQuote(scriptPath), expandedArgs);
            QByteArray so, se;
            const bool ok = runShellAsUser(runAsUser, runAsPwd, cmd, isCanceled, &so, &se, wasCanceled, outError);
            const QString combined = QString::fromLocal8Bit(so + se).trimmed();
            if (outText)
                *outText = combined;
            if (ok && hasDamengDisqlError(combined)) {
                if (outError)
                    *outError = QStringLiteral("Shell 脚本内达梦 disql 报错：%1").arg(combined.left(400));
                return false;
            }
            return ok;
        }

        QStringList args;
        args << scriptPath;
        if (!expandedArgs.isEmpty())
            args << QProcess::splitCommand(expandedArgs);
        QByteArray so, se;
        int code = 0;
        const bool ok = runProcessWithEnvAndStdin(client, args, env, QByteArray(), isCanceled, &so, &se, &code, wasCanceled, outError);
        const QString combined = QString::fromLocal8Bit(so + se).trimmed();
        if (outText)
            *outText = combined;
        if (ok && hasDamengDisqlError(combined)) {
            if (outError)
                *outError = QStringLiteral("Shell 脚本内达梦 disql 报错：%1").arg(combined.left(400));
            return false;
        }
        return ok;
    }

    // 准备实际执行的 SQL 文本（处理编码自动识别 + 可选 ${VAR} 变量替换）
    QString sqlText;
    if (!readScriptTextAutoEncoding(scriptPath, scriptEncoding, &sqlText, outError))
        return false;
    if (expandVars)
        sqlText = expandPlanVariables(sqlText, lastExtractDir, planVars);

    QTemporaryFile tmpSql(QDir::tempPath() + QStringLiteral("/tw_sql_XXXXXX.sql"));
    QString effectiveScriptPath = scriptPath;
    if (expandVars || !scriptEncoding.trimmed().isEmpty()) {
        if (!tmpSql.open()) {
            if (outError)
                *outError = QStringLiteral("无法创建临时 SQL 文件");
            return false;
        }
        tmpSql.write(sqlText.toUtf8());
        tmpSql.flush();
        effectiveScriptPath = tmpSql.fileName();
    }

    QByteArray so, se;
    int code = 0;
    if (profile.engine == DbEngineType::DamengDisql) {
        QString stdinStr;
        stdinStr += QStringLiteral("SET ECHO OFF;\nSET FEEDBACK OFF;\n");
        if (stopOnError)
            stdinStr += QStringLiteral("WHENEVER SQLERROR EXIT SQL.SQLCODE;\n");
        stdinStr += formatDamengConnLine(profile, planVars) + QLatin1Char('\n');
        stdinStr += QStringLiteral("SET ECHO ON;\nSET FEEDBACK ON;\n");
        stdinStr += QStringLiteral("START %1\nEXIT;\n").arg(effectiveScriptPath);

        const bool ok = runProcessWithEnvAndStdin(client, {QStringLiteral("/nolog")}, env, stdinStr.toUtf8(),
                                                  isCanceled, &so, &se, &code, wasCanceled, outError);
        const QString combined = QString::fromLocal8Bit(so + se).trimmed();
        if (outText)
            *outText = combined;
        if (!ok)
            return false;
        if (hasDamengDisqlError(combined)) {
            if (outError)
                *outError = QStringLiteral("达梦 disql 返回错误：%1").arg(combined.left(400));
            return false;
        }
        return true;
    }

    if (profile.engine == DbEngineType::KingbaseKsql) {
        const QString host = expandPlanVariables(profile.host, lastExtractDir, planVars);
        const QString db = expandPlanVariables(profile.database, lastExtractDir, planVars);
        const QString user = expandPlanVariables(profile.username, lastExtractDir, planVars);
        QStringList args;
        args << QStringLiteral("-h") << host
             << QStringLiteral("-p") << QString::number(profile.port)
             << QStringLiteral("-U") << user
             << QStringLiteral("-d") << db;
        if (stopOnError)
            args << QStringLiteral("-v") << QStringLiteral("ON_ERROR_STOP=1");
        args << QStringLiteral("-f") << effectiveScriptPath;
        const bool ok = runProcessWithEnvAndStdin(client, args, env, QByteArray(),
                                                  isCanceled, &so, &se, &code, wasCanceled, outError);
        if (outText)
            *outText = QString::fromLocal8Bit(so + se).trimmed();
        return ok;
    }

    if (profile.engine == DbEngineType::Sqlite3) {
        const QString dbPath = resolveStepPath(profile.database, lastExtractDir, planVars);
        if (dbPath.isEmpty()) {
            if (outError)
                *outError = QStringLiteral("SQLite3 数据库文件路径不能为空");
            return false;
        }
        const QFileInfo dbFi(dbPath);
        if (!dbFi.dir().exists())
            dbFi.dir().mkpath(QStringLiteral("."));
        QStringList args;
        if (stopOnError)
            args << QStringLiteral("-bail");
        args << dbPath;
        const bool ok = runProcessWithEnvAndStdin(client, args, env, sqlText.toUtf8(),
                                                  isCanceled, &so, &se, &code, wasCanceled, outError);
        if (outText)
            *outText = QString::fromLocal8Bit(so + se).trimmed();
        return ok;
    }

    // CustomCli
    QString tmpl = profile.customCommandTemplate.trimmed();
    if (tmpl.isEmpty()) {
        if (outError)
            *outError = QStringLiteral("自定义 CLI 命令模板不能为空");
        return false;
    }
    tmpl.replace(QStringLiteral("{host}"), shellQuote(expandPlanVariables(profile.host, lastExtractDir, planVars)));
    tmpl.replace(QStringLiteral("{port}"), QString::number(profile.port));
    tmpl.replace(QStringLiteral("{database}"), shellQuote(expandPlanVariables(profile.database, lastExtractDir, planVars)));
    tmpl.replace(QStringLiteral("{user}"), shellQuote(expandPlanVariables(profile.username, lastExtractDir, planVars)));
    // 密码统一通过环境变量 $DB_PASSWORD 传入，绝不拼入 /bin/sh -c 命令行参数（避免 ps -ef 暴露明文）
    tmpl.replace(QStringLiteral("'{password}'"), QStringLiteral("\"$DB_PASSWORD\""));
    tmpl.replace(QStringLiteral("\"{password}\""), QStringLiteral("\"$DB_PASSWORD\""));
    tmpl.replace(QStringLiteral("{password}"), QStringLiteral("\"$DB_PASSWORD\""));
    tmpl.replace(QStringLiteral("{script}"), shellQuote(effectiveScriptPath));
    const bool ok = runProcessWithEnvAndStdin(QStringLiteral("/bin/sh"), {QStringLiteral("-c"), tmpl}, env,
                                              QByteArray(), isCanceled, &so, &se, &code, wasCanceled, outError);
    if (outError && !outError->isEmpty())
        *outError = redactSecret(*outError, profile.password);
    if (outText)
        *outText = redactSecret(QString::fromLocal8Bit(so + se).trimmed(), profile.password);
    return ok;
}


} // namespace internal

bool testDbConnection(const DbConnectionProfile &profile,
                      const QVector<PlanVariable> &planVars,
                      QString *messageOut)
{
    const QString client = detectDbClientPath(profile.engine, profile.clientPath);
    const QProcessEnvironment env = buildDbProcessEnv(profile, client, planVars);
    QByteArray so, se;
    int code = 0;
    bool canceled = false;
    QString err;

    if (profile.engine == DbEngineType::ShellDisql) {
        const QString disql = detectDbClientPath(DbEngineType::DamengDisql, profile.clientPath);
        if (messageOut) {
            *messageOut = QStringLiteral("Shell 解释器：%1；探测到达梦 disql：%2")
                              .arg(client, QFileInfo::exists(disql) ? disql : QStringLiteral("未检测到（将依赖脚本内 PATH/DM_HOME）"));
        }
        return QFileInfo::exists(client) || !QStandardPaths::findExecutable(client).isEmpty();
    }
    if (profile.engine == DbEngineType::Sqlite3) {
        const QString dbPath = resolveStepPath(profile.database, QString(), planVars);
        const bool ok = runProcessWithEnvAndStdin(client, {dbPath, QStringLiteral("SELECT 1;")}, env,
                                                  QByteArray(), {}, &so, &se, &code, &canceled, &err);
        if (messageOut)
            *messageOut = ok ? QStringLiteral("SQLite3 连通正常（%1）").arg(dbPath) : err;
        return ok;
    }
    if (profile.engine == DbEngineType::DamengDisql) {
        const QString stdinStr = QStringLiteral("SET ECHO OFF;\nWHENEVER SQLERROR EXIT SQL.SQLCODE;\n%1\nSELECT 1 FROM DUAL;\nEXIT;\n")
                                     .arg(formatDamengConnLine(profile, planVars));
        const bool ok = runProcessWithEnvAndStdin(client, {QStringLiteral("/nolog")}, env, stdinStr.toUtf8(),
                                                  {}, &so, &se, &code, &canceled, &err);
        const QString combined = QString::fromLocal8Bit(so + se).trimmed();
        if (!ok || hasDamengDisqlError(combined)) {
            if (messageOut)
                *messageOut = err.isEmpty() ? combined.left(300) : err;
            return false;
        }
        if (messageOut)
            *messageOut = QStringLiteral("达梦 DM8 (disql) 连接测试成功：%1:%2").arg(profile.host).arg(profile.port);
        return true;
    }
    if (profile.engine == DbEngineType::KingbaseKsql) {
        const QString host = expandPlanVariables(profile.host, QString(), planVars);
        const QString db = expandPlanVariables(profile.database, QString(), planVars);
        const QString user = expandPlanVariables(profile.username, QString(), planVars);
        const bool ok = runProcessWithEnvAndStdin(
            client,
            {QStringLiteral("-h"), host, QStringLiteral("-p"), QString::number(profile.port),
             QStringLiteral("-U"), user, QStringLiteral("-d"), db, QStringLiteral("-c"), QStringLiteral("SELECT 1;")},
            env, QByteArray(), {}, &so, &se, &code, &canceled, &err);
        if (messageOut)
            *messageOut = ok ? QStringLiteral("人大金仓 (ksql) 连接测试成功：%1:%2/%3").arg(host).arg(profile.port).arg(db) : err;
        return ok;
    }
    if (messageOut)
        *messageOut = QStringLiteral("自定义 CLI 模板已保存，将在执行时按模板调用");
    return !profile.customCommandTemplate.trimmed().isEmpty();
}

bool executeSqlQueryForVerify(const DbConnectionProfile &profile,
                              const QString &query,
                              const QVector<PlanVariable> &planVars,
                              QString *outValue,
                              QString *outError)
{
    const QString expandedQuery = expandPlanVariables(query.trimmed(), QString(), planVars);
    if (expandedQuery.isEmpty()) {
        if (outError)
            *outError = QStringLiteral("校验 SQL 不能为空");
        return false;
    }
    const QString client = detectDbClientPath(profile.engine, profile.clientPath);
    const QProcessEnvironment env = buildDbProcessEnv(profile, client, planVars);
    QByteArray so, se;
    int code = 0;
    bool canceled = false;

    if (profile.engine == DbEngineType::Sqlite3) {
        const QString dbPath = resolveStepPath(profile.database, QString(), planVars);
        if (!runProcessWithEnvAndStdin(client, {dbPath, expandedQuery}, env, QByteArray(), {}, &so, &se, &code, &canceled, outError))
            return false;
        if (outValue)
            *outValue = QString::fromLocal8Bit(so).trimmed();
        return true;
    }
    if (profile.engine == DbEngineType::DamengDisql) {
        const QString stdinStr = QStringLiteral("SET ECHO OFF;\nSET HEADING OFF;\nSET FEEDBACK OFF;\nWHENEVER SQLERROR EXIT SQL.SQLCODE;\n%1\n%2%3\nEXIT;\n")
                                     .arg(formatDamengConnLine(profile, planVars),
                                          expandedQuery,
                                          expandedQuery.endsWith(QLatin1Char(';')) ? QString() : QStringLiteral(";"));
        if (!runProcessWithEnvAndStdin(client, {QStringLiteral("/nolog")}, env, stdinStr.toUtf8(), {}, &so, &se, &code, &canceled, outError))
            return false;
        const QString combined = QString::fromLocal8Bit(so + se).trimmed();
        if (hasDamengDisqlError(combined)) {
            if (outError)
                *outError = combined.left(300);
            return false;
        }
        // 提取最后一行非空结果
        const QStringList lines = QString::fromLocal8Bit(so).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        QString val;
        for (int i = lines.size() - 1; i >= 0; --i) {
            const QString t = lines.at(i).trimmed();
            if (!t.isEmpty() && !t.startsWith(QStringLiteral("SQL>")) && !t.contains(QStringLiteral("服务器"))) {
                val = t;
                break;
            }
        }
        if (outValue)
            *outValue = val.isEmpty() ? combined : val;
        return true;
    }
    if (profile.engine == DbEngineType::KingbaseKsql) {
        const QString host = expandPlanVariables(profile.host, QString(), planVars);
        const QString db = expandPlanVariables(profile.database, QString(), planVars);
        const QString user = expandPlanVariables(profile.username, QString(), planVars);
        if (!runProcessWithEnvAndStdin(
                client,
                {QStringLiteral("-h"), host, QStringLiteral("-p"), QString::number(profile.port),
                 QStringLiteral("-U"), user, QStringLiteral("-d"), db, QStringLiteral("-t"), QStringLiteral("-A"),
                 QStringLiteral("-c"), expandedQuery},
                env, QByteArray(), {}, &so, &se, &code, &canceled, outError)) {
            return false;
        }
        if (outValue)
            *outValue = QString::fromLocal8Bit(so).trimmed();
        return true;
    }
    if (outError)
        *outError = QStringLiteral("当前数据源类型不支持直接执行 SQL 校验查询");
    return false;
}

} // namespace dep
} // namespace tw
