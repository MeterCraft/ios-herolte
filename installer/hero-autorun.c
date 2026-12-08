/*
 * hero-autorun: the drop zone's /private/var/herolte/autorun when the
 * on-device IPA installer is included.
 *
 * It starts hero-installer in the background (a root daemon on
 * 127.0.0.1:8081) and then becomes hero-run, which does all the boot-time
 * work: audio and Metal plug-ins, LaunchServices repair, dropped apps, the
 * test program.  If the installer cannot start, the boot is unchanged: the
 * child simply exits and hero-run still runs.
 *
 * The kernel installs a new drop package in the background while launchd is
 * already running, so launchd can execute this wrapper before every file of
 * the package has been written.  hero-run is written before autorun (see
 * tools/build-drop.py), but the first boot after an interrupted write can
 * still see it missing: wait for it instead of failing the whole boot.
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
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#define DROP_DIR "/private/var/herolte/"

static void
console(const char *what)
{
	int fd = open("/dev/console", O_WRONLY | O_APPEND);
	if (fd >= 0) {
		dprintf(fd, "hero-autorun: %s (%s)\n", what, strerror(errno));
		close(fd);
	}
}

int
main(void)
{
	pid_t pid = fork();
	if (pid == 0) {
		setsid();
		int fd = open("/dev/null", O_RDWR);
		if (fd >= 0) {
			dup2(fd, STDIN_FILENO);
			dup2(fd, STDOUT_FILENO);
			dup2(fd, STDERR_FILENO);
			if (fd > STDERR_FILENO)
				close(fd);
		}
		execl(DROP_DIR "hero-installer", DROP_DIR "hero-installer", (char *)NULL);
		_exit(127);
	}
	/* Give the listener a moment to bind before Safari is usable; hero-run
	 * takes minutes anyway, so this costs nothing. */
	sleep(1);
	for (int i = 0; i < 120; i++) {
		execl(DROP_DIR "hero-run", DROP_DIR "hero-run", (char *)NULL);
		if (errno != ENOENT && errno != EACCES && errno != ETXTBSY) {
			console("cannot run hero-run");
			break;
		}
		if (i == 0 || i == 119)
			console("waiting for hero-run");
		sleep(1);
	}
	return 127;
}
