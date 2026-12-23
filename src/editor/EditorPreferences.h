#pragma once

#include <QVariantMap>

struct EditorPreferences {
    int fontSize = 16;
    int monoSize = 15;
    int tabWidth = 4;
    bool lineNumbers = true;
    bool readableWidth = true;
    bool continueLists = true;

    static EditorPreferences fromSettings(const QVariantMap &settings);

    // Relative to the body font in both the editor and the reading view.
    static int headingSize(int level, int bodyPixels) {
        constexpr int sizes[] = {30, 24, 20, 18, 17, 16};
        return (sizes[level - 1] * bodyPixels + 8) / 16;
    }
};
