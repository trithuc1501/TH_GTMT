#ifndef CLOUD_SYNC_H
#define CLOUD_SYNC_H

#include "db.h"
#include <stdbool.h>

typedef struct {
  bool enabled;
  char url[256];
  char host[128];
  char api_key[512];
  char table[64];
  char device_id[32];
} cloud_config_t;

bool cloud_load_config(const char *conf_path, cloud_config_t *cfg);
bool cloud_sync_record(const cloud_config_t *cfg, const db_record_t *rec, int *out_http_status);
int cloud_sync_pending(const cloud_config_t *cfg, int max_batch);
bool cloud_fetch_latest(const cloud_config_t *cfg, int limit, char *out_body, size_t out_sz, int *out_http_status);

#endif /* CLOUD_SYNC_H */
