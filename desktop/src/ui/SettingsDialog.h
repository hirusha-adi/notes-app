#pragma once

#include "history/WorkspaceHistory.h"
#include <QDialog>

class Window;
class QAbstractButton;
class QBoxLayout;
class QButtonGroup;
class QCheckBox;
class QComboBox;
class QDialogButtonBox;
class QFrame;
class QLabel;
class QLineEdit;
class QSpinBox;
class QStackedWidget;
class QTreeWidget;
class QVBoxLayout;

class SettingsDialog final : public QDialog {
  public:
    SettingsDialog(Window *owner, int page);
    void accept() override;
    void reject() override;

  protected:
    void resizeEvent(QResizeEvent *event) override;

  private:
    using History = WorkspaceHistory;
    enum Page { General, Editor, Backups, Git, Appearance };
    void generalPage(QVBoxLayout *layout);
    void editorPage(QVBoxLayout *layout);
    void backupPage(QVBoxLayout *layout);
    void gitPage(QVBoxLayout *layout);
    void appearancePage(QVBoxLayout *layout);
    void refreshTheme();
    QCheckBox *toggle(const QString &key, bool fallback, const QString &title);
    QSpinBox *number(const QString &key, int first, int last, int fallback, const QString &suffix = {});
    void row(QVBoxLayout *layout, const QString &name, const QString &help, QWidget *control);
    QVariantMap formValues() const;
    bool apply();
    void showMessage(const QString &text, bool error = false);
    void refresh();
    void updateActions();
    void complete(History::Action job, const History::Outcome &result);
    void run(History::Action action, const QString &input = {});
    bool confirm(const QString &title, const QString &question, const QString &action);
    void restore(bool git);
    void showSchedule();

    Window *window;
    History &timeline;
    QStackedWidget *pages;
    QBoxLayout *footer = nullptr;
    QFrame *rail = nullptr;
    QButtonGroup *schemes;
    QString savedScheme;
    QDialogButtonBox *buttons;
    QLabel *message;
    QComboBox *mode, *textWidth;
    QMap<QString, QCheckBox *> switches;
    QMap<QString, QSpinBox *> numbers;
    QTreeWidget *copies, *commits;
    QPushButton *backupNow, *browse, *verify, *remove, *restoreCopy;
    QPushButton *initialize, *commit, *restoreGit, *setRemote, *push;
    QPushButton *newer, *older;
    int historyOffset = 0;
    bool moreCommits = false;
    QLineEdit *remote;
    QLabel *gitSummary, *backupDue, *commitDue, *pushDue, *lastPush;
    QString origin;
    QVariantMap original;
    bool gitLoaded = false, commitChanged = false, pushChanged = false;
};
