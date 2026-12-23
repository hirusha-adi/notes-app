#include "images/Images.h"

#include <QCryptographicHash>
#include <QTemporaryDir>
#include <QtConcurrentRun>
#include <QtTest>

class ImagesTest : public QObject {
    Q_OBJECT

  private slots:
    void markdown() {
        auto plain = Images::parse("  ![My lake](../_images/Lake%20view.png) ");
        QVERIFY(plain);
        QCOMPARE(plain->alt, "My lake");
        QCOMPARE(plain->url, "../_images/Lake%20view.png");
        QCOMPARE(plain->width, 0);
        QCOMPARE(plain->alignment, Qt::AlignLeft);
        QCOMPARE(Images::serialize(*plain), "![My lake](../_images/Lake%20view.png)");

        for (auto alignment : {Qt::AlignLeft, Qt::AlignHCenter, Qt::AlignRight}) {
            for (int width : {0, 460}) {
                Images::Reference ref{"Blue [lake] | right\\trail|90", "photo.png", width, alignment};
                auto parsed = Images::parse(Images::serialize(ref));
                QVERIFY(parsed);
                QCOMPARE(parsed->alt, ref.alt);
                QCOMPARE(parsed->url, ref.url);
                QCOMPARE(parsed->alignment, alignment);
                QCOMPARE(parsed->width, width);
            }
        }
        auto sized = Images::parse("![Lake|240|center](<images/a b.png>)");
        QVERIFY(sized);
        QCOMPARE(sized->alt, "Lake");
        QCOMPARE(sized->url, "images/a b.png");
        QCOMPARE(sized->width, 240);
        QCOMPARE(sized->alignment, Qt::AlignHCenter);
        QVERIFY(!Images::parse("![broken("));
        QVERIFY(!Images::parse("text ![inline](path)"));
        QVERIFY(!Images::parse("![](one.png) ![](two.png)"));
        QVERIFY(!Images::parse("![]()"));
    }

    void thumbnailBounds() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const auto source = temp.filePath("image.png");
        QImage image(400, 200, QImage::Format_ARGB32);
        image.fill(Qt::blue);
        QVERIFY(image.save(source));
        QCOMPARE(Images::preview(source, 500, 500).size(), QSize(400, 200));
        QCOMPARE(Images::preview(source, 100, 100).size(), QSize(100, 50));
        QCOMPARE(Images::preview(source, 400, 80).size(), QSize(160, 80));
        QVERIFY(Images::preview(source, 0, 200).isNull());
        QVERIFY(Images::preview(temp.path(), 20, 20).isNull());
        QFile invalid(source);
        QVERIFY(invalid.open(QIODevice::WriteOnly));
        invalid.write("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"10\" height=\"10\"></svg>");
        invalid.close();
        QVERIFY(Images::preview(source, 20, 20).isNull());
    }

    void preservesOriginalAndDeduplicates() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QDir root(temp.filePath("vault"));
        QVERIFY(root.mkpath("Food/Italy"));
        const auto note = root.filePath("Food/Italy/Dinner.md");
        const auto source = temp.filePath("Pasta #1 (é).png");
        QImage image(100, 50, QImage::Format_ARGB32);
        image.fill(Qt::red);
        QVERIFY(image.save(source));

        QFile original(source);
        QVERIFY(original.open(QIODevice::ReadOnly));
        const auto bytes = original.readAll();
        const auto hash =
            QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
        const auto first = Images::importFile(root.path(), note, source);
        QVERIFY2(first.error.isEmpty(), qPrintable(first.error));
        const auto ref = Images::parse(first.markdown);
        QVERIFY(ref);
        QCOMPARE(ref->url, "../../_images/" + hash + "-Pasta%20%231%20%28%C3%A9%29.png");
        const auto stored = root.filePath("_images/" + hash + "-Pasta #1 (é).png");
        QCOMPARE(Images::resolve(root.path(), note, ref->url), QFileInfo(stored).canonicalFilePath());
        QFile result(stored);
        QVERIFY(result.open(QIODevice::ReadOnly));
        QCOMPARE(result.readAll(), bytes);
        result.close();

        const auto copy = temp.filePath("another name.png");
        QVERIFY(QFile::copy(source, copy));
        const auto second = Images::importFile(root.path(), root.filePath("Lunch.md"), copy);
        QVERIFY2(second.error.isEmpty(), qPrintable(second.error));
        const auto reused = Images::parse(second.markdown);
        QVERIFY(reused);
        QCOMPARE(reused->url, ref->url.mid(6));
        const QDir images(root.filePath("_images"));
        QCOMPARE(images.entryList(QDir::Files | QDir::Hidden).size(), 1);

        // The prefix still matches, but the file now contains unrelated data of
        // exactly the same size. Preserve it, and generate a noncolliding name.
        QVERIFY(result.open(QIODevice::WriteOnly));
        QCOMPARE(result.write(QByteArray(bytes.size(), 'A')), bytes.size());
        result.close();
        const auto replacement = Images::importFile(root.path(), note, source);
        QVERIFY2(replacement.error.isEmpty(), qPrintable(replacement.error));
        QVERIFY(replacement.markdown.contains("-2.png)"));
        QVERIFY(result.open(QIODevice::ReadOnly));
        QCOMPARE(result.readAll(), QByteArray(bytes.size(), 'A'));
        QCOMPARE(images.entryList(QDir::Files | QDir::Hidden).size(), 2);
    }

    void concurrentClipboardImports() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const auto root = temp.path();
        const auto note = temp.filePath("entry.md");
        QImage image(35, 50, QImage::Format_ARGB32);
        image.fill(Qt::yellow);
        auto a = QtConcurrent::run(Images::importImage, root, note, image);
        auto b = QtConcurrent::run(Images::importImage, root, note, image);
        const auto first = a.result();
        const auto second = b.result();
        QVERIFY2(first.error.isEmpty(), qPrintable(first.error));
        QVERIFY2(second.error.isEmpty(), qPrintable(second.error));
        QCOMPARE(first.markdown, second.markdown);
        const auto ref = Images::parse(first.markdown);
        QVERIFY(ref);
        QVERIFY(ref->url.endsWith("-clipboard.png"));
        QCOMPARE(Images::preview(Images::resolve(root, note, ref->url), 50, 50), image);
        QCOMPARE(QDir(temp.filePath("_images")).entryList(QDir::Files | QDir::Hidden).size(), 1);
    }

    void invalidImports() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QDir root(temp.filePath("vault"));
        QVERIFY(root.mkpath("."));
        const auto note = root.filePath("entry.md");
        const auto invalid = temp.filePath("text.png");
        QFile file(invalid);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("This is not a PNG.");
        file.close();
        QVERIFY(!Images::importFile(root.path(), note, invalid).error.isEmpty());
        QVERIFY(!Images::importImage(root.path(), note, {}).error.isEmpty());
        QImage image(1, 1, QImage::Format_ARGB32);
        image.fill(Qt::blue);
        QVERIFY(!Images::importImage(root.path(), temp.filePath("outside.md"), image).error.isEmpty());
        QVERIFY(!root.exists("_images"));
#ifdef Q_OS_UNIX
        QVERIFY(QFile::link(temp.path(), root.filePath("_images")));
        QVERIFY(!Images::importImage(root.path(), note, image).error.isEmpty());
#endif
    }

    void localPathsOnly() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QDir root(temp.filePath("root"));
        QVERIFY(root.mkpath("notes"));
        const auto note = root.filePath("notes/sample.md");
        const auto file = root.filePath("local #.png");
        QVERIFY(QFile(file).open(QIODevice::WriteOnly));
        QCOMPARE(Images::resolve(root.path(), note, "../local%20%23.png"),
                 QFileInfo(file).canonicalFilePath());

        const auto outside = temp.filePath("outside.png");
        QVERIFY(QFile(outside).open(QIODevice::WriteOnly));
        for (const auto &bad : {"https://example.org/remote.png", "//server/remote.png",
                                "file:///tmp/local", "../../outside.png", "%2E%2E/%2e%2e/outside.png",
                                "C:\\outside.png", "../local%20%23.png%00.jpg"}) {
            QVERIFY(Images::resolve(root.path(), note, bad).isEmpty());
        }
        QVERIFY(Images::resolve(root.path(), note, file).isEmpty());
#ifdef Q_OS_UNIX
        QVERIFY(QFile::link(outside, root.filePath("link.png")));
        QVERIFY(Images::resolve(root.path(), note, "../link.png").isEmpty());
#endif
    }
};

QTEST_GUILESS_MAIN(ImagesTest)
#include "images_test.moc"
