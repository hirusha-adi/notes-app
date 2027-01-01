#include "app/Terminal.h"
#include "app/TerminalLink.h"
#include "editor/Editor.h"
#include "reader/Reader.h"
#include "ui/Explorer.h"
#include "ui/Theme.h"
#include "ui/Window.h"
#include "workspace/Vault.h"
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QInputDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QScopeGuard>
#include <QScrollBar>
#include <QSettings>
#include <QSignalSpy>
#include <QSlider>
#include <QTabBar>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>
#include <QToolButton>
#include <QWheelEvent>
#include <QtConcurrentRun>
#include <memory>

namespace {
void writeFile(const QString &file, const QByteArray &data) {
    QFile f(file);
    QVERIFY(f.open(QIODevice::WriteOnly));
    QCOMPARE(f.write(data), data.size());
}
QByteArray contents(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return f.readAll();
}
bool showForShortcuts(Window &window) {
    window.show();
    if (!QTest::qWaitForWindowExposed(&window))
        return false;
    window.activateWindow();
    return QTest::qWaitForWindowActive(&window);
}
void answerDialog(const QString &answer) {
    QTimer::singleShot(40, qApp, [answer] {
        auto *dialog = qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        dialog->setTextValue(answer);
        dialog->accept();
    });
}
} // namespace

class WorkspaceTest : public QObject {
    Q_OBJECT
    QTemporaryDir sandbox;

  private slots:
    void initTestCase() {
        QVERIFY(sandbox.isValid());
        QCoreApplication::setOrganizationName("VesperTests");
        QCoreApplication::setApplicationName("WorkspaceTests");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, sandbox.path());
        Ui::applyTheme();
    }
    void search() {
        QTemporaryDir vault;
        QDir root(vault.path());
        for (auto sub : {"_images", ".git", "Notes"})
            QVERIFY(root.mkdir(sub));
        writeFile(root.filePath("_images/file.md"), "ignore");
        writeFile(root.filePath(".git/unrelated.md"), "ignore");
        writeFile(root.filePath("Plain.txt"), "ignore");
        writeFile(root.filePath("Notes/Story.MARKDOWN"), QByteArray(131070, 'a') + "choose the path");
        auto index = Vault::scan(vault.path());
        QCOMPARE(index.folders, QStringList{"Notes"});
        QCOMPARE(index.notes, QStringList{"Notes/Story.MARKDOWN"});
        const auto hits =
            QtConcurrent::run(Vault::search, vault.path(), index.notes, QString("CHOOSE")).results();
        QCOMPARE(hits.size(), 1);
        QCOMPARE(hits.first().offset, 131070);
        QVERIFY(!Vault::validName(".."));
        QVERIFY(!Vault::validName("CON.md"));
        QVERIFY(!Vault::validName("/a"));
        QVERIFY(Vault::validName("Road map — 2"));
    }
    void editReadAndRestore() {
        QTemporaryDir vault;
        const auto path = vault.filePath("Welcome.md");
        writeFile(path, "# Home\n\nA **first** note\n");
        {
            Window w(vault.path());
            QVERIFY(showForShortcuts(w));
            QTRY_VERIFY(w.active());
            auto *pane = w.active();
            auto *edit = pane->editor();
            edit->setFocus();
            edit->moveCursor(QTextCursor::End);
            edit->insertPlainText("changes\n");
            QTRY_VERIFY_WITH_TIMEOUT(contents(path).endsWith("changes\n"), 3000);
            QTest::keyClick(edit, Qt::Key_E, Qt::ControlModifier);
            QCOMPARE(pane->mode(), NotePane::Read);
            const auto *read = pane->findChild<Reader *>();
            QVERIFY(read && read->isVisible() && read->isReadOnly());
            QVERIFY(read->toPlainText().contains("A first note"));
            QTest::keyClick(&w, Qt::Key_E, Qt::ControlModifier | Qt::ShiftModifier);
            QCOMPARE(pane->mode(), NotePane::Source);
            answerDialog("Ideas");
            QTest::keyClick(edit, Qt::Key_N, Qt::ControlModifier);
            QTRY_VERIFY(w.active() != pane);
            QCOMPARE(w.active()->path(), vault.filePath("Ideas.md"));
            w.active()->editor()->insertPlainText("A new idea\n");
            w.explorer()->setBookmark(w.active()->path(), true);
            w.activateWindow();
            QTRY_VERIFY(w.isActiveWindow());
            answerDialog("Ideas for tomorrow");
            QTest::keyClick(&w, Qt::Key_F2);
            QCOMPARE(w.active()->path(), vault.filePath("Ideas for tomorrow.md"));
            QVERIFY(w.explorer()->bookmarked(w.active()->path()));
            QCOMPARE(contents(w.active()->path()), "A new idea\n");
            QVERIFY(w.close());
        }
        {
            Window w(vault.path());
            w.show();
            QVERIFY(w.active());
            QCOMPARE(w.findChild<QTabBar *>()->count(), 2);
            QCOMPARE(w.active()->markdown(), "A new idea\n");
            w.openNote(path);
            QCOMPARE(w.active()->mode(), NotePane::Source);
            writeFile(path, "Changed externally");
            w.active()->checkExternal();
            QCOMPARE(w.active()->markdown(), "Changed externally");
            QVERIFY(w.close());
        }
    }
    void creationDestination_data() {
        QTest::addColumn<bool>("folder");
        QTest::addColumn<QString>("selection");
        QTest::addColumn<QString>("expected");
        for (bool folder : {false, true}) {
            const QByteArray prefix = folder ? "folder-" : "note-";
            QTest::newRow(prefix + "selected") << folder << "selected" << "Projects/Ideas";
            QTest::newRow(prefix + "refresh") << folder << "refresh" << "Projects/Ideas";
            QTest::newRow(prefix + "cleared") << folder << "cleared" << "Writing/Drafts";
            QTest::newRow(prefix + "blank") << folder << "blank" << "Writing/Drafts";
            QTest::newRow(prefix + "deleted") << folder << "deleted" << "Writing/Drafts";
            QTest::newRow(prefix + "file") << folder << "file" << "Writing/Drafts";
            QTest::newRow(prefix + "none") << folder << "none" << "Writing/Drafts";
            QTest::newRow(prefix + "root") << folder << "root" << "";
        }
    }

    void creationDestination() {
        QFETCH(bool, folder);
        QFETCH(QString, selection);
        QFETCH(QString, expected);
        QTemporaryDir vault;
        QDir root(vault.path());
        QVERIFY(root.mkpath("Projects/Ideas"));
        if (selection != "root") {
            QVERIFY(root.mkpath("Writing/Drafts"));
            writeFile(root.filePath("Writing/Drafts/Open.md"), "# Active");
        }
        if (selection == "file")
            writeFile(root.filePath("Projects/Other.md"), "# Other");
        Window w(vault.path());
        auto *explorer = w.explorer();
        auto *tree = explorer->findChild<QTreeWidget *>("files");
        QVERIFY(tree);
        QVERIFY(showForShortcuts(w));
        QTRY_VERIFY(!tree->findItems("Projects", Qt::MatchExactly).isEmpty());
        QCOMPARE(w.active() == nullptr, selection == "root");
        if (selection == "none") {
            tree->setCurrentItem(nullptr);
        } else if (selection != "root") {
            const bool file = selection == "file";
            if (file)
                w.openNote(root.filePath("Writing/Drafts/Open.md"));
            const auto matches =
                tree->findItems(file ? "Other.md" : "Ideas", Qt::MatchExactly | Qt::MatchRecursive);
            QCOMPARE(matches.size(), 1);
            tree->setCurrentItem(matches.first());
            if (selection == "cleared")
                tree->clearSelection(); // Qt still has a current item.
            if (selection == "blank") {
                const QPoint blank(20, tree->viewport()->height() - 5);
                QVERIFY(!tree->itemAt(blank));
                QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, blank);
                QVERIFY(tree->selectedItems().isEmpty());
            }
            if (selection == "deleted")
                QVERIFY(root.rmdir("Projects/Ideas"));
            if (selection == "refresh") {
                QVERIFY(root.mkdir("Another"));
                explorer->refresh();
                QTRY_VERIFY(!tree->findItems("Another", Qt::MatchExactly).isEmpty());
            }
        }

        QToolButton *create = nullptr;
        for (auto *button : explorer->findChildren<QToolButton *>())
            if (button->accessibleName() == (folder ? "New folder" : "New note"))
                create = button;
        QVERIFY(create);
        answerDialog("Here");
        QTest::mouseClick(create, Qt::LeftButton);
        const QFileInfo created(QDir(root.filePath(expected)), folder ? "Here" : "Here.md");
        QVERIFY2(folder ? created.isDir() : created.isFile(), qPrintable(created.absoluteFilePath()));
        QVERIFY(w.close());
    }

    void sidebarMoves() {
        QTemporaryDir vault;
        QDir root(vault.path());
        QVERIFY(root.mkpath("Drafts/Plans"));
        QVERIFY(root.mkdir("Archive"));
        const auto note = root.filePath("Ideas.md");
        writeFile(note, "Draft");
        writeFile(root.filePath("Archive/Index.md"), "Index");
        Window w(note);
        QVERIFY(showForShortcuts(w));
        auto *files = w.explorer();
        auto *tree = files->findChild<QTreeWidget *>("files");
        QVERIFY(tree && tree->dragEnabled() && tree->viewport()->acceptDrops());
        QTRY_COMPARE(files->notes().size(), 2);
        files->setBookmark(note, true);

        // Use the tree's real drag payload without depending on a platform drag loop.
        auto drop = [&](const QString &source, const QString &target, bool accepted = true) {
            tree->expandAll();
            auto *viewport = tree->viewport();
            QPoint pos(15, viewport->height() - 4);
            if (target == "/") {
                viewport = files->findChild<QFrame *>("filesHeading");
                QVERIFY(viewport);
                pos = viewport->rect().center();
            } else if (target.isEmpty()) {
                QVERIFY(!tree->indexAt(pos).isValid());
            } else {
                files->reveal(root.filePath(target));
                pos = tree->visualRect(tree->currentIndex()).center();
                QCOMPARE(tree->indexAt(pos).data(Qt::UserRole).toString(), target);
            }
            files->reveal(root.filePath(source));
            QCOMPARE(tree->currentIndex().data(Qt::UserRole).toString(), source);
            std::unique_ptr<QMimeData> data(tree->model()->mimeData({tree->currentIndex()}));
            QVERIFY(data);
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
            const QPointF dragPosition(pos);
#else
            const QPoint dragPosition(pos);
#endif
            QDragEnterEvent enter(dragPosition, Qt::MoveAction, data.get(), Qt::LeftButton, {});
            QApplication::sendEvent(viewport, &enter);
            QDragMoveEvent move(dragPosition, Qt::MoveAction, data.get(), Qt::LeftButton, {});
            QApplication::sendEvent(viewport, &move);
            QCOMPARE(move.isAccepted(), accepted);
            QDropEvent end(pos, Qt::MoveAction, data.get(), Qt::LeftButton, {});
            QApplication::sendEvent(viewport, &end);
            QCOMPARE(end.isAccepted(), accepted);
        };

        drop("Drafts", "Drafts", false);
        drop("Drafts", "Drafts/Plans", false);
        drop("Ideas.md", {}, false);
        QVERIFY(root.exists("Drafts/Plans"));
        w.active()->editor()->moveCursor(QTextCursor::End);
        w.active()->editor()->insertPlainText(" edits");
        drop("Ideas.md", "Drafts");
        QTRY_VERIFY(files->notes().contains("Drafts/Ideas.md"));
        QCOMPARE(contents(root.filePath("Drafts/Ideas.md")), "Draft edits");
        QVERIFY(!QFileInfo::exists(note));

        // Dropping on a note targets its containing folder.
        drop("Drafts", "Archive/Index.md");
        QTRY_VERIFY(files->notes().contains("Archive/Drafts/Ideas.md"));
        const auto nested = root.filePath("Archive/Drafts/Ideas.md");
        QCOMPARE(tree->currentIndex().data(Qt::UserRole).toString(), "Archive/Drafts");
        QVERIFY(tree->isExpanded(tree->currentIndex()));
        QVERIFY(root.exists("Archive/Drafts/Plans"));
        QVERIFY(!root.exists("Drafts"));
        QCOMPARE(w.active()->path(), nested);
        QVERIFY(files->bookmarked(nested));
        QVERIFY(!files->bookmarked(note));

        drop("Archive/Drafts/Ideas.md", {});
        QTRY_VERIFY(files->notes().contains("Ideas.md"));
        QVERIFY(!QFileInfo::exists(nested));
        QCOMPARE(contents(note), "Draft edits");
        QCOMPARE(w.active()->path(), note);
        QVERIFY(files->bookmarked(note));

        drop("Archive/Drafts", "/");
        QTRY_VERIFY(root.exists("Drafts/Plans"));
        QVERIFY(!root.exists("Archive/Drafts"));

        // A file created after the last scan must not be overwritten.
        const auto existing = root.filePath("Archive/Ideas.md");
        writeFile(existing, "Keep");
        QTimer::singleShot(30, &w, [] {
            auto *warning = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            QVERIFY(warning);
            warning->accept();
        });
        drop("Ideas.md", "Archive");
        QCOMPARE(contents(existing), "Keep");
        QCOMPARE(contents(note), "Draft edits");
        QVERIFY(w.close());
    }

    void terminalTarget() {
        QTemporaryDir vault;
        const auto directory = vault.filePath("Plans & ideas");
        QVERIFY(QDir().mkdir(directory));
        writeFile(directory + "/Trip.md", "Notes");
        writeFile(vault.filePath("Home.md"), "Home");
        Explorer explorer;
        explorer.resize(260, 640);
        explorer.setRoot(vault.path());
        explorer.show();
        QVERIFY(QTest::qWaitForWindowExposed(&explorer));
        auto *tree = explorer.findChild<QTreeWidget *>("files");
        QVERIFY(tree);
        QTRY_COMPARE(tree->topLevelItemCount(), 2);
        auto *folder = tree->findItems("Plans & ideas", Qt::MatchExactly).value(0);
        QVERIFY(folder && folder->childCount() == 1);
        folder->setExpanded(true);
        explorer.reveal(vault.filePath("Home.md"));
        QSignalSpy requests(&explorer, &Explorer::terminalRequested);
        QSignalSpy opened(&explorer, &Explorer::openRequested);
        auto invoke = [&](QPoint pos, const QString &expected) {
            auto *viewport = tree->viewport();
            QContextMenuEvent event(QContextMenuEvent::Mouse, pos, viewport->mapToGlobal(pos));
            QTimer::singleShot(30, &explorer, [] {
                auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
                QVERIFY(menu);
                menu->close();
                for (auto *action : menu->actions()) {
                    if (action->text() == "Open in terminal") {
                        action->trigger();
                        return;
                    }
                }
                QFAIL("Missing Open in terminal");
            });
            QApplication::sendEvent(viewport, &event);
            QCOMPARE(requests.count(), 1);
            QCOMPARE(requests.takeFirst().first().toString(), expected);
        };
        invoke(tree->visualItemRect(folder).center(), directory);
        invoke(tree->visualItemRect(folder->child(0)).center(), directory);
        explorer.reveal(directory);
        invoke({20, tree->viewport()->height() - 5}, vault.path());
        QCOMPARE(opened.count(), 0);
        QVERIFY(!Terminal::open(vault.filePath("missing")).isEmpty());
    }

    void webTerminalLink() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const auto root = QFileInfo(data.path()).canonicalFilePath() + "/My Notes";
        const auto target = root + "/A + B/One & Two";
        QVERIFY(QDir().mkpath(target));
        const QString prefix = "vesper-notes://terminal?workspace=My+Notes&folder=";
        const auto link = Terminal::Link::parse(prefix + "A+%2B%20B%2FOne+%26+Two");
        QVERIFY(link);
        QCOMPARE(link->resolve(root), target);
        QVERIFY(link->resolve(data.path()).isEmpty());
        const auto top = Terminal::Link::parse(prefix);
        QVERIFY(top);
        QCOMPARE(top->resolve(root), root);
        QSettings().setValue("workspace", root);
        bool confirmed = false;
        QTimer::singleShot(30, qApp, [&] {
            auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            if (dialog) {
                confirmed = dialog->textFormat() == Qt::PlainText &&
                            dialog->text().contains(QDir::toNativeSeparators(target)) &&
                            dialog->defaultButton() == dialog->button(QMessageBox::Cancel);
                dialog->reject();
            }
        });
        QCOMPARE(link->confirmAndOpen(), 0);
        QVERIFY(confirmed);
        QVERIFY(QDir(target).removeRecursively());
        QVERIFY(link->resolve(root).isEmpty());
#ifdef Q_OS_UNIX
        QVERIFY(QFile::link(data.path(), target));
        QVERIFY(link->resolve(root).isEmpty());
#endif
    }

    void rejectUnsafeTerminalLinks() {
        const QString prefix = "vesper-notes://terminal?workspace=Notes&folder=";
        for (const auto *path : {"%2Fetc",         "A%2F..",        "%2e%2E%2Fescape",
                                 "C%3A%5Cwindows", "A%2F.git",      "_Backups",
                                 "_images",        "%00",           "%09",
                                 "x%7F",           "%ff",           "a%2fb//c",
                                 "a%5cb",          "%E2%80%AEevil", "name%xx",
                                 "x&cmd=start",    "x#fragment",    "x&folder=y",
                                 "x%0A",           "a%2F.hidden"})
            QVERIFY2(!Terminal::Link::parse(prefix + path), path);
        QVERIFY(!Terminal::Link::parse("vesper-notes://terminal?workspace=..&folder="));
        QVERIFY(!Terminal::Link::parse("vesper-notes://terminal?workspace=a%2Fb&folder="));
        QVERIFY(!Terminal::Link::parse("vesper-notes://other?workspace=Notes&folder="));
        QVERIFY(!Terminal::Link::parse("vesper-notes://terminal?workspace=Notes"));
    }

#ifdef Q_OS_LINUX
    void detachedTerminal() {
        QTemporaryDir vault;
        const auto folder = vault.filePath("Notes & drafts $1");
        QVERIFY(QDir().mkdir(folder));
        const auto executable = vault.filePath("test terminal");
        writeFile(executable, "#!/bin/sh\npwd -P > observed\n");
        QVERIFY(QFile::setPermissions(executable, QFile::ReadOwner | QFile::ExeOwner));
        const auto restore = qScopeGuard([path = qgetenv("PATH"), terminal = qgetenv("TERMINAL")] {
            qputenv("PATH", path);
            if (terminal.isNull())
                qunsetenv("TERMINAL");
            else
                qputenv("TERMINAL", terminal);
        });
        qputenv("PATH", vault.path().toLocal8Bit());
        qputenv("TERMINAL", executable.toLocal8Bit());
        const auto original = QDir::currentPath();
        QCOMPARE(Terminal::open(folder), QString());
        QCOMPARE(QDir::currentPath(), original);
        const auto observed = folder + "/observed";
        QTRY_VERIFY(QFileInfo(observed).size() > 0);
        QCOMPARE(QString::fromLocal8Bit(contents(observed)).trimmed(), QDir(folder).canonicalPath());
        qunsetenv("TERMINAL");
        QVERIFY(!Terminal::open(folder).isEmpty());
    }
#endif

    void editorZoomShortcuts() {
        QTemporaryDir vault;
        const auto one = vault.filePath("One.md"), two = vault.filePath("Two.md");
        writeFile(one, "First note");
        writeFile(two, "Second note");
        const auto settings = vault.filePath("config.json");
        const QByteArray original =
            R"({"vesper":{"editor/fontSize":20,"editor/monoSize":14,"backup/enabled":false}})";
        writeFile(settings, original);
        Window w(one);
        QVERIFY(showForShortcuts(w));
        auto *tree = w.explorer()->findChild<QTreeWidget *>("files");
        QVERIFY(tree && w.active());
        const auto sidebarFont = tree->font();
        auto *first = w.active()->editor();
        QCOMPARE(first->font().pixelSize(), 20);
        first->selectAll();
        QTest::keyClick(first, Qt::Key_Plus, Qt::ControlModifier);
        QCOMPARE(first->font().pixelSize(), 22);
        QCOMPARE(first->textCursor().selectedText(), "First note");
        QVERIFY(!w.active()->dirty());

        w.openNote(two);
        QCoreApplication::processEvents();
        auto *pane = w.active();
        auto *edit = pane->editor();
        QVERIFY(edit != first);
        QCOMPARE(edit->font().pixelSize(), 22);
        QTest::keyClick(edit, Qt::Key_Equal, Qt::ControlModifier);
        QCOMPARE(first->font().pixelSize(), 24);
        pane->setMode(NotePane::Source);
        QTest::keyClick(edit, Qt::Key_Plus, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(edit->font().pixelSize(), 26);
        pane->setMode(NotePane::Read);
        auto *reader = pane->findChild<Reader *>();
        QVERIFY(reader && reader->isVisible());
        QCOMPARE(reader->font().pixelSize(), 26);
        QTest::keyClick(reader, Qt::Key_Minus, Qt::ControlModifier);
        QCOMPARE(reader->font().pixelSize(), 24);

        pane->setMode(NotePane::MarkdownOnly);
        QCOMPARE(edit->font().pixelSize(), 17);
        QTest::keyClick(edit, Qt::Key_Minus, Qt::ControlModifier | Qt::KeypadModifier);
        QCOMPARE(edit->font().pixelSize(), 15);
        QTest::keyClick(edit, Qt::Key_Plus, Qt::ControlModifier | Qt::KeypadModifier);
        QCOMPARE(edit->font().pixelSize(), 17);
        QCOMPARE(tree->font(), sidebarFont);
        QCOMPARE(contents(settings), original);
        QTest::keyClick(edit, Qt::Key_0, Qt::ControlModifier);
        QCOMPARE(edit->font().pixelSize(), 14);
        QCOMPARE(first->font().pixelSize(), 20);
        for (int i = 0; i < 6; ++i)
            QTest::keyClick(edit, Qt::Key_Minus, Qt::ControlModifier);
        QCOMPARE(edit->font().pixelSize(), 7);
        for (int i = 0; i < 26; ++i)
            QTest::keyClick(edit, Qt::Key_Plus, Qt::ControlModifier);
        QCOMPARE(edit->font().pixelSize(), 42);
        QCOMPARE(pane->markdown(), "Second note");
        QVERIFY(!pane->dirty());
        QVERIFY(w.close());
    }

    void wordWrapToggle() {
        QTemporaryDir vault;
        const auto one = vault.filePath("One.md"), two = vault.filePath("Two.md");
        const auto text = QByteArray("A long line of prose. ").repeated(50) + "End.";
        writeFile(one, text);
        writeFile(two, (text + "\n").repeated(80));
        {
            Window w(one);
            QVERIFY(showForShortcuts(w));
            auto *button = w.findChild<QToolButton *>("wordWrap");
            QVERIFY(button && button->isVisible() && button->isChecked());
            QCOMPARE(button->text(), "Word Wrap");
            auto *pane = w.active();
            auto *edit = pane->editor();
            QTRY_VERIFY(edit->document()->firstBlock().layout()->lineCount() > 1);
            edit->selectAll();
            QTest::mouseClick(button, Qt::LeftButton);
            QVERIFY(!button->isChecked());
            QCOMPARE(pane->mode(), NotePane::Live);
            QTRY_VERIFY(edit->horizontalScrollBar()->isVisible());
            QTRY_COMPARE(edit->document()->firstBlock().layout()->lineCount(), 1);
            QCOMPARE(edit->textCursor().selectedText().toUtf8(), text);

            pane->setMode(NotePane::Read);
            auto *reader = pane->findChild<Reader *>();
            QVERIFY(reader);
            QTRY_VERIFY(reader->horizontalScrollBar()->isVisible());
            button->click();
            QCOMPARE(pane->mode(), NotePane::Read);
            QTRY_VERIFY(reader->document()->firstBlock().layout()->lineCount() > 1);
            QTRY_VERIFY(!reader->horizontalScrollBar()->isVisible());
            pane->setMode(NotePane::MarkdownOnly);
            QTRY_VERIFY(edit->document()->firstBlock().layout()->lineCount() > 1);
            button->click();
            QTRY_VERIFY(edit->horizontalScrollBar()->isVisible());
            QCOMPARE(pane->markdown().toUtf8(), text);
            QVERIFY(!pane->dirty());

            w.openNote(two);
            QVERIFY(w.active() && w.active() != pane);
            QTRY_VERIFY(w.active()->editor()->horizontalScrollBar()->isVisible());
            w.active()->setMode(NotePane::Source);
            QVERIFY(w.close());
        }
        Window restored(vault.path());
        QVERIFY(showForShortcuts(restored));
        auto *button = restored.findChild<QToolButton *>("wordWrap");
        QVERIFY(button && !button->isChecked());
        QVERIFY(restored.active());
        QCOMPARE(restored.active()->mode(), NotePane::Source);
        auto *edit = restored.active()->editor();
        QTRY_VERIFY(edit->horizontalScrollBar()->isVisible());
        edit->verticalScrollBar()->setValue(20);
        const auto first = edit->cursorForPosition({0, 0}).blockNumber();
        QVERIFY(first > 0);
        button->click();
        QTRY_VERIFY(!edit->horizontalScrollBar()->isVisible());
        QCOMPARE(edit->cursorForPosition({0, 0}).blockNumber(), first);
        QCOMPARE(contents(one), text);
        QVERIFY(!QFileInfo::exists(vault.filePath("config.json")));
    }

    void markdownOnlyMode() {
        QTemporaryDir vault;
        const auto path = vault.filePath("Raw.md");
        const auto other = vault.filePath("Second.md");
        writeFile(path, "# Heading\n\n- [ ] Task");
        writeFile(other, "**text**");
        {
            Window w(path);
            QVERIFY(showForShortcuts(w));
            auto *pane = w.active();
            auto *edit = pane->editor();
            auto *button = w.findChild<QToolButton *>("markdownOnly");
            QVERIFY(button);
            QTest::keyClick(edit, Qt::Key_M, Qt::ControlModifier | Qt::ShiftModifier);
            QCOMPARE(pane->mode(), NotePane::MarkdownOnly);
            QVERIFY(button->isChecked());
            QVERIFY(!pane->dirty());
            edit->moveCursor(QTextCursor::End);
            QTest::keyClick(edit, Qt::Key_Return);
            QTest::keyClicks(edit, "## New");
            QTest::mouseClick(button, Qt::LeftButton);
            QCOMPARE(pane->mode(), NotePane::Live);
            QTest::mouseClick(button, Qt::LeftButton);
            QCOMPARE(pane->mode(), NotePane::MarkdownOnly);
            QVERIFY(pane->flush());
            QCOMPARE(contents(path), "# Heading\n\n- [ ] Task\n## New");
            QTest::keyClick(edit, Qt::Key_E, Qt::ControlModifier);
            QCOMPARE(pane->mode(), NotePane::Read);
            QVERIFY(!button->isChecked());
            w.openNote(other);
            QCOMPARE(w.active()->mode(), NotePane::Live);
            button->click();
            QVERIFY(w.close());
        }
        {
            Window w(vault.path());
            QVERIFY(showForShortcuts(w));
            QCOMPARE(w.active()->mode(), NotePane::MarkdownOnly);
            w.openNote(path);
            QCOMPARE(w.active()->mode(), NotePane::Read);
            QTest::keyClick(&w, Qt::Key_E, Qt::ControlModifier);
            QCOMPARE(w.active()->mode(), NotePane::MarkdownOnly);
            QVERIFY(w.findChild<QToolButton *>("markdownOnly")->isChecked());
            QVERIFY(!w.active()->dirty());
            QVERIFY(w.close());
        }
    }

    void markdownOnlyDefault() {
        QTemporaryDir vault;
        const auto path = vault.filePath("One.md");
        const auto other = vault.filePath("Two.md");
        writeFile(path, "# Hello");
        writeFile(other, "## World");
        // Reading view keeps its original persisted value, even though the
        // Markdown-only menu item appears before it in the settings dialog.
        QSettings().setValue("mode", 2);
        Window w(path);
        QVERIFY(showForShortcuts(w));
        QCOMPARE(w.active()->mode(), NotePane::Read);
        QTimer::singleShot(40, &w, [] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            auto *choice = dialog->findChild<QComboBox *>("defaultMode");
            if (!choice) {
                dialog->reject();
                QFAIL("Missing default view setting");
            }
            const QString initial = choice->currentText();
            choice->setCurrentText("Markdown only");
            dialog->accept();
            QCOMPARE(initial, QString("Reading view"));
        });
        QTest::keyClick(&w, Qt::Key_Comma, Qt::ControlModifier);
        w.openNote(other);
        QSettings().remove("mode");
        QCOMPARE(w.active()->mode(), NotePane::MarkdownOnly);
        QVERIFY(!w.active()->editor()->isReadOnly());
        QVERIFY(w.close());
    }

    void workspaceNavigation() {
        QTemporaryDir vault;
        const auto path = vault.filePath("Notebook.md");
        writeFile(path, "# Home\n\nA distinctive phrase");
        Window window(path);
        auto *files = window.explorer();
        files->show();
        window.resize(640, 430);
        QVERIFY(showForShortcuts(window));
        QTRY_COMPARE(files->notes().size(), 1);
        auto *tree = files->findChild<QTreeWidget *>("files");
        auto *query = files->findChild<QLineEdit *>("workspaceSearch");
        auto *hits = files->findChild<QListWidget *>("searchResults");
        auto *pins = files->findChild<QListWidget *>("bookmarks");
        QVERIFY(tree && query && hits && pins);
        QVERIFY(tree->isVisible());
        QToolButton *bookmark = nullptr, *live = nullptr;
        for (auto *button : window.findChildren<QToolButton *>()) {
            if (button->accessibleName() == "Bookmarks")
                bookmark = button;
            if (button->accessibleName() == "Live Preview")
                live = button;
        }
        QVERIFY(live && bookmark);
        QVERIFY(live->isChecked());
        live->click();
        QVERIFY(live->isChecked());
        QCOMPARE(window.active()->mode(), NotePane::Live);
        files->setBookmark(path, true);
        bookmark->click();
        QVERIFY(pins->isVisible() && bookmark->isChecked());
        QCOMPARE(pins->item(0)->text(), "Notebook.md");
        QTest::keyClick(&window, Qt::Key_F, Qt::ControlModifier | Qt::AltModifier);
        QTRY_VERIFY(query->hasFocus());
        QTest::keyClicks(query, "distinctive");
        QVERIFY(hits->isVisible() && !bookmark->isChecked());
        QTRY_COMPARE(hits->count(), 1);
        QCOMPARE(hits->item(0)->data(Qt::UserRole).toString(), "Notebook.md");
        query->clear();
        QVERIFY(tree->isVisible());
        window.resize(1024, 750);
        QCoreApplication::processEvents();
        QVERIFY(bookmark->isVisible() && tree->isVisible());
        QVERIFY(window.close());
    }

    void visibleTabs() {
        QTemporaryDir vault;
        const auto first = vault.filePath("One.md");
        const auto second = vault.filePath("Two.md");
        writeFile(first, "1");
        writeFile(second, "2");
        Window w(first);
        // Leave enough room for both tabs even on a 640px virtual desktop.
        // Narrow tab bars are supposed to scroll to the active tab.
        w.explorer()->hide();
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        w.openNote(second);
        auto *tabs = w.findChild<QTabBar *>();
        QCoreApplication::processEvents();
        auto *scroll = w.findChild<QScrollBar *>("tabScroll");
        QVERIFY(scroll && !scroll->isVisible());
        QVERIFY(tabs->parentWidget()->width() >= tabs->sizeHint().width());
        QCOMPARE(tabs->count(), 2);
        QCOMPARE(tabs->currentIndex(), 1);
        QVERIFY2(tabs->tabRect(0).left() >= 0,
                 qPrintable(QString("Left edge %1").arg(tabs->tabRect(0).left())));
        QVERIFY(tabs->tabRect(1).right() < tabs->width());
        QTest::mouseClick(tabs, Qt::LeftButton, {}, tabs->tabRect(0).center());
        QCOMPARE(w.active()->path(), first);
        w.explorer()->show();
        w.resize(620, 410);
        QCoreApplication::processEvents();
        w.openNote(second);
        QTRY_VERIFY(tabs->parentWidget()->rect().intersects(tabs->tabRect(1).translated(tabs->pos())));
        QCOMPARE(w.active()->path(), second);
        QVERIFY(w.close());
    }

    void tabOverflow() {
        QTemporaryDir vault;
        QStringList paths;
        for (int i = 0; i < 12; ++i) {
            paths << vault.filePath(QString("Memo %1.md").arg(i));
            writeFile(paths.last(), "Text");
        }
        Window w(paths.first());
        w.resize(900, 600);
        QVERIFY(showForShortcuts(w));
        for (const auto &path : paths)
            w.openNote(path);
        auto *tabs = w.findChild<QTabBar *>();
        auto *scroll = w.findChild<QScrollBar *>("tabScroll");
        QVERIFY(tabs && scroll);
        auto *clip = tabs->parentWidget();
        auto currentVisible = [&] {
            return clip->rect().contains(tabs->tabRect(tabs->currentIndex()).translated(tabs->pos()));
        };
        QTRY_VERIFY(scroll->isVisible() && scroll->maximum() > 120);
        QTRY_VERIFY(currentVisible());
        QCOMPARE(scroll->pageStep(), clip->width());
        QCOMPARE(scroll->value(), scroll->maximum());
        auto wheel = [tabs](QPoint pixels, QPoint angle) {
            QPoint pos = tabs->tabRect(tabs->currentIndex()).center();
            QWheelEvent event(pos, tabs->mapToGlobal(pos), pixels, angle, Qt::NoButton, Qt::NoModifier,
                              Qt::NoScrollPhase, false);
            QApplication::sendEvent(tabs, &event);
        };
        wheel({}, {0, 120});
        QCOMPARE(scroll->value(), scroll->maximum() - 120);
        wheel({-31, 1}, {});
        QCOMPARE(scroll->value(), scroll->maximum() - 89);
        QCOMPARE(tabs->x(), -scroll->value());
        QCOMPARE(w.active()->path(), paths.last());

        auto *close = tabs->tabButton(0, QTabBar::RightSide);
        scroll->setValue(tabs->tabRect(0).right() - close->width());
        QTRY_VERIFY(!close->isVisible());
        scroll->setValue(0);
        QTRY_VERIFY(close->isVisible());
        const QPoint grip(8, scroll->height() / 2);
        const QPoint middle(scroll->width() / 2, grip.y());
        QTest::mousePress(scroll, Qt::LeftButton, {}, grip);
        QTest::mouseMove(scroll, middle);
        QTest::mouseRelease(scroll, Qt::LeftButton, {}, middle);
        QVERIFY(scroll->value() > 0);
        QCOMPARE(w.active()->path(), paths.last());
        QTest::keyClick(&w, Qt::Key_Tab, Qt::ControlModifier);
        QCOMPARE(w.active()->path(), paths.first());
        QCOMPARE(scroll->value(), 0);
        QTest::keyClick(&w, Qt::Key_Tab, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(w.active()->path(), paths.last());
        QTRY_VERIFY(currentVisible());
        const auto beforeEdit = tabs->sizeHint().width();
        w.active()->editor()->insertPlainText("Edited");
        QTRY_VERIFY(tabs->width() > beforeEdit);
        QCOMPARE(scroll->maximum(), tabs->width() - clip->width());
        QTRY_VERIFY(currentVisible());
        QTest::keyClick(&w, Qt::Key_S, Qt::ControlModifier);
        QTRY_COMPARE(tabs->width(), beforeEdit);
        QCOMPARE(scroll->value(), scroll->maximum());

        // Closing inactive tabs does not necessarily emit currentChanged.
        while (tabs->count() > 1) {
            auto *button = qobject_cast<QToolButton *>(tabs->tabButton(0, QTabBar::RightSide));
            QVERIFY(button);
            button->click();
        }
        QTRY_VERIFY(!scroll->isVisible());
        QCOMPARE(tabs->x(), 0);
        QVERIFY(currentVisible());
        QVERIFY(w.close());
    }

    void externalConflict() {
        QTemporaryDir vault;
        const auto path = vault.filePath("Unsaved.md");
        writeFile(path, "Start");
        Window w(path);
        w.show();
        auto *pane = w.active();
        pane->editor()->moveCursor(QTextCursor::End);
        pane->editor()->insertPlainText(" of local work");
        writeFile(path, "External update");
        pane->checkExternal();
        auto choose = [](QMessageBox::ButtonRole role) {
            QTimer::singleShot(30, qApp, [role] {
                auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                QVERIFY(box);
                for (auto *button : box->buttons()) {
                    if (box->buttonRole(button) == role) {
                        button->click();
                        return;
                    }
                }
                box->reject();
                QFAIL("Missing conflict resolution action");
            });
        };
        choose(QMessageBox::RejectRole);
        QVERIFY(!w.close());
        QCOMPARE(contents(path), "External update");
        QCOMPARE(pane->markdown(), "Start of local work");
        choose(QMessageBox::DestructiveRole);
        QVERIFY(pane->flush());
        QCOMPARE(pane->markdown(), "External update");
        QCOMPARE(contents(path), "External update");
        QVERIFY(w.close());
    }

    void twoEditsAcrossAutosave() {
        QTemporaryDir vault;
        const auto path = vault.filePath("Fast.md");
        writeFile(path, "");
        Window w(path);
        w.show();
        auto *pane = w.active();
        auto *editor = pane->editor();
        bool second = false;
        connect(pane, &NotePane::changed, &w, [&] {
            if (!second && pane->status().startsWith("Saving")) {
                second = true;
                editor->insertPlainText(" + second");
            }
        });
        editor->insertPlainText("first");
        QTRY_VERIFY_WITH_TIMEOUT(second, 3000);
        QVERIFY(w.close());
        QCOMPARE(contents(path), "first + second");
    }

    void markdownOnlyPageNumbers() {
        QTemporaryDir vault;
        const auto path = vault.filePath("Sections.md");
        constexpr int rows = NoteFile::PageBytes / 128;
        writeFile(path, (QByteArray(126, 'x') + "\r\n").repeated(2 * rows + 512));
        NotePane pane(vault.path(), path);
        QVERIFY(pane.load());
        pane.setMode(NotePane::MarkdownOnly);
        auto *edit = pane.editor();
        QCOMPARE(edit->firstLineNumber(), 1);
        pane.navigate(true);
        QCOMPARE(edit->firstLineNumber(), rows + 1);
        edit->insertPlainText("added\n\n");
        pane.navigate(true);
        QCOMPARE(edit->firstLineNumber(), 2 * rows + 3);
        pane.navigate(false);
        QCOMPARE(edit->firstLineNumber(), rows + 1);

        // A section boundary in the middle of a line doesn't advance its number.
        edit->selectAll();
        edit->insertPlainText("No final newline");
        pane.navigate(true);
        QCOMPARE(edit->firstLineNumber(), rows + 1);
        pane.navigate(false);
        QCOMPARE(pane.markdown(), "No final newline");
        QCOMPARE(edit->firstLineNumber(), rows + 1);
        pane.navigate(false);
        QCOMPARE(edit->firstLineNumber(), 1);
    }

    void markdownOnlyRestoredPageNumbers() {
        QTemporaryDir vault;
        const auto path = vault.filePath("Sections.md");
        constexpr int rows = NoteFile::PageBytes / 128;
        writeFile(path, (QByteArray(126, 'x') + "\r\n").repeated(2 * rows + 512));
        {
            Window w(path);
            auto *pane = w.active();
            QVERIFY(pane);
            QVERIFY(pane->load(2 * NoteFile::PageBytes));
            auto *edit = pane->editor();
            QSignalSpy changes(edit, &Editor::textChanged);
            pane->setMode(NotePane::MarkdownOnly);
            QTRY_COMPARE(edit->firstLineNumber(), 2 * rows + 1);
            pane->setMode(NotePane::Source);
            pane->setMode(NotePane::MarkdownOnly);
            QCOMPARE(edit->firstLineNumber(), 2 * rows + 1);
            QCOMPARE(changes.count(), 0);
            QVERIFY(!pane->dirty());
            QVERIFY(w.close());
        }
        {
            Window w(vault.path());
            auto *pane = w.active();
            QVERIFY(pane);
            QCOMPARE(pane->mode(), NotePane::MarkdownOnly);
            QCOMPARE(pane->start(), 2 * NoteFile::PageBytes);
            auto *edit = pane->editor();
            QTRY_COMPARE(edit->firstLineNumber(), 2 * rows + 1);

            // Replace two pending counts before the first finishes on the UI thread.
            QVERIFY(pane->load(NoteFile::PageBytes));
            QVERIFY(pane->load(2 * NoteFile::PageBytes));
            edit->insertPlainText("local\n");
            QVERIFY(pane->flush());
            QTRY_COMPARE(edit->firstLineNumber(), 2 * rows + 1);
            writeFile(path, (QByteArray(254, 'y') + "\r\n").repeated(rows + 256));
            pane->checkExternal();
            QTRY_COMPARE(edit->firstLineNumber(), rows + 1);
            QVERIFY(w.close());
        }
    }

    void paging() {
        QTemporaryDir vault;
        const auto path = vault.filePath("Big.md");
        const auto blob = QByteArray("Hello, world.\n").repeated(80000);
        writeFile(path, blob);
        Window w(path);
        w.show();
        auto *pane = w.active();
        QVERIFY(pane);
        const auto first = pane->markdown();
        pane->navigate(true);
        QVERIFY(pane->start() > 0);
        pane->editor()->insertPlainText("PAGE TWO\n");
        pane->navigate(false);
        QCOMPARE(pane->markdown(), first);
        QCOMPARE(contents(path), blob.left(first.size()) + "PAGE TWO\n" + blob.mid(first.size()));
        auto *position = pane->findChild<QSlider *>("position");
        QVERIFY(position && position->isVisible());
        position->setValue(10000);
        QVERIFY(pane->start() >= 2 * NoteFile::PageBytes);
        position->setValue(0);
        QCOMPARE(pane->start(), 0);
        pane->findNext("PAGE TWO");
        QTRY_COMPARE(pane->editor()->textCursor().selectedText(), QString("PAGE TWO"));
        QVERIFY(pane->start() > 0);
        position->setValue(10000);
        pane->findNext("PAGE TWO", true);
        QTRY_COMPARE(pane->editor()->textCursor().selectedText(), QString("PAGE TWO"));
        pane->findNext("not here");
        pane->editor()->insertPlainText("EDITED");
        QVERIFY(pane->markdown().contains("EDITED"));
        w.close();
    }
    void closeDuringImport() {
        QTemporaryDir vault;
        const auto path = vault.filePath("Note.md");
        writeFile(path, "");
        Window w(path);
        w.show();
        QImage image(100, 50, QImage::Format_RGB32);
        image.fill(Qt::red);
        qApp->clipboard()->setImage(image);
        w.active()->editor()->paste();
        QVERIFY(w.close());
        QVERIFY(contents(path).contains("](_images/"));
        QCOMPARE(QDir(vault.filePath("_images")).entryList(QDir::Files).size(), 1);
    }
    void cache() {
        QTemporaryDir vault;
        for (int i = 0; i < 14; ++i)
            writeFile(vault.filePath(QString("%1.md").arg(i)), "abcdefghijk");
        Window w(vault.filePath("0.md"));
        w.show();
        w.active()->editor()->moveCursor(QTextCursor::End);
        for (int i = 1; i < 14; ++i)
            w.openNote(vault.filePath(QString("%1.md").arg(i)));
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QCOMPARE(w.findChildren<Editor *>().size(), 6);
        w.openNote(vault.filePath("0.md"));
        QCOMPARE(w.active()->editor()->textCursor().position(), 11);
        QVERIFY(w.close());
    }
};
QTEST_MAIN(WorkspaceTest)
#include "workspace_test.moc"
