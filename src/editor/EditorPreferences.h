#pragma once

#include <QVariantMap>

struct EditorPreferences {
    int fontSize = 16;
    int monoSize = 15;
    int tabWidth = 4;
    bool lineNumbers = true;
    int textWidth = 0;
    bool continueLists = true;

    static EditorPreferences fromSettings(const QVariantMap &settings);

    static constexpr int columnWidths[] = {740, 960, 1200};
    static int sideMargin(int available, int limit) {
        return limit > 0 ? qMax(0, (available - limit) / 2) : 0;
    }

    // Relative to the body font in both the editor and the reading view.
    static int headingSize(int level, int bodyPixels) {
        constexpr int sizes[] = {30, 24, 20, 18, 17, 16};
        return (sizes[level - 1] * bodyPixels + 8) / 16;
    }
};
