#pragma once

#include <QIcon>
#include <QToolButton>

namespace Ui {
void applyTheme(const QString &id = "iris");
QIcon icon(const QString &name, const QString &color = {}, int size = 18);
QToolButton *button(const QString &name, const QString &tip, int size = 18);
void darkTitleBar(QWidget *window);
} // namespace Ui
