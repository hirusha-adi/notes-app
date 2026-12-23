#include "EditorPreferences.h"

EditorPreferences EditorPreferences::fromSettings(const QVariantMap &settings) {
    auto number = [&](const QString &key, int defaultValue, int minimum, int maximum) {
        bool valid;
        const int value = settings.value(key, defaultValue).toInt(&valid);
        return valid ? qBound(minimum, value, maximum) : defaultValue;
    };

    EditorPreferences prefs;
    prefs.fontSize = number("editor/fontSize", prefs.fontSize, 12, 24);
    prefs.monoSize = number("editor/monoSize", prefs.monoSize, 11, 24);
    prefs.tabWidth = number("editor/tabWidth", prefs.tabWidth, 2, 8);
    prefs.lineNumbers = settings.value("editor/lineNumbers", prefs.lineNumbers).toBool();
    prefs.readableWidth = settings.value("editor/readableWidth", prefs.readableWidth).toBool();
    prefs.continueLists = settings.value("editor/continueLists", prefs.continueLists).toBool();
    return prefs;
}
