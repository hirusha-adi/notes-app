#include "editor/Editor.h"
#include "ui/Colors.h"
#include "ui/Explorer.h"
#include "ui/SettingsDialog.h"
#include "ui/Theme.h"
#include "ui/Window.h"
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>

namespace {
void write(const QString &path, QByteArray text) {
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(text), text.size());
}
QByteArray read(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

// Exercise the actual confirmation and completion dialogs inside their nested
// event loops. Only accept the action requested by this test.
class Confirmations : public QTimer {
  public:
    QStringList accepted;
    explicit Confirmations(const QString &title) {
        connect(this, &QTimer::timeout, this, [this, title] {
            auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            if (dialog->windowTitle() == title) {
                for (auto *button : dialog->buttons()) {
                    if (dialog->buttonRole(button) == QMessageBox::AcceptRole) {
                        accepted << button->text();
                        button->click();
                        return;
                    }
                }
            }
            dialog->reject();
        });
        start(25);
    }
};
} // namespace

class SettingsTest : public QObject {
    Q_OBJECT
    QTemporaryDir sandbox;

  private slots:
    void initTestCase() {
        QVERIFY(sandbox.isValid());
        QCoreApplication::setOrganizationName("VesperTests");
        QCoreApplication::setApplicationName("SettingsTests");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        for (auto scope : {QSettings::UserScope, QSettings::SystemScope})
            QSettings::setPath(QSettings::IniFormat, scope, sandbox.path());
        for (const auto &name : QProcessEnvironment::systemEnvironment().keys())
            if (name.startsWith("GIT_", Qt::CaseInsensitive))
                qunsetenv(name.toUtf8().constData());
        for (const auto *key : {"HOME", "USERPROFILE", "XDG_CONFIG_HOME"})
            qputenv(key, sandbox.path().toUtf8());
        Ui::applyTheme();
    }

    void neutralIrisSurfaces() {
        Ui::applyTheme();
        QCOMPARE(Ui::scheme(), "iris");
        const auto &c = Ui::colors();
        QCOMPARE(c.paper, QColor("#1e1e1e"));
        QCOMPARE(c.sidebar, QColor("#262626"));
        for (const auto &color : {c.chrome, c.surface, c.hover, c.selection, c.border, c.codeBg}) {
            QCOMPARE(color.red(), color.green());
            QCOMPARE(color.green(), color.blue());
        }
        QCOMPARE(qApp->palette().color(QPalette::Base), c.paper);
        QCOMPARE(qApp->palette().color(QPalette::Window), c.sidebar);
        QCOMPARE(qApp->palette().color(QPalette::Highlight), c.selection);
    }

    void applyWorkspacePreferences() {
        QTemporaryDir root;
        write(root.filePath("Today.md"), "My notes");
        write(root.filePath("config.json"),
              R"({"vesper":{"editor/readableWidth":true,"backup/keep":24}})");
        Window window(root.path());
        window.show();
        QTRY_VERIFY(window.active());
        auto *files = window.explorer()->findChild<QTreeWidget *>("files");
        QVERIFY(files);
        QCOMPARE(files->topLevelItem(0)->text(0), "Today.md");
        SettingsDialog dialog(&window, 0);
        dialog.show();
        auto *extensions = dialog.findChild<QCheckBox *>("showExtensions");
        auto *width = dialog.findChild<QComboBox *>("editor/textWidth");
        QVERIFY(width);
        QCOMPARE(width->currentText(), "Full width");
        auto *editor = window.active()->editor();
        QCOMPARE(editor->viewport()->x(), EditorPreferences::sideMargin(editor->width(), 0));
        width->setCurrentText("740 px");
        auto *interval = dialog.findChild<QSpinBox *>("backup/hours");
        auto *keep = dialog.findChild<QSpinBox *>("backup/keepDays");
        auto *push = dialog.findChild<QSpinBox *>("git/pushHours");
        auto *apply = dialog.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Apply);
        QVERIFY(extensions && interval && keep && push && apply);
        QVERIFY(extensions->isChecked());
        QCOMPARE(interval->minimum(), 1);
        QCOMPARE(keep->value(), 2);
        QCOMPARE(keep->minimum(), 1);
        QCOMPARE(push->minimum(), 1);
        interval->setValue(4);
        keep->setValue(6);
        extensions->click();
        apply->click();
        QCOMPARE(files->topLevelItem(0)->text(0), "Today");
        WorkspaceConfig prefs;
        QVERIFY(prefs.load(root.path()));
        QCOMPARE(prefs.value("editor/textWidth").toInt(), 740);
        QCOMPARE(prefs.value("backup/hours").toInt(), 4);
        QCOMPARE(prefs.value("backup/keepDays").toInt(), 6);
        QVERIFY(!prefs.values().contains("backup/keep"));
        QVERIFY(!prefs.value("showExtensions", true).toBool());
        extensions->click();
        width->setCurrentText("Full width");
        dialog.accept();
        QCOMPARE(editor->viewport()->x(), EditorPreferences::sideMargin(editor->width(), 0));
        QCOMPARE(files->topLevelItem(0)->text(0), "Today.md");
        QVERIFY(prefs.load(root.path()));
        QVERIFY(prefs.value("showExtensions").toBool());
        QCOMPARE(prefs.value("editor/textWidth", -1).toInt(), 0);
    }

    void appearancePreviewApplyAndCancel() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto path = root.filePath("config.json");
        const QByteArray original = R"({"vesper":{"appearance/scheme":"harbor"}})";
        write(path, original);
        write(root.filePath("Today.md"), "My notes");
        {
            Window window(root.path());
            window.show();
            QTRY_VERIFY(window.active());
            QCOMPARE(Ui::scheme(), "harbor");
            SettingsDialog dialog(&window, 4);
            dialog.show();
            auto *sections = dialog.findChild<QListWidget *>("sections");
            auto *cards = dialog.findChild<QButtonGroup *>("appearance/scheme");
            auto *buttons = dialog.findChild<QDialogButtonBox *>();
            QVERIFY(sections && cards && buttons);
            QCOMPARE(sections->currentItem()->text(), "Appearance");
            QCOMPARE(cards->buttons().size(), Ui::schemes().size());
            QVERIFY(cards->checkedButton());
            QCOMPARE(cards->checkedButton()->text(), "Harbor");
            for (const auto &id : Ui::schemes()) {
                auto *card = dialog.findChild<QRadioButton *>("appearance/" + id);
                QVERIFY(card);
                QCOMPARE(card->accessibleName(), Ui::schemeName(id));
                QTest::mouseClick(card, Qt::LeftButton);
                QCOMPARE(Ui::scheme(), id);
                QVERIFY(card->isChecked());
                QCOMPARE(read(path), original);
                QVERIFY(!window.active()->dirty());
            }
            const auto porcelain = Ui::schemes().indexOf("porcelain");
            QVERIFY(porcelain >= 0);
            QTest::keyClick(cards->button(porcelain), Qt::Key_Space);
            QCOMPARE(Ui::scheme(), "porcelain");
            buttons->button(QDialogButtonBox::Apply)->click();
            WorkspaceConfig saved;
            QVERIFY(saved.load(root.path()));
            QCOMPARE(saved.value("appearance/scheme").toString(), "porcelain");
            cards->button(0)->click();
            QCOMPARE(Ui::scheme(), Ui::schemes().first());
            sections->setCurrentRow(1);
            buttons->button(QDialogButtonBox::Cancel)->click();
            QCOMPARE(Ui::scheme(), "porcelain");
            QVERIFY(!dialog.isVisible());
            QVERIFY(window.close());
        }
        {
            Window window(root.path());
            QCOMPARE(Ui::scheme(), "porcelain");
            SettingsDialog dialog(&window, 4);
            dialog.show();
            auto *ember = dialog.findChild<QRadioButton *>("appearance/ember");
            QVERIFY(ember);
            ember->click();
            dialog.accept();
            QCOMPARE(Ui::scheme(), "ember");
            WorkspaceConfig saved;
            QVERIFY(saved.load(root.path()));
            QCOMPARE(saved.value("appearance/scheme").toString(), "ember");
        }
        QTemporaryDir other;
        QVERIFY(other.isValid());
        Window otherWindow(other.path());
        QCOMPARE(Ui::scheme(), "iris");
    }

    void compactSettingsAndFailedAppearanceSave() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto path = root.filePath("config.json");
        write(path, "{}");
        Window window(root.path());
        SettingsDialog dialog(&window, 4);
        dialog.resize(570, 390);
        dialog.show();
        auto *iris = dialog.findChild<QRadioButton *>("appearance/iris");
        auto *amoled = dialog.findChild<QRadioButton *>("appearance/amoled");
        auto *sections = dialog.findChild<QListWidget *>("sections");
        auto *pages = dialog.findChild<QStackedWidget *>("settingsPages");
        QVERIFY(iris && amoled && sections && pages);
        QTRY_VERIFY(amoled->y() > iris->y());
        for (int i = 0; i < sections->count(); ++i) {
            sections->setCurrentRow(i);
            auto *scroll = qobject_cast<QScrollArea *>(pages->currentWidget());
            QVERIFY(scroll);
            QTRY_COMPARE(scroll->horizontalScrollBar()->maximum(), 0);
        }
        dialog.resize(850, 620);
        QTRY_COMPARE(iris->y(), amoled->y());
        QVERIFY(amoled->x() > iris->x());
        QTest::mouseClick(amoled, Qt::LeftButton);
        QCOMPARE(Ui::scheme(), "amoled");
        const QByteArray external = R"({"unrelated":"preserve"})";
        write(path, external);
        auto *apply = dialog.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Apply);
        QTRY_VERIFY_WITH_TIMEOUT(apply->isEnabled(), 20000);
        apply->click();
        QVERIFY(dialog.findChild<QLabel *>("problem"));
        QCOMPARE(read(path), external);
        QTest::keyClick(&dialog, Qt::Key_Escape);
        QCOMPARE(Ui::scheme(), "iris");
        QCOMPARE(read(path), external);
    }

    void backupAndRestoreOpenTab() {
        QTemporaryDir root;
        const auto file = root.filePath("Original.md");
        write(file, "First");
        Window window(root.path());
        window.show();
        QTRY_VERIFY(window.active());
        auto *edit = window.active()->editor();
        edit->moveCursor(QTextCursor::End);
        edit->insertPlainText(" draft");
        SettingsDialog dialog(&window, 2);
        dialog.show();
        auto *backup = dialog.findChild<QPushButton *>("backupNow");
        auto *verify = dialog.findChild<QPushButton *>("verifyBackup");
        auto *restore = dialog.findChild<QPushButton *>("restoreBackup");
        QVERIFY(backup && verify && restore);
        QTRY_VERIFY(backup->isEnabled());
        backup->click();
        QTRY_VERIFY(verify->isEnabled());
        QCOMPARE(read(file), "First draft");
        verify->click();
        QTRY_VERIFY(restore->isEnabled());
        QCOMPARE(dialog.findChild<QLabel *>("feedback")->text(), "Backup verified.");
        edit->insertPlainText(" with changes");
        Confirmations confirm("Restore workspace");
        restore->click();
        QTRY_VERIFY_WITH_TIMEOUT(!dialog.isVisible(), 10000);
        QCOMPARE(confirm.accepted.size(), 2);
        QTRY_VERIFY(window.active());
        QCOMPARE(read(file), "First draft");
        QCOMPARE(window.active()->editor()->toPlainText(), "First draft");
        QVERIFY(!window.active()->editor()->document()->isUndoAvailable());
        const auto copies = Backups::list(root.path());
        QCOMPARE(copies.size(), 2);
        QCOMPARE(copies.first().kind, Backups::Kind::Safety);
        QCOMPARE(read(root.filePath("_backups/" + copies.first().id + "/files/Original.md")),
                 "First draft with changes");
        QCOMPARE(window.explorer()->notes(), QStringList{"Original.md"});
    }

    void newWorkspaceSavesWithoutCommittingBeforeScheduledTime() {
        if (QStandardPaths::findExecutable("git").isEmpty())
            QSKIP("Git is unavailable");
        QTemporaryDir root;
        const auto file = root.filePath("Last.md");
        write(file, "original");
        Window window(root.path(), true);
        window.show();
        QTRY_VERIFY(window.active());
        SettingsDialog dialog(&window, 3);
        dialog.show();
        auto *commit = dialog.findChild<QPushButton *>("commit");
        auto *push = dialog.findChild<QPushButton *>("pushNow");
        auto *autoPush = dialog.findChild<QCheckBox *>("git/pushEnabled");
        auto *automatic = dialog.findChild<QCheckBox *>("git/autoCommit");
        auto *hours = dialog.findChild<QSpinBox *>("git/commitHours");
        auto *due = dialog.findChild<QLabel *>("commitDue");
        auto *apply = dialog.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Apply);
        QVERIFY(commit && push && autoPush && automatic && hours && due && apply);
        QTRY_VERIFY_WITH_TIMEOUT(commit->isEnabled(), 20000);
        QVERIFY(!autoPush->isChecked());
        QVERIFY(!automatic->isChecked());
        QVERIFY(!hours->isEnabled());
        QCOMPARE(hours->minimum(), 1);
        QVERIFY(!push->isEnabled());
        QVERIFY(!dialog.findChild<QTreeWidget *>("commits")->currentItem());
        QVERIFY(Git::inspect(root.path()).commits.isEmpty());
        automatic->click();
        QVERIFY(hours->isEnabled());
        hours->setValue(4);
        apply->click();
        WorkspaceConfig prefs;
        QVERIFY(prefs.load(root.path()));
        QVERIFY(prefs.value("git/autoCommit").toBool());
        QCOMPARE(prefs.value("git/commitHours").toInt(), 4);
        QVERIFY(!prefs.value("git/pushEnabled").toBool());
        QVERIFY(due->text().startsWith("Next scheduled run"));
        QVERIFY(read(root.filePath(".gitignore")).contains("/_backups/"));
        QVERIFY(read(root.filePath("config.json")).contains("git/autoCommit"));
        dialog.reject();
        auto *edit = window.active()->editor();
        edit->moveCursor(QTextCursor::End);
        edit->insertPlainText(" final edit");
        window.close();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), 20000);
        QCOMPARE(read(file), "original final edit");
        const auto history = Git::inspect(root.path());
        QVERIFY2(history.error.isEmpty(), qPrintable(history.error));
        QVERIFY(history.commits.isEmpty());
        QVERIFY(!QFileInfo::exists(root.filePath(".git/index")));
    }

    void toolbarPullReloadsAndPushCommitsPendingEdits() {
        if (QStandardPaths::findExecutable("git").isEmpty())
            QSKIP("Git is unavailable");
        QTemporaryDir root, remote, other;
        QVERIFY(root.isValid() && remote.isValid() && other.isValid());
        const QString folder = QFileInfo(root.path()).canonicalFilePath();
        QCOMPARE(QProcess::execute("git", {"init", "--quiet", "--bare", "--initial-branch=main",
                                           "--template=", remote.path()}),
                 0);
        write(root.filePath("Today.md"), "initial");
        WorkspaceHistory history;
        history.configure(folder, {});
        history.start(WorkspaceHistory::Initialize);
        QTRY_VERIFY_WITH_TIMEOUT(!history.busy(), 15000);
        QVERIFY(Git::setOrigin(folder, remote.path()).error.isEmpty());
        history.start(WorkspaceHistory::Push, remote.path());
        QTRY_VERIFY_WITH_TIMEOUT(history.lastPush().isValid(), 15000);
        const auto pushed = history.lastPush();
        Window window(folder);
        window.show();
        auto *pull = window.findChild<QToolButton *>("pullNow");
        auto *push = window.findChild<QToolButton *>("pushNow");
        QTRY_VERIFY_WITH_TIMEOUT(pull && pull->isVisible() && pull->isEnabled(), 15000);
        QVERIFY(push && push->isVisible() && push->isEnabled());
        QCOMPARE(push->text(), "Push");
        QVERIFY(push->toolTip().contains(remote.path()));
        QTRY_VERIFY(window.active());
        QCOMPARE(window.active()->editor()->toPlainText(), "initial");
        QCOMPARE(
            QProcess::execute("git", {"clone", "--quiet", "--template=", remote.path(), other.path()}),
            0);
        write(other.filePath("Today.md"), "remote update");
        write(other.filePath("Tomorrow.md"), "new");
        QVERIFY(Git::commit(other.path(), "remote edit").error.isEmpty());
        QVERIFY(Git::push(other.path(), remote.path()).error.isEmpty());
        pull->click();
        QVERIFY(!window.isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(window.isEnabled(), 15000);
        QTRY_VERIFY(window.active());
        QCOMPARE(window.active()->editor()->toPlainText(), "remote update");
        QTRY_VERIFY(window.explorer()->notes().contains("Tomorrow.md"));
        QCOMPARE(history.lastPush(), pushed);

        const auto beforePush = Git::inspect(folder).commits.size();
        write(root.filePath("Added.md"), "New note");
        auto *edit = window.active()->editor();
        edit->moveCursor(QTextCursor::End);
        edit->insertPlainText(" and local edit");
        {
            Confirmations confirm("Push workspace");
            push->click();
            QCOMPARE(confirm.accepted.size(), 1);
        }
        QTRY_VERIFY_WITH_TIMEOUT(window.isEnabled() && push->isEnabled(), 15000);
        QCOMPARE(Git::inspect(folder).commits.size(), beforePush + 1);
        QVERIFY(!Git::detect(folder).hasChanges);
        const auto update = Git::pull(other.path(), remote.path());
        QVERIFY2(update.error.isEmpty(), qPrintable(update.error));
        QCOMPARE(read(other.filePath("Today.md")), "remote update and local edit");
        QCOMPARE(read(other.filePath("Added.md")), "New note");
        {
            Confirmations confirm("Push workspace");
            push->click();
            QCOMPARE(confirm.accepted.size(), 1);
        }
        QTRY_VERIFY_WITH_TIMEOUT(push->isEnabled(), 15000);
        QCOMPARE(Git::inspect(folder).commits.size(), beforePush + 1);
        window.active()->editor()->insertPlainText("unsaved ");
        pull->click();
        QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QMessageBox *>(), 15000);
        auto *warning = window.findChild<QMessageBox *>();
        QVERIFY(warning->text().contains("local changes"));
        warning->reject();
        QVERIFY(window.active()->editor()->toPlainText().contains("unsaved"));
        QVERIFY(read(root.filePath("Today.md")).contains("unsaved"));
    }

    void localPushAndScheduleConsent() {
        if (QStandardPaths::findExecutable("git").isEmpty())
            QSKIP("Git is unavailable");
        QTemporaryDir root, remote;
        QVERIFY(root.isValid() && remote.isValid());
        QCOMPARE(QProcess::execute("git", {"init", "--quiet", "--bare", "--template=", remote.path()}),
                 0);
        write(root.filePath("Push.md"), "tracking");
        Window window(root.path(), true);
        window.show();
        SettingsDialog dialog(&window, 3);
        dialog.show();
        auto *origin = dialog.findChild<QLineEdit *>("origin");
        auto *save = dialog.findChild<QPushButton *>("setRemote");
        auto *push = dialog.findChild<QPushButton *>("pushNow");
        auto *schedule = dialog.findChild<QCheckBox *>("git/pushEnabled");
        auto *hours = dialog.findChild<QSpinBox *>("git/pushHours");
        auto *apply = dialog.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Apply);
        auto *pull = window.findChild<QToolButton *>("pullNow");
        auto *last = dialog.findChild<QLabel *>("lastPush");
        QVERIFY(origin && save && push && schedule && hours && apply && pull && last);
        QVERIFY(!pull->isHidden());
        auto *pushButton = window.findChild<QToolButton *>("pushNow");
        QVERIFY(pushButton && !pushButton->isHidden());
        QTRY_VERIFY_WITH_TIMEOUT(origin->isEnabled(), 20000);
        QVERIFY(pushButton->toolTip().contains("Set up a remote"));
        origin->setText(remote.path());
        QVERIFY(!push->isEnabled());
        save->click();
        QTRY_VERIFY_WITH_TIMEOUT(push->isEnabled(), 20000);
        QVERIFY(!schedule->isChecked());
        schedule->click();
        hours->setValue(4);
        {
            Confirmations confirm("Schedule Git pushes");
            apply->click();
            QCOMPARE(confirm.accepted.size(), 1);
        }
        const auto approved = [&] {
            WorkspaceConfig config;
            config.load(root.path());
            WorkspaceHistory history;
            history.configure(QFileInfo(root.path()).canonicalFilePath(), config.values());
            return history.pushApproved(remote.path()) &&
                   history.next(WorkspaceHistory::ScheduledPush) >
                       QDateTime::currentDateTimeUtc().addSecs(3 * 3600);
        };
        QVERIFY(approved());
        QVERIFY(!pull->isHidden());
        QVERIFY(last->text().startsWith("No successful pushes"));
        QVERIFY(!QFileInfo::exists(remote.filePath("refs/heads/main")));
        {
            Confirmations confirm("Push workspace");
            push->click();
            QCOMPARE(confirm.accepted.size(), 1);
        }
        QTRY_VERIFY_WITH_TIMEOUT(push->isEnabled(), 30000);
        QCOMPARE(dialog.findChild<QLabel *>("feedback")->text(), "Branch pushed to origin.");
        QCOMPARE(read(remote.filePath("refs/heads/main")).trimmed(),
                 read(root.filePath(".git/refs/heads/main")).trimmed());
        schedule->click();
        apply->click();
        QVERIFY(!approved());
        QVERIFY(!pull->isHidden());
        QVERIFY(last->text().startsWith("Last successful push"));
        dialog.reject();
    }
};
QTEST_MAIN(SettingsTest)
#include "settings_test.moc"
