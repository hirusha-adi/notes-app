#include "Window.h"
#include "Explorer.h"
#include "Theme.h"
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
#include <QTabBar>
#include <QTextBlock>

namespace {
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
        if (!timeline.recovering() && active())
            active()->checkExternal();
    });
    check.start(1600);
    connect(&scan, &QTimer::timeout, this, [this] {
        if (!timeline.recovering() && isActiveWindow())
            files->refresh();
    });
    scan.start(20000);
    connect(qApp, &QApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (!timeline.recovering() && state == Qt::ApplicationActive) {
            files->refresh();
            if (active())
                active()->checkExternal();
        }
    });
}

void Window::layoutWindow() {
    auto *base = new QWidget;
    auto *row = makeLayout<QHBoxLayout>(base);
    row->addWidget(ribbon());
    splitter = new QSplitter;
    splitter->setHandleWidth(1);
    splitter->setChildrenCollapsible(false);
    row->addWidget(splitter, 1);
    files = new Explorer;
    splitter->addWidget(files);
    splitter->addWidget(centerPane());
    splitter->addWidget(detailsPane());
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({238, 880, 232});
    setCentralWidget(base);
    connect(files, &Explorer::openRequested, this, &Window::openNote);
    connect(files, &Explorer::workspaceRequested, this, &Window::switchWorkspace);
    connect(files, &Explorer::settingsRequested, this, &Window::settings);
    connect(files, &Explorer::helpRequested, this, &Window::help);
    connect(files, &Explorer::createRequested, this, &Window::create);
    connect(files, &Explorer::renameRequested, this, &Window::renameEntry);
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

QWidget *Window::ribbon() {
    auto *rail = new QFrame;
    rail->setObjectName("ribbon");
    rail->setFixedWidth(45);
    auto *bar = makeLayout<QVBoxLayout>(rail, 6, 3);
    bar->setAlignment(Qt::AlignHCenter);
    tool(bar, "panel-left", "Toggle left sidebar  Ctrl+\\", [this] { toggleLeft(); }, 19);
    bar->addSpacing(7);
    tool(bar, "file-search", "Quick switcher  Ctrl+O", [this] { choose(false); }, 20);
    tool(bar, "calendar-days", "Open today's note  Ctrl+Alt+D", [this] { daily(); }, 20);
    tool(bar, "square-terminal", "Command palette  Ctrl+P", [this] { choose(true); }, 20);
    tool(bar, "square-pen", "New note  Ctrl+N", [this] { newNote(); }, 20);
    tool(bar, "folder-plus", "New workspace", [this] { newWorkspace(); }, 20);
    tool(bar, "folder-open", "Open workspace  Ctrl+Shift+O", [this] { switchWorkspace(); }, 20);
    historyButton = tool(bar, "history", "Backups and Git history", [this] { showSettings(2); }, 20);
    bar->addStretch();
    tool(
        bar, "maximize-2", "Toggle full screen  F11",
        [this] { isFullScreen() ? showNormal() : showFullScreen(); }, 19);
    return rail;
}

QWidget *Window::centerPane() {
    auto *pane = new QFrame;
    pane->setMinimumWidth(295);
    pane->setObjectName("paper");
    auto *col = makeLayout<QVBoxLayout>(pane);
    auto *strip = new QFrame;
    strip->setObjectName("strip");
    auto *tabsRow = makeLayout<QHBoxLayout>(strip, 0, 3);
    tabsRow->setContentsMargins(5, 5, 7, 0);
    strip->setFixedHeight(40);
    tabs = new QTabBar;
    tabs->setMovable(true);
    tabs->setExpanding(false);
    tabs->setDrawBase(false);
    tabs->setElideMode(Qt::ElideRight);
    tabs->setUsesScrollButtons(true);
    tabs->setSelectionBehaviorOnRemove(QTabBar::SelectPreviousTab);
    tabs->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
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
    tabsRow->addWidget(tabs);
    tool(tabsRow, "plus", "New note  Ctrl+N", [this] { newNote(); });
    tabsRow->addStretch();
    tool(tabsRow, "chevron-down", "Open tabs", [this] {
        QMenu menu;
        for (int i = 0; i < tabs->count(); ++i) {
            auto *item =
                menu.addAction(tabs->tabToolTip(i), this, [this, i] { tabs->setCurrentIndex(i); });
            item->setCheckable(true);
            item->setChecked(tabs->currentIndex() == i);
        }
        if (!tabs->count())
            menu.addAction("New note", this, &Window::newNote);
        menu.exec(QCursor::pos());
    });
    tool(tabsRow, "panel-right", "Toggle right sidebar  Ctrl+Shift+\\", [this] { toggleRight(); }, 19);
    col->addWidget(strip);

    header = new QWidget;
    auto *nav = makeLayout<QHBoxLayout>(header, 0, 1);
    nav->setContentsMargins(9, 6, 10, 4);
    back = tool(nav, "arrow-left", "Back  Alt+Left", [this] { historyStep(-1); }, 17);
    forward = tool(nav, "arrow-right", "Forward  Alt+Right", [this] { historyStep(1); }, 17);
    breadcrumb = new QLabel;
    breadcrumb->setTextFormat(Qt::PlainText);
    breadcrumb->setObjectName("path");
    breadcrumb->setAlignment(Qt::AlignCenter);
    breadcrumb->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    nav->addWidget(breadcrumb, 1);
    markdownButton =
        tool(nav, "code-xml", "Markdown only  Ctrl+Shift+M", [this] { toggleMarkdownOnly(); });
    markdownButton->setObjectName("markdownOnly");
    markdownButton->setCheckable(true);
    readButton = tool(nav, "book-open", "Toggle reading view  Ctrl+E", [this] { toggleReading(); });
    tool(nav, "ellipsis", "More options", [this] { actionsMenu(); });
    col->addWidget(header);
    col->addWidget(findBar());
    documents = new QStackedWidget;
    documents->setObjectName("paper");
    empty = emptyView();
    documents->addWidget(empty);
    col->addWidget(documents, 1);

    footer = new QWidget;
    auto *bottom = makeLayout<QHBoxLayout>(footer);
    bottom->addStretch();
    auto *status = new QFrame;
    status->setObjectName("status");
    auto *bar = makeLayout<QHBoxLayout>(status, 0, 9);
    bar->setContentsMargins(9, 0, 12, 0);
    state = new QLabel;
    bar->addWidget(state);
    modeButton = tool(
        bar, "pencil-line", "Change view",
        [this] {
            QMenu menu;
            addViewOptions(menu);
            menu.exec(QCursor::pos());
        },
        15);
    stats = new QLabel;
    bar->addWidget(stats);
    bottom->addWidget(status);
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

QWidget *Window::findBar() {
    findPanel = new QFrame;
    auto *bar = makeLayout<QHBoxLayout>(findPanel, 5, 4);
    bar->addStretch();
    findStatus = new QLabel;
    findStatus->setObjectName("muted");
    bar->addWidget(findStatus);
    findText = new QLineEdit;
    findText->setPlaceholderText("Find in note");
    findText->setClearButtonEnabled(true);
    findText->setFixedWidth(210);
    bar->addWidget(findText);
    connect(findText, &QLineEdit::returnPressed, this, [this] { doFind(false); });
    connect(findText, &QLineEdit::textEdited, this, [this] {
        if (active())
            active()->cancelSearch();
        findStatus->clear();
    });
    tool(bar, "chevron-up", "Previous match", [this] { doFind(true); }, 16);
    tool(bar, "chevron-down", "Next match", [this] { doFind(false); }, 16);
    tool(
        bar, "x", "Close find  Esc",
        [this] {
            if (active())
                active()->cancelSearch();
            findPanel->hide();
            if (active())
                active()->focusText();
        },
        16);
    findPanel->hide();
    return findPanel;
}

QWidget *Window::detailsPane() {
    details = new QFrame;
    details->setMinimumWidth(165);
    details->setMaximumWidth(490);
    auto *col = makeLayout<QVBoxLayout>(details);
    auto *top = new QFrame;
    top->setObjectName("nav");
    top->setFixedHeight(40);
    auto *row = makeLayout<QHBoxLayout>(top, 5, 3);
    auto *headings = tool(row, "list", "Outline", [this] {
        outline = true;
        updateDetails();
    });
    auto *links = tool(row, "link-2", "Outgoing links", [this] {
        outline = false;
        updateDetails();
    });
    auto *group = new QButtonGroup(this);
    for (auto *button : {headings, links}) {
        group->addButton(button);
        button->setCheckable(true);
    }
    headings->setChecked(true);
    row->addStretch();
    col->addWidget(top);
    toc = new QListWidget;
    toc->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    toc->setContentsMargins(6, 6, 6, 6);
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
                auto *item = new QListWidgetItem(Ui::icon("link-2", "#aaa", 14), value, toc);
                item->setData(Qt::UserRole, value);
            }
        }
    }
    if (!toc->count())
        toc->addItem(outline ? "No headings" : "No outgoing links");
}

void Window::toggleLeft() { files->setVisible(files->isHidden()); }
void Window::toggleRight() {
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
void Window::showFind() {
    if (!active())
        return;
    findPanel->show();
    findText->setFocus();
    findText->selectAll();
}
void Window::doFind(bool backward) {
    if (active())
        active()->findNext(findText->text(), backward);
}
