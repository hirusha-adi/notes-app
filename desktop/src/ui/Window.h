#pragma once
#include "NotePane.h"
#include "history/WorkspaceHistory.h"
#include "workspace/Config.h"
#include <QHash>
#include <QMainWindow>
#include <QPointer>
#include <functional>

class Explorer;
class SearchPanel;
class QListWidget;
class QTabBar;
class TabStrip;
class QLineEdit;
class QSplitter;
class QMenu;

class Window final : public QMainWindow {
    Q_OBJECT
  public:
    explicit Window(const QString &path, bool newWorkspace = false);
    void openNote(const QString &path, qint64 offset = 0, const QString &term = {});
    NotePane *active() const;
    Explorer *explorer() const { return files; }

  protected:
    void closeEvent(QCloseEvent *event) override;

  private:
    void layoutWindow();
    QWidget *centerPane();
    QWidget *detailsPane();
    QWidget *emptyView();
    friend class SearchPanel;
    void registerCommands();
    void actionsMenu();
    void addViewOptions(QMenu &menu);
    void choose(bool commands);
    friend class SettingsDialog;
    void settings();
    void showSettings(int page);
    void newWorkspace();
    void initializeWorkspace();
    void configureHistory();
    void applyPreferences();
    void applyEditorPreferences();
    void setEditorZoom(int percent);
    void previewScheme(const QString &id);
    void runScheduled();
    bool startHistory(WorkspaceHistory::Action action, const QString &argument = {});
    bool readyToSwitch();
    bool finishEditing(std::function<void()> resume);
    void enterWorkspace(const QString &path, bool fresh = false);
    void updateHistoryButton();
    void syncNow(WorkspaceHistory::Action action);
    void help();
    void toggleLeft();
    void toggleRight();
    void toggleReading();
    void toggleMarkdownOnly();
    void showFind();
    void showLocalHistory(const QString &path);
    void editTags(const QString &path);
    void updateDetails();
    void updateHeader();
    void updateStatus();
    void setWorkspace(const QString &root, const QString &initial = {});
    void switchWorkspace();
    void create(const QString &selection, bool folder);
    void renameEntry(const QString &path);
    void moveEntry(const QString &path, const QString &target);
    void trash(const QString &path);
    void daily();
    void insertImage();
    void followLink(QString target);
    void newNote();
    void saveSession();
    void activate(int index);
    void addTab(const QString &path);
    void trimCache();
    void dropPane(const QString &path);
    bool closeTab(int index);
    bool flushAll();
    int indexOf(const QString &path) const;
    void historyStep(int direction);
    void cycleMode(NotePane::Mode mode);
    void notify(const QString &message);

    Explorer *files;
    QSplitter *splitter;
    QWidget *details, *empty, *header, *footer;
    SearchPanel *search;
    QStackedWidget *documents;
    QTabBar *tabs;
    TabStrip *tabStrip;
    QListWidget *toc;
    QToolButton *liveButton, *sourceButton, *readButton, *markdownButton, *back, *forward, *modeButton;
    QToolButton *wordWrapButton, *saveIndicator;
    QLabel *breadcrumb, *stats, *state;
    QString root, settingsKey;
    QStringList history, access;
    struct ViewOption {
        NotePane::Mode mode;
        const char *label;
        const char *icon;
    };
    static constexpr ViewOption viewOptions[] = {
        {NotePane::Live, "Live Preview", "pencil-line"},
        {NotePane::Source, "Source mode", "file-text"},
        {NotePane::MarkdownOnly, "Markdown only", "code-xml"},
        {NotePane::Read, "Reading view", "book-open"},
    };
    struct Position {
        qint64 offset = 0;
        int cursor = 0;
        NotePane::Mode mode = NotePane::Live;
        NotePane::Mode editor = NotePane::Live;
        static Position capture(const NotePane *pane);
    };
    QHash<QString, Position> parked;
    QHash<QString, NotePane *> opened;
    int editorZoom = 100;
    QList<QAction *> commands;
    int location = -1;
    bool navigating = false, restoring = false, outline = true;
    bool openFirst = false;
    bool leavingWorkspace = false;
    QTimer check, scan, scheduleTimer;
    WorkspaceConfig config;
    WorkspaceHistory timeline;
    QToolButton *historyButton, *pullButton, *pushButton;
    bool toolbarSync = false;
    int defaultMode() const;
};
