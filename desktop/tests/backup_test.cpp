#include "backups/Backups.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>
#include <filesystem>
#ifndef Q_OS_WIN
#include <sys/stat.h>
#endif

namespace {
using namespace Backups;
namespace fs = std::filesystem;

void put(const QString &path, const QByteArray &contents) {
    QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
    QFile file(path);
    QVERIFY2(file.open(QIODevice::WriteOnly), qPrintable(file.errorString()));
    QCOMPARE(file.write(contents), contents.size());
}

QByteArray read(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

QString folder(const QTemporaryDir &root, const Snapshot &snapshot) {
    return root.filePath("_backups/" + snapshot.id);
}

// Re-date a fixture and rebuild the matching manifest id. Filesystem timestamps
// are deliberately left current, as if the archive had been moved to another disk.
void age(const QTemporaryDir &root, Snapshot &snapshot, int hours) {
    const auto previous = folder(root, snapshot);
    auto meta = QJsonDocument::fromJson(read(previous + "/manifest.json")).object();
    snapshot.created = snapshot.created.addSecs(-3600 * hours);
    meta.insert("created", snapshot.created.toString(Qt::ISODateWithMs));
    const auto json = QJsonDocument(meta).toJson(QJsonDocument::Compact);
    const auto tag = QCryptographicHash::hash(json, QCryptographicHash::Sha256).toHex().left(32);
    snapshot.id = snapshot.created.toString("yyyyMMdd-HHmmss-zzz-") + QString::fromLatin1(tag);
    put(previous + "/manifest.json", json);
    QVERIFY(QDir().rename(previous, folder(root, snapshot)));
}

bool sameFile(const QString &a, const QString &b) {
    return fs::equivalent(QFileInfo(a).filesystemFilePath(), QFileInfo(b).filesystemFilePath());
}
} // namespace

class BackupTest : public QObject {
    Q_OBJECT

  private slots:
    void restoresAllDataAndPreservesHistory() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QString error;
        QVERIFY(list(root.path(), &error).isEmpty());
        QVERIFY(error.isEmpty());
        QVERIFY(!QFileInfo::exists(root.filePath("_backups")));
        put(root.filePath(".git/HEAD"), "original");
        put(root.filePath("repo/.git"), "gitdir: old");
        put(root.filePath("_backups/unmanaged.md"), "untouched");
        const auto note = root.filePath("repo/こんにちは.md");
        put(note, "Hello!");
        put(root.filePath("repo/_backups/file"), "nested");
        put(root.filePath("config.json"), "{}");
        put(root.filePath(".gitignore"), "/_backups/");
        put(root.filePath(".hidden/data"), "notes");
        put(root.filePath("_images/p.png"), QByteArray("a\0b", 3));
        put(root.filePath("empty"), {});
        QVERIFY(QDir().mkpath(root.filePath("empty folder/leaf")));

        const auto original = create(root.path(), Kind::Manual, 1);
        QVERIFY2(original.error.isEmpty(), qPrintable(original.error));
        QVERIFY(original.warning.isEmpty());
        QCOMPARE(original.snapshot.files, 7);
        QCOMPARE(original.snapshot.bytes, 32);
        const auto files = folder(root, original.snapshot) + "/files/";
        QVERIFY(!QFileInfo::exists(files + "_backups"));
        QVERIFY(!QFileInfo::exists(files + ".git"));
        QVERIFY(!QFileInfo::exists(files + "repo/.git"));
        QVERIFY(QFileInfo(files + "empty folder/leaf").isDir());
        QCOMPARE(read(files + "_images/p.png"), QByteArray("a\0b", 3));
        QVERIFY(verify(root.path(), original.snapshot.id).error.isEmpty());

        put(root.filePath(".git/HEAD"), "new history");
        put(root.filePath("repo/.git"), "gitdir: new");
        put(note, "edited in place");
        put(root.filePath("config.json"), "{\"key\":true}");
        put(root.filePath("extra.md"), "keep in safety");
        QVERIFY(QFile::remove(root.filePath("empty")));
        put(root.filePath("empty/changed"), "file became a directory");
        QVERIFY(QDir(root.filePath("empty folder")).removeRecursively());
        put(root.filePath("empty folder"), "directory became a file");
        QCOMPARE(read(files + "repo/こんにちは.md"), "Hello!");

        const auto restored = restore(root.path(), original.snapshot.id);
        QVERIFY2(restored.error.isEmpty(), qPrintable(restored.error));
        QVERIFY(restored.workspaceChanged);
        QCOMPARE(restored.snapshot.kind, Kind::Safety);
        const auto safety = folder(root, restored.snapshot) + "/files/";
        QCOMPARE(read(safety + "repo/こんにちは.md"), "edited in place");
        QCOMPARE(read(safety + "extra.md"), "keep in safety");
        QVERIFY(verify(root.path(), restored.snapshot.id).error.isEmpty());
        QCOMPARE(read(note), "Hello!");
        QCOMPARE(read(root.filePath("config.json")), "{}");
        QCOMPARE(read(root.filePath(".git/HEAD")), "new history");
        QCOMPARE(read(root.filePath("repo/.git")), "gitdir: new");
        QCOMPARE(read(root.filePath("_backups/unmanaged.md")), "untouched");
        QVERIFY(!QFileInfo::exists(root.filePath("extra.md")));
        QVERIFY(QFileInfo(root.filePath("empty")).isFile());
        QVERIFY(QFileInfo(root.filePath("empty folder/leaf")).isDir());
        QVERIFY(!sameFile(note, files + "repo/こんにちは.md"));
        const auto undo = restore(root.path(), restored.snapshot.id);
        QVERIFY2(undo.error.isEmpty(), qPrintable(undo.error));
        QCOMPARE(read(note), "edited in place");
        QCOMPARE(read(root.filePath("extra.md")), "keep in safety");
        QCOMPARE(list(root.path()).size(), 3);
    }

    void dedupChecksContentsAndNeverLinksLiveFiles() {
        QTemporaryDir root;
        const auto path = root.filePath("big.md");
        auto data = QByteArray(1024 * 1024 + 8, 'a');
        put(path, data);
        const auto first = create(root.path(), Kind::Manual, 0);
        const auto second = create(root.path(), Kind::Manual, 0);
        QVERIFY2(first.error.isEmpty(), qPrintable(first.error));
        QVERIFY2(second.error.isEmpty(), qPrintable(second.error));
        const auto one = folder(root, first.snapshot) + "/files/big.md";
        const auto two = folder(root, second.snapshot) + "/files/big.md";
        QVERIFY(!sameFile(one, path));
        QVERIFY(!sameFile(two, path));
        std::error_code unsupported;
        const auto probe = root.filePath("_backups/probe");
        fs::create_hard_link(QFileInfo(one).filesystemFilePath(), QFileInfo(probe).filesystemFilePath(),
                             unsupported);
        if (!unsupported) {
            QVERIFY(sameFile(one, two));
            QVERIFY(QFile::remove(probe));
        }
        const auto source = QFileInfo(path).filesystemFilePath();
        const auto time = fs::last_write_time(source);
        data.back() = 'x';
        put(path, data);
        fs::last_write_time(source, time);
        const auto third = create(root.path(), Kind::Manual, 0);
        QVERIFY2(third.error.isEmpty(), qPrintable(third.error));
        QCOMPARE(read(one).back(), 'a');
        QCOMPARE(read(two).back(), 'a');
        QCOMPARE(read(folder(root, third.snapshot) + "/files/big.md"), data);
        QVERIFY(Backups::remove(root.path(), first.snapshot.id).error.isEmpty());
        QVERIFY(verify(root.path(), second.snapshot.id).error.isEmpty());
        QCOMPARE(list(root.path()).first().id, third.snapshot.id);
    }

    void neverPropagatesArchiveHardLinksIntoNewBackups() {
        QTemporaryDir root;
        put(root.filePath("original.md"), "before");
        const auto first = create(root.path(), Kind::Manual, 1);
        QVERIFY2(first.error.isEmpty(), qPrintable(first.error));
        const auto archived = folder(root, first.snapshot) + "/files/original.md";
        const auto alias = root.filePath("alias.md");
        std::error_code error;
        fs::create_hard_link(QFileInfo(archived).filesystemFilePath(),
                             QFileInfo(alias).filesystemFilePath(), error);
        if (error)
            QSKIP("Hard links are unavailable");
        const auto next = create(root.path(), Kind::Manual, 1);
        QVERIFY2(next.error.isEmpty(), qPrintable(next.error));
        put(alias, "after");
        QVERIFY(verify(root.path(), next.snapshot.id).error.isEmpty());
    }

    void pruneOnlyManagedAutomaticCopies() {
        QTemporaryDir root;
        put(root.filePath("_backups/personal/file"), "private");
        put(root.filePath("file.md"), "test");
        auto manual = create(root.path(), Kind::Manual);
        auto safety = create(root.path(), Kind::Safety);
        auto old = create(root.path(), Kind::Automatic);
        auto recent = create(root.path(), Kind::Automatic);
        QVERIFY2(recent.error.isEmpty(), qPrintable(recent.error));
        age(root, manual.snapshot, 61);
        age(root, safety.snapshot, 60);
        age(root, old.snapshot, 49);
        age(root, recent.snapshot, 47);
        QVERIFY(create(root.path(), Kind::Automatic).error.isEmpty());
        QCOMPARE(list(root.path()).size(), 4);
        QVERIFY(!QFileInfo::exists(folder(root, old.snapshot)));
        QVERIFY(verify(root.path(), recent.snapshot.id).error.isEmpty());
        QVERIFY(verify(root.path(), manual.snapshot.id).error.isEmpty());
        QVERIFY(verify(root.path(), safety.snapshot.id).error.isEmpty());
        const auto extra = folder(root, recent.snapshot) + "/files/extra";
        put(extra, "do not erase");
        const auto next = create(root.path(), Kind::Automatic, 1);
        QVERIFY(next.error.isEmpty());
        QVERIFY(!next.warning.isEmpty());
        QVERIFY(!Backups::remove(root.path(), recent.snapshot.id).error.isEmpty());
        QVERIFY(!Backups::remove(root.path(), "personal").error.isEmpty());
        QCOMPARE(read(extra), "do not erase");
        QCOMPARE(read(root.filePath("_backups/personal/file")), "private");
    }

    void corruptionAndPathTraversalCannotReplaceLiveFiles() {
        QTemporaryDir root;
        const auto note = root.filePath("note.md");
        put(note, "original");
        const auto created = create(root.path(), Kind::Manual, 1);
        const auto dir = folder(root, created.snapshot);
        put(note, "current");
        put(dir + "/files/note.md", "damaged!");
        const auto id = created.snapshot.id;
        QVERIFY(!verify(root.path(), id).error.isEmpty());
        QVERIFY(!restore(root.path(), id).error.isEmpty());
        QCOMPARE(read(note), "current");
        QCOMPARE(list(root.path()).size(), 1);
        put(dir + "/files/note.md", "original");
        QVERIFY(verify(root.path(), id).error.isEmpty());
        for (const auto &bad : QStringList{"..", "../_backups/" + id, id + "/.", dir}) {
            QVERIFY(!Backups::remove(root.path(), bad).error.isEmpty());
            QVERIFY(!restore(root.path(), bad).error.isEmpty());
        }
        put(dir + "/manifest.json", "{}");
        QVERIFY(!verify(root.path(), id).error.isEmpty());
        QVERIFY(!restore(root.path(), id).error.isEmpty());
        QVERIFY(!Backups::remove(root.path(), id).error.isEmpty());
        QVERIFY(list(root.path()).isEmpty());
        QCOMPARE(read(note), "current");
    }

    void protectedPathConflictRollsBack() {
        QTemporaryDir root;
        put(root.filePath("file.md"), "before");
        put(root.filePath("nested"), "was a file");
        const auto old = create(root.path(), Kind::Manual, 1);
        QVERIFY(old.error.isEmpty());
        QVERIFY(QFile::remove(root.filePath("nested")));
        put(root.filePath("nested/.git/HEAD"), "history");
        put(root.filePath("nested/live.md"), "untouched");
        put(root.filePath("file.md"), "after");
        const auto result = restore(root.path(), old.snapshot.id);
        QVERIFY(!result.error.isEmpty());
        QVERIFY(!result.workspaceChanged);
        QCOMPARE(result.snapshot.kind, Kind::Safety);
        QVERIFY(verify(root.path(), result.snapshot.id).error.isEmpty());
        QCOMPARE(read(root.filePath("file.md")), "after");
        QCOMPARE(read(root.filePath("nested/live.md")), "untouched");
        QCOMPARE(read(root.filePath("nested/.git/HEAD")), "history");
    }

    void cancellationAndExclusiveAccess() {
        QTemporaryDir root;
        put(root.filePath("big.md"), QByteArray(4 * 1024 * 1024, 'x'));
        Result blocked;
        int calls = 0;
        const auto result = create(root.path(), Kind::Automatic, 1, [&] {
            if (++calls == 1)
                blocked = create(root.path(), Kind::Manual, 1);
            return calls > 8;
        });
        QVERIFY(!result.error.isEmpty());
        QVERIFY(!blocked.error.isEmpty());
        QVERIFY(list(root.path()).isEmpty());
        const QDir backups(root.filePath("_backups"));
        QCOMPARE(backups.entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot),
                 QStringList{".gitignore"});
        QCOMPARE(read(backups.filePath(".gitignore")), "*\n");
        QVERIFY(!QFileInfo::exists(root.filePath(".gitignore")));
        QVERIFY(create(root.path(), Kind::Manual, 1).error.isEmpty());
    }

#ifndef Q_OS_WIN
    void noFollowingSymlinksOrSpecialFiles() {
        QTemporaryDir root, outside;
        const auto other = outside.filePath("other.md");
        put(other, "outside");
        const auto hidden = root.filePath("_backups");
        QVERIFY(QFile::link(outside.path(), hidden));
        QVERIFY(!create(root.path(), Kind::Manual, 1).error.isEmpty());
        QVERIFY(QFile::remove(hidden));
        const auto note = root.filePath("nested/note.md");
        put(note, "data");
        const auto special = root.filePath("nested/pipe");
        QVERIFY(::mkfifo(QFile::encodeName(special).constData(), 0600) == 0);
        QVERIFY(QFile::link(outside.path(), root.filePath("nested/link")));
        QVERIFY(QFile::link(other, root.filePath("external.md")));
        const auto snapshot = create(root.path(), Kind::Manual, 0);
        QVERIFY2(snapshot.error.isEmpty(), qPrintable(snapshot.error));
        QVERIFY(!snapshot.warning.isEmpty());
        QCOMPARE(snapshot.snapshot.files, 1);
        put(note, "changed");
        const auto restored = restore(root.path(), snapshot.snapshot.id);
        QVERIFY2(restored.error.isEmpty(), qPrintable(restored.error));
        QCOMPARE(read(note), "data");
        QVERIFY(QFileInfo(root.filePath("nested/link")).isSymLink());
        QVERIFY(QFileInfo(root.filePath("external.md")).isSymLink());
        QVERIFY(fs::is_fifo(QFileInfo(special).filesystemFilePath()));
        const auto files = folder(root, snapshot.snapshot) + "/files";
        QVERIFY(QDir(files).removeRecursively());
        QVERIFY(QFile::link(outside.path(), files));
        QVERIFY(!restore(root.path(), snapshot.snapshot.id).error.isEmpty());
        QVERIFY(!Backups::remove(root.path(), snapshot.snapshot.id).error.isEmpty());
        QCOMPARE(read(other), "outside");
    }
#endif
};
QTEST_GUILESS_MAIN(BackupTest)
#include "backup_test.moc"
