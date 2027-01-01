#include "Editor.h"
#include "MarkdownLayout.h"
#include "ui/Colors.h"

#include <QApplication>
#include <QFontDatabase>
#include <QKeyEvent>
#include <QPainter>

Editor::Editor(QWidget *parent) : QPlainTextEdit(parent) {
    auto *doc = new QTextDocument(this);
    markdown = new MarkdownLayout(doc);
    doc->setDocumentLayout(markdown);
    setDocument(doc);
    markdown->imageSize = [this](const QTextBlock &block, Images::Reference ref) {
        if (drag.edge && !selectedImage.isNull() && selectedImage.block() == block)
            ref.width = drag.width;
        return imageSize(ref);
    };

    proseFont = font();
    applyPreferences();
    setFrameShape(QFrame::NoFrame);
    setObjectName("paper");
    setBackgroundRole(QPalette::Base);
    setAutoFillBackground(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setCenterOnScroll(true);
    setPlaceholderText(tr("Start writing…"));
    setAccessibleName(tr("Markdown editor"));
    viewport()->setMouseTracking(true);
    doc->setDocumentMargin(0);
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, &Editor::updateActiveBlock);
    // Qt sometimes scrolls only the newly exposed strip. Changes to Markdown can
    // influence blocks farther down the viewport (e.g. a closing code fence).
    connect(doc, &QTextDocument::contentsChange, this, [this] { viewport()->update(); });
}

void Editor::applyPreferences(const QVariantMap &settings, int zoomPercent) {
    markdown->updateTheme();
    const auto &theme = Ui::colors();
    auto colors = palette();
    colors.setColor(QPalette::Base, theme.paper);
    colors.setColor(QPalette::Text, theme.text);
    colors.setColor(QPalette::PlaceholderText, theme.faint);
    colors.setColor(QPalette::Highlight, theme.selection);
    colors.setColor(QPalette::HighlightedText, theme.heading);
    colors.setColor(QPalette::Link, theme.link);
    setPalette(colors);
    // Stylesheet repolishing can retain the viewport's previous text and
    // selection roles even after it has updated the paper background.
    viewport()->setPalette(colors);
    preferences = EditorPreferences::fromSettings(settings, zoomPercent);
    updateTypography();
}

void Editor::updateTypography() {
    auto face = proseFont;
    face.setPixelSize(preferences.fontSize);
    if (editingMode() == EditingMode::MarkdownOnly) {
        face = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        face.setStyleHint(QFont::Monospace);
        face.setPixelSize(preferences.monoSize);
    }
    setFont(face);
    setTabStopDistance(QFontMetricsF(face).horizontalAdvance(' ') * preferences.tabWidth);
    updateMargins();
    viewport()->update();
}

void Editor::resizeEvent(QResizeEvent *event) {
    updateMargins();
    QPlainTextEdit::resizeEvent(event);
}

void Editor::adjustWordWrap(const QString &text, bool replace) {
    // Searching for a word boundary on every visual line is quadratic for
    // huge unbroken URLs or base64. Keep conventional wrapping for prose.
    if (!replace && wordWrapMode() == QTextOption::WrapAnywhere)
        return;
    int run = 0;
    if (text.size() > 4096) {
        for (QChar ch : text) {
            run = ch.isSpace() ? 0 : run + 1;
            if (run > 4096)
                break;
        }
    }
    const auto mode = run > 4096 ? QTextOption::WrapAnywhere : QTextOption::WrapAtWordBoundaryOrAnywhere;
    if (mode != wordWrapMode())
        setWordWrapMode(mode);
}

void Editor::setPlainText(const QString &text, SectionEdges edges) {
    finishImports();
    this->edges = edges;
    selectedImage = {};
    drag = {};
    adjustWordWrap(text, true);
    QPlainTextEdit::setPlainText(text);
    updateActiveBlock();
}

void Editor::setContext(const QString &workspace, const QString &path) {
    finishImports();
    root = workspace;
    note = path;
    previews.clear();
    imageDimensions.clear();
    selectedImage = {};
    visibleImages.clear();
    tasks.clear();
    drag = {};
    viewport()->update();
}

EditingMode Editor::editingMode() const { return markdown->mode; }

void Editor::setEditingMode(EditingMode mode) {
    if (editingMode() == mode)
        return;
    const bool plain = mode == EditingMode::MarkdownOnly;
    const bool changeFont = plain != (editingMode() == EditingMode::MarkdownOnly);
    markdown->mode = mode;
    selectedImage = {};
    drag = {};
    toolbar = {};
    tasks.clear();
    visibleImages.clear();
    viewport()->setCursor(Qt::IBeamCursor);
    if (changeFont)
        updateTypography();
    updateActiveBlock();
    viewport()->update();
}

void Editor::updateActiveBlock() {
    const int current = hasFocus() && livePreview() ? textCursor().blockNumber() : -1;
    if (markdown->activeBlock != current) {
        markdown->activeBlock = current;
        viewport()->update();
    }
}

void Editor::focusInEvent(QFocusEvent *event) {
    QPlainTextEdit::focusInEvent(event);
    updateActiveBlock();
}

void Editor::focusOutEvent(QFocusEvent *event) {
    QPlainTextEdit::focusOutEvent(event);
    selectedImage = {};
    drag = {};
    updateActiveBlock();
}

QString Editor::linkAt(QPoint point) const {
    if (editingMode() == EditingMode::MarkdownOnly)
        return {};
    const auto cursor = cursorForPosition(point);
    const auto block = cursor.block();
    if (!block.isValid())
        return {};
    const auto position = point - blockBoundingGeometry(block).translated(contentOffset()).topLeft();
    for (const auto &range : block.layout()->formats()) {
        if (!range.format.isAnchor())
            continue;
        const int index = cursor.positionInBlock();
        if (index < range.start || index > range.start + range.length)
            continue;
        const auto line = block.layout()->lineForTextPosition(index);
        if (line.isValid() && line.naturalTextRect().contains(position))
            return range.format.anchorHref();
    }
    return {};
}

void Editor::paintEvent(QPaintEvent *event) {
    QPlainTextEdit::paintEvent(event);
    QPainter painter(viewport());
    painter.setRenderHint(QPainter::Antialiasing);
    tasks.clear();
    visibleImages.clear();
    toolbar = {};
    if (editingMode() == EditingMode::MarkdownOnly)
        return;

    auto block = firstVisibleBlock();
    if (!block.isValid())
        return;
    qreal y = blockBoundingGeometry(block).translated(contentOffset()).top();
    const auto margin = document()->documentMargin();
    const auto &theme = Ui::colors();
    while (block.isValid() && y < viewport()->height()) {
        const auto height = blockBoundingRect(block).height();
        const QRectF area(margin, y, viewport()->width() - 2 * margin, height);
        const auto *style = MarkdownLayout::data(block);
        if (style && (style->fence || style->code)) {
            // Fill gaps between syntax runs without painting over the glyphs,
            // caret, or selection that QPlainTextEdit has already drawn.
            painter.save();
            painter.setCompositionMode(theme.light ? QPainter::CompositionMode_Darken
                                                   : QPainter::CompositionMode_Lighten);
            painter.fillRect(area, theme.codeBg);
            painter.restore();
        } else if (style && style->image) {
            paintImage(painter, block, area);
        } else if (style && style->marker != MarkdownBlock::None && block.layout()->lineCount()) {
            const auto line = block.layout()->lineAt(0);
            const int left = qRound(contentOffset().x());
            const int x = qRound(line.cursorToX(style->markerStart)) + left;
            const int cy = qRound(y + line.y() + line.height() / 2);
            const qreal scale = style->bodyPixels / 16.0;
            if (style->marker == MarkdownBlock::Dot) {
                painter.setPen(Qt::NoPen);
                painter.setBrush(theme.muted);
                painter.drawEllipse(QPointF(x + 4 * scale, cy), 2.7 * scale, 2.7 * scale);
            } else if (style->marker == MarkdownBlock::Quote) {
                painter.fillRect(QRectF(left + margin, y + 1, 3, height - 2), theme.accent);
            } else if (style->marker == MarkdownBlock::Rule) {
                painter.fillRect(QRectF(margin, cy, area.width(), 1), theme.border);
            } else {
                painter.save();
                painter.translate(qMax(left + 1, x), cy);
                painter.scale(scale, scale);
                const QRect box(0, -7, 14, 14);
                const auto hit = painter.transform().mapRect(box.adjusted(-3, -3, 3, 3));
                tasks.append({hit, block.blockNumber()});
                const bool checked = style->marker == MarkdownBlock::Done;
                painter.setPen(QPen(checked ? theme.accent : theme.muted, 1.5));
                painter.setBrush(checked ? theme.accent : Qt::transparent);
                painter.drawRoundedRect(box, 3, 3);
                if (checked) {
                    painter.setPen(
                        QPen(theme.onAccent, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                    painter.drawPolyline(QPolygon{QPoint(3, 0), QPoint(6, 3), QPoint(11, -3)});
                }
                painter.restore();
            }
        }
        y += height;
        block = block.next();
    }
}

void Editor::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        if (!isReadOnly() && livePreview()) {
            if (imagePressed(event->pos()))
                return;
            for (auto [rect, number] : tasks) {
                if (rect.contains(event->pos())) {
                    toggleTask(document()->findBlockByNumber(number));
                    return;
                }
            }
        }
        if (event->modifiers().testFlag(Qt::ControlModifier)) {
            const auto target = linkAt(event->pos());
            if (!target.isEmpty()) {
                emit linkActivated(target);
                return;
            }
        }
    }
    QPlainTextEdit::mousePressEvent(event);
}

void Editor::mouseMoveEvent(QMouseEvent *event) {
    const QPoint point = event->pos();
    if (drag.edge) {
        const QPoint delta = point - drag.origin;
        // Dragging a corner vertically is often easier on a tall screenshot.
        // Preserve its aspect ratio and reflow the following blocks live.
        int change = drag.edge * delta.x();
        if (drag.vertical && qAbs(delta.y()) > qAbs(delta.x()))
            change =
                qRound(drag.vertical * delta.y() * qreal(drag.initial.width()) / drag.initial.height());
        drag.width = qBound(8, drag.initial.width() + change, qMax(8, viewport()->width()));
        viewport()->update();
        return;
    }
    if (!event->buttons()) {
        if (livePreview()) {
            if (toolbar.contains(point)) {
                viewport()->setCursor(Qt::PointingHandCursor);
                return;
            }
            for (const auto &image : visibleImages) {
                if (image.rect.adjusted(-6, -6, 6, 6).contains(point)) {
                    const bool handle = onImageEdge(image.rect, point.x());
                    const bool top = qAbs(image.rect.top() - point.y()) <= 6;
                    const bool bottom = qAbs(image.rect.bottom() - point.y()) <= 6;
                    if (handle && (top || bottom)) {
                        const bool left = point.x() < image.rect.center().x();
                        viewport()->setCursor(left == top ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor);
                    } else {
                        viewport()->setCursor(handle ? Qt::SizeHorCursor : Qt::PointingHandCursor);
                    }
                    return;
                }
            }
            for (const auto &task : tasks) {
                if (task.first.contains(point)) {
                    viewport()->setCursor(Qt::PointingHandCursor);
                    return;
                }
            }
        }
        if (event->modifiers().testFlag(Qt::ControlModifier) && !linkAt(point).isEmpty()) {
            viewport()->setCursor(Qt::PointingHandCursor);
            return;
        }
        viewport()->setCursor(Qt::IBeamCursor);
    }
    QPlainTextEdit::mouseMoveEvent(event);
}

void Editor::mouseReleaseEvent(QMouseEvent *event) {
    if (drag.edge && event->button() == Qt::LeftButton) {
        if (drag.width != drag.initial.width())
            changeImage(drag.width, {});
        drag = {};
        viewport()->update();
        return;
    }
    QPlainTextEdit::mouseReleaseEvent(event);
}
