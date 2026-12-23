#include "SnapshotTree.h"

#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <algorithm>
#include <cstring>
#include <limits>
#include <vector>
#ifdef Q_OS_WIN
#include <fcntl.h>
#include <io.h>
#include <qt_windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace Backups::Detail {
using Type = fs::file_type;

QString display(const Path &path) { return QFileInfo(path).filePath(); }

Type type(const Path &path) {
    const auto kind = fs::symlink_status(path).type();
#ifdef Q_OS_WIN
    // Junctions and custom reparse points need not be reported as symbolic links.
    if (kind != Type::not_found) {
        const auto attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES)
            throw Failure{"Could not inspect " + display(path)};
        if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) || QFileInfo(path).isSymLink())
            return Type::symlink;
    }
#endif
    return kind;
}

bool excluded(const Path &name, bool atRoot) {
#ifdef Q_OS_WIN
    const auto lower = display(name).toLower();
    return lower == ".git" || (atRoot && lower == "_backups");
#else
    return name == ".git" || (atRoot && name == "_backups");
#endif
}

void check(const Cancel &cancelled) {
    if (cancelled && cancelled())
        throw Failure{"Backup cancelled."};
}

namespace {
constexpr auto readMode = QIODevice::ReadOnly | QIODevice::Unbuffered;
bool openRegular(QFile &input, const Path &path, bool *linked = nullptr) {
#ifdef Q_OS_WIN
    const auto handle = CreateFileW(
        path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        return false;
    BY_HANDLE_FILE_INFORMATION info{};
    if (GetFileInformationByHandle(handle, &info) && GetFileType(handle) == FILE_TYPE_DISK &&
        !(info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))) {
        if (linked)
            *linked = info.nNumberOfLinks > 1;
        const auto fd = _open_osfhandle(reinterpret_cast<intptr_t>(handle), _O_RDONLY | _O_BINARY);
        if (fd >= 0) {
            if (input.open(fd, readMode, QFileDevice::AutoCloseHandle))
                return true;
            _close(fd);
            return false;
        }
    }
    CloseHandle(handle);
    return false;
#else
    // Refuse a symlink or FIFO substituted between enumeration and open.
    const auto fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0)
        return false;
    struct stat info{};
    if (::fstat(fd, &info) == 0 && S_ISREG(info.st_mode) &&
        input.open(fd, readMode, QFileDevice::AutoCloseHandle)) {
        if (linked)
            *linked = info.st_nlink > 1;
        return true;
    }
    ::close(fd);
    return false;
#endif
}

struct SharedSource {};

class Scanner {
  public:
    Scanner(bool workspace, const Cancel &cancelled) : workspace(workspace), cancelled(cancelled) {}

    Tree run(const Path &source, const Path &destination, const Path &previous) {
        incremental = workspace && !destination.empty() && !previous.empty();
        visit(source, destination, previous, {});
        result.digest = hash.result();
        return std::move(result);
    }

  private:
    bool workspace;
    bool incremental = false;
    const Cancel &cancelled;
    Tree result;
    QCryptographicHash hash{QCryptographicHash::Sha256};
    QByteArray block{256 * 1024, Qt::Uninitialized};
    QByteArray other{256 * 1024, Qt::Uninitialized};

    // An equal timestamp or size alone never proves equality. Compare the live
    // bytes with an earlier backup, even across in-place edits or a damaged backup.
    bool linkIfEqual(QFile &input, const Path &source, const Path &previous, const Path &destination,
                     QCryptographicHash &digest) {
        std::error_code error;
        if (previous.empty() || fs::file_size(previous, error) != fs::file_size(source) || error ||
            fs::equivalent(previous, source, error) || error)
            return false;
#ifndef Q_OS_WIN
        if (fs::status(previous).permissions() != fs::status(source).permissions())
            return false;
#endif
        QFile old;
        if (!openRegular(old, previous))
            return false;
        for (;;) {
            check(cancelled);
            const auto count = input.read(block.data(), block.size());
            if (count < 0 || old.read(other.data(), other.size()) != count ||
                std::memcmp(block.constData(), other.constData(), size_t(count)) != 0)
                return false;
            if (!count)
                break;
            digest.addData(QByteArrayView(block.constData(), count));
        }
        fs::create_hard_link(previous, destination, error);
        return !error;
    }

    void file(const Path &source, const Path &destination, const Path &previous) {
        const auto mtime = fs::last_write_time(source);
        const auto size = fs::file_size(source);
        if (size > uintmax_t(std::numeric_limits<qint64>::max() - result.bytes))
            throw Failure{"Workspace is too large to back up."};
        QFile input;
        bool linked = false;
        if (!openRegular(input, source, &linked))
            throw Failure{"Cannot read " + display(source)};
        if (linked && incremental)
            throw SharedSource{};

        QCryptographicHash digest(QCryptographicHash::Sha256);
        if (!linkIfEqual(input, source, previous, destination, digest)) {
            digest.reset();
            if (input.pos() && !input.seek(0))
                throw Failure{"Cannot reread " + display(source)};
            QFile output(destination);
            if (!destination.empty() && !output.open(QIODevice::NewOnly | QIODevice::WriteOnly))
                throw Failure{"Cannot create " + display(destination) + ". " + output.errorString()};
            qint64 remaining = qint64(size);
            while (remaining > 0) {
                check(cancelled);
                const auto n = input.read(block.data(), std::min<qint64>(remaining, block.size()));
                if (n <= 0)
                    throw Failure{"Cannot read all of " + display(source)};
                digest.addData(QByteArrayView(block.constData(), n));
                if (output.isOpen() && output.write(block.constData(), n) != n)
                    throw Failure{"Cannot write " + display(destination) + ". " + output.errorString()};
                remaining -= n;
            }
            if (output.isOpen()) {
                if (!output.flush())
                    throw Failure{"Cannot finish " + display(destination) + ". " + output.errorString()};
                output.close();
#ifndef Q_OS_WIN
                using Perms = fs::perms;
                fs::permissions(destination,
                                fs::status(source).permissions() &
                                    (Perms::owner_all | Perms::group_all | Perms::others_all));
#endif
                fs::last_write_time(destination, mtime);
            }
        }

        if (type(source) != Type::regular || fs::last_write_time(source) != mtime ||
            fs::file_size(source) != size)
            throw Failure{"File changed while being read. Try again. " + display(source)};
        hash.addData(digest.result());
        result.files++;
        result.bytes += qint64(size);
    }

    void protect(const Path &relative) {
        for (auto dir = relative; !dir.empty(); dir = dir.parent_path())
            result.protectedFolders.insert(dir);
    }

    void visit(const Path &source, const Path &destination, const Path &previous, const Path &relative) {
        check(cancelled);
        if (type(source) != Type::directory)
            throw Failure{"Expected a regular folder at " + display(source)};
        if (!destination.empty() && !fs::create_directory(destination))
            throw Failure{"Destination already exists. " + display(destination)};

        // Sort the individual names as UTF-8 for a cross-platform digest. File
        // contents are streamed. Only directory names and protected paths persist.
        std::vector<std::pair<QByteArray, Path>> entries;
        for (const auto &item : fs::directory_iterator(source)) {
            check(cancelled);
            const auto name = item.path().filename();
            if (excluded(name, relative.empty())) {
                if (!workspace)
                    throw Failure{"Unexpected reserved entry in backup. " + display(item.path())};
                protect(relative);
                continue;
            }
            if (QFileInfo(item.path()).filesystemFilePath() != item.path())
                throw Failure{"Cannot represent a filename in " + display(source)};
            entries.emplace_back(display(name).toUtf8(), name);
        }
        std::sort(entries.begin(), entries.end());
        for (const auto &[encoded, name] : entries) {
            check(cancelled);
            const auto from = source / name;
            const auto to = destination.empty() ? Path() : destination / name;
            const auto kind = type(from);
            if (kind != Type::directory && kind != Type::regular) {
                if (!workspace || kind == Type::not_found)
                    throw Failure{"Unsupported or missing entry in backup. " + display(from)};
                ++result.skipped;
                protect(relative);
                continue;
            }
            // Prefix the name with the node type, terminate it with NUL, then
            // a fixed-size digest for files or a self-delimiting directory tree.
            hash.addData(kind == Type::directory ? QByteArrayView("D") : QByteArrayView("F"));
            hash.addData(encoded);
            hash.addData(QByteArrayView("\0", 1));
            Path prior;
            if (!previous.empty() && type(previous / name) == kind)
                prior = previous / name;
            if (kind == Type::directory)
                visit(from, to, prior, relative / name);
            else
                file(from, to, prior);
        }
        hash.addData(QByteArrayView("E"));
    }
};
} // namespace

Tree scan(const Path &source, bool workspace, const Path &destination, const Path &previous,
          const Cancel &cancelled) {
    try {
        return Scanner(workspace, cancelled).run(source, destination, previous);
    } catch (const SharedSource &) {
        // A manually created live hard link may refer to an archive file under
        // a different name. Restart this private stage without any shared files.
        fs::remove_all(destination);
        return Scanner(workspace, cancelled).run(source, destination, {});
    }
}
} // namespace Backups::Detail
