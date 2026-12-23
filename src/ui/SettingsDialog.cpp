#include "SettingsDialog.h"
#include "Theme.h"
#include "Window.h"
#include "editor/EditorPreferences.h"
#include <QBoxLayout>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStyle>
#include <QUrl>

namespace {
class Switch final : public QCheckBox {
  public:
    Switch() {
        setFixedSize(38, 24);
        setCursor(Qt::PointingHandCursor);
    }

  protected:
    bool hitButton(const QPoint &point) const override { return rect().contains(point); }
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        if (!isEnabled())
            painter.setOpacity(.45);
        painter.setPen(hasFocus() ? QPen(QColor("#b49df7"), 1.5) : QPen(Qt::NoPen));
        painter.setBrush(isChecked() ? QColor("#8061cd") : QColor("#505052"));
        painter.drawRoundedRect(QRectF(1, 2, 36, 20), 10, 10);
        painter.setBrush(QColor("#fafafa"));
        painter.setPen(Qt::NoPen);
        painter.drawEllipse(QPointF(isChecked() ? 27 : 11, 12), 7, 7);
    }
};

QLabel *label(const QString &text, const QString &name = {}) {
    auto *item = new QLabel(text);
    item->setTextFormat(Qt::PlainText);
    item->setObjectName(name);
    item->setWordWrap(true);
    return item;
}
} // namespace

void Window::settings() { showSettings(0); }
void Window::showSettings(int page) {
    if (root.isEmpty() || timeline.recovering())
        return;
    // Read external edits on every visit. A malformed or unrelated JSON file
    // is never replaced just because the dialog opened.
    if (config.load(root)) {
        // Viewing a clone's history must not introduce an untracked file.
        // Apply and Done still save preferences to its config.json.
        if (!QFileInfo::exists(QDir(root).filePath("config.json")) &&
            !QFileInfo::exists(QDir(root).filePath(".git")) && !timeline.busy())
            config.save({{"mode", defaultMode()},
                         {"showExtensions", true},
                         {"backup/enabled", true},
                         {"backup/hours", 1},
                         {"backup/keep", 24}});
        applyPreferences();
    }
    SettingsDialog dialog(this, page);
    dialog.exec();
    QTimer::singleShot(0, this, &Window::runScheduled);
}

SettingsDialog::SettingsDialog(Window *owner, int page)
    : QDialog(owner), window(owner), timeline(owner->timeline) {
    setWindowTitle("Settings");
    setObjectName("workspaceSettings");
    Ui::darkTitleBar(this);
    resize(QSize(824, 606).boundedTo(screen()->availableGeometry().size() - QSize(36, 48)));
    setMinimumSize(570, 390);
    setStyleSheet(R"(
        QDialog#workspaceSettings, QFrame#preferences, QStackedWidget, QWidget#page, QScrollArea {background:#1e1e1e;}
        QFrame#navigation, QListWidget#sections {background:#262626;}
        QListWidget#sections {border:none; padding:0;}
        QListWidget#sections::item {height:36px; padding:0 6px;border-radius:5px;}
        QListWidget#sections::item:selected {background:#44385e;color:#e5dcff;}
        QListWidget#sections::item:hover:!selected {background:#353535;}
        QLabel#pageTitle {font-size:22px; font-weight:650; color:#ededed;}
        QLabel#sectionTitle {font-size:16px;font-weight:600;color:#ededed;}
        QLabel#secondary {font-size:12px; color:#aaaab0;}
        QLabel#feedback {font-size:12px; color:#bca5ff;}
        QLabel#problem {font-size:12px; color:#ffb59e;}
        QComboBox,QSpinBox {background:#303032;color:#ddd;border:1px solid #464648;border-radius:5px;padding:5px 8px;}
        QSpinBox::up-button,QSpinBox::down-button,QComboBox::drop-down {
            subcontrol-origin:border; width:23px; border:none; background:transparent;}
        QSpinBox::up-button {subcontrol-position:top right; border-top-right-radius:5px;}
        QSpinBox::down-button {subcontrol-position:bottom right; border-bottom-right-radius:5px;}
        QSpinBox::up-button:hover,QSpinBox::down-button:hover {background:#51416e;}
        QSpinBox::up-arrow {image:url(:/step-up.svg); width:10px; height:7px;}
        QSpinBox::down-arrow,QComboBox::down-arrow {image:url(:/step-down.svg); width:10px; height:7px;}
        QComboBox QAbstractItemView {background:#292929;color:#ddd;selection-background-color:#51416e;}
        QSpinBox:disabled,QPushButton:disabled,QLineEdit:disabled {color:#78787c;background:#28282a;}
        QTreeWidget#snapshots,QTreeWidget#commits {background:#232324;border:1px solid #373738;border-radius:5px;}
        QTreeWidget::item {height:29px; padding:0 5px; border-radius:0;}
        QTreeWidget::item:selected {background:#44385e;color:#eee9ff;}
        QHeaderView::section {background:#2c2c2e;color:#bfbfc4;padding:6px;border:none;font-size:12px;}
        QPushButton#deleteCopy {color:#efaca4;}
        QPushButton#deleteCopy:disabled {color:#866d6b;}
        QFrame#divider {background:#343436;}
    )");
    auto *outer = new QHBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    auto *rail = new QFrame;
    rail->setObjectName("navigation");
    rail->setFixedWidth(164);
    auto *nav = new QVBoxLayout(rail);
    nav->setContentsMargins(12, 24, 12, 18);
    nav->setSpacing(14);
    nav->addWidget(label("Settings", "sectionTitle"));
    auto *sections = new QListWidget;
    sections->setObjectName("sections");
    sections->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    sections->setIconSize(QSize(16, 16));
    nav->addWidget(sections, 1);
    auto *name = label(QDir(owner->root).dirName(), "secondary");
    name->setToolTip(owner->root);
    nav->addWidget(name);
    outer->addWidget(rail);
    auto *content = new QFrame;
    content->setObjectName("preferences");
    outer->addWidget(content, 1);
    auto *right = new QVBoxLayout(content);
    right->setContentsMargins(0, 0, 0, 0);
    right->setSpacing(0);
    pages = new QStackedWidget;
    right->addWidget(pages, 1);
    auto add = [&](QString icon, QString title, auto populate) {
        new QListWidgetItem(Ui::icon(icon), title, sections);
        auto *scroll = new QScrollArea;
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        auto *body = new QWidget;
        body->setObjectName("page");
        auto *layout = new QVBoxLayout(body);
        layout->setContentsMargins(24, 20, 24, 14);
        layout->setSpacing(12);
        layout->addWidget(label(title, "pageTitle"));
        (this->*populate)(layout);
        scroll->setWidget(body);
        pages->addWidget(scroll);
    };
    add("settings", "General", &SettingsDialog::generalPage);
    add("pencil-line", "Editor", &SettingsDialog::editorPage);
    add("history", "Backups", &SettingsDialog::backupPage);
    add("git", "Git history", &SettingsDialog::gitPage);
    auto *divider = new QFrame;
    divider->setObjectName("divider");
    divider->setFixedHeight(1);
    right->addWidget(divider);
    auto *bottom = new QHBoxLayout;
    bottom->setContentsMargins(24, 12, 24, 12);
    message = label({}, "feedback");
    message->setTextInteractionFlags(Qt::TextSelectableByMouse);
    bottom->addWidget(message, 1);
    buttons =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::Apply);
    buttons->button(QDialogButtonBox::Ok)->setText("Done");
    bottom->addWidget(buttons);
    right->addLayout(bottom);
    connect(buttons, &QDialogButtonBox::accepted, this, &SettingsDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &SettingsDialog::reject);
    connect(buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked, this, [this] { apply(); });
    connect(sections, &QListWidget::currentRowChanged, this, [this](int i) {
        pages->setCurrentIndex(i);
        refresh();
    });
    connect(&timeline, &History::started, this, [this] { updateActions(); });
    connect(&timeline, &History::finished, this, &SettingsDialog::complete);
    sections->setCurrentRow(page);
    if (!owner->config.error().isEmpty())
        showMessage(owner->config.error(), true);
}

void SettingsDialog::row(QVBoxLayout *layout, const QString &name, const QString &help,
                         QWidget *control) {
    auto *line = new QHBoxLayout;
    line->setSpacing(18);
    auto *description = new QVBoxLayout;
    description->setSpacing(3);
    description->addWidget(label(name));
    if (!help.isEmpty())
        description->addWidget(label(help, "secondary"));
    line->addLayout(description, 1);
    line->addWidget(control);
    layout->addLayout(line);
    auto *rule = new QFrame;
    rule->setObjectName("divider");
    rule->setFixedHeight(1);
    layout->addWidget(rule);
}

QCheckBox *SettingsDialog::toggle(const QString &key, bool fallback, const QString &title) {
    auto *box = new Switch;
    box->setChecked(window->config.value(key, fallback).toBool());
    box->setAccessibleName(title);
    box->setObjectName(key);
    switches.insert(key, box);
    return box;
}

QSpinBox *SettingsDialog::number(const QString &key, int first, int last, int fallback,
                                 const QString &suffix) {
    auto *control = new QSpinBox;
    control->setRange(first, last);
    control->setValue(window->config.value(key, fallback).toInt());
    control->setSuffix(suffix);
    control->setObjectName(key);
    control->setAccessibleName(key.section('/', -1));
    control->setAccelerated(true);
    control->setMinimumWidth(94);
    numbers.insert(key, control);
    return control;
}

void SettingsDialog::generalPage(QVBoxLayout *layout) {
    mode = new QComboBox;
    mode->setObjectName("defaultMode");
    for (const auto &option : Window::viewOptions)
        mode->addItem(option.label, int(option.mode));
    mode->setCurrentIndex(mode->findData(int(NotePane::storedMode(window->defaultMode()))));
    auto *open = new QPushButton("Open folder");
    open->setAutoDefault(false);
    connect(open, &QPushButton::clicked, this,
            [this] { QDesktopServices::openUrl(QUrl::fromLocalFile(window->root)); });
    row(layout, "Workspace", QDir::toNativeSeparators(window->root), open);
    row(layout, "Default view for new tabs", "Existing tabs keep their current view.", mode);
    row(layout, "Show file extensions", "Include .md and .markdown in the sidebar.",
        toggle("showExtensions", true, "Show file extensions"));
    row(layout, "Reopen tabs", "Restore open notes when returning to this workspace.",
        toggle("reopenTabs", true, "Reopen tabs"));
    auto *delay = number("autosaveMs", 300, 10000, 650, " ms");
    delay->setSingleStep(100);
    row(layout, "Autosave delay", "Large notes wait at least 1.8 seconds after typing.", delay);
    layout->addWidget(label("Preferences are saved in this workspace’s config.json.", "secondary"));
    layout->addStretch();
}

void SettingsDialog::editorPage(QVBoxLayout *layout) {
    row(layout, "Text size", "Live Preview, Source and Reading view.",
        number("editor/fontSize", 12, 24, 16, " px"));
    row(layout, "Markdown only text size", "Monospace font size for plain Markdown.",
        number("editor/monoSize", 11, 24, 15, " px"));
    row(layout, "Indentation", "Spaces per tab.", number("editor/tabWidth", 2, 8, 4));
    row(layout, "Line numbers", "Show line numbers in Markdown only.",
        toggle("editor/lineNumbers", true, "Line numbers"));
    textWidth = new QComboBox;
    textWidth->setObjectName("editor/textWidth");
    textWidth->setAccessibleName("Text width");
    textWidth->addItem("Full width", 0);
    for (int width : EditorPreferences::columnWidths)
        textWidth->addItem(QString("%1 px").arg(width), width);
    const auto prefs = EditorPreferences::fromSettings(window->config.values());
    textWidth->setCurrentIndex(textWidth->findData(prefs.textWidth));
    row(layout, "Text width", "Use the entire pane or choose a centered column.", textWidth);
    row(layout, "Continue lists", "Press Enter to add an item in Live Preview or Source.",
        toggle("editor/continueLists", true, "Continue lists"));
    layout->addStretch();
}

void SettingsDialog::showMessage(const QString &text, bool error) {
    message->setObjectName(error ? "problem" : "feedback");
    message->style()->unpolish(message);
    message->style()->polish(message);
    message->setToolTip(text);
    message->setText(text.size() <= 128 ? text : text.left(125) + "…");
}

bool SettingsDialog::apply() {
    QVariantMap patch{{"mode", mode->currentData()}, {"editor/textWidth", textWidth->currentData()}};
    for (auto it = switches.cbegin(); it != switches.cend(); ++it)
        if (it.key() != "git/pushEnabled" || pushChanged)
            patch.insert(it.key(), it.value()->isChecked());
    for (auto it = numbers.cbegin(); it != numbers.cend(); ++it)
        patch.insert(it.key(), it.value()->value());
    const bool enablePush = switches["git/pushEnabled"]->isChecked();
    if (pushChanged && enablePush) {
        if (origin.isEmpty() || !timeline.managed()) {
            showMessage("Set up Git and save a remote before scheduling pushes.", true);
            return false;
        }
        if (!timeline.pushApproved(origin) &&
            !confirm("Schedule Git pushes",
                     "Commit and push this workspace to " + origin +
                         " on the selected schedule? This includes notes, images and config.json.",
                     "Enable pushes"))
            return false;
    }
    if (!window->config.save(patch)) {
        showMessage(window->config.error(), true);
        return false;
    }
    if (pushChanged)
        timeline.approvePush(enablePush ? origin : QString());
    pushChanged = false;
    window->applyPreferences();
    window->commitTimer.start();
    showMessage("Settings saved.");
    showSchedule();
    return true;
}

void SettingsDialog::accept() {
    if (!timeline.recovering() && apply())
        QDialog::accept();
}

void SettingsDialog::reject() {
    if (!timeline.recovering())
        QDialog::reject();
}
