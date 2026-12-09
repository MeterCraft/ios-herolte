/*
 * hero-installer: the on-device IPA installer of the HEROLTE port.
 *
 * It is a small root daemon started at boot by hero-autorun (see that file).
 * It listens on 127.0.0.1:8081 only, so the page is reached from Safari on
 * the phone itself, not from the network.  Pick an .ipa in the form; the
 * daemon:
 *
 *   1. saves the upload under /private/var/herolte/inbox/,
 *   2. reads the ZIP itself (deflate through zlib; no unzip binary on iOS),
 *   3. finds Payload/NAME.app and checks every Mach-O is plain arm64 and not
 *      FairPlay-encrypted (the same checks tools/herolte-drop.py makes),
 *   4. moves the bundle to /Applications/NAME.app with a .herolte-app marker,
 *   5. registers it with LaunchServices (LSRegisterURL as root, then
 *      registerApplication: in a mobile child, as hero-run does), and
 *   6. if registration fails, leaves lsdb3.gone so the next boot rebuilds
 *      the LaunchServices database.
 *
 * This is deliberately not TrollStore: there is no AMFI bypass here, no
 * CoreTrust exploit and no per-app signing.  The port already runs with
 * cs_enforcement_disable=1 and installs bundles by copying them, exactly like
 * hero-run's drop-zone path.  Apps must be open-source/self-built plain arm64
 * (no arm64e-only apps, no App Store FairPlay binaries).
 *
 * Build (in CI, with the iPhoneOS SDK):
 *   xcrun --sdk iphoneos clang -arch arm64 -miphoneos-version-min=16.0 \
 *     -isysroot "$(xcrun --sdk iphoneos --show-sdk-path)" -O2 -Wall \
 *     -o hero-installer installer/hero-installer.c \
 *     -framework Foundation -framework CoreFoundation -lz
 *   codesign -s - -f --entitlements gpu/eagl/test/hero-run.entitlements hero-installer
 */

#include <CoreFoundation/CoreFoundation.h>
#include <arpa/inet.h>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <zlib.h>

#define DROP_DIR  "/private/var/herolte/"
#define INBOX     DROP_DIR "inbox/"
#define LOG_FILE  DROP_DIR "installer.log"
#define PORT      8081
#define MAX_UPLOAD (256u * 1024u * 1024u)
#define MAX_EXTRACT (1024ull * 1024ull * 1024ull)
#define MAX_PATH  1024

static FILE *log_file;
static int console_fd = -1;

/* The log file lives on the iOS volume, which TWRP cannot read.  Mirror every
 * line to /dev/console as well: that is the persistent kernel ring
 * (tools/herolte-log-pull.py), so a failed start is visible without booting
 * iOS twice. */
static void
logmsg(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	if (log_file) {
		va_list ap2;
		va_copy(ap2, ap);
		vfprintf(log_file, fmt, ap2);
		fputc('\n', log_file);
		fflush(log_file);
		va_end(ap2);
	}
	if (console_fd >= 0) {
		dprintf(console_fd, "hero-installer: ");
		vdprintf(console_fd, fmt, ap);
		dprintf(console_fd, "\n");
	}
	va_end(ap);
}

static int
write_all(int fd, const void *buf, size_t len)
{
	const char *p = buf;
	while (len) {
		ssize_t n = write(fd, p, len);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		p += n;
		len -= (size_t)n;
	}
	return 0;
}

static int
mkdir_p(const char *path)
{
	char tmp[MAX_PATH];
	size_t len = strlen(path);
	if (len >= sizeof(tmp))
		return -1;
	memcpy(tmp, path, len + 1);
	for (char *p = tmp + 1; *p; p++) {
		if (*p == '/') {
			*p = 0;
			if (mkdir(tmp, 0755) != 0 && errno != EEXIST)
				return -1;
			*p = '/';
		}
	}
	if (mkdir(tmp, 0755) != 0 && errno != EEXIST)
		return -1;
	return 0;
}

static int
rm_rf(const char *path)
{
	struct stat st;
	if (lstat(path, &st) != 0)
		return errno == ENOENT ? 0 : -1;
	if (!S_ISDIR(st.st_mode))
		return unlink(path);
	DIR *d = opendir(path);
	struct dirent *e;
	while (d && (e = readdir(d))) {
		char child[MAX_PATH];
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		snprintf(child, sizeof(child), "%s/%s", path, e->d_name);
		rm_rf(child);
	}
	if (d)
		closedir(d);
	return rmdir(path);
}

static int
copy_file(const char *from, const char *to, mode_t mode)
{
	int in = open(from, O_RDONLY);
	if (in < 0)
		return -1;
	int out = open(to, O_WRONLY | O_CREAT | O_TRUNC, mode);
	if (out < 0) {
		close(in);
		return -1;
	}
	char buf[65536];
	ssize_t n;
	while ((n = read(in, buf, sizeof(buf))) > 0) {
		if (write_all(out, buf, (size_t)n) != 0) {
			close(in);
			close(out);
			return -1;
		}
	}
	int bad = n < 0;
	close(in);
	close(out);
	if (bad)
		unlink(to);
	return bad ? -1 : 0;
}

static int
copy_tree(const char *from, const char *to)
{
	struct stat st;
	if (lstat(from, &st) != 0)
		return -1;
	if (S_ISLNK(st.st_mode)) {
		char target[MAX_PATH];
		ssize_t n = readlink(from, target, sizeof(target) - 1);
		if (n < 0)
			return -1;
		target[n] = 0;
		unlink(to);
		return symlink(target, to);
	}
	if (S_ISDIR(st.st_mode)) {
		if (mkdir_p(to) != 0)
			return -1;
		DIR *d = opendir(from);
		struct dirent *e;
		while (d && (e = readdir(d))) {
			char a[MAX_PATH], b[MAX_PATH];
			if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
				continue;
			snprintf(a, sizeof(a), "%s/%s", from, e->d_name);
			snprintf(b, sizeof(b), "%s/%s", to, e->d_name);
			if (copy_tree(a, b) != 0) {
				if (d)
					closedir(d);
				return -1;
			}
		}
		if (d)
			closedir(d);
		return 0;
	}
	return copy_file(from, to, st.st_mode & 0777);
}

/* ---- Mach-O checks (the same policy as tools/herolte_drop_lib.py) ---- */

static uint32_t
le32(const unsigned char *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint32_t
be32(const unsigned char *p)
{
	return (uint32_t)p[3] | (uint32_t)p[2] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[0] << 24;
}

static int
macho_slice_ok(const char *path, unsigned char *data, size_t size, uint32_t off)
{
	if (off + 32 > size)
		return 0;
	const unsigned char *p = data + off;
	uint32_t magic = le32(p);
	uint32_t ncmds, sizeofcmds;
	size_t hdr;
	if (magic == 0xfeedfacf) {
		hdr = 32;
		ncmds = le32(p + 16);
		sizeofcmds = le32(p + 20);
	} else if (magic == 0xfeedface) {
		hdr = 28;
		ncmds = le32(p + 16);
		sizeofcmds = le32(p + 20);
	} else {
		return 0;
	}
	uint32_t cputype = le32(p + 4);
	uint32_t cpusub = le32(p + 8) & 0xffffff;
	if (cputype != 0x0100000c || cpusub == 2)          /* not plain arm64 */
		return 0;
	if (hdr + sizeofcmds > size - off)
		sizeofcmds = (uint32_t)(size - off - hdr);
	size_t at = hdr;
	for (uint32_t i = 0; i < ncmds && at + 8 <= hdr + sizeofcmds; i++) {
		uint32_t cmd = le32(p + at), cmdsize = le32(p + at + 4);
		if (!cmdsize || at + cmdsize > hdr + sizeofcmds)
			break;
		if ((cmd == 0x21 || cmd == 0x2c) && at + 20 <= hdr + sizeofcmds) {
			if (le32(p + at + 16) != 0)                 /* cryptid: FairPlay */
				return 0;
		}
		at += cmdsize;
	}
	(void)path;
	return 1;
}

/* 1: a usable plain-arm64 Mach-O; 0: not Mach-O; -1: Mach-O that cannot run here. */
static int
macho_check(const char *path)
{
	int fd = open(path, O_RDONLY);
	if (fd < 0)
		return 0;
	unsigned char *data = malloc(1024 * 1024);
	if (!data) {
		close(fd);
		return 0;
	}
	ssize_t n = read(fd, data, 1024 * 1024);
	close(fd);
	if (n < 8) {
		free(data);
		return 0;
	}
	uint32_t magic = le32(data);
	uint32_t fat_magic = be32(data);           /* the fat header is big-endian */
	int result = 0;
	if (fat_magic == 0xcafebabe || fat_magic == 0xcafebabf) {
		uint32_t count = be32(data + 4);
		size_t wide = fat_magic == 0xcafebabf;
		size_t entry = wide ? 32 : 20;
		result = -1;
		for (uint32_t i = 0; i < count && i < 32; i++) {
			size_t at = 8 + i * entry;
			if (at + entry > (size_t)n)
				break;
			uint32_t ct = be32(data + at);
			uint32_t st = be32(data + at + 4) & 0xffffff;
			uint64_t off = wide ? ((uint64_t)be32(data + at + 8) << 32 | be32(data + at + 12))
			                    : be32(data + at + 8);
			if (ct != 0x0100000c || st == 2)
				continue;
			if (off + 32 <= (uint64_t)n && macho_slice_ok(path, data, (size_t)n, (uint32_t)off)) {
				result = 1;
				break;
			}
		}
	} else if (magic == 0xfeedfacf || magic == 0xfeedface) {
		result = macho_slice_ok(path, data, (size_t)n, 0) ? 1 : -1;
	}
	free(data);
	return result;
}

static int
walk_machos(const char *path, int *seen, int *bad)
{
	struct stat st;
	if (lstat(path, &st) != 0)
		return 0;
	if (S_ISLNK(st.st_mode))
		return 0;
	if (S_ISDIR(st.st_mode)) {
		DIR *d = opendir(path);
		struct dirent *e;
		while (d && (e = readdir(d))) {
			char child[MAX_PATH];
			if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
				continue;
			snprintf(child, sizeof(child), "%s/%s", path, e->d_name);
			walk_machos(child, seen, bad);
		}
		if (d)
			closedir(d);
		return 0;
	}
	if (!S_ISREG(st.st_mode) || st.st_size < 8)
		return 0;
	int r = macho_check(path);
	if (r > 0)
		(*seen)++;
	else if (r < 0) {
		(*bad)++;
		logmsg("installer: cannot run %s (not plain arm64 or FairPlay-encrypted)", path);
	}
	return 1;
}

static int
bundle_ok(const char *app)
{
	char plist[MAX_PATH];
	snprintf(plist, sizeof(plist), "%s/Info.plist", app);
	if (access(plist, R_OK) != 0) {
		logmsg("installer: %s has no Info.plist", app);
		return 0;
	}
	CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)app, strlen(app), true);
	CFBundleRef bundle = url ? CFBundleCreate(NULL, url) : NULL;
	int ok = 0;
	if (bundle) {
		CFStringRef ident = CFBundleGetIdentifier(bundle);
		CFURLRef exe = CFBundleCopyExecutableURL(bundle);
		if (ident && exe) {
			ok = 1;
		} else {
			logmsg("installer: %s: no CFBundleIdentifier or CFBundleExecutable", app);
		}
		if (exe)
			CFRelease(exe);
		CFRelease(bundle);
	} else {
		logmsg("installer: %s: CFBundleCreate failed", app);
	}
	if (url)
		CFRelease(url);
	if (!ok)
		return 0;
	int seen = 0, bad = 0;
	walk_machos(app, &seen, &bad);
	if (!seen || bad) {
		logmsg("installer: %s: %d plain arm64 Mach-O, %d that cannot run", app, seen, bad);
		return 0;
	}
	return 1;
}

/* ---- ZIP reader (deflate through zlib; no external unzip) ---- */

static int
zip_entry_data(const unsigned char *zip, size_t size, uint32_t local_off, uint32_t comp_size,
    uint32_t uncomp_size, uint16_t method, const char *dest)
{
	if ((uint64_t)local_off + 30 > size)
		return -1;
	const unsigned char *lh = zip + local_off;
	if (le32(lh) != 0x04034b50)
		return -1;
	uint16_t name_len = (uint16_t)(lh[26] | lh[27] << 8);
	uint16_t extra_len = (uint16_t)(lh[28] | lh[29] << 8);
	uint64_t data_off = (uint64_t)local_off + 30 + name_len + extra_len;
	if (data_off + comp_size > size)
		return -1;
	const unsigned char *src = zip + data_off;
	if (method == 0) {
		if (comp_size != uncomp_size)
			return -1;
		int fd = open(dest, O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (fd < 0)
			return -1;
		int r = write_all(fd, src, comp_size);
		close(fd);
		return r;
	}
	if (method != 8)
		return -1;
	int fd = open(dest, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0)
		return -1;
	z_stream z;
	memset(&z, 0, sizeof(z));
	if (inflateInit2(&z, -MAX_WBITS) != Z_OK) {
		close(fd);
		return -1;
	}
	z.next_in = (Bytef *)src;
	z.avail_in = comp_size;
	unsigned char out[65536];
	uint64_t total = 0;
	int r = 0;
	for (;;) {
		z.next_out = out;
		z.avail_out = sizeof(out);
		int zr = inflate(&z, Z_NO_FLUSH);
		size_t have = sizeof(out) - z.avail_out;
		if (have && write_all(fd, out, have) != 0) {
			r = -1;
			break;
		}
		total += have;
		if (total > uncomp_size || total > MAX_EXTRACT) {
			r = -1;
			break;
		}
		if (zr == Z_STREAM_END)
			break;
		if (zr != Z_OK) {
			r = -1;
			break;
		}
		if (z.avail_in == 0 && have == 0)
			break;
	}
	inflateEnd(&z);
	close(fd);
	if (r == 0 && total != uncomp_size) {
		logmsg("installer: %s: inflated %llu of %u bytes", dest, (unsigned long long)total, uncomp_size);
		r = -1;
	}
	if (r != 0)
		unlink(dest);
	return r;
}

static int
safe_zip_name(const char *name)
{
	if (!name[0] || name[0] == '/')
		return 0;
	const char *p = name;
	while (*p) {
		const char *slash = strchr(p, '/');
		size_t n = slash ? (size_t)(slash - p) : strlen(p);
		if (n == 2 && p[0] == '.' && p[1] == '.')
			return 0;
		if (!slash)
			break;
		p = slash + 1;
	}
	if (strstr(name, "\\") || strstr(name, "__MACOSX/"))
		return 0;
	return 1;
}

static int
zip_extract(const char *zip_path, const char *dest_root)
{
	int fd = open(zip_path, O_RDONLY);
	if (fd < 0)
		return -1;
	struct stat st;
	if (fstat(fd, &st) != 0 || st.st_size < 22) {
		close(fd);
		return -1;
	}
	size_t size = (size_t)st.st_size;
	unsigned char *zip = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
	close(fd);
	if (zip == MAP_FAILED)
		return -1;
	size_t tail = size > 65557 ? size - 65557 : 0;
	size_t eocd = (size_t)-1;
	for (size_t i = size - 22 + 1; i-- > tail; ) {
		if (le32(zip + i) == 0x06054b50) {
			eocd = i;
			break;
		}
	}
	if (eocd == (size_t)-1) {
		logmsg("installer: %s: no end-of-central-directory", zip_path);
		munmap(zip, size);
		return -1;
	}
	uint16_t entries = (uint16_t)(zip[eocd + 10] | zip[eocd + 11] << 8);
	uint32_t cd_size = le32(zip + eocd + 12);
	uint32_t cd_off = le32(zip + eocd + 16);
	if (entries == 0xffff || cd_off == 0xffffffff || (uint64_t)cd_off + cd_size > size) {
		logmsg("installer: %s: ZIP64 or damaged (not supported)", zip_path);
		munmap(zip, size);
		return -1;
	}
	size_t at = cd_off;
	int files = 0;
	uint64_t total = 0;
	for (uint16_t i = 0; i < entries; i++) {
		if (at + 46 > size || le32(zip + at) != 0x02014b50)
			break;
		const unsigned char *c = zip + at;
		uint16_t flags = (uint16_t)(c[8] | c[9] << 8);
		uint16_t method = (uint16_t)(c[10] | c[11] << 8);
		uint32_t comp = le32(c + 20), uncomp = le32(c + 24);
		uint16_t nlen = (uint16_t)(c[28] | c[29] << 8);
		uint16_t elen = (uint16_t)(c[30] | c[31] << 8);
		uint16_t clen = (uint16_t)(c[32] | c[33] << 8);
		uint32_t ext = le32(c + 38);
		uint32_t local = le32(c + 42);
		if (at + 46 + nlen + elen + clen > size)
			break;
		char name[MAX_PATH];
		if (nlen >= sizeof(name))
			goto next;
		memcpy(name, c + 46, nlen);
		name[nlen] = 0;
		if (name[nlen ? nlen - 1 : 0] == '/') {
			/* directory */
			if (safe_zip_name(name)) {
				char path[MAX_PATH];
				snprintf(path, sizeof(path), "%s/%s", dest_root, name);
				mkdir_p(path);
			}
			goto next;
		}
		if (!safe_zip_name(name) || strstr(name, ".DS_Store"))
			goto next;
		if (flags & 1) {
			logmsg("installer: %s: encrypted ZIP entry %s", zip_path, name);
			munmap(zip, size);
			return -1;
		}
		char path[MAX_PATH];
		snprintf(path, sizeof(path), "%s/%s", dest_root, name);
		char *slash = strrchr(path, '/');
		if (slash) {
			*slash = 0;
			if (mkdir_p(path) != 0) {
				munmap(zip, size);
				return -1;
			}
			*slash = '/';
		}
		mode_t mode = (mode_t)((ext >> 16) & 0777);
		if (!mode)
			mode = 0644;
		if ((ext >> 16 & 0170000) == 0120000) {
			/* symlink: the data is the target */
			if (comp > 4095) {
				munmap(zip, size);
				return -1;
			}
			const unsigned char *lh = zip + local;
			if (local + 30 > size || le32(lh) != 0x04034b50)
				goto next;
			uint16_t ln = (uint16_t)(lh[26] | lh[27] << 8), le = (uint16_t)(lh[28] | lh[29] << 8);
			uint64_t off = (uint64_t)local + 30 + ln + le;
			if (off + comp > size)
				goto next;
			char target[4096];
			memcpy(target, zip + off, comp);
			target[comp] = 0;
			unlink(path);
			symlink(target, path);
		} else {
			if (zip_entry_data(zip, size, local, comp, uncomp, method, path) != 0) {
				logmsg("installer: %s: cannot extract %s", zip_path, name);
				munmap(zip, size);
				return -1;
			}
			chmod(path, mode);
		}
		total += uncomp;
		if (total > MAX_EXTRACT) {
			logmsg("installer: %s: more than 1 GiB uncompressed", zip_path);
			munmap(zip, size);
			return -1;
		}
		files++;
next:
		at += 46 + nlen + elen + clen;
	}
	munmap(zip, size);
	if (!files) {
		logmsg("installer: %s: no files extracted", zip_path);
		return -1;
	}
	logmsg("installer: %s: %d files, %llu bytes", zip_path, files, (unsigned long long)total);
	return 0;
}

/* ---- LaunchServices ---- */

static id
nsstring(const char *s)
{
	return ((id (*)(id, SEL, const char *))objc_msgSend)((id)objc_getClass("NSString"),
	    sel_registerName("stringWithUTF8String:"), s);
}

static id
nsurl(const char *path)
{
	return ((id (*)(id, SEL, id, void *))objc_msgSend)((id)objc_getClass("NSURL"),
	    sel_registerName("fileURLWithPath:"), nsstring(path), NULL);
}

static int
register_app(const char *path)
{
	dlopen("/System/Library/Frameworks/CoreServices.framework/CoreServices", RTLD_NOW);
	int (*lsregister)(id, unsigned char) = (int (*)(id, unsigned char))dlsym(RTLD_DEFAULT, "LSRegisterURL");
	int status = lsregister ? lsregister(nsurl(path), 1) : -1;
	logmsg("installer: %s: LSRegisterURL %d", path, status);

	pid_t pid = fork();
	if (pid == 0) {
		alarm(120);
		setgid(501);
		setuid(501);
		int ok = 0;
		id workspace = objc_getClass("LSApplicationWorkspace") ?
		    ((id (*)(id, SEL))objc_msgSend)((id)objc_getClass("LSApplicationWorkspace"),
		    sel_registerName("defaultWorkspace")) : nil;
		SEL reg = sel_registerName("registerApplication:");
		if (workspace && ((BOOL (*)(id, SEL, SEL))objc_msgSend)(workspace,
		    sel_registerName("respondsToSelector:"), reg))
			ok = ((BOOL (*)(id, SEL, id))objc_msgSend)(workspace, reg, nsurl(path));
		_exit(ok ? 0 : 1);
	}
	int child = 1;
	if (pid > 0) {
		int st = 0;
		if (waitpid(pid, &st, 0) == pid)
			child = WIFEXITED(st) ? WEXITSTATUS(st) : 1;
	}
	logmsg("installer: %s: registerApplication %s", path, child == 0 ? "ok" : "failed");
	if (status == 0 || child == 0) {
		unlink(DROP_DIR "lsdb3.gone");
		return 0;
	}
	int fd = open(DROP_DIR "lsdb3.gone", O_WRONLY | O_CREAT, 0644);
	if (fd >= 0)
		close(fd);
	logmsg("installer: registration failed; the next boot rebuilds the LaunchServices database");
	return -1;
}

/* ---- install ---- */

static int
install_ipa(const char *ipa, char *result, size_t result_size)
{
	char extract[MAX_PATH];
	snprintf(extract, sizeof(extract), "%s" "extract", INBOX);
	rm_rf(extract);
	if (mkdir_p(extract) != 0) {
		snprintf(result, result_size, "Cannot create %s: %s", extract, strerror(errno));
		return -1;
	}
	if (zip_extract(ipa, extract) != 0) {
		snprintf(result, result_size, "Cannot extract the IPA (is it a valid ZIP?)");
		rm_rf(extract);
		return -1;
	}
	char payload[MAX_PATH];
	snprintf(payload, sizeof(payload), "%s/Payload", extract);
	DIR *d = opendir(payload);
	if (!d) {
		snprintf(result, result_size, "The IPA has no Payload/ folder");
		rm_rf(extract);
		return -1;
	}
	char app[MAX_PATH] = "";
	struct dirent *e;
	int count = 0;
	while ((e = readdir(d))) {
		size_t n = strlen(e->d_name);
		if (n < 5 || strcmp(e->d_name + n - 4, ".app") != 0)
			continue;
		if (count == 0)
			snprintf(app, sizeof(app), "%s/%s", payload, e->d_name);
		count++;
	}
	closedir(d);
	if (count != 1) {
		snprintf(result, result_size, "The IPA must contain exactly one Payload/*.app (found %d)", count);
		rm_rf(extract);
		return -1;
	}
	if (!bundle_ok(app)) {
		snprintf(result, result_size, "That app cannot run here (needs plain arm64, no arm64e-only or FairPlay code)");
		rm_rf(extract);
		return -1;
	}
	const char *base = strrchr(app, '/');
	base = base ? base + 1 : app;
	char dest[MAX_PATH];
	snprintf(dest, sizeof(dest), "/Applications/%s", base);
	char marker[MAX_PATH];
	snprintf(marker, sizeof(marker), "%s/.herolte-app", dest);
	struct stat st;
	if (lstat(dest, &st) == 0) {
		if (access(marker, F_OK) != 0) {
			snprintf(result, result_size, "%s already exists and was not installed by this tool; refusing to replace it", base);
			rm_rf(extract);
			return -1;
		}
		rm_rf(dest);
	}
	if (rename(app, dest) != 0) {
		if (copy_tree(app, dest) != 0) {
			snprintf(result, result_size, "Cannot move the app to /Applications: %s", strerror(errno));
			rm_rf(extract);
			return -1;
		}
	}
	int fd = open(marker, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd >= 0) {
		write_all(fd, "hero-installer\n", 15);
		close(fd);
	}
	int reg = register_app(dest);
	rm_rf(extract);
	if (reg == 0)
		snprintf(result, result_size, "Installed %s in /Applications and registered it with LaunchServices. It should appear on the home screen now.", base);
	else
		snprintf(result, result_size, "Installed %s in /Applications, but LaunchServices did not register it now. Reboot to the system once; the next boot rebuilds its database and the icon appears.", base);
	return reg == 0 ? 0 : -1;
}

/* ---- tiny HTTP server ---- */

static int
recv_byte(int fd, char *c)
{
	for (;;) {
		ssize_t n = recv(fd, c, 1, 0);
		if (n == 1)
			return 0;
		if (n < 0 && errno == EINTR)
			continue;
		return -1;
	}
}

static int
recv_headers(int fd, char *buf, size_t cap, size_t *used)
{
	size_t n = 0;
	while (n + 1 < cap) {
		char c;
		if (recv_byte(fd, &c) != 0)
			return -1;
		buf[n++] = c;
		if (n >= 4 && !memcmp(buf + n - 4, "\r\n\r\n", 4)) {
			buf[n] = 0;
			*used = n;
			return 0;
		}
	}
	return -1;
}

static const char *
header_value(const char *headers, const char *name)
{
	size_t len = strlen(name);
	for (const char *p = headers; *p; ) {
		const char *line = p;
		const char *end = strstr(p, "\r\n");
		if (!end)
			break;
		if ((size_t)(end - line) > len && !strncasecmp(line, name, len) && line[len] == ':') {
			const char *v = line + len + 1;
			while (*v == ' ')
				v++;
			return v;
		}
		p = end + 2;
	}
	return NULL;
}

static unsigned long
content_length(const char *headers)
{
	const char *v = header_value(headers, "Content-Length");
	return v ? strtoul(v, NULL, 10) : 0;
}

static void
http_reply(int fd, int status, const char *reason, const char *type, const char *body, size_t len)
{
	char head[512];
	int n = snprintf(head, sizeof(head),
	    "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
	    "Cache-Control: no-cache\r\nConnection: close\r\n\r\n", status, reason, type, len);
	write_all(fd, head, (size_t)n);
	if (body && len)
		write_all(fd, body, len);
}

static void
html_escape(const char *in, char *out, size_t cap)
{
	size_t o = 0;
	for (const char *p = in; *p && o + 7 < cap; p++) {
		if (*p == '&') { memcpy(out + o, "&amp;", 5); o += 5; }
		else if (*p == '<') { memcpy(out + o, "&lt;", 4); o += 4; }
		else if (*p == '>') { memcpy(out + o, "&gt;", 4); o += 4; }
		else if (*p == '"') { memcpy(out + o, "&quot;", 6); o += 6; }
		else out[o++] = *p;
	}
	out[o] = 0;
}

static const char *PAGE_HEAD =
    "<!doctype html><html lang=en><meta charset=utf-8>"
    "<meta name=viewport content='width=device-width,initial-scale=1'>"
    "<title>HEROLTE installer</title><style>"
    "body{margin:0 auto;max-width:680px;padding:18px;background:#111;color:#eee;"
    "font:17px/1.45 -apple-system,system-ui,sans-serif}"
    "h1{font-size:1.4em;margin:0 0 .3em}h2{font-size:1.05em;margin:1.4em 0 .4em;color:#9fd}"
    "p{color:#aaa}.box{background:#1b1b1b;border-radius:10px;padding:14px;margin:12px 0}"
    "input[type=file]{width:100%;margin:8px 0}button{font-size:1.05em;padding:10px 16px;"
    "border-radius:8px;border:0;background:#2a7;color:#fff;font-weight:600}"
    "a{color:#8cf}code{color:#ce9}.ok{color:#8f8}.bad{color:#f88}"
    "</style><h1>HEROLTE IPA installer</h1>";

static void
page_home(int fd, const char *result, int failed)
{
	char body[8192];
	char escaped[4096] = "";
	if (result && *result)
		html_escape(result, escaped, sizeof(escaped));
	int n = snprintf(body, sizeof(body),
	    "%s<p>Local installer for this S7. Plain arm64 and non-FairPlay IPAs only. "
	    "The IPA is extracted on the phone and copied to <code>/Applications</code>; "
	    "nothing is uploaded to a computer.</p>"
	    "<div class=box>%s</div>"
	    "<form action=\"/install\" method=\"post\" enctype=\"multipart/form-data\">"
	    "<input type=\"file\" name=\"ipa\" accept=\".ipa,application/octet-stream\" required>"
	    "<button type=\"submit\">Install IPA</button></form>"
	    "<p><a href=\"/apps\">Installed by this tool</a> &middot; <a href=\"/log\">log</a></p>"
	    "<p><small>This is not TrollStore: the port runs with code-signing enforcement off, "
	    "so it installs bundles by copying them, like the drop zone. App Store IPAs are encrypted "
	    "and cannot run; open-source or self-built apps are fine.</small></p>"
	    "</html>", PAGE_HEAD, escaped[0] ? escaped : "Ready.");
	http_reply(fd, 200, "OK", "text/html; charset=utf-8", body, (size_t)n);
	(void)failed;
}

static void
page_apps(int fd)
{
	char body[16384];
	int n = snprintf(body, sizeof(body), "%s<h2>Installed by hero-installer</h2><div class=box>", PAGE_HEAD);
	DIR *d = opendir("/Applications");
	struct dirent *e;
	int count = 0;
	while (d && (e = readdir(d)) && n < (int)sizeof(body) - 300) {
		size_t l = strlen(e->d_name);
		if (l < 5 || strcmp(e->d_name + l - 4, ".app") != 0)
			continue;
		char marker[MAX_PATH];
		snprintf(marker, sizeof(marker), "/Applications/%s/.herolte-app", e->d_name);
		if (access(marker, F_OK) != 0)
			continue;
		n += snprintf(body + n, sizeof(body) - (size_t)n, "<div>%s</div>", e->d_name);
		count++;
	}
	if (d)
		closedir(d);
	if (!count)
		n += snprintf(body + n, sizeof(body) - (size_t)n, "<span class=bad>none yet</span>");
	n += snprintf(body + n, sizeof(body) - (size_t)n, "</div><p><a href=\"/\">back</a></p></html>");
	http_reply(fd, 200, "OK", "text/html; charset=utf-8", body, (size_t)n);
}

static void
page_log(int fd)
{
	int in = open(LOG_FILE, O_RDONLY);
	if (in < 0) {
		http_reply(fd, 200, "OK", "text/plain; charset=utf-8", "no log yet\n", 12);
		return;
	}
	off_t size = lseek(in, 0, SEEK_END);
	off_t start = size > 65536 ? size - 65536 : 0;
	lseek(in, start, SEEK_SET);
	char *buf = malloc(65537);
	ssize_t n = buf ? read(in, buf, 65536) : -1;
	close(in);
	if (n < 0) {
		free(buf);
		http_reply(fd, 500, "Internal Server Error", "text/plain", "read error\n", 11);
		return;
	}
	http_reply(fd, 200, "OK", "text/plain; charset=utf-8", buf, (size_t)n);
	free(buf);
}

static void
handle_install(int fd, const char *headers)
{
	unsigned long len = content_length(headers);
	if (!len || len > MAX_UPLOAD) {
		page_home(fd, "Upload is empty or larger than 256 MiB.", 1);
		return;
	}
	char body_path[MAX_PATH];
	snprintf(body_path, sizeof(body_path), "%s" "upload.body", INBOX);
	int out = open(body_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
	if (out < 0) {
		page_home(fd, "Cannot write to the inbox (is the drop zone mounted?)", 1);
		return;
	}
	unsigned long left = len;
	char buf[65536];
	int bad = 0;
	while (left) {
		size_t want = left < sizeof(buf) ? left : sizeof(buf);
		ssize_t n = recv(fd, buf, want, 0);
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0) { bad = 1; break; }
		if (write_all(out, buf, (size_t)n) != 0) { bad = 1; break; }
		left -= (unsigned long)n;
	}
	close(out);
	if (bad) {
		unlink(body_path);
		page_home(fd, "The upload was interrupted.", 1);
		return;
	}

	const char *ct = header_value(headers, "Content-Type");
	const char *b = ct ? strstr(ct, "boundary=") : NULL;
	if (!b) {
		unlink(body_path);
		page_home(fd, "The upload was not multipart/form-data.", 1);
		return;
	}
	b += 9;
	char boundary[256];
	size_t bl = 0;
	if (*b == '"') {
		b++;
		while (*b && *b != '"' && bl + 1 < sizeof(boundary))
			boundary[bl++] = *b++;
	} else {
		while (*b && *b != ';' && *b != '\r' && *b != '\n' && *b != ' ' && bl + 1 < sizeof(boundary))
			boundary[bl++] = *b++;
	}
	boundary[bl] = 0;
	if (!bl) {
		unlink(body_path);
		page_home(fd, "The upload has no multipart boundary.", 1);
		return;
	}
	char marker[300];
	snprintf(marker, sizeof(marker), "--%s", boundary);

	int in = open(body_path, O_RDONLY);
	struct stat st;
	char *map = NULL;
	if (in >= 0 && fstat(in, &st) == 0 && st.st_size > 0) {
		map = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, in, 0);
		if (map == MAP_FAILED)
			map = NULL;
	}
	if (in >= 0)
		close(in);
	if (!map) {
		unlink(body_path);
		page_home(fd, "Cannot read the uploaded body.", 1);
		return;
	}
	size_t size = (size_t)st.st_size;
	size_t ml = strlen(marker);
	char *start = NULL;
	for (size_t i = 0; i + ml <= size; i++) {
		if (!memcmp(map + i, marker, ml)) {
			start = map + i + ml;
			break;
		}
	}
	if (start) {
		char *hdr_end = NULL;
		for (size_t i = (size_t)(start - map); i + 4 <= size; i++) {
			if (!memcmp(map + i, "\r\n\r\n", 4)) {
				hdr_end = map + i + 4;
				break;
			}
		}
		char *end = NULL;
		char endmark[320];
		snprintf(endmark, sizeof(endmark), "\r\n--%s", boundary);
		size_t el = strlen(endmark);
		for (size_t i = hdr_end ? (size_t)(hdr_end - map) : 0; hdr_end && i + el <= size; i++) {
			if (!memcmp(map + i, endmark, el)) {
				end = map + i;
				break;
			}
		}
		if (hdr_end && end && end > hdr_end) {
			char ipa[MAX_PATH];
			snprintf(ipa, sizeof(ipa), "%s" "upload.ipa", INBOX);
			int f = open(ipa, O_WRONLY | O_CREAT | O_TRUNC, 0600);
			if (f >= 0 && write_all(f, hdr_end, (size_t)(end - hdr_end)) == 0) {
				close(f);
				char result[1024];
				logmsg("installer: upload %zu bytes; installing", (size_t)(end - hdr_end));
				install_ipa(ipa, result, sizeof(result));
				unlink(ipa);
				munmap(map, size);
				unlink(body_path);
				page_home(fd, result, 0);
				return;
			}
			if (f >= 0)
				close(f);
			unlink(ipa);
		}
	}
	munmap(map, size);
	unlink(body_path);
	page_home(fd, "Could not find the file part in the upload.", 1);
}

static void
handle_client(int fd)
{
	struct timeval tv = { .tv_sec = 300, .tv_usec = 0 };
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	char headers[16384];
	size_t used = 0;
	if (recv_headers(fd, headers, sizeof(headers), &used) != 0) {
		close(fd);
		return;
	}
	char method[8] = "", path[512] = "";
	if (sscanf(headers, "%7s %511s", method, path) != 2) {
		close(fd);
		return;
	}
	logmsg("installer: %s %s", method, path);
	if (!strcmp(method, "GET") && (!strcmp(path, "/") || !strcmp(path, "/index.html")))
		page_home(fd, NULL, 0);
	else if (!strcmp(method, "GET") && !strcmp(path, "/apps"))
		page_apps(fd);
	else if (!strcmp(method, "GET") && !strcmp(path, "/log"))
		page_log(fd);
	else if (!strcmp(method, "GET") && !strcmp(path, "/health")) {
		const char *ok = "{\"ok\":true,\"version\":1}\n";
		http_reply(fd, 200, "OK", "application/json", ok, strlen(ok));
	} else if (!strcmp(method, "POST") && !strcmp(path, "/install"))
		handle_install(fd, headers);
	else
		http_reply(fd, 404, "Not Found", "text/plain; charset=utf-8", "not found\n", 10);
	close(fd);
}

int
main(void)
{
	signal(SIGPIPE, SIG_IGN);
	mkdir_p(INBOX);
	log_file = fopen(LOG_FILE, "a");
	console_fd = open("/dev/console", O_WRONLY | O_APPEND);
	logmsg("installer: started (pid %d, uid %d, port %d, log %s, console %d)",
	    getpid(), geteuid(), PORT, log_file ? "ok" : "unavailable", console_fd);
	if (geteuid() != 0)
		logmsg("installer: WARNING: not root; /Applications will not be writable");
	if (access("/Applications", W_OK) != 0)
		logmsg("installer: WARNING: /Applications is not writable: %s", strerror(errno));

	int server = socket(AF_INET, SOCK_STREAM, 0);
	if (server < 0) {
		logmsg("installer: socket: %s", strerror(errno));
		return 1;
	}
	int one = 1;
	setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	struct sockaddr_in addr;
	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_port = htons(PORT);
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	if (bind(server, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
		logmsg("installer: bind 127.0.0.1:%d: %s", PORT, strerror(errno));
		close(server);
		return 1;
	}
	if (listen(server, 16) != 0) {
		logmsg("installer: listen: %s", strerror(errno));
		close(server);
		return 1;
	}
	logmsg("installer: ready at http://127.0.0.1:%d/", PORT);
	for (;;) {
		int fd = accept(server, NULL, NULL);
		if (fd < 0) {
			if (errno == EINTR)
				continue;
			logmsg("installer: accept: %s", strerror(errno));
			continue;
		}
		pid_t pid = fork();
		if (pid == 0) {
			close(server);
			handle_client(fd);
			_exit(0);
		}
		close(fd);
		if (pid > 0)
			waitpid(pid, NULL, 0);
	}
}
