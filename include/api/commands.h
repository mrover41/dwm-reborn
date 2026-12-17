#pragma once

#include <types/args.h>

#include <X11/Xlib.h>

void incnmaster(const Arg *arg);
void killclient(const Arg *arg);
void quit(const Arg *arg);
void setlayout(const Arg *arg);
void setmfact(const Arg *arg);
void spawn(const Arg *arg);
void tag(const Arg *arg);
void tagmon(const Arg *arg);
void togglefloating(const Arg *arg);
void togglefullscr(const Arg *arg);
void toggletag(const Arg *arg);
void toggleview(const Arg *arg);
void view(const Arg *arg);
void zoom(const Arg *arg);
void shiftview(const Arg *arg);
void cyclelayout(const Arg *arg);
void dsendmsg(char *, const Arg *arg);
void set_disable_animations(Display *, Window, int);
