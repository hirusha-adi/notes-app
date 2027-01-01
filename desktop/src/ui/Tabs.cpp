#include "Explorer.h"
#include "SearchPanel.h"
#include "TabStrip.h"
#include "Theme.h"
#include "Window.h"
#include "editor/Editor.h"
#include "workspace/Vault.h"
#include <QCloseEvent>
#include <QDir>
#include <QLabel>
#include <QSettings>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabBar>

namespace {
bool inWorkspace(const QString &root, const QString &path) {
    const QFileInfo info(path);
    if (Vault::isBackupPath(root, path) || !info.isFile() || info.isSymLink() ||
        !Vault::isMarkdown(path))
        return false;
    const auto relative = Vault::relative(root, info.canonicalFilePath());
    return QDir::isRelativePath(relative) && !relative.startsWith("../");
}
} // namespace

Window::Position Window::Position::capture(const NotePane *pane) {
    return {pane->start(), pane->editor()->textCursor().position(), pane->mode(), pane->editingMode()};
}

NotePane *Window::active() const { return qobject_cast<NotePane *>(documents->currentWidget()); }
int Window::indexOf(const QString &path) const {
    for (int i = 0; i < tabs->count(); ++i)
        if (tabs->tabData(i).toString() == path)
            return i;
    return -1;
}

void Window::addTab(const QString &path) {
    QSignalBlocker block(tabs);
    int index = tabs->addTab(Ui::icon("file-text", {}, 15), Vault::title(path));
    tabs->setTabData(index, path);
    tabs->setTabToolTip(index, Vault::relative(root, path));
    auto *x = Ui::button("x", "Close tab  Ctrl+W", 14);
    x->setObjectName("closeTab");
    x->setFixedSize(24, 22);
    tabs->setTabButton(index, QTabBar::RightSide, x);
    connect(x, &QToolButton::clicked, this, [this, x] {
        for (int i = 0; i < tabs->count(); ++i)
            if (tabs->tabButton(i, QTabBar::RightSide) == x) {
                closeTab(i);
                break;
            }
    });
}

void Window::openNote(const QString &path, qint64 offset, const QString &term) {
    if (timeline.recovering())
        return;
    if (!inWorkspace(root, path)) {
        notify("Could not open this Markdown note in the current workspace.");
        return;
    }
    const auto canonical = QFileInfo(path).canonicalFilePath();
    int i = indexOf(canonical);
    if (i == -1) {
        addTab(canonical);
        i = tabs->count() - 1;
    }
    if (tabs->currentIndex() == i)
        activate(i);
    else
        tabs->setCurrentIndex(i);
    if (active())
        active()->goToOffset(offset, term);
}

void Window::activate(int index) {
    if (restoring)
        return;
    tabStrip->revealCurrent();
    if (active())
        active()->cancelSearch();
    if (index < 0) {
        documents->setCurrentWidget(empty);
        files->reveal({});
        search->noteChanged();
        updateHeader();
        updateDetails();
        return;
    }
    const auto path = tabs->tabData(index).toString();
    if (path.isEmpty())
        return;
    if (!navigating && history.value(location) != path) {
        history = history.mid(0, location + 1);
        history.append(path);
        if (history.size() > 150)
            history.removeFirst();
        location = history.size() - 1;
    }
    access.removeAll(path);
    access.prepend(path);
    auto *pane = opened.value(path);
    if (!pane) {
        pane = new NotePane(root, path);
        connect(pane, &NotePane::savedToDisk, search, &SearchPanel::refresh);
        opened.insert(path, pane);
        documents->addWidget(pane);
        pane->applyPreferences(config.values(), editorZoom);
        pane->setWordWrap(wordWrapButton->isChecked());
        connect(pane, &NotePane::linkActivated, this, &Window::followLink);
        connect(pane, &NotePane::errorOccurred, this, &Window::notify);
        connect(pane, &NotePane::modeChanged, this, [this, pane] {
            if (active() == pane)
                updateHeader();
        });
        connect(pane, &NotePane::changed, this, [this, pane] {
            if (active() == pane)
                updateStatus();
            if (pane->dirty())
                search->refresh();
            int index = indexOf(pane->path());
            if (index >= 0) {
                const auto label = Vault::title(pane->path()) + (pane->dirty() ? "  •" : "");
                if (tabs->tabText(index) != label)
                    tabs->setTabText(index, label);
            }
        });
        connect(pane, &NotePane::contentSettled, this, [this, pane] {
            if (active() == pane) {
                stats->setText(pane->statistics());
                updateDetails();
            }
        });
        Position pos;
        pos.mode = NotePane::storedMode(defaultMode());
        if (parked.contains(path))
            pos = parked.take(path);
        if (pane->load(pos.offset)) {
            auto c = pane->editor()->textCursor();
            c.setPosition(qBound(0, pos.cursor, pane->editor()->document()->characterCount() - 1));
            pane->editor()->setTextCursor(c);
            if (pos.mode == NotePane::Read && pos.editor != NotePane::Read)
                pane->setMode(pos.editor);
            pane->setMode(pos.mode);
        }
    } else
        pane->checkExternal();
    documents->setCurrentWidget(pane);
    files->reveal(path);
    updateHeader();
    updateDetails();
    pane->focusText();
    search->noteChanged();
    trimCache();
}

void Window::trimCache() {
    for (int i = access.size() - 1; i > 0 && opened.size() > 6; --i) {
        const auto path = access.at(i);
        auto *pane = opened.value(path);
        if (!pane || pane == active() || !pane->safeToEvict())
            continue;
        parked[path] = Position::capture(pane);
        dropPane(path);
    }
}

void Window::dropPane(const QString &path) {
    access.removeAll(path);
    if (auto *pane = opened.take(path)) {
        documents->removeWidget(pane);
        pane->disconnect(this);
        pane->deleteLater();
    }
}

bool Window::closeTab(int i) {
    if (i < 0 || i >= tabs->count())
        return true;
    const auto path = tabs->tabData(i).toString();
    if (opened.contains(path) && !opened[path]->flush())
        return false;
    parked.remove(path);
    dropPane(path);
    tabs->removeTab(i);
    return true;
}

bool Window::flushAll() {
    for (auto *pane : std::as_const(opened)) {
        if (!pane->flush()) {
            tabs->setCurrentIndex(indexOf(pane->path()));
            return false;
        }
    }
    return true;
}

void Window::historyStep(int direction) {
    for (int i = location + direction; i >= 0 && i < history.size(); i += direction) {
        if (!inWorkspace(root, history.at(i)))
            continue;
        location = i;
        navigating = true;
        openNote(history.at(i));
        navigating = false;
        return;
    }
}

void Window::setWorkspace(const QString &directory, const QString &initial) {
    if (directory.isEmpty() || Vault::isBackupPath({}, directory)) {
        notify("Choose a workspace outside the reserved _backups folder.");
        return;
    }
    if (!flushAll())
        return;
    saveSession();
    search->reset();
    restoring = true;
    while (tabs->count())
        closeTab(0);
    history.clear();
    location = -1;
    root = directory;
    config.load(root);
    files->setRoot(root);
    applyPreferences();
    QSettings prefs;
    prefs.setValue("workspace", root);
    settingsKey =
        "session/" + QString::fromLatin1(root.toUtf8().toBase64(QByteArray::Base64UrlEncoding)) + "/";
    wordWrapButton->setChecked(prefs.value(settingsKey + "wordWrap", true).toBool());
    const auto prior = config.value("reopenTabs", true).toBool()
                           ? prefs.value(settingsKey + "tabs").toList()
                           : QVariantList{};
    for (const auto &saved : prior) {
        const auto v = saved.toMap();
        const auto path = v.value("file").toString();
        if (inWorkspace(root, path) && indexOf(path) < 0) {
            addTab(path);
            parked[path] = {v.value("offset").toLongLong(), v.value("cursor").toInt(),
                            NotePane::storedMode(v.value("mode").toInt()),
                            NotePane::storedMode(v.value("editor").toInt())};
        }
    }
    int current = indexOf(prefs.value(settingsKey + "current").toString());
    tabs->setCurrentIndex(current < 0 ? 0 : current);
    restoring = false;
    openFirst = initial.isEmpty() && !tabs->count() && !prefs.contains(settingsKey + "tabs");
    if (initial.isEmpty())
        activate(tabs->currentIndex());
    else
        openNote(initial);
}

void Window::saveSession() {
    if (root.isEmpty())
        return;
    QSettings prefs;
    QVariantList values;
    for (int i = 0; i < tabs->count(); ++i) {
        const auto path = tabs->tabData(i).toString();
        auto pos = parked.value(path);
        if (auto *pane = opened.value(path))
            pos = Position::capture(pane);
        values << QVariantMap{{"file", path},
                              {"offset", pos.offset},
                              {"cursor", pos.cursor},
                              {"mode", int(pos.mode)},
                              {"editor", int(pos.editor)}};
    }
    prefs.setValue(settingsKey + "tabs", values);
    prefs.setValue(settingsKey + "current", tabs->tabData(tabs->currentIndex()));
    prefs.setValue(settingsKey + "wordWrap", wordWrapButton->isChecked());
    prefs.setValue("geometry", saveGeometry());
    const bool searching = !search->isHidden();
    prefs.setValue("splitter", searching ? search->savedLayout() : splitter->saveState());
    prefs.setValue("left", searching ? search->hadExplorer() : !files->isHidden());
    prefs.setValue("right", searching ? search->hadDetails() : !details->isHidden());
}

void Window::closeEvent(QCloseEvent *event) {
    if (search->changingFiles() || !finishEditing([this] { close(); })) {
        event->ignore();
        return;
    }
    saveSession();
    event->accept();
}

void Window::updateStatus() {
    if (!active())
        return;
    const QString message = active()->status();
    state->setText(message.isEmpty() ? tr("Saved locally") : message);
    state->setToolTip(message.isEmpty() ? tr("Use Push to send workspace changes to your Git remote.")
                                       : message);
    saveIndicator->setIcon(message.isEmpty() ? Ui::icon("check", "@green", 14)
                                             : Ui::icon("pencil-line", "@orange", 14));
}

void Window::updateHeader() {
    auto *pane = active();
    header->setVisible(pane);
    footer->setVisible(pane);
    const auto vault = QDir(root).dirName();
    setWindowTitle((pane ? Vault::title(pane->path()) + "  —  " : "") + vault + "  —  Vesper");
    if (!pane)
        return;
    auto rel = Vault::relative(root, pane->path());
    breadcrumb->setToolTip(rel);
    breadcrumb->setText(vault + "   /   " + rel.left(rel.lastIndexOf('.')).replace("/", "   /   "));
    back->setEnabled(location > 0);
    forward->setEnabled(location + 1 < history.size());
    const bool reading = pane->mode() == NotePane::Read;
    liveButton->setChecked(pane->mode() == NotePane::Live);
    sourceButton->setChecked(pane->mode() == NotePane::Source);
    readButton->setChecked(reading);
    readButton->setToolTip(reading ? "Return to editing  Ctrl+E" : "Reading view  Ctrl+E");
    const bool markdownOnly = pane->mode() == NotePane::MarkdownOnly;
    markdownButton->setChecked(markdownOnly);
    markdownButton->setToolTip(markdownOnly ? "Return to Live Preview  Ctrl+Shift+M"
                                            : "Markdown only  Ctrl+Shift+M");
    for (const auto &option : viewOptions) {
        if (option.mode == pane->mode()) {
            modeButton->setIcon(Ui::icon(option.icon, {}, 14));
            modeButton->setText(option.label);
            modeButton->setToolTip(option.label);
            break;
        }
    }
    stats->setText(pane->statistics());
    updateStatus();
}
