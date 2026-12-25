#include "FileTree.h"
#include "Colors.h"
#include <QDrag>
#include <QDragEnterEvent>
#include <QLabel>
#include <QMimeData>
#include <QPainter>

FileTree::FileTree(QFrame *header, QLabel *heading) : header(header), heading(heading) {
    setDragDropMode(QAbstractItemView::InternalMove);
    setDropIndicatorShown(false);
    setAutoExpandDelay(600);
    header->setAcceptDrops(true);
    header->installEventFilter(this);
}

void FileTree::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton && !itemAt(event->position().toPoint()))
        clearSelection();
    QTreeWidget::mousePressEvent(event);
}

QMimeData *FileTree::mimeData(const QList<QTreeWidgetItem *> &items) const {
    if (items.size() != 1)
        return nullptr;
    auto *data = new QMimeData;
    data->setData("application/x-vesper-entry", {});
    // Only a live row from this tree can be moved. No paths are read from external drags.
    data->setProperty("entry", QVariant::fromValue(QPersistentModelIndex(indexFromItem(items.first()))));
    return data;
}

void FileTree::startDrag(Qt::DropActions) {
    const auto items = selectedItems();
    if (items.size() != 1)
        return;
    // The default startDrag removes rows on success. The workspace scan owns the model.
    dragged = indexFromItem(items.first());
    auto *drag = new QDrag(this);
    drag->setMimeData(mimeData(items));
    const auto rect = visualRect(dragged);
    drag->setPixmap(viewport()->grab(rect));
    drag->setHotSpot({12, rect.height() / 2});
    if (dragged.parent().isValid())
        heading->setText("ROOT");
    drag->exec(Qt::MoveAction);
    heading->setText("FILES");
    dragged = QModelIndex();
    highlight();
}

void FileTree::dragEnterEvent(QDragEnterEvent *event) { handleDrop(event, {}); }

void FileTree::dragMoveEvent(QDragMoveEvent *event) {
    // Let the native view scroll at the edges and expand folders on hover.
    QTreeWidget::dragMoveEvent(event);
    handleDrop(event, indexAt(event->position().toPoint()));
}

void FileTree::dragLeaveEvent(QDragLeaveEvent *event) {
    highlight();
    QTreeWidget::dragLeaveEvent(event);
}

void FileTree::dropEvent(QDropEvent *event) {
    stopAutoScroll();
    setState(NoState);
    handleDrop(event, indexAt(event->position().toPoint()));
}

bool FileTree::eventFilter(QObject *object, QEvent *event) {
    if (object == header) {
        switch (event->type()) {
        case QEvent::DragEnter:
        case QEvent::DragMove:
        case QEvent::Drop:
            handleDrop(static_cast<QDropEvent *>(event), {});
            return true;
        case QEvent::DragLeave:
            highlight();
            return true;
        default:
            break;
        }
    }
    return QTreeWidget::eventFilter(object, event);
}

void FileTree::handleDrop(QDropEvent *event, const QModelIndex &row) {
    // Some platform drag managers wrap the original MIME data in a proxy.
    const auto source = event->source() == this
                            ? dragged
                            : event->mimeData()->property("entry").value<QPersistentModelIndex>();
    event->ignore();
    if (!source.isValid() || source.model() != model() || !(event->possibleActions() & Qt::MoveAction)) {
        highlight();
        return;
    }
    event->setDropAction(Qt::MoveAction);
    // Accept entry over the source itself so the pointer can travel to a valid target.
    if (event->type() == QEvent::DragEnter) {
        event->accept();
        return;
    }
    const auto folder = row.data(Qt::UserRole + 1).toBool() ? row : row.parent();
    bool valid = source.parent() != folder;
    for (auto parent = folder; valid && parent.isValid(); parent = parent.parent())
        valid = parent != source;
    if (valid && event->type() == QEvent::DragMove)
        highlight(row, !row.isValid());
    else
        highlight();
    if (!valid)
        return;
    event->accept();
    if (event->type() == QEvent::Drop) {
        const auto path = source.data(Qt::UserRole).toString();
        const auto prefix = folder.isValid() ? folder.data(Qt::UserRole).toString() + '/' : QString();
        emit moveRequested(path, prefix + path.section('/', -1));
    }
}

void FileTree::highlight(const QModelIndex &row, bool root) {
    if (atRoot != root) {
        atRoot = root;
        header->setStyleSheet(root ? "QFrame#filesHeading { background: " +
                                         Ui::colors().selection.name() + "; border-radius: 6px; }"
                                   : QString());
    }
    if (highlighted != row) {
        highlighted = row;
        viewport()->update();
    }
}

void FileTree::paintEvent(QPaintEvent *event) {
    QTreeWidget::paintEvent(event);
    if (!highlighted.isValid())
        return;
    QPainter painter(viewport());
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Ui::colors().accent);
    painter.drawRoundedRect(visualRect(highlighted).adjusted(1, 1, -1, -1), 5, 5);
}
