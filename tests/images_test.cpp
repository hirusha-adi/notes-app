#include "images/Images.h"

#include <QTemporaryDir>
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
