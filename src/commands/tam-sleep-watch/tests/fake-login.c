/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Plays elogind's suspend sequence to tam-sleep-watch on a private bus:
 *   hold granted, sleep announced, lock run, hold released, wake announced
 *   too early, hold refused, wake announced again, hold granted.
 * Usage: fake-login WATCHER LOCK-COMMAND MARKER */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <systemd/sd-bus.h>
#include <unistd.h>

#define LOGIN "org.freedesktop.login1"
#define MANAGER LOGIN ".Manager"
#define LOGIN_PATH "/org/freedesktop/login1"

static int hold = -1;
static int requests;
static bool sleeping, finished;

static int announce(sd_bus *bus, int active)
{
	return sd_bus_emit_signal(bus, LOGIN_PATH, MANAGER, "PrepareForSleep", "b", active);
}

static int inhibit(sd_bus_message *message, void *userdata, sd_bus_error *error)
{
	(void)userdata;
	sd_bus *bus = sd_bus_message_get_bus(message);
	requests++;
	if (sleeping) {
		int result = sd_bus_reply_method_errorf(message, LOGIN ".OperationInProgress", "busy");
		sleeping = false;
		return result < 0 ? result : announce(bus, 0);
	}
	int ends[2];
	if (pipe2(ends, O_CLOEXEC) < 0)
		return sd_bus_error_set_errno(error, errno);
	int result = sd_bus_reply_method_return(message, "h", ends[1]);
	close(ends[1]);
	if (requests == 1) {
		hold = ends[0];
		return result < 0 ? result : announce(bus, 1);
	}
	close(ends[0]);
	finished = true;
	return result;
}

static const sd_bus_vtable vtable[] = {
	SD_BUS_VTABLE_START(0),
	SD_BUS_METHOD("Inhibit", "ssss", "h", inhibit, SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_SIGNAL("PrepareForSleep", "b", 0),
	SD_BUS_VTABLE_END
};

static int fail(const char *why)
{
	fprintf(stderr, "fake-login: %s (requests=%d)\n", why, requests);
	return 1;
}

int main(int argc, char **argv)
{
	sd_bus *bus = NULL;
	if (argc != 4)
		return 2;
	alarm(20); /* bounds a hang */
	if (sd_bus_open_system(&bus) < 0 ||
	    sd_bus_add_object_vtable(bus, NULL, LOGIN_PATH, MANAGER, vtable, NULL) < 0 ||
	    sd_bus_request_name(bus, LOGIN, 0) < 0)
		return fail("cannot own the login name");
	pid_t watcher = fork();
	if (watcher == 0) {
		execl(argv[1], argv[1], argv[2], (char *)NULL);
		_exit(127);
	}
	int status = 0;
	while (!finished) {
		int result = sd_bus_process(bus, NULL);
		if (result < 0)
			return fail(strerror(-result));
		if (result > 0)
			continue;
		if (waitpid(watcher, &status, WNOHANG) == watcher)
			return fail("the watcher exited");
		if (hold >= 0) {
			struct pollfd released = { .fd = hold };
			if (poll(&released, 1, 0) > 0) {
				close(hold);
				hold = -1;
				if (access(argv[3], F_OK) < 0)
					return fail("released the hold before locking");
				sleeping = true;
				if (announce(bus, 0) < 0)
					return fail("cannot announce the wake");
				continue;
			}
		}
		sd_bus_wait(bus, 20000);
	}
	sd_bus_flush(bus);
	bool alive = waitpid(watcher, &status, WNOHANG) == 0;
	kill(watcher, SIGTERM);
	if (!alive)
		return fail("the watcher exited");
	if (requests != 3)
		return fail("expected three requests");
	waitpid(watcher, &status, 0);
	sd_bus_flush_close_unref(bus);
	return 0;
}
