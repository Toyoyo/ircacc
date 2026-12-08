/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * menu.c - menu bar for program (.PRG/.APP) mode, built without a .RSC
 *
 * The Desk menu needs "About", a separator and six slots which the AES
 * fills with the accessory names.
 */
#include "gem.h"
#include "irc.h"

enum {
	M_ROOT, M_BAR, M_ACTIVE, M_TDESK, M_TFILE, M_SCREEN,
	M_DESK, M_ABOUT, M_SEP, M_ACC1, M_ACC6 = M_ACC1 + 5,
	M_FILE, M_QUIT, M_COUNT
};

static OBJECT tree[M_COUNT];

static void obj(short i, short next, short head, short tail, short type,
                const char *spec, short x, short y, short w, short h)
{
	OBJECT *o = &tree[i];
	o->ob_next = next;
	o->ob_head = head;
	o->ob_tail = tail;
	o->ob_type = type;
	o->ob_flags = 0;
	o->ob_state = 0;
	o->ob_spec = (long)spec;
	o->ob_x = x;
	o->ob_y = y;
	o->ob_width = w;
	o->ob_height = h;
}

void menu_install(void)
{
	short cw, ch, d, sw, sh, i;
	graf_handle(&cw, &ch, &d, &d);
	wind_get(0, WF_CURRXYWH, &d, &d, &sw, &sh);

	obj(M_ROOT, -1, M_BAR, M_SCREEN, G_IBOX, 0, 0, 0, sw, sh);
	obj(M_BAR, M_SCREEN, M_ACTIVE, M_ACTIVE, G_BOX, 0, 0, 0, sw, ch + 2);
	tree[M_BAR].ob_spec = 0x00001100L;
	obj(M_ACTIVE, M_BAR, M_TDESK, M_TFILE, G_IBOX, 0, 2 * cw, 0, 12 * cw, ch + 3);
	obj(M_TDESK, M_TFILE, -1, -1, G_TITLE, " Desk ", 0, 0, 6 * cw, ch + 3);
	obj(M_TFILE, M_ACTIVE, -1, -1, G_TITLE, " File ", 6 * cw, 0, 6 * cw, ch + 3);
	obj(M_SCREEN, M_ROOT, M_DESK, M_FILE, G_IBOX, 0, 0, ch + 3, sw, 19 * ch);

	obj(M_DESK, M_FILE, M_ABOUT, M_ACC6, G_BOX, 0, 2 * cw, 0, 20 * cw, 8 * ch);
	tree[M_DESK].ob_spec = 0x00FF1100L;
	obj(M_ABOUT, M_SEP, -1, -1, G_STRING, "  About IRCACC...  ", 0, 0, 20 * cw, ch);
	obj(M_SEP, M_ACC1, -1, -1, G_STRING, "--------------------", 0, ch, 20 * cw, ch);
	tree[M_SEP].ob_state = DISABLED;
	for (i = 0; i < 6; i++)
		obj(M_ACC1 + i, i < 5 ? M_ACC1 + i + 1 : M_DESK, -1, -1, G_STRING,
		    "  Desk Accessory   ", 0, (2 + i) * ch, 20 * cw, ch);

	obj(M_FILE, M_SCREEN, M_QUIT, M_QUIT, G_BOX, 0, 8 * cw, 0, 12 * cw, ch);
	tree[M_FILE].ob_spec = 0x00FF1100L;
	obj(M_QUIT, M_FILE, -1, -1, G_STRING, "  Quit   ^Q ", 0, 0, 12 * cw, ch);
	tree[M_QUIT].ob_flags = LASTOB;

	menu_bar(tree, 1);
}

void menu_remove(void)
{
	menu_bar(tree, 0);
}

/* MN_SELECTED */
void menu_selected(short title, short item)
{
	if (item == M_ABOUT)
		form_alert(1, "[1][" IRCACC_VERSION "|IRC client for Atari TOS|"
		              "and STinG, irssi style.|Type /help in the window.][ OK ]");
	else if (item == M_QUIT)
		cmd_input("/quit");
	menu_tnormal(tree, title, 1);
}
