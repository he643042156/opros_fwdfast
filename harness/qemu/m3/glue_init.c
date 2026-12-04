/* wp12l milestone-3: AArch64 initramfs glue that reproduces the stock
 * RouterOS first-stage environment on the official 5.6.3 kernel.
 *
 * Layout: /flash = official CHR ext4 disk (rw), /system = official
 * 7.26beta7 rootfs squashfs loop-mounted from /flash/var/pdb/system/image.
 * The RouterOS userland expects a writable rootfs for console sockets and
 * state, so an overlayfs (lower=/system, upper/work on the ext4) is mounted
 * at /overlay and becomes the chroot for /sbin/sysinit. Runtime mounts
 * (/sys,/proc,/dev,/ram,/flash) are bind-mounted into the chroot.
 * All guest writes are disposable (QEMU snapshot). */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <stdarg.h>
#include <signal.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/mount.h>
#include <sys/syscall.h>
#include <sys/ioctl.h>
#include <sys/reboot.h>
#include <sys/wait.h>
#include <sys/sysmacros.h>
#include <linux/loop.h>

#ifndef LOOP_SET_OFFSET
#define LOOP_SET_OFFSET 0x4C08
#endif
#ifndef LOOP_CTL_GET_FREE
#define LOOP_CTL_GET_FREE 0x4C82
#endif
#ifndef LOOP_SET_STATUS64
#define LOOP_SET_STATUS64 0x4C04
#endif

static int cons = -1;
static void msg(const char *s) { if (cons >= 0) { ssize_t w = write(cons, s, strlen(s)); (void)w; } }
static void msgf(const char *f, ...) {
    char b[512]; va_list ap; va_start(ap, f);
    int n = vsnprintf(b, sizeof b, f, ap); va_end(ap);
    if (n > 0) { ssize_t w = write(cons, b, n < 511 ? n : 511); (void)w; }
}
static int try_mount(const char *src, const char *tgt, const char *fs,
                     unsigned long fl, const char *data) {
    int r = mount(src, tgt, fs, fl, data);
    msgf("GLUE: mount %s -> %s (%s) %s\n", src ? src : "none", tgt,
         fs ? fs : "move", r == 0 ? "ok" : "FAIL");
    if (r) msgf("GLUE:   errno=%d %s\n", errno, strerror(errno));
    return r;
}
static void mkdir_p(const char *p) {
    char b[256]; snprintf(b, sizeof b, "%s", p);
    for (char *c = b + 1; *c; c++) if (*c == '/') { *c = 0; mkdir(b, 0755); *c = '/'; }
    mkdir(b, 0755);
}
static int wait_for(const char *path, int tries, int ms) {
    for (int i = 0; i < tries; i++) {
        if (access(path, F_OK) == 0) return 0;
        usleep(ms * 1000);
    }
    return -1;
}
static int find_hsqs(int fd, long *off) {
    static unsigned char buf[1 << 20];
    int n = pread(fd, buf, sizeof buf, 0);
    if (n <= 0) return -1;
    for (int i = 0; i + 4 <= n; i++)
        if (buf[i] == 'h' && buf[i+1] == 's' && buf[i+2] == 'q' && buf[i+3] == 's') {
            *off = i; return 0;
        }
    return -1;
}
static int loop_mount(const char *imgpath, const char *imgtgt, unsigned long long off) {
    int ifd = open(imgpath, O_RDWR);
    if (ifd < 0) ifd = open(imgpath, O_RDONLY);
    if (ifd < 0) { msgf("GLUE: open image %s: %s\n", imgpath, strerror(errno)); return -1; }
    int cfd = open("/dev/loop-control", O_RDWR);
    if (cfd < 0) { msgf("GLUE: loop-control: %s\n", strerror(errno)); close(ifd); return -1; }
    int num = ioctl(cfd, LOOP_CTL_GET_FREE);
    if (num < 0) { msgf("GLUE: LOOP_CTL_GET_FREE: %s\n", strerror(errno)); close(cfd); close(ifd); return -1; }
    char ldp[32]; snprintf(ldp, sizeof ldp, "/dev/loop%d", num);
    int lfd = -1;
    for (int i = 0; i < 40; i++) { lfd = open(ldp, O_RDWR); if (lfd >= 0) break; usleep(50000); }
    if (lfd < 0) { msgf("GLUE: open %s: %s\n", ldp, strerror(errno)); close(cfd); close(ifd); return -1; }
    int r1 = ioctl(lfd, LOOP_SET_FD, ifd);
    msgf("GLUE: LOOP_SET_FD %s\n", r1 ? "FAIL" : "ok");
    struct loop_info64 li; memset(&li, 0, sizeof li);
    li.lo_offset = off;
    li.lo_flags = LO_FLAGS_READ_ONLY;
    strncpy((char *)li.lo_file_name, imgpath, sizeof(li.lo_file_name) - 1);
    int r2 = ioctl(lfd, LOOP_SET_STATUS64, &li);
    msgf("GLUE: LOOP_SET_STATUS64 off=0x%llx %s\n", off, r2 ? "FAIL" : "ok");
    int r = try_mount(ldp, imgtgt, "squashfs", MS_RDONLY, "");
    close(lfd); close(cfd); close(ifd);
    return r;
}
static void link_pkgs(const char *root) {
    char dir[128]; snprintf(dir, sizeof dir, "%s/bndl", root);
    DIR *d = opendir(dir);
    if (!d) { msg("GLUE: no bndl dir\n"); return; }
    mkdir("/bndl", 0755);
    struct dirent *de; int n = 0;
    while ((de = readdir(d))) {
        if (de->d_name[0] == '.') continue;
        char tgt[300], lnk[280];
        snprintf(tgt, sizeof tgt, "%s/bndl/%s", root, de->d_name);
        snprintf(lnk, sizeof lnk, "/bndl/%s", de->d_name);
        int r = symlink(tgt, lnk); (void)r; n++;
    }
    closedir(d); msgf("GLUE: /bndl links %d\n", n);
}
static volatile sig_atomic_t got_sig;
static void on_sig(int s) { got_sig = s; }

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    cons = open("/dev/console", O_WRONLY | O_NOCTTY);
    if (cons < 0) cons = 2;
    msg("GLUE: start\n");
    mkdir("/dev", 0755); mkdir("/proc", 0755); mkdir("/sys", 0755); mkdir("/ram", 0755);
    try_mount("devtmpfs", "/dev", "devtmpfs", 0, "");
    try_mount("proc", "/proc", "proc", 0, "");
    try_mount("sysfs", "/sys", "sysfs", 0, "");
    try_mount("tmpfs", "/ram", "tmpfs", 0, "");
    /* First file-based module load comes from the initramfs rootfs; the
       official virtio_net module then gives the userspace a NIC. */
    {
        int mfd = open("/modules/virtio_net.ko", O_RDONLY);
        if (mfd >= 0) {
            long r = syscall(SYS_finit_module, mfd, "", 0);
            msgf("GLUE: finit_module initramfs virtio_net -> %ld (%s)\n",
                 r, (r < 0) ? strerror(errno) : "ok");
            close(mfd);
        } else msg("GLUE: no /modules/virtio_net.ko\n");
    }
    if (wait_for("/dev/vda", 100, 100)) msg("GLUE: /dev/vda did not appear\n");
    else msg("GLUE: /dev/vda present\n");
    if (access("/dev/root-disk", F_OK) != 0) {
        int r = symlink("/dev/vda", "/dev/root-disk");
        msgf("GLUE: /dev/root-disk -> /dev/vda %s\n", r == 0 ? "ok" : "FAIL");
    }
    mkdir("/flash", 0755);
    if (try_mount("/dev/vda2", "/flash", "ext4", 0, "") != 0)
        try_mount("/dev/vda", "/flash", "ext4", 0, "");
    mkdir("/flash/boot", 0755);
    try_mount("/dev/vda1", "/flash/boot", "vfat", MS_RDONLY, "");
    const char *img = "/flash/var/pdb/system/image";
    int fd = open(img, O_RDONLY); long off = -1;
    if (fd < 0) msgf("GLUE: open %s: %s\n", img, strerror(errno));
    else if (find_hsqs(fd, &off) != 0) msg("GLUE: no hsqs magic in image\n");
    else msgf("GLUE: image hsqs at 0x%lx\n", off);
    mkdir("/system", 0755);
    if (fd >= 0 && off >= 0) loop_mount(img, "/system", (unsigned long long)off);
    if (fd >= 0) close(fd);
    {
        const char *vko = "/system/lib/modules/5.6.3/kernel/drivers/net/virtio_net.ko";
        int mfd = open(vko, O_RDONLY);
        if (mfd >= 0) {
            long r = syscall(SYS_finit_module, mfd, "", 0);
            msgf("GLUE: finit_module %s -> %ld (%s)\n", vko, r,
                 (r < 0) ? strerror(errno) : "ok");
            close(mfd);
        } else msgf("GLUE: open %s: %s\n", vko, strerror(errno));
    }
    if (access("/system/sbin/sysinit", F_OK) != 0) {
        msg("GLUE: /system/sbin/sysinit missing, parked\n");
        for (;;) pause();
    }
    /* Plain bind layout (stable on the official 5.6.3 kernel). */
    char root[64]; snprintf(root, sizeof root, "/system");
    link_pkgs(root);
    {
        char p[160];
        snprintf(p, sizeof p, "%s/sys", root); mkdir_p(p);
        snprintf(p, sizeof p, "%s/proc", root); mkdir_p(p);
        snprintf(p, sizeof p, "%s/dev", root); mkdir_p(p);
        snprintf(p, sizeof p, "%s/ram", root); mkdir_p(p);
        snprintf(p, sizeof p, "%s/flash", root); mkdir_p(p);
        snprintf(p, sizeof p, "%s/sys", root); try_mount("/sys", p, NULL, MS_BIND, NULL);
        snprintf(p, sizeof p, "%s/proc", root); try_mount("/proc", p, NULL, MS_BIND, NULL);
        snprintf(p, sizeof p, "%s/dev", root); try_mount("/dev", p, NULL, MS_BIND, NULL);
        snprintf(p, sizeof p, "%s/ram", root); try_mount("/ram", p, NULL, MS_BIND, NULL);
        snprintf(p, sizeof p, "%s/flash", root); try_mount("/flash", p, NULL, MS_BIND, NULL);
        snprintf(p, sizeof p, "%s/dev/pts", root); mkdir_p(p);
        try_mount("devpts", p, "devpts", 0, "newinstance,ptmxmode=0666,mode=0620");
        snprintf(p, sizeof p, "%s/dev/log", root); mkdir_p(p);
        snprintf(p, sizeof p, "%s/dev/fd", root);
        if (access(p, F_OK) != 0) { int r = symlink("/proc/self/fd", p); (void)r; }
        snprintf(p, sizeof p, "%s/dev/pts/ptmx", root);
        if (access(p, F_OK) == 0) {
            char q[160]; snprintf(q, sizeof q, "%s/dev/ptmx", root);
            int r = unlink(q); (void)r;
            r = symlink("pts/ptmx", q); (void)r;
            msgf("GLUE: dev/ptmx -> pts/ptmx %s\n", r == 0 ? "ok" : "FAIL");
        }
        snprintf(p, sizeof p, "%s/ram/pckg", root); mkdir_p(p);
        snprintf(p, sizeof p, "%s/ram/mounted", root);
        int wfd = open(p, O_CREAT | O_WRONLY, 0644); if (wfd >= 0) close(wfd);
    }
    if (access("/monitor", X_OK) == 0) {
        pid_t mp = fork();
        if (mp == 0) { execl("/monitor", "monitor", (char *)NULL); _exit(1); }
        msgf("GLUE: monitor pid %d\n", (int)mp);
    }
    if (access("/logdumper", X_OK) == 0) {
        pid_t lp = fork();
        if (lp == 0) { execl("/logdumper", "logdumper", (char *)NULL); _exit(1); }
        msgf("GLUE: logdumper pid %d\n", (int)lp);
    }
    if (access("/debug-loader", F_OK) == 0) {
        pid_t lp = fork();
        if (lp == 0) {
            if (chroot(root) != 0) msgf("GLUE: dbg chroot: %s\n", strerror(errno));
            if (chdir("/") != 0) msgf("GLUE: dbg chdir: %s\n", strerror(errno));
            int nfd = open("/dev/null", O_RDONLY);
            if (nfd >= 0) { dup2(nfd, 0); if (nfd > 2) close(nfd); }
            dup2(cons, 1); dup2(cons, 2);
            execl("/nova/bin/loader", "loader", (char *)NULL);
            msgf("GLUE: dbg exec loader failed: %s\n", strerror(errno));
            _exit(127);
        }
        msgf("GLUE: debug-loader pid %d, sysinit skipped\n", (int)lp);
        for (;;) pause();
    }
    msgf("GLUE: layout ready (root=%s), starting sysinit\n", root);
    pid_t pid = fork();
    if (pid == 0) {
        char *ev[] = { "HOME=/", "TERM=linux",
                       "PATH=/bin:/sbin:/usr/bin:/usr/sbin",
                       "LD_LIBRARY_PATH=/lib", NULL };
        if (access("/init_tracer", X_OK) == 0) {
            char *av[] = { "init_tracer", root, "/sbin/sysinit", "start", NULL };
            execve("/init_tracer", av, ev);
        }
        if (chroot(root) != 0)
            msgf("GLUE: chroot %s failed: %s\n", root, strerror(errno));
        if (chdir("/") != 0)
            msgf("GLUE: chdir / after chroot failed: %s\n", strerror(errno));
        {
            char *av[] = { "sysinit", "start", NULL };
            execve("/sbin/sysinit", av, ev);
        }
        msgf("GLUE: exec sysinit failed: %s\n", strerror(errno));
        _exit(127);
    }
    msgf("GLUE: sysinit pid %d, PID1 parked\n", (int)pid);
    struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_handler = on_sig;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL); sigaction(SIGWINCH, &sa, NULL); sigaction(SIGCHLD, &sa, NULL);
    for (;;) {
        pause();
        if (got_sig == SIGINT) { msg("GLUE: SIGINT reboot\n"); sync(); reboot(RB_AUTOBOOT); }
        if (got_sig == SIGWINCH) { msg("GLUE: SIGWINCH poweroff\n"); sync(); reboot(RB_POWER_OFF); }
        got_sig = 0;
        while (waitpid(-1, NULL, WNOHANG) > 0);
    }
}
