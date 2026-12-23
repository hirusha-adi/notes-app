#pragma once

#include <QDialog>
#include <QPointer>

class NotePane;
class QLabel;
class QLineEdit;
class QStackedWidget;
class QTreeWidget;
class QTreeWidgetItem;

class TagsDialog final : public QDialog {
    Q_OBJECT
  public:
    explicit TagsDialog(NotePane *pane, QWidget *parent = nullptr);
    QString searchTag() const { return requested; }
    void accept() override;

  private:
    bool eventFilter(QObject *target, QEvent *event) override;
    void refresh();
    bool addTags();
    void activate(QTreeWidgetItem *item, int column);
    void finish(QString search);
    QPointer<NotePane> pane;
    QString source, requested;
    QStringList tags;
    QLineEdit *entry;
    QTreeWidget *list;
    QStackedWidget *stack;
    QLabel *message;
};
