#include <local/status.h>

#include <dirent.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <global.h>
#include <local/bar.h>
#include <local/nowplaying.h>

#define STATUS_INTERVAL 2

static time_t next_update;
static unsigned long long prev_total, prev_idle;
static int have_sample;

static void
append(char **p, size_t *rem, const char *fmt, ...)
{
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
read_cpu(unsigned long long *idle, unsigned long long *total)
{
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
	if (n > 3)
		*idle = v[3] + (n > 4 ? v[4] : 0);
}

static unsigned int
cpu_percent(void)
{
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
find_battery(char *path, size_t len)
{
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
		fp = fopen(cap, "r");
		if (!fp)
			continue;
		fclose(fp);
		snprintf(path, len, "/sys/class/power_supply/%s", e->d_name);
		break;
	}
	closedir(d);
}

static long
read_long(const char *path)
{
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
read_str(const char *path, char *out, size_t len)
{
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
mem_percent(char *out, size_t len)
{
	char line[128];
	FILE *fp = fopen("/proc/meminfo", "r");
	long total = -1, avail = -1;
	long pct = -1;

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
	if (total > 0 && avail >= 0 && avail <= total) {
		pct = (total - avail) * 100 / total;
		if (pct < 0)
			pct = 0;
		if (pct > 100)
			pct = 100;
	}
	if (pct >= 0)
		snprintf(out, len, "%ld%%", pct);
}

static void
read_load(char *out, size_t len)
{
	char a[16], b[16], c[16];
	FILE *fp = fopen("/proc/loadavg", "r");

	out[0] = '\0';
	if (!fp)
		return;
	if (fscanf(fp, "%15s %15s %15s", a, b, c) == 3)
		snprintf(out, len, "%s %s %s", a, b, c);
	fclose(fp);
}

void
status_update(void)
{
	char right[256], batpath[512], path[1024], state[32], load[64], ram[16];
	char *p = right;
	size_t rem = sizeof(right);
	unsigned int cpu = cpu_percent();
	long cap;

	right[0] = '\0';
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
	mem_percent(ram, sizeof(ram));
	if (ram[0])
		append(&p, &rem, "RAM %s | ", ram);
	read_load(load, sizeof(load));
	if (load[0])
		append(&p, &rem, "LOAD %s", load);
	else if (p == right)
		append(&p, &rem, "dwm-reborn-" VERSION);

	snprintf(stext, sizeof(stext), "%s", right);
	nowplaying_request();
	next_update = time(NULL) + STATUS_INTERVAL;
	drawbar(selmon);
}

void
status_init(void)
{
	read_cpu(&prev_idle, &prev_total);
	have_sample = 1;
	next_update = 0;
	ctext[0] = '\0';
	nowplaying_init();
	status_update();
}

int
status_timeout(void)
{
	long d = next_update - time(NULL);

	if (d < 0)
		d = 0;
	if (d > STATUS_INTERVAL)
		d = STATUS_INTERVAL;
	return (int)(d * 1000);
}
