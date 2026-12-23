#include "search/Tags.h"

#include <QtTest>

namespace {
QString changed(QString source, const QStringList &names) {
    const auto edit = Tags::edit(source, names);
    if (!edit.error.isEmpty())
        QTest::qFail(qPrintable(edit.error), __FILE__, __LINE__);
    return source.replace(edit.offset, edit.length, edit.replacement);
}
} // namespace

class TagsTest : public QObject {
    Q_OBJECT
  private slots:
    void validNames() {
        QCOMPARE(Tags::normalize(u"  #Work/January-2026 "), "Work/January-2026");
        QCOMPARE(Tags::normalize(u"c++"), "c++");
        QCOMPARE(Tags::normalize(u"Cafe\u0301"), QString::fromUtf8("Café"));
        for (const auto *bad : {"", "#", "##two", "two words", "'quoted'", "*alias", "x,y", "a//b",
                                "start/", "/end", "x\ny", "..."})
            QVERIFY2(Tags::normalize(QString::fromUtf8(bad)).isEmpty(), bad);
    }

    void readOnlyFrontmatter() {
        QCOMPARE(Tags::read(u"---\ntags: one\n---\n# Not a tag"), QStringList{"one"});
        QCOMPARE(Tags::read(u"\ufeff---\r\nTags: [a, 'B', \"#C\", a,]\r\n---\r\n"),
                 QStringList({"a", "B", "C"}));
        QCOMPARE(Tags::read(u"---\n'tags': alpha, beta # note\n...\n"), QStringList({"alpha", "beta"}));
        QCOMPARE(Tags::read(u"---\ntags:\n- alpha\n- '日本語'\n---"), QStringList({"alpha", "日本語"}));
        QCOMPARE(Tags::read(u"---\nmeta:\n  tags: [nested]\ntags: top\n---\n"), QStringList{"top"});
        QVERIFY(Tags::read(u"tags: body\n---\ntags: later\n---\n").isEmpty());
        QVERIFY(Tags::read(u"# Heading\n\n#inline\n---\ntags: body\n---").isEmpty());
        QVERIFY(Tags::read(u"---\ntags: # comment\n---\ntags: ignored").isEmpty());
        QVERIFY(Tags::read(u"---\nsummary: |\n  tags: example\n---").isEmpty());
    }

    void freshAndInline() {
        const auto body = QStringLiteral("\ufeff# Note\r\n  indented body\r\n");
        const auto note = changed(body, {"#work", "WORK", "true", "2019-01-01"});
        QCOMPARE(note,
                 QStringLiteral("\ufeff---\r\ntags: [\"work\", \"true\", \"2019-01-01\"]\r\n---\r\n"
                                "# Note\r\n  indented body\r\n"));
        QCOMPARE(Tags::read(note), QStringList({"work", "true", "2019-01-01"}));
        QCOMPARE(changed(note, {}),
                 QStringLiteral("\ufeff---\r\ntags: []\r\n---\r\n# Note\r\n  indented body\r\n"));

        const QString meta = "---\ntitle: Example\nlinks:\n  - other\n";
        const QString rest = "---\n\nBody\n";
        QCOMPARE(changed(meta + rest, {"new"}), meta + "tags: [\"new\"]\n" + rest);
        const auto scalar = meta + "tags: one  # keep this\n" + rest;
        QCOMPARE(changed(scalar, {"one"}), scalar);
        QCOMPARE(changed(scalar, {"one", "two"}),
                 meta + "tags: [\"one\", \"two\"]  # keep this\n" + rest);
        QCOMPARE(changed(meta + "tags: [one, two] # note\n" + rest, {"two"}),
                 meta + "tags: [\"two\"] # note\n" + rest);
    }

    void blockCommentsAndOtherKeys() {
        const QString before = "---\ntitle: Keep me\ntags: # field\n";
        const QString items = "  - 'first'  # owned by Ada\n  # keep\n  - second\n";
        const QString after = "\nother:\n  - item\n---\ntags: body";
        auto note = changed(before + items + after, {"second", "new"});
        QCOMPARE(note, before + "  # owned by Ada\n  # keep\n  - second\n  - \"new\"\n" + after);
        QCOMPARE(Tags::read(note), QStringList({"second", "new"}));
        note = changed(note, {});
        QCOMPARE(note, "---\ntitle: Keep me\ntags: [] # field\n  # owned by Ada\n  # keep\n" + after);
        QCOMPARE(Tags::read(note), QStringList{});
    }

    void refusesAmbiguousInput() {
        for (const auto *bad :
             {"---\ntags: [one]\n", "---\ntags: [a,b\n---", "---\ntags: a\ntags: b\n---",
              "---\ntags:\n  nested: true\n---", "---\ntags: *alias\n---",
              "---\ntags: foo\n  - bar\n---", "---\nnot metadata\n---", "---\ntags: |\n  a\n---",
              "---\ntags: [a, {b: c}]\n---", "---\n  tags: abc\n---"}) {
            QString error;
            const QString input = QString::fromUtf8(bad);
            QVERIFY(Tags::read(input, &error).isEmpty());
            QVERIFY2(!error.isEmpty(), bad);
            const auto edit = Tags::edit(input, {"new"});
            QVERIFY(!edit.error.isEmpty());
            QCOMPARE(edit.length, 0);
            QVERIFY(edit.replacement.isEmpty());
        }
        QVERIFY(!Tags::edit(u"body", {"a\nb"}).error.isEmpty());
        const auto large = "---\ntitle: " + QString(Tags::HeaderBytes, 'x') + "\n---\n";
        QVERIFY(!Tags::edit(large, {"new"}).error.isEmpty());
        QVERIFY(!Tags::edit(u"body", {QString(Tags::HeaderBytes, 'a')}).error.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TagsTest)
#include "tags_test.moc"
