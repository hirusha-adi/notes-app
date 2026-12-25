#include "Explorer.h"
#include "SearchPanel.h"
#include "Window.h"
#include "editor/Editor.h"
#include "history/LocalHistory.h"
#include "workspace/Vault.h"
#include <QDate>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QInputDialog>
#include <QMessageBox>
#include <QTabBar>
#include <QTextBlock>

namespace {
bool belongsTo(const QString &path, const QString &parent) {
    return path == parent || path.startsWith(parent.endsWith('/') ? parent : parent + '/');
}

bool newFile(const QString &target, const QByteArray &initial = {}) {
    QFile f(target);
    if (!f.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return false;
    if (f.write(initial) != initial.size() || !f.flush()) {
        f.remove();
        return false;
    }
    return true;
}
} // namespace

void Window::notify(const QString &message) { QMessageBox::warning(this, "Vesper", message); }

void Window::switchWorkspace() {
    if (!readyToSwitch())
        return;
    const auto folder = QFileDialog::getExistingDirectory(this, "Open workspace", root);
    if (!folder.isEmpty())
        enterWorkspace(QFileInfo(folder).canonicalFilePath());
}

void Window::newNote() { create(files->selection(), false); }

void Window::create(const QString &selection, bool folder) {
    const auto noteFolder = active() ? QFileInfo(active()->path()).absolutePath() : QString();
    bool accepted = false;
    auto name = QInputDialog::getText(this, folder ? "New folder" : "New note",
                                      folder ? "Folder name" : "Note title", QLineEdit::Normal,
                                      folder ? "Untitled folder" : "Untitled", &accepted)
                    .trimmed();
    if (!accepted)
        return;
    if (!Vault::validName(name)) {
        notify("Choose a valid name without path separators or reserved characters.");
        return;
    }
    if (!folder && !Vault::isMarkdown(name))
        name += ".md";
    QString parent;
    for (const auto &candidate : {selection, noteFolder, root}) {
        const QFileInfo info(candidate);
        if (candidate.isEmpty() || !info.isDir())
            continue;
        const auto directory = info.canonicalFilePath();
        if (!root.isEmpty() && belongsTo(directory, root) && !Vault::isBackupPath(root, directory)) {
            parent = directory;
            break;
        }
    }
    const auto path = QDir(parent).filePath(name);
    if (parent.isEmpty() || (folder ? !QDir(parent).mkdir(name) : !newFile(path))) {
        notify("Could not create " + name + ". Check for an existing entry and write permission.");
        return;
    }
    files->showFiles();
    files->refresh();
    if (folder)
        files->reveal(path);
    else
        openNote(path);
}

void Window::renameEntry(const QString &path) {
    if (Vault::isBackupPath(root, path))
        return;
    const QFileInfo info(path);
    const auto dir = info.isDir();
    bool accepted = false;
    auto name =
        QInputDialog::getText(this, "Rename", dir ? "Folder name" : "Note title", QLineEdit::Normal,
                              dir ? info.fileName() : info.completeBaseName(), &accepted)
            .trimmed();
    if (!accepted)
        return;
    if (!Vault::validName(name)) {
        notify("Choose a valid name without path separators or reserved characters.");
        return;
    }
    if (!dir && !Vault::isMarkdown(name))
        name += '.' + info.suffix();
    moveEntry(path, info.absoluteDir().filePath(name));
}

void Window::moveEntry(const QString &path, const QString &target) {
    if (path == target || timeline.recovering() || search->changingFiles())
        return;
    const QFileInfo source(path), destination(target);
    const auto parent = destination.absolutePath();
    // A directory in the last scan may have since been replaced by a link.
    if (root.isEmpty() || path == root || !belongsTo(path, root) || !belongsTo(parent, root) ||
        belongsTo(target, path) || source.canonicalFilePath() != path ||
        QFileInfo(parent).canonicalFilePath() != parent || Vault::isBackupPath(root, path) ||
        Vault::isBackupPath(root, target)) {
        notify("Choose a valid destination in this workspace.");
        return;
    }
    if (destination.exists() || destination.isSymLink()) {
        notify("An item named “" + destination.fileName() + "” already exists in this folder.");
        return;
    }
    if (!flushAll())
        return;
    if (!QDir().rename(path, target)) {
        notify("Could not move or rename this item. Check the name and write permission.");
        return;
    }
    if (const auto error = LocalHistory::move(root, path, target); !error.isEmpty())
        notify("The item moved, but its local history could not move. " + error);
    for (int i = 0; i < tabs->count(); ++i) {
        auto prior = tabs->tabData(i).toString();
        if (!belongsTo(prior, path))
            continue;
        const auto updated = target + prior.mid(path.size());
        if (auto *pane = opened.value(prior)) {
            parked[updated] = Position::capture(pane);
            dropPane(prior);
        } else
            parked[updated] = parked.take(prior);
        tabs->setTabData(i, updated);
        tabs->setTabText(i, Vault::title(updated));
        tabs->setTabToolTip(i, Vault::relative(root, updated));
    }
    for (auto &entry : history)
        if (belongsTo(entry, path))
            entry = target + entry.mid(path.size());
    files->relocate(path, target);
    activate(tabs->currentIndex());
    if (source.absolutePath() != parent)
        files->reveal(target);
}

void Window::trash(const QString &path) {
    if (Vault::isBackupPath(root, path))
        return;
    if (QMessageBox::question(
            this, "Move to trash",
            "Move “" + QFileInfo(path).fileName() + "”" +
                (QFileInfo(path).isDir() ? " and everything inside it" : "") + " to the system trash?",
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes ||
        !flushAll())
        return;
    if (!QFile::moveToTrash(path)) {
        notify("Could not move this item to the system trash.");
        return;
    }
    restoring = true;
    for (int i = tabs->count() - 1; i >= 0; --i)
        if (belongsTo(tabs->tabData(i).toString(), path))
            closeTab(i);
    restoring = false;
    files->relocate(path, {});
    activate(tabs->currentIndex());
}

void Window::daily() {
    const auto date = QDate::currentDate().toString(Qt::ISODate);
    const auto dir = QDir(root).filePath("Daily notes");
    const auto note = QDir(dir).filePath(date + ".md");
    if (Vault::isBackupPath(root, dir) || !QDir().mkpath(dir) ||
        !belongsTo(QFileInfo(dir).canonicalFilePath(), root) ||
        (!QFileInfo::exists(note) && !newFile(note, ("# " + date + "\n\n").toUtf8()))) {
        notify("Could not create the daily note.");
        return;
    }
    files->refresh();
    openNote(note);
}

void Window::insertImage() {
    if (!active())
        return;
    auto paths = QFileDialog::getOpenFileNames(
        this, "Insert images", root,
        "Images (*.png *.jpg *.jpeg *.webp *.bmp *.gif *.tif *.tiff *.avif);;All files (*)");
    if (!paths.isEmpty() && active()->mode() == NotePane::Read)
        cycleMode(active()->editingMode());
    for (const auto &path : paths)
        active()->editor()->insertImageFile(path);
}

void Window::followLink(QString target) {
    if (!active())
        return;
    const QUrl url(target);
    if (url.scheme() == "https" || url.scheme() == "http" || url.scheme() == "mailto") {
        QDesktopServices::openUrl(url);
        return;
    }
    if (!url.scheme().isEmpty() || !url.host().isEmpty()) {
        notify("Only web, email and workspace note links are supported.");
        return;
    }
    const auto fragment = url.fragment(QUrl::FullyDecoded);
    auto name = QUrl::fromPercentEncoding(target.section('#', 0, 0).toUtf8());
    if (!name.isEmpty()) {
        if (QDir::isAbsolutePath(name) || name.contains('\\') || name.contains(QChar::Null)) {
            notify("Use a relative note link.");
            return;
        }
        if (!Vault::isMarkdown(name))
            name += ".md";
        auto path = QDir::cleanPath(QFileInfo(active()->path()).absoluteDir().filePath(name));
        if (Vault::isBackupPath(root, path)) {
            notify("Open Backups in Settings to recover a saved note.");
            return;
        }
        if (!QFileInfo::exists(path)) {
            for (const auto &candidate : files->notes()) {
                if (candidate.compare(name, Qt::CaseInsensitive) == 0 ||
                    QFileInfo(candidate).fileName().compare(name, Qt::CaseInsensitive) == 0) {
                    path = QDir(root).filePath(candidate);
                    break;
                }
            }
        }
        if (!QFileInfo::exists(path) && Vault::validName(name) &&
            QMessageBox::question(this, "New linked note", "Create “" + name + "”?") ==
                QMessageBox::Yes) {
            if (!newFile(path)) {
                notify("Could not create the linked note.");
                return;
            }
            files->refresh();
        }
        if (!QFileInfo::exists(path))
            return;
        openNote(path);
    }
    if (active() && !fragment.isEmpty()) {
        for (auto block = active()->editor()->document()->begin(); block.isValid();
             block = block.next()) {
            auto text = block.text();
            if (!text.startsWith('#'))
                continue;
            while (text.startsWith('#'))
                text.remove(0, 1);
            if (text.trimmed().compare(fragment, Qt::CaseInsensitive) == 0) {
                active()->goToLine(block.blockNumber(), text.trimmed());
                break;
            }
        }
    }
}
