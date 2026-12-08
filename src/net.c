/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * net.c - STinG TCP connections, non-blocking connect, line assembly
 */
#include <stdarg.h>
#include <string.h>
#include <mint/osbind.h>
#include <mint/cookie.h>
#include "transprt.h"
#include "gem.h"
#include "irc.h"

DRV_LIST *drivers;
TPL *tpl;

Server *srv;
short nsrv;

#define CONNECT_TIMEOUT 40
/* link check: after PING_IDLE s of silence we PING the server; the link
 * is only declared dead when PING_TRIES pings in a row, PING_WAIT s
 * apart, got nothing back. Any data received (even late, e.g. after the
 * AES kept us from running for a while) resets it. */
#define PING_IDLE      120
#define PING_WAIT       60
#define PING_TRIES       3

short net_init(void)
{
	long v;
	if (Getcookie(STIK_COOKIE_MAGIC, &v) != C_FOUND || !v)
		return 0;
	drivers = (DRV_LIST *)v;
	if (strcmp(drivers->magic, STIK_DRVR_MAGIC) != 0)
		return 0;
	tpl = (TPL *)get_dftab(TRANSPORT_DRIVER);
	return tpl != 0;
}

static void set_state(Server *s, char st)
{
	s->state = st;
	s->t_state = now_secs();
	ui_dirty_status();
}

static const char *errtext(short e)
{
	return tpl ? get_err_text(e) : "STinG not loaded";
}

static void chans_offline(short s)
{
	short i;
	for (i = 0; i < nwin; i++)
		if (win[i].srv == s && win[i].type == W_CHAN) {
			win[i].joined = 0;
			nick_clear(i);
		}
}

static void srv_lost(short s, short err)
{
	Server *S = &srv[s];
	if (S->cn >= 0) {
		TCP_close(S->cn, 0, NULL);
		S->cn = -1;
	}
	chans_offline(s);
	win_printf(win_status(s), 1, T_INFO T_ERR "Connection lost: %s", errtext(err));
	if (S->wantconn && cfg.reconnect) {
		win_printf(win_status(s), 1, T_INFO "Reconnecting in %d seconds", cfg.reconnect);
		set_state(S, S_WAIT);
	} else
		set_state(S, S_IDLE);
}

short srv_connect(short s)
{
	Server *S = &srv[s];
	short r;
	uint32 ip;
	char *real = NULL;

	if (!tpl) {
		win_printf(win_status(s), 1, T_INFO T_ERR "STinG is not loaded");
		return 0;
	}
	if (S->state != S_IDLE && S->state != S_WAIT)
		return 0;
	S->wantconn = 1;
	S->rlen = 0;
	S->rskip = 0;
	S->uhlen = 0;
	S->cn = -1;
	S->nicktry = 0;
	S->pingsent = 0;
	strcpy(S->pfx_mode, "ov");
	strcpy(S->pfx_char, "@+");
	win_printf(win_status(s), 1, T_INFO "Looking up " A_BOLD "%s" A_BOLD, S->host);
	ui_flush();

	r = resolve(S->host, &real, &ip, 1);
	if (real)
		KRfree(real);
	if (r <= 0) {
		win_printf(win_status(s), 1, T_INFO T_ERR "Unable to resolve %s: %s", S->host, errtext(r));
		set_state(S, cfg.reconnect ? S_WAIT : S_IDLE);
		return 0;
	}
	win_printf(win_status(s), 1, T_INFO "Connecting to %s [%u.%u.%u.%u] port %u", S->host,
	           (unsigned)(ip >> 24) & 255, (unsigned)(ip >> 16) & 255,
	           (unsigned)(ip >> 8) & 255, (unsigned)ip & 255, S->port);
	r = TCP_open(ip, S->port, 0, 2048);
	if (r < 0) {
		win_printf(win_status(s), 1, T_INFO T_ERR "Connection failed: %s", errtext(r));
		set_state(S, cfg.reconnect ? S_WAIT : S_IDLE);
		return 0;
	}
	S->cn = r;
	set_state(S, S_CONNECTING);
	return 1;
}

void srv_disconnect(short s, const char *msg)
{
	Server *S = &srv[s];
	S->wantconn = 0;
	if (S->state == S_REGISTER || S->state == S_ONLINE)
		srv_sendf(s, "QUIT :%s", msg && *msg ? msg : cfg.quitmsg);
	if (S->cn >= 0) {
		TCP_close(S->cn, 0, NULL);
		S->cn = -1;
	}
	if (S->state != S_IDLE)
		win_printf(win_status(s), 1, T_INFO "Disconnected from %s", S->host);
	chans_offline(s);
	set_state(S, S_IDLE);
}

void srv_send(short s, const char *line)
{
	static char out[LINEMAX + 8];
	Server *S = &srv[s];
	short n, r;

	if (S->cn < 0 || (S->state != S_REGISTER && S->state != S_ONLINE)) {
		win_printf(cur, 1, T_INFO T_ERR "Not connected to server");
		return;
	}
	n = atari_to_utf8(line, out, LINEMAX - 1);
	/* a CR or LF in the text would end the line early and send the rest
	 * as a command of its own (a CTCP PING echoes text from anyone) */
	for (r = 0; r < n; r++)
		if (out[r] == '\r' || out[r] == '\n') {
			n = r;
			break;
		}
	out[n++] = '\r';
	out[n++] = '\n';
	r = TCP_send(S->cn, out, n);
	if (r == E_OBUFFULL) {
		/* give STinG a moment to drain the buffer, then retry once */
		evnt_multi(MU_TIMER, 200, 0, &r, &r);
		r = TCP_send(S->cn, out, n);
	}
	if (r < 0 && r != E_NORMAL)
		win_printf(win_status(s), 1, T_INFO T_ERR "Send failed: %s", errtext(r));
}

void srv_sendf(short s, const char *f, ...)
{
	static char tmp[LINEMAX];
	va_list ap;
	va_start(ap, f);
	vfmt(tmp, sizeof(tmp), f, &ap);
	va_end(ap);
	srv_send(s, tmp);
}

static void srv_read(short s)
{
	static char line[LINEMAX + 2];
	Server *S = &srv[s];
	short n, budget = 4096;

	for (;;) {
		short i, start;

		n = CNbyte_count(S->cn);
		if (n == E_NODATA || n == 0)
			break;
		if (n < 0) {
			srv_lost(s, n);
			return;
		}
		if (n > LINEMAX - S->rlen)
			n = LINEMAX - S->rlen;
		n = CNget_block(S->cn, S->rbuf + S->rlen, n);
		if (n < 0) {
			if (n != E_NODATA)
				srv_lost(s, n);
			return;
		}
		S->rlen += n;
		S->t_rx = now_secs();
		S->pingsent = 0;

		start = 0;
		for (i = 0; i < S->rlen; i++) {
			if (S->rbuf[i] == '\n' && S->rskip) {
				S->rskip = 0;   /* end of an overlong line */
				start = i + 1;
			} else if (S->rbuf[i] == '\n') {
				short e = i;
				if (e > start && S->rbuf[e - 1] == '\r')
					e--;
				S->rbuf[e] = 0;
				utf8_to_atari(S->rbuf + start, line, sizeof(line));
				irc_line(s, line);
				if (S->cn < 0)          /* line handler disconnected us */
					return;
				start = i + 1;
			}
		}
		if (start == 0 && S->rlen >= LINEMAX) {
			/* overlong line: process what we have, drop the rest up
			 * to the next LF (it must not be parsed as a line) */
			if (!S->rskip) {
				S->rbuf[LINEMAX] = 0;
				utf8_to_atari(S->rbuf, line, sizeof(line));
				S->rskip = 1;
				irc_line(s, line);
				if (S->cn < 0)
					return;
			}
			start = S->rlen;
		}
		if (start) {
			memmove(S->rbuf, S->rbuf + start, S->rlen - start);
			S->rlen -= start;
		}
		budget -= n;
		if (budget <= 0)
			break;
	}
}

/* seconds since 'since'; never negative even if 'since' was taken after
 * the caller's own timestamp (reads can cross a second boundary) */
static long elapsed(unsigned long since)
{
	long d = (long)(now_secs() - since);
	return d < 0 ? 0 : d;
}

void net_poll(void)
{
	short s;
	unsigned long t = now_secs();

	for (s = 0; s < nsrv; s++) {
		Server *S = &srv[s];
		if (!S->used)
			continue;
		switch (S->state) {
		case S_CONNECTING: {
			TCPIB ib;
			short r;
			ib.request = TCPI_state;
			ib.state = TSYN_SENT;
			r = TCP_info(S->cn, &ib);
			if (r < 0 && r != E_NODATA) {
				srv_lost(s, r);
			} else if (ib.state == TESTABLISH) {
				S->t_rx = t;
				set_state(S, S_REGISTER);
				irc_connected(s);
			} else if (ib.state == TCLOSED || ib.state >= TFIN_WAIT1) {
				srv_lost(s, E_CONNECTFAIL);
			} else if (elapsed(S->t_state) > CONNECT_TIMEOUT) {
				srv_lost(s, E_CNTIMEOUT);
			}
			break;
		}
		case S_REGISTER:
		case S_ONLINE:
			srv_read(s);
			if (S->state != S_REGISTER && S->state != S_ONLINE)
				break;
			if (S->waitsecs && S->state == S_ONLINE && elapsed(S->t_wait) > S->waitsecs)
				irc_resume(s);
			if (S->pingsent ? elapsed(S->t_ping) > PING_WAIT
			                : elapsed(S->t_rx) > PING_IDLE) {
				if (S->pingsent >= PING_TRIES) {
					win_printf(win_status(s), 1, T_INFO T_ERR "No reply to %d PINGs", PING_TRIES);
					srv_lost(s, E_CNTIMEOUT);
					break;
				}
				srv_sendf(s, "PING :%s", S->host);
				S->pingsent++;
				S->t_ping = now_secs();
			}
			break;
		case S_WAIT:
			if (S->wantconn && cfg.reconnect && elapsed(S->t_state) >= cfg.reconnect)
				srv_connect(s);
			break;
		}
	}
}
