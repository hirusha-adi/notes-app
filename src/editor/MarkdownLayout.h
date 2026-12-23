#pragma once

#include "images/Images.h"

#include <QPlainTextDocumentLayout>
#include <QTextBlock>
#include <QTextLayout>
#include <functional>

struct MarkdownBlock final : QTextBlockUserData {
    enum Marker { None, Dot, Task, Done, Quote, Rule };
    Marker marker = None;
    int markerStart = 0;
    int taskPosition = -1;
    bool code = false;
    bool fence = false;
    int revision = -1;
    int length = 0;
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
    QRectF blockBoundingRect(const QTextBlock &block) const override;

    bool live = true;
    int activeBlock = -1;
    std::function<QSize(const Images::Reference &)> imageSize;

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
};
