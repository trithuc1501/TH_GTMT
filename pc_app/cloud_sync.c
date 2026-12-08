#define _CRT_SECURE_NO_WARNINGS
#include "cloud_sync.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void trim_inplace(char *s)
{
  size_t len = strlen(s);
  while (len > 0 && (s[len - 1] == '\r' || s[len - 1] == '\n' ||
                     s[len - 1] == ' '  || s[len - 1] == '\t')) {
    s[--len] = '\0';
  }
  char *p = s;
  while (*p == ' ' || *p == '\t') p++;
  if (p != s) memmove(s, p, strlen(p) + 1);
}

static bool extract_host(const char *url, char *host, size_t host_sz)
{
  const char *p = url;
  if (strncmp(p, "https://", 8) == 0) p += 8;
  else if (strncmp(p, "http://", 7) == 0) p += 7;
  size_t i = 0;
  while (*p && *p != '/' && *p != ':' && i + 1 < host_sz) {
    host[i++] = *p++;
  }
  host[i] = '\0';
  return i > 0;
}

bool cloud_load_config(const char *conf_path, cloud_config_t *cfg)
{
  if (!cfg) return false;
  memset(cfg, 0, sizeof(*cfg));
  snprintf(cfg->table, sizeof(cfg->table), "measurements");
  snprintf(cfg->device_id, sizeof(cfg->device_id), "NHOM7");

  const char *env_url = getenv("SUPABASE_URL");
  const char *env_key = getenv("SUPABASE_KEY");
  if (env_url && *env_url) snprintf(cfg->url, sizeof(cfg->url), "%s", env_url);
  if (env_key && *env_key) snprintf(cfg->api_key, sizeof(cfg->api_key), "%s", env_key);

  if (conf_path) {
    FILE *f = fopen(conf_path, "r");
    if (f) {
      char line[768];
      while (fgets(line, sizeof(line), f)) {
        trim_inplace(line);
        if (line[0] == '\0' || line[0] == '#') continue;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char *k = line;
        char *v = eq + 1;
        trim_inplace(k);
        trim_inplace(v);
        if (strcmp(k, "SUPABASE_URL") == 0) snprintf(cfg->url, sizeof(cfg->url), "%s", v);
        else if (strcmp(k, "SUPABASE_KEY") == 0) snprintf(cfg->api_key, sizeof(cfg->api_key), "%s", v);
        else if (strcmp(k, "SUPABASE_TABLE") == 0) snprintf(cfg->table, sizeof(cfg->table), "%s", v);
        else if (strcmp(k, "DEVICE_ID") == 0) snprintf(cfg->device_id, sizeof(cfg->device_id), "%s", v);
      }
      fclose(f);
    }
  }

  if (cfg->url[0] != '\0' && cfg->api_key[0] != '\0' &&
      strstr(cfg->url, "YOUR_PROJECT") == NULL &&
      extract_host(cfg->url, cfg->host, sizeof(cfg->host))) {
    cfg->enabled = true;
  } else {
    cfg->enabled = false;
  }
  return cfg->enabled;
}

#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>

static bool https_request(const cloud_config_t *cfg,
                          const char *method,
                          const char *path,
                          const char *body,
                          char *resp_buf,
                          size_t resp_sz,
                          int *out_status)
{
  if (resp_buf && resp_sz > 0) resp_buf[0] = '\0';
  if (out_status) *out_status = 0;

  wchar_t whost[256] = { 0 }, wpath[512] = { 0 }, wmethod[16] = { 0 };
  MultiByteToWideChar(CP_UTF8, 0, cfg->host, -1, whost, 256);
  MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, 512);
  MultiByteToWideChar(CP_UTF8, 0, method, -1, wmethod, 16);

  HINTERNET hSession = WinHttpOpen(L"NHOM7-PC/1.0",
                                   WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                   WINHTTP_NO_PROXY_NAME,
                                   WINHTTP_NO_PROXY_BYPASS, 0);
  if (!hSession) return false;
  WinHttpSetTimeouts(hSession, 4000, 4000, 4000, 4000);

  HINTERNET hConnect = WinHttpConnect(hSession, whost, INTERNET_DEFAULT_HTTPS_PORT, 0);
  if (!hConnect) {
    WinHttpCloseHandle(hSession);
    return false;
  }

  HINTERNET hRequest = WinHttpOpenRequest(hConnect, wmethod, wpath, NULL,
                                          WINHTTP_NO_REFERER,
                                          WINHTTP_DEFAULT_ACCEPT_TYPES,
                                          WINHTTP_FLAG_SECURE);
  if (!hRequest) {
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return false;
  }

  char hdr_a[1024];
  wchar_t hdr_w[1024];
  DWORD body_len = body ? (DWORD)strlen(body) : 0;
  if (body && body_len > 0) {
    snprintf(hdr_a, sizeof(hdr_a),
             "apikey: %s\r\nAuthorization: Bearer %s\r\n"
             "Content-Type: application/json\r\nPrefer: return=minimal\r\n",
             cfg->api_key, cfg->api_key);
  } else {
    snprintf(hdr_a, sizeof(hdr_a),
             "apikey: %s\r\nAuthorization: Bearer %s\r\nAccept: application/json\r\n",
             cfg->api_key, cfg->api_key);
  }
  MultiByteToWideChar(CP_UTF8, 0, hdr_a, -1, hdr_w, 1024);

  BOOL ok = WinHttpSendRequest(hRequest, hdr_w, (DWORD)-1L,
                               (LPVOID)(body_len > 0 ? body : WINHTTP_NO_REQUEST_DATA),
                               body_len, body_len, 0);
  if (ok) ok = WinHttpReceiveResponse(hRequest, NULL);

  DWORD status = 0;
  DWORD sz = sizeof(status);
  if (ok) {
    WinHttpQueryHeaders(hRequest,
                        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz,
                        WINHTTP_NO_HEADER_INDEX);
    if (out_status) *out_status = (int)status;

    if (resp_buf && resp_sz > 1) {
      size_t total = 0;
      DWORD avail = 0;
      while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0 && total + 1 < resp_sz) {
        DWORD to_read = (avail < resp_sz - 1 - total) ? avail : (DWORD)(resp_sz - 1 - total);
        DWORD got = 0;
        if (!WinHttpReadData(hRequest, resp_buf + total, to_read, &got) || got == 0) break;
        total += got;
      }
      resp_buf[total] = '\0';
    }
  }

  WinHttpCloseHandle(hRequest);
  WinHttpCloseHandle(hConnect);
  WinHttpCloseHandle(hSession);
  return ok && status >= 200 && status < 300;
}

#else /* Linux / POSIX with OpenSSL */

#include <arpa/inet.h>
#include <netdb.h>
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

static bool https_request(const cloud_config_t *cfg,
                          const char *method,
                          const char *path,
                          const char *body,
                          char *resp_buf,
                          size_t resp_sz,
                          int *out_status)
{
  static bool ssl_inited = false;
  if (!ssl_inited) {
    SSL_library_init();
    SSL_load_error_strings();
    ssl_inited = true;
  }

  if (out_status) *out_status = 0;
  if (resp_buf && resp_sz > 0) resp_buf[0] = '\0';

  struct addrinfo hints = { 0 }, *res = NULL;
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  if (getaddrinfo(cfg->host, "443", &hints, &res) != 0 || !res) {
    return false;
  }

  int sock = -1;
  for (struct addrinfo *p = res; p != NULL; p = p->ai_next) {
    sock = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
    if (sock < 0) continue;
    struct timeval tv = { .tv_sec = 4, .tv_usec = 0 };
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    if (connect(sock, p->ai_addr, p->ai_addrlen) == 0) {
      break;
    }
    close(sock);
    sock = -1;
  }
  freeaddrinfo(res);
  if (sock < 0) {
    return false;
  }

  SSL_CTX *ctx = SSL_CTX_new(TLS_client_method());
  if (!ctx) {
    close(sock);
    return false;
  }
  SSL_CTX_set_default_verify_paths(ctx);
  SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, NULL);

  SSL *ssl = SSL_new(ctx);
  SSL_set_fd(ssl, sock);
  SSL_set_tlsext_host_name(ssl, cfg->host);
  SSL_set1_host(ssl, cfg->host);

  if (SSL_connect(ssl) != 1) {
    SSL_free(ssl);
    SSL_CTX_free(ctx);
    close(sock);
    return false;
  }

  size_t body_len = body ? strlen(body) : 0;
  char req[4096];
  int req_len;
  if (body && body_len > 0) {
    req_len = snprintf(req, sizeof(req),
                       "%s %s HTTP/1.1\r\n"
                       "Host: %s\r\n"
                       "apikey: %s\r\n"
                       "Authorization: Bearer %s\r\n"
                       "Content-Type: application/json\r\n"
                       "Prefer: return=minimal\r\n"
                       "Content-Length: %zu\r\n"
                       "Connection: close\r\n\r\n"
                       "%s",
                       method, path, cfg->host, cfg->api_key, cfg->api_key, body_len, body);
  } else {
    req_len = snprintf(req, sizeof(req),
                       "%s %s HTTP/1.1\r\n"
                       "Host: %s\r\n"
                       "apikey: %s\r\n"
                       "Authorization: Bearer %s\r\n"
                       "Accept: application/json\r\n"
                       "Connection: close\r\n\r\n",
                       method, path, cfg->host, cfg->api_key, cfg->api_key);
  }

  if (req_len <= 0 || (size_t)req_len >= sizeof(req) || SSL_write(ssl, req, req_len) <= 0) {
    SSL_free(ssl);
    SSL_CTX_free(ctx);
    close(sock);
    return false;
  }

  char raw[8192];
  size_t total = 0;
  while (total + 1 < sizeof(raw)) {
    int n = SSL_read(ssl, raw + total, (int)(sizeof(raw) - 1 - total));
    if (n <= 0) break;
    total += (size_t)n;
  }
  raw[total] = '\0';

  SSL_shutdown(ssl);
  SSL_free(ssl);
  SSL_CTX_free(ctx);
  close(sock);

  int status = 0;
  if (sscanf(raw, "HTTP/%*d.%*d %d", &status) != 1) {
    return false;
  }
  if (out_status) *out_status = status;

  char *hdr_end = strstr(raw, "\r\n\r\n");
  if (resp_buf && resp_sz > 0 && hdr_end) {
    snprintf(resp_buf, resp_sz, "%s", hdr_end + 4);
  }
  return (status >= 200 && status < 300);
}
#endif

bool cloud_sync_record(const cloud_config_t *cfg, const db_record_t *rec, int *out_http_status)
{
  if (!cfg || !cfg->enabled || !rec) return false;
  char path[128];
  char body[512];

  snprintf(path, sizeof(path), "/rest/v1/%s", cfg->table);
  snprintf(body, sizeof(body),
           "{\"device_id\":\"%s\",\"seq\":%u,\"recorded_at\":\"%s\","
           "\"temp_c\":%.2f,\"humidity\":%.2f,\"pressure_hpa\":%.2f,"
           "\"temp_bmp_c\":%.2f,\"filter_mode\":%d,\"sample_ms\":%u,"
           "\"data_source\":\"%s\"}",
           rec->device_id, rec->seq, rec->recorded_at,
           rec->temp_c, rec->humidity, rec->pressure_hpa,
           rec->temp_bmp_c, rec->filter_mode, rec->sample_ms, rec->source);

  return https_request(cfg, "POST", path, body, NULL, 0, out_http_status);
}

int cloud_sync_pending(const cloud_config_t *cfg, int max_batch)
{
  if (!cfg || !cfg->enabled) return 0;
  if (max_batch <= 0 || max_batch > 32) max_batch = 16;

  db_record_t batch[32];
  int n = db_get_unsynced(batch, max_batch);
  int synced_now = 0;
  for (int i = 0; i < n; i++) {
    int status = 0;
    if (cloud_sync_record(cfg, &batch[i], &status)) {
      db_mark_synced(batch[i].id);
      synced_now++;
    } else {
      /* Stop early on network failure; remaining rows stay queued (synced=0) */
      break;
    }
  }
  return synced_now;
}

bool cloud_fetch_latest(const cloud_config_t *cfg, int limit, char *out_body, size_t out_sz, int *out_http_status)
{
  if (!cfg || !cfg->enabled) return false;
  char path[256];
  snprintf(path, sizeof(path),
           "/rest/v1/%s?select=id,device_id,seq,recorded_at,temp_c,humidity,pressure_hpa,data_source&order=id.desc&limit=%d",
           cfg->table, limit);
  return https_request(cfg, "GET", path, NULL, out_body, out_sz, out_http_status);
}
