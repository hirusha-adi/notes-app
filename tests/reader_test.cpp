#include "reader/Reader.h"
#include "ui/Colors.h"

#include <QScrollBar>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextList>
#include <QTextTable>
#include <QtTest>

class ReaderTest : public QObject {
    Q_OBJECT

  private slots:
    void readingAndLinks() {
        Reader view;
        view.resize(950, 620);
        view.show();
        view.render({}, {},
                    "# Heading\n\n**Strong** and [[Notes/Day One|my journal]] plus [guide](Guide.md)"
                    "\n\n==Remember== and `[[literal]]`\n\n- [x] done\n- [ ] open\n"
                    "\n~~~cpp\n[[example]]\n~~~\n\n|A|B|\n|---|---|\n|1|2|\n");
        QVERIFY(view.isReadOnly());
        QVERIFY(!view.openLinks());
        QVERIFY(!view.openExternalLinks());
        auto *doc = view.document();
        QCOMPARE(doc->firstBlock().blockFormat().headingLevel(), 1);
        QCOMPARE(doc->find("Heading").charFormat().intProperty(QTextFormat::FontPixelSize), 30);
        QCOMPARE(doc->find("Strong").charFormat().fontWeight(), QFont::Bold);
        QCOMPARE(doc->find("my journal").charFormat().anchorHref(), "Notes/Day One");
        QCOMPARE(doc->find("guide").charFormat().anchorHref(), "Guide.md");
        QCOMPARE(doc->find("Remember").charFormat().background().color(), Ui::colors().highlight);
        QVERIFY(!doc->find("[[literal]]").charFormat().isAnchor());
        QVERIFY(!doc->find("[[example]]").isNull());
        QCOMPARE(doc->find("done").blockFormat().marker(), QTextBlockFormat::MarkerType::Checked);
        QCOMPARE(doc->find("open").blockFormat().marker(), QTextBlockFormat::MarkerType::Unchecked);
        QCOMPARE(doc->rootFrame()->childFrames().size(), 1);
        auto *table = qobject_cast<QTextTable *>(doc->rootFrame()->childFrames().front());
        QVERIFY(table);
        QCOMPARE(table->format().borderBrush().color(), Ui::colors().border);
        QCOMPARE(table->cellAt(0, 0).format().background().color(), Ui::colors().surface);
        QCOMPARE(view.viewport()->x(), 0);
        QCOMPARE(view.document()->documentMargin(), 0);
        QVERIFY(view.viewport()->width() > 900);

        QSignalSpy activated(&view, &Reader::linkActivated);
        auto link = doc->find("my journal");
        link.setPosition(link.selectionStart() + 3);
        const auto point = view.cursorRect(link).center();
        QTest::mouseClick(view.viewport(), Qt::LeftButton, {}, point);
        QCOMPARE(activated.count(), 1);
        QCOMPARE(activated.takeFirst().at(0).toString(), "Notes/Day One");

        const QString before = view.toPlainText();
        view.selectAll();
        QVERIFY(view.textCursor().hasSelection());
        QTest::keyClicks(&view, "cannot edit");
        QCOMPARE(view.toPlainText(), before);
    }

    void fullWidthFollowsPane() {
        Reader view;
        view.applyPreferences({{"editor/readableWidth", true}});
        view.render({}, {}, QString("word ").repeated(200));
        view.show();
        for (int width : {420, 1450}) {
            view.resize(width, 500);
            view.grab();
            auto *bar = view.verticalScrollBar();
            QCOMPARE(view.viewport()->x(), 0);
            QCOMPARE(view.viewport()->width(), width - (bar->isVisible() ? bar->width() : 0));
            const auto line = view.document()->firstBlock().layout()->lineAt(0);
            QCOMPARE(line.x(), 0);
            QVERIFY(line.naturalTextWidth() > view.viewport()->width() - 65);
        }
    }

    void reflowKeepsPositionAndSelection() {
        Reader view;
        view.resize(1260, 520);
        QString text = "# Heading\n\nTake [[Notes|this link]] and `inline code`.\n\n";
        for (int i = 1; i <= 200; ++i)
            text += QString("Paragraph %1. ").arg(i) + QString("longer sentence ").repeated(12) + "\n\n";
        view.render({}, {}, text);
        view.show();
        view.grab();
        auto *doc = view.document();
        auto *scroll = view.verticalScrollBar();
        const auto before = view.toPlainText();
        auto selection = doc->find("Paragraph 91.");
        view.setTextCursor(selection);
        scroll->setValue(scroll->maximum() / 2);
        QCoreApplication::processEvents();
        const auto anchor = view.cursorForPosition({0, 0});
        const auto y = view.cursorRect(anchor).top();
        const int column = view.viewport()->width();
        QVERIFY(scroll->value() > 0);
        QSignalSpy changes(&view, &QTextEdit::textChanged);
        view.applyPreferences(
            {{"editor/fontSize", 22}, {"editor/textWidth", 740}, {"editor/tabWidth", 2}});
        QCoreApplication::processEvents();
        QCOMPARE(view.font().pixelSize(), 22);
        QCOMPARE(doc->defaultFont().pixelSize(), 22);
        QCOMPARE(doc->find("Heading").charFormat().intProperty(QTextFormat::FontPixelSize), 41);
        QCOMPARE(doc->find("inline code").charFormat().intProperty(QTextFormat::FontPixelSize), 21);
        QCOMPARE(view.tabStopDistance(), QFontMetricsF(view.font()).horizontalAdvance(' ') * 2);
        QVERIFY(view.viewport()->width() < column);
        QCOMPARE(view.viewport()->x(), (view.width() - 740) / 2);
        QCOMPARE(doc->find("this link").charFormat().anchorHref(), "Notes");
        QCOMPARE(view.textCursor().selectedText(), "Paragraph 91.");
        QCOMPARE(view.textCursor().anchor(), selection.anchor());
        QCOMPARE(view.textCursor().position(), selection.position());
        QCOMPARE(before, view.toPlainText());
        QCOMPARE(changes.count(), 0);
        QVERIFY(!doc->isModified());
        QVERIFY(!doc->isUndoAvailable());
        QVERIFY(qAbs(view.cursorRect(anchor).top() - y) < 3);

        scroll->setValue(scroll->maximum());
        view.applyPreferences();
        QCoreApplication::processEvents();
        QCOMPARE(view.viewport()->width(), column);
        QCOMPARE(scroll->value(), scroll->maximum());
        QCOMPARE(doc->find("Heading").charFormat().intProperty(QTextFormat::FontPixelSize), 30);
        view.applyPreferences({{"editor/fontSize", 12}});
        view.render({}, {}, "# Title\n\nNew document");
        QCOMPARE(doc->find("Title").charFormat().intProperty(QTextFormat::FontPixelSize), 23);
        QCOMPARE(scroll->value(), 0);
    }

    void localImageLayout() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QImage image(500, 250, QImage::Format_RGB32);
        image.fill(Qt::cyan);
        QVERIFY(image.save(tmp.filePath("blue lake.png")));
        Reader view;
        view.resize(800, 460);
        view.show();
        const auto note = tmp.filePath("sample.md");
        for (const auto &alignment : {Qt::AlignLeft, Qt::AlignHCenter, Qt::AlignRight}) {
            const QString name = alignment == Qt::AlignLeft    ? "left"
                                 : alignment == Qt::AlignRight ? "right"
                                                               : "center";
            view.render(tmp.path(), note, "before\n![Lake|180|" + name + "](blue%20lake.png)\nafter");
            auto block = view.document()->firstBlock().next();
            QCOMPARE(block.next().text(), "after");
            QCOMPARE(block.blockFormat().alignment(), alignment);
            const auto format = block.begin().fragment().charFormat().toImageFormat();
            QCOMPARE(format.width(), 180.0);
            const auto pixels = [&] {
                const QImage screen = view.viewport()->grab().toImage();
                QRect bounds;
                for (int y = 0; y < screen.height(); ++y) {
                    for (int x = 0; x < screen.width(); ++x) {
                        if (screen.pixelColor(x, y) == QColor(Qt::cyan))
                            bounds |= QRect(x, y, 1, 1);
                    }
                }
                return bounds;
            };
            QTRY_VERIFY_WITH_TIMEOUT(!pixels().isEmpty(), 5000);
            const auto bounds = pixels();
            const qreal dpr = view.devicePixelRatioF();
            QVERIFY(qAbs(bounds.width() / dpr - 180) < 2);
            QVERIFY(qAbs(bounds.height() / dpr - 90) < 2);
            const auto available = view.viewport()->width() - 180;
            const auto expected = alignment == Qt::AlignLeft    ? 0
                                  : alignment == Qt::AlignRight ? available
                                                                : available / 2;
            QVERIFY(qAbs(bounds.left() / dpr - expected) < 2);
        }
    }

    void noImplicitResources() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QDir root(tmp.filePath("vault"));
        QVERIFY(root.mkpath("."));
        const auto path = tmp.filePath("outside.png");
        QImage image(30, 30, QImage::Format_RGB32);
        image.fill(Qt::cyan);
        QVERIFY(image.save(path));
        Reader view;
        view.resize(800, 420);
        view.show();
        view.render(root.path(), root.filePath("sample.md"),
                    "<b>Raw HTML</b>\n\n![test](../outside.png)\n\n![](https://example.org/remote.png)");
        QVERIFY(view.toPlainText().contains("<b>Raw HTML</b>"));
        for (const auto &url : {QUrl::fromLocalFile(path), QUrl("https://example.org/image.png")}) {
            const auto resource = view.document()->resource(QTextDocument::ImageResource, url);
            QVERIFY(resource.toByteArray().isEmpty());
            QVERIFY(resource.value<QImage>().isNull());
            QVERIFY(resource.value<QPixmap>().isNull());
        }
        view.render({}, {}, "A different note");
        QCoreApplication::processEvents();
        QCOMPARE(view.toPlainText(), "A different note");
    }

    void largePages() {
        Reader view;
        view.resize(1000, 600);
        view.show();
        view.render({}, {}, QString("- [x] Done\n").repeated(1200));
        QCOMPARE(view.document()->blockCount(), 1200);
        const auto last = view.document()->lastBlock();
        QVERIFY(last.textList());
        QVERIFY(last.textList()->count() <= 128);
        QCOMPARE(last.blockFormat().marker(), QTextBlockFormat::MarkerType::Checked);
        const QString token(64 * 1024, 'x');
        view.render({}, {}, token);
        QCOMPARE(view.wordWrapMode(), QTextOption::WrapAnywhere);
        QCOMPARE(view.toPlainText(), token);
        view.render({}, {}, "Normal writing");
        QCOMPARE(view.wordWrapMode(), QTextOption::WrapAtWordBoundaryOrAnywhere);
    }
};

QTEST_MAIN(ReaderTest)
#include "reader_test.moc"
