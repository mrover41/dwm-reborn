#pragma once

#include <X11/X.h>

typedef struct Layout Layout;
typedef struct Client Client;

typedef struct Monitor Monitor;
struct Monitor {
	char ltsymbol[16];
	float mfact;
	int nmaster;
	int num;
	int by;               /* bar geometry */
	int mx, my, mw, mh;   /* screen size */
	int wx, wy, ww, wh;   /* window area  */
	unsigned int seltags;
	unsigned int sellt;
	unsigned int tagset[2];
	int showbar;
	int topbar;
	Client *clients;
	Client *sel;
	Client *stack;
	Monitor *next;
	Window barwin;
	const Layout *lt[2];
};

struct Client {
	char name[256];
	float mina, maxa;
	int x, y, w, h;
	int oldx, oldy, oldw, oldh;
	int basew, baseh, incw, inch, maxw, maxh, minw, minh, hintsvalid;
	int bw, oldbw;
	unsigned int tags;
	int isfixed, isfloating, isurgent, neverfocus, oldstate, isfullscreen;
	Client *next;
	Client *snext;
	Monitor *mon;
	Window win;

	void (*layout_destroy)(Client *); //TODO: mayby it`s must be refactored
};

struct Layout {
	const char *symbol;
	void (*arrange)(Monitor *);

	/*can be NULL for default*/
	void (*attach)(Client *);
	void (*push_focus)(Client *);
	void (*detach)(Client *);
	void (*detachstack)(Client *);
	void (*pop)(Client *);
	void (*restack)(Monitor *);
	void (*showhide)(Client *c);
};
