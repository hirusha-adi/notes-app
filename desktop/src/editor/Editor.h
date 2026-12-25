#pragma once

#include "EditingMode.h"
#include "EditorPreferences.h"
#include "images/Images.h"

#include <QCache>
#include <QFutureWatcher>
#include <QPlainTextEdit>
#include <QQueue>

class MarkdownLayout;

class Editor final : public QPlainTextEdit {
    Q_OBJECT

  public:
    explicit Editor(QWidget *parent = nullptr);
    void applyPreferences(const QVariantMap &settings = {}, int zoomPercent = 100);
    struct SectionEdges {
        bool startsMidLine, hasNextSection;
    };
    void setPlainText(const QString &text, SectionEdges edges = {});
    void setContext(const QString &root, const QString &note);
    EditingMode editingMode() const;
    void setEditingMode(EditingMode mode);
    qint64 firstLineNumber() const { return firstNumber; }
    void setFirstLineNumber(qint64 number);
    bool livePreview() const { return editingMode() == EditingMode::Live; }
    void insertImageFile(const QString &path);
    void finishImports();
    bool hasPendingImports() const { return !imports.isEmpty(); }

  signals:
    void errorOccurred(QString message);
    void linkActivated(QString target);

  protected:
    void keyPressEvent(QKeyEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    bool canInsertFromMimeData(const QMimeData *data) const override;
    void insertFromMimeData(const QMimeData *data) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dropEvent(QDropEvent *event) override;

  private:
    class LineNumbers;
    void updateTypography();
    void updateMargins();
    void updateActiveBlock();
    void adjustWordWrap(const QString &text, bool replace);
    void toggleMarkup(const QString &delimiter);
    void toggleTask(QTextBlock block);
    bool continueList();
    void indentBlocks(bool outdent);
    void copyLine(bool cut);
    QString linkAt(QPoint point) const;

    void startImport(QStringList paths, QImage image = {});
    void applyImports();
    void requestPreview(const Images::Reference &ref);
    QSize imageSize(const Images::Reference &ref) const;
    int imageHandleX(int edge) const;
    bool onImageEdge(const QRect &rect, int x) const;
    void paintImage(QPainter &painter, const QTextBlock &block, QRectF area);
    bool imagePressed(QPoint point);
    void changeImage(int width, Qt::Alignment alignment);

    struct PendingImport {
        QFutureWatcher<QList<Images::Result>> *watcher;
        QTextCursor cursor;
        QString selected;
    };
    struct ImageArea {
        QRect rect;
        int block;
    };
    struct Drag {
        int width = 0;
        int edge = 0;
        int vertical = 0;
        QPoint origin;
        QSize initial;
    };

    MarkdownLayout *markdown;
    LineNumbers *lineNumbers = nullptr;
    qint64 firstNumber = 1;
    SectionEdges edges{};
    EditorPreferences preferences;
    QFont proseFont;
    QString root, note;
    QQueue<PendingImport> imports;
    struct Preview {
        QImage image;
        int decodeWidth;
    };
    QCache<QString, Preview> previews{24 * 1024}; // KiB
    QHash<QString, QSize> imageDimensions;
    QFutureWatcher<QImage> *loading = nullptr;
    QList<ImageArea> visibleImages;
    QList<QPair<QRect, int>> tasks;
    QTextCursor selectedImage;
    QRect toolbar;
    Drag drag;
};
