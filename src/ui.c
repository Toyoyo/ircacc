/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * ui.c - the GEM window: irssi-like topic bar, text area, status bar
 *        and input line, all drawn with the VDI system font.
 */
#include <string.h>
#include <mint/osbind.h>
#include "gem.h"
#include "irc.h"

const char *wrap_next(const char *p, short cols);
const char *skip_code(const char *p);
short wrap_indent(short cols);
void ui_line_added(short w, const char *line);

#define KIND (NAME | CLOSER | FULLER | MOVER | SIZER | UPARROW | DNARROW | VSLIDE)

#define D_TOPIC  1
#define D_TEXT   2
#define D_STATUS 4
#define D_INPUT  8
#define D_SLIDER 16
#define D_ALL    (D_TOPIC | D_TEXT | D_STATUS | D_INPUT | D_SLIDER)

static short apid;
static short wh = -1;
static short cw = 8, ch = 16;       /* character cell */
static short ncolors = 2;
static GRECT work, rtopic, rtext, rstatus, rinput;
static short cols = 80, rows = 20;  /* text area in characters */
static short dirty, new_rows;
static short fulled;
static GRECT normal;                /* geometry before fulling */
static GRECT last;                  /* current geometry, kept for reopening: the
                                     * AES may delete the window before AC_CLOSE */
static char title[80];
static short last_min = -1;
static char touched;                /* the user has used the window */

/* input line */
static char in[INPUTMAX + 1];
static short ilen, ipos, iscroll;
static short in_x, in_avail;        /* where the visible part is drawn */

/* history */
#define HISTSIZE 1024
static char hist[HISTSIZE];
static short hused, hpos = -1;     /* hpos: offset browsed, -1 = none */

/* tab completion */
static short comp_start = -1, comp_idx = -1;
static char comp_pfx[32];

/* VDI attribute cache */
static short cur_tcol = -1, cur_teff = -1, cur_fcol = -1;

/* bar colours */
static short bar_bg = 1, bar_fg = 0;

typedef struct {
	signed char fg;
	char bold, under, rev, ital;
} Attr;

/* ------------------------------------------------------------ helpers */

static void tcolor(short c)
{
	if (c != cur_tcol) {
		vst_color(c);
		cur_tcol = c;
	}
}

static void teffects(short e)
{
	if (e != cur_teff) {
		vst_effects(e);
		cur_teff = e;
	}
}

static void fill(short x, short y, short w, short h, short c)
{
	if (w <= 0 || h <= 0)
		return;
	if (c != cur_fcol) {
		vsf_color(c);
		cur_fcol = c;
	}
	vr_recfl(x, y, x + w - 1, y + h - 1);
}

static short mirc2vdi(short m, short def)
{
	static const char c16[16] = { 0, 1, 4, 3, 2, 10, 15, 14, 6, 3, 13, 5, 4, 7, 9, 8 };
	static const char c4[16]  = { 0, 1, 1, 3, 2, 2, 2, 2, 1, 3, 3, 3, 1, 2, 1, 1 };
	m %= 16;
	if (ncolors >= 16)
		return c16[m];
	if (ncolors >= 4)
		return c4[m];
	return def;
}

/* interpret one formatting code at *pp, advance past it */
static void apply_code(const char **pp, Attr *a)
{
	const char *p = *pp;
	switch (*p++) {
	case 2: a->bold ^= 1; break;
	case 0x1d: a->ital ^= 1; break;
	case 0x1f: a->under ^= 1; break;
	case 0x16: a->rev ^= 1; break;
	case 0x0f: a->fg = -1; a->bold = a->under = a->rev = a->ital = 0; break;
	case 3:
		if (*p >= '0' && *p <= '9') {
			short c = *p++ - '0';
			if (*p >= '0' && *p <= '9')
				c = c * 10 + (*p++ - '0');
			a->fg = c;
			if (*p == ',' && p[1] >= '0' && p[1] <= '9') {
				p += 2;
				if (*p >= '0' && *p <= '9')
					p++;
			}
		} else
			a->fg = -1;
		break;
	}
	*pp = p;
}

/* draw text with mIRC codes from *pp up to end, at most maxc visible cells.
 * Updates *pp and the attribute state. */
static void draw_rich(short x, short y, const char **pp, const char *end, short maxc,
                      Attr *a, short deffg, short bg)
{
	static unsigned char seg[256];
	const char *p = *pp;
	short n = 0, col = 0, segcol = 0;

	for (;;) {
		int code = (p < end && *p && (unsigned char)*p < 32);
		if (n && (code || p >= end || !*p || col >= maxc || n >= 255)) {
			short fg = a->fg >= 0 ? mirc2vdi(a->fg, deffg) : deffg;
			short sx = x + segcol * cw;
			if (a->rev) {
				fill(sx, y, n * cw, ch, fg);
				fg = bg;
			}
			tcolor(fg);
			teffects((a->bold ? 1 : 0) | (a->ital ? 4 : 0) | (a->under ? 8 : 0));
			v_gtextn(sx, y, seg, n);
			n = 0;
		}
		if (p >= end || !*p || col >= maxc)
			break;
		if (code) {
			apply_code(&p, a);
			continue;
		}
		if (!n)
			segcol = col;
		seg[n++] = (unsigned char)*p++;
		col++;
	}
	*pp = p;
}

static void draw_plain(short x, short y, const char *s, short maxc, short deffg, short bg)
{
	Attr a = { -1, 0, 0, 0, 0 };
	draw_rich(x, y, &s, s + strlen(s), maxc, &a, deffg, bg);
}

/* -------------------------------------------------------------- layout */

static void layout(void)
{
	short total, gap;
	if (wh < 0)
		return;
	wind_get(wh, WF_WORKXYWH, &work.x, &work.y, &work.w, &work.h);
	cols = work.w / cw;
	if (cols < 1)
		cols = 1;
	total = work.h / ch;
	rows = total - 3;
	if (rows < 1)
		rows = 1;
	gap = work.h - (rows + 3) * ch;
	if (gap < 0)
		gap = 0;
	rtopic.x = rtext.x = rstatus.x = rinput.x = work.x;
	rtopic.w = rtext.w = rstatus.w = rinput.w = work.w;
	rtopic.y = work.y;
	rtopic.h = ch;
	rtext.y = work.y + ch;
	rtext.h = rows * ch + gap;
	rstatus.y = rtext.y + rtext.h;
	rstatus.h = ch;
	rinput.y = rstatus.y + ch;
	rinput.h = ch;
}

/* total display rows of window w (stops counting after limit) */
static short total_rows(short w, short limit)
{
	Win *W = &win[w];
	short n = 0;
	unsigned short o = 0;
	while (o < W->used && n < limit) {
		n += line_rows(W->buf + o, cols);
		o += strlen(W->buf + o) + 1;
	}
	return n;
}

/* ------------------------------------------------------------- drawing */

static void draw_line(const char *line, short row, const GRECT *clip)
{
	Attr a = { -1, 0, 0, 0, 0 };
	const char *p = line, *e;
	short ind = wrap_indent(cols), r = 0, c = cols;
	short y0 = rtext.y + rtext.h - rows * ch;   /* gap is above the text */

	while (*p || r == 0) {
		short y = y0 + (row + r) * ch, x = rtext.x + (r ? ind * cw : 0);
		e = wrap_next(p, c);
		if (row + r >= 0 && y + ch > clip->y && y < clip->y + clip->h)
			draw_rich(x, y, &p, e, c, &a, 1, 0);
		else {
			/* invisible row: only track attribute changes */
			const char *q = p;
			while (q < e) {
				if ((unsigned char)*q < 32)
					apply_code(&q, &a);
				else
					q++;
			}
		}
		p = e;
		r++;
		c = cols - ind;
		if (row + r >= rows)
			break;
	}
}

static void draw_text(const GRECT *clip)
{
	Win *W = &win[cur];
	short bottom, total;
	unsigned short e = W->used;

	total = total_rows(cur, rows + W->scroll + 1);
	bottom = (total < rows) ? total : rows + W->scroll;
	while (e > 0 && bottom > 0) {
		unsigned short st = e - 1;
		short n;
		while (st > 0 && W->buf[st - 1])
			st--;
		n = line_rows(W->buf + st, cols);
		if (bottom - n < rows)
			draw_line(W->buf + st, bottom - n, clip);
		bottom -= n;
		e = st;
	}
}

/* what the topic bar shows */
static void topic_text(char *out, short size)
{
	Win *W = &win[cur];
	Server *S = &srv[W->srv];
	if (W->type == W_CHAN)
		scopy(out, W->topic, size);
	else if (W->type == W_QUERY)
		fmt(out, size, "Query with %s", W->name);
	else if (S->used)
		fmt(out, size, IRCACC_VERSION " - %s:%u", S->host, S->port);
	else
		scopy(out, IRCACC_VERSION " - type /help", size);
}

static void draw_topic(void)
{
	char tmp[160];
	fill(rtopic.x, rtopic.y, rtopic.w, rtopic.h, bar_bg);
	topic_text(tmp, sizeof(tmp));
	draw_plain(rtopic.x, rtopic.y, tmp, cols, bar_fg, bar_bg);
}

/* " [Act: 2,5,7]" with windows of activity >= lvl; ".." marks skipped ones */
static short build_act(char *o, short size, short lvl)
{
	short i, n = 0, cut = 0;
	o[0] = 0;
	for (i = 0; i < nwin && n < size - 16; i++) {
		if (!win[i].act || i == cur)
			continue;
		if (win[i].act < lvl) {
			cut = 1;
			continue;
		}
		n += fmt(o + n, size - n, n ? "," : " [Act: ");
		if (win[i].act >= 3)
			n += fmt(o + n, size - n, A_BOLD A_UNDER "\00308%d" A_RESET, i + 1);
		else if (win[i].act == 2)
			n += fmt(o + n, size - n, A_BOLD "%d" A_BOLD, i + 1);
		else
			n += fmt(o + n, size - n, "%d", i + 1);
	}
	if (cut)
		n += fmt(o + n, size - n, n ? ",.." : " [Act: ..");
	if (n)
		n += fmt(o + n, size - n, "]");
	return n;
}

/*
 * irssi-like status bar. When it is wider than the window, the less
 * useful parts give way first so [Act:] and -- more -- stay visible:
 * the /server suffix, then the window name, then low activity levels.
 */
static void draw_status(void)
{
	static const char *st[] = { "", " connecting", " registering", "", " waiting" };
	static char act[200];
	Win *W = &win[cur];
	Server *S = &srv[W->srv];
	char left[96], wn[104], name[NAMELEN], ts[8], pfx[2] = "";
	const char *me = S->me[0] ? S->me : S->nick;
	const char *more = W->scroll > 0 ? " " A_BOLD "-- more --" : "";
	const char *sname = S->used ? S->name : "";
	short i, lvl = 1, fixed, room;

	fill(rstatus.x, rstatus.y, rstatus.w, rstatus.h, bar_bg);
	time_str(ts);
	/* our own channel status (@, %, +...) left of the nick, like irssi */
	if (W->type == W_CHAN && (i = nick_find(cur, me)) >= 0)
		pfx[0] = nick_pfxc(S, W->nicks[i]);
	if (pfx[0] == ' ')
		pfx[0] = 0;
	fmt(left, sizeof(left), "[%s] [%s%s%s] ", ts, pfx, me,
	    S->state == S_IDLE ? " offline" : st[(short)S->state]);
	scopy(name, W->name, sizeof(name));
	build_act(act, sizeof(act), lvl);

	/* columns left for "[N:name/server]" */
	fixed = vis_len(left) + vis_len(more) + (cur >= 9 ? 5 : 4);
	room = cols - fixed - vis_len(act);
	if (room < (short)(strlen(name) + 1 + strlen(sname)))
		sname = "";
	if (room < (short)strlen(name)) {
		i = room < 6 ? 6 : room;
		if (i < (short)strlen(name)) {
			name[i - 1] = '~';
			name[i] = 0;
		}
	}
	/* still too wide: show only the more important activity */
	while (lvl < 3 && fixed + (short)strlen(name) + vis_len(act) > cols)
		build_act(act, sizeof(act), ++lvl);
	/* last resort: the clock goes */
	if (fixed + (short)strlen(name) + vis_len(act) > cols)
		fmt(left, sizeof(left), "[%s%s%s] ", pfx, me,
		    S->state == S_IDLE ? " offline" : st[(short)S->state]);

	fmt(wn, sizeof(wn), "[%d:%s%s%s]", cur + 1, name, *sname ? "/" : "", sname);
	{
		static char tmp[400];
		fmt(tmp, sizeof(tmp), "%s%s%s%s", left, wn, act, more);
		draw_plain(rstatus.x, rstatus.y, tmp, cols, bar_fg, bar_bg);
	}
}

static void draw_input(void)
{
	char pr[48];
	short plen, avail, x, y = rinput.y, i;
	Attr a = { -1, 0, 0, 0, 0 };
	const char *p;

	fill(rinput.x, rinput.y, rinput.w, rinput.h, 0);
	/* at most a third of the line: shorten the name, keep the "] " */
	{
		char name[NAMELEN];
		short maxn = cols / 3 - 3;
		scopy(name, win[cur].name, sizeof(name));
		if (maxn < 2)
			maxn = 2;
		if ((short)strlen(name) > maxn) {
			name[maxn - 1] = '~';
			name[maxn] = 0;
		}
		plen = fmt(pr, sizeof(pr), "[%s] ", name);
	}
	draw_plain(rinput.x, y, pr, plen, 1, 0);

	avail = cols - plen - 1;
	if (avail < 1)
		avail = 1;
	if (ipos < iscroll)
		iscroll = ipos;
	if (ipos - iscroll >= avail)
		iscroll = ipos - avail + 1;
	x = rinput.x + plen * cw;
	in_x = x;
	in_avail = avail;

	/* input is shown literally: control codes as reversed letters */
	for (i = iscroll, p = in + iscroll; i < ilen && i - iscroll < avail; i++, p++) {
		unsigned char c = (unsigned char)*p;
		short cx = x + (i - iscroll) * cw;
		if (c < 32) {
			unsigned char l = c + '@';
			fill(cx, y, cw, ch, 1);
			tcolor(0);
			teffects(0);
			v_gtextn(cx, y, &l, 1);
		} else {
			/* batch printable characters */
			short n = 0;
			while (i + n < ilen && n < avail - (i - iscroll) && (unsigned char)p[n] >= 32)
				n++;
			{
				const char *q = p;
				draw_rich(cx, y, &q, p + n, n, &a, 1, 0);
			}
			i += n - 1;
			p += n - 1;
		}
	}
	/* cursor */
	{
		short cx = x + (ipos - iscroll) * cw;
		unsigned char c = ipos < ilen ? (unsigned char)in[ipos] : ' ';
		if (c < 32)
			c = c + '@';
		fill(cx, y, cw, ch, 1);
		tcolor(0);
		teffects(0);
		v_gtextn(cx, y, &c, 1);
	}
}

/* draw everything intersecting clip (screen coords, clip already set) */
static void draw_all(const GRECT *clip)
{
	GRECT r;
	r = rtopic;
	if (rc_intersect(clip, &r))
		draw_topic();
	r = rtext;
	if (rc_intersect(clip, &r)) {
		fill(r.x, r.y, r.w, r.h, 0);
		draw_text(&r);
	}
	r = rstatus;
	if (rc_intersect(clip, &r))
		draw_status();
	r = rinput;
	if (rc_intersect(clip, &r))
		draw_input();
	/* any leftover pixels at the bottom/right */
	if (work.y + work.h > rinput.y + ch)
		fill(work.x, rinput.y + ch, work.w, work.y + work.h - rinput.y - ch, 0);
}

static void redraw(const GRECT *area)
{
	GRECT r, a;
	if (wh < 0)
		return;
	a = *area;
	{
		GRECT wk = work;
		if (!rc_intersect(&wk, &a))
			return;
	}
	wind_update(BEG_UPDATE);
	graf_mouse(M_OFF, 0);
	wind_get(wh, WF_FIRSTXYWH, &r.x, &r.y, &r.w, &r.h);
	while (r.w > 0 && r.h > 0) {
		if (rc_intersect(&a, &r)) {
			vs_clip(1, &r);
			draw_all(&r);
		}
		wind_get(wh, WF_NEXTXYWH, &r.x, &r.y, &r.w, &r.h);
	}
	vs_clip(0, &r);
	graf_mouse(M_ON, 0);
	wind_update(END_UPDATE);
}

/* true if our window is on top and entirely visible */
static short fully_visible(void)
{
	GRECT r;
	short top, d;
	wind_get(0, WF_TOP, &top, &d, &d, &d);
	if (top != wh)
		return 0;
	wind_get(wh, WF_FIRSTXYWH, &r.x, &r.y, &r.w, &r.h);
	if (r.x != work.x || r.y != work.y || r.w != work.w || r.h != work.h)
		return 0;
	wind_get(wh, WF_NEXTXYWH, &r.x, &r.y, &r.w, &r.h);
	return r.w == 0 || r.h == 0;
}

/* new lines arrived at the bottom of the current window */
static void scroll_text(short nr)
{
	short total = total_rows(cur, rows + nr + 1);
	short before = total - nr, shift;
	GRECT r;
	short y0 = rtext.y + rtext.h - rows * ch;

	if (total <= rows) {
		/* still filling from the top: draw only the new rows */
		r.x = rtext.x;
		r.w = rtext.w;
		r.y = y0 + before * ch;
		r.h = nr * ch;
		redraw(&r);
		return;
	}
	shift = total - (before > rows ? before : rows);
	if (nr > rows)
		nr = rows;
	if (shift >= rows || !fully_visible()) {
		redraw(&rtext);
		return;
	}
	{
		MFDB scr;
		short pxy[8];
		scr.fd_addr = 0;
		pxy[0] = rtext.x;
		pxy[1] = y0 + shift * ch;
		pxy[2] = rtext.x + rtext.w - 1;
		pxy[3] = y0 + rows * ch - 1;
		pxy[4] = rtext.x;
		pxy[5] = y0;
		pxy[6] = pxy[2];
		pxy[7] = y0 + (rows - shift) * ch - 1;
		wind_update(BEG_UPDATE);
		graf_mouse(M_OFF, 0);
		vro_cpyfm(3, pxy, &scr, &scr);
		graf_mouse(M_ON, 0);
		wind_update(END_UPDATE);
	}
	r.x = rtext.x;
	r.w = rtext.w;
	r.y = y0 + (rows - nr) * ch;
	r.h = nr * ch;
	redraw(&r);
}

/* last slider values set; a new window starts with AES defaults */
static short lsize = -1, lpos = -1;

static void update_slider(void)
{
	short total = total_rows(cur, 32000), size, pos, maxs;
	if (wh < 0)
		return;
	maxs = total - rows;
	if (maxs <= 0) {
		size = 1000;
		pos = 1000;
	} else {
		size = (short)((long)rows * 1000 / total);
		pos = 1000 - (short)((long)win[cur].scroll * 1000 / maxs);
	}
	if (size != lsize) {
		wind_set(wh, WF_VSLSIZE, size, 0, 0, 0);
		lsize = size;
	}
	if (pos != lpos) {
		wind_set(wh, WF_VSLIDE, pos, 0, 0, 0);
		lpos = pos;
	}
}

/* ---------------------------------------------------- mouse selection */

/* Cells of the text area are numbered row * cols + col.  A drag inverts
 * the cells it covers (XOR: a second pass restores them) and copies them
 * to the clipboard when the button is released.  In the input line and
 * the topic bar (one row) the cells are the visible columns. */
enum { A_TEXT, A_INPUT, A_TOPIC };
static short sel_a, sel_b, sel_on;
static char sel_area;
static char rowbuf[256];

/* text of a screen row into rowbuf, each character at its column
 * (formatting codes dropped); returns the width used, -1 for an empty
 * row.  *cont: the row continues the line of the row above. */
static short row_get(short row, short *cont, short *x0)
{
	Win *W = &win[cur];
	short total = total_rows(cur, rows + W->scroll + 1);
	short bottom = total < rows ? total : rows + W->scroll;
	short ind = wrap_indent(cols);
	unsigned short e = W->used;

	*cont = *x0 = 0;
	if (sel_area == A_TOPIC) {
		char t[160];
		const char *p = t;
		short n = 0;
		topic_text(t, sizeof(t));
		memset(rowbuf, ' ', sizeof(rowbuf));
		while (*p && n < cols && n < (short)sizeof(rowbuf)) {
			const char *q = skip_code(p);
			if (q != p)
				p = q;
			else
				rowbuf[n++] = *p++;
		}
		return n;
	}
	if (sel_area == A_INPUT) {
		/* the input as typed, formatting codes included */
		short n = ilen - iscroll;
		if (n > in_avail)
			n = in_avail;
		if (n > (short)sizeof(rowbuf))
			n = sizeof(rowbuf);
		memcpy(rowbuf, in + iscroll, n);
		return n;
	}
	while (e > 0 && bottom > 0) {
		unsigned short st = e - 1;
		short top;
		while (st > 0 && W->buf[st - 1])
			st--;
		top = bottom - line_rows(W->buf + st, cols);
		if (row >= top) {
			const char *p = W->buf + st, *end;
			short r, c = cols, n;
			for (r = 0; r < row - top; r++) {
				p = wrap_next(p, c);
				c = cols - ind;
			}
			end = wrap_next(p, c);
			*cont = r > 0;
			n = *x0 = r ? ind : 0;
			memset(rowbuf, ' ', sizeof(rowbuf));
			while (p < end) {
				const char *q = skip_code(p);
				if (q != p) {
					p = q;
					continue;
				}
				if (n < (short)sizeof(rowbuf))
					rowbuf[n++] = *p;
				p++;
			}
			return n;
		}
		bottom = top;
		e = st;
	}
	return -1;
}

static short cell_at(short mx, short my)
{
	short y0 = rtext.y + rtext.h - rows * ch, r, c;
	if (sel_area == A_INPUT) {
		c = mx < in_x ? 0 : (mx - in_x) / cw;
		return c >= in_avail ? in_avail - 1 : c;
	}
	if (sel_area == A_TOPIC) {
		c = mx < rtopic.x ? 0 : (mx - rtopic.x) / cw;
		return c >= cols ? cols - 1 : c;
	}
	if (my < y0)
		return 0;
	r = (my - y0) / ch;
	if (r >= rows)
		return rows * cols - 1;
	c = mx < rtext.x ? 0 : (mx - rtext.x) / cw;
	if (c >= cols)
		c = cols - 1;
	return r * cols + c;
}

/* invert cells lo..hi (either order); caller holds BEG_UPDATE */
static void xor_cells(short lo, short hi)
{
	GRECT r;
	short y0 = rtext.y + rtext.h - rows * ch, x0 = rtext.x;
	if (sel_area == A_INPUT) {
		y0 = rinput.y;
		x0 = in_x;
	} else if (sel_area == A_TOPIC)
		y0 = rtopic.y;
	if (lo > hi) {
		short t = lo;
		lo = hi;
		hi = t;
	}
	graf_mouse(M_OFF, 0);
	vswr_mode(3);
	vsf_color(1);
	cur_fcol = -1;
	wind_get(wh, WF_FIRSTXYWH, &r.x, &r.y, &r.w, &r.h);
	while (r.w > 0 && r.h > 0) {
		short c = lo;
		vs_clip(1, &r);
		while (c <= hi) {
			short row = c / cols, e = row * cols + cols - 1, y = y0 + row * ch;
			if (e > hi)
				e = hi;
			vr_recfl(x0 + (c % cols) * cw, y, x0 + (e % cols + 1) * cw - 1, y + ch - 1);
			c = e + 1;
		}
		wind_get(wh, WF_NEXTXYWH, &r.x, &r.y, &r.w, &r.h);
	}
	vs_clip(0, &r);
	vswr_mode(2);
	graf_mouse(M_ON, 0);
}

/* move the free end of the selection to cell nb, inverting the difference */
static void sel_to(short nb)
{
	if (!sel_on) {
		if (nb == sel_a)
			return;     /* no selection until the mouse leaves the cell */
		sel_on = 1;
		sel_b = nb;
		xor_cells(sel_a, nb);
		return;
	}
	if (nb == sel_b)
		return;
	if ((sel_b >= sel_a) != (nb >= sel_a)) {    /* crossed the anchor */
		xor_cells(sel_a, sel_b);
		xor_cells(sel_a, nb);
	} else if (sel_b >= sel_a)
		xor_cells(nb > sel_b ? sel_b + 1 : nb + 1, nb > sel_b ? nb : sel_b);
	else
		xor_cells(nb < sel_b ? nb : sel_b, nb < sel_b ? sel_b - 1 : nb - 1);
	sel_b = nb;
}

/* write cells lo..hi to the clipboard: wrapped rows are joined again */
static void sel_copy(short lo, short hi)
{
	static char out[128];
	short fh, n = 0, row, cont, x0, len, c, from, to;

	if (lo > hi) {
		short t = lo;
		lo = hi;
		hi = t;
	}
	fh = clip_open(1);
	if (fh < 0) {
		win_printf(cur, 1, T_INFO T_ERR "Can't write the clipboard");
		return;
	}
	for (row = lo / cols; row <= hi / cols; row++) {
		len = row_get(row, &cont, &x0);
		if (row > lo / cols && !cont) {
			if (n + 2 > (short)sizeof(out)) {
				Fwrite(fh, n, out);
				n = 0;
			}
			out[n++] = '\r';
			out[n++] = '\n';
		}
		from = row == lo / cols ? lo % cols : 0;
		to = row == hi / cols ? hi % cols : cols - 1;
		if (from < x0)
			from = x0;
		if (to >= len)
			to = len - 1;
		for (c = from; c <= to; c++) {
			if (n == (short)sizeof(out)) {
				Fwrite(fh, n, out);
				n = 0;
			}
			out[n++] = rowbuf[c];
		}
	}
	if (n)
		Fwrite(fh, n, out);
	Fclose(fh);
}

/* double click: the word under the mouse, without surrounding brackets
 * and punctuation ("<@nick>", "nick:", "url.") */
static void sel_word(short cell)
{
	short row = cell / cols, cont, x0, len = row_get(row, &cont, &x0), a, b;
	unsigned long t;
	a = b = cell % cols;
	if (a >= len || rowbuf[a] == ' ')
		return;
	while (a > x0 && rowbuf[a - 1] != ' ')
		a--;
	while (b + 1 < len && rowbuf[b + 1] != ' ')
		b++;
	while (a < b && strchr("<([{\"'@+%", rowbuf[a]))
		a++;
	while (b > a && strchr(">)]}\"',.:;!?", rowbuf[b]))
		b--;
	a += row * cols;
	b += row * cols;
	xor_cells(a, b);
	sel_copy(a, b);
	for (t = now_ticks(); now_ticks() - t < 30; )
		;                   /* let the highlight be seen */
	xor_cells(a, b);
}

/* A menu or a dialog of another program (file selector, alert...) over
 * our window holds the screen lock, yet clicks and keys still reach us
 * since ours is the top window; wind_update waits until it is gone. If
 * it waited, the event was meant for the menu or dialog: drop it. */
static short screen_busy(void)
{
	unsigned long t = now_ticks();
	wind_update(BEG_UPDATE);
	wind_update(END_UPDATE);
	return now_ticks() - t > 10;
}

void ui_button(short mx, short my, short clicks)
{
	short top, d, b, k, cell;

	if (wh < 0 || mx < rtext.x || mx >= rtext.x + rtext.w ||
	    my < rtopic.y || my >= rinput.y + rinput.h ||
	    (my >= rstatus.y && my < rstatus.y + rstatus.h))
		return;
	wind_get(0, WF_TOP, &top, &d, &d, &d);
	if (top != wh)
		return;
	if (screen_busy())
		return;
	touched = 1;
	ui_flush();             /* the screen must show what row_get sees */
	sel_area = my >= rinput.y ? A_INPUT : my < rtext.y ? A_TOPIC : A_TEXT;
	cell = cell_at(mx, my);
	wind_update(BEG_UPDATE);
	wind_update(BEG_MCTRL);
	if (clicks >= 2) {
		sel_word(cell);
		do
			graf_mkstate(&mx, &my, &b, &k);
		while (b & 1);
	} else {
		sel_a = cell;
		sel_on = 0;
		do {
			graf_mkstate(&mx, &my, &b, &k);
			sel_to(cell_at(mx, my));
		} while (b & 1);
		if (sel_on) {
			sel_copy(sel_a, sel_b);
			xor_cells(sel_a, sel_b);
		} else if (sel_area == A_INPUT) {
			/* a click in the input line moves the cursor */
			ipos = iscroll + cell;
			if (ipos > ilen)
				ipos = ilen;
			comp_start = -1;
			dirty |= D_INPUT;
		}
	}
	wind_update(END_MCTRL);
	wind_update(END_UPDATE);
}

/* The AES may destroy our window without telling us (e.g. a window
 * opened during boot is wiped when the desktop starts, no AC_CLOSE).
 * TOS does not validate handles, so topping or drawing a dead window
 * crashes it.  A dead window reports a zero size. */
static short wh_alive(void)
{
	short x, y, w, h;
	if (wh < 0)
		return 0;
	wind_get(wh, WF_CURRXYWH, &x, &y, &w, &h);
	if (w <= 0 || h <= 0) {
		wh = -1;
		return 0;
	}
	return 1;
}

/* autoopen: during boot the window can be closed behind our back, by
 * the desktop starting (silent wipe) or by #Z autostart programs
 * (AC_CLOSE).  Until the user has touched the window, reopen it shortly
 * after such a close, for the first minute after boot. */
static unsigned long boot_time, reopen_at;

static void auto_closed(void)
{
	if (cfg.autoopen && !_app && !touched && now_secs() - boot_time < 60)
		reopen_at = now_secs() + 2;
}

/* --------------------------------------------------------- public API */

short ui_is_open(void)
{
	return wh >= 0;
}

void ui_dirty_status(void) { dirty |= D_STATUS; }
void ui_dirty_topic(void)  { dirty |= D_TOPIC; }
void ui_dirty_all(void)    { dirty |= D_ALL; }

void ui_line_added(short w, const char *line)
{
	Win *W = &win[w];
	short n, maxs;
	if (cols <= 0)
		return;
	n = line_rows(line, cols);
	if (W->scroll > 0) {
		/* scrolled back (any window, even hidden): keep the view in place... */
		W->scroll += n;
		/* ...unless old lines were dropped under us: stay on the oldest one left */
		maxs = total_rows(w, rows + W->scroll) - rows;
		if (maxs < 0)
			maxs = 0;
		if (wh >= 0 && w == cur)
			dirty |= D_STATUS | D_SLIDER;
		if (W->scroll > maxs) {
			W->scroll = maxs;
			if (wh >= 0 && w == cur)
				dirty |= D_TEXT;
		}
	} else if (wh >= 0 && w == cur) {
		new_rows += n;
		dirty |= D_SLIDER;
	}
}

void ui_title(void)
{
	Win *W = &win[cur];
	if (W->type == W_STATUS && !srv[(short)W->srv].used)
		fmt(title, sizeof(title), " IRC [%d] %s ", cur + 1, W->name);
	else
		fmt(title, sizeof(title), " IRC [%d] %s @ %s ", cur + 1, W->name, srv[(short)W->srv].name);
	if (wh >= 0)
		wind_set_str(wh, WF_NAME, title);
	dirty |= D_ALL;
}

void ui_flush(void)
{
	if (wh >= 0 && !wh_alive())
		auto_closed();
	if (reopen_at && wh < 0 && now_secs() >= reopen_at) {
		reopen_at = 0;
		ui_open();
	}
	if (wh < 0) {
		dirty = 0;
		new_rows = 0;
		return;
	}
	if ((dirty & D_ALL) == D_ALL) {
		redraw(&work);
	} else {
		if (dirty & D_TEXT)
			redraw(&rtext);
		else if (new_rows)
			scroll_text(new_rows);
		if (dirty & D_TOPIC)
			redraw(&rtopic);
		if (dirty & D_STATUS)
			redraw(&rstatus);
		if (dirty & D_INPUT)
			redraw(&rinput);
	}
	if (dirty & D_SLIDER)
		update_slider();
	dirty = 0;
	new_rows = 0;
}

void ui_init(short id)
{
	short wo[45], d, hb;
	apid = id;
	boot_time = now_secs();
	if (!_app)
		menu_register(apid, "  IRC Client");
	vdi_handle = graf_handle(&cw, &ch, &d, &hb);
	v_opnvwk(wo);
	ncolors = wo[13];
	vswr_mode(2);              /* transparent */
	vst_alignment(0, 5);       /* left, top */
	vsf_interior(1);           /* solid */
	if (ncolors >= 16) {
		bar_bg = 4;            /* blue, like irssi */
		bar_fg = 0;
	}
}

void ui_open(void)
{
	short x, y, w, h, dx, dy, dw, dh;
	if (wh_alive()) {
		wind_set(wh, WF_TOP, 0, 0, 0, 0);
		return;
	}
	wind_get(0, WF_WORKXYWH, &dx, &dy, &dw, &dh);
	wh = wind_create(KIND, dx, dy, dw, dh);
	lsize = lpos = -1;
	if (wh < 0) {
		form_alert(1, "[1][IRC: no more windows|available.][ OK ]");
		return;
	}
	if (last.w > 0) {
		x = last.x; y = last.y; w = last.w; h = last.h;
	} else if (cfg.ww > 0) {
		x = cfg.wx; y = cfg.wy; w = cfg.ww; h = cfg.wh;
	} else {
		x = dx; y = dy; w = dw; h = dh;
	}
	if (x < dx) x = dx;
	if (y < dy) y = dy;
	if (w > dw) w = dw;
	if (h > dh) h = dh;
	win[cur].act = 0;
	ui_title();
	wind_open(wh, x, y, w, h);
	if (last.w <= 0)
		fulled = 0;
	last.x = x; last.y = y; last.w = w; last.h = h;
	layout();
	cur_tcol = cur_teff = cur_fcol = -1;
	dirty = D_ALL;
}

/* /save: the geometry the window has, or had when it was last open */
void ui_save(void)
{
	if (wh_alive())
		wind_get(wh, WF_CURRXYWH, &last.x, &last.y, &last.w, &last.h);
	if (last.w <= 0) {
		win_printf(cur, 1, T_INFO T_ERR "Open the window first");
		return;
	}
	cfg_save(last.x, last.y, last.w, last.h);
}

void ui_closed(void)
{
	wh = -1;
}

static void close_window(void)
{
	touched = 1;
	if (_app)
		app_quit = 1;
	if (wh < 0)
		return;
	wind_close(wh);
	wind_delete(wh);
	wh = -1;
}

static void scroll_by(short n)
{
	Win *W = &win[cur];
	short maxs = total_rows(cur, 32000) - rows;
	short old = W->scroll;
	if (maxs < 0)
		maxs = 0;
	W->scroll += n;
	if (W->scroll > maxs)
		W->scroll = maxs;
	if (W->scroll < 0)
		W->scroll = 0;
	if (W->scroll != old)
		dirty |= D_TEXT | D_STATUS | D_SLIDER;
}

void ui_message(short *msg)
{
	GRECT r;
	switch (msg[0]) {
	case AC_OPEN:
		ui_open();
		break;
	case AC_CLOSE:
		ui_closed();
		auto_closed();
		break;
	case MN_SELECTED:
		menu_selected(msg[3], msg[4]);
		break;
	}
	if (wh < 0 || msg[3] != wh)
		return;
	switch (msg[0]) {
	case WM_REDRAW:
		r.x = msg[4]; r.y = msg[5]; r.w = msg[6]; r.h = msg[7];
		cur_tcol = cur_teff = cur_fcol = -1;
		redraw(&r);
		break;
	case WM_TOPPED:
		wind_set(wh, WF_TOP, 0, 0, 0, 0);
		break;
	case WM_CLOSED:
		close_window();
		break;
	case WM_FULLED: {
		short x, y, w, h;
		if (fulled) {
			x = normal.x; y = normal.y; w = normal.w; h = normal.h;
		} else {
			wind_get(wh, WF_CURRXYWH, &normal.x, &normal.y, &normal.w, &normal.h);
			wind_get(wh, WF_FULLXYWH, &x, &y, &w, &h);
		}
		fulled = !fulled;
		wind_set(wh, WF_CURRXYWH, x, y, w, h);
		last.x = x; last.y = y; last.w = w; last.h = h;
		layout();
		dirty |= D_ALL;
		break;
	}
	case WM_SIZED:
	case WM_MOVED:
		if (msg[6] < 20 * cw) msg[6] = 20 * cw;
		if (msg[7] < 8 * ch) msg[7] = 8 * ch;
		wind_set(wh, WF_CURRXYWH, msg[4], msg[5], msg[6], msg[7]);
		last.x = msg[4]; last.y = msg[5]; last.w = msg[6]; last.h = msg[7];
		fulled = 0;
		layout();
		if (msg[0] == WM_SIZED)
			dirty |= D_ALL;
		break;
	case WM_ARROWED:
		switch (msg[4]) {
		case WA_UPPAGE: scroll_by(rows - 1); break;
		case WA_DNPAGE: scroll_by(-(rows - 1)); break;
		case WA_UPLINE: scroll_by(1); break;
		case WA_DNLINE: scroll_by(-1); break;
		}
		break;
	case WM_VSLID: {
		short maxs = total_rows(cur, 32000) - rows;
		if (maxs > 0)
			scroll_by((short)((long)(1000 - msg[4]) * maxs / 1000) - win[cur].scroll);
		break;
	}
	}
}

/* ------------------------------------------------------------ keyboard */

static void hist_add(const char *s)
{
	short n = strlen(s) + 1;
	if (n > HISTSIZE / 2)
		return;
	while (hused + n > HISTSIZE) {
		short d = strlen(hist) + 1;
		memmove(hist, hist + d, hused - d);
		hused -= d;
	}
	memcpy(hist + hused, s, n);
	hused += n;
}

static void hist_set(void)
{
	if (hpos < 0) {
		in[0] = 0;
	} else
		scopy(in, hist + hpos, sizeof(in));
	ilen = ipos = strlen(in);
}

static void hist_up(void)
{
	short p = (hpos < 0) ? hused : hpos;
	if (p <= 0)
		return;
	p--;                        /* NUL of previous entry */
	while (p > 0 && hist[p - 1])
		p--;
	hpos = p;
	hist_set();
}

static void hist_down(void)
{
	if (hpos < 0)
		return;
	hpos += strlen(hist + hpos) + 1;
	if (hpos >= hused)
		hpos = -1;
	hist_set();
}

static void insert(const char *s)
{
	short n = strlen(s);
	if (ilen + n > INPUTMAX)
		n = INPUTMAX - ilen;
	if (n <= 0)
		return;
	memmove(in + ipos + n, in + ipos, ilen - ipos + 1);
	memcpy(in + ipos, s, n);
	ilen += n;
	ipos += n;
}

/* ------------------------------------------------------------- paste */

/* Insert pastes the clipboard: one line goes into the input line, more
 * are sent as typed after a confirmation, like irssi: 5 at once, then
 * one every 2.2 s.  The lines are read from SCRAP.TXT as they are sent,
 * so a big paste costs no memory. */
static char tmp[INPUTMAX + 1];          /* one line: Return, paste */
static short paste_left, paste_sent, paste_srv, paste_status;
static long paste_off;
static unsigned long paste_t;
static char paste_to[NAMELEN];

/* next non-empty line of the clipboard file at *off into tmp */
static short clip_line(short fh, long *off)
{
	long n;
	short i, j, k;
	for (;;) {
		Fseek(*off, fh, 0);
		n = Fread(fh, INPUTMAX, tmp);
		if (n <= 0)
			return 0;
		for (i = 0; i < n && tmp[i] != '\r' && tmp[i] != '\n'; i++)
			;
		*off += i < n ? i + 1 : n;
		/* keep text and formatting codes, tabs become spaces */
		for (j = k = 0; k < i; k++) {
			char c = tmp[k] == '\t' ? ' ' : tmp[k];
			if ((unsigned char)c >= 32 || (c && strchr("\002\003\017\026\035\037", c)))
				tmp[j++] = c;
		}
		tmp[j] = 0;
		if (j)
			return 1;
	}
}

static void paste_stop(void)
{
	win_printf(cur, 1, T_INFO "Paste stopped, %d line(s) not sent", paste_left);
	paste_left = 0;
}

static void paste_start(void)
{
	long off = 0;
	short fh, n = 0;
	char a[100], name[24];

	if (paste_left)
		return;
	fh = clip_open(0);
	if (fh >= 0) {
		while (n < 999 && clip_line(fh, &off))
			n++;
		if (n == 1) {
			off = 0;
			clip_line(fh, &off);
			insert(tmp);
			dirty |= D_INPUT;
		}
		Fclose(fh);
	}
	if (n == 0)
		win_printf(cur, 1, T_INFO "The clipboard is empty");
	if (n <= 1)
		return;
	scopy(name, win[cur].name, sizeof(name));
	fmt(a, sizeof(a), "[2][Paste %d lines to|%s?][Paste|Cancel]", n, name);
	if (form_alert(2, a) != 1)
		return;
	paste_left = n;
	paste_sent = 0;
	paste_off = 0;
	paste_srv = win[cur].srv;
	paste_status = win[cur].type == W_STATUS;
	scopy(paste_to, win[cur].name, sizeof(paste_to));
	win_printf(cur, 1, T_INFO "Pasting %d lines (Esc stops)", n);
}

static void paste_tick(void)
{
	short w, fh, save;

	if (!paste_left || (paste_sent >= 5 && now_ticks() - paste_t < 440))
		return;
	if (paste_status)
		for (w = 0; w < nwin && win[w].type != W_STATUS; w++)
			;
	else
		w = win_find(paste_srv, paste_to);
	if (w < 0 || w >= nwin) {
		paste_stop();
		return;
	}
	fh = clip_open(0);
	if (fh < 0) {
		paste_stop();
		return;
	}
	if (!clip_line(fh, &paste_off))
		paste_left = 1;     /* the file got shorter */
	else {
		/* as if typed in that window */
		save = cur;
		cur = w;
		cmd_input(tmp);
		cur = save < nwin ? save : 0;
		if (cur != w)
			dirty |= D_ALL;
	}
	Fclose(fh);
	paste_left--;
	paste_sent++;
	paste_t = now_ticks();
}

static void tab_complete(void)
{
	Win *W = &win[cur];
	short start, i, len;
	const char *match = 0;
	char tail[4];

	if (comp_start < 0) {
		start = ipos;
		while (start > 0 && in[start - 1] != ' ')
			start--;
		len = ipos - start;
		if (len <= 0 || len >= (short)sizeof(comp_pfx))
			return;
		memcpy(comp_pfx, in + start, len);
		comp_pfx[len] = 0;
		comp_start = start;
		comp_idx = -1;
	}
	len = strlen(comp_pfx);
	if (comp_start == 0 && comp_pfx[0] == '/') {
		/* command name: cycle through matches after the previous one */
		for (i = 1; i <= 64 && !match; i++) {
			short n = comp_idx + i, k;
			for (k = 0; cmd_names[k]; k++)
				;
			n %= k;
			if (!irc_ncasecmp(cmd_names[n], comp_pfx + 1, len - 1)) {
				match = cmd_names[n];
				comp_idx = n;
			}
			if (i >= k)
				break;
		}
		if (!match)
			return;
		memmove(in, in + ipos, ilen - ipos + 1);
		ilen -= ipos;
		ipos = 0;
		insert("/");
		insert(match);
		insert(" ");
		return;
	}
	if (W->type == W_QUERY) {
		if (!irc_ncasecmp(W->name, comp_pfx, len))
			match = W->name;
	} else if (W->type == W_CHAN && W->nused) {
		/* search after the previous match, wrapping around */
		unsigned short o = comp_idx < 0 ? 0 : comp_idx + strlen(W->nicks + comp_idx) + 1;
		for (i = 0; i < 2 && !match; i++) {
			while (o < W->nused) {
				const char *nk = W->nicks + o + 1;
				if (!irc_ncasecmp(nk, comp_pfx, len) && irc_casecmp(nk, srv[(short)W->srv].me)) {
					match = nk;
					comp_idx = o;
					break;
				}
				o += strlen(W->nicks + o) + 1;
			}
			o = 0;
		}
	}
	if (!match)
		return;
	/* replace word */
	memmove(in + comp_start, in + ipos, ilen - ipos + 1);
	ilen -= ipos - comp_start;
	ipos = comp_start;
	insert(match);
	strcpy(tail, comp_start == 0 ? ": " : " ");
	insert(tail);
}

static void select_rel(short d)
{
	win_select((cur + nwin + d) % nwin);
}

/* Ctrl-X: change the active server of the status window */
static void next_server(void)
{
	Win *W = &win[cur];
	short i;
	if (W->type != W_STATUS)
		return;
	for (i = 1; i <= nsrv; i++) {
		short s = (W->srv + i) % nsrv;
		if (srv[s].used) {
			W->srv = s;
			break;
		}
	}
	ui_title();
}

static void next_active(void)
{
	short i, best = -1, lvl = 0;
	for (i = 1; i <= nwin; i++) {
		short w = (cur + i) % nwin;
		if (win[w].act > lvl) {
			lvl = win[w].act;
			best = w;
		}
	}
	if (best >= 0)
		win_select(best);
}

void ui_key(short ks, short key)
{
	unsigned char asc = key & 0xff;
	unsigned char scan = (key >> 8) & 0xff;
	short shift = ks & 3, ctrl = ks & 4, alt = ks & 8;
	short tabbed = 0;

	/* Alt+arrows/Insert/ClrHome move and click the mouse (TOS mouse
	 * keys); they are not meant for us */
	if (alt && (scan == 0x48 || scan == 0x50 || scan == 0x4b || scan == 0x4d ||
	            scan == 0x52 || scan == 0x47))
		return;
	if (screen_busy()) {
		/* the keys typed meanwhile are queued: drop them too */
		short m[8], n = 64;
		while (n-- && (evnt_multi(MU_KEYBD | MU_TIMER, 0, m, &ks, &key) & MU_KEYBD))
			;
		return;
	}
	touched = 1;

	/* Alt-1..Alt-0 (TOS returns special scancodes) */
	if (scan >= 0x78 && scan <= 0x81) {
		win_select(scan - 0x78);
		return;
	}
	if (alt && scan >= 0x02 && scan <= 0x0b) {
		win_select(scan - 0x02);
		return;
	}
	if (alt && scan >= 0x10 && scan <= 0x18) {     /* Alt-Q..O: 11..19 */
		win_select(scan - 0x10 + 10);
		return;
	}
	if (alt && scan == 0x1e) {                      /* Alt-A */
		next_active();
		return;
	}
	if (scan >= 0x3b && scan <= 0x44) {             /* F1..F10 */
		win_select(scan - 0x3b);
		return;
	}
	if (scan >= 0x54 && scan <= 0x5d) {             /* Shift-F1..F10 */
		win_select(scan - 0x54 + 10);
		return;
	}

	switch (scan) {
	case 0x48:                                      /* Up */
		if (shift) scroll_by(rows - 1); else hist_up();
		dirty |= D_INPUT;
		goto done;
	case 0x50:                                      /* Down */
		if (shift) scroll_by(-(rows - 1)); else hist_down();
		dirty |= D_INPUT;
		goto done;
	case 0x4b:                                      /* Left */
		if (ctrl || shift) select_rel(-1);
		else if (ipos > 0) ipos--;
		dirty |= D_INPUT;
		goto done;
	case 0x4d:                                      /* Right */
		if (ctrl || shift) select_rel(1);
		else if (ipos < ilen) ipos++;
		dirty |= D_INPUT;
		goto done;
	case 0x47:                                      /* ClrHome */
		if (shift)
			scroll_by(32000);
		else
			scroll_by(-32000);
		goto done;
	case 0x62:                                      /* Help */
		cmd_input("/help");
		goto done;
	case 0x52:                                      /* Insert */
		paste_start();
		goto done;
	case 0x61:                                      /* Undo */
	case 0x01:                                      /* Esc */
		if (paste_left) {
			paste_stop();
			goto done;
		}
		in[0] = 0;
		ilen = ipos = 0;
		hpos = -1;
		dirty |= D_INPUT;
		goto done;
	case 0x0f:                                      /* Tab */
		tab_complete();
		tabbed = 1;
		dirty |= D_INPUT;
		goto done;
	case 0x1c:                                      /* Return */
	case 0x72:                                      /* Enter */
		if (ilen) {
			char *line = tmp;
			strcpy(line, in);
			hist_add(line);
			hpos = -1;
			in[0] = 0;
			ilen = ipos = 0;
			win[cur].scroll = 0;
			dirty |= D_INPUT | D_STATUS;
			cmd_input(line);
		}
		goto done;
	case 0x0e:                                      /* Backspace */
		if (ipos > 0) {
			memmove(in + ipos - 1, in + ipos, ilen - ipos + 1);
			ipos--;
			ilen--;
		}
		dirty |= D_INPUT;
		goto done;
	case 0x53:                                      /* Delete */
		if (ipos < ilen) {
			memmove(in + ipos, in + ipos + 1, ilen - ipos);
			ilen--;
		}
		dirty |= D_INPUT;
		goto done;
	}

	if (ctrl) {
		switch (asc) {
		case 0x0e: select_rel(1); goto done;           /* ^N */
		case 0x10: select_rel(-1); goto done;          /* ^P */
		case 0x18:                                     /* ^X */
			next_server();
			goto done;
		case 0x11:                                     /* ^Q */
			if (_app)
				cmd_input("/quit");
			goto done;
		case 0x01: ipos = 0; dirty |= D_INPUT; goto done;      /* ^A */
		case 0x05: ipos = ilen; dirty |= D_INPUT; goto done;   /* ^E */
		case 0x15:                                     /* ^U */
			memmove(in, in + ipos, ilen - ipos + 1);
			ilen -= ipos;
			ipos = 0;
			dirty |= D_INPUT;
			goto done;
		case 0x0b: asc = 3; break;                     /* ^K colour */
		case 0x03: break;                              /* ^C colour (irssi) */
		case 0x02: break;                              /* ^B bold */
		case 0x0f: break;                              /* ^O reset */
		case 0x1f: break;                              /* ^_ underline */
		case 0x16: break;                              /* ^V reverse */
		default: goto done;
		}
	}
	if (asc && (asc >= 32 || ctrl)) {
		char s[2];
		s[0] = asc;
		s[1] = 0;
		insert(s);
		dirty |= D_INPUT;
	}
done:
	if (!tabbed)
		comp_start = -1;
}

void ui_tick(void)
{
	unsigned short t = Tgettime();
	short m = (t >> 5) & 63;
	if (m != last_min) {
		last_min = m;
		dirty |= D_STATUS;
	}
	paste_tick();
}

void ui_exit(void)
{
	if (wh >= 0) {
		wind_close(wh);
		wind_delete(wh);
		wh = -1;
	}
	v_clsvwk();
}
