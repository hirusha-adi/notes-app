#include "Sandbox.h"

#include <asm/termbits.h>
#include <cerrno>
#include <cstdint>
#include <fcntl.h>
#include <initializer_list>
#include <linux/landlock.h>
#include <linux/sched.h>
#include <seccomp.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace {
using Rights = std::uint64_t;
// ABI 3 introduced TRUNCATE. ABI 2 needs extra syscall filtering instead.
constexpr Rights truncateFile = 1ULL << 14;
constexpr Rights readTree = LANDLOCK_ACCESS_FS_READ_DIR | LANDLOCK_ACCESS_FS_READ_FILE;
constexpr Rights runtime = readTree | LANDLOCK_ACCESS_FS_EXECUTE;
constexpr Rights editable = readTree | LANDLOCK_ACCESS_FS_WRITE_FILE |
                            LANDLOCK_ACCESS_FS_MAKE_REG | LANDLOCK_ACCESS_FS_MAKE_DIR |
                            LANDLOCK_ACCESS_FS_REMOVE_FILE | LANDLOCK_ACCESS_FS_REMOVE_DIR |
                            LANDLOCK_ACCESS_FS_REFER;

bool grant(int rules, int fd, Rights rights) {
    landlock_path_beneath_attr path{};
    path.parent_fd = fd;
    path.allowed_access = rights;
    return syscall(SYS_landlock_add_rule, rules, LANDLOCK_RULE_PATH_BENEATH, &path, 0) == 0;
}

bool grantPath(int rules, const char *name, Rights rights, bool optional = false) {
    const int fd = open(name, O_PATH | O_CLOEXEC);
    if (fd < 0)
        return optional && errno == ENOENT;
    const bool ok = grant(rules, fd, rights);
    close(fd);
    return ok;
}

bool restrictFiles(int workspaceFd, long abi) {
    landlock_ruleset_attr policy{};
    // Mediate all filesystem rights through ABI 2, including every MAKE_*
    // right. Only regular files and directories may be created in the vault.
    const Rights truncateRight = abi >= 3 ? truncateFile : 0;
    policy.handled_access_fs = (truncateFile - 1) | truncateRight;
#ifdef LANDLOCK_ACCESS_FS_IOCTL_DEV
    if (abi >= 5)
        policy.handled_access_fs |= LANDLOCK_ACCESS_FS_IOCTL_DEV;
#endif
#ifdef LANDLOCK_SCOPE_SIGNAL
    if (abi >= 6)
        policy.scoped = LANDLOCK_SCOPE_SIGNAL | LANDLOCK_SCOPE_ABSTRACT_UNIX_SOCKET;
#endif
    const int rules = syscall(SYS_landlock_create_ruleset, &policy, sizeof(policy), 0);
    if (rules < 0)
        return false;

    // Use the caller's pinned workspace inode. All other grants refer only to
    // fixed runtime paths. The PTY itself is already open on descriptors 0–2.
    const bool ok = grant(rules, workspaceFd, editable | truncateRight) &&
                    grantPath(rules, "/usr/bin", runtime) &&
                    grantPath(rules, "/usr/lib", runtime) &&
                    grantPath(rules, "/lib", runtime, true) &&
                    grantPath(rules, "/lib64", runtime, true) &&
                    grantPath(rules, "/usr/share/terminfo", readTree, true) &&
                    grantPath(rules, "/usr/share/zoneinfo", readTree, true) &&
                    grantPath(rules, "/etc/ld.so.cache", LANDLOCK_ACCESS_FS_READ_FILE, true) &&
                    grantPath(rules, "/dev/null", LANDLOCK_ACCESS_FS_READ_FILE |
                                                  LANDLOCK_ACCESS_FS_WRITE_FILE | truncateRight) &&
                    syscall(SYS_landlock_restrict_self, rules, 0) == 0;
    close(rules);
    return ok;
}

scmp_arg_cmp equals(unsigned argument, std::uint64_t value) {
    return {argument, SCMP_CMP_EQ, value, 0};
}

bool allowOpen(scmp_filter_ctx filter, int nr, unsigned flags, long abi) {
    if (nr < 0)
        return true; // No legacy open syscall on some architectures.
    if (abi >= 3)
        return seccomp_rule_add(filter, SCMP_ACT_ALLOW, nr, 0) == 0;

    // ABI 2 does not check truncation as a separate right. Only permit
    // O_TRUNC with a normal write mode so Landlock must approve WRITE_FILE.
    // This retains shell redirection while excluding read-only truncation.
    const scmp_arg_cmp allowed[] = {
        {flags, SCMP_CMP_MASKED_EQ, O_TRUNC, 0},
        {flags, SCMP_CMP_MASKED_EQ, O_TRUNC | O_ACCMODE, O_TRUNC | O_WRONLY},
        {flags, SCMP_CMP_MASKED_EQ, O_TRUNC | O_ACCMODE, O_TRUNC | O_RDWR},
    };
    for (const auto &rule : allowed)
        if (seccomp_rule_add(filter, SCMP_ACT_ALLOW, nr, 1, rule) < 0)
            return false;
    return true;
}

bool addRules(scmp_filter_ctx filter, long abi) {
    // libseccomp installs rules for the native architecture only. Optional
    // legacy syscall names have negative pseudo-numbers on newer architectures.
    const int allowed[] = {
        SCMP_SYS(exit), SCMP_SYS(exit_group), SCMP_SYS(execve), SCMP_SYS(fork), SCMP_SYS(vfork),
        SCMP_SYS(wait4), SCMP_SYS(waitid), SCMP_SYS(getpid), SCMP_SYS(getppid), SCMP_SYS(gettid),
        SCMP_SYS(getpgrp), SCMP_SYS(getpgid), SCMP_SYS(getsid), SCMP_SYS(getuid), SCMP_SYS(geteuid),
        SCMP_SYS(getgid), SCMP_SYS(getegid), SCMP_SYS(getgroups), SCMP_SYS(umask),
        SCMP_SYS(rt_sigaction), SCMP_SYS(rt_sigprocmask), SCMP_SYS(rt_sigreturn),
        SCMP_SYS(rt_sigpending), SCMP_SYS(rt_sigsuspend), SCMP_SYS(rt_sigtimedwait),
        SCMP_SYS(sigaltstack), SCMP_SYS(set_tid_address), SCMP_SYS(set_robust_list),
        SCMP_SYS(arch_prctl), SCMP_SYS(rseq), SCMP_SYS(futex), SCMP_SYS(sched_yield),
        SCMP_SYS(brk), SCMP_SYS(mmap), SCMP_SYS(munmap), SCMP_SYS(mremap), SCMP_SYS(mprotect),
        SCMP_SYS(madvise), SCMP_SYS(msync), SCMP_SYS(getrandom), SCMP_SYS(getrlimit),
        SCMP_SYS(getrusage), SCMP_SYS(times), SCMP_SYS(time), SCMP_SYS(gettimeofday),
        SCMP_SYS(clock_gettime), SCMP_SYS(clock_getres), SCMP_SYS(clock_nanosleep),
        SCMP_SYS(nanosleep), SCMP_SYS(alarm), SCMP_SYS(setitimer), SCMP_SYS(uname),
        SCMP_SYS(read), SCMP_SYS(readv), SCMP_SYS(pread64), SCMP_SYS(write), SCMP_SYS(writev),
        SCMP_SYS(pwrite64), SCMP_SYS(copy_file_range), SCMP_SYS(sendfile), SCMP_SYS(lseek),
        SCMP_SYS(close), SCMP_SYS(close_range), SCMP_SYS(dup), SCMP_SYS(dup2), SCMP_SYS(dup3),
        SCMP_SYS(pipe), SCMP_SYS(pipe2), SCMP_SYS(poll), SCMP_SYS(ppoll), SCMP_SYS(select),
        SCMP_SYS(pselect6), SCMP_SYS(creat),
        SCMP_SYS(getcwd), SCMP_SYS(chdir), SCMP_SYS(fchdir), SCMP_SYS(getdents), SCMP_SYS(getdents64),
        SCMP_SYS(stat), SCMP_SYS(fstat), SCMP_SYS(lstat), SCMP_SYS(newfstatat), SCMP_SYS(statx),
        SCMP_SYS(access), SCMP_SYS(faccessat), SCMP_SYS(faccessat2), SCMP_SYS(fstatfs), SCMP_SYS(statfs),
        SCMP_SYS(mkdir), SCMP_SYS(mkdirat), SCMP_SYS(rmdir), SCMP_SYS(unlink), SCMP_SYS(unlinkat),
        SCMP_SYS(rename), SCMP_SYS(renameat), SCMP_SYS(renameat2),
        SCMP_SYS(ftruncate), SCMP_SYS(fsync), SCMP_SYS(fdatasync)
    };
    for (int nr : allowed)
        if (nr >= 0 && seccomp_rule_add(filter, SCMP_ACT_ALLOW, nr, 0) < 0)
            return false;

    // creat implies O_WRONLY. ftruncate requires an already writable file
    // descriptor, and only the PTY survives exec. Path-based truncate has
    // neither guarantee and must stay denied until Landlock mediates it.
    if (!allowOpen(filter, SCMP_SYS(open), 1, abi) ||
        !allowOpen(filter, SCMP_SYS(openat), 2, abi) ||
        (abi >= 3 && seccomp_rule_add(filter, SCMP_ACT_ALLOW, SCMP_SYS(truncate), 0) < 0))
        return false;

    // Allow fork, posix_spawn and libc threads, keeping every descendant in
    // the same namespaces and process group. clone3's pointer argument cannot
    // be filtered, so let libc fall back to clone with inspectable flags.
    constexpr std::uint64_t flags = CSIGNAL | CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND |
                                    CLONE_THREAD | CLONE_SYSVSEM | CLONE_SETTLS | CLONE_VFORK |
                                    CLONE_PARENT_SETTID | CLONE_CHILD_CLEARTID | CLONE_CHILD_SETTID;
    const scmp_arg_cmp safeClone{0, SCMP_CMP_MASKED_EQ, ~flags, 0};
    if (seccomp_rule_add(filter, SCMP_ACT_ERRNO(ENOSYS), SCMP_SYS(clone3), 0) < 0 ||
        seccomp_rule_add(filter, SCMP_ACT_ALLOW, SCMP_SYS(clone), 1, safeClone) < 0 ||
        seccomp_rule_add(filter, SCMP_ACT_ALLOW, SCMP_SYS(prlimit64), 2,
                         equals(0, 0), equals(2, 0)) < 0 ||
        seccomp_rule_add(filter, SCMP_ACT_ALLOW, SCMP_SYS(sched_getaffinity), 1,
                         equals(0, 0)) < 0)
        return false;

    // Metadata readers such as ls gracefully omit optional file attributes.
    for (int nr : {SCMP_SYS(getxattr), SCMP_SYS(lgetxattr), SCMP_SYS(fgetxattr),
                   SCMP_SYS(listxattr), SCMP_SYS(llistxattr), SCMP_SYS(flistxattr)})
        if (seccomp_rule_add(filter, SCMP_ACT_ERRNO(ENOTSUP), nr, 0) < 0)
            return false;

    // No descriptor ownership changes or asynchronous signal delivery.
    for (scmp_datum_t cmd : {F_DUPFD, F_DUPFD_CLOEXEC, F_GETFD, F_SETFD, F_GETFL, F_SETFL})
        if (seccomp_rule_add(filter, SCMP_ACT_ALLOW, SCMP_SYS(fcntl), 1, equals(1, cmd)) < 0)
            return false;
    // The inherited PTY predates Landlock, so allow only ordinary terminal
    // modes and queries. Injection and console-control ioctls remain denied.
    constexpr scmp_datum_t modes[] = {
        TCGETS, TCSETS, TCSETSW, TCSETSF,
#ifdef TCGETS2
        TCGETS2, TCSETS2, TCSETSW2, TCSETSF2,
#endif
        TIOCGWINSZ, TIOCGPGRP, TIOCGSID, FIONREAD, FIONBIO, FIOCLEX, FIONCLEX
    };
    for (scmp_datum_t op : modes)
        if (seccomp_rule_add(filter, SCMP_ACT_ALLOW, SCMP_SYS(ioctl), 1, equals(1, op)) < 0)
            return false;
    return true;
}

bool restrictSyscalls(long abi) {
    scmp_filter_ctx filter = seccomp_init(SCMP_ACT_ERRNO(EPERM));
    if (!filter)
        return false;
    const bool ok = addRules(filter, abi) && seccomp_load(filter) == 0;
    seccomp_release(filter);
    return ok;
}

bool limit(int resource, rlim_t maximum) {
    rlimit value{};
    if (getrlimit(resource, &value) != 0)
        return false;
    if (value.rlim_cur > maximum)
        value.rlim_cur = maximum;
    value.rlim_max = value.rlim_cur;
    return setrlimit(resource, &value) == 0;
}
} // namespace

bool sandbox(int workspaceFd) {
    const long abi = syscall(SYS_landlock_create_ruleset, nullptr, 0, LANDLOCK_CREATE_RULESET_VERSION);
    if (abi < 2)
        return false;
    constexpr rlim_t mib = 1024 * 1024;
    struct stat workspace{};
    return fstat(workspaceFd, &workspace) == 0 && S_ISDIR(workspace.st_mode) &&
           prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) == 0 &&
           limit(RLIMIT_CORE, 0) && limit(RLIMIT_NOFILE, 128) && limit(RLIMIT_CPU, 60) &&
           limit(RLIMIT_AS, 256 * mib) && limit(RLIMIT_FSIZE, 128 * mib) &&
           restrictFiles(workspaceFd, abi) && restrictSyscalls(abi);
}
