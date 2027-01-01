#include "MarkdownLayout.h"
#include "EditorPreferences.h"
#include "ui/Colors.h"

#include <QFontDatabase>
#include <QRegularExpression>
#include <QTextDocument>

namespace {

using Formats = QList<QTextLayout::FormatRange>;
constexpr int quoteInset = 15;

QTextCharFormat monospace(int bodyPixels) {
    static const auto family = QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
    QTextCharFormat format;
    format.setFontFamilies({family});
    format.setProperty(QTextFormat::FontPixelSize, bodyPixels - 1);
    return format;
}

QTextCharFormat marker(bool hide) {
    QTextCharFormat format;
    format.setForeground(hide ? Qt::transparent : Ui::colors().muted);
    if (hide) {
        format.setProperty(QTextFormat::FontPixelSize, 1);
        format.setFontLetterSpacingType(QFont::PercentageSpacing);
        format.setFontLetterSpacing(1);
    }
    return format;
}

void formatCode(Formats &formats, const QString &line, bool fence, int bodyPixels) {
    const auto &theme = Ui::colors();
    auto base = monospace(bodyPixels);
    base.setBackground(theme.codeBg);
    base.setForeground(fence ? theme.accent : theme.text);
    formats.append({0, int(line.size()), base});
    if (fence || line.size() > 16384)
        return;

    // Lightweight language-independent highlighting for common fenced snippets.
    static const QRegularExpression tokens(
        R"re((//.*|#\s.*|--\s.*)|("(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*')|\b(\d+(?:\.\d+)?|true|false|null|None|True|False)\b|\b(as|async|await|break|case|class|const|continue|def|do|else|enum|export|fn|for|from|function|if|import|in|let|new|return|static|struct|switch|throw|try|type|var|void|while|yield)\b|\b(\w+)(?=\s*\())re");
    auto matches = tokens.globalMatch(line);
    const QColor colors[]{theme.muted, theme.green, theme.orange, theme.accent, theme.blue};
    while (matches.hasNext()) {
        const auto match = matches.next();
        QTextCharFormat format;
        format.setForeground(colors[match.lastCapturedIndex() - 1]);
        formats.append({int(match.capturedStart()), int(match.capturedLength()), format});
    }
}

void formatInline(Formats &formats, const QString &line, bool hide, int bodyPixels, int start,
                  int offset = 0, int depth = 0) {
    if (line.size() > 16384)
        return;
    static const QRegularExpression tokens(
        R"re((?<!\\)(`[^`]+`|\[\[[^\]]+\]\]|!?\[[^\]]*\]\([^)]+\)|\*\*[^*]+\*\*|__[^_]+__|~~[^~]+~~|==[^=]+==|\*[^*\s][^*]*\*|(?<!\w)_[^_\s][^_]*_(?!\w)|(?<!\w)#[\p{L}\p{N}_/-]+))re");
    auto matches = tokens.globalMatch(line, start);
    const auto &theme = Ui::colors();
    const auto delimiter = marker(hide);
    while (matches.hasNext()) {
        const auto match = matches.next();
        const auto token = match.capturedView();
        const int pos = offset + match.capturedStart();
        const int length = token.size();
        int left = 1, right = 1;
        QTextCharFormat format;
        if (token.startsWith(u'`')) {
            format = monospace(bodyPixels);
            format.setBackground(theme.codeBg);
            format.setForeground(theme.code);
        } else if (token.startsWith(u'#')) {
            left = right = 0;
            format.setForeground(theme.link);
            format.setBackground(theme.surface);
        } else if (token.startsWith(u'[') || token.startsWith(u'!')) {
            QString target;
            if (token.startsWith(u"[[") && token.endsWith(u"]]")) {
                const auto wiki = token.sliced(2, length - 4);
                const int pipe = wiki.indexOf('|');
                left = pipe < 0 ? 2 : 3 + pipe;
                right = 2;
                target = wiki.first(pipe < 0 ? wiki.size() : pipe).toString();
            } else {
                left = token.startsWith(u'!') ? 2 : 1;
                const int split = token.indexOf(u"](");
                right = length - split;
                target = token.sliced(split + 2, right - 3).toString();
                if (split == left || left == 2)
                    left = right = 0;
            }
            format.setAnchor(true);
            format.setAnchorHref(target);
            format.setFontUnderline(true);
            format.setForeground(theme.link);
        } else if (token.startsWith(u"~~")) {
            left = right = 2;
            format.setFontStrikeOut(true);
            format.setForeground(theme.muted);
        } else if (token.startsWith(u"==")) {
            left = right = 2;
            format.setBackground(theme.highlight);
        } else if (token.startsWith(u"**") || token.startsWith(u"__")) {
            left = right = 2;
            format.setFontWeight(QFont::Bold);
            format.setForeground(theme.heading);
        } else {
            format.setFontItalic(true);
        }

        if (left)
            formats.append({pos, left, delimiter});
        if (right)
            formats.append({pos + length - right, right, delimiter});
        const int body = length - left - right;
        if (body <= 0)
            continue;
        formats.append({pos + left, body, format});
        // Nested markup such as **[[Agenda]]** should still be interactive.
        // Keep code spans and link targets literal.
        if (depth < 3 && left && !format.isAnchor() && !token.startsWith(u'`')) {
            formatInline(formats, token.sliced(left, body).toString(), hide, bodyPixels, 0, pos + left,
                         depth + 1);
        }
    }
}

Formats highlight(MarkdownBlock &style, const QString &line) {
    Formats formats;
    if (line.isEmpty())
        return formats;
    if (style.code || style.fence) {
        formatCode(formats, line, style.fence, style.bodyPixels);
        return formats;
    }

    const bool hide = style.preview && !style.active;
    const auto &theme = Ui::colors();
    const int length = line.size();
    if (style.preview && (style.image = Images::parse(line))) {
        auto format = style.active ? monospace(style.bodyPixels) : marker(true);
        if (style.active)
            format.setForeground(theme.link);
        formats.append({0, length, format});
        return formats;
    }

    int start = 0;
    static const QRegularExpression heading(R"(^(#{1,6})\s+)");
    static const QRegularExpression list(R"(^(\s*)([-*+]|\d+[.)])\s+(?:\[([xX ])\]\s+)?)");
    static const QRegularExpression divider(R"(^\s*(?:-{3,}|\*{3,}|_{3,})\s*$)");
    if (const auto match = heading.match(line); match.hasMatch()) {
        const int size = EditorPreferences::headingSize(match.capturedLength(1), style.bodyPixels);
        start = match.capturedLength();
        QTextCharFormat text;
        text.setProperty(QTextFormat::FontPixelSize, size);
        text.setFontWeight(QFont::Bold);
        text.setForeground(theme.heading);
        formats.append({0, length, text});
        formats.append({0, start, marker(hide)});
    } else if (const auto item = list.match(line); item.hasMatch()) {
        start = item.capturedLength();
        style.markerStart = item.capturedStart(2);
        const bool task = item.capturedStart(3) != -1;
        const bool bullet = item.capturedLength(2) == 1;
        QTextCharFormat prefix;
        prefix.setForeground(theme.muted);
        if (hide && (task || bullet)) {
            const bool checked = task && item.capturedView(3) != u" ";
            style.marker =
                task ? checked ? MarkdownBlock::Done : MarkdownBlock::Task : MarkdownBlock::Dot;
            prefix.setForeground(Qt::transparent);
            // Reserve the same scaled marker width used to paint bullets and checkboxes.
            prefix.setProperty(QTextFormat::FontPixelSize, 1);
            prefix.setFontLetterSpacingType(QFont::AbsoluteSpacing);
            const auto markerWidth = style.bodyPixels * (task ? 1.25 : 1.0);
            prefix.setFontLetterSpacing(markerWidth / (start - style.markerStart));
            if (checked) {
                QTextCharFormat done;
                done.setFontStrikeOut(true);
                done.setForeground(theme.muted);
                formats.append({start, length - start, done});
            }
        }
        formats.append({style.markerStart, start - style.markerStart, prefix});
    } else if (line.startsWith('>')) {
        start = line.startsWith("> ") ? 2 : 1;
        style.marker = style.preview ? MarkdownBlock::Quote : MarkdownBlock::None;
        // Collapse the delimiter and optional space. The layout reserves the
        // quote inset on every row, including the first one.
        auto prefix = marker(hide && length > start);
        prefix.setForeground(hide ? Qt::transparent : theme.accent);
        formats.append({0, start, prefix});
        QTextCharFormat quote;
        quote.setForeground(theme.quote);
        formats.append({start, length - start, quote});
    } else if (divider.match(line).hasMatch()) {
        style.marker = hide ? MarkdownBlock::Rule : MarkdownBlock::None;
        formats.append({0, length, marker(hide)});
        return formats;
    }
    formatInline(formats, line, hide, style.bodyPixels, start);
    return formats;
}

} // namespace

MarkdownLayout::MarkdownLayout(QTextDocument *doc) : QPlainTextDocumentLayout(doc) {
    sizeUpdate.setSingleShot(true);
    connect(&sizeUpdate, &QTimer::timeout, this, [this] { emit documentSizeChanged(documentSize()); });
    connect(doc, &QTextDocument::contentsChange, this, [this, doc](int from) {
        const int first = std::max(0, doc->findBlock(from).blockNumber());
        scanned = std::min(first, scanned);
        while (!fences.empty() && fences.back().block >= first)
            fences.pop_back();
    });
}

void MarkdownLayout::updateTheme() {
    // Keep the existing fence index, selections and undo history. Cached blocks
    // pick up the new colors only when the viewport needs them again.
    const auto current = Ui::scheme();
    if (scheme != current) {
        scheme = current;
        ++themeRevision;
    }
}

void MarkdownLayout::scanTo(int blockNumber) const {
    if (blockNumber < scanned)
        return;
    // Only fence transitions need to be remembered to jump to arbitrary scroll positions.
    auto block = document()->findBlockByNumber(scanned);
    while (block.isValid() && scanned <= blockNumber) {
        if (block.length() >= 4) {
            const auto line = block.text();
            auto trimmed = QStringView(line).trimmed();
            if (trimmed.startsWith(u"```") || trimmed.startsWith(u"~~~")) {
                if (fences.isEmpty() || fences.back().delimiter.isEmpty()) {
                    int count = 3;
                    while (count < trimmed.size() && trimmed[count] == trimmed[0])
                        ++count;
                    fences.append({scanned, trimmed.first(count).toString()});
                } else if (trimmed.startsWith(fences.back().delimiter) &&
                           trimmed.count(trimmed.front()) == trimmed.size()) {
                    fences.append(Fence{scanned, {}});
                }
            }
        }
        block = block.next();
        ++scanned;
    }
}

const MarkdownBlock *MarkdownLayout::prepare(QTextBlock block) const {
    if (mode == EditingMode::MarkdownOnly) {
        // Retire presentation data lazily as blocks enter the viewport. In
        // this mode we do not need to tokenize text or scan for code fences.
        if (block.userData()) {
            block.setUserData(nullptr);
            auto *layout = block.layout();
            layout->clearFormats();
            layout->clearLayout();
        }
        return nullptr;
    }
    const bool live = mode == EditingMode::Live;
    const int number = block.blockNumber();
    scanTo(number);
    const auto next =
        std::upper_bound(fences.cbegin(), fences.cend(), number,
                         [](int number, const Fence &fence) { return number < fence.block; });
    const bool fence = next != fences.cbegin() && (next - 1)->block == number;
    const bool code = next != fences.cbegin() && !(next - 1)->delimiter.isEmpty();
    const bool active = live && activeBlock == number;
    const int bodyPixels = document()->defaultFont().pixelSize();
    if (const auto *cache = data(block);
        cache && cache->themeRevision == themeRevision && cache->bodyPixels == bodyPixels &&
        cache->preview == live && cache->active == active && cache->revision == block.revision() &&
        cache->fence == fence && cache->code == code && cache->length == block.length() &&
        cache->formatted == !block.layout()->formats().isEmpty())
        return cache;

    const bool wasQuote = data(block) && data(block)->marker == MarkdownBlock::Quote;
    auto *style = new MarkdownBlock;
    style->revision = block.revision();
    style->themeRevision = themeRevision;
    style->bodyPixels = bodyPixels;
    style->length = block.length();
    style->preview = live;
    style->active = active;
    style->code = code;
    style->fence = fence;
    block.setUserData(style);
    auto *layout = block.layout();
    auto formats = highlight(*style, block.text());
    style->formatted = !formats.isEmpty();
    if (layout->formats() != formats || wasQuote != (style->marker == MarkdownBlock::Quote)) {
        layout->setFormats(formats);
        layout->clearLayout();
    }
    return style;
}

QSizeF MarkdownLayout::documentSize() const {
    auto size = QPlainTextDocumentLayout::documentSize();
    // Qt measures the longest line before we offset quotes. Leave enough
    // horizontal scroll range to show the last character and the caret.
    if (document()->defaultTextOption().wrapMode() == QTextOption::NoWrap)
        size.rwidth() += (mode == EditingMode::Live ? quoteInset : 0) + 1;
    return size;
}

QRectF MarkdownLayout::blockBoundingRect(const QTextBlock &block) const {
    if (!block.isValid() || !block.isVisible())
        return {};
    const auto *style = prepare(block);
    auto rect = QPlainTextDocumentLayout::blockBoundingRect(block);
    auto *layout = block.layout();
    int count = layout->lineCount();
    if (!count)
        return rect;

    // QPlainTextEdit normally stacks lines without any paragraph leading.
    const qreal leading = style && block.length() == 1 ? 0 : 5;
    if (layout->lineAt(0).y() != leading / 2) {
        // Reserve 3px for the bar and 12px for the gap before wrapping, so
        // the right edge, caret and mouse hit testing all use the same width.
        const qreal inset = style && style->marker == MarkdownBlock::Quote ? quoteInset : 0;
        if (inset && layout->textOption().wrapMode() != QTextOption::NoWrap) {
            const auto width = qMax<qreal>(1, layout->lineAt(0).width() - inset);
            layout->beginLayout();
            for (auto line = layout->createLine(); line.isValid(); line = layout->createLine())
                line.setLineWidth(width);
            layout->endLayout();
            count = layout->lineCount();
            if (block.lineCount() != count) {
                QTextBlock(block).setLineCount(count);
                // Qt measured the scrollbar before the extra wraps. Send one
                // update after the visible blocks have finished layout.
                sizeUpdate.start(0);
            }
        }
        qreal y = leading / 2;
        for (int i = 0; i < count; ++i) {
            auto line = layout->lineAt(i);
            line.setPosition({line.x() + inset, y});
            y += line.height() + leading;
        }
    }
    const auto last = layout->lineAt(count - 1);
    qreal height = last.y() + last.height() + leading / 2;
    if (style && style->image && imageSize) {
        const auto size = imageSize(block, *style->image);
        height = (style->active ? height : 0) + size.height() + 18;
    }
    rect.setHeight(height + (!block.next().isValid() ? document()->documentMargin() : 0));
    return rect;
}
