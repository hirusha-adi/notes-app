#include "Theme.h"
#include "Colors.h"
#include <QApplication>
#include <QFile>
#include <QFontDatabase>
#include <QIconEngine>
#include <QPainter>
#include <QSvgRenderer>
#ifdef Q_OS_WIN
#include <qt_windows.h>

#include <dwmapi.h>
#endif

namespace {
// Icons embedded in tabs, trees and actions resolve their color at paint time.
// A scheme change doesn't require rebuilding the tree or its selection.
class ThemedIcon final : public QIconEngine {
  public:
    ThemedIcon(QString name, QString role, int size)
        : name(std::move(name)), role(std::move(role)), size(size) {}
    QIconEngine *clone() const override { return new ThemedIcon(name, role, size); }
    void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode, QIcon::State state) override {
        const auto &c = Ui::colors();
        const QColor ink = mode == QIcon::Disabled ? c.faint
                           : role == "@onAccent"   ? c.onAccent
                           : role == "@accent" || mode == QIcon::Selected || state == QIcon::On
                               ? c.accent
                           : role == "@faint"                         ? c.faint
                           : role == "@green"                         ? c.green
                           : role == "@orange"                        ? c.orange
                           : role == "@text" || mode == QIcon::Active ? c.text
                           : role.isEmpty()                           ? c.muted
                                                                      : QColor(role);
        const auto key = name + ink.name() + QString::number(size);
        static QHash<QString, QIcon> icons;
        auto it = icons.constFind(key);
        if (it == icons.cend()) {
            QFile file(":/icons/" + name + ".svg");
            if (!file.open(QIODevice::ReadOnly)) {
                qWarning() << "Icon missing" << name;
                return;
            }
            const auto svg = file.readAll()
                                 .replace("currentColor", ink.name().toUtf8())
                                 .replace("stroke-width=\"2\"", "stroke-width=\"1.8\"");
            QSvgRenderer render(svg);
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
            it = icons.insert(key, result);
        }
        it->paint(painter, rect);
    }
    QPixmap pixmap(const QSize &dimensions, QIcon::Mode mode, QIcon::State state) override {
        QPixmap result(dimensions);
        result.fill(Qt::transparent);
        QPainter painter(&result);
        paint(&painter, result.rect(), mode, state);
        return result;
    }

  private:
    QString name, role;
    int size;
};

QString styleSheet(const Ui::Colors &c) {
    QFile file(":/desktop.qss");
    if (!file.open(QIODevice::ReadOnly))
        return {};
    auto sheet = QString::fromUtf8(file.readAll());
    const QMap<QString, QColor> tokens{
        {"paper", c.paper},
        {"sidebar", c.sidebar},
        {"chrome", c.chrome},
        {"surface", c.surface},
        {"hover", c.hover},
        {"selection", c.selection},
        {"border", c.border},
        {"text", c.text},
        {"heading", c.heading},
        {"muted", c.muted},
        {"faint", c.faint},
        {"accent", c.accent},
        {"onAccent", c.onAccent},
        {"danger", c.danger},
        {"highlight", c.highlight},
        {"accentHover", c.light ? c.accent.darker(112) : c.accent.lighter(108)}};
    for (auto it = tokens.cbegin(); it != tokens.cend(); ++it)
        sheet.replace("@" + it.key() + "@", it.value().name());
    if (c.light) {
        sheet.replace(":/step-up.svg", ":/step-up-light.svg");
        sheet.replace(":/step-down.svg", ":/step-down-light.svg");
    }
    return sheet;
}
} // namespace

void Ui::darkTitleBar(QWidget *window) {
#ifdef Q_OS_WIN
    BOOL on = !colors().light;
    DwmSetWindowAttribute(reinterpret_cast<HWND>(window->winId()), 20, &on, sizeof(on));
#else
    Q_UNUSED(window)
#endif
}

QIcon Ui::icon(const QString &name, const QString &color, int size) {
    static QHash<QString, QIcon> icons;
    const auto key = name + ':' + color + ':' + QString::number(size);
    auto it = icons.constFind(key);
    if (it == icons.cend())
        it = icons.insert(key, QIcon(new ThemedIcon(name, color, size)));
    return *it;
}

QToolButton *Ui::button(const QString &name, const QString &tip, int size) {
    auto *b = new QToolButton;
    b->setAccessibleName(tip.section("  ", 0, 0));
    b->setToolTip(tip);
    b->setIcon(icon(name, {}, size));
    b->setIconSize({size, size});
    b->setFixedSize(size + 14, size + 14);
    b->setFocusPolicy(Qt::TabFocus);
    return b;
}

void Ui::applyTheme(const QString &id) {
    static bool initialized = false;
    if (!initialized) {
        QApplication::setStyle("Fusion");
        QFontDatabase::addApplicationFont(":/fonts/Inter.ttf");
        QFont font("Inter");
        font.setPixelSize(14);
        font.setHintingPreference(QFont::PreferNoHinting);
        qApp->setFont(font);
        qApp->setWindowIcon(QIcon(":/vesper.svg"));
        initialized = true;
    } else if (scheme() == id) {
        return;
    }
    selectScheme(id);
    const auto &c = colors();
    QPalette p;
    for (auto role :
         {QPalette::WindowText, QPalette::ButtonText, QPalette::Text, QPalette::ToolTipText}) {
        p.setColor(role, c.text);
        p.setColor(QPalette::Disabled, role, c.faint);
    }
    p.setColor(QPalette::Window, c.sidebar);
    p.setColor(QPalette::Button, c.surface);
    p.setColor(QPalette::Base, c.paper);
    p.setColor(QPalette::AlternateBase, c.sidebar);
    p.setColor(QPalette::ToolTipBase, c.chrome);
    p.setColor(QPalette::Highlight, c.selection);
    p.setColor(QPalette::HighlightedText, c.heading);
    p.setColor(QPalette::Link, c.link);
    p.setColor(QPalette::PlaceholderText, c.faint);
    p.setColor(QPalette::Mid, c.border);
    p.setColor(QPalette::Light, c.hover);
    p.setColor(QPalette::Dark, c.chrome);
    qApp->setPalette(p);
    qApp->setStyleSheet(styleSheet(c));
    for (auto *widget : QApplication::topLevelWidgets())
        if (widget->isVisible())
            darkTitleBar(widget);
}
