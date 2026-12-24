#include "TagsDialog.h"
#include "Colors.h"
#include "NotePane.h"
#include "Theme.h"
#include "editor/Editor.h"
#include "search/Tags.h"

#include <QBoxLayout>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScreen>
#include <QSet>
#include <QStackedWidget>
#include <QTreeWidget>

namespace {
QLabel *label(const QString &text, const QString &role) {
    auto *result = new QLabel(text);
    result->setObjectName(role);
    result->setTextFormat(Qt::PlainText);
    result->setWordWrap(true);
    return result;
}
} // namespace

TagsDialog::TagsDialog(NotePane *note, QWidget *parent) : QDialog(parent), pane(note) {
    setObjectName("tagsDialog");
    setWindowTitle(tr("Edit tags"));
    Ui::darkTitleBar(this);
    resize(QSize(470, 400).boundedTo(screen()->availableGeometry().size() - QSize(36, 48)));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(22, 20, 22, 18);
    layout->setSpacing(12);
    auto *head = new QHBoxLayout;
    auto *icon = new QLabel;
    icon->setPixmap(Ui::icon("tag", "@accent", 20).pixmap(20, 20));
    head->addWidget(icon);
    auto *heading = label(tr("Note tags"), "tagTitle");
    heading->setStyleSheet(QString("font-size: 18px; font-weight: 600; color: %1; padding: 3px 0;")
                               .arg(Ui::colors().heading.name()));
    head->addWidget(heading);
    const auto title = pane ? QFileInfo(pane->path()).fileName() : QString();
    auto *filename = label(fontMetrics().elidedText(title, Qt::ElideMiddle, 235), "muted");
    filename->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    filename->setToolTip(title);
    head->addWidget(filename, 1);
    layout->addLayout(head);

    auto *row = new QHBoxLayout;
    entry = new QLineEdit;
    entry->setObjectName("tagEntry");
    entry->setAccessibleName(tr("New tags"));
    entry->setPlaceholderText(tr("Add a tag or separate tags with commas"));
    entry->setClearButtonEnabled(true);
    auto *add = new QPushButton(Ui::icon("plus"), tr("Add"));
    add->setObjectName("addTag");
    add->setAutoDefault(false);
    add->setEnabled(false);
    row->addWidget(entry, 1);
    row->addWidget(add);
    layout->addLayout(row);

    list = new QTreeWidget;
    list->setObjectName("noteTags");
    list->setAccessibleName(tr("Note tags"));
    list->setRootIsDecorated(false);
    list->setUniformRowHeights(true);
    list->setColumnCount(2);
    list->setHeaderHidden(true);
    list->header()->setStretchLastSection(false);
    list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    list->header()->setSectionResizeMode(1, QHeaderView::Fixed);
    list->setColumnWidth(1, 104);
    list->setTextElideMode(Qt::ElideMiddle);
    list->setCursor(Qt::PointingHandCursor);
    stack = new QStackedWidget;
    stack->setObjectName("tagBox");
    const auto &colors = Ui::colors();
    stack->setStyleSheet(QString("QStackedWidget#tagBox {background:%1; border:1px solid %2;"
                                 "border-radius:8px; padding:5px;}")
                             .arg(colors.paper.name(), colors.border.name()));
    stack->addWidget(list);
    auto *empty = label(tr("No tags yet"), "muted");
    empty->setAlignment(Qt::AlignCenter);
    stack->addWidget(empty);
    layout->addWidget(stack, 1);
    message = label({}, "muted");
    message->setAccessibleName(tr("Tag status"));
    layout->addWidget(message);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel | QDialogButtonBox::Ok);
    auto *done = buttons->button(QDialogButtonBox::Ok);
    done->setObjectName("primary");
    done->setText(tr("Done"));
    for (auto *button : buttons->buttons())
        static_cast<QPushButton *>(button)->setAutoDefault(false);
    layout->addWidget(buttons);

    QString error;
    if (!pane || pane->editor()->isReadOnly() || pane->mode() == NotePane::Read || pane->start()) {
        error = tr("Open the first section of this note in an editing view to change its tags.");
    } else {
        source = pane->markdown();
        tags = Tags::read(source, &error);
    }
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    if (!error.isEmpty()) {
        entry->setDisabled(true);
        done->setDisabled(true);
        stack->setCurrentWidget(empty);
        empty->setText(tr("Tags unavailable"));
        message->setText(error);
        return;
    }
    connect(buttons, &QDialogButtonBox::accepted, this, &TagsDialog::accept);
    connect(entry, &QLineEdit::textChanged, this,
            [add](const QString &value) { add->setEnabled(!value.trimmed().isEmpty()); });
    entry->installEventFilter(this);
    list->installEventFilter(this);
    connect(add, &QPushButton::clicked, this, &TagsDialog::addTags);
    connect(list, &QTreeWidget::itemClicked, this, &TagsDialog::activate);
    refresh();
    entry->setFocus();
}

bool TagsDialog::eventFilter(QObject *target, QEvent *event) {
    if (event->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent *>(event)->key();
        const bool enter = key == Qt::Key_Return || key == Qt::Key_Enter;
        // Keep Return from also activating the dialog's default Done button.
        if (target == entry && enter) {
            addTags();
            return true;
        }
        if (target == list && (enter || key == Qt::Key_Delete)) {
            activate(list->currentItem(), enter ? 0 : 1);
            return true;
        }
    }
    return QDialog::eventFilter(target, event);
}

void TagsDialog::refresh() {
    list->clear();
    for (const auto &name : std::as_const(tags)) {
        auto *item = new QTreeWidgetItem(list, {"#" + name, tr("Remove")});
        item->setForeground(0, Ui::colors().link);
        item->setToolTip(0, tr("Find notes tagged #%1").arg(name));
        item->setIcon(1, Ui::icon("x", "@faint", 15));
        item->setForeground(1, Ui::colors().muted);
        item->setToolTip(1, tr("Remove #%1 from this note").arg(name));
    }
    stack->setCurrentIndex(tags.isEmpty() ? 1 : 0);
    message->setText(tags.isEmpty() ? tr("Tags are stored in the note’s Markdown frontmatter.")
                                    : tr("Click a tag to save and find notes with that tag."));
}

bool TagsDialog::addTags() {
    const auto raw = entry->text().trimmed();
    if (raw.isEmpty())
        return true;
    QStringList added;
    QSet<QString> seen;
    for (const auto &name : std::as_const(tags))
        seen.insert(name.toCaseFolded());
    for (const auto token : QStringView(raw).tokenize(u',')) {
        const auto name = Tags::normalize(token);
        if (name.isEmpty()) {
            message->setText(tr("Use letters or numbers with . + - _ or / and no spaces."));
            entry->setFocus();
            return false;
        }
        const auto key = name.toCaseFolded();
        if (!seen.contains(key)) {
            seen.insert(key);
            added.append(name);
        }
    }
    entry->clear();
    entry->setFocus();
    if (added.isEmpty()) {
        message->setText(tr("These tags are already on this note."));
        return true;
    }
    tags.append(added);
    refresh();
    list->scrollToBottom();
    return true;
}

void TagsDialog::activate(QTreeWidgetItem *item, int column) {
    const int row = list->indexOfTopLevelItem(item);
    if (row < 0)
        return;
    if (column == 0) {
        finish(tags.at(row));
        return;
    }
    tags.removeAt(row);
    refresh();
    if (tags.isEmpty())
        entry->setFocus();
    else
        list->setCurrentItem(list->topLevelItem(qMin(row, int(tags.size()) - 1)));
}

void TagsDialog::accept() { finish({}); }

void TagsDialog::finish(QString search) {
    if (!entry->isEnabled() || !addTags())
        return;
    if (!pane || pane->start() || pane->editor()->isReadOnly() || pane->markdown() != source ||
        (!pane->dirty() && pane->stale())) {
        message->setText(tr("The note changed. Close this dialog and reopen its tags."));
        return;
    }
    const auto change = Tags::edit(source, tags);
    if (!change.error.isEmpty()) {
        message->setText(change.error);
        return;
    }
    if (change.length || !change.replacement.isEmpty()) {
        QTextCursor cursor(pane->editor()->document());
        cursor.beginEditBlock();
        cursor.setPosition(change.offset);
        cursor.setPosition(change.offset + change.length, QTextCursor::KeepAnchor);
        cursor.insertText(change.replacement);
        cursor.endEditBlock();
        // Keep the whole change in the editor undo stack and let the normal
        // background writer capture a separate checkpoint on its next save.
        pane->requestCheckpoint();
    }
    requested = std::move(search);
    QDialog::accept();
}
