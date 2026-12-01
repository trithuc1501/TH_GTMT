#ifndef DB_H
#define DB_H

#include "proto.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct {
  long long id;
  char device_id[32];
  uint32_t seq;
  char recorded_at[32];
  double temp_c;
  double humidity;
  double pressure_hpa;
  double temp_bmp_c;
  int filter_mode;
  uint32_t sample_ms;
  char source[16];
  int is_valid;
  int synced;
} db_record_t;

typedef struct {
  int total_count;
  int valid_count;
  int invalid_count;
  int unsynced_count;
  int real_count;
  int mock_count;
  double temp_min, temp_max, temp_avg;
  double hum_min, hum_max, hum_avg;
  double press_min, press_max, press_avg;
} db_stats_t;

bool db_open(const char *db_path);
void db_close(void);

bool db_insert_measurement(const char *device_id,
                           const char *recorded_at,
                           const data_frame_t *d,
                           long long *out_id);
void db_log_event(const char *level, const char *message);

bool db_get_stats(const char *from_ts, const char *to_ts, db_stats_t *stats);
int db_query_records(const char *from_ts,
                     const char *to_ts,
                     const char *src_filter,
                     int limit,
                     db_record_t *out_rows,
                     int max_rows);

int db_get_unsynced(db_record_t *out_rows, int max_rows);
bool db_mark_synced(long long id);
bool db_export_json(const char *json_path, int limit);

#endif /* DB_H */
