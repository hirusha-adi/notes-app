#include "Editor.h"
#include "MarkdownLayout.h"

#include <QKeyEvent>
#include <QRegularExpression>

namespace {
const QRegularExpression listPrefix(R"(^(\s*)([-+*>]|(\d+)[.)])(\s+)(?:\[([ Xx])\]\s+)?)");
}

void Editor::toggleMarkup(const QString &delimiter) {
    auto cursor = textCursor();
    const int start = cursor.selectionStart();
    const int end = cursor.selectionEnd();
    const int size = delimiter.size();
    auto slice = [this](int from, int to) {
        QTextCursor c(document());
        c.setPosition(from);
        c.setPosition(to, QTextCursor::KeepAnchor);
        return c.selectedText();
    };
    const bool remove = start >= size && end + size < document()->characterCount() &&
                        slice(start - size, start) == delimiter && slice(end, end + size) == delimiter;
    cursor.beginEditBlock();
    cursor.setPosition(end);
    if (remove) {
        cursor.setPosition(end + size, QTextCursor::KeepAnchor);
        cursor.removeSelectedText();
        cursor.setPosition(start - size);
        cursor.setPosition(start, QTextCursor::KeepAnchor);
        cursor.removeSelectedText();
    } else {
        cursor.insertText(delimiter);
        cursor.setPosition(start);
        cursor.insertText(delimiter);
    }
    cursor.endEditBlock();
    cursor.setPosition(start + (remove ? -size : size));
    cursor.setPosition(end + (remove ? -size : size), QTextCursor::KeepAnchor);
    setTextCursor(cursor);
}

void Editor::toggleTask(QTextBlock block) {
    if (!block.isValid())
        return;
    auto match = listPrefix.match(block.text());
    QTextCursor cursor(block);
    if (match.capturedStart(5) >= 0) {
        cursor.setPosition(block.position() + match.capturedStart(5));
        cursor.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor);
        cursor.insertText(match.capturedView(5) == u" " ? "x" : " ");
    } else if (match.hasMatch() && match.capturedView(2) != u">") {
        cursor.setPosition(block.position() + match.capturedLength());
        cursor.insertText("[ ] ");
    } else {
        cursor.insertText("- [ ] ");
    }
}

bool Editor::continueList() {
    auto cursor = textCursor();
    if (cursor.hasSelection())
        return false;
    auto block = cursor.block();
    blockBoundingRect(block);
    if (const auto *data = MarkdownLayout::data(block); data && (data->code || data->fence))
        return false;
    const auto text = block.text();
    auto match = listPrefix.match(text);
    if (!match.hasMatch() || cursor.positionInBlock() < match.capturedLength())
        return false;
    if (text.size() == match.capturedLength()) {
        cursor.movePosition(QTextCursor::StartOfBlock, QTextCursor::KeepAnchor);
        cursor.removeSelectedText();
    } else {
        QString marker = match.captured(2);
        if (match.capturedStart(3) >= 0 && match.capturedLength(3) <= 9)
            marker = QString::number(match.captured(3).toInt() + 1) + marker.back();
        QString prefix = match.captured(1) + marker + ' ';
        if (match.capturedStart(5) >= 0)
            prefix += "[ ] ";
        cursor.insertText('\n' + prefix);
    }
    setTextCursor(cursor);
    return true;
}

void Editor::indentBlocks(bool outdent) {
    auto cursor = textCursor();
    auto first = document()->findBlock(cursor.selectionStart());
    auto last = document()->findBlock(qMax(cursor.selectionStart(), cursor.selectionEnd() - 1));
    QTextCursor edit(first);
    edit.beginEditBlock();
    for (auto line = first; line.isValid(); line = line.next()) {
        edit.setPosition(line.position());
        if (outdent) {
            const auto text = line.text();
            int n = 0;
            while (n < preferences.tabWidth && n < text.size() && text.at(n) == ' ')
                ++n;
            if (!n && text.startsWith('\t'))
                ++n;
            edit.setPosition(line.position() + n, QTextCursor::KeepAnchor);
            edit.removeSelectedText();
        } else {
            edit.insertText(QString(preferences.tabWidth, ' '));
        }
        if (line == last)
            break;
    }
    edit.endEditBlock();
    if (cursor.hasSelection()) {
        cursor.setPosition(first.position());
        cursor.setPosition(last.position() + last.length() - 1, QTextCursor::KeepAnchor);
    }
    setTextCursor(cursor);
}

void Editor::keyPressEvent(QKeyEvent *event) {
    if (isReadOnly())
        return QPlainTextEdit::keyPressEvent(event);
    const auto key = event->key();
    const auto modifiers = event->modifiers();
    if (!selectedImage.isNull() && modifiers == Qt::NoModifier) {
        const auto block = selectedImage.block();
        selectedImage = {};
        drag = {};
        viewport()->update();
        if (key == Qt::Key_Escape)
            return;
        if ((key == Qt::Key_Delete || key == Qt::Key_Backspace) && Images::parse(block.text())) {
            QTextCursor cursor(block);
            cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
            cursor.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor);
            cursor.removeSelectedText();
            setTextCursor(cursor);
            return;
        }
    }

    if (modifiers == Qt::ControlModifier) {
        switch (key) {
        case Qt::Key_C:
        case Qt::Key_X:
            if (!textCursor().hasSelection() && selectedImage.isNull())
                return copyLine(key == Qt::Key_X);
            break;
        case Qt::Key_B:
            return toggleMarkup("**");
        case Qt::Key_I:
            return toggleMarkup("*");
        case Qt::Key_K: {
            auto cursor = textCursor();
            auto label = cursor.selectedText();
            if (label.isEmpty())
                label = tr("link");
            cursor.insertText('[' + label + "]()");
            cursor.movePosition(QTextCursor::PreviousCharacter);
            setTextCursor(cursor);
            return;
        }
        case Qt::Key_Enter:
        case Qt::Key_Return:
            return toggleTask(textCursor().block());
        }
    }
    if (modifiers == (Qt::ControlModifier | Qt::ShiftModifier) && key == Qt::Key_X)
        return toggleMarkup("~~");
    const bool smartLists = editingMode() != EditingMode::MarkdownOnly;
    if (smartLists && preferences.continueLists && modifiers == Qt::NoModifier &&
        (key == Qt::Key_Enter || key == Qt::Key_Return) && continueList())
        return;
    if (key == Qt::Key_Backtab || (key == Qt::Key_Tab && modifiers == Qt::ShiftModifier))
        return indentBlocks(true);
    if (key == Qt::Key_Tab && modifiers == Qt::NoModifier &&
        (textCursor().hasSelection() ||
         (smartLists && listPrefix.match(textCursor().block().text()).hasMatch())))
        return indentBlocks(false);
    QPlainTextEdit::keyPressEvent(event);
}
