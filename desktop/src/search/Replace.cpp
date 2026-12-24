#include "Replace.h"
#include "history/LocalHistory.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QMap>
#include <QSaveFile>
#include <QStringConverter>
#include <QTemporaryDir>
#include <algorithm>

namespace Search {
namespace {
struct Failure {
    QString message;
};

struct Change {
    QString relative;
    QByteArray before, after;
};

struct Encoding {
    bool bom = false;
    bool cr = false, lf = false, crlf = false;
    QByteArray newline() const { return crlf ? "\r\n" : cr && !lf ? "\r" : "\n"; }
};

template <class Action> QString attempt(Action action) {
    try {
        action();
        return {};
    } catch (const Failure &error) {
        return error.message;
    }
}

void ioError(const QFileDevice &file) { throw Failure{file.fileName() + " — " + file.errorString()}; }

bool link(const QFileInfo &info) { return info.isSymLink() || info.isJunction(); }

// Recheck every component before each write, including rollback. A valid
// search result can become unsafe if a folder is moved or replaced by a link.
QString target(const QString &root, const QString &relative) {
    const QFileInfo folder(root);
    if (!folder.isDir() || link(folder) || folder.canonicalFilePath() != root)
        throw Failure{"Workspace moved or is no longer available."};
    const auto suffix = QFileInfo(relative).suffix().toLower();
    if ((suffix != "md" && suffix != "markdown") || !QDir::isRelativePath(relative) ||
        relative.contains(QChar::Null) || !relative.isValidUtf16() || relative.contains('\\') ||
        QDir::cleanPath(relative) != relative)
        throw Failure{"Unsafe note path. " + relative};

    auto current = root;
    for (const auto &part : relative.split('/')) {
        if (part.isEmpty() || part.startsWith('.') ||
            part.compare("_images", Qt::CaseInsensitive) == 0 ||
            (current == root && part.compare("_backups", Qt::CaseInsensitive) == 0))
            throw Failure{"Protected path. " + relative};
#ifdef Q_OS_WIN
        if (part.contains(':') || part.endsWith('.') || part.endsWith(' '))
            throw Failure{"Invalid filename. " + relative};
#endif
        current = QDir(current).filePath(part);
        if (link(QFileInfo(current)))
            throw Failure{"Cannot replace through links. " + relative};
    }
    const QFileInfo file(current);
    if (!file.isFile() || file.canonicalFilePath() != current)
        throw Failure{"The note is missing or is not a regular file. " + relative};
    if (!file.isWritable() || !QFileInfo(file.absolutePath()).isWritable() ||
        !(file.permissions() & (QFile::WriteOwner | QFile::WriteGroup | QFile::WriteOther)))
        throw Failure{"The note is not writable. " + relative};
    return current;
}

void write(QFileDevice &output, QByteArrayView bytes) {
    if (output.write(bytes.data(), bytes.size()) != bytes.size())
        ioError(output);
}

// One bounded buffer for hashing, preflight copies and atomic writes. Only
// the first pass decodes UTF-8. All data is actually copied as original bytes.
QByteArray copy(const QString &path, QFileDevice *output = nullptr, Encoding *encoding = nullptr) {
    const QFileInfo info(path);
    QFile source(path);
    if (!info.isFile() || link(info))
        throw Failure{"Expected a regular file. " + path};
    if (!source.open(QIODevice::ReadOnly))
        ioError(source);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray block(256 * 1024, Qt::Uninitialized);
    QStringDecoder decoder(QStringDecoder::Utf8);
    bool lastCR = false;
    if (encoding)
        encoding->bom = source.peek(3) == "\xef\xbb\xbf";
    for (;;) {
        const auto n = source.read(block.data(), block.size());
        if (n < 0)
            ioError(source);
        if (!n)
            break;
        const QByteArrayView bytes(block.constData(), n);
        if (encoding) {
            const QString decoded = decoder(bytes);
            if (decoder.hasError() || decoded.contains(QChar::Null))
                throw Failure{"Only UTF-8 text notes can be edited. " + path};
            encoding->cr |= bytes.contains('\r');
            encoding->lf |= bytes.contains('\n');
            encoding->crlf |= (lastCR && bytes.front() == '\n') || bytes.contains("\r\n");
            lastCR = bytes.back() == '\r';
        }
        hash.addData(bytes);
        if (output)
            write(*output, bytes);
    }
    if (encoding) {
        // An ASCII sentinel forces the streaming decoder to surface any
        // incomplete UTF-8 sequence at the end of the final chunk.
        const QString tail = decoder(QByteArrayView("!"));
        if (decoder.hasError() || tail != "!")
            throw Failure{"Incomplete UTF-8 text. " + path};
    }
    return hash.result();
}

void finish(QFile &file) {
    if (!file.flush())
        ioError(file);
    file.close();
}

QByteArray replaceRanges(const QString &original, const QString &updated, const QList<Hit> &ranges,
                         const QByteArray &replacement, bool bom) {
    QFile input(original), output(updated);
    if (!input.open(QIODevice::ReadOnly))
        ioError(input);
    if (!output.open(QIODevice::NewOnly | QIODevice::WriteOnly))
        ioError(output);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray buffer(256 * 1024, Qt::Uninitialized);
    const auto size = input.size();
    auto append = [&](QByteArrayView bytes) {
        write(output, bytes);
        hash.addData(bytes);
    };
    auto advance = [&](qint64 end, bool keep) {
        while (input.pos() < end) {
            const auto n = input.read(buffer.data(), qMin<qint64>(end - input.pos(), buffer.size()));
            if (n <= 0)
                ioError(input);
            const QByteArrayView bytes(buffer.constData(), n);
            if (keep)
                append(bytes);
            else if (bytes.contains('\n') || bytes.contains('\r'))
                throw Failure{"The match spans a line ending. Search again."};
        }
        if (end < size) {
            const auto next = input.peek(1);
            if (next.isEmpty() || (next.front() & 0xc0) == 0x80)
                throw Failure{"The match splits a UTF-8 character. Search again."};
        }
    };
    for (const auto &hit : ranges) {
        if (hit.offset < input.pos() || hit.offset < (bom ? 3 : 0) || hit.offset > size ||
            hit.length <= 0 || hit.length > size - hit.offset)
            throw Failure{"Invalid or overlapping matches. Search again."};
        advance(hit.offset, true);
        advance(hit.offset + hit.length, false);
        append(replacement);
    }
    advance(size, true);
    finish(output);
    return hash.result();
}
} // namespace

struct Transaction::Data {
    QString root;
    QTemporaryDir storage{QDir::temp().filePath(".vesper-replace-XXXXXX")};
    QList<Change> changes;
    bool applied = false;

    QString snapshot(const QString &name, bool after) const {
        return storage.filePath((after ? "after/" : "before/") + name);
    }

    void prepare(const QList<Hit> &hits, QString replacement) {
        if (!storage.isValid())
            throw Failure{"Cannot create temporary undo storage. " + storage.errorString()};
        if (hits.isEmpty())
            throw Failure{"Select a text match to replace."};
        if (replacement.contains(QChar::Null) || !replacement.isValidUtf16())
            throw Failure{"The replacement must be valid text."};
        replacement.replace("\r\n", "\n").replace('\r', '\n');
        QMap<QString, QList<Hit>> groups;
        for (const auto &hit : hits)
            groups[hit.path].append(hit);
        for (auto it = groups.begin(); it != groups.end(); ++it) {
            const auto &name = it.key();
            const auto path = target(root, name);
            auto &ranges = it.value();
            std::sort(ranges.begin(), ranges.end(),
                      [](const Hit &a, const Hit &b) { return a.offset < b.offset; });

            const auto original = snapshot(name, false);
            const auto updated = snapshot(name, true);
            if (!QDir().mkpath(QFileInfo(original).absolutePath()) ||
                !QDir().mkpath(QFileInfo(updated).absolutePath()))
                throw Failure{"Cannot prepare temporary storage for " + name};
            QFile before(original);
            if (!before.open(QIODevice::NewOnly | QIODevice::WriteOnly))
                ioError(before);
            Encoding encoding;
            const auto digest = copy(path, &before, &encoding);
            finish(before);
            for (const auto &hit : ranges)
                if (hit.digest != digest)
                    throw Failure{"The note changed since the search. Search again. " + name};
            const auto bytes = replacement.toUtf8().replace("\n", encoding.newline());
            const auto result = replaceRanges(original, updated, ranges, bytes, encoding.bom);
            if (result != digest)
                changes.append({name, digest, result});
            else {
                QFile::remove(original);
                QFile::remove(updated);
            }
        }
    }

    void checkCurrent(const Change &change, bool forward) const {
        const auto path = target(root, change.relative);
        if (copy(path) != (forward ? change.before : change.after))
            throw Failure{"The note has changed. Your newer edits were preserved. " + change.relative};
    }

    void install(const Change &change, bool forward) const {
        const auto path = target(root, change.relative);
        QSaveFile destination(path);
        destination.setDirectWriteFallback(false);
        if (!destination.open(QIODevice::WriteOnly))
            ioError(destination);
        const auto digest = copy(snapshot(change.relative, forward), &destination);
        if (digest != (forward ? change.after : change.before))
            throw Failure{"Temporary undo data changed. " + change.relative};
        if (!destination.flush())
            ioError(destination);
        // The original may have changed during a long copy or after preflight.
        checkCurrent(change, forward);
        if (!destination.commit())
            ioError(destination);
    }

    void switchFiles(bool forward) {
        // Preflight every source before publishing anything. Never hold a file
        // descriptor per match or even per note in a large workspace.
        for (const auto &change : changes) {
            checkCurrent(change, forward);
            const auto error = LocalHistory::capture(root, target(root, change.relative), true);
            if (!error.isEmpty())
                throw Failure{"Could not save local history for " + change.relative + ". " + error};
        }
        qsizetype committed = 0;
        const auto failure = attempt([&] {
            for (const auto &change : changes) {
                install(change, forward);
                ++committed;
            }
        });
        if (!failure.isEmpty()) {
            QString error = failure;
            while (committed) {
                const auto &change = changes.at(--committed);
                const auto rollback = attempt([&] { install(change, !forward); });
                if (!rollback.isEmpty()) {
                    storage.setAutoRemove(false);
                    error += "\nRollback failed. " + rollback;
                }
            }
            if (!storage.autoRemove())
                error += "\nRecovery files were kept in " + storage.path();
            throw Failure{error};
        }
        applied = forward;
    }

    QString execute(bool forward, const QList<Hit> *hits = nullptr, const QString &text = {}) {
        return attempt([&] {
            if (applied == forward || !storage.autoRemove())
                throw Failure{"This replacement is no longer available."};
            const auto tag = QCryptographicHash::hash(root.toUtf8(), QCryptographicHash::Sha256).toHex();
            QLockFile lock(
                QDir::temp().filePath(".vesper-replace-" + QString::fromLatin1(tag) + ".lock"));
            lock.setStaleLockTime(0);
            if (!lock.tryLock(0))
                throw Failure{"Another replacement is running in this workspace."};
            if (hits)
                prepare(*hits, text);
            switchFiles(forward);
        });
    }
};

Transaction::Transaction() = default;
Transaction::~Transaction() = default;

QString Transaction::apply(const QString &root, const QList<Hit> &hits, const QString &replacement) {
    const QFileInfo dir(QDir(root).absolutePath());
    if (root.isEmpty() || link(dir) || !dir.isDir() || dir.canonicalFilePath() != dir.absoluteFilePath())
        return "Select an existing workspace folder.";
    for (const auto &part : dir.absoluteFilePath().split('/'))
        if (part.compare("_backups", Qt::CaseInsensitive) == 0 ||
            part.compare(".git", Qt::CaseInsensitive) == 0)
            return "Select a workspace outside backups and repository metadata.";
    if (data)
        return "This replacement has already run.";
    auto pending = std::make_unique<Data>();
    pending->root = dir.absoluteFilePath();
    const auto error = pending->execute(true, &hits, replacement);
    if (error.isEmpty() || !pending->storage.autoRemove())
        data = std::move(pending);
    return error;
}

QString Transaction::undo() { return data ? data->execute(false) : "Nothing to undo."; }
QString Transaction::redo() { return data ? data->execute(true) : "Nothing to redo."; }

QStringList Transaction::paths() const {
    QStringList result;
    if (data)
        for (const auto &change : data->changes)
            result.append(change.relative);
    return result;
}
} // namespace Search
