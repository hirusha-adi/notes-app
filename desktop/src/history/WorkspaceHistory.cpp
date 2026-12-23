#include "WorkspaceHistory.h"
#include "app/Diagnostics.h"
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QtConcurrentRun>

namespace {
using History = WorkspaceHistory;
QString stamp(History::Action action) { return action == History::ScheduledBackup ? "backup" : "push"; }

QString commitMessage() {
    return "Workspace update " + QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss");
}

// All blocking operations for a window share one worker slot. No widgets or
// live configuration are accessed by the worker.
History::Outcome execute(History::Action action, const QString &root, const QString &argument,
                         int keepDays, const std::function<bool()> &cancelled) {
    History::Outcome out;
    Backups::Result copy;
    if (action == History::ListBackups) {
        out.copies = Backups::list(root, &out.error);
    } else if (action == History::Backup || action == History::ScheduledBackup) {
        copy = Backups::create(
            root, action == History::Backup ? Backups::Kind::Manual : Backups::Kind::Automatic, keepDays,
            cancelled);
        out.message = "Backup completed.";
    } else if (action == History::Verify) {
        copy = Backups::verify(root, argument);
        out.message = "Backup verified.";
    } else if (action == History::Delete) {
        copy = Backups::remove(root, argument);
        out.message = "Backup deleted.";
    } else if (action == History::RestoreBackup) {
        copy = Backups::restore(root, argument);
        out.message = "Workspace restored. Your previous files are in Backups.";
    } else if (action == History::Detect) {
        out.git = Git::detect(root);
    } else if (action == History::ListCommits) {
        out.git = Git::inspect(root, History::commitsPerPage + 1, argument.toInt());
        if (out.git.commits.size() > History::commitsPerPage) {
            out.git.commits.removeLast();
            out.moreCommits = true;
        }
    } else if (action == History::Initialize) {
        out.git = Git::initialize(root);
    } else if (action == History::AutoCommit) {
        out.git = Git::commitAutomatic(root, commitMessage());
    } else if (action == History::Commit) {
        out.git = Git::commit(root, argument.isEmpty() ? commitMessage() : argument);
    } else if (action == History::RestoreCommit) {
        copy = Backups::create(root, Backups::Kind::Safety, keepDays);
        if (copy.error.isEmpty())
            out.git = Git::restore(root, argument);
    } else if (action == History::SetOrigin) {
        out.git = Git::setOrigin(root, argument);
    } else if (action == History::Pull) {
        out.git = Git::pull(root, argument);
    } else if (action == History::Push || action == History::ScheduledPush) {
        const auto repo = Git::inspect(root, 1);
        if (!repo.error.isEmpty())
            out.error = repo.error;
        else if (argument.isEmpty() || repo.origin != argument)
            out.error = "The push destination changed. Review the remote in Git settings.";
        else {
            out.git = action == History::ScheduledPush ? Git::commitAutomatic(root, commitMessage())
                                                       : Git::commit(root, commitMessage());
            if (out.git.error.isEmpty())
                out.git = Git::push(root, argument);
        }
    }
    if (!copy.error.isEmpty())
        out.error = copy.error;
    if (!out.git.error.isEmpty())
        out.error = out.git.error;
    if (!out.git.message.isEmpty())
        out.message = out.git.message;
    if (!copy.warning.isEmpty())
        out.message += " " + copy.warning;
    out.reload = copy.workspaceChanged || out.git.workspaceChanged;
    return out;
}
} // namespace

WorkspaceHistory::WorkspaceHistory(QObject *parent) : QObject(parent) {
    connect(&watcher, &QFutureWatcherBase::finished, this, [this] {
        const auto action = current;
        current = Idle;
        if (watcher.isCanceled())
            return;
        const auto outcome = watcher.result();
        const auto now = QDateTime::currentDateTimeUtc();
        QSettings local;
        // Manual pulls target the origin discovered for this open checkout.
        // Revalidate that exact destination in the worker before connecting.
        if (action == Detect || action == ListCommits ||
            ((action == SetOrigin || action == Push || action == ScheduledPush) &&
             outcome.error.isEmpty()))
            pullOrigin = outcome.git.origin;
        if (action == Detect) {
            recognized = outcome.error.isEmpty() && outcome.git.initialized;
            reviewChanges = recognized && outcome.git.hasChanges;
            local.setValue(key + "commitError", outcome.error);
        }
        if ((action == Initialize || action == Commit || action == AutoCommit ||
             action == RestoreCommit || action == Push) &&
            outcome.error.isEmpty()) {
            // A successful workspace operation enables periodic checks. Merely
            // browsing a clone must never stage changes made by other tools.
            reviewChanges = false;
            local.setValue(key + "managed", true);
            local.remove(key + "commitError");
        }
        if (action == SetOrigin && outcome.error.isEmpty())
            approvePush({});
        if (action == ScheduledBackup || action == ScheduledPush || action == Push) {
            const auto prefix = key + stamp(action);
            auto &retry = action == ScheduledBackup ? retryBackup : retryPush;
            retry = now.addSecs(300);
            local.setValue(prefix + "Error", outcome.error);
            if (outcome.error.isEmpty()) {
                local.setValue(prefix + "At", now);
                // pushAt also anchors a newly enabled schedule. Report only
                // an actual successful transfer as the last push.
                if (action == Push || action == ScheduledPush)
                    local.setValue(key + "lastSuccessfulPush", now);
                retry = {};
            }
        }
        if (action == Commit || action == AutoCommit || action == Initialize) {
            nextCommit = now.addSecs(60);
            if (!outcome.error.isEmpty())
                local.setValue(key + "commitError", outcome.error);
        }
        Diagnostics::log("Workspace history finished", action,
                         outcome.error.isEmpty() ? "ok" : "failed");
        emit finished(action, outcome);
    });
}

WorkspaceHistory::~WorkspaceHistory() {
    watcher.cancel();
    watcher.waitForFinished();
}

void WorkspaceHistory::configure(const QString &root, const QVariantMap &options) {
    settings = options;
    const bool opening = root != directory;
    if (opening) {
        directory = root;
        pullOrigin.clear();
        key = "history/" + QString::fromLatin1(root.toUtf8().toBase64(QByteArray::Base64UrlEncoding)) +
              "/";
        recognized = reviewChanges = false;
        const auto now = QDateTime::currentDateTimeUtc();
        nextCommit = now.addSecs(60);
        retryBackup = retryPush = {};
        QSettings local;
        if (!local.contains(key + "backupAt"))
            local.setValue(key + "backupAt", now);
    }
    if (!busy() && !directory.isEmpty() && QFileInfo::exists(QDir(directory).filePath(".git")) &&
        (opening || !managed()))
        start(Detect);
}

bool WorkspaceHistory::managed() const {
    return (recognized || QSettings().value(key + "managed").toBool()) &&
           QFileInfo(QDir(directory).filePath(".git")).isDir();
}

bool WorkspaceHistory::automaticCommitsEnabled() const {
    return !reviewChanges && settings.value("git/autoCommit", true).toBool() && managed();
}

bool WorkspaceHistory::pushApproved(const QString &origin) const {
    return !origin.isEmpty() && origin == QSettings().value(key + "approvedOrigin").toString();
}

void WorkspaceHistory::approvePush(const QString &origin) {
    QSettings local;
    if (!pushApproved(origin))
        local.setValue(key + "pushAt", QDateTime::currentDateTimeUtc());
    local.setValue(key + "approvedOrigin", origin);
    retryPush = {};
}

QDateTime WorkspaceHistory::lastPush() const {
    return QSettings().value(key + "lastSuccessfulPush").toDateTime();
}

QDateTime WorkspaceHistory::next(Action action) const {
    const bool backup = action == ScheduledBackup;
    if (!settings.value(backup ? "backup/enabled" : "git/pushEnabled", backup).toBool())
        return {};
    QSettings local;
    if (!backup && (!managed() || local.value(key + "approvedOrigin").toString().isEmpty()))
        return {};
    const int hours =
        qBound(1, settings.value(backup ? "backup/hours" : "git/pushHours", 1).toInt(), 8760);
    const auto last = local.value(key + stamp(action) + "At").toDateTime();
    return last.addSecs(hours * 3600);
}

QString WorkspaceHistory::lastError(Action action) const {
    if (action == AutoCommit && reviewChanges && settings.value("git/autoCommit", true).toBool())
        return "Automatic commits paused. Review existing changes and choose Commit changes to resume.";
    const auto name = action == AutoCommit ? QString("commit") : stamp(action);
    return QSettings().value(key + name + "Error").toString();
}

WorkspaceHistory::Action WorkspaceHistory::due(QDateTime now) const {
    if (busy() || directory.isEmpty())
        return Idle;
    for (auto action : {ScheduledBackup, ScheduledPush}) {
        const auto time = next(action);
        const auto retry = action == ScheduledBackup ? retryBackup : retryPush;
        if (action == ScheduledPush && reviewChanges)
            continue;
        if (time.isValid() && time <= now && (!retry.isValid() || retry <= now))
            return action;
    }
    if (nextCommit <= now && automaticCommitsEnabled() && QSettings().value(key + "managed").toBool())
        return AutoCommit;
    return Idle;
}

void WorkspaceHistory::start(Action action, const QString &argument) {
    if (busy() || directory.isEmpty() || action == Idle ||
        (reviewChanges && (action == AutoCommit || action == ScheduledPush)))
        return;
    current = action;
    auto arg = argument;
    if (action == ScheduledPush)
        arg = QSettings().value(key + "approvedOrigin").toString();
    else if (action == Pull)
        arg = pullOrigin;
    const int keepDays = qBound(1, settings.value("backup/keepDays", 2).toInt(), 3650);
    emit started(action);
    watcher.setFuture(
        QtConcurrent::run([action, root = directory, arg, keepDays](QPromise<Outcome> &task) {
            task.addResult(execute(action, root, arg, keepDays, [&task] { return task.isCanceled(); }));
        }));
}
