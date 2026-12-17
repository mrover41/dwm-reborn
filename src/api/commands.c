#include "types/args.h"
#include <api/commands.h>

#include <X11/Xlib.h>
#include <X11/Xatom.h>

#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/signal.h>

#include <api/util.h>
#include <api/monitor.h>
#include <global.h>

#include <local/bar.h>
#include <local/focus.h>
#include <local/client.h>
#include <local/xerrors.h>
#include <local/geometry.h>
#include <local/client_stack.h>
#include <local/client_state.h>

#include <macros.h>
#include <config.h>

#define TAGMASK                 ((1 << LENGTH(tags)) - 1)
#define SHCMD(cmd) { .v = (const char*[]){ "/bin/sh", "-c", cmd, NULL } }

void
incnmaster(const Arg *arg) {
	selmon->nmaster = MAX(selmon->nmaster + arg->i, 0);
	arrange(selmon);
	warppointer(selmon->sel);
}

void
killclient(const Arg *arg) {
	if (!selmon->sel)
		return;
	if (!sendevent(selmon->sel, wmatom[WMDelete])) {
		XGrabServer(dpy);
		XSetErrorHandler(xerrordummy);
		XSetCloseDownMode(dpy, DestroyAll);
		XKillClient(dpy, selmon->sel->win);
		XSync(dpy, False);
		XSetErrorHandler(xerror);
		XUngrabServer(dpy);
	}
}

void
quit(const Arg *arg) {
	running = 0;
}

void
setlayout(const Arg *arg) {
	if (!arg || !arg->v || arg->v != selmon->lt[selmon->sellt])
		selmon->sellt ^= 1;
	if (arg && arg->v)
		selmon->lt[selmon->sellt] = (Layout *)arg->v;
	strncpy(selmon->ltsymbol, selmon->lt[selmon->sellt]->symbol, sizeof selmon->ltsymbol);
	if (selmon->sel) {
		arrange(selmon);
		warppointer(selmon->sel);
	} else
		drawbar(selmon);
}

void
setmfact(const Arg *arg) {
	float f;

	if (!arg || !selmon->lt[selmon->sellt]->arrange)
		return;
	f = arg->f < 1.0 ? arg->f + selmon->mfact : arg->f - 1.0;
	if (f < 0.05 || f > 0.95)
		return;
	selmon->mfact = f;
	arrange(selmon);
	warppointer(selmon->sel);
}

void
spawn(const Arg *arg) {
	struct sigaction sa;

	if (arg->v == dmenucmd)
		dmenumon[0] = '0' + selmon->num;
	if (fork() == 0) {
		if (dpy)
			close(ConnectionNumber(dpy));
		setsid();

		sigemptyset(&sa.sa_mask);
		sa.sa_flags = 0;
		sa.sa_handler = SIG_DFL;
		sigaction(SIGCHLD, &sa, NULL);

		execvp(((char **)arg->v)[0], (char **)arg->v);
		die("dwm: execvp '%s' failed:", ((char **)arg->v)[0]);
	}
}

void
tag(const Arg *arg) {
	if (selmon->sel && arg->ui & TAGMASK) {
		selmon->sel->tags = arg->ui & TAGMASK;
		focus(NULL);
		arrange(selmon);
		warppointer(selmon->sel);
	}
}

void
tagmon(const Arg *arg) {
	if (!selmon->sel || !mons->next)
		return;
	sendmon(selmon->sel, dirtomon(arg->i));
}

void
togglefloating(const Arg *arg) {
	if (!selmon->sel)
		return;
	if (selmon->sel->isfullscreen) /* no support for fullscreen windows */
		return;
	selmon->sel->isfloating = !selmon->sel->isfloating || selmon->sel->isfixed;
	if (selmon->sel->isfloating) {
		resize(selmon->sel, selmon->sel->x, selmon->sel->y,
			selmon->sel->w, selmon->sel->h, 0);
		set_disable_animations(dpy, selmon->sel->win, 1);
		arrange(selmon);
	} else {
		set_disable_animations(dpy, selmon->sel->win, 0);
		arrange(selmon);
		warppointer(selmon->sel);
	}
}

void
togglefullscr(const Arg *arg) {
	if (selmon->sel)
		setfullscreen(selmon->sel, !selmon->sel->isfullscreen);
}

void
toggletag(const Arg *arg) {
	unsigned int newtags;

	if (!selmon->sel)
		return;
	newtags = selmon->sel->tags ^ (arg->ui & TAGMASK);
	if (newtags) {
		selmon->sel->tags = newtags;
		focus(NULL);
		arrange(selmon);
		warppointer(selmon->sel);
	}
}

void
toggleview(const Arg *arg) {
	unsigned int newtagset = selmon->tagset[selmon->seltags] ^ (arg->ui & TAGMASK);

	if (newtagset) {
		selmon->tagset[selmon->seltags] = newtagset;
		focus(NULL);
		arrange(selmon);
		warppointer(selmon->sel);
	}
}

void
view(const Arg *arg) {
	if ((arg->ui & TAGMASK) == selmon->tagset[selmon->seltags])
		return;
	selmon->seltags ^= 1; /* toggle sel tagset */
	if (arg->ui & TAGMASK)
		selmon->tagset[selmon->seltags] = arg->ui & TAGMASK;
	focus(NULL);
	arrange(selmon);
	warppointer(selmon->sel);
}

void
zoom(const Arg *arg) {
	Client *c = selmon->sel;

	if (!selmon->lt[selmon->sellt]->arrange || !c || c->isfloating)
		return;
	if (c == nexttiled(selmon->clients) && !(c = nexttiled(c->next)))
		return;
	pop(c);
}

void
shiftview(const Arg *arg) {
	Arg shifted;

	/* cycle workspaces only; the last tag is the scratchpad */
	if (arg->i > 0)
		shifted.ui = (selmon->tagset[selmon->seltags] << arg->i)
		           | (selmon->tagset[selmon->seltags] >> (LENGTH(tags) - 1 - arg->i));
	else
		shifted.ui = selmon->tagset[selmon->seltags] >> (-arg->i)
		           | selmon->tagset[selmon->seltags] << (LENGTH(tags) - 1 + arg->i);

	view(&shifted);
}

void
dsendmsg(char *msg, const Arg *arg) {
	if (strcmp(msg, "spawn") == 0)
		spawn(&(Arg) SHCMD(arg->v));
	else if (strcmp(msg, "kill") == 0)
		killclient(arg);
	else if (strcmp(msg, "die") == 0)
		die("userspace command");

	else if (strcmp(msg, "layout") == 0) {
		static size_t layout_index = 0;
		if (strcmp((const char *)arg->v, "next") == 0) {
			layout_index ++;
			if (layout_index >= layouts_len) layout_index = 0;
		} else if (strcmp((const char *)arg->v, "prev") == 0) {
			layout_index --;
			if (layout_index < 0) layout_index = layouts_len;
		}
		setlayout(&(Arg) { .v = &layouts[layout_index] });
	}
}

void set_disable_animations(Display *dpy, Window win, int disable) {
    Atom atom = XInternAtom(dpy, "_DISABLE_ANIMATIONS", False);
    unsigned long val = disable ? 1UL : 0UL;

    XChangeProperty(dpy, win, atom, XA_CARDINAL, 32,
                    PropModeReplace, (const unsigned char *)&val, 1);
    XFlush(dpy);
}
