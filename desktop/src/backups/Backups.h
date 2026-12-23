#pragma once

#include <QDateTime>
#include <QList>
#include <QString>
#include <functional>

namespace Backups {
enum class Kind { Automatic, Manual, Safety };

struct Snapshot {
    QString id;
    QDateTime created;
    Kind kind = Kind::Manual;
    qint64 files = 0;
    qint64 bytes = 0;
};

struct Result {
    Snapshot snapshot;
    QString error;
    QString warning;
    bool workspaceChanged = false;
};

// Blocking operations. Listing reads only the small manifests, newest first.
QList<Snapshot> list(const QString &root, QString *error = nullptr);
Result create(const QString &root, Kind kind, int keepDays = 2,
              const std::function<bool()> &cancelled = {});
Result verify(const QString &root, const QString &id);
Result remove(const QString &root, const QString &id);
// A successful restore returns the pre-restore safety snapshot.
Result restore(const QString &root, const QString &id);
} // namespace Backups
