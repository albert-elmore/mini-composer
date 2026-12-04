/*
 * Terminal front end for MIA SEQ. The sound rules live in engine.h.
 * This side is the screen, the keys, and the clock.
 */

#ifndef MIA_UI_H
#define MIA_UI_H

typedef struct App App;

typedef struct Screen {
    int cols;
    int rows;
    char *ch;
    unsigned char *rev;
} Screen;

enum {
    KEYIN_NONE = 0,
    KEYIN_UP,
    KEYIN_DOWN,
    KEYIN_LEFT,
    KEYIN_RIGHT,
    KEYIN_RETURN,
    KEYIN_TAB,
    KEYIN_BACKTAB,
    KEYIN_DELETE,
    KEYIN_ESCAPE,
    KEYIN_F1
};

typedef struct KeyIn {
    int kind;                 /* KEYIN_*, or KEYIN_F1 + (n-1) for F1..F12 */
    int ch;                   /* character when kind is KEYIN_CHAR */
    int shift;
    int ctrl;
    int meta;
} KeyIn;

#define KEYIN_CHAR 1000

App *app_new(void);
void app_free(App *app);
int app_quit(const App *app);

void app_key(App *app, const KeyIn *key);
void app_draw(App *app, Screen *screen);

/* Called while a wav export is writing, so the screen can show progress.
   fn may be null. The callback runs on the key thread. */
void app_on_paint(App *app, void (*fn)(void *), void *arg);

/* Stereo interleaved 16-bit. Called from the audio thread. */
void app_audio_fill(App *app, short *interleaved, int frames);
void app_set_sound_error(App *app, int err);

void screen_open(Screen *screen, int cols, int rows);
void screen_close(Screen *screen);
void screen_clear(Screen *screen);
char screen_at(const Screen *screen, int x, int y);
int screen_rev(const Screen *screen, int x, int y);
void screen_row(const Screen *screen, int y, char *dst, int dstLen);

#endif
