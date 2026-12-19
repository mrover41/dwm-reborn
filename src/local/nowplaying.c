#include <local/nowplaying.h>

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#include <global.h>

#define MPV_SOCKET     "/tmp/mpv-dwm.sock"
#define MPV_TIMEOUT_US 150000

static int npfd[2] = { -1, -1 };

static void
clean_player(char *s)
{
	size_t n;

	while (!strncmp(s, " - ", 3))
		memmove(s, s + 3, strlen(s) - 2);
	n = strlen(s);
	while (n >= 3 && !strncmp(s + n - 3, " - ", 3)) {
		s[n - 3] = '\0';
		n -= 3;
	}
}

static void
read_player(char *out, size_t len)
{
	int fds[2], nullfd, flags;
	pid_t pid;
	char buf[512];
	size_t used = 0;

	out[0] = '\0';
	if (pipe(fds) < 0)
		return;
	pid = fork();
	if (pid < 0) {
		close(fds[0]);
		close(fds[1]);
		return;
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
	flags = fcntl(fds[0], F_GETFL, 0);
	if (flags >= 0)
		fcntl(fds[0], F_SETFL, flags | O_NONBLOCK);
	{
		fd_set rfds;

		for (;;) {
			struct timeval left = { .tv_sec = 0, .tv_usec = MPV_TIMEOUT_US };

			FD_ZERO(&rfds);
			FD_SET(fds[0], &rfds);
			if (select(fds[0] + 1, &rfds, NULL, NULL, &left) <= 0)
				break;
			{
				ssize_t n = read(fds[0], buf, sizeof(buf) - 1);

				if (n == 0)
					break;
				if (n < 0) {
					if (errno == EINTR || errno == EAGAIN)
						continue;
					break;
				}
				buf[n] = '\0';
				for (ssize_t i = 0; i < n && used + 1 < len; i++) {
					char c = buf[i];

					if (c == '\n' || c == '\r' || c == '\t')
						c = ' ';
					if (c == ' ' && (used == 0 || out[used - 1] == ' '))
						continue;
					out[used++] = c;
					out[used] = '\0';
				}
			}
		}
	}
	while (used > 0 && out[used - 1] == ' ')
		out[--used] = '\0';
	close(fds[0]);
	kill(pid, SIGTERM);
	clean_player(out);
}

static int
json_string(const char *json, const char *key, char *out, size_t len)
{
	char needle[64];
	const char *p;
	size_t i = 0;

	if (strlen(key) + 2 >= sizeof(needle))
		return 0;
	snprintf(needle, sizeof(needle), "\"%s\"", key);
	p = strstr(json, needle);
	if (!p)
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
			switch (*p) {
			case 'n': case 'r': case 't': out[i++] = ' '; break;
			case '"': case '\\': case '/': out[i++] = *p; break;
			case 'u':
				p += 4;
				break;
			default:
				out[i++] = *p;
				break;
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
mpv_line(int fd, char *buf, size_t len)
{
	size_t used = 0;

	while (used + 1 < len) {
		ssize_t n = read(fd, buf + used, 1);

		if (n < 0 && errno == EINTR)
			continue;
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
read_mpv(char *out, size_t len)
{
	struct sockaddr_un addr;
	struct timeval tv = { .tv_sec = 0, .tv_usec = MPV_TIMEOUT_US };
	const char *req =
		"{\"command\":[\"get_property\",\"metadata\"],\"request_id\":1}\n"
		"{\"command\":[\"get_property\",\"media-title\"],\"request_id\":2}\n";
	char line[1024], title[128] = "", artist[128] = "", data[256] = "";
	int fd;
	int flags;

	out[0] = '\0';
	fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0);
	if (fd < 0)
		return;
	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	strncpy(addr.sun_path, MPV_SOCKET, sizeof(addr.sun_path) - 1);
	if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 && errno != EINPROGRESS) {
		close(fd);
		return;
	}
	{
		fd_set wfds;

		FD_ZERO(&wfds);
		FD_SET(fd, &wfds);
		if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
			close(fd);
			return;
		}
	}
	flags = fcntl(fd, F_GETFL, 0);
	if (flags >= 0)
		fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
	{
		struct timeval io = { .tv_sec = 0, .tv_usec = MPV_TIMEOUT_US };

		setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof(io));
		setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof(io));
	}
	if (write(fd, req, strlen(req)) < 0) {
		close(fd);
		return;
	}
	while (mpv_line(fd, line, sizeof(line))) {
		char val[128];

		if (!artist[0] && (json_string(line, "artist", val, sizeof(val)) || json_string(line, "ARTIST", val, sizeof(val))))
			snprintf(artist, sizeof(artist), "%.*s", (int)sizeof(artist) - 1, val);
		if (!title[0] && (json_string(line, "title", val, sizeof(val)) || json_string(line, "TITLE", val, sizeof(val))))
			snprintf(title, sizeof(title), "%.*s", (int)sizeof(title) - 1, val);
		if (json_string(line, "data", val, sizeof(val)))
			snprintf(data, sizeof(data), "%.*s", (int)sizeof(data) - 1, val);
	}
	close(fd);
	if (artist[0] && title[0])
		snprintf(out, len, "%.120s - %.120s", artist, title);
	else if (title[0])
		snprintf(out, len, "%.240s", title);
	else if (data[0])
		snprintf(out, len, "%.240s", data);
}

static void
nowplaying_compute(char *out, size_t len)
{
	char mpv[256];

	out[0] = '\0';
	read_player(out, len);
	read_mpv(mpv, sizeof(mpv));
	if (mpv[0])
		snprintf(out, len, "%.*s", (int)len - 1, mpv);
}

void
nowplaying_init(void)
{
	if (pipe(npfd) < 0) {
		npfd[0] = npfd[1] = -1;
		return;
	}
	fcntl(npfd[0], F_SETFD, FD_CLOEXEC);
	fcntl(npfd[1], F_SETFD, FD_CLOEXEC);
	fcntl(npfd[0], F_SETFL, O_NONBLOCK);
}

int
nowplaying_fd(void)
{
	return npfd[0];
}

void
nowplaying_request(void)
{
	pid_t pid;
	char buf[256];
	ssize_t n;

	if (npfd[0] < 0 || npfd[1] < 0)
		return;
	pid = fork();
	if (pid < 0)
		return;
	if (pid == 0) {
		close(npfd[0]);
		buf[0] = '\0';
		nowplaying_compute(buf, sizeof(buf));
		n = (ssize_t)strnlen(buf, sizeof(buf) - 1);
		if (write(npfd[1], buf, n) < 0)
			;
		if (write(npfd[1], "\n", 1) < 0)
			;
		close(npfd[1]);
		_exit(0);
	}
}

void
nowplaying_collect(void)
{
	char buf[512];
	char last[256];
	ssize_t n;
	size_t used = 0;
	int got = 0;

	if (npfd[0] < 0)
		return;
	last[0] = '\0';
	while ((n = read(npfd[0], buf, sizeof(buf))) > 0) {
		for (ssize_t i = 0; i < n; i++) {
			char c = buf[i];

			if (c == '\n') {
				last[used] = '\0';
				got = 1;
				used = 0;
				continue;
			}
			if (c == '\r')
				continue;
			if (used + 1 < sizeof(last)) {
				last[used++] = c;
				last[used] = '\0';
			}
		}
	}
	if (got) {
		strncpy(ctext, last, sizeof(ctext) - 1);
		ctext[sizeof(ctext) - 1] = '\0';
	}
}

void
nowplaying_get(char *out, size_t len)
{
	if (!out || !len)
		return;
	out[0] = '\0';
	strncpy(out, ctext, len - 1);
	out[len - 1] = '\0';
}
