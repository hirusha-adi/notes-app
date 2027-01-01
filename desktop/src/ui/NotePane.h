#pragma once
#include "storage/NoteFile.h"
#include <QFutureWatcher>
#include <QTimer>
#include <QWidget>

class Editor;
class Reader;
class QLabel;
class QToolButton;
class QSlider;
class QStackedWidget;

class NotePane final : public QWidget {
    Q_OBJECT
  public:
    // These values are also stored in settings and saved tab sessions.
    enum Mode { Live = 0, Source = 1, Read = 2, MarkdownOnly = 3 };
    static Mode storedMode(int value) {
        return value >= Live && value <= MarkdownOnly ? Mode(value) : Live;
    }
    NotePane(QString root, QString path, QWidget *parent = nullptr);
    ~NotePane() override;
    bool load(qint64 offset = 0);
    void checkExternal();
    bool flush(bool checkpoint = false);
    void requestCheckpoint() { checkpointPending = true; }
    bool dirty() const;
    bool safeToEvict() const;
    QString path() const { return file.path; }
    qint64 start() const { return file.start; }
    qint64 end() const { return file.end; }
    bool stale() const { return !valid || file.changedOnDisk(); }
    QString markdown() const;
    Editor *editor() const { return edit; }
    Mode mode() const;
    Mode editingMode() const;
    void setMode(Mode mode);
    void setWordWrap(bool enabled);
    void focusText();
    void navigate(bool forward);
    void goToOffset(qint64 offset, const QString &term);
    void goToLine(int line, QString title);
    void findNext(const QString &term, bool backward = false);
    void cancelSearch();
    QString status() const;
    QString statistics() const;
    void reload();
    void syncReplacement(int direction);
    void applyPreferences(const QVariantMap &settings, int zoomPercent);
  signals:
    void changed();
    void modeChanged();
    void contentSettled();
    void savedToDisk();
    void linkActivated(QString target);
    void errorOccurred(QString text);
    void findStatus(QString text);

  private:
    bool find(const QString &term, bool backward = false, bool wrap = true);
    void apply(const NoteFile &next, qint64 firstLine = 0);
    void updateFirstLine();
    void cancelLineCount();
    void updateNavigation();
    void schedule();
    void save(bool checkpoint = false);
    void saved();
    void showError(const QString &message);
    QString root;
    NoteFile file;
    Editor *edit;
    Reader *read;
    QStackedWidget *pages;
    QLabel *warning, *range;
    QWidget *navigation;
    QSlider *position;
    QToolButton *prev, *next;
    QTimer debounce;
    qint64 sectionLine = 0;
    QFutureWatcher<qint64> *lineCounter = nullptr;
    QFutureWatcher<NoteFile> *searcher = nullptr;
    QFutureWatcher<NoteFile> *writer = nullptr;
    bool modified = false, loading = false, valid = false, checkpointPending = false;
    int revision = 0, written = 0, saveDelay = 650;
    QString failure;
};
