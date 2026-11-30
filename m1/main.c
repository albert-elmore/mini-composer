#include "audio.h"
#include "ui.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

extern void term_run(App *app);

int main(int argc, char **argv)
{
    App *app;

    if (argc > 1 && strcmp(argv[1], "--help") == 0) {
        fprintf(stderr,
            "MIA SEQ is an eight-channel tracker. Run it in a terminal.\n"
            "1 through 8 are the tracks. i k j move. The right arrow moves right. l sets a loop.\n"
            "Shift-k l edit by 1. Shift-u i edit by an octave, 100 Hz, or 10.\n"
            "ctrl-j k l walk the page map. On a pattern, ctrl-i inserts a line. ` is help.\n"
            "ctrl-e is wav export. g the kit. w its LFOs, e its envelopes, n the chain.\n"
            "Space continues from the marker. Ctrl-space starts at the cursor.\n"
            "ctrl-O opens, ctrl-S saves, ctrl-Q quits.\n");
        return 0;
    }
    if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) {
        fprintf(stderr, "MIA SEQ runs in a terminal.\n");
        return 1;
    }
    app = app_new();
    if (app == NULL) {
        fprintf(stderr, "Not enough memory.\n");
        return 1;
    }
    audio_start(app);
    term_run(app);
    audio_stop();
    app_free(app);
    return 0;
}
