#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <functional>

class QFile;

// Value snapshot of one visible span of a UTF-8 note. Only the worker doing
// I/O opens a file handle. Offsets are bytes on disk, including any BOM.
class NoteFile {
  public:
    static constexpr qint64 PageBytes = 512 * 1024;

    QString path;
    QString text;
    QString error;
    qint64 start = 0;
    qint64 end = 0; // exclusive
    qint64 size = 0;
    bool startsMidLine = false;

    // Opens the page containing offset. An exact end restores an edited page
    // whose boundaries no longer match the regular page grid.
    static NoteFile load(const QString &path, qint64 offset = 0, qint64 exactEnd = -1);
    QByteArray revision() const;
    bool paged() const { return start > 0 || end < size; }
    qint64 previousOffset() const { return previous; }
    // Use after saving edits to continue at the exact boundary, even if
    // adding/removing text has moved the following pages.
    NoteFile adjacent(bool forward) const;

    // Count line breaks in the file prefix without decoding or retaining it.
    // Run off the UI thread. Zero means cancelled, unreadable or stale.
    qint64 firstLineNumber(const std::function<bool()> &cancelled = {}) const;
    bool changedOnDisk() const;
    // Workspace edits retain a local recovery copy before replacing the file.
    // A checkpoint bypasses time grouping without bypassing conflict checks.
    NoteFile save(const QString &updatedText, bool force = false,
                  const QString &workspace = {}, bool checkpoint = false) const;

  private:
    void readPage(QFile &file);
    qint64 previous = 0;
    qint64 modified = 0;
    QByteArray digest;
    QString lineEnding;
    bool bom = false;
    // Navigating a large file retains only byte offsets, never other pages.
    QList<qint64> earlier;
    QList<qint64> later;
};
