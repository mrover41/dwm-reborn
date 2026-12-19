#include <local/status.h>

#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include <global.h>
#include <local/bar.h>

#define STATUS_INTERVAL 2 /* seconds between refreshes */

static time_t next_update;
static unsigned long long prev_total, prev_idle;
static int have_sample;

static void
append(char **p, size_t *rem, const char *fmt, ...) {
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = vsnprintf(*p, *rem, fmt, ap);
	va_end(ap);
	if (n < 0 || (size_t)n >= *rem) {
		**p = '\0';
		*rem = 0;
		return;
	}
	*p += n;
	*rem -= (size_t)n;
}

static void
read_cpu(unsigned long long *idle, unsigned long long *total) {
	char line[512], *p;
	unsigned long long v[16] = {0};
	FILE *fp = fopen("/proc/stat", "r");
	size_t n = 0, i;

	*idle = *total = 0;
	if (!fp || !fgets(line, sizeof(line), fp)) {
		if (fp)
			fclose(fp);
		return;
	}
	fclose(fp);
	if (strncmp(line, "cpu ", 4))
		return;

	p = line + 4;
	while (*p && n < sizeof(v) / sizeof(v[0])) {
		char *end;
		unsigned long long x = strtoull(p, &end, 10);
		if (end == p)
			break;
		v[n++] = x;
		p = end;
	}
	for (i = 0; i < n; i++)
		*total += v[i];
	/* field 4 is idle, field 5 is iowait (both counted as idle) */
	if (n > 3)
		*idle = v[3] + (n > 4 ? v[4] : 0);
}

static unsigned int
cpu_percent(void) {
	unsigned long long idle, total, dt, di;
	unsigned int pct = 0;

	read_cpu(&idle, &total);
	if (have_sample && total > prev_total) {
		dt = total - prev_total;
		di = idle > prev_idle ? idle - prev_idle : 0;
		if (di > dt)
			di = dt;
		pct = (unsigned int)((100ULL * (dt - di) + dt / 2) / dt);
	}
	prev_total = total;
	prev_idle = idle;
	have_sample = 1;
	return pct > 100 ? 100 : pct;
}

static void
find_battery(char *path, size_t len) {
	DIR *d = opendir("/sys/class/power_supply");
	struct dirent *e;

	path[0] = '\0';
	if (!d)
		return;
	while ((e = readdir(d))) {
		char cap[512];
		FILE *fp;

		if (strncmp(e->d_name, "BAT", 3))
			continue;
		snprintf(cap, sizeof(cap), "/sys/class/power_supply/%s/capacity", e->d_name);
		if (!(fp = fopen(cap, "r")))
			continue;
		fclose(fp);
		snprintf(path, len, "/sys/class/power_supply/%s", e->d_name);
		break;
	}
	closedir(d);
}

static long
read_long(const char *path) {
	FILE *fp = fopen(path, "r");
	long v = -1;

	if (fp) {
		if (fscanf(fp, "%ld", &v) != 1)
			v = -1;
		fclose(fp);
	}
	return v;
}

static void
read_str(const char *path, char *out, size_t len) {
	FILE *fp = fopen(path, "r");
	size_t n;

	out[0] = '\0';
	if (!fp)
		return;
	if (fgets(out, len, fp)) {
		n = strlen(out);
		while (n && (out[n - 1] == '\n' || out[n - 1] == '\r'))
			out[--n] = '\0';
	}
	fclose(fp);
}

static void
mem_percent(char *out, size_t len) {
	char line[128];
	FILE *fp = fopen("/proc/meminfo", "r");
	long total = -1, avail = -1;
	int pct = -1;

	out[0] = '\0';
	if (!fp)
		return;
	while (fgets(line, sizeof(line), fp)) {
		if (sscanf(line, "MemTotal: %ld", &total) == 1)
			continue;
		if (sscanf(line, "MemAvailable: %ld", &avail) == 1)
			break;
	}
	fclose(fp);
	if (total > 0 && avail >= 0) {
		long v = (total - avail) * 100 / total; /* used, not free */

		pct = v > 100 ? 100 : (v < 0 ? 0 : (int)v);
	}
	if (pct >= 0)
		snprintf(out, len, "%d%%", pct);
}

static void
read_load(char *out, size_t len) {
	char a[16], b[16], c[16];
	FILE *fp = fopen("/proc/loadavg", "r");

	out[0] = '\0';
	if (!fp)
		return;
	if (fscanf(fp, "%15s %15s %15s", a, b, c) == 3)
		snprintf(out, len, "%s %s %s", a, b, c);
	fclose(fp);
}

static void
clean_player(char *s) {
	size_t n;

	while (!strncmp(s, " - ", 3))
		memmove(s, s + 3, strlen(s) - 2);
	n = strlen(s);
	while (n >= 3 && !strncmp(s + n - 3, " - ", 3)) {
		s[n - 3] = '\0';
		n -= 3;
	}
}

/* dwm ignores SIGCHLD; playerctl inherits that and its dbus-launch helper
 * dies with ECHILD. Reset the handler in the child before exec. */
static FILE *
player_pipe(void) {
	int fds[2], nullfd;
	pid_t pid;

	if (pipe(fds) < 0)
		return NULL;
	pid = fork();
	if (pid < 0) {
		close(fds[0]);
		close(fds[1]);
		return NULL;
	}
	if (pid == 0) {
		signal(SIGCHLD, SIG_DFL);
		if ((nullfd = open("/dev/null", O_WRONLY)) >= 0) {
			dup2(nullfd, STDERR_FILENO);
			close(nullfd);
		}
		dup2(fds[1], STDOUT_FILENO);
		close(fds[0]);
		close(fds[1]);
		execlp("playerctl", "playerctl", "metadata", "--format",
		       "{{artist}} - {{title}}", (char *)NULL);
		_exit(127);
	}
	close(fds[1]);
	{
		FILE *fp = fdopen(fds[0], "r");

		if (!fp)
			close(fds[0]);
		return fp;
	}
}

static void
read_player(char *out, size_t len) {
	FILE *pipe = player_pipe();
	char line[512];
	size_t used = 0;

	out[0] = '\0';
	if (!pipe)
		return;
	while (used + 1 < len && fgets(line, sizeof(line), pipe)) {
		char *s = line, *q;
		size_t n, take;

		while (*s == '\n' || *s == '\r')
			s++;
		for (q = s; *q; q++)
			if (*q == '\n' || *q == '\r' || *q == '\t')
				*q = ' ';
		n = strlen(s);
		while (n && s[n - 1] == ' ')
			s[--n] = '\0';
		if (!n)
			continue;
		if (used) {
			out[used++] = ' ';
			out[used] = '\0';
		}
		take = len - used - 1;
		if (take > n)
			take = n;
		memcpy(out + used, s, take);
		used += take;
		out[used] = '\0';
	}
	fclose(pipe);
	clean_player(out);
}

/* mpv does not expose MPRIS by default; read its IPC socket instead */
#define MPV_SOCKET     "/tmp/mpv-dwm.sock"
#define MPV_TIMEOUT_US 200000

static int
json_string(const char *json, const char *key, char *out, size_t len) {
	char needle[64];
	const char *p;
	size_t i = 0;

	if (strlen(key) + 2 >= sizeof(needle))
		return 0;
	snprintf(needle, sizeof(needle), "\"%s\"", key);
	if (!(p = strstr(json, needle)))
		return 0;
	p += strlen(needle);
	while (*p == ' ' || *p == '\t')
		p++;
	if (*p++ != ':')
		return 0;
	while (*p == ' ' || *p == '\t')
		p++;
	if (*p++ != '"')
		return 0;
	while (*p && i + 1 < len) {
		if (*p == '"') {
			out[i] = '\0';
			return 1;
		}
		if (*p == '\\' && p[1]) {
			p++;
			if (*p == 'u') {
				p += 5; /* 'u' plus four hex digits */
				continue;
			}
			switch (*p) {
			case 'n': case 'r': case 't': out[i++] = ' '; break;
			default: out[i++] = *p; break;
			}
			p++;
		} else {
			out[i++] = *p++;
		}
	}
	out[i] = '\0';
	return i > 0;
}

static int
mpv_line(int fd, char *buf, size_t len) {
	size_t used = 0;

	while (used + 1 < len) {
		ssize_t n = read(fd, buf + used, 1);

		if (n <= 0)
			break;
		if (buf[used] == '\n') {
			buf[used] = '\0';
			return 1;
		}
		used++;
	}
	buf[used] = '\0';
	return used > 0;
}

static void
read_mpv(char *out, size_t len) {
	struct sockaddr_un addr;
	struct timeval tv = { .tv_sec = 0, .tv_usec = MPV_TIMEOUT_US };
	const char *req =
		"{\"command\":[\"get_property\",\"metadata\"],\"request_id\":1}\n"
		"{\"command\":[\"get_property\",\"media-title\"],\"request_id\":2}\n";
	char line[1024], title[120] = "", artist[120] = "";
	int fd;

	out[0] = '\0';
	if ((fd = socket(AF_UNIX, SOCK_STREAM, 0)) < 0)
		return;
	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	strncpy(addr.sun_path, MPV_SOCKET, sizeof(addr.sun_path) - 1);
	if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
		close(fd);
		return;
	}
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	if (send(fd, req, strlen(req), 0) < 0) {
		close(fd);
		return;
	}
	while (mpv_line(fd, line, sizeof(line))) {
		char val[120];

		if (!artist[0] && json_string(line, "ARTIST", val, sizeof(val)))
			snprintf(artist, sizeof(artist), "%s", val);
		if (!title[0] && json_string(line, "TITLE", val, sizeof(val)))
			snprintf(title, sizeof(title), "%s", val);
		if (!title[0] && json_string(line, "data", val, sizeof(val)))
			snprintf(title, sizeof(title), "%s", val);
	}
	close(fd);
	if (artist[0] && title[0])
		snprintf(out, len, "%s - %s", artist, title);
	else if (title[0])
		snprintf(out, len, "%s", title);
}

void
status_update(void) {
	char right[256], batpath[512], path[1024], state[32];
	char load[64], np[256], mpvnp[256], ramp[16];
	char *p = right;
	size_t rem = sizeof(right);
	unsigned int cpu = cpu_percent();
	long cap;

	find_battery(batpath, sizeof(batpath));
	if (batpath[0]) {
		snprintf(path, sizeof(path), "%s/capacity", batpath);
		cap = read_long(path);
		snprintf(path, sizeof(path), "%s/status", batpath);
		read_str(path, state, sizeof(state));
		if (cap >= 0)
			append(&p, &rem, "BAT %ld%%%s | ", cap,
			       !strcmp(state, "Charging") ? "+" : "");
	}

	append(&p, &rem, "CPU %u%% | ", cpu);
	mem_percent(ramp, sizeof(ramp));
	if (ramp[0])
		append(&p, &rem, "RAM %s | ", ramp);
	read_load(load, sizeof(load));
	append(&p, &rem, "LOAD %s", load);
	if (!*right)
		append(&p, &rem, "dwm-reborn");

	snprintf(stext, sizeof(stext), "%s", right);
	read_player(np, sizeof(np));
	read_mpv(mpvnp, sizeof(mpvnp));
	if (mpvnp[0])
		snprintf(np, sizeof(np), "%s", mpvnp);
	snprintf(ctext, sizeof(ctext), "%s", np);

	next_update = time(NULL) + STATUS_INTERVAL;
	drawbar(selmon);
}

void
status_init(void) {
	read_cpu(&prev_idle, &prev_total);
	have_sample = 1;
	next_update = 0;
	status_update();
}

int
status_timeout(void) {
	long d = next_update - time(NULL);

	if (d < 0)
		d = 0;
	if (d > STATUS_INTERVAL)
		d = STATUS_INTERVAL;
	return (int)(d * 1000);
}
