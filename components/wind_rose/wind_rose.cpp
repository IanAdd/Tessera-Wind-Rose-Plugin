#include "wind_rose.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>

namespace esphome::wind_rose {

using tessera::Font;
namespace ui = tessera::ui;

static constexpr int kSectors = 16;           // 22.5 deg per petal
static constexpr int kSpeedBuckets = 5;       // 0-5, 5-10, 10-15, 15-20, 20+ kn
static constexpr int kMaxSamples = 720;       // Up to 120 min @ 10s interval
static constexpr uint32_t kSampleStep = 10;   // Sample every 10 seconds
static constexpr float kPi = 3.14159265358979323846f;

struct WindSample {
  uint32_t epoch;
  float dir_deg;     // True compass wind direction (0-360)
  float speed_kn;    // Knots
  bool valid;
};

static float wrap_360(float deg) {
  float d = std::fmod(deg, 360.0f);
  if (d < 0.0f) d += 360.0f;
  return d;
}

static int speed_bucket(float kn) {
  if (kn < 5.0f) return 0;
  if (kn < 10.0f) return 1;
  if (kn < 15.0f) return 2;
  if (kn < 20.0f) return 3;
  return 4;
}

static lv_color_t bucket_color(int b) {
  switch (b) {
    case 0: return lv_color_hex(0x38BDF8);  // 0-5 kn: sky blue
    case 1: return lv_color_hex(0x22C55E);  // 5-10 kn: green
    case 2: return lv_color_hex(0xEAB308);  // 10-15 kn: yellow
    case 3: return lv_color_hex(0xF97316);  // 15-20 kn: orange
    default: return lv_color_hex(0xEF4444); // 20+ kn: red
  }
}

static const char *bucket_label(int b) {
  switch (b) {
    case 0: return "0-5";
    case 1: return "5-10";
    case 2: return "10-15";
    case 3: return "15-20";
    default: return "20+";
  }
}

static const char *cardinal_text(int idx) {
  switch (idx) {
    case 0: return "N";
    case 1: return "E";
    case 2: return "S";
    default: return "W";
  }
}

class WindRoseTile : public tessera::Tile {
 public:
  explicit WindRoseTile(const tessera::Plugin *plugin) : plugin_(plugin) {
    std::memset(samples_, 0, sizeof(samples_));
  }

  ~WindRoseTile() override {
    if (draw_buf_ != nullptr) {
      lv_draw_buf_destroy(draw_buf_);
      draw_buf_ = nullptr;
    }
  }

  void create(const tessera::TileContext &c) override {
    width_ = c.width;
    height_ = c.height;
    history_sec_ = (uint32_t)((c.options["history_min"] | 60) * 60);
    if (history_sec_ < 300) history_sec_ = 3600;

    // Leave room on the right for the speed legend column
    const int legend_w = 46;
    const int avail_w = std::max(120, width_ - legend_w);
    const int side = std::min(avail_w, height_);
    canvas_size_ = std::max(120, side - 4);

    // ARGB8888 transparent canvas so Tessera's card background shows through
    draw_buf_ = lv_draw_buf_create(canvas_size_, canvas_size_, LV_COLOR_FORMAT_ARGB8888, LV_STRIDE_AUTO);

    canvas_ = lv_canvas_create(c.parent);
    if (draw_buf_ != nullptr) {
      lv_canvas_set_draw_buf(canvas_, draw_buf_);
    }
    lv_obj_set_size(canvas_, canvas_size_, canvas_size_);
    lv_obj_set_pos(canvas_, (avail_w - canvas_size_) / 2, (height_ - canvas_size_) / 2);
    lv_obj_remove_flag(canvas_, LV_OBJ_FLAG_CLICKABLE);

    // Top-left & Top-right bold readouts
    lbl_spd_ = ui::label(c.parent, Font::TITLE, theme::INK);
    lv_obj_set_pos(lbl_spd_, 4, 2);
    lv_obj_move_foreground(lbl_spd_);

    lbl_dir_ = ui::label(c.parent, Font::TITLE, theme::INK);
    lv_obj_set_width(lbl_dir_, width_ - 8);
    lv_obj_set_style_text_align(lbl_dir_, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(lbl_dir_, 4, 2);
    lv_obj_move_foreground(lbl_dir_);

    // Bottom-left & Bottom-right bold readouts (matching top font & color)
    const int bottom_y = height_ - ui::line_height(Font::TITLE) - 2;
    lbl_hdg_ = ui::label(c.parent, Font::TITLE, theme::INK);
    lv_obj_set_pos(lbl_hdg_, 4, bottom_y);
    lv_obj_move_foreground(lbl_hdg_);

    lbl_rel_ = ui::label(c.parent, Font::TITLE, theme::INK);
    lv_obj_set_width(lbl_rel_, width_ - 8);
    lv_obj_set_style_text_align(lbl_rel_, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(lbl_rel_, 4, bottom_y);
    lv_obj_move_foreground(lbl_rel_);

    // Right-hand vertical color legend (highest speeds at top, lowest at bottom)
    const int leg_x = width_ - legend_w + 2;
    const int leg_top = ui::line_height(Font::TITLE) + 10;
    const int leg_bot = bottom_y - 8;
    const int leg_h = std::max(70, leg_bot - leg_top);
    const int row_h = leg_h / kSpeedBuckets;

    for (int i = 0; i < kSpeedBuckets; ++i) {
      const int b = (kSpeedBuckets - 1) - i;  // 4 (20+) down to 0 (0-5)
      const int ry = leg_top + i * row_h;

      lv_obj_t *swatch = lv_obj_create(c.parent);
      lv_obj_remove_style_all(swatch);
      lv_obj_set_size(swatch, 10, std::max(8, row_h - 4));
      lv_obj_set_pos(swatch, leg_x, ry + 2);
      lv_obj_set_style_bg_color(swatch, bucket_color(b), 0);
      lv_obj_set_style_bg_opa(swatch, LV_OPA_COVER, 0);
      lv_obj_set_style_radius(swatch, 2, 0);
      lv_obj_remove_flag(swatch, LV_OBJ_FLAG_CLICKABLE);
      legend_swatches_[i] = swatch;

      lv_obj_t *lbl = ui::label(c.parent, Font::BODY, theme::INK);
      lv_obj_set_pos(lbl, leg_x + 13, ry + (row_h - ui::line_height(Font::BODY)) / 2);
      ui::set_text(lbl, bucket_label(b));
      lv_obj_move_foreground(lbl);
      legend_labels_[i] = lbl;
    }

    lbl_status_ = ui::label(c.parent, Font::BODY, theme::MUTED);
    lv_obj_set_width(lbl_status_, width_);
    lv_obj_set_style_text_align(lbl_status_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(lbl_status_, 0, (height_ - ui::line_height(Font::BODY)) / 2);
    lv_obj_move_foreground(lbl_status_);

    dirty_ = true;
  }

  void on_state(JsonObjectConst data) override {
    JsonObjectConst ents = data["entities"];
    if (ents.isNull()) return;

    auto parse_num = [&](const char *key, float &out, bool &valid) {
      JsonObjectConst e = ents[key];
      if (e.isNull()) return;
      const char *st = e["state"] | "";
      if (!st[0] || std::strcmp(st, "unavailable") == 0 || std::strcmp(st, "unknown") == 0) {
        return;
      }
      char *end = nullptr;
      float v = std::strtof(st, &end);
      if (end != st) {
        out = v;
        valid = true;
      }
    };

    parse_num("wind_dir", cur_dir_, has_dir_);
    parse_num("wind_speed", cur_spd_, has_spd_);
    parse_num("heading", cur_hdg_, has_hdg_);

    if (has_dir_) cur_dir_ = wrap_360(cur_dir_);
    if (has_hdg_) cur_hdg_ = wrap_360(cur_hdg_);
    if (has_spd_ && cur_spd_ < 0.0f) cur_spd_ = 0.0f;

    if (has_dir_ && has_spd_ && sample_count_ == 0 && last_epoch_ > 0) {
      push_sample(last_epoch_, cur_dir_, cur_spd_);
    }
    dirty_ = true;
  }

  void on_tick(uint32_t epoch) override {
    if (epoch > 0) {
      last_epoch_ = epoch;
      if (has_dir_ && has_spd_) {
        if (sample_count_ == 0 || (epoch - last_sample_epoch_) >= kSampleStep) {
          push_sample(epoch, cur_dir_, cur_spd_);
          dirty_ = true;
        }
      }
    }

    if (!has_dir_ || !has_spd_) {
      ui::set_text(lbl_status_, plugin_->text("no_sensors"));
      ui::set_text(lbl_spd_, "");
      ui::set_text(lbl_dir_, "");
      ui::set_text(lbl_hdg_, "");
      ui::set_text(lbl_rel_, "");
      return;
    }

    ui::set_text(lbl_status_, "");

    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.1f kn", cur_spd_);
    ui::set_text(lbl_spd_, buf);

    std::snprintf(buf, sizeof(buf), "%03.0f° T", cur_dir_);
    ui::set_text(lbl_dir_, buf);

    const float hdg = has_hdg_ ? cur_hdg_ : 0.0f;
    std::snprintf(buf, sizeof(buf), "HDG %03.0f°", hdg);
    ui::set_text(lbl_hdg_, buf);

    float rel = wrap_360(cur_dir_ - hdg);
    if (rel > 180.0f) {
      std::snprintf(buf, sizeof(buf), "%.0f° P", 360.0f - rel);
    } else {
      std::snprintf(buf, sizeof(buf), "%.0f° S", rel);
    }
    ui::set_text(lbl_rel_, buf);

    if (dirty_) {
      render_rose(epoch);
      dirty_ = false;
    }
  }

  void on_theme() override {
    ui::set_color(lbl_spd_, theme::INK);
    ui::set_color(lbl_dir_, theme::INK);
    ui::set_color(lbl_hdg_, theme::INK);
    ui::set_color(lbl_rel_, theme::INK);
    ui::set_color(lbl_status_, theme::MUTED);
    for (int i = 0; i < kSpeedBuckets; ++i) {
      if (legend_labels_[i] != nullptr) {
        ui::set_color(legend_labels_[i], theme::INK);
      }
    }
    dirty_ = true;
  }

 private:
  void push_sample(uint32_t epoch, float dir, float spd) {
    samples_[write_idx_] = WindSample{epoch, dir, spd, true};
    write_idx_ = (write_idx_ + 1) % kMaxSamples;
    if (sample_count_ < kMaxSamples) sample_count_++;
    last_sample_epoch_ = epoch;
  }

  void fill_quad(lv_layer_t &layer, int x0, int y0, int x1, int y1, int x2, int y2, int x3, int y3, lv_color_t col) {
    lv_draw_triangle_dsc_t tri;
    lv_draw_triangle_dsc_init(&tri);
    tri.color = col;
    tri.opa = LV_OPA_COVER;

    tri.p[0] = {(lv_value_precise_t)x0, (lv_value_precise_t)y0};
    tri.p[1] = {(lv_value_precise_t)x1, (lv_value_precise_t)y1};
    tri.p[2] = {(lv_value_precise_t)x2, (lv_value_precise_t)y2};
    lv_draw_triangle(&layer, &tri);

    tri.p[0] = {(lv_value_precise_t)x0, (lv_value_precise_t)y0};
    tri.p[1] = {(lv_value_precise_t)x2, (lv_value_precise_t)y2};
    tri.p[2] = {(lv_value_precise_t)x3, (lv_value_precise_t)y3};
    lv_draw_triangle(&layer, &tri);
  }

  void draw_line(lv_layer_t &layer, int x0, int y0, int x1, int y1, lv_color_t col, int w) {
    lv_draw_line_dsc_t ld;
    lv_draw_line_dsc_init(&ld);
    ld.color = col;
    ld.width = w;
    ld.opa = LV_OPA_COVER;
    ld.p1 = {(lv_value_precise_t)x0, (lv_value_precise_t)y0};
    ld.p2 = {(lv_value_precise_t)x1, (lv_value_precise_t)y1};
    lv_draw_line(&layer, &ld);
  }

  void render_rose(uint32_t now_epoch) {
    if (draw_buf_ == nullptr) return;

    // Detect light vs dark theme from lbl_spd_ text brightness
    const lv_color_t ink = lv_obj_get_style_text_color(lbl_spd_, LV_PART_MAIN);
    const bool is_dark_theme = ((int)ink.red + (int)ink.green + (int)ink.blue) > 384;

    const lv_color_t ring_col = is_dark_theme ? lv_color_hex(0x475569) : lv_color_hex(0x94A3B8);
const lv_color_t bow_col = lv_color_hex(0x0284C7);
const lv_color_t north_col = lv_color_hex(0xDC2626);
const lv_color_t cardinal_col = is_dark_theme ? lv_color_hex(0xF8FAFC) : lv_color_hex(0x0F172A);
const lv_color_t arrow_col = lv_color_hex(0xEA580C);
lv_canvas_fill_bg(canvas_, lv_color_black(), LV_OPA_TRANSP);
lv_layer_t layer;
lv_canvas_init_layer(canvas_, &layer);
const float cx = canvas_size_ * 0.5f;
const float cy = canvas_size_ * 0.5f;
const float outer_r = (canvas_size_ * 0.5f) - 28.0f;
const float inner_r = 12.0f;
const float hdg = has_hdg_ ? cur_hdg_ : 0.0f;
// 1. Concentric frequency rings (25%, 50%, 75%, 100%)
for (int r_step = 1; r_step <= 4; ++r_step) {
const int rad = (int)(inner_r + (outer_r - inner_r) * (r_step / 4.0f));
lv_draw_arc_dsc_t arc;
lv_draw_arc_dsc_init(&arc);
arc.color = ring_col;
arc.width = 1;
arc.start_angle = 0;
arc.end_angle = 360;
arc.center = {(int32_t)cx, (int32_t)cy};
arc.radius = rad;
lv_draw_arc(&layer, &arc);
}
// 2. Aggregate samples into 16 sectors x 5 speed buckets
int counts[kSectors][kSpeedBuckets] = {{0}};
int sector_totals[kSectors] = {0};
int valid_total = 0;
for (int i = 0; i < sample_count_; ++i) {
const WindSample &s = samples_[i];
if (!s.valid) continue;
if (now_epoch > 0 && s.epoch > 0 && (now_epoch - s.epoch) > history_sec_) continue;
int sec = (int)std::floor(wrap_360(s.dir_deg + 11.25f) / 22.5f) % kSectors;
int bkt = speed_bucket(s.speed_kn);
counts[sec][bkt]++;
sector_totals[sec]++;
valid_total++;
}
int max_sector = 1;
for (int s = 0; s < kSectors; ++s) {
if (sector_totals[s] > max_sector) max_sector = sector_totals[s];
}
// 3. Draw 16 stacked speed petals rotated by (-hdg) so bow is at 12 o'clock
const float half_wedge_rad = (18.0f * 0.5f) * (kPi / 180.0f);
if (valid_total > 0) {
for (int s = 0; s < kSectors; ++s) {
if (sector_totals[s] == 0) continue;
const float center_deg = wrap_360((s * 22.5f) - hdg);
const float a0 = (center_deg - 90.0f) * (kPi / 180.0f) - half_wedge_rad;
const float a1 = (center_deg - 90.0f) * (kPi / 180.0f) + half_wedge_rad;
float r_curr = inner_r;
for (int b = 0; b < kSpeedBuckets; ++b) {
if (counts[s][b] == 0) continue;
const float span = ((outer_r - inner_r) * (float)counts[s][b]) / (float)max_sector;
const float r_next = std::min(outer_r, r_curr + span);
const int x0 = (int)(cx + r_curr * std::cos(a0));
const int y0 = (int)(cy + r_curr * std::sin(a0));
const int x1 = (int)(cx + r_next * std::cos(a0));
const int y1 = (int)(cy + r_next * std::sin(a0));
const int x2 = (int)(cx + r_next * std::cos(a1));
const int y2 = (int)(cy + r_next * std::sin(a1));
const int x3 = (int)(cx + r_curr * std::cos(a1));
const int y3 = (int)(cy + r_curr * std::sin(a1));
fill_quad(layer, x0, y0, x1, y1, x2, y2, x3, y3, bucket_color(b));
r_curr = r_next;
}
}
}
// 4. Rotating compass ticks & bold N / E / S / W labels
for (int i = 0; i < 16; ++i) {
const float true_deg = i * 22.5f;
const float rel_deg = wrap_360(true_deg - hdg);
const float rad = (rel_deg - 90.0f) * (kPi / 180.0f);
const bool is_cardinal = (i % 4) == 0;
const float tick_in = is_cardinal ? (outer_r - 7.0f) : (outer_r - 3.0f);
draw_line(layer,
(int)(cx + tick_in * std::cos(rad)),
(int)(cy + tick_in * std::sin(rad)),
(int)(cx + (outer_r + 2.0f) * std::cos(rad)),
(int)(cy + (outer_r + 2.0f) * std::sin(rad)),
(i == 0) ? north_col : (is_cardinal ? cardinal_col : ring_col),
is_cardinal ? 2 : 1);
if (is_cardinal) {
const float lbl_r = outer_r + 14.0f;
const int lx = (int)(cx + lbl_r * std::cos(rad)) - 6;
const int ly = (int)(cy + lbl_r * std::sin(rad)) - 8;
const lv_color_t c_col = (i == 0) ? north_col : cardinal_col;
const char *txt = cardinal_text(i / 4);
// Draw twice with 1px horizontal offset for crisp bold weight
for (int dx = 0; dx <= 1; ++dx) {
lv_draw_label_dsc_t ldsc;
lv_draw_label_dsc_init(&ldsc);
ldsc.color = c_col;
ldsc.text = txt;
lv_area_t area = {lx + dx, ly, lx + dx + 18, ly + 18};
lv_draw_label(&layer, &ldsc, &area);
}
}
}
// 5. Fixed boat bow marker at top (12 o'clock)
const int top_y = (int)(cy - outer_r - 4.0f);
draw_line(layer, (int)cx, top_y - 8, (int)cx - 5, top_y + 2, bow_col, 2);
draw_line(layer, (int)cx, top_y - 8, (int)cx + 5, top_y + 2, bow_col, 2);
// 6. Live wind direction pointer arrow
if (has_dir_) {
const float live_rel = wrap_360(cur_dir_ - hdg);
const float r_ang = (live_rel - 90.0f) * (kPi / 180.0f);
const float tip_r = inner_r + 4.0f;
const float tail_r = outer_r + 2.0f;
const int tx = (int)(cx + tip_r * std::cos(r_ang));
const int ty = (int)(cy + tip_r * std::sin(r_ang));
const int bx = (int)(cx + tail_r * std::cos(r_ang));
const int by = (int)(cy + tail_r * std::sin(r_ang));
draw_line(layer, bx, by, tx, ty, arrow_col, 2);
const float head_ang1 = r_ang + 0.35f;
const float head_ang2 = r_ang - 0.35f;
draw_line(layer, tx, ty, (int)(tx + 10.0f * std::cos(head_ang1)),
(int)(ty + 10.0f * std::sin(head_ang1)), arrow_col, 2);
draw_line(layer, tx, ty, (int)(tx + 10.0f * std::cos(head_ang2)),
(int)(ty + 10.0f * std::sin(head_ang2)), arrow_col, 2);
}
lv_canvas_finish_layer(canvas_, &layer);
lv_obj_invalidate(canvas_);
}
const tessera::Plugin *plugin_;
int width_ = 0;
int height_ = 0;
int canvas_size_ = 200;
uint32_t history_sec_ = 3600;
lv_draw_buf_t *draw_buf_ = nullptr;
lv_obj_t *canvas_{};
lv_obj_t *lbl_spd_{};
lv_obj_t *lbl_dir_{};
lv_obj_t *lbl_hdg_{};
lv_obj_t *lbl_rel_{};
lv_obj_t *lbl_status_{};
lv_obj_t *legend_swatches_[kSpeedBuckets]{};
lv_obj_t *legend_labels_[kSpeedBuckets]{};
WindSample samples_[kMaxSamples];
int write_idx_ = 0;
int sample_count_ = 0;
uint32_t last_epoch_ = 0;
uint32_t last_sample_epoch_ = 0;
float cur_dir_ = 0.0f;
float cur_spd_ = 0.0f;
float cur_hdg_ = 0.0f;
bool has_dir_ = false;
bool has_spd_ = false;
bool has_hdg_ = false;
bool dirty_ = true;
};
void WindRosePlugin::setup() {
add_tile("marine_wind_rose", [this] { return new WindRoseTile(this); });
}
}  // namespace esphome::wind_rose