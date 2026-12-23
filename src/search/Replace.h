#pragma once

#include "Search.h"
#include <memory>

namespace Search {
// Blocking, single-use edit. Keep the transaction alive while it can be undone
// or redone. The original and replacement bytes live in private temporary files.
class Transaction final {
  public:
    Transaction();
    ~Transaction();
    Q_DISABLE_COPY_MOVE(Transaction)

    // Empty means success. An unchanged replacement produces no affected paths.
    QString apply(const QString &root, const QList<Hit> &hits, const QString &replacement);
    QString undo();
    QString redo();
    QStringList paths() const;

  private:
    struct Data;
    std::unique_ptr<Data> data;
};
} // namespace Search
