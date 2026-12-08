CC ?= gcc
CFLAGS = -O2 -Wall -Wextra -I. -Ithird_party
SQLITE_CFLAGS = -O2 -DSQLITE_THREADSAFE=1

UNAME_S := $(shell uname -s 2>/dev/null || echo Windows)

ifeq ($(findstring MINGW,$(UNAME_S))$(findstring MSYS,$(UNAME_S))$(findstring CYGWIN,$(UNAME_S))$(findstring Windows,$(UNAME_S)),)
  EXE =
  ifeq ($(UNAME_S),Darwin)
    OPENSSL_CFLAGS := $(shell pkg-config --cflags openssl 2>/dev/null || (command -v brew >/dev/null && echo "-I$$(brew --prefix openssl)/include"))
    OPENSSL_LIBS   := $(shell pkg-config --libs openssl 2>/dev/null || (command -v brew >/dev/null && echo "-L$$(brew --prefix openssl)/lib -lssl -lcrypto") || echo "-lssl -lcrypto")
    CFLAGS += $(OPENSSL_CFLAGS)
    LDFLAGS = $(OPENSSL_LIBS) -lpthread -ldl -lm
  else
    LDFLAGS = -lssl -lcrypto -lpthread -ldl -lm
  endif
else
  EXE = .exe
  LDFLAGS = -lwinhttp -lm
endif

HAS_GTK := $(shell pkg-config --exists gtk+-3.0 2>/dev/null && echo yes || echo no)
GTK_CFLAGS := $(shell pkg-config --cflags gtk+-3.0 2>/dev/null)
GTK_LIBS   := $(shell pkg-config --libs gtk+-3.0 2>/dev/null)

OBJS = main.o serial_port.o proto.o db.o cloud_sync.o sqlite3.o
GUI_OBJS = gui_main.o serial_port.o proto.o db.o cloud_sync.o sqlite3.o

CLI_BIN = nhom7_pc$(EXE)
GUI_BIN = nhom7_gui$(EXE)

ifeq ($(HAS_GTK),yes)
  DEFAULT_TARGETS = $(CLI_BIN) $(GUI_BIN)
else
  DEFAULT_TARGETS = $(CLI_BIN) gui_notice
endif

all: $(DEFAULT_TARGETS)

cli: $(CLI_BIN)

gui: $(GUI_BIN)

gui_notice:
	@echo "[INFO] GTK3 (gtk+-3.0) not found -> built $(CLI_BIN) (CLI) only."
	@echo "       To also build $(GUI_BIN), install GTK3 dev package:"
	@echo "         Ubuntu/Debian : sudo apt install libgtk-3-dev pkg-config"
	@echo "         macOS         : brew install gtk+3 pkg-config"
	@echo "         Windows MSYS2 : pacman -S mingw-w64-ucrt-x86_64-gtk3 mingw-w64-ucrt-x86_64-pkgconf"

sqlite3.o: third_party/sqlite3.c third_party/sqlite3.h
	$(CC) $(SQLITE_CFLAGS) -c $< -o $@

gui_main.o: gui_main.c
	$(CC) $(CFLAGS) $(GTK_CFLAGS) -c $< -o $@

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

$(CLI_BIN): $(OBJS)
	$(CC) -o $@ $^ $(LDFLAGS)

$(GUI_BIN): $(GUI_OBJS)
	$(CC) -o $@ $^ $(LDFLAGS) $(GTK_LIBS)

clean:
	rm -f *.o nhom7_pc nhom7_pc.exe nhom7_gui nhom7_gui.exe nhom7_data.db*

.PHONY: all cli gui gui_notice clean
