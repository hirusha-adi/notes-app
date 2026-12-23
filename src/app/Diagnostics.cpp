#include "Diagnostics.h"

#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <cstdio>
#endif

namespace {
QElapsedTimer startup;

void output(QString message, bool diagnostic) {
    if (!message.endsWith('\n'))
        message += '\n';
#ifdef Q_OS_WIN
    // GUI-subsystem executables may inherit redirected handles without having
    // a console. Keep pipes and files intact, and never open a console window.
    const auto channel = diagnostic ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE;
    auto handle = GetStdHandle(channel);
    if (!handle || handle == INVALID_HANDLE_VALUE) {
        AttachConsole(ATTACH_PARENT_PROCESS);
        handle = GetStdHandle(channel);
        if (!handle || handle == INVALID_HANDLE_VALUE)
            return;
    }
    DWORD mode, count;
    if (GetConsoleMode(handle, &mode)) {
        message.replace("\n", "\r\n");
        WriteConsoleW(handle, message.utf16(), DWORD(message.size()), &count, nullptr);
    } else {
        const auto bytes = message.toUtf8();
        WriteFile(handle, bytes.constData(), DWORD(bytes.size()), &count, nullptr);
    }
#else
    auto *stream = diagnostic ? stderr : stdout;
    const auto bytes = message.toUtf8();
    std::fwrite(bytes.constData(), 1, bytes.size(), stream);
    std::fflush(stream);
#endif
}
} // namespace

namespace Diagnostics {
void print(const QString &message) { output(message, false); }
void error(const QString &message) { output(message, true); }
void enable(QElapsedTimer start) { startup = start; }
bool enabled() { return startup.isValid(); }
void trace(const QString &message) {
    error(QString("[notes-app +%1 ms] ").arg(startup.elapsed()) + message);
}
} // namespace Diagnostics
