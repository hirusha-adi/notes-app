#include "Reader.h"
#include "editor/EditorPreferences.h"
#include "images/Images.h"
#include "ui/Colors.h"

#include <QAbstractTextDocumentLayout>
#include <QCache>
#include <QFutureWatcher>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QTextBlock>
#include <QTextList>
#include <QTextTable>
#include <QtConcurrentRun>

namespace {

QPalette readingPalette(QPalette palette) {
    const auto &colors = Ui::colors();
    palette.setColor(QPalette::Base, colors.paper);
    palette.setColor(QPalette::Window, colors.paper);
    palette.setColor(QPalette::Text, colors.text);
    palette.setColor(QPalette::WindowText, colors.text);
    palette.setColor(QPalette::Highlight, colors.selection);
    palette.setColor(QPalette::HighlightedText, colors.heading);
    palette.setColor(QPalette::Link, colors.link);
    palette.setColor(QPalette::LinkVisited, colors.link);
    return palette;
}

// Qt appends to a QTextList in quadratic time. For long runs, switching
// equivalent Markdown list delimiters creates bounded lists in the rendered
// document only. Keep the start number even for repeated "1." markers.
class ListBatches {
    QChar marker;
    int length = 0;
    int start = 0;

  public:
    bool append(QStringView line, QString &output) {
        static const QRegularExpression item(R"(^( {0,3})(?:([-*+])|([0-9]{1,9})([.)]))(?=[ \t]))");
        const auto match = item.matchView(line);
        if (!match.hasMatch()) {
            if (!line.trimmed().isEmpty())
                length = 0;
            return false;
        }
        const bool ordered = match.hasCaptured(3);
        const auto current = match.capturedView(ordered ? 4 : 2).front();
        if (!length || marker != current) {
            marker = current;
            length = 0;
            start = match.capturedView(3).toInt();
        }
        const int index = length++;
        if (index < 128)
            return false;
        const bool alternate = (index / 128) % 2;
        output += match.capturedView(1);
        if (ordered) {
            output += QString::number(start + index);
            output += alternate ? (marker == '.' ? ')' : '.') : marker;
        } else {
            output += alternate ? (marker == '-' ? '+' : '-') : marker;
        }
        output += line.sliced(match.capturedEnd());
        return true;
    }
};

// Markdown soft breaks normally combine adjacent lines into one paragraph.
// Imported images need their own block so alignment doesn't affect nearby prose.
QString prepareMarkdown(const QString &source) {
    const bool longPage = source.count('\n') > 128;
    if (!longPage && !source.contains("!["))
        return source;
    ListBatches lists;
    QString output;
    output.reserve(source.size());
    QStringView fence;
    for (const auto line : QStringView(source).tokenize(u'\n')) {
        const auto trimmed = line.trimmed();
        if (trimmed.startsWith(u"~~~") || trimmed.startsWith(u"```")) {
            if (fence.isEmpty()) {
                qsizetype length = 3;
                while (length < trimmed.size() && trimmed[length] == trimmed.front())
                    ++length;
                fence = trimmed.left(length);
            } else if (trimmed.startsWith(fence) && trimmed.count(trimmed.front()) == trimmed.size()) {
                fence = {};
            }
        }
        const bool standalone = fence.isEmpty() && trimmed.startsWith(u"![") &&
                                Images::parse(trimmed.toString()).has_value();
        if (standalone)
            output += '\n';
        if (!longPage || !fence.isEmpty() || !lists.append(line, output))
            output += line;
        output += standalone ? u"\n\n" : u"\n";
    }
    return output;
}

void linkStyle(QTextCharFormat &style) {
    style.setForeground(Ui::colors().link);
    style.setFontUnderline(true);
}

struct Replacement {
    int start, end;
    QString text;
    QTextCharFormat format;
};

// The delimiters disappear after rendering. Keep the semantic marker so later
// scheme changes can update just the highlight without reparsing the source.
constexpr int highlighted = QTextFormat::UserProperty;

// Run only on prose fragments already parsed by Qt. This keeps code samples
// and existing Markdown links literal, including any [[...]] they contain.
void inlineExtensions(const QTextFragment &fragment, const QTextCharFormat &base,
                      QList<Replacement> &edits) {
    static const QRegularExpression pattern(
        R"((?<![!\\])\[\[([^\[\]|\n]+)(?:\|([^\[\]\n]*))?\]\]|==([^=\n]+)==)");
    const auto text = fragment.text();
    if (!text.contains("[[") && !text.contains("=="))
        return;
    auto matches = pattern.globalMatch(text);
    while (matches.hasNext()) {
        const auto match = matches.next();
        auto style = base;
        QString label;
        if (match.hasCaptured(3)) {
            label = match.captured(3);
            style.setProperty(highlighted, true);
            style.setBackground(Ui::colors().highlight);
        } else {
            const auto target = match.captured(1).trimmed();
            if (target.isEmpty())
                continue;
            label = match.captured(2).isEmpty() ? target : match.captured(2);
            style.setAnchor(true);
            style.setAnchorHref(target);
            linkStyle(style);
        }
        edits.append({int(fragment.position() + match.capturedStart()),
                      int(fragment.position() + match.capturedEnd()), label, style});
    }
}

enum class Pass { Render, Restyle };

void styleTables(QTextFrame *root, Pass pass) {
    const auto &colors = Ui::colors();
    for (auto *frame : root->childFrames()) {
        if (auto *table = qobject_cast<QTextTable *>(frame)) {
            auto style = table->format();
            style.setCellPadding(7);
            style.setCellSpacing(0);
            style.setBorder(1);
            style.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
            style.setBorderBrush(colors.border);
            style.setBorderCollapse(true);
            style.setTopMargin(8);
            style.setBottomMargin(12);
            if (style != table->format())
                table->setFormat(style);
            // Qt may leave an empty paragraph in the first header cell after
            // a code fence. Markdown headers cannot contain paragraph breaks.
            if (pass == Pass::Render) {
                const auto first = table->cellAt(0, 0);
                auto cursor = first.firstCursorPosition();
                if (cursor.block().length() == 1 &&
                    cursor.position() < first.lastCursorPosition().position()) {
                    cursor.deleteChar();
                    cursor.setPosition(first.lastCursorPosition().position(), QTextCursor::KeepAnchor);
                    QTextCharFormat bold;
                    bold.setFontWeight(QFont::Bold);
                    cursor.mergeCharFormat(bold);
                }
            }
            // Markdown tables always have a header row.
            for (int i = 0; i < table->columns(); ++i) {
                auto cell = table->cellAt(0, i);
                auto header = cell.format();
                header.setBackground(colors.surface);
                if (header != cell.format())
                    cell.setFormat(header);
            }
        }
    }
}

void scaleText(QTextCharFormat &style, int bodyPixels, int level, bool code) {
    if (style.isImageFormat())
        return;
    if (code || style.fontFixedPitch()) {
        style.setProperty(QTextFormat::FontPixelSize, bodyPixels - 1);
    } else if (level > 0 && level <= 6) {
        style.clearProperty(QTextFormat::FontSizeAdjustment);
        style.setProperty(QTextFormat::FontPixelSize, EditorPreferences::headingSize(level, bodyPixels));
    }
}

void formatDocument(QTextDocument *doc, Pass pass, bool extensions = false) {
    const auto &colors = Ui::colors();
    const int bodyPixels = doc->defaultFont().pixelSize();
    QList<Replacement> edits;
    QTextCursor cursor(doc);
    cursor.beginEditBlock();
    for (auto block = doc->begin(); block.isValid(); block = block.next()) {
        // A batched ordered list must keep the original marker in the UI.
        if (auto *list = block.textList(); pass == Pass::Render && list && list->item(0) == block) {
            const auto *previous = block.previous().isValid() ? block.previous().textList() : nullptr;
            auto style = list->format();
            if (previous && previous->count() == 128 && style.style() == QTextListFormat::ListDecimal &&
                previous->format().style() == style.style()) {
                style.setNumberSuffix(previous->format().numberSuffix());
                list->setFormat(style);
            }
        }
        auto paragraph = block.blockFormat();
        const int level = paragraph.headingLevel();
        const bool code = paragraph.hasProperty(QTextFormat::BlockCodeFence);
        const bool quote = paragraph.hasProperty(QTextFormat::BlockQuoteLevel);

        if (pass == Pass::Render) {
            paragraph.setLineHeight(5, QTextBlockFormat::LineDistanceHeight);
            if (level > 0) {
                paragraph.setTopMargin(block.position() ? 21 : 0);
                paragraph.setBottomMargin(9);
            } else if (code) {
                paragraph.setTextIndent(12);
                paragraph.setLineHeight(0, QTextBlockFormat::SingleHeight);
                paragraph.setNonBreakableLines(false);
            } else if (quote) {
                paragraph.setLeftMargin(18);
                paragraph.setRightMargin(12);
                paragraph.setBottomMargin(9);
            } else if (!block.textList()) {
                paragraph.setBottomMargin(9);
            }
        }
        if (code)
            paragraph.setBackground(colors.codeBg);

        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto fragment = it.fragment();
            auto style = fragment.charFormat();
            scaleText(style, bodyPixels, level, code);
            if (style.isImageFormat()) {
                // The original alt suffix was consumed on first render.
                if (pass == Pass::Restyle)
                    continue;
                auto alt = style.stringProperty(QTextFormat::ImageAltText);
                alt.replace("\\", "\\\\").replace("]", "\\]");
                const auto layout = Images::parse("![" + alt + "](image)");
                if (layout) {
                    style.setProperty(QTextFormat::ImageAltText, layout->alt);
                    style.setProperty(QTextFormat::ImageWidth, qreal(layout->width));
                    if (block.length() == 2) {
                        paragraph.setAlignment(layout->alignment);
                        paragraph.setLineHeight(0, QTextBlockFormat::SingleHeight);
                        paragraph.setTopMargin(9);
                        paragraph.setBottomMargin(9);
                    }
                }
            } else if (style.isAnchor()) {
                linkStyle(style);
            } else if (code || style.fontFixedPitch()) {
                style.setForeground(code ? colors.text : colors.code);
                if (!code)
                    style.setBackground(colors.codeBg);
            } else {
                if (level > 0 && level <= 6) {
                    style.setFontWeight(QFont::Bold);
                    style.setForeground(colors.heading);
                } else if (quote) {
                    style.setForeground(colors.quote);
                }
                if (style.boolProperty(highlighted))
                    style.setBackground(colors.highlight);
                if (extensions)
                    inlineExtensions(fragment, style, edits);
            }
            if (style != fragment.charFormat()) {
                cursor.setPosition(fragment.position());
                cursor.setPosition(fragment.position() + fragment.length(), QTextCursor::KeepAnchor);
                cursor.setCharFormat(style);
            }
        }
        if (paragraph != block.blockFormat()) {
            cursor.setPosition(block.position());
            cursor.setBlockFormat(paragraph);
        }
    }
    // Apply replacements back-to-front to preserve all source positions.
    for (auto it = edits.crbegin(); it != edits.crend(); ++it) {
        cursor.setPosition(it->start);
        cursor.setPosition(it->end, QTextCursor::KeepAnchor);
        cursor.insertText(it->text, it->format);
    }
    styleTables(doc->rootFrame(), pass);
    cursor.endEditBlock();
}

} // namespace

// Replace Qt's built-in image handler entirely. It can fall back to opening a
// file directly when a resource is missing. Here even inline/reference images
// must go through the same workspace checks as images in the editor.
class ReaderImages final : public QObject, public QTextObjectInterface {
    Q_OBJECT
    Q_INTERFACES(QTextObjectInterface)

  public:
    explicit ReaderImages(Reader *reader) : QObject(reader), view(reader) {
        view->document()->documentLayout()->registerHandler(QTextFormat::ImageObject, this);
    }

    void reset(const QString &workspace, const QString &path) {
        root = workspace;
        note = path;
        ++generation;
        cache.clear();
        sizes.clear();
    }

    QSizeF intrinsicSize(QTextDocument *, int, const QTextFormat &format) override {
        const auto image = format.toImageFormat();
        const int maxWidth = qMax(1, view->viewport()->width());
        const auto size = sizes.value(keyFor(image));
        if (size.isEmpty())
            return {qreal(qMin(260, maxWidth)), 32};
        const int width = qMin(maxWidth, image.width() > 0 ? int(image.width()) : size.width());
        return size.scaled(width, qMax(160, view->height() - 62), Qt::KeepAspectRatio)
            .expandedTo({1, 1});
    }

    void drawObject(QPainter *painter, const QRectF &rect, QTextDocument *, int,
                    const QTextFormat &format) override {
        const auto key = keyFor(format.toImageFormat());
        const auto *image = cache.object(key);
        painter->save();
        if (image) {
            painter->setRenderHint(QPainter::SmoothPixmapTransform);
            painter->drawImage(rect, *image);
        } else {
            const bool missing = sizes.contains(key) && sizes.value(key).isEmpty();
            const auto alt = format.stringProperty(QTextFormat::ImageAltText);
            painter->fillRect(rect, Ui::colors().surface);
            painter->setPen(Ui::colors().muted);
            const auto label =
                missing ? (alt.isEmpty() ? "Image unavailable" : alt) : QString("Loading…");
            painter->drawText(
                rect.adjusted(8, 0, -8, 0), Qt::AlignVCenter,
                painter->fontMetrics().elidedText(label, Qt::ElideRight, int(rect.width()) - 16));
            if (!missing && !loading)
                request(key);
        }
        painter->restore();
    }

    bool hasImages() const { return !sizes.isEmpty(); }

  private:
    using Key = QPair<QString, int>;

    static Key keyFor(const QTextImageFormat &image) {
        // Small thumbnails should not drive full-size decodes and evict one
        // another when many appear together on the same screen.
        const int width = image.width() > 0 ? qBound(128, 2 * int(image.width()), 1480) : 1480;
        return {image.name(), width};
    }

    void request(const Key &key) {
        // Decode only painted images, one at a time. The cache retains the size
        // after eviction so scrolling never collapses an offscreen image.
        loading = true;
        auto *job = new QFutureWatcher<QImage>(this);
        connect(job, &QFutureWatcher<QImage>::finished, this, [this, job, key, version = generation] {
            loading = false;
            job->deleteLater();
            if (version == generation) {
                const auto image = job->result();
                const bool changed = !sizes.contains(key) || sizes.value(key) != image.size();
                sizes.insert(key, image.size());
                if (!image.isNull())
                    cache.insert(key, new QImage(image), 1 + image.sizeInBytes() / 1024);
                if (changed)
                    view->document()->markContentsDirty(0, view->document()->characterCount());
            }
            view->viewport()->update();
        });
        job->setFuture(QtConcurrent::run([root = root, note = note, key] {
            auto image = Images::preview(Images::resolve(root, note, key.first), key.second, 2048);
            if (image.depth() > 32)
                image.convertTo(QImage::Format_ARGB32_Premultiplied);
            return image;
        }));
    }

    Reader *view;
    QString root, note;
    QCache<Key, QImage> cache{24 * 1024};
    QHash<Key, QSize> sizes;
    int generation = 0;
    bool loading = false;
};

Reader::Reader(QWidget *parent) : QTextBrowser(parent), images(new ReaderImages(this)) {
    setFrameStyle(QFrame::NoFrame);
    setObjectName("paper");
    setAccessibleName(tr("Reading view"));
    setBackgroundRole(QPalette::Base);
    setOpenLinks(false);
    setOpenExternalLinks(false);
    setReadOnly(true);
    setCursorWidth(0);
    setUndoRedoEnabled(false);
    setAcceptDrops(false);
    setTextInteractionFlags(Qt::TextBrowserInteraction | Qt::TextSelectableByKeyboard);
    setAutoFillBackground(true);
    document()->setDocumentMargin(0);
    applyPreferences();
    connect(this, &QTextBrowser::anchorClicked, this,
            [this](const QUrl &url) { emit linkActivated(url.toString()); });
}

void Reader::applyPreferences(const QVariantMap &settings, int zoomPercent) {
    const auto prefs = EditorPreferences::fromSettings(settings, zoomPercent);
    auto *doc = document();
    const bool resizeText = doc->defaultFont().pixelSize() != prefs.fontSize;
    const bool recolor = colorScheme != Ui::scheme();
    auto body = font();
    body.setPixelSize(prefs.fontSize);
    const qreal tabs = QFontMetricsF(body).horizontalAdvance(' ') * prefs.tabWidth;
    const bool reflow =
        resizeText || textWidth != prefs.textWidth || !qFuzzyCompare(tabStopDistance(), tabs);
    if (!reflow && !recolor)
        return;

    // Pin the top visible character, not the scroll percentage. A change in
    // wrapping can add many rows to earlier paragraphs.
    auto *scroll = verticalScrollBar();
    const bool bottom = scroll->maximum() > 0 && scroll->value() == scroll->maximum();
    const bool top = scroll->value() == 0;
    const int horizontal = horizontalScrollBar()->value();
    const auto anchor = cursorForPosition({0, 0});
    const int offset = cursorRect(anchor).top();
    const bool modified = doc->isModified();
    const QSignalBlocker quiet(this);
    doc->setLayoutEnabled(false);
    if (recolor) {
        colorScheme = Ui::scheme();
        const auto colors = readingPalette(palette());
        setPalette(colors);
        // Stylesheets can leave the viewport with its own copy of the old
        // palette. QTextEdit paints regular text and selections from this one.
        viewport()->setPalette(colors);
    }
    if (reflow) {
        textWidth = prefs.textWidth;
        updateMargins();
        setFont(body);
        doc->setDefaultFont(body);
        doc->setIndentWidth(qRound(prefs.fontSize * 25.0 / 16.0));
        setTabStopDistance(tabs);
    }
    // Restyle the existing document without disturbing resolved links,
    // in-flight image previews, or the current selection.
    if ((resizeText || recolor) && !doc->isEmpty())
        formatDocument(doc, Pass::Restyle);
    doc->setLayoutEnabled(true);
    doc->setModified(modified);
    const int delta = cursorRect(anchor).top() - offset;
    scroll->setValue(top ? 0 : bottom ? scroll->maximum() : scroll->value() + delta);
    horizontalScrollBar()->setValue(horizontal);
}

void Reader::clear() {
    images->reset({}, {});
    QTextBrowser::clear();
}

void Reader::render(const QString &root, const QString &note, const QString &markdown) {
    images->reset(root, note);
    auto *doc = document();
    doc->setLayoutEnabled(false);
    // Qt's word-boundary search can repeatedly scan a giant unbroken token.
    int run = 0;
    for (const QChar ch : markdown) {
        run = ch.isSpace() ? 0 : run + 1;
        if (run > 16384)
            break;
    }
    setWordWrapMode(run > 16384 ? QTextOption::WrapAnywhere : QTextOption::WrapAtWordBoundaryOrAnywhere);
    doc->setMarkdown(prepareMarkdown(markdown),
                     QTextDocument::MarkdownFeatures(QTextDocument::MarkdownNoHTML) |
                         QTextDocument::MarkdownDialectGitHub);
    formatDocument(doc, Pass::Render, markdown.contains("[[") || markdown.contains("=="));
    doc->setLayoutEnabled(true);
    doc->setModified(false);
    moveCursor(QTextCursor::Start);
    verticalScrollBar()->setValue(0);
}

QVariant Reader::loadResource(int, const QUrl &) { return QByteArray(""); }

void Reader::updateMargins() {
    const int side = EditorPreferences::sideMargin(width(), textWidth);
    const QMargins margins(side, 24, side, 14);
    if (viewportMargins() != margins)
        setViewportMargins(margins);
}

void Reader::resizeEvent(QResizeEvent *event) {
    updateMargins();
    QTextBrowser::resizeEvent(event);
    if (images->hasImages())
        document()->markContentsDirty(0, document()->characterCount());
}

#include "Reader.moc"
