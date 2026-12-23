#include "Images.h"

#include <QDir>
#include <QFileInfo>
#include <QUrl>

namespace Images {
namespace {

bool insideWorkspace(const QString &root, const QString &canonicalPath) {
    if (root.isEmpty() || canonicalPath.isEmpty())
        return false;
    const QString relative = QDir(root).relativeFilePath(canonicalPath);
    return QDir::isRelativePath(relative) && relative != ".." && !relative.startsWith("../");
}

} // namespace

std::optional<Reference> parse(const QString &line) {
    const QStringView text = QStringView(line).trimmed();
    if (!text.startsWith(u"![") || !text.endsWith(u')') || text.size() > 16384)
        return std::nullopt;

    // Record unescaped pipes while removing Markdown escapes from the alt text.
    Reference ref;
    qsizetype lastPipe = -1, previousPipe = -1;
    qsizetype i = 2;
    for (; i < text.size() && text[i] != ']'; ++i) {
        if (text[i] == '|') {
            previousPipe = lastPipe;
            lastPipe = ref.alt.size();
        }
        if (text[i] == '\\' && i + 1 < text.size() && QStringView(u"\\[]|").contains(text[i + 1]))
            ++i;
        ref.alt += text[i];
    }
    if (i + 2 >= text.size() || text[i + 1] != '(')
        return std::nullopt;

    auto target = text.sliced(i + 2, text.size() - i - 3).trimmed();
    if (target.startsWith(u'<') && target.endsWith(u'>'))
        target = target.sliced(1, target.size() - 2);
    if (target.isEmpty() || target.contains(u"](") || target.contains(u'\n'))
        return std::nullopt;
    ref.url = target.toString();

    if (lastPipe >= 0) {
        const auto alignment = QStringView(ref.alt).sliced(lastPipe + 1);
        if (alignment == u"right" || alignment == u"center" || alignment == u"left") {
            if (alignment == u"right")
                ref.alignment = Qt::AlignRight;
            else if (alignment == u"center")
                ref.alignment = Qt::AlignHCenter;
            ref.alt.truncate(lastPipe);
            lastPipe = previousPipe;
        }
    }
    if (lastPipe >= 0) {
        bool ok = false;
        const int width = QStringView(ref.alt).sliced(lastPipe + 1).toInt(&ok);
        if (ok && width >= 0 && width <= 65535) {
            ref.width = width;
            ref.alt.truncate(lastPipe);
        }
    }
    return ref;
}

QString serialize(const Reference &ref) {
    QString text = "![";
    for (const QChar ch : ref.alt) {
        if (QStringView(u"\\[]|").contains(ch))
            text += '\\';
        text += ch;
    }
    if (ref.width > 0 || ref.alignment != Qt::AlignLeft) {
        text += '|' + QString::number(qBound(0, ref.width, 65535));
        if (ref.alignment.testFlag(Qt::AlignHCenter))
            text += "|center";
        else if (ref.alignment.testFlag(Qt::AlignRight))
            text += "|right";
        else
            text += "|left";
    }
    return text + "](" + ref.url + ')';
}

QString resolve(const QString &root, const QString &note, const QString &url) {
    const QString path = QUrl::fromPercentEncoding(url.toUtf8());
    if (path.isEmpty() || path.contains(QChar::Null) || path.contains(':') ||
        path.contains('\\') || !QDir::isRelativePath(path))
        return {};

    const QString workspace = QFileInfo(root).canonicalFilePath();
    const QString parent = QFileInfo(note).absoluteDir().canonicalPath();
    if (!insideWorkspace(workspace, parent))
        return {};
    const QString destination = QDir::cleanPath(QDir(parent).filePath(path));
    if (!insideWorkspace(workspace, destination))
        return {};
    const QFileInfo file(destination);
    const QString canonical = file.canonicalFilePath();
    return insideWorkspace(workspace, canonical) && file.isFile() ? canonical : QString();
}

} // namespace Images
