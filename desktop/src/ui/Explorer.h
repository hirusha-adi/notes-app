#pragma once
#include "workspace/Vault.h"
#include <QFrame>
#include <QFutureWatcher>
#include <QSet>
#include <QTimer>
#include <QTreeWidget>

class QBoxLayout;
class QLineEdit;
class QLabel;
class QListWidget;
class QMenu;
class QStackedWidget;
class QToolButton;

class Explorer : public QFrame {
    Q_OBJECT
  public:
    explicit Explorer(QWidget *parent = nullptr);
    ~Explorer() override;
    void setRoot(const QString &path);
    void setShowExtensions(bool show);
    QString root() const { return folder; }
    const QStringList &notes() const { return index.notes; }
    void reveal(const QString &path);
    void showFiles();
    void showSearch();
    void refresh();
    bool bookmarked(const QString &path) const;
    void setBookmark(const QString &path, bool pin);
    void relocate(const QString &from, const QString &to);
    QString selection() const { return selectedPath; }
  signals:
    void openRequested(QString file, qint64 offset = 0, QString term = {});
    void createRequested(QString selection, bool subfolder);
    void renameRequested(QString path);
    void moveRequested(QString path, QString target);
    void terminalRequested(QString directory);
    void localHistoryRequested(QString path);
    void tagsRequested(QString path);
    void advancedRequested();
    void trashRequested(QString path);
    void workspaceRequested();
    void newWorkspaceRequested();
    void historyRequested();
    void gitRequested();
    void appearanceRequested();
    void settingsRequested();
    void helpRequested();
    void indexed();

  protected:
    void resizeEvent(QResizeEvent *event) override;

  private:
    QString noteLabel(const QString &path, bool includeFolders = false) const;
    QString hitLabel(const QString &path, const QString &snippet) const;
    void renderTree();
    void search();
    void stopSearch();
    void contextMenu(QPoint pos);
    void addTerminalAction(QMenu &menu, const QString &directory);
    void renderBookmarks();
    QString folder, selectedPath, key;
    QStringList bookmarks;
    Vault::Index index;
    QFutureWatcher<Vault::Index> scanner;
    QFutureWatcher<Vault::Hit> *finder = nullptr;
    QTimer delay;
    QTreeWidget *tree;
    QStackedWidget *stack;
    QBoxLayout *recovery;
    QLineEdit *query;
    QLabel *progress;
    QListWidget *results, *pins;
    QToolButton *profile, *bookmarksTab;
    QLabel *noteCount;
    QHash<QString, QTreeWidgetItem *> items;
    QSet<QString> movedFolders;
    QString scanRoot;
    bool again = false, reverse = false;
    bool showExtensions = true;
};
