// LVGL screens: provider page, overview page, boot/offline overlay.
#pragma once
#include "model.h"
#include "archon.h"

void uiInit();                                             // LVGL + display driver
void uiShowProvider(const Model &m, uint8_t idx, bool animate);
void uiShowOverview(const Model &m, uint8_t currentIdx);
void uiTick(const Model &m, uint8_t idx, bool overview);   // refresh clock/ago/wifi, ~2 Hz
void uiShowMessage(const char *line1, const char *line2); // boot / offline overlay
void uiHideMessage();

// Archon drill-down (ui_archon.cpp), opened by touching the Archon page
void uiArchonInit();
void uiShowRunList(const ArRuns &runs, int sel, bool loading);
void uiShowRunGraph(const ArGraph &graph, int focus, bool loading);
void uiGraphTick();                                       // ~2 Hz: pulses the running nodes

// Archon Factory page (ui_factory.cpp): the pack's map as a pipeline. focus -1 = frame the busiest row.
void uiFactoryInit();
void uiShowFactory(const Model &m, uint8_t idx, int focus, bool walking);
void uiFactoryTick(const Model &m);                       // ~2 Hz: clock + pulse
int  uiFactoryHottest(const Factory &f);

// Attention Queue alert (ui_alert.cpp), drawn on the top layer over whatever screen is up
void uiAlertInit();
void uiAlertFlash(const AtItem &first, uint8_t count);    // the light show, until the user reacts
void uiAlertCard(const AtQueue &q, int sel);              // the ask itself
void uiAlertHide();
void uiAlertBadge(uint8_t count);                         // bell pill at 12 o'clock; 0 hides it
