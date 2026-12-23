#include "ui/Theme.h"
#include "ui/Window.h"
#include "workspace/Vault.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QFileDialog>
#include <QMessageBox>
#include <QSettings>

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setOrganizationName("Vesper");
    app.setApplicationName("Vesper");
    app.setApplicationVersion("1.0.0");
    Ui::applyTheme();
    QCommandLineParser parser;
    parser.setApplicationDescription("Local Markdown notes");
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument("workspace", "A folder or Markdown file to open", "[workspace]");
    parser.process(app);
    QString path = parser.positionalArguments().value(0);
    if (path.isEmpty())
        path = QSettings().value("workspace").toString();
    if (path.isEmpty())
        path = Vault::firstRunFolder();
    if (path.isEmpty() ||
        (!QFileInfo(path).isDir() && !(Vault::isMarkdown(path) && QFileInfo(path).isFile()))) {
        if (!path.isEmpty())
            QMessageBox::warning(nullptr, "Vesper",
                                 "Cannot open " + path + ". Choose a workspace folder.");
        path = QFileDialog::getExistingDirectory(nullptr, "Open workspace");
        if (path.isEmpty())
            return 1;
    }
    Window window(QFileInfo(path).canonicalFilePath());
    window.show();
    return app.exec();
}
