#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <regex.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int
cmdline(int pid, int full, char *buf, int n)
{
	char path[64];
	int fd, len, i;

	snprintf(path, sizeof path, "/proc/%d/%s", pid, full ? "cmdline" : "comm");
	if ((fd = open(path, O_RDONLY)) < 0)
		return -1;
	len = read(fd, buf, n - 1);
	close(fd);
	if (len <= 0)
		return -1;
	for (i = 0; i < len; i++)
		if (buf[i] == 0 || buf[i] == '\n')
			buf[i] = ' ';
	while (len > 0 && buf[len - 1] == ' ')
		len--;
	buf[len] = 0;
	return 0;
}

static int
signum(char *s)
{
	static struct { char *name; int sig; } tab[] = {
		{ "HUP", SIGHUP }, { "INT", SIGINT }, { "QUIT", SIGQUIT },
		{ "KILL", SIGKILL }, { "USR1", SIGUSR1 }, { "USR2", SIGUSR2 },
		{ "TERM", SIGTERM }, { "CONT", SIGCONT }, { "STOP", SIGSTOP },
	};
	unsigned i;

	if (isdigit((unsigned char)*s))
		return atoi(s);
	if (!strncmp(s, "SIG", 3))
		s += 3;
	for (i = 0; i < sizeof tab / sizeof *tab; i++)
		if (!strcmp(s, tab[i].name))
			return tab[i].sig;
	return -1;
}

int
main(int argc, char *argv[])
{
	char *me, buf[4096];
	int kill_, full = 0, list = 0, sig = SIGTERM, found = 0, pid, self;
	struct dirent *d;
	regex_t re;
	DIR *dir;

	me = (me = strrchr(argv[0], '/')) ? me + 1 : argv[0];
	kill_ = !strcmp(me, "pkill");
	for (argc--, argv++; argc > 1 && argv[0][0] == '-'; argc--, argv++) {
		if (!strcmp(argv[0], "-f"))
			full = 1;
		else if (!strcmp(argv[0], "-l"))
			list = 1;
		else if (kill_ && (sig = signum(argv[0] + 1)) < 0) {
			fprintf(stderr, "%s: bad signal %s\n", me, argv[0]);
			return 2;
		}
	}
	if (argc != 1) {
		fprintf(stderr, "usage: %s [-f] [-l] %spattern\n", me, kill_ ? "[-signal] " : "");
		return 2;
	}
	if (regcomp(&re, argv[0], REG_EXTENDED | REG_NOSUB)) {
		fprintf(stderr, "%s: bad pattern\n", me);
		return 2;
	}
	if (!(dir = opendir("/proc")))
		return 3;
	self = getpid();
	while ((d = readdir(dir))) {
		if (!isdigit((unsigned char)d->d_name[0]))
			continue;
		pid = atoi(d->d_name);
		if (pid == self || cmdline(pid, full, buf, sizeof buf) < 0)
			continue;
		if (regexec(&re, buf, 0, 0, 0))
			continue;
		found = 1;
		if (kill_ && kill(pid, sig) < 0)
			fprintf(stderr, "%s: %d: no permission\n", me, pid);
		else if (!kill_ && list)
			printf("%d %s\n", pid, buf);
		else if (!kill_)
			printf("%d\n", pid);
	}
	closedir(dir);
	return !found;
}
