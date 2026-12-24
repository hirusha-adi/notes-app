#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QString>

// Blocking local history for a single Markdown file. Capture the on-disk bytes
// before replacing them. No Git repository or backup schedule is required.
namespace LocalHistory {
struct Version {
    QString id;
    QDateTime created;
    qint64 bytes = 0;
};
struct Result {
    QString error;
    QList<Version> versions;
    QString text;
    bool truncated = false;
    QByteArray revision;
};

QString capture(const QString &root, const QString &absolutePath, bool force = false);
Result list(const QString &root, const QString &absolutePath);
Result preview(const QString &root, const QString &absolutePath, const QString &id);
Result restore(const QString &root, const QString &absolutePath, const QString &id,
               const QByteArray &revision);
// After a successful rename, move the matching note or folder history as well.
QString move(const QString &root, const QString &oldAbsolute, const QString &newAbsolute);
} // namespace LocalHistory
