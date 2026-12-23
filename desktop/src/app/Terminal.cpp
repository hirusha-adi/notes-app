#include "Terminal.h"
#include "Diagnostics.h"
#include <QDir>
#include <QFileInfo>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <QProcess>
#include <QStandardPaths>
#endif

namespace {
#ifdef Q_OS_WIN
bool launch(const QString &directory) {
    wchar_t system[MAX_PATH];
    const auto length = GetSystemDirectoryW(system, MAX_PATH);
    if (!length || length >= MAX_PATH)
        return false;
    // Command Prompt falls back to the Windows directory on UNC shares.
    const bool network = directory.startsWith("\\\\");
    const auto program = QString::fromWCharArray(system) +
                         (network ? "\\WindowsPowerShell\\v1.0\\powershell.exe" : "\\cmd.exe");
    auto command =
        (network ? QStringLiteral("powershell.exe -NoLogo -NoProfile") : QStringLiteral("cmd.exe /D"))
            .toStdWString();
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    // Pass the path only as the working directory. Never interpolate it into a shell command.
    if (!CreateProcessW(program.toStdWString().c_str(), command.data(), nullptr, nullptr, FALSE,
                        CREATE_NEW_CONSOLE, nullptr, directory.toStdWString().c_str(), &startup,
                        &process))
        return false;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}
#else
bool launch(const QString &directory) {
    const auto desktop = qEnvironmentVariable("XDG_CURRENT_DESKTOP").toLower();
    QStringList candidates{qEnvironmentVariable("TERMINAL"), "xdg-terminal-exec", "x-terminal-emulator"};
    if (desktop.contains("kde"))
        candidates << "konsole";
    else if (desktop.contains("xfce"))
        candidates << "xfce4-terminal";
    else if (desktop.contains("gnome"))
        candidates << "ptyxis" << "kgx" << "gnome-terminal";
    candidates << "konsole" << "gnome-terminal" << "xfce4-terminal" << "mate-terminal" << "ptyxis"
               << "kgx" << "kitty" << "alacritty" << "foot" << "wezterm" << "tilix" << "lxterminal"
               << "qterminal" << "xterm" << "urxvt" << "st";
    candidates.removeDuplicates();
    for (const auto &name : candidates) {
        if (name.isEmpty())
            continue;
        const auto program = QStandardPaths::findExecutable(name);
        if (program.isEmpty())
            continue;
        // Some launchers forward to a running server with its own working directory.
        const auto executable = QFileInfo(program).fileName();
        QStringList args;
        if (executable == "konsole")
            args << "--separate" << "--workdir" << directory;
        else if (executable == "gnome-terminal" || executable == "xfce4-terminal" ||
                 executable == "mate-terminal")
            args << "--working-directory=" + directory;
        if (QProcess::startDetached(program, args, directory))
            return true;
    }
    return false;
}
#endif
} // namespace

QString Terminal::open(const QString &directory) {
    if (!QDir::isAbsolutePath(directory) || !QFileInfo(directory).isDir())
        return QStringLiteral("The folder is no longer available. Refresh the file list and try again.");
    const auto path = QDir::toNativeSeparators(directory);
    Diagnostics::log("Open in terminal", path);
    if (launch(path))
        return {};
#ifdef Q_OS_WIN
    return QString("Could not open a new console in %1. Check that you can access this folder.")
        .arg(path);
#else
    return QString("Could not open a terminal in %1. Install a terminal emulator or set TERMINAL to "
                   "its executable and restart Vesper.")
        .arg(path);
#endif
}
