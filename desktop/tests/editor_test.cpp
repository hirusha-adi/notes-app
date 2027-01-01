#include "editor/Editor.h"
#include "editor/MarkdownLayout.h"
#include "ui/Colors.h"
#include "ui/Theme.h"
#include <QApplication>
#include <QClipboard>
#include <QDropEvent>
#include <QMimeData>
#include <QScopeGuard>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

class EditorTest : public QObject {
    Q_OBJECT
  private slots:
    void fullWidthFollowsPane() {
        Editor editor;
        // Older settings saved the former limit automatically.
        editor.applyPreferences({{"editor/readableWidth", true}});
        editor.setPlainText(QString("word ").repeated(180));
        editor.show();
        for (auto mode : {EditingMode::Live, EditingMode::Source, EditingMode::MarkdownOnly}) {
            editor.setEditingMode(mode);
            for (const auto &[width, padding] :
                 {QPair{320, 12}, QPair{420, 14}, QPair{1450, 24}, QPair{2200, 24}}) {
                editor.resize(width, 500);
                editor.grab();
                auto *gutter = editor.findChild<QWidget *>("lineNumbers");
                const auto area = editor.viewport()->geometry();
                if (mode == EditingMode::MarkdownOnly) {
                    QVERIFY(gutter && gutter->isVisible());
                    QCOMPARE(gutter->x(), 0);
                    QCOMPARE(area.left(), gutter->width() + 12);
                } else {
                    QCOMPARE(area.left(), padding);
                }
                auto *bar = editor.verticalScrollBar();
                QCOMPARE(area.right() + 1, width - padding - (bar->isVisible() ? bar->width() : 0));
                QCOMPARE(editor.document()->documentMargin(), 0);
                const auto line = editor.document()->begin().layout()->lineAt(0);
                QCOMPARE(line.x(), 0);
                QVERIFY(line.naturalTextWidth() > area.width() - 65);
            }
        }
    }

    void applyingPreferencesPreservesEditingState() {
        Editor editor;
        editor.resize(1200, 520);
        editor.setPlainText("# Heading\n\nSelectable words\n");
        editor.show();
        editor.moveCursor(QTextCursor::End);
        editor.insertPlainText("added");
        auto selected = editor.document()->find("words");
        const auto end = selected.position();
        selected.setPosition(end);
        selected.setPosition(end - 5, QTextCursor::KeepAnchor);
        editor.setTextCursor(selected);
        editor.grab();
        const auto originalWidth = editor.viewport()->width();
        const auto text = editor.toPlainText();
        const int undoSteps = editor.document()->availableUndoSteps();
        QSignalSpy changed(&editor, &QPlainTextEdit::textChanged);
        QVariantMap config;
        config.insert("editor/fontSize", 20);
        config.insert("editor/monoSize", 18);
        config.insert("editor/tabWidth", 3);
        config.insert("editor/textWidth", 740);
        config.insert("editor/lineNumbers", false);
        editor.applyPreferences(config);
        editor.grab();
        QCOMPARE(editor.font().pixelSize(), 20);
        QCOMPARE(editor.document()->defaultFont().pixelSize(), 20);
        QVERIFY(editor.viewport()->width() < originalWidth);
        QCOMPARE(editor.viewport()->x(), (editor.width() - 740) / 2);
        const auto heading = editor.document()->begin().layout()->formats();
        QVERIFY(!heading.isEmpty());
        QCOMPARE(heading.first().format.intProperty(QTextFormat::FontPixelSize), 38);
        QCOMPARE(editor.tabStopDistance(), QFontMetricsF(editor.font()).horizontalAdvance(' ') * 3);
        editor.setEditingMode(EditingMode::MarkdownOnly);
        editor.grab();
        QCOMPARE(editor.font().pixelSize(), 18);
        QCOMPARE(editor.tabStopDistance(), QFontMetricsF(editor.font()).horizontalAdvance(' ') * 3);
        auto *gutter = editor.findChild<QWidget *>("lineNumbers");
        QVERIFY(!gutter || !gutter->isVisible());
        config.insert("editor/lineNumbers", true);
        config.insert("editor/monoSize", 24);
        editor.applyPreferences(config);
        editor.grab();
        gutter = editor.findChild<QWidget *>("lineNumbers");
        QVERIFY(gutter && gutter->isVisible());
        QCOMPARE(gutter->font().pixelSize(), 22);
        config.insert("editor/lineNumbers", false);
        editor.applyPreferences(config);
        QVERIFY(!gutter->isVisible());
        QCOMPARE(editor.textCursor().anchor(), selected.anchor());
        QCOMPARE(editor.textCursor().position(), selected.position());
        QCOMPARE(editor.textCursor().selectedText(), "words");
        QCOMPARE(editor.toPlainText(), text);
        QCOMPARE(editor.document()->availableUndoSteps(), undoSteps);
        QCOMPARE(changed.count(), 0);
        editor.undo();
        QVERIFY(!editor.toPlainText().contains("added"));
        editor.applyPreferences(config);
        editor.redo();
        QCOMPARE(editor.toPlainText(), text);
    }

    void preferenceBoundsAndListCommands() {
        QVariantMap config;
        config.insert("editor/tabWidth", 2);
        config.insert("editor/continueLists", false);
        config.insert("editor/fontSize", 90);
        config.insert("editor/monoSize", -1);
        Editor editor;
        editor.applyPreferences(config);
        QCOMPARE(editor.font().pixelSize(), 24);
        editor.setPlainText("- item");
        editor.moveCursor(QTextCursor::End);
        QTest::keyClick(&editor, Qt::Key_Return);
        QCOMPARE(editor.toPlainText(), "- item\n");
        editor.setPlainText("first\nsecond");
        editor.selectAll();
        QTest::keyClick(&editor, Qt::Key_Tab);
        QCOMPARE(editor.toPlainText(), "  first\n  second");
        QTest::keyClick(&editor, Qt::Key_Backtab);
        QCOMPARE(editor.toPlainText(), "first\nsecond");
        config.insert("editor/continueLists", true);
        editor.applyPreferences(config);
        editor.setEditingMode(EditingMode::MarkdownOnly);
        QCOMPARE(editor.font().pixelSize(), 11);
        editor.setPlainText("- text");
        editor.moveCursor(QTextCursor::End);
        QTest::keyClick(&editor, Qt::Key_Return);
        QCOMPARE(editor.toPlainText(), "- text\n");
    }

    void copyAndPasteWholeLine() {
        Editor source, target;
        const auto line = "  - [ ] " + QString("wrapped words ").repeated(10);
        source.resize(240, 320);
        source.setPlainText("Before\n" + line + "\nAfter");
        source.show();
        source.grab();
        const auto block = source.document()->findBlockByNumber(1);
        QVERIFY(block.layout()->lineCount() > 1);
        QTextCursor cursor(block);
        cursor.setPosition(block.position() + block.layout()->lineAt(1).textStart());
        source.setTextCursor(cursor);
        QTest::keyClick(&source, Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(qApp->clipboard()->text(), line + '\n');
        QVERIFY(qApp->clipboard()->mimeData()->hasFormat("application/x-vesper-line"));
        QCOMPARE(source.textCursor(), cursor);
        QVERIFY(!source.document()->isModified());

        target.setEditingMode(EditingMode::MarkdownOnly);
        target.setPlainText("Top\nDestination");
        const auto pasted = "Top\n" + line + "\nDestination";
        for (int column : {0, 4}) {
            cursor = QTextCursor(target.document()->lastBlock());
            cursor.setPosition(cursor.position() + column);
            target.setTextCursor(cursor);
            QTest::keyClick(&target, Qt::Key_V, Qt::ControlModifier);
            QCOMPARE(target.toPlainText(), pasted);
            QCOMPARE(target.textCursor().blockNumber(), 2);
            QCOMPARE(target.textCursor().positionInBlock(), column);
            target.undo();
            QCOMPARE(target.toPlainText(), "Top\nDestination");
        }
        target.redo();
        QCOMPARE(target.toPlainText(), pasted);
    }

    void cutWholeLine_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<int>("position");
        QTest::addColumn<QString>("copied");
        QTest::addColumn<QString>("remaining");
        QTest::newRow("first") << "one\ntwo" << 1 << "one\n" << "two";
        QTest::newRow("middle") << "a\nbc\nd" << 3 << "bc\n" << "a\nd";
        QTest::newRow("blank") << "a\n\nb" << 2 << "\n" << "a\nb";
        QTest::newRow("last") << "a\nbc" << 4 << "bc\n" << "a";
        QTest::newRow("trailing blank") << "a\n" << 2 << "\n" << "a";
        QTest::newRow("only") << "one" << 2 << "one\n" << "";
    }

    void cutWholeLine() {
        QFETCH(QString, text);
        QFETCH(int, position);
        QFETCH(QString, copied);
        QFETCH(QString, remaining);
        Editor editor;
        editor.setEditingMode(EditingMode::Source);
        editor.setPlainText(text);
        auto cursor = editor.textCursor();
        cursor.setPosition(position);
        const int cutStart = qMin(cursor.block().position(), int(remaining.size()));
        editor.setTextCursor(cursor);
        QTest::keyClick(&editor, Qt::Key_X, Qt::ControlModifier);
        QCOMPARE(qApp->clipboard()->text(), copied);
        QCOMPARE(editor.toPlainText(), remaining);
        QCOMPARE(editor.textCursor().position(), cutStart);
        editor.undo();
        QCOMPARE(editor.toPlainText(), text);
        editor.redo();
        QCOMPARE(editor.toPlainText(), remaining);
        editor.setPlainText("target");
        editor.moveCursor(QTextCursor::End);
        QTest::keyClick(&editor, Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(editor.toPlainText(), copied + "target");
    }

    void cutOnlyCompleteLines() {
        Editor editor;
        editor.setPlainText("partial\ncomplete\n", {.startsMidLine = true, .hasNextSection = true});
        qApp->clipboard()->setText("keep");
        QTest::keyClick(&editor, Qt::Key_X, Qt::ControlModifier);
        editor.moveCursor(QTextCursor::End);
        QTest::keyClick(&editor, Qt::Key_X, Qt::ControlModifier);
        QCOMPARE(qApp->clipboard()->text(), "keep");
        QCOMPARE(editor.toPlainText(), "partial\ncomplete\n");
        editor.moveCursor(QTextCursor::PreviousBlock);
        QTest::keyClick(&editor, Qt::Key_X, Qt::ControlModifier);
        QCOMPARE(qApp->clipboard()->text(), "complete\n");
        QCOMPARE(editor.toPlainText(), "partial\n");
    }

    void ordinaryClipboardEdits() {
        Editor editor;
        editor.setPlainText("first\nsecond");
        QTest::keyClick(&editor, Qt::Key_C, Qt::ControlModifier);
        editor.setTextCursor(editor.document()->find("eco"));
        QTest::keyClick(&editor, Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(editor.toPlainText(), "first\nsfirst\nnd");

        // Identical plain text from another app is pasted at the caret.
        qApp->clipboard()->setText("first\n");
        editor.setPlainText("ab");
        editor.moveCursor(QTextCursor::NextCharacter);
        QTest::keyClick(&editor, Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(editor.toPlainText(), "afirst\nb");
        editor.setTextCursor(editor.document()->find("first"));
        QTest::keyClick(&editor, Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(qApp->clipboard()->text(), "first");
        QTest::keyClick(&editor, Qt::Key_X, Qt::ControlModifier);
        QCOMPARE(editor.toPlainText(), "a\nb");
        QCOMPARE(qApp->clipboard()->text(), "first");
        QTest::keyClick(&editor, Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(editor.toPlainText(), "afirst\nb");
    }

    void formattingPreservesSource() {
        Editor editor;
        editor.resize(800, 500);
        const QString body = "# Notes\n- [x] Task\n```js\nconst x = 1;\n```\nDone\n";
        editor.setPlainText(body);
        editor.show();
        editor.grab();
        QVERIFY(!editor.document()->begin().layout()->formats().empty());
        auto code = editor.document()->findBlockByNumber(3);
        QVERIFY(MarkdownLayout::data(code));
        QVERIFY(MarkdownLayout::data(code)->code);
        QVERIFY(code.layout()->formats().size() >= 3);
        editor.setEditingMode(EditingMode::Source);
        editor.grab();
        editor.setEditingMode(EditingMode::Live);
        editor.grab();
        QCOMPARE(editor.toPlainText(), body);
        QVERIFY(!editor.document()->isModified());
        QVERIFY(!editor.document()->isUndoAvailable());
    }

    void wrappedQuotePadding() {
        Editor editor;
        editor.resize(330, 540);
        const auto words = QString("Water crossed the path. ").repeated(6);
        const auto text = words + "\n> " + words;
        editor.setPlainText(text);
        editor.show();
        auto *viewport = editor.viewport();
        const auto plain = editor.document()->firstBlock();
        const auto quote = plain.next();
        for (auto mode :
             {EditingMode::Live, EditingMode::Source, EditingMode::MarkdownOnly, EditingMode::Live}) {
            editor.setEditingMode(mode);
            const auto pixels = viewport->grab().toImage().scaled(viewport->size());
            QVERIFY(plain.layout()->lineCount() > 1);
            QCOMPARE(plain.layout()->lineAt(1).x(), 0);
            QVERIFY(quote.layout()->lineCount() > 1);
            const bool preview = mode == EditingMode::Live;
            for (int i = 0; i < quote.layout()->lineCount(); ++i) {
                const auto line = quote.layout()->lineAt(i);
                const int start = !i && preview ? 2 : line.textStart();
                // The preview reserves a 3px bar and a 12px gap on every visual line.
                QVERIFY(qAbs(line.cursorToX(start) - (preview ? 15 : 0)) <= 1);
                QVERIFY(line.naturalTextRect().right() <= viewport->width() + 1);
                QTextCursor cursor(quote);
                cursor.setPosition(quote.position() + start + 1);
                const auto point = editor.cursorRect(cursor).center();
                QCOMPARE(editor.cursorForPosition(point).position(), cursor.position());
                if (preview)
                    QCOMPARE(pixels.pixelColor(1, point.y()), Ui::colors().accent);
            }
        }
        QCOMPARE(editor.toPlainText(), text);
        QVERIFY(!editor.document()->isModified());
    }

    void quoteWrappingAfterResize() {
        Editor editor;
        editor.setPlainText("Plain\n>" + QString("The little one was first. ").repeated(180) + "\nEnd");
        editor.show();
        const auto quote = editor.document()->findBlockByNumber(1);
        for (int width : {560, 320, 240}) {
            editor.resize(width, 235);
            editor.grab();
            QVERIFY(quote.layout()->lineCount() > 10);
            QCOMPARE(quote.layout()->lineAt(1).x(), 15);
            QTRY_COMPARE(editor.verticalScrollBar()->maximum(), editor.document()->lineCount() - 1);
        }
        editor.verticalScrollBar()->setValue(editor.verticalScrollBar()->maximum());
        const auto end = editor.cursorRect(QTextCursor(editor.document()->lastBlock()));
        QVERIFY(editor.viewport()->rect().intersects(end));
    }

    void scrollUnwrappedPreview() {
        Editor editor;
        editor.resize(340, 220);
        editor.setLineWrapMode(QPlainTextEdit::NoWrap);
        editor.setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        const auto text = "Title\n- [ ] Task\n> " + QString("A long quote. ").repeated(12) + "End.";
        editor.setPlainText(text);
        editor.show();
        auto *viewport = editor.viewport();
        auto *bar = editor.horizontalScrollBar();
        QTRY_VERIFY(bar->maximum() > viewport->width());
        bar->setValue(bar->maximum());
        const auto pixels = viewport->grab().toImage().scaled(viewport->size());
        auto end = editor.textCursor();
        end.movePosition(QTextCursor::End);
        const auto caret = editor.cursorRect(end);
        QVERIFY(viewport->rect().intersects(caret));
        QVERIFY(pixels.pixelColor(1, caret.center().y()) != Ui::colors().accent);
        // The checkbox and its hit target should both have scrolled out of view.
        const auto task = editor.cursorRect(QTextCursor(editor.document()->findBlockByNumber(1)));
        QTest::mouseClick(viewport, Qt::LeftButton, {}, QPoint(8, task.center().y()));
        QCOMPARE(editor.toPlainText(), text);
    }

    void markdownOnlyIsLiteralAndEditable() {
        Editor editor;
        editor.resize(850, 570);
        const QString body = "# Heading\n**text** [[Link]]\n![Lake|120|center](picture.png)\n```js\nlet "
                             "x = 3;\n```\n- [ ] Item";
        editor.setPlainText(body);
        editor.show();
        editor.grab();
        auto heading = editor.document()->firstBlock();
        QVERIFY(!heading.layout()->formats().isEmpty());
        auto selection = editor.document()->find("text");
        editor.setTextCursor(selection);
        QSignalSpy changes(&editor, &QPlainTextEdit::textChanged);
        editor.setEditingMode(EditingMode::MarkdownOnly);
        editor.grab();
        QCOMPARE(changes.count(), 0);
        QCOMPARE(editor.toPlainText(), body);
        QCOMPARE(editor.textCursor().selectedText(), QString("text"));
        QVERIFY(!editor.isReadOnly());
        QVERIFY(!editor.document()->isModified());
        for (auto block = heading; block.isValid(); block = block.next()) {
            QVERIFY(block.layout()->formats().isEmpty());
            QVERIFY(!MarkdownLayout::data(block));
        }
        editor.moveCursor(QTextCursor::End);
        QTest::keyClick(&editor, Qt::Key_Return);
        QCOMPARE(editor.toPlainText(), body + '\n');
        editor.setEditingMode(EditingMode::Live);
        editor.grab();
        QVERIFY(!heading.layout()->formats().isEmpty());
        editor.undo();
        QCOMPARE(editor.toPlainText(), body);
        editor.setEditingMode(EditingMode::MarkdownOnly);
        editor.redo();
        QCOMPARE(editor.toPlainText(), body + '\n');
    }

    void markdownOnlyLineNumbers() {
        Editor editor;
        editor.resize(390, 480);
        const QString text = QString("wrapped words ").repeated(12) + "\n\nLast line";
        editor.setPlainText(text);
        editor.show();
        editor.grab();
        const QRect original = editor.viewport()->geometry();
        editor.setEditingMode(EditingMode::MarkdownOnly);
        editor.grab();
        auto *gutter = editor.findChild<QWidget *>("lineNumbers");
        QVERIFY(gutter && gutter->isVisible());
        QCOMPARE(gutter->y(), editor.viewport()->y());
        QCOMPARE(editor.viewport()->x() - gutter->geometry().right() - 1, 12);
        QCOMPARE(gutter->height(), editor.viewport()->height());

        // Compare with the gutter background, excluding its right-hand rule.
        auto numbered = [&](QTextCursor cursor) {
            const auto pixels = gutter->grab().toImage().scaled(gutter->size());
            const auto area = editor.cursorRect(cursor);
            for (int y = qMax(0, area.top()); y <= qMin(area.bottom(), pixels.height() - 1); ++y)
                for (int x = 1; x < pixels.width() - 3; ++x)
                    if (pixels.pixel(x, y) != pixels.pixel(0, 0))
                        return true;
            return false;
        };
        auto block = editor.document()->begin();
        QVERIFY(block.layout()->lineCount() > 1);
        QTextCursor cursor(block);
        QVERIFY(numbered(cursor));
        cursor.setPosition(block.layout()->lineAt(1).textStart() + 1);
        QVERIFY(!numbered(cursor));
        QVERIFY(numbered(QTextCursor(block.next()))); // Empty line.
        QVERIFY(numbered(QTextCursor(block.next().next())));

        const int small = gutter->width();
        editor.setFirstLineNumber(1000000);
        QVERIFY(gutter->width() > small);
        editor.setFirstLineNumber(0); // Still counting the preceding section.
        QVERIFY(!numbered(QTextCursor(block)));
        editor.setFirstLineNumber(1);
        QCOMPARE(gutter->width(), small);
        QCOMPARE(editor.toPlainText(), text);
        QVERIFY(!editor.document()->isModified());
        editor.setEditingMode(EditingMode::Source);
        QVERIFY(!gutter->isVisible());
        QCOMPARE(editor.viewport()->geometry(), original);
        editor.setEditingMode(EditingMode::Live);
        QVERIFY(!gutter->isVisible());
        editor.setEditingMode(EditingMode::MarkdownOnly);
        QVERIFY(gutter->isVisible());

        editor.setPlainText(QString("line\n").repeated(98));
        QCOMPARE(gutter->width(), small);
        editor.moveCursor(QTextCursor::End);
        QTest::keyClick(&editor, Qt::Key_Return);
        QVERIFY(gutter->width() > small);
        editor.centerCursor();
        editor.grab();
        QVERIFY(numbered(editor.textCursor()));
        editor.undo();
        QCOMPARE(gutter->width(), small);
    }

    void largeNotesStayLazy() {
        const auto restore = qScopeGuard([original = Ui::scheme()] { Ui::selectScheme(original); });
        Editor editor;
        editor.resize(800, 500);
        editor.setPlainText(QString("## Header\nA **short** paragraph\n\n").repeated(15000));
        editor.show();
        editor.grab();
        QVERIFY(!editor.document()->findBlockByNumber(25000).userData());
        Ui::selectScheme("porcelain");
        editor.applyPreferences();
        editor.grab();
        QVERIFY(!editor.document()->findBlockByNumber(25000).userData());
        const QString longWord(65536, 'a');
        editor.setPlainText(longWord);
        QCOMPARE(editor.wordWrapMode(), QTextOption::WrapAnywhere);
        QCOMPARE(editor.toPlainText(), longWord);
        editor.setPlainText("normal");
        QCOMPARE(editor.wordWrapMode(), QTextOption::WrapAtWordBoundaryOrAnywhere);
    }

    void listContinuation() {
        Editor editor;
        editor.setPlainText("- [x] Item");
        editor.moveCursor(QTextCursor::End);
        QTest::keyClick(&editor, Qt::Key_Return);
        QCOMPARE(editor.toPlainText(), QString("- [x] Item\n- [ ] "));
        QTest::keyClick(&editor, Qt::Key_Return);
        QCOMPARE(editor.toPlainText(), QString("- [x] Item\n"));
        editor.moveCursor(QTextCursor::Start);
        QTest::keyClick(&editor, Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(editor.toPlainText(), QString("- [ ] Item\n"));
    }

    void formattingCommands() {
        Editor editor;
        editor.setPlainText("text");
        editor.selectAll();
        QTest::keyClick(&editor, Qt::Key_B, Qt::ControlModifier);
        QCOMPARE(editor.toPlainText(), QString("**text**"));
        QCOMPARE(editor.textCursor().selectedText(), QString("text"));
        QTest::keyClick(&editor, Qt::Key_B, Qt::ControlModifier);
        QCOMPARE(editor.toPlainText(), QString("text"));
        editor.undo();
        QCOMPARE(editor.toPlainText(), QString("**text**"));
        editor.setPlainText("- first\n- second");
        editor.selectAll();
        QTest::keyClick(&editor, Qt::Key_Tab);
        QCOMPARE(editor.toPlainText(), QString("    - first\n    - second"));
        QTest::keyClick(&editor, Qt::Key_Backtab);
        QCOMPARE(editor.toPlainText(), QString("- first\n- second"));
    }

    void checkboxAndLinks() {
        Editor editor;
        editor.resize(800, 500);
        editor.setPlainText("Header\n- [ ] task\n**[[Target|Alias]]**\n[Docs](https://example.com)");
        editor.show();
        editor.grab();
        auto row = [&editor](int n) {
            QTextCursor cursor(editor.document()->findBlockByNumber(n));
            return editor.cursorRect(cursor).center().y();
        };
        QTest::mouseClick(editor.viewport(), Qt::LeftButton, {}, QPoint(16, row(1)));
        QCOMPARE(editor.document()->findBlockByNumber(1).text(), QString("- [x] task"));
        QSignalSpy links(&editor, &Editor::linkActivated);
        QTest::mouseClick(editor.viewport(), Qt::LeftButton, Qt::ControlModifier, QPoint(20, row(2)));
        QCOMPARE(links.size(), 1);
        QCOMPARE(links.takeFirst().at(0).toString(), QString("Target"));
        QTest::mouseClick(editor.viewport(), Qt::LeftButton, Qt::ControlModifier, QPoint(20, row(3)));
        QCOMPARE(links.size(), 1);
        QCOMPARE(links.takeFirst().at(0).toString(), QString("https://example.com"));

        editor.moveCursor(QTextCursor::Start);
        editor.applyPreferences({}, 200);
        editor.grab();
        // Click near the right edge of the enlarged checkbox.
        QTest::mouseClick(editor.viewport(), Qt::LeftButton, {}, QPoint(25, row(1)));
        QCOMPARE(editor.document()->findBlockByNumber(1).text(), QString("- [ ] task"));
    }

    void imagePasteResizeAndAlign() {
        const auto restore = qScopeGuard([original = Ui::scheme()] { Ui::selectScheme(original); });
        QTemporaryDir workspace;
        QVERIFY(workspace.isValid());
        Editor editor;
        editor.resize(800, 500);
        editor.setContext(workspace.path(), workspace.filePath("Note.md"));
        editor.show();
        QImage image(240, 120, QImage::Format_RGB32);
        image.fill(QColor("#ec67af"));
        QGuiApplication::clipboard()->setImage(image);
        editor.paste();
        QVERIFY(editor.hasPendingImports());
        editor.finishImports();
        QVERIFY(!editor.hasPendingImports());
        QVERIFY2(editor.toPlainText().contains("](_images/"), qPrintable(editor.toPlainText()));
        QVERIFY(editor.toPlainText().endsWith('\n'));
        auto *viewport = editor.viewport();
        QTRY_COMPARE(viewport->grab().toImage().pixelColor(100, 80), QColor("#ec67af"));
        QTest::mouseClick(viewport, Qt::LeftButton, {}, QPoint(120, 80));
        for (const auto &scheme : Ui::schemes()) {
            Ui::selectScheme(scheme);
            editor.applyPreferences();
            const auto pixels = viewport->grab().toImage().scaled(viewport->size());
            QCOMPARE(pixels.pixelColor(6, 9), Ui::colors().accent); // top left resize handle
            QCOMPARE(pixels.pixelColor(120, 80), image.pixelColor(120, 80));
        }
        QTest::mouseClick(viewport, Qt::LeftButton, {}, QPoint(130, 42));
        QVERIFY2(editor.toPlainText().contains("|center]"), qPrintable(editor.toPlainText()));
        viewport->grab();
        const int edge = viewport->width() / 2 + 119;
        QTest::mousePress(viewport, Qt::LeftButton, {}, QPoint(edge, 80));
        QTest::mouseMove(viewport, QPoint(edge - 60, 80));
        QTest::mouseRelease(viewport, Qt::LeftButton, {}, QPoint(edge - 60, 80));
        QVERIFY2(editor.toPlainText().contains("|180|center]"), qPrintable(editor.toPlainText()));
        editor.undo();
        QVERIFY(!editor.toPlainText().contains("|180|center]"));
        editor.redo();
        QVERIFY(editor.toPlainText().contains("|180|center]"));
    }

    void verticalResizeAndQueuedPastes() {
        QTemporaryDir workspace;
        QVERIFY(workspace.isValid());
        Editor editor;
        editor.resize(800, 500);
        editor.setContext(workspace.path(), workspace.filePath("Note.md"));
        editor.show();
        QImage image(100, 300, QImage::Format_RGB32);
        image.fill(Qt::green);
        const auto first = workspace.filePath("tall.png");
        const auto second = workspace.filePath("blue.png");
        QVERIFY(image.save(first));
        image.fill(Qt::blue);
        QVERIFY(image.save(second));
        editor.insertImageFile(first);
        editor.insertImageFile(second);
        editor.insertPlainText("after");
        editor.finishImports();
        const auto lines = editor.toPlainText().split('\n');
        QCOMPARE(lines.size(), 3);
        QVERIFY2(lines.at(0).contains("-tall.png)"), qPrintable(editor.toPlainText()));
        QVERIFY(lines.at(1).contains("-blue.png)"));
        QCOMPARE(lines.at(2), QString("after"));

        editor.setPlainText(lines.first() + "\nafter");
        editor.moveCursor(QTextCursor::End);
        auto *viewport = editor.viewport();
        QTRY_COMPARE(viewport->grab().toImage().pixelColor(60, 150), QColor(Qt::green));
        const int before = editor.cursorRect().top();
        const auto pixels = viewport->grab().toImage().scaled(viewport->size());
        QPoint corner;
        for (int y = 0; y < pixels.height(); ++y)
            for (int x = 0; x < pixels.width(); ++x)
                if (pixels.pixelColor(x, y) == QColor(Qt::green))
                    corner = {x, y};
        QCOMPARE(corner.x(), image.width() - 1);
        const auto target = corner - QPoint(0, 90);
        QTest::mousePress(viewport, Qt::LeftButton, {}, corner);
        QTest::mouseMove(viewport, target);
        viewport->grab();
        QCOMPARE(editor.cursorRect().top(), before - 90);
        QTest::mouseRelease(viewport, Qt::LeftButton, {}, target);
        QVERIFY2(editor.toPlainText().contains("|70|left]"), qPrintable(editor.toPlainText()));
    }

    void dropLocalImage() {
        QTemporaryDir workspace;
        QVERIFY(workspace.isValid());
        Editor editor;
        editor.resize(700, 500);
        editor.setContext(workspace.path(), workspace.filePath("Note.md"));
        editor.show();
        QImage image(200, 100, QImage::Format_RGB32);
        image.fill(Qt::blue);
        const QString path = workspace.filePath("sky.png");
        QVERIFY(image.save(path));
        QMimeData data;
        data.setUrls({QUrl::fromLocalFile(path)});
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
        const QPointF dragPosition(10, 10);
#else
        const QPoint dragPosition(10, 10);
#endif
        QDragEnterEvent drag(dragPosition, Qt::CopyAction, &data, Qt::LeftButton, {});
        QApplication::sendEvent(editor.viewport(), &drag);
        QVERIFY(drag.isAccepted());
        QDropEvent drop({10, 10}, Qt::CopyAction, &data, Qt::LeftButton, {});
        QApplication::sendEvent(editor.viewport(), &drop);
        QVERIFY(drop.isAccepted());
        editor.finishImports();
        QVERIFY2(editor.toPlainText().contains("-sky.png)"), qPrintable(editor.toPlainText()));
        QVERIFY(QFileInfo::exists(path));
    }

    // Run the application-wide stylesheet check after the standalone widget tests.
    void themeSwitchRecolorsExistingBlocks() {
        const auto restore = qScopeGuard([original = Ui::scheme()] { Ui::applyTheme(original); });
        Ui::applyTheme();
        Editor editor;
        editor.resize(860, 560);
        const QString body =
            "# Heading\n> Quoted\n[[Link]] `code` ==highlight== #work\n- [x] Completed\n"
            "```js\nconst x = \"value\"; // comment\n```\nKeep this selection";
        editor.setPlainText(body);
        editor.show();
        editor.moveCursor(QTextCursor::End);
        editor.insertPlainText(" edited");
        const auto selection = editor.document()->find("selection");
        editor.setTextCursor(selection);
        editor.grab();
        const auto steps = editor.document()->availableUndoSteps();
        const auto revision = editor.document()->revision();
        QSignalSpy edits(&editor, &QPlainTextEdit::textChanged);
        auto styleAt = [&](int line, const QString &word) {
            const auto block = editor.document()->findBlockByNumber(line);
            const auto pos = block.text().indexOf(word);
            QTextCharFormat result;
            for (const auto &range : block.layout()->formats())
                if (range.start <= pos && pos < range.start + range.length)
                    result.merge(range.format);
            return result;
        };
        for (const auto &scheme : Ui::schemes()) {
            Ui::applyTheme(scheme);
            editor.applyPreferences();
            auto *viewport = editor.viewport();
            const auto pixels = viewport->grab().toImage().scaled(viewport->size());
            const auto &c = Ui::colors();
            QCOMPARE(viewport->x(), EditorPreferences::sideMargin(editor.width(), 0));
            QCOMPARE(viewport->palette().color(QPalette::Base), c.paper);
            QCOMPARE(viewport->palette().color(QPalette::Highlight), c.selection);
            QCOMPARE(viewport->palette().color(QPalette::Text), c.text);
            QCOMPARE(styleAt(0, "Heading").foreground().color(), c.heading);
            QCOMPARE(styleAt(1, "Quoted").foreground().color(), c.quote);
            QCOMPARE(styleAt(2, "Link").foreground().color(), c.link);
            QCOMPARE(styleAt(2, "code").foreground().color(), c.code);
            QCOMPARE(styleAt(2, "highlight").background().color(), c.highlight);
            QCOMPARE(styleAt(2, "#work").background().color(), c.surface);
            QCOMPARE(styleAt(3, "Completed").foreground().color(), c.muted);
            QCOMPARE(styleAt(5, "const").foreground().color(), c.accent);
            QCOMPARE(styleAt(5, "value").foreground().color(), c.green);
            QCOMPARE(styleAt(5, "comment").foreground().color(), c.muted);
            const int codeY = editor.cursorRect(editor.document()->find("value")).center().y();
            QCOMPARE(pixels.pixelColor(pixels.width() - 24, codeY), c.codeBg);
            QCOMPARE(editor.textCursor().position(), selection.position());
            QCOMPARE(editor.textCursor().anchor(), selection.anchor());
        }
        editor.setEditingMode(EditingMode::MarkdownOnly);
        auto *gutter = editor.findChild<QWidget *>("lineNumbers");
        QVERIFY(gutter && gutter->isVisible());
        for (const auto &scheme : Ui::schemes()) {
            Ui::applyTheme(scheme);
            editor.applyPreferences();
            const auto pixels = gutter->grab().toImage();
            QCOMPARE(pixels.pixelColor(0, 0), Ui::colors().paper);
            QCOMPARE(pixels.pixelColor(pixels.width() - 1, 0), Ui::colors().border);
        }
        QCOMPARE(editor.document()->revision(), revision);
        QCOMPARE(editor.document()->availableUndoSteps(), steps);
        QCOMPARE(edits.count(), 0);
        QCOMPARE(editor.toPlainText(), body + " edited");
        editor.undo();
        QCOMPARE(editor.toPlainText(), body);
        editor.redo();
        QCOMPARE(editor.toPlainText(), body + " edited");
    }
};
QTEST_MAIN(EditorTest)
#include "editor_test.moc"
