#include "editor/Editor.h"
#include "ui/Explorer.h"
#include "ui/SearchPanel.h"
#include "ui/Theme.h"
#include "ui/Window.h"
#include <QApplication>
#include <QCheckBox>
#include <QContextMenuEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>
#include <QTreeWidget>

namespace {
void put(const QString &path, const QByteArray &data) {
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(data), data.size());
}
QByteArray get(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}
void approveBatch() {
    QTimer::singleShot(60, qApp, [] {
        auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        for (auto *button : dialog->buttons())
            if (dialog->buttonRole(button) == QMessageBox::AcceptRole) {
                button->click();
                return;
            }
        dialog->reject();
    });
}
bool show(Window &window) {
    window.show();
    window.activateWindow();
    return QTest::qWaitForWindowExposed(&window) && QTest::qWaitForWindowActive(&window);
}
constexpr auto ctrl = Qt::ControlModifier;
constexpr auto both = ctrl | Qt::ShiftModifier;
} // namespace

class SearchPanelTest : public QObject {
    Q_OBJECT
    QTemporaryDir prefs;
  private slots:
    void initTestCase() {
        QCoreApplication::setOrganizationName("VesperTests");
        QCoreApplication::setApplicationName("SearchPanel");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, prefs.path());
        Ui::applyTheme();
    }

    void quickSearch() {
        QTemporaryDir dir;
        put(dir.filePath("test.md"), "---\ntags: [one, two]\n---\nHello");
        put(dir.filePath("lest.markdown"), "---\ntags:\n  - one\n---\n");
        put(dir.filePath("other.md"), "# one");
        Window window(dir.filePath("test.md"));
        QVERIFY(show(window));
        QTRY_COMPARE(window.explorer()->notes().size(), 3);
        auto *query = window.findChild<QLineEdit *>("workspaceSearch");
        auto *list = window.findChild<QListWidget *>("searchResults");
        for (auto input : {"*est", "{t,l}est", "#one", "tag:one"}) {
            query->setText(input);
            QTRY_COMPARE(list->count(), 2);
        }
        query->setText("#two");
        QTRY_COMPARE(list->count(), 1);
        QCOMPARE(list->item(0)->data(Qt::UserRole).toString(), "test.md");
    }

    void findByRangeAndTag() {
        QTemporaryDir dir;
        auto here = dir.filePath("first.md");
        auto there = dir.filePath("second.md");
        put(here, "\xef\xbb\xbf# Home\r\n\xf0\x9f\x8d\x8f test and lest\r\n");
        put(there, "---\ntags: [urgent, home]\n---\ntest test\n");
        Window window(here);
        QVERIFY(show(window));
        auto *panel = window.findChild<SearchPanel *>();
        auto *term = panel->findChild<QLineEdit *>("searchTerm");
        auto *tree = panel->findChild<QTreeWidget *>("matches");
        auto *scope = panel->findChild<QCheckBox *>("otherFiles");
        QTest::keyClick(&window, Qt::Key_F, ctrl);
        QTRY_VERIFY(term->hasFocus());
        QVERIFY(!scope->isChecked());
        term->setText("{t,l}est");
        QTRY_COMPARE(tree->topLevelItemCount(), 1);
        QCOMPARE(tree->topLevelItem(0)->childCount(), 2);
        QCOMPARE(window.active()->editor()->extraSelections().size(), 2);
        QTest::keyClick(term, Qt::Key_Return);
        QCOMPARE(window.active()->editor()->textCursor().selectedText(), "test");
        QTest::keyClick(term, Qt::Key_F3);
        QCOMPARE(window.active()->editor()->textCursor().selectedText(), "lest");
        scope->click();
        QTRY_COMPARE(tree->topLevelItemCount(), 2);
        panel->findChild<QToolButton *>("filters")->click();
        auto *tags = panel->findChild<QLineEdit *>("searchTags");
        tags->setText("#urgent");
        QTRY_COMPARE(tree->topLevelItemCount(), 1);
        auto *target = tree->topLevelItem(0)->child(1);
        QVERIFY(target);
        tree->scrollToItem(target);
        QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, tree->visualItemRect(target).center());
        QTRY_COMPARE(window.active()->path(), there);
        auto *editor = window.active()->editor();
        QCOMPARE(editor->textCursor().selectedText(), "test");
        QCOMPARE(editor->textCursor().selectionStart(), editor->toPlainText().lastIndexOf("test"));
        QCOMPARE(editor->extraSelections().size(), 2);
        QTest::keyClick(editor, Qt::Key_Escape);
        QVERIFY(!panel->isVisible());
        QVERIFY(editor->extraSelections().isEmpty());
    }

    void replaceAndEscape() {
        QTemporaryDir dir;
        auto first = dir.filePath("A.md"), second = dir.filePath("B.md");
        put(first, "test lest\r\n");
        put(second, "test\n");
        Window window(first);
        QVERIFY(show(window));
        auto *editor = window.active()->editor();
        editor->moveCursor(QTextCursor::End);
        editor->insertPlainText("after");
        QVERIFY(window.active()->flush());
        QTest::keyClick(editor, Qt::Key_H, ctrl);
        auto *term = window.findChild<QLineEdit *>("searchTerm");
        auto *replacement = window.findChild<QLineEdit *>("replacement");
        auto *all = window.findChild<QPushButton *>("replaceAll");
        QTRY_VERIFY(replacement->isVisible());
        term->setText("{t,l}est");
        replacement->setText("done");
        QTRY_VERIFY(all->isEnabled());
        all->click();
        QCOMPARE(get(first), "done done\r\nafter");
        QCOMPARE(get(second), "test\n");
        QCOMPARE(editor->toPlainText(), "done done\nafter");
        QTest::keyClick(editor, Qt::Key_Escape);
        QVERIFY(!term->isVisible());
        editor->moveCursor(QTextCursor::End);
        QTest::keyClick(editor, Qt::Key_X);
        QTest::keyClick(editor, Qt::Key_Z, ctrl);
        QCOMPARE(editor->toPlainText(), "done done\nafter");
        QTest::keyClick(editor, Qt::Key_Z, ctrl);
        QCOMPARE(get(first), "test lest\r\nafter");
        QCOMPARE(editor->toPlainText(), "test lest\nafter");
        QTest::keyClick(editor, Qt::Key_Z, ctrl);
        QCOMPARE(editor->toPlainText(), "test lest\n");
    }

    void replaceOneAdvancesAndContextUndo() {
        QTemporaryDir dir;
        const auto path = dir.filePath("First.md");
        put(path, "north north");
        Window window(path);
        QVERIFY(show(window));
        auto *editor = window.active()->editor();
        QTest::keyClick(editor, Qt::Key_H, ctrl);
        auto *button = window.findChild<QPushButton *>("replaceOne");
        window.findChild<QLineEdit *>("searchTerm")->setText("north");
        window.findChild<QLineEdit *>("replacement")->setText("northeast");
        QTRY_VERIFY(button->isEnabled());
        button->click();
        QCOMPARE(get(path), "northeast north");
        QTRY_COMPARE(editor->textCursor().selectedText(), "north");
        QCOMPARE(editor->textCursor().selectionStart(), 10);
        button->click();
        QCOMPARE(get(path), "northeast northeast");
        QTest::keyClick(editor, Qt::Key_Escape);
        const QPoint pos(25, 25);
        QContextMenuEvent click(QContextMenuEvent::Mouse, pos, editor->viewport()->mapToGlobal(pos));
        QTimer::singleShot(50, qApp, [] {
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            QVERIFY(menu);
            for (auto *action : menu->actions()) {
                if (action->text().startsWith("Undo replacement")) {
                    menu->close();
                    action->trigger();
                    return;
                }
            }
            menu->close();
            QFAIL("Missing workspace undo shortcut in the context menu");
        });
        QApplication::sendEvent(editor->viewport(), &click);
        QCOMPARE(get(path), "northeast north");
        QTest::keyClick(editor, Qt::Key_Z, ctrl);
        QCOMPARE(get(path), "north north");
    }

    void pagedSearchAndUndo() {
        QTemporaryDir dir;
        const auto path = dir.filePath("Long.md");
        const auto filler = QByteArray("Some Markdown here.\r\n").repeated(31000);
        put(path, filler + "needle");
        Window window(path);
        QVERIFY(show(window));
        auto *editor = window.active()->editor();
        QTest::keyClick(editor, Qt::Key_H, ctrl);
        auto *button = window.findChild<QPushButton *>("replaceOne");
        auto *term = window.findChild<QLineEdit *>("searchTerm");
        term->setText("needle");
        window.findChild<QLineEdit *>("replacement")->setText("haystack");
        QTRY_VERIFY(button->isEnabled());
        QTest::keyClick(term, Qt::Key_Return);
        QVERIFY(window.active()->start() > 0);
        QCOMPARE(editor->textCursor().selectedText(), "needle");
        button->click();
        QCOMPARE(get(path), filler + "haystack");
        QTest::keyClick(editor, Qt::Key_Escape);
        QTest::keyClick(editor, Qt::Key_Z, ctrl);
        QCOMPARE(get(path), filler + "needle");
    }

    void undoAndRedoAcrossFiles() {
        QTemporaryDir dir;
        auto first = dir.filePath("A.md"), second = dir.filePath("B.md");
        put(first, "test lest\n");
        put(second, "test!\r\n");
        Window window(first);
        QVERIFY(show(window));
        auto *edit = window.active()->editor();
        QTest::keyClick(edit, Qt::Key_H, both);
        auto *term = window.findChild<QLineEdit *>("searchTerm");
        auto *all = window.findChild<QPushButton *>("replaceAll");
        auto *replacement = window.findChild<QLineEdit *>("replacement");
        QTRY_VERIFY(term->isVisible());
        term->setText("*est");
        replacement->setText("match");
        QTRY_VERIFY(all->isEnabled());
        approveBatch();
        all->click();
        QCOMPARE(get(first), "match match\n");
        QCOMPARE(get(second), "match!\r\n");
        window.activateWindow();
        QTRY_VERIFY(window.isActiveWindow());
        QTest::keyClick(edit, Qt::Key_Escape);
        QVERIFY(!term->isVisible());
        QTest::keyClick(edit, Qt::Key_Z, ctrl);
        QCOMPARE(get(first), "test lest\n");
        QCOMPARE(get(second), "test!\r\n");
        QTest::keyClick(edit, Qt::Key_Z, both);
        QCOMPARE(get(first), "match match\n");
        QCOMPARE(get(second), "match!\r\n");
        window.openNote(second);
        QTest::keyClick(window.active()->editor(), Qt::Key_Z, ctrl);
        QCOMPARE(window.active()->markdown(), "test!\n");
        QCOMPARE(get(first), "test lest\n");
        QCOMPARE(get(second), "test!\r\n");
    }
};
QTEST_MAIN(SearchPanelTest)
#include "search_panel_test.moc"
