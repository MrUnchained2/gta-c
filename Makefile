CC      ?= cc
CFLAGS  ?= -O2 -Wall -Wextra -std=c99

gtac: main.c
	$(CC) $(CFLAGS) -o $@ main.c

clean:
	rm -f gtac

.PHONY: clean
