#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

#define MAX 2048

typedef struct {
	int pid, uid;
	unsigned long long ticks;
	long rss;
	double cpu;
	char name[32];
} Proc;

static Proc procs[MAX], old[MAX];
static int nprocs, nold, ncpu = 1, real;
static long inst, firm;
static struct termios saved;

static int
slurp(char *path, char *buf, int n)
{
	int fd, len;

	if ((fd = open(path, O_RDONLY)) < 0)
		return -1;
	len = read(fd, buf, n - 1);
	close(fd);
	if (len < 0)
		return -1;
	buf[len] = 0;
	return len;
}

static long
meminfo(char *buf, char *key)
{
	char *p;

	if (!(p = strstr(buf, key)))
		return 0;
	return atol(p + strlen(key) + 1);
}

static long
installed(long tot)
{
	char path[64], buf[64];
	unsigned long long a, b, sum = 0;
	int i;

	for (i = 0; i < 256; i++) {
		snprintf(path, sizeof path, "/sys/firmware/memmap/%d/type", i);
		if (slurp(path, buf, sizeof buf) < 0)
			break;
		if (strncmp(buf, "System RAM", 10))
			continue;
		snprintf(path, sizeof path, "/sys/firmware/memmap/%d/start", i);
		slurp(path, buf, sizeof buf);
		a = strtoull(buf, 0, 16);
		snprintf(path, sizeof path, "/sys/firmware/memmap/%d/end", i);
		slurp(path, buf, sizeof buf);
		b = strtoull(buf, 0, 16);
		sum += b - a + 1;
	}
	if (sum)
		tot = sum / 1024;
	sum = (tot + 1048575) / 1048576 * 1048576;
	firm = sum - tot;
	return sum;
}

static unsigned long long
cputotal(void)
{
	char buf[256];
	unsigned long long t = 0, v;
	char *p;

	if (slurp("/proc/stat", buf, sizeof buf) < 0)
		return 0;
	for (p = buf + 3; *p && *p != '\n';) {
		v = strtoull(p, &p, 10);
		t += v;
	}
	return t;
}

static void
scan(void)
{
	char path[64], buf[1024], *p;
	unsigned long long ut, st;
	struct dirent *d;
	DIR *dir;
	Proc *q;
	int i;

	nprocs = 0;
	if (!(dir = opendir("/proc")))
		return;
	while ((d = readdir(dir)) && nprocs < MAX) {
		if (!isdigit((unsigned char)d->d_name[0]))
			continue;
		q = &procs[nprocs];
		q->pid = atoi(d->d_name);
		snprintf(path, sizeof path, "/proc/%d/stat", q->pid);
		if (slurp(path, buf, sizeof buf) < 0 || !(p = strrchr(buf, ')')))
			continue;
		*p = 0;
		snprintf(q->name, sizeof q->name, "%s", strchr(buf, '(') + 1);
		for (i = 0, p += 2; i < 11 && *p; p++)
			if (*p == ' ')
				i++;
		ut = strtoull(p, &p, 10);
		st = strtoull(p, &p, 10);
		q->ticks = ut + st;
		for (i = 0; i < 9 && *p; p++)
			if (*p == ' ')
				i++;
		q->rss = atol(p) * (getpagesize() / 1024);
		snprintf(path, sizeof path, "/proc/%d/status", q->pid);
		q->uid = 0;
		if (slurp(path, buf, sizeof buf) > 0 && (p = strstr(buf, "Uid:")))
			q->uid = atoi(p + 4);
		nprocs++;
	}
	closedir(dir);
}

static int
bycpu(const void *a, const void *b)
{
	const Proc *x = a, *y = b;

	if (x->cpu != y->cpu)
		return x->cpu < y->cpu ? 1 : -1;
	return y->rss - x->rss;
}

static void
draw(unsigned long long dt)
{
	char buf[2048], *user;
	struct winsize ws;
	struct passwd *pw;
	long tot, used;
	int i, j, rows;
	double up;

	for (i = 0; i < nprocs; i++) {
		procs[i].cpu = 0;
		for (j = 0; j < nold; j++)
			if (old[j].pid == procs[i].pid && dt)
				procs[i].cpu = 100.0 * ncpu * (procs[i].ticks - old[j].ticks) / dt;
	}
	qsort(procs, nprocs, sizeof *procs, bycpu);
	rows = 24;
	if (!ioctl(1, TIOCGWINSZ, &ws) && ws.ws_row)
		rows = ws.ws_row;
	slurp("/proc/meminfo", buf, sizeof buf);
	tot = meminfo(buf, "MemTotal");
	used = tot + meminfo(buf, "Shmem") - meminfo(buf, "MemFree") - meminfo(buf, "Buffers")
		- meminfo(buf, "Cached") - meminfo(buf, "SReclaimable");
	up = 0;
	if (slurp("/proc/uptime", buf, sizeof buf) > 0)
		up = atof(buf);
	printf("\033[H\033[2J");
	if (slurp("/proc/loadavg", buf, sizeof buf) < 14)
		buf[0] = 0;
	buf[14] = 0;
	printf("up %dh%02dm  load %s  tasks %d  mem %ldM / %ldM\n",
		(int)up / 3600, (int)up / 60 % 60, buf, nprocs, used / 1024, tot / 1024);
	if (real)
		printf("real %ldM / %ldM  firmware %ldM  kernel %ldM  used %ldM\n",
			(inst - tot + used) / 1024, inst / 1024, firm / 1024,
			(inst - tot - firm) / 1024, used / 1024);
	putchar('\n');
	printf("%6s %-8s %5s %7s  %s\n", "pid", "user", "cpu", "rss", "name");
	for (i = 0; i < nprocs && i < rows - 4 - real; i++) {
		pw = getpwuid(procs[i].uid);
		user = pw ? pw->pw_name : "?";
		printf("%6d %-8.8s %5.1f %6ldk  %s\n", procs[i].pid, user,
			procs[i].cpu, procs[i].rss, procs[i].name);
	}
	fflush(stdout);
}

static void
done(void)
{
	tcsetattr(0, TCSANOW, &saved);
	printf("\033[H\033[2J");
}

int
main(int argc, char *argv[])
{
	unsigned long long t0, t1;
	struct pollfd pfd = { 0, POLLIN, 0 };
	struct termios raw;
	int delay = 2000, wait = 200;
	char c;

	for (argv++; *argv; argv++)
		if (!strcmp(*argv, "-r"))
			real = 1;
		else if (!strcmp(*argv, "-d") && argv[1])
			delay = atoi(*++argv) * 1000;
		else {
			fputs("usage: top [-r] [-d secs]\n", stderr);
			return 1;
		}
	if (real) {
		char buf[2048];
		slurp("/proc/meminfo", buf, sizeof buf);
		inst = installed(meminfo(buf, "MemTotal"));
	}
	if (tcgetattr(0, &saved) == 0) {
		raw = saved;
		raw.c_lflag &= ~(ICANON | ECHO);
		raw.c_cc[VMIN] = 0;
		raw.c_cc[VTIME] = 0;
		tcsetattr(0, TCSANOW, &raw);
		atexit(done);
	}
	if ((ncpu = sysconf(_SC_NPROCESSORS_ONLN)) < 1)
		ncpu = 1;
	t0 = cputotal();
	scan();
	for (;;) {
		memcpy(old, procs, sizeof(Proc) * nprocs);
		nold = nprocs;
		if (poll(&pfd, 1, wait) > 0 && read(0, &c, 1) == 1 && c == 'q')
			return 0;
		wait = delay;
		scan();
		t1 = cputotal();
		draw(t1 - t0);
		t0 = t1;
	}
}
