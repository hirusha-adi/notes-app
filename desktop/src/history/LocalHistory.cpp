#include "LocalHistory.h"
#include "backups/SnapshotTree.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTemporaryFile>
#include <algorithm>
#include <filesystem>

namespace LocalHistory {
namespace {
namespace fs = std::filesystem;
using Backups::Detail::display;
using Backups::Detail::Failure;
using Backups::Detail::Path;
using Backups::Detail::type;
using Kind = fs::file_type;

constexpr int limit = 50;
constexpr qint64 byteLimit = 256 * 1024 * 1024;
constexpr qint64 groupMs = 5 * 60 * 1000;
constexpr int blockBytes = 256 * 1024;
const QString stale = "The note changed. Reopen local history before restoring.";

template <typename Action> Result attempt(Action action) {
    Result result;
    try {
        action(result);
    } catch (const Failure &failure) {
        result.error = failure.message;
    } catch (const std::exception &exception) {
        result.error = QString::fromLocal8Bit(exception.what());
    }
    return result;
}

// Mirror the workspace's relative paths so a folder rename is one operation.
// Validate every component on both sides, including Windows junctions.
Path relative(const Path &root, const QString &absolute) {
    const auto clean = QDir::fromNativeSeparators(absolute);
    const auto name = QDir(display(root)).relativeFilePath(clean);
    if (!QDir::isAbsolutePath(clean) || clean != QDir::cleanPath(clean) || QDir::isAbsolutePath(name) ||
        name.contains(QChar::Null) ||
        name.section('/', 0, 0).compare("_backups", Qt::CaseInsensitive) == 0)
        throw Failure{"Choose a note inside this workspace."};
    for (auto part : QStringView(name).tokenize(u'/')) {
        if (part.isEmpty() || part.startsWith(u'.') || part.contains(u'\\') || part.contains(u':'))
            throw Failure{"Invalid local history path."};
    }
    return QFileInfo(name).filesystemFilePath();
}

bool folder(const Path &path, bool create) {
    if (type(path) == Kind::not_found) {
        if (!create)
            return false;
        fs::create_directory(path);
    }
    if (type(path) != Kind::directory)
        throw Failure{"Expected a regular folder at " + display(path)};
    return true;
}

bool walk(Path base, const Path &relative, bool create = false) {
    for (const auto &part : relative) {
        base /= part;
        if (!folder(base, create))
            return false;
    }
    return true;
}

void regular(const Path &path) {
    if (type(path) != Kind::regular || fs::hard_link_count(path) != 1)
        throw Failure{"Expected a regular, unlinked file at " + display(path)};
}

Path workspace(const QString &root) {
    const auto base = QFileInfo(root).filesystemFilePath();
    if (!QDir::isAbsolutePath(root) || !folder(base, false))
        throw Failure{"The workspace is unavailable."};
    return base;
}

Path notePath(const Path &root, const QString &path) {
    const auto name = relative(root, path);
    const auto suffix = QFileInfo(path).suffix().toLower();
    if ((suffix != "md" && suffix != "markdown") || !walk(root, name.parent_path()))
        throw Failure{"Choose a Markdown note in this workspace."};
    regular(root / name);
    return name;
}

// Readers do not create an archive. Editors and restoration share the same
// cross-process lock for publishing, pruning and moving snapshots.
template <typename Action> bool locked(const Path &root, bool create, Action action) {
    const auto backups = root / "_backups";
    const auto archive = backups / ".history";
    if (!folder(backups, create) || !folder(archive, create))
        return false;
    const auto lockPath = archive / ".lock";
    if (type(lockPath) != Kind::not_found)
        regular(lockPath);
    QLockFile lock(display(lockPath));
    lock.setStaleLockTime(0);
    if (!lock.tryLock(2000))
        throw Failure{"Local history is busy or cannot be written."};
    if (create && type(backups / ".gitignore") == Kind::not_found) {
        QFile ignore(display(backups / ".gitignore"));
        if (!ignore.open(QIODevice::NewOnly | QIODevice::WriteOnly) || ignore.write("*\n") != 2 ||
            !ignore.flush())
            throw Failure{"Could not exclude _backups from Git."};
    }
    action(archive);
    return true;
}

// Timestamp and checksum are the entire index. A failed write cannot publish
// an incomplete entry and a lost index cannot make existing versions unreadable.
QList<Version> versions(const Path &dir) {
    static const QRegularExpression pattern(R"(^([0-9]{13})-[a-f0-9]{64}\.md\z)");
    QList<Version> out;
    for (const auto &item : fs::directory_iterator(dir)) {
        const auto filename = display(item.path().filename());
        const auto match = pattern.match(filename);
        if (!match.hasMatch())
            continue;
        regular(item.path());
        const auto time = QDateTime::fromMSecsSinceEpoch(match.captured(1).toLongLong()).toUTC();
        out.append({filename.chopped(3), time, qint64(item.file_size())});
    }
    std::sort(out.begin(), out.end(), [](const Version &a, const Version &b) { return a.id > b.id; });
    return out;
}

Path snapshot(const Path &dir, const Version &version) {
    return dir / (version.id.toStdString() + ".md");
}

const Version &find(const QList<Version> &entries, const QString &id) {
    for (const auto &entry : entries)
        if (entry.id == id)
            return entry;
    throw Failure{"That local version is unavailable. Reopen local history."};
}

// Stream the whole note, preserving its original BOM and line endings. Never
// hard-link live files, since an external editor might overwrite one in place.
QByteArray stream(const Path &path, QFileDevice *destination = nullptr) {
    regular(path);
    const auto modified = fs::last_write_time(path);
    QFile source(display(path));
    if (!source.open(QIODevice::ReadOnly))
        throw Failure{source.errorString()};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    const auto size = source.size();
    QByteArray block(qMin<qint64>(blockBytes, size), Qt::Uninitialized);
    for (auto left = size; left > 0;) {
        const auto n = source.read(block.data(), qMin<qint64>(left, block.size()));
        if (n <= 0)
            throw Failure{"Could not read the complete file."};
        if (destination && destination->write(block.constData(), n) != n)
            throw Failure{destination->errorString()};
        hash.addData(QByteArrayView(block.constData(), n));
        left -= n;
    }
    regular(path);
    if (modified != fs::last_write_time(path) || qint64(fs::file_size(path)) != size)
        throw Failure{stale};
    return hash.result().toHex();
}

void record(const Path &note, const Path &dir, const QList<Version> &entries, bool force,
            const QByteArray &expected = {}) {
    auto time = QDateTime::currentMSecsSinceEpoch();
    if (!entries.isEmpty()) {
        const auto last = entries.first().created.toMSecsSinceEpoch();
        // An empty initial file must not suppress the first useful text version.
        if (!force && entries.first().bytes && time >= last && time - last < groupMs)
            return;
        time = qMax(time, last + 1);
    }
    QTemporaryFile temporary(display(dir / ".capture-XXXXXX"));
    if (!temporary.open())
        throw Failure{temporary.errorString()};
    const auto digest = stream(note, &temporary);
    if (!expected.isEmpty() && digest != expected)
        throw Failure{stale};
    if (!temporary.flush())
        throw Failure{temporary.errorString()};
    auto bytes = temporary.size();
    temporary.close();
    const auto suffix = "-" + QString::fromLatin1(digest);
    if (!entries.isEmpty() && entries.first().id.endsWith(suffix))
        return;
    const auto name = QString::number(time) + suffix + ".md";
    if (!temporary.rename(display(dir / name.toStdString())))
        throw Failure{temporary.errorString()};
    temporary.setAutoRemove(false);

    // Always keep the newest version, even when one note exceeds the budget.
    int count = 1;
    for (const auto &entry : entries) {
        if (entry.id.endsWith(suffix) || count >= limit || entry.bytes > byteLimit - bytes) {
            fs::remove(snapshot(dir, entry));
        } else {
            bytes += entry.bytes;
            ++count;
        }
    }
}
} // namespace

QString capture(const QString &root, const QString &absolutePath, bool force) {
    return attempt([&](Result &) {
               const auto base = workspace(root);
               const auto name = notePath(base, absolutePath);
               locked(base, true, [&](const Path &archive) {
                   walk(archive, name, true);
                   const auto dir = archive / name;
                   record(base / name, dir, versions(dir), force);
               });
           })
        .error;
}

Result list(const QString &root, const QString &absolutePath) {
    return attempt([&](Result &out) {
        const auto base = workspace(root);
        const auto name = notePath(base, absolutePath);
        out.revision = stream(base / name);
        locked(base, false, [&](const Path &archive) {
            if (walk(archive, name))
                out.versions = versions(archive / name);
        });
    });
}

Result preview(const QString &root, const QString &absolutePath, const QString &id) {
    return attempt([&](Result &out) {
        const auto base = workspace(root);
        const auto name = notePath(base, absolutePath);
        const auto available = locked(base, false, [&](const Path &archive) {
            if (!walk(archive, name))
                throw Failure{"Local history is unavailable."};
            const auto dir = archive / name;
            const auto entry = find(versions(dir), id);
            QFile file(display(snapshot(dir, entry)));
            if (!file.open(QIODevice::ReadOnly))
                throw Failure{file.errorString()};
            auto sample = file.read(blockBytes + 1);
            if (sample.size() != qMin<qint64>(entry.bytes, blockBytes + 1))
                throw Failure{"Could not read the local version."};
            out.truncated = sample.size() > blockBytes;
            if (out.truncated) {
                int take = blockBytes;
                while (take > 0 && (sample[take] & 0xc0) == 0x80)
                    --take;
                sample.truncate(take);
            }
            if (!sample.isValidUtf8() || sample.contains('\0'))
                throw Failure{"This version is not a UTF-8 note."};
            out.text = QString::fromUtf8(sample);
        });
        if (!available)
            throw Failure{"Local history is unavailable."};
    });
}

Result restore(const QString &root, const QString &absolutePath, const QString &id,
               const QByteArray &revision) {
    return attempt([&](Result &out) {
        const auto base = workspace(root);
        const auto name = notePath(base, absolutePath);
        const auto note = base / name;
        const auto available = locked(base, false, [&](const Path &archive) {
            if (!walk(archive, name))
                throw Failure{"Local history is unavailable."};
            const auto dir = archive / name;
            const auto entries = versions(dir);
            const auto &entry = find(entries, id);
            if (revision.size() != 64)
                throw Failure{stale};
            QSaveFile output(display(note));
            if (!output.open(QIODevice::WriteOnly))
                throw Failure{output.errorString()};
            // Stage and verify the chosen bytes before pruning can evict them.
            const auto digest = stream(snapshot(dir, entry), &output);
            if (digest != id.right(64).toLatin1())
                throw Failure{"The local version is damaged. The note was left unchanged."};
            record(note, dir, entries, true, revision);
            if (stream(note) != revision)
                throw Failure{stale};
            if (!output.commit())
                throw Failure{output.errorString()};
            out.revision = digest;
        });
        if (!available)
            throw Failure{"Local history is unavailable."};
    });
}

QString move(const QString &root, const QString &oldAbsolute, const QString &newAbsolute) {
    return attempt([&](Result &) {
               const auto base = workspace(root);
               const auto from = relative(base, oldAbsolute);
               const auto to = relative(base, newAbsolute);
               if (from == to)
                   return;
               locked(base, false, [&](const Path &archive) {
                   if (!walk(archive, from))
                       return;
                   walk(archive, to.parent_path(), true);
                   if (type(archive / to) != Kind::not_found)
                       throw Failure{
                           "The destination already has local history. Both histories were kept."};
                   fs::rename(archive / from, archive / to);
               });
           })
        .error;
}
} // namespace LocalHistory
