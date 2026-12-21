#include <local/focus.h>

#include <X11/Xatom.h>

#include <local/client_state.h>
#include <local/client_stack.h>
#include <local/lifecycle.h>
#include <local/geometry.h>
#include <local/client.h>
#include <local/bar.h>

#include <enums/colorscheme.h>

#include <api/util.h>
#include <macros.h>
#include <global.h>

void
focus(Client *c) {
	if (!c || !ISVISIBLE(c))
		for (c = selmon->stack; c && !ISVISIBLE(c); c = c->snext);
	if (selmon->sel && selmon->sel != c)
		unfocus(selmon->sel, 0);
	if (c) {
		if (c->mon != selmon)
			selmon = c->mon;
		if (c->isurgent)
			seturgent(c, 0);
		detachstack(c);
		push_focus(c);
		grabbuttons(c, 1);
		XSetWindowBorder(dpy, c->win, scheme[SchemeSel][ColBorder].pixel | 0xff000000UL);
		setfocus(c);
		//XWarpPointer(dpy, None, c->win, 0, 0, 0, 0, c->w / 2, c->h / 2);
	} else {
		XSetInputFocus(dpy, root, RevertToPointerRoot, CurrentTime);
		XDeleteProperty(dpy, root, netatom[NetActiveWindow]);
	}
	selmon->sel = c;
	drawbars();
}

void
setfocus(Client *c) {
	if (!c->neverfocus)
		XSetInputFocus(dpy, c->win, RevertToPointerRoot, CurrentTime);
	XChangeProperty(dpy, root, netatom[NetActiveWindow], XA_WINDOW, 32,
		PropModeReplace, (unsigned char *)&c->win, 1);
	sendevent(c, wmatom[WMTakeFocus]);
}

void
unfocus(Client *c, int setfocus) {
	if (!c)
		return;
	grabbuttons(c, 0);
	XSetWindowBorder(dpy, c->win, scheme[SchemeNorm][ColBorder].pixel | 0xff000000UL);
	if (setfocus) {
		XSetInputFocus(dpy, root, RevertToPointerRoot, CurrentTime);
		XDeleteProperty(dpy, root, netatom[NetActiveWindow]);
	}
}

void
warppointer(Client *c) {
	Monitor *m;
	int x1, y1, x2, y2;

	if (!c || !(m = c->mon))
		return;

	x1 = MAX(c->x, m->wx);
	y1 = MAX(c->y, m->wy);
	x2 = MIN(c->x + WIDTH(c), m->wx + m->ww);
	y2 = MIN(c->y + HEIGHT(c), m->wy + m->wh);

	if (x1 > x2 || y1 > y2) {
		x1 = x2 = MIN(MAX(c->x + c->w / 2, m->wx), m->wx + m->ww - 1);
		y1 = y2 = MIN(MAX(c->y + c->h / 2, m->wy), m->wy + m->wh - 1);
	}

	//if (getrootptr(&gx, &gy) && gx >= x1 && gx <= x2 && gy >= y1 && gy <= y2)
	//	return;

	XWarpPointer(dpy, None, root, 0, 0, 0, 0,
	             x1 + (x2 - x1) / 2, y1 + (y2 - y1) / 2);
}

Client *
nexttagged(Client *c) {
	Client *walked = c->mon->clients;
	for(;
		walked && (walked->isfloating || !ISVISIBLEONTAG(walked, c->tags));
		walked = walked->next
	);
	return walked;
}

Client *
nexttiled(Client *c) {
	for (; c && (c->isfloating || !ISVISIBLE(c)); c = c->next);
	return c;
}
