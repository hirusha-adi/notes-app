#include "WorkspaceHistory.h"
#include "app/Diagnostics.h"
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QtConcurrentRun>

namespace {
using History = WorkspaceHistory;
QString stamp(History::Action action) {
    if (action == History::ScheduledBackup)
        return "backup";
    return action == History::AutoCommit ? "commit" : "push";
}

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
             action == RestoreCommit || action == Push || action == ScheduledPush) &&
            outcome.error.isEmpty()) {
            reviewChanges = false;
            // A push includes the commit step. Don't rescan this workspace
            // immediately when both schedules are due together.
            if (action != Initialize) {
                local.setValue(key + "commitAt", now);
                retryCommit = {};
            }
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
        if ((action == Commit || action == AutoCommit || action == Initialize) &&
            !outcome.error.isEmpty()) {
            local.setValue(key + "commitError", outcome.error);
            retryCommit = now.addSecs(300);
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
        retryBackup = retryPush = retryCommit = {};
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
    return !reviewChanges && next(AutoCommit).isValid();
}

void WorkspaceHistory::approveCommits(bool enabled) {
    QSettings local;
    if (enabled)
        local.setValue(key + "commitApprovedAt", QDateTime::currentDateTimeUtc());
    else
        local.remove(key + "commitApprovedAt");
    retryCommit = {};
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
    QSettings local;
    auto last = local.value(key + stamp(action) + "At").toDateTime();
    int hours;
    if (action == ScheduledBackup) {
        if (!settings.value("backup/enabled", true).toBool())
            return {};
        hours = settings.value("backup/hours", 1).toInt();
    } else if (action == ScheduledPush) {
        if (!settings.value("git/pushEnabled").toBool() || !managed() ||
            local.value(key + "approvedOrigin").toString().isEmpty())
            return {};
        hours = settings.value("git/pushHours", 1).toInt();
    } else if (action == AutoCommit) {
        // Older versions wrote autoCommit=true by default. Even a complete
        // schedule pulled from another device needs explicit local approval.
        const auto enabled = local.value(key + "commitApprovedAt").toDateTime();
        hours = settings.value("git/commitHours").toInt();
        if (!settings.value("git/autoCommit").toBool() || !enabled.isValid() || hours < 1 ||
            !managed())
            return {};
        if (!last.isValid() || last < enabled)
            last = enabled;
    } else {
        return {};
    }
    return last.addSecs(qBound(1, hours, 8760) * 3600);
}

QString WorkspaceHistory::lastError(Action action) const {
    if (action == AutoCommit && reviewChanges && next(action).isValid())
        return "Scheduled commits paused. Review existing changes and choose Commit changes or Push.";
    return QSettings().value(key + stamp(action) + "Error").toString();
}

WorkspaceHistory::Action WorkspaceHistory::due(QDateTime now) const {
    if (busy() || directory.isEmpty())
        return Idle;
    for (auto action : {ScheduledBackup, ScheduledPush, AutoCommit}) {
        if (action != ScheduledBackup && reviewChanges)
            continue;
        const auto time = next(action);
        const auto retry = action == ScheduledBackup ? retryBackup
                           : action == ScheduledPush ? retryPush
                                                     : retryCommit;
        if (time.isValid() && time <= now && (!retry.isValid() || retry <= now))
            return action;
    }
    return Idle;
}

void WorkspaceHistory::start(Action action, const QString &argument) {
    if (busy() || directory.isEmpty() || action == Idle ||
        (action == AutoCommit && !automaticCommitsEnabled()) ||
        (action == ScheduledPush && (reviewChanges || !next(action).isValid())))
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
