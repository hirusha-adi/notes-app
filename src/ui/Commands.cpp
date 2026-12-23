#include "Explorer.h"
#include "Theme.h"
#include "Window.h"
#include "editor/Editor.h"
#include "workspace/Vault.h"
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QFormLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QSettings>
#include <QShortcut>
#include <QTabBar>
#include <QUrl>

void Window::registerCommands() {
    auto command = [&](QString label, QString key, auto fn) {
        auto *action = new QAction(label, this);
        if (!key.isEmpty())
            action->setShortcut(QKeySequence(key));
        addAction(action);
        commands << action;
        connect(action, &QAction::triggered, this, fn);
    };
    command("New note", "Ctrl+N", [this] { newNote(); });
    command("New folder", "Ctrl+Shift+N", [this] { create(files->selection(), true); });
    command("Open workspace", "Ctrl+Shift+O", [this] { switchWorkspace(); });
    command("Quick switcher", "Ctrl+O", [this] { choose(false); });
    command("Search workspace", "Ctrl+Shift+F", [this] {
        files->show();
        files->showSearch();
    });
    command("Show files", "Ctrl+Shift+L", [this] {
        files->show();
        files->showFiles();
    });
    command("Today's note", "Ctrl+Alt+D", [this] { daily(); });
    command("Find in note", "Ctrl+F", [this] { showFind(); });
    command("Find next", "F3", [this] { doFind(false); });
    command("Find previous", "Shift+F3", [this] { doFind(true); });
    command("Save current note", "Ctrl+S", [this] {
        if (active())
            active()->flush();
    });
    command("Toggle reading view", "Ctrl+E", [this] { toggleReading(); });
    command("Toggle source mode", "Ctrl+Shift+E", [this] {
        cycleMode(active() && active()->mode() == NotePane::Source ? NotePane::Live : NotePane::Source);
    });
    command("Toggle Markdown only", "Ctrl+Shift+M", [this] { toggleMarkdownOnly(); });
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
    command("Settings", "Ctrl+,", [this] { settings(); });
    command("Keyboard shortcuts", "F1", [this] { help(); });
    new QShortcut(QKeySequence("Ctrl+P"), this, [this] { choose(true); });
    new QShortcut(QKeySequence("Escape"), this, [this] {
        if (active())
            active()->cancelSearch();
        if (findPanel->isVisible())
            findPanel->hide();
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
    menu.addAction(Ui::icon("search"), "Find in note", this, &Window::showFind);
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
        const auto count = actions ? commands.size() : notes.size();
        for (int i = 0; i < count && list->count() < 150; ++i) {
            const auto label = actions ? commands[i]->text() : notes[i];
            bool match = true;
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
                Ui::icon(actions ? "square-terminal" : "file-text", "#af9acf", 16), text, list);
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

void Window::settings() {
    QDialog dialog(this);
    dialog.setWindowTitle("Settings");
    dialog.setMinimumWidth(420);
    Ui::darkTitleBar(&dialog);
    auto *form = new QFormLayout(&dialog);
    form->setContentsMargins(22, 22, 22, 22);
    form->setSpacing(16);
    QComboBox mode;
    const auto saved = NotePane::storedMode(QSettings().value("mode", 0).toInt());
    for (const auto &option : viewOptions)
        mode.addItem(option.label, int(option.mode));
    mode.setCurrentIndex(mode.findData(int(saved)));
    form->addRow("Default view for new tabs", &mode);
    auto *path = new QLabel(QDir::toNativeSeparators(root));
    path->setTextFormat(Qt::PlainText);
    path->setTextInteractionFlags(Qt::TextSelectableByMouse);
    path->setWordWrap(true);
    form->addRow("Workspace", path);
    QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(&buttons);
    if (dialog.exec() == QDialog::Accepted)
        QSettings().setValue("mode", mode.currentData());
}

void Window::help() {
    QMessageBox::information(
        this, "Keyboard shortcuts",
        "Ctrl+P     Find any command or shortcut\n"
        "Ctrl+O     Jump to a note\n"
        "Ctrl+N     Create a note\n"
        "Ctrl+Shift+O     Open a workspace\n\n"
        "Ctrl+E     Toggle reading view\n"
        "Ctrl+Shift+E     Toggle source mode\n"
        "Ctrl+Shift+M     Toggle Markdown only\n"
        "Ctrl+B / I / K     Bold, italic or link\n"
        "Ctrl+Enter     Toggle task\n"
        "Ctrl+click     Follow a link while editing\n\n"
        "Paste or drop an image, then select the preview to change its size or alignment.");
}
