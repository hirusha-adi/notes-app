#include "history/Git.h"
#include <QProcess>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest>

namespace {
void write(const QString &path, const QByteArray &contents) {
    QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(contents), contents.size());
}

QByteArray read(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        QTest::qFail(qPrintable(path), __FILE__, __LINE__);
    return file.readAll();
}

QByteArray git(const QString &dir, const QStringList &args) {
    QProcess process;
    process.setWorkingDirectory(dir);
    process.start("git", args);
    process.closeWriteChannel();
    if (!process.waitForFinished(15000) || process.exitCode() != 0)
        QTest::qFail(process.readAllStandardError().constData(), __FILE__, __LINE__);
    return process.readAllStandardOutput().trimmed();
}

void okay(const Git::Result &outcome) { QVERIFY2(outcome.error.isEmpty(), qPrintable(outcome.error)); }
} // namespace

class GitTest : public QObject {
    Q_OBJECT
    QTemporaryDir home;
  private slots:
    void initTestCase() {
        if (QStandardPaths::findExecutable("git").isEmpty())
            QSKIP("Install Git to run repository tests.");
        QVERIFY(home.isValid());
        for (const auto &name : QProcessEnvironment::systemEnvironment().keys())
            if (name.startsWith("GIT_", Qt::CaseInsensitive))
                qunsetenv(name.toUtf8().constData());
        for (const auto *key : {"HOME", "USERPROFILE", "XDG_CONFIG_HOME"})
            qputenv(key, home.path().toUtf8());
        qputenv("GIT_CONFIG_NOSYSTEM", "1");
        qputenv("GIT_ALLOW_PROTOCOL", "file");
    }

    void pullFastForwardOnly() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto seed = dir.filePath("source");
        const auto remote = dir.filePath("bare origin");
        const auto root = dir.filePath("local clone");
        const auto note = root + "/note.md";
        const auto backup = root + "/_backups/private";
        git(dir.path(), {"init", "--bare", "--initial-branch=notes/team", "--template=", remote});
        write(seed + "/note.md", "initial");
        git(seed, {"init", "--initial-branch=notes/team", "--template="});
        okay(Git::initialize(seed));
        okay(Git::commit(seed, "Initial notes"));
        okay(Git::setOrigin(seed, remote));
        okay(Git::push(seed, remote));
        git(dir.path(), {"clone", "--template=", remote, root});
        write(backup, "private");
        write(seed + "/note.md", "new version");
        write(seed + "/ignored.local", "incoming");
        okay(Git::commit(seed, "remote change"));
        okay(Git::push(seed, remote));
        QVERIFY(!Git::pull(root, {}).error.isEmpty());
        QVERIFY(!Git::pull(root, remote + "-changed").error.isEmpty());
        write(note, "uncommitted");
        QVERIFY(!Git::pull(root, remote).error.isEmpty());
        git(root, {"update-index", "--assume-unchanged", "note.md"});
        QVERIFY(!Git::pull(root, remote).error.isEmpty());
        git(root, {"update-index", "--no-assume-unchanged", "note.md"});
        git(root, {"add", "note.md"});
        QVERIFY(!Git::pull(root, remote).error.isEmpty());
        QCOMPARE(git(root, {"show", ":note.md"}), "uncommitted");
        QCOMPARE(read(note), "uncommitted");
        git(root, {"restore", "--staged", "--worktree", "--", "note.md"});
        write(root + "/.git/info/exclude", "ignored.local\n");
        write(root + "/ignored.local", "local");
        QVERIFY(!Git::pull(root, remote).error.isEmpty());
        QCOMPARE(read(root + "/ignored.local"), "local");
        QCOMPARE(read(note), "initial");
        QVERIFY(QFile::remove(root + "/ignored.local"));

        const auto hook = root + "/.git/hooks/post-merge";
        write(hook, "#!/bin/sh\necho hook > hook-ran\n");
        QVERIFY(QFile::setPermissions(hook, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        git(remote, {"config", "uploadpack.packObjectsHook", "false"});
        QVERIFY(Git::pull(root, remote).error.contains("advanced"));
        git(remote, {"config", "--unset", "uploadpack.packObjectsHook"});
        const auto pulled = Git::pull(root, remote);
        okay(pulled);
        QVERIFY(pulled.workspaceChanged);
        QVERIFY(!QFileInfo::exists(root + "/hook-ran"));
        QCOMPARE(read(backup), "private");
        QCOMPARE(read(note), "new version");
        QCOMPARE(git(root, {"rev-parse", "origin/notes/team"}), git(seed, {"rev-parse", "HEAD"}));
        QCOMPARE(git(root, {"rev-parse", "HEAD"}), git(seed, {"rev-parse", "HEAD"}));
        const auto again = Git::pull(root, remote);
        okay(again);
        QVERIFY(!again.workspaceChanged);
        write(note, "mine");
        okay(Git::commit(root, "local"));
        okay(Git::pull(root, remote));
        QCOMPARE(read(note), "mine");
        write(seed + "/note.md", "theirs");
        okay(Git::commit(seed, "diverging"));
        okay(Git::push(seed, remote));
        const auto head = git(root, {"rev-parse", "HEAD"});
        QVERIFY(Git::pull(root, remote).error.contains("diverged"));
        QCOMPARE(read(note), "mine");
        QCOMPARE(git(root, {"rev-parse", "HEAD"}), head);
        QVERIFY(git(root, {"for-each-ref", "refs/vesper-incoming-*"}).isEmpty());
    }

    void neverPullTrackedBackups() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto seed = dir.filePath("seed");
        const auto remote = dir.filePath("origin.git");
        const auto root = dir.filePath("clone");
        write(seed + "/note.md", "original");
        okay(Git::initialize(seed));
        okay(Git::commit(seed, "Initial notes"));
        git(dir.path(), {"clone", "--bare", "--template=", seed, remote});
        git(dir.path(), {"clone", "--template=", remote, root});
        write(root + "/_backups/personal", "untouched");
        write(seed + "/_backups/incoming", "remote");
        git(seed, {"add", "-f", "--", "_backups/incoming"});
        git(seed,
            {"-c", "user.name=Test", "-c", "user.email=test@localhost", "commit", "-m", "backups"});
        git(seed, {"push", remote, "HEAD:refs/heads/main"});
        const auto refused = Git::pull(root, remote);
        QVERIFY(refused.error.contains("_backups"));
        QVERIFY(!refused.workspaceChanged);
        QCOMPARE(read(root + "/_backups/personal"), "untouched");
        QVERIFY(!QFileInfo::exists(root + "/_backups/incoming"));
    }

#ifdef Q_OS_UNIX
    void githubHttpsOnlyChangesTransport() {
        QTemporaryDir dir, bin;
        QVERIFY(dir.isValid() && bin.isValid());
        const auto root = dir.path();
        okay(Git::initialize(root));
        okay(Git::commit(root, "Initial notes"));
        // Record the arguments and stop before any transport could start.
        const auto shim = bin.filePath("git");
        write(shim, R"(#!/bin/sh
for arg in "$@"; do
    case "$arg" in
        push|fetch) printf '%s\n' "$@" > .git/request; exit 1 ;;
    esac
done
PATH=${PATH#*:}
exec git "$@"
)");
        QVERIFY(QFile::setPermissions(shim, QFile::ReadOwner | QFile::ExeOwner | QFile::WriteOwner));
        const auto old = qgetenv("PATH");
        auto restorePath = qScopeGuard([&] { qputenv("PATH", old); });
        qputenv("PATH", bin.path().toUtf8() + ":" + old);
        QCOMPARE(QStandardPaths::findExecutable("git"), shim);
        const auto request = root + "/.git/request";
        auto verify = [&](const QString &origin, bool https, const QString &expected) {
            okay(Git::setOrigin(root, origin));
            QVERIFY(!Git::push(root, origin, https).error.isEmpty());
            QVERIFY(read(request).split('\n').contains(expected.toUtf8()));
            QVERIFY(QFile::remove(request));
            QVERIFY(!Git::pull(root, origin, https).error.isEmpty());
            QVERIFY(read(request).split('\n').contains(expected.toUtf8()));
            QVERIFY(QFile::remove(request));
            QCOMPARE(Git::inspect(root).origin, origin);
        };
        verify("git@github.com:team/notes.git", true, "https://github.com/team/notes.git");
        verify("ssh://git@github.com/team/notes", true, "https://github.com/team/notes");
        verify("git@github.com:team/notes", false, "git@github.com:team/notes");
        verify("git@github.com.example:team/notes", true, "git@github.com.example:team/notes");
        verify("git@github.com:t/a/b", true, "git@github.com:t/a/b");
    }
#endif

    void detectPopulatedCloneWithoutWrites() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto seed = dir.filePath("original");
        const auto root = dir.filePath("local clone");
        write(seed + "/notes/Today.md", "first");
        git(seed, {"init", "--template=", "--initial-branch=notes/team"});
        git(seed, {"add", "."});
        git(seed, {"-c", "user.name=Test", "-c", "user.email=test@localhost", "commit", "-m", "first"});
        git(dir.path(), {"clone", "--template=", seed, root});
        const auto head = git(root, {"rev-parse", "HEAD"});
        const auto config = read(root + "/.git/config");
        const auto index = read(root + "/.git/index");
        const auto note = root + "/notes/Today.md";
        // A normal status refreshes the index if only the mtime changed.
        QFile file(note);
        QVERIFY(file.open(QIODevice::ReadWrite));
        QVERIFY(file.setFileTime(QDateTime::currentDateTimeUtc().addDays(-1),
                                 QFileDevice::FileModificationTime));
        file.close();
        const auto found = Git::detect(root);
        okay(found);
        QVERIFY(found.initialized);
        QVERIFY(!found.hasChanges);
        QCOMPARE(found.branch, "notes/team");
        QCOMPARE(found.origin, seed);
        QVERIFY(found.commits.isEmpty());
        QCOMPARE(read(root + "/.git/index"), index);
        QCOMPARE(read(root + "/.git/config"), config);
        QVERIFY(!QFileInfo::exists(root + "/.gitignore"));
        QVERIFY(!QFileInfo::exists(root + "/config.json"));
        QVERIFY(!Git::detect(root + "/notes").initialized);

        okay(Git::commitAutomatic(root, "idle"));
        QCOMPARE(git(root, {"rev-parse", "HEAD"}), head);
        QVERIFY(!QFileInfo::exists(root + "/.gitignore"));
        write(root + "/draft.md", "new");
        QVERIFY(Git::detect(root).hasChanges);
        QVERIFY(QFile::remove(root + "/draft.md"));
        write(note, "staged version");
        git(root, {"add", "--", "notes/Today.md"});
        write(note, "draft after staging");
        const auto staged = read(root + "/.git/index");
        const auto changed = Git::detect(root);
        okay(changed);
        QVERIFY(changed.initialized);
        QVERIFY(changed.hasChanges);
        const auto refused = Git::commitAutomatic(root, "automatic");
        QVERIFY(refused.error.contains("Commit changes"));
        QCOMPARE(read(root + "/.git/index"), staged);
        QCOMPARE(git(root, {"show", ":notes/Today.md"}), "staged version");
        QCOMPARE(read(note), "draft after staging");
        QCOMPARE(git(root, {"rev-parse", "HEAD"}), head);
        QVERIFY(!QFileInfo::exists(root + "/.gitignore"));

        okay(Git::commit(root, "explicit commit"));
        QCOMPARE(git(root, {"show", "HEAD:notes/Today.md"}), "draft after staging");
        QCOMPARE(git(root, {"rev-parse", "HEAD^"}), head);
        QCOMPARE(git(root, {"symbolic-ref", "--short", "HEAD"}), "notes/team");
        QCOMPARE(git(seed, {"rev-parse", "HEAD"}), head);
        QVERIFY(!Git::detect(root).hasChanges);
    }

    void detectEmptyClone() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto remote = dir.filePath("empty.git");
        const auto root = dir.filePath("empty clone");
        git(dir.path(), {"init", "--bare", "--template=", "--initial-branch=notes", remote});
        git(dir.path(), {"clone", "--template=", remote, root});
        const auto branch = QString::fromUtf8(git(root, {"symbolic-ref", "--short", "HEAD"}));
        const bool index = QFileInfo::exists(root + "/.git/index");
        const auto found = Git::detect(root);
        okay(found);
        QVERIFY(found.initialized);
        QVERIFY(!found.hasChanges);
        QCOMPARE(found.origin, remote);
        QCOMPARE(found.branch, branch);
        QCOMPARE(QFileInfo::exists(root + "/.git/index"), index);
        okay(Git::commitAutomatic(root, "idle"));
        QVERIFY(Git::inspect(root).commits.isEmpty());
        QVERIFY(!QFileInfo::exists(root + "/.gitignore"));
        write(root + "/First.md", "first note");
        QVERIFY(Git::detect(root).hasChanges);
        okay(Git::commitAutomatic(root, "first edit"));
        const auto history = Git::inspect(root);
        okay(history);
        QCOMPARE(history.commits.size(), 1);
        QCOMPARE(history.commits.first().subject, "first edit");
        QCOMPARE(history.branch, branch);
        QCOMPARE(history.origin, remote);
        QCOMPARE(git(root, {"show", "HEAD:First.md"}), "first note");
        QVERIFY(git(remote, {"branch", "--list"}).isEmpty());
    }

    void refreshTrackingAfterApprovedPush() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto seed = dir.filePath("source");
        const auto remote = dir.filePath("origin.git");
        const auto root = dir.filePath("clone");
        write(seed + "/Note.md", "first");
        git(seed, {"init", "--template=", "--initial-branch=notes/team"});
        git(seed, {"add", "."});
        git(seed, {"-c", "user.name=Test", "-c", "user.email=test@localhost", "commit", "-m", "first"});
        git(dir.path(), {"clone", "--bare", "--template=", seed, remote});
        git(dir.path(), {"clone", "--template=", remote, root});
        const auto base = git(root, {"rev-parse", "HEAD"});
        write(root + "/Note.md", "second");
        okay(Git::commitAutomatic(root, "second"));
        const auto tip = git(root, {"rev-parse", "HEAD"});
        QVERIFY(tip != base);
        QCOMPARE(git(root, {"rev-parse", "@{upstream}"}), base);
        QVERIFY(!Git::push(root, dir.filePath("unapproved.git")).error.isEmpty());
        QCOMPARE(git(root, {"rev-parse", "@{upstream}"}), base);
        okay(Git::push(root, remote));
        QCOMPARE(git(remote, {"rev-parse", "refs/heads/notes/team"}), tip);
        QCOMPARE(git(root, {"rev-parse", "@{upstream}"}), tip);

        // A manually managed remote may have no fetch mapping. Leave its
        // local tracking refs alone even after a successful push.
        git(root, {"config", "--unset-all", "remote.origin.fetch"});
        write(root + "/Note.md", "third");
        okay(Git::commitAutomatic(root, "third"));
        okay(Git::push(root, remote));
        QCOMPARE(git(root, {"rev-parse", "refs/remotes/origin/notes/team"}), tip);
        QCOMPARE(git(remote, {"rev-parse", "refs/heads/notes/team"}), git(root, {"rev-parse", "HEAD"}));
    }

    void snapshot() {
        QTemporaryDir dir;
        const auto root = dir.path();
        QVERIFY(dir.isValid());
        write(root + "/.gitignore", "*.tmp\r\nsecret");
        write(root + "/_backups/old.md", "do not track");
        write(root + "/_Backups/new.md", "do not track");
        write(root + "/folders/_backups/live.md", "nested, regular folder");
        write(root + "/secret", "sensitive");
        write(root + "/scratch.tmp", "scratch");
        write(root + "/Read me.md", "hello");
        QVERIFY(!Git::inspect(root).initialized);
        okay(Git::initialize(root));
        QVERIFY(Git::inspect(root).commits.isEmpty());
        QVERIFY(git(root, {"ls-files"}).isEmpty());
        QCOMPARE(read(root + "/.gitignore"), "*.tmp\r\nsecret\r\n/_backups/\r\n");
        okay(Git::commit(root, "Initial notes"));
        const auto initial = Git::inspect(root);
        okay(initial);
        QVERIFY(initial.initialized);
        QCOMPARE(initial.branch, "main");
        QCOMPARE(initial.commits.size(), 1);
        QVERIFY(initial.commits.first().created.isValid());
        QCOMPARE(read(root + "/.gitignore"), "*.tmp\r\nsecret\r\n/_backups/\r\n");
        QCOMPARE(git(root, {"ls-files"}), ".gitignore\nRead me.md\nfolders/_backups/live.md");
        QCOMPARE(git(root, {"log", "-1", "--format=%an <%ae>"}), "Vesper <vesper@localhost>");
        okay(Git::commit(root, "unchanged"));
        QCOMPARE(Git::inspect(root).commits.size(), 1);
        write(root + "/Read me.md", "world");
        write(root + "/_images/hash-img.png", QByteArray("ab\0cd", 5));
        okay(Git::commit(root, "Révision #2"));
        const auto latest = Git::inspect(root, 1);
        QCOMPARE(latest.commits.size(), 1);
        QCOMPARE(latest.commits.first().subject, "Révision #2");
        const auto previous = Git::inspect(root, 1, 1);
        QCOMPARE(previous.commits.size(), 1);
        QCOMPARE(previous.commits.first().id, initial.commits.first().id);
        QVERIFY(Git::inspect(root, 1, 2).commits.isEmpty());
        QCOMPARE(Git::inspect(root).commits.size(), 2);
        QVERIFY(Git::inspect(root, 0).commits.isEmpty());
        QVERIFY(!Git::commit(root, "  ").error.isEmpty());
    }

    void isolateRepository() {
        QTemporaryDir parent;
        QVERIFY(parent.isValid());
        const auto root = parent.filePath("child");
        write(root + "/note.md", "child version");
        okay(Git::initialize(parent.path()));
        okay(Git::commit(parent.path(), "Initial notes"));
        const auto ancestor = git(parent.path(), {"rev-parse", "HEAD"});
        write(root + "/note.md", "child update");
        QVERIFY(!Git::inspect(root).initialized);
        QVERIFY(!Git::commit(root, "must not change parent").error.isEmpty());
        qputenv("GIT_DIR", parent.filePath(".git").toUtf8());
        qputenv("GIT_WORK_TREE", parent.path().toUtf8());
        const auto plain = Git::detect(root);
        const auto initialized = Git::initialize(root);
        qunsetenv("GIT_DIR");
        qunsetenv("GIT_WORK_TREE");
        okay(plain);
        QVERIFY(!plain.initialized);
        okay(initialized);
        okay(Git::commit(root, "Initial child notes"));
        QCOMPARE(git(parent.path(), {"rev-parse", "HEAD"}), ancestor);
        QCOMPARE(git(root, {"show", "HEAD:note.md"}), "child update");
        QVERIFY(!Git::commit(parent.path(), "avoid embedded repo").error.isEmpty());
        QTemporaryDir linked;
        QVERIFY(linked.isValid());
        write(linked.filePath(".git"), "gitdir: " + root.toUtf8() + "/.git\n");
        QVERIFY(!Git::initialize(linked.path()).error.isEmpty());
    }

    void ignorePreviouslyTrackedBackups() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto root = dir.path();
        okay(Git::initialize(root));
        okay(Git::commit(root, "Initial notes"));
        const auto file = root + "/_backups/legacy.md";
        write(file, "historical copy");
        git(root, {"add", "-f", "--", "_backups/legacy.md"});
        git(root, {"-c", "user.name=Test", "-c", "user.email=test@localhost", "commit", "-m", "legacy"});
        const auto legacy = Git::inspect(root).commits.first().id;
        okay(Git::commit(root, "remove backups from index"));
        QCOMPARE(git(root, {"ls-files"}), ".gitignore");
        QCOMPARE(read(file), "historical copy");
        write(file, "current copy");
        okay(Git::restore(root, legacy));
        QCOMPARE(read(file), "current copy");
        QCOMPARE(git(root, {"ls-files"}), ".gitignore");
        QTemporaryDir remote;
        QVERIFY(remote.isValid());
        git(remote.path(), {"init", "--bare", "--template=", "."});
        okay(Git::setOrigin(root, remote.path()));
        QVERIFY(Git::push(root, remote.path()).error.contains("_backups"));
        QVERIFY(git(remote.path(), {"branch", "--list"}).isEmpty());
    }

    void recoverWithoutRewinding() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto root = dir.path();
        write(root + "/.gitignore", "*.local\n");
        write(root + "/note.md", "older");
        write(root + "/folder/gone.md", "deleted later");
        okay(Git::initialize(root));
        okay(Git::commit(root, "Initial notes"));
        const auto older = Git::inspect(root).commits.first().id;
        write(root + "/note.md", "newer");
        QVERIFY(QFile::remove(root + "/folder/gone.md"));
        okay(Git::commit(root, "second"));
        write(root + "/note.md", "in progress");
        write(root + "/extra.md", "new file");
        write(root + "/private.local", "leave alone");
        write(root + "/_backups/copy.md", "leave here");
        QVERIFY(!Git::restore(root, "HEAD~1").error.isEmpty());
        const auto restored = Git::restore(root, older);
        okay(restored);
        QVERIFY(restored.workspaceChanged);
        QCOMPARE(read(root + "/note.md"), "older");
        QCOMPARE(read(root + "/folder/gone.md"), "deleted later");
        QVERIFY(!QFileInfo::exists(root + "/extra.md"));
        QCOMPARE(read(root + "/private.local"), "leave alone");
        QCOMPARE(read(root + "/_backups/copy.md"), "leave here");
        QCOMPARE(git(root, {"status", "--porcelain"}), "");
        const auto commits = Git::inspect(root).commits;
        QCOMPARE(commits.size(), 4);
        QCOMPARE(commits[3].id, older);
        QCOMPARE(commits[2].subject, "second");
        QVERIFY(commits[1].subject.startsWith("Safety"));
        okay(Git::restore(root, commits[1].id));
        QCOMPARE(read(root + "/note.md"), "in progress");
        QCOMPARE(read(root + "/extra.md"), "new file");
    }

    void refuseIgnoredCollision() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto root = dir.path();
        write(root + "/local.md", "older");
        okay(Git::initialize(root));
        okay(Git::commit(root, "Initial notes"));
        const auto older = Git::inspect(root).commits.first().id;
        QVERIFY(QFile::remove(root + "/local.md"));
        write(root + "/.gitignore", "local.md\n");
        okay(Git::commit(root, "make local"));
        write(root + "/local.md", "private");
        const auto refused = Git::restore(root, older);
        QVERIFY(!refused.error.isEmpty());
        QVERIFY(!refused.workspaceChanged);
        QCOMPARE(read(root + "/local.md"), "private");
    }

    void disableCommandsAndHooks() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto root = dir.path();
        okay(Git::initialize(root));
        okay(Git::commit(root, "Initial notes"));
        const auto hook = root + "/.git/hooks/pre-commit";
        write(hook, "#!/bin/sh\necho ran > hook.marker\nexit 1\n");
        QVERIFY(QFile::setPermissions(hook, QFile::ReadOwner | QFile::ExeOwner | QFile::WriteOwner));
        write(root + "/a.md", "commit");
        okay(Git::commit(root, "hooks disabled"));
        QVERIFY(!QFileInfo::exists(root + "/hook.marker"));
        write(root + "/.gitattributes", "*.md filter=unsafe\n");
        git(root, {"config", "filter.unsafe.clean", "echo running > filter.marker"});
        write(root + "/a.md", "blocked");
        QVERIFY(!Git::commit(root, "reject repository shell commands").error.isEmpty());
        QVERIFY(!QFileInfo::exists(root + "/filter.marker"));
    }

    void approvedPushOnly() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto remote = dir.filePath("Local remote.git");
        git(dir.path(), {"init", "--bare", "--initial-branch=main", "--template=", remote});
        QVERIFY(!Git::initialize(remote).error.isEmpty());
        QVERIFY(!QFileInfo::exists(remote + "/.git"));
        const auto root = dir.filePath("first");
        write(root + "/note.md", "first");
        okay(Git::initialize(root));
        okay(Git::commit(root, "Initial notes"));
        for (const auto *url : {"-f", "ext::false", "https://token@localhost/private",
                                "ssh://name:pass@localhost/path", "relative/repo", "x\nx"})
            QVERIFY(!Git::setOrigin(root, url).error.isEmpty());
        okay(Git::setOrigin(root, remote));
        QCOMPARE(Git::inspect(root).origin, remote);
        QVERIFY(!Git::push(root, dir.filePath("unexpected")).error.isEmpty());
        write(remote + "/hooks/pre-receive", "#!/bin/sh\nexit 1\n");
        QVERIFY(Git::push(root, remote).error.contains("hooks"));
        QVERIFY(QFile::remove(remote + "/hooks/pre-receive"));
        QVERIFY(git(remote, {"branch", "--list"}).isEmpty());
        okay(Git::push(root, remote));
        QCOMPARE(git(remote, {"show", "main:note.md"}), "first");
        write(root + "/note.md", "next");
        okay(Git::commit(root, "advance"));
        git(root, {"config", "remote.origin.pushurl", dir.filePath("other.git")});
        QVERIFY(!Git::push(root, remote).error.isEmpty());
        git(root, {"config", "--unset", "remote.origin.pushurl"});
        okay(Git::push(root, remote));
        QCOMPARE(git(remote, {"show", "main:note.md"}), "next");
        const auto other = dir.filePath("second");
        write(other + "/note.md", "unrelated");
        okay(Git::initialize(other));
        okay(Git::commit(other, "Initial notes"));
        okay(Git::setOrigin(other, remote));
        QVERIFY(!Git::push(other, remote).error.isEmpty());
        QCOMPARE(git(remote, {"show", "main:note.md"}), "next");
        okay(Git::setOrigin(root, ""));
        QVERIFY(Git::inspect(root).origin.isEmpty());
        QVERIFY(!Git::push(root).error.isEmpty());
    }
};
QTEST_GUILESS_MAIN(GitTest)
#include "git_test.moc"
