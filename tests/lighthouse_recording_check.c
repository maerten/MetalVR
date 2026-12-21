// Exercise the real recorder without loading USB drivers. Each configuration takes several writes.
#include <survive.h>
#include "survive_recording.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>

static SurviveObject devices[4];

static void *writer(void *arg) {
  SurviveObject *so = arg;
  for (int i = 0; i < 800; ++i) {
    char text[64];
    int length = snprintf(text, sizeof(text), "payload-%s-%d", so->codename, i);
    survive_recording_config_process(so, text, length);
    survive_recording_write_to_output(so->ctx->recptr, "%s C %d\n", so->codename, i);
  }
  return NULL;
}

int main(int argc, char **argv) {
  SurviveContext *ctx = survive_init(argc, argv);
  if (!ctx)
    return 1;
  survive_install_recording(ctx);
  if (!ctx->recptr)
    return 1;

  pthread_t threads[4];
  for (int i = 0; i < 4; ++i) {
    devices[i].ctx = ctx;
    snprintf(devices[i].codename, sizeof(devices[i].codename), "D%d", i);
    if (pthread_create(&threads[i], NULL, writer, &devices[i]))
      return 1;
  }
  for (int i = 0; i < 4; ++i)
    if (pthread_join(threads[i], NULL))
      return 1;
  survive_destroy_recording(ctx);
  survive_close(ctx);
  return 0;
}
