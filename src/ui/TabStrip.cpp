#include "TabStrip.h"
#include <QMouseEvent>
#include <QScrollBar>
#include <QTabBar>
#include <QTimer>

namespace {
class NoteTabBar final : public QTabBar {
  protected:
    QSize tabSizeHint(int index) const override {
        // Leave room for the gaps around the file icon and close button.
        // Some native styles otherwise elide even short, uncompressed titles.
        return QTabBar::tabSizeHint(index) + QSize(14, 0);
    }
};
} // namespace

TabStrip::TabStrip() : tabs(new NoteTabBar), scroll(new QScrollBar(Qt::Horizontal, this)) {
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    tabs->setParent(this);
    tabs->setIconSize({15, 15});
    tabs->setMovable(true);
    tabs->setExpanding(false);
    tabs->setDrawBase(false);
    tabs->setElideMode(Qt::ElideRight);
    tabs->setSelectionBehaviorOnRemove(QTabBar::SelectPreviousTab);
    tabs->setUsesScrollButtons(false);
    tabs->installEventFilter(this);
    scroll->setObjectName("tabScroll");
    scroll->setAccessibleName(tr("Scroll open tabs"));
    scroll->setSingleStep(40);
    scroll->installEventFilter(this);
    scroll->hide();
    scroll->raise();
    connect(scroll, &QScrollBar::valueChanged, this, &TabStrip::positionTabs);
}

QSize TabStrip::sizeHint() const { return tabs->count() ? tabs->sizeHint() : QSize(0, 0); }

void TabStrip::updateRange() {
    const auto size = sizeHint();
    const int overflow = qMax(0, size.width() - width());
    const bool followEnd =
        !pressed && tabs->currentIndex() == tabs->count() - 1 && scroll->value() == scroll->maximum();
    scroll->setPageStep(width());
    scroll->setRange(0, overflow);
    if (followEnd)
        scroll->setValue(overflow);
    scroll->setVisible(overflow > 0);
    const int track = overflow ? 8 : 0;
    scroll->setGeometry(0, height() - track, width(), track);
    tabs->resize(size);
    positionTabs();
}

void TabStrip::positionTabs() {
    const int offset = scroll->value();
    tabs->move(-offset, (scroll->y() - tabs->height()) / 2);
    // Don't leave a lone close button at the left edge without a readable title.
    const int first = offset ? tabs->tabAt({offset, tabs->height() / 2}) : -1;
    auto *button = first >= 0 ? tabs->tabButton(first, QTabBar::RightSide) : nullptr;
    if (button && tabs->tabRect(first).right() - offset >= 3 * button->width())
        button = nullptr;
    if (button != clippedClose) {
        if (clippedClose)
            clippedClose->show();
        clippedClose = button;
        if (clippedClose)
            clippedClose->hide();
    }
}

void TabStrip::revealCurrent() {
    updateRange();
    if (pressed || tabs->currentIndex() < 0 || !scroll->maximum())
        return;
    const QRect tab = tabs->tabRect(tabs->currentIndex());
    const int x = scroll->value();
    if (tab.left() < x || tab.width() > width())
        scroll->setValue(tab.left());
    else if (tab.right() >= x + width())
        scroll->setValue(tab.right() + 1 - width());
}

void TabStrip::resizeEvent(QResizeEvent *) { revealCurrent(); }

bool TabStrip::event(QEvent *event) {
    if (event->type() == QEvent::LayoutRequest || event->type() == QEvent::Show) {
        // Titles, save indicators and close buttons can change the natural
        // width even when the number of tabs stays the same.
        updateGeometry();
        if (event->type() == QEvent::Show)
            revealCurrent();
        else
            updateRange();
    }
    return QWidget::event(event);
}

bool TabStrip::eventFilter(QObject *object, QEvent *event) {
    if (event->type() == QEvent::Wheel && scroll->maximum()) {
        wheelEvent(static_cast<QWheelEvent *>(event));
        return true;
    }
    if (object == tabs) {
        if (event->type() == QEvent::MouseButtonPress &&
            static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton)
            pressed = true;
        if (pressed &&
            (event->type() == QEvent::MouseButtonRelease || event->type() == QEvent::UngrabMouse)) {
            pressed = false;
            // Don't slide the tab out from under a click or reorder gesture.
            QTimer::singleShot(0, this, &TabStrip::revealCurrent);
        }
    }
    return QWidget::eventFilter(object, event);
}

void TabStrip::wheelEvent(QWheelEvent *event) {
    if (!scroll->maximum()) {
        event->ignore();
        return;
    }
    const auto pixels = event->pixelDelta();
    const auto delta = pixels.isNull() ? event->angleDelta() : pixels;
    const int amount = qAbs(delta.x()) > qAbs(delta.y()) ? delta.x() : delta.y();
    scroll->setValue(scroll->value() - amount);
    event->accept();
}
