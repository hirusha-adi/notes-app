#include "Backups.h"
#include "SnapshotTree.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QRegularExpression>
#include <QUuid>
#include <algorithm>
#include <vector>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#elif defined(Q_OS_LINUX)
#include <fcntl.h>
#endif

namespace Backups {
namespace {
using namespace Detail;
using Type = fs::file_type;

template <class Action> QString attempt(Action action) {
    try {
        action();
        return {};
    } catch (const Failure &failure) {
        return failure.message;
    } catch (const std::exception &exception) {
        return QString::fromLocal8Bit(exception.what());
    }
}

Path workspacePath(const QString &root) {
    if (root.trimmed().isEmpty())
        throw Failure{"No workspace selected."};
    const auto path = QFileInfo(QDir(root).absolutePath()).filesystemFilePath();
    if (type(path) != Type::directory)
        throw Failure{"The workspace is missing or is a link."};
    const auto directory = type(path / "_backups");
    if (directory != Type::not_found && directory != Type::directory)
        throw Failure{"_backups must be a regular folder inside the workspace."};
    return path;
}

// Publish completed snapshots with a single rename. The same lock covers
// verification, retention, safety capture and the entire restore transaction.
template <class Action> Result locked(const QString &root, bool create, Action action) {
    Result result;
    result.error = attempt([&] {
        const auto workspace = workspacePath(root);
        const auto base = workspace / "_backups";
        if (create)
            fs::create_directory(base);
        if (type(base) != Type::directory)
            throw Failure{"No backup folder found."};
        const auto lockPath = base / ".vesper-backups.lock";
        if (const auto kind = type(lockPath); kind != Type::not_found && kind != Type::regular)
            throw Failure{"Unexpected entry at " + display(lockPath)};
        QLockFile lock(display(lockPath));
        lock.setStaleLockTime(0);
        if (!lock.tryLock())
            throw Failure{"Backups are busy or the backup folder is not writable."};
        // Also cover existing folders that have not opted into Git management.
        // Protect the archive without rewriting their root ignore rules.
        if (create && type(base / ".gitignore") == Type::not_found) {
            QFile ignore(base / ".gitignore");
            if (!ignore.open(QIODevice::NewOnly | QIODevice::WriteOnly) || ignore.write("*\n") != 2 ||
                !ignore.flush())
                throw Failure{"Cannot exclude the backup folder from Git."};
        }
        action(workspace, result);
    });
    return result;
}

void warn(Result &result, const QString &message) {
    if (!result.warning.isEmpty())
        result.warning += '\n';
    result.warning += message;
}

class Scratch {
  public:
    explicit Scratch(const Path &base)
        : path(base / (".vesper-stage-" + QUuid::createUuid().toString(QUuid::Id128).toStdString())) {
        if (!fs::create_directory(path))
            throw Failure{"Could not prepare a temporary backup folder."};
    }

    ~Scratch() {
        if (!preserve) {
            std::error_code error;
            fs::remove_all(path, error);
        }
    }

    const Path path;
    bool preserve = false;
};

struct Manifest {
    Snapshot snapshot;
    QByteArray digest;

    void checkTree(const Tree &tree) const {
        if (tree.files != snapshot.files || tree.bytes != snapshot.bytes || digest != tree.digest)
            throw Failure{"Backup contents are missing, damaged or have been modified."};
    }
};

QString kindName(Kind kind) {
    switch (kind) {
    case Kind::Manual:
        return "manual";
    case Kind::Automatic:
        return "automatic";
    case Kind::Safety:
        return "safety";
    }
    throw Failure{"Unknown backup type."};
}

// The id binds the complete manifest (including kind and tree hash) to its
// containing directory, so a damaged manifest cannot silently enable retention.
QString identifier(const QDateTime &created, const QByteArray &json) {
    const auto tag = QCryptographicHash::hash(json, QCryptographicHash::Sha256).toHex().left(32);
    return created.toString("yyyyMMdd-HHmmss-zzz-") + QString::fromLatin1(tag);
}

bool validId(const QString &id) {
    static const QRegularExpression pattern(R"(\A[0-9]{8}-[0-9]{6}-[0-9]{3}-[a-f0-9]{32}\z)");
    return pattern.match(id).hasMatch();
}

Path snapshotPath(const Path &base, const QString &id) {
    if (!validId(id))
        throw Failure{"Invalid backup identifier."};
    return base / id.toStdString();
}

Manifest readManifest(const Path &base, const QString &id) {
    const auto dir = snapshotPath(base, id);
    const auto file = dir / "manifest.json";
    QFile input(file);
    if (type(dir) != Type::directory || type(dir / "files") != Type::directory ||
        type(file) != Type::regular || !input.open(QIODevice::ReadOnly))
        throw Failure{"Backup is incomplete or unreadable."};
    const auto json = input.read(4097);
    if (json.size() > 4096 || !input.atEnd() || input.error() != QFileDevice::NoError)
        throw Failure{"Cannot read the backup manifest."};
    const auto data = QJsonDocument::fromJson(json).object();
    const auto date = QDateTime::fromString(data["created"].toString(), Qt::ISODateWithMs);
    const auto files = data["files"].toInteger(-1);
    const auto bytes = data["bytes"].toInteger(-1);
    const auto hash = data["sha256"].toString().toLatin1();
    const auto digest = QByteArray::fromHex(hash);
    if (data["format"].toString() != "vesper-workspace-1" || !date.isValid() ||
        identifier(date, json) != id || files < 0 || bytes < 0 || digest.size() != 32 ||
        digest.toHex() != hash)
        throw Failure{"The backup manifest is invalid."};
    for (auto kind : {Kind::Manual, Kind::Automatic, Kind::Safety})
        if (data["kind"].toString() == kindName(kind))
            return {{id, date, kind, files, bytes}, digest};
    throw Failure{"Unrecognized backup type."};
}

QList<Snapshot> inventory(const Path &base) {
    QList<Snapshot> snapshots;
    if (type(base) == Type::not_found)
        return snapshots;
    for (const auto &entry : fs::directory_iterator(base)) {
        const auto name = display(entry.path().filename());
        if (validId(name)) {
            // An unrecognized or incomplete folder is never considered managed.
            attempt([&] { snapshots.append(readManifest(base, name).snapshot); });
        }
    }
    std::sort(snapshots.begin(), snapshots.end(),
              [](const auto &a, const auto &b) { return a.id > b.id; });
    return snapshots;
}

Manifest validate(const Path &base, const QString &id, const Path &staged = {},
                  const Cancel &cancelled = {}) {
    const auto manifest = readManifest(base, id);
    const auto directory = snapshotPath(base, id);
    for (const auto &entry : fs::directory_iterator(directory)) {
        const auto name = entry.path().filename();
        if (name != "files" && name != "manifest.json")
            throw Failure{"Unexpected files in backup. The folder was left untouched."};
    }
    manifest.checkTree(scan(directory / "files", false, staged, {}, cancelled));
    return manifest;
}

void erase(const Path &base, const QString &id, const Cancel &cancelled = {}) {
    // Verify before deleting even for retention: a folder may contain new
    // user files, links or a different backup despite its recognizable name.
    validate(base, id, {}, cancelled);
    check(cancelled);
    const auto dir = snapshotPath(base, id);
    fs::remove_all(dir / "files");
    fs::remove(dir / "manifest.json");
    fs::remove(dir);
}

Tree capture(const Path &workspace, Kind kind, const QList<Snapshot> &older, const Cancel &cancelled,
             Result &result) {
    const auto base = workspace / "_backups";
    Scratch scratch(base);
    Path previous;
    if (!older.isEmpty() && kind != Kind::Safety)
        previous = snapshotPath(base, older.first().id) / "files";
    auto tree = scan(workspace, true, scratch.path / "files", previous, cancelled);
    auto now = QDateTime::currentDateTimeUtc();
    if (!older.isEmpty() && older.first().created >= now)
        now = older.first().created.addMSecs(1);
    const QJsonObject data{{"format", "vesper-workspace-1"},
                           {"created", now.toString(Qt::ISODateWithMs)},
                           {"kind", kindName(kind)},
                           {"files", tree.files},
                           {"bytes", tree.bytes},
                           {"sha256", QString::fromLatin1(tree.digest.toHex())},
                           {"nonce", QUuid::createUuid().toString(QUuid::Id128)}};
    const auto json = QJsonDocument(data).toJson(QJsonDocument::Compact);
    const auto id = identifier(now, json);
    QFile output(scratch.path / "manifest.json");
    if (!output.open(QIODevice::NewOnly | QIODevice::WriteOnly) || output.write(json) != json.size() ||
        !output.flush())
        throw Failure{"Could not finish the backup manifest. " + output.errorString()};
    output.close();
    check(cancelled);
    const auto destination = snapshotPath(base, id);
    if (type(destination) != Type::not_found)
        throw Failure{"This backup already exists."};
    fs::rename(scratch.path, destination);
    scratch.preserve = true;
    // A safety copy is a last-resort recovery point. Read it back in full
    // before allowing either a local restore or a Git checkout to proceed.
    if (kind == Kind::Safety)
        validate(base, id, {}, cancelled);
    result.snapshot = {id, now, kind, tree.files, tree.bytes};
    if (tree.skipped)
        warn(result, QString("Skipped %1 links or special entries.").arg(tree.skipped));
    return tree;
}

// Use no-replace moves in both directions. A late file created by another
// application must never be overwritten during installation or rollback.
void moveEntry(const Path &source, const Path &destination) {
#ifdef Q_OS_WIN
    if (MoveFileW(source.c_str(), destination.c_str()))
        return;
#elif defined(Q_OS_LINUX) && defined(RENAME_NOREPLACE)
    if (::renameat2(AT_FDCWD, source.c_str(), AT_FDCWD, destination.c_str(), RENAME_NOREPLACE) == 0)
        return;
#else
    if (type(destination) == Type::not_found) {
        fs::rename(source, destination);
        return;
    }
#endif
    throw Failure{"Could not safely move " + display(source) + " to " + display(destination)};
}

class Restore {
  public:
    explicit Restore(const Tree &safety) : safety(safety) {}

    void install(const Path &workspace, Scratch &stage, Result &result) {
        const auto old = stage.path / "original";
        if (!fs::create_directory(old))
            throw Failure{"Cannot prepare rollback folder."};
        try {
            transfer(workspace, old, {}, true);
            // Close the gap between safety capture and the actual switch. A
            // later edit must be rolled back, never discarded with staging.
            if (scan(old).digest != safety.digest)
                throw Failure{"The workspace changed during restore. Try again."};
            transfer(stage.path / "incoming", workspace, {}, false);
        } catch (...) {
            bool complete = true;
            for (auto i = moves.rbegin(); i != moves.rend(); ++i) {
                if (!attempt([&] { moveEntry(i->second, i->first); }).isEmpty())
                    complete = false;
            }
            if (!complete) {
                result.workspaceChanged = true;
                stage.preserve = true;
                throw Failure{"Rollback was incomplete. Your safety backup is " + result.snapshot.id +
                              ". Recovery files were preserved in " + display(stage.path)};
            }
            throw;
        }
        result.workspaceChanged = true;
    }

  private:
    const Tree &safety;
    std::vector<std::pair<Path, Path>> moves;

    // Move whole folders where possible. Descend around protected paths so
    // Git metadata, links and special files stay in place throughout restore.
    void transfer(const Path &source, const Path &target, const Path &relative, bool outgoing) {
        std::vector<Path> names;
        for (const auto &item : fs::directory_iterator(source))
            names.push_back(item.path().filename());
        for (const auto &name : names) {
            if (excluded(name, relative.empty())) {
                if (outgoing)
                    continue;
                throw Failure{"Unexpected reserved entry in staged backup."};
            }
            const auto from = source / name;
            const auto to = target / name;
            const auto kind = type(from);
            if (kind != Type::regular && kind != Type::directory) {
                if (outgoing)
                    continue;
                throw Failure{"Unexpected link or special entry in staged backup."};
            }
            const auto child = relative / name;
            if (safety.protectedFolders.contains(child)) {
                if (kind != Type::directory ||
                    !(outgoing ? fs::create_directory(to) : type(to) == Type::directory))
                    throw Failure{"Restore would replace a protected folder. " + display(to)};
                transfer(from, to, child, outgoing);
                continue;
            }
            if (type(to) != Type::not_found)
                throw Failure{"Restore would overwrite a protected or newly created entry. " +
                              display(to)};
            moves.emplace_back(from, to);
            try {
                moveEntry(from, to);
            } catch (...) {
                moves.pop_back();
                throw;
            }
        }
    }
};

} // namespace

QList<Snapshot> list(const QString &root, QString *error) {
    QList<Snapshot> snapshots;
    const auto message = attempt([&] { snapshots = inventory(workspacePath(root) / "_backups"); });
    if (error)
        *error = message;
    return snapshots;
}

Result create(const QString &root, Kind kind, int keepDays, const std::function<bool()> &cancelled) {
    return locked(root, true, [&](const Path &workspace, Result &result) {
        const auto base = workspace / "_backups";
        const auto older = inventory(base);
        capture(workspace, kind, older, cancelled, result);
        if (kind != Kind::Automatic || keepDays <= 0)
            return;
        bool warned = false;
        const auto cutoff = QDateTime::currentDateTimeUtc().addDays(-keepDays);
        for (const auto &item : older) {
            if (item.kind != Kind::Automatic || item.created >= cutoff)
                continue;
            const auto failure = attempt([&] { erase(base, item.id, cancelled); });
            if (!failure.isEmpty()) {
                if (!warned)
                    warn(result, "Could not prune an older automatic backup. " + failure);
                warned = true;
                if (cancelled && cancelled())
                    break;
            }
        }
    });
}

Result verify(const QString &root, const QString &id) {
    return locked(root, false, [&](const Path &workspace, Result &result) {
        result.snapshot = validate(workspace / "_backups", id).snapshot;
    });
}

Result remove(const QString &root, const QString &id) {
    return locked(root, false,
                  [&](const Path &workspace, Result &) { erase(workspace / "_backups", id); });
}

Result restore(const QString &root, const QString &id) {
    return locked(root, false, [&](const Path &workspace, Result &result) {
        const auto base = workspace / "_backups";
        Scratch stage(base);
        const auto incoming = stage.path / "incoming";
        const auto selected = validate(base, id, incoming);
        selected.checkTree(scan(incoming));
        const auto safety = capture(workspace, Kind::Safety, inventory(base), {}, result);
        Restore(safety).install(workspace, stage, result);
    });
}
} // namespace Backups
