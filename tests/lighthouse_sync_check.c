// Feed Lighthouse 1.0 timings into the same state machine as the Vive driver, without a USB device.
#include "disambiguator_statebased.c"
#include <stdio.h>

static int hits;

static void light(SurviveObject *so, int sensor, int acode, int time, uint32_t timestamp, uint32_t length, uint32_t lh) {
  if (sensor >= 0)
    ++hits;
}

static void quiet(SurviveContext *ctx, SurviveLogLevel level, const char *message) {}

enum Pattern { Pair, LongSweeps, Single, NoSync };

static void pulse(SurviveObject *so, int id, uint32_t tick, int length) {
  LightcapElement e = {.sensor_id = id, .timestamp = tick, .length = length};
  DisambiguatorStateBased(so, &e);
}

static int check(enum Pattern pattern) {
  SurviveContext ctx = {0};
  SurviveObject so = {0};
  SurviveObject *objects[] = {&so};
  Global_Disambiguator_data_t global = {.ctx = &ctx, .light_min_length = 100};
  ctx.disambiguator_data = &global;
  ctx.objs = objects;
  ctx.objs_ct = 1;
  ctx.activeLighthouses = 2;
  ctx.logproc = quiet;
  ctx.lightproc = light;
  so.ctx = &ctx;
  so.sensor_ct = 32;
  so.timebase_hz = 48000000;
  strcpy(so.codename, "TST");
  Disambiguator_data_t *state = calloc(1, sizeof(*state) + so.sensor_ct * sizeof(LightcapElement));
  if (!state)
    return 0;
  state->so = &so;
  so.disambiguator_data = state;

  // A pair sends two flashes per sweep. A single 60 Hz station sends one, here with half lost.
  const int a[] = {4750, 5250, 2750, 3250}, b[] = {2750, 3250, 4750, 5250};
  int ok = 1;
  for (int pass = 0; pass < 2; ++pass) {
    hits = 0;
    for (int i = 0; i < 240; ++i) {
      // Cross a tick wrap, then leave 12 seconds dark between the two runs.
      const uint32_t tick = 4250000000u + pass * 672000000u + i * 400000u;
      if (pattern == Pair || pattern == LongSweeps) {
        pulse(&so, 0, tick, a[i % 4]);
        pulse(&so, 0, tick + 20000, b[i % 4]);
      } else if (pattern == Single && i % 4 < 2) {
        pulse(&so, 0, tick + 20000, b[i % 4]);
      }
      for (int sensor = 0; sensor < 8; ++sensor)
        pulse(&so, sensor, tick + 130000 + sensor * 4000, pattern == LongSweeps ? 3950 : 1500);
    }
    printf("pattern %d %s: %d sweep hits\n", pattern, pass ? "after darkness" : "at start", hits);
    if ((hits > 0) != (pattern != NoSync))
      ok = 0;
  }
  free(state);
  return ok;
}

int main(void) {
  int ok = 1;
  for (int pattern = Pair; pattern <= NoSync; ++pattern)
    ok &= check(pattern);
  return !ok;
}
