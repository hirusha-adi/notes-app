#pragma once

#include <QString>

namespace Terminal {
// Returns an empty string after handing the directory to an independent process.
QString open(const QString &directory);
} // namespace Terminal
