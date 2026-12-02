// Attention alert: Archon's Attention Queue has something new for you.
//   flash: a full-screen light show on the top layer (hue-cycling backdrop, expanding neon rings,
//          counter-spinning arcs, a strobe on the beat, "HEY!" bouncing) until any knob or touch input;
//   card:  then the ask itself (project, item, workflow, the question), the knob steps through the queue;
//   badge: a bell pill at 12 o'clock for as long as the queue is not empty.
#include "ui.h"
#include <lvgl.h>
#include "board_pins.h"

static const uint32_t C_BG = 0x000000, C_TEXT = 0xF2F2F2, C_DIM = 0x8A8F98, C_NEED = 0xFFB300, C_PANEL = 0x12141A;
static const uint32_t FRAME_MS = 45;

// ------------------------------------------------------------------ flash
static lv_obj_t *flashObj;
static lv_timer_t *flashTimer;
static uint32_t frame = 0;
static char flLine1[48], flLine2[64], flCount[24];

static lv_color_t hsv(int h, int s, int v) { return lv_color_hsv_to_rgb((uint16_t)(((h % 360) + 360) % 360), s, v); }

static void arc(lv_layer_t *layer, int cx, int cy, int r, int w, int a0, int a1, lv_color_t c, lv_opa_t opa) {
  lv_draw_arc_dsc_t d;
  lv_draw_arc_dsc_init(&d);
  d.center.x = cx;
  d.center.y = cy;
  d.radius = r;
  d.width = w;
  d.start_angle = ((a0 % 360) + 360) % 360;
  d.end_angle = a1 - a0 >= 360 ? d.start_angle + 360 : ((a1 % 360) + 360) % 360;   // full ring stays full
  d.color = c;
  d.opa = opa;
  d.rounded = 1;
  lv_draw_arc(layer, &d);
}

static void text(lv_layer_t *layer, const char *s, const lv_font_t *font, lv_color_t c, int cx, int y, int w) {
  lv_draw_label_dsc_t d;
  lv_draw_label_dsc_init(&d);
  d.text = s;
  d.text_local = 1;
  d.font = font;
  d.color = c;
  d.align = LV_TEXT_ALIGN_CENTER;
  lv_area_t a = {cx - w / 2, y, cx + w / 2, y + lv_font_get_line_height(font)};
  lv_draw_label(layer, &d, &a);
}

static void flashDraw(lv_event_t *e) {
  lv_layer_t *layer = lv_event_get_layer(e);
  const int cx = LCD_W / 2, cy = LCD_H / 2;
  const uint32_t t = frame;
  const int hue = (int)(t * 7);
  const uint32_t beat = t % 16;                     // ~0.7 s bar; strobe on its first two frames
  const bool strobe = beat < 2 && (t / 16) % 2 == 0;

  // backdrop: deep colour that slides round the wheel and breathes on the beat
  lv_draw_rect_dsc_t bg;
  lv_draw_rect_dsc_init(&bg);
  bg.bg_opa = LV_OPA_COVER;
  bg.bg_color = strobe ? lv_color_hex(0xFFFFFF) : hsv(hue, 85, 22 + (int)(16 - beat) * 2);
  lv_area_t all = {0, 0, LCD_W - 1, LCD_H - 1};
  lv_draw_rect(layer, &bg, &all);

  // neon rings pouring out of the centre
  for (int k = 0; k < 5; k++) {
    int r = (int)((t * 9 + k * 52) % 260);
    if (r < 16) continue;
    lv_opa_t opa = (lv_opa_t)(255 - r * 255 / 260);
    arc(layer, cx, cy, r, 10, 0, 360, hsv(hue + 140 + k * 45, 90, 100), opa);
  }
  // counter-spinning arcs on the rim
  int spin = (int)(t * 11);
  for (int k = 0; k < 3; k++) arc(layer, cx, cy, 226, 14, spin + k * 120, spin + k * 120 + 70, hsv(hue + 60 + k * 100, 80, 100), LV_OPA_COVER);
  for (int k = 0; k < 4; k++) arc(layer, cx, cy, 200, 6, -spin * 2 + k * 90, -spin * 2 + k * 90 + 30, hsv(hue + 200, 60, 100), LV_OPA_80);

  // the words: a dark disc so they read over the light show, "HEY!" bouncing on the beat
  lv_draw_rect_dsc_t disc;
  lv_draw_rect_dsc_init(&disc);
  disc.radius = LV_RADIUS_CIRCLE;
  disc.bg_color = lv_color_hex(C_BG);
  disc.bg_opa = LV_OPA_70;
  lv_area_t da = {cx - 150, cy - 150, cx + 150, cy + 150};
  lv_draw_rect(layer, &disc, &da);
  int jx = (int)(5 * sinf(t * 1.7f)), jy = beat < 4 ? -(int)(4 - beat) * 3 : 0;
  lv_color_t ink = strobe ? lv_color_hex(0x000000) : hsv(hue + 180, 30, 100);
  text(layer, "HEY!", &lv_font_montserrat_48, ink, cx + jx, cy - 100 + jy, 280);
  text(layer, "Archon needs you", &lv_font_montserrat_24, lv_color_hex(C_TEXT), cx, cy - 34, 290);
  text(layer, flLine1, &lv_font_montserrat_16, lv_color_hex(C_NEED), cx, cy + 4, 270);
  text(layer, flLine2, &lv_font_montserrat_14, lv_color_hex(C_DIM), cx, cy + 30, 260);
  text(layer, flCount, &lv_font_montserrat_14, lv_color_hex(C_TEXT), cx, cy + 62, 240);
  text(layer, "turn, press or tap to see", &lv_font_montserrat_14, lv_color_hex(C_DIM), cx, cy + 100, 260);
}

static void flashTick(lv_timer_t *) {
  frame++;
  lv_obj_invalidate(flashObj);
}

// ------------------------------------------------------------------ card
static lv_obj_t *card, *cdRing, *cdHead, *cdPos, *cdProject, *cdItem, *cdWhere, *cdMsg, *cdForm, *cdHint;

static lv_obj_t *mkLabel(lv_obj_t *parent, const lv_font_t *font, uint32_t color, int y, int w) {
  lv_obj_t *l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_width(l, w);
  lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
  lv_label_set_text(l, "");
  lv_obj_align(l, LV_ALIGN_TOP_MID, 0, y);
  return l;
}

static void buildCard() {
  card = lv_obj_create(lv_layer_top());
  lv_obj_set_size(card, LCD_W, LCD_H);
  lv_obj_center(card);
  lv_obj_set_style_bg_color(card, lv_color_hex(C_BG), 0);
  lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(card, 0, 0);
  lv_obj_set_style_radius(card, 0, 0);
  lv_obj_set_style_pad_all(card, 0, 0);
  lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);

  cdRing = lv_arc_create(card);                       // amber rim that breathes while the card is up
  lv_obj_set_size(cdRing, 470, 470);
  lv_obj_center(cdRing);
  lv_arc_set_bg_angles(cdRing, 0, 360);
  lv_arc_set_value(cdRing, 0);
  lv_obj_remove_style(cdRing, nullptr, LV_PART_KNOB);
  lv_obj_remove_flag(cdRing, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_arc_width(cdRing, 10, LV_PART_MAIN);
  lv_obj_set_style_arc_width(cdRing, 0, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(cdRing, lv_color_hex(C_NEED), LV_PART_MAIN);

  cdHead    = mkLabel(card, &lv_font_montserrat_20, C_NEED, 52, 260);
  cdPos     = mkLabel(card, &lv_font_montserrat_14, C_DIM, 80, 200);
  cdProject = mkLabel(card, &lv_font_montserrat_16, C_DIM, 110, 340);
  cdItem    = mkLabel(card, &lv_font_montserrat_24, C_TEXT, 134, 390);
  cdWhere   = mkLabel(card, &lv_font_montserrat_14, C_DIM, 170, 380);
  cdMsg     = mkLabel(card, &lv_font_montserrat_20, C_TEXT, 204, 380);
  lv_label_set_long_mode(cdMsg, LV_LABEL_LONG_WRAP);
  lv_obj_set_height(cdMsg, 6 * 24);                   // six lines, then clipped
  lv_obj_set_style_text_line_space(cdMsg, 2, 0);
  cdForm    = mkLabel(card, &lv_font_montserrat_14, C_NEED, 364, 320);
  cdHint    = mkLabel(card, &lv_font_montserrat_14, C_DIM, 392, 300);
  lv_obj_add_flag(card, LV_OBJ_FLAG_HIDDEN);
}

// ------------------------------------------------------------------ badge
static lv_obj_t *badge, *badgeLbl;
static lv_timer_t *pulseTimer;
static uint32_t pulse = 0;

static void buildBadge() {
  badge = lv_obj_create(lv_layer_top());
  lv_obj_set_size(badge, LV_SIZE_CONTENT, 26);
  lv_obj_align(badge, LV_ALIGN_TOP_MID, 0, 6);
  lv_obj_set_style_radius(badge, 13, 0);
  lv_obj_set_style_bg_color(badge, lv_color_hex(C_NEED), 0);
  lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(badge, 0, 0);
  lv_obj_set_style_pad_hor(badge, 12, 0);
  lv_obj_set_style_pad_ver(badge, 0, 0);
  lv_obj_remove_flag(badge, LV_OBJ_FLAG_SCROLLABLE);
  badgeLbl = lv_label_create(badge);
  lv_obj_set_style_text_font(badgeLbl, &lv_font_montserrat_16, 0);
  lv_obj_set_style_text_color(badgeLbl, lv_color_hex(C_BG), 0);
  lv_obj_center(badgeLbl);
  lv_obj_add_flag(badge, LV_OBJ_FLAG_HIDDEN);
}

static void pulseTick(lv_timer_t *) {                // badge and card rim breathe together
  if (lv_obj_has_flag(badge, LV_OBJ_FLAG_HIDDEN) && lv_obj_has_flag(card, LV_OBJ_FLAG_HIDDEN)) return;
  pulse++;
  float s = 0.5f - 0.5f * cosf(pulse * 0.25f);
  lv_opa_t o = (lv_opa_t)(110 + 145 * s);
  lv_obj_set_style_bg_opa(badge, o, 0);
  lv_obj_set_style_arc_opa(cdRing, o, LV_PART_MAIN);
}

// ------------------------------------------------------------------ api
enum class Mode : uint8_t { None, Flash, Card };
static Mode mode = Mode::None;

void uiAlertFlash(const AtItem &first, uint8_t count) {
  snprintf(flLine1, sizeof flLine1, "%s", first.project[0] ? first.project : first.workflow);
  snprintf(flLine2, sizeof flLine2, "%s", first.item[0] ? first.item : first.workflow);
  if (count > 1) snprintf(flCount, sizeof flCount, "%u waiting on you", count); else flCount[0] = 0;
  lv_obj_add_flag(card, LV_OBJ_FLAG_HIDDEN);
  if (mode != Mode::Flash) frame = 0;
  mode = Mode::Flash;
  lv_obj_remove_flag(flashObj, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(flashObj);
  lv_timer_resume(flashTimer);
}

void uiAlertCard(const AtQueue &q, int sel) {
  if (mode == Mode::Flash) { lv_timer_pause(flashTimer); lv_obj_add_flag(flashObj, LV_OBJ_FLAG_HIDDEN); }
  mode = Mode::Card;
  lv_obj_remove_flag(card, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(card);
  if (!q.n) return;
  if (sel < 0) sel = 0;
  if (sel >= q.n) sel = q.n - 1;
  const AtItem &it = q.items[sel];
  char buf[96];
  bool ask = !strcmp(it.kind, "attention") || !strcmp(it.kind, "awaiting_response");
  if (ask) snprintf(buf, sizeof buf, LV_SYMBOL_BELL " %s", it.priority ? "URGENT: NEEDS YOU" : "NEEDS YOU");
  else {
    snprintf(buf, sizeof buf, LV_SYMBOL_WARNING " %s", it.kind);
    for (char *p = buf; *p; p++) if (*p == '_') *p = ' ';
  }
  lv_label_set_text(cdHead, buf);
  if (q.count > 1) snprintf(buf, sizeof buf, "%d of %u", sel + 1, q.count); else buf[0] = 0;
  lv_label_set_text(cdPos, buf);
  lv_label_set_text(cdProject, it.project);
  lv_label_set_text(cdItem, it.item[0] ? it.item : it.workflow);
  if (it.workflow[0] && it.node[0]) snprintf(buf, sizeof buf, "%s  |  %s", it.workflow, it.node);
  else snprintf(buf, sizeof buf, "%s", it.workflow);
  lv_label_set_text(cdWhere, buf);
  lv_label_set_text(cdMsg, it.message);
  // the message font steps down for long questions so more of it fits
  lv_obj_set_style_text_font(cdMsg, strlen(it.message) > 120 ? &lv_font_montserrat_16 : &lv_font_montserrat_20, 0);
  if (!strcmp(it.form, "approval")) snprintf(buf, sizeof buf, "approve or reject in Archon");
  else if (it.options) snprintf(buf, sizeof buf, "%u options  |  answer in Archon", it.options);
  else if (ask) snprintf(buf, sizeof buf, "answer in Archon");
  else snprintf(buf, sizeof buf, "see Archon");
  lv_label_set_text(cdForm, buf);
  lv_label_set_text(cdHint, q.n > 1 ? "turn: next    press: done" : "press: done");
}

void uiAlertHide() {
  mode = Mode::None;
  lv_timer_pause(flashTimer);
  lv_obj_add_flag(flashObj, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(card, LV_OBJ_FLAG_HIDDEN);
}

void uiAlertBadge(uint8_t count) {
  if (!count) { lv_obj_add_flag(badge, LV_OBJ_FLAG_HIDDEN); return; }
  char buf[16];
  snprintf(buf, sizeof buf, LV_SYMBOL_BELL " %u", count);
  lv_label_set_text(badgeLbl, buf);
  lv_obj_remove_flag(badge, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(badge);
}

void uiAlertInit() {
  flashObj = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(flashObj);
  lv_obj_set_size(flashObj, LCD_W, LCD_H);
  lv_obj_remove_flag(flashObj, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(flashObj, flashDraw, LV_EVENT_DRAW_MAIN, nullptr);
  lv_obj_add_flag(flashObj, LV_OBJ_FLAG_HIDDEN);
  flashTimer = lv_timer_create(flashTick, FRAME_MS, nullptr);
  lv_timer_pause(flashTimer);
  buildCard();
  buildBadge();
  pulseTimer = lv_timer_create(pulseTick, 60, nullptr);
}
