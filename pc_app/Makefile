CC = gcc
CFLAGS = -O2 -Wall -Wextra -I. -Ithird_party
SQLITE_CFLAGS = -O2 -DSQLITE_THREADSAFE=1
LDFLAGS = -lssl -lcrypto -lpthread -ldl -lm

OBJS = main.o serial_port.o proto.o db.o cloud_sync.o sqlite3.o
GUI_OBJS = gui_main.o serial_port.o proto.o db.o cloud_sync.o sqlite3.o
GTK_CFLAGS = $(shell pkg-config --cflags gtk+-3.0)
GTK_LIBS = $(shell pkg-config --libs gtk+-3.0)

all: nhom7_pc nhom7_gui

sqlite3.o: third_party/sqlite3.c third_party/sqlite3.h
	$(CC) $(SQLITE_CFLAGS) -c $< -o $@

gui_main.o: gui_main.c
	$(CC) $(CFLAGS) $(GTK_CFLAGS) -c $< -o $@

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

nhom7_pc: $(OBJS)
	$(CC) -o $@ $^ $(LDFLAGS)

nhom7_gui: $(GUI_OBJS)
	$(CC) -o $@ $^ $(LDFLAGS) $(GTK_LIBS)

clean:
	rm -f *.o nhom7_pc nhom7_gui nhom7_data.db*

.PHONY: all clean
