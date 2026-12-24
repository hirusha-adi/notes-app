#pragma once

#include "Git.h"
#include "backups/Backups.h"
#include <QFutureWatcher>
#include <QVariantMap>

class WorkspaceHistory final : public QObject {
    Q_OBJECT
  public:
    enum Action {
        Idle,
        ListBackups,
        Backup,
        ScheduledBackup,
        Verify,
        Delete,
        RestoreBackup,
        ListCommits,
        Initialize,
        Commit,
        AutoCommit,
        RestoreCommit,
        SetOrigin,
        Push,
        ScheduledPush,
        Pull,
        Detect
    };
    Q_ENUM(Action)
    static constexpr int commitsPerPage = 200;
    struct Outcome {
        QString message, error;
        bool reload = false, moreCommits = false;
        QList<Backups::Snapshot> copies;
        Git::Result git;
    };

    explicit WorkspaceHistory(QObject *parent = nullptr);
    ~WorkspaceHistory() override;
    void configure(const QString &root, const QVariantMap &settings);
    bool managed() const;
    bool needsReview() const { return reviewChanges; }
    bool automaticCommitsEnabled() const;
    void approveCommits(bool enabled);
    bool pushApproved(const QString &origin) const;
    void approvePush(const QString &origin);
    QDateTime lastPush() const;
    bool canPull() const { return !pullOrigin.isEmpty(); }
    QString origin() const { return pullOrigin; }
    QDateTime next(Action action) const;
    Action due(QDateTime now) const;
    QString lastError(Action action) const;
    Action action() const { return current; }
    bool busy() const { return current != Idle; }
    bool recovering() const {
        return current == RestoreBackup || current == RestoreCommit || current == Pull;
    }
    void start(Action action, const QString &argument = {});

  signals:
    void started(WorkspaceHistory::Action action);
    void finished(WorkspaceHistory::Action action, WorkspaceHistory::Outcome result);

  private:
    QString directory, key, pullOrigin;
    bool recognized = false, reviewChanges = false;
    QVariantMap settings;
    Action current = Idle;
    QFutureWatcher<Outcome> watcher;
    QDateTime retryBackup, retryPush, retryCommit;
};
