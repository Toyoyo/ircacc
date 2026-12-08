/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * IRCACC - an irssi-like IRC client desk accessory for Atari TOS + STinG
 * Copyright (C) 2026 Toyoyo Toyo
 *
 * Memory note: as an accessory we must never Malloc() after the first
 * AES event call (the block would belong to the running application and
 * vanish when it terminates), so everything is allocated here, once.
 */
#include <string.h>
#include <mint/osbind.h>
#include "gem.h"
#include "irc.h"

char app_quit;

long _stksize = 8192;    /* STinG resolve() runs on our stack */

int main(void)
{
	short apid, i, ks, key, ev;
	short msg[8];
	char *pool;
	unsigned long per, sbytes, boot;
	char autodone = 0, sting;

	apid = appl_init();
	cfg_globals();

	/* one pool for the server slots, scrollback buffers and nick lists
	 * (servers first: they need an even address) */
	sbytes = (unsigned long)sizeof(Server) * cfg.servers;
	per = (unsigned long)cfg.scrollback + cfg.nicklist;
	pool = (char *)Malloc(sbytes + per * cfg.maxwin);
	while (!pool && cfg.maxwin > 2) {
		cfg.maxwin--;
		pool = (char *)Malloc(sbytes + per * cfg.maxwin);
	}
	if (!pool) {
		if (_app) {
			form_alert(1, "[3][IRCACC: not enough memory][ Quit ]");
			appl_exit();
			return 1;
		}
		/* accessory: cannot work without memory, just idle */
		for (;;)
			evnt_multi(MU_MESAG, 0, msg, &ks, &key);
	}
	memset(pool, 0, sbytes);
	srv = (Server *)pool;
	nsrv = cfg.servers;
	for (i = 0; i < nsrv; i++)
		srv[i].cn = -1;
	for (i = 0; i < cfg.maxwin; i++) {
		win[i].buf = pool + sbytes + i * per;
		win[i].nicks = win[i].buf + cfg.scrollback;
	}
	cfg_load();

	sting = net_init();
	ui_init(apid);

	/* the status window, active server = first configured one */
	for (i = 0; i < nsrv && !srv[i].used; i++)
		;
	win_status(i < nsrv ? i : 0);
	cur = 0;
	win_printf(0, 0, A_BOLD IRCACC_VERSION A_BOLD " - IRC desk accessory for Atari TOS");
	win_printf(0, 0, "%u windows x %u bytes, %u server slot(s) x %u bytes. Type /help for commands.",
	           cfg.maxwin, (unsigned)per, nsrv, (unsigned)sizeof(Server));
	if (!sting)
		win_printf(0, 0, T_INFO T_ERR "STinG not found - networking disabled");
	else if (srv[win[0].srv].used)
		win_printf(0, 0, "Type /connect to connect to " A_BOLD "%s" A_BOLD
		           " (Ctrl-X: next server), /help for help.", srv[win[0].srv].name);
	if (cfg_extra)
		win_printf(0, 0, "%d more server(s) in the config: /server lists them, "
		           "/connect name loads one.", cfg_extra);

	boot = now_secs();
	if (_app) {
		graf_mouse(ARROW, 0);
		menu_install();
		ui_open();
		if (!ui_is_open())
			app_quit = 1;
	}
	while (!app_quit) {
		ev = evnt_multi(MU_MESAG | MU_TIMER | MU_KEYBD | (ui_is_open() ? MU_BUTTON : 0),
		                ui_is_open() ? cfg.poll : cfg.pollbg, msg, &ks, &key);
		if (ev & MU_MESAG)
			ui_message(msg);
		if (ev & MU_BUTTON)
			ui_button(ev_mx, ev_my, ev_clicks);
		if (ev & MU_KEYBD)
			ui_key(ks, key);
		/* let the system settle a bit before autoopen/autoconnect */
		if (!autodone && now_secs() - boot >= 3) {
			autodone = 1;
			if (cfg.autoopen && !_app)
				ui_open();
			for (i = 0; sting && i < nsrv; i++)
				if (srv[i].used && srv[i].autoconn)
					srv_connect(i);
		}
		if (sting)
			net_poll();
		ui_tick();
		ui_flush();
	}

	/* program mode: STinG connections outlive us, close them */
	for (i = 0; i < nsrv; i++)
		if (srv[i].used && srv[i].state != S_IDLE)
			srv_disconnect(i, 0);
	ui_exit();
	if (_app)
		menu_remove();
	Mfree(pool);
	appl_exit();
	return 0;
}
