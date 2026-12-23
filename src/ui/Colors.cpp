#include "Colors.h"

namespace {
struct Scheme {
    QString key;
    QString name;
    Ui::Colors colors;
};

// For each scheme the rows describe surfaces, typography and Markdown.
const Scheme catalog[] = {
    {"iris", "Iris",
     {"#1e1e1e", "#262626", "#191919", "#303030", "#353535", "#424242", "#393939",
      "#dadada", "#f5f5f5", "#b3b3b3", "#969696", "#a78bfa", "#181818", "#b69bff",
      "#292929", "#ffb98f", "#bfbfbf", "#8ad9b2", "#8dbdfb", "#f0ae73", "#645228", "#fa999f", false}},
    {"amoled", "AMOLED",
     {"#000000", "#000000", "#000000", "#101012", "#18181c", "#28203e", "#26262c",
      "#e7e7ed", "#ffffff", "#b2b2c2", "#8c8c9a", "#bc9dff", "#13072c", "#c4adff",
      "#0d0d10", "#fbb288", "#cac9d1", "#84ddb2", "#91c6ff", "#ffb774", "#554019", "#ff9c9f", false}},
    {"harbor", "Harbor",
     {"#101d26", "#142530", "#0c1820", "#203542", "#25414d", "#17474c", "#2b414c",
      "#d2e4eb", "#effbff", "#9db9c7", "#7795a4", "#65d5cb", "#032728", "#6ce4d5",
      "#1a2c38", "#ffba89", "#adc4d2", "#89d99b", "#85c5ff", "#f8b571", "#634b20", "#ff9e99", false}},
    {"ember", "Ember",
     {"#211c1b", "#292321", "#1c1716", "#362d2a", "#423530", "#573729", "#423833",
      "#e7dcd3", "#fff4eb", "#c0aca0", "#a18e83", "#ffac7d", "#351704", "#ffb184",
      "#302623", "#f7b694", "#d0b9ac", "#a6d995", "#a3cbf6", "#ffbb71", "#665128", "#ff9f9e", false}},
    {"porcelain", "Porcelain",
     {"#ffffff", "#f6f6fb", "#f0f0f7", "#ffffff", "#e9eaf3", "#ece6ff", "#dbdce7",
      "#323341", "#191a26", "#63647b", "#727489", "#6945c7", "#ffffff", "#6240b7",
      "#f3f3fa", "#973f23", "#636178", "#147654", "#2261a6", "#994710", "#ffe694", "#b63249", true}},
    {"parchment", "Parchment",
     {"#faf6ec", "#f2ecdf", "#ece5d6", "#fcf9f0", "#e8deca", "#d8e5d9", "#d9d1bf",
      "#403c32", "#292720", "#676256", "#797263", "#276b55", "#ffffff", "#1c6f57",
      "#efe9db", "#94432c", "#686151", "#287045", "#315c89", "#944729", "#f5dc88", "#ab3533", true}},
};

const Scheme *current = &catalog[0];
const Scheme &find(const QString &key) {
    for (const auto &entry : catalog)
        if (entry.key == key)
            return entry;
    return catalog[0];
}
} // namespace

const Ui::Colors &Ui::colors() { return current->colors; }
const Ui::Colors &Ui::colors(const QString &id) { return find(id).colors; }
QString Ui::scheme() { return current->key; }
QString Ui::schemeName(const QString &id) { return find(id).name; }
void Ui::selectScheme(const QString &id) { current = &find(id); }
QStringList Ui::schemes() {
    QStringList keys;
    for (const auto &entry : catalog)
        keys << entry.key;
    return keys;
}
