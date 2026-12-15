#include "tools/deploy/deploy_engine_internal.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QUuid>

#ifdef Q_OS_UNIX
#include <sys/stat.h>
#endif

namespace tw {
namespace dep {

using namespace internal;

namespace {

QJsonObject stepToJson(const DeployStep &s)
{
    QJsonObject o;
    o.insert(QStringLiteral("id"), s.id);
    o.insert(QStringLiteral("name"), s.name);
    o.insert(QStringLiteral("type"), static_cast<int>(s.type));
    o.insert(QStringLiteral("enabled"), s.enabled);
    o.insert(QStringLiteral("sourcePath"), s.sourcePath);
    o.insert(QStringLiteral("targetPath"), s.targetPath);
    o.insert(QStringLiteral("dirCopyMode"), static_cast<int>(s.dirCopyMode));
    o.insert(QStringLiteral("errorPolicy"), static_cast<int>(s.errorPolicy));
    o.insert(QStringLiteral("overwrite"), s.overwrite);
    if (!s.runAsUser.trimmed().isEmpty())
        o.insert(QStringLiteral("runAsUser"), s.runAsUser.trimmed());
    if (!s.configRules.isEmpty()) {
        QJsonArray rArr;
        for (const ConfigModifyRule &r : s.configRules) {
            QJsonObject ro;
            ro.insert(QStringLiteral("enabled"), r.enabled);
            ro.insert(QStringLiteral("format"), static_cast<int>(r.format));
            ro.insert(QStringLiteral("action"), static_cast<int>(r.action));
            ro.insert(QStringLiteral("section"), r.section);
            ro.insert(QStringLiteral("key"), r.key);
            ro.insert(QStringLiteral("value"), r.value);
            ro.insert(QStringLiteral("note"), r.note);
            if (!r.comment.trimmed().isEmpty())
                ro.insert(QStringLiteral("comment"), r.comment);
            rArr.append(ro);
        }
        o.insert(QStringLiteral("configRules"), rArr);
    }
    if (!s.configEncoding.trimmed().isEmpty())
        o.insert(QStringLiteral("configEncoding"), s.configEncoding.trimmed());
    if (!s.dbProfileId.isEmpty())
        o.insert(QStringLiteral("dbProfileId"), s.dbProfileId);
    if (!s.sqlScripts.isEmpty()) {
        QJsonArray sArr;
        for (const SqlScriptItem &si : s.sqlScripts) {
            QJsonObject so;
            so.insert(QStringLiteral("enabled"), si.enabled);
            so.insert(QStringLiteral("path"), si.path);
            so.insert(QStringLiteral("encoding"), si.encoding);
            so.insert(QStringLiteral("note"), si.note);
            sArr.append(so);
        }
        o.insert(QStringLiteral("sqlScripts"), sArr);
    }
    if (s.type == StepType::ExecuteSql) {
        o.insert(QStringLiteral("sqlExpandVars"), s.sqlExpandVars);
        o.insert(QStringLiteral("sqlStopOnError"), s.sqlStopOnError);
        if (!s.sqlRollbackScript.isEmpty())
            o.insert(QStringLiteral("sqlRollbackScript"), s.sqlRollbackScript);
        if (!s.sqlVerifyQuery.isEmpty())
            o.insert(QStringLiteral("sqlVerifyQuery"), s.sqlVerifyQuery);
        if (!s.sqlVerifyExpected.isEmpty())
            o.insert(QStringLiteral("sqlVerifyExpected"), s.sqlVerifyExpected);
        if (!s.shellArgs.isEmpty())
            o.insert(QStringLiteral("shellArgs"), s.shellArgs);
    }
    o.insert(QStringLiteral("note"), s.note);
    if (!s.children.isEmpty()) {
        QJsonArray ch;
        for (const DeployStep &c : s.children)
            ch.append(stepToJson(c));
        o.insert(QStringLiteral("children"), ch);
    }
    return o;
}

DeployStep stepFromJson(const QJsonObject &o)
{
    DeployStep s;
    s.id = o.value(QStringLiteral("id")).toString();
    if (s.id.isEmpty())
        s.id = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
    s.name = o.value(QStringLiteral("name")).toString();
    const int t = o.value(QStringLiteral("type")).toInt(0);
    s.type = (t >= 0 && t <= 7) ? static_cast<StepType>(t) : StepType::ExtractArchive;
    s.enabled = o.value(QStringLiteral("enabled")).toBool(true);
    s.sourcePath = o.value(QStringLiteral("sourcePath")).toString();
    s.targetPath = o.value(QStringLiteral("targetPath")).toString();
    const int m = o.value(QStringLiteral("dirCopyMode")).toInt(static_cast<int>(DirCopyMode::IncludeSelf));
    s.dirCopyMode = (m == 0) ? DirCopyMode::MergeContents : DirCopyMode::IncludeSelf;
    const int ep = o.value(QStringLiteral("errorPolicy")).toInt(static_cast<int>(StepErrorPolicy::StopOnError));
    s.errorPolicy = (ep == 1) ? StepErrorPolicy::SkipOnError : StepErrorPolicy::StopOnError;
    s.overwrite = o.value(QStringLiteral("overwrite")).toBool(true);
    s.runAsUser = o.value(QStringLiteral("runAsUser")).toString().trimmed();
    const QJsonArray rArr = o.value(QStringLiteral("configRules")).toArray();
    for (const QJsonValue &rv : rArr) {
        if (!rv.isObject())
            continue;
        const QJsonObject ro = rv.toObject();
        ConfigModifyRule r;
        r.enabled = ro.value(QStringLiteral("enabled")).toBool(true);
        const int fmt = ro.value(QStringLiteral("format")).toInt(0);
        r.format = (fmt >= 0 && fmt <= 6) ? static_cast<ConfigFileFormat>(fmt) : ConfigFileFormat::Ini;
        const int act = ro.value(QStringLiteral("action")).toInt(0);
        r.action = (act >= 0 && act <= 3) ? static_cast<ConfigModifyAction>(act) : ConfigModifyAction::SetOrAdd;
        r.section = ro.value(QStringLiteral("section")).toString();
        r.key = ro.value(QStringLiteral("key")).toString();
        r.value = ro.value(QStringLiteral("value")).toString();
        r.note = ro.value(QStringLiteral("note")).toString();
        r.comment = ro.value(QStringLiteral("comment")).toString();
        s.configRules.append(r);
    }
    s.configEncoding = o.value(QStringLiteral("configEncoding")).toString().trimmed();
    s.dbProfileId = o.value(QStringLiteral("dbProfileId")).toString();
    const QJsonArray sArr = o.value(QStringLiteral("sqlScripts")).toArray();
    for (const QJsonValue &sv : sArr) {
        if (!sv.isObject())
            continue;
        const QJsonObject so = sv.toObject();
        SqlScriptItem si;
        si.enabled = so.value(QStringLiteral("enabled")).toBool(true);
        si.path = so.value(QStringLiteral("path")).toString();
        si.encoding = so.value(QStringLiteral("encoding")).toString();
        si.note = so.value(QStringLiteral("note")).toString();
        if (!si.path.trimmed().isEmpty())
            s.sqlScripts.append(si);
    }
    s.sqlExpandVars = o.value(QStringLiteral("sqlExpandVars")).toBool(false);
    s.sqlStopOnError = o.value(QStringLiteral("sqlStopOnError")).toBool(true);
    s.sqlRollbackScript = o.value(QStringLiteral("sqlRollbackScript")).toString();
    s.sqlVerifyQuery = o.value(QStringLiteral("sqlVerifyQuery")).toString();
    s.sqlVerifyExpected = o.value(QStringLiteral("sqlVerifyExpected")).toString();
    s.shellArgs = o.value(QStringLiteral("shellArgs")).toString();
    s.note = o.value(QStringLiteral("note")).toString();
    const QJsonArray ch = o.value(QStringLiteral("children")).toArray();
    for (const QJsonValue &v : ch) {
        if (v.isObject())
            s.children.append(stepFromJson(v.toObject()));
    }
    return s;
}

QJsonObject planToJson(const DeployPlan &p)
{
    QJsonObject o;
    o.insert(QStringLiteral("id"), p.id);
    o.insert(QStringLiteral("name"), p.name);
    o.insert(QStringLiteral("description"), p.description);
    o.insert(QStringLiteral("stopOnError"), p.stopOnError);
    o.insert(QStringLiteral("autoBackup"), p.autoBackup);
    if (!p.variables.isEmpty()) {
        QJsonArray vArr;
        for (const PlanVariable &pv : p.variables) {
            QJsonObject vo;
            vo.insert(QStringLiteral("key"), pv.key);
            vo.insert(QStringLiteral("value"), pv.value);
            vo.insert(QStringLiteral("note"), pv.note);
            vArr.append(vo);
        }
        o.insert(QStringLiteral("variables"), vArr);
    }
    if (!p.dbProfiles.isEmpty()) {
        QJsonArray dArr;
        for (const DbConnectionProfile &dp : p.dbProfiles) {
            QJsonObject dpo;
            dpo.insert(QStringLiteral("id"), dp.id);
            dpo.insert(QStringLiteral("name"), dp.name);
            dpo.insert(QStringLiteral("engine"), static_cast<int>(dp.engine));
            dpo.insert(QStringLiteral("host"), dp.host);
            dpo.insert(QStringLiteral("port"), dp.port);
            dpo.insert(QStringLiteral("database"), dp.database);
            dpo.insert(QStringLiteral("username"), dp.username);
            // 安全约定：数据库密码绝不持久化写入 JSON
            if (!dp.clientPath.trimmed().isEmpty())
                dpo.insert(QStringLiteral("clientPath"), dp.clientPath.trimmed());
            dpo.insert(QStringLiteral("charset"), dp.charset);
            if (!dp.customCommandTemplate.trimmed().isEmpty())
                dpo.insert(QStringLiteral("customCommandTemplate"), dp.customCommandTemplate);
            dArr.append(dpo);
        }
        o.insert(QStringLiteral("dbProfiles"), dArr);
    }
    QJsonArray arr;
    for (const DeployStep &s : p.steps)
        arr.append(stepToJson(s));
    o.insert(QStringLiteral("steps"), arr);
    return o;
}

DeployPlan planFromJson(const QJsonObject &o)
{
    DeployPlan p;
    p.id = o.value(QStringLiteral("id")).toString();
    if (p.id.isEmpty())
        p.id = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
    p.name = o.value(QStringLiteral("name")).toString(QStringLiteral("未命名方案"));
    p.description = o.value(QStringLiteral("description")).toString();
    p.stopOnError = o.value(QStringLiteral("stopOnError")).toBool(true);
    p.autoBackup = o.value(QStringLiteral("autoBackup")).toBool(true);
    const QJsonArray vArr = o.value(QStringLiteral("variables")).toArray();
    for (const QJsonValue &vv : vArr) {
        if (!vv.isObject())
            continue;
        const QJsonObject vo = vv.toObject();
        PlanVariable pv;
        pv.key = vo.value(QStringLiteral("key")).toString().trimmed();
        pv.value = vo.value(QStringLiteral("value")).toString();
        pv.note = vo.value(QStringLiteral("note")).toString();
        if (!pv.key.isEmpty())
            p.variables.append(pv);
    }
    const QJsonArray dArr = o.value(QStringLiteral("dbProfiles")).toArray();
    for (const QJsonValue &dv : dArr) {
        if (!dv.isObject())
            continue;
        const QJsonObject dpo = dv.toObject();
        DbConnectionProfile dp;
        dp.id = dpo.value(QStringLiteral("id")).toString();
        if (dp.id.isEmpty())
            dp.id = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
        dp.name = dpo.value(QStringLiteral("name")).toString();
        const int eng = dpo.value(QStringLiteral("engine")).toInt(0);
        dp.engine = (eng >= 0 && eng <= 4) ? static_cast<DbEngineType>(eng) : DbEngineType::DamengDisql;
        dp.host = dpo.value(QStringLiteral("host")).toString(QStringLiteral("127.0.0.1"));
        dp.port = dpo.value(QStringLiteral("port")).toInt(5236);
        dp.database = dpo.value(QStringLiteral("database")).toString();
        dp.username = dpo.value(QStringLiteral("username")).toString();
        dp.clientPath = dpo.value(QStringLiteral("clientPath")).toString();
        dp.charset = dpo.value(QStringLiteral("charset")).toString(QStringLiteral("UTF-8"));
        dp.customCommandTemplate = dpo.value(QStringLiteral("customCommandTemplate")).toString();
        p.dbProfiles.append(dp);
    }
    const QJsonArray arr = o.value(QStringLiteral("steps")).toArray();
    for (const QJsonValue &v : arr) {
        if (v.isObject())
            p.steps.append(stepFromJson(v.toObject()));
    }
    return p;
}

QString plansFilePath(const QString &dataDir)
{
    return QDir(dataDir).filePath(QStringLiteral("deploy/plans.json"));
}

void flattenRecursive(const QVector<DeployStep> &nodes,
                      const QString &prefixNo,
                      const QString &groupPath,
                      const QString &topGroup,
                      bool parentEnabled,
                      QVector<FlattenedStep> &out)
{
    for (int i = 0; i < nodes.size(); ++i) {
        const DeployStep &s = nodes.at(i);
        const QString myNo = prefixNo.isEmpty()
            ? QString::number(i + 1)
            : QStringLiteral("%1.%2").arg(prefixNo).arg(i + 1);
        const bool effEnabled = parentEnabled && s.enabled;
        if (s.isGroup()) {
            const QString nextGroupPath = groupPath.isEmpty()
                ? s.name
                : QStringLiteral("%1 / %2").arg(groupPath, s.name);
            const QString nextTop = topGroup.isEmpty() ? s.name : topGroup;
            flattenRecursive(s.children, myNo, nextGroupPath, nextTop, effEnabled, out);
        } else {
            FlattenedStep fs;
            fs.flatIndex = out.size();
            fs.hierarchyNo = myNo;
            fs.groupPath = groupPath;
            fs.topGroupName = topGroup;
            fs.step = s;
            fs.effectiveEnabled = effEnabled;
            out.append(fs);
        }
    }
}


QString masterCsvEscape(const QString &s)
{
    if (s.contains(QLatin1Char(',')) || s.contains(QLatin1Char('"'))
        || s.contains(QLatin1Char('\n')) || s.contains(QLatin1Char('\r'))) {
        QString escaped = s;
        escaped.replace(QLatin1Char('"'), QStringLiteral("\"\""));
        return QLatin1Char('"') + escaped + QLatin1Char('"');
    }
    return s;
}

QStringList masterCsvSplitLine(const QString &line)
{
    QStringList out;
    QString cur;
    bool inQuote = false;
    for (int i = 0; i < line.size(); ++i) {
        const QChar ch = line.at(i);
        if (inQuote) {
            if (ch == QLatin1Char('"')) {
                if (i + 1 < line.size() && line.at(i + 1) == QLatin1Char('"')) {
                    cur.append(QLatin1Char('"'));
                    ++i;
                } else {
                    inQuote = false;
                }
            } else {
                cur.append(ch);
            }
        } else {
            if (ch == QLatin1Char('"')) {
                inQuote = true;
            } else if (ch == QLatin1Char(',')) {
                out.append(cur);
                cur.clear();
            } else {
                cur.append(ch);
            }
        }
    }
    out.append(cur);
    return out;
}

QString masterCsvFormatCode(ConfigFileFormat fmt)
{
    switch (fmt) {
    case ConfigFileFormat::Ini:
        return QStringLiteral("ini");
    case ConfigFileFormat::KeyValue:
        return QStringLiteral("kv");
    case ConfigFileFormat::HostsMapping:
        return QStringLiteral("hosts");
    case ConfigFileFormat::Xml:
        return QStringLiteral("xml");
    case ConfigFileFormat::BatchTemplate:
        return QStringLiteral("batch");
    case ConfigFileFormat::TextReplace:
        return QStringLiteral("replace");
    case ConfigFileFormat::RegexReplace:
        return QStringLiteral("regex");
    }
    return QStringLiteral("ini");
}

ConfigFileFormat parseMasterCsvFormat(const QString &raw, const QString &targetPath)
{
    const QString s = raw.trimmed().toLower();
    if (s.isEmpty()) {
        const QString p = targetPath.trimmed().toLower();
        if (p.endsWith(QStringLiteral(".xml")))
            return ConfigFileFormat::Xml;
        if (p.endsWith(QStringLiteral("/hosts")) || p == QStringLiteral("hosts"))
            return ConfigFileFormat::HostsMapping;
        if (p.endsWith(QStringLiteral(".properties")) || p.endsWith(QStringLiteral(".env")))
            return ConfigFileFormat::KeyValue;
        return ConfigFileFormat::Ini;
    }
    if (s == QStringLiteral("kv") || s.contains(QStringLiteral("key")) || s.contains(QStringLiteral("键值")))
        return ConfigFileFormat::KeyValue;
    if (s.contains(QStringLiteral("host")))
        return ConfigFileFormat::HostsMapping;
    if (s.contains(QStringLiteral("xml")))
        return ConfigFileFormat::Xml;
    if (s.contains(QStringLiteral("batch")) || s.contains(QStringLiteral("template"))
        || s.contains(QStringLiteral("批量")) || s.contains(QStringLiteral("模板")))
        return ConfigFileFormat::BatchTemplate;
    if (s.contains(QStringLiteral("regex")) || s.contains(QStringLiteral("正则")))
        return ConfigFileFormat::RegexReplace;
    if (s.contains(QStringLiteral("replace")) || s.contains(QStringLiteral("text")) || s.contains(QStringLiteral("文本")))
        return ConfigFileFormat::TextReplace;
    return ConfigFileFormat::Ini;
}

QString masterCsvActionCode(ConfigModifyAction act)
{
    switch (act) {
    case ConfigModifyAction::SetOrAdd:
        return QStringLiteral("set");
    case ConfigModifyAction::UpdateOnly:
        return QStringLiteral("update");
    case ConfigModifyAction::DeleteKey:
        return QStringLiteral("delete");
    case ConfigModifyAction::InsertComment:
        return QStringLiteral("comment");
    }
    return QStringLiteral("set");
}

ConfigModifyAction parseMasterCsvAction(const QString &raw)
{
    const QString s = raw.trimmed().toLower();
    if (s.contains(QStringLiteral("update")) || s.contains(QStringLiteral("仅修改")))
        return ConfigModifyAction::UpdateOnly;
    if (s.contains(QStringLiteral("del")) || s.contains(QStringLiteral("删除")))
        return ConfigModifyAction::DeleteKey;
    if (s.contains(QStringLiteral("comment")) || s.contains(QStringLiteral("注释")))
        return ConfigModifyAction::InsertComment;
    return ConfigModifyAction::SetOrAdd;
}

bool parseMasterCsvEnabled(const QString &raw)
{
    const QString s = raw.trimmed().toLower();
    if (s == QStringLiteral("0") || s == QStringLiteral("false") || s == QStringLiteral("no")
        || s == QStringLiteral("否") || s == QStringLiteral("禁用") || s == QStringLiteral("停用")) {
        return false;
    }
    return true;
}

void collectMasterConfigRowsRecursive(const QVector<DeployStep> &nodes,
                                      const QString &groupPath,
                                      QVector<MasterConfigRow> *out)
{
    for (const DeployStep &st : nodes) {
        if (st.isGroup()) {
            const QString nextGroup = groupPath.isEmpty()
                ? st.name.trimmed()
                : (groupPath + QStringLiteral(" / ") + st.name.trimmed());
            collectMasterConfigRowsRecursive(st.children, nextGroup, out);
            continue;
        }
        if (st.type != StepType::ModifyConfig)
            continue;
        for (const ConfigModifyRule &r : st.configRules) {
            MasterConfigRow row;
            row.groupPath = groupPath;
            row.stepName = st.name;
            row.targetPath = st.targetPath;
            row.runAsUser = st.runAsUser;
            row.configEncoding = st.configEncoding;
            row.rule = r;
            out->append(row);
        }
    }
}

void removeAllModifyConfigStepsRecursive(QVector<DeployStep> *nodes)
{
    for (int i = nodes->size() - 1; i >= 0; --i) {
        if ((*nodes)[i].isGroup()) {
            removeAllModifyConfigStepsRecursive(&(*nodes)[i].children);
        } else if ((*nodes)[i].type == StepType::ModifyConfig) {
            nodes->removeAt(i);
        }
    }
}

DeployStep *findModifyStepRecursive(QVector<DeployStep> *nodes,
                                    const QString &curGroupPath,
                                    const QString &wantGroupPath,
                                    const QString &wantTarget,
                                    const QString &wantStepName,
                                    bool exactGroupAndName)
{
    for (DeployStep &st : *nodes) {
        if (st.isGroup()) {
            const QString nextGroup = curGroupPath.isEmpty()
                ? st.name.trimmed()
                : (curGroupPath + QStringLiteral(" / ") + st.name.trimmed());
            if (DeployStep *hit = findModifyStepRecursive(&st.children, nextGroup, wantGroupPath,
                                                          wantTarget, wantStepName, exactGroupAndName)) {
                return hit;
            }
            continue;
        }
        if (st.type != StepType::ModifyConfig)
            continue;
        if (st.targetPath.trimmed() != wantTarget)
            continue;
        if (!exactGroupAndName)
            return &st;
        if (curGroupPath == wantGroupPath
            && (wantStepName.isEmpty() || st.name.trimmed() == wantStepName)) {
            return &st;
        }
    }
    return nullptr;
}

QVector<DeployStep> *findOrCreateGroupChildren(QVector<DeployStep> *rootSteps, const QString &groupPath)
{
    QStringList parts;
    for (const QString &seg : groupPath.split(QLatin1Char('/'), Qt::SkipEmptyParts)) {
        const QString t = seg.trimmed();
        if (!t.isEmpty())
            parts.append(t);
    }
    if (parts.isEmpty()) {
        // 优先归入已有的“配置”大流程组，否则新建顶层组“配置文件修改”
        for (DeployStep &st : *rootSteps) {
            if (st.isGroup() && st.name.contains(QStringLiteral("配置")))
                return &st.children;
        }
        parts.append(QStringLiteral("配置文件修改"));
    }

    QVector<DeployStep> *curList = rootSteps;
    for (const QString &seg : parts) {
        DeployStep *matched = nullptr;
        for (DeployStep &st : *curList) {
            if (st.isGroup() && st.name.trimmed() == seg) {
                matched = &st;
                break;
            }
        }
        if (!matched) {
            DeployStep grp;
            grp.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            grp.name = seg;
            grp.type = StepType::Group;
            grp.enabled = true;
            curList->append(grp);
            matched = &curList->last();
        }
        curList = &matched->children;
    }
    return curList;
}


} // namespace

int DeployStep::leafCount() const
{
    if (!isGroup())
        return 1;
    int total = 0;
    for (const DeployStep &c : children)
        total += c.leafCount();
    return total;
}

QString stepTypeName(StepType type)
{
    switch (type) {
    case StepType::ExtractArchive: return QStringLiteral("解压缩");
    case StepType::CopyDirectory: return QStringLiteral("目录拷贝");
    case StepType::CopyFile: return QStringLiteral("文件拷贝");
    case StepType::Group: return QStringLiteral("流程组");
    case StepType::MoveDirectory: return QStringLiteral("目录迁移");
    case StepType::CreateDirectory: return QStringLiteral("新建目录");
    case StepType::ModifyConfig: return QStringLiteral("配置修改");
    case StepType::ExecuteSql: return QStringLiteral("数据库/SQL");
    }
    return QStringLiteral("未知");
}

DeployStep cloneStepWithNewIds(const DeployStep &step, bool appendCopySuffix)
{
    DeployStep copy = step;
    copy.id = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
    if (appendCopySuffix && !copy.name.isEmpty())
        copy.name += QStringLiteral(" (副本)");
    copy.children.clear();
    copy.children.reserve(step.children.size());
    for (const DeployStep &c : step.children)
        copy.children.append(cloneStepWithNewIds(c, false));
    return copy;
}

QString stepRunStateName(StepRunState state)
{
    switch (state) {
    case StepRunState::Pending: return QStringLiteral("待执行");
    case StepRunState::Running: return QStringLiteral("执行中");
    case StepRunState::Success: return QStringLiteral("成功");
    case StepRunState::Failed: return QStringLiteral("失败");
    case StepRunState::Skipped: return QStringLiteral("已跳过");
    case StepRunState::Canceled: return QStringLiteral("已取消");
    case StepRunState::RolledBack: return QStringLiteral("已回退");
    }
    return QStringLiteral("未知");
}

QString dirCopyModeName(DirCopyMode mode)
{
    switch (mode) {
    case DirCopyMode::MergeContents: return QStringLiteral("合并目录内容");
    case DirCopyMode::IncludeSelf: return QStringLiteral("连同源目录名");
    }
    return QStringLiteral("连同源目录名");
}

QString errorPolicyName(StepErrorPolicy policy)
{
    switch (policy) {
    case StepErrorPolicy::StopOnError: return QStringLiteral("遇错终止");
    case StepErrorPolicy::SkipOnError: return QStringLiteral("遇错跳过");
    }
    return QStringLiteral("遇错终止");
}

QString configFormatName(ConfigFileFormat fmt)
{
    switch (fmt) {
    case ConfigFileFormat::Ini: return QStringLiteral("INI / CONF");
    case ConfigFileFormat::KeyValue: return QStringLiteral("Key=Value");
    case ConfigFileFormat::TextReplace: return QStringLiteral("文本替换");
    case ConfigFileFormat::RegexReplace: return QStringLiteral("正则替换");
    case ConfigFileFormat::HostsMapping: return QStringLiteral("Hosts / TAB映射");
    case ConfigFileFormat::Xml: return QStringLiteral("XML 节点/属性");
    case ConfigFileFormat::BatchTemplate: return QStringLiteral("批量模板生成");
    }
    return QStringLiteral("INI / CONF");
}

QString configActionName(ConfigModifyAction action)
{
    switch (action) {
    case ConfigModifyAction::SetOrAdd: return QStringLiteral("修改/新增");
    case ConfigModifyAction::UpdateOnly: return QStringLiteral("仅修改已有");
    case ConfigModifyAction::DeleteKey: return QStringLiteral("删除项");
    case ConfigModifyAction::InsertComment: return QStringLiteral("插入注释行");
    }
    return QStringLiteral("修改/新增");
}

QString dbEngineName(DbEngineType engine)
{
    switch (engine) {
    case DbEngineType::DamengDisql: return QStringLiteral("达梦 DM8 (disql)");
    case DbEngineType::KingbaseKsql: return QStringLiteral("人大金仓 (ksql)");
    case DbEngineType::ShellDisql: return QStringLiteral("Shell 脚本 (含 disql)");
    case DbEngineType::Sqlite3: return QStringLiteral("SQLite3 (轻量/示例)");
    case DbEngineType::CustomCli: return QStringLiteral("自定义 CLI 模板");
    }
    return QStringLiteral("达梦 DM8 (disql)");
}

QString verifyStatusName(VerifyItemStatus status)
{
    switch (status) {
    case VerifyItemStatus::Pass: return QStringLiteral("通过");
    case VerifyItemStatus::Mismatch: return QStringLiteral("MD5不一致");
    case VerifyItemStatus::Missing: return QStringLiteral("目标缺失");
    case VerifyItemStatus::Overridden: return QStringLiteral("已被覆盖");
    case VerifyItemStatus::Error: return QStringLiteral("校验错误");
    }
    return QStringLiteral("未知");
}

QVector<FlattenedStep> flattenPlanSteps(const DeployPlan &plan)
{
    QVector<FlattenedStep> out;
    flattenRecursive(plan.steps, QString(), QString(), QString(), true, out);
    return out;
}

int countPlanLeafSteps(const DeployPlan &plan)
{
    int total = 0;
    for (const DeployStep &s : plan.steps)
        total += s.leafCount();
    return total;
}

QString expandPlanVariables(const QString &rawText, const QString &lastExtractDir,
                            const QVector<PlanVariable> &planVars)
{
    QString out = rawText;
    if (!lastExtractDir.isEmpty())
        out.replace(QStringLiteral("${EXTRACT_DIR}"), lastExtractDir);
    for (const PlanVariable &pv : planVars) {
        if (!pv.key.trimmed().isEmpty())
            out.replace(QStringLiteral("${%1}").arg(pv.key.trimmed()), pv.value);
    }
    return out;
}

QString resolveStepPath(const QString &rawPath, const QString &lastExtractDir,
                        const QVector<PlanVariable> &planVars)
{
    QString out = expandPlanVariables(rawPath.trimmed(), lastExtractDir, planVars);
    const bool hadTrailingSlash = out.size() > 1 && out.endsWith(QLatin1Char('/'));
    out = normalizeCleanPath(out);
    if (hadTrailingSlash && !out.endsWith(QLatin1Char('/')))
        out.append(QLatin1Char('/'));
    return out;
}

QString findExtractDirBeforeStep(const DeployPlan &plan, int flatStepIndex)
{
    const QVector<FlattenedStep> flat = flattenPlanSteps(plan);
    QString lastExtract;
    const int limit = qMin(flatStepIndex, flat.size());
    for (int i = 0; i < limit; ++i) {
        const FlattenedStep &fs = flat.at(i);
        if (fs.effectiveEnabled && fs.step.type == StepType::ExtractArchive
            && !fs.step.targetPath.trimmed().isEmpty()) {
            lastExtract = resolveStepPath(fs.step.targetPath, lastExtract, plan.variables);
        }
    }
    return lastExtract;
}

QVector<DeployPlan> loadDeployPlans(const QString &dataDir)
{
    QVector<DeployPlan> plans;
    QFile f(plansFilePath(dataDir));
    if (!f.exists() || !f.open(QIODevice::ReadOnly))
        return plans;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject())
        return plans;
    const QJsonArray arr = doc.object().value(QStringLiteral("plans")).toArray();
    for (const QJsonValue &v : arr) {
        if (v.isObject())
            plans.append(planFromJson(v.toObject()));
    }
    return plans;
}

bool saveDeployPlans(const QString &dataDir, const QVector<DeployPlan> &plans, QString *error)
{
    const QString path = plansFilePath(dataDir);
    const QFileInfo fi(path);
    if (!fi.dir().exists() && !fi.dir().mkpath(QStringLiteral("."))) {
        if (error)
            *error = QStringLiteral("无法创建配置目录：%1").arg(fi.dir().absolutePath());
        return false;
    }

    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    QJsonArray arr;
    for (const DeployPlan &p : plans)
        arr.append(planToJson(p));
    root.insert(QStringLiteral("plans"), arr);

    QSaveFile sf(path);
    if (!sf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error)
            *error = QStringLiteral("无法写入部署方案文件：%1").arg(sf.errorString());
        return false;
    }
    sf.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!sf.commit()) {
        if (error)
            *error = QStringLiteral("提交保存部署方案失败：%1").arg(sf.errorString());
        return false;
    }
    QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return true;
}

bool exportPlanToFile(const DeployPlan &plan, const QString &filePath, QString *error)
{
    QSaveFile sf(filePath);
    if (!sf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error)
            *error = QStringLiteral("无法导出方案文件：%1").arg(sf.errorString());
        return false;
    }
    sf.write(QJsonDocument(planToJson(plan)).toJson(QJsonDocument::Indented));
    if (!sf.commit()) {
        if (error)
            *error = QStringLiteral("写入导出文件失败：%1").arg(sf.errorString());
        return false;
    }
    return true;
}

bool importPlanFromFile(const QString &filePath, DeployPlan *outPlan, QString *error)
{
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("无法读取方案文件：%1").arg(f.errorString());
        return false;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject()) {
        if (error)
            *error = QStringLiteral("方案文件 JSON 格式无效");
        return false;
    }
    if (outPlan) {
        *outPlan = planFromJson(doc.object());
        outPlan->id = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
    }
    return true;
}

bool createSampleDeployPlan(const QString &dataDir, DeployPlan *outPlan, QString *error)
{
    const QString root = QDir(dataDir).filePath(QStringLiteral("sample_deploy"));
    const QString pkgSrc = QDir(root).filePath(QStringLiteral("pkg_src"));
    const QString archivePath = QDir(root).filePath(QStringLiteral("a.tar.gz"));
    const QString extractDir = QDir(root).filePath(QStringLiteral("extracted"));
    const QString targetVar = QDir(root).filePath(QStringLiteral("target/var"));
    const QString targetFiles = QDir(root).filePath(QStringLiteral("target/files"));

    QDir(root).removeRecursively();
    if (!QDir().mkpath(pkgSrc + QStringLiteral("/dirA/bin"))
        || !QDir().mkpath(pkgSrc + QStringLiteral("/dirB"))) {
        if (error)
            *error = QStringLiteral("无法创建示例目录：%1").arg(pkgSrc);
        return false;
    }

    auto writeText = [](const QString &path, const QString &text, bool executable = false) {
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return false;
        f.write(text.toUtf8());
        f.close();
        if (executable)
            QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner
                                            | QFileDevice::ReadGroup | QFileDevice::ExeGroup);
        return true;
    };

    if (!writeText(pkgSrc + QStringLiteral("/dirA/app.conf"),
                   QStringLiteral("# 基础包配置\nversion = 1.0\nmode = base\n"))
        || !writeText(pkgSrc + QStringLiteral("/dirA/bin/worker.sh"),
                      QStringLiteral("#!/bin/sh\necho 'tengwangge worker ok'\n"), true)
        || !writeText(pkgSrc + QStringLiteral("/dirB/app.conf"),
                      QStringLiteral("# 补丁包配置（覆盖 dirA 同名 app.conf）\nversion = 2.0\nmode = patched\n"))
        || !writeText(pkgSrc + QStringLiteral("/dirB/extra.dat"),
                      QStringLiteral("patch_payload = 20261128\n"))
        || !writeText(pkgSrc + QStringLiteral("/fileA.ini"),
                      QStringLiteral("[Node]\nhost = klmy1-mmi1\nrole = master\n"))) {
        if (error)
            *error = QStringLiteral("写入示例安装包源文件失败");
        return false;
    }

    QByteArray stdOut, stdErr;
    bool canceled = false;
    if (!runProcessWithCancel(QStringLiteral("tar"),
                              {QStringLiteral("-czf"), archivePath, QStringLiteral("-C"), pkgSrc, QStringLiteral(".")},
                              {}, &stdOut, &stdErr, &canceled, error)) {
        return false;
    }

    DeployPlan plan;
    plan.id = QStringLiteral("sample-plan");
    plan.name = QStringLiteral("平台升级演示方案（含同名覆盖）");
    plan.description = QStringLiteral("在隔离目录中演示：解压 a.tar.gz -> 拷贝 dirA -> 拷贝 dirB 覆盖同名 app.conf -> 拷贝 fileA.ini，可直接体验全量/单步执行与覆盖推演 MD5 校验。");
    plan.stopOnError = true;
    plan.autoBackup = true;
    plan.variables = {
        PlanVariable{QStringLiteral("NODE_HOST"), QStringLiteral("klmy1-dd3"), QStringLiteral("目标节点主机名")},
        PlanVariable{QStringLiteral("APP_PORT"), QStringLiteral("8080"), QStringLiteral("服务监听端口")}
    };

    DeployStep s1;
    s1.id = QStringLiteral("s1");
    s1.name = QStringLiteral("解压总安装包 a.tar.gz");
    s1.type = StepType::ExtractArchive;
    s1.sourcePath = archivePath;
    s1.targetPath = extractDir;
    s1.note = QStringLiteral("解压后后续步骤可用 ${EXTRACT_DIR} 引用解压目录");

    DeployStep s2;
    s2.id = QStringLiteral("s2");
    s2.name = QStringLiteral("拷贝基础目录 dirA");
    s2.type = StepType::CopyDirectory;
    s2.sourcePath = QStringLiteral("${EXTRACT_DIR}/dirA");
    s2.targetPath = targetVar;
    s2.dirCopyMode = DirCopyMode::MergeContents;
    s2.note = QStringLiteral("合并拷贝 app.conf 与 bin/worker.sh（保留 +x 权限）");

    DeployStep s3;
    s3.id = QStringLiteral("s3");
    s3.name = QStringLiteral("拷贝补丁目录 dirB");
    s3.type = StepType::CopyDirectory;
    s3.sourcePath = QStringLiteral("${EXTRACT_DIR}/dirB");
    s3.targetPath = targetVar;
    s3.dirCopyMode = DirCopyMode::MergeContents;
    s3.note = QStringLiteral("覆盖同名 app.conf 并新增 extra.dat，用于验证全量覆盖推演校验");

    DeployStep s4;
    s4.id = QStringLiteral("s4");
    s4.name = QStringLiteral("拷贝节点配置 fileA.ini");
    s4.type = StepType::CopyFile;
    s4.sourcePath = QStringLiteral("${EXTRACT_DIR}/fileA.ini");
    s4.targetPath = targetFiles + QLatin1Char('/');
    s4.note = QStringLiteral("拷贝单文件到目标目录");

    DeployStep g1;
    g1.id = QStringLiteral("g1");
    g1.name = QStringLiteral("大流程1：安装包解压准备");
    g1.type = StepType::Group;
    g1.note = QStringLiteral("解压总安装包至临时工作目录");
    g1.children = {s1};

    DeployStep g2;
    g2.id = QStringLiteral("g2");
    g2.name = QStringLiteral("大流程2：程序与补丁目录分发");
    g2.type = StepType::Group;
    g2.note = QStringLiteral("先部署基础目录，再部署补丁目录（演示同名覆盖）");
    g2.children = {s2, s3};

    DeployStep g3;
    g3.id = QStringLiteral("g3");
    g3.name = QStringLiteral("大流程3：节点专有文件落盘");
    g3.type = StepType::Group;
    g3.note = QStringLiteral("拷贝主机专有配置文件");
    g3.children = {s4};

    DeployStep s5;
    s5.id = QStringLiteral("s5");
    s5.name = QStringLiteral("修改节点配置 fileA.ini");
    s5.type = StepType::ModifyConfig;
    s5.targetPath = QDir(targetFiles).filePath(QStringLiteral("fileA.ini"));
    s5.configRules = {
        ConfigModifyRule{true, ConfigFileFormat::Ini, ConfigModifyAction::SetOrAdd,
                         QStringLiteral("Node"), QStringLiteral("host"), QStringLiteral("${NODE_HOST}"),
                         QStringLiteral("使用方案变量替换为目标主机名"), QString()},
        ConfigModifyRule{true, ConfigFileFormat::Ini, ConfigModifyAction::SetOrAdd,
                         QStringLiteral("Node"), QStringLiteral("port"), QStringLiteral("${APP_PORT}"),
                         QStringLiteral("新增监听端口参数"), QString()}
    };
    s5.note = QStringLiteral("演示结构化 INI 配置修改（原样保留注释，支持 Diff 预览与回退）");

    DeployStep s6;
    s6.id = QStringLiteral("s6");
    s6.name = QStringLiteral("同步节点主机名至 app.conf");
    s6.type = StepType::ModifyConfig;
    s6.targetPath = QDir(targetVar).filePath(QStringLiteral("app.conf"));
    s6.configRules = {
        ConfigModifyRule{true, ConfigFileFormat::KeyValue, ConfigModifyAction::SetOrAdd,
                         QString(), QStringLiteral("node_host"), QStringLiteral("${NODE_HOST}"),
                         QStringLiteral("与 fileA.ini 共享同一 ${NODE_HOST} 变量，触发跨文件一致性校验"), QString()}
    };
    s6.note = QStringLiteral("多配置文件共享同一 ${NODE_HOST} 参数，结果校验页自动交叉核验一致性");

    DeployStep g4;
    g4.id = QStringLiteral("g4");
    g4.name = QStringLiteral("大流程4：多配置文件联动修改");
    g4.type = StepType::Group;
    g4.note = QStringLiteral("使用方案级共享变量批量修改多份配置文件并做跨文件一致性校验");
    g4.children = {s5, s6};

    // 准备数据库示例脚本目录（SQLite3 零依赖真实建表/插数/校验/回退，同时预置达梦 DM8 disql 模板数据源）
    const QString sqlDir = QDir(root).filePath(QStringLiteral("sql_scripts"));
    QDir().mkpath(sqlDir);
    const QString sql01 = QDir(sqlDir).filePath(QStringLiteral("01_init_schema.sql"));
    const QString sql02 = QDir(sqlDir).filePath(QStringLiteral("02_seed_node.sql"));
    const QString sqlRollback = QDir(sqlDir).filePath(QStringLiteral("rollback_drop.sql"));
    const QString sampleDbPath = QDir(root).filePath(QStringLiteral("sample_platform.db"));
    writeText(sql01, QStringLiteral(
                         "CREATE TABLE IF NOT EXISTS t_deploy_nodes (\n"
                         "    id INTEGER PRIMARY KEY AUTOINCREMENT,\n"
                         "    host TEXT NOT NULL,\n"
                         "    port INTEGER NOT NULL\n"
                         ");\n"));
    writeText(sql02, QStringLiteral(
                         "DELETE FROM t_deploy_nodes WHERE host='${NODE_HOST}';\n"
                         "INSERT INTO t_deploy_nodes(host, port) VALUES ('${NODE_HOST}', ${APP_PORT});\n"));
    writeText(sqlRollback, QStringLiteral("DROP TABLE IF EXISTS t_deploy_nodes;\n"));

    DbConnectionProfile sqliteProf;
    sqliteProf.id = QStringLiteral("db-sample-sqlite");
    sqliteProf.name = QStringLiteral("演示轻量库 (SQLite3)");
    sqliteProf.engine = DbEngineType::Sqlite3;
    sqliteProf.database = sampleDbPath;
    sqliteProf.charset = QStringLiteral("UTF-8");

    DbConnectionProfile dmTemplate;
    dmTemplate.id = QStringLiteral("db-dm8-template");
    dmTemplate.name = QStringLiteral("达梦 DM8 主库模板 (disql)");
    dmTemplate.engine = DbEngineType::DamengDisql;
    dmTemplate.host = QStringLiteral("127.0.0.1");
    dmTemplate.port = 5236;
    dmTemplate.database = QStringLiteral("SYSDBA");
    dmTemplate.username = QStringLiteral("SYSDBA");
    dmTemplate.charset = QStringLiteral("UTF-8");

    plan.dbProfiles = {sqliteProf, dmTemplate};

    DeployStep s7;
    s7.id = QStringLiteral("s7");
    s7.name = QStringLiteral("执行数据库初始化与节点登记 SQL");
    s7.type = StepType::ExecuteSql;
    s7.dbProfileId = sqliteProf.id;
    s7.sqlScripts = {
        SqlScriptItem{true, sql01, QString(), QStringLiteral("建表 DDL")},
        SqlScriptItem{true, sql02, QString(), QStringLiteral("写入节点主机与端口（使用方案变量）")}
    };
    s7.sqlExpandVars = true;
    s7.sqlStopOnError = true;
    s7.sqlRollbackScript = sqlRollback;
    s7.sqlVerifyQuery = QStringLiteral("SELECT COUNT(*) FROM t_deploy_nodes WHERE host='${NODE_HOST}' AND port=${APP_PORT};");
    s7.sqlVerifyExpected = QStringLiteral("1");
    s7.note = QStringLiteral("演示批量 SQL 按序执行、执行后 SQL 断言校验与配对回退脚本（现场可切换为达梦 DM8 disql 或 Shell 脚本）");

    DeployStep g5;
    g5.id = QStringLiteral("g5");
    g5.name = QStringLiteral("大流程5：数据库脚本升级与校验");
    g5.type = StepType::Group;
    g5.note = QStringLiteral("支持达梦 disql、金仓 ksql、Shell/disql 包装脚本与 SQLite 演示");
    g5.children = {s7};

    plan.steps = {g1, g2, g3, g4, g5};
    if (outPlan)
        *outPlan = plan;
    return true;
}

QVector<MasterConfigRow> extractAllConfigRows(const DeployPlan &plan)
{
    QVector<MasterConfigRow> out;
    collectMasterConfigRowsRecursive(plan.steps, QString(), &out);
    return out;
}

bool exportAllConfigsToCsv(const QVector<MasterConfigRow> &rows, const QString &filePath,
                           const QString &encoding, QString *error)
{
    QStringList lines;
    lines.append(QStringLiteral("流程组,步骤名称,目标文件,执行用户,文件编码,启用,格式,操作,节/路径,键/属性/主机名,新值/IP/注释,附加注释,备注"));
    for (const MasterConfigRow &row : rows) {
        QString keyOut = row.rule.key;
        QString valOut = row.rule.value;
        if (row.rule.format == ConfigFileFormat::BatchTemplate) {
            keyOut.replace(QLatin1Char('\n'), QStringLiteral("\\n"));
            valOut.replace(QLatin1Char('\n'), QStringLiteral("\\n"));
        }
        QStringList cols;
        cols << masterCsvEscape(row.groupPath)
             << masterCsvEscape(row.stepName)
             << masterCsvEscape(row.targetPath)
             << masterCsvEscape(row.runAsUser)
             << masterCsvEscape(row.configEncoding)
             << (row.rule.enabled ? QStringLiteral("1") : QStringLiteral("0"))
             << masterCsvFormatCode(row.rule.format)
             << masterCsvActionCode(row.rule.action)
             << masterCsvEscape(row.rule.section)
             << masterCsvEscape(keyOut)
             << masterCsvEscape(valOut)
             << masterCsvEscape(row.rule.comment)
             << masterCsvEscape(row.rule.note);
        lines.append(cols.join(QLatin1Char(',')));
    }
    const QString text = lines.join(QStringLiteral("\r\n")) + QStringLiteral("\r\n");
    const QString enc = encoding.trimmed().isEmpty() ? QStringLiteral("UTF-8-BOM") : encoding;
    const QByteArray bytes = encodeTextWithEncoding(text, enc);

    QFile f(filePath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error)
            *error = QStringLiteral("无法写入总配置 CSV 文件：%1（%2）").arg(filePath, f.errorString());
        return false;
    }
    if (f.write(bytes) != bytes.size()) {
        if (error)
            *error = QStringLiteral("写入总配置 CSV 文件失败：%1").arg(filePath);
        return false;
    }
    return true;
}

bool exportMasterConfigTemplateCsv(const QString &filePath, const QString &encoding, QString *error)
{
    QVector<MasterConfigRow> sample;

    MasterConfigRow r1;
    r1.groupPath = QStringLiteral("阶段2：配置文件修改");
    r1.stepName = QStringLiteral("修改达梦参数 dm.ini");
    r1.targetPath = QStringLiteral("/opt/dmdbms/data/DAMENG/dm.ini");
    r1.runAsUser = QStringLiteral("dmdba");
    r1.rule = ConfigModifyRule{true, ConfigFileFormat::Ini, ConfigModifyAction::SetOrAdd,
                               QStringLiteral("DM"), QStringLiteral("PORT_NUM"), QStringLiteral("5236"),
                               QStringLiteral("修改数据库端口"), QStringLiteral("# 达梦服务监听端口")};
    sample.append(r1);

    MasterConfigRow r2;
    r2.groupPath = QStringLiteral("阶段2：配置文件修改");
    r2.stepName = QStringLiteral("修改应用配置 app.conf");
    r2.targetPath = QStringLiteral("/opt/app/conf/app.conf");
    r2.rule = ConfigModifyRule{true, ConfigFileFormat::KeyValue, ConfigModifyAction::SetOrAdd,
                               QString(), QStringLiteral("server.ip"), QStringLiteral("${NODE_HOST}"),
                               QStringLiteral("使用方案级共享变量"), QString()};
    sample.append(r2);

    MasterConfigRow r3;
    r3.groupPath = QStringLiteral("阶段2：配置文件修改");
    r3.stepName = QStringLiteral("配置主机名映射 /etc/hosts");
    r3.targetPath = QStringLiteral("/etc/hosts");
    r3.runAsUser = QStringLiteral("root");
    r3.rule = ConfigModifyRule{true, ConfigFileFormat::HostsMapping, ConfigModifyAction::SetOrAdd,
                               QStringLiteral("\t"), QStringLiteral("db-master"), QStringLiteral("${NODE_HOST}"),
                               QStringLiteral("IP<TAB>主机名映射"), QStringLiteral("# 平台集群节点")};
    sample.append(r3);

    MasterConfigRow r4;
    r4.groupPath = QStringLiteral("阶段2：配置文件修改");
    r4.stepName = QStringLiteral("修改 Tomcat server.xml");
    r4.targetPath = QStringLiteral("/opt/app/tomcat/conf/server.xml");
    r4.rule = ConfigModifyRule{true, ConfigFileFormat::Xml, ConfigModifyAction::SetOrAdd,
                               QStringLiteral("Server/Service/Connector[protocol=\"HTTP/1.1\"]"),
                               QStringLiteral("@port"), QStringLiteral("${APP_PORT}"),
                               QStringLiteral("多层级 XML 属性修改示例"), QString()};
    sample.append(r4);

    MasterConfigRow r5;
    r5.groupPath = QStringLiteral("阶段2：配置文件修改");
    r5.stepName = QStringLiteral("修改应用配置 app.conf");
    r5.targetPath = QStringLiteral("/opt/app/conf/app.conf");
    r5.rule = ConfigModifyRule{true, ConfigFileFormat::KeyValue, ConfigModifyAction::InsertComment,
                               QString(), QString(), QStringLiteral("# 平台部署自动配置段"),
                               QStringLiteral("独立注释行示例"), QString()};
    sample.append(r5);

    return exportAllConfigsToCsv(sample, filePath, encoding, error);
}

bool importAllConfigsFromCsv(const QString &filePath, const QString &encoding,
                             QVector<MasterConfigRow> *outRows, QString *error)
{
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("无法读取总配置 CSV 文件：%1（%2）").arg(filePath, f.errorString());
        return false;
    }
    const QByteArray raw = f.readAll();
    const QString text = decodeBytesWithEncoding(raw, encoding);
    const QStringList lines = text.split(QRegularExpression(QStringLiteral("\\r?\\n")), Qt::SkipEmptyParts);

    QVector<MasterConfigRow> parsed;
    for (int i = 0; i < lines.size(); ++i) {
        const QString rawLine = lines.at(i);
        if (rawLine.trimmed().isEmpty())
            continue;
        const QStringList cols = masterCsvSplitLine(rawLine);
        if (cols.size() < 3)
            continue;
        // 自动跳过表头行
        if (i == 0 && (cols.at(0).contains(QStringLiteral("流程组"))
                       || cols.at(0).trimmed().compare(QStringLiteral("group"), Qt::CaseInsensitive) == 0
                       || cols.at(2).contains(QStringLiteral("目标文件"))
                       || cols.at(2).trimmed().compare(QStringLiteral("target"), Qt::CaseInsensitive) == 0)) {
            continue;
        }
        auto colAt = [&cols](int idx) -> QString {
            return (idx >= 0 && idx < cols.size()) ? cols.at(idx) : QString();
        };

        MasterConfigRow row;
        row.groupPath = colAt(0).trimmed();
        row.stepName = colAt(1).trimmed();
        row.targetPath = colAt(2).trimmed();
        row.runAsUser = colAt(3).trimmed();
        row.configEncoding = colAt(4).trimmed();
        if (row.targetPath.isEmpty())
            continue;

        row.rule.enabled = parseMasterCsvEnabled(colAt(5));
        row.rule.format = parseMasterCsvFormat(colAt(6), row.targetPath);
        row.rule.action = parseMasterCsvAction(colAt(7));
        row.rule.section = colAt(8);
        row.rule.key = colAt(9);
        row.rule.value = colAt(10);
        row.rule.comment = colAt(11);
        row.rule.note = colAt(12);
        parsed.append(row);
    }

    if (parsed.isEmpty()) {
        if (error)
            *error = QStringLiteral("CSV 中未解析到有效的配置修改规则（至少需包含「目标文件」列）");
        return false;
    }
    if (outRows)
        *outRows = parsed;
    return true;
}

void applyMasterConfigRowsToPlan(DeployPlan *plan, const QVector<MasterConfigRow> &rows,
                                 bool replaceAllConfigSteps,
                                 int *outUpdatedSteps, int *outCreatedSteps)
{
    if (!plan)
        return;

    struct StepBucket
    {
        QString groupPath;
        QString stepName;
        QString targetPath;
        QString runAsUser;
        QString configEncoding;
        QVector<ConfigModifyRule> rules;
    };

    QVector<StepBucket> buckets;
    QHash<QString, int> bucketIndex;
    for (const MasterConfigRow &row : rows) {
        const QString target = row.targetPath.trimmed();
        if (target.isEmpty())
            continue;
        const QString grp = row.groupPath.trimmed();
        const QString sName = row.stepName.trimmed().isEmpty()
            ? QStringLiteral("修改 %1").arg(QFileInfo(target).fileName())
            : row.stepName.trimmed();
        const QString key = grp + QLatin1Char('\x1f') + target + QLatin1Char('\x1f') + sName;
        auto it = bucketIndex.constFind(key);
        if (it == bucketIndex.constEnd()) {
            StepBucket b;
            b.groupPath = grp;
            b.stepName = sName;
            b.targetPath = target;
            b.runAsUser = row.runAsUser.trimmed();
            b.configEncoding = row.configEncoding.trimmed();
            b.rules.append(row.rule);
            bucketIndex.insert(key, buckets.size());
            buckets.append(b);
        } else {
            StepBucket &b = buckets[it.value()];
            if (b.runAsUser.isEmpty() && !row.runAsUser.trimmed().isEmpty())
                b.runAsUser = row.runAsUser.trimmed();
            if (b.configEncoding.isEmpty() && !row.configEncoding.trimmed().isEmpty())
                b.configEncoding = row.configEncoding.trimmed();
            b.rules.append(row.rule);
        }
    }

    QHash<QString, QString> savedPasswords;
    std::function<void(const QVector<DeployStep> &)> collectPasswords = [&](const QVector<DeployStep> &nodes) {
        for (const DeployStep &st : nodes) {
            if (st.isGroup()) {
                collectPasswords(st.children);
            } else if (st.type == StepType::ModifyConfig && !st.runAsPassword.isEmpty()) {
                savedPasswords.insert(st.targetPath.trimmed(), st.runAsPassword);
            }
        }
    };
    collectPasswords(plan->steps);

    if (replaceAllConfigSteps)
        removeAllModifyConfigStepsRecursive(&plan->steps);

    int updated = 0;
    int created = 0;
    for (const StepBucket &b : buckets) {
        DeployStep *existing = nullptr;
        if (!replaceAllConfigSteps) {
            existing = findModifyStepRecursive(&plan->steps, QString(), b.groupPath,
                                               b.targetPath, b.stepName, true);
            if (!existing) {
                existing = findModifyStepRecursive(&plan->steps, QString(), b.groupPath,
                                                   b.targetPath, b.stepName, false);
            }
        }
        if (existing) {
            existing->name = b.stepName;
            existing->targetPath = b.targetPath;
            existing->runAsUser = b.runAsUser;
            existing->configEncoding = b.configEncoding;
            existing->configRules = b.rules;
            ++updated;
        } else {
            DeployStep st;
            st.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            st.name = b.stepName;
            st.type = StepType::ModifyConfig;
            st.enabled = true;
            st.targetPath = b.targetPath;
            st.runAsUser = b.runAsUser;
            st.runAsPassword = savedPasswords.value(b.targetPath);
            st.configEncoding = b.configEncoding;
            st.configRules = b.rules;
            QVector<DeployStep> *parentChildren = findOrCreateGroupChildren(&plan->steps, b.groupPath);
            parentChildren->append(st);
            ++created;
        }
    }

    if (outUpdatedSteps)
        *outUpdatedSteps = updated;
    if (outCreatedSteps)
        *outCreatedSteps = created;
}


} // namespace dep
} // namespace tw
