#include "editor/Editor.h"
#include "ui/SettingsDialog.h"
#include "ui/Theme.h"
#include "ui/Window.h"

#include <QCheckBox>
#include <QLabel>
#include <QLineEdit>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QToolButton>
#include <QTreeWidget>
#include <QtTest>

namespace {
void write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    QVERIFY2(file.open(QIODevice::WriteOnly), qPrintable(file.errorString()));
    QCOMPARE(file.write(contents), contents.size());
}

QByteArray read(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        QTest::qFail(qPrintable(file.errorString()), __FILE__, __LINE__);
    return file.readAll();
}

QByteArray git(const QString &directory, const QStringList &arguments) {
    QProcess process;
    process.setWorkingDirectory(directory);
    process.setStandardInputFile(QProcess::nullDevice());
    process.start("git", arguments);
    if (!process.waitForFinished(20000) || process.exitStatus() != QProcess::NormalExit ||
        process.exitCode() != 0)
        QTest::qFail(process.readAllStandardError().constData(), __FILE__, __LINE__);
    return process.readAllStandardOutput().trimmed();
}

void editAndClose(Window &window) {
    auto *editor = window.active()->editor();
    editor->moveCursor(QTextCursor::End);
    editor->insertPlainText(" edited");
    window.close();
    QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), 20000);
}
} // namespace

class CloneTest : public QObject {
    Q_OBJECT

    QTemporaryDir sandbox;
    QString directory, remote, work;
    const QString branch = "notes/weekly";
    int number = 0;

    void populate(bool disableAutomatic = false) {
        const auto seed = directory + "/source";
        git(directory, {"init", "--quiet", "--initial-branch=" + branch, "--template=", seed});
        if (disableAutomatic)
            write(seed + "/config.json", R"({"vesper":{"git/autoCommit":false}})");
        const auto revision = [&](const QByteArray &text, const QString &subject) {
            write(seed + "/Journal.md", text);
            git(seed, {"add", "--all"});
            git(seed, {"-c", "user.name=Writer", "-c", "user.email=writer@localhost", "commit",
                       "--quiet", "-m", subject});
        };
        revision("First", "Start journal");
        revision("Second", "Update journal");
        git(directory, {"clone", "--quiet", "--bare", "--template=", seed, remote});
        git(directory, {"clone", "--quiet", "--template=", remote, work});
        QCOMPARE(git(work, {"branch", "--show-current"}), branch.toUtf8());
        QCOMPARE(git(work, {"rev-list", "--count", "HEAD"}), "2");
    }

    void checkGitPage(Window &window, bool empty = false) {
        const auto inherited = QString::fromUtf8(git(work, {"config", "--get", "remote.origin.url"}));
        QVERIFY(!inherited.isEmpty());
        const auto current = QString::fromUtf8(git(work, {"branch", "--show-current"}));
        SettingsDialog dialog(&window, 3);
        dialog.show();
        auto *summary = dialog.findChild<QLabel *>("gitSummary");
        auto *origin = dialog.findChild<QLineEdit *>("origin");
        auto *setup = dialog.findChild<QPushButton *>("gitInit");
        auto *commit = dialog.findChild<QPushButton *>("commit");
        auto *push = dialog.findChild<QPushButton *>("pushNow");
        auto *schedule = dialog.findChild<QCheckBox *>("git/pushEnabled");
        auto *automatic = dialog.findChild<QCheckBox *>("git/autoCommit");
        auto *commits = dialog.findChild<QTreeWidget *>("commits");
        QVERIFY(summary && origin && setup && commit && push && schedule && automatic && commits);
        QTRY_COMPARE_WITH_TIMEOUT(origin->text(), inherited, 20000);
        QVERIFY(!setup->isVisible());
        QVERIFY(commit->isEnabled());
        QVERIFY(origin->isEnabled());
        QVERIFY(push->isEnabled());
        QVERIFY(schedule->isEnabled());
        QVERIFY(!schedule->isChecked());
        QVERIFY(automatic->isEnabled() && !automatic->isChecked());
        QVERIFY(summary->text().contains(current));
        if (empty) {
            QVERIFY(!commits->currentItem());
        } else {
            QCOMPARE(commits->topLevelItemCount(), 2);
            QCOMPARE(commits->topLevelItem(0)->text(1), "Update journal");
            QCOMPARE(commits->topLevelItem(1)->text(1), "Start journal");
        }
        dialog.accept();
    }

  private slots:
    void initTestCase() {
        if (QStandardPaths::findExecutable("git").isEmpty())
            QSKIP("Git is unavailable");
        QVERIFY(sandbox.isValid());
        QCoreApplication::setOrganizationName("VesperTests");
        QCoreApplication::setApplicationName("CloneTests");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        for (auto scope : {QSettings::UserScope, QSettings::SystemScope})
            QSettings::setPath(QSettings::IniFormat, scope, sandbox.path());
        for (const auto &name : QProcessEnvironment::systemEnvironment().keys())
            if (name.startsWith("GIT_", Qt::CaseInsensitive))
                qunsetenv(name.toUtf8().constData());
        for (const auto *name : {"HOME", "USERPROFILE", "XDG_CONFIG_HOME"})
            qputenv(name, sandbox.path().toUtf8());
        qputenv("GIT_CONFIG_NOSYSTEM", "1");
        qputenv("GIT_ALLOW_PROTOCOL", "file");
        qputenv("GIT_TERMINAL_PROMPT", "0");
        Ui::applyTheme();
    }

    void init() {
        directory = sandbox.filePath(QString::number(++number));
        QVERIFY(QDir().mkdir(directory));
        remote = directory + "/Local origin.git";
        work = directory + "/Cloned notes";
    }

    void existingCloneSavesWithoutStagingOnExit() {
        populate();
        const auto previous = git(work, {"rev-parse", "HEAD"});
        Window window(work);
        window.show();
        QTRY_VERIFY(window.active());
        QCOMPARE(window.active()->editor()->toPlainText(), "Second");
        checkGitPage(window);
        QCOMPARE(git(work, {"rev-parse", "HEAD"}), previous);
        QVERIFY(!QFileInfo::exists(work + "/config.json"));
        QVERIFY(git(work, {"status", "--porcelain"}).isEmpty());

        QVERIFY(QDir(work).mkpath("_backups"));
        write(work + "/_backups/older.md", "private");
        editAndClose(window);
        QCOMPARE(git(work, {"branch", "--show-current"}), branch.toUtf8());
        QCOMPARE(git(work, {"rev-parse", "HEAD"}), previous);
        QCOMPARE(git(work, {"rev-list", "--count", "HEAD"}), "2");
        QCOMPARE(read(work + "/Journal.md"), "Second edited");
        QCOMPARE(git(work, {"show", ":Journal.md"}), "Second");
        QVERIFY(git(work, {"diff", "--cached", "--name-only"}).isEmpty());
        QVERIFY(git(work, {"ls-files", "--", "_backups"}).isEmpty());
        QVERIFY(!QFileInfo::exists(work + "/.gitignore"));
        QCOMPARE(read(work + "/_backups/older.md"), "private");
        QCOMPARE(git(remote, {"rev-parse", "refs/heads/" + branch}), previous);
    }

    void pullBeforeFirstPush() {
        populate();
        const auto source = directory + "/source";
        write(source + "/Journal.md", "Working away");
        QVERIFY(Git::commit(source, "Away edit").error.isEmpty());
        git(source, {"push", remote, "HEAD:refs/heads/" + branch});

        Window window(work);
        window.show();
        auto *pull = window.findChild<QToolButton *>("pullNow");
        QVERIFY(pull);
        QTRY_VERIFY_WITH_TIMEOUT(pull->isVisible() && pull->isEnabled(), 15000);
        QVERIFY(pull->toolTip().contains(remote));
        QTRY_VERIFY(window.active());
        QCOMPARE(window.active()->editor()->toPlainText(), "Second");
        pull->click();
        QTRY_VERIFY_WITH_TIMEOUT(window.isEnabled(), 15000);
        QTRY_VERIFY(window.active());
        QCOMPARE(window.active()->editor()->toPlainText(), "Working away");
        QCOMPARE(git(work, {"rev-parse", "HEAD"}), git(source, {"rev-parse", "HEAD"}));
        QVERIFY(git(work, {"status", "--porcelain"}).isEmpty());

        editAndClose(window);
        QVERIFY(Git::commit(work, "Manual commit").error.isEmpty());
        QVERIFY(Git::push(work, remote).error.isEmpty());
        QCOMPARE(git(remote, {"show", "HEAD:Journal.md"}), "Working away edited");
        QCOMPARE(git(work, {"rev-parse", "origin/" + branch}), git(remote, {"rev-parse", "HEAD"}));
        QCOMPARE(git(work, {"branch", "--show-current"}), branch.toUtf8());
    }

    void githubRemoteFormats() {
        populate();
        const auto tip = git(work, {"rev-parse", "HEAD"});
        // Change only the local clone's metadata. Do not contact a server.
        for (const auto *url :
             {"https://github.com/example/notes.git", "git@github.com:example/notes.git"}) {
            git(work, {"remote", "set-url", "origin", url});
            Window window(work);
            window.show();
            checkGitPage(window);
            window.close();
            QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), 20000);
            QCOMPARE(git(work, {"config", "--get", "remote.origin.url"}), QByteArray(url));
            QCOMPARE(git(work, {"rev-parse", "HEAD"}), tip);
            QVERIFY(git(work, {"status", "--porcelain"}).isEmpty());
        }
    }

    void editBeforeDetectionFinishes() {
        populate();
        Window window(work + "/Journal.md");
        window.show();
        QVERIFY(window.active());
        // Do not spin the event loop between opening the file, typing and closing.
        editAndClose(window);
        QCOMPARE(read(work + "/Journal.md"), "Second edited");
        QCOMPARE(git(work, {"show", "HEAD:Journal.md"}), "Second");
        QCOMPARE(git(work, {"rev-list", "--count", "HEAD"}), "2");
        QCOMPARE(git(remote, {"rev-list", "--count", "HEAD"}), "2");
    }

    void respectExistingWork_data() {
        QTest::addColumn<QString>("state");
        for (const auto *state : {"disabled", "modified", "staged", "untracked"})
            QTest::newRow(state) << QString::fromLatin1(state);
    }

    void respectExistingWork() {
        QFETCH(QString, state);
        populate(state == "disabled");
        if (state == "modified" || state == "staged")
            write(work + "/Journal.md", "External edit");
        if (state == "staged")
            git(work, {"add", "Journal.md"});
        if (state == "untracked")
            write(work + "/private.txt", "uncommitted");
        const auto previous = git(work, {"rev-parse", "HEAD"});
        const auto working = read(work + "/Journal.md");
        const auto index = git(work, {"show", ":Journal.md"});
        Window window(work);
        window.show();
        QTRY_VERIFY(window.active());
        editAndClose(window);
        QCOMPARE(read(work + "/Journal.md"), working + " edited");
        QCOMPARE(git(work, {"rev-parse", "HEAD"}), previous);
        QCOMPARE(git(work, {"show", ":Journal.md"}), index);
        QVERIFY(!QFileInfo::exists(work + "/.gitignore"));
        if (state == "untracked")
            QCOMPARE(read(work + "/private.txt"), "uncommitted");
    }

    void emptyCloneOpensWithoutInitializing() {
        git(directory, {"init", "--bare", "--quiet", "--initial-branch=main", "--template=", remote});
        git(directory, {"clone", "--quiet", "--template=", remote, work});
        Window window(work);
        window.show();
        checkGitPage(window, true);
        window.close();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), 20000);
        QVERIFY(git(work, {"rev-list", "--all"}).isEmpty());
        QVERIFY(git(work, {"status", "--porcelain"}).isEmpty());
        QVERIFY(!QFileInfo::exists(work + "/config.json"));
    }
};

QTEST_MAIN(CloneTest)
#include "clone_test.moc"
