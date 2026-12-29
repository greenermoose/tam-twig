/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <systemd/sd-bus.h>
#include <unistd.h>

#define LOGIN "org.freedesktop.login1"
#define MANAGER LOGIN ".Manager"
#define LOGIN_PATH "/org/freedesktop/login1"

struct watcher {
	const char *lock_command;
	int inhibitor;
	bool preparing;
	bool ask;
};

/* Returns the inhibitor, or -EINPROGRESS while a sleep is still finishing. */
static int inhibit(sd_bus *bus)
{
	sd_bus_error error = SD_BUS_ERROR_NULL;
	sd_bus_message *reply = NULL;
	int fd;
	int result = sd_bus_call_method(bus, LOGIN, LOGIN_PATH, MANAGER, "Inhibit",
		&error, &reply, "ssss", "sleep", "Tamlinux",
		"Lock the tam-pane session before sleep", "delay");
	if (result >= 0)
		result = sd_bus_message_read(reply, "h", &fd);
	if (result > 0) {
		int copy = fcntl(fd, F_DUPFD_CLOEXEC, 3);
		result = copy < 0 ? -errno : copy;
	} else if (result == 0) {
		result = -EBADMSG;
	}
	if (sd_bus_error_has_name(&error, LOGIN ".OperationInProgress"))
		result = -EINPROGRESS;
	sd_bus_error_free(&error);
	sd_bus_message_unref(reply);
	return result;
}

static int prepare(sd_bus_message *message, void *userdata, sd_bus_error *error)
{
	(void)error;
	struct watcher *watch = userdata;
	int sleeping;
	int result = sd_bus_message_read(message, "b", &sleeping);
	if (result <= 0)
		return result < 0 ? result : -EBADMSG;
	watch->preparing = sleeping;
	watch->ask = !sleeping;
	return 0;
}

static bool lock_session(const char *command)
{
	pid_t pid = fork();
	if (pid < 0)
		return false;
	if (pid == 0) {
		execlp(command, command, (char *)NULL);
		_exit(127);
	}
	int status;
	pid_t waited;
	do {
		waited = waitpid(pid, &status, 0);
	} while (waited < 0 && errno == EINTR);
	return waited == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

int main(int argc, char **argv)
{
	if (argc != 2 || argv[1][0] == '\0' || (argv[1][0] != '/' && strchr(argv[1], '/'))) {
		fprintf(stderr, "Usage: tam-sleep-watch LOCK-COMMAND\n"
			"LOCK-COMMAND is a name to find on PATH, or an absolute path.\n");
		return 2;
	}
	struct watcher watch = { .lock_command = argv[1], .inhibitor = -1, .ask = true };
	sd_bus *bus = NULL;
	int result = sd_bus_open_system(&bus);
	if (result >= 0)
		result = sd_bus_match_signal(bus, NULL, LOGIN, LOGIN_PATH,
			MANAGER, "PrepareForSleep", prepare, &watch);
	while (result >= 0) {
		if (watch.preparing && watch.inhibitor >= 0) {
			if (!lock_session(watch.lock_command))
				fprintf(stderr, "tam-sleep-watch: could not confirm the lock before sleep\n");
			close(watch.inhibitor);
			watch.inhibitor = -1;
		} else if (watch.ask && watch.inhibitor < 0) {
			/* elogind announces the wake before its sleep process has
			 * exited, and refuses new inhibitors until then. It repeats
			 * the signal as it starts accepting them: ask again then. */
			watch.ask = false;
			result = inhibit(bus);
			if (result >= 0)
				watch.inhibitor = result;
			else if (result != -EINPROGRESS)
				break;
		}
		result = sd_bus_process(bus, NULL);
		if (result == 0)
			result = sd_bus_wait(bus, UINT64_MAX);
	}
	fprintf(stderr, "tam-sleep-watch: %s\n", strerror(-result));
	if (watch.inhibitor >= 0)
		close(watch.inhibitor);
	sd_bus_unref(bus);
	return 1;
}
