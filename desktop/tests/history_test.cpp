#include "history/WorkspaceHistory.h"
#include <QFile>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

namespace {
using History = WorkspaceHistory;

void put(const QString &path, const QByteArray &bytes) {
    QFile file(path);
    QVERIFY2(file.open(QIODevice::WriteOnly), qPrintable(file.errorString()));
    QCOMPARE(file.write(bytes), bytes.size());
}

QByteArray read(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}
} // namespace

class HistoryTest : public QObject {
    Q_OBJECT

    QTemporaryDir sandbox;
    History::Outcome outcome;

    void run(History &worker, History::Action action, const QString &argument = {}, bool fail = false) {
        QSignalSpy started(&worker, &History::started);
        QSignalSpy finished(&worker, &History::finished);
        worker.start(action, argument);
        QCOMPARE(worker.action(), action);
        QVERIFY(worker.busy());
        QCOMPARE(worker.recovering(), action == History::RestoreBackup ||
                                          action == History::RestoreCommit || action == History::Pull);
        QCOMPARE(worker.due(QDateTime::currentDateTimeUtc().addDays(2)), History::Idle);
        worker.start(History::ListBackups);
        QCOMPARE(started.size(), 1);
        QCOMPARE(started.first().first().value<History::Action>(), action);
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 15000);
        QCOMPARE(worker.action(), History::Idle);
        QVERIFY(!worker.recovering());
        QCOMPARE(finished.first().first().value<History::Action>(), action);
        outcome = finished.first().last().value<History::Outcome>();
        QVERIFY2(outcome.error.isEmpty() != fail, qPrintable(outcome.error));
    }

  private slots:
    void initTestCase() {
        QVERIFY(sandbox.isValid());
        QCoreApplication::setOrganizationName("VesperTests");
        QCoreApplication::setApplicationName("HistoryTests");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        for (auto scope : {QSettings::UserScope, QSettings::SystemScope})
            QSettings::setPath(QSettings::IniFormat, scope, sandbox.path());
        for (const auto &name : QProcessEnvironment::systemEnvironment().keys())
            if (name.startsWith("GIT_", Qt::CaseInsensitive))
                qunsetenv(name.toUtf8().constData());
        for (const auto *key : {"HOME", "USERPROFILE", "XDG_CONFIG_HOME"})
            qputenv(key, sandbox.path().toUtf8());
        qRegisterMetaType<History::Outcome>();
    }

    void minimumIntervalAndOverdueAfterReopen() {
        QTemporaryDir root;
        QDateTime scheduled;
        {
            History worker;
            worker.start(History::Backup);
            QVERIFY(!worker.busy());
            const auto before = QDateTime::currentDateTimeUtc();
            worker.configure(root.path(), {{"backup/hours", 0}});
            scheduled = worker.next(History::ScheduledBackup);
            QVERIFY(scheduled >= before.addSecs(3600));
            QVERIFY(scheduled <= QDateTime::currentDateTimeUtc().addSecs(3600));
            QCOMPARE(worker.due(scheduled.addMSecs(-1)), History::Idle);
            QCOMPARE(worker.due(scheduled), History::ScheduledBackup);
            worker.configure(root.path(), {{"backup/hours", 4}});
            QCOMPARE(worker.next(History::ScheduledBackup), scheduled.addSecs(3 * 3600));
            worker.configure(root.path(), {{"backup/enabled", false}});
            QVERIFY(!worker.next(History::ScheduledBackup).isValid());
            QCOMPARE(worker.due(scheduled.addDays(2)), History::Idle);
        }
        History reopened;
        reopened.configure(root.path(), {});
        QCOMPARE(reopened.next(History::ScheduledBackup), scheduled);
        QCOMPARE(reopened.due(scheduled.addSecs(7200)), History::ScheduledBackup);
    }

    void manualAndScheduledBackups() {
        QTemporaryDir root;
        const auto note = root.filePath("note.md");
        put(note, "original");
        History worker;
        worker.configure(root.path(), {{"backup/keepDays", 1}});
        const auto scheduled = worker.next(History::ScheduledBackup);
        run(worker, History::Backup);
        QCOMPARE(worker.next(History::ScheduledBackup), scheduled);
        run(worker, History::ListBackups);
        QCOMPARE(outcome.copies.size(), 1);
        const auto manual = outcome.copies.first();
        QCOMPARE(manual.kind, Backups::Kind::Manual);
        put(note, "edited");
        run(worker, History::ScheduledBackup);
        run(worker, History::ScheduledBackup);
        run(worker, History::ListBackups);
        QCOMPARE(outcome.copies.size(), 3);
        QCOMPARE(outcome.copies.first().kind, Backups::Kind::Automatic);
        QCOMPARE(outcome.copies.last().id, manual.id);
        run(worker, History::Verify, manual.id);
        QVERIFY(!outcome.reload);
        run(worker, History::RestoreBackup, manual.id);
        QVERIFY(outcome.reload);
        QCOMPARE(read(note), "original");
        run(worker, History::ListBackups);
        QCOMPARE(outcome.copies.size(), 4);
        QCOMPARE(outcome.copies.first().kind, Backups::Kind::Safety);
        run(worker, History::Delete, manual.id);
        run(worker, History::ListBackups);
        QCOMPARE(outcome.copies.size(), 3);
    }

    void failedBackupRetriesAndClearsOnlyItsOwnError() {
        QTemporaryDir root, other;
        const auto path = root.filePath("_backups");
        put(path, "user file");
        // Seed a persisted time well before startup, without sleeping or changing the clock.
        const auto key = "history/" + QString::fromLatin1(
                                          root.path().toUtf8().toBase64(QByteArray::Base64UrlEncoding));
        QSettings().setValue(key + "/backupAt", QDateTime::currentDateTimeUtc().addDays(-1));
        History worker;
        worker.configure(root.path(), {});
        const auto due = worker.next(History::ScheduledBackup);
        QCOMPARE(worker.due(QDateTime::currentDateTimeUtc()), History::ScheduledBackup);
        run(worker, History::ScheduledBackup, {}, true);
        QCOMPARE(read(path), "user file");
        QCOMPARE(worker.lastError(History::ScheduledBackup), outcome.error);
        QCOMPARE(worker.next(History::ScheduledBackup), due);
        const auto now = QDateTime::currentDateTimeUtc();
        QCOMPARE(worker.due(now.addSecs(30)), History::Idle);
        QCOMPARE(worker.due(now.addSecs(301)), History::ScheduledBackup);
        worker.configure(other.path(), {});
        QVERIFY(worker.lastError(History::ScheduledBackup).isEmpty());
        QCOMPARE(worker.due(now), History::Idle);
        worker.configure(root.path(), {});
        QCOMPARE(worker.lastError(History::ScheduledBackup), outcome.error);
        QVERIFY(QFile::remove(path));
        run(worker, History::ScheduledBackup);
        QVERIFY(worker.lastError(History::ScheduledBackup).isEmpty());
        QVERIFY(worker.next(History::ScheduledBackup) >= now.addSecs(3600));
    }

    void gitRecoveryRequiresVerifiedSafetyBackup() {
        if (QStandardPaths::findExecutable("git").isEmpty())
            QSKIP("Git is unavailable");
        QTemporaryDir root;
        const auto note = root.filePath("note.md");
        put(note, "original");
        History worker;
        worker.configure(root.path(), {});
        run(worker, History::Initialize);
        run(worker, History::Commit, "Original");
        run(worker, History::ListCommits);
        QVERIFY(!outcome.git.commits.isEmpty());
        const auto id = outcome.git.commits.first().id;
        put(note, "edited");
        run(worker, History::Commit, "Edited");
        const auto blocked = root.filePath("_backups");
        put(blocked, "preserve");
        run(worker, History::RestoreCommit, id, true);
        QVERIFY(!outcome.reload);
        QCOMPARE(read(note), "edited");
        QCOMPARE(read(blocked), "preserve");
        QVERIFY(QFile::remove(blocked));

        run(worker, History::RestoreCommit, id);
        QVERIFY(outcome.reload);
        QCOMPARE(read(note), "original");
        run(worker, History::ListBackups);
        QCOMPARE(outcome.copies.size(), 1);
        QCOMPARE(outcome.copies.first().kind, Backups::Kind::Safety);
        QCOMPARE(read(root.filePath("_backups/" + outcome.copies.first().id + "/files/note.md")),
                 "edited");
    }

    void commitScheduleRequiresExplicitIntervalAndLocalApproval() {
        if (QStandardPaths::findExecutable("git").isEmpty())
            QSKIP("Git is unavailable");
        QTemporaryDir root;
        put(root.filePath("note.md"), "original");
        const QVariantMap options{
            {"backup/enabled", false}, {"git/autoCommit", true}, {"git/commitHours", 2}};
        History worker;
        worker.configure(root.path(), {{"backup/enabled", false}});
        run(worker, History::Initialize);
        QVERIFY(!worker.automaticCommitsEnabled());
        QCOMPARE(worker.due(QDateTime::currentDateTimeUtc().addDays(2)), History::Idle);
        worker.configure(root.path(), {{"backup/enabled", false}, {"git/autoCommit", true}});
        QVERIFY(!worker.next(History::AutoCommit).isValid());
        worker.configure(root.path(), options);
        QVERIFY(!worker.automaticCommitsEnabled());
        worker.start(History::AutoCommit);
        QVERIFY(!worker.busy());
        QVERIFY(Git::inspect(root.path()).commits.isEmpty());

        const auto before = QDateTime::currentDateTimeUtc();
        worker.approveCommits(true);
        const auto next = worker.next(History::AutoCommit);
        QVERIFY(next >= before.addSecs(7200));
        QVERIFY(next <= QDateTime::currentDateTimeUtc().addSecs(7200));
        QCOMPARE(worker.due(next.addMSecs(-1)), History::Idle);
        QCOMPARE(worker.due(next), History::AutoCommit);
        const auto key = "history/" + QString::fromLatin1(
                                          root.path().toUtf8().toBase64(QByteArray::Base64UrlEncoding));
        QSettings().setValue(key + "/commitApprovedAt", before.addSecs(-7200));
        QCOMPARE(worker.due(before), History::AutoCommit);
        run(worker, History::AutoCommit);
        QCOMPARE(Git::inspect(root.path()).commits.size(), 1);
        QVERIFY(worker.next(History::AutoCommit) >= next);
        QCOMPARE(worker.due(before.addSecs(3600)), History::Idle);
        History reopened;
        reopened.configure(root.path(), options);
        QTRY_VERIFY_WITH_TIMEOUT(!reopened.busy(), 15000);
        QCOMPARE(reopened.next(History::AutoCommit), worker.next(History::AutoCommit));
        QVERIFY(reopened.automaticCommitsEnabled());
        reopened.approveCommits(false);
        QVERIFY(!reopened.next(History::AutoCommit).isValid());
        QCOMPARE(reopened.due(next.addDays(1)), History::Idle);
    }

    void existingChangesPauseAllBackgroundGitWrites() {
        if (QStandardPaths::findExecutable("git").isEmpty())
            QSKIP("Git is unavailable");
        QTemporaryDir root;
        QVERIFY(root.isValid());
        put(root.filePath("note.md"), "Original");
        QVERIFY(Git::initialize(root.path()).error.isEmpty());
        QVERIFY(Git::commit(root.path(), "Original").error.isEmpty());
        put(root.filePath("note.md"), "Edited outside the app");
        const auto destination = sandbox.filePath("uncontacted.git");
        History worker;
        QSignalSpy detected(&worker, &History::finished);
        worker.configure(root.path(), {{"backup/enabled", false},
                                       {"git/pushEnabled", true},
                                       {"git/autoCommit", true},
                                       {"git/commitHours", 1}});
        worker.approveCommits(true);
        QTRY_COMPARE_WITH_TIMEOUT(detected.size(), 1, 15000);
        QCOMPARE(detected.first().first().value<History::Action>(), History::Detect);
        QVERIFY(worker.managed());
        QVERIFY(worker.needsReview());
        QVERIFY(!worker.automaticCommitsEnabled());
        worker.approvePush(destination);
        const auto next = worker.next(History::ScheduledPush);
        QVERIFY(next.isValid());
        QCOMPARE(worker.due(next), History::Idle);
        worker.start(History::AutoCommit);
        worker.start(History::ScheduledPush);
        QVERIFY(!worker.busy());
        QCOMPARE(Git::inspect(root.path()).commits.size(), 1);

        run(worker, History::Commit, "Include existing changes");
        QVERIFY(!worker.needsReview());
        QVERIFY(worker.automaticCommitsEnabled());
        QCOMPARE(worker.due(next), History::ScheduledPush);
        QCOMPARE(Git::inspect(root.path()).commits.size(), 2);
    }

    void lastPushOnlyAfterSuccess() {
        if (QStandardPaths::findExecutable("git").isEmpty())
            QSKIP("Git is unavailable");
        QTemporaryDir root, remote;
        QVERIFY(root.isValid() && remote.isValid());
        put(root.filePath("note.md"), "original");
        const QVariantMap options{{"backup/enabled", false}, {"git/pushEnabled", true}};
        History worker;
        worker.configure(root.path(), options);
        run(worker, History::Initialize);
        QVERIFY(!worker.canPull());
        run(worker, History::SetOrigin, remote.path());
        QVERIFY(worker.canPull());
        QVERIFY(!worker.pushApproved(remote.path()));
        worker.approvePush(remote.path());
        QVERIFY(worker.canPull());
        QVERIFY(!worker.lastPush().isValid());
        run(worker, History::ScheduledPush, {}, true);
        QVERIFY(!worker.lastPush().isValid());
        QCOMPARE(QProcess::execute("git", {"init", "--quiet", "--bare", "--template=", remote.path()}),
                 0);
        const auto before = QDateTime::currentDateTimeUtc();
        run(worker, History::ScheduledPush);
        const auto pushed = worker.lastPush();
        QVERIFY(pushed.isValid() && pushed >= before);
        worker.approvePush({});
        QVERIFY(worker.canPull());
        QVERIFY(!worker.next(History::ScheduledPush).isValid());
        run(worker, History::Pull);
        QVERIFY(!outcome.reload);
        QCOMPARE(worker.lastPush(), pushed);
        run(worker, History::Push, remote.path() + "-wrong", true);
        QCOMPARE(worker.lastPush(), pushed);
        QVERIFY(Git::setOrigin(root.path(), remote.path() + "-other").error.isEmpty());
        run(worker, History::Pull, {}, true);
        QVERIFY(outcome.error.contains("Review the remote"));
        History reopened;
        reopened.configure(root.path(), {});
        QTRY_VERIFY_WITH_TIMEOUT(reopened.canPull(), 15000);
        QCOMPARE(reopened.origin(), remote.path() + "-other");
        QCOMPARE(reopened.lastPush(), pushed);
        run(reopened, History::SetOrigin);
        QVERIFY(!reopened.canPull());
        QCOMPARE(reopened.lastPush(), pushed);
    }

    void managedGitAndPushScheduleRequireLocalApproval() {
        if (QStandardPaths::findExecutable("git").isEmpty())
            QSKIP("Git is unavailable");
        QTemporaryDir root, other;
        const auto destination = sandbox.filePath("uncontacted.git");
        put(root.filePath("config.json"), "{}");
        const QVariantMap options{
            {"backup/enabled", false}, {"git/pushEnabled", true}, {"git/pushHours", -1}};
        History worker;
        worker.configure(root.path(), options);
        QVERIFY(!worker.managed());
        QVERIFY(!worker.next(History::ScheduledPush).isValid());
        run(worker, History::Initialize);
        QVERIFY(worker.managed());
        QVERIFY(!worker.next(History::ScheduledPush).isValid());
        QCOMPARE(worker.due(QDateTime::currentDateTimeUtc().addDays(5)), History::Idle);
        const auto before = QDateTime::currentDateTimeUtc();
        worker.approvePush(destination);
        const auto next = worker.next(History::ScheduledPush);
        QVERIFY(next >= before.addSecs(3600));
        QVERIFY(next <= QDateTime::currentDateTimeUtc().addSecs(3600));
        QCOMPARE(worker.due(next), History::ScheduledPush);
        QVERIFY(worker.pushApproved(destination));
        QVERIFY(!worker.pushApproved(destination + "-other"));
        worker.configure(other.path(), options);
        QVERIFY(!worker.pushApproved(destination));
        QVERIFY(!worker.managed());
        worker.configure(root.path(), options);
        QVERIFY(worker.pushApproved(destination));
        worker.approvePush({});
        QVERIFY(!worker.next(History::ScheduledPush).isValid());
    }
};

QTEST_GUILESS_MAIN(HistoryTest)
#include "history_test.moc"
