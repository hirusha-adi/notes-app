#include "Explorer.h"
#include "FileTree.h"
#include "Theme.h"
#include "app/Diagnostics.h"
#include <QBoxLayout>
#include <QDesktopServices>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QSettings>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStylePainter>
#include <QUrl>
#include <QtConcurrentRun>

namespace {
// A single native button owns the entire row, including its trailing hint.
// Long workspace names elide before the chevron on narrow sidebars.
class SidebarButton final : public QToolButton {
  public:
    SidebarButton(const QString &label, const QString &glyph, const QString &shortcut = {},
                  bool primary = false, bool workspace = false)
        : hint(shortcut), workspace(workspace) {
        setAccessibleName(label);
        setText(label);
        setObjectName(workspace ? "workspace" : primary ? "newNote" : "sidebarAction");
        setToolTip(shortcut.isEmpty() ? label : label + "  " + shortcut);
        setFocusPolicy(Qt::TabFocus);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        const int size = workspace ? 29 : 17;
        setFixedHeight(workspace ? 42 : primary ? 35 : 31);
        setIconSize(QSize(size, size));
        setIcon(workspace ? QIcon(":/vesper.svg") : Ui::icon(glyph, primary ? "@onAccent" : "", size));
    }

  protected:
    void paintEvent(QPaintEvent *) override {
        QStylePainter painter(this);
        QStyleOptionToolButton option;
        initStyleOption(&option);
        option.icon = {};
        option.text = {};
        painter.drawComplexControl(QStyle::CC_ToolButton, option);
        const int iconSize = this->iconSize().width();
        const bool tight = width() < 140 && !workspace;
        const auto label = text();
        const bool iconOnly = tight && width() < 16 + iconSize + fontMetrics().horizontalAdvance(label);
        const int x = iconOnly ? (width() - iconSize) / 2 : workspace ? 4 : tight ? 5 : 10;
        icon().paint(&painter, QRect(x, (height() - iconSize) / 2, iconSize, iconSize), Qt::AlignCenter,
                     QIcon::Normal, isChecked() ? QIcon::On : QIcon::Off);
        if (iconOnly)
            return;
        const int left = x + iconSize + (tight ? 6 : 10);
        int right = width() - (tight ? 5 : 10);
        painter.setPen(palette().buttonText().color());
        if (workspace) {
            Ui::icon("chevrons-up-down", {}, 15)
                .paint(&painter, right - 13, (height() - 15) / 2, 15, 15);
            right -= 22;
        } else if (!hint.isEmpty()) {
            painter.save();
            auto hintFont = font();
            hintFont.setWeight(QFont::Medium);
            hintFont.setPixelSize(11);
            painter.setFont(hintFont);
            const int w = painter.fontMetrics().horizontalAdvance(hint);
            if (right - left - fontMetrics().horizontalAdvance(label) > w + 12) {
                painter.setOpacity(.70);
                painter.drawText(QRect(right - w, 0, w, height()), Qt::AlignCenter, hint);
                right -= w + 12;
            }
            painter.restore();
        }
        const QRect area(left, 0, qMax(0, right - left), height());
        painter.drawText(area, Qt::AlignVCenter | Qt::AlignLeft,
                         fontMetrics().elidedText(label, Qt::ElideRight, area.width()));
    }

  private:
    QString hint;
    bool workspace;
};

QHBoxLayout *row(QBoxLayout *parent) {
    auto *layout = new QHBoxLayout;
    layout->setSpacing(2);
    parent->addLayout(layout);
    return layout;
}

QString parentOf(const QString &path) {
    return path.contains('/') ? path.left(path.lastIndexOf('/')) : QString();
}
} // namespace

Explorer::Explorer(QWidget *parent) : QFrame(parent) {
    setObjectName("side");
    setMinimumWidth(194);
    setMaximumWidth(540);
    auto *col = new QVBoxLayout(this);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(0);
    auto *navigation = new QVBoxLayout;
    navigation->setContentsMargins(12, 5, 12, 0);
    navigation->setSpacing(4);
    col->addLayout(navigation);
    profile = new SidebarButton("Workspace", {}, {}, false, true);
    navigation->addWidget(profile);
    connect(profile, &QToolButton::clicked, this, [this] {
        QMenu menu;
        menu.addAction(Ui::icon("folder-open"), "Open workspace…", this, &Explorer::workspaceRequested);
        menu.addAction(Ui::icon("folder-plus"), "New workspace…", this,
                       &Explorer::newWorkspaceRequested);
        menu.addSeparator();
        menu.addAction(Ui::icon("files"), "Show workspace folder", this,
                       [this] { QDesktopServices::openUrl(QUrl::fromLocalFile(folder)); });
        menu.exec(profile->mapToGlobal(QPoint(0, profile->height())));
    });
    navigation->addSpacing(6);
    auto *actions = row(navigation);
    actions->setSpacing(7);
    auto *create = new SidebarButton("New note", "plus", "Ctrl+N", true);
    create->setObjectName("newNote");
    actions->addWidget(create, 1);
    auto *folderButton = Ui::button("folder-plus", "New folder  Ctrl+Shift+N", 17);
    folderButton->setObjectName("newFolder");
    folderButton->setFixedSize(35, 35);
    actions->addWidget(folderButton);
    connect(create, &QToolButton::clicked, this, [this] { emit createRequested(selection(), false); });
    connect(folderButton, &QToolButton::clicked, this,
            [this] { emit createRequested(selection(), true); });
    navigation->addSpacing(1);
    query = new QLineEdit;
    query->setObjectName("workspaceSearch");
    query->setAccessibleName("Search workspace");
    query->setPlaceholderText("Notes, globs or #tags");
    query->setToolTip("Quick search  Ctrl+Alt+F\nTry *est, {t,l}est, #work or tag:urgent");
    query->addAction(Ui::icon("search", {}, 16), QLineEdit::LeadingPosition);
    auto *advanced = query->addAction(Ui::icon("filters", {}, 16), QLineEdit::TrailingPosition);
    advanced->setToolTip("Search and replace  Ctrl+Shift+F");
    connect(advanced, &QAction::triggered, this, &Explorer::advancedRequested);
    query->setClearButtonEnabled(true);
    query->setFixedHeight(34);
    query->setMaxLength(512);
    navigation->addWidget(query);
    navigation->addSpacing(2);
    bookmarksTab = new SidebarButton("Bookmarks", "bookmark");
    bookmarksTab->setCheckable(true);
    navigation->addWidget(bookmarksTab);
    navigation->addSpacing(8);
    auto *line = new QFrame;
    line->setObjectName("rule");
    line->setFixedHeight(1);
    navigation->addWidget(line);
    stack = new QStackedWidget;
    col->addWidget(stack, 1);
    auto *files = new QWidget;
    auto *list = new QVBoxLayout(files);
    list->setContentsMargins(8, 7, 8, 4);
    list->setSpacing(4);
    auto *filesHeading = new QFrame;
    filesHeading->setObjectName("filesHeading");
    filesHeading->setToolTip("Drop here to move to the workspace root");
    list->addWidget(filesHeading);
    auto *tools = new QHBoxLayout(filesHeading);
    tools->setContentsMargins(0, 0, 0, 0);
    tools->setSpacing(2);
    tools->addSpacing(11);
    auto *heading = new QLabel("FILES");
    heading->setObjectName("category");
    tools->addWidget(heading);
    tools->addSpacing(5);
    noteCount = new QLabel;
    noteCount->setObjectName("count");
    tools->addWidget(noteCount);
    tools->addStretch();
    auto tool = [&](QString name, QString tip, auto fn) {
        auto *b = Ui::button(name, tip, 16);
        tools->addWidget(b);
        connect(b, &QToolButton::clicked, this, fn);
    };
    tool("arrow-down-a-z", "Reverse name order", [this] {
        reverse = !reverse;
        renderTree();
    });
    tool("chevrons-down-up", "Collapse all folders", [this] { tree->collapseAll(); });
    auto *fileTree = new FileTree(filesHeading, heading);
    connect(fileTree, &FileTree::moveRequested, this,
            [this](const QString &path, const QString &target) {
                const QDir workspace(folder);
                emit moveRequested(workspace.filePath(path), workspace.filePath(target));
            });
    tree = fileTree;
    tree->setObjectName("files");
    tree->setIconSize({16, 16});
    tree->setHeaderHidden(true);
    tree->setIndentation(16);
    tree->setUniformRowHeights(true);
    tree->setExpandsOnDoubleClick(false);
    tree->setAnimated(false);
    tree->setContextMenuPolicy(Qt::CustomContextMenu);
    tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    tree->setTextElideMode(Qt::ElideMiddle);
    list->addWidget(tree);
    stack->addWidget(files);
    connect(tree, &QTreeWidget::itemSelectionChanged, this, [this] {
        const auto selected = tree->selectedItems();
        selectedPath = selected.isEmpty()
                           ? QString()
                           : QDir(folder).filePath(selected.first()->data(0, Qt::UserRole).toString());
    });
    auto activate = [this](QTreeWidgetItem *item) {
        if (item->data(0, Qt::UserRole + 1).toBool())
            item->setExpanded(!item->isExpanded());
        else
            emit openRequested(QDir(folder).filePath(item->data(0, Qt::UserRole).toString()));
    };
    connect(tree, &QTreeWidget::itemClicked, this, activate);
    connect(tree, &QTreeWidget::itemActivated, this, [activate](QTreeWidgetItem *item) {
        if (!item->data(0, Qt::UserRole + 1).toBool())
            activate(item);
    });
    connect(tree, &QTreeWidget::customContextMenuRequested, this, &Explorer::contextMenu);
    auto *searchPage = new QWidget;
    auto *searchLayout = new QVBoxLayout(searchPage);
    searchLayout->setContentsMargins(10, 12, 10, 4);
    progress = new QLabel;
    progress->setObjectName("muted");
    searchLayout->addWidget(progress);
    results = new QListWidget;
    results->setObjectName("searchResults");
    searchLayout->addWidget(results);
    stack->addWidget(searchPage);
    delay.setSingleShot(true);
    delay.setInterval(230);
    connect(query, &QLineEdit::textChanged, this, [this] {
        stopSearch();
        results->clear();
        bookmarksTab->setChecked(false);
        const bool searching = !query->text().trimmed().isEmpty();
        stack->setCurrentIndex(searching ? 1 : 0);
        if (searching)
            delay.start();
    });
    connect(stack, &QStackedWidget::currentChanged, this, [this](int index) {
        if (index != 1)
            stopSearch();
        else if (!query->text().isEmpty())
            delay.start();
    });
    connect(&delay, &QTimer::timeout, this, &Explorer::search);
    connect(query, &QLineEdit::returnPressed, this, [this] {
        if (results->count() && results->item(0)->data(Qt::UserRole).isValid())
            emit results->itemClicked(results->item(0));
    });
    auto openResult = [this](QListWidgetItem *item) {
        const auto path = item->data(Qt::UserRole).toString();
        if (!path.isEmpty())
            emit openRequested(QDir(folder).filePath(path), item->data(Qt::UserRole + 1).toLongLong(),
                               item->data(Qt::UserRole + 2).toString());
    };
    pins = new QListWidget;
    pins->setObjectName("bookmarks");
    auto *favorites = new QWidget;
    auto *bookmarksLayout = new QVBoxLayout(favorites);
    bookmarksLayout->setContentsMargins(9, 10, 9, 4);
    auto *bookmarksHeading = row(bookmarksLayout);
    bookmarksHeading->addSpacing(10);
    auto *pinned = new QLabel("BOOKMARKS");
    pinned->setObjectName("category");
    bookmarksHeading->addWidget(pinned);
    bookmarksHeading->addStretch();
    auto *close = Ui::button("x", "Show files  Ctrl+Shift+L", 15);
    bookmarksHeading->addWidget(close);
    bookmarksLayout->addWidget(pins);
    stack->addWidget(favorites);
    connect(close, &QToolButton::clicked, this, &Explorer::showFiles);
    connect(bookmarksTab, &QToolButton::clicked, this, [this](bool checked) {
        query->clear();
        bookmarksTab->setChecked(checked);
        stack->setCurrentIndex(checked ? 2 : 0);
    });
    for (auto *view : {results, pins}) {
        view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        view->setTextElideMode(Qt::ElideMiddle);
        view->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(view, &QListWidget::customContextMenuRequested, this, [this, view](QPoint pos) {
            const auto *item = view->itemAt(pos);
            if (!item || !item->data(Qt::UserRole).isValid())
                return;
            const auto path = QDir(folder).filePath(item->data(Qt::UserRole).toString());
            QMenu menu;
            addTerminalAction(menu, QFileInfo(path).absolutePath());
            menu.exec(view->viewport()->mapToGlobal(pos));
        });
        connect(view, &QListWidget::itemClicked, this, openResult);
        connect(view, &QListWidget::itemActivated, this, openResult);
    }
    auto *bottom = new QFrame;
    bottom->setObjectName("profile");
    auto *footer = new QVBoxLayout(bottom);
    footer->setContentsMargins(10, 7, 10, 9);
    footer->setSpacing(2);
    recovery = new QVBoxLayout;
    footer->addLayout(recovery);
    auto *history = new SidebarButton("Backups", "history");
    history->setObjectName("historyButton");
    recovery->addWidget(history);
    auto *git = new SidebarButton("Git history", "git");
    recovery->addWidget(git);
    auto *bar = row(footer);
    auto *settings = new SidebarButton("Settings", "settings");
    settings->setToolTip("Settings  Ctrl+,");
    bar->addWidget(settings, 1);
    auto *appearance = Ui::button("palette", "Appearance", 17);
    auto *help = Ui::button("circle-help", "Keyboard shortcuts  F1", 17);
    bar->addWidget(appearance);
    bar->addWidget(help);
    col->addWidget(bottom);
    connect(history, &QToolButton::clicked, this, &Explorer::historyRequested);
    connect(git, &QToolButton::clicked, this, &Explorer::gitRequested);
    connect(appearance, &QToolButton::clicked, this, &Explorer::appearanceRequested);
    connect(settings, &QToolButton::clicked, this, &Explorer::settingsRequested);
    connect(help, &QToolButton::clicked, this, &Explorer::helpRequested);
    connect(&scanner, &QFutureWatcherBase::finished, this, [this] {
        if (scanRoot == folder) {
            auto next = scanner.result();
            Diagnostics::log("Indexed workspace | notes", next.notes.size(), "| folders",
                             next.folders.size());
            if (next.folders != index.folders || next.notes != index.notes) {
                index = std::move(next);
                renderTree();
                if (!query->text().isEmpty())
                    delay.start();
            }
            emit indexed();
        }
        scanRoot.clear();
        if (again) {
            again = false;
            refresh();
        }
    });
}

void Explorer::resizeEvent(QResizeEvent *event) {
    QFrame::resizeEvent(event);
    // Keep the file list usable on smaller desktops and tiled windows.
    const auto direction = height() < 530 ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom;
    if (recovery->direction() != direction)
        recovery->setDirection(direction);
}

Explorer::~Explorer() {
    if (finder)
        finder->cancel();
}

QString Explorer::noteLabel(const QString &path, bool includeFolders) const {
    auto label = includeFolders ? path : path.section('/', -1);
    if (!showExtensions)
        label.truncate(label.lastIndexOf('.'));
    return label;
}

QString Explorer::hitLabel(const QString &path, const QString &snippet) const {
    return snippet.isEmpty() ? noteLabel(path, true) : noteLabel(path) + " — " + snippet;
}

void Explorer::setShowExtensions(bool show) {
    if (showExtensions == show)
        return;
    showExtensions = show;
    // Change labels in place. The real path, selection, expansion state and
    // search offsets stay intact, even while the search worker is running.
    tree->setUpdatesEnabled(false);
    for (const auto &name : std::as_const(index.notes))
        if (auto *item = items.value(name))
            item->setText(0, noteLabel(name));
    tree->sortItems(0, reverse ? Qt::DescendingOrder : Qt::AscendingOrder);
    tree->setUpdatesEnabled(true);
    for (int i = 0; i < results->count(); ++i) {
        auto *item = results->item(i);
        item->setText(
            hitLabel(item->data(Qt::UserRole).toString(), item->data(Qt::UserRole + 3).toString()));
    }
    for (int i = 0; i < pins->count(); ++i) {
        auto *item = pins->item(i);
        if (item->data(Qt::UserRole).isValid())
            item->setText(noteLabel(item->data(Qt::UserRole).toString()));
    }
}

void Explorer::setRoot(const QString &path) {
    if (Vault::isBackupPath({}, path))
        return;
    Diagnostics::log("Workspace", path);
    // A restore reopens the same folder. Discard any scan of its old
    // contents so it cannot briefly reopen a note from before recovery.
    scanRoot.clear();
    again = false;
    folder = path;
    selectedPath.clear();
    index = {};
    items.clear();
    movedFolders.clear();
    tree->clear();
    query->clear();
    search();
    showFiles();
    profile->setText(QDir(folder).dirName());
    profile->setToolTip(folder + "\nWorkspace options");
    noteCount->clear();
    key = "bookmarks/" + QString::fromLatin1(folder.toUtf8().toBase64(QByteArray::Base64UrlEncoding));
    bookmarks = QSettings().value(key).toStringList();
    renderBookmarks();
    refresh();
}
void Explorer::refresh() {
    if (scanner.isRunning() || !scanRoot.isEmpty()) {
        again = true;
        return;
    }
    scanRoot = folder;
    scanner.setFuture(QtConcurrent::run(Vault::scan, folder));
}

void Explorer::renderTree() {
    noteCount->setText(QLocale().toString(index.notes.size()));
    // Rebuilding the tree temporarily clears Qt's selection.
    const QSignalBlocker blocker(tree);
    QSet<QString> expanded;
    expanded.swap(movedFolders);
    for (auto it = items.cbegin(); it != items.cend(); ++it)
        if (it.value()->isExpanded())
            expanded.insert(it.key());
    tree->setUpdatesEnabled(false);
    items.clear();
    tree->clear();
    auto add = [&](const QString &path, bool dir) {
        auto *parent = items.value(parentOf(path), tree->invisibleRootItem());
        auto *item = new QTreeWidgetItem;
        item->setText(0, dir ? path.section('/', -1) : noteLabel(path));
        item->setIcon(0, dir ? Ui::icon("folder", "@accent", 16) : Ui::icon("file-text", "@faint", 16));
        item->setToolTip(0, path);
        item->setData(0, Qt::UserRole, path);
        item->setData(0, Qt::UserRole + 1, dir);
        if (dir)
            item->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
        parent->addChild(item);
        items.insert(path, item);
        if (expanded.contains(path))
            item->setExpanded(true);
    };
    for (const auto &path : index.folders)
        add(path, true);
    for (const auto &path : index.notes)
        add(path, false);
    tree->sortItems(0, reverse ? Qt::DescendingOrder : Qt::AscendingOrder);
    reveal(selectedPath);
    tree->setUpdatesEnabled(true);
}

void Explorer::reveal(const QString &path) {
    // A newly created folder may not have an item until the next scan.
    const QSignalBlocker blocker(tree);
    selectedPath = Vault::isBackupPath(folder, path) ? QString() : path;
    auto *item = items.value(Vault::relative(folder, selectedPath));
    tree->setCurrentItem(item, 0, QItemSelectionModel::ClearAndSelect);
    if (item)
        tree->scrollToItem(item);
}

void Explorer::addTerminalAction(QMenu &menu, const QString &directory) {
    menu.addAction(Ui::icon("square-terminal"), "Open in terminal", this,
                   [this, directory] { emit terminalRequested(directory); });
}

void Explorer::contextMenu(QPoint pos) {
    auto *item = tree->itemAt(pos);
    const auto path = item ? QDir(folder).filePath(item->data(0, Qt::UserRole).toString()) : folder;
    const bool dir = !item || item->data(0, Qt::UserRole + 1).toBool();
    const auto target = dir ? path : QFileInfo(path).absolutePath();
    QMenu menu;
    const auto directory = item ? target : selection();
    menu.addAction(Ui::icon("square-pen"), "New note", this,
                   [=, this] { emit createRequested(directory, false); });
    menu.addAction(Ui::icon("folder-plus"), "New folder", this,
                   [=, this] { emit createRequested(directory, true); });
    addTerminalAction(menu, target);
    if (item) {
        menu.addSeparator();
        if (!dir)
            menu.addAction(Ui::icon("history"), "File history…", this,
                           [this, path] { emit localHistoryRequested(path); });
        if (!dir)
            menu.addAction(Ui::icon("tag"), "Edit tags…", this,
                           [this, path] { emit tagsRequested(path); });
        if (!dir)
            menu.addAction(Ui::icon("bookmark"), bookmarked(path) ? "Remove bookmark" : "Bookmark", this,
                           [=, this] { setBookmark(path, !bookmarked(path)); });
        menu.addAction(Ui::icon("pencil-line"), "Rename", this,
                       [=, this] { emit renameRequested(path); });
        menu.addAction(Ui::icon("trash-2"), "Move to trash", this,
                       [=, this] { emit trashRequested(path); });
    }
    menu.addSeparator();
    menu.addAction(Ui::icon("rotate-ccw"), "Refresh", this, &Explorer::refresh);
    menu.exec(tree->viewport()->mapToGlobal(pos));
}

void Explorer::showFiles() {
    query->clear();
    bookmarksTab->setChecked(false);
    stack->setCurrentIndex(0);
}
void Explorer::showSearch() {
    query->setFocus();
    query->selectAll();
}
bool Explorer::bookmarked(const QString &path) const {
    return bookmarks.contains(Vault::relative(folder, path));
}
void Explorer::setBookmark(const QString &path, bool pin) {
    const auto name = Vault::relative(folder, path);
    bookmarks.removeAll(name);
    if (pin)
        bookmarks.prepend(name);
    renderBookmarks();
}
void Explorer::relocate(const QString &from, const QString &to) {
    const auto old = Vault::relative(folder, from);
    const auto target = to.isEmpty() ? QString() : Vault::relative(folder, to);
    if (!target.isEmpty() && index.folders.contains(old)) {
        // Carry expanded descendants across the asynchronous rescan, including nested folders.
        for (auto it = items.cbegin(); it != items.cend(); ++it)
            if (it.value()->isExpanded() && (it.key() == old || it.key().startsWith(old + "/")))
                movedFolders.insert(target + it.key().mid(old.size()));
    }
    for (auto &name : bookmarks)
        if (name == old || name.startsWith(old + "/"))
            name = target.isEmpty() ? QString() : target + name.mid(old.size());
    bookmarks.removeAll({});
    renderBookmarks();
    refresh();
}
void Explorer::renderBookmarks() {
    // Old sessions may have pinned a recovery copy before _backups was reserved.
    bookmarks.removeIf([this](const QString &name) {
        const auto clean = QDir::cleanPath(name);
        return !QDir::isRelativePath(clean) || clean.startsWith("../") || !Vault::isMarkdown(clean) ||
               Vault::isBackupPath(folder, QDir(folder).filePath(clean));
    });
    QSettings().setValue(key, bookmarks);
    pins->clear();
    for (const auto &name : bookmarks) {
        auto *item = new QListWidgetItem(Ui::icon("bookmark", "@accent", 15), noteLabel(name), pins);
        item->setData(Qt::UserRole, name);
        item->setToolTip(name);
    }
    if (bookmarks.isEmpty())
        pins->addItem("No bookmarks yet");
}

void Explorer::stopSearch() {
    delay.stop();
    progress->hide();
    if (finder) {
        finder->cancel();
        finder->disconnect(this);
        finder->deleteLater();
        finder = nullptr;
    }
}
void Explorer::search() {
    stopSearch();
    results->clear();
    if (stack->currentIndex() != 1)
        return;
    const auto term = query->text().trimmed();
    if (term.isEmpty())
        return;
    progress->setText("Searching…");
    progress->show();
    finder = new QFutureWatcher<Vault::Hit>(this);
    connect(finder, &QFutureWatcherBase::resultReadyAt, this, [this, term](int n) {
        const auto hit = finder->resultAt(n);
        auto *item = new QListWidgetItem(
            Ui::icon(hit.snippet.isEmpty() ? "file-text" : "text-search", "@faint", 15),
            hitLabel(hit.relative, hit.snippet), results);
        item->setToolTip(hit.relative + "\n" + hit.snippet);
        item->setData(Qt::UserRole, hit.relative);
        item->setData(Qt::UserRole + 1, hit.offset);
        if (!hit.snippet.isEmpty()) {
            item->setData(Qt::UserRole + 2, term);
            item->setData(Qt::UserRole + 3, hit.snippet);
        }
    });
    connect(finder, &QFutureWatcherBase::finished, this, [this] {
        auto count = results->count();
        progress->setText(!count         ? tr("No matches")
                          : count >= 200 ? tr("First 200 matches")
                          : count == 1   ? tr("1 match")
                                         : tr("%1 matches").arg(count));
    });
    finder->setFuture(QtConcurrent::run(Vault::search, folder, index.notes, term));
}
