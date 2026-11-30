#include <api/lifecycle.h>

#include <sys/types.h>
#include <sys/wait.h>
#include <signal.h>
#include <stdlib.h>

#include <X11/Xatom.h>
#include <X11/cursorfont.h>

#include <api/util.h>
#include <enums/cursor.h>
#include <types/args.h>
#include <types/monitor.h>
#include <api/commands.h>
#include <local/client.h>
#include <local/monitor.h>
#include <local/geometry.h>
#include <local/bar.h>
#include <local/lifecycle.h>
#include <local/focus.h>
#include <local/handlers.h>

#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <errno.h>
#include <poll.h>

#include <renderer/drw.h>

#include <global.h>
#include <config.h>

#define PATH "/tmp/dwm.sock"
struct sockaddr_un addr;
int fd, flags;

static void handle_ipc_socket(int srv_fd);

void
cleanup(void) {
	Arg a = {.ui = ~0};
	Layout foo = { "", NULL };
	Monitor *m;
	size_t i;

	view(&a);
	selmon->lt[selmon->sellt] = &foo;
	for (m = mons; m; m = m->next)
		while (m->stack)
			unmanage(m->stack, 0);
	XUngrabKey(dpy, AnyKey, AnyModifier, root);
	while (mons)
		cleanupmon(mons);
	for (i = 0; i < CurLast; i++)
		drw_cur_free(drw, cursor[i]);
	for (i = 0; i < LENGTH(colors); i++)
		drw_scm_free(drw, scheme[i], 3);
	free(scheme);
	XDestroyWindow(dpy, wmcheckwin);
	drw_free(drw);
	XSync(dpy, False);
	XSetInputFocus(dpy, PointerRoot, RevertToPointerRoot, CurrentTime);
	XDeleteProperty(dpy, root, netatom[NetActiveWindow]);
}

void
run(void) {
	XEvent ev;

	struct pollfd pfds[2];

	pfds[0].fd = ConnectionNumber(dpy);
	pfds[0].events = POLLIN;

	pfds[1].fd = fd;
	pfds[1].events = POLLIN;

	XSync(dpy, False);
	while (running) {
	    /* main event loop */
		/*while (!XNextEvent(dpy, &ev))
			if (handler[ev.type])
				handler[ev.type](&ev);*/

		while (running && XPending(dpy) > 0) {
			if (!XNextEvent(dpy, &ev) && handler[ev.type])
				handler[ev.type](&ev);
		}

		if (poll(pfds, 2, -1) < 0) {
			if (errno == EINTR)
				continue;
			perror("poll");
			break;
		}

		if (pfds[1].revents & POLLIN)
			handle_ipc_socket(fd);
	}
}

void
setup(void) {
	int i;
	XSetWindowAttributes wa;
	Atom utf8string;
	struct sigaction sa;

	/* do not transform children into zombies when they terminate */
	sigemptyset(&sa.sa_mask);
	sa.sa_flags = SA_NOCLDSTOP | SA_NOCLDWAIT | SA_RESTART;
	sa.sa_handler = SIG_IGN;
	sigaction(SIGCHLD, &sa, NULL);

	/* clean up any zombies (inherited from .xinitrc etc) immediately */
	while (waitpid(-1, NULL, WNOHANG) > 0);

	/* init screen */
	screen = DefaultScreen(dpy);
	sw = DisplayWidth(dpy, screen);
	sh = DisplayHeight(dpy, screen);
	root = RootWindow(dpy, screen);
	drw = drw_create(dpy, screen, root, sw, sh);
	if (!drw_fontset_create(drw, fonts, LENGTH(fonts)))
		die("no fonts could be loaded.");
	lrpad = drw->fonts->h;
	bh = drw->fonts->h + 2;
	updategeom();
	/* init atoms */
	utf8string = XInternAtom(dpy, "UTF8_STRING", False);
	wmatom[WMProtocols] = XInternAtom(dpy, "WM_PROTOCOLS", False);
	wmatom[WMDelete] = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
	wmatom[WMState] = XInternAtom(dpy, "WM_STATE", False);
	wmatom[WMTakeFocus] = XInternAtom(dpy, "WM_TAKE_FOCUS", False);
	netatom[NetActiveWindow] = XInternAtom(dpy, "_NET_ACTIVE_WINDOW", False);
	netatom[NetSupported] = XInternAtom(dpy, "_NET_SUPPORTED", False);
	netatom[NetWMName] = XInternAtom(dpy, "_NET_WM_NAME", False);
	netatom[NetWMState] = XInternAtom(dpy, "_NET_WM_STATE", False);
	netatom[NetWMCheck] = XInternAtom(dpy, "_NET_SUPPORTING_WM_CHECK", False);
	netatom[NetWMFullscreen] = XInternAtom(dpy, "_NET_WM_STATE_FULLSCREEN", False);
	netatom[NetWMWindowType] = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE", False);
	netatom[NetWMWindowTypeDialog] = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE_DIALOG", False);
	netatom[NetClientList] = XInternAtom(dpy, "_NET_CLIENT_LIST", False);
	/* init cursors */
	cursor[CurNormal] = drw_cur_create(drw, XC_left_ptr);
	cursor[CurResize] = drw_cur_create(drw, XC_sizing);
	cursor[CurMove] = drw_cur_create(drw, XC_fleur);
	/* init appearance */
	scheme = ecalloc(LENGTH(colors), sizeof(Clr *));
	for (i = 0; i < LENGTH(colors); i++)
		scheme[i] = drw_scm_create(drw, colors[i], 3);
	/* init bars */
	updatebars();
	updatestatus();
	/* supporting window for NetWMCheck */
	wmcheckwin = XCreateSimpleWindow(dpy, root, 0, 0, 1, 1, 0, 0, 0);
	XChangeProperty(dpy, wmcheckwin, netatom[NetWMCheck], XA_WINDOW, 32,
		PropModeReplace, (unsigned char *) &wmcheckwin, 1);
	XChangeProperty(dpy, wmcheckwin, netatom[NetWMName], utf8string, 8,
		PropModeReplace, (unsigned char *) "dwm", 3);
	XChangeProperty(dpy, root, netatom[NetWMCheck], XA_WINDOW, 32,
		PropModeReplace, (unsigned char *) &wmcheckwin, 1);
	/* EWMH support per view */
	XChangeProperty(dpy, root, netatom[NetSupported], XA_ATOM, 32,
		PropModeReplace, (unsigned char *) netatom, NetLast);
	XDeleteProperty(dpy, root, netatom[NetClientList]);
	/* select events */
	wa.cursor = cursor[CurNormal]->cursor;
	wa.event_mask = SubstructureRedirectMask|SubstructureNotifyMask
		|ButtonPressMask|PointerMotionMask|EnterWindowMask
		|LeaveWindowMask|StructureNotifyMask|PropertyChangeMask;
	XChangeWindowAttributes(dpy, root, CWEventMask|CWCursor, &wa);
	XSelectInput(dpy, root, wa.event_mask);
	grabkeys();
	focus(NULL);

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
}

static void
handle_ipc_socket(int srv_fd) {
	int cfd;
	char buf[256];

	do {
		cfd = accept(srv_fd, NULL, NULL);
	} while (cfd < 0 && errno == EINTR);

	if (cfd < 0) {
		if (errno != EAGAIN && errno != EWOULDBLOCK)
			perror("accept");
		return;
	}

	ssize_t n;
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
