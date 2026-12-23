#include "Explorer.h"
#include "Theme.h"
#include "app/Diagnostics.h"
#include <QBoxLayout>
#include <QButtonGroup>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QSettings>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QtConcurrentRun>

namespace {
class FileTree final : public QTreeWidget {
  protected:
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton && !itemAt(event->position().toPoint()))
            clearSelection();
        QTreeWidget::mousePressEvent(event);
    }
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
    setMinimumWidth(165);
    setMaximumWidth(540);
    auto *col = new QVBoxLayout(this);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(0);

    auto *top = new QFrame;
    top->setObjectName("nav");
    top->setFixedHeight(40);
    auto *nav = new QHBoxLayout(top);
    nav->setContentsMargins(10, 4, 8, 4);
    nav->setSpacing(4);
    col->addWidget(top);
    auto *group = new QButtonGroup(this);
    stack = new QStackedWidget;
    col->addWidget(stack, 1);
    auto tab = [&](QString name, QString tip) {
        auto *b = Ui::button(name, tip);
        group->addButton(b, group->buttons().size());
        b->setCheckable(true);
        nav->addWidget(b);
        return b;
    };
    filesTab = tab("files", "Files");
    searchTab = tab("search", "Search workspace  Ctrl+Shift+F");
    tab("bookmark", "Bookmarks");
    nav->addStretch();
    filesTab->setChecked(true);
    connect(group, &QButtonGroup::idClicked, this, [this](int i) {
        stack->setCurrentIndex(i);
        if (i == 1) {
            query->setFocus();
            query->selectAll();
        }
    });

    auto *files = new QWidget;
    auto *list = new QVBoxLayout(files);
    list->setContentsMargins(7, 5, 7, 4);
    list->setSpacing(4);
    auto *tools = row(list);
    tools->addStretch();
    auto tool = [&](QString name, QString tip, auto fn) {
        auto *b = Ui::button(name, tip, 17);
        tools->addWidget(b);
        connect(b, &QToolButton::clicked, this, fn);
    };
    tool("square-pen", "New note  Ctrl+N", [this] { emit createRequested(selection(), false); });
    tool("folder-plus", "New folder  Ctrl+Shift+N", [this] { emit createRequested(selection(), true); });
    tool("arrow-down-a-z", "Reverse name order", [this] {
        reverse = !reverse;
        renderTree();
    });
    tool("chevrons-down-up", "Collapse all folders", [this] { tree->collapseAll(); });
    tools->addStretch();
    tree = new FileTree;
    tree->setObjectName("files");
    tree->setStyleSheet("QTreeView {selection-background-color:#262626;} QTreeView::item:selected "
                        "{background:#3b3b3b;}");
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
    query = new QLineEdit;
    query->setPlaceholderText("Search files and contents");
    query->setClearButtonEnabled(true);
    query->setMaxLength(512);
    searchLayout->addWidget(query);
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
    stack->addWidget(pins);
    for (auto *view : {results, pins}) {
        view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        view->setTextElideMode(Qt::ElideMiddle);
        connect(view, &QListWidget::itemClicked, this, openResult);
        connect(view, &QListWidget::itemActivated, this, openResult);
    }
    auto *bottom = new QFrame;
    bottom->setObjectName("profile");
    auto *bar = new QHBoxLayout(bottom);
    bar->setContentsMargins(7, 6, 6, 6);
    bar->setSpacing(1);
    profile = Ui::button("chevrons-up-down", "Open another workspace  Ctrl+Shift+O", 16);
    profile->setMaximumWidth(QWIDGETSIZE_MAX);
    profile->setMinimumWidth(34);
    profile->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    profile->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    profile->setStyleSheet("font-weight:600; color:#d2d2d2;");
    auto *help = Ui::button("circle-help", "Keyboard shortcuts");
    auto *settings = Ui::button("settings", "Settings  Ctrl+,");
    bar->addWidget(profile, 1);
    bar->addWidget(help);
    bar->addWidget(settings);
    col->addWidget(bottom);
    connect(profile, &QToolButton::clicked, this, &Explorer::workspaceRequested);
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
    tree->clear();
    query->clear();
    search();
    showFiles();
    profile->setText(QDir(folder).dirName());
    profile->setToolTip(folder + "\nOpen another workspace  Ctrl+Shift+O");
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
    // Rebuilding the tree temporarily clears Qt's selection.
    const QSignalBlocker blocker(tree);
    QSet<QString> expanded;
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

void Explorer::contextMenu(QPoint pos) {
    auto *item = tree->itemAt(pos);
    auto path = item ? QDir(folder).filePath(item->data(0, Qt::UserRole).toString()) : folder;
    bool dir = QFileInfo(path).isDir();
    QMenu menu;
    const auto directory = !item ? selection() : dir ? path : QFileInfo(path).absolutePath();
    menu.addAction(Ui::icon("square-pen"), "New note", this,
                   [=, this] { emit createRequested(directory, false); });
    menu.addAction(Ui::icon("folder-plus"), "New folder", this,
                   [=, this] { emit createRequested(directory, true); });
    if (item) {
        menu.addSeparator();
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

void Explorer::showFiles() { filesTab->click(); }
void Explorer::showSearch() { searchTab->click(); }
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
    for (auto &name : bookmarks)
        if (name == old || name.startsWith(old + "/"))
            name = to.isEmpty() ? QString() : Vault::relative(folder, to) + name.mid(old.size());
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
        auto *item = new QListWidgetItem(Ui::icon("bookmark", "#b299ff", 15), noteLabel(name), pins);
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
            Ui::icon(hit.snippet.isEmpty() ? "file-text" : "text-search", "#999999", 15),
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
