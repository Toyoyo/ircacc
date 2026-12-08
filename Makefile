# IRCACC - IRC client desk accessory for Atari TOS + STinG

SOURCES_DIR=./src
BUILD_DIR=./build
DIST_DIR=./dist
LIBCMINI=./deps/libcmini

CROSS=m68k-atari-mintelf-
CC=$(CROSS)gcc
STRIP=$(CROSS)strip

CFLAGS=-c -m68000 -Os -fomit-frame-pointer -ffunction-sections -fdata-sections \
	-Wall -Wno-pointer-sign -nostdlib -nostdinc -I$(LIBCMINI)/include
LDFLAGS=-s -Wl,--gc-sections -L$(LIBCMINI)/build -lcmini -lgcc

SRCS=main.c gem.c util.c cfg.c win.c net.c irc.c ui.c menu.c clip.c
OBJS=$(addprefix $(BUILD_DIR)/,$(SRCS:.c=.o))

all: dist

$(LIBCMINI)/build/libcmini.a:
	cd $(LIBCMINI) ; make

$(BUILD_DIR)/%.o: $(SOURCES_DIR)/%.c $(SOURCES_DIR)/irc.h $(SOURCES_DIR)/gem.h
	@mkdir -p $(BUILD_DIR)
	$(CC) $(CFLAGS) $< -o $@

$(BUILD_DIR)/ircacc.acc: $(LIBCMINI)/build/libcmini.a $(OBJS)
	$(CC) -nostdlib $(LIBCMINI)/build/objs/crt0.o $(OBJS) -o $@ $(LDFLAGS)

dist: $(BUILD_DIR)/ircacc.acc
	mkdir -p $(DIST_DIR)
	cp $(BUILD_DIR)/ircacc.acc $(DIST_DIR)/IRCACC.ACC
	$(STRIP) -s $(DIST_DIR)/IRCACC.ACC
	cp $(DIST_DIR)/IRCACC.ACC $(DIST_DIR)/IRCACC.PRG   # same binary runs as a program
	cp ircacc.cfg $(DIST_DIR)/IRCACC.CFG
	ls -l $(DIST_DIR)

clean:
	rm -rf $(BUILD_DIR) $(DIST_DIR)
	cd $(LIBCMINI) ; make clean

.PHONY: all dist clean
