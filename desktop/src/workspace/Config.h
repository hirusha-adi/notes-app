#pragma once

#include <QByteArray>
#include <QString>
#include <QVariantMap>

// One workspace's settings under the "vesper" object in <root>/config.json.
// Loading never creates the file. A save merges only the specified flat keys.
class WorkspaceConfig {
  public:
    bool load(const QString &root);
    bool save(const QVariantMap &changes);
    QVariantMap values() const { return settings; }
    QVariant value(const QString &key, const QVariant &fallback = {}) const {
        return settings.value(key, fallback);
    }
    QString error() const { return failure; }

  private:
    QString directory;
    QVariantMap settings;
    QByteArray original;
    QString failure;
};
