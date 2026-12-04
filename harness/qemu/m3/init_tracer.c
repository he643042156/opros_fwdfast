/* wp12l milestone-3: ARM32 ptrace launcher/observer.
 * Usage: init_tracer [chrootdir] TARGET [ARG]
 * Forks TARGET under ptrace, optionally chrooting to chrootdir first, and
 * logs boot-path syscall entries/returns plus fatal-signal context to the
 * console or /system/dev/console. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <stdarg.h>
#include <sys/ptrace.h>
#include <sys/wait.h>
#include <sys/user.h>
#include <sys/syscall.h>
#include <sys/uio.h>

#define R(i) ((long)regs.uregs[i])
static int cons = -1;
static void out(const char *s, int n) { if (cons >= 0) { ssize_t w = write(cons, s, n); (void)w; } }
static void outs(const char *s) { out(s, strlen(s)); }
static void outf(const char *f, ...) {
    char b[512]; va_list ap; va_start(ap, f);
    int n = vsnprintf(b, sizeof b, f, ap); va_end(ap);
    if (n > 0) out(b, n < 511 ? n : 511);
}
static int read_str(pid_t pid, unsigned long a, char *b, int len) {
    int i = 0;
    if (!a) return -1;
    while (i < len - 1) {
        errno = 0;
        long w = ptrace(PTRACE_PEEKDATA, pid, (void *)(a + i), NULL);
        if (w == -1 && errno) return -1;
        for (int k = 0; k < 4 && i < len - 1; k++) {
            char c = ((char *)&w)[k]; b[i++] = c; if (!c) return i;
        }
    }
    b[len - 1] = 0; return len - 1;
}
static void log_str(pid_t pid, unsigned long a) {
    char b[200];
    if (read_str(pid, a, b, sizeof b) > 0) { outs("\""); outs(b); outs("\""); }
    else outs("?");
}
static const char *nrname(int nr) {
    switch (nr) {
    case 5: return "open"; case 322: return "openat"; case 11: return "execve";
    case 21: return "mount"; case 52: return "umount2"; case 61: return "chroot";
    case 218: return "pivot_root"; case 83: return "symlink"; case 9: return "link";
    case 38: return "rename"; case 39: return "mkdir"; case 10: return "unlink";
    case 14: return "mknod"; case 324: return "mknodat"; case 54: return "ioctl";
    case 128: return "init_module"; case 379: return "finit_module";
    case 129: return "delete_module"; case 85: return "readlink"; case 332: return "readlinkat";
    case 12: return "chdir"; case 33: return "access"; case 88: return "reboot";
    case 122: return "uname"; case 120: return "clone"; case 2: return "fork";
    case 190: return "vfork"; case 114: return "wait4"; case 63: return "dup2";
    case 358: return "dup3"; case 359: return "pipe2"; case 67: return "rt_sigaction";
    default: return NULL;
    }
}
static void log_entry(pid_t pid, int nr, struct user_regs *pr) {
    struct user_regs regs = *pr;
    const char *nm = nrname(nr);
    if (!nm) return;
    outf("\nTR[%d] %s(", pid, nm);
    if (nr == 5 || nr == 11) log_str(pid, (unsigned long)R(0));
    else if (nr == 322) { outf("%ld,", R(0)); log_str(pid, (unsigned long)R(1)); }
    else if (nr == 21) { log_str(pid, (unsigned long)R(0)); outs(","); log_str(pid, (unsigned long)R(1)); outf(",%lx,%lx", R(3), R(4)); }
    else if (nr == 61 || nr == 12 || nr == 33 || nr == 85 || nr == 39 || nr == 10) log_str(pid, (unsigned long)R(0));
    else if (nr == 83 || nr == 9 || nr == 38) { log_str(pid, (unsigned long)R(0)); outs(","); log_str(pid, (unsigned long)R(1)); }
    else if (nr == 52) { log_str(pid, (unsigned long)R(0)); outf(",%lx", R(1)); }
    else if (nr == 218) { log_str(pid, (unsigned long)R(0)); outs(","); log_str(pid, (unsigned long)R(1)); }
    else if (nr == 128) outf("len=0x%lx", R(1));
    else if (nr == 379) outf("fd=%ld,flags=0x%lx", R(0), R(2));
    else outf("%lx,%lx,%lx", R(0), R(1), R(2));
    outs(")\n");
}
int main(int argc, char **argv) {
    cons = open("/dev/console", O_WRONLY | O_NOCTTY);
    if (cons < 0) cons = open("/system/dev/console", O_WRONLY | O_NOCTTY);
    if (cons < 0) cons = 2;
    const char *chrootdir = NULL, *prog = NULL, *arg1 = NULL;
    if (argc >= 4) { chrootdir = argv[1]; prog = argv[2]; arg1 = argv[3]; }
    else if (argc == 3) { prog = argv[1]; arg1 = argv[2]; }
    else if (argc == 2) { prog = argv[1]; }
    else prog = "/stock-init";
    outf("TRACER3: target=%s chroot=%s arg=%s\n", prog, chrootdir ? chrootdir : "-", arg1 ? arg1 : "-");
    pid_t pid = fork();
    if (pid == 0) {
        ptrace(PTRACE_TRACEME, 0, NULL, NULL);
        raise(SIGSTOP);
        if (chrootdir) { if (chroot(chrootdir) != 0) _exit(126); if (chdir("/") != 0) _exit(126); }
        execl(prog, "init", arg1, (char *)NULL);
        _exit(127);
    }
    int st; waitpid(pid, &st, 0);
    long opts = PTRACE_O_TRACESYSGOOD | PTRACE_O_EXITKILL | PTRACE_O_TRACEEXEC;
    ptrace(PTRACE_SETOPTIONS, pid, 0, (void *)opts);
    int entering = 1; int cur_nr = -1; long cur_a0 = 0; unsigned long nsys = 0;
    for (;;) {
        if (ptrace(PTRACE_SYSCALL, pid, 0, 0) < 0) {
            int e = errno;
            if (e == ESRCH) { outf("TRACER3: tracee gone (syscalls=%lu)\n", nsys); }
            else outf("TRACER3: resume errno=%d\n", e);
            break;
        }
        if (waitpid(pid, &st, 0) < 0) {
            int e = errno; outf("TRACER3: wait errno=%d\n", e);
            if (e == ECHILD) break; else continue;
        }
        if (WIFEXITED(st)) { outf("TRACER3: exited code=%d syscalls=%lu\n", WEXITSTATUS(st), nsys); break; }
        if (WIFSIGNALED(st)) { outf("TRACER3: killed sig=%d syscalls=%lu\n", WTERMSIG(st), nsys); break; }
        int sig = WSTOPSIG(st); int event = (st >> 16) & 0xff;
        if (sig == (SIGTRAP | 0x80)) {
            struct user_regs regs;
            if (ptrace(PTRACE_GETREGS, pid, 0, &regs) < 0) continue;
            int nr = (int)R(7);
            if (entering) {
                nsys++; cur_nr = nr; cur_a0 = (long)R(0);
                if (nsys <= 500) outf("S%d ", nr);
                log_entry(pid, nr, &regs);
                entering = 0;
            } else {
                long ret = (long)R(0);
                if (ret < 0 && ret > -4096) {
                    const char *nm = nrname(cur_nr);
                    if (nm) outf("   -> %ld %s (nr=%d)\n", ret, strerror((int)-ret), cur_nr);
                }
                entering = 1;
            }
        } else if (sig == SIGTRAP && event) {
            outf("TRACER3: exec-event\n");
            entering = 1;
        } else if (sig == SIGSEGV || sig == SIGBUS || sig == SIGILL || sig == SIGFPE || sig == SIGABRT) {
            struct user_regs regs; siginfo_t si; memset(&si, 0, sizeof si);
            ptrace(PTRACE_GETREGS, pid, 0, &regs); ptrace(PTRACE_GETSIGINFO, pid, 0, &si);
            outf("\nTRACER3: FATAL sig=%d pc=0x%lx lr=0x%lx sp=0x%lx r7=%ld addr=0x%lx\n",
                 sig, (unsigned long)R(15), (unsigned long)R(14), (unsigned long)R(13), (long)R(7),
                 (unsigned long)(si.si_addr ? si.si_addr : 0));
            outf("TRACER3: r0=0x%lx r1=0x%lx r2=0x%lx r3=0x%lx cur_nr=%d cur_a0=0x%lx\n",
                 R(0), R(1), R(2), R(3), cur_nr, cur_a0);
            ptrace(PTRACE_KILL, pid, 0, 0); break;
        } else {
            outf("TRACER3: signal %d\n", sig);
            ptrace(PTRACE_SYSCALL, pid, 0, (void *)(long)sig);
        }
    }
    outs("TRACER3: parked\n");
    for (;;) pause();
}
