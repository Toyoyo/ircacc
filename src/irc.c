/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * irc.c - IRC protocol handling and user commands
 */
#include <string.h>
#include <stdlib.h>
#include "irc.h"

#define MAXARG 16

static char join_switch[NAMELEN];        /* switch to this channel when joined */
static char join_key[24];           /* and the key given with it */

/* ------------------------------------------------------------ helpers */

static void nick_of(const char *prefix, char *nick, int size)
{
	int i = 0;
	if (prefix)
		while (prefix[i] && prefix[i] != '!' && i < size - 1) {
			nick[i] = prefix[i];
			i++;
		}
	nick[i] = 0;
}

static const char *host_of(const char *prefix)
{
	const char *p = prefix ? strchr(prefix, '!') : 0;
	return p ? p + 1 : "";
}

static int is_me(Server *S, const char *nick)
{
	return !irc_casecmp(S->me, nick);
}

/* window for output that belongs to server s but no particular target */
static short active_win(short s)
{
	return (win[cur].srv == s && win[cur].type != W_STATUS) ? cur : win_status(s);
}

/* names that don't fit a window name get no window: truncated, they
 * would name another channel or nick */
static int name_fits(const char *name)
{
	return strlen(name) < sizeof(win[0].name);
}

static short chan_win(short s, const char *chan, int create)
{
	short w = win_find(s, chan);
	if (w < 0 && create && name_fits(chan)) {
		w = win_new(W_CHAN, s, chan);
		if (w >= 0)
			win[w].joined = 1;
	}
	return w;
}

static short query_win(short s, const char *nick, int create)
{
	short w = win_find(s, nick);
	if (w < 0 && create && name_fits(nick))
		w = win_new(W_QUERY, s, nick);
	return w;
}

static char nick_pfx(short w, const char *nick)
{
	short i;
	if (w < 0 || win[w].type != W_CHAN)
		return ' ';
	i = nick_find(w, nick);
	return i >= 0 ? nick_pfxc(&srv[win[w].srv], win[w].nicks[i]) : ' ';
}

/* av[from..ac-1] joined with spaces, cut to fit out */
static void join_args(char *out, int size, char **av, int from, int ac)
{
	int n = 0;
	out[0] = 0;
	for (; from < ac && n < size - 1; from++) {
		if (n)
			out[n++] = ' ';
		scopy(out + n, av[from], size - n);
		n += strlen(out + n);
	}
}

/* "<@nick> " in irssi style, pfx char omitted if none */
static void fmt_nick(char *out, int size, char pfx, const char *nick, int own)
{
	char p[2];
	p[0] = pfx;
	p[1] = 0;
	if (pfx == ' ')
		p[0] = 0;
	fmt(out, size, own ? "<%s" A_BOLD "%s" A_BOLD ">" : "<%s%s>", p, nick);
}

/* ---------------------------------------------------------- connected */

void irc_connected(short s)
{
	Server *S = &srv[s];
	win_printf(win_status(s), 1, T_INFO "Connection to %s established", S->host);
	if (S->pass[0])
		srv_sendf(s, "PASS %s", S->pass);
	scopy(S->me, S->nick, sizeof(S->me));
	srv_sendf(s, "NICK %s", S->me);
	srv_sendf(s, "USER %s 0 * :%s", S->user, S->real);
}

/* run the "command =" lines from S->cmdpos; a "/wait N" stops there and
 * returns 1, net_poll calls irc_resume N seconds later */
static int run_cmds(short s)
{
	static char line[200];
	Server *S = &srv[s];
	const char *p = S->cmds + S->cmdpos;
	short save = cur, i, st = win_status(s), act = win[st].srv;
	int paused = 0;

	/* commands act as if typed in the status window with s active */
	cur = st;
	win[st].srv = s;
	while (*p) {
		i = 0;
		while (*p && *p != '\n' && i < (short)sizeof(line) - 1)
			line[i++] = *p++;
		line[i] = 0;
		if (*p == '\n')
			p++;
		if (!irc_ncasecmp(line, "/wait", 5) && (line[5] == ' ' || !line[5])) {
			i = atoi(line + 5);
			S->waitsecs = i < 1 ? 1 : i > 60 ? 60 : i;
			S->t_wait = now_secs();
			S->cmdpos = p - S->cmds;
			win_printf(st, 1, T_INFO "Waiting %d s", S->waitsecs);
			paused = 1;
			break;
		}
		if (line[0] == '/')
			cmd_input(line);
		else if (line[0])
			srv_send(s, line);
	}
	win[st].srv = act;
	cur = save < nwin ? save : 0;
	return paused;
}

/* is chan in the autojoin list "#a,#b keya,keyb"? */
static int in_autojoin(const char *list, const char *chan)
{
	char one[NAMELEN];
	short n;
	while (*list && *list != ' ') {
		for (n = 0; *list && *list != ',' && *list != ' '; list++)
			if (n < (short)sizeof(one) - 1)
				one[n++] = *list;
		one[n] = 0;
		if (!irc_casecmp(one, chan))
			return 1;
		if (*list == ',')
			list++;
	}
	return 0;
}

static void autojoin(short s)
{
	Server *S = &srv[s];
	short i;

	if (S->chans[0])
		srv_sendf(s, "JOIN %s", S->chans);
	/* rejoin channels whose windows are still open after a reconnect */
	for (i = 0; i < nwin; i++)
		if (win[i].srv == s && win[i].type == W_CHAN && !win[i].joined &&
		    !in_autojoin(S->chans, win[i].name))
			srv_sendf(s, win[i].key[0] ? "JOIN %s %s" : "JOIN %s", win[i].name, win[i].key);
}

/* the rest of the commands, then the joins */
void irc_resume(short s)
{
	srv[s].waitsecs = 0;
	if (!run_cmds(s))
		autojoin(s);
}

static void welcome(short s)
{
	srv[s].state = S_ONLINE;
	ui_dirty_status();
	srv[s].cmdpos = 0;
	irc_resume(s);
}

/* ------------------------------------------------------------- CTCP */

static unsigned long ctcp_t;
static short ctcp_n;

static void ctcp(short s, const char *nick, const char *target, char *text)
{
	char *e = strchr(text, 1), *arg;
	unsigned long t_now = now_secs();
	short w;
	if (e)
		*e = 0;
	arg = strchr(text, ' ');
	if (arg)
		*arg++ = 0;
	else
		arg = "";

	if (!strcmp(text, "ACTION")) {
		short hili = word_match(arg, srv[s].me) != 0;
		if (is_chan(target))
			w = chan_win(s, target, 1);
		else
			w = query_win(s, nick, 1);
		if (w < 0)
			w = win_status(s);
		win_printf(w, (hili || !is_chan(target)) ? 3 : 2,
		           "%s * %s" A_RESET " %s", hili ? T_HILI : T_ACTION, nick, arg);
		return;
	}
	/* at most 3 replies per 10 s (all servers), so a CTCP flood
	 * can't get us kicked off for excess flood */
	if (t_now - ctcp_t >= 10) {
		ctcp_t = t_now;
		ctcp_n = 0;
	}
	if (ctcp_n < 3) {
		ctcp_n++;
		if (!strcmp(text, "VERSION"))
			srv_sendf(s, "NOTICE %s :\001VERSION " IRCACC_VERSION " - Atari ST GEM Accessory Client\001", nick);
		else if (!strcmp(text, "PING"))
			srv_sendf(s, "NOTICE %s :\001PING %s\001", nick, arg);
		else if (!strcmp(text, "TIME")) {
			char ts[8];
			time_str(ts);
			srv_sendf(s, "NOTICE %s :\001TIME %s\001", nick, ts);
		} else
			ctcp_n--;       /* no reply sent */
	}
	win_printf(active_win(s), 1, T_INFO "CTCP " A_BOLD "%s" A_BOLD "%s%s from " T_NICK "%s" A_RESET,
	           text, *arg ? " " : "", arg, nick);
}

/* ------------------------------------------------------------- events */

static void ev_privmsg(short s, const char *nick, const char *prefix, char **av, int ac)
{
	Server *S = &srv[s];
	char nk[48];
	const char *target = av[0];
	char *text = ac > 1 ? av[1] : "";
	short w, hili;

	if (*text == 1) {
		ctcp(s, nick, target, text + 1);
		return;
	}
	if (!strchr(prefix ? prefix : "", '!') && !is_chan(target) && !is_me(S, target)) {
		win_printf(win_status(s), 1, "%s", text);
		return;
	}
	hili = word_match(text, S->me) != 0;
	if (is_chan(target)) {
		w = chan_win(s, target, 1);
		if (w < 0)
			w = win_status(s);
		fmt_nick(nk, sizeof(nk), nick_pfx(w, nick), nick, 0);
		if (hili)
			win_printf(w, 3, T_HILI "%s" A_RESET " %s", nk, text);
		else
			win_printf(w, 2, "%s %s", nk, text);
	} else {
		w = query_win(s, nick, 1);
		if (w < 0) {
			w = win_status(s);
			win_printf(w, 3, T_HILI "*%s*" A_RESET " %s", nick, text);
		} else
			win_printf(w, 3, "<%s> %s", nick, text);
	}
}

static void ev_notice(short s, const char *nick, const char *prefix, char **av, int ac)
{
	Server *S = &srv[s];
	const char *target = av[0];
	char *text = ac > 1 ? av[1] : "";
	short w;

	if (!prefix || !strchr(prefix, '!')) {
		win_printf(win_status(s), 1, T_NOTICE "!%s" A_RESET " %s", prefix ? prefix : S->host, text);
		return;
	}
	if (*text == 1) {
		char *e;
		text++;
		e = strchr(text, 1);
		if (e)
			*e = 0;
		win_printf(active_win(s), 1, T_INFO "CTCP reply from " T_NICK "%s" A_RESET ": %s", nick, text);
		return;
	}
	if (is_chan(target)) {
		w = chan_win(s, target, 0);
		win_printf(w >= 0 ? w : win_status(s), 2, T_NOTICE "-%s:%s-" A_RESET " %s", nick, target, text);
	} else {
		w = query_win(s, nick, 0);
		if (w < 0)
			w = active_win(s);
		win_printf(w, 3, T_NOTICE "-%s(" A_RESET "%s" T_NOTICE ")-" A_RESET " %s",
		           nick, host_of(prefix), text);
	}
}

static void ev_join(short s, const char *nick, const char *prefix, char **av)
{
	Server *S = &srv[s];
	const char *chan = av[0];
	short w;

	if (is_me(S, nick)) {
		S->uhlen = strlen(host_of(prefix));
		w = chan_win(s, chan, 1);
		if (w < 0) {
			win_printf(win_status(s), 1, T_INFO T_ERR "%s for %s", name_fits(chan) ?
			           "No free window (raise windows= in IRCACC.CFG)" : "Channel name too long", chan);
			srv_sendf(s, "PART %s", chan);
			return;
		}
		win[w].joined = 1;
		win[w].names_done = 1;
		nick_clear(w);
		if (!irc_casecmp(join_switch, chan)) {
			if (join_key[0])
				scopy(win[w].key, join_key, sizeof(win[w].key));
			join_switch[0] = 0;
			win_select(w);
		}
	} else
		w = chan_win(s, chan, 0);
	if (w < 0)
		return;
	nick_add(w, nick);
	win_printf(w, 1, T_INFO T_NICK A_BOLD "%s" A_RESET " [" T_NICK "%s" A_RESET "] has joined " A_BOLD "%s",
	           nick, host_of(prefix), chan);
}

static void ev_part(short s, const char *nick, const char *prefix, char **av, int ac)
{
	Server *S = &srv[s];
	short w = chan_win(s, av[0], 0);
	if (w < 0)
		return;
	if (is_me(S, nick)) {
		win_close(w);
		return;
	}
	nick_del(w, nick);
	win_printf(w, 1, T_INFO T_NICK "%s" A_RESET " [%s] has left " A_BOLD "%s" A_BOLD " [%s]",
	           nick, host_of(prefix), av[0], ac > 1 ? av[1] : "");
}

static void ev_kick(short s, const char *nick, char **av, int ac)
{
	Server *S = &srv[s];
	short w = chan_win(s, av[0], 0);
	const char *why = ac > 2 ? av[2] : "";
	if (w < 0 || ac < 2)
		return;
	if (is_me(S, av[1])) {
		win[w].joined = 0;
		nick_clear(w);
		win_printf(w, 3, T_INFO T_ERR "You have been kicked from %s by %s [%s]", av[0], nick, why);
	} else {
		nick_del(w, av[1]);
		win_printf(w, 1, T_INFO T_NICK "%s" A_RESET " was kicked from %s by " A_BOLD "%s" A_BOLD " [%s]",
		           av[1], av[0], nick, why);
	}
}

static void ev_quit(short s, const char *nick, const char *prefix, char **av, int ac)
{
	short i;
	for (i = 0; i < nwin; i++) {
		Win *W = &win[i];
		if (W->srv != s)
			continue;
		if ((W->type == W_CHAN && nick_del(i, nick)) ||
		    (W->type == W_QUERY && !irc_casecmp(W->name, nick)))
			win_printf(i, 1, T_INFO T_NICK "%s" A_RESET " [%s] has quit [%s]",
			           nick, host_of(prefix), ac > 0 ? av[0] : "");
	}
}

static void ev_nick(short s, const char *nick, char **av)
{
	Server *S = &srv[s];
	const char *nw = av[0];
	short i, me = is_me(S, nick);

	if (me) {
		scopy(S->me, nw, sizeof(S->me));
		win_printf(win_status(s), 1, T_INFO "You're now known as " T_NICK "%s", nw);
		ui_dirty_status();
	}
	for (i = 0; i < nwin; i++) {
		Win *W = &win[i];
		if (W->srv != s)
			continue;
		if (W->type == W_CHAN && (nick_find(i, nick) >= 0 || W->nick_ovf || me)) {
			nick_rename(i, nick, nw);
			if (me)
				win_printf(i, 1, T_INFO "You're now known as " T_NICK "%s", nw);
			else
				win_printf(i, 1, T_INFO T_NICK "%s" A_RESET " is now known as " T_NICK "%s", nick, nw);
		} else if (W->type == W_QUERY && !irc_casecmp(W->name, nick)) {
			scopy(W->name, nw, sizeof(W->name));
			win_printf(i, 1, T_INFO T_NICK "%s" A_RESET " is now known as " T_NICK "%s", nick, nw);
			if (i == cur)
				ui_title();
		}
	}
}

static void ev_mode(short s, const char *nick, char **av, int ac)
{
	Server *S = &srv[s];
	static char all[200];
	short w, argi = 2;
	char add = 1;
	const char *m;

	join_args(all, sizeof(all), av, 1, ac);
	if (!is_chan(av[0])) {
		win_printf(win_status(s), 1, T_INFO "Mode change [" A_BOLD "%s" A_BOLD "] for user %s", all, av[0]);
		return;
	}
	w = chan_win(s, av[0], 0);
	if (w < 0)
		return;
	if (ac > 1)
		for (m = av[1]; *m; m++) {
			if (*m == '+') add = 1;
			else if (*m == '-') add = 0;
			else if (strchr(S->pfx_mode, *m)) {
				if (argi < ac)
					nick_mode(w, av[argi++], *m, add, S);
			} else if (*m == 'k') {
				if (!add)
					win[w].key[0] = 0;
				else if (argi < ac)
					scopy(win[w].key, av[argi], sizeof(win[w].key));
				argi++;
			} else if (strchr("beI", *m) || (add && strchr("lfj", *m)))
				argi++;
		}
	win_printf(w, 1, T_INFO "mode/" T_NICK "%s" A_RESET " [%s] by " A_BOLD "%s", av[0], all, nick);
}

static void isupport(Server *S, char **av, int ac)
{
	short i;
	for (i = 1; i < ac; i++)
		if (!strncmp(av[i], "PREFIX=(", 8)) {
			char *p = av[i] + 8, *q = strchr(p, ')');
			short n;
			if (!q)
				continue;
			n = q - p;
			if (n > 7)
				n = 7;
			memcpy(S->pfx_mode, p, n);
			S->pfx_mode[n] = 0;
			scopy(S->pfx_char, q + 1, n + 1);
		}
}

static void numeric(short s, int num, char **av, int ac)
{
	Server *S = &srv[s];
	static char rest[LINEMAX];
	short w;

	switch (num) {
	case 1:
		if (ac > 0)
			scopy(S->me, av[0], sizeof(S->me));
		break;              /* welcome() after the text is shown */
	case 5:
		isupport(S, av, ac);
		return;             /* not interesting to show */
	case 396:                   /* displayed host changed; user unknown */
		if (ac > 1)
			S->uhlen = 11 + strlen(av[1]);
		break;
	case 432:
	case 433:
	case 436:
		if (S->state == S_REGISTER) {
			if (S->nicktry == 0)
				scopy(S->me, S->altnick, sizeof(S->me));
			else {
				int l = strlen(S->me);
				if (l > 8)
					l = 8;
				S->me[l] = 0;
				fmt(S->me + l, 4, "%d", S->nicktry);
			}
			S->nicktry++;
			win_printf(win_status(s), 1, T_INFO "Nick in use, trying " A_BOLD "%s", S->me);
			srv_sendf(s, "NICK %s", S->me);
			return;
		}
		break;
	case 332:                   /* topic */
		if (ac > 2 && (w = chan_win(s, av[1], 0)) >= 0) {
			scopy(win[w].topic, av[2], sizeof(win[w].topic));
			win_printf(w, 1, T_INFO "Topic for " A_BOLD "%s" A_BOLD ": %s", av[1], av[2]);
			if (w == cur)
				ui_dirty_topic();
			return;
		}
		break;
	case 333:
		if (ac > 2 && (w = chan_win(s, av[1], 0)) >= 0) {
			char nk[40];
			nick_of(av[2], nk, sizeof(nk));
			win_printf(w, 1, T_INFO "Topic set by " A_BOLD "%s", nk);
			return;
		}
		break;
	case 353:                   /* names */
		if (ac > 3 && (w = chan_win(s, av[2], 0)) >= 0) {
			char *p = av[3], *e;
			if (win[w].names_done) {
				nick_clear(w);
				win[w].names_done = 0;
			}
			win_printf(w, 1, T_INFO "Users " A_BOLD "%s" A_BOLD ": %s", av[2], av[3]);
			while (*p) {
				while (*p == ' ')
					p++;
				e = p;
				while (*e && *e != ' ')
					e++;
				if (*e)
					*e++ = 0;
				if (*p)
					nick_add(w, p);
				p = e;
			}
			return;
		}
		break;
	case 366:
		if (ac > 1 && (w = chan_win(s, av[1], 0)) >= 0) {
			short n = 0;
			unsigned short o = 0;
			while (o < win[w].nused) {
				o += strlen(win[w].nicks + o) + 1;
				n++;
			}
			win[w].names_done = 1;
			win_printf(w, 1, T_INFO A_BOLD "%s" A_BOLD ": Total of %d nicks%s", av[1], n,
			           win[w].nick_ovf ? " (list full)" : "");
			return;
		}
		break;
	case 324:
		if (ac > 2 && (w = chan_win(s, av[1], 0)) >= 0) {
			const char *m;
			short a = 3;
			for (m = av[2]; *m; m++)
				if (*m == 'k' && a < ac && strcmp(av[a], "*"))
					scopy(win[w].key, av[a++], sizeof(win[w].key));
				else if (strchr("klfj", *m))
					a++;
			win_printf(w, 1, T_INFO "Mode/" T_NICK "%s" A_RESET " [%s]", av[1], av[2]);
			return;
		}
		break;
	case 329:
	case 315:               /* end of WHO */
		return;
	case 331:
		if (ac > 1 && (w = chan_win(s, av[1], 0)) >= 0) {
			win_printf(w, 1, T_INFO "No topic set for " A_BOLD "%s", av[1]);
			return;
		}
		break;
	}

	/* generic: show params after our nick; for the user count numerics
	 * (265/266) the trailing text already says it all */
	join_args(rest, sizeof(rest), av, ((num == 265 || num == 266) && ac > 1) ? ac - 1 : 1, ac);
	if (num < 100 || (num >= 250 && num < 300) || (num >= 371 && num <= 376))
		w = win_status(s);
	else
		w = active_win(s);
	if (num >= 400)
		win_printf(w, 1, T_INFO T_ERR "%s", rest);
	else
		win_printf(w, 1, T_INFO "%s", rest);
	if (num == 1)
		welcome(s);
}

void irc_line(short s, char *line)
{
	Server *S = &srv[s];
	char *prefix = 0, *cmd, *av[MAXARG], *p = line;
	char nick[48];
	int ac = 0;

	if (*p == ':') {
		prefix = ++p;
		while (*p && *p != ' ')
			p++;
		if (*p)
			*p++ = 0;
	}
	while (*p == ' ')
		p++;
	cmd = p;
	while (*p && *p != ' ')
		p++;
	if (*p)
		*p++ = 0;
	while (*p && ac < MAXARG) {
		while (*p == ' ')
			p++;
		if (!*p)
			break;
		if (*p == ':') {
			av[ac++] = p + 1;
			break;
		}
		av[ac++] = p;
		while (*p && *p != ' ')
			p++;
		if (*p)
			*p++ = 0;
	}
	if (!*cmd)
		return;
	nick_of(prefix, nick, sizeof(nick));
	if (!nick[0])
		scopy(nick, S->host, sizeof(nick));

	if (cmd[0] >= '0' && cmd[0] <= '9') {
		numeric(s, atoi(cmd), av, ac);
		return;
	}
	if (!strcmp(cmd, "PING")) {
		srv_sendf(s, "PONG :%s", ac ? av[0] : "");
		return;
	}
	if (!strcmp(cmd, "PONG"))
		return;
	if (!strcmp(cmd, "PRIVMSG") && ac >= 1) ev_privmsg(s, nick, prefix, av, ac);
	else if (!strcmp(cmd, "NOTICE") && ac >= 1) ev_notice(s, nick, prefix, av, ac);
	else if (!strcmp(cmd, "JOIN") && ac >= 1) ev_join(s, nick, prefix, av);
	else if (!strcmp(cmd, "PART") && ac >= 1) ev_part(s, nick, prefix, av, ac);
	else if (!strcmp(cmd, "KICK") && ac >= 2) ev_kick(s, nick, av, ac);
	else if (!strcmp(cmd, "QUIT")) ev_quit(s, nick, prefix, av, ac);
	else if (!strcmp(cmd, "NICK") && ac >= 1) ev_nick(s, nick, av);
	else if (!strcmp(cmd, "MODE") && ac >= 2) ev_mode(s, nick, av, ac);
	else if (!strcmp(cmd, "TOPIC") && ac >= 1) {
		short w = chan_win(s, av[0], 0);
		if (w >= 0) {
			scopy(win[w].topic, ac > 1 ? av[1] : "", sizeof(win[w].topic));
			win_printf(w, 1, T_INFO T_NICK "%s" A_RESET " changed the topic of " A_BOLD "%s" A_BOLD " to: %s",
			           nick, av[0], ac > 1 ? av[1] : "");
			if (w == cur)
				ui_dirty_topic();
		}
	} else if (!strcmp(cmd, "INVITE") && ac >= 2) {
		win_printf(active_win(s), 3, T_INFO T_NICK "%s" A_RESET " invites you to " A_BOLD "%s", nick, av[1]);
	} else if (!strcmp(cmd, "ERROR")) {
		win_printf(win_status(s), 1, T_INFO T_ERR "ERROR %s", ac ? av[0] : "");
	} else {
		/* unknown: show raw */
		static char rest[LINEMAX];
		join_args(rest, sizeof(rest), av, 0, ac);
		win_printf(win_status(s), 1, T_INFO "%s %s %s", nick, cmd, rest);
	}
}

/* ----------------------------------------------------------- commands */

static char *next_word(char **pp)
{
	char *p = *pp, *w;
	while (*p == ' ')
		p++;
	w = p;
	while (*p && *p != ' ')
		p++;
	if (*p)
		*p++ = 0;
	while (*p == ' ')
		p++;
	*pp = p;
	return w;
}

/* find a server by name, else by host; port 0 matches any port */
static short server_by_name(const char *name, unsigned short port)
{
	short i;
	for (i = 0; i < nsrv; i++)
		if (srv[i].used && !irc_casecmp(srv[i].name, name) && (!port || port == srv[i].port))
			return i;
	for (i = 0; i < nsrv; i++)
		if (srv[i].used && !irc_casecmp(srv[i].host, name) && (!port || port == srv[i].port))
			return i;
	return -1;
}

static short need_online(short s)
{
	if (srv[s].state == S_ONLINE || srv[s].state == S_REGISTER)
		return 1;
	win_printf(cur, 1, T_INFO T_ERR "Not connected to server");
	return 0;
}

enum { K_MSG, K_ACTION, K_NOTICE };

/* Send text as PRIVMSG, ACTION or NOTICE, split in parts that fit 512
 * bytes as the server relays them to others with ":nick!user@host " in
 * front (irssi splits long messages the same way). A part ends at a
 * space if there is one in its second half. Each part is shown as sent. */
static void send_text(short s, short kind, const char *target, char *text)
{
	Server *S = &srv[s];
	short w = win_find(s, target), room;
	char nk[48];

	room = LINEMAX - 2 - (3 + strlen(S->me) + (S->uhlen ? S->uhlen : 74))
	       - (11 + u8_strlen(target)) - (kind == K_ACTION ? 9 : 0);
	if (room < 32)
		room = 32;
	do {
		char *p = text, *end, *brk = 0, c;
		short used = 0;
		while (*p && used + u8_len(*p) <= room) {
			if (*p == ' ')
				brk = p;
			used += u8_len(*p++);
		}
		end = (*p && brk && brk - text > (p - text) / 2) ? brk : p;
		c = *end;
		*end = 0;
		if (kind == K_ACTION) {
			srv_sendf(s, "PRIVMSG %s :\001ACTION %s\001", target, text);
			win_printf(cur, 0, T_ACTION " * %s" A_RESET " %s", S->me, text);
		} else if (kind == K_NOTICE) {
			srv_sendf(s, "NOTICE %s :%s", target, text);
			win_printf(cur, 0, T_NOTICE "-%s-" A_RESET " %s", target, text);
		} else {
			srv_sendf(s, "PRIVMSG %s :%s", target, text);
			if (w >= 0) {
				fmt_nick(nk, sizeof(nk), nick_pfx(w, S->me), S->me, 1);
				win_printf(w, 0, "%s %s", nk, text);
			} else
				win_printf(cur, 0, "[msg(" T_NICK "%s" A_RESET ")] %s", target, text);
		}
		*end = c;
		while (*end == ' ')
			end++;
		text = end;
	} while (*text);
}

static void say(short s, const char *target, char *text)
{
	if (need_online(s))
		send_text(s, K_MSG, target, text);
}

/* /server without arguments: list known servers, '*' marks the active
 * server of the status window */
static void list_servers(void)
{
	static const char *st[] = { "offline", "connecting", "registering",
	                            "online", "waiting to reconnect" };
	static char chans[120];
	short i, w, act = -1, any = 0;

	for (w = 0; w < nwin; w++)
		if (win[w].type == W_STATUS)
			act = win[w].srv;
	win_printf(cur, 0, T_INFO "Servers:");
	for (i = 0; i < nsrv; i++) {
		Server *S = &srv[i];
		if (!S->used)
			continue;
		any = 1;
		chans[0] = 0;
		for (w = 0; w < nwin; w++)
			if (win[w].srv == i && win[w].type == W_CHAN && win[w].joined &&
			    strlen(chans) + strlen(win[w].name) < sizeof(chans) - 2) {
				strcat(chans, " ");
				strcat(chans, win[w].name);
			}
		if (S->state == S_IDLE || S->state == S_WAIT)
			win_printf(cur, 0, "  %c " A_BOLD "%s" A_BOLD " %s:%u - %s", i == act ? '*' : ' ',
			           S->name, S->host, S->port, st[(short)S->state]);
		else
			win_printf(cur, 0, "  %c " A_BOLD "%s" A_BOLD " %s:%u - %s as " T_NICK "%s" A_RESET "%s",
			           i == act ? '*' : ' ', S->name, S->host, S->port,
			           st[(short)S->state], S->me, chans);
	}
	if (!any)
		win_printf(cur, 0, "  none - add [server] blocks to IRCACC.CFG or use /server host [port]");
	cfg_list_unloaded();
}

/* a server slot for a new server: a free one, else an idle one (ad hoc
 * first, then the one with the fewest windows, which are closed: the
 * server stays in the config and can be loaded again) */
static short free_slot(void)
{
	short s, w, best = -1, bestn = 32767;
	for (s = 0; s < nsrv; s++)
		if (!srv[s].used)
			return s;
	for (s = 0; s < nsrv; s++) {
		short n = 0;
		if (srv[s].state != S_IDLE)
			continue;
		for (w = 0; w < nwin; w++)
			if (win[w].srv == s && win[w].type != W_STATUS)
				n++;
		if (!srv[s].adhoc)
			n += 100;
		if (n < bestn) {
			best = s;
			bestn = n;
		}
	}
	if (best < 0)
		return -1;
	for (w = nwin - 1; w >= 0; w--)
		if (win[w].srv == best && win[w].type != W_STATUS)
			win_close(w);
	win_printf(win_status(best), 1, T_INFO "Unloaded " A_BOLD "%s" A_BOLD " to make room",
	           srv[best].name);
	srv[best].used = 0;
	return best;
}

static void cmd_server(char *args)
{
	char *host = next_word(&args);
	char *port = next_word(&args);
	short s, w;
	unsigned short pt;

	if (!*host) {
		/* /connect alone: connect the active server */
		s = win[cur].srv;
		if (!srv[s].used)
			win_printf(cur, 1, T_INFO "No server configured, use /connect host [port]");
		else if (srv[s].state == S_IDLE || srv[s].state == S_WAIT)
			srv_connect(s);
		else
			win_printf(cur, 1, T_INFO "Already connected to %s", srv[s].name);
		return;
	}
	pt = *port ? atoi(port) : 0;
	s = server_by_name(host, pt);
	if (s >= 0 && srv[s].state != S_IDLE && srv[s].state != S_WAIT) {
		/* already connected: just make it the active server */
		w = win_status(s);
		win[w].srv = s;
		win_select(w);
		win_printf(cur, 1, T_INFO "Already connected to %s", srv[s].name);
		return;
	}
	if (s < 0 && cfg_server(host, pt, -1)) {
		/* in the config but not loaded */
		s = free_slot();
		if (s < 0) {
			win_printf(cur, 1, T_INFO T_ERR "All %d server slots in use, /disconnect one first", nsrv);
			return;
		}
		cfg_server(host, pt, s);
	}
	if (s < 0) {
		/* new ad hoc server; "/connect name port" starts from that
		 * server's settings (nick, password...) with the other port */
		short base = server_by_name(host, 0);
		Server *S;
		s = free_slot();
		if (s < 0) {
			win_printf(cur, 1, T_INFO T_ERR "All %d server slots in use, /disconnect one first", nsrv);
			return;
		}
		S = &srv[s];
		if (base >= 0) {
			if (base != s)      /* (if its slot was reused, the data is still there) */
				*S = srv[base];
			S->autoconn = 0;
			S->chans[0] = 0;
		} else {
			memset(S, 0, sizeof(Server));
			scopy(S->host, host, sizeof(S->host));
			strcpy(S->nick, cfg.nick);
			strcpy(S->altnick, cfg.altnick);
			strcpy(S->user, cfg.user);
			strcpy(S->real, cfg.real);
		}
		S->used = 1;
		S->adhoc = 1;
		S->cn = -1;
		S->state = S_IDLE;
		S->me[0] = 0;
		S->port = pt ? pt : 6667;
		if (S->port == 6667)
			scopy(S->name, S->host, sizeof(S->name));
		else
			fmt(S->name, sizeof(S->name), "%s:%u", S->host, S->port);
	}
	srv_disconnect(s, "Changing server");
	w = win_status(s);
	win[w].srv = s;             /* becomes the active server */
	win_select(w);
	srv_connect(s);
}

/* commands for Tab completion: the ones handled above plus common
 * server commands that are passed through */
const char *cmd_names[] = {
	"admin", "away", "clear", "close", "connect", "ctcp", "deop",
	"devoice", "disconnect", "help", "info", "invite", "ison", "join",
	"kick", "kill", "knock", "leave", "links", "list", "lusers", "me",
	"mode", "motd", "msg", "names", "nick", "notice", "op", "oper",
	"part", "query", "quit", "quote", "raw", "rehash", "reload", "save",
	"server", "silence", "squit", "stats", "time", "topic", "userhost",
	"version", "voice", "wallops", "wc", "who", "whois", "whowas", "win",
	"window", 0
};

static const char *help_text[] = {
	A_BOLD "IRCACC commands" A_BOLD,
	"/server (list)  /server|/connect name|host [port]  /connect (active)",
	"/disconnect [msg]  /reload  /save (window position)",
	"/join #chan [key]  /part [#chan] [msg]  /close  /quit [msg]",
	"/msg nick text  /query nick  /me action  /notice nick text",
	"/nick newnick  /topic [text]  /names  /whois nick  /away [msg]",
	"/kick nick [why]  /op /deop /voice /devoice nick  /mode ...",
	"/ctcp nick cmd  /quote raw  /clear  /win N|next|prev  /N",
	"Keys: F1..F10 / Alt-1..0 window 1-10, Alt-Q..O 11-19, Alt-A next",
	"      active, Ctrl-X next server (status window),",
	"      Ctrl-N/P next/prev, Shift-Up/Down page, ClrHome bottom,",
	"      Up/Down history, Tab nick completion, Esc clear line",
	"Mouse: drag (or double click a word) copies, Insert pastes",
	0
};

void cmd_input(char *text)
{
	static char buf[INPUTMAX + 2];
	short s = win[cur].srv;
	Win *W = &win[cur];
	char *args, *cmd;
	const char *target = (W->type == W_CHAN || W->type == W_QUERY) ? W->name : 0;

	if (text[0] != '/' || text[1] == '/') {
		if (text[0] == '/')
			text++;
		if (!*text)
			return;
		if (!target) {
			win_printf(cur, 1, T_INFO "Not a channel or query window, try /help");
			return;
		}
		say(s, target, text);
		return;
	}

	scopy(buf, text + 1, sizeof(buf));
	args = buf;
	cmd = next_word(&args);
	{
		char *c;
		for (c = cmd; *c; c++)
			if (*c >= 'a' && *c <= 'z')
				*c -= 32;
	}

	if (cmd[0] >= '0' && cmd[0] <= '9') {
		win_select(atoi(cmd) - 1);
	} else if (!strcmp(cmd, "WIN") || !strcmp(cmd, "WINDOW")) {
		char *a = next_word(&args);
		if (!strcmp(a, "next")) win_select((cur + 1) % nwin);
		else if (!strcmp(a, "prev")) win_select((cur + nwin - 1) % nwin);
		else if (!strcmp(a, "close")) cmd_input("/close");
		else win_select(atoi(a) - 1);
	} else if (!strcmp(cmd, "HELP")) {
		short i;
		for (i = 0; help_text[i]; i++)
			win_add(cur, 0, help_text[i]);
	} else if (!strcmp(cmd, "SERVER") && (!*args || !strcmp(args, "list"))) {
		list_servers();
	} else if (!strcmp(cmd, "SERVER") || !strcmp(cmd, "CONNECT")) {
		cmd_server(args);
	} else if (!strcmp(cmd, "DISCONNECT")) {
		srv_disconnect(s, args);
	} else if (!strcmp(cmd, "QUIT")) {
		short i;
		for (i = 0; i < nsrv; i++)
			if (srv[i].used && srv[i].state != S_IDLE)
				srv_disconnect(i, args);
		if (_app)
			app_quit = 1;
	} else if (!strcmp(cmd, "RELOAD")) {
		cfg_reload();
	} else if (!strcmp(cmd, "SAVE")) {
		ui_save();
	} else if (!strcmp(cmd, "CLEAR")) {
		win_clear(cur);
	} else if (!strcmp(cmd, "CLOSE") || !strcmp(cmd, "WC")) {
		if (W->type == W_STATUS) {
			win_printf(cur, 1, T_INFO "Can't close the status window");
			return;
		}
		if (W->type == W_CHAN && W->joined && srv[s].state == S_ONLINE)
			srv_sendf(s, "PART %s", W->name);
		win_close(cur);
	} else if (!strcmp(cmd, "JOIN") || !strcmp(cmd, "J")) {
		char *ch = next_word(&args);
		char *chan = ch;
		short w;
		if (!*ch || !need_online(s))
			return;
		if (!is_chan(ch))
			*--chan = '#';  /* over the space after the command name */
		if (!strchr(chan, ',') && !name_fits(chan)) {
			win_printf(cur, 1, T_INFO T_ERR "Channel name too long (%d max)", (int)sizeof(win[0].name) - 1);
			return;
		}
		w = win_find(s, chan);
		if (w >= 0 && win[w].joined) {
			win_select(w);
			return;
		}
		scopy(join_switch, chan, sizeof(join_switch));
		scopy(join_key, args, sizeof(join_key));
		if (strchr(join_key, ' '))
			*strchr(join_key, ' ') = 0;
		srv_sendf(s, *args ? "JOIN %s %s" : "JOIN %s", chan, args);
	} else if (!strcmp(cmd, "PART") || !strcmp(cmd, "LEAVE")) {
		const char *ch = target;
		if (is_chan(args))
			ch = next_word(&args);
		if (!ch || !is_chan(ch) || !need_online(s))
			return;
		srv_sendf(s, "PART %s :%s", ch, *args ? args : cfg.quitmsg);
	} else if (!strcmp(cmd, "MSG")) {
		char *t = next_word(&args);
		if (*t && *args)
			say(s, t, args);
	} else if (!strcmp(cmd, "QUERY") || !strcmp(cmd, "Q")) {
		char *t = next_word(&args);
		short w;
		if (!*t)
			return;
		w = query_win(s, t, 1);
		if (w < 0) {
			win_printf(cur, 1, T_INFO T_ERR "No free window");
			return;
		}
		win_select(w);
		if (*args)
			say(s, t, args);
	} else if (!strcmp(cmd, "ME")) {
		if (!target || !need_online(s))
			return;
		send_text(s, K_ACTION, target, args);
	} else if (!strcmp(cmd, "NOTICE")) {
		char *t = next_word(&args);
		if (!*t || !need_online(s))
			return;
		send_text(s, K_NOTICE, t, args);
	} else if (!strcmp(cmd, "CTCP")) {
		char *t = next_word(&args);
		char *c = next_word(&args);
		char *u;
		if (!*t || !*c || !need_online(s))
			return;
		for (u = c; *u; u++)
			if (*u >= 'a' && *u <= 'z')
				*u -= 32;
		srv_sendf(s, *args ? "PRIVMSG %s :\001%s %s\001" : "PRIVMSG %s :\001%s\001", t, c, args);
	} else if (!strcmp(cmd, "NICK")) {
		if (!*args)
			return;
		if (srv[s].state == S_IDLE || srv[s].state == S_WAIT) {
			scopy(srv[s].nick, args, sizeof(srv[s].nick));
			scopy(srv[s].me, args, sizeof(srv[s].me));
			ui_dirty_status();
		} else
			srv_sendf(s, "NICK %s", args);
	} else if (!strcmp(cmd, "TOPIC")) {
		if (!target || !is_chan(target) || !need_online(s))
			return;
		if (*args)
			srv_sendf(s, "TOPIC %s :%s", target, args);
		else
			srv_sendf(s, "TOPIC %s", target);
	} else if (!strcmp(cmd, "NAMES")) {
		const char *ch = *args ? args : target;
		if (!ch || !need_online(s))
			return;
		win[cur].names_done = 1;
		srv_sendf(s, "NAMES %s", ch);
	} else if (!strcmp(cmd, "KICK")) {
		char *n = next_word(&args);
		if (!target || !is_chan(target) || !*n || !need_online(s))
			return;
		srv_sendf(s, "KICK %s %s :%s", target, n, args);
	} else if (!strcmp(cmd, "OP") || !strcmp(cmd, "DEOP") ||
	           !strcmp(cmd, "VOICE") || !strcmp(cmd, "DEVOICE")) {
		char m = (cmd[0] == 'D') ? '-' : '+';
		char l = (cmd[0] == 'V' || cmd[2] == 'V') ? 'v' : 'o';
		if (!target || !is_chan(target) || !*args || !need_online(s))
			return;
		srv_sendf(s, "MODE %s %c%c %s", target, m, l, args);
	} else if (!strcmp(cmd, "MODE")) {
		if (!need_online(s))
			return;
		if ((args[0] == '+' || args[0] == '-' || !*args) && target && is_chan(target))
			srv_sendf(s, "MODE %s %s", target, args);
		else
			srv_sendf(s, "MODE %s", args);
	} else if (!strcmp(cmd, "AWAY")) {
		if (need_online(s))
			srv_sendf(s, *args ? "AWAY :%s" : "AWAY", args);
	} else if (!strcmp(cmd, "WAIT")) {
		win_printf(cur, 1, T_INFO "/wait only works in command = lines of IRCACC.CFG");
	} else if (!strcmp(cmd, "QUOTE") || !strcmp(cmd, "RAW")) {
		if (need_online(s))
			srv_send(s, args);
	} else {
		/* unknown: pass to server as is */
		if (need_online(s))
			srv_sendf(s, *args ? "%s %s" : "%s", cmd, args);
	}
}
