#include "SettingsDialog.h"
#include "Colors.h"
#include "Theme.h"
#include "Window.h"
#include "editor/EditorPreferences.h"
#include <QBoxLayout>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRadioButton>
#include <QResizeEvent>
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
        setFixedSize(42, 28);
        setCursor(Qt::PointingHandCursor);
    }

  protected:
    bool hitButton(const QPoint &point) const override { return rect().contains(point); }
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        if (!isEnabled())
            painter.setOpacity(.45);
        const auto &c = Ui::colors();
        if (hasFocus()) {
            painter.setPen(QPen(c.accent, 1.5));
            painter.drawRoundedRect(QRectF(1, 1, 40, 26), 13, 13);
        }
        painter.setPen(isChecked() ? QPen(Qt::NoPen) : QPen(underMouse() ? c.muted : c.faint));
        painter.setBrush(isChecked() ? c.accent : c.hover);
        painter.drawRoundedRect(QRectF(4, 4, 34, 20), 10, 10);
        painter.setPen(Qt::NoPen);
        painter.setBrush(isChecked() ? c.onAccent : c.muted);
        painter.drawEllipse(QPointF(isChecked() ? 28 : 14, 14), 7, 7);
    }
};

// Small vector previews use the same color roles as the editor and sidebar.
// The drawing scales with the card, including on fractional-DPI displays.
void drawPreview(QPainter &p, const QRectF &area, const Ui::Colors &c) {
    p.save();
    p.translate(area.topLeft());
    p.scale(area.width() / 260, area.height() / 94);
    const auto bar = [&](qreal x, qreal y, qreal w, qreal h, const QColor &color) {
        p.setBrush(color);
        p.drawRoundedRect(QRectF(x, y, w, h), h / 2, h / 2);
    };
    p.setPen(Qt::NoPen);
    p.fillRect(QRectF(0, 0, 260, 94), c.paper);
    p.fillRect(QRectF(0, 0, 260, 16), c.chrome);
    p.fillRect(QRectF(0, 0, 72, 94), c.sidebar);
    p.fillRect(QRectF(71, 0, 1, 94), c.border);
    for (int x : {9, 19, 29})
        bar(x, 6, 5, 5, x == 9 ? c.accent : c.faint);
    p.setBrush(c.paper);
    p.drawRoundedRect(QRectF(78, 4, 68, 18), 4, 4);
    bar(87, 9, 37, 3, c.muted);
    bar(154, 9, 34, 3, c.faint);
    p.setBrush(c.selection);
    p.drawRoundedRect(QRectF(5, 33, 61, 13), 3, 3);
    for (int i = 0; i < 5; ++i) {
        const int x = (i == 0 || i == 3) ? 10 : 16;
        const int y = 25 + i * 13;
        bar(x, y, 4, 4, i == 1 ? c.accent : c.faint);
        bar(x + 8, y, i % 2 ? 34 : 26, 3, i == 1 ? c.link : c.muted);
    }
    // Heading, linked text, a completed task and an inline code span.
    bar(91, 28, 79, 6, c.heading);
    bar(91, 43, 43, 3, c.muted);
    bar(138, 43, 30, 3, c.link);
    bar(172, 43, 61, 3, c.muted);
    bar(91, 51, 105, 3, c.muted);
    p.setBrush(c.accent);
    p.drawRoundedRect(QRectF(91, 64, 9, 9), 2, 2);
    p.setPen(QPen(c.onAccent, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPolyline(QPolygonF{{93, 68}, {95, 70}, {98, 66.5}});
    p.setPen(Qt::NoPen);
    bar(106, 67, 42, 3, c.text);
    p.setBrush(c.codeBg);
    p.drawRoundedRect(QRectF(154, 63, 38, 11), 3, 3);
    bar(158, 67, 29, 3, c.code);
    bar(197, 67, 17, 3, c.text);
    p.restore();
}

class SchemeCard final : public QRadioButton {
  public:
    explicit SchemeCard(const QString &id) : QRadioButton(Ui::schemeName(id)), scheme(id) {
        setObjectName("appearance/" + id);
        setAccessibleName(text());
        setAccessibleDescription("Preview this color scheme for the current workspace.");
        setCursor(Qt::PointingHandCursor);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

    QSize sizeHint() const override { return {260, 116 + fontMetrics().height()}; }
    QSize minimumSizeHint() const override { return {138, sizeHint().height()}; }

  protected:
    bool hitButton(const QPoint &point) const override { return rect().contains(point); }
    void paintEvent(QPaintEvent *) override {
        const auto &c = Ui::colors();
        const auto &sample = Ui::colors(scheme);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const auto bounds = QRectF(rect()).adjusted(1, 1, -1, -1);
        QPainterPath clip;
        clip.addRoundedRect(bounds, 9, 9);
        p.setClipPath(clip);
        const auto footer = fontMetrics().height() + 19;
        const auto preview = bounds.adjusted(0, 0, 0, -footer);
        drawPreview(p, preview, sample);
        const QRectF caption(bounds.left(), preview.bottom(), bounds.width(), footer);
        p.fillRect(caption, isChecked() ? c.selection : underMouse() ? c.hover : c.sidebar);
        p.fillRect(QRectF(caption.left(), caption.top(), caption.width(), 1), c.border);
        p.setPen(c.heading);
        auto name = font();
        name.setWeight(QFont::DemiBold);
        p.setFont(name);
        p.drawText(caption.adjusted(12, 0, -34, 0), Qt::AlignVCenter | Qt::AlignLeft, text());
        const QPointF center(caption.right() - 19, caption.center().y());
        if (isChecked()) {
            p.setPen(Qt::NoPen);
            p.setBrush(c.accent);
            p.drawEllipse(center, 8, 8);
            p.setPen(QPen(c.onAccent, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPolyline(QPolygonF{center + QPointF(-3.5, 0), center + QPointF(-1, 2.5),
                                     center + QPointF(4, -2.5)});
        } else {
            p.setPen(QPen(c.faint, 1.4));
            p.drawEllipse(center, 7, 7);
        }
        p.setClipping(false);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(isChecked() || hasFocus() ? c.accent
                      : underMouse()            ? c.muted
                                                : c.border,
                      isChecked() || hasFocus() ? 2 : 1));
        p.drawPath(clip);
        if (hasFocus()) {
            p.setPen(QPen(c.link, 1, Qt::DotLine));
            p.drawRoundedRect(bounds.adjusted(4, 4, -4, -4), 6, 6);
        }
    }

  private:
    QString scheme;
};

class SchemeGrid final : public QWidget {
  public:
    explicit SchemeGrid(QButtonGroup *group) {
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(12);
        for (const auto &id : Ui::schemes()) {
            if (rows.isEmpty() || rows.last()->count() == 2) {
                auto *row = new QHBoxLayout;
                row->setSpacing(12);
                layout->addLayout(row);
                rows.append(row);
            }
            auto *card = new SchemeCard(id);
            group->addButton(card, group->buttons().size());
            rows.last()->addWidget(card, 1);
            card->setChecked(id == Ui::scheme());
        }
    }

  protected:
    void resizeEvent(QResizeEvent *event) override {
        const auto direction =
            event->size().width() < 420 ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight;
        for (auto *row : rows)
            if (row->direction() != direction)
                row->setDirection(direction);
    }

  private:
    QList<QBoxLayout *> rows;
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

void SettingsDialog::refreshTheme() {
    const auto &c = Ui::colors();
    auto style = QStringLiteral(R"(
        QDialog#workspaceSettings, QFrame#preferences, QStackedWidget, QWidget#page, QScrollArea {
            background: @paper;
        }
        QFrame#navigation {background: @sidebar; border-right: 1px solid @border;}
        QListWidget#sections {background: transparent; border: none; padding: 0;}
        QListWidget#sections::item {
            height: 36px; margin: 2px 0; padding: 0 8px;
            border: 1px solid transparent; border-radius: 7px; color: @muted;
        }
        QListWidget#sections::item:hover:!selected {background: @hover; color: @text;}
        QListWidget#sections::item:selected {background: @selection; color: @heading;}
        QListWidget#sections::item:selected:focus {border-color: @accent;}
        QLabel#pageTitle {font-size: 22px; font-weight: 650; color: @heading;}
        QLabel#sectionTitle {font-size: 18px; font-weight: 600; color: @heading; padding-left: 8px;}
        QLabel#settingName {font-size: 14px; font-weight: 500; color: @heading;}
        QLabel#secondary, QLabel#gitSummary {font-size: 13px; color: @muted;}
        QLabel#feedback {font-size: 13px; color: @accent;}
        QLabel#problem {font-size: 13px; color: @danger;}
        QTreeWidget#snapshots, QTreeWidget#commits {
            background: @paper; border: 1px solid @border; border-radius: 7px;
        }
        QTreeWidget::item {height: 31px; padding: 0 5px; border-radius: 0; color: @text;}
        QTreeWidget::item:selected {background: @selection; color: @heading;}
        QHeaderView::section {
            background: @sidebar; color: @muted; padding: 7px; border: none;
            border-bottom: 1px solid @border; font-size: 12px; font-weight: 500;
        }
        QPushButton#deleteCopy:enabled {color: @danger;}
        QFrame#divider {background: @border;}
    )");
    style.replace("@paper", c.paper.name())
        .replace("@sidebar", c.sidebar.name())
        .replace("@border", c.border.name())
        .replace("@muted", c.muted.name())
        .replace("@hover", c.hover.name())
        .replace("@text", c.text.name())
        .replace("@selection", c.selection.name())
        .replace("@heading", c.heading.name())
        .replace("@accent", c.accent.name())
        .replace("@danger", c.danger.name());
    setStyleSheet(style);
}

SettingsDialog::SettingsDialog(Window *owner, int page)
    : QDialog(owner), window(owner), timeline(owner->timeline) {
    setWindowTitle("Settings");
    setObjectName("workspaceSettings");
    Ui::darkTitleBar(this);
    resize(QSize(824, 606).boundedTo(screen()->availableGeometry().size() - QSize(36, 48)));
    setMinimumSize(570, 390);
    refreshTheme();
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
    add("palette", "Appearance", &SettingsDialog::appearancePage);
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

void SettingsDialog::appearancePage(QVBoxLayout *layout) {
    savedScheme = Ui::scheme();
    layout->addWidget(
        label("Choose a color scheme for this workspace. Changes preview immediately.", "secondary"));
    schemes = new QButtonGroup(this);
    schemes->setObjectName("appearance/scheme");
    layout->addWidget(new SchemeGrid(schemes));
    layout->addStretch();
    connect(schemes, &QButtonGroup::idClicked, this, [this](int index) {
        const auto id = Ui::schemes().at(index);
        if (Ui::scheme() == id)
            return;
        window->previewScheme(id);
        refreshTheme();
    });
}

void SettingsDialog::showMessage(const QString &text, bool error) {
    message->setObjectName(error ? "problem" : "feedback");
    message->style()->unpolish(message);
    message->style()->polish(message);
    message->setToolTip(text);
    message->setText(text.size() <= 128 ? text : text.left(125) + "…");
}

bool SettingsDialog::apply() {
    QVariantMap patch{{"mode", mode->currentData()},
                      {"editor/textWidth", textWidth->currentData()},
                      {"appearance/scheme", Ui::schemes().at(schemes->checkedId())}};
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
    savedScheme = Ui::scheme();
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
    if (timeline.recovering())
        return;
    if (Ui::scheme() != savedScheme)
        window->previewScheme(savedScheme);
    QDialog::reject();
}
