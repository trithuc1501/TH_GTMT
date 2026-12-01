#define _CRT_SECURE_NO_WARNINGS
#include "serial_port.h"
#include <stdio.h>
#include <string.h>

#ifdef _WIN32

serial_handle_t serial_open(const char *device, unsigned long baudrate)
{
  char full_name[64];
  if (strncmp(device, "\\\\.\\", 4) == 0) {
    snprintf(full_name, sizeof(full_name), "%s", device);
  } else {
    snprintf(full_name, sizeof(full_name), "\\\\.\\%s", device);
  }

  HANDLE port = CreateFileA(full_name,
                            GENERIC_READ | GENERIC_WRITE,
                            0,
                            NULL,
                            OPEN_EXISTING,
                            FILE_ATTRIBUTE_NORMAL,
                            NULL);
  if (port == INVALID_HANDLE_VALUE) {
    return INVALID_HANDLE_VALUE;
  }

  FlushFileBuffers(port);

  COMMTIMEOUTS timeouts = { 0 };
  timeouts.ReadIntervalTimeout = MAXDWORD;
  timeouts.ReadTotalTimeoutConstant = 0;
  timeouts.ReadTotalTimeoutMultiplier = 0;
  timeouts.WriteTotalTimeoutConstant = 200;
  timeouts.WriteTotalTimeoutMultiplier = 0;
  if (!SetCommTimeouts(port, &timeouts)) {
    CloseHandle(port);
    return INVALID_HANDLE_VALUE;
  }

  DCB dcb = { 0 };
  dcb.DCBlength = sizeof(DCB);
  if (!GetCommState(port, &dcb)) {
    CloseHandle(port);
    return INVALID_HANDLE_VALUE;
  }
  dcb.BaudRate = baudrate;
  dcb.ByteSize = 8;
  dcb.Parity = NOPARITY;
  dcb.StopBits = ONESTOPBIT;
  dcb.fDtrControl = DTR_CONTROL_ENABLE;
  dcb.fRtsControl = RTS_CONTROL_DISABLE;
  if (!SetCommState(port, &dcb)) {
    CloseHandle(port);
    return INVALID_HANDLE_VALUE;
  }

  return port;
}

void serial_close(serial_handle_t h)
{
  if (h != INVALID_HANDLE_VALUE) {
    CloseHandle(h);
  }
}

int serial_write_all(serial_handle_t h, const char *data, size_t len)
{
  DWORD written = 0;
  if (h == INVALID_HANDLE_VALUE) return -1;
  if (!WriteFile(h, data, (DWORD)len, &written, NULL)) {
    return -1;
  }
  return (written == len) ? (int)written : -1;
}

int serial_read_nonblock(serial_handle_t h, char *buf, size_t max_len)
{
  DWORD bytes_read = 0;
  if (h == INVALID_HANDLE_VALUE) return -1;
  if (!ReadFile(h, buf, (DWORD)max_len, &bytes_read, NULL)) {
    return -1;
  }
  return (int)bytes_read;
}

bool serial_is_open(serial_handle_t h)
{
  return h != INVALID_HANDLE_VALUE;
}

#else /* POSIX / Linux */

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <termios.h>
#include <unistd.h>

static speed_t map_baud(unsigned long baud)
{
  switch (baud) {
    case 9600:   return B9600;
    case 19200:  return B19200;
    case 38400:  return B38400;
    case 57600:  return B57600;
    case 115200:
    default:     return B115200;
  }
}

serial_handle_t serial_open(const char *device, unsigned long baudrate)
{
  int fd = open(device, O_RDWR | O_NOCTTY | O_NONBLOCK);
  if (fd < 0) {
    return -1;
  }

  struct termios tty;
  if (tcgetattr(fd, &tty) != 0) {
    close(fd);
    return -1;
  }

  cfmakeraw(&tty);
  speed_t spd = map_baud(baudrate);
  cfsetispeed(&tty, spd);
  cfsetospeed(&tty, spd);

  tty.c_cflag |= (CLOCAL | CREAD);
  tty.c_cflag &= ~PARENB;
  tty.c_cflag &= ~CSTOPB;
  tty.c_cflag &= ~CSIZE;
  tty.c_cflag |= CS8;
#ifdef CRTSCTS
  tty.c_cflag &= ~CRTSCTS;
#endif
  tty.c_cc[VMIN] = 0;
  tty.c_cc[VTIME] = 0;

  if (tcsetattr(fd, TCSANOW, &tty) != 0) {
    close(fd);
    return -1;
  }

  tcflush(fd, TCIOFLUSH);
  return fd;
}

void serial_close(serial_handle_t h)
{
  if (h >= 0) {
    close(h);
  }
}

int serial_write_all(serial_handle_t h, const char *data, size_t len)
{
  size_t sent = 0;
  if (h < 0) return -1;
  while (sent < len) {
    ssize_t n = write(h, data + sent, len - sent);
    if (n < 0) {
      if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
        usleep(1000);
        continue;
      }
      return -1;
    }
    sent += (size_t)n;
  }
  return (int)sent;
}

int serial_read_nonblock(serial_handle_t h, char *buf, size_t max_len)
{
  if (h < 0) return -1;

  struct pollfd pfd;
  pfd.fd = h;
  pfd.events = POLLIN;
  pfd.revents = 0;

  int prc = poll(&pfd, 1, 0);
  if (prc < 0) {
    if (errno == EINTR) return 0;
    return -1;
  }
  if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
    return -1;
  }
  if (!(pfd.revents & POLLIN)) {
    return 0; /* No data available yet */
  }

  ssize_t n = read(h, buf, max_len);
  if (n < 0) {
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
      return 0;
    }
    return -1;
  }
  if (n == 0) {
    /* POLLIN was ready yet read returned 0 -> device disconnected */
    return -1;
  }
  return (int)n;
}

bool serial_is_open(serial_handle_t h)
{
  return h >= 0;
}

#endif
