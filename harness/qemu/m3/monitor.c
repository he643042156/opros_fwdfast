/* wp12l milestone-3: in-guest observer for the official pairing.
 * Runs as a child of the glue init (PID1) in the initramfs root, polls
 * /proc, key directories and the logring device, and emits compact records
 * over the first virtio-serial port found (or /dev/console as fallback).
 * Observation only; RouterOS behavior is not modified. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <dirent.h>
#include <time.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>

static int outp = -1;
static int logfd = -1;
static void out(const char *s, int n) { if (outp >= 0) { ssize_t r = write(outp, s, n); (void)r; } }
static void w(const char *s) { out(s, (int)strlen(s)); }
static void wf(const char *f, ...) {
    char b[1024]; va_list ap; va_start(ap, f);
    int n = vsnprintf(b, sizeof b, f, ap); va_end(ap);
    if (n > 0) out(b, n < 1023 ? n : 1023);
}
static long now_ms(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L; }
static int read_file(const char *p, char *b, int n) {
    int fd = open(p, O_RDONLY); if (fd < 0) return -1;
    int r = read(fd, b, n - 1); close(fd);
    if (r < 0) return -1;
    b[r] = 0; return r;
}
static void dump_dir(const char *path) {
    DIR *d = opendir(path);
    if (!d) { wf("D %s: ERR %d\n", path, errno); return; }
    wf("D %s:", path);
    struct dirent *de; int n = 0;
    while ((de = readdir(d)) && n < 40) {
        if (de->d_name[0] == '.') continue;
        wf(" %s", de->d_name); n++;
    }
    closedir(d); w("\n");
}
static void dump_fds(int pid, const char *comm) {
    char p[64]; snprintf(p, sizeof p, "/proc/%d/fd", pid);
    DIR *d = opendir(p); if (!d) return;
    struct dirent *de;
    while ((de = readdir(d))) {
        if (de->d_name[0] == '.') continue;
        char lp[128], tgt[256];
        snprintf(lp, sizeof lp, "/proc/%d/fd/%s", pid, de->d_name);
        int r = readlink(lp, tgt, sizeof tgt - 1);
        if (r > 0) { tgt[r] = 0; wf("F %d(%s) %s -> %s\n", pid, comm, de->d_name, tgt); }
    }
    closedir(d);
}
struct proc_ent { int pid; char comm[64]; char state; unsigned long long utime, stime; long rss; int fds; };
static int collect(struct proc_ent *out, int max) {
    DIR *d = opendir("/proc"); if (!d) return 0;
    struct dirent *de; int n = 0;
    while ((de = readdir(d)) && n < max) {
        if (de->d_name[0] < '1' || de->d_name[0] > '9') continue;
        int pid = atoi(de->d_name);
        char p[128], b[512];
        snprintf(p, sizeof p, "/proc/%d/comm", pid);
        if (read_file(p, b, sizeof b) < 0) continue;
        b[strcspn(b, "\n")] = 0;
        struct proc_ent e; memset(&e, 0, sizeof e);
        e.pid = pid; strncpy(e.comm, b, sizeof e.comm - 1);
        snprintf(p, sizeof p, "/proc/%d/stat", pid);
        if (read_file(p, b, sizeof b) > 0) {
            char *rp = strrchr(b, ')');
            if (rp) {
                char st; unsigned long long ut = 0, stt = 0; long rss = 0;
                if (sscanf(rp + 2, "%c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu %*d %*d %*d %*d %*d %*d %ld",
                           &st, &ut, &stt, &rss) >= 3) {
                    e.state = st; e.utime = ut; e.stime = stt; e.rss = rss;
                }
            }
        }
        snprintf(p, sizeof p, "/proc/%d/fd", pid);
        DIR *fd = opendir(p);
        if (fd) { struct dirent *fe; while ((fe = readdir(fd))) if (fe->d_name[0] != '.') e.fds++; closedir(fd); }
        out[n++] = e;
    }
    closedir(d);
    return n;
}
static int open_vport(void) {
    for (int round = 0; round < 150; round++) {
        DIR *d = opendir("/dev");
        if (d) {
            struct dirent *de;
            while ((de = readdir(d))) {
                size_t L = strlen(de->d_name);
                if (L < 8) continue;
                if (strncmp(de->d_name, "vport", 5) != 0) continue;
                if (strcmp(de->d_name + L - 2, "p1") != 0) continue;
                char p[64]; snprintf(p, sizeof p, "/dev/%s", de->d_name);
                int fd = open(p, O_WRONLY | O_NONBLOCK);
                if (fd >= 0) { closedir(d); return fd; }
            }
            closedir(d);
        }
        usleep(100000);
    }
    return -1;
}
int main(void) {
    { int cf = open("/dev/console", O_WRONLY | O_NOCTTY); if (cf >= 0) { const char *m="MON: scan vport\n"; ssize_t r=write(cf,m,strlen(m)); (void)r; close(cf); } }
    outp = open_vport();
    if (outp < 0) outp = open("/dev/console", O_WRONLY | O_NOCTTY);
    if (outp < 0) return 1;
    for (int i = 0; i < 600; i++) { logfd = open("/dev/logring", O_RDONLY | O_NONBLOCK); if (logfd >= 0) break; usleep(100000); }
    wf("MON: start uid=%d efi=%d logring_fd=%d\n", getuid(), access("/sys/firmware/efi", F_OK) == 0, logfd);
    int dir_tick = 0;
    for (;;) {
        long t = now_ms();
        char b[8192];
        if (read_file("/proc/uptime", b, sizeof b) > 0) {
            b[strcspn(b, "\n")] = 0;
            wf("MON: t=%ld uptime=%s\n", t, b);
        }
        struct proc_ent es[160];
        int n = collect(es, 160);
        for (int i = 0; i < n; i++)
            wf("P %d %s %c u=%llu s=%llu rss=%ld fds=%d\n",
               es[i].pid, es[i].comm, es[i].state ? es[i].state : '?',
               es[i].utime, es[i].stime, es[i].rss, es[i].fds);
        for (int i = 0; i < n; i++) {
            const char *c = es[i].comm;
            if (strstr(c, "ppp") || strstr(c, "login") || strstr(c, "parser") ||
                strstr(c, "sermgr") || strstr(c, "figman") || strstr(c, "loader") ||
                strstr(c, "user") || strstr(c, "sys2"))
                dump_fds(es[i].pid, c);
        }
        if (read_file("/proc/net/pppoe", b, sizeof b) > 0) {
            char *line = strchr(b, '\n');
            if (line && line[1]) wf("PPPOE %s", line + 1);
        }
        if ((dir_tick++ % 5) == 0) {
            dump_dir("/ram");
            dump_dir("/ram/pckg");
            dump_dir("/bndl");
            dump_dir("/sys/class/net");
            dump_dir("/flash/rw/store");
            dump_dir("/sys/bus/virtio/devices");
            if (read_file("/proc/net/dev", b, sizeof b) > 0) {
                char *l = strchr(b, '\n'); if (l) wf("NETDEV %s", l + 1);
            }
            if (read_file("/proc/net/route", b, sizeof b) > 0) {
                char *l = strchr(b, '\n'); if (l) wf("ROUTE %s", l + 1);
            }
            if (read_file("/proc/net/fib_trie", b, sizeof b) > 0) {
                char *p2 = b;
                int cnt = 0;
                while ((p2 = strstr(p2, "|-- ")) != NULL && cnt < 40) {
                    char *e = strchr(p2, '\n'); if (!e) break;
                    if (e - p2 < 60) { *e = 0; wf("ADDR %s\n", p2 + 4); cnt++; }
                    p2 = e + 1;
                }
            }
        }
        if (logfd >= 0) {
            char lb[300];
            for (int k = 0; k < 8; k++) {
                ssize_t r = read(logfd, lb, sizeof lb);
                if (r <= 0) break;
                w("LOG: "); out(lb, (int)r); w("\n");
            }
        }
        wf("MONEND t=%ld\n", now_ms());
        sleep(2);
    }
}
