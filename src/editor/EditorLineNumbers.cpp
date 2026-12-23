#include "Editor.h"

#include <QPainter>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextLayout>

class Editor::LineNumbers final : public QWidget {
  public:
    explicit LineNumbers(Editor *editor) : QWidget(editor), editor(editor) {
        setObjectName("lineNumbers");
        setAccessibleName(tr("Line numbers"));
        setAttribute(Qt::WA_OpaquePaintEvent);
        connect(editor, &QPlainTextEdit::updateRequest, this, qOverload<>(&QWidget::update));
        connect(editor, &QPlainTextEdit::cursorPositionChanged, this, qOverload<>(&QWidget::update));
        connect(editor, &QPlainTextEdit::blockCountChanged, editor, &Editor::updateMargins);
    }

    int requiredWidth() const {
        const auto last = editor->firstNumber + editor->blockCount() - 1;
        const int digits = qMax(2, int(QString::number(last).size()));
        return 12 + qCeil(QFontMetricsF(font()).horizontalAdvance('9') * digits) + padding;
    }

  protected:
    void wheelEvent(QWheelEvent *event) override { editor->wheelEvent(event); }

    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.fillRect(rect(), palette().base());
        painter.fillRect(width() - 1, 0, 1, height(), QColor("#343436"));

        auto block = editor->firstVisibleBlock();
        if (!block.isValid() || !editor->firstNumber)
            return;

        // Follow the actual text baselines. Wrapped continuations have no
        // number of their own, even when they reach the top of the viewport.
        const int current = editor->textCursor().blockNumber();
        const QFontMetricsF metrics(font());
        qreal top = editor->blockBoundingGeometry(block).translated(editor->contentOffset()).top();
        while (block.isValid() && top < height()) {
            const auto blockHeight = editor->blockBoundingRect(block).height();
            if (block.isVisible() && block.layout()->lineCount()) {
                const auto line = block.layout()->lineAt(0);
                const auto label = QString::number(editor->firstNumber + block.blockNumber());
                const auto x = width() - padding - metrics.horizontalAdvance(label);
                painter.setPen(block.blockNumber() == current ? QColor("#c3adfb") : QColor("#89898f"));
                painter.drawText(QPointF(x, top + line.y() + line.ascent()), label);
            }
            top += blockHeight;
            block = block.next();
        }
    }

  private:
    static constexpr int padding = 11;
    Editor *editor;
};

void Editor::setFirstLineNumber(qint64 number) {
    if (firstNumber == number)
        return;
    firstNumber = number;
    if (editingMode() == EditingMode::MarkdownOnly)
        updateMargins();
}

void Editor::updateMargins() {
    const bool numbered = preferences.lineNumbers && editingMode() == EditingMode::MarkdownOnly;
    if (numbered) {
        if (!lineNumbers)
            lineNumbers = new LineNumbers(this);
        auto face = font();
        face.setPixelSize(qMax(10, preferences.monoSize - 2));
        lineNumbers->setFont(face);
    }
    const int column = numbered ? lineNumbers->requiredWidth() : 0;
    // Use the existing margin on wide windows to keep the text centered.
    const int side = preferences.readableWidth
                         ? qMax(14, (width() - 760 - verticalScrollBar()->sizeHint().width()) / 2)
                         : 14;
    const QMargins margins(qMax(side, column), 14, side, 0);
    if (viewportMargins() != margins)
        setViewportMargins(margins);
    if (lineNumbers) {
        lineNumbers->setVisible(numbered);
        if (numbered) {
            const QRect text = viewport()->geometry();
            lineNumbers->setGeometry(text.x() - column, text.y(), column, text.height());
            lineNumbers->update();
        }
    }
}
