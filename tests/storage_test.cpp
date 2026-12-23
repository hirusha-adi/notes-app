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

    void neverSplitsUtf8OrDropsMidFileBom() {
        const QByteArray data = "A" + QByteArray("🌏").repeated(page);
        write(data);
        auto note = NoteFile::load(path);
        QByteArray assembled;
        while (true) {
            QVERIFY2(note.error.isEmpty(), qPrintable(note.error));
            QVERIFY(note.end > note.start && note.end <= note.size);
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
