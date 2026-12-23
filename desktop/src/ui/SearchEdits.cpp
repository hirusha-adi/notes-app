#include "Colors.h"
#include "SearchPanel.h"
#include "Window.h"
#include "editor/Editor.h"
#include "search/Replace.h"
#include <QApplication>
#include <QContextMenuEvent>
#include <QDir>
#include <QEventLoop>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QSet>
#include <QtConcurrentRun>

void SearchPanel::feedback(const QString &text, bool error) {
    message->setStyleSheet("color: " + (error ? Ui::colors().danger : Ui::colors().muted).name());
    message->setToolTip(text);
    message->setText(text.size() > 150 ? text.left(147) + "…" : text);
    message->setVisible(!text.isEmpty());
}

void SearchPanel::Change::remember(const QHash<QString, NotePane *> &panes) {
    steps.clear();
    for (auto *pane : panes)
        steps.insert(pane->path(), pane->editor()->document()->availableUndoSteps());
}

bool SearchPanel::eventFilter(QObject *object, QEvent *event) {
    if ((event->type() != QEvent::KeyPress && event->type() != QEvent::ContextMenu) || writing ||
        QApplication::activeModalWidget())
        return false;
    if (event->type() == QEvent::ContextMenu) {
        auto *pane = window->active();
        if (!pane || object != pane->editor()->viewport() || (applied.isEmpty() && reverted.isEmpty()))
            return false;
        auto *context = static_cast<QContextMenuEvent *>(event);
        std::unique_ptr<QMenu> menu(pane->editor()->createStandardContextMenu(context->pos()));
        for (auto *action : menu->actions()) {
            const bool redo = action->objectName() == "edit-redo";
            if ((!redo && action->objectName() != "edit-undo") || !useHistory(redo))
                continue;
            // Native Undo would otherwise change only this document, bypassing
            // validation and the other files in the same replacement.
            action->disconnect();
            action->setEnabled(true);
            action->setText(redo ? tr("Redo replacement\tCtrl+Shift+Z")
                                 : tr("Undo replacement\tCtrl+Z"));
            connect(action, &QAction::triggered, this, [this, redo] { undoReplace(redo); });
        }
        menu->exec(context->globalPos());
        return true;
    }
    auto *key = static_cast<QKeyEvent *>(event);
    auto *widget = qobject_cast<QWidget *>(object);
    if (!widget || widget->window() != window)
        return false;
    if (key->key() == Qt::Key_Escape && !isHidden()) {
        dismiss();
        return true;
    }
    if (widget == term && key->modifiers() == Qt::ShiftModifier &&
        (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)) {
        step(true);
        return true;
    }
    // Query fields have their own undo stacks. In a note, undo later typing
    // normally before crossing the last workspace replacement boundary.
    if (qobject_cast<QLineEdit *>(object))
        return false;
    const bool redo =
        key->matches(QKeySequence::Redo) ||
        (key->key() == Qt::Key_Y && key->modifiers() == Qt::ControlModifier) ||
        (key->key() == Qt::Key_Z && key->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier));
    if (!redo && !key->matches(QKeySequence::Undo))
        return false;
    if (!useHistory(redo))
        return false;
    undoReplace(redo);
    return true;
}

bool SearchPanel::useHistory(bool redo) const {
    const auto &history = redo ? reverted : applied;
    if (history.isEmpty())
        return false;
    if (auto *pane = window->active()) {
        auto *doc = pane->editor()->document();
        const auto last = history.constLast().steps.value(pane->path());
        if ((!redo && doc->availableUndoSteps() > last) ||
            (redo && doc->isRedoAvailable() &&
             (!history.constLast().steps.contains(pane->path()) || doc->availableUndoSteps() < last)))
            return false;
    }
    return true;
}

bool SearchPanel::write(const std::shared_ptr<Search::Transaction> &operation, int direction,
                        const QList<Search::Hit> &hits) {
    if (writing)
        return false;
    if (window->timeline.busy()) {
        window->notify(tr("Wait for the workspace history operation to finish and try again."));
        return false;
    }
    QScopedValueRollback guard(writing, true);
    if (!window->flushAll())
        return false;
    const auto root = window->root;
    const auto text = replacement->text();
    const auto action = direction < 0   ? tr("Undoing replacement…")
                        : direction > 0 ? tr("Redoing replacement…")
                                        : tr("Replacing matches…");
    // Keep repainting while the worker verifies and publishes the files, but
    // prevent typing or scheduled backups from racing a pending transaction.
    QProgressDialog progress(action, {}, 0, 0, window);
    progress.setCancelButton(nullptr);
    progress.setMinimumDuration(200);
    progress.setWindowModality(Qt::WindowModal);
    progress.setWindowTitle("Vesper");
    progress.setValue(0);
    QEventLoop loop;
    QFutureWatcher<QString> worker;
    connect(&worker, &QFutureWatcherBase::finished, &loop, &QEventLoop::quit);
    worker.setFuture(QtConcurrent::run([operation, direction, hits, root, text] {
        if (direction < 0)
            return operation->undo();
        if (direction > 0)
            return operation->redo();
        return operation->apply(root, hits, text);
    }));
    loop.exec(QEventLoop::ExcludeUserInputEvents);
    progress.reset();
    const auto error = worker.result();
    if (!error.isEmpty()) {
        if (isHidden())
            window->notify(error);
        else
            feedback(error, true);
        return false;
    }
    const auto paths = operation->paths();
    if (paths.isEmpty()) {
        feedback(tr("The replacement made no changes."));
        return false;
    }
    cancel();
    for (const auto &path : paths) {
        if (auto *pane = window->opened.value(QDir(root).filePath(path)))
            pane->syncReplacement(direction);
    }
    window->commitTimer.start();
    if (window->active())
        window->active()->focusText();
    return true;
}

void SearchPanel::replace(bool all) {
    if (writing || rows.isEmpty() || !(all ? every : one)->isEnabled())
        return;
    const auto hits = all ? report.hits : QList<Search::Hit>{report.hits.at(qMax(0, current))};
    QSet<QString> files;
    for (const auto &hit : hits)
        files.insert(hit.path);
    if (files.size() > 1) {
        QMessageBox question(QMessageBox::Question, tr("Replace across files"),
                             tr("Replace %1 matches in %2 files?").arg(hits.size()).arg(files.size()),
                             QMessageBox::Cancel, window);
        question.setInformativeText(
            tr("This saves each affected note. Ctrl+Z undoes the whole replacement."));
        auto *accept = question.addButton(tr("Replace all"), QMessageBox::AcceptRole);
        question.setDefaultButton(QMessageBox::Cancel);
        question.exec();
        if (question.clickedButton() != accept)
            return;
    }
    const int selected = qMax(0, current);
    Change action{std::make_shared<Search::Transaction>(), {}};
    if (!write(action.transaction, 0, hits))
        return;
    action.remember(window->opened);
    applied.append(action);
    if (applied.size() > 20)
        applied.removeFirst();
    reverted.clear();
    refresh();
    if (!all) {
        resumeIndex = selected;
        replacedPath = hits.first().path;
        replacedEnd = hits.first().offset + replacement->text().toUtf8().size();
    }
    feedback(hits.size() == 1 ? tr("Replaced 1 match.") : tr("Replaced %1 matches.").arg(hits.size()));
}

void SearchPanel::undoReplace(bool redo) {
    auto &from = redo ? reverted : applied;
    auto &to = redo ? applied : reverted;
    if (from.isEmpty() || writing)
        return;
    auto action = from.constLast();
    if (!write(action.transaction, redo ? 1 : -1))
        return;
    from.removeLast();
    action.remember(window->opened);
    to.append(action);
    refresh();
    feedback(redo ? tr("Replacement redone.") : tr("Replacement undone."));
}
