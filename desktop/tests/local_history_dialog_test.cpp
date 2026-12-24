#include "editor/Editor.h"
#include "ui/Theme.h"
#include "ui/Window.h"

#include <QAction>
#include <QApplication>
#include <QFile>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScopeGuard>
#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>

namespace {
QByteArray contents(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

void answerRestore(QDialog *parent, bool accept) {
    QTimer::singleShot(0, parent, [accept] {
        auto *message = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
        QVERIFY(message);
        const auto close = qScopeGuard([message] {
            if (message->isVisible())
                message->reject();
        });
        QCOMPARE(message->defaultButton(), message->button(QMessageBox::Cancel));
        if (!accept)
            return;
        for (auto *button : message->buttons()) {
            if (message->buttonRole(button) == QMessageBox::AcceptRole) {
                button->click();
                return;
            }
        }
        QFAIL("Missing restore confirmation");
    });
}
} // namespace

class LocalHistoryDialogTest : public QObject {
    Q_OBJECT
    QTemporaryDir settings;

  private slots:
    void initTestCase() {
        QVERIFY(settings.isValid());
        QCoreApplication::setOrganizationName("VesperTests");
        QCoreApplication::setApplicationName("FileHistoryDialog");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        for (auto scope : {QSettings::UserScope, QSettings::SystemScope})
            QSettings::setPath(QSettings::IniFormat, scope, settings.path());
        Ui::applyTheme();
    }

    void restoresOneNoteAndKeepsTheCurrentDraft() {
        QTemporaryDir workspace;
        QVERIFY(workspace.isValid());
        const auto path = workspace.filePath("Note.md");
        QFile note(path);
        QVERIFY(note.open(QIODevice::WriteOnly));
        QCOMPARE(note.write("Initial"), 7);
        note.close();

        Window window(path);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        window.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        QVERIFY(window.active());
        auto *editor = window.active()->editor();
        editor->setFocus();
        editor->moveCursor(QTextCursor::End);
        editor->insertPlainText(" draft");
        QTRY_COMPARE(contents(path), "Initial draft"); // ordinary autosave
        editor->insertPlainText(" <b>final</b>");
        QTest::keyClick(editor, Qt::Key_S, Qt::ControlModifier);
        const QByteArray current = "Initial draft <b>final</b>";
        QCOMPARE(contents(path), current);

        QAction *history = nullptr;
        for (auto *action : window.actions())
            if (action->text() == "File history")
                history = action;
        QVERIFY(history);
        bool restored = false;
        QTimer::singleShot(0, &window, [&] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            const auto close = qScopeGuard([dialog] {
                if (dialog->isVisible())
                    dialog->reject();
            });
            QCOMPARE(dialog->objectName(), "localHistory");
            auto *versions = dialog->findChild<QListWidget *>("localVersions");
            auto *preview = dialog->findChild<QPlainTextEdit *>("versionPreview");
            auto *restore = dialog->findChild<QPushButton *>("restoreVersion");
            QVERIFY(versions && preview && restore);
            QVERIFY(preview->isReadOnly());
            QTRY_COMPARE(versions->count(), 2);
            QTRY_COMPARE(preview->toPlainText(), "Initial draft");
            versions->setCurrentRow(1);
            QTRY_COMPARE(preview->toPlainText(), "Initial");
            QVERIFY(restore->isEnabled());
            answerRestore(dialog, false);
            restore->click();
            QVERIFY(dialog->isVisible());
            QCOMPARE(contents(path), current);
            answerRestore(dialog, true);
            restore->click();
            QTRY_VERIFY(!dialog->isVisible());
            restored = true;
        });
        history->trigger();
        QVERIFY(restored);
        QCOMPARE(contents(path), "Initial");
        QCOMPARE(window.active()->markdown(), "Initial");
        QVERIFY(!window.active()->dirty());

        // Reopen through the command, as a user would to reverse the restore.
        bool preserved = false;
        QTimer::singleShot(0, &window, [&] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            const auto close = qScopeGuard([dialog] { dialog->reject(); });
            auto *preview = dialog->findChild<QPlainTextEdit *>("versionPreview");
            QVERIFY(preview);
            QTRY_COMPARE(preview->toPlainText().toUtf8(), current);
            preserved = true;
        });
        history->trigger();
        QVERIFY(preserved);
        QVERIFY(window.close());
        QCOMPARE(contents(path), "Initial");
        QVERIFY(!QFileInfo::exists(workspace.filePath(".git")));
    }
};

QTEST_MAIN(LocalHistoryDialogTest)
#include "local_history_dialog_test.moc"
