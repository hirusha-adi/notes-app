#include "BuildInfo.h"
#include "app/Diagnostics.h"
#include "app/TerminalLink.h"
#include "ui/Theme.h"
#include "ui/Window.h"
#include "workspace/Vault.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QFileDialog>
#include <QMessageBox>
#include <QSettings>
#include <memory>
#include <string_view>

namespace {
// Answer terminal queries without loading a display plugin, theme or workspace.
// Qt still gets the original arguments, including Unicode paths on Windows.
bool terminalQuery(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--")
            break;
        if (arg == "--version" || arg == "--build-info" || arg == "-V" || arg == "--help" ||
            arg == "--help-all" || arg == "-h" || arg == "-?")
            return true;
    }
    return false;
}
} // namespace

int main(int argc, char **argv) {
    QElapsedTimer start;
    start.start();
    // Validate registered protocol requests before Qt can interpret any
    // extra command-line arguments as application or platform options.
    std::optional<Terminal::Link> terminalLink;
    if (argc > 1 && std::string_view(argv[1]) == "--terminal-uri") {
        if (argc != 3 || !(terminalLink = Terminal::Link::parse(QString::fromUtf8(argv[2]))))
            return 2;
    }
    std::unique_ptr<QCoreApplication> app;
    if (terminalQuery(argc, argv))
        app = std::make_unique<QCoreApplication>(argc, argv);
    else
        app = std::make_unique<QApplication>(argc, argv);
    app->setOrganizationName("Vesper");
    app->setApplicationName("Vesper");
    if (terminalLink) {
        Ui::applyTheme();
        return terminalLink->confirmAndOpen();
    }
    const QString build = QStringLiteral("Vesper rolling (" VESPER_COMMIT ")");
    QCommandLineParser parser;
    parser.setApplicationDescription("Local Markdown notes");
    parser.addOption({{"h", "help", "help-all", "?"}, "Show this help and exit."});
    parser.addOption({{"V", "version", "build-info"}, "Show the rolling build revision and exit."});
    parser.addOption({{"v", "verbose"}, "Log startup and workspace activity to stderr."});
    parser.addPositionalArgument("workspace", "A folder or Markdown file to open", "[workspace]");
    if (!parser.parse(app->arguments())) {
        Diagnostics::error(parser.errorText() + "\nRun notes-app --help for usage.");
        return 2;
    }
    if (parser.isSet("help")) {
        Diagnostics::print(parser.helpText());
        return 0;
    }
    if (parser.isSet("version")) {
        Diagnostics::print(build);
        return 0;
    }
    if (parser.isSet("verbose")) {
        Diagnostics::enable(start);
        Diagnostics::log(build, "Qt", qVersion(), "platform", QApplication::platformName());
    }
    QApplication::setDesktopFileName("vesper");
    Ui::applyTheme();
    bool newWorkspace = false;
    QString path = parser.positionalArguments().value(0);
    if (path.isEmpty())
        path = QSettings().value("workspace").toString();
    if (path.isEmpty())
        path = Vault::firstRunFolder(&newWorkspace);
    for (;;) {
        const QFileInfo entry(path);
        const bool backup = Vault::isBackupPath({}, path);
        if (!backup && (entry.isDir() || (entry.isFile() && Vault::isMarkdown(path))))
            break;
        Diagnostics::log("Workspace unavailable", path);
        if (backup) {
            QMessageBox::warning(
                nullptr, "Vesper",
                "The _backups folder is reserved for recovery copies. "
                "Choose a workspace outside it, or copy the note elsewhere before editing.");
        } else if (!path.isEmpty()) {
            QMessageBox::warning(nullptr, "Vesper",
                                 "Cannot open " + path + ". Choose a workspace folder.");
        }
        path = QFileDialog::getExistingDirectory(nullptr, "Open workspace");
        if (path.isEmpty())
            return 1;
    }
    Window window(QFileInfo(path).canonicalFilePath(), newWorkspace);
    window.show();
    Diagnostics::log("Window shown");
    const int status = QApplication::exec();
    Diagnostics::log("Exiting with status", status);
    return status;
}
