CC = cc
CFLAGS = -O2
AR = ar
WARNINGS = -std=c11 -Wall -Wextra -Wpedantic

SOURCES = $(wildcard src/*.c)
HEADERS = $(wildcard src/*.h)
OBJECTS = $(patsubst src/%.c,build/obj/%.o,$(SOURCES))
SANITIZE_FLAGS = -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer
SANITIZE_OBJECTS = $(patsubst src/%.c,build/obj-sanitize/%.o,$(SOURCES))

.PHONY: all clean

all: libnutexbiber.a

# Every object depends on every header: a change to one rebuilds them all, as the headers are few and change together.
libnutexbiber.a: $(OBJECTS)
	rm -f $@
	$(AR) rcs $@ $(OBJECTS)

build/obj/%.o: src/%.c $(HEADERS) Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(WARNINGS) -c -o $@ $<

# The library with AddressSanitizer and UndefinedBehaviorSanitizer, for a program built with them (NuTeX's `make sanitize`).
build/libnutexbiber-sanitize.a: $(SANITIZE_OBJECTS)
	rm -f $@
	$(AR) rcs $@ $(SANITIZE_OBJECTS)

build/obj-sanitize/%.o: src/%.c $(HEADERS) Makefile
	@mkdir -p $(@D)
	$(CC) $(SANITIZE_FLAGS) $(WARNINGS) -c -o $@ $<

clean:
	rm -rf build libnutexbiber.a
