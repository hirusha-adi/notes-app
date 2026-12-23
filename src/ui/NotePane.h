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
    enum Mode { Live, Source, Read };
    NotePane(QString root, QString path, QWidget *parent = nullptr);
    ~NotePane() override;
    bool load(qint64 offset = 0);
    void checkExternal();
    bool flush();
    bool dirty() const;
    bool safeToEvict() const;
    QString path() const { return file.path; }
    qint64 start() const { return file.start; }
    QString markdown() const;
    Editor *editor() const { return edit; }
    Mode mode() const;
    void setMode(Mode mode);
    void focusText();
    void navigate(bool forward);
    void goToOffset(qint64 offset, const QString &term);
    void goToLine(int line, QString title);
    void findNext(const QString &term, bool backward = false);
    void cancelSearch();
    QString status() const;
    QString statistics() const;
    void reload();
  signals:
    void changed();
    void contentSettled();
    void linkActivated(QString target);
    void errorOccurred(QString text);
    void findStatus(QString text);

  private:
    bool find(const QString &term, bool backward = false, bool wrap = true);
    void apply(const NoteFile &next);
    void updateNavigation();
    void schedule();
    void save();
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
    QFutureWatcher<NoteFile> *searcher = nullptr;
    QFutureWatcher<NoteFile> *writer = nullptr;
    bool modified = false, loading = false, valid = false;
    int revision = 0, written = 0;
    QString failure;
};
