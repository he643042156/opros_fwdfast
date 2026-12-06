// SPDX-License-Identifier: GPL-2.0
/*
 * PID 1 for the "run the original RouterOS userland" test.
 *
 * Mounts the RouterOS rootfs image (virtio /dev/vdb, ext4 copy of the NPK
 * rootfs) at /ros, bind-mounts the kernel filesystems, chroots into it and
 * execs a 32-bit RouterOS ELF (default /nova/bin/mproxy).  Everything the
 * binary prints goes to the serial console, so the missing kernel interfaces
 * show up as syscall errors.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <dirent.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/ptrace.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/resource.h>
#include <net/if.h>
#include <net/route.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <elf.h>
#include <linux/ppp-ioctl.h>
#include <signal.h>
#include <stdint.h>
#include <stdbool.h>
#include <limits.h>
#include <unistd.h>

#include "roscli.h"

static void msg(const char *s)
{
	ssize_t r = write(1, s, strlen(s));
	(void) r;
}

static void mount_or_die(const char *src, const char *tgt, const char *type,
			 unsigned long flags, const char *data)
{
	mkdir(tgt, 0755);
	if (mount(src, tgt, type, flags, data) != 0) {
		msg("compat: mount ");
		msg(tgt);
		msg(" failed: ");
		msg(strerror(errno));
		msg("\n");
	}
}

static const char *cmdline_val(const char *key)
{
	/* Real-board command lines exceed 512 bytes; truncating them loses
	 * late keys such as ros.insmodlate. */
	static char buf[2048];
	int fd = open("/proc/cmdline", O_RDONLY);
	if (fd < 0) {
		return NULL;
	}
	ssize_t n = read(fd, buf, sizeof(buf) - 1);
	close(fd);
	if (n <= 0) {
		return NULL;
	}
	buf[n] = 0;
	size_t kl = strlen(key);
	for (char *p = buf; *p; p++) {
		if (strncmp(p, key, kl) == 0 && p[kl] == '=') {
			char *v = p + kl + 1;
			char *e = v;
			while (*e && *e != ' ' && *e != '\n') {
				e++;
			}
			*e = 0;
			return v;
		}
	}
	return NULL;
}

/* ---- a tiny syscall tracer for the 32-bit RouterOS binaries ---------- */
struct arm_regs32 {
	uint32_t r[18];
};

static int mem_read(pid_t pid, unsigned long addr, void *buf, size_t len)
{
	char p[64];
	snprintf(p, sizeof(p), "/proc/%d/mem", (int) pid);
	int fd = open(p, O_RDONLY);
	if (fd < 0) {
		return -1;
	}
	ssize_t n = pread(fd, buf, len, (off_t) addr);
	close(fd);
	return n == (ssize_t) len ? 0 : -1;
}

static void mem_str(pid_t pid, unsigned long addr, char *out, size_t len)
{
	size_t i = 0;
	out[0] = 0;
	while (i + 1 < len) {
		char c;
		if (mem_read(pid, addr + i, &c, 1) != 0 || c == 0) {
			break;
		}
		out[i++] = c;
	}
	out[i] = 0;
}

static const char *sys_name(int nr)
{
	switch (nr) {
	case 3: return "read";
	case 4: return "write";
	case 5: return "open";
	case 6: return "close";
	case 19: return "lseek";
	case 33: return "access";
	case 46: return "ftruncate";
	case 54: return "ioctl";
	case 180: return "pread64";
	case 181: return "pwrite64";
	case 195: return "stat64";
	case 196: return "lstat64";
	case 197: return "fstat64";
	case 106: return "stat";
	case 107: return "lstat";
	case 281: return "socket";
	case 282: return "bind";
	case 283: return "connect";
	case 284: return "listen";
	case 285: return "accept";
	case 288: return "socketpair";
	case 289: return "send";
	case 290: return "sendto";
	case 291: return "recv";
	case 292: return "recvfrom";
	case 294: return "setsockopt";
	case 296: return "sendmsg";
	case 297: return "recvmsg";
	case 322: return "openat";
	case 384: return "getrandom";
	default: return NULL;
	}
}

static int traced_count;
static pid_t traced_pid[32];
static int traced_enter[32];
static int traced_match[32];
static int traced_checks[32];
static int traced_sys[32];
static char trace_comm[64];

static int traced_is_match(pid_t p)
{
	char path[64], buf[64];
	int fd;
	ssize_t n;

	if (!trace_comm[0])
		return 1;
	snprintf(path, sizeof(path), "/proc/%d/comm", (int)p);
	fd = open(path, O_RDONLY);
	if (fd < 0)
		return 0;
	n = read(fd, buf, sizeof(buf) - 1);
	close(fd);
	if (n <= 0)
		return 0;
	buf[n] = 0;
	char *nl = strchr(buf, '\n');
	if (nl)
		*nl = 0;
	return strcmp(buf, trace_comm) == 0;
}

static int traced_slot(pid_t p)
{
	for (int i = 0; i < traced_count; i++) {
		if (traced_pid[i] == p) {
			return i;
		}
	}
	if (traced_count < 32) {
		traced_pid[traced_count] = p;
		traced_enter[traced_count] = 1;
		traced_match[traced_count] = traced_is_match(p);
		traced_checks[traced_count] = 0;
		/* In filtered mode only the target gets syscall stops; every
		 * other task runs with PTRACE_CONT to avoid slowing startup. */
		traced_sys[traced_count] = traced_match[traced_count] ? 1 :
			(trace_comm[0] ? 0 : 1);
		return traced_count++;
	}
	return -1;
}

static void traced_drop(pid_t p)
{
	for (int i = 0; i < traced_count; i++) {
		if (traced_pid[i] == p) {
			traced_pid[i] = traced_pid[traced_count - 1];
			traced_enter[i] = traced_enter[traced_count - 1];
			traced_match[i] = traced_match[traced_count - 1];
			traced_checks[i] = traced_checks[traced_count - 1];
			traced_sys[i] = traced_sys[traced_count - 1];
			traced_count--;
			return;
		}
	}
}

static void traced_dump_signal(pid_t w, int sig)
{
	struct arm_regs32 regs;
	struct iovec iov = { &regs, sizeof(regs) };
	siginfo_t si = { 0 };
	char line[256];

	if (ptrace(PTRACE_GETREGSET, w, (void *) (long) NT_PRSTATUS, &iov) != 0) {
		return;
	}
	ptrace(PTRACE_GETSIGINFO, w, 0, &si);
	snprintf(line, sizeof(line),
		 "[trace %d] FAULT sig=%d code=%d pc=%08x lr=%08x sp=%08x "
		 "r0=%08x r1=%08x r2=%08x r3=%08x r7=%08x\n",
		 (int) w, sig, si.si_code, regs.r[15], regs.r[14], regs.r[13],
		 regs.r[0], regs.r[1], regs.r[2], regs.r[3], regs.r[7]);
	msg(line);
}

static void traced_set_options(pid_t p)
{
	ptrace(PTRACE_SETOPTIONS, p, NULL,
	       (void *) (long) (PTRACE_O_TRACESYSGOOD | PTRACE_O_TRACEFORK |
				PTRACE_O_TRACEVFORK | PTRACE_O_TRACECLONE |
				PTRACE_O_TRACEEXEC));
}

static void traced_resume(pid_t w, int slot, int sig)
{
	int req = traced_sys[slot] ? PTRACE_SYSCALL : PTRACE_CONT;

	ptrace(req, w, NULL, sig ? (void *) (long) sig : NULL);
}

static int run_traced(char *const argv[], char *const envp[])
{
	pid_t pid = fork();
	if (pid == 0) {
		ptrace(PTRACE_TRACEME, 0, NULL, NULL);
		execve(argv[0], argv, envp);
		_exit(127);
	}
	int status;
	waitpid(pid, &status, 0);
	traced_set_options(pid);
	{
		int s0 = traced_slot(pid);

		if (s0 >= 0)
			traced_resume(pid, s0, 0);
	}
	while (traced_count > 0) {
		pid_t w = waitpid(-1, &status, __WALL);
		if (w < 0) {
			break;
		}
		int slot = traced_slot(w);
		if (slot < 0) {
			continue;
		}
		if (WIFEXITED(status) || WIFSIGNALED(status)) {
			char l[96];
			if (WIFEXITED(status)) {
				snprintf(l, sizeof(l), "[trace %d] exit %d\n", (int) w,
					 WEXITSTATUS(status));
			} else {
				snprintf(l, sizeof(l), "[trace %d] signal %d\n", (int) w,
					 WTERMSIG(status));
			}
			msg(l);
			traced_drop(w);
			continue;
		}
		if (!WIFSTOPPED(status)) {
			continue;
		}
		int sig = WSTOPSIG(status);
		if (sig == SIGTRAP) {
			int event = status >> 16;
			if (event == PTRACE_EVENT_FORK || event == PTRACE_EVENT_VFORK ||
			    event == PTRACE_EVENT_CLONE) {
				unsigned long np = 0;
				if (ptrace(PTRACE_GETEVENTMSG, w, NULL, &np) == 0) {
					int nslot = traced_slot((pid_t) np);

					if (nslot >= 0) {
						traced_set_options((pid_t) np);
						if (trace_comm[0]) {
							traced_match[nslot] =
								traced_is_match((pid_t) np);
							traced_sys[nslot] =
								traced_match[nslot] ? 1 : 0;
						}
						traced_resume((pid_t) np, nslot, 0);
					}
					char l[96];
					snprintf(l, sizeof(l), "[trace %d] forked %lu\n",
						 (int) w, np);
					msg(l);
				}
			} else if (event == PTRACE_EVENT_EXEC) {
				if (trace_comm[0]) {
					traced_match[slot] = traced_is_match(w);
					traced_sys[slot] = traced_match[slot] ? 1 : 0;
				}
			}
			traced_resume(w, slot, 0);
			continue;
		}
		if (sig != (SIGTRAP | 0x80)) {
			if (sig == SIGSEGV || sig == SIGABRT || sig == SIGBUS ||
			    sig == SIGILL || sig == SIGFPE) {
				traced_dump_signal(w, sig);
			}
			/* suppress the initial SIGSTOP of a freshly forked child */
			traced_resume(w, slot, sig == SIGSTOP ? 0 : sig);
			continue;
		}
		if (!traced_sys[slot]) {
			traced_resume(w, slot, 0);
			continue;
		}
		struct arm_regs32 regs;
		struct iovec iov = { &regs, sizeof(regs) };
		if (ptrace(PTRACE_GETREGSET, w, (void *) (long) NT_PRSTATUS,
			   &iov) != 0) {
			ptrace(PTRACE_SYSCALL, w, NULL, NULL);
			continue;
		}
		int nr = (int) regs.r[7];
		long ret = (long) regs.r[0];
		const char *nm = sys_name(nr);
		if (trace_comm[0] && !traced_match[slot]) {
			traced_resume(w, slot, 0);
			continue;
		}
		if (!nm) {
			slot = traced_slot(w);
			traced_enter[slot] = !traced_enter[slot];
			traced_resume(w, slot, 0);
			continue;
		}
		char line[420];
		if (traced_enter[slot]) {
			char s1[256] = "";
			if (nr == 5 || nr == 33 || nr == 195 || nr == 196 ||
			    nr == 106 || nr == 107) {
				mem_str(w, regs.r[0], s1, sizeof(s1));
			} else if (nr == 322) {
				mem_str(w, regs.r[1], s1, sizeof(s1));
			}
			switch (nr) {
			case 5:
				snprintf(line, sizeof(line),
					 "[trace %d] open(\"%s\", %#lx, %#lx)\n",
					 (int) w, s1, (unsigned long) regs.r[1],
					 (unsigned long) regs.r[2]);
				break;
			case 322:
				snprintf(line, sizeof(line),
					 "[trace %d] openat(%d, \"%s\", %#lx, %#lx)\n",
					 (int) w, (int) regs.r[0], s1,
					 (unsigned long) regs.r[2],
					 (unsigned long) regs.r[3]);
				break;
			case 33:
			case 195:
			case 196:
			case 106:
			case 107:
				snprintf(line, sizeof(line),
					 "[trace %d] %s(\"%s\", %#lx)\n", (int) w, nm,
					 s1, (unsigned long) regs.r[1]);
				break;
			case 54:
				snprintf(line, sizeof(line),
					 "[trace %d] ioctl(%d, %#lx, %#lx)\n",
					 (int) w, (int) regs.r[0],
					 (unsigned long) regs.r[1],
					 (unsigned long) regs.r[2]);
				break;
			case 3:
			case 4:
				if (nr == 4 && regs.r[2] > 0 && regs.r[2] < 200) {
					char ws[201];
					size_t wl = regs.r[2];

					mem_read(w, regs.r[1], ws, wl);
					ws[wl] = 0;
					for (size_t wi = 0; wi < wl; wi++)
						if (ws[wi] < 0x20 || ws[wi] > 0x7e)
							ws[wi] = '.';
					snprintf(line, sizeof(line),
						 "[trace %d] write(%d, \"%s\", %lu)\n",
						 (int) w, (int) regs.r[0], ws,
						 (unsigned long) regs.r[2]);
					break;
				}
				snprintf(line, sizeof(line),
					 "[trace %d] %s(%d, %#lx, %lu)\n",
					 (int) w, nm, (int) regs.r[0],
					 (unsigned long) regs.r[1],
					 (unsigned long) regs.r[2]);
				break;
			case 180:	/* pread64 */
			case 181:	/* pwrite64 */
				snprintf(line, sizeof(line),
					 "[trace %d] %s(%d, %#lx, %lu, off=%#lx:%#lx)\n",
					 (int) w, nm, (int) regs.r[0],
					 (unsigned long) regs.r[1],
					 (unsigned long) regs.r[2],
					 (unsigned long) regs.r[3],
					 (unsigned long) regs.r[4]);
				break;
			case 19:	/* lseek */
			case 46:	/* ftruncate */
				snprintf(line, sizeof(line),
					 "[trace %d] %s(%d, %#lx)\n", (int) w, nm,
					 (int) regs.r[0],
					 (unsigned long) regs.r[1]);
				break;
			case 281:	/* socket(domain, type, protocol) */
			case 288:	/* socketpair */
				snprintf(line, sizeof(line),
					 "[trace %d] %s(%ld, %ld, %ld)\n",
					 (int) w, nm, (long) regs.r[0],
					 (long) regs.r[1], (long) regs.r[2]);
				break;
			case 282:	/* bind(fd, sockaddr, len) */
			case 283: {	/* connect(fd, sockaddr, len) */
				unsigned long sa = regs.r[1], len = regs.r[2];
				uint16_t port = 0;
				uint32_t addr = 0;

				s1[0] = 0;
				if (len >= 3) {
					uint16_t family = 0;

					mem_read(w, sa, &family, sizeof(family));
					if (family == 1 && len > 2) {
						mem_str(w, sa + 2, s1, sizeof(s1));
					} else if (family == 2 && len >= 8) {
						mem_read(w, sa + 2, &port, 2);
						mem_read(w, sa + 4, &addr, 4);
						snprintf(s1, sizeof(s1), "%u.%u.%u.%u:%u",
							 addr & 0xff, (addr >> 8) & 0xff,
							 (addr >> 16) & 0xff, addr >> 24,
							 ((port & 0xff) << 8) | (port >> 8));
					}
				}
				snprintf(line, sizeof(line),
					 "[trace %d] %s(%d, \"%s\", %lu)\n",
					 (int) w, nm, (int) regs.r[0], s1, len);
				break;
			}
			case 284:	/* listen(fd, backlog) */
			case 285:	/* accept */
				snprintf(line, sizeof(line),
					 "[trace %d] %s(%d, %ld, %#lx)\n",
					 (int) w, nm, (int) regs.r[0],
					 (long) regs.r[1],
					 (unsigned long) regs.r[2]);
				break;
			case 294:	/* setsockopt(fd, level, name, val, len) */
				snprintf(line, sizeof(line),
					 "[trace %d] %s(%d, %ld, %ld, %#lx, %lu)\n",
					 (int) w, nm, (int) regs.r[0],
					 (long) regs.r[1], (long) regs.r[2],
					 (unsigned long) regs.r[3],
					 (unsigned long) regs.r[4]);
				break;
			case 289:	/* send */
			case 290:	/* sendto */
			case 291:	/* recv */
			case 292:	/* recvfrom */
			case 296:	/* sendmsg */
			case 297:	/* recvmsg */
				snprintf(line, sizeof(line),
					 "[trace %d] %s(%d, %#lx, %lu, %#lx)\n",
					 (int) w, nm, (int) regs.r[0],
					 (unsigned long) regs.r[1],
					 (unsigned long) regs.r[2],
					 (unsigned long) regs.r[3]);
				break;
			default:
				snprintf(line, sizeof(line), "[trace %d] %s()\n",
					 (int) w, nm);
				break;
			}
			msg(line);
			traced_enter[slot] = 0;
		} else {
			snprintf(line, sizeof(line), "[trace %d]   -> %ld\n",
				 (int) w, ret);
			msg(line);
			traced_enter[slot] = 1;
		}
		traced_resume(w, slot, 0);
	}
	return 0;
}

static void dump_procs(void)
{
	DIR *d = opendir("/proc");
	struct dirent *de;
	char path[128];
	char buf[512];
	msg("compat: processes\n");
	if (!d) {
		return;
	}
	while ((de = readdir(d))) {
		if (de->d_name[0] < '0' || de->d_name[0] > '9') {
			continue;
		}
		snprintf(path, sizeof(path), "/proc/%s/comm", de->d_name);
		int fd = open(path, O_RDONLY);
		if (fd < 0) {
			continue;
		}
		ssize_t n = read(fd, buf, sizeof(buf) - 1);
		close(fd);
		if (n <= 0) {
			continue;
		}
		buf[n] = 0;
		char *nl = strchr(buf, '\n');
		if (nl) {
			*nl = 0;
		}
		msg("  ");
		msg(de->d_name);
		msg(" ");
		msg(buf);
		snprintf(path, sizeof(path), "/proc/%s/wchan", de->d_name);
		fd = open(path, O_RDONLY);
		if (fd >= 0) {
			n = read(fd, buf, sizeof(buf) - 1);
			close(fd);
			if (n > 0) {
				buf[n] = 0;
				msg(" wchan=");
				msg(buf);
			}
		}
		snprintf(path, sizeof(path), "/proc/%s/fd", de->d_name);
		DIR *fdd = opendir(path);
		if (fdd) {
			struct dirent *fe;
			msg(" fds:");
			while ((fe = readdir(fdd))) {
				if (fe->d_name[0] == '.') {
					continue;
				}
				char lp[160];
				char lpath[256];
				snprintf(lp, sizeof(lp), "%s/%s", path, fe->d_name);
				ssize_t ln = readlink(lp, lpath, sizeof(lpath) - 1);
				if (ln > 0) {
					lpath[ln] = 0;
					msg(" ");
					msg(fe->d_name);
					msg("=");
					msg(lpath);
				}
			}
			closedir(fdd);
		}
		msg("\n");
	}
	closedir(d);
}

static void dump_elf(const char *path)
{
	int fd = open(path, O_RDONLY);
	unsigned char h[64];
	ssize_t n;
	if (fd < 0) {
		msg("compat: cannot open ELF\n");
		return;
	}
	n = read(fd, h, sizeof(h));
	close(fd);
	if (n < 20) {
		return;
	}
	char line[160];
	snprintf(line, sizeof(line),
		 "compat: %s: magic=%02x%02x%02x%02x class=%u machine=%u type=%u\n",
		 path, h[0], h[1], h[2], h[3], h[4], h[18] | (h[19] << 8),
		 h[16] | (h[17] << 8));
	msg(line);
}

static void make_node(const char *path, mode_t mode, unsigned maj, unsigned min)
{
	if (mknod(path, mode, makedev(maj, min)) != 0 && errno != EEXIST) {
		msg("compat: mknod ");
		msg(path);
		msg(" failed: ");
		msg(strerror(errno));
		msg("\n");
	}
}

/*
 * Mirror a misc device registered by a module into the chroot's /ros/dev.
 * devtmpfs does not reliably create the node here (the chroot has a plain
 * /dev directory), but /proc/misc always carries the dynamic minor.
 */
static void make_misc_node(const char *path, const char *name, mode_t mode)
{
	FILE *f = fopen("/proc/misc", "r");
	char line[128];

	if (!f)
		return;
	while (fgets(line, sizeof(line), f)) {
		unsigned int minor;
		char nm[64];

		if (sscanf(line, "%u %63s", &minor, nm) != 2)
			continue;
		if (strcmp(nm, name) != 0)
			continue;
		make_node(path, S_IFCHR | mode, 10, minor);
		msg("compat: created ");
		msg(path);
		msg("\n");
		break;
	}
	fclose(f);
}

/*
 * Native-driver path: when the original 5.6.3 .ko files provide /dev/util,
 * /dev/jiffies, ... (reference-kernel A/B boot), devtmpfs creates the nodes in
 * our /dev but the chroot's /ros/dev is a plain directory.  Mirror whatever the
 * drivers registered so the RouterOS daemons find the same device nodes they
 * would find under the real sysinit (which mounts devtmpfs at /dev).
 */
static void mirror_dev_nodes(void)
{
	static const char *names[] = {
		"util", "flash", "jiffies", "rb", "ticker", "watchdog",
		"fast_path_rps", "fast_path_sniffer", "addrlist", "vrrp",
		"log0", "log244", "btest",
		"vport0p1", "vport0p0", "vport1p1", "vport1p0", NULL
	};
	int i;

	mkdir("/ros/dev", 0755);
	{
		DIR *d = opendir("/dev");
		struct dirent *de;

		if (d) {
			while ((de = readdir(d))) {
				if (strstr(de->d_name, "vport")) {
					msg("compat: host /dev/");
					msg(de->d_name);
					msg("\n");
				}
			}
			closedir(d);
		}
	}
	for (i = 0; names[i]; i++) {
		char host[64], chroot_path[64];
		struct stat st;

		snprintf(host, sizeof(host), "/dev/%s", names[i]);
		snprintf(chroot_path, sizeof(chroot_path), "/ros/dev/%s", names[i]);
		if (stat(host, &st) != 0 || !S_ISCHR(st.st_mode))
			continue;
		if (stat(chroot_path, &st) == 0)
			continue;
		if (stat(host, &st) != 0)
			continue;
		make_node(chroot_path, S_IFCHR | 0600, major(st.st_rdev),
			  minor(st.st_rdev));
		msg("compat: mirrored /dev/");
		msg(names[i]);
		msg(" into the chroot\n");
	}
}

static void setup_coredump(void)
{
	struct rlimit rl = { RLIM_INFINITY, RLIM_INFINITY };
	int fd;

	fd = open("/proc/sys/kernel/core_pattern", O_WRONLY);
	if (fd >= 0) {
		const char *pat = "/core.%e.%p\n";

		if (write(fd, pat, strlen(pat)) < 0)
			msg("compat: cannot set core_pattern\n");
		close(fd);
	}
	fd = open("/proc/sys/kernel/core_uses_pid", O_WRONLY);
	if (fd >= 0) {
		if (write(fd, "0\n", 2) < 0)
			msg("compat: cannot set core_uses_pid\n");
		close(fd);
	}
	setrlimit(RLIMIT_CORE, &rl);
	msg("compat: core dumps -> /core.%e.%p\n");
}

/* Configure address / route / up state on an already existing netdev.
 * The defaults are the QEMU user-net values; real hardware overrides them
 * with ros.ip / ros.netmask / ros.gw on the kernel command line. */
static void configure_net_addr(const char *ifname)
{
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	struct ifreq ifr;
	struct sockaddr_in *sin;
	struct rtentry rt;
	/* cmdline_val() hands back a pointer into one static buffer, so every
	 * lookup overwrites the previous value.  Copy each one out first or
	 * inet_pton() sees "10.0.2.15 ros.netmask=..." and SIOCSIFADDR sets
	 * 0.0.0.0 without reporting an error. */
	char ipb[32], nmb[32], gwb[32];
	const char *ip, *nm, *gw;
	char line[128];

	ip = cmdline_val("ros.ip");
	snprintf(ipb, sizeof(ipb), "%s", ip ? ip : "10.0.2.15");
	nm = cmdline_val("ros.netmask");
	snprintf(nmb, sizeof(nmb), "%s", nm ? nm : "255.255.255.0");
	gw = cmdline_val("ros.gw");
	snprintf(gwb, sizeof(gwb), "%s", gw ? gw : "10.0.2.2");
	ip = ipb;
	nm = nmb;
	gw = gwb;
	if (fd < 0) {
		msg("compat: net socket failed\n");
		return;
	}
	memset(&ifr, 0, sizeof(ifr));
	strncpy(ifr.ifr_name, ifname, IFNAMSIZ - 1);
	sin = (struct sockaddr_in *)&ifr.ifr_addr;
	sin->sin_family = AF_INET;
	inet_pton(AF_INET, ip, &sin->sin_addr);
	if (ioctl(fd, SIOCSIFADDR, &ifr) != 0)
		msg("compat: netdev SIOCSIFADDR failed\n");
	memset(&ifr.ifr_addr, 0, sizeof(ifr.ifr_addr));
	sin = (struct sockaddr_in *)&ifr.ifr_netmask;
	sin->sin_family = AF_INET;
	inet_pton(AF_INET, nm, &sin->sin_addr);
	if (ioctl(fd, SIOCSIFNETMASK, &ifr) != 0)
		msg("compat: netdev SIOCSIFNETMASK failed\n");
	if (ioctl(fd, SIOCGIFFLAGS, &ifr) == 0) {
		ifr.ifr_flags |= IFF_UP | IFF_RUNNING;
		if (ioctl(fd, SIOCSIFFLAGS, &ifr) != 0)
			msg("compat: netdev SIOCSIFFLAGS failed\n");
	}
	memset(&rt, 0, sizeof(rt));
	sin = (struct sockaddr_in *)&rt.rt_gateway;
	sin->sin_family = AF_INET;
	inet_pton(AF_INET, gw, &sin->sin_addr);
	rt.rt_flags = RTF_UP | RTF_GATEWAY;
	rt.rt_dev = (char *)ifname;
	if (ioctl(fd, SIOCADDRT, &rt) != 0)
		msg("compat: netdev default route failed\n");

	/* Kernel loopback starts down in the initramfs; RouterOS marks the
	 * interface non-running until it is administratively up. */
	memset(&ifr, 0, sizeof(ifr));
	strncpy(ifr.ifr_name, "lo", IFNAMSIZ - 1);
	if (ioctl(fd, SIOCGIFFLAGS, &ifr) == 0) {
		ifr.ifr_flags |= IFF_UP | IFF_RUNNING;
		if (ioctl(fd, SIOCSIFFLAGS, &ifr) != 0)
			msg("compat: lo SIOCSIFFLAGS failed\n");
	}
	close(fd);
	snprintf(line, sizeof(line), "compat: netdev %s %s netmask %s gw %s\n",
		 ifname, ip, nm, gw);
	msg(line);
}

/*
 * ros.kroute=<prefix>[,<prefix>...]
 *
 * RouterOS 7 programs its route table through its own interface and only
 * mirrors *addresses* into the kernel; the kernel therefore has no connected
 * route for subnets the router itself configured.  Locally generated traffic
 * (the ping daemon, services) uses the kernel FIB, so it cannot reach those
 * subnets.  For the data-plane acceptance test this worker installs the
 * missing connected routes for the given prefixes on whatever interface
 * already carries an address inside the prefix -- the route a stock Linux
 * stack would have created for the same address.  It is off unless
 * ros.kroute is given.
 */
#define KROUTE_MAX 8
static struct {
	struct in_addr	net;
	struct in_addr	mask;
	struct in_addr	gw;
	bool		has_gw;
} kroutes[KROUTE_MAX];
static unsigned int kroute_count;

/* Specs: "DEST/PREFIX" (connected route on the interface whose address is
 * inside DEST/PREFIX) or "DEST/PREFIX>GATEWAY" (route via a gateway that is
 * on-link on one of the interfaces; used to route replies back through a
 * QEMU user-net/slirp NIC). */
static void kroute_parse(const char *spec)
{
	char buf[256];
	char *p, *save = NULL;

	snprintf(buf, sizeof(buf), "%s", spec);
	for (p = strtok_r(buf, ",", &save); p && kroute_count < KROUTE_MAX;
	     p = strtok_r(NULL, ",", &save)) {
		char *slash;
		char *gt = strchr(p, '>');
		struct in_addr net, mask, gw = { 0 };
		bool has_gw = false;
		unsigned int bits = 32;

		if (gt) {
			*gt = 0;
			if (inet_pton(AF_INET, gt + 1, &gw) != 1)
				continue;
			has_gw = true;
		}
		slash = strchr(p, '/');
		if (slash) {
			*slash = 0;
			bits = (unsigned int)atoi(slash + 1);
			if (bits > 32)
				bits = 32;
		}
		if (inet_pton(AF_INET, p, &net) != 1)
			continue;
		mask.s_addr = bits ? htonl(0xffffffffu << (32 - bits)) : 0;
		net.s_addr &= mask.s_addr;
		kroutes[kroute_count].net = net;
		kroutes[kroute_count].mask = mask;
		kroutes[kroute_count].gw = gw;
		kroutes[kroute_count].has_gw = has_gw;
		kroute_count++;
	}
}

static int kroute_add(const char *ifname, struct in_addr net,
		      struct in_addr mask, struct in_addr gw, bool has_gw)
{
	struct rtentry rt;
	struct sockaddr_in *sin;
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	int ret;

	if (fd < 0)
		return -1;
	memset(&rt, 0, sizeof(rt));
	sin = (struct sockaddr_in *)&rt.rt_dst;
	sin->sin_family = AF_INET;
	sin->sin_addr = net;
	sin = (struct sockaddr_in *)&rt.rt_genmask;
	sin->sin_family = AF_INET;
	sin->sin_addr = mask;
	rt.rt_flags = RTF_UP;
	if (has_gw) {
		sin = (struct sockaddr_in *)&rt.rt_gateway;
		sin->sin_family = AF_INET;
		sin->sin_addr = gw;
		rt.rt_flags |= RTF_GATEWAY;
	}
	rt.rt_dev = (char *)ifname;
	ret = ioctl(fd, SIOCADDRT, &rt);
	if (ret == 0) {
		char line[160];
		char netbuf[INET_ADDRSTRLEN], gwbuf[INET_ADDRSTRLEN];

		/* inet_ntoa() returns one static buffer; copy before the second
		 * call or both arguments print the same address. */
		snprintf(netbuf, sizeof(netbuf), "%s", inet_ntoa(net));
		if (has_gw) {
			snprintf(gwbuf, sizeof(gwbuf), "%s", inet_ntoa(gw));
			snprintf(line, sizeof(line),
				 "compat: kroute %s via %s dev %s\n",
				 netbuf, gwbuf, ifname);
		} else {
			snprintf(line, sizeof(line),
				 "compat: kroute %s dev %s\n",
				 netbuf, ifname);
		}
		msg(line);
	}
	close(fd);
	return ret;
}

static void kroute_worker(void)
{
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	struct ifconf ifc;
	char buf[2048];

	if (fd < 0)
		return;
	for (;;) {
		unsigned int i;
		int n;

		sleep(2);
		memset(&ifc, 0, sizeof(ifc));
		ifc.ifc_len = sizeof(buf);
		ifc.ifc_buf = buf;
		if (ioctl(fd, SIOCGIFCONF, &ifc) != 0)
			continue;
		n = ifc.ifc_len / sizeof(struct ifreq);
		for (i = 0; i < (unsigned int)n; i++) {
			struct ifreq *ifr = &ifc.ifc_req[i];
			struct sockaddr_in *sin;
			struct in_addr addr;
			unsigned int k;

			sin = (struct sockaddr_in *)&ifr->ifr_addr;
			if (sin->sin_family != AF_INET)
				continue;
			addr = sin->sin_addr;
			for (k = 0; k < kroute_count; k++) {
				if (kroutes[k].has_gw) {
					/* The gateway must be on-link on this
					 * interface; use its netmask. */
					struct ifreq mifr;
					struct sockaddr_in *msin;
					struct in_addr mask;

					memset(&mifr, 0, sizeof(mifr));
					strncpy(mifr.ifr_name, ifr->ifr_name,
						IFNAMSIZ - 1);
					if (ioctl(fd, SIOCGIFNETMASK,
						  &mifr) != 0)
						continue;
					msin = (struct sockaddr_in *)
							&mifr.ifr_netmask;
					mask = msin->sin_addr;
					if ((addr.s_addr & mask.s_addr) !=
					    (kroutes[k].gw.s_addr &
					     mask.s_addr))
						continue;
					kroute_add(ifr->ifr_name,
						   kroutes[k].net,
						   kroutes[k].mask,
						   kroutes[k].gw, true);
					continue;
				}
				if ((addr.s_addr & kroutes[k].mask.s_addr) !=
				    kroutes[k].net.s_addr)
					continue;
				/* Retry every round: deleting the address
				 * removes the route, and a later CLI re-add
				 * must get it back.  EEXIST is silent. */
				kroute_add(ifr->ifr_name, kroutes[k].net,
					   kroutes[k].mask, kroutes[k].gw, false);
			}
		}
	}
}

/* ros.udpecho=<port>: run /udpecho on that UDP port (hostfwd reachability). */
static void start_udpecho(void)
{
	const char *port = cmdline_val("ros.udpecho");
	pid_t pid;

	if (!port)
		return;
	pid = fork();
	if (pid == 0) {
		extern char **environ;
		char *const av[] = { "/udpecho", (char *)port, NULL };

		execve("/udpecho", av, environ);
		_exit(127);
	}
}

static void start_kroutes(void)
{
	const char *spec = cmdline_val("ros.kroute");
	pid_t pid;

	if (!spec)
		return;
	kroute_parse(spec);
	if (!kroute_count)
		return;
	pid = fork();
	if (pid == 0) {
		kroute_worker();
		_exit(0);
	}
}

/*
 * RouterOS net never passes the port default-vlan-id to the switch
 * driver (0x89FE sub 10 is only a port-map bitmap).  The value lives in
 * the sstore entry /nova/store/net/switch-ports, field 0xa.  Mirror it
 * into /proc/net/ffsw_pvid so the MT7531 PVID/VTU follows the RouterOS
 * CLI configuration.  Must run after chroot(): the helper is a 32-bit
 * RouterOS-linked binary and needs /ram/storereg plus /nova/lib.
 */
static void start_pvidsync(void)
{
	pid_t pid;

	if (!cmdline_val("ros.pvidsync"))
		return;
	pid = fork();
	if (pid == 0) {
		/* sstore registers ~11s, net writes switch-ports ~20s. */
		sleep(25);
		execl("/pvidsync", "pvidsync", "watch", "x", "0",
		      "/nova/store/net/switch-ports", (char *)NULL);
		_exit(127);
	}
	msg("compat: pvid sstore sync started\n");
}

/* Bring up the QEMU virtio management NIC so hostfwd can reach mproxy:8291. */
/* Find the kernel netdev with the given MAC (case-insensitive).  The
 * management NIC is no longer necessarily eth0: extra virtio-mmio NICs on
 * lower slots probe first and take the low eth* names. */
static int if_by_mac(const char *want, char *out, size_t outlen)
{
	DIR *d = opendir("/sys/class/net");
	struct dirent *de;
	int found = 0;
	char line[128];

	if (!d)
		return 0;
	while ((de = readdir(d))) {
		char path[160], buf[32], *p;
		int fd;
		ssize_t n;

		if (de->d_name[0] == '.')
			continue;
		snprintf(path, sizeof(path), "/sys/class/net/%s/address",
			 de->d_name);
		fd = open(path, O_RDONLY);
		if (fd < 0)
			continue;
		n = read(fd, buf, sizeof(buf) - 1);
		close(fd);
		if (n <= 0)
			continue;
		buf[n] = 0;
		for (p = buf; *p; p++)
			if (*p >= 'A' && *p <= 'F')
				*p = (char)(*p - 'A' + 'a');
		if (strncmp(buf, want, strlen(want)) == 0) {
			snprintf(out, outlen, "%s", de->d_name);
			snprintf(line, sizeof(line),
				 "compat: management NIC %s (mac %s)\n",
				 out, want);
			msg(line);
			found = 1;
			break;
		}
	}
	closedir(d);
	return found;
}

static int if_carrier_up(const char *name)
{
	char path[160], buf[8];
	int fd;
	ssize_t n;

	snprintf(path, sizeof(path), "/sys/class/net/%s/carrier", name);
	fd = open(path, O_RDONLY);
	if (fd < 0)
		return 0;
	n = read(fd, buf, sizeof(buf) - 1);
	close(fd);
	return n > 0 && buf[0] == '1';
}

static void if_set_up(const char *name)
{
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	struct ifreq ifr;

	if (fd < 0)
		return;
	memset(&ifr, 0, sizeof(ifr));
	strncpy(ifr.ifr_name, name, IFNAMSIZ - 1);
	if (ioctl(fd, SIOCGIFFLAGS, &ifr) == 0) {
		ifr.ifr_flags |= IFF_UP | IFF_RUNNING;
		ioctl(fd, SIOCSIFFLAGS, &ifr);
	}
	close(fd);
}

/* Administratively down: SIOCSIFNAME refuses to rename an IFF_UP netdev. */
static void if_set_down(const char *name)
{
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	struct ifreq ifr;

	if (fd < 0)
		return;
	memset(&ifr, 0, sizeof(ifr));
	strncpy(ifr.ifr_name, name, IFNAMSIZ - 1);
	if (ioctl(fd, SIOCGIFFLAGS, &ifr) == 0) {
		ifr.ifr_flags &= ~IFF_UP;
		ioctl(fd, SIOCSIFFLAGS, &ifr);
	}
	close(fd);
}

/* Bring every eth* netdev up and wait for one to report carrier.  On the
 * real CP03-C1 only the wired port (PPE port 3 / PHY4 / dp3) has a link. */
static int wait_link_iface(char *out, size_t outlen, int secs)
{
	int waited;

	for (waited = 0; waited < secs * 4; waited++) {
		DIR *d = opendir("/sys/class/net");
		struct dirent *de;

		if (!d)
			return 0;
		while ((de = readdir(d))) {
			if (strncmp(de->d_name, "eth", 3) != 0)
				continue;
			if_set_up(de->d_name);
			if (if_carrier_up(de->d_name)) {
				snprintf(out, outlen, "%s", de->d_name);
				closedir(d);
				return 1;
			}
		}
		closedir(d);
		usleep(250000);
	}
	return 0;
}

/*
 * Optional Linux bridge for DSA user ports.  RouterOS 7.23.8's net service
 * ignores netdevs with DEVTYPE=dsa and iflink != ifindex, so the front-panel
 * lan2..lan4 ports never appear as RouterOS interfaces.  Bridging them under
 * a plain name (ros.bridge=eth4) gives RouterOS one usable L2 netdev and lets
 * the MT7530 DSA driver offload the port-to-port forwarding.
 */
static void bridge_cmd(const char *a, const char *b, const char *c,
		       const char *d, const char *e, const char *f)
{
	pid_t pid = fork();

	if (pid == 0) {
		execl("/option/bin/busybox", "busybox", "ip", a, b, c, d, e, f,
		      (char *)NULL);
		_exit(127);
	}
	if (pid > 0)
		waitpid(pid, NULL, 0);
}

static void setup_bridge(const char *name)
{
	char line[96];

	msg("compat: creating DSA bridge ");
	msg(name);
	msg("\n");
	bridge_cmd("link", "add", "name", name, "type", "bridge");
	bridge_cmd("link", "set", "lan2", "master", name, NULL);
	bridge_cmd("link", "set", "lan3", "master", name, NULL);
	bridge_cmd("link", "set", "lan4", "master", name, NULL);
	bridge_cmd("link", "set", name, "up", NULL, NULL);
	snprintf(line, sizeof(line), "compat: bridge %s up (lan2/lan3/lan4)\n",
		 name);
	msg(line);
}

static void configure_net(void)
{
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	struct ifreq ifr;
	char mgmt[IFNAMSIZ] = "";
	const char *ifname = mgmt;
	const char *want = cmdline_val("ros.netif");

	if (fd < 0) {
		msg("compat: net socket failed\n");
		return;
	}
	if (want && *want) {
		snprintf(mgmt, sizeof(mgmt), "%s", want);
		msg("compat: using netdev from ros.netif\n");
	} else if (cmdline_val("ros.netauto")) {
		const char *lw = cmdline_val("ros.linkwait");
		int secs = lw ? atoi(lw) : 15;

		if (wait_link_iface(mgmt, sizeof(mgmt), secs)) {
			char line[96];

			snprintf(line, sizeof(line),
				 "compat: netdev %s has carrier\n", mgmt);
			msg(line);
			/* wait_link_iface left it up; drop it so the rename
			 * below can succeed, configure_net_addr raises it. */
			if_set_down(mgmt);
		} else {
			snprintf(mgmt, sizeof(mgmt), "eth0");
			msg("compat: no link found, using eth0\n");
		}
	} else if (!if_by_mac("52:54:00:12:34:56", mgmt, sizeof(mgmt))) {
		/* Fallback: first virtio NIC (the pre-LANPORTS layout). */
		snprintf(mgmt, sizeof(mgmt), "eth0");
		msg("compat: management NIC not found by mac, using eth0\n");
	}
	/* ros.norename=1 keeps the kernel name, matching a fresh CHR boot
	 * where RouterOS itself decides the ethernet name. */
	if (cmdline_val("ros.norename")) {
		msg("compat: keeping kernel netdev name\n");
	} else {
		memset(&ifr, 0, sizeof(ifr));
		strncpy(ifr.ifr_name, mgmt, IFNAMSIZ - 1);
		strncpy(ifr.ifr_newname, "ether1", IFNAMSIZ - 1);
		if (ioctl(fd, SIOCSIFNAME, &ifr) == 0) {
			msg("compat: management NIC renamed to ether1\n");
			ifname = "ether1";
		}
	}
	close(fd);
	configure_net_addr(ifname);
}

/*
 * M5: bring up every remaining ethernet NIC.  run_compat.sh attaches a
 * second virtio NIC when MPLSPORT is set; RouterOS is not configured on it,
 * but an up interface is enough for the kernel to run fwdfast's RX hook,
 * which counts MPLS frames injected from the host.
 */
static void start_dbgsh(void)
{
	const char *port = cmdline_val("ros.dbgsh");
	pid_t p;

	if (!port || !*port)
		return;
	p = fork();
	if (p == 0) {
		execl("/dbgsh", "dbgsh", port, (char *)NULL);
		_exit(127);
	}
	msg("compat: dbgsh listening on port ");
	msg(port);
	msg("\n");
}

static void bring_up_extra_nics(void)
{
	DIR *d = opendir("/sys/class/net");
	struct dirent *de;
	int fd = socket(AF_INET, SOCK_DGRAM, 0);

	if (!d || fd < 0) {
		if (d)
			closedir(d);
		if (fd >= 0)
			close(fd);
		return;
	}
	while ((de = readdir(d))) {
		struct ifreq ifr;

		if (de->d_name[0] == '.' || strcmp(de->d_name, "lo") == 0)
			continue;
		memset(&ifr, 0, sizeof(ifr));
		strncpy(ifr.ifr_name, de->d_name, IFNAMSIZ - 1);
		if (ioctl(fd, SIOCGIFFLAGS, &ifr) != 0)
			continue;
		if (ifr.ifr_flags & IFF_UP)
			continue;
		ifr.ifr_flags |= IFF_UP | IFF_RUNNING;
		if (ioctl(fd, SIOCSIFFLAGS, &ifr) == 0) {
			msg("compat: extra nic up: ");
			msg(de->d_name);
			msg("\n");
		}
	}
	closedir(d);
	close(fd);
}

/*
 * Diagnostics for the net device-binding investigation: unbind and rebind
 * virtio_net after RouterOS has started, so the netdev appears as a runtime
 * netlink event instead of being present in the initial RTM_GETLINK dump.
 */
static void net_rebind_late(void)
{
	const char *v = cmdline_val("ros.netrebind");
	pid_t pid;
	int secs = v ? atoi(v) : 0;

	if (secs <= 0)
		return;
	pid = fork();
	if (pid != 0)
		return;
	sleep(secs);
	int f = open("/sys/bus/virtio/drivers/virtio_net/unbind", O_WRONLY);
	if (f >= 0) {
		if (write(f, "virtio0", 7) == 7)
			msg("compat: virtio_net unbound\n");
		close(f);
	}
	usleep(800000);
	f = open("/sys/bus/virtio/drivers/virtio_net/bind", O_WRONLY);
	if (f >= 0) {
		if (write(f, "virtio0", 7) == 7)
			msg("compat: virtio_net rebound\n");
		close(f);
	}
	usleep(800000);
	configure_net_addr("eth0");
	_exit(0);
}

static void dump_file(const char *path, const char *tag)
{
	int fd = open(path, O_RDONLY | O_NONBLOCK);
	char buf[4096];
	ssize_t n;

	msg(tag);
	if (fd < 0) {
		msg(" (open failed)\n");
		return;
	}
	n = read(fd, buf, sizeof(buf) - 1);
	close(fd);
	if (n > 0) {
		buf[n] = 0;
		msg(buf);
		if (buf[n - 1] != '\n')
			msg("\n");
	} else {
		msg(" (empty)\n");
	}
}

static void diag_proc_net(const char *name)
{
	DIR *d = opendir("/proc");
	struct dirent *de;

	if (!d)
		return;
	while ((de = readdir(d))) {
		char comm[64], path[160];
		int fd;
		ssize_t n;

		if (de->d_name[0] < '0' || de->d_name[0] > '9')
			continue;
		snprintf(path, sizeof(path), "/proc/%s/comm", de->d_name);
		fd = open(path, O_RDONLY);
		if (fd < 0)
			continue;
		n = read(fd, comm, sizeof(comm) - 1);
		close(fd);
		if (n <= 0)
			continue;
		comm[n] = 0;
		char *nl = strchr(comm, '\n');
		if (nl)
			*nl = 0;
		if (strcmp(comm, name) != 0)
			continue;
		msg("=== diag: ");
		msg(name);
		msg(" pid ");
		msg(de->d_name);
		msg(" net/tcp ===\n");
		snprintf(path, sizeof(path), "/proc/%s/net/tcp", de->d_name);
		dump_file(path, "");
		msg("=== diag: ");
		msg(name);
		msg(" net/dev ===\n");
		snprintf(path, sizeof(path), "/proc/%s/net/dev", de->d_name);
		dump_file(path, "");
	}
	closedir(d);
}

static void dump_netdevs(void)
{
	DIR *d = opendir("/sys/class/net");
	struct dirent *de;

	msg("=== diag: /proc/net/dev ===\n");
	dump_file("/proc/net/dev", "");
	{
		DIR *vd = opendir("/sys/bus/virtio/devices");
		struct dirent *ve;

		if (vd) {
			msg("=== diag: virtio devices ===\n");
			while ((ve = readdir(vd))) {
				if (ve->d_name[0] == '.')
					continue;
				msg("  ");
				msg(ve->d_name);
				msg("\n");
			}
			closedir(vd);
		}
	}
	if (!d)
		return;
	while ((de = readdir(d))) {
		char base[160], path[200], link[200];
		ssize_t n;

		if (de->d_name[0] == '.')
			continue;
		snprintf(base, sizeof(base), "/sys/class/net/%s", de->d_name);
		msg("=== diag: netdev ");
		msg(de->d_name);
		msg(" ===\n");
		snprintf(path, sizeof(path), "%s/ifindex", base);
		dump_file(path, "ifindex=");
		snprintf(path, sizeof(path), "%s/flags", base);
		dump_file(path, "flags=");
		snprintf(path, sizeof(path), "%s/address", base);
		dump_file(path, "mac=");
		snprintf(path, sizeof(path), "%s/operstate", base);
		dump_file(path, "state=");
		snprintf(path, sizeof(path), "%s/type", base);
		dump_file(path, "type=");
		snprintf(path, sizeof(path), "%s/device/uevent", base);
		dump_file(path, "devuevent=");
		snprintf(path, sizeof(path), "%s/device/driver", base);
		n = readlink(path, link, sizeof(link) - 1);
		if (n > 0) {
			link[n] = 0;
			msg("driver=");
			msg(link);
			msg("\n");
		}
		snprintf(path, sizeof(path), "%s/uevent", base);
		dump_file(path, "uevent=");
	}
	closedir(d);
}

/*
 * M5: roscompat's packet_hook ABI files.  fp_* counters are fed by fwdfast;
 * arpn is the RouterOS view of the kernel neighbour table (compare with the
 * stock /proc/net/arp); mpls_expstats carries the 16 EXP counters.
 */
static void diag_m5(void)
{
	static const char *const files[] = {
		"/sys/kernel/fp_ipv4_counter",
		"/sys/kernel/fp_ipv4_ct_counter",
		"/sys/kernel/fp_ipv6_counter",
		"/sys/kernel/fp_ipv6_ct_counter",
		"/sys/kernel/fp_bridge_counter",
		"/sys/kernel/fp_mpls_counter",
		"/sys/kernel/fp_openflow_counter",
		"/proc/net/arpn",
		"/proc/net/arp",
		"/proc/net/mpls_expstats",
		"/proc/net/fwdfast",
	};
	unsigned int i;

	for (i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
		msg("=== diag: ");
		msg(files[i]);
		msg(" ===\n");
		dump_file(files[i], "");
	}
}

/* Optional guest-side diagnostics: listening sockets and RouterOS logs. */
static void store_probe(void);

/*
 * M6: optional-package (bndl) files after the overlay, plus the WinBox index
 * built from the merged webfig manifests.
 */
static void diag_bundles(void)
{
	static const char *const paths[] = {
		"/nova/bin/ddns", "/nova/bin/fping", "/nova/bin/macscan",
		"/nova/bin/netwatch", "/nova/bin/pspeed", "/nova/bin/scanner",
		"/nova/bin/wakeonlan", "/nova/bin/dhcp", "/nova/bin/dhcpclient",
		"/nova/bin/hotspot", "/nova/bin/ippool6", "/nova/bin/radvd",
		"/nova/bin/ppp", "/nova/bin/ppp-worker", "/nova/bin/ipsec",
		"/nova/bin/ipsec-worker", "/nova/bin/ssh", "/nova/bin/sshd",
		"/nova/bin/ww2",
		"/home/web/webfig/advtool.info", "/home/web/webfig/dhcp.info",
		"/home/web/webfig/hotspot.info", "/home/web/webfig/ipv6.info",
		"/home/web/webfig/ppp.info", "/home/web/webfig/secure.info",
		"/home/web/webfig/wave2.info",
	};
	char line[256];
	unsigned int i;

	msg("=== diag: bundle files ===\n");
	for (i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
		struct stat st;

		if (lstat(paths[i], &st) != 0) {
			msg(paths[i]);
			msg(" missing\n");
			continue;
		}
		snprintf(line, sizeof(line), "%s mode=%04o%s\n", paths[i],
			 st.st_mode & 07777,
			 S_ISLNK(st.st_mode) ? " symlink" : "");
		msg(line);
	}
	msg("=== diag: /ram/gum.list ===\n");
	dump_file("/ram/gum.list", "");
}

/*
 * M5: provoke an ARP resolution against the QEMU user-net gateway so both
 * /proc/net/arp and roscompat's /proc/net/arpn have a real entry to compare.
 */
static void ping_gateway(void)
{
	struct sockaddr_in sa;
	char probe[] = "m5-arp-probe";
	int fd, i;

	memset(&sa, 0, sizeof(sa));
	sa.sin_family = AF_INET;
	sa.sin_port = htons(9);
	inet_pton(AF_INET, "10.0.2.2", &sa.sin_addr);
	for (i = 0; i < 4; i++) {
		fd = socket(AF_INET, SOCK_DGRAM, 0);
		if (fd >= 0) {
			(void)sendto(fd, probe, sizeof(probe), 0,
				     (struct sockaddr *)&sa, sizeof(sa));
			close(fd);
		}
		usleep(300000);
	}
}

/* stream the whole preload log (dump_file only reads the first 4 KiB) */
static void dump_ptlog(void)
{
	int fd = open("/ram/pt.log", O_RDONLY);
	char buf[1024];
	ssize_t n;
	unsigned long total = 0;

	msg("=== diag: pt.log ===\n");
	if (fd < 0) {
		msg("(missing)\n");
		return;
	}
	while ((n = read(fd, buf, sizeof(buf) - 1)) > 0 && total < 65536) {
		buf[n] = 0;
		msg(buf);
		total += (unsigned long)n;
	}
	close(fd);
	msg("=== end pt.log ===\n");
}

/* copy the preload log to the dedicated virtio-serial port; the host file
 * chardev has a single writer, so the bytes are not interleaved with the
 * RouterOS console output like a dump to ttyAMA0 would be. */
static void copy_ptlog(void)
{
	static const char *ports[] = {
		"/dev/vport1p1", "/dev/vport1p0",
		"/dev/vport0p1", "/dev/vport0p0", NULL
	};	int in = open("/ram/pt.log", O_RDONLY);
	int out = -1;
	char buf[1024];
	ssize_t n;
	unsigned long total = 0;
	int i;

	for (i = 0; ports[i]; i++) {
		out = open(ports[i], O_WRONLY | O_NONBLOCK);
		if (out >= 0) {
			msg("=== diag: pt.log -> ");
			msg(ports[i]);
			msg(" ===\n");
			break;
		}
	}
	if (in < 0 || out < 0) {
		msg("(no vport)\n");
		if (in >= 0)
			close(in);
		return;
	}
	while ((n = read(in, buf, sizeof(buf))) > 0 && total < 262144) {
		ssize_t off = 0;

		while (off < n) {
			ssize_t w = write(out, buf + off, (size_t)(n - off));

			if (w <= 0)
				break;
			off += w;
		}
		total += (unsigned long)n;
	}
	close(in);
	close(out);
}

/* export the runtime sstore file over the debug port so the two kernels'
 * stores can be compared byte for byte on the host */
static void copy_store(void)
{
	static const char *ports[] = {
		"/dev/vport1p1", "/dev/vport1p0",
		"/dev/vport0p1", "/dev/vport0p0", NULL
	};
	static const char begin[] = "STORE-BEGIN\n";
	static const char end[] = "STORE-END\n";
	int in = open("/flash/rw/store/cfg.0000", O_RDONLY);
	int out = -1;
	char buf[1024];
	ssize_t n;
	int i;

	for (i = 0; ports[i]; i++) {
		out = open(ports[i], O_WRONLY | O_NONBLOCK);
		if (out >= 0)
			break;
	}
	msg("=== diag: store -> vport ===\n");
	if (in < 0 || out < 0) {
		msg("(store copy failed)\n");
		if (in >= 0)
			close(in);
		if (out >= 0)
			close(out);
		return;
	}
	write(out, begin, sizeof(begin) - 1);
	while ((n = read(in, buf, sizeof(buf))) > 0) {
		ssize_t off = 0;

		while (off < n) {
			ssize_t w = write(out, buf + off, (size_t)(n - off));

			if (w <= 0)
				break;
			off += w;
		}
	}
	write(out, end, sizeof(end) - 1);
	close(in);
	close(out);
}

/*
 * Watch a RouterOS service while it initialises: dump the kernel's view of
 * every matching process/thread (state, wchan, current syscall) to the
 * console.  Used to find where a daemon blocks (e.g. ipsec stalls after
 * READY_CONFIRM).  Enabled with ros.watch=<comm substring>.
 */
static void dump_proc_state(const char *pid)
{
	char path[80];
	DIR *td;
	struct dirent *te;

	dump_file("/proc/net/netlink", "watch: nltable ");
	{
		char ep[128], lbuf[256];
		ssize_t el;

		snprintf(ep, sizeof(ep), "/proc/%s/exe", pid);
		el = readlink(ep, lbuf, sizeof(lbuf) - 1);
		if (el > 0) {
			lbuf[el] = 0;
			msg("watch: exe=");
			msg(lbuf);
			msg("\n");
		}
	}
	snprintf(path, sizeof(path), "/proc/%s/wchan", pid);
	dump_file(path, "watch: wchan: ");
	snprintf(path, sizeof(path), "/proc/%s/syscall", pid);
	dump_file(path, "watch: syscall: ");
	snprintf(path, sizeof(path), "/proc/%s/status", pid);
	{
		char buf[4096];
		int fd = open(path, O_RDONLY);
		ssize_t n;

		if (fd >= 0) {
			n = read(fd, buf, sizeof(buf) - 1);
			close(fd);
			if (n > 0) {
				char *p;

				buf[n] = 0;
				for (p = strtok(buf, "\n"); p;
				     p = strtok(NULL, "\n")) {
					if (!strncmp(p, "State:", 6) ||
					    !strncmp(p, "Threads:", 8) ||
					    !strncmp(p, "Sig", 3)) {
						msg("watch: ");
						msg(p);
						msg("\n");
					}
				}
			}
		}
	}
	/* socket fds -> inode, and the netlink protocol table: identifies which
	 * netlink family a blocked recvmsg() is waiting on. */
	{
		char nlbuf[4096];
		int nfd = open("/proc/net/netlink", O_RDONLY);
		ssize_t nl = 0;

		if (nfd >= 0) {
			nl = read(nfd, nlbuf, sizeof(nlbuf) - 1);
			close(nfd);
			nlbuf[nl > 0 ? nl : 0] = 0;
		}
		snprintf(path, sizeof(path), "/proc/%s/fd", pid);
		td = opendir(path);
		if (td) {
			while ((te = readdir(td))) {
				char link[128], lpath[128];
				ssize_t l;

				if (te->d_name[0] < '0' || te->d_name[0] > '9')
					continue;
				snprintf(lpath, sizeof(lpath), "/proc/%s/fd/%s",
					 pid, te->d_name);
				l = readlink(lpath, link, sizeof(link) - 1);
				if (l <= 0)
					continue;
				link[l] = 0;
				msg("watch: fd=");
				msg(te->d_name);
				msg(" -> ");
				msg(link);
				if (strstr(link, "socket:[")) {
					char *ino = strchr(link, '[');
					char *nl_line;
					char *end;

					if (ino) {
						ino++;
						end = strchr(ino, ']');
						if (end)
							*end = 0;
					}
					nl_line = ino ? strstr(nlbuf, ino) : NULL;
					if (nl_line) {
						char *eol = strchr(nl_line, '\n');
						char save = 0;

						if (eol) {
							save = *eol;
							*eol = 0;
						}
						msg(" netlink:");
						msg(nl_line);
						if (eol)
							*eol = save;
					}
				}
				msg("\n");
			}
			closedir(td);
		}
	}
	/* per-thread view: a daemon may block in a helper thread */
	snprintf(path, sizeof(path), "/proc/%s/task", pid);
	td = opendir(path);
	if (!td)
		return;
	while ((te = readdir(td))) {
		char comm[64], tpath[128];
		int fd;
		ssize_t n;

		if (te->d_name[0] < '0' || te->d_name[0] > '9')
			continue;
		snprintf(tpath, sizeof(tpath), "/proc/%s/task/%s/comm",
			 pid, te->d_name);
		fd = open(tpath, O_RDONLY);
		if (fd < 0)
			continue;
		n = read(fd, comm, sizeof(comm) - 1);
		close(fd);
		if (n <= 0)
			continue;
		comm[n] = 0;
		snprintf(tpath, sizeof(tpath), "/proc/%s/task/%s/syscall",
			 pid, te->d_name);
		{
			char sbuf[256];
			int sfd = open(tpath, O_RDONLY);

			sbuf[0] = 0;
			if (sfd >= 0) {
				n = read(sfd, sbuf, sizeof(sbuf) - 1);
				close(sfd);
				if (n > 0)
					sbuf[n] = 0;
			}
			msg("watch: tid=");
			msg(te->d_name);
			msg(" comm=");
			msg(comm);
			msg(" syscall=");
			msg(sbuf);
		}
	}
	closedir(td);
}

static int watch_scan(const char *needle)
{
	DIR *d = opendir("/proc");
	struct dirent *de;
	int matched = 0;
	char out[32];
	int l = 0, v;

	if (!d)
		return -1;
	while ((de = readdir(d))) {
		char comm[64], path[80];
		int fd;
		ssize_t n;

		if (de->d_name[0] < '0' || de->d_name[0] > '9')
			continue;
		snprintf(path, sizeof(path), "/proc/%s/comm", de->d_name);
		fd = open(path, O_RDONLY);
		if (fd < 0)
			continue;
		n = read(fd, comm, sizeof(comm) - 1);
		close(fd);
		if (n <= 0)
			continue;
		comm[n] = 0;
		if (!strstr(comm, needle))
			continue;
		matched++;
		msg("=== watch: comm=");
		msg(comm);
		msg(" pid=");
		msg(de->d_name);
		msg(" ===\n");
		dump_proc_state(de->d_name);
	}
	closedir(d);
	msg("watch: scan needle=");
	msg(needle);
	msg(" matched=");
	v = matched;
	if (v == 0)
		out[l++] = '0';
	while (v > 0) {
		out[l++] = (char)('0' + v % 10);
		v /= 10;
	}
	out[l] = 0;
	msg(out);
	msg("\n");
	return matched;
}

static void start_watch(const char *needle, int secs)
{
	pid_t pid = fork();

	if (pid != 0)
		return;
	for (int i = 0; i < secs / 5; i++) {
		sleep(5);
		watch_scan(needle);
	}
	_exit(0);
}

/*
 * ros.syswatch=<comm> runs /syswatch <comm> <secs> after the services have
 * started.  syswatch attaches with ptrace and logs the syscalls libnova hides
 * from LD_PRELOAD (inline syscalls).
 */
static void start_syswatch(const char *comm, int secs)
{
	pid_t pid = fork();

	if (pid != 0)
		return;
	sleep(12);
	{
		char secbuf[16];
		const char *filt = cmdline_val("ros.syswatchfilter");
		char *const av3[] = { "/syswatch", (char *)comm, secbuf, NULL };
		char *const av4[] = { "/syswatch", (char *)comm, secbuf,
				      (char *)filt, NULL };
		extern char **environ;

		snprintf(secbuf, sizeof(secbuf), "%d", secs);
		execve("/syswatch", filt ? av4 : av3, environ);
	}
	_exit(127);
}

/* Kernel-side view of the interfaces RouterOS `net` configures: addresses,
 * routes and neighbour entries plus the per-device counters.  Dumped on
 * every diag tick so a REST-driven test (tunnel creation, /ping) can be
 * correlated with what the kernel actually did. */
static void netdump(void)
{
	DIR *d = opendir("/sys/class/net");
	char line[256];

	msg("=== diag: netdump ===\n");
	dump_file("/proc/net/route", "-- route\n");
	dump_file("/proc/net/arp", "-- arp\n");
	dump_file("/proc/net/udp", "-- udp\n");
	dump_file("/proc/net/tcp", "-- tcp\n");
	dump_file("/proc/net/ipv6_route", "-- v6route\n");
	dump_file("/proc/net/dev", "-- dev\n");
	if (d) {
		struct dirent *de;

		while ((de = readdir(d))) {
			static const char *const st[] = {
				"flags", "tx_packets", "rx_packets",
			};
			unsigned int k;

			if (de->d_name[0] == '.')
				continue;
			snprintf(line, sizeof(line), "-- %s", de->d_name);
			msg(line);
			for (k = 0; k < sizeof(st) / sizeof(st[0]); k++) {
				char path[160], buf[32];
				int fd;
				ssize_t n;

				snprintf(path, sizeof(path),
					 "/sys/class/net/%s/%s", de->d_name,
					 st[k]);
				fd = open(path, O_RDONLY);
				if (fd < 0) {
					msg(" (open failed)\n");
					continue;
				}
				n = read(fd, buf, sizeof(buf) - 1);
				close(fd);
				if (n <= 0)
					continue;
				buf[n] = 0;
				snprintf(line, sizeof(line), " %s=%s", st[k],
					 buf);
				msg(line);
			}
			msg("\n");
		}
		closedir(d);
	}
}

static void start_diag(void){
	pid_t pid = fork();
	const char *dsecs = cmdline_val("ros.diagsecs");
	int ticks = dsecs ? atoi(dsecs) / 5 : 6;

	if (pid != 0)
		return;
	if (ticks < 1)
		ticks = 1;
	for (int i = 0; i < ticks; i++) {
		sleep(5);
		if (i == 0)
			ping_gateway();
		msg("=== diag: /proc/net/tcp ===\n");
		dump_file("/proc/net/tcp", "");
		watch_scan("ipsec");
		if (i == 0) {
			DIR *dd = opendir("/dev");
			struct dirent *de;

			msg("=== diag: vports ===\n");
			if (dd) {
				while ((de = readdir(dd))) {
					if (strstr(de->d_name, "vport")) {
						msg(de->d_name);
						msg("\n");
					}
				}
				closedir(dd);
			}
		}
		if (i == 0) {
			static const char *const probes[] = {
				"/utilprobe", "/jiffiesprobe", "/tickerprobe",
				"/logringprobe", "/rbprobe", "/fpprobe",
				"/watchdogprobe", "/flashprobe", "/xfrmprobe",
				"/nlprobe", "/ptpprobe", "/tunprobe",
				"/tunflow",
			};
			unsigned int pi;

			for (pi = 0; pi < sizeof(probes) / sizeof(probes[0]);
			     pi++) {
				pid_t pp;

				if (access(probes[pi], X_OK) != 0)
					continue;
				pp = fork();
				if (pp == 0) {
					extern char **environ;
					char *const av[] = {
						(char *)probes[pi], NULL
					};

					execve(probes[pi], av, environ);
					_exit(127);
				}
				waitpid(pp, NULL, 0);
			}
		}
		if (i == 0)
			dump_netdevs();
		if (i == 0)
			diag_bundles();
		if (i >= 1)
			diag_m5();
		if (i >= 1)
			netdump();
		diag_proc_net("mproxy");
		diag_proc_net("net");
		diag_proc_net("www");
		msg("=== diag: logring ===\n");
		dump_file("/dev/log244", "");
		if (i == 2 || i == 5) {
			copy_ptlog();
		}
		if (i == 5 &&
		    access("/dev/vport1p1", F_OK) != 0 &&
		    access("/dev/vport1p0", F_OK) != 0 &&
		    access("/dev/vport0p1", F_OK) != 0 &&
		    access("/dev/vport0p0", F_OK) != 0)
			dump_ptlog();
		if (i == 2 &&
		    access("/dev/vport1p1", F_OK) != 0 &&
		    access("/dev/vport1p0", F_OK) != 0 &&
		    access("/dev/vport0p1", F_OK) != 0 &&
		    access("/dev/vport0p0", F_OK) != 0)
			dump_ptlog();
		if (i == 2 &&
		    (access("/dev/vport1p1", F_OK) == 0 ||
		     access("/dev/vport1p0", F_OK) == 0 ||
		     access("/dev/vport0p1", F_OK) == 0 ||
		     access("/dev/vport0p0", F_OK) == 0))
			copy_store();
		msg("=== diag: net syscall trace ===\n");
		dump_file("/ram/nettrace.log", "");
		msg("=== diag: store net/devices ===\n");
		dump_file("/nova/store/net/devices", "");
		msg("=== diag: store net/addrs ===\n");
		dump_file("/nova/store/net/addrs", "");
		store_probe();
	}
	_exit(0);
}

/* diagnostics: show the runtime store bytes around the ether1 device record */
static void store_probe(void)
{
	static char buf[16384];
	int fd = open("/flash/rw/store/cfg.0000", O_RDONLY);
	ssize_t n;
	char line[400];
	int i, off = -1;

	if (fd < 0) {
		msg("=== store probe: open failed ===\n");
		return;
	}
	n = read(fd, buf, sizeof(buf));
	close(fd);
	snprintf(line, sizeof(line), "=== store probe: %zd bytes ===\n", n);
	msg(line);
	if (n <= 0)
		return;
	for (i = 0; i + 6 < n; i++) {
		if (memcmp(buf + i, "ether1", 6) == 0) {
			off = i;
			break;
		}
	}
	snprintf(line, sizeof(line), "=== ether1 at %d ===\n", off);
	msg(line);
	if (off < 0)
		return;
	{
		int start = off - 96 < 0 ? 0 : off - 96;
		int end = off + 96 > n ? (int)n : off + 96;

		for (i = start; i < end; i += 16) {
			int j, o = 0;

			for (j = 0; j < 16 && i + j < end; j++)
				o += snprintf(line + o, sizeof(line) - o,
					      "%02x", (unsigned char)buf[i + j]);
			line[o++] = '\n';
			line[o] = 0;
			msg(line);
		}
	}
}

/*
 * Diagnostics/fix-up for device discovery: RouterOS' moduler learns a netdev
 * only from its NETLINK_KOBJECT_UEVENT "add" event.  When the NIC driver is
 * built into the kernel the event fires before moduler exists; replay it as
 * soon as moduler appears so system-hw is populated before net starts.
 */
static void start_uevent_inject(void)
{
	pid_t pid = fork();
	int i;

	if (pid != 0)
		return;
	for (i = 0; i < 1200; i++) {
		int fd = open("/proc/net/netlink", O_RDONLY);
		int bound = 0;

		if (fd >= 0) {
			char buf[4096];
			ssize_t n = read(fd, buf, sizeof(buf) - 1);

			close(fd);
			if (n > 0) {
				char *line = strtok(buf, "\n");

				while (line) {
					unsigned eth = 0, pid = 0;

					if (sscanf(line, "%*s %u %u", &eth,
						   &pid) == 2 &&
					    eth == 15 && pid != 0)
						bound = 1;
					line = strtok(NULL, "\n");
				}
			}
		}
		if (bound)
			break;
		usleep(5000);
	}
	usleep(20000);
	{
		static const char *const devs[] = {
			"eth0", "ether1", "eth1",
			"lan2", "lan3", "lan4", "eth2", "eth3", "eth4", "eth5",
			"lo", NULL
		};
		int k;

		for (k = 0; devs[k]; k++) {
			char path[64];
			int fd;

			/*
			 * An administratively down netdev is rejected by the
			 * RouterOS IP layer (address flagged INVALID).  The
			 * PON GDM2 (eth5) appears after bring_up_extra_nics()
			 * ran, so raise it here before net learns it.
			 */
			if_set_up(devs[k]);
			snprintf(path, sizeof(path), "/sys/class/net/%s/uevent",
				 devs[k]);
			fd = open(path, O_WRONLY);
			if (fd >= 0) {
				if (write(fd, "add", 3) == 3) {
					msg("compat: injected add uevent for ");
					msg(devs[k]);
					msg("\n");
				}
				close(fd);
			}
		}
	}
	_exit(0);
}

/*
 * Diagnostics: restart the RouterOS `net` service under ptrace so every
 * syscall it makes while re-discovering interfaces is recorded.  The helper
 * waits for the loader, attaches to it (not to the whole start-up), kills the
 * current net and follows the replacement from fork through exec.
 */
static void start_nettrace(void)
{
	pid_t pid = fork();

	if (pid != 0)
		return;
	sleep(2);
	const char *bn = cmdline_val("ros.boardname");
	char boardenv[64];
	char *const av[] = { "/nettrace", NULL };
	char *const ev[] = { "PATH=/nova/bin:/bin:/sbin:/usr/bin",
			     "HOME=/", "arch=arm64", boardenv, NULL };

	snprintf(boardenv, sizeof(boardenv), "board=%s",
		 (bn && *bn) ? bn : "xg-040g-md");
	execve("/nettrace", av, ev);
	_exit(127);
}

/* Load an optional module built against the target kernel. */
static int load_module_file_params(const char *path, const char *params)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	long r;

	if (fd < 0) {
		char line[160];

		snprintf(line, sizeof(line),
			 "compat: open module %s failed: %s\n",
			 path, strerror(errno));
		msg(line);
		return -1;
	}
	r = syscall(__NR_finit_module, fd, params, 0);
	close(fd);
	if (r != 0) {
		char line[160];

		snprintf(line, sizeof(line), "compat: finit_module(%s) failed: %s\n",
			 path, strerror(errno));
		msg(line);
		return -1;
	}
	return 0;
}

static int load_module_file(const char *path)
{
	return load_module_file_params(path, "");
}

/* Load the roscompat module built against the target kernel (flash/jiffies/
 * logring/fastpath/watchdog).  It is optional: without it probe files are
 * used. */
static int load_roscompat(void)
{
	const char *bn = cmdline_val("ros.boardname");
	char params[80] = "";

	if (bn)
		snprintf(params, sizeof(params), "board_name=%s", bn);
	if (load_module_file_params("/roscompat.ko", params) != 0) {
		msg("compat: no usable /roscompat.ko, using probe files\n");
		return -1;
	}
	msg("compat: roscompat.ko loaded\n");
	return 0;
}

/*
 * Extra modules from the RouterOS rootfs (reference-kernel A/B: the original
 * 5.6.3 virtio_net.ko and packet_hook.ko).  Runs before chroot(), so relative
 * paths are resolved inside /ros; loading them before the chroot also lets
 * mirror_dev_nodes() see the devtmpfs nodes they register.
 */
static void load_module_list(const char *ins)
{
	char ibuf[256];
	char *ip;

	if (!ins || !*ins)
		return;
	snprintf(ibuf, sizeof(ibuf), "%s", ins);
	ip = ibuf;
	while (ip && *ip) {
		char *c = strchr(ip, ',');
		char path[320];

		if (c)
			*c = 0;
		snprintf(path, sizeof(path), "/ros%s", ip);
		msg("compat: insmod ");
		msg(ip);
		msg("\n");
		if (load_module_file(path) != 0 && ip[0] != '/')
			load_module_file(ip);
		ip = c ? c + 1 : NULL;
	}
}

/*
 * ros.insmod      loaded before chroot (early firmware consumers)
 * ros.insmodlate  loaded after a delay, once RouterOS' net has settled
 * ros.insmoddelay seconds for the late list (default 45)
 *
 * On the real XG-040G-MD the airoha-xpon probe creates a pon0/xpon sysfs
 * link.  If RouterOS' net reconfigures the GDM netdev after that, the link
 * disappears; binding xpon after net is up keeps the instance link stable.
 * The en7572 firmware must still be requested early, while the initramfs
 * firmware tree is guaranteed to be available.
 */
static void load_extra_modules(void)
{
	/* cmdline_val() returns a pointer into one static buffer; copy each
	 * value immediately, before the next lookup overwrites it. */
	char insb[256] = "", lateb[256] = "", delayb[32] = "";
	const char *v;

	v = cmdline_val("ros.insmod");
	if (v)
		snprintf(insb, sizeof(insb), "%s", v);
	v = cmdline_val("ros.insmodlate");
	if (v)
		snprintf(lateb, sizeof(lateb), "%s", v);
	v = cmdline_val("ros.insmoddelay");
	if (v)
		snprintf(delayb, sizeof(delayb), "%s", v);

	int secs = delayb[0] ? atoi(delayb) : 45;
	load_module_list(insb);
	if (lateb[0]) {
		pid_t dp = fork();

		if (dp == 0) {
			int i;

			if (secs > 0)
				sleep((unsigned int)secs);
			msg("compat: late insmod now\n");
			load_module_list(lateb);
			/*
			 * airoha-xpon binds to the PON GDM2 netdev (eth5) and
			 * may dev_close() it while stopping RX.  RouterOS then
			 * flags addresses on the interface INVALID.  Keep it
			 * administratively up until the driver settles.
			 */
			for (i = 0; i < 30; i++) {
				if_set_up("eth5");
				sleep(1);
			}
			if_set_up("eth5");
			_exit(0);
		}
		msg("compat: late insmod deferred\n");
	}
}

/*
 * Networking modules for real hardware (qca-ssdk, qca-nss-dp), loaded from
 * the initramfs root before configure_net() so the NSS-DP netdevs exist and
 * can be matched to the wired port by carrier.  Comma-separated, absolute.
 */
static void load_net_modules(void)
{
		const char *mods = cmdline_val("ros.netmods");
	char ibuf[256];
	char *ip;

	if (!mods)
		return;
	snprintf(ibuf, sizeof(ibuf), "%s", mods);
	ip = ibuf;
	while (ip && *ip) {
		char *c = strchr(ip, ',');

		if (c)
			*c = 0;
		msg("compat: net insmod ");
		msg(ip);
		msg("\n");
		if (load_module_file(ip) != 0)
			msg("compat: net module load failed\n");
		ip = c ? c + 1 : NULL;
	}
}


/* Without devtmpfs, create /dev/vda with the major the kernel registered for
 * virtio-blk (dynamic: read it from /proc/devices). */
static void make_virtio_blk_nodes(void)
{
	char buf[4096];
	int fd = open("/proc/devices", O_RDONLY);
	unsigned major = 254;
	if (fd >= 0) {
		ssize_t n = read(fd, buf, sizeof(buf) - 1);
		close(fd);
		if (n > 0) {
			buf[n] = 0;
			char *line = strtok(buf, "\n");
			while (line) {
				unsigned m;
				char name[64];
				if (sscanf(line, "%u %63s", &m, name) == 2 &&
				    (strcmp(name, "virtblk") == 0 ||
				     strcmp(name, "vda") == 0)) {
					major = m;
					break;
				}
				line = strtok(NULL, "\n");
			}
		}
	}
	char info[96];
	snprintf(info, sizeof(info), "compat: virtblk major %u\n", major);
	msg(info);
	make_node("/dev/vda", S_IFBLK | 0600, major, 0);
	make_node("/dev/vdb", S_IFBLK | 0600, major, 16);
	/* the services run chrooted in /ros: the same nodes must exist there */
	make_node("/ros/dev/vda", S_IFBLK | 0600, major, 0);
	make_node("/ros/dev/vdb", S_IFBLK | 0600, major, 16);
}

/*
 * sysinit normally fills /ram/gum.list from the *.info manifests that sit
 * next to the WinBox/WebFig .jg.gz bundles.  mproxy serves that file as the
 * WinBox "list" item; without it WinBox 4 gives "Failed to open the index
 * file" and never opens the management UI.  We run loader directly, so build
 * the same file: one manifest line per bundle, main "roteros" last.
 */
static void make_gum_list(void)
{
	static const char *const order[] = {
		"wave2", "secure", "ppp", "ipv6", "hotspot", "dhcp",
		"advtool", "roteros", NULL
	};
	char out[8192];
	size_t o = 0;
	int i, fd;
	int entries = 0;

	for (i = 0; order[i]; i++) {
		char gz[160], info[160];
		ssize_t n;

		snprintf(gz, sizeof(gz), "/ros/home/web/webfig/%s.jg.gz",
			 order[i]);
		if (access(gz, F_OK) != 0)
			continue;
		snprintf(info, sizeof(info), "/ros/home/web/webfig/%s.info",
			 order[i]);
		fd = open(info, O_RDONLY);
		if (fd < 0)
			continue;
		n = read(fd, out + o, sizeof(out) - o);
		close(fd);
		if (n > 0) {
			o += (size_t)n;
			entries++;
		}
	}
	if (o == 0)
		return;
	fd = open("/ros/ram/gum.list", O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) {
		msg("compat: cannot create /ram/gum.list\n");
		return;
	}
	if (write(fd, out, o) != (ssize_t)o)
		msg("compat: short write to /ram/gum.list\n");
	close(fd);
	{
		char line[96];

		snprintf(line, sizeof(line),
			 "compat: /ram/gum.list built for WinBox (%d pages)\n",
			 entries);
		msg(line);
	}
}

/*
 * M6: the official NPK rootfs keeps optional packages under /bndl/<pkg>, and
 * sysinit normally installs them into the rootfs.  We run loader directly, so
 * overlay each package tree onto /ros ourselves (binaries, libs, webfig
 * manifests) before make_gum_list() and before the services start.
 */
static int copy_regular(const char *src, const char *dst, mode_t mode)
{
	char buf[65536];
	ssize_t n;
	int in, out;

	in = open(src, O_RDONLY);
	if (in < 0)
		return -1;
	(void)unlink(dst);
	out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, mode & 07777);
	if (out < 0) {
		close(in);
		return -1;
	}
	while ((n = read(in, buf, sizeof(buf))) > 0) {
		ssize_t off = 0;

		while (off < n) {
			ssize_t w = write(out, buf + off, n - off);

			if (w <= 0) {
				close(in);
				close(out);
				return -1;
			}
			off += w;
		}
	}
	close(in);
	(void)fchmod(out, mode & 07777);
	close(out);
	return n < 0 ? -1 : 0;
}

static void overlay_dir(const char *src, const char *dst, int *files)
{
	DIR *d = opendir(src);
	struct dirent *de;

	if (!d)
		return;
	(void)mkdir(dst, 0755);
	while ((de = readdir(d))) {
		char s[PATH_MAX], t[PATH_MAX];
		struct stat st;

		if (de->d_name[0] == '.' &&
		    (de->d_name[1] == 0 ||
		     (de->d_name[1] == '.' && de->d_name[2] == 0)))
			continue;
		snprintf(s, sizeof(s), "%s/%s", src, de->d_name);
		snprintf(t, sizeof(t), "%s/%s", dst, de->d_name);
		if (lstat(s, &st) != 0)
			continue;
		if (S_ISDIR(st.st_mode)) {
			(void)mkdir(t, st.st_mode & 07777);
			overlay_dir(s, t, files);
		} else if (S_ISLNK(st.st_mode)) {
			char target[PATH_MAX];
			ssize_t k = readlink(s, target, sizeof(target) - 1);

			if (k <= 0)
				continue;
			target[k] = 0;
			(void)unlink(t);
			if (symlink(target, t) == 0)
				(*files)++;
		} else if (S_ISREG(st.st_mode)) {
			if (copy_regular(s, t, st.st_mode) == 0)
				(*files)++;
		}
	}
	closedir(d);
}

/*
 * NETWRAP=1 diagnostics: install the per-process tracing launcher for the
 * interface daemon `net` (fasttrack rule-compile path).  The real binary is
 * moved aside and the launcher preloads /trace_net.so for net only.
 */
static void install_net_wrapper(void)
{
	if (!cmdline_val("ros.netwrap"))
		return;
	if (access("/netwrap", X_OK) != 0)
		return;
	if (access("/ros/nova/bin/net", F_OK) == 0 &&
	    access("/ros/nova/bin/net.real", F_OK) != 0) {
		if (rename("/ros/nova/bin/net", "/ros/nova/bin/net.real") != 0) {
			msg("compat: net wrapper: rename failed\n");
			return;
		}
	}
	if (copy_regular("/netwrap", "/ros/nova/bin/net", 0755) != 0) {
		msg("compat: net wrapper: copy failed\n");
		return;
	}
	msg("compat: net wrapper installed\n");
}

/*
 * IPSECWRAP=1 diagnostics: install the per-process tracing launcher for the
 * security bundle's ipsec daemon after the bundle overlay (which would
 * otherwise overwrite it).  ipsec-worker is repointed at the same launcher.
 */
static void install_ipsec_wrapper(void)
{
	if (access("/ipsecwrap", X_OK) != 0)
		return;
	mkdir("/ros/bndl/security/nova/bin/i", 0755);
	if (access("/ros/bndl/security/nova/bin/ipsec", F_OK) == 0 &&
	    access("/ros/bndl/security/nova/bin/i/ipsec.real", F_OK) != 0) {
		if (rename("/ros/bndl/security/nova/bin/ipsec",
			   "/ros/bndl/security/nova/bin/i/ipsec.real") != 0) {
			msg("compat: ipsec wrapper: rename failed\n");
			return;
		}
	}
	if (copy_regular("/ipsecwrap", "/ros/bndl/security/nova/bin/ipsec", 0755) != 0) {
		msg("compat: ipsec wrapper: copy failed\n");
		return;
	}
msg("compat: ipsec wrapper installed\n");
}

/*
 * Test hook: mount a squashfs bundle image (QEMU virtio-blk /dev/vdb) over
 * /ros/bndl/advanced-tools so nv::hasPackage() sees a squashfs, matching the
 * real device layout.  Enabled with ros.sqtest=1.
 */
static void mount_test_squash(void)
{
	if (!cmdline_val("ros.sqtest")) {
		return;
	}
	mkdir("/ros/bndl", 0755);
	mkdir("/ros/bndl/pon", 0755);
	if (mount("/dev/vdb", "/ros/bndl/pon", "squashfs",
		  MS_RDONLY, "") == 0) {
		msg("compat: squashfs pon-test mounted\n");
	} else {
		msg("compat: squashfs mount failed: ");
		msg(strerror(errno));
		msg("\n");
	}
}

static void overlay_bundles(void)
{
	DIR *d = opendir("/ros/bndl");
	struct dirent *de;
	int pkgs = 0, files = 0;
	char line[128];

	if (!d) {
		msg("compat: no /ros/bndl package tree\n");
		return;
	}
	while ((de = readdir(d))) {
		char src[PATH_MAX];
		struct stat st;

		if (de->d_name[0] == '.')
			continue;
		snprintf(src, sizeof(src), "/ros/bndl/%s", de->d_name);
		if (stat(src, &st) != 0 || !S_ISDIR(st.st_mode))
			continue;
		overlay_dir(src, "/ros", &files);
		pkgs++;
	}
	closedir(d);
	snprintf(line, sizeof(line),
		 "compat: bundle overlay: %d packages, %d files\n", pkgs, files);
	msg(line);
}

/*
 * M6: expose the bundles as installed packages under /ram/pckg (RouterOS'
 * /pckg).  nv::hasPackage() expects /pckg/<name> to be a symlink whose target
 * is /bndl/<name> (or a squashfs mount); sysinit creates that layout for
 * bundle-backed packages.  A bind mount is NOT sufficient: statfs() then
 * reports tmpfs, hasPackage() returns false and package services stay off.
 */
static int register_bundle_pckg(void)
{
	DIR *d = opendir("/ros/bndl");
	struct dirent *de;
	int pkgs = 0;
	char line[128];

	if (!d)
		return 0;
	while ((de = readdir(d))) {
		char src[PATH_MAX], link[PATH_MAX];
		struct stat st;

		if (de->d_name[0] == '.')
			continue;
		snprintf(src, sizeof(src), "/ros/bndl/%s", de->d_name);
		if (stat(src, &st) != 0 || !S_ISDIR(st.st_mode))
			continue;
		/* target string is resolved inside the compat chroot */
		snprintf(src, sizeof(src), "/bndl/%s", de->d_name);
		snprintf(link, sizeof(link), "/ros/ram/pckg/%s", de->d_name);
		(void)unlink(link);
		if (symlink(src, link) == 0)
			pkgs++;
		else {
			msg("compat: symlink /pckg/");
			msg(de->d_name);
			msg(" failed: ");
			msg(strerror(errno));
			msg("\n");
		}
	}
	closedir(d);
	snprintf(line, sizeof(line),
		 "compat: /pckg bundle links: %d\n", pkgs);
	msg(line);
	return pkgs;
}

/*
 * Custom console commands.
 *
 * The RouterOS CLI command tree is the memory image in
 * /nova/lib/console/1073741824.mem (mapped at 0x40000000).  The stock
 * /system/shell record is present in that image but carries the hidden
 * (0x2000) and no-exec (0x4000) flag bits; /system/openwrt is the same
 * record cloned under a new name with those bits cleared.  The clone keeps
 * the action of /system/shell, i.e. the option/shell package's Linux bash
 * (interactive, or "cmd=..." for a non-interactive command).
 *
 * Extra commands can be described in /roscli.conf (one
 * "<menu> <name> <clone> [clear set]" line each), copied into the
 * initramfs from the host by run_compat.sh.
 */
static void install_cli_commands(void)
{
	const char *db = "/ros/nova/lib/console/1073741824.mem";
	struct roscli_db *h;

	h = roscli_open(db);
	if (!h) {
		msg("compat: console db not patched (open failed)\n");
		return;
	}
	if (roscli_find(h, "system/openwrt") >= 0) {
		msg("compat: console command /system/openwrt present\n");
	} else if (roscli_add(h, "system", "openwrt", "system/shell",
			      ROSCLI_FLAG_HIDDEN | ROSCLI_FLAG_NOEXEC,
			      0xa2c) == 0 && roscli_save(h) == 0) {
		msg("compat: console command /system/openwrt installed\n");
	} else {
		msg("compat: console command /system/openwrt not installed\n");
	}


	if (access("/roscli.conf", R_OK) == 0) {
		int n = roscli_apply_file(h, "/roscli.conf");

		if (n > 0 && roscli_save(h) == 0) {
			char line[64];
			snprintf(line, sizeof(line),
				 "compat: %d custom console command(s)\n", n);
			msg(line);
		}
	}
	roscli_close(h);
}

/* The stock RouterOS initramfs /init keeps PID 1 and runs /sbin/sysinit as
 * a child.  sys2 turns /system/reboot into kill(1, SIGINT) and the CLI
 * shutdown path into kill(1, SIGWINCH); the init then performs the kernel
 * reboot(2).  When compat_init keeps PID 1 (ros.keepinit=1) it must provide
 * that half of the contract, otherwise the signal is discarded because a
 * handlerless PID 1 ignores it and the command hangs.  QEMU runs with
 * -no-reboot, so a successful reboot(2) terminates the VM, which is also
 * the T4 persistence contract.  The handlers are installed after the
 * loader child is forked so neither the signal mask nor the dispositions
 * leak into the RouterOS userland across execve. */
static volatile sig_atomic_t init_signal;

static void init_signal_handler(int sig)
{
	init_signal = sig;
}

static void init_wrapper_loop(void)
{
	struct sigaction sa;
	sigset_t block, wait;

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = init_signal_handler;
	sigemptyset(&sa.sa_mask);
	sigaction(SIGWINCH, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGUSR1, &sa, NULL);
	sigaction(SIGUSR2, &sa, NULL);
	sigaction(SIGCHLD, &sa, NULL);

	sigemptyset(&block);
	sigaddset(&block, SIGWINCH);
	sigaddset(&block, SIGINT);
	sigaddset(&block, SIGUSR1);
	sigaddset(&block, SIGUSR2);
	sigaddset(&block, SIGCHLD);
	sigprocmask(SIG_BLOCK, &block, &wait);

	for (;;) {
		int sig = init_signal;

		init_signal = 0;
		while (waitpid(-1, NULL, WNOHANG) > 0)
			;
		switch (sig) {
		case SIGINT:
			msg("compat: PID1 SIGINT, rebooting\n");
			sync();
			reboot(RB_AUTOBOOT);
			break;
		case SIGWINCH:
			msg("compat: PID1 SIGWINCH, powering off\n");
			sync();
			reboot(RB_POWER_OFF);
			break;
		case SIGUSR1:
		case SIGUSR2:
			msg("compat: PID1 control signal, ignored\n");
			break;
		default:
			break;
		}
		sigsuspend(&wait);
	}
}

int main(void)
{
	msg("compat: start\n");
	if (mount("devtmpfs", "/dev", "devtmpfs", 0, NULL) != 0) {
		msg("compat: devtmpfs unavailable, creating nodes\n");
		make_node("/dev/console", S_IFCHR | 0600, 5, 1);
		make_node("/dev/null", S_IFCHR | 0666, 1, 3);
		make_node("/dev/zero", S_IFCHR | 0666, 1, 5);
		make_node("/dev/tty", S_IFCHR | 0666, 5, 0);
		make_node("/dev/ttyAMA0", S_IFCHR | 0600, 204, 64);
		make_virtio_blk_nodes();
	}
	mount_or_die("proc", "/proc", "proc", 0, NULL);
	setup_coredump();
	mount_or_die("sysfs", "/sys", "sysfs", 0, NULL);
	/* real hardware: bring up the NSS-DP netdevs before configuring one */
	load_net_modules();
	{
		const char *br = cmdline_val("ros.bridge");

		if (br && *br) {
			char brname[16];

			snprintf(brname, sizeof(brname), "%s", br);
			setup_bridge(brname);
		}
	}
	{
		/* ros.netlater=N leaves the NIC administratively down while
		 * RouterOS starts, then configures it N seconds later. */
		const char *later = cmdline_val("ros.netlater");
		int secs = later ? atoi(later) : 0;

		if (secs > 0) {
			pid_t lp = fork();

			if (lp == 0) {
				sleep(secs);
				configure_net();
				_exit(0);
			}
			msg("compat: net device left down until later\n");
		} else {
			configure_net();
		}
	}
	if (cmdline_val("ros.mplsup") || cmdline_val("ros.nicup"))
		bring_up_extra_nics();
	if (cmdline_val("ros.cpuhide")) {
		bridge_cmd("link", "set", "eth0", "name", "cpu0", NULL);
		msg("compat: renamed eth0 -> cpu0");
	}
	start_dbgsh();
	start_kroutes();
	start_udpecho();
	mkdir("/ros", 0755);
	if (!cmdline_val("ros.flashdisk") &&
	    mount("/dev/vda", "/ros", "squashfs", MS_RDONLY, "") != 0 &&
	    mount("/dev/vda", "/ros", "ext4", MS_RDONLY, "") != 0) {
		/* no usable block device: the rootfs may be inside the initramfs */
		if (access("/ros/nova/bin", R_OK) != 0) {
			msg("compat: no RouterOS rootfs (image or initramfs)\n");
			for (;;) {
				sleep(3600);
			}
		}
		msg("compat: using /ros from the initramfs\n");
	}
	mount_test_squash();
	overlay_bundles();
	install_ipsec_wrapper();
	install_net_wrapper();
	mount_or_die("/proc", "/ros/proc", "proc", MS_BIND, NULL);
	mount_or_die("/sys", "/ros/sys", "sysfs", MS_BIND, NULL);
	int roscompat = load_roscompat();
	if (roscompat == 0) {
		char fwparams[128] = "";
		const char *fwp = cmdline_val("ros.fwdfastparams");

		if (fwp)
			snprintf(fwparams, sizeof(fwparams), "%s", fwp);
		if (load_module_file_params("/ros/fwdfast.ko", fwparams) == 0) {
			msg("compat: fwdfast.ko loaded\n");
			if (!cmdline_val("ros.novirtiotest") &&
			    load_module_file("/ros/fwdfast_virtio_test.ko") == 0)
				msg("compat: fwdfast_virtio_test.ko loaded\n");
			if (load_module_file("/ros/fwdfast_ptp_test.ko") == 0)
				msg("compat: fwdfast_ptp_test.ko loaded\n");
		} else {
			msg("compat: fwdfast.ko not loaded\n");
		}
		if (access("/ros/rosbtest.ko", R_OK) == 0 &&
		    load_module_file("/ros/rosbtest.ko") == 0) {
			msg("compat: rosbtest.ko loaded\n");
			make_misc_node("/ros/dev/btest", "btest", 0600);
		}
		/* fwdfast misc devices the RouterOS daemons open by path */
		make_misc_node("/ros/dev/fast_path_sniffer",
			       "fast_path_sniffer", 0600);
		make_misc_node("/ros/dev/addrlist", "addrlist", 0600);
		make_misc_node("/ros/dev/vrrp", "vrrp", 0600);
		make_misc_node("/ros/dev/trafflow", "trafflow", 0600);
	}
	/* optional original-driver stack (reference kernel) and the device nodes
	 * it registers in devtmpfs */
	load_extra_modules();
	/* PON netdevs (pon0/omci0/oam0) appear after the modules above; replay
	 * their add events so RouterOS' moduler/net can see them too. */
	if (cmdline_val("ros.ueventinject"))
		start_uevent_inject();
	/* S7: ppp_generic uses char major 108 (not misc); the RouterOS ppp
	 * daemon opens /dev/ppp to create pppox/pppoe interfaces. */
	make_node("/ros/dev/ppp", S_IFCHR | 0600, 108, 0);
	/* S7: the stock L2TP stack is a misc driver (/dev/l2tp).  Our 6.12
	 * port uses the fixed minor 240 (kernel/rosl2tp) so this node stays
	 * valid across the module reloads the ppp daemon performs. */
	make_node("/ros/dev/l2tp", S_IFCHR | 0600, 10, 240);
	/* S11R12: ovpn.ko is a misc device with fixed minor 251, loaded lazily
	 * by the ppp daemon on the first OVPN session.  Its devtmpfs node in the
	 * host /dev never reaches the chroot plain /ros/dev; vendor ppp opens
	 * /dev/ovpn right after insmod and exits 1 on ENOENT (REA ppp 0x43c60).
	 * This static node makes the open resolve once ovpn.ko is registered. */
	make_node("/ros/dev/ovpn", S_IFCHR | 0600, 10, 251);
	/*
	 * S7 used this probe to verify PPPIOCNEWUNIT at boot.  Creating a
	 * PPP unit here registers a transient ppp0 netdev; the RouterOS net
	 * module caches that interface object and later refuses the real
	 * ppp0 with "ifaces: add (ppp0#N) name conflicts with (ppp0#M)",
	 * which leaves every RouterOS PPP interface (L2TP and PPPoE) with
	 * running=false and its dynamic address uninstalled.  The probe is
	 * now opt-in (ros.pppdiag=1) so a normal boot never creates the
	 * stale object.
	 */
	if (cmdline_val("ros.pppdiag")) {
		int pfd = open("/ros/dev/ppp", O_RDWR);
		int punit = -1;
		int pr = pfd >= 0 ? ioctl(pfd, PPPIOCNEWUNIT, &punit) : -1;
		char pl[96];

		snprintf(pl, sizeof(pl),
			 "compat: PPPIOCNEWUNIT ret=%d unit=%d errno=%s\n",
			 pr, punit, pr < 0 ? strerror(errno) : "ok");
		msg(pl);
		if (pfd >= 0)
			close(pfd);
	}
	mirror_dev_nodes();
	/* keep the rootfs /dev (it carries the fake mtdblock2) and add the
	 * character devices the daemons need */
	mkdir("/ros/dev", 0755);
	make_node("/ros/dev/null", S_IFCHR | 0666, 1, 3);
	make_node("/ros/dev/zero", S_IFCHR | 0666, 1, 5);
	make_node("/ros/dev/kmsg", S_IFCHR | 0600, 1, 11);
	make_node("/ros/dev/console", S_IFCHR | 0600, 5, 1);
	make_node("/ros/dev/tty", S_IFCHR | 0666, 5, 0);
	make_node("/ros/dev/urandom", S_IFCHR | 0666, 1, 9);
	make_node("/ros/dev/random", S_IFCHR | 0666, 1, 8);
	/* serial console / sermgr: the official store has serial-login enabled */
	make_node("/ros/dev/ttyAMA0", S_IFCHR | 0600, 204, 64);
	make_node("/ros/dev/ttyS0", S_IFCHR | 0600, 4, 64);
	make_node("/ros/dev/ttyS1", S_IFCHR | 0600, 4, 65);
	make_node("/ros/dev/tty1", S_IFCHR | 0600, 4, 1);
	make_node("/ros/dev/tty2", S_IFCHR | 0600, 4, 2);
	/* Unix98 ptys for the console services: telnet's login, WinBox
	 * Terminal (/nova/bin/mepty) and ssh need /dev/ptmx plus a devpts
	 * mount.  Without them every console session dies immediately. */
	make_node("/ros/dev/ptmx", S_IFCHR | 0666, 5, 2);
	mkdir("/ros/dev/pts", 0755);
	if (mount("devpts", "/ros/dev/pts", "devpts", 0, NULL) != 0)
		msg("compat: devpts mount at /ros/dev/pts failed\n");
	else
		msg("compat: devpts mounted at /ros/dev/pts\n");
	/* The Linux side (initramfs) for the /system/openwrt shell: a plain
	 * bind (no submounts) so /openwrt shows /init, the probes and the
	 * RouterOS rootfs without recursing into the bind itself. */
	mkdir("/ros/openwrt", 0755);
	if (mount("/", "/ros/openwrt", NULL, MS_BIND, NULL) != 0)
		msg("compat: bind / -> /ros/openwrt failed\n");
	else
		msg("compat: initramfs visible at /openwrt\n");
	symlink("/dev/ttyAMA0", "/ros/dev/serial0");
	symlink("/dev/ttyS0", "/ros/dev/serial1");
	symlink("/dev/console", "/ros/dev/xcon0");
	mount_or_die("tmpfs", "/ros/ram", "tmpfs", 0, NULL);
	make_gum_list();

	/* RouterOS' /pckg is a symlink to /ram/pckg; the separate "option"
	 * NPK is expected there (loader waits for /pckg/option at startup). */
	mkdir("/ros/ram/pckg", 0755);
	register_bundle_pckg();
	mkdir("/ros/ram/pckg/option", 0755);
	if (access("/option", F_OK) == 0) {
		if (mount("/option", "/ros/ram/pckg/option", NULL, MS_BIND, NULL) != 0) {
			msg("compat: bind /option failed: ");
			msg(strerror(errno));
			msg("\n");
		} else {
			msg("compat: /pckg/option mounted from /option\n");
		}
	}

	/* RouterOS' persistent tree: /rw -> /flash/rw and /nova/store ->
	 * /rw/store.  sysinit normally creates this; we run loader directly.
	 * When the official flash tree is available, bind it in place. */
	mkdir("/ros/flash", 0755);
	mkdir("/ros/flash/rw", 0755);
	if (access("/flashseed", F_OK) == 0) {
		if (mount("/flashseed", "/ros/flash/rw", NULL, MS_BIND, NULL) == 0)
			msg("compat: /flash/rw seeded from the official flash\n");
		else {
			msg("compat: bind /flashseed failed: ");
			msg(strerror(errno));
			msg("\n");
		}
	} else {
		static const char *const rw_dirs[] = {
			"/ros/flash/rw/store", "/ros/flash/rw/logs",
			"/ros/flash/rw/tmp", "/ros/flash/rw/run",
			"/ros/flash/rw/disk", "/ros/flash/rw/pckg",
			"/ros/flash/rw/nova", "/ros/flash/rw/media",
			"/ros/flash/rw/lib", NULL
		};
		int i;

		for (i = 0; rw_dirs[i]; i++)
			mkdir(rw_dirs[i], 0755);
		msg("compat: empty /flash/rw tree created\n");
	}

	/* T4: optional persistent flash image (virtio-blk, ext4), prepared on
	 * the host from flashseed/rw.  Mounting it over /ros/flash/rw makes
	 * the RouterOS store survive a reboot. */
	if (cmdline_val("ros.flashdisk")) {
		static const char *const fmods[] = {
			"/ros/lib/modules/6.12.67/crypto/crc32c_generic.ko",
			"/ros/lib/modules/6.12.67/lib/libcrc32c.ko",
			"/ros/lib/modules/6.12.67/fs/jbd2/jbd2.ko",
			"/ros/lib/modules/6.12.67/fs/mbcache.ko",
			"/ros/lib/modules/6.12.67/fs/ext4/ext4.ko",
			NULL
		};
		int fi;

		for (fi = 0; fmods[fi]; fi++)
			load_module_file(fmods[fi]);
		for (fi = 0; fi < 50 && access("/dev/vda", F_OK) != 0; fi++)
			usleep(100000);
		if (mount("/dev/vda", "/ros/flash/rw", "ext4", 0, "") == 0)
			msg("compat: flashdisk mounted at /ros/flash/rw\n");
		else {
			msg("compat: flashdisk mount failed: ");
			msg(strerror(errno));
			msg("\n");
		}
	}

	if (roscompat == 0) {
		/* real devices from roscompat.ko */
		make_node("/ros/dev/flash", S_IFCHR | 0600, 10, 248);
		make_node("/ros/dev/jiffies", S_IFCHR | 0444, 10, 61);
		make_node("/ros/dev/rb", S_IFCHR | 0600, 10, 247);
		make_node("/ros/dev/ticker", S_IFCHR | 0600, 10, 243);
		make_node("/ros/dev/watchdog", S_IFCHR | 0600, 10, 130);
		make_node("/ros/dev/fast_path_rps", S_IFCHR | 0600, 10, 249);
		make_node("/ros/dev/util", S_IFCHR | 0600, 10, 251);
		make_node("/ros/dev/log244", S_IFCHR | 0600, 60, 244);
		msg("compat: /dev/{flash,jiffies,rb,ticker,watchdog,fast_path_rps,log244} from roscompat\n");
	} else {
		/* probe: a plain file at /dev/flash so loader takes the native
		 * path and we can trace exactly which 'F' ioctls it issues */
		int ffd = open("/ros/dev/flash",
			       O_CREAT | O_RDWR | O_TRUNC, 0600);
		if (ffd >= 0) {
			close(ffd);
			msg("compat: /dev/flash probe file created\n");
		}

		/* probe: a plain 4 KiB file at /dev/jiffies */
		int jfd = open("/ros/dev/jiffies",
			       O_CREAT | O_RDWR | O_TRUNC, 0666);
		if (jfd >= 0) {
			char zbuf[4096];

			memset(zbuf, 0, sizeof(zbuf));
			if (write(jfd, zbuf, sizeof(zbuf)) !=
			    (ssize_t) sizeof(zbuf)) {
				msg("compat: /dev/jiffies probe write failed\n");
			}
			close(jfd);
			msg("compat: /dev/jiffies probe file created\n");
		}
	}

	{
		int pfd = open("/proc/mtd", O_RDONLY);
		char pb[512];
		ssize_t pn;
		if (pfd >= 0) {
			pn = read(pfd, pb, sizeof(pb) - 1);
			if (pn > 0) {
				pb[pn] = 0;
				msg("compat: /proc/mtd:\n");
				msg(pb);
			}
			close(pfd);
		} else {
			msg("compat: /proc/mtd missing\n");
		}
	}

	/* /dev/mtdblock2 must be a real MTD block device: mtdram is registered
	 * from the cmdline and mtdparts splits it; we pour the MBR image into
	 * the third partition. */
	make_node("/dev/mtd0", S_IFCHR | 0600, 90, 0);
	make_node("/dev/mtdblock0", S_IFBLK | 0600, 31, 0);
	make_node("/dev/mtdblock2", S_IFBLK | 0600, 31, 0);
	/* loader asks for mtdblock2; we only have one mtdram device, so point
	 * the name at minor 0 (a real MTD block device with MTD ioctls) */
	make_node("/ros/dev/mtdblock2", S_IFBLK | 0600, 31, 0);
	int mfd = open("/dev/mtd0", O_RDWR);
	int ffd = open("/mtd2.img", O_RDONLY);
	if (mfd >= 0 && ffd >= 0) {
		char buf[65536];
		ssize_t n;
		off_t off = 0;
		while ((n = read(ffd, buf, sizeof(buf))) > 0) {
			ssize_t w = pwrite(mfd, buf, (size_t) n, off);
			if (w != n) {
				msg("compat: mtd write failed: ");
				msg(strerror(errno));
				msg("\n");
				break;
			}
			off += n;
		}
		msg("compat: MBR image written to /dev/mtd2\n");
	} else {
		msg("compat: /dev/mtd2 or /mtd2.img missing\n");
	}
	if (mfd >= 0) {
		close(mfd);
	}
	/* The original 5.6.3 kernel has no mtdram.  When run_compat.sh attaches
	 * the MBR image as virtio-blk, point /dev/mtdblock2 at that block
	 * device (devtmpfs provides /dev/vda itself). */
	if (mfd < 0) {
		struct stat st;

		if (stat("/dev/vda", &st) == 0 && S_ISBLK(st.st_mode)) {
			unlink("/dev/mtdblock2");
			make_node("/dev/mtdblock2", S_IFBLK | 0600,
				  major(st.st_rdev), minor(st.st_rdev));
			unlink("/ros/dev/mtdblock2");
			make_node("/ros/dev/mtdblock2", S_IFBLK | 0600,
				  major(st.st_rdev), minor(st.st_rdev));
			msg("compat: mtdblock2 -> vda dev node\n");
		}
	}
	if (ffd >= 0) {
		close(ffd);
	}
	{
		int bfd = open("/dev/mtdblock2", O_RDONLY);
		if (bfd >= 0) {
			unsigned long long sz = 0;
			char line[128];
			if (ioctl(bfd, 0x80081272, &sz) == 0) {
				snprintf(line, sizeof(line),
					 "compat: mtdblock2 size %llu\n", sz);
			} else {
				snprintf(line, sizeof(line),
					 "compat: mtdblock2 size ioctl failed: %s\n",
					 strerror(errno));
			}
			msg(line);
			close(bfd);
		} else {
			msg("compat: cannot open /dev/mtdblock2\n");
		}
	}

	const char *elf = cmdline_val("ros.elf");
	char elf_buf[256];
	if (!elf) {
		elf = "/nova/bin/mproxy";
	}
	/* cmdline_val() uses one static buffer; copy before other queries. */
	snprintf(elf_buf, sizeof(elf_buf), "%s", elf);
	elf = elf_buf;
	dump_elf(elf);

	/* patch the console command database while /ros and the initramfs
	 * root are both reachable (before the chroot) */
	install_cli_commands();
	if (chroot("/ros") != 0) {
		msg("compat: chroot failed\n");
	}
	chdir("/");
	start_pvidsync();
	setenv("PATH", "/nova/bin:/bin:/sbin:/usr/bin", 1);
	msg(access("/trace.so", F_OK) == 0 ? "compat: LD_PRELOAD=/trace.so\n"
					  : "compat: no /trace.so\n");

	dump_elf(elf);
	/* ros.watch=<comm> dumps wchan/syscall of matching processes for 5 min
	 * (cmdline_val uses a static buffer, so copy the value first). */
	{
		const char *w = cmdline_val("ros.watch");

		if (w) {
			char want[64];
			size_t wl = strlen(w);

			if (wl > sizeof(want) - 1)
				wl = sizeof(want) - 1;
			memcpy(want, w, wl);
			want[wl] = 0;
			start_watch(want, 300);
		}
	}
	{
		const char *s = cmdline_val("ros.syswatch");

		if (s) {
			char want[64];
			size_t wl = strlen(s);

			if (wl > sizeof(want) - 1)
				wl = sizeof(want) - 1;
			const char *ss;
			int secs = 90;

			memcpy(want, s, wl);
			want[wl] = 0;
			ss = cmdline_val("ros.syswatchsecs");
			if (ss)
				secs = atoi(ss);
			start_syswatch(want, secs);
		}
	}
	if (cmdline_val("ros.diag")) {
		start_diag();
	}
	if (cmdline_val("ros.nettrace"))
		start_nettrace();
	if (cmdline_val("ros.ueventinject"))
		start_uevent_inject();
	/* RouterOS' net sends IPT_SO_SET_REPLACE for the filter table before
	 * the xt match/target extensions it references are loaded, and the
	 * compat translator turns a missing extension into -ENOENT (no
	 * modprobe in the initramfs).  Pre-load the legacy table modules and
	 * every netfilter extension we ship so the first replace succeeds. */
	{
		static const char *const nfdirs[] = {
			"/lib/modules/6.12.67/kernel/net/netfilter",
			"/lib/modules/6.12.67/kernel/net/ipv4/netfilter",
			"/lib/modules/6.12.67/kernel/net/ipv6/netfilter",
			NULL
		};
		int di;

		for (di = 0; nfdirs[di]; di++) {
			DIR *d = opendir(nfdirs[di]);
			struct dirent *de;

			if (!d)
				continue;
			while ((de = readdir(d))) {
				char mp[256];

				if (!strstr(de->d_name, ".ko"))
					continue;
				/* do not pull in a second firewall backend */
				if (!strncmp(de->d_name, "nf_tables", 9) ||
				    !strncmp(de->d_name, "nft_", 4) ||
				    !strncmp(de->d_name, "nfnetlink", 9))
					continue;
				snprintf(mp, sizeof(mp), "%s/%s", nfdirs[di],
					 de->d_name);
				load_module_file(mp);
			}
			closedir(d);
		}
		msg("compat: netfilter extensions preloaded\n");
	}

	net_rebind_late();
	/* ros.elf=a,b,c runs a and b in the background, then c in the
	 * foreground (e.g. loader + the daemons it spawns, then mproxy). */
	char spec[256];
	snprintf(spec, sizeof(spec), "%s", elf);
	char *parts[8];
	int np = 0;
	char *p = spec;
	while (p && np < 8) {
		char *c = strchr(p, ',');
		if (c) {
			*c = 0;
		}
		parts[np++] = p;
		p = c ? c + 1 : NULL;
	}
	/* The loader normally exports these for every service.  `user` reads
	 * getenv("arch") without a NULL check while building its identity
	 * message, so a direct loader start (no sysinit) must provide it. */
	char preload_env[64];
	char board_env[64];
	char *ev[10];
	int evn = 0;
	const char *board_name = cmdline_val("ros.boardname");

	snprintf(board_env, sizeof(board_env), "board=%s",
		 (board_name && *board_name) ? board_name : "xg-040g-md");
	ev[evn++] = "PATH=/nova/bin:/bin:/sbin:/usr/bin";
	ev[evn++] = "HOME=/";
	ev[evn++] = "TERM=linux";
	ev[evn++] = "arch=arm64";
	ev[evn++] = board_env;
	/* diagnostics: /trace.so logs here instead of /dev/kmsg, whose userspace
	 * writes are ratelimited and can drop RouterOS' own early printks. */
	ev[evn++] = "PT_LOG_FILE=/ram/pt.log";
	/* diagnostics: a freestanding ARM32 interposer copied to /trace.so by
	 * run_compat.sh when PRELOAD=1.  Not present in normal runs. */
	if (access("/trace.so", F_OK) == 0) {
		snprintf(preload_env, sizeof(preload_env), "LD_PRELOAD=/trace.so");
		ev[evn++] = preload_env;
	}
	ev[evn] = NULL;
	/* optional untraced background programs (e.g. ros.bg=/nova/bin/sstore)
	 * so a traced foreground binary can talk to them. */
	const char *bg = cmdline_val("ros.bg");
	if (bg) {
		char bgspec[256];
		char *bp;

		snprintf(bgspec, sizeof(bgspec), "%s", bg);
		bp = bgspec;
		while (bp && *bp) {
			char *c = strchr(bp, ',');
			char *const bav[] = { bp, NULL };
			pid_t bpid;

			if (c) {
				*c = 0;
			}
			bpid = fork();
			if (bpid == 0) {
				execve(bp, bav, ev);
				_exit(127);
			}
			msg("compat: bg ");
			msg(bp);
			msg("\n");
			if (strstr(bp, "sstore")) {
				for (int k = 0; k < 50; k++) {
					if (access("/ros/ram/storereg", F_OK) == 0) {
						break;
					}
					usleep(100000);
				}
				msg("compat: storereg ready\n");
			} else {
				sleep(1);
			}
			bp = c ? c + 1 : NULL;
		}
	}
	const char *tc = cmdline_val("ros.tracecomm");
	if (tc) {
		snprintf(trace_comm, sizeof(trace_comm), "%s", tc);
	}
	/* optional extra argv entries for the exec'd program (comma separated) */
	static char rargs_buf[128];
	char *rargs[8];
	int rac = 0;
	rargs[rac++] = parts[0];
	{
		const char *ar = cmdline_val("ros.args");

		if (ar) {
			snprintf(rargs_buf, sizeof(rargs_buf), "%s", ar);
			char *ap = rargs_buf;

			while (ap && *ap && rac < 7) {
				char *c = strchr(ap, ',');

				if (c)
					*c = 0;
				rargs[rac++] = ap;
				ap = c ? c + 1 : NULL;
			}
		}
	}
	rargs[rac] = NULL;
	if (cmdline_val("ros.trace")) {
		msg("compat: tracing ");
		msg(parts[0]);
		msg("\n");
		return run_traced(rargs, ev);
	}
	for (int i = 0; i + 1 < np; i++) {
		pid_t pid = fork();
		if (pid == 0) {
			char *const av[] = { parts[i], NULL };
			execve(parts[i], av, ev);
			_exit(127);
		}
		msg("compat: background ");
		msg(parts[i]);
		msg("\n");
		if (strstr(parts[i], "sstore")) {
			/* sysinit starts sstore first and waits for the store
			 * registration socket before loader. */
			for (int k = 0; k < 50; k++) {
				if (access("/ros/ram/storereg", F_OK) == 0) {
					break;
				}
				usleep(100000);
			}
			msg("compat: storereg ready\n");
		} else {
			sleep(2);
		}
	}
	if (np > 1) {
		for (int round = 0; round < 3; round++) {
			char hdr[64];
			sleep(round == 0 ? 6 : 8);
			dump_procs();
			snprintf(hdr, sizeof(hdr), "compat: /ram listing #%d\n",
				 round + 1);
			msg(hdr);
			DIR *d = opendir("/ram");
			if (d) {
				struct dirent *de;
				while ((de = readdir(d))) {
					msg("  ");
					msg(de->d_name);
					msg("\n");
				}
				closedir(d);
			} else {
				msg("  (no /ram)\n");
			}
		}
	}
	elf = parts[np - 1];
	msg("compat: exec ");
	msg(elf);
	msg("\n");
	{
		char *av[8];
		int ac = 0;

		av[ac++] = (char *)elf;
		for (int i = 1; i < rac && ac < 7; i++)
			av[ac++] = rargs[i];
		av[ac] = NULL;
		/* ros.keepinit=1 runs the program as a child and keeps compat_init
		 * as PID1, like the stock initramfs /init does with sysinit; this
		 * is what lets sys2's kill(1, SIGINT/SIGWINCH) reboot or power off
		 * the box (init_wrapper_loop above). */
		if (cmdline_val("ros.keepinit")) {
			pid_t kp = fork();

			if (kp == 0) {
				execve(elf, av, ev);
				_exit(127);
			}
			msg("compat: keepinit, child started\n");
			init_wrapper_loop();
		}
		execve(elf, av, ev);
	}
	char line[160];
	snprintf(line, sizeof(line), "compat: exec failed: %s\n", strerror(errno));
	msg(line);
	for (;;) {
		sleep(3600);
	}
	return 0;
}