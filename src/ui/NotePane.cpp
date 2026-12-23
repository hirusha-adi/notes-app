#include "NotePane.h"
#include "Theme.h"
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

QString NotePane::markdown() const {
    return edit->document()->toRawText().replace(QChar::ParagraphSeparator, '\n');
}

void NotePane::schedule() {
    if (loading || !valid)
        return;
    ++revision;
    modified = true;
    debounce.start(file.paged() ? 1800 : 650);
    emit changed();
}

bool NotePane::dirty() const { return modified || writer || edit->hasPendingImports(); }
bool NotePane::safeToEvict() const { return !dirty() && failure.isEmpty(); }

void NotePane::showError(const QString &message) {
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

void NotePane::apply(const NoteFile &fresh) {
    loading = true;
    file = fresh;
    edit->setPlainText(file.text);
    edit->setReadOnly(false);
    modified = false;
    valid = true;
    loading = false;
    if (mode() == Read)
        read->render(root, file.path, file.text);
    updateNavigation();
    showError({});
    emit contentSettled();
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

void NotePane::save() {
    if (writer || !modified || !failure.isEmpty() || !valid)
        return;
    written = revision;
    writer = new QFutureWatcher<NoteFile>(this);
    connect(writer, &QFutureWatcherBase::finished, this, &NotePane::saved);
    writer->setFuture(
        QtConcurrent::run([snapshot = file, text = markdown()] { return snapshot.save(text); }));
    emit changed();
}

void NotePane::saved() {
    const auto result = writer->result();
    writer->disconnect(this);
    writer->deleteLater();
    writer = nullptr;
    if (!result.error.isEmpty()) {
        showError(result.error + tr("  Press Ctrl+S to resolve."));
        return;
    }
    file = result;
    updateNavigation();
    modified = written != revision;
    if (modified && !debounce.isActive())
        debounce.start(300);
    emit changed();
}

bool NotePane::flush() {
    edit->finishImports();
    if (writer)
        saved(); // result() joins an outstanding write.
    if (!modified)
        return true;
    debounce.stop();
    if (failure.isEmpty()) {
        save();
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
        auto result = file.save(markdown(), true);
        if (!result.error.isEmpty()) {
            showError(result.error);
            return false;
        }
        file = result;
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

void NotePane::navigate(bool forward) {
    if (!valid || (forward ? file.end >= file.size : file.start == 0) || !flush())
        return;
    const auto target = file.adjacent(forward);
    if (!target.error.isEmpty()) {
        showError(target.error);
        return;
    }
    apply(target);
    focusText();
}

NotePane::Mode NotePane::mode() const {
    return pages->currentWidget() == read ? Read : edit->livePreview() ? Live : Source;
}

void NotePane::setMode(Mode mode) {
    if (this->mode() == mode)
        return;
    if (mode == Read) {
        edit->finishImports();
        read->render(root, file.path, markdown());
        pages->setCurrentWidget(read);
        auto *s = edit->verticalScrollBar();
        if (s->maximum() > 0)
            read->verticalScrollBar()->setValue(
                qRound(double(s->value()) / s->maximum() * read->verticalScrollBar()->maximum()));
    } else {
        edit->setLivePreview(mode == Live);
        pages->setCurrentWidget(edit);
        read->clear();
    }
    focusText();
    emit changed();
}

void NotePane::focusText() { pages->currentWidget()->setFocus(); }

void NotePane::goToOffset(qint64 offset, const QString &term) {
    if (term.isEmpty())
        return;
    if ((offset < file.start || offset >= file.end) && (!flush() || !load(offset)))
        return;
    if (mode() == Read)
        setMode(Live);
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

bool NotePane::find(const QString &term, bool backward) {
    if (term.isEmpty())
        return true;
    auto inView = [&](auto *view) {
        auto flags = backward ? QTextDocument::FindBackward : QTextDocument::FindFlags{};
        auto cursor = view->textCursor();
        auto match = view->document()->find(term, cursor, flags);
        if (match.isNull()) {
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
