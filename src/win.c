/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * win.c - irssi style text windows: scrollback buffers and nick lists
 *
 * All memory comes from one pool allocated at boot (see main.c); window
 * slots keep their buffers when windows are renumbered.
 */
#include <stdarg.h>
#include <string.h>
#include <mint/osbind.h>
#include "irc.h"

Win win[MAXWIN];
short nwin;
short cur;

void ui_line_added(short w, const char *line);

/* -------------------------------------------------------------- slots */

short win_new(char type, short s, const char *name)
{
	Win *w;
	if (nwin >= cfg.maxwin)
		return -1;
	w = &win[nwin];
	w->type = type;
	w->srv = s;
	w->act = 0;
	w->joined = 0;
	w->names_done = 1;
	w->nick_ovf = 0;
	scopy(w->name, name, sizeof(w->name));
	w->topic[0] = 0;
	w->key[0] = 0;
	w->used = 0;
	w->nused = 0;
	w->scroll = 0;
	ui_dirty_status();
	return nwin++;
}

short win_find(short s, const char *name)
{
	short i;
	for (i = 0; i < nwin; i++)
		if (win[i].srv == s && win[i].type != W_STATUS &&
		    !irc_casecmp(win[i].name, name))
			return i;
	return -1;
}

/* the single status window, shared by all servers (irssi style).
 * Remembers s so the next line written there gets a [server] tag. */
static short status_tag = -1;

short win_status(short s)
{
	short i;
	status_tag = s;
	for (i = 0; i < nwin; i++)
		if (win[i].type == W_STATUS)
			return i;
	i = win_new(W_STATUS, s, "(status)");
	return i < 0 ? 0 : i;
}

static short servers_used(void)
{
	short i, n = 0;
	for (i = 0; i < nsrv; i++)
		n += srv[i].used;
	return n;
}

void win_close(short w)
{
	Win tmp;
	short i;

	if (w < 0 || w >= nwin || nwin <= 1)
		return;
	tmp = win[w];
	for (i = w; i < nwin - 1; i++)
		win[i] = win[i + 1];
	nwin--;
	win[nwin] = tmp;            /* keep buffers with the free slot */
	win[nwin].type = W_FREE;
	if (cur > w || cur >= nwin)
		cur--;
	if (cur < 0)
		cur = 0;
	win_select(cur);
}

void win_select(short w)
{
	if (w < 0 || w >= nwin)
		return;
	cur = w;
	win[w].act = 0;
	ui_title();
	ui_dirty_all();
}

void win_clear(short w)
{
	win[w].used = 0;
	win[w].scroll = 0;
	if (w == cur)
		ui_dirty_all();
}

/* ------------------------------------------------------------- layout */

/* skip one formatting code at p, return p if none */
const char *skip_code(const char *p)
{
	switch (*p) {
	case 2: case 0x0f: case 0x16: case 0x1d: case 0x1f:
		return p + 1;
	case 3:
		p++;
		if (*p >= '0' && *p <= '9') {
			p++;
			if (*p >= '0' && *p <= '9')
				p++;
			if (*p == ',' && p[1] >= '0' && p[1] <= '9') {
				p += 2;
				if (*p >= '0' && *p <= '9')
					p++;
			}
		}
		return p;
	}
	if ((unsigned char)*p < 32 && *p)
		return p + 1;           /* other control chars are invisible */
	return p;
}

/* printed width of a string, formatting codes excluded */
short vis_len(const char *p)
{
	short n = 0;
	while (*p) {
		const char *q = skip_code(p);
		if (q != p)
			p = q;
		else {
			p++;
			n++;
		}
	}
	return n;
}

/* returns start of next row; row is [p, ret) minus a trailing space */
const char *wrap_next(const char *p, short cols)
{
	const char *brk = 0;
	short n = 0;

	if (cols < 1)
		cols = 1;
	while (*p) {
		const char *q = skip_code(p);
		if (q != p) {
			p = q;
			continue;
		}
		if (n == cols) {
			if (brk)
				return brk;
			return p;
		}
		if (*p == ' ' && n > 0)
			brk = p + 1;
		n++;
		p++;
	}
	return p;
}

short wrap_indent(short cols)
{
	short ind = cfg.timestamps ? 6 : 0;
	return (cols - ind < 12) ? 0 : ind;
}

short line_rows(const char *s, short cols)
{
	short n = 1, ind = wrap_indent(cols);
	const char *p = wrap_next(s, cols);
	while (*p) {
		p = wrap_next(p, cols - ind);
		n++;
	}
	return n;
}

/* ------------------------------------------------------------- output */

void win_add(short w, short act, const char *line)
{
	static char tmp[600];
	Win *W;
	unsigned short need, size = cfg.scrollback;
	char *o = tmp;

	if (w < 0 || w >= nwin)
		w = 0;
	W = &win[w];
	if (cfg.timestamps) {
		char ts[8];
		time_str(ts);
		o += fmt(tmp, sizeof(tmp), T_TS "%s" A_RESET " ", ts);
	}
	if (W->type == W_STATUS && status_tag >= 0 && servers_used() > 1)
		o += fmt(o, sizeof(tmp) - (o - tmp), T_TS "[%s]" A_RESET " ", srv[status_tag].name);
	status_tag = -1;
	scopy(o, line, sizeof(tmp) - (o - tmp));
	need = strlen(tmp) + 1;
	if (need > size) {
		need = size;
		tmp[need - 1] = 0;
	}
	if (W->used + need > size) {
		/* drop oldest lines */
		unsigned short drop = 0;
		while (drop < W->used && W->used - drop + need > size)
			drop += strlen(W->buf + drop) + 1;
		memmove(W->buf, W->buf + drop, W->used - drop);
		W->used -= drop;
	}
	memcpy(W->buf + W->used, tmp, need);
	W->used += need;

	if (w != cur || !ui_is_open()) {
		if (act > W->act) {
			W->act = act;
			ui_dirty_status();
		}
		if (act >= 3 && cfg.beep) {
			/* at most one beep every 3 s, a flood is not a concert */
			static unsigned long t_beep;
			unsigned long t = now_ticks();
			if (t - t_beep >= 600) {
				t_beep = t;
				Bconout(2, 7);
			}
		}
	}
	ui_line_added(w, W->buf + W->used - need);
}

void win_printf(short w, short act, const char *f, ...)
{
	static char tmp[600];
	va_list ap;
	va_start(ap, f);
	vfmt(tmp, sizeof(tmp), f, &ap);
	va_end(ap);
	win_add(w, act, tmp);
}

/* ---------------------------------------------------------- nick list */
/* entries: <flags><nick>\0, flags = 0x80 | bit n set for mode pfx_mode[n] */

/* display prefix of a flags byte: the highest mode held, or ' ' */
char nick_pfxc(const Server *s, char flags)
{
	short n;
	for (n = 0; s->pfx_char[n]; n++)
		if (flags & (1 << n))
			return s->pfx_char[n];
	return ' ';
}

short nick_find(short w, const char *nick)
{
	Win *W = &win[w];
	unsigned short i = 0;
	while (i < W->nused) {
		if (!irc_casecmp(W->nicks + i + 1, nick))
			return i;
		i += strlen(W->nicks + i) + 1;
	}
	return -1;
}

void nick_add(short w, const char *nick)
{
	Win *W = &win[w];
	Server *s = &srv[W->srv];
	char fl = 0x80, *c;
	short i, len;

	if (!cfg.nicklist)
		return;
	/* NAMES may give several prefixes (multi-prefix) */
	while (*nick && (c = strchr(s->pfx_char, *nick)) != 0) {
		fl |= 1 << (c - s->pfx_char);
		nick++;
	}
	if (!*nick)
		return;
	if (w == cur)
		ui_dirty_status();
	i = nick_find(w, nick);
	if (i >= 0) {
		W->nicks[i] = fl;
		return;
	}
	len = strlen(nick) + 2;
	if (W->nused + len > cfg.nicklist) {
		W->nick_ovf = 1;
		return;
	}
	W->nicks[W->nused] = fl;
	strcpy(W->nicks + W->nused + 1, nick);
	W->nused += len;
}

short nick_del(short w, const char *nick)
{
	Win *W = &win[w];
	short i = nick_find(w, nick), len;
	if (i < 0)
		return W->nick_ovf;     /* unknown: maybe it did not fit */
	len = strlen(W->nicks + i) + 1;
	memmove(W->nicks + i, W->nicks + i + len, W->nused - i - len);
	W->nused -= len;
	return 1;
}

void nick_rename(short w, const char *old, const char *nw)
{
	Win *W = &win[w];
	short i = nick_find(w, old);
	char fl;
	if (i < 0)
		return;
	fl = W->nicks[i];
	nick_del(w, old);
	nick_add(w, nw);
	i = nick_find(w, nw);
	if (i >= 0)
		W->nicks[i] = fl;
}

void nick_mode(short w, const char *nick, char mode, char add, Server *s)
{
	Win *W = &win[w];
	char *m = strchr(s->pfx_mode, mode);
	short i = nick_find(w, nick);
	if (!m || i < 0)
		return;
	if (add)
		W->nicks[i] |= 1 << (m - s->pfx_mode);
	else
		W->nicks[i] &= ~(1 << (m - s->pfx_mode));
	if (w == cur)
		ui_dirty_status();
}

void nick_clear(short w)
{
	win[w].nused = 0;
	win[w].nick_ovf = 0;
}
