#include "workspace/Config.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QTemporaryDir>
#include <QTest>

namespace {
void write(const QString &path, const QByteArray &bytes) {
    QFile file(path);
    QVERIFY2(file.open(QIODevice::WriteOnly), qPrintable(file.errorString()));
    QCOMPARE(file.write(bytes), bytes.size());
}

QByteArray read(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}
} // namespace

class ConfigTest : public QObject {
    Q_OBJECT

  private slots:
    void missingFileAndIndependentWorkspaces() {
        QTemporaryDir one, two;
        QVERIFY(one.isValid() && two.isValid());
        WorkspaceConfig config;
        QVERIFY(!config.save({}));
        QVERIFY2(config.load(one.path()), qPrintable(config.error()));
        QVERIFY(config.values().isEmpty());
        QCOMPARE(config.value("editor/fontSize", 16).toInt(), 16);
        const auto path = one.filePath("config.json");
        QVERIFY(!QFile::exists(path));
        QVERIFY2(config.save({}), qPrintable(config.error()));
        QVERIFY(QJsonDocument::fromJson(read(path)).object().value("vesper").isObject());
        QVERIFY(config.save({{"editor/fontSize", 20}}));
        QVERIFY(config.load(two.path()));
        QVERIFY(config.values().isEmpty());
        QVERIFY(!QFile::exists(two.filePath("config.json")));
        QVERIFY(config.save({{"editor/fontSize", 15}}));
        QCOMPARE(config.value("editor/fontSize").toInt(), 15);
        QVERIFY(config.load(one.path()));
        QCOMPARE(config.value("editor/fontSize").toInt(), 20);
    }

    void preservesOtherData() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("config.json");
        const QByteArray source =
            R"({"other":{"paths":["folder a",null,3]},"version":42,"vesper":{"editor/lineNumbers":false,"future":{"x":true}}})";
        write(path, source);
        WorkspaceConfig config;
        QVERIFY(config.load(dir.path()));
        QCOMPARE(config.value("editor/lineNumbers", true).toBool(), false);
        QVERIFY(config.save({}));
        QCOMPARE(read(path), source);
        QVERIFY(config.save({{"editor/tabWidth", 3}, {"backup/hours", 0.5}}));
        auto expected = QJsonDocument::fromJson(source).object();
        auto group = expected.value("vesper").toObject();
        group.insert("editor/tabWidth", 3);
        group.insert("backup/hours", 0.5);
        expected.insert("vesper", group);
        QCOMPARE(QJsonDocument::fromJson(read(path)).object(), expected);
        WorkspaceConfig again;
        QVERIFY(again.load(dir.path()));
        QCOMPARE(again.value("backup/hours").toDouble(), 0.5);
        QCOMPARE(again.values(), config.values());
    }

    void malformedAndFailedSwitch() {
        QTemporaryDir dir, other;
        QVERIFY(dir.isValid() && other.isValid());
        WorkspaceConfig config;
        const auto path = other.filePath("config.json");
        for (const auto *bad : {"", "broken", "[]", R"({"vesper":[]})", R"({"vesper":null})"}) {
            QVERIFY(config.load(dir.path()));
            write(path, bad);
            QVERIFY(!config.load(other.path()));
            QVERIFY(!config.error().isEmpty());
            QVERIFY(config.values().isEmpty());
            QVERIFY(!config.save({{"editor/tabWidth", 4}}));
            QCOMPARE(read(path), QByteArray(bad));
            QVERIFY(!QFile::exists(dir.filePath("config.json")));
        }
        QVERIFY(!config.load(other.filePath("absent")));
        QVERIFY(!config.load(path));
        QVERIFY(!config.load({}));
        QVERIFY(!config.save({}));
    }

    void conflicts() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        WorkspaceConfig first, second;
        const auto path = dir.filePath("config.json");
        QVERIFY(first.load(dir.path()));
        QVERIFY(second.load(dir.path()));
        QVERIFY(first.save({{"editor/tabWidth", 3}}));
        QVERIFY(!second.save({{"editor/tabWidth", 8}}));
        QVERIFY(second.load(dir.path()));
        QCOMPARE(second.value("editor/tabWidth").toInt(), 3);
        QLockFile lock(path + ".lock");
        QVERIFY(lock.tryLock(0));
        QVERIFY(!first.save({{"editor/tabWidth", 4}}));
        lock.unlock();
        QVERIFY(first.save({{"editor/tabWidth", 4}}));
        QVERIFY(first.error().isEmpty());
        const auto external = read(path).replace('4', '5');
        write(path, external);
        QVERIFY(!first.save({{"editor/tabWidth", 6}}));
        QVERIFY(!first.error().isEmpty());
        QCOMPARE(first.value("editor/tabWidth").toInt(), 4);
        QCOMPARE(read(path), external);
        QVERIFY(first.load(dir.path()));
        QVERIFY(QFile::remove(path));
        QVERIFY(!first.save({}));
        QVERIFY(!QFile::exists(path));
    }

#ifdef Q_OS_UNIX
    void refusesSymlinksBeforeAndAfterLoad() {
        QTemporaryDir dir, other;
        QVERIFY(dir.isValid() && other.isValid());
        const auto path = dir.filePath("config.json");
        const auto target = other.filePath("outside");
        WorkspaceConfig config;
        QVERIFY(config.load(dir.path()));
        QVERIFY(QFile::link(target, path)); // Dangling link.
        QVERIFY(!config.save({}));
        QVERIFY(!QFile::exists(target));
        write(target, "{}");
        QVERIFY(!config.load(dir.path()));
        QVERIFY(!config.save({{"editor/tabWidth", 8}}));
        QCOMPARE(read(target), QByteArray("{}"));
        QVERIFY(QFile::remove(path));
        write(path, "{}");
        QVERIFY(config.load(dir.path()));
        QVERIFY(QFile::remove(path));
        QVERIFY(QFile::link(target, path));
        QVERIFY(!config.save({{"editor/tabWidth", 8}}));
        QCOMPARE(read(target), QByteArray("{}"));
    }
#endif
};

QTEST_GUILESS_MAIN(ConfigTest)
#include "config_test.moc"
