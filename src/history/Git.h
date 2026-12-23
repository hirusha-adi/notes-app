#pragma once

#include <QDateTime>
#include <QList>
#include <QString>

// Blocking operations for a single workspace. Call from a worker thread.
namespace Git {
struct Commit {
    QString id;
    QDateTime created;
    QString subject;
};

struct Result {
    QString error;
    QString message;
    bool workspaceChanged = false;
    bool initialized = false;
    QString branch;
    QString origin;
    QList<Commit> commits;
};

Result inspect(const QString &root, int limit = 200, int skip = 0);
Result initialize(const QString &root);
Result commit(const QString &root, const QString &subject);
Result restore(const QString &root, const QString &id);
Result setOrigin(const QString &root, const QString &url);
Result push(const QString &root, const QString &expectedOrigin = {});
} // namespace Git
