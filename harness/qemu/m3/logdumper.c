/* wp12l milestone-3: dump the official logring device over the same
 * virtio-serial port the monitor uses (prefix LOG:). Observation only. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <poll.h>

static int wait_open(const char *p, int flags, int tries) {
    for (int i = 0; i < tries; i++) {
        int fd = open(p, flags);
        if (fd >= 0) return fd;
        usleep(100000);
    }
    return -1;
}
static void put(int fd, const char *s, int n) { if (fd >= 0) { ssize_t r = write(fd, s, n); (void)r; } }
int main(void) {
    int ofd = wait_open("/dev/vport0p1", O_WRONLY | O_NONBLOCK, 600);
    if (ofd < 0) ofd = wait_open("/dev/console", O_WRONLY | O_NOCTTY, 1);
    int lfd = wait_open("/dev/logring", O_RDONLY | O_NONBLOCK, 600);
    char st[128];
    int n = snprintf(st, sizeof st, "LOG: start logring_fd=%d out_fd=%d\n", lfd, ofd);
    put(ofd, st, n);
    if (lfd < 0) { put(ofd, "LOG: no /dev/logring\n", 21); return 1; }
    for (;;) {
        struct pollfd pf = { .fd = lfd, .events = POLLIN };
        if (poll(&pf, 1, 1000) <= 0) continue;
        char buf[400];
        ssize_t r = read(lfd, buf, sizeof buf);
        if (r <= 0) continue;
        put(ofd, "LOG: ", 5);
        put(ofd, buf, (int)r);
        put(ofd, "\n", 1);
    }
}
