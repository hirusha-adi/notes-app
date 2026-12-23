#include "Tags.h"

#include <QRegularExpression>
#include <QSet>

namespace Tags {

QString normalize(QStringView name) {
    name = name.trimmed();
    if (!name.isValidUtf16())
        return {};
    if (name.startsWith(u'#'))
        name = name.sliced(1);
    static const QRegularExpression valid(
        R"(\A(?=.*[\p{L}\p{N}])[\p{L}\p{N}\p{M}_.+-]+(?:/[\p{L}\p{N}\p{M}_.+-]+)*\z)");
    return valid.matchView(name).hasMatch() ? name.toString().normalized(QString::NormalizationForm_C)
                                            : QString{};
}

namespace {

struct Line {
    int start, end;
    QStringView text;
};

Line nextLine(QStringView source, int pos) {
    int i = pos;
    while (i < source.size() && source[i] != '\n' && source[i] != '\r')
        ++i;
    const auto text = source.sliced(pos, i - pos);
    if (i < source.size() && source[i] == '\r')
        ++i;
    if (i < source.size() && source[i] == '\n')
        ++i;
    return {pos, i, text};
}

struct Item {
    Line line;
    QString name;
    int comment;
};

struct Header {
    int start = 0, close = -1, end = 0;
    int value = -1, valueEnd = 0;
    QString newline = "\n";
    QStringList names;
    QString error;
    QList<Item> items;
    int indent = -1;
};

int commentOffset(QStringView text) {
    for (int i = 0; i < text.size(); ++i)
        if (text[i] == '#' && (!i || text[i - 1].isSpace()))
            return i;
    return text.size();
}

QStringView unquote(QStringView text) {
    if (text.size() >= 2 && (text.front() == '\'' || text.front() == '"') && text.back() == text.front())
        return text.sliced(1, text.size() - 2);
    return text;
}

// Interpret only the small, unambiguous YAML subset used for tag fields.
// Unsupported values and duplicate keys disable editing instead of risking a
// rewrite of anchors, nested structures, multiline strings or another field.
Header parse(QStringView source) {
    Header result;
    if (source.startsWith(QChar::ByteOrderMark))
        result.start = 1;
    source = source.left(qMin<qsizetype>(source.size(), HeaderBytes + 1));
    if (!source.sliced(result.start).startsWith(u"---"))
        return result;
    const auto first = nextLine(source, result.start);
    if (first.text.trimmed() != u"---")
        return result;
    result.newline =
        source.sliced(first.start + first.text.size(), first.end - first.start - first.text.size())
            .toString();
    result.error = "Unsupported YAML. Edit the tags field in Markdown to avoid changing other data.";
    QSet<QString> seen;
    const auto tag = [&](QStringView scalar) {
        if (scalar.trimmed().startsWith(u'#'))
            return QString{};
        const auto name = normalize(unquote(scalar.trimmed()));
        const auto key = name.toCaseFolded();
        if (!name.isEmpty() && !seen.contains(key)) {
            seen.insert(key);
            result.names.append(name);
        }
        return name;
    };
    bool inTags = false, sequence = false, hasKey = false;
    for (int pos = first.end; pos < source.size();) {
        const auto line = nextLine(source, pos);
        pos = line.end;
        const auto text = line.text.trimmed();
        if (text.isEmpty() || text.startsWith(u'#'))
            continue;
        const auto indent = text.data() - line.text.data();
        if (!indent && (text == u"---" || text == u"...")) {
            if (pos > HeaderBytes || source.left(pos).toUtf8().size() > HeaderBytes)
                break;
            result.close = line.start;
            result.end = line.end;
            result.error.clear();
            return result;
        }
        const bool item = text.startsWith(u"- ") || text.startsWith(u"-\t");
        if (indent || item) {
            if (!hasKey)
                return result;
            if (!inTags)
                continue;
            if (!sequence || !item || (result.indent >= 0 && result.indent != indent))
                return result;
            result.indent = indent;
            const int comment = commentOffset(line.text);
            const auto name = tag(line.text.left(comment).sliced(indent + 1));
            if (name.isEmpty())
                return result;
            result.items.append({line, name, comment});
            continue;
        }
        const auto colon = line.text.indexOf(u':');
        if (colon <= 0 || (colon + 1 < line.text.size() && !line.text[colon + 1].isSpace()))
            return result;
        hasKey = true;
        const auto key = unquote(line.text.left(colon).trimmed());
        inTags = key.compare(u"tags", Qt::CaseInsensitive) == 0;
        if (!inTags)
            continue;
        if (result.value >= 0)
            return result;
        result.value = line.start + colon + 1;
        const auto rhs = line.text.sliced(colon + 1);
        auto value = rhs.left(commentOffset(rhs)).trimmed();
        result.valueEnd =
            value.isEmpty() ? result.value : result.value + (value.data() - rhs.data()) + value.size();
        sequence = value.isEmpty();
        if (sequence)
            continue;
        if (value.startsWith(u'[')) {
            if (!value.endsWith(u']'))
                return result;
            value = value.sliced(1, value.size() - 2).trimmed();
            if (value.isEmpty())
                continue;
            if (value.endsWith(u','))
                value.chop(1);
        }
        for (const auto token : value.tokenize(u','))
            if (tag(token).isEmpty())
                return result;
    }
    result.error = "Close the YAML frontmatter within the first 64 KiB to edit tags.";
    return result;
}

QString quoted(const QString &name) {
    // Quoting prevents YAML readers treating numbers, dates or "true" as
    // values of other types. Quote characters are excluded by normalize().
    return '"' + name + '"';
}

} // namespace

QStringList read(QStringView prefix, QString *error) {
    auto header = parse(prefix);
    if (error)
        *error = header.error;
    return header.error.isEmpty() ? header.names : QStringList{};
}

Edit edit(QStringView markdown, const QStringList &names) {
    const auto header = parse(markdown);
    if (!header.error.isEmpty())
        return {0, 0, {}, header.error};
    QStringList desired, values;
    QSet<QString> keep;
    for (const auto &input : names) {
        const auto name = normalize(input);
        if (name.isEmpty())
            return {0, 0, {}, "Enter a tag without spaces or YAML punctuation."};
        const auto key = name.toCaseFolded();
        if (!keep.contains(key)) {
            keep.insert(key);
            desired.append(name);
            values.append(quoted(name));
        }
    }
    if (desired == header.names)
        return {};

    Edit result;
    const auto nl = header.close < 0 && markdown.left(HeaderBytes).contains(u"\r\n") ? QString("\r\n")
                                                                                     : header.newline;
    const auto flow = '[' + values.join(", ") + ']';
    if (header.close < 0) {
        result.offset = header.start;
        result.replacement = "---" + nl + "tags: " + flow + nl + "---" + nl;
    } else if (header.value < 0) {
        result.offset = header.close;
        result.replacement = "tags: " + flow + nl;
    } else if (header.items.isEmpty()) {
        result.offset = header.value;
        result.length = header.valueEnd - header.value;
        result.replacement = " " + flow;
    } else {
        // Retain the exact spelling, spacing and comments on surviving rows.
        result.offset = header.value;
        int pos = result.offset;
        if (desired.isEmpty())
            result.replacement = " []";
        const auto pad = QString(header.indent, ' ');
        for (const auto &item : header.items) {
            result.replacement += markdown.sliced(pos, item.line.start - pos);
            const auto key = item.name.toCaseFolded();
            if (keep.remove(key))
                result.replacement += markdown.sliced(item.line.start, item.line.end - item.line.start);
            else if (item.comment < item.line.text.size())
                result.replacement += pad + item.line.text.sliced(item.comment).toString() + nl;
            pos = item.line.end;
        }
        for (const auto &name : desired)
            if (keep.contains(name.toCaseFolded()))
                result.replacement += pad + "- " + quoted(name) + nl;
        result.length = pos - result.offset;
    }
    const int before = markdown.left(header.end).toUtf8().size();
    const int removed = markdown.sliced(result.offset, result.length).toUtf8().size();
    if (before - removed + result.replacement.toUtf8().size() > HeaderBytes)
        return {0, 0, {}, "The tags would exceed the 64 KiB frontmatter limit."};
    return result;
}

} // namespace Tags
