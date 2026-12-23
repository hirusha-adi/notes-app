// Local newline-delimited JSON adapter. The HTTP server validates the workspace,
// serializes mutations, and passes only the command's specific arguments here.
#include "backups/Backups.h"
#include "history/Git.h"
#include "images/Images.h"
#include "search/Replace.h"
#include "search/Tags.h"
#include "workspace/Config.h"
#include "workspace/Vault.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFuture>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUuid>
#include <deque>

namespace {
using Object = QJsonObject;
using Array = QJsonArray;

void check(const QString &error) {
    if (!error.isEmpty())
        throw error;
}
QString stamp(QDateTime date) { return date.toUTC().toString(Qt::ISODateWithMs); }

struct Edit {
    QString root, id;
    Search::Transaction transaction;
};
std::deque<Edit> edits;

Object result(const Search::Hit &h) {
    return {{"path", h.path},
            {"offset", h.offset},
            {"length", h.length},
            {"line", h.line},
            {"column", h.column},
            {"snippet", h.snippet},
            {"start", h.start},
            {"span", h.span},
            {"characters", h.characters},
            {"actualTags", Array::fromStringList(h.actualTags)},
            {"digest", QString::fromLatin1(h.digest.toHex())}};
}

Object search(const QString &root, const Object &input, bool replace) {
    const auto query = input["query"].toObject();
    const auto path = query["path"].toString();
    const auto notes = path.isEmpty() ? Vault::scan(root).notes : QStringList{path};
    Search::Query q;
    q.text = query["text"].toString();
    q.include = query["include"].toString();
    q.exclude = query["exclude"].toString();
    q.tags = query["tags"].toString();
    q.caseSensitive = query["caseSensitive"].toBool();
    q.wholeWord = query["wholeWord"].toBool();
    if (query["mode"] == "literal")
        q.mode = Search::Mode::Literal;
    if (query["mode"] == "regex")
        q.mode = Search::Mode::Regex;

    Array hits;
    if (query["quick"].toBool() && !replace) {
        QPromise<Vault::Hit> promise;
        auto future = promise.future();
        promise.start();
        Vault::search(promise, root, notes, q.text);
        promise.finish();
        for (const auto &match : future.results()) {
            Search::Hit h;
            h.path = match.relative;
            h.offset = match.offset;
            h.snippet = match.snippet;
            h.characters = match.snippet.isEmpty() ? 0 : q.text.size();
            hits.append(result(h));
        }
        return {{"hits", hits}, {"truncated", hits.size() >= 200}, {"skipped", 0}};
    }
    const auto report = Search::run(root, notes, q);
    check(report.error);
    for (const auto &h : report.hits)
        hits.append(result(h));
    const auto fingerprint =
        QString::fromLatin1(QCryptographicHash::hash(QJsonDocument(hits).toJson(QJsonDocument::Compact),
                                                     QCryptographicHash::Sha256)
                                .toHex());
    if (!replace)
        return {{"hits", hits},
                {"truncated", report.truncated},
                {"skipped", report.skipped},
                {"snapshot", fingerprint}};

    // Recompute ranges from disk, never trust byte offsets sent by a browser.
    const auto one = input["specific"].toObject();
    QList<Search::Hit> selected;
    if (!one.isEmpty()) {
        for (const auto &h : report.hits)
            if (one["path"] == h.path && one["offset"].toInteger(-1) == h.offset &&
                one["length"].toInteger(-1) == h.length &&
                one["digest"].toString() == QString::fromLatin1(h.digest.toHex()))
                selected.append(h);
    } else {
        if (report.truncated || report.skipped)
            throw QString("Narrow the search before replacing. The result list is incomplete.");
        if (input["snapshot"] != fingerprint)
            throw QString("Search results changed. Run the search again before replacing.");
        selected = report.hits;
    }
    if (selected.isEmpty() || selected.first().length <= 0)
        throw QString("Select a current text match and try again.");
    auto &edit = edits.emplace_back();
    edit.root = root;
    edit.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto error = edit.transaction.apply(root, selected, input["replacement"].toString());
    if (!error.isEmpty()) {
        edits.pop_back();
        throw error;
    }
    if (edits.size() > 20)
        edits.pop_front();
    return {{"transaction", edit.id}, {"paths", Array::fromStringList(edit.transaction.paths())}};
}

Object git(const Git::Result &r) {
    check(r.error);
    Array commits;
    for (const auto &c : r.commits)
        commits.append(Object{{"id", c.id}, {"created", stamp(c.created)}, {"subject", c.subject}});
    return {{"message", r.message}, {"branch", r.branch},    {"origin", r.origin},
            {"commits", commits},   {"dirty", r.hasChanges}, {"initialized", r.initialized}};
}

QJsonValue run(const Object &in) {
    const auto op = in["op"].toString();
    const auto root = in["root"].toString();
    const auto arg = in["arg"].toString();
    if (root.isEmpty() || root != QFileInfo(root).canonicalFilePath() || QDir(root).isRoot())
        throw QString("Workspace unavailable.");
    if (op == "scan") {
        const auto index = Vault::scan(root);
        return Object{{"notes", Array::fromStringList(index.notes)},
                      {"folders", Array::fromStringList(index.folders)}};
    }
    if (op == "settings") {
        WorkspaceConfig config;
        if (!config.load(root) || !config.save(in["changes"].toObject().toVariantMap()))
            throw config.error();
        return Object::fromVariantMap(config.values());
    }
    if (op == "search" || op == "replace")
        return search(root, in, op == "replace");
    if (op == "undo") {
        for (auto &edit : edits) {
            if (edit.id != arg || edit.root != root)
                continue;
            check(in["redo"].toBool() ? edit.transaction.redo() : edit.transaction.undo());
            return Array::fromStringList(edit.transaction.paths());
        }
        throw QString("This replacement is no longer in the undo history.");
    }
    if (op == "tags") {
        auto text = in["text"].toString();
        QString error;
        if (in.contains("tags")) {
            const auto edit = Tags::edit(text, in["tags"].toVariant().toStringList());
            check(edit.error);
            text.replace(edit.offset, edit.length, edit.replacement);
        }
        const auto tags = Tags::read(text, &error);
        check(error);
        return Object{{"text", text}, {"tags", Array::fromStringList(tags)}};
    }
    if (op == "image") {
        const auto image = Images::importFile(root, in["note"].toString(), arg);
        check(image.error);
        const auto ref = Images::parse(image.markdown);
        if (!ref)
            throw QString("Could not create an image reference.");
        return ref->url;
    }
    if (op == "history") {
        QString error;
        Array copies;
        for (const auto &s : Backups::list(root, &error)) {
            const QString kind = s.kind == Backups::Kind::Automatic ? "automatic"
                                 : s.kind == Backups::Kind::Manual  ? "manual"
                                                                    : "safety";
            copies.append(Object{{"id", s.id},
                                 {"kind", kind},
                                 {"created", stamp(s.created)},
                                 {"files", s.files},
                                 {"bytes", s.bytes}});
        }
        constexpr int commitsPerPage = 200;
        auto repo = Git::inspect(root, commitsPerPage + 1, in["offset"].toInt());
        const bool hasMore = repo.commits.size() > commitsPerPage;
        if (hasMore)
            repo.commits.removeLast();
        if (!repo.error.isEmpty())
            error += (error.isEmpty() ? "" : " ") + repo.error;
        repo.error.clear();
        auto response = git(repo);
        response.insert("hasMore", hasMore);
        response.insert("copies", copies);
        response.insert("error", error);
        return response;
    }
    if (op == "initialize")
        return git(Git::initialize(root));
    if (op == "detect")
        return git(Git::detect(root));
    if (op == "inspect")
        return git(Git::inspect(root, 0));
    if (op == "commit")
        return git(Git::commit(root, arg));
    if (op == "autoCommit")
        return git(Git::commitAutomatic(root, arg));
    if (op == "setOrigin")
        return git(Git::setOrigin(root, arg));
    if (op == "push")
        return git(Git::push(root, arg, true));
    if (op == "pull")
        return git(Git::pull(root, arg, true));
    if (op == "restoreCommit") {
        check(Backups::create(root, Backups::Kind::Safety, 0).error);
        return git(Git::restore(root, arg));
    }
    Backups::Result b;
    QString message;
    if (op == "backup" || op == "automatic") {
        b = Backups::create(root, op == "backup" ? Backups::Kind::Manual : Backups::Kind::Automatic,
                            qBound(1, in["days"].toInt(2), 3650));
        message = "Backup completed.";
    } else if (op == "verify") {
        b = Backups::verify(root, arg);
        message = "Backup verified.";
    } else if (op == "deleteBackup") {
        b = Backups::remove(root, arg);
        message = "Backup deleted.";
    } else if (op == "restoreBackup") {
        b = Backups::restore(root, arg);
        message = "Workspace restored. A safety copy is available in Backups.";
    } else {
        throw QString("Unknown workspace operation.");
    }
    check(b.error);
    return Object{{"message", message + (b.warning.isEmpty() ? "" : " " + b.warning)}};
}
} // namespace

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QFile input, output;
    if (!input.open(stdin, QIODevice::ReadOnly) || !output.open(stdout, QIODevice::WriteOnly))
        return 1;
    while (true) {
        const auto line = input.readLine();
        if (line.isEmpty())
            break;
        Object response;
        try {
            response.insert("data", run(QJsonDocument::fromJson(line).object()));
        } catch (const QString &error) {
            response.insert("error", error);
        }
        output.write(QJsonDocument(response).toJson(QJsonDocument::Compact) + '\n');
        output.flush();
    }
}
