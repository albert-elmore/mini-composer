/*
 * Draws the screen buffer and turns terminal keys into KeyIn.
 * Command does not reach a terminal, so ctrl-O / ctrl-S / esc-c stand in.
 */

#include "audio.h"
#include "ui.h"

#include <CoreGraphics/CoreGraphics.h>
#include <ncurses.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#define K_SHIFT_UP    (KEY_MAX + 1)
#define K_SHIFT_DOWN  (KEY_MAX + 2)
#define K_SHIFT_LEFT  (KEY_MAX + 3)
#define K_SHIFT_RIGHT (KEY_MAX + 4)
#define K_SHIFT_SPACE (KEY_MAX + 5)
#define K_OPT_UP      (KEY_MAX + 6)
#define K_OPT_DOWN    (KEY_MAX + 7)
#define K_OPT_LEFT    (KEY_MAX + 8)
#define K_OPT_RIGHT   (KEY_MAX + 9)
#define K_MOD_ARROW   (KEY_MAX + 256)
#define K_MOD_DELETE  (KEY_MAX + 512)

static volatile sig_atomic_t gStop = 0;

static void on_stop(int sig)
{
    (void)sig;
    gStop = 1;
}

static void bind_shift_arrows(void)
{
    define_key("\033[1;2A", K_SHIFT_UP);
    define_key("\033[1;2B", K_SHIFT_DOWN);
    define_key("\033[1;2D", K_SHIFT_LEFT);
    define_key("\033[1;2C", K_SHIFT_RIGHT);
    define_key("\033[1;3A", K_OPT_UP);
    define_key("\033[1;3B", K_OPT_DOWN);
    define_key("\033[1;3D", K_OPT_LEFT);
    define_key("\033[1;3C", K_OPT_RIGHT);
    define_key("\033[a", K_SHIFT_UP);
    define_key("\033[b", K_SHIFT_DOWN);
    define_key("\033[d", K_SHIFT_LEFT);
    define_key("\033[c", K_SHIFT_RIGHT);
}

static int parse_csi(int first)
{
    char buf[16];
    int n;
    int c;

    n = 0;
    buf[n++] = (char)first;
    while (n < (int)sizeof buf - 1) {
        c = getch();
        if (c == ERR)
            break;
        buf[n++] = (char)c;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '~')
            break;
    }
    buf[n] = 0;
    if (strcmp(buf, "A") == 0)
        return KEY_UP;
    if (strcmp(buf, "B") == 0)
        return KEY_DOWN;
    if (strcmp(buf, "D") == 0)
        return KEY_LEFT;
    if (strcmp(buf, "C") == 0)
        return KEY_RIGHT;
    if (strcmp(buf, "1;2A") == 0)
        return K_SHIFT_UP;
    if (strcmp(buf, "1;2B") == 0)
        return K_SHIFT_DOWN;
    if (strcmp(buf, "1;2D") == 0)
        return K_SHIFT_LEFT;
    if (strcmp(buf, "1;2C") == 0)
        return K_SHIFT_RIGHT;
    if (strcmp(buf, "1;3A") == 0)
        return K_OPT_UP;
    if (strcmp(buf, "1;3B") == 0)
        return K_OPT_DOWN;
    if (strcmp(buf, "1;3D") == 0)
        return K_OPT_LEFT;
    if (strcmp(buf, "1;3C") == 0)
        return K_OPT_RIGHT;
    if (strcmp(buf, "3~") == 0)
        return KEY_DC;
    {
        int mod;
        char dir;

        if (sscanf(buf, "1;%d%c", &mod, &dir) == 2 && mod >= 2 && mod <= 16
                && (dir == 'A' || dir == 'B' || dir == 'C' || dir == 'D'))
            return K_MOD_ARROW + (mod << 8) + (unsigned char)dir;
        if (sscanf(buf, "3;%d~", &mod) == 1 && mod >= 2 && mod <= 16)
            return K_MOD_DELETE + mod;
    }
    if (strcmp(buf, "Z") == 0)
        return KEY_BTAB;
    /* Shift-space. Terminals that report modifiers use one of these. */
    if (strcmp(buf, "27;2;32~") == 0 || strcmp(buf, "32;2u") == 0
            || strcmp(buf, "32;2;1u") == 0)
        return K_SHIFT_SPACE;
    /* xterm modifyOtherKeys: CSI 27 ; modifier ; code ~  and kitty: CSI code ; modifier u */
    {
        int mod;
        int code;
        char term;

        if (sscanf(buf, "27;%d;%d%c", &mod, &code, &term) == 3 && term == '~' && code > 0 && code < 128)
            return (KEY_MAX + 64) + (mod << 16) + code;
        if (sscanf(buf, "%d;%du", &code, &mod) == 2 && code > 0 && code < 128)
            return (KEY_MAX + 64) + (mod << 16) + code;
    }
    return ERR;
}

/* A terminal often sends shift-space as a plain space. The shift key is still down. */
static int flags_held(CGEventFlags mask)
{
    CGEventFlags flags;

    flags = CGEventSourceFlagsState(kCGEventSourceStateHIDSystemState);
    return (flags & mask) != 0;
}

static int shift_held(void)
{
    return flags_held(kCGEventFlagMaskShift);
}

static int ctrl_held(void)
{
    return flags_held(kCGEventFlagMaskControl);
}

static int option_held(void)
{
    return flags_held(kCGEventFlagMaskAlternate);
}

/* US keyboard codes. Option often turns the letter into a dead key, so the
   terminal never delivers 'i'. The key itself is still down. */
static const struct {
    int code;
    char ch;
} kOptKeys[] = {
    {0, 'a'}, {1, 's'}, {2, 'd'}, {3, 'f'}, {4, 'h'}, {5, 'g'},
    {6, 'z'}, {7, 'x'}, {8, 'c'}, {9, 'v'}, {11, 'b'}, {12, 'q'},
    {13, 'w'}, {14, 'e'}, {15, 'r'}, {16, 'y'}, {17, 't'},
    {18, '1'}, {19, '2'}, {20, '3'}, {21, '4'}, {23, '5'}, {22, '6'},
    {26, '7'}, {28, '8'}, {25, '9'}, {29, '0'},
    {30, ']'}, {31, 'o'}, {32, 'u'}, {33, '['}, {34, 'i'}, {35, 'p'},
    {37, 'l'}, {38, 'j'}, {39, '\''}, {40, 'k'}, {41, ';'},
    {42, '\\'}, {43, ','}, {44, '/'}, {45, 'n'}, {46, 'm'}, {47, '.'},
    {49, ' '}, {50, '`'}
};

static unsigned char gOptSeen[64];

static void mark_option_key(char ch)
{
    int i;

    for (i = 0; i < (int)(sizeof kOptKeys / sizeof kOptKeys[0]); i++) {
        if (kOptKeys[i].ch == ch && kOptKeys[i].code >= 0 && kOptKeys[i].code < 64)
            gOptSeen[kOptKeys[i].code] = 1;
    }
}

static int poll_option_key(KeyIn *k)
{
    int i;

    if (!option_held()) {
        memset(gOptSeen, 0, sizeof gOptSeen);
        return 0;
    }
    for (i = 0; i < (int)(sizeof kOptKeys / sizeof kOptKeys[0]); i++) {
        int code;
        int down;

        code = kOptKeys[i].code;
        if (code < 0 || code >= 64)
            continue;
        down = CGEventSourceKeyState(kCGEventSourceStateHIDSystemState, (CGKeyCode)code);
        if (!down) {
            gOptSeen[code] = 0;
            continue;
        }
        if (gOptSeen[code])
            continue;
        gOptSeen[code] = 1;
        memset(k, 0, sizeof *k);
        k->kind = KEYIN_CHAR;
        k->ch = kOptKeys[i].ch;
        k->meta = 1;
        if (shift_held())
            k->shift = 1;
        if (ctrl_held())
            k->ctrl = 1;
        return 1;
    }
    return 0;
}

static void held_flags(KeyIn *k)
{
    if (shift_held())
        k->shift = 1;
    if (ctrl_held())
        k->ctrl = 1;
    if (option_held())
        k->meta = 1;
}

static void map_key(int c, KeyIn *k)
{
    memset(k, 0, sizeof *k);
    /* Ctrl-space is NUL. A pasted NUL has no control key down. */
    if (c == 0) {
        if (ctrl_held()) {
            k->kind = KEYIN_CHAR;
            k->ch = ' ';
            k->ctrl = 1;
            k->shift = shift_held();
            return;
        }
        k->kind = KEYIN_NONE;
        return;
    }
    if (c == ERR) {
        k->kind = KEYIN_NONE;
        return;
    }
    if (c >= K_MOD_DELETE && c < K_MOD_DELETE + 32) {
        int mod;
        int bits;

        mod = c - K_MOD_DELETE;
        bits = mod - 1;
        if (bits < 0)
            bits = 0;
        k->kind = KEYIN_DELETE;
        k->shift = (bits & 1) != 0;
        k->meta = (bits & 2) != 0;
        k->ctrl = (bits & 4) != 0;
        held_flags(k);
        return;
    }
    if (c >= K_MOD_ARROW + (2 << 8) && c < K_MOD_ARROW + (32 << 8)) {
        int packed;
        int mod;
        int dir;
        int bits;

        packed = c - K_MOD_ARROW;
        mod = packed >> 8;
        dir = packed & 0xff;
        bits = mod - 1;
        if (bits < 0)
            bits = 0;
        if (dir == 'A')
            k->kind = KEYIN_UP;
        else if (dir == 'B')
            k->kind = KEYIN_DOWN;
        else if (dir == 'D')
            k->kind = KEYIN_LEFT;
        else if (dir == 'C')
            k->kind = KEYIN_RIGHT;
        else {
            k->kind = KEYIN_NONE;
            return;
        }
        k->shift = (bits & 1) != 0;
        k->meta = (bits & 2) != 0;
        k->ctrl = (bits & 4) != 0;
        held_flags(k);
        return;
    }
    if (c == K_OPT_UP) {
        k->kind = KEYIN_UP;
        k->meta = 1;
        held_flags(k);
        return;
    }
    if (c == K_OPT_DOWN) {
        k->kind = KEYIN_DOWN;
        k->meta = 1;
        held_flags(k);
        return;
    }
    if (c == K_OPT_LEFT) {
        k->kind = KEYIN_LEFT;
        k->meta = 1;
        held_flags(k);
        return;
    }
    if (c == K_OPT_RIGHT) {
        k->kind = KEYIN_RIGHT;
        k->meta = 1;
        held_flags(k);
        return;
    }
    if (c == K_SHIFT_UP || c == KEY_SR) {
        k->kind = KEYIN_UP;
        k->shift = 1;
        return;
    }
    if (c == K_SHIFT_DOWN || c == KEY_SF) {
        k->kind = KEYIN_DOWN;
        k->shift = 1;
        return;
    }
    if (c == K_SHIFT_LEFT || c == KEY_SLEFT) {
        k->kind = KEYIN_LEFT;
        k->shift = 1;
        return;
    }
    if (c == K_SHIFT_RIGHT || c == KEY_SRIGHT) {
        k->kind = KEYIN_RIGHT;
        k->shift = 1;
        return;
    }
    if (c == K_SHIFT_SPACE) {
        k->kind = KEYIN_CHAR;
        k->ch = ' ';
        k->shift = 1;
        return;
    }
    if (c == KEY_UP) {
        k->kind = KEYIN_UP;
        held_flags(k);
        return;
    }
    if (c == KEY_DOWN) {
        k->kind = KEYIN_DOWN;
        held_flags(k);
        return;
    }
    if (c == KEY_LEFT) {
        k->kind = KEYIN_LEFT;
        held_flags(k);
        return;
    }
    if (c == KEY_RIGHT) {
        k->kind = KEYIN_RIGHT;
        held_flags(k);
        return;
    }
    if (c == '\n') {
        /* raw() leaves Return as CR. LF is ctrl-j. */
        if (ctrl_held()) {
            k->kind = KEYIN_CHAR;
            k->ch = 'j';
            k->ctrl = 1;
            k->shift = shift_held();
        } else {
            k->kind = KEYIN_RETURN;
        }
        return;
    }
    if (c == '\r' || c == KEY_ENTER) {
        k->kind = KEYIN_RETURN;
        return;
    }
    if (c == '\t') {
        /* Tab and ctrl-i are the same byte. The control key tells them apart. */
        if (ctrl_held()) {
            k->kind = KEYIN_CHAR;
            k->ch = 'i';
            k->ctrl = 1;
            k->shift = shift_held();
            k->meta = option_held() ? 1 : 0;
            return;
        }
        k->kind = KEYIN_TAB;
        return;
    }
    if (c >= KEY_MAX + 64) {
        int packed;
        int mod;
        int code;
        int bits;

        packed = c - (KEY_MAX + 64);
        mod = packed >> 16;
        code = packed & 0xff;
        bits = mod - 1;
        if (bits < 0)
            bits = 0;
        k->kind = KEYIN_CHAR;
        k->ch = code;
        k->shift = (bits & 1) != 0;
        k->ctrl = (bits & 4) != 0;
        k->meta = (bits & 2) != 0;
        if (code >= 'A' && code <= 'Z') {
            k->ch = code - 'A' + 'a';
            k->shift = 1;
        }
        return;
    }
    if (c == KEY_BTAB) {
        k->kind = KEYIN_BACKTAB;
        return;
    }
    if (c == KEY_BACKSPACE || c == 0x7f || c == 0x08 || c == KEY_DC) {
        k->kind = KEYIN_DELETE;
        held_flags(k);
        return;
    }
    if (c == 27) {
        int n;

        n = getch();
        if (n == ERR) {
            k->kind = KEYIN_ESCAPE;
            return;
        }
        if (n == '[' || n == 'O') {
            int seq;

            seq = parse_csi(n == '[' ? getch() : 'O');
            if (seq == ERR) {
                k->kind = KEYIN_NONE;
                return;
            }
            map_key(seq, k);
            return;
        }
        k->kind = KEYIN_CHAR;
        k->meta = 1;
        k->ch = n;
        if (n >= 'A' && n <= 'Z')
            k->shift = 1;
        held_flags(k);
        return;
    }
    if (c >= KEY_F(1) && c <= KEY_F(12)) {
        k->kind = KEYIN_F1 + (c - KEY_F(1));
        return;
    }
    if (c >= 1 && c <= 26) {
        k->kind = KEYIN_CHAR;
        k->ctrl = 1;
        k->ch = 'a' + c - 1;
        k->shift = shift_held();
        return;
    }
    if (c >= 32 && c < 127) {
        static const char shifted[] = "!@#$%^&*()";
        static const char digits[] = "1234567890";
        const char *at;

        k->kind = KEYIN_CHAR;
        k->ch = c;
        if (c == ' ')
            k->shift = shift_held();
        else if (c >= 'A' && c <= 'Z')
            k->shift = 1;
        else if (shift_held() && (at = strchr(shifted, (char)c)) != NULL) {
            k->ch = digits[at - shifted];
            k->shift = 1;
        }
        held_flags(k);
        return;
    }
    k->kind = KEYIN_NONE;
}

typedef struct LivePaint {
    App *app;
    Screen *screen;
    int *have;
} LivePaint;

static void present(const Screen *screen); 

static void live_paint(void *p)
{
    LivePaint *live;

    live = (LivePaint *)p;
    if (live == 0 || live->have == 0 || *live->have == 0 || live->screen == 0)
        return;
    app_draw(live->app, live->screen);
    present(live->screen);
}

static void present(const Screen *screen)
{
    int y;
    int x;
    int rev;

    rev = -1;
    for (y = 0; y < screen->rows; y++) {
        for (x = 0; x < screen->cols; x++) {
            int r;
            char ch;

            r = screen_rev(screen, x, y);
            ch = screen_at(screen, x, y);
            if (ch == 0)
                ch = ' ';
            if (r != rev) {
                attroff(COLOR_PAIR(1) | COLOR_PAIR(2) | A_REVERSE);
                if (r)
                    attron(COLOR_PAIR(2));
                else
                    attron(COLOR_PAIR(1));
                rev = r;
            }
            mvaddch(y, x, (unsigned char)ch);
        }
    }
    refresh();
}

void term_run(App *app)
{
    Screen screen;
    LivePaint live;
    int have;

    /* Ctrl-C is copy. raw() already delivers it as a key. Ignore the signal
       so a terminal that still has ISIG does not quit the program. */
    signal(SIGINT, SIG_IGN);
    signal(SIGTERM, on_stop);
    write(STDOUT_FILENO, "\033]0;MIA SEQ 1\007", 14);
    write(STDOUT_FILENO, "\033[>4;1m", 7);
    if (initscr() == NULL) {
        write(STDOUT_FILENO, "\033[>4;0m", 7);
        return;
    }
    have = 0;
    memset(&screen, 0, sizeof screen);
    live.app = app;
    live.screen = &screen;
    live.have = &have;
    app_on_paint(app, live_paint, &live);
    raw();
    noecho();
    keypad(stdscr, TRUE);
    nodelay(stdscr, FALSE);
    timeout(40);
    set_escdelay(25);
    curs_set(0);
    leaveok(stdscr, TRUE);
    if (has_colors()) {
        start_color();
        if (COLORS >= 256) {
            init_pair(1, 187, 16);
            init_pair(2, 16, 187);
        } else {
            init_pair(1, COLOR_WHITE, COLOR_BLACK);
            init_pair(2, COLOR_BLACK, COLOR_WHITE);
        }
        bkgd(COLOR_PAIR(1));
    }
    bind_shift_arrows();
    while (!gStop && !app_quit(app)) {
        int cols;
        int rows;
        int c;
        KeyIn key;

        audio_keepalive();
        getmaxyx(stdscr, rows, cols);
        if (cols < 20)
            cols = 20;
        if (rows < 6)
            rows = 6;
        if (cols > 200)
            cols = 200;
        if (rows > 80)
            rows = 80;
        if (!have || screen.cols != cols || screen.rows != rows) {
            screen_close(&screen);
            screen_open(&screen, cols, rows);
            have = 1;
        }
        app_draw(app, &screen);
        present(&screen);
        c = getch();
        if (c == KEY_RESIZE || c == ERR) {
            if (poll_option_key(&key))
                app_key(app, &key);
            continue;
        }
        map_key(c, &key);
        if (key.kind == KEYIN_CHAR && key.meta)
            mark_option_key((char)key.ch);
        if (key.kind == KEYIN_NONE && poll_option_key(&key))
            app_key(app, &key);
        else if (key.kind != KEYIN_NONE)
            app_key(app, &key);
    }
    app_on_paint(app, 0, 0);
    screen_close(&screen);
    endwin();
    write(STDOUT_FILENO, "\033[>4;0m", 7);
}
