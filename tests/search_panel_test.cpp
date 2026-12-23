#include "editor/Editor.h"
#include "ui/Explorer.h"
#include "ui/SearchPanel.h"
#include "ui/Theme.h"
#include "ui/Window.h"
#include <QApplication>
#include <QCheckBox>
#include <QLineEdit>
#include <QListWidget>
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
