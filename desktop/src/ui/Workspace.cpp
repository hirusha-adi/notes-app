#include "Colors.h"
#include "Explorer.h"
#include "SearchPanel.h"
#include "Theme.h"
#include "Window.h"
#include "workspace/Vault.h"

#include <QApplication>
#include <QDir>
#include <QFileDialog>
#include <QInputDialog>
#include <QMessageBox>
#include <QSettings>
#include <QToolTip>

namespace {
using History = WorkspaceHistory;
}

int Window::defaultMode() const {
    // Honor the previous global preference until this workspace has its own.
    return config.value("mode", QSettings().value("mode", 0)).toInt();
}

void Window::previewScheme(const QString &id) {
    if (Ui::scheme() == id)
        return;
    Ui::applyTheme(id);
    Ui::darkTitleBar(this);
    for (auto *pane : std::as_const(opened))
        pane->applyPreferences(config.values());
    update();
}

void Window::applyPreferences() {
    const auto id = config.value("appearance/scheme", "iris").toString();
    if (Ui::scheme() != id) {
        Ui::applyTheme(id);
        Ui::darkTitleBar(this);
    }
    // An arbitrary .md file can make its entire parent the workspace. Do
    // not schedule folder backups until it has workspace preferences.
    auto options = config.values();
    if (options.isEmpty())
        options.insert("backup/enabled", false);
    timeline.configure(root, options);
    files->setShowExtensions(config.value("showExtensions", true).toBool());
    for (auto *pane : std::as_const(opened))
        pane->applyPreferences(config.values());
    updateHistoryButton();
}

bool Window::autoCommitEnabled() const {
    return config.error().isEmpty() && timeline.automaticCommitsEnabled();
}

bool Window::readyToSwitch() {
    if (!timeline.busy())
        return true;
    notify("Wait for the workspace operation to finish before switching folders.");
    return false;
}

bool Window::finishEditing(std::function<void()> resume) {
    // A quick edit and close can race the initial status check. Flush after it
    // completes so the new edit isn't mistaken for a pre-existing change.
    const bool detecting = timeline.action() == History::Detect;
    if (leavingWorkspace || timeline.recovering() || (!detecting && !flushAll()))
        return false;
    if (!detecting && timeline.action() != History::Initialize && timeline.action() != History::Push &&
        timeline.action() != History::ScheduledPush && (!commitTimer.isActive() || !autoCommitEnabled()))
        return true;
    // A save may occur just before closing, or during a previous snapshot.
    // Let the worker finish, then recheck for any pending commit before leaving.
    leavingWorkspace = true;
    setEnabled(false);
    connect(
        &timeline, &History::finished, this,
        [this, resume] {
            QTimer::singleShot(0, this, [this, resume] {
                leavingWorkspace = false;
                setEnabled(true);
                resume();
            });
        },
        Qt::SingleShotConnection);
    if (!timeline.busy())
        startHistory(History::AutoCommit);
    return false;
}

void Window::enterWorkspace(const QString &path, bool fresh) {
    if (!finishEditing([this, path, fresh] { enterWorkspace(path, fresh); }))
        return;
    setWorkspace(path);
    if (fresh && root == path)
        initializeWorkspace();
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
    enterWorkspace(QFileInfo(path).canonicalFilePath(), true);
}

void Window::initializeWorkspace() {
    if (!config.save({{"git/autoCommit", true},
                      {"backup/enabled", true},
                      {"backup/hours", 1},
                      {"backup/keepDays", 2}})) {
        notify(config.error());
        return;
    }
    applyPreferences();
    startHistory(History::Initialize);
}

void Window::updateHistoryButton() {
    pullButton->setVisible(timeline.canPull());
    pullButton->setEnabled(!timeline.busy());
    const auto pushed = timeline.lastPush();
    QString tip = "Pull changes from origin · Fast-forward only";
    if (timeline.canPull())
        tip += "\n" + timeline.origin();
    if (pushed.isValid())
        tip +=
            "\nLast successful push · " + QLocale().toString(pushed.toLocalTime(), QLocale::ShortFormat);
    pullButton->setToolTip(tip);
    QString error;
    for (const auto action : {History::ScheduledBackup, History::ScheduledPush, History::AutoCommit}) {
        error = timeline.lastError(action);
        if (!error.isEmpty())
            break;
    }
    historyButton->setIcon(Ui::icon("history", error.isEmpty() ? "" : "@orange"));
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
        if (timeline.busy() || QApplication::activeModalWidget() || leavingWorkspace ||
            search->changingFiles())
            commitTimer.start();
        else if (autoCommitEnabled())
            startHistory(History::AutoCommit);
    });
    connect(&timeline, &History::started, this, [this](History::Action action) {
        pullButton->setEnabled(false);
        if (action == History::Pull) {
            pullButton->setFixedWidth(97);
            pullButton->setText("Pulling…");
            setEnabled(false);
        }
    });
    connect(&timeline, &History::finished, this,
            [this](History::Action action, const History::Outcome &out) {
                if (action == History::Pull) {
                    setEnabled(true);
                    pullButton->setText("Pull");
                    pullButton->setFixedWidth(64);
                }
                if (out.reload) {
                    // Discard clean, stale editors and their undo stacks. Reopen only
                    // tabs whose files still exist in the restored tree.
                    setWorkspace(root);
                    openFirst = !active();
                    if (action != History::Pull)
                        commitTimer.start();
                }
                updateHistoryButton();
                if (action == History::Pull) {
                    if (out.error.isEmpty()) {
                        QToolTip::showText(pullButton->mapToGlobal(pullButton->rect().bottomLeft()),
                                           out.message, pullButton);
                    } else {
                        auto *warning = new QMessageBox(QMessageBox::Warning, "Could not pull changes",
                                                        out.error, QMessageBox::Ok, this);
                        warning->setAttribute(Qt::WA_DeleteOnClose);
                        warning->open();
                    }
                }
            });
}

void Window::runScheduled() {
    if (leavingWorkspace || !isVisible() || !config.error().isEmpty() ||
        QApplication::activeModalWidget())
        return;
    const auto action = timeline.due(QDateTime::currentDateTimeUtc());
    if (action != History::Idle)
        startHistory(action);
}

bool Window::startHistory(History::Action action, const QString &argument) {
    if (timeline.busy() || root.isEmpty() || search->changingFiles())
        return false;
    const bool scheduled = action == History::ScheduledBackup || action == History::ScheduledPush ||
                           action == History::AutoCommit;
    const bool readOnly = action == History::Detect || action == History::ListBackups ||
                          action == History::ListCommits || action == History::Delete ||
                          action == History::Verify || action == History::SetOrigin;
    if (scheduled) {
        // Never put up a save dialog or capture an in-flight image import in
        // the background. A busy workspace is retried by the next tick.
        for (const auto *pane : std::as_const(opened))
            if (pane->dirty())
                return false;
    } else if (!readOnly && !flushAll()) {
        return false;
    }
    if (action == History::RestoreBackup || action == History::RestoreCommit ||
        action == History::Pull) {
        for (auto *pane : std::as_const(opened))
            pane->cancelSearch();
        saveSession();
    }
    if (action == History::AutoCommit || action == History::Commit)
        commitTimer.stop();
    timeline.start(action, argument);
    return true;
}
