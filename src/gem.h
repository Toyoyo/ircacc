/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * gem.h - minimal AES/VDI bindings (only what IRCACC needs)
 */
#ifndef GEM_H
#define GEM_H

typedef struct { short x, y, w, h; } GRECT;

typedef struct {
	void *fd_addr;
	short fd_w, fd_h, fd_wdwidth, fd_stand, fd_nplanes;
	short fd_r1, fd_r2, fd_r3;
} MFDB;

typedef struct {
	short ob_next, ob_head, ob_tail;
	unsigned short ob_type, ob_flags, ob_state;
	long ob_spec;
	short ob_x, ob_y, ob_width, ob_height;
} OBJECT;

#define G_BOX     20
#define G_IBOX    25
#define G_STRING  28
#define G_TITLE   32
#define LASTOB    0x20
#define DISABLED  0x08

#define MN_SELECTED 10

/* evnt_multi flags */
#define MU_KEYBD   0x01
#define MU_BUTTON  0x02
#define MU_MESAG   0x10
#define MU_TIMER   0x20

/* messages */
#define WM_REDRAW   20
#define WM_TOPPED   21
#define WM_CLOSED   22
#define WM_FULLED   23
#define WM_ARROWED  24
#define WM_VSLID    26
#define WM_SIZED    27
#define WM_MOVED    28
#define WM_ONTOP    31
#define AC_OPEN     40
#define AC_CLOSE    41

/* WM_ARROWED actions */
#define WA_UPPAGE 0
#define WA_DNPAGE 1
#define WA_UPLINE 2
#define WA_DNLINE 3

/* window parts */
#define NAME     0x0001
#define CLOSER   0x0002
#define FULLER   0x0004
#define MOVER    0x0008
#define SIZER    0x0020
#define UPARROW  0x0040
#define DNARROW  0x0080
#define VSLIDE   0x0100

/* wind_get/set fields */
#define WF_NAME       2
#define WF_WORKXYWH   4
#define WF_CURRXYWH   5
#define WF_PREVXYWH   6
#define WF_FULLXYWH   7
#define WF_VSLIDE     9
#define WF_TOP       10
#define WF_FIRSTXYWH 11
#define WF_NEXTXYWH  12
#define WF_VSLSIZE   16

#define BEG_UPDATE 1
#define END_UPDATE 0
#define BEG_MCTRL  3
#define END_MCTRL  2
#define M_OFF    256
#define M_ON     257
#define ARROW      0

/* AES */
short appl_init(void);
short appl_exit(void);
short menu_register(short apid, const char *name);
short evnt_multi(short flags, unsigned long ms, short *msg,
                 short *kstate, short *key);
extern short ev_mx, ev_my, ev_clicks;  /* mouse of the last evnt_multi */
short graf_mkstate(short *mx, short *my, short *mb, short *ks);
short scrp_read(char *path);
short scrp_write(const char *path);
short form_alert(short def, const char *str);
short menu_bar(OBJECT *tree, short show);
short menu_tnormal(OBJECT *tree, short title, short normal);
short graf_handle(short *wc, short *hc, short *wb, short *hb);
short graf_mouse(short num, void *form);
short wind_create(short kind, short x, short y, short w, short h);
short wind_open(short h, short x, short y, short w, short hh);
short wind_close(short h);
short wind_delete(short h);
short wind_get(short h, short field, short *a, short *b, short *c, short *d);
short wind_set(short h, short field, short a, short b, short c, short d);
short wind_set_str(short h, short field, const char *s);
short wind_update(short mode);
short wind_calc(short type, short kind, short x, short y, short w, short h,
                short *ox, short *oy, short *ow, short *oh);

/* VDI */
extern short vdi_handle;
short v_opnvwk(short *work_out);
void  v_clsvwk(void);
void  vs_clip(short on, const GRECT *r);
void  v_gtextn(short x, short y, const unsigned char *s, short n);
void  vst_color(short c);
void  vst_effects(short e);
void  vst_alignment(short h, short v);
void  vswr_mode(short m);
void  vsf_color(short c);
void  vsf_interior(short i);
void  vr_recfl(short x1, short y1, short x2, short y2);
void  vro_cpyfm(short mode, const short *pxy, MFDB *src, MFDB *dst);

short rc_intersect(const GRECT *a, GRECT *b);

#endif
