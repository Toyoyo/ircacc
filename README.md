# IRCACC - irssi-like IRC desk accessory for Atari TOS + STinG

A GEM desk accessory (`IRCACC.ACC`) irssi-style IRC client for Atari ST.

![ircacc](/assets/ircacc.png)

## Install
Copy `dist/IRCACC.ACC` and `dist/IRCACC.CFG` to the root of the boot drive
and reboot. Requires STinG (loaded from AUTO). Open it from the Desk menu
("IRC Client"), or set `autoopen = yes`.

### As a program
The same binary also runs as `IRCACC.PRG` / `IRCACC.APP` (handy for testing):
it opens its window at once and installs a small menu bar (Desk menu with
the accessories, File > Quit). Closing the window, File > Quit, `/quit` or
Ctrl-Q disconnects all servers and returns to the desktop. Don't run the PRG while
the ACC is loaded with the same config, or both will use the same nick.

## Build
    make            # builds libcmini if needed, output in dist/

## RAM
About 53 KB code + 16 KB BSS + 8 KB stack, plus one pool allocated at boot:
`servers * 1160 + windows * (scrollback + nicklist)` bytes (default
4 * 1160 + 10 * 2816 = 32.8 KB).
Nothing is allocated afterwards (memory Malloc'd by an accessory after boot
would belong to the running program and vanish when it exits).

## Windows
Window 1 is the status window, shared by all servers like in irssi: when
more than one server is configured its lines are tagged `[server]`. It has
an *active server* (shown in the title, topic and status bar) which receives
commands typed there; Ctrl-X switches it. Channels and queries get their own
windows, renumbered when one is closed, as in irssi.

## Keys
| Key                         | Action                               |
|-----------------------------|--------------------------------------|
| F1..F10, Alt-1..Alt-0       | window 1-10                          |
| Shift-F1..F10, Alt-Q..Alt-O | window 11-20 / 11-19                 |
| Ctrl-X                      | next server (in the status window)   |
| Alt-A                       | next window with activity            |
| Ctrl-N / Ctrl-P, Shift/Ctrl-Left/Right | next / previous window    |
| Shift-Up / Shift-Down       | scroll a page (also window arrows/slider) |
| ClrHome / Shift-ClrHome     | jump to bottom / top                 |
| Up / Down                   | input history                        |
| Tab                         | complete command (`/dis` -> `/disconnect`) or nick; repeat to cycle |
| Esc / Undo                  | clear input line (or stop a paste)   |
| Mouse drag / double click   | copy text / a word to the clipboard  |
| Insert                      | paste (several lines: confirm, then sent like irssi) |
| Ctrl-A / Ctrl-E / Ctrl-U    | line start / end / delete to start   |
| Ctrl-B, Ctrl-C/Ctrl-K, Ctrl-_, Ctrl-V, Ctrl-O | bold, colour (`^C4red`, `^C4,1red on black`), underline, reverse, reset |
| Help                        | /help                                |
| Ctrl-Q                      | quit (program mode only)             |

Copy and paste use the GEM clipboard (`SCRAP.TXT` in the folder set with
the AES, `CLIPBRD` on the boot drive if none is), so they work with other
GEM programs.  A selection covers the visible text; wrapped lines are
joined again and formatting codes dropped.  The input line can be
selected the same way (codes kept), and a click there moves the cursor;
so can the topic bar.  A paste of one line goes into
the input line; more lines are sent as typed after a confirmation: 5 at
once, then one every 2.2 s (irssi's flood control), Esc stops.

## Commands
`/N` (window N), `/win N|next|prev|close`, `/server` (list servers, `*` =
active), `/server name|host [port]` and `/connect name|host [port]` (connect,
or make it the active server if already connected; a configured server is
only reused when the port matches, another port creates a separate
`host:port` entry), `/connect` (connect the active server), `/disconnect [msg]`, `/quit [msg]` (disconnects all),
`/join #chan [key]`, `/part [#chan] [msg]`, `/close` (`/wc`),
`/msg nick text`, `/query nick [text]`, `/me action`, `/notice nick text`,
`/nick new`, `/topic [text]`, `/names`, `/kick nick [why]`,
`/op /deop /voice /devoice nick`, `/mode ...`, `/away [msg]`,
`/ctcp nick cmd`, `/quote raw`, `/clear`, `/reload`, `/save`, `/help`.
Unknown commands are sent to the server as-is (`/whois nick`, `/list`, ...).
`//text` sends a line starting with `/`.

## Configuration (IRCACC.CFG)
See the commented sample in `ircacc.cfg`. Global keys: `nick altnick user
realname quitmsg servers windows scrollback nicklist autoopen timestamps beep
reconnect poll pollbg window=x,y,w,h`. Any number of `[server]` blocks with
`name host port password nick altnick user realname channels autoconnect`
and any number of `command =` lines run after connecting, before the
channels are joined (e.g. `command = /msg NickServ identify secret`).
`command = /wait N` (1..60 s) holds the following commands and the joins,
so NickServ has time to identify you.
`channels` is sent as a JOIN: `#a,#b` or with keys `#locked,#b secret`
(keyed channels first, keys in the same order).
`autoconnect` defaults to `no`: connect with `/connect` (the active server
of the status window, Ctrl-X to change it) or `/connect name`.
Comments must be on their own line (`#` starts channel names).

At most `servers` (default 4, max 16) servers are loaded at a time
(autoconnect ones first, then in
file order); the others cost no RAM and are read from the file when
needed: `/server` lists them as "not loaded", `/connect name` loads one
into a free slot, or replaces an idle (offline) server, closing that
server's windows. A server that is connected or waiting to reconnect is
never replaced (`/disconnect` it first).

`/save` writes the window's current position and size into the file as
`window = x,y,w,h` (only that line changes: an existing global `window`
line, else the commented `# window =` example, else a new line after the
last global setting).  Moving or sizing the window never writes the file.

`/reload` re-reads the file (from the path found at boot). Global options
apply at once; servers are matched by `name`: existing ones are updated
(a live connection is kept, new host/nick apply on the next connect), new
ones are announced in the status window and connect if `autoconnect = yes`. Servers removed
from the file are left alone. `windows`, `scrollback` and `nicklist` need a
reboot since that memory is allocated once at boot.

## Notes
* `autoopen`: during the first minute after boot the window is reopened if
  something closes it before you've used it (the desktop starting, or a
  `#Z` autostart program).
* Text is converted between UTF-8 (falls back to Latin-1) and the Atari charset.
* mIRC colours/bold/underline/reverse are shown; colours need >= 4 colours.
* CTCP VERSION/PING/TIME are answered automatically, at most 3 replies per
  10 seconds (a CTCP flood can't get you kicked for excess flood).
* Clicks and keys that reach the window while a menu or another program's
  dialog is open over it (they were meant for that) are ignored, and so are
  the TOS mouse keys (Alt+arrows/Insert/ClrHome).
* `beep = on` rings for highlights and private messages while you're in
  another window or the window is closed, at most once every 3 seconds.
* Long messages (also `/me` and `/notice`) are split like irssi does, so each
  part still fits the 512 byte IRC line once the server adds your
  `nick!user@host`; parts end at a space when possible.
* Channel and query names can be up to 64 characters; longer ones are
  refused (`/join`) or left (a forced join) rather than cut, since a cut
  name would be another channel.
* Connections are cleartext (TLS is far too slow on a 68000). For anything
  sensitive (NickServ passwords in `command =` lines...) connect through a
  TLS tunnel such as stunnel on a gateway machine.
* Lost connections are retried every `reconnect` seconds; channels are rejoined
  (with their key, from `/join #chan key` or the channel mode).
* Link check: after 2 minutes without data the server is PINGed; the link is
  only dropped after 3 PINGs a minute apart got no answer ("No reply to 3
  PINGs"). Anything received meanwhile, even late, keeps the link up.
* `resolve()` (DNS) blocks briefly; dotted IPs avoid that.

## License
Copyright (C) 2026 Toyoyo Toyo

IRCACC is free software: you can redistribute it and/or modify it under the
terms of the GNU General Public License as published by the Free Software
Foundation, either version 2 of the License, or (at your option) any later
version. It comes without any warranty; see `LICENSE` for the details.

Third-party parts:
* `deps/libcmini`: the small C library IRCACC is linked with, under the
  GNU LGPL 2.1 (`deps/libcmini/LICENSE.txt`).
* `src/transprt.h`: the STinG API header, by Peter Rottengatter, Ulf Ronald
  Andersson, Miro Kropacek and Thorsten Otto. STinG's sources are at
  <https://github.com/th-otto/STinG>; no licence is stated there, the header
  is included as the interface IRCACC needs to talk to STinG.
