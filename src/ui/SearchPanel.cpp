#include "SearchPanel.h"
#include "Colors.h"
#include "Explorer.h"
#include "Theme.h"
#include "Window.h"
#include "editor/Editor.h"
#include <QApplication>
#include <QBoxLayout>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSplitter>
#include <QStyledItemDelegate>
#include <QTextBrowser>
#include <QTreeWidget>

namespace {
// Only the controls scroll on short displays; results stay reachable below.
class Controls final : public QScrollArea {
  public:
    Controls() {
        setWidgetResizable(true);
        setFrameShape(QFrame::NoFrame);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setMinimumHeight(110);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        setWidget(new QWidget);
        widget()->setAutoFillBackground(false);
        viewport()->setAutoFillBackground(false);
    }
    QSize sizeHint() const override { return widget()->sizeHint(); }

  protected:
    bool eventFilter(QObject *object, QEvent *event) override {
        if (object == widget() && event->type() == QEvent::LayoutRequest)
            updateGeometry();
        return QScrollArea::eventFilter(object, event);
    }
};

class MatchDelegate final : public QStyledItemDelegate {
  public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *p, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override {
        if (!index.parent().isValid()) {
            QStyledItemDelegate::paint(p, option, index);
            return;
        }
        // Keep results cheap even for thousands of rows. Paint just the visible
        // snippets, using text runs so arbitrary note content stays plain text.
        const auto &c = Ui::colors();
        p->save();
        const auto area = option.rect;
        p->setClipRect(area);
        if (option.state & (QStyle::State_Selected | QStyle::State_MouseOver)) {
            p->setPen(Qt::NoPen);
            p->setBrush(option.state & QStyle::State_Selected ? c.selection : c.hover);
            p->drawRoundedRect(area, 5, 5);
        }
        const QString line = index.data(Qt::UserRole + 1).toString();
        const auto fm = option.fontMetrics;
        const int label = qMax(30, fm.horizontalAdvance(line) + 6);
        p->setPen(c.muted);
        p->drawText(area.adjusted(0, 0, -area.width() + label, 0), Qt::AlignVCenter | Qt::AlignRight,
                    line);
        auto body = area.adjusted(label + 10, 0, -5, 0);
        auto text = index.data().toString();
        int start = index.data(Qt::UserRole + 2).toInt();
        const int length = index.data(Qt::UserRole + 3).toInt();
        const auto prefix = text.left(start);
        if (fm.horizontalAdvance(text) > body.width()) {
            const auto shorter = fm.elidedText(prefix, Qt::ElideLeft, body.width() / 3);
            text = fm.elidedText(shorter + text.mid(start), Qt::ElideRight, body.width());
            start = shorter.size();
        }
        QTextLayout layout(text, option.font);
        QTextCharFormat marked;
        marked.setBackground(c.highlight);
        marked.setForeground(c.heading);
        layout.setFormats({{start, length, marked}});
        layout.beginLayout();
        auto row = layout.createLine();
        layout.endLayout();
        if (row.isValid()) {
            p->setPen(c.text);
            p->setClipRect(body);

            row.draw(p, QPointF(body.left(), body.top() + (body.height() - row.height()) / 2));
        }
        p->restore();
    }
};

QLineEdit *field(const char *id, const QString &hint) {
    auto *edit = new QLineEdit;
    edit->setObjectName(id);
    edit->setPlaceholderText(hint);
    edit->setAccessibleName(hint);
    edit->setClearButtonEnabled(true);
    edit->setMaxLength(512);
    edit->setMinimumWidth(30);
    edit->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    return edit;
}

QToolButton *option(const QString &label, const QString &hint) {
    auto *button = new QToolButton;
    button->setText(label);
    button->setToolTip(hint);
    button->setAccessibleName(hint);
    button->setCheckable(true);
    button->setFixedSize(32, 29);
    return button;
}
} // namespace

SearchPanel::SearchPanel(Window *owner) : window(owner) {
    setObjectName("searchPanel");
    setMinimumWidth(305);
    setMaximumWidth(660);
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    auto *header = new QFrame;
    header->setObjectName("nav");
    header->setFixedHeight(49);
    auto *bar = new QHBoxLayout(header);
    bar->setContentsMargins(15, 5, 8, 5);
    bar->setSpacing(2);
    auto *title = new QLabel(tr("Search"));
    title->setObjectName("panelTitle");
    bar->addWidget(title, 1);
    auto *help = Ui::button("circle-help", "Pattern cheat sheet", 17);
    auto *reload = Ui::button("rotate-ccw", "Refresh results", 16);
    auto *close = Ui::button("x", "Close search  Esc", 17);
    bar->addWidget(help);
    bar->addWidget(reload);
    bar->addWidget(close);
    column->addWidget(header);
    auto *body = new QVBoxLayout;
    body->setContentsMargins(12, 12, 12, 8);
    body->setSpacing(7);
    column->addLayout(body, 1);
    auto *controls = new Controls;
    body->addWidget(controls);
    auto *inputs = new QVBoxLayout(controls->widget());
    inputs->setContentsMargins(0, 0, 0, 0);
    inputs->setSpacing(7);
    term = field("searchTerm", "Search Markdown");
    term->addAction(Ui::icon("search", {}, 16), QLineEdit::LeadingPosition);
    inputs->addWidget(term);
    auto *options = new QHBoxLayout;
    options->setSpacing(3);
    expand = option("Replace", "Show replacement options");
    expand->setObjectName("showReplace");
    expand->setFixedWidth(86);
    expand->setIcon(Ui::icon("chevron-down", {}, 14));
    expand->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    options->addWidget(expand);
    options->addStretch();
    mode = new QComboBox;
    mode->setObjectName("searchMode");
    mode->setAccessibleName("Pattern type");
    mode->addItems({"Shell", "Literal", "Regex"});
    mode->setFixedWidth(90);
    options->addWidget(mode);
    sensitive = option("Aa", "Match case");
    whole = option("W", "Whole words");
    options->addWidget(sensitive);
    options->addWidget(whole);
    inputs->addLayout(options);

    replaceBox = new QWidget;
    auto *replaceLayout = new QVBoxLayout(replaceBox);
    replaceLayout->setContentsMargins(0, 0, 0, 3);
    replaceLayout->setSpacing(6);
    replacement = field("replacement", "Replace with");
    replacement->setMaxLength(8192);
    replaceLayout->addWidget(replacement);
    auto *actions = new QHBoxLayout;
    one = new QPushButton("Replace");
    one->setObjectName("replaceOne");
    every = new QPushButton("Replace all");
    every->setObjectName("replaceAll");
    actions->addWidget(one);
    actions->addWidget(every);
    replaceLayout->addLayout(actions);
    replaceBox->hide();
    inputs->addWidget(replaceBox);

    auto *scope = new QHBoxLayout;
    scope->setSpacing(3);
    across = new QCheckBox("Search in other files");
    across->setObjectName("otherFiles");
    scope->addWidget(across, 1);
    filter = Ui::button("filters", "Filter by file or tag", 16);
    filter->setObjectName("filters");
    filter->setCheckable(true);
    filter->setText("Filters");
    filter->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    filter->setFixedWidth(78);
    scope->addWidget(filter);
    inputs->addLayout(scope);
    filters = new QWidget;
    auto *filterLayout = new QVBoxLayout(filters);
    filterLayout->setContentsMargins(0, 0, 0, 0);
    filterLayout->setSpacing(5);
    include = field("includeFiles", "Files to include   ·   **/*.md");
    exclude = field("excludeFiles", "Files to exclude   ·   Drafts/**");
    tags = field("searchTags", "Tags   ·   work, urgent");
    tags->addAction(Ui::icon("tag", {}, 15), QLineEdit::LeadingPosition);
    for (auto *edit : {include, exclude, tags})
        filterLayout->addWidget(edit);
    filters->hide();
    inputs->addWidget(filters);

    auto *summary = new QHBoxLayout;
    summary->setSpacing(2);
    count = new QLabel;
    count->setTextFormat(Qt::PlainText);
    count->setObjectName("muted");
    count->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    summary->addWidget(count, 1);
    previous = Ui::button("chevron-up", "Previous match  Shift+F3", 15);
    next = Ui::button("chevron-down", "Next match  F3", 15);
    summary->addWidget(previous);
    summary->addWidget(next);
    body->addLayout(summary);
    tree = new QTreeWidget;
    tree->setObjectName("matches");
    tree->setAccessibleName("Search results");
    tree->setItemDelegate(new MatchDelegate(tree));
    tree->setHeaderHidden(true);
    tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    tree->setUniformRowHeights(true);
    tree->setMinimumHeight(86);
    tree->setIndentation(14);
    tree->setTextElideMode(Qt::ElideMiddle);
    tree->setMouseTracking(true);
    tree->setExpandsOnDoubleClick(false);
    body->addWidget(tree, 1);
    message = new QLabel;
    message->setTextFormat(Qt::PlainText);
    message->setObjectName("muted");
    message->setWordWrap(true);
    message->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    message->hide();
    body->addWidget(message);
    undo = new QPushButton("Undo replacement   Ctrl+Z");
    undo->setObjectName("undoReplace");
    undo->hide();
    body->addWidget(undo);
    connect(undo, &QPushButton::clicked, this, [this] { undoReplace(); });
    connect(expand, &QToolButton::toggled, replaceBox, &QWidget::setVisible);
    connect(expand, &QToolButton::clicked, this, [this](bool expanded) {
        if (expanded)
            replacement->setFocus();
    });
    connect(filter, &QToolButton::clicked, this, [this](bool shown) {
        if (shown)
            include->setFocus();
    });
    connect(filter, &QToolButton::toggled, filters, &QWidget::setVisible);
    connect(help, &QToolButton::clicked, this, &SearchPanel::cheatSheet);
    connect(close, &QToolButton::clicked, this, &SearchPanel::dismiss);
    connect(reload, &QToolButton::clicked, this, &SearchPanel::refresh);
    connect(one, &QPushButton::clicked, this, [this] { replace(false); });
    connect(every, &QPushButton::clicked, this, [this] { replace(true); });
    connect(replacement, &QLineEdit::returnPressed, one, &QPushButton::click);
    connect(previous, &QToolButton::clicked, this, [this] { step(true); });
    connect(next, &QToolButton::clicked, this, [this] { step(false); });
    for (auto *edit : {term, include, exclude, tags}) {
        connect(edit, &QLineEdit::textChanged, this, &SearchPanel::schedule);
        connect(edit, &QLineEdit::returnPressed, this, [this] { step(false); });
    }
    for (auto *toggle : {sensitive, whole})
        connect(toggle, &QToolButton::toggled, this, &SearchPanel::schedule);
    connect(mode, &QComboBox::currentIndexChanged, this, &SearchPanel::schedule);
    connect(across, &QCheckBox::toggled, this, &SearchPanel::schedule);
    auto activate = [this](QTreeWidgetItem *item) {
        const auto id = item->data(0, Qt::UserRole);
        if (id.isValid())
            jump(id.toInt(), true);
        else
            item->setExpanded(!item->isExpanded());
    };
    connect(tree, &QTreeWidget::itemClicked, this, activate);
    connect(tree, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item) {
        if (item->data(0, Qt::UserRole).isValid())
            jump(item->data(0, Qt::UserRole).toInt(), true);
    });
    delay.setSingleShot(true);
    delay.setInterval(190);
    connect(&delay, &QTimer::timeout, this, &SearchPanel::run);
    qApp->installEventFilter(this);
    hide();
}

SearchPanel::~SearchPanel() {
    if (job)
        job->cancel();
}

void SearchPanel::cheatSheet() {
    QDialog dialog(window);
    dialog.setWindowTitle("Search pattern cheat sheet");
    dialog.resize(qMin(window->width() - 32, 610), qMin(window->height() - 48, 678));
    auto *layout = new QVBoxLayout(&dialog);
    auto *help = new QTextBrowser;
    help->setFrameShape(QFrame::NoFrame);
    help->document()->setDocumentMargin(16);
    help->setHtml(tr(R"(
<h2>Shell patterns</h2>
<p>Search one line at a time. In Shell mode a plain word finds that text anywhere.
Use these patterns in Search, or filter filenames and paths under Filters.</p>
<table cellspacing="7">
<tr><th align="left">Pattern</th><th align="left">Matches</th></tr>
<tr><td><tt>*est</tt></td><td>Words ending in est, such as test and best</td></tr>
<tr><td><tt>{t,l}est</tt></td><td>test or lest</td></tr>
<tr><td><tt>t?st</tt></td><td>One character in place of ?</td></tr>
<tr><td><tt>[a-z]est</tt></td><td>A letter followed by est</td></tr>
<tr><td><tt>[!b]est</tt></td><td>Any character except b before est</td></tr>
<tr><td><tt>\*</tt></td><td>A literal asterisk</td></tr>
<tr><td><tt>Docs/**/*.md</tt></td><td>Markdown notes in Docs and its subfolders</td></tr>
<tr><td><tt>*.md, *.markdown</tt></td><td>Either file pattern in the file filters</td></tr>
</table>
<h3>Files and tags</h3>
<p>Use / in paths on both platforms. A file glob can match a name with or without its extension.
Leave Search empty to list files by pattern or tags. Use a comma between tags to require all of them.
In the left sidebar type <tt>#work</tt> or <tt>tag:work</tt> to find tagged files.</p>
<h3>Find and replace</h3>
<p>Literal treats every character as text. Regex accepts regular expressions such as <tt>idea[0-9]+</tt>.
Aa matches case and W requires whole words. Replacements are literal. Leave the replacement blank to delete matches.</p>
<p>Press Enter or F3 to visit matches and Shift+F3 to go back. Escape closes Search. Ctrl+Z undoes a replacement across all affected notes and Ctrl+Shift+Z redoes it.</p>
)"));
    layout->addWidget(help);
    auto *close = new QDialogButtonBox(QDialogButtonBox::Close);
    close->button(QDialogButtonBox::Close)->setIcon({});
    connect(close, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(close);
    Ui::darkTitleBar(&dialog);
    dialog.exec();
}
