#define _CRT_SECURE_NO_WARNINGS
#include "cloud_sync.h"
#include "db.h"
#include "proto.h"
#include "serial_port.h"

#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <conio.h>
#include <windows.h>
static void sleep_ms(int ms) { Sleep(ms); }
#else
#include <sys/select.h>
#include <unistd.h>
static void sleep_ms(int ms) { usleep((useconds_t)ms * 1000u); }
#endif

static volatile sig_atomic_t g_running = 1;
static void on_sigint(int sig)
{
  (void)sig;
  g_running = 0;
}

static void current_iso_timestamp(char *buf, size_t sz)
{
  time_t now = time(NULL);
  struct tm tm_now;
#ifdef _WIN32
  localtime_s(&tm_now, &now);
#else
  localtime_r(&now, &tm_now);
#endif
  strftime(buf, sz, "%Y-%m-%dT%H:%M:%S", &tm_now);
}

static void print_menu(void)
{
  printf("\n==================== NHOM7 PC CONTROL (C + SQLite + Cloud) ====================\n");
  printf(" Commands (type anytime, live logging continues in background):\n");
  printf("   1 <ms>       : Set sample period (500..60000 ms), e.g. '1 1000'\n");
  printf("   2 <ms>       : Set BLE advertising interval (100..10000 ms), e.g. '2 500'\n");
  printf("   3 <0|1|2>    : Set filter mode (0=RAW, 1=SMA, 2=EMA)\n");
  printf("   4 <1|2|3>    : Set display mask (1=AHT20, 2=BMP280, 3=ALL)\n");
  printf("   5            : Sync current config from MCU ($GET_CFG)\n");
  printf("   6            : Re-probe physical AHT20/BMP280 sensors ($REINIT)\n");
  printf("   7            : Show SQLite statistics (Min/Max/Avg & Sync count)\n");
  printf("   8 [from] [to]: Query DB records (e.g. '8' or '8 2026-12-01T00:00:00 2026-12-01T23:59:59')\n");
  printf("   9            : Retry Cloud Sync & verify remote GET\n");
  printf("   m <dT><dH><P>: Adjust mock offset (centi-units), e.g. 'm 300 500 0' (+3C,+5%%)\n");
  printf("   p            : Toggle live stream printing on/off\n");
  printf("   h            : Show this menu\n");
  printf("   q            : Quit\n");
  printf("================================================================================\n");
}

static bool send_mcu_cmd(serial_handle_t port, const char *body)
{
  char frame[256];
  if (!serial_is_open(port)) {
    printf("[ERR] Serial port not connected!\n");
    return false;
  }
  int n = proto_build_frame(frame, sizeof(frame), body);
  if (n <= 0 || serial_write_all(port, frame, (size_t)n) < 0) {
    printf("[ERR] Failed to write command to serial port.\n");
    return false;
  }
  printf("[TX] %s", frame);
  return true;
}

static void show_stats(void)
{
  db_stats_t st;
  if (!db_get_stats(NULL, NULL, &st)) {
    printf("[DB] Failed to compute statistics.\n");
    return;
  }
  printf("\n--- SQLite Statistics (All Records) ---\n");
  printf(" Total: %d | Valid: %d | Invalid: %d | Pending Cloud Sync: %d\n",
         st.total_count, st.valid_count, st.invalid_count, st.unsynced_count);
  printf(" Source: REAL=%d, MOCK=%d\n", st.real_count, st.mock_count);
  if (st.valid_count > 0) {
    printf(" Temp  (C)  : min=%.2f  avg=%.2f  max=%.2f\n", st.temp_min, st.temp_avg, st.temp_max);
    printf(" Hum   (%%)  : min=%.2f  avg=%.2f  max=%.2f\n", st.hum_min, st.hum_avg, st.hum_max);
    printf(" Press (hPa): min=%.2f  avg=%.2f  max=%.2f\n", st.press_min, st.press_avg, st.press_max);
  }
  printf("---------------------------------------\n");
}

static void show_records(const char *from_ts, const char *to_ts)
{
  db_record_t rows[15];
  int n = db_query_records(from_ts, to_ts, NULL, 15, rows, 15);
  printf("\n--- Latest %d DB Records ---\n", n);
  printf("%-4s %-19s %-5s %-7s %-7s %-9s %-4s %-5s %-4s\n",
         "ID", "Timestamp", "Seq", "Temp(C)", "Hum(%)", "Pres(hPa)", "Filt", "Src", "Sync");
  for (int i = 0; i < n; i++) {
    const db_record_t *r = &rows[i];
    printf("%-4lld %-19s %-5u %-7.2f %-7.2f %-9.2f %-4s %-5s %-4s\n",
           r->id, r->recorded_at, r->seq, r->temp_c, r->humidity, r->pressure_hpa,
           proto_filter_name(r->filter_mode), r->source, r->synced ? "YES" : "NO");
  }
  printf("----------------------------\n");
}

static void handle_user_line(const char *line,
                             serial_handle_t port,
                             const cloud_config_t *cloud,
                             bool *print_live)
{
  char cmd_buf[192];
  char op = line[0];
  if (op == '\0' || op == '\n' || op == '\r') return;

  if (op == '1') {
    long ms = strtol(line + 1, NULL, 10);
    snprintf(cmd_buf, sizeof(cmd_buf), "SET_SAMPLE,%ld", ms);
    send_mcu_cmd(port, cmd_buf);
  } else if (op == '2') {
    long ms = strtol(line + 1, NULL, 10);
    snprintf(cmd_buf, sizeof(cmd_buf), "SET_ADV,%ld", ms);
    send_mcu_cmd(port, cmd_buf);
  } else if (op == '3') {
    long mode = strtol(line + 1, NULL, 10);
    snprintf(cmd_buf, sizeof(cmd_buf), "SET_FILTER,%ld", mode);
    send_mcu_cmd(port, cmd_buf);
  } else if (op == '4') {
    long mask = strtol(line + 1, NULL, 10);
    snprintf(cmd_buf, sizeof(cmd_buf), "SET_MODE,%ld", mask);
    send_mcu_cmd(port, cmd_buf);
  } else if (op == '5') {
    send_mcu_cmd(port, "GET_CFG");
  } else if (op == '6') {
    send_mcu_cmd(port, "REINIT");
  } else if (op == '7') {
    show_stats();
  } else if (op == '8') {
    char t1[40] = { 0 }, t2[40] = { 0 };
    int cnt = sscanf(line + 1, "%39s %39s", t1, t2);
    show_records(cnt >= 1 ? t1 : NULL, cnt >= 2 ? t2 : NULL);
  } else if (op == '9') {
    if (!cloud->enabled) {
      printf("[CLOUD] Supabase not configured. Copy supabase.conf.example -> supabase.conf\n");
    } else {
      int synced = cloud_sync_pending(cloud, 32);
      printf("[CLOUD] Synced %d pending rows.\n", synced);
      char resp[2048];
      int http_status = 0;
      if (cloud_fetch_latest(cloud, 5, resp, sizeof(resp), &http_status)) {
        printf("[CLOUD] Remote GET HTTP %d: %s\n", http_status, resp);
      } else {
        printf("[CLOUD] Remote GET failed (HTTP %d).\n", http_status);
      }
    }
  } else if (op == 'm' || op == 'M') {
    long dt = 0, dh = 0, dp = 0;
    if (sscanf(line + 1, "%ld %ld %ld", &dt, &dh, &dp) == 3) {
      snprintf(cmd_buf, sizeof(cmd_buf), "SET_MOCK_OFF,%ld,%ld,%ld", dt, dh, dp);
      send_mcu_cmd(port, cmd_buf);
    } else {
      printf("[ERR] Usage: m <dt_cdeg> <dh_cpct> <dp_pa>\n");
    }
  } else if (op == 'p' || op == 'P') {
    *print_live = !(*print_live);
    printf("[INFO] Live stream printing: %s\n", *print_live ? "ON" : "OFF");
  } else if (op == 'h' || op == 'H') {
    print_menu();
  } else if (op == 'q' || op == 'Q') {
    g_running = 0;
  } else {
    printf("[INFO] Unknown command '%c'. Press 'h' for help.\n", op);
  }
}

int main(int argc, char **argv)
{
  char detected_port[64];
  serial_detect_default_port(detected_port, sizeof(detected_port));
  const char *port_name = detected_port;
  const char *db_path = "nhom7_data.db";
  const char *json_path = "../web_dashboard/data.json";
  int smoke_seconds = 0;

  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
      port_name = argv[++i];
    } else if (strcmp(argv[i], "--db") == 0 && i + 1 < argc) {
      db_path = argv[++i];
    } else if (strcmp(argv[i], "--json") == 0 && i + 1 < argc) {
      json_path = argv[++i];
    } else if (strcmp(argv[i], "--smoke-test") == 0 && i + 1 < argc) {
      smoke_seconds = atoi(argv[++i]);
    }
  }

  signal(SIGINT, on_sigint);

  if (!db_open(db_path)) {
    return 1;
  }
  db_log_event("INFO", "PC application started");

  cloud_config_t cloud;
  if (cloud_load_config("supabase.conf", &cloud)) {
    printf("[CLOUD] Supabase configured: %s (table=%s)\n", cloud.host, cloud.table);
  } else {
    printf("[CLOUD] Running in local SQLite mode (copy supabase.conf.example -> supabase.conf for Cloud)\n");
  }

  serial_handle_t port = SERIAL_INVALID_HANDLE;
  char rx_line[512];
  size_t rx_len = 0;
  bool print_live = true;
  time_t last_reconnect_try = 0;
  time_t last_cloud_try = 0;
  time_t start_time = time(NULL);
  bool smoke_cmd_sent = false;
  int bad_crc_count = 0;

  if (smoke_seconds == 0) {
    print_menu();
  }

  while (g_running) {
    time_t now = time(NULL);
    if (smoke_seconds > 0 && (now - start_time) >= smoke_seconds) {
      break;
    }

    /* Auto-connect / auto-reconnect USB serial */
    if (!serial_is_open(port)) {
      if (now - last_reconnect_try >= 2) {
        last_reconnect_try = now;
        port = serial_open(port_name, 115200);
        if (serial_is_open(port)) {
          printf("[SERIAL] Connected to %s @ 115200 bps\n", port_name);
          db_log_event("INFO", "Serial port connected");
          send_mcu_cmd(port, "GET_CFG");
        } else {
          printf("[SERIAL] Waiting for %s...\n", port_name);
        }
      }
    }

    /* Automated smoke-test sequence when invoked with --smoke-test */
    if (smoke_seconds > 0 && serial_is_open(port) && !smoke_cmd_sent && (now - start_time) >= 1) {
      smoke_cmd_sent = true;
      send_mcu_cmd(port, "SET_SAMPLE,600");
      send_mcu_cmd(port, "SET_FILTER,1");
    }

    /* Non-blocking serial read */
    if (serial_is_open(port)) {
      char chunk[128];
      int n = serial_read_nonblock(port, chunk, sizeof(chunk));
      if (n < 0) {
        printf("[SERIAL] Connection lost! Will attempt auto-reconnect...\n");
        db_log_event("WARN", "Serial connection lost");
        serial_close(port);
        port = SERIAL_INVALID_HANDLE;
        rx_len = 0;
      } else {
        for (int i = 0; i < n; i++) {
          char c = chunk[i];
          if (c == '\r') continue;
          if (c == '\n') {
            rx_line[rx_len] = '\0';
            if (rx_len > 0) {
              parsed_frame_t pf;
              bool ok = proto_parse_line(rx_line, &pf);
              if (ok && pf.type == FRAME_DATA) {
                char ts[32];
                current_iso_timestamp(ts, sizeof(ts));
                long long row_id = 0;
                bool inserted = db_insert_measurement("NHOM7", ts, &pf.data, &row_id);
                if (inserted) {
                  (void)db_export_json(json_path, 120);
                }
                if (print_live) {
                  printf("[%s] #%u T=%.2fC H=%.2f%% P=%.2fhPa Tbmp=%.2fC Filt=%s Smp=%ums Adv=%ums Src=%s %s\n",
                         ts, pf.data.seq, pf.data.temp_aht, pf.data.hum_aht,
                         pf.data.press_bmp, pf.data.temp_bmp,
                         proto_filter_name(pf.data.filter_mode),
                         pf.data.sample_ms, pf.data.adv_ms,
                         pf.data.source,
                         pf.data.is_valid ? (inserted ? "[DB:OK]" : "[DB:DUP]") : "[INVALID]");
                }
              } else if (ok && pf.type == FRAME_CFG) {
                printf("[MCU CFG] sample=%ums adv=%ums filter=%s mask=%d AHT=%s BMP=%s\n",
                       pf.cfg.sample_ms, pf.cfg.adv_ms,
                       proto_filter_name(pf.cfg.filter_mode), pf.cfg.display_mask,
                       pf.cfg.aht_ok ? "OK" : "MOCK",
                       pf.cfg.bmp_ok ? "OK" : "MOCK");
              } else if (ok && pf.type == FRAME_ACK) {
                printf("[MCU ACK] %s = %ld\n", pf.ack.cmd, pf.ack.value);
              } else if (ok && pf.type == FRAME_ERR) {
                printf("[MCU ERR] %s\n", pf.ack.raw_reason);
              } else if (ok && pf.type == FRAME_COMMENT) {
                if (print_live) printf("[MCU LOG] %s\n", pf.ack.raw_reason);
              } else if (pf.type == FRAME_BAD_CRC) {
                bad_crc_count++;
                printf("[WARN] Dropped frame with bad CRC (total=%d): %s\n", bad_crc_count, rx_line);
                db_log_event("WARN", "Dropped UART frame with bad CRC");
              }
            }
            rx_len = 0;
          } else if (rx_len + 1 < sizeof(rx_line)) {
            rx_line[rx_len++] = c;
          } else {
            rx_len = 0;
          }
        }
      }
    }

    /* Periodic cloud retry sync every 3 seconds */
    if (cloud.enabled && (now - last_cloud_try >= 3)) {
      last_cloud_try = now;
      int synced = cloud_sync_pending(&cloud, 10);
      if (synced > 0) {
        printf("[CLOUD] Uploaded %d records to Supabase.\n", synced);
        (void)db_export_json(json_path, 120);
      }
    }

    /* Non-blocking stdin check */
#ifdef _WIN32
    if (_kbhit()) {
      char ubuf[192];
      if (fgets(ubuf, sizeof(ubuf), stdin)) {
        handle_user_line(ubuf, port, &cloud, &print_live);
      }
    }
    sleep_ms(20);
#else
    if (smoke_seconds == 0) {
      fd_set rfds;
      FD_ZERO(&rfds);
      FD_SET(STDIN_FILENO, &rfds);
      struct timeval tv = { .tv_sec = 0, .tv_usec = 20000 };
      if (select(STDIN_FILENO + 1, &rfds, NULL, NULL, &tv) > 0) {
        char ubuf[192];
        if (fgets(ubuf, sizeof(ubuf), stdin)) {
          handle_user_line(ubuf, port, &cloud, &print_live);
        } else {
          break;
        }
      }
    } else {
      sleep_ms(20);
    }
#endif
  }

  /* Restore default 1000ms sample period if smoke-test changed it */
  if (smoke_seconds > 0 && serial_is_open(port)) {
    send_mcu_cmd(port, "SET_SAMPLE,1000");
    send_mcu_cmd(port, "SET_FILTER,2");
    sleep_ms(200);
  }

  if (serial_is_open(port)) {
    serial_close(port);
  }
  db_export_json(json_path, 120);
  db_close();
  printf("\n[EXIT] Clean shutdown complete.\n");
  return 0;
}
