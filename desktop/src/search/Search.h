#pragma once

#include <QByteArray>
#include <QStringList>
#include <functional>

namespace Search {
enum class Mode { Glob, Literal, Regex };

struct Query {
    QString text, include, exclude, tags;
    Mode mode = Mode::Glob;
    bool caseSensitive = false, wholeWord = false;
};

struct Hit {
    QString path;                  // Relative to the workspace root.
    qint64 offset = 0, length = 0; // UTF-8 bytes on disk, including any leading BOM.
    qint64 line = 0;               // One-based, or zero for a file-only result.
    int column = 0;                // Zero-based UTF-16 column.
    QString snippet;
    int start = 0, span = 0; // UTF-16 range within the snippet.
    int characters = 0;      // Full match length in UTF-16, independent of snippet clipping.
    QStringList actualTags;  // Frontmatter tags for file-only results.
    QByteArray digest;       // Raw SHA-256 of the complete original file for content results.
};

struct Report {
    QList<Hit> hits;
    QString error;
    bool truncated = false;
    int skipped = 0;
};

QString validate(const Query &query);
bool hasMagic(const QString &pattern);
bool matchesPath(const QString &relative, const QString &pattern);
Report run(const QString &root, const QStringList &notes, const Query &query,
           const std::function<bool()> &cancelled = {}, int limit = 10000);
} // namespace Search
