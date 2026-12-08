/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * clip.c - the GEM clipboard: SCRAP.TXT in the folder scrp_read() names
 */
#include <string.h>
#include <mint/osbind.h>
#include "gem.h"
#include "irc.h"

static char path[160];

static long rd_bootdev(void)
{
	return *(volatile short *)0x446;
}

/* folder name without the trailing backslash; set one up if none is */
static void clip_dir(void)
{
	short n;
	path[0] = 0;
	scrp_read(path);
	if (!path[0]) {
		fmt(path, sizeof(path), "%c:\\CLIPBRD", 'A' + (short)Supexec(rd_bootdev));
		(void)Dcreate(path);
		scrp_write(path);
	}
	n = strlen(path);
	if (n > 0 && path[n - 1] == '\\')
		path[--n] = 0;
}

/* GEMDOS handle of SCRAP.TXT (< 0 on error).  create: empty the
 * clipboard first (all SCRAP.* files, by GEM convention). */
short clip_open(short create)
{
	short n;
	long fh;

	clip_dir();
	n = strlen(path);
	if (create) {
		_DTA dta, *old = Fgetdta();
		Fsetdta(&dta);
		strcpy(path + n, "\\SCRAP.*");
		if (Fsfirst(path, 0) == 0)
			do {
				strcpy(path + n + 1, dta.dta_name);
				Fdelete(path);
			} while (Fsnext() == 0);
		Fsetdta(old);
	}
	strcpy(path + n, "\\SCRAP.TXT");
	fh = create ? Fcreate(path, 0) : Fopen(path, 0);
	return fh < 0 ? -1 : (short)fh;
}
