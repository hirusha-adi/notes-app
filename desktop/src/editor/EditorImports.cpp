#include "Editor.h"
#include "app/Diagnostics.h"

#include <QDropEvent>
#include <QMimeData>
#include <QtConcurrentRun>

namespace {
QStringList localPaths(const QMimeData *data) {
    QStringList paths;
    for (const auto &url : data->urls()) {
        if (url.isLocalFile())
            paths.append(url.toLocalFile());
    }
    return paths;
}

bool isImage(const QMimeData *data) { return data->hasImage() || !localPaths(data).isEmpty(); }
} // namespace

void Editor::insertImageFile(const QString &path) {
    if (!path.isEmpty())
        startImport({path});
}

bool Editor::canInsertFromMimeData(const QMimeData *data) const {
    return !isReadOnly() && (isImage(data) || QPlainTextEdit::canInsertFromMimeData(data));
}

void Editor::insertFromMimeData(const QMimeData *data) {
    const auto paths = localPaths(data);
    if (!paths.isEmpty())
        startImport(paths);
    else if (data->hasImage())
        startImport({}, qvariant_cast<QImage>(data->imageData()));
    else {
        if (data->hasText())
            adjustWordWrap(data->text(), false);
        QPlainTextEdit::insertFromMimeData(data);
    }
}

void Editor::dragEnterEvent(QDragEnterEvent *event) {
    if (!isReadOnly() && isImage(event->mimeData())) {
        event->setDropAction(Qt::CopyAction);
        event->accept();
        return;
    }
    QPlainTextEdit::dragEnterEvent(event);
}

void Editor::dragMoveEvent(QDragMoveEvent *event) {
    if (!isReadOnly() && isImage(event->mimeData())) {
        event->setDropAction(Qt::CopyAction);
        event->accept();
        return;
    }
    QPlainTextEdit::dragMoveEvent(event);
}

void Editor::dropEvent(QDropEvent *event) {
    if (!isReadOnly() && isImage(event->mimeData())) {
        setTextCursor(cursorForPosition(event->position().toPoint()));
        insertFromMimeData(event->mimeData());
        event->setDropAction(Qt::CopyAction);
        event->accept();
        return;
    }
    QPlainTextEdit::dropEvent(event);
}

void Editor::startImport(QStringList paths, QImage image) {
    if (isReadOnly())
        return;
    if (root.isEmpty() || note.isEmpty()) {
        emit errorOccurred(tr("Open or create a note before adding an image."));
        return;
    }

    auto cursor = textCursor();
    cursor.setKeepPositionOnInsert(true);
    auto *watcher = new QFutureWatcher<QList<Images::Result>>(this);
    imports.enqueue({watcher, cursor, cursor.selectedText()});
    connect(watcher, &QFutureWatcherBase::finished, this, &Editor::applyImports);
    watcher->setFuture(QtConcurrent::run([root = root, note = note, paths, image] {
        QList<Images::Result> results;
        if (paths.isEmpty())
            results.append(Images::importImage(root, note, image));
        for (const auto &path : paths)
            results.append(Images::importFile(root, note, path));
        return results;
    }));
}

void Editor::finishImports() {
    while (!imports.isEmpty()) {
        imports.head().watcher->waitForFinished();
        applyImports();
    }
}

void Editor::applyImports() {
    // Preserve paste order even if a later (smaller) file finishes first.
    while (!imports.isEmpty() && imports.head().watcher->future().isFinished()) {
        auto [watcher, cursor, selected] = imports.dequeue();
        const auto results = watcher->result();
        watcher->deleteLater();
        QStringList references, errors;
        for (const auto &result : results) {
            if (!result.error.isEmpty())
                errors.append(result.error);
            else
                references.append(result.markdown);
        }
        Diagnostics::log("Image import", references.size(), "succeeded,", errors.size(), "failed");
        if (!references.isEmpty()) {
            // A tracked QTextCursor follows edits while hashing. Never replace a
            // selection that has been changed since the user invoked Paste.
            if (cursor.selectedText() != selected)
                cursor.clearSelection();
            const bool follow = cursor == textCursor();
            cursor.setKeepPositionOnInsert(false);
            cursor.beginEditBlock();
            cursor.removeSelectedText();
            const int start = cursor.position();
            QString body = references.join('\n') + '\n';
            if (cursor.positionInBlock())
                body.prepend('\n');
            cursor.insertText(body);
            cursor.endEditBlock();
            // Later pastes at the same caret belong after this one but still
            // before anything typed while the background jobs were running.
            for (auto &later : imports) {
                if (later.selected.isEmpty() && later.cursor.position() == start)
                    later.cursor.setPosition(cursor.position());
            }
            if (follow)
                setTextCursor(cursor);
            ensureCursorVisible();
        }
        if (!errors.isEmpty())
            emit errorOccurred(errors.join('\n'));
    }
}
