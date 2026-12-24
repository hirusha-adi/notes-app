#include "history/LocalHistory.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>
#include <array>
#include <filesystem>
#include <future>

namespace {
using namespace LocalHistory;
namespace fs = std::filesystem;
void writeNote(const QString &path, const QByteArray &content) {
    QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
    QFile file(path);
    QVERIFY2(file.open(QIODevice::WriteOnly), qPrintable(file.errorString()));
    QCOMPARE(file.write(content), content.size());
}

QByteArray readNote(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QString archived(const QString &path, const Version &version) {
    return path + "/_backups/.history/Note.md/" + version.id + ".md";
}
} // namespace

class LocalHistoryTest : public QObject {
    Q_OBJECT
  private slots:
    void coalescesAutosavesAndDeduplicatesExplicitSaves() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto path = root.filePath("Note.md");
        writeNote(path, {});
        const auto empty = list(root.path(), path);
        QVERIFY2(empty.error.isEmpty(), qPrintable(empty.error));
        QVERIFY(empty.versions.isEmpty());
        QVERIFY(!QFileInfo::exists(root.filePath("_backups")));
        QVERIFY(capture(root.path(), path).isEmpty());
        writeNote(path, "first text");
        QVERIFY(capture(root.path(), path).isEmpty());
        writeNote(path, "typing");
        QVERIFY(capture(root.path(), path).isEmpty());
        auto recent = list(root.path(), path).versions;
        QCOMPARE(recent.size(), 2);
        QCOMPARE(preview(root.path(), path, recent.first().id).text, "first text");
        QCOMPARE(readNote(root.filePath("_backups/.gitignore")), "*\n");
        QVERIFY(!QFileInfo::exists(root.filePath(".git")));

        QVERIFY(capture(root.path(), path, true).isEmpty());
        QVERIFY(capture(root.path(), path, true).isEmpty());
        recent = list(root.path(), path).versions;
        QCOMPARE(recent.size(), 3);
        QCOMPARE(preview(root.path(), path, recent.first().id).text, "typing");
        // Re-date all snapshots without waiting five minutes.
        for (const auto &entry : recent) {
            const auto before = archived(root.path(), entry);
            const auto after = QString(before).replace(
                entry.id.left(13), QString::number(entry.created.addSecs(-301).toMSecsSinceEpoch()));
            QVERIFY(QFile::rename(before, after));
        }
        writeNote(path, "next group");
        QVERIFY(capture(root.path(), path).isEmpty());
        recent = list(root.path(), path).versions;
        QCOMPARE(recent.size(), 4);
        QCOMPARE(preview(root.path(), path, recent.first().id).text, "next group");
    }

    void restorePreservesBothExactByteSequences() {
        QTemporaryDir root;
        const auto path = root.filePath("Drafts/日本語.markdown");
        const QByteArray original = QByteArray("\xef\xbb\xbf") + "before\r\nsecond\r\n";
        writeNote(path, original);
        QVERIFY(capture(root.path(), path).isEmpty());
        writeNote(path, "after\n");
        const auto history = list(root.path(), path);
        QVERIFY2(history.error.isEmpty(), qPrintable(history.error));
        QCOMPARE(history.revision.size(), 64);
        QCOMPARE(history.versions.size(), 1);
        const auto first = history.versions.first();
        QCOMPARE(first.bytes, original.size());
        const auto restored = restore(root.path(), path, first.id, history.revision);
        QVERIFY2(restored.error.isEmpty(), qPrintable(restored.error));
        QCOMPARE(readNote(path), original);
        const auto now = list(root.path(), path);
        QCOMPARE(now.versions.size(), 2);
        QCOMPARE(now.revision, restored.revision);
        QCOMPARE(preview(root.path(), path, now.versions.first().id).text, "after\n");
        QVERIFY(restore(root.path(), path, now.versions.first().id, now.revision).error.isEmpty());
        QCOMPARE(readNote(path), "after\n");
    }

    void rejectsStaleRestoresTamperingAndUnknownVersions() {
        QTemporaryDir root;
        const auto path = root.filePath("Note.md");
        writeNote(path, "one");
        QVERIFY(capture(root.path(), path).isEmpty());
        writeNote(path, "two");
        const auto history = list(root.path(), path);
        QCOMPARE(history.versions.size(), 1);
        const auto entry = history.versions.first();
        writeNote(path, "new");
        QVERIFY(!restore(root.path(), path, entry.id, history.revision).error.isEmpty());
        const auto current = list(root.path(), path);
        QCOMPARE(current.versions.size(), 1);
        QVERIFY(!preview(root.path(), path, "../../Note.md").error.isEmpty());
        QVERIFY(!restore(root.path(), path, "../Note.md", current.revision).error.isEmpty());
        writeNote(archived(root.path(), entry), "bad");
        QVERIFY(!restore(root.path(), path, entry.id, current.revision).error.isEmpty());
        QCOMPARE(readNote(path), "new");
    }

    void capsHistoryAndPreviewsWithoutSplittingUnicode() {
        QTemporaryDir root;
        const auto path = root.filePath("Note.md");
        for (int i = 0; i < 52; ++i) {
            writeNote(path, QByteArray::number(i));
            QVERIFY(capture(root.path(), path, true).isEmpty());
        }
        const auto entries = list(root.path(), path).versions;
        QCOMPARE(entries.size(), 50);
        QCOMPARE(preview(root.path(), path, entries.last().id).text, "2");
        const int prefix = 256 * 1024 - 1;
        const auto content = QByteArray(prefix, 'n') + "📝" + QByteArray(512 * 1024, 'x');
        writeNote(path, content);
        QVERIFY(capture(root.path(), path, true).isEmpty());
        writeNote(path, "changed");
        const auto history = list(root.path(), path);
        QCOMPARE(history.versions.size(), 50);
        const auto id = history.versions.first().id;
        const auto sample = preview(root.path(), path, id);
        QVERIFY2(sample.error.isEmpty(), qPrintable(sample.error));
        QVERIFY(sample.truncated);
        QCOMPARE(sample.text.size(), prefix);
        QVERIFY(restore(root.path(), path, id, history.revision).error.isEmpty());
        QCOMPARE(readNote(path), content);
    }

    void followsFileAndFolderRenames() {
        QTemporaryDir root;
        const auto oldPath = root.filePath("Docs/Note.md");
        const auto newPath = root.filePath("Docs/Renamed.md");
        const auto finalPath = root.filePath("Other/Renamed.md");
        writeNote(oldPath, "old");
        QVERIFY(capture(root.path(), oldPath).isEmpty());
        writeNote(oldPath, "new");
        QVERIFY(QFile::rename(oldPath, newPath));
        QVERIFY(LocalHistory::move(root.path(), oldPath, newPath).isEmpty());
        QVERIFY(QDir().rename(root.filePath("Docs"), root.filePath("Other")));
        QVERIFY(
            LocalHistory::move(root.path(), root.filePath("Docs"), root.filePath("Other")).isEmpty());
        const auto history = list(root.path(), finalPath);
        QCOMPARE(history.versions.size(), 1);
        QCOMPARE(preview(root.path(), finalPath, history.versions.first().id).text, "old");
    }

    void rejectsEscapesAndLinks() {
        QTemporaryDir root, outside;
        const auto note = root.filePath("Note.md");
        const auto other = outside.filePath("Other.md");
        writeNote(note, "local");
        writeNote(other, "elsewhere");
        QVERIFY(!capture(root.path(), other).isEmpty());
        QVERIFY(!capture(root.path(), root.filePath("folder/../Note.md")).isEmpty());
        QVERIFY(!capture(root.path(), root.filePath("_backups/Note.md")).isEmpty());
        std::error_code error;
        fs::create_directory_symlink(QFileInfo(outside.path()).filesystemFilePath(),
                                     QFileInfo(root.filePath("_backups")).filesystemFilePath(), error);
        if (!error) {
            QVERIFY(!capture(root.path(), note).isEmpty());
            QVERIFY(!QFileInfo::exists(outside.filePath(".history")));
        }
        const auto alias = root.filePath("Alias.md");
        fs::create_hard_link(QFileInfo(other).filesystemFilePath(),
                             QFileInfo(alias).filesystemFilePath(), error);
        if (!error)
            QVERIFY(!list(root.path(), alias).error.isEmpty());
    }

    void simultaneousSavesToDifferentFiles() {
        QTemporaryDir root;
        std::array<std::future<QString>, 6> saves;
        for (int i = 0; i < int(saves.size()); ++i) {
            const auto name = root.filePath("Docs/" + QString::number(i) + ".md");
            writeNote(name, QByteArray(128 * 1024, 'x'));
            saves[i] = std::async(std::launch::async,
                                  [base = root.path(), name] { return capture(base, name); });
        }
        for (auto &save : saves) {
            const auto error = save.get();
            QVERIFY2(error.isEmpty(), qPrintable(error));
        }
    }
};

QTEST_GUILESS_MAIN(LocalHistoryTest)
#include "local_history_test.moc"
