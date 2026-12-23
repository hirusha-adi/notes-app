#include "search/Replace.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>
#include <limits>

namespace {
using Search::Hit;
using Search::Transaction;

void write(const QString &path, const QByteArray &bytes) {
    QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
    QFile file(path);
    QVERIFY2(file.open(QIODevice::WriteOnly), qPrintable(file.errorString()));
    QCOMPARE(file.write(bytes), bytes.size());
}

QByteArray read(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        QTest::qFail(qPrintable(file.errorString()), __FILE__, __LINE__);
    return file.readAll();
}

Hit match(const QString &name, const QByteArray &data, qint64 offset = 0, qint64 length = 1) {
    Hit hit;
    hit.path = name;
    hit.offset = offset;
    hit.length = length;
    hit.line = 1;
    hit.digest = QCryptographicHash::hash(data, QCryptographicHash::Sha256);
    return hit;
}

void succeeds(const QString &error) { QVERIFY2(error.isEmpty(), qPrintable(error)); }
} // namespace

class ReplaceTest : public QObject {
    Q_OBJECT

    QTemporaryDir sandbox;

  private slots:
    void initTestCase() {
        QVERIFY(sandbox.isValid());
        for (const auto *name : {"TMPDIR", "TEMP", "TMP"})
            qputenv(name, QFile::encodeName(sandbox.path()));
    }

    void scannerOffsetsDriveSingleAndWorkspaceReplacements() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto a = root.filePath("index.md");
        const auto b = root.filePath("notes/Tasks.markdown");
        const auto bom = QByteArray::fromHex("efbbbf");
        const auto note = bom + "Plan for 🗺️ tomorrow\r\n🪐 plan\r\n";
        write(a, note);
        write(b, "é PLAN\n");
        Search::Query query;
        query.mode = Search::Mode::Regex;
        query.text = R"(plan\b)";
        const auto found = Search::run(root.path(), {"index.md", "notes/Tasks.markdown"}, query);
        QVERIFY2(found.error.isEmpty(), qPrintable(found.error));
        QCOMPARE(found.hits.size(), 3);
        Transaction single, all;
        succeeds(single.apply(root.path(), {found.hits.at(1)}, "$1"));
        QCOMPARE(read(a), bom + "Plan for 🗺️ tomorrow\r\n🪐 $1\r\n");
        QCOMPARE(read(b), "é PLAN\n");
        QVERIFY(!all.apply(root.path(), found.hits, "new").isEmpty());
        succeeds(single.undo());
        succeeds(all.apply(root.path(), found.hits, "new"));
        QCOMPARE(read(a), bom + "new for 🗺️ tomorrow\r\n🪐 new\r\n");
        QCOMPARE(read(b), "é new\n");
        succeeds(all.undo());
        QCOMPARE(read(a), note);
        QCOMPARE(read(b), "é PLAN\n");
    }

    void denseLineAtDefaultResultLimit() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto path = root.filePath("Many.md");
        const QByteArray old(10000, 'a');
        write(path, old);
        Search::Query query;
        query.mode = Search::Mode::Literal;
        query.text = "a";
        const auto result = Search::run(root.path(), {"Many.md"}, query);
        QCOMPARE(result.hits.size(), 10000);
        QVERIFY(!result.truncated);
        Transaction change;
        succeeds(change.apply(root.path(), result.hits, "é"));
        QCOMPARE(read(path), QByteArray("é").repeated(10000));
        succeeds(change.undo());
        QCOMPARE(read(path), old);
    }

    void multipleFilesAndUnsortedRanges() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QByteArray bom("\xef\xbb\xbf", 3);
        const auto original = bom + "🚀 abc\r\nabc\r\nuntouched\n";
        const QByteArray second("abc\r");
        const auto a = root.filePath("日本語/a.md");
        const auto b = root.filePath("b.MARKDOWN");
        write(a, original);
        write(b, second);
#ifndef Q_OS_WIN
        QVERIFY(QFile::setPermissions(a, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner |
                                             QFile::ReadGroup));
#endif
        const auto permissions = QFile::permissions(a);
        const QList<Hit> hits{match("日本語/a.md", original, original.lastIndexOf("abc"), 3),
                              match("b.MARKDOWN", second, 0, 3),
                              match("日本語/a.md", original, original.indexOf("abc"), 3)};
        Transaction change;
        succeeds(change.apply(root.path(), hits, "é\r\n$1\\猫"));
        QCOMPARE(change.paths(), QStringList({"b.MARKDOWN", "日本語/a.md"}));
        const auto expected = bom + "🚀 é\r\n$1\\猫\r\né\r\n$1\\猫\r\nuntouched\n";
        QCOMPARE(read(a), expected);
        QCOMPARE(read(b), "é\r$1\\猫\r");
        QCOMPARE(QFile::permissions(a), permissions);
        QVERIFY(!change.redo().isEmpty());
        succeeds(change.undo());
        QCOMPARE(read(a), original);
        QCOMPARE(read(b), second);
        QCOMPARE(QFile::permissions(a), permissions);
        QVERIFY(!change.undo().isEmpty());
        succeeds(change.redo());
        QCOMPARE(read(a), expected);
        QCOMPARE(read(b), "é\r$1\\猫\r");
        QCOMPARE(QFile::permissions(a), permissions);
    }

    void singleRangeNoOpAndDeletion() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto path = root.filePath("abc.md");
        write(path, "abc abc");
        const auto hit = match("abc.md", "abc abc", 4, 3);
        Transaction untouched, deletion;
        succeeds(untouched.apply(root.path(), {hit}, "abc"));
        QVERIFY(untouched.paths().isEmpty());
        succeeds(deletion.apply(root.path(), {hit}, {}));
        QCOMPARE(read(path), "abc ");
        succeeds(deletion.undo());
        QCOMPARE(read(path), "abc abc");
        succeeds(deletion.redo());
        QCOMPARE(read(path), "abc ");
    }

    void staleSearchAndLaterEditsAreProtected() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto a = root.filePath("a.md");
        const auto b = root.filePath("b.md");
        write(a, "cat");
        write(b, "dog");
        const QList<Hit> hits{match("a.md", "cat"), match("b.md", "cat")};
        Transaction change;
        QVERIFY(!change.apply(root.path(), hits, "r").isEmpty());
        QVERIFY(change.paths().isEmpty());
        QCOMPARE(read(a), "cat");
        QCOMPARE(read(b), "dog");

        write(b, "cat");
        succeeds(change.apply(root.path(), hits, "r"));
        write(b, "bat");
        QVERIFY(!change.undo().isEmpty());
        QCOMPARE(read(a), "rat");
        QCOMPARE(read(b), "bat");
        write(b, "rat");
        succeeds(change.undo());
        write(a, "mat");
        QVERIFY(!change.redo().isEmpty());
        QCOMPARE(read(a), "mat");
        QCOMPARE(read(b), "cat");
        write(a, "cat");
        succeeds(change.redo());
        QCOMPARE(read(a), "rat");
        QCOMPARE(read(b), "rat");
    }

    void invalidRangesAndText() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto path = root.filePath("note.md");
        const QByteArray text("\xef\xbb\xbf"
                              "éabcd\r\n");
        write(path, text);
        const auto hit = [&](qint64 offset, qint64 length) {
            return match("note.md", text, offset, length);
        };
        const QList<QList<Hit>> cases{{},
                                      {hit(-1, 1)},
                                      {hit(0, 3)},
                                      {hit(4, 1)},
                                      {hit(3, 1)},
                                      {hit(5, 0)},
                                      {hit(5, -1)},
                                      {hit(5, 2), hit(6, 2)},
                                      {hit(9, 1)},
                                      {hit(5, std::numeric_limits<qint64>::max())},
                                      {hit(std::numeric_limits<qint64>::max(), 1)}};
        for (const auto &invalid : cases) {
            QVERIFY(!Transaction().apply(root.path(), invalid, "oops").isEmpty());
            QCOMPARE(read(path), text);
        }
        for (const auto &invalid : {QString(QChar::Null), QString(QChar(0xd800))})
            QVERIFY(!Transaction().apply(root.path(), {hit(5, 1)}, invalid).isEmpty());
        for (const auto &data : {QByteArray("a\0x", 3), QByteArray("a\xff"), QByteArray("a\xc3")}) {
            write(path, data);
            QVERIFY(!Transaction().apply(root.path(), {match("note.md", data)}, "x").isEmpty());
            QCOMPARE(read(path), data);
        }
    }

    void protectsReservedAndEscapingPaths() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto work = root.filePath("work");
        const auto outside = root.filePath("outside.md");
        write(outside, "source");
        write(work + "/note.md", "source");
        for (const auto &name :
             {".git/test.md", ".hidden.md", "_backups/old.md", "_images/x.md", "x.txt"})
            write(work + "/" + name, "source");
        for (const auto &name :
             QStringList{"../outside.md", outside, "sub/../note.md", "./note.md", ".git/test.md",
                         ".hidden.md", "_backups/old.md", "_images/x.md", "x.txt", "..\\outside.md"}) {
            QVERIFY(!Transaction().apply(work, {match(name, "source")}, "bad").isEmpty());
        }
        QCOMPARE(read(outside), "source");
        QCOMPARE(read(work + "/note.md"), "source");
        QCOMPARE(read(work + "/_backups/old.md"), "source");
#ifndef Q_OS_WIN
        QVERIFY(QFile::link(outside, work + "/alias.md"));
        QVERIFY(QFile::link(root.path(), work + "/folder"));
        for (const auto &name : {"alias.md", "folder/outside.md"})
            QVERIFY(!Transaction().apply(work, {match(name, "source")}, "bad").isEmpty());
        Transaction change;
        succeeds(change.apply(work, {match("note.md", "source")}, "x"));
        QVERIFY(QFile::remove(work + "/note.md"));
        write(outside, "xource");
        QVERIFY(QFile::link(outside, work + "/note.md"));
        QVERIFY(!change.undo().isEmpty());
        QCOMPARE(read(outside), "xource");
#endif
    }

    void rollbackAfterSnapshotFailure() {
        // Simulate damaged temporary storage on the second file. Only inspect
        // the private test sandbox, even if Qt caches a system temp path.
        if (QDir::temp().canonicalPath() != QDir(sandbox.path()).canonicalPath())
            QSKIP("The platform caches its temporary directory");
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto a = root.filePath("a.md");
        const auto b = root.filePath("b.md");
        write(a, "cat");
        write(b, "cat");
        Transaction change;
        succeeds(change.apply(root.path(), {match("a.md", "cat"), match("b.md", "cat")}, "r"));
        const auto snapshots =
            QDir(sandbox.path())
                .entryList({".vesper-replace-*"}, QDir::Dirs | QDir::Hidden | QDir::NoSymLinks);
        QCOMPARE(snapshots.size(), 1);
        const auto damaged = sandbox.filePath(snapshots.first() + "/before/b.md");
        QCOMPARE(read(damaged), "cat");
        write(damaged, "bad");
        QVERIFY(!change.undo().isEmpty());
        QCOMPARE(read(a), "rat");
        QCOMPARE(read(b), "rat");
        write(damaged, "cat");
        succeeds(change.undo());
        QCOMPARE(read(a), "cat");
        QCOMPARE(read(b), "cat");
    }

    void chunkBoundariesAndLargeOffsets() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto path = root.filePath("big.md");
        const auto first = QByteArray(256 * 1024 - 1, 'a') + "🪐";
        const auto middle = QByteArray(256 * 1024 - 4, 'z') + "\r\n";
        const auto last = QByteArray(2 * 1024 * 1024, 'b');
        const auto bytes = first + middle + last + "old";
        write(path, bytes);
        Transaction change;
        succeeds(change.apply(root.path(), {match("big.md", bytes, bytes.size() - 3, 3)}, "x\ny"));
        QCOMPARE(read(path), first + middle + last + "x\r\ny");
        succeeds(change.undo());
        QCOMPARE(read(path), bytes);
    }
};
QTEST_GUILESS_MAIN(ReplaceTest)
#include "replace_test.moc"
