#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/reboot.h>
#include <sys/wait.h>

char cmd[64][256];
pid_t pid[64];
sigset_t all;

pid_t
run(char *s)
{
	char buf[300];
	pid_t p;

	if ((p = fork()))
		return p;
	sigprocmask(SIG_UNBLOCK, &all, 0);
	setsid();
	sprintf(buf, "exec %s", s);
	execl("/bin/sh", "sh", "-c", buf, (char *)0);
	_exit(1);
}

int
main(void)
{
	int i, n, sig;
	FILE *f;
	pid_t p;

	if (getpid() != 1)
		return 1;
	sigfillset(&all);
	sigprocmask(SIG_BLOCK, &all, 0);
	reboot(RB_DISABLE_CAD);
	waitpid(run("/bin/archikopo-boot"), 0, 0);
	f = fopen("/etc/archikopo.conf", "r");
	for (n = 0; f && n < 64 && fgets(cmd[n], 256, f); n++) {
		cmd[n][strcspn(cmd[n], "\n")] = 0;
		pid[n] = run(cmd[n] + (cmd[n][0] == '+'));
	}
	if (f)
		fclose(f);
	for (;;) {
		sigwait(&all, &sig);
		if (sig == SIGUSR1 || sig == SIGUSR2 || sig == SIGINT)
			break;
		while ((p = waitpid(-1, 0, WNOHANG)) > 0)
			for (i = 0; i < n; i++)
				if (pid[i] == p && cmd[i][0] == '+')
					pid[i] = run(cmd[i] + 1);
	}
	kill(-1, SIGTERM);
	kill(-1, SIGHUP);
	for (i = 0; i < 100 && waitpid(-1, 0, WNOHANG) >= 0; i++)
		usleep(10000);
	kill(-1, SIGKILL);
	waitpid(run("/bin/archikopo-down"), 0, 0);
	sync();
	reboot(sig == SIGUSR1 ? RB_POWER_OFF : RB_AUTOBOOT);
}
