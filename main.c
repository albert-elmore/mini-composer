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
            "1 through 8 are the tracks. i k j l move. Shift with them jumps 10.\n"
            "Return edits a pattern cell. Arrows and digits change it. Return locks it.\n"
            "During that edit, p is piano. A note writes and moves down. r is a rest.\n"
            "ctrl-j k l i and ctrl-arrows walk the page map. On a pattern, option-i inserts a line.\n"
            "` is help. Escape leaves it. ~ is settings. Escape leaves settings.\n"
            "ctrl-e opens wav export. Escape leaves it. g the kit. w its LFOs, e its envelopes, n the chain.\n"
            "Space continues from the marker. Ctrl-space starts at the cursor.\n"
            "Delete clears a field. Shift-delete clears the line.\n"
            ", . queue a scene for the end of the longest pattern. < > switch scene and start at the first step.\n"
            "; ' queue a pattern the same way. : \" change pattern on the next step.\n"
            "Mute, solo, and tempo stay with the scene.\n"
            "ctrl-S opens save. Return edits the name, return leaves it, ctrl-S writes it.\n"
            "ctrl-n starts a new project. y accepts. ctrl-O opens, ctrl-S saves, ctrl-Q quits.\n");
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
