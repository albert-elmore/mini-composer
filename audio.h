#ifndef MIA_AUDIO_H
#define MIA_AUDIO_H

#include "ui.h"

/* 0 on success. On failure the app still runs, with no sound. */
int audio_start(App *app);
void audio_stop(void);

/* Call from the main loop. macOS stops the queue after the machine
   has been idle. If the callback has been quiet, the queue is built again. */
void audio_keepalive(void);

#endif
