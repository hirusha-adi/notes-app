#include "EditorPreferences.h"

#include <QSettings>

EditorPreferences EditorPreferences::load() {
    QSettings settings;
    settings.beginGroup("editor");
    auto number = [&](const QString &key, int defaultValue, int minimum, int maximum) {
        bool valid;
        const int value = settings.value(key, defaultValue).toInt(&valid);
        return valid ? qBound(minimum, value, maximum) : defaultValue;
    };

    EditorPreferences prefs;
    prefs.fontSize = number("fontSize", prefs.fontSize, 12, 24);
    prefs.monoSize = number("monoSize", prefs.monoSize, 11, 24);
    prefs.tabWidth = number("tabWidth", prefs.tabWidth, 2, 8);
    prefs.lineNumbers = settings.value("lineNumbers", prefs.lineNumbers).toBool();
    prefs.readableWidth = settings.value("readableWidth", prefs.readableWidth).toBool();
    prefs.continueLists = settings.value("continueLists", prefs.continueLists).toBool();
    return prefs;
}
