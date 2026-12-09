/*
 * hero-autorun: the drop zone's /private/var/herolte/autorun when the
 * on-device IPA installer is included.
 *
 * It starts a small supervisor in the background, which keeps hero-installer
 * alive (a root daemon on 127.0.0.1:8081), and then becomes hero-run, which
 * does all the boot-time work: audio and Metal plug-ins, LaunchServices
 * repair, dropped apps, the test program.  If the installer cannot start, the
 * boot is unchanged: the supervisor reports it and hero-run still runs.
 *
 * The kernel installs a new drop package in the background while launchd is
 * already running, so launchd can execute this wrapper before every file of
 * the package has been written.  hero-run is written before autorun (see
 * tools/build-drop.py), but the first boot after an interrupted write can
 * still see it missing: wait for it instead of failing the whole boot.
 *
 * Diagnostics: every message goes to /dev/console (the persistent kernel
 * ring that tools/herolte-log-pull.py reads from TWRP).  The installer's
 * stdout/stderr is NOT sent to /dev/null: dyld writes "Library not loaded:
 * ..." there, and the supervisor logs the exit status or the signal that
 * ended each attempt.  That is the difference between a silent exit and a
 * diagnosable one.
 *
 * Build (in CI, with the iPhoneOS SDK):
 *   xcrun --sdk iphoneos clang -arch arm64 -miphoneos-version-min=16.0 \
 *     -isysroot "$(xcrun --sdk iphoneos --show-sdk-path)" -O2 -Wall \
 *     -o hero-autorun installer/hero-autorun.c
 *   codesign -s - -f --entitlements gpu/eagl/test/hero-run.entitlements hero-autorun
 */

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define DROP_DIR "/private/var/herolte/"
#define MAX_STARTS 20

static int
console_open(void)
{
	return open("/dev/console", O_WRONLY | O_APPEND);
}

static void
report(const char *fmt, ...)
{
	va_list ap;
	int fd = console_open();
	if (fd < 0)
		return;
	dprintf(fd, "hero-autorun: ");
	va_start(ap, fmt);
	vdprintf(fd, fmt, ap);
	va_end(ap);
	dprintf(fd, "\n");
	close(fd);
}

/* Run the installer once; never returns in the child. */
static pid_t
start_installer(void)
{
	pid_t pid = fork();
	if (pid != 0)
		return pid;

	setsid();

	/* /dev/null on stdin so it can never block on a tty; stdout and stderr
	 * stay on the console so dyld and the installer are both visible. */
	int nullfd = open("/dev/null", O_RDONLY);
	if (nullfd >= 0) {
		dup2(nullfd, STDIN_FILENO);
		if (nullfd > STDERR_FILENO)
			close(nullfd);
	}
	int confd = console_open();
	if (confd >= 0) {
		dup2(confd, STDOUT_FILENO);
		dup2(confd, STDERR_FILENO);
		if (confd > STDERR_FILENO)
			close(confd);
	}

	execl(DROP_DIR "hero-installer", DROP_DIR "hero-installer", (char *)NULL);
	report("cannot run hero-installer: %s", strerror(errno));
	_exit(127);
}

static void
supervise(void)
{
	for (int attempt = 1; attempt <= MAX_STARTS; attempt++) {
		pid_t pid = start_installer();
		if (pid < 0) {
			report("fork: %s", strerror(errno));
			sleep(2);
			continue;
		}
		report("hero-installer started as pid %d (start %d/%d)", (int)pid, attempt, MAX_STARTS);

		int status = 0;
		if (waitpid(pid, &status, 0) < 0) {
			report("waitpid %d: %s", (int)pid, strerror(errno));
			sleep(2);
			continue;
		}
		if (WIFEXITED(status))
			report("hero-installer exited with status %d; restarting in 2 s",
			    WEXITSTATUS(status));
		else if (WIFSIGNALED(status))
			report("hero-installer killed by signal %d; restarting in 2 s",
			    WTERMSIG(status));
		sleep(2);
	}
	report("hero-installer gave up after %d starts", MAX_STARTS);
}

int
main(void)
{
	report("starting (pid %d)", (int)getpid());

	pid_t pid = fork();
	if (pid == 0) {
		setsid();
		supervise();
		_exit(0);
	}
	if (pid < 0)
		report("fork supervisor: %s", strerror(errno));
	else
		report("installer supervisor pid %d", (int)pid);

	/* Give the listener a moment to bind before Safari is usable; hero-run
	 * takes minutes anyway, so this costs nothing. */
	sleep(1);
	for (int i = 0; i < 120; i++) {
		execl(DROP_DIR "hero-run", DROP_DIR "hero-run", (char *)NULL);
		if (errno != ENOENT && errno != EACCES && errno != ETXTBSY) {
			report("cannot run hero-run: %s", strerror(errno));
			break;
		}
		if (i % 10 == 0)
			report("waiting for hero-run (%ds, %s)", i, strerror(errno));
		sleep(1);
	}
	return 127;
}
