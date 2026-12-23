#pragma once

#include <QPromise>
#include <QStringList>

namespace Vault {
struct Index {
    QStringList folders;
    QStringList notes;
};
struct Hit {
    QString relative;
    QString snippet;
    qint64 offset = 0;
};
Index scan(const QString &root);
void search(QPromise<Hit> &promise, const QString &root, const QStringList &notes, const QString &term);
bool validName(const QString &name);
bool isMarkdown(const QString &path);
// An empty root checks all ancestors, for launches before a workspace is known.
bool isBackupPath(const QString &root, const QString &absolutePath);
QString relative(const QString &root, const QString &path);
QString title(const QString &path);
QString firstRunFolder(bool *created = nullptr);
} // namespace Vault
