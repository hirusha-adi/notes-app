#include "EditorPreferences.h"

EditorPreferences EditorPreferences::fromSettings(const QVariantMap &settings, int zoomPercent) {
    auto number = [&](const QString &key, int defaultValue, int minimum, int maximum) {
        bool valid;
        const int value = settings.value(key, defaultValue).toInt(&valid);
        return valid ? qBound(minimum, value, maximum) : defaultValue;
    };

    EditorPreferences prefs;
    // Apply zoom after validation so the saved size limits don't restrict zoom.
    prefs.fontSize = qRound(number("editor/fontSize", prefs.fontSize, 12, 24) * zoomPercent / 100.0);
    prefs.monoSize = qRound(number("editor/monoSize", prefs.monoSize, 11, 24) * zoomPercent / 100.0);
    prefs.tabWidth = number("editor/tabWidth", prefs.tabWidth, 2, 8);
    prefs.lineNumbers = settings.value("editor/lineNumbers", prefs.lineNumbers).toBool();
    // Earlier versions wrote readableWidth=true even when accepting unrelated
    // defaults. Only an explicit column size should constrain the text.
    const int width = settings.value("editor/textWidth").toInt();
    for (int column : columnWidths)
        if (column == width)
            prefs.textWidth = width;
    prefs.continueLists = settings.value("editor/continueLists", prefs.continueLists).toBool();
    return prefs;
}
