#include "SettingsDialog.h"
#include "Theme.h"
#include "Window.h"

#include <QBoxLayout>
#include <QCheckBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTreeWidget>
#include <QUrl>

namespace {
using History = WorkspaceHistory;
QString localTime(QDateTime value) {
    return QLocale().toString(value.toLocalTime(), "dd MMM yyyy  HH:mm:ss");
}
QLabel *hint(const QString &text = {}) {
    auto *label = new QLabel(text);
    label->setObjectName("secondary");
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}
QPushButton *button(const QString &name, const QString &text) {
    auto *b = new QPushButton(text);
    b->setObjectName(name);
    b->setAutoDefault(false);
    return b;
}
QHBoxLayout *line(QVBoxLayout *layout) {
    auto *bar = new QHBoxLayout;
    bar->setSpacing(8);
    layout->addLayout(bar);
    return bar;
}
QTreeWidget *table(const QString &name, const QStringList &headers, int stretch) {
    auto *tree = new QTreeWidget;
    tree->setObjectName(name);
    tree->setAccessibleName(name == "commits" ? "Git commits" : "Workspace backups");
    tree->setHeaderLabels(headers);
    tree->setRootIsDecorated(false);
    tree->setUniformRowHeights(true);
    tree->setMinimumHeight(120);
    tree->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    tree->header()->setStretchLastSection(false);
    tree->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    tree->header()->setSectionResizeMode(stretch, QHeaderView::Stretch);
    tree->header()->setMinimumSectionSize(75);
    return tree;
}
QString copyType(::Backups::Kind kind) {
    switch (kind) {
    case ::Backups::Kind::Automatic:
        return "Scheduled";
    case ::Backups::Kind::Manual:
        return "Manual";
    case ::Backups::Kind::Safety:
        return "Before restore";
    }
    return {};
}
QString activity(History::Action job) {
    switch (job) {
    case History::Detect:
        return "Checking the existing Git repository…";
    case History::Backup:
    case History::ScheduledBackup:
        return "Creating backup…";
    case History::RestoreBackup:
    case History::RestoreCommit:
        return "Saving a safety copy and restoring…";
    case History::Verify:
        return "Checking backup integrity…";
    case History::Delete:
        return "Removing backup…";
    case History::Initialize:
        return "Setting up Git…";
    case History::Commit:
    case History::AutoCommit:
        return "Committing changes…";
    case History::Push:
    case History::ScheduledPush:
        return "Committing and pushing…";
    case History::Pull:
        return "Pulling changes from origin…";
    case History::SetOrigin:
        return "Saving push destination…";
    default:
        return {};
    }
}
} // namespace

void SettingsDialog::backupPage(QVBoxLayout *layout) {
    auto *enabled = toggle("backup/enabled", true, "Scheduled backups");
    row(layout, "Scheduled backups",
        "Back up this workspace while it’s open. Missed runs catch up when you return.", enabled);
    auto *options = line(layout);
    auto *hours = number("backup/hours", 1, 8760, 1, " h");
    auto *keep = number("backup/keepDays", 1, 3650, 2, " days");
    const auto suffix = [keep](int days) { keep->setSuffix(days == 1 ? " day" : " days"); };
    connect(keep, &QSpinBox::valueChanged, this, suffix);
    suffix(keep->value());
    hours->setAccessibleName("Hours between backups");
    keep->setAccessibleName("Days to keep scheduled backups");
    options->addWidget(new QLabel("Every"));
    options->addWidget(hours);
    options->addSpacing(12);
    options->addWidget(new QLabel("Keep for"));
    options->addWidget(keep);
    options->addStretch();
    for (auto *spin : {hours, keep}) {
        connect(enabled, &QCheckBox::toggled, spin, &QSpinBox::setEnabled);
        spin->setEnabled(enabled->isChecked());
    }
    backupDue = hint();
    layout->addWidget(backupDue);
    auto *actions = line(layout);
    backupNow = button("backupNow", "Back up now");
    backupNow->setIcon(Ui::icon("plus"));
    browse = button("openBackups", "Open _backups");
    browse->setIcon(Ui::icon("folder-open"));
    actions->addWidget(backupNow);
    actions->addWidget(browse);
    actions->addStretch();
    copies = table("snapshots", {"Created", "Type", "Files", "Size"}, 0);
    layout->addWidget(copies, 1);
    auto *bottom = line(layout);
    restoreCopy = button("restoreBackup", "Restore…");
    verify = button("verifyBackup", "Verify");
    remove = button("deleteCopy", "Delete…");
    bottom->addWidget(restoreCopy);
    bottom->addWidget(verify);
    bottom->addStretch();
    bottom->addWidget(remove);
    layout->addWidget(
        hint("Each scheduled backup removes expired copies. Manual and pre-restore backups stay "
             "until you delete them."));
    connect(copies, &QTreeWidget::itemSelectionChanged, this, &SettingsDialog::updateActions);
    connect(backupNow, &QPushButton::clicked, this, [this] { run(History::Backup); });
    connect(browse, &QPushButton::clicked, this, [this] {
        const auto path = QDir(window->root).filePath("_backups");
        QFileInfo info(path);
        if (info.isSymLink() || info.isJunction() || !QDir().mkpath(path) ||
            !QDesktopServices::openUrl(QUrl::fromLocalFile(path)))
            showMessage("Cannot open the local backup folder.", true);
    });
    connect(verify, &QPushButton::clicked, this, [this] {
        if (auto *item = copies->currentItem())
            run(History::Verify, item->data(0, Qt::UserRole).toString());
    });
    connect(remove, &QPushButton::clicked, this, [this] {
        auto *item = copies->currentItem();
        if (item && confirm("Delete backup",
                            "Permanently delete the backup from " + item->text(0) +
                                "? Your current workspace will stay unchanged.",
                            "Delete backup"))
            run(History::Delete, item->data(0, Qt::UserRole).toString());
    });
    connect(restoreCopy, &QPushButton::clicked, this, [this] { restore(false); });
}

void SettingsDialog::gitPage(QVBoxLayout *layout) {
    auto *head = line(layout);
    gitSummary = hint();
    gitSummary->setObjectName("gitSummary");
    head->addWidget(gitSummary, 1);
    newer = button("newer", "Newer");
    older = button("older", "Older");
    head->addWidget(newer);
    head->addWidget(older);
    connect(newer, &QPushButton::clicked, this, [this] {
        historyOffset = qMax(0, historyOffset - History::commitsPerPage);
        refresh();
    });
    connect(older, &QPushButton::clicked, this, [this] {
        historyOffset += History::commitsPerPage;
        refresh();
    });
    initialize = button("gitInit", "Set up Git…");
    head->addWidget(initialize);
    auto *tracking = toggle("git/autoCommit", false, "Automatic local commits");
    tracking->setChecked(timeline.next(History::AutoCommit).isValid());
    auto *interval = number("git/commitHours", 1, 8760, 1, " h");
    interval->setAccessibleName("Hours between local Git commits");
    auto *commitRow = line(layout);
    commitRow->addWidget(tracking);
    commitRow->addWidget(new QLabel("Commit every"));
    commitRow->addWidget(interval);
    commitRow->addStretch();
    commitDue = hint();
    commitDue->setObjectName("commitDue");
    layout->addWidget(commitDue);
    connect(tracking, &QCheckBox::clicked, this, [this] {
        commitChanged = true;
        updateActions();
    });
    auto *target = line(layout);
    remote = new QLineEdit;
    remote->setObjectName("origin");
    remote->setPlaceholderText("Origin URL or local repository path");
    remote->setAccessibleName("Git remote origin");
    target->addWidget(remote, 1);
    setRemote = button("setRemote", "Save remote");
    target->addWidget(setRemote);
    auto *schedule = line(layout);
    auto *enabled = toggle("git/pushEnabled", false, "Scheduled Git push");
    enabled->setChecked(false);
    enabled->setToolTip("Stage, commit and push on a schedule, even when local commits are off.");
    auto *hours = number("git/pushHours", 1, 8760, 1, " h");
    hours->setAccessibleName("Hours between Git pushes");
    schedule->addWidget(enabled);
    schedule->addWidget(new QLabel("Push every"));
    schedule->addWidget(hours);
    schedule->addStretch();
    push = button("pushNow", "Push now…");
    schedule->addWidget(push);
    pushDue = hint();
    layout->addWidget(pushDue);
    lastPush = hint();
    lastPush->setObjectName("lastPush");
    layout->addWidget(lastPush);
    commits = table("commits", {"Commit", "Message", "Created"}, 1);
    layout->addWidget(commits, 1);
    auto *actions = line(layout);
    commit = button("commit", "Commit changes…");
    restoreGit = button("restoreCommit", "Restore commit…");
    actions->addWidget(commit);
    actions->addStretch();
    actions->addWidget(restoreGit);
    connect(commits, &QTreeWidget::itemSelectionChanged, this, &SettingsDialog::updateActions);
    connect(remote, &QLineEdit::textChanged, this, &SettingsDialog::updateActions);
    connect(enabled, &QCheckBox::clicked, this, [this] {
        pushChanged = true;
        updateActions();
    });
    connect(initialize, &QPushButton::clicked, this, [this] {
        if (confirm("Enable Git history",
                    "Create a Git repository in " + window->root +
                        "? Git will ignore _backups. Use Push or Commit changes for the first commit.",
                    "Enable Git"))
            run(History::Initialize);
    });
    connect(commit, &QPushButton::clicked, this, [this] {
        bool ok;
        const auto text =
            QInputDialog::getText(this, "Commit workspace",
                                  "Commit all staged, unstaged and new workspace files.\nCommit message",
                                  QLineEdit::Normal, "Update notes", &ok);
        if (ok && !text.trimmed().isEmpty())
            run(History::Commit, text.trimmed());
    });
    connect(setRemote, &QPushButton::clicked, this, [this] {
        const auto url = remote->text().trimmed();
        if (origin.isEmpty() ||
            confirm("Change Git remote", "Change the push destination and turn off scheduled pushes?",
                    "Change remote"))
            run(History::SetOrigin, url);
    });
    connect(push, &QPushButton::clicked, this, [this] {
        if (confirm("Push workspace",
                    "Commit local changes and push the current branch and its history to " + origin +
                        "? This includes tracked notes, images and config.json.",
                    "Push now"))
            run(History::Push, origin);
    });
    connect(restoreGit, &QPushButton::clicked, this, [this] { restore(true); });
}

bool SettingsDialog::confirm(const QString &title, const QString &question, const QString &action) {
    QMessageBox dialog(QMessageBox::Question, title, {}, QMessageBox::Cancel, this);
    dialog.setTextFormat(Qt::PlainText);
    dialog.setText(question);
    auto *yes = dialog.addButton(action, QMessageBox::AcceptRole);
    dialog.setDefaultButton(QMessageBox::Cancel);
    dialog.exec();
    return dialog.clickedButton() == yes;
}

void SettingsDialog::restore(bool git) {
    auto *item = (git ? commits : copies)->currentItem();
    if (!item)
        return;
    const auto id = item->data(0, Qt::UserRole).toString();
    const auto description = git ? "commit " + item->text(0) : "the backup from " + item->text(0);
    const QString effect =
        git ? "Tracked files will be restored in a new commit."
            : "Files added since this backup will be removed from the working folder.";
    if (confirm("Restore workspace",
                "Restore " + window->root + " to " + description + "?\n\n" + effect +
                    " Vesper will save your edits and verify a safety copy in _backups first. Tabs will "
                    "reopen from disk.",
                "Restore workspace"))
        run(git ? History::RestoreCommit : History::RestoreBackup, id);
}

void SettingsDialog::showSchedule() {
    auto describe = [&](History::Action action, const QString &disabled) {
        const auto failure = timeline.lastError(action);
        const auto next = timeline.next(action);
        if (!next.isValid())
            return disabled;
        if (!failure.isEmpty())
            return "Last attempt failed. " + failure;
        if (next <= QDateTime::currentDateTimeUtc())
            return QString("Due when this dialog closes and edits are saved.");
        return "Next scheduled run · " + localTime(next);
    };
    backupDue->setText(describe(History::ScheduledBackup, switches["backup/enabled"]->isChecked()
                                                              ? "Apply to start scheduled backups."
                                                              : "Scheduled backups are off."));
    if (timeline.needsReview() && switches["git/autoCommit"]->isChecked())
        commitDue->setText(
            "Scheduled commits paused. Review changes and choose Commit changes or Push.");
    else
        commitDue->setText(describe(History::AutoCommit,
                                    "File history stays local. Use Pull and Push to sync devices."));
    const auto pushed = timeline.lastPush();
    lastPush->setText(pushed.isValid() ? "Last successful push · " + localTime(pushed)
                                       : "No successful pushes from this workspace yet.");
    if (timeline.needsReview() && switches["git/pushEnabled"]->isChecked())
        pushDue->setText("Scheduled pushes paused. Review changes and choose Commit changes or Push.");
    else
        pushDue->setText(describe(History::ScheduledPush,
                                  "Scheduled pushes are off. Each push also commits pending changes."));
}

void SettingsDialog::updateActions() {
    const bool ready = !timeline.busy();
    const bool tracked = gitLoaded && timeline.managed();
    const bool hasRemote = tracked && !origin.isEmpty() && remote->text().trimmed() == origin;
    pages->setEnabled(!timeline.recovering());
    buttons->button(QDialogButtonBox::Apply)->setEnabled(ready);
    buttons->button(QDialogButtonBox::Ok)->setEnabled(ready);
    buttons->button(QDialogButtonBox::Cancel)->setEnabled(!timeline.recovering());
    backupNow->setEnabled(ready);
    browse->setEnabled(ready);
    for (auto *b : {verify, remove, restoreCopy})
        b->setEnabled(ready && !copies->selectedItems().isEmpty());
    initialize->setVisible(gitLoaded && !tracked &&
                           !QFileInfo::exists(QDir(window->root).filePath(".git")));
    newer->setVisible(tracked && (moreCommits || historyOffset));
    older->setVisible(tracked && (moreCommits || historyOffset));
    newer->setEnabled(ready && historyOffset);
    older->setEnabled(ready && moreCommits);
    initialize->setEnabled(ready && gitLoaded);
    commit->setEnabled(ready && tracked);
    restoreGit->setEnabled(ready && tracked && !commits->selectedItems().isEmpty());
    setRemote->setEnabled(ready && tracked && remote->text().trimmed() != origin);
    remote->setEnabled(ready && tracked);
    push->setEnabled(ready && hasRemote);
    switches["git/autoCommit"]->setEnabled(ready && tracked);
    numbers["git/commitHours"]->setEnabled(ready && tracked && switches["git/autoCommit"]->isChecked());
    switches["git/pushEnabled"]->setEnabled(ready && hasRemote);
    numbers["git/pushHours"]->setEnabled(ready && hasRemote && switches["git/pushEnabled"]->isChecked());
    const auto busyText = activity(timeline.action());
    if (!busyText.isEmpty())
        showMessage(busyText);
}

void SettingsDialog::run(History::Action action, const QString &input) {
    if (!window->startHistory(action, input))
        showMessage("Could not start. Finish the current operation and save your changes.", true);
}

void SettingsDialog::refresh() {
    showSchedule();
    updateActions();
    if (timeline.busy())
        return;
    if (pages->currentIndex() == Backups)
        run(History::ListBackups);
    if (pages->currentIndex() == Git)
        run(History::ListCommits, QString::number(historyOffset));
}

void SettingsDialog::complete(History::Action job, const History::Outcome &out) {
    if (out.reload) {
        QDialog::reject();
        const QString text = out.error.isEmpty() ? out.message : out.error;
        QMessageBox info(out.error.isEmpty() ? QMessageBox::Information : QMessageBox::Warning,
                         "Restore workspace", {}, QMessageBox::Ok, window);
        info.setTextFormat(Qt::PlainText);
        info.setText(text);
        info.exec();
        return;
    }
    const bool listing = job == History::ListBackups || job == History::ListCommits;
    if (!out.error.isEmpty())
        showMessage(out.error, true);
    else if (!listing)
        showMessage(out.message);
    if (job == History::ListBackups) {
        copies->clear();
        for (const auto &copy : out.copies) {
            auto *item = new QTreeWidgetItem(copies, {localTime(copy.created), copyType(copy.kind),
                                                      QLocale().toString(copy.files),
                                                      QLocale().formattedDataSize(copy.bytes)});
            item->setData(0, Qt::UserRole, copy.id);
            item->setToolTip(0, copy.id);
        }
        if (!copies->topLevelItemCount()) {
            auto *empty = new QTreeWidgetItem(copies, {"No backups yet"});
            empty->setFlags(Qt::NoItemFlags);
            empty->setFirstColumnSpanned(true);
        } else {
            copies->setCurrentItem(copies->topLevelItem(0));
        }
    } else if (job == History::ListCommits) {
        moreCommits = out.moreCommits;
        gitLoaded = out.error.isEmpty();
        origin = out.git.origin;
        remote->setText(origin);
        if (!commitChanged)
            switches["git/autoCommit"]->setChecked(timeline.next(History::AutoCommit).isValid());
        if (!pushChanged)
            switches["git/pushEnabled"]->setChecked(
                window->config.value("git/pushEnabled", false).toBool() &&
                timeline.pushApproved(origin));
        const auto error = timeline.lastError(History::AutoCommit);
        auto summary = "Current branch · " + out.git.branch;
        if (moreCommits || historyOffset)
            summary += QString("    /    %1–%2")
                           .arg(historyOffset + 1)
                           .arg(historyOffset + out.git.commits.size());
        if (!error.isEmpty() && !timeline.next(History::AutoCommit).isValid())
            summary += "\n" + error;
        gitSummary->setText(!gitLoaded ? "Git history is unavailable."
                            : out.git.initialized
                                ? summary
                                : "Set up Git to commit changes and sync this workspace.");
        commits->clear();
        for (const auto &entry : out.git.commits) {
            auto *item = new QTreeWidgetItem(
                commits, {entry.id.left(9), entry.subject, localTime(entry.created)});
            item->setData(0, Qt::UserRole, entry.id);
            item->setToolTip(0, entry.id);
            item->setToolTip(1, entry.subject.toHtmlEscaped());
        }
        if (commits->topLevelItemCount())
            commits->setCurrentItem(commits->topLevelItem(0));
        else {
            auto *empty = new QTreeWidgetItem(commits, {"No commits yet"});
            empty->setFlags(Qt::NoItemFlags);
            empty->setFirstColumnSpanned(true);
        }
    } else if (job == History::Commit || job == History::Push || job == History::AutoCommit) {
        historyOffset = 0;
    } else if (job == History::SetOrigin && out.error.isEmpty()) {
        pushChanged = true;
        switches["git/pushEnabled"]->setChecked(false);
    }
    updateActions();
    showSchedule();
    if (!listing || (job == History::ListCommits && pages->currentIndex() == Backups) ||
        (job == History::ListBackups && pages->currentIndex() == Git))
        refresh();
}
