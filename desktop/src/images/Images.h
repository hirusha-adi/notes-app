#pragma once

#include <QImage>
#include <QString>

#include <optional>

namespace Images {

struct Result {
    QString markdown;
    QString error;
};

struct Reference {
    QString alt;
    QString url; // Encoded relative URL as written in the Markdown file.
    int width = 0; // Natural width, constrained by the available space.
    Qt::Alignment alignment = Qt::AlignLeft;
};

Result importFile(const QString &root, const QString &note, const QString &path);
Result importImage(const QString &root, const QString &note, const QImage &image);

// Standalone Markdown images optionally carry layout in their alt text, e.g.
// ![Lake|480|center](../_images/lake.png).
std::optional<Reference> parse(const QString &line);
QString serialize(const Reference &ref);

// Refuse remote URLs and paths outside the workspace, including symlink escapes.
QString resolve(const QString &root, const QString &note, const QString &url);
QImage preview(const QString &path, int maxWidth, int maxHeight);

} // namespace Images
