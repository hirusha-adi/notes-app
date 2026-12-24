#include "Git.h"
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScopeGuard>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QUrl>
#include <QUuid>

namespace Git {
namespace {
const QString excludeBackups = ":(exclude,top,literal,icase)_backups";

struct Failure {
    QString message;
};

enum class Snapshot { Manual, Automatic, Restore };

bool linked(const QFileInfo &info) { return info.isSymLink() || info.isJunction(); }

bool bareLayout(const QString &path) {
    return QFileInfo::exists(path + "/HEAD") && QFileInfo(path + "/objects").isDir() &&
           QFileInfo(path + "/refs").isDir();
}

bool validOrigin(const QString &value) {
    if (value.isEmpty() || value.startsWith('-') ||
        value.contains(QRegularExpression("[\\x00-\\x1f\\x7f]")))
        return false;
    if (QDir::isAbsolutePath(value))
        return !value.startsWith(':');
    // Git's user@host:path syntax. Never pass helper paths, embedded passwords
    // or shell options from a repository to the transport.
    static const QRegularExpression scp(R"(^(?:[\w.]+[\w.-]*@)?[a-zA-Z0-9][\w.-]*:[\w./~-][\w./+~-]*$)");
    if (scp.match(value).hasMatch() && !value.contains("://"))
        return true;
    const QUrl url(value, QUrl::StrictMode);
    if (!url.isValid() || !url.password().isEmpty() || url.hasQuery() || url.hasFragment())
        return false;
    if (url.isLocalFile())
        return url.host().isEmpty() && QDir::isAbsolutePath(url.toLocalFile());
    return (url.scheme() == "https" || url.scheme() == "ssh") && !url.host().isEmpty() &&
           !url.path().isEmpty() && !url.host().startsWith('-') &&
           (url.userName().isEmpty() ||
            (url.scheme() == "ssh" &&
             QRegularExpression(R"(^[\w.][\w.-]*$)").match(url.userName()).hasMatch()));
}

class Repository {
  public:
    explicit Repository(const QString &path)
        : root(QFileInfo(path).canonicalFilePath()), dot(root + "/.git"),
          git(QStandardPaths::findExecutable("git")) {
        if (path.isEmpty() || root.isEmpty() || !QFileInfo(root).isDir() || QDir(root).isRoot())
            throw Failure{"Select a workspace folder before using Git."};
        if (bareLayout(root))
            throw Failure{"A bare repository cannot be used as a workspace."};
        for (const auto &part : root.split('/'))
            if (!part.compare(".git", Qt::CaseInsensitive) ||
                !part.compare("_backups", Qt::CaseInsensitive))
                throw Failure{"Git cannot manage a backup folder or repository metadata."};
        if (git.isEmpty())
            throw Failure{"Install Git and add it to PATH to enable version history."};
        if (!hooks.isValid())
            throw Failure{"Git needs a writable temporary directory."};
        for (const auto &name : environment.keys())
            if (name.startsWith("GIT_", Qt::CaseInsensitive))
                environment.remove(name);
        environment.insert("GIT_TERMINAL_PROMPT", "0");
        // Background status checks must not refresh or lock a clone's index.
        // Git still takes the required locks on explicit writes.
        environment.insert("GIT_OPTIONAL_LOCKS", "0");
        environment.insert("GIT_ASKPASS", "");
        environment.insert("GCM_INTERACTIVE", "Never");
        environment.insert("SSH_ASKPASS_REQUIRE", "never");
        environment.insert("GIT_SSH_COMMAND", "ssh -o BatchMode=yes -o StrictHostKeyChecking=yes");
        environment.insert("GIT_ALLOW_PROTOCOL", ""); // No lazy fetches during local operations.
        environment.insert("GIT_NO_REPLACE_OBJECTS", "1");
        environment.insert("GIT_LFS_SKIP_SMUDGE", "1");
        environment.insert("LC_ALL", "C");
        options = {"--git-dir=" + dot,
                   "--work-tree=" + root,
                   "-c",
                   "core.hooksPath=" + hooks.path(),
                   "-c",
                   "core.fsmonitor=false",
                   "-c",
                   "gc.auto=0",
                   // Keep Git's per-thread compression windows from growing
                   // with the CPU count when syncing many large notes.
                   "-c",
                   "pack.threads=1",
                   "-c",
                   "pack.windowMemory=32m",
                   "-c",
                   "pack.deltaCacheSize=32m",
                   "-c",
                   "maintenance.auto=false",
                   "-c",
                   "credential.interactive=false",
                   "-c",
                   "http.followRedirects=false",
                   "-c",
                   "submodule.recurse=false",
                   "-c",
                   "push.gpgSign=false",
                   "-c",
                   "commit.gpgSign=false"};
        for (const auto &name : {"", "/HEAD", "/config", "/index", "/objects", "/refs", "/logs",
                                 "/refs/heads", "/packed-refs", "/info", "/objects/info"})
            if (linked(QFileInfo(dot + name)))
                throw Failure{"Linked Git metadata is not supported."};
        if (!QFileInfo::exists(dot))
            return;
        if (!QFileInfo(dot).isDir() || QFileInfo::exists(dot + "/commondir") ||
            QFileInfo::exists(dot + "/objects/info/alternates"))
            throw Failure{"Use a standalone Git repository in the workspace root."};
        checkConfig(dot);
        bool missing = false;
        if (run({"config", "--local", "--bool", "--get", "core.bare"}, &missing).trimmed() == "true")
            throw Failure{"A bare repository cannot be used as a workspace."};
        initialized = true;
    }

    // Always specify both paths, even for init. The process must never discover
    // an enclosing repository or inherit another Git client's staging area.
    QByteArray run(const QStringList &args, bool *noMatch = nullptr) const {
        QProcess process;
        process.setWorkingDirectory(root);
        process.setStandardInputFile(QProcess::nullDevice());
        process.setProcessEnvironment(environment);
        process.start(git, options + args);
        if (!process.waitForStarted(10000))
            throw Failure{"Git could not start. Check the installation and PATH."};
        if (!process.waitForFinished(args.first() == "push" || args.first() == "fetch" ? 120000
                                                                                       : 300000)) {
            process.kill();
            process.waitForFinished();
            throw Failure{"Git timed out. Check the repository and try again."};
        }
        const int code = process.exitCode();
        if (noMatch)
            *noMatch = code == 1;
        if (process.exitStatus() != QProcess::NormalExit || (code != 0 && !(noMatch && code == 1))) {
            // Git's diagnostic stream can include remote URLs and secrets.
            const auto diagnostics = process.readAllStandardError();
            if (args.first() == "push") {
                if (process.readAllStandardOutput().contains("[rejected]"))
                    throw Failure{"Push refused. Reconcile remote changes in Git before pushing again."};
                throw Failure{"Push failed. Check the destination, connection and Git credentials."};
            }
            if (args.first() == "fetch")
                throw Failure{"Fetch failed. Check the remote branch, connection and Git credentials."};
            if (diagnostics.contains("index.lock"))
                throw Failure{"The Git index is locked. Finish other Git operations and try again."};
            throw Failure{
                QString("Git %1 failed. Check the repository and its permissions.").arg(args.first())};
        }
        return process.readAllStandardOutput();
    }

    void checkConfig(const QString &metadata) const {
        // Read keys without following includes. In particular, checkout filters
        // and credential helpers can be commands embedded in .git/config.
        const auto keys = run(
            {"config", "--file", metadata + "/config", "--no-includes", "-z", "--name-only", "--list"});
        static const QRegularExpression unsafe(
            R"(^(include|filter\.|credential\.|url\.|http\.|protocol\.|diff\.|merge\..*\.driver|)"
            R"(uploadpack\.|fetch\.bundleuri|branch\..*\.mergeoptions|merge\.verifysignatures|)"
            R"(extensions\.(worktreeconfig|partialclone)|core\.(worktree|askpass|gitproxy|sshcommand|)"
            R"(sparsecheckout|alternaterefscommand)|remote\..*\.(proxy|uploadpack|receivepack|mirror|vcs|)"
            R"(promisor)|push\.pushoption|gpg\.))");
        for (const auto &key : keys.split('\0'))
            if (unsafe.match(QString::fromUtf8(key).toLower()).hasMatch() ||
                (metadata != dot && (key == "core.hookspath" || key.startsWith("receive."))))
                throw Failure{"This repository uses advanced Git settings. Review .git/config before "
                              "using Vesper history."};
    }

    void checkLocalDestination(const QString &origin) const {
        const auto path = QDir::isAbsolutePath(origin) ? origin : QUrl(origin).toLocalFile();
        if (path.isEmpty())
            return;
        if (!bareLayout(path) || QFileInfo::exists(path + "/commondir") ||
            QFileInfo::exists(path + "/objects/info/alternates"))
            throw Failure{"Choose a standalone bare repository for local transfers."};
        for (const auto name : {"", "/config", "/HEAD", "/objects", "/objects/info", "/refs"})
            if (linked(QFileInfo(path + name)))
                throw Failure{"Linked Git metadata is not supported."};
        // A file transport runs receive-pack on this computer. It discards
        // the sender's hook settings. Never run or bypass receiver hooks.
        checkConfig(path);
        QDir hooksDir(path + "/hooks");
        if (linked(QFileInfo(hooksDir.path())))
            throw Failure{"Local repositories must not use linked hooks."};
        for (const auto &name : hooksDir.entryList(QDir::Files | QDir::Hidden | QDir::System))
            if (!name.endsWith(".sample"))
                throw Failure{"The local remote uses custom hooks. Use Git instead."};
    }

    QString branch() const {
        if (!initialized)
            throw Failure{"Initialize Git for this workspace first."};
        bool detached = false;
        const auto ref =
            QString::fromUtf8(run({"symbolic-ref", "--quiet", "HEAD"}, &detached)).trimmed();
        if (detached || !ref.startsWith("refs/heads/"))
            throw Failure{"Switch to a local Git branch before using workspace history."};
        return ref.mid(11);
    }

    QByteArray head() const {
        bool unborn = false;
        return run({"rev-parse", "--verify", "--quiet", "HEAD"}, &unborn).trimmed();
    }

    QString config(const QString &key, bool local = false) const {
        bool missing = false;
        QStringList args{"config"};
        if (local)
            args.append("--local");
        return QString::fromUtf8(run(args + QStringList{"--get", key}, &missing)).trimmed();
    }

    void describe(Result &result) const {
        result.branch = branch();
        const auto origin = config("remote.origin.url", true);
        if (validOrigin(origin))
            result.origin = origin;
        result.initialized = true;
    }

    bool hasChanges() const {
        return !run({"status", "--porcelain=v1", "-z", "--untracked-files=normal",
                     "--ignore-submodules=dirty", "--no-renames", "--"})
                    .isEmpty();
    }

    bool hasStagedChanges() const {
        bool changed = false;
        run({"diff", "--cached", "--quiet", "--no-ext-diff", "--no-textconv", "--"}, &changed);
        return changed;
    }

    void checkWorkspace() const {
        branch();
        for (const auto &name : {"MERGE_HEAD", "CHERRY_PICK_HEAD", "REVERT_HEAD", "rebase-apply",
                                 "rebase-merge", "sequencer", "BISECT_START", "index.lock"})
            if (QFileInfo::exists(dot + "/" + name))
                throw Failure{"Finish the current Git operation first."};
        // A trailing slash in --others denotes an embedded repository. Git
        // records these as gitlinks, which cannot recover the actual notes.
        const auto entries = run(
            {"ls-files", "--stage", "--others", "--exclude-standard", "-z", "--", ".", excludeBackups});
        QSet<QByteArray> checked;
        for (const auto &entry : entries.split('\0')) {
            const auto separator = entry.indexOf('\t');
            const bool tracked = (separator == 49 || separator == 73) && entry[6] == ' ';
            if (tracked && entry[separator - 1] != '0')
                throw Failure{"Resolve Git conflicts before saving a snapshot."};
            const auto path = tracked ? entry.mid(separator + 1) : entry;
            if (path.endsWith('/') || (tracked && entry.startsWith("160000 ")))
                throw Failure{"Move or ignore nested Git repositories before saving a snapshot."};
            // An existing tracked folder can have acquired its own repository
            // since our last commit. Git does not flag that as a new gitlink.
            for (auto end = path.lastIndexOf('/'); end > 0; end = path.lastIndexOf('/', end - 1)) {
                const auto parent = path.left(end);
                if (checked.contains(parent))
                    break;
                checked.insert(parent);
                const QString folder = root + "/" + QString::fromUtf8(parent);
                const QFileInfo metadata(folder + "/.git");
                if (linked(QFileInfo(folder)) || metadata.exists() || linked(metadata) ||
                    bareLayout(folder))
                    throw Failure{"Move or ignore nested Git repositories before saving a snapshot."};
            }
        }
    }

    void ensureBackupIgnore() const {
        const QString path = root + "/.gitignore";
        const QFileInfo info(path);
        if (linked(info) || (info.exists() && !info.isFile()))
            throw Failure{"The workspace .gitignore must be a regular file."};
        QByteArray existing;
        if (info.exists()) {
            QFile input(path);
            if (!input.open(QIODevice::ReadOnly))
                throw Failure{"Could not read .gitignore."};
            existing = input.readAll();
            if (input.error() != QFile::NoError || existing.contains('\0'))
                throw Failure{"Could not read .gitignore as text."};
        }
        if (!QByteArray(existing).replace("\r\n", "\n").split('\n').contains("/_backups/")) {
            const QByteArray newline = existing.contains("\r\n") ? "\r\n" : "\n";
            if (!existing.isEmpty() && !existing.endsWith('\n'))
                existing += newline;
            existing += "/_backups/" + newline;
            QSaveFile file(path);
            if (!file.open(QIODevice::WriteOnly) || file.write(existing) != existing.size() ||
                !file.commit())
                throw Failure{"Could not add /_backups/ to .gitignore."};
        }
    }

    void protectBackups() const {
        ensureBackupIgnore();
        run({"add", "--force", "--", ".gitignore"});
        run({"rm", "--cached", "--quiet", "--ignore-unmatch", "-r", "-f", "--",
             ":(icase,top,literal)_backups"});
    }

    bool snapshot(const QString &subject, Snapshot kind = Snapshot::Manual) {
        checkWorkspace();
        if (kind == Snapshot::Automatic) {
            // Preserve an external Git client's staging area, including any
            // partially staged files. Check before even staging .gitignore.
            if (hasStagedChanges())
                throw Failure{"Git has staged changes. Finish your commit in Git or use Commit changes "
                              "to include all workspace changes."};
            // Leave a clean or empty clone untouched until its first edit.
            if (!hasChanges())
                return false;
        }
        protectBackups();
        // Restoring stages a specific tree. A second add-all could expose
        // previously ignored files if the historical .gitignore was different.
        if (kind != Snapshot::Restore) {
            // A literal exclusion naming an ignored directory makes git add
            // fail when that directory exists. Use anchored glob exclusions.
            run({"add", "--all", "--", ".", ":(exclude,top,glob,icase)[_]backups",
                 ":(exclude,top,glob,icase)[_]backups/**"});
            if (!hasStagedChanges())
                return false;
        }
        if (config("user.name").isEmpty())
            options += {"-c", "user.name=Vesper"};
        if (config("user.email").isEmpty())
            options += {"-c", "user.email=vesper@localhost"};
        run({"commit", "--quiet", "--no-verify", "--no-gpg-sign", "--no-status", "--allow-empty",
             "--message", subject});
        return true;
    }

    const QString root, dot, git;
    QTemporaryDir hooks;
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    QStringList options;
    bool initialized = false;
};

template <class F> Result execute(const QString &path, F action) {
    Result result;
    try {
        Repository repo(path);
        action(repo, result);
    } catch (const Failure &failure) {
        result.error = failure.message;
    }
    return result;
}
} // namespace

Result detect(const QString &root) {
    // Avoid starting Git or walking into a parent repository for plain folders.
    if (root.isEmpty() || !QFileInfo::exists(QDir(root).filePath(".git")))
        return {};
    return execute(root, [](Repository &repo, Result &result) {
        if (!repo.initialized)
            return;
        result.hasChanges = repo.hasChanges();
        repo.describe(result);
    });
}

Result inspect(const QString &root, int limit, int skip) {
    return execute(root, [limit, skip](Repository &repo, Result &result) {
        if (!repo.initialized)
            return;
        repo.describe(result);
        if (limit <= 0 || repo.head().isEmpty())
            return;
        const auto log = repo.run({"log", "-z", "--format=%H%x00%ct%x00%s", "-n", QString::number(limit),
                                   "--skip=" + QString::number(qMax(0, skip))});
        const auto fields = log.split('\0');
        for (qsizetype i = 0; i + 2 < fields.size(); i += 3)
            result.commits.append({QString::fromLatin1(fields[i]),
                                   QDateTime::fromSecsSinceEpoch(fields[i + 1].toLongLong()),
                                   QString::fromUtf8(fields[i + 2])});
    });
}

Result initialize(const QString &root) {
    return execute(root, [](Repository &repo, Result &result) {
        if (!repo.initialized) {
            repo.run({"init", "--quiet", "--initial-branch=main", "--template=" + repo.hooks.path()});
            repo.initialized = true;
            // Protect local recovery data from the outset. Staging the user's
            // files is a separate, explicit commit or push operation.
            repo.ensureBackupIgnore();
        }
        repo.describe(result);
        result.message = "Git is ready.";
    });
}

namespace {
Result save(const QString &root, const QString &subject, Snapshot kind) {
    return execute(root, [&](Repository &repo, Result &result) {
        if (subject.trimmed().isEmpty() || subject.contains(QChar::Null))
            throw Failure{"Enter a commit message."};
        result.message =
            repo.snapshot(subject.trimmed(), kind) ? "Workspace committed." : "No changes to commit.";
    });
}
} // namespace

Result commit(const QString &root, const QString &subject) {
    return save(root, subject, Snapshot::Manual);
}

Result commitAutomatic(const QString &root, const QString &subject) {
    return save(root, subject, Snapshot::Automatic);
}

namespace {
QSet<QString> tree(const Repository &repo, const QString &id, bool pulling) {
    QSet<QString> result;
    const auto files = repo.run({"ls-tree", "-rz", id, "--"});
    for (const auto &entry : files.split('\0')) {
        if (entry.isEmpty())
            continue;
        const auto raw = entry.mid(entry.indexOf('\t') + 1);
        const auto name = QString::fromUtf8(raw);
        if (!name.section('/', 0, 0).compare("_backups", Qt::CaseInsensitive)) {
            if (pulling)
                throw Failure{"Pull cannot change the protected _backups folder."};
            continue;
        }
        if (!(entry.startsWith("100644 ") || entry.startsWith("100755 ")) || name.toUtf8() != raw ||
            name.contains('\\') || !QDir::isRelativePath(name) || QDir::cleanPath(name) != name ||
            name.startsWith("../") || name.split('/').contains(".git", Qt::CaseInsensitive))
            throw Failure{"The selected history contains links, submodules or unsupported paths."};
        result.insert(name);
    }
    return result;
}

void checkRestore(const Repository &repo, const QString &id, bool pulling = false) {
    const auto current = repo.head().isEmpty() ? QSet<QString>() : tree(repo, "HEAD", pulling);
    const auto target = tree(repo, id, pulling);
    for (const auto &path : target) {
        // Avoid Git's normal checkout behavior of silently overwriting ignored
        // files. Refuse file/directory conflicts and links in parent paths too.
        QString prefix = repo.root;
        const auto parts = path.split('/');
        for (qsizetype i = 0; i < parts.size(); ++i) {
            prefix += "/" + parts[i];
            QFileInfo info(prefix);
            const bool leaf = i + 1 == parts.size();
            if (linked(info) || (!leaf && (QFileInfo::exists(prefix + "/.git") || bareLayout(prefix))) ||
                (info.exists() && (leaf ? !current.contains(path) || !info.isFile() : !info.isDir())))
                throw Failure{"This operation would overwrite an ignored file, link or directory. Move "
                              "it aside first."};
            if (!info.exists())
                break;
        }
    }
}
} // namespace

Result restore(const QString &root, const QString &id) {
    return execute(root, [&](Repository &repo, Result &result) {
        repo.branch();
        static const QRegularExpression objectId("\\A(?:[a-f0-9]{40}|[a-f0-9]{64})\\z");
        if (!objectId.match(id).hasMatch())
            throw Failure{"Select a commit from this workspace's history."};
        bool unrelated = false;
        repo.run({"merge-base", "--is-ancestor", id, "HEAD"}, &unrelated);
        if (unrelated)
            throw Failure{"The selected commit is outside the current branch's history."};
        repo.snapshot("Safety snapshot before restoring " + id.left(10));
        checkRestore(repo, id);
        result.workspaceChanged = true;
        repo.run({"restore", "--source=" + id, "--staged", "--worktree", "--", ".", excludeBackups});
        repo.snapshot("Restore workspace to " + id.left(10), Snapshot::Restore);
        result.message = "Workspace restored in a new commit. Previous versions remain in history.";
    });
}

Result setOrigin(const QString &root, const QString &url) {
    return execute(root, [&](Repository &repo, Result &result) {
        repo.branch();
        const auto value = url.trimmed();
        if (value.isEmpty()) {
            if (!repo.config("remote.origin.url", true).isEmpty())
                repo.run({"config", "--local", "--unset-all", "remote.origin.url"});
            result.message = "Push destination cleared.";
            return;
        }
        if (!validOrigin(value))
            throw Failure{
                "Enter an HTTPS or SSH repository URL without secrets, or an absolute local path."};
        repo.run({"config", "--local", "--replace-all", "remote.origin.url", value});
        result.origin = value;
        result.message = "Push destination saved.";
    });
}

namespace {
// Container builds can authenticate GitHub with an HTTPS credential helper.
// Keep the saved origin for consent, validation and remote-tracking refs.
QString transferUrl(const Repository &repo, const QString &origin, bool githubHttps) {
    if (!githubHttps)
        return origin;
    static const QRegularExpression github(
        R"(\A(?:git@github\.com:|ssh://git@github\.com/)([a-zA-Z0-9][a-zA-Z0-9-]*/[a-zA-Z0-9._-]+)\z)");
    const auto match = github.match(origin);
    if (!match.hasMatch() || origin.endsWith("/.") || origin.endsWith("/.."))
        return origin;
    const QString url = "https://github.com/" + match.captured(1);
    // --get-url expands insteadOf rules without connecting. Check push-only
    // rewrites separately because this URL never becomes a configured remote.
    bool missing = false;
    const auto rewrites =
        repo.run({"config", "-z", "--get-regexp", R"(^url\..*\.pushinsteadof$)"}, &missing);
    for (const auto &entry : rewrites.split('\0'))
        if (!entry.isEmpty() && url.toUtf8().startsWith(entry.mid(entry.indexOf('\n') + 1)))
            throw Failure{"Git rewrites the GitHub push destination. Check your Git settings."};
    if (repo.run({"remote"}).split('\n').contains(url.toUtf8()) ||
        repo.run({"ls-remote", "--get-url", "--", url}).trimmed() != url.toUtf8())
        throw Failure{"Git rewrites the GitHub HTTPS destination. Check your Git settings."};
    return url;
}

struct TrackingBranch {
    QString ref;
    QString id;
};

TrackingBranch trackingBranch(const Repository &repo, const QString &origin, const QString &branch) {
    // Only a clone's standard wildcard or single-branch fetch mapping
    // unambiguously identifies the tracking ref for this exact destination.
    bool missing = false;
    auto fetch =
        QString::fromUtf8(repo.run({"config", "--get-all", "remote.origin.fetch"}, &missing)).trimmed();
    if (fetch.startsWith('+'))
        fetch.remove(0, 1);
    const QString ref = "refs/remotes/origin/" + branch;
    if (fetch != "refs/heads/*:refs/remotes/origin/*" && fetch != "refs/heads/" + branch + ":" + ref)
        return {};
    if (repo.run({"remote", "get-url", "--all", "origin"}).trimmed() != origin.toUtf8() ||
        !repo.run({"symbolic-ref", "--quiet", ref}, &missing).isEmpty())
        return {};
    return {ref, QString::fromLatin1(
                     repo.run({"rev-parse", "--verify", "--quiet", ref}, &missing).trimmed())};
}

void updateTracking(const Repository &repo, const QString &origin, const QString &branch,
                    const TrackingBranch &before, const QString &tip, Result &result) {
    // A transfer by URL need not update remote-tracking refs. Leave native
    // updates and concurrent fetches intact with a conditional ref update.
    if (before.ref.isEmpty() || before.id == tip)
        return;
    try {
        const auto after = trackingBranch(repo, origin, branch);
        if (after.ref == before.ref && after.id == before.id) {
            const auto old = before.id.isEmpty() ? QString(tip.size(), '0') : before.id;
            repo.run({"update-ref", "--no-deref", "-m", "sync with origin", before.ref, tip, old});
        }
    } catch (const Failure &) {
        result.message += " Fetch in Git to refresh the local tracking branch.";
    }
}
} // namespace

Result push(const QString &root, const QString &expectedOrigin, bool githubHttps) {
    return execute(root, [&](Repository &repo, Result &result) {
        const auto branch = repo.branch();
        const auto origin = repo.config("remote.origin.url", true);
        if (!validOrigin(origin) || (!expectedOrigin.isEmpty() && origin != expectedOrigin))
            throw Failure{"Review the push destination in Git settings."};
        // Refuse additional push URLs and URL rewrites, including ones
        // inherited from the user's global Git configuration.
        const auto resolved = repo.run({"remote", "get-url", "--push", "--all", "origin"});
        if (QString::fromUtf8(resolved).trimmed() != origin ||
            repo.run({"remote"}).split('\n').contains(origin.toUtf8()))
            throw Failure{"Git uses a different push URL. Review the remote in Git settings."};
        const auto tip = QString::fromLatin1(repo.head());
        if (tip.isEmpty())
            throw Failure{"Create a commit before pushing."};
        // Removing a tracked backup from the index leaves earlier copies
        // reachable. Do not upload those copies or rewrite branch history.
        if (!repo.run({"rev-list", "--full-history", "-1", tip, "--", ":(top,literal,icase)_backups"})
                 .isEmpty())
            throw Failure{"This branch's history includes _backups. Review the history in Git "
                          "before sharing it."};
        repo.checkLocalDestination(origin);
        const auto url = transferUrl(repo, origin, githubHttps);
        const QString ref = "refs/heads/" + branch;
        const auto before = trackingBranch(repo, origin, branch);
        repo.environment.insert("GIT_ALLOW_PROTOCOL", "file:https:ssh");
        repo.run({"push", "--porcelain", "--no-force", "--no-verify", "--no-follow-tags",
                  "--recurse-submodules=no", "--no-signed", "--", url, tip + ":" + ref});
        result.message = "Branch pushed to origin.";
        result.origin = origin;
        updateTracking(repo, origin, branch, before, tip, result);
    });
}

Result pull(const QString &root, const QString &expectedOrigin, bool githubHttps) {
    return execute(root, [&](Repository &repo, Result &result) {
        repo.describe(result);
        const auto origin = result.origin;
        const auto branch = result.branch;
        if (origin.isEmpty() || origin != expectedOrigin ||
            repo.run({"remote", "get-url", "--all", "origin"}).trimmed() != origin.toUtf8() ||
            repo.run({"remote", "get-url", "--push", "--all", "origin"}).trimmed() != origin.toUtf8() ||
            repo.run({"remote"}).split('\n').contains(origin.toUtf8()))
            throw Failure{"Review the remote in Git settings before pulling."};
        repo.checkLocalDestination(origin);
        const auto url = transferUrl(repo, origin, githubHttps);
        const auto tip = QString::fromLatin1(repo.head());
        const auto checkClean = [&] {
            repo.checkWorkspace();
            if (repo.branch() != branch || repo.head() != tip.toLatin1() ||
                repo.config("remote.origin.url", true) != origin || repo.hasChanges() ||
                repo.hasStagedChanges())
                throw Failure{
                    "Commit or move local changes before pulling. No local changes were discarded."};
            // Status alone can miss assume-unchanged and skip-worktree files.
            for (const auto &entry : repo.run({"ls-files", "-v", "-z"}).split('\0'))
                if (!entry.isEmpty() && !entry.startsWith("H "))
                    throw Failure{"Review hidden or sparse index entries in Git before pulling."};
        };
        checkClean();
        const auto before = trackingBranch(repo, origin, branch);
        // Fetch only one branch into a private ref. Do not use pull settings,
        // remote fetch refspecs, tags, submodules or a shared FETCH_HEAD.
        const auto incoming = "refs/vesper-incoming-" + QUuid::createUuid().toString(QUuid::Id128);
        const auto cleanup = qScopeGuard([&] {
            try {
                repo.run({"update-ref", "--no-deref", "-d", incoming});
            } catch (const Failure &) {
                // A leftover private ref cannot affect the working tree.
            }
        });
        repo.options += {"-c", "fetch.fsckObjects=true", "-c", "core.protectNTFS=true",
                         "-c", "core.protectHFS=true",   "-c", "merge.autoStash=false"};
        repo.environment.insert("GIT_ALLOW_PROTOCOL", "file:https:ssh");
        repo.run({"fetch", "--quiet", "--no-tags", "--no-recurse-submodules", "--no-auto-maintenance",
                  "--no-write-fetch-head", "--", url, "refs/heads/" + branch + ":" + incoming});
        repo.environment.insert("GIT_ALLOW_PROTOCOL", "");
        const auto id =
            QString::fromLatin1(repo.run({"rev-parse", "--verify", incoming + "^{commit}"}).trimmed());
        checkClean();
        bool behind = true;
        if (!tip.isEmpty())
            repo.run({"merge-base", "--is-ancestor", id, tip}, &behind);
        if (behind) {
            bool diverged = false;
            if (!tip.isEmpty())
                repo.run({"merge-base", "--is-ancestor", tip, id}, &diverged);
            if (diverged)
                throw Failure{"Branches have diverged. Reconcile them in Git before pulling."};
            checkRestore(repo, id, true);
            result.workspaceChanged = true;
            repo.run({"merge", "--ff-only", "--no-autostash", "--no-overwrite-ignore", "--no-verify",
                      "--quiet", "--no-edit", "--no-stat", id});
            result.message = "Pulled changes from origin.";
        } else {
            result.message = "Already up to date.";
        }
        updateTracking(repo, origin, branch, before, id, result);
    });
}
} // namespace Git
