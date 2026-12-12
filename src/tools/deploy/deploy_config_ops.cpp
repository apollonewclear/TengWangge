#include "tools/deploy/deploy_engine_internal.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QTextCodec>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

#include <algorithm>

namespace tw {
namespace dep {

using namespace internal;

namespace internal {

bool parseIniSectionHeader(const QString &trimmedLine, QString *outSec)
{
    if (!trimmedLine.startsWith(QLatin1Char('[')))
        return false;
    const int closeIdx = trimmedLine.indexOf(QLatin1Char(']'));
    if (closeIdx <= 1)
        return false;
    if (outSec)
        *outSec = trimmedLine.mid(1, closeIdx - 1).trimmed();
    return true;
}

bool parseKeyValueLine(const QString &line, QString *outKey, QString *outVal,
                       QString *outPrefix, QString *outSuffixComment)
{
    const QString trimmed = line.trimmed();
    if (trimmed.isEmpty() || trimmed.startsWith(QLatin1Char('#')) || trimmed.startsWith(QLatin1Char(';')))
        return false;
    const int eqIdx = line.indexOf(QLatin1Char('='));
    if (eqIdx <= 0)
        return false;
    const QString rawKey = line.left(eqIdx).trimmed();
    if (rawKey.isEmpty() || rawKey.startsWith(QLatin1Char('[')))
        return false;

    // 保留原行 "=" 两侧空格风格
    int afterEq = eqIdx + 1;
    while (afterEq < line.size() && (line.at(afterEq) == QLatin1Char(' ') || line.at(afterEq) == QLatin1Char('\t')))
        ++afterEq;

    QString rhs = line.mid(afterEq);
    QString inlineComment;
    // 简单识别行尾注释（以 " #" 或 " ;" 引导）
    const int hashPos = rhs.indexOf(QStringLiteral(" #"));
    const int semiPos = rhs.indexOf(QStringLiteral(" ;"));
    int cPos = -1;
    if (hashPos >= 0 && semiPos >= 0)
        cPos = qMin(hashPos, semiPos);
    else if (hashPos >= 0)
        cPos = hashPos;
    else if (semiPos >= 0)
        cPos = semiPos;

    if (cPos >= 0) {
        inlineComment = rhs.mid(cPos);
        rhs = rhs.left(cPos).trimmed();
    } else {
        rhs = rhs.trimmed();
    }

    if (outKey)
        *outKey = rawKey;
    if (outVal)
        *outVal = rhs;
    if (outPrefix)
        *outPrefix = line.left(afterEq);
    if (outSuffixComment)
        *outSuffixComment = inlineComment;
    return true;
}

bool readIniOrKvValue(const QString &text, ConfigFileFormat fmt, const QString &targetSec,
                      const QString &targetKey, QString *outVal)
{
    const QStringList lines = text.split(QLatin1Char('\n'));
    QString curSec;
    for (QString line : lines) {
        if (line.endsWith(QLatin1Char('\r')))
            line.chop(1);
        const QString trimmed = line.trimmed();
        QString sec;
        if (fmt == ConfigFileFormat::Ini && parseIniSectionHeader(trimmed, &sec)) {
            curSec = sec;
            continue;
        }
        if (fmt == ConfigFileFormat::Ini && !targetSec.trimmed().isEmpty() && curSec != targetSec.trimmed())
            continue;
        QString k, v;
        if (parseKeyValueLine(line, &k, &v, nullptr, nullptr) && k == targetKey.trimmed()) {
            if (outVal)
                *outVal = v;
            return true;
        }
    }
    return false;
}

QString formatCommentLine(const QString &raw)
{
    const QString t = raw.trimmed();
    if (t.isEmpty())
        return {};
    if (t.startsWith(QLatin1Char('#')) || t.startsWith(QLatin1Char(';')) || t.startsWith(QStringLiteral("//")))
        return t;
    return QStringLiteral("# ") + t;
}

} // namespace internal

namespace {

bool parseHostsLine(const QString &line, QString *outIp, QStringList *outHosts,
                    QString *outSep, QString *outSuffixComment)
{
    const QString trimmed = line.trimmed();
    if (trimmed.isEmpty() || trimmed.startsWith(QLatin1Char('#')))
        return false;
    QString body = line;
    QString comment;
    const int hashIdx = line.indexOf(QLatin1Char('#'));
    if (hashIdx >= 0) {
        comment = line.mid(hashIdx);
        body = line.left(hashIdx);
    }
    int pos = 0;
    while (pos < body.size() && body.at(pos).isSpace())
        ++pos;
    int ipEnd = pos;
    while (ipEnd < body.size() && !body.at(ipEnd).isSpace())
        ++ipEnd;
    if (ipEnd <= pos)
        return false;
    const QString ip = body.mid(pos, ipEnd - pos);
    int sepEnd = ipEnd;
    while (sepEnd < body.size() && body.at(sepEnd).isSpace())
        ++sepEnd;
    if (sepEnd <= ipEnd)
        return false;
    const QString sep = body.mid(ipEnd, sepEnd - ipEnd);
    const QString rest = body.mid(sepEnd).trimmed();
    if (rest.isEmpty())
        return false;
    const QStringList hosts = rest.split(QRegularExpression(QStringLiteral(R"(\s+)")), Qt::SkipEmptyParts);
    if (hosts.isEmpty())
        return false;

    if (outIp)
        *outIp = ip;
    if (outHosts)
        *outHosts = hosts;
    if (outSep)
        *outSep = sep;
    if (outSuffixComment)
        *outSuffixComment = comment;
    return true;
}

} // namespace

namespace internal {

bool readHostsIpForHostname(const QString &text, const QString &targetHost, QString *outIp)
{
    const QString want = targetHost.trimmed();
    if (want.isEmpty())
        return false;
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (QString line : lines) {
        if (line.endsWith(QLatin1Char('\r')))
            line.chop(1);
        QString ip;
        QStringList hosts;
        if (parseHostsLine(line, &ip, &hosts, nullptr, nullptr) && hosts.contains(want)) {
            if (outIp)
                *outIp = ip;
            return true;
        }
    }
    return false;
}

} // namespace internal

namespace {

// ============================================================================
// 零依赖多层级 XML 解析 / XPath 风格路径匹配 / 序列化引擎（基于 Qt5::Core QXmlStream）
// ============================================================================

struct XmlDomNode
{
    enum class Kind { Document, Element, Text, CData, Comment, ProcessingInstruction, Dtd };
    Kind kind = Kind::Element;
    QString name;
    QString text;
    QVector<QPair<QString, QString>> attributes;
    QVector<XmlDomNode> children;

    int findAttrIndex(const QString &attrName) const
    {
        for (int i = 0; i < attributes.size(); ++i) {
            if (attributes.at(i).first == attrName)
                return i;
        }
        return -1;
    }

    QString attrValue(const QString &attrName, bool *exists = nullptr) const
    {
        const int idx = findAttrIndex(attrName);
        if (idx >= 0) {
            if (exists)
                *exists = true;
            return attributes.at(idx).second;
        }
        if (exists)
            *exists = false;
        return {};
    }

    void setAttr(const QString &attrName, const QString &val)
    {
        const int idx = findAttrIndex(attrName);
        if (idx >= 0)
            attributes[idx].second = val;
        else
            attributes.append({attrName, val});
    }

    bool removeAttr(const QString &attrName)
    {
        const int idx = findAttrIndex(attrName);
        if (idx < 0)
            return false;
        attributes.removeAt(idx);
        return true;
    }

    bool hasElementChildren() const
    {
        for (const XmlDomNode &c : children) {
            if (c.kind == Kind::Element)
                return true;
        }
        return false;
    }

    QString leafText() const
    {
        QString out;
        for (const XmlDomNode &c : children) {
            if (c.kind == Kind::Text || c.kind == Kind::CData)
                out += c.text;
        }
        return out.trimmed();
    }

    void setLeafText(const QString &val)
    {
        for (int i = children.size() - 1; i >= 0; --i) {
            if (children.at(i).kind == Kind::Text || children.at(i).kind == Kind::CData)
                children.removeAt(i);
        }
        XmlDomNode t;
        t.kind = Kind::Text;
        t.text = val;
        children.append(t);
    }
};

struct XmlDocumentInfo
{
    bool hasXmlDecl = false;
    QString version = QStringLiteral("1.0");
    QString encoding;
    XmlDomNode root;
};

bool parseXmlDocument(const QString &text, XmlDocumentInfo *outDoc, QString *outError)
{
    XmlDocumentInfo doc;
    doc.root.kind = XmlDomNode::Kind::Document;

    QXmlStreamReader xr(text);
    QVector<XmlDomNode *> stack;
    stack.append(&doc.root);

    while (!xr.atEnd()) {
        const auto tok = xr.readNext();
        if (tok == QXmlStreamReader::StartDocument) {
            if (!xr.documentVersion().isEmpty() || text.trimmed().startsWith(QStringLiteral("<?xml"))) {
                doc.hasXmlDecl = true;
                if (!xr.documentVersion().isEmpty())
                    doc.version = xr.documentVersion().toString();
                if (!xr.documentEncoding().isEmpty())
                    doc.encoding = xr.documentEncoding().toString();
            }
        } else if (tok == QXmlStreamReader::StartElement) {
            XmlDomNode elem;
            elem.kind = XmlDomNode::Kind::Element;
            elem.name = xr.qualifiedName().toString();
            for (const QXmlStreamAttribute &a : xr.attributes())
                elem.attributes.append({a.qualifiedName().toString(), a.value().toString()});
            stack.last()->children.append(elem);
            stack.append(&stack.last()->children.last());
        } else if (tok == QXmlStreamReader::EndElement) {
            if (stack.size() > 1)
                stack.removeLast();
        } else if (tok == QXmlStreamReader::Characters) {
            if (xr.isCDATA()) {
                XmlDomNode cd;
                cd.kind = XmlDomNode::Kind::CData;
                cd.text = xr.text().toString();
                stack.last()->children.append(cd);
            } else if (!xr.isWhitespace()) {
                XmlDomNode tn;
                tn.kind = XmlDomNode::Kind::Text;
                tn.text = xr.text().toString();
                stack.last()->children.append(tn);
            }
        } else if (tok == QXmlStreamReader::Comment) {
            XmlDomNode cm;
            cm.kind = XmlDomNode::Kind::Comment;
            cm.text = xr.text().toString();
            stack.last()->children.append(cm);
        } else if (tok == QXmlStreamReader::ProcessingInstruction) {
            XmlDomNode pi;
            pi.kind = XmlDomNode::Kind::ProcessingInstruction;
            pi.name = xr.processingInstructionTarget().toString();
            pi.text = xr.processingInstructionData().toString();
            stack.last()->children.append(pi);
        } else if (tok == QXmlStreamReader::DTD) {
            XmlDomNode dt;
            dt.kind = XmlDomNode::Kind::Dtd;
            dt.text = xr.text().toString();
            stack.last()->children.append(dt);
        }
    }

    if (xr.hasError()) {
        if (outError) {
            *outError = QStringLiteral("XML 解析失败（第 %1 行，第 %2 列）：%3")
                            .arg(xr.lineNumber())
                            .arg(xr.columnNumber())
                            .arg(xr.errorString());
        }
        return false;
    }
    if (outDoc)
        *outDoc = std::move(doc);
    return true;
}

void writeXmlDomNode(QXmlStreamWriter &xw, const XmlDomNode &node)
{
    switch (node.kind) {
    case XmlDomNode::Kind::Document:
        for (const XmlDomNode &c : node.children)
            writeXmlDomNode(xw, c);
        break;
    case XmlDomNode::Kind::Element:
        xw.writeStartElement(node.name);
        for (const auto &a : node.attributes)
            xw.writeAttribute(a.first, a.second);
        for (const XmlDomNode &c : node.children)
            writeXmlDomNode(xw, c);
        xw.writeEndElement();
        break;
    case XmlDomNode::Kind::Text:
        xw.writeCharacters(node.text);
        break;
    case XmlDomNode::Kind::CData:
        xw.writeCDATA(node.text);
        break;
    case XmlDomNode::Kind::Comment:
        xw.writeComment(node.text);
        break;
    case XmlDomNode::Kind::ProcessingInstruction:
        xw.writeProcessingInstruction(node.name, node.text);
        break;
    case XmlDomNode::Kind::Dtd:
        xw.writeDTD(node.text);
        break;
    }
}

QString serializeXmlDocument(const XmlDocumentInfo &doc, const QString &lineEnding)
{
    QString out;
    QXmlStreamWriter xw(&out);
    xw.setAutoFormatting(true);
    xw.setAutoFormattingIndent(2);
    if (doc.hasXmlDecl) {
        if (!doc.encoding.isEmpty())
            out += QStringLiteral("<?xml version=\"%1\" encoding=\"%2\"?>\n").arg(doc.version, doc.encoding);
        else
            out += QStringLiteral("<?xml version=\"%1\"?>\n").arg(doc.version);
    }
    writeXmlDomNode(xw, doc.root);
    if (out.startsWith(QLatin1Char('\n')))
        out.remove(0, 1);
    if (!out.endsWith(QLatin1Char('\n')))
        out.append(QLatin1Char('\n'));
    if (lineEnding == QStringLiteral("\r\n"))
        out.replace(QLatin1Char('\n'), QStringLiteral("\r\n"));
    return out;
}

} // namespace

namespace internal {

bool parseXmlPathSegments(const QString &rawPath, QVector<XmlPathSegment> *outSegs, QString *outError)
{
    outSegs->clear();
    const QString cleaned = rawPath.trimmed();
    if (cleaned.isEmpty())
        return true;

    QStringList rawParts;
    QString cur;
    bool inSingle = false;
    bool inDouble = false;
    for (int i = 0; i < cleaned.size(); ++i) {
        const QChar ch = cleaned.at(i);
        if (ch == QLatin1Char('\'') && !inDouble) {
            inSingle = !inSingle;
            cur.append(ch);
        } else if (ch == QLatin1Char('"') && !inSingle) {
            inDouble = !inDouble;
            cur.append(ch);
        } else if (ch == QLatin1Char('/') && !inSingle && !inDouble) {
            if (!cur.trimmed().isEmpty())
                rawParts.append(cur.trimmed());
            cur.clear();
        } else {
            cur.append(ch);
        }
    }
    if (!cur.trimmed().isEmpty())
        rawParts.append(cur.trimmed());

    static const QRegularExpression segRe(QStringLiteral(R"(^([^\[\]\s]+)(?:\[(.+)\])?$)"));
    static const QRegularExpression predAttrRe(QStringLiteral(R"re(^@?([^\s=]+)\s*=\s*(?:"([^"]*)"|'([^']*)'|([^\s\]]+))$)re"));

    for (const QString &part : rawParts) {
        const QRegularExpressionMatch m = segRe.match(part);
        if (!m.hasMatch()) {
            if (outError)
                *outError = QStringLiteral("XML 路径段语法无效：%1").arg(part);
            return false;
        }
        XmlPathSegment seg;
        seg.tag = m.captured(1);
        const QString pred = m.captured(2).trimmed();
        if (!pred.isEmpty()) {
            bool isNum = false;
            const int idx = pred.toInt(&isNum);
            if (isNum && idx >= 1) {
                seg.oneBasedIndex = idx;
            } else {
                const QRegularExpressionMatch pm = predAttrRe.match(pred);
                if (!pm.hasMatch()) {
                    if (outError)
                        *outError = QStringLiteral("XML 路径条件无效（支持 [序号] 或 [属性=\"值\"]）：%1").arg(part);
                    return false;
                }
                seg.predAttr = pm.captured(1);
                if (!pm.captured(2).isNull())
                    seg.predVal = pm.captured(2);
                else if (!pm.captured(3).isNull())
                    seg.predVal = pm.captured(3);
                else
                    seg.predVal = pm.captured(4);
            }
        }
        outSegs->append(seg);
    }
    return true;
}

} // namespace internal

namespace {

bool matchXmlSegment(const XmlDomNode &node, const XmlPathSegment &seg)
{
    if (node.kind != XmlDomNode::Kind::Element || node.name != seg.tag)
        return false;
    if (!seg.predAttr.isEmpty()) {
        bool exists = false;
        const QString v = node.attrValue(seg.predAttr, &exists);
        return exists && v == seg.predVal;
    }
    return true;
}

XmlDomNode *findOrCreateXmlNode(XmlDomNode *parent,
                                const QVector<XmlPathSegment> &segs,
                                bool createMissing,
                                XmlDomNode **outParent = nullptr,
                                int *outChildIdx = nullptr)
{
    XmlDomNode *cur = parent;
    XmlDomNode *lastParent = nullptr;
    int lastIdx = -1;

    for (int s = 0; s < segs.size(); ++s) {
        const XmlPathSegment &seg = segs.at(s);
        int matchedIdx = -1;
        int sameTagCount = 0;
        for (int i = 0; i < cur->children.size(); ++i) {
            const XmlDomNode &ch = cur->children.at(i);
            if (ch.kind != XmlDomNode::Kind::Element || ch.name != seg.tag)
                continue;
            ++sameTagCount;
            if (seg.oneBasedIndex > 0) {
                if (sameTagCount == seg.oneBasedIndex) {
                    matchedIdx = i;
                    break;
                }
            } else if (matchXmlSegment(ch, seg)) {
                matchedIdx = i;
                break;
            }
        }

        if (matchedIdx < 0) {
            if (!createMissing)
                return nullptr;
            XmlDomNode added;
            added.kind = XmlDomNode::Kind::Element;
            added.name = seg.tag;
            if (!seg.predAttr.isEmpty())
                added.setAttr(seg.predAttr, seg.predVal);
            cur->children.append(added);
            matchedIdx = cur->children.size() - 1;
        }
        lastParent = cur;
        lastIdx = matchedIdx;
        cur = &cur->children[matchedIdx];
    }

    if (outParent)
        *outParent = lastParent;
    if (outChildIdx)
        *outChildIdx = lastIdx;
    return cur;
}

} // namespace

namespace internal {

QString normalizeXmlAttrName(const QString &rawKey)
{
    QString k = rawKey.trimmed();
    if (k.startsWith(QLatin1Char('@')))
        k.remove(0, 1);
    return k.trimmed();
}

} // namespace internal

namespace {

void collectXmlEntriesRecursive(const XmlDomNode &parent, const QString &prefixPath,
                                QVector<ConfigKeyEntry> *outEntries)
{
    QHash<QString, int> tagTotals;
    for (const XmlDomNode &c : parent.children) {
        if (c.kind == XmlDomNode::Kind::Element)
            tagTotals[c.name] = tagTotals.value(c.name) + 1;
    }
    QHash<QString, int> tagSeen;
    static const QStringList kIdAttrs = {
        QStringLiteral("id"), QStringLiteral("name"), QStringLiteral("key"),
        QStringLiteral("protocol"), QStringLiteral("path")
    };

    for (const XmlDomNode &c : parent.children) {
        if (c.kind != XmlDomNode::Kind::Element)
            continue;
        const int seq = tagSeen.value(c.name) + 1;
        tagSeen[c.name] = seq;

        QString seg = c.name;
        if (tagTotals.value(c.name) > 1) {
            QString disamb;
            for (const QString &idAttr : kIdAttrs) {
                bool exists = false;
                const QString val = c.attrValue(idAttr, &exists);
                if (exists && !val.isEmpty() && !val.contains(QLatin1Char('"'))) {
                    disamb = QStringLiteral("[%1=\"%2\"]").arg(idAttr, val);
                    break;
                }
            }
            if (disamb.isEmpty())
                disamb = QStringLiteral("[%1]").arg(seq);
            seg += disamb;
        }
        const QString myPath = prefixPath.isEmpty() ? seg : (prefixPath + QLatin1Char('/') + seg);

        for (const auto &a : c.attributes)
            outEntries->append(ConfigKeyEntry{myPath, QLatin1Char('@') + a.first, a.second});
        if (!c.hasElementChildren()) {
            const QString txt = c.leafText();
            if (!txt.isEmpty() || c.attributes.isEmpty())
                outEntries->append(ConfigKeyEntry{myPath, QString(), txt});
        } else {
            collectXmlEntriesRecursive(c, myPath, outEntries);
        }
    }
}

} // namespace

namespace internal {

bool readXmlNodeValue(const QString &xmlText, const QString &path, const QString &rawAttr,
                      QString *outVal, bool *outFound)
{
    XmlDocumentInfo doc;
    if (!parseXmlDocument(xmlText, &doc, nullptr)) {
        if (outFound)
            *outFound = false;
        return false;
    }
    QVector<XmlPathSegment> segs;
    if (!parseXmlPathSegments(path, &segs, nullptr) || segs.isEmpty()) {
        if (outFound)
            *outFound = false;
        return false;
    }
    XmlDomNode *node = findOrCreateXmlNode(&doc.root, segs, false);
    if (!node) {
        if (outFound)
            *outFound = false;
        return true;
    }
    const QString attr = normalizeXmlAttrName(rawAttr);
    if (!attr.isEmpty()) {
        bool exists = false;
        const QString v = node->attrValue(attr, &exists);
        if (outFound)
            *outFound = exists;
        if (outVal)
            *outVal = v;
        return true;
    }
    if (outFound)
        *outFound = true;
    if (outVal)
        *outVal = node->leafText();
    return true;
}

} // namespace internal

namespace {

bool looksLikeXmlContent(const QString &filePath, const QString &text)
{
    if (filePath.trimmed().toLower().endsWith(QStringLiteral(".xml")))
        return true;
    const QString t = text.trimmed();
    return t.startsWith(QStringLiteral("<?xml")) || (t.startsWith(QLatin1Char('<')) && t.endsWith(QLatin1Char('>')));
}


} // namespace

QString decodeBytesWithEncoding(const QByteArray &raw, const QString &encoding,
                                QString *outDetectedEncoding)
{
    const QString enc = encoding.trimmed().toUpper();
    const bool hasUtf8Bom = raw.startsWith("\xEF\xBB\xBF");

    if (enc == QLatin1String("GBK") || enc == QLatin1String("GB18030") || enc == QLatin1String("GB2312")) {
        if (outDetectedEncoding)
            *outDetectedEncoding = QStringLiteral("GB18030");
        if (QTextCodec *codec = QTextCodec::codecForName("GB18030"))
            return codec->toUnicode(raw);
        return QString::fromLocal8Bit(raw);
    }
    if (enc == QLatin1String("ISO-8859-1") || enc == QLatin1String("LATIN1")) {
        if (outDetectedEncoding)
            *outDetectedEncoding = QStringLiteral("ISO-8859-1");
        return QString::fromLatin1(raw);
    }
    if (enc == QLatin1String("UTF-8-BOM")) {
        if (outDetectedEncoding)
            *outDetectedEncoding = QStringLiteral("UTF-8-BOM");
        return QString::fromUtf8(hasUtf8Bom ? raw.mid(3) : raw);
    }
    if (enc == QLatin1String("UTF-8") || enc == QLatin1String("UTF8")) {
        if (outDetectedEncoding)
            *outDetectedEncoding = QStringLiteral("UTF-8");
        return QString::fromUtf8(hasUtf8Bom ? raw.mid(3) : raw);
    }

    // 自动识别：先判 UTF-8 BOM -> 严格 UTF-8 解码 -> 非法字节序列则回退 GB18030
    if (hasUtf8Bom) {
        if (outDetectedEncoding)
            *outDetectedEncoding = QStringLiteral("UTF-8-BOM");
        return QString::fromUtf8(raw.mid(3));
    }
    QTextCodec::ConverterState state;
    QTextCodec *utf8 = QTextCodec::codecForName("UTF-8");
    const QString decoded = utf8 ? utf8->toUnicode(raw.constData(), raw.size(), &state) : QString::fromUtf8(raw);
    if (state.invalidChars > 0) {
        if (QTextCodec *gb = QTextCodec::codecForName("GB18030")) {
            if (outDetectedEncoding)
                *outDetectedEncoding = QStringLiteral("GB18030");
            return gb->toUnicode(raw);
        }
    }
    if (outDetectedEncoding)
        *outDetectedEncoding = QStringLiteral("UTF-8");
    return decoded;
}

QByteArray encodeTextWithEncoding(const QString &text, const QString &encoding)
{
    const QString enc = encoding.trimmed().toUpper();
    if (enc == QLatin1String("GBK") || enc == QLatin1String("GB18030") || enc == QLatin1String("GB2312")) {
        if (QTextCodec *codec = QTextCodec::codecForName("GB18030"))
            return codec->fromUnicode(text);
        return text.toLocal8Bit();
    }
    if (enc == QLatin1String("ISO-8859-1") || enc == QLatin1String("LATIN1"))
        return text.toLatin1();
    if (enc == QLatin1String("UTF-8-BOM"))
        return QByteArray("\xEF\xBB\xBF") + text.toUtf8();
    return text.toUtf8();
}

QVector<ConfigKeyEntry> inspectConfigFileKeys(const QString &filePath, QString *error,
                                              const QString &runAsUser, const QString &runAsPassword,
                                              const QString &encoding)
{
    QVector<ConfigKeyEntry> entries;
    QString text;
    if (!readFileTextMaybePrivileged(filePath, runAsUser, runAsPassword, &text, error, encoding))
        return entries;
    if (looksLikeXmlContent(filePath, text)) {
        XmlDocumentInfo doc;
        if (parseXmlDocument(text, &doc, error)) {
            collectXmlEntriesRecursive(doc.root, QString(), &entries);
            // 标记为 XML 条目，便于 UI 弹窗自动识别为 ConfigFileFormat::Xml
            for (ConfigKeyEntry &e : entries)
                e.section = QStringLiteral("xml:") + e.section;
            return entries;
        }
        return entries;
    }
    const QStringList lines = text.split(QLatin1Char('\n'));
    const bool looksLikeHosts = (QFileInfo(filePath).fileName().compare(QStringLiteral("hosts"), Qt::CaseInsensitive) == 0);
    QString curSec;
    for (QString line : lines) {
        if (line.endsWith(QLatin1Char('\r')))
            line.chop(1);
        const QString trimmed = line.trimmed();
        if (!looksLikeHosts) {
            QString sec;
            if (parseIniSectionHeader(trimmed, &sec)) {
                curSec = sec;
                continue;
            }
            QString k, v;
            if (parseKeyValueLine(line, &k, &v, nullptr, nullptr))
                entries.append(ConfigKeyEntry{curSec, k, v});
        }
    }
    // 如果是 /etc/hosts 或未识别出任何 Key=Value，则自动按 Hosts/TAB 映射解析（IP<TAB>主机名）
    if (looksLikeHosts || entries.isEmpty()) {
        for (QString line : lines) {
            if (line.endsWith(QLatin1Char('\r')))
                line.chop(1);
            QString ip;
            QStringList hosts;
            if (parseHostsLine(line, &ip, &hosts, nullptr, nullptr)) {
                for (const QString &h : hosts)
                    entries.append(ConfigKeyEntry{QStringLiteral("hosts"), h, ip});
            }
        }
    }
    return entries;
}

namespace internal {

BatchTemplateOptions parseBatchTemplateOptions(const QString &sectionOptions)
{
    BatchTemplateOptions opt;
    const QString s = sectionOptions.trimmed();
    if (s.isEmpty())
        return opt;

    bool plainIntOk = false;
    const int plainInt = s.toInt(&plainIntOk);
    if (plainIntOk) {
        opt.startIndex = plainInt;
        return opt;
    }

    for (const QString &part : s.split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
        const int eq = part.indexOf(QLatin1Char('='));
        if (eq <= 0)
            continue;
        const QString k = part.left(eq).trimmed().toLower();
        const QString vRaw = part.mid(eq + 1).trimmed();
        const QString v = vRaw.toLower();
        if (k == QStringLiteral("start") || k == QStringLiteral("index")) {
            bool ok = false;
            const int n = v.toInt(&ok);
            if (ok)
                opt.startIndex = n;
        } else if (k == QStringLiteral("mode")) {
            if (v == QStringLiteral("replace_keys") || v == QStringLiteral("replace_same_keys")) {
                opt.iniMerge = false;
                opt.replaceKeys = true;
            } else {
                opt.replaceKeys = false;
                opt.iniMerge = !(v == QStringLiteral("raw") || v == QStringLiteral("raw_block") || v == QStringLiteral("append"));
            }
        } else if (k == QStringLiteral("conflict") || k == QStringLiteral("seq")) {
            if (v == QStringLiteral("replace_all") || v == QStringLiteral("clear") || v == QStringLiteral("continue"))
                opt.conflict = (v == QStringLiteral("clear")) ? QStringLiteral("replace_all") : v;
            else
                opt.conflict = QStringLiteral("overwrite");
        } else if (k == QStringLiteral("pos") || k == QStringLiteral("place")) {
            if (v == QStringLiteral("top") || v == QStringLiteral("before") || v == QStringLiteral("replace_before"))
                opt.pos = v;
            else
                opt.pos = QStringLiteral("bottom");
        } else if (k == QStringLiteral("anchor") || k == QStringLiteral("before")) {
            QString a = vRaw;
            if (a.startsWith(QLatin1Char('[')) && a.endsWith(QLatin1Char(']')) && a.size() >= 2)
                a = a.mid(1, a.size() - 2).trimmed();
            opt.anchor = a;
        } else if (k == QStringLiteral("section") || k == QStringLiteral("in_section")) {
            QString sec = vRaw;
            if (sec.startsWith(QLatin1Char('[')) && sec.endsWith(QLatin1Char(']')) && sec.size() >= 2)
                sec = sec.mid(1, sec.size() - 2).trimmed();
            opt.scopeSection = sec;
        }
    }
    return opt;
}

QVector<QStringList> parseBatchTemplateItems(const QString &itemsSpec)
{
    QVector<QStringList> out;
    QString norm = itemsSpec;
    norm.replace(QStringLiteral("\\n"), QStringLiteral("\n"));
    norm.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    norm.replace(QLatin1Char('\r'), QLatin1Char('\n'));

    QStringList rawEntries;
    if (norm.contains(QLatin1Char('\n')) || norm.contains(QLatin1Char(';'))) {
        for (const QString &ln : norm.split(QRegularExpression(QStringLiteral("[\\n;]")), Qt::SkipEmptyParts)) {
            const QString t = ln.trimmed();
            if (!t.isEmpty())
                rawEntries.append(t);
        }
    } else {
        for (const QString &tok : norm.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const QString t = tok.trimmed();
            if (!t.isEmpty())
                rawEntries.append(t);
        }
    }

    for (const QString &entry : rawEntries) {
        QStringList cols;
        if (entry.contains(QLatin1Char('|'))) {
            for (const QString &c : entry.split(QLatin1Char('|')))
                cols.append(c.trimmed());
        } else if (entry.contains(QLatin1Char('\t'))) {
            for (const QString &c : entry.split(QLatin1Char('\t')))
                cols.append(c.trimmed());
        } else if (entry.contains(QLatin1Char(','))) {
            for (const QString &c : entry.split(QLatin1Char(',')))
                cols.append(c.trimmed());
        } else {
            cols.append(entry);
        }
        if (!cols.isEmpty() && !cols.first().isEmpty())
            out.append(cols);
    }
    return out;
}

QString expandBatchTemplateItemText(const QString &tpl, int seqIndex, const QStringList &cols)
{
    QString out = tpl;
    out.replace(QStringLiteral("\\n"), QStringLiteral("\n"));
    out.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    out.replace(QLatin1Char('\r'), QLatin1Char('\n'));

    // 支持 {INDEX:02} / {SEQ:03} 等补零格式
    static const QRegularExpression padRe(QStringLiteral(R"(\{(?:INDEX|SEQ):0?(\d+)\})"));
    QRegularExpressionMatchIterator it = padRe.globalMatch(out);
    QList<QRegularExpressionMatch> matches;
    while (it.hasNext())
        matches.append(it.next());
    for (int i = matches.size() - 1; i >= 0; --i) {
        const QRegularExpressionMatch &m = matches.at(i);
        const int width = qBound(1, m.captured(1).toInt(), 8);
        const QString num = QStringLiteral("%1").arg(seqIndex, width, 10, QLatin1Char('0'));
        out.replace(m.capturedStart(), m.capturedLength(), num);
    }

    const QString seqStr = QString::number(seqIndex);
    out.replace(QStringLiteral("{INDEX}"), seqStr);
    out.replace(QStringLiteral("{SEQ}"), seqStr);
    out.replace(QStringLiteral("{ITEM}"), cols.value(0));
    for (int c = 0; c < cols.size(); ++c)
        out.replace(QStringLiteral("{COL%1}").arg(c + 1), cols.at(c));
    return out;
}

} // namespace internal

namespace {

int findSectionHeaderLine(const QStringList &lines, const QString &secName)
{
    if (secName.isEmpty())
        return -1;
    int ciMatch = -1;
    for (int i = 0; i < lines.size(); ++i) {
        QString sec;
        if (parseIniSectionHeader(lines.at(i).trimmed(), &sec)) {
            if (sec == secName)
                return i;
            if (ciMatch < 0 && sec.compare(secName, Qt::CaseInsensitive) == 0)
                ciMatch = i;
        }
    }
    return ciMatch;
}

// 识别模板中所有包含“数字序号键（{INDEX}=... / {SEQ}=...）”的目标节名：
// 既包含静态共享索引节（如 [NODE__NO_NAME]），也包含按 A 列展开后的动态节（如 [{ITEM}] -> [like]）。
QStringList detectIndexSectionsForBatch(const QString &templateText, const QVector<QStringList> &items)
{
    QString norm = templateText;
    norm.replace(QStringLiteral("\\n"), QStringLiteral("\n"));
    norm.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    norm.replace(QLatin1Char('\r'), QLatin1Char('\n'));

    QStringList result;
    QString curTplSec;
    for (const QString &rawLn : norm.split(QLatin1Char('\n'))) {
        const QString t = rawLn.trimmed();
        if (t.isEmpty())
            continue;
        QString sec;
        if (parseIniSectionHeader(t, &sec)) {
            curTplSec = sec;
            continue;
        }
        // 判断该行是否以 {INDEX} 或 {SEQ} 作为键（例如 "{INDEX}=15000" 或 "{INDEX}={ITEM}"）
        const int eq = t.indexOf(QLatin1Char('='));
        const QString lhs = (eq > 0) ? t.left(eq).trimmed() : QString();
        const bool isIndexKeyLine = lhs.contains(QStringLiteral("{INDEX")) || lhs.contains(QStringLiteral("{SEQ"));
        if (!isIndexKeyLine || curTplSec.isEmpty())
            continue;

        const bool isDynamicSec = curTplSec.contains(QStringLiteral("{ITEM}"))
            || curTplSec.contains(QStringLiteral("{COL"));
        if (!isDynamicSec) {
            if (!result.contains(curTplSec))
                result.append(curTplSec);
        } else {
            for (const QStringList &cols : items) {
                const QString expSec = expandBatchTemplateItemText(curTplSec, 0, cols).trimmed();
                if (!expSec.isEmpty() && !result.contains(expSec))
                    result.append(expSec);
            }
        }
    }
    return result;
}

int maxNumericKeyInSection(const QStringList &lines, const QString &secName, bool *outFoundAny = nullptr)
{
    int maxVal = 0;
    bool foundAny = false;
    QString curSec;
    for (const QString &rawLn : lines) {
        const QString t = rawLn.trimmed();
        QString sec;
        if (parseIniSectionHeader(t, &sec)) {
            curSec = sec;
            continue;
        }
        if (curSec != secName)
            continue;
        QString k, v;
        if (parseKeyValueLine(rawLn, &k, &v, nullptr, nullptr)) {
            bool ok = false;
            const int n = k.trimmed().toInt(&ok);
            if (ok) {
                if (!foundAny || n > maxVal)
                    maxVal = n;
                foundAny = true;
            }
        }
    }
    if (outFoundAny)
        *outFoundAny = foundAny;
    return maxVal;
}

void removeNumericKeysInSection(QStringList *lines, const QString &secName)
{
    QString curSec;
    for (int i = 0; i < lines->size();) {
        const QString t = lines->at(i).trimmed();
        QString sec;
        if (parseIniSectionHeader(t, &sec)) {
            curSec = sec;
            ++i;
            continue;
        }
        if (curSec == secName) {
            QString k, v;
            if (parseKeyValueLine(lines->at(i), &k, &v, nullptr, nullptr)) {
                bool ok = false;
                k.trimmed().toInt(&ok);
                if (ok) {
                    lines->removeAt(i);
                    continue;
                }
            }
        }
        ++i;
    }
}

void upsertIniKeyInLines(QStringList *lines, const QString &secName,
                         const QString &key, const QString &val)
{
    const bool checkSec = !secName.isEmpty();
    QString curSec;
    int foundLine = -1;
    int secHeaderLine = -1;
    int secLastContentLine = -1;
    for (int i = 0; i < lines->size(); ++i) {
        const QString trimmed = lines->at(i).trimmed();
        QString sec;
        if (parseIniSectionHeader(trimmed, &sec)) {
            curSec = sec;
            if (checkSec && curSec == secName) {
                secHeaderLine = i;
                secLastContentLine = i;
            }
            continue;
        }
        if (checkSec && curSec == secName && !trimmed.isEmpty())
            secLastContentLine = i;
        if (checkSec && curSec != secName)
            continue;
        QString k, v, prefix, suffix;
        if (parseKeyValueLine(lines->at(i), &k, &v, &prefix, &suffix) && k == key) {
            foundLine = i;
            break;
        }
    }
    if (foundLine >= 0) {
        QString k, oldV, prefix, suffix;
        parseKeyValueLine(lines->at(foundLine), &k, &oldV, &prefix, &suffix);
        (*lines)[foundLine] = prefix + val + suffix;
        return;
    }
    const QString newLine = QStringLiteral("%1=%2").arg(key, val);
    if (checkSec) {
        if (secHeaderLine >= 0) {
            lines->insert(secLastContentLine + 1, newLine);
        } else {
            if (!lines->isEmpty() && !lines->last().trimmed().isEmpty())
                lines->append(QString());
            lines->append(QStringLiteral("[%1]").arg(secName));
            lines->append(newLine);
        }
    } else {
        lines->append(newLine);
    }
}

bool applyBatchTemplateToLines(QStringList *lines,
                               const QString &sectionOptions,
                               const QString &itemsSpec,
                               const QString &templateText,
                               int *outAppliedOps,
                               QString *outError)
{
    const QVector<QStringList> items = parseBatchTemplateItems(itemsSpec);
    if (items.isEmpty()) {
        if (outError)
            *outError = QStringLiteral("批量模板清单数据（A 列）不能为空");
        return false;
    }
    if (templateText.trimmed().isEmpty()) {
        if (outError)
            *outError = QStringLiteral("批量模板内容（B 列）不能为空");
        return false;
    }

    const BatchTemplateOptions opt = parseBatchTemplateOptions(sectionOptions);
    int effectiveStart = opt.startIndex;

    // 1. 若选择“放在指定 [节] 前面并清空该节之前的全部旧配置”，先移除 [anchor] 之前所有行
    if (opt.pos == QStringLiteral("replace_before") && !opt.anchor.isEmpty()) {
        const int anchorIdx = findSectionHeaderLine(*lines, opt.anchor);
        if (anchorIdx > 0)
            lines->erase(lines->begin(), lines->begin() + anchorIdx);
    }

    // 1.5 原位整组替换已有同名键行（如空白/TAB 或 = 分隔的多行 name tom / name jam / name tim）
    //     若显式指定 section=某节（或非 before 锚点 / 模板首行自带静态 [Section]），则严格限定在该节范围内替换，不误伤其他节同名键。
    if (opt.replaceKeys) {
        auto extractLeadingKey = [](const QString &line) -> QString {
            const QString t = line.trimmed();
            if (t.isEmpty() || t.startsWith(QLatin1Char('#')) || t.startsWith(QLatin1Char(';'))
                || (t.startsWith(QLatin1Char('[')) && t.endsWith(QLatin1Char(']')))) {
                return {};
            }
            int end = 0;
            while (end < t.size() && !t.at(end).isSpace() && t.at(end) != QLatin1Char('='))
                ++end;
            return t.left(end);
        };

        QString targetSection = opt.scopeSection.trimmed();
        if (targetSection.isEmpty() && !opt.anchor.isEmpty()
            && opt.pos != QStringLiteral("before") && opt.pos != QStringLiteral("replace_before")) {
            targetSection = opt.anchor.trimmed();
        }

        // 检查模板首行是否自带唯一静态 [Section] 头
        QString tplHeaderSection;
        {
            QString normTpl = templateText;
            normTpl.replace(QStringLiteral("\\n"), QStringLiteral("\n"));
            normTpl.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
            for (const QString &rawLn : normTpl.split(QLatin1Char('\n'))) {
                const QString t = rawLn.trimmed();
                if (t.isEmpty())
                    continue;
                QString sec;
                if (parseIniSectionHeader(t, &sec)
                    && !sec.contains(QStringLiteral("{ITEM}"))
                    && !sec.contains(QStringLiteral("{COL"))) {
                    tplHeaderSection = sec;
                }
                break;
            }
        }
        if (targetSection.isEmpty() && !tplHeaderSection.isEmpty())
            targetSection = tplHeaderSection;

        QStringList generatedLines;
        QSet<QString> targetKeys;
        for (int idx = 0; idx < items.size(); ++idx) {
            const int seq = effectiveStart + idx;
            const QString expanded = expandBatchTemplateItemText(templateText, seq, items.at(idx));
            const QStringList blockLines = expanded.split(QLatin1Char('\n'));
            for (const QString &bl : blockLines) {
                const QString trimmed = bl.trimmed();
                if (trimmed.isEmpty() && blockLines.size() > 1)
                    continue;
                QString sec;
                if (!targetSection.isEmpty() && parseIniSectionHeader(trimmed, &sec)
                    && sec.compare(targetSection, Qt::CaseInsensitive) == 0) {
                    // 按节范围替换时忽略每轮重复展开的同名 [Section] 头
                    continue;
                }
                generatedLines.append(bl);
                const QString lk = extractLeadingKey(bl);
                if (!lk.isEmpty())
                    targetKeys.insert(lk);
            }
        }

        if (!targetSection.isEmpty()) {
            const int secHeaderIdx = findSectionHeaderLine(*lines, targetSection);
            if (secHeaderIdx >= 0) {
                int secEndIdx = lines->size();
                for (int i = secHeaderIdx + 1; i < lines->size(); ++i) {
                    QString nextSec;
                    if (parseIniSectionHeader(lines->at(i).trimmed(), &nextSec)) {
                        secEndIdx = i;
                        break;
                    }
                }
                int firstMatchIdx = -1;
                QStringList keptSectionBody;
                for (int i = secHeaderIdx + 1; i < secEndIdx; ++i) {
                    const QString lk = extractLeadingKey(lines->at(i));
                    if (!lk.isEmpty() && targetKeys.contains(lk)) {
                        if (firstMatchIdx < 0)
                            firstMatchIdx = secHeaderIdx + 1 + keptSectionBody.size();
                        continue;
                    }
                    keptSectionBody.append(lines->at(i));
                }
                // 用过滤后的节体替换原 [secHeaderIdx + 1, secEndIdx)
                lines->erase(lines->begin() + secHeaderIdx + 1, lines->begin() + secEndIdx);
                for (int i = 0; i < keptSectionBody.size(); ++i)
                    lines->insert(secHeaderIdx + 1 + i, keptSectionBody.at(i));

                int insertAt = firstMatchIdx;
                if (insertAt < 0) {
                    insertAt = secHeaderIdx + 1 + keptSectionBody.size();
                    while (insertAt > secHeaderIdx + 1 && lines->at(insertAt - 1).trimmed().isEmpty())
                        --insertAt;
                }
                for (int i = 0; i < generatedLines.size(); ++i)
                    lines->insert(insertAt + i, generatedLines.at(i));
            } else {
                if (!lines->isEmpty() && !lines->last().trimmed().isEmpty())
                    lines->append(QString());
                lines->append(QStringLiteral("[%1]").arg(targetSection));
                for (const QString &gl : generatedLines)
                    lines->append(gl);
            }
            if (outAppliedOps)
                *outAppliedOps = generatedLines.size();
            return true;
        }

        int firstMatchIdx = -1;
        if (!targetKeys.isEmpty()) {
            QStringList kept;
            kept.reserve(lines->size());
            for (int i = 0; i < lines->size(); ++i) {
                const QString lk = extractLeadingKey(lines->at(i));
                if (!lk.isEmpty() && targetKeys.contains(lk)) {
                    if (firstMatchIdx < 0)
                        firstMatchIdx = kept.size();
                    continue;
                }
                kept.append(lines->at(i));
            }
            *lines = kept;
        }

        int insertAt = firstMatchIdx;
        if (insertAt < 0) {
            if (opt.pos == QStringLiteral("top")) {
                insertAt = 0;
            } else if ((opt.pos == QStringLiteral("before") || opt.pos == QStringLiteral("replace_before"))
                       && !opt.anchor.isEmpty()) {
                const int anchorIdx = findSectionHeaderLine(*lines, opt.anchor);
                insertAt = (anchorIdx >= 0) ? anchorIdx : lines->size();
            } else {
                insertAt = lines->size();
            }
        }
        for (int i = 0; i < generatedLines.size(); ++i)
            lines->insert(insertAt + i, generatedLines.at(i));

        if (outAppliedOps)
            *outAppliedOps = generatedLines.size();
        return true;
    }

    // 2. 处理目标索引节（支持 [NODE__NO_NAME] 等静态节及 [{ITEM}] 展开后的动态节）中已有的数字序号：
    //    无论 INI 按节合并还是纯文本块模式，均支持清空原有序号重排或顺着已有最大序号向下排
    const QStringList indexSections = detectIndexSectionsForBatch(templateText, items);
    if (!indexSections.isEmpty()) {
        if (opt.conflict == QStringLiteral("replace_all")) {
            for (const QString &sec : indexSections)
                removeNumericKeysInSection(lines, sec);
        } else if (opt.conflict == QStringLiteral("continue")) {
            int maxExisting = effectiveStart - 1;
            bool anyFound = false;
            for (const QString &sec : indexSections) {
                bool f = false;
                const int m = maxNumericKeyInSection(*lines, sec, &f);
                if (f && (!anyFound || m > maxExisting)) {
                    maxExisting = m;
                    anyFound = true;
                }
            }
            if (anyFound && maxExisting + 1 > effectiveStart)
                effectiveStart = maxExisting + 1;
        }
    }

    // 记录需要按位置（置顶 / 指定 [anchor] 前）成批插入的动态新节（如 [name_a]、[name_b]）
    const bool customPlacement = (opt.pos == QStringLiteral("top")
                                  || opt.pos == QStringLiteral("before")
                                  || opt.pos == QStringLiteral("replace_before"));
    QStringList deferredNewItemBlocks;

    // 解析模板原始行，用于判断当前节是否为动态节点（节名含 {ITEM}/{COL）
    QString normTpl = templateText;
    normTpl.replace(QStringLiteral("\\n"), QStringLiteral("\n"));
    normTpl.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    normTpl.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    const QStringList rawTplLines = normTpl.split(QLatin1Char('\n'));

    int applied = 0;
    for (int idx = 0; idx < items.size(); ++idx) {
        const int seq = effectiveStart + idx;
        const QString expanded = expandBatchTemplateItemText(templateText, seq, items.at(idx));
        const QStringList blockLines = expanded.split(QLatin1Char('\n'));

        if (opt.iniMerge) {
            QString curSec;
            bool curSecIsDynamic = false;
            QStringList curDeferredSecLines;
            bool deferCurrentSec = false;

            auto flushDeferredSec = [&]() {
                if (!curDeferredSecLines.isEmpty()) {
                    if (!deferredNewItemBlocks.isEmpty())
                        deferredNewItemBlocks.append(QString());
                    deferredNewItemBlocks.append(curDeferredSecLines);
                    curDeferredSecLines.clear();
                }
                deferCurrentSec = false;
            };

            for (int li = 0; li < blockLines.size(); ++li) {
                const QString &rawLn = blockLines.at(li);
                const QString tplLn = (li < rawTplLines.size()) ? rawTplLines.at(li).trimmed() : QString();
                const QString t = rawLn.trimmed();
                if (t.isEmpty())
                    continue;
                QString sec;
                if (parseIniSectionHeader(t, &sec)) {
                    flushDeferredSec();
                    curSec = sec;
                    curSecIsDynamic = tplLn.contains(QStringLiteral("{ITEM}"))
                        || tplLn.contains(QStringLiteral("{COL"));
                    if (customPlacement && curSecIsDynamic && findSectionHeaderLine(*lines, curSec) < 0) {
                        deferCurrentSec = true;
                        curDeferredSecLines.append(QStringLiteral("[%1]").arg(curSec));
                    }
                    continue;
                }
                if (t.startsWith(QLatin1Char('#')) || t.startsWith(QLatin1Char(';'))) {
                    if (deferCurrentSec) {
                        curDeferredSecLines.append(rawLn);
                    } else if (!lines->contains(rawLn)) {
                        lines->append(rawLn);
                    }
                    ++applied;
                    continue;
                }
                QString k, v;
                if (parseKeyValueLine(rawLn, &k, &v, nullptr, nullptr)) {
                    if (deferCurrentSec) {
                        curDeferredSecLines.append(QStringLiteral("%1=%2").arg(k, v));
                    } else {
                        upsertIniKeyInLines(lines, curSec, k, v);
                    }
                    ++applied;
                } else {
                    if (deferCurrentSec)
                        curDeferredSecLines.append(rawLn);
                    else
                        lines->append(rawLn);
                    ++applied;
                }
            }
            flushDeferredSec();
        } else {
            const QString joinedAll = lines->join(QLatin1Char('\n'));
            if (!joinedAll.contains(expanded.trimmed())) {
                if (customPlacement) {
                    if (!deferredNewItemBlocks.isEmpty())
                        deferredNewItemBlocks.append(QString());
                    deferredNewItemBlocks.append(blockLines);
                } else {
                    if (!lines->isEmpty() && !lines->last().trimmed().isEmpty())
                        lines->append(QString());
                    for (const QString &rawLn : blockLines)
                        lines->append(rawLn);
                }
                ++applied;
            }
        }
    }

    // 3. 将需要置顶或插入到 [anchor] 前的新节成批写入准确位置
    if (!deferredNewItemBlocks.isEmpty()) {
        int insertAt = 0;
        if (opt.pos == QStringLiteral("before") || opt.pos == QStringLiteral("replace_before")) {
            const int anchorIdx = findSectionHeaderLine(*lines, opt.anchor);
            insertAt = (anchorIdx >= 0) ? anchorIdx : 0;
        } else if (opt.pos == QStringLiteral("top")) {
            insertAt = 0;
        }
        // 在插入块与后续原有内容之间补 1 个空行，保持 INI 整洁
        QStringList toInsert = deferredNewItemBlocks;
        if (insertAt < lines->size() && !lines->at(insertAt).trimmed().isEmpty())
            toInsert.append(QString());
        if (insertAt > 0 && !lines->at(insertAt - 1).trimmed().isEmpty())
            toInsert.prepend(QString());
        for (int i = 0; i < toInsert.size(); ++i)
            lines->insert(insertAt + i, toInsert.at(i));
    }

    if (outAppliedOps)
        *outAppliedOps = applied;
    return true;
}


} // namespace

QString renderBatchTemplatePreview(const QString &sectionOptions,
                                   const QString &itemsSpec,
                                   const QString &templateText,
                                   const QString &lastExtractDir,
                                   const QVector<PlanVariable> &planVars)
{
    const QString expSec = expandPlanVariables(sectionOptions, lastExtractDir, planVars);
    const QString expItems = expandPlanVariables(itemsSpec, lastExtractDir, planVars);
    const QString expTpl = expandPlanVariables(templateText, lastExtractDir, planVars);
    QStringList lines;
    QString err;
    if (!applyBatchTemplateToLines(&lines, expSec, expItems, expTpl, nullptr, &err))
        return QStringLiteral("（%1）").arg(err);
    return lines.join(QLatin1Char('\n'));
}

ConfigPreviewResult previewConfigModification(const QString &targetFilePath,
                                              const QVector<ConfigModifyRule> &rules,
                                              const QString &lastExtractDir,
                                              const QVector<PlanVariable> &planVars,
                                              const QString &runAsUser,
                                              const QString &runAsPassword,
                                              const QString &encoding)
{
    ConfigPreviewResult res;
    const QString resolvedPath = resolveStepPath(targetFilePath, lastExtractDir, planVars);
    QString rawText;
    if (!readFileTextMaybePrivileged(resolvedPath, runAsUser, runAsPassword, &rawText, &res.error,
                                     encoding, &res.beforeBytes, &res.detectedEncoding)) {
        return res;
    }
    res.beforeText = rawText;

    const QString lineEnding = rawText.contains(QStringLiteral("\r\n"))
        ? QStringLiteral("\r\n")
        : QStringLiteral("\n");
    const bool hadTrailingNewline = rawText.endsWith(QLatin1Char('\n'));

    QString workText = rawText;
    workText.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    QStringList lines = workText.split(QLatin1Char('\n'));
    if (hadTrailingNewline && !lines.isEmpty() && lines.last().isEmpty())
        lines.removeLast();

    for (int ri = 0; ri < rules.size(); ++ri) {
        const ConfigModifyRule &rule = rules.at(ri);
        if (!rule.enabled)
            continue;
        const QString expandedVal = expandPlanVariables(rule.value, lastExtractDir, planVars);
        const QString expandedSec = expandPlanVariables(rule.section.trimmed(), lastExtractDir, planVars);
        const QString expandedKey = expandPlanVariables(rule.key.trimmed(), lastExtractDir, planVars);
        const QString expandedComment = formatCommentLine(expandPlanVariables(rule.comment, lastExtractDir, planVars));

        // 批量模板生成（按清单数据 + 顺序自增序号展开，支持 INI 按节合并写入或纯文本块追加）
        if (rule.format == ConfigFileFormat::BatchTemplate) {
            if (!expandedComment.isEmpty()
                && (lines.isEmpty() || lines.last().trimmed() != expandedComment)) {
                lines.append(expandedComment);
            }
            int ops = 0;
            QString bErr;
            if (!applyBatchTemplateToLines(&lines, expandedSec, expandedKey, expandedVal, &ops, &bErr)) {
                res.error = QStringLiteral("规则 #%1 %2").arg(ri + 1).arg(bErr);
                return res;
            }
            res.appliedRuleCount += qMax(1, ops);
            const QVector<QStringList> items = parseBatchTemplateItems(expandedKey);
            res.changeDetails.append(QStringLiteral("批量模板生成：共展开 %1 项（写入 %2 行/项）")
                                         .arg(items.size())
                                         .arg(ops));
            continue;
        }

        // 多层级 XML 节点 / 属性修改（支持 XPath 风格路径、属性条件 [id="x"]、序号 [2]、节点文本与 @属性、注释节点）
        if (rule.format == ConfigFileFormat::Xml) {
            QString curXmlText = lines.join(QLatin1Char('\n'));
            XmlDocumentInfo doc;
            if (!parseXmlDocument(curXmlText, &doc, &res.error))
                return res;

            QVector<XmlPathSegment> segs;
            if (!parseXmlPathSegments(expandedSec, &segs, &res.error))
                return res;

            if (rule.action == ConfigModifyAction::InsertComment) {
                const QString cText = expandedVal.trimmed();
                if (cText.isEmpty()) {
                    res.error = QStringLiteral("规则 #%1 XML 注释内容不能为空").arg(ri + 1);
                    return res;
                }
                XmlDomNode *targetParent = segs.isEmpty() ? &doc.root : findOrCreateXmlNode(&doc.root, segs, true);
                bool existsAlready = false;
                for (const XmlDomNode &ch : targetParent->children) {
                    if (ch.kind == XmlDomNode::Kind::Comment && ch.text.trimmed() == cText) {
                        existsAlready = true;
                        break;
                    }
                }
                if (!existsAlready) {
                    XmlDomNode cm;
                    cm.kind = XmlDomNode::Kind::Comment;
                    cm.text = QLatin1Char(' ') + cText + QLatin1Char(' ');
                    targetParent->children.append(cm);
                    ++res.appliedRuleCount;
                    res.changeDetails.append(QStringLiteral("XML 插入注释：<!-- %1 -->").arg(cText));
                }
            } else {
                if (segs.isEmpty()) {
                    res.error = QStringLiteral("规则 #%1 XML 节点路径不能为空（例如 Server/Service/Connector）").arg(ri + 1);
                    return res;
                }
                const QString attrName = normalizeXmlAttrName(expandedKey);
                XmlDomNode *parentNode = nullptr;
                int childIdx = -1;
                const bool createIfMissing = (rule.action == ConfigModifyAction::SetOrAdd);
                XmlDomNode *node = findOrCreateXmlNode(&doc.root, segs, createIfMissing, &parentNode, &childIdx);

                if (rule.action == ConfigModifyAction::DeleteKey) {
                    if (node) {
                        if (!attrName.isEmpty()) {
                            if (node->removeAttr(attrName)) {
                                ++res.appliedRuleCount;
                                res.changeDetails.append(QStringLiteral("XML 删除属性：%1/@%2").arg(expandedSec, attrName));
                            }
                        } else if (parentNode && childIdx >= 0 && childIdx < parentNode->children.size()) {
                            parentNode->children.removeAt(childIdx);
                            ++res.appliedRuleCount;
                            res.changeDetails.append(QStringLiteral("XML 删除节点：%1").arg(expandedSec));
                        }
                    }
                } else if (!node) {
                    res.error = QStringLiteral("规则 #%1 未找到 XML 节点（仅修改模式）：%2").arg(ri + 1).arg(expandedSec);
                    return res;
                } else {
                    // 可选在目标节点上方插入 XML 注释 <!-- ... -->
                    const QString rawCmt = expandPlanVariables(rule.comment, lastExtractDir, planVars).trimmed();
                    if (!rawCmt.isEmpty() && parentNode && childIdx >= 0) {
                        const bool prevSame = (childIdx > 0
                                               && parentNode->children.at(childIdx - 1).kind == XmlDomNode::Kind::Comment
                                               && parentNode->children.at(childIdx - 1).text.trimmed() == rawCmt);
                        if (!prevSame) {
                            XmlDomNode cm;
                            cm.kind = XmlDomNode::Kind::Comment;
                            cm.text = QLatin1Char(' ') + rawCmt + QLatin1Char(' ');
                            parentNode->children.insert(childIdx, cm);
                            node = &parentNode->children[childIdx + 1];
                        }
                    }
                    if (!attrName.isEmpty()) {
                        bool existed = false;
                        const QString oldVal = node->attrValue(attrName, &existed);
                        if (!existed && rule.action == ConfigModifyAction::UpdateOnly) {
                            res.error = QStringLiteral("规则 #%1 XML 节点 %2 不存在属性 @%3（仅修改模式）")
                                            .arg(ri + 1).arg(expandedSec, attrName);
                            return res;
                        }
                        node->setAttr(attrName, expandedVal);
                        ++res.appliedRuleCount;
                        res.changeDetails.append(QStringLiteral("XML %1 %2/@%3：%4 → %5")
                                                     .arg(existed ? QStringLiteral("修改") : QStringLiteral("新增"),
                                                          expandedSec, attrName,
                                                          existed ? oldVal : QStringLiteral("<无>"), expandedVal));
                    } else {
                        const QString oldVal = node->leafText();
                        node->setLeafText(expandedVal);
                        ++res.appliedRuleCount;
                        res.changeDetails.append(QStringLiteral("XML 修改 %1：%2 → %3")
                                                     .arg(expandedSec, oldVal.isEmpty() ? QStringLiteral("<空>") : oldVal, expandedVal));
                    }
                }
            }

            QString updatedXml = serializeXmlDocument(doc, QStringLiteral("\n"));
            if (updatedXml.endsWith(QLatin1Char('\n')))
                updatedXml.chop(1);
            lines = updatedXml.split(QLatin1Char('\n'));
            continue;
        }

        // 独立注释行插入（幂等不重复插入；INI 格式可指定插入到对应 [Section] 下方）
        if (rule.action == ConfigModifyAction::InsertComment) {
            const QString cLine = formatCommentLine(expandedVal);
            if (cLine.isEmpty()) {
                res.error = QStringLiteral("规则 #%1 注释内容不能为空").arg(ri + 1);
                return res;
            }
            bool existsAlready = false;
            for (const QString &ln : lines) {
                if (ln.trimmed() == cLine) {
                    existsAlready = true;
                    break;
                }
            }
            if (!existsAlready) {
                if (rule.format == ConfigFileFormat::Ini && !expandedSec.isEmpty()) {
                    int secHeaderLine = -1;
                    int secLastContentLine = -1;
                    QString curSec;
                    for (int i = 0; i < lines.size(); ++i) {
                        QString sec;
                        if (parseIniSectionHeader(lines.at(i).trimmed(), &sec)) {
                            curSec = sec;
                            if (curSec == expandedSec) {
                                secHeaderLine = i;
                                secLastContentLine = i;
                            }
                            continue;
                        }
                        if (curSec == expandedSec && !lines.at(i).trimmed().isEmpty())
                            secLastContentLine = i;
                    }
                    if (secHeaderLine >= 0) {
                        lines.insert(secLastContentLine + 1, cLine);
                    } else {
                        if (!lines.isEmpty() && !lines.last().trimmed().isEmpty())
                            lines.append(QString());
                        lines.append(QStringLiteral("[%1]").arg(expandedSec));
                        lines.append(cLine);
                    }
                } else {
                    lines.append(cLine);
                }
                ++res.appliedRuleCount;
                res.changeDetails.append(QStringLiteral("插入注释行：%1").arg(cLine));
            }
            continue;
        }

        // /etc/hosts 及同类 TAB/空白分隔映射（左侧 IP + TAB + 右侧主机名）
        if (rule.format == ConfigFileFormat::HostsMapping) {
            if (expandedKey.isEmpty()) {
                res.error = QStringLiteral("规则 #%1 主机名不能为空").arg(ri + 1);
                return res;
            }
            if (rule.action != ConfigModifyAction::DeleteKey && expandedVal.isEmpty()) {
                res.error = QStringLiteral("规则 #%1 IP 地址不能为空").arg(ri + 1);
                return res;
            }
            const QString sep = (rule.section == QStringLiteral(" ")) ? QStringLiteral(" ") : QStringLiteral("\t");
            int foundLine = -1;
            QString foundIp;
            QStringList foundHosts;
            QString foundSep;
            QString foundComment;
            for (int i = 0; i < lines.size(); ++i) {
                QString ip, sp, cmt;
                QStringList hosts;
                if (parseHostsLine(lines.at(i), &ip, &hosts, &sp, &cmt) && hosts.contains(expandedKey)) {
                    foundLine = i;
                    foundIp = ip;
                    foundHosts = hosts;
                    foundSep = sp;
                    foundComment = cmt;
                    break;
                }
            }
            if (rule.action == ConfigModifyAction::DeleteKey) {
                if (foundLine >= 0) {
                    foundHosts.removeAll(expandedKey);
                    if (foundHosts.isEmpty()) {
                        lines.removeAt(foundLine);
                    } else {
                        const QString tail = foundComment.isEmpty() ? QString() : (QStringLiteral(" ") + foundComment.trimmed());
                        lines[foundLine] = foundIp + (foundSep.isEmpty() ? sep : foundSep) + foundHosts.join(QLatin1Char(' ')) + tail;
                    }
                    ++res.appliedRuleCount;
                    res.changeDetails.append(QStringLiteral("删除 hosts 映射：%1").arg(expandedKey));
                }
            } else if (foundLine >= 0) {
                const QString tail = foundComment.isEmpty() ? QString() : (QStringLiteral(" ") + foundComment.trimmed());
                lines[foundLine] = expandedVal + (foundSep.isEmpty() ? sep : foundSep) + foundHosts.join(QLatin1Char(' ')) + tail;
                if (!expandedComment.isEmpty()
                    && (foundLine == 0 || lines.at(foundLine - 1).trimmed() != expandedComment)) {
                    lines.insert(foundLine, expandedComment);
                }
                ++res.appliedRuleCount;
                res.changeDetails.append(QStringLiteral("修改 hosts：%1 (%2 → %3)").arg(expandedKey, foundIp, expandedVal));
            } else if (rule.action == ConfigModifyAction::UpdateOnly) {
                res.error = QStringLiteral("规则 #%1 hosts 中未找到主机名（仅修改模式）：%2").arg(ri + 1).arg(expandedKey);
                return res;
            } else {
                if (!expandedComment.isEmpty()
                    && (lines.isEmpty() || lines.last().trimmed() != expandedComment)) {
                    lines.append(expandedComment);
                }
                lines.append(expandedVal + sep + expandedKey);
                ++res.appliedRuleCount;
                res.changeDetails.append(QStringLiteral("新增 hosts：%1<TAB>%2").arg(expandedVal, expandedKey));
            }
            continue;
        }

        if (rule.format == ConfigFileFormat::Ini || rule.format == ConfigFileFormat::KeyValue) {
            if (expandedKey.isEmpty()) {
                res.error = QStringLiteral("规则 #%1 键名不能为空").arg(ri + 1);
                return res;
            }
            const bool checkSection = (rule.format == ConfigFileFormat::Ini && !expandedSec.isEmpty());
            QString curSec;
            int foundLine = -1;
            int secHeaderLine = -1;
            int secLastContentLine = -1;
            for (int i = 0; i < lines.size(); ++i) {
                const QString trimmed = lines.at(i).trimmed();
                QString sec;
                if (rule.format == ConfigFileFormat::Ini && parseIniSectionHeader(trimmed, &sec)) {
                    curSec = sec;
                    if (checkSection && curSec == expandedSec) {
                        secHeaderLine = i;
                        secLastContentLine = i;
                    }
                    continue;
                }
                if (checkSection && curSec == expandedSec && !trimmed.isEmpty())
                    secLastContentLine = i;
                if (checkSection && curSec != expandedSec)
                    continue;
                QString k, v, prefix, suffix;
                if (parseKeyValueLine(lines.at(i), &k, &v, &prefix, &suffix) && k == expandedKey) {
                    foundLine = i;
                    break;
                }
            }

            if (rule.action == ConfigModifyAction::DeleteKey) {
                if (foundLine >= 0) {
                    lines.removeAt(foundLine);
                    ++res.appliedRuleCount;
                    res.changeDetails.append(QStringLiteral("删除 %1%2")
                                                 .arg(checkSection ? QStringLiteral("[%1] ").arg(expandedSec) : QString(),
                                                      expandedKey));
                }
            } else if (foundLine >= 0) {
                QString k, oldV, prefix, suffix;
                parseKeyValueLine(lines.at(foundLine), &k, &oldV, &prefix, &suffix);
                lines[foundLine] = prefix + expandedVal + suffix;
                if (!expandedComment.isEmpty()
                    && (foundLine == 0 || lines.at(foundLine - 1).trimmed() != expandedComment)) {
                    lines.insert(foundLine, expandedComment);
                }
                ++res.appliedRuleCount;
                res.changeDetails.append(QStringLiteral("修改 %1%2：%3 → %4")
                                             .arg(checkSection ? QStringLiteral("[%1] ").arg(expandedSec) : QString(),
                                                  expandedKey, oldV, expandedVal));
            } else if (rule.action == ConfigModifyAction::UpdateOnly) {
                res.error = QStringLiteral("规则 #%1 目标项不存在（仅修改模式）：%2%3")
                                .arg(ri + 1)
                                .arg(checkSection ? QStringLiteral("[%1] ").arg(expandedSec) : QString(), expandedKey);
                return res;
            } else {
                // SetOrAdd：不存在则新增（默认紧密格式 key=value，避免破坏 .conf/.env 等配置解析）
                const QString newLine = QStringLiteral("%1=%2").arg(expandedKey, expandedVal);
                if (checkSection) {
                    if (secHeaderLine >= 0) {
                        int insertPos = secLastContentLine + 1;
                        if (!expandedComment.isEmpty()
                            && (insertPos == 0 || lines.at(insertPos - 1).trimmed() != expandedComment)) {
                            lines.insert(insertPos++, expandedComment);
                        }
                        lines.insert(insertPos, newLine);
                    } else {
                        if (!lines.isEmpty() && !lines.last().trimmed().isEmpty())
                            lines.append(QString());
                        lines.append(QStringLiteral("[%1]").arg(expandedSec));
                        if (!expandedComment.isEmpty())
                            lines.append(expandedComment);
                        lines.append(newLine);
                    }
                } else {
                    if (!expandedComment.isEmpty()
                        && (lines.isEmpty() || lines.last().trimmed() != expandedComment)) {
                        lines.append(expandedComment);
                    }
                    lines.append(newLine);
                }
                ++res.appliedRuleCount;
                res.changeDetails.append(QStringLiteral("新增 %1%2=%3")
                                             .arg(checkSection ? QStringLiteral("[%1] ").arg(expandedSec) : QString(),
                                                  expandedKey, expandedVal));
            }
        } else if (rule.format == ConfigFileFormat::TextReplace) {
            if (expandedSec.isEmpty()) {
                res.error = QStringLiteral("规则 #%1 文本查找内容不能为空").arg(ri + 1);
                return res;
            }
            QString joined = lines.join(QLatin1Char('\n'));
            const int cnt = joined.count(expandedSec);
            if (cnt == 0 && rule.action == ConfigModifyAction::UpdateOnly) {
                res.error = QStringLiteral("规则 #%1 未找到待替换文本：%2").arg(ri + 1).arg(expandedSec);
                return res;
            }
            if (cnt > 0) {
                const QString rep = (rule.action == ConfigModifyAction::DeleteKey) ? QString() : expandedVal;
                joined.replace(expandedSec, rep);
                lines = joined.split(QLatin1Char('\n'));
                ++res.appliedRuleCount;
                res.changeDetails.append(QStringLiteral("文本替换 %1 处：%2 → %3")
                                             .arg(cnt).arg(expandedSec, rep));
            }
        } else if (rule.format == ConfigFileFormat::RegexReplace) {
            if (expandedSec.isEmpty()) {
                res.error = QStringLiteral("规则 #%1 正则表达式不能为空").arg(ri + 1);
                return res;
            }
            const QRegularExpression re(expandedSec);
            if (!re.isValid()) {
                res.error = QStringLiteral("规则 #%1 正则语法无效：%2").arg(ri + 1).arg(re.errorString());
                return res;
            }
            QString joined = lines.join(QLatin1Char('\n'));
            const bool matched = re.match(joined).hasMatch();
            if (!matched && rule.action == ConfigModifyAction::UpdateOnly) {
                res.error = QStringLiteral("规则 #%1 正则未匹配到内容：%2").arg(ri + 1).arg(expandedSec);
                return res;
            }
            if (matched) {
                const QString rep = (rule.action == ConfigModifyAction::DeleteKey) ? QString() : expandedVal;
                joined.replace(re, rep);
                lines = joined.split(QLatin1Char('\n'));
                ++res.appliedRuleCount;
                res.changeDetails.append(QStringLiteral("正则替换：%1 → %2").arg(expandedSec, rep));
            }
        }
    }

    res.afterText = lines.join(lineEnding);
    if (hadTrailingNewline)
        res.afterText.append(lineEnding);
    const QString writeEnc = encoding.trimmed().isEmpty() ? res.detectedEncoding : encoding.trimmed();
    res.afterBytes = encodeTextWithEncoding(res.afterText, writeEnc);
    res.ok = true;
    return res;
}

} // namespace dep
} // namespace tw
