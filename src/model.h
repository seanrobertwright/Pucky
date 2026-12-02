// Data model mirrored from the host's /api/status (docs/design.md §3).
#pragma once
#include <Arduino.h>
#include <time.h>

#define MAX_PROVIDERS 10
#define MAX_WINDOWS 3

enum class Status : uint8_t { None, Ok, Warn, Crit, Stale, Error };
enum class Kind : uint8_t { None, Windows, Money, Runs, Factory };

struct Window {
  char label[12];
  float usedPct;
  time_t resetsAt;   // 0 = unknown
};

struct Money {
  float remaining;
  float total;       // 0 = unknown
  float spend30d;
};

// Workflow-run tallies (Archon): how many runs sit in each state.
struct Runs {
  uint32_t running, completed, failed, cancelled;
  uint32_t waiting;      // queued or paused at an approval gate
  uint32_t total;
};

// Archon's Factory map (provider "factory"): one row per card of the map, a group of stages or a lone
// stage, in flow order. Only one provider has it, so it lives on the Model, not on every Provider.
#define FX_MAX_STAGES 12
#define FX_MAX_TITLES 2

struct FxStage {
  char label[26];
  char detail[48];       // "Link 1 | Triage 2": which stages of a group hold the items ("" = n/a)
  uint16_t items, working, needYou;
  uint8_t nTitles;
  char titles[FX_MAX_TITLES][32];   // items in it, the ones that need you first
};

struct Factory {
  char project[32], pack[32];
  uint16_t items, working, needYou, decide, merged7d;
  uint8_t nStages, landed;          // landed = the row that counts merged items
  FxStage stages[FX_MAX_STAGES];
};

struct Provider {
  char id[16];
  char name[24];
  char plan[20];
  char message[64];
  Kind kind;
  Status status;
  time_t updatedAt;
  uint16_t pollS;
  int32_t requests30d;   // 30-day usage counters, either kind; -1 = n/a
  int64_t tokens30d;     // -1 = n/a
  uint8_t nWindows;
  Window windows[MAX_WINDOWS];
  Money money;
  Runs runs;
};

struct Model {
  bool valid;             // at least one successful poll
  bool hostReachable;     // last poll succeeded
  uint32_t lastOkMs;      // millis() of last successful poll
  time_t hostNow;
  int16_t tzOffsetMin;
  float spend30d;
  uint8_t nProviders;
  Provider providers[MAX_PROVIDERS];
  Factory factory;        // valid when a provider has kind Factory
};

inline time_t nowLocal(const Model &m) { return time(nullptr) + (time_t)m.tzOffsetMin * 60; }
