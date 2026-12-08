#include "cloud_sync.h"
#include "db.h"
#include "proto.h"
#include "serial_port.h"

#include <gtk/gtk.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CHART_MAX_PTS 60

typedef struct {
  serial_handle_t port;
  cloud_config_t cloud;
  char rx_buf[1024];
  size_t rx_len;

  double hist_temp[CHART_MAX_PTS];
  double hist_hum[CHART_MAX_PTS];
  int hist_count;

  GtkWidget *window;
  GtkWidget *entry_port;
  GtkWidget *combo_baud;
  GtkWidget *btn_connect;
  GtkWidget *lbl_status;

  GtkWidget *lbl_temp_aht;
  GtkWidget *lbl_hum_aht;
  GtkWidget *lbl_press_bmp;
  GtkWidget *lbl_temp_bmp;
  GtkWidget *lbl_meta;

  GtkWidget *spin_sample;
  GtkWidget *spin_adv;
  GtkWidget *combo_filter;
  GtkWidget *combo_mask;

  GtkWidget *drawing_chart;
  GtkWidget *lbl_stats;
  GtkWidget *entry_from;
  GtkWidget *entry_to;
  GtkListStore *db_store;
  GtkWidget *lbl_log;
} app_gui_t;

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

static void set_log(app_gui_t *g, const char *fmt, ...)
{
  char msg[256];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(msg, sizeof(msg), fmt, ap);
  va_end(ap);
  gtk_label_set_text(GTK_LABEL(g->lbl_log), msg);
}

static void send_cmd(app_gui_t *g, const char *body)
{
  if (!serial_is_open(g->port)) {
    set_log(g, "Not connected to serial port.");
    return;
  }
  char frame[256];
  int n = proto_build_frame(frame, sizeof(frame), body);
  if (n <= 0 || serial_write_all(g->port, frame, (size_t)n) < 0) {
    set_log(g, "Failed to write UART command.");
    return;
  }
  char disp[256];
  snprintf(disp, sizeof(disp), "%s", frame);
  disp[strcspn(disp, "\r\n")] = '\0';
  set_log(g, "TX: %s", disp);
}

static void refresh_db_view(app_gui_t *g)
{
  db_stats_t st;
  const char *from_ts = gtk_entry_get_text(GTK_ENTRY(g->entry_from));
  const char *to_ts = gtk_entry_get_text(GTK_ENTRY(g->entry_to));
  if (from_ts && from_ts[0] == '\0') from_ts = NULL;
  if (to_ts && to_ts[0] == '\0') to_ts = NULL;

  if (db_get_stats(from_ts, to_ts, &st)) {
    char buf[384];
    if (st.valid_count > 0) {
      snprintf(buf, sizeof(buf),
               "Records: %d (REAL: %d, MOCK: %d)  |  Temp: %.2f / %.2f / %.2f °C  |  Hum: %.2f / %.2f / %.2f %%  |  Press: %.1f / %.1f / %.1f hPa",
               st.valid_count, st.real_count, st.mock_count,
               st.temp_min, st.temp_avg, st.temp_max,
               st.hum_min, st.hum_avg, st.hum_max,
               st.press_min, st.press_avg, st.press_max);
    } else {
      snprintf(buf, sizeof(buf), "Records: %d (no valid samples yet)", st.total_count);
    }
    gtk_label_set_text(GTK_LABEL(g->lbl_stats), buf);
  }

  gtk_list_store_clear(g->db_store);
  db_record_t rows[25];
  int n = db_query_records(from_ts, to_ts, NULL, 25, rows, 25);
  for (int i = 0; i < n; i++) {
    const db_record_t *r = &rows[i];
    char t_s[16], h_s[16], p_s[16], tb_s[16];
    snprintf(t_s, sizeof(t_s), "%.2f", r->temp_c);
    snprintf(h_s, sizeof(h_s), "%.2f", r->humidity);
    snprintf(p_s, sizeof(p_s), "%.2f", r->pressure_hpa);
    snprintf(tb_s, sizeof(tb_s), "%.2f", r->temp_bmp_c);
    GtkTreeIter iter;
    gtk_list_store_append(g->db_store, &iter);
    gtk_list_store_set(g->db_store, &iter,
                       0, (gint64)r->id,
                       1, r->recorded_at,
                       2, (guint)r->seq,
                       3, t_s,
                       4, h_s,
                       5, p_s,
                       6, tb_s,
                       7, proto_filter_name(r->filter_mode),
                       8, r->source,
                       -1);
  }
}

static void push_chart_point(app_gui_t *g, double temp_c, double hum_pct)
{
  if (g->hist_count < CHART_MAX_PTS) {
    g->hist_temp[g->hist_count] = temp_c;
    g->hist_hum[g->hist_count] = hum_pct;
    g->hist_count++;
  } else {
    memmove(&g->hist_temp[0], &g->hist_temp[1], (CHART_MAX_PTS - 1) * sizeof(double));
    memmove(&g->hist_hum[0], &g->hist_hum[1], (CHART_MAX_PTS - 1) * sizeof(double));
    g->hist_temp[CHART_MAX_PTS - 1] = temp_c;
    g->hist_hum[CHART_MAX_PTS - 1] = hum_pct;
  }
  gtk_widget_queue_draw(g->drawing_chart);
}

static gboolean on_draw_chart(GtkWidget *widget, cairo_t *cr, gpointer user_data)
{
  app_gui_t *g = (app_gui_t *)user_data;
  int w = gtk_widget_get_allocated_width(widget);
  int h = gtk_widget_get_allocated_height(widget);

  cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
  cairo_rectangle(cr, 0, 0, w, h);
  cairo_fill(cr);

  cairo_set_source_rgb(cr, 0.89, 0.89, 0.89);
  cairo_set_line_width(cr, 1.0);
  cairo_rectangle(cr, 0.5, 0.5, w - 1.0, h - 1.0);
  cairo_stroke(cr);

  const int pad_l = 46, pad_r = 46, pad_t = 24, pad_b = 16;
  int pw = w - pad_l - pad_r;
  int ph = h - pad_t - pad_b;
  if (pw <= 10 || ph <= 10) return FALSE;

  cairo_set_source_rgb(cr, 0.93, 0.93, 0.93);
  cairo_set_line_width(cr, 1.0);
  for (int i = 0; i <= 4; i++) {
    double y = pad_t + (ph * i) / 4.0;
    cairo_move_to(cr, pad_l, y);
    cairo_line_to(cr, pad_l + pw, y);
  }
  cairo_stroke(cr);

  cairo_select_font_face(cr, "Monospace", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
  cairo_set_font_size(cr, 10.0);
  cairo_set_source_rgb(cr, 0.08, 0.08, 0.08);
  cairo_move_to(cr, pad_l, 15);
  cairo_show_text(cr, "[—] Temp (C)");
  cairo_set_source_rgb(cr, 0.42, 0.42, 0.42);
  cairo_move_to(cr, pad_l + 110, 15);
  cairo_show_text(cr, "[--] Humidity (%)");

  if (g->hist_count < 2) {
    cairo_select_font_face(cr, "Monospace", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_source_rgb(cr, 0.45, 0.45, 0.45);
    cairo_move_to(cr, pad_l + 8, pad_t + ph / 2);
    cairo_show_text(cr, "Waiting for samples...");
    return FALSE;
  }

  double t_min = g->hist_temp[0], t_max = g->hist_temp[0];
  double h_min = g->hist_hum[0], h_max = g->hist_hum[0];
  for (int i = 1; i < g->hist_count; i++) {
    if (g->hist_temp[i] < t_min) t_min = g->hist_temp[i];
    if (g->hist_temp[i] > t_max) t_max = g->hist_temp[i];
    if (g->hist_hum[i] < h_min) h_min = g->hist_hum[i];
    if (g->hist_hum[i] > h_max) h_max = g->hist_hum[i];
  }
  if (t_max - t_min < 1.0) { t_min -= 0.5; t_max += 0.5; }
  if (h_max - h_min < 2.0) { h_min -= 1.0; h_max += 1.0; }

  char lbl[32];
  cairo_select_font_face(cr, "Monospace", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
  cairo_set_font_size(cr, 9.5);
  cairo_set_source_rgb(cr, 0.15, 0.15, 0.15);
  snprintf(lbl, sizeof(lbl), "%.1f", t_max);
  cairo_move_to(cr, 8, pad_t + 8);
  cairo_show_text(cr, lbl);
  snprintf(lbl, sizeof(lbl), "%.1f", t_min);
  cairo_move_to(cr, 8, pad_t + ph);
  cairo_show_text(cr, lbl);

  cairo_set_source_rgb(cr, 0.45, 0.45, 0.45);
  snprintf(lbl, sizeof(lbl), "%.1f", h_max);
  cairo_move_to(cr, pad_l + pw + 8, pad_t + 8);
  cairo_show_text(cr, lbl);
  snprintf(lbl, sizeof(lbl), "%.1f", h_min);
  cairo_move_to(cr, pad_l + pw + 8, pad_t + ph);
  cairo_show_text(cr, lbl);

  cairo_set_source_rgb(cr, 0.08, 0.08, 0.08);
  cairo_set_line_width(cr, 2.0);
  for (int i = 0; i < g->hist_count; i++) {
    double x = pad_l + (pw * i) / (double)(g->hist_count - 1);
    double y = pad_t + ph * (1.0 - (g->hist_temp[i] - t_min) / (t_max - t_min));
    if (i == 0) cairo_move_to(cr, x, y);
    else cairo_line_to(cr, x, y);
  }
  cairo_stroke(cr);

  const double dashes[] = { 4.0, 3.0 };
  cairo_set_dash(cr, dashes, 2, 0.0);
  cairo_set_source_rgb(cr, 0.45, 0.45, 0.45);
  cairo_set_line_width(cr, 1.8);
  for (int i = 0; i < g->hist_count; i++) {
    double x = pad_l + (pw * i) / (double)(g->hist_count - 1);
    double y = pad_t + ph * (1.0 - (g->hist_hum[i] - h_min) / (h_max - h_min));
    if (i == 0) cairo_move_to(cr, x, y);
    else cairo_line_to(cr, x, y);
  }
  cairo_stroke(cr);
  cairo_set_dash(cr, NULL, 0, 0.0);

  return FALSE;
}

static void handle_uart_line(app_gui_t *g, const char *line)
{
  parsed_frame_t pf;
  if (!proto_parse_line(line, &pf)) return;

  if (pf.type == FRAME_DATA) {
    const data_frame_t *d = &pf.data;
    char buf[64];

    snprintf(buf, sizeof(buf), "%.2f °C", d->temp_aht);
    gtk_label_set_text(GTK_LABEL(g->lbl_temp_aht), buf);
    snprintf(buf, sizeof(buf), "%.2f %%", d->hum_aht);
    gtk_label_set_text(GTK_LABEL(g->lbl_hum_aht), buf);
    snprintf(buf, sizeof(buf), "%.2f hPa", d->press_bmp);
    gtk_label_set_text(GTK_LABEL(g->lbl_press_bmp), buf);
    snprintf(buf, sizeof(buf), "%.2f °C", d->temp_bmp);
    gtk_label_set_text(GTK_LABEL(g->lbl_temp_bmp), buf);

    char meta[128];
    snprintf(meta, sizeof(meta),
             "Seq #%u  ·  Filter: %s  ·  Sample: %u ms  ·  BLE Adv: %u ms  ·  Mask: %d  ·  Source: %s",
             d->seq, proto_filter_name(d->filter_mode), d->sample_ms, d->adv_ms,
             d->display_mask, d->source);
    gtk_label_set_text(GTK_LABEL(g->lbl_meta), meta);

    if (d->is_valid) {
      push_chart_point(g, d->temp_aht, d->hum_aht);
    }

    char ts[32];
    current_iso_timestamp(ts, sizeof(ts));
    long long row_id = 0;
    if (db_insert_measurement(g->cloud.device_id, ts, d, &row_id)) {
      db_export_json("../web_dashboard/data.json", 120);
      if (g->cloud.enabled) {
        db_record_t rec = { 0 };
        rec.id = row_id;
        snprintf(rec.device_id, sizeof(rec.device_id), "%s", g->cloud.device_id);
        rec.seq = d->seq;
        snprintf(rec.recorded_at, sizeof(rec.recorded_at), "%s", ts);
        rec.temp_c = d->temp_aht;
        rec.humidity = d->hum_aht;
        rec.pressure_hpa = d->press_bmp;
        rec.temp_bmp_c = d->temp_bmp;
        rec.filter_mode = d->filter_mode;
        rec.sample_ms = d->sample_ms;
        snprintf(rec.source, sizeof(rec.source), "%s", d->source);
        rec.is_valid = d->is_valid ? 1 : 0;
        int http_st = 0;
        if (cloud_sync_record(&g->cloud, &rec, &http_st)) {
          db_mark_synced(row_id);
        }
      }
      refresh_db_view(g);
    }
  } else if (pf.type == FRAME_CFG) {
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(g->spin_sample), (double)pf.cfg.sample_ms);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(g->spin_adv), (double)pf.cfg.adv_ms);
    gtk_combo_box_set_active(GTK_COMBO_BOX(g->combo_filter),
                             (pf.cfg.filter_mode >= 0 && pf.cfg.filter_mode <= 2) ? pf.cfg.filter_mode : 0);
    gtk_combo_box_set_active(GTK_COMBO_BOX(g->combo_mask),
                             (pf.cfg.display_mask >= 1 && pf.cfg.display_mask <= 3) ? (pf.cfg.display_mask - 1) : 2);
    set_log(g, "CFG: sample=%ums, adv=%ums, filter=%s, mask=%d (AHT=%d, BMP=%d)",
            pf.cfg.sample_ms, pf.cfg.adv_ms, proto_filter_name(pf.cfg.filter_mode),
            pf.cfg.display_mask, pf.cfg.aht_ok, pf.cfg.bmp_ok);
  } else if (pf.type == FRAME_ACK) {
    set_log(g, "ACK: %s = %ld", pf.ack.cmd, pf.ack.value);
  } else if (pf.type == FRAME_ERR) {
    set_log(g, "ERR: %s (%s)", pf.ack.cmd, pf.ack.raw_reason);
  } else if (pf.type == FRAME_COMMENT) {
    set_log(g, "MCU: %s", line);
  }
}

static gboolean on_poll_timer(gpointer user_data)
{
  app_gui_t *g = (app_gui_t *)user_data;
  if (!serial_is_open(g->port)) return G_SOURCE_CONTINUE;

  char chunk[256];
  int n = serial_read_nonblock(g->port, chunk, sizeof(chunk));
  if (n < 0) {
    serial_close(g->port);
    g->port = SERIAL_INVALID_HANDLE;
    g->rx_len = 0;
    gtk_button_set_label(GTK_BUTTON(g->btn_connect), "Connect");
    gtk_label_set_text(GTK_LABEL(g->lbl_status), "Disconnected");
    set_log(g, "Serial connection lost. Click Connect to reconnect.");
    db_log_event("WARN", "Serial connection lost (GUI)");
    return G_SOURCE_CONTINUE;
  }
  if (n > 0) {
    for (int i = 0; i < n; i++) {
      char c = chunk[i];
      if (c == '\n') {
        g->rx_buf[g->rx_len] = '\0';
        if (g->rx_len > 0) {
          handle_uart_line(g, g->rx_buf);
        }
        g->rx_len = 0;
      } else if (c != '\r' && g->rx_len + 1 < sizeof(g->rx_buf)) {
        g->rx_buf[g->rx_len++] = c;
      }
    }
  }
  return G_SOURCE_CONTINUE;
}

static void on_connect_clicked(GtkButton *btn, gpointer user_data)
{
  (void)btn;
  app_gui_t *g = (app_gui_t *)user_data;

  if (serial_is_open(g->port)) {
    serial_close(g->port);
    g->port = SERIAL_INVALID_HANDLE;
    gtk_button_set_label(GTK_BUTTON(g->btn_connect), "Connect");
    gtk_label_set_text(GTK_LABEL(g->lbl_status), "Offline");
    set_log(g, "Serial port closed.");
    return;
  }

  const char *dev = gtk_entry_get_text(GTK_ENTRY(g->entry_port));
  const char *baud_s = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(g->combo_baud));
  unsigned long baud = baud_s ? strtoul(baud_s, NULL, 10) : 115200ul;
  g_free((gpointer)baud_s);

  g->port = serial_open(dev, baud);
  if (!serial_is_open(g->port)) {
    gtk_label_set_text(GTK_LABEL(g->lbl_status), "Failed");
    set_log(g, "Cannot open %s (%lu baud).", dev, baud);
    return;
  }
  g->rx_len = 0;
  gtk_button_set_label(GTK_BUTTON(g->btn_connect), "Disconnect");
  gtk_label_set_text(GTK_LABEL(g->lbl_status), "Connected");
  set_log(g, "Connected to %s @ %lu baud.", dev, baud);
  send_cmd(g, "GET_CFG");
}

static void on_apply_sample(GtkButton *b, gpointer u)
{
  (void)b;
  app_gui_t *g = (app_gui_t *)u;
  gtk_spin_button_update(GTK_SPIN_BUTTON(g->spin_sample));
  int v = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(g->spin_sample));
  char cmd[64];
  snprintf(cmd, sizeof(cmd), "SET_SAMPLE,%d", v);
  send_cmd(g, cmd);
}

static void on_apply_adv(GtkButton *b, gpointer u)
{
  (void)b;
  app_gui_t *g = (app_gui_t *)u;
  gtk_spin_button_update(GTK_SPIN_BUTTON(g->spin_adv));
  int v = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(g->spin_adv));
  char cmd[64];
  snprintf(cmd, sizeof(cmd), "SET_ADV,%d", v);
  send_cmd(g, cmd);
}

static void on_apply_filter(GtkButton *b, gpointer u)
{
  (void)b;
  app_gui_t *g = (app_gui_t *)u;
  int idx = gtk_combo_box_get_active(GTK_COMBO_BOX(g->combo_filter));
  if (idx < 0) idx = 0;
  char cmd[64];
  snprintf(cmd, sizeof(cmd), "SET_FILTER,%d", idx);
  send_cmd(g, cmd);
}

static void on_apply_mask(GtkButton *b, gpointer u)
{
  (void)b;
  app_gui_t *g = (app_gui_t *)u;
  int idx = gtk_combo_box_get_active(GTK_COMBO_BOX(g->combo_mask));
  int mask = (idx >= 0 && idx <= 2) ? (idx + 1) : 3;
  char cmd[64];
  snprintf(cmd, sizeof(cmd), "SET_MODE,%d", mask);
  send_cmd(g, cmd);
}

static void on_get_cfg(GtkButton *b, gpointer u)
{
  (void)b;
  send_cmd((app_gui_t *)u, "GET_CFG");
}

static void on_reinit(GtkButton *b, gpointer u)
{
  (void)b;
  send_cmd((app_gui_t *)u, "REINIT");
}

static void on_cloud_sync(GtkButton *b, gpointer u)
{
  (void)b;
  app_gui_t *g = (app_gui_t *)u;
  if (!g->cloud.enabled) {
    set_log(g, "Supabase not configured.");
    return;
  }
  int synced = cloud_sync_pending(&g->cloud, 32);
  set_log(g, "Cloud synced %d rows.", synced);
  refresh_db_view(g);
}

static void on_refresh_db(GtkButton *b, gpointer u)
{
  (void)b;
  refresh_db_view((app_gui_t *)u);
}

static GtkWidget *make_metric_card(const char *title, GtkWidget **out_val_label)
{
  GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
  gtk_style_context_add_class(gtk_widget_get_style_context(card), "kpi-card");

  GtkWidget *lbl_t = gtk_label_new(title);
  gtk_style_context_add_class(gtk_widget_get_style_context(lbl_t), "kpi-title");
  gtk_label_set_xalign(GTK_LABEL(lbl_t), 0.0f);

  GtkWidget *lbl_v = gtk_label_new("--");
  gtk_style_context_add_class(gtk_widget_get_style_context(lbl_v), "kpi-value");
  gtk_label_set_xalign(GTK_LABEL(lbl_v), 0.0f);

  gtk_box_pack_start(GTK_BOX(card), lbl_t, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(card), lbl_v, FALSE, FALSE, 0);
  *out_val_label = lbl_v;
  return card;
}

static GtkWidget *make_sec_btn(const char *label, GCallback cb, gpointer data)
{
  GtkWidget *b = gtk_button_new_with_label(label);
  gtk_style_context_add_class(gtk_widget_get_style_context(b), "btn-sec");
  g_signal_connect(b, "clicked", cb, data);
  return b;
}

static void add_tree_col(GtkWidget *tree, const char *title, int col_id)
{
  GtkCellRenderer *r = gtk_cell_renderer_text_new();
  GtkTreeViewColumn *c = gtk_tree_view_column_new_with_attributes(title, r, "text", col_id, NULL);
  gtk_tree_view_column_set_resizable(c, TRUE);
  gtk_tree_view_append_column(GTK_TREE_VIEW(tree), c);
}

int main(int argc, char **argv)
{
  gtk_init(&argc, &argv);

  app_gui_t app;
  memset(&app, 0, sizeof(app));
  app.port = SERIAL_INVALID_HANDLE;

  const char *db_path = "nhom7_data.db";
  const char *conf_path = "supabase.conf";
  if (!db_open(db_path)) {
    fprintf(stderr, "Failed to open SQLite DB: %s\n", db_path);
    return 1;
  }
  if (!cloud_load_config(conf_path, &app.cloud)) {
    snprintf(app.cloud.device_id, sizeof(app.cloud.device_id), "efr32-nhom7-01");
  }

  GtkCssProvider *css = gtk_css_provider_new();
  gtk_css_provider_load_from_data(css,
    "* { font-family: monospace; border-radius: 0px; }\n"
    "window { background: #ffffff; color: #111111; }\n"
    "label { color: #111111; }\n"
    ".title-main { font-size: 13px; font-weight: bold; color: #111111; }\n"
    ".subtitle { font-size: 10px; color: #444444; }\n"
    ".kpi-grid { border-top: 1px solid #222222; border-left: 1px solid #222222; }\n"
    ".kpi-card { background: #ffffff; border-right: 1px solid #222222; border-bottom: 1px solid #222222; padding: 6px 10px; }\n"
    ".kpi-title { font-size: 10px; color: #555555; }\n"
    ".kpi-value { font-size: 17px; font-weight: bold; color: #111111; }\n"
    ".btn-pri { background: #111111; color: #ffffff; border: 1px solid #111111; padding: 3px 10px; font-weight: bold; }\n"
    ".btn-pri:hover { background: #333333; }\n"
    ".btn-pri label { color: #ffffff; }\n"
    ".btn-sec { background: #f3f3f3; color: #111111; border: 1px solid #888888; padding: 3px 8px; }\n"
    ".btn-sec:hover { background: #e4e4e4; }\n"
    "entry, spinbutton { background: #ffffff; color: #111111; border: 1px solid #888888; min-height: 24px; padding: 0 4px; }\n"
    "combobox button, spinbutton button { background: #f3f3f3; color: #111111; border: 1px solid #888888; }\n"
    "combobox button label { color: #111111; }\n"
    "treeview { border: 1px solid #888888; }\n"
    "treeview header button { background: #ececec; color: #111111; border: none; border-bottom: 1px solid #222222; border-right: 1px solid #cccccc; font-weight: bold; padding: 4px 6px; }\n"
    "treeview header button label { color: #111111; }\n"
    "separator { background: #222222; min-height: 1px; }\n",
    -1, NULL);
  gtk_style_context_add_provider_for_screen(
    gdk_screen_get_default(), GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
  g_object_unref(css);

  app.window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
  gtk_window_set_title(GTK_WINDOW(app.window), "NHOM7 - EFR32MG21 DAQ (C / GTK3)");
  gtk_window_set_default_size(GTK_WINDOW(app.window), 880, 620);
  g_signal_connect(app.window, "destroy", G_CALLBACK(gtk_main_quit), NULL);

  GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
  gtk_container_set_border_width(GTK_CONTAINER(vbox), 8);
  gtk_container_add(GTK_CONTAINER(app.window), vbox);

  /* Header */
  GtkWidget *hbox_hdr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  gtk_box_pack_start(GTK_BOX(vbox), hbox_hdr, FALSE, FALSE, 0);

  GtkWidget *vbox_title = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
  GtkWidget *lbl_title = gtk_label_new("NHÓM 7 — Hệ thống Đo & Thu nhận Dữ liệu (EFR32MG21)");
  gtk_style_context_add_class(gtk_widget_get_style_context(lbl_title), "title-main");
  gtk_label_set_xalign(GTK_LABEL(lbl_title), 0.0f);
  GtkWidget *lbl_members = gtk_label_new(
    "Phan Phi Phàm (23207092)  ·  Nguyễn Trí Thức (23207115)  ·  Mạc Quang Khải (23207130)  ·  Phạm Quốc Trung (23207132)");
  gtk_style_context_add_class(gtk_widget_get_style_context(lbl_members), "subtitle");
  gtk_label_set_xalign(GTK_LABEL(lbl_members), 0.0f);
  gtk_box_pack_start(GTK_BOX(vbox_title), lbl_title, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(vbox_title), lbl_members, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(hbox_hdr), vbox_title, TRUE, TRUE, 0);

  char default_port[64];
  serial_detect_default_port(default_port, sizeof(default_port));
  app.entry_port = gtk_entry_new();
  gtk_entry_set_width_chars(GTK_ENTRY(app.entry_port), 16);
  gtk_entry_set_text(GTK_ENTRY(app.entry_port), argc > 1 ? argv[1] : default_port);
  gtk_box_pack_start(GTK_BOX(hbox_hdr), app.entry_port, FALSE, FALSE, 0);

  app.combo_baud = gtk_combo_box_text_new();
  gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(app.combo_baud), "115200");
  gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(app.combo_baud), "9600");
  gtk_combo_box_set_active(GTK_COMBO_BOX(app.combo_baud), 0);
  gtk_box_pack_start(GTK_BOX(hbox_hdr), app.combo_baud, FALSE, FALSE, 0);

  app.btn_connect = gtk_button_new_with_label("Connect");
  gtk_style_context_add_class(gtk_widget_get_style_context(app.btn_connect), "btn-pri");
  g_signal_connect(app.btn_connect, "clicked", G_CALLBACK(on_connect_clicked), &app);
  gtk_box_pack_start(GTK_BOX(hbox_hdr), app.btn_connect, FALSE, FALSE, 0);

  app.lbl_status = gtk_label_new("Offline");
  gtk_style_context_add_class(gtk_widget_get_style_context(app.lbl_status), "subtitle");
  gtk_box_pack_start(GTK_BOX(hbox_hdr), app.lbl_status, FALSE, FALSE, 4);

  gtk_box_pack_start(GTK_BOX(vbox), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), FALSE, FALSE, 0);

  /* KPI Cards (zero-gap bordered lab readout strip) */
  GtkWidget *grid_cards = gtk_grid_new();
  gtk_style_context_add_class(gtk_widget_get_style_context(grid_cards), "kpi-grid");
  gtk_grid_set_column_homogeneous(GTK_GRID(grid_cards), TRUE);
  gtk_grid_set_column_spacing(GTK_GRID(grid_cards), 0);
  gtk_grid_attach(GTK_GRID(grid_cards), make_metric_card("Temp AHT20 (I2C)", &app.lbl_temp_aht), 0, 0, 1, 1);
  gtk_grid_attach(GTK_GRID(grid_cards), make_metric_card("Humidity AHT20 (I2C)", &app.lbl_hum_aht), 1, 0, 1, 1);
  gtk_grid_attach(GTK_GRID(grid_cards), make_metric_card("Pressure BMP280 (SPI)", &app.lbl_press_bmp), 2, 0, 1, 1);
  gtk_grid_attach(GTK_GRID(grid_cards), make_metric_card("Temp BMP280 (SPI)", &app.lbl_temp_bmp), 3, 0, 1, 1);
  gtk_box_pack_start(GTK_BOX(vbox), grid_cards, FALSE, FALSE, 0);

  app.lbl_meta = gtk_label_new("Seq -  ·  Filter: -  ·  Sample: - ms  ·  BLE Adv: - ms  ·  Source: -");
  gtk_style_context_add_class(gtk_widget_get_style_context(app.lbl_meta), "subtitle");
  gtk_label_set_xalign(GTK_LABEL(app.lbl_meta), 0.0f);
  gtk_box_pack_start(GTK_BOX(vbox), app.lbl_meta, FALSE, FALSE, 0);

  /* Compact Config Toolbar */
  GtkWidget *hbar_cfg1 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_box_pack_start(GTK_BOX(vbox), hbar_cfg1, FALSE, FALSE, 0);

  app.spin_sample = gtk_spin_button_new_with_range(500, 60000, 100);
  gtk_spin_button_set_value(GTK_SPIN_BUTTON(app.spin_sample), 1000);
  gtk_box_pack_start(GTK_BOX(hbar_cfg1), app.spin_sample, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(hbar_cfg1), make_sec_btn("Sample (ms)", G_CALLBACK(on_apply_sample), &app), FALSE, FALSE, 0);

  app.spin_adv = gtk_spin_button_new_with_range(100, 10000, 50);
  gtk_spin_button_set_value(GTK_SPIN_BUTTON(app.spin_adv), 500);
  gtk_box_pack_start(GTK_BOX(hbar_cfg1), app.spin_adv, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(hbar_cfg1), make_sec_btn("BLE Adv (ms)", G_CALLBACK(on_apply_adv), &app), FALSE, FALSE, 0);

  app.combo_filter = gtk_combo_box_text_new();
  gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(app.combo_filter), "0: RAW");
  gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(app.combo_filter), "1: SMA");
  gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(app.combo_filter), "2: EMA");
  gtk_combo_box_set_active(GTK_COMBO_BOX(app.combo_filter), 2);
  gtk_box_pack_start(GTK_BOX(hbar_cfg1), app.combo_filter, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(hbar_cfg1), make_sec_btn("Filter", G_CALLBACK(on_apply_filter), &app), FALSE, FALSE, 0);

  app.combo_mask = gtk_combo_box_text_new();
  gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(app.combo_mask), "1: AHT20");
  gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(app.combo_mask), "2: BMP280");
  gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(app.combo_mask), "3: ALL");
  gtk_combo_box_set_active(GTK_COMBO_BOX(app.combo_mask), 2);
  gtk_box_pack_start(GTK_BOX(hbar_cfg1), app.combo_mask, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(hbar_cfg1), make_sec_btn("Mode", G_CALLBACK(on_apply_mask), &app), FALSE, FALSE, 0);

  gtk_box_pack_end(GTK_BOX(hbar_cfg1), make_sec_btn("Cloud", G_CALLBACK(on_cloud_sync), &app), FALSE, FALSE, 0);
  gtk_box_pack_end(GTK_BOX(hbar_cfg1), make_sec_btn("Re-probe", G_CALLBACK(on_reinit), &app), FALSE, FALSE, 0);
  gtk_box_pack_end(GTK_BOX(hbar_cfg1), make_sec_btn("Sync", G_CALLBACK(on_get_cfg), &app), FALSE, FALSE, 0);

  /* Live Chart */
  app.drawing_chart = gtk_drawing_area_new();
  gtk_widget_set_size_request(app.drawing_chart, -1, 175);
  g_signal_connect(app.drawing_chart, "draw", G_CALLBACK(on_draw_chart), &app);
  gtk_box_pack_start(GTK_BOX(vbox), app.drawing_chart, FALSE, FALSE, 0);

  /* Database Analytics & History */
  GtkWidget *hbar_q = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_box_pack_start(GTK_BOX(vbox), hbar_q, FALSE, FALSE, 0);

  app.lbl_stats = gtk_label_new("SQLite Analytics");
  gtk_style_context_add_class(gtk_widget_get_style_context(app.lbl_stats), "subtitle");
  gtk_label_set_xalign(GTK_LABEL(app.lbl_stats), 0.0f);
  gtk_box_pack_start(GTK_BOX(hbar_q), app.lbl_stats, TRUE, TRUE, 0);

  app.entry_from = gtk_entry_new();
  gtk_entry_set_width_chars(GTK_ENTRY(app.entry_from), 14);
  gtk_entry_set_placeholder_text(GTK_ENTRY(app.entry_from), "From ISO");
  gtk_box_pack_start(GTK_BOX(hbar_q), app.entry_from, FALSE, FALSE, 0);

  app.entry_to = gtk_entry_new();
  gtk_entry_set_width_chars(GTK_ENTRY(app.entry_to), 14);
  gtk_entry_set_placeholder_text(GTK_ENTRY(app.entry_to), "To ISO");
  gtk_box_pack_start(GTK_BOX(hbar_q), app.entry_to, FALSE, FALSE, 0);

  gtk_box_pack_start(GTK_BOX(hbar_q), make_sec_btn("Query", G_CALLBACK(on_refresh_db), &app), FALSE, FALSE, 0);

  app.db_store = gtk_list_store_new(9,
                                    G_TYPE_INT64, G_TYPE_STRING, G_TYPE_UINT,
                                    G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                    G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
  GtkWidget *tree = gtk_tree_view_new_with_model(GTK_TREE_MODEL(app.db_store));
  add_tree_col(tree, "ID", 0);
  add_tree_col(tree, "Timestamp", 1);
  add_tree_col(tree, "Seq", 2);
  add_tree_col(tree, "Temp(C)", 3);
  add_tree_col(tree, "Hum(%)", 4);
  add_tree_col(tree, "Pres(hPa)", 5);
  add_tree_col(tree, "BMP_T(C)", 6);
  add_tree_col(tree, "Filter", 7);
  add_tree_col(tree, "Source", 8);

  GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
  gtk_container_add(GTK_CONTAINER(scroll), tree);
  gtk_box_pack_start(GTK_BOX(vbox), scroll, TRUE, TRUE, 0);

  /* Footer status */
  app.lbl_log = gtk_label_new("Ready.");
  gtk_style_context_add_class(gtk_widget_get_style_context(app.lbl_log), "subtitle");
  gtk_label_set_xalign(GTK_LABEL(app.lbl_log), 0.0f);
  gtk_box_pack_start(GTK_BOX(vbox), app.lbl_log, FALSE, FALSE, 0);

  refresh_db_view(&app);
  g_timeout_add(50, on_poll_timer, &app);

  gtk_widget_show_all(app.window);
  gtk_main();

  if (serial_is_open(app.port)) serial_close(app.port);
  db_close();
  return 0;
}
