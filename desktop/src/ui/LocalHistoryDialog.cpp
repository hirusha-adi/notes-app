#include "Colors.h"
#include "Explorer.h"
#include "SearchPanel.h"
#include "Theme.h"
#include "Window.h"
#include "history/LocalHistory.h"
#include "workspace/Vault.h"
#include <QBoxLayout>
#include <QDialog>
#include <QFontDatabase>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QSplitter>
#include <QToolTip>
#include <QtConcurrentRun>

namespace {
QLabel *label(const QString &text, const char *role) {
    auto *item = new QLabel(text);
    item->setObjectName(role);
    item->setTextFormat(Qt::PlainText);
    return item;
}

class HistoryDialog final : public QDialog {
  public:
    HistoryDialog(QWidget *owner, const QString &workspace, const QString &path)
        : QDialog(owner), root(workspace), file(path) {
        setObjectName("localHistory");
        setWindowTitle(tr("Local history"));
        Ui::darkTitleBar(this);
        resize(QSize(840, 520).boundedTo(screen()->availableGeometry().size() - QSize(36, 48)));
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(20, 18, 20, 18);
        layout->setSpacing(12);
        auto *header = new QHBoxLayout;
        auto *icon = new QLabel;
        icon->setPixmap(Ui::icon("history", "@accent", 20).pixmap(20, 20));
        header->addWidget(icon);
        header->addWidget(label(tr("Local history"), "panelTitle"));
        const auto name = Vault::relative(root, file);
        auto *title = label(fontMetrics().elidedText(name, Qt::ElideMiddle, width() / 2), "muted");
        title->setToolTip(name);
        title->setAlignment(Qt::AlignVCenter | Qt::AlignRight);
        header->addWidget(title, 1);
        layout->addLayout(header);
        auto *split = new QSplitter;
        split->setChildrenCollapsible(false);
        split->setHandleWidth(1);
        versions = new QListWidget;
        versions->setObjectName("localVersions");
        versions->setAccessibleName(tr("Previous versions"));
        versions->setMinimumWidth(155);
        versions->setUniformItemSizes(true);
        split->addWidget(versions);
        preview = new QPlainTextEdit;
        preview->setObjectName("versionPreview");
        preview->setAccessibleName(tr("Version preview"));
        preview->setReadOnly(true);
        preview->setLineWrapMode(QPlainTextEdit::NoWrap);
        preview->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        preview->setStyleSheet(QString("background: %1; border: none; padding: 9px; color: %2;")
                                   .arg(Ui::colors().paper.name(), Ui::colors().text.name()));
        split->addWidget(preview);
        split->setSizes({220, 560});
        split->setStretchFactor(1, 1);
        layout->addWidget(split, 1);
        auto *bar = new QHBoxLayout;
        status = label(tr("Loading previous versions…"), "muted");
        status->setWordWrap(true);
        bar->addWidget(status, 1);
        closeButton = new QPushButton(tr("Close"));
        closeButton->setAutoDefault(false);
        bar->addWidget(closeButton);
        restore = new QPushButton(tr("Restore version"));
        restore->setObjectName("restoreVersion");
        restore->setAutoDefault(false);
        restore->setEnabled(false);
        bar->addWidget(restore);
        layout->addLayout(bar);
        connect(closeButton, &QPushButton::clicked, this, &HistoryDialog::reject);
        connect(versions, &QListWidget::currentRowChanged, this, &HistoryDialog::showVersion);
        connect(restore, &QPushButton::clicked, this, &HistoryDialog::restoreSelected);
        run([=] { return LocalHistory::list(workspace, path); },
            [this](const auto &result) {
                if (!result.error.isEmpty()) {
                    status->setText(result.error);
                    return;
                }
                revision = result.revision;
                entries = result.versions;
                for (const auto &v : entries) {
                    const auto local = v.created.toLocalTime();
                    auto *item = new QListWidgetItem(QLocale().toString(local, "dd MMM yyyy  HH:mm:ss"),
                                                     versions);
                    item->setToolTip(QLocale().toString(local, QLocale::LongFormat));
                }
                if (entries.isEmpty()) {
                    status->setText(tr("No previous versions. Editing this note saves a local copy of "
                                       "its previous contents."));
                } else {
                    versions->setCurrentRow(0);
                }
            });
    }

  private:
    template <class Job, class Done> void run(Job job, Done done) {
        auto *watcher = new QFutureWatcher<LocalHistory::Result>(this);
        connect(watcher, &QFutureWatcherBase::finished, this, [watcher, done] {
            watcher->deleteLater();
            done(watcher->result());
        });
        watcher->setFuture(QtConcurrent::run(job));
    }

    void reject() override {
        if (!writing)
            QDialog::reject();
    }

    void showVersion(int index) {
        restore->setEnabled(false);
        preview->clear();
        if (index < 0 || index >= entries.size())
            return;
        status->setText(tr("Loading preview…"));
        const auto entry = entries.at(index);
        run([root = root, path = file, id = entry.id] { return LocalHistory::preview(root, path, id); },
            [this, index, entry](const auto &result) {
                if (writing || versions->currentRow() != index)
                    return;
                if (!result.error.isEmpty()) {
                    status->setText(result.error);
                    return;
                }
                preview->setPlainText(result.text);
                preview->setPlaceholderText(tr("Empty note"));
                auto info = tr("%1 of %2  ·  %3")
                                .arg(index + 1)
                                .arg(entries.size())
                                .arg(QLocale().formattedDataSize(entry.bytes));
                if (result.truncated)
                    info += tr("  ·  Preview limited to 256 KiB");
                status->setText(info);
                restore->setEnabled(true);
            });
    }

    void restoreSelected() {
        const auto index = versions->currentRow();
        if (index < 0 || writing || !restore->isEnabled())
            return;
        QMessageBox confirm(
            QMessageBox::Question, tr("Restore version"),
            tr("Restore the version from %1? Your current copy will be kept in local history.")
                .arg(versions->item(index)->text()),
            QMessageBox::Cancel, this);
        auto *ok = confirm.addButton(tr("Restore"), QMessageBox::AcceptRole);
        confirm.setDefaultButton(QMessageBox::Cancel);
        confirm.exec();
        if (confirm.clickedButton() != ok)
            return;
        writing = true;
        for (auto *button : {restore, closeButton})
            button->setEnabled(false);
        versions->setEnabled(false);
        status->setText(tr("Verifying and restoring…"));
        run([root = root, path = file, id = entries.at(index).id,
             rev = revision] { return LocalHistory::restore(root, path, id, rev); },
            [this](const auto &result) {
                writing = false;
                if (result.error.isEmpty())
                    return accept();
                status->setText(result.error);
                closeButton->setEnabled(true);
                versions->setEnabled(true);
            });
    }

    QString root, file;
    QByteArray revision;
    QList<LocalHistory::Version> entries;
    QListWidget *versions;
    QPlainTextEdit *preview;
    QLabel *status;
    QPushButton *restore, *closeButton;
    bool writing = false;
};
} // namespace

void Window::showLocalHistory(const QString &path) {
    if (timeline.busy() || search->changingFiles()) {
        notify(tr("Wait for the workspace operation to finish before opening local history."));
        return;
    }
    if (auto *pane = opened.value(path); pane && !pane->flush(true))
        return;
    HistoryDialog dialog(this, root, path);
    if (dialog.exec() != QDialog::Accepted)
        return;
    if (auto *pane = opened.value(path))
        pane->load();
    parked.remove(path);
    search->refresh();
    updateStatus();
    QToolTip::showText(mapToGlobal(rect().center()), tr("Local version restored."), this);
}
