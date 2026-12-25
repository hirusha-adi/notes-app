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
#include <QPushButton>
#include <QSettings>
#include <QToolTip>

namespace {
using History = WorkspaceHistory;
}

int Window::defaultMode() const {
    // Honor the previous global preference until this workspace has its own.
    return config.value("mode", QSettings().value("mode", 0)).toInt();
}

void Window::applyEditorPreferences() {
    const auto settings = config.values();
    for (auto *pane : std::as_const(opened))
        pane->applyPreferences(settings, editorZoom);
}

void Window::setEditorZoom(int percent) {
    percent = qBound(50, percent, 300);
    if (editorZoom == percent || !active())
        return;
    editorZoom = percent;
    applyEditorPreferences();
}

void Window::previewScheme(const QString &id) {
    if (Ui::scheme() == id)
        return;
    Ui::applyTheme(id);
    Ui::darkTitleBar(this);
    applyEditorPreferences();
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
    applyEditorPreferences();
    updateHistoryButton();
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
    // A close flushes Markdown only. Wait for existing Git writes, never
    // create a new commit because the user closed or changed workspaces.
    if (!detecting && timeline.action() != History::Initialize && timeline.action() != History::Push &&
        timeline.action() != History::ScheduledPush && timeline.action() != History::Commit &&
        timeline.action() != History::AutoCommit)
        return true;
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
    if (!config.save({{"git/autoCommit", false},
                      {"git/pushEnabled", false},
                      {"backup/enabled", true},
                      {"backup/hours", 1},
                      {"backup/keepDays", 2}})) {
        notify(config.error());
        return;
    }
    applyPreferences();
    startHistory(History::Initialize);
}

void Window::syncNow(History::Action action) {
    if (timeline.busy() || search->changingFiles()) {
        notify("Wait for the workspace operation to finish before syncing.");
        return;
    }
    if (!timeline.canPull()) {
        showSettings(3);
        return;
    }
    const auto origin = timeline.origin();
    if (action == History::Push) {
        QMessageBox confirm(QMessageBox::Question, "Push workspace", {}, QMessageBox::Cancel, this);
        confirm.setTextFormat(Qt::PlainText);
        confirm.setText("Commit all workspace changes and push the current branch to " + origin + "?");
        confirm.setInformativeText("This includes new files, staged changes and the branch’s history. "
                                   "New ignored files and _backups stay out of this commit.");
        auto *push = confirm.addButton("Push", QMessageBox::AcceptRole);
        confirm.setDefaultButton(QMessageBox::Cancel);
        confirm.exec();
        if (confirm.clickedButton() != push)
            return;
    }
    toolbarSync = true;
    if (!startHistory(action, origin))
        toolbarSync = false;
}

void Window::updateHistoryButton() {
    pullButton->setEnabled(!timeline.busy());
    pushButton->setEnabled(!timeline.busy());
    const auto pushed = timeline.lastPush();
    QString target = timeline.canPull() ? "\n" + timeline.origin() : "\nSet up a remote in Git history";
    if (pushed.isValid())
        target +=
            "\nLast successful push · " + QLocale().toString(pushed.toLocalTime(), QLocale::ShortFormat);
    pullButton->setToolTip("Pull changes from origin · Fast-forward only" + target);
    pushButton->setToolTip("Commit changes and push to origin" + target);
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
    connect(&timeline, &History::started, this, [this](History::Action action) {
        pullButton->setEnabled(false);
        pushButton->setEnabled(false);
        if (toolbarSync) {
            if (action == History::Pull)
                pullButton->setText("Pulling…");
            else
                pushButton->setText("Pushing…");
            setEnabled(false);
        }
    });
    connect(&timeline, &History::finished, this,
            [this](History::Action action, const History::Outcome &out) {
                if (toolbarSync) {
                    setEnabled(true);
                    pullButton->setText("Pull");
                    pushButton->setText("Push");
                }
                if (out.reload) {
                    // Discard clean, stale editors and their undo stacks. Reopen only
                    // tabs whose files still exist in the restored tree.
                    setWorkspace(root);
                    openFirst = !active();
                }
                updateHistoryButton();
                if (toolbarSync) {
                    toolbarSync = false;
                    const bool pulling = action == History::Pull;
                    auto *button = pulling ? pullButton : pushButton;
                    if (out.error.isEmpty()) {
                        QToolTip::showText(button->mapToGlobal(button->rect().bottomLeft()),
                                           out.message, button);
                    } else {
                        auto *warning = new QMessageBox(
                            QMessageBox::Warning, pulling ? "Could not pull changes" : "Could not push changes",
                            {}, QMessageBox::Ok, this);
                        warning->setTextFormat(Qt::PlainText);
                        warning->setText(out.error);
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
    timeline.start(action, argument);
    return true;
}
