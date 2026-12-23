#pragma once

#include <QColor>
#include <QStringList>

namespace Ui {
struct Colors {
    QColor paper, sidebar, chrome, surface, hover, selection, border;
    QColor text, heading, muted, faint, accent, onAccent, link;
    QColor codeBg, code, quote, green, blue, orange, highlight, danger;
    bool light;
};

const Colors &colors();
const Colors &colors(const QString &id);
QString scheme();
QStringList schemes();
QString schemeName(const QString &id);
void selectScheme(const QString &id);
} // namespace Ui
