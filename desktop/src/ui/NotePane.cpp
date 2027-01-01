#include "NotePane.h"
#include "Theme.h"
#include "app/Diagnostics.h"
#include "editor/Editor.h"
#include "reader/Reader.h"
#include "workspace/Vault.h"
#include <QBoxLayout>
#include <QFileDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollBar>
#include <QSlider>
#include <QStackedWidget>
#include <QTextBlock>
#include <QtConcurrentRun>

NotePane::NotePane(QString workspace, QString path, QWidget *parent)
    : QWidget(parent), root(std::move(workspace)) {
    file.path = std::move(path);
    setObjectName("paper");
    auto *col = new QVBoxLayout(this);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(0);
    warning = new QLabel;
    warning->setTextFormat(Qt::PlainText);
    warning->setObjectName("warning");
    warning->setWordWrap(true);
    col->addWidget(warning);
    warning->hide();

    pages = new QStackedWidget;
    edit = new Editor;
    read = new Reader;
    pages->addWidget(edit);
    pages->addWidget(read);
    col->addWidget(pages, 1);
    edit->setContext(root, file.path);
    edit->setReadOnly(true);
    navigation = new QWidget;
    auto *bar = new QHBoxLayout(navigation);
    bar->setContentsMargins(8, 1, 8, 1);
    range = new QLabel;
    range->setObjectName("muted");
    prev = Ui::button("arrow-left", "Previous section  Ctrl+Alt+Left", 16);
    next = Ui::button("arrow-right", "Next section  Ctrl+Alt+Right", 16);
    bar->addStretch();
    bar->addWidget(prev);
    position = new QSlider(Qt::Horizontal);
    position->setObjectName("position");
    position->setRange(0, 10000);
    position->setPageStep(500);
    position->setTracking(false);
    position->setMaximumWidth(235);
    position->setToolTip("Jump to a position in this note");
    position->setAccessibleName("Position in note");
    connect(position, &QSlider::valueChanged, this, [this](int value) {
        if (!flush()) {
            updateNavigation();
            return;
        }
        const auto offset = qRound64(file.size * (value / 10000.0));
        if (!load(offset))
            updateNavigation();
        else
            focusText();
    });
    bar->addWidget(position, 1);
    bar->addWidget(range);
    bar->addWidget(next);
    bar->addStretch();
    col->addWidget(navigation);
    navigation->hide();
    debounce.setSingleShot(true);
    connect(prev, &QToolButton::clicked, this, [this] { navigate(false); });
    connect(next, &QToolButton::clicked, this, [this] { navigate(true); });
    connect(&debounce, &QTimer::timeout, this, [this] {
        emit contentSettled();
        save();
    });
    connect(edit, &Editor::errorOccurred, this, &NotePane::errorOccurred);
    connect(edit, &Editor::linkActivated, this, &NotePane::linkActivated);
    connect(read, &Reader::linkActivated, this, &NotePane::linkActivated);
    connect(edit, &QPlainTextEdit::textChanged, this, &NotePane::schedule);
    setFocusProxy(edit);
}

NotePane::~NotePane() {
    cancelLineCount();
    if (searcher)
        searcher->cancel();
}

QString NotePane::markdown() const {
    return edit->document()->toRawText().replace(QChar::ParagraphSeparator, '\n');
}

void NotePane::applyPreferences(const QVariantMap &settings, int zoomPercent) {
    saveDelay = qBound(300, settings.value("autosaveMs", 650).toInt(), 10000);
    edit->applyPreferences(settings, zoomPercent);
    read->applyPreferences(settings, zoomPercent);
}

void NotePane::schedule() {
    if (loading || !valid)
        return;
    cancelSearch();
    ++revision;
    modified = true;
    debounce.start(file.paged() ? qMax(1800, saveDelay) : saveDelay);
    emit changed();
}

bool NotePane::dirty() const { return modified || writer || edit->hasPendingImports(); }
bool NotePane::safeToEvict() const { return !dirty() && failure.isEmpty(); }

void NotePane::showError(const QString &message) {
    if (!message.isEmpty())
        Diagnostics::log("Note error", file.path, message);
    failure = message;
    warning->setText(message);
    warning->setVisible(!message.isEmpty());
    emit changed();
}

bool NotePane::load(qint64 offset) {
    auto fresh = NoteFile::load(file.path, offset);
    if (!fresh.error.isEmpty()) {
        showError(fresh.error);
        return false;
    }
    apply(fresh);
    return true;
}

void NotePane::apply(const NoteFile &fresh, qint64 firstLine) {
    cancelSearch();
    loading = true;
    file = fresh;
    sectionLine = file.start ? firstLine : 1;
    Diagnostics::log("Loaded note", file.path, "offset", file.start, "bytes", file.end - file.start,
                     "total", file.size);
    edit->setPlainText(file.text, {file.startsMidLine, file.end < file.size});
    edit->setReadOnly(false);
    modified = false;
    checkpointPending = false;
    valid = true;
    updateFirstLine();
    loading = false;
    if (mode() == Read)
        read->render(root, file.path, file.text);
    updateNavigation();
    showError({});
    emit contentSettled();
}

void NotePane::cancelLineCount() {
    if (!lineCounter)
        return;
    lineCounter->disconnect(this);
    lineCounter->cancel();
    lineCounter->deleteLater();
    lineCounter = nullptr;
}

void NotePane::updateFirstLine() {
    cancelLineCount();
    if (!valid || mode() != MarkdownOnly)
        return;
    edit->setFirstLineNumber(sectionLine);
    if (sectionLine || writer)
        return;

    // A jump into a later section has no known line offset. Keep the gutter
    // blank while the worker reads the prefix of this exact file snapshot.
    lineCounter = new QFutureWatcher<qint64>(this);
    connect(lineCounter, &QFutureWatcherBase::finished, this, [this] {
        const auto number = lineCounter->result();
        lineCounter->deleteLater();
        lineCounter = nullptr;
        if (number && !file.changedOnDisk()) {
            sectionLine = number;
            edit->setFirstLineNumber(number);
        }
    });
    lineCounter->setFuture(QtConcurrent::run([snapshot = file](QPromise<qint64> &result) {
        result.addResult(snapshot.firstLineNumber([&result] { return result.isCanceled(); }));
    }));
}

void NotePane::updateNavigation() {
    QSignalBlocker guard(position);
    position->setValue(
        file.size ? (file.end == file.size ? 10000 : qRound(10000. * file.start / file.size)) : 0);
    navigation->setVisible(file.paged());
    prev->setEnabled(file.start > 0);
    next->setEnabled(file.end < file.size);
    range->setText(tr("%1 – %2 of %3")
                       .arg(QLocale().formattedDataSize(file.start),
                            QLocale().formattedDataSize(file.end),
                            QLocale().formattedDataSize(file.size)));
}

void NotePane::checkExternal() {
    if (writer || edit->hasPendingImports() || !failure.isEmpty() || !valid || !file.changedOnDisk())
        return;
    if (modified) {
        showError(tr("This file changed on disk. Your edits are still here. Press Ctrl+S to resolve."));
        return;
    }
    if (!QFileInfo::exists(file.path)) {
        showError(
            tr("The file has been moved or deleted. Save your edits to another file with Ctrl+S."));
        modified = true;
        return;
    }
    const int pos = edit->textCursor().position(), scroll = edit->verticalScrollBar()->value();
    if (load(file.start)) {
        auto c = edit->textCursor();
        c.setPosition(qMin(pos, edit->document()->characterCount() - 1));
        edit->setTextCursor(c);
        edit->verticalScrollBar()->setValue(scroll);
    }
}

void NotePane::save(bool checkpoint) {
    if (writer || !modified || !failure.isEmpty() || !valid)
        return;
    // A save replaces the file. Stop any outstanding read of the old
    // snapshot, keeping known offsets since edits only affect this section.
    cancelLineCount();
    written = revision;
    checkpoint = checkpoint || checkpointPending;
    checkpointPending = false;
    writer = new QFutureWatcher<NoteFile>(this);
    connect(writer, &QFutureWatcherBase::finished, this, &NotePane::saved);
    writer->setFuture(QtConcurrent::run([snapshot = file, text = markdown(), root = root, checkpoint] {
        return snapshot.save(text, false, root, checkpoint);
    }));
    emit changed();
}

void NotePane::saved() {
    const auto result = writer->result();
    writer->disconnect(this);
    writer->deleteLater();
    writer = nullptr;
    if (!result.error.isEmpty()) {
        showError(result.error + tr("  Press Ctrl+S to resolve."));
        updateFirstLine();
        return;
    }
    file = result;
    emit savedToDisk();
    Diagnostics::log("Saved note", file.path, file.size, "bytes");
    updateNavigation();
    updateFirstLine();
    modified = written != revision;
    if (modified && !debounce.isActive())
        debounce.start(300);
    emit changed();
}

bool NotePane::flush(bool checkpoint) {
    edit->finishImports();
    if (writer)
        saved(); // result() joins an outstanding write.
    if (!modified)
        return true;
    debounce.stop();
    if (failure.isEmpty()) {
        save(checkpoint);
        if (writer)
            saved();
    }
    if (!modified) {
        emit contentSettled();
        return true;
    }

    QMessageBox dialog(QMessageBox::Warning, tr("Unsaved changes"),
                       Vault::title(file.path) + "\n" + failure, QMessageBox::Cancel, this);
    auto *copy = dialog.addButton(file.paged() ? tr("Save section as…") : tr("Save as…"),
                                  QMessageBox::ActionRole);
    auto *discard = dialog.addButton(tr("Discard edits"), QMessageBox::DestructiveRole);
    auto *overwrite =
        file.paged() ? nullptr : dialog.addButton(tr("Overwrite"), QMessageBox::AcceptRole);
    dialog.setDefaultButton(QMessageBox::Cancel);
    dialog.exec();
    if (dialog.clickedButton() == discard) {
        modified = false;
        valid = false;
        edit->setReadOnly(true);
        load(file.start);
        return true;
    }
    if (overwrite && dialog.clickedButton() == overwrite) {
        auto result = file.save(markdown(), true, root);
        if (!result.error.isEmpty()) {
            showError(result.error);
            return false;
        }
        file = result;
        Diagnostics::log("Overwrote note", file.path, file.size, "bytes");
        modified = false;
        showError({});
        return true;
    }
    if (dialog.clickedButton() == copy) {
        const auto path = QFileDialog::getSaveFileName(this, tr("Save a copy"), file.path + ".copy.md",
                                                       tr("Markdown (*.md)"));
        if (path.isEmpty() || QFileInfo(path) == QFileInfo(file.path))
            return false;
        QSaveFile out(path);
        const auto bytes = markdown().toUtf8();
        if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size() || !out.commit()) {
            showError(out.errorString());
            return false;
        }
        Diagnostics::log("Saved copy", path, bytes.size(), "bytes");
        modified = false;
        valid = false;
        edit->setReadOnly(true);
        load(file.start);
        return true;
    }
    return false;
}

void NotePane::reload() {
    if (flush())
        load(file.start);
}

// Mirror a verified disk transaction in a single editor undo block. Keep
// ordinary edits made before the replacement, including their undo history.
// A page change or a reopened tab may have no corresponding native block.
void NotePane::syncReplacement(int direction) {
    const auto fresh = NoteFile::load(file.path, file.start);
    if (!fresh.error.isEmpty()) {
        showError(fresh.error);
        return;
    }
    if (!valid || file.paged() || fresh.paged() || edit->isReadOnly()) {
        apply(fresh);
        return;
    }
    loading = true;
    const int pos = edit->textCursor().position();
    const int scroll = edit->verticalScrollBar()->value();
    if (direction < 0 && edit->document()->isUndoAvailable()) {
        edit->undo();
    } else if (direction > 0 && edit->document()->isRedoAvailable()) {
        edit->redo();
    } else if (!direction) {
        QTextCursor cursor(edit->document());
        cursor.beginEditBlock();
        cursor.select(QTextCursor::Document);
        cursor.insertText(fresh.text);
        cursor.endEditBlock();
    }
    loading = false;
    if (markdown() != fresh.text) {
        apply(fresh);
        return;
    }
    file = fresh;
    if (mode() == Read)
        read->render(root, file.path, file.text);
    auto cursor = edit->textCursor();
    cursor.setPosition(qMin(pos, edit->document()->characterCount() - 1));
    edit->setTextCursor(cursor);
    edit->verticalScrollBar()->setValue(scroll);
    updateNavigation();
    showError({});
    emit contentSettled();
}

void NotePane::navigate(bool forward) {
    if (!valid || (forward ? file.end >= file.size : file.start == 0) || !flush())
        return;
    const auto target = file.adjacent(forward);
    if (!target.error.isEmpty()) {
        showError(target.error);
        return;
    }
    // Count delimiters, not blocks. The last visual block can be empty
    // after a newline or continue on another page for an extremely long line.
    qint64 firstLine = 0;
    if (mode() == MarkdownOnly && sectionLine)
        firstLine =
            forward ? sectionLine + file.text.count('\n') : sectionLine - target.text.count('\n');
    apply(target, firstLine);
    focusText();
}

NotePane::Mode NotePane::mode() const { return pages->currentWidget() == read ? Read : editingMode(); }

NotePane::Mode NotePane::editingMode() const {
    if (edit->editingMode() == EditingMode::MarkdownOnly)
        return MarkdownOnly;
    return edit->livePreview() ? Live : Source;
}

void NotePane::setMode(Mode mode) {
    if (this->mode() == mode)
        return;
    cancelSearch();
    if (mode == Read) {
        edit->finishImports();
        read->render(root, file.path, markdown());
        pages->setCurrentWidget(read);
        auto *s = edit->verticalScrollBar();
        if (s->maximum() > 0)
            read->verticalScrollBar()->setValue(
                qRound(double(s->value()) / s->maximum() * read->verticalScrollBar()->maximum()));
    } else {
        edit->setEditingMode(mode == MarkdownOnly ? EditingMode::MarkdownOnly
                             : mode == Source     ? EditingMode::Source
                                                  : EditingMode::Live);
        pages->setCurrentWidget(edit);
        read->clear();
    }
    updateFirstLine();
    focusText();
    emit modeChanged();
}

void NotePane::setWordWrap(bool enabled) {
    const auto mode = enabled ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap;
    if (edit->lineWrapMode() == mode)
        return;

    // Qt scrolls to the caret on reflow, even if the user has scrolled away.
    const auto first = edit->cursorForPosition({0, 0}).block();
    const bool caretVisible = edit->viewport()->rect().intersects(edit->cursorRect());
    edit->setLineWrapMode(mode);
    edit->setHorizontalScrollBarPolicy(enabled ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAsNeeded);
    if (caretVisible)
        edit->ensureCursorVisible();
    else {
        edit->verticalScrollBar()->setValue(first.firstLineNumber());
        edit->horizontalScrollBar()->setValue(0);
    }

    const auto anchor = read->cursorForPosition({0, 0});
    const int top = read->cursorRect(anchor).top();
    read->setLineWrapMode(enabled ? QTextEdit::WidgetWidth : QTextEdit::NoWrap);
    auto *scroll = read->verticalScrollBar();
    scroll->setValue(scroll->value() + read->cursorRect(anchor).top() - top);
}

void NotePane::focusText() { pages->currentWidget()->setFocus(); }

void NotePane::goToOffset(qint64 offset, const QString &term) {
    if (term.isEmpty())
        return;
    if ((offset < file.start || offset >= file.end) && (!flush() || !load(offset)))
        return;
    if (mode() == Read)
        setMode(editingMode());
    edit->moveCursor(QTextCursor::Start);
    find(term);
}

void NotePane::goToLine(int line, QString title) {
    if (mode() == Read) {
        read->moveCursor(QTextCursor::Start);
        read->find(title);
    } else {
        const auto block = edit->document()->findBlockByNumber(line);
        if (block.isValid())
            edit->setTextCursor(QTextCursor(block));
        edit->centerCursor();
    }
    focusText();
}

void NotePane::cancelSearch() {
    if (!searcher)
        return;
    searcher->disconnect(this);
    searcher->cancel();
    searcher->deleteLater();
    searcher = nullptr;
    emit findStatus({});
}

void NotePane::findNext(const QString &term, bool backward) {
    cancelSearch();
    if (find(term, backward, !file.paged())) {
        emit findStatus({});
        return;
    }
    if (!file.paged()) {
        emit findStatus(tr("No match"));
        return;
    }
    if (!flush())
        return;
    emit findStatus(tr("Searching…"));
    searcher = new QFutureWatcher<NoteFile>(this);
    connect(searcher, &QFutureWatcherBase::finished, this, [this, term, backward] {
        const auto match = searcher->result();
        searcher->deleteLater();
        searcher = nullptr;
        if (edit->hasPendingImports()) {
            emit findStatus({});
            return;
        }
        if (!match.error.isEmpty() || file.changedOnDisk()) {
            emit findStatus(tr("Check file"));
            return;
        }
        if (!match.path.isEmpty()) {
            apply(match);
            if (backward) {
                if (mode() == Read)
                    read->moveCursor(QTextCursor::End);
                else
                    edit->moveCursor(QTextCursor::End);
            }
        }
        emit findStatus(find(term, backward) ? QString() : tr("No match"));
    });
    // Inspect other pages in the worker, wrapping once. A new search, edit,
    // navigation or tab change cancels the job before it can replace the view.
    searcher->setFuture(QtConcurrent::run([first = file, term, backward](QPromise<NoteFile> &result) {
        auto cursor = backward ? first.start : first.end;
        bool wrapped = false;
        while (!result.isCanceled()) {
            if ((backward && cursor == 0) || (!backward && cursor == first.size)) {
                if (wrapped)
                    break;
                wrapped = true;
                cursor = backward ? first.size : 0;
            }
            if (wrapped && (backward ? cursor <= first.end : cursor >= first.start))
                break;
            const auto page = NoteFile::load(first.path, backward ? cursor - 1 : cursor);
            if (!page.error.isEmpty() || page.text.contains(term, Qt::CaseInsensitive)) {
                result.addResult(page);
                return;
            }
            const auto next = backward ? page.start : page.end;
            if (next == cursor || page.size != first.size)
                break;
            cursor = next;
        }
        result.addResult(NoteFile{});
    }));
}

bool NotePane::find(const QString &term, bool backward, bool wrap) {
    if (term.isEmpty())
        return true;
    auto inView = [&](auto *view) {
        auto flags = backward ? QTextDocument::FindBackward : QTextDocument::FindFlags{};
        auto cursor = view->textCursor();
        auto match = view->document()->find(term, cursor, flags);
        if (wrap && match.isNull()) {
            cursor.movePosition(backward ? QTextCursor::End : QTextCursor::Start);
            match = view->document()->find(term, cursor, flags);
        }
        if (match.isNull())
            return false;
        view->setTextCursor(match);
        view->ensureCursorVisible();
        return true;
    };
    return mode() == Read ? inView(read) : inView(edit);
}

QString NotePane::status() const {
    if (!failure.isEmpty())
        return tr("Check file");
    if (writer)
        return tr("Saving…");
    if (modified)
        return tr("Unsaved");
    return {};
}

QString NotePane::statistics() const {
    const QString content = markdown();
    int words = 0;
    bool space = true;
    for (const auto c : content) {
        if (space && !c.isSpace())
            ++words;
        space = c.isSpace();
    }
    return tr("%1%2 words    %3 characters")
        .arg(file.paged() ? tr("Section   ") : QString(), QLocale().toString(words),
             QLocale().toString(content.size()));
}
