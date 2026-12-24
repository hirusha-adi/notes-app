#include "Sandbox.h"
#include <cerrno>
#include <climits>
#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <linux/openat2.h>
#include <poll.h>
#include <pty.h>
#include <string_view>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {
// Node supplies the data directory as cwd. Resolve and pin each target without
// consulting a shell, following symbolic links or crossing mount points.
int directory(int parent, const char *name) {
    open_how options{};
    options.flags = O_PATH | O_DIRECTORY | O_CLOEXEC;
    options.resolve = RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS | RESOLVE_NO_XDEV;
    return syscall(SYS_openat2, parent, name, &options, sizeof(options));
}

constexpr int control = 3;
volatile sig_atomic_t stopping = 0;
void stop(int) { stopping = 1; }

bool writeAll(int fd, const char *bytes, size_t length) {
    while (length && !stopping) {
        const auto n = write(fd, bytes, length);
        if (n <= 0)
            return false;
        bytes += n;
        length -= n;
    }
    return !length;
}

// Stream bytes through the PTY. A separate descriptor carries terminal sizes
// as two unsigned 16-bit big-endian values, so input has no escape protocol.
void relay(int master, pid_t child) {
    char buffer[8192];
    unsigned char size[4];
    size_t used = 0;
    while (!stopping) {
        pollfd fds[] = {{STDIN_FILENO, POLLIN, 0}, {master, POLLIN, 0}, {control, POLLIN, 0}};
        const auto ready = poll(fds, 3, 250);
        if (ready < 0)
            return;
        if (fds[2].revents) {
            const auto n = read(control, size + used, sizeof(size) - used);
            if (n <= 0)
                return;
            used += n;
            if (used == sizeof(size)) {
                winsize ws{};
                ws.ws_col = (size[0] << 8) | size[1];
                ws.ws_row = (size[2] << 8) | size[3];
                if (ioctl(master, TIOCSWINSZ, &ws) == -1)
                    return;
                used = 0;
            }
        }
        if (fds[0].revents) {
            const auto n = read(STDIN_FILENO, buffer, sizeof(buffer));
            if (n <= 0 || !writeAll(master, buffer, n))
                return;
        }
        if (fds[1].revents) {
            const auto n = read(master, buffer, sizeof(buffer));
            if (n <= 0 || !writeAll(STDOUT_FILENO, buffer, n))
                return;
        } else {
            siginfo_t info{};
            if (waitid(P_PID, child, &info, WEXITED | WNOHANG | WNOWAIT) || info.si_pid)
                return;
        }
    }
}
} // namespace

int main(int argc, char **argv) {
    if (argc != 5 || std::string_view(argv[1]).find('/') != std::string_view::npos ||
        argv[1][0] == '.' || !argv[1][0])
        return 1;
    const int workspace = directory(AT_FDCWD, argv[1]);
    const int folder = workspace < 0 ? -1 : directory(workspace, *argv[2] ? argv[2] : ".");
    if (folder < 0 || fchdir(folder)) {
        if (errno == ENOENT || errno == ENOTDIR || errno == EACCES || errno == ELOOP || errno == EXDEV)
            writeAll(control, "F", 1);
        return 1;
    }
    close(folder);
    const auto cols = std::atoi(argv[3]), rows = std::atoi(argv[4]);
    if (cols < 2 || cols > 300 || rows < 2 || rows > 100)
        return 1;
    winsize ws{};
    ws.ws_col = cols;
    ws.ws_row = rows;
    struct sigaction handler{};
    handler.sa_handler = stop;
    if (sigaction(SIGTERM, &handler, nullptr) || prctl(PR_SET_PDEATHSIG, SIGTERM) ||
        prctl(PR_SET_CHILD_SUBREAPER, 1) || getppid() == 1)
        return 1;
    int master;
    const auto child = forkpty(&master, nullptr, nullptr, &ws);
    if (child < 0)
        return 1;
    if (child == 0) {
        if (prctl(PR_SET_PDEATHSIG, SIGKILL) || getppid() == 1)
            _exit(1);
        if (!sandbox(workspace)) {
            writeAll(control, "S", 1);
            _exit(1);
        }
        if (close_range(control + 1, UINT_MAX, 0) || write(control, "R", 1) != 1 || close(control))
            _exit(1);
        execle("/bin/sh", "sh", "+m", "-i", nullptr, environ);
        _exit(1);
    }
    close(workspace);
    signal(SIGPIPE, SIG_IGN);
    relay(master, child);
    // forkpty creates a new session and group. The child policy disallows
    // leaving this group. Reap adopted background jobs on every exit path.
    kill(-child, SIGKILL);
    kill(child, SIGKILL);
    close(master);
    while (waitpid(-1, nullptr, 0) > 0 || errno == EINTR) {
    }
    return 0;
}
