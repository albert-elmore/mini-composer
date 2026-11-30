/*
 * Headless checks for the terminal tracker. No curses, no audio device.
 */

#include "ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int gFail;

static void dump(const Screen *s)
{
    int y;
    char line[256];

    for (y = 0; y < s->rows; y++) {
        screen_row(s, y, line, (int)sizeof line);
        fprintf(stderr, "%s\n", line);
    }
}

static int has(const Screen *s, const char *needle)
{
    int y;
    char line[256];

    for (y = 0; y < s->rows; y++) {
        screen_row(s, y, line, (int)sizeof line);
        if (strstr(line, needle) != NULL)
            return 1;
    }
    return 0;
}

static void expect(int cond, const char *msg, const Screen *s)
{
    if (cond)
        return;
    fprintf(stderr, "FAIL %s\n", msg);
    if (s != NULL)
        dump(s);
    gFail++;
}

static KeyIn ch_key(int ch)
{
    KeyIn k;

    memset(&k, 0, sizeof k);
    k.kind = KEYIN_CHAR;
    k.ch = ch;
    if (ch >= 'A' && ch <= 'Z')
        k.shift = 1;
    return k;
}

static KeyIn kind_key(int kind, int shift)
{
    KeyIn k;

    memset(&k, 0, sizeof k);
    k.kind = kind;
    k.shift = shift;
    return k;
}

static KeyIn ctrl_key(int ch)
{
    KeyIn k;

    k = ch_key(ch);
    k.ctrl = 1;
    k.shift = 0;
    return k;
}

static long peak(const short *buf, int frames)
{
    long p;
    int i;

    p = 0;
    for (i = 0; i < frames * 2; i++) {
        long s;

        s = buf[i];
        if (s < 0)
            s = -s;
        if (s > p)
            p = s;
    }
    return p;
}

int main(void)
{
    App *app;
    Screen screen;
    KeyIn k;
    short *audio;
    char dir[] = "/tmp/mia-seq-XXXXXX";
    long loud;
    int i;
    long tail;

    if (mkdtemp(dir) == NULL) {
        fprintf(stderr, "FAIL temp dir\n");
        return 1;
    }
    if (chdir(dir) != 0) {
        fprintf(stderr, "FAIL chdir\n");
        return 1;
    }
    app = app_new();
    expect(app != NULL, "app", NULL);
    if (app == NULL)
        return 1;
    screen_open(&screen, 100, 40);
    app_draw(app, &screen);
    expect(has(&screen, "MIA SEQ 1"), "title", &screen);
    expect(has(&screen, "1 CH1"), "channel one", &screen);
    expect(has(&screen, "FL"), "filter column", &screen);
    expect(has(&screen, "C1"), "command column", &screen);
    expect(has(&screen, "C2"), "second command", &screen);
    expect(has(&screen, "C3"), "third command", &screen);
    k = ch_key('3');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "3 CH3"), "3 is channel 3", &screen);
    k = ch_key('1');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "1 CH1"), "back from 3", &screen);
    expect(has(&screen, "LOCAL"), "local clock", &screen);
    expect(has(&screen, "STOP"), "stopped", &screen);
    expect(has(&screen, "C2#"), "opening note", &screen);
    expect(has(&screen, "square"), "opening sound", &screen);
    expect(has(&screen, "4/1"), "opening division", &screen);
    expect(has(&screen, "vol 200"), "opening volume", &screen);

    k = ch_key(',');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "vol 199"), "volume nudge", &screen);

    k = kind_key(KEYIN_DOWN, 0);
    k.meta = 1;
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "  0 >C2 "), "option-k lowers the note", &screen);
    expect(!has(&screen, "  0 >C2#"), "semitone left C sharp", &screen);
    k = kind_key(KEYIN_UP, 0);
    k.meta = 1;
    app_key(app, &k);
    k = kind_key(KEYIN_RIGHT, 0);
    k.meta = 1;
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "  0 >C3#"), "octave up", &screen);
    k = kind_key(KEYIN_LEFT, 0);
    k.meta = 1;
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "  0 >C2#"), "octave down", &screen);
    expect(!has(&screen, "  0 >C3#"), "octave cleared", &screen);

    k = ch_key('D');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "E4"), "letter", &screen);

    audio = (short *)calloc(44100 * 2, sizeof(short));
    app_audio_fill(app, audio, 2000);
    expect(peak(audio, 2000) == 0, "silent until space", NULL);

    k = ch_key(' ');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "RUN"), "running", &screen);
    app_audio_fill(app, audio, 4000);
    loud = peak(audio, 4000);
    expect(loud > 500, "note is audible", NULL);

    k = ch_key(' ');
    app_key(app, &k);
    app_audio_fill(app, audio, 8000);
    expect(peak(audio, 8000) > 500, "stop lets the note play out", NULL);
    app_audio_fill(app, audio, 44100);
    app_audio_fill(app, audio, 44100);
    app_audio_fill(app, audio, 44100);
    app_audio_fill(app, audio, 44100);
    app_audio_fill(app, audio, 44100);
    tail = 0;
    for (i = 40000; i < 44100; i++) {
        long s;

        s = audio[i * 2];
        if (s < 0)
            s = -s;
        if (s > tail)
            tail = s;
    }
    expect(tail == 0, "note finishes after stop", NULL);
    free(audio);

    k = ch_key(' ');
    k.shift = 1;
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "RUN"), "shift-space starts", &screen);
    expect(has(&screen, "  0 >"), "starts on the first step", &screen);
    usleep(400000);
    app_draw(app, &screen);
    expect(has(&screen, "  1 >") || has(&screen, "  2 >") || has(&screen, "  3 >"),
        "playhead left the first step", &screen);
    k = ch_key(' ');
    k.shift = 1;
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "RUN"), "still running", &screen);
    expect(has(&screen, "  0 >"), "jumped back to the first step", &screen);
    k = ch_key(' ');
    app_key(app, &k);

    app_draw(app, &screen);
    expect(has(&screen, "  0 >"), "playhead stays when paused", &screen);
    k = kind_key(KEYIN_DOWN, 0);
    app_key(app, &k);
    k = kind_key(KEYIN_DOWN, 0);
    app_key(app, &k);
    k = ch_key(' ');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "RUN"), "space continues", &screen);
    expect(has(&screen, "  0 >"), "space continues from the paused step", &screen);
    k = ch_key(' ');
    app_key(app, &k);
    k = ctrl_key(' ');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "  2 >"), "ctrl-space starts at the cursor", &screen);
    k = ch_key(' ');
    app_key(app, &k);
    k = kind_key(KEYIN_UP, 0);
    app_key(app, &k);
    k = kind_key(KEYIN_UP, 0);
    app_key(app, &k);

    k = kind_key(KEYIN_UP, 0);
    app_key(app, &k);
    k = kind_key(KEYIN_RIGHT, 0);
    app_key(app, &k);
    k = kind_key(KEYIN_UP, 0);
    k.meta = 1;
    app_key(app, &k);
    k = kind_key(KEYIN_DOWN, 0);
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "61.00"), "tempo nudged", &screen);

    k = ctrl_key('s');
    app_key(app, &k);
    k = kind_key(KEYIN_RETURN, 0);
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "Saved"), "saved hint", &screen);
    expect(access("MIA SEQ", R_OK) == 0, "project file", NULL);

    k = ctrl_key('s');
    app_key(app, &k);
    k = kind_key(KEYIN_DOWN, 0);
    app_key(app, &k);
    k = kind_key(KEYIN_UP, 0);
    app_key(app, &k);
    k = kind_key(KEYIN_RETURN, 0);
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "Saved"), "save from the name", &screen);

    k = ch_key('A');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "C4"), "edited after save", &screen);

    k = ctrl_key('o');
    app_key(app, &k);
    k = ch_key('M');
    app_key(app, &k);
    k = ch_key('I');
    app_key(app, &k);
    k = ch_key('A');
    app_key(app, &k);
    k = kind_key(KEYIN_RETURN, 0);
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "Opened"), "opened hint", &screen);
    expect(has(&screen, "E4"), "project restored", &screen);
    expect(has(&screen, "61.00"), "tempo restored", &screen);

    k = ch_key(']');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "6/1"), "next division", &screen);

    k = ch_key('8');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "8 CH8"), "eighth channel", &screen);
    expect(has(&screen, "wav"), "eighth sound", &screen);
    k = ch_key('1');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "1 CH1"), "back to channel one", &screen);
    k = ch_key('g');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "kit 1"), "kit above track 1", &screen);
    k = ctrl_key('l');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "kit 2"), "kit above track 2", &screen);
    k = ctrl_key('k');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "2 CH2"), "down from a kit is its track", &screen);
    k = ch_key('1');
    app_key(app, &k);

    k = ch_key('w');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "LFO"), "lfo page", &screen);
    expect(has(&screen, "12"), "twelve lfos", &screen);

    k = ch_key('`');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "ctrl-O"), "help", &screen);
    expect(has(&screen, "ctrl-9 scene"), "help scenes", &screen);
    expect(has(&screen, "Shift types"), "help shift", &screen);

    k = ch_key('1');
    app_key(app, &k);
    for (i = 0; i < 3; i++) {
        k = kind_key(KEYIN_RIGHT, 0);
        app_key(app, &k);
    }
    k = ctrl_key('c');
    k.shift = 1;
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "Copied"), "copy value", &screen);
    expect(has(&screen, "E4"), "copy did not type a note", &screen);
    k = kind_key(KEYIN_DOWN, 0);
    app_key(app, &k);
    k = ctrl_key('v');
    k.shift = 1;
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "Pasted"), "paste value", &screen);
    expect(has(&screen, "rest    100"), "pasted volume", &screen);
    k = ch_key('R');
    app_key(app, &k);
    k = ctrl_key('c');
    app_key(app, &k);
    k = kind_key(KEYIN_DOWN, 0);
    app_key(app, &k);
    k = ctrl_key('v');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "  1  E4"), "pasted line", &screen);

    k = ch_key('f');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "LP"), "low pass", &screen);
    k = ch_key('e');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "ENV"), "envelope page", &screen);
    expect(has(&screen, "attack"), "envelope attack", &screen);

    k = ch_key('1');
    app_key(app, &k);
    k = ch_key('R');
    app_key(app, &k);
    k = ch_key('b');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "B 61"), "bpm command", &screen);
    k = ch_key('1');
    k.shift = 1;
    app_key(app, &k);
    k = ch_key('4');
    k.shift = 1;
    app_key(app, &k);
    k = ch_key('0');
    k.shift = 1;
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "B140"), "bpm typed", &screen);
    k = ch_key(' ');
    k.shift = 1;
    app_key(app, &k);
    audio = (short *)calloc(44100 * 2, sizeof(short));
    app_audio_fill(app, audio, 4000);
    app_draw(app, &screen);
    expect(has(&screen, "140.00"), "bpm command reached the clock", &screen);
    free(audio);
    k = ch_key(' ');
    app_key(app, &k);

    k = ch_key('g');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "tune"), "instrument tune", &screen);
    expect(has(&screen, "mute group"), "instrument mute group", &screen);
    k = ch_key('9');
    k.ctrl = 1;
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "scene 1"), "scene page", &screen);
    k = ctrl_key('e');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "WAV"), "wav page", &screen);
    expect(has(&screen, "tail"), "wav tail", &screen);
    expect(has(&screen, "44100"), "wav rate", &screen);
    expect(has(&screen, "scene.wav"), "wav name", &screen);
    k = kind_key(KEYIN_RETURN, 0);
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "Wrote"), "wav written", &screen);
    {
        FILE *fp;
        unsigned char hdr[12];

        fp = fopen("scene.wav", "rb");
        expect(fp != NULL, "wav file", NULL);
        if (fp != NULL) {
            expect(fread(hdr, 1, 12, fp) == 12, "wav header", NULL);
            expect(memcmp(hdr, "RIFF", 4) == 0 && memcmp(hdr + 8, "WAVE", 4) == 0,
                "wav riff", NULL);
            fclose(fp);
        }
    }
    k = ch_key('1');
    app_key(app, &k);
    k = ch_key('9');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "pat 2"), "next pattern", &screen);
    expect(has(&screen, "16 steps"), "pattern length", &screen);
    k = ctrl_key('i');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "17 steps"), "ctrl-i inserts", &screen);
    k = kind_key(KEYIN_DELETE, 0);
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "16 steps"), "shift-delete removes the step", &screen);

    screen_close(&screen);
    screen_open(&screen, 130, 40);
    app_draw(app, &screen);
    expect(has(&screen, "BPM 140"), "status bpm", &screen);
    expect(has(&screen, "oct"), "status octave", &screen);
    for (i = 0; i < 9; i++) {
        k = kind_key(KEYIN_RIGHT, 0);
        app_key(app, &k);
    }
    app_draw(app, &screen);
    expect(has(&screen, "probability"), "command key", &screen);
    k = ch_key('l');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "*"), "loop mark", &screen);

    k = ctrl_key('q');
    app_key(app, &k);
    expect(app_quit(app), "quit", NULL);

    screen_close(&screen);
    app_free(app);
    unlink("MIA SEQ");
    unlink("scene.wav");
    rmdir(dir);
    if (gFail == 0) {
        printf("ok\n");
        return 0;
    }
    printf("%d failed\n", gFail);
    return 1;
}
