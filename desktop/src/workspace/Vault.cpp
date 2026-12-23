#include "Vault.h"
#include "search/Search.h"
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>

namespace {
bool backupFolder(QStringView name) { return name.compare(u"_backups", Qt::CaseInsensitive) == 0; }
} // namespace

namespace Vault {
QString relative(const QString &root, const QString &path) { return QDir(root).relativeFilePath(path); }

QString title(const QString &path) { return QFileInfo(path).completeBaseName(); }

bool isMarkdown(const QString &path) {
    const auto ext = QFileInfo(path).suffix().toLower();
    return ext == "md" || ext == "markdown";
}

bool isBackupPath(const QString &root, const QString &absolutePath) {
    if (absolutePath.isEmpty())
        return false;
    auto reserved = [](const QString &workspace, const QString &path) {
        if (!workspace.isEmpty())
            return backupFolder(relative(workspace, path).section('/', 0, 0));
        for (const auto part : QStringView(path).tokenize(u'/'))
            if (backupFolder(part))
                return true;
        return false;
    };

    const auto path = QDir::cleanPath(QFileInfo(absolutePath).absoluteFilePath());
    if (reserved(root, path))
        return true;
    // A real note or its containing folder can point into the backup tree.
    // Resolve the parent too when checking a not-yet-created destination.
    const QFileInfo entry(path);
    auto target = entry.canonicalFilePath();
    if (target.isEmpty())
        target = QFileInfo(entry.absolutePath()).canonicalFilePath();
    if (target.isEmpty() || target == path)
        return false;
    return reserved(root.isEmpty() ? root : QFileInfo(root).canonicalFilePath(), target);
}

bool validName(const QString &name) {
    static const QRegularExpression invalid(
        R"([\\/:*?"<>|\x00-\x1f]|^(con|prn|aux|nul|com[1-9]|lpt[1-9])(\.|$))",
        QRegularExpression::CaseInsensitiveOption);
    return !name.isEmpty() && !name.startsWith('.') && !name.endsWith('.') &&
           !invalid.match(name).hasMatch() && name.compare("_images", Qt::CaseInsensitive) != 0 &&
           !backupFolder(name) && name.trimmed() == name && name.toUtf8().size() <= 250;
}

Index scan(const QString &root) {
    Index index;
    if (isBackupPath({}, root))
        return index;
    QStringList pending{""};
    while (!pending.isEmpty()) {
        const QString prefix = pending.takeLast();
        QDir dir(QDir(root).filePath(prefix));
        const auto entries =
            dir.entryInfoList(QDir::Dirs | QDir::Files | QDir::NoSymLinks | QDir::NoDotAndDotDot,
                              QDir::Name | QDir::IgnoreCase);
        for (const auto &entry : entries) {
            const auto name = entry.fileName();
            if (name.startsWith('.') || name.compare("_images", Qt::CaseInsensitive) == 0)
                continue;
            if (entry.isJunction() || (prefix.isEmpty() && backupFolder(name)))
                continue;
            if (entry.isDir()) {
                index.folders << prefix + name;
                pending << prefix + name + '/';
            } else if (isMarkdown(name)) {
                index.notes << prefix + name;
            }
        }
    }
    return index;
}

// Only retain one bounded buffer per search. Recheck overlap to catch both
// UTF-8 characters and complete matches split across a read boundary.
void search(QPromise<Hit> &promise, const QString &root, const QStringList &notes, const QString &term) {
    if (term.isEmpty() || isBackupPath({}, root))
        return;
    // Explicit tags and shell expressions narrow the file list. A plain
    // query keeps the fast name pass and first content match per file.
    const bool byTag = term.startsWith('#') || term.startsWith("tag:", Qt::CaseInsensitive);
    if (byTag) {
        Search::Query query;
        query.tags = term.startsWith('#') ? term : term.mid(4).trimmed();
        if (query.tags.isEmpty())
            return;
        const auto matched = Search::run(root, notes, query, [&] { return promise.isCanceled(); }, 200);
        for (const auto &hit : matched.hits) {
            if (promise.isCanceled())
                return;
            promise.addResult(Hit{hit.path, {}, 0});
        }
        return;
    }
    const QDir workspace(root);
    const bool glob = Search::hasMagic(term);
    int count = 0;
    for (const auto &path : notes) {
        if (promise.isCanceled() || count >= 200)
            return;
        const bool match =
            glob ? Search::matchesPath(path, term) : path.contains(term, Qt::CaseInsensitive);
        if (match && !isBackupPath(root, workspace.filePath(path))) {
            promise.addResult(Hit{path, {}, 0});
            ++count;
        }
    }
    if (glob)
        return; // Filename globs never need to read note contents.
    const auto overlap = qMax<qsizetype>(32, term.size() * 4 + 4);
    for (const auto &path : notes) {
        if (promise.isCanceled() || count >= 200)
            return;
        QFile file(workspace.filePath(path));
        if (isBackupPath(root, file.fileName()) || QFileInfo(file).isSymLink() ||
            !file.open(QIODevice::ReadOnly))
            continue;
        QByteArray tail;
        while (!file.atEnd() && !promise.isCanceled()) {
            auto base = file.pos() - tail.size();
            const auto bytes = file.read(128 * 1024);
            if (bytes.isEmpty())
                break;
            const auto data = tail + bytes;
            const QString chunk = QString::fromUtf8(data.constData(), data.size());
            const auto pos = chunk.indexOf(term, 0, Qt::CaseInsensitive);
            if (pos >= 0) {
                const auto offset = base + chunk.left(pos).toUtf8().size();
                const auto snippet = chunk.mid(qMax<qsizetype>(0, pos - 20), 85).simplified();
                promise.addResult(Hit{path, snippet, offset});
                ++count;
                break;
            }
            const auto cut = qMax<qsizetype>(0, data.size() - overlap);
            auto start = cut;
            while (start > 0 && (data[start] & 0xc0) == 0x80)
                --start;
            tail = data.mid(start);
        }
    }
}

QString firstRunFolder(bool *created) {
    if (created)
        *created = false;
    const auto documents = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    if (documents.isEmpty())
        return {};
    QDir home(documents);
    const auto root = home.filePath("Vesper Notes");
    if (isBackupPath({}, root))
        return {};
    if (QFileInfo::exists(root))
        return QFileInfo(root).isDir() ? root : QString();
    if (!home.mkpath("Vesper Notes"))
        return {};
    if (created)
        *created = true;
    for (const auto &name : {"Welcome", "Markdown guide", "Daily notes/First entry"}) {
        QFile source(":/" + QString(name).section('/', -1) + ".md");
        const auto target = QDir(root).filePath(QString(name) + ".md");
        if (!source.open(QIODevice::ReadOnly))
            continue;
        QDir().mkpath(QFileInfo(target).absolutePath());
        QFile out(target);
        if (out.open(QIODevice::NewOnly | QIODevice::WriteOnly))
            out.write(source.readAll());
    }
    return root;
}
} // namespace Vault
