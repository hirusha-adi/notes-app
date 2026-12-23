#pragma once
#include "search/Search.h"
#include <QFrame>
#include <QFutureWatcher>
#include <QPointer>
#include <QTimer>
#include <memory>

class Window;
class NotePane;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;
namespace Search {
class Transaction;
}

class SearchPanel final : public QFrame {
    Q_OBJECT
  public:
    explicit SearchPanel(Window *owner);
    ~SearchPanel() override;
    void open(bool workspace, bool replace, const QString &tag = {});
    void dismiss();
    void reset();
    void step(bool backward);
    void noteChanged();
    void refresh();
    void cheatSheet();
    void undoReplace(bool redo = false);
    bool changingFiles() const { return writing; }
    QByteArray savedLayout() const { return layoutBefore; }
    bool hadExplorer() const { return showFiles; }
    bool hadDetails() const { return showDetails; }

  protected:
    bool eventFilter(QObject *object, QEvent *event) override;

  private:
    Search::Query query() const;
    void cancel();
    void schedule();
    void run();
    void render();
    void updateButtons();
    void highlight(int index = -1);
    void jump(int index, bool focus);
    void replace(bool all);
    bool useHistory(bool redo) const;
    bool write(const std::shared_ptr<Search::Transaction> &operation, int direction,
               const QList<Search::Hit> &hits = {});
    void feedback(const QString &message, bool error = false);
    Window *window;
    QLineEdit *term, *replacement, *include, *exclude, *tags;
    QComboBox *mode;
    QToolButton *sensitive, *whole, *expand, *filter, *previous, *next;
    QCheckBox *across;
    QPushButton *one, *every, *undo;
    QLabel *count, *message;
    QTreeWidget *tree;
    QList<QTreeWidgetItem *> rows;
    QWidget *replaceBox, *filters;
    QTimer delay;
    QFutureWatcher<Search::Report> *job = nullptr;
    Search::Report report;
    int current = -1, pendingStep = 0, resumeIndex = -1;
    QString replacedPath;
    qint64 replacedEnd = 0;
    bool writing = false, navigating = false, showFiles = true, showDetails = false;
    QByteArray layoutBefore;
    QPointer<NotePane> marked;
    struct Change {
        std::shared_ptr<Search::Transaction> transaction;
        QHash<QString, int> steps;
        void remember(const QHash<QString, NotePane *> &panes);
    };
    QList<Change> applied, reverted;
};
