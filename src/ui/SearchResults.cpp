#include "Colors.h"
#include "Explorer.h"
#include "SearchPanel.h"
#include "Theme.h"
#include "Window.h"
#include "editor/Editor.h"
#include "workspace/Vault.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QSplitter>
#include <QTreeWidget>
#include <QtConcurrentRun>

void SearchPanel::open(bool workspace, bool replace, const QString &tag) {
    if (writing || window->timeline.recovering())
        return;
    if (isHidden()) {
        showDetails = !window->details->isHidden();
        showFiles = !window->files->isHidden();
        layoutBefore = window->splitter->saveState();
        const auto left = showFiles && window->width() >= 900
                              ? qMin(window->files->width(), window->width() - 690)
                              : 0;
        if (!left)
            window->files->hide();
        window->details->hide();
        show();
        const int right = qBound(305, window->width() * 29 / 100, 420);
        window->splitter->setSizes({left, window->width() - left - right, 0, right});
    }
    across->setChecked(workspace || !window->active());
    expand->setChecked(replace);
    if (!tag.isEmpty()) {
        include->clear();
        exclude->clear();
        term->clear();
        filter->setChecked(true);
        tags->setText(tag);
    } else if (const auto *pane = window->active()) {
        auto selected = pane->editor()->textCursor().selectedText();
        if (!selected.isEmpty() && selected.size() <= term->maxLength() &&
            !selected.contains(QChar::ParagraphSeparator) && current < 0)
            term->setText(selected);
    }
    (tag.isEmpty() ? term : tags)->setFocus();
    (tag.isEmpty() ? term : tags)->selectAll();
    schedule();
}

void SearchPanel::dismiss() {
    if (isHidden() || writing)
        return;
    hide();
    cancel();
    window->files->setVisible(showFiles);
    window->details->setVisible(showDetails);
    window->splitter->restoreState(layoutBefore);
    window->updateDetails();
    if (window->active())
        window->active()->focusText();
}

void SearchPanel::reset() {
    dismiss();
    applied.clear();
    reverted.clear();
    for (auto *edit : {term, replacement, include, exclude, tags})
        edit->clear();
    filter->setChecked(false);
    feedback({});
    updateButtons();
}

Search::Query SearchPanel::query() const {
    return {term->text(),           include->text().trimmed(),          exclude->text().trimmed(),
            tags->text().trimmed(), Search::Mode(mode->currentIndex()), sensitive->isChecked(),
            whole->isChecked()};
}

void SearchPanel::cancel() {
    delay.stop();
    if (job) {
        job->disconnect(this);
        job->cancel();
        job->deleteLater();
        job = nullptr;
    }
    if (marked)
        marked->editor()->setExtraSelections({});
    marked = nullptr;
    report = {};
    tree->clear();
    rows.clear();
    current = -1;
    pendingStep = 0;
    resumeIndex = -1;
    updateButtons();
}

void SearchPanel::schedule() {
    if (isHidden() || writing)
        return;
    cancel();
    feedback({});
    const auto q = query();
    const bool filtered = !q.include.isEmpty() || !q.exclude.isEmpty() || !q.tags.isEmpty();
    filter->setText(filtered ? tr("Filters •") : tr("Filters"));
    if (q.text.isEmpty() && !filtered) {
        count->setText(tr("Enter text or set a filter"));
        return;
    }
    count->setText(tr("Searching…"));
    delay.start();
}

void SearchPanel::refresh() {
    if (!navigating && !writing && !isHidden())
        schedule();
}

void SearchPanel::noteChanged() {
    if (isHidden() || navigating || writing)
        return;
    if (across->isChecked())
        highlight();
    else
        schedule();
}

void SearchPanel::run() {
    if (isHidden() || writing)
        return;
    delay.stop();
    const auto q = query();
    const auto root = window->root;
    const auto *pane = window->active();
    if (!across->isChecked() && !pane) {
        count->setText("Open a note or search other files");
        return;
    }
    // Wait for normal atomic saves; a background search must never trigger
    // a conflict dialog or silently overwrite an in-flight edit.
    for (const auto *open : std::as_const(window->opened)) {
        if ((across->isChecked() || open == pane) && open->dirty()) {
            count->setText(tr("Waiting for saved edits…"));
            return;
        }
    }
    const QString local = across->isChecked() ? QString() : Vault::relative(root, pane->path());
    job = new QFutureWatcher<Search::Report>(this);
    connect(job, &QFutureWatcherBase::finished, this, [this] {
        report = job->result();
        job->deleteLater();
        job = nullptr;
        render();
        if (resumeIndex >= 0 && !rows.isEmpty()) {
            // A replacement can itself match the pattern. Move past it.
            int i = resumeIndex;
            while (i < report.hits.size() && report.hits.at(i).path == replacedPath &&
                   report.hits.at(i).offset < replacedEnd)
                ++i;
            resumeIndex = -1;
            jump(i < rows.size() ? i : 0, false);
        }
        if (pendingStep) {
            const bool back = pendingStep < 0;
            pendingStep = 0;
            step(back);
        }
    });
    job->setFuture(QtConcurrent::run([root, local, q](QPromise<Search::Report> &promise) {
        if (promise.isCanceled())
            return;
        const auto paths = local.isEmpty() ? Vault::scan(root).notes : QStringList{local};
        auto results = Search::run(root, paths, q, [&] { return promise.isCanceled(); });
        if (!promise.isCanceled())
            promise.addResult(std::move(results));
    }));
}

void SearchPanel::render() {
    if (!report.error.isEmpty()) {
        count->setText("Check the pattern");
        feedback(report.error, true);
        updateButtons();
        return;
    }
    tree->setUpdatesEnabled(false);
    QTreeWidgetItem *group = nullptr;
    QString last;
    int files = 0;
    for (const auto &hit : std::as_const(report.hits)) {
        if (hit.path != last) {
            ++files;
            group = new QTreeWidgetItem(tree);
            group->setIcon(0, Ui::icon("file-text", "@accent", 15));
            group->setText(0, hit.path);
            group->setToolTip(0, hit.path);
            last = hit.path;
        }
        auto *item = group;
        if (hit.length) {
            item = new QTreeWidgetItem(group);
            item->setText(0, hit.snippet);
            item->setData(0, Qt::UserRole + 1, QString::number(hit.line));
            item->setData(0, Qt::UserRole + 2, hit.start);
            item->setData(0, Qt::UserRole + 3, hit.span);
            item->setToolTip(0, tr("Line %1, column %2").arg(hit.line).arg(hit.column + 1));
        } else if (!hit.actualTags.isEmpty()) {
            group->setToolTip(0, hit.path + "\n#" + hit.actualTags.join("  #"));
        }
        item->setData(0, Qt::UserRole, rows.size());
        rows << item;
    }
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
        auto *root = tree->topLevelItem(i);
        if (root->childCount()) {
            root->setText(0, root->text(0) + tr("   ·   %1").arg(root->childCount()));
            root->setExpanded(true);
        }
    }
    tree->setUpdatesEnabled(true);
    const QString notes = files == 1 ? tr("1 file") : tr("%1 files").arg(files);
    count->setText(
        rows.isEmpty() ? tr("No results")
        : term->text().isEmpty()
            ? notes
            : tr("%1 in %2")
                  .arg(rows.size() == 1 ? tr("1 match") : tr("%1 matches").arg(rows.size()), notes));
    if (report.truncated)
        feedback(tr("Result limit reached. Narrow the search to replace all."), true);
    else if (report.skipped)
        feedback(tr("Skipped %1 unreadable or unsupported files.").arg(report.skipped), true);
    highlight();
    updateButtons();
}

void SearchPanel::updateButtons() {
    const bool found = !rows.isEmpty() && !writing && report.error.isEmpty();
    const bool replaceable = found && report.hits.first().length > 0;
    one->setEnabled(replaceable);
    every->setEnabled(replaceable && !report.truncated && !report.skipped);
    previous->setEnabled(found);
    next->setEnabled(found);
    undo->setVisible(!applied.isEmpty());
}

void SearchPanel::step(bool backward) {
    if (isHidden())
        open(across->isChecked(), expand->isChecked());
    if (delay.isActive() || job) {
        pendingStep = backward ? -1 : 1;
        if (delay.isActive())
            run();
        return;
    }
    if (rows.isEmpty())
        return;
    const int n = rows.size();
    jump(current < 0 ? (backward ? n - 1 : 0) : (current + (backward ? -1 : 1) + n) % n, false);
}

void SearchPanel::jump(int index, bool focus) {
    if (index < 0 || index >= rows.size() || writing || window->timeline.recovering())
        return;
    QScopedValueRollback guard(navigating, true);
    const auto hit = report.hits.at(index);
    const auto path = QDir(window->root).filePath(hit.path);
    QPointer<QWidget> oldFocus = QApplication::focusWidget();
    if (!window->active() || window->active()->path() != path)
        window->openNote(path);
    auto *pane = window->active();
    if (!pane || pane->path() != path)
        return;
    if (pane->dirty() || pane->stale()) {
        pane->checkExternal();
        schedule();
        return;
    }
    current = index;
    tree->setCurrentItem(rows.at(index));
    tree->scrollToItem(rows.at(index));
    if (hit.length) {
        if ((hit.offset < pane->start() || hit.offset >= pane->end()) && !pane->load(hit.offset))
            return;
        if (pane->mode() == NotePane::Read)
            pane->setMode(pane->editingMode());
    }
    highlight(index);
    if (focus)
        pane->focusText();
    else if (oldFocus && isAncestorOf(oldFocus))
        oldFocus->setFocus();
}

void SearchPanel::highlight(int index) {
    if (marked)
        marked->editor()->setExtraSelections({});
    marked = window->active();
    if (!marked || marked->dirty() || isHidden() || report.hits.isEmpty() || !report.hits.first().length)
        return;
    // Map sorted on-disk byte offsets to QTextCursor positions in one pass
    // over only the active page. Account for CRLF, BOM and surrogate pairs.
    QFile input(marked->path());
    if (marked->stale() || !input.open(QIODevice::ReadOnly) || !input.seek(marked->start()))
        return;
    const auto data = input.read(marked->end() - marked->start());
    const auto path = Vault::relative(window->root, marked->path());
    auto *editor = marked->editor();
    qsizetype byte = marked->start() == 0 && data.startsWith("\xef\xbb\xbf") ? 3 : 0;
    int position = 0;
    QList<QTextEdit::ExtraSelection> marks;
    for (int i = 0; i < report.hits.size(); ++i) {
        const auto &hit = report.hits.at(i);
        if (hit.path != path || hit.offset < marked->start() || hit.offset >= marked->end())
            continue;
        const auto offset = hit.offset - marked->start();
        if (offset >= data.size() || byte > offset)
            continue;
        while (byte < offset) {
            const auto ch = static_cast<unsigned char>(data.at(byte++));
            if ((ch & 0xc0) == 0x80 || (ch == '\r' && byte < data.size() && data.at(byte) == '\n'))
                continue;
            position += ch >= 0xf0 ? 2 : 1;
        }
        const int end =
            position + qMin(hit.characters, editor->document()->characterCount() - 1 - position);
        if (end <= position)
            continue;
        QTextEdit::ExtraSelection mark;
        mark.cursor = QTextCursor(editor->document());
        mark.cursor.setPosition(position);
        mark.cursor.setPosition(end, QTextCursor::KeepAnchor);
        mark.format.setBackground(i == index ? Ui::colors().accent : Ui::colors().highlight);
        mark.format.setForeground(i == index ? Ui::colors().onAccent : Ui::colors().heading);
        marks << mark;
        if (i == index) {
            editor->setTextCursor(mark.cursor);
            editor->centerCursor();
        }
    }
    editor->setExtraSelections(marks);
}
