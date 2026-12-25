#pragma once

#include <QTreeWidget>

class QLabel;

class FileTree final : public QTreeWidget {
    Q_OBJECT
  public:
    FileTree(QFrame *header, QLabel *heading);

  signals:
    void moveRequested(const QString &path, const QString &target);

  protected:
    void mousePressEvent(QMouseEvent *event) override;
    QMimeData *mimeData(const QList<QTreeWidgetItem *> &items) const override;
    void startDrag(Qt::DropActions actions) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

  private:
    void handleDrop(QDropEvent *event, const QModelIndex &row);
    void highlight(const QModelIndex &row = {}, bool root = false);
    QFrame *header;
    QLabel *heading;
    QPersistentModelIndex dragged, highlighted;
    bool atRoot = false;
};
