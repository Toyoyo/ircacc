/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * gem.c - minimal AES/VDI trap bindings
 */
#include "gem.h"

static short contrl[12];
short aes_global[15];
static short intin[260];
static short intout[48];
static short ptsin[16];
static short ptsout[16];
static void *addrin[4];
static void *addrout[2];

static void *aespb[6] = { contrl, aes_global, intin, intout, addrin, addrout };
static void *vdipb[5] = { contrl, intin, ptsin, intout, ptsout };

short vdi_handle;

static short aes(short op, short nin, short nout, short nain, short naout)
{
	contrl[0] = op;
	contrl[1] = nin;
	contrl[2] = nout;
	contrl[3] = nain;
	contrl[4] = naout;
	__asm__ volatile (
		"move.l %0,%%d1\n\t"
		"move.w #200,%%d0\n\t"
		"trap #2"
		:
		: "g"(aespb)
		: "d0", "d1", "d2", "a0", "a1", "a2", "memory", "cc");
	return intout[0];
}

static void vdi(short op, short npts, short nint)
{
	contrl[0] = op;
	contrl[1] = npts;
	contrl[3] = nint;
	contrl[5] = 0;
	contrl[6] = vdi_handle;
	__asm__ volatile (
		"move.l %0,%%d1\n\t"
		"move.w #115,%%d0\n\t"
		"trap #2"
		:
		: "g"(vdipb)
		: "d0", "d1", "d2", "a0", "a1", "a2", "memory", "cc");
}

short appl_init(void)
{
	return aes(10, 0, 1, 0, 0);
}

short appl_exit(void)
{
	return aes(19, 0, 1, 0, 0);
}

short menu_register(short apid, const char *name)
{
	intin[0] = apid;
	addrin[0] = (void *)name;
	return aes(35, 1, 1, 1, 0);
}

short ev_mx, ev_my, ev_clicks;

/* MU_BUTTON waits for a left button press, double clicks are counted */
short evnt_multi(short flags, unsigned long ms, short *msg,
                 short *kstate, short *key)
{
	short i;
	for (i = 0; i < 16; i++)
		intin[i] = 0;
	intin[0] = flags;
	intin[1] = 2;
	intin[2] = 1;
	intin[3] = 1;
	intin[14] = (short)(ms & 0xffff);
	intin[15] = (short)(ms >> 16);
	addrin[0] = msg;
	aes(25, 16, 7, 1, 0);
	ev_mx = intout[1];
	ev_my = intout[2];
	ev_clicks = intout[6];
	*kstate = intout[4];
	*key = intout[5];
	return intout[0];
}

short menu_bar(OBJECT *tree, short show)
{
	intin[0] = show;
	addrin[0] = tree;
	return aes(30, 1, 1, 1, 0);
}

short menu_tnormal(OBJECT *tree, short title, short normal)
{
	intin[0] = title;
	intin[1] = normal;
	addrin[0] = tree;
	return aes(33, 2, 1, 1, 0);
}

short form_alert(short def, const char *str)
{
	intin[0] = def;
	addrin[0] = (void *)str;
	return aes(52, 1, 1, 1, 0);
}

short graf_handle(short *wc, short *hc, short *wb, short *hb)
{
	aes(77, 0, 5, 0, 0);
	*wc = intout[1];
	*hc = intout[2];
	*wb = intout[3];
	*hb = intout[4];
	return intout[0];
}

short graf_mouse(short num, void *form)
{
	intin[0] = num;
	addrin[0] = form;
	return aes(78, 1, 1, 1, 0);
}

short wind_create(short kind, short x, short y, short w, short h)
{
	intin[0] = kind;
	intin[1] = x;
	intin[2] = y;
	intin[3] = w;
	intin[4] = h;
	return aes(100, 5, 1, 0, 0);
}

short wind_open(short h, short x, short y, short w, short hh)
{
	intin[0] = h;
	intin[1] = x;
	intin[2] = y;
	intin[3] = w;
	intin[4] = hh;
	return aes(101, 5, 1, 0, 0);
}

short wind_close(short h)
{
	intin[0] = h;
	return aes(102, 1, 1, 0, 0);
}

short wind_delete(short h)
{
	intin[0] = h;
	return aes(103, 1, 1, 0, 0);
}

short wind_get(short h, short field, short *a, short *b, short *c, short *d)
{
	intin[0] = h;
	intin[1] = field;
	aes(104, 2, 5, 0, 0);
	*a = intout[1];
	*b = intout[2];
	*c = intout[3];
	*d = intout[4];
	return intout[0];
}

short wind_set(short h, short field, short a, short b, short c, short d)
{
	intin[0] = h;
	intin[1] = field;
	intin[2] = a;
	intin[3] = b;
	intin[4] = c;
	intin[5] = d;
	return aes(105, 6, 1, 0, 0);
}

short wind_set_str(short h, short field, const char *s)
{
	unsigned long p = (unsigned long)s;
	return wind_set(h, field, (short)(p >> 16), (short)p, 0, 0);
}

short graf_mkstate(short *mx, short *my, short *mb, short *ks)
{
	aes(79, 0, 5, 0, 0);
	*mx = intout[1];
	*my = intout[2];
	*mb = intout[3];
	*ks = intout[4];
	return intout[0];
}

short scrp_read(char *path)
{
	addrin[0] = path;
	return aes(80, 0, 1, 1, 0);
}

short scrp_write(const char *path)
{
	addrin[0] = (void *)path;
	return aes(81, 0, 1, 1, 0);
}

short wind_update(short mode)
{
	intin[0] = mode;
	return aes(107, 1, 1, 0, 0);
}

short wind_calc(short type, short kind, short x, short y, short w, short h,
                short *ox, short *oy, short *ow, short *oh)
{
	intin[0] = type;
	intin[1] = kind;
	intin[2] = x;
	intin[3] = y;
	intin[4] = w;
	intin[5] = h;
	aes(108, 6, 5, 0, 0);
	*ox = intout[1];
	*oy = intout[2];
	*ow = intout[3];
	*oh = intout[4];
	return intout[0];
}

/* ---------------------------------------------------------------- VDI */

short v_opnvwk(short *work_out)
{
	short i;
	for (i = 0; i < 10; i++)
		intin[i] = 1;
	intin[0] = 1;       /* current device (screen) */
	intin[10] = 2;      /* raster coordinates */
	vdi(100, 0, 11);
	vdi_handle = contrl[6];
	for (i = 0; i < 45; i++)
		work_out[i] = intout[i];
	return vdi_handle;
}

void v_clsvwk(void)
{
	vdi(101, 0, 0);
}

void vs_clip(short on, const GRECT *r)
{
	intin[0] = on;
	if (on) {
		ptsin[0] = r->x;
		ptsin[1] = r->y;
		ptsin[2] = r->x + r->w - 1;
		ptsin[3] = r->y + r->h - 1;
	}
	vdi(129, 2, 1);
}

void v_gtextn(short x, short y, const unsigned char *s, short n)
{
	short i;
	if (n > 255)
		n = 255;
	for (i = 0; i < n; i++)
		intin[i] = s[i];
	ptsin[0] = x;
	ptsin[1] = y;
	vdi(8, 1, n);
}

static void vdi1(short op, short v)
{
	intin[0] = v;
	vdi(op, 0, 1);
}

void vst_color(short c)    { vdi1(22, c); }
void vst_effects(short e)  { vdi1(106, e); }
void vswr_mode(short m)    { vdi1(32, m); }
void vsf_color(short c)    { vdi1(25, c); }
void vsf_interior(short i) { vdi1(23, i); }

void vst_alignment(short h, short v)
{
	intin[0] = h;
	intin[1] = v;
	vdi(39, 0, 2);
}

void vr_recfl(short x1, short y1, short x2, short y2)
{
	ptsin[0] = x1;
	ptsin[1] = y1;
	ptsin[2] = x2;
	ptsin[3] = y2;
	vdi(114, 2, 0);
}

void vro_cpyfm(short mode, const short *pxy, MFDB *src, MFDB *dst)
{
	short i;
	intin[0] = mode;
	for (i = 0; i < 8; i++)
		ptsin[i] = pxy[i];
	contrl[7] = (short)((unsigned long)src >> 16);
	contrl[8] = (short)(unsigned long)src;
	contrl[9] = (short)((unsigned long)dst >> 16);
	contrl[10] = (short)(unsigned long)dst;
	vdi(109, 4, 1);
}

short rc_intersect(const GRECT *a, GRECT *b)
{
	short x1 = a->x > b->x ? a->x : b->x;
	short y1 = a->y > b->y ? a->y : b->y;
	short x2 = (a->x + a->w < b->x + b->w) ? a->x + a->w : b->x + b->w;
	short y2 = (a->y + a->h < b->y + b->h) ? a->y + a->h : b->y + b->h;
	b->x = x1;
	b->y = y1;
	b->w = x2 - x1;
	b->h = y2 - y1;
	return (x2 > x1) && (y2 > y1);
}
