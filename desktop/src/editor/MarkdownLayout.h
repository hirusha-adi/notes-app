#pragma once

#include "EditingMode.h"
#include "images/Images.h"

#include <QPlainTextDocumentLayout>
#include <QTextBlock>
#include <QTextLayout>
#include <QTimer>
#include <functional>

struct MarkdownBlock final : QTextBlockUserData {
    enum Marker { None, Dot, Task, Done, Quote, Rule };
    Marker marker = None;
    int markerStart = 0;
    bool code = false;
    bool fence = false;
    int revision = -1;
    int length = 0;
    int bodyPixels = 16;
    quint32 themeRevision = 0;
    bool formatted = false;
    bool preview = false;
    bool active = false;
    std::optional<Images::Reference> image;
};

// Format only blocks Qt actually lays out. The editor remains a plain-text document:
// no placeholder characters, formatting edits or changes to undo/redo history.
class MarkdownLayout final : public QPlainTextDocumentLayout {
  public:
    explicit MarkdownLayout(QTextDocument *document);
    QSizeF documentSize() const override;
    QRectF blockBoundingRect(const QTextBlock &block) const override;
    void updateTheme();

    EditingMode mode = EditingMode::Live;
    int activeBlock = -1;
    std::function<QSize(const QTextBlock &, Images::Reference)> imageSize;

    static const MarkdownBlock *data(const QTextBlock &block) {
        return static_cast<const MarkdownBlock *>(block.userData());
    }

  private:
    struct Fence {
        int block;
        QString delimiter; // Empty for a closing fence.
    };

    void scanTo(int blockNumber) const;
    const MarkdownBlock *prepare(QTextBlock block) const;

    mutable QVector<Fence> fences;
    mutable int scanned = 0;
    mutable QTimer sizeUpdate;
    QString scheme;
    quint32 themeRevision = 0;
};
