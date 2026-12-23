#include "history/Git.h"
#include <QTemporaryDir>
#include <QtTest>
class GitTest : public QObject {
    Q_OBJECT
  private slots:
    void snapshot() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto init = Git::initialize(root.path());
        QVERIFY2(init.error.isEmpty(), qPrintable(init.error));
        const auto history = Git::inspect(root.path());
        QVERIFY2(history.error.isEmpty(), qPrintable(history.error));
        QCOMPARE(history.commits.size(), 1);
    }
};
QTEST_GUILESS_MAIN(GitTest)
#include "git_test.moc"
