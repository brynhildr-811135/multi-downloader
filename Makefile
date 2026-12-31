CC = gcc
CFLAGS = -O2 -Wall -Wextra -pthread
LDFLAGS = -lssl -lcrypto

ifeq ($(OS),Windows_NT)
  LDFLAGS += -lws2_32 -lcrypt32
endif

CORE = $(wildcard core/*.c)
HDR = $(wildcard headers/*.h)
OUT = out/downloader
GUI = out/downloader-gui

# só a CLI: não precisa do SDL
all: $(OUT)

gui: $(GUI)

$(OUT): main.c $(CORE) $(HDR)
	mkdir -p out
	$(CC) $(CFLAGS) main.c $(CORE) -o $@ $(LDFLAGS)

$(GUI): gui/gui.c $(CORE) $(HDR)
	mkdir -p out
	$(CC) $(CFLAGS) -isystem third_party/nuklear $$(pkg-config --cflags sdl3) gui/gui.c $(CORE) -o $@ $(LDFLAGS) $$(pkg-config --libs sdl3) -lm

test: $(OUT)
	python3 tests/test.py

clean:
	rm -rf out

.PHONY: all gui test clean
