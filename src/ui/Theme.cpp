#include "Theme.h"
#include <QApplication>
#include <QFile>
#include <QFontDatabase>
#include <QPainter>
#include <QSvgRenderer>
#ifdef Q_OS_WIN
#include <qt_windows.h>

#include <dwmapi.h>
#endif

void Ui::darkTitleBar(QWidget *window) {
#ifdef Q_OS_WIN
    BOOL on = TRUE;
    DwmSetWindowAttribute(reinterpret_cast<HWND>(window->winId()), 20, &on, sizeof(on));
#else
    Q_UNUSED(window)
#endif
}

QIcon Ui::icon(const QString &name, const QString &color, int size) {
    static QHash<QString, QIcon> icons;
    const auto key = name + color + QString::number(size);
    if (!icons.contains(key)) {
        QFile file(":/icons/" + name + ".svg");
        if (!file.open(QIODevice::ReadOnly)) {
            qWarning() << "Icon missing" << name;
            return {};
        }
        auto bytes = file.readAll()
                         .replace("currentColor", color.toUtf8())
                         .replace("stroke-width=\"2\"", "stroke-width=\"1.8\"");
        QSvgRenderer render(bytes);
        QIcon result;
        for (int scale : {1, 2, 3}) {
            QPixmap p(size * scale, size * scale);
            p.fill(Qt::transparent);
            QPainter paint(&p);
            render.render(&paint);
            paint.end();
            p.setDevicePixelRatio(scale);
            result.addPixmap(p);
        }
        icons.insert(key, result);
    }
    return icons[key];
}

QToolButton *Ui::button(const QString &name, const QString &tip, int size) {
    auto *b = new QToolButton;
    b->setAccessibleName(tip.section("  ", 0, 0));
    b->setToolTip(tip);
    b->setIcon(icon(name, "#bcbcbc", size));
    b->setIconSize({size, size});
    b->setFixedSize(size + 12, size + 12);
    b->setFocusPolicy(Qt::TabFocus);
    return b;
}

void Ui::applyTheme() {
    QApplication::setStyle("Fusion");
    QFontDatabase::addApplicationFont(":/fonts/Inter.ttf");
    QFont font("Inter");
    font.setPixelSize(14);
    font.setHintingPreference(QFont::PreferNoHinting);
    qApp->setFont(font);
    qApp->setWindowIcon(QIcon(":/vesper.svg"));
    QPalette p;
    for (auto role :
         {QPalette::WindowText, QPalette::ButtonText, QPalette::Text, QPalette::ToolTipText}) {
        p.setColor(role, QColor("#dadada"));
        p.setColor(QPalette::Disabled, role, QColor("#777777"));
    }
    p.setColor(QPalette::Window, QColor("#262626"));
    p.setColor(QPalette::Button, QColor("#333333"));
    p.setColor(QPalette::Base, QColor("#1e1e1e"));
    p.setColor(QPalette::AlternateBase, QColor("#262626"));
    p.setColor(QPalette::ToolTipBase, QColor("#0e0e0e"));
    p.setColor(QPalette::Highlight, QColor("#594781"));
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::Link, QColor("#b198ff"));
    p.setColor(QPalette::PlaceholderText, QColor("#858585"));
    qApp->setPalette(p);
    qApp->setStyleSheet(R"(
    QWidget { outline: 0; }
    QFrame#paper, QWidget#paper, QStackedWidget#paper { background:#1e1e1e; }
    QFrame#ribbon { background:#262626; border-right:1px solid #353535; }
    QFrame#side, QFrame#strip { background:#262626; }
    QFrame#profile, QFrame#rule { border-top:1px solid #373737; }
    QFrame#nav { border-bottom:1px solid #353535; }
    QFrame#status { border-top-left-radius:7px; background:#262626; }
    QFrame#status QLabel, QFrame#status QToolButton { font-size:12px;color:#aaa; }
    QSplitter::handle { background:#363636; }
    QSplitter::handle:hover { background:#926de1; }
    QToolButton { border:none; border-radius:5px; background:transparent; color:#bcbcbc; }
    QToolButton:checked { background:#414141; color:#fff; }
    QToolButton:hover { background:#393939; }
    QToolButton:pressed { background:#454545; }
    QToolButton:focus { border:1px solid #8062c0; }
    QToolButton::menu-indicator { image:none; }
    QLabel#muted, QLabel#path {color:#999; font-size:13px;}
    QLabel#title {font-size:26px; font-weight:650; color:#e3e3e3;}
    QLabel#section { font-size:13px; color:#bbb; font-weight:600; padding:6px 4px; }
    QLabel#warning { background:#4c3b26; color:#ffe2b8; padding:6px; }
    QTreeView, QListView { background:transparent; border:none; show-decoration-selected:1; color:#bebebe; font-size:14px; }
    QTreeView::item, QListView::item { height:27px; padding:0 4px; border-radius:5px;}
    QListView::item {height:32px;}
    QTreeView::item:hover, QListView::item:hover {background:#333;}
    QTreeView::item:selected, QListView::item:selected { background:#3b3b3b; color:#eee; }
    QTreeView::branch {background:transparent;}
    QTreeView::branch:has-children:closed { image:url(:/tree-closed.svg); }
    QTreeView::branch:has-children:open { image:url(:/tree-open.svg); }
    QTabBar { background:transparent; }
    QTabBar::tab { background:transparent; color:#a6a6a6; border-top-left-radius:8px;
      border-top-right-radius:8px; min-width:65px; width:155px; height:34px;
      padding:0 8px; margin:0 1px; font-size:13px; }
    QTabBar::tab:hover { background:#303030; }
    QTabBar::tab:selected { color:#dedede; background:#1e1e1e; }
    QToolTip { color:#eee; background:#0e0e0e; border:1px solid #3a3a3a; padding:5px; font-size:12px; }
    QLineEdit,QSpinBox,QComboBox { background:#202020; border:1px solid #474747; border-radius:6px; padding:6px 9px; }
    QLineEdit:focus, QSpinBox:focus, QComboBox:focus { border-color:#9575e9; }
    QMenu { background:#282828; border:1px solid #414141; padding:5px; }
    QMenu::item {padding:6px 25px 6px 9px; border-radius:4px;}
    QMenu::item:selected {background:#404040;}
    QMenu::separator {height:1px; background:#404040; margin:5px;}
    QPushButton { border:1px solid #464646; background:#363636; padding:6px 13px; border-radius:6px; }
    QPushButton:hover { background:#444; }
    QPushButton:default, QPushButton#primary { background:#7956cb; border:1px solid #8f6de4; color:white; }
    QPushButton:default:hover, QPushButton#primary:hover { background:#8666d9; }
    QSlider#position::groove:horizontal { height:4px; border-radius:2px; background:#414141; }
    QSlider#position::sub-page:horizontal {background:#8060cc;border-radius:2px;}
    QSlider#position::handle:horizontal {width:12px; margin:-4px 0; background:#ab91ee;border-radius:6px;}
    QScrollBar { background:transparent; border:none; }
    QScrollBar:vertical {width:10px;} QScrollBar:horizontal {height:10px;}
    QScrollBar::handle {background:#464646; border-radius:4px; min-height:24px; min-width:24px; margin:1px;}
    QScrollBar::handle:hover { background:#606060; }
    QScrollBar::add-line, QScrollBar::sub-line { height:0px; width:0px; }
    QScrollBar::add-page, QScrollBar::sub-page { background:transparent; }
    )");
}
