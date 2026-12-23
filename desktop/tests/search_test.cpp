#include "search/Search.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using namespace Search;

namespace {
void write(const QString &path, const QByteArray &data) {
    QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(data), data.size());
}

QStringList matches(const Report &report) {
    QStringList found;
    for (const auto &hit : report.hits)
        found << hit.snippet.mid(hit.start, hit.span);
    return found;
}
} // namespace

class SearchTest : public QObject {
    Q_OBJECT
  private slots:
    void fileGlobs() {
        QVERIFY(hasMagic("*est"));
        QVERIFY(!hasMagic("demo.md"));
        QVERIFY(matchesPath("test.md", "*est"));
        QVERIFY(matchesPath("Notes/TEST.md", "{t,l}est"));
        QVERIFY(matchesPath("Notes/lest.md", "Notes/[!b]es?.md"));
        QVERIFY(matchesPath("Other/42.MARKDOWN", "Notes/**, Other/[0-9][[:digit:]].markdown"));
        QVERIFY(matchesPath("one/two/three/X.MD", "**/{x,y}.md"));
        QVERIFY(matchesPath("X.MD", "**/{x,y}.md"));
        QVERIFY(matchesPath("Work/Reports/x.md", "Work/"));
        QVERIFY(matchesPath("Work/Reports/x.md", "Work/**/x.md"));
        QVERIFY(matchesPath("Work/x.md", "Work/**/x.md"));
        QVERIFY(!matchesPath("Work/Reports/x.md", "Work/*.md"));
        QVERIFY(!matchesPath("Work/Reports/x.md", "/x.md"));
        QVERIFY(!matchesPath("Work/Reports/x.md", "Work/Reports/[!x].md"));
        QVERIFY(!matchesPath("Work/Reports/x.md", "{x,y"));
        QVERIFY(matchesPath("Meeting, Monday.md", R"(Meeting\, Monday.md)"));
        QVERIFY(matchesPath("[Draft].md", R"(\[Draft\].md)"));
    }

    void textPatterns() {
        QTemporaryDir dir;
        const QStringList notes{"A.md"};
        write(dir.filePath(notes.first()), "Test best! lest protest, testing.\n"
                                           "a*b t.st xyz t1st t🎨st\n");
        Query q;
        auto run = [&](const QString &term) {
            q.text = term;
            return matches(Search::run(dir.path(), notes, q));
        };
        QCOMPARE(run("*est"), QStringList({"Test", "best", "lest", "protest"}));
        QCOMPARE(run("test*"), QStringList({"Test", "testing"}));
        QCOMPARE(run(R"(a\*b)"), QStringList({"a*b"}));
        q.wholeWord = true;
        QCOMPARE(run("{t,l}est"), QStringList({"Test", "lest"}));
        QCOMPARE(run("{t,{l,b}}est"), QStringList({"Test", "best", "lest"}));
        QCOMPARE(run("[!b]est"), QStringList({"Test", "lest"}));
        QCOMPARE(run("t[0-9]st"), QStringList({"t1st"}));
        q.caseSensitive = true;
        QCOMPARE(run("t?st"), QStringList({"t.st", "t1st", "t🎨st"}));
        q.mode = Mode::Regex;
        QCOMPARE(run(R"(^\w+|t\dst)"), QStringList({"Test", "a", "t1st"}));
        q.wholeWord = false;
        QCOMPARE(run(R"((?=test))"), QStringList{});
        QCOMPARE(run("t.st"), QStringList({"test", "test", "t.st", "t1st", "t🎨st"}));
        q.mode = Mode::Literal;
        QCOMPARE(run("t.st"), QStringList({"t.st"}));
        QCOMPARE(run("*"), QStringList({"*"}));
    }

    void rawOffsetsAndHighlights() {
        QTemporaryDir dir;
        const QByteArray input = QByteArray::fromHex("efbbbf") +
                                 "👩🏻‍💻 ツ\r\n   Café 🎺 red RED\r"
                                 "red\n\nending red";
        write(dir.filePath("Résumé.md"), input);
        Query q;
        q.text = "red";
        const auto r = run(dir.path(), {"Résumé.md"}, q);
        QVERIFY2(r.error.isEmpty(), qPrintable(r.error));
        QCOMPARE(r.hits.size(), 4);
        qsizetype after = 0;
        for (const auto &h : r.hits) {
            QCOMPARE(h.path, "Résumé.md");
            QCOMPARE(h.offset, input.toLower().indexOf("red", after));
            QCOMPARE(h.length, 3);
            QCOMPARE(h.characters, 3);
            QCOMPARE(h.snippet.sliced(h.start, h.span).toUtf8(), input.sliced(h.offset, h.length));
            QCOMPARE(h.digest, QCryptographicHash::hash(input, QCryptographicHash::Sha256));
            after = h.offset + h.length;
        }
        QCOMPARE(r.hits[0].column, QStringLiteral("   Café 🎺 ").size());
        QCOMPARE(r.hits[0].line, 2);
        QCOMPARE(r.hits[1].line, 2);
        QCOMPARE(r.hits[2].line, 3);
        QCOMPARE(r.hits[2].column, 0);
        QCOMPARE(r.hits[3].line, 5);
        q.text = "👩🏻‍💻";
        const auto emoji = run(dir.path(), {"Résumé.md"}, q);
        QCOMPARE(emoji.hits.size(), 1);
        QCOMPARE(emoji.hits[0].offset, 3);
        QCOMPARE(emoji.hits[0].length, q.text.toUtf8().size());
        QCOMPARE(emoji.hits[0].characters, q.text.size());
    }

    void tagsAndFilters() {
        QTemporaryDir dir;
        const auto notes = QStringList{"A.md", "Notes/B.md", "Notes/Draft/B.md", "Notes/C.md"};
        for (int i = 0; i < notes.size(); ++i) {
            const QByteArray tags = i == 3 ? "work" : "Work, project/X";
            write(dir.filePath(notes[i]), "---\ntags: [" + tags + "]\n---\nneedle #other");
        }
        Query q;
        q.tags = "#work,  PROJECT/x";
        q.include = "Notes/**/{b,c}.md, A.md";
        q.exclude = "A.md, **/Draft/**";
        const auto files = run(dir.path(), notes, q);
        QVERIFY2(files.error.isEmpty(), qPrintable(files.error));
        QCOMPARE(files.hits.size(), 1);
        QCOMPARE(files.hits[0].path, "Notes/B.md");
        QCOMPARE(files.hits[0].actualTags, QStringList({"Work", "project/X"}));
        QCOMPARE(files.hits[0].length, 0);
        q.text = "needle";
        QCOMPARE(matches(run(dir.path(), notes, q)), QStringList({"needle"}));
        q.caseSensitive = true;
        QCOMPARE(run(dir.path(), notes, q).hits.size(), 0);
        q.include = "Notes/B.md";
        QCOMPARE(run(dir.path(), notes, q).hits.size(), 1);
        q.tags = "other";
        QCOMPARE(run(dir.path(), notes, q).hits.size(), 0);
    }

    void acrossBoundaries() {
        QTemporaryDir dir;
        constexpr auto block = 128 * 1024;
        QByteArray input = QByteArray::fromHex("efbbbf");
        input += QByteArray(block - 4, 'a') + "\r\n";
        input += QByteArray(block - 2, 'x') + "🎨é match ";
        input += QByteArray(block * 17 - input.size() - 1, 'z') + "🎨é match\n";
        write(dir.filePath("long.md"), input);
        Query q;
        q.text = "🎨é match";
        const auto result = run(dir.path(), {"long.md"}, q);
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(result.hits.size(), 2);
        for (const auto &hit : result.hits) {
            QCOMPARE(hit.line, 2);
            QCOMPARE(hit.offset % block, block - 1);
            QCOMPARE(input.sliced(hit.offset, hit.length), q.text.toUtf8());
            QCOMPARE(hit.column,
                     QString::fromUtf8(input.sliced(block + 1, hit.offset - block - 1)).size());
            QCOMPARE(hit.snippet.sliced(hit.start, hit.span), q.text);
            QVERIFY(hit.snippet.isValidUtf16());
            QVERIFY(hit.snippet.size() < 180);
        }
        q.mode = Mode::Regex;
        q.text = "^z";
        QCOMPARE(run(dir.path(), {"long.md"}, q).hits.size(), 0);
    }

    void completeLinePatterns() {
        QTemporaryDir dir;
        const QStringList names{"A.md"};
        const QByteArray text = "start " + QByteArray(163840, 'x') + " end";
        write(dir.filePath(names.first()), text + "\r\nnext line");
        Query q;
        q.mode = Mode::Regex;
        q.text = "^start .* end$";
        const auto exact = run(dir.path(), names, q);
        QVERIFY2(exact.error.isEmpty(), qPrintable(exact.error));
        QCOMPARE(exact.hits.size(), 1);
        QCOMPARE(exact.hits.first().length, text.size());
        q.text = "start(?!.*end)";
        QVERIFY(run(dir.path(), names, q).hits.isEmpty());

        write(dir.filePath(names.first()), "start " + QByteArray(9 * 1024 * 1024, 'a') + "best");
        QVERIFY(!run(dir.path(), names, q).error.isEmpty());
        q.mode = Mode::Glob;
        q.text = "*est";
        QVERIFY(!run(dir.path(), names, q).error.isEmpty());
        q.text = "b?st";
        const auto bounded = run(dir.path(), names, q);
        QVERIFY2(bounded.error.isEmpty(), qPrintable(bounded.error));
        QCOMPARE(matches(bounded), QStringList({"best"}));
    }

    void boundedAndCancellable() {
        QTemporaryDir dir;
        const QByteArray full(1024 * 1024, 'a');
        write(dir.filePath("A.md"), full);
        Query q;
        q.text = "aa";
        const auto limited = run(dir.path(), {"A.md"}, q, {}, 20);
        QVERIFY(limited.truncated);
        QCOMPARE(limited.hits.size(), 20);
        QCOMPARE(limited.hits.last().offset, 38);
        QCOMPARE(limited.hits.last().digest, QCryptographicHash::hash(full, QCryptographicHash::Sha256));
        q.text = "never found";
        int checks = 0;
        const auto cancelled = run(dir.path(), {"A.md"}, q, [&] { return ++checks > 4; });
        QCOMPARE(checks, 5);
        QVERIFY(!cancelled.error.isEmpty());
        QVERIFY(cancelled.hits.isEmpty());
        q.text = QString(250, 'a');
        const auto clipped = run(dir.path(), {"A.md"}, q, {}, 1);
        QCOMPARE(clipped.hits.first().characters, 250);
        QVERIFY(clipped.hits.first().span < 250);
    }

    void invalidInput() {
        QTemporaryDir dir;
        Query q;
        for (const auto &bad : {"[z-a]", "[bad", "{a,b", "tail\\", "\n"}) {
            q.text = bad;
            QVERIFY2(!validate(q).isEmpty(), bad);
        }
        q.mode = Mode::Regex;
        q.text = "(";
        QVERIFY(!validate(q).isEmpty());
        q.text = "match";
        write(dir.filePath("real.md"), "match");
        write(dir.filePath("bad.md"), QByteArray("match\xff"));
        write(dir.filePath("_BACKUPS/archive.md"), "match");
        write(dir.filePath("_images/1.md"), "match");
        write(dir.filePath(".git/1.md"), "match");
        const QStringList paths{"_BACKUPS/archive.md",
                                "_images/1.md",
                                ".git/1.md",
                                "bad.md",
                                "real.md",
                                "real.md",
                                "ghost.md",
                                "../real.md",
                                dir.filePath("real.md")};
        const auto r = run(dir.path(), paths, q);
        QVERIFY2(r.error.isEmpty(), qPrintable(r.error));
        QCOMPARE(r.hits.size(), 1);
        QCOMPARE(r.hits.first().path, "real.md");
        QCOMPARE(r.skipped, 2);
    }
};

QTEST_GUILESS_MAIN(SearchTest)
#include "search_test.moc"
