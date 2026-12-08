#ifndef SERIAL_PORT_H
#define SERIAL_PORT_H

#include <stdbool.h>
#include <stddef.h>

#ifdef _WIN32
#include <windows.h>
typedef HANDLE serial_handle_t;
#define SERIAL_INVALID_HANDLE INVALID_HANDLE_VALUE
#else
typedef int serial_handle_t;
#define SERIAL_INVALID_HANDLE (-1)
#endif

serial_handle_t serial_open(const char *device, unsigned long baudrate);
void serial_close(serial_handle_t h);
int serial_write_all(serial_handle_t h, const char *data, size_t len);
int serial_read_nonblock(serial_handle_t h, char *buf, size_t max_len);
bool serial_is_open(serial_handle_t h);
void serial_detect_default_port(char *out, size_t out_sz);

#endif /* SERIAL_PORT_H */
