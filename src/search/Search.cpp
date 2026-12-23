#include "Search.h"
#include "Tags.h"
#include "workspace/Vault.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QSet>
#include <QStringConverter>

#include <QFileInfo>
#include <QRegularExpression>

namespace Search {
namespace {
constexpr int maxPattern = 4096;
using Regex = QRegularExpression;

bool special(QChar ch) { return QStringView(u"*?[{").contains(ch); }

// Translate globs without expanding the Cartesian product of brace alternatives.
// A file glob is anchored. A text glob searches within a line, with wildcards
// confined to a word, so *est selects "test" but not "testing" or surrounding text.
class Glob {
  public:
    Glob(QStringView pattern, bool file) : pattern(pattern), file(file) {}

    QString compile() {
        QString result;
        int braces = 0;
        while (at < pattern.size() && error.isEmpty()) {
            const auto ch = pattern[at++];
            if (ch == '\\') {
                if (at == pattern.size())
                    error = "Escape the trailing backslash or use literal search.";
                else
                    result += escaped(pattern[at++]);
            } else if (ch == '*') {
                wordWildcard = true;
                const auto first = at - 1;
                while (at < pattern.size() && pattern[at] == '*')
                    ++at;
                if (file && at - first > 1) {
                    if (at < pattern.size() && pattern[at] == '/') {
                        ++at;
                        result += "(?:[^/]+/)*";
                    } else {
                        result += ".*";
                    }
                } else {
                    result += file ? "[^/]*" : R"(\w*)";
                }
            } else if (ch == '?') {
                result += file ? "[^/]" : ".";
            } else if (ch == '[') {
                result += characterClass();
            } else if (ch == '{') {
                if (++braces > 16)
                    error = "Too many nested glob alternatives.";
                result += "(?:";
            } else if (ch == '}' && braces) {
                --braces;
                result += ')';
            } else if (ch == ',' && braces) {
                result += '|';
            } else {
                result += escaped(ch);
            }
        }
        if (braces && error.isEmpty())
            error = "Close each glob alternative with }.";
        return result;
    }

    QString error;
    bool wordWildcard = false;

  private:
    static QString escaped(QChar ch) {
        return QStringView(u"\\.^$|?*+()[]{}").contains(ch) ? '\\' + QString(ch) : QString(ch);
    }

    QString characterClass() {
        QString result = file ? "(?!/)[" : "[";
        if (at < pattern.size() && (pattern[at] == '!' || pattern[at] == '^')) {
            ++at;
            result += '^';
        }
        const auto first = at;
        while (at < pattern.size()) {
            auto ch = pattern[at++];
            if (ch == ']' && at > first + 1)
                return result + ']';
            if (ch == '\\' && at < pattern.size()) {
                ch = pattern[at++];
                if (ch == '-')
                    result += '\\';
            } else if (ch == '[' && at < pattern.size() && pattern[at] == ':') {
                const auto end = pattern.indexOf(u":]", at + 1);
                if (end >= 0) {
                    result += pattern.sliced(at - 1, end + 3 - at);
                    at = end + 2;
                    continue;
                }
            }
            result += escaped(ch);
        }
        error = "Close each glob character class with ].";
        return {};
    }

    QStringView pattern;
    bool file;
    qsizetype at = 0;
};

// The PCRE2 limits also apply to explicitly supplied regexes. A limit failure
// must surface as a search error, since a partial result is unsafe to replace.
Regex compile(const QString &body, bool sensitive, QString &error) {
    auto options = Regex::PatternOptions(Regex::UseUnicodePropertiesOption);
    if (!sensitive)
        options |= Regex::CaseInsensitiveOption;
    Regex regex("(*LIMIT_MATCH=1000000)(*LIMIT_DEPTH=500)(*NOTEMPTY)" + body, options);
    if (!regex.isValid() && error.isEmpty())
        error = regex.errorString();
    return regex;
}

// Only top-level commas separate filters. Escaped commas and commas inside
// bracket classes or nested alternatives are part of the glob.
QStringList filters(QStringView source) {
    QStringList list;
    qsizetype first = 0;
    int braces = 0;
    bool inClass = false;
    for (qsizetype i = 0; i < source.size(); ++i) {
        const auto ch = source[i];
        if (ch == '\\')
            ++i;
        else if (inClass)
            inClass = ch != ']';
        else if (ch == '[')
            inClass = true;
        else if (ch == '{')
            ++braces;
        else if (ch == '}' && braces)
            --braces;
        else if (ch == ',' && !braces) {
            list << source.sliced(first, i - first).trimmed().toString();
            first = i + 1;
        }
    }
    list << source.sliced(first).trimmed().toString();
    list.removeAll(QString());
    return list;
}

class Paths {
  public:
    Paths() = default;
    Paths(const QString &input, bool sensitive, QString &error) {
        QStringList names, paths;
        for (QString pattern : filters(input)) {
            const bool full = pattern.contains('/');
            if (pattern.startsWith("./"))
                pattern.remove(0, 2);
            else if (pattern.startsWith('/'))
                pattern.remove(0, 1);
            if (pattern.endsWith('/'))
                pattern += "**";
            Glob glob(pattern, true);
            (full ? paths : names) << glob.compile();
            if (!glob.error.isEmpty()) {
                error = glob.error;
                return;
            }
        }
        auto fill = [&](const QStringList &alternatives, Regex &re) {
            if (!alternatives.isEmpty())
                re = compile(R"(\A(?:)" + alternatives.join('|') + R"()\z)", sensitive, error);
        };
        fill(names, name);
        fill(paths, path);
    }

    bool empty() const { return name.pattern().isEmpty() && path.pattern().isEmpty(); }

    bool matches(const QString &relative) const {
        if (!path.pattern().isEmpty() && path.match(relative).hasMatch())
            return true;
        if (name.pattern().isEmpty())
            return false;
        const auto file = QStringView(relative).sliced(relative.lastIndexOf('/') + 1);
        const auto dot = file.lastIndexOf('.');
        return name.matchView(file).hasMatch() ||
               (dot > 0 && name.matchView(file.first(dot)).hasMatch());
    }

  private:
    Regex name, path;
};

struct Plan {
    explicit Plan(const Query &query) {
        for (const auto &field : {query.text, query.include, query.exclude, query.tags}) {
            if (field.size() > maxPattern || field.contains(QChar::Null) || field.contains('\r') ||
                field.contains('\n') || !field.isValidUtf16()) {
                error = "Use one line of up to 4096 characters per search field.";
                return;
            }
        }
        include = Paths(query.include, query.caseSensitive, error);
        exclude = Paths(query.exclude, query.caseSensitive, error);
        for (const auto &tag : query.tags.split(Regex(R"([\s,]+)"), Qt::SkipEmptyParts)) {
            const auto name = Tags::normalize(tag);
            if (name.isEmpty()) {
                error = "Enter tag names separated by spaces or commas.";
                return;
            }
            tags << name;
        }
        if (!error.isEmpty() || query.text.isEmpty())
            return;

        const bool glob = query.mode == Mode::Glob && hasMagic(query.text);
        // Compile even a literal once. Qt's case-insensitive indexOf can
        // miss non-BMP needles in long strings and scans the whole prefix.
        requireLine = query.mode == Mode::Regex;
        QString body = query.text;
        bool whole = query.wholeWord;
        if (glob) {
            Glob parser(body, false);
            const auto compiled = parser.compile();
            error = parser.error;
            whole |= parser.wordWildcard;
            requireLine = parser.wordWildcard;
            body = compiled;
        } else if (query.mode != Mode::Regex) {
            body = Regex::escape(body);
        }
        if (whole)
            body = R"((?<!\w)(?:)" + body + R"()(?!\w))";
        expression = compile(body, query.caseSensitive, error);
    }

    Paths include, exclude;
    QStringList tags;
    QString error;
    bool requireLine = false;
    Regex expression;
};
} // namespace

QString validate(const Query &query) { return Plan(query).error; }

bool hasMagic(const QString &pattern) {
    for (const auto ch : pattern)
        if (special(ch) || ch == '\\')
            return true;
    return false;
}

bool matchesPath(const QString &relative, const QString &pattern) {
    if (pattern.isEmpty() || pattern.size() > maxPattern)
        return false;
    // Quick switching compares many paths against the same query.
    thread_local QString previous;
    thread_local Paths cached;
    if (previous != pattern) {
        QString error;
        cached = Paths(pattern, false, error);
        if (!error.isEmpty())
            cached = {};
        previous = pattern;
    }
    return cached.matches(relative);
}

namespace {
constexpr int blockBytes = 128 * 1024;
constexpr int overlap = 32 * 1024;
constexpr int maxLine = 8 * 1024 * 1024;

bool visible(const QString &relative) {
    if (!Vault::isMarkdown(relative) || QDir::isAbsolutePath(relative) || relative.contains('\\') ||
        relative.contains(QChar::Null))
        return false;
    for (const auto part : QStringView(relative).tokenize(u'/'))
        if (part.isEmpty() || part.startsWith('.') || part.compare(u"_images", Qt::CaseInsensitive) == 0)
            return false;
    return relative.section('/', 0, 0).compare("_backups", Qt::CaseInsensitive) != 0;
}

// End a read on a UTF-8 scalar boundary. Defer a trailing CR so the next
// read can distinguish CRLF from an isolated carriage return.
qsizetype completeBytes(QByteArrayView bytes) {
    if (bytes.isEmpty())
        return 0;
    if (bytes.back() == '\r')
        return bytes.size() - 1;
    auto start = bytes.size() - 1;
    while (start > 0 && (bytes[start] & 0xc0) == 0x80 && bytes.size() - start < 4)
        --start;
    const uchar lead = bytes[start];
    const int width = lead >= 0xf0 ? 4 : lead >= 0xe0 ? 3 : lead >= 0xc0 ? 2 : 1;
    return bytes.size() - start < width ? start : bytes.size();
}

qsizetype utf8Size(QStringView text) {
    qsizetype n = 0;
    for (const auto ch : text)
        n += ch.unicode() <= 0x7f ? 1 : ch.unicode() <= 0x7ff || ch.isSurrogate() ? 2 : 3;
    return n;
}

qsizetype boundary(QStringView text, qsizetype pos) {
    return pos - int(pos < text.size() && text[pos].isLowSurrogate());
}

void snippet(Hit &hit, QStringView line, qsizetype at, qsizetype end) {
    auto left = boundary(line, qMax<qsizetype>(0, at - 44));
    auto right = boundary(line, qMin(line.size(), at + 120));
    while (left < at && line[left].isSpace())
        ++left;
    while (right > end && line[right - 1].isSpace())
        --right;
    hit.snippet = line.sliced(left, right - left).toString();
    hit.start = at - left;
    hit.span = qMin(end, right) - at;
    hit.characters = end - at;
    if (right < end)
        hit.snippet += QChar(0x2026);
}

// One scanner per file. A long line keeps its look-behind and a suffix for
// matches crossing the read boundary, never a growing copy of the file.
class Scanner {
  public:
    Scanner(const Plan &plan, const QString &path, Report &report,
            const std::function<bool()> &cancelled, int limit)
        : plan(plan), path(path), report(report), cancelled(cancelled), limit(limit) {}

    bool scan(QFile &file) {
        const auto initial = report.hits.size();
        QCryptographicHash digest(QCryptographicHash::Sha256);
        const auto size = file.size();
        const bool filesOnly = plan.expression.pattern().isEmpty();
        do {
            if (stop())
                return false;
            const bool first = !file.pos();
            const auto raw = file.read(filesOnly ? Tags::HeaderBytes + 1 : blockBytes);
            if (raw.isEmpty() && file.pos() != size)
                return false;
            if (first) {
                if (filesOnly || !plan.tags.isEmpty()) {
                    const auto names = Tags::read(QString::fromUtf8(
                        raw.first(qMin<qsizetype>(raw.size(), Tags::HeaderBytes + 1))));
                    for (const auto &tag : plan.tags)
                        if (!names.contains(tag, Qt::CaseInsensitive))
                            return true;
                    if (filesOnly) {
                        if (report.hits.size() == limit) {
                            report.truncated = true;
                        } else {
                            Hit hit;
                            hit.path = path;
                            hit.actualTags = names;
                            report.hits.append(std::move(hit));
                        }
                        return true;
                    }
                }
                if (raw.startsWith("\xef\xbb\xbf"))
                    offset = 3;
            }
            digest.addData(raw);
            if (!report.truncated) {
                const auto start = first ? offset : 0;
                tail.append(QByteArrayView(raw).sliced(start));
                if (!batch(file.pos() >= size))
                    return false;
            }
            if (report.truncated && initial == report.hits.size())
                return true;
        } while (file.pos() < size);
        if (file.pos() != size || file.size() != size)
            return false;
        if (initial < report.hits.size()) {
            const auto hash = digest.result();
            for (auto i = initial; i < report.hits.size(); ++i)
                report.hits[i].digest = hash;
        }
        return true;
    }

  private:
    bool stop() {
        if (cancelled && cancelled()) {
            report.error = "Search cancelled.";
            return true;
        }
        return false;
    }

    bool next(QStringView line, qsizetype &at, qsizetype &end) {
        // The stateless decoder validated the complete UTF-16 buffer. Do
        // not revalidate an entire giant line for every individual match.
        const auto match = plan.expression.matchView(line, at, Regex::NormalMatch,
                                                     Regex::DontCheckSubjectStringMatchOption);
        if (!match.isValid()) {
            report.error = "The pattern is too complex. Try a simpler search.";
            return false;
        }
        if (!match.hasMatch())
            return false;
        at = match.capturedStart();
        end = match.capturedEnd();
        if (end <= at || boundary(line, at) != at || boundary(line, end) != end) {
            report.error = "Use a pattern that matches complete characters.";
            return false;
        }
        return true;
    }

    bool batch(bool last) {
        auto bytes = last ? tail.size() : completeBytes(tail);
        if (plan.requireLine) {
            // An arbitrary regex or a * glob can inspect an entire line.
            // Never treat a buffer boundary as an end-of-line assertion.
            if (bytes > maxLine) {
                const auto prefix = QByteArrayView(tail).first(maxLine + 1);
                if (!prefix.contains('\r') && !prefix.contains('\n')) {
                    report.error =
                        "A line exceeds 8 MiB. Try literal search or a shell pattern without *.";
                    return false;
                }
            }
            if (!last) {
                // Only look for new separators, plus a previously deferred CR.
                const auto added =
                    QByteArrayView(tail).first(bytes).last(qMin<qsizetype>(bytes, blockBytes + 4));
                const auto cut = qMax(added.lastIndexOf('\r'), added.lastIndexOf('\n'));
                if (cut < 0)
                    return true;
                bytes -= added.size() - cut - 1;
            }
        }
        QStringDecoder decoder(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless |
                                                         QStringDecoder::Flag::ConvertInitialBom);
        const QString text = decoder(QByteArrayView(tail).first(bytes));
        if (decoder.hasError() || text.contains(QChar::Null))
            return false;
        const QStringView view(text);
        qsizetype counted = 0;
        qint64 disk = offset;
        // Count UTF-8 bytes incrementally. Slicing the prefix afresh per hit
        // would make a long, match-dense line quadratic.
        auto byteAt = [&](qsizetype pos) {
            disk += utf8Size(view.sliced(counted, pos - counted));
            counted = pos;
            return disk;
        };
        qsizetype pos = 0;
        qsizetype probe = 0, probeEnd;
        // Reject an entire block in one pass on a literal or fixed-width
        // shell search. Only matching blocks need per-line PCRE calls.
        const bool candidate = plan.requireLine || next(view, probe, probeEnd);
        if (!report.error.isEmpty())
            return false;
        while (pos < text.size()) {
            qsizetype stopAt = pos;
            while (stopAt < view.size() && view[stopAt] != '\r' && view[stopAt] != '\n')
                ++stopAt;
            const auto line = view.sliced(pos, stopAt - pos);
            const bool partial = stopAt == text.size() && !last;
            auto until =
                partial ? boundary(line, qMax<qsizetype>(0, line.size() - overlap)) : line.size();
            qsizetype at = skip, end;
            while (candidate && at < until && next(line, at, end) && at < until) {
                if (stop())
                    return false;
                if (report.hits.size() == limit) {
                    report.truncated = true;
                    return true;
                }
                Hit hit;
                hit.path = path;
                hit.offset = byteAt(pos + at);
                hit.length = byteAt(pos + end) - hit.offset;
                hit.line = lineNumber;
                hit.column = qMin<qint64>(INT_MAX, column + at);
                snippet(hit, line, at, end);
                report.hits.append(std::move(hit));
                at = end;
                until = qMax(until, end);
            }
            if (!report.error.isEmpty())
                return false;
            if (partial) {
                // Retain word boundaries and a little preceding snippet
                // context. Already reported matches cannot be revisited.
                until = qMax(until, skip);
                const auto consumed = boundary(line, qMax<qsizetype>(0, until - 256));
                skip = until - consumed;
                column += consumed;
                const auto bytesUsed = utf8Size(view.first(pos + consumed));
                offset += bytesUsed;
                tail.remove(0, bytesUsed);
                return true;
            }
            skip = column = 0;
            ++lineNumber;
            pos = stopAt + 1;
            if (pos < view.size() && view[stopAt] == '\r' && view[pos] == '\n')
                ++pos;
        }
        tail.remove(0, bytes);
        offset += bytes;
        return true;
    }

    const Plan &plan;
    const QString &path;
    Report &report;
    const std::function<bool()> &cancelled;
    int limit;
    QByteArray tail;
    qint64 offset = 0, lineNumber = 1, column = 0;
    qsizetype skip = 0;
};
} // namespace

Report run(const QString &root, const QStringList &notes, const Query &query,
           const std::function<bool()> &cancelled, int limit) {
    const Plan plan(query);
    Report report;
    report.error = plan.error;
    if (!report.error.isEmpty())
        return report;
    const auto canonical = QFileInfo(root).canonicalFilePath();
    if (canonical.isEmpty() || Vault::isBackupPath({}, canonical)) {
        report.error = "Choose a valid workspace folder.";
        return report;
    }
    const QDir folder(canonical);
    QSet<QString> seen;
    for (const auto &path : notes) {
        if (cancelled && cancelled()) {
            report.error = "Search cancelled.";
            break;
        }
        if (!visible(path) || seen.contains(path) ||
            (!plan.include.empty() && !plan.include.matches(path)) || plan.exclude.matches(path))
            continue;
        seen.insert(path);
        const QFileInfo info(folder.filePath(path));
        QFile file(info.filePath());
        // A scan result might be stale, including directories replaced by
        // symlinks between indexing and search.
        if (!info.isFile() || info.isSymLink() || info.canonicalFilePath() != info.filePath() ||
            !file.open(QIODevice::ReadOnly)) {
            ++report.skipped;
            continue;
        }
        const auto initial = report.hits.size();
        Scanner scanner(plan, path, report, cancelled, qMax(0, limit));
        if (!scanner.scan(file)) {
            report.hits.resize(initial);
            ++report.skipped;
        }
        if (report.truncated || !report.error.isEmpty())
            break;
    }
    if (!report.error.isEmpty())
        report.hits.clear();
    return report;
}
} // namespace Search
