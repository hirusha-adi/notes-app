#include "Editor.h"
#include "MarkdownLayout.h"
#include "ui/Colors.h"

#include <QPainter>
#include <QtConcurrentRun>

namespace {
constexpr int buttonWidth = 30;
constexpr int toolbarWidth = 3 * buttonWidth;
constexpr Qt::Alignment alignments[] = {Qt::AlignLeft, Qt::AlignHCenter, Qt::AlignRight};

void drawToolbar(QPainter &painter, QRect bar, Qt::Alignment alignment) {
    const auto &theme = Ui::colors();
    painter.setPen(theme.border);
    painter.setBrush(theme.surface);
    painter.drawRoundedRect(bar.adjusted(-3, -3, 3, 3), 7, 7);
    for (int i = 0; i < 3; ++i) {
        const QRect button(bar.x() + i * buttonWidth, bar.y(), buttonWidth, bar.height());
        const bool selected = alignment == alignments[i];
        if (selected) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(theme.accent);
            painter.drawRoundedRect(button.adjusted(1, 1, -1, -1), 4, 4);
        }
        painter.setPen(QPen(selected ? theme.onAccent : theme.text, 1.7, Qt::SolidLine, Qt::RoundCap));
        for (int row = 0; row < 4; ++row) {
            const int length = row % 2 ? 9 : 15;
            const int x = button.x() + 7 + i * (15 - length) / 2;
            const int y = button.y() + 7 + 4 * row;
            painter.drawLine(x, y, x + length, y);
        }
    }
}
} // namespace

void Editor::requestPreview(const Images::Reference &ref) {
    // Only decode visible images, one at a time. Scrolling past a long note
    // should never enqueue work for every image on the way down.
    const QString &url = ref.url;
    if (loading || (imageDimensions.contains(url) && imageDimensions.value(url).isEmpty()))
        return;
    const int bound = ref.width > 0 ? qBound(128, ref.width * 2, 1480) : 1480;
    if (auto *cached = previews.object(url); cached && cached->decodeWidth >= bound)
        return;
    loading = new QFutureWatcher<QImage>(this);
    connect(loading, &QFutureWatcherBase::finished, this,
            [this, url, bound, path = note, workspace = root] {
                if (path == note && workspace == root) {
                    const auto image = loading->result();
                    // Remember geometry even after eviction, so scrolling back never
                    // collapses an image while its pixels are decoded again.
                    imageDimensions.insert(url, image.size());
                    if (!image.isNull())
                        previews.insert(url, new Preview{image, bound}, 1 + image.sizeInBytes() / 1024);
                }
                loading->deleteLater();
                loading = nullptr;
                viewport()->update();
            });
    loading->setFuture(QtConcurrent::run([root = root, note = note, url, bound] {
        const auto path = Images::resolve(root, note, url);
        auto image = path.isEmpty() ? QImage{} : Images::preview(path, bound, 2048);
        if (image.depth() > 32)
            image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        return image;
    }));
}

QSize Editor::imageSize(const Images::Reference &ref) const {
    const int available = qMax(1, viewport()->width());
    const auto original = imageDimensions.value(ref.url);
    if (original.isEmpty())
        return {available, 32};
    const int width = qMin(available, ref.width > 0 ? ref.width : original.width());
    const int height = qMax(160, viewport()->height() - 48);
    return original.scaled(width, height, Qt::KeepAspectRatio).expandedTo({1, 1});
}

int Editor::imageHandleX(int edge) const {
    // Keep the full drag target visible even for a flush or full-width image.
    return qBound(6, edge, qMax(6, viewport()->width() - 6));
}

bool Editor::onImageEdge(const QRect &rect, int x) const {
    return qAbs(imageHandleX(rect.left()) - x) <= 6 || qAbs(imageHandleX(rect.right()) - x) <= 6;
}

void Editor::paintImage(QPainter &painter, const QTextBlock &block, QRectF area) {
    const auto &theme = Ui::colors();
    const auto *style = MarkdownLayout::data(block);
    auto ref = *style->image;
    const bool selected = !selectedImage.isNull() && selectedImage.block() == block;
    if (selected && drag.edge)
        ref.width = drag.width;
    const auto size = imageSize(ref);
    int left = qRound(area.left());
    if (ref.alignment == Qt::AlignRight)
        left = qRound(area.right()) - size.width();
    else if (ref.alignment == Qt::AlignHCenter)
        left = qRound(area.center().x()) - size.width() / 2;
    const int top = !style->active
                        ? qRound(area.top() + 9)
                        : qRound(area.bottom() - size.height() - 9 -
                                 (!block.next().isValid() ? document()->documentMargin() : 0));
    const QRect rect(QPoint(left, top), size);

    requestPreview(*style->image);
    auto *preview = previews.object(ref.url);
    if (!preview) {
        const bool missing =
            imageDimensions.contains(ref.url) && imageDimensions.value(ref.url).isEmpty();
        painter.setPen(missing ? theme.danger : theme.muted);
        painter.drawText(rect, Qt::AlignLeft | Qt::AlignVCenter,
                         missing ? tr("Image unavailable · %1").arg(ref.alt) : tr("Loading image…"));
        return;
    }
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(rect, preview->image);
    visibleImages.append({rect, block.blockNumber()});
    if (!selected)
        return;

    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(theme.accent, 1.5));
    painter.drawRect(rect);
    painter.setPen(QPen(theme.onAccent, 1));
    painter.setBrush(theme.accent);
    for (auto point : {rect.topLeft(), rect.topRight(), rect.bottomLeft(), rect.bottomRight()})
        painter.drawRoundedRect(QRect(imageHandleX(point.x()) - 5, point.y() - 5, 10, 10), 2, 2);

    const int x =
        qBound(6, rect.center().x() - toolbarWidth / 2, qMax(6, viewport()->width() - toolbarWidth - 6));
    toolbar = QRect(x, qMax(6, rect.top() + 10), toolbarWidth, 27);
    if (rect.height() < 52)
        toolbar.moveTop(qMax(6, rect.top() - 34));
    if (drag.edge) {
        painter.setBrush(theme.surface);
        painter.setPen(theme.border);
        painter.drawRoundedRect(toolbar, 6, 6);
        painter.setPen(theme.heading);
        painter.drawText(toolbar, Qt::AlignCenter, tr("%1 px").arg(rect.width()));
    } else {
        drawToolbar(painter, toolbar, ref.alignment);
    }
}

bool Editor::imagePressed(QPoint point) {
    if (!selectedImage.isNull() && toolbar.contains(point)) {
        const int button = (point.x() - toolbar.left()) / buttonWidth;
        changeImage(0, alignments[button]);
        return true;
    }
    for (const auto &image : visibleImages) {
        const auto rect = image.rect;
        if (!rect.adjusted(-6, -6, 6, 6).contains(point))
            continue;
        selectedImage = QTextCursor(document()->findBlockByNumber(image.block));
        if (onImageEdge(rect, point.x())) {
            const int vertical = qAbs(rect.top() - point.y()) <= 6      ? -1
                                 : qAbs(rect.bottom() - point.y()) <= 6 ? 1
                                                                        : 0;
            drag = {rect.width(), point.x() < rect.center().x() ? -1 : 1, vertical, point, rect.size()};
        }
        viewport()->update();
        return true;
    }
    if (!selectedImage.isNull()) {
        selectedImage = {};
        viewport()->update();
    }
    return false;
}

void Editor::changeImage(int width, Qt::Alignment alignment) {
    if (selectedImage.isNull() || isReadOnly())
        return;
    const auto block = selectedImage.block();
    auto reference = Images::parse(block.text());
    if (!reference)
        return;
    if (width)
        reference->width = width;
    if (alignment)
        reference->alignment = alignment;
    QTextCursor cursor(block);
    cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    const auto text = Images::serialize(*reference);
    if (cursor.selectedText() != text)
        cursor.insertText(text);
    selectedImage = QTextCursor(cursor.block());
    viewport()->update();
}
