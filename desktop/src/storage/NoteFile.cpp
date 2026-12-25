#include "NoteFile.h"
#include "history/LocalHistory.h"

#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStringConverter>

#include <filesystem>

namespace {
constexpr qint64 page = NoteFile::PageBytes;
constexpr QByteArrayView utf8Bom("\xef\xbb\xbf", 3);

bool timestamp(const QFileInfo &file, qint64 &result) {
    // QFileInfo's millisecond precision can miss a quick same-size edit.
    std::error_code error;
    const auto time = std::filesystem::last_write_time(file.filesystemFilePath(), error);
    result = time.time_since_epoch().count();
    return !error;
}

// Anchoring each page to a fixed multiple means a jump to an arbitrary
// offset never needs to scan the preceding bytes, even in multi-GB notes.
qint64 boundary(QFile &file, qint64 size, qint64 anchor) {
    constexpr qint64 lookAhead = 16 * 1024;
    if (anchor <= 0)
        return 0;
    if (size - anchor <= lookAhead)
        return size;

    // Include the previous byte so a line starting at anchor stays intact.
    if (!file.seek(anchor - 1))
        return -1;
    const QByteArray bytes = file.read(lookAhead + 1);
    if (bytes.size() != lookAhead + 1)
        return -1;
    for (int i = 0; i < lookAhead; ++i) {
        if (bytes[i] == '\n' || (bytes[i] == '\r' && bytes[i + 1] != '\n'))
            return anchor + i;
    }
    // One very long line. Avoid splitting a UTF-8 code point.
    for (int i = 0; i < 4; ++i) {
        if ((bytes[i + 1] & 0xc0) != 0x80)
            return anchor + i;
    }
    return -1;
}

QString readError() {
    return QStringLiteral("Unable to read the complete note. Check the file and reopen it.");
}
} // namespace

qint64 NoteFile::firstLineNumber(const std::function<bool()> &cancelled) const {
    if (!error.isEmpty() || changedOnDisk())
        return 0;
    if (!start)
        return 1;
    QFile input(path);
    if (!input.open(QIODevice::ReadOnly))
        return 0;

    QByteArray buffer(qMin<qint64>(start, 128 * 1024), Qt::Uninitialized);
    qint64 line = 1;
    bool afterCR = false;
    for (qint64 left = start; left > 0;) {
        if (cancelled && cancelled())
            return 0;
        const auto n = input.read(buffer.data(), qMin<qint64>(left, buffer.size()));
        if (n <= 0)
            return 0;
        // UTF-8 continuation bytes cannot contain CR or LF. Carry the CR
        // state across read boundaries so CRLF only advances one line.
        for (const auto c : QByteArrayView(buffer.constData(), n)) {
            if (c == '\r' || (c == '\n' && !afterCR))
                ++line;
            afterCR = c == '\r';
        }
        left -= n;
    }
    return changedOnDisk() ? 0 : line;
}

bool NoteFile::changedOnDisk() const {
    const QFileInfo file(path);
    qint64 current;
    return !timestamp(file, current) || current != modified || file.size() != size;
}

QByteArray NoteFile::revision() const {
    if (!error.isEmpty() || digest.isEmpty())
        return {};
    const auto metadata = QByteArray::number(start) + ':' + QByteArray::number(end) + ':' +
                          QByteArray::number(size) + ':' + QByteArray::number(modified) + ':';
    return QCryptographicHash::hash(metadata + digest, QCryptographicHash::Sha256).toHex();
}

NoteFile NoteFile::load(const QString &path, qint64 offset, qint64 exactEnd) {
    NoteFile note;
    note.path = path;
    const QFileInfo info(path);
    if (!info.isFile() || !timestamp(info, note.modified)) {
        note.error = QStringLiteral("Cannot find the note or read its metadata.");
        return note;
    }

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        note.error = file.errorString();
        return note;
    }

    note.size = file.size();
    if (exactEnd >= 0) {
        if (offset < 0 || exactEnd < offset || exactEnd > note.size) {
            note.error = readError();
            return note;
        }
        note.start = offset;
        note.end = exactEnd;
        note.readPage(file);
        return note;
    }
    offset = qBound<qint64>(0, offset, qMax<qint64>(0, note.size - 1));
    qint64 anchor = offset / page * page;
    note.start = boundary(file, note.size, anchor);
    if (note.start > offset) {
        // The requested byte precedes the first line break after anchor.
        note.end = note.start;
        note.start = boundary(file, note.size, anchor - page);
    } else {
        note.end = boundary(file, note.size, anchor + page);
    }
    note.readPage(file);
    return note;
}

NoteFile NoteFile::adjacent(bool forward) const {
    if (!error.isEmpty() || (forward ? end >= size : start == 0))
        return *this;

    NoteFile result = *this;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        result.error = file.errorString();
        return result;
    }
    if (forward) {
        if (end != start)
            result.earlier.append(start);
        result.start = end;
        const qint64 next = ((end + page / 2) / page + 1) * page;
        result.end = later.isEmpty() ? boundary(file, size, next) : result.later.takeLast();
    } else {
        if (end != start)
            result.later.append(end);
        result.end = start;
        result.start = earlier.isEmpty() ? previous : result.earlier.takeLast();
    }
    result.readPage(file);
    return result;
}

void NoteFile::readPage(QFile &file) {
    previous = earlier.isEmpty() ? boundary(file, size, (start / page - 1) * page) : earlier.last();
    // A very long line can span sections. Check the preceding byte without
    // loading the previous section or including that byte in the editable text.
    char prior = '\n';
    if (previous < 0 || start < 0 || end < start || !file.seek(start ? start - 1 : 0) ||
        (start && !file.getChar(&prior))) {
        error = readError();
        return;
    }
    startsMidLine = prior != '\n' && prior != '\r';
    const QByteArray bytes = file.read(end - start);
    if (bytes.size() != end - start || changedOnDisk()) {
        error = readError();
        return;
    }

    bom = start == 0 && bytes.startsWith(utf8Bom);
    QStringDecoder decoder(QStringDecoder::Utf8,
                           QStringDecoder::Flag::Stateless | QStringDecoder::Flag::ConvertInitialBom);
    text = decoder(QByteArrayView(bytes).sliced(bom ? utf8Bom.size() : 0));
    if (decoder.hasError() || text.contains(QChar::Null)) {
        error = QStringLiteral("Only UTF-8 text notes can be opened. The file was left untouched.");
        text.clear();
        return;
    }
    digest = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);

    lineEnding = QStringLiteral("\n");
    if (text.contains('\r')) {
        if (text.contains(QStringLiteral("\r\n"))) {
            lineEnding = QStringLiteral("\r\n");
            text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        } else if (!text.contains('\n')) {
            lineEnding = QStringLiteral("\r");
        }
        text.replace('\r', '\n');
    }
}

namespace {
QString copySpan(QFile &source, QSaveFile &target, qint64 offset, qint64 count) {
    if (!count)
        return {};
    if (!source.seek(offset))
        return readError();
    QByteArray buffer(qMin<qint64>(count, 1024 * 1024), Qt::Uninitialized);
    while (count > 0) {
        const qint64 chunk = qMin<qint64>(count, buffer.size());
        if (source.read(buffer.data(), chunk) != chunk)
            return readError();
        if (target.write(buffer.constData(), chunk) != chunk)
            return target.errorString();
        count -= chunk;
    }
    return {};
}
} // namespace

NoteFile NoteFile::save(const QString &updatedText, bool force, const QString &workspace, bool checkpoint) const {
    NoteFile result = *this;
    auto fail = [&](const QString &message) {
        result.error = message;
        return result;
    };
    if (!error.isEmpty() || digest.isEmpty())
        return fail(QStringLiteral("Cannot save an unreadable note."));
    if (!updatedText.isValidUtf16() || updatedText.contains(QChar::Null))
        return fail(
            QStringLiteral("The note contains invalid text. Remove invalid characters to save."));

    // A changed file may have different page boundaries. Even an explicit
    // overwrite must never splice a page into unrelated surrounding text.
    const bool verify = !force || paged();
    const QString conflict =
        paged()
            ? QStringLiteral(
                  "The file changed on disk. Copy your edits and reopen it before continuing.")
            : QStringLiteral("The file changed on disk. Reopen it or explicitly overwrite the changes.");
    QFile source(path);
    if (verify) {
        if (changedOnDisk())
            return fail(conflict);
        if (!source.open(QIODevice::ReadOnly) || !source.seek(start))
            return fail(source.errorString());
        // Catch same-size overwrites even on coarse filesystems.
        const QByteArray original = source.read(end - start);
        if (original.size() != end - start ||
            QCryptographicHash::hash(original, QCryptographicHash::Sha256) != digest)
            return fail(conflict);
        if (updatedText == text)
            return result;
    }

    QString normalized = updatedText;
    if (lineEnding != QStringLiteral("\n"))
        normalized.replace(QStringLiteral("\n"), lineEnding);
    QByteArray encoded = normalized.toUtf8();
    if (bom)
        encoded.prepend(utf8Bom);

    QSaveFile target(path);
    if (!target.open(QIODevice::WriteOnly))
        return fail(target.errorString());
    if (const QString error = copySpan(source, target, 0, start); !error.isEmpty())
        return fail(error);
    if (target.write(encoded) != encoded.size())
        return fail(target.errorString());
    if (const QString error = copySpan(source, target, end, size - end); !error.isEmpty())
        return fail(error);

    source.close(); // Allow Windows to replace the original file.
    if (verify && changedOnDisk())
        return fail(conflict);
    if (!workspace.isEmpty() && (verify || QFileInfo::exists(path))) {
        const auto error = LocalHistory::capture(workspace, path, checkpoint || force);
        if (!error.isEmpty())
            return fail("Could not save local history. " + error);
        if (verify && changedOnDisk())
            return fail(conflict);
    }
    if (!target.commit())
        return fail(target.errorString());

    result.text = updatedText;
    const qint64 delta = encoded.size() - (end - start);
    result.end += delta;
    result.size += delta;
    for (auto &offset : result.later)
        offset += delta;
    result.digest = QCryptographicHash::hash(encoded, QCryptographicHash::Sha256);
    if (!timestamp(QFileInfo(path), result.modified))
        return fail(
            QStringLiteral("Saved, but unable to check the note's timestamp. Please reopen it."));
    return result;
}
