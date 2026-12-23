#pragma once

#include <QIcon>
#include <QToolButton>

namespace Ui {
void applyTheme();
QIcon icon(const QString &name, const QString &color = "#b3b3b3", int size = 18);
QToolButton *button(const QString &name, const QString &tip, int size = 18);
void darkTitleBar(QWidget *window);
} // namespace Ui
