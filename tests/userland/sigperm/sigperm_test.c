// SPDX-License-Identifier: MIT
//
// B2.3: who may signal whom, tried as an attacker would. Run as root: a
// child gives up root and tries to signal its root parent by kill, tkill
// and tgkill, and the parent's group; every one must be EPERM and the parent
// must still be there. Then the uses that must keep working. One
// "name ok|FAIL rc" line per check; exits 0 only when all passed. The same
// binary runs on Linux (as root), the reference.
#define _GNU_SOURCE
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

#define NOBODY 1000

static volatile sig_atomic_t got;

static void on_signal(int signo)
{
	got = signo;
}

static int attacker(pid_t parent, long parent_tid)
{
	check_rc("drop-root", setresuid(NOBODY, NOBODY, NOBODY), 0);
	check_rc("kill-root", kill(parent, SIGTERM), -EPERM);
	check_rc("kill-probe-root", kill(parent, 0), -EPERM);
	check_rc("tkill-root", syscall(SYS_tkill, parent_tid, SIGTERM), -EPERM);
	check_rc("tgkill-root", syscall(SYS_tgkill, parent, parent_tid, SIGTERM), -EPERM);
	check_rc("sigcont-same-session", kill(parent, SIGCONT), 0);
	check_rc("kill-self-probe", kill(getpid(), 0), 0);
	check_rc("tkill-self", syscall(SYS_tkill, syscall(SYS_gettid), SIGUSR1), 0);
	check_rc("own-signal-arrived", got, SIGUSR1);
	check_rc("tgkill-wrong-process", syscall(SYS_tgkill, getpid(), parent_tid, SIGUSR1), -ESRCH);
	check_rc("tkill-no-such-thread", syscall(SYS_tkill, 999999, SIGUSR1), -ESRCH);
	check_rc("tkill-bad-signal", syscall(SYS_tkill, syscall(SYS_gettid), 65), -EINVAL);
	check_rc("tgkill-zero-tgid", syscall(SYS_tgkill, 0, parent_tid, 0), -EINVAL);
	fflush(stdout);
	return check_failures;
}

/* The group form: the child leaves for its own group, so the parent's group
 * holds only root's process, and nobody in it may be reached. */
static int group_attacker(pid_t parent_group)
{
	setpgid(0, 0);
	check_rc("group-drop-root", setresuid(NOBODY, NOBODY, NOBODY), 0);
	check_rc("kill-root-group", kill(-parent_group, SIGTERM), -EPERM);
	check_rc("kill-own-group-probe", kill(0, 0), 0);
	check_rc("kill-empty-group", kill(-999999, 0), -ESRCH);
	fflush(stdout);
	return check_failures;
}

static void collect(const char *name, pid_t child)
{
	int status = -1;
	waitpid(child, &status, 0);
	check_rc(name, WIFEXITED(status) ? WEXITSTATUS(status) : -1000 - status, 0);
}

int main(void)
{
	struct sigaction sa = {.sa_handler = on_signal};
	check_start();
	sigaction(SIGUSR1, &sa, NULL);
	setpgid(0, 0);
	pid_t me = getpid();
	long tid = syscall(SYS_gettid);
	pid_t child = fork();
	if (child == 0) {
		_exit(attacker(me, tid));
	}
	collect("attacker-refused", child);
	child = fork();
	if (child == 0) {
		_exit(group_attacker(getpgid(me)));
	}
	collect("group-attacker-refused", child);
	check_rc("parent-untouched", got, 0);
	child = fork();
	if (child == 0) {
		setresuid(NOBODY, NOBODY, NOBODY);
		pause();
		_exit(0);
	}
	usleep(200000);
	check_rc("root-kills-user", kill(child, SIGKILL), 0);
	int status = 0;
	waitpid(child, &status, 0);
	check_rc("user-died-of-it", WIFSIGNALED(status) ? WTERMSIG(status) : -1, SIGKILL);
	return check_result("sigperm");
}
