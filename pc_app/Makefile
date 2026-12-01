CC = gcc
CFLAGS = -O2 -Wall -Wextra -I. -Ithird_party
SQLITE_CFLAGS = -O2 -DSQLITE_THREADSAFE=1
LDFLAGS = -lssl -lcrypto -lpthread -ldl -lm

OBJS = main.o serial_port.o proto.o db.o cloud_sync.o sqlite3.o

all: nhom7_pc

sqlite3.o: third_party/sqlite3.c third_party/sqlite3.h
	$(CC) $(SQLITE_CFLAGS) -c $< -o $@

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

nhom7_pc: $(OBJS)
	$(CC) -o $@ $^ $(LDFLAGS)

clean:
	rm -f *.o nhom7_pc nhom7_data.db*

.PHONY: all clean
