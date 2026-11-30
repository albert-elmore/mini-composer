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
            "1 through 8 are the tracks. i j k l move. Option-i k edits by 1. Option-j l edits by 10.\n"
            "ctrl-i j k l walks the page map. ` is help. ~ is wav export.\n"
            "w the kit's LFOs, e its envelopes, g the kit. n chains. ctrl-9 scene, ctrl-0 chain.\n"
            "Space continues from the marker. Ctrl-space starts at the cursor.\n"
            "ctrl-O opens, ctrl-S saves, q quits.\n");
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
