/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * cfg.c - IRCACC.CFG parser
 *
 *   key = value        global options
 *   [server]           starts a new server block
 *
 * Any number of [server] blocks may be listed; only "servers" are loaded in
 * memory at a time. The others are found again in the file when needed
 * (/connect name, /server list), so they cost no RAM.
 *
 * The file is streamed through a small static buffer: no Malloc(), so
 * /reload is safe from an accessory while another program owns memory.
 */
#include <string.h>
#include <stdlib.h>
#include <mint/osbind.h>
#include "irc.h"

Config cfg;

static char cfg_path[128];          /* absolute path found at boot */

/* config part of a server block, staged until the block ends */
typedef struct {
	char name[32], host[64], pass[32], nick[24], altnick[24];
	char user[16], real[48], chans[128], cmds[192];
	unsigned short port;
	char autoconn;
} SrvCfg;

static Config nc;                   /* globals being parsed */
static SrvCfg sc;                   /* server block being parsed */
static char in_server;
static char reloading;
static short n_new, n_upd, n_full;
static char want_auto = -1;         /* boot passes: 1 autoconnect blocks only, 0 others */
static char listing;                /* print blocks that are not loaded */
static const char *want_name;       /* look for one block by name/host... */
static unsigned short want_port;    /* ...and port (0 any) */
static short want_slot;             /* load it there; -1 just look */
short cfg_extra;                    /* [server] blocks not loaded at boot */
static char found;                  /* 0 no, 1 host matched, 2 name matched */

static int truth(const char *v)
{
	return *v == '1' || *v == 'y' || *v == 'Y' || *v == 't' || *v == 'T' ||
	       ((v[0] == 'o' || v[0] == 'O') && (v[1] == 'n' || v[1] == 'N'));
}

static void geometry(const char *v)
{
	short *g[4];
	int i;
	g[0] = &nc.wx; g[1] = &nc.wy; g[2] = &nc.ww; g[3] = &nc.wh;
	for (i = 0; i < 4 && *v; i++) {
		*g[i] = atoi(v);
		while (*v && *v != ',')
			v++;
		if (*v == ',')
			v++;
	}
}

static void global_opt(const char *k, const char *v)
{
	if (!strcmp(k, "nick")) scopy(nc.nick, v, sizeof(nc.nick));
	else if (!strcmp(k, "altnick")) scopy(nc.altnick, v, sizeof(nc.altnick));
	else if (!strcmp(k, "user")) scopy(nc.user, v, sizeof(nc.user));
	else if (!strcmp(k, "realname")) scopy(nc.real, v, sizeof(nc.real));
	else if (!strcmp(k, "quitmsg")) scopy(nc.quitmsg, v, sizeof(nc.quitmsg));
	else if (!strcmp(k, "windows")) nc.maxwin = atoi(v);
	else if (!strcmp(k, "servers")) nc.servers = atoi(v);
	else if (!strcmp(k, "scrollback")) nc.scrollback = atoi(v);
	else if (!strcmp(k, "nicklist")) nc.nicklist = atoi(v);
	else if (!strcmp(k, "poll")) nc.poll = atoi(v);
	else if (!strcmp(k, "pollbg")) nc.pollbg = atoi(v);
	else if (!strcmp(k, "timestamps")) nc.timestamps = truth(v);
	else if (!strcmp(k, "beep")) nc.beep = truth(v);
	else if (!strcmp(k, "autoopen")) nc.autoopen = truth(v);
	else if (!strcmp(k, "reconnect")) nc.reconnect = atoi(v);
	else if (!strcmp(k, "window")) geometry(v);
}

static void server_opt(const char *k, const char *v)
{
	if (!strcmp(k, "name")) scopy(sc.name, v, sizeof(sc.name));
	else if (!strcmp(k, "host")) scopy(sc.host, v, sizeof(sc.host));
	else if (!strcmp(k, "port")) sc.port = atoi(v);
	else if (!strcmp(k, "password")) scopy(sc.pass, v, sizeof(sc.pass));
	else if (!strcmp(k, "nick")) scopy(sc.nick, v, sizeof(sc.nick));
	else if (!strcmp(k, "altnick")) scopy(sc.altnick, v, sizeof(sc.altnick));
	else if (!strcmp(k, "user")) scopy(sc.user, v, sizeof(sc.user));
	else if (!strcmp(k, "realname")) scopy(sc.real, v, sizeof(sc.real));
	else if (!strcmp(k, "channels")) scopy(sc.chans, v, sizeof(sc.chans));
	else if (!strcmp(k, "autoconnect")) sc.autoconn = truth(v);
	else if (!strcmp(k, "command")) {
		int l = strlen(sc.cmds);
		if (l + strlen(v) + 2 < sizeof(sc.cmds)) {
			strcpy(sc.cmds + l, v);
			strcat(sc.cmds, "\n");
		}
	}
}

static void defaults(void)
{
	memset(&nc, 0, sizeof(nc));
	nc.maxwin = 10;
	nc.servers = 4;
	nc.scrollback = 2048;
	nc.nicklist = 768;
	nc.poll = 100;
	nc.pollbg = 500;
	nc.timestamps = 1;
	nc.beep = 1;
	nc.reconnect = 30;
	strcpy(nc.quitmsg, "Atari ST forever");
	strcpy(nc.nick, "atarist");
	strcpy(nc.user, "atari");
	strcpy(nc.real, "Atari ST user");
}

/* globals are complete once the first [server] starts */
static void finish_globals(void)
{
	if (nc.maxwin < 2) nc.maxwin = 2;
	if (nc.maxwin > MAXWIN) nc.maxwin = MAXWIN;
	if (nc.servers < 1) nc.servers = 1;
	if (nc.servers > MAXSRV) nc.servers = MAXSRV;
	if (nc.scrollback < 512) nc.scrollback = 512;
	if (nc.scrollback > 32000) nc.scrollback = 32000;
	if (nc.nicklist > 16000) nc.nicklist = 16000;
	if (nc.poll < 20) nc.poll = 20;
	if (nc.pollbg < nc.poll) nc.pollbg = nc.poll;
	if (!nc.altnick[0])
		fmt(nc.altnick, sizeof(nc.altnick), "%s_", nc.nick);
	if (reloading) {
		/* the window pool is allocated once at boot */
		if (!want_name && !listing && (nc.maxwin != cfg.maxwin ||
		    nc.scrollback != cfg.scrollback || nc.nicklist != cfg.nicklist ||
		    nc.servers != cfg.servers))
			win_printf(cur, 1, T_INFO "servers/windows/scrollback/nicklist changes need a reboot");
		nc.maxwin = cfg.maxwin;
		nc.servers = cfg.servers;
		nc.scrollback = cfg.scrollback;
		nc.nicklist = cfg.nicklist;
	}
	cfg = nc;
}

/* copy the staged block into server slot i */
static void load_slot(short i, short is_new)
{
	Server *s = &srv[i];
	if (is_new) {
		memset(s, 0, sizeof(Server));
		s->cn = -1;
		s->used = 1;
	}
	strcpy(s->name, sc.name);
	strcpy(s->host, sc.host);
	strcpy(s->pass, sc.pass);
	strcpy(s->nick, sc.nick);
	strcpy(s->altnick, sc.altnick);
	strcpy(s->user, sc.user);
	strcpy(s->real, sc.real);
	strcpy(s->chans, sc.chans);
	strcpy(s->cmds, sc.cmds);
	s->port = sc.port;
	s->autoconn = sc.autoconn;
	s->adhoc = 0;
}

static void finish_server(void)
{
	short i, is_new = 0;

	in_server = 0;
	if (!sc.host[0])
		return;
	if (!sc.name[0]) scopy(sc.name, sc.host, sizeof(sc.name));
	if (!sc.nick[0]) strcpy(sc.nick, cfg.nick);
	if (!sc.altnick[0]) strcpy(sc.altnick, cfg.altnick);
	if (!sc.user[0]) strcpy(sc.user, cfg.user);
	if (!sc.real[0]) strcpy(sc.real, cfg.real);
	if (!sc.port) sc.port = 6667;

	if (listing) {
		for (i = 0; i < nsrv; i++)
			if (srv[i].used && !srv[i].adhoc && !irc_casecmp(srv[i].name, sc.name))
				return;
		win_printf(cur, 0, "    " A_BOLD "%s" A_BOLD " %s:%u - not loaded", sc.name, sc.host, sc.port);
		return;
	}
	if (want_name) {
		short m = !irc_casecmp(sc.name, want_name) ? 2 :
		          !irc_casecmp(sc.host, want_name) ? 1 : 0;
		if (want_port && sc.port != want_port)
			m = 0;
		if (m > found) {
			found = m;
			if (want_slot >= 0)
				load_slot(want_slot, 1);
		}
		return;
	}
	if (want_auto >= 0 && sc.autoconn != want_auto)
		return;

	/* same name: update in place, keeping the connection */
	for (i = 0; i < nsrv; i++)
		if (srv[i].used && !irc_casecmp(srv[i].name, sc.name))
			break;
	if (i == nsrv) {
		for (i = 0; i < nsrv && srv[i].used; i++)
			;
		if (i == nsrv) {
			n_full++;
			return;
		}
		is_new = 1;
	}
	load_slot(i, is_new);

	if (reloading) {
		if (is_new) {
			n_new++;
			win_printf(win_status(i), 1, T_INFO "New server " A_BOLD "%s" A_BOLD " (%s:%u)",
			           srv[i].name, srv[i].host, srv[i].port);
			if (srv[i].autoconn)
				srv_connect(i);
		} else
			n_upd++;
	}
}

static void parse_line(char *line)
{
	char *k, *v, *e;

	while (*line == ' ' || *line == '\t')
		line++;
	if (!*line || *line == '#' || *line == ';')
		return;
	if (*line == '[') {
		if (in_server)
			finish_server();
		else
			finish_globals();
		if (!strncmp(line, "[server]", 8)) {
			memset(&sc, 0, sizeof(sc));
			in_server = 1;
		} else
			in_server = 2;      /* unknown section: ignored */
		return;
	}
	k = line;
	v = strchr(line, '=');
	if (!v)
		return;
	e = v;
	*v++ = 0;
	while (e > k && (e[-1] == ' ' || e[-1] == '\t'))
		*--e = 0;
	while (*v == ' ' || *v == '\t')
		v++;
	e = v + strlen(v);
	while (e > v && (e[-1] == ' ' || e[-1] == '\t'))
		*--e = 0;
	for (e = k; *e; e++)
		if (*e >= 'A' && *e <= 'Z')
			*e += 32;
	if (in_server == 1)
		server_opt(k, v);
	else if (!in_server)
		global_opt(k, v);
}

/* open the config: at boot search the usual places and remember the
 * absolute path; on reload use that path */
static long cfg_open(void)
{
	static const char *names[] = { "IRCACC.CFG", "\\IRCACC.CFG", "C:\\IRCACC.CFG", 0 };
	long fh;
	int i;

	if (cfg_path[0])
		return Fopen(cfg_path, 0);
	for (i = 0; names[i]; i++) {
		fh = Fopen(names[i], 0);
		if (fh < 0)
			continue;
		if (names[i][1] == ':')
			strcpy(cfg_path, names[i]);
		else {
			short d = Dgetdrv();
			cfg_path[0] = 'A' + d;
			cfg_path[1] = ':';
			cfg_path[2] = 0;
			if (names[i][0] != '\\') {
				Dgetpath(cfg_path + 2, d + 1);
				strcat(cfg_path, "\\");
			}
			strcat(cfg_path, names[i]);
			/* avoid "C:\\IRCACC.CFG" when cwd is the root */
			{
				char *p = strstr(cfg_path, "\\\\");
				if (p)
					memmove(p, p + 1, strlen(p));
			}
		}
		return fh;
	}
	return -1;
}

/* file buffers, shared by reading and /save */
static char buf[256], line[256];

/* returns 0 if the file could not be read */
static short read_file(void)
{
	long fh = cfg_open(), n;
	short ll = 0, i;

	if (fh < 0)
		return 0;
	while ((n = Fread((short)fh, sizeof(buf), buf)) > 0) {
		for (i = 0; i < n; i++) {
			char c = buf[i];
			if (c == '\n' || c == '\r') {
				line[ll] = 0;
				parse_line(line);
				ll = 0;
			} else if (ll < (short)sizeof(line) - 1)
				line[ll++] = c;
		}
	}
	line[ll] = 0;
	parse_line(line);
	Fclose((short)fh);
	return 1;
}

static void parse_all(void)
{
	defaults();
	in_server = 0;
	n_new = n_upd = n_full = 0;
	if (!read_file() && reloading) {
		win_printf(cur, 1, T_INFO T_ERR "Can't open %s", cfg_path[0] ? cfg_path : "IRCACC.CFG");
		return;
	}
	if (in_server == 1)
		finish_server();
	else if (!in_server)
		finish_globals();
}

/* boot, before the pool exists: the global options only */
void cfg_globals(void)
{
	reloading = 0;
	want_auto = 2;          /* matches no server block */
	parse_all();
	want_auto = -1;
}

/* boot, once the server slots exist: load the servers */
void cfg_load(void)
{
	short full;
	reloading = 0;
	/* autoconnect servers first, so they get a slot */
	want_auto = 1;
	parse_all();
	full = n_full;
	want_auto = 0;
	parse_all();
	want_auto = -1;
	cfg_extra = full + n_full;
}

void cfg_reload(void)
{
	reloading = 1;
	parse_all();
	reloading = 0;
	win_printf(cur, 1, T_INFO "Reloaded %s: %d new, %d updated server(s)%s", cfg_path,
	           n_new, n_upd, n_full ? ", more not loaded (see /server)" : "");
	ui_dirty_all();
}

/* find a [server] block by name (or host) and port (0: any); if slot >= 0
 * load it into that server slot. Returns 1 if found. */
short cfg_server(const char *name, unsigned short port, short slot)
{
	Config keep = cfg;
	want_name = name;
	want_port = port;
	want_slot = slot;
	found = 0;
	reloading = 1;          /* keeps the window pool settings */
	parse_all();
	reloading = 0;
	want_name = 0;
	cfg = keep;             /* globals are not reloaded by this */
	return found != 0;
}

/* /server list: the blocks that are not loaded */
void cfg_list_unloaded(void)
{
	Config keep = cfg;
	listing = 1;
	reloading = 1;
	parse_all();
	reloading = 0;
	listing = 0;
	cfg = keep;
}

/* ------------------------------------------------------------- /save */

/* /save writes the window geometry into the config.  The file is copied
 * line by line (no memory needed) with the global "window" line set;
 * without one, a commented "# window = ..." among the globals becomes it,
 * else it goes after the last global setting.  The copy then replaces
 * the file (the old one is kept as .BAK until the copy is in place). */

enum { L_OTHER, L_KEY, L_WINDOW, L_WINCOMMENT, L_SECTION };

static short line_kind(const char *p)
{
	short com = 0;
	while (*p == ' ' || *p == '\t')
		p++;
	if (*p == '[')
		return L_SECTION;
	if (*p == '#' || *p == ';') {
		com = 1;
		p++;
		while (*p == ' ' || *p == '\t')
			p++;
	}
	if (!strncmp(p, "window", 6)) {
		const char *q = p + 6;
		while (*q == ' ' || *q == '\t')
			q++;
		if (*q == '=')
			return com ? L_WINCOMMENT : L_WINDOW;
	}
	if (com || !*p)
		return L_OTHER;
	return strchr(p, '=') ? L_KEY : L_OTHER;
}

static short sv_out;                 /* output handle, -1 in the first pass */
static char sv_mode;                 /* see cfg_save */
static short sv_target;
static char sv_new[40], sv_eol[3], sv_eolset, sv_err;
static char sv_win, sv_globals, sv_pend;
static short sv_com, sv_key;
static char obuf[256];
static short on;

static void oput(const char *s, short n)
{
	if (sv_out < 0)
		return;
	while (n-- > 0) {
		if (on == (short)sizeof(obuf)) {
			if (Fwrite(sv_out, on, obuf) != on)
				sv_err = 1;
			on = 0;
		}
		obuf[on++] = *s++;
	}
}

static void sv_insert(void)
{
	oput(sv_new, strlen(sv_new));
	oput(sv_eol, strlen(sv_eol));
}

/* a line is complete (its end not written yet) */
static void sv_done(short idx, const char *line, short ll, char full)
{
	short k = full ? L_OTHER : line_kind(line);
	if (k == L_SECTION)
		sv_globals = 0;
	if (sv_out < 0) {
		if (sv_globals) {
			if (k == L_WINDOW)
				sv_win = 1;
			else if (k == L_WINCOMMENT && sv_com < 0)
				sv_com = idx;
			else if (k == L_KEY)
				sv_key = idx;
		}
		return;
	}
	if (sv_globals && ((sv_mode == 0 && k == L_WINDOW) || (sv_mode == 1 && idx == sv_target)))
		oput(sv_new, strlen(sv_new));
	else if (!full)
		oput(line, ll);
	if (sv_mode == 2 && idx == sv_target)
		sv_pend = 1;
}

/* one pass over the file: look at the global lines (first pass) or copy
 * the file to sv_out with the window line set (second pass) */
static void sv_pass(short fh)
{
	long n;
	short i, ll = 0, idx = 0;
	char prev = 0, full = 0, c;

	sv_globals = 1;
	sv_pend = sv_mode == 3;
	while ((n = Fread(fh, sizeof(buf), buf)) > 0) {
		for (i = 0; i < n; i++) {
			c = buf[i];
			if (c == '\n' && prev == '\r') {    /* second half of a CR LF */
				if (!sv_eolset) {
					strcpy(sv_eol, "\r\n");
					sv_eolset = 1;
				}
				oput(&c, 1);
				prev = 0;
				continue;
			}
			prev = c;
			if (sv_pend) {
				sv_insert();
				sv_pend = 0;
			}
			if (c == '\r' || c == '\n') {
				if (c == '\n' && !sv_eolset) {
					strcpy(sv_eol, "\n");
					sv_eolset = 1;
				}
				line[ll] = 0;
				sv_done(idx++, line, ll, full);
				ll = full = 0;
				oput(&c, 1);
			} else if (full)
				oput(&c, 1);
			else if (ll == (short)sizeof(line) - 1) {
				/* too long for a setting: pass it through */
				oput(line, ll);
				oput(&c, 1);
				full = 1;
				ll = 0;
			} else
				line[ll++] = c;
		}
	}
	if (ll || full) {                   /* last line without a line end */
		line[ll] = 0;
		sv_done(idx, line, ll, full);
		if (sv_pend)
			oput(sv_eol, strlen(sv_eol));
	}
	if (sv_pend)
		sv_insert();
}

void cfg_save(short x, short y, short w, short h)
{
	char tmp[132], bak[132], *dot;
	long fh, oh;

	if (!cfg_path[0]) {
		win_printf(cur, 1, T_INFO T_ERR "No IRCACC.CFG was found at boot");
		return;
	}
	fh = Fopen(cfg_path, 0);
	if (fh < 0) {
		win_printf(cur, 1, T_INFO T_ERR "Can't open %s", cfg_path);
		return;
	}
	fmt(sv_new, sizeof(sv_new), "window     = %d,%d,%d,%d", x, y, w, h);

	/* first pass: where does the line go */
	strcpy(sv_eol, "\r\n");
	sv_eolset = sv_win = 0;
	sv_com = sv_key = -1;
	sv_out = -1;
	sv_mode = 0;
	sv_pass((short)fh);
	if (sv_win)
		sv_mode = 0;                    /* replace the window line(s) */
	else if (sv_com >= 0) {
		sv_mode = 1;                    /* replace the commented example */
		sv_target = sv_com;
	} else if (sv_key >= 0) {
		sv_mode = 2;                    /* after the last global setting */
		sv_target = sv_key;
	} else
		sv_mode = 3;                    /* at the start */

	/* second pass: write the copy */
	scopy(tmp, cfg_path, sizeof(tmp) - 4);
	dot = strrchr(tmp, '.');
	if (!dot || strchr(dot, '\\'))
		dot = tmp + strlen(tmp);
	strcpy(bak, tmp);
	strcpy(dot, ".$$$");
	strcpy(bak + (dot - tmp), ".BAK");
	oh = Fcreate(tmp, 0);
	if (oh < 0) {
		Fclose((short)fh);
		win_printf(cur, 1, T_INFO T_ERR "Can't create %s", tmp);
		return;
	}
	Fseek(0, (short)fh, 0);
	sv_out = (short)oh;
	on = 0;
	sv_err = 0;
	sv_pass((short)fh);
	if (on && Fwrite(sv_out, on, obuf) != on)
		sv_err = 1;
	sv_out = -1;
	Fclose((short)oh);
	Fclose((short)fh);
	if (sv_err) {
		Fdelete(tmp);
		win_printf(cur, 1, T_INFO T_ERR "Can't write %s (disk full?)", tmp);
		return;
	}
	Fdelete(bak);
	if (Frename(0, cfg_path, bak) < 0) {
		Fdelete(tmp);
		win_printf(cur, 1, T_INFO T_ERR "Can't rename %s", cfg_path);
		return;
	}
	if (Frename(0, tmp, cfg_path) < 0) {
		(void)Frename(0, bak, cfg_path);
		win_printf(cur, 1, T_INFO T_ERR "Can't rename %s", tmp);
		return;
	}
	Fdelete(bak);
	cfg.wx = x;
	cfg.wy = y;
	cfg.ww = w;
	cfg.wh = h;
	win_printf(cur, 1, T_INFO "Saved window %d,%d,%d,%d to %s", x, y, w, h, cfg_path);
}
