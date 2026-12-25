#include "Explorer.h"
#include "SearchPanel.h"
#include "TagsDialog.h"
#include "Theme.h"
#include "Window.h"
#include "editor/Editor.h"
#include "search/Search.h"
#include "workspace/Vault.h"
#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QShortcut>
#include <QTabBar>
#include <QUrl>
#include <QVBoxLayout>

void Window::registerCommands() {
    auto command = [&](QString label, QString key, auto fn) {
        auto *action = new QAction(label, this);
        if (!key.isEmpty())
            action->setShortcut(QKeySequence(key));
        addAction(action);
        commands << action;
        connect(action, &QAction::triggered, this, fn);
        return action;
    };
    command("New note", "Ctrl+N", [this] { newNote(); });
    command("New folder", "Ctrl+Shift+N", [this] { create(files->selection(), true); });
    command("New workspace", {}, [this] { newWorkspace(); });
    command("Manage backups", {}, [this] { showSettings(2); });
    command("Git history and push", {}, [this] { showSettings(3); });
    command("Pull from origin", {}, [this] { syncNow(WorkspaceHistory::Pull); });
    command("Commit and push to origin", {}, [this] { syncNow(WorkspaceHistory::Push); });
    command("Open workspace", "Ctrl+Shift+O", [this] { switchWorkspace(); });
    command("Quick switcher", "Ctrl+O", [this] { choose(false); });
    command("Search workspace", "Ctrl+Shift+F", [this] { search->open(true, false); });
    command("Replace in workspace", "Ctrl+Shift+H", [this] { search->open(true, true); });
    command("Replace in note", "Ctrl+H", [this] { search->open(false, true); });
    command("Search pattern cheat sheet", {}, [this] { search->cheatSheet(); });
    command("File history", {}, [this] {
        if (active())
            showLocalHistory(active()->path());
    });
    command("Edit tags", "Ctrl+Alt+T", [this] {
        if (active())
            editTags(active()->path());
    });
    command("Undo replacement", {}, [this] { search->undoReplace(); });
    command("Redo replacement", {}, [this] { search->undoReplace(true); });
    command("Quick search files and tags", "Ctrl+Alt+F", [this] {
        files->show();
        files->showSearch();
    });
    command("Show files", "Ctrl+Shift+L", [this] {
        files->show();
        files->showFiles();
    });
    command("Today's note", "Ctrl+Alt+D", [this] { daily(); });
    command("Find in note", "Ctrl+F", [this] { showFind(); });
    command("Find next", "F3", [this] { search->step(false); });
    command("Find previous", "Shift+F3", [this] { search->step(true); });
    command("Save current note", "Ctrl+S", [this] {
        if (active())
            active()->flush(true);
    });
    command("Toggle reading view", "Ctrl+E", [this] { toggleReading(); });
    command("Toggle source mode", "Ctrl+Shift+E", [this] {
        cycleMode(active() && active()->mode() == NotePane::Source ? NotePane::Live : NotePane::Source);
    });
    command("Toggle Markdown only", "Ctrl+Shift+M", [this] { toggleMarkdownOnly(); });
    auto *zoomIn = command("Zoom in", "Ctrl++", [this] { setEditorZoom(editorZoom + 10); });
    // The plus key can arrive as Shift+Equal or Shift+Plus depending on the keyboard layout.
    zoomIn->setShortcuts({zoomIn->shortcut(), QKeySequence("Ctrl+Shift++"), QKeySequence("Ctrl+="),
                          QKeySequence("Ctrl+Shift+=")});
    command("Zoom out", "Ctrl+-", [this] { setEditorZoom(editorZoom - 10); });
    command("Reset zoom", "Ctrl+0", [this] { setEditorZoom(100); });
    command("Insert image", "Ctrl+Shift+I", [this] { insertImage(); });
    command("Rename note", "F2", [this] {
        if (active())
            renameEntry(active()->path());
    });
    command("Toggle bookmark", "Ctrl+D", [this] {
        if (active())
            files->setBookmark(active()->path(), !files->bookmarked(active()->path()));
    });
    command("Toggle left sidebar", "Ctrl+\\", [this] { toggleLeft(); });
    command("Toggle right sidebar", "Ctrl+Shift+\\", [this] { toggleRight(); });
    command("Back", "Alt+Left", [this] { historyStep(-1); });
    command("Forward", "Alt+Right", [this] { historyStep(1); });
    command("Previous section", "Ctrl+Alt+Left", [this] {
        if (active())
            active()->navigate(false);
    });
    command("Next section", "Ctrl+Alt+Right", [this] {
        if (active())
            active()->navigate(true);
    });
    command("Close tab", "Ctrl+W", [this] { closeTab(tabs->currentIndex()); });
    command("Next tab", "Ctrl+Tab", [this] {
        if (tabs->count())
            tabs->setCurrentIndex((tabs->currentIndex() + 1) % tabs->count());
    });
    command("Previous tab", "Ctrl+Shift+Tab", [this] {
        if (tabs->count())
            tabs->setCurrentIndex((tabs->currentIndex() + tabs->count() - 1) % tabs->count());
    });
    command("Refresh files", "F5", [this] {
        files->refresh();
        if (active())
            active()->checkExternal();
    });
    command("Toggle full screen", "F11", [this] { isFullScreen() ? showNormal() : showFullScreen(); });
    command("Appearance and color scheme", {}, [this] { showSettings(4); });
    command("Settings", "Ctrl+,", [this] { settings(); });
    command("Keyboard shortcuts", "F1", [this] { help(); });
    new QShortcut(QKeySequence("Ctrl+P"), this, [this] { choose(true); });
    new QShortcut(QKeySequence("Escape"), this, [this] {
        if (active())
            active()->cancelSearch();
        search->dismiss();
        if (active())
            active()->focusText();
    });
}

void Window::addViewOptions(QMenu &menu) {
    for (const auto &option : viewOptions) {
        auto *action =
            menu.addAction(option.label, this, [this, mode = option.mode] { cycleMode(mode); });
        action->setCheckable(true);
        action->setChecked(active() && active()->mode() == option.mode);
    }
}

void Window::actionsMenu() {
    if (!active())
        return;
    QMenu menu;
    const auto path = active()->path();
    addViewOptions(menu);
    menu.addSeparator();
    menu.addAction(Ui::icon("image"), "Insert image…", this, &Window::insertImage);
    menu.addAction(Ui::icon("history"), "File history…", this,
                   [this, path] { showLocalHistory(path); });
    menu.addAction(Ui::icon("tag"), "Edit tags…", this, [this, path] { editTags(path); });
    menu.addAction(Ui::icon("search"), "Find in note", this, &Window::showFind);
    menu.addAction(Ui::icon("text-search"), "Replace in note…", this,
                   [this] { search->open(false, true); });
    menu.addAction(Ui::icon("bookmark"), files->bookmarked(path) ? "Remove bookmark" : "Bookmark", this,
                   [this, path] { files->setBookmark(path, !files->bookmarked(path)); });
    menu.addAction(Ui::icon("pencil-line"), "Rename…", this, [this, path] { renameEntry(path); });
    menu.addAction(Ui::icon("copy"), "Copy file path", this,
                   [path] { QApplication::clipboard()->setText(QDir::toNativeSeparators(path)); });
    menu.addAction(Ui::icon("folder-open"), "Open containing folder", this, [path] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
    });
    menu.addAction(Ui::icon("rotate-ccw"), "Reload from disk", this, [this] { active()->reload(); });
    menu.addSeparator();
    menu.addAction(Ui::icon("trash-2"), "Move to trash…", this, [this, path] { trash(path); });
    menu.exec(QCursor::pos());
}

namespace {
class FilterBox : public QLineEdit {
  public:
    QListWidget *list;
    void keyPressEvent(QKeyEvent *e) override {
        if (e->key() == Qt::Key_Down || e->key() == Qt::Key_Up) {
            const auto row = list->currentRow() + (e->key() == Qt::Key_Up ? -1 : 1);
            list->setCurrentRow(qBound(0, row, qMax(0, list->count() - 1)));
            return;
        }
        QLineEdit::keyPressEvent(e);
    }
};
} // namespace

void Window::choose(bool actions) {
    QDialog dialog(this);
    dialog.setWindowTitle(actions ? "Command palette" : "Quick switcher");
    dialog.resize(qMin(590, width() - 40), 398);
    Ui::darkTitleBar(&dialog);
    auto *layout = new QVBoxLayout(&dialog);
    auto *input = new FilterBox;
    input->setPlaceholderText(actions ? "Type a command…" : "Find a note by name or folder…");
    layout->addWidget(input);
    auto *list = new QListWidget;
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setTextElideMode(Qt::ElideMiddle);
    input->list = list;
    layout->addWidget(list);
    const auto notes = files->notes();
    auto filter = [&] {
        list->clear();
        const auto terms = input->text().split(' ', Qt::SkipEmptyParts);
        const bool glob = !actions && Search::hasMagic(input->text());
        const auto count = actions ? commands.size() : notes.size();
        for (int i = 0; i < count && list->count() < 150; ++i) {
            const auto label = actions ? commands[i]->text() : notes[i];
            bool match = !glob || Search::matchesPath(label, input->text());
            if (!glob)
                for (const auto &term : terms)
                    if (!label.contains(term, Qt::CaseInsensitive)) {
                        match = false;
                        break;
                    }
            if (!match)
                continue;
            const auto text =
                actions ? label + "       " + commands[i]->shortcut().toString(QKeySequence::NativeText)
                        : label;
            auto *item = new QListWidgetItem(
                Ui::icon(actions ? "square-terminal" : "file-text", "@accent", 16), text, list);
            item->setData(Qt::UserRole, i);
        }
        list->setCurrentRow(0);
    };
    connect(input, &QLineEdit::textChanged, &dialog, filter);
    connect(input, &QLineEdit::returnPressed, &dialog, &QDialog::accept);
    connect(list, &QListWidget::itemClicked, &dialog, &QDialog::accept);
    connect(list, &QListWidget::itemActivated, &dialog, &QDialog::accept);
    filter();
    if (dialog.exec() != QDialog::Accepted || !list->currentItem())
        return;
    const auto index = list->currentItem()->data(Qt::UserRole).toInt();
    if (actions)
        commands[index]->trigger();
    else
        openNote(QDir(root).filePath(notes[index]));
}

void Window::help() {
    QMessageBox::information(
        this, "Keyboard shortcuts",
        "Ctrl+P     Find any command or shortcut\n"
        "Ctrl+O     Jump to a note\n"
        "Ctrl+N     Create a note\n"
        "Ctrl+Shift+O     Open a workspace\n\n"
        "Ctrl+F / Ctrl+H     Find or replace in note\n"
        "Ctrl+Shift+F / H     Search or replace across files\n"
        "Ctrl+Alt+T     Edit tags\n"
        "Ctrl+Alt+F     Quick file and tag search\n"
        "Ctrl+Z / Ctrl+Shift+Z     Undo or redo replacements\n\n"
        "Ctrl+E     Toggle reading view\n"
        "Ctrl+Shift+E     Toggle source mode\n"
        "Ctrl+Shift+M     Toggle Markdown only\n"
        "Ctrl++ / Ctrl+- / Ctrl+0     Zoom in, zoom out or reset editor text\n"
        "Ctrl+B / I / K     Bold, italic or link\n"
        "Ctrl+Enter     Toggle task\n"
        "Ctrl+click     Follow a link while editing\n\n"
        "Paste or drop an image, then select the preview to change its size or alignment.\n\n"
        "Settings → Backups keeps two days of hourly copies by default.\n"
        "Use Pull before editing and Push to commit and send your changes.");
}

void Window::editTags(const QString &path) {
    if (timeline.recovering())
        return;
    if (!active() || active()->path() != path)
        openNote(path);
    auto *pane = active();
    if (!pane || pane->path() != path)
        return;
    if (pane->start() && (!pane->flush() || !pane->load(0)))
        return;
    if (pane->mode() == NotePane::Read)
        pane->setMode(pane->editingMode());
    TagsDialog dialog(pane, this);
    dialog.exec();
    if (!dialog.searchTag().isEmpty())
        search->open(true, false, dialog.searchTag());
    else
        pane->focusText();
}
