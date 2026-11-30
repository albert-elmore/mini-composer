CC = cc
CFLAGS = -std=c99 -Wall -Wextra -Wno-unused-function -O2 -I.

.PHONY: all test clean

all: mia

mia: main.c term.c audio.c ui.c ui.h audio.h engine.c engine.h tables.c jamwire.h
	$(CC) $(CFLAGS) -o mia main.c term.c audio.c ui.c engine.c tables.c -lncurses -framework AudioToolbox -framework CoreFoundation -framework CoreGraphics

test: test_ui
	./test_ui

test_ui: test_ui.c ui.c ui.h engine.c tables.c engine.h
	$(CC) $(CFLAGS) -o test_ui test_ui.c ui.c engine.c tables.c

clean:
	rm -f mia test_ui
