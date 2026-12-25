#include "storage/NoteFile.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

class StorageTest : public QObject {
    Q_OBJECT

    QTemporaryDir directory;
    const QString path = directory.filePath(QStringLiteral("My notes — 日本語.md"));
    static constexpr qint64 page = NoteFile::PageBytes;

    void write(const QByteArray &data) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(data), data.size());
    }

    QByteArray contents() {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            return {};
        return file.readAll();
    }

  private slots:
    void opensEmptyAndUnicode() {
        QVERIFY(!NoteFile::load(path).error.isEmpty());
        write({});
        auto note = NoteFile::load(path);
        QVERIFY2(note.error.isEmpty(), qPrintable(note.error));
        QVERIFY(!note.paged());
        QVERIFY(note.text.isEmpty());
        QVERIFY(!note.changedOnDisk());

        write("\xef\xbb\xbf# Coffee ☕\r\nこれは日本語です\r\n");
        QVERIFY(note.changedOnDisk());
        note = NoteFile::load(path);
        QVERIFY2(note.error.isEmpty(), qPrintable(note.error));
        QCOMPARE(note.start, 0);
        QCOMPARE(note.end, contents().size());
        QCOMPARE(note.text, QStringLiteral("# Coffee ☕\nこれは日本語です\n"));
    }

    void rejectsBinaryAndMalformedUnicode() {
        for (const QByteArray &data :
             {QByteArray("a\0b", 3), QByteArray("\xff"), QByteArray("bad\xf0")}) {
            write(data);
            QVERIFY(!NoteFile::load(path).error.isEmpty());
            QCOMPARE(contents(), data);
        }
    }

    void preservesEncodingAcrossSaves() {
        write("\xef\xbb\xbf# Coffee ☕\r\nこれは日本語です\r\n");
        auto note = NoteFile::load(path);
        note = note.save(note.text + QStringLiteral("B 🐝\n"));
        QVERIFY2(note.error.isEmpty(), qPrintable(note.error));
        QVERIFY(!note.changedOnDisk());
        QCOMPARE(contents(), QByteArray("\xef\xbb\xbf# Coffee ☕\r\nこれは日本語です\r\nB 🐝\r\n"));
        QCOMPARE(note.end, contents().size());
        QCOMPARE(note.text, NoteFile::load(path).text);

        note = note.save(QString());
        QVERIFY2(note.error.isEmpty(), qPrintable(note.error));
        QCOMPARE(contents(), QByteArray("\xef\xbb\xbf"));
        note = note.save(QStringLiteral("A\n"));
        QCOMPARE(contents(), QByteArray("\xef\xbb\xbf"
                                        "A\r\n"));
        QVERIFY(!note.save(QString(QChar(0xd800))).error.isEmpty());
        QVERIFY(!note.save(QString(QChar::Null)).error.isEmpty());
        QCOMPARE(contents(), QByteArray("\xef\xbb\xbf"
                                        "A\r\n"));
    }

    void preventsSilentConflicts() {
        write("Mine");
        auto note = NoteFile::load(path);
        write("Lost"); // same length, possibly the same filesystem timestamp
        QVERIFY(!note.save(QStringLiteral("Mine again")).error.isEmpty());
        QCOMPARE(contents(), QByteArray("Lost"));
        note = note.save(QStringLiteral("Mine again"), true);
        QVERIFY2(note.error.isEmpty(), qPrintable(note.error));
        QCOMPARE(contents(), QByteArray("Mine again"));
        QVERIFY(!note.changedOnDisk());
        QVERIFY(QFile::remove(path));
        QVERIFY(note.changedOnDisk());
        QVERIFY(!note.save(QStringLiteral("My note")).error.isEmpty());
        QVERIFY(!QFile::exists(path));

        write(QByteArray(page * 3, 'a'));
        note = NoteFile::load(path, page);
        write("replacement");
        QVERIFY(!note.save(QStringLiteral("My note"), true).error.isEmpty());
        QVERIFY(!note.adjacent(false).error.isEmpty());
        QCOMPARE(contents(), QByteArray("replacement"));
    }

    void editsOnlyOneSpanAndTracksChangedBoundaries() {
        const QByteArray data = QByteArray("A line of text\r\n").repeated(page / 3);
        write(data);
        const auto first = NoteFile::load(path);
        const auto second = first.adjacent(true);
        const auto third = second.adjacent(true);
        // Start from a page with both earlier and later pages already visited.
        auto edited = third.adjacent(false).save(QStringLiteral("🪐\n"));
        QVERIFY2(edited.error.isEmpty(), qPrintable(edited.error));
        QCOMPARE(contents(), data.left(second.start) + "🪐\r\n" + data.mid(second.end));
        QCOMPARE(edited.end, edited.start + 6);
        QCOMPARE(edited.size, contents().size());
        QCOMPARE(edited.adjacent(false).text, first.text);
        QCOMPARE(edited.adjacent(true).text, third.text);
        QCOMPARE(edited.adjacent(true).adjacent(false).text, edited.text);
        QCOMPARE(edited.adjacent(false).adjacent(true).text, edited.text);

        edited = edited.save(QString(page + 100, 'a'));
        QVERIFY2(edited.error.isEmpty(), qPrintable(edited.error));
        QCOMPARE(contents(),
                 data.left(second.start) + QByteArray(page + 100, 'a') + data.mid(second.end));
        QCOMPARE(edited.adjacent(true).start, edited.end);
        QCOMPARE(edited.adjacent(true).text, third.text);

        edited = edited.save(QString());
        QVERIFY2(edited.error.isEmpty(), qPrintable(edited.error));
        QCOMPARE(contents(), data.left(second.start) + data.mid(second.end));
        QCOMPARE(edited.adjacent(false).adjacent(true).text, third.text);
        QCOMPARE(edited.adjacent(true).adjacent(false).text, first.text);
    }

    void jumpsAndNavigatesByLine() {
        const QByteArray data = QByteArray("A line of text\r\n").repeated(page / 3);
        write(data);
        auto note = NoteFile::load(path);
        QVERIFY(note.paged());
        QString assembled;
        while (true) {
            QVERIFY2(note.error.isEmpty(), qPrintable(note.error));
            QCOMPARE(data.at(note.end - 1), '\n');
            QVERIFY(note.end > note.start && note.end <= note.size);
            QCOMPARE(NoteFile::load(path, note.end - 1).start, note.start);
            assembled += note.text;
            if (note.end == note.size)
                break;
            const auto next = note.adjacent(true);
            QCOMPARE(next.start, note.end);
            QCOMPARE(NoteFile::load(path, note.end).start, next.start);
            QCOMPARE(next.previousOffset(), note.start);
            QCOMPARE(next.adjacent(false).text, note.text);
            note = next;
        }
        QCOMPARE(assembled.replace(QStringLiteral("\n"), QStringLiteral("\r\n")).toUtf8(), data);
        QCOMPARE(NoteFile::load(path, data.size()).start, note.start);
    }

    void absoluteLineNumbers() {
        // The first CRLF straddles two reads. The next lines mix all three
        // supported line endings and UTF-8 text with a BOM.
        QByteArray prefix("\xef\xbb\xbf");
        prefix += QByteArray(128 * 1024 - prefix.size() - 1, 'a');
        prefix += "\r\nbravo\rc\n\r\r\n🍵 ";
        prefix += QByteArray(page - prefix.size() - 1, 'b') + '\n';
        write(prefix + QByteArray(page, 'c'));
        const auto first = NoteFile::load(path);
        const auto second = NoteFile::load(path, page);
        QCOMPARE(first.firstLineNumber(), 1);
        QCOMPARE(second.start, page);
        QVERIFY(!second.startsMidLine);
        QCOMPARE(second.firstLineNumber(), 7);
        QCOMPARE(second.firstLineNumber(), first.text.count('\n') + 1);
        int reads = 0;
        QCOMPARE(second.firstLineNumber([&reads] { return ++reads == 2; }), 0);
        QCOMPARE(reads, 2);
        write("replaced externally");
        QCOMPARE(second.firstLineNumber(), 0);
    }

    void neverSplitsUtf8OrDropsMidFileBom() {
        const QByteArray data = "A" + QByteArray("🌏").repeated(page);
        write(data);
        auto note = NoteFile::load(path);
        QByteArray assembled;
        while (true) {
            QVERIFY2(note.error.isEmpty(), qPrintable(note.error));
            QVERIFY(note.end > note.start && note.end <= note.size);
            QCOMPARE(note.firstLineNumber(), 1);
            QCOMPARE(note.startsMidLine, note.start > 0);
            assembled += note.text.toUtf8();
            if (note.end == note.size)
                break;
            note = note.adjacent(true);
        }
        QCOMPARE(assembled, data);

        write(QByteArray(page, 'A') + "\xef\xbb\xbf" + QByteArray(page, 'B'));
        QCOMPARE(NoteFile::load(path, page).text.front(), QChar::ByteOrderMark);
    }
};

QTEST_GUILESS_MAIN(StorageTest)
#include "storage_test.moc"
