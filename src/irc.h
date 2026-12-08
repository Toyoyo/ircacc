/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * irc.h - IRCACC shared definitions
 */
#ifndef IRC_H
#define IRC_H

#define IRCACC_VERSION "IRCACC 0.1"

#define MAXSRV    16        /* limit for "servers =" (slots, config + ad hoc) */
#define MAXWIN    20        /* hard limit on windows, real limit in cfg */
#define LINEMAX  512        /* IRC protocol line */
#define INPUTMAX 400        /* input line */
#define NAMELEN   65        /* channel/query names, 64 chars */

/* text attribute codes (mIRC compatible) */
#define A_BOLD   "\002"
#define A_COLOR  "\003"
#define A_RESET  "\017"
#define A_REV    "\026"
#define A_UNDER  "\037"

/* theme: mIRC colour codes, always 2 digits */
#define T_TS     "\00314"            /* timestamp            */
#define T_INFO   "\00312-!-\017 "    /* -!- event prefix     */
#define T_NICK   "\00310"            /* nick in events       */
#define T_HILI   "\00313\002"        /* highlighted line     */
#define T_ERR    "\00304"            /* error                */
#define T_ACTION "\00306"            /* * nick action        */
#define T_NOTICE "\00313"            /* -nick- notice        */

/* server states */
enum { S_IDLE, S_CONNECTING, S_REGISTER, S_ONLINE, S_WAIT };

typedef struct {
	char name[32];          /* config tag or "host:port" for ad hoc */
	char host[64];
	unsigned short port;
	char pass[32];
	char nick[24];
	char altnick[24];
	char user[16];
	char real[48];
	char chans[128];        /* autojoin list, comma separated */
	char cmds[192];         /* commands run after connect, '\n' separated */
	char autoconn;
	char used;
	char adhoc;             /* created by /server, not from the config */

	/* runtime */
	char state;
	char wantconn;          /* reconnect wanted */
	char pingsent;          /* our PINGs not answered yet */
	char nicktry;
	short cn;               /* STinG handle */
	unsigned long t_state;  /* time (seconds) state was entered */
	unsigned long t_rx;     /* time last data was received */
	unsigned long t_ping;   /* time our last PING was sent */
	unsigned long t_wait;   /* time a "/wait" in cmds started */
	unsigned short cmdpos;  /* where cmds resume after the /wait */
	short waitsecs;         /* 0 = no /wait pending */
	char me[32];            /* current nick */
	char pfx_mode[8];       /* from 005 PREFIX, e.g. "ov" */
	char pfx_char[8];       /*                    "@+" */
	short uhlen;            /* length of our user@host, 0 = unknown */
	short rlen;
	char rskip;             /* dropping the tail of an overlong line */
	char rbuf[LINEMAX + 2];
} Server;

enum { W_FREE, W_STATUS, W_CHAN, W_QUERY };

typedef struct {
	char type;
	unsigned char srv;      /* server index */
	char act;               /* activity: 0 none,1 events,2 msg,3 hilight */
	char joined;
	char names_done;
	char nick_ovf;          /* nicklist overflowed */
	char name[NAMELEN];
	char topic[128];
	char key[24];           /* channel key, for rejoining */
	char *buf;              /* scrollback, NUL separated lines */
	unsigned short used;
	char *nicks;            /* "@nick\0+nick\0nick\0" */
	unsigned short nused;
	short scroll;           /* rows scrolled back */
} Win;

typedef struct {
	short maxwin;
	short servers;
	unsigned short scrollback;
	unsigned short nicklist;
	short poll;             /* ms between network polls, window open */
	short pollbg;           /* ms between polls, window closed */
	char timestamps;
	char beep;
	char autoopen;          /* open the window after boot */
	short reconnect;        /* seconds, 0 = off */
	char quitmsg[64];
	char nick[24];
	char altnick[24];
	char user[16];
	char real[48];
	short wx, wy, ww, wh;   /* window geometry, 0 = default */
} Config;

extern Config cfg;
extern Server *srv;         /* nsrv slots, allocated at boot */
extern short nsrv;
extern Win win[MAXWIN];
extern short nwin;          /* windows in use (they are compact 0..nwin-1) */
extern short cur;           /* current window */
extern short _app;          /* libcmini: 1 = started as PRG/APP, 0 = ACC */
extern char app_quit;       /* PRG/APP mode: leave the event loop */

/* util.c */
int   fmt(char *out, int size, const char *f, ...);
int   vfmt(char *out, int size, const char *f, void *ap);
void  scopy(char *dst, const char *src, int size);
int   u8_len(char c);
int   u8_strlen(const char *s);
int   irc_casecmp(const char *a, const char *b);
int   irc_ncasecmp(const char *a, const char *b, int n);
char  irc_lower(char c);
int   is_chan(const char *s);
unsigned long now_secs(void);
unsigned long now_ticks(void);    /* 200 Hz */
short clip_open(short create);
void  ui_button(short mx, short my, short clicks);
int   utf8_to_atari(const char *in, char *out, int size);
int   atari_to_utf8(const char *in, char *out, int size);
void  time_str(char *out);
const char *word_match(const char *text, const char *word);

/* cfg.c */
void  cfg_globals(void);
void  cfg_load(void);
void  cfg_reload(void);
void  cfg_save(short x, short y, short w, short h);
void  ui_save(void);
short cfg_server(const char *name, unsigned short port, short slot);
void  cfg_list_unloaded(void);
extern short cfg_extra;

/* ui.c */
void  ui_init(short apid);
void  ui_open(void);
void  ui_closed(void);                 /* AC_CLOSE */
void  ui_message(short *msg);
void  ui_key(short kstate, short key);
void  ui_flush(void);
short ui_is_open(void);
void  ui_tick(void);
void  ui_exit(void);

/* menu.c (program mode only) */
void  menu_install(void);
void  menu_remove(void);
void  menu_selected(short title, short item);
void  ui_dirty_status(void);
void  ui_dirty_topic(void);
void  ui_dirty_all(void);
void  ui_title(void);

/* win.c */
short win_new(char type, short s, const char *name);
short win_find(short s, const char *name);
short win_status(short s);
void  win_close(short w);
void  win_select(short w);
void  win_add(short w, short act, const char *line);
void  win_printf(short w, short act, const char *f, ...);
void  win_clear(short w);
short line_rows(const char *s, short cols);
void  nick_add(short w, const char *nick);
short nick_del(short w, const char *nick);
short nick_find(short w, const char *nick);
char  nick_pfxc(const Server *s, char flags);
short vis_len(const char *p);
void  nick_rename(short w, const char *old, const char *nw);
void  nick_mode(short w, const char *nick, char pfx, char add, Server *s);
void  nick_clear(short w);

/* net.c */
short net_init(void);
void  net_poll(void);
short srv_connect(short s);
void  srv_disconnect(short s, const char *msg);
void  srv_send(short s, const char *line);
void  srv_sendf(short s, const char *f, ...);

/* irc.c */
void  irc_line(short s, char *line);
void  irc_connected(short s);
void  irc_resume(short s);
void  cmd_input(char *text);
extern const char *cmd_names[];

#endif
