#pragma once

#include <QTextBrowser>
#include <QVariantMap>

class ReaderImages;

class Reader final : public QTextBrowser {
    Q_OBJECT
  public:
    explicit Reader(QWidget *parent = nullptr);
    void applyPreferences(const QVariantMap &settings = {}, int zoomPercent = 100);
    void clear();
    void render(const QString &root, const QString &note, const QString &markdown);

    QVariant loadResource(int type, const QUrl &name) override;

  signals:
    void linkActivated(QString target);

  protected:
    void resizeEvent(QResizeEvent *event) override;

  private:
    void updateMargins();
    ReaderImages *images;
    int textWidth = 0;
    QString colorScheme;
};
