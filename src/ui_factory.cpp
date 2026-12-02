// Archon Factory screen: the pack's map as a vertical pipeline, one row per card (a group of stages or
// a lone stage) with its counts. On the page it frames the busiest row; touched, the knob walks the
// rows and the bottom band names the items in the focused one. Painted in one draw callback, like
// the workflow graph.
#include "ui.h"
#include <lvgl.h>
#include "board_pins.h"
#include "net.h"

static const uint32_t C_BG = 0x000000, C_TEXT = 0xF2F2F2, C_DIM = 0x8A8F98, C_PANEL = 0x12141A,
                      C_EDGE = 0x3A4048, C_RING_BG = 0x1E2228, C_RUN = 0x42A5F5, C_ITEMS = 0x3DDC84,
                      C_NEED = 0xFFB300, C_ACCENT = 0xFF7A45;

// Geometry (px): rows ROW apart, the focused row at FOCUS_Y; the bands hide what pans past them.
static const int ROW = 64, ROW_H = 52, ROW_W = 344, FOCUS_Y = 236, BAND_TOP = 116, BAND_BOT = 360;

static lv_obj_t *scrFactory, *fxCanvas;
static Factory fx;
static char fxClock[16];
static uint8_t fxPages = 0, fxPage = 0;
static int fxFocus = 0;
static bool fxWalking = false, fxBlink = false, fxValid = false;
static int32_t fxPan = 0;         // y of row 0 relative to FOCUS_Y, animated

static uint32_t rowColor(const FxStage &s) {
  if (s.needYou) return C_NEED;
  if (s.working) return C_RUN;
  if (s.items) return C_ITEMS;
  return C_EDGE;
}

static void drawText(lv_layer_t *layer, const char *text, const lv_font_t *font, uint32_t color, int x, int y, int w,
                     lv_text_align_t align = LV_TEXT_ALIGN_CENTER) {
  lv_draw_label_dsc_t d;
  lv_draw_label_dsc_init(&d);
  d.text = text;
  d.text_local = 1;               // deferred draw; `text` is usually a stack buffer
  d.font = font;
  d.color = lv_color_hex(color);
  d.align = align;
  d.flag = LV_TEXT_FLAG_NONE;
  lv_area_t a;
  if (align == LV_TEXT_ALIGN_CENTER) a = {x - w / 2, y, x + w / 2, y + lv_font_get_line_height(font)};
  else if (align == LV_TEXT_ALIGN_RIGHT) a = {x - w, y, x, y + lv_font_get_line_height(font)};
  else a = {x, y, x + w, y + lv_font_get_line_height(font)};
  lv_draw_label(layer, &d, &a);
}

static void drawRect(lv_layer_t *layer, int x1, int y1, int x2, int y2, uint32_t bg, lv_opa_t opa, int radius,
                     uint32_t border = 0, int bw = 0) {
  lv_draw_rect_dsc_t r;
  lv_draw_rect_dsc_init(&r);
  r.radius = radius;
  r.bg_color = lv_color_hex(bg);
  r.bg_opa = opa;
  r.border_color = lv_color_hex(border);
  r.border_width = bw;
  lv_area_t a = {x1, y1, x2, y2};
  lv_draw_rect(layer, &r, &a);
}

static void fit(char *out, size_t n, const char *s, int maxChars) {   // cut with ".." to roughly fit
  if ((int)strlen(s) > maxChars) snprintf(out, n, "%.*s..", maxChars - 2, s);
  else snprintf(out, n, "%s", s);
}

static void factoryDraw(lv_event_t *e) {
  lv_layer_t *layer = lv_event_get_layer(e);
  char buf[96], b2[64];
  const int cx = LCD_W / 2, x1 = cx - ROW_W / 2, x2 = cx + ROW_W / 2;

  if (fxValid && fx.nStages) {
    // spine behind the rows: one line down the dots, lit between rows that both hold items
    for (int i = 0; i + 1 < fx.nStages; i++) {
      int ya = FOCUS_Y + i * ROW - fxPan + ROW_H / 2, yb = FOCUS_Y + (i + 1) * ROW - fxPan - ROW_H / 2;
      if (yb < BAND_TOP - ROW || ya > BAND_BOT + ROW) continue;
      bool lit = fx.stages[i].items && fx.stages[i + 1].items;
      drawRect(layer, x1 + 26, ya, x1 + 29, yb, lit ? C_DIM : C_EDGE, LV_OPA_COVER, 1);
    }
    for (int i = 0; i < fx.nStages; i++) {
      const FxStage &s = fx.stages[i];
      int y = FOCUS_Y + i * ROW - fxPan;
      if (y < BAND_TOP - ROW || y > BAND_BOT + ROW) continue;
      uint32_t c = rowColor(s);
      bool pulse = (s.needYou || s.working) && fxBlink;
      bool focus = fxWalking && i == fxFocus;
      lv_color_t fill = s.items ? lv_color_mix(lv_color_hex(c), lv_color_hex(C_BG), pulse ? 70 : 38) : lv_color_hex(C_PANEL);
      lv_draw_rect_dsc_t r;
      lv_draw_rect_dsc_init(&r);
      r.radius = 14;
      r.bg_color = fill;
      r.bg_opa = LV_OPA_COVER;
      r.border_color = focus ? lv_color_hex(0xFFFFFF) : lv_color_hex(s.items ? c : C_EDGE);
      r.border_width = focus ? 3 : 2;
      lv_area_t a = {x1, y - ROW_H / 2, x2, y + ROW_H / 2};
      lv_draw_rect(layer, &r, &a);
      // state dot on the spine
      int dr = pulse ? 9 : 7;
      drawRect(layer, x1 + 28 - dr, y - dr, x1 + 28 + dr, y + dr, s.items ? c : C_EDGE, LV_OPA_COVER, LV_RADIUS_CIRCLE);
      // label, and under it what is going on
      fit(buf, sizeof buf, s.label, 18);
      drawText(layer, buf, &lv_font_montserrat_20, s.items ? C_TEXT : C_DIM, x1 + 48, y - 21, 200, LV_TEXT_ALIGN_LEFT);
      if (s.needYou && s.working) snprintf(b2, sizeof b2, LV_SYMBOL_BELL " %u  " LV_SYMBOL_PLAY " %u", s.needYou, s.working);
      else if (s.needYou) snprintf(b2, sizeof b2, LV_SYMBOL_BELL " %u needs you", s.needYou);
      else if (s.working) snprintf(b2, sizeof b2, LV_SYMBOL_PLAY " %u working", s.working);
      else if (i == fx.landed && fx.merged7d) snprintf(b2, sizeof b2, "%u merged / 7d", fx.merged7d);
      else if (s.items) snprintf(b2, sizeof b2, "waiting");
      else snprintf(b2, sizeof b2, "empty");
      drawText(layer, b2, &lv_font_montserrat_14, s.needYou ? C_NEED : s.working ? C_RUN : C_DIM, x1 + 48, y + 3, 200,
               LV_TEXT_ALIGN_LEFT);
      snprintf(buf, sizeof buf, "%u", s.items);
      drawText(layer, buf, &lv_font_montserrat_32, s.items ? C_TEXT : C_EDGE, x2 - 18, y - 18, 80, LV_TEXT_ALIGN_RIGHT);
    }
  }

  // bands over the pipeline
  drawRect(layer, 0, 0, LCD_W - 1, BAND_TOP - 6, C_BG, LV_OPA_COVER, 0);
  drawRect(layer, 0, BAND_BOT + 6, LCD_W - 1, LCD_H - 1, C_BG, LV_OPA_COVER, 0);

  drawText(layer, fxClock, &lv_font_montserrat_20, C_TEXT, cx, 30, 160);
  drawText(layer, "Factory", &lv_font_montserrat_24, C_ACCENT, cx, 58, 240);
  if (fxValid) {
    snprintf(b2, sizeof b2, "%s  |  %s", fx.pack, fx.project);
    fit(buf, sizeof buf, b2, 44);
    drawText(layer, buf, &lv_font_montserrat_14, C_DIM, cx, 88, 360);
  }

  if (!fxValid || !fx.nStages) {
    drawText(layer, "No factory", &lv_font_montserrat_24, C_TEXT, cx, 206, 380);
    drawText(layer, "no stages on the map", &lv_font_montserrat_14, C_DIM, cx, 242, 360);
  } else if (fxWalking) {               // the focused row: its stages and the items in it
    const FxStage &s = fx.stages[fxFocus < fx.nStages ? fxFocus : 0];
    int y = BAND_BOT + 12;
    if (s.detail[0]) { fit(buf, sizeof buf, s.detail, 46); drawText(layer, buf, &lv_font_montserrat_14, C_TEXT, cx, y, 380); y += 20; }
    for (int k = 0; k < s.nTitles && k < 2; k++) {
      snprintf(b2, sizeof b2, "%s %s", k == 0 && s.needYou ? LV_SYMBOL_BELL : "-", s.titles[k]);
      fit(buf, sizeof buf, b2, 40);
      drawText(layer, buf, &lv_font_montserrat_14, k == 0 && s.needYou ? C_NEED : C_DIM, cx, y, 340);
      y += 20;
    }
    if (!s.nTitles && !s.detail[0]) drawText(layer, "nothing here now", &lv_font_montserrat_14, C_DIM, cx, y, 340);
    drawText(layer, "press: back", &lv_font_montserrat_14, C_EDGE, cx, 440, 200);
  } else {                             // totals
    snprintf(buf, sizeof buf, "%u in flight  |  %u working", fx.items, fx.working);
    drawText(layer, buf, &lv_font_montserrat_16, C_TEXT, cx, BAND_BOT + 14, 380);
    if (fx.needYou) snprintf(buf, sizeof buf, LV_SYMBOL_BELL " %u needs you", fx.needYou);
    else if (fx.decide) snprintf(buf, sizeof buf, "%u to decide  |  %u merged / 7d", fx.decide, fx.merged7d);
    else snprintf(buf, sizeof buf, "%u merged / 7d", fx.merged7d);
    drawText(layer, buf, &lv_font_montserrat_14, fx.needYou ? C_NEED : C_DIM, cx, BAND_BOT + 38, 340);
  }

  if (!fxWalking && fxPages > 1) {     // page dots, as on the provider pages
    const int gap = 14, x0 = cx - (fxPages - 1) * gap / 2;
    for (int i = 0; i < fxPages; i++) {
      int dx = x0 + i * gap, dy = LCD_H - 44;
      drawRect(layer, dx - 4, dy - 4, dx + 4, dy + 4, i == fxPage ? C_ACCENT : C_RING_BG, LV_OPA_COVER, LV_RADIUS_CIRCLE);
    }
  }
}

static void panTo(int32_t target, bool animate) {
  lv_anim_delete(fxCanvas, nullptr);
  if (!animate || target == fxPan) { fxPan = target; lv_obj_invalidate(fxCanvas); return; }
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, fxCanvas);
  lv_anim_set_values(&a, fxPan, target);
  lv_anim_set_duration(&a, 220);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_set_exec_cb(&a, [](void *obj, int32_t v) { fxPan = v; lv_obj_invalidate((lv_obj_t *)obj); });
  lv_anim_start(&a);
}

int uiFactoryHottest(const Factory &f) {
  for (int pass = 0; pass < 3; pass++)
    for (int i = 0; i < f.nStages; i++) {
      const FxStage &s = f.stages[i];
      if (pass == 0 ? s.needYou > 0 : pass == 1 ? s.working > 0 : (s.items > 0 && i != f.landed)) return i;
    }
  return 0;
}

static void fmtClock(char *out, size_t n, const Model &m) {
  if (!m.valid) { out[0] = 0; return; }
  time_t l = nowLocal(m);
  struct tm t; gmtime_r(&l, &t);
  int h = t.tm_hour % 12; if (h == 0) h = 12;
  snprintf(out, n, "%d:%02d %s", h, t.tm_min, t.tm_hour < 12 ? "AM" : "PM");
}

void uiShowFactory(const Model &m, uint8_t idx, int focus, bool walking) {
  bool entering = lv_screen_active() != scrFactory;
  if (entering) lv_screen_load_anim(scrFactory, LV_SCR_LOAD_ANIM_FADE_IN, 200, 0, false);
  fx = m.factory;
  fxValid = true;
  fxPages = m.nProviders;
  fxPage = idx;
  fxWalking = walking;
  if (fx.nStages > FX_MAX_STAGES) fx.nStages = FX_MAX_STAGES;
  if (focus < 0) focus = uiFactoryHottest(fx);
  if (fx.nStages && focus >= fx.nStages) focus = fx.nStages - 1;
  fxFocus = focus < 0 ? 0 : focus;
  fmtClock(fxClock, sizeof fxClock, m);
  // when every row fits between the bands, centre the whole pipeline; else follow the focus
  int32_t target;
  if (fx.nStages * ROW <= BAND_BOT - BAND_TOP + 12) target = (fx.nStages - 1) * ROW / 2;
  else target = fxFocus * ROW;
  panTo(target, !entering);
}

void uiFactoryTick(const Model &m) {   // ~2 Hz: clock, and pulse the rows with work or a person waiting
  if (lv_screen_active() != scrFactory) return;
  fmtClock(fxClock, sizeof fxClock, m);
  fxBlink = !fxBlink;
  lv_obj_invalidate(fxCanvas);
}

void uiFactoryInit() {
  scrFactory = lv_obj_create(nullptr);
  lv_obj_set_style_bg_color(scrFactory, lv_color_hex(C_BG), 0);
  lv_obj_set_style_bg_opa(scrFactory, LV_OPA_COVER, 0);
  lv_obj_remove_flag(scrFactory, LV_OBJ_FLAG_SCROLLABLE);
  fxCanvas = lv_obj_create(scrFactory);
  lv_obj_remove_style_all(fxCanvas);
  lv_obj_set_size(fxCanvas, LCD_W, LCD_H);
  lv_obj_remove_flag(fxCanvas, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(fxCanvas, factoryDraw, LV_EVENT_DRAW_MAIN, nullptr);
}
