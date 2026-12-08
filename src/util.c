/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * util.c - small helpers: formatter, strings, charset, time
 */
#include <stdarg.h>
#include <string.h>
#include <mint/osbind.h>
#include "irc.h"

/* tiny printf: %s %d %u %c %02d %ld %lu %% */
int vfmt(char *out, int size, const char *f, void *vap)
{
	va_list *ap = (va_list *)vap;
	char *o = out, *end = out + size - 1;
	char num[12];

	while (*f && o < end) {
		const char *s;
		int width = 0, zero = 0, islong = 0;
		unsigned long u;
		int neg;

		if (*f != '%') {
			*o++ = *f++;
			continue;
		}
		f++;
		if (*f == '0') {
			zero = 1;
			f++;
		}
		while (*f >= '0' && *f <= '9')
			width = width * 10 + (*f++ - '0');
		if (*f == 'l') {
			islong = 1;
			f++;
		}
		switch (*f) {
		case 's':
			s = va_arg(*ap, const char *);
			if (!s)
				s = "";
			while (*s && o < end)
				*o++ = *s++;
			break;
		case 'c':
			*o++ = (char)va_arg(*ap, int);
			break;
		case 'd':
		case 'u':
			if (islong)
				u = va_arg(*ap, unsigned long);
			else
				u = va_arg(*ap, unsigned int);
			neg = (*f == 'd' && (long)u < 0);
			if (neg)
				u = -(long)u;
			{
				int n = 0;
				do {
					num[n++] = '0' + (u % 10);
					u /= 10;
				} while (u && n < 11);
				if (neg && o < end)
					*o++ = '-';
				while (width > n && o < end) {
					*o++ = zero ? '0' : ' ';
					width--;
				}
				while (n && o < end)
					*o++ = num[--n];
			}
			break;
		case '%':
			*o++ = '%';
			break;
		case 0:
			f--;
			break;
		}
		f++;
	}
	*o = 0;
	return o - out;
}

int fmt(char *out, int size, const char *f, ...)
{
	va_list ap;
	int r;
	va_start(ap, f);
	r = vfmt(out, size, f, &ap);
	va_end(ap);
	return r;
}

void scopy(char *dst, const char *src, int size)
{
	while (--size > 0 && *src)
		*dst++ = *src++;
	*dst = 0;
}

/* RFC1459 casemapping */
char irc_lower(char c)
{
	if (c >= 'A' && c <= ']')
		return c + 32;
	if (c == '~')
		return '^';
	return c;
}

int irc_ncasecmp(const char *a, const char *b, int n)
{
	while (n-- > 0) {
		char x = irc_lower(*a++), y = irc_lower(*b++);
		if (x != y)
			return x - y;
		if (!x)
			break;
	}
	return 0;
}

int irc_casecmp(const char *a, const char *b)
{
	return irc_ncasecmp(a, b, 0x7fff);
}

int is_chan(const char *s)
{
	return s && (*s == '#' || *s == '&' || *s == '!' || *s == '+');
}

/* find whole word (case insensitive) in text, skipping nothing fancy */
const char *word_match(const char *text, const char *word)
{
	int n = strlen(word);
	const char *p;
	if (!n)
		return 0;
	for (p = text; *p; p++) {
		if (irc_ncasecmp(p, word, n) == 0) {
			char b = (p == text) ? ' ' : p[-1];
			char a = p[n];
			int bw = (b >= 'a' && b <= 'z') || (b >= 'A' && b <= 'Z') || (b >= '0' && b <= '9');
			int aw = (a >= 'a' && a <= 'z') || (a >= 'A' && a <= 'Z') || (a >= '0' && a <= '9');
			if (!bw && !aw)
				return p;
		}
	}
	return 0;
}

static long rd_hz200(void)
{
	return *(volatile long *)0x4ba;
}

unsigned long now_secs(void)
{
	return (unsigned long)Supexec(rd_hz200) / 200;
}

unsigned long now_ticks(void)
{
	return (unsigned long)Supexec(rd_hz200);
}

void time_str(char *out)
{
	unsigned short t = Tgettime();
	fmt(out, 6, "%02d:%02d", (t >> 11) & 31, (t >> 5) & 63);
}

/* ------------------------------------------------------------ charset */

/* Unicode code points of Atari ST characters 0x80-0xFF */
static const unsigned short atari_hi[128] = {
	0x00C7,0x00FC,0x00E9,0x00E2,0x00E4,0x00E0,0x00E5,0x00E7,
	0x00EA,0x00EB,0x00E8,0x00EF,0x00EE,0x00EC,0x00C4,0x00C5,
	0x00C9,0x00E6,0x00C6,0x00F4,0x00F6,0x00F2,0x00FB,0x00F9,
	0x00FF,0x00D6,0x00DC,0x00A2,0x00A3,0x00A5,0x00DF,0x0192,
	0x00E1,0x00ED,0x00F3,0x00FA,0x00F1,0x00D1,0x00AA,0x00BA,
	0x00BF,0x2310,0x00AC,0x00BD,0x00BC,0x00A1,0x00AB,0x00BB,
	0x00E3,0x00F5,0x00D8,0x00F8,0x0153,0x0152,0x00C0,0x00C3,
	0x00D5,0x00A8,0x00B4,0x2020,0x00B6,0x00A9,0x00AE,0x2122,
	0x0133,0x0132,0x05D0,0x05D1,0x05D2,0x05D3,0x05D4,0x05D5,
	0x05D6,0x05D7,0x05D8,0x05D9,0x05DB,0x05DC,0x05DE,0x05E0,
	0x05E1,0x05E2,0x05E4,0x05E6,0x05E7,0x05E8,0x05E9,0x05EA,
	0x05DF,0x05DA,0x05DD,0x05E3,0x05E5,0x00A7,0x2227,0x221E,
	0x03B1,0x03B2,0x0393,0x03C0,0x03A3,0x03C3,0x00B5,0x03C4,
	0x03A6,0x0398,0x03A9,0x03B4,0x222E,0x03C6,0x2208,0x2229,
	0x2261,0x00B1,0x2265,0x2264,0x2320,0x2321,0x00F7,0x2248,
	0x00B0,0x2219,0x00B7,0x221A,0x207F,0x00B2,0x00B3,0x00AF
};

static char uni_to_atari(unsigned long u)
{
	int i;
	if (u < 0x80)
		return (char)u;
	/* the table only holds U+00A0..U+05EA and U+2020..U+2321: skip the
	 * scan for the rest (emoji, CJK...), it costs ~0.4 ms per char */
	if (u <= 0x5EA || (u >= 0x2020 && u <= 0x2321))
		for (i = 0; i < 128; i++)
			if (atari_hi[i] == u)
				return (char)(0x80 + i);
	switch (u) {
	case 0x2018: case 0x2019: case 0x201A: case 0x2032: return '\'';
	case 0x201C: case 0x201D: case 0x201E: case 0x2033: return '"';
	case 0x2010: case 0x2011: case 0x2012: case 0x2013:
	case 0x2014: case 0x2015: case 0x2212: return '-';
	case 0x2026: return '.';
	case 0x00A0: return ' ';
	case 0x20AC: return 'E';
	case 0x00D7: return 'x';
	case 0x00C8: case 0x00CA: case 0x00CB: return 'E';
	case 0x00C1: case 0x00C2: return 'A';
	case 0x00CC: case 0x00CD: case 0x00CE: case 0x00CF: return 'I';
	case 0x00D2: case 0x00D3: case 0x00D4: return 'O';
	case 0x00D9: case 0x00DA: case 0x00DB: return 'U';
	case 0x00FD: return 'y';
	}
	return '?';
}

/* decode UTF-8 (falling back to Latin-1 for invalid bytes) into Atari charset */
int utf8_to_atari(const char *in, char *out, int size)
{
	const unsigned char *p = (const unsigned char *)in;
	char *o = out, *end = out + size - 1;

	while (*p && o < end) {
		unsigned long u;
		int n, i;
		unsigned char c = *p;
		if (c < 0x80) {
			*o++ = *p++;
			continue;
		}
		if ((c & 0xE0) == 0xC0) { n = 1; u = c & 0x1F; }
		else if ((c & 0xF0) == 0xE0) { n = 2; u = c & 0x0F; }
		else if ((c & 0xF8) == 0xF0) { n = 3; u = c & 0x07; }
		else { n = -1; u = 0; }
		for (i = 1; n > 0 && i <= n; i++) {
			if ((p[i] & 0xC0) != 0x80) {
				n = -1;
				break;
			}
			u = (u << 6) | (p[i] & 0x3F);
		}
		if (n > 0 && u < 0x80)  /* overlong: would sneak in CR, LF... */
			n = -1;
		if (n < 0) {            /* not UTF-8: treat as Latin-1 */
			*o++ = uni_to_atari(c);
			p++;
		} else {
			*o++ = uni_to_atari(u);
			p += n + 1;
		}
	}
	*o = 0;
	return o - out;
}

/* UTF-8 bytes of an Atari character, and of a string */
int u8_len(char c)
{
	unsigned char u = c;
	return u < 0x80 ? 1 : atari_hi[u - 0x80] < 0x800 ? 2 : 3;
}

int u8_strlen(const char *s)
{
	int n = 0;
	while (*s)
		n += u8_len(*s++);
	return n;
}

int atari_to_utf8(const char *in, char *out, int size)
{
	const unsigned char *p = (const unsigned char *)in;
	char *o = out, *end = out + size - 1;

	while (*p && o < end) {
		unsigned short u = *p < 0x80 ? *p : atari_hi[*p - 0x80];
		if (u < 0x80)
			*o++ = (char)u;
		else if (u < 0x800) {
			if (o + 2 > end)
				break;
			*o++ = 0xC0 | (u >> 6);
			*o++ = 0x80 | (u & 0x3F);
		} else {
			if (o + 3 > end)
				break;
			*o++ = 0xE0 | (u >> 12);
			*o++ = 0x80 | ((u >> 6) & 0x3F);
			*o++ = 0x80 | (u & 0x3F);
		}
		p++;
	}
	*o = 0;
	return o - out;
}
