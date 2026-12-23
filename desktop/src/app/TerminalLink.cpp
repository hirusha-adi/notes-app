#include "TerminalLink.h"
#include "Terminal.h"
#include "workspace/Vault.h"
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QRegularExpression>
#include <QSettings>

namespace {
bool safeText(const QString &text) {
    static const QRegularExpression invisible(R"([\p{Cc}\p{Cf}\p{Zl}\p{Zp}])");
    return !text.contains(invisible);
}

QString decode(const QString &value) {
    const auto bytes = QByteArray::fromPercentEncoding(value.toLatin1().replace('+', ' '));
    const auto text = QString::fromUtf8(bytes);
    return text.toUtf8() == bytes ? text : QString();
}

bool localDirectory(const QString &path) {
    const QFileInfo info(path);
    return !path.startsWith("//") && info.isDir() && !info.isHidden() && !info.isSymLink() &&
           !info.isJunction() && info.canonicalFilePath() == path;
}

QString knownWorkspace(const QString &name) {
    QSettings prefs;
    auto matches = [&](const QString &root) {
        return QFileInfo(root).fileName() == name && localDirectory(root);
    };
    auto root = prefs.value("workspace").toString();
    if (matches(root))
        return root;
    root.clear();
    prefs.beginGroup("session");
    for (const auto &key : prefs.childGroups()) {
        const auto path =
            QString::fromUtf8(QByteArray::fromBase64(key.toLatin1(), QByteArray::Base64UrlEncoding));
        if (matches(path)) {
            if (!root.isEmpty())
                return {}; // Ask the user to choose between similarly named checkouts.
            root = path;
        }
    }
    return root;
}
} // namespace

std::optional<Terminal::Link> Terminal::Link::parse(const QString &uri) {
    // Strict URLSearchParams encoding. Decode once, reject ambiguous or extra
    // fields, then validate every component before accessing the filesystem.
    static const QRegularExpression pattern(
        R"(\Avesper-notes://terminal/?\?workspace=([a-zA-Z0-9.+_%~-]+)&folder=([a-zA-Z0-9.+_%~/-]*)\z)");
    static const QRegularExpression malformed("%(?![0-9a-fA-F]{2})");
    if (uri.size() > 8192 || uri.contains(malformed))
        return {};
    const auto match = pattern.match(uri);
    if (!match.hasMatch())
        return {};
    Link link{decode(match.captured(1)), decode(match.captured(2))};
    if (!safeText(link.workspace) || !Vault::validName(link.workspace) || !safeText(link.folder) ||
        (link.folder.isEmpty() && match.capturedLength(2)))
        return {};
    if (!link.folder.isEmpty())
        for (const auto &part : link.folder.split('/'))
            if (!Vault::validName(part))
                return {};
    return link;
}

QString Terminal::Link::resolve(const QString &localWorkspace) const {
    if (!QDir::isAbsolutePath(localWorkspace) || localWorkspace.startsWith(':') ||
        QFileInfo(localWorkspace).fileName() != workspace || !safeText(localWorkspace) ||
        !localDirectory(localWorkspace) || Vault::isBackupPath({}, localWorkspace))
        return {};
    auto path = localWorkspace;
    if (!folder.isEmpty()) {
        for (const auto &part : folder.split('/')) {
            path += "/" + part;
            if (!Vault::validName(part) || !localDirectory(path))
                return {};
        }
    }
    return path;
}

int Terminal::Link::confirmAndOpen() const {
    auto root = knownWorkspace(workspace);
    if (root.isEmpty())
        root = QFileDialog::getExistingDirectory(
            nullptr, "Choose your local workspace · " + workspace, {},
            QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
    if (root.isEmpty())
        return 0;
    const auto target = resolve(root);
    if (target.isEmpty()) {
        QMessageBox::warning(nullptr, "Vesper", "This folder is unavailable in the local workspace.");
        return 1;
    }
    QMessageBox prompt(QMessageBox::Question, "Open local terminal", {},
                       QMessageBox::Open | QMessageBox::Cancel);
    prompt.setTextFormat(Qt::PlainText);
    prompt.setText("A website requested a new terminal on this computer. Open it in this folder?\n\n" +
                   QDir::toNativeSeparators(target));
    prompt.setDefaultButton(QMessageBox::Cancel);
    if (prompt.exec() != QMessageBox::Open)
        return 0;
    // A checkout may change while the confirmation dialog is open.
    if (resolve(root) != target) {
        QMessageBox::warning(nullptr, "Vesper", "The folder changed. Please try again.");
        return 1;
    }
    const auto error = Terminal::open(target);
    if (error.isEmpty())
        return 0;
    QMessageBox::warning(nullptr, "Vesper", error);
    return 1;
}
