#define _CRT_SECURE_NO_WARNINGS
#include "db.h"
#include "third_party/sqlite3.h"
#include <stdio.h>
#include <string.h>

static sqlite3 *s_db = NULL;

bool db_open(const char *db_path)
{
  if (sqlite3_open(db_path, &s_db) != SQLITE_OK) {
    fprintf(stderr, "[DB] Cannot open %s: %s\n", db_path,
            s_db ? sqlite3_errmsg(s_db) : "oom");
    return false;
  }

  const char *ddl =
    "PRAGMA journal_mode=WAL;"
    "CREATE TABLE IF NOT EXISTS measurements ("
    "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
    "  device_id TEXT NOT NULL,"
    "  seq INTEGER NOT NULL,"
    "  recorded_at TEXT NOT NULL,"
    "  temp_c REAL NOT NULL,"
    "  humidity REAL NOT NULL,"
    "  pressure_hpa REAL NOT NULL,"
    "  temp_bmp_c REAL NOT NULL,"
    "  filter_mode INTEGER NOT NULL,"
    "  sample_ms INTEGER NOT NULL,"
    "  data_source TEXT NOT NULL,"
    "  is_valid INTEGER NOT NULL DEFAULT 1,"
    "  synced INTEGER NOT NULL DEFAULT 0,"
    "  UNIQUE(device_id, recorded_at, seq)"
    ");"
    "CREATE INDEX IF NOT EXISTS idx_meas_time ON measurements(recorded_at);"
    "CREATE INDEX IF NOT EXISTS idx_meas_sync ON measurements(synced);"
    "CREATE TABLE IF NOT EXISTS event_logs ("
    "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
    "  logged_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%S', 'now', 'localtime')),"
    "  level TEXT NOT NULL,"
    "  message TEXT NOT NULL"
    ");";

  char *err = NULL;
  if (sqlite3_exec(s_db, ddl, NULL, NULL, &err) != SQLITE_OK) {
    fprintf(stderr, "[DB] Schema error: %s\n", err ? err : "unknown");
    sqlite3_free(err);
    return false;
  }
  return true;
}

void db_close(void)
{
  if (s_db) {
    sqlite3_close(s_db);
    s_db = NULL;
  }
}

bool db_insert_measurement(const char *device_id,
                           const char *recorded_at,
                           const data_frame_t *d,
                           long long *out_id)
{
  if (!s_db || !d) return false;

  const char *sql =
    "INSERT OR IGNORE INTO measurements "
    "(device_id, seq, recorded_at, temp_c, humidity, pressure_hpa, "
    " temp_bmp_c, filter_mode, sample_ms, data_source, is_valid, synced) "
    "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 0);";

  sqlite3_stmt *stmt = NULL;
  if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) != SQLITE_OK) {
    return false;
  }

  sqlite3_bind_text(stmt, 1, device_id, -1, SQLITE_TRANSIENT);
  sqlite3_bind_int64(stmt, 2, (sqlite3_int64)d->seq);
  sqlite3_bind_text(stmt, 3, recorded_at, -1, SQLITE_TRANSIENT);
  sqlite3_bind_double(stmt, 4, d->temp_aht);
  sqlite3_bind_double(stmt, 5, d->hum_aht);
  sqlite3_bind_double(stmt, 6, d->press_bmp);
  sqlite3_bind_double(stmt, 7, d->temp_bmp);
  sqlite3_bind_int(stmt, 8, d->filter_mode);
  sqlite3_bind_int64(stmt, 9, (sqlite3_int64)d->sample_ms);
  sqlite3_bind_text(stmt, 10, d->source, -1, SQLITE_TRANSIENT);
  sqlite3_bind_int(stmt, 11, d->is_valid ? 1 : 0);

  int rc = sqlite3_step(stmt);
  sqlite3_finalize(stmt);
  if (rc != SQLITE_DONE) {
    return false;
  }
  if (sqlite3_changes(s_db) == 0) {
    /* Duplicate ignored by UNIQUE constraint */
    return false;
  }
  if (out_id) {
    *out_id = (long long)sqlite3_last_insert_rowid(s_db);
  }
  return true;
}

void db_log_event(const char *level, const char *message)
{
  if (!s_db || !level || !message) return;
  const char *sql = "INSERT INTO event_logs(level, message) VALUES (?, ?);";
  sqlite3_stmt *stmt = NULL;
  if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) == SQLITE_OK) {
    sqlite3_bind_text(stmt, 1, level, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, message, -1, SQLITE_TRANSIENT);
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);
  }
}

bool db_get_stats(const char *from_ts, const char *to_ts, db_stats_t *stats)
{
  if (!s_db || !stats) return false;
  memset(stats, 0, sizeof(*stats));

  const char *sql =
    "SELECT "
    "  COUNT(*),"
    "  SUM(CASE WHEN is_valid = 1 THEN 1 ELSE 0 END),"
    "  SUM(CASE WHEN is_valid = 0 THEN 1 ELSE 0 END),"
    "  SUM(CASE WHEN synced = 0 THEN 1 ELSE 0 END),"
    "  SUM(CASE WHEN data_source = 'REAL' THEN 1 ELSE 0 END),"
    "  SUM(CASE WHEN data_source != 'REAL' THEN 1 ELSE 0 END),"
    "  COALESCE(MIN(CASE WHEN is_valid=1 THEN temp_c END), 0),"
    "  COALESCE(MAX(CASE WHEN is_valid=1 THEN temp_c END), 0),"
    "  COALESCE(AVG(CASE WHEN is_valid=1 THEN temp_c END), 0),"
    "  COALESCE(MIN(CASE WHEN is_valid=1 THEN humidity END), 0),"
    "  COALESCE(MAX(CASE WHEN is_valid=1 THEN humidity END), 0),"
    "  COALESCE(AVG(CASE WHEN is_valid=1 THEN humidity END), 0),"
    "  COALESCE(MIN(CASE WHEN is_valid=1 THEN pressure_hpa END), 0),"
    "  COALESCE(MAX(CASE WHEN is_valid=1 THEN pressure_hpa END), 0),"
    "  COALESCE(AVG(CASE WHEN is_valid=1 THEN pressure_hpa END), 0) "
    "FROM measurements "
    "WHERE (?1 IS NULL OR recorded_at >= ?1) "
    "  AND (?2 IS NULL OR recorded_at <= ?2);";

  sqlite3_stmt *stmt = NULL;
  if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) != SQLITE_OK) {
    return false;
  }
  if (from_ts && *from_ts) sqlite3_bind_text(stmt, 1, from_ts, -1, SQLITE_TRANSIENT);
  else sqlite3_bind_null(stmt, 1);
  if (to_ts && *to_ts) sqlite3_bind_text(stmt, 2, to_ts, -1, SQLITE_TRANSIENT);
  else sqlite3_bind_null(stmt, 2);

  bool ok = false;
  if (sqlite3_step(stmt) == SQLITE_ROW) {
    stats->total_count    = sqlite3_column_int(stmt, 0);
    stats->valid_count    = sqlite3_column_int(stmt, 1);
    stats->invalid_count  = sqlite3_column_int(stmt, 2);
    stats->unsynced_count = sqlite3_column_int(stmt, 3);
    stats->real_count     = sqlite3_column_int(stmt, 4);
    stats->mock_count     = sqlite3_column_int(stmt, 5);
    stats->temp_min       = sqlite3_column_double(stmt, 6);
    stats->temp_max       = sqlite3_column_double(stmt, 7);
    stats->temp_avg       = sqlite3_column_double(stmt, 8);
    stats->hum_min        = sqlite3_column_double(stmt, 9);
    stats->hum_max        = sqlite3_column_double(stmt, 10);
    stats->hum_avg        = sqlite3_column_double(stmt, 11);
    stats->press_min      = sqlite3_column_double(stmt, 12);
    stats->press_max      = sqlite3_column_double(stmt, 13);
    stats->press_avg      = sqlite3_column_double(stmt, 14);
    ok = true;
  }
  sqlite3_finalize(stmt);
  return ok;
}

static void read_row(sqlite3_stmt *stmt, db_record_t *r)
{
  memset(r, 0, sizeof(*r));
  r->id = sqlite3_column_int64(stmt, 0);
  snprintf(r->device_id, sizeof(r->device_id), "%s",
           (const char *)sqlite3_column_text(stmt, 1));
  r->seq = (uint32_t)sqlite3_column_int64(stmt, 2);
  snprintf(r->recorded_at, sizeof(r->recorded_at), "%s",
           (const char *)sqlite3_column_text(stmt, 3));
  r->temp_c       = sqlite3_column_double(stmt, 4);
  r->humidity     = sqlite3_column_double(stmt, 5);
  r->pressure_hpa = sqlite3_column_double(stmt, 6);
  r->temp_bmp_c   = sqlite3_column_double(stmt, 7);
  r->filter_mode  = sqlite3_column_int(stmt, 8);
  r->sample_ms    = (uint32_t)sqlite3_column_int64(stmt, 9);
  snprintf(r->source, sizeof(r->source), "%s",
           (const char *)sqlite3_column_text(stmt, 10));
  r->is_valid     = sqlite3_column_int(stmt, 11);
  r->synced       = sqlite3_column_int(stmt, 12);
}

int db_query_records(const char *from_ts,
                     const char *to_ts,
                     const char *src_filter,
                     int limit,
                     db_record_t *out_rows,
                     int max_rows)
{
  if (!s_db || !out_rows || max_rows <= 0) return 0;
  if (limit <= 0 || limit > max_rows) limit = max_rows;

  const char *sql =
    "SELECT id, device_id, seq, recorded_at, temp_c, humidity, pressure_hpa, "
    "       temp_bmp_c, filter_mode, sample_ms, data_source, is_valid, synced "
    "FROM measurements "
    "WHERE (?1 IS NULL OR recorded_at >= ?1) "
    "  AND (?2 IS NULL OR recorded_at <= ?2) "
    "  AND (?3 IS NULL OR data_source = ?3) "
    "ORDER BY id DESC LIMIT ?4;";

  sqlite3_stmt *stmt = NULL;
  if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) != SQLITE_OK) {
    return 0;
  }
  if (from_ts && *from_ts) sqlite3_bind_text(stmt, 1, from_ts, -1, SQLITE_TRANSIENT);
  else sqlite3_bind_null(stmt, 1);
  if (to_ts && *to_ts) sqlite3_bind_text(stmt, 2, to_ts, -1, SQLITE_TRANSIENT);
  else sqlite3_bind_null(stmt, 2);
  if (src_filter && *src_filter) sqlite3_bind_text(stmt, 3, src_filter, -1, SQLITE_TRANSIENT);
  else sqlite3_bind_null(stmt, 3);
  sqlite3_bind_int(stmt, 4, limit);

  int count = 0;
  while (count < max_rows && sqlite3_step(stmt) == SQLITE_ROW) {
    read_row(stmt, &out_rows[count++]);
  }
  sqlite3_finalize(stmt);
  return count;
}

int db_get_unsynced(db_record_t *out_rows, int max_rows)
{
  if (!s_db || !out_rows || max_rows <= 0) return 0;
  const char *sql =
    "SELECT id, device_id, seq, recorded_at, temp_c, humidity, pressure_hpa, "
    "       temp_bmp_c, filter_mode, sample_ms, data_source, is_valid, synced "
    "FROM measurements "
    "WHERE synced = 0 AND is_valid = 1 "
    "ORDER BY id ASC LIMIT ?1;";

  sqlite3_stmt *stmt = NULL;
  if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) != SQLITE_OK) {
    return 0;
  }
  sqlite3_bind_int(stmt, 1, max_rows);

  int count = 0;
  while (count < max_rows && sqlite3_step(stmt) == SQLITE_ROW) {
    read_row(stmt, &out_rows[count++]);
  }
  sqlite3_finalize(stmt);
  return count;
}

bool db_mark_synced(long long id)
{
  if (!s_db) return false;
  const char *sql = "UPDATE measurements SET synced = 1 WHERE id = ?1;";
  sqlite3_stmt *stmt = NULL;
  if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) != SQLITE_OK) {
    return false;
  }
  sqlite3_bind_int64(stmt, 1, (sqlite3_int64)id);
  int rc = sqlite3_step(stmt);
  sqlite3_finalize(stmt);
  return rc == SQLITE_DONE;
}

bool db_export_json(const char *json_path, int limit)
{
  db_record_t rows[120];
  db_stats_t stats;
  if (limit <= 0 || limit > 120) limit = 120;

  int n = db_query_records(NULL, NULL, NULL, limit, rows, 120);
  if (!db_get_stats(NULL, NULL, &stats)) {
    return false;
  }

  FILE *f = fopen(json_path, "w");
  if (!f) return false;

  fprintf(f, "{\n  \"stats\": {\n");
  fprintf(f, "    \"total\": %d, \"valid\": %d, \"invalid\": %d, \"unsynced\": %d,\n",
          stats.total_count, stats.valid_count, stats.invalid_count, stats.unsynced_count);
  fprintf(f, "    \"real\": %d, \"mock\": %d,\n", stats.real_count, stats.mock_count);
  fprintf(f, "    \"temp_min\": %.2f, \"temp_max\": %.2f, \"temp_avg\": %.2f,\n",
          stats.temp_min, stats.temp_max, stats.temp_avg);
  fprintf(f, "    \"hum_min\": %.2f, \"hum_max\": %.2f, \"hum_avg\": %.2f,\n",
          stats.hum_min, stats.hum_max, stats.hum_avg);
  fprintf(f, "    \"press_min\": %.2f, \"press_max\": %.2f, \"press_avg\": %.2f\n",
          stats.press_min, stats.press_max, stats.press_avg);
  fprintf(f, "  },\n  \"records\": [\n");

  /* Reverse so chronological order for charts */
  for (int i = n - 1; i >= 0; i--) {
    const db_record_t *r = &rows[i];
    fprintf(f,
            "    {\"id\":%lld,\"device_id\":\"%s\",\"seq\":%u,\"recorded_at\":\"%s\","
            "\"temp_c\":%.2f,\"humidity\":%.2f,\"pressure_hpa\":%.2f,"
            "\"temp_bmp_c\":%.2f,\"filter_mode\":%d,\"sample_ms\":%u,"
            "\"data_source\":\"%s\",\"is_valid\":%s,\"synced\":%s}%s\n",
            r->id, r->device_id, r->seq, r->recorded_at,
            r->temp_c, r->humidity, r->pressure_hpa,
            r->temp_bmp_c, r->filter_mode, r->sample_ms,
            r->source, r->is_valid ? "true" : "false",
            r->synced ? "true" : "false",
            (i > 0) ? "," : "");
  }
  fprintf(f, "  ]\n}\n");
  fclose(f);
  return true;
}
