#pragma once

#include <QPointer>
#include <QWidget>

class QScrollBar;
class QTabBar;

// Keep the native tab bar at its preferred width. This widget clips just the
// tabs, so the new-note button and the rest of the toolbar stay stationary.
class TabStrip final : public QWidget {
  public:
    TabStrip();
    QTabBar *bar() const { return tabs; }
    QSize sizeHint() const override;
    void revealCurrent();

  protected:
    bool event(QEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

  private:
    void updateRange();
    void positionTabs();
    QTabBar *tabs;
    QScrollBar *scroll;
    QPointer<QWidget> clippedClose;
    bool pressed = false;
};
