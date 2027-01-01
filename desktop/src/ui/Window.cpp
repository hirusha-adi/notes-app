#include "Window.h"
#include "Explorer.h"
#include "SearchPanel.h"
#include "TabStrip.h"
#include "Theme.h"
#include "app/Terminal.h"
#include "editor/Editor.h"
#include "workspace/Vault.h"
#include <QApplication>
#include <QBoxLayout>
#include <QButtonGroup>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QSplitter>
#include <QStackedWidget>
#include <QStylePainter>
#include <QTabBar>
#include <QTextBlock>

namespace {
// Keep toolbar actions reachable in a narrow split pane.
class ToolStrip final : public QFrame {
  public:
    explicit ToolStrip(int labelWidth) : labelWidth(labelWidth) {}
    QList<QToolButton *> labeled, shortcuts;

  protected:
    void resizeEvent(QResizeEvent *event) override {
        QFrame::resizeEvent(event);
        for (auto *action : labeled)
            action->setToolButtonStyle(width() < labelWidth ? Qt::ToolButtonIconOnly
                                                            : Qt::ToolButtonTextBesideIcon);
        for (auto *action : shortcuts)
            action->setVisible(width() >= 430);
    }

  private:
    int labelWidth;
};

// Keep the full path in the accessible label even on a narrow split pane.
class ElidedLabel final : public QLabel {
  public:
    explicit ElidedLabel(QString separator, int field) : separator(std::move(separator)), field(field) {}

  protected:
    void paintEvent(QPaintEvent *) override {
        QStylePainter painter(this);
        auto label = text();
        if (fontMetrics().horizontalAdvance(label) > contentsRect().width())
            label = fontMetrics().elidedText(label.section(separator, field, field), Qt::ElideRight,
                                             contentsRect().width());
        painter.drawItemText(contentsRect(), alignment(), palette(), isEnabled(), label,
                             QPalette::WindowText);
    }

  private:
    QString separator;
    int field;
};

template <class Layout> Layout *makeLayout(QWidget *widget, int margin = 0, int spacing = 0) {
    auto *l = new Layout(widget);
    l->setContentsMargins(margin, margin, margin, margin);
    l->setSpacing(spacing);
    return l;
}
template <class Function>
QToolButton *tool(QBoxLayout *bar, QString icon, QString text, Function fn, int size = 18) {
    auto *b = Ui::button(icon, text, size);
    bar->addWidget(b);
    QObject::connect(b, &QToolButton::clicked, b, fn);
    return b;
}
} // namespace

Window::Window(const QString &path, bool fresh) {
    setWindowTitle("Vesper");
    resize(1220, 800);
    setMinimumSize(620, 410);
    layoutWindow();
    registerCommands();
    Ui::darkTitleBar(this);
    auto prefs = QSettings();
    restoreGeometry(prefs.value("geometry").toByteArray());
    splitter->restoreState(prefs.value("splitter").toByteArray());
    files->setVisible(prefs.value("left", true).toBool());
    details->setVisible(prefs.value("right", false).toBool());
    configureHistory();
    const QFileInfo info(path);
    setWorkspace(info.isDir() ? info.canonicalFilePath() : info.canonicalPath(),
                 info.isFile() ? info.canonicalFilePath() : QString());
    if (fresh)
        initializeWorkspace();
    connect(&check, &QTimer::timeout, this, [this] {
        if (!timeline.recovering() && !search->changingFiles() && active())
            active()->checkExternal();
    });
    check.start(1600);
    connect(&scan, &QTimer::timeout, this, [this] {
        if (!timeline.recovering() && isActiveWindow())
            files->refresh();
    });
    scan.start(20000);
    connect(qApp, &QApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (!timeline.recovering() && !search->changingFiles() && state == Qt::ApplicationActive) {
            files->refresh();
            if (active())
                active()->checkExternal();
        }
    });
}

void Window::layoutWindow() {
    splitter = new QSplitter;
    splitter->setHandleWidth(1);
    splitter->setChildrenCollapsible(false);
    files = new Explorer;
    splitter->addWidget(files);
    splitter->addWidget(centerPane());
    splitter->addWidget(detailsPane());
    search = new SearchPanel(this);
    splitter->addWidget(search);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({256, 880, 230, 350});
    setCentralWidget(splitter);
    historyButton = files->findChild<QToolButton *>("historyButton");
    connect(files, &Explorer::newWorkspaceRequested, this, &Window::newWorkspace);
    connect(files, &Explorer::historyRequested, this, [this] { showSettings(2); });
    connect(files, &Explorer::gitRequested, this, [this] { showSettings(3); });
    connect(files, &Explorer::appearanceRequested, this, [this] { showSettings(4); });
    connect(files, &Explorer::openRequested, this, &Window::openNote);
    connect(files, &Explorer::localHistoryRequested, this, &Window::showLocalHistory);
    connect(files, &Explorer::tagsRequested, this, &Window::editTags);
    connect(files, &Explorer::advancedRequested, this, [this] { search->open(true, false); });
    connect(files, &Explorer::workspaceRequested, this, &Window::switchWorkspace);
    connect(files, &Explorer::settingsRequested, this, &Window::settings);
    connect(files, &Explorer::helpRequested, this, &Window::help);
    connect(files, &Explorer::createRequested, this, &Window::create);
    connect(files, &Explorer::renameRequested, this, &Window::renameEntry);
    connect(files, &Explorer::moveRequested, this, &Window::moveEntry);
    connect(files, &Explorer::terminalRequested, this, [this](const QString &directory) {
        const auto error = Terminal::open(directory);
        if (!error.isEmpty())
            notify(error);
    });
    connect(files, &Explorer::trashRequested, this, &Window::trash);
    connect(files, &Explorer::indexed, this, [this] {
        if (!openFirst || timeline.recovering())
            return;
        openFirst = false;
        if (tabs->count() || files->notes().isEmpty())
            return;
        const auto name =
            files->notes().contains("Welcome.md") ? QString("Welcome.md") : files->notes().first();
        openNote(QDir(root).filePath(name));
    });
}

QWidget *Window::centerPane() {
    auto *pane = new QFrame;
    pane->setMinimumWidth(295);
    pane->setObjectName("paper");
    auto *col = makeLayout<QVBoxLayout>(pane);
    auto *strip = new ToolStrip(540);
    strip->setObjectName("strip");
    auto *tabsRow = makeLayout<QHBoxLayout>(strip, 0, 3);
    tabsRow->setContentsMargins(8, 0, 9, 0);
    strip->setFixedHeight(49);
    tool(tabsRow, "panel-left", "Toggle left sidebar  Ctrl+\\", [this] { toggleLeft(); }, 17);
    tabsRow->addSpacing(3);
    tabStrip = new TabStrip;
    tabs = tabStrip->bar();
    connect(tabs, &QTabBar::currentChanged, this, &Window::activate);
    connect(tabs, &QTabBar::tabBarDoubleClicked, this, [this](int i) {
        if (i == -1)
            newNote();
        else
            renameEntry(tabs->tabData(i).toString());
    });
    tabs->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tabs, &QTabBar::customContextMenuRequested, this, [this](QPoint position) {
        const int index = tabs->tabAt(position);
        if (index < 0)
            return;
        tabs->setCurrentIndex(index);
        actionsMenu();
    });
    tabsRow->addWidget(tabStrip);
    tool(tabsRow, "plus", "New note  Ctrl+N", [this] { newNote(); });
    tabsRow->addStretch();
    pullButton = tool(
        tabsRow, "arrow-down-to-line", "Pull from origin",
        [this] { syncNow(WorkspaceHistory::Pull); }, 17);
    pushButton = tool(
        tabsRow, "arrow-up-to-line", "Commit and push to origin",
        [this] { syncNow(WorkspaceHistory::Push); }, 17);
    pullButton->setObjectName("pullNow");
    pullButton->setText("Pull");
    pushButton->setObjectName("pushNow");
    pushButton->setText("Push");
    strip->labeled = {pullButton, pushButton};
    for (auto *sync : strip->labeled) {
        sync->setMaximumWidth(QWIDGETSIZE_MAX);
        sync->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        sync->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    }
    strip->shortcuts = {
        tool(tabsRow, "text-search", "Search workspace  Ctrl+Shift+F",
             [this] { search->open(true, false); }, 17),
        tool(tabsRow, "file-search", "Find a note  Ctrl+O", [this] { choose(false); }, 17)};
    tool(tabsRow, "square-terminal", "Command palette  Ctrl+P", [this] { choose(true); }, 17);
    tool(tabsRow, "chevron-down", "Open tabs", [this] {
        QMenu menu;
        for (int i = 0; i < tabs->count(); ++i) {
            auto *item = menu.addAction(tabs->tabToolTip(i), this, [this, i] {
                if (tabs->currentIndex() == i)
                    tabStrip->revealCurrent();
                else
                    tabs->setCurrentIndex(i);
            });
            item->setCheckable(true);
            item->setChecked(tabs->currentIndex() == i);
        }
        if (!tabs->count())
            menu.addAction("New note", this, &Window::newNote);
        menu.exec(QCursor::pos());
    });
    tool(tabsRow, "panel-right", "Toggle right sidebar  Ctrl+Shift+\\", [this] { toggleRight(); }, 19);
    col->addWidget(strip);

    auto *noteStrip = new ToolStrip(426);
    header = noteStrip;
    header->setObjectName("header");
    header->setFixedHeight(47);
    auto *nav = makeLayout<QHBoxLayout>(header, 0, 1);
    nav->setContentsMargins(9, 5, 10, 5);
    back = tool(nav, "arrow-left", "Back  Alt+Left", [this] { historyStep(-1); }, 17);
    forward = tool(nav, "arrow-right", "Forward  Alt+Right", [this] { historyStep(1); }, 17);
    breadcrumb = new ElidedLabel("   /   ", -1);
    breadcrumb->setTextFormat(Qt::PlainText);
    breadcrumb->setObjectName("path");
    breadcrumb->setContentsMargins(10, 0, 0, 0);
    breadcrumb->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    breadcrumb->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    nav->addWidget(breadcrumb, 1);
    wordWrapButton = tool(
        nav, "text-wrap", "Word Wrap",
        [this](bool checked) {
            for (auto *pane : std::as_const(opened))
                pane->setWordWrap(checked);
        },
        16);
    wordWrapButton->setObjectName("wordWrap");
    wordWrapButton->setText("Word Wrap");
    wordWrapButton->setCheckable(true);
    wordWrapButton->setMaximumWidth(QWIDGETSIZE_MAX);
    noteStrip->labeled = {wordWrapButton};
    nav->addSpacing(5);
    auto *views = new QFrame;
    views->setObjectName("segments");
    auto *options = makeLayout<QHBoxLayout>(views, 2, 1);
    liveButton = tool(options, "pencil-line", "Live Preview", [this] { cycleMode(NotePane::Live); }, 16);
    sourceButton = tool(
        options, "file-text", "Source mode  Ctrl+Shift+E",
        [this] {
            cycleMode(active() && active()->mode() == NotePane::Source ? NotePane::Live
                                                                       : NotePane::Source);
        },
        16);
    markdownButton =
        tool(options, "code-xml", "Markdown only  Ctrl+Shift+M", [this] { toggleMarkdownOnly(); }, 16);
    markdownButton->setObjectName("markdownOnly");
    readButton = tool(options, "book-open", "Reading view  Ctrl+E", [this] { toggleReading(); }, 16);
    auto *modes = new QButtonGroup(views);
    for (auto *b : {liveButton, sourceButton, markdownButton, readButton}) {
        modes->addButton(b);
        b->setMinimumSize(24, 26);
        b->setMaximumSize(34, 26);
        b->setCheckable(true);
    }
    nav->addWidget(views);
    nav->addSpacing(5);
    tool(
        nav, "tag", "Edit tags  Ctrl+Alt+T",
        [this] {
            if (active())
                editTags(active()->path());
        },
        17);
    tool(nav, "ellipsis", "More options", [this] { actionsMenu(); });
    col->addWidget(header);
    documents = new QStackedWidget;
    documents->setObjectName("paper");
    empty = emptyView();
    documents->addWidget(empty);
    col->addWidget(documents, 1);

    footer = new QFrame;
    footer->setObjectName("status");
    footer->setFixedHeight(32);
    auto *bar = makeLayout<QHBoxLayout>(footer, 0, 6);
    bar->setContentsMargins(9, 1, 8, 1);
    saveIndicator = tool(
        bar, "check", "Save now  Ctrl+S",
        [this] {
            if (active())
                active()->flush(true);
        },
        14);
    saveIndicator->setFixedSize(22, 22);
    state = new QLabel;
    state->setTextFormat(Qt::PlainText);
    bar->addWidget(state);
    bar->addStretch();
    stats = new ElidedLabel("    ", 0);
    stats->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    stats->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    bar->addWidget(stats, 5);
    bar->addSpacing(6);
    auto *divider = new QFrame;
    divider->setObjectName("separator");
    divider->setFixedSize(1, 14);
    bar->addWidget(divider);
    modeButton = tool(
        bar, "pencil-line", "Change view",
        [this] {
            QMenu menu;
            addViewOptions(menu);
            menu.exec(QCursor::pos());
        },
        14);
    modeButton->setFixedHeight(24);
    modeButton->setMinimumWidth(0);
    modeButton->setMaximumWidth(QWIDGETSIZE_MAX);
    modeButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    auto *focus = tool(
        bar, "maximize-2", "Toggle full screen  F11",
        [this] { isFullScreen() ? showNormal() : showFullScreen(); }, 14);
    focus->setFixedSize(22, 22);
    col->addWidget(footer);
    return pane;
}

QWidget *Window::emptyView() {
    auto *widget = new QWidget;
    auto *col = makeLayout<QVBoxLayout>(widget, 20, 14);
    col->setAlignment(Qt::AlignCenter);
    auto *logo = new QLabel;
    logo->setPixmap(QIcon(":/vesper.svg").pixmap(60));
    col->addWidget(logo, 0, Qt::AlignCenter);
    auto *title = new QLabel("Vesper");
    title->setObjectName("title");
    col->addWidget(title, 0, Qt::AlignCenter);
    col->addSpacing(8);
    auto *create = new QPushButton("New note   Ctrl+N");
    create->setObjectName("primary");
    auto *open = new QPushButton("Open folder");
    auto *workspace = new QPushButton("New workspace");
    connect(workspace, &QPushButton::clicked, this, &Window::newWorkspace);
    auto *jump = new QPushButton("Find a note   Ctrl+O");
    for (auto *b : {create, jump, open, workspace}) {
        b->setMinimumWidth(200);
        col->addWidget(b);
    }
    connect(create, &QPushButton::clicked, this, &Window::newNote);
    connect(open, &QPushButton::clicked, this, &Window::switchWorkspace);
    connect(jump, &QPushButton::clicked, this, [this] { choose(false); });
    return widget;
}

QWidget *Window::detailsPane() {
    details = new QFrame;
    details->setObjectName("details");
    details->setMinimumWidth(185);
    details->setMaximumWidth(490);
    auto *col = makeLayout<QVBoxLayout>(details);
    auto *top = new QFrame;
    top->setObjectName("nav");
    top->setFixedHeight(49);
    auto *row = makeLayout<QHBoxLayout>(top, 5, 3);
    auto *headings = tool(row, "list", "Outline", [this] {
        outline = true;
        updateDetails();
    });
    auto *links = tool(row, "link-2", "Outgoing links", [this] {
        outline = false;
        updateDetails();
    });
    headings->setText("Outline");
    links->setText("Links");
    auto *group = new QButtonGroup(this);
    for (auto *button : {headings, links}) {
        button->setObjectName("viewTab");
        button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        button->setMinimumWidth(0);
        button->setMaximumWidth(QWIDGETSIZE_MAX);
        button->setIconSize({16, 16});
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        group->addButton(button);
        button->setCheckable(true);
    }
    headings->setChecked(true);
    col->addWidget(top);
    toc = new QListWidget;
    toc->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    col->setSpacing(8);
    toc->setObjectName("outline");
    col->addWidget(toc);
    connect(toc, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        if (!active() || !item->data(Qt::UserRole).isValid())
            return;
        if (outline)
            active()->goToLine(item->data(Qt::UserRole).toInt(), item->text().trimmed());
        else
            followLink(item->data(Qt::UserRole).toString());
    });
    return details;
}

void Window::updateDetails() {
    if (details->isHidden())
        return;
    toc->clear();
    if (!active())
        return;
    static const QRegularExpression heading("^ {0,3}(#{1,6})\\s+(.+)");
    static const QRegularExpression link(
        R"REGEX(\[\[([^\]|]+)(?:\|[^\]]*)?\]\]|(?<!!)\[[^\]]+\]\(([^)]+)\))REGEX");
    QString fence;
    for (auto block = active()->editor()->document()->begin(); block.isValid() && toc->count() < 2000;
         block = block.next()) {
        const auto text = block.text();
        const auto start = text.trimmed().left(3);
        if (start == "```" || start == "~~~") {
            if (fence.isEmpty())
                fence = start;
            else if (fence == start)
                fence.clear();
            continue;
        }
        if (!fence.isEmpty())
            continue;
        if (outline) {
            const auto match = heading.match(text);
            if (!match.hasMatch())
                continue;
            auto *item = new QListWidgetItem(
                QString(2 * (match.capturedLength(1) - 1), ' ') + match.captured(2), toc);
            item->setData(Qt::UserRole, block.blockNumber());
        } else {
            auto matches = link.globalMatch(text);
            while (matches.hasNext()) {
                auto match = matches.next();
                const auto value = match.captured(match.captured(1).isEmpty() ? 2 : 1);
                auto *item = new QListWidgetItem(Ui::icon("link-2", {}, 14), value, toc);
                item->setData(Qt::UserRole, value);
            }
        }
    }
    if (!toc->count())
        toc->addItem(outline ? "No headings" : "No outgoing links");
}

void Window::toggleLeft() { files->setVisible(files->isHidden()); }
void Window::toggleRight() {
    if (!search->isHidden()) {
        search->dismiss();
        details->show();
        updateDetails();
        return;
    }
    details->setVisible(details->isHidden());
    updateDetails();
}
void Window::toggleReading() {
    if (!active())
        return;
    cycleMode(active()->mode() == NotePane::Read ? active()->editingMode() : NotePane::Read);
}
void Window::toggleMarkdownOnly() {
    if (active())
        cycleMode(active()->mode() == NotePane::MarkdownOnly ? NotePane::Live : NotePane::MarkdownOnly);
}
void Window::cycleMode(NotePane::Mode mode) {
    if (!active())
        return;
    active()->setMode(mode);
}
void Window::showFind() { search->open(false, false); }
