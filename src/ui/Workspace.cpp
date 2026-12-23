#include "Explorer.h"
#include "Theme.h"
#include "Window.h"
#include "workspace/Vault.h"

#include <QApplication>
#include <QDir>
#include <QFileDialog>
#include <QInputDialog>
#include <QSettings>

namespace {
using History = WorkspaceHistory;
}

int Window::defaultMode() const {
    // Honor the previous global preference until this workspace has its own.
    return config.value("mode", QSettings().value("mode", 0)).toInt();
}

void Window::applyPreferences() {
    timeline.configure(root, config.values());
    files->setShowExtensions(config.value("showExtensions", true).toBool());
    for (auto *pane : std::as_const(opened))
        pane->applyPreferences(config.values());
    updateHistoryButton();
}

bool Window::autoCommitEnabled() const {
    return config.error().isEmpty() && config.value("git/autoCommit", true).toBool() &&
           timeline.managed();
}

bool Window::readyToSwitch() {
    if (!timeline.busy())
        return true;
    notify("Wait for the workspace operation to finish before switching folders.");
    return false;
}

void Window::newWorkspace() {
    if (!readyToSwitch())
        return;
    bool accepted;
    const auto name =
        QInputDialog::getText(this, "New workspace", "Workspace name", QLineEdit::Normal, {}, &accepted)
            .trimmed();
    if (!accepted)
        return;
    if (!Vault::validName(name)) {
        notify("Choose a valid folder name.");
        return;
    }
    const auto base = QFileDialog::getExistingDirectory(this, "Create " + name + " inside…",
                                                        QFileInfo(root).absolutePath());
    if (base.isEmpty() || !flushAll())
        return;
    const auto path = QDir(base).filePath(name);
    if (Vault::isBackupPath({}, path) || !QDir(base).mkdir(name)) {
        notify("Could not create that workspace. Choose a new folder outside _backups.");
        return;
    }
    setWorkspace(QFileInfo(path).canonicalFilePath());
    if (root == QFileInfo(path).canonicalFilePath())
        initializeWorkspace();
}

void Window::initializeWorkspace() {
    if (!config.save({{"git/autoCommit", true},
                      {"backup/enabled", true},
                      {"backup/hours", 1},
                      {"backup/keep", 24}})) {
        notify(config.error());
        return;
    }
    applyPreferences();
    startHistory(History::Initialize);
}

void Window::updateHistoryButton() {
    QString error;
    for (const auto action : {History::ScheduledBackup, History::ScheduledPush, History::AutoCommit}) {
        error = timeline.lastError(action);
        if (!error.isEmpty())
            break;
    }
    historyButton->setIcon(Ui::icon("history", error.isEmpty() ? "#bcbcbc" : "#ffaf7d"));
    historyButton->setToolTip(error.isEmpty() ? "Backups and Git history"
                                              : "History needs attention\n" + error);
}

void Window::configureHistory() {
    scheduleTimer.setInterval(30000);
    connect(&scheduleTimer, &QTimer::timeout, this, &Window::runScheduled);
    scheduleTimer.start();
    QTimer::singleShot(1500, this, &Window::runScheduled);
    commitTimer.setSingleShot(true);
    commitTimer.setInterval(5000);
    connect(&commitTimer, &QTimer::timeout, this, [this] {
        if (autoCommitEnabled() && !timeline.busy() && !QApplication::activeModalWidget())
            startHistory(History::AutoCommit);
    });
    connect(&timeline, &History::finished, this,
            [this](History::Action action, const History::Outcome &out) {
                if (out.reload) {
                    // Discard clean, stale editors and their undo stacks. Reopen only
                    // tabs whose files still exist in the restored tree.
                    setWorkspace(root);
                    openFirst = !active();
                    commitTimer.start();
                }
                if (action == History::Initialize && !out.error.isEmpty() &&
                    !QApplication::activeModalWidget())
                    notify("The workspace is open, but Git setup failed. " + out.error);
                updateHistoryButton();
            });
}

void Window::runScheduled() {
    if (!isVisible() || !config.error().isEmpty() || QApplication::activeModalWidget())
        return;
    const auto action = timeline.due(QDateTime::currentDateTimeUtc());
    if (action != History::Idle)
        startHistory(action);
}

bool Window::startHistory(History::Action action, const QString &argument) {
    if (timeline.busy() || root.isEmpty())
        return false;
    const bool scheduled = action == History::ScheduledBackup || action == History::ScheduledPush ||
                           action == History::AutoCommit;
    const bool readOnly = action == History::ListBackups || action == History::ListCommits ||
                          action == History::Delete || action == History::Verify ||
                          action == History::SetOrigin;
    if (scheduled) {
        // Never put up a save dialog or capture an in-flight image import in
        // the background. A busy workspace is retried by the next tick.
        for (const auto *pane : std::as_const(opened))
            if (pane->dirty())
                return false;
    } else if (!readOnly && !flushAll()) {
        return false;
    }
    if (action == History::RestoreBackup || action == History::RestoreCommit) {
        for (auto *pane : std::as_const(opened))
            pane->cancelSearch();
        saveSession();
    }
    timeline.start(action, argument);
    return true;
}
