#include "Config.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>

namespace {

// An empty snapshot denotes a missing file. An existing empty file is invalid
// JSON and must not be overwritten by a save based on that missing snapshot.
bool readSnapshot(const QString &directory, QByteArray &bytes, QString &error) {
    const QFileInfo folder(directory);
    if (!folder.isDir() || folder.canonicalFilePath() != directory) {
        error = "The workspace folder moved or is unavailable.";
        return false;
    }
    const QFileInfo info(QDir(directory).filePath("config.json"));
    if (info.isSymLink() || info.isJunction() || (info.exists() && !info.isFile())) {
        error = "config.json must be a regular file in this workspace.";
        return false;
    }
    if (!info.exists()) {
        bytes.clear();
        return true;
    }
    QFile file(info.absoluteFilePath());
    if (!file.open(QIODevice::ReadOnly)) {
        error = "Cannot read config.json. " + file.errorString();
        return false;
    }
    bytes = file.readAll();
    if (file.error() != QFile::NoError) {
        error = "Cannot read config.json. " + file.errorString();
        return false;
    }
    if (bytes.isEmpty()) {
        error = "config.json is empty. Restore a valid JSON object before saving settings.";
        return false;
    }
    return true;
}

} // namespace

bool WorkspaceConfig::load(const QString &root) {
    // Never keep a writable snapshot from the previous workspace after an error.
    directory.clear();
    original.clear();
    settings.clear();
    failure.clear();
    const QString folder = QFileInfo(root).canonicalFilePath();
    if (root.isEmpty() || folder.isEmpty()) {
        failure = "The workspace folder is unavailable.";
        return false;
    }
    QByteArray bytes;
    if (!readSnapshot(folder, bytes, failure))
        return false;
    if (!bytes.isEmpty()) {
        QJsonParseError error;
        const auto doc = QJsonDocument::fromJson(bytes, &error);
        if (error.error != QJsonParseError::NoError) {
            failure = "Invalid config.json. " + error.errorString();
            return false;
        }
        if (!doc.isObject()) {
            failure = "config.json must contain a JSON object.";
            return false;
        }
        const auto group = doc.object().value("vesper");
        if (!group.isUndefined() && !group.isObject()) {
            failure = "The vesper entry in config.json must be a JSON object.";
            return false;
        }
        settings = group.toObject().toVariantMap();
    }
    directory = folder;
    original = bytes;
    return true;
}

bool WorkspaceConfig::save(const QVariantMap &changes) {
    if (directory.isEmpty()) {
        if (failure.isEmpty())
            failure = "Load the workspace configuration before saving settings.";
        return false;
    }
    failure.clear();
    const auto unchanged = [&] {
        QByteArray bytes;
        if (!readSnapshot(directory, bytes, failure))
            return false;
        if (bytes != original) {
            failure = "config.json changed on disk. Reload the workspace before saving settings.";
            return false;
        }
        return true;
    };
    if (!unchanged())
        return false;

    auto object = original.isEmpty() ? QJsonObject{} : QJsonDocument::fromJson(original).object();
    auto group = object.value("vesper").toObject();
    const auto patch = QJsonObject::fromVariantMap(changes);
    if (patch.contains("backup/keepDays"))
        group.remove("backup/keep");
    for (auto it = patch.constBegin(); it != patch.constEnd(); ++it)
        group.insert(it.key(), it.value());
    if (!original.isEmpty() && (changes.isEmpty() || object.value("vesper") == group))
        return true;
    object.insert("vesper", group);
    const auto bytes = QJsonDocument(object).toJson();

    // Serialize cooperating instances, then recheck the exact bytes before the
    // atomic replacement to catch edits by other tools, including same-size edits.
    const auto path = QDir(directory).filePath("config.json");
    const auto lockPath = path + ".lock";
    QLockFile lock(lockPath);
    if (QFileInfo(lockPath).isSymLink() || !lock.tryLock(0)) {
        failure = "Cannot lock config.json. Check workspace permissions or try again.";
        return false;
    }
    if (!unchanged())
        return false;
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) {
        failure = "Cannot write config.json. " + file.errorString();
        return false;
    }
    if (!unchanged())
        return false;
    if (!file.commit()) {
        failure = "Cannot save config.json. " + file.errorString();
        return false;
    }
    original = bytes;
    settings = group.toVariantMap();
    return true;
}
