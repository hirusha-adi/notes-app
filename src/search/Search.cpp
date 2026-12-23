#include "Search.h"
#include "Tags.h"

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
                result += file ? "[^/]" : R"(\S)";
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
        if (!glob && query.mode != Mode::Regex && !query.wholeWord) {
            literal = query.text;
            sensitivity = query.caseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive;
            return;
        }
        QString body = query.text;
        bool whole = query.wholeWord;
        if (glob) {
            Glob parser(body, false);
            const auto compiled = parser.compile();
            error = parser.error;
            whole |= parser.wordWildcard;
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
    QString error, literal;
    Qt::CaseSensitivity sensitivity = Qt::CaseInsensitive;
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
} // namespace Search
