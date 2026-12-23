#pragma once

#include <QStringList>

namespace Tags {

constexpr int HeaderBytes = 64 * 1024;

// Read only the YAML field at the very start of a Markdown note. A partial
// header or unsupported representation is never treated as an empty field.
QStringList read(QStringView prefix, QString *error = nullptr);
QString normalize(QStringView name);

// Offsets are UTF-16 positions in the supplied text, suitable for QTextCursor.
struct Edit {
    int offset = 0;
    int length = 0;
    QString replacement;
    QString error;
};

Edit edit(QStringView markdown, const QStringList &names);

} // namespace Tags
