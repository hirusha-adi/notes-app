#pragma once

#include <QByteArray>
#include <QString>
#include <filesystem>
#include <functional>
#include <set>

namespace Backups::Detail {
namespace fs = std::filesystem;
using Path = fs::path;
using Cancel = std::function<bool()>;

struct Failure {
    QString message;
};

struct Tree {
    qint64 files = 0;
    qint64 bytes = 0;
    QByteArray digest;
    qint64 skipped = 0;
    // During restore these folders must stay in place to keep unsupported entries.
    std::set<Path> protectedFolders;
};

QString display(const Path &path);
fs::file_type type(const Path &path);
bool excluded(const Path &name, bool atRoot);
void check(const Cancel &cancelled);

// All paths come from directory entries, never from the manifest. If destination
// is supplied, copy into an empty tree while calculating the source fingerprint.
// The optional previous tree is only a source of equivalent hard links.
Tree scan(const Path &source, bool workspace = false, const Path &destination = {},
          const Path &previous = {}, const Cancel &cancelled = {});
} // namespace Backups::Detail
