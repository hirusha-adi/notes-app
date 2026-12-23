#pragma once

#include <QDebug>
#include <QElapsedTimer>

namespace Diagnostics {
void print(const QString &message);
void error(const QString &message);
void enable(QElapsedTimer start);
bool enabled();
void trace(const QString &message);

// Only format when requested. QDebug quotes QString paths and escapes newlines.
template <typename... Parts> void log(const Parts &...parts) {
    if (!enabled())
        return;
    QString line;
    (QDebug(&line) << ... << parts);
    trace(line.trimmed());
}
} // namespace Diagnostics
