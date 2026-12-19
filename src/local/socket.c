#include <local/socket.h>

#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <errno.h>
#include <poll.h>

#include <api/commands.h>
#include <api/util.h>

#define PATH "/tmp/dwm.sock"
struct sockaddr_un addr;
int fd, flags;


int
setup_socket() {
	fd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (fd < 0) {
		die("socket error");
	}

	unlink(PATH);
	
	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	if (strlen(PATH) >= sizeof(addr.sun_path)) {
		fprintf(stderr, "socket path too long: %s\n", PATH);
		close(fd);
		die("socket error");
	}

	strcpy(addr.sun_path, PATH);

	if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
		close(fd);
		die("bind socket error");
	}

	if (listen(fd, 8) < 0) {
		close(fd);
		die("listen socket error");
	}

	flags = fcntl(fd, F_GETFL, 0);
	if (flags >= 0)
		fcntl(fd, F_SETFL, flags | O_NONBLOCK);

	return fd;
}

void
handle_ipc_socket(int srv_fd) {
	int cfd;
	char buf[256];
	int fl;

	do {
		cfd = accept(srv_fd, NULL, NULL);
	} while (cfd < 0 && errno == EINTR);

	if (cfd < 0) {
		if (errno != EAGAIN && errno != EWOULDBLOCK)
			perror("accept");
		return;
	}
	fl = fcntl(cfd, F_GETFL, 0);
	if (fl >= 0)
		fcntl(cfd, F_SETFL, fl | O_NONBLOCK);

	ssize_t n;
	{
		struct pollfd pfd = { .fd = cfd, .events = POLLIN };
		if (poll(&pfd, 1, 100) <= 0) {
			close(cfd);
			return;
		}
	}
	do {
		n = read(cfd, buf, sizeof(buf) - 1);
	} while (n < 0 && errno == EINTR);

	if (n > 0) {
		char *msg = buf;
		char *value = NULL;
		char *sep;

		buf[n] = '\0';
		buf[strcspn(buf, "\r\n")] = '\0';

		while (*msg == ' ' || *msg == '\t')
			msg++;

		if (*msg != '\0') {
			sep = strpbrk(msg, " \t");
			if (sep != NULL) {
				*sep = '\0';
				value = sep + 1;
				while (*value == ' ' || *value == '\t')
					value++;
				if (*value == '\0')
					value = NULL;
			}

			if (value != NULL) {
				size_t len = strlen(value);
				if (len >= 2 && value[0] == '"' && value[len - 1] == '"') {
					value[len - 1] = '\0';
					value++;
				}
			}

			dsendmsg(msg, &(Arg) { .v = value });
		}
	}

	close(cfd);
}
