#pragma once

#include <QString>
#include <optional>

namespace Terminal {
// A browser may name a workspace and a relative folder. Only the native
// client knows which local checkout to use or can launch a terminal.
struct Link {
    QString workspace, folder;

    static std::optional<Link> parse(const QString &uri);
    QString resolve(const QString &localWorkspace) const;
    int confirmAndOpen() const;
};
} // namespace Terminal
